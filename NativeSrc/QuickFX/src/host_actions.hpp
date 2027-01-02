#pragma once

#include "indexer.hpp"
#include "pinyin_fuzzy.hpp"
#include "../../PublicSDK/packed_grade.hpp"
#include <config2.h>
#include <plugin2.h>
#include <algorithm>
#include <cstring>
#include <unordered_set>

namespace qfx {
struct ParamChange {
    int64_t object_id{}, effect_id{};
    std::wstring effect, key;
    std::string before, initial; // owned bytes, never SDK pointers
    bool packed_grade{};
    bool operator==(const ParamChange&) const = default;
};

namespace actions {
inline constexpr DWORD first_version = 2012500;

inline bool execute(EDIT_HANDLE* api, DWORD version, const std::wstring& name) {
    // May enter a modal host operation. Never call from an edit/read section.
    return version >= first_version && api && api->execute_shortcut &&
           !name.empty() && api->execute_shortcut(name.c_str());
}

inline std::wstring menu_label(CONFIG_HANDLE* config, const std::wstring& name) {
    if (!config || !config->get_language_text) return name;
    // keyboard.ini stores qualified IDs. Language files translate each
    // Menu component separately. Copy the SDK string before the next call.
    std::wstring label;
    size_t start=0;
    while (true) {
        const auto end=name.find(L':',start);
        const auto part=name.substr(start,end-start);
        auto translated=config->get_language_text(config,L"Menu",part.c_str());
        label+=translated && *translated ? translated : part.c_str();
        if (end==name.npos) return label;
        label+=L':';
        start=end+1;
    }
}

inline void append_commands(std::vector<CatalogItem>& out, CONFIG_HANDLE* config,
                            std::string_view keyboard) {
    // A clean installation can have no keyboard.ini. The default-language names
    // are identifiers, regardless of the displayed UI language or key binding.
    std::unordered_set<std::wstring> seen;
    auto add=[&](std::wstring name, const wchar_t* english) {
        if (name.empty() || name.size()>512 || name.find(L'\0')!=std::wstring::npos ||
            !seen.insert(name).second) return;
        CatalogItem row;
        row.kind=ItemKind::Shortcut;
        row.effect_name=name;
        row.display_zh=menu_label(config,name);
        row.display_en=english;
        row.category=english;
        prepare_search_keys(row);
        out.push_back(std::move(row));
    };
    add(L"編集:次のフレームに移動",L"Next frame");
    add(L"編集:前のフレームに移動",L"Previous frame");
    add(L"編集:先頭のフレームに移動",L"First frame");
    add(L"編集:最後のフレームに移動",L"Last frame");
    add(L"編集:次のセクションに移動",L"Next section");
    add(L"編集:前のセクションに移動",L"Previous section");
    add(L"編集:オブジェクトを分割",L"Split object");
    add(L"編集:オブジェクトの中間点を追加",L"Add midpoint");
    add(L"編集:オブジェクトのグループ化",L"Group objects");
    add(L"編集:オブジェクトのグループ解除",L"Ungroup objects");
    add(L"編集:現在のフレームのオブジェクトを選択",L"Select object at frame");
    add(L"編集:元に戻す",L"Undo");
    add(L"編集:やり直し",L"Redo");
    while (!keyboard.empty()) {
        const auto end=keyboard.find('\n');
        auto line=trim_sv(keyboard.substr(0,end));
        const auto eq=line.find('=');
        if (eq!=line.npos && trim_sv(line.substr(0,eq))=="name")
            add(utf8_to_wide(trim_sv(line.substr(eq+1))),L"");
        if (end==keyboard.npos) break;
        keyboard.remove_prefix(end+1);
    }
}

// Data items are opaque. Only reset layouts whose identity and version
// semantics we know. Never copy another instance's UID from a user default.
inline bool read_grade(EDIT_SECTION& e,EFFECT_HANDLE fx,ParamChange& change) {
    using Grade=scio::PackedObjectGrade;
    if (change.effect!=L"ColorIO Curves & Wheels" || change.key!=L"ColorIOGradeData" ||
        !e.get_effect_data_value || !e.get_effect_data_default) return false;
    Grade live{},defaults{};
    constexpr int size=sizeof(Grade);
    auto read=[&](auto get, Grade& grade) {
        return get(fx,change.key.c_str(),nullptr,0)==size &&
               get(fx,change.key.c_str(),&grade,size)==size &&
               grade.magic==scio::kPackedGradeMagic && grade.version==scio::kPackedGradeVersion;
    };
    if (!read(e.get_effect_data_value,live) || !read(e.get_effect_data_default,defaults) ||
        live.revision==UINT64_MAX) return false;
    defaults.instance_uid=live.instance_uid;
    defaults.revision=live.revision;
    if (std::memcmp(&live,&defaults,size)==0) return false;
    ++defaults.revision;
    change.before.assign(reinterpret_cast<const char*>(&live),size);
    change.initial.assign(reinterpret_cast<const char*>(&defaults),size);
    return true;
}

inline bool read_value(EDIT_SECTION& e,EFFECT_HANDLE fx,ParamChange& change) {
    if (change.packed_grade) return read_grade(e,fx,change);
    if (!e.get_effect_item_value || !e.get_effect_item_default) return false;
    const auto key=change.key.c_str();
    auto current=e.get_effect_item_value(fx,key);
    if (!current) return false;
    change.before=current; // SDK invalidates this buffer on its next string call.
    auto initial=e.get_effect_item_default(fx,key);
    if (!initial) return false;
    change.initial=initial;
    return change.initial!=change.before;
}

inline std::wstring preview(const std::string& s) {
    auto view=utf8_to_wide(s);
    auto end=view.find_first_of(L"\r\n");
    if (end==view.npos && view.size()<=64) return view.empty()?L"∅":view;
    return view.substr(0,(std::min)(end,size_t(64)))+L"…";
}

struct Query {
    EDIT_HANDLE* api;
    std::vector<CatalogItem>* rows;
    const ParamChange* reset;
    bool done=false;
};
struct ItemKeys {
    std::vector<std::pair<std::wstring,int>> keys;
    bool failed=false;
};
inline void collect_key(void* ctx,LPCWSTR name,int type) noexcept {
    auto& list=*static_cast<ItemKeys*>(ctx);
    if (!name || !*name || list.failed || type<=0 || type==EDIT_HANDLE::EFFECT_ITEM_TYPE_FOLDER ||
        type==EDIT_HANDLE::EFFECT_ITEM_TYPE_GROUP || type==EDIT_HANDLE::EFFECT_ITEM_TYPE_SEPARATOR) return;
    try { list.keys.emplace_back(name,type); } catch (...) { list.failed=true; }
}

inline void visit(void* ctx, EDIT_SECTION* section) noexcept {
    if (!section || !ctx) return;
    auto& op=*static_cast<Query*>(ctx);
    try {
        auto& e=*section;
        if (!e.get_focus_object || !e.get_object_id || !e.get_effect_list || !e.get_effect_id ||
            !e.get_effect_name || !e.get_effect_lock || !e.get_object_layer_frame || !e.get_layer_lock) return;
        const auto obj=e.get_focus_object();
        if (!obj || e.get_layer_lock(e.get_object_layer_frame(obj).layer)) return;
        const auto oid=e.get_object_id(obj);
        if (!oid || (op.reset && oid!=op.reset->object_id)) return;
        const int n=e.get_effect_list(obj,nullptr,0);
        if (n<=0 || n>4096) return;
        std::vector<EFFECT_HANDLE> list(n);
        const int count=(std::min)(n,e.get_effect_list(obj,list.data(),n));
        for (int i=0;i<count;++i) {
            auto fx=list[i];
            if (!fx || e.get_effect_lock(fx)) continue;
            const auto id=e.get_effect_id(fx);
            if (!id || (op.reset && id!=op.reset->effect_id)) continue;
            auto raw=e.get_effect_name(fx);
            if (!raw) continue;
            const std::wstring effect(raw);
            if (op.reset) {
                // Revalidate after the dialog. Focus, animation, locks or user defaults
                // can all change between the read section and this single edit.
                auto checked=*op.reset;
                if (effect!=checked.effect || !read_value(e,fx,checked) || checked!=*op.reset) return;
                if (checked.packed_grade) {
                    scio::PackedObjectGrade data{};
                    std::memcpy(&data,checked.initial.data(),sizeof(data));
                    op.done=e.set_effect_data_value && e.set_effect_data_value(fx,checked.key.c_str(),&data,sizeof(data));
                } else {
                    op.done=e.set_effect_item_value &&
                        e.set_effect_item_value(fx,checked.key.c_str(),checked.initial.c_str());
                }
                return;
            }
            ItemKeys fields;
            if (!op.api->enum_effect_item(effect.c_str(),&fields,collect_key) || fields.failed) continue;
            for (const auto& [key,type]:fields.keys) {
                ParamChange change{oid,id,effect,key,{},{},type==EDIT_HANDLE::EFFECT_ITEM_TYPE_DATA};
                if (!read_value(e,fx,change)) continue;
                CatalogItem row;
                row.kind=ItemKind::ChangedItem;
                row.effect_name=effect+L" / "+key;
                row.display_zh=key+L"  ·  "+std::to_wstring(i+1)+L"  "+effect;
                row.category=change.packed_grade ? L"ColorIO" : preview(change.before)+L" → "+preview(change.initial);
                row.tooltip=row.category;
                row.change=std::make_shared<ParamChange>(std::move(change));
                prepare_search_keys(row);
                op.rows->push_back(std::move(row));
            }
        }
        op.done=!op.reset;
    } catch (...) { op.done=false; }
}

inline bool list_changes(EDIT_HANDLE* api,DWORD version,std::vector<CatalogItem>& out) {
    Query q{api,&out,nullptr};
    return version>=first_version && api && api->enum_effect_item && api->call_read_section_param &&
           api->call_read_section_param(&q,visit) && q.done;
}

inline bool reset(EDIT_HANDLE* api,DWORD version,const ParamChange& target) {
    Query q{api,nullptr,&target};
    return version>=first_version && api && api->call_edit_section_param &&
           api->call_edit_section_param(&q,visit) && q.done;
}
} // namespace actions
} // namespace qfx

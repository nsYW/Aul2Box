#include "indexer.hpp"
#include "pinyin_fuzzy.hpp"
#include "popup_ui.hpp"
#include "host_actions.hpp"
#include "../../PublicSDK/aul2box_control.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <config2.h>
#include <logger2.h>
#include <plugin2.h>

#include <cassert>
#include <cstdio>
#include <cwctype>
#include <filesystem>
#include <string>
#include <unordered_set>
#include <vector>

namespace fs = std::filesystem;

namespace {

int g_menu_edit_count   = 0;
int g_menu_object_count = 0;
int g_menu_layer_count  = 0;
int g_event_count       = 0;
int g_window_client_count = 0;
HWND g_dock_hwnd        = nullptr;
std::wstring g_dock_name;
EDIT_HANDLE g_mock_edit{};

void mock_set_info(LPCWSTR) {}
EDIT_HANDLE* mock_create_edit() { return &g_mock_edit; }
void mock_reg_edit_menu(LPCWSTR, void (*)(EDIT_SECTION*)) { ++g_menu_edit_count; }
void mock_reg_obj_menu(LPCWSTR, void (*)(EDIT_SECTION*)) { ++g_menu_object_count; }
void mock_reg_layer_menu(LPCWSTR, void (*)(EDIT_SECTION*)) { ++g_menu_layer_count; }
void mock_reg_event(EVENT_TYPE, void*, void (*)(void*)) { ++g_event_count; }
void mock_reg_window_client(LPCWSTR name, HWND hwnd) {
    ++g_window_client_count;
    g_dock_name = name ? name : L"";
    g_dock_hwnd = hwnd;
}
HWND mock_get_host_hwnd() { return nullptr; }

void test_host_actions() {
    using namespace qfx;
    static EDIT_SECTION section{};
    static int current_id=21;
    static bool locked=false;
    static std::string value="12.0,25.0,直線移動,0", initial="8.0", scratch;
    static int shortcuts=0, writes=0, depth=0;
    static scio::PackedObjectGrade grade{}, defaults{};
    grade.instance_uid=42;
    grade.revision=7;
    defaults.instance_uid=3;
    defaults.revision=16;
    defaults.tint=.3f;
    EDIT_HANDLE api{};
    api.execute_shortcut=[](LPCWSTR name) {
        assert(!depth);
        ++shortcuts;
        return !std::wcscmp(name,L"編集:次のフレームに移動");
    };
    api.call_read_section_param=api.call_edit_section_param=[](void* data,void(*cb)(void*,EDIT_SECTION*)) {
        ++depth;
        cb(data,&section);
        --depth;
        return true;
    };
    api.enum_effect_item=[](LPCWSTR,void* param,void(*key)(void*,LPCWSTR,int)) {
        key(param,L"Amount",EDIT_HANDLE::EFFECT_ITEM_TYPE_NUMBER);
        key(param,L"Unchanged",EDIT_HANDLE::EFFECT_ITEM_TYPE_CHECK);
        key(param,L"ColorIOGradeData",EDIT_HANDLE::EFFECT_ITEM_TYPE_DATA);
        key(param,L"Foreign",EDIT_HANDLE::EFFECT_ITEM_TYPE_DATA);
        return true;
    };
    section.get_focus_object=[]()->OBJECT_HANDLE {return &section;};
    section.get_object_layer_frame=[](OBJECT_HANDLE){return OBJECT_LAYER_FRAME{1,0,12};};
    section.get_layer_lock=[](int){return false;};
    section.get_object_id=[](OBJECT_HANDLE)->int64_t{return current_id;};
    section.get_effect_id=[](EFFECT_HANDLE)->int64_t{return 71;};
    section.get_effect_list=[](OBJECT_HANDLE,EFFECT_HANDLE* items,int n) {
        if (items && n) items[0]=&section;
        return 1;
    };
    section.get_effect_lock=[](EFFECT_HANDLE){return locked;};
    section.get_effect_name=[](EFFECT_HANDLE)->LPCWSTR {return L"ColorIO Curves & Wheels";};
    section.get_effect_item_value=[](EFFECT_HANDLE,LPCWSTR k) {
        scratch=!std::wcscmp(k,L"Amount") ? value : "1";
        return scratch.c_str();
    };
    section.get_effect_item_default=[](EFFECT_HANDLE,LPCWSTR k) {
        scratch=!std::wcscmp(k,L"Amount") ? initial : "1";
        return scratch.c_str();
    };
    section.set_effect_item_value=[](EFFECT_HANDLE,LPCWSTR k,LPCSTR data) {
        assert(depth==1 && !std::wcscmp(k,L"Amount"));
        value=data;
        ++writes;
        return true;
    };
    section.get_effect_data_value=[](EFFECT_HANDLE,LPCWSTR k,void* dst,int n) {
        assert(!std::wcscmp(k,L"ColorIOGradeData"));
        if (dst && n==sizeof(grade)) std::memcpy(dst,&grade,sizeof(grade));
        return int(sizeof(grade));
    };
    section.get_effect_data_default=[](EFFECT_HANDLE,LPCWSTR,void* dst,int n) {
        if (dst && n==sizeof(defaults)) std::memcpy(dst,&defaults,sizeof(defaults));
        return int(sizeof(defaults));
    };
    section.set_effect_data_value=[](EFFECT_HANDLE,LPCWSTR,void* src,int n){
        assert(n==sizeof(grade));
        std::memcpy(&grade,src,sizeof(grade));
        return true;
    };
    std::vector<CatalogItem> rows;
    CONFIG_HANDLE cfg{};
    cfg.get_language_text=[](CONFIG_HANDLE*,LPCWSTR section,LPCWSTR name)->LPCWSTR {
        assert(!std::wcscmp(section,L"Menu"));
        if (!std::wcscmp(name,L"編集")) return L"编辑";
        if (!std::wcscmp(name,L"次のフレームに移動")) return L"移动到下一帧";
        return nullptr;
    };
    actions::append_commands(rows,&cfg,"[shortcut.0]\r\nname=編集:次のフレームに移動\r\ncode=119\r\n[shortcut.1]\r\nname=Custom action\r\n");
    assert(rows.front().display_zh==L"编辑:移动到下一帧");
    assert(rank_catalog(rows,L"下一帧",FilterMode::All,{}).size()==1);
    assert(rank_catalog(rows,L"次のフレームに移動",FilterMode::All,{}).size()==1);
    assert(rank_catalog(rows,L"Custom action",FilterMode::All,{}).size()==1);
    assert(!actions::execute(&api,2012400,rows.front().effect_name) && !shortcuts);
    assert(actions::execute(&api,2012500,rows.front().effect_name) && shortcuts==1);
    rows.clear();
    assert(!actions::list_changes(&api,2012400,rows) && rows.empty());
    assert(actions::list_changes(&api,2012500,rows) && rows.size()==2);
    auto item=rows[0].change;
    assert(item && item->before==value && item->initial==initial);
    ++current_id;
    assert(!actions::reset(&api,2012500,*item));
    --current_id;
    locked=true;
    assert(!actions::reset(&api,2012500,*item));
    locked=false;
    initial="5.0";
    assert(!actions::reset(&api,2012500,*item));
    initial=item->initial;
    value="42";
    assert(!actions::reset(&api,2012500,*item));
    value=item->before;
    assert(!actions::reset(&api,2012400,*item) && !writes);
    assert(actions::reset(&api,2012500,*item) && writes==1 && value==initial);
    assert(actions::reset(&api,2012500,*rows[1].change));
    assert(grade.instance_uid==42 && grade.revision==8 && grade.tint==defaults.tint);
    rows.clear();
    assert(actions::list_changes(&api,2012500,rows) && rows.empty());
    std::printf("[PASS] Shortcut lookup, current defaults, stale selection, data identity and old host guards\n");
}

void test_pinyin_initials() {
    using namespace qfx;
    assert(build_pinyin_initials(L"\u6A21\u7CCA") == "mh");                 // 模糊
    assert(build_pinyin_initials(L"\u52A8\u611F\u6A21\u7CCA") == "dgmh");   // 动感模糊
    assert(build_pinyin_initials(L"\u80F6\u7247\u5149\u6655") == "jpgy");   // 胶片光晕
    assert(build_pinyin_initials(L"\u6B8B\u5F71\u4E0E\u72EC\u7ACB\u5316\u5EF6\u8FDF") == "cyydlhyc"); // 残影与独立化延迟
    assert(build_pinyin_initials(L"\u7C92\u5B50") == "lz");                 // 粒子
    assert(build_pinyin_initials(L"\u6587\u5B57\u52A8\u6548") == "wzdx");   // 文字动效
    assert(build_pinyin_initials(L"\u7269\u7406\u5F39\u7C27") == "wlth");   // 物理弹簧
    assert(build_pinyin_initials(L"\u8D34\u56FE") == "tt");                 // 贴图
    assert(build_pinyin_initials(L"\u56FE\u6587") == "tw");                 // 图文
    assert(build_pinyin_initials(L"\u5B57\u7B26") == "zf");                 // 字符
    assert(build_pinyin_initials(L"\u589E\u76CA") == "zy");                 // 增益
    assert(build_pinyin_initials(L"\u9AA8\u9ABC") == "gg");                 // 骨骼 (non-L1 骼)
    assert(build_pinyin_initials(L"3D\u6E32\u67D3") == "3dxr");             // 3D渲染 (non-L1 渲)
    assert(build_pinyin_initials(L"\u6726\u80E7\u9608\u503C") == "mlyz");   // 朦胧阈值 (non-L1 朦胧阈)
    assert(build_pinyin_initials(L"\u8865\u5E27\u62A0\u50CF") == "bzkx");   // 补帧抠像 (non-L1 帧)
    std::printf("[PASS] Pinyin initial mapping (GB2312 + non-L1 VFX overrides)\n");
}

void test_aul2_script_preset_and_ranking(const fs::path& repo_root) {
    using namespace qfx;

    CatalogIndex index;
    EDIT_HANDLE live{};
    live.enum_effect_name = [](void* ctx, void (*emit)(void*, LPCWSTR, int, int)) {
        emit(ctx, L"ColorIO_ACES", 0, 0);
        emit(ctx, L"GfxCore::Dispatch", 0, 0);
    };
    index.rebuild({ repo_root }, &live, L"\u7B80\u4F53\u4E2D\u6587");
    const auto& st = index.stats();

    std::printf(
        "[INFO] Indexed %zu items (filters=%zu, objects=%zu, camera=%zu, scene=%zu, plugins=%zu, presets=%zu, hidden_skipped=%zu) in %.2f ms\n",
        st.total_items, st.filter_count, st.object_count, st.camera_count,
        st.scene_count, st.plugin_count, st.preset_count, st.hidden_skipped, st.scan_ms);

    assert(st.total_items >= 150);
    assert(st.filter_count >= 50);
    assert(st.object_count >= 15);
    assert(st.plugin_count >= 25);
    std::unordered_set<std::wstring> preset_names;
    for (const auto* folder : {L"Alias", L"Preset"}) {
        if (!fs::is_directory(repo_root / folder)) continue;
        for (const auto& file : fs::recursive_directory_iterator(repo_root / folder)) {
            if (!file.is_regular_file() || _wcsicmp(file.path().extension().c_str(), L".object") != 0) continue;
            auto stem = file.path().stem().wstring();
            for (auto& ch : stem) ch = static_cast<wchar_t>(std::towlower(ch));
            preset_names.insert(stem);
        }
    }
    assert(st.preset_count >= 8 && st.preset_count == preset_names.size());
    assert(st.hidden_skipped >= 5); // ColorIO_ACES + hidden sections in @Aul2Box_Audio / @Aul2Box_Classic

    // Verify localized Script2 item present & exact effect_name preserved
    bool found_motion_blur = false;
    bool found_hidden_colorio_script = false;
    bool found_bpm = false;
    for (const auto& item : index.items()) {
        if (item.effect_name == L"BPM同期MAD@Aul2Box_Audio") {
            found_bpm = true;
            assert(item.display_zh == L"BPM 同步" && item.category == L"Aul2Box\\实用工具");
        }
        if (item.effect_name == L"\u52D5\u611F\u30D6\u30E9\u30FC@Aul2Box_Blur") { // 動感ブラー@Aul2Box_Blur
            found_motion_blur = true;
            assert(item.display_zh == L"\u52A8\u611F\u6A21\u7CCA"); // 动感模糊
            assert(item.kind == ItemKind::FilterEffect);
            assert(!item.category.empty());
        }
        if (item.effect_name == L"ColorIO_ACES") {
            found_hidden_colorio_script = true;
        }
    }
    assert(found_motion_blur);
    assert(found_bpm);
    assert(!found_hidden_colorio_script); // Must be excluded by --hidemenu!
    CatalogIndex legacy;
    legacy.rebuild({ repo_root }, &live, L"简体中文", true);
    assert(legacy.stats().hidden_skipped == 0 && legacy.items().size() > index.items().size());
    size_t legacy_hits = 0;
    for (const auto& it : legacy.items()) {
        if (it.effect_name == L"ColorIO_ACES") ++legacy_hits;
        assert(it.effect_name != L"GfxCore::Dispatch");
    }
    assert(legacy_hits == 1);

    // Verify Pinyin ranking for 'mh', 'dgmh', 'gy', 'cy', 'lz', 'wz', 'wl'
    {
        auto r_dgmh = rank_catalog(index.items(), L"dgmh", FilterMode::All, {});
        assert(!r_dgmh.empty());
        assert(index.items()[r_dgmh[0].item_index].effect_name == L"\u52D5\u611F\u30D6\u30E9\u30FC@Aul2Box_Blur");

        auto r_mh = rank_catalog(index.items(), L"mh", FilterMode::All, {});
        assert(!r_mh.empty());
        // Exact Pinyin match '模糊' should rank #1
        assert(index.items()[r_mh[0].item_index].display_zh == L"\u6A21\u7CCA");

        auto r_gy = rank_catalog(index.items(), L"gy", FilterMode::All, {});
        assert(!r_gy.empty());
        bool has_halation = false;
        for (size_t i = 0; i < std::min<size_t>(r_gy.size(), 10); ++i) {
            if (index.items()[r_gy[i].item_index].display_zh.find(L"\u5149\u6655") != std::wstring::npos) {
                has_halation = true;
                break;
            }
        }
        assert(has_halation);

        auto r_lz = rank_catalog(index.items(), L"lz", FilterMode::All, {});
        assert(!r_lz.empty());

        auto r_wl = rank_catalog(index.items(), L"wl", FilterMode::All, {});
        assert(!r_wl.empty());

        // Prefix filter tests: '@' objects only, '#' presets only, '!' plugins only
        auto r_obj = rank_catalog(index.items(), L"@", FilterMode::All, {});
        assert(!r_obj.empty());
        for (const auto& r : r_obj) {
            const auto& it = index.items()[r.item_index];
            assert(it.kind == ItemKind::CustomObject || it.is_input_object);
        }

        auto r_pre = rank_catalog(index.items(), L"#", FilterMode::All, {}, st.preset_count);
        assert(r_pre.size() == st.preset_count);
        for (const auto& r : r_pre) {
            assert(index.items()[r.item_index].kind == ItemKind::PresetObject);
        }

        auto r_plg = rank_catalog(index.items(), L"!aces", FilterMode::All, {});
        assert(!r_plg.empty());
        assert(index.items()[r_plg[0].item_index].kind == ItemKind::NativePlugin);

        // Edge cases: max_results == 0, SIZE_MAX overflow safety, full-width space / tab multi-token query
        assert(rank_catalog(index.items(), L"mh", FilterMode::All, {}, 0).empty());
        auto r_huge_cap = rank_catalog(index.items(), L"dgmh", FilterMode::All, {}, SIZE_MAX);
        assert(!r_huge_cap.empty());
        auto r_fw_space = rank_catalog(index.items(), L"\u52A8\u611F\u3000\u6A21\u7CCA", FilterMode::All, {});
        assert(!r_fw_space.empty());
        assert(index.items()[r_fw_space[0].item_index].effect_name == L"\u52D5\u611F\u30D6\u30E9\u30FC@Aul2Box_Blur");
    }

    // Verify default sort order (empty query, no MRU): FilterEffect FIRST, NativePlugin LAST!
    {
        auto r_default = rank_catalog(index.items(), L"", FilterMode::All, {}, 1000);
        assert(!r_default.empty());
        assert(index.items()[r_default.front().item_index].kind == ItemKind::FilterEffect);
        assert(index.items()[r_default.back().item_index].kind == ItemKind::NativePlugin);

        int prev_priority = 999;
        for (const auto& r : r_default) {
            const int pri = default_kind_rank_score(index.items()[r.item_index].kind);
            assert(pri <= prev_priority);
            prev_priority = pri;
        }
        std::printf("[PASS] Default sort order (FilterEffect first, NativePlugin last)\n");
    }

    // Verify folder grouping & expand/collapse state machine
    {
        std::unordered_map<std::wstring, bool> overrides;
        size_t total_items = 0;
        auto rows = build_folder_display_rows(index.items(), FilterMode::All, overrides, {}, &total_items);
        assert(!rows.empty());
        assert(total_items == index.items().size());

        // First folder must be a FilterEffect folder and expanded by default
        assert(rows.front().is_folder);
        assert(rows.front().folder_kind == ItemKind::FilterEffect);
        assert(rows.front().expanded == true);

        // Last row must be the collapsed "原生插件" folder header (VERY BOTTOM & collapsed!)
        assert(rows.back().is_folder);
        assert(rows.back().folder_key == L"F:PLUGIN");
        assert(rows.back().folder_kind == ItemKind::NativePlugin);
        assert(rows.back().expanded == false);
        assert(rows.back().folder_count == st.plugin_count);

        // Presets appear before the native plugin folder.
        size_t preset_hdr_pos = rows.size();
        size_t plugin_hdr_pos = rows.size();
        for (size_t i = 0; i < rows.size(); ++i) {
            if (rows[i].is_folder && rows[i].folder_key == L"F:PRESET") {
                preset_hdr_pos = i;
                assert(rows[i].folder_count == st.preset_count);
                assert(rows[i].expanded == true);
            }
            if (rows[i].is_folder && rows[i].folder_key == L"F:PLUGIN") {
                plugin_hdr_pos = i;
            }
        }
        assert(preset_hdr_pos < plugin_hdr_pos);
        assert(plugin_hdr_pos == rows.size() - 1);

        // Expand F:PLUGIN via override -> plugin children appear after F:PLUGIN header
        overrides[L"F:PLUGIN"] = true;
        auto rows_exp = build_folder_display_rows(index.items(), FilterMode::All, overrides, {});
        assert(rows_exp.size() == rows.size() + st.plugin_count);
        assert(!rows_exp.back().is_folder);
        assert(index.items()[rows_exp.back().item_index].kind == ItemKind::NativePlugin);

        // Collapse first folder -> shrinks by its folder_count
        const std::wstring first_key = rows.front().folder_key;
        const size_t first_cnt = rows.front().folder_count;
        overrides.clear();
        overrides[first_key] = false;
        auto rows_col = build_folder_display_rows(index.items(), FilterMode::All, overrides, {});
        assert(rows_col.size() + first_cnt == rows.size());

        // Dedicated FilterMode::Plugins auto-expands F:PLUGIN without needing override
        auto rows_plg_tab = build_folder_display_rows(index.items(), FilterMode::Plugins, {}, {});
        assert(rows_plg_tab.size() == 1 + st.plugin_count);
        assert(rows_plg_tab[0].is_folder && rows_plg_tab[0].expanded == true);

        // Folder browsing is not subject to the keyword search cap.
        auto rows_pre_tab = build_folder_display_rows(index.items(), FilterMode::Presets, {}, {});
        assert(rows_pre_tab.size() == 1 + st.preset_count);
        assert(rows_pre_tab[0].is_folder && rows_pre_tab[0].expanded == true);

        std::printf("[PASS] Collapsible folder hierarchy & expand/collapse state machine\n");
    }

    // Verify MRU boost moves a chosen item above non-MRU ties
    {
        const std::wstring target = L"\u52D5\u611F\u30D6\u30E9\u30FC@Aul2Box_Blur";
        index.record_mru(target);
        auto r_empty = rank_catalog(index.items(), L"", FilterMode::All, index.mru_ranks());
        assert(!r_empty.empty());
        assert(index.items()[r_empty[0].item_index].effect_name == target);
    }

    // Verify Preset deduplication across Alias\ and Preset\ (Alias\ wins, 0 duplicates!)
    {
        const fs::path tmp_root = fs::temp_directory_path() /
            (L"quickfx_unit_" + std::to_wstring(GetCurrentProcessId()) + L"_" + std::to_wstring(GetTickCount64()));
        std::error_code ec;
        assert(fs::create_directory(tmp_root, ec));

        assert(CatalogIndex::sanitize_preset_filename(L"  My:Bad/Name*?.object ") == L"My_Bad_Name__");
        assert(CatalogIndex::sanitize_preset_filename(L".object") == L"QuickFX_Preset");
        assert(CatalogIndex::sanitize_preset_filename(L"CON") == L"_CON");
        assert(CatalogIndex::sanitize_preset_filename(L"nul.txt") == L"_nul.txt");
        assert(CatalogIndex::sanitize_preset_filename(L"COM1") == L"_COM1");
        assert(CatalogIndex::sanitize_preset_filename(L"lpt9") == L"_lpt9");
        {
            const std::wstring long_dot = std::wstring(95, L'a') + L".extra";
            const std::wstring san = CatalogIndex::sanitize_preset_filename(long_dot);
            assert(san.size() <= 96 && !san.empty() && san.back() != L'.' && san.back() != L' ');
        }

        // Verify Lua long-bracket comments (--[=[ ... ]=]) and indented --[[ ... ]] do not emit fake sections
        {
            const fs::path script_dir = tmp_root / L"Script";
            fs::create_directories(script_dir, ec);
            const std::string lua_pack =
                "@RealEffect\r\n"
                "--label:Aul2Box\\Test\r\n"
                "--[=[\r\n"
                "@FakeInLongBracket\r\n"
                "]=]\r\n"
                "  --[[\r\n"
                "@FakeInIndentedBlock\r\n"
                "  ]]\r\n"
                "local x = 1\r\n";
            HANDLE hs = CreateFileW((script_dir / L"@CommentTest.anm2").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            assert(hs != INVALID_HANDLE_VALUE);
            DWORD wr = 0;
            WriteFile(hs, lua_pack.data(), static_cast<DWORD>(lua_pack.size()), &wr, nullptr);
            CloseHandle(hs);

            CatalogIndex comment_idx;
            comment_idx.rebuild({ tmp_root });
            bool saw_real = false;
            for (const auto& it : comment_idx.items()) {
                if (it.effect_name == L"RealEffect@CommentTest") saw_real = true;
                assert(it.effect_name != L"FakeInLongBracket@CommentTest");
                assert(it.effect_name != L"FakeInIndentedBlock@CommentTest");
            }
            assert(saw_real);
        }

        const std::string alias_body =
            "[Object]\r\nframe=0,119\r\n[Object.0]\r\neffect.name=\xE5\x9B\xB3\xE5\xBD\xA2\r\n";
        fs::path saved_path;
        assert(CatalogIndex::save_object_alias_file(tmp_root, L"DupPreset", alias_body, saved_path));
        assert(fs::exists(saved_path));

        // Create an identical-name copy in Preset\Aul2Box\DupPreset.object + a unique preset in Preset\Aul2Box\OnlyPreset.object
        const fs::path preset_dir = tmp_root / L"Preset" / L"Aul2Box";
        fs::create_directories(preset_dir, ec);
        {
            HANDLE h1 = CreateFileW((preset_dir / L"DupPreset.object").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            assert(h1 != INVALID_HANDLE_VALUE);
            DWORD wr = 0;
            WriteFile(h1, alias_body.data(), static_cast<DWORD>(alias_body.size()), &wr, nullptr);
            CloseHandle(h1);

            HANDLE h2 = CreateFileW((preset_dir / L"OnlyPreset.object").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            assert(h2 != INVALID_HANDLE_VALUE);
            WriteFile(h2, alias_body.data(), static_cast<DWORD>(alias_body.size()), &wr, nullptr);
            CloseHandle(h2);
        }

        std::string read_back;
        assert(CatalogIndex::read_utf8_file(saved_path, read_back));
        assert(read_back == alias_body);

        // Refresh presets: must find EXACTLY 2 (DupPreset from Alias\ + OnlyPreset from Preset\), 0 duplicates!
        index.refresh_presets_only({ tmp_root });
        assert(index.stats().preset_count == 2);

        bool dup_from_alias = false;
        bool only_from_preset = false;
        for (const auto& it : index.items()) {
            if (it.kind != ItemKind::PresetObject) continue;
            if (it.effect_name == L"DupPreset") {
                assert(it.category.find(L"Alias") == 0);
                dup_from_alias = true;
            }
            if (it.effect_name == L"OnlyPreset") {
                assert(it.category.find(L"Preset") == 0);
                only_from_preset = true;
            }
        }
        assert(dup_from_alias && only_from_preset);

        fs::path copy_path;
        assert(CatalogIndex::save_object_alias_file(tmp_root, L"DupPreset.object", "new", copy_path));
        assert(copy_path.filename() == L"DupPreset (2).object");
        assert(CatalogIndex::read_utf8_file(copy_path, read_back) && read_back == "new");
        assert(CatalogIndex::read_utf8_file(saved_path, read_back) && read_back == alias_body);

        fs::remove_all(tmp_root, ec);
        std::printf("[PASS] Preset deduplication across Alias\\ and Preset\\ (Alias\\ preferred, 0 duplicates)\n");
    }

    std::printf("[PASS] .aul2 localization, Script2 --hidemenu filtering, .object presets, and fuzzy/MRU ranking\n");
}

void test_dll_exports_and_lifecycle(const std::wstring& dll_path, DWORD version) {
    g_menu_edit_count=g_menu_object_count=g_menu_layer_count=g_event_count=g_window_client_count=0;
    static int commands=0;
    commands=0;
    HMODULE mod = LoadLibraryW(dll_path.c_str());
    assert(mod != nullptr);

    using RequiredVersionFn      = DWORD (*)();
    using GetCommonPluginTableFn = COMMON_PLUGIN_TABLE* (*)();
    using InitializePluginFn     = bool (*)(DWORD);
    using UninitializePluginFn   = void (*)();
    using RegisterPluginFn       = void (*)(HOST_APP_TABLE*);
    using InitializeLoggerFn     = void (*)(LOG_HANDLE*);
    using InitializeConfigFn     = void (*)(CONFIG_HANDLE*);

    auto fn_req    = reinterpret_cast<RequiredVersionFn>(GetProcAddress(mod, "RequiredVersion"));
    auto fn_common = reinterpret_cast<GetCommonPluginTableFn>(GetProcAddress(mod, "GetCommonPluginTable"));
    auto fn_init   = reinterpret_cast<InitializePluginFn>(GetProcAddress(mod, "InitializePlugin"));
    auto fn_uninit = reinterpret_cast<UninitializePluginFn>(GetProcAddress(mod, "UninitializePlugin"));
    auto fn_reg    = reinterpret_cast<RegisterPluginFn>(GetProcAddress(mod, "RegisterPlugin"));
    auto fn_log    = reinterpret_cast<InitializeLoggerFn>(GetProcAddress(mod, "InitializeLogger"));
    auto fn_cfg    = reinterpret_cast<InitializeConfigFn>(GetProcAddress(mod, "InitializeConfig"));

    assert(fn_req != nullptr);
    assert(fn_common != nullptr);
    assert(fn_init != nullptr);
    assert(fn_uninit != nullptr);
    assert(fn_reg != nullptr);
    assert(fn_log != nullptr);
    assert(fn_cfg != nullptr);

    assert(fn_req() >= 2003500);
    COMMON_PLUGIN_TABLE* tbl = fn_common();
    assert(tbl != nullptr);
    assert(tbl->name != nullptr && tbl->name[0] != L'\0');
    assert(tbl->information != nullptr && tbl->information[0] != L'\0');

    // Run full plugin lifecycle against a mock HOST_APP_TABLE
    g_mock_edit = EDIT_HANDLE{};
    g_mock_edit.get_host_app_window = &mock_get_host_hwnd;
    g_mock_edit.execute_shortcut = [](LPCWSTR name) {
        assert(!std::wcscmp(name,L"編集:次のフレームに移動"));
        ++commands;
        return true;
    };

    HOST_APP_TABLE host{};
    host.set_plugin_information  = &mock_set_info;
    host.create_edit_handle      = &mock_create_edit;
    host.register_edit_menu      = &mock_reg_edit_menu;
    host.register_object_menu    = &mock_reg_obj_menu;
    host.register_layer_menu     = &mock_reg_layer_menu;
    host.register_window_client  = &mock_reg_window_client;
    host.register_event_listener = &mock_reg_event;

    auto fn_open_cc = reinterpret_cast<bool(*)(int, HWND)>(GetProcAddress(mod, "Aul2Box_OpenControlCenter"));
    auto fn_ctrl    = reinterpret_cast<bool(*)(int, int, wchar_t*, int)>(GetProcAddress(mod, "Aul2Box_PluginControl"));
    assert(fn_open_cc != nullptr);
    assert(fn_ctrl != nullptr);

    const auto test_root = fs::temp_directory_path() /
        (L"quickfx_config_" + std::to_wstring(GetCurrentProcessId()) + L"_" + std::to_wstring(GetTickCount64()));
    assert(fs::create_directory(test_root));
    CONFIG_HANDLE cfg{};
    cfg.app_data_path = test_root.c_str();
    fn_cfg(&cfg);
    assert(fn_init(version) == true);
    fn_reg(&host);
    assert(g_menu_edit_count == 3);
    assert(g_menu_object_count == 2);
    assert(g_menu_layer_count == 1);
    assert(g_window_client_count == 1);
    assert(g_dock_name == L"Aul2Box QuickFX");
    assert(g_dock_hwnd != nullptr && IsWindow(g_dock_hwnd));
    assert(g_event_count == 1);
    HWND center_hwnd = nullptr;
    EnumThreadWindows(GetCurrentThreadId(), [](HWND window, LPARAM out) -> BOOL {
        wchar_t name[128]{};
        if (GetClassNameW(window, name, 128) && wcscmp(name, L"Aul2Box_ControlCenter_WndV1") == 0)
            *reinterpret_cast<HWND*>(out) = window;
        return TRUE;
    }, reinterpret_cast<LPARAM>(&center_hwnd));
    assert(center_hwnd != nullptr);

    // Regression test: opening Control Center from a worker thread (simulating EDIT_SECTION)
    // while the UI thread is blocked waiting on that worker MUST NOT deadlock!
    {
        struct WorkerCtx { bool(*fn)(int, HWND); bool ok; };
        WorkerCtx wctx{ fn_open_cc, false };
        HANDLE th = CreateThread(nullptr, 0, [](LPVOID p) -> DWORD {
            auto* c = static_cast<WorkerCtx*>(p);
            c->ok = c->fn(-1, nullptr);
            return 0;
        }, &wctx, 0, nullptr);
        assert(th != nullptr);
        const DWORD wait_rc = WaitForSingleObject(th, 2000);
        CloseHandle(th);
        assert(wait_rc == WAIT_OBJECT_0 && wctx.ok);
        MSG msg{};
        while (PeekMessageW(&msg, center_hwnd, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        ShowWindow(center_hwnd, SW_HIDE);
    }

    wchar_t status_buf[256] = {};
    assert(fn_ctrl(0, 0, status_buf, 256) == true);
    assert(status_buf[0] != L'\0');
    const auto ini = test_root / L"Aul2Box" / L"settings.ini";
    assert(WritePrivateProfileStringW(L"QuickFX", L"default_filter", L"3", ini.c_str()));
    assert(WritePrivateProfileStringW(L"QuickFX", L"max_results", L"20", ini.c_str()));
    assert(WritePrivateProfileStringW(L"QuickFX", L"show_hidden", L"1", ini.c_str()));
    assert(fn_ctrl(1, 0, status_buf, 256) == true);
    MSG msg{};
    bool got_options = false, dirty = false;
    while (PeekMessageW(&msg, nullptr, qfx::WM_QFX_MARK_DIRTY, qfx::WM_QFX_SEARCH_OPTIONS, PM_REMOVE)) {
        if (msg.message == qfx::WM_QFX_SEARCH_OPTIONS)
            got_options = msg.wParam == 3 && msg.lParam == 20;
        if (msg.message == qfx::WM_QFX_MARK_DIRTY) dirty = true;
        DispatchMessageW(&msg);
    }
    assert(got_options && dirty);
    // Exercise the compiled dock (including a non-All default tab).
    HWND search=FindWindowExW(g_dock_hwnd,nullptr,L"Edit",nullptr);
    assert(search);
    SetWindowTextW(search,L">Next frame");
    SendMessageW(search,WM_KEYDOWN,VK_RETURN,0);
    assert(commands==(version>=2012500 ? 1 : 0));
    SetWindowTextW(search,L"?");
    SetWindowTextW(search,L"");
    assert(fn_ctrl(4, 0, nullptr, 0) && !fn_ctrl(3, 0, nullptr, 0));

    fn_uninit();
    FreeLibrary(mod);
    fs::remove_all(test_root);
    std::printf("[PASS] QuickFX.aux2 DLL export table & full Initialize/Register/Uninitialize lifecycle\n");
}

void test_control_metadata_and_reset_failure() {
    // 1. Metadata drives live capability across all 46 settings (no row-number hardcoding)
    for (int p = 0; p < aul2box_ctrl::kPluginCount; ++p) {
        for (int s = 0; s < aul2box_ctrl::kAllPlugins[p].setting_count; ++s) {
            assert(aul2box_ctrl::is_setting_live(p, s) == true);
        }
    }
    // ParticleFX default max_particles_k must preserve 1M-particle scenes by default
    assert(aul2box_ctrl::kSettingsParticleFX[1].def_val == 1024);

    // 2. Verify reset_plugin_defaults returns true on writable INI and false on read-only INI
    const auto iso = fs::temp_directory_path() /
        (L"qfx_reset_test_" + std::to_wstring(GetCurrentProcessId()) + L"_" + std::to_wstring(GetTickCount64()));
    std::error_code ec;
    assert(fs::create_directories(iso, ec));
    aul2box_ctrl::set_app_data_path(iso.c_str());

    assert(aul2box_ctrl::write_setting(aul2box_ctrl::kPluginQuickFX, 4, 42));
    assert(aul2box_ctrl::read_setting(aul2box_ctrl::kPluginQuickFX, 4) == 42);
    assert(aul2box_ctrl::read_int(L"QuickFX", L"max_results", 77, 100, 10) == 77); // inverted bounds guard
    assert(aul2box_ctrl::reset_plugin_defaults(aul2box_ctrl::kPluginQuickFX) == true);
    assert(aul2box_ctrl::read_setting(aul2box_ctrl::kPluginQuickFX, 4) == 80);

    // Lock settings.ini as read-only and confirm reset_plugin_defaults reports failure cleanly
    const auto ini_path = aul2box_ctrl::get_settings_ini_path();
    assert(SetFileAttributesW(ini_path.c_str(), FILE_ATTRIBUTE_READONLY) != FALSE);
    assert(aul2box_ctrl::reset_plugin_defaults(aul2box_ctrl::kPluginQuickFX) == false);
    assert(SetFileAttributesW(ini_path.c_str(), FILE_ATTRIBUTE_NORMAL) != FALSE);

    fs::remove_all(iso, ec);
    std::printf("[PASS] Control Center metadata & reset_plugin_defaults write-failure propagation\n");
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "Usage: test_quickfx.exe <path-to-QuickFX.aux2> <repo-root>\n");
        return 2;
    }

    const std::wstring dll_path  = argv[1];
    const fs::path     repo_root = argv[2];

    test_pinyin_initials();
    test_host_actions();
    test_aul2_script_preset_and_ranking(repo_root);
    test_control_metadata_and_reset_failure();
    test_dll_exports_and_lifecycle(dll_path,2012400);
    test_dll_exports_and_lifecycle(dll_path,2012500);

    std::printf("=== ALL QUICKFX VERIFICATION TESTS PASSED ===\n");
    return 0;
}

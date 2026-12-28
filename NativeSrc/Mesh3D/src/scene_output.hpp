#pragma once
#include <cstring>
#include "common_mesh3d.hpp"
#include "layer_blend.hpp"
#include "script_layers.hpp"

namespace mesh3d::scene_output {
inline constexpr wchar_t control[]=L"グループ制御";
inline constexpr wchar_t output[]=L"GfxCore Layer Output";
inline constexpr wchar_t standard[]=L"標準描画";
inline constexpr DWORD minimum_host=2011800;

// Restrict admission to built-in effects which produce an object image
// before the enclosing group runs. Controls, virtual buffers, temporal
// effects and third-party script callbacks have different ownership rules.
inline bool stock_image_filter(std::wstring_view name) noexcept {
    static constexpr std::wstring_view names[]={
        L"色調補正",L"ぼかし",L"単色化",L"縁取り",L"モザイク",L"色ずれ",
        L"グラデーション",L"特定色域変換",L"クロマキー",L"ルミナンスキー",L"カラーキー",L"エッジ抽出",
        L"クリッピング",L"斜めクリッピング",L"扇クリッピング",L"マスク",L"リサイズ",L"領域拡張",
        L"レンズブラー",L"放射ブラー",L"方向ブラー",L"境界ぼかし",L"シャープ",L"ノイズ除去",
        L"グロー",L"発光",L"閃光",L"拡散光",L"ドロップシャドウ",L"凸エッジ",
        L"拡張色調補正",L"グラデーションマップ",L"インターレース解除",L"ノイズ",
        L"波紋",L"ラスター",L"極座標変換",L"ディスプレイスメントマップ",L"画像ループ",
        L"フェード",L"ワイプ",L"振動",L"座標",L"拡大率",L"透明度",L"回転",
        L"オブジェクト分割",
        // The built-in script.anm2 entries below change pose or image
        // without consuming the object's standard output via draw/drawpoly.
        L"震える",L"振り子",L"弾む",
        L"座標の拡大縮小(個別オブジェクト)",L"ランダム方向から登場",L"拡大縮小して登場",
        L"ランダム間隔で落ちながら登場",L"弾んで登場",L"広がって登場",
        L"起き上がって登場",L"何処からともなく登場",L"反復移動",
        L"座標の回転(個別オブジェクト)",L"点滅",L"点滅して登場",
        L"揺らぎ"
    };
    for (auto candidate:names) if (name==candidate) return true;
    return false;
}

// Only a bare group with this single, enabled filter can terminate a child's
// drawing. A user can disable it, or add another effect, at any time.
inline bool is_bridge(const EDIT_SECTION& e,OBJECT_HANDLE group,EFFECT_HANDLE caller) {
    if (!group || !caller || !e.find_effect || !e.get_effect_enable || !e.get_effect_list ||
        !e.get_object_layer_frame || e.get_object_layer_frame(group).layer!=0) return false;
    auto owner=e.find_effect(group,control);
    EFFECT_HANDLE items[3]{};
    return owner && e.find_effect(group,output)==caller &&
        e.get_effect_enable(owner) && e.get_effect_enable(caller) &&
        e.get_effect_list(group,items,3)==2 && items[0]==owner && items[1]==caller;
}

// Keep automatic insertion and the draw-time check in sync. A scene
// containing only unsupported effects must not be dirtied on open.
inline bool eligible_media(const EDIT_SECTION& e,OBJECT_HANDLE h,int& blend,bool* split=nullptr) {
    if (!e.find_effect || !e.get_effect_list || !e.get_effect_enable || !e.get_effect_name ||
        !e.get_effect_type_flag || !e.get_effect_item_value) return false;
    auto out=e.find_effect(h,standard);
    if (!out || !e.get_effect_enable(out)) return false;
    blend=parse_layer_blend(e.get_effect_item_value(out,L"合成モード"));
    if (blend<0) return false;
    // Only the returned prefix is valid. Avoid clearing 1 KiB of unused
    // handles on every frame. A full array may be a truncated effect chain.
    EFFECT_HANDLE items[128];
    const int count=e.get_effect_list(h,items,128);
    if (count<2 || count>=128) return false;
    bool input=false,found_output=false,individual=false;
    for (int i=0;i<count;++i) {
        auto effect=items[i];
        if (!effect) return false;
        if (effect==out) {found_output=true;continue;}
        if (!e.get_effect_enable(effect)) continue;
        int type=0,flags=0;
        if (!e.get_effect_type_flag(effect,&type,&flags)) return false;
        if (!(flags&EDIT_HANDLE::EFFECT_FLAG_VIDEO)) continue;
        auto name=e.get_effect_name(effect);
        // AviUtl finishes these stock, image-only effects before the group
        // callback. Do not guess the order of arbitrary third-party filters.
        if (type==EDIT_HANDLE::EFFECT_TYPE_FILTER && name && (stock_image_filter(name) || script_image_filter(name))) {
            // These effects may produce one callback per image part.
            // Only admit one split in a chain. The draw callback verifies
            // the individual index, source and pose before consuming it.
            bool multiple=!std::wcscmp(name,L"オブジェクト分割");
            if (!std::wcscmp(name,L"ドロップシャドウ")) {
                auto separate=e.get_effect_item_value(effect,L"影を別オブジェクトで描画");
                if (!separate) return false;
                multiple=!std::strcmp(separate,"1");
                if (!multiple && std::strcmp(separate,"0")) return false;
            } else if (!std::wcscmp(name,L"画像ループ")) {
                auto separate=e.get_effect_item_value(effect,L"個別オブジェクト");
                multiple=separate && !std::strcmp(separate,"1");
                if (separate && !multiple && std::strcmp(separate,"0")) return false;
            }
            if (multiple && individual) return false;
            individual|=multiple;
            continue;
        }
        if (input || type!=EDIT_HANDLE::EFFECT_TYPE_INPUT) return false;
        if (!name || (std::wcscmp(name,L"図形") && std::wcscmp(name,L"画像ファイル") &&
            std::wcscmp(name,L"動画ファイル") && std::wcscmp(name,L"テキスト") &&
            std::wcscmp(name,L"シーン") && std::wcscmp(name,L"音声波形表示") && !script_image_input(name))) return false;
        if (!std::wcscmp(name,L"テキスト")) {
            auto separate=e.get_effect_item_value(effect,L"文字毎に個別オブジェクト");
            if (separate && !std::strcmp(separate,"1")) {
                if (individual) return false;
                individual=true;
            } else if (separate && std::strcmp(separate,"0")) return false;
        }
        input=true;
    }
    if (split) *split=individual;
    return input && found_output;
}

// Masks and layers skipped by an out-of-order camera callback must be
// single images. A split callback belongs to one part, not the entire layer.
inline bool single_media(const EDIT_SECTION& e,OBJECT_HANDLE h,int& blend) {
    bool split=false;
    return eligible_media(e,h,blend,&split) && !split;
}

uint64_t output_generation() noexcept;
void start(HOST_APP_TABLE* host);
void project_changed() noexcept;
void stop() noexcept;
} // namespace mesh3d::scene_output

#pragma once
#include <charconv>
#include <cstring>
#include "common_mesh3d.hpp"
#include "layer_blend.hpp"
#include "script_layers.hpp"
#include "../../PublicSDK/inline_motion.hpp"
#include "../../PublicSDK/inline_effect.hpp"

namespace mesh3d::scene_output {
inline constexpr wchar_t control[]=L"グループ制御";
inline constexpr wchar_t output[]=L"GfxCore Layer Output";
inline constexpr wchar_t standard[]=L"標準描画";
inline constexpr wchar_t basic[]=L"基本出力";
inline constexpr DWORD minimum_host=2011800;

// These stock filters leave one image and pose without recursively
// drawing the remaining chain. This also holds when applied to a child
// from an inner group. Use the processed texture and live output pose.
inline bool group_image_filter(std::wstring_view name) noexcept {
    static constexpr std::wstring_view names[]={
        L"色調補正",L"ぼかし",L"単色化",L"縁取り",L"モザイク",L"色ずれ",
        L"グラデーション",L"特定色域変換",L"クロマキー",L"ルミナンスキー",L"カラーキー",L"エッジ抽出",
        L"クリッピング",L"斜めクリッピング",L"扇クリッピング",L"リサイズ",L"領域拡張",
        L"レンズブラー",L"放射ブラー",L"方向ブラー",L"境界ぼかし",L"シャープ",L"ノイズ除去",
        L"グロー",L"発光",L"閃光",L"拡散光",L"凸エッジ",
        L"拡張色調補正",L"グラデーションマップ",L"ノイズ",L"波紋",L"ラスター",L"極座標変換",
        L"振動",L"座標",L"拡大率",L"透明度",L"回転",L"枠線",L"ローテーション",
        L"マスク",L"フェード",L"ワイプ"
    };
    for (auto candidate:names) if (name==candidate) return true;
    return false;
}

// Restrict admission to built-in effects which produce an object image
// before the enclosing group runs. Controls, virtual buffers, temporal
// effects and third-party script callbacks have different ownership rules.
inline bool stock_image_filter(std::wstring_view name) noexcept {
    if (group_image_filter(name)) return true;
    static constexpr std::wstring_view names[]={
        L"ドロップシャドウ",L"インターレース解除",L"ディスプレイスメントマップ",L"画像ループ",
        L"オブジェクト分割",
        // Stock animations change pose or image. Any geometry in the last
        // five is rasterized by the script into its private tempbuffer,
        // leaving a single object image for the final draw.
        L"震える",L"振り子",L"弾む",
        L"座標の拡大縮小(個別オブジェクト)",L"ランダム方向から登場",L"拡大縮小して登場",
        L"ランダム間隔で落ちながら登場",L"弾んで登場",L"広がって登場",
        L"起き上がって登場",L"何処からともなく登場",L"反復移動",
        L"座標の回転(個別オブジェクト)",L"点滅",L"点滅して登場",
        L"揺らぎ",L"簡易変形",L"メッシュ変形",L"ミラー",L"リール回転",L"万華鏡"
    };
    for (auto candidate:names) if (name==candidate) return true;
    return false;
}

// These built-in .obj2 inputs create an object texture. Do not include
// generators which read the framebuffer, issue draws to the scene or
// invoke the remaining effect chain from inside a particle loop.
inline bool stock_image_input(std::wstring_view name) noexcept {
    return name==L"図形" || name==L"画像ファイル" || name==L"動画ファイル" ||
           name==L"シーン" || name==L"音声波形表示" ||
           name==L"集中線" || name==L"カウンター" || name==L"扇型" || name==L"多角形";
}

inline bool pose_script(const EDIT_SECTION& e,EFFECT_HANDLE effect) {
    // The host has already run this script. Only consume the resulting
    // live transform, never apply the motion a second time.
    const char* code=e.get_effect_item_value ? e.get_effect_item_value(effect,L"スクリプト") : nullptr;
    aul2box::motion::Program program;
    aul2box::inline_effect::Call call;
    return code && (aul2box::motion::Parser::compile(code,program) ||
                    aul2box::inline_effect::Call::parse(code,call));
}

inline bool image_filter(const EDIT_SECTION& e,EFFECT_HANDLE effect,std::wstring_view name,bool& split,bool* separate_shadow=nullptr) {
    if (name==L"スクリプト制御") return pose_script(e,effect);
    if (name==L"画面外から登場" || name==L"画面外から登場@ExEdit_Plus") {
        // Count >= 2 draws copies directly to the scene. Do not accept
        // animated values, even if the first key happens to be one.
        const auto n=e.get_effect_item_value(effect,L"数");
        return n && (!std::strcmp(n,"1") || !std::strcmp(n,"1.0") || !std::strcmp(n,"1.00"));
    }
    if (!stock_image_filter(name)) return name.find(L'@')!=std::wstring_view::npos && script_image_filter(name);
    // Each invocation receives the live image and pose of one part, even
    // after several splitters. Never derive a Cartesian product of counts.
    // A single split is enough to exclude the chain from whole-image masks.
    if (name==L"オブジェクト分割") split=true;
    if (name==L"ドロップシャドウ" || name==L"画像ループ") {
        const bool shadow=name==L"ドロップシャドウ";
        const auto separate=e.get_effect_item_value(effect,
            shadow ? L"影を別オブジェクトで描画" : L"個別オブジェクト");
        if (!separate) return !shadow;
        if (!std::strcmp(separate,"1")) {
            split=true;
            if (shadow && separate_shadow) *separate_shadow=true;
        }
        else if (std::strcmp(separate,"0")) return false;
    }
    return true;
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

// A nested group can apply filters to the child's image before it reaches
// the outer output. An explicit part-aware caller can also accept split
// callbacks. Keep output readers and direct drawing effects out.
inline bool image_group(const EDIT_SECTION& e,OBJECT_HANDLE group,bool* parts=nullptr,
                        bool* separate_shadow=nullptr) {
    if (!group || !e.find_effect || !e.get_effect_enable || !e.get_effect_list) return false;
    EFFECT_HANDLE items[128];
    const int count=e.get_effect_list(group,items,128);
    if (count<1 || count>=128 || !items[0] || items[0]!=e.find_effect(group,control) ||
        !e.get_effect_enable(items[0])) return false;
    for (int i=1;i<count;++i) {
        const auto effect=items[i];
        if (!effect) return false;
        if (!e.get_effect_enable(effect)) continue;
        int type=0, flags=0;
        if (!e.get_effect_name || !e.get_effect_type_flag ||
            !e.get_effect_type_flag(effect,&type,&flags) ||
            type!=EDIT_HANDLE::EFFECT_TYPE_FILTER || !(flags&EDIT_HANDLE::EFFECT_FLAG_VIDEO)) return false;
        const auto text=e.get_effect_name(effect);
        if (!text) return false;
        const std::wstring_view name(text);
        if (group_image_filter(name)) continue;
        if (name==L"スクリプト制御" && pose_script(e,effect)) continue;
        if (parts && name==L"オブジェクト分割") {
            *parts=true;
            continue;
        }
        // Accept shadow and repeat only with an explicit, static setting.
        const bool shadow=name==L"ドロップシャドウ";
        if ((!shadow && name!=L"画像ループ") || !e.get_effect_item_value) return false;
        const auto separate=e.get_effect_item_value(effect,
            shadow ? L"影を別オブジェクトで描画" : L"個別オブジェクト");
        if (!separate) return false;
        if (parts && !std::strcmp(separate,"1")) {
            *parts=true;
            if (shadow && separate_shadow) *separate_shadow=true;
        }
        else if (std::strcmp(separate,"0")) return false;
    }
    return true;
}

struct ImagePath {
    bool split=false;
    bool flat_only=false;
    bool group_split=false;
    bool group_shadow=false;
    bool media_shadow=false;
};

// Keep automatic insertion and the draw-time check in sync. A scene
// containing only unsupported effects must not be dirtied on open.
inline bool eligible_media(const EDIT_SECTION& e,OBJECT_HANDLE h,int& blend,ImagePath* path=nullptr) {
    if (!e.find_effect || !e.get_effect_list || !e.get_effect_enable || !e.get_effect_name ||
        !e.get_effect_type_flag || !e.get_effect_item_value) return false;
    auto out=e.find_effect(h,standard);
    // Basic Output has no 3D pose. It is common on framebuffer inputs.
    const bool basic_output=!out;
    if (!out) out=e.find_effect(h,basic);
    if (!out || !e.get_effect_enable(out)) return false;
    blend=parse_layer_blend(e.get_effect_item_value(out,L"合成モード"));
    if (blend<0) return false;
    // Only the returned prefix is valid. Avoid clearing 1 KiB of unused
    // handles on every frame. A full array may be a truncated effect chain.
    EFFECT_HANDLE items[128];
    const int count=e.get_effect_list(h,items,128);
    if (count<2 || count>=128) return false;
    bool input=false,found_output=false;
    ImagePath image{false,basic_output};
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
        if (type==EDIT_HANDLE::EFFECT_TYPE_FILTER && name) {
            if (!image_filter(e,effect,name,image.split,&image.media_shadow)) return false;
            continue;
        }
        if (input || type!=EDIT_HANDLE::EFFECT_TYPE_INPUT || !name) return false;
        // Preserve the host's evaluation order for readers of already
        // rendered content. Never use one as a coverage source or skip it
        // when extending a camera depth run across a gap.
        const std::wstring_view source(name);
        if (source==L"フレームバッファ" || source==L"直前オブジェクト" ||
            source==L"周辺ボケ光量") image.flat_only=true;
        else if (source==L"テキスト") {
            auto separate=e.get_effect_item_value(effect,L"文字毎に個別オブジェクト");
            if (separate && !std::strcmp(separate,"1")) {
                image.split=true;
            } else if (separate && std::strcmp(separate,"0")) return false;
        } else if (!stock_image_input(source) && !script_image_input(source)) return false;
        input=true;
    }
    if (path) *path=image;
    return input && found_output && !(image.flat_only && image.split);
}

// A skipped camera layer must be a single image. Only its own callbacks
// can supply the actual per-part poses in a split layer.
inline bool single_media(const EDIT_SECTION& e,OBJECT_HANDLE h,int& blend) {
    ImagePath path;
    return eligible_media(e,h,blend,&path) && !path.split && !path.flat_only;
}

// Both endpoints can contain parts when the group runs in the host's A8
// pass. It invokes the output once per part, and retains the accumulated
// alpha across calls. Never reconstruct an entire mask from a single part.
inline bool clip_member(const EDIT_SECTION& e,OBJECT_HANDLE h) {
    int blend;
    ImagePath path;
    return eligible_media(e,h,blend,&path) && !path.flat_only;
}

// Qualify the whole inner group before submitting the first piece. Coplanar
// pieces use the timeline layer key. Tilted or unknown splits stay together
// on the host because the individual poses are unavailable here.
inline bool parallel_group_planes(FILTER_PROC_VIDEO& video,OBJECT_HANDLE group,bool& cutout) {
    const auto& e=*video.edit;
    auto owner=e.find_effect(group,control);
    if (!owner || !e.get_object_flag || !video.get_output_image_param || !video.get_image_object)
        return false;
    const int first=e.get_object_layer_frame(group).layer+1;
    auto count=e.get_effect_item_value(owner,L"対象レイヤー数");
    if (!count || first<1 || first>65535) return false;
    const auto end=count+std::strlen(count);
    int layers=0;
    auto parsed=std::from_chars(count,end,layers);
    if (parsed.ec!=std::errc{} || parsed.ptr!=end || layers<=0 || layers>65536-first) return false;
    bool found=false,multiple=false,coincident=true,opaque=false;
    float plane=0;
    for (int i=first;i<first+layers;++i) {
        auto h=video.get_image_object(i,0);
        if (!h || !e.get_object_flag(h,OBJECT_FLAG_TYPE::ENABLE_GROUP)) continue;
        OBJECT_IMAGE_PARAM p{};
        int blend=0;
        if (e.get_object_layer_frame(h).layer!=i || !single_media(e,h,blend) || blend ||
            !video.get_output_image_param(h,0,&p,sizeof(p)) || p.rx || p.ry || p.cz ||
            !std::isfinite(p.z)) return false;
        if (!found) plane=p.z;
        else { multiple=true; coincident &= p.z==plane; }
        opaque |= p.alpha>=1.f;
        found=true;
    }
    // Split alpha-tested cards share the SDK sample mask at equal depth.
    cutout=multiple && coincident && opaque;
    return found;
}

uint64_t output_generation() noexcept;
void start(HOST_APP_TABLE* host);
void project_changed() noexcept;
void stop() noexcept;
} // namespace mesh3d::scene_output

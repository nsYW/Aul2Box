#pragma once
#include <string_view>

namespace mesh3d::scene_output {

// Only exact saved effect names. Each section leaves one object image.
// Aul2Box terminal passes defer to an eligible group in FinishScriptV1.
// The ExEdit_Plus versions only change the pose or source image.
// No dynamic filter invocation, framebuffer reads or direct draw helpers.
// Tools/host_regression/draw_cases.py checks the corresponding Lua sections.
inline bool script_image_filter(std::wstring_view name) noexcept {
    static constexpr std::wstring_view names[]={
        L"旧画像処理@Aul2Box_Classic",
        L"抗閃光発光@Aul2Box_Blur", L"CAS鮮鋭化@Aul2Box_Blur", L"光条星芒@Aul2Box_Blur",
        L"動感ブラー@Aul2Box_Blur", L"エッジ保持@Aul2Box_Blur",
        L"畳み込み核@Aul2Box_Blur", L"領域内処理@Aul2Box_Blur",
        L"減色と形態@Aul2Box_Color", L"ディザ二値@Aul2Box_Color",
        L"ハレーション@Aul2Box_Color", L"色域ミキサ@Aul2Box_Color", L"自動補正@Aul2Box_Color",
        L"レンズ歪み@Aul2Box_Lens", L"四点透視@Aul2Box_Lens",
        L"等角変形@Aul2Box_Lens", L"タイル配置@Aul2Box_Lens",
        L"2D間接光@Aul2Box_Light", L"体積光線@Aul2Box_Light", L"光刃@Aul2Box_Light",
        L"プラズマ弧@Aul2Box_Light", L"光学フレア@Aul2Box_Light",
        L"解析ワイプ@Aul2Box_Mask", L"特殊クリップ@Aul2Box_Mask", L"筆跡マスク@Aul2Box_Mask",
        L"油絵筆致@Aul2Box_Stylize", L"線画スケッチ@Aul2Box_Stylize",
        L"ピクセル整列@Aul2Box_Stylize", L"VHSテープ@Aul2Box_Stylize",
        L"クラフト加工@Aul2Box_Stylize", L"ペン版画調@Aul2Box_Stylize",
        L"引き延ばし@Aul2Box_Stylize", L"信号グリッチ@Aul2Box_Stylize",
        L"文字ビート@Aul2Box_Text", L"音リアクト@Aul2Box_Audio",
        L"震える@ExEdit_Plus", L"振り子@ExEdit_Plus", L"弾む@ExEdit_Plus",
        L"座標の拡大縮小(個別オブジェクト)@ExEdit_Plus", L"ランダム方向から登場@ExEdit_Plus",
        L"拡大縮小して登場@ExEdit_Plus", L"ランダム間隔で落ちながら登場@ExEdit_Plus",
        L"弾んで登場@ExEdit_Plus", L"広がって登場@ExEdit_Plus", L"起き上がって登場@ExEdit_Plus",
        L"何処からともなく登場@ExEdit_Plus", L"反復移動@ExEdit_Plus",
        L"座標の回転(個別オブジェクト)@ExEdit_Plus", L"点滅@ExEdit_Plus", L"点滅して登場@ExEdit_Plus"
    };
    for (auto candidate:names) if (name==candidate) return true;
    return false;
}

inline bool script_image_input(std::wstring_view name) noexcept {
    return name == L"色変換RGB@Aul2Box_Classic" ||
           name == L"インク飛沫@Aul2Box_GFX" ||
           name == L"和柄模様@Aul2Box_GFX" ||
           name == L"光学と質感@Aul2Box_GFX" ||
           name == L"カウンター@ExEdit_Plus" ||
           name == L"集中線@ExEdit_Plus" || name == L"扇型@ExEdit_Plus";
}

} // namespace mesh3d::scene_output

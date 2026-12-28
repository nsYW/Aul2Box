#pragma once
#include <string_view>

namespace mesh3d::scene_output {

// Compare the host's saved effect.name (section@bundle), never translated
// captions or bundle prefixes. These scripts leave one object image for
// standard output. Neither the script nor its helpers own the final draw.
inline bool script_image_filter(std::wstring_view name) noexcept {
    return name == L"旧画像処理@Aul2Box_Classic" ||
           name == L"体積光線@Aul2Box_Light" ||
           name == L"光刃@Aul2Box_Light" ||
           name == L"引き延ばし@Aul2Box_Stylize" ||
           name == L"文字ビート@Aul2Box_Text";
}

inline bool script_image_input(std::wstring_view name) noexcept {
    return name == L"色変換RGB@Aul2Box_Classic";
}

} // namespace mesh3d::scene_output

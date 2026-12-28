#pragma once

#include <string_view>

namespace mesh3d {

// BLEND_MODE in filter2.h. The edit API returns UTF-8 item values. Do not
// treat a missing item, an unknown mode or a virtual-buffer blend as normal.
inline int parse_layer_blend(const char* name) noexcept {
    if (!name) return -1;
    const std::string_view value{name};
    if (value.empty()) return 0;
    if (value.size() == 1 && value[0] >= '0' && value[0] <= '9') return value[0] - '0';
    if (value.size() == 2 && value[0] == '1' && value[1] >= '0' && value[1] <= '2')
        return 10 + (value[1] - '0');
    struct Entry { std::string_view project, script; };
    static constexpr Entry modes[] = {
        {"通常", "none"}, {"加算", "add"}, {"減算", "sub"}, {"乗算", "mul"},
        {"スクリーン", "screen"}, {"オーバーレイ", "overlay"},
        {"比較(明)", "light"}, {"比較(暗)", "dark"},
        {"輝度", "brightness"}, {"色差", "chroma"},
        {"陰影", "shadow"}, {"明暗", "light_dark"}, {"差分", "diff"}
    };
    int mode = 0;
    for (const auto& item : modes) {
        if (value == item.project || value == item.script) return mode;
        ++mode;
    }
    if (value == "比較（明）") return 6;
    if (value == "比較（暗）") return 7;
    return -1;
}

} // namespace mesh3d

#pragma once

// The December SDK's two-argument constructor now advertises "color2".
// Our existing controls only serialize RGB. Keep the original item contract
// (also supported by new hosts) so older hosts can still load these projects.
#include <filter2.h>

namespace aul2box {
struct RgbItem final : FILTER_ITEM_COLOR {
    RgbItem(LPCWSTR label, int rgb) : FILTER_ITEM_COLOR(label, rgb) {
        type = L"color";
        value.code = rgb & 0xffffff;
    }
};
static_assert(sizeof(RgbItem) == sizeof(FILTER_ITEM_COLOR));
}

#pragma once

// Include after the AviUtl2 filter SDK. Host tables grow at the tail, so
// checking only the function pointer is unsafe on earlier versions.
#include <cmath>

namespace aul2box::host_camera {
inline constexpr DWORD first_version = 2012200;

inline bool valid(VECTOR_XYZ v) noexcept {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

// One by-value snapshot per object. Never cache it by frame: different
// layers can use different controllers and subframe samples.
inline bool read(FILTER_PROC_VIDEO* video, DWORD version, CAMERA_PARAM& out) noexcept {
    if (version < first_version || !video || !video->get_camera_param) return false;
    CAMERA_PARAM p{};
    if (!video->get_camera_param(&p, sizeof(p)) ||
        !valid(p.pos) || !valid(p.target) || !valid(p.up) || !valid(p.focus) ||
        !std::isfinite(p.angle) || !std::isfinite(p.bokeh) ||
        !(p.distance > 0 && p.distance < 5e6f) ||
        (p.pos.x == p.target.x && p.pos.y == p.target.y && p.pos.z == p.target.z)) return false;
    out = p;
    return true;
}
} // namespace aul2box::host_camera

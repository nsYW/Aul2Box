#pragma once

#include "common_mesh3d.hpp"

namespace mesh3d {

struct HdriImageFP16 {
    uint32_t              width  = 0;
    uint32_t              height = 0;
    std::vector<uint16_t> rgba16f; // width * height * 4 half-floats (linear HDR RGB, A=1.0)
    bool                  valid  = false;
};

// Zero-dependency loader for equirectangular .hdr/.pic (Radiance RGBE) and .exr (OpenEXR NONE/RLE/ZIPS/ZIP)
bool load_hdri_equirect_fp16(const std::wstring& path, HdriImageFP16& out);

} // namespace mesh3d

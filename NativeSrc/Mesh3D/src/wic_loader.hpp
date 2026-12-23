#pragma once

#include "scene_types.hpp"

namespace mesh3d {

bool decode_image_wic_file(const std::wstring& path, CpuTextureData& out, bool srgb = true);
bool decode_image_wic_memory(const uint8_t* data, size_t size, CpuTextureData& out, bool srgb = true);

}

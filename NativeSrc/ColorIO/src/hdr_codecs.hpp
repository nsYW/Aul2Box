#pragma once

#include "common_colorio.hpp"

namespace scio {

// Decoded HDR Image in AviUtl2 native 'HF64' (R16G16B16A16_FLOAT premultiplied linear HDR, top-down)
struct HdrImageHF64 {
    int32_t               width  = 0;
    int32_t               height = 0;
    std::vector<uint16_t> pixels;
};

enum class HdrFileFormat : int {
    Unknown = 0,
    OpenEXR,
    RadianceHDR,
    PortableFloatMap,
};

HdrFileFormat detect_hdr_format_from_path(LPCWSTR path) noexcept;

bool read_exr_hf64(LPCWSTR path, HdrImageHF64& out);
bool write_exr_hf64(LPCWSTR path, int width, int height, const uint16_t* hf64_rgba, bool use_rle, bool half_float = true);

bool read_hdr_rgbe_hf64(LPCWSTR path, HdrImageHF64& out);
bool write_hdr_rgbe_hf64(LPCWSTR path, int width, int height, const uint16_t* hf64_rgba);

bool read_pfm_hf64(LPCWSTR path, HdrImageHF64& out);
bool write_pfm_hf64(LPCWSTR path, int width, int height, const uint16_t* hf64_rgba);

bool read_hdr_auto_hf64(LPCWSTR path, HdrImageHF64& out);

extern INPUT_PLUGIN_TABLE  g_hdr_input_table;
extern OUTPUT_PLUGIN_TABLE g_hdr_output_table;

}

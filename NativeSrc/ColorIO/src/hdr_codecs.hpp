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

// OpenEXR compression modes matching OpenEXR spec enum values
enum class ExrCompression : int {
    None = 0,
    RLE  = 1,
    ZIPS = 2,
    ZIP  = 3,
};

struct ExrLayerChannelWrite {
    std::string        name;         // e.g. "R", "G", "B", "A", "Z", "N.X", "N.Y", "N.Z", "emission.R", "crypto_object00.R"
    bool               half_float = true;
    std::vector<float> samples;      // width * height linear float samples (top-down)
};

HdrFileFormat detect_hdr_format_from_path(LPCWSTR path) noexcept;

// Multi-layer / AOV OpenEXR reader (supports NONE/RLE/ZIPS/ZIP + Scanline & Tiled + AOV layer selector)
bool list_exr_layers(LPCWSTR path, std::vector<std::string>& out_layers);
bool read_exr_hf64(LPCWSTR path, HdrImageHF64& out, const char* layer_name = nullptr);

// OpenEXR writer (supports comp: 0=None, 1=RLE, 2=ZIPS, 3=ZIP)
bool write_exr_hf64(LPCWSTR path, int width, int height, const uint16_t* hf64_rgba, int compression_mode, bool half_float = true);
bool write_exr_hf64_tiled(LPCWSTR path, int width, int height, const uint16_t* hf64_rgba, int compression_mode, uint32_t tile_w = 32u, uint32_t tile_h = 32u, bool half_float = true);
bool write_exr_multilayer(LPCWSTR path, int width, int height, const std::vector<ExrLayerChannelWrite>& channels, int compression_mode);

bool read_hdr_rgbe_hf64(LPCWSTR path, HdrImageHF64& out);
bool write_hdr_rgbe_hf64(LPCWSTR path, int width, int height, const uint16_t* hf64_rgba);

bool read_pfm_hf64(LPCWSTR path, HdrImageHF64& out);
bool write_pfm_hf64(LPCWSTR path, int width, int height, const uint16_t* hf64_rgba);

bool read_hdr_auto_hf64(LPCWSTR path, HdrImageHF64& out);

extern INPUT_PLUGIN_TABLE  g_hdr_input_table;
extern OUTPUT_PLUGIN_TABLE g_hdr_output_table;

} // namespace scio

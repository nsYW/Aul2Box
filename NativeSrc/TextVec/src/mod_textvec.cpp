#include "common_textvec.hpp"
#include "vector_types.hpp"
#include "gpu_renderer.hpp"

// Script Module Bridge ("TextVec")
// STRICT SAFETY INVARIANT:
//   ZERO ID3D11Device / ID3D11DeviceContext calls anywhere in this file!
//   Every function strictly runs CPU-side validation, CPU metadata parsing, or enqueues
//   a VectorRequest into RenderCommandQueue and returns a generational 31-bit integer token.

namespace textvec {

namespace {

bool is_param_table(SCRIPT_MODULE_PARAM* p, int idx) noexcept {
    if (!p || !p->get_param_num || idx >= p->get_param_num()) return false;
    if (g_host_version.load(std::memory_order_relaxed) >= kVerParamType && p->get_param_type) {
        return p->get_param_type(idx) == PARAM_TYPE::TABLE;
    }
    return true;
}

bool has_table_str(SCRIPT_MODULE_PARAM* p, int idx, const char* key, std::string& out) {
    if (!p || !p->get_param_table_string) return false;
    LPCSTR s = p->get_param_table_string(idx, key);
    if (!s || s[0] == '\0') return false;
    out = s;
    return true;
}

float tbl_f_pos(SCRIPT_MODULE_PARAM* p, int idx, const char* key, float def) noexcept {
    if (!p || !p->get_param_table_double) return def;
    double v = p->get_param_table_double(idx, key);
    if (!std::isfinite(v) || v == 0.0) return def;
    return static_cast<float>(v);
}

float tbl_f_any(SCRIPT_MODULE_PARAM* p, int idx, const char* key, float def) noexcept {
    if (!p || !p->get_param_table_double) return def;
    double v = p->get_param_table_double(idx, key);
    return std::isfinite(v) ? static_cast<float>(v) : def;
}

int tbl_i_any(SCRIPT_MODULE_PARAM* p, int idx, const char* key, int def) noexcept {
    if (!p || !p->get_param_table_int) return def;
    return p->get_param_table_int(idx, key);
}

bool tbl_b_opt(SCRIPT_MODULE_PARAM* p, int idx, const char* key, bool def) noexcept {
    if (!p) return def;
    if (p->get_param_table_boolean) return p->get_param_table_boolean(idx, key);
    if (p->get_param_table_int)     return p->get_param_table_int(idx, key) != 0;
    return def;
}

void mod_prepare_svg_lottie(SCRIPT_MODULE_PARAM* p) {
    SVEC_MOD_TRY
    if (!g_cmd_queue) {
        if (p && p->set_error) p->set_error("TextVec: plugin not initialized");
        return;
    }

    VectorRequest req{};
    req.op = VectorOp::SvgOrLottie;
    if (is_param_table(p, 0)) {
        int w = tbl_i_any(p, 0, "width", 0);
        int h = tbl_i_any(p, 0, "height", 0);
        if (w > 0) req.width  = clamp_i(w, 64, static_cast<int>(kMaxCanvasDim));
        if (h > 0) req.height = clamp_i(h, 64, static_cast<int>(kMaxCanvasDim));
        req.object_time = static_cast<double>(tbl_f_any(p, 0, "time", 0.0f));

        auto& sl = req.svg_lottie;
        std::string fpath, inline_svg;
        if (has_table_str(p, 0, "file_path", fpath)) {
            sl.file_path = utf8_to_wide(fpath);
        }
        if (has_table_str(p, 0, "svg_text", inline_svg)) {
            sl.svg_text = std::move(inline_svg);
        }
        sl.preset            = clamp_i(tbl_i_any(p, 0, "preset", 0), 0, 2);
        sl.mods.trim_start   = clamp_f(tbl_f_any(p, 0, "trim_start", 0.0f), 0.0f, 100.0f);
        if (tbl_b_opt(p, 0, "trim_end_zero", false)) {
            sl.mods.trim_end = 0.0f;
        } else {
            float te = tbl_f_any(p, 0, "trim_end", 100.0f);
            bool has_te_flag = tbl_b_opt(p, 0, "has_trim_end", false);
            sl.mods.trim_end = clamp_f((te == 0.0f && !has_te_flag) ? 100.0f : te, 0.0f, 100.0f);
        }
        sl.mods.trim_offset  = clamp_f(tbl_f_any(p, 0, "trim_offset", 0.0f), -1000.0f, 1000.0f);
        sl.mods.stroke_scale = clamp_f(tbl_f_pos(p, 0, "stroke_scale", 1.0f), 0.0f, 20.0f);
        sl.mods.dash_len     = clamp_f(tbl_f_any(p, 0, "dash_len", 0.0f), 0.0f, 500.0f);
        sl.mods.dash_gap     = clamp_f(tbl_f_any(p, 0, "dash_gap", 0.0f), 0.0f, 500.0f);
        sl.mods.dash_offset  = tbl_f_any(p, 0, "dash_offset", 0.0f);
        sl.mods.path_offset  = clamp_f(tbl_f_any(p, 0, "path_offset", 0.0f), -200.0f, 200.0f);
        sl.mods.wiggle_amp   = clamp_f(tbl_f_any(p, 0, "wiggle_amp", 0.0f), 0.0f, 200.0f);
        sl.mods.wiggle_freq  = clamp_f(tbl_f_pos(p, 0, "wiggle_freq", 3.0f), 0.1f, 50.0f);

        sl.speed        = clamp_f(tbl_f_pos(p, 0, "speed", 1.0f), -20.0f, 20.0f);
        sl.loop_mode    = clamp_i(tbl_i_any(p, 0, "loop_mode", 0), 0, 3);
        sl.manual_time  = tbl_f_any(p, 0, "manual_time", 0.0f);
        sl.use_manual_t = (sl.loop_mode == 3) || tbl_b_opt(p, 0, "use_manual_time", false);
        sl.pos_x        = tbl_f_any(p, 0, "pos_x", 0.0f);
        sl.pos_y        = tbl_f_any(p, 0, "pos_y", 0.0f);
        sl.scale        = clamp_f(tbl_f_pos(p, 0, "scale", 1.0f), 0.01f, 50.0f);
        sl.rotate_deg   = tbl_f_any(p, 0, "rotate", 0.0f);
        sl.hdr_boost    = clamp_f(tbl_f_pos(p, 0, "hdr_boost", 1.0f), 0.0f, 32.0f);
        sl.opacity      = clamp_f(tbl_f_pos(p, 0, "opacity", 1.0f), 0.0f, 1.0f);
    }

    int32_t tok = g_cmd_queue->enqueue(std::move(req));
    if (p && p->push_result_int) p->push_result_int(tok);
    SVEC_MOD_CATCH(p)
}

void mod_prepare_mtsdf_text(SCRIPT_MODULE_PARAM* p) {
    SVEC_MOD_TRY
    if (!g_cmd_queue) {
        if (p && p->set_error) p->set_error("TextVec: plugin not initialized");
        return;
    }

    VectorRequest req{};
    req.op = VectorOp::MtsdfText;
    if (is_param_table(p, 0)) {
        int w = tbl_i_any(p, 0, "width", 0);
        int h = tbl_i_any(p, 0, "height", 0);
        if (w > 0) req.width  = clamp_i(w, 64, static_cast<int>(kMaxCanvasDim));
        if (h > 0) req.height = clamp_i(h, 64, static_cast<int>(kMaxCanvasDim));

        auto& tx = req.text;
        std::string s_txt, s_fnt;
        if (has_table_str(p, 0, "text", s_txt)) tx.text = utf8_to_wide(s_txt);
        if (has_table_str(p, 0, "font", s_fnt)) tx.font_family = utf8_to_wide(s_fnt);

        tx.align        = clamp_i(tbl_i_any(p, 0, "align", 1), 0, 2);
        tx.vertical     = tbl_b_opt(p, 0, "vertical", false);
        tx.word_wrap    = tbl_b_opt(p, 0, "word_wrap", false);
        tx.box_width    = clamp_f(tbl_f_any(p, 0, "box_width", 0.0f), 0.0f, 8192.0f);
        tx.box_height   = clamp_f(tbl_f_any(p, 0, "box_height", 0.0f), 0.0f, 8192.0f);
        tx.weight       = clamp_f(tbl_f_pos(p, 0, "weight", 400.0f), 100.0f, 900.0f);
        tx.width_axis   = clamp_f(tbl_f_pos(p, 0, "width_axis", 100.0f), 50.0f, 200.0f);
        tx.slant        = clamp_f(tbl_f_any(p, 0, "slant", 0.0f), -20.0f, 20.0f);
        tx.tracking     = clamp_f(tbl_f_any(p, 0, "tracking", 0.0f), -100.0f, 300.0f);
        tx.line_spacing = clamp_f(tbl_f_pos(p, 0, "line_spacing", 1.2f), 0.4f, 4.0f);
        tx.font_size    = clamp_f(tbl_f_pos(p, 0, "font_size", 72.0f), 8.0f, 1024.0f);
        tx.zoom         = clamp_f(tbl_f_pos(p, 0, "zoom", 1.0f), 0.1f, 100.0f);
        tx.pos_x        = tbl_f_any(p, 0, "pos_x", 0.0f);
        tx.pos_y        = tbl_f_any(p, 0, "pos_y", 0.0f);
        tx.rotate_deg   = tbl_f_any(p, 0, "rotate", 0.0f);

        if (tbl_b_opt(p, 0, "has_anim_progress", false)) {
            tx.anim_progress = clamp_f(tbl_f_any(p, 0, "anim_progress", 1.0f), 0.0f, 1.0f);
        } else {
            tx.anim_progress = clamp_f(tbl_f_pos(p, 0, "anim_progress", 1.0f), 0.0f, 1.0f);
        }
        tx.anim_stagger    = clamp_f(tbl_f_any(p, 0, "anim_stagger", 0.0f), 0.0f, 1.0f);
        tx.anim_offset_x   = tbl_f_any(p, 0, "anim_offset_x", 0.0f);
        tx.anim_offset_y   = tbl_f_any(p, 0, "anim_offset_y", 0.0f);
        tx.anim_scale      = tbl_b_opt(p, 0, "has_anim_scale", false)
            ? clamp_f(tbl_f_any(p, 0, "anim_scale", 1.0f), 0.0f, 10.0f)
            : clamp_f(tbl_f_pos(p, 0, "anim_scale", 1.0f), 0.0f, 10.0f);
        tx.anim_rotate_deg = tbl_f_any(p, 0, "anim_rotate", 0.0f);
        tx.anim_alpha      = tbl_b_opt(p, 0, "has_anim_alpha", false)
            ? clamp_f(tbl_f_any(p, 0, "anim_alpha", 1.0f), 0.0f, 1.0f)
            : clamp_f(tbl_f_pos(p, 0, "anim_alpha", 1.0f), 0.0f, 1.0f);

        int fh = tbl_i_any(p, 0, "fill_hex", 0);
        if (fh > 0) unpack_hex_rgb(fh, tx.fill_rgb);
        tx.fill_opacity   = clamp_f(tbl_f_pos(p, 0, "fill_opacity", 1.0f), 0.0f, 1.0f);
        tx.hdr_boost      = clamp_f(tbl_f_pos(p, 0, "hdr_boost", 1.0f), 0.0f, 32.0f);
        tx.outline_width  = clamp_f(tbl_f_any(p, 0, "outline_width", 0.0f), 0.0f, 64.0f);
        int o1 = tbl_i_any(p, 0, "outline_hex1", 0);
        int o2 = tbl_i_any(p, 0, "outline_hex2", 0);
        if (o1 > 0) unpack_hex_rgb(o1, tx.outline_rgb1);
        if (o2 > 0) unpack_hex_rgb(o2, tx.outline_rgb2);
        tx.bevel_strength = clamp_f(tbl_f_any(p, 0, "bevel", 0.0f), 0.0f, 2.0f);
        tx.glow_radius    = clamp_f(tbl_f_any(p, 0, "glow_radius", 0.0f), 0.0f, 64.0f);
        tx.glow_intensity = clamp_f(tbl_f_any(p, 0, "glow_intensity", 0.0f), 0.0f, 16.0f);
        int gh = tbl_i_any(p, 0, "glow_hex", 0);
        if (gh > 0) unpack_hex_rgb(gh, tx.glow_rgb);
        tx.shadow_opacity = clamp_f(tbl_f_any(p, 0, "shadow_opacity", 0.0f), 0.0f, 1.0f);
        tx.shadow_blur    = clamp_f(tbl_f_pos(p, 0, "shadow_blur", 6.0f), 0.0f, 64.0f);
        tx.shadow_dx      = tbl_f_any(p, 0, "shadow_dx", 6.0f);
        tx.shadow_dy      = tbl_f_any(p, 0, "shadow_dy", 8.0f);
        int shh = tbl_i_any(p, 0, "shadow_hex", 0);
        if (shh > 0) unpack_hex_rgb(shh, tx.shadow_rgb);
    }

    int32_t tok = g_cmd_queue->enqueue(std::move(req));
    if (p && p->push_result_int) p->push_result_int(tok);
    SVEC_MOD_CATCH(p)
}

void mod_prepare_shape(SCRIPT_MODULE_PARAM* p) {
    SVEC_MOD_TRY
    if (!g_cmd_queue) {
        if (p && p->set_error) p->set_error("TextVec: plugin not initialized");
        return;
    }

    VectorRequest req{};
    req.op = VectorOp::ParametricShape;
    if (is_param_table(p, 0)) {
        int w = tbl_i_any(p, 0, "width", 0);
        int h = tbl_i_any(p, 0, "height", 0);
        if (w > 0) req.width  = clamp_i(w, 64, static_cast<int>(kMaxCanvasDim));
        if (h > 0) req.height = clamp_i(h, 64, static_cast<int>(kMaxCanvasDim));
        req.object_time = static_cast<double>(tbl_f_any(p, 0, "time", 0.0f));

        auto& sh = req.shape;
        sh.shape_type    = clamp_i(tbl_i_any(p, 0, "shape_type", 1), 0, 4);
        sh.size_w        = clamp_f(tbl_f_pos(p, 0, "size_w", 340.0f), 8.0f, 4096.0f);
        sh.size_h        = clamp_f(tbl_f_pos(p, 0, "size_h", 340.0f), 8.0f, 4096.0f);
        sh.corner_radius = clamp_f(tbl_f_any(p, 0, "corner_radius", 36.0f), 0.0f, 1024.0f);
        int pts = tbl_i_any(p, 0, "points", 5);
        sh.points        = clamp_i(pts > 0 ? pts : 5, 3, 64);
        sh.inner_ratio   = clamp_f(tbl_f_pos(p, 0, "inner_ratio", 0.45f), 0.05f, 0.98f);

        sh.mods.trim_start  = clamp_f(tbl_f_any(p, 0, "trim_start", 0.0f), 0.0f, 100.0f);
        if (tbl_b_opt(p, 0, "trim_end_zero", false)) {
            sh.mods.trim_end = 0.0f;
        } else {
            float te = tbl_f_any(p, 0, "trim_end", 100.0f);
            bool has_te = tbl_b_opt(p, 0, "has_trim_end", false);
            sh.mods.trim_end = clamp_f((te == 0.0f && !has_te) ? 100.0f : te, 0.0f, 100.0f);
        }
        sh.mods.trim_offset = tbl_f_any(p, 0, "trim_offset", 0.0f);
        sh.mods.dash_len    = clamp_f(tbl_f_any(p, 0, "dash_len", 0.0f), 0.0f, 500.0f);
        sh.mods.dash_gap    = clamp_f(tbl_f_any(p, 0, "dash_gap", 0.0f), 0.0f, 500.0f);
        sh.mods.dash_offset = tbl_f_any(p, 0, "dash_offset", 0.0f);
        sh.mods.path_offset = clamp_f(tbl_f_any(p, 0, "path_offset", 0.0f), -200.0f, 200.0f);
        sh.mods.wiggle_amp  = clamp_f(tbl_f_any(p, 0, "wiggle_amp", 0.0f), 0.0f, 200.0f);
        sh.mods.wiggle_freq = clamp_f(tbl_f_pos(p, 0, "wiggle_freq", 4.0f), 0.1f, 50.0f);
        sh.wiggle_speed     = tbl_f_any(p, 0, "wiggle_speed", 1.5f);

        sh.fill_mode     = clamp_i(tbl_i_any(p, 0, "fill_mode", 1), 0, 3);
        int fc1 = tbl_i_any(p, 0, "fill_hex1", 0);
        int fc2 = tbl_i_any(p, 0, "fill_hex2", 0);
        if (fc1 > 0) unpack_hex_rgb(fc1, sh.fill_rgb1);
        if (fc2 > 0) unpack_hex_rgb(fc2, sh.fill_rgb2);
        sh.grad_angle    = tbl_f_any(p, 0, "grad_angle", 45.0f);
        sh.fill_opacity  = clamp_f(tbl_f_pos(p, 0, "fill_opacity", 0.85f), 0.0f, 1.0f);

        sh.stroke_width  = clamp_f(tbl_f_any(p, 0, "stroke_width", 12.0f), 0.0f, 200.0f);
        int sc = tbl_i_any(p, 0, "stroke_hex", 0);
        if (sc > 0) unpack_hex_rgb(sc, sh.stroke_rgb);
        sh.stroke_hdr    = clamp_f(tbl_f_pos(p, 0, "stroke_hdr", 2.0f), 0.0f, 32.0f);
        sh.line_cap      = clamp_i(tbl_i_any(p, 0, "line_cap", 1), 0, 2);
        sh.line_join     = clamp_i(tbl_i_any(p, 0, "line_join", 1), 0, 2);
        sh.pos_x         = tbl_f_any(p, 0, "pos_x", 0.0f);
        sh.pos_y         = tbl_f_any(p, 0, "pos_y", 0.0f);
        sh.scale         = clamp_f(tbl_f_pos(p, 0, "scale", 1.0f), 0.01f, 50.0f);
        sh.rotate_deg    = tbl_f_any(p, 0, "rotate", 0.0f);
    }

    int32_t tok = g_cmd_queue->enqueue(std::move(req));
    if (p && p->push_result_int) p->push_result_int(tok);
    SVEC_MOD_CATCH(p)
}

void mod_get_file_info(SCRIPT_MODULE_PARAM* p) {
    SVEC_MOD_TRY
    if (!p || !p->push_result_table_int) return;
    FileInfoSummary info{};
    if (g_gpu_renderer && p->get_param_num && p->get_param_num() >= 1 && p->get_param_string) {
        LPCSTR path_utf8 = p->get_param_string(0);
        if (path_utf8 && path_utf8[0] != '\0') {
            info = g_gpu_renderer->get_file_info_cpu(utf8_to_wide(path_utf8));
        }
    }
    static LPCSTR kKeys[] = {
        "valid", "format", "width", "height", "fps", "duration_ms", "shapes", "layers"
    };
    int vals[] = {
        info.valid, info.format, info.width, info.height,
        info.fps, info.duration_ms, info.shapes, info.layers
    };
    p->push_result_table_int(kKeys, vals, static_cast<int>(sizeof(vals) / sizeof(vals[0])));
    SVEC_MOD_CATCH(p)
}

void mod_clear_cache(SCRIPT_MODULE_PARAM* p) {
    SVEC_MOD_TRY
    if (g_cmd_queue)    g_cmd_queue->clear();
    if (g_gpu_renderer) g_gpu_renderer->clear_cache();
    if (p && p->push_result_boolean) p->push_result_boolean(true);
    SVEC_MOD_CATCH(p)
}

void mod_get_capabilities(SCRIPT_MODULE_PARAM* p) {
    SVEC_MOD_TRY
    if (!p || !p->push_result_table_int) return;

    DWORD host_v = g_host_version.load(std::memory_order_relaxed);
    int vram_kb  = g_gpu_renderer ? static_cast<int>(g_gpu_renderer->vram_used_bytes() / 1024ULL) : 0;
    int msaa     = g_gpu_renderer ? g_gpu_renderer->msaa_sample_count() : 4;
    int glyphs   = g_gpu_renderer ? g_gpu_renderer->cached_glyph_count() : 0;
    int files    = g_gpu_renderer ? g_gpu_renderer->cached_file_count() : 0;
    int dw_ok     = (g_gpu_renderer && g_gpu_renderer->dwrite_available())  ? 1 : 0;
    int vf_ok     = (g_gpu_renderer && g_gpu_renderer->varfont_available()) ? 1 : 0;
    int colr_ok   = (g_gpu_renderer && g_gpu_renderer->colr_available())    ? 1 : 0;
    int colrv1_ok = (g_gpu_renderer && g_gpu_renderer->colrv1_available())  ? 1 : 0;
    int bakes     = g_gpu_renderer ? g_gpu_renderer->atlas_bake_count()     : 0;
    int evicts    = g_gpu_renderer ? g_gpu_renderer->atlas_evict_count()    : 0;
    int svg_tess  = g_gpu_renderer ? g_gpu_renderer->svg_tess_count()       : 0;
    int svg_hits  = g_gpu_renderer ? g_gpu_renderer->svg_cache_hits()       : 0;

    static LPCSTR kKeys[] = {
        "api_version",
        "host_version",
        "shader_count",
        "msaa_samples",
        "dwrite_available",
        "varfont_available",
        "colr_available",
        "colrv1_available",
        "mtsdf_tile_size",
        "atlas_size",
        "atlas_slots",
        "has_hidemenu",
        "has_file_drop",
        "vram_used_kb",
        "cached_glyphs",
        "cached_files",
        "atlas_bakes",
        "atlas_evictions",
        "svg_tess_count",
        "svg_cache_hits"
    };
    int vals[] = {
        static_cast<int>(kApiVersion),
        static_cast<int>(host_v),
        static_cast<int>(kShaderCount),
        msaa,
        dw_ok,
        vf_ok,
        colr_ok,
        colrv1_ok,
        static_cast<int>(kMtsdfTileSize),
        static_cast<int>(kMtsdfAtlasSize),
        static_cast<int>((kMtsdfAtlasSize / kMtsdfTileSize) * (kMtsdfAtlasSize / kMtsdfTileSize)),
        (host_v >= kVerHideMenu) ? 1 : 0,
        (host_v >= kVerFileDrop) ? 1 : 0,
        vram_kb,
        glyphs,
        files,
        bakes,
        evicts,
        svg_tess,
        svg_hits
    };
    p->push_result_table_int(kKeys, vals, static_cast<int>(sizeof(vals) / sizeof(vals[0])));
    SVEC_MOD_CATCH(p)
}

SCRIPT_MODULE_FUNCTION g_svec_mod_functions[] = {
    { L"prepare_svg_lottie", &mod_prepare_svg_lottie },
    { L"prepare_mtsdf_text", &mod_prepare_mtsdf_text },
    { L"prepare_shape",      &mod_prepare_shape },
    { L"get_file_info",      &mod_get_file_info },
    { L"clear_cache",        &mod_clear_cache },
    { L"get_capabilities",   &mod_get_capabilities },
    { nullptr,               nullptr }
};

}

SCRIPT_MODULE_TABLE g_svec_mod_table = {
    L"TextVec Zero-Dependency SVG/Lottie + DirectWrite Variable Fonts & Analytical MTSDF Engine v1.0.0",
    g_svec_mod_functions
};

}

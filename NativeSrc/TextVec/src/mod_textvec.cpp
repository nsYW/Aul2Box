#include "common_textvec.hpp"
#include "../../PublicSDK/aul2_dispatch.hpp"
#include "../../PublicSDK/aul2_params.hpp"
#include "vector_types.hpp"
#include "stroke_split.hpp"
#include "gpu_renderer.hpp"

// Script Module Bridge ("TextVec")
// STRICT SAFETY INVARIANT:
//   ZERO ID3D11Device / ID3D11DeviceContext calls anywhere in this file!
//   Every function strictly runs CPU-side validation, CPU metadata parsing, or enqueues
//   a VectorRequest into RenderCommandQueue and returns a generational 31-bit integer token.

namespace textvec {

namespace {

using Args = aul2_params::Arguments<g_host_version, kVerParamType>;

bool is_param_table(SCRIPT_MODULE_PARAM* p, int idx) noexcept {
    return Args::table(p,idx,true);
}

bool has_table_str(SCRIPT_MODULE_PARAM* p, int idx, const char* key, std::string& out) {
    if (!p || !p->get_param_table_string) return false;
    LPCSTR s = p->get_param_table_string(idx, key);
    if (!s || s[0] == '\0') return false;
    out = s;
    return true;
}

float tbl_f_default(SCRIPT_MODULE_PARAM* p, int idx, const char* key, float def) noexcept {
    return aul2_params::number(p, idx, key, def);
}

float tbl_f_any(SCRIPT_MODULE_PARAM* p, int idx, const char* key, float def) noexcept {
    return aul2_params::table_float(p, idx, key, def);
}

int tbl_i_any(SCRIPT_MODULE_PARAM* p, int idx, const char* key, int def) noexcept {
    return aul2_params::table_int(p, idx, key, def);
}

bool tbl_b_opt(SCRIPT_MODULE_PARAM* p, int idx, const char* key, bool def) noexcept {
    return aul2_params::table_bool(p, idx, key, def);
}

bool has_table_zero_flag(SCRIPT_MODULE_PARAM* p, int idx, const char* key) noexcept {
    if (!p || !key) return false;
    char flag[96] = "has_";
    const size_t n = std::strlen(key);
    if (n >= sizeof(flag) - 4) return false;
    std::memcpy(flag + 4, key, n + 1);
    if (p->get_param_table_double && p->get_param_table_double(idx, flag) == 1.0) return true;
    if (p->get_param_table_boolean && p->get_param_table_boolean(idx, flag)) return true;
    return false;
}

void tbl_hex_rgb(SCRIPT_MODULE_PARAM* p, int idx, const char* key, float rgb[3]) noexcept {
    const int hex = tbl_i_any(p, idx, key, 0);
    if (hex > 0 || (hex == 0 && has_table_zero_flag(p, idx, key))) {
        unpack_hex_rgb(hex & 0xFFFFFF, rgb);
    }
}

double param_double_opt(SCRIPT_MODULE_PARAM* p, int idx, double def) noexcept {
    if (!Args::numeric(p, idx) || !p->get_param_double) return def;
    const double v = p->get_param_double(idx);
    return std::isfinite(v) ? v : def;
}

std::string param_str_opt(SCRIPT_MODULE_PARAM* p, int idx, const char* def = "") {
    if (!Args::present(p, idx) || !p->get_param_string) return def ? std::string(def) : std::string{};
    if (Args::typed(p)) {
        const auto t = p->get_param_type(idx);
        if (t == PARAM_TYPE::NIL || t == PARAM_TYPE::NONE) {
            return def ? std::string(def) : std::string{};
        }
    }
    LPCSTR s = p->get_param_string(idx);
    return (s && s[0] != '\0') ? std::string(s) : (def ? std::string(def) : std::string{});
}

void normalize_rgb_u8(double r, double g, double b, uint8_t& out_r, uint8_t& out_g, uint8_t& out_b) noexcept {
    if (!std::isfinite(r)) r = 0.0;
    if (!std::isfinite(g)) g = 0.0;
    if (!std::isfinite(b)) b = 0.0;
    if (r >= 0.0 && g >= 0.0 && b >= 0.0 &&
        r <= 1.0 && g <= 1.0 && b <= 1.0 &&
        (r > 0.0 || g > 0.0 || b > 0.0)) {
        r *= 255.0;
        g *= 255.0;
        b *= 255.0;
    }
    out_r = static_cast<uint8_t>(std::clamp(static_cast<int>(std::llround(r)), 0, 255));
    out_g = static_cast<uint8_t>(std::clamp(static_cast<int>(std::llround(g)), 0, 255));
    out_b = static_cast<uint8_t>(std::clamp(static_cast<int>(std::llround(b)), 0, 255));
}

bool host_has_meta_table(const SCRIPT_MODULE_PARAM* p) noexcept {
    return g_host_version.load(std::memory_order_relaxed) >= 2005200 &&
           p != nullptr && p->push_result_meta_table != nullptr;
}

struct StrokeResultHolder {
    std::shared_ptr<const StrokeSplitData> data;
};

void stroke_result_gc(SCRIPT_MODULE_PARAM* p) {
    SVEC_MOD_TRY
    delete static_cast<StrokeResultHolder*>(p ? p->userdata : nullptr);
    SVEC_MOD_CATCH(p)
}

void stroke_result_len(SCRIPT_MODULE_PARAM* p) {
    SVEC_MOD_TRY
    auto* h = static_cast<StrokeResultHolder*>(p ? p->userdata : nullptr);
    if (p && p->push_result_int) {
        p->push_result_int((h && h->data) ? static_cast<int>(h->data->units.size()) : 0);
    }
    SVEC_MOD_CATCH(p)
}

extern META_METHOD_FUNCTION g_stroke_result_meta[];

void stroke_result_index(SCRIPT_MODULE_PARAM* p) {
    SVEC_MOD_TRY
    auto* h = static_cast<StrokeResultHolder*>(p ? p->userdata : nullptr);
    if (!h || !h->data || !p || !p->get_param_num || p->get_param_num() < 2) return;
    const auto& d = *h->data;

    bool is_num_key = false;
    if (Args::typed(p)) {
        is_num_key = (p->get_param_type(1) == PARAM_TYPE::NUMBER);
    } else if (p->get_param_string) {
        LPCSTR ks = p->get_param_string(1);
        is_num_key = (!ks || ks[0] == '\0' || (ks[0] >= '0' && ks[0] <= '9') || ks[0] == '-');
    } else {
        is_num_key = true;
    }

    if (is_num_key) {
        const int64_t idx = static_cast<int64_t>(p->get_param_int ? p->get_param_int(1) : 0) - 1;
        if (idx >= 0 && idx < static_cast<int64_t>(d.units.size()) && p->push_result_table_double) {
            const auto& u = d.units[static_cast<size_t>(idx)];
            static LPCSTR kUnitKeys[10] = {
                "id", "char_idx", "cx", "cy", "min_x", "min_y", "max_x", "max_y", "w", "h"
            };
            double vals[10] = {
                static_cast<double>(u.id),
                static_cast<double>(u.char_idx),
                static_cast<double>(u.cx),
                static_cast<double>(u.cy),
                static_cast<double>(u.min_x),
                static_cast<double>(u.min_y),
                static_cast<double>(u.max_x),
                static_cast<double>(u.max_y),
                static_cast<double>(u.w),
                static_cast<double>(u.h)
            };
            p->push_result_table_double(kUnitKeys, vals, 10);
        }
        return;
    }

    LPCSTR key = p->get_param_string ? p->get_param_string(1) : nullptr;
    if (!key) return;
    if (std::strcmp(key, "units") == 0) {
        if (host_has_meta_table(p)) {
            p->push_result_meta_table(g_stroke_result_meta, new StrokeResultHolder{ h->data });
        } else if (p->push_result_array_double) {
            p->push_result_array_double(d.flat_meta.empty() ? nullptr : const_cast<double*>(d.flat_meta.data()),
                                        static_cast<int>(d.flat_meta.size()));
        }
    } else if (std::strcmp(key, "count") == 0) {
        if (p->push_result_int) p->push_result_int(static_cast<int>(d.units.size()));
    } else if (std::strcmp(key, "w") == 0 || std::strcmp(key, "text_w") == 0) {
        if (p->push_result_double) p->push_result_double(static_cast<double>(d.text_w));
    } else if (std::strcmp(key, "h") == 0 || std::strcmp(key, "text_h") == 0) {
        if (p->push_result_double) p->push_result_double(static_cast<double>(d.text_h));
    } else if (std::strcmp(key, "min_x") == 0) {
        if (p->push_result_double) p->push_result_double(static_cast<double>(d.min_x));
    } else if (std::strcmp(key, "min_y") == 0) {
        if (p->push_result_double) p->push_result_double(static_cast<double>(d.min_y));
    } else if (std::strcmp(key, "max_x") == 0) {
        if (p->push_result_double) p->push_result_double(static_cast<double>(d.max_x));
    } else if (std::strcmp(key, "max_y") == 0) {
        if (p->push_result_double) p->push_result_double(static_cast<double>(d.max_y));
    } else if (std::strcmp(key, "flat") == 0) {
        if (p->push_result_array_double) {
            p->push_result_array_double(d.flat_meta.empty() ? nullptr : const_cast<double*>(d.flat_meta.data()),
                                        static_cast<int>(d.flat_meta.size()));
        }
    }
    SVEC_MOD_CATCH(p)
}

META_METHOD_FUNCTION g_stroke_result_meta[] = {
    { "__index", &stroke_result_index },
    { "__len",   &stroke_result_len },
    { "__gc",    &stroke_result_gc },
    { nullptr,   nullptr }
};

void mod_split_text_strokes(SCRIPT_MODULE_PARAM* p) {
    SVEC_MOD_TRY
    if (!g_gpu_renderer) {
        if (p && p->set_error) p->set_error("TextVec: plugin not initialized");
        return;
    }

    const std::string text_utf8 = param_str_opt(p, 0, "");
    const std::string font_utf8 = param_str_opt(p, 1, "Microsoft YaHei");
    const float font_size       = clamp_f(static_cast<float>(param_double_opt(p, 2, 96.0)), 8.0f, 1024.0f);
    const float weight          = clamp_f(static_cast<float>(param_double_opt(p, 3, 400.0)), 100.0f, 950.0f);
    const bool  italic          = Args::boolean(p, 4, false);
    const int   split_mode      = clamp_i(Args::integer(p, 5, 0), 0, 2);

    auto data = g_gpu_renderer->split_text_strokes_cpu(
        utf8_to_wide(text_utf8),
        utf8_to_wide(font_utf8),
        font_size,
        weight,
        italic,
        split_mode);
    if (!data) {
        data = std::make_shared<StrokeSplitData>();
    }

    if (host_has_meta_table(p)) {
        p->push_result_meta_table(g_stroke_result_meta, new StrokeResultHolder{ data });
    } else if (p && p->push_result_array_double) {
        p->push_result_array_double(
            data->flat_meta.empty() ? nullptr : const_cast<double*>(data->flat_meta.data()),
            static_cast<int>(data->flat_meta.size()));
    }
    if (p && p->push_result_double) {
        p->push_result_double(static_cast<double>(data->text_w));
        p->push_result_double(static_cast<double>(data->text_h));
    }
    SVEC_MOD_CATCH(p)
}

void mod_render_stroke_units(SCRIPT_MODULE_PARAM* p) {
    SVEC_MOD_TRY
    if (!g_gpu_renderer) {
        if (p && p->set_error) p->set_error("TextVec: plugin not initialized");
        return;
    }

    auto* dst_rgba = static_cast<uint8_t*>(p && p->get_param_data ? p->get_param_data(0) : nullptr);
    const int w    = Args::integer(p, 1, 0);
    const int h    = Args::integer(p, 2, 0);
    if (!dst_rgba || w <= 0 || h <= 0 || w > static_cast<int>(kMaxCanvasDim) || h > static_cast<int>(kMaxCanvasDim)) {
        if (p && p->push_result_boolean) p->push_result_boolean(false);
        return;
    }

    const std::string text_utf8 = param_str_opt(p, 3, "");
    const std::string font_utf8 = param_str_opt(p, 4, "Microsoft YaHei");
    const float font_size       = clamp_f(static_cast<float>(param_double_opt(p, 5, 96.0)), 8.0f, 1024.0f);
    const float weight          = clamp_f(static_cast<float>(param_double_opt(p, 6, 400.0)), 100.0f, 950.0f);
    const bool  italic          = Args::boolean(p, 7, false);
    const int   split_mode      = clamp_i(Args::integer(p, 8, 0), 0, 2);

    uint8_t base_r = 255, base_g = 255, base_b = 255;
    normalize_rgb_u8(
        param_double_opt(p, 9,  255.0),
        param_double_opt(p, 10, 255.0),
        param_double_opt(p, 11, 255.0),
        base_r, base_g, base_b);

    std::vector<StrokeUnitTransform> xforms;
    if (is_param_table(p, 12) && p->get_param_array_num && p->get_param_array_double) {
        const int arr_n = p->get_param_array_num(12);
        if (arr_n > 0) {
            int stride = 9;
            if (p->get_param_table_int && p->get_param_table_int(12, "stride") == 6) {
                stride = 6;
            }
            const int unit_n = clamp_i(arr_n / stride, 0, 4096);
            xforms.reserve(static_cast<size_t>(unit_n));
            for (int i = 0; i < unit_n; ++i) {
                const int b = i * stride;
                StrokeUnitTransform xf{};
                xf.dx      = safe_finite_f(p->get_param_array_double(12, b + 0), 0.0f);
                xf.dy      = safe_finite_f(p->get_param_array_double(12, b + 1), 0.0f);
                xf.rot_deg = safe_finite_f(p->get_param_array_double(12, b + 2), 0.0f);
                xf.sx      = safe_finite_f(p->get_param_array_double(12, b + 3), 1.0f);
                xf.sy      = safe_finite_f(p->get_param_array_double(12, b + 4), 1.0f);
                xf.alpha   = clamp_f(safe_finite_f(p->get_param_array_double(12, b + 5), 1.0f), 0.0f, 1.0f);
                if (stride == 9) {
                    const double ur = p->get_param_array_double(12, b + 6);
                    const double ug = p->get_param_array_double(12, b + 7);
                    const double ub = p->get_param_array_double(12, b + 8);
                    if (std::isfinite(ur) && ur >= 0.0 &&
                        std::isfinite(ug) && ug >= 0.0 &&
                        std::isfinite(ub) && ub >= 0.0) {
                        xf.has_color_override = true;
                        normalize_rgb_u8(ur, ug, ub, xf.r, xf.g, xf.b);
                    }
                }
                xforms.push_back(xf);
            }
        }
    }

    const float origin_x = safe_finite_f(param_double_opt(p, 13, 0.0), 0.0f);
    const float origin_y = safe_finite_f(param_double_opt(p, 14, 0.0), 0.0f);

    const bool ok = g_gpu_renderer->render_stroke_units_cpu(
        dst_rgba, w, h,
        utf8_to_wide(text_utf8),
        utf8_to_wide(font_utf8),
        font_size,
        weight,
        italic,
        split_mode,
        base_r, base_g, base_b,
        xforms.empty() ? nullptr : xforms.data(),
        xforms.size(),
        origin_x,
        origin_y);

    if (p && p->push_result_boolean) p->push_result_boolean(ok);
    SVEC_MOD_CATCH(p)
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
            bool has_te_flag = has_table_zero_flag(p, 0, "trim_end");
            sl.mods.trim_end = clamp_f((te == 0.0f && !has_te_flag) ? 100.0f : te, 0.0f, 100.0f);
        }
        sl.mods.trim_offset  = clamp_f(tbl_f_any(p, 0, "trim_offset", 0.0f), -1000.0f, 1000.0f);
        sl.mods.stroke_scale = clamp_f(tbl_f_default(p, 0, "stroke_scale", 1.0f), 0.0f, 20.0f);
        sl.mods.dash_len     = clamp_f(tbl_f_any(p, 0, "dash_len", 0.0f), 0.0f, 500.0f);
        sl.mods.dash_gap     = clamp_f(tbl_f_any(p, 0, "dash_gap", 0.0f), 0.0f, 500.0f);
        sl.mods.dash_offset  = tbl_f_any(p, 0, "dash_offset", 0.0f);
        sl.mods.path_offset  = clamp_f(tbl_f_any(p, 0, "path_offset", 0.0f), -200.0f, 200.0f);
        sl.mods.wiggle_amp   = clamp_f(tbl_f_any(p, 0, "wiggle_amp", 0.0f), 0.0f, 200.0f);
        sl.mods.wiggle_freq  = clamp_f(tbl_f_default(p, 0, "wiggle_freq", 3.0f), 0.1f, 50.0f);

        sl.speed        = clamp_f(tbl_f_default(p, 0, "speed", 1.0f), -20.0f, 20.0f);
        sl.loop_mode    = clamp_i(tbl_i_any(p, 0, "loop_mode", 0), 0, 3);
        sl.manual_time  = tbl_f_any(p, 0, "manual_time", 0.0f);
        sl.use_manual_t = (sl.loop_mode == 3) || tbl_b_opt(p, 0, "use_manual_time", false);
        sl.pos_x        = tbl_f_any(p, 0, "pos_x", 0.0f);
        sl.pos_y        = tbl_f_any(p, 0, "pos_y", 0.0f);
        sl.scale        = clamp_f(tbl_f_default(p, 0, "scale", 1.0f), 0.01f, 50.0f);
        sl.rotate_deg   = tbl_f_any(p, 0, "rotate", 0.0f);
        sl.hdr_boost    = clamp_f(tbl_f_default(p, 0, "hdr_boost", 1.0f), 0.0f, 32.0f);
        sl.opacity      = clamp_f(tbl_f_default(p, 0, "opacity", 1.0f), 0.0f, 1.0f);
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
        std::string s_fnt;
        if (p && p->get_param_table_string) {
            LPCSTR s_txt = p->get_param_table_string(0, "text");
            if (s_txt != nullptr) tx.text = utf8_to_wide(s_txt);
        }
        if (has_table_str(p, 0, "font", s_fnt)) tx.font_family = utf8_to_wide(s_fnt);

        tx.align        = clamp_i(tbl_i_any(p, 0, "align", 1), 0, 2);
        tx.vertical     = tbl_b_opt(p, 0, "vertical", false);
        tx.word_wrap    = tbl_b_opt(p, 0, "word_wrap", false);
        tx.box_width    = clamp_f(tbl_f_any(p, 0, "box_width", 0.0f), 0.0f, 8192.0f);
        tx.box_height   = clamp_f(tbl_f_any(p, 0, "box_height", 0.0f), 0.0f, 8192.0f);
        tx.weight       = clamp_f(tbl_f_default(p, 0, "weight", 400.0f), 100.0f, 900.0f);
        tx.width_axis   = clamp_f(tbl_f_default(p, 0, "width_axis", 100.0f), 50.0f, 200.0f);
        tx.slant        = clamp_f(tbl_f_any(p, 0, "slant", 0.0f), -20.0f, 20.0f);
        tx.tracking     = clamp_f(tbl_f_any(p, 0, "tracking", 0.0f), -100.0f, 300.0f);
        tx.line_spacing = clamp_f(tbl_f_default(p, 0, "line_spacing", 1.2f), 0.4f, 4.0f);
        tx.font_size    = clamp_f(tbl_f_default(p, 0, "font_size", 72.0f), 8.0f, 1024.0f);
        tx.zoom         = clamp_f(tbl_f_default(p, 0, "zoom", 1.0f), 0.1f, 100.0f);
        tx.pos_x        = tbl_f_any(p, 0, "pos_x", 0.0f);
        tx.pos_y        = tbl_f_any(p, 0, "pos_y", 0.0f);
        tx.rotate_deg   = tbl_f_any(p, 0, "rotate", 0.0f);

        if (has_table_zero_flag(p, 0, "anim_progress")) {
            tx.anim_progress = clamp_f(tbl_f_any(p, 0, "anim_progress", 1.0f), 0.0f, 1.0f);
        } else {
            tx.anim_progress = clamp_f(tbl_f_default(p, 0, "anim_progress", 1.0f), 0.0f, 1.0f);
        }
        tx.anim_stagger    = clamp_f(tbl_f_any(p, 0, "anim_stagger", 0.0f), 0.0f, 1.0f);
        tx.anim_offset_x   = tbl_f_any(p, 0, "anim_offset_x", 0.0f);
        tx.anim_offset_y   = tbl_f_any(p, 0, "anim_offset_y", 0.0f);
        tx.anim_scale      = has_table_zero_flag(p, 0, "anim_scale")
            ? clamp_f(tbl_f_any(p, 0, "anim_scale", 1.0f), 0.0f, 10.0f)
            : clamp_f(tbl_f_default(p, 0, "anim_scale", 1.0f), 0.0f, 10.0f);
        tx.anim_rotate_deg = tbl_f_any(p, 0, "anim_rotate", 0.0f);
        tx.anim_alpha      = has_table_zero_flag(p, 0, "anim_alpha")
            ? clamp_f(tbl_f_any(p, 0, "anim_alpha", 1.0f), 0.0f, 1.0f)
            : clamp_f(tbl_f_default(p, 0, "anim_alpha", 1.0f), 0.0f, 1.0f);

        tbl_hex_rgb(p, 0, "fill_hex", tx.fill_rgb);
        tx.fill_opacity   = clamp_f(tbl_f_default(p, 0, "fill_opacity", 1.0f), 0.0f, 1.0f);
        tx.hdr_boost      = clamp_f(tbl_f_default(p, 0, "hdr_boost", 1.0f), 0.0f, 32.0f);
        tx.outline_width  = clamp_f(tbl_f_any(p, 0, "outline_width", 0.0f), 0.0f, 64.0f);
        tbl_hex_rgb(p, 0, "outline_hex1", tx.outline_rgb1);
        tbl_hex_rgb(p, 0, "outline_hex2", tx.outline_rgb2);
        tx.bevel_strength = clamp_f(tbl_f_any(p, 0, "bevel", 0.0f), 0.0f, 2.0f);
        tx.glow_radius    = clamp_f(tbl_f_any(p, 0, "glow_radius", 0.0f), 0.0f, 64.0f);
        tx.glow_intensity = clamp_f(tbl_f_any(p, 0, "glow_intensity", 0.0f), 0.0f, 16.0f);
        tbl_hex_rgb(p, 0, "glow_hex", tx.glow_rgb);
        tx.shadow_opacity = clamp_f(tbl_f_any(p, 0, "shadow_opacity", 0.0f), 0.0f, 1.0f);
        tx.shadow_blur    = clamp_f(tbl_f_default(p, 0, "shadow_blur", 6.0f), 0.0f, 64.0f);
        tx.shadow_dx      = tbl_f_any(p, 0, "shadow_dx", 6.0f);
        tx.shadow_dy      = tbl_f_any(p, 0, "shadow_dy", 8.0f);
        tbl_hex_rgb(p, 0, "shadow_hex", tx.shadow_rgb);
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
        sh.size_w        = clamp_f(tbl_f_default(p, 0, "size_w", 340.0f), 8.0f, 4096.0f);
        sh.size_h        = clamp_f(tbl_f_default(p, 0, "size_h", 340.0f), 8.0f, 4096.0f);
        sh.corner_radius = clamp_f(tbl_f_any(p, 0, "corner_radius", 36.0f), 0.0f, 1024.0f);
        int pts = tbl_i_any(p, 0, "points", 5);
        sh.points        = clamp_i(pts > 0 ? pts : 5, 3, 64);
        sh.inner_ratio   = clamp_f(tbl_f_default(p, 0, "inner_ratio", 0.45f), 0.05f, 0.98f);

        sh.mods.trim_start  = clamp_f(tbl_f_any(p, 0, "trim_start", 0.0f), 0.0f, 100.0f);
        if (tbl_b_opt(p, 0, "trim_end_zero", false)) {
            sh.mods.trim_end = 0.0f;
        } else {
            float te = tbl_f_any(p, 0, "trim_end", 100.0f);
            bool has_te = has_table_zero_flag(p, 0, "trim_end");
            sh.mods.trim_end = clamp_f((te == 0.0f && !has_te) ? 100.0f : te, 0.0f, 100.0f);
        }
        sh.mods.trim_offset = tbl_f_any(p, 0, "trim_offset", 0.0f);
        sh.mods.dash_len    = clamp_f(tbl_f_any(p, 0, "dash_len", 0.0f), 0.0f, 500.0f);
        sh.mods.dash_gap    = clamp_f(tbl_f_any(p, 0, "dash_gap", 0.0f), 0.0f, 500.0f);
        sh.mods.dash_offset = tbl_f_any(p, 0, "dash_offset", 0.0f);
        sh.mods.path_offset = clamp_f(tbl_f_any(p, 0, "path_offset", 0.0f), -200.0f, 200.0f);
        sh.mods.wiggle_amp  = clamp_f(tbl_f_any(p, 0, "wiggle_amp", 0.0f), 0.0f, 200.0f);
        sh.mods.wiggle_freq = clamp_f(tbl_f_default(p, 0, "wiggle_freq", 4.0f), 0.1f, 50.0f);
        sh.wiggle_speed     = tbl_f_any(p, 0, "wiggle_speed", 1.5f);

        sh.fill_mode     = clamp_i(tbl_i_any(p, 0, "fill_mode", 1), 0, 3);
        tbl_hex_rgb(p, 0, "fill_hex1", sh.fill_rgb1);
        tbl_hex_rgb(p, 0, "fill_hex2", sh.fill_rgb2);
        sh.grad_angle    = tbl_f_any(p, 0, "grad_angle", 45.0f);
        sh.fill_opacity  = clamp_f(tbl_f_default(p, 0, "fill_opacity", 0.85f), 0.0f, 1.0f);

        sh.stroke_width  = clamp_f(tbl_f_any(p, 0, "stroke_width", 12.0f), 0.0f, 200.0f);
        tbl_hex_rgb(p, 0, "stroke_hex", sh.stroke_rgb);
        sh.stroke_hdr    = clamp_f(tbl_f_default(p, 0, "stroke_hdr", 2.0f), 0.0f, 32.0f);
        sh.line_cap      = clamp_i(tbl_i_any(p, 0, "line_cap", 1), 0, 2);
        sh.line_join     = clamp_i(tbl_i_any(p, 0, "line_join", 1), 0, 2);
        sh.pos_x         = tbl_f_any(p, 0, "pos_x", 0.0f);
        sh.pos_y         = tbl_f_any(p, 0, "pos_y", 0.0f);
        sh.scale         = clamp_f(tbl_f_default(p, 0, "scale", 1.0f), 0.01f, 50.0f);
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
    if (g_gpu_renderer) g_gpu_renderer->clear_cache();
    if (p && p->push_result_boolean) p->push_result_boolean(true);
    SVEC_MOD_CATCH(p)
}

void mod_get_capabilities(SCRIPT_MODULE_PARAM* p) {
    SVEC_MOD_TRY
    if (!p || !p->push_result_table_int) return;

    DWORD host_v = g_host_version.load(std::memory_order_relaxed);
    const uint64_t vram_kb_u64 = g_gpu_renderer ? (g_gpu_renderer->vram_used_bytes() / 1024ULL) : 0ULL;
    int vram_kb  = static_cast<int>((std::min)(vram_kb_u64, static_cast<uint64_t>((std::numeric_limits<int>::max)())));
    int msaa     = g_gpu_renderer ? g_gpu_renderer->msaa_sample_count() : 4;
    int glyphs   = g_gpu_renderer ? g_gpu_renderer->cached_glyph_count() : 0;
    int files    = g_gpu_renderer ? g_gpu_renderer->cached_file_count() : 0;
    int dw_ok     = (g_gpu_renderer && g_gpu_renderer->dwrite_available())  ? 1 : 0;
    int vf_ok     = (g_gpu_renderer && g_gpu_renderer->varfont_available()) ? 1 : 0;
    int colr_ok   = (g_gpu_renderer && g_gpu_renderer->colr_available())    ? 1 : 0;
    int colrv1_ok = (g_gpu_renderer && g_gpu_renderer->colrv1_available())  ? 1 : 0;
    int bakes     = g_gpu_renderer ? g_gpu_renderer->atlas_bake_count()     : 0;
    int evicts    = g_gpu_renderer ? g_gpu_renderer->atlas_evict_count()    : 0;
    int svg_tess  = g_gpu_renderer ? g_gpu_renderer->svg_tess_count()            : 0;
    int svg_hits  = g_gpu_renderer ? g_gpu_renderer->svg_cache_hits()            : 0;
    int strokes   = g_gpu_renderer ? g_gpu_renderer->cached_stroke_split_count() : 0;
    const uint32_t tile_sz   = active_mtsdf_tile_size();
    const uint32_t tile_grid = kMtsdfAtlasSize / tile_sz;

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
        "svg_cache_hits",
        "cached_stroke_splits"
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
        static_cast<int>(tile_sz),
        static_cast<int>(kMtsdfAtlasSize),
        static_cast<int>(tile_grid * tile_grid),
        (host_v >= kVerHideMenu) ? 1 : 0,
        (host_v >= kVerFileDrop) ? 1 : 0,
        vram_kb,
        glyphs,
        files,
        bakes,
        evicts,
        svg_tess,
        svg_hits,
        strokes
    };
    p->push_result_table_int(kKeys, vals, static_cast<int>(sizeof(vals) / sizeof(vals[0])));
    SVEC_MOD_CATCH(p)
}

SCRIPT_MODULE_FUNCTION g_svec_mod_functions[] = {
    { L"dispatch_status",     &aul2_dispatch::query },
    { L"prepare_svg_lottie",  &mod_prepare_svg_lottie },
    { L"prepare_mtsdf_text",  &mod_prepare_mtsdf_text },
    { L"prepare_shape",       &mod_prepare_shape },
    { L"get_file_info",       &mod_get_file_info },
    { L"clear_cache",         &mod_clear_cache },
    { L"get_capabilities",    &mod_get_capabilities },
    { L"split_text_strokes",  &mod_split_text_strokes },
    { L"render_stroke_units", &mod_render_stroke_units },
    { nullptr,                nullptr }
};

}

SCRIPT_MODULE_TABLE g_svec_mod_table = {
    L"TextVec Zero-Dependency SVG/Lottie + DirectWrite Variable Fonts & Analytical MTSDF Engine v1.0.0",
    g_svec_mod_functions
};

}

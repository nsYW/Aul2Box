#include "common_colorio.hpp"
#include "../../PublicSDK/aul2_dispatch.hpp"
#include "command_queue.hpp"
#include "gpu_engine.hpp"

namespace scio {

namespace {

FILTER_ITEM_TRACK  g_disp_token     = { L"token",     0.0, 0.0, 2147483647.0, 1.0 };
FILTER_ITEM_STRING g_disp_token_str = { L"token_str", L"" };
void* g_disp_items[] = { &g_disp_token, &g_disp_token_str, nullptr };

int32_t parse_dispatch_token() noexcept {
    if (g_disp_token_str.value && g_disp_token_str.value[0] != L'\0') {
        wchar_t* endp = nullptr;
        long long parsed = std::wcstoll(g_disp_token_str.value, &endp, 0);
        if (endp != g_disp_token_str.value && parsed > 0 && parsed <= 0x7FFFFFFFLL) {
            return static_cast<int32_t>(parsed);
        }
    }
    double v = safe_finite(g_disp_token.value, 0.0);
    if (v >= 1.0 && v <= 2147483647.0) {
        return static_cast<int32_t>(std::llround(v));
    }
    return 0;
}

bool proc_video_dispatch(FILTER_PROC_VIDEO* video) {
    SCIO_FILTER_TRY
    if (!video || !video->get_image_texture2d || !g_cmd_queue || !g_gpu_engine) return true;
    int32_t tok = parse_dispatch_token();
    if (tok <= 0) return true;
    aul2_dispatch::Receipt receipt(tok);

    ColorGpuCommand cmd{};
    if (!g_cmd_queue->consume(tok, cmd)) return true;

    ID3D11Texture2D* tex = video->get_image_texture2d();
    if (!tex) return true;

    int frame = (video->object) ? video->object->frame : 0;
    receipt.status = aul2_dispatch::failed;
    receipt.complete(g_gpu_engine->execute_command(tex, frame, cmd));
    return true;
    SCIO_FILTER_CATCH(true)
}

FILTER_ITEM_SELECT::ITEM g_idt_opts[] = {
    { L"Linear / Bypass",             0 },
    { L"sRGB (IEC 61966-2-1)",        1 },
    { L"Sony S-Log3 / S-Gamut3.Cine", 2 },
    { L"Canon C-Log3 / Cinema Gamut", 3 },
    { L"Panasonic V-Log / V-Gamut",   4 },
    { L"ARRI LogC4 / Wide Gamut 4",   5 },
    { L"Apple Log / Rec.2020",        6 },
    { L"RED Log3G10 / REDWideGamut",  7 },
    { L"Rec.2100 PQ (ST.2084)",       8 },
    { L"Rec.2100 HLG",                9 },
    { nullptr,                        0 }
};

FILTER_ITEM_SELECT::ITEM g_odt_opts[] = {
    { L"Linear HDR (Pass-through)",   0 },
    { L"ACES 2.0 JMh (Rec.709)",      1 },
    { L"Troy Sobotka AgX",            2 },
    { L"AgX Punchy",                  3 },
    { L"Khronos PBR Neutral",         4 },
    { L"Rec.2100 PQ (ST.2084)",       5 },
    { L"ACES 2.0 sRGB Encoded",       6 },
    { L"Rec.2100 HLG",                7 },
    { L"ACES 2.0 JMh (Display P3)",   8 },
    { L"ACES 2.0 JMh (Rec.2020 HDR)", 9 },
    { nullptr,                        0 }
};

FILTER_ITEM_SELECT::ITEM g_lut_space_opts[] = {
    { L"Post-ODT (Display / Creative)", 0 },
    { L"Pre-ODT (ACEScct Working)",     1 },
    { nullptr,                          0 }
};

FILTER_ITEM_GROUP  g_grp_io      = { L"1. IDT & ODT Color Pipeline (AP1)", true };
FILTER_ITEM_SELECT g_aces_idt    = { L"Input IDT",                   0,    g_idt_opts };
FILTER_ITEM_SELECT g_aces_odt    = { L"Output ODT",                  2,    g_odt_opts };
FILTER_ITEM_TRACK  g_aces_nits   = { L"HDR Peak Nits",             100.0, 100.0, 4000.0, 10.0 };
FILTER_ITEM_TRACK  g_aces_mix    = { L"Mix",                         1.0,  0.0,  1.0,  0.01 };

FILTER_ITEM_GROUP  g_grp_lut     = { L"1B. Adobe .cube 3D LUT (Tetrahedral)", false };
FILTER_ITEM_FILE   g_aces_lut_f  = { L"3D LUT File (.cube)", L"", L"Adobe 3D LUT (*.cube)\0*.cube\0All Files (*.*)\0*.*\0" };
FILTER_ITEM_TRACK  g_aces_lut_s  = { L"LUT Strength",                1.0,  0.0,  1.0,  0.01 };
FILTER_ITEM_SELECT g_aces_lut_sp = { L"LUT Space",                   0,    g_lut_space_opts };

FILTER_ITEM_GROUP  g_grp_prim    = { L"2. Primary Grading & Tone",   true };
FILTER_ITEM_TRACK  g_aces_ev     = { L"Exposure (EV)",               0.0, -8.0,  8.0,  0.02 };
FILTER_ITEM_TRACK  g_aces_temp   = { L"Temperature",                 0.0, -1.0,  1.0,  0.01 };
FILTER_ITEM_TRACK  g_aces_tint   = { L"Tint",                        0.0, -1.0,  1.0,  0.01 };
FILTER_ITEM_TRACK  g_aces_ctr    = { L"Contrast",                    1.0,  0.2,  3.0,  0.01 };
FILTER_ITEM_TRACK  g_aces_sh     = { L"Shadows",                     0.0, -2.0,  2.0,  0.01 };
FILTER_ITEM_TRACK  g_aces_mid    = { L"Midtones",                    0.0, -2.0,  2.0,  0.01 };
FILTER_ITEM_TRACK  g_aces_hi     = { L"Highlights",                  0.0, -2.0,  2.0,  0.01 };
FILTER_ITEM_TRACK  g_aces_sat    = { L"Saturation",                  1.0,  0.0,  3.0,  0.01 };

FILTER_ITEM_GROUP  g_grp_lgg     = { L"3. 4-Way Lift / Gamma / Gain / Offset", false };
FILTER_ITEM_TRACK  g_aces_lift_r = { L"Lift::R",                     0.0, -0.5,  0.5,  0.005 };
FILTER_ITEM_TRACK  g_aces_lift_g = { L"Lift::G",                     0.0, -0.5,  0.5,  0.005 };
FILTER_ITEM_TRACK  g_aces_lift_b = { L"Lift::B",                     0.0, -0.5,  0.5,  0.005 };
FILTER_ITEM_TRACK  g_aces_gam_r  = { L"Gamma::R",                    1.0,  0.2,  3.0,  0.01 };
FILTER_ITEM_TRACK  g_aces_gam_g  = { L"Gamma::G",                    1.0,  0.2,  3.0,  0.01 };
FILTER_ITEM_TRACK  g_aces_gam_b  = { L"Gamma::B",                    1.0,  0.2,  3.0,  0.01 };
FILTER_ITEM_TRACK  g_aces_gain_r = { L"Gain::R",                     1.0,  0.0,  4.0,  0.01 };
FILTER_ITEM_TRACK  g_aces_gain_g = { L"Gain::G",                     1.0,  0.0,  4.0,  0.01 };
FILTER_ITEM_TRACK  g_aces_gain_b = { L"Gain::B",                     1.0,  0.0,  4.0,  0.01 };
FILTER_ITEM_TRACK  g_aces_off_r  = { L"Offset::R",                   0.0, -0.5,  0.5,  0.005 };
FILTER_ITEM_TRACK  g_aces_off_g  = { L"Offset::G",                   0.0, -0.5,  0.5,  0.005 };
FILTER_ITEM_TRACK  g_aces_off_b  = { L"Offset::B",                   0.0, -0.5,  0.5,  0.005 };

FILTER_ITEM_GROUP  g_grp_curves  = { L"4. 6-Sector Hue & Sat-vs-Lum Curves", false };
FILTER_ITEM_TRACK  g_aces_hvh_r  = { L"HueVsHue::Red (deg)",         0.0, -60.0, 60.0, 0.5 };
FILTER_ITEM_TRACK  g_aces_hvh_y  = { L"HueVsHue::Yellow (deg)",      0.0, -60.0, 60.0, 0.5 };
FILTER_ITEM_TRACK  g_aces_hvh_g  = { L"HueVsHue::Green (deg)",       0.0, -60.0, 60.0, 0.5 };
FILTER_ITEM_TRACK  g_aces_hvh_c  = { L"HueVsHue::Cyan (deg)",        0.0, -60.0, 60.0, 0.5 };
FILTER_ITEM_TRACK  g_aces_hvh_b  = { L"HueVsHue::Blue (deg)",        0.0, -60.0, 60.0, 0.5 };
FILTER_ITEM_TRACK  g_aces_hvh_m  = { L"HueVsHue::Magenta (deg)",     0.0, -60.0, 60.0, 0.5 };
FILTER_ITEM_TRACK  g_aces_hvs_r  = { L"HueVsSat::Red",               0.0,  -1.0,  1.0, 0.01 };
FILTER_ITEM_TRACK  g_aces_hvs_y  = { L"HueVsSat::Yellow",            0.0,  -1.0,  1.0, 0.01 };
FILTER_ITEM_TRACK  g_aces_hvs_g  = { L"HueVsSat::Green",             0.0,  -1.0,  1.0, 0.01 };
FILTER_ITEM_TRACK  g_aces_hvs_c  = { L"HueVsSat::Cyan",              0.0,  -1.0,  1.0, 0.01 };
FILTER_ITEM_TRACK  g_aces_hvs_b  = { L"HueVsSat::Blue",              0.0,  -1.0,  1.0, 0.01 };
FILTER_ITEM_TRACK  g_aces_hvs_m  = { L"HueVsSat::Magenta",           0.0,  -1.0,  1.0, 0.01 };
FILTER_ITEM_TRACK  g_aces_svl_sh = { L"SatVsLum::Shadow Roll-off",   0.0,  -1.0,  1.0, 0.01 };
FILTER_ITEM_TRACK  g_aces_svl_hi = { L"SatVsLum::Highlight Roll-off",0.0,  -1.0,  1.0, 0.01 };
FILTER_ITEM_GROUP  g_grp_end     = { L"" };

FILTER_ITEM_CHECK g_aces_legacy = { L"Legacy HDR peak and chroma", true };
void* g_aces_items[] = {
    &g_grp_io, &g_aces_idt, &g_aces_odt, &g_aces_nits, &g_aces_mix,
    &g_grp_lut, &g_aces_lut_f, &g_aces_lut_s, &g_aces_lut_sp,
    &g_grp_prim, &g_aces_ev, &g_aces_temp, &g_aces_tint, &g_aces_ctr,
    &g_aces_sh, &g_aces_mid, &g_aces_hi, &g_aces_sat,
    &g_grp_lgg, &g_aces_lift_r, &g_aces_lift_g, &g_aces_lift_b,
    &g_aces_gam_r, &g_aces_gam_g, &g_aces_gam_b,
    &g_aces_gain_r, &g_aces_gain_g, &g_aces_gain_b,
    &g_aces_off_r, &g_aces_off_g, &g_aces_off_b,
    &g_grp_curves,
    &g_aces_hvh_r, &g_aces_hvh_y, &g_aces_hvh_g, &g_aces_hvh_c, &g_aces_hvh_b, &g_aces_hvh_m,
    &g_aces_hvs_r, &g_aces_hvs_y, &g_aces_hvs_g, &g_aces_hvs_c, &g_aces_hvs_b, &g_aces_hvs_m,
    &g_aces_svl_sh, &g_aces_svl_hi, &g_aces_legacy,
    &g_grp_end,
    nullptr
};

bool proc_video_aces_grade(FILTER_PROC_VIDEO* video) {
    SCIO_FILTER_TRY
    if (!video || !video->get_image_texture2d || !g_gpu_engine) return true;
    ID3D11Texture2D* tex = video->get_image_texture2d();
    if (!tex) return true;

    ColorGpuCommand cmd{};
    cmd.op                 = ColorOp::AcesLogGrade;
    cmd.aces.idt_mode      = clamp_i(g_aces_idt.value, 0, 9);
    cmd.aces.odt_mode      = clamp_i(g_aces_odt.value, 0, static_cast<int>(kMaxOdtMode));
    cmd.aces.legacy_peak   = g_aces_legacy.value;
    cmd.aces.peak_nits     = clamp_f(safe_finite_f(g_aces_nits.value, 100.0f), 100.0f, 10000.0f);
    cmd.aces.mix           = safe_finite_f(g_aces_mix.value, 1.0f);
    if (g_aces_lut_f.value && g_aces_lut_f.value[0] != L'\0') {
        cmd.aces.lut_path     = g_aces_lut_f.value;
        cmd.aces.lut_strength = clamp_f(safe_finite_f(g_aces_lut_s.value, 1.0f), 0.0f, 1.0f);
        cmd.aces.lut_space    = clamp_i(g_aces_lut_sp.value, 0, 1);
    }
    cmd.aces.exposure_ev   = safe_finite_f(g_aces_ev.value, 0.0f);
    cmd.aces.temperature   = safe_finite_f(g_aces_temp.value, 0.0f);
    cmd.aces.tint          = safe_finite_f(g_aces_tint.value, 0.0f);
    cmd.aces.contrast      = safe_finite_f(g_aces_ctr.value, 1.0f);
    cmd.aces.shadow_bal    = safe_finite_f(g_aces_sh.value, 0.0f);
    cmd.aces.midtone_bal   = safe_finite_f(g_aces_mid.value, 0.0f);
    cmd.aces.highlight_bal = safe_finite_f(g_aces_hi.value, 0.0f);
    cmd.aces.saturation    = safe_finite_f(g_aces_sat.value, 1.0f);

    cmd.aces.lift_r        = safe_finite_f(g_aces_lift_r.value, 0.0f);
    cmd.aces.lift_g        = safe_finite_f(g_aces_lift_g.value, 0.0f);
    cmd.aces.lift_b        = safe_finite_f(g_aces_lift_b.value, 0.0f);
    cmd.aces.gamma_r       = safe_finite_f(g_aces_gam_r.value,  1.0f);
    cmd.aces.gamma_g       = safe_finite_f(g_aces_gam_g.value,  1.0f);
    cmd.aces.gamma_b       = safe_finite_f(g_aces_gam_b.value,  1.0f);
    cmd.aces.gain_r        = safe_finite_f(g_aces_gain_r.value, 1.0f);
    cmd.aces.gain_g        = safe_finite_f(g_aces_gain_g.value, 1.0f);
    cmd.aces.gain_b        = safe_finite_f(g_aces_gain_b.value, 1.0f);
    cmd.aces.offset_r      = safe_finite_f(g_aces_off_r.value,  0.0f);
    cmd.aces.offset_g      = safe_finite_f(g_aces_off_g.value,  0.0f);
    cmd.aces.offset_b      = safe_finite_f(g_aces_off_b.value,  0.0f);

    cmd.aces.hvh[0]        = safe_finite_f(g_aces_hvh_r.value, 0.0f);
    cmd.aces.hvh[1]        = safe_finite_f(g_aces_hvh_y.value, 0.0f);
    cmd.aces.hvh[2]        = safe_finite_f(g_aces_hvh_g.value, 0.0f);
    cmd.aces.hvh[3]        = safe_finite_f(g_aces_hvh_c.value, 0.0f);
    cmd.aces.hvh[4]        = safe_finite_f(g_aces_hvh_b.value, 0.0f);
    cmd.aces.hvh[5]        = safe_finite_f(g_aces_hvh_m.value, 0.0f);

    cmd.aces.hvs[0]        = safe_finite_f(g_aces_hvs_r.value, 0.0f);
    cmd.aces.hvs[1]        = safe_finite_f(g_aces_hvs_y.value, 0.0f);
    cmd.aces.hvs[2]        = safe_finite_f(g_aces_hvs_g.value, 0.0f);
    cmd.aces.hvs[3]        = safe_finite_f(g_aces_hvs_c.value, 0.0f);
    cmd.aces.hvs[4]        = safe_finite_f(g_aces_hvs_b.value, 0.0f);
    cmd.aces.hvs[5]        = safe_finite_f(g_aces_hvs_m.value, 0.0f);

    cmd.aces.sat_shadow    = safe_finite_f(g_aces_svl_sh.value, 0.0f);
    cmd.aces.sat_highlight = safe_finite_f(g_aces_svl_hi.value, 0.0f);

    ProjectColorPrefs prefs = get_project_prefs();
    prefs.default_idt = cmd.aces.idt_mode;
    prefs.default_odt = cmd.aces.odt_mode;
    set_project_prefs(prefs);

    g_gpu_engine->execute_command(tex, video->object ? video->object->frame : 0, cmd);
    return true;
    SCIO_FILTER_CATCH(true)
}

FILTER_ITEM_SELECT::ITEM g_vec_mode_opts[] = {
    { L"Rec.709 Cb/Cr", 0 },
    { L"Oklab a/b",     1 },
    { nullptr,          0 }
};

FILTER_ITEM_SELECT g_sc_vec_mode  = { L"Vectorscope Space",  0,    g_vec_mode_opts };
FILTER_ITEM_CHECK  g_sc_is_linear = { L"Linear HDR Input",   false };
FILTER_ITEM_TRACK  g_sc_hdr_ceil  = { L"HDR Ceiling (IRE/100)", 1.25, 1.0, 8.0, 0.05 };
FILTER_ITEM_TRACK  g_sc_stride    = { L"Sample Stride",      1.0,  1.0,  4.0,  1.0 };

void* g_scopes_items[] = {
    &g_sc_vec_mode, &g_sc_is_linear, &g_sc_hdr_ceil, &g_sc_stride, nullptr
};

bool proc_video_gpu_scopes(FILTER_PROC_VIDEO* video) {
    SCIO_FILTER_TRY
    if (!video || !video->get_image_texture2d || !g_gpu_engine) return true;
    ID3D11Texture2D* tex = video->get_image_texture2d();
    if (!tex) return true;

    ColorGpuCommand cmd{};
    cmd.op                      = ColorOp::GpuScopes;
    cmd.scopes.use_oklab_vector = (g_sc_vec_mode.value != 0);
    cmd.scopes.is_linear_in     = g_sc_is_linear.value;
    cmd.scopes.hdr_ceiling      = safe_finite_f(g_sc_hdr_ceil.value, 1.25f);
    cmd.scopes.stride           = clamp_i(static_cast<int>(std::llround(safe_finite(g_sc_stride.value, 1.0))), 1, 4);
    cmd.scopes.display_mode     = -1;

    ProjectColorPrefs prefs = get_project_prefs();
    prefs.scope_vector_oklab = cmd.scopes.use_oklab_vector;
    prefs.hdr_ceiling        = cmd.scopes.hdr_ceiling;
    set_project_prefs(prefs);

    g_gpu_engine->execute_command(tex, video->object ? video->object->frame : 0, cmd);
    return true;
    SCIO_FILTER_CATCH(true)
}

}

FILTER_PLUGIN_TABLE g_filter_dispatch = {
    FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER, // FLAG_HIDEMENU OR'd in RegisterPlugin if host >= 2011000
    L"ColorIO::Dispatch",
    L"GfxCore",
    L"ColorIO Zero-Copy HDR GPU Dispatch Bridge v1.0.0",
    g_disp_items,
    &proc_video_dispatch,
    nullptr, nullptr, nullptr
};

FILTER_PLUGIN_TABLE g_filter_aces_grade = {
    FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER,
    L"ColorIO ACES & Log Grading",
    L"GfxCore",
    L"ColorIO ACES 2.0 / 10 Cinema Camera IDTs + Bradford 3-Way + 6-Sector Curves + 7 ODTs v1.0.0",
    g_aces_items,
    &proc_video_aces_grade,
    nullptr, nullptr, nullptr
};

FILTER_PLUGIN_TABLE g_filter_gpu_scopes = {
    FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER,
    L"ColorIO GPU Scopes",
    L"GfxCore",
    L"ColorIO Real-Time GPU Atomic Waveform / RGB Parade / Vectorscope / CIE 1931 xy Scopes v1.0.0",
    g_scopes_items,
    &proc_video_gpu_scopes,
    nullptr, nullptr, nullptr
};

}

#include "common_textvec.hpp"
#include "../../PublicSDK/rgb_item.hpp"
#include "../../PublicSDK/aul2_dispatch.hpp"
#include "vector_types.hpp"
#include "gpu_renderer.hpp"

// Native AviUtl2 .auf2 Objects & Hidden Script Bridge inside TextVec.aux2:
//  1. "TextVec SVG & Lottie"    (FLAG_VIDEO | FLAG_INPUT | FLAG_USERDATA)
//  2. "TextVec Rich MTSDF Text" (FLAG_VIDEO | FLAG_INPUT | FLAG_USERDATA)
//  3. "TextVec Shape Layer"     (FLAG_VIDEO | FLAG_INPUT | FLAG_USERDATA)
//  4. "TextVec::Dispatch"       (FLAG_VIDEO | FLAG_FILTER | FLAG_HIDEMENU gated >= 2011000)

namespace textvec {

namespace {

struct TextVecInstance {
    int64_t effect_id    = 0;
    int     frames_drawn = 0;
};

void* proc_create_instance(int64_t effect_id) {
    try {
        auto* inst = new TextVecInstance();
        inst->effect_id = effect_id;
        return inst;
    } catch (...) {
        return nullptr;
    }
}

void proc_destroy_instance(int64_t , void* userdata) {
    try {
        delete static_cast<TextVecInstance*>(userdata);
    } catch (...) {
    }
}

FILTER_ITEM_SELECT::ITEM g_sv_preset_opts[] = {
    { L"Procedural Star Badge",   0 },
    { L"Animated Orbit Rings",    1 },
    { L"Vector Compass Emblem",   2 },
    { nullptr,                    0 }
};

FILTER_ITEM_SELECT::ITEM g_sv_loop_opts[] = {
    { L"Loop",        0 },
    { L"Ping-Pong",   1 },
    { L"Clamp",       2 },
    { L"Manual Time", 3 },
    { nullptr,        0 }
};

FILTER_ITEM_GROUP  g_sv_grp_src   = { L"Vector Source & Canvas", true };
FILTER_ITEM_TRACK  g_sv_w         = { L"Width",        1280.0,   64.0,  4096.0, 8.0 };
FILTER_ITEM_TRACK  g_sv_h         = { L"Height",        720.0,   64.0,  4096.0, 8.0 };
FILTER_ITEM_FILE   g_sv_file      = { L"Vector File",  L"",     L"Vector Files (*.svg;*.json)\0*.svg;*.json\0SVG (*.svg)\0*.svg\0Lottie JSON (*.json)\0*.json\0All Files (*.*)\0*.*\0" };
FILTER_ITEM_SELECT g_sv_preset    = { L"Fallback Preset", 0,    g_sv_preset_opts };

FILTER_ITEM_GROUP  g_sv_grp_trim  = { L"Motion Path Modifiers", true };
FILTER_ITEM_TRACK  g_sv_trim_s    = { L"Trim Start",     0.0,    0.0,   100.0,  0.1 };
FILTER_ITEM_TRACK  g_sv_trim_e    = { L"Trim End",     100.0,    0.0,   100.0,  0.1 };
FILTER_ITEM_TRACK  g_sv_trim_o    = { L"Trim Offset",    0.0, -100.0,   100.0,  0.1 };
FILTER_ITEM_TRACK  g_sv_sw_scale  = { L"Stroke Scale",   1.0,    0.0,    10.0,  0.02 };
FILTER_ITEM_TRACK  g_sv_dash_len  = { L"Dash Length",    0.0,    0.0,   200.0,  0.5 };
FILTER_ITEM_TRACK  g_sv_dash_gap  = { L"Dash Gap",       0.0,    0.0,   200.0,  0.5 };
FILTER_ITEM_TRACK  g_sv_dash_off  = { L"Dash Offset",    0.0,-1000.0,  1000.0,  1.0 };
FILTER_ITEM_TRACK  g_sv_path_off  = { L"Path Offset",    0.0,  -50.0,    50.0,  0.1 };
FILTER_ITEM_TRACK  g_sv_wig_amp   = { L"Wiggle Amp",     0.0,    0.0,    50.0,  0.1 };
FILTER_ITEM_TRACK  g_sv_wig_freq  = { L"Wiggle Freq",    3.0,    0.1,    20.0,  0.1 };

FILTER_ITEM_GROUP  g_sv_grp_anim  = { L"Playback & Transform", true };
FILTER_ITEM_TRACK  g_sv_speed     = { L"Speed",          1.0,   -5.0,     5.0,  0.02 };
FILTER_ITEM_SELECT g_sv_loop      = { L"Loop Mode",      0,     g_sv_loop_opts };
FILTER_ITEM_TRACK  g_sv_man_t     = { L"Manual Time",    0.0,    0.0,   600.0,  0.01 };
FILTER_ITEM_TRACK  g_sv_scale     = { L"Scale",          1.0,    0.05,   20.0,  0.01 };
FILTER_ITEM_TRACK  g_sv_rot       = { L"Rotate",         0.0,-3600.0,  3600.0,  0.5 };
FILTER_ITEM_TRACK  g_sv_px        = { L"Pos X",          0.0,-2000.0,  2000.0,  1.0 };
FILTER_ITEM_TRACK  g_sv_py        = { L"Pos Y",          0.0,-2000.0,  2000.0,  1.0 };
FILTER_ITEM_TRACK  g_sv_hdr       = { L"HDR Emission",   1.0,    0.1,    16.0,  0.05 };
FILTER_ITEM_GROUP  g_sv_grp_end   = { L"", true };

void* g_svg_lottie_items[] = {
    &g_sv_grp_src,  &g_sv_w, &g_sv_h, &g_sv_file, &g_sv_preset,
    &g_sv_grp_trim, &g_sv_trim_s, &g_sv_trim_e, &g_sv_trim_o, &g_sv_sw_scale,
                    &g_sv_dash_len, &g_sv_dash_gap, &g_sv_dash_off, &g_sv_path_off, &g_sv_wig_amp, &g_sv_wig_freq,
    &g_sv_grp_anim, &g_sv_speed, &g_sv_loop, &g_sv_man_t, &g_sv_scale, &g_sv_rot, &g_sv_px, &g_sv_py, &g_sv_hdr,
    &g_sv_grp_end,
    nullptr
};

bool proc_video_svg_lottie(FILTER_PROC_VIDEO* video) {
    SVEC_FILTER_TRY
    if (!g_cfg_enabled.load(std::memory_order_relaxed)) return true;
    if (!video || !video->get_image_texture2d || !g_gpu_renderer) return false;

    int w = clamp_i(static_cast<int>(std::llround(safe_finite(g_sv_w.value, 1280.0))), 64, static_cast<int>(kMaxCanvasDim));
    int h = clamp_i(static_cast<int>(std::llround(safe_finite(g_sv_h.value,  720.0))), 64, static_cast<int>(kMaxCanvasDim));
    if (video->set_image_data) video->set_image_data(nullptr, w, h);

    ID3D11Texture2D* tex = video->get_image_texture2d();
    if (!tex) return false;

    VectorRequest req{};
    req.op          = VectorOp::SvgOrLottie;
    req.width       = w;
    req.height      = h;
    req.object_time = (video->object) ? safe_finite(video->object->time, 0.0) : 0.0;
    req.frame_index = (video->object) ? video->object->frame : 0;

    auto& sl = req.svg_lottie;
    if (g_sv_file.value && g_sv_file.value[0] != L'\0') sl.file_path = g_sv_file.value;
    sl.preset           = clamp_i(g_sv_preset.value, 0, 2);
    sl.mods.trim_start  = safe_finite_f(g_sv_trim_s.value,   0.0f);
    sl.mods.trim_end    = safe_finite_f(g_sv_trim_e.value, 100.0f);
    sl.mods.trim_offset = safe_finite_f(g_sv_trim_o.value,   0.0f);
    sl.mods.stroke_scale= safe_finite_f(g_sv_sw_scale.value, 1.0f);
    sl.mods.dash_len    = safe_finite_f(g_sv_dash_len.value, 0.0f);
    sl.mods.dash_gap    = safe_finite_f(g_sv_dash_gap.value, 0.0f);
    sl.mods.dash_offset = safe_finite_f(g_sv_dash_off.value, 0.0f);
    sl.mods.path_offset = safe_finite_f(g_sv_path_off.value, 0.0f);
    sl.mods.wiggle_amp  = safe_finite_f(g_sv_wig_amp.value,  0.0f);
    sl.mods.wiggle_freq = safe_finite_f(g_sv_wig_freq.value, 3.0f);
    sl.speed            = safe_finite_f(g_sv_speed.value,    1.0f);
    sl.loop_mode        = clamp_i(g_sv_loop.value, 0, 3);
    sl.manual_time      = safe_finite_f(g_sv_man_t.value,    0.0f);
    sl.use_manual_t     = (sl.loop_mode == 3);
    sl.scale            = safe_finite_f(g_sv_scale.value,    1.0f);
    sl.rotate_deg       = safe_finite_f(g_sv_rot.value,      0.0f);
    sl.pos_x            = safe_finite_f(g_sv_px.value,       0.0f);
    sl.pos_y            = safe_finite_f(g_sv_py.value,       0.0f);
    sl.hdr_boost        = safe_finite_f(g_sv_hdr.value,      1.0f);

    bool ok = g_gpu_renderer->render(tex, req);
    if (g_host_version.load(std::memory_order_relaxed) >= kVerUserDataSafe && video->userdata) {
        static_cast<TextVecInstance*>(video->userdata)->frames_drawn++;
    }
    return ok;
    SVEC_FILTER_CATCH(false)
}

FILTER_ITEM_SELECT::ITEM g_tx_align_opts[] = {
    { L"Left",   0 },
    { L"Center", 1 },
    { L"Right",  2 },
    { nullptr,   0 }
};

FILTER_ITEM_GROUP  g_tx_grp_txt   = { L"Rich Typography & Variable Axes", true };
FILTER_ITEM_TRACK  g_tx_w         = { L"Width",           1280.0,  64.0, 4096.0, 8.0 };
FILTER_ITEM_TRACK  g_tx_h         = { L"Height",           720.0,  64.0, 4096.0, 8.0 };
FILTER_ITEM_TEXT   g_tx_text      = { L"Text",            L"AviUtl2 TextVec\nMTSDF Typography" };
FILTER_ITEM_STRING g_tx_font      = { L"Font Family",     L"Segoe UI" };
FILTER_ITEM_SELECT g_tx_align     = { L"Alignment",        1,     g_tx_align_opts };
FILTER_ITEM_CHECK  g_tx_vertical  = { L"Vertical CJK",     false };
FILTER_ITEM_CHECK  g_tx_word_wrap = { L"Word Wrap",        false };
FILTER_ITEM_TRACK  g_tx_box_w     = { L"Wrap Width",       0.0,   0.0, 4096.0, 8.0 };
FILTER_ITEM_TRACK  g_tx_weight    = { L"Weight (wght)",    400.0, 100.0,  900.0, 10.0 };
FILTER_ITEM_TRACK  g_tx_wdth      = { L"Width Axis (wdth)",100.0,  50.0,  200.0,  1.0 };
FILTER_ITEM_TRACK  g_tx_slant     = { L"Slant (slnt)",       0.0, -20.0,   20.0,  0.5 };
FILTER_ITEM_TRACK  g_tx_track     = { L"Tracking",           0.0, -50.0,  200.0,  0.5 };
FILTER_ITEM_TRACK  g_tx_lspace    = { L"Line Spacing",       1.2,   0.5,    3.0,  0.05 };
FILTER_ITEM_TRACK  g_tx_size      = { L"Font Size",         72.0,  12.0,  512.0,  1.0 };
FILTER_ITEM_TRACK  g_tx_zoom      = { L"Zoom (%)",         100.0,  10.0, 1000.0,  1.0 };
FILTER_ITEM_TRACK  g_tx_rot       = { L"Rotate",             0.0,-360.0,  360.0,  0.5 };

FILTER_ITEM_GROUP  g_tx_grp_anim  = { L"Per-Character Range Animator", false };
FILTER_ITEM_TRACK  g_tx_an_prog   = { L"Anim Progress",      1.0,   0.0,    1.0,  0.01 };
FILTER_ITEM_TRACK  g_tx_an_stag   = { L"Anim Stagger",       0.0,   0.0,    1.0,  0.01 };
FILTER_ITEM_TRACK  g_tx_an_dx     = { L"Char Offset X",      0.0,-500.0,  500.0,  1.0 };
FILTER_ITEM_TRACK  g_tx_an_dy     = { L"Char Offset Y",      0.0,-500.0,  500.0,  1.0 };
FILTER_ITEM_TRACK  g_tx_an_scl    = { L"Char Scale",         1.0,   0.0,    5.0,  0.02 };
FILTER_ITEM_TRACK  g_tx_an_rot    = { L"Char Rotate",        0.0,-360.0,  360.0,  1.0 };
FILTER_ITEM_TRACK  g_tx_an_alp    = { L"Char Alpha",         1.0,   0.0,    1.0,  0.01 };

FILTER_ITEM_GROUP  g_tx_grp_style = { L"MTSDF Fill, Dual Outline, Glow & Shadow", true };
aul2box::RgbItem  g_tx_fill_col  = { L"Fill Color",      0xFFFFFF };
FILTER_ITEM_TRACK  g_tx_hdr       = { L"HDR Emission",       1.0,   0.1,   16.0,  0.05 };
FILTER_ITEM_TRACK  g_tx_out_w     = { L"Outline Width",      2.0,   0.0,   32.0,  0.1 };
aul2box::RgbItem  g_tx_out_c1    = { L"Outline Color 1", 0x182438 };
aul2box::RgbItem  g_tx_out_c2    = { L"Outline Color 2", 0x38CCFF };
FILTER_ITEM_TRACK  g_tx_bevel     = { L"Bevel Strength",     0.25,  0.0,    1.0,  0.02 };
FILTER_ITEM_TRACK  g_tx_glow_r    = { L"Glow Radius",        4.0,   0.0,   32.0,  0.1 };
FILTER_ITEM_TRACK  g_tx_glow_i    = { L"Glow Intensity",     0.8,   0.0,    8.0,  0.05 };
aul2box::RgbItem  g_tx_glow_c    = { L"Glow Color",      0x44AAFF };
FILTER_ITEM_TRACK  g_tx_sh_op     = { L"Shadow Opacity",     0.55,  0.0,    1.0,  0.02 };
FILTER_ITEM_TRACK  g_tx_sh_blur   = { L"Shadow Blur",        6.0,   0.0,   32.0,  0.2 };
FILTER_ITEM_TRACK  g_tx_sh_dx     = { L"Shadow X",           6.0,-100.0,  100.0,  0.5 };
FILTER_ITEM_TRACK  g_tx_sh_dy     = { L"Shadow Y",           8.0,-100.0,  100.0,  0.5 };
aul2box::RgbItem  g_tx_sh_col    = { L"Shadow Color",    0x000000 };
FILTER_ITEM_GROUP  g_tx_grp_end   = { L"", true };

void* g_mtsdf_text_items[] = {
    &g_tx_grp_txt,   &g_tx_w, &g_tx_h, &g_tx_text, &g_tx_font, &g_tx_align,
                     &g_tx_vertical, &g_tx_word_wrap, &g_tx_box_w,
                     &g_tx_weight, &g_tx_wdth, &g_tx_slant, &g_tx_track, &g_tx_lspace,
                     &g_tx_size, &g_tx_zoom, &g_tx_rot,
    &g_tx_grp_anim,  &g_tx_an_prog, &g_tx_an_stag, &g_tx_an_dx, &g_tx_an_dy,
                     &g_tx_an_scl, &g_tx_an_rot, &g_tx_an_alp,
    &g_tx_grp_style, &g_tx_fill_col, &g_tx_hdr, &g_tx_out_w, &g_tx_out_c1, &g_tx_out_c2,
                     &g_tx_bevel, &g_tx_glow_r, &g_tx_glow_i, &g_tx_glow_c,
                     &g_tx_sh_op, &g_tx_sh_blur, &g_tx_sh_dx, &g_tx_sh_dy, &g_tx_sh_col,
    &g_tx_grp_end,
    nullptr
};

bool proc_video_mtsdf_text(FILTER_PROC_VIDEO* video) {
    SVEC_FILTER_TRY
    if (!g_cfg_enabled.load(std::memory_order_relaxed)) return true;
    if (!video || !video->get_image_texture2d || !g_gpu_renderer) return false;

    int w = clamp_i(static_cast<int>(std::llround(safe_finite(g_tx_w.value, 1280.0))), 64, static_cast<int>(kMaxCanvasDim));
    int h = clamp_i(static_cast<int>(std::llround(safe_finite(g_tx_h.value,  720.0))), 64, static_cast<int>(kMaxCanvasDim));
    if (video->set_image_data) video->set_image_data(nullptr, w, h);

    ID3D11Texture2D* tex = video->get_image_texture2d();
    if (!tex) return false;

    VectorRequest req{};
    req.op          = VectorOp::MtsdfText;
    req.width       = w;
    req.height      = h;
    req.object_time = (video->object) ? safe_finite(video->object->time, 0.0) : 0.0;
    req.frame_index = (video->object) ? video->object->frame : 0;

    auto& tx = req.text;
    tx.text         = (g_tx_text.value) ? g_tx_text.value : L"";
    tx.font_family  = (g_tx_font.value && g_tx_font.value[0] != L'\0') ? g_tx_font.value : L"Segoe UI";
    tx.align           = clamp_i(g_tx_align.value, 0, 2);
    tx.vertical        = g_tx_vertical.value;
    tx.word_wrap       = g_tx_word_wrap.value;
    tx.box_width       = safe_finite_f(g_tx_box_w.value, 0.0f);
    tx.weight          = safe_finite_f(g_tx_weight.value, 400.0f);
    tx.width_axis      = safe_finite_f(g_tx_wdth.value,   100.0f);
    tx.slant           = safe_finite_f(g_tx_slant.value,    0.0f);
    tx.tracking        = safe_finite_f(g_tx_track.value,    0.0f);
    tx.line_spacing    = safe_finite_f(g_tx_lspace.value,   1.2f);
    tx.font_size       = safe_finite_f(g_tx_size.value,    72.0f);
    tx.zoom            = safe_finite_f(g_tx_zoom.value,   100.0f) * 0.01f;
    tx.rotate_deg      = safe_finite_f(g_tx_rot.value,      0.0f);
    tx.anim_progress   = clamp_f(safe_finite_f(g_tx_an_prog.value, 1.0f), 0.0f, 1.0f);
    tx.anim_stagger    = clamp_f(safe_finite_f(g_tx_an_stag.value, 0.0f), 0.0f, 1.0f);
    tx.anim_offset_x   = safe_finite_f(g_tx_an_dx.value, 0.0f);
    tx.anim_offset_y   = safe_finite_f(g_tx_an_dy.value, 0.0f);
    tx.anim_scale      = clamp_f(safe_finite_f(g_tx_an_scl.value, 1.0f), 0.0f, 10.0f);
    tx.anim_rotate_deg = safe_finite_f(g_tx_an_rot.value, 0.0f);
    tx.anim_alpha      = clamp_f(safe_finite_f(g_tx_an_alp.value, 1.0f), 0.0f, 1.0f);

    tx.fill_rgb[0]     = static_cast<float>(g_tx_fill_col.value.r) / 255.0f;
    tx.fill_rgb[1]     = static_cast<float>(g_tx_fill_col.value.g) / 255.0f;
    tx.fill_rgb[2]     = static_cast<float>(g_tx_fill_col.value.b) / 255.0f;
    tx.hdr_boost       = safe_finite_f(g_tx_hdr.value,      1.0f);
    tx.outline_width   = safe_finite_f(g_tx_out_w.value,    2.0f);
    tx.outline_rgb1[0] = static_cast<float>(g_tx_out_c1.value.r) / 255.0f;
    tx.outline_rgb1[1] = static_cast<float>(g_tx_out_c1.value.g) / 255.0f;
    tx.outline_rgb1[2] = static_cast<float>(g_tx_out_c1.value.b) / 255.0f;
    tx.outline_rgb2[0] = static_cast<float>(g_tx_out_c2.value.r) / 255.0f;
    tx.outline_rgb2[1] = static_cast<float>(g_tx_out_c2.value.g) / 255.0f;
    tx.outline_rgb2[2] = static_cast<float>(g_tx_out_c2.value.b) / 255.0f;
    tx.bevel_strength  = safe_finite_f(g_tx_bevel.value,    0.25f);
    tx.glow_radius     = safe_finite_f(g_tx_glow_r.value,   4.0f);
    tx.glow_intensity  = safe_finite_f(g_tx_glow_i.value,   0.8f);
    tx.glow_rgb[0]     = static_cast<float>(g_tx_glow_c.value.r) / 255.0f;
    tx.glow_rgb[1]     = static_cast<float>(g_tx_glow_c.value.g) / 255.0f;
    tx.glow_rgb[2]     = static_cast<float>(g_tx_glow_c.value.b) / 255.0f;
    tx.shadow_opacity  = safe_finite_f(g_tx_sh_op.value,    0.55f);
    tx.shadow_blur     = safe_finite_f(g_tx_sh_blur.value,  6.0f);
    tx.shadow_dx       = safe_finite_f(g_tx_sh_dx.value,    6.0f);
    tx.shadow_dy       = safe_finite_f(g_tx_sh_dy.value,    8.0f);
    tx.shadow_rgb[0]   = static_cast<float>(g_tx_sh_col.value.r) / 255.0f;
    tx.shadow_rgb[1]   = static_cast<float>(g_tx_sh_col.value.g) / 255.0f;
    tx.shadow_rgb[2]   = static_cast<float>(g_tx_sh_col.value.b) / 255.0f;

    bool ok = g_gpu_renderer->render(tex, req);
    if (g_host_version.load(std::memory_order_relaxed) >= kVerUserDataSafe && video->userdata) {
        static_cast<TextVecInstance*>(video->userdata)->frames_drawn++;
    }
    return ok;
    SVEC_FILTER_CATCH(false)
}

FILTER_ITEM_SELECT::ITEM g_sh_type_opts[] = {
    { L"Rounded Rectangle", 0 },
    { L"Star",              1 },
    { L"Polygon",           2 },
    { L"Ring / Donut",      3 },
    { L"Gear / Burst",      4 },
    { nullptr,              0 }
};

FILTER_ITEM_SELECT::ITEM g_sh_fill_opts[] = {
    { L"Solid Fill",      0 },
    { L"Linear Gradient", 1 },
    { L"Radial Gradient", 2 },
    { L"No Fill",         3 },
    { nullptr,            0 }
};

FILTER_ITEM_SELECT::ITEM g_sh_cap_opts[] = {
    { L"Butt",   0 },
    { L"Round",  1 },
    { L"Square", 2 },
    { nullptr,   0 }
};

FILTER_ITEM_SELECT::ITEM g_sh_join_opts[] = {
    { L"Miter", 0 },
    { L"Round", 1 },
    { L"Bevel", 2 },
    { nullptr,  0 }
};

FILTER_ITEM_GROUP  g_sh_grp_geom = { L"Parametric Shape Geometry", true };
FILTER_ITEM_TRACK  g_sh_w        = { L"Width",         1280.0,  64.0, 4096.0, 8.0 };
FILTER_ITEM_TRACK  g_sh_h        = { L"Height",         720.0,  64.0, 4096.0, 8.0 };
FILTER_ITEM_SELECT g_sh_type     = { L"Shape Type",       1,    g_sh_type_opts };
FILTER_ITEM_TRACK  g_sh_sw       = { L"Shape Width",    340.0,  16.0, 2048.0, 1.0 };
FILTER_ITEM_TRACK  g_sh_sh       = { L"Shape Height",   340.0,  16.0, 2048.0, 1.0 };
FILTER_ITEM_TRACK  g_sh_radius   = { L"Corner Radius",   36.0,   0.0,  512.0, 1.0 };
FILTER_ITEM_TRACK  g_sh_pts      = { L"Points",           5.0,   3.0,   32.0, 1.0 };
FILTER_ITEM_TRACK  g_sh_inner    = { L"Inner Ratio",      0.45,  0.1,    0.95, 0.01 };

FILTER_ITEM_GROUP  g_sh_grp_mod  = { L"Trim Paths, Dash & Wiggle", true };
FILTER_ITEM_TRACK  g_sh_trim_s   = { L"Trim Start",       0.0,   0.0,  100.0, 0.1 };
FILTER_ITEM_TRACK  g_sh_trim_e   = { L"Trim End",       100.0,   0.0,  100.0, 0.1 };
FILTER_ITEM_TRACK  g_sh_trim_o   = { L"Trim Offset",      0.0,-100.0,  100.0, 0.1 };
FILTER_ITEM_TRACK  g_sh_dash_l   = { L"Dash Length",      0.0,   0.0,  200.0, 0.5 };
FILTER_ITEM_TRACK  g_sh_dash_g   = { L"Dash Gap",         0.0,   0.0,  200.0, 0.5 };
FILTER_ITEM_TRACK  g_sh_dash_o   = { L"Dash Offset",      0.0,-1000.0,1000.0, 1.0 };
FILTER_ITEM_TRACK  g_sh_poff     = { L"Path Offset",      0.0, -50.0,   50.0, 0.1 };
FILTER_ITEM_TRACK  g_sh_wamp     = { L"Wiggle Amp",       0.0,   0.0,   50.0, 0.1 };
FILTER_ITEM_TRACK  g_sh_wfreq    = { L"Wiggle Freq",      4.0,   0.5,   20.0, 0.1 };
FILTER_ITEM_TRACK  g_sh_wspd     = { L"Wiggle Speed",     1.5,  -10.0,  10.0, 0.05 };

FILTER_ITEM_GROUP  g_sh_grp_pnt  = { L"Gradient Fill & HDR Stroke", true };
FILTER_ITEM_SELECT g_sh_fill_m   = { L"Fill Mode",        1,    g_sh_fill_opts };
aul2box::RgbItem  g_sh_fc1      = { L"Fill Color 1",   0x2EA6FF };
aul2box::RgbItem  g_sh_fc2      = { L"Fill Color 2",   0xF23D9E };
FILTER_ITEM_TRACK  g_sh_gang     = { L"Gradient Angle",  45.0,-360.0,  360.0, 1.0 };
FILTER_ITEM_TRACK  g_sh_fop      = { L"Fill Opacity",     0.85,  0.0,    1.0, 0.01 };
FILTER_ITEM_TRACK  g_sh_str_w    = { L"Stroke Width",    12.0,   0.0,  100.0, 0.5 };
aul2box::RgbItem  g_sh_str_c    = { L"Stroke Color",   0xFFF5D1 };
FILTER_ITEM_TRACK  g_sh_str_hdr  = { L"Stroke HDR",       2.0,   0.1,   16.0, 0.05 };
FILTER_ITEM_SELECT g_sh_cap      = { L"Line Cap",         1,    g_sh_cap_opts };
FILTER_ITEM_SELECT g_sh_join     = { L"Line Join",        1,    g_sh_join_opts };
FILTER_ITEM_TRACK  g_sh_scale    = { L"Scale",            1.0,   0.05,  20.0, 0.01 };
FILTER_ITEM_TRACK  g_sh_rot      = { L"Rotate",           0.0,-3600.0,3600.0, 0.5 };
FILTER_ITEM_GROUP  g_sh_grp_end  = { L"", true };

void* g_shape_layer_items[] = {
    &g_sh_grp_geom, &g_sh_w, &g_sh_h, &g_sh_type, &g_sh_sw, &g_sh_sh, &g_sh_radius, &g_sh_pts, &g_sh_inner,
    &g_sh_grp_mod,  &g_sh_trim_s, &g_sh_trim_e, &g_sh_trim_o, &g_sh_dash_l, &g_sh_dash_g, &g_sh_dash_o,
                    &g_sh_poff, &g_sh_wamp, &g_sh_wfreq, &g_sh_wspd,
    &g_sh_grp_pnt,  &g_sh_fill_m, &g_sh_fc1, &g_sh_fc2, &g_sh_gang, &g_sh_fop,
                    &g_sh_str_w, &g_sh_str_c, &g_sh_str_hdr, &g_sh_cap, &g_sh_join, &g_sh_scale, &g_sh_rot,
    &g_sh_grp_end,
    nullptr
};

bool proc_video_shape_layer(FILTER_PROC_VIDEO* video) {
    SVEC_FILTER_TRY
    if (!g_cfg_enabled.load(std::memory_order_relaxed)) return true;
    if (!video || !video->get_image_texture2d || !g_gpu_renderer) return false;

    int w = clamp_i(static_cast<int>(std::llround(safe_finite(g_sh_w.value, 1280.0))), 64, static_cast<int>(kMaxCanvasDim));
    int h = clamp_i(static_cast<int>(std::llround(safe_finite(g_sh_h.value,  720.0))), 64, static_cast<int>(kMaxCanvasDim));
    if (video->set_image_data) video->set_image_data(nullptr, w, h);

    ID3D11Texture2D* tex = video->get_image_texture2d();
    if (!tex) return false;

    VectorRequest req{};
    req.op          = VectorOp::ParametricShape;
    req.width       = w;
    req.height      = h;
    req.object_time = (video->object) ? safe_finite(video->object->time, 0.0) : 0.0;
    req.frame_index = (video->object) ? video->object->frame : 0;

    auto& sh = req.shape;
    sh.shape_type       = clamp_i(g_sh_type.value, 0, 4);
    sh.size_w           = safe_finite_f(g_sh_sw.value, 340.0f);
    sh.size_h           = safe_finite_f(g_sh_sh.value, 340.0f);
    sh.corner_radius    = safe_finite_f(g_sh_radius.value, 36.0f);
    sh.points           = clamp_i(static_cast<int>(std::llround(safe_finite(g_sh_pts.value, 5.0))), 3, 32);
    sh.inner_ratio      = safe_finite_f(g_sh_inner.value, 0.45f);
    sh.mods.trim_start  = safe_finite_f(g_sh_trim_s.value,   0.0f);
    sh.mods.trim_end    = safe_finite_f(g_sh_trim_e.value, 100.0f);
    sh.mods.trim_offset = safe_finite_f(g_sh_trim_o.value,   0.0f);
    sh.mods.dash_len    = safe_finite_f(g_sh_dash_l.value,   0.0f);
    sh.mods.dash_gap    = safe_finite_f(g_sh_dash_g.value,   0.0f);
    sh.mods.dash_offset = safe_finite_f(g_sh_dash_o.value,   0.0f);
    sh.mods.path_offset = safe_finite_f(g_sh_poff.value,     0.0f);
    sh.mods.wiggle_amp  = safe_finite_f(g_sh_wamp.value,     0.0f);
    sh.mods.wiggle_freq = safe_finite_f(g_sh_wfreq.value,    4.0f);
    sh.wiggle_speed     = safe_finite_f(g_sh_wspd.value,     1.5f);
    sh.fill_mode        = clamp_i(g_sh_fill_m.value, 0, 3);
    sh.fill_rgb1[0]     = static_cast<float>(g_sh_fc1.value.r) / 255.0f;
    sh.fill_rgb1[1]     = static_cast<float>(g_sh_fc1.value.g) / 255.0f;
    sh.fill_rgb1[2]     = static_cast<float>(g_sh_fc1.value.b) / 255.0f;
    sh.fill_rgb2[0]     = static_cast<float>(g_sh_fc2.value.r) / 255.0f;
    sh.fill_rgb2[1]     = static_cast<float>(g_sh_fc2.value.g) / 255.0f;
    sh.fill_rgb2[2]     = static_cast<float>(g_sh_fc2.value.b) / 255.0f;
    sh.grad_angle       = safe_finite_f(g_sh_gang.value,    45.0f);
    sh.fill_opacity     = safe_finite_f(g_sh_fop.value,      0.85f);
    sh.stroke_width     = safe_finite_f(g_sh_str_w.value,   12.0f);
    sh.stroke_rgb[0]    = static_cast<float>(g_sh_str_c.value.r) / 255.0f;
    sh.stroke_rgb[1]    = static_cast<float>(g_sh_str_c.value.g) / 255.0f;
    sh.stroke_rgb[2]    = static_cast<float>(g_sh_str_c.value.b) / 255.0f;
    sh.stroke_hdr       = safe_finite_f(g_sh_str_hdr.value,  2.0f);
    sh.line_cap         = clamp_i(g_sh_cap.value,  0, 2);
    sh.line_join        = clamp_i(g_sh_join.value, 0, 2);
    sh.scale            = safe_finite_f(g_sh_scale.value,    1.0f);
    sh.rotate_deg       = safe_finite_f(g_sh_rot.value,      0.0f);

    bool ok = g_gpu_renderer->render(tex, req);
    if (g_host_version.load(std::memory_order_relaxed) >= kVerUserDataSafe && video->userdata) {
        static_cast<TextVecInstance*>(video->userdata)->frames_drawn++;
    }
    return ok;
    SVEC_FILTER_CATCH(false)
}

FILTER_ITEM_TRACK  g_disp_token     = { L"token",     0.0, 0.0, 2147483647.0, 1.0 };
FILTER_ITEM_STRING g_disp_token_str = { L"token_str", L"" };
void* g_disp_items[] = { &g_disp_token, &g_disp_token_str, nullptr };

int32_t parse_dispatch_token() noexcept {
    if (g_disp_token_str.value && g_disp_token_str.value[0] != L'\0') {
        wchar_t* endp = nullptr;
        long long parsed = std::wcstoll(g_disp_token_str.value, &endp, 10);
        if (endp != g_disp_token_str.value && !*endp && parsed > 0 && parsed <= 0x7FFFFFFFLL) {
            return static_cast<int32_t>(parsed);
        }
        return 0;
    }
    double v = safe_finite(g_disp_token.value, 0.0);
    if (v >= 1.0 && v <= 2147483647.0) {
        return static_cast<int32_t>(std::llround(v));
    }
    return 0;
}

bool proc_video_dispatch(FILTER_PROC_VIDEO* video) {
    SVEC_FILTER_TRY
    if (!video) return true;

    int32_t tok = parse_dispatch_token();
    if (tok <= 0) return true;
    aul2_dispatch::Receipt receipt(tok);

    if (!g_cfg_enabled.load(std::memory_order_relaxed)) {
        if (g_cmd_queue) {
            VectorRequest discarded{};
            g_cmd_queue->consume(tok, discarded);
        }
        receipt.status = aul2_dispatch::unavailable;
        return true;
    }
    if (!video->get_image_texture2d || !g_cmd_queue || !g_gpu_renderer) {
        receipt.status = aul2_dispatch::unavailable;
        return true;
    }

    VectorRequest req{};
    if (!g_cmd_queue->consume(tok, req)) {
        receipt.status = aul2_dispatch::unavailable;
        return true;
    }

    if (req.width > 0 && req.height > 0 && video->set_image_data &&
        (!video->object || !video->object->is_filter_object())) {
        int cur_w = video->object ? video->object->width  : 0;
        int cur_h = video->object ? video->object->height : 0;
        if (cur_w != req.width || cur_h != req.height) {
            video->set_image_data(nullptr, req.width, req.height);
        }
    }

    ID3D11Texture2D* tex = video->get_image_texture2d();
    if (!tex) {
        receipt.status = aul2_dispatch::unavailable;
        return true;
    }

    if (video->object) {
        if (req.object_time <= 0.0 && video->object->time > 0.0) {
            req.object_time = safe_finite(video->object->time, 0.0);
        }
        req.frame_index = video->object->frame;
    }

    receipt.status = aul2_dispatch::failed;
    receipt.complete(g_gpu_renderer->render(tex, req));
    return true;
    SVEC_FILTER_CATCH(true)
}

}

FILTER_PLUGIN_TABLE g_filter_svg_lottie = {
    FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_INPUT, // FLAG_USERDATA gated >= 2005600 in RegisterPlugin
    L"TextVec SVG & Lottie",
    L"GfxCore",
    L"TextVec Zero-Dependency Native SVG & Lottie Vector Animation Engine (4xMSAA HDR + Trim Paths) v1.0.0",
    g_svg_lottie_items,
    &proc_video_svg_lottie,
    nullptr,
    &proc_create_instance,
    &proc_destroy_instance
};

FILTER_PLUGIN_TABLE g_filter_mtsdf_text = {
    FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_INPUT, // FLAG_USERDATA gated >= 2005600 in RegisterPlugin
    L"TextVec Rich MTSDF Text",
    L"GfxCore",
    L"TextVec DirectWrite Variable Fonts / COLR Emoji + Exact Analytical 4-Channel MTSDF Typography v1.0.0",
    g_mtsdf_text_items,
    &proc_video_mtsdf_text,
    nullptr,
    &proc_create_instance,
    &proc_destroy_instance
};

FILTER_PLUGIN_TABLE g_filter_shape_layer = {
    FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_INPUT, // FLAG_USERDATA gated >= 2005600 in RegisterPlugin
    L"TextVec Shape Layer",
    L"GfxCore",
    L"TextVec Motion-Graphics Shape Layer (Trim Paths + Dash + Wiggle + Gradients + HDR Stroke) v1.0.0",
    g_shape_layer_items,
    &proc_video_shape_layer,
    nullptr,
    &proc_create_instance,
    &proc_destroy_instance
};

FILTER_PLUGIN_TABLE g_filter_dispatch = {
    FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER, // FLAG_HIDEMENU OR'd in RegisterPlugin if host >= 2011000
    L"TextVec::Dispatch",
    L"GfxCore",
    L"TextVec Zero-Copy Hardware HDR Script Bridge v1.0.0",
    g_disp_items,
    &proc_video_dispatch,
    nullptr,
    nullptr,
    nullptr
};

}

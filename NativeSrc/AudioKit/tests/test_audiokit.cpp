#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <limits>
#include <map>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#include "logger2.h"
#include "config2.h"
#include "cache2.h"
#include "module2.h"
#include "filter2.h"
#include "plugin2.h"
#include "../../PublicSDK/aul2box_bus.hpp"

namespace {

constexpr double kPi    = 3.14159265358979323846;
constexpr double kTwoPi = 6.28318530717958647692;

int g_pass = 0;
int g_fail = 0;
int g_skip = 0;

void check_cond(bool cond, const char* name, const char* detail = "") {
    if (cond) {
        ++g_pass;
        std::printf("  [PASS] %s %s\n", name, detail);
    } else {
        ++g_fail;
        std::printf("  [FAIL] %s %s\n", name, detail);
    }
}

void skip_cond(const char* name, const char* detail = "") {
    ++g_skip;
    std::printf("  [SKIP] %s %s\n", name, detail);
}

struct RegisteredMenu {
    std::wstring name;
    void (*fn)(EDIT_SECTION*);
};

std::vector<FILTER_PLUGIN_TABLE*> g_reg_filters;
std::vector<RegisteredMenu>       g_reg_edit_menus;
std::vector<RegisteredMenu>       g_reg_obj_menus;
SCRIPT_MODULE_TABLE*              g_reg_mod = nullptr;
std::wstring                      g_reg_mod_name;
std::vector<std::wstring>         g_reg_mod_names;
HWND                              g_reg_dock_hwnd = nullptr;
std::wstring                      g_reg_dock_name;
void (*g_clear_cache_cb)(EDIT_SECTION*) = nullptr;

void mock_log(LOG_HANDLE*, LPCWSTR msg)   { if (msg) std::wprintf(L"    [LOG] %ls\n", msg); }
void mock_info(LOG_HANDLE*, LPCWSTR msg)  { if (msg) std::wprintf(L"    [INFO] %ls\n", msg); }
void mock_warn(LOG_HANDLE*, LPCWSTR msg)  { if (msg) std::wprintf(L"    [WARN] %ls\n", msg); }
void mock_error(LOG_HANDLE*, LPCWSTR msg) { if (msg) std::wprintf(L"    [ERR] %ls\n", msg); }
LOG_HANDLE g_mock_logger = { mock_log, mock_info, mock_warn, mock_error, mock_log };

struct MockAudioFile {
    std::wstring       path;
    int                sample_rate = 48000;
    std::vector<float> left;
    std::vector<float> right;
};
MockAudioFile g_mock_audio_file;
bool          g_mock_cache_enabled = true;

bool mock_get_audio_file_info(LPCWSTR file, AUDIO_INFO* info, int info_size) {
    if (!g_mock_cache_enabled || !file || !info || info_size < static_cast<int>(sizeof(AUDIO_INFO))) return false;
    if (g_mock_audio_file.path != file) return false;
    info->sample_num = static_cast<int64_t>(g_mock_audio_file.left.size());
    info->rate       = g_mock_audio_file.sample_rate;
    info->channel    = 2;
    info->track_num  = 1;
    info->total_time = static_cast<double>(info->sample_num) / static_cast<double>(info->rate);
    return true;
}

int mock_get_audio_file_data(LPCWSTR file, int , int64_t sample_index, int sample_num, float* buffer0, float* buffer1) {
    if (!g_mock_cache_enabled || !file || !buffer0 || !buffer1 || sample_num <= 0) return 0;
    if (g_mock_audio_file.path != file) return 0;
    const int64_t total = static_cast<int64_t>(g_mock_audio_file.left.size());
    if (sample_index < 0 || sample_index >= total) return 0;
    const int avail = static_cast<int>(std::min<int64_t>(sample_num, total - sample_index));
    std::memcpy(buffer0, g_mock_audio_file.left.data() + sample_index, static_cast<size_t>(avail) * sizeof(float));
    std::memcpy(buffer1, g_mock_audio_file.right.data() + sample_index, static_cast<size_t>(avail) * sizeof(float));
    return avail;
}

CACHE_HANDLE g_mock_cache{};

struct MockObject {
    int                id = 0;
    OBJECT_LAYER_FRAME lf = { 0, 0, 0 };
    std::wstring       effect_name;
    std::string        media_path_utf8;
};

struct CreatedMediaCall {
    std::wstring path;
    int          layer  = 0;
    int          frame  = 0;
    int          length = 0;
    DWORD        tid    = 0;
};

EDIT_INFO g_mock_edit_info{};
MockObject g_mock_audio_obj{};
MockObject g_mock_video_obj{};
OBJECT_HANDLE g_mock_focus_obj = nullptr;

std::vector<BPM_INFO>                       g_rec_bpms;
std::vector<std::pair<int, std::wstring>>   g_rec_marks;
std::vector<std::pair<OBJECT_HANDLE, int>>  g_rec_sections;
std::vector<CreatedMediaCall>               g_rec_created_media;

OBJECT_HANDLE mock_find_object(int layer, int frame) {
    if (layer == g_mock_audio_obj.lf.layer && frame <= g_mock_audio_obj.lf.end) return &g_mock_audio_obj;
    if (layer == g_mock_video_obj.lf.layer && frame <= g_mock_video_obj.lf.end) return &g_mock_video_obj;
    return nullptr;
}
OBJECT_LAYER_FRAME mock_get_object_layer_frame(OBJECT_HANDLE obj) {
    if (obj == &g_mock_audio_obj) return g_mock_audio_obj.lf;
    if (obj == &g_mock_video_obj) return g_mock_video_obj.lf;
    return OBJECT_LAYER_FRAME{ 0, 0, 0 };
}
LPCSTR mock_get_object_item_value(OBJECT_HANDLE obj, LPCWSTR effect, LPCWSTR item) {
    if (obj == &g_mock_audio_obj && effect && item
        && std::wcscmp(effect, L"音声ファイル") == 0
        && std::wcscmp(item, L"ファイル") == 0) {
        return g_mock_audio_obj.media_path_utf8.c_str();
    }
    return nullptr;
}
OBJECT_HANDLE mock_get_focus_object() { return g_mock_focus_obj; }
int mock_get_selected_object_num() { return g_mock_focus_obj ? 1 : 0; }
OBJECT_HANDLE mock_get_selected_object(int idx) { return (idx == 0) ? g_mock_focus_obj : nullptr; }

int mock_get_effect_list(OBJECT_HANDLE obj, EFFECT_HANDLE* list, int num) {
    if (obj == &g_mock_audio_obj || obj == &g_mock_video_obj) {
        if (!list) return 1;
        if (num >= 1) list[0] = obj;
        return 1;
    }
    return 0;
}
LPCWSTR mock_get_effect_name(EFFECT_HANDLE eff) {
    if (eff == &g_mock_audio_obj) return g_mock_audio_obj.effect_name.c_str();
    if (eff == &g_mock_video_obj) return g_mock_video_obj.effect_name.c_str();
    return nullptr;
}
LPCSTR mock_get_effect_item_value(EFFECT_HANDLE eff, LPCWSTR item) {
    if (eff == &g_mock_audio_obj && item && std::wcscmp(item, L"ファイル") == 0) {
        return g_mock_audio_obj.media_path_utf8.c_str();
    }
    return nullptr;
}
int mock_get_grid_bpm_list(BPM_INFO* bpm_list, int bpm_num, int ) {
    if (!bpm_list) return static_cast<int>(g_rec_bpms.size());
    const int n = std::min(bpm_num, static_cast<int>(g_rec_bpms.size()));
    for (int i = 0; i < n; ++i) bpm_list[i] = g_rec_bpms[static_cast<size_t>(i)];
    return n;
}
void mock_set_grid_bpm_list(BPM_INFO* bpm_list, int bpm_num, int ) {
    g_rec_bpms.clear();
    for (int i = 0; i < bpm_num; ++i) g_rec_bpms.push_back(bpm_list[i]);
}
void mock_set_mark_frame(int frame, LPCWSTR memo) {
    g_rec_marks.emplace_back(frame, memo ? std::wstring(memo) : std::wstring());
}
bool mock_create_object_section(OBJECT_HANDLE obj, int frame) {
    g_rec_sections.emplace_back(obj, frame);
    return true;
}
OBJECT_HANDLE mock_create_object_from_media_file(LPCWSTR file, int layer, int frame, int length) {
    CreatedMediaCall c{};
    c.path   = file ? std::wstring(file) : std::wstring();
    c.layer  = layer;
    c.frame  = frame;
    c.length = length;
    c.tid    = GetCurrentThreadId();
    g_rec_created_media.push_back(c);
    return reinterpret_cast<OBJECT_HANDLE>(0x12345678ULL);
}

EDIT_SECTION g_mock_edit_section{};
EDIT_HANDLE  g_mock_edit_handle{};

bool mock_call_edit_section(void (*fn)(EDIT_SECTION*)) {
    if (fn) fn(&g_mock_edit_section);
    return true;
}
bool mock_call_edit_section_param(void* param, void (*fn)(void*, EDIT_SECTION*)) {
    if (fn) fn(param, &g_mock_edit_section);
    return true;
}
bool mock_call_read_section(void (*fn)(EDIT_SECTION*)) {
    if (fn) fn(&g_mock_edit_section);
    return true;
}
bool mock_call_read_section_param(void* param, void (*fn)(void*, EDIT_SECTION*)) {
    if (fn) fn(param, &g_mock_edit_section);
    return true;
}

void init_mock_edit() {
    g_mock_edit_info.width       = 1920;
    g_mock_edit_info.height      = 1080;
    g_mock_edit_info.rate        = 60;
    g_mock_edit_info.scale       = 1;
    g_mock_edit_info.sample_rate = 48000;
    g_mock_edit_info.frame       = 0;
    g_mock_edit_info.layer       = 0;
    g_mock_edit_info.frame_max   = 480;
    g_mock_edit_info.layer_max   = 4;

    g_mock_edit_section.info                           = &g_mock_edit_info;
    g_mock_edit_section.find_object                    = &mock_find_object;
    g_mock_edit_section.get_object_layer_frame         = &mock_get_object_layer_frame;
    g_mock_edit_section.get_object_item_value          = &mock_get_object_item_value;
    g_mock_edit_section.get_focus_object               = &mock_get_focus_object;
    g_mock_edit_section.get_selected_object_num        = &mock_get_selected_object_num;
    g_mock_edit_section.get_selected_object            = &mock_get_selected_object;
    g_mock_edit_section.get_effect_list                = &mock_get_effect_list;
    g_mock_edit_section.get_effect_name                = &mock_get_effect_name;
    g_mock_edit_section.get_effect_item_value          = &mock_get_effect_item_value;
    g_mock_edit_section.get_grid_bpm_list              = &mock_get_grid_bpm_list;
    g_mock_edit_section.set_grid_bpm_list              = &mock_set_grid_bpm_list;
    g_mock_edit_section.set_mark_frame                 = &mock_set_mark_frame;
    g_mock_edit_section.create_object_section          = &mock_create_object_section;
    g_mock_edit_section.create_object_from_media_file  = &mock_create_object_from_media_file;

    g_mock_edit_handle.call_edit_section       = &mock_call_edit_section;
    g_mock_edit_handle.call_edit_section_param = &mock_call_edit_section_param;
    g_mock_edit_handle.call_read_section       = &mock_call_read_section;
    g_mock_edit_handle.call_read_section_param = &mock_call_read_section_param;

    g_mock_cache.get_audio_file_info = &mock_get_audio_file_info;
    g_mock_cache.get_audio_file_data = &mock_get_audio_file_data;
}

void host_set_info(LPCWSTR) {}
void host_reg_filter(FILTER_PLUGIN_TABLE* f) { if (f) g_reg_filters.push_back(f); }
void host_reg_mod(SCRIPT_MODULE_TABLE* m) { g_reg_mod = m; g_reg_mod_name = L"(default)"; }
void host_reg_mod_name(SCRIPT_MODULE_TABLE* m, LPCWSTR name) {
    g_reg_mod = m;
    g_reg_mod_name = name ? name : L"";
    g_reg_mod_names.push_back(g_reg_mod_name);
}
void host_reg_wnd_client(LPCWSTR name, HWND hwnd) {
    g_reg_dock_name = name ? name : L"";
    g_reg_dock_hwnd = hwnd;
}
EDIT_HANDLE* host_create_edit() { return &g_mock_edit_handle; }
void host_reg_edit_menu(LPCWSTR name, void (*fn)(EDIT_SECTION*)) { g_reg_edit_menus.push_back({ name ? name : L"", fn }); }
void host_reg_obj_menu(LPCWSTR name, void (*fn)(EDIT_SECTION*)) { g_reg_obj_menus.push_back({ name ? name : L"", fn }); }
void host_reg_clear_cache(void (*fn)(EDIT_SECTION*)) { g_clear_cache_cb = fn; }

struct AudioProcHarness {
    float* l = nullptr;
    float* r = nullptr;
    int    n = 0;
};
thread_local AudioProcHarness* g_tls_audio = nullptr;

void harness_get_sample(float* buf, int ch) {
    if (!g_tls_audio || !buf) return;
    const float* src = (ch == 0) ? g_tls_audio->l : g_tls_audio->r;
    if (src) std::memcpy(buf, src, static_cast<size_t>(g_tls_audio->n) * sizeof(float));
}
void harness_set_sample(const float* buf, int ch) {
    if (!g_tls_audio || !buf) return;
    float* dst = (ch == 0) ? g_tls_audio->l : g_tls_audio->r;
    if (dst) std::memcpy(dst, buf, static_cast<size_t>(g_tls_audio->n) * sizeof(float));
}

bool run_audio_filter_chunk(FILTER_PLUGIN_TABLE* ft, void* userdata, int64_t effect_id,
                            float* l, float* r, int n, int64_t sample_index, int sr = 48000) {
    SCENE_INFO si{};
    si.sample_rate = sr;
    si.rate = 60;
    si.scale = 1;

    OBJECT_INFO oi{};
    oi.sample_index = sample_index;
    oi.sample_num   = n;
    oi.channel_num  = r ? 2 : 1;
    oi.effect_id    = effect_id;

    AudioProcHarness h{ l, r, n };
    g_tls_audio = &h;

    FILTER_PROC_AUDIO pa{};
    pa.scene           = &si;
    pa.object          = &oi;
    pa.get_sample_data = &harness_get_sample;
    pa.set_sample_data = &harness_set_sample;
    pa.userdata        = userdata;

    bool ok = ft->func_proc_audio(&pa);
    g_tls_audio = nullptr;
    return ok;
}

void set_track(FILTER_PLUGIN_TABLE* ft, const wchar_t* name, double val) {
    for (void** it = ft->items; it && *it; ++it) {
        LPCWSTR type = *reinterpret_cast<LPCWSTR*>(*it);
        if (type && std::wcscmp(type, L"track2") == 0) {
            auto* tr = static_cast<FILTER_ITEM_TRACK*>(*it);
            if (tr->name && std::wcscmp(tr->name, name) == 0) {
                tr->value = val;
                return;
            }
        }
    }
}
void set_check(FILTER_PLUGIN_TABLE* ft, const wchar_t* name, bool val) {
    for (void** it = ft->items; it && *it; ++it) {
        LPCWSTR type = *reinterpret_cast<LPCWSTR*>(*it);
        if (type && std::wcscmp(type, L"check") == 0) {
            auto* ck = static_cast<FILTER_ITEM_CHECK*>(*it);
            if (ck->name && std::wcscmp(ck->name, name) == 0) {
                ck->value = val;
                return;
            }
        }
    }
}
void set_select(FILTER_PLUGIN_TABLE* ft, const wchar_t* name, int val) {
    for (void** it = ft->items; it && *it; ++it) {
        LPCWSTR type = *reinterpret_cast<LPCWSTR*>(*it);
        if (type && std::wcscmp(type, L"select") == 0) {
            auto* sl = static_cast<FILTER_ITEM_SELECT*>(*it);
            if (sl->name && std::wcscmp(sl->name, name) == 0) {
                sl->value = val;
                return;
            }
        }
    }
}
void set_file(FILTER_PLUGIN_TABLE* ft, const wchar_t* name, LPCWSTR val) {
    for (void** it = ft->items; it && *it; ++it) {
        LPCWSTR type = *reinterpret_cast<LPCWSTR*>(*it);
        if (type && std::wcscmp(type, L"file") == 0) {
            auto* fl = static_cast<FILTER_ITEM_FILE*>(*it);
            if (fl->name && std::wcscmp(fl->name, name) == 0) {
                fl->value = val;
                return;
            }
        }
    }
}

struct ModArg {
    PARAM_TYPE          type = PARAM_TYPE::NIL;
    int                 i    = 0;
    double              d    = 0.0;
    bool                b    = false;
    std::string         s;
    std::vector<double> arr_d;
};

struct ModCallContext {
    std::vector<ModArg>                  args;
    bool                                 res_bool   = false;
    double                               res_double = 0.0;
    int                                  res_int    = 0;
    std::string                          res_error;
    std::unordered_map<std::string, int>    res_tbl_int;
    std::unordered_map<std::string, double> res_tbl_dbl;
    std::vector<int>                        res_arr_int;
    META_METHOD_FUNCTION*                res_meta_fn = nullptr;
    void*                                res_meta_ud = nullptr;
};
thread_local ModCallContext* g_tls_mod = nullptr;

int        mp_get_num()                 { return g_tls_mod ? static_cast<int>(g_tls_mod->args.size()) : 0; }
PARAM_TYPE mp_get_type(int idx)         { return (g_tls_mod && idx >= 0 && idx < mp_get_num()) ? g_tls_mod->args[static_cast<size_t>(idx)].type : PARAM_TYPE::NONE; }
int        mp_get_int(int idx)          { return (g_tls_mod && idx >= 0 && idx < mp_get_num()) ? g_tls_mod->args[static_cast<size_t>(idx)].i : 0; }
double     mp_get_double(int idx)       { return (g_tls_mod && idx >= 0 && idx < mp_get_num()) ? g_tls_mod->args[static_cast<size_t>(idx)].d : 0.0; }
LPCSTR     mp_get_string(int idx)       { return (g_tls_mod && idx >= 0 && idx < mp_get_num()) ? g_tls_mod->args[static_cast<size_t>(idx)].s.c_str() : nullptr; }
int        mp_get_arr_num(int idx)      { return (g_tls_mod && idx >= 0 && idx < mp_get_num()) ? static_cast<int>(g_tls_mod->args[static_cast<size_t>(idx)].arr_d.size()) : 0; }
double     mp_get_arr_dbl(int idx, int k) {
    if (!g_tls_mod || idx < 0 || idx >= mp_get_num()) return 0.0;
    const auto& a = g_tls_mod->args[static_cast<size_t>(idx)].arr_d;
    return (k >= 0 && static_cast<size_t>(k) < a.size()) ? a[static_cast<size_t>(k)] : 0.0;
}
void mp_push_int(int v)                 { if (g_tls_mod) g_tls_mod->res_int = v; }
void mp_push_double(double v)           { if (g_tls_mod) g_tls_mod->res_double = v; }
void mp_push_bool(bool v)               { if (g_tls_mod) g_tls_mod->res_bool = v; }
void mp_push_tbl_int(LPCSTR* k, int* v, int n) {
    if (!g_tls_mod) return;
    g_tls_mod->res_tbl_int.clear();
    for (int i = 0; i < n; ++i) g_tls_mod->res_tbl_int[k[i]] = v[i];
}
void mp_push_tbl_dbl(LPCSTR* k, double* v, int n) {
    if (!g_tls_mod) return;
    g_tls_mod->res_tbl_dbl.clear();
    for (int i = 0; i < n; ++i) g_tls_mod->res_tbl_dbl[k[i]] = v[i];
}
void mp_push_arr_int(int* v, int n) {
    if (!g_tls_mod) return;
    g_tls_mod->res_arr_int.assign(v, v + n);
}
void mp_push_meta(META_METHOD_FUNCTION* mm, void* ud) {
    if (!g_tls_mod) return;
    g_tls_mod->res_meta_fn = mm;
    g_tls_mod->res_meta_ud = ud;
}
void mp_set_error(LPCSTR e) { if (g_tls_mod && e) g_tls_mod->res_error = e; }

SCRIPT_MODULE_PARAM make_mod_param(void* ud = nullptr) {
    SCRIPT_MODULE_PARAM p{};
    p.get_param_num           = &mp_get_num;
    p.get_param_type          = &mp_get_type;
    p.get_param_int           = &mp_get_int;
    p.get_param_double        = &mp_get_double;
    p.get_param_string        = &mp_get_string;
    p.get_param_array_num     = &mp_get_arr_num;
    p.get_param_array_double  = &mp_get_arr_dbl;
    p.push_result_int         = &mp_push_int;
    p.push_result_double      = &mp_push_double;
    p.push_result_boolean     = &mp_push_bool;
    p.push_result_table_int   = &mp_push_tbl_int;
    p.push_result_table_double = &mp_push_tbl_dbl;
    p.push_result_array_int   = &mp_push_arr_int;
    p.push_result_meta_table  = &mp_push_meta;
    p.set_error               = &mp_set_error;
    p.userdata                = ud;
    return p;
}

void (*find_mod_fn(const wchar_t* name))(SCRIPT_MODULE_PARAM*) {
    if (!g_reg_mod || !g_reg_mod->functions) return nullptr;
    for (auto* f = g_reg_mod->functions; f->name; ++f) {
        if (std::wcscmp(f->name, name) == 0) return f->func;
    }
    return nullptr;
}

void (*find_meta_fn(META_METHOD_FUNCTION* mm, const char* name))(SCRIPT_MODULE_PARAM*) {
    if (!mm) return nullptr;
    for (auto* m = mm; m->method; ++m) {
        if (std::strcmp(m->method, name) == 0) return m->func;
    }
    return nullptr;
}

bool write_wav_16bit_stereo(const std::wstring& path, const std::vector<float>& l, const std::vector<float>& r, int sr) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    const uint32_t n_frames   = static_cast<uint32_t>(std::min(l.size(), r.size()));
    const uint32_t data_bytes = n_frames * 4u;
    const uint32_t riff_size  = 36u + data_bytes;

    uint8_t hdr[44] = {};
    std::memcpy(hdr + 0, "RIFF", 4);
    std::memcpy(hdr + 4, &riff_size, 4);
    std::memcpy(hdr + 8, "WAVE", 4);
    std::memcpy(hdr + 12, "fmt ", 4);
    uint32_t fmt_sz = 16;
    uint16_t fmt_tag = 1, ch = 2, block_align = 4, bps = 16;
    uint32_t sr32 = static_cast<uint32_t>(sr), byte_rate = sr32 * 4u;
    std::memcpy(hdr + 16, &fmt_sz, 4);
    std::memcpy(hdr + 20, &fmt_tag, 2);
    std::memcpy(hdr + 22, &ch, 2);
    std::memcpy(hdr + 24, &sr32, 4);
    std::memcpy(hdr + 28, &byte_rate, 4);
    std::memcpy(hdr + 32, &block_align, 2);
    std::memcpy(hdr + 34, &bps, 2);
    std::memcpy(hdr + 36, "data", 4);
    std::memcpy(hdr + 40, &data_bytes, 4);

    DWORD written = 0;
    WriteFile(h, hdr, 44, &written, nullptr);

    std::vector<int16_t> pcm(static_cast<size_t>(n_frames) * 2u);
    for (uint32_t i = 0; i < n_frames; ++i) {
        pcm[i * 2 + 0] = static_cast<int16_t>(std::clamp(l[i], -1.0f, 1.0f) * 32767.0f);
        pcm[i * 2 + 1] = static_cast<int16_t>(std::clamp(r[i], -1.0f, 1.0f) * 32767.0f);
    }
    WriteFile(h, pcm.data(), data_bytes, &written, nullptr);
    CloseHandle(h);
    return written == data_bytes;
}

double tone_magnitude_at(const float* buf, int n, double freq, double sr) {
    double re = 0.0, im = 0.0;
    for (int i = 0; i < n; ++i) {
        double ph = kTwoPi * freq * static_cast<double>(i) / sr;
        re += static_cast<double>(buf[i]) * std::cos(ph);
        im -= static_cast<double>(buf[i]) * std::sin(ph);
    }
    return 2.0 * std::sqrt(re * re + im * im) / static_cast<double>(n);
}

using lua_State = void;
using fn_luaL_newstate   = lua_State* (__cdecl*)(void);
using fn_luaL_openlibs   = void (__cdecl*)(lua_State*);
using fn_lua_close       = void (__cdecl*)(lua_State*);
using fn_luaL_loadstring = int (__cdecl*)(lua_State*, const char*);
using fn_lua_pcall       = int (__cdecl*)(lua_State*, int, int, int);
using fn_lua_tolstring   = const char* (__cdecl*)(lua_State*, int, size_t*);
using fn_lua_toboolean   = int (__cdecl*)(lua_State*, int);

HMODULE load_optional_lua_dll(const wchar_t* dll_name, const wchar_t* fallback_path) {
    // 1. If AVIUTL2_DIR is explicitly set, resolve exclusively from that directory
    wchar_t env_dir[MAX_PATH] = {};
    DWORD n = GetEnvironmentVariableW(L"AVIUTL2_DIR", env_dir, MAX_PATH);
    if (n > 0 && n < MAX_PATH) {
        std::wstring p(env_dir);
        if (!p.empty() && p.back() != L'\\' && p.back() != L'/') p.push_back(L'\\');
        p += dll_name;
        return LoadLibraryW(p.c_str());
    }
    // 2. Check standard DLL search path (executable dir / PATH)
    if (HMODULE h = LoadLibraryW(dll_name)) return h;
    // 3. Optional local convenience fallback
    if (fallback_path && fallback_path[0] != L'\0') {
        if (HMODULE h = LoadLibraryW(fallback_path)) return h;
    }
    return nullptr;
}

void verify_rikky_lua_on_vm(const wchar_t* dll_name, const wchar_t* fallback_path, const char* vm_label) {
    HMODULE h = load_optional_lua_dll(dll_name, fallback_path);
    if (!h) {
        char msg[256];
        std::snprintf(msg, sizeof(msg), "(%s not installed; set AVIUTL2_DIR to enable)", vm_label);
        skip_cond(vm_label, msg);
        return;
    }
    auto p_newstate   = reinterpret_cast<fn_luaL_newstate>(GetProcAddress(h, "luaL_newstate"));
    auto p_openlibs   = reinterpret_cast<fn_luaL_openlibs>(GetProcAddress(h, "luaL_openlibs"));
    auto p_close      = reinterpret_cast<fn_lua_close>(GetProcAddress(h, "lua_close"));
    auto p_loadstring = reinterpret_cast<fn_luaL_loadstring>(GetProcAddress(h, "luaL_loadstring"));
    auto p_pcall      = reinterpret_cast<fn_lua_pcall>(GetProcAddress(h, "lua_pcall"));
    auto p_tolstring  = reinterpret_cast<fn_lua_tolstring>(GetProcAddress(h, "lua_tolstring"));
    auto p_toboolean  = reinterpret_cast<fn_lua_toboolean>(GetProcAddress(h, "lua_toboolean"));

    if (!p_newstate || !p_openlibs || !p_close || !p_loadstring || !p_pcall || !p_tolstring || !p_toboolean) {
        FreeLibrary(h);
        check_cond(false, vm_label, "(missing Lua 5.1 C API exports)");
        return;
    }

    lua_State* L = p_newstate();
    p_openlibs(L);

    const char* script =
        "package.path = [[Script\\?.lua;..\\..\\Script\\?.lua;..\\..\\..\\Script\\?.lua;]] .. package.path\n"
        "local called = {}\n"
        "_G.obj = {\n"
        "  module = function(name)\n"
        "    if name == 'AudioKit_Bridge' then\n"
        "      return {\n"
        "        soundregister = function(path, layer, frame, length)\n"
        "          called.path = path; called.layer = layer; called.frame = frame; called.length = length\n"
        "          return true\n"
        "        end\n"
        "      }\n"
        "    end\n"
        "    return nil\n"
        "  end\n"
        "}\n"
        "local B = require('aul2box')\n"
        "B.reset_core_probe()\n"
        "local ok = B.soundregister('C:\\\\bgm\\\\beat.wav', 2, 120, 480)\n"
        "assert(ok == true, 'soundregister returned false')\n"
        "assert(called.path == 'C:\\\\bgm\\\\beat.wav', 'path mismatch')\n"
        "assert(called.layer == 2 and called.frame == 120 and called.length == 480, 'args mismatch')\n"
        "-- Verify graceful nil fallback when AudioKit_Bridge is unavailable\n"
        "_G.obj = { module = function() return nil end }\n"
        "B.reset_core_probe()\n"
        "assert(B.soundregister('C:\\\\bgm\\\\beat.wav') == nil, 'fallback should return nil')\n"
        "return true\n";

    int rc = p_loadstring(L, script);
    if (rc == 0) rc = p_pcall(L, 0, 1, 0);
    bool ok = (rc == 0 && p_toboolean(L, -1) != 0);
    if (!ok) {
        const char* err = p_tolstring(L, -1, nullptr);
        char detail[512];
        std::snprintf(detail, sizeof(detail), "(Lua err: %s)", err ? err : "unknown");
        check_cond(false, vm_label, detail);
    } else {
        check_cond(true, vm_label, "(aul2box.lua -> AudioKit_Bridge.soundregister verified)");
    }
    p_close(L);
    FreeLibrary(h);
}

}

int wmain(int argc, wchar_t** argv) {
    const wchar_t* dll_path = (argc >= 2) ? argv[1] : L"..\\..\\Plugin\\AudioKit\\AudioKit.aux2";
    std::wprintf(L"=== AudioKit.aux2 Comprehensive Verification Harness ===\n");
    std::wprintf(L"Target DLL: %ls\n\n", dll_path);

    HMODULE hDll = LoadLibraryW(dll_path);
    check_cond(hDll != nullptr, "LoadLibraryW(AudioKit.aux2)");
    if (!hDll) return 1;

    using fn_ReqVer   = DWORD (*)();
    using fn_GetComm  = COMMON_PLUGIN_TABLE* (*)();
    using fn_InitLog  = void (*)(LOG_HANDLE*);
    using fn_InitCfg  = void (*)(CONFIG_HANDLE*);
    using fn_InitCac  = void (*)(CACHE_HANDLE*);
    using fn_InitPlg  = bool (*)(DWORD);
    using fn_Uninit   = void (*)();
    using fn_Register = void (*)(HOST_APP_TABLE*);

    auto pReqVer   = reinterpret_cast<fn_ReqVer>(GetProcAddress(hDll, "RequiredVersion"));
    auto pGetComm  = reinterpret_cast<fn_GetComm>(GetProcAddress(hDll, "GetCommonPluginTable"));
    auto pInitLog  = reinterpret_cast<fn_InitLog>(GetProcAddress(hDll, "InitializeLogger"));
    auto pInitCfg  = reinterpret_cast<fn_InitCfg>(GetProcAddress(hDll, "InitializeConfig"));
    auto pInitCac  = reinterpret_cast<fn_InitCac>(GetProcAddress(hDll, "InitializeCache"));
    auto pInitPlg  = reinterpret_cast<fn_InitPlg>(GetProcAddress(hDll, "InitializePlugin"));
    auto pUninit   = reinterpret_cast<fn_Uninit>(GetProcAddress(hDll, "UninitializePlugin"));
    auto pRegister = reinterpret_cast<fn_Register>(GetProcAddress(hDll, "RegisterPlugin"));
    auto pLiveBus  = reinterpret_cast<bool (*)(Aul2AudioLiveBus*)>(GetProcAddress(hDll, "AudioKit_GetLiveBus"));

    std::printf("[1] Lifecycle, Exports & Registration\n");
    check_cond(pReqVer && pReqVer() == 2003500u, "RequiredVersion() == 2003500");
    check_cond(pGetComm && pGetComm() != nullptr, "GetCommonPluginTable() non-null");
    check_cond(pInitLog && pInitCfg && pInitCac && pInitPlg && pUninit && pRegister && pLiveBus,
               "All 8 official .aux2 exports + AudioKit_GetLiveBus C-ABI export present");

    init_mock_edit();
    pInitLog(&g_mock_logger);
    pInitCac(&g_mock_cache);
    check_cond(pInitPlg(2012000u), "InitializePlugin(2012000)");

    HOST_APP_TABLE host{};
    host.set_plugin_information       = &host_set_info;
    host.register_filter_plugin       = &host_reg_filter;
    host.register_script_module       = &host_reg_mod;
    host.register_script_module_name  = &host_reg_mod_name;
    host.register_window_client       = &host_reg_wnd_client;
    host.create_edit_handle           = &host_create_edit;
    host.register_edit_menu           = &host_reg_edit_menu;
    host.register_object_menu         = &host_reg_obj_menu;
    host.register_clear_cache_handler = &host_reg_clear_cache;
    pRegister(&host);

    check_cond(g_reg_filters.size() == 5u, "Registered 5 Audio DSP filters (+ Spectral De-Noise)");
    check_cond(g_reg_edit_menus.size() == 4u, "Registered 4 AMV Edit Menus");
    check_cond(g_reg_obj_menus.size() == 10u, "Registered 10 Object Menus");
    {
        const std::wstring want_prefix = L"Aul2Box\\AudioKit\\";
        const std::wstring want_root   = L"Aul2Box\\";
        bool edit_prefixed = !g_reg_edit_menus.empty();
        for (const auto& m : g_reg_edit_menus) {
            if (m.name.rfind(want_root, 0) != 0) edit_prefixed = false;
        }
        bool obj_prefixed = !g_reg_obj_menus.empty();
        for (const auto& m : g_reg_obj_menus) {
            if (m.name.rfind(want_prefix, 0) != 0) obj_prefixed = false;
        }
        check_cond(edit_prefixed && obj_prefixed, "All AudioKit edit/object menus unified under Aul2Box\\");
    }
    check_cond(g_reg_mod != nullptr && g_reg_mod_name == L"AudioKit_Bridge" && g_reg_mod_names.size() == 2u,
               "Registered both 'AudioKit' and 'AudioKit_Bridge' script modules");
    check_cond(g_reg_dock_hwnd != nullptr && IsWindow(g_reg_dock_hwnd) && g_reg_dock_name == L"AudioKit LUFS & MIR Meter",
               "Registered Live EBU R128 LUFS & MIR Dock Panel via register_window_client");

    auto find_filter = [](const wchar_t* name) -> FILTER_PLUGIN_TABLE* {
        for (auto* f : g_reg_filters) {
            if (f && f->name && std::wcscmp(f->name, name) == 0) return f;
        }
        return nullptr;
    };
    auto* f_eq  = find_filter(L"AudioKit Parametric EQ & Tilt");
    auto* f_dyn = find_filter(L"AudioKit Dynamics & LUFS");
    auto* f_rev = find_filter(L"AudioKit Hadamard FDN Reverb");
    auto* f_pv  = find_filter(L"AudioKit Pitch & Vocal Tools");
    auto* f_dn  = find_filter(L"AudioKit Spectral De-Noise");
    check_cond(f_eq && f_dyn && f_rev && f_pv && f_dn, "All 5 named audio filters found");
    const int want_flags = FILTER_PLUGIN_TABLE::FLAG_AUDIO | FILTER_PLUGIN_TABLE::FLAG_USERDATA;
    check_cond(f_eq && (f_eq->flag & want_flags) == want_flags && f_eq->func_create && f_eq->func_destroy,
               "Filters declare FLAG_AUDIO | FLAG_USERDATA + func_create/func_destroy");

    {
        auto fn_caps = find_mod_fn(L"get_capabilities");
        check_cond(fn_caps != nullptr, "AudioKit.get_capabilities exported");
        if (fn_caps) {
            ModCallContext ctx{};
            g_tls_mod = &ctx;
            SCRIPT_MODULE_PARAM mp = make_mod_param();
            fn_caps(&mp);
            g_tls_mod = nullptr;
            char info[192];
            std::snprintf(info, sizeof(info), "(avx2=%d, filters=%d, menus=%d, msg_wnd=%d, dock=%d, live_bus=%d)",
                          ctx.res_tbl_int["avx2_enabled"], ctx.res_tbl_int["filter_count"],
                          ctx.res_tbl_int["edit_menu_count"], ctx.res_tbl_int["msg_window_ready"],
                          ctx.res_tbl_int["meter_dock_ready"], ctx.res_tbl_int["has_live_bus"]);
            check_cond(ctx.res_tbl_int["filter_count"] == 5 && ctx.res_tbl_int["edit_menu_count"] == 4
                       && ctx.res_tbl_int["msg_window_ready"] == 1
                       && ctx.res_tbl_int["meter_dock_ready"] == 1
                       && ctx.res_tbl_int["has_live_bus"] == 1,
                       "get_capabilities telemetry valid", info);
        }
    }

    std::printf("\n[2] 8-Band Fully Parametric Swept EQ (+6 dB @ 1 kHz, Swept 4.2 kHz Q=4, Zero-Click & NaN Sanitization)\n");
    if (f_eq) {
        void* ud = f_eq->func_create(101);
        check_cond(ud != nullptr, "EQ func_create returned non-null instance");
        set_track(f_eq, L"Band 1 Gain (dB)", 0.0);
        set_track(f_eq, L"Band 2 Gain (dB)", 0.0);
        set_track(f_eq, L"Band 3 Gain (dB)", 0.0);
        set_select(f_eq, L"Band 4 Type", 0); // Bell
        set_track(f_eq, L"Band 4 Freq (Hz)", 1000.0);
        set_track(f_eq, L"Band 4 Q", 1.0);
        set_track(f_eq, L"Band 4 Gain (dB)", 6.0);
        set_track(f_eq, L"Band 5 Gain (dB)", 0.0);
        set_track(f_eq, L"Band 6 Gain (dB)", 0.0);
        set_track(f_eq, L"Band 7 Gain (dB)", 0.0);
        set_track(f_eq, L"Band 8 Gain (dB)", 0.0);
        set_track(f_eq, L"HPF Cut (Hz)", 20.0);
        set_track(f_eq, L"LPF Cut (Hz)", 22000.0);
        set_track(f_eq, L"Spectral Tilt", 0.0);
        set_track(f_eq, L"Output Gain (dB)", 0.0);
        set_check(f_eq, L"Soft-Clip Limiter", true);

        constexpr int sr = 48000;
        constexpr int total = 12288;
        constexpr int blk = 1024;
        std::vector<float> l(total), r(total);
        for (int i = 0; i < total; ++i) {
            float s = 0.25f * static_cast<float>(std::sin(kTwoPi * 1000.0 * i / sr));
            l[i] = s;
            r[i] = s;
        }
        for (int pos = 0; pos < total; pos += blk) {
            run_audio_filter_chunk(f_eq, ud, 101, l.data() + pos, r.data() + pos, blk, pos, sr);
        }
        double rms_in  = 0.25 / std::sqrt(2.0);
        double sq_out = 0.0;
        for (int i = total - 4096; i < total; ++i) sq_out += static_cast<double>(l[i]) * l[i];
        double rms_out = std::sqrt(sq_out / 4096.0);
        double gain_ratio = rms_out / rms_in;
        double gain_db = 20.0 * std::log10(gain_ratio);
        char info[128];
        std::snprintf(info, sizeof(info), "(gain=%.4fx / %+.3f dB, expected ~1.995x / +6.00 dB)", gain_ratio, gain_db);
        check_cond(std::fabs(gain_db - 6.0) <= 0.1, "8-Band EQ Band 4 1 kHz +6 dB exact boost (+/-0.1 dB)", info);

        // Swept Band 5 (4200 Hz, Q=4.0, +6 dB) + Mid-stream zero-click sweep!
        set_track(f_eq, L"Band 4 Gain (dB)", 0.0);
        set_select(f_eq, L"Band 5 Type", 0);
        set_track(f_eq, L"Band 5 Freq (Hz)", 4200.0);
        set_track(f_eq, L"Band 5 Q", 4.0);
        set_track(f_eq, L"Band 5 Gain (dB)", 6.0);
        std::vector<float> l2(total), r2(total);
        for (int i = 0; i < total; ++i) {
            float s = 0.25f * static_cast<float>(std::sin(kTwoPi * 4200.0 * i / sr));
            l2[i] = s; r2[i] = s;
        }
        for (int pos = 0; pos < total; pos += blk) {
            run_audio_filter_chunk(f_eq, ud, 101, l2.data() + pos, r2.data() + pos, blk, total + pos, sr);
        }
        double sq2 = 0.0;
        for (int i = total - 4096; i < total; ++i) sq2 += static_cast<double>(l2[i]) * l2[i];
        double g2_db = 20.0 * std::log10(std::sqrt(sq2 / 4096.0) / rms_in);
        std::snprintf(info, sizeof(info), "(swept 4.2kHz Q=4.0 gain=%+.3f dB)", g2_db);
        check_cond(std::fabs(g2_db - 6.0) <= 0.15, "8-Band EQ swept 4.2 kHz Q=4.0 +6 dB zero-click ramp accurate", info);
        set_track(f_eq, L"Band 5 Gain (dB)", 0.0);

        // NaN / Inf / Subnormal sanitization + scrub discontinuity auto-reset!
        std::vector<float> bad_l(256, 0.0f), bad_r(256, 0.0f);
        bad_l[0] = std::numeric_limits<float>::quiet_NaN();
        bad_l[1] = std::numeric_limits<float>::infinity();
        bad_l[2] = -std::numeric_limits<float>::infinity();
        bad_l[3] = 1.0e-38f;
        bad_r[0] = std::numeric_limits<float>::quiet_NaN();
        run_audio_filter_chunk(f_eq, ud, 101, bad_l.data(), bad_r.data(), 256, 0 , sr);
        bool all_fin = true;
        for (int i = 0; i < 256; ++i) {
            if (!std::isfinite(bad_l[i]) || !std::isfinite(bad_r[i])) all_fin = false;
        }
        check_cond(all_fin && bad_l[0] == 0.0f && bad_r[0] == 0.0f, "EQ sanitizes NaN/Inf/subnormals to 0.0 on scrub reset");
        f_eq->func_destroy(101, ud);
    }

    std::printf("\n[3] LR4 Multiband Dynamics, ITU-R BS.1770-4 LUFS & True-Peak Limiter\n");
    {
        auto fn_lufs = find_mod_fn(L"measure_lufs");
        check_cond(fn_lufs != nullptr, "AudioKit_Bridge.measure_lufs exported");
        if (fn_lufs) {
            constexpr int sr = 48000;
            constexpr int n = 48000 * 2;
            // Stereo 1 kHz -20 dBFS peak sine (EBU Tech 3341 / BS.1770-4 reference = -20.00 LUFS!)
            ModArg arg_l{ PARAM_TYPE::TABLE }, arg_sr{ PARAM_TYPE::NUMBER }, arg_r{ PARAM_TYPE::TABLE };
            arg_sr.i = sr; arg_sr.d = sr;
            arg_l.arr_d.resize(n);
            arg_r.arr_d.resize(n);
            for (int i = 0; i < n; ++i) {
                double s = 0.1 * std::sin(kTwoPi * 1000.0 * i / sr);
                arg_l.arr_d[i] = s;
                arg_r.arr_d[i] = s;
            }
            ModCallContext ctx{};
            ctx.args = { arg_l, arg_sr, arg_r };
            g_tls_mod = &ctx;
            SCRIPT_MODULE_PARAM mp = make_mod_param();
            fn_lufs(&mp);
            g_tls_mod = nullptr;
            char info[128];
            std::snprintf(info, sizeof(info), "(stereo 1kHz -20dBFS peak = %.3f LUFS)", ctx.res_double);
            check_cond(std::fabs(ctx.res_double - (-20.0)) <= 0.5, "ITU-R BS.1770-4 stereo -20 dBFS 1 kHz sine == -20.0 LUFS +/-0.5 dB", info);

            ModArg arg_m{ PARAM_TYPE::TABLE };
            arg_m.arr_d.resize(n);
            for (int i = 0; i < n; ++i) {
                arg_m.arr_d[i] = 0.1 * std::sqrt(2.0) * std::sin(kTwoPi * 1000.0 * i / sr);
            }
            ModCallContext ctx2{};
            ctx2.args = { arg_m, arg_sr };
            g_tls_mod = &ctx2;
            fn_lufs(&mp);
            g_tls_mod = nullptr;
            std::snprintf(info, sizeof(info), "(mono 1kHz -20dBFS RMS = %.3f LUFS)", ctx2.res_double);
            check_cond(std::fabs(ctx2.res_double - (-20.0)) <= 0.5, "ITU-R BS.1770-4 mono -20 dBFS RMS 1 kHz sine == -20.0 LUFS +/-0.5 dB", info);
        }

        if (f_dyn) {
            {
                void* ud_flat = f_dyn->func_create(200);
                set_track(f_dyn, L"Low Ratio", 1.0);
                set_track(f_dyn, L"Mid Ratio", 1.0);
                set_track(f_dyn, L"High Ratio", 1.0);
                set_track(f_dyn, L"Low Makeup (dB)", 0.002);
                set_track(f_dyn, L"Mid Makeup (dB)", 0.002);
                set_track(f_dyn, L"High Makeup (dB)", 0.002);
                set_check(f_dyn, L"LUFS Normalizer", false);
                set_check(f_dyn, L"True-Peak Limiter", false);

                constexpr int sr = 48000;
                constexpr int total = 16384;
                std::vector<float> l(total), r(total);
                for (int i = 0; i < total; ++i) {
                    float s = 0.2f * static_cast<float>(std::sin(kTwoPi * 200.0 * i / sr)
                                                      + std::sin(kTwoPi * 1000.0 * i / sr)
                                                      + std::sin(kTwoPi * 2500.0 * i / sr));
                    l[i] = s; r[i] = s;
                }
                for (int pos = 0; pos < total; pos += 1024) {
                    run_audio_filter_chunk(f_dyn, ud_flat, 200, l.data() + pos, r.data() + pos, 1024, pos, sr);
                }
                double m200  = tone_magnitude_at(l.data() + 8192, 8192, 200.0, sr);
                double m1000 = tone_magnitude_at(l.data() + 8192, 8192, 1000.0, sr);
                double m2500 = tone_magnitude_at(l.data() + 8192, 8192, 2500.0, sr);
                double e200  = std::fabs(20.0 * std::log10(m200  / 0.2));
                double e1000 = std::fabs(20.0 * std::log10(m1000 / 0.2));
                double e2500 = std::fabs(20.0 * std::log10(m2500 / 0.2));
                char finfo[160];
                std::snprintf(finfo, sizeof(finfo), "(ripple_dB: @200Hz=%.4f, @1kHz=%.4f, @2.5kHz=%.4f)", e200, e1000, e2500);
                check_cond(e200 < 0.05 && e1000 < 0.05 && e2500 < 0.05,
                           "LR4 3-band crossover + allpass phase alignment sums flat (< 0.05 dB ripple)", finfo);
                set_track(f_dyn, L"Low Makeup (dB)", 0.0);
                set_track(f_dyn, L"Mid Makeup (dB)", 0.0);
                set_track(f_dyn, L"High Makeup (dB)", 0.0);
                f_dyn->func_destroy(200, ud_flat);
            }

            void* ud = f_dyn->func_create(201);
            set_track(f_dyn, L"Low Ratio", 2.0);
            set_track(f_dyn, L"Mid Ratio", 2.0);
            set_track(f_dyn, L"High Ratio", 2.0);
            set_check(f_dyn, L"LUFS Normalizer", false);
            set_check(f_dyn, L"True-Peak Limiter", true);
            set_track(f_dyn, L"Ceiling (dBFS)", -0.3);
            set_track(f_dyn, L"Lookahead (ms)", 3.0);

            constexpr int sr = 48000;
            constexpr int total = 8192;
            std::vector<float> l(total), r(total);
            for (int i = 0; i < total; ++i) {
                float s = 4.0f * static_cast<float>(std::sin(kTwoPi * 1000.0 * i / sr));
                if (i == 2000) s = 5.0f;
                l[i] = s;
                r[i] = -s;
            }
            for (int pos = 0; pos < total; pos += 1024) {
                run_audio_filter_chunk(f_dyn, ud, 201, l.data() + pos, r.data() + pos, 1024, pos, sr);
            }
            float max_pk = 0.0f;
            bool all_fin = true;
            for (int i = 0; i < total; ++i) {
                if (!std::isfinite(l[i]) || !std::isfinite(r[i])) all_fin = false;
                max_pk = std::max({ max_pk, std::fabs(l[i]), std::fabs(r[i]) });
            }
            char info[128];
            std::snprintf(info, sizeof(info), "(max_out_peak=%.5f, ceiling=0.96605)", max_pk);
            check_cond(all_fin && max_pk <= 0.967f && max_pk > 0.5f, "O(1) 4x BS.1770-4 True-Peak Limiter strictly caps > 0 dBFS overload", info);
            f_dyn->func_destroy(201, ud);

            // 3c. Inter-sample True-Peak detection (12 kHz sine @ 48 kHz shifted by pi/4: sample peak = 0.955 < 0.966, true peak = 1.35 > 0.966!)
            {
                void* ud_isp = f_dyn->func_create(202);
                set_track(f_dyn, L"Low Ratio", 1.0);
                set_track(f_dyn, L"Mid Ratio", 1.0);
                set_track(f_dyn, L"High Ratio", 1.0);
                set_select(f_dyn, L"SC Mode", 0);
                set_check(f_dyn, L"LUFS Normalizer", false);
                set_check(f_dyn, L"True-Peak Limiter", true);
                set_track(f_dyn, L"Ceiling (dBFS)", -0.3);
                set_track(f_dyn, L"Lookahead (ms)", 3.0);

                std::vector<float> l_isp(4096), r_isp(4096);
                for (int i = 0; i < 4096; ++i) {
                    float s = 1.35f * static_cast<float>(std::sin(kTwoPi * 12000.0 * i / sr + kPi * 0.25));
                    l_isp[i] = s; r_isp[i] = s;
                }
                for (int pos = 0; pos < 4096; pos += 1024) {
                    run_audio_filter_chunk(f_dyn, ud_isp, 202, l_isp.data() + pos, r_isp.data() + pos, 1024, pos, sr);
                }
                float steady_pk = 0.0f;
                for (int i = 2048; i < 4096; ++i) steady_pk = std::max(steady_pk, std::fabs(l_isp[i]));
                std::snprintf(info, sizeof(info), "(input_sample_pk=0.9546, true_pk=1.350, limited_sample_pk=%.4f)", steady_pk);
                check_cond(steady_pk < 0.78f && steady_pk > 0.45f,
                           "48-tap 4x BS.1770-4 FIR catches inter-sample peak (+2.6 dBTP) & attenuates cleanly", info);
                f_dyn->func_destroy(202, ud_isp);
            }

            // 3d. Cross-Track Sidechain Ducking (Bus 1 Send -> Bus 1 Duck)
            {
                void* ud_send = f_dyn->func_create(203);
                void* ud_duck = f_dyn->func_create(204);
                set_track(f_dyn, L"Low Ratio", 1.0);
                set_track(f_dyn, L"Mid Ratio", 1.0);
                set_track(f_dyn, L"High Ratio", 1.0);
                set_check(f_dyn, L"True-Peak Limiter", false);
                set_track(f_dyn, L"SC Bus (1-4)", 1.0);
                set_track(f_dyn, L"SC Thresh (dB)", -24.0);
                set_track(f_dyn, L"SC Depth (dB)", 12.0);
                set_track(f_dyn, L"SC Attack (ms)", 5.0);
                set_track(f_dyn, L"SC Release (ms)", 150.0);

                std::vector<float> key_l(4096), key_r(4096), pad_l(4096), pad_r(4096);
                for (int i = 0; i < 4096; ++i) {
                    key_l[i] = key_r[i] = 0.8f * static_cast<float>(std::sin(kTwoPi * 200.0 * i / sr));
                    pad_l[i] = pad_r[i] = 0.5f * static_cast<float>(std::sin(kTwoPi * 800.0 * i / sr));
                }
                for (int pos = 0; pos < 4096; pos += 1024) {
                    set_select(f_dyn, L"SC Mode", 1); // Send Key to Bus 1
                    run_audio_filter_chunk(f_dyn, ud_send, 203, key_l.data() + pos, key_r.data() + pos, 1024, pos, sr);
                    set_select(f_dyn, L"SC Mode", 2); // Duck from Bus 1
                    run_audio_filter_chunk(f_dyn, ud_duck, 204, pad_l.data() + pos, pad_r.data() + pos, 1024, pos, sr);
                }
                double sq_duck = 0.0;
                for (int i = 2048; i < 4096; ++i) sq_duck += static_cast<double>(pad_l[i]) * pad_l[i];
                double duck_rms = std::sqrt(sq_duck / 2048.0);
                double orig_rms = 0.5 / std::sqrt(2.0);
                double duck_db  = 20.0 * std::log10(duck_rms / orig_rms);
                std::snprintf(info, sizeof(info), "(ducked=%.2f dB, target ~-12 dB)", duck_db);
                check_cond(duck_db < -8.0 && duck_db > -13.0, "Cross-track Sidechain Bus 1 ducks target cleanly", info);
                set_select(f_dyn, L"SC Mode", 0);
                set_check(f_dyn, L"True-Peak Limiter", true);
                f_dyn->func_destroy(203, ud_send);
                f_dyn->func_destroy(204, ud_duck);
            }
        }
    }

    std::printf("\n[4] 8-Channel Hadamard FDN Reverb (Impulse Response & 48k Stability)\n");
    if (f_rev) {
        void* ud = f_rev->func_create(301);
        set_track(f_rev, L"Pre-Delay (ms)", 5.0);
        set_track(f_rev, L"Room Size", 1.0);
        set_track(f_rev, L"Decay RT60 (s)", 1.5);
        set_track(f_rev, L"HF Damping (%)", 30.0);
        set_track(f_rev, L"Wet Mix (%)", 100.0);
        set_track(f_rev, L"Stereo Width (%)", 120.0);
        set_track(f_rev, L"Haas Delay (ms)", 2.0);

        constexpr int sr = 48000;
        constexpr int total = 48000;
        std::vector<float> l(total, 0.0f), r(total, 0.0f);
        l[0] = 1.0f;
        r[0] = 1.0f;
        for (int pos = 0; pos < total; pos += 1000) {
            run_audio_filter_chunk(f_rev, ud, 301, l.data() + pos, r.data() + pos, 1000, pos, sr);
        }
        bool all_fin = true;
        float max_val = 0.0f;
        double early_sq = 0.0, late_sq = 0.0, diff_sq = 0.0;
        int nonzero_tail = 0;
        for (int i = 0; i < total; ++i) {
            if (!std::isfinite(l[i]) || !std::isfinite(r[i])) all_fin = false;
            max_val = std::max({ max_val, std::fabs(l[i]), std::fabs(r[i]) });
            if (i >= 2400 && i < 14400) early_sq += static_cast<double>(l[i]) * l[i];
            if (i >= 24000 && i < 48000) {
                late_sq += static_cast<double>(l[i]) * l[i];
                double d = static_cast<double>(l[i]) - static_cast<double>(r[i]);
                diff_sq += d * d;
                if (std::fabs(l[i]) > 1.0e-5f) ++nonzero_tail;
            }
        }
        double early_rms = std::sqrt(early_sq / 12000.0);
        double late_rms  = std::sqrt(late_sq / 24000.0);
        double stereo_diff_rms = std::sqrt(diff_sq / 24000.0);
        char info[192];
        std::snprintf(info, sizeof(info), "(max=%.4f, early_rms=%.5f, late_rms=%.5f, stereo_diff=%.5f, dense_tail=%d/24000)",
                      max_val, early_rms, late_rms, stereo_diff_rms, nonzero_tail);
        check_cond(all_fin && max_val < 2.0f && early_rms > late_rms && late_rms > 1.0e-4
                   && stereo_diff_rms > 1.0e-4 && nonzero_tail > 20000,
                   "Hadamard FDN impulse decays smoothly with dense stereo tail & zero blowup", info);
        f_rev->func_destroy(301, ud);

        // 4b. FFT Partitioned Convolution Reverb (Procedural Hall IR + Exact External WAV IR Impulse Match)
        {
            void* ud_c = f_rev->func_create(302);
            set_select(f_rev, L"Reverb Engine", 1); // FFT Convolution
            set_select(f_rev, L"IR Preset", 0);     // Concert Hall
            set_file(f_rev, L"IR WAV File", L"");
            set_track(f_rev, L"Pre-Delay (ms)", 0.0);
            set_track(f_rev, L"Wet Mix (%)", 100.0);
            set_track(f_rev, L"Stereo Width (%)", 100.0);
            set_track(f_rev, L"Haas Delay (ms)", 0.0);

            std::vector<float> cl(24000, 0.0f), cr(24000, 0.0f);
            cl[0] = 1.0f; cr[0] = 1.0f;
            for (int pos = 0; pos < 24000; pos += 1000) {
                run_audio_filter_chunk(f_rev, ud_c, 302, cl.data() + pos, cr.data() + pos, 1000, pos, sr);
            }
            double c_sq = 0.0, c_diff = 0.0;
            bool c_fin = true;
            for (int i = 0; i < 24000; ++i) {
                if (!std::isfinite(cl[i]) || !std::isfinite(cr[i])) c_fin = false;
                c_sq += static_cast<double>(cl[i]) * cl[i];
                double d = static_cast<double>(cl[i]) - cr[i];
                c_diff += d * d;
            }
            std::snprintf(info, sizeof(info), "(hall_rms=%.5f, stereo_diff=%.5f)",
                          std::sqrt(c_sq / 24000.0), std::sqrt(c_diff / 24000.0));
            check_cond(c_fin && std::sqrt(c_sq / 24000.0) > 1.0e-3 && std::sqrt(c_diff / 24000.0) > 1.0e-3,
                       "FFT Partitioned Convolution (Procedural Concert Hall) produces rich stereo IR", info);

            // External WAV IR exact zero-latency impulse verification (tests Head FIR k<256 & FFT Tail k>=256!)
            CreateDirectoryW(L"build_obj", nullptr);
            const std::wstring ir_path = L"build_obj\\test_ir.wav";
            std::vector<float> ir_l(1024, 0.0f), ir_r(1024, 0.0f);
            ir_l[0] = 0.50f; ir_l[100] = 0.25f; ir_l[300] = 0.125f;
            ir_r[0] = 0.40f; ir_r[120] = 0.20f; ir_r[350] = 0.100f;
            write_wav_16bit_stereo(ir_path, ir_l, ir_r, sr);

            set_file(f_rev, L"IR WAV File", ir_path.c_str());
            std::vector<float> wl(2000, 0.0f), wr(2000, 0.0f);
            wl[0] = 1.0f; wr[0] = 1.0f;
            for (int pos = 0; pos < 2000; pos += 500) {
                run_audio_filter_chunk(f_rev, ud_c, 302, wl.data() + pos, wr.data() + pos, 500, pos, sr);
            }
            double e0 = std::fabs(wl[0] - 0.50f);
            double e1 = std::fabs(wl[100] - 0.25f);
            double e2 = std::fabs(wl[300] - 0.125f);
            double e3 = std::fabs(wr[350] - 0.100f);
            std::snprintf(info, sizeof(info), "(L[0]=%.4f L[100]=%.4f L[300]=%.4f R[350]=%.4f)",
                          wl[0], wl[100], wl[300], wr[350]);
            check_cond(e0 < 0.002 && e1 < 0.002 && e2 < 0.002 && e3 < 0.002,
                       "FFT Partitioned Convolution (External WAV IR) matches exact 0-latency head+tail impulse", info);
            set_file(f_rev, L"IR WAV File", L"");
            set_select(f_rev, L"Reverb Engine", 0);
            f_rev->func_destroy(302, ud_c);
        }
    }

    std::printf("\n[4.5] STFT Spectral De-Noise (Ephraim-Malah Wiener + Musical-Noise Suppression)\n");
    if (f_dn) {
        constexpr int sr = 48000;
        constexpr int total = 24000;
        void* ud_dn = f_dn->func_create(351);
        set_track(f_dn, L"Reduction (dB)", 20.0);
        set_track(f_dn, L"Sensitivity", 1.8);
        set_track(f_dn, L"Noise Floor (dB)", -30.0);
        set_track(f_dn, L"Musical Smooth", 0.85);
        set_check(f_dn, L"Learn Noise Floor", false);
        set_track(f_dn, L"Wet Mix (%)", 100.0);

        // Deterministic white noise + 1 kHz clean sine (SNR ~ +6 dB)
        std::vector<float> l(total), r(total);
        uint32_t rng = 0x12345678u;
        auto next_noise = [&]() -> float {
            rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
            return (static_cast<float>(rng & 0xFFFFu) / 32768.0f - 1.0f) * 0.12f;
        };
        for (int i = 0; i < total; ++i) {
            float tone = 0.35f * static_cast<float>(std::sin(kTwoPi * 1000.0 * i / sr));
            float nl = next_noise();
            float nr = next_noise();
            l[i] = tone + nl;
            r[i] = tone + nr;
        }
        double noise_in_3k = tone_magnitude_at(l.data() + 12000, 8192, 3300.0, sr);
        double noise_in_6k = tone_magnitude_at(l.data() + 12000, 8192, 6700.0, sr);
        double in_oob = 0.5 * (noise_in_3k + noise_in_6k);

        for (int pos = 0; pos < total; pos += 1000) {
            run_audio_filter_chunk(f_dn, ud_dn, 351, l.data() + pos, r.data() + pos, 1000, pos, sr);
        }
        bool dn_fin = true;
        for (int i = 0; i < total; ++i) {
            if (!std::isfinite(l[i]) || !std::isfinite(r[i])) dn_fin = false;
        }
        double sig_out_1k = tone_magnitude_at(l.data() + 12000, 8192, 1000.0, sr);
        double out_oob = 0.5 * (tone_magnitude_at(l.data() + 12000, 8192, 3300.0, sr)
                              + tone_magnitude_at(l.data() + 12000, 8192, 6700.0, sr));
        double nr_db = 20.0 * std::log10((in_oob + 1e-9) / (out_oob + 1e-9));
        char dn_info[160];
        std::snprintf(dn_info, sizeof(dn_info), "(tone_1k=%.3f/0.35, oob_noise_reduction=%.1f dB)", sig_out_1k, nr_db);
        check_cond(dn_fin && sig_out_1k > 0.25 && nr_db > 6.0,
                   "STFT Wiener De-Noise preserves 1 kHz tone & suppresses broadband noise > 6 dB", dn_info);
        f_dn->func_destroy(351, ud_dn);
    }

    std::printf("\n[5] WSOLA Pitch Shift (+12st) & Mid/Side Vocal Isolation / Karaoke\n");
    if (f_pv) {
        constexpr int sr = 48000;
        {
            void* ud = f_pv->func_create(401);
            set_track(f_pv, L"Pitch (Semitones)", 0.0);
            set_track(f_pv, L"Fine Detune (Cents)", 0.0);
            set_select(f_pv, L"Vocal Mode", 1);
            set_track(f_pv, L"Vocal Strength (%)", 100.0);
            set_track(f_pv, L"Sub Keep Cut (Hz)", 140.0);
            set_track(f_pv, L"Vocal High (Hz)", 8000.0);
            set_check(f_pv, L"Keep Sub-Bass Mono", true);
            set_track(f_pv, L"Sub Exciter (%)", 0.0);

            constexpr int total = 24000;
            std::vector<float> l(total), r(total);
            for (int i = 0; i < total; ++i) {
                float vocal = 0.5f * static_cast<float>(std::sin(kTwoPi * 1000.0 * i / sr));
                float side  = 0.5f * static_cast<float>(std::sin(kTwoPi * 400.0 * i / sr));
                l[i] = vocal + side;
                r[i] = vocal - side;
            }
            for (int pos = 0; pos < total; pos += 1000) {
                run_audio_filter_chunk(f_pv, ud, 401, l.data() + pos, r.data() + pos, 1000, pos, sr);
            }
            double mag_voc  = tone_magnitude_at(l.data() + 12000, 12000, 1000.0, sr);
            double mag_side = tone_magnitude_at(l.data() + 12000, 12000, 400.0, sr);
            double rej_db   = 20.0 * std::log10((mag_voc + 1e-9) / (mag_side + 1e-9));
            char info[128];
            std::snprintf(info, sizeof(info), "(vocal_1k=%.4f, side_400=%.5f, isolation=%.1f dB)", mag_voc, mag_side, rej_db);
            check_cond(mag_voc > 0.45 && rej_db > 40.0, "Vocal Isolation preserves center vocal (~0 dB) & suppresses side > 40 dB", info);
            f_pv->func_destroy(401, ud);
        }

        {
            void* ud = f_pv->func_create(402);
            set_select(f_pv, L"Vocal Mode", 2);
            set_track(f_pv, L"Vocal Strength (%)", 100.0);
            set_check(f_pv, L"Keep Sub-Bass Mono", true);

            constexpr int total = 24000;
            std::vector<float> l(total), r(total);
            for (int i = 0; i < total; ++i) {
                float vocal = 0.4f * static_cast<float>(std::sin(kTwoPi * 1000.0 * i / sr));
                float side  = 0.4f * static_cast<float>(std::sin(kTwoPi * 400.0 * i / sr));
                float sub   = 0.4f * static_cast<float>(std::sin(kTwoPi * 60.0 * i / sr));
                l[i] = vocal + side + sub;
                r[i] = vocal - side + sub;
            }
            for (int pos = 0; pos < total; pos += 1000) {
                run_audio_filter_chunk(f_pv, ud, 402, l.data() + pos, r.data() + pos, 1000, pos, sr);
            }
            double mag_voc  = tone_magnitude_at(l.data() + 12000, 12000, 1000.0, sr);
            double mag_side = tone_magnitude_at(l.data() + 12000, 12000, 400.0, sr);
            double mag_sub  = tone_magnitude_at(l.data() + 12000, 12000, 60.0, sr);
            double cancel_db = 20.0 * std::log10(0.4 / (mag_voc + 1e-9));
            char info[160];
            std::snprintf(info, sizeof(info), "(vocal_cancel=%.1f dB, side_400=%.3f, sub_60=%.3f)", cancel_db, mag_side, mag_sub);
            check_cond(cancel_db > 30.0 && mag_side > 0.30 && mag_sub > 0.30,
                       "Karaoke cancels center 1 kHz > 30 dB while preserving side & mono sub-bass", info);
            f_pv->func_destroy(402, ud);
        }

        // 5c. WSOLA Pitch Shift (+12 semitones: 440 Hz -> 880 Hz)
        {
            void* ud = f_pv->func_create(403);
            set_select(f_pv, L"Vocal Mode", 0);
            set_track(f_pv, L"Pitch (Semitones)", 12.0);
            set_track(f_pv, L"Fine Detune (Cents)", 0.0);

            constexpr int total = 48000;
            std::vector<float> l(total), r(total);
            for (int i = 0; i < total; ++i) {
                float s = 0.6f * static_cast<float>(std::sin(kTwoPi * 440.0 * i / sr));
                l[i] = s;
                r[i] = s;
            }
            for (int pos = 0; pos < total; pos += 800) {
                run_audio_filter_chunk(f_pv, ud, 403, l.data() + pos, r.data() + pos, 800, pos, sr);
            }
            bool all_fin = true;
            for (int i = 0; i < total; ++i) {
                if (!std::isfinite(l[i]) || !std::isfinite(r[i])) all_fin = false;
            }
            double mag_440 = tone_magnitude_at(l.data() + 16000, 24000, 440.0, sr);
            double mag_880 = tone_magnitude_at(l.data() + 16000, 24000, 880.0, sr);
            char info[128];
            std::snprintf(info, sizeof(info), "(mag_880=%.4f, mag_440=%.4f, all_finite=%d)", mag_880, mag_440, all_fin ? 1 : 0);
            check_cond(all_fin && mag_880 > 0.35 && mag_880 > mag_440 * 5.0,
                       "WSOLA +12st shifts 440 Hz cleanly to 880 Hz with zero NaNs", info);
            f_pv->func_destroy(403, ud);
        }
    }

    std::printf("\n[6] 120.0 BPM Synthetic Kick Track -> MIR Detector & 4 Mock EDIT_SECTION Menus\n");
    {
        constexpr int sr = 48000;
        constexpr int secs = 8;
        constexpr int total = sr * secs;
        std::vector<float> kick_l(total, 0.0f), kick_r(total, 0.0f);

        for (int b = 0; b < 16; ++b) {
            const int start = b * (sr / 2);
            double phase = 0.0;
            for (int k = 0; k < 6000 && start + k < total; ++k) {
                double t = static_cast<double>(k) / sr;
                double env   = std::exp(-t * 22.0);
                double freq  = 52.0 + 130.0 * std::exp(-t * 45.0);
                phase += kTwoPi * freq / sr;
                double click = (k < 144) ? (0.35 * std::exp(-t * 600.0) * std::sin(kTwoPi * 1800.0 * t)) : 0.0;
                float val = static_cast<float>(0.85 * env * std::sin(phase) + click);
                kick_l[start + k] += val;
                kick_r[start + k] += val;
            }
        }

        const std::wstring wav_path = L"build_obj\\test_120bpm.wav";
        CreateDirectoryW(L"build_obj", nullptr);
        check_cond(write_wav_16bit_stereo(wav_path, kick_l, kick_r, sr), "Generated synthetic 120.0 BPM WAV (48kHz, 8s, 16 beats)");

        g_mock_audio_file.path        = wav_path;
        g_mock_audio_file.sample_rate = sr;
        g_mock_audio_file.left        = kick_l;
        g_mock_audio_file.right       = kick_r;
        g_mock_cache_enabled          = true;

        g_mock_audio_obj.id              = 1;
        g_mock_audio_obj.lf              = { 0, 0, 480 };
        g_mock_audio_obj.effect_name     = L"音声ファイル";
        g_mock_audio_obj.media_path_utf8 = "build_obj\\test_120bpm.wav";

        g_mock_video_obj.id              = 2;
        g_mock_video_obj.lf              = { 1, 0, 480 };
        g_mock_video_obj.effect_name     = L"動画ファイル";
        g_mock_video_obj.media_path_utf8 = "";

        {
            g_mock_cache_enabled = false;
            auto fn_beats = find_mod_fn(L"analyze_wav_beats");
            check_cond(fn_beats != nullptr, "AudioKit_Bridge.analyze_wav_beats exported");
            if (fn_beats) {
                ModCallContext ctx{};
                ModArg a0{ PARAM_TYPE::STRING }; a0.s = "build_obj\\test_120bpm.wav";
                ModArg a1{ PARAM_TYPE::NUMBER }; a1.d = 60.0; a1.i = 60;
                auto summary = [&](const char* path) {
                    ModCallContext compact{};
                    ModArg file{PARAM_TYPE::STRING}; file.s=path;
                    ModArg track{PARAM_TYPE::NUMBER}; track.i=0; track.d=0;
                    ModArg quick{PARAM_TYPE::NUMBER}; quick.i=1; quick.d=1;
                    compact.args={file,a1,track,quick};
                    g_tls_mod=&compact;
                    SCRIPT_MODULE_PARAM params=make_mod_param();
                    fn_beats(&params);
                    g_tls_mod=nullptr;
                    return compact.res_tbl_dbl;
                };
                auto tempo_info = summary("build_obj\\test_120bpm.wav");
                check_cond(std::fabs(tempo_info["bpm"]-120.0)<.5 && tempo_info["support"]>.85 && tempo_info["duration_sec"]==8,
                           "Automatic tempo metadata contains supported beat grid");
                check_cond(tempo_info==summary("build_obj\\test_120bpm.wav"),"Repeat tempo query");
                const std::vector<float> silence(4*sr,0.f);
                check_cond(write_wav_16bit_stereo(L"build_obj\\silent.wav",silence,silence,sr) &&
                           summary("build_obj\\silent.wav").at("bpm")==0.0,"Silent media has no automatic tempo");
                ctx.args = { a0, a1 };
                g_tls_mod = &ctx;
                SCRIPT_MODULE_PARAM mp = make_mod_param();
                fn_beats(&mp);
                g_tls_mod = nullptr;

                check_cond(ctx.res_meta_fn != nullptr && ctx.res_meta_ud != nullptr,
                           "analyze_wav_beats returns metatable object");
                if (ctx.res_meta_fn && ctx.res_meta_ud) {
                    auto fn_idx = find_meta_fn(ctx.res_meta_fn, "__index");
                    auto fn_gc  = find_meta_fn(ctx.res_meta_fn, "__gc");

                    auto query_field = [&](const char* field) -> ModCallContext {
                        ModCallContext q{};
                        ModArg self{ PARAM_TYPE::USERDATA };
                        ModArg key{ PARAM_TYPE::STRING }; key.s = field;
                        q.args = { self, key };
                        g_tls_mod = &q;
                        SCRIPT_MODULE_PARAM qmp = make_mod_param(ctx.res_meta_ud);
                        if (fn_idx) fn_idx(&qmp);
                        g_tls_mod = nullptr;
                        return q;
                    };

                    double bpm = query_field("bpm").res_double;
                    double phase = query_field("phase_sec").res_double;
                    std::vector<int> beats = query_field("beat_frames").res_arr_int;
                    std::vector<int> onsets = query_field("onset_frames").res_arr_int;

                    int max_frame_err = 0;
                    for (int b = 0; b < 16 && b < static_cast<int>(beats.size()); ++b) {
                        int err = std::abs(beats[static_cast<size_t>(b)] - b * 30);
                        if (err > max_frame_err) max_frame_err = err;
                    }
                    char info[192];
                    std::snprintf(info, sizeof(info), "(bpm=%.3f, phase=%.4fs, beats=%zu, onsets=%zu, max_frame_err=%d)",
                                  bpm, phase, beats.size(), onsets.size(), max_frame_err);
                    check_cond(std::fabs(bpm - 120.0) <= 0.5 && beats.size() == 16u && max_frame_err <= 1,
                               "WAV MIR detector recovers 120.0 +/- 0.5 BPM & exact 16 beat frames (+/- 1 frame)", info);

                    if (fn_gc) {
                        ModCallContext gctx{};
                        g_tls_mod = &gctx;
                        SCRIPT_MODULE_PARAM gmp = make_mod_param(ctx.res_meta_ud);
                        fn_gc(&gmp);
                        g_tls_mod = nullptr;
                    }
                }
            }
            g_mock_cache_enabled = true;
        }

        if (g_clear_cache_cb) g_clear_cache_cb(&g_mock_edit_section);

        g_mock_focus_obj = &g_mock_audio_obj;
        g_rec_bpms.clear();
        g_reg_edit_menus[0].fn(&g_mock_edit_section);
        {
            char info[128];
            std::snprintf(info, sizeof(info), "(bpm_entries=%zu, tempo=%.3f, beat=%d)",
                          g_rec_bpms.size(), g_rec_bpms.empty() ? 0.0f : g_rec_bpms[0].tempo,
                          g_rec_bpms.empty() ? 0 : g_rec_bpms[0].beat);
            check_cond(g_rec_bpms.size() == 1u && std::fabs(g_rec_bpms[0].tempo - 120.0f) <= 0.5f && g_rec_bpms[0].beat == 4,
                       "Edit Menu #1 sets grid BPM via set_grid_bpm_list", info);
        }

        // M18: Setter-only host (get_grid_bpm_list == nullptr) must preserve existing 3-segment tempo map!
        {
            g_rec_bpms = { { 90.0f, 3, 0.0, 0.0f }, { 128.0f, 4, 4.0, 0.0f }, { 150.0f, 4, 8.0, 0.0f } };
            auto saved_getter = g_mock_edit_section.get_grid_bpm_list;
            g_mock_edit_section.get_grid_bpm_list = nullptr;
            g_reg_edit_menus[0].fn(&g_mock_edit_section);
            g_mock_edit_section.get_grid_bpm_list = saved_getter;
            check_cond(g_rec_bpms.size() == 3u && g_rec_bpms[0].tempo == 90.0f && g_rec_bpms[1].tempo == 128.0f
                       && g_rec_bpms[2].tempo == 150.0f,
                       "M18 setter-only host preserves existing 3-segment tempo map with zero overwrites");
        }

        g_rec_marks.clear();
        g_reg_edit_menus[1].fn(&g_mock_edit_section);
        {
            int max_err = 0;
            for (int b = 0; b < 16 && b < static_cast<int>(g_rec_marks.size()); ++b) {
                int err = std::abs(g_rec_marks[static_cast<size_t>(b)].first - b * 30);
                if (err > max_err) max_err = err;
            }
            char info[128];
            std::snprintf(info, sizeof(info), "(marks=%zu, max_frame_err=%d)", g_rec_marks.size(), max_err);
            check_cond(g_rec_marks.size() == 16u && max_err <= 1,
                       "Edit Menu #2 marks all 16 beats via set_mark_frame (+/- 1 frame)", info);
        }

        g_rec_marks.clear();
        g_reg_edit_menus[2].fn(&g_mock_edit_section);
        {
            char info[128];
            std::snprintf(info, sizeof(info), "(onset_marks=%zu)", g_rec_marks.size());
            check_cond(g_rec_marks.size() >= 15u, "Edit Menu #3 marks kick/snare spectral flux onsets", info);
        }

        g_mock_focus_obj = &g_mock_video_obj;
        g_rec_sections.clear();
        g_reg_edit_menus[3].fn(&g_mock_edit_section);
        {
            bool all_on_video = !g_rec_sections.empty();
            for (const auto& s : g_rec_sections) {
                if (s.first != &g_mock_video_obj || s.second <= 0 || s.second >= 480) all_on_video = false;
            }
            char info[128];
            std::snprintf(info, sizeof(info), "(sections=%zu, target_ok=%d)", g_rec_sections.size(), all_on_video ? 1 : 0);
            check_cond(all_on_video && g_rec_sections.size() == 15u,
                       "Edit Menu #4 adds 15 internal beat midpoints to selected video object via create_object_section", info);
        }
    }

    std::printf("\n[7] AudioKit_Bridge.soundregister Cross-Thread UI Marshaling (PostMessageW -> Undo)\n");
    {
        auto fn_sr = find_mod_fn(L"soundregister");
        check_cond(fn_sr != nullptr, "AudioKit_Bridge.soundregister exported");
        if (fn_sr) {
            const DWORD ui_tid = GetCurrentThreadId();
            g_rec_created_media.clear();
            std::atomic<bool> worker_ret{ false };
            std::atomic<DWORD> worker_tid{ 0 };

            std::thread worker([&]() {
                worker_tid.store(GetCurrentThreadId());
                ModCallContext ctx{};
                ModArg a0{ PARAM_TYPE::STRING }; a0.s = "C:\\AudioKit\\se_hit.wav";
                ModArg a1{ PARAM_TYPE::NUMBER }; a1.i = 3;   a1.d = 3.0;
                ModArg a2{ PARAM_TYPE::NUMBER }; a2.i = 180; a2.d = 180.0;
                ModArg a3{ PARAM_TYPE::NUMBER }; a3.i = 120; a3.d = 120.0;
                ctx.args = { a0, a1, a2, a3 };
                g_tls_mod = &ctx;
                SCRIPT_MODULE_PARAM mp = make_mod_param();
                fn_sr(&mp);
                g_tls_mod = nullptr;
                worker_ret.store(ctx.res_bool);
            });
            worker.join();

            check_cond(worker_ret.load(), "soundregister() enqueued cleanly from background render thread");
            check_cond(g_rec_created_media.empty(), "create_object_from_media_file NOT called synchronously on render thread");

            MSG msg{};
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }

            check_cond(g_rec_created_media.size() == 1u
                       && g_rec_created_media[0].tid == ui_tid
                       && g_rec_created_media[0].tid != worker_tid.load()
                       && g_rec_created_media[0].path == L"C:\\AudioKit\\se_hit.wav"
                       && g_rec_created_media[0].layer == 3
                       && g_rec_created_media[0].frame == 180
                       && g_rec_created_media[0].length == 120,
                       "WM_APP+1 marshaled to UI thread & invoked create_object_from_media_file with exact args");
        }
    }

    std::printf("\n[7.5] Real-Time MIR Live Bus (AudioKit_GetLiveBus C-ABI & Lua live_bus())\n");
    if (f_eq && pLiveBus) {
        constexpr int sr = 48000;
        void* ud_lb = f_eq->func_create(501);
        set_track(f_eq, L"Band 4 Gain (dB)", 0.0);
        set_track(f_eq, L"Band 5 Gain (dB)", 0.0);
        // Feed 0.6s of 440 Hz stereo sine so LUFS momentary (400ms) & YIN pitch stabilize
        std::vector<float> lb_l(28800), lb_r(28800);
        for (int i = 0; i < 28800; ++i) {
            float s = 0.25f * static_cast<float>(std::sin(kTwoPi * 440.0 * i / sr));
            lb_l[i] = s; lb_r[i] = s;
        }
        for (int pos = 0; pos < 28800; pos += 1024) {
            int cnt = std::min(1024, 28800 - pos);
            run_audio_filter_chunk(f_eq, ud_lb, 501, lb_l.data() + pos, lb_r.data() + pos, cnt, pos, sr);
        }
        Aul2AudioLiveBus bus{};
        bus.struct_size = static_cast<uint32_t>(sizeof(Aul2AudioLiveBus));
        bool got_c = pLiveBus(&bus);
        char lb_info[220];
        std::snprintf(lb_info, sizeof(lb_info), "(rms=%.3f peak=%.3f lufs_m=%.1f lufs_s=%.1f mid=%.3f pitch=%.1fHz)",
                      bus.rms, bus.peak, bus.lufs_momentary, bus.lufs_short, bus.mid, bus.pitch_hz);
        check_cond(got_c && bus.rms > 0.10f && bus.peak > 0.20f && bus.lufs_momentary > -30.0f
                   && bus.mid > 0.1f && std::fabs(bus.pitch_hz - 440.0f) < 15.0f,
                   "AudioKit_GetLiveBus C-ABI reports accurate live RMS/Peak/LUFS/Mid/YIN Pitch (440 Hz)", lb_info);

        auto fn_lb = find_mod_fn(L"live_bus");
        check_cond(fn_lb != nullptr, "Lua module AudioKit.live_bus() exported");
        if (fn_lb) {
            ModCallContext ctx{};
            g_tls_mod = &ctx;
            SCRIPT_MODULE_PARAM mp = make_mod_param();
            fn_lb(&mp);
            g_tls_mod = nullptr;
            check_cond(ctx.res_tbl_dbl.size() == 17u && ctx.res_tbl_dbl["rms"] > 0.10
                       && std::fabs(ctx.res_tbl_dbl["pitch_hz"] - 440.0) < 15.0,
                       "Lua live_bus() returns all 17 real-time MIR/LUFS telemetry fields");
        }
        f_eq->func_destroy(501, ud_lb);
    }

    std::printf("\n[7.6] M05 Fallback Pool Lifetime Under Concurrent Hot-Eviction (Legacy 2005500 & Null Userdata)\n");
    {
        using fn_Ctrl = bool (*)(int, int, wchar_t*, int);
        auto pCtrl = reinterpret_cast<fn_Ctrl>(GetProcAddress(hDll, "Aul2Box_PluginControl"));
        check_cond(pCtrl != nullptr, "Aul2Box_PluginControl exported for M05 eviction stress");
        if (f_eq && pCtrl) {
            auto run_m05_stress = [&](DWORD ver, const char* label) {
                // Temporarily initialize with target host version (2005500 legacy or 2012000 null-userdata)
                pInitPlg(ver);
                std::atomic<bool> done{ false };
                std::atomic<bool> ok{ true };
                std::thread evictor([&]() {
                    wchar_t buf[128]{};
                    while (!done.load(std::memory_order_acquire)) {
                        pCtrl(2 /* kCtrlEvictCache */, 0, buf, 128);
                    }
                });
                std::vector<float> l(512, 0.25f), r(512, 0.25f);
                for (int iter = 0; iter < 300; ++iter) {
                    if (!run_audio_filter_chunk(f_eq, nullptr, 901 + (iter & 3), l.data(), r.data(), 512, iter * 512, 48000)) {
                        ok.store(false, std::memory_order_relaxed);
                    }
                }
                done.store(true, std::memory_order_release);
                evictor.join();
                check_cond(ok.load(), label);
            };
            run_m05_stress(2005500u, "M05 legacy host 2005500 survives concurrent hot-clear without UAF");
            run_m05_stress(2012000u, "M05 null-userdata fallback survives concurrent hot-clear without UAF");
        }
    }

    std::printf("\n[8] Dual Lua VM Verification of aul2box.lua\n");
    verify_rikky_lua_on_vm(L"luaJIT.dll", L"D:\\software\\AviUtl2\\luaJIT.dll", "LuaJIT 2.1 (luaJIT.dll)");
    verify_rikky_lua_on_vm(L"lua.dll",    L"D:\\software\\AviUtl2\\lua.dll",    "Lua 5.1.4 (lua.dll)");

    std::printf("\n[9] Deterministic UninitializePlugin Teardown\n");
    pUninit();
    {
        auto fn_caps = find_mod_fn(L"get_capabilities");
        ModCallContext ctx{};
        g_tls_mod = &ctx;
        SCRIPT_MODULE_PARAM mp = make_mod_param();
        if (fn_caps) fn_caps(&mp);
        g_tls_mod = nullptr;
        check_cond(ctx.res_tbl_int["msg_window_ready"] == 0 && ctx.res_tbl_int["meter_dock_ready"] == 0,
                   "Hidden marshaler HWND & LUFS Meter Dock destroyed cleanly on UninitializePlugin");
    }

    FreeLibrary(hDll);

    std::printf("\n=========================================================\n");
    std::printf("TOTAL: %d PASSED, %d FAILED, %d SKIPPED\n", g_pass, g_fail, g_skip);
    std::printf("=========================================================\n");
    return (g_fail == 0) ? 0 : 1;
}

// Standalone SDK test. Link with src/timeline_automator.cpp and user32.lib.
// Fake MIR and host callbacks make trim, speed, frame collisions and existing
// project edits deterministic, independently of the DSP regression suite.
#include "../src/timeline_automator.hpp"
#include <map>
#include <set>
#include <thread>

namespace saudio {
std::atomic<DWORD> g_host_ver{ kVerMarkFrame };
LOG_HANDLE* g_logger = nullptr;
CACHE_HANDLE* g_cache = nullptr;
EDIT_HANDLE* g_edit_handle = nullptr;
HMODULE g_dll_module = nullptr;
std::atomic<int> g_soundreg_queued{0}, g_soundreg_applied{0};
BeatAnalysisResult data;
void clear_tempo_cache() noexcept {}
BeatAnalysisResult analyze_media_beats(const std::wstring& path, int track, CACHE_HANDLE*, double fps) {
    if (path != L"test.wav" || track != 1 || fps != 60.0) return {};
    return data;
}
}

namespace {
OBJECT_LAYER_FRAME music{0, 120, 180}, visual{1, 100, 230};
OBJECT_HANDLE focus = &music;
std::map<int, std::wstring> marks;
std::set<int> sections;
std::vector<BPM_INFO> grid;
const char* position = "1.00";
const char* speed = "200.00";
int writes = 0;
bool locked = false;

EDIT_SECTION make_edit(EDIT_INFO* info) {
    EDIT_SECTION ed{};
    ed.info = info;
    ed.get_focus_object = [] { return focus; };
    ed.get_object_layer_frame = [](OBJECT_HANDLE h) { return *static_cast<OBJECT_LAYER_FRAME*>(h); };
    ed.get_object_item_value = [](OBJECT_HANDLE h, LPCWSTR effect, LPCWSTR name) -> LPCSTR {
        if (h != &music || std::wcscmp(effect, L"音声ファイル")) return nullptr;
        if (!std::wcscmp(name, L"ファイル")) return "test.wav";
        if (!std::wcscmp(name, L"再生速度")) return speed;
        if (!std::wcscmp(name, L"再生位置")) return position;
        if (!std::wcscmp(name, L"トラック")) return "2";
        return nullptr;
    };
    ed.find_object = [](int layer, int frame) -> OBJECT_HANDLE {
        return layer == music.layer && frame <= music.end ? &music : nullptr;
    };
    ed.get_mark_frame_list = [](int* frames, int n) {
        if (!frames) return static_cast<int>(marks.size());
        int i = 0;
        for (auto& mark : marks) if (i < n) frames[i++] = mark.first;
        return i;
    };
    ed.set_mark_frame = [](int frame, LPCWSTR memo) { marks[frame] = memo; ++writes; };
    ed.get_grid_bpm_list = [](BPM_INFO* out, int n, int) {
        if (out && static_cast<int>(grid.size()) == n) std::copy(grid.begin(), grid.end(), out);
        return static_cast<int>(grid.size());
    };
    ed.set_grid_bpm_list = [](BPM_INFO* in, int n, int) { grid.assign(in, in + n); ++writes; };
    ed.get_layer_lock = [](int) { return locked; };
    ed.get_object_section_num = [](OBJECT_HANDLE) { return 1 + static_cast<int>(sections.size()); };
    ed.get_object_section_frame = [](OBJECT_HANDLE, int i) {
        return i ? *std::next(sections.begin(), i - 1) : visual.start;
    };
    ed.create_object_section = [](OBJECT_HANDLE h, int frame) {
        ++writes;
        return h == &visual && sections.insert(frame).second;
    };
    return ed;
}
}

#define CHECK(condition) do { if (!(condition)) { std::printf("FAILED at line %d: %s\n", __LINE__, #condition); return 1; } } while (false)
int main() {
    using namespace saudio;
    EDIT_INFO info{};
    info.rate = 60;
    info.scale = 1;
    info.frame = 132;
    info.layer_max = 1;
    EDIT_SECTION edit = make_edit(&info);
    data.ok = true;
    data.bpm = 120;
    data.support = 1;
    data.beat_times = {0, .5, 1., 1.5, 2., 2.5, 3., 3.5};
    data.onset_times = {.25, 1.9, 2.9}; // Must not leak into drum-class menus.
    data.kick_times = {.9, 1., 1.009, 2., 3., 4.};
    data.snare_times = {1.5, 2.5};
    data.hat_times = {1.5, 2.002};

    grid = {{90, 3, 0, 0}, {140, 4, 6, 0}};
    menu_auto_detect_bpm_grid(&edit);
    CHECK(grid.size() == 3 && grid[1].start == 2 && grid[1].tempo == 240 && grid[1].beat == 3);
    CHECK(grid.front().tempo == 90 && grid.back().tempo == 140);
    menu_auto_detect_bpm_grid(&edit);
    CHECK(grid.size() == 3 && writes == 1);

    marks[120] = L"editor";
    menu_auto_mark_drums(&edit);
    CHECK(marks.size() == 5 && marks.at(120) == L"editor");
    CHECK(marks.at(135).starts_with(L"Snare + Hi-Hat") && marks.at(150).starts_with(L"Kick + Hi-Hat"));
    writes = 0;
    menu_auto_mark_drums(&edit);
    CHECK(writes == 0);
    marks.clear();
    menu_auto_mark_kick(&edit);
    CHECK(marks.size() == 3 && marks.contains(120) && marks.contains(150) && marks.contains(180));
    marks.clear();
    menu_auto_mark_snare(&edit);
    CHECK(marks.size() == 2 && marks.contains(135) && marks.contains(165));
    marks.clear();
    menu_auto_mark_hat(&edit);
    CHECK(marks.size() == 2 && marks.contains(135) && marks.contains(150));

    focus = &visual;
    sections = {135};
    writes = 0;
    menu_auto_add_beat_midpoints(&edit);
    CHECK(writes == 4 && sections == std::set<int>({120, 135, 150, 165, 180}));
    menu_auto_add_beat_midpoints(&edit);
    CHECK(writes == 4);
    sections.clear();
    visual = {1, 120, 180};
    menu_auto_add_kick_midpoints(&edit);
    CHECK(sections == std::set<int>({150}));
    locked = true;
    menu_auto_add_snare_midpoints(&edit);
    CHECK(sections.size() == 1);
    locked = false;
    focus = nullptr;
    menu_auto_add_hat_midpoints(&edit);
    CHECK(sections.size() == 1);

    focus = &music;
    data.support = 0;
    writes = 0;
    menu_auto_detect_bpm_grid(&edit);
    menu_auto_mark_beats(&edit);
    CHECK(writes == 0);
    marks.clear();
    position = "3.00,1.00,再生範囲,0";
    menu_auto_mark_hat(&edit);
    CHECK(marks.size() == 2 && marks.contains(165) && marks.contains(150));
    position = "1.0";
    speed = "100,200,直線移動,0";
    writes = 0;
    marks.clear();
    menu_auto_mark_drums(&edit);
    CHECK(writes == 0);

    // M18: Host provides set_grid_bpm_list WITHOUT get_grid_bpm_list -> preserve existing 3-segment tempo map with zero writes!
    {
        position = "1.00";
        speed = "200.00";
        data.support = 1.0;
        focus = &music;
        const std::vector<BPM_INFO> orig_grid = {{90.f, 3, 0.0, 0.f}, {128.f, 4, 4.0, 0.f}, {150.f, 4, 10.0, 0.f}};
        grid = orig_grid;
        writes = 0;
        EDIT_SECTION no_getter_edit = make_edit(&info);
        no_getter_edit.get_grid_bpm_list = nullptr;
        menu_auto_detect_bpm_grid(&no_getter_edit);
        CHECK(writes == 0);
        CHECK(grid.size() == 3u && grid[0].tempo == 90.f && grid[1].tempo == 128.f && grid[2].tempo == 150.f);
    }

    // M17: Concurrent soundregister with one PostMessageW failure must NOT drop another thread's request or execute the failed one!
    {
        static std::vector<std::wstring> created_paths;
        created_paths.clear();

        static EDIT_SECTION sr_edit{};
        static EDIT_INFO sr_info{};
        sr_edit.info = &sr_info;
        sr_edit.create_object_from_media_file = [](LPCWSTR file, int, int, int) -> OBJECT_HANDLE {
            created_paths.emplace_back(file ? file : L"");
            return reinterpret_cast<OBJECT_HANDLE>(0x1);
        };
        static EDIT_HANDLE sr_handle{};
        sr_handle.call_edit_section_param = [](void* param, void (*fn)(void*, EDIT_SECTION*)) {
            if (fn) fn(param, &sr_edit);
            return true;
        };
        g_edit_handle = &sr_handle;
        CHECK(init_ui_marshaler());

        static std::atomic<int> post_calls{ 0 };
        set_post_message_fn_for_test([](HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) -> BOOL {
            const int call_idx = post_calls.fetch_add(1, std::memory_order_acq_rel);
            if (call_idx == 0) {
                return FALSE; // Inject deterministic failure on the first PostMessageW call
            }
            return PostMessageW(hwnd, msg, wp, lp);
        });

        g_soundreg_queued.store(0, std::memory_order_relaxed);
        g_soundreg_applied.store(0, std::memory_order_relaxed);

        std::atomic<bool> ok_a{ false }, ok_b{ false };
        std::atomic<bool> go{ false };
        std::thread ta([&]() {
            while (!go.load(std::memory_order_acquire)) {}
            ok_a.store(enqueue_soundregister_request(L"C:\\test\\req_A.wav", 1, 10, 60));
        });
        std::thread tb([&]() {
            while (!go.load(std::memory_order_acquire)) {}
            ok_b.store(enqueue_soundregister_request(L"C:\\test\\req_B.wav", 2, 20, 120));
        });
        go.store(true, std::memory_order_release);
        ta.join();
        tb.join();

        set_post_message_fn_for_test(nullptr);

        // Exactly one succeeded and one failed
        CHECK(ok_a.load() != ok_b.load());
        const std::wstring expected_path = ok_a.load() ? L"C:\\test\\req_A.wav" : L"C:\\test\\req_B.wav";

        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }

        CHECK(created_paths.size() == 1u);
        CHECK(created_paths[0] == expected_path);
        CHECK(g_soundreg_queued.load() == 1 && g_soundreg_applied.load() == 1);

        shutdown_ui_marshaler();
        g_edit_handle = nullptr;
    }

    std::puts("AudioKit timeline checks passed");
    return 0;
}

// Standalone SDK test. Link with src/timeline_automator.cpp and user32.lib.
// Fake MIR and host callbacks make trim, speed, frame collisions and existing
// project edits deterministic, independently of the DSP regression suite.
#include "../src/timeline_automator.hpp"
#include <map>
#include <set>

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
    std::puts("AudioKit timeline checks passed");
    return 0;
}

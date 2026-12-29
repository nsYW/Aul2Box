// Standalone SDK callback tests. No editor, D3D device or project required.
#include <array>
#include <cstdio>
#include <cstdlib>
#include "../src/layer_clip.hpp"

namespace {
struct Item {
    bool media = false, mask = false, upper = false, hidden = false;
};
std::array<Item, 65536> layers{};
std::array<OBJECT_HANDLE, 20> groups{};
OBJECT_HANDLE camera{};
CAMERA_MODE camera_mode{};
int calls{}, checks{};

void check(bool ok, const char* label) {
    ++checks;
    if (!ok) {
        std::fprintf(stderr, "clip test failed: %s\n", label);
        std::exit(1);
    }
}
} // namespace

int main() {
    using mesh3d::needs_host_clip;
    SCENE_INFO scene{};
    EDIT_INFO info{};
    EDIT_SECTION edit{};
    OBJECT_INFO obj{};
    FILTER_PROC_VIDEO video{};
    video.edit = &edit;
    video.object = &obj;
    video.scene = &scene;
    edit.info = &info;
    edit.get_object_flag = [](OBJECT_HANDLE h, OBJECT_FLAG_TYPE flag) {
        auto* p = static_cast<Item*>(h);
        return flag == OBJECT_FLAG_TYPE::CLIPPING_OBJECT ? p->mask :
               flag == OBJECT_FLAG_TYPE::CLIPPING_UPPER_OBJECT && p->upper;
    };
    edit.get_object_layer_frame = [](OBJECT_HANDLE h) {
        return OBJECT_LAYER_FRAME{int(static_cast<Item*>(h) - layers.data()), 0, 89};
    };
    edit.get_layer_enable = [](int layer) { return !layers.at(layer).hidden; };
    video.get_image_object = [](int layer, double offset) -> OBJECT_HANDLE {
        ++calls;
        if (offset != 0.0) std::abort();
        return layers.at(layer).media ? &layers.at(layer) : nullptr;
    };
    video.get_group_control_object = [](int n) { return groups.at(n); };
    video.get_camera_mode = [] { return camera_mode; };
    video.get_camera_control_object = [] { return camera; };
    auto setup = [&](int current, int last) {
        calls = 0;
        layers.fill({});
        groups.fill(nullptr);
        camera = nullptr;
        camera_mode = CAMERA_MODE::OFF;
        obj = {};
        obj.effect_layer = obj.layer = current;
        obj.handle = &layers[current];
        layers[current].media = true;
        info.layer_max = last;
        info.frame = 999; // Unrelated edit cursor.
    };

    setup(0, 0);
    check(needs_host_clip(nullptr), "missing callback");
    check(!needs_host_clip(&video) && calls == 0, "single object");
    layers[0].mask = true;
    check(needs_host_clip(&video), "mask source");
    layers[0].mask = false;
    layers[0].upper = true;
    check(needs_host_clip(&video), "upper clipped object");
    setup(32, 32);
    layers[1] = {true, true};
    check(needs_host_clip(&video), "mask across empty or audio layers");
    layers[31] = {true};
    check(!needs_host_clip(&video), "different mask target");
    layers[31].hidden = true;
    check(needs_host_clip(&video), "hidden intervening layer");
    layers[1].hidden = true;
    check(!needs_host_clip(&video), "hidden mask");
    setup(20, 20);
    auto chain=[&](bool through, int expected_top, int reject=-1) {
        int top=19;
        auto previous=[&](int& n)->OBJECT_HANDLE {
            while (n>0) {
                --n;
                if (layers[n].media && !layers[n].hidden) return &layers[n];
            }
            return nullptr;
        };
        const bool result=mesh3d::clip_chain(edit,&layers[19],top,through,previous,
            [&](OBJECT_HANDLE h,int layer){ return layer!=reject && h==&layers[layer]; });
        return expected_top<0 ? !result : result && top==expected_top;
    };
    layers[19]=layers[17]=layers[5]={true,false,true};
    check(chain(true,-1),"missing upper chain head");
    layers[2]={true};
    check(chain(true,2),"consecutive upper clips with gaps");
    check(chain(true,-1,17),"unverified clip in the middle");
    layers[17].mask=true;
    check(chain(true,-1),"conflicting mask flags");
    layers[17].hidden=true;
    check(chain(true,2),"disabled ambiguous clip skipped");
    layers[5]={true,true};
    check(chain(true,-1),"mixed dedicated and upper clips");
    layers[19]={true,true};
    check(chain(false,5),"dedicated clip chain");
    check(chain(false,-1,5),"unverified dedicated clip");
    check(chain(true,-1),"upper target cannot consume a dedicated clip chain");
    setup(0, 18);
    layers[18] = {true, false, true};
    check(needs_host_clip(&video), "unmarked source of upper clipping");
    layers[1] = {true};
    check(!needs_host_clip(&video), "unrelated downstream clip");
    setup(0, 0);
    edit.info = nullptr;
    check(!needs_host_clip(&video), "single object without edit metadata");
    layers[1] = {true, false, true};
    check(needs_host_clip(&video), "upper clip without edit metadata");
    edit.info = &info;
    ++scene.id;
    check(needs_host_clip(&video), "ignore bounds from a different scene");
    --scene.id;

    setup(1, 4);
    obj.flag = OBJECT_INFO::FLAG_GROUP_TARGET;
    obj.effect_layer = 0;
    obj.handle = groups[0] = &layers[0];
    layers[4] = {true, false, true};
    OBJECT_HANDLE child = nullptr;
    auto grouped = [&] {
        return needs_host_clip(&video, &layers[1], groups[0], &camera_mode, &child);
    };
    check(!grouped() && child == &layers[4], "separate A8 pass for verified top group");
    layers[4].hidden = true;
    check(!grouped() && !child, "hidden consumer resets A8 target");
    layers[4].hidden = false;
    layers[4].mask = true;
    check(grouped() && !child, "dual role consumer retains host clipping");
    layers[4].mask = false;
    camera_mode = CAMERA_MODE::ON;
    check(grouped() && !child, "camera cannot borrow flat coverage");
    camera_mode = CAMERA_MODE::OFF;
    check(needs_host_clip(&video, &layers[1], nullptr, &camera_mode, &child) && !child,
          "nested groups never assume a top-level A8 callback");
    layers[4].upper = false;
    groups[0] = &layers[2];
    groups[1] = &layers[0];
    check(needs_host_clip(&video, &layers[1], nullptr, &camera_mode, &child) && !child,
          "ancestor below the child is rejected");
    setup(5, 6);
    obj.flag = OBJECT_INFO::FLAG_GROUP_TARGET;
    obj.effect_layer = 0;
    obj.handle = groups[1] = &layers[0];
    groups[0] = &layers[3];
    layers[4] = {true};
    layers[6] = {true,false,true};
    auto nested_source = [&] {
        return needs_host_clip(&video,&layers[5],groups[1],&camera_mode,&child,nullptr,false,true);
    };
    check(!nested_source() && child==&layers[6], "verified inner group may supply flat alpha");
    auto inner = [&] {return mesh3d::inner_clip_groups(&video,&layers[0],5);};
    check(inner()==1, "one verified ancestor in an isolated clip");
    layers[2] = {true,true};
    check(nested_source() && inner()==-1, "an older mask above an inner control blocks the nested clip");
    layers[2].hidden=true;
    check(!nested_source() && child==&layers[6] && inner()==1, "disabled upper mask does not block nested clip");
    groups[0]=&layers[6];
    check(nested_source() && inner()==-1, "misordered inner control cannot consume an alpha pass");
    setup(3,4);
    obj.flag = OBJECT_INFO::FLAG_GROUP_TARGET;
    obj.effect_layer = 0;
    obj.handle = groups[0] = &layers[0];
    auto dedicated = [&] {return mesh3d::flat_clip_source(&video, &layers[3], groups[0]);};
    check(!dedicated(), "ordinary source cannot claim explicit mask");
    layers[3].mask = true;
    check(dedicated(), "dedicated alpha source can reach A8 validation");
    layers[3].upper = true;
    check(!dedicated(), "chained explicit mask stays on host");
    layers[3].upper = false;
    layers[2] = {true,true};
    check(!dedicated(), "explicit mask below another mask stays on host");
    layers[2].hidden = true;
    check(dedicated(), "hidden upper mask does not affect explicit coverage");
    layers[0].mask = true;
    check(!dedicated(), "clipped group cannot supply separate A8 coverage");

    setup(6, 6);
    layers[0] = {true, true};
    layers[2] = layers[5] = {true};
    groups[0] = &layers[4];
    groups[1] = &layers[1];
    obj.flag = OBJECT_INFO::FLAG_GROUP_TARGET;
    check(needs_host_clip(&video), "mask above outer group");
    layers[0].mask = false;
    check(!needs_host_clip(&video), "plain nested groups");
    groups[0] = nullptr;
    check(needs_host_clip(&video), "missing group ancestor");
    obj.flag = OBJECT_INFO::FLAG_CAMERA_TARGET;
    camera_mode = CAMERA_MODE::EDIT_VIEW;
    camera = &layers[1];
    check(!needs_host_clip(&video), "plain camera");
    layers[0].mask = true;
    check(needs_host_clip(&video), "mask above camera");
    obj.flag = 0;
    camera_mode = CAMERA_MODE::ON;
    check(needs_host_clip(&video), "active camera reported by mode");
    camera = nullptr;
    check(needs_host_clip(&video), "unresolved camera");
    setup(3, 3);
    obj.effect_layer = 0;
    obj.handle = &layers[0];
    layers[3].upper = true;
    check(needs_host_clip(&video), "drawing handle differs from effect handle");
    setup(200, 65535);
    layers[199] = layers[201] = {true};
    check(!needs_host_clip(&video) && calls == 2, "dense scene stops at both neighbours");
    setup(160, 160);
    camera = &layers[80];
    obj.flag = OBJECT_INFO::FLAG_CAMERA_TARGET;
    layers[0] = {true};
    check(!needs_host_clip(&video) && calls == 160, "sparse camera reuses cleared gap");
    layers[81] = {true};
    layers[0].mask = true;
    check(needs_host_clip(&video), "remote mask above camera despite intervening media");
    layers[0].hidden = true;
    check(!needs_host_clip(&video), "hidden remote mask above camera");
    setup(80, 80);
    edit.info = nullptr;
    check(!needs_host_clip(&video) && calls == 88, "full upward search with unknown end");
    layers[0] = {true, true};
    check(needs_host_clip(&video), "remote mask without edit metadata");
    layers[80].mask = true;
    check(!mesh3d::flat_clip_source(&video, &layers[80], &layers[1]), "remote chained mask");
    layers[0].mask = false;
    check(mesh3d::flat_clip_source(&video, &layers[80], &layers[1]), "remote plain neighbour");
    edit.info = &info;
    setup(1, 81);
    obj.flag = OBJECT_INFO::FLAG_GROUP_TARGET;
    obj.effect_layer = 0;
    obj.handle = groups[0] = &layers[0];
    check(!grouped() && !child && calls == 81, "empty bounded tail beyond 64 layers");
    layers[81] = {true, false, true};
    check(!grouped() && child == &layers[81], "remote verified A8 consumer");
    check(needs_host_clip(&video), "remote consumer without verified A8 pass");
    edit.info = nullptr;
    check(!needs_host_clip(&video, &layers[1], groups[0], &camera_mode, &child, nullptr, true)
          && child == &layers[81], "sparse A8 consumer during export without scene metadata");
    layers[76] = {true};
    check(!needs_host_clip(&video, &layers[1], groups[0], &camera_mode, &child, nullptr, true)
          && !child, "nearer unclipped image blocks a distant A8 consumer");
    edit.info = &info;
    setup(0, 65535);
    layers[65535] = {true, false, true};
    check(needs_host_clip(&video) && calls == 65535, "consumer at last legal layer");
    setup(65535, 65535);
    edit.info = nullptr;
    check(!needs_host_clip(&video) && calls == 65535, "no lookahead past last layer");
    layers[0] = {true, true};
    check(needs_host_clip(&video), "mask at first legal layer");
    obj.layer = 65536;
    layers[65535].mask = true;
    check(needs_host_clip(&video) && !mesh3d::flat_clip_source(&video, &layers[65535], &layers[1]),
          "invalid layer always stays on host");
    edit.info = &info;
    setup(0, 0);
    edit.get_object_flag = nullptr;
    check(needs_host_clip(&video), "unavailable clip flags");
    std::printf("Layer clip routing: %d checks passed.\n", checks);
}

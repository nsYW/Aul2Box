// Standalone SDK callback tests. No editor, D3D device or project required.
#include <array>
#include <cstdio>
#include <cstdlib>
#include "../src/layer_clip.hpp"
#include "../src/layer_projected.hpp"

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

void batch_bounds() {
    using namespace DirectX;
    XMFLOAT4X4 view,projection;
    XMStoreFloat4x4(&projection,XMMatrixPerspectiveFovRH(1.f,16.f/9,.08f,250));
    std::array<VERTEX_COLOR,1536> vertices{};
    for (size_t i=0;i<vertices.size();++i) {
        vertices[i].x=float(int(i%17)-8)/4;
        vertices[i].y=float(int(i%13)-6)/4;
        vertices[i].z=float(int(i%11)-5)/5;
    }
    const mesh3d::ScriptBatch all{vertices.data(),unsigned(vertices.size()),0,true,true,false};
    for (int i=-4;i<=4;++i) {
        XMStoreFloat4x4(&view,XMMatrixRotationY(i*.24f)*XMMatrixTranslation(.6f,.25f,-8));
        auto a=mesh3d::script_bounds(all,view,projection,640,360);
        check(a.left>0 && a.right<640 && a.top>0 && a.bottom<360,"bounded batch stays inside viewport");
        for (size_t j=0;j<vertices.size();j+=3) {
            auto tri=all;
            tri.data=vertices.data()+j;
            tri.count=3;
            auto b=mesh3d::script_bounds(tri,view,projection,640,360);
            check(a.left<=b.left && a.right>=b.right && a.top<=b.top && a.bottom>=b.bottom,
                  "projected batch contains every projected face");
        }
    }
    vertices.back().z=12.f;
    auto bounds=mesh3d::script_bounds(all,view,projection,640,360);
    check(!bounds.left && !bounds.top && bounds.right==640 && bounds.bottom==360,"crossing eye plane stays conservative");
    XMStoreFloat4x4(&view,XMMatrixTranslation(0,0,-8));
    for (size_t i=0;i<vertices.size();++i) {
        const int face=int(i/3);
        vertices[i].x=(face%32-16)*.35f+(i%3==1 ? .28f : 0.f);
        vertices[i].y=(face/32-8)*.35f+(i%3==2 ? .28f : 0.f);
        vertices[i].z=(face%7)*.01f;
    }
    auto limit=[&](mesh3d::ScriptBatch b,UINT cap=640*360*16) {
        return mesh3d::sparse_script_limit(b,view,projection,640,360,4,cap);
    };
    const auto nodes=limit(all);
    check(nodes>0 && nodes<640*360*16,"sparse batch bounded without a count readback");
    check(limit(all,UINT(nodes))==nodes && !limit(all,UINT(nodes)-1),"exact sparse node budget");
    vertices.back().z=9.f;
    check(!limit(all),"near-plane crossing requires measured gather");
    for(size_t j=3;j<vertices.size();++j) vertices[j]=vertices[j%3];
    auto overlap=all;
    overlap.count=32*3;
    check(limit(overlap)>0,"32 overlapping triangles can use the local resolve");
    overlap.count+=3;
    check(!limit(overlap),"33 overlapping triangles require measured gather");
    overlap.triangles=false;
    overlap.count=16*4;
    check(limit(overlap)>0,"16 folded quads can use the local resolve");
    overlap.count+=4;
    check(!limit(overlap),"17 folded quads require measured gather");
}

void disjoint_batches() {
    using namespace DirectX;
    XMFLOAT4X4 view,projection;
    XMStoreFloat4x4(&view,XMMatrixTranslation(0,0,-8));
    XMStoreFloat4x4(&projection,XMMatrixPerspectiveFovRH(1.f,16.f/9,.08f,250));
    std::array<VERTEX_TEXTURE,512*4> points{};
    for (const unsigned stride : {3u,4u}) {
        for (size_t face=0;face<512;++face) {
            for (unsigned corner=0;corner<stride;++corner) {
                auto& p=points[face*stride+corner];
                p.x=(int(face%32)-16)*.30f+((corner==1 || corner==2) ? .18f : 0.f);
                p.y=(int(face/32)-8)*.30f+(corner>=2 ? .18f : 0.f);
                p.z=float(face%7)*.003f;
            }
        }
        mesh3d::ScriptBatch b{points.data(),0,0,false,stride==3,false};
        auto test=[&](UINT w=640,UINT h=360) {
            return mesh3d::disjoint_script_faces(b,view,projection,w,h);
        };
        for (UINT n : {2u,16u,17u,64u,65u,128u,129u,512u}) {
            b.count=n*stride;
            check(test() && test(3840,2160),"separated projections including mask word and size boundaries");
            auto* last=points.data()+(n-1)*stride;
            VERTEX_TEXTURE saved[4];
            std::copy_n(last,stride,saved);
            std::copy_n(points.data(),stride,last);
            check(!test() && !test(3840,2160),"overlap with final primitive requires depth sorting");
            std::copy_n(saved,stride,last);
            last[0].z=9.f;
            check(!test(),"face crossing the eye plane requires depth sorting");
            std::copy_n(saved,stride,last);
            if (stride==4) {
                std::swap(last[0],last[1]);
                check(!test(),"folded last quad requires depth sorting");
                std::copy_n(saved,stride,last);
            }
        }
        b.count--;
        check(!test(),"partial last face rejected");
    }
}
} // namespace

int main() {
    batch_bounds();
    disjoint_batches();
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
    setup(19,19);
    obj.flag=OBJECT_INFO::FLAG_GROUP_TARGET;
    obj.effect_layer=0;
    obj.handle=&layers[0];
    for (int i=0;i<18;++i) groups[i]=&layers[17-i];
    auto deep=[&] {return needs_host_clip(&video,&layers[19],&layers[0],&camera_mode,&child,nullptr,false,true);};
    check(!deep() && mesh3d::inner_clip_groups(&video,&layers[0],19)==17,"17 inner controls before bridge");
    groups[16]=groups[15];
    check(deep() && mesh3d::inner_clip_groups(&video,&layers[0],19)<0,"duplicate deep ancestor");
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

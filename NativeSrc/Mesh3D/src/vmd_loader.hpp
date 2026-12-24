#pragma once

#include "scene_types.hpp"

namespace mesh3d {

struct VmdBoneKey {
    uint32_t frame   = 0;
    float    pos[3]  = { 0.0f, 0.0f, 0.0f };       // Already converted to right-handed (+X, +Y, -Z)
    float    rot[4]  = { 0.0f, 0.0f, 0.0f, 1.0f }; // Already converted to right-handed (-qx, -qy, +qz, +qw)
    // Cubic Bezier control points normalized to [0, 1]: [channel 0..3 = X,Y,Z,R][x1,y1,x2,y2]
    float    bez[4][4] = {
        { 0.157f, 0.157f, 0.843f, 0.843f },
        { 0.157f, 0.157f, 0.843f, 0.843f },
        { 0.157f, 0.157f, 0.843f, 0.843f },
        { 0.157f, 0.157f, 0.843f, 0.843f },
    };
};

struct VmdMorphKey {
    uint32_t frame  = 0;
    float    weight = 0.0f;
};

struct VmdMotionData {
    std::wstring model_name;
    std::unordered_map<std::wstring, std::vector<VmdBoneKey>>  bone_tracks;
    std::unordered_map<std::wstring, std::vector<VmdMorphKey>> morph_tracks;
    uint32_t max_frame = 0;
    bool     valid     = false;
};

// Parse MikuMikuDance Vocaloid Motion Data (.vmd v1/v2) bone & morph keyframes
bool load_vmd_motion(const std::wstring& path, VmdMotionData& out);

// Evaluate exact VMD cubic Bezier curve B_y(B_x^-1(x))
float eval_vmd_bezier(float x, float x1, float y1, float x2, float y2) noexcept;

// Evaluate VMD bone tracks at `time_sec` (30 fps) onto `pose` nodes matched by bone name
void apply_vmd_bone_pose(const VmdMotionData& vmd, float time_sec, std::vector<SkeletonNode>& pose);

// Evaluate VMD morph tracks at `time_sec` (30 fps) into weights array matching `targets`
void evaluate_vmd_morph_weights(
    const VmdMotionData& vmd,
    float time_sec,
    const std::vector<MorphTarget>& targets,
    std::vector<float>& out_weights);

} // namespace mesh3d

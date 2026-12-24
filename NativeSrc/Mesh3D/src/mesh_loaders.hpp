#pragma once

#include "scene_types.hpp"
#include "vmd_loader.hpp"

namespace mesh3d {

bool build_procedural_mesh(ProceduralMeshType type, CpuModelData& out);

bool load_model_from_file(const std::wstring& path, CpuModelData& out);

void finalize_model_geometry(CpuModelData& model, bool compute_normals_if_missing, bool compute_tangents_if_missing);

void evaluate_dual_quats(
    const SkeletonData& skel,
    float anim_time,
    int anim_clip,
    float dq_twist_deg,
    DualQuatPalette& out_palette,
    const VmdMotionData* vmd = nullptr);

void evaluate_morph_weights(
    const SkeletonData& skel,
    const std::vector<MorphTarget>& targets,
    const VmdMotionData* vmd,
    float anim_time,
    int anim_clip,
    int manual_index,
    float manual_weight,
    std::vector<float>& out_weights);

MeshInfoSummary summarize_model(const CpuModelData& model);

} // namespace mesh3d

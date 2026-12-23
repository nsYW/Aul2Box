#pragma once

#include "scene_types.hpp"

namespace mesh3d {

bool build_procedural_mesh(ProceduralMeshType type, CpuModelData& out);

bool load_model_from_file(const std::wstring& path, CpuModelData& out);

void finalize_model_geometry(CpuModelData& model, bool compute_normals_if_missing, bool compute_tangents_if_missing);

void evaluate_dual_quats(
    const SkeletonData& skel,
    float anim_time,
    int anim_clip,
    float dq_twist_deg,
    DualQuatPalette& out_palette);

MeshInfoSummary summarize_model(const CpuModelData& model);

}

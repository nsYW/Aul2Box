#pragma once

#include "vector_types.hpp"

namespace textvec {

struct Polyline2D {
    std::vector<Vec2> pts;
    bool              closed = false;
};

Polyline2D flatten_contour(const PathSubContour& c, const Mat2D& xform, float flat_tol_px = 0.35f);

std::vector<Polyline2D> apply_path_offset(const std::vector<Polyline2D>& polys, float offset_px);
std::vector<Polyline2D> apply_path_wiggle(const std::vector<Polyline2D>& polys, float amp_px, float freq, float phase);
std::vector<Polyline2D> apply_trim_paths(const std::vector<Polyline2D>& polys, float trim_start_pct, float trim_end_pct, float trim_offset_pct, bool individual = false);
std::vector<Polyline2D> apply_dash_pattern(const std::vector<Polyline2D>& polys, const std::vector<float>& dashes, float dash_offset);

// O(N log N) Earcut Polygon Triangulation with Hole Bridging (Even-Odd & Non-Zero)
void triangulate_polygons_earcut(
    const std::vector<Polyline2D>& contours,
    FillRule                       fill_rule,
    std::vector<Vec2>&             out_verts,
    std::vector<uint32_t>&         out_indices);

void expand_stroke_polylines(
    const std::vector<Polyline2D>& polys,
    float                          stroke_width,
    LineCap                        cap,
    LineJoin                       join,
    float                          miter_limit,
    std::vector<Vec2>&             out_verts,
    std::vector<uint32_t>&         out_indices);

void tessellate_vector_scene(
    const VectorScene&        scene,
    int                       canvas_w,
    int                       canvas_h,
    const PathModifierParams& mods,
    float                     pos_x,
    float                     pos_y,
    float                     scale,
    float                     rotate_deg,
    float                     hdr_boost,
    float                     global_opacity,
    TessellatedMesh2D&        out_mesh);

void build_preset_scene(int preset, float time_sec, VectorScene& out_scene);
void build_parametric_shape_scene(const ShapeLayerRequest& req, float time_sec, VectorScene& out_scene);

}

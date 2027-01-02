#include "gpu_renderer.hpp"

namespace mesh3d {
using namespace DirectX;

void skin_vertex(const Vertex3D& v, const DualQuatPalette& palette, XMVECTOR& pos, XMVECTOR& normal) {
    if (!palette.active_bones) return;
    XMVECTOR real = XMVectorZero(), dual = XMVectorZero();
    const auto& first = palette.bones[std::min<uint32_t>(v.joints[0], kMaxBones - 1)];
    const auto ref = XMLoadFloat4(&first.real_q);
    for (unsigned i = 0; i < 4; ++i) {
        if (!v.weights[i]) continue;
        const auto& bone = palette.bones[std::min<uint32_t>(v.joints[i], kMaxBones - 1)];
        const auto q = XMLoadFloat4(&bone.real_q);
        const float w = static_cast<float>(v.weights[i]) * (XMVectorGetX(XMVector4Dot(ref,q)) < 0 ? -1.f : 1.f);
        real += q*w;
        dual += XMLoadFloat4(&bone.dual_q)*w;
    }
    const float len = XMVectorGetX(XMVector4Length(real));
    if (!(len > 1e-6f)) return;
    real /= len;
    dual /= len;
    dual -= real * XMVector4Dot(real, dual);
    const auto offset = XMQuaternionMultiply(XMQuaternionConjugate(real), dual) * 2.f;
    pos = XMVector3Rotate(pos, real) + offset;
    normal = XMVector3Rotate(normal, real);
}

namespace {
XMVECTOR channel(const float* rgb) {
    return XMVectorSet(rgb[0],rgb[1],rgb[2],1.f);
}

XMVECTOR texel(const CpuModelData& model, const CpuMaterialData& mat, const Vertex3D& v) {
    if (mat.albedo_tex < 0 || size_t(mat.albedo_tex) >= model.textures.size()) return XMVectorSplatOne();
    const auto& tex = model.textures[mat.albedo_tex];
    if (!tex.width || !tex.height || !std::isfinite(v.uv[0]) || !std::isfinite(v.uv[1])) return XMVectorSplatOne();
    const auto coord = [](float uv, uint32_t dim) {
        return std::min(dim-1, uint32_t((uv-std::floor(uv))*float(dim)));
    };
    const auto offset = 4*(size_t(coord(v.uv[1],tex.height))*tex.width + coord(v.uv[0],tex.width));
    if (offset+3 >= tex.rgba8.size()) return XMVectorSplatOne();
    const auto* c = tex.rgba8.data()+offset;
    auto t = XMVectorSet(c[0],c[1],c[2],c[3])/255.f;
    return tex.srgb ? XMColorSRGBToRGB(t) : t;
}
}

void GpuRenderer::HostMesh::append(const CpuModelData& model, const std::vector<Vertex3D>& points,
        const DualQuatPalette& palette, const RenderRequest& req, const XMMATRIX& world, bool ground) {
    // Limit transient expansion of indexed meshes. Oversized geometry retains the PBR path.
    constexpr size_t max_indices = (128u << 20) / sizeof(VERTEX_COLOR_NORM);
    if (model.indices.size() > max_indices - vertices.size() || points.empty()) {
        vertices.clear();
        return;
    }
    const float scale = clamp_f(req.au2_cam_scale,16,4096);
    const auto host = world * XMMatrixScaling(scale,-scale,-scale);
    const auto basis = XMMatrixScaling(1,-1,-1);
    const float az = req.key_azim_deg*0.01745329252f, el = req.key_elev_deg*0.01745329252f;
    const auto light = XMVectorSet(cosf(az)*cosf(el),sinf(el),sinf(az)*cosf(el),0);
    const auto eye = channel(req.cam_pos);
    const float exposure = exp2f(clamp_f(req.exposure_ev,-8,8));
    vertices.reserve(vertices.size()+model.indices.size());
    const CpuMaterialData fallback{};
    for (const auto& part : model.submeshes) {
        const size_t end = size_t(part.index_offset)+part.index_count;
        if (end>model.indices.size() || part.index_count%3 ||
            size_t(part.index_count) > max_indices - vertices.size()) { vertices.clear(); return; }
        const auto& mat = size_t(part.material_index)<model.materials.size()?model.materials[part.material_index]:fallback;
        const bool custom = !ground && req.override_material;
        const float rough = clamp_f(custom?req.roughness:mat.roughness,0.05f,1.f);
        const float metal = clamp_f(custom?req.metallic:mat.metallic,0.f,1.f);
        const auto tint = channel(custom?req.albedo_rgb:mat.base_color);
        const float opacity = custom?req.opacity:mat.base_color[3];
        auto safe_norm = [](XMVECTOR v, XMVECTOR fallback_v) {
            const float l2 = XMVectorGetX(XMVector3LengthSq(v));
            return (l2 > 1e-12f && std::isfinite(l2)) ? XMVector3Normalize(v) : fallback_v;
        };
        for (size_t i=part.index_offset; i<end; ++i) {
            const auto index = model.indices[i];
            if (index>=points.size()) { vertices.clear(); return; }
            const auto& v=points[index];
            auto pos=channel(v.pos), normal=channel(v.normal);
            skin_vertex(v,palette,pos,normal);
            const auto n=safe_norm(XMVector3TransformNormal(normal,world), XMVectorSet(0,1,0,0));
            const auto view=safe_norm(eye-XMVector3TransformCoord(pos,world), XMVectorSet(0,0,1,0));
            auto ndot=[&](XMVECTOR b) { return clamp_f(XMVectorGetX(XMVector3Dot(n,b)),0,1); };
            const float lambert=ndot(light);
            const float spec=powf(ndot(safe_norm(light+view, n)),std::min(128.f,2.f/(rough*rough)));
            const float rim=powf(1.f-ndot(view),3.f)*req.rim_intensity;
            const auto c=v.color_rgba8;
            const auto albedo=tint*texel(model,mat,v)*XMVectorSet(float(c&255),float((c>>8)&255),float((c>>16)&255),float(c>>24))/255.f;
            const auto lit=albedo*(0.24f*req.ibl_intensity)+channel(req.key_rgb)*(req.key_intensity*0.32f)*
                (albedo*(lambert*(1.f-0.65f*metal))+XMVectorLerp(XMVectorReplicate(0.04f),albedo,metal)*spec)
                +channel(req.rim_rgb)*(0.18f*rim)+channel(mat.emissive)*req.emissive_boost;
            const float a=clamp_f(opacity*XMVectorGetW(albedo),0,1);
            XMFLOAT3 xyz,nrm,rgb;
            XMStoreFloat3(&xyz,XMVector3TransformCoord(pos,host));
            XMStoreFloat3(&nrm,XMVector3TransformNormal(n,basis));
            XMStoreFloat3(&rgb,XMVectorSaturate(lit*exposure)*a);
            if (!std::isfinite(xyz.x+xyz.y+xyz.z+nrm.x+nrm.y+nrm.z+rgb.x+rgb.y+rgb.z+a)) {
                vertices.clear(); return;
            }
            vertices.push_back({xyz.x,xyz.y,xyz.z,rgb.x,rgb.y,rgb.z,a,nrm.x,nrm.y,nrm.z});
        }
    }
}
// Submit far faces first. Keep the coordinates local so the host applies
// the group transform exactly once, even in the camera editor.
void GpuRenderer::HostMesh::sort_faces(const RenderRequest& req) {
    if (vertices.size() <= 3) return;
    auto dir = channel(req.cam_target) - channel(req.cam_pos);
    if (req.has_group_matrix)
        dir = XMVector3TransformNormal(dir, XMMatrixTranspose(XMLoadFloat4x4(&req.group_matrix)));
    XMFLOAT3 d;
    XMStoreFloat3(&d, dir);
    struct Face { float depth; uint32_t source; };
    std::vector<Face> order;
    order.reserve(vertices.size()/3);
    for (size_t i=0; i<vertices.size(); i+=3) {
        const auto& a=vertices[i];
        const auto& b=vertices[i+1];
        const auto& c=vertices[i+2];
        const float depth=d.x*(a.x+b.x+c.x)-d.y*(a.y+b.y+c.y)-d.z*(a.z+b.z+c.z);
        if (!std::isfinite(depth)) return;
        order.push_back({depth, static_cast<uint32_t>(i/3)});
    }
    std::sort(order.begin(), order.end(), [](Face a, Face b) {
        return a.depth==b.depth ? a.source<b.source : a.depth>b.depth;
    });
    // Apply the permutation in place instead of duplicating the vertex buffer.
    for (uint32_t start=0; start<order.size(); ++start) {
        if (order[start].source==start) continue;
        VERTEX_COLOR_NORM saved[3];
        std::copy_n(vertices.data()+start*3, 3, saved);
        uint32_t dst=start;
        while (order[dst].source!=start) {
            const auto src=order[dst].source;
            std::copy_n(vertices.data()+src*3, 3, vertices.data()+dst*3);
            order[dst].source=dst;
            dst=src;
        }
        std::copy_n(saved, 3, vertices.data()+dst*3);
        order[dst].source=dst;
    }
}
} // namespace mesh3d

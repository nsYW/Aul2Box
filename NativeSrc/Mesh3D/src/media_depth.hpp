#pragma once

#include "scene_types.hpp"
#include <tuple>

namespace mesh3d {

// Camera callbacks arrive in centre-depth order, which can reverse during
// an orbit. For an exact depth tie use the timeline layer, then submission
// order within that layer. Direct gathers reserve contiguous node ranges.
// Only a draw inserted between previous layers needs a GPU lookup table.
struct MediaOrder {
    static constexpr unsigned capacity=1024;
    // Two intersecting planes can quantize to exactly the same FP32
    // depth at one pixel. Break this tie by geometry first: reordering
    // the timeline must not change the image along an intersection.
    struct Key {
        DirectX::XMFLOAT4 plane{};
        int layer=0;
        auto value() const noexcept {
            return std::tie(plane.x,plane.y,plane.z,plane.w,layer);
        }
    };
    struct Range { unsigned end; Key key; };
    Range ranges[capacity]{};
    unsigned count=0;
    Key lowest{},highest{};

    void add(unsigned end,Key key) noexcept {
        if (count && ranges[count-1].key.value()==key.value()) {
            ranges[count-1].end=end;
            return;
        }
        if (count>=capacity) {
            ranges[capacity-1].end=end;
            return;
        }
        if (!count || key.value()<lowest.value()) lowest=key;
        if (!count || key.value()>highest.value()) highest=key;
        ranges[count++]={end,key};
    }
    unsigned first_sibling(Key key) const noexcept {
        if (!count || ranges[count-1].key.value()!=key.value()) return 0;
        return count>1 ? ranges[count-2].end+1 : 1;
    }
    unsigned mode(Key key) const noexcept {
        if (!count || key.value()>=highest.value()) return 0;
        if (key.value()<lowest.value()) return 1;
        return count;
    }
    void encode(unsigned* dst,Key key) const noexcept {
        // Node buffers are limited by D3D11 ByteWidth (24 bytes/node).
        for (unsigned i=0;i<count;++i)
            dst[i]=ranges[i].end | (ranges[i].key.value()<=key.value() ? 0x80000000u : 0u);
    }
};

// n.world = h. Build this before moving the image inside its supporting
// plane. Using the rasterized corners here would tie the depth to the UV
// diagonal and to 1/256-pixel coverage rounding.
inline DirectX::XMFLOAT4 media_support(const OBJECT_IMAGE_PARAM& p,
        const ScriptBatch* batch,DirectX::FXMMATRIX group,float unit) {
    using namespace DirectX;
    float z=0;
    if (batch) {
        if (!batch->data || !batch->count) return {};
        auto at=[&](unsigned i) {
            return batch->color ? static_cast<const VERTEX_COLOR*>(batch->data)[i].z :
                                  static_cast<const VERTEX_TEXTURE*>(batch->data)[i].z;
        };
        z=at(0);
        for (unsigned i=1;i<batch->count;++i) if (at(i)!=z) return {};
    }
    if (!(unit>0) || !std::isfinite(z)) return {};
    // The local Z axis is reversed. Rotating in the XY plane, translating
    // a pivot in it, and changing either in-plane scale do not move it.
    const float scale=unit/256.f;
    const float local=((p.cz-z)/unit)*p.sz;
    auto pose=XMMatrixTranslation(0,0,local);
    constexpr float rad=0.01745329252f;
    if (p.ry) pose*=XMMatrixRotationY(-p.ry*rad);
    if (p.rx) pose*=XMMatrixRotationX(-p.rx*rad);
    const bool tilt=p.rx || p.ry;
    pose*=XMMatrixTranslation(tilt ? p.x/unit : 0,tilt ? -p.y/unit : 0,-p.z/unit);
    pose*=group;
    if (scale!=1.f) pose*=XMMatrixScaling(scale,scale,scale);
    XMFLOAT4X4 m;
    XMStoreFloat4x4(&m,pose);
    if (m._14 || m._24 || m._34 || m._44!=1.f) return {};
    if (!m._13 && !m._23) return {0,0,1,m._43};
    // Use the cross product, not the third column. A nonuniformly scaled
    // parent can shear the two in-plane directions.
    const double x=double(m._12)*m._23-double(m._13)*m._22;
    const double y=double(m._13)*m._21-double(m._11)*m._23;
    const double w=double(m._11)*m._22-double(m._12)*m._21;
    const double len=std::sqrt(x*x+y*y+w*w);
    if (!(len>0) || !std::isfinite(len)) return {};
    return {float(x/len),float(y/len),float(w/len),float((x*m._41+y*m._42+w*m._43)/len)};
}

// For a pixel P and camera-space depth Z, intersect its view ray with
// n.world=h. All gathers evaluate Z = eq.w / dot(eq.xyz, float3(P,1)).
// No depth tolerance or offset is applied to a genuinely different plane.
template<class Basis>
inline DirectX::XMFLOAT4 media_equation(const DirectX::XMFLOAT4& n,
        const Basis& v,const DirectX::XMFLOAT4X4& projection,float width,float height) {
    if ((!n.x && !n.y && !n.z) || !(width>0 && height>0 &&
        projection._11>0 && projection._22>0)) return {};
    auto component=[&](int i) {
        return v[i][0]*n.x+v[i][1]*n.y+v[i][2]*n.z;
    };
    const float x=component(0), y=component(1), z=component(2);
    const float h=n.w+x*v[0][3]+y*v[1][3]+z*v[2][3];
    const float a=x/projection._11,b=y/projection._22;
    if (!std::isfinite(h) || !h || !std::isfinite(a) || !std::isfinite(b)) return {};
    return {-2*a/width,2*b/height,z+a-b,h};
}

} // namespace mesh3d

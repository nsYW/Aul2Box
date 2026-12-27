#pragma once

#include "scene_types.hpp"

namespace mesh3d {

// The free camera is independent of camera controls on the timeline. Keep its
// orbit centre in scene space, before model scaling, roll or projection.
struct EditorOrbit {
    DirectX::XMFLOAT3 eye{}, back{}, centre{};
    double radius=0;
    bool observed=false, from_project=false;

    void seed(const float (&v)[6]) noexcept {
        const DirectX::XMFLOAT3 p{v[0]/256,-v[1]/256,-v[2]/256};
        const DirectX::XMFLOAT3 t{v[3]/256,-v[4]/256,-v[5]/256};
        const double r=std::hypot(double(p.x)-t.x,double(p.y)-t.y,double(p.z)-t.z);
        if (!(r>0) || !std::isfinite(r)) return;
        eye=p;
        centre=t;
        radius=r;
        back={float((p.x-t.x)/r),float((p.y-t.y)/r),float((p.z-t.z)/r)};
        observed=from_project=true;
    }

    void observe(const EditorView& view) noexcept {
        using namespace DirectX;
        const auto& a=view.matrix;
        const XMFLOAT3 axis{a._13,a._23,a._33};
        const auto e=XMLoadFloat3(&view.eye), z=XMLoadFloat3(&axis);
        const auto delta=e-XMLoadFloat3(&eye);
        const auto turn=z-XMLoadFloat3(&back);
        const auto dot=[](FXMVECTOR u,FXMVECTOR v) { return XMVectorGetX(XMVector3Dot(u,v)); };
        const auto near_zero=[](FXMVECTOR v) { return XMVector3NearEqual(v,XMVectorZero(),XMVectorReplicate(4.e-6f)); };
        if (observed && near_zero(turn) && near_zero(delta)) return;
        from_project=false;

        if (observed && dot(turn,turn)>1.e-6f) {
            // A pure orbit satisfies deltaEye = radius * deltaAxis. Reject
            // translation and preserve the exact saved radius within noise.
            const float r=dot(delta,turn)/dot(turn,turn);
            if (r>0 && near_zero(delta-r*turn) && !near_zero(delta-float(radius)*turn)) radius=r;
        }
        if (radius>0) {
            const auto gap=e-XMLoadFloat3(&centre);
            const float axial=dot(gap,z);
            if (axial>0 && near_zero(gap-axial*z)) {
                if (!near_zero(gap-float(radius)*z)) radius=axial; // dolly
            } else {
                XMStoreFloat3(&centre,e-float(radius)*z); // pan
                // Undo cancellation of eye - radius*axis at a representable
                // track position. Preserve sub-grid pans beyond probe noise.
                const auto snap=[](float x) {
                    const float rounded=float(std::round(double(x)*25600.)/25600.);
                    return std::abs(rounded-x)<1.e-6f ? rounded : x;
                };
                centre={snap(centre.x),snap(centre.y),snap(centre.z)};
            }
        }
        eye=view.eye;
        back=axis;
        observed=true;
    }

    bool pole(float y,float sign,DirectX::XMFLOAT3& pos) const noexcept {
        if (!observed) return false;
        if (radius>0) {
            // W measures height directly. Never reconstruct it from a
            // fitted radius, which can drift after a dolly.
            if (from_project && std::abs(eye.y-y)<4.e-6f) y=eye.y;
            pos={centre.x,y,centre.z};
        } else {
            // Starting without a saved view, solve y = centre.y - sign*r
            // from the previous ray. At grazing incidence keep the last
            // measured horizontal position instead of dividing by noise.
            const double dy=double(back.y)+sign;
            const double r=std::abs(dy)>1.e-4 ? (eye.y-y)/dy : 0;
            pos={float(eye.x-back.x*(std::max)(0.,r)),y,float(eye.z-back.z*(std::max)(0.,r))};
        }
        return std::isfinite(pos.x) && std::isfinite(pos.z);
    }
};

} // namespace mesh3d

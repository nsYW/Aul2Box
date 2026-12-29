#pragma once

#include "common_mesh3d.hpp"

namespace mesh3d {
namespace camera {
using namespace DirectX;

// A positive AviUtl2 tilt turns the camera, not the world. Rotate the complete
// view (including its translation) so that roll stays centred on the lens.
inline XMMATRIX roll(FXMMATRIX view, float degrees) noexcept {
    if (degrees==0 || !std::isfinite(degrees)) return view;
    const double angle=std::remainder(double(degrees),360.);
    if (angle==0) return view;
    const double rad=angle*0.01745329251994329577;
    const float c=std::abs(angle)==90 ? 0.f : float(std::cos(rad));
    const float s=std::abs(angle)==180 ? 0.f : float(std::sin(rad));
    return view * XMMATRIX(c,-s,0,0, s,c,0,0, 0,0,1,0, 0,0,0,1);
}

// The horizontal component still encodes yaw when the normalized Y has
// rounded to +/-1. Only a truly vertical ray has no defined azimuth.
inline XMMATRIX look_at(FXMVECTOR eye, FXMVECTOR target) noexcept {
    auto dir=target-eye;
    const float dx=XMVectorGetX(dir), dz=XMVectorGetZ(dir);
    if (dx==0 && dz==0) {
        const float dy=XMVectorGetY(dir);
        if (dy==0) return XMMatrixLookToRH(eye,XMVectorSet(0,0,-1,0),XMVectorSet(0,1,0,0));
        return XMMatrixLookToRH(eye,dir,XMVectorSet(0,0,dy<0 ? -1.f : 1.f,0));
    }
    return XMMatrixLookToRH(eye,dir,XMVectorSet(0,1,0,0));
}
// Camera axes are columns of the view matrix. Yaw and pitch depend
// only on the optical axis, which remains defined in rolled edit views.
inline bool billboard(XMMATRIX& world, FXMMATRIX view, CXMMATRIX group, unsigned mode) noexcept {
    auto axes=XMMatrixTranspose(view);
    if (mode<3) {
        auto direction=XMVectorSetW(XMVectorNegate(axes.r[2]),0);
        if (mode==1) direction=XMVectorSetY(direction,0);
        axes=XMMatrixTranspose(look_at(XMVectorZero(),direction));
    }
    for (unsigned i=0;i<3;++i)
        axes.r[i]=XMVectorSetW(axes.r[i],0);
    axes.r[3]=XMVectorSet(0,0,0,1);
    // The host extracts its quaternion directly from the group basis.
    // Removing scale before conversion changes scaled, rotated groups.
    const auto rotation=XMMatrixRotationQuaternion(XMQuaternionRotationMatrix(group));
    world=axes*XMMatrixTranspose(rotation)*world;
    return !XMMatrixIsNaN(world) && !XMMatrixIsInfinite(world);
}

} // namespace camera
} // namespace mesh3d

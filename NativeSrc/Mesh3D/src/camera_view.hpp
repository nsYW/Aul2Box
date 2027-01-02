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

// cam2 may rotate the up vector independently of the tilt track. Express
// that basis as a roll relative to our canonical look-at, once, so that
// GPU meshes, particle batches and texture planes keep the same axes.
inline float host_roll(const float* pixels, float tilt, float ux, float uy, float uz) noexcept {
    if (ux==0 && uz==0 && uy<=0) return tilt;
    const auto eye=XMVectorSet(pixels[0],pixels[1],pixels[2],1);
    const auto target=XMVectorSet(pixels[3],pixels[4],pixels[5],1);
    const auto up=XMVectorSet(ux,-uy,-uz,0);
    const auto local=XMVector3TransformNormal(up,look_at(eye,target));
    const float x=XMVectorGetX(local),y=XMVectorGetY(local);
    if (!std::isfinite(x) || !std::isfinite(y) || x*x+y*y<1e-12f) return tilt;
    return tilt-XMConvertToDegrees(std::atan2(x,y));
}
// Use the same basis in the single-draw and sorted camera paths. Rounding
// before the translation dot products can erase a subpixel texture offset.
inline XMMATRIX texture_view(const float* eye,const float* aim,float tilt) noexcept {
    const double x=eye[0],y=eye[1],z=eye[2];
    const double dx=x-aim[0],dy=y-aim[1],dz=z-aim[2];
    const double side=std::hypot(dx,dz),len=std::hypot(side,dy);
    if (!(side>0 && len>0))
        return roll(look_at(XMVectorSet(eye[0],eye[1],eye[2],1),XMVectorSet(aim[0],aim[1],aim[2],1)),tilt);
    const double a=dz/side,b=-dx/side;
    const double c=b*dy/len,d=side/len,e=-a*dy/len;
    return roll(XMMATRIX(float(a),float(c),float(dx/len),0,
                         0,float(d),float(dy/len),0,
                         float(b),float(e),float(dz/len),0,
                         -float(x*a+z*b),-float(x*c+y*d+z*e),-float((x*dx+y*dy+z*dz)/len),1),tilt);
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

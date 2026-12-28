#pragma once

#include "common_mesh3d.hpp"
#include <cstring>
#include <numeric>

namespace mesh3d {

// Matches Rectangle c5..c11. Coefficients use the scissor origin to keep
// both the integer edge tests and floating point UVs local to this card.
struct ProjectedPlane {
    DirectX::XMINT4 edges[4];
    DirectX::XMFLOAT4 u,v,z;
};
static_assert(sizeof(ProjectedPlane)==112);

template<class View, class Request>
inline bool project_plane(ProjectedPlane& out,const DirectX::XMFLOAT4X4& m,
        const DirectX::XMFLOAT4X4& p,float width,float height,float sw,float sh,
        const D3D11_RECT& clip,const View& camera,const Request& req) {
    using namespace DirectX;
    if (!(width>0 && height>0 && sw>0 && sh>0 && p._11>0 && p._22>0) ||
        m._14 || m._24 || m._44!=1 || p._31 || p._32 || p._34!=-1 ||
        clip.left>=clip.right || clip.top>=clip.bottom) return false;
    const auto view=XMLoadFloat4x4(&m),proj=XMLoadFloat4x4(&p);
    struct Point { int x,y; } q[4];
    for (int i=0;i<4;++i) {
        auto corner=XMVectorSet((i==1 || i==2 ? .5f : -.5f)*width,
                                (i<2 ? -.5f : .5f)*height,0,1);
        XMFLOAT4 v;
        XMStoreFloat4(&v,XMVector4Transform(XMVector4Transform(corner,view),proj));
        // Hardware handles partial quads, near clipping and degenerate geometry.
        if (!(v.w>.081f && v.w<249.9f && std::abs(v.x)<=v.w && std::abs(v.y)<=v.w))
            return false;
        q[i]={int(std::nearbyint((1+v.x/v.w)*128.f*sw))-clip.left*256,
              int(std::nearbyint((1-v.y/v.w)*128.f*sh))-clip.top*256};
    }
    int sign=0;
    const int64_t w=clip.right-clip.left,h=clip.bottom-clip.top;
    for (int i=0;i<4;++i) {
        const auto a=q[i],b=q[(i+1)&3],c=q[(i+2)&3];
        int x=a.y-b.y,y=b.x-a.x;
        const int64_t cross=int64_t(x)*(c.x-a.x)+int64_t(y)*(c.y-a.y);
        if (i==0) sign=cross<0 ? -1 : 1;
        if (cross*sign<65536) return false;
        x*=sign;
        y*=sign;
        // Vertices snap to 1/256 pixels. D3D sample positions are on a
        // 1/16 lattice, so floor the constant once after the top-left bias.
        const bool inclusive=x>0 || (x==0 && y>0);
        auto store_edge=[&]() {
            const int64_t bias=(int64_t(x)*(128-a.x)+int64_t(y)*(128-a.y)-(inclusive?0:1))>>4;
            const int radius=8*(std::abs(x)+std::abs(y));
            const int64_t dx=16*(w-1)*x,dy=16*(h-1)*y;
            const int64_t lo=(dx<0 ? dx : 0)+(dy<0 ? dy : 0);
            const int64_t hi=(dx>0 ? dx : 0)+(dy>0 ? dy : 0);
            if (lo<INT32_MIN || hi>INT32_MAX || bias+lo-radius<INT32_MIN || bias+hi+radius>INT32_MAX)
                return false;
            out.edges[i]={x,y,int(bias),radius};
            return true;
        };
        if (!store_edge()) {
            // Divide only by an exact common factor. This keeps long
            // parallel edges representable without moving any sample.
            const int divisor=std::gcd(x,y);
            if (divisor<=1) return false;
            x/=divisor;
            y/=divisor;
            if (!store_edge()) return false;
        }
    }
    // Solve T + u*X + v*Y = z*ray. All three linear forms share the
    // same denominator, independent of the triangle containing the pixel.
    struct Vec { double x,y,z; };
    const Vec x{m._11,m._12,m._13},y{m._21,m._22,m._23},t{m._41,m._42,m._43};
    auto cross=[](Vec a,Vec b) {
        return Vec{a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};
    };
    const Vec n=cross(x,y);
    const double d=n.x*t.x+n.y*t.y+n.z*t.z;
    if (!std::isfinite(d) || std::abs(d)<1e-15) return false;
    auto linear=[&](Vec v,double scale) {
        const double a=-2*v.x/(sw*double(p._11)),b=2*v.y/(sh*double(p._22));
        return XMFLOAT4{float(a*scale),float(b*scale),
                        float((v.z+a*(clip.left-.5*sw)+b*(clip.top-.5*sh))*scale),0};
    };
    out.u=linear(cross(y,t),1/(width*d));
    out.v=linear(cross(t,x),1/(height*d));
    out.z=linear(n,1/d);
    // Preserve the common world Z plane used by the hardware gather.
    // For a rolled screen-aligned card, retain the exact translation
    // used by readRectangle instead of round-tripping it through 1/z.
    float offset=1.f;
    if (!m._13 && !m._23) {
        out.z.w=m._43;
    } else if (!req.group_matrix._13 && !req.group_matrix._23) {
        const auto& v=camera.basis;
        const float dist=req.group_matrix._43+v[0][2]*v[0][3]+v[1][2]*v[1][3]+v[2][2]*v[2][3];
        const float a=v[0][2]/p._11,b=v[1][2]/p._22;
        if (std::isfinite(dist) && dist && (a || b)) {
            out.u.w=-2*a/sw;
            out.v.w=2*b/sh;
            out.z.w=dist;
            offset=v[2][2]+a-b;
        }
    }
    // The shader recomputes the first edge radius to make room for
    // the canonical Z equation's fourth coefficient.
    std::memcpy(&out.edges[0].w,&offset,sizeof(offset));
    return true;
}
} // namespace mesh3d

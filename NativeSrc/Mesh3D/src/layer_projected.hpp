#pragma once

#include "common_mesh3d.hpp"
#include "media_depth.hpp"
#include <array>
#include <cstring>
#include <numeric>

namespace mesh3d {

// Script vertices may lie outside the source texture. Use their projected
// hull, padded for viewport and raster-grid rounding. A near-plane crossing
// or an ill-conditioned transform requires the full destination.
template<class Batch>
D3D11_RECT script_bounds(const Batch& batch,const DirectX::XMFLOAT4X4& view,
        const DirectX::XMFLOAT4X4& proj,UINT width,UINT height) {
    using namespace DirectX;
    const LONG w=LONG(width),h=LONG(height);
    const D3D11_RECT full{0,0,w,h};
    if (!batch.data || !batch.count || batch.count>512) return full;
    const auto m=XMLoadFloat4x4(&view),p=XMLoadFloat4x4(&proj);
    D3D11_RECT b{w,h,0,0};
    auto project=[&](const auto* v) {
        for (unsigned i=0;i<batch.count;i++) {
            const auto& u=v[i];
            if (std::abs(u.x)>1.e6f || std::abs(u.y)>1.e6f || std::abs(u.z)>1.e6f) return full;
            XMFLOAT4 q;
            const auto pt=XMVectorSet(u.x,u.y,u.z,1);
            XMStoreFloat4(&q,XMVector4Transform(XMVector4Transform(pt,m),p));
            if (!(q.w>.081f && q.w<249.9f) || !std::isfinite(q.x) || !std::isfinite(q.y)) return full;
            const float x=(1+q.x/q.w)*(.5f*w), y=(1-q.y/q.w)*(.5f*h);
            const LONG ix=LONG((std::clamp)(x,0.f,float(w)));
            const LONG iy=LONG((std::clamp)(y,0.f,float(h)));
            b.left=(std::min)(b.left,ix); b.right=(std::max)(b.right,ix);
            b.top=(std::min)(b.top,iy); b.bottom=(std::max)(b.bottom,iy);
        }
        return D3D11_RECT{(std::max)(0L,b.left-2),(std::max)(0L,b.top-2),
                          (std::min)(w,b.right+3),(std::min)(h,b.bottom+3)};
    };
    return batch.color ? project(static_cast<const VERTEX_COLOR*>(batch.data)) :
                         project(static_cast<const VERTEX_TEXTURE*>(batch.data));
}

// Matches Rectangle c6..c15. Coefficients use the scissor origin to keep
// both the integer edge tests and floating point UVs local to this card.
struct ProjectedPlane {
    DirectX::XMINT4 edges[4];
    DirectX::XMFLOAT4 u,v,z,second_u,second_v,second_z;
};
static_assert(sizeof(ProjectedPlane)==160);

// Use identical floating-point endpoints for the incremental resolve
// and the hardware gather after an overflow or an intervening mesh.
inline bool project_rectangle(DirectX::XMFLOAT4& bounds, DirectX::XMFLOAT4& pose,
        const DirectX::XMFLOAT4X4& view,const DirectX::XMFLOAT4X4& projection,
        float width,float height,float sw,float sh,float alpha) {
    using namespace DirectX;
    if (view._12 || view._13 || view._14 || view._21 || view._23 ||
        view._24 || view._44!=1 || !(-view._43>.081f && -view._43<249.9f)) return false;
    const auto v=XMLoadFloat4x4(&view),p=XMLoadFloat4x4(&projection);
    auto screen=[&](float sign) {
        XMFLOAT4 q;
        auto l=XMVectorSet(sign*width,sign*height,0,1);
        XMStoreFloat4(&q,XMVector4Transform(XMVector4Transform(l,v),p));
        return XMFLOAT2((1+q.x/q.w)*.5f*sw,(1-q.y/q.w)*.5f*sh);
    };
    const auto a=screen(-.5f),b=screen(.5f);
    if (!(a.x>=0 && a.y>=0 && b.x<=sw && b.y<=sh &&
          b.x-a.x>=1.f && b.y-a.y>=1.f)) return false;
    bounds={a.x,a.y,b.x,b.y};
    pose={1.f/(b.x-a.x),1.f/(b.y-a.y),view._43,alpha};
    return true;
}

template<class View, class Request>
inline bool project_plane(ProjectedPlane& out,const DirectX::XMFLOAT4X4& m,
        const DirectX::XMFLOAT4X4& p,float width,float height,float sw,float sh,
        const D3D11_RECT& clip,const View& camera,const Request& req) {
    using namespace DirectX;
    if (!(width>0 && height>0 && sw>0 && sh>0 && p._11>0 && p._22>0) ||
        m._14 || m._24 || m._44!=1 || p._31 || p._32 || p._34!=-1 ||
        clip.left>=clip.right || clip.top>=clip.bottom) return false;
    const auto view=XMLoadFloat4x4(&m),proj=XMLoadFloat4x4(&p);
    struct Point { int x,y; double reciprocal; } q[4];
    for (int i=0;i<4;++i) {
        auto corner=XMVectorSet((i==1 || i==2 ? .5f : -.5f)*width,
                                (i<2 ? -.5f : .5f)*height,0,1);
        XMFLOAT4 v;
        XMStoreFloat4(&v,XMVector4Transform(XMVector4Transform(corner,view),proj));
        // Hardware handles partial quads, near clipping and degenerate geometry.
        if (!(v.w>.081f && v.w<249.9f && std::abs(v.x)<=v.w && std::abs(v.y)<=v.w))
            return false;
        // Keep the perspective divide and viewport transform in double
        // until the raster grid. An intermediate float can fabricate an
        // exact tie at x.5 and move a silhouette across a pixel centre.
        const double inv=1./v.w;
        q[i]={int(std::nearbyint((1.+v.x*inv)*128.*sw))-clip.left*256,
              int(std::nearbyint((1.-v.y*inv)*128.*sh))-clip.top*256,-inv};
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
    // Independent cards use perspective-correct interpolation on the
    // rasterizer's snapped triangles for UVs. Reconstruct view depth
    // independently below so rounding cannot reorder coplanar cards.
    if (!req.media_split) {
        auto triangle=[&](int corner,XMFLOAT4& u,XMFLOAT4& v,XMFLOAT4& z) {
            const auto a=q[corner],b=q[1],c=q[3];
            const double area=double(b.x-a.x)*(c.y-a.y)-double(b.y-a.y)*(c.x-a.x);
            auto basis=[&](Point i,Point j,Point k) {
                const double s=i.reciprocal/area;
                return std::array<double,3>{256.*(j.y-k.y)*s,256.*(k.x-j.x)*s,
                    (double(j.x)*k.y-double(j.y)*k.x)*s};
            };
            const auto x=basis(a,b,c),y=basis(b,c,a),t=basis(c,a,b);
            auto form=[&](double s,double r) {
                return XMFLOAT4{float(s*x[0]+r*(y[0]-t[0])),float(s*x[1]+r*(y[1]-t[1])),
                                float(s*x[2]+r*(y[2]-t[2])),0};
            };
            const double origin=corner==0 ? -.5 : .5;
            u=form(origin,.5);
            v=form(origin,-.5);
            z={float(x[0]+y[0]+t[0]),float(x[1]+y[1]+t[1]),float(x[2]+y[2]+t[2]),0};
        };
        triangle(0,out.u,out.v,out.z);
        triangle(2,out.second_u,out.second_v,out.second_z);
    } else {
        // Split grids retain a single ray-plane solution across shared edges.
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
    }
    // Preserve the common world Z plane used by the hardware gather.
    // For a rolled screen-aligned card, retain the exact translation
    // used by readRectangle instead of round-tripping it through 1/z.
    float offset=1.f;
    if (!m._13 && !m._23) {
        out.z.w=m._43;
    } else {
        const auto eq=media_equation(req.media_support_plane,camera.basis,p,sw,sh);
        out.u.w=eq.x;
        out.v.w=eq.y;
        out.z.w=eq.w;
        offset=eq.z;
    }
    // The shader recomputes the first edge radius to make room for
    // the canonical Z equation's fourth coefficient.
    std::memcpy(&out.edges[0].w,&offset,sizeof(offset));
    return true;
}
} // namespace mesh3d

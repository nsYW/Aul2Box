#pragma once

#include "common_mesh3d.hpp"
#include "media_depth.hpp"
#include <array>
#include <cstring>
#include <memory>
#include <new>
#include <numeric>

namespace mesh3d {

// Preloaded transform for per-face bounds/overlap loops. Avoids reloading
// view/proj matrices and executing a second 4x4 transform per vertex when
// proj is a standard diagonal perspective matrix.
struct FastProject {
    DirectX::XMMATRIX m, p;
    float v11, v12, v13, v21, v22, v23, v31, v32, v33, v41, v42, v43;
    float p11, p22, p11_w, p22_h, half_w, half_h, max_wh;
    LONG w, h;
    bool simple_proj;

    FastProject(const DirectX::XMFLOAT4X4& view, const DirectX::XMFLOAT4X4& proj, UINT width, UINT height) noexcept
        : m(DirectX::XMLoadFloat4x4(&view)), p(DirectX::XMLoadFloat4x4(&proj)),
          v11(std::abs(view._11)), v12(std::abs(view._12)), v13(std::abs(view._13)),
          v21(std::abs(view._21)), v22(std::abs(view._22)), v23(std::abs(view._23)),
          v31(std::abs(view._31)), v32(std::abs(view._32)), v33(std::abs(view._33)),
          v41(std::abs(view._41)), v42(std::abs(view._42)), v43(std::abs(view._43)),
          p11(proj._11), p22(proj._22), p11_w(proj._11 * float(width)), p22_h(proj._22 * float(height)),
          half_w(0.5f * float(width)), half_h(0.5f * float(height)),
          max_wh(float((std::max)(width, height))),
          w(LONG(width)), h(LONG(height)),
          simple_proj(!proj._12 && !proj._13 && !proj._14 &&
                      !proj._21 && !proj._23 && !proj._24 &&
                      !proj._31 && !proj._32 && proj._34 == -1.f &&
                      !proj._41 && !proj._42 && !proj._44 &&
                      !view._14 && !view._24 && !view._34 && view._44 == 1.f) {}

    template<class Vertex>
    D3D11_RECT project(const Vertex* v, unsigned count, bool* simple = nullptr) const noexcept {
        using namespace DirectX;
        const D3D11_RECT full{0,0,w,h};
        if (simple) *simple = false;
        D3D11_RECT b{w,h,0,0};
        XMFLOAT2 point[4];
        XMFLOAT3 corners[8];
        const bool box = !simple && count >= 1024;
        if (box) {
            auto lo = XMVectorReplicate(1.e6f), hi = XMVectorNegate(lo);
            auto valid = XMVectorTrueInt();
            const auto limit = lo;
            for (unsigned i = 0; i < count; ++i) {
                XMFLOAT3 pos;
                std::memcpy(&pos, &v[i].x, sizeof(pos));
                const auto t = XMLoadFloat3(&pos);
                valid = XMVectorAndInt(valid, XMVectorLessOrEqual(XMVectorAbs(t), limit));
                lo = XMVectorMin(lo, t);
                hi = XMVectorMax(hi, t);
            }
            if (!XMVector3EqualInt(valid, XMVectorTrueInt())) return full;
            for (unsigned i = 0; i < 8; ++i)
                XMStoreFloat3(corners + i, XMVectorSelect(lo, hi, XMVectorSelectControl(i & 1, (i >> 1) & 1, i >> 2, 0)));
        }
        const unsigned n = box ? 8u : count;
        for (unsigned i = 0; i < n; ++i) {
            const auto u = box ? corners[i] : XMFLOAT3{v[i].x, v[i].y, v[i].z};
            if (std::abs(u.x) > 1.e6f || std::abs(u.y) > 1.e6f || std::abs(u.z) > 1.e6f) return full;
            float qx, qy, qw;
            const auto pt = XMVectorSet(u.x, u.y, u.z, 1.f);
            const auto view_pt = XMVector4Transform(pt, m);
            if (simple_proj) {
                XMFLOAT4 vp;
                XMStoreFloat4(&vp, view_pt);
                qx = vp.x * p11;
                qy = vp.y * p22;
                qw = -vp.z;
            } else {
                XMFLOAT4 q;
                XMStoreFloat4(&q, XMVector4Transform(view_pt, p));
                qx = q.x; qy = q.y; qw = q.w;
            }
            if (!(qw > .081f && qw < 249.9f) || !std::isfinite(qx) || !std::isfinite(qy)) return full;
            const float inv_w = 1.f / qw;
            const float x = (1.f + qx * inv_w) * half_w;
            const float y = (1.f - qy * inv_w) * half_h;
            if (simple) {
                if (!(x > 0 && x < float(w) && y > 0 && y < float(h))) return full;
                if (count == 4) point[i] = {x, y};
                const float ax = std::abs(u.x), ay = std::abs(u.y), az = std::abs(u.z);
                const float sx = ax * v11 + ay * v21 + az * v31 + v41;
                const float sy = ax * v12 + ay * v22 + az * v32 + v42;
                const float sz = ax * v13 + ay * v23 + az * v33 + v43;
                const float error = ((std::max)(sx * p11_w, sy * p22_h) + sz * max_wh) * inv_w;
                if (!(error < 65536.f)) return full;
                b.left   = (std::min)(b.left,   LONG(x - .125f));
                b.right  = (std::max)(b.right,  LONG(x + .125f) + 1);
                b.top    = (std::min)(b.top,    LONG(y - .125f));
                b.bottom = (std::max)(b.bottom, LONG(y + .125f) + 1);
                continue;
            }
            const LONG ix = LONG((std::clamp)(x, 0.f, float(w)));
            const LONG iy = LONG((std::clamp)(y, 0.f, float(h)));
            b.left = (std::min)(b.left, ix); b.right = (std::max)(b.right, ix);
            b.top  = (std::min)(b.top,  iy); b.bottom = (std::max)(b.bottom, iy);
        }
        if (simple && count == 4) {
            const auto a = point[1], d = point[3];
            auto side = [&](XMFLOAT2 pt) { return (pt.x - a.x) * (d.y - a.y) - (pt.y - a.y) * (d.x - a.x); };
            const float s = side(point[0]), t = side(point[2]);
            const float margin = .5f * float(b.right - b.left + b.bottom - b.top + 2);
            *simple = (s > margin && t < -margin) || (s < -margin && t > margin);
        }
        if (simple) return b;
        return D3D11_RECT{(std::max)(0L, b.left - 2), (std::max)(0L, b.top - 2),
                          (std::min)(w, b.right + 3), (std::min)(h, b.bottom + 3)};
    }
};

// Script vertices may lie outside the source texture. Use their projected
// hull, padded for viewport and raster-grid rounding. A near-plane crossing
// or an ill-conditioned transform requires the full destination.
template<class Batch>
D3D11_RECT script_bounds(const Batch& batch,const DirectX::XMFLOAT4X4& view,
        const DirectX::XMFLOAT4X4& proj,UINT width,UINT height,bool* simple=nullptr) {
    const D3D11_RECT full{0,0,LONG(width),LONG(height)};
    if (simple) *simple=false;
    if (!batch.data || !batch.count || batch.count>65535) return full;
    const FastProject fp(view, proj, width, height);
    return batch.color ? fp.project(static_cast<const VERTEX_COLOR*>(batch.data), batch.count, simple) :
                         fp.project(static_cast<const VERTEX_TEXTURE*>(batch.data), batch.count, simple);
}

// One bit per conservative screen cell. A collision only rejects the
// single-pass optimization. The ordinary depth list handles that case.
// Coarsening on large displays caps scratch space without ever making two
// overlapping bounds appear disjoint.
inline bool disjoint_script_faces(const ScriptBatch& batch,const DirectX::XMFLOAT4X4& view,
        const DirectX::XMFLOAT4X4& proj,UINT width,UINT height,D3D11_RECT* out_bounds=nullptr) {
    const UINT stride=batch.triangles ? 3u : 4u;
    if (!batch.data || batch.count<stride || batch.count>65535 || batch.count%stride ||
        !width || !height || width>16384 || height>16384) return false;
    UINT shift=0,words=0,rows=0;
    for (;;) {
        words=((width-1)>>(shift+6))+1;
        rows=((height-1)>>shift)+1;
        if (words*rows<=16384) break;
        ++shift;
    }
    // Do not clear a viewport-sized bitmap for a pair of primitives.
    D3D11_RECT shortList[16];
    static thread_local std::array<uint64_t,16384> bit_scratch;
    uint64_t* bits=nullptr;
    if (batch.count>stride*std::size(shortList)) {
        bits=bit_scratch.data();
        std::memset(bits,0,size_t(words)*rows*sizeof(uint64_t));
    }
    const FastProject fp(view, proj, width, height);
    D3D11_RECT merged{LONG(width),LONG(height),0,0};
    const auto* vc=batch.color ? static_cast<const VERTEX_COLOR*>(batch.data) : nullptr;
    const auto* vt=batch.color ? nullptr : static_cast<const VERTEX_TEXTURE*>(batch.data);
    for (UINT k=0;k<batch.count;k+=stride) {
        bool simple=false;
        const auto b=vc ? fp.project(vc+k,stride,&simple) : fp.project(vt+k,stride,&simple);
        // The two triangles in a folded quad may hit the same sample.
        if ((!batch.triangles && !simple) || b.left<0 || b.top<0 ||
            b.right<=b.left || b.bottom<=b.top || b.right>LONG(width) || b.bottom>LONG(height) ||
            (!b.left && !b.top && b.right==LONG(width) && b.bottom==LONG(height))) return false;
        if (out_bounds) {
            merged.left=(std::min)(merged.left,b.left);
            merged.top=(std::min)(merged.top,b.top);
            merged.right=(std::max)(merged.right,b.right);
            merged.bottom=(std::max)(merged.bottom,b.bottom);
        }
        if (!bits) {
            for (UINT j=0;j<k/stride;++j) {
                const auto& a=shortList[j];
                if (a.left<b.right && b.left<a.right && a.top<b.bottom && b.top<a.bottom) return false;
            }
            shortList[k/stride]=b;
            continue;
        }
        const UINT first=UINT(b.left)>>shift,last=UINT(b.right-1)>>shift;
        const UINT bottom=UINT(b.bottom-1)>>shift;
        for (UINT x=first>>6;x<=(last>>6);++x) {
            uint64_t mask=~uint64_t(0);
            if (x==(first>>6)) mask<<=first&63;
            if (x==(last>>6)) mask&=~uint64_t(0)>>(63-(last&63));
            for (UINT y=UINT(b.top)>>shift;y<=bottom;++y) {
                auto& word=bits[y*words+x];
                if (word&mask) return false;
                word|=mask;
            }
        }
    }
    if (out_bounds) {
        *out_bounds={(std::max)(0L,merged.left-2),(std::max)(0L,merged.top-2),
                     (std::min)(LONG(width),merged.right+3),(std::min)(LONG(height),merged.bottom+3)};
    }
    return true;
}

// A batch of small faces can cover a large rectangle without creating
// deep lists. Charge each projected box for all its pixels and both
// triangles of a quad (including folded quads). Separately bound list
// length with tile touches. Zero always selects measured GPU allocation.
inline uint64_t sparse_script_limit(const ScriptBatch& batch,const DirectX::XMFLOAT4X4& view,
        const DirectX::XMFLOAT4X4& proj,UINT width,UINT height,UINT samples,UINT capacity) {
    const UINT stride=batch.triangles ? 3u : 4u;
    if (!batch.data || !batch.count || batch.count>65535 || batch.count%stride ||
        !width || !height || width>16384 || height>16384 || !samples || !capacity ||
        !(proj._11>0 && proj._22>0 && proj._34==-1.f && !proj._44 &&
          !proj._12 && !proj._21 && !proj._14 && !proj._24 && !proj._31 && !proj._32 &&
          !proj._41 && !proj._42 && !view._14 && !view._24 && !view._34 && view._44==1.f)) return 0;
    UINT shift=3;
    while ((std::max)(width,height)>(256u<<shift)) ++shift;
    const UINT side=1u<<shift,cols=(width+side-1)>>shift,rows=(height+side-1)>>shift;
    static thread_local std::array<unsigned char,256*256> hits;
    std::memset(hits.data(),0,cols*rows);
    const UINT weight=batch.triangles ? 1u : 2u;
    uint64_t total=0;
    const FastProject fp(view, proj, width, height);
    const auto* vc=batch.color ? static_cast<const VERTEX_COLOR*>(batch.data) : nullptr;
    const auto* vt=batch.color ? nullptr : static_cast<const VERTEX_TEXTURE*>(batch.data);
    for (UINT i=0;i<batch.count;i+=stride) {
        bool simple=false;
        // The overlap test returns the full viewport on clipping or
        // cancellation. Avoid narrowing those bounds or trusting the Z.
        const auto b=vc ? fp.project(vc+i,stride,&simple) : fp.project(vt+i,stride,&simple);
        if ((!b.left && !b.top && b.right>=LONG(width) && b.bottom>=LONG(height)) ||
            b.left<0 || b.top<0 || b.left>=b.right || b.top>=b.bottom) return 0;
        total+=uint64_t(b.right-b.left)*(b.bottom-b.top)*weight*samples;
        if (total>capacity) return 0;
        const UINT endX=(std::min)(UINT(b.right),width),endY=(std::min)(UINT(b.bottom),height);
        for (UINT y=UINT(b.top)>>shift;y<=((endY-1)>>shift);++y) {
            for (UINT x=UINT(b.left)>>shift;x<=((endX-1)>>shift);++x) {
                auto& n=hits[y*cols+x];
                n+=static_cast<unsigned char>(weight);
                if (n>32) return 0;
            }
        }
    }
    return total;
}

// Only the draw command is split. All runs keep the same backdrop, fragment
// list and final depth resolve. Disjoint primitives cannot race to allocate
// nodes for the same pixel. Fixed scratch space bounds the cost per face.
template<class Batch,class Emit>
inline void ordered_runs(const Batch& batch,const DirectX::XMFLOAT4X4& view,
        const DirectX::XMFLOAT4X4& proj,UINT width,UINT height,Emit emit) {
    D3D11_RECT boxes[64];
    UINT begin=0,used=0;
    const UINT stride=batch.triangles ? 3 : 4;
    const UINT step=batch.triangles ? 3 : 6;
    auto flush=[&] {
        if (used) emit(begin,used*step);
        begin+=used*step;
        used=0;
    };
    const FastProject fp(view, proj, width, height);
    const auto* vc=batch.color ? static_cast<const VERTEX_COLOR*>(batch.data) : nullptr;
    const auto* vt=batch.color ? nullptr : static_cast<const VERTEX_TEXTURE*>(batch.data);
    for (UINT k=0;k<batch.count;k+=stride) {
        bool simple=false;
        const auto r=vc ? fp.project(vc+k,stride,&simple) : fp.project(vt+k,stride,&simple);
        if (!batch.triangles && !simple) {
            // A folded or near-clipped quad may cover its own first triangle.
            flush();
            emit(begin,3); emit(begin+3,3); begin+=6;
            continue;
        }
        for (UINT i=0;i<used;++i) {
            const auto& b=boxes[i];
            if (r.left<b.right && b.left<r.right && r.top<b.bottom && b.top<r.bottom) {
                flush();
                break;
            }
        }
        boxes[used++]=r;
        if (used==std::size(boxes)) flush();
    }
    flush();
}

// Matches Rectangle c6..c15. Edges are local to the scissor, while a
// clipped pair shares the viewport origin for perspective interpolation.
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
        // Clip-pair viewport coordinates pass through a float before
        // snapping to the raster grid. Keep ordinary cards in double so
        // a half-subpixel tie cannot move their silhouette.
        const double inv=1./v.w;
        auto snap=[&](double ndc,double extent) {
            const double scaled=(1.+ndc)*128.*extent;
            return int(std::nearbyint(req.media_clip_pair ? double(float(scaled)) : scaled));
        };
        q[i]={snap(v.x*inv,sw)-clip.left*256,snap(-v.y*inv,sh)-clip.top*256,
              req.media_clip_pair ? -double(float(inv)) : -inv};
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
        // Evaluate reciprocal depth and UVs relative to the card's
        // scissor, the same origin used by the coverage edge functions.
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
        out.second_u.w=0;
        out.second_v.w=0;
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

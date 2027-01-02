#pragma once

#include "common_gfxcore.hpp"
#include <type_traits>

namespace gfxcore::quads {

// Keep the existing seed and sequence mapping of aul2box.pcg32_float.
struct Random {
    uint32_t state;
    uint32_t seq;

    double next() noexcept {
        const uint32_t old = state;
        state = old * 747796405u + (seq * 2u + 1u);
        const uint32_t m = ((old >> ((old >> 28) + 4)) ^ old) * 277803737u;
        return ((m >> 22) ^ m) * (1.0 / 4294967296.0);
    }
};

using Vertices = std::vector<VERTEX_TEXTURE>;
struct Vec { double x, y, z; };
inline constexpr double radians = 3.14159265358979323846 / 180.0;

inline void append(Vertices& vertices, Vec c, Vec x, Vec y, double alpha,
                   double u0=0, double v0=0, double u1=1, double v1=1) {
    auto corner = [&](int i, int j, double u, double v) {
        vertices.push_back({float(c.x+i*x.x+j*y.x), float(c.y+i*x.y+j*y.y),
                            float(c.z+i*x.z+j*y.z), float(u), float(v), float(alpha)});
    };
    corner(-1,-1,u0,v0);
    corner( 1,-1,u1,v0);
    corner( 1, 1,u1,v1);
    corner(-1, 1,u0,v1);
}

inline double finite(double x, double lo, double hi) {
    return std::isfinite(x) ? std::clamp(x,lo,hi) : std::clamp(0.0,lo,hi);
}

template<class Transform>
inline bool emit_tiles(Vertices& out, int w, int h, int nx, int ny, int size, Transform transform) {
    if (nx<1 || ny<1 || nx>64 || ny>64 || nx>w || ny>h || size<0 || size>16384 ||
        (size && (nx!=(w+size-1)/size || ny!=(h+size-1)/size))) return false;
    out.reserve(size_t(nx)*ny*4);
    for (int j=0;j<ny;++j) {
        const int top=size ? j*size : j*h/ny;
        const int bottom=size ? std::min(h,(j+1)*size) : (j+1)*h/ny;
        for (int i=0;i<nx;++i) {
            const auto at=transform(i,j);
            const double opacity=std::min(1.0,at(7)), zoom=std::min(1000.0,at(3));
            if (opacity<=1e-5 || zoom<=1e-5) continue;
            const int left=size ? i*size : i*w/nx;
            const int right=size ? std::min(w,(i+1)*size) : (i+1)*w/nx;
            const double aspect=std::clamp(at(8),-1.0,1.0);
            const double hw=(right-left)*.5*zoom*(1-std::max(0.0,aspect));
            const double hh=(bottom-top)*.5*zoom*(1+std::min(0.0,aspect));
            const double a=at(4)*radians, b=at(5)*radians, c=at(6)*radians;
            const double sx=std::sin(a), sy=std::sin(b), sz=std::sin(c);
            const double cx=std::cos(a), cy=std::cos(b), cz=std::cos(c);
            append(out,{(left+right-w)*.5+at(0),(top+bottom-h)*.5+at(1),at(2)},
                {hw*cy*cz,hw*cy*sz,-hw*sy},
                {hh*(sx*sy*cz-cx*sz),hh*(sx*sy*sz+cx*cz),hh*sx*cy},opacity,
                double(left)/w,double(top)/h,double(right)/w,double(bottom)/h);
        }
    }
    return true;
}

inline bool tiles(SCRIPT_MODULE_PARAM* p, Vertices& out, int w, int h, int nx, int ny, int size) {
    if (!p->get_param_array_num || !p->get_param_array_double ||
        int64_t(nx)*ny<1 || int64_t(nx)*ny>4096 || p->get_param_array_num(1)!=9*nx*ny) return false;
    return emit_tiles(out,w,h,nx,ny,size,[&](int i,int j) {
        return [p,base=(j*nx+i)*9](int index) {
            return finite(p->get_param_array_double(1,base+index),-1e6,1e6);
        };
    });
}

struct Sprite { Vec pos,x,y; double alpha; };

struct Quat {
    double w,x,y,z;

    bool unit() const { return std::abs(w*w+x*x+y*y+z*z-1)<1e-4; }

    Vec rotate(Vec v) const {
        const double a=2*(y*v.z-z*v.y), b=2*(z*v.x-x*v.z), c=2*(x*v.y-y*v.x);
        return {v.x+w*a+(y*c-z*b),v.y+w*b+(z*a-x*c),v.z+w*c+(x*b-y*a)};
    }

    Quat operator*(Quat r) const {
        return {w*r.w-x*r.x-y*r.y-z*r.z, w*r.x+x*r.w+y*r.z-z*r.y,
                w*r.y-x*r.z+y*r.w+z*r.x, w*r.z+x*r.y-y*r.x+z*r.w};
    }

    // Match B.quat_from_euler_zyx_deg, whose rightmost rotation is Z.
    static Quat euler(double rx,double ry,double rz) {
        const double a=rx*radians*.5,b=ry*radians*.5,c=rz*radians*.5;
        const double sx=std::sin(a),sy=std::sin(b),sz=std::sin(c);
        const double cx=std::cos(a),cy=std::cos(b),cz=std::cos(c);
        return {cx*cy*cz-sx*sy*sz,cx*sy*sz+sx*cy*cz,cx*sy*cz-sx*cy*sz,cx*cy*sz+sx*sy*cz};
    }

    // Shortest arc from (0,0,-1), including the same antipodal axis as the Lua path.
    static Quat face(Vec normal) {
        const auto [a,b,c]=normal;
        const double length=std::sqrt(a*a+b*b+c*c);
        if (length<=1e-4) return {1,0,0,0};
        if (c>.999999*length) return {0,0,-1,0};
        const double d=length-c, t=1/std::sqrt(d*d+a*a+b*b);
        return {d*t,b*t,-a*t,0};
    }
};

inline Sprite oriented(Vec pos,Quat q,double hw,double hh,double alpha,double roll=0) {
    const double c=std::cos(roll),s=std::sin(roll);
    return {pos,q.rotate({c*hw,s*hw,0}),q.rotate({-s*hh,c*hh,0}),alpha};
}

inline void emit_sorted(std::vector<Sprite>& visible, Vertices& out) {
    std::stable_sort(visible.begin(),visible.end(),[](const Sprite& a,const Sprite& b){return a.pos.z>b.pos.z;});
    out.reserve(visible.size()*4);
    for (const auto& s:visible) append(out,s.pos,s.x,s.y,s.alpha);
}

// Local roll, then a unit quaternion. Array translations can be local or in world space.
inline bool instances(SCRIPT_MODULE_PARAM* p, Vertices& out, int w, int h, bool world) {
    if (!p->get_param_array_num || !p->get_param_array_double) return false;
    const int n=p->get_param_array_num(1);
    if (n<=0 || n%10 || n>40960) return false;
    std::vector<Sprite> visible;
    visible.reserve(n/10);
    for (int i=0; i<n; i+=10) {
        auto at=[&](int j){return finite(p->get_param_array_double(1,i+j),-1e12,1e12);};
        const double scale=at(3), alpha=std::min(1.,at(4));
        if (scale<=0 || alpha<=0) continue;
        const Quat q{at(6),at(7),at(8),at(9)};
        if (!q.unit()) return false;
        const Vec center{at(0),at(1),at(2)};
        visible.push_back(oriented(world?center:q.rotate(center),q,w*.5*scale,h*.5*scale,alpha,at(5)*radians));
    }
    emit_sorted(visible,out);
    return true;
}

// The media script uses AviUtl2 X, Y, Z angles, distinct from the Lua quaternion order.
inline Sprite media_quad(Vec pos,double a,double b,double x,double y,double z) {
    const double sx=std::sin(x), sy=std::sin(y), sz=std::sin(z);
    const double cx=std::cos(x), cy=std::cos(y), cz=std::cos(z);
    return {pos,{a*cz*cy,a*sz*cy,-a*sy},
            {b*(cz*sy*sx-sz*cx),b*(sz*sy*sx+cz*cx),b*cy*sx},1.};
}

inline bool media(SCRIPT_MODULE_PARAM* p, Vertices& out, int w, int h) {
    if (!p->get_param_array_num || !p->get_param_array_double) return false;
    const int n = p->get_param_array_num(1);
    if (n<=0 || n%7 || n>4096*7) return false;
    std::vector<Sprite> visible;
    visible.reserve(n/7);
    for (int i=0; i<n; i+=7) {
        auto at=[&](int j){return finite(p->get_param_array_double(1,i+j),-1e12,1e12);};
        const double scale=at(3);
        if (scale<=0) continue;
        visible.push_back(media_quad({at(0),at(1),at(2)},w*.5*scale,h*.5*scale,
                                     at(4)*radians,at(5)*radians,at(6)*radians));
    }
    emit_sorted(visible,out);
    return true;
}

// The host's Lua table accessors are callbacks. Read each field once per batch.
struct Params {
    SCRIPT_MODULE_PARAM* p;
    double operator()(const char* key) const {
        return finite(p->get_param_table_double(1,key),-1e9,1e9);
    }
    Quat orientation() const { return {(*this)("qw"),(*this)("qx"),(*this)("qy"),(*this)("qz")}; }
};

inline constexpr double pi=3.14159265358979323846, tau=2*pi;

inline Vec fibonacci(int i,int count,double phase=0) {
    const double y=1-(2*i+1.)/count, r=std::sqrt(std::max(0.,1-y*y));
    const double a=pi*(3-std::sqrt(5.))*i+phase;
    return {r*std::cos(a),y,r*std::sin(a)};
}

// Exponentiate the relative PGA motor log computed once in Lua. The starting
// motor is a pure translation, so its contribution can be added after rotation.
struct Screw {
    Vec start,axis,slide;
    double offset;

    Quat sample(double u,Vec& point) const {
        const double x=axis.x*u,y=axis.y*u,z=axis.z*u;
        const double a=slide.x*u,b=slide.y*u,c=slide.z*u;
        const double t2=x*x+y*y+z*z,t=std::sqrt(t2),g=x*a+y*b+z*c;
        const double co=std::cos(t);
        const double sc=t<.001 ? 1+t2*(-1./6+t2/120) : std::sin(t)/t;
        const double ge=g*(t<.001 ? 1./3+t2*(-1./30+t2/840) : (sc-co)/t2);
        const double ax=x*sc,ay=y*sc,az=z*sc;
        const double bx=a*sc-x*ge,by=b*sc-y*ge,bz=c*sc-z*ge,p=g*sc;
        const Quat q{co,-ax,-ay,-az};
        const Vec v=q.rotate({-offset,0,0});
        point={start.x+v.x+2*(ay*bz-az*by-co*bx-p*ax),
               start.y+v.y+2*(az*bx-ax*bz-co*by-p*ay),
               start.z+v.z+2*(ax*by-ay*bx-co*bz-p*az)};
        return q;
    }
};

// A wrapped prism uses disjoint UVs in strip order. A stacked prism repeats the
// whole frame on each face and uses the depth coefficients of B.focus_plane.
inline bool prism(Params get,Vertices& out,int w,int h) {
    const Quat q=get.orientation();
    const int sides=int(get("sides")),faces=int(get("faces")),rows=int(get("rows"));
    if (!q.unit() || sides<3 || sides>64 || faces<1 || faces>sides || rows<1 || rows>32) return false;
    const bool stack=get("stack")!=0,horizontal=get("horizontal")!=0;
    const double scale=get("scale"),radius=get("radius"),origin=get("origin"),gap=get("gap");
    const double phase=get("phase"),twist=get("twist"),progress=get("progress");
    const double dx=get("dx"),dy=get("dy"),dz=get("dz"),dr=get("dr");
    const Vec depth{get("depthX"),get("depthY"),get("depthZ")};
    const double du=stack ? 1. : 1./sides,dv=stack ? 1. : 1./rows;
    const double fw=(horizontal ? h : w)*du*scale,fh=(horizontal ? w : h)*dv*scale;
    const bool customRows=stack && get("customRows")!=0;
    struct Face { Vec center; double c,s,d; };
    std::vector<Face> sorted;
    if (stack) sorted.reserve(rows*faces);
    out.reserve(4*rows*faces);
    const Vec height=q.rotate(horizontal ? Vec{.5*fh,0,0} : Vec{0,.5*fh,0});
    auto emit=[&](const Face& face,double u,double v) {
        const double x=.5*fw;
        const Vec width=q.rotate(horizontal ? Vec{0,-face.c*x,-face.s*x} : Vec{face.c*x,0,-face.s*x});
        for (int i=0;i<4;++i) {
            const bool right=i==1 || i==2,down=i>=2;
            const double sx=right ? 1 : -1,sy=down ? 1 : -1;
            const double tu=u+(right ? du : 0),tv=v+(down ? dv : 0);
            out.push_back({float(face.center.x+sx*width.x+sy*height.x),
                           float(face.center.y+sx*width.y+sy*height.y),
                           float(face.center.z+sx*width.z+sy*height.z),
                           float(horizontal ? tv : tu),float(horizontal ? 1-tu : tv),1.f});
        }
    };
    std::array<double,64> cosine{},sine{};
    for (int i=0;i<faces;++i) {
        const double a=(i+(stack ? 0 : .5))*(360./sides)*progress*radians;
        cosine[i]=std::cos(a);
        sine[i]=std::sin(a);
    }
    for (int j=0;j<rows;++j) {
        const double k=j-origin;
        double r=radius+dr*k,angle=phase+twist*k;
        double ox=dx*k,oy=dy*k,oz=dz*k;
        if (customRows) {
            std::string key="row"+std::to_string(j+1)+"_2";
            ox+=get(key.c_str());
            key.back()='3'; oy+=get(key.c_str());
            key.back()='4'; oz+=get(key.c_str());
            key.back()='5'; angle+=get(key.c_str());
            key.back()='6'; r+=get(key.c_str());
        }
        const double cy=std::cos(angle*radians),sy=std::sin(angle*radians);
        const double y=stack ? 0 : fh*(j-(rows-1)*.5)+gap*k;
        if (stack) {
            if (horizontal) ox+=(fh+gap)*k;
            else oy-=(fh+gap)*k;
        }
        for (int i=0;i<faces;++i) {
            const double c=cy*cosine[i]-sy*sine[i],s=sy*cosine[i]+cy*sine[i];
            const double x=-r*s+(stack ? 0 : ox),z=-r*c+oz;
            Vec p=horizontal ? Vec{y,-x,z} : Vec{x,y,z};
            if (stack) {p.x+=ox; p.y+=oy;}
            p=q.rotate(p);
            if (stack) sorted.push_back({p,c,s,depth.x*p.x+depth.y*p.y+depth.z*p.z});
            else emit({p,c,s,0},i*du,j*dv);
        }
    }
    if (stack) {
        std::stable_sort(sorted.begin(),sorted.end(),[](const Face& a,const Face& b){return a.d>b.d;});
        for (const auto& f:sorted) emit(f,0,0);
    }
    return true;
}

inline bool layout(Params get,Vertices& out,int w,int h,int kind) {
    if (kind==3) return prism(get,out,w,h);
    const int n=int(get("count"));
    const Quat global=get.orientation();
    if (n<4 || n>24*24*24 || !global.unit()) return false;
    const bool align=get("align")!=0;
    const double progress=get("progress"),stagger=get("stagger"),fog=get("fog"),falloff=get("falloff");
    const double sx=get("sx"),sy=get("sy"),sz=get("sz");
    const double rx=get("rx"),ry=get("ry"),rz=get("rz");
    const bool spin=std::max({std::abs(rx),std::abs(ry),std::abs(rz)})>1e-4;
    const double radius=get("radius"),phase=get("phase");
    std::vector<Sprite> visible;
    visible.reserve(n);
    auto add=[&](int i,Vec v,Vec normal,double scale=1,const Quat* local=nullptr) {
        double t=progress;
        if (stagger>1e-4) {
            t=std::clamp((t-double(i)/(n-1)*stagger)/std::max(1.-stagger,1e-4),0.,1.);
            t=t*t*(3-2*t);
        }
        if (t<=.001) return;
        const Vec p=global.rotate({v.x*sx*t,v.y*sy*t,v.z*sz*t});
        const double alpha=fog>1 && p.z>0 ? t*std::max(0.,1-p.z/fog) : t;
        if (alpha<=.001) return;
        double zoom=t*scale;
        if (falloff>0) zoom*=1-falloff*std::min(1.,std::sqrt(p.x*p.x+p.y*p.y+p.z*p.z)/1500);
        if (zoom<=.001) return;
        Quat q=global;
        if (align) q=q*(local ? *local : Quat::face(normal));
        if (spin) q=q*Quat::euler(rx*i,ry*i,rz*i);
        visible.push_back(oriented(p,q,w*.5*zoom,h*.5*zoom,alpha));
    };
    switch (kind) {
    case 0: case 6: {
        const int outer=kind==0 ? n : int(get("outer"));
        if (outer<1 || outer>n) return false;
        const double inner_radius=get("innerRadius"),flip=get("flip");
        for (int i=0;i<n;++i) {
            const bool inner=i>=outer;
            const Vec v=inner ? fibonacci(i-outer,n-outer,phase) : fibonacci(i,outer,kind==0 ? phase : 0);
            const double r=inner ? inner_radius : radius,f=inner ? flip : 1;
            add(i,{v.x*r,v.y*r,v.z*r},{v.x*f,v.y*f,v.z*f});
        }
        break;
    }
    case 1: {
        const int rings=int(get("rings")),segs=int(get("segs")),poles=get("poles")!=0 ? 1 : 0;
        if (rings<2 || rings>32 || segs<3 || segs>48 || n!=rings*segs+2*poles) return false;
        const double half=get("half"),polar=get("polar");
        if (poles) add(0,{0,-radius,0},{0,-1,0},std::max(.05,polar));
        std::array<double,48> sn{},cs{};
        for (int j=0;j<segs;++j) {
            const double lon=double(j)/segs*tau;
            sn[j]=std::sin(lon); cs[j]=std::cos(lon);
        }
        for (int i=0;i<rings;++i) {
            const double lat=-half+(2*half)*(double(i)/(rings-1)),c=std::cos(lat),s=std::sin(lat);
            const double scale=std::max(.05,polar+(1-polar)*std::abs(c));
            for (int j=0;j<segs;++j) {
                const Vec v{c*cs[j],s,c*sn[j]};
                add(poles+i*segs+j,{v.x*radius,s*radius,v.z*radius},v,scale);
            }
        }
        if (poles) add(n-1,{0,radius,0},{0,1,0},std::max(.05,polar));
        break;
    }
    case 2: {
        const double arc=get("arc"),denom=std::abs(arc-tau)<.001 ? n : n-1;
        const bool tangent=get("tangent")!=0;
        for (int i=0;i<n;++i) {
            const double a=phase+i/denom*arc,c=std::cos(a),s=std::sin(a);
            add(i,{c*radius,0,s*radius},tangent ? Vec{-s,0,c} : Vec{c,0,s});
        }
        break;
    }
    case 4: {
        const int nx=int(get("nx")),ny=int(get("ny")),nz=int(get("nz"));
        if (nx<1 || nx>24 || ny<1 || ny>24 || nz<1 || nz>24 || n!=nx*ny*nz) return false;
        const double dx=get("dx"),dy=get("dy"),dz=get("dz");
        for (int i=0;i<n;++i) {
            const Vec v{(i%nx-(nx-1)*.5)*dx,(i/nx%ny-(ny-1)*.5)*dy,(i/(nx*ny)-(nz-1)*.5)*dz};
            add(i,v,v);
        }
        break;
    }
    case 5: {
        const int segs=int(get("segs")),tiers=int(get("tiers"));
        if (segs<3 || segs>100 || tiers<1 || tiers>16 || n!=std::min(360,tiers*segs)) return false;
        const double dr=get("dr"),dy=get("dy");
        const bool alt=get("alternate")!=0;
        for (int i=0;i<n;++i) {
            const int tier=i/segs;
            const double a=double(i%segs)/segs*tau+(alt && tier%2 ? pi/segs : 0)+phase*tier;
            const double c=std::cos(a),s=std::sin(a),r=std::max(5.,radius+dr*tier);
            add(i,{c*r,(tier-(tiers-1)*.5)*dy,s*r},{c,0,s});
        }
        break;
    }
    case 7: {
        const int axis=int(get("axis"));
        const double dr=get("dr"),pitch=get("pitch"),shift=get("shift"),angle=get("angle");
        // Same midpoint length integral as the original. Samples are monotone,
        // so a single forward cursor replaces one binary search per instance.
        constexpr int bins=64;
        std::array<double,bins+1> lut{};
        for (int k=1;k<=bins;++k) {
            const double v=(radius+dr*((k-.5)/bins))*angle;
            lut[k]=lut[k-1]+std::sqrt(dr*dr+v*v+pitch*pitch)/bins;
        }
        int k=1;
        for (int i=0;i<n;++i) {
            double u=double(i)/(n-1);
            if (lut[bins]>1e-6) {
                const double target=u*lut[bins];
                while (k<bins && lut[k]<=target) ++k;
                const double span=lut[k]-lut[k-1];
                u=(k-1+(span>1e-12 ? (target-lut[k-1])/span : 0))/bins;
            }
            const double a=u*angle+phase,c=std::cos(a),s=std::sin(a);
            const double r=radius+dr*u,x=(u-.5)*pitch+shift;
            if (axis==0) add(i,{x,-c*r,s*r},{0,-c,s});
            else if (axis==2) add(i,{c*r,s*r,x},{c,s,0});
            else add(i,{c*r,x,s*r},{c,0,s});
        }
        break;
    }
    case 8: {
        const Screw path{{get("x"),get("y"),get("z")},{get("a"),get("b"),get("c")},
                         {get("d"),get("e"),get("f")},get("offset")};
        for (int i=0;i<n;++i) {
            Vec v{};
            const Quat q=path.sample(double(i)/(n-1),v);
            add(i,v,{},1,&q);
        }
        break;
    }
    default: return false;
    }
    emit_sorted(visible,out);
    return true;
}

inline double hash01(int i,int salt,double seed) {
    const double x=std::sin(i*127.1+salt*311.7+seed*74.7)*43758.5453123;
    return x-std::floor(x);
}

inline bool sequence(Params get,Vertices& out,int w,int h,int kind) {
    const int n=int(get("count"));
    if (n<4 || n>512 || kind<0 || kind>5) return false;
    const double scale=get("scale"),r=get("radius");
    if (scale<=0 || scale>3) return false;
    const bool face=get("face")!=0;
    std::vector<Sprite> visible;
    visible.reserve(n);
    auto add=[&](Vec pos,double rx=0,double ry=0,double rz=0,double factor=1) {
        const double sc=scale*factor;
        if (sc>0) visible.push_back(media_quad(pos,w*.5*sc,h*.5*sc,rx,ry,rz));
    };
    if (kind==0) {
        const int nx=int(get("nx")),ny=int(get("ny")),nz=int(get("nz"));
        if (nx<1 || nx>16 || ny<1 || ny>16 || nz<1 || nz>12 || n!=std::min(nx*ny*nz,512)) return false;
        const double dx=get("dx"),dy=get("dy"),dz=get("dz"),row=get("row"),layer=get("layer");
        for (int i=0;i<n;++i) {
            const int iy=i/nx%ny,iz=i/(nx*ny);
            add({(i%nx-(nx-1)*.5)*dx+(iy%2 ? row : 0),(iy-(ny-1)*.5)*dy+(iz%2 ? 0 : layer),(iz-(nz-1)*.5)*dz});
        }
    } else if (kind==2) {
        const double x=get("x"),y=get("y"),z=get("z"),vx=get("vx"),vy=get("vy"),vz=get("vz");
        const double rx=get("rx"),ry=get("ry"),rz=get("rz"),time=get("time"),seed=get("seed"),lo=get("minScale");
        for (int i=1;i<=n;++i) {
            auto jitter=[&](int salt){ return 2*hash01(i,salt,seed)-1; };
            add({jitter(1)*x+jitter(10)*vx*time,jitter(2)*y+jitter(11)*vy*time,jitter(3)*z+jitter(12)*vz*time},
                ((face ? jitter(4)*35 : 0)+jitter(7)*rx*time)*radians,
                ((face ? jitter(5)*180 : 0)+jitter(8)*ry*time)*radians,
                ((face ? jitter(6)*45 : 0)+jitter(9)*rz*time)*radians,lo+(1-lo)*hash01(i,13,seed));
        }
    } else if (kind==3) {
        for (int i=0;i<n;++i) {
            const Vec v=fibonacci(i,n);
            add({v.x*r,v.y*r,v.z*r},face ? -std::asin(v.y) : 0,face ? std::atan2(v.x,-v.z) : 0);
        }
    } else if (kind==5) {
        const int axis=int(get("axis"));
        const double shift=get("shift"),pitch=get("pitch"),step=get("step"),phase=get("phase"),dr=get("dr");
        for (int i=0;i<n;++i) {
            const double a=(i*step+phase)*radians,rr=std::max(0.,r+dr*i);
            const double c=rr*std::cos(a),s=rr*std::sin(a),p=(i-(n-1)*.5)*pitch+shift;
            if (axis==0) add({p,-s,-c},face ? a : 0);
            else if (axis==2) add({c,s,p},0,0,face ? a+pi*.5 : 0);
            else add({s,p,-c},0,face ? -a : 0);
        }
    } else {
        for (int i=0;i<n;++i) {
            const double a=double(i)/n*tau-(kind==4 ? pi*.5 : 0);
            const double c=r*std::cos(a),s=r*std::sin(a);
            if (kind==4) add({c,s,0},0,0,face ? a+pi*.5 : 0);
            else add({c,0,s},0,face ? -a-pi*.5 : 0);
        }
    }
    emit_sorted(visible,out);
    return true;
}

inline bool repeat_mosaic(Vertices& out,int w,int h,int n,double gap,double phase,double seed) {
    const int cols=std::clamp(int(n*.35+1),2,8),rows=std::clamp(int(n*.25+1),2,8);
    const double width=std::max(4.,w-gap*(cols-1)),height=std::max(4.,h-gap*(rows-1));
    double widths[8],heights[8],total=0,u=0;
    for (int i=0;i<cols;++i) {
        widths[i]=1+.55*std::sin(phase+(i+1)*1.6180339+seed*.13);
        total+=widths[i];
    }
    out.reserve(4*rows*cols);
    for (int i=0;i<cols;++i) {
        const double du=widths[i]/total,x=-w*.5+u*width+i*gap,hw=du*width*.5;
        double sum=0,v=0;
        for (int j=0;j<rows;++j) {
            heights[j]=1+.55*std::cos(phase*1.15+(i+1)*2.13+(j+1)*1.73+seed*.19);
            sum+=heights[j];
        }
        for (int j=0;j<rows;++j) {
            const double dv=heights[j]/sum,y=-h*.5+v*height+j*gap,hh=dv*height*.5;
            append(out,{x+hw,y+hh,0},{hw,0,0},{0,hh,0},1,u,v,u+du,v+dv);
            v+=dv;
        }
        u+=du;
    }
    return true;
}

inline bool repeat(Params get,Vertices& out,int w,int h,int kind) {
    const int n=int(get("count"));
    const Quat q=get.orientation();
    if (n<2 || n>64 || kind<0 || kind>8 || !q.unit()) return false;
    const double t=get("progress"),time=get("time"),seed=get("seed"),spacing=get("spacing");
    if (kind==4) return repeat_mosaic(out,w,h,n,std::min(40.,std::abs(spacing)*.25),time*2.2+t*tau,seed);
    const int base=int(get("base")),flicker=int(get("flicker"));
    const double scale=get("scale"),fade=get("fade"),seq=get("sequence");
    if (scale<-.5 || scale>.5) return false;
    const double period=get("period"),floor_alpha=get("minimum"),depth=get("depth");
    const double rx=get("rx"),ry=get("ry"),rz=get("rz"),dx=get("dx"),dy=get("dy"),dz=get("dz");
    const double amplitude=get("amplitude"),cycles=get("cycles"),wave=get("wave"),speed=get("speed"),twist=get("twist");
    const bool tangent=get("tangent")!=0;
    const int cols=int(std::sqrt(n)+.5),rows=(n+cols-1)/cols;
    auto wave_y=[&](double u) {
        const double p=u*cycles+time*1.25,f=p-std::floor(p);
        if (wave==1) return (1-std::abs(4*f-2))*amplitude;
        if (wave==2) return (2*f-1)*amplitude;
        return std::sin(p*tau)*amplitude;
    };
    std::vector<Sprite> visible;
    visible.reserve(n);
    for (int i=0;i<n;++i) {
        const double k=base==1 ? i-(n-1)*.5 : (base==2 ? -i : i);
        const double u=double(i)/(n-1);
        double alpha=std::clamp(1-fade*std::abs(k),0.,1.);
        if (seq>1e-4) alpha*=std::clamp((t-u*seq)/std::max(.05,1-seq),0.,1.);
        if (flicker) {
            const double per=period*(.45+1.10*hash01(i+1,41,seed));
            const double c=std::cos(tau*(time/std::max(per,.05))+hash01(i+1,43,seed)*tau);
            alpha*=floor_alpha+(1-floor_alpha)*(flicker==2 ? (c>=0 ? 1. : 0.) : .5+.5*c);
        }
        if (alpha<=.01) continue;
        Vec v{};
        Quat rot=q;
        double roll=0;
        switch (kind) {
        case 0:
            v={spacing*k*t,spacing*.25*k*t,depth*.35*k*t};
            roll=rz*(k/n)*radians;
            break;
        case 1: {
            roll=double(i)/n*tau*t;
            const double r=std::max(std::abs(spacing)*2.2,std::min(w,h)*.45);
            v={std::cos(roll)*r,std::sin(roll)*r,0};
            break;
        }
        case 2:
            v={(i%cols-(cols-1)*.5)*(w*.55+spacing)*t,(i/cols-(rows-1)*.5)*(h*.55+spacing)*t,0};
            break;
        case 3: {
            roll=u*tau*2*t;
            const double r=std::abs(spacing)*(.5+2*u);
            v={std::cos(roll)*r,(u-.5)*depth*3,std::sin(roll)*r};
            break;
        }
        case 5: {
            const double span=(std::abs(spacing)>1 ? spacing : 64)*(n-1)*t;
            v={(u-.5)*span,wave_y(u)*t,0};
            if (tangent && std::abs(span)>.001) roll=std::atan2((wave_y(u+.004)-wave_y(u-.004))*t,.008*span);
            break;
        }
        case 6:
            v={dx*k*t,dy*k*t,dz*k*t};
            rot=Quat::euler(rx*k*t,ry*k*t,rz*k*t);
            break;
        case 7: {
            const double step=std::max(8.,std::abs(spacing)>1 ? std::abs(spacing) : 100.),length=step*n;
            const double raw=step*i+speed*time,z=raw-std::floor(raw/length)*length;
            v.z=(base==1 ? z-length*.5 : (base==2 ? -z : z))*t;
            const double edge=z/length;
            roll=edge*twist*radians;
            alpha*=std::min({1.,edge*8,(1-edge)*8});
            if (alpha<=0) continue;
            break;
        }
        case 8: {
            const double sx=(w*.8660254+spacing)*t,sy=(h*.75+spacing*.8660254)*t;
            v={(i%cols-(cols-1)*.5)*sx+(i/cols%2 ? sx*.5 : 0)-sx*.25,(i/cols-(rows-1)*.5)*sy,0};
            break;
        }
        }
        const double sc=std::max(.04,std::pow(1+scale,std::abs(k)));
        visible.push_back(oriented(kind==6 ? v : rot.rotate(v),rot,w*.5*sc,h*.5*sc,alpha,roll));
    }
    emit_sorted(visible,out);
    return true;
}

// Modes 9..12 accept complete primitives in submission order. The color
// payload uses straight RGB, matching Script2 and draw_poly_to_resource on 2.1.24.
template<class Vertex>
inline bool packed_sprites(SCRIPT_MODULE_PARAM* p, std::vector<Vertex>& out, bool triangles, bool extended=false) {
    if (!p->get_param_array_num || !p->get_param_array_double) return false;
    constexpr bool colored=std::is_same_v<Vertex,VERTEX_COLOR>;
    constexpr int stride=colored ? 7 : 6;
    const int n=p->get_param_array_num(1);
    if (n<=0 || n>(triangles ? 65535 : 16384)*stride || n%(stride*(triangles ? 3 : 4))) return false;
    const size_t count=size_t(n/stride);
    out.resize(count);
    Vertex* dst=out.data();
    const auto read=p->get_param_array_double;
    auto ok_pos=[](double x) noexcept { return std::isfinite(x) && std::abs(x)<=1e6; };
    auto ok_unit=[](double x) noexcept { return x>=0.0 && x<=1.0; };
    auto ok_uv=[extended](double x) noexcept { return extended ? (std::isfinite(x) && std::abs(x)<=16384.0) : (x>=0.0 && x<=1.0); };
    for (int i=0;i<n;i+=stride) {
        const double x=read(1,i), y=read(1,i+1), z=read(1,i+2);
        if (!ok_pos(x) || !ok_pos(y) || !ok_pos(z)) { out.clear(); return false; }
        if constexpr (colored) {
            const double r=read(1,i+3), g=read(1,i+4), b=read(1,i+5), a=read(1,i+6);
            if (!ok_unit(r) || !ok_unit(g) || !ok_unit(b) || !ok_unit(a)) { out.clear(); return false; }
            *dst++={float(x),float(y),float(z),float(r),float(g),float(b),float(a)};
        } else {
            const double u=read(1,i+3), v=read(1,i+4), a=read(1,i+5);
            if (!ok_uv(u) || !ok_uv(v) || !ok_unit(a)) { out.clear(); return false; }
            *dst++={float(x),float(y),float(z),float(u),float(v),float(a)};
        }
    }
    return true;
}

// A translated batch consists of one relative face with full attributes
// followed by XYZ origins. Expand in input order, with the same bounds
// and single final float conversion as packed_sprites.
template<class Vertex>
inline bool translated_sprites(SCRIPT_MODULE_PARAM* p,std::vector<Vertex>& out,bool triangles,bool extended) {
    if (!p->get_param_array_num || !p->get_param_array_double) return false;
    constexpr bool color=std::is_same_v<Vertex,VERTEX_COLOR>;
    constexpr int stride=color ? 7 : 6;
    const int arity=triangles ? 3 : 4, header=arity*stride;
    const int n=p->get_param_array_num(1);
    if (n<=header || n>header+3*(triangles ? 21845 : 4096) || (n-header)%3) return false;
    const auto read=p->get_param_array_double;
    double face[4][stride];
    for (int i=0;i<header;++i) {
        const double x=read(1,i);
        const int k=i%stride;
        const bool uv=extended && !color && (k==3 || k==4);
        if (!std::isfinite(x) || (k<3 ? std::abs(x)>2.e6 : uv ? std::abs(x)>16384 : (x<0 || x>1))) return false;
        face[i/stride][k]=x;
    }
    out.resize(size_t((n-header)/3)*arity);
    Vertex* dst=out.data();
    for (int i=header;i<n;i+=3) {
        const double x=read(1,i),y=read(1,i+1),z=read(1,i+2);
        for (int j=0;j<arity;++j) {
            const auto& f=face[j];
            const double a=x+f[0],b=y+f[1],c=z+f[2];
            if (!(std::abs(a)<=1.e6 && std::abs(b)<=1.e6 && std::abs(c)<=1.e6)) { out.clear(); return false; }
            if constexpr (color) *dst++={float(a),float(b),float(c),float(f[3]),float(f[4]),float(f[5]),float(f[6])};
            else *dst++={float(a),float(b),float(c),float(f[3]),float(f[4]),float(f[5])};
        }
    }
    return true;
}

// XPBD already supplies a row-major XYZ grid. Read each coordinate once
// through the Script2 ABI and expand into the existing triangle stream here.
inline bool grid_xyz(SCRIPT_MODULE_PARAM* p,Vertices& out,int nx,double offset_y) {
    if (!p->get_param_array_num || !p->get_param_array_double || nx<2 || nx>64 ||
        !std::isfinite(offset_y) || std::abs(offset_y)>1.e6) return false;
    const int n=p->get_param_array_num(1);
    if (n<6*nx || n>3*nx*64 || n%(nx*3)) return false;
    const int ny=n/(nx*3);
    VERTEX_TEXTURE rows[2][64]{};
    out.reserve((nx-1)*(ny-1)*6);
    for (int j=0;j<ny;++j) {
        auto& row=rows[j&1];
        const auto& prev=rows[(j&1)^1];
        for (int i=0;i<nx;++i) {
            const int k=3*(j*nx+i);
            const double x=p->get_param_array_double(1,k);
            const double y=p->get_param_array_double(1,k+1)+offset_y;
            const double z=p->get_param_array_double(1,k+2);
            if (!(std::abs(x)<=1.e6 && std::abs(y)<=1.e6 && z>-1023. && z<=1.e6)) { out.clear(); return false; }
            row[i]={float(x),float(y),float(z),float(i)/(nx-1),float(j)/(ny-1),1.f};
            if (i && j) {
                out.push_back(prev[i-1]); out.push_back(prev[i]); out.push_back(row[i]);
                out.push_back(prev[i-1]); out.push_back(row[i]); out.push_back(row[i-1]);
            }
        }
    }
    return true;
}

inline bool sprites(SCRIPT_MODULE_PARAM* p, Vertices& out, int w, int h) {
    if (!p->get_param_table_double) return false;
    auto get=[p](const char* name,double lo=0,double hi=1) {
        return finite(p->get_param_table_double(1,name),lo,hi);
    };
    const int count=int(get("count",0,3000));
    if (!count) return false;
    const bool rate=get("rate")!=0;
    const double time=get("time",0,1000020), life=get("life",.1,30), stagger=get("stagger",0,20);
    const int batch=int(get("batch",1,24)), shape=int(get("shape",0,5));
    const uint32_t seed=uint32_t(get("seed",0,2147483647));
    const double radius=get("radius",0,1600), scale=get("scale",.01,4), fade=get("fade");
    const double sw=get("sw",64,8192), sh=get("sh",64,8192);
    const double speed=get("speed",0,2400), accel=get("accel",-1200,1200);
    const double dir=get("direction",-7,7), spread=get("spread",0,7);
    const double js=get("js"), jl=get("jl"), jz=get("jz"), ja=get("ja");
    const double jr=get("jr"), jg=get("jg"), jw=get("jw");
    // Limit a saturated emitter to the most recent live slots.
    const int64_t last=rate ? int64_t(std::floor(time*count))+1 : count;
    const int64_t first=rate ? std::max({int64_t(1),last-2999,int64_t(std::floor((time-life*(1+jl))*count))+1}) : 1;
    std::vector<Sprite> visible;
    visible.reserve(size_t(last-first+1));
    for (int64_t i=first;i<=last;++i) {
        const int64_t group=(i-1)/batch;
        Random rng{seed+uint32_t(i)*7919u,uint32_t(i)*101u+17u};
        const double birth=batch>1 ? Random{seed+uint32_t(group)*4093u,uint32_t(group)*53u+7u}.next() : rng.next();
        const double age=time-(rate ? double(group*batch)/count : birth*stagger);
        if (age<0 || age>life*(1+jl)) continue;
        const double u1=rng.next(), u2=rng.next(), u3=rng.next();
        const double u4=rng.next(), u5=rng.next(), u6=rng.next();
        const double r0=rng.next(), r1=rng.next(), r2=rng.next();
        const double duration=std::max(.05,life*(1+(2*r0-1)*jl));
        if (age>duration) continue;
        const double t=age/duration, k=std::min(1.0,8*t);
        const double sc=scale*(1-.65*t)*std::max(.05,1+(2*r1-1)*jz);
        const double alpha=k*k*(3-2*k)*(1-.85*t*t)*fade*(1-r2*ja);
        if (sc<=.001 || alpha<=.001) continue;

        Vec pos{};
        if (shape==1) pos={(2*u1-1)*radius,(2*u2-1)*radius,(2*u3-1)*radius};
        if (shape==2) {
            const double y=1-(2*((i-1)%count)+1.0)/count;
            const double a=2.39996322972865332*double(i-1)+.25*u1;
            const double r=radius*(.45+.55*u2), ring=r*std::sqrt(std::max(0.0,1-y*y));
            pos={ring*std::cos(a),y*r,ring*std::sin(a)};
        }
        if (shape==3) {
            const double a=u1*(360*radians), r=radius*(.85+.3*u2);
            pos={r*std::cos(a),r*std::sin(a),(u3-.5)*radius*.2};
        }
        if (shape==4) {
            const double r=(2*u1-1)*radius;
            pos={-std::sin(dir)*r,std::cos(dir)*r,(u2-.5)*radius*.15};
        }
        if (shape==5) pos={(u1-.5)*sw,(u2-.5)*sh,(u3-.5)*radius};

        const double theta=dir+(u4-.5)*spread, phi=(u5-.5)*spread*.5;
        const double v=speed*(1+(2*u6-1)*js), planar=std::cos(phi)*v;
        Vec velocity{std::cos(theta)*planar,std::sin(theta)*planar,std::sin(phi)*v};
        const double wind=(2*r2-1)*jw*120, gravity=240*(1+(2*r1-1)*jg);
        // Integrate linear drag exactly between changes of thrust direction.
        const int n=accel==0 ? 1 : std::clamp(int(std::ceil(age*14)),1,16);
        const double dt=age/n, q=.22*dt, m=-std::expm1(-q)/.22;
        const double f=q<1e-4 ? dt*dt*(.5-q/6+q*q/24) : (dt-m)/.22;
        for (int step=0;step<n;++step) {
            const auto [vx,vy,vz]=velocity;
            const double length=accel==0 ? 0 : std::sqrt(vx*vx+vy*vy+vz*vz);
            const double push=length>1e-4 ? accel/length : 0;
            auto advance=[&](double& x,double& vel,double a) {
                x+=m*vel+f*a;
                vel+=m*(a-.22*vel);
            };
            advance(pos.x,velocity.x,wind+push*vx);
            advance(pos.y,velocity.y,gravity+push*vy);
            advance(pos.z,velocity.z,push*vz);
        }
        const double spin=140*radians*(1+(2*r0-1)*jr)*age;
        const double a=(u1-.5)*(360*radians)+(2*u4-1)*spin;
        const double b=(u2-.5)*(360*radians)+(2*u5-1)*spin;
        const double c=(u3-.5)*(360*radians)+(2*u6-1)*spin;
        const double sx=std::sin(a), sy=std::sin(b), sz=std::sin(c);
        const double cx=std::cos(a), cy=std::cos(b), cz=std::cos(c);
        const double x=w*.5*sc,y=h*.5*sc;
        visible.push_back({pos,{x*cy*cz,x*(cx*sz+sx*sy*cz),x*(sx*sz-cx*sy*cz)},
                              {-y*cy*sz,y*(cx*cz-sx*sy*sz),y*(sx*cz+cx*sy*sz)},alpha});
    }
    emit_sorted(visible,out);
    return true;
}

} // namespace gfxcore::quads

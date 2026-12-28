#pragma once

#include "sprite_batch.hpp"

namespace gfxcore::quads {

// B.circular_layout's textured modes. The host owns projection and camera
// transforms. Preserve row order and the original diagonal of every quad.
inline bool circular_layout(Params get,Vertices& out,int w,int h,int mode) {
    if (mode<1 || mode>3 || w<1 || w>8192 || h<1 || h>8192) return false;
    constexpr int max_sides=72;
    const double sides_arg=get("sides"),rings_arg=get("rings"),axis_arg=get("axis");
    const int sides=int(sides_arg),rings=int(rings_arg),axis=int(axis_arg);
    const double rad=get("rad"),angle=get("angle"),arc=get("arc");
    const double bend=get("bend"),twist=get("twist"),gap=get("gap"),inside=get("inward");
    if (sides<3 || sides>max_sides || sides!=sides_arg || rings<1 || rings>48 || rings!=rings_arg ||
        axis<0 || axis>2 || axis!=axis_arg || (inside!=0 && inside!=1) ||
        std::abs(rad)>4000 || std::abs(angle)>720003600 || arc<10 || arc>360 || bend<0 || bend>5 ||
        std::abs(twist)>720 || std::abs(gap)>200) return false;

    const bool inward=inside!=0;
    out.reserve(size_t(sides)*rings*4);
    auto vertex=[&](double x,double y,double z,double u,double v) {
        Vec p{x,y,z};
        if (axis==0) p={y,-x,z};
        if (axis==2) p={x,z,-y};
        return VERTEX_TEXTURE{float(p.x),float(p.y),float(p.z),float(inward ? 1-u : u),float(v),1.f};
    };
    auto emit=[&](const VERTEX_TEXTURE& a,const VERTEX_TEXTURE& b,
                  const VERTEX_TEXTURE& c,const VERTEX_TEXTURE& d) {
        out.push_back(inward ? d : a);
        out.push_back(inward ? c : b);
        out.push_back(inward ? b : c);
        out.push_back(inward ? a : d);
    };

    if (mode==1) {
        // Each panel is tangent to the prism. Rows may have different twists
        // and gaps, so their boundary positions are deliberately independent.
        const double half_w=(double(w)/sides)*.5,step_h=double(h)/rings,half_h=step_h*.5;
        const double radius=std::max(4.,half_w/std::tan(pi/sides)+(rad-260));
        const double height=h+(rings-1)*gap,du=1./sides,dv=1./rings;
        const double last=std::max(1,rings-1);
        for (int j=0;j<rings;++j) {
            const double y=-height*.5+half_h+j*(step_h+gap);
            const double y0=y-half_h,y1=y+half_h,v0=j*dv,v1=(j+1)*dv;
            const double phase=angle+twist*(j/last-.5);
            for (int i=0;i<sides;++i) {
                const double a=(phase+(i+.5)*(arc/sides))*radians;
                const double s=std::sin(a),c=std::cos(a),cx=radius*s,cz=-radius*c;
                const double tx=half_w*c,tz=half_w*s,u0=i*du,u1=(i+1)*du;
                emit(vertex(cx-tx,y0,cz-tz,u0,v0),vertex(cx+tx,y0,cz+tz,u1,v0),
                     vertex(cx+tx,y1,cz+tz,u1,v1),vertex(cx-tx,y1,cz-tz,u0,v1));
            }
        }
        return true;
    }

    // Evaluate each surface point once, including the distinct U=0 and U=1
    // seam samples. Keep only the two rows adjacent to the current strip.
    const double radius=std::max(8.,rad),longitude=arc*radians;
    const double latitude=std::clamp((arc/360)*pi,.1,pi);
    const double cg=std::cos(angle*radians),sg=std::sin(angle*radians);
    const bool flat=bend<=1e-4;
    const double rb=flat ? radius : std::max(4.,radius/bend);
    struct Column { double u,s,c; };
    std::array<Column,max_sides+1> columns{};
    for (int i=0;i<=sides;++i) {
        auto& col=columns[i];
        col.u=double(i)/sides;
        if (!flat && (mode==3 || twist==0)) {
            const double theta=(col.u-.5)*(longitude*bend);
            col.s=std::sin(theta);
            col.c=std::cos(theta);
        }
    }
    std::array<VERTEX_TEXTURE,max_sides+1> rows[2];
    for (int j=0;j<=rings;++j) {
        auto& row=rows[j&1];
        const double v=double(j)/rings;
        const double offset=mode==2 ? (v-.5)*twist*radians : 0;
        double y=-h*.5+v*h,ring=rb;
        if (mode==3) {
            if (flat) y=(v-.5)*(radius*latitude);
            else {
                const double phi=std::clamp((v-.5)*(latitude*bend),-pi*.5,pi*.5);
                y=rb*std::sin(phi);
                ring=rb*std::cos(phi);
            }
        }
        for (int i=0;i<=sides;++i) {
            const auto& col=columns[i];
            double x,z;
            if (flat) {
                x=(col.u-.5)*(radius*longitude)+offset*radius;
                z=-radius;
            } else if (mode==2 && twist!=0) {
                const double a=(col.u-.5)*(longitude*bend)+offset;
                x=rb*std::sin(a);
                z=-rb*std::cos(a)+(rb-radius);
            } else {
                x=ring*col.s;
                z=-ring*col.c+(rb-radius);
            }
            row[i]=vertex(x*cg-z*sg,y,x*sg+z*cg,col.u,v);
        }
        if (j>0) {
            const auto& prev=rows[(j-1)&1];
            for (int i=0;i<sides;++i) emit(prev[i],prev[i+1],row[i+1],row[i]);
        }
    }
    return true;
}

} // namespace gfxcore::quads

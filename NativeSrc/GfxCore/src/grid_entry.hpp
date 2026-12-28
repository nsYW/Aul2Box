#pragma once
#include "sprite_batch.hpp"

namespace gfxcore::quads {

// Shared transform parameters, followed only by timing samples for custom curves.
inline bool grid_entry(SCRIPT_MODULE_PARAM* p,Vertices& out,int w,int h,int nx,int ny) {
    if (!p->get_param_array_num || !p->get_param_array_double || nx<1 || ny<1 || nx>64 || ny>64) return false;
    const int len=p->get_param_array_num(1);
    constexpr int prefix=17;
    if (len<prefix) return false;
    auto get=[p](int i){return finite(p->get_param_array_double(1,i),-1e6,1e6);};
    const double u=get(0), span=std::clamp(get(1),0.,.9999);
    const int order=int(get(2));
    const double seed=get(3), spread=get(4), angle=get(5), cone=get(6);
    const double dx=get(7),dy=get(8),dz=get(9),zoom=get(10),aspect=get(11);
    const double rx=get(12),ry=get(13),rz=get(14),transparency=get(15);
    const int timing=int(get(16));
    if (order<0 || order>6 || timing<0 || timing>2) return false;
    const int samples=timing==0 ? 0 : timing==1 ? nx+ny-1 : nx*ny;
    if (len!=prefix+samples || (timing==1 && order>1)) return false;
    double diagonal[127];
    if (timing==1) for (int i=0;i<samples;++i) diagonal[i]=get(prefix+i);
    const double lo=std::sqrt(double((nx+1)%2+(ny+1)%2));
    const double hi=std::sqrt(double((nx-1)*(nx-1)+(ny-1)*(ny-1)));
    auto random=[](int k,double sd) {
        const double t=std::sin(k*127.1+sd*74.7)*43758.5453123;
        return t-std::floor(t);
    };
    return emit_tiles(out,w,h,nx,ny,0,[&](int i,int j){
        const int k=i+j*nx;
        double r;
        if (timing==1) r=diagonal[i+j];
        else if (timing==2) r=get(prefix+k);
        else {
            double rank=0.;
            if (nx*ny>1) {
                if (order<=1) {
                    rank=double(i+j)/(nx+ny-2);
                    if (order==1) rank=1.-rank;
                } else if (order<=3) {
                    if (hi>lo) {
                        const double x=2*i-nx+1,y=2*j-ny+1;
                        rank=(std::sqrt(x*x+y*y)-lo)/(hi-lo);
                        if (order==3) rank=1.-rank;
                    }
                } else if (order==4) rank=random(k+1,seed);
                else if (order==5) rank=double(i)/std::max(1,nx-1);
                else rank=double(j)/std::max(1,ny-1);
            }
            const double q=1.-std::clamp((u-span*rank)/(1.-span),0.,1.);
            r=q*q;
        }
        double x=dx,y=dy;
        if (spread>0.) {
            const double a=(angle+(random(k+1,seed+173)-.5)*cone)*radians;
            x+=spread*std::sin(a);
            y-=spread*std::cos(a);
        }
        return [values=std::array<double,9>{x*r,y*r,dz*r,1+(zoom-1)*r,rx*r,ry*r,rz*r,1-transparency*r,aspect*r}](int n) {
            return std::clamp(values[n],-1e6,1e6);
        };
    });
}
} // namespace gfxcore::quads

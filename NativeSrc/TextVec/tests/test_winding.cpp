#include "vector_tess.hpp"
#include <cstdio>
using namespace textvec;
int main(){
    Polyline2D outer={{{0,0},{10,0},{10,10},{0,10}},true};
    Polyline2D inner={{{2,2},{8,2},{8,8},{2,8}},true};
    for(int rev=0;rev<=1;++rev){
        for(auto rule:{FillRule::NonZero,FillRule::EvenOdd}){
            std::vector<Vec2> v; std::vector<uint32_t> idx;
            triangulate_polygons_earcut({outer,inner},rule,v,idx);
            double area=0;
            for(size_t i=0;i<idx.size();i+=3){
                auto a=v.at(idx[i]), b=v.at(idx[i+1]), c=v.at(idx[i+2]);
                area+=std::abs((b.x-a.x)*(c.y-a.y)-(b.y-a.y)*(c.x-a.x))*.5;
            }
            const double expected = !rev && rule==FillRule::NonZero ? 100 : 64;
            if (std::abs(area - expected) > 1e-5) return 1;
            printf("rule=%d reverse=%d sum_area=%.4f triangles=%zu\n",(int)rule,rev,area,idx.size()/3);
        }
        std::reverse(inner.pts.begin(),inner.pts.end());
    }
}

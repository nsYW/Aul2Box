#pragma once

namespace gfxcore {

// Both ぼかし and 発光 are separable pairs of odd box filters. The latter
// adds four independently filtered copies of the same highlights. Build
// from smallest to largest so a pass never has to clear unused margins.
struct BoxFilterPlan {
    static constexpr int Source=3;
    struct alignas(16) Region {
        int length_in, length_out, lines, radius;
        int vertical, fixed_size, run;
        float gain;
        int stage, inset;
        float intensity, threshold;
    };
    static_assert(sizeof(Region)==48);
    struct Pass {
        Region area;
        int input, accumulation, output;
    };
    Pass passes[16]{};
    int count=0;

    BoxFilterPlan(int w,int h,int rx,int ry,bool fixed,const GpuCommand* glow) {
        int previous=Source,previous_radius=0;
        for (int level=glow ? 3 : 0;level>=0;--level) {
            // Slot zero holds the vertical pass. Alternate horizontal outputs
            // between slots one and two, never reading and writing the same UAV.
            const int begin=count,other=previous==1 ? 2 : 1;
            int width=w,height=h,input=Source;
            auto add=[&](int radius,bool vertical) {
                if (!radius) return;
                auto& pass=passes[count++];
                int& length=vertical ? height : width;
                const int result=length+(fixed ? 0 : 2*radius);
                pass.area={length,result,vertical ? width : height,radius,vertical,
                    fixed ? (glow ? 2 : 1) : 0,radius<=16 ? 16 : radius<=128 ? 64 : 128,
                    1.f/float(2*radius+1),0,0,0,0};
                pass.input=pass.accumulation=input;
                pass.output=input==0 ? other : 0;
                input=pass.output;
                length=result;
            };
            const int x=rx>>level,y=ry>>level;
            // Odd radii need the wider pass first, especially at fixed edges.
            add((y+1)/2,true); add((x+1)/2,false);
            add(y/2,true); add(x/2,false);
            if (glow) {
                auto& first=passes[begin].area;
                first.stage=1;
                first.intensity=glow->shift_x;
                first.threshold=glow->shift_y;
                auto& last=passes[count-1];
                last.area.stage=2;
                last.area.inset=fixed ? 0 : x-previous_radius;
                last.accumulation=previous;
                previous=last.output;
                previous_radius=x;
            }
        }
    }
};

} // namespace gfxcore

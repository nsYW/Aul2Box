#pragma once
#include "aul2box_common.hpp"
#include <span>

namespace sgfx::numeric {
enum class Kernel { bezier_lut, nurbs_arclen, particle_flight, motion, boids, emitter };
using Input=std::span<const double>;
using Output=std::span<double>;
namespace baseline { bool evaluate(Kernel,Input,Output); }
namespace avx2 { bool evaluate(Kernel,Input,Output); }

inline std::atomic<uint64_t> batches{},samples{},fallbacks{};
inline void reset() noexcept {
    batches.store(0);
    samples.store(0);
    fallbacks.store(0);
}

// No retained host state. The SIMD decision is made once per batch, outside
// the inner loops. Keep the existing API names for installed scripts.
inline bool run(Kernel id,Input args,Output out) {
    const auto fn=&active_simd()==&g_simd_avx2 ? avx2::evaluate : baseline::evaluate;
    if(!fn(id,args,out)) return false;
    batches.fetch_add(1,std::memory_order_relaxed);
    samples.fetch_add(out.size(),std::memory_order_relaxed);
    return true;
}

inline bool bezier(SCRIPT_MODULE_PARAM* p, std::vector<double>& out) {
    if (!p->get_param_num || !p->get_param_double || p->get_param_num() != 5) return false;
    std::array<double, 5> args{};
    for (int i = 0; i < 5; ++i) {
        if (host_has_param_type(p) && p->get_param_type(i) != PARAM_TYPE::NUMBER) return false;
        args[i] = p->get_param_double(i);
        if (!std::isfinite(args[i])) return false;
    }
    for (int i : {0, 2}) {
        if (args[i] < 0 || args[i] > 1 || args[i+1] < -3 || args[i+1] > 4) return false;
    }
    if (args[4] < 1 || args[4] > 4096 || std::floor(args[4]) != args[4]) return false;
    out.resize(static_cast<size_t>(args[4]));
    return run(Kernel::bezier_lut, args, out) && out.back() == 1.0;
}

inline bool arclen(SCRIPT_MODULE_PARAM* p, std::vector<double>& out) {
    if (!p->get_param_num || !p->get_param_double || p->get_param_num() != 3 ||
        !p->get_param_array_num || !p->get_param_array_double) return false;
    if (host_has_param_type(p) &&
        (p->get_param_type(0) != PARAM_TYPE::TABLE ||
         p->get_param_type(1) != PARAM_TYPE::NUMBER ||
         p->get_param_type(2) != PARAM_TYPE::NUMBER)) return false;
    constexpr int max_coords = 17 * 4;
    const int size = p->get_param_array_num(0);
    if (size < 8 || size > max_coords || size % 4 != 0) return false;
    const double n = size / 4;
    const double degree = p->get_param_double(1), segments = p->get_param_double(2);
    if (!std::isfinite(degree) || degree < 1 || degree > 5 || degree >= n ||
        std::floor(degree) != degree || !std::isfinite(segments) || segments < 4 ||
        segments > 512 || std::floor(segments) != segments) return false;
    std::array<double, 3 + max_coords> args{n, degree, segments};
    for (int i = 0; i < size; ++i) {
        const double value = p->get_param_array_double(0, i);
        if (!std::isfinite(value) || std::abs(value) > 1e12 || (i % 4 == 3 && value < 1e-6))
            return false;
        args[3 + i] = value;
    }
    out.resize(static_cast<size_t>(segments));
    return run(Kernel::nurbs_arclen, std::span(args).first(3 + size), out);
}

inline bool flight(SCRIPT_MODULE_PARAM* p, std::vector<double>& out) {
    if (!p->get_param_num || !p->get_param_double || p->get_param_num()!=10) return false;
    std::array<double,10> args{};
    for (int i=0;i<10;++i) {
        if (host_has_param_type(p) && p->get_param_type(i)!=PARAM_TYPE::NUMBER) return false;
        args[i]=p->get_param_double(i);
        if (!std::isfinite(args[i])) return false;
    }
    const auto& [count,seed,w,h,depth,travel,path,cols,sx,sy]=args;
    if (count<1 || count>4225 || seed<0 || seed>99999 ||
        w<1 || w>16384 || h<1 || h>16384 || depth<0 || depth>1000 ||
        (depth>0 && depth<1e-6) || travel<0 || travel>2.4e9 ||
        path<0 || path>2 || cols<0 || cols>65 || sx<0 || sx>90 || sy<0 || sy>90)
        return false;
    for (double v : {count,seed,path,cols}) if (std::floor(v)!=v) return false;
    const int n=static_cast<int>(count), nx=static_cast<int>(cols);
    if (nx ? (nx<2 || n%nx || n/nx<2 || n/nx>65) : n>2000) return false;
    out.resize(static_cast<size_t>(n)*(nx ? 3 : 6));
    return run(Kernel::particle_flight,args,out);
}

inline bool particle_integrate(SCRIPT_MODULE_PARAM* p, std::vector<double>& out) {
    const int n=p->get_param_num ? p->get_param_num() : 0;
    if (n<3 || n>6 || !p->get_param_array_num || !p->get_param_array_double) return false;
    // The first three arrays are mandatory. Later arrays can be skipped with {}
    // if the following modifier is present. All sizes are checked before copying.
    constexpr int sizes[]={16,7,4,14};
    constexpr int header=16+7+4+14+2+2;
    std::array<double,header+9+6*3+12+16*3> args{};
    int at=0;
    bool collision=false,curl=false;
    for (int i=0;i<n;++i) {
        if (host_has_param_type(p) && p->get_param_type(i)!=PARAM_TYPE::TABLE) return false;
        const int size=p->get_param_array_num(i);
        if (i==3 && size==0 && n>4) {
            // Reserve the fixed collider prefix, but do not return hit records.
            args[at]=-1;
            at+=14;
            continue;
        }
        if (i<4) {
            if (i==1 && size==9) curl=true;
            else if (size!=sizes[i]) return false;
            if (i==3) collision=true;
        } else if (i==4) {
            if (!(size==0 && n==6) && (size<9 || size>27 || size%3!=0)) return false;
            args[41]=size;
            at=header;
        } else {
            if (size<12 || size>60 || size==15 || size%3!=0) return false;
            args[42]=size;
        }
        for (int j=0;j<size;++j) {
            const double v=p->get_param_array_double(i,j);
            if (!std::isfinite(v)) return false;
            if (i==1 && j>=7) args[43+j-7]=v;
            else args[at++]=v;
        }
    }
    if (curl) {
        if (args[15]!=0 || args[43]<0 || args[43]>1200 || args[44]<.0005 || args[44]>.1 ||
            args[2]>2147483647) return false;
        if (!collision) args[27]=-1;
        if (at<header) at=header;
    }
    for (int i : {0,1,2,3,8,15}) if (args[i]!=std::floor(args[i])) return false;
    // Absolute ids are allowed beyond 2^32. Keep every seed multiplication
    // in the exactly representable integer range used by the scalar stream.
    if (args[0]<1 || args[0]>1e11 || args[1]<1 || args[1]>3000 ||
        args[2]<0 || args[2]>4294967295.0 || args[3]<1 || args[3]>24 ||
        args[4]<0 || args[4]>1e7 || args[5]<0 || args[5]>1e5 ||
        args[6]<.05 || args[6]>30 || args[7]<0 || args[7]>20 ||
        args[8]<0 || args[8]>5 || args[9]<0 || args[9]>4096 ||
        std::abs(args[10])>7 || args[11]<0 || args[11]>1000 ||
        args[12]<0 || args[12]>1e6 || args[13]<1 || args[13]>16384 ||
        args[14]<1 || args[14]>16384 || args[15]<0 || args[15]>3000) return false;
    for (int i=16;i<23;++i) if (std::abs(args[i])>1e6) return false;
    for (int i=23;i<27;++i) if (args[i]<0 || args[i]>1) return false;
    if (collision) {
        // Optional collision settings are only valid for deferred emitters.
        if (args[15]!=0 || (args[27]!=0 && args[27]!=1) || std::abs(args[28])>2000 ||
            args[33]!=std::floor(args[33]) || args[33]<0 || args[33]>3) return false;
        for (int i=29;i<=31;++i) if (args[i]!=0 && (args[i]<40 || args[i]>2400)) return false;
        if ((args[30]==0)!=(args[31]==0) || (args[30]>0 && args[29]==0)) return false;
        if (args[32]!=0 && (args[32]<20 || args[32]>800)) return false;
        for (int i=34;i<=36;++i) if (args[i]<0 || args[i]>1) return false;
        for (int i=37;i<=39;++i) if (std::abs(args[i])>1e7) return false;
        if (args[40]!=0 && (args[40]<12 || args[40]>2000)) return false;
    }
    if (n>=5) {
        if (args[15]!=0) return false;
        const int na=static_cast<int>(args[41]), np=static_cast<int>(args[42]);
        const auto integer=[](double v,int lo,int hi){ return v>=lo && v<=hi && v==std::floor(v); };
        if (na) {
            const double* a=args.data()+header;
            if (std::abs(a[0])>1600 || a[1]<20 || a[1]>2400 || a[5]<4 || a[5]>300 ||
                !integer(a[6],0,3) || !integer(a[7],0,1) || !integer(a[8],0,1)) return false;
            for (int i=2;i<=4;++i) if (std::abs(a[i])>4000) return false;
            for (int i=9;i<na;++i) if (std::abs(a[i])>4000) return false;
        }
        if (np) {
            const double* path=args.data()+header+na;
            if (!integer(path[0],0,5) || path[1]<10 || path[1]>1600 ||
                !integer(path[2],2,32) || !integer(path[3],2,32) || !integer(path[4],1,16) ||
                std::abs(path[5])>2000 || std::abs(path[6])>2000 || path[7]<0 || path[7]>.951 ||
                !integer(path[8],0,1) || !integer(path[9],0,1) ||
                std::abs(path[10])>1.571 || path[11]<0 || path[11]>3.142) return false;
            for (int i=12;i<np;++i) if (std::abs(path[i])>4000) return false;
        }
    }
    out.resize((collision ? 22 : 18)*static_cast<size_t>(args[1]));
    return run(Kernel::emitter,std::span<const double>(args).first(at),out);
}

inline bool boids(SCRIPT_MODULE_PARAM* p, std::vector<double>& out) {
    if (!p->get_param_num || p->get_param_num()!=16 || !p->get_param_double ||
        !p->get_param_array_num || !p->get_param_array_double) return false;
    if (host_has_param_type(p)) {
        for (int i=0;i<16;++i)
            if (p->get_param_type(i)!=(i<6 ? PARAM_TYPE::TABLE : PARAM_TYPE::NUMBER)) return false;
    }
    const int n=p->get_param_array_num(0);
    if (n<1 || n>2000) return false;
    for (int i=1;i<6;++i) if (p->get_param_array_num(i)!=n) return false;
    constexpr double lo[]={1,.001,10,0,0,0,0,1,1,1};
    constexpr double hi[]={90,1,2000,5,5,5,400,4096,4096,2048};
    std::vector<double> args(11+6*n);
    args[0]=n;
    for (int i=0;i<10;++i) {
        const double v=p->get_param_double(i+6);
        if (!std::isfinite(v) || v<lo[i] || v>hi[i] || (i==0 && v!=std::floor(v))) return false;
        args[i+1]=v;
    }
    for (int i=0;i<6;++i) for (int j=0;j<n;++j) {
        const double v=p->get_param_array_double(i,j);
        if (!std::isfinite(v) || std::abs(v)>500000) return false;
        args[11+i*n+j]=v;
    }
    out.resize(6*n);
    return run(Kernel::boids,args,out);
}

inline bool motion(SCRIPT_MODULE_PARAM* p, std::vector<double>& out) {
    if (!p->get_param_num || !p->get_param_double || p->get_param_num()!=12) return false;
    std::array<double,12> args{};
    for (int i=0;i<12;++i) {
        if (host_has_param_type(p) && p->get_param_type(i)!=PARAM_TYPE::NUMBER) return false;
        args[i]=p->get_param_double(i);
        if (!std::isfinite(args[i])) return false;
    }
    const auto& [nx,ny,order,seed,u,delay,mode,id,x1,y1,x2,y2]=args;
    for (double v : {nx,ny,order,seed,id}) if (std::floor(v)!=v) return false;
    if (nx<1 || ny<1 || nx>4096 || ny>4096 || nx*ny>4096 ||
        order < -1 || order>6 || std::abs(seed)>1e6 || std::abs(u)>1e6 ||
        (order==-1 ? (ny!=1 || std::abs(delay)>1e6) : (delay<0 || delay>=1)) ||
        (mode!=1 && mode!=3) || id<0 || id>50 ||
        x1<0 || x1>1 || x2<0 || x2>1 || y1 < -3 || y1>4 || y2 < -3 || y2>4)
        return false;
    out.resize(static_cast<size_t>(nx*ny));
    return run(Kernel::motion,args,out);
}

} // namespace sgfx::numeric

namespace sgfx {
template<auto compute>
inline void submit_fixed_lut(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    if (!p || !p->push_result_boolean) return;
    std::vector<double> out;
    if (p->push_result_array_double && compute(p, out)) {
        p->push_result_array_double(out.data(), static_cast<int>(out.size()));
    } else {
        numeric::fallbacks.fetch_add(1, std::memory_order_relaxed);
        p->push_result_boolean(false);
    }
    AU2_ABI_END(p)
}
inline void mod_vm_bezier_lut(SCRIPT_MODULE_PARAM* p) { submit_fixed_lut<numeric::bezier>(p); }
inline void mod_vm_nurbs_arclen(SCRIPT_MODULE_PARAM* p) { submit_fixed_lut<numeric::arclen>(p); }
inline void mod_vm_particle_flight(SCRIPT_MODULE_PARAM* p) { submit_fixed_lut<numeric::flight>(p); }
inline void mod_vm_particle_integrate(SCRIPT_MODULE_PARAM* p) { submit_fixed_lut<numeric::particle_integrate>(p); }
inline void mod_vm_boids_step(SCRIPT_MODULE_PARAM* p) { submit_fixed_lut<numeric::boids>(p); }
inline void mod_vm_motion_batch(SCRIPT_MODULE_PARAM* p) { submit_fixed_lut<numeric::motion>(p); }
} // namespace sgfx

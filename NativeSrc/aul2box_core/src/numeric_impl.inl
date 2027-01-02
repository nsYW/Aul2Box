// Built twice. Only numeric_avx2.cpp may emit AVX instructions.
// The original operation order matters at thresholds, contacts and loop wraps.
#include "numeric_batches.hpp"
#include <numbers>
#include <bit>
#if AUL2_BATCH_AVX2
#include <immintrin.h>
namespace sgfx::numeric::avx2 {
#else
namespace sgfx::numeric::baseline {
#endif
namespace {
constexpr double pi=std::numbers::pi, tau=2*pi, golden=2.39996322972865332;
using std::abs;
using std::min;
using std::max;
using std::sqrt;
using std::sin;
using std::cos;
using std::exp;
using std::floor;

// XYZ plus an optional homogeneous weight. Boids and emitter use the fourth
// lane as padding; only NURBS reduces the weight.
struct V {
#if AUL2_BATCH_AVX2
    __m256d d;
    explicit V(__m256d v):d(v){}
    V(double x=0,double y=0,double z=0,double w=0):d(_mm256_setr_pd(x,y,z,w)){}
    double& operator[](int i){return d.m256d_f64[i];}
    friend V operator+(V a,V b){return V(_mm256_add_pd(a.d,b.d));}
    friend V operator-(V a,V b){return V(_mm256_sub_pd(a.d,b.d));}
    friend V operator*(V a,double b){return V(_mm256_mul_pd(a.d,_mm256_set1_pd(b)));}
    friend V operator/(V a,double b){return V(_mm256_div_pd(a.d,_mm256_set1_pd(b)));}
#else
    double d[4];
    V(double x=0,double y=0,double z=0,double w=0):d{x,y,z,w}{}
    double& operator[](int i){return d[i];}
    friend V operator+(V a,V b){return V(a[0]+b[0],a[1]+b[1],a[2]+b[2],a[3]+b[3]);}
    friend V operator-(V a,V b){return V(a[0]-b[0],a[1]-b[1],a[2]-b[2],a[3]-b[3]);}
    friend V operator*(V a,double b){return V(a[0]*b,a[1]*b,a[2]*b,a[3]*b);}
    friend V operator/(V a,double b){return V(a[0]/b,a[1]/b,a[2]/b,a[3]/b);}
#endif
    static V load(const double* a){return {a[0],a[1],a[2]};}
    void save(double* a){for(int j=0;j<3;++j) a[j]=(*this)[j];}
};
double dot(V a,V b){return a[0]*b[0]+a[1]*b[1]+a[2]*b[2];}
double norm(V a){return sqrt(dot(a,a));}

struct Cubic {
    double c,b,a;
    Cubic(double p,double q):c(3*p),b(3*(q-p)-c),a(1-c-b){}
    double operator()(double t) const {return ((a*t+b)*t+c)*t;}
};
struct Bezier {
    Cubic x,y;
    double one(double t) const {
        if(t<=0 || t>=1) return t<=0 ? 0 : 1;
        double l=0,h=1,u=t;
        for(int j=0;j<56;++j) {
            double e=x(u)-t;
            if(abs(e)<1e-14 || (j>=8 && h-l<1e-14)) break;
            if(e<0) l=u; else h=u;
            if(j<8) {
                double d=(3*x.a*u+2*x.b)*u+x.c;
                if(abs(d)>1e-8) {
                    double q=u-e/d;
                    if(q>l && q<h){u=q;continue;}
                }
            }
            u=.5*(l+h);
        }
        return y(u);
    }
    void apply(Output values) const {
        size_t i=0;
#if AUL2_BATCH_AVX2
        auto splat=[](double v){return _mm256_set1_pd(v);};
        auto poly=[&](Cubic c,__m256d u){
            auto r=_mm256_add_pd(_mm256_mul_pd(splat(c.a),u),splat(c.b));
            return _mm256_mul_pd(_mm256_add_pd(_mm256_mul_pd(r,u),splat(c.c)),u);
        };
        const auto zero=splat(0),one4=splat(1);
        for(;i+4<=values.size();i+=4) {
            auto t=_mm256_loadu_pd(values.data()+i);
            auto u=t,l=zero,h=one4;
            auto active=_mm256_and_pd(_mm256_cmp_pd(t,zero,_CMP_GT_OQ),_mm256_cmp_pd(t,one4,_CMP_LT_OQ));
            if(!_mm256_movemask_pd(active)) continue;
            for(int j=0;j<8;++j) {
                auto e=_mm256_sub_pd(poly(x,u),t);
                auto mag=_mm256_andnot_pd(splat(-0.),e);
                active=_mm256_and_pd(active,_mm256_cmp_pd(mag,splat(1e-14),_CMP_GE_OQ));
                if(!_mm256_movemask_pd(active)) break;
                auto neg=_mm256_cmp_pd(e,zero,_CMP_LT_OQ);
                l=_mm256_blendv_pd(l,u,neg); h=_mm256_blendv_pd(u,h,neg);
                auto d=_mm256_add_pd(_mm256_mul_pd(splat(3*x.a),u),splat(2*x.b));
                d=_mm256_add_pd(_mm256_mul_pd(d,u),splat(x.c));
                auto ok=_mm256_cmp_pd(_mm256_andnot_pd(splat(-0.),d),splat(1e-8),_CMP_GT_OQ);
                auto q=_mm256_sub_pd(u,_mm256_div_pd(e,_mm256_blendv_pd(one4,d,ok)));
                ok=_mm256_and_pd(ok,_mm256_and_pd(_mm256_cmp_pd(q,l,_CMP_GT_OQ),_mm256_cmp_pd(q,h,_CMP_LT_OQ)));
                auto midpoint=_mm256_mul_pd(splat(.5),_mm256_add_pd(l,h));
                u=_mm256_blendv_pd(u,_mm256_blendv_pd(midpoint,q,ok),active);
            }
            auto result=_mm256_blendv_pd(poly(y,u),one4,_mm256_cmp_pd(t,one4,_CMP_GE_OQ));
            _mm256_storeu_pd(values.data()+i,result);
            // Rare ill-conditioned lanes take the guarded scalar bisection.
            unsigned mask=static_cast<unsigned>(_mm256_movemask_pd(active));
            while(mask) {
                auto j=std::countr_zero(mask);
                values[i+j]=one(t.m256d_f64[j]);
                mask&=mask-1;
            }
        }
#endif
        for(;i<values.size();++i) values[i]=one(values[i]);
    }
};

void arclen(Input a,Output out) {
    constexpr double X[]={-.9061798459386640,-.5384693101056831,0,.5384693101056831,.9061798459386640};
    constexpr double W[]={.2369268850561891,.4786286704993665,.5688888888888889,.4786286704993665,.2369268850561891};
    const int n=int(a[0]),p=int(a[1]),count=int(a[2]);
    double U[23]{};
    for(int j=1;j<n-p;++j) U[p+j]=double(j)/(n-p);
    std::fill_n(U+n,p+1,1.);
    auto speed_in_span=[&](double u,int k) {
        double B[6]={1},D[6]{},L[6]{},R[6]{};
        for(int j=1;j<=p;++j) {
            L[j]=u-U[k+1-j];R[j]=U[k+j]-u;
            double saved=0,prev=0;
            for(int r=0;r<j;++r) {
                double den=R[r+1]+L[j-r],v=B[r]/den;
                if(j==p) {
                    double pos=(1./den)*B[r];
                    D[r]=(prev-pos)*p; prev=pos;
                }
                B[r]=saved+R[r+1]*v;
                saved=L[j-r]*v;
            }
            B[j]=saved;
            if(j==p) D[p]=prev*p;
        }
        V point,delta;
        for(int j=0;j<=p;++j) {
            const double* q=a.data()+3+4*(k-p+j);
            V v(q[0],q[1],q[2],1);
            point=point+v*(B[j]*q[3]);
            delta=delta+v*(D[j]*q[3]);
        }
        double inv=1./point[3];
        return norm((delta-(point*inv)*delta[3])*inv);
    };
    auto gl5=[&](double lo,double hi,int span) {
        double mid=.5*(lo+hi),h=.5*(hi-lo),v=0;
        for(int j=0;j<5;++j) v+=W[j]*speed_in_span(mid+h*X[j],span);
        return h*v;
    };
    auto integrate_smooth=[&](double lo,double hi,int span) {
        struct Seg { double a,b; int depth; };
        Seg stk[64];
        int top=0;
        stk[top++]={lo,hi,0};
        double acc=0;
        while(top>0) {
            Seg s=stk[--top];
            double mid=.5*(s.a+s.b);
            double whole=gl5(s.a,s.b,span);
            double split=gl5(s.a,mid,span)+gl5(mid,s.b,span);
            if(s.depth>=10 || (s.b-s.a)<=1e-13 ||
               abs(split-whole)<=1e-11*max(1.,abs(split)) ||
               top+2>64) {
                acc+=split;
            } else {
                stk[top++]={mid,s.b,s.depth+1};
                stk[top++]={s.a,mid,s.depth+1};
            }
        }
        return acc;
    };
    double sum=0;
    int span=p;
    for(int i=0;i<count;++i) {
        double l=double(i)/count,r=double(i+1)/count;
        while(span<n-1 && U[span+1]<=l) ++span;
        double cur=l,seg=0;
        int sp=span;
        while(cur<r) {
            double knot_hi=(sp<n-1)?U[sp+1]:1.;
            double nxt=min(r,knot_hi);
            if(nxt>cur) seg+=integrate_smooth(cur,nxt,sp);
            cur=nxt;
            if(sp<n-1 && cur>=knot_hi) ++sp;
        }
        span=sp;
        out[i]=sum+=seg;
    }
}

// Normalized easing, matching the Script2 preset IDs and endpoint rules.
double spring(double t,bool critical=false) {
    auto raw=[critical](double x) {
        if(critical) return 1-exp(-10*x)*(1+10*x);
        return 1-exp(-(.6*12)*x)*(cos((12*.8)*x)+(.6/.8)*sin((12*.8)*x));
    };
    return raw(t)+t*t*t*(1-raw(1));
}
double bounce(double t) {
    constexpr double q=1./2.75;
    double b=0;
    if(t>=2.5*q) {t-=2.625*q;b=.984375;}
    else if(t>=2*q) {t-=2.25*q;b=.9375;}
    else if(t>=q) {t-=1.5*q;b=.75;}
    return 7.5625*t*t+b;
}
double ease(int id,double t) {
    if(t<=0 || t>=1) return t;
    switch(id) {
    case 0:return 0;
    case 1:return t;
    case 42:return t*t*(3-2*t);
    case 43:return t*t*t*(10+t*(6*t-15));
    case 44:return 1-spring(1-t);
    case 45:return spring(t);
    case 46:return t<.5 ? .5-.5*spring(1-2*t) : .5+.5*spring(2*t-1);
    case 47:return t<.5 ? .5*spring(2*t) : 1-.5*spring(2-2*t);
    case 48:return spring(t,true);
    }
    const int family=(id-2)/4,order=(id-2)%4;
    const bool split=order>=2,second=split && t>=.5;
    const bool out=split ? second==(order==2) : order==1;
    const double u=split?2*t-double(second):t;
    const double x=out?u-1:u;
    constexpr double ln=10*std::numbers::ln2;
    // Match the order in which the offset and easing term are combined.
    if(second && order==2) {
        if(family==1) return .5*(x*x*x+2);
        if(family==2) return -.5*((x*x)*(x*x)-2);
        if(family==3) return .5*((x*x)*(x*x)*x+2);
        if(family==7) return .5*exp(-ln*u)*sin((u-.45*.25)*tau/.45)+1;
        if(family==8) {
            constexpr double s=1.70158*1.525;
            return .5*(x*x*((s+1)*x+s)+2);
        }
    }
    if(second && order==3 && family==5) return u==0?.5:.5*exp(ln*(u-1))+.5-.0005;
    double v;
    switch(family) {
    case 0: if(order==2 && second) return -.5*(u*(u-2)-1);
            v=out?-u*(u-2):u*u;break;
    case 1: v=x*x*x+double(out);break;
    case 2: v=out?1-(x*x)*(x*x):(x*x)*(x*x);break;
    case 3: v=(x*x)*(x*x)*x+double(out);break;
    case 4: if(order==2) return -.5*(cos(pi*t)-1);
            v=out?sin(u*(pi*.5)):1-cos(u*(pi*.5));break;
    case 5: if(order==2 && second) return .5*1.0005*(2-exp(-ln*u));
            v=out ? 1.001*(1-exp(-ln*u)) : (u==0?0:exp(ln*(u-1))-.001);break;
    case 6: v=sqrt(max(0.,1-x*x)); if(!out) v=1-v;break;
    case 7: {
        double p=order==2?.45:.3,q=out?u:u-1;
        v=exp(ln*(out?-q:q))*sin((q-p*.25)*tau/p);
        v=out?1+v:(u==0?0:-v);break;
    }
    case 8: {
        double s=order==2?1.70158*1.525:1.70158;
        v=x*x*((s+1)*x+(out?s:-s))+double(out);break;
    }
    default:v=out?bounce(u):1-bounce(1-u);break;
    }
    return split?.5*v+.5*double(second):v;
}
void motion(Input a,Output dst) {
    const int w=int(a[0]),h=int(a[1]),order=int(a[2]),id=int(a[7]);
    // Uniform LUTs are often requested unchanged on every frame. Store no
    // host values or pointers, just one bounded entry per rendering thread.
    struct Lut {
        std::array<double,12> key{};
        std::array<double,4096> values;
    };
    static thread_local Lut last;
    if(order<0 && std::equal(a.begin(),a.end(),last.key.begin())) {
        std::copy_n(last.values.data(),w,dst.data());
        return;
    }
    double lo=sqrt(double((w+1)%2+(h+1)%2)),hi=sqrt(double((w-1)*(w-1)+(h-1)*(h-1)));
    const bool curve=a[6]==3 || id>=49;
    Bezier b=a[6]==3 ? Bezier{{a[8],a[10]},{a[9],a[11]}} :
        (id==49 ? Bezier{{.42,1},{0,1}} : Bezier{{0,.58},{0,1}});
    auto phase=[&](int i,int j) {
        double rank=0;
        if(order<0) return std::clamp(a[4]+a[5]*(double(i+1)/w),0.,1.);
        if(w*h>1) {
            if(order<2) {
                rank=double(i+j)/(w+h-2);
                if(order==1) rank=1-rank;
            } else if(order<4) {
                double x=2*i-w+1,y=2*j-h+1;
                if(hi>lo) {
                    rank=(sqrt(x*x+y*y)-lo)/(hi-lo);
                    if(order==3) rank=1-rank;
                }
            } else if(order==4) {
                double q=sin((i+j*w+1)*127.1+a[3]*74.7)*43758.5453123;
                rank=q-floor(q);
            } else rank=order==5 ? double(i)/max(1,w-1) : double(j)/max(1,h-1);
        }
        return std::clamp((a[4]-a[5]*rank)/(1-a[5]),0.,1.);
    };
    // Diagonals, rows and columns share phase. Compute each value only once.
    const int count=order==5?w:order==6?h:order==0||order==1?w+h-1:w*h;
    int k=0;
#if AUL2_BATCH_AVX2
    if(order<0) {
        const auto width=_mm256_set1_pd(double(w)),base=_mm256_set1_pd(a[4]),span=_mm256_set1_pd(a[5]);
        const auto zero=_mm256_setzero_pd(),one=_mm256_set1_pd(1.);
        for(;k+4<=count;k+=4) {
            const auto i=_mm256_cvtepi32_pd(_mm_setr_epi32(k+1,k+2,k+3,k+4));
            auto t=_mm256_add_pd(base,_mm256_mul_pd(span,_mm256_div_pd(i,width)));
            t=_mm256_min_pd(one,_mm256_max_pd(zero,t));
            if(!curve && id==42) {
                auto factor=_mm256_sub_pd(_mm256_set1_pd(3.),_mm256_add_pd(t,t));
                t=_mm256_mul_pd(_mm256_mul_pd(t,t),factor);
            }
            _mm256_storeu_pd(dst.data()+k,t);
            if(!curve && id!=1 && id!=42) for(int j=0;j<4;++j) dst[k+j]=ease(id,dst[k+j]);
        }
    }
#endif
    for(;k<count;++k) {
        double t=order==6 ? phase(0,k) : order==0||order==1 ? phase(k,0) : phase(k%w,k/w);
        dst[k]=curve?t:ease(id,t);
    }
    if(curve) b.apply(dst.first(count));
    if(order<0) {
        std::copy(a.begin(),a.end(),last.key.begin());
        std::copy_n(dst.data(),w,last.values.data());
    }
    if(count<w*h) for(k=w*h-1;k>=0;--k) {
        int index=order==5?k%w:order==6?k/w:k%w+k/w;
        dst[k]=dst[index];
    }
}

void flight(Input a,Output out) {
    int n=int(a[0]),cols=int(a[7]),path=int(a[6]);
    double w=a[2],h=a[3],d=a[4],travel=a[5];
    const uint32_t seed=static_cast<uint32_t>(a[1]);
    for(int i=0;i<n;++i) {
        uint32_t rnd[8];
        if(!cols) philox4x32_10(i+1,seed,5,9,101,202,rnd);
        philox4x32_10(i+1,seed,6,9,101,202,rnd+4);
        auto sample=[&](int k){return double(rnd[k])*0x1p-32;};
        V vel(sample(4)-.5,sample(5)-.5,sample(6)-.5);
        double len=norm(vel);
        vel=len<1e-8?V{}:vel/len;
        if(path==2 && d>0) {
            vel=vel*.18;
            vel[2]=-(.65+.7*sample(6));
        }
        V p;
        auto* dst=out.data()+i*(cols?3:6);
        if(cols) p=V((double(i%cols)/(cols-1)-.5)*w*a[8],(double(i/cols)/(n/cols-1)-.5)*h*a[9]);
        else {
            p=V((sample(0)-.5)*w*.88,(sample(1)-.5)*h*.88,(sample(2)-.5)*d);
            dst[3]=sample(0);dst[4]=sample(1);dst[5]=sample(3);
        }
        V delta=vel*travel;
        for(int j=0;j<3;++j) {
            double span=a[2+j];
            if(span<=0) p[j]=0;
            else if(delta[j]!=0) {
                double u=.5+(p[j]+delta[j])/span;
                p[j]=path ? (u-floor(u)-.5)*span : (.5-abs(u-2*floor(u*.5)-1))*span;
            }
        }
        p.save(dst);
    }
}

// Open addressing keeps the per-cell lists contiguous and preserves the
// original ascending-id tie break at the sixteenth accepted neighbour.
void boids(Input a,Output dst) {
    const int n=int(a[0]),steps=int(a[1]);
    const double dt=a[2],r=a[3],inv=1/r,r2=r*r,s2=(r*.42)*(r*.42);
    const double hi=max(a[7]*1.4,25.),lo=max(a[7]*.35,8.);
    struct Agent { V p,v,f; int next; };
    std::vector<Agent> agents(n);
    for(int i=0;i<n;++i) for(int j=0;j<3;++j) {
        agents[i].p[j]=a[11+j*n+i];
        agents[i].v[j]=a[11+(3+j)*n+i];
    }
    const auto mask=std::bit_ceil(unsigned(n)*4)-1;
    struct Cell { uint64_t key; int head; };
    std::vector<Cell> cells(mask+1);
    auto find=[&](int x,int y,int z,bool insert=false)->Cell& {
        uint64_t key=((uint64_t(x+65536)<<17)+y+65536)*131072+z+65536;
        unsigned j=(unsigned(x)*73856093u ^ unsigned(y)*19349663u ^ unsigned(z)*83492791u)&mask;
        while(cells[j].head>=0 && key!=cells[j].key) j=(j+1)&mask;
        if(insert) cells[j].key=key;
        return cells[j];
    };
    auto cell=[&](double x){return int(floor(x*inv));};
    for(int step=0;step<steps;++step) {
        std::fill(cells.begin(),cells.end(),Cell{0,-1});
        for(int i=n-1;i>=0;--i) {
            auto& b=agents[i];
            Cell& c=find(cell(b.p[0]),cell(b.p[1]),cell(b.p[2]),true);
            b.next=c.head; c.head=i;
        }
        for(int i=0;i<n;++i) {
            auto& b=agents[i];
            V s,v,p;
            int nb=0;
            int x1=cell(b.p[0]+r),y1=cell(b.p[1]+r),z1=cell(b.p[2]+r);
            for(int z=cell(b.p[2]-r);z<=z1 && nb<16;++z)
            for(int y=cell(b.p[1]-r);y<=y1 && nb<16;++y)
            for(int x=cell(b.p[0]-r);x<=x1 && nb<16;++x)
            for(int j=find(x,y,z).head;j>=0 && nb<16;j=agents[j].next) {
                V diff=b.p-agents[j].p;
                double d=dot(diff,diff);
                if(d>=r2 || d<=1e-4) continue;
                if(d<s2) s=s+diff*(1/d);
                v=v+agents[j].v;p=p+agents[j].p;++nb;
            }
            b.f=nb ? s*a[4]*80+(v*(1./nb)-b.v)*a[5]*1.5+(p*(1./nb)-b.p)*a[6]*.9 : V{};
            for(int j=0;j<3;++j) b.f[j]-=(b.p[j]-std::clamp(b.p[j],-a[8+j],a[8+j]))*4;
        }
        for(auto& b:agents) {
            b.v=b.v+b.f*dt;
            double speed=norm(b.v);
            if(speed>hi) b.v=b.v*(hi/speed);
            else if(speed<lo && speed>1e-5) b.v=b.v*(lo/speed);
            b.p=b.p+b.v*dt;
        }
    }
    for(int i=0;i<n;++i) for(int j=0;j<3;++j) {
        dst[j*n+i]=agents[i].p[j]; dst[(j+3)*n+i]=agents[i].v[j];
    }
}

struct Particle {
    V x,v,force;
    double dt=0;
    int steps=0;
};

V spawn(const double* p,int size,uint64_t id,int n,double dir,V u,V& tangent) {
    auto index=(id-1)%n;
    double t=double(index)/max(1,n-1),r=p[1],h=p[7],fill=r*(h+(1-h)*sqrt(u[1]));
    V x;
    if(size>=18) {
        int last=(size-12)/3-1;
        double s=t*last;
        int j=min(last-1,int(s));
        V a=V::load(p+12+3*j),delta=V::load(p+15+3*j)-a;
        tangent=delta/(norm(delta)+1e-5);
        x=a+delta*(s-j)+(u-V(.5,.5,.5))*r*.25;
    } else if(p[8]==1) {
        double th=u[0]*tau,ph=(u[2]-.5)*pi;
        x=V(cos(th)*cos(ph),sin(th)*cos(ph),sin(ph))*fill;
    } else switch(int(p[0])) {
    case 0:{
        int cols=int(p[2]),rows=int(p[3]),layers=int(p[4]);
        for(int j=0;j<3;++j) {
            int count=j==0?cols:j==1?rows:layers;
            int div=j==0?1:j==1?cols:cols*rows;
            x[j]=((double(((id-1)/div)%count)+.5)/count-.5)*r*2;
        }
        if(h>1e-4) {
            double d=sqrt(x[0]*x[0]+x[1]*x[1]);
            if(d>1e-4) {double f=(h*r+(1-h)*d)/d; x[0]*=f;x[1]*=f;}
            else x[0]=h*r;
        }
        break;
    }
    case 1:{
        double y=1-double(2*index+1)/n,rr=sqrt(max(0.,1-y*y)),th=golden*double(id-1);
        x=V(rr*cos(th),y,rr*sin(th))*fill;break;
    }
    case 2:{
        double th=double(index)/n*tau;
        x=V(cos(th)*fill,sin(th)*fill,(u[2]-.5)*r*.2);break;
    }
    case 3:{
        double q=(t-.5)*2;
        if(h>1e-4) q=(q>=0?1:-1)*(h+(1-h)*abs(q));
        x=V(cos(dir+pi*.5),sin(dir+pi*.5))*(q*r);break;
    }
    case 4:{
        double th=t*tau*3;
        x=V(cos(th),sin(th))*r*(h+(1-h)*t);x[2]=(t-.5)*r*.8;break;
    }
    default:{
        double th=double(index)/n*tau,s=sin(th);
        double scale=h>1e-4?max(.05,1-h*(1-u[1])):1;
        x=V(16*(s*s*s),-(13*cos(th)-5*cos(2*th)-2*cos(3*th)-cos(4*th)))*(r/17)*scale;
    }}
    return x+V(p[5],p[6]);
}

V target(const double* a,int count,uint64_t id,double age,double life,V x) {
    int k=2;
    if(count>1) {
        if(a[6]==1) {
            double best=1e30;
            for(int j=9;j<9+3*count;j+=3) {
                V d=V::load(a+j)-x;
                double r=dot(d,d);
                if(r<best){best=r;k=j;}
            }
        } else if(a[6]==2) k=9+3*int((id-1)%count);
        else if(a[6]==3) k=9+3*min(count-1,int(min(1.,age/life)*count));
    }
    return V::load(a+k)-x;
}

// Floor, box, sphere, then moving collider. Correct penetration even for an
// outgoing particle, but only report a hit for a change in normal velocity.
bool collide(const double* c,V& x,V& v,V jitter) {
    const double damp=1-c[8]*.45,rest=c[7];
    bool hit=false;
    auto plane=[&](int axis) {
        v[axis]=-v[axis]*rest;
        int a=axis==0?1:0,b=axis==2?1:2;
        v[a]=v[a]*damp+jitter[0]*abs(v[axis]);
        v[b]=v[b]*damp+jitter[1]*abs(v[axis]);
        hit=true;
    };
    if(c[0]>0 && x[1]>c[1]) { x[1]=c[1]; if(v[1]>0) plane(1); }
    for(int j=0;j<3;++j) {
        double h=c[2+j]*.5;
        if(h>0 && abs(x[j])>h) {
            x[j]=x[j]<0?-h:h;
            if((x[j]<0 && v[j]<0) || (x[j]>0 && v[j]>0)) plane(j);
        }
    }
    auto sphere=[&](V center,double radius,bool inside,bool random) {
        V d=x-center;
        double q=dot(d,d);
        if(inside) {
            if(q<=radius*radius) return;
            V normal=d/(-sqrt(q));
            x=center-normal*radius;
            double vn=dot(v,normal);
            if(vn>=0) return;
            double impulse=-(1+rest)*vn;
            v=(v-normal*vn)*damp+normal*(vn+impulse);
            if(random) {
                V r=jitter*impulse;
                v=v+(r-normal*dot(r,normal));
            }
            hit=true;
            return;
        }
        if(q>=radius*radius) return;
        V normal=(q>1e-12)?(d/sqrt(q)):V(0.,1.,0.);
        x=center+normal*radius;
        double vn=dot(v,normal);
        if(vn>=0) return;
        double impulse=-(1+rest)*vn;
        v=(v-normal*vn)*damp+normal*(vn+impulse);
        if(random) {
            V r=jitter*impulse;
            v=v+(r-normal*dot(r,normal));
        }
        hit=true;
    };
    if(c[5]>0 && (c[6]<2 || (c[6]==2 && x[1]<=0) || (c[6]==3 && x[1]>=0)))
        sphere({},c[5],c[6]==1,true);
    if(c[13]>0) sphere(V::load(c+10),c[13],false,false);
    return hit;
}
void randoms(uint32_t seed,uint32_t id,uint32_t group,bool burst,double* u) {
    uint32_t state=seed+id*7919u,inc=((id*101u+17u)<<1)|1u;
    for(int i=0;i<11;++i) {
        bool shared=burst && i==0;
        uint32_t old=shared?seed+group*4093u:state;
        if(!shared) state=old*747796405u+inc;
        uint32_t x=((old>>((old>>28)+4))^old)*277803737u;
        u[i]=double(x^(x>>22))*0x1p-32;
    }
}

bool emitter(Input a,Output dst) {
    const auto first=uint64_t(a[0]);
    const int n=int(a[1]),burst=int(a[3]),span=a[15]>0?int(a[15]):n;
    const uint32_t seed=uint32_t(a[2]);
    const bool immediate=a[15]>0,collision=dst.size()==size_t(n)*22;
    const int stride=collision?22:18;
    const double dir=a[10],spread=a[11],r=a[9];
    const int cap=immediate?(n>600?8:16):(n>1500?6:n>600?10:24);
    const int na=a.size()>=45?int(a[41]):0,np=a.size()>=45?int(a[42]):0;
    const double amplitude=a.size()>=45?a[43]:0;
    const bool curl=amplitude>.1;
    auto attract=na?a.data()+45:nullptr;
    if(attract && abs(attract[0])<=.1 && !attract[7] && !attract[8]) attract=nullptr;
    auto path=np?a.data()+45+na:nullptr;
    std::vector<Particle> live(curl?n:0);
    auto kill=[&](double* out) {
        std::fill_n(out,stride,0.);
        out[0]=-1;
        if(collision) out[21]=-1;
    };
    auto step=[&](Particle& b,int slot,double* out,int s,V noise) {
        V& x=b.x; V& v=b.v;
        V acc=b.force-v*a[21];
        if(a[16]!=0) {
            double len=norm(v);
            if(len>1e-4) acc=acc+v*(a[16]/len);
        }
        if(curl) acc=acc+noise*amplitude;
        if(abs(a[22])>.1) {
            double inv=1/sqrt(x[0]*x[0]+x[1]*x[1]+400);
            acc=acc+V(-x[1],x[0])*inv*a[22];
        }
        bool stopped=false;
        if(attract) {
            V d=target(attract,(na-9)/3,first+slot,s*b.dt,out[1],x);
            double q=dot(d,d);
            if(q<=attract[5]*attract[5]) {
                if(attract[7]) {kill(out);b.steps=0;return;}
                if(attract[8]) {v={};stopped=true;}
            }
            if(!stopped && abs(attract[0])>.1) {
                double len=sqrt(q+1600);
                if(len<=attract[1]*3) {
                    double f=attract[0]*160*(1-len/(attract[1]*3))/(q+1600);
                    acc=acc+(d/len)*f*120;
                }
            }
        }
        if(!stopped){v=v+acc*b.dt;x=x+v*b.dt;}
        if(collision && collide(a.data()+27,x,v,(V::load(out+2)-V(.5,.5,.5))*a[36]) && out[21]<0) {
            x.save(out+18);out[21]=s*b.dt;
        }
        if(stopped) b.steps=0;
    };
    auto save=[](Particle& b,double* out) {
        if(out[0]>=0) {b.x.save(out+12);b.v.save(out+15);}
    };
    for(int slot=0;slot<n;++slot) {
        double* out=dst.data()+stride*slot;
        uint64_t id=first+slot,group=(id-1)/burst;
        double u[11];
        randoms(seed,uint32_t(id),uint32_t(group),burst>1,u);
        double age=a[4]-(a[5]>0?double(group*burst)/a[5]:u[0]*a[7]);
        double life=max(.05,a[6]*(1+(u[7]-.5)*2*a[24]));
        if(age<0 || age>life) {kill(out);continue;}
        out[0]=age;out[1]=life;
        std::copy_n(u+1,10,out+2);
        if(collision) {out[18]=out[19]=out[20]=0;out[21]=-1;}
        Particle b;
        V tangent;
        if(path) b.x=spawn(path,np,id,n,dir,V::load(u+1),tangent);
        else switch(int(a[8])) {
        case 1:b.x=(V::load(u+1)-V(.5,.5,.5))*2*r;break;
        case 2:{
            double y=1-double(2*((id-1)%span)+1)/span;
            double rr=sqrt(max(0.,1-y*y)),th=golden*double(id-1)+u[1]*.25;
            b.x=V(rr*cos(th),y,rr*sin(th))*(r*(.45+.55*u[2]));break;
        }
        case 3:{
            double th=u[1]*tau,ru=r*(.85+.3*u[2]);
            b.x=V(cos(th)*ru,sin(th)*ru,(u[3]-.5)*r*.2);break;
        }
        case 4:{
            double len=(u[1]-.5)*2*r;
            b.x=V(cos(dir+pi*.5)*len,sin(dir+pi*.5)*len,(u[2]-.5)*r*.15);break;
        }
        case 5:b.x=V((u[1]-.5)*a[13],(u[2]-.5)*a[14],(u[3]-.5)*r);break;
        }
        double angle=dir+(u[4]-.5)*spread,elev=(u[5]-.5)*(spread*.5);
        if(path) {
            elev=path[10]+(u[5]-.5)*path[11];
            if(path[9] && id%2==0) {angle+=pi;elev=-elev;}
        }
        double mag=a[12]*max(0.,1+(u[6]-.5)*2*a[23]);
        double ce=cos(elev);
        b.v=V(cos(angle)*ce,sin(angle)*ce,sin(elev))*mag;
        if(np>=18) b.v=b.v*.4+tangent*mag*.6;
        b.steps=std::clamp(int(std::ceil(age*(immediate?14:16))),1,cap);
        b.dt=age/b.steps;
        double gm=1+(u[8]-.5)*2*a[25],wm=1+(u[9]-.5)*2*a[26];
        b.force=V(immediate?(u[9]-.5)*2*a[26]*120:a[18]*wm,a[17]*gm+a[19]*wm,a[20]*wm);
        if(curl) live[slot]=b;
        else {
            for(int s=1;s<=b.steps;++s) step(b,slot,out,s,{});
            save(b,out);
        }
    }
    if(!curl) return true;
    // Only live lanes reach the existing batch noise kernel, in birth order.
    std::vector<float> planes(6*n);
    std::vector<int> slots(n);
    auto data=planes.data();
    for(int s=1;s<=cap;++s) {
        int count=0;
        for(int i=0;i<n;++i) if(s<=live[i].steps) {
            V p=live[i].x;
            p[2]+=a[4]*24;
            for(int j=0;j<3;++j) {
                if(!(abs(p[j])<=1e12)) return false;
                data[count+j*n]=float(p[j]);
            }
            slots[count++]=i;
        }
        if(!count) break;
        active_simd().curl_noise_3d_batch(data,data+n,data+2*n,count,seed,float(a[44]),1.f,
                                         data+3*n,data+4*n,data+5*n);
        for(int j=0;j<count;++j) {
            int i=slots[j];
            step(live[i],i,dst.data()+i*stride,s,V(data[3*n+j],data[4*n+j],data[5*n+j]));
        }
    }
    for(int i=0;i<n;++i) save(live[i],dst.data()+i*stride);
    return true;
}
} // anonymous namespace

bool evaluate(Kernel id,Input a,Output out) {
    switch(id) {
    case Kernel::bezier_lut:
        for(size_t i=0;i<out.size();++i) out[i]=double(i+1)/a[4];
        Bezier{{a[0],a[2]},{a[1],a[3]}}.apply(out);
        break;
    case Kernel::nurbs_arclen: arclen(a,out);break;
    case Kernel::motion: motion(a,out);break;
    case Kernel::particle_flight: flight(a,out);break;
    case Kernel::boids: boids(a,out);break;
    case Kernel::emitter: if(!emitter(a,out)) return false;break;
    }
    return std::all_of(out.begin(),out.end(),[](double x){return std::isfinite(x);});
}
} // sgfx::numeric::{baseline,avx2}

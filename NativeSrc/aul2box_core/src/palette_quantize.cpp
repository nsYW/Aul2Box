#include "aul2box_common.hpp"

namespace sgfx {
namespace {
// Five bits per channel. A zero border makes every box half-open (lo, hi].
constexpr int side = 33;
constexpr int cells = side * side * side;
constexpr int step[3] = {side * side, side, 1};
int bin(const PIXEL_RGBA& p) {
    return ((p.r >> 3) + 1) * step[0] + ((p.g >> 3) + 1) * step[1] + (p.b >> 3) + 1;
}
struct Moment {
    double n{}, r{}, g{}, b{}, sq{};
    void add(const Moment& m, double sign = 1) {
        n += sign*m.n; r += sign*m.r; g += sign*m.g; b += sign*m.b; sq += sign*m.sq;
    }
    double energy() const { return n ? (r*r+g*g+b*b)/n : 0; }
    PIXEL_RGBA mean() const {
        auto avg = [this](double v) { return static_cast<uint8_t>(std::clamp(v/n+0.5,0.,255.)); };
        return PIXEL_RGBA{avg(r),avg(g),avg(b),255};
    }
};
struct Box {
    int lo[3]{}, hi[3]{32,32,32};
    int axis = -1, cut = 0;
    double priority = -1;
    Moment all{};
};
Moment volume(const std::vector<Moment>& sums, const Box& b) {
    Moment m{};
    for (int mask=0; mask<8; ++mask) {
        int i=0, sign=1;
        for (int a=0; a<3; ++a) {
            const bool lower=(mask & (1<<a))!=0;
            i += step[a]*(lower ? b.lo[a] : b.hi[a]);
            if (lower) sign=-sign;
        }
        m.add(sums[i],sign);
    }
    return m;
}
void prepare(Box& b, const std::vector<Moment>& sums, bool median) {
    b.all=volume(sums,b);
    b.axis=-1; b.priority=-1;
    if (!b.all.n) return;
    double best=-1;
    int longest=-1;
    for (int a=0; a<3; ++a) {
        // Trim the empty margins before selecting the longest median-cut axis.
        int first=0,last=0,at=0;
        double score=-1;
        for (int k=b.lo[a]+1; k<b.hi[a]; ++k) {
            Box left=b;
            left.hi[a]=k;
            const Moment m=volume(sums,left);
            if (m.n<=0) continue;
            if (m.n>=b.all.n) break;
            if (!first) first=k;
            last=k;
            Moment right=b.all;
            right.add(m,-1);
            const double s=median ? std::min(m.n,right.n) : m.energy()+right.energy();
            if (s>score) {score=s; at=k;}
        }
        if (!at) continue;
        if (median ? last-first>longest : score>best) {
            longest=last-first; best=score;
            b.axis=a; b.cut=at;
            b.priority=median ? b.all.n*(longest+1) : b.all.sq-b.all.energy();
        }
    }
}
int squared_distance(const PIXEL_RGBA& a, const PIXEL_RGBA& b) {
    const int r=a.r-b.r, g=a.g-b.g, blue=a.b-b.b;
    return r*r + g*g + blue*blue;
}

int nearest(const PIXEL_RGBA& p,const std::vector<PIXEL_RGBA>& pal) {
    int best=0, distance=INT_MAX;
    for (int i=0;i<static_cast<int>(pal.size());++i) {
        const int d=squared_distance(p,pal[i]);
        if (d<distance) {best=i; distance=d;}
    }
    return best;
}
// D(x,c)-D(x,w) is affine in x for squared Euclidean distance. Its
// minimum in this 8x8x8 cell is at the corner facing c away from w.
// Discard a competitor only when it cannot win anywhere in the cell.
int refine_tag(const PIXEL_RGBA& center, int winner, const std::vector<PIXEL_RGBA>& pal,
               std::vector<uint16_t>& spans) {
    const auto w=pal[winner];
    const auto start=spans.size();
    const auto corner=[](int channel, int c, int ref) {
        return static_cast<uint8_t>((channel & 248) + (c>ref ? 7 : 0));
    };
    for (int j=0;j<static_cast<int>(pal.size());++j) {
        if (j==winner) continue;
        const auto c=pal[j];
        const PIXEL_RGBA v{corner(center.r,c.r,w.r),corner(center.g,c.g,w.g),
                           corner(center.b,c.b,w.b),255};
        const int delta=squared_distance(v,c)-squared_distance(v,w);
        if (delta>0 || (delta==0 && j>winner)) continue;
        if (spans.size()==start) {
            spans.push_back(0);
            spans.push_back(static_cast<uint16_t>(winner));
        }
        spans.push_back(static_cast<uint16_t>(j));
    }
    if (spans.size()==start) return winner;
    // At most 1024 palette entries and 32768 occupied cells.
    spans[start]=static_cast<uint16_t>(spans.size()-start-1);
    return -1-static_cast<int>(start);
}

int resolve_tag(const PIXEL_RGBA& p, int tag, const std::vector<PIXEL_RGBA>& pal,
                const std::vector<uint16_t>& spans) {
    if (tag>=0) return tag;
    const size_t offset=static_cast<size_t>(-1-tag);
    const size_t end=offset+1+spans[offset];
    int best=spans[offset+1];
    int distance=squared_distance(p,pal[best]);
    for (size_t j=offset+2;j<end;++j) {
        const int candidate=spans[j];
        const int d=squared_distance(p,pal[candidate]);
        if (d<distance || (d==distance && candidate<best)) {
            best=candidate;
            distance=d;
        }
    }
    return best;
}
} // namespace

// (rgba,w,h,colors,median,apply,fixed_rgb24[],refine_colors) -> RGB triplets.
// An explicit zero color count with fixed entries applies only the supplied palette.
void mod_palette_quantize(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto* data=static_cast<PIXEL_RGBA*>(p->get_param_data(0));
    const int w=param_int(p,1,0),h=param_int(p,2,0);
    if (!validate_image_ptr_dims(data,w,h)) {p->set_error("palette_quantize: invalid image");return;}
    int count=std::clamp(param_int(p,3,8),0,512);
    const bool median=param_bool(p,4,false), apply=param_bool(p,5,false);
    const auto fixed=param_array_ints(p,6,512);
    const int refine=std::clamp(param_int(p,7,0),0,500);
    if (!count && refine) count=refine;
    if (!count && fixed.empty()) {p->set_error("palette_quantize: empty palette");return;}
    std::vector<Moment> hist(cells);
    const size_t n=static_cast<size_t>(w)*h;
    for (size_t i=0;i<n;++i) {
        const auto x=data[i];
        if (!x.a) continue;
        const double a=x.a;
        hist[bin(x)].add({a,a*x.r,a*x.g,a*x.b,a*(x.r*x.r+x.g*x.g+x.b*x.b)});
    }
    std::vector<PIXEL_RGBA> pal;
    for (const int c:fixed)
        pal.push_back({static_cast<uint8_t>((c>>16)&255),static_cast<uint8_t>((c>>8)&255),static_cast<uint8_t>(c&255),255});
    // Non-negative tags select a single color. Negative tags refer to a
    // compact list of candidates in a cell crossed by a decision boundary.
    std::vector<int> tags(cells,-1);
    std::vector<uint16_t> spans;
    if (count) {
        auto sums=hist;
        for (int axis=0;axis<3;++axis)
            for (int i=0;i<cells;++i)
                if ((i/step[axis])%side) sums[i].add(sums[i-step[axis]]);
        std::vector<Box> boxes(1);
        prepare(boxes.front(),sums,median);
        const int goal=refine ? std::max(refine,count) : count;
        while (static_cast<int>(boxes.size())<goal) {
            auto it=std::max_element(boxes.begin(),boxes.end(),[](const Box& a,const Box& b){return a.priority<b.priority;});
            if (it->axis<0) break;
            Box right=*it;
            right.lo[it->axis]=it->cut; it->hi[it->axis]=it->cut;
            prepare(*it,sums,median); prepare(right,sums,median);
            boxes.push_back(right);
        }
        if (refine) {
            std::stable_sort(boxes.begin(),boxes.end(),[](const Box& a,const Box& b){return a.all.n>b.all.n;});
            if (static_cast<int>(boxes.size())>refine) boxes.resize(refine);
        }
        for (const auto& box:boxes) {
            if (!box.all.n) continue;
            const int id=static_cast<int>(pal.size());
            pal.push_back(box.all.mean());
            if (refine || !fixed.empty()) continue;
            for (int r=box.lo[0]+1;r<=box.hi[0];++r)
                for (int g=box.lo[1]+1;g<=box.hi[1];++g)
                    for (int b=box.lo[2]+1;b<=box.hi[2];++b)
                        tags[r*step[0]+g*step[1]+b]=id;
        }
    }
    if (pal.empty()) pal.push_back({0,0,0,255});
    if (refine) {
        // Lloyd refinement over occupied histogram cells. User colors stay locked.
        for (int pass=0;pass<=8;++pass) {
            std::vector<Moment> grouped(pal.size());
            bool changed=false;
            for (int i=0;i<cells;++i) if (hist[i].n) {
                const int id=nearest(hist[i].mean(),pal);
                changed |= tags[i]!=id; tags[i]=id;
                grouped[id].add(hist[i]);
            }
            if (!changed || pass==8) break;
            for (size_t j=fixed.size();j<pal.size();++j)
                if (grouped[j].n) pal[j]=grouped[j].mean();
        }
    }
    if (apply && (refine || !fixed.empty())) {
        for (int i=0;i<cells;++i) if (hist[i].n) {
            const auto center=hist[i].mean();
            const int winner=refine ? tags[i] : nearest(center,pal);
            tags[i]=refine_tag(center,winner,pal,spans);
        }
    }
    std::vector<int> rgb;
    for (const auto& v:pal) rgb.insert(rgb.end(),{v.r,v.g,v.b});
    if (apply) g_pool.parallel_for(h,8,[&](int y0,int y1){
        for (size_t i=static_cast<size_t>(y0)*w;i<static_cast<size_t>(y1)*w;++i) {
            const auto a=data[i].a;
            if (!a) continue;
            const int tag=tags[bin(data[i])];
            data[i]=pal[resolve_tag(data[i],tag,pal,spans)];
            data[i].a=a;
        }
    });
    p->push_result_array_int(rgb.data(),static_cast<int>(rgb.size()));
    AU2_ABI_END(p)
}
} // namespace sgfx

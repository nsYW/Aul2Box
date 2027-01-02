#include "scene_trace.hpp"
#include "scene_ps_dxbc.hpp"
#include "scene_collect_dxbc.hpp"

namespace mesh3d {
using namespace DirectX;
using Microsoft::WRL::ComPtr;
namespace {
struct Node { XMFLOAT3 lo; uint32_t escape; XMFLOAT3 hi; uint32_t leaf; };
struct Face { XMFLOAT3 a,ab,ac; float metal; XMFLOAT4 color; XMFLOAT3 emit; float transmission;
    XMFLOAT2 uv[3]; uint32_t map; float cutoff;
};
static_assert(sizeof(Node)==32 && sizeof(Face)==104);
struct Bounds {
    XMFLOAT3 lo{FLT_MAX,FLT_MAX,FLT_MAX},hi{-FLT_MAX,-FLT_MAX,-FLT_MAX};
    void add(const Bounds& b) {
        XMStoreFloat3(&lo,XMVectorMin(XMLoadFloat3(&lo),XMLoadFloat3(&b.lo)));
        XMStoreFloat3(&hi,XMVectorMax(XMLoadFloat3(&hi),XMLoadFloat3(&b.hi)));
    }
    float area() const {
        const float a=hi.x-lo.x,b=hi.y-lo.y,c=hi.z-lo.z;
        return a*b+b*c+c*a;
    }
};
struct Primitive { Bounds box; XMFLOAT3 center; unsigned index; };
float component(XMFLOAT3 p,int axis) { return axis==0 ? p.x : axis==1 ? p.y : p.z; }

// Binned surface-area split. Escape indices flatten the depth-first tree so
// a shader lane never has to spill a variable-sized traversal stack.
struct Tree {
    std::vector<Node> nodes;
    std::vector<Face> input,ordered;
    std::vector<Primitive> refs;
    std::array<SceneTrace::View,8> maps{};
    unsigned map_slot(const SceneTrace::View& view) {
        if (!view) return 0;
        for (unsigned i=0;i<maps.size();++i) {
            if (!maps[i]) maps[i]=view;
            if (maps[i].Get()==view.Get()) return i+1;
        }
        return 0;
    }
    void split(unsigned first,unsigned last,unsigned depth) {
        Bounds box,centres;
        for (unsigned i=first;i<last;++i) {
            box.add(refs[i].box);
            centres.add({refs[i].center,refs[i].center});
        }
        const unsigned here=unsigned(nodes.size());
        nodes.push_back({box.lo,0,box.hi,0});
        if (last-first<=5) {
            nodes[here].leaf=(unsigned(ordered.size())<<4)|(last-first);
            for (unsigned i=first;i<last;++i) ordered.push_back(input[refs[i].index]);
        } else {
            unsigned mid=first;
            float best=FLT_MAX,scale=0,base=0;
            int axis=0,cut=0;
            constexpr int bins=8;
            for (int k=0;k<3 && depth<26;++k) {
                const float lo=component(centres.lo,k), extent=component(centres.hi,k)-lo;
                if (extent<1.e-7f) continue;
                const float inv=bins/extent;
                Bounds boxes[bins],left;
                int counts[bins]{},n=0;
                float cost[bins]{};
                for (unsigned j=first;j<last;++j) {
                    const int b=std::clamp(int((component(refs[j].center,k)-lo)*inv),0,bins-1);
                    boxes[b].add(refs[j].box); ++counts[b];
                }
                for (int j=0;j<bins-1;++j) {
                    n+=counts[j]; left.add(boxes[j]);
                    cost[j]=n ? n*left.area() : FLT_MAX;
                }
                Bounds right;
                n=0;
                for (int j=bins-1;j>0;--j) {
                    n+=counts[j]; right.add(boxes[j]);
                    if (n && cost[j-1]+n*right.area()<best) {
                        best=cost[j-1]+n*right.area(); cut=j; axis=k; scale=inv; base=lo;
                    }
                }
            }
            if (cut) {
                mid=unsigned(std::partition(refs.begin()+first,refs.begin()+last,[&](const Primitive& p) {
                    return (component(p.center,axis)-base)*scale<float(cut);
                })-refs.begin());
            }
            if (mid==first || mid==last) mid=first+(last-first)/2;
            split(first,mid,depth+1); split(mid,last,depth+1);
        }
        nodes[here].escape=unsigned(nodes.size());
    }

    bool append(const SceneModel& item,bool ground) {
        const auto& src_ptr=ground ? item.floor : item.mesh;
        if (!src_ptr) return false;
        const auto& mesh=*src_ptr;
        const auto& points=!ground && !item.deformed.empty() ? item.deformed : mesh.vertices;
        const auto world=XMLoadFloat4x4(ground? &item.floor_world:&item.world);
        const auto& req=item.request;
        constexpr size_t max_faces=1000000;
        if (points.size()>max_faces*3 || mesh.indices.size()/3>max_faces-input.size()) return false;
        std::vector<XMFLOAT3> positions(points.size());
        for (size_t i=0;i<points.size();++i) {
            auto& v=points[i];
            auto p=XMVectorSet(v.pos[0],v.pos[1],v.pos[2],1);
            if (!ground && item.palette) {
                XMVECTOR normal=XMVectorZero();
                skin_vertex(v,*item.palette,p,normal);
            }
            XMStoreFloat3(&positions[i],XMVector3TransformCoord(p,world));
        }
        for (const auto& part:mesh.submeshes) {
            size_t end=size_t(part.index_offset)+part.index_count;
            if (end>mesh.indices.size() || part.index_count%3) return false;
            const CpuMaterialData fallback{};
            const auto& mat=size_t(part.material_index)<mesh.materials.size() ? mesh.materials[part.material_index] : fallback;
            Face f{};
            const bool custom=!ground && req.override_material;
            const auto* c=custom ? req.albedo_rgb : mat.base_color;
            auto color=XMVectorSet(c[0],c[1],c[2],1);
            if (custom) color=XMColorSRGBToRGB(color);
            XMStoreFloat4(&f.color,color);
            f.color.w=ground ? 1.f : req.opacity*(custom ? 1.f : mat.base_color[3]);
            f.metal=custom ? req.metallic : mat.metallic;
            f.emit={mat.emissive[0]*req.emissive_boost,mat.emissive[1]*req.emissive_boost,mat.emissive[2]*req.emissive_boost};
            SceneTrace::View albedo;
            if (!ground && size_t(mat.albedo_tex)<item.maps.size()) albedo=item.maps[mat.albedo_tex];
            f.cutoff=mat.alpha_mode==AlphaMode::Mask ? mat.alpha_cutoff : 0;
            if (!ground) for (const auto& surface:req.materials) {
                if (surface->part && surface->part!=part.material_index+1) continue;
                albedo=surface->textures[0] ? surface->textures[0] :
                    (size_t(mat.albedo_tex)<item.maps.size() ? item.maps[mat.albedo_tex] : SceneTrace::View{});
                auto* a=surface->albedo;
                auto* e=surface->emission;
                f.color={a[0],a[1],a[2],f.color.w};
                f.emit={e[0],e[1],e[2]}; f.metal=surface->metal; f.transmission=surface->transmission;
            }
            if (f.color.w<=.001f) continue;
            f.map=map_slot(albedo);
            for (size_t i=part.index_offset;i<end;i+=3) {
                if (input.size()>=max_faces) return false;
                const auto* idx=mesh.indices.data()+i;
                if ((std::max)({idx[0],idx[1],idx[2]})>=positions.size()) return false;
                const auto a=XMLoadFloat3(&positions[idx[0]]), b=XMLoadFloat3(&positions[idx[1]]), c0=XMLoadFloat3(&positions[idx[2]]);
                if (XMVector3IsNaN(a+b+c0) || XMVector3IsInfinite(a+b+c0)) return false;
                if (XMVectorGetX(XMVector3LengthSq(XMVector3Cross(b-a,c0-a)))<1.e-20f) continue;
                XMStoreFloat3(&f.a,a); XMStoreFloat3(&f.ab,b-a); XMStoreFloat3(&f.ac,c0-a);
                if (f.map) for(int j=0;j<3;++j) {
                    const auto* uv=points[idx[j]].uv;
                    f.uv[j]={uv[0],uv[1]};
                }
                Primitive ref{};
                XMStoreFloat3(&ref.center,(a+b+c0)/3);
                XMStoreFloat3(&ref.box.lo,XMVectorMin(a,XMVectorMin(b,c0))-XMVectorReplicate(1.e-6f));
                XMStoreFloat3(&ref.box.hi,XMVectorMax(a,XMVectorMax(b,c0))+XMVectorReplicate(1.e-6f));
                ref.index=unsigned(input.size());
                refs.push_back(ref); input.push_back(f);
            }
        }
        return true;
    }
};
template<typename T>
bool upload(ID3D11Device* dev,const std::vector<T>& data,SceneTrace::View& result) {
    D3D11_BUFFER_DESC d{};
    d.ByteWidth=UINT(data.size()*sizeof(T));
    d.StructureByteStride=sizeof(T);
    d.MiscFlags=D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
    d.Usage=D3D11_USAGE_IMMUTABLE;
    d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA values{data.data(),0,0};
    ComPtr<ID3D11Buffer> buffer;
    return SUCCEEDED(dev->CreateBuffer(&d,&values,&buffer)) &&
           SUCCEEDED(dev->CreateShaderResourceView(buffer.Get(),nullptr,&result));
}
} // namespace

bool SceneTrace::prepare(ID3D11Device* dev,const SceneBatch& batch) {
    if (!dev) return false;
    if (!opaque && FAILED(dev->CreatePixelShader(g_scene_ps_dxbc,sizeof(g_scene_ps_dxbc),nullptr,&opaque))) return false;
    if (!collect && FAILED(dev->CreatePixelShader(g_scene_collect_dxbc,sizeof(g_scene_collect_dxbc),nullptr,&collect))) return false;
    if (!constants) {
        D3D11_BUFFER_DESC d{};
        d.ByteWidth=32; d.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        if (FAILED(dev->CreateBuffer(&d,nullptr,&constants))) return false;
    }
    bool cacheable=true;
    std::vector<unsigned char> key;
    auto add=[&](const auto& x) {
        auto p=reinterpret_cast<const unsigned char*>(&x);
        key.insert(key.end(),p,p+sizeof(x));
    };
    for (const auto& m:batch.models) {
        const auto& r=m.request;
        if (m.palette || !m.deformed.empty() || r.script_mesh) cacheable=false;
        add(m.mesh.get()); add(m.floor.get()); add(m.world); add(m.floor_world);
        add(r.override_material); add(r.opacity); add(r.albedo_rgb); add(r.metallic); add(r.emissive_boost);
        add(m.maps.size());
        for (const auto& tex:m.maps) add(tex.Get());
        add(r.materials.size());
        for (const auto& s:r.materials) {
            add(s->textures[0].Get()); add(s->part); add(s->albedo); add(s->emission); add(s->metal); add(s->transmission);
        }
    }
    if (cacheable && key==signature && std::none_of(sources.begin(),sources.end(),
        [](const auto& p){return p.expired();})) return true;
    Tree t;
    for (const auto& m:batch.models)
        if (!t.append(m,false) || (m.floor && !t.append(m,true))) return false;
    if (t.refs.empty()) return false;
    t.ordered.reserve(t.refs.size());
    t.nodes.reserve(t.refs.size());
    t.split(0,unsigned(t.refs.size()),0);
    View a,b;
    if (!upload(dev,t.nodes,a) || !upload(dev,t.ordered,b)) return false;
    signature.clear(); sources.clear();
    maps=std::move(t.maps);
    nodes=std::move(a); triangles=std::move(b);
    node_count=unsigned(t.nodes.size());
    bytes=t.nodes.size()*sizeof(Node)+t.ordered.size()*sizeof(Face);
    if (cacheable) {
        for (const auto& m:batch.models) {
            sources.emplace_back(m.mesh);
            if (m.floor) sources.emplace_back(m.floor);
        }
        signature=std::move(key);
    }
    return true;
}

void SceneTrace::bind(ID3D11DeviceContext* ctx,const SceneOptions& opt) const {
    struct Settings {
        uint32_t count,samples,shadow,pad;
        float distance,reflection,bounce,bias;
    } data{node_count,opt.samples,opt.shadows?1u:0u,0,opt.distance,opt.reflection,opt.bounce,.0004f};
    ctx->UpdateSubresource(constants.Get(),0,nullptr,&data,0,0);
    ctx->PSSetConstantBuffers(4,1,constants.GetAddressOf());
    ID3D11ShaderResourceView* v[]={nodes.Get(),triangles.Get()};
    ctx->PSSetShaderResources(9,2,v);
    ID3D11ShaderResourceView* textures[8]{};
    for (unsigned i=0;i<maps.size();++i) textures[i]=maps[i].Get();
    ctx->PSSetShaderResources(11,8,textures);
}
} // namespace mesh3d

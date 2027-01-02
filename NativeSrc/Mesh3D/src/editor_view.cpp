#include "gpu_renderer.hpp"
#include "camera_view.hpp"
#include <charconv>
#include <filesystem>
#include <fstream>
#include <string_view>
#include "view_probe_dxbc.hpp"
namespace mesh3d {
using namespace DirectX;
using Microsoft::WRL::ComPtr;

namespace {
bool read_camera(std::string_view line, float (&v)[6]) {
    for (int i=0;i<6;++i) {
        const auto result=std::from_chars(line.data(),line.data()+line.size(),v[i]);
        if (result.ec!=std::errc{} || !std::isfinite(v[i])) return false;
        line.remove_prefix(result.ptr-line.data());
        if (i<5) {
            if (line.empty() || line.front()!=',') return false;
            line.remove_prefix(1);
        }
    }
    return line.empty();
}

// PROJECT_FILE exposes the plugin's own tables only. Read display.camera
// once on project load. Skip long asset/script rows without accumulating them.
std::unordered_map<int,EditorOrbit> read_orbits(const wchar_t* path) {
    std::unordered_map<int,EditorOrbit> views;
    if (!path || !*path) return views;
    const std::filesystem::path file(path);
    if (_wcsicmp(file.extension().c_str(),L".aup2")!=0) return views;
    std::ifstream input(file,std::ios::binary);
    bool scene=false;
    int id=-1;
    char buffer[1024];
    while (input) {
        if (!input.getline(buffer,sizeof(buffer))) {
            if (input.eof() || input.bad()) break;
            input.clear();
            input.ignore((std::numeric_limits<std::streamsize>::max)(),'\n');
            continue;
        }
        std::string_view line(buffer);
        if (!line.empty() && line.back()=='\r') line.remove_suffix(1);
        if (line.empty()) continue;
        if (line.front()=='[') {
            scene=line.substr(0,7)=="[scene." && line.back()==']';
            id=-1;
        } else if (scene && line.substr(0,6)=="scene=") {
            const auto end=line.data()+line.size();
            auto result=std::from_chars(line.data()+6,end,id);
            if (result.ec!=std::errc{} || result.ptr!=end) id=-1;
        } else if (id>=0 && line.substr(0,15)=="display.camera=") {
            float values[6];
            if (read_camera(line.substr(15),values)) views[id].seed(values);
        }
    }
    return views;
}
} // namespace

void GpuRenderer::load_editor_views(const wchar_t* path) {
    auto views=read_orbits(path);
    std::lock_guard<std::mutex> lock(m_gpu_mtx);
    m_orbits.swap(views);
    m_scene_pass={};
    m_camera_lights={};
    ++m_project;
}

struct GpuRenderer::ProjectionProbe {
    ComPtr<ID3D11GeometryShader> shader;
    ComPtr<ID3D11Buffer> clip, staging;
    static constexpr UINT bytes=6*sizeof(XMFLOAT4);
    bool create(ID3D11Device* dev) {
        D3D11_SO_DECLARATION_ENTRY entry{0,"SV_POSITION",0,0,4,0};
        const UINT stride=sizeof(XMFLOAT4);
        if (FAILED(dev->CreateGeometryShaderWithStreamOutput(g_view_probe_dxbc,sizeof(g_view_probe_dxbc),
            &entry,1,&stride,1,D3D11_SO_NO_RASTERIZED_STREAM,nullptr,&shader))) return false;
        D3D11_BUFFER_DESC b{};
        b.ByteWidth=bytes;
        b.BindFlags=D3D11_BIND_STREAM_OUTPUT;
        if (FAILED(dev->CreateBuffer(&b,nullptr,&clip))) return false;
        b.Usage=D3D11_USAGE_STAGING;
        b.BindFlags=0;
        b.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        return SUCCEEDED(dev->CreateBuffer(&b,nullptr,&staging));
    }
    bool read(ID3D11DeviceContext* ctx,FILTER_PROC_VIDEO* video, XMFLOAT4 (&result)[6]) {
        ID3D11Buffer* prior[D3D11_SO_BUFFER_SLOT_COUNT]={};
        ctx->SOGetTargets(D3D11_SO_BUFFER_SLOT_COUNT,prior);
        bool busy=false;
        for(auto* buffer:prior) if(buffer) {buffer->Release();busy=true;}
        ComPtr<ID3D11GeometryShader> gs;
        ctx->GSGetShader(&gs,nullptr,nullptr);
        if (gs || busy) return false;
        VERTEX_COLOR_NORM vertices[6]{};
        vertices[0].x=vertices[1].y=vertices[2].z=512;
        vertices[3].x=vertices[4].y=vertices[5].z=-512;
        for (auto& v:vertices) v.vz=-1;
        const float zero[24]={};
        ctx->UpdateSubresource(clip.Get(),0,nullptr,zero,0,0);
        const UINT offset=0;
        {
            // No rasterized stream, no writes to the host's color or depth.
            // Both stages were idle on entry. Release them even on rejection.
            struct Reset {
                ID3D11DeviceContext* context;
                ~Reset() {
                    context->SOSetTargets(0,nullptr,nullptr);
                    context->GSSetShader(nullptr,nullptr,0);
                }
            } reset{ctx};
            ctx->SOSetTargets(1,clip.GetAddressOf(),&offset);
            ctx->GSSetShader(shader.Get(),nullptr,0);
            if (!video->draw_poly(VERTEX_TYPE::TRIANGLE_COLOR_NORM,vertices,6,nullptr)) return false;
        }
        ctx->CopyResource(staging.Get(),clip.Get());
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if(FAILED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&mapped))) return false;
        std::memcpy(result,mapped.pData,bytes);
        ctx->Unmap(staging.Get(),0);
        return true;
    }
};

// Symmetric pairs recover the three basis vectors and the origin before the
// perspective divide. Strip the host object transform, then normalize each
// clip column independently. The host's depth convention is irrelevant.
static bool recover_view(const XMFLOAT4 (&points)[6], FXMMATRIX local_to_world,
                         UINT width, UINT height, const RenderRequest& req, const EditorOrbit& orbit, EditorView& result) {
    double clip[4][4]{}, best[4]{};
    for (int i=0; i<3; ++i) {
        const auto& a=points[i];
        const auto& b=points[i+3];
        const double pos[]={a.x,a.y,a.z,a.w}, neg[]={b.x,b.y,b.z,b.w};
        for (int j=0; j<4; ++j) {
            const double mid=(pos[j]+neg[j])*.5;
            if (!std::isfinite(mid) || (i && std::abs(mid-clip[3][j])>.002+.0001*std::abs(mid))) return false;
            clip[i][j]=(pos[j]-neg[j])/1024.;
            // Retain the midpoint with least cancellation on each axis.
            if (!i || std::abs(clip[i][j])<best[j]) {
                clip[3][j]=mid;
                best[j]=std::abs(clip[i][j]);
            }
        }
    }
    XMFLOAT4X4 world;
    XMStoreFloat4x4(&world,local_to_world);
    // Solve world * VP = clip in double precision, including the translation.
    double left[4][4];
    for (int i=0;i<4;++i) for (int j=0;j<4;++j) left[i][j]=world.m[i][j];
    for (int i=0;i<4;++i) {
        int pivot=i;
        for (int j=i+1;j<4;++j)
            if (std::abs(left[j][i])>std::abs(left[pivot][i])) pivot=j;
        if (!(std::abs(left[pivot][i])>1.e-12)) return false;
        if (pivot!=i) { std::swap(left[pivot],left[i]); std::swap(clip[pivot],clip[i]); }
        const double scale=1./left[i][i];
        for (int j=0;j<4;++j) { left[i][j]*=scale; clip[i][j]*=scale; }
        for (int k=0;k<4;++k) if (k!=i) {
            const double factor=left[k][i];
            for (int j=0;j<4;++j) {
                left[k][j]-=left[i][j]*factor;
                clip[k][j]-=clip[i][j]*factor;
            }
        }
    }
    // At an exact pole AviUtl2 can return zero screen axes, but W still
    // determines the vertical direction and camera height. X/Z no longer
    // survive projection. Use the independent scene orbit for them.
    bool collapsed=true;
    for (const auto& row:clip) collapsed=collapsed && row[0]==0 && row[1]==0;
    if (collapsed && std::abs(clip[1][3])>1.e-8 &&
        std::hypot(clip[0][3],clip[2][3])<=std::abs(clip[1][3])*1.e-7) {
        const float y=float(-clip[3][3]/clip[1][3]);
        if (!std::isfinite(y)) return false;
        const float sign=clip[1][3]>0 ? 1.f : -1.f;
        XMFLOAT3 p;
        if (!orbit.pole(y,sign,p)) return false;
        const auto pos=XMVectorSet(p.x,p.y,p.z,1);
        const auto base=camera::look_at(pos,pos+XMVectorSet(0,sign,0,0));
        XMStoreFloat4x4(&result.matrix,camera::roll(base,req.editor_roll_deg));
        XMStoreFloat3(&result.eye,pos);
        result.focal_px=req.focal_px>0.f ? req.focal_px : 1024.f;
        return true;
    }
    XMMATRIX columns;
    double lengths[4]{};
    for(int j:{0,1,3}) {
        const double n=std::sqrt(clip[0][j]*clip[0][j]+clip[1][j]*clip[1][j]+clip[2][j]*clip[2][j]);
        if (!(n>0)) return false;
        lengths[j]=n;
        const double scale=(j==3 ? -1. : 1.)/n;
        columns.r[j]=XMVectorSet(float(clip[0][j]*scale),float(clip[1][j]*scale),
                                 float(clip[2][j]*scale),float(clip[3][j]*scale));
    }
    const double fx=.5*width*lengths[0]/lengths[3], fy=.5*height*lengths[1]/lengths[3];
    if (!(fy>.01 && fy<1.e7 && std::abs(fx-fy)<.003*fy)) return false;
    const auto x=columns.r[0], y=columns.r[1], z=columns.r[3];
    if (!(std::abs(XMVectorGetX(XMVector3Dot(x,y)))<.002f &&
          XMVectorGetX(XMVector3LengthSq(XMVector3Cross(x,y)-z))<.00001f)) return false;
    const auto view=XMMatrixTranspose(XMMATRIX(x,y,z,XMVectorSet(0,0,0,1)));
    const auto eye=XMMatrixInverse(nullptr,view).r[3];
    if (XMVector4IsNaN(eye) || XMVector4IsInfinite(eye)) return false;
    // Only use the direction from the camera tracks when the independent
    // projection agrees with every axis and the eye to within probe noise.
    // This retains the azimuth of very short horizontal baselines at a pole.
    const auto matches=[&](FXMMATRIX candidate, float tolerance=2.e-6f) {
        for (int i=0; i<3; ++i)
            if (!XMVector3NearEqual(candidate.r[i],view.r[i],XMVectorReplicate(tolerance))) return false;
        return true;
    };
    const auto use=[&](FXMMATRIX base, FXMVECTOR position) {
        XMStoreFloat4x4(&result.matrix,camera::roll(base,req.editor_roll_deg));
        XMStoreFloat3(&result.eye,position);
    };
    // Remove a few ulps of drift near a representable subpixel. Leave
    // arbitrary focal lengths intact, including animated zoom.
    const double focal=.5*(fx+fy);
    const double nearest=std::round(focal*256.)/256.;
    result.focal_px=float(std::abs(focal-nearest)<focal*1.e-6 ? nearest : focal);
    const auto accept=[&](FXMVECTOR pos,FXMVECTOR target) {
        if (!XMVector3NearEqual(pos,eye,XMVectorReplicate(4.e-6f)) || XMVector3Equal(pos,target))
            return false;
        const auto base=camera::look_at(pos,target);
        if (!matches(base)) return false;
        use(base,pos);
        return true;
    };
    if (orbit.from_project &&
        accept(XMVectorSetW(XMLoadFloat3(&orbit.eye),1),XMVectorSetW(XMLoadFloat3(&orbit.centre),1)))
        return true;
    if (req.use_explicit_cam &&
        accept(XMVectorSet(req.cam_pos[0],req.cam_pos[1],req.cam_pos[2],1),
               XMVectorSet(req.cam_target[0],req.cam_target[1],req.cam_target[2],1)))
        return true;
    // A centred orbit can be replayed on the host's centipixel grid. Avoid
    // snapping yaw at a pole or discarding genuine roll on an arbitrary view.
    const bool centered=std::abs(XMVectorGetW(x))<1.e-6f && std::abs(XMVectorGetW(y))<1.e-6f;
    if (centered && XMVectorGetW(z)<-.25f && std::abs(XMVectorGetY(x))<1.e-6f && XMVectorGetY(y)>0) {
        const auto pixels=[](float t) { return float(std::round(double(t)*25600.)/25600.); };
        const auto pos=XMVectorSet(pixels(XMVectorGetX(eye)),pixels(XMVectorGetY(eye)),pixels(XMVectorGetZ(eye)),1);
        const auto base=camera::look_at(pos,XMVectorSet(0,0,0,1));
        if (matches(base,1.e-5f)) {
            use(base,pos);
            return true;
        }
    }
    use(view,eye);
    return true;
}

bool GpuRenderer::editor_view(FILTER_PROC_VIDEO* video,ID3D11Texture2D* target,RenderRequest& req) {
    if (!video || !video->scene || !target) return false;
    ComPtr<ID3D11Device> dev;
    target->GetDevice(&dev);
    if (!dev) return false;
    std::shared_ptr<ProjectionProbe> probe;
    uint64_t project;
    {
        std::lock_guard<std::mutex> lock(m_gpu_mtx);
        if (!ensure_device_locked(dev.Get())) return false;
        if (m_scene_pass.continues(req,target,true)) {
            req.editor=m_scene_pass.editor;
            return true;
        }
        if (!m_probe) {
            auto fresh=std::make_shared<ProjectionProbe>();
            if (!fresh->create(dev.Get())) return false;
            m_probe=std::move(fresh);
        }
        if (m_probe.use_count()!=1) return false;
        probe=m_probe;
        project=m_project;
    }
    // Host callbacks are synchronous. Never hold the renderer lock across one.
    ComPtr<ID3D11DeviceContext> ctx;
    dev->GetImmediateContext(&ctx);
    if (!ctx) return false;
    XMFLOAT4 points[6]{};
    if (!probe->read(ctx.Get(),video,points) || video->get_framebuffer_texture2d()!=target) return false;
    D3D11_TEXTURE2D_DESC desc{};
    target->GetDesc(&desc);
    const float u=1.f/req.au2_cam_scale;
    const auto world=XMMatrixScaling(u,-u,-u)*XMLoadFloat4x4(&req.group_matrix);
    std::lock_guard<std::mutex> lock(m_gpu_mtx);
    if (project!=m_project || probe!=m_probe) return false;
    auto& orbit=m_orbits[video->scene->id];
    if (!recover_view(points,world,desc.Width,desc.Height,req,orbit,req.editor)) return false;
    orbit.observe(req.editor);
    return true;
}
} // namespace mesh3d

#pragma once
// Canonical Full-Pipeline RAII Direct3D 11 Immediate Context State Guard for Aul2Box.
// Stores shader classes, bindings of all six SRV stages, CS/OM UAVs and the
// fixed-function state modified by the plugins. Stream output, predication
// and D3D11.1 constant buffer subranges must not be changed by a plugin.
// Keep full SRV capture separate from the small intra-dispatch barrier.
// Safety rule:
//  NEVER call ID3D11DeviceContext::ClearState() on AviUtl2's shared immediate context.
//  Use unbind_hazards() / unbind_compute_io() / flush_vram_reclaim() instead.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <d3d11.h>
#include <wrl/client.h>

namespace aul2box_bus {

class D3D11StateGuard {
public:
    static constexpr UINT kMaxVBs      = D3D11_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT;
    static constexpr UINT kMaxCBs      = 8;
    static constexpr UINT kMaxSRVs     = D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT;
    static constexpr UINT kMaxUAVs     = 64;
    static constexpr UINT kMaxSamplers = 8;
    static constexpr UINT kMaxRTVs     = 8;

    explicit D3D11StateGuard(ID3D11DeviceContext* ctx) noexcept
        : m_ctx(ctx) {
        if (!m_ctx) return;

        Microsoft::WRL::ComPtr<ID3D11Device> device;
        m_ctx->GetDevice(device.GetAddressOf());
        if (device) {
            const D3D_FEATURE_LEVEL fl = device->GetFeatureLevel();
            if (fl >= D3D_FEATURE_LEVEL_11_1) {
                m_uav_count = kMaxUAVs;
            } else if (fl < D3D_FEATURE_LEVEL_11_0) {
                m_uav_count = 0;
            }
        }

        // Input Assembler
        m_ctx->IAGetInputLayout(m_ia_layout.GetAddressOf());
        {
            ID3D11Buffer* raw_vbs[kMaxVBs] = {};
            m_ctx->IAGetVertexBuffers(0, kMaxVBs, raw_vbs, m_ia_vb_strides, m_ia_vb_offsets);
            for (UINT i = 0; i < kMaxVBs; ++i) m_ia_vbs[i].Attach(raw_vbs[i]);
        }
        m_ctx->IAGetIndexBuffer(m_ia_ib.GetAddressOf(), &m_ia_ib_fmt, &m_ia_ib_offset);
        m_ctx->IAGetPrimitiveTopology(&m_ia_topology);

        // Vertex Shader
        {
            m_ctx->VSGetShader(m_vs.GetAddressOf(), m_vs_ci.refs, &m_vs_ci.count);
            ID3D11Buffer* raw_cbs[kMaxCBs] = {};
            m_ctx->VSGetConstantBuffers(0, kMaxCBs, raw_cbs);
            for (UINT i = 0; i < kMaxCBs; ++i) m_vs_cbs[i].Attach(raw_cbs[i]);

            ID3D11SamplerState* raw_samps[kMaxSamplers] = {};
            m_ctx->VSGetSamplers(0, kMaxSamplers, raw_samps);
            for (UINT i = 0; i < kMaxSamplers; ++i) m_vs_samplers[i].Attach(raw_samps[i]);
        }

        // Geometry / Hull / Domain Shaders
        {
            m_ctx->GSGetShader(m_gs.GetAddressOf(), m_gs_ci.refs, &m_gs_ci.count);
            m_ctx->HSGetShader(m_hs.GetAddressOf(), m_hs_ci.refs, &m_hs_ci.count);
            m_ctx->DSGetShader(m_ds.GetAddressOf(), m_ds_ci.refs, &m_ds_ci.count);
        }

        // Pixel Shader
        {
            m_ctx->PSGetShader(m_ps.GetAddressOf(), m_ps_ci.refs, &m_ps_ci.count);
            ID3D11Buffer* raw_cbs[kMaxCBs] = {};
            m_ctx->PSGetConstantBuffers(0, kMaxCBs, raw_cbs);
            for (UINT i = 0; i < kMaxCBs; ++i) m_ps_cbs[i].Attach(raw_cbs[i]);

            ID3D11SamplerState* raw_samps[kMaxSamplers] = {};
            m_ctx->PSGetSamplers(0, kMaxSamplers, raw_samps);
            for (UINT i = 0; i < kMaxSamplers; ++i) m_ps_samplers[i].Attach(raw_samps[i]);
        }

        // Compute Shader
        {
            m_ctx->CSGetShader(m_cs.GetAddressOf(), m_cs_ci.refs, &m_cs_ci.count);
            ID3D11Buffer* raw_cbs[kMaxCBs] = {};
            m_ctx->CSGetConstantBuffers(0, kMaxCBs, raw_cbs);
            for (UINT i = 0; i < kMaxCBs; ++i) m_cs_cbs[i].Attach(raw_cbs[i]);

            if (m_uav_count > 0) {
                ID3D11UnorderedAccessView* raw_uavs[kMaxUAVs] = {};
                m_ctx->CSGetUnorderedAccessViews(0, m_uav_count, raw_uavs);
                for (UINT i = 0; i < m_uav_count; ++i) {
                    if (raw_uavs[i]) m_had_cs_uavs = true;
                    m_cs_uavs[i].Attach(raw_uavs[i]);
                }
            }

            ID3D11SamplerState* raw_samps[kMaxSamplers] = {};
            m_ctx->CSGetSamplers(0, kMaxSamplers, raw_samps);
            for (UINT i = 0; i < kMaxSamplers; ++i) m_cs_samplers[i].Attach(raw_samps[i]);
        }

        // Rasterizer
        m_ctx->RSGetState(m_rs_state.GetAddressOf());
        m_num_viewports = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
        m_ctx->RSGetViewports(&m_num_viewports, m_viewports);
        m_num_scissors = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
        m_ctx->RSGetScissorRects(&m_num_scissors, m_scissors);

        // Output Merger
        {
            ID3D11RenderTargetView* raw_rtvs[kMaxRTVs] = {};
            m_ctx->OMGetRenderTargets(kMaxRTVs, raw_rtvs, m_om_dsv.GetAddressOf());
            if (m_uav_count > 0) {
                ID3D11UnorderedAccessView* raw_om[kMaxUAVs]{};
                m_ctx->OMGetRenderTargetsAndUnorderedAccessViews(0, nullptr, nullptr, 0, m_uav_count, raw_om);
                for (UINT i = 0; i < m_uav_count; ++i) m_om_uavs[i].Attach(raw_om[i]);
            }
            for (UINT i = 0; i < kMaxRTVs; ++i) m_om_rtvs[i].Attach(raw_rtvs[i]);
        }
        m_ctx->OMGetBlendState(m_om_blend.GetAddressOf(), m_om_blend_factor, &m_om_sample_mask);
        m_ctx->OMGetDepthStencilState(m_om_dss.GetAddressOf(), &m_om_stencil_ref);

        // Only at entry do we know exactly which slots are bound. Plugins can
        // subsequently touch any slot, so public barriers and exit still clear all.
        m_vs_srvs.capture_and_unbind(m_ctx);
        m_gs_srvs.capture_and_unbind(m_ctx);
        m_hs_srvs.capture_and_unbind(m_ctx);
        m_ds_srvs.capture_and_unbind(m_ctx);
        m_ps_srvs.capture_and_unbind(m_ctx);
        m_cs_srvs.capture_and_unbind(m_ctx);
        unbind_outputs_and_shaders();
    }

    D3D11StateGuard(const D3D11StateGuard&) = delete;
    D3D11StateGuard& operator=(const D3D11StateGuard&) = delete;
    D3D11StateGuard(D3D11StateGuard&&) = delete;
    D3D11StateGuard& operator=(D3D11StateGuard&&) = delete;

    // Unbind all potential RTV/DSV/UAV/SRV hazards and optional shader stages.
    void unbind_hazards() noexcept {
        if (!m_ctx) return;
        unbind_outputs_and_shaders();
        m_ctx->CSSetShaderResources(0, kMaxSRVs, kNullSRVs);
        m_ctx->GSSetShaderResources(0, kMaxSRVs, kNullSRVs);
        m_ctx->HSSetShaderResources(0, kMaxSRVs, kNullSRVs);
        m_ctx->DSSetShaderResources(0, kMaxSRVs, kNullSRVs);
        m_ctx->VSSetShaderResources(0, kMaxSRVs, kNullSRVs);
        m_ctx->PSSetShaderResources(0, kMaxSRVs, kNullSRVs);
    }

    // Compatibility alias for plugins previously using unbind_all_hazards().
    void unbind_all_hazards() noexcept {
        unbind_hazards();
    }

    // Lightweight barrier between consecutive Compute passes.
    void unbind_compute_io() noexcept {
        if (!m_ctx) return;
        const UINT uav_n = m_uav_count < 8u ? m_uav_count : 8u;
        if (uav_n > 0) {
            m_ctx->CSSetUnorderedAccessViews(0, uav_n, kNullUAVs, nullptr);
        }
        m_ctx->CSSetShaderResources(0, 16, kNullSRVs);
    }

    // Safely detach plugin views and flush command queue for VRAM reclamation.
    // NEVER calls ClearState() on AviUtl2's shared immediate context.
    void flush_vram_reclaim() noexcept {
        if (!m_ctx) return;
        unbind_hazards();
        m_ctx->Flush();
    }

    ID3D11DeviceContext* context() const noexcept { return m_ctx; }

    ~D3D11StateGuard() noexcept {
        if (!m_ctx) return;

        // Clear plugin bindings first so restoring host RTVs/SRVs/UAVs never causes a hazard.
        unbind_hazards();

        // Restore Output Merger
        {
            ID3D11RenderTargetView* raw_rtvs[kMaxRTVs] = {};
            for (UINT i = 0; i < kMaxRTVs; ++i) raw_rtvs[i] = m_om_rtvs[i].Get();
            UINT count = kMaxRTVs;
            while (count && !raw_rtvs[count-1]) --count;
            ID3D11UnorderedAccessView* uavs[kMaxUAVs]{};
            bool has_om_uavs = false;
            for (UINT i = count; i < m_uav_count; ++i) {
                uavs[i] = m_om_uavs[i].Get();
                if (uavs[i]) has_om_uavs = true;
            }
            if (has_om_uavs && count < m_uav_count) {
                m_ctx->OMSetRenderTargetsAndUnorderedAccessViews(count, count ? raw_rtvs : nullptr, m_om_dsv.Get(),
                    count, m_uav_count - count, uavs + count, nullptr);
            } else {
                m_ctx->OMSetRenderTargets(count, count ? raw_rtvs : nullptr, m_om_dsv.Get());
            }
        }
        m_ctx->OMSetBlendState(m_om_blend.Get(), m_om_blend_factor, m_om_sample_mask);
        m_ctx->OMSetDepthStencilState(m_om_dss.Get(), m_om_stencil_ref);

        // Restore Input Assembler
        m_ctx->IASetInputLayout(m_ia_layout.Get());
        {
            ID3D11Buffer* raw_vbs[kMaxVBs] = {};
            for (UINT i = 0; i < kMaxVBs; ++i) raw_vbs[i] = m_ia_vbs[i].Get();
            m_ctx->IASetVertexBuffers(0, kMaxVBs, raw_vbs, m_ia_vb_strides, m_ia_vb_offsets);
        }
        m_ctx->IASetIndexBuffer(m_ia_ib.Get(), m_ia_ib_fmt, m_ia_ib_offset);
        m_ctx->IASetPrimitiveTopology(m_ia_topology);

        // Restore Vertex Shader
        m_ctx->VSSetShader(m_vs.Get(), m_vs_ci.refs, m_vs_ci.count);
        {
            ID3D11Buffer* raw_cbs[kMaxCBs] = {};
            for (UINT i = 0; i < kMaxCBs; ++i) raw_cbs[i] = m_vs_cbs[i].Get();
            m_ctx->VSSetConstantBuffers(0, kMaxCBs, raw_cbs);

            ID3D11SamplerState* raw_samps[kMaxSamplers] = {};
            for (UINT i = 0; i < kMaxSamplers; ++i) raw_samps[i] = m_vs_samplers[i].Get();
            m_ctx->VSSetSamplers(0, kMaxSamplers, raw_samps);
        }

        // Restore Geometry / Hull / Domain Shaders
        m_ctx->GSSetShader(m_gs.Get(), m_gs_ci.refs, m_gs_ci.count);
        m_ctx->HSSetShader(m_hs.Get(), m_hs_ci.refs, m_hs_ci.count);
        m_ctx->DSSetShader(m_ds.Get(), m_ds_ci.refs, m_ds_ci.count);

        // Restore Pixel Shader
        m_ctx->PSSetShader(m_ps.Get(), m_ps_ci.refs, m_ps_ci.count);
        {
            ID3D11Buffer* raw_cbs[kMaxCBs] = {};
            for (UINT i = 0; i < kMaxCBs; ++i) raw_cbs[i] = m_ps_cbs[i].Get();
            m_ctx->PSSetConstantBuffers(0, kMaxCBs, raw_cbs);

            ID3D11SamplerState* raw_samps[kMaxSamplers] = {};
            for (UINT i = 0; i < kMaxSamplers; ++i) raw_samps[i] = m_ps_samplers[i].Get();
            m_ctx->PSSetSamplers(0, kMaxSamplers, raw_samps);
        }

        // Restore Compute Shader
        m_ctx->CSSetShader(m_cs.Get(), m_cs_ci.refs, m_cs_ci.count);
        {
            ID3D11Buffer* raw_cbs[kMaxCBs] = {};
            for (UINT i = 0; i < kMaxCBs; ++i) raw_cbs[i] = m_cs_cbs[i].Get();
            m_ctx->CSSetConstantBuffers(0, kMaxCBs, raw_cbs);

            if (m_had_cs_uavs && m_uav_count > 0) {
                ID3D11UnorderedAccessView* raw_uavs[kMaxUAVs] = {};

                for (UINT i = 0; i < m_uav_count; ++i) raw_uavs[i] = m_cs_uavs[i].Get();
                m_ctx->CSSetUnorderedAccessViews(0, m_uav_count, raw_uavs, nullptr);
            }

            ID3D11SamplerState* raw_samps[kMaxSamplers] = {};
            for (UINT i = 0; i < kMaxSamplers; ++i) raw_samps[i] = m_cs_samplers[i].Get();
            m_ctx->CSSetSamplers(0, kMaxSamplers, raw_samps);
        }

        m_vs_srvs.restore(m_ctx);
        m_gs_srvs.restore(m_ctx);
        m_hs_srvs.restore(m_ctx);
        m_ds_srvs.restore(m_ctx);
        m_ps_srvs.restore(m_ctx);
        m_cs_srvs.restore(m_ctx);

        // Restore Rasterizer
        m_ctx->RSSetState(m_rs_state.Get());
        m_ctx->RSSetViewports(m_num_viewports, m_num_viewports > 0 ? m_viewports : nullptr);
        m_ctx->RSSetScissorRects(m_num_scissors, m_num_scissors > 0 ? m_scissors : nullptr);
    }

private:
    inline static constexpr ID3D11ShaderResourceView* kNullSRVs[kMaxSRVs]{};
    inline static constexpr ID3D11UnorderedAccessView* kNullUAVs[kMaxUAVs]{};

    void unbind_outputs_and_shaders() noexcept {
        if (m_uav_count > 0) {
            m_ctx->OMSetRenderTargetsAndUnorderedAccessViews(0, nullptr, nullptr, 0, m_uav_count, kNullUAVs, nullptr);
            m_ctx->CSSetUnorderedAccessViews(0, m_uav_count, kNullUAVs, nullptr);
        } else {
            m_ctx->OMSetRenderTargets(0, nullptr, nullptr);
        }
        m_ctx->CSSetShader(nullptr, nullptr, 0);
        m_ctx->GSSetShader(nullptr, nullptr, 0);
        m_ctx->HSSetShader(nullptr, nullptr, 0);
        m_ctx->DSSetShader(nullptr, nullptr, 0);
    }

    // GetShaderResources returns one owned reference per occupied slot, including
    // repeated views. Keep those references in the API's native array layout.
    template<auto GetViews, auto SetViews>
    struct ShaderResources {
        ID3D11ShaderResourceView* refs[kMaxSRVs]{};
        UINT first = 0, end = 0;

        void capture_and_unbind(ID3D11DeviceContext* ctx) noexcept {
            (ctx->*GetViews)(0, kMaxSRVs, refs);
            end = kMaxSRVs;
            while (end && !refs[end - 1]) --end;
            while (first < end && !refs[first]) ++first;
            if (end) (ctx->*SetViews)(first, end - first, kNullSRVs);
        }

        void restore(ID3D11DeviceContext* ctx) const noexcept {
            if (end) (ctx->*SetViews)(first, end - first, refs + first);
        }

        ~ShaderResources() noexcept {
            for (UINT i = first; i < end; ++i) if (refs[i]) refs[i]->Release();
        }
    };

    ShaderResources<&ID3D11DeviceContext::VSGetShaderResources, &ID3D11DeviceContext::VSSetShaderResources> m_vs_srvs;
    ShaderResources<&ID3D11DeviceContext::GSGetShaderResources, &ID3D11DeviceContext::GSSetShaderResources> m_gs_srvs;
    ShaderResources<&ID3D11DeviceContext::HSGetShaderResources, &ID3D11DeviceContext::HSSetShaderResources> m_hs_srvs;
    ShaderResources<&ID3D11DeviceContext::DSGetShaderResources, &ID3D11DeviceContext::DSSetShaderResources> m_ds_srvs;
    ShaderResources<&ID3D11DeviceContext::PSGetShaderResources, &ID3D11DeviceContext::PSSetShaderResources> m_ps_srvs;
    ShaderResources<&ID3D11DeviceContext::CSGetShaderResources, &ID3D11DeviceContext::CSSetShaderResources> m_cs_srvs;

    struct ShaderClasses {
        ID3D11ClassInstance* refs[D3D11_SHADER_MAX_INTERFACES]{};
        UINT count = D3D11_SHADER_MAX_INTERFACES;
        ~ShaderClasses() noexcept {
            for (UINT i = 0; i < count && i < D3D11_SHADER_MAX_INTERFACES; ++i)
                if (refs[i]) refs[i]->Release();
        }
    };
    ShaderClasses m_vs_ci, m_hs_ci, m_ds_ci, m_gs_ci, m_ps_ci, m_cs_ci;
    UINT m_uav_count = D3D11_PS_CS_UAV_REGISTER_COUNT;
    Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> m_om_uavs[kMaxUAVs];
    ID3D11DeviceContext* m_ctx = nullptr;

    Microsoft::WRL::ComPtr<ID3D11InputLayout> m_ia_layout;
    Microsoft::WRL::ComPtr<ID3D11Buffer>      m_ia_vbs[kMaxVBs];
    UINT                                      m_ia_vb_strides[kMaxVBs] = {};
    UINT                                      m_ia_vb_offsets[kMaxVBs] = {};
    Microsoft::WRL::ComPtr<ID3D11Buffer>      m_ia_ib;
    DXGI_FORMAT                               m_ia_ib_fmt    = DXGI_FORMAT_UNKNOWN;
    UINT                                      m_ia_ib_offset = 0;
    D3D11_PRIMITIVE_TOPOLOGY                  m_ia_topology  = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;

    Microsoft::WRL::ComPtr<ID3D11VertexShader>       m_vs;
    Microsoft::WRL::ComPtr<ID3D11Buffer>             m_vs_cbs[kMaxCBs];
    Microsoft::WRL::ComPtr<ID3D11SamplerState>       m_vs_samplers[kMaxSamplers];

    Microsoft::WRL::ComPtr<ID3D11GeometryShader>     m_gs;
    Microsoft::WRL::ComPtr<ID3D11HullShader>         m_hs;
    Microsoft::WRL::ComPtr<ID3D11DomainShader>       m_ds;

    Microsoft::WRL::ComPtr<ID3D11PixelShader>        m_ps;
    Microsoft::WRL::ComPtr<ID3D11Buffer>             m_ps_cbs[kMaxCBs];
    Microsoft::WRL::ComPtr<ID3D11SamplerState>       m_ps_samplers[kMaxSamplers];

    Microsoft::WRL::ComPtr<ID3D11ComputeShader>       m_cs;
    Microsoft::WRL::ComPtr<ID3D11Buffer>              m_cs_cbs[kMaxCBs];
    Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> m_cs_uavs[kMaxUAVs];
    Microsoft::WRL::ComPtr<ID3D11SamplerState>        m_cs_samplers[kMaxSamplers];
    bool                                              m_had_cs_uavs = false;

    Microsoft::WRL::ComPtr<ID3D11RasterizerState> m_rs_state;
    UINT           m_num_viewports = 0;
    D3D11_VIEWPORT m_viewports[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE] = {};
    UINT           m_num_scissors  = 0;
    D3D11_RECT     m_scissors[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE] = {};

    Microsoft::WRL::ComPtr<ID3D11RenderTargetView>  m_om_rtvs[kMaxRTVs];
    Microsoft::WRL::ComPtr<ID3D11DepthStencilView>  m_om_dsv;
    Microsoft::WRL::ComPtr<ID3D11BlendState>        m_om_blend;
    float                                           m_om_blend_factor[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    UINT                                            m_om_sample_mask     = 0xFFFFFFFFu;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> m_om_dss;
    UINT                                            m_om_stencil_ref     = 0;
};

} // namespace aul2box_bus

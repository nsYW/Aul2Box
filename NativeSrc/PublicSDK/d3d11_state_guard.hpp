#pragma once
// Canonical Full-Pipeline RAII Direct3D 11 Immediate Context State Guard for Aul2Box.
//
// Saves and restores ALL Graphics & Compute pipeline stages so AviUtl2's host
// D3D11 ImmediateContext bindings and shadow state remain 100% intact across
// every filter's proc_video() execution, with zero D3D11 Debug Layer hazards
// and zero COM refcount leaks.
//
// Covered stages (strict superset across all Aul2Box GPU plugins):
//  - IA : InputLayout, VertexBuffers (0..3), IndexBuffer, PrimitiveTopology
//  - VS : VertexShader, ConstantBuffers (0..7), ShaderResources (0..15), Samplers (0..7)
//  - GS / HS / DS : Shaders saved & unbound during plugin work, restored on exit
//  - PS : PixelShader, ConstantBuffers (0..7), ShaderResources (0..15), Samplers (0..7)
//  - CS : ComputeShader, ConstantBuffers (0..7), ShaderResources (0..15),
//         UnorderedAccessViews (0..7, keeping append/consume counters), Samplers (0..7)
//  - RS : RasterizerState, Viewports (all 16), ScissorRects (all 16)
//  - OM : RenderTargets (0..7) + DepthStencilView, BlendState, DepthStencilState
//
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
    static constexpr UINT kMaxVBs      = 4;
    static constexpr UINT kMaxCBs      = 8;
    static constexpr UINT kMaxSRVs     = 16;
    static constexpr UINT kMaxUAVs     = 8;
    static constexpr UINT kMaxSamplers = 8;
    static constexpr UINT kMaxRTVs     = 8;

    explicit D3D11StateGuard(ID3D11DeviceContext* ctx) noexcept
        : m_ctx(ctx) {
        if (!m_ctx) return;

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
            UINT num_ci = 0;
            m_ctx->VSGetShader(m_vs.GetAddressOf(), nullptr, &num_ci);
            ID3D11Buffer* raw_cbs[kMaxCBs] = {};
            m_ctx->VSGetConstantBuffers(0, kMaxCBs, raw_cbs);
            for (UINT i = 0; i < kMaxCBs; ++i) m_vs_cbs[i].Attach(raw_cbs[i]);

            ID3D11ShaderResourceView* raw_srvs[kMaxSRVs] = {};
            m_ctx->VSGetShaderResources(0, kMaxSRVs, raw_srvs);
            for (UINT i = 0; i < kMaxSRVs; ++i) m_vs_srvs[i].Attach(raw_srvs[i]);

            ID3D11SamplerState* raw_samps[kMaxSamplers] = {};
            m_ctx->VSGetSamplers(0, kMaxSamplers, raw_samps);
            for (UINT i = 0; i < kMaxSamplers; ++i) m_vs_samplers[i].Attach(raw_samps[i]);
        }

        // Geometry / Hull / Domain Shaders
        {
            UINT num_ci = 0;
            m_ctx->GSGetShader(m_gs.GetAddressOf(), nullptr, &num_ci);
            num_ci = 0;
            m_ctx->HSGetShader(m_hs.GetAddressOf(), nullptr, &num_ci);
            num_ci = 0;
            m_ctx->DSGetShader(m_ds.GetAddressOf(), nullptr, &num_ci);
        }

        // Pixel Shader
        {
            UINT num_ci = 0;
            m_ctx->PSGetShader(m_ps.GetAddressOf(), nullptr, &num_ci);
            ID3D11Buffer* raw_cbs[kMaxCBs] = {};
            m_ctx->PSGetConstantBuffers(0, kMaxCBs, raw_cbs);
            for (UINT i = 0; i < kMaxCBs; ++i) m_ps_cbs[i].Attach(raw_cbs[i]);

            ID3D11ShaderResourceView* raw_srvs[kMaxSRVs] = {};
            m_ctx->PSGetShaderResources(0, kMaxSRVs, raw_srvs);
            for (UINT i = 0; i < kMaxSRVs; ++i) m_ps_srvs[i].Attach(raw_srvs[i]);

            ID3D11SamplerState* raw_samps[kMaxSamplers] = {};
            m_ctx->PSGetSamplers(0, kMaxSamplers, raw_samps);
            for (UINT i = 0; i < kMaxSamplers; ++i) m_ps_samplers[i].Attach(raw_samps[i]);
        }

        // Compute Shader
        {
            UINT num_ci = 0;
            m_ctx->CSGetShader(m_cs.GetAddressOf(), nullptr, &num_ci);
            ID3D11Buffer* raw_cbs[kMaxCBs] = {};
            m_ctx->CSGetConstantBuffers(0, kMaxCBs, raw_cbs);
            for (UINT i = 0; i < kMaxCBs; ++i) m_cs_cbs[i].Attach(raw_cbs[i]);

            ID3D11ShaderResourceView* raw_srvs[kMaxSRVs] = {};
            m_ctx->CSGetShaderResources(0, kMaxSRVs, raw_srvs);
            for (UINT i = 0; i < kMaxSRVs; ++i) m_cs_srvs[i].Attach(raw_srvs[i]);

            ID3D11UnorderedAccessView* raw_uavs[kMaxUAVs] = {};
            m_ctx->CSGetUnorderedAccessViews(0, kMaxUAVs, raw_uavs);
            for (UINT i = 0; i < kMaxUAVs; ++i) {
                if (raw_uavs[i]) m_had_cs_uavs = true;
                m_cs_uavs[i].Attach(raw_uavs[i]);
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
            for (UINT i = 0; i < kMaxRTVs; ++i) m_om_rtvs[i].Attach(raw_rtvs[i]);
        }
        m_ctx->OMGetBlendState(m_om_blend.GetAddressOf(), m_om_blend_factor, &m_om_sample_mask);
        m_ctx->OMGetDepthStencilState(m_om_dss.GetAddressOf(), &m_om_stencil_ref);

        unbind_hazards();
    }

    D3D11StateGuard(const D3D11StateGuard&) = delete;
    D3D11StateGuard& operator=(const D3D11StateGuard&) = delete;
    D3D11StateGuard(D3D11StateGuard&&) = delete;
    D3D11StateGuard& operator=(D3D11StateGuard&&) = delete;

    // Unbind all potential RTV/DSV/UAV/SRV hazards and optional shader stages.
    void unbind_hazards() noexcept {
        if (!m_ctx) return;
        ID3D11RenderTargetView*    null_rtvs[kMaxRTVs] = {};
        ID3D11ShaderResourceView*  null_srvs[kMaxSRVs] = {};
        ID3D11UnorderedAccessView* null_uavs[kMaxUAVs] = {};

        m_ctx->OMSetRenderTargets(kMaxRTVs, null_rtvs, nullptr);
        m_ctx->CSSetUnorderedAccessViews(0, kMaxUAVs, null_uavs, nullptr);
        m_ctx->CSSetShaderResources(0, kMaxSRVs, null_srvs);
        m_ctx->VSSetShaderResources(0, kMaxSRVs, null_srvs);
        m_ctx->PSSetShaderResources(0, kMaxSRVs, null_srvs);

        m_ctx->CSSetShader(nullptr, nullptr, 0);
        m_ctx->GSSetShader(nullptr, nullptr, 0);
        m_ctx->HSSetShader(nullptr, nullptr, 0);
        m_ctx->DSSetShader(nullptr, nullptr, 0);
    }

    // Compatibility alias for plugins previously using unbind_all_hazards().
    void unbind_all_hazards() noexcept {
        unbind_hazards();
    }

    // Lightweight barrier between consecutive Compute passes.
    void unbind_compute_io() noexcept {
        if (!m_ctx) return;
        ID3D11UnorderedAccessView* null_uavs[kMaxUAVs] = {};
        ID3D11ShaderResourceView*  null_srvs[kMaxSRVs] = {};
        m_ctx->CSSetUnorderedAccessViews(0, kMaxUAVs, null_uavs, nullptr);
        m_ctx->CSSetShaderResources(0, kMaxSRVs, null_srvs);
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
            m_ctx->OMSetRenderTargets(kMaxRTVs, raw_rtvs, m_om_dsv.Get());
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
        m_ctx->VSSetShader(m_vs.Get(), nullptr, 0);
        {
            ID3D11Buffer* raw_cbs[kMaxCBs] = {};
            for (UINT i = 0; i < kMaxCBs; ++i) raw_cbs[i] = m_vs_cbs[i].Get();
            m_ctx->VSSetConstantBuffers(0, kMaxCBs, raw_cbs);

            ID3D11ShaderResourceView* raw_srvs[kMaxSRVs] = {};
            for (UINT i = 0; i < kMaxSRVs; ++i) raw_srvs[i] = m_vs_srvs[i].Get();
            m_ctx->VSSetShaderResources(0, kMaxSRVs, raw_srvs);

            ID3D11SamplerState* raw_samps[kMaxSamplers] = {};
            for (UINT i = 0; i < kMaxSamplers; ++i) raw_samps[i] = m_vs_samplers[i].Get();
            m_ctx->VSSetSamplers(0, kMaxSamplers, raw_samps);
        }

        // Restore Geometry / Hull / Domain Shaders
        m_ctx->GSSetShader(m_gs.Get(), nullptr, 0);
        m_ctx->HSSetShader(m_hs.Get(), nullptr, 0);
        m_ctx->DSSetShader(m_ds.Get(), nullptr, 0);

        // Restore Pixel Shader
        m_ctx->PSSetShader(m_ps.Get(), nullptr, 0);
        {
            ID3D11Buffer* raw_cbs[kMaxCBs] = {};
            for (UINT i = 0; i < kMaxCBs; ++i) raw_cbs[i] = m_ps_cbs[i].Get();
            m_ctx->PSSetConstantBuffers(0, kMaxCBs, raw_cbs);

            ID3D11ShaderResourceView* raw_srvs[kMaxSRVs] = {};
            for (UINT i = 0; i < kMaxSRVs; ++i) raw_srvs[i] = m_ps_srvs[i].Get();
            m_ctx->PSSetShaderResources(0, kMaxSRVs, raw_srvs);

            ID3D11SamplerState* raw_samps[kMaxSamplers] = {};
            for (UINT i = 0; i < kMaxSamplers; ++i) raw_samps[i] = m_ps_samplers[i].Get();
            m_ctx->PSSetSamplers(0, kMaxSamplers, raw_samps);
        }

        // Restore Compute Shader
        m_ctx->CSSetShader(m_cs.Get(), nullptr, 0);
        {
            ID3D11Buffer* raw_cbs[kMaxCBs] = {};
            for (UINT i = 0; i < kMaxCBs; ++i) raw_cbs[i] = m_cs_cbs[i].Get();
            m_ctx->CSSetConstantBuffers(0, kMaxCBs, raw_cbs);

            ID3D11ShaderResourceView* raw_srvs[kMaxSRVs] = {};
            for (UINT i = 0; i < kMaxSRVs; ++i) raw_srvs[i] = m_cs_srvs[i].Get();
            m_ctx->CSSetShaderResources(0, kMaxSRVs, raw_srvs);

            if (m_had_cs_uavs) {
                ID3D11UnorderedAccessView* raw_uavs[kMaxUAVs] = {};
                UINT keep_counts[kMaxUAVs] = {
                    0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu,
                    0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu
                };
                for (UINT i = 0; i < kMaxUAVs; ++i) raw_uavs[i] = m_cs_uavs[i].Get();
                m_ctx->CSSetUnorderedAccessViews(0, kMaxUAVs, raw_uavs, keep_counts);
            }

            ID3D11SamplerState* raw_samps[kMaxSamplers] = {};
            for (UINT i = 0; i < kMaxSamplers; ++i) raw_samps[i] = m_cs_samplers[i].Get();
            m_ctx->CSSetSamplers(0, kMaxSamplers, raw_samps);
        }

        // Restore Rasterizer
        m_ctx->RSSetState(m_rs_state.Get());
        m_ctx->RSSetViewports(m_num_viewports, m_num_viewports > 0 ? m_viewports : nullptr);
        m_ctx->RSSetScissorRects(m_num_scissors, m_num_scissors > 0 ? m_scissors : nullptr);
    }

private:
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
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_vs_srvs[kMaxSRVs];
    Microsoft::WRL::ComPtr<ID3D11SamplerState>       m_vs_samplers[kMaxSamplers];

    Microsoft::WRL::ComPtr<ID3D11GeometryShader>     m_gs;
    Microsoft::WRL::ComPtr<ID3D11HullShader>         m_hs;
    Microsoft::WRL::ComPtr<ID3D11DomainShader>       m_ds;

    Microsoft::WRL::ComPtr<ID3D11PixelShader>        m_ps;
    Microsoft::WRL::ComPtr<ID3D11Buffer>             m_ps_cbs[kMaxCBs];
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_ps_srvs[kMaxSRVs];
    Microsoft::WRL::ComPtr<ID3D11SamplerState>       m_ps_samplers[kMaxSamplers];

    Microsoft::WRL::ComPtr<ID3D11ComputeShader>       m_cs;
    Microsoft::WRL::ComPtr<ID3D11Buffer>              m_cs_cbs[kMaxCBs];
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>  m_cs_srvs[kMaxSRVs];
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

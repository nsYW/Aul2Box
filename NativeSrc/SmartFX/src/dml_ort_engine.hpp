#pragma once

#include "common_smartfx.hpp"

#include <d3d11_4.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <DirectML.h>

namespace sai {

// Dynamic Windows DirectML + ONNX Runtime Zero-Copy D3D11<->D3D12 GPU Execution Engine
// - ZERO non-system DLLs in PE IAT: dynamically probes d3d12.dll, DirectML.dll, dxgi.dll, onnxruntime.dll via LoadLibraryExW!
// - Zero-Copy GPU Path:
//     D3D11 Shared NT-Handle Texture2D (SHARED_NTHANDLE | SHARED_KEYEDMUTEX)
//     <-> ID3D12Device::OpenSharedHandle + shared ID3D11Fence/ID3D12Fence
//     <-> D3D12 GPU-to-GPU CopyTextureRegion <-> ID3D12Resource Buffer
//     <-> OrtDmlApi::CreateGPUAllocationFromD3DResource + OrtIoBinding + RunWithBinding!
// - Dynamic N-Input / M-Output Video AI Pipeline:
//     * RVM (Robust Video Matting): auto-detects r1i..r4i <-> r1o..r4o + downsample_ratio, persistent recurrent state with auto-reset!
//     * RIFE (Frame Interpolation): auto-detects img0 + img1 + timestep!
//     * SAM2 (Interactive Prompt Matting): binds point_coords + point_labels + optional boxes from AviUtl2 anchors!
//     * LaMa (Inpainting): binds image + mask dual input tensors!
// - Graceful AVX2/F16C SIMD fallback when D3D12/DML GPU-allocation interop isn't available (e.g. WARP / CPU ORT).

enum class ModelArchetype : uint32_t {
    SingleImage     = 0,
    RvmRecurrent    = 1,
    RifeFrameInterp = 2,
    Sam2Prompt      = 3,
    LamaInpaint     = 4,
    GenericMultiIo  = 5,
};

enum class TensorRole : uint32_t {
    Unknown = 0,
    PrimaryImage,
    SecondaryImage,
    MaskInput,
    RecurrentIn0,
    RecurrentIn1,
    RecurrentIn2,
    RecurrentIn3,
    DownsampleRatio,
    Timestep,
    PointCoords,
    PointLabels,
    BoxPrompt,
    PrimaryOutput,
    AlphaMatteOutput,
    RecurrentOut0,
    RecurrentOut1,
    RecurrentOut2,
    RecurrentOut3,
};

struct OrtTensorDesc {
    std::string          name;
    std::vector<int64_t> dims;
    int                  elem_type = 1; // 1=FP32, 10=FP16, 7=INT64, 6=INT32
    TensorRole           role      = TensorRole::Unknown;
};

struct OrtCapabilities {
    bool     has_directml         = false;
    bool     has_d3d12            = false;
    bool     has_ort              = false;
    bool     has_dml_ep           = false;
    bool     has_zerocopy_interop = false;
    bool     has_avx2_f16c        = false;
    uint32_t ort_api_version      = 0;
    uint32_t cached_sessions      = 0;
};

struct OrtModelSpec {
    uint32_t       in_channels      = 3;
    uint32_t       in_height        = 0;
    uint32_t       in_width         = 0;
    bool           in_is_fp16       = false;
    bool           dynamic_height   = false;
    bool           dynamic_width    = false;
    uint32_t       out_channels     = 1;
    uint32_t       out_height       = 0;
    uint32_t       out_width        = 0;
    bool           out_is_fp16      = false;
    uint32_t       input_count      = 1;
    uint32_t       output_count     = 1;
    ModelArchetype archetype        = ModelArchetype::SingleImage;
    bool           has_secondary_in = false; // RIFE img1 or LaMa mask
    bool           secondary_is_mask = false;
    bool           secondary_is_fp16 = false;
    uint32_t       secondary_ch     = 0;
    bool           has_recurrent    = false;
    bool           has_prompts      = false;
    bool           has_timestep     = false;
    bool           using_zerocopy   = false;
};

struct OrtInteropSurfaceView {
    ID3D11Texture2D*           d3d11_tex     = nullptr;
    ID3D11ShaderResourceView*  d3d11_srv     = nullptr;
    ID3D11UnorderedAccessView* d3d11_uav     = nullptr;
    IDXGIKeyedMutex*           keyed_mutex   = nullptr;
    uint32_t                   packed_tex_w  = 0;
    uint32_t                   packed_tex_h  = 0;
    uint32_t                   elem_count    = 0;
    bool                       is_fp16       = false;
};

struct OrtOwnerKey {
    int64_t  effect    = 0;
    int64_t  object    = 0;
    int32_t  scene     = 0;
    uint32_t reference = 0;
    bool operator==(const OrtOwnerKey&) const = default;
};

struct OrtRunExtras {
    int         frame               = 0;
    OrtOwnerKey owner{};
    bool        prefer_matte_output = false; // For RVM (selects 'pha' over 'fgr')
    bool        reset_recurrent     = false;
    float       downsample_ratio    = 0.25f;
    float       timestep            = 0.50f;
    bool        use_prompt          = false;
    float       prompt_x            = 0.50f; // Normalized [0..1]
    float       prompt_y            = 0.50f;
    float       prompt_label        = 1.00f;
    float       prompt_box_w        = 0.00f;
    float       prompt_box_h        = 0.00f;
    float       scene_luma_sig      = -1.0f; // Optional scene cut signature
};

struct OrtGpuRunResult {
    OrtInteropSurfaceView output_view{};
    uint32_t out_c         = 1;
    uint32_t out_h         = 0;
    uint32_t out_w         = 0;
    bool     out_is_fp16   = false;
    bool     used_zerocopy = false;
    bool     recurrent_carried = false;
    ModelArchetype archetype = ModelArchetype::SingleImage;
};

// Temporal EMA 2nd/98th percentile tracker (eliminates per-frame min-max depth pumping;
// keeps prev_ema so same-frame redraws are idempotent and never double-update EMA!)
struct TemporalRangeTracker {
    OrtOwnerKey owner{};
    uint32_t    last_w       = 0;
    uint32_t    last_h       = 0;
    uint64_t    last_tick    = 0;
    float       prev_ema_low = 0.0f;
    float       prev_ema_high = 1.0f;
    bool        has_prev     = false;
    float       ema_low      = 0.0f;
    float       ema_high     = 1.0f;
    int         last_frame   = -1000000;
    bool        valid        = false;

    void reset() noexcept {
        owner         = {};
        last_w        = 0;
        last_h        = 0;
        last_tick     = 0;
        prev_ema_low  = 0.0f;
        prev_ema_high = 1.0f;
        has_prev      = false;
        ema_low       = 0.0f;
        ema_high      = 1.0f;
        last_frame    = -1000000;
        valid         = false;
    }

    void update(int frame, uint32_t w, uint32_t h, float p02, float p98, float alpha, bool force_reset = false) noexcept {
        if (!std::isfinite(p02) || !std::isfinite(p98)) return;
        if (p98 - p02 < 1e-4f) p98 = p02 + 1e-4f;
        const bool dim_ok = (last_w == w && last_h == h);
        const float a = std::clamp(alpha, 0.02f, 1.0f);
        if (valid && !force_reset && dim_ok && frame == last_frame) {
            // Same-frame redraw: recompute from pre-frame EMA without advancing prev_ema
            ema_low  = has_prev ? (prev_ema_low  + (p02 - prev_ema_low)  * a) : p02;
            ema_high = has_prev ? (prev_ema_high + (p98 - prev_ema_high) * a) : p98;
            return;
        }
        if (valid && !force_reset && dim_ok && frame == last_frame + 1) {
            prev_ema_low  = ema_low;
            prev_ema_high = ema_high;
            has_prev      = true;
            ema_low       = prev_ema_low  + (p02 - prev_ema_low)  * a;
            ema_high      = prev_ema_high + (p98 - prev_ema_high) * a;
            last_frame    = frame;
            return;
        }
        prev_ema_low  = 0.0f;
        prev_ema_high = 1.0f;
        has_prev      = false;
        ema_low       = p02;
        ema_high      = p98;
        last_frame    = frame;
        last_w        = w;
        last_h        = h;
        valid         = true;
    }
};

enum class OrtEpKind : uint8_t {
    Cpu  = 0,
    Dml  = 1,
    Dml1 = 2,
};

class DmlOrtEngine {
public:
    static constexpr size_t   kMaxCachedSessions  = 4;
    static constexpr size_t   kMaxRecurrentSlots  = 8;
    static constexpr uint32_t kPackedTexWidth     = 1024u; // 1024 * 4B = 4096B (exact 256B D3D12 row pitch multiple)
    static constexpr uint32_t kCmdAllocSlots      = 3u;

    // Opaque ONNX Runtime C-API forward declarations (public for namespace-scope ABI
    // static_asserts and helper structs under strict Clang access checking — X03).
    struct OrtApiTable;
    struct OrtApiBase;
    struct OrtDmlApi;
    struct OrtEnv;
    struct OrtStatus;
    struct OrtMemoryInfo;
    struct OrtSession;
    struct OrtSessionOptions;
    struct OrtRunOptions;
    struct OrtTypeInfo;
    struct OrtTensorTypeAndShapeInfo;
    struct OrtValue;
    struct OrtAllocator;
    struct OrtIoBinding;

    DmlOrtEngine() = default;
    ~DmlOrtEngine() = default; // shutdown() MUST be called explicitly from UninitializePlugin()!

    DmlOrtEngine(const DmlOrtEngine&) = delete;
    DmlOrtEngine& operator=(const DmlOrtEngine&) = delete;

    // Pure deterministic multi-IO signature classifier (used for real ONNX sessions AND unit tests!)
    static ModelArchetype classify_io_signature(
        std::vector<OrtTensorDesc>& inputs,
        std::vector<OrtTensorDesc>& outputs) noexcept;

    void probe_runtime();

    OrtCapabilities capabilities();

    bool prepare_model(
        const std::wstring& model_path,
        ID3D11Device* d3d_dev,
        uint32_t canvas_w,
        uint32_t canvas_h,
        bool allow_tiling,
        uint32_t tile_size,
        OrtModelSpec& out_spec);

    // Zero-Copy D3D11<->D3D12 shared tensor input surface acquisition (slot 0 = primary, slot 1 = secondary/mask)
    bool acquire_interop_input(
        ID3D11Device* d3d_dev,
        uint32_t slot_idx,
        uint32_t elem_count,
        bool is_fp16,
        OrtInteropSurfaceView& out_view);

    // Execute ONNX model 100% on GPU via D3D11<->D3D12 Shared NT-Handle + CreateGPUAllocationFromD3DResource + OrtIoBinding!
    bool run_model_gpu_zerocopy(
        ID3D11Device* d3d_dev,
        ID3D11DeviceContext* d3d_ctx,
        const std::wstring& model_path,
        uint32_t in_c,
        uint32_t in_h,
        uint32_t in_w,
        bool has_secondary_in,
        uint32_t sec_c,
        const OrtRunExtras& extras,
        OrtGpuRunResult& out_res);

    // SIMD AVX2/F16C-accelerated fallback execution path when D3D12/DML zero-copy interop isn't available.
    // Accepts raw packed bytes (either FP16 uint16_t array or FP32 float array matching spec.in_is_fp16)
    // and produces raw packed bytes matching out_is_fp16 + robust EMA-stabilized range!
    bool run_model_cpu_fallback(
        const std::wstring& model_path,
        ID3D11Device* d3d_dev,
        const void* primary_in_bytes,
        size_t primary_in_byte_size,
        bool primary_in_fp16,
        uint32_t in_c,
        uint32_t in_h,
        uint32_t in_w,
        const void* secondary_in_bytes,
        size_t secondary_in_byte_size,
        bool secondary_in_fp16,
        uint32_t sec_c,
        const OrtRunExtras& extras,
        std::vector<uint8_t>& out_packed_bytes,
        uint32_t& out_c,
        uint32_t& out_h,
        uint32_t& out_w,
        bool& out_is_fp16,
        float& out_p02,
        float& out_p98);

    // Release transient D3D12 interop buffers & cached sessions under PerfOpt VRAM eviction pressure
    uint64_t evict_transient_resources(bool hard_evict);

    void clear_sessions();
    void shutdown();

    uint64_t  interop_vram_bytes() const;
    bool      last_run_was_zerocopy() const noexcept { return m_last_run_zerocopy.load(std::memory_order_relaxed); }
    OrtEpKind last_active_ep() const noexcept { return static_cast<OrtEpKind>(m_last_active_ep.load(std::memory_order_relaxed)); }

private:
    struct SharedInteropChannel {
        Microsoft::WRL::ComPtr<ID3D11Texture2D>           d3d11_tex;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>  d3d11_srv;
        Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> d3d11_uav;
        Microsoft::WRL::ComPtr<IDXGIKeyedMutex>           keyed_mutex;

        Microsoft::WRL::ComPtr<ID3D12Resource>            d3d12_shared_tex;
        Microsoft::WRL::ComPtr<ID3D12Resource>            d3d12_dml_buf;
        D3D12_RESOURCE_STATES                             dml_buf_state = D3D12_RESOURCE_STATE_COMMON;
        void*                                             dml_gpu_alloc = nullptr;

        uint32_t packed_tex_w = 0;
        uint32_t packed_tex_h = 0;
        uint32_t elem_cap     = 0;
        uint64_t buf_bytes    = 0;
        bool     is_fp16      = false;
    };

    struct RecurrentBundle {
        // GPU-resident OrtValues (for zero-copy DML path)
        std::array<OrtValue*, 4>            gpu_states{};
        // Host fallback buffers + shapes (for CPU/staging fallback path)
        std::array<std::vector<uint8_t>, 4> host_bytes{};
        std::array<std::vector<int64_t>, 4> host_shapes{};
        std::array<int, 4>                  host_dtypes{ 1, 1, 1, 1 };
        bool                                has_gpu  = false;
        bool                                has_host = false;
    };

    struct RecurrentSlot {
        OrtOwnerKey     owner{};
        int             last_frame      = -1000000;
        uint32_t        last_w          = 0;
        uint32_t        last_h          = 0;
        float           last_scene_luma = -1.0f;
        uint64_t        last_tick       = 0;
        bool            valid           = false;

        // prev_state: input recurrent state that produced last_frame (used for same-frame redraws)
        // curr_state: output recurrent state produced by last_frame (used for last_frame + 1)
        RecurrentBundle prev_state;
        RecurrentBundle curr_state;
    };

    struct CachedSession {
        std::wstring key_path;
        std::wstring resolved_path;
        uint64_t     file_mtime   = 0;
        uint64_t     file_size    = 0;
        int          device_id    = 0;
        OrtEpKind    requested_ep = OrtEpKind::Cpu;
        OrtEpKind    actual_ep    = OrtEpKind::Cpu;
        bool         using_dml    = false;
        bool         using_dml1   = false;
        bool         prefer_fp16  = true;
        uint64_t     last_tick    = 0;

        OrtSession*    session       = nullptr;
        OrtAllocator*  dml_allocator = nullptr;

        std::vector<OrtTensorDesc> inputs;
        std::vector<OrtTensorDesc> outputs;
        ModelArchetype archetype = ModelArchetype::SingleImage;

        int primary_in_idx   = 0;
        int secondary_in_idx = -1;
        int primary_out_idx  = 0;
        int matte_out_idx    = -1;

        // Cached observed output ratio for dynamic-shape models (enables zero-alloc BindOutput pre-binding on frame 1+!)
        uint32_t cached_in_w  = 0;
        uint32_t cached_in_h  = 0;
        uint32_t cached_out_c = 0;
        uint32_t cached_out_w = 0;
        uint32_t cached_out_h = 0;

        std::array<RecurrentSlot, kMaxRecurrentSlots>        recurrent_slots{};
        std::array<TemporalRangeTracker, kMaxRecurrentSlots> range_slots{};
        std::vector<OrtValue*>                               inflight_orphans;
    };

    void probe_runtime_locked();
    int  resolve_dml_adapter_locked(ID3D11Device* d3d_dev, Microsoft::WRL::ComPtr<IDXGIAdapter1>& out_adapter, bool& out_is_software);
    bool ensure_d3d12_bridge_locked(ID3D11Device* d3d_dev);
    bool wait_fence_locked(uint64_t target_val);
    bool drain_d3d12_queue_locked();
    void release_interop_channel_locked(SharedInteropChannel& ch);
    bool ensure_interop_channel_locked(ID3D11Device* d3d_dev, SharedInteropChannel& ch, uint32_t elem_count, bool is_fp16);
    void release_d3d12_bridge_locked();

    CachedSession*        get_or_create_session_locked(const std::wstring& model_path, ID3D11Device* d3d_dev, bool prefer_dml1);
    void                  release_recurrent_bundle_locked(RecurrentBundle& b);
    void                  clear_recurrent_slot_locked(RecurrentSlot& rs);
    RecurrentSlot&        find_recurrent_slot_locked(CachedSession& cs, const OrtOwnerKey& owner);
    TemporalRangeTracker& find_range_slot_locked(CachedSession& cs, const OrtOwnerKey& owner);
    void                  release_session_locked(CachedSession& cs);
    void                  release_status_locked(OrtStatus* st);

    bool record_and_submit_d3d12_copy_locked(
        ID3D12Resource* src_res,
        D3D12_RESOURCE_STATES src_before,
        D3D12_RESOURCE_STATES src_after,
        ID3D12Resource* dst_res,
        D3D12_RESOURCE_STATES dst_before,
        D3D12_RESOURCE_STATES dst_after,
        bool tex_to_buf,
        uint32_t tex_w,
        uint32_t tex_h);

    mutable std::mutex m_mtx;
    bool               m_probed          = false;
    HMODULE            m_h_d3d12         = nullptr;
    HMODULE            m_h_directml      = nullptr;
    HMODULE            m_h_ort           = nullptr;
    HMODULE            m_h_dxgi          = nullptr;
    const OrtApiTable* m_api             = nullptr;
    const OrtDmlApi*   m_dml_api         = nullptr;
    uint32_t           m_api_version     = 0;
    OrtEnv*            m_env             = nullptr;
    OrtMemoryInfo*     m_cpu_mem_info    = nullptr;
    OrtMemoryInfo*     m_dml_mem_info    = nullptr;

    using FnAppendDml         = OrtStatus* (__stdcall*)(OrtSessionOptions*, int);
    using FnD3D12CreateDevice = HRESULT (WINAPI*)(IUnknown*, D3D_FEATURE_LEVEL, REFIID, void**);
    using FnDMLCreateDevice   = HRESULT (WINAPI*)(ID3D12Device*, DML_CREATE_DEVICE_FLAGS, REFIID, void**);

    FnAppendDml         m_fn_append_dml     = nullptr;
    FnD3D12CreateDevice m_fn_d3d12_create   = nullptr;
    FnDMLCreateDevice   m_fn_dml_create     = nullptr;

    // D3D11<->D3D12 Zero-Copy Interop Bridge (rebuilt automatically if host ID3D11Device changes)
    ID3D11Device*                                   m_d3d11_dev_tag = nullptr;
    bool                                            m_bridge_ready  = false;
    int                                             m_bridge_dev_id = 0;
    Microsoft::WRL::ComPtr<ID3D12Device>            m_d3d12_dev;
    Microsoft::WRL::ComPtr<ID3D12CommandQueue>      m_d3d12_queue;
    Microsoft::WRL::ComPtr<IDMLDevice>              m_dml_dev;
    Microsoft::WRL::ComPtr<ID3D12CommandAllocator>  m_cmd_allocs[kCmdAllocSlots];
    uint64_t                                        m_cmd_alloc_fences[kCmdAllocSlots] = {};
    uint32_t                                        m_cmd_alloc_idx = 0;
    Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> m_cmd_list;
    Microsoft::WRL::ComPtr<ID3D12Fence>             m_d3d12_fence;
    Microsoft::WRL::ComPtr<ID3D11Fence>             m_d3d11_fence;
    HANDLE                                          m_fence_event   = nullptr;
    uint64_t                                        m_fence_val     = 0;

    SharedInteropChannel                            m_in_ch[2];
    SharedInteropChannel                            m_out_ch;
    uint64_t                                        m_interop_vram_bytes = 0;

    std::vector<std::unique_ptr<CachedSession>>     m_sessions;
    uint64_t                                        m_tick = 0;
    std::atomic<bool>                               m_last_run_zerocopy{ false };
    std::atomic<uint32_t>                           m_last_active_ep{ 0 };
};

} // namespace sai

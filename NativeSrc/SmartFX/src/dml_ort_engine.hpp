#pragma once

#include "common_smartfx.hpp"

namespace sai {

// Dynamic Windows DirectML + ONNX Runtime GPU Execution Engine
// - NEVER in PE IAT: dynamically loads DirectML.dll and onnxruntime.dll via LoadLibraryExW!
// - Zero crashes when neither DLL is installed or no .onnx file is provided.
// - Resolves OrtGetApiBase() dynamically (ORT C API v17+, graceful fallback to v14+),
//   binds DirectML execution provider to the exact D3D11 GPU adapter ordinal,
//   caches OrtSessions by UTF-16 path + file timestamp + size (LRU bounded),
//   and supports both FP32 and FP16 NCHW vision models seamlessly!
struct OrtCapabilities {
    bool     has_directml     = false;
    bool     has_ort          = false;
    bool     has_dml_ep       = false;
    uint32_t ort_api_version  = 0;
    uint32_t cached_sessions  = 0;
};

struct OrtModelSpec {
    uint32_t in_channels  = 3;
    uint32_t in_height    = 0;
    uint32_t in_width     = 0;
    bool     in_is_fp16   = false;
    uint32_t out_channels = 1;
    uint32_t out_height   = 0;
    uint32_t out_width    = 0;
    bool     out_is_fp16  = false;
};

class DmlOrtEngine {
public:
    static constexpr size_t kMaxCachedSessions = 4;

    DmlOrtEngine() = default;
    ~DmlOrtEngine() = default; // shutdown() MUST be called explicitly from UninitializePlugin()!

    DmlOrtEngine(const DmlOrtEngine&) = delete;
    DmlOrtEngine& operator=(const DmlOrtEngine&) = delete;

    // Lazy thread-safe probe of DirectML.dll & onnxruntime.dll (never throws, never crashes)
    void probe_runtime();

    OrtCapabilities capabilities();

    bool prepare_model(
        const std::wstring& model_path,
        ID3D11Device* d3d_dev,
        uint32_t canvas_w,
        uint32_t canvas_h,
        OrtModelSpec& out_spec);

    // Execute cached ONNX model on NCHW FP32 input tensor [1, C_in, H_in, W_in].
    // Automatically handles FP16 model inputs/outputs and outputs normalized FP32 NCHW + min/max range.
    bool run_model_nchw(
        const std::wstring& model_path,
        ID3D11Device* d3d_dev,
        const float* input_nchw_fp32,
        uint32_t in_c,
        uint32_t in_h,
        uint32_t in_w,
        std::vector<float>& out_nchw_fp32,
        uint32_t& out_c,
        uint32_t& out_h,
        uint32_t& out_w,
        float& out_min_val,
        float& out_max_val);

    void clear_sessions();

    // Full deterministic teardown of all OrtSessions, OrtEnv, and dynamically loaded DLL handles
    // (Strictly called from UninitializePlugin(), NEVER from DllMain!)
    void shutdown();

private:
    struct OrtApiTable;
    struct OrtApiBase;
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

    struct CachedSession {
        std::wstring key_path;
        uint64_t     file_mtime = 0;
        uint64_t     file_size  = 0;
        int          device_id  = 0;
        uint64_t     last_tick  = 0;

        OrtSession*  session      = nullptr;
        std::string  input_name;
        std::string  output_name;
        int64_t      in_dims[4]   = { 1, 3, -1, -1 };
        int64_t      out_dims[4]  = { 1, 1, -1, -1 };
        size_t       in_rank      = 4;
        size_t       out_rank     = 4;
        int          in_elem_type = 1;
        int          out_elem_type = 1;
        bool         using_dml    = false;
    };

    void probe_runtime_locked();
    int  resolve_dml_adapter_ordinal_locked(ID3D11Device* d3d_dev);
    CachedSession* get_or_create_session_locked(const std::wstring& model_path, int device_id);
    void release_session_locked(CachedSession& cs);
    void release_status_locked(OrtStatus* st);

    mutable std::mutex m_mtx;
    bool               m_probed          = false;
    HMODULE            m_h_directml      = nullptr;
    HMODULE            m_h_ort           = nullptr;
    HMODULE            m_h_dxgi          = nullptr;
    const OrtApiTable* m_api             = nullptr;
    uint32_t           m_api_version     = 0;
    OrtEnv*            m_env             = nullptr;
    OrtMemoryInfo*     m_cpu_mem_info    = nullptr;

    using FnAppendDml = OrtStatus* (__stdcall*)(OrtSessionOptions*, int);
    FnAppendDml        m_fn_append_dml   = nullptr;

    std::vector<std::unique_ptr<CachedSession>> m_sessions;
    uint64_t           m_tick            = 0;
};

}

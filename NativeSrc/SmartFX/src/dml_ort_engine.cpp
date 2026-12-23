#include "dml_ort_engine.hpp"

namespace sai {

namespace {

enum OrtErrorCode : int {
    ORT_OK = 0,
};

enum OrtLoggingLevel : int {
    ORT_LOGGING_LEVEL_WARNING = 2,
    ORT_LOGGING_LEVEL_ERROR   = 3,
};

enum OrtGraphOptLevel : int {
    ORT_ENABLE_ALL = 99,
};

enum OrtExecMode : int {
    ORT_SEQUENTIAL = 0,
};

enum OrtAllocatorType : int {
    OrtArenaAllocator = 1,
};

enum OrtMemType : int {
    OrtMemTypeDefault = 0,
};

enum OrtTensorElementDataType : int {
    ONNX_TENSOR_ELEMENT_DATA_TYPE_UNDEFINED = 0,
    ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT     = 1,
    ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16   = 10,
};

// IEEE-754 FP32 <-> FP16 helpers for ONNX FP16 models
uint16_t fp32_to_fp16(float f) noexcept {
    uint32_t x = 0;
    std::memcpy(&x, &f, sizeof(x));
    uint32_t sign = (x >> 16) & 0x8000u;
    uint32_t exp  = (x >> 23) & 0xFFu;
    uint32_t mant = x & 0x7FFFFFu;
    if (exp == 0xFFu) return static_cast<uint16_t>(sign | 0x7C00u | (mant ? 0x0200u : 0u));
    int new_exp = static_cast<int>(exp) - 127 + 15;
    if (new_exp >= 31) return static_cast<uint16_t>(sign | 0x7BFFu);
    if (new_exp <= 0) {
        if (new_exp < -10) return static_cast<uint16_t>(sign);
        mant |= 0x800000u;
        uint32_t shift = static_cast<uint32_t>(14 - new_exp);
        return static_cast<uint16_t>(sign | (mant >> shift));
    }
    return static_cast<uint16_t>(sign | (static_cast<uint32_t>(new_exp) << 10) | (mant >> 13));
}

float fp16_to_fp32(uint16_t h) noexcept {
    uint32_t sign = static_cast<uint32_t>(h & 0x8000u) << 16;
    uint32_t exp  = (h >> 10) & 0x1Fu;
    uint32_t mant = h & 0x03FFu;
    uint32_t out  = 0;
    if (exp == 0) {
        if (mant == 0) {
            out = sign;
        } else {
            exp = 127 - 14;
            while ((mant & 0x0400u) == 0) {
                mant <<= 1;
                --exp;
            }
            mant &= 0x03FFu;
            out = sign | (exp << 23) | (mant << 13);
        }
    } else if (exp == 31) {
        out = sign | 0x7F800000u | (mant << 13);
    } else {
        out = sign | ((exp + 127 - 15) << 23) | (mant << 13);
    }
    float f = 0.0f;
    std::memcpy(&f, &out, sizeof(f));
    return f;
}

bool query_file_stamp(const std::wstring& path, uint64_t& mtime, uint64_t& fsize) noexcept {
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad)) {
        return false;
    }
    if ((fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        return false;
    }
    mtime = (static_cast<uint64_t>(fad.ftLastWriteTime.dwHighDateTime) << 32) |
            static_cast<uint64_t>(fad.ftLastWriteTime.dwLowDateTime);
    fsize = (static_cast<uint64_t>(fad.nFileSizeHigh) << 32) |
            static_cast<uint64_t>(fad.nFileSizeLow);
    return fsize > 0;
}

std::wstring get_module_dir(HMODULE hmod) {
    if (!hmod) return {};
    wchar_t buf[MAX_PATH] = {};
    DWORD len = GetModuleFileNameW(hmod, buf, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) return {};
    std::wstring s(buf, len);
    size_t pos = s.find_last_of(L"\\/");
    if (pos == std::wstring::npos) return {};
    return s.substr(0, pos + 1);
}

}

// Exact ABI-verified prefix of ONNX Runtime C API v1..v17+ (slots 0..101).
// Verified directly against microsoft/onnxruntime v1.17.1 onnxruntime_c_api.h!
struct DmlOrtEngine::OrtApiBase {
    const DmlOrtEngine::OrtApiTable* (__stdcall* GetApi)(uint32_t version);
    const char* (__stdcall* GetVersionString)();
};

struct DmlOrtEngine::OrtApiTable {
    using StatusFn = OrtStatus* (__stdcall*)();
    using VoidFn   = void (__stdcall*)();

     OrtStatus* (__stdcall* CreateStatus)(int code, const char* msg);
     int        (__stdcall* GetErrorCode)(const OrtStatus* status);
     const char*(__stdcall* GetErrorMessage)(const OrtStatus* status);
     OrtStatus* (__stdcall* CreateEnv)(int log_severity, const char* logid, OrtEnv** out);
     void*      CreateEnvWithCustomLogger;
     void*      EnableTelemetryEvents;
     void*      DisableTelemetryEvents;
     OrtStatus* (__stdcall* CreateSession)(const OrtEnv* env, const wchar_t* model_path,
                                                   const OrtSessionOptions* options, OrtSession** out);
     void*      CreateSessionFromArray;
     OrtStatus* (__stdcall* Run)(OrtSession* session, const OrtRunOptions* run_options,
                                         const char* const* input_names, const OrtValue* const* inputs, size_t input_len,
                                         const char* const* output_names, size_t output_len, OrtValue** outputs);
     OrtStatus* (__stdcall* CreateSessionOptions)(OrtSessionOptions** options);
     void*      SetOptimizedModelFilePath;
     void*      CloneSessionOptions;
     OrtStatus* (__stdcall* SetSessionExecutionMode)(OrtSessionOptions* options, int execution_mode);
     void*      EnableProfiling;
     void*      DisableProfiling;
     void*      EnableMemPattern;
     OrtStatus* (__stdcall* DisableMemPattern)(OrtSessionOptions* options);
     void*      EnableCpuMemArena;
     void*      DisableCpuMemArena;
     void*      SetSessionLogId;
     void*      SetSessionLogVerbosityLevel;
     void*      SetSessionLogSeverityLevel;
     OrtStatus* (__stdcall* SetSessionGraphOptimizationLevel)(OrtSessionOptions* options, int graph_opt_level);
     void*      SetIntraOpNumThreads;
     void*      SetInterOpNumThreads;
     void*      CreateCustomOpDomain;
     void*      CustomOpDomain_Add;
     void*      AddCustomOpDomain;
     void*      RegisterCustomOpsLibrary;
     OrtStatus* (__stdcall* SessionGetInputCount)(const OrtSession* session, size_t* out);
     OrtStatus* (__stdcall* SessionGetOutputCount)(const OrtSession* session, size_t* out);
     void*      SessionGetOverridableInitializerCount;
     OrtStatus* (__stdcall* SessionGetInputTypeInfo)(const OrtSession* session, size_t index, OrtTypeInfo** type_info);
     OrtStatus* (__stdcall* SessionGetOutputTypeInfo)(const OrtSession* session, size_t index, OrtTypeInfo** type_info);
     void*      SessionGetOverridableInitializerTypeInfo;
     OrtStatus* (__stdcall* SessionGetInputName)(const OrtSession* session, size_t index, OrtAllocator* allocator, char** value);
     OrtStatus* (__stdcall* SessionGetOutputName)(const OrtSession* session, size_t index, OrtAllocator* allocator, char** value);
     void*      SessionGetOverridableInitializerName;
     void*      CreateRunOptions;
     void*      RunOptionsSetRunLogVerbosityLevel;
     void*      RunOptionsSetRunLogSeverityLevel;
     void*      RunOptionsSetRunTag;
     void*      RunOptionsGetRunLogVerbosityLevel;
     void*      RunOptionsGetRunLogSeverityLevel;
     void*      RunOptionsGetRunTag;
     void*      RunOptionsSetTerminate;
     void*      RunOptionsUnsetTerminate;
     void*      CreateTensorAsOrtValue;
     OrtStatus* (__stdcall* CreateTensorWithDataAsOrtValue)(const OrtMemoryInfo* info, void* p_data, size_t p_data_len,
                                                                    const int64_t* shape, size_t shape_len, int type, OrtValue** out);
     void*      IsTensor;
     OrtStatus* (__stdcall* GetTensorMutableData)(OrtValue* value, void** out);
     void*      FillStringTensor;
     void*      GetStringTensorDataLength;
     void*      GetStringTensorContent;
     OrtStatus* (__stdcall* CastTypeInfoToTensorInfo)(const OrtTypeInfo* type_info, const OrtTensorTypeAndShapeInfo** out);
     void*      GetOnnxTypeFromTypeInfo;
     void*      CreateTensorTypeAndShapeInfo;
     void*      SetTensorElementType;
     void*      SetDimensions;
     OrtStatus* (__stdcall* GetTensorElementType)(const OrtTensorTypeAndShapeInfo* info, int* out);
     OrtStatus* (__stdcall* GetDimensionsCount)(const OrtTensorTypeAndShapeInfo* info, size_t* out);
     OrtStatus* (__stdcall* GetDimensions)(const OrtTensorTypeAndShapeInfo* info, int64_t* dim_values, size_t dim_values_length);
     void*      GetSymbolicDimensions;
     OrtStatus* (__stdcall* GetTensorShapeElementCount)(const OrtTensorTypeAndShapeInfo* info, size_t* out);
     OrtStatus* (__stdcall* GetTensorTypeAndShape)(const OrtValue* value, OrtTensorTypeAndShapeInfo** out);
     void*      GetTypeInfo;
     void*      GetValueType;
     void*      CreateMemoryInfo;
     OrtStatus* (__stdcall* CreateCpuMemoryInfo)(int type, int mem_type, OrtMemoryInfo** out);
     void*      CompareMemoryInfo;
     void*      MemoryInfoGetName;
     void*      MemoryInfoGetId;
     void*      MemoryInfoGetMemType;
     void*      MemoryInfoGetType;
     void*      AllocatorAlloc;
     OrtStatus* (__stdcall* AllocatorFree)(OrtAllocator* ort_allocator, void* p);
     void*      AllocatorGetInfo;
     OrtStatus* (__stdcall* GetAllocatorWithDefaultOptions)(OrtAllocator** out);
     void*      AddFreeDimensionOverride;
     void*      GetValue;
     void*      GetValueCount;
     void*      CreateValue;
     void*      CreateOpaqueValue;
     void*      GetOpaqueValue;
     void*      KernelInfoGetAttribute_float;
     void*      KernelInfoGetAttribute_int64;
     void*      KernelInfoGetAttribute_string;
     void*      KernelContext_GetInputCount;
     void*      KernelContext_GetOutputCount;
     void*      KernelContext_GetInput;
     void*      KernelContext_GetOutput;
     void       (__stdcall* ReleaseEnv)(OrtEnv* input);
     void       (__stdcall* ReleaseStatus)(OrtStatus* input);
     void       (__stdcall* ReleaseMemoryInfo)(OrtMemoryInfo* input);
     void       (__stdcall* ReleaseSession)(OrtSession* input);
     void       (__stdcall* ReleaseValue)(OrtValue* input);
     void       (__stdcall* ReleaseRunOptions)(OrtRunOptions* input);
     void       (__stdcall* ReleaseTypeInfo)(OrtTypeInfo* input);
     void       (__stdcall* ReleaseTensorTypeAndShapeInfo)(OrtTensorTypeAndShapeInfo* input);
     void       (__stdcall* ReleaseSessionOptions)(OrtSessionOptions* input);
     void*      ReleaseCustomOpDomain;
};

static_assert(offsetof(DmlOrtEngine::OrtApiTable, ReleaseEnv) == 92u * sizeof(void*),
              "OrtApiTable ABI slot mismatch for ReleaseEnv!");
static_assert(offsetof(DmlOrtEngine::OrtApiTable, ReleaseSessionOptions) == 100u * sizeof(void*),
              "OrtApiTable ABI slot mismatch for ReleaseSessionOptions!");

void DmlOrtEngine::release_status_locked(OrtStatus* st) {
    if (st && m_api && m_api->ReleaseStatus) {
        m_api->ReleaseStatus(st);
    }
}

void DmlOrtEngine::probe_runtime_locked() {
    if (m_probed) return;
    m_probed = true;

    // 1. Dynamically probe DirectML.dll strictly from System32 (never in PE IAT!)
    m_h_directml = LoadLibraryExW(L"DirectML.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);

    std::wstring mod_dir = get_module_dir(g_dll_module);
    if (!mod_dir.empty()) {
        std::wstring local_ort = mod_dir + L"onnxruntime.dll";
        DWORD attrs = GetFileAttributesW(local_ort.c_str());
        if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0) {
            m_h_ort = LoadLibraryExW(local_ort.c_str(), nullptr,
                                     LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
        }
    }
    if (!m_h_ort) {
        m_h_ort = LoadLibraryExW(L"onnxruntime.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    }
    if (!m_h_ort) {
        return;
    }

    using FnOrtGetApiBase = const OrtApiBase* (__stdcall*)();
    auto fn_base = reinterpret_cast<FnOrtGetApiBase>(GetProcAddress(m_h_ort, "OrtGetApiBase"));
    if (!fn_base) {
        FreeLibrary(m_h_ort);
        m_h_ort = nullptr;
        return;
    }

    const OrtApiBase* base = fn_base();
    if (!base || !base->GetApi) {
        FreeLibrary(m_h_ort);
        m_h_ort = nullptr;
        return;
    }

    static constexpr uint32_t kTryVersions[] = { 17u, 16u, 15u, 14u };
    for (uint32_t v : kTryVersions) {
        const OrtApiTable* tbl = base->GetApi(v);
        if (tbl) {
            m_api = tbl;
            m_api_version = v;
            break;
        }
    }
    if (!m_api || !m_api->CreateEnv || !m_api->CreateSession || !m_api->Run || !m_api->ReleaseSession) {
        m_api = nullptr;
        m_api_version = 0;
        FreeLibrary(m_h_ort);
        m_h_ort = nullptr;
        return;
    }

    m_fn_append_dml = reinterpret_cast<FnAppendDml>(
        GetProcAddress(m_h_ort, "OrtSessionOptionsAppendExecutionProvider_DML"));

    OrtStatus* st = m_api->CreateEnv(ORT_LOGGING_LEVEL_ERROR, "SmartFX_AviUtl2", &m_env);
    if (st || !m_env) {
        release_status_locked(st);
        m_env = nullptr;
        m_api = nullptr;
        m_api_version = 0;
        m_fn_append_dml = nullptr;
        FreeLibrary(m_h_ort);
        m_h_ort = nullptr;
        return;
    }

    st = m_api->CreateCpuMemoryInfo(OrtArenaAllocator, OrtMemTypeDefault, &m_cpu_mem_info);
    if (st || !m_cpu_mem_info) {
        release_status_locked(st);
        m_api->ReleaseEnv(m_env);
        m_env = nullptr;
        m_api = nullptr;
        m_api_version = 0;
        m_fn_append_dml = nullptr;
        FreeLibrary(m_h_ort);
        m_h_ort = nullptr;
        return;
    }

    if (m_h_directml && m_fn_append_dml) {
        log_info(L"SmartFX: DirectML + ONNX Runtime GPU provider dynamically probed [READY]");
    } else {
        log_info(L"SmartFX: ONNX Runtime CPU provider dynamically probed (DirectML EP unavailable)");
    }
}

void DmlOrtEngine::probe_runtime() {
    std::lock_guard<std::mutex> lk(m_mtx);
    probe_runtime_locked();
}

OrtCapabilities DmlOrtEngine::capabilities() {
    std::lock_guard<std::mutex> lk(m_mtx);
    probe_runtime_locked();
    OrtCapabilities c{};
    c.has_directml    = (m_h_directml != nullptr);
    c.has_ort         = (m_api != nullptr && m_env != nullptr);
    c.has_dml_ep      = (c.has_directml && c.has_ort && m_fn_append_dml != nullptr);
    c.ort_api_version = m_api_version;
    c.cached_sessions = static_cast<uint32_t>(m_sessions.size());
    return c;
}

int DmlOrtEngine::resolve_dml_adapter_ordinal_locked(ID3D11Device* d3d_dev) {
    if (!d3d_dev) return 0;

    Microsoft::WRL::ComPtr<IDXGIDevice> dxgi_dev;
    if (FAILED(d3d_dev->QueryInterface(__uuidof(IDXGIDevice), reinterpret_cast<void**>(dxgi_dev.GetAddressOf()))) || !dxgi_dev) {
        return 0;
    }
    Microsoft::WRL::ComPtr<IDXGIAdapter> adapter;
    if (FAILED(dxgi_dev->GetAdapter(adapter.GetAddressOf())) || !adapter) {
        return 0;
    }
    DXGI_ADAPTER_DESC target_desc{};
    if (FAILED(adapter->GetDesc(&target_desc))) {
        return 0;
    }

    // Dynamically load dxgi.dll from System32 so dxgi.dll NEVER enters PE IAT!
    if (!m_h_dxgi) {
        m_h_dxgi = LoadLibraryExW(L"dxgi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    }
    if (!m_h_dxgi) return 0;

    using FnCreateDXGIFactory1 = HRESULT (WINAPI*)(REFIID, void**);
    auto fn_fac = reinterpret_cast<FnCreateDXGIFactory1>(GetProcAddress(m_h_dxgi, "CreateDXGIFactory1"));
    if (!fn_fac) return 0;

    Microsoft::WRL::ComPtr<IDXGIFactory1> factory;
    if (FAILED(fn_fac(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(factory.GetAddressOf()))) || !factory) {
        return 0;
    }

    for (UINT idx = 0; idx < 16u; ++idx) {
        Microsoft::WRL::ComPtr<IDXGIAdapter1> enum_adp;
        if (factory->EnumAdapters1(idx, enum_adp.GetAddressOf()) == DXGI_ERROR_NOT_FOUND) {
            break;
        }
        DXGI_ADAPTER_DESC1 d1{};
        if (enum_adp && SUCCEEDED(enum_adp->GetDesc1(&d1))) {
            if (d1.AdapterLuid.LowPart == target_desc.AdapterLuid.LowPart &&
                d1.AdapterLuid.HighPart == target_desc.AdapterLuid.HighPart) {
                return static_cast<int>(idx);
            }
        }
    }
    return 0;
}

void DmlOrtEngine::release_session_locked(CachedSession& cs) {
    if (cs.session && m_api && m_api->ReleaseSession) {
        m_api->ReleaseSession(cs.session);
        cs.session = nullptr;
    }
}

DmlOrtEngine::CachedSession* DmlOrtEngine::get_or_create_session_locked(const std::wstring& model_path, int device_id) {
    if (model_path.empty()) return nullptr;
    probe_runtime_locked();
    if (!m_api || !m_env) return nullptr;

    uint64_t mtime = 0;
    uint64_t fsize = 0;
    if (!query_file_stamp(model_path, mtime, fsize)) {
        return nullptr;
    }

    ++m_tick;
    for (auto& cs : m_sessions) {
        if (cs->key_path == model_path && cs->file_mtime == mtime &&
            cs->file_size == fsize && cs->device_id == device_id && cs->session) {
            cs->last_tick = m_tick;
            return cs.get();
        }
    }

    for (auto it = m_sessions.begin(); it != m_sessions.end(); ) {
        if ((*it)->key_path == model_path) {
            release_session_locked(**it);
            it = m_sessions.erase(it);
        } else {
            ++it;
        }
    }
    while (m_sessions.size() >= kMaxCachedSessions) {
        auto oldest = m_sessions.begin();
        for (auto it = m_sessions.begin(); it != m_sessions.end(); ++it) {
            if ((*it)->last_tick < (*oldest)->last_tick) {
                oldest = it;
            }
        }
        release_session_locked(**oldest);
        m_sessions.erase(oldest);
    }

    OrtSessionOptions* opts = nullptr;
    OrtStatus* st = m_api->CreateSessionOptions(&opts);
    if (st || !opts) {
        release_status_locked(st);
        return nullptr;
    }

    release_status_locked(m_api->SetSessionGraphOptimizationLevel(opts, ORT_ENABLE_ALL));
    release_status_locked(m_api->DisableMemPattern(opts));
    release_status_locked(m_api->SetSessionExecutionMode(opts, ORT_SEQUENTIAL));

    bool using_dml = false;
    if (m_h_directml && m_fn_append_dml) {
        OrtStatus* dml_st = m_fn_append_dml(opts, device_id);
        if (!dml_st) {
            using_dml = true;
        } else {
            release_status_locked(dml_st);
        }
    }

    OrtSession* sess = nullptr;
    st = m_api->CreateSession(m_env, model_path.c_str(), opts, &sess);
    m_api->ReleaseSessionOptions(opts);
    opts = nullptr;
    if (st || !sess) {
        release_status_locked(st);
        return nullptr;
    }

    size_t in_cnt = 0;
    size_t out_cnt = 0;
    st = m_api->SessionGetInputCount(sess, &in_cnt);
    if (st || in_cnt == 0) {
        release_status_locked(st);
        m_api->ReleaseSession(sess);
        return nullptr;
    }
    st = m_api->SessionGetOutputCount(sess, &out_cnt);
    if (st || out_cnt == 0) {
        release_status_locked(st);
        m_api->ReleaseSession(sess);
        return nullptr;
    }

    OrtAllocator* alloc = nullptr;
    st = m_api->GetAllocatorWithDefaultOptions(&alloc);
    if (st || !alloc) {
        release_status_locked(st);
        m_api->ReleaseSession(sess);
        return nullptr;
    }

    char* in_name_raw  = nullptr;
    char* out_name_raw = nullptr;
    st = m_api->SessionGetInputName(sess, 0, alloc, &in_name_raw);
    if (st || !in_name_raw) {
        release_status_locked(st);
        m_api->ReleaseSession(sess);
        return nullptr;
    }
    st = m_api->SessionGetOutputName(sess, 0, alloc, &out_name_raw);
    if (st || !out_name_raw) {
        release_status_locked(st);
        release_status_locked(m_api->AllocatorFree(alloc, in_name_raw));
        m_api->ReleaseSession(sess);
        return nullptr;
    }

    auto entry = std::make_unique<CachedSession>();
    entry->key_path    = model_path;
    entry->file_mtime  = mtime;
    entry->file_size   = fsize;
    entry->device_id   = device_id;
    entry->last_tick   = m_tick;
    entry->session     = sess;
    entry->input_name  = in_name_raw;
    entry->output_name = out_name_raw;
    entry->using_dml   = using_dml;

    release_status_locked(m_api->AllocatorFree(alloc, in_name_raw));
    release_status_locked(m_api->AllocatorFree(alloc, out_name_raw));

    auto read_type_info = [&](bool is_input) {
        OrtTypeInfo* ti = nullptr;
        OrtStatus* t_st = is_input
            ? m_api->SessionGetInputTypeInfo(sess, 0, &ti)
            : m_api->SessionGetOutputTypeInfo(sess, 0, &ti);
        if (!t_st && ti) {
            const OrtTensorTypeAndShapeInfo* tsi = nullptr;
            OrtStatus* c_st = m_api->CastTypeInfoToTensorInfo(ti, &tsi);
            if (!c_st && tsi) {
                int et = ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT;
                release_status_locked(m_api->GetTensorElementType(tsi, &et));
                size_t rank = 0;
                release_status_locked(m_api->GetDimensionsCount(tsi, &rank));
                std::vector<int64_t> dims(rank, -1);
                if (rank > 0) {
                    release_status_locked(m_api->GetDimensions(tsi, dims.data(), rank));
                }
                if (is_input) {
                    entry->in_elem_type = et;
                    entry->in_rank      = rank;
                    for (size_t i = 0; i < 4 && i < rank; ++i) entry->in_dims[i] = dims[i];
                } else {
                    entry->out_elem_type = et;
                    entry->out_rank      = rank;
                    for (size_t i = 0; i < 4 && i < rank; ++i) entry->out_dims[i] = dims[i];
                }
            }
            release_status_locked(c_st);
            m_api->ReleaseTypeInfo(ti);
        }
        release_status_locked(t_st);
    };

    read_type_info(true);
    read_type_info(false);

    if (entry->in_elem_type != ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT &&
        entry->in_elem_type != ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16) {
        release_session_locked(*entry);
        return nullptr;
    }

    CachedSession* raw = entry.get();
    m_sessions.push_back(std::move(entry));
    return raw;
}

bool DmlOrtEngine::prepare_model(
    const std::wstring& model_path,
    ID3D11Device* d3d_dev,
    uint32_t canvas_w,
    uint32_t canvas_h,
    OrtModelSpec& out_spec) {
    if (model_path.empty() || canvas_w == 0 || canvas_h == 0) return false;

    std::lock_guard<std::mutex> lk(m_mtx);
    int dev_id = resolve_dml_adapter_ordinal_locked(d3d_dev);
    CachedSession* cs = get_or_create_session_locked(model_path, dev_id);
    if (!cs) return false;

    uint32_t req_c = (cs->in_rank >= 4 && cs->in_dims[1] > 0 && cs->in_dims[1] <= 4)
        ? static_cast<uint32_t>(cs->in_dims[1]) : 3u;
    uint32_t req_h = (cs->in_rank >= 4 && cs->in_dims[2] > 0 && cs->in_dims[2] <= 4096)
        ? static_cast<uint32_t>(cs->in_dims[2]) : (std::min)(canvas_h, 512u);
    uint32_t req_w = (cs->in_rank >= 4 && cs->in_dims[3] > 0 && cs->in_dims[3] <= 4096)
        ? static_cast<uint32_t>(cs->in_dims[3]) : (std::min)(canvas_w, 512u);

    out_spec.in_channels  = req_c;
    out_spec.in_height    = (std::max)(req_h, 16u);
    out_spec.in_width     = (std::max)(req_w, 16u);
    out_spec.in_is_fp16   = (cs->in_elem_type == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16);
    out_spec.out_channels = (cs->out_rank >= 4 && cs->out_dims[1] > 0 && cs->out_dims[1] <= 4)
        ? static_cast<uint32_t>(cs->out_dims[1]) : 1u;
    out_spec.out_height   = out_spec.in_height;
    out_spec.out_width    = out_spec.in_width;
    out_spec.out_is_fp16  = (cs->out_elem_type == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16);
    return true;
}

bool DmlOrtEngine::run_model_nchw(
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
    float& out_max_val) {
    if (!input_nchw_fp32 || model_path.empty() || in_c == 0 || in_h == 0 || in_w == 0) return false;

    std::lock_guard<std::mutex> lk(m_mtx);
    int dev_id = resolve_dml_adapter_ordinal_locked(d3d_dev);
    CachedSession* cs = get_or_create_session_locked(model_path, dev_id);
    if (!cs || !cs->session || !m_api || !m_cpu_mem_info) return false;

    const int64_t shape[4] = { 1, static_cast<int64_t>(in_c), static_cast<int64_t>(in_h), static_cast<int64_t>(in_w) };
    const size_t elem_cnt = static_cast<size_t>(in_c) * static_cast<size_t>(in_h) * static_cast<size_t>(in_w);

    std::vector<uint16_t> fp16_in;
    OrtValue* in_tensor = nullptr;
    OrtStatus* st = nullptr;

    if (cs->in_elem_type == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16) {
        fp16_in.resize(elem_cnt);
        for (size_t i = 0; i < elem_cnt; ++i) {
            fp16_in[i] = fp32_to_fp16(input_nchw_fp32[i]);
        }
        st = m_api->CreateTensorWithDataAsOrtValue(
            m_cpu_mem_info, fp16_in.data(), fp16_in.size() * sizeof(uint16_t),
            shape, 4, ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16, &in_tensor);
    } else {
        st = m_api->CreateTensorWithDataAsOrtValue(
            m_cpu_mem_info, const_cast<float*>(input_nchw_fp32), elem_cnt * sizeof(float),
            shape, 4, ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT, &in_tensor);
    }

    if (st || !in_tensor) {
        release_status_locked(st);
        return false;
    }

    const char* in_names[1]  = { cs->input_name.c_str() };
    const char* out_names[1] = { cs->output_name.c_str() };
    OrtValue*   out_val      = nullptr;

    st = m_api->Run(cs->session, nullptr, in_names, &in_tensor, 1, out_names, 1, &out_val);
    m_api->ReleaseValue(in_tensor);
    in_tensor = nullptr;

    if (st || !out_val) {
        release_status_locked(st);
        if (out_val) m_api->ReleaseValue(out_val);
        return false;
    }

    OrtTensorTypeAndShapeInfo* out_info = nullptr;
    st = m_api->GetTensorTypeAndShape(out_val, &out_info);
    if (st || !out_info) {
        release_status_locked(st);
        m_api->ReleaseValue(out_val);
        return false;
    }

    int out_et = ONNX_TENSOR_ELEMENT_DATA_TYPE_UNDEFINED;
    size_t out_rank = 0;
    size_t total_out = 0;

    auto fail_out_info = [&]() -> bool {
        if (out_info) {
            m_api->ReleaseTensorTypeAndShapeInfo(out_info);
            out_info = nullptr;
        }
        m_api->ReleaseValue(out_val);
        return false;
    };

    if (OrtStatus* s = m_api->GetTensorElementType(out_info, &out_et)) {
        release_status_locked(s);
        return fail_out_info();
    }
    if (OrtStatus* s = m_api->GetDimensionsCount(out_info, &out_rank)) {
        release_status_locked(s);
        return fail_out_info();
    }
    if (OrtStatus* s = m_api->GetTensorShapeElementCount(out_info, &total_out)) {
        release_status_locked(s);
        return fail_out_info();
    }
    if (out_rank < 2 || out_rank > 4) {
        return fail_out_info();
    }

    std::vector<int64_t> odims(out_rank, 1);
    if (OrtStatus* s = m_api->GetDimensions(out_info, odims.data(), out_rank)) {
        release_status_locked(s);
        return fail_out_info();
    }
    m_api->ReleaseTensorTypeAndShapeInfo(out_info);
    out_info = nullptr;

    int64_t raw_c = 1;
    int64_t raw_h = 0;
    int64_t raw_w = 0;
    if (out_rank == 4) {
        raw_c = odims[1];
        raw_h = odims[2];
        raw_w = odims[3];
    } else if (out_rank == 3) {
        raw_c = 1;
        raw_h = odims[1];
        raw_w = odims[2];
    } else {
        raw_c = 1;
        raw_h = odims[0];
        raw_w = odims[1];
    }

    if (raw_c < 1 || raw_c > 4 || raw_h < 1 || raw_h > 8192 || raw_w < 1 || raw_w > 8192) {
        m_api->ReleaseValue(out_val);
        return false;
    }

    out_c = static_cast<uint32_t>(raw_c);
    out_h = static_cast<uint32_t>(raw_h);
    out_w = static_cast<uint32_t>(raw_w);

    constexpr uint64_t kMaxOutputFloats = 4ULL * 4096ULL * 4096ULL;
    const uint64_t expected64 = static_cast<uint64_t>(out_c) * static_cast<uint64_t>(out_h) * static_cast<uint64_t>(out_w);
    if (expected64 == 0ULL || expected64 > kMaxOutputFloats) {
        m_api->ReleaseValue(out_val);
        return false;
    }

    void* raw_out = nullptr;
    st = m_api->GetTensorMutableData(out_val, &raw_out);
    if (st || !raw_out || total_out == 0) {
        release_status_locked(st);
        m_api->ReleaseValue(out_val);
        return false;
    }

    const size_t expected = static_cast<size_t>(expected64);
    const size_t copy_n   = (std::min)(expected, total_out);
    out_nchw_fp32.assign(expected, 0.0f);

    float vmin = (std::numeric_limits<float>::max)();
    float vmax = -(std::numeric_limits<float>::max)();

    if (out_et == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT) {
        const auto* src_f = static_cast<const float*>(raw_out);
        for (size_t i = 0; i < copy_n; ++i) {
            float v = std::isfinite(src_f[i]) ? std::clamp(src_f[i], -65000.0f, 65000.0f) : 0.0f;
            out_nchw_fp32[i] = v;
            vmin = (std::min)(vmin, v);
            vmax = (std::max)(vmax, v);
        }
    } else if (out_et == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16) {
        const auto* src_h = static_cast<const uint16_t*>(raw_out);
        for (size_t i = 0; i < copy_n; ++i) {
            float v = fp16_to_fp32(src_h[i]);
            v = std::isfinite(v) ? std::clamp(v, -65000.0f, 65000.0f) : 0.0f;
            out_nchw_fp32[i] = v;
            vmin = (std::min)(vmin, v);
            vmax = (std::max)(vmax, v);
        }
    } else {
        m_api->ReleaseValue(out_val);
        return false;
    }

    m_api->ReleaseValue(out_val);
    out_min_val = (vmin <= vmax) ? vmin : 0.0f;
    out_max_val = (vmin <= vmax) ? vmax : 1.0f;
    return true;
}

void DmlOrtEngine::clear_sessions() {
    std::lock_guard<std::mutex> lk(m_mtx);
    for (auto& cs : m_sessions) {
        release_session_locked(*cs);
    }
    m_sessions.clear();
}

void DmlOrtEngine::shutdown() {
    std::lock_guard<std::mutex> lk(m_mtx);
    for (auto& cs : m_sessions) {
        release_session_locked(*cs);
    }
    m_sessions.clear();

    if (m_cpu_mem_info && m_api && m_api->ReleaseMemoryInfo) {
        m_api->ReleaseMemoryInfo(m_cpu_mem_info);
        m_cpu_mem_info = nullptr;
    }
    if (m_env && m_api && m_api->ReleaseEnv) {
        m_api->ReleaseEnv(m_env);
        m_env = nullptr;
    }
    m_api           = nullptr;
    m_api_version   = 0;
    m_fn_append_dml = nullptr;

    if (m_h_ort) {
        FreeLibrary(m_h_ort);
        m_h_ort = nullptr;
    }
    if (m_h_directml) {
        FreeLibrary(m_h_directml);
        m_h_directml = nullptr;
    }
    if (m_h_dxgi) {
        FreeLibrary(m_h_dxgi);
        m_h_dxgi = nullptr;
    }
    m_probed = false;
}

}

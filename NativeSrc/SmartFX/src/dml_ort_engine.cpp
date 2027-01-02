#include "dml_ort_engine.hpp"
#include "tensor_simd.hpp"

#include <cctype>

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
    OrtDeviceAllocator = 0,
    OrtArenaAllocator  = 1,
};

enum OrtMemType : int {
    OrtMemTypeDefault = 0,
};

enum OrtTensorElementDataType : int {
    ONNX_TENSOR_ELEMENT_DATA_TYPE_UNDEFINED = 0,
    ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT     = 1,
    ONNX_TENSOR_ELEMENT_DATA_TYPE_UINT8     = 2,
    ONNX_TENSOR_ELEMENT_DATA_TYPE_INT8      = 3,
    ONNX_TENSOR_ELEMENT_DATA_TYPE_UINT16    = 4,
    ONNX_TENSOR_ELEMENT_DATA_TYPE_INT16     = 5,
    ONNX_TENSOR_ELEMENT_DATA_TYPE_INT32     = 6,
    ONNX_TENSOR_ELEMENT_DATA_TYPE_INT64     = 7,
    ONNX_TENSOR_ELEMENT_DATA_TYPE_BOOL      = 9,
    ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16   = 10,
};

size_t elem_size_bytes(int et) noexcept {
    switch (et) {
        case ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT:   return 4;
        case ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16: return 2;
        case ONNX_TENSOR_ELEMENT_DATA_TYPE_INT64:   return 8;
        case ONNX_TENSOR_ELEMENT_DATA_TYPE_INT32:   return 4;
        case ONNX_TENSOR_ELEMENT_DATA_TYPE_UINT16:
        case ONNX_TENSOR_ELEMENT_DATA_TYPE_INT16:   return 2;
        case ONNX_TENSOR_ELEMENT_DATA_TYPE_UINT8:
        case ONNX_TENSOR_ELEMENT_DATA_TYPE_INT8:
        case ONNX_TENSOR_ELEMENT_DATA_TYPE_BOOL:    return 1;
        default:                                    return 4;
    }
}

std::string to_lower_ascii(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    return out;
}

bool contains_ci(const std::string& hay_lower, const char* needle) noexcept {
    return hay_lower.find(needle) != std::string::npos;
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

uint64_t align_up_u64(uint64_t v, uint64_t align) noexcept {
    return (v + align - 1ULL) & ~(align - 1ULL);
}

// Fill a small scalar/prompt tensor buffer matching exact ONNX element type (FP32/FP16/INT32/INT64)
void write_typed_values(std::vector<uint8_t>& buf, int elem_type, const float* vals, size_t count) {
    if (elem_type == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16) {
        buf.resize(count * sizeof(uint16_t));
        convert_fp32_to_fp16_simd(vals, reinterpret_cast<uint16_t*>(buf.data()), count);
    } else if (elem_type == ONNX_TENSOR_ELEMENT_DATA_TYPE_INT64) {
        buf.resize(count * sizeof(int64_t));
        auto* dst = reinterpret_cast<int64_t*>(buf.data());
        for (size_t i = 0; i < count; ++i) dst[i] = static_cast<int64_t>(std::llround(vals[i]));
    } else if (elem_type == ONNX_TENSOR_ELEMENT_DATA_TYPE_INT32) {
        buf.resize(count * sizeof(int32_t));
        auto* dst = reinterpret_cast<int32_t*>(buf.data());
        for (size_t i = 0; i < count; ++i) dst[i] = static_cast<int32_t>(std::lround(vals[i]));
    } else {
        buf.resize(count * sizeof(float));
        std::memcpy(buf.data(), vals, count * sizeof(float));
    }
}

} // namespace

// Exact ABI-verified prefix of ONNX Runtime C API v14..v17+ (slots 0..203).
// Verified directly against upstream microsoft/onnxruntime v1.17.1 onnxruntime_c_api.h!
struct DmlOrtEngine::OrtApiBase {
    const DmlOrtEngine::OrtApiTable* (__stdcall* GetApi)(uint32_t version);
    const char* (__stdcall* GetVersionString)();
};

struct DmlOrtEngine::OrtDmlApi {
    OrtStatus* (__stdcall* SessionOptionsAppendExecutionProvider_DML)(OrtSessionOptions* options, int device_id);
    OrtStatus* (__stdcall* SessionOptionsAppendExecutionProvider_DML1)(OrtSessionOptions* options, IDMLDevice* dml_device, ID3D12CommandQueue* cmd_queue);
    OrtStatus* (__stdcall* CreateGPUAllocationFromD3DResource)(ID3D12Resource* d3d_resource, void** dml_resource);
    OrtStatus* (__stdcall* FreeGPUAllocation)(void* dml_resource);
    OrtStatus* (__stdcall* GetD3D12ResourceFromAllocation)(OrtAllocator* provider, void* dml_resource, ID3D12Resource** d3d_resource);
    OrtStatus* (__stdcall* SessionOptionsAppendExecutionProvider_DML2)(OrtSessionOptions* options, void* device_opts);
};

struct DmlOrtEngine::OrtApiTable {
    /*  0 */ OrtStatus* (__stdcall* CreateStatus)(int code, const char* msg);
    /*  1 */ int        (__stdcall* GetErrorCode)(const OrtStatus* status);
    /*  2 */ const char*(__stdcall* GetErrorMessage)(const OrtStatus* status);
    /*  3 */ OrtStatus* (__stdcall* CreateEnv)(int log_severity, const char* logid, OrtEnv** out);
    /*  4 */ void*      CreateEnvWithCustomLogger;
    /*  5 */ void*      EnableTelemetryEvents;
    /*  6 */ void*      DisableTelemetryEvents;
    /*  7 */ OrtStatus* (__stdcall* CreateSession)(const OrtEnv* env, const wchar_t* model_path,
                                                   const OrtSessionOptions* options, OrtSession** out);
    /*  8 */ void*      CreateSessionFromArray;
    /*  9 */ OrtStatus* (__stdcall* Run)(OrtSession* session, const OrtRunOptions* run_options,
                                         const char* const* input_names, const OrtValue* const* inputs, size_t input_len,
                                         const char* const* output_names, size_t output_len, OrtValue** outputs);
    /* 10 */ OrtStatus* (__stdcall* CreateSessionOptions)(OrtSessionOptions** options);
    /* 11 */ void*      SetOptimizedModelFilePath;
    /* 12 */ void*      CloneSessionOptions;
    /* 13 */ OrtStatus* (__stdcall* SetSessionExecutionMode)(OrtSessionOptions* options, int execution_mode);
    /* 14 */ void*      EnableProfiling;
    /* 15 */ void*      DisableProfiling;
    /* 16 */ void*      EnableMemPattern;
    /* 17 */ OrtStatus* (__stdcall* DisableMemPattern)(OrtSessionOptions* options);
    /* 18 */ void*      EnableCpuMemArena;
    /* 19 */ void*      DisableCpuMemArena;
    /* 20 */ void*      SetSessionLogId;
    /* 21 */ void*      SetSessionLogVerbosityLevel;
    /* 22 */ void*      SetSessionLogSeverityLevel;
    /* 23 */ OrtStatus* (__stdcall* SetSessionGraphOptimizationLevel)(OrtSessionOptions* options, int graph_opt_level);
    /* 24 */ void*      SetIntraOpNumThreads;
    /* 25 */ void*      SetInterOpNumThreads;
    /* 26 */ void*      CreateCustomOpDomain;
    /* 27 */ void*      CustomOpDomain_Add;
    /* 28 */ void*      AddCustomOpDomain;
    /* 29 */ void*      RegisterCustomOpsLibrary;
    /* 30 */ OrtStatus* (__stdcall* SessionGetInputCount)(const OrtSession* session, size_t* out);
    /* 31 */ OrtStatus* (__stdcall* SessionGetOutputCount)(const OrtSession* session, size_t* out);
    /* 32 */ void*      SessionGetOverridableInitializerCount;
    /* 33 */ OrtStatus* (__stdcall* SessionGetInputTypeInfo)(const OrtSession* session, size_t index, OrtTypeInfo** type_info);
    /* 34 */ OrtStatus* (__stdcall* SessionGetOutputTypeInfo)(const OrtSession* session, size_t index, OrtTypeInfo** type_info);
    /* 35 */ void*      SessionGetOverridableInitializerTypeInfo;
    /* 36 */ OrtStatus* (__stdcall* SessionGetInputName)(const OrtSession* session, size_t index, OrtAllocator* allocator, char** value);
    /* 37 */ OrtStatus* (__stdcall* SessionGetOutputName)(const OrtSession* session, size_t index, OrtAllocator* allocator, char** value);
    /* 38 */ void*      SessionGetOverridableInitializerName;
    /* 39 */ void*      CreateRunOptions;
    /* 40 */ void*      RunOptionsSetRunLogVerbosityLevel;
    /* 41 */ void*      RunOptionsSetRunLogSeverityLevel;
    /* 42 */ void*      RunOptionsSetRunTag;
    /* 43 */ void*      RunOptionsGetRunLogVerbosityLevel;
    /* 44 */ void*      RunOptionsGetRunLogSeverityLevel;
    /* 45 */ void*      RunOptionsGetRunTag;
    /* 46 */ void*      RunOptionsSetTerminate;
    /* 47 */ void*      RunOptionsUnsetTerminate;
    /* 48 */ void*      CreateTensorAsOrtValue;
    /* 49 */ OrtStatus* (__stdcall* CreateTensorWithDataAsOrtValue)(const OrtMemoryInfo* info, void* p_data, size_t p_data_len,
                                                                    const int64_t* shape, size_t shape_len, int type, OrtValue** out);
    /* 50 */ void*      IsTensor;
    /* 51 */ OrtStatus* (__stdcall* GetTensorMutableData)(OrtValue* value, void** out);
    /* 52 */ void*      FillStringTensor;
    /* 53 */ void*      GetStringTensorDataLength;
    /* 54 */ void*      GetStringTensorContent;
    /* 55 */ OrtStatus* (__stdcall* CastTypeInfoToTensorInfo)(const OrtTypeInfo* type_info, const OrtTensorTypeAndShapeInfo** out);
    /* 56 */ void*      GetOnnxTypeFromTypeInfo;
    /* 57 */ void*      CreateTensorTypeAndShapeInfo;
    /* 58 */ void*      SetTensorElementType;
    /* 59 */ void*      SetDimensions;
    /* 60 */ OrtStatus* (__stdcall* GetTensorElementType)(const OrtTensorTypeAndShapeInfo* info, int* out);
    /* 61 */ OrtStatus* (__stdcall* GetDimensionsCount)(const OrtTensorTypeAndShapeInfo* info, size_t* out);
    /* 62 */ OrtStatus* (__stdcall* GetDimensions)(const OrtTensorTypeAndShapeInfo* info, int64_t* dim_values, size_t dim_values_length);
    /* 63 */ void*      GetSymbolicDimensions;
    /* 64 */ OrtStatus* (__stdcall* GetTensorShapeElementCount)(const OrtTensorTypeAndShapeInfo* info, size_t* out);
    /* 65 */ OrtStatus* (__stdcall* GetTensorTypeAndShape)(const OrtValue* value, OrtTensorTypeAndShapeInfo** out);
    /* 66 */ void*      GetTypeInfo;
    /* 67 */ void*      GetValueType;
    /* 68 */ OrtStatus* (__stdcall* CreateMemoryInfo)(const char* name, int type, int id, int mem_type, OrtMemoryInfo** out);
    /* 69 */ OrtStatus* (__stdcall* CreateCpuMemoryInfo)(int type, int mem_type, OrtMemoryInfo** out);
    /* 70 */ void*      CompareMemoryInfo;
    /* 71 */ void*      MemoryInfoGetName;
    /* 72 */ void*      MemoryInfoGetId;
    /* 73 */ void*      MemoryInfoGetMemType;
    /* 74 */ void*      MemoryInfoGetType;
    /* 75 */ void*      AllocatorAlloc;
    /* 76 */ OrtStatus* (__stdcall* AllocatorFree)(OrtAllocator* ort_allocator, void* p);
    /* 77 */ void*      AllocatorGetInfo;
    /* 78 */ OrtStatus* (__stdcall* GetAllocatorWithDefaultOptions)(OrtAllocator** out);
    /* 79 */ void*      AddFreeDimensionOverride;
    /* 80 */ void*      GetValue;
    /* 81 */ void*      GetValueCount;
    /* 82 */ void*      CreateValue;
    /* 83 */ void*      CreateOpaqueValue;
    /* 84 */ void*      GetOpaqueValue;
    /* 85 */ void*      KernelInfoGetAttribute_float;
    /* 86 */ void*      KernelInfoGetAttribute_int64;
    /* 87 */ void*      KernelInfoGetAttribute_string;
    /* 88 */ void*      KernelContext_GetInputCount;
    /* 89 */ void*      KernelContext_GetOutputCount;
    /* 90 */ void*      KernelContext_GetInput;
    /* 91 */ void*      KernelContext_GetOutput;
    /* 92 */ void       (__stdcall* ReleaseEnv)(OrtEnv* input);
    /* 93 */ void       (__stdcall* ReleaseStatus)(OrtStatus* input);
    /* 94 */ void       (__stdcall* ReleaseMemoryInfo)(OrtMemoryInfo* input);
    /* 95 */ void       (__stdcall* ReleaseSession)(OrtSession* input);
    /* 96 */ void       (__stdcall* ReleaseValue)(OrtValue* input);
    /* 97 */ void       (__stdcall* ReleaseRunOptions)(OrtRunOptions* input);
    /* 98 */ void       (__stdcall* ReleaseTypeInfo)(OrtTypeInfo* input);
    /* 99 */ void       (__stdcall* ReleaseTensorTypeAndShapeInfo)(OrtTensorTypeAndShapeInfo* input);
    /*100 */ void       (__stdcall* ReleaseSessionOptions)(OrtSessionOptions* input);
    /*101 */ void*      ReleaseCustomOpDomain;
    /*102..130*/ void*  pad_102_130[29];
    /*131 */ OrtStatus* (__stdcall* CreateAllocator)(const OrtSession* session, const OrtMemoryInfo* mem_info, OrtAllocator** out);
    /*132 */ void       (__stdcall* ReleaseAllocator)(OrtAllocator* input);
    /*133 */ OrtStatus* (__stdcall* RunWithBinding)(OrtSession* session, const OrtRunOptions* run_options, const OrtIoBinding* binding_ptr);
    /*134 */ OrtStatus* (__stdcall* CreateIoBinding)(OrtSession* session, OrtIoBinding** out);
    /*135 */ void       (__stdcall* ReleaseIoBinding)(OrtIoBinding* input);
    /*136 */ OrtStatus* (__stdcall* BindInput)(OrtIoBinding* binding_ptr, const char* name, const OrtValue* val_ptr);
    /*137 */ OrtStatus* (__stdcall* BindOutput)(OrtIoBinding* binding_ptr, const char* name, const OrtValue* val_ptr);
    /*138 */ OrtStatus* (__stdcall* BindOutputToDevice)(OrtIoBinding* binding_ptr, const char* name, const OrtMemoryInfo* mem_info_ptr);
    /*139 */ OrtStatus* (__stdcall* GetBoundOutputNames)(const OrtIoBinding* binding_ptr, OrtAllocator* allocator, char** buffer, size_t** lengths, size_t* count);
    /*140 */ OrtStatus* (__stdcall* GetBoundOutputValues)(const OrtIoBinding* binding_ptr, OrtAllocator* allocator, OrtValue*** output, size_t* output_count);
    /*141 */ void       (__stdcall* ClearBoundInputs)(OrtIoBinding* binding_ptr);
    /*142 */ void       (__stdcall* ClearBoundOutputs)(OrtIoBinding* binding_ptr);
    /*143..194*/ void*  pad_143_194[52];
    /*195 */ OrtStatus* (__stdcall* GetExecutionProviderApi)(const char* provider_name, uint32_t version, const void** provider_api);
    /*196..201*/ void*  pad_196_201[6];
    /*202 */ OrtStatus* (__stdcall* SynchronizeBoundInputs)(OrtIoBinding* binding_ptr);
    /*203 */ OrtStatus* (__stdcall* SynchronizeBoundOutputs)(OrtIoBinding* binding_ptr);
};

static_assert(offsetof(DmlOrtEngine::OrtApiTable, CreateMemoryInfo)        == 68u  * sizeof(void*));
static_assert(offsetof(DmlOrtEngine::OrtApiTable, CreateCpuMemoryInfo)     == 69u  * sizeof(void*));
static_assert(offsetof(DmlOrtEngine::OrtApiTable, ReleaseEnv)              == 92u  * sizeof(void*));
static_assert(offsetof(DmlOrtEngine::OrtApiTable, ReleaseSessionOptions)   == 100u * sizeof(void*));
static_assert(offsetof(DmlOrtEngine::OrtApiTable, CreateAllocator)         == 131u * sizeof(void*));
static_assert(offsetof(DmlOrtEngine::OrtApiTable, RunWithBinding)          == 133u * sizeof(void*));
static_assert(offsetof(DmlOrtEngine::OrtApiTable, CreateIoBinding)         == 134u * sizeof(void*));
static_assert(offsetof(DmlOrtEngine::OrtApiTable, BindInput)               == 136u * sizeof(void*));
static_assert(offsetof(DmlOrtEngine::OrtApiTable, BindOutputToDevice)      == 138u * sizeof(void*));
static_assert(offsetof(DmlOrtEngine::OrtApiTable, GetExecutionProviderApi) == 195u * sizeof(void*));
static_assert(offsetof(DmlOrtEngine::OrtApiTable, SynchronizeBoundOutputs) == 203u * sizeof(void*));

// Pure static multi-IO signature classifier (RVM / RIFE / SAM2 / LaMa / SingleImage / GenericMultiIo)
ModelArchetype DmlOrtEngine::classify_io_signature(
    std::vector<OrtTensorDesc>& inputs,
    std::vector<OrtTensorDesc>& outputs) noexcept {
    bool has_rec_in[4]  = {};
    bool has_rec_out[4] = {};
    bool has_ds_ratio   = false;
    bool has_timestep   = false;
    bool has_pts        = false;
    bool has_labels     = false;
    bool has_box        = false;
    bool has_mask_in    = false;
    int  img_in_count   = 0;
    int  first_img_idx  = -1;
    int  second_img_idx = -1;

    for (size_t i = 0; i < inputs.size(); ++i) {
        auto& td = inputs[i];
        td.role = TensorRole::Unknown;
        const std::string nl = to_lower_ascii(td.name);
        const size_t rank = td.dims.size();
        const int64_t ch  = (rank >= 4) ? td.dims[1] : -1;

        if (nl == "r1i" || nl == "r1" || contains_ci(nl, "r1_in") || contains_ci(nl, "rec1_in")) {
            td.role = TensorRole::RecurrentIn0; has_rec_in[0] = true; continue;
        }
        if (nl == "r2i" || nl == "r2" || contains_ci(nl, "r2_in") || contains_ci(nl, "rec2_in")) {
            td.role = TensorRole::RecurrentIn1; has_rec_in[1] = true; continue;
        }
        if (nl == "r3i" || nl == "r3" || contains_ci(nl, "r3_in") || contains_ci(nl, "rec3_in")) {
            td.role = TensorRole::RecurrentIn2; has_rec_in[2] = true; continue;
        }
        if (nl == "r4i" || nl == "r4" || contains_ci(nl, "r4_in") || contains_ci(nl, "rec4_in")) {
            td.role = TensorRole::RecurrentIn3; has_rec_in[3] = true; continue;
        }
        if (contains_ci(nl, "downsample")) {
            td.role = TensorRole::DownsampleRatio; has_ds_ratio = true; continue;
        }
        if (contains_ci(nl, "timestep") || nl == "t" || nl == "time" || contains_ci(nl, "time_step")) {
            td.role = TensorRole::Timestep; has_timestep = true; continue;
        }
        if (contains_ci(nl, "point_coord") || contains_ci(nl, "coords") || nl == "points") {
            td.role = TensorRole::PointCoords; has_pts = true; continue;
        }
        if (contains_ci(nl, "point_label") || contains_ci(nl, "labels")) {
            td.role = TensorRole::PointLabels; has_labels = true; continue;
        }
        if (contains_ci(nl, "box")) {
            td.role = TensorRole::BoxPrompt; has_box = true; continue;
        }
        if (contains_ci(nl, "mask")) {
            td.role = TensorRole::MaskInput; has_mask_in = true; continue;
        }
        if (contains_ci(nl, "img1") || contains_ci(nl, "frame1") || nl == "i1" || contains_ci(nl, "next")) {
            td.role = TensorRole::SecondaryImage;
            second_img_idx = static_cast<int>(i);
            ++img_in_count;
            continue;
        }
        if (contains_ci(nl, "img0") || contains_ci(nl, "frame0") || nl == "i0" ||
            nl == "src" || contains_ci(nl, "image") || contains_ci(nl, "input") ||
            (rank == 4 && (ch == 3 || ch == 4 || ch == 6 || ch <= 0))) {
            if (first_img_idx < 0) {
                td.role = TensorRole::PrimaryImage;
                first_img_idx = static_cast<int>(i);
            } else if (second_img_idx < 0) {
                // Distinguish 1-channel mask vs 3-channel secondary frame when unnamed
                if (rank == 4 && ch == 1) {
                    td.role = TensorRole::MaskInput;
                    has_mask_in = true;
                } else {
                    td.role = TensorRole::SecondaryImage;
                    second_img_idx = static_cast<int>(i);
                }
            }
            ++img_in_count;
        }
    }

    if (first_img_idx < 0 && !inputs.empty()) {
        inputs[0].role = TensorRole::PrimaryImage;
        first_img_idx = 0;
    }

    int primary_out = -1;
    int matte_out   = -1;
    for (size_t i = 0; i < outputs.size(); ++i) {
        auto& td = outputs[i];
        td.role = TensorRole::Unknown;
        const std::string nl = to_lower_ascii(td.name);

        if (nl == "r1o" || contains_ci(nl, "r1_out") || contains_ci(nl, "rec1_out")) {
            td.role = TensorRole::RecurrentOut0; has_rec_out[0] = true; continue;
        }
        if (nl == "r2o" || contains_ci(nl, "r2_out") || contains_ci(nl, "rec2_out")) {
            td.role = TensorRole::RecurrentOut1; has_rec_out[1] = true; continue;
        }
        if (nl == "r3o" || contains_ci(nl, "r3_out") || contains_ci(nl, "rec3_out")) {
            td.role = TensorRole::RecurrentOut2; has_rec_out[2] = true; continue;
        }
        if (nl == "r4o" || contains_ci(nl, "r4_out") || contains_ci(nl, "rec4_out")) {
            td.role = TensorRole::RecurrentOut3; has_rec_out[3] = true; continue;
        }
        if (nl == "pha" || contains_ci(nl, "alpha") || contains_ci(nl, "matte") || nl == "masks") {
            td.role = TensorRole::AlphaMatteOutput;
            if (matte_out < 0) matte_out = static_cast<int>(i);
            continue;
        }
        if (primary_out < 0) {
            td.role = TensorRole::PrimaryOutput;
            primary_out = static_cast<int>(i);
        }
    }

    if (primary_out < 0 && !outputs.empty()) {
        if (matte_out >= 0) {
            primary_out = matte_out;
        } else {
            outputs[0].role = TensorRole::PrimaryOutput;
            primary_out = 0;
        }
    }

    const bool any_rec = (has_rec_in[0] && has_rec_out[0]) ||
                         (has_rec_in[1] && has_rec_out[1]) ||
                         (has_rec_in[2] && has_rec_out[2]) ||
                         (has_rec_in[3] && has_rec_out[3]);
    if (any_rec || (has_ds_ratio && has_rec_in[0])) {
        return ModelArchetype::RvmRecurrent;
    }
    if (has_pts || has_labels || has_box) {
        return ModelArchetype::Sam2Prompt;
    }
    if (second_img_idx >= 0 || has_timestep ||
        (first_img_idx >= 0 && inputs[static_cast<size_t>(first_img_idx)].dims.size() >= 4 &&
         inputs[static_cast<size_t>(first_img_idx)].dims[1] == 6)) {
        return ModelArchetype::RifeFrameInterp;
    }
    if (has_mask_in) {
        return ModelArchetype::LamaInpaint;
    }
    if (inputs.size() == 1 && outputs.size() == 1) {
        return ModelArchetype::SingleImage;
    }
    return ModelArchetype::GenericMultiIo;
}

void DmlOrtEngine::release_status_locked(OrtStatus* st) {
    if (st && m_api && m_api->ReleaseStatus) {
        m_api->ReleaseStatus(st);
    }
}

void DmlOrtEngine::probe_runtime_locked() {
    if (m_probed) return;
    m_probed = true;

    // 1. Dynamically probe d3d12.dll and DirectML.dll strictly from System32 (ZERO IAT imports!)
    m_h_d3d12 = LoadLibraryExW(L"d3d12.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (m_h_d3d12) {
        m_fn_d3d12_create = reinterpret_cast<FnD3D12CreateDevice>(
            GetProcAddress(m_h_d3d12, "D3D12CreateDevice"));
    }

    m_h_directml = LoadLibraryExW(L"DirectML.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (m_h_directml) {
        m_fn_dml_create = reinterpret_cast<FnDMLCreateDevice>(
            GetProcAddress(m_h_directml, "DMLCreateDevice"));
    }

    // 2. Dynamically probe onnxruntime.dll (plugin directory first, then System32)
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

    // Probe OrtDmlApi extension table for zero-copy CreateGPUAllocationFromD3DResource + DML1
    if (m_api->GetExecutionProviderApi) {
        const void* ep_api = nullptr;
        OrtStatus* ep_st = m_api->GetExecutionProviderApi("DML", m_api_version, &ep_api);
        if (!ep_st && ep_api) {
            m_dml_api = reinterpret_cast<const OrtDmlApi*>(ep_api);
        } else {
            release_status_locked(ep_st);
        }
    }

    OrtStatus* st = m_api->CreateEnv(ORT_LOGGING_LEVEL_ERROR, "SmartFX_AviUtl2", &m_env);
    if (st || !m_env) {
        release_status_locked(st);
        m_env = nullptr;
        m_api = nullptr;
        m_dml_api = nullptr;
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
        m_dml_api = nullptr;
        m_api_version = 0;
        m_fn_append_dml = nullptr;
        FreeLibrary(m_h_ort);
        m_h_ort = nullptr;
        return;
    }

    if (m_dml_api && m_api->CreateMemoryInfo) {
        OrtStatus* dm_st = m_api->CreateMemoryInfo("DML", OrtDeviceAllocator, 0, OrtMemTypeDefault, &m_dml_mem_info);
        if (dm_st) {
            release_status_locked(dm_st);
            m_dml_mem_info = nullptr;
        }
    }

    if (m_h_directml && m_h_d3d12 && m_dml_api && m_dml_mem_info) {
        log_info(L"SmartFX: DirectML + D3D12 Zero-Copy Interop + ONNX Runtime v2 dynamically probed [READY]");
    } else if (m_h_directml && m_fn_append_dml) {
        log_info(L"SmartFX: DirectML + ONNX Runtime dynamically probed (AVX2/F16C staging ring active)");
    } else {
        log_info(L"SmartFX: ONNX Runtime CPU provider dynamically probed");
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
    c.has_directml         = (m_h_directml != nullptr && m_fn_dml_create != nullptr);
    c.has_d3d12            = (m_h_d3d12 != nullptr && m_fn_d3d12_create != nullptr);
    c.has_ort              = (m_api != nullptr && m_env != nullptr);
    c.has_dml_ep           = (c.has_directml && c.has_ort && (m_fn_append_dml != nullptr || m_dml_api != nullptr));
    c.has_zerocopy_interop = (c.has_directml && c.has_d3d12 && c.has_ort &&
                              m_dml_api != nullptr && m_dml_mem_info != nullptr &&
                              m_dml_api->SessionOptionsAppendExecutionProvider_DML1 != nullptr &&
                              m_dml_api->CreateGPUAllocationFromD3DResource != nullptr &&
                              m_dml_api->FreeGPUAllocation != nullptr &&
                              m_api->CreateIoBinding != nullptr &&
                              m_api->RunWithBinding != nullptr);
    c.has_avx2_f16c        = cpu_supports_avx2_f16c();
    c.ort_api_version      = m_api_version;
    c.cached_sessions      = static_cast<uint32_t>(m_sessions.size());
    return c;
}

int DmlOrtEngine::resolve_dml_adapter_locked(
    ID3D11Device* d3d_dev,
    Microsoft::WRL::ComPtr<IDXGIAdapter1>& out_adapter,
    bool& out_is_software) {
    out_adapter.Reset();
    out_is_software = false;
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
                out_is_software = (d1.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0;
                out_adapter = enum_adp;
                return static_cast<int>(idx);
            }
        }
    }
    return 0;
}

bool DmlOrtEngine::wait_fence_locked(uint64_t target_val) {
    if (!m_d3d12_fence || !m_fence_event) return false;
    const uint64_t completed = m_d3d12_fence->GetCompletedValue();
    if (completed == UINT64_MAX) return false;
    if (completed >= target_val) return true;
    if (FAILED(m_d3d12_fence->SetEventOnCompletion(target_val, m_fence_event))) {
        return false;
    }
    const DWORD wait_rc = WaitForSingleObject(m_fence_event, 5000);
    if (wait_rc != WAIT_OBJECT_0) {
        return false;
    }
    const uint64_t after = m_d3d12_fence->GetCompletedValue();
    return after != UINT64_MAX && after >= target_val;
}

bool DmlOrtEngine::drain_d3d12_queue_locked() {
    if (!m_d3d12_queue || !m_d3d12_fence || !m_fence_event) return true;
    const uint64_t wait_val = ++m_fence_val;
    if (FAILED(m_d3d12_queue->Signal(m_d3d12_fence.Get(), wait_val))) {
        return false;
    }
    if (!wait_fence_locked(wait_val)) {
        return false;
    }
    // Queue is completely idle: safe to release any previously quarantined dynamic outputs
    if (m_api && m_api->ReleaseValue) {
        for (auto& cs : m_sessions) {
            for (OrtValue* v : cs->inflight_orphans) {
                if (v) m_api->ReleaseValue(v);
            }
            cs->inflight_orphans.clear();
        }
    }
    return true;
}

void DmlOrtEngine::release_interop_channel_locked(SharedInteropChannel& ch) {
    if (ch.dml_gpu_alloc && m_dml_api && m_dml_api->FreeGPUAllocation) {
        release_status_locked(m_dml_api->FreeGPUAllocation(ch.dml_gpu_alloc));
        ch.dml_gpu_alloc = nullptr;
    }
    if (ch.buf_bytes > 0) {
        const uint64_t total_ch_bytes = ch.buf_bytes * 2ULL;
        m_interop_vram_bytes = (m_interop_vram_bytes >= total_ch_bytes)
            ? (m_interop_vram_bytes - total_ch_bytes) : 0ULL;
    }
    ch.d3d11_uav.Reset();
    ch.d3d11_srv.Reset();
    ch.keyed_mutex.Reset();
    ch.d3d11_tex.Reset();
    ch.d3d12_shared_tex.Reset();
    ch.d3d12_dml_buf.Reset();
    ch.dml_buf_state = D3D12_RESOURCE_STATE_COMMON;
    ch.packed_tex_w  = 0;
    ch.packed_tex_h  = 0;
    ch.elem_cap      = 0;
    ch.buf_bytes     = 0;
    ch.is_fp16       = false;
}

void DmlOrtEngine::release_d3d12_bridge_locked() {
    drain_d3d12_queue_locked();

    // Release sessions bound to DML1 FIRST so they drop their refs to m_dml_dev / m_d3d12_queue
    for (auto it = m_sessions.begin(); it != m_sessions.end(); ) {
        if ((*it)->using_dml1) {
            release_session_locked(**it);
            it = m_sessions.erase(it);
        } else {
            ++it;
        }
    }

    release_interop_channel_locked(m_in_ch[0]);
    release_interop_channel_locked(m_in_ch[1]);
    release_interop_channel_locked(m_out_ch);

    m_d3d11_fence.Reset();
    m_cmd_list.Reset();
    for (uint32_t i = 0; i < kCmdAllocSlots; ++i) {
        m_cmd_allocs[i].Reset();
        m_cmd_alloc_fences[i] = 0;
    }
    m_cmd_alloc_idx = 0;
    m_d3d12_fence.Reset();
    m_dml_dev.Reset();
    m_d3d12_queue.Reset();
    m_d3d12_dev.Reset();

    if (m_fence_event) {
        CloseHandle(m_fence_event);
        m_fence_event = nullptr;
    }
    m_fence_val          = 0;
    m_bridge_ready       = false;
    m_d3d11_dev_tag      = nullptr;
    m_interop_vram_bytes = 0;
}

bool DmlOrtEngine::ensure_d3d12_bridge_locked(ID3D11Device* d3d_dev) {
    if (!d3d_dev) return false;
    probe_runtime_locked();

    if (!m_fn_d3d12_create || !m_fn_dml_create || !m_api || !m_dml_api || !m_dml_mem_info ||
        !m_dml_api->SessionOptionsAppendExecutionProvider_DML1 ||
        !m_dml_api->CreateGPUAllocationFromD3DResource ||
        !m_dml_api->FreeGPUAllocation ||
        !m_api->CreateIoBinding || !m_api->RunWithBinding) {
        return false;
    }

    if (m_bridge_ready && m_d3d11_dev_tag == d3d_dev && m_d3d12_dev && m_dml_dev && m_d3d12_queue) {
        if (SUCCEEDED(m_d3d12_dev->GetDeviceRemovedReason())) {
            return true;
        }
        release_d3d12_bridge_locked();
    } else if (m_d3d11_dev_tag != d3d_dev) {
        release_d3d12_bridge_locked();
    }

    Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
    bool is_software = false;
    int ord = resolve_dml_adapter_locked(d3d_dev, adapter, is_software);
    if (!adapter || is_software) {
        // WARP / software adapter: gracefully fall back to AVX2/F16C staging ring
        return false;
    }

    // Verify D3D11.4 shared fence support on host D3D11 device
    Microsoft::WRL::ComPtr<ID3D11Device5> dev5;
    if (FAILED(d3d_dev->QueryInterface(__uuidof(ID3D11Device5), reinterpret_cast<void**>(dev5.GetAddressOf()))) || !dev5) {
        return false;
    }

    if (FAILED(m_fn_d3d12_create(adapter.Get(), D3D_FEATURE_LEVEL_11_0,
                                 __uuidof(ID3D12Device), reinterpret_cast<void**>(m_d3d12_dev.GetAddressOf()))) || !m_d3d12_dev) {
        release_d3d12_bridge_locked();
        return false;
    }

    D3D12_COMMAND_QUEUE_DESC qd{};
    qd.Type     = D3D12_COMMAND_LIST_TYPE_DIRECT;
    qd.Priority = D3D12_COMMAND_QUEUE_PRIORITY_NORMAL;
    qd.Flags    = D3D12_COMMAND_QUEUE_FLAG_NONE;
    if (FAILED(m_d3d12_dev->CreateCommandQueue(&qd, __uuidof(ID3D12CommandQueue),
                                               reinterpret_cast<void**>(m_d3d12_queue.GetAddressOf()))) || !m_d3d12_queue) {
        release_d3d12_bridge_locked();
        return false;
    }

    if (FAILED(m_fn_dml_create(m_d3d12_dev.Get(), DML_CREATE_DEVICE_FLAG_NONE,
                               __uuidof(IDMLDevice), reinterpret_cast<void**>(m_dml_dev.GetAddressOf()))) || !m_dml_dev) {
        release_d3d12_bridge_locked();
        return false;
    }

    for (uint32_t i = 0; i < kCmdAllocSlots; ++i) {
        if (FAILED(m_d3d12_dev->CreateCommandAllocator(
                D3D12_COMMAND_LIST_TYPE_DIRECT,
                __uuidof(ID3D12CommandAllocator),
                reinterpret_cast<void**>(m_cmd_allocs[i].GetAddressOf())))) {
            release_d3d12_bridge_locked();
            return false;
        }
        m_cmd_alloc_fences[i] = 0;
    }

    if (FAILED(m_d3d12_dev->CreateCommandList(
            0, D3D12_COMMAND_LIST_TYPE_DIRECT, m_cmd_allocs[0].Get(), nullptr,
            __uuidof(ID3D12GraphicsCommandList), reinterpret_cast<void**>(m_cmd_list.GetAddressOf()))) || !m_cmd_list) {
        release_d3d12_bridge_locked();
        return false;
    }
    m_cmd_list->Close();

    if (FAILED(m_d3d12_dev->CreateFence(0, D3D12_FENCE_FLAG_SHARED,
                                        __uuidof(ID3D12Fence), reinterpret_cast<void**>(m_d3d12_fence.GetAddressOf()))) || !m_d3d12_fence) {
        release_d3d12_bridge_locked();
        return false;
    }

    HANDLE shared_fence_h = nullptr;
    if (FAILED(m_d3d12_dev->CreateSharedHandle(m_d3d12_fence.Get(), nullptr, GENERIC_ALL, nullptr, &shared_fence_h)) || !shared_fence_h) {
        release_d3d12_bridge_locked();
        return false;
    }
    const HRESULT hr_open_fence = dev5->OpenSharedFence(shared_fence_h, __uuidof(ID3D11Fence),
                                                        reinterpret_cast<void**>(m_d3d11_fence.GetAddressOf()));
    CloseHandle(shared_fence_h);
    if (FAILED(hr_open_fence) || !m_d3d11_fence) {
        release_d3d12_bridge_locked();
        return false;
    }

    m_fence_event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!m_fence_event) {
        release_d3d12_bridge_locked();
        return false;
    }

    m_fence_val     = 0;
    m_d3d11_dev_tag = d3d_dev;
    m_bridge_dev_id = ord;
    m_bridge_ready  = true;
    return true;
}

bool DmlOrtEngine::ensure_interop_channel_locked(
    ID3D11Device* d3d_dev,
    SharedInteropChannel& ch,
    uint32_t elem_count,
    bool is_fp16) {
    if (!d3d_dev || elem_count == 0 || elem_count > 67108864u) return false;
    if (!ensure_d3d12_bridge_locked(d3d_dev)) return false;

    const uint32_t u32_words = is_fp16 ? ((elem_count + 1u) >> 1u) : elem_count;
    const uint32_t tex_w     = kPackedTexWidth; // 1024 * 4B = 4096B (exact 256B D3D12 pitch alignment)
    const uint32_t tex_h     = (std::max)(div_ceil_u32(u32_words, tex_w), 1u);
    if (tex_h > kMaxTextureDim) return false;

    if (ch.d3d11_tex && ch.d3d12_shared_tex && ch.d3d12_dml_buf && ch.dml_gpu_alloc &&
        ch.packed_tex_w == tex_w && ch.packed_tex_h >= tex_h &&
        ch.elem_cap >= elem_count && ch.is_fp16 == is_fp16) {
        return true;
    }

    if (!drain_d3d12_queue_locked()) {
        return false;
    }
    release_interop_channel_locked(ch);

    const uint64_t buf_bytes = align_up_u64(static_cast<uint64_t>(tex_w) * static_cast<uint64_t>(tex_h) * 4ULL, 256ULL);

    // 1. Primary path: D3D11 Texture2D with SHARED_NTHANDLE | SHARED_KEYEDMUTEX -> D3D12 OpenSharedHandle!
    D3D11_TEXTURE2D_DESC td{};
    td.Width              = tex_w;
    td.Height             = tex_h;
    td.MipLevels          = 1;
    td.ArraySize          = 1;
    td.Format             = DXGI_FORMAT_R32_UINT;
    td.SampleDesc.Count   = 1;
    td.SampleDesc.Quality = 0;
    td.Usage              = D3D11_USAGE_DEFAULT;
    td.BindFlags          = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_RENDER_TARGET;
    td.MiscFlags          = D3D11_RESOURCE_MISC_SHARED_NTHANDLE | D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX;

    bool shared_ok = false;
    if (SUCCEEDED(d3d_dev->CreateTexture2D(&td, nullptr, ch.d3d11_tex.GetAddressOf())) && ch.d3d11_tex) {
        Microsoft::WRL::ComPtr<IDXGIResource1> res1;
        if (SUCCEEDED(ch.d3d11_tex.As(&res1)) && res1) {
            HANDLE nt_h = nullptr;
            if (SUCCEEDED(res1->CreateSharedHandle(nullptr, DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE,
                                                   nullptr, &nt_h)) && nt_h) {
                const HRESULT hr12 = m_d3d12_dev->OpenSharedHandle(
                    nt_h, __uuidof(ID3D12Resource), reinterpret_cast<void**>(ch.d3d12_shared_tex.GetAddressOf()));
                CloseHandle(nt_h);
                if (SUCCEEDED(hr12) && ch.d3d12_shared_tex) {
                    ch.d3d11_tex.As(&ch.keyed_mutex);
                    shared_ok = true;
                }
            }
        }
    }

    // Fallback direction if driver dislikes keyed mutex inside D3D12 OpenSharedHandle:
    // Create shared Texture2D in D3D12 (D3D12_HEAP_FLAG_SHARED) and open in D3D11 via OpenSharedResource1!
    if (!shared_ok) {
        ch.d3d11_tex.Reset();
        ch.keyed_mutex.Reset();
        ch.d3d12_shared_tex.Reset();

        Microsoft::WRL::ComPtr<ID3D11Device1> dev1;
        if (SUCCEEDED(d3d_dev->QueryInterface(__uuidof(ID3D11Device1), reinterpret_cast<void**>(dev1.GetAddressOf()))) && dev1) {
            D3D12_HEAP_PROPERTIES hp{};
            hp.Type = D3D12_HEAP_TYPE_DEFAULT;
            D3D12_RESOURCE_DESC rd{};
            rd.Dimension          = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            rd.Width              = tex_w;
            rd.Height             = tex_h;
            rd.DepthOrArraySize   = 1;
            rd.MipLevels          = 1;
            rd.Format             = DXGI_FORMAT_R32_UINT;
            rd.SampleDesc.Count   = 1;
            rd.Layout             = D3D12_TEXTURE_LAYOUT_UNKNOWN;
            rd.Flags              = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS |
                                    D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET |
                                    D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS;

            if (SUCCEEDED(m_d3d12_dev->CreateCommittedResource(
                    &hp, D3D12_HEAP_FLAG_SHARED, &rd, D3D12_RESOURCE_STATE_COMMON, nullptr,
                    __uuidof(ID3D12Resource), reinterpret_cast<void**>(ch.d3d12_shared_tex.GetAddressOf()))) && ch.d3d12_shared_tex) {
                HANDLE nt_h = nullptr;
                if (SUCCEEDED(m_d3d12_dev->CreateSharedHandle(ch.d3d12_shared_tex.Get(), nullptr, GENERIC_ALL, nullptr, &nt_h)) && nt_h) {
                    const HRESULT hr11 = dev1->OpenSharedResource1(
                        nt_h, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(ch.d3d11_tex.GetAddressOf()));
                    CloseHandle(nt_h);
                    shared_ok = SUCCEEDED(hr11) && ch.d3d11_tex != nullptr;
                }
            }
        }
    }

    if (!shared_ok || !ch.d3d11_tex || !ch.d3d12_shared_tex) {
        release_interop_channel_locked(ch);
        return false;
    }

    // Create D3D11 SRV & UAV on shared R32_UINT texture
    if (FAILED(d3d_dev->CreateShaderResourceView(ch.d3d11_tex.Get(), nullptr, ch.d3d11_srv.GetAddressOf())) ||
        FAILED(d3d_dev->CreateUnorderedAccessView(ch.d3d11_tex.Get(), nullptr, ch.d3d11_uav.GetAddressOf()))) {
        release_interop_channel_locked(ch);
        return false;
    }

    // 2. Create D3D12 Linear Default Buffer (D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS) for DirectML EP
    D3D12_HEAP_PROPERTIES buf_hp{};
    buf_hp.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC buf_rd{};
    buf_rd.Dimension        = D3D12_RESOURCE_DIMENSION_BUFFER;
    buf_rd.Width            = buf_bytes;
    buf_rd.Height           = 1;
    buf_rd.DepthOrArraySize = 1;
    buf_rd.MipLevels        = 1;
    buf_rd.Format           = DXGI_FORMAT_UNKNOWN;
    buf_rd.SampleDesc.Count = 1;
    buf_rd.Layout           = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    buf_rd.Flags            = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

    if (FAILED(m_d3d12_dev->CreateCommittedResource(
            &buf_hp, D3D12_HEAP_FLAG_NONE, &buf_rd, D3D12_RESOURCE_STATE_COMMON, nullptr,
            __uuidof(ID3D12Resource), reinterpret_cast<void**>(ch.d3d12_dml_buf.GetAddressOf()))) || !ch.d3d12_dml_buf) {
        release_interop_channel_locked(ch);
        return false;
    }
    ch.dml_buf_state = D3D12_RESOURCE_STATE_COMMON;

    // 3. Wrap D3D12 buffer as zero-copy DirectML GPU allocation via OrtDmlApi!
    OrtStatus* st = m_dml_api->CreateGPUAllocationFromD3DResource(ch.d3d12_dml_buf.Get(), &ch.dml_gpu_alloc);
    if (st || !ch.dml_gpu_alloc) {
        release_status_locked(st);
        release_interop_channel_locked(ch);
        return false;
    }

    ch.packed_tex_w = tex_w;
    ch.packed_tex_h = tex_h;
    ch.elem_cap     = elem_count;
    ch.buf_bytes    = buf_bytes;
    ch.is_fp16      = is_fp16;
    m_interop_vram_bytes += buf_bytes * 2ULL;
    return true;
}

bool DmlOrtEngine::record_and_submit_d3d12_copy_locked(
    ID3D12Resource* src_res,
    D3D12_RESOURCE_STATES src_before,
    D3D12_RESOURCE_STATES src_after,
    ID3D12Resource* dst_res,
    D3D12_RESOURCE_STATES dst_before,
    D3D12_RESOURCE_STATES dst_after,
    bool tex_to_buf,
    uint32_t tex_w,
    uint32_t tex_h) {
    if (!m_d3d12_queue || !m_cmd_list || !src_res || !dst_res || tex_w == 0 || tex_h == 0) return false;

    const uint32_t slot = m_cmd_alloc_idx;

    // Wait only if this ring command allocator is still executing on GPU; NEVER reset an in-flight allocator!
    const uint64_t prev_f = m_cmd_alloc_fences[slot];
    if (prev_f > 0 && !wait_fence_locked(prev_f)) {
        return false;
    }

    if (FAILED(m_cmd_allocs[slot]->Reset())) return false;
    if (FAILED(m_cmd_list->Reset(m_cmd_allocs[slot].Get(), nullptr))) return false;
    m_cmd_alloc_idx = (slot + 1u) % kCmdAllocSlots;

    auto push_barrier = [&](ID3D12Resource* r, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) {
        if (before == after) return;
        D3D12_RESOURCE_BARRIER b{};
        b.Type                   = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        b.Transition.pResource   = r;
        b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        b.Transition.StateBefore = before;
        b.Transition.StateAfter  = after;
        m_cmd_list->ResourceBarrier(1, &b);
    };

    push_barrier(src_res, src_before, D3D12_RESOURCE_STATE_COPY_SOURCE);
    push_barrier(dst_res, dst_before, D3D12_RESOURCE_STATE_COPY_DEST);

    D3D12_TEXTURE_COPY_LOCATION tex_loc{};
    tex_loc.pResource        = tex_to_buf ? src_res : dst_res;
    tex_loc.Type             = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    tex_loc.SubresourceIndex = 0;

    D3D12_TEXTURE_COPY_LOCATION buf_loc{};
    buf_loc.pResource                            = tex_to_buf ? dst_res : src_res;
    buf_loc.Type                                 = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    buf_loc.PlacedFootprint.Offset               = 0;
    buf_loc.PlacedFootprint.Footprint.Format     = DXGI_FORMAT_R32_UINT;
    buf_loc.PlacedFootprint.Footprint.Width      = tex_w;
    buf_loc.PlacedFootprint.Footprint.Height     = tex_h;
    buf_loc.PlacedFootprint.Footprint.Depth      = 1;
    buf_loc.PlacedFootprint.Footprint.RowPitch   = tex_w * 4u;

    D3D12_BOX src_box{};
    src_box.left   = 0;
    src_box.top    = 0;
    src_box.front  = 0;
    src_box.right  = tex_w;
    src_box.bottom = tex_h;
    src_box.back   = 1;

    if (tex_to_buf) {
        m_cmd_list->CopyTextureRegion(&buf_loc, 0, 0, 0, &tex_loc, &src_box);
    } else {
        m_cmd_list->CopyTextureRegion(&tex_loc, 0, 0, 0, &buf_loc, &src_box);
    }

    push_barrier(src_res, D3D12_RESOURCE_STATE_COPY_SOURCE, src_after);
    push_barrier(dst_res, D3D12_RESOURCE_STATE_COPY_DEST,   dst_after);

    if (FAILED(m_cmd_list->Close())) return false;

    ID3D12CommandList* lists[1] = { m_cmd_list.Get() };
    m_d3d12_queue->ExecuteCommandLists(1, lists);

    const uint64_t done_f = ++m_fence_val;
    if (FAILED(m_d3d12_queue->Signal(m_d3d12_fence.Get(), done_f))) {
        // Fence signal failed: keep a sentinel value so this allocator won't be prematurely reused
        m_cmd_alloc_fences[slot] = done_f;
        return false;
    }
    m_cmd_alloc_fences[slot] = done_f;
    return true;
}

void DmlOrtEngine::release_recurrent_bundle_locked(RecurrentBundle& b) {
    if (m_api && m_api->ReleaseValue) {
        for (auto*& v : b.gpu_states) {
            if (v) {
                m_api->ReleaseValue(v);
                v = nullptr;
            }
        }
    } else {
        b.gpu_states.fill(nullptr);
    }
    for (auto& buf : b.host_bytes)  buf.clear();
    for (auto& shp : b.host_shapes) shp.clear();
    b.host_dtypes.fill(1);
    b.has_gpu  = false;
    b.has_host = false;
}

void DmlOrtEngine::clear_recurrent_slot_locked(RecurrentSlot& rs) {
    release_recurrent_bundle_locked(rs.prev_state);
    release_recurrent_bundle_locked(rs.curr_state);
    rs.owner           = {};
    rs.last_frame      = -1000000;
    rs.last_w          = 0;
    rs.last_h          = 0;
    rs.last_scene_luma = -1.0f;
    rs.last_tick       = 0;
    rs.valid           = false;
}

DmlOrtEngine::RecurrentSlot& DmlOrtEngine::find_recurrent_slot_locked(CachedSession& cs, const OrtOwnerKey& owner) {
    RecurrentSlot* chosen = &cs.recurrent_slots[0];
    for (auto& slot : cs.recurrent_slots) {
        if (slot.valid && slot.owner == owner) {
            return slot;
        }
        if (!slot.valid && chosen->valid) {
            chosen = &slot;
        } else if (slot.valid == chosen->valid && slot.last_tick < chosen->last_tick) {
            chosen = &slot;
        }
    }
    if (chosen->valid) {
        clear_recurrent_slot_locked(*chosen);
    }
    chosen->owner = owner;
    return *chosen;
}

TemporalRangeTracker& DmlOrtEngine::find_range_slot_locked(CachedSession& cs, const OrtOwnerKey& owner) {
    TemporalRangeTracker* chosen = &cs.range_slots[0];
    for (auto& slot : cs.range_slots) {
        if (slot.valid && slot.owner == owner) {
            return slot;
        }
        if (!slot.valid && chosen->valid) {
            chosen = &slot;
        } else if (slot.valid == chosen->valid && slot.last_tick < chosen->last_tick) {
            chosen = &slot;
        }
    }
    if (chosen->valid) {
        chosen->reset();
    }
    chosen->owner = owner;
    return *chosen;
}

void DmlOrtEngine::release_session_locked(CachedSession& cs) {
    for (auto& rs : cs.recurrent_slots) {
        clear_recurrent_slot_locked(rs);
    }
    for (auto& rt : cs.range_slots) {
        rt.reset();
    }
    if (m_api && m_api->ReleaseValue) {
        for (OrtValue* v : cs.inflight_orphans) {
            if (v) m_api->ReleaseValue(v);
        }
    }
    cs.inflight_orphans.clear();
    if (cs.dml_allocator && m_api && m_api->ReleaseAllocator) {
        m_api->ReleaseAllocator(cs.dml_allocator);
        cs.dml_allocator = nullptr;
    }
    if (cs.session && m_api && m_api->ReleaseSession) {
        m_api->ReleaseSession(cs.session);
        cs.session = nullptr;
    }
}

DmlOrtEngine::CachedSession* DmlOrtEngine::get_or_create_session_locked(
    const std::wstring& model_path,
    ID3D11Device* d3d_dev,
    bool prefer_dml1) {
    if (model_path.empty()) return nullptr;
    probe_runtime_locked();
    if (!m_api || !m_env) return nullptr;

    const bool want_dml  = g_cfg_use_directml.load(std::memory_order_relaxed);
    const bool want_fp16 = g_cfg_fp16_inference.load(std::memory_order_relaxed);

    // Optional sibling precision variant resolution (foo.onnx <-> foo_fp16.onnx / foo_fp32.onnx)
    std::wstring resolved_path = model_path;
    {
        auto ends_with_ci = [](const std::wstring& s, const wchar_t* suf) -> bool {
            const size_t sl = std::wcslen(suf);
            if (s.size() < sl) return false;
            return _wcsicmp(s.c_str() + (s.size() - sl), suf) == 0;
        };
        uint64_t probe_mt = 0, probe_sz = 0;
        if (want_fp16) {
            if (ends_with_ci(model_path, L"_fp32.onnx")) {
                std::wstring cand = model_path.substr(0, model_path.size() - 10) + L"_fp16.onnx";
                if (query_file_stamp(cand, probe_mt, probe_sz)) resolved_path = std::move(cand);
            } else if (!ends_with_ci(model_path, L"_fp16.onnx") && ends_with_ci(model_path, L".onnx")) {
                std::wstring cand = model_path.substr(0, model_path.size() - 5) + L"_fp16.onnx";
                if (query_file_stamp(cand, probe_mt, probe_sz)) resolved_path = std::move(cand);
            }
        } else {
            if (ends_with_ci(model_path, L"_fp16.onnx")) {
                std::wstring cand32 = model_path.substr(0, model_path.size() - 10) + L"_fp32.onnx";
                std::wstring cand0  = model_path.substr(0, model_path.size() - 10) + L".onnx";
                if (query_file_stamp(cand32, probe_mt, probe_sz)) resolved_path = std::move(cand32);
                else if (query_file_stamp(cand0, probe_mt, probe_sz)) resolved_path = std::move(cand0);
            } else if (!ends_with_ci(model_path, L"_fp32.onnx") && ends_with_ci(model_path, L".onnx")) {
                std::wstring cand32 = model_path.substr(0, model_path.size() - 5) + L"_fp32.onnx";
                if (query_file_stamp(cand32, probe_mt, probe_sz)) resolved_path = std::move(cand32);
            }
        }
    }

    uint64_t mtime = 0;
    uint64_t fsize = 0;
    if (!query_file_stamp(resolved_path, mtime, fsize)) {
        return nullptr;
    }

    const bool can_dml1 = want_dml && prefer_dml1 && ensure_d3d12_bridge_locked(d3d_dev);
    int device_id = m_bridge_dev_id;
    if (want_dml && !can_dml1) {
        Microsoft::WRL::ComPtr<IDXGIAdapter1> tmp_adp;
        bool is_sw = false;
        device_id = resolve_dml_adapter_locked(d3d_dev, tmp_adp, is_sw);
    } else if (!want_dml) {
        device_id = -1;
    }

    const OrtEpKind req_ep = !want_dml
        ? OrtEpKind::Cpu
        : (can_dml1 ? OrtEpKind::Dml1 : OrtEpKind::Dml);

    ++m_tick;
    // Separate requested_ep from actual_ep (V14):
    // A cached session with requested_ep >= req_ep and actual_ep <= req_ep already tried
    // everything up to req_ep and landed on the best achievable provider (e.g. Dml1->Dml or Dml1->Cpu),
    // so subsequent frames reuse it cleanly without recreating sessions or wiping RVM state!
    for (auto& cs : m_sessions) {
        if (cs->key_path == model_path && cs->resolved_path == resolved_path &&
            cs->file_mtime == mtime && cs->file_size == fsize &&
            cs->device_id == device_id && cs->prefer_fp16 == want_fp16 &&
            static_cast<uint8_t>(cs->requested_ep) >= static_cast<uint8_t>(req_ep) &&
            static_cast<uint8_t>(cs->actual_ep) <= static_cast<uint8_t>(req_ep) &&
            cs->session) {
            cs->last_tick = m_tick;
            return cs.get();
        }
    }

    for (auto it = m_sessions.begin(); it != m_sessions.end(); ) {
        const bool stale_file_or_cfg =
            (*it)->resolved_path != resolved_path ||
            (*it)->file_mtime != mtime ||
            (*it)->file_size != fsize ||
            (*it)->device_id != device_id ||
            (*it)->prefer_fp16 != want_fp16 ||
            (*it)->requested_ep == req_ep;
        if ((*it)->key_path == model_path && stale_file_or_cfg) {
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

    OrtEpKind actual_ep = OrtEpKind::Cpu;
    if (want_dml) {
        if (can_dml1 && m_dml_api && m_dml_api->SessionOptionsAppendExecutionProvider_DML1 && m_dml_dev && m_d3d12_queue) {
            OrtStatus* dml1_st = m_dml_api->SessionOptionsAppendExecutionProvider_DML1(
                opts, m_dml_dev.Get(), m_d3d12_queue.Get());
            if (!dml1_st) {
                actual_ep = OrtEpKind::Dml1;
            } else {
                release_status_locked(dml1_st);
            }
        }
        if (actual_ep == OrtEpKind::Cpu && m_h_directml && m_fn_append_dml) {
            OrtStatus* dml_st = m_fn_append_dml(opts, device_id);
            if (!dml_st) {
                actual_ep = OrtEpKind::Dml;
            } else {
                release_status_locked(dml_st);
            }
        }
    }
    const bool using_dml  = (actual_ep != OrtEpKind::Cpu);
    const bool using_dml1 = (actual_ep == OrtEpKind::Dml1);

    OrtSession* sess = nullptr;
    st = m_api->CreateSession(m_env, resolved_path.c_str(), opts, &sess);
    m_api->ReleaseSessionOptions(opts);
    opts = nullptr;
    if (st || !sess) {
        release_status_locked(st);
        return nullptr;
    }

    size_t in_cnt = 0;
    size_t out_cnt = 0;
    if (OrtStatus* s = m_api->SessionGetInputCount(sess, &in_cnt)) {
        release_status_locked(s);
        m_api->ReleaseSession(sess);
        return nullptr;
    }
    if (OrtStatus* s = m_api->SessionGetOutputCount(sess, &out_cnt)) {
        release_status_locked(s);
        m_api->ReleaseSession(sess);
        return nullptr;
    }
    if (in_cnt == 0 || out_cnt == 0 || in_cnt > 32 || out_cnt > 32) {
        m_api->ReleaseSession(sess);
        return nullptr;
    }

    OrtAllocator* def_alloc = nullptr;
    st = m_api->GetAllocatorWithDefaultOptions(&def_alloc);
    if (st || !def_alloc) {
        release_status_locked(st);
        m_api->ReleaseSession(sess);
        return nullptr;
    }

    auto entry = std::make_unique<CachedSession>();
    entry->key_path      = model_path;
    entry->resolved_path = resolved_path;
    entry->file_mtime    = mtime;
    entry->file_size     = fsize;
    entry->device_id     = device_id;
    entry->requested_ep  = req_ep;
    entry->actual_ep     = actual_ep;
    entry->using_dml     = using_dml;
    entry->using_dml1    = using_dml1;
    entry->prefer_fp16   = want_fp16;
    entry->last_tick     = m_tick;
    entry->session       = sess;

    auto inspect_io = [&](bool is_input, size_t count, std::vector<OrtTensorDesc>& out_list) -> bool {
        out_list.clear();
        out_list.reserve(count);
        for (size_t idx = 0; idx < count; ++idx) {
            OrtTensorDesc desc{};
            char* name_raw = nullptr;
            OrtStatus* ns = is_input
                ? m_api->SessionGetInputName(sess, idx, def_alloc, &name_raw)
                : m_api->SessionGetOutputName(sess, idx, def_alloc, &name_raw);
            if (ns || !name_raw) {
                release_status_locked(ns);
                return false;
            }
            desc.name = name_raw;
            release_status_locked(m_api->AllocatorFree(def_alloc, name_raw));

            OrtTypeInfo* ti = nullptr;
            OrtStatus* ts = is_input
                ? m_api->SessionGetInputTypeInfo(sess, idx, &ti)
                : m_api->SessionGetOutputTypeInfo(sess, idx, &ti);
            if (!ts && ti) {
                const OrtTensorTypeAndShapeInfo* tsi = nullptr;
                OrtStatus* cs = m_api->CastTypeInfoToTensorInfo(ti, &tsi);
                if (!cs && tsi) {
                    int et = ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT;
                    release_status_locked(m_api->GetTensorElementType(tsi, &et));
                    size_t rank = 0;
                    release_status_locked(m_api->GetDimensionsCount(tsi, &rank));
                    desc.elem_type = et;
                    desc.dims.assign(rank, -1);
                    if (rank > 0) {
                        release_status_locked(m_api->GetDimensions(tsi, desc.dims.data(), rank));
                    }
                }
                release_status_locked(cs);
                m_api->ReleaseTypeInfo(ti);
            }
            release_status_locked(ts);
            out_list.push_back(std::move(desc));
        }
        return true;
    };

    if (!inspect_io(true, in_cnt, entry->inputs) || !inspect_io(false, out_cnt, entry->outputs)) {
        release_session_locked(*entry);
        return nullptr;
    }

    entry->archetype = classify_io_signature(entry->inputs, entry->outputs);

    // Resolve primary/secondary indices
    entry->primary_in_idx   = 0;
    entry->secondary_in_idx = -1;
    entry->primary_out_idx  = 0;
    entry->matte_out_idx    = -1;

    for (size_t i = 0; i < entry->inputs.size(); ++i) {
        const auto r = entry->inputs[i].role;
        if (r == TensorRole::PrimaryImage) entry->primary_in_idx = static_cast<int>(i);
        else if ((r == TensorRole::SecondaryImage || r == TensorRole::MaskInput) && entry->secondary_in_idx < 0) {
            entry->secondary_in_idx = static_cast<int>(i);
        }
    }
    for (size_t i = 0; i < entry->outputs.size(); ++i) {
        const auto r = entry->outputs[i].role;
        if (r == TensorRole::PrimaryOutput) entry->primary_out_idx = static_cast<int>(i);
        else if (r == TensorRole::AlphaMatteOutput && entry->matte_out_idx < 0) {
            entry->matte_out_idx = static_cast<int>(i);
        }
    }

    const int prim_et = entry->inputs[static_cast<size_t>(entry->primary_in_idx)].elem_type;
    if (prim_et != ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT &&
        prim_et != ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16) {
        release_session_locked(*entry);
        return nullptr;
    }

    if (using_dml1 && m_api->CreateAllocator && m_dml_mem_info) {
        OrtStatus* as = m_api->CreateAllocator(sess, m_dml_mem_info, &entry->dml_allocator);
        if (as) {
            release_status_locked(as);
            entry->dml_allocator = nullptr;
        }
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
    bool allow_tiling,
    uint32_t tile_size,
    OrtModelSpec& out_spec) {
    if (model_path.empty() || canvas_w == 0 || canvas_h == 0) return false;

    std::lock_guard<std::mutex> lk(m_mtx);
    const bool want_dml = g_cfg_use_directml.load(std::memory_order_relaxed);
    CachedSession* cs = get_or_create_session_locked(model_path, d3d_dev, want_dml);
    if (!cs) return false;

    const auto& pin  = cs->inputs[static_cast<size_t>(cs->primary_in_idx)];
    const auto& pout = cs->outputs[static_cast<size_t>(cs->primary_out_idx)];

    // Reject unsupported fixed sizes instead of substituting a canvas or tile dimension.
    if (pin.dims.size() >= 4 && (pin.dims[2] > 4096 || pin.dims[3] > 4096)) return false;
    const bool fixed_h = pin.dims.size() >= 4 && pin.dims[2] > 0;
    const bool fixed_w = pin.dims.size() >= 4 && pin.dims[3] > 0;

    uint32_t req_c = (pin.dims.size() >= 4 && pin.dims[1] > 0 && pin.dims[1] <= 6)
        ? static_cast<uint32_t>(pin.dims[1]) : 3u;

    const uint32_t max_long_edge = smartfx_max_infer_long_edge();
    uint32_t capped_w = canvas_w;
    uint32_t capped_h = canvas_h;
    const uint32_t canvas_long = (std::max)(canvas_w, canvas_h);
    if (canvas_long > max_long_edge) {
        const double s = static_cast<double>(max_long_edge) / static_cast<double>(canvas_long);
        capped_w = (std::max)(16u, static_cast<uint32_t>(std::lround(static_cast<double>(canvas_w) * s)));
        capped_h = (std::max)(16u, static_cast<uint32_t>(std::lround(static_cast<double>(canvas_h) * s)));
    }

    uint32_t req_h = 0;
    uint32_t req_w = 0;
    if (fixed_h) {
        req_h = static_cast<uint32_t>(pin.dims[2]);
    } else if (allow_tiling) {
        // Overlap-tiled 4K/8K SR: pick bounded tile size capped by max_infer_res!
        const uint32_t cap = std::clamp((std::min)(tile_size, max_long_edge), 64u, 1440u);
        req_h = (std::min)(canvas_h, cap);
    } else {
        req_h = capped_h;
    }

    if (fixed_w) {
        req_w = static_cast<uint32_t>(pin.dims[3]);
    } else if (allow_tiling) {
        const uint32_t cap = std::clamp((std::min)(tile_size, max_long_edge), 64u, 1440u);
        req_w = (std::min)(canvas_w, cap);
    } else {
        req_w = capped_w;
    }

    out_spec = OrtModelSpec{};
    out_spec.in_channels      = req_c;
    out_spec.in_height        = fixed_h ? req_h : (std::max)(req_h, 16u);
    out_spec.in_width         = fixed_w ? req_w : (std::max)(req_w, 16u);
    out_spec.in_is_fp16       = (pin.elem_type == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16);
    out_spec.dynamic_height   = !fixed_h;
    out_spec.dynamic_width    = !fixed_w;
    out_spec.out_channels     = (pout.dims.size() >= 4 && pout.dims[1] > 0 && pout.dims[1] <= 4)
        ? static_cast<uint32_t>(pout.dims[1]) : 1u;
    out_spec.out_height       = (pout.dims.size() >= 4 && pout.dims[2] > 0 && pout.dims[2] <= 8192)
        ? static_cast<uint32_t>(pout.dims[2]) : out_spec.in_height;
    out_spec.out_width        = (pout.dims.size() >= 4 && pout.dims[3] > 0 && pout.dims[3] <= 8192)
        ? static_cast<uint32_t>(pout.dims[3]) : out_spec.in_width;
    out_spec.out_is_fp16      = (pout.elem_type == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16);
    out_spec.input_count      = static_cast<uint32_t>(cs->inputs.size());
    out_spec.output_count     = static_cast<uint32_t>(cs->outputs.size());
    out_spec.archetype        = cs->archetype;
    out_spec.using_zerocopy   = want_dml && cs->using_dml1 && m_bridge_ready;

    if (cs->secondary_in_idx >= 0) {
        const auto& sin = cs->inputs[static_cast<size_t>(cs->secondary_in_idx)];
        out_spec.has_secondary_in  = true;
        out_spec.secondary_is_mask = (sin.role == TensorRole::MaskInput);
        out_spec.secondary_is_fp16 = (sin.elem_type == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16);
        out_spec.secondary_ch      = (sin.dims.size() >= 4 && sin.dims[1] > 0 && sin.dims[1] <= 4)
            ? static_cast<uint32_t>(sin.dims[1])
            : (out_spec.secondary_is_mask ? 1u : 3u);
    }

    for (const auto& td : cs->inputs) {
        if (td.role >= TensorRole::RecurrentIn0 && td.role <= TensorRole::RecurrentIn3) out_spec.has_recurrent = true;
        if (td.role == TensorRole::PointCoords || td.role == TensorRole::PointLabels || td.role == TensorRole::BoxPrompt) out_spec.has_prompts = true;
        if (td.role == TensorRole::Timestep) out_spec.has_timestep = true;
    }

    return true;
}

bool DmlOrtEngine::acquire_interop_input(
    ID3D11Device* d3d_dev,
    uint32_t slot_idx,
    uint32_t elem_count,
    bool is_fp16,
    OrtInteropSurfaceView& out_view) {
    out_view = OrtInteropSurfaceView{};
    if (slot_idx >= 2u || !d3d_dev || elem_count == 0) return false;

    std::lock_guard<std::mutex> lk(m_mtx);
    SharedInteropChannel& ch = m_in_ch[slot_idx];
    if (!ensure_interop_channel_locked(d3d_dev, ch, elem_count, is_fp16)) {
        return false;
    }
    out_view.d3d11_tex    = ch.d3d11_tex.Get();
    out_view.d3d11_srv    = ch.d3d11_srv.Get();
    out_view.d3d11_uav    = ch.d3d11_uav.Get();
    out_view.keyed_mutex  = ch.keyed_mutex.Get();
    out_view.packed_tex_w = ch.packed_tex_w;
    out_view.packed_tex_h = ch.packed_tex_h;
    out_view.elem_count   = elem_count;
    out_view.is_fp16      = is_fp16;
    return true;
}

bool DmlOrtEngine::run_model_gpu_zerocopy(
    ID3D11Device* d3d_dev,
    ID3D11DeviceContext* d3d_ctx,
    const std::wstring& model_path,
    uint32_t in_c,
    uint32_t in_h,
    uint32_t in_w,
    bool has_secondary_in,
    uint32_t sec_c,
    const OrtRunExtras& extras,
    OrtGpuRunResult& out_res) {
    out_res = OrtGpuRunResult{};
    if (!g_cfg_use_directml.load(std::memory_order_relaxed)) return false;
    if (!d3d_dev || !d3d_ctx || model_path.empty() || in_c == 0 || in_h == 0 || in_w == 0) return false;

    std::lock_guard<std::mutex> lk(m_mtx);
    CachedSession* cs = get_or_create_session_locked(model_path, d3d_dev, true);
    if (!cs || !cs->session || !cs->using_dml1 || !m_bridge_ready || !m_d3d11_fence || !m_d3d12_fence) {
        return false;
    }

    Microsoft::WRL::ComPtr<ID3D11DeviceContext4> ctx4;
    if (FAILED(d3d_ctx->QueryInterface(__uuidof(ID3D11DeviceContext4), reinterpret_cast<void**>(ctx4.GetAddressOf()))) || !ctx4) {
        return false;
    }

    const auto& pin = cs->inputs[static_cast<size_t>(cs->primary_in_idx)];
    const bool in0_fp16 = (pin.elem_type == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16);
    const uint32_t in0_elems = in_c * in_h * in_w;
    if (!m_in_ch[0].d3d12_shared_tex || !m_in_ch[0].d3d12_dml_buf || !m_in_ch[0].dml_gpu_alloc ||
        m_in_ch[0].elem_cap < in0_elems || m_in_ch[0].is_fp16 != in0_fp16) {
        return false;
    }

    // V12: If the model requires a secondary input (RIFE img1 or LaMa mask), fail cleanly if not prepared!
    if (cs->secondary_in_idx >= 0) {
        const auto& sin = cs->inputs[static_cast<size_t>(cs->secondary_in_idx)];
        const bool in1_fp16 = (sin.elem_type == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16);
        const uint32_t sc = (std::max)(sec_c, 1u);
        const uint32_t in1_elems = sc * in_h * in_w;
        if (!has_secondary_in || !m_in_ch[1].d3d12_shared_tex || !m_in_ch[1].d3d12_dml_buf ||
            !m_in_ch[1].dml_gpu_alloc || m_in_ch[1].elem_cap < in1_elems || m_in_ch[1].is_fp16 != in1_fp16) {
            return false;
        }
    }

    // 1. GPU-side handoff from D3D11 -> D3D12 via shared Fence (ZERO CPU blocking readback!)
    const uint64_t d3d11_done_val = ++m_fence_val;
    if (FAILED(ctx4->Signal(m_d3d11_fence.Get(), d3d11_done_val))) {
        return false;
    }
    d3d_ctx->Flush();
    if (FAILED(m_d3d12_queue->Wait(m_d3d12_fence.Get(), d3d11_done_val))) {
        return false;
    }

    // 2. GPU-to-GPU CopyTextureRegion: shared R32_UINT tex -> D3D12 DML linear buffer
    const uint32_t in0_words = in0_fp16 ? ((in0_elems + 1u) >> 1u) : in0_elems;
    const uint32_t in0_rows  = (std::max)(div_ceil_u32(in0_words, m_in_ch[0].packed_tex_w), 1u);
    if (!record_and_submit_d3d12_copy_locked(
            m_in_ch[0].d3d12_shared_tex.Get(), D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COMMON,
            m_in_ch[0].d3d12_dml_buf.Get(), m_in_ch[0].dml_buf_state, D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
            true, m_in_ch[0].packed_tex_w, in0_rows)) {
        return false;
    }
    m_in_ch[0].dml_buf_state = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;

    if (cs->secondary_in_idx >= 0) {
        const auto& sin = cs->inputs[static_cast<size_t>(cs->secondary_in_idx)];
        const bool in1_fp16 = (sin.elem_type == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16);
        const uint32_t in1_elems = (std::max)(sec_c, 1u) * in_h * in_w;
        const uint32_t in1_words = in1_fp16 ? ((in1_elems + 1u) >> 1u) : in1_elems;
        const uint32_t in1_rows  = (std::max)(div_ceil_u32(in1_words, m_in_ch[1].packed_tex_w), 1u);
        if (!record_and_submit_d3d12_copy_locked(
                m_in_ch[1].d3d12_shared_tex.Get(), D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COMMON,
                m_in_ch[1].d3d12_dml_buf.Get(), m_in_ch[1].dml_buf_state, D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                true, m_in_ch[1].packed_tex_w, in1_rows)) {
            return false;
        }
        m_in_ch[1].dml_buf_state = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    }

    // 3. Check RVM recurrent continuity per owner (V11: supports same-frame redraw via prev_state,
    //    interleaved objects via per-owner slot, and resets only on real frame jump/res change/scene cut!)
    enum class RecurrentStep : uint8_t { Reset = 0, Advance = 1, Redraw = 2 };
    RecurrentStep rec_step = RecurrentStep::Reset;
    RecurrentSlot* rec_slot = nullptr;
    const RecurrentBundle* rec_in_bundle = nullptr;
    bool carried_recurrent = false;
    if (cs->archetype == ModelArchetype::RvmRecurrent) {
        rec_slot = &find_recurrent_slot_locked(*cs, extras.owner);
        const bool res_match  = (rec_slot->last_w == in_w && rec_slot->last_h == in_h);
        const bool scene_same = (extras.scene_luma_sig < 0.0f || rec_slot->last_scene_luma < 0.0f ||
                                 std::abs(extras.scene_luma_sig - rec_slot->last_scene_luma) < 0.35f);
        if (rec_slot->valid && !extras.reset_recurrent && res_match) {
            if (extras.frame == rec_slot->last_frame) {
                rec_step = RecurrentStep::Redraw;
                if (rec_slot->prev_state.has_gpu) {
                    rec_in_bundle = &rec_slot->prev_state;
                    carried_recurrent = true;
                }
            } else if (extras.frame == rec_slot->last_frame + 1 && scene_same) {
                rec_step = RecurrentStep::Advance;
                if (rec_slot->curr_state.has_gpu) {
                    rec_in_bundle = &rec_slot->curr_state;
                    carried_recurrent = true;
                }
            }
        }
    }

    // 4. Build dynamic N-input / M-output OrtIoBinding!
    OrtIoBinding* io_binding = nullptr;
    OrtStatus* st = m_api->CreateIoBinding(cs->session, &io_binding);
    if (st || !io_binding) {
        release_status_locked(st);
        return false;
    }

    std::vector<OrtValue*> temp_vals;
    std::vector<std::vector<uint8_t>> temp_host_bufs;
    temp_vals.reserve(cs->inputs.size() + 2);
    temp_host_bufs.reserve(cs->inputs.size());

    auto cleanup_binding = [&]() {
        for (OrtValue* v : temp_vals) {
            if (v) m_api->ReleaseValue(v);
        }
        temp_vals.clear();
        if (io_binding) {
            m_api->ReleaseIoBinding(io_binding);
            io_binding = nullptr;
        }
    };

    // Bind ALL N model inputs dynamically
    for (size_t i = 0; i < cs->inputs.size(); ++i) {
        const auto& td = cs->inputs[i];
        OrtValue* val = nullptr;
        bool own_val = true;

        if (static_cast<int>(i) == cs->primary_in_idx) {
            const int64_t shape[4] = { 1, static_cast<int64_t>(in_c), static_cast<int64_t>(in_h), static_cast<int64_t>(in_w) };
            const size_t bytes = static_cast<size_t>(in0_elems) * elem_size_bytes(td.elem_type);
            st = m_api->CreateTensorWithDataAsOrtValue(
                m_dml_mem_info, m_in_ch[0].dml_gpu_alloc, bytes,
                shape, 4, td.elem_type, &val);
        } else if (static_cast<int>(i) == cs->secondary_in_idx) {
            if (!has_secondary_in || !m_in_ch[1].dml_gpu_alloc) {
                cleanup_binding();
                return false;
            }
            const uint32_t sc = (std::max)(sec_c, 1u);
            const int64_t shape[4] = { 1, static_cast<int64_t>(sc), static_cast<int64_t>(in_h), static_cast<int64_t>(in_w) };
            const size_t bytes = static_cast<size_t>(sc) * static_cast<size_t>(in_h) * static_cast<size_t>(in_w) * elem_size_bytes(td.elem_type);
            st = m_api->CreateTensorWithDataAsOrtValue(
                m_dml_mem_info, m_in_ch[1].dml_gpu_alloc, bytes,
                shape, 4, td.elem_type, &val);
        } else if (td.role >= TensorRole::RecurrentIn0 && td.role <= TensorRole::RecurrentIn3) {
            const size_t ridx = static_cast<size_t>(td.role) - static_cast<size_t>(TensorRole::RecurrentIn0);
            if (rec_in_bundle && rec_in_bundle->gpu_states[ridx]) {
                val = rec_in_bundle->gpu_states[ridx];
                own_val = false;
                st = nullptr;
            } else {
                // Initial frame zero tensor: [1,1,1,1] for dynamic RVM or exact static shape
                std::vector<int64_t> rshape = td.dims.empty() ? std::vector<int64_t>{ 1, 1, 1, 1 } : td.dims;
                size_t elems = 1;
                for (auto& d : rshape) {
                    if (d <= 0) d = 1;
                    elems *= static_cast<size_t>(d);
                }
                temp_host_bufs.emplace_back(elems * elem_size_bytes(td.elem_type), 0u);
                st = m_api->CreateTensorWithDataAsOrtValue(
                    m_cpu_mem_info, temp_host_bufs.back().data(), temp_host_bufs.back().size(),
                    rshape.data(), rshape.size(), td.elem_type, &val);
            }
        } else if (td.role == TensorRole::DownsampleRatio) {
            float ds = extras.downsample_ratio;
            if (ds <= 0.0f) {
                ds = std::clamp(512.0f / static_cast<float>((std::max)(in_w, in_h)), 0.125f, 1.0f);
            }
            std::vector<int64_t> sh = td.dims.empty() ? std::vector<int64_t>{ 1 } : td.dims;
            for (auto& d : sh) { if (d <= 0) d = 1; }
            temp_host_bufs.emplace_back();
            write_typed_values(temp_host_bufs.back(), td.elem_type, &ds, 1);
            st = m_api->CreateTensorWithDataAsOrtValue(
                m_cpu_mem_info, temp_host_bufs.back().data(), temp_host_bufs.back().size(),
                sh.data(), sh.size(), td.elem_type, &val);
        } else if (td.role == TensorRole::Timestep) {
            float tval = std::clamp(extras.timestep, 0.0f, 1.0f);
            std::vector<int64_t> sh = td.dims;
            if (sh.empty()) sh = { 1 };
            size_t elems = 1;
            for (size_t di = 0; di < sh.size(); ++di) {
                if (sh[di] <= 0) {
                    if (sh.size() == 4 && di == 2) sh[di] = static_cast<int64_t>(in_h);
                    else if (sh.size() == 4 && di == 3) sh[di] = static_cast<int64_t>(in_w);
                    else sh[di] = 1;
                }
                elems *= static_cast<size_t>(sh[di]);
            }
            std::vector<float> tmp_f(elems, tval);
            temp_host_bufs.emplace_back();
            write_typed_values(temp_host_bufs.back(), td.elem_type, tmp_f.data(), elems);
            st = m_api->CreateTensorWithDataAsOrtValue(
                m_cpu_mem_info, temp_host_bufs.back().data(), temp_host_bufs.back().size(),
                sh.data(), sh.size(), td.elem_type, &val);
        } else if (td.role == TensorRole::PointCoords) {
            // V08: When use_prompt == false, ignore coordinates/box completely and pass neutral SAM2 padding (0,0)
            std::vector<float> coords;
            int64_t npts = 1;
            if (extras.use_prompt) {
                const float px = std::clamp(extras.prompt_x, 0.0f, 1.0f) * static_cast<float>(in_w);
                const float py = std::clamp(extras.prompt_y, 0.0f, 1.0f) * static_cast<float>(in_h);
                const bool has_box = (extras.prompt_box_w > 0.005f && extras.prompt_box_h > 0.005f);
                if (has_box) {
                    const float x0 = std::clamp(extras.prompt_x - extras.prompt_box_w * 0.5f, 0.0f, 1.0f) * static_cast<float>(in_w);
                    const float y0 = std::clamp(extras.prompt_y - extras.prompt_box_h * 0.5f, 0.0f, 1.0f) * static_cast<float>(in_h);
                    const float x1 = std::clamp(extras.prompt_x + extras.prompt_box_w * 0.5f, 0.0f, 1.0f) * static_cast<float>(in_w);
                    const float y1 = std::clamp(extras.prompt_y + extras.prompt_box_h * 0.5f, 0.0f, 1.0f) * static_cast<float>(in_h);
                    coords = { x0, y0, x1, y1 };
                    npts = 2;
                } else {
                    coords = { px, py };
                }
            } else {
                coords = { 0.0f, 0.0f };
            }
            std::vector<int64_t> sh = (td.dims.size() == 3)
                ? std::vector<int64_t>{ 1, (td.dims[1] > 0 ? td.dims[1] : npts), 2 }
                : std::vector<int64_t>{ 1, npts, 2 };
            const size_t need = static_cast<size_t>(sh[0] * sh[1] * sh[2]);
            coords.resize(need, 0.0f);
            temp_host_bufs.emplace_back();
            write_typed_values(temp_host_bufs.back(), td.elem_type, coords.data(), coords.size());
            st = m_api->CreateTensorWithDataAsOrtValue(
                m_cpu_mem_info, temp_host_bufs.back().data(), temp_host_bufs.back().size(),
                sh.data(), sh.size(), td.elem_type, &val);
        } else if (td.role == TensorRole::PointLabels) {
            // V08: When use_prompt == false, pass neutral SAM2 ignored/padding label (-1) so label/coords have zero effect!
            std::vector<float> labels;
            if (extras.use_prompt) {
                const bool has_box = (extras.prompt_box_w > 0.005f && extras.prompt_box_h > 0.005f);
                labels = has_box
                    ? std::vector<float>{ 2.0f, 3.0f } // SAM2 official top-left=2, bottom-right=3 box labels
                    : std::vector<float>{ extras.prompt_label >= 0.5f ? 1.0f : 0.0f };
            } else {
                labels = { -1.0f };
            }
            const int64_t npts = static_cast<int64_t>(labels.size());
            std::vector<int64_t> sh = (td.dims.size() == 2)
                ? std::vector<int64_t>{ 1, (td.dims[1] > 0 ? td.dims[1] : npts) }
                : std::vector<int64_t>{ 1, npts };
            const size_t need = static_cast<size_t>(sh[0] * sh[1]);
            labels.resize(need, -1.0f);
            temp_host_bufs.emplace_back();
            write_typed_values(temp_host_bufs.back(), td.elem_type, labels.data(), labels.size());
            st = m_api->CreateTensorWithDataAsOrtValue(
                m_cpu_mem_info, temp_host_bufs.back().data(), temp_host_bufs.back().size(),
                sh.data(), sh.size(), td.elem_type, &val);
        } else if (td.role == TensorRole::BoxPrompt) {
            float box[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
            if (extras.use_prompt) {
                const float hw = (std::max)(extras.prompt_box_w * 0.5f, 0.1f);
                const float hh = (std::max)(extras.prompt_box_h * 0.5f, 0.1f);
                box[0] = std::clamp(extras.prompt_x - hw, 0.0f, 1.0f) * static_cast<float>(in_w);
                box[1] = std::clamp(extras.prompt_y - hh, 0.0f, 1.0f) * static_cast<float>(in_h);
                box[2] = std::clamp(extras.prompt_x + hw, 0.0f, 1.0f) * static_cast<float>(in_w);
                box[3] = std::clamp(extras.prompt_y + hh, 0.0f, 1.0f) * static_cast<float>(in_h);
            }
            std::vector<int64_t> sh = { 1, 4 };
            temp_host_bufs.emplace_back();
            write_typed_values(temp_host_bufs.back(), td.elem_type, box, 4);
            st = m_api->CreateTensorWithDataAsOrtValue(
                m_cpu_mem_info, temp_host_bufs.back().data(), temp_host_bufs.back().size(),
                sh.data(), sh.size(), td.elem_type, &val);
        } else {
            // Safe zero-filled generic input binding
            std::vector<int64_t> sh = td.dims.empty() ? std::vector<int64_t>{ 1 } : td.dims;
            size_t elems = 1;
            for (auto& d : sh) {
                if (d <= 0) d = 1;
                elems *= static_cast<size_t>(d);
            }
            temp_host_bufs.emplace_back(elems * elem_size_bytes(td.elem_type), 0u);
            st = m_api->CreateTensorWithDataAsOrtValue(
                m_cpu_mem_info, temp_host_bufs.back().data(), temp_host_bufs.back().size(),
                sh.data(), sh.size(), td.elem_type, &val);
        }

        if (st || !val) {
            release_status_locked(st);
            cleanup_binding();
            return false;
        }
        if (own_val) temp_vals.push_back(val);

        st = m_api->BindInput(io_binding, td.name.c_str(), val);
        if (st) {
            release_status_locked(st);
            cleanup_binding();
            return false;
        }
    }

    // Decide primary output slot (matte 'pha' for RVM matting, otherwise primary output)
    const int chosen_out_idx = (extras.prefer_matte_output && cs->matte_out_idx >= 0)
        ? cs->matte_out_idx : cs->primary_out_idx;

    const auto& chosen_td = cs->outputs[static_cast<size_t>(chosen_out_idx)];
    const bool chosen_is_fp16 = (chosen_td.elem_type == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16);
    bool prebound_primary_out = false;
    uint32_t pre_out_c = 1, pre_out_h = in_h, pre_out_w = in_w;
    OrtValue* prebound_out_val = nullptr;

    if (chosen_td.dims.size() == 4) {
        const bool static_hw = (chosen_td.dims[2] > 0 && chosen_td.dims[3] > 0);
        const bool cached_hw = (cs->cached_in_w == in_w && cs->cached_in_h == in_h &&
                                cs->cached_out_w > 0 && cs->cached_out_h > 0 && cs->cached_out_c > 0);
        if (static_hw || cached_hw) {
            if (static_hw) {
                const int64_t dc = (chosen_td.dims[1] > 0 && chosen_td.dims[1] <= 4)
                    ? chosen_td.dims[1]
                    : ((chosen_td.role == TensorRole::AlphaMatteOutput) ? 1 : static_cast<int64_t>(in_c));
                pre_out_c = static_cast<uint32_t>(dc);
                pre_out_h = static_cast<uint32_t>(chosen_td.dims[2]);
                pre_out_w = static_cast<uint32_t>(chosen_td.dims[3]);
            } else {
                pre_out_c = cs->cached_out_c;
                pre_out_h = cs->cached_out_h;
                pre_out_w = cs->cached_out_w;
            }
            const uint32_t out_elems = pre_out_c * pre_out_h * pre_out_w;
            if (ensure_interop_channel_locked(d3d_dev, m_out_ch, out_elems, chosen_is_fp16)) {
                const int64_t osh[4] = { 1, static_cast<int64_t>(pre_out_c), static_cast<int64_t>(pre_out_h), static_cast<int64_t>(pre_out_w) };
                st = m_api->CreateTensorWithDataAsOrtValue(
                    m_dml_mem_info, m_out_ch.dml_gpu_alloc,
                    static_cast<size_t>(out_elems) * elem_size_bytes(chosen_td.elem_type),
                    osh, 4, chosen_td.elem_type, &prebound_out_val);
                if (!st && prebound_out_val) {
                    temp_vals.push_back(prebound_out_val);
                } else {
                    release_status_locked(st);
                    prebound_out_val = nullptr;
                }
            }
        }
    }

    // Bind ALL M outputs in EXACT 0..M-1 order so GetBoundOutputValues[i] maps 1-to-1 to cs->outputs[i]!
    for (size_t i = 0; i < cs->outputs.size(); ++i) {
        if (static_cast<int>(i) == chosen_out_idx && prebound_out_val) {
            st = m_api->BindOutput(io_binding, cs->outputs[i].name.c_str(), prebound_out_val);
            if (!st) {
                prebound_primary_out = true;
                continue;
            }
            release_status_locked(st);
        }
        st = m_api->BindOutputToDevice(io_binding, cs->outputs[i].name.c_str(), m_dml_mem_info);
        if (st) {
            release_status_locked(st);
            cleanup_binding();
            return false;
        }
    }

    // 5. Execute ONNX model 100% on GPU via DirectML Command Queue!
    st = m_api->RunWithBinding(cs->session, nullptr, io_binding);
    if (st) {
        release_status_locked(st);
        cleanup_binding();
        return false;
    }

    // 6. Retrieve GPU output values (extract dynamic output D3D12 resource + capture RVM r1o..r4o!)
    OrtAllocator* def_alloc = nullptr;
    st = m_api->GetAllocatorWithDefaultOptions(&def_alloc);
    if (st || !def_alloc) {
        release_status_locked(st);
        cleanup_binding();
        return false;
    }

    OrtValue** bound_outs = nullptr;
    size_t bound_cnt = 0;
    st = m_api->GetBoundOutputValues(io_binding, def_alloc, &bound_outs, &bound_cnt);
    if (st || !bound_outs || bound_cnt != cs->outputs.size()) {
        release_status_locked(st);
        if (bound_outs) {
            for (size_t i = 0; i < bound_cnt; ++i) {
                if (bound_outs[i]) m_api->ReleaseValue(bound_outs[i]);
            }
            release_status_locked(m_api->AllocatorFree(def_alloc, bound_outs));
        }
        cleanup_binding();
        return false;
    }

    // Helper to extract shape from any OrtValue
    auto parse_out_shape = [&](OrtValue* v, uint32_t& oc, uint32_t& oh, uint32_t& ow, int& et) -> bool {
        OrtTensorTypeAndShapeInfo* info = nullptr;
        if (OrtStatus* s = m_api->GetTensorTypeAndShape(v, &info)) { release_status_locked(s); return false; }
        if (!info) return false;
        size_t rk = 0;
        release_status_locked(m_api->GetTensorElementType(info, &et));
        release_status_locked(m_api->GetDimensionsCount(info, &rk));
        std::vector<int64_t> dm(rk, 1);
        if (rk > 0) release_status_locked(m_api->GetDimensions(info, dm.data(), rk));
        m_api->ReleaseTensorTypeAndShapeInfo(info);
        if (rk == 4) { oc = static_cast<uint32_t>(dm[1]); oh = static_cast<uint32_t>(dm[2]); ow = static_cast<uint32_t>(dm[3]); }
        else if (rk == 3) { oc = 1u; oh = static_cast<uint32_t>(dm[1]); ow = static_cast<uint32_t>(dm[2]); }
        else if (rk == 2) { oc = 1u; oh = static_cast<uint32_t>(dm[0]); ow = static_cast<uint32_t>(dm[1]); }
        else return false;
        return (oc >= 1u && oc <= 4u && oh >= 1u && oh <= 8192u && ow >= 1u && ow <= 8192u);
    };

    uint32_t out_c = pre_out_c, out_h = pre_out_h, out_w = pre_out_w;
    int out_et = chosen_td.elem_type;
    bool copy_ok = false;

    // Store new GPU recurrent states (RVM r1o..r4o) cleanly on GPU!
    std::array<OrtValue*, 4> next_rec{};
    bool got_any_rec = false;

    for (size_t i = 0; i < bound_cnt; ++i) {
        const auto role = cs->outputs[i].role;
        if (role >= TensorRole::RecurrentOut0 && role <= TensorRole::RecurrentOut3) {
            const size_t ridx = static_cast<size_t>(role) - static_cast<size_t>(TensorRole::RecurrentOut0);
            next_rec[ridx] = bound_outs[i];
            bound_outs[i]  = nullptr; // ownership transferred!
            got_any_rec    = true;
            continue;
        }
        if (static_cast<int>(i) == chosen_out_idx) {
            if (parse_out_shape(bound_outs[i], out_c, out_h, out_w, out_et)) {
                const bool out_fp16 = (out_et == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16);
                const uint32_t out_elems = out_c * out_h * out_w;
                if (prebound_primary_out) {
                    const uint32_t owords = out_fp16 ? ((out_elems + 1u) >> 1u) : out_elems;
                    const uint32_t orows  = (std::max)(div_ceil_u32(owords, m_out_ch.packed_tex_w), 1u);
                    copy_ok = record_and_submit_d3d12_copy_locked(
                        m_out_ch.d3d12_dml_buf.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                        m_out_ch.d3d12_shared_tex.Get(), D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COMMON,
                        false, m_out_ch.packed_tex_w, orows);
                } else if (m_dml_api->GetD3D12ResourceFromAllocation && cs->dml_allocator &&
                           ensure_interop_channel_locked(d3d_dev, m_out_ch, out_elems, out_fp16)) {
                    void* dml_ptr = nullptr;
                    if (OrtStatus* ms = m_api->GetTensorMutableData(bound_outs[i], &dml_ptr); !ms && dml_ptr) {
                        Microsoft::WRL::ComPtr<ID3D12Resource> dml_out_res;
                        if (OrtStatus* gs = m_dml_api->GetD3D12ResourceFromAllocation(cs->dml_allocator, dml_ptr, dml_out_res.GetAddressOf());
                            !gs && dml_out_res) {
                            const uint32_t owords = out_fp16 ? ((out_elems + 1u) >> 1u) : out_elems;
                            const uint32_t orows  = (std::max)(div_ceil_u32(owords, m_out_ch.packed_tex_w), 1u);
                            copy_ok = record_and_submit_d3d12_copy_locked(
                                dml_out_res.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                                m_out_ch.d3d12_shared_tex.Get(), D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COMMON,
                                false, m_out_ch.packed_tex_w, orows);
                            if (copy_ok) {
                                // V13: Ensure GPU finishes reading ORT-owned dynamic allocation before ReleaseValue() returns it to ORT arena!
                                if (!drain_d3d12_queue_locked()) {
                                    // Quarantine in-flight dynamic output so ORT does not recycle it while GPU copy is still in flight
                                    cs->inflight_orphans.push_back(bound_outs[i]);
                                    bound_outs[i] = nullptr;
                                    copy_ok = false;
                                } else {
                                    // Cache exact observed shape so frame 1+ uses persistent zero-wait prebound BindOutput!
                                    cs->cached_in_w  = in_w;
                                    cs->cached_in_h  = in_h;
                                    cs->cached_out_c = out_c;
                                    cs->cached_out_w = out_w;
                                    cs->cached_out_h = out_h;
                                }
                            }
                        } else {
                            release_status_locked(gs);
                        }
                    } else {
                        release_status_locked(ms);
                    }
                }
            }
        }
    }

    // Release remaining bound outputs
    for (size_t i = 0; i < bound_cnt; ++i) {
        if (bound_outs[i]) m_api->ReleaseValue(bound_outs[i]);
    }
    release_status_locked(m_api->AllocatorFree(def_alloc, bound_outs));
    cleanup_binding();

    if (!copy_ok) {
        for (size_t r = 0; r < 4; ++r) {
            if (next_rec[r]) {
                m_api->ReleaseValue(next_rec[r]);
                next_rec[r] = nullptr;
            }
        }
        return false;
    }

    // Update persistent RVM recurrent states only after GPU output succeeded!
    if (got_any_rec && rec_slot) {
        if (rec_step == RecurrentStep::Advance) {
            release_recurrent_bundle_locked(rec_slot->prev_state);
            rec_slot->prev_state = std::move(rec_slot->curr_state);
            rec_slot->curr_state.gpu_states.fill(nullptr);
            rec_slot->curr_state.has_gpu  = false;
            rec_slot->curr_state.has_host = false;
        } else if (rec_step == RecurrentStep::Redraw) {
            // Preserve prev_state so repeated redraws of the same frame start from the exact same pre-frame state
            release_recurrent_bundle_locked(rec_slot->curr_state);
        } else {
            release_recurrent_bundle_locked(rec_slot->prev_state);
            release_recurrent_bundle_locked(rec_slot->curr_state);
        }
        rec_slot->curr_state.gpu_states = next_rec;
        rec_slot->curr_state.has_gpu    = true;
        rec_slot->owner                 = extras.owner;
        rec_slot->last_frame            = extras.frame;
        rec_slot->last_w                = in_w;
        rec_slot->last_h                = in_h;
        rec_slot->last_scene_luma       = extras.scene_luma_sig;
        rec_slot->last_tick             = ++m_tick;
        rec_slot->valid                 = true;
    }

    // 7. GPU-side handoff from D3D12 -> D3D11 via shared Fence (ZERO CPU blocking wait!)
    const uint64_t d3d12_done_val = ++m_fence_val;
    if (FAILED(m_d3d12_queue->Signal(m_d3d12_fence.Get(), d3d12_done_val)) ||
        FAILED(ctx4->Wait(m_d3d11_fence.Get(), d3d12_done_val))) {
        return false;
    }

    out_res.output_view.d3d11_tex    = m_out_ch.d3d11_tex.Get();
    out_res.output_view.d3d11_srv    = m_out_ch.d3d11_srv.Get();
    out_res.output_view.d3d11_uav    = m_out_ch.d3d11_uav.Get();
    out_res.output_view.keyed_mutex  = m_out_ch.keyed_mutex.Get();
    out_res.output_view.packed_tex_w = m_out_ch.packed_tex_w;
    out_res.output_view.packed_tex_h = m_out_ch.packed_tex_h;
    out_res.output_view.elem_count   = out_c * out_h * out_w;
    out_res.output_view.is_fp16      = (out_et == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16);
    out_res.out_c                    = out_c;
    out_res.out_h                    = out_h;
    out_res.out_w                    = out_w;
    out_res.out_is_fp16              = (out_et == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16);
    out_res.used_zerocopy            = true;
    out_res.recurrent_carried        = carried_recurrent;
    out_res.archetype                = cs->archetype;

    m_last_run_zerocopy.store(true, std::memory_order_relaxed);
    m_last_active_ep.store(static_cast<uint32_t>(cs->actual_ep), std::memory_order_relaxed);
    return true;
}

bool DmlOrtEngine::run_model_cpu_fallback(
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
    float& out_p98) {
    if (!primary_in_bytes || primary_in_byte_size == 0 || model_path.empty() || in_c == 0 || in_h == 0 || in_w == 0) {
        return false;
    }

    std::lock_guard<std::mutex> lk(m_mtx);
    CachedSession* cs = get_or_create_session_locked(model_path, d3d_dev, false);
    if (!cs || !cs->session || !m_api || !m_cpu_mem_info) return false;

    // V11: RVM recurrent state continuity per owner with prev_state for same-frame redraws
    enum class RecurrentStep : uint8_t { Reset = 0, Advance = 1, Redraw = 2 };
    RecurrentStep rec_step = RecurrentStep::Reset;
    RecurrentSlot* rec_slot = nullptr;
    const RecurrentBundle* rec_in_bundle = nullptr;
    if (cs->archetype == ModelArchetype::RvmRecurrent) {
        rec_slot = &find_recurrent_slot_locked(*cs, extras.owner);
        const bool res_match  = (rec_slot->last_w == in_w && rec_slot->last_h == in_h);
        const bool scene_same = (extras.scene_luma_sig < 0.0f || rec_slot->last_scene_luma < 0.0f ||
                                 std::abs(extras.scene_luma_sig - rec_slot->last_scene_luma) < 0.35f);
        if (rec_slot->valid && !extras.reset_recurrent && res_match) {
            if (extras.frame == rec_slot->last_frame) {
                rec_step = RecurrentStep::Redraw;
                if (rec_slot->prev_state.has_host) {
                    rec_in_bundle = &rec_slot->prev_state;
                }
            } else if (extras.frame == rec_slot->last_frame + 1 && scene_same) {
                rec_step = RecurrentStep::Advance;
                if (rec_slot->curr_state.has_host) {
                    rec_in_bundle = &rec_slot->curr_state;
                }
            }
        }
    }

    std::vector<const char*> in_names;
    std::vector<OrtValue*>   in_vals;
    std::vector<std::vector<uint8_t>> host_bufs;
    in_names.reserve(cs->inputs.size());
    in_vals.reserve(cs->inputs.size());
    host_bufs.reserve(cs->inputs.size());

    auto cleanup_inputs = [&]() {
        for (OrtValue* v : in_vals) {
            if (v) m_api->ReleaseValue(v);
        }
        in_vals.clear();
    };

    for (size_t i = 0; i < cs->inputs.size(); ++i) {
        const auto& td = cs->inputs[i];
        OrtValue* val = nullptr;
        OrtStatus* st = nullptr;

        if (static_cast<int>(i) == cs->primary_in_idx) {
            const int64_t sh[4] = { 1, static_cast<int64_t>(in_c), static_cast<int64_t>(in_h), static_cast<int64_t>(in_w) };
            const size_t cnt = static_cast<size_t>(in_c) * in_h * in_w;
            const size_t need_bytes = cnt * (primary_in_fp16 ? sizeof(uint16_t) : sizeof(float));
            if (primary_in_byte_size < need_bytes) {
                cleanup_inputs();
                return false;
            }
            if (td.elem_type == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16 && primary_in_fp16) {
                st = m_api->CreateTensorWithDataAsOrtValue(
                    m_cpu_mem_info, const_cast<void*>(primary_in_bytes), cnt * sizeof(uint16_t),
                    sh, 4, ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16, &val);
            } else if (td.elem_type == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT && !primary_in_fp16) {
                st = m_api->CreateTensorWithDataAsOrtValue(
                    m_cpu_mem_info, const_cast<void*>(primary_in_bytes), cnt * sizeof(float),
                    sh, 4, ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT, &val);
            } else if (td.elem_type == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16) {
                host_bufs.emplace_back(cnt * sizeof(uint16_t));
                convert_fp32_to_fp16_simd(static_cast<const float*>(primary_in_bytes),
                                          reinterpret_cast<uint16_t*>(host_bufs.back().data()), cnt);
                st = m_api->CreateTensorWithDataAsOrtValue(
                    m_cpu_mem_info, host_bufs.back().data(), host_bufs.back().size(),
                    sh, 4, ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16, &val);
            } else {
                host_bufs.emplace_back(cnt * sizeof(float));
                float mn = 0.0f, mx = 1.0f;
                convert_fp16_to_fp32_sanitize_simd(static_cast<const uint16_t*>(primary_in_bytes),
                                                   reinterpret_cast<float*>(host_bufs.back().data()), cnt, mn, mx);
                st = m_api->CreateTensorWithDataAsOrtValue(
                    m_cpu_mem_info, host_bufs.back().data(), host_bufs.back().size(),
                    sh, 4, ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT, &val);
            }
        } else if (static_cast<int>(i) == cs->secondary_in_idx) {
            // V12: Required secondary input (RIFE img1 or LaMa mask) must be present; never feed silent zeros!
            const uint32_t sc = (std::max)(sec_c, 1u);
            const int64_t sh[4] = { 1, static_cast<int64_t>(sc), static_cast<int64_t>(in_h), static_cast<int64_t>(in_w) };
            const size_t cnt = static_cast<size_t>(sc) * in_h * in_w;
            const size_t need_bytes = cnt * (secondary_in_fp16 ? sizeof(uint16_t) : sizeof(float));
            if (!secondary_in_bytes || secondary_in_byte_size < need_bytes) {
                cleanup_inputs();
                return false;
            }
            if (td.elem_type == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16 && secondary_in_fp16) {
                st = m_api->CreateTensorWithDataAsOrtValue(
                    m_cpu_mem_info, const_cast<void*>(secondary_in_bytes), cnt * sizeof(uint16_t),
                    sh, 4, ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16, &val);
            } else if (td.elem_type == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT && !secondary_in_fp16) {
                st = m_api->CreateTensorWithDataAsOrtValue(
                    m_cpu_mem_info, const_cast<void*>(secondary_in_bytes), cnt * sizeof(float),
                    sh, 4, ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT, &val);
            } else if (td.elem_type == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16) {
                host_bufs.emplace_back(cnt * sizeof(uint16_t));
                convert_fp32_to_fp16_simd(static_cast<const float*>(secondary_in_bytes),
                                          reinterpret_cast<uint16_t*>(host_bufs.back().data()), cnt);
                st = m_api->CreateTensorWithDataAsOrtValue(
                    m_cpu_mem_info, host_bufs.back().data(), host_bufs.back().size(),
                    sh, 4, ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16, &val);
            } else {
                host_bufs.emplace_back(cnt * sizeof(float));
                float mn = 0.0f, mx = 1.0f;
                convert_fp16_to_fp32_sanitize_simd(static_cast<const uint16_t*>(secondary_in_bytes),
                                                   reinterpret_cast<float*>(host_bufs.back().data()), cnt, mn, mx);
                st = m_api->CreateTensorWithDataAsOrtValue(
                    m_cpu_mem_info, host_bufs.back().data(), host_bufs.back().size(),
                    sh, 4, ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT, &val);
            }
        } else if (td.role >= TensorRole::RecurrentIn0 && td.role <= TensorRole::RecurrentIn3) {
            const size_t ridx = static_cast<size_t>(td.role) - static_cast<size_t>(TensorRole::RecurrentIn0);
            if (rec_in_bundle && !rec_in_bundle->host_bytes[ridx].empty() && !rec_in_bundle->host_shapes[ridx].empty()) {
                st = m_api->CreateTensorWithDataAsOrtValue(
                    m_cpu_mem_info,
                    const_cast<uint8_t*>(rec_in_bundle->host_bytes[ridx].data()),
                    rec_in_bundle->host_bytes[ridx].size(),
                    rec_in_bundle->host_shapes[ridx].data(),
                    rec_in_bundle->host_shapes[ridx].size(),
                    rec_in_bundle->host_dtypes[ridx], &val);
            } else {
                std::vector<int64_t> sh = td.dims.empty() ? std::vector<int64_t>{ 1, 1, 1, 1 } : td.dims;
                size_t elems = 1;
                for (auto& d : sh) { if (d <= 0) d = 1; elems *= static_cast<size_t>(d); }
                host_bufs.emplace_back(elems * elem_size_bytes(td.elem_type), 0u);
                st = m_api->CreateTensorWithDataAsOrtValue(
                    m_cpu_mem_info, host_bufs.back().data(), host_bufs.back().size(),
                    sh.data(), sh.size(), td.elem_type, &val);
            }
        } else if (td.role == TensorRole::DownsampleRatio) {
            float ds = (extras.downsample_ratio > 0.0f) ? extras.downsample_ratio
                : std::clamp(512.0f / static_cast<float>((std::max)(in_w, in_h)), 0.125f, 1.0f);
            std::vector<int64_t> sh = td.dims.empty() ? std::vector<int64_t>{ 1 } : td.dims;
            for (auto& d : sh) { if (d <= 0) d = 1; }
            host_bufs.emplace_back();
            write_typed_values(host_bufs.back(), td.elem_type, &ds, 1);
            st = m_api->CreateTensorWithDataAsOrtValue(
                m_cpu_mem_info, host_bufs.back().data(), host_bufs.back().size(),
                sh.data(), sh.size(), td.elem_type, &val);
        } else if (td.role == TensorRole::Timestep) {
            float tval = std::clamp(extras.timestep, 0.0f, 1.0f);
            std::vector<int64_t> sh = td.dims.empty() ? std::vector<int64_t>{ 1 } : td.dims;
            size_t elems = 1;
            for (size_t di = 0; di < sh.size(); ++di) {
                if (sh[di] <= 0) {
                    if (sh.size() == 4 && di == 2) sh[di] = static_cast<int64_t>(in_h);
                    else if (sh.size() == 4 && di == 3) sh[di] = static_cast<int64_t>(in_w);
                    else sh[di] = 1;
                }
                elems *= static_cast<size_t>(sh[di]);
            }
            std::vector<float> tmp_f(elems, tval);
            host_bufs.emplace_back();
            write_typed_values(host_bufs.back(), td.elem_type, tmp_f.data(), elems);
            st = m_api->CreateTensorWithDataAsOrtValue(
                m_cpu_mem_info, host_bufs.back().data(), host_bufs.back().size(),
                sh.data(), sh.size(), td.elem_type, &val);
        } else if (td.role == TensorRole::PointCoords) {
            // V08: When use_prompt == false, pass neutral SAM2 padding (0,0) ignoring coordinates/box
            std::vector<float> coords;
            int64_t npts = 1;
            if (extras.use_prompt) {
                const float px = std::clamp(extras.prompt_x, 0.0f, 1.0f) * static_cast<float>(in_w);
                const float py = std::clamp(extras.prompt_y, 0.0f, 1.0f) * static_cast<float>(in_h);
                const bool has_box = (extras.prompt_box_w > 0.005f && extras.prompt_box_h > 0.005f);
                if (has_box) {
                    coords = {
                        std::clamp(extras.prompt_x - extras.prompt_box_w * 0.5f, 0.0f, 1.0f) * static_cast<float>(in_w),
                        std::clamp(extras.prompt_y - extras.prompt_box_h * 0.5f, 0.0f, 1.0f) * static_cast<float>(in_h),
                        std::clamp(extras.prompt_x + extras.prompt_box_w * 0.5f, 0.0f, 1.0f) * static_cast<float>(in_w),
                        std::clamp(extras.prompt_y + extras.prompt_box_h * 0.5f, 0.0f, 1.0f) * static_cast<float>(in_h)
                    };
                    npts = 2;
                } else {
                    coords = { px, py };
                }
            } else {
                coords = { 0.0f, 0.0f };
            }
            std::vector<int64_t> sh = { 1, (td.dims.size() == 3 && td.dims[1] > 0) ? td.dims[1] : npts, 2 };
            coords.resize(static_cast<size_t>(sh[0] * sh[1] * sh[2]), 0.0f);
            host_bufs.emplace_back();
            write_typed_values(host_bufs.back(), td.elem_type, coords.data(), coords.size());
            st = m_api->CreateTensorWithDataAsOrtValue(
                m_cpu_mem_info, host_bufs.back().data(), host_bufs.back().size(),
                sh.data(), sh.size(), td.elem_type, &val);
        } else if (td.role == TensorRole::PointLabels) {
            // V08: When use_prompt == false, pass neutral SAM2 ignored/padding label (-1)
            std::vector<float> labels;
            if (extras.use_prompt) {
                const bool has_box = (extras.prompt_box_w > 0.005f && extras.prompt_box_h > 0.005f);
                labels = has_box
                    ? std::vector<float>{ 2.0f, 3.0f }
                    : std::vector<float>{ extras.prompt_label >= 0.5f ? 1.0f : 0.0f };
            } else {
                labels = { -1.0f };
            }
            const int64_t npts = static_cast<int64_t>(labels.size());
            std::vector<int64_t> sh = { 1, (td.dims.size() == 2 && td.dims[1] > 0) ? td.dims[1] : npts };
            labels.resize(static_cast<size_t>(sh[0] * sh[1]), -1.0f);
            host_bufs.emplace_back();
            write_typed_values(host_bufs.back(), td.elem_type, labels.data(), labels.size());
            st = m_api->CreateTensorWithDataAsOrtValue(
                m_cpu_mem_info, host_bufs.back().data(), host_bufs.back().size(),
                sh.data(), sh.size(), td.elem_type, &val);
        } else if (td.role == TensorRole::BoxPrompt) {
            float box[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
            if (extras.use_prompt) {
                const float hw = (std::max)(extras.prompt_box_w * 0.5f, 0.1f);
                const float hh = (std::max)(extras.prompt_box_h * 0.5f, 0.1f);
                box[0] = std::clamp(extras.prompt_x - hw, 0.0f, 1.0f) * static_cast<float>(in_w);
                box[1] = std::clamp(extras.prompt_y - hh, 0.0f, 1.0f) * static_cast<float>(in_h);
                box[2] = std::clamp(extras.prompt_x + hw, 0.0f, 1.0f) * static_cast<float>(in_w);
                box[3] = std::clamp(extras.prompt_y + hh, 0.0f, 1.0f) * static_cast<float>(in_h);
            }
            std::vector<int64_t> sh = { 1, 4 };
            host_bufs.emplace_back();
            write_typed_values(host_bufs.back(), td.elem_type, box, 4);
            st = m_api->CreateTensorWithDataAsOrtValue(
                m_cpu_mem_info, host_bufs.back().data(), host_bufs.back().size(),
                sh.data(), sh.size(), td.elem_type, &val);
        } else {
            std::vector<int64_t> sh = td.dims.empty() ? std::vector<int64_t>{ 1 } : td.dims;
            size_t elems = 1;
            for (auto& d : sh) { if (d <= 0) d = 1; elems *= static_cast<size_t>(d); }
            host_bufs.emplace_back(elems * elem_size_bytes(td.elem_type), 0u);
            st = m_api->CreateTensorWithDataAsOrtValue(
                m_cpu_mem_info, host_bufs.back().data(), host_bufs.back().size(),
                sh.data(), sh.size(), td.elem_type, &val);
        }

        if (st || !val) {
            release_status_locked(st);
            cleanup_inputs();
            return false;
        }
        in_names.push_back(td.name.c_str());
        in_vals.push_back(val);
    }

    std::vector<const char*> out_names;
    out_names.reserve(cs->outputs.size());
    for (const auto& otd : cs->outputs) out_names.push_back(otd.name.c_str());
    std::vector<OrtValue*> out_vals(cs->outputs.size(), nullptr);

    OrtStatus* st = m_api->Run(
        cs->session, nullptr,
        in_names.data(), in_vals.data(), in_vals.size(),
        out_names.data(), out_names.size(), out_vals.data());
    cleanup_inputs();

    auto cleanup_outputs = [&]() {
        for (OrtValue* v : out_vals) {
            if (v) m_api->ReleaseValue(v);
        }
        out_vals.clear();
    };

    if (st) {
        release_status_locked(st);
        cleanup_outputs();
        return false;
    }

    const int chosen_out_idx = (extras.prefer_matte_output && cs->matte_out_idx >= 0)
        ? cs->matte_out_idx : cs->primary_out_idx;

    bool got_primary = false;
    bool got_rec     = false;
    RecurrentBundle next_host_rec{};

    for (size_t i = 0; i < out_vals.size(); ++i) {
        OrtValue* ov = out_vals[i];
        if (!ov) continue;

        OrtTensorTypeAndShapeInfo* oinfo = nullptr;
        if (OrtStatus* s = m_api->GetTensorTypeAndShape(ov, &oinfo); s || !oinfo) {
            release_status_locked(s);
            continue;
        }
        int oet = ONNX_TENSOR_ELEMENT_DATA_TYPE_UNDEFINED;
        size_t orank = 0;
        size_t oelem = 0;
        release_status_locked(m_api->GetTensorElementType(oinfo, &oet));
        release_status_locked(m_api->GetDimensionsCount(oinfo, &orank));
        release_status_locked(m_api->GetTensorShapeElementCount(oinfo, &oelem));
        std::vector<int64_t> odims(orank, 1);
        if (orank > 0) release_status_locked(m_api->GetDimensions(oinfo, odims.data(), orank));
        m_api->ReleaseTensorTypeAndShapeInfo(oinfo);

        void* raw_ptr = nullptr;
        if (OrtStatus* s = m_api->GetTensorMutableData(ov, &raw_ptr); s || !raw_ptr || oelem == 0) {
            release_status_locked(s);
            continue;
        }

        const auto role = cs->outputs[i].role;
        if (role >= TensorRole::RecurrentOut0 && role <= TensorRole::RecurrentOut3) {
            const size_t ridx = static_cast<size_t>(role) - static_cast<size_t>(TensorRole::RecurrentOut0);
            const size_t nbytes = oelem * elem_size_bytes(oet);
            next_host_rec.host_bytes[ridx].resize(nbytes);
            std::memcpy(next_host_rec.host_bytes[ridx].data(), raw_ptr, nbytes);
            next_host_rec.host_shapes[ridx] = std::move(odims);
            next_host_rec.host_dtypes[ridx] = oet;
            next_host_rec.has_host = true;
            got_rec = true;
            continue;
        }

        if (static_cast<int>(i) == chosen_out_idx) {
            int64_t rc = 1, rh = 0, rw = 0;
            if (orank == 4) { rc = odims[1]; rh = odims[2]; rw = odims[3]; }
            else if (orank == 3) { rc = 1; rh = odims[1]; rw = odims[2]; }
            else if (orank == 2) { rc = 1; rh = odims[0]; rw = odims[1]; }
            if (rc < 1 || rc > 4 || rh < 1 || rh > 8192 || rw < 1 || rw > 8192) continue;

            out_c = static_cast<uint32_t>(rc);
            out_h = static_cast<uint32_t>(rh);
            out_w = static_cast<uint32_t>(rw);
            const size_t expected = static_cast<size_t>(out_c) * out_h * out_w;
            const size_t copy_n   = (std::min)(expected, oelem);

            auto& range_tracker = find_range_slot_locked(*cs, extras.owner);
            if (oet == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16) {
                out_is_fp16 = true;
                out_packed_bytes.assign(align_up_u64(expected * sizeof(uint16_t), 4ULL), 0u);
                std::memcpy(out_packed_bytes.data(), raw_ptr, copy_n * sizeof(uint16_t));
                float p02 = 0.0f, p98 = 1.0f;
                compute_robust_percentiles_fp16(reinterpret_cast<const uint16_t*>(out_packed_bytes.data()), copy_n, p02, p98);
                range_tracker.update(extras.frame, out_w, out_h, p02, p98, 0.15f, extras.reset_recurrent);
                range_tracker.last_tick = ++m_tick;
                out_p02 = range_tracker.ema_low;
                out_p98 = range_tracker.ema_high;
                got_primary = true;
            } else if (oet == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT) {
                out_is_fp16 = false;
                out_packed_bytes.assign(expected * sizeof(float), 0u);
                float rmin = 0.0f, rmax = 1.0f;
                sanitize_fp32_minmax_simd(static_cast<const float*>(raw_ptr),
                                          reinterpret_cast<float*>(out_packed_bytes.data()), copy_n, rmin, rmax);
                float p02 = rmin, p98 = rmax;
                compute_robust_percentiles_fp32(reinterpret_cast<const float*>(out_packed_bytes.data()), copy_n, rmin, rmax, p02, p98);
                range_tracker.update(extras.frame, out_w, out_h, p02, p98, 0.15f, extras.reset_recurrent);
                range_tracker.last_tick = ++m_tick;
                out_p02 = range_tracker.ema_low;
                out_p98 = range_tracker.ema_high;
                got_primary = true;
            }
        }
    }

    cleanup_outputs();

    if (got_primary && got_rec && rec_slot) {
        if (rec_step == RecurrentStep::Advance) {
            release_recurrent_bundle_locked(rec_slot->prev_state);
            rec_slot->prev_state = std::move(rec_slot->curr_state);
            rec_slot->curr_state.gpu_states.fill(nullptr);
            rec_slot->curr_state.has_gpu  = false;
            rec_slot->curr_state.has_host = false;
        } else if (rec_step == RecurrentStep::Redraw) {
            release_recurrent_bundle_locked(rec_slot->curr_state);
        } else {
            release_recurrent_bundle_locked(rec_slot->prev_state);
            release_recurrent_bundle_locked(rec_slot->curr_state);
        }
        rec_slot->curr_state      = std::move(next_host_rec);
        rec_slot->owner           = extras.owner;
        rec_slot->last_frame      = extras.frame;
        rec_slot->last_w          = in_w;
        rec_slot->last_h          = in_h;
        rec_slot->last_scene_luma = extras.scene_luma_sig;
        rec_slot->last_tick       = ++m_tick;
        rec_slot->valid           = true;
    }

    if (got_primary) {
        m_last_run_zerocopy.store(false, std::memory_order_relaxed);
        m_last_active_ep.store(static_cast<uint32_t>(cs->actual_ep), std::memory_order_relaxed);
    }
    return got_primary;
}

uint64_t DmlOrtEngine::evict_transient_resources(bool hard_evict) {
    std::lock_guard<std::mutex> lk(m_mtx);
    const uint64_t before = m_interop_vram_bytes;

    drain_d3d12_queue_locked();
    release_interop_channel_locked(m_in_ch[0]);
    release_interop_channel_locked(m_in_ch[1]);
    release_interop_channel_locked(m_out_ch);

    if (hard_evict) {
        for (auto& cs : m_sessions) {
            release_session_locked(*cs);
        }
        m_sessions.clear();
        release_d3d12_bridge_locked();
    } else if (m_sessions.size() > 1) {
        auto oldest = m_sessions.begin();
        for (auto it = m_sessions.begin(); it != m_sessions.end(); ++it) {
            if ((*it)->last_tick < (*oldest)->last_tick) oldest = it;
        }
        release_session_locked(**oldest);
        m_sessions.erase(oldest);
    }

    return (before >= m_interop_vram_bytes) ? (before - m_interop_vram_bytes) : 0ULL;
}

void DmlOrtEngine::clear_sessions() {
    std::lock_guard<std::mutex> lk(m_mtx);
    drain_d3d12_queue_locked();
    for (auto& cs : m_sessions) {
        release_session_locked(*cs);
    }
    m_sessions.clear();
    release_interop_channel_locked(m_in_ch[0]);
    release_interop_channel_locked(m_in_ch[1]);
    release_interop_channel_locked(m_out_ch);
}

uint64_t DmlOrtEngine::interop_vram_bytes() const {
    std::lock_guard<std::mutex> lk(m_mtx);
    return m_interop_vram_bytes;
}

void DmlOrtEngine::shutdown() {
    std::lock_guard<std::mutex> lk(m_mtx);
    release_d3d12_bridge_locked();

    for (auto& cs : m_sessions) {
        release_session_locked(*cs);
    }
    m_sessions.clear();

    if (m_dml_mem_info && m_api && m_api->ReleaseMemoryInfo) {
        m_api->ReleaseMemoryInfo(m_dml_mem_info);
        m_dml_mem_info = nullptr;
    }
    if (m_cpu_mem_info && m_api && m_api->ReleaseMemoryInfo) {
        m_api->ReleaseMemoryInfo(m_cpu_mem_info);
        m_cpu_mem_info = nullptr;
    }
    if (m_env && m_api && m_api->ReleaseEnv) {
        m_api->ReleaseEnv(m_env);
        m_env = nullptr;
    }
    m_api             = nullptr;
    m_dml_api         = nullptr;
    m_api_version     = 0;
    m_fn_append_dml   = nullptr;
    m_fn_d3d12_create = nullptr;
    m_fn_dml_create   = nullptr;

    if (m_h_ort) {
        FreeLibrary(m_h_ort);
        m_h_ort = nullptr;
    }
    if (m_h_directml) {
        FreeLibrary(m_h_directml);
        m_h_directml = nullptr;
    }
    if (m_h_d3d12) {
        FreeLibrary(m_h_d3d12);
        m_h_d3d12 = nullptr;
    }
    if (m_h_dxgi) {
        FreeLibrary(m_h_dxgi);
        m_h_dxgi = nullptr;
    }
    m_probed = false;
}

} // namespace sai

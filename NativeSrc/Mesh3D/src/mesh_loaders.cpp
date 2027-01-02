#include "mesh_loaders.hpp"
#include "wic_loader.hpp"

#include <cstdlib>

namespace mesh3d {

using namespace DirectX;

namespace {

constexpr float kPi    = 3.14159265358979323846f;
constexpr float kTwoPi = 6.28318530717958647692f;

std::string wide_to_utf8_local(const std::wstring& w) {
    if (w.empty()) return {};
    int need = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (need <= 0) return {};
    std::string out(static_cast<size_t>(need), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), need, nullptr, nullptr);
    return out;
}

inline uint32_t pack_rgba8(float r, float g, float b, float a) noexcept {
    auto c = [](float v) -> uint32_t {
        float cl = clamp_f(v, 0.0f, 1.0f);
        return static_cast<uint32_t>(cl * 255.0f + 0.5f);
    };
    return c(r) | (c(g) << 8u) | (c(b) << 16u) | (c(a) << 24u);
}

inline void normalize_weights_u8(const float w[4], uint8_t out[4]) noexcept {
    float s = (std::max)(0.0f, w[0]) + (std::max)(0.0f, w[1]) + (std::max)(0.0f, w[2]) + (std::max)(0.0f, w[3]);
    if (s < 1e-6f) {
        out[0] = 255; out[1] = 0; out[2] = 0; out[3] = 0;
        return;
    }
    int sum = 0;
    for (int i = 0; i < 4; ++i) {
        int q = clamp_i(static_cast<int>(std::lround(((std::max)(0.0f, w[i]) / s) * 255.0f)), 0, 255);
        out[i] = static_cast<uint8_t>(q);
        sum += q;
    }
    if (sum != 255) {
        int best = 0;
        for (int i = 1; i < 4; ++i) {
            if (out[i] > out[best]) best = i;
        }
        int adj = clamp_i(static_cast<int>(out[best]) + (255 - sum), 0, 255);
        out[best] = static_cast<uint8_t>(adj);
    }
}

class BinReader {
public:
    BinReader(const uint8_t* data, size_t size) noexcept : m_data(data), m_size(size) {}

    size_t pos() const noexcept { return m_pos; }
    size_t size() const noexcept { return m_size; }
    size_t remaining() const noexcept { return (m_pos <= m_size) ? (m_size - m_pos) : 0; }
    bool   ok() const noexcept { return m_ok; }

    bool skip(size_t n) noexcept {
        if (!m_ok || n > remaining()) { m_ok = false; return false; }
        m_pos += n;
        return true;
    }

    bool read_bytes(void* dst, size_t n) noexcept {
        if (!m_ok || n > remaining()) { m_ok = false; return false; }
        if (n > 0) std::memcpy(dst, m_data + m_pos, n);
        m_pos += n;
        return true;
    }

    template <typename T>
    bool read(T& out) noexcept {
        return read_bytes(&out, sizeof(T));
    }

    int32_t read_signed_idx(uint8_t byte_size) noexcept {
        if (byte_size == 1) { int8_t v = 0; if (!read(v)) return -1; return static_cast<int32_t>(v); }
        if (byte_size == 2) { int16_t v = 0; if (!read(v)) return -1; return static_cast<int32_t>(v); }
        if (byte_size == 4) { int32_t v = 0; if (!read(v)) return -1; return v; }
        m_ok = false;
        return -1;
    }

    uint32_t read_unsigned_idx(uint8_t byte_size) noexcept {
        if (byte_size == 1) { uint8_t v = 0; if (!read(v)) return 0; return static_cast<uint32_t>(v); }
        if (byte_size == 2) { uint16_t v = 0; if (!read(v)) return 0; return static_cast<uint32_t>(v); }
        if (byte_size == 4) { uint32_t v = 0; if (!read(v)) return 0; return v; }
        m_ok = false;
        return 0;
    }

private:
    const uint8_t* m_data = nullptr;
    size_t         m_size = 0;
    size_t         m_pos  = 0;
    bool           m_ok   = true;
};

bool decode_base64(const char* src, size_t len, std::vector<uint8_t>& out) {
    out.clear();
    if (!src || len == 0) return false;
    static const int8_t kDec[256] = {
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,62,-1,-1,-1,63,
        52,53,54,55,56,57,58,59,60,61,-1,-1,-1,-2,-1,-1,
        -1, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9,10,11,12,13,14,
        15,16,17,18,19,20,21,22,23,24,25,-1,-1,-1,-1,-1,
        -1,26,27,28,29,30,31,32,33,34,35,36,37,38,39,40,
        41,42,43,44,45,46,47,48,49,50,51,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1
    };

    out.reserve((len * 3u) / 4u + 4u);
    uint32_t acc = 0;
    int bits = 0;
    for (size_t i = 0; i < len; ++i) {
        uint8_t c = static_cast<uint8_t>(src[i]);
        int8_t v = kDec[c];
        if (v == -2) break;
        if (v < 0) continue;
        acc = (acc << 6u) | static_cast<uint32_t>(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<uint8_t>((acc >> bits) & 0xFFu));
        }
    }
    return !out.empty();
}

bool decode_data_uri(const std::string& uri, std::vector<uint8_t>& out) {
    if (uri.compare(0, 5, "data:") != 0) return false;
    size_t comma = uri.find(',');
    if (comma == std::string::npos) return false;
    size_t b64 = uri.find(";base64");
    if (b64 == std::string::npos || b64 > comma) return false;
    return decode_base64(uri.data() + comma + 1, uri.size() - (comma + 1), out);
}

struct JsonVal {
    enum class Type : uint8_t { Null, Bool, Number, String, Array, Object };
    Type type = Type::Null;
    bool bval = false;
    double nval = 0.0;
    std::string sval;
    std::vector<JsonVal> arr;
    std::unordered_map<std::string, JsonVal> obj;

    bool is_obj() const noexcept { return type == Type::Object; }
    bool is_arr() const noexcept { return type == Type::Array; }
    bool is_str() const noexcept { return type == Type::String; }
    bool is_num() const noexcept { return type == Type::Number; }
    bool is_bool() const noexcept { return type == Type::Bool; }

    const JsonVal* get(const char* key) const {
        if (type != Type::Object) return nullptr;
        auto it = obj.find(key);
        return (it != obj.end()) ? &it->second : nullptr;
    }

    int get_int(const char* key, int def = 0) const {
        const JsonVal* v = get(key);
        if (!v || !v->is_num() || !std::isfinite(v->nval)) return def;
        if (v->nval < static_cast<double>((std::numeric_limits<int>::min)()) ||
            v->nval > static_cast<double>((std::numeric_limits<int>::max)())) {
            return def;
        }
        return static_cast<int>(v->nval);
    }

    double get_num(const char* key, double def = 0.0) const {
        const JsonVal* v = get(key);
        return (v && v->is_num()) ? v->nval : def;
    }

    bool get_bool(const char* key, bool def = false) const {
        const JsonVal* v = get(key);
        return (v && v->is_bool()) ? v->bval : def;
    }

    std::string get_str(const char* key, const char* def = "") const {
        const JsonVal* v = get(key);
        return (v && v->is_str()) ? v->sval : std::string(def);
    }
};

class JsonParser {
public:
    JsonParser(const char* s, size_t len) noexcept : m_s(s), m_len(len) {}

    bool parse(JsonVal& out) {
        skip_ws();
        if (!parse_val(out, 0)) return false;
        return true;
    }

private:
    static constexpr int kMaxDepth = 64;

    void skip_ws() noexcept {
        while (m_pos < m_len) {
            char c = m_s[m_pos];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') ++m_pos;
            else break;
        }
    }

    bool parse_val(JsonVal& out, int depth) {
        if (depth > kMaxDepth) return false;
        skip_ws();
        if (m_pos >= m_len) return false;
        char c = m_s[m_pos];
        if (c == '{') return parse_obj(out, depth + 1);
        if (c == '[') return parse_arr(out, depth + 1);
        if (c == '"') {
            out.type = JsonVal::Type::String;
            return parse_str(out.sval);
        }
        if (c == 't' && m_pos + 4 <= m_len && std::memcmp(m_s + m_pos, "true", 4) == 0) {
            m_pos += 4;
            out.type = JsonVal::Type::Bool;
            out.bval = true;
            return true;
        }
        if (c == 'f' && m_pos + 5 <= m_len && std::memcmp(m_s + m_pos, "false", 5) == 0) {
            m_pos += 5;
            out.type = JsonVal::Type::Bool;
            out.bval = false;
            return true;
        }
        if (c == 'n' && m_pos + 4 <= m_len && std::memcmp(m_s + m_pos, "null", 4) == 0) {
            m_pos += 4;
            out.type = JsonVal::Type::Null;
            return true;
        }
        if (c == '-' || (c >= '0' && c <= '9')) {
            return parse_num(out);
        }
        return false;
    }

    static void append_utf8(std::string& out, uint32_t cp) {
        if (cp <= 0x7Fu) {
            out.push_back(static_cast<char>(cp));
        } else if (cp <= 0x7FFu) {
            out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        } else if (cp <= 0xFFFFu) {
            out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        } else {
            out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        }
    }

    bool parse_hex4(uint32_t& out) noexcept {
        if (m_pos + 4 > m_len) return false;
        uint32_t v = 0;
        for (int i = 0; i < 4; ++i) {
            char c = m_s[m_pos++];
            v <<= 4u;
            if (c >= '0' && c <= '9') v |= static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') v |= static_cast<uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= static_cast<uint32_t>(c - 'A' + 10);
            else return false;
        }
        out = v;
        return true;
    }

    bool parse_str(std::string& out) {
        out.clear();
        if (m_pos >= m_len || m_s[m_pos] != '"') return false;
        ++m_pos;
        while (m_pos < m_len) {
            char c = m_s[m_pos++];
            if (c == '"') return true;
            if (c == '\\') {
                if (m_pos >= m_len) return false;
                char e = m_s[m_pos++];
                switch (e) {
                    case '"':  out.push_back('"');  break;
                    case '\\': out.push_back('\\'); break;
                    case '/':  out.push_back('/');  break;
                    case 'b':  out.push_back('\b'); break;
                    case 'f':  out.push_back('\f'); break;
                    case 'n':  out.push_back('\n'); break;
                    case 'r':  out.push_back('\r'); break;
                    case 't':  out.push_back('\t'); break;
                    case 'u': {
                        uint32_t cp = 0;
                        if (!parse_hex4(cp)) return false;
                        if (cp >= 0xD800u && cp <= 0xDBFFu && m_pos + 6 <= m_len && m_s[m_pos] == '\\' && m_s[m_pos + 1] == 'u') {
                            const size_t saved_pos = m_pos;
                            m_pos += 2;
                            uint32_t lo = 0;
                            if (!parse_hex4(lo)) return false;
                            if (lo >= 0xDC00u && lo <= 0xDFFFu) {
                                cp = 0x10000u + (((cp - 0xD800u) << 10u) | (lo - 0xDC00u));
                            } else {
                                m_pos = saved_pos;
                                cp = 0xFFFDu;
                            }
                        } else if (cp >= 0xD800u && cp <= 0xDFFFu) {
                            cp = 0xFFFDu;
                        }
                        append_utf8(out, cp);
                        break;
                    }
                    default: out.push_back(e); break;
                }
            } else {
                out.push_back(c);
            }
        }
        return false;
    }

    bool parse_num(JsonVal& out) {
        size_t start = m_pos;
        if (m_s[m_pos] == '-') ++m_pos;
        while (m_pos < m_len && m_s[m_pos] >= '0' && m_s[m_pos] <= '9') ++m_pos;
        if (m_pos < m_len && m_s[m_pos] == '.') {
            ++m_pos;
            while (m_pos < m_len && m_s[m_pos] >= '0' && m_s[m_pos] <= '9') ++m_pos;
        }
        if (m_pos < m_len && (m_s[m_pos] == 'e' || m_s[m_pos] == 'E')) {
            ++m_pos;
            if (m_pos < m_len && (m_s[m_pos] == '+' || m_s[m_pos] == '-')) ++m_pos;
            while (m_pos < m_len && m_s[m_pos] >= '0' && m_s[m_pos] <= '9') ++m_pos;
        }
        std::string tmp(m_s + start, m_pos - start);
        char* endp = nullptr;
        double v = std::strtod(tmp.c_str(), &endp);
        if (endp == tmp.c_str() || !std::isfinite(v)) return false;
        out.type = JsonVal::Type::Number;
        out.nval = v;
        return true;
    }

    bool parse_arr(JsonVal& out, int depth) {
        out.type = JsonVal::Type::Array;
        out.arr.clear();
        ++m_pos;
        skip_ws();
        if (m_pos < m_len && m_s[m_pos] == ']') { ++m_pos; return true; }
        while (m_pos < m_len) {
            JsonVal elem;
            if (!parse_val(elem, depth)) return false;
            out.arr.push_back(std::move(elem));
            skip_ws();
            if (m_pos >= m_len) return false;
            if (m_s[m_pos] == ',') { ++m_pos; continue; }
            if (m_s[m_pos] == ']') { ++m_pos; return true; }
            return false;
        }
        return false;
    }

    bool parse_obj(JsonVal& out, int depth) {
        out.type = JsonVal::Type::Object;
        out.obj.clear();
        ++m_pos;
        skip_ws();
        if (m_pos < m_len && m_s[m_pos] == '}') { ++m_pos; return true; }
        while (m_pos < m_len) {
            skip_ws();
            std::string key;
            if (!parse_str(key)) return false;
            skip_ws();
            if (m_pos >= m_len || m_s[m_pos] != ':') return false;
            ++m_pos;
            JsonVal val;
            if (!parse_val(val, depth)) return false;
            out.obj.emplace(std::move(key), std::move(val));
            skip_ws();
            if (m_pos >= m_len) return false;
            if (m_s[m_pos] == ',') { ++m_pos; continue; }
            if (m_s[m_pos] == '}') { ++m_pos; return true; }
            return false;
        }
        return false;
    }

    const char* m_s   = nullptr;
    size_t      m_len = 0;
    size_t      m_pos = 0;
};

struct GltfAccessorView {
    const uint8_t* ptr           = nullptr;
    size_t         count         = 0;
    size_t         stride        = 0;
    int            component_type = 5126;
    int            num_comps     = 1;
    bool           normalized    = false;

    double read_comp_double(size_t elem_idx, int comp) const noexcept {
        if (!ptr || elem_idx >= count || comp < 0 || comp >= num_comps) return 0.0;
        size_t comp_sz = 4;
        switch (component_type) {
            case 5120: case 5121: comp_sz = 1; break;
            case 5122: case 5123: comp_sz = 2; break;
            case 5125: case 5126: comp_sz = 4; break;
            default: return 0.0;
        }
        const uint8_t* p = ptr + elem_idx * stride + static_cast<size_t>(comp) * comp_sz;
        switch (component_type) {
            case 5120: {
                int8_t v = 0; std::memcpy(&v, p, 1);
                return normalized ? (std::max)(static_cast<double>(v) / 127.0, -1.0) : static_cast<double>(v);
            }
            case 5121: {
                uint8_t v = *p;
                return normalized ? (static_cast<double>(v) / 255.0) : static_cast<double>(v);
            }
            case 5122: {
                int16_t v = 0; std::memcpy(&v, p, 2);
                return normalized ? (std::max)(static_cast<double>(v) / 32767.0, -1.0) : static_cast<double>(v);
            }
            case 5123: {
                uint16_t v = 0; std::memcpy(&v, p, 2);
                return normalized ? (static_cast<double>(v) / 65535.0) : static_cast<double>(v);
            }
            case 5125: {
                uint32_t v = 0; std::memcpy(&v, p, 4);
                return static_cast<double>(v);
            }
            case 5126: {
                float v = 0.0f; std::memcpy(&v, p, 4);
                return std::isfinite(v) ? static_cast<double>(v) : 0.0;
            }
            default:
                return 0.0;
        }
    }

    uint32_t read_comp_u32(size_t elem_idx, int comp) const noexcept {
        double v = read_comp_double(elem_idx, comp);
        return (v > 0.0) ? static_cast<uint32_t>(v + 0.5) : 0u;
    }
};

bool get_gltf_accessor(
    const JsonVal& root,
    const std::vector<std::vector<uint8_t>>& buffers,
    int acc_idx,
    GltfAccessorView& out)
{
    out = GltfAccessorView{};
    const JsonVal* accessors = root.get("accessors");
    const JsonVal* views     = root.get("bufferViews");
    if (!accessors || !accessors->is_arr() || acc_idx < 0 || static_cast<size_t>(acc_idx) >= accessors->arr.size()) {
        return false;
    }
    const JsonVal& acc = accessors->arr[static_cast<size_t>(acc_idx)];
    int bv_idx = acc.get_int("bufferView", -1);
    if (!views || !views->is_arr() || bv_idx < 0 || static_cast<size_t>(bv_idx) >= views->arr.size()) {
        return false;
    }
    const JsonVal& bv = views->arr[static_cast<size_t>(bv_idx)];
    int buf_idx = bv.get_int("buffer", -1);
    if (buf_idx < 0 || static_cast<size_t>(buf_idx) >= buffers.size()) {
        return false;
    }
    const auto& buf = buffers[static_cast<size_t>(buf_idx)];

    int comp_type = acc.get_int("componentType", 5126);
    size_t comp_sz = 0;
    switch (comp_type) {
        case 5120: case 5121: comp_sz = 1; break;
        case 5122: case 5123: comp_sz = 2; break;
        case 5125: case 5126: comp_sz = 4; break;
        default: return false;
    }

    std::string type_str = acc.get_str("type");
    int num_comps = 0;
    if (type_str == "SCALAR") num_comps = 1;
    else if (type_str == "VEC2") num_comps = 2;
    else if (type_str == "VEC3") num_comps = 3;
    else if (type_str == "VEC4") num_comps = 4;
    else if (type_str == "MAT4") num_comps = 16;
    else return false;

    int count_i = acc.get_int("count", 0);
    if (count_i <= 0) return false;
    size_t count = static_cast<size_t>(count_i);

    const double bv_off_d  = bv.get_num("byteOffset", 0.0);
    const double bv_len_d  = bv.get_num("byteLength", 0.0);
    const double acc_off_d = acc.get_num("byteOffset", 0.0);
    const double stride_d  = bv.get_num("byteStride", 0.0);
    if (!std::isfinite(bv_off_d) || !std::isfinite(bv_len_d) || !std::isfinite(acc_off_d) || !std::isfinite(stride_d) ||
        bv_off_d < 0.0 || bv_len_d < 0.0 || acc_off_d < 0.0 || stride_d < 0.0 ||
        bv_off_d > static_cast<double>(buf.size()) || bv_len_d > static_cast<double>(buf.size()) ||
        acc_off_d > static_cast<double>(buf.size()) || stride_d > static_cast<double>(buf.size())) {
        return false;
    }

    size_t bv_off  = static_cast<size_t>(bv_off_d);
    size_t bv_len  = static_cast<size_t>(bv_len_d);
    size_t acc_off = static_cast<size_t>(acc_off_d);
    size_t elem_sz = comp_sz * static_cast<size_t>(num_comps);
    size_t stride  = static_cast<size_t>(stride_d);
    if (stride == 0) stride = elem_sz;
    if (stride < elem_sz) return false;

    if (bv_off > buf.size() || bv_len > buf.size() - bv_off) return false;
    if (acc_off > bv_len || bv_len - acc_off < elem_sz) return false;
    if ((count - 1u) > (bv_len - acc_off - elem_sz) / stride) return false;
    size_t total_off = bv_off + acc_off;

    out.ptr            = buf.data() + total_off;
    out.count          = count;
    out.stride         = stride;
    out.component_type = comp_type;
    out.num_comps      = num_comps;
    out.normalized     = acc.get_bool("normalized", false);
    return true;
}

XMMATRIX node_local_matrix(const SkeletonNode& n) noexcept {
    if (n.has_matrix) {
        XMMATRIX cm(
            n.local_matrix[0],  n.local_matrix[1],  n.local_matrix[2],  n.local_matrix[3],
            n.local_matrix[4],  n.local_matrix[5],  n.local_matrix[6],  n.local_matrix[7],
            n.local_matrix[8],  n.local_matrix[9],  n.local_matrix[10], n.local_matrix[11],
            n.local_matrix[12], n.local_matrix[13], n.local_matrix[14], n.local_matrix[15]);
        return cm;
    }
    XMMATRIX S = XMMatrixScaling(n.scale[0], n.scale[1], n.scale[2]);
    XMVECTOR q_raw = XMVectorSet(n.rotation[0], n.rotation[1], n.rotation[2], n.rotation[3]);
    const float q_len2 = XMVectorGetX(XMVector4LengthSq(q_raw));
    XMVECTOR q = (q_len2 > 1e-12f && std::isfinite(q_len2))
        ? XMQuaternionNormalize(q_raw)
        : XMQuaternionIdentity();
    XMMATRIX R = XMMatrixRotationQuaternion(q);
    XMMATRIX T = XMMatrixTranslation(n.translation[0], n.translation[1], n.translation[2]);
    return S * R * T;
}

bool load_gltf_or_glb(const std::wstring& path, CpuModelData& out) {
    std::vector<uint8_t> file_bytes;
    if (!read_file_bytes_w(path, file_bytes) || file_bytes.size() < 12) {
        return false;
    }

    const char* json_ptr = nullptr;
    size_t      json_len = 0;
    std::vector<uint8_t> glb_bin_chunk;
    bool is_glb = false;

    uint32_t magic = 0;
    std::memcpy(&magic, file_bytes.data(), 4);
    if (magic == 0x46546C67u) {
        is_glb = true;
        uint32_t version = 0, total_len = 0;
        std::memcpy(&version, file_bytes.data() + 4, 4);
        std::memcpy(&total_len, file_bytes.data() + 8, 4);
        if (version != 2u || total_len < 12u || total_len > file_bytes.size()) return false;

        size_t off = 12;
        while (off + 8 <= total_len) {
            uint32_t clen = 0, ctype = 0;
            std::memcpy(&clen, file_bytes.data() + off, 4);
            std::memcpy(&ctype, file_bytes.data() + off + 4, 4);
            off += 8;
            if (clen > total_len - off) return false;
            if (ctype == 0x4E4F534Au && !json_ptr) {
                json_ptr = reinterpret_cast<const char*>(file_bytes.data() + off);
                json_len = clen;
            } else if (ctype == 0x004E4942u && glb_bin_chunk.empty()) {
                glb_bin_chunk.assign(file_bytes.data() + off, file_bytes.data() + off + clen);
            }
            off += clen;
        }
        if (!json_ptr || json_len == 0) return false;
    } else {
        json_ptr = reinterpret_cast<const char*>(file_bytes.data());
        json_len = file_bytes.size();
    }

    JsonVal root;
    JsonParser parser(json_ptr, json_len);
    if (!parser.parse(root) || !root.is_obj()) {
        return false;
    }

    std::wstring base_dir = parent_dir_w(path);

    std::vector<std::vector<uint8_t>> buffers;
    if (const JsonVal* jbufs = root.get("buffers"); jbufs && jbufs->is_arr()) {
        buffers.resize(jbufs->arr.size());
        for (size_t i = 0; i < jbufs->arr.size(); ++i) {
            const JsonVal& jb = jbufs->arr[i];
            std::string uri = jb.get_str("uri");
            if (uri.empty()) {
                if (i == 0 && !glb_bin_chunk.empty()) {
                    buffers[i] = glb_bin_chunk;
                }
            } else if (uri.compare(0, 5, "data:") == 0) {
                decode_data_uri(uri, buffers[i]);
            } else {
                std::wstring bin_path = resolve_contained_asset_path_w(base_dir, utf8_to_wide(uri));
                if (!bin_path.empty()) {
                    read_file_bytes_w(bin_path, buffers[i]);
                }
            }
        }
    }

    std::vector<int> image_to_tex;
    if (const JsonVal* jimgs = root.get("images"); jimgs && jimgs->is_arr()) {
        const JsonVal* jviews = root.get("bufferViews");
        image_to_tex.assign(jimgs->arr.size(), -1);
        for (size_t i = 0; i < jimgs->arr.size(); ++i) {
            const JsonVal& jimg = jimgs->arr[i];
            CpuTextureData tex;
            bool ok_img = false;
            int bv_idx = jimg.get_int("bufferView", -1);
            if (bv_idx >= 0 && jviews && jviews->is_arr() && static_cast<size_t>(bv_idx) < jviews->arr.size()) {
                const JsonVal& bv = jviews->arr[static_cast<size_t>(bv_idx)];
                int bi = bv.get_int("buffer", -1);
                size_t boff = static_cast<size_t>((std::max)(0, bv.get_int("byteOffset", 0)));
                size_t blen = static_cast<size_t>((std::max)(0, bv.get_int("byteLength", 0)));
                if (bi >= 0 && static_cast<size_t>(bi) < buffers.size() &&
                    boff <= buffers[static_cast<size_t>(bi)].size() &&
                    blen <= buffers[static_cast<size_t>(bi)].size() - boff) {
                    ok_img = decode_image_wic_memory(buffers[static_cast<size_t>(bi)].data() + boff, blen, tex, true);
                }
            } else {
                std::string uri = jimg.get_str("uri");
                if (uri.compare(0, 5, "data:") == 0) {
                    std::vector<uint8_t> raw;
                    if (decode_data_uri(uri, raw)) {
                        ok_img = decode_image_wic_memory(raw.data(), raw.size(), tex, true);
                    }
                } else if (!uri.empty()) {
                    std::wstring tpath = resolve_contained_asset_path_w(base_dir, utf8_to_wide(uri));
                    if (!tpath.empty()) {
                        ok_img = decode_image_wic_file(tpath, tex, true);
                    }
                }
            }
            if (ok_img) {
                image_to_tex[i] = static_cast<int>(out.textures.size());
                out.textures.push_back(std::move(tex));
            }
        }
    }

    auto resolve_tex_idx = [&](int gltf_tex_idx) -> int {
        const JsonVal* jtexs = root.get("textures");
        if (!jtexs || !jtexs->is_arr() || gltf_tex_idx < 0 || static_cast<size_t>(gltf_tex_idx) >= jtexs->arr.size()) {
            return -1;
        }
        int src = jtexs->arr[static_cast<size_t>(gltf_tex_idx)].get_int("source", -1);
        if (src < 0 || static_cast<size_t>(src) >= image_to_tex.size()) return -1;
        return image_to_tex[static_cast<size_t>(src)];
    };

    if (const JsonVal* jmats = root.get("materials"); jmats && jmats->is_arr()) {
        for (const JsonVal& jm : jmats->arr) {
            CpuMaterialData mat{};
            mat.metallic  = 1.0f;
            mat.roughness = 1.0f;
            if (const JsonVal* pbr = jm.get("pbrMetallicRoughness"); pbr && pbr->is_obj()) {
                if (const JsonVal* bc = pbr->get("baseColorFactor"); bc && bc->is_arr() && bc->arr.size() >= 4) {
                    mat.base_color[0] = static_cast<float>(bc->arr[0].nval);
                    mat.base_color[1] = static_cast<float>(bc->arr[1].nval);
                    mat.base_color[2] = static_cast<float>(bc->arr[2].nval);
                    mat.base_color[3] = static_cast<float>(bc->arr[3].nval);
                }
                mat.metallic  = static_cast<float>(pbr->get_num("metallicFactor", 1.0));
                mat.roughness = static_cast<float>(pbr->get_num("roughnessFactor", 1.0));
                if (const JsonVal* bct = pbr->get("baseColorTexture"); bct && bct->is_obj()) {
                    mat.albedo_tex = resolve_tex_idx(bct->get_int("index", -1));
                }
                if (const JsonVal* mrt = pbr->get("metallicRoughnessTexture"); mrt && mrt->is_obj()) {
                    mat.mr_tex = resolve_tex_idx(mrt->get_int("index", -1));
                }
            }
            if (const JsonVal* nt = jm.get("normalTexture"); nt && nt->is_obj()) {
                mat.normal_tex   = resolve_tex_idx(nt->get_int("index", -1));
                mat.normal_scale = static_cast<float>(nt->get_num("scale", 1.0));
            }
            if (const JsonVal* ot = jm.get("occlusionTexture"); ot && ot->is_obj()) {
                mat.occlusion_tex = resolve_tex_idx(ot->get_int("index", -1));
            }
            if (const JsonVal* et = jm.get("emissiveTexture"); et && et->is_obj()) {
                mat.emissive_tex = resolve_tex_idx(et->get_int("index", -1));
            }
            if (const JsonVal* ef = jm.get("emissiveFactor"); ef && ef->is_arr() && ef->arr.size() >= 3) {
                mat.emissive[0] = static_cast<float>(ef->arr[0].nval);
                mat.emissive[1] = static_cast<float>(ef->arr[1].nval);
                mat.emissive[2] = static_cast<float>(ef->arr[2].nval);
            }
            mat.double_sided = jm.get_bool("doubleSided", false);
            std::string am = jm.get_str("alphaMode", "OPAQUE");
            if (am == "MASK") {
                mat.alpha_mode   = AlphaMode::Mask;
                mat.alpha_cutoff = static_cast<float>(jm.get_num("alphaCutoff", 0.5));
            } else if (am == "BLEND") {
                mat.alpha_mode = AlphaMode::Blend;
            }
            out.materials.push_back(mat);
        }
    }
    if (out.materials.empty()) {
        out.materials.push_back(CpuMaterialData{});
    }

    struct NodeMeshRef { int node_idx; int mesh_idx; int skin_idx; };
    std::vector<NodeMeshRef> mesh_refs;

    if (const JsonVal* jnodes = root.get("nodes"); jnodes && jnodes->is_arr()) {
        out.skeleton.nodes.resize(jnodes->arr.size());
        for (size_t i = 0; i < jnodes->arr.size(); ++i) {
            const JsonVal& jn = jnodes->arr[i];
            SkeletonNode& sn  = out.skeleton.nodes[i];
            sn.name_utf8 = jn.get_str("name");
            if (!sn.name_utf8.empty()) {
                sn.name_jp = utf8_to_wide(sn.name_utf8);
            }
            if (const JsonVal* m = jn.get("matrix"); m && m->is_arr() && m->arr.size() == 16) {
                sn.has_matrix = true;
                for (int k = 0; k < 16; ++k) sn.local_matrix[k] = static_cast<float>(m->arr[static_cast<size_t>(k)].nval);
            } else {
                if (const JsonVal* t = jn.get("translation"); t && t->is_arr() && t->arr.size() >= 3) {
                    sn.translation[0] = static_cast<float>(t->arr[0].nval);
                    sn.translation[1] = static_cast<float>(t->arr[1].nval);
                    sn.translation[2] = static_cast<float>(t->arr[2].nval);
                }
                if (const JsonVal* r = jn.get("rotation"); r && r->is_arr() && r->arr.size() >= 4) {
                    sn.rotation[0] = static_cast<float>(r->arr[0].nval);
                    sn.rotation[1] = static_cast<float>(r->arr[1].nval);
                    sn.rotation[2] = static_cast<float>(r->arr[2].nval);
                    sn.rotation[3] = static_cast<float>(r->arr[3].nval);
                }
                if (const JsonVal* s = jn.get("scale"); s && s->is_arr() && s->arr.size() >= 3) {
                    sn.scale[0] = static_cast<float>(s->arr[0].nval);
                    sn.scale[1] = static_cast<float>(s->arr[1].nval);
                    sn.scale[2] = static_cast<float>(s->arr[2].nval);
                }
            }
            int mesh_i = jn.get_int("mesh", -1);
            int skin_i = jn.get_int("skin", -1);
            if (mesh_i >= 0) {
                mesh_refs.push_back({ static_cast<int>(i), mesh_i, skin_i });
            }
        }
        for (size_t i = 0; i < jnodes->arr.size(); ++i) {
            if (const JsonVal* ch = jnodes->arr[i].get("children"); ch && ch->is_arr()) {
                for (const JsonVal& c : ch->arr) {
                    int ci = static_cast<int>(c.nval);
                    if (ci >= 0 && static_cast<size_t>(ci) < out.skeleton.nodes.size() && ci != static_cast<int>(i)) {
                        out.skeleton.nodes[static_cast<size_t>(ci)].parent = static_cast<int32_t>(i);
                    }
                }
            }
        }
    }

    std::vector<XMMATRIX> global_mats(out.skeleton.nodes.size(), XMMatrixIdentity());
    auto compute_global_node = [&](auto&& self, size_t idx, int depth) -> XMMATRIX {
        if (idx >= out.skeleton.nodes.size() || depth > 64) return XMMatrixIdentity();
        XMMATRIX loc = node_local_matrix(out.skeleton.nodes[idx]);
        int p = out.skeleton.nodes[idx].parent;
        if (p >= 0 && static_cast<size_t>(p) < out.skeleton.nodes.size()) {
            return loc * self(self, static_cast<size_t>(p), depth + 1);
        }
        return loc;
    };
    for (size_t i = 0; i < out.skeleton.nodes.size(); ++i) {
        global_mats[i] = compute_global_node(compute_global_node, i, 0);
    }

    if (const JsonVal* jskins = root.get("skins"); jskins && jskins->is_arr() && !jskins->arr.empty()) {
        const JsonVal& js = jskins->arr[0];
        if (const JsonVal* jnts = js.get("joints"); jnts && jnts->is_arr() && !jnts->arr.empty()) {
            size_t nb = (std::min)(jnts->arr.size(), static_cast<size_t>(kMaxBones));
            out.skeleton.joint_nodes.resize(nb, -1);
            out.skeleton.inv_bind_matrices.resize(nb);
            for (size_t b = 0; b < nb; ++b) {
                out.skeleton.joint_nodes[b] = static_cast<int32_t>(jnts->arr[b].nval);
                XMStoreFloat4x4(&out.skeleton.inv_bind_matrices[b], XMMatrixIdentity());
            }
            int ibm_acc = js.get_int("inverseBindMatrices", -1);
            GltfAccessorView ibm_view;
            if (ibm_acc >= 0 && get_gltf_accessor(root, buffers, ibm_acc, ibm_view) && ibm_view.num_comps == 16) {
                size_t cnt = (std::min)(nb, ibm_view.count);
                for (size_t b = 0; b < cnt; ++b) {
                    float m[16];
                    for (int k = 0; k < 16; ++k) m[k] = static_cast<float>(ibm_view.read_comp_double(b, k));
                    XMMATRIX xm(
                        m[0], m[1], m[2], m[3],
                        m[4], m[5], m[6], m[7],
                        m[8], m[9], m[10], m[11],
                        m[12], m[13], m[14], m[15]);
                    XMStoreFloat4x4(&out.skeleton.inv_bind_matrices[b], xm);
                }
            }
            out.skeleton.has_skin = true;
        }
    }

    if (const JsonVal* janims = root.get("animations"); janims && janims->is_arr()) {
        for (const JsonVal& ja : janims->arr) {
            AnimClip clip{};
            clip.name = ja.get_str("name", "anim");
            const JsonVal* jsamps = ja.get("samplers");
            const JsonVal* jchans = ja.get("channels");
            if (!jsamps || !jsamps->is_arr() || !jchans || !jchans->is_arr()) continue;

            for (const JsonVal& jc : jchans->arr) {
                int s_idx = jc.get_int("sampler", -1);
                const JsonVal* tgt = jc.get("target");
                if (!tgt || !tgt->is_obj() || s_idx < 0 || static_cast<size_t>(s_idx) >= jsamps->arr.size()) continue;
                int node_i = tgt->get_int("node", -1);
                if (node_i < 0) continue;

                std::string pstr = tgt->get_str("path");
                AnimPath ap = AnimPath::Rotation;
                int expected_comps = 3;
                if (pstr == "translation") { ap = AnimPath::Translation; expected_comps = 3; }
                else if (pstr == "rotation") { ap = AnimPath::Rotation; expected_comps = 4; }
                else if (pstr == "scale") { ap = AnimPath::Scale; expected_comps = 3; }
                else if (pstr == "weights") { ap = AnimPath::Weights; expected_comps = 1; }
                else continue;

                const JsonVal& jsmp = jsamps->arr[static_cast<size_t>(s_idx)];
                GltfAccessorView tv, vv;
                if (!get_gltf_accessor(root, buffers, jsmp.get_int("input", -1), tv)) continue;
                if (!get_gltf_accessor(root, buffers, jsmp.get_int("output", -1), vv)) continue;
                if (vv.num_comps != expected_comps || tv.count == 0) continue;

                AnimChannel ch{};
                ch.node_index = node_i;
                ch.path = ap;
                std::string istr = jsmp.get_str("interpolation", "LINEAR");
                if (istr == "STEP") ch.interp = AnimInterp::Step;
                else if (istr == "CUBICSPLINE") ch.interp = AnimInterp::CubicSpline;
                else ch.interp = AnimInterp::Linear;

                if (ap == AnimPath::Weights) {
                    const size_t cubic_mul = (ch.interp == AnimInterp::CubicSpline) ? 3u : 1u;
                    const size_t denom = tv.count * cubic_mul;
                    if (denom == 0 || (vv.count % denom) != 0) continue;
                    ch.weight_count = static_cast<uint32_t>(vv.count / denom);
                    if (ch.weight_count == 0) continue;
                }

                ch.times.resize(tv.count);
                bool times_valid = true;
                for (size_t k = 0; k < tv.count; ++k) {
                    float t = static_cast<float>(tv.read_comp_double(k, 0));
                    if (!std::isfinite(t) || (k > 0 && t < ch.times[k - 1])) {
                        times_valid = false;
                        break;
                    }
                    ch.times[k] = t;
                }
                if (!times_valid) continue;
                if (!ch.times.empty() && ch.times.back() > clip.duration) {
                    clip.duration = ch.times.back();
                }
                ch.values.resize(vv.count * static_cast<size_t>(expected_comps));
                for (size_t k = 0; k < vv.count; ++k) {
                    for (int c = 0; c < expected_comps; ++c) {
                        float val = static_cast<float>(vv.read_comp_double(k, c));
                        ch.values[k * static_cast<size_t>(expected_comps) + static_cast<size_t>(c)] =
                            std::isfinite(val) ? val : 0.0f;
                    }
                }
                clip.channels.push_back(std::move(ch));
            }
            if (!clip.channels.empty()) {
                out.skeleton.clips.push_back(std::move(clip));
            }
        }
    }

    const JsonVal* jmeshes = root.get("meshes");
    if (!jmeshes || !jmeshes->is_arr() || jmeshes->arr.empty()) {
        return false;
    }

    if (mesh_refs.empty()) {
        for (size_t mi = 0; mi < jmeshes->arr.size(); ++mi) {
            mesh_refs.push_back({ -1, static_cast<int>(mi), -1 });
        }
    }

    bool any_missing_normals  = false;
    bool any_missing_tangents = false;

    for (const auto& ref : mesh_refs) {
        if (ref.mesh_idx < 0 || static_cast<size_t>(ref.mesh_idx) >= jmeshes->arr.size()) continue;
        const JsonVal& jm = jmeshes->arr[static_cast<size_t>(ref.mesh_idx)];
        const JsonVal* jprims = jm.get("primitives");
        if (!jprims || !jprims->is_arr()) continue;

        const size_t mesh_morph_base = out.morph_targets.size();
        bool mesh_morphs_init = false;
        std::vector<float> mesh_default_weights;
        if (const JsonVal* jw = jm.get("weights"); jw && jw->is_arr()) {
            mesh_default_weights.reserve(jw->arr.size());
            for (const JsonVal& wv : jw->arr) {
                mesh_default_weights.push_back(static_cast<float>(wv.nval));
            }
        }
        std::vector<std::wstring> mesh_target_names;
        if (const JsonVal* jex = jm.get("extras"); jex && jex->is_obj()) {
            if (const JsonVal* jtn = jex->get("targetNames"); jtn && jtn->is_arr()) {
                mesh_target_names.reserve(jtn->arr.size());
                for (const JsonVal& nv : jtn->arr) {
                    mesh_target_names.push_back(nv.is_str() ? utf8_to_wide(nv.sval) : std::wstring{});
                }
            }
        }

        bool bake_node = (ref.node_idx >= 0 && static_cast<size_t>(ref.node_idx) < global_mats.size() && ref.skin_idx < 0);
        XMMATRIX xform = bake_node ? global_mats[static_cast<size_t>(ref.node_idx)] : XMMatrixIdentity();
        XMMATRIX xform_nrm = xform;
        if (bake_node) {
            XMVECTOR det{};
            XMMATRIX inv = XMMatrixInverse(&det, xform);
            if (std::abs(XMVectorGetX(det)) > 1e-8f) {
                xform_nrm = XMMatrixTranspose(inv);
            }
        }

        for (const JsonVal& jp : jprims->arr) {
            const JsonVal* attrs = jp.get("attributes");
            if (!attrs || !attrs->is_obj()) continue;

            GltfAccessorView v_pos, v_nrm, v_tan, v_uv, v_col, v_jnt, v_wgt;
            if (!get_gltf_accessor(root, buffers, attrs->get_int("POSITION", -1), v_pos) || v_pos.num_comps < 3) {
                continue;
            }
            bool has_nrm = get_gltf_accessor(root, buffers, attrs->get_int("NORMAL", -1), v_nrm) && v_nrm.num_comps >= 3;
            bool has_tan = get_gltf_accessor(root, buffers, attrs->get_int("TANGENT", -1), v_tan) && v_tan.num_comps >= 4;
            bool has_uv  = get_gltf_accessor(root, buffers, attrs->get_int("TEXCOORD_0", -1), v_uv) && v_uv.num_comps >= 2;
            bool has_col = get_gltf_accessor(root, buffers, attrs->get_int("COLOR_0", -1), v_col) && v_col.num_comps >= 3;
            bool has_jnt = get_gltf_accessor(root, buffers, attrs->get_int("JOINTS_0", -1), v_jnt) && v_jnt.num_comps >= 4;
            bool has_wgt = get_gltf_accessor(root, buffers, attrs->get_int("WEIGHTS_0", -1), v_wgt) && v_wgt.num_comps >= 4;

            if (!has_nrm) any_missing_normals = true;
            if (!has_tan) any_missing_tangents = true;

            constexpr size_t kMaxSceneVertices = 4000000u;
            constexpr size_t kMaxSceneIndices  = 16000000u;
            if (v_pos.count == 0 || v_pos.count > kMaxSceneVertices ||
                out.vertices.size() > kMaxSceneVertices - v_pos.count) {
                return false;
            }

            const int idx_acc = jp.get_int("indices", -1);
            GltfAccessorView v_idx_pre;
            size_t raw_idx_cnt = v_pos.count;
            if (idx_acc >= 0) {
                if (!get_gltf_accessor(root, buffers, idx_acc, v_idx_pre)) continue;
                raw_idx_cnt = v_idx_pre.count;
            }
            const int mode = jp.get_int("mode", 4);
            size_t add_indices = 0;
            if (mode == 4) {
                add_indices = (raw_idx_cnt / 3u) * 3u;
            } else if ((mode == 5 || mode == 6) && raw_idx_cnt >= 3u) {
                if (raw_idx_cnt - 2u > kMaxSceneIndices / 3u) return false;
                add_indices = (raw_idx_cnt - 2u) * 3u;
            }
            if (raw_idx_cnt > kMaxSceneIndices || add_indices > kMaxSceneIndices ||
                out.indices.size() > kMaxSceneIndices - add_indices) {
                return false;
            }

            uint32_t base_vertex = static_cast<uint32_t>(out.vertices.size());
            out.vertices.resize(base_vertex + v_pos.count);

            for (size_t i = 0; i < v_pos.count; ++i) {
                Vertex3D v{};
                XMVECTOR p = XMVectorSet(
                    static_cast<float>(v_pos.read_comp_double(i, 0)),
                    static_cast<float>(v_pos.read_comp_double(i, 1)),
                    static_cast<float>(v_pos.read_comp_double(i, 2)),
                    1.0f);
                if (bake_node) p = XMVector3TransformCoord(p, xform);
                XMStoreFloat3(reinterpret_cast<XMFLOAT3*>(v.pos), p);

                if (has_nrm && i < v_nrm.count) {
                    XMVECTOR n = XMVectorSet(
                        static_cast<float>(v_nrm.read_comp_double(i, 0)),
                        static_cast<float>(v_nrm.read_comp_double(i, 1)),
                        static_cast<float>(v_nrm.read_comp_double(i, 2)),
                        0.0f);
                    if (bake_node) n = XMVector3TransformNormal(n, xform_nrm);
                    const float nl2 = XMVectorGetX(XMVector3LengthSq(n));
                    if (nl2 > 1e-12f && std::isfinite(nl2)) {
                        n = XMVector3Normalize(n);
                        XMStoreFloat3(reinterpret_cast<XMFLOAT3*>(v.normal), n);
                    } else {
                        v.normal[0] = v.normal[1] = v.normal[2] = 0.0f;
                        any_missing_normals = true;
                    }
                } else {
                    v.normal[0] = v.normal[1] = v.normal[2] = 0.0f;
                }

                if (has_tan && i < v_tan.count) {
                    XMVECTOR t = XMVectorSet(
                        static_cast<float>(v_tan.read_comp_double(i, 0)),
                        static_cast<float>(v_tan.read_comp_double(i, 1)),
                        static_cast<float>(v_tan.read_comp_double(i, 2)),
                        0.0f);
                    if (bake_node) t = XMVector3TransformNormal(t, xform);
                    const float tl2 = XMVectorGetX(XMVector3LengthSq(t));
                    if (tl2 > 1e-12f && std::isfinite(tl2)) {
                        t = XMVector3Normalize(t);
                        XMFLOAT3 tf{};
                        XMStoreFloat3(&tf, t);
                        v.tangent[0] = tf.x;
                        v.tangent[1] = tf.y;
                        v.tangent[2] = tf.z;
                        v.tangent[3] = (v_tan.read_comp_double(i, 3) < 0.0) ? -1.0f : 1.0f;
                    } else {
                        v.tangent[0] = v.tangent[1] = v.tangent[2] = 0.0f;
                        v.tangent[3] = 1.0f;
                        any_missing_tangents = true;
                    }
                } else {
                    v.tangent[0] = v.tangent[1] = v.tangent[2] = 0.0f;
                    v.tangent[3] = 1.0f;
                }

                if (has_uv && i < v_uv.count) {
                    v.uv[0] = static_cast<float>(v_uv.read_comp_double(i, 0));
                    v.uv[1] = static_cast<float>(v_uv.read_comp_double(i, 1));
                }

                if (has_col && i < v_col.count) {
                    float cr = static_cast<float>(v_col.read_comp_double(i, 0));
                    float cg = static_cast<float>(v_col.read_comp_double(i, 1));
                    float cb = static_cast<float>(v_col.read_comp_double(i, 2));
                    float ca = (v_col.num_comps >= 4) ? static_cast<float>(v_col.read_comp_double(i, 3)) : 1.0f;
                    v.color_rgba8 = pack_rgba8(cr, cg, cb, ca);
                }

                if (has_jnt && has_wgt && i < v_jnt.count && i < v_wgt.count) {
                    float wf[4];
                    for (int k = 0; k < 4; ++k) {
                        uint32_t ji = v_jnt.read_comp_u32(i, k);
                        v.joints[k] = static_cast<uint16_t>((std::min)(ji, kMaxBones - 1u));
                        wf[k] = static_cast<float>(v_wgt.read_comp_double(i, k));
                    }
                    normalize_weights_u8(wf, v.weights);
                }

                out.vertices[base_vertex + i] = v;
            }

            // Parse glTF 2.0 Morph Targets (POSITION + optional NORMAL deltas)
            if (const JsonVal* jtargets = jp.get("targets"); jtargets && jtargets->is_arr() && !jtargets->arr.empty()) {
                const size_t tcnt = (std::min)(jtargets->arr.size(), static_cast<size_t>(256));
                if (!mesh_morphs_init) {
                    out.morph_targets.resize(mesh_morph_base + tcnt);
                    for (size_t ti = 0; ti < tcnt; ++ti) {
                        auto& mt = out.morph_targets[mesh_morph_base + ti];
                        if (ti < mesh_target_names.size() && !mesh_target_names[ti].empty()) {
                            mt.name = mesh_target_names[ti];
                        } else {
                            mt.name = L"morph_" + std::to_wstring(mesh_morph_base + ti);
                        }
                        if (ti < mesh_default_weights.size()) {
                            mt.default_weight = clamp_f(mesh_default_weights[ti], 0.0f, 1.0f);
                        }
                    }
                    mesh_morphs_init = true;
                }
                for (size_t ti = 0; ti < tcnt && (mesh_morph_base + ti) < out.morph_targets.size(); ++ti) {
                    const JsonVal& jt = jtargets->arr[ti];
                    if (!jt.is_obj()) continue;
                    GltfAccessorView dp_view, dn_view;
                    bool has_dp = get_gltf_accessor(root, buffers, jt.get_int("POSITION", -1), dp_view) && dp_view.num_comps >= 3;
                    bool has_dn = get_gltf_accessor(root, buffers, jt.get_int("NORMAL", -1), dn_view) && dn_view.num_comps >= 3;
                    if (!has_dp && !has_dn) continue;
                    auto& mt = out.morph_targets[mesh_morph_base + ti];
                    const size_t n_v = v_pos.count;
                    for (size_t vi = 0; vi < n_v; ++vi) {
                        XMFLOAT3 dp{ 0.0f, 0.0f, 0.0f };
                        XMFLOAT3 dn{ 0.0f, 0.0f, 0.0f };
                        if (has_dp && vi < dp_view.count) {
                            XMVECTOR dv = XMVectorSet(
                                static_cast<float>(dp_view.read_comp_double(vi, 0)),
                                static_cast<float>(dp_view.read_comp_double(vi, 1)),
                                static_cast<float>(dp_view.read_comp_double(vi, 2)),
                                0.0f);
                            if (bake_node) dv = XMVector3TransformNormal(dv, xform);
                            XMStoreFloat3(&dp, dv);
                        }
                        if (has_dn && vi < dn_view.count) {
                            XMVECTOR dv = XMVectorSet(
                                static_cast<float>(dn_view.read_comp_double(vi, 0)),
                                static_cast<float>(dn_view.read_comp_double(vi, 1)),
                                static_cast<float>(dn_view.read_comp_double(vi, 2)),
                                0.0f);
                            if (bake_node) dv = XMVector3TransformNormal(dv, xform_nrm);
                            XMStoreFloat3(&dn, dv);
                        }
                        const float mag2 = dp.x * dp.x + dp.y * dp.y + dp.z * dp.z +
                                           dn.x * dn.x + dn.y * dn.y + dn.z * dn.z;
                        if (mag2 > 1e-12f) {
                            MorphDelta md{};
                            md.vertex_index = base_vertex + static_cast<uint32_t>(vi);
                            md.dpos[0] = dp.x; md.dpos[1] = dp.y; md.dpos[2] = dp.z;
                            md.dnrm[0] = dn.x; md.dnrm[1] = dn.y; md.dnrm[2] = dn.z;
                            mt.deltas.push_back(md);
                        }
                    }
                }
            }

            std::vector<uint32_t> raw_idx;
            if (idx_acc >= 0) {
                raw_idx.resize(v_idx_pre.count);
                for (size_t i = 0; i < v_idx_pre.count; ++i) {
                    uint32_t id = v_idx_pre.read_comp_u32(i, 0);
                    if (id >= v_pos.count) id = 0;
                    raw_idx[i] = base_vertex + id;
                }
            } else {
                raw_idx.resize(v_pos.count);
                for (size_t i = 0; i < v_pos.count; ++i) {
                    raw_idx[i] = base_vertex + static_cast<uint32_t>(i);
                }
            }

            uint32_t sub_start = static_cast<uint32_t>(out.indices.size());
            if (mode == 4) {
                size_t ntri = raw_idx.size() / 3u;
                out.indices.reserve(out.indices.size() + ntri * 3u);
                for (size_t t = 0; t < ntri; ++t) {
                    out.indices.push_back(raw_idx[t * 3 + 0]);
                    out.indices.push_back(raw_idx[t * 3 + 1]);
                    out.indices.push_back(raw_idx[t * 3 + 2]);
                }
            } else if (mode == 5 && raw_idx.size() >= 3) {
                for (size_t i = 0; i + 2 < raw_idx.size(); ++i) {
                    if ((i & 1u) == 0u) {
                        out.indices.push_back(raw_idx[i]);
                        out.indices.push_back(raw_idx[i + 1]);
                        out.indices.push_back(raw_idx[i + 2]);
                    } else {
                        out.indices.push_back(raw_idx[i]);
                        out.indices.push_back(raw_idx[i + 2]);
                        out.indices.push_back(raw_idx[i + 1]);
                    }
                }
            } else if (mode == 6 && raw_idx.size() >= 3) {
                for (size_t i = 1; i + 1 < raw_idx.size(); ++i) {
                    out.indices.push_back(raw_idx[0]);
                    out.indices.push_back(raw_idx[i]);
                    out.indices.push_back(raw_idx[i + 1]);
                }
            }

            uint32_t sub_cnt = static_cast<uint32_t>(out.indices.size()) - sub_start;
            if (sub_cnt >= 3) {
                int mat_i = jp.get_int("material", 0);
                if (mat_i < 0 || static_cast<size_t>(mat_i) >= out.materials.size()) mat_i = 0;
                out.submeshes.push_back({ sub_start, sub_cnt, mat_i, ref.node_idx });
            }
        }
    }

    if (out.vertices.empty() || out.indices.size() < 3) return false;
    out.format_name = is_glb ? "glb" : "gltf";
    finalize_model_geometry(out, any_missing_normals, any_missing_tangents);
    return out.valid;
}

std::string trim_ascii(const std::string& s) {
    size_t a = 0;
    while (a < s.size() && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
    size_t b = s.size();
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
    return s.substr(a, b - a);
}

void load_mtl_file(
    const std::wstring& mtl_path,
    CpuModelData& out,
    std::unordered_map<std::string, int>& mat_map)
{
    std::vector<uint8_t> bytes;
    if (!read_file_bytes_w(mtl_path, bytes) || bytes.empty()) return;

    std::wstring base_dir = parent_dir_w(mtl_path);
    std::unordered_map<std::wstring, int> tex_cache;

    auto load_tex = [&](const std::string& rel_utf8, bool srgb) -> int {
        std::string cleaned = trim_ascii(rel_utf8);
        if (cleaned.empty()) return -1;
        size_t sp = cleaned.find_last_of(" \t");
        if (sp != std::string::npos && cleaned[0] == '-') {
            cleaned = cleaned.substr(sp + 1);
        }
        std::wstring wpath = resolve_contained_asset_path_w(base_dir, utf8_to_wide(cleaned));
        if (wpath.empty()) return -1;
        auto it = tex_cache.find(wpath);
        if (it != tex_cache.end()) return it->second;
        CpuTextureData td;
        if (decode_image_wic_file(wpath, td, srgb)) {
            int idx = static_cast<int>(out.textures.size());
            out.textures.push_back(std::move(td));
            tex_cache[wpath] = idx;
            return idx;
        }
        return -1;
    };

    const char* p   = reinterpret_cast<const char*>(bytes.data());
    const char* end = p + bytes.size();
    // Skip UTF-8 BOM if present
    if (bytes.size() >= 3 && bytes[0] == 0xEF && bytes[1] == 0xBB && bytes[2] == 0xBF) p += 3;

    int cur_mat = -1;
    while (p < end) {
        const char* nl = p;
        while (nl < end && *nl != '\n') ++nl;
        std::string line = trim_ascii(std::string(p, static_cast<size_t>(nl - p)));
        p = (nl < end) ? (nl + 1) : end;

        if (line.empty() || line[0] == '#') continue;

        if (line.compare(0, 7, "newmtl ") == 0) {
            std::string mname = trim_ascii(line.substr(7));
            CpuMaterialData md{};
            md.metallic  = 0.05f;
            md.roughness = 0.45f;
            cur_mat = static_cast<int>(out.materials.size());
            out.materials.push_back(md);
            mat_map[mname] = cur_mat;
        } else if (cur_mat >= 0) {
            CpuMaterialData& md = out.materials[static_cast<size_t>(cur_mat)];
            float a = 0, b = 0, c = 0;
            if (line.compare(0, 3, "Kd ") == 0 && sscanf_s(line.c_str() + 3, "%f %f %f", &a, &b, &c) == 3) {
                md.base_color[0] = srgb_to_linear_scalar(a);
                md.base_color[1] = srgb_to_linear_scalar(b);
                md.base_color[2] = srgb_to_linear_scalar(c);
            } else if (line.compare(0, 3, "Ke ") == 0 && sscanf_s(line.c_str() + 3, "%f %f %f", &a, &b, &c) == 3) {
                md.emissive[0] = srgb_to_linear_scalar(a);
                md.emissive[1] = srgb_to_linear_scalar(b);
                md.emissive[2] = srgb_to_linear_scalar(c);
            } else if (line.compare(0, 3, "Ns ") == 0 && sscanf_s(line.c_str() + 3, "%f", &a) == 1) {
                // Convert Phong shininess to GGX roughness
                md.roughness = clamp_f(std::sqrt(2.0f / (clamp_f(a, 1.0f, 1000.0f) + 2.0f)), 0.05f, 1.0f);
            } else if (line.compare(0, 3, "Pr ") == 0 && sscanf_s(line.c_str() + 3, "%f", &a) == 1) {
                md.roughness = clamp_f(a, 0.045f, 1.0f);
            } else if (line.compare(0, 3, "Pm ") == 0 && sscanf_s(line.c_str() + 3, "%f", &a) == 1) {
                md.metallic = clamp_f(a, 0.0f, 1.0f);
            } else if (line.compare(0, 2, "d ") == 0 && sscanf_s(line.c_str() + 2, "%f", &a) == 1) {
                md.base_color[3] = clamp_f(a, 0.0f, 1.0f);
                if (md.base_color[3] < 0.99f) md.alpha_mode = AlphaMode::Blend;
            } else if (line.compare(0, 3, "Tr ") == 0 && sscanf_s(line.c_str() + 3, "%f", &a) == 1) {
                md.base_color[3] = clamp_f(1.0f - a, 0.0f, 1.0f);
                if (md.base_color[3] < 0.99f) md.alpha_mode = AlphaMode::Blend;
            } else if (line.compare(0, 7, "map_Kd ") == 0) {
                md.albedo_tex = load_tex(line.substr(7), true);
            } else if (line.compare(0, 9, "map_Bump ") == 0) {
                md.normal_tex = load_tex(line.substr(9), false);
            } else if (line.compare(0, 5, "bump ") == 0) {
                md.normal_tex = load_tex(line.substr(5), false);
            } else if (line.compare(0, 7, "map_Pr ") == 0) {
                md.mr_tex = load_tex(line.substr(7), false);
            } else if (line.compare(0, 7, "map_Ke ") == 0) {
                md.emissive_tex = load_tex(line.substr(7), true);
            }
        }
    }
}

bool load_wavefront_obj(const std::wstring& path, CpuModelData& out) {
    std::vector<uint8_t> bytes;
    if (!read_file_bytes_w(path, bytes) || bytes.empty()) return false;

    std::wstring base_dir = parent_dir_w(path);
    std::vector<XMFLOAT3> positions;
    std::vector<XMFLOAT3> normals;
    std::vector<XMFLOAT2> uvs;

    CpuMaterialData def_mat{};
    def_mat.metallic  = 0.1f;
    def_mat.roughness = 0.45f;
    out.materials.push_back(def_mat);
    std::unordered_map<std::string, int> mat_map;

    struct ObjKey {
        int vi, ti, ni;
        bool operator==(const ObjKey& o) const noexcept { return vi == o.vi && ti == o.ti && ni == o.ni; }
    };
    struct ObjKeyHash {
        size_t operator()(const ObjKey& k) const noexcept {
            size_t h = static_cast<size_t>(k.vi) * 73856093ULL;
            h ^= static_cast<size_t>(k.ti) * 19349663ULL;
            h ^= static_cast<size_t>(k.ni) * 83492791ULL;
            return h;
        }
    };
    std::unordered_map<ObjKey, uint32_t, ObjKeyHash> vert_dedup;
    std::unordered_map<int, std::vector<uint32_t>>   mat_indices;

    int active_mat = 0;
    bool has_any_normals = false;
    bool any_missing_normals = false;
    constexpr size_t kMaxObjVertices = 4000000u;
    constexpr size_t kMaxObjIndices  = 16000000u;
    size_t total_obj_indices = 0;

    auto resolve_obj_idx = [](int raw, size_t count) -> int {
        if (raw > 0) return (static_cast<size_t>(raw) <= count) ? (raw - 1) : -1;
        if (raw < 0) {
            int64_t idx = static_cast<int64_t>(count) + static_cast<int64_t>(raw);
            return (idx >= 0 && static_cast<uint64_t>(idx) < count) ? static_cast<int>(idx) : -1;
        }
        return -1;
    };

    const char* p   = reinterpret_cast<const char*>(bytes.data());
    const char* end = p + bytes.size();
    if (bytes.size() >= 3 && bytes[0] == 0xEF && bytes[1] == 0xBB && bytes[2] == 0xBF) p += 3;

    std::vector<uint32_t> face_verts;
    while (p < end) {
        const char* nl = p;
        while (nl < end && *nl != '\n') ++nl;
        std::string line = trim_ascii(std::string(p, static_cast<size_t>(nl - p)));
        p = (nl < end) ? (nl + 1) : end;

        if (line.empty() || line[0] == '#') continue;

        if (line.size() > 2 && line[0] == 'v' && (line[1] == ' ' || line[1] == '\t')) {
            float x = 0, y = 0, z = 0;
            if (sscanf_s(line.c_str() + 2, "%f %f %f", &x, &y, &z) == 3) {
                positions.push_back({ x, y, z });
            }
        } else if (line.size() > 3 && line[0] == 'v' && line[1] == 'n' && (line[2] == ' ' || line[2] == '\t')) {
            float x = 0, y = 0, z = 0;
            if (sscanf_s(line.c_str() + 3, "%f %f %f", &x, &y, &z) == 3) {
                normals.push_back({ x, y, z });
                has_any_normals = true;
            }
        } else if (line.size() > 3 && line[0] == 'v' && line[1] == 't' && (line[2] == ' ' || line[2] == '\t')) {
            float u = 0, v = 0;
            if (sscanf_s(line.c_str() + 3, "%f %f", &u, &v) >= 2) {
                uvs.push_back({ u, 1.0f - v });
            }
        } else if (line.compare(0, 7, "mtllib ") == 0) {
            std::wstring mtl_path = resolve_contained_asset_path_w(base_dir, utf8_to_wide(trim_ascii(line.substr(7))));
            if (!mtl_path.empty()) {
                load_mtl_file(mtl_path, out, mat_map);
            }
        } else if (line.compare(0, 7, "usemtl ") == 0) {
            std::string mname = trim_ascii(line.substr(7));
            auto it = mat_map.find(mname);
            active_mat = (it != mat_map.end()) ? it->second : 0;
        } else if (line.size() > 2 && line[0] == 'f' && (line[1] == ' ' || line[1] == '\t')) {
            face_verts.clear();
            const char* cur = line.c_str() + 2;
            while (*cur) {
                while (*cur == ' ' || *cur == '\t') ++cur;
                if (!*cur) break;
                const char* tok_start = cur;
                while (*cur && *cur != ' ' && *cur != '\t') ++cur;

                int rvi = 0, rti = 0, rni = 0;
                const char* s1 = static_cast<const char*>(std::memchr(tok_start, '/', static_cast<size_t>(cur - tok_start)));
                rvi = std::atoi(tok_start);
                if (s1) {
                    const char* s2 = static_cast<const char*>(std::memchr(s1 + 1, '/', static_cast<size_t>(cur - (s1 + 1))));
                    if (s1 + 1 < (s2 ? s2 : cur)) rti = std::atoi(s1 + 1);
                    if (s2 && s2 + 1 < cur) rni = std::atoi(s2 + 1);
                }

                int vi = resolve_obj_idx(rvi, positions.size());
                if (vi < 0) continue;
                int ti = resolve_obj_idx(rti, uvs.size());
                int ni = resolve_obj_idx(rni, normals.size());

                ObjKey key{ vi, ti, ni };
                auto it = vert_dedup.find(key);
                uint32_t out_i = 0;
                if (it != vert_dedup.end()) {
                    out_i = it->second;
                } else {
                    Vertex3D v{};
                    v.pos[0] = positions[static_cast<size_t>(vi)].x;
                    v.pos[1] = positions[static_cast<size_t>(vi)].y;
                    v.pos[2] = positions[static_cast<size_t>(vi)].z;
                    if (ni >= 0) {
                        v.normal[0] = normals[static_cast<size_t>(ni)].x;
                        v.normal[1] = normals[static_cast<size_t>(ni)].y;
                        v.normal[2] = normals[static_cast<size_t>(ni)].z;
                    } else {
                        v.normal[0] = v.normal[1] = v.normal[2] = 0.0f;
                        any_missing_normals = true;
                    }
                    if (ti >= 0) {
                        v.uv[0] = uvs[static_cast<size_t>(ti)].x;
                        v.uv[1] = uvs[static_cast<size_t>(ti)].y;
                    }
                    v.tangent[0] = v.tangent[1] = v.tangent[2] = 0.0f;
                    v.tangent[3] = 1.0f;
                    if (out.vertices.size() >= kMaxObjVertices) return false;
                    out_i = static_cast<uint32_t>(out.vertices.size());
                    out.vertices.push_back(v);
                    vert_dedup.emplace(key, out_i);
                }
                face_verts.push_back(out_i);
            }

            if (face_verts.size() >= 3) {
                const size_t add_i = (face_verts.size() - 2u) * 3u;
                if (add_i > kMaxObjIndices || total_obj_indices > kMaxObjIndices - add_i) return false;
                total_obj_indices += add_i;
                auto& idx_vec = mat_indices[active_mat];
                for (size_t k = 1; k + 1 < face_verts.size(); ++k) {
                    idx_vec.push_back(face_verts[0]);
                    idx_vec.push_back(face_verts[k]);
                    idx_vec.push_back(face_verts[k + 1]);
                }
            }
        }
    }

    for (auto& kv : mat_indices) {
        if (kv.second.size() < 3) continue;
        uint32_t start = static_cast<uint32_t>(out.indices.size());
        out.indices.insert(out.indices.end(), kv.second.begin(), kv.second.end());
        out.submeshes.push_back({ start, static_cast<uint32_t>(kv.second.size()), kv.first, -1 });
    }

    if (out.vertices.empty() || out.indices.size() < 3) return false;
    out.format_name = "obj";
    finalize_model_geometry(out, !has_any_normals || any_missing_normals, true);
    return out.valid;
}

bool read_pmx_text(BinReader& r, uint8_t encoding, std::wstring& out) {
    out.clear();
    int32_t len = 0;
    if (!r.read(len) || len < 0 || static_cast<size_t>(len) > r.remaining()) return false;
    if (len == 0) return true;
    std::vector<uint8_t> buf(static_cast<size_t>(len));
    if (!r.read_bytes(buf.data(), buf.size())) return false;
    if (encoding == 0) {
        size_t wchars = buf.size() / 2u;
        out.resize(wchars);
        if (wchars > 0) std::memcpy(out.data(), buf.data(), wchars * 2u);
    } else {
        out = utf8_to_wide(reinterpret_cast<const char*>(buf.data()), buf.size());
    }
    return true;
}

bool load_mmd_pmx(const std::wstring& path, CpuModelData& out) {
    std::vector<uint8_t> bytes;
    if (!read_file_bytes_w(path, bytes) || bytes.size() < 17) return false;

    BinReader r(bytes.data(), bytes.size());
    char sig[4] = {};
    float version = 0.0f;
    uint8_t globals_cnt = 0;
    if (!r.read_bytes(sig, 4) || std::memcmp(sig, "PMX ", 4) != 0) return false;
    if (!r.read(version) || version < 1.99f || version > 2.15f) return false;
    if (!r.read(globals_cnt) || globals_cnt < 8) return false;

    uint8_t g[8] = {};
    if (!r.read_bytes(g, 8)) return false;
    if (globals_cnt > 8 && !r.skip(static_cast<size_t>(globals_cnt - 8))) return false;

    const uint8_t encoding     = g[0];
    const uint8_t add_vec4     = g[1];
    const uint8_t vtx_idx_sz   = g[2];
    const uint8_t tex_idx_sz   = g[3];
    const uint8_t mat_idx_sz   = g[4];
    const uint8_t bone_idx_sz  = g[5];
    const uint8_t morph_idx_sz = g[6];
    const uint8_t rb_idx_sz    = g[7];

    std::wstring tmp_str;
    for (int i = 0; i < 4; ++i) {
        if (!read_pmx_text(r, encoding, tmp_str)) return false;
    }

    if (vtx_idx_sz != 1 && vtx_idx_sz != 2 && vtx_idx_sz != 4) return false;
    if (bone_idx_sz != 1 && bone_idx_sz != 2 && bone_idx_sz != 4) return false;

    int32_t vcount = 0;
    const uint64_t pmx_min_vtx_bytes = 37ULL + static_cast<uint64_t>(add_vec4) * 16ULL + static_cast<uint64_t>(bone_idx_sz);
    if (!r.read(vcount) || vcount <= 0 || vcount > 4000000 ||
        static_cast<uint64_t>(vcount) * pmx_min_vtx_bytes > r.remaining()) {
        return false;
    }
    out.vertices.resize(static_cast<size_t>(vcount));

    for (int32_t i = 0; i < vcount; ++i) {
        float pos[3], nrm[3], uv[2];
        if (!r.read(pos) || !r.read(nrm) || !r.read(uv)) return false;
        if (add_vec4 > 0 && !r.skip(static_cast<size_t>(add_vec4) * 16u)) return false;

        uint8_t deform = 0;
        if (!r.read(deform)) return false;

        int32_t bi[4] = { 0, 0, 0, 0 };
        float   bw[4] = { 1.0f, 0.0f, 0.0f, 0.0f };
        if (deform == 0) {
            bi[0] = r.read_signed_idx(bone_idx_sz);
        } else if (deform == 1) {
            bi[0] = r.read_signed_idx(bone_idx_sz);
            bi[1] = r.read_signed_idx(bone_idx_sz);
            if (!r.read(bw[0])) return false;
            bw[0] = clamp_f(bw[0], 0.0f, 1.0f);
            bw[1] = 1.0f - bw[0];
        } else if (deform == 2 || deform == 4) {
            for (int k = 0; k < 4; ++k) bi[k] = r.read_signed_idx(bone_idx_sz);
            if (!r.read(bw)) return false;
        } else if (deform == 3) {
            bi[0] = r.read_signed_idx(bone_idx_sz);
            bi[1] = r.read_signed_idx(bone_idx_sz);
            if (!r.read(bw[0])) return false;
            bw[0] = clamp_f(bw[0], 0.0f, 1.0f);
            bw[1] = 1.0f - bw[0];
            if (!r.skip(36)) return false;
        } else {
            return false;
        }

        float edge_scale = 0.0f;
        if (!r.read(edge_scale) || !r.ok()) return false;

        Vertex3D& v = out.vertices[static_cast<size_t>(i)];
        v.pos[0]    =  pos[0];
        v.pos[1]    =  pos[1];
        v.pos[2]    = -pos[2];
        v.normal[0] =  nrm[0];
        v.normal[1] =  nrm[1];
        v.normal[2] = -nrm[2];
        v.uv[0]     =  uv[0];
        v.uv[1]     =  uv[1];
        v.tangent[0] = v.tangent[1] = v.tangent[2] = 0.0f;
        v.tangent[3] = 1.0f;

        for (int k = 0; k < 4; ++k) {
            int32_t clamped_b = (bi[k] >= 0) ? (std::min)(bi[k], static_cast<int32_t>(kMaxBones - 1u)) : 0;
            v.joints[k] = static_cast<uint16_t>(clamped_b);
        }
        normalize_weights_u8(bw, v.weights);
    }

    int32_t icount = 0;
    if (!r.read(icount) || icount < 3 || (icount % 3) != 0 || icount > 16000000 ||
        static_cast<uint64_t>(icount) * static_cast<uint64_t>(vtx_idx_sz) > r.remaining()) {
        return false;
    }
    out.indices.resize(static_cast<size_t>(icount));
    for (int32_t t = 0; t < icount; t += 3) {
        uint32_t i0 = r.read_unsigned_idx(vtx_idx_sz);
        uint32_t i1 = r.read_unsigned_idx(vtx_idx_sz);
        uint32_t i2 = r.read_unsigned_idx(vtx_idx_sz);
        if (!r.ok()) return false;
        if (i0 >= static_cast<uint32_t>(vcount)) i0 = 0;
        if (i1 >= static_cast<uint32_t>(vcount)) i1 = 0;
        if (i2 >= static_cast<uint32_t>(vcount)) i2 = 0;
        out.indices[static_cast<size_t>(t + 0)] = i0;
        out.indices[static_cast<size_t>(t + 1)] = i2;
        out.indices[static_cast<size_t>(t + 2)] = i1;
    }

    std::wstring base_dir = parent_dir_w(path);
    int32_t tcount = 0;
    std::vector<int> pmx_tex_map;
    if (r.read(tcount) && tcount >= 0 && tcount < 4096 &&
        static_cast<uint64_t>(tcount) * 4ULL <= r.remaining()) {
        pmx_tex_map.assign(static_cast<size_t>(tcount), -1);
        for (int32_t i = 0; i < tcount; ++i) {
            std::wstring rel;
            if (!read_pmx_text(r, encoding, rel)) break;
            if (!rel.empty()) {
                std::wstring tpath = resolve_contained_asset_path_w(base_dir, rel);
                CpuTextureData td;
                if (!tpath.empty() && decode_image_wic_file(tpath, td, true)) {
                    pmx_tex_map[static_cast<size_t>(i)] = static_cast<int>(out.textures.size());
                    out.textures.push_back(std::move(td));
                }
            }
        }
    }

    int32_t mcount = 0;
    uint32_t idx_cursor = 0;
    if (r.ok() && r.read(mcount) && mcount > 0 && mcount < 4096) {
        for (int32_t i = 0; i < mcount; ++i) {
            std::wstring mname_jp, mname_en, memo;
            if (!read_pmx_text(r, encoding, mname_jp)) break;
            if (!read_pmx_text(r, encoding, mname_en)) break;
            float diffuse[4], specular[3], spec_pow, ambient[3];
            uint8_t draw_flags = 0;
            float edge_col[4], edge_sz = 0.0f;
            if (!r.read(diffuse) || !r.read(specular) || !r.read(spec_pow) || !r.read(ambient)) break;
            if (!r.read(draw_flags) || !r.read(edge_col) || !r.read(edge_sz)) break;
            int32_t tex_i = r.read_signed_idx(tex_idx_sz);
            (void)r.read_signed_idx(tex_idx_sz);
            uint8_t sphere_mode = 0, toon_flag = 0;
            if (!r.read(sphere_mode) || !r.read(toon_flag)) break;
            if (toon_flag == 0) (void)r.read_signed_idx(tex_idx_sz);
            else if (!r.skip(1)) break;
            if (!read_pmx_text(r, encoding, memo)) break;
            int32_t face_vtx_cnt = 0;
            if (!r.read(face_vtx_cnt) || face_vtx_cnt < 0) break;

            CpuMaterialData md{};
            md.base_color[0] = srgb_to_linear_scalar(diffuse[0]);
            md.base_color[1] = srgb_to_linear_scalar(diffuse[1]);
            md.base_color[2] = srgb_to_linear_scalar(diffuse[2]);
            md.base_color[3] = clamp_f(diffuse[3], 0.0f, 1.0f);
            md.metallic      = 0.05f;
            md.roughness     = clamp_f(std::sqrt(2.0f / (clamp_f(spec_pow, 1.0f, 500.0f) + 2.0f)), 0.12f, 0.95f);
            md.double_sided  = (draw_flags & 0x01u) != 0u;
            if (md.base_color[3] < 0.99f) md.alpha_mode = AlphaMode::Blend;
            if (tex_i >= 0 && static_cast<size_t>(tex_i) < pmx_tex_map.size()) {
                md.albedo_tex = pmx_tex_map[static_cast<size_t>(tex_i)];
            }

            int mat_idx = static_cast<int>(out.materials.size());
            out.materials.push_back(md);

            uint32_t take = (std::min)(static_cast<uint32_t>(face_vtx_cnt),
                                       static_cast<uint32_t>(out.indices.size()) - idx_cursor);
            take = (take / 3u) * 3u;
            if (take >= 3) {
                out.submeshes.push_back({ idx_cursor, take, mat_idx, -1 });
            }
            idx_cursor += take;
        }
    }

    if (out.materials.empty()) {
        out.materials.push_back(CpuMaterialData{});
    }
    if (out.submeshes.empty()) {
        out.submeshes.push_back({ 0, static_cast<uint32_t>(out.indices.size()), 0, -1 });
    }

    int32_t bcount = 0;
    if (r.ok() && r.remaining() >= 4 && r.read(bcount) && bcount > 0 && bcount < 8192) {
        size_t nb = (std::min)(static_cast<size_t>(bcount), static_cast<size_t>(kMaxBones));
        out.skeleton.nodes.resize(nb);
        out.skeleton.joint_nodes.resize(nb);
        out.skeleton.inv_bind_matrices.resize(nb);

        std::vector<XMFLOAT3> world_pos(nb, { 0, 0, 0 });
        for (int32_t i = 0; i < bcount; ++i) {
            std::wstring bjp, ben;
            if (!read_pmx_text(r, encoding, bjp)) break;
            if (!read_pmx_text(r, encoding, ben)) break;
            float bpos[3] = {};
            if (!r.read(bpos)) break;
            int32_t parent_i = r.read_signed_idx(bone_idx_sz);
            int32_t layer = 0;
            uint16_t flags = 0;
            if (!r.read(layer) || !r.read(flags)) break;

            if (flags & 0x0001u) (void)r.read_signed_idx(bone_idx_sz);
            else if (!r.skip(12)) break;
            if ((flags & 0x0100u) || (flags & 0x0200u)) {
                (void)r.read_signed_idx(bone_idx_sz);
                if (!r.skip(4)) break;
            }
            if (flags & 0x0400u) { if (!r.skip(12)) break; }
            if (flags & 0x0800u) { if (!r.skip(24)) break; }
            if (flags & 0x2000u) { if (!r.skip(4)) break; }
            if (flags & 0x0020u) {
                (void)r.read_signed_idx(bone_idx_sz);
                int32_t ik_loop = 0, ik_links = 0;
                float ik_lim = 0.0f;
                if (!r.read(ik_loop) || !r.read(ik_lim) || !r.read(ik_links) || ik_links < 0 ||
                    static_cast<uint64_t>(ik_links) * (static_cast<uint64_t>(bone_idx_sz) + 1ULL) > r.remaining()) break;
                for (int32_t k = 0; k < ik_links; ++k) {
                    (void)r.read_signed_idx(bone_idx_sz);
                    uint8_t lim = 0;
                    if (!r.read(lim)) break;
                    if (lim != 0 && !r.skip(24)) break;
                }
            }
            if (!r.ok()) break;

            if (static_cast<size_t>(i) < nb) {
                world_pos[static_cast<size_t>(i)] = { bpos[0], bpos[1], -bpos[2] };
                auto& snode = out.skeleton.nodes[static_cast<size_t>(i)];
                snode.parent    = (parent_i >= 0 && static_cast<size_t>(parent_i) < nb) ? parent_i : -1;
                snode.name_jp   = bjp;
                snode.name_utf8 = wide_to_utf8_local(ben);
                out.skeleton.joint_nodes[static_cast<size_t>(i)] = i;
            }
        }
        for (size_t i = 0; i < nb; ++i) {
            int32_t p = out.skeleton.nodes[i].parent;
            XMFLOAT3 rel = world_pos[i];
            if (p >= 0 && static_cast<size_t>(p) < nb) {
                rel.x -= world_pos[static_cast<size_t>(p)].x;
                rel.y -= world_pos[static_cast<size_t>(p)].y;
                rel.z -= world_pos[static_cast<size_t>(p)].z;
            }
            out.skeleton.nodes[i].translation[0] = rel.x;
            out.skeleton.nodes[i].translation[1] = rel.y;
            out.skeleton.nodes[i].translation[2] = rel.z;
            XMStoreFloat4x4(&out.skeleton.inv_bind_matrices[i],
                            XMMatrixTranslation(-world_pos[i].x, -world_pos[i].y, -world_pos[i].z));
        }
        out.skeleton.has_skin = true;
    }

    // Parse PMX Morph Section (Vertex Morphs + proper skipping of Group/Bone/UV/Material/Flip/Impulse)
    int32_t morph_count = 0;
    if (r.ok() && r.remaining() >= 4 && r.read(morph_count) && morph_count > 0 && morph_count < 4096) {
        for (int32_t mi = 0; mi < morph_count; ++mi) {
            std::wstring mjp, men;
            if (!read_pmx_text(r, encoding, mjp)) break;
            if (!read_pmx_text(r, encoding, men)) break;
            uint8_t panel = 0, mtype = 0;
            int32_t elem_cnt = 0;
            if (!r.read(panel) || !r.read(mtype) || !r.read(elem_cnt) || elem_cnt < 0 || elem_cnt > 4000000) break;

            if (mtype == 1u) {
                const uint64_t need_bytes = static_cast<uint64_t>(elem_cnt) * (static_cast<uint64_t>(vtx_idx_sz) + 12ULL);
                if (need_bytes > r.remaining()) break;
                MorphTarget mt{};
                mt.name = !mjp.empty() ? mjp : men;
                mt.deltas.reserve(static_cast<size_t>(elem_cnt));
                for (int32_t ei = 0; ei < elem_cnt; ++ei) {
                    uint32_t vi = r.read_unsigned_idx(vtx_idx_sz);
                    float d[3] = {};
                    if (!r.read(d) || !r.ok()) break;
                    if (vi < out.vertices.size()) {
                        MorphDelta md{};
                        md.vertex_index = vi;
                        md.dpos[0] =  d[0];
                        md.dpos[1] =  d[1];
                        md.dpos[2] = -d[2]; // LH -> RH
                        mt.deltas.push_back(md);
                    }
                }
                if (!r.ok()) break;
                if (!mt.deltas.empty()) {
                    out.morph_targets.push_back(std::move(mt));
                }
            } else {
                size_t elem_bytes = 0;
                if (mtype == 0u || mtype == 9u)       elem_bytes = static_cast<size_t>(morph_idx_sz) + 4u;
                else if (mtype == 2u)                 elem_bytes = static_cast<size_t>(bone_idx_sz) + 28u;
                else if (mtype >= 3u && mtype <= 7u)  elem_bytes = static_cast<size_t>(vtx_idx_sz) + 16u;
                else if (mtype == 8u)                 elem_bytes = static_cast<size_t>(mat_idx_sz) + 113u;
                else if (mtype == 10u)                elem_bytes = static_cast<size_t>(rb_idx_sz) + 25u;
                else break;
                const uint64_t skip_total = static_cast<uint64_t>(elem_cnt) * static_cast<uint64_t>(elem_bytes);
                if (skip_total > r.remaining() || !r.skip(static_cast<size_t>(skip_total))) break;
            }
        }
    }

    out.format_name = "pmx";
    finalize_model_geometry(out, false, true);
    return out.valid;
}

bool load_mmd_pmd(const std::wstring& path, CpuModelData& out) {
    std::vector<uint8_t> bytes;
    if (!read_file_bytes_w(path, bytes) || bytes.size() < 283) return false;

    BinReader r(bytes.data(), bytes.size());
    char sig[3] = {};
    float version = 0.0f;
    if (!r.read_bytes(sig, 3) || std::memcmp(sig, "Pmd", 3) != 0) return false;
    if (!r.read(version) || version < 0.9f || version > 1.1f) return false;
    if (!r.skip(20 + 256)) return false; // model name + comment (CP932)

    uint32_t vcount = 0;
    if (!r.read(vcount) || vcount == 0 || vcount > 2000000u ||
        static_cast<uint64_t>(vcount) * 38ULL > r.remaining()) {
        return false;
    }
    out.vertices.resize(vcount);
    for (uint32_t i = 0; i < vcount; ++i) {
        float pos[3], nrm[3], uv[2];
        uint16_t b0 = 0, b1 = 0;
        uint8_t bw0 = 0, edge = 0;
        if (!r.read(pos) || !r.read(nrm) || !r.read(uv) || !r.read(b0) || !r.read(b1) || !r.read(bw0) || !r.read(edge)) {
            return false;
        }
        Vertex3D& v = out.vertices[i];
        v.pos[0] = pos[0]; v.pos[1] = pos[1]; v.pos[2] = -pos[2];
        v.normal[0] = nrm[0]; v.normal[1] = nrm[1]; v.normal[2] = -nrm[2];
        v.uv[0] = uv[0]; v.uv[1] = uv[1];
        v.tangent[0] = v.tangent[1] = v.tangent[2] = 0.0f;
        v.tangent[3] = 1.0f;
        v.joints[0] = static_cast<uint16_t>((std::min)(static_cast<uint32_t>(b0), kMaxBones - 1u));
        v.joints[1] = static_cast<uint16_t>((std::min)(static_cast<uint32_t>(b1), kMaxBones - 1u));
        float w[4] = { static_cast<float>(bw0) / 100.0f, 1.0f - static_cast<float>(bw0) / 100.0f, 0.0f, 0.0f };
        normalize_weights_u8(w, v.weights);
    }

    constexpr uint32_t kMaxPmdIndices = 16000000u;
    uint32_t icount = 0;
    if (!r.read(icount) || icount < 3 || (icount % 3u) != 0u || icount > kMaxPmdIndices ||
        static_cast<uint64_t>(icount) * 2ULL > r.remaining()) {
        return false;
    }
    out.indices.resize(icount);
    for (uint32_t t = 0; t < icount; t += 3u) {
        uint16_t i0 = 0, i1 = 0, i2 = 0;
        if (!r.read(i0) || !r.read(i1) || !r.read(i2)) return false;
        out.indices[t + 0] = (i0 < vcount) ? i0 : 0u;
        out.indices[t + 1] = (i2 < vcount) ? i2 : 0u;
        out.indices[t + 2] = (i1 < vcount) ? i1 : 0u;
    }

    std::wstring base_dir = parent_dir_w(path);
    uint32_t mcount = 0;
    uint32_t idx_cursor = 0;
    if (r.read(mcount) && mcount > 0 && mcount < 4096u) {
        for (uint32_t i = 0; i < mcount; ++i) {
            float diff[3], alpha, spec_pow, spec[3], amb[3];
            uint8_t toon = 0, edge = 0;
            uint32_t fvc = 0;
            char tex_buf[20] = {};
            if (!r.read(diff) || !r.read(alpha) || !r.read(spec_pow) || !r.read(spec) ||
                !r.read(amb) || !r.read(toon) || !r.read(edge) || !r.read(fvc) || !r.read_bytes(tex_buf, 20)) {
                break;
            }
            CpuMaterialData md{};
            md.base_color[0] = srgb_to_linear_scalar(diff[0]);
            md.base_color[1] = srgb_to_linear_scalar(diff[1]);
            md.base_color[2] = srgb_to_linear_scalar(diff[2]);
            md.base_color[3] = clamp_f(alpha, 0.0f, 1.0f);
            md.metallic      = 0.05f;
            md.roughness     = clamp_f(std::sqrt(2.0f / (clamp_f(spec_pow, 1.0f, 500.0f) + 2.0f)), 0.15f, 0.95f);
            if (md.base_color[3] < 0.99f) md.alpha_mode = AlphaMode::Blend;

            std::wstring tname = cp932_to_wide(tex_buf, 20);
            size_t star = tname.find(L'*');
            if (star != std::wstring::npos) tname = tname.substr(0, star);
            if (!tname.empty()) {
                std::wstring tpath = resolve_contained_asset_path_w(base_dir, tname);
                CpuTextureData td;
                if (!tpath.empty() && decode_image_wic_file(tpath, td, true)) {
                    md.albedo_tex = static_cast<int>(out.textures.size());
                    out.textures.push_back(std::move(td));
                }
            }

            int mat_idx = static_cast<int>(out.materials.size());
            out.materials.push_back(md);
            uint32_t take = (std::min)(fvc, static_cast<uint32_t>(out.indices.size()) - idx_cursor);
            take = (take / 3u) * 3u;
            if (take >= 3) out.submeshes.push_back({ idx_cursor, take, mat_idx, -1 });
            idx_cursor += take;
        }
    }

    if (out.materials.empty()) out.materials.push_back(CpuMaterialData{});
    if (out.submeshes.empty()) out.submeshes.push_back({ 0, static_cast<uint32_t>(out.indices.size()), 0, -1 });

    uint16_t bcount = 0;
    if (r.ok() && r.remaining() >= 2 && r.read(bcount) && bcount > 0) {
        size_t nb = (std::min)(static_cast<size_t>(bcount), static_cast<size_t>(kMaxBones));
        out.skeleton.nodes.resize(nb);
        out.skeleton.joint_nodes.resize(nb);
        out.skeleton.inv_bind_matrices.resize(nb);
        std::vector<XMFLOAT3> wp(nb, { 0, 0, 0 });
        for (uint16_t i = 0; i < bcount; ++i) {
            char bname[20];
            uint16_t parent = 0xFFFFu, tail = 0;
            uint8_t btype = 0;
            uint16_t ik_p = 0;
            float bp[3] = {};
            if (!r.read_bytes(bname, 20) || !r.read(parent) || !r.read(tail) ||
                !r.read(btype) || !r.read(ik_p) || !r.read(bp)) {
                break;
            }
            if (i < nb) {
                wp[i] = { bp[0], bp[1], -bp[2] };
                out.skeleton.nodes[i].parent  = (parent != 0xFFFFu && parent < nb) ? static_cast<int32_t>(parent) : -1;
                out.skeleton.nodes[i].name_jp = cp932_to_wide(bname, 20);
                out.skeleton.joint_nodes[i]   = static_cast<int32_t>(i);
            }
        }
        for (size_t i = 0; i < nb; ++i) {
            int32_t p = out.skeleton.nodes[i].parent;
            XMFLOAT3 rel = wp[i];
            if (p >= 0 && static_cast<size_t>(p) < nb) {
                rel.x -= wp[static_cast<size_t>(p)].x;
                rel.y -= wp[static_cast<size_t>(p)].y;
                rel.z -= wp[static_cast<size_t>(p)].z;
            }
            out.skeleton.nodes[i].translation[0] = rel.x;
            out.skeleton.nodes[i].translation[1] = rel.y;
            out.skeleton.nodes[i].translation[2] = rel.z;
            XMStoreFloat4x4(&out.skeleton.inv_bind_matrices[i], XMMatrixTranslation(-wp[i].x, -wp[i].y, -wp[i].z));
        }
        out.skeleton.has_skin = true;
    }

    out.format_name = "pmd";
    finalize_model_geometry(out, false, true);
    return out.valid;
}

void build_sphere(CpuModelData& out, float radius = 1.15f, uint32_t slices = 48, uint32_t stacks = 32) {
    out.vertices.reserve((stacks + 1u) * (slices + 1u));
    out.indices.reserve(stacks * slices * 6u);

    for (uint32_t y = 0; y <= stacks; ++y) {
        float v     = static_cast<float>(y) / static_cast<float>(stacks);
        float theta = v * kPi;
        float sin_t = std::sin(theta);
        float cos_t = std::cos(theta);

        for (uint32_t x = 0; x <= slices; ++x) {
            float u     = static_cast<float>(x) / static_cast<float>(slices);
            float phi   = u * kTwoPi;
            float sin_p = std::sin(phi);
            float cos_p = std::cos(phi);

            float nx = sin_t * cos_p;
            float ny = cos_t;
            float nz = sin_t * sin_p;

            Vertex3D vt{};
            vt.pos[0]    = radius * nx;
            vt.pos[1]    = radius * ny;
            vt.pos[2]    = radius * nz;
            vt.normal[0] = nx;
            vt.normal[1] = ny;
            vt.normal[2] = nz;
            vt.tangent[0] = -sin_p;
            vt.tangent[1] =  0.0f;
            vt.tangent[2] =  cos_p;
            vt.tangent[3] =  1.0f;
            vt.uv[0] = u;
            vt.uv[1] = v;
            out.vertices.push_back(vt);
        }
    }

    uint32_t stride = slices + 1u;
    for (uint32_t y = 0; y < stacks; ++y) {
        for (uint32_t x = 0; x < slices; ++x) {
            uint32_t a = y * stride + x;
            uint32_t b = a + 1u;
            uint32_t c = (y + 1u) * stride + x;
            uint32_t d = c + 1u;
            out.indices.push_back(a); out.indices.push_back(b); out.indices.push_back(d);
            out.indices.push_back(a); out.indices.push_back(d); out.indices.push_back(c);
        }
    }
    out.materials.push_back(CpuMaterialData{});
    out.submeshes.push_back({ 0, static_cast<uint32_t>(out.indices.size()), 0, -1 });
    out.format_name = "procedural:sphere";
    finalize_model_geometry(out, false, false);
}

void build_torus(CpuModelData& out, float R = 0.92f, float r = 0.34f, uint32_t nu = 48, uint32_t nv = 24) {
    out.vertices.reserve((nu + 1u) * (nv + 1u));
    out.indices.reserve(nu * nv * 6u);

    for (uint32_t iu = 0; iu <= nu; ++iu) {
        float u  = static_cast<float>(iu) / static_cast<float>(nu);
        float au = u * kTwoPi;
        float cu = std::cos(au), su = std::sin(au);
        float w1 = 0.5f + 0.5f * std::sin(au);
        float w0 = 1.0f - w1;

        for (uint32_t iv = 0; iv <= nv; ++iv) {
            float v  = static_cast<float>(iv) / static_cast<float>(nv);
            float av = v * kTwoPi;
            float cv = std::cos(av), sv = std::sin(av);

            float ring = R + r * cv;
            Vertex3D vt{};
            vt.pos[0]    = ring * cu;
            vt.pos[1]    = r * sv;
            vt.pos[2]    = ring * su;
            vt.normal[0] = cv * cu;
            vt.normal[1] = sv;
            vt.normal[2] = cv * su;
            vt.tangent[0] = -su;
            vt.tangent[1] =  0.0f;
            vt.tangent[2] =  cu;
            vt.tangent[3] =  1.0f;
            vt.uv[0] = u * 2.0f;
            vt.uv[1] = v;
            vt.joints[0] = 0;
            vt.joints[1] = 1;
            float wf[4] = { w0, w1, 0.0f, 0.0f };
            normalize_weights_u8(wf, vt.weights);
            out.vertices.push_back(vt);
        }
    }

    uint32_t stride = nv + 1u;
    for (uint32_t iu = 0; iu < nu; ++iu) {
        for (uint32_t iv = 0; iv < nv; ++iv) {
            uint32_t a = iu * stride + iv;
            uint32_t b = (iu + 1u) * stride + iv;
            uint32_t c = b + 1u;
            uint32_t d = a + 1u;
            out.indices.push_back(a); out.indices.push_back(d); out.indices.push_back(c);
            out.indices.push_back(a); out.indices.push_back(c); out.indices.push_back(b);
        }
    }

    out.skeleton.has_skin = true;
    out.skeleton.nodes.resize(2);
    out.skeleton.joint_nodes = { 0, 1 };
    out.skeleton.inv_bind_matrices.resize(2);
    XMStoreFloat4x4(&out.skeleton.inv_bind_matrices[0], XMMatrixIdentity());
    XMStoreFloat4x4(&out.skeleton.inv_bind_matrices[1], XMMatrixIdentity());

    out.materials.push_back(CpuMaterialData{});
    out.submeshes.push_back({ 0, static_cast<uint32_t>(out.indices.size()), 0, -1 });
    out.format_name = "procedural:torus";
    finalize_model_geometry(out, false, false);
}

void build_rounded_cube(CpuModelData& out, float half_extent = 0.85f, float bevel = 0.16f, uint32_t seg = 10) {
    float inner = (std::max)(half_extent - bevel, 0.05f);
    struct FaceDef { XMFLOAT3 n; XMFLOAT3 u; XMFLOAT3 v; };
    const FaceDef faces[6] = {
        { { 0,  0,  1}, { 1, 0,  0}, {0,  1,  0} },
        { { 0,  0, -1}, {-1, 0,  0}, {0,  1,  0} },
        { { 1,  0,  0}, { 0, 0, -1}, {0,  1,  0} },
        { {-1,  0,  0}, { 0, 0,  1}, {0,  1,  0} },
        { { 0,  1,  0}, { 1, 0,  0}, {0,  0, -1} },
        { { 0, -1,  0}, { 1, 0,  0}, {0,  0,  1} },
    };

    for (const auto& f : faces) {
        uint32_t base = static_cast<uint32_t>(out.vertices.size());
        XMVECTOR vn = XMLoadFloat3(&f.n);
        XMVECTOR vu = XMLoadFloat3(&f.u);
        XMVECTOR vv = XMLoadFloat3(&f.v);

        for (uint32_t iy = 0; iy <= seg; ++iy) {
            float ty = (static_cast<float>(iy) / static_cast<float>(seg)) * 2.0f - 1.0f;
            for (uint32_t ix = 0; ix <= seg; ++ix) {
                float tx = (static_cast<float>(ix) / static_cast<float>(seg)) * 2.0f - 1.0f;
                XMVECTOR p_cube = (vn + vu * tx + vv * ty) * half_extent;
                XMFLOAT3 pc{};
                XMStoreFloat3(&pc, p_cube);

                XMFLOAT3 cl{
                    clamp_f(pc.x, -inner, inner),
                    clamp_f(pc.y, -inner, inner),
                    clamp_f(pc.z, -inner, inner)
                };
                XMVECTOR delta = XMVectorSet(pc.x - cl.x, pc.y - cl.y, pc.z - cl.z, 0.0f);
                XMVECTOR nrm   = XMVector3LengthSq(delta);
                XMVECTOR dir   = (XMVectorGetX(nrm) > 1e-8f) ? XMVector3Normalize(delta) : vn;
                XMVECTOR pos   = XMLoadFloat3(&cl) + dir * bevel;

                XMVECTOR tan = vu - dir * XMVector3Dot(vu, dir);
                tan = (XMVectorGetX(XMVector3LengthSq(tan)) > 1e-8f) ? XMVector3Normalize(tan) : vu;

                Vertex3D vt{};
                XMStoreFloat3(reinterpret_cast<XMFLOAT3*>(vt.pos), pos);
                XMStoreFloat3(reinterpret_cast<XMFLOAT3*>(vt.normal), dir);
                XMFLOAT3 tf{};
                XMStoreFloat3(&tf, tan);
                vt.tangent[0] = tf.x; vt.tangent[1] = tf.y; vt.tangent[2] = tf.z; vt.tangent[3] = 1.0f;
                vt.uv[0] = static_cast<float>(ix) / static_cast<float>(seg);
                vt.uv[1] = 1.0f - static_cast<float>(iy) / static_cast<float>(seg);
                out.vertices.push_back(vt);
            }
        }

        uint32_t stride = seg + 1u;
        for (uint32_t iy = 0; iy < seg; ++iy) {
            for (uint32_t ix = 0; ix < seg; ++ix) {
                uint32_t a = base + iy * stride + ix;
                uint32_t b = a + 1u;
                uint32_t c = base + (iy + 1u) * stride + ix;
                uint32_t d = c + 1u;
                out.indices.push_back(a); out.indices.push_back(b); out.indices.push_back(d);
                out.indices.push_back(a); out.indices.push_back(d); out.indices.push_back(c);
            }
        }
    }

    out.materials.push_back(CpuMaterialData{});
    out.submeshes.push_back({ 0, static_cast<uint32_t>(out.indices.size()), 0, -1 });
    out.format_name = "procedural:rounded_cube";
    finalize_model_geometry(out, false, false);
}

void build_icosahedron(CpuModelData& out, float radius = 1.18f) {
    const float phi = (1.0f + std::sqrt(5.0f)) * 0.5f;
    const XMFLOAT3 raw_v[12] = {
        {-1,  phi, 0}, { 1,  phi, 0}, {-1, -phi, 0}, { 1, -phi, 0},
        { 0, -1,  phi}, { 0,  1,  phi}, { 0, -1, -phi}, { 0,  1, -phi},
        { phi, 0, -1}, { phi, 0,  1}, {-phi, 0, -1}, {-phi, 0,  1}
    };
    const uint32_t faces[20][3] = {
        {0,11,5},{0,5,1},{0,1,7},{0,7,10},{0,10,11},
        {1,5,9},{5,11,4},{11,10,2},{10,7,6},{7,1,8},
        {3,9,4},{3,4,2},{3,2,6},{3,6,8},{3,8,9},
        {4,9,5},{2,4,11},{6,2,10},{8,6,7},{9,8,1}
    };

    for (int f = 0; f < 20; ++f) {
        XMVECTOR p0 = XMVector3Normalize(XMLoadFloat3(&raw_v[faces[f][0]])) * radius;
        XMVECTOR p1 = XMVector3Normalize(XMLoadFloat3(&raw_v[faces[f][1]])) * radius;
        XMVECTOR p2 = XMVector3Normalize(XMLoadFloat3(&raw_v[faces[f][2]])) * radius;
        XMVECTOR fn = XMVector3Normalize(XMVector3Cross(p1 - p0, p2 - p0));
        XMVECTOR ft = XMVector3Normalize(p1 - p0);

        uint32_t base = static_cast<uint32_t>(out.vertices.size());
        XMVECTOR ps[3] = { p0, p1, p2 };
        float uvs[3][2] = { {0.0f, 0.0f}, {1.0f, 0.0f}, {0.5f, 1.0f} };
        for (int k = 0; k < 3; ++k) {
            Vertex3D vt{};
            XMStoreFloat3(reinterpret_cast<XMFLOAT3*>(vt.pos), ps[k]);
            XMStoreFloat3(reinterpret_cast<XMFLOAT3*>(vt.normal), fn);
            XMFLOAT3 tf{};
            XMStoreFloat3(&tf, ft);
            vt.tangent[0] = tf.x; vt.tangent[1] = tf.y; vt.tangent[2] = tf.z; vt.tangent[3] = 1.0f;
            vt.uv[0] = uvs[k][0]; vt.uv[1] = uvs[k][1];
            out.vertices.push_back(vt);
        }
        out.indices.push_back(base + 0);
        out.indices.push_back(base + 1);
        out.indices.push_back(base + 2);
    }

    out.materials.push_back(CpuMaterialData{});
    out.submeshes.push_back({ 0, static_cast<uint32_t>(out.indices.size()), 0, -1 });
    out.format_name = "procedural:icosahedron";
    finalize_model_geometry(out, false, false);
}

void build_beveled_grid(CpuModelData& out) {
    const int N = 5;
    const float spacing = 0.48f;
    const float tile_half = 0.20f;
    for (int gz = 0; gz < N; ++gz) {
        for (int gx = 0; gx < N; ++gx) {
            float cx = (static_cast<float>(gx) - 2.0f) * spacing;
            float cz = (static_cast<float>(gz) - 2.0f) * spacing;
            float dist = std::sqrt(cx * cx + cz * cz);
            float h = 0.16f + 0.42f * std::exp(-dist * dist * 0.9f);

            CpuModelData box;
            build_rounded_cube(box, tile_half, 0.035f, 3);
            uint32_t base = static_cast<uint32_t>(out.vertices.size());
            for (auto& v : box.vertices) {
                v.pos[0] += cx;
                v.pos[1]  = (v.pos[1] / tile_half) * h;
                v.pos[2] += cz;
                out.vertices.push_back(v);
            }
            for (uint32_t idx : box.indices) {
                out.indices.push_back(base + idx);
            }
        }
    }
    out.materials.push_back(CpuMaterialData{});
    out.submeshes.push_back({ 0, static_cast<uint32_t>(out.indices.size()), 0, -1 });
    out.format_name = "procedural:beveled_grid";
    finalize_model_geometry(out, false, false);
}

void build_ground_plane(CpuModelData& out, float half_size = 7.0f, uint32_t div = 8) {
    out.vertices.reserve((div + 1u) * (div + 1u));
    out.indices.reserve(div * div * 6u);
    for (uint32_t iz = 0; iz <= div; ++iz) {
        float v = static_cast<float>(iz) / static_cast<float>(div);
        float z = (v * 2.0f - 1.0f) * half_size;
        for (uint32_t ix = 0; ix <= div; ++ix) {
            float u = static_cast<float>(ix) / static_cast<float>(div);
            float x = (u * 2.0f - 1.0f) * half_size;
            Vertex3D vt{};
            vt.pos[0] = x; vt.pos[1] = 0.0f; vt.pos[2] = z;
            vt.normal[0] = 0.0f; vt.normal[1] = 1.0f; vt.normal[2] = 0.0f;
            vt.tangent[0] = 1.0f; vt.tangent[1] = 0.0f; vt.tangent[2] = 0.0f; vt.tangent[3] = 1.0f;
            vt.uv[0] = u * 4.0f; vt.uv[1] = v * 4.0f;
            out.vertices.push_back(vt);
        }
    }
    uint32_t stride = div + 1u;
    for (uint32_t iz = 0; iz < div; ++iz) {
        for (uint32_t ix = 0; ix < div; ++ix) {
            uint32_t a = iz * stride + ix;
            uint32_t b = a + 1u;
            uint32_t c = (iz + 1u) * stride + ix;
            uint32_t d = c + 1u;
            out.indices.push_back(a); out.indices.push_back(c); out.indices.push_back(d);
            out.indices.push_back(a); out.indices.push_back(d); out.indices.push_back(b);
        }
    }
    CpuMaterialData floor_mat{};
    floor_mat.base_color[0] = 0.22f;
    floor_mat.base_color[1] = 0.24f;
    floor_mat.base_color[2] = 0.28f;
    floor_mat.base_color[3] = 1.0f;
    floor_mat.metallic      = 0.08f;
    floor_mat.roughness     = 0.55f;
    out.materials.push_back(floor_mat);
    out.submeshes.push_back({ 0, static_cast<uint32_t>(out.indices.size()), 0, -1 });
    out.format_name = "procedural:ground_plane";
    finalize_model_geometry(out, false, false);
}

void matrix_to_dual_quat(const XMMATRIX& m, XMFLOAT4& out_real, XMFLOAT4& out_dual) noexcept {
    XMVECTOR scale{}, rot{}, trans{};
    if (!XMMatrixDecompose(&scale, &rot, &trans, m) ||
        XMVector4IsNaN(rot) || XMVector4IsInfinite(rot) ||
        XMVector3IsNaN(trans) || XMVector3IsInfinite(trans) ||
        XMVectorGetX(XMVector4LengthSq(rot)) <= 1e-12f) {
        out_real = { 0.0f, 0.0f, 0.0f, 1.0f };
        out_dual = { 0.0f, 0.0f, 0.0f, 0.0f };
        return;
    }
    rot = XMQuaternionNormalize(rot);
    XMFLOAT4 qr{};
    XMFLOAT3 t{};
    XMStoreFloat4(&qr, rot);
    XMStoreFloat3(&t, trans);

    if (qr.w < 0.0f) {
        qr.x = -qr.x; qr.y = -qr.y; qr.z = -qr.z; qr.w = -qr.w;
    }

    out_real = qr;
    out_dual.x =  0.5f * ( t.x * qr.w + t.y * qr.z - t.z * qr.y);
    out_dual.y =  0.5f * (-t.x * qr.z + t.y * qr.w + t.z * qr.x);
    out_dual.z =  0.5f * ( t.x * qr.y - t.y * qr.x + t.z * qr.w);
    out_dual.w = -0.5f * ( t.x * qr.x + t.y * qr.y + t.z * qr.z);
}

void sample_channel(const AnimChannel& ch, float t, float out_v[4]) noexcept {
    const int comps = (ch.path == AnimPath::Rotation) ? 4 : 3;
    const size_t n  = ch.times.size();
    if (n == 0) return;

    auto read_key = [&](size_t idx, float dst[4]) {
        size_t stride = (ch.interp == AnimInterp::CubicSpline) ? static_cast<size_t>(comps * 3) : static_cast<size_t>(comps);
        size_t offset = (ch.interp == AnimInterp::CubicSpline) ? static_cast<size_t>(comps) : 0u;
        size_t base = idx * stride + offset;
        for (int c = 0; c < comps; ++c) {
            dst[c] = (base + static_cast<size_t>(c) < ch.values.size()) ? ch.values[base + static_cast<size_t>(c)] : 0.0f;
        }
    };

    if (!std::isfinite(t) || n == 1 || t <= ch.times.front()) {
        read_key(0, out_v);
        return;
    }
    if (t >= ch.times.back()) {
        read_key(n - 1u, out_v);
        return;
    }

    auto it = std::upper_bound(ch.times.begin(), ch.times.end(), t);
    if (it == ch.times.begin()) {
        read_key(0, out_v);
        return;
    }
    if (it == ch.times.end()) {
        read_key(n - 1u, out_v);
        return;
    }
    size_t i1 = static_cast<size_t>(it - ch.times.begin());
    size_t i0 = i1 - 1u;
    float dt = (std::max)(ch.times[i1] - ch.times[i0], 1e-6f);
    float s  = clamp_f((t - ch.times[i0]) / dt, 0.0f, 1.0f);

    float v0[4] = {}, v1[4] = {};
    read_key(i0, v0);
    if (ch.interp == AnimInterp::Step) {
        for (int c = 0; c < comps; ++c) out_v[c] = v0[c];
        return;
    }
    read_key(i1, v1);

    if (ch.path == AnimPath::Rotation) {
        XMVECTOR q0_raw = XMVectorSet(v0[0], v0[1], v0[2], v0[3]);
        XMVECTOR q1_raw = XMVectorSet(v1[0], v1[1], v1[2], v1[3]);
        XMVECTOR q0 = (XMVectorGetX(XMVector4LengthSq(q0_raw)) > 1e-12f) ? XMQuaternionNormalize(q0_raw) : XMQuaternionIdentity();
        XMVECTOR q1 = (XMVectorGetX(XMVector4LengthSq(q1_raw)) > 1e-12f) ? XMQuaternionNormalize(q1_raw) : XMQuaternionIdentity();
        XMVECTOR qr = XMQuaternionSlerp(q0, q1, s);
        XMStoreFloat4(reinterpret_cast<XMFLOAT4*>(out_v), qr);
    } else {
        for (int c = 0; c < comps; ++c) {
            out_v[c] = v0[c] + (v1[c] - v0[c]) * s;
        }
    }
}

}

void finalize_model_geometry(CpuModelData& model, bool compute_normals_if_missing, bool compute_tangents_if_missing) {
    model.valid = false;
    if (model.vertices.empty() || model.indices.size() < 3) return;

    float mn[3] = {  1e30f,  1e30f,  1e30f };
    float mx[3] = { -1e30f, -1e30f, -1e30f };
    bool any_bad_normal = false;
    for (auto& v : model.vertices) {
        for (int c = 0; c < 3; ++c) {
            if (!std::isfinite(v.pos[c])) v.pos[c] = 0.0f;
            const float p = v.pos[c];
            if (p < mn[c]) mn[c] = p;
            if (p > mx[c]) mx[c] = p;
        }
        if (!std::isfinite(v.uv[0])) v.uv[0] = 0.0f;
        if (!std::isfinite(v.uv[1])) v.uv[1] = 0.0f;
        const float nl2 = v.normal[0] * v.normal[0] + v.normal[1] * v.normal[1] + v.normal[2] * v.normal[2];
        if (!std::isfinite(nl2) || nl2 < 1e-6f) {
            v.normal[0] = v.normal[1] = v.normal[2] = 0.0f;
            any_bad_normal = true;
        }
        const float tl2 = v.tangent[0] * v.tangent[0] + v.tangent[1] * v.tangent[1] + v.tangent[2] * v.tangent[2];
        if (!std::isfinite(tl2) || !std::isfinite(v.tangent[3])) {
            v.tangent[0] = v.tangent[1] = v.tangent[2] = 0.0f;
            v.tangent[3] = 1.0f;
        }
    }
    for (int c = 0; c < 3; ++c) {
        model.bbox_min[c] = mn[c];
        model.bbox_max[c] = mx[c];
        model.center[c]   = 0.5f * (mn[c] + mx[c]);
    }
    float max_r2 = 0.0f;
    for (const auto& v : model.vertices) {
        float dx = v.pos[0] - model.center[0];
        float dy = v.pos[1] - model.center[1];
        float dz = v.pos[2] - model.center[2];
        float r2 = dx * dx + dy * dy + dz * dz;
        if (r2 > max_r2) max_r2 = r2;
    }
    model.radius = (std::max)(std::sqrt(max_r2), 1e-4f);

    if (compute_normals_if_missing || any_bad_normal) {
        std::vector<XMFLOAT3> acc(model.vertices.size(), { 0.0f, 0.0f, 0.0f });
        for (size_t i = 0; i + 2 < model.indices.size(); i += 3) {
            uint32_t i0 = model.indices[i + 0];
            uint32_t i1 = model.indices[i + 1];
            uint32_t i2 = model.indices[i + 2];
            if (i0 >= model.vertices.size() || i1 >= model.vertices.size() || i2 >= model.vertices.size()) continue;
            XMVECTOR p0 = XMLoadFloat3(reinterpret_cast<const XMFLOAT3*>(model.vertices[i0].pos));
            XMVECTOR p1 = XMLoadFloat3(reinterpret_cast<const XMFLOAT3*>(model.vertices[i1].pos));
            XMVECTOR p2 = XMLoadFloat3(reinterpret_cast<const XMFLOAT3*>(model.vertices[i2].pos));
            XMVECTOR fn = XMVector3Cross(p1 - p0, p2 - p0);
            XMFLOAT3 fnf{};
            XMStoreFloat3(&fnf, fn);
            for (uint32_t idx : { i0, i1, i2 }) {
                acc[idx].x += fnf.x; acc[idx].y += fnf.y; acc[idx].z += fnf.z;
            }
        }
        for (size_t i = 0; i < model.vertices.size(); ++i) {
            float l2 = model.vertices[i].normal[0] * model.vertices[i].normal[0] +
                       model.vertices[i].normal[1] * model.vertices[i].normal[1] +
                       model.vertices[i].normal[2] * model.vertices[i].normal[2];
            if (!std::isfinite(l2) || l2 < 1e-6f) {
                XMVECTOR n = XMLoadFloat3(&acc[i]);
                float nl = XMVectorGetX(XMVector3Length(n));
                if (std::isfinite(nl) && nl > 1e-6f) n = XMVectorScale(n, 1.0f / nl);
                else n = XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);
                XMStoreFloat3(reinterpret_cast<XMFLOAT3*>(model.vertices[i].normal), n);
            }
        }
    }

    if (compute_tangents_if_missing) {
        std::vector<XMFLOAT3> tan1(model.vertices.size(), { 0.0f, 0.0f, 0.0f });
        std::vector<XMFLOAT3> tan2(model.vertices.size(), { 0.0f, 0.0f, 0.0f });

        for (size_t i = 0; i + 2 < model.indices.size(); i += 3) {
            uint32_t i0 = model.indices[i + 0];
            uint32_t i1 = model.indices[i + 1];
            uint32_t i2 = model.indices[i + 2];
            if (i0 >= model.vertices.size() || i1 >= model.vertices.size() || i2 >= model.vertices.size()) continue;
            const auto& v0 = model.vertices[i0];
            const auto& v1 = model.vertices[i1];
            const auto& v2 = model.vertices[i2];

            float x1 = v1.pos[0] - v0.pos[0], x2 = v2.pos[0] - v0.pos[0];
            float y1 = v1.pos[1] - v0.pos[1], y2 = v2.pos[1] - v0.pos[1];
            float z1 = v1.pos[2] - v0.pos[2], z2 = v2.pos[2] - v0.pos[2];
            float s1 = v1.uv[0]  - v0.uv[0],  s2 = v2.uv[0]  - v0.uv[0];
            float t1 = v1.uv[1]  - v0.uv[1],  t2 = v2.uv[1]  - v0.uv[1];

            float denom = s1 * t2 - s2 * t1;
            if (std::abs(denom) < 1e-8f) continue;
            float inv = 1.0f / denom;

            XMFLOAT3 sdir{ (t2 * x1 - t1 * x2) * inv, (t2 * y1 - t1 * y2) * inv, (t2 * z1 - t1 * z2) * inv };
            XMFLOAT3 tdir{ (s1 * x2 - s2 * x1) * inv, (s1 * y2 - s2 * y1) * inv, (s1 * z2 - s2 * z1) * inv };

            for (uint32_t idx : { i0, i1, i2 }) {
                tan1[idx].x += sdir.x; tan1[idx].y += sdir.y; tan1[idx].z += sdir.z;
                tan2[idx].x += tdir.x; tan2[idx].y += tdir.y; tan2[idx].z += tdir.z;
            }
        }

        for (size_t i = 0; i < model.vertices.size(); ++i) {
            auto& v = model.vertices[i];
            float tl2 = v.tangent[0] * v.tangent[0] + v.tangent[1] * v.tangent[1] + v.tangent[2] * v.tangent[2];
            if (tl2 > 1e-4f) continue;

            XMVECTOR n  = XMVector3Normalize(XMLoadFloat3(reinterpret_cast<const XMFLOAT3*>(v.normal)));
            XMVECTOR t1 = XMLoadFloat3(&tan1[i]);
            XMVECTOR t2 = XMLoadFloat3(&tan2[i]);

            XMVECTOR t = t1 - n * XMVector3Dot(n, t1);
            float len = XMVectorGetX(XMVector3Length(t));
            if (len > 1e-6f) {
                t = XMVectorScale(t, 1.0f / len);
            } else {
                XMFLOAT3 nf{};
                XMStoreFloat3(&nf, n);
                XMVECTOR up = (std::abs(nf.y) < 0.99f) ? XMVectorSet(0, 1, 0, 0) : XMVectorSet(1, 0, 0, 0);
                t = XMVector3Normalize(XMVector3Cross(up, n));
            }
            float w = (XMVectorGetX(XMVector3Dot(XMVector3Cross(n, t), t2)) < 0.0f) ? -1.0f : 1.0f;
            XMFLOAT3 tf{};
            XMStoreFloat3(&tf, t);
            v.tangent[0] = tf.x; v.tangent[1] = tf.y; v.tangent[2] = tf.z; v.tangent[3] = w;
        }
    }

    if (model.materials.empty()) {
        model.materials.push_back(CpuMaterialData{});
    }
    if (model.submeshes.empty()) {
        model.submeshes.push_back({ 0, static_cast<uint32_t>(model.indices.size()), 0, -1 });
    }
    model.valid = true;
}

bool build_procedural_mesh(ProceduralMeshType type, CpuModelData& out) {
    out = CpuModelData{};
    switch (type) {
        case ProceduralMeshType::Sphere:      build_sphere(out);       break;
        case ProceduralMeshType::RoundedCube: build_rounded_cube(out); break;
        case ProceduralMeshType::Torus:       build_torus(out);        break;
        case ProceduralMeshType::Icosahedron: build_icosahedron(out);  break;
        case ProceduralMeshType::BeveledGrid: build_beveled_grid(out); break;
        case ProceduralMeshType::GroundPlane: build_ground_plane(out); break;
        default:                              build_sphere(out);       break;
    }
    return out.valid;
}

bool load_model_from_file(const std::wstring& path, CpuModelData& out) {
    out = CpuModelData{};
    if (path.empty()) return false;
    std::wstring ext = get_lower_ext_w(path);
    if (ext == L".glb" || ext == L".gltf") return load_gltf_or_glb(path, out);
    if (ext == L".obj")                    return load_wavefront_obj(path, out);
    if (ext == L".pmx")                    return load_mmd_pmx(path, out);
    if (ext == L".pmd")                    return load_mmd_pmd(path, out);
    if (load_gltf_or_glb(path, out)) return true;
    if (load_mmd_pmx(path, out))     return true;
    return load_wavefront_obj(path, out);
}

void evaluate_dual_quats(
    const SkeletonData& skel,
    float anim_time,
    int anim_clip,
    float dq_twist_deg,
    DualQuatPalette& out_palette,
    const VmdMotionData* vmd)
{
    for (uint32_t i = 0; i < kMaxBones; ++i) {
        out_palette.bones[i].real_q = { 0.0f, 0.0f, 0.0f, 1.0f };
        out_palette.bones[i].dual_q = { 0.0f, 0.0f, 0.0f, 0.0f };
    }
    out_palette.active_bones = 0;
    if (!skel.has_skin || skel.joint_nodes.empty()) return;
    if (!std::isfinite(anim_time)) anim_time = 0.0f;
    if (!std::isfinite(dq_twist_deg)) dq_twist_deg = 0.0f;

    const bool has_vmd = (vmd && vmd->valid && !vmd->bone_tracks.empty());
    if (!has_vmd && skel.clips.empty()) {
        if (std::abs(dq_twist_deg) > 1e-3f && skel.joint_nodes.size() >= 2) {
            float rad = dq_twist_deg * (kPi / 180.0f) * std::sin(anim_time * 1.8f + 1.0f);
            float bob = 0.10f * std::sin(anim_time * 2.2f);
            XMMATRIX m0 = XMMatrixRotationY(-rad) * XMMatrixTranslation(0.0f,  bob, 0.0f);
            XMMATRIX m1 = XMMatrixRotationX( rad) * XMMatrixTranslation(0.0f, -bob, 0.0f);
            matrix_to_dual_quat(m0, out_palette.bones[0].real_q, out_palette.bones[0].dual_q);
            matrix_to_dual_quat(m1, out_palette.bones[1].real_q, out_palette.bones[1].dual_q);
            out_palette.active_bones = 2;
        }
        return;
    }

    std::vector<SkeletonNode> pose = skel.nodes;
    if (has_vmd) {
        apply_vmd_bone_pose(*vmd, anim_time, pose);
    } else {
        size_t clip_idx = static_cast<size_t>(clamp_i(anim_clip, 0, static_cast<int>(skel.clips.size()) - 1));
        const AnimClip& clip = skel.clips[clip_idx];
        float t = anim_time;
        if (clip.duration > 1e-4f) {
            t = std::fmod(t, clip.duration);
            if (t < 0.0f) t += clip.duration;
        }

        for (const auto& ch : clip.channels) {
            if (ch.path == AnimPath::Weights) continue;
            if (ch.node_index < 0 || static_cast<size_t>(ch.node_index) >= pose.size()) continue;
            SkeletonNode& n = pose[static_cast<size_t>(ch.node_index)];
            n.has_matrix = false;
            float val[4] = {};
            sample_channel(ch, t, val);
            if (ch.path == AnimPath::Translation) {
                n.translation[0] = val[0]; n.translation[1] = val[1]; n.translation[2] = val[2];
            } else if (ch.path == AnimPath::Rotation) {
                n.rotation[0] = val[0]; n.rotation[1] = val[1]; n.rotation[2] = val[2]; n.rotation[3] = val[3];
            } else if (ch.path == AnimPath::Scale) {
                n.scale[0] = val[0]; n.scale[1] = val[1]; n.scale[2] = val[2];
            }
        }
    }

    std::vector<XMMATRIX> global_m(pose.size(), XMMatrixIdentity());
    std::vector<uint8_t>  computed(pose.size(), 0u);
    auto calc_global = [&](auto&& self, size_t idx, int depth) -> XMMATRIX {
        if (idx >= pose.size() || depth > 128) return XMMatrixIdentity();
        if (computed[idx]) return global_m[idx];
        XMMATRIX loc = node_local_matrix(pose[idx]);
        int32_t p = pose[idx].parent;
        XMMATRIX res = (p >= 0 && static_cast<size_t>(p) < pose.size())
            ? (loc * self(self, static_cast<size_t>(p), depth + 1))
            : loc;
        global_m[idx] = res;
        computed[idx] = 1u;
        return res;
    };
    for (size_t i = 0; i < pose.size(); ++i) {
        calc_global(calc_global, i, 0);
    }

    uint32_t nb = static_cast<uint32_t>((std::min)(skel.joint_nodes.size(), static_cast<size_t>(kMaxBones)));
    for (uint32_t b = 0; b < nb; ++b) {
        int32_t ni = skel.joint_nodes[b];
        if (ni < 0 || static_cast<size_t>(ni) >= global_m.size()) continue;
        XMMATRIX ibm = (b < skel.inv_bind_matrices.size())
            ? XMLoadFloat4x4(&skel.inv_bind_matrices[b])
            : XMMatrixIdentity();
        XMMATRIX skin_m = ibm * global_m[static_cast<size_t>(ni)];
        matrix_to_dual_quat(skin_m, out_palette.bones[b].real_q, out_palette.bones[b].dual_q);
    }
    out_palette.active_bones = nb;
}

void evaluate_morph_weights(
    const SkeletonData& skel,
    const std::vector<MorphTarget>& targets,
    const VmdMotionData* vmd,
    float anim_time,
    int anim_clip,
    int manual_index,
    float manual_weight,
    std::vector<float>& out_weights)
{
    out_weights.assign(targets.size(), 0.0f);
    if (targets.empty()) return;
    if (!std::isfinite(anim_time)) anim_time = 0.0f;

    for (size_t i = 0; i < targets.size(); ++i) {
        out_weights[i] = clamp_f(targets[i].default_weight, 0.0f, 1.0f);
    }

    if (vmd && vmd->valid && !vmd->morph_tracks.empty()) {
        evaluate_vmd_morph_weights(*vmd, anim_time, targets, out_weights);
    } else if (!skel.clips.empty()) {
        size_t clip_idx = static_cast<size_t>(clamp_i(anim_clip, 0, static_cast<int>(skel.clips.size()) - 1));
        const AnimClip& clip = skel.clips[clip_idx];
        float t = anim_time;
        if (clip.duration > 1e-4f) {
            t = std::fmod(t, clip.duration);
            if (t < 0.0f) t += clip.duration;
        }
        for (const auto& ch : clip.channels) {
            if (ch.path != AnimPath::Weights || ch.times.empty() || ch.weight_count == 0) continue;
            const size_t wc = ch.weight_count;
            const size_t n  = ch.times.size();
            const size_t stride = (ch.interp == AnimInterp::CubicSpline) ? (wc * 3u) : wc;
            const size_t offset = (ch.interp == AnimInterp::CubicSpline) ? wc : 0u;

            auto read_w = [&](size_t key_idx, size_t wi) -> float {
                const size_t idx = key_idx * stride + offset + wi;
                return (idx < ch.values.size()) ? ch.values[idx] : 0.0f;
            };

            size_t i0 = 0, i1 = 0;
            float s = 0.0f;
            if (!std::isfinite(t) || n == 1 || t <= ch.times.front()) {
                i0 = i1 = 0;
            } else if (t >= ch.times.back()) {
                i0 = i1 = n - 1u;
            } else {
                auto it = std::upper_bound(ch.times.begin(), ch.times.end(), t);
                i1 = (it == ch.times.end()) ? (n - 1u) : static_cast<size_t>(it - ch.times.begin());
                i0 = (i1 > 0) ? (i1 - 1u) : 0u;
                float dt = (std::max)(ch.times[i1] - ch.times[i0], 1e-6f);
                s = (ch.interp == AnimInterp::Step) ? 0.0f : clamp_f((t - ch.times[i0]) / dt, 0.0f, 1.0f);
            }
            const size_t cnt = (std::min)(wc, out_weights.size());
            for (size_t wi = 0; wi < cnt; ++wi) {
                float w0 = read_w(i0, wi);
                float w1 = read_w(i1, wi);
                out_weights[wi] = clamp_f(w0 + (w1 - w0) * s, 0.0f, 1.0f);
            }
        }
    }

    if (std::abs(manual_weight) > 1e-4f) {
        int idx = clamp_i(manual_index, 0, static_cast<int>(out_weights.size()) - 1);
        out_weights[static_cast<size_t>(idx)] = clamp_f(out_weights[static_cast<size_t>(idx)] + manual_weight, 0.0f, 1.0f);
    }
}

MeshInfoSummary summarize_model(const CpuModelData& model) {
    MeshInfoSummary s{};
    s.vertices   = static_cast<int>(model.vertices.size());
    s.indices    = static_cast<int>(model.indices.size());
    s.triangles  = static_cast<int>(model.indices.size() / 3u);
    s.submeshes  = static_cast<int>(model.submeshes.size());
    s.materials  = static_cast<int>(model.materials.size());
    s.textures   = static_cast<int>(model.textures.size());
    s.bones      = static_cast<int>(model.skeleton.joint_nodes.size());
    s.animations = static_cast<int>(model.skeleton.clips.size());
    s.morphs     = static_cast<int>(model.morph_targets.size());
    s.valid      = model.valid ? 1 : 0;
    return s;
}

}

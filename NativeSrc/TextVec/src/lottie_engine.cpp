#include "lottie_engine.hpp"

#include <cctype>
#include <unordered_set>

namespace textvec {

namespace {

struct JsonVal {
    enum class Type : uint8_t { Null, Bool, Num, Str, Arr, Obj };
    Type                                     type = Type::Null;
    bool                                     b    = false;
    double                                   num  = 0.0;
    std::string                              str;
    std::vector<JsonVal>                     arr;
    std::unordered_map<std::string, JsonVal> obj;

    const JsonVal* get(const char* k) const noexcept {
        if (type != Type::Obj) return nullptr;
        auto it = obj.find(k);
        return (it != obj.end()) ? &it->second : nullptr;
    }

    double as_num(double def = 0.0) const noexcept {
        if (type == Type::Num && std::isfinite(num)) return num;
        if (type == Type::Bool) return b ? 1.0 : 0.0;
        return def;
    }

    float as_f(float def = 0.0f) const noexcept {
        double v = as_num(static_cast<double>(def));
        if (!std::isfinite(v)) return def;
        double c = std::clamp(v, -1.0e6, 1.0e6);
        float f = static_cast<float>(c);
        return std::isfinite(f) ? f : def;
    }

    int as_int(int def = 0) const noexcept {
        double v = as_num(static_cast<double>(def));
        if (!std::isfinite(v)) return def;
        v = std::clamp(v, -2147483648.0, 2147483647.0);
        return static_cast<int>(std::llround(v));
    }

    bool as_bool(bool def = false) const noexcept {
        if (type == Type::Bool) return b;
        if (type == Type::Num)  return num != 0.0;
        return def;
    }

    const std::string& as_str() const noexcept {
        static const std::string kEmpty;
        return (type == Type::Str) ? str : kEmpty;
    }
};

class JsonParser {
public:
    explicit JsonParser(const std::string& src) : m_s(src), m_n(src.size()) {}

    bool parse(JsonVal& out) {
        skip_ws();
        if (!parse_val(out, 0)) return false;
        skip_ws();
        return m_p == m_n;
    }

private:
    static constexpr size_t kMaxJsonNodes = 262144;

    const std::string& m_s;
    size_t             m_n = 0;
    size_t             m_p = 0;
    size_t             m_nodes = 0;

    void skip_ws() {
        while (m_p < m_n && (m_s[m_p] == ' ' || m_s[m_p] == '\t' || m_s[m_p] == '\r' || m_s[m_p] == '\n')) ++m_p;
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
        } else if (cp <= 0x10FFFFu) {
            out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        }
    }

    bool read_hex4(uint32_t& out) {
        if (m_p + 4 > m_n) return false;
        uint32_t v = 0;
        for (int i = 0; i < 4; ++i) {
            char c = m_s[m_p++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') v |= static_cast<uint32_t>(10 + c - 'a');
            else if (c >= 'A' && c <= 'F') v |= static_cast<uint32_t>(10 + c - 'A');
            else return false;
        }
        out = v;
        return true;
    }

    bool parse_string(std::string& out) {
        if (m_p >= m_n || m_s[m_p] != '"') return false;
        ++m_p;
        out.clear();
        while (m_p < m_n) {
            char c = m_s[m_p++];
            if (c == '"') return true;
            if (c == '\\') {
                if (m_p >= m_n) return false;
                char e = m_s[m_p++];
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
                        if (!read_hex4(cp)) return false;
                        if (cp >= 0xD800u && cp <= 0xDBFFu) {
                            size_t saved_p = m_p;
                            if (m_p + 6 <= m_n && m_s[m_p] == '\\' && m_s[m_p + 1] == 'u') {
                                m_p += 2;
                                uint32_t lo = 0;
                                if (read_hex4(lo) && lo >= 0xDC00u && lo <= 0xDFFFu) {
                                    cp = 0x10000u + (((cp - 0xD800u) << 10) | (lo - 0xDC00u));
                                } else {
                                    m_p = saved_p;
                                    cp = 0xFFFDu;
                                }
                            } else {
                                cp = 0xFFFDu;
                            }
                        } else if (cp >= 0xDC00u && cp <= 0xDFFFu) {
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

    bool parse_val(JsonVal& out, int depth) {
        if (depth > 64 || ++m_nodes > kMaxJsonNodes) return false;
        skip_ws();
        if (m_p >= m_n) return false;
        char c = m_s[m_p];

        if (c == '{') {
            ++m_p;
            out.type = JsonVal::Type::Obj;
            skip_ws();
            if (m_p < m_n && m_s[m_p] == '}') { ++m_p; return true; }
            while (m_p < m_n) {
                skip_ws();
                std::string k;
                if (!parse_string(k)) return false;
                skip_ws();
                if (m_p >= m_n || m_s[m_p] != ':') return false;
                ++m_p;
                JsonVal v;
                if (!parse_val(v, depth + 1)) return false;
                out.obj[std::move(k)] = std::move(v);
                skip_ws();
                if (m_p < m_n && m_s[m_p] == ',') { ++m_p; continue; }
                if (m_p < m_n && m_s[m_p] == '}') { ++m_p; return true; }
                return false;
            }
            return false;
        }
        if (c == '[') {
            ++m_p;
            out.type = JsonVal::Type::Arr;
            skip_ws();
            if (m_p < m_n && m_s[m_p] == ']') { ++m_p; return true; }
            while (m_p < m_n) {
                JsonVal v;
                if (!parse_val(v, depth + 1)) return false;
                out.arr.push_back(std::move(v));
                skip_ws();
                if (m_p < m_n && m_s[m_p] == ',') { ++m_p; continue; }
                if (m_p < m_n && m_s[m_p] == ']') { ++m_p; return true; }
                return false;
            }
            return false;
        }
        if (c == '"') {
            out.type = JsonVal::Type::Str;
            return parse_string(out.str);
        }
        if (c == 't' && m_s.compare(m_p, 4, "true") == 0) {
            m_p += 4; out.type = JsonVal::Type::Bool; out.b = true; return true;
        }
        if (c == 'f' && m_s.compare(m_p, 5, "false") == 0) {
            m_p += 5; out.type = JsonVal::Type::Bool; out.b = false; return true;
        }
        if (c == 'n' && m_s.compare(m_p, 4, "null") == 0) {
            m_p += 4; out.type = JsonVal::Type::Null; return true;
        }
        if (c == '-' || (c >= '0' && c <= '9')) {
            size_t scan = m_p;
            if (m_s[scan] == '-') ++scan;
            if (scan >= m_n || m_s[scan] < '0' || m_s[scan] > '9') return false;
            if (m_s[scan] == '0' && scan + 1 < m_n && (m_s[scan + 1] == 'x' || m_s[scan + 1] == 'X')) return false;
            const char* start = m_s.c_str() + m_p;
            char* endp = nullptr;
            double v = std::strtod(start, &endp);
            if (endp == start) return false;
            m_p = static_cast<size_t>(endp - m_s.c_str());
            out.type = JsonVal::Type::Num;
            out.num  = std::isfinite(v) ? v : 0.0;
            return true;
        }
        return false;
    }
};

float solve_cubic_bezier_easing(float u, float ox, float oy, float ix, float iy) noexcept {
    u  = clamp_f(u,  0.0f, 1.0f);
    ox = clamp_f(ox, 0.0f, 1.0f);
    ix = clamp_f(ix, 0.0f, 1.0f);
    if (std::abs(ox - oy) < 1e-4f && std::abs(ix - iy) < 1e-4f) return u;

    const float cx = 3.0f * ox;
    const float bx = 3.0f * (ix - ox) - cx;
    const float ax = 1.0f - cx - bx;

    const float cy = 3.0f * oy;
    const float by = 3.0f * (iy - oy) - cy;
    const float ay = 1.0f - cy - by;

    auto eval_x  = [&](float s) { return ((ax * s + bx) * s + cx) * s; };
    auto eval_dx = [&](float s) { return (3.0f * ax * s + 2.0f * bx) * s + cx; };
    auto eval_y  = [&](float s) { return ((ay * s + by) * s + cy) * s; };

    float s = u;
    for (int it = 0; it < 4; ++it) {
        float err = eval_x(s) - u;
        if (std::abs(err) < 1e-5f) break;
        float dx = eval_dx(s);
        if (std::abs(dx) < 1e-5f) break;
        s = clamp_f(s - err / dx, 0.0f, 1.0f);
    }

    if (std::abs(eval_x(s) - u) > 1e-3f) {
        float lo = 0.0f, hi = 1.0f;
        s = u;
        for (int it = 0; it < 10; ++it) {
            float x = eval_x(s);
            if (std::abs(x - u) < 1e-4f) break;
            if (x < u) lo = s; else hi = s;
            s = 0.5f * (lo + hi);
        }
    }

    return eval_y(s);
}

struct LottieKeyframe {
    float              t  = 0.0f;
    std::vector<float> s;
    std::vector<float> e;
    float              ox = 0.333f, oy = 0.333f;
    float              ix = 0.667f, iy = 0.667f;
    bool               hold = false;
};

struct LottieProp {
    bool                        animated = false;
    std::vector<float>          stat_val;
    std::vector<LottieKeyframe> keys;

    void eval(float frame, float* out, size_t dims) const noexcept {
        if (!animated || keys.empty()) {
            for (size_t i = 0; i < dims; ++i) {
                out[i] = (i < stat_val.size()) ? stat_val[i] : 0.0f;
            }
            return;
        }
        if (frame <= keys.front().t || keys.size() == 1) {
            const auto& k = keys.front();
            for (size_t i = 0; i < dims; ++i) out[i] = (i < k.s.size()) ? k.s[i] : 0.0f;
            return;
        }
        if (frame >= keys.back().t) {
            const auto& k = keys.back();
            const auto& src = !k.s.empty() ? k.s : k.e;
            for (size_t i = 0; i < dims; ++i) out[i] = (i < src.size()) ? src[i] : 0.0f;
            return;
        }
        for (size_t i = 0; i + 1 < keys.size(); ++i) {
            const auto& k0 = keys[i];
            const auto& k1 = keys[i + 1];
            if (frame >= k0.t && frame <= k1.t) {
                if (k0.hold || k1.t <= k0.t + 1e-6f) {
                    for (size_t d = 0; d < dims; ++d) out[d] = (d < k0.s.size()) ? k0.s[d] : 0.0f;
                    return;
                }
                float u = (frame - k0.t) / (k1.t - k0.t);
                float eased = solve_cubic_bezier_easing(u, k0.ox, k0.oy, k0.ix, k0.iy);
                const auto& end_v = !k0.e.empty() ? k0.e : k1.s;
                for (size_t d = 0; d < dims; ++d) {
                    float a = (d < k0.s.size())  ? k0.s[d]  : 0.0f;
                    float b = (d < end_v.size()) ? end_v[d] : a;
                    out[d] = a + (b - a) * eased;
                }
                return;
            }
        }
    }

    std::vector<float> eval_vec(float frame) const {
        size_t dims = 0;
        if (!animated || keys.empty()) dims = stat_val.size();
        else {
            for (const auto& k : keys) dims = (std::max)(dims, (std::max)(k.s.size(), k.e.size()));
        }
        std::vector<float> out(dims, 0.0f);
        if (dims > 0) eval(frame, out.data(), dims);
        return out;
    }

    float eval_f(float frame, float def = 0.0f) const noexcept {
        float v = def;
        if (!animated && stat_val.empty()) return def;
        eval(frame, &v, 1);
        return v;
    }

    Vec2 eval_v2(float frame, Vec2 def = {}) const noexcept {
        if (!animated && stat_val.empty()) return def;
        float v[2] = { def.x, def.y };
        eval(frame, v, 2);
        return { v[0], v[1] };
    }
};

struct LottieBezierData {
    std::vector<Vec2> v;
    std::vector<Vec2> i;
    std::vector<Vec2> o;
    bool              c = false;
};

struct LottiePathKeyframe {
    float            t = 0.0f;
    LottieBezierData s;
    LottieBezierData e;
    float            ox = 0.333f, oy = 0.333f;
    float            ix = 0.667f, iy = 0.667f;
    bool             hold = false;
};

struct LottiePathProp {
    bool                            animated = false;
    LottieBezierData                stat_path;
    std::vector<LottiePathKeyframe> keys;

    LottieBezierData eval(float frame) const {
        if (!animated || keys.empty()) return stat_path;
        if (frame <= keys.front().t || keys.size() == 1) return keys.front().s;
        if (frame >= keys.back().t) return !keys.back().s.v.empty() ? keys.back().s : keys.back().e;

        for (size_t idx = 0; idx + 1 < keys.size(); ++idx) {
            const auto& k0 = keys[idx];
            const auto& k1 = keys[idx + 1];
            if (frame >= k0.t && frame <= k1.t) {
                if (k0.hold || k1.t <= k0.t + 1e-6f) return k0.s;
                const auto& end_p = !k0.e.v.empty() ? k0.e : k1.s;
                if (k0.s.v.size() != end_p.v.size()) return k0.s;
                float u = (frame - k0.t) / (k1.t - k0.t);
                float f = solve_cubic_bezier_easing(u, k0.ox, k0.oy, k0.ix, k0.iy);
                LottieBezierData out;
                out.c = k0.s.c;
                size_t n = k0.s.v.size();
                out.v.resize(n); out.i.resize(n); out.o.resize(n);
                for (size_t m = 0; m < n; ++m) {
                    out.v[m] = k0.s.v[m] + (end_p.v[m] - k0.s.v[m]) * f;
                    Vec2 ia = (m < k0.s.i.size())  ? k0.s.i[m]  : Vec2{};
                    Vec2 ib = (m < end_p.i.size()) ? end_p.i[m] : Vec2{};
                    Vec2 oa = (m < k0.s.o.size())  ? k0.s.o[m]  : Vec2{};
                    Vec2 ob = (m < end_p.o.size()) ? end_p.o[m] : Vec2{};
                    out.i[m] = ia + (ib - ia) * f;
                    out.o[m] = oa + (ob - oa) * f;
                }
                return out;
            }
        }
        return stat_path;
    }
};

struct LottieTransform {
    LottieProp a;
    LottieProp p;
    bool       p_split = false;
    LottieProp px, py;
    LottieProp s;
    LottieProp r;
    LottieProp o;
    LottieProp sk;
    LottieProp sa;
    LottieProp so; // Repeater start opacity (0..100)
    LottieProp eo; // Repeater end opacity (0..100)

    Mat2D eval_matrix(float frame, float& out_opacity) const noexcept {
        Vec2 anchor = a.eval_v2(frame, { 0.0f, 0.0f });
        Vec2 pos    = p_split ? Vec2(px.eval_f(frame, 0.0f), py.eval_f(frame, 0.0f))
                              : p.eval_v2(frame, { 0.0f, 0.0f });
        Vec2 sc     = s.eval_v2(frame, { 100.0f, 100.0f });
        float rot   = r.eval_f(frame, 0.0f);
        float op    = o.eval_f(frame, 100.0f);
        float skew  = sk.eval_f(frame, 0.0f);
        float saxis = sa.eval_f(frame, 0.0f);

        out_opacity = clamp_f(op * 0.01f, 0.0f, 1.0f);

        Mat2D m = Mat2D::translate(pos.x, pos.y) * Mat2D::rotate_deg(rot);
        if (std::abs(skew) > 1e-4f) {
            m = m * Mat2D::rotate_deg(-saxis) * Mat2D::skew_x_deg(-skew) * Mat2D::rotate_deg(saxis);
        }
        m = m * Mat2D::scale(sc.x * 0.01f, sc.y * 0.01f) * Mat2D::translate(-anchor.x, -anchor.y);
        return m;
    }

    // Evaluate Bodymovin Repeater transform for fractional copy index `t_idx`
    Mat2D eval_repeater_copy(float frame, float t_idx) const noexcept {
        Vec2 anchor = a.eval_v2(frame, { 0.0f, 0.0f });
        Vec2 pos    = p_split ? Vec2(px.eval_f(frame, 0.0f), py.eval_f(frame, 0.0f))
                              : p.eval_v2(frame, { 0.0f, 0.0f });
        Vec2 sc     = s.eval_v2(frame, { 100.0f, 100.0f });
        float rot   = r.eval_f(frame, 0.0f);

        float sx = clamp_f(std::pow((std::max)(std::abs(sc.x) * 0.01f, 1e-4f), t_idx), 1e-4f, 1.0e4f) *
                   ((sc.x < 0.0f && (static_cast<int>(std::llround(clamp_f(t_idx, -1e6f, 1e6f))) & 1)) ? -1.0f : 1.0f);
        float sy = clamp_f(std::pow((std::max)(std::abs(sc.y) * 0.01f, 1e-4f), t_idx), 1e-4f, 1.0e4f) *
                   ((sc.y < 0.0f && (static_cast<int>(std::llround(clamp_f(t_idx, -1e6f, 1e6f))) & 1)) ? -1.0f : 1.0f);

        return Mat2D::translate(pos.x * t_idx, pos.y * t_idx) *
               Mat2D::translate(anchor.x, anchor.y) *
               Mat2D::rotate_deg(rot * t_idx) *
               Mat2D::scale(sx, sy) *
               Mat2D::translate(-anchor.x, -anchor.y);
    }
};

enum class LottieItemType : uint8_t {
    Group, Path, Rect, Ellipse, Polystar,
    Fill, Stroke, GradientFill, GradientStroke,
    Trim, Repeater, Transform, Unknown
};

struct LottieDashItem {
    std::string n;
    LottieProp  v;
};

struct LottieShapeItem {
    LottieItemType ty = LottieItemType::Unknown;
    bool           hd = false;

    std::vector<LottieShapeItem> items;

    LottiePathProp path;

    LottieProp pos, size, radius;

    int        star_type = 1;
    LottieProp points, rot, outer_r, inner_r;

    LottieProp color, opacity, stroke_w;
    int        fill_rule   = 1;
    int        line_cap    = 1;
    int        line_join   = 1;
    float      miter_limit = 4.0f;
    std::vector<LottieDashItem> dashes;

    // Gradient Fill / Stroke (gf / gs)
    int        grad_type  = 1; // 1=Linear, 2=Radial
    int        grad_stops = 2;
    LottieProp grad_s;
    LottieProp grad_e;
    LottieProp grad_h;
    LottieProp grad_a;
    LottieProp grad_k;

    // Trim Paths (tm)
    LottieProp trim_s, trim_e, trim_o;
    int        trim_m = 1;

    // Repeater (rp)
    LottieProp rep_copies;
    LottieProp rep_offset;
    int        rep_comp = 1; // 1=Below, 2=Above

    LottieTransform tr;
};

struct LottieMask {
    ClipCombineOp  op       = ClipCombineOp::Add;
    bool           disabled = false;
    bool           inv      = false;
    LottiePathProp pt;
    LottieProp     o;
};

struct LottieLayer {
    int                          ty         = 4; // 0=Precomp, 1=Solid, 3=Null, 4=Shape
    int                          ind        = 0;
    int                          parent     = -1;
    bool                         has_parent = false;
    bool                         hd         = false;
    float                        ip         = 0.0f;
    float                        op         = 60.0f;
    float                        st         = 0.0f;
    float                        sr         = 1.0f;

    // Precomp fields (ty == 0)
    std::string                  ref_id;
    float                        comp_w     = 0.0f;
    float                        comp_h     = 0.0f;
    bool                         has_tm     = false;
    LottieProp                   tm;

    // Solid layer fields (ty == 1)
    float                        solid_w    = 0.0f;
    float                        solid_h    = 0.0f;
    ColorRGBA                    solid_col{};

    // Track Matte fields
    int                          tt         = 0;  // 0=None, 1=Alpha, 2=InvAlpha, 3=Luma, 4=InvLuma
    int                          td         = 0;  // >0 => acts as track matte source
    int                          tp         = -1; // explicit matte ind (Lottie v5.10+)
    bool                         has_tp     = false;

    LottieTransform              ks;
    std::vector<LottieMask>      masks;
    std::vector<LottieShapeItem> shapes;
};

struct LottieComp {
    float                           w = 512.0f;
    float                           h = 512.0f;
    std::vector<LottieLayer>        layers;
    std::unordered_map<int, size_t> ind_to_idx;
};

void parse_float_array(const JsonVal* v, std::vector<float>& out) {
    out.clear();
    if (!v) return;
    if (v->type == JsonVal::Type::Num) {
        out.push_back(v->as_f());
    } else if (v->type == JsonVal::Type::Arr) {
        out.reserve(v->arr.size());
        for (const auto& el : v->arr) out.push_back(el.as_f());
    }
}

float read_handle_scalar(const JsonVal* h, const char* key, float def) {
    if (!h) return def;
    const JsonVal* c = h->get(key);
    if (!c) return def;
    if (c->type == JsonVal::Type::Num) return c->as_f(def);
    if (c->type == JsonVal::Type::Arr && !c->arr.empty()) return c->arr[0].as_f(def);
    return def;
}

LottieProp parse_prop(const JsonVal* j, std::initializer_list<float> def_vals) {
    LottieProp p;
    p.stat_val.assign(def_vals.begin(), def_vals.end());
    if (!j) return p;

    if (j->type == JsonVal::Type::Num || j->type == JsonVal::Type::Arr) {
        parse_float_array(j, p.stat_val);
        return p;
    }

    const JsonVal* a_node = j->get("a");
    const JsonVal* k_node = j->get("k");
    if (!k_node) return p;

    bool is_anim = (a_node && a_node->as_int(0) != 0);
    if (!is_anim && k_node->type == JsonVal::Type::Arr && !k_node->arr.empty() &&
        k_node->arr[0].type == JsonVal::Type::Obj && k_node->arr[0].get("t") != nullptr) {
        is_anim = true;
    }

    if (!is_anim) {
        parse_float_array(k_node, p.stat_val);
    } else if (k_node->type == JsonVal::Type::Arr) {
        p.animated = true;
        for (const auto& kf : k_node->arr) {
            if (kf.type != JsonVal::Type::Obj) continue;
            LottieKeyframe item;
            item.t = kf.get("t") ? kf.get("t")->as_f(0.0f) : 0.0f;
            parse_float_array(kf.get("s"), item.s);
            parse_float_array(kf.get("e"), item.e);
            item.ox = read_handle_scalar(kf.get("o"), "x", 0.333f);
            item.oy = read_handle_scalar(kf.get("o"), "y", 0.333f);
            item.ix = read_handle_scalar(kf.get("i"), "x", 0.667f);
            item.iy = read_handle_scalar(kf.get("i"), "y", 0.667f);
            item.hold = (kf.get("h") && kf.get("h")->as_int(0) != 0);
            p.keys.push_back(std::move(item));
        }
        std::stable_sort(p.keys.begin(), p.keys.end(),
                         [](const LottieKeyframe& a, const LottieKeyframe& b) { return a.t < b.t; });
    }
    return p;
}

LottieBezierData parse_bezier_obj(const JsonVal* j) {
    LottieBezierData b;
    if (!j) return b;
    if (j->type == JsonVal::Type::Arr && !j->arr.empty()) j = &j->arr[0];
    if (j->type != JsonVal::Type::Obj) return b;

    if (const auto* c = j->get("c")) b.c = c->as_bool(false);
    auto read_pts = [](const JsonVal* arr, std::vector<Vec2>& dst) {
        if (!arr || arr->type != JsonVal::Type::Arr) return;
        dst.reserve(arr->arr.size());
        for (const auto& pt : arr->arr) {
            if (pt.type == JsonVal::Type::Arr && pt.arr.size() >= 2) {
                dst.push_back({ pt.arr[0].as_f(), pt.arr[1].as_f() });
            }
        }
    };
    read_pts(j->get("v"), b.v);
    read_pts(j->get("i"), b.i);
    read_pts(j->get("o"), b.o);
    return b;
}

LottiePathProp parse_path_prop(const JsonVal* j) {
    LottiePathProp pp;
    if (!j) return pp;
    const JsonVal* k = j->get("k");
    if (!k) return pp;
    const JsonVal* a = j->get("a");
    bool is_anim = (a && a->as_int(0) != 0);
    if (!is_anim && k->type == JsonVal::Type::Arr && !k->arr.empty() && k->arr[0].get("t") != nullptr) {
        is_anim = true;
    }

    if (!is_anim) {
        pp.stat_path = parse_bezier_obj(k);
    } else if (k->type == JsonVal::Type::Arr) {
        pp.animated = true;
        for (const auto& kf : k->arr) {
            if (kf.type != JsonVal::Type::Obj) continue;
            LottiePathKeyframe pk;
            pk.t = kf.get("t") ? kf.get("t")->as_f(0.0f) : 0.0f;
            pk.s = parse_bezier_obj(kf.get("s"));
            pk.e = parse_bezier_obj(kf.get("e"));
            pk.ox = read_handle_scalar(kf.get("o"), "x", 0.333f);
            pk.oy = read_handle_scalar(kf.get("o"), "y", 0.333f);
            pk.ix = read_handle_scalar(kf.get("i"), "x", 0.667f);
            pk.iy = read_handle_scalar(kf.get("i"), "y", 0.667f);
            pk.hold = (kf.get("h") && kf.get("h")->as_int(0) != 0);
            pp.keys.push_back(std::move(pk));
        }
        std::stable_sort(pp.keys.begin(), pp.keys.end(),
                         [](const LottiePathKeyframe& a, const LottiePathKeyframe& b) { return a.t < b.t; });
    }
    return pp;
}

LottieTransform parse_transform(const JsonVal* ks) {
    LottieTransform tr;
    tr.a  = parse_prop(ks ? ks->get("a")  : nullptr, { 0.0f, 0.0f });
    tr.s  = parse_prop(ks ? ks->get("s")  : nullptr, { 100.0f, 100.0f });
    tr.r  = parse_prop(ks ? ks->get("r")  : nullptr, { 0.0f });
    tr.o  = parse_prop(ks ? ks->get("o")  : nullptr, { 100.0f });
    tr.sk = parse_prop(ks ? ks->get("sk") : nullptr, { 0.0f });
    tr.sa = parse_prop(ks ? ks->get("sa") : nullptr, { 0.0f });
    tr.so = parse_prop(ks ? ks->get("so") : nullptr, { 100.0f });
    tr.eo = parse_prop(ks ? ks->get("eo") : nullptr, { 100.0f });

    const JsonVal* p = ks ? ks->get("p") : nullptr;
    if (p && p->get("s") && p->get("s")->as_bool(false)) {
        tr.p_split = true;
        tr.px = parse_prop(p->get("x"), { 0.0f });
        tr.py = parse_prop(p->get("y"), { 0.0f });
    } else {
        tr.p = parse_prop(p, { 0.0f, 0.0f });
    }
    return tr;
}

ColorRGBA parse_hex_color_lottie(const std::string& hex) noexcept {
    if (hex.empty() || hex[0] != '#') return ColorRGBA::from_srgb_u8(255, 255, 255, 255);
    auto nib = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
        if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
        return 0;
    };
    if (hex.size() == 4) {
        uint8_t r = static_cast<uint8_t>(nib(hex[1]) * 17);
        uint8_t g = static_cast<uint8_t>(nib(hex[2]) * 17);
        uint8_t b = static_cast<uint8_t>(nib(hex[3]) * 17);
        return ColorRGBA::from_srgb_u8(r, g, b, 255);
    }
    if (hex.size() < 7) return ColorRGBA::from_srgb_u8(255, 255, 255, 255);
    uint8_t r = static_cast<uint8_t>((nib(hex[1]) << 4) | nib(hex[2]));
    uint8_t g = static_cast<uint8_t>((nib(hex[3]) << 4) | nib(hex[4]));
    uint8_t b = static_cast<uint8_t>((nib(hex[5]) << 4) | nib(hex[6]));
    return ColorRGBA::from_srgb_u8(r, g, b, 255);
}

LottieShapeItem parse_shape_item(const JsonVal& j, int depth) {
    LottieShapeItem it;
    if (depth > 32 || j.type != JsonVal::Type::Obj) return it;
    if (const auto* hd = j.get("hd")) it.hd = hd->as_bool(false);
    const std::string& ty = j.get("ty") ? j.get("ty")->as_str() : std::string{};

    if (ty == "gr") {
        it.ty = LottieItemType::Group;
        if (const auto* arr = j.get("it"); arr && arr->type == JsonVal::Type::Arr) {
            it.items.reserve(arr->arr.size());
            for (const auto& ch : arr->arr) it.items.push_back(parse_shape_item(ch, depth + 1));
        }
    } else if (ty == "sh") {
        it.ty = LottieItemType::Path;
        it.path = parse_path_prop(j.get("ks"));
    } else if (ty == "rc") {
        it.ty = LottieItemType::Rect;
        it.pos    = parse_prop(j.get("p"), { 0.0f, 0.0f });
        it.size   = parse_prop(j.get("s"), { 100.0f, 100.0f });
        it.radius = parse_prop(j.get("r"), { 0.0f });
    } else if (ty == "el") {
        it.ty = LottieItemType::Ellipse;
        it.pos  = parse_prop(j.get("p"), { 0.0f, 0.0f });
        it.size = parse_prop(j.get("s"), { 100.0f, 100.0f });
    } else if (ty == "sr") {
        it.ty = LottieItemType::Polystar;
        it.star_type = j.get("sy") ? j.get("sy")->as_int(1) : 1;
        it.points  = parse_prop(j.get("pt"), { 5.0f });
        it.pos     = parse_prop(j.get("p"),  { 0.0f, 0.0f });
        it.rot     = parse_prop(j.get("r"),  { 0.0f });
        it.outer_r = parse_prop(j.get("or"), { 100.0f });
        it.inner_r = parse_prop(j.get("ir"), { 50.0f });
    } else if (ty == "fl") {
        it.ty = LottieItemType::Fill;
        it.color     = parse_prop(j.get("c"), { 1.0f, 1.0f, 1.0f, 1.0f });
        it.opacity   = parse_prop(j.get("o"), { 100.0f });
        it.fill_rule = j.get("r") ? j.get("r")->as_int(1) : 1;
    } else if (ty == "st") {
        it.ty = LottieItemType::Stroke;
        it.color       = parse_prop(j.get("c"), { 1.0f, 1.0f, 1.0f, 1.0f });
        it.opacity     = parse_prop(j.get("o"), { 100.0f });
        it.stroke_w    = parse_prop(j.get("w"), { 2.0f });
        it.line_cap    = j.get("lc") ? j.get("lc")->as_int(1) : 1;
        it.line_join   = j.get("lj") ? j.get("lj")->as_int(1) : 1;
        it.miter_limit = j.get("ml") ? j.get("ml")->as_f(4.0f) : 4.0f;
        if (const auto* darr = j.get("d"); darr && darr->type == JsonVal::Type::Arr) {
            for (const auto& de : darr->arr) {
                if (de.type != JsonVal::Type::Obj) continue;
                LottieDashItem di;
                di.n = de.get("n") ? de.get("n")->as_str() : "d";
                di.v = parse_prop(de.get("v"), { 0.0f });
                it.dashes.push_back(std::move(di));
            }
        }
    } else if (ty == "gf" || ty == "gs") {
        it.ty          = (ty == "gf") ? LottieItemType::GradientFill : LottieItemType::GradientStroke;
        it.grad_type   = j.get("t") ? j.get("t")->as_int(1) : 1;
        it.grad_s      = parse_prop(j.get("s"), { 0.0f, 0.0f });
        it.grad_e      = parse_prop(j.get("e"), { 100.0f, 0.0f });
        it.grad_h      = parse_prop(j.get("h"), { 0.0f });
        it.grad_a      = parse_prop(j.get("a"), { 0.0f });
        it.opacity     = parse_prop(j.get("o"), { 100.0f });
        it.fill_rule   = j.get("r") ? j.get("r")->as_int(1) : 1;
        if (const auto* g = j.get("g"); g && g->type == JsonVal::Type::Obj) {
            it.grad_stops = g->get("p") ? clamp_i(g->get("p")->as_int(2), 1, 32) : 2;
            it.grad_k     = parse_prop(g->get("k"), { 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f });
        }
        if (ty == "gs") {
            it.stroke_w    = parse_prop(j.get("w"), { 2.0f });
            it.line_cap    = j.get("lc") ? j.get("lc")->as_int(1) : 1;
            it.line_join   = j.get("lj") ? j.get("lj")->as_int(1) : 1;
            it.miter_limit = j.get("ml") ? j.get("ml")->as_f(4.0f) : 4.0f;
            if (const auto* darr = j.get("d"); darr && darr->type == JsonVal::Type::Arr) {
                for (const auto& de : darr->arr) {
                    if (de.type != JsonVal::Type::Obj) continue;
                    LottieDashItem di;
                    di.n = de.get("n") ? de.get("n")->as_str() : "d";
                    di.v = parse_prop(de.get("v"), { 0.0f });
                    it.dashes.push_back(std::move(di));
                }
            }
        }
    } else if (ty == "tm") {
        it.ty = LottieItemType::Trim;
        it.trim_s = parse_prop(j.get("s"), { 0.0f });
        it.trim_e = parse_prop(j.get("e"), { 100.0f });
        it.trim_o = parse_prop(j.get("o"), { 0.0f });
        it.trim_m = j.get("m") ? j.get("m")->as_int(1) : 1;
    } else if (ty == "rp") {
        it.ty = LottieItemType::Repeater;
        it.rep_copies = parse_prop(j.get("c"), { 1.0f });
        it.rep_offset = parse_prop(j.get("o"), { 0.0f });
        it.rep_comp   = j.get("m") ? j.get("m")->as_int(1) : 1;
        it.tr         = parse_transform(j.get("tr"));
    } else if (ty == "tr") {
        it.ty = LottieItemType::Transform;
        it.tr = parse_transform(&j);
    }
    return it;
}

void parse_layer_list(const JsonVal* layers_j, float def_ip, float def_op, LottieComp& out_comp) {
    if (!layers_j || layers_j->type != JsonVal::Type::Arr) return;
    out_comp.layers.reserve(layers_j->arr.size());
    for (const auto& lj : layers_j->arr) {
        if (lj.type != JsonVal::Type::Obj) continue;
        LottieLayer layer;
        layer.ty  = lj.get("ty")  ? lj.get("ty")->as_int(4) : 4;
        layer.ind = lj.get("ind") ? lj.get("ind")->as_int(static_cast<int>(out_comp.layers.size()) + 1)
                                  : (static_cast<int>(out_comp.layers.size()) + 1);
        if (const auto* par = lj.get("parent")) {
            layer.parent     = par->as_int(-1);
            layer.has_parent = true;
        }
        layer.hd = lj.get("hd") ? lj.get("hd")->as_bool(false) : false;
        layer.ip = lj.get("ip") ? lj.get("ip")->as_f(def_ip) : def_ip;
        layer.op = lj.get("op") ? lj.get("op")->as_f(def_op) : def_op;
        layer.st = lj.get("st") ? lj.get("st")->as_f(0.0f)   : 0.0f;
        layer.sr = lj.get("sr") ? lj.get("sr")->as_f(1.0f)   : 1.0f;
        if (std::abs(layer.sr) < 1e-4f) layer.sr = 1.0f;

        if (const auto* rid = lj.get("refId")) layer.ref_id = rid->as_str();
        if (const auto* cw  = lj.get("w"))     layer.comp_w = cw->as_f(0.0f);
        if (const auto* ch  = lj.get("h"))     layer.comp_h = ch->as_f(0.0f);
        if (const auto* tm  = lj.get("tm")) {
            layer.has_tm = true;
            layer.tm     = parse_prop(tm, { 0.0f });
        }

        if (layer.ty == 1) {
            layer.solid_w   = lj.get("sw") ? lj.get("sw")->as_f(out_comp.w) : out_comp.w;
            layer.solid_h   = lj.get("sh") ? lj.get("sh")->as_f(out_comp.h) : out_comp.h;
            layer.solid_col = lj.get("sc") ? parse_hex_color_lottie(lj.get("sc")->as_str()) : ColorRGBA::from_srgb_u8(255, 255, 255, 255);
        }

        if (const auto* tt = lj.get("tt")) layer.tt = clamp_i(tt->as_int(0), 0, 4);
        if (const auto* td = lj.get("td")) layer.td = td->as_int(0);
        if (const auto* tp = lj.get("tp")) {
            layer.tp     = tp->as_int(-1);
            layer.has_tp = true;
        }

        layer.ks = parse_transform(lj.get("ks"));

        if (const auto* mps = lj.get("masksProperties"); mps && mps->type == JsonVal::Type::Arr) {
            for (const auto& mj : mps->arr) {
                if (mj.type != JsonVal::Type::Obj) continue;
                LottieMask m;
                const std::string& mode_s = mj.get("mode") ? mj.get("mode")->as_str() : "a";
                if (mode_s == "n") {
                    m.disabled = true;
                } else if (mode_s == "s") {
                    m.op = ClipCombineOp::Subtract;
                } else if (mode_s == "i") {
                    m.op = ClipCombineOp::Intersect;
                } else {
                    m.op = ClipCombineOp::Add;
                }
                m.inv = mj.get("inv") ? mj.get("inv")->as_bool(false) : false;
                m.pt  = parse_path_prop(mj.get("pt"));
                m.o   = parse_prop(mj.get("o"), { 100.0f });
                if (!m.disabled) layer.masks.push_back(std::move(m));
            }
        }

        if (const auto* shs = lj.get("shapes"); shs && shs->type == JsonVal::Type::Arr) {
            layer.shapes.reserve(shs->arr.size());
            for (const auto& sj : shs->arr) {
                layer.shapes.push_back(parse_shape_item(sj, 0));
            }
        }
        out_comp.ind_to_idx[layer.ind] = out_comp.layers.size();
        out_comp.layers.push_back(std::move(layer));
    }
}

ColorRGBA eval_lottie_color(const LottieProp& prop, float frame) noexcept {
    float c[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
    prop.eval(frame, c, 4);
    if (c[0] > 1.01f || c[1] > 1.01f || c[2] > 1.01f) {
        c[0] /= 255.0f; c[1] /= 255.0f; c[2] /= 255.0f;
    }
    return ColorRGBA::from_srgb_f(c[0], c[1], c[2], 1.0f);
}

PaintDef eval_lottie_gradient(const LottieShapeItem& it, float frame) {
    PaintDef paint{};
    paint.kind              = (it.grad_type == 2) ? PaintKind::RadialGradient : PaintKind::LinearGradient;
    paint.object_bbox_units = false;

    Vec2 sp = it.grad_s.eval_v2(frame, { 0.0f, 0.0f });
    Vec2 ep = it.grad_e.eval_v2(frame, { 100.0f, 0.0f });
    paint.x0 = sp.x;
    paint.y0 = sp.y;
    paint.x1 = ep.x;
    paint.y1 = ep.y;
    if (paint.kind == PaintKind::RadialGradient) {
        paint.radius = (std::max)(len2(ep - sp), 1e-3f);
        paint.x1 = paint.x0;
        paint.y1 = paint.y0;
    }

    std::vector<float> arr = it.grad_k.eval_vec(frame);
    const int p_cnt = (std::min)(it.grad_stops, static_cast<int>(arr.size() / 4));
    if (p_cnt <= 0) {
        paint.stops.push_back({ 0.0f, ColorRGBA::from_srgb_f(1, 1, 1, 1) });
        paint.stops.push_back({ 1.0f, ColorRGBA::from_srgb_f(0, 0, 0, 1) });
        return paint;
    }

    // Optional trailing alpha stops: pairs of [offset, alpha] starting at index 4*p_cnt
    struct AlphaStop { float off, a; };
    std::vector<AlphaStop> astops;
    const size_t alpha_base = static_cast<size_t>(p_cnt) * 4u;
    for (size_t k = alpha_base; k + 1 < arr.size(); k += 2) {
        astops.push_back({ clamp_f(arr[k], 0.0f, 1.0f), clamp_f(arr[k + 1], 0.0f, 1.0f) });
    }
    auto sample_alpha = [&](float off) -> float {
        if (astops.empty()) return 1.0f;
        if (off <= astops.front().off || astops.size() == 1) return astops.front().a;
        for (size_t i = 1; i < astops.size(); ++i) {
            if (off <= astops[i].off) {
                float span = (std::max)(astops[i].off - astops[i - 1].off, 1e-6f);
                float f = clamp_f((off - astops[i - 1].off) / span, 0.0f, 1.0f);
                return astops[i - 1].a + (astops[i].a - astops[i - 1].a) * f;
            }
        }
        return astops.back().a;
    };

    paint.stops.reserve(static_cast<size_t>(p_cnt));
    for (int i = 0; i < p_cnt; ++i) {
        float off = clamp_f(arr[static_cast<size_t>(i) * 4u + 0u], 0.0f, 1.0f);
        float r   = arr[static_cast<size_t>(i) * 4u + 1u];
        float g   = arr[static_cast<size_t>(i) * 4u + 2u];
        float b   = arr[static_cast<size_t>(i) * 4u + 3u];
        if (r > 1.01f || g > 1.01f || b > 1.01f) { r /= 255.0f; g /= 255.0f; b /= 255.0f; }
        paint.stops.push_back({ off, ColorRGBA::from_srgb_f(r, g, b, sample_alpha(off)) });
    }
    std::sort(paint.stops.begin(), paint.stops.end(),
              [](const GradientStop& a, const GradientStop& b) { return a.offset < b.offset; });
    return paint;
}

PathSubContour bezier_data_to_contour(const LottieBezierData& b) {
    PathSubContour out;
    out.closed = b.c;
    const size_t n = b.v.size();
    if (n < 2) return out;

    const size_t seg_count = b.c ? n : (n - 1);
    out.segs.reserve(seg_count);
    for (size_t k = 0; k < seg_count; ++k) {
        size_t nxt = (k + 1) % n;
        Vec2 p0 = b.v[k];
        Vec2 p3 = b.v[nxt];
        Vec2 ot = (k   < b.o.size()) ? b.o[k]   : Vec2{};
        Vec2 it = (nxt < b.i.size()) ? b.i[nxt] : Vec2{};
        if (len2_sq(ot) < 1e-8f && len2_sq(it) < 1e-8f) {
            out.segs.push_back({ SegKind::Line, p0, p3, {}, {} });
        } else {
            out.segs.push_back({ SegKind::Cubic, p0, p0 + ot, p3 + it, p3 });
        }
    }
    return out;
}

PathSubContour make_lottie_rect_clean(Vec2 pos, Vec2 size, float r) {
    float hw = std::abs(size.x) * 0.5f;
    float hh = std::abs(size.y) * 0.5f;
    r = clamp_f(r, 0.0f, (std::min)(hw, hh));
    PathSubContour c;
    c.closed = true;
    float x0 = pos.x - hw, x1 = pos.x + hw;
    float y0 = pos.y - hh, y1 = pos.y + hh;
    if (r < 0.25f) {
        c.segs.push_back({ SegKind::Line, {x0, y0}, {x1, y0}, {}, {} });
        c.segs.push_back({ SegKind::Line, {x1, y0}, {x1, y1}, {}, {} });
        c.segs.push_back({ SegKind::Line, {x1, y1}, {x0, y1}, {}, {} });
        c.segs.push_back({ SegKind::Line, {x0, y1}, {x0, y0}, {}, {} });
    } else {
        constexpr float kKappa = 0.5522847498307936f;
        float k = r * kKappa;
        c.segs.push_back({ SegKind::Line,  {x0 + r, y0}, {x1 - r, y0}, {}, {} });
        c.segs.push_back({ SegKind::Cubic, {x1 - r, y0}, {x1 - r + k, y0}, {x1, y0 + r - k}, {x1, y0 + r} });
        c.segs.push_back({ SegKind::Line,  {x1, y0 + r}, {x1, y1 - r}, {}, {} });
        c.segs.push_back({ SegKind::Cubic, {x1, y1 - r}, {x1, y1 - r + k}, {x1 - r + k, y1}, {x1 - r, y1} });
        c.segs.push_back({ SegKind::Line,  {x1 - r, y1}, {x0 + r, y1}, {}, {} });
        c.segs.push_back({ SegKind::Cubic, {x0 + r, y1}, {x0 + r - k, y1}, {x0, y1 - r + k}, {x0, y1 - r} });
        c.segs.push_back({ SegKind::Line,  {x0, y1 - r}, {x0, y0 + r}, {}, {} });
        c.segs.push_back({ SegKind::Cubic, {x0, y0 + r}, {x0, y0 + r - k}, {x0 + r - k, y0}, {x0 + r, y0} });
    }
    return c;
}

PathSubContour make_lottie_ellipse(Vec2 pos, Vec2 size) {
    float rx = std::abs(size.x) * 0.5f;
    float ry = std::abs(size.y) * 0.5f;
    constexpr float kKappa = 0.5522847498307936f;
    float kx = rx * kKappa;
    float ky = ry * kKappa;
    PathSubContour c;
    c.closed = true;
    c.segs.push_back({ SegKind::Cubic, {pos.x, pos.y - ry}, {pos.x + kx, pos.y - ry}, {pos.x + rx, pos.y - ky}, {pos.x + rx, pos.y} });
    c.segs.push_back({ SegKind::Cubic, {pos.x + rx, pos.y}, {pos.x + rx, pos.y + ky}, {pos.x + kx, pos.y + ry}, {pos.x, pos.y + ry} });
    c.segs.push_back({ SegKind::Cubic, {pos.x, pos.y + ry}, {pos.x - kx, pos.y + ry}, {pos.x - rx, pos.y + ky}, {pos.x - rx, pos.y} });
    c.segs.push_back({ SegKind::Cubic, {pos.x - rx, pos.y}, {pos.x - rx, pos.y - ky}, {pos.x - kx, pos.y - ry}, {pos.x, pos.y - ry} });
    return c;
}

PathSubContour make_lottie_polystar(Vec2 pos, int star_type, int pts, float rot_deg, float out_r, float in_r) {
    pts = clamp_i(pts, 3, 64);
    bool is_star = (star_type == 1);
    int total = is_star ? (pts * 2) : pts;
    float base_ang = (rot_deg - 90.0f) * kDegToRad;
    PathSubContour c;
    c.closed = true;
    std::vector<Vec2> v;
    v.reserve(static_cast<size_t>(total));
    for (int i = 0; i < total; ++i) {
        float ang = base_ang + kTwoPi * (static_cast<float>(i) / static_cast<float>(total));
        float rad = (is_star && (i & 1)) ? in_r : out_r;
        v.push_back({ pos.x + std::cos(ang) * rad, pos.y + std::sin(ang) * rad });
    }
    for (size_t i = 0; i < v.size(); ++i) {
        c.segs.push_back({ SegKind::Line, v[i], v[(i + 1) % v.size()], {}, {} });
    }
    return c;
}

struct LottieTrimState {
    bool  active = false;
    float start  = 0.0f;
    float end    = 100.0f;
    float offset = 0.0f;
    bool  indiv  = false;
};

void eval_shape_list(
    const std::vector<LottieShapeItem>& items,
    float                               frame,
    const Mat2D&                        parent_xform,
    float                               parent_opacity,
    const LottieTrimState&              inherited_trim,
    const std::vector<ClipContourRef>&  layer_clips,
    VectorScene&                        out_scene,
    int                                 depth)
{
    if (depth > 32) return;

    Mat2D xform = parent_xform;
    float group_op = parent_opacity;
    for (const auto& it : items) {
        if (!it.hd && it.ty == LottieItemType::Transform) {
            float op = 1.0f;
            xform = xform * it.tr.eval_matrix(frame, op);
            group_op *= op;
        }
    }
    if (group_op <= 1e-4f) return;

    // Collect any Repeater (`rp`) modifiers in this item list
    std::vector<const LottieShapeItem*> repeaters;
    for (const auto& it : items) {
        if (!it.hd && it.ty == LottieItemType::Repeater) {
            repeaters.push_back(&it);
        }
    }

    // If repeaters exist, evaluate group shapes in local coordinates (identity) then duplicate with repeater transforms!
    VectorScene  local_scene;
    VectorScene* dst_scene = repeaters.empty() ? &out_scene : &local_scene;
    const Mat2D& eval_xf   = repeaters.empty() ? xform      : Mat2D::identity();
    const float  eval_op   = repeaters.empty() ? group_op   : 1.0f;
    const std::vector<ClipContourRef> no_clips;
    const std::vector<ClipContourRef>& eval_clips = repeaters.empty() ? layer_clips : no_clips;

    LottieTrimState trim = inherited_trim;
    for (const auto& it : items) {
        if (!it.hd && it.ty == LottieItemType::Trim) {
            trim.active = true;
            trim.start  = it.trim_s.eval_f(frame, 0.0f);
            trim.end    = it.trim_e.eval_f(frame, 100.0f);
            trim.offset = it.trim_o.eval_f(frame, 0.0f) / 3.6f;
            trim.indiv  = (it.trim_m == 2);
        }
    }

    std::vector<PathSubContour> local_contours;
    for (const auto& it : items) {
        if (it.hd) continue;
        if (it.ty == LottieItemType::Group) {
            eval_shape_list(it.items, frame, eval_xf, eval_op, trim, eval_clips, *dst_scene, depth + 1);
        } else if (it.ty == LottieItemType::Path) {
            auto c = bezier_data_to_contour(it.path.eval(frame));
            if (!c.segs.empty()) local_contours.push_back(std::move(c));
        } else if (it.ty == LottieItemType::Rect) {
            local_contours.push_back(make_lottie_rect_clean(it.pos.eval_v2(frame), it.size.eval_v2(frame, {100,100}), it.radius.eval_f(frame, 0.0f)));
        } else if (it.ty == LottieItemType::Ellipse) {
            local_contours.push_back(make_lottie_ellipse(it.pos.eval_v2(frame), it.size.eval_v2(frame, {100,100})));
        } else if (it.ty == LottieItemType::Polystar) {
            local_contours.push_back(make_lottie_polystar(
                it.pos.eval_v2(frame), it.star_type,
                static_cast<int>(std::llround(it.points.eval_f(frame, 5.0f))),
                it.rot.eval_f(frame, 0.0f),
                it.outer_r.eval_f(frame, 100.0f),
                it.inner_r.eval_f(frame, 50.0f)));
        }
    }

    if (!local_contours.empty()) {
        for (size_t idx = items.size(); idx-- > 0;) {
            const auto& it = items[idx];
            if (it.hd) continue;
            if (it.ty == LottieItemType::Fill || it.ty == LottieItemType::GradientFill) {
                VectorShape sh;
                sh.contours     = local_contours;
                sh.transform    = eval_xf;
                sh.clips        = eval_clips;
                if (it.ty == LottieItemType::Fill) {
                    sh.fill.kind  = PaintKind::Solid;
                    sh.fill.solid = eval_lottie_color(it.color, frame);
                } else {
                    sh.fill       = eval_lottie_gradient(it, frame);
                }
                sh.fill_opacity = clamp_f(it.opacity.eval_f(frame, 100.0f) * 0.01f, 0.0f, 1.0f);
                sh.fill_rule    = (it.fill_rule == 2) ? FillRule::EvenOdd : FillRule::NonZero;
                sh.opacity      = eval_op;
                if (trim.active) {
                    sh.has_trim    = true;
                    sh.trim_start  = trim.start;
                    sh.trim_end    = trim.end;
                    sh.trim_offset = trim.offset;
                    sh.trim_indiv  = trim.indiv;
                }
                dst_scene->shapes.push_back(std::move(sh));
            } else if (it.ty == LottieItemType::Stroke || it.ty == LottieItemType::GradientStroke) {
                VectorShape sh;
                sh.contours       = local_contours;
                sh.transform      = eval_xf;
                sh.clips          = eval_clips;
                if (it.ty == LottieItemType::Stroke) {
                    sh.stroke.kind  = PaintKind::Solid;
                    sh.stroke.solid = eval_lottie_color(it.color, frame);
                } else {
                    sh.stroke       = eval_lottie_gradient(it, frame);
                }
                sh.stroke_opacity = clamp_f(it.opacity.eval_f(frame, 100.0f) * 0.01f, 0.0f, 1.0f);
                sh.stroke_width   = (std::max)(it.stroke_w.eval_f(frame, 2.0f), 0.0f);
                sh.line_cap       = (it.line_cap == 2) ? LineCap::Round : ((it.line_cap == 3) ? LineCap::Square : LineCap::Butt);
                sh.line_join      = (it.line_join == 2) ? LineJoin::Round : ((it.line_join == 3) ? LineJoin::Bevel : LineJoin::Miter);
                sh.miter_limit    = (std::max)(it.miter_limit, 1.0f);
                sh.opacity        = eval_op;
                for (const auto& d : it.dashes) {
                    if (d.n == "o") sh.dash_offset = d.v.eval_f(frame, 0.0f);
                    else sh.dash_array.push_back((std::max)(d.v.eval_f(frame, 0.0f), 0.0f));
                }
                if (trim.active) {
                    sh.has_trim    = true;
                    sh.trim_start  = trim.start;
                    sh.trim_end    = trim.end;
                    sh.trim_offset = trim.offset;
                    sh.trim_indiv  = trim.indiv;
                }
                dst_scene->shapes.push_back(std::move(sh));
            }
        }
    }

    if (!repeaters.empty() && !local_scene.shapes.empty()) {
        static constexpr size_t kMaxRepeaterExpanded = 4096;
        static constexpr size_t kMaxSceneShapes      = 16384;
        std::vector<VectorShape> current = std::move(local_scene.shapes);
        for (const LottieShapeItem* rp : repeaters) {
            int copies = clamp_i(static_cast<int>(std::llround(rp->rep_copies.eval_f(frame, 1.0f))), 0, 128);
            if (copies <= 0 || current.empty()) {
                current.clear();
                break;
            }
            float offset = rp->rep_offset.eval_f(frame, 0.0f);
            float so     = clamp_f(rp->tr.so.eval_f(frame, 100.0f) * 0.01f, 0.0f, 1.0f);
            float eo     = clamp_f(rp->tr.eo.eval_f(frame, 100.0f) * 0.01f, 0.0f, 1.0f);

            const size_t cap = (std::min)(current.size() * static_cast<size_t>(copies), kMaxRepeaterExpanded);
            std::vector<VectorShape> expanded;
            expanded.reserve(cap);

            for (int step = 0; step < copies && expanded.size() < kMaxRepeaterExpanded; ++step) {
                int k = (rp->rep_comp == 2) ? step : (copies - 1 - step);
                float t_idx = static_cast<float>(k) + offset;
                float frac  = (copies > 1) ? (static_cast<float>(k) / static_cast<float>(copies - 1)) : 0.0f;
                float copy_op = so + (eo - so) * frac;
                if (copy_op <= 1e-4f) continue;

                Mat2D copy_m = rp->tr.eval_repeater_copy(frame, t_idx);
                for (const auto& src_sh : current) {
                    if (expanded.size() >= kMaxRepeaterExpanded) break;
                    VectorShape dup = src_sh;
                    dup.transform = copy_m * dup.transform;
                    dup.opacity  *= copy_op;
                    expanded.push_back(std::move(dup));
                }
            }
            current = std::move(expanded);
        }

        for (auto& sh : current) {
            if (out_scene.shapes.size() >= kMaxSceneShapes) break;
            sh.transform = xform * sh.transform;
            sh.opacity  *= group_op;
            if (!layer_clips.empty()) {
                sh.clips.insert(sh.clips.end(), layer_clips.begin(), layer_clips.end());
            }
            out_scene.shapes.push_back(std::move(sh));
        }
    }
}

}

struct LottieDocument {
    float                                         w  = 512.0f;
    float                                         h  = 512.0f;
    float                                         fr = 30.0f;
    float                                         ip = 0.0f;
    float                                         op = 60.0f;
    LottieComp                                    root_comp;
    std::unordered_map<std::string, LottieComp>   precomps;
    bool                                          valid = false;
};

namespace {

Mat2D resolve_layer_world(const LottieComp& comp, size_t idx, float frame, float& out_op) noexcept {
    std::vector<size_t> chain;
    chain.reserve(8);
    size_t cur = idx;
    for (int depth = 0; depth < 32; ++depth) {
        chain.push_back(cur);
        if (!comp.layers[cur].has_parent) break;
        auto it = comp.ind_to_idx.find(comp.layers[cur].parent);
        if (it == comp.ind_to_idx.end() || it->second == cur) break;
        cur = it->second;
    }
    Mat2D m = Mat2D::identity();
    float own_op = 1.0f;
    for (size_t k = chain.size(); k-- > 0;) {
        float lop = 1.0f;
        m = m * comp.layers[chain[k]].ks.eval_matrix(frame, lop);
        if (k == 0) own_op = lop;
    }
    out_op = own_op;
    return m;
}

void evaluate_comp_layers(
    const LottieDocument&              doc,
    const LottieComp&                  comp,
    float                              frame,
    const Mat2D&                       parent_xform,
    float                              parent_opacity,
    const std::vector<ClipContourRef>& inherited_clips,
    VectorScene&                       out_scene,
    int                                comp_depth,
    int                                mask_depth);

void evaluate_single_layer(
    const LottieDocument&              doc,
    const LottieComp&                  comp,
    size_t                             idx,
    float                              frame,
    const Mat2D&                       parent_xform,
    float                              parent_opacity,
    const std::vector<ClipContourRef>& inherited_clips,
    VectorScene&                       out_scene,
    int                                comp_depth,
    int                                mask_depth)
{
    if (comp_depth > 16 || idx >= comp.layers.size()) return;
    const auto& layer = comp.layers[idx];
    if (layer.hd) return;
    if (!std::isfinite(frame) || frame < layer.ip || frame > layer.op) return;

    float layer_op = 1.0f;
    Mat2D world_m  = parent_xform * resolve_layer_world(comp, idx, frame, layer_op);
    float eff_op   = layer_op * parent_opacity;
    if (eff_op <= 1e-4f) return;

    // Evaluate layer Vector Masks (`masksProperties`)
    std::vector<ClipContourRef> active_clips = inherited_clips;
    bool has_alpha_mask = false;
    std::vector<VectorShape> alpha_mask_shapes;

    for (const auto& lm : layer.masks) {
        auto c = bezier_data_to_contour(lm.pt.eval(frame));
        if (c.segs.empty()) continue;
        float mo = clamp_f(lm.o.eval_f(frame, 100.0f) * 0.01f, 0.0f, 1.0f);
        if (mo <= 1e-4f && !lm.inv && lm.op == ClipCombineOp::Add) continue;

        if (mo < 0.995f && lm.op == ClipCombineOp::Add && !lm.inv && mask_depth < 4) {
            has_alpha_mask = true;
            VectorShape ms{};
            ms.contours.push_back(std::move(c));
            ms.transform    = world_m;
            ms.fill.kind    = PaintKind::Solid;
            ms.fill.solid   = { 1.0f, 1.0f, 1.0f, 1.0f };
            ms.fill_opacity = mo;
            ms.opacity      = 1.0f;
            alpha_mask_shapes.push_back(std::move(ms));
        } else {
            ClipContourRef cr{};
            cr.contours.push_back(std::move(c));
            cr.transform = world_m;
            cr.op        = lm.op;
            cr.inverted  = lm.inv;
            active_clips.push_back(std::move(cr));
        }
    }

    auto emit_layer_body = [&](int body_mask_depth) {
        if (layer.ty == 4) {
            LottieTrimState no_trim{};
            eval_shape_list(layer.shapes, frame, world_m, eff_op, no_trim, active_clips, out_scene, 0);
        } else if (layer.ty == 1) {
            // Solid Layer
            if (layer.solid_w > 1e-3f && layer.solid_h > 1e-3f) {
                VectorShape sh{};
                sh.contours.push_back(make_lottie_rect_clean({ layer.solid_w * 0.5f, layer.solid_h * 0.5f },
                                                             { layer.solid_w, layer.solid_h }, 0.0f));
                sh.transform    = world_m;
                sh.fill.kind    = PaintKind::Solid;
                sh.fill.solid   = layer.solid_col;
                sh.fill_opacity = 1.0f;
                sh.opacity      = eff_op;
                sh.clips        = active_clips;
                out_scene.shapes.push_back(std::move(sh));
            }
        } else if (layer.ty == 0 && !layer.ref_id.empty()) {
            // Precomp Layer (nested composition with st / sr / tm time remap + bounds clip!)
            auto it = doc.precomps.find(layer.ref_id);
            if (it != doc.precomps.end()) {
                float sub_frame = 0.0f;
                if (layer.has_tm) {
                    sub_frame = layer.tm.eval_f(frame, 0.0f) * doc.fr;
                } else {
                    sub_frame = (frame - layer.st) / layer.sr;
                }
                if (!std::isfinite(sub_frame)) sub_frame = 0.0f;
                std::vector<ClipContourRef> sub_clips = active_clips;
                float cw = (layer.comp_w > 1e-3f) ? layer.comp_w : it->second.w;
                float ch = (layer.comp_h > 1e-3f) ? layer.comp_h : it->second.h;
                if (cw > 1e-3f && ch > 1e-3f) {
                    ClipContourRef bc{};
                    bc.contours.push_back(make_lottie_rect_clean({ cw * 0.5f, ch * 0.5f }, { cw, ch }, 0.0f));
                    bc.transform = world_m;
                    bc.op        = sub_clips.empty() ? ClipCombineOp::Add : ClipCombineOp::Intersect;
                    sub_clips.push_back(std::move(bc));
                }
                evaluate_comp_layers(doc, it->second, sub_frame, world_m, eff_op, sub_clips, out_scene, comp_depth + 1, body_mask_depth);
            }
        }
    };

    if (has_alpha_mask && !alpha_mask_shapes.empty() && mask_depth < 4) {
        VectorShape mb{}; mb.node_kind = ShapeNodeKind::MaskedGroupBegin; mb.mask_mode = MaskMode::Alpha;
        out_scene.shapes.push_back(std::move(mb));
        emit_layer_body(mask_depth + 1);
        VectorShape mm{}; mm.node_kind = ShapeNodeKind::MaskedGroupMatte; mm.mask_mode = MaskMode::Alpha;
        out_scene.shapes.push_back(std::move(mm));
        for (auto& ms : alpha_mask_shapes) out_scene.shapes.push_back(std::move(ms));
        VectorShape me{}; me.node_kind = ShapeNodeKind::MaskedGroupEnd; me.mask_mode = MaskMode::Alpha;
        out_scene.shapes.push_back(std::move(me));
    } else {
        emit_layer_body(mask_depth);
    }
}

void evaluate_comp_layers(
    const LottieDocument&              doc,
    const LottieComp&                  comp,
    float                              frame,
    const Mat2D&                       parent_xform,
    float                              parent_opacity,
    const std::vector<ClipContourRef>& inherited_clips,
    VectorScene&                       out_scene,
    int                                comp_depth,
    int                                mask_depth)
{
    if (comp_depth > 16 || comp.layers.empty() || !std::isfinite(frame)) return;

    // Pre-identify layers consumed as Track Matte sources (either td > 0 or referenced by tt/tp)
    std::vector<bool> consumed_as_matte(comp.layers.size(), false);
    std::vector<int>  matte_source_idx(comp.layers.size(), -1);

    for (size_t i = 0; i < comp.layers.size(); ++i) {
        const auto& l = comp.layers[i];
        if (l.td != 0) consumed_as_matte[i] = true;
        if (l.tt >= 1 && l.tt <= 4) {
            int m_idx = -1;
            if (l.has_tp) {
                auto it = comp.ind_to_idx.find(l.tp);
                if (it != comp.ind_to_idx.end() && it->second != i) {
                    m_idx = static_cast<int>(it->second);
                }
            } else if (i > 0) {
                m_idx = static_cast<int>(i - 1);
            }
            if (m_idx >= 0) {
                matte_source_idx[i] = m_idx;
                consumed_as_matte[static_cast<size_t>(m_idx)] = true;
            }
        }
    }

    for (size_t idx = comp.layers.size(); idx-- > 0;) {
        if (consumed_as_matte[idx]) continue;
        const auto& layer = comp.layers[idx];
        if (layer.hd) continue;
        if (layer.ty != 0 && layer.ty != 1 && layer.ty != 4) continue;
        if (frame < layer.ip || frame > layer.op) continue;

        int m_idx = matte_source_idx[idx];
        if (layer.tt >= 1 && layer.tt <= 4 && m_idx >= 0 && mask_depth < 4) {
            MaskMode mmode = static_cast<MaskMode>(layer.tt); // 1=Alpha, 2=InvAlpha, 3=Luma, 4=InvLuma
            VectorShape mb{}; mb.node_kind = ShapeNodeKind::MaskedGroupBegin; mb.mask_mode = mmode;
            out_scene.shapes.push_back(std::move(mb));

            evaluate_single_layer(doc, comp, idx, frame, parent_xform, parent_opacity, inherited_clips, out_scene, comp_depth, mask_depth + 1);

            VectorShape mm{}; mm.node_kind = ShapeNodeKind::MaskedGroupMatte; mm.mask_mode = mmode;
            out_scene.shapes.push_back(std::move(mm));

            std::vector<ClipContourRef> no_clips;
            evaluate_single_layer(doc, comp, static_cast<size_t>(m_idx), frame, parent_xform, 1.0f, no_clips, out_scene, comp_depth, mask_depth + 1);

            VectorShape me{}; me.node_kind = ShapeNodeKind::MaskedGroupEnd; me.mask_mode = mmode;
            out_scene.shapes.push_back(std::move(me));
        } else {
            evaluate_single_layer(doc, comp, idx, frame, parent_xform, parent_opacity, inherited_clips, out_scene, comp_depth, mask_depth);
        }
    }
}

}

std::shared_ptr<LottieDocument> parse_lottie_text(const std::string& json_utf8) {
    if (json_utf8.empty()) return nullptr;
    JsonParser parser(json_utf8);
    JsonVal root;
    if (!parser.parse(root) || root.type != JsonVal::Type::Obj) return nullptr;

    const JsonVal* layers_j = root.get("layers");
    if (!layers_j || layers_j->type != JsonVal::Type::Arr) return nullptr;

    auto doc = std::make_shared<LottieDocument>();
    doc->w  = root.get("w")  ? root.get("w")->as_f(512.0f)  : 512.0f;
    doc->h  = root.get("h")  ? root.get("h")->as_f(512.0f)  : 512.0f;
    doc->fr = root.get("fr") ? root.get("fr")->as_f(30.0f)  : 30.0f;
    doc->ip = root.get("ip") ? root.get("ip")->as_f(0.0f)   : 0.0f;
    doc->op = root.get("op") ? root.get("op")->as_f(60.0f)  : 60.0f;
    if (doc->w  <= 0.0f) doc->w  = 512.0f;
    if (doc->h  <= 0.0f) doc->h  = 512.0f;
    if (doc->fr <= 0.0f) doc->fr = 30.0f;
    if (doc->op <= doc->ip) doc->op = doc->ip + doc->fr;

    // Parse precomp assets[]
    if (const auto* assets_j = root.get("assets"); assets_j && assets_j->type == JsonVal::Type::Arr) {
        for (const auto& aj : assets_j->arr) {
            if (aj.type != JsonVal::Type::Obj) continue;
            const JsonVal* id_v = aj.get("id");
            const JsonVal* al_v = aj.get("layers");
            if (!id_v || !al_v || al_v->type != JsonVal::Type::Arr) continue;
            std::string aid = id_v->as_str();
            if (aid.empty()) continue;

            LottieComp comp;
            comp.w = aj.get("w") ? aj.get("w")->as_f(doc->w) : doc->w;
            comp.h = aj.get("h") ? aj.get("h")->as_f(doc->h) : doc->h;
            parse_layer_list(al_v, doc->ip, doc->op, comp);
            doc->precomps[std::move(aid)] = std::move(comp);
        }
    }

    doc->root_comp.w = doc->w;
    doc->root_comp.h = doc->h;
    parse_layer_list(layers_j, doc->ip, doc->op, doc->root_comp);

    doc->valid = !doc->root_comp.layers.empty();
    return doc->valid ? doc : nullptr;
}

std::shared_ptr<LottieDocument> load_lottie_file(const std::wstring& path) {
    std::string text;
    if (!read_file_text_w(path, text)) return nullptr;
    return parse_lottie_text(text);
}

FileInfoSummary summarize_lottie(const LottieDocument& doc) noexcept {
    FileInfoSummary s{};
    if (!doc.valid) return s;
    s.valid       = 1;
    s.format      = 2;
    s.width       = static_cast<int>(std::llround(doc.w));
    s.height      = static_cast<int>(std::llround(doc.h));
    s.fps         = static_cast<int>(std::llround(doc.fr));
    float dur     = (doc.op - doc.ip) / (std::max)(doc.fr, 1.0f);
    s.duration_ms = static_cast<int>(std::llround((std::max)(dur, 0.0f) * 1000.0f));
    s.layers      = static_cast<int>(doc.root_comp.layers.size());
    int sh_cnt = 0;
    for (const auto& l : doc.root_comp.layers) sh_cnt += static_cast<int>(l.shapes.size());
    for (const auto& kv : doc.precomps) {
        for (const auto& l : kv.second.layers) sh_cnt += static_cast<int>(l.shapes.size());
    }
    s.shapes = sh_cnt;
    return s;
}

bool evaluate_lottie_scene(
    const LottieDocument& doc,
    double                time_sec,
    float                 speed,
    int                   loop_mode,
    VectorScene&          out_scene)
{
    out_scene = VectorScene{};
    if (!doc.valid) return false;

    const double safe_t   = safe_finite(time_sec, 0.0);
    const double safe_spd = static_cast<double>(safe_finite_f(speed, 1.0f));
    float span = (std::max)(doc.op - doc.ip, 1.0f);
    double raw_d = safe_t * safe_spd * static_cast<double>(doc.fr);
    float raw_f = std::isfinite(raw_d) ? static_cast<float>(std::clamp(raw_d, -1.0e9, 1.0e9)) : 0.0f;
    float frame = doc.ip;

    if (loop_mode == 1) {
        float m = std::fmod(std::abs(raw_f), span * 2.0f);
        frame = doc.ip + ((m <= span) ? m : (span * 2.0f - m));
    } else if (loop_mode == 2 || loop_mode == 3) {
        frame = doc.ip + clamp_f(raw_f, 0.0f, span - 1e-3f);
    } else {
        float m = std::fmod(raw_f, span);
        if (m < 0.0f) m += span;
        frame = doc.ip + m;
    }
    if (!std::isfinite(frame)) frame = doc.ip;

    out_scene.view_x       = 0.0f;
    out_scene.view_y       = 0.0f;
    out_scene.view_w       = doc.w;
    out_scene.view_h       = doc.h;
    out_scene.fps          = doc.fr;
    out_scene.duration_sec = span / (std::max)(doc.fr, 1.0f);
    out_scene.layer_count  = static_cast<int>(doc.root_comp.layers.size());

    std::vector<ClipContourRef> no_clips;
    evaluate_comp_layers(doc, doc.root_comp, frame, Mat2D::identity(), 1.0f, no_clips, out_scene, 0, 0);

    out_scene.valid = true;
    return true;
}

}

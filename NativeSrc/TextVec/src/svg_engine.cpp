#include "svg_engine.hpp"
#include "typo_mtsdf.hpp"

#include <cctype>
#include <unordered_set>

namespace textvec {

namespace {

struct XmlNode {
    std::string                                  tag;
    std::unordered_map<std::string, std::string> attrs;
    std::string                                  text;
    std::vector<XmlNode>                         children;
};

std::string to_lower_ascii(std::string s) {
    for (char& ch : s) {
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    }
    return s;
}

std::string trim_ascii(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

std::string decode_xml_entities(const std::string& s) {
    if (s.find('&') == std::string::npos) return s;
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '&') {
            if (s.compare(i, 5, "&amp;") == 0)  { out.push_back('&');  i += 4; continue; }
            if (s.compare(i, 4, "&lt;") == 0)   { out.push_back('<');  i += 3; continue; }
            if (s.compare(i, 4, "&gt;") == 0)   { out.push_back('>');  i += 3; continue; }
            if (s.compare(i, 6, "&quot;") == 0) { out.push_back('"');  i += 5; continue; }
            if (s.compare(i, 6, "&apos;") == 0) { out.push_back('\''); i += 5; continue; }
            if (i + 3 < s.size() && s[i + 1] == '#') {
                size_t semi = s.find(';', i + 2);
                if (semi != std::string::npos && semi - i <= 10) {
                    const bool is_hex = (s[i + 2] == 'x' || s[i + 2] == 'X');
                    const char* dstart = s.c_str() + i + (is_hex ? 3 : 2);
                    const char* dend_expect = s.c_str() + semi;
                    if (dstart < dend_expect) {
                        char* endp = nullptr;
                        unsigned long long cp = std::strtoull(dstart, &endp, is_hex ? 16 : 10);
                        const bool valid_cp = (endp == dend_expect) && cp > 0ULL && cp <= 0x10FFFFULL &&
                                              !(cp >= 0xD800ULL && cp <= 0xDFFFULL);
                        if (valid_cp) {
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
                            i = semi;
                            continue;
                        }
                    }
                }
            }
        }
        out.push_back(s[i]);
    }
    return out;
}

class XmlParser {
public:
    explicit XmlParser(const std::string& src) : m_s(src), m_n(src.size()) {}

    bool parse(XmlNode& root) {
        root.tag = "#root";
        parse_children(root, "", 0);
        return !root.children.empty();
    }

private:
    static constexpr size_t kMaxXmlNodes = 65536;

    const std::string& m_s;
    size_t             m_n = 0;
    size_t             m_p = 0;
    size_t             m_node_count = 0;

    void skip_ws() {
        while (m_p < m_n && std::isspace(static_cast<unsigned char>(m_s[m_p]))) ++m_p;
    }

    bool starts_with(const char* lit) const {
        size_t len = std::strlen(lit);
        return (m_p + len <= m_n) && (m_s.compare(m_p, len, lit) == 0);
    }

    std::string read_name() {
        size_t st = m_p;
        while (m_p < m_n) {
            unsigned char ch = static_cast<unsigned char>(m_s[m_p]);
            if (std::isalnum(ch) || ch == '_' || ch == '-' || ch == ':' || ch == '.') ++m_p;
            else break;
        }
        return m_s.substr(st, m_p - st);
    }

    static std::string strip_ns(const std::string& name) {
        size_t pos = name.find(':');
        return (pos == std::string::npos) ? name : name.substr(pos + 1);
    }

    void skip_comment_or_pi(XmlNode& parent) {
        if (starts_with("<!--")) {
            size_t end = m_s.find("-->", m_p + 4);
            m_p = (end == std::string::npos) ? m_n : (end + 3);
        } else if (starts_with("<![CDATA[")) {
            size_t end = m_s.find("]]>", m_p + 9);
            if (end == std::string::npos) {
                parent.text.append(m_s.substr(m_p + 9));
                m_p = m_n;
            } else {
                parent.text.append(m_s.substr(m_p + 9, end - (m_p + 9)));
                m_p = end + 3;
            }
        } else if (starts_with("<?")) {
            size_t end = m_s.find("?>", m_p + 2);
            m_p = (end == std::string::npos) ? m_n : (end + 2);
        } else if (starts_with("<!")) {
            int depth = 1;
            m_p += 2;
            while (m_p < m_n && depth > 0) {
                if (m_s[m_p] == '<') ++depth;
                else if (m_s[m_p] == '>') --depth;
                ++m_p;
            }
        }
    }

    void parse_children(XmlNode& parent, const std::string& parent_tag, int depth) {
        if (depth > 64 || m_node_count >= kMaxXmlNodes) return;
        while (m_p < m_n && m_node_count < kMaxXmlNodes) {
            size_t lt = m_s.find('<', m_p);
            if (lt == std::string::npos) {
                if (m_p < m_n && !parent_tag.empty()) {
                    parent.text.append(decode_xml_entities(m_s.substr(m_p)));
                }
                m_p = m_n;
                return;
            }
            if (lt > m_p && !parent_tag.empty()) {
                std::string chunk = decode_xml_entities(m_s.substr(m_p, lt - m_p));
                parent.text.append(chunk);
            }
            m_p = lt;

            if (starts_with("<!--") || starts_with("<?") || starts_with("<!")) {
                skip_comment_or_pi(parent);
                continue;
            }

            if (starts_with("</")) {
                m_p += 2;
                skip_ws();
                std::string close_tag = to_lower_ascii(strip_ns(read_name()));
                size_t gt = m_s.find('>', m_p);
                m_p = (gt == std::string::npos) ? m_n : (gt + 1);
                if (close_tag == parent_tag || parent_tag.empty()) {
                    return;
                }
                continue;
            }

            ++m_p;
            skip_ws();
            std::string raw_tag = read_name();
            if (raw_tag.empty()) {
                if (m_p < m_n) ++m_p;
                continue;
            }

            XmlNode node;
            node.tag = to_lower_ascii(strip_ns(raw_tag));
            bool self_close = false;

            while (m_p < m_n) {
                skip_ws();
                if (m_p >= m_n) break;
                if (m_s[m_p] == '>') {
                    ++m_p;
                    break;
                }
                if (starts_with("/>")) {
                    m_p += 2;
                    self_close = true;
                    break;
                }

                std::string attr_name = to_lower_ascii(strip_ns(read_name()));
                if (attr_name.empty()) {
                    ++m_p;
                    continue;
                }
                skip_ws();
                std::string attr_val;
                if (m_p < m_n && m_s[m_p] == '=') {
                    ++m_p;
                    skip_ws();
                    if (m_p < m_n && (m_s[m_p] == '"' || m_s[m_p] == '\'')) {
                        char q = m_s[m_p++];
                        size_t st = m_p;
                        while (m_p < m_n && m_s[m_p] != q) ++m_p;
                        attr_val = decode_xml_entities(m_s.substr(st, m_p - st));
                        if (m_p < m_n && m_s[m_p] == q) ++m_p;
                    } else {
                        size_t st = m_p;
                        while (m_p < m_n && !std::isspace(static_cast<unsigned char>(m_s[m_p])) &&
                               m_s[m_p] != '>' && m_s[m_p] != '/') {
                            ++m_p;
                        }
                        attr_val = m_s.substr(st, m_p - st);
                    }
                }
                node.attrs[attr_name] = std::move(attr_val);
            }

            if (!self_close) {
                parse_children(node, node.tag, depth + 1);
            }
            ++m_node_count;
            parent.children.push_back(std::move(node));
        }
    }
};

bool narrow_clamped_coord(double v, float& out) noexcept {
    if (!std::isfinite(v)) return false;
    double clamped = std::clamp(v, -1.0e6, 1.0e6);
    float f = static_cast<float>(clamped);
    if (!std::isfinite(f)) return false;
    out = f;
    return true;
}

bool parse_float_str(const std::string& s, float& out, float ref_size = 100.0f) {
    std::string t = trim_ascii(s);
    if (t.empty()) return false;
    char* endp = nullptr;
    double v = std::strtod(t.c_str(), &endp);
    if (endp == t.c_str() || !std::isfinite(v)) return false;
    std::string unit = to_lower_ascii(trim_ascii(std::string(endp)));
    if (unit == "%") {
        v = v * 0.01 * static_cast<double>(ref_size);
    } else if (unit == "pt") {
        v *= 1.3333333333;
    } else if (unit == "mm") {
        v *= 3.7795275591;
    } else if (unit == "cm") {
        v *= 37.795275591;
    } else if (unit == "in") {
        v *= 96.0;
    } else if (unit == "em") {
        v *= static_cast<double>(ref_size);
    }
    return narrow_clamped_coord(v, out);
}

std::vector<float> parse_number_list(const std::string& s) {
    std::vector<float> vals;
    const char* p = s.c_str();
    while (*p) {
        while (*p && (std::isspace(static_cast<unsigned char>(*p)) || *p == ',')) ++p;
        if (!*p) break;
        char* endp = nullptr;
        double v = std::strtod(p, &endp);
        if (endp == p) {
            ++p;
            continue;
        }
        float f = 0.0f;
        if (narrow_clamped_coord(v, f)) vals.push_back(f);
        p = endp;
    }
    return vals;
}

bool parse_hex_color(const std::string& s, ColorRGBA& out) {
    if (s.empty() || s[0] != '#') return false;
    auto hex_nib = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
        if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
        return -1;
    };
    const size_t n = s.size() - 1;
    if (n == 3 || n == 4) {
        int r = hex_nib(s[1]), g = hex_nib(s[2]), b = hex_nib(s[3]);
        int a = (n == 4) ? hex_nib(s[4]) : 15;
        if (r < 0 || g < 0 || b < 0 || a < 0) return false;
        out = ColorRGBA::from_srgb_u8(static_cast<uint8_t>(r * 17), static_cast<uint8_t>(g * 17),
                                      static_cast<uint8_t>(b * 17), static_cast<uint8_t>(a * 17));
        return true;
    }
    if (n == 6 || n == 8) {
        int r0 = hex_nib(s[1]), r1 = hex_nib(s[2]);
        int g0 = hex_nib(s[3]), g1 = hex_nib(s[4]);
        int b0 = hex_nib(s[5]), b1 = hex_nib(s[6]);
        int a0 = (n == 8) ? hex_nib(s[7]) : 15;
        int a1 = (n == 8) ? hex_nib(s[8]) : 15;
        if (r0 < 0 || r1 < 0 || g0 < 0 || g1 < 0 || b0 < 0 || b1 < 0 || a0 < 0 || a1 < 0) return false;
        out = ColorRGBA::from_srgb_u8(static_cast<uint8_t>((r0 << 4) | r1),
                                      static_cast<uint8_t>((g0 << 4) | g1),
                                      static_cast<uint8_t>((b0 << 4) | b1),
                                      static_cast<uint8_t>((a0 << 4) | a1));
        return true;
    }
    return false;
}

bool parse_css_color(const std::string& raw, ColorRGBA& out, const ColorRGBA* current_color = nullptr) {
    std::string s = to_lower_ascii(trim_ascii(raw));
    if (s.empty() || s == "none") return false;
    if (s == "transparent") {
        out = { 0, 0, 0, 0 };
        return true;
    }
    if (s == "currentcolor") {
        out = current_color ? *current_color : ColorRGBA::from_srgb_u8(0, 0, 0, 255);
        return true;
    }
    if (s[0] == '#') {
        return parse_hex_color(s, out);
    }
    if (s.rfind("rgb(", 0) == 0 || s.rfind("rgba(", 0) == 0) {
        size_t lp = s.find('(');
        size_t rp = s.rfind(')');
        if (lp != std::string::npos && rp != std::string::npos && rp > lp) {
            std::string body = s.substr(lp + 1, rp - lp - 1);
            float vals[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
            bool  is_pct[4] = { false, false, false, false };
            int   cnt = 0;
            const char* p = body.c_str();
            while (*p && cnt < 4) {
                while (*p && (std::isspace(static_cast<unsigned char>(*p)) || *p == ',' || *p == '/')) ++p;
                if (!*p) break;
                char* endp = nullptr;
                double v = std::strtod(p, &endp);
                if (endp == p) { ++p; continue; }
                float f = 0.0f;
                if (narrow_clamped_coord(v, f)) {
                    vals[cnt] = f;
                    if (*endp == '%') { is_pct[cnt] = true; ++endp; }
                    ++cnt;
                }
                p = endp;
            }
            if (cnt >= 3) {
                float r = clamp_f(vals[0] / (is_pct[0] ? 100.0f : 255.0f), 0.0f, 1.0f);
                float g = clamp_f(vals[1] / (is_pct[1] ? 100.0f : 255.0f), 0.0f, 1.0f);
                float b = clamp_f(vals[2] / (is_pct[2] ? 100.0f : 255.0f), 0.0f, 1.0f);
                float a = (cnt >= 4) ? clamp_f(is_pct[3] ? (vals[3] * 0.01f) : vals[3], 0.0f, 1.0f) : 1.0f;
                out = ColorRGBA::from_srgb_f(r, g, b, a);
                return true;
            }
        }
        return false;
    }

    struct NamedColor { const char* name; uint32_t hex; };
    static const NamedColor kColors[] = {
        { "black", 0x000000 }, { "white", 0xFFFFFF }, { "red", 0xFF0000 }, { "green", 0x008000 },
        { "lime", 0x00FF00 }, { "blue", 0x0000FF }, { "yellow", 0xFFFF00 }, { "cyan", 0x00FFFF },
        { "aqua", 0x00FFFF }, { "magenta", 0xFF00FF }, { "fuchsia", 0xFF00FF }, { "orange", 0xFFA500 },
        { "purple", 0x800080 }, { "pink", 0xFFC0CB }, { "gold", 0xFFD700 }, { "silver", 0xC0C0C0 },
        { "gray", 0x808080 }, { "grey", 0x808080 }, { "lightgray", 0xD3D3D3 }, { "darkgray", 0xA9A9A9 },
        { "dimgray", 0x696969 }, { "slategray", 0x708090 }, { "navy", 0x000080 }, { "teal", 0x008080 },
        { "maroon", 0x800000 }, { "olive", 0x808000 }, { "coral", 0xFF7F50 }, { "crimson", 0xDC143C },
        { "tomato", 0xFF6347 }, { "salmon", 0xFA8072 }, { "indigo", 0x4B0082 }, { "violet", 0xEE82EE },
        { "plum", 0xDDA0DD }, { "orchid", 0xDA70D6 }, { "turquoise", 0x40E0D0 }, { "skyblue", 0x87CEEB },
        { "deepskyblue", 0x00BFFF }, { "dodgerblue", 0x1E90FF }, { "royalblue", 0x4169E1 },
        { "steelblue", 0x4682B4 }, { "cornflowerblue", 0x6495ED }, { "limegreen", 0x32CD32 },
        { "springgreen", 0x00FF7F }, { "mediumseagreen", 0x3CB371 }, { "seagreen", 0x2E8B57 },
        { "forestgreen", 0x228B22 }, { "darkgreen", 0x006400 }, { "darkred", 0x8B0000 },
        { "darkblue", 0x00008B }, { "darkorange", 0xFF8C00 }, { "darkviolet", 0x9400D3 },
        { "hotpink", 0xFF69B4 }, { "deeppink", 0xFF1493 }, { "mediumpurple", 0x9370DB },
        { "midnightblue", 0x191970 }, { "rebeccapurple", 0x663399 }, { "chocolate", 0xD2691E },
        { "brown", 0xA52A2A }, { "khaki", 0xF0E68C }, { "beige", 0xF5F5DC }, { "ivory", 0xFFFFF0 },
        { "snow", 0xFFFAFA }
    };
    for (const auto& nc : kColors) {
        if (s == nc.name) {
            out = ColorRGBA::from_srgb_u8(static_cast<uint8_t>((nc.hex >> 16) & 0xFF),
                                          static_cast<uint8_t>((nc.hex >> 8) & 0xFF),
                                          static_cast<uint8_t>(nc.hex & 0xFF), 255);
            return true;
        }
    }
    return false;
}

std::string extract_url_id(const std::string& val) {
    std::string s = trim_ascii(val);
    std::string lo = to_lower_ascii(s);
    if (lo.rfind("url(", 0) != 0) return {};
    size_t hash = s.find('#');
    size_t rp   = s.rfind(')');
    if (hash == std::string::npos || rp == std::string::npos || rp <= hash + 1) return {};
    std::string id = trim_ascii(s.substr(hash + 1, rp - hash - 1));
    while (!id.empty() && (id.back() == '\'' || id.back() == '"')) id.pop_back();
    return id;
}

Mat2D parse_svg_transform(const std::string& s) {
    Mat2D res = Mat2D::identity();
    size_t p = 0;
    const size_t n = s.size();
    while (p < n) {
        while (p < n && (std::isspace(static_cast<unsigned char>(s[p])) || s[p] == ',')) ++p;
        size_t name_start = p;
        while (p < n && std::isalpha(static_cast<unsigned char>(s[p]))) ++p;
        std::string fn = to_lower_ascii(s.substr(name_start, p - name_start));
        while (p < n && std::isspace(static_cast<unsigned char>(s[p]))) ++p;
        if (p >= n || s[p] != '(') break;
        ++p;
        size_t arg_start = p;
        while (p < n && s[p] != ')') ++p;
        std::string args = s.substr(arg_start, p - arg_start);
        if (p < n && s[p] == ')') ++p;

        auto v = parse_number_list(args);
        if (fn == "translate" && !v.empty()) {
            res = res * Mat2D::translate(v[0], v.size() >= 2 ? v[1] : 0.0f);
        } else if (fn == "scale" && !v.empty()) {
            res = res * Mat2D::scale(v[0], v.size() >= 2 ? v[1] : v[0]);
        } else if (fn == "rotate" && !v.empty()) {
            if (v.size() >= 3) {
                res = res * Mat2D::translate(v[1], v[2]) * Mat2D::rotate_deg(v[0]) * Mat2D::translate(-v[1], -v[2]);
            } else {
                res = res * Mat2D::rotate_deg(v[0]);
            }
        } else if (fn == "skewx" && !v.empty()) {
            res = res * Mat2D::skew_x_deg(v[0]);
        } else if (fn == "skewy" && !v.empty()) {
            res = res * Mat2D::skew_y_deg(v[0]);
        } else if (fn == "matrix" && v.size() >= 6) {
            res = res * Mat2D{ v[0], v[1], v[2], v[3], v[4], v[5] };
        }
    }
    return res;
}

// CSS <style> Rule Engine (tag, .class, #id, compound tag.class#id, comma list)
struct CssRule {
    std::string                                  tag;
    std::vector<std::string>                     classes;
    std::string                                  id;
    int                                          specificity = 0;
    uint32_t                                     order       = 0;
    std::unordered_map<std::string, std::string> props;
};

std::string strip_css_comments(const std::string& css) {
    std::string out;
    out.reserve(css.size());
    for (size_t i = 0; i < css.size();) {
        if (i + 1 < css.size() && css[i] == '/' && css[i + 1] == '*') {
            size_t end = css.find("*/", i + 2);
            i = (end == std::string::npos) ? css.size() : (end + 2);
        } else {
            out.push_back(css[i++]);
        }
    }
    return out;
}

void parse_css_declarations(const std::string& decls, std::unordered_map<std::string, std::string>& out) {
    size_t p = 0;
    while (p < decls.size()) {
        size_t semi = decls.find(';', p);
        if (semi == std::string::npos) semi = decls.size();
        size_t colon = decls.find(':', p);
        if (colon != std::string::npos && colon < semi) {
            std::string k = to_lower_ascii(trim_ascii(decls.substr(p, colon - p)));
            std::string v = trim_ascii(decls.substr(colon + 1, semi - colon - 1));
            // Strip trailing !important
            std::string vlo = to_lower_ascii(v);
            size_t imp = vlo.rfind("!important");
            if (imp != std::string::npos) {
                v = trim_ascii(v.substr(0, imp));
            }
            if (!k.empty() && !v.empty()) {
                out[k] = std::move(v);
            }
        }
        p = semi + 1;
    }
}

void parse_css_stylesheet(const std::string& raw_css, std::vector<CssRule>& rules) {
    std::string css = strip_css_comments(raw_css);
    size_t p = 0;
    const size_t n = css.size();
    while (p < n) {
        while (p < n && std::isspace(static_cast<unsigned char>(css[p]))) ++p;
        if (p >= n) break;
        if (css[p] == '@') {
            // Skip @media / @import / @keyframes cleanly
            size_t semi = css.find(';', p);
            size_t lb   = css.find('{', p);
            if (semi != std::string::npos && (lb == std::string::npos || semi < lb)) {
                p = semi + 1;
            } else if (lb != std::string::npos) {
                int depth = 1;
                p = lb + 1;
                while (p < n && depth > 0) {
                    if (css[p] == '{') ++depth;
                    else if (css[p] == '}') --depth;
                    ++p;
                }
            } else {
                break;
            }
            continue;
        }
        size_t lb = css.find('{', p);
        if (lb == std::string::npos) break;
        size_t rb = css.find('}', lb + 1);
        if (rb == std::string::npos) break;

        std::string sel_list = css.substr(p, lb - p);
        std::string decl_blk = css.substr(lb + 1, rb - lb - 1);
        p = rb + 1;

        std::unordered_map<std::string, std::string> props;
        parse_css_declarations(decl_blk, props);
        if (props.empty()) continue;

        // Split comma-separated selectors
        size_t sp = 0;
        while (sp < sel_list.size()) {
            size_t comma = sel_list.find(',', sp);
            if (comma == std::string::npos) comma = sel_list.size();
            std::string full_sel = trim_ascii(sel_list.substr(sp, comma - sp));
            sp = comma + 1;
            if (full_sel.empty()) continue;

            // Take right-most simple selector token (e.g. "g > path.cls-1" -> "path.cls-1")
            size_t last_ws = full_sel.find_last_of(" \t\r\n>+~");
            std::string token = (last_ws == std::string::npos) ? full_sel : full_sel.substr(last_ws + 1);
            // Strip pseudo-classes like :hover
            size_t pseudo = token.find(':');
            if (pseudo != std::string::npos) token = token.substr(0, pseudo);
            token = trim_ascii(token);
            if (token.empty()) continue;

            CssRule r{};
            r.order = static_cast<uint32_t>(rules.size());
            r.props = props;

            size_t idx = 0;
            while (idx < token.size()) {
                if (token[idx] == '.') {
                    ++idx;
                    size_t st = idx;
                    while (idx < token.size() && token[idx] != '.' && token[idx] != '#') ++idx;
                    std::string cn = token.substr(st, idx - st);
                    if (!cn.empty()) {
                        r.classes.push_back(std::move(cn));
                        r.specificity += 10;
                    }
                } else if (token[idx] == '#') {
                    ++idx;
                    size_t st = idx;
                    while (idx < token.size() && token[idx] != '.' && token[idx] != '#') ++idx;
                    std::string idn = token.substr(st, idx - st);
                    if (!idn.empty()) {
                        r.id = std::move(idn);
                        r.specificity += 100;
                    }
                } else {
                    size_t st = idx;
                    while (idx < token.size() && token[idx] != '.' && token[idx] != '#') ++idx;
                    std::string tn = to_lower_ascii(token.substr(st, idx - st));
                    if (!tn.empty() && tn != "*") {
                        r.tag = std::move(tn);
                        r.specificity += 1;
                    }
                }
            }
            if (!r.tag.empty() || !r.classes.empty() || !r.id.empty() || token == "*") {
                rules.push_back(std::move(r));
            }
        }
    }
}

void collect_styles_and_ids(
    const XmlNode&                                  node,
    std::vector<CssRule>&                           css_rules,
    std::unordered_map<std::string, const XmlNode*>& id_map,
    std::unordered_map<std::string, const XmlNode*>& clip_map,
    std::unordered_map<std::string, const XmlNode*>& mask_map)
{
    if (node.tag == "style" && !node.text.empty()) {
        parse_css_stylesheet(node.text, css_rules);
    }
    auto id_it = node.attrs.find("id");
    if (id_it != node.attrs.end() && !id_it->second.empty()) {
        id_map[id_it->second] = &node;
        if (node.tag == "clippath") clip_map[id_it->second] = &node;
        if (node.tag == "mask")     mask_map[id_it->second] = &node;
    }
    for (const auto& ch : node.children) {
        collect_styles_and_ids(ch, css_rules, id_map, clip_map, mask_map);
    }
}

bool node_matches_rule(const XmlNode& node, const CssRule& r) {
    if (!r.tag.empty() && r.tag != node.tag) return false;
    if (!r.id.empty()) {
        auto it = node.attrs.find("id");
        if (it == node.attrs.end() || it->second != r.id) return false;
    }
    if (!r.classes.empty()) {
        auto it = node.attrs.find("class");
        if (it == node.attrs.end() || it->second.empty()) return false;
        const std::string& cl = it->second;
        for (const auto& req_cls : r.classes) {
            bool found = false;
            size_t p = 0;
            while (p < cl.size()) {
                while (p < cl.size() && std::isspace(static_cast<unsigned char>(cl[p]))) ++p;
                size_t st = p;
                while (p < cl.size() && !std::isspace(static_cast<unsigned char>(cl[p]))) ++p;
                if (p > st && cl.compare(st, p - st, req_cls) == 0) {
                    found = true;
                    break;
                }
            }
            if (!found) return false;
        }
    }
    return true;
}

void emit_svg_elliptical_arc(
    PathSubContour& c,
    Vec2            p0,
    float           rx_in,
    float           ry_in,
    float           x_axis_rot_deg,
    bool            large_arc,
    bool            sweep,
    Vec2            p1)
{
    if (!std::isfinite(p0.x) || !std::isfinite(p0.y) || !std::isfinite(p1.x) || !std::isfinite(p1.y)) return;
    if (len2_sq(p1 - p0) < 1e-8f) return;
    double rx = std::abs(static_cast<double>(rx_in));
    double ry = std::abs(static_cast<double>(ry_in));
    if (!std::isfinite(rx) || !std::isfinite(ry) || !std::isfinite(x_axis_rot_deg) || rx < 1e-5 || ry < 1e-5) {
        c.segs.push_back({ SegKind::Line, p0, p1, {}, {} });
        return;
    }

    constexpr double kPiD    = 3.14159265358979323846;
    constexpr double kTwoPiD = 6.28318530717958647692;
    const double phi  = static_cast<double>(x_axis_rot_deg) * (kPiD / 180.0);
    const double cphi = std::cos(phi);
    const double sphi = std::sin(phi);

    const double dx2 = 0.5 * (static_cast<double>(p0.x) - static_cast<double>(p1.x));
    const double dy2 = 0.5 * (static_cast<double>(p0.y) - static_cast<double>(p1.y));
    const double x1p =  cphi * dx2 + sphi * dy2;
    const double y1p = -sphi * dx2 + cphi * dy2;

    double rx2 = rx * rx;
    double ry2 = ry * ry;
    const double x1p2 = x1p * x1p;
    const double y1p2 = y1p * y1p;
    const double lambda = x1p2 / rx2 + y1p2 / ry2;
    if (lambda > 1.0) {
        const double sq = std::sqrt(lambda);
        rx *= sq;
        ry *= sq;
        rx2 = rx * rx;
        ry2 = ry * ry;
    }

    const double num  = (std::max)(0.0, rx2 * ry2 - rx2 * y1p2 - ry2 * x1p2);
    const double den  = (std::max)(rx2 * y1p2 + ry2 * x1p2, 1e-18);
    double coef = std::sqrt(num / den);
    if (large_arc == sweep) coef = -coef;
    const double cxp =  coef * (rx * y1p / ry);
    const double cyp = -coef * (ry * x1p / rx);

    const double cx = cphi * cxp - sphi * cyp + 0.5 * (static_cast<double>(p0.x) + static_cast<double>(p1.x));
    const double cy = sphi * cxp + cphi * cyp + 0.5 * (static_cast<double>(p0.y) + static_cast<double>(p1.y));

    auto vec_angle = [](double ux, double uy, double vx, double vy) -> double {
        const double lu = std::sqrt(ux * ux + uy * uy);
        const double lv = std::sqrt(vx * vx + vy * vy);
        const double dp = std::clamp((ux * vx + uy * vy) / (std::max)(lu * lv, 1e-18), -1.0, 1.0);
        const double a  = std::acos(dp);
        return ((ux * vy - uy * vx) < 0.0) ? -a : a;
    };

    const double v1x = (x1p - cxp) / rx;
    const double v1y = (y1p - cyp) / ry;
    const double v2x = (-x1p - cxp) / rx;
    const double v2y = (-y1p - cyp) / ry;
    const double theta1 = vec_angle(1.0, 0.0, v1x, v1y);
    double dtheta = vec_angle(v1x, v1y, v2x, v2y);
    if (!sweep && dtheta > 0.0) dtheta -= kTwoPiD;
    else if (sweep && dtheta < 0.0) dtheta += kTwoPiD;

    if (!std::isfinite(cx) || !std::isfinite(cy) || !std::isfinite(theta1) || !std::isfinite(dtheta)) {
        c.segs.push_back({ SegKind::Line, p0, p1, {}, {} });
        return;
    }

    const int segs = clamp_i(static_cast<int>(std::ceil(std::abs(dtheta) / (kPiD * 0.5))), 1, 16);
    const double step  = dtheta / static_cast<double>(segs);
    const double alpha = (4.0 / 3.0) * std::tan(step * 0.25);

    auto arc_pt = [&](double ang) -> Vec2 {
        const double ex = rx * std::cos(ang);
        const double ey = ry * std::sin(ang);
        return { static_cast<float>(cx + cphi * ex - sphi * ey),
                 static_cast<float>(cy + sphi * ex + cphi * ey) };
    };
    auto arc_tan = [&](double ang) -> Vec2 {
        const double tx = -rx * std::sin(ang);
        const double ty =  ry * std::cos(ang);
        return { static_cast<float>(cphi * tx - sphi * ty),
                 static_cast<float>(sphi * tx + cphi * ty) };
    };

    Vec2 cur = p0;
    for (int i = 0; i < segs; ++i) {
        const double a0 = theta1 + static_cast<double>(i) * step;
        const double a1 = a0 + step;
        Vec2 end_pt = (i + 1 == segs) ? p1 : arc_pt(a1);
        Vec2 c1 = cur + arc_tan(a0) * static_cast<float>(alpha);
        Vec2 c2 = end_pt - arc_tan(a1) * static_cast<float>(alpha);
        if (!std::isfinite(c1.x) || !std::isfinite(c1.y) || !std::isfinite(c2.x) || !std::isfinite(c2.y) ||
            !std::isfinite(end_pt.x) || !std::isfinite(end_pt.y)) {
            c.segs.push_back({ SegKind::Line, cur, p1, {}, {} });
            return;
        }
        c.segs.push_back({ SegKind::Cubic, cur, c1, c2, end_pt });
        cur = end_pt;
    }
}

class SvgPathParser {
public:
    explicit SvgPathParser(const std::string& d) : m_s(d), m_n(d.size()) {}

    void parse(std::vector<PathSubContour>& out) {
        PathSubContour cur_contour;
        Vec2 cur{ 0.0f, 0.0f };
        Vec2 start{ 0.0f, 0.0f };
        Vec2 last_ctrl{ 0.0f, 0.0f };
        char prev_cmd = 0;
        char cmd = 0;

        auto flush_contour = [&]() {
            if (!cur_contour.segs.empty()) {
                out.push_back(std::move(cur_contour));
                cur_contour = PathSubContour{};
            }
        };

        while (true) {
            skip_sep();
            if (m_p >= m_n) break;

            if (std::isalpha(static_cast<unsigned char>(m_s[m_p]))) {
                cmd = m_s[m_p++];
            } else if (cmd == 0) {
                break;
            } else {
                if (cmd == 'M') cmd = 'L';
                else if (cmd == 'm') cmd = 'l';
            }

            const bool rel = (cmd >= 'a' && cmd <= 'z');
            const char up = static_cast<char>(std::toupper(static_cast<unsigned char>(cmd)));

            if (up == 'Z') {
                if (len2_sq(start - cur) > 1e-6f) {
                    cur_contour.segs.push_back({ SegKind::Line, cur, start, {}, {} });
                }
                cur_contour.closed = true;
                cur = start;
                flush_contour();
                prev_cmd = up;
                cmd = 0;
                continue;
            }

            if (up == 'M') {
                float x = 0, y = 0;
                if (!read_num(x) || !read_num(y)) break;
                flush_contour();
                cur = rel ? (cur + Vec2(x, y)) : Vec2(x, y);
                start = cur;
                last_ctrl = cur;
                prev_cmd = up;
            } else if (up == 'L') {
                float x = 0, y = 0;
                if (!read_num(x) || !read_num(y)) break;
                Vec2 p1 = rel ? (cur + Vec2(x, y)) : Vec2(x, y);
                cur_contour.segs.push_back({ SegKind::Line, cur, p1, {}, {} });
                cur = p1;
                last_ctrl = cur;
                prev_cmd = up;
            } else if (up == 'H') {
                float x = 0;
                if (!read_num(x)) break;
                Vec2 p1{ rel ? (cur.x + x) : x, cur.y };
                cur_contour.segs.push_back({ SegKind::Line, cur, p1, {}, {} });
                cur = p1;
                last_ctrl = cur;
                prev_cmd = up;
            } else if (up == 'V') {
                float y = 0;
                if (!read_num(y)) break;
                Vec2 p1{ cur.x, rel ? (cur.y + y) : y };
                cur_contour.segs.push_back({ SegKind::Line, cur, p1, {}, {} });
                cur = p1;
                last_ctrl = cur;
                prev_cmd = up;
            } else if (up == 'C') {
                float x1, y1, x2, y2, x, y;
                if (!read_num(x1) || !read_num(y1) || !read_num(x2) || !read_num(y2) || !read_num(x) || !read_num(y)) break;
                Vec2 c1 = rel ? (cur + Vec2(x1, y1)) : Vec2(x1, y1);
                Vec2 c2 = rel ? (cur + Vec2(x2, y2)) : Vec2(x2, y2);
                Vec2 p1 = rel ? (cur + Vec2(x, y))   : Vec2(x, y);
                cur_contour.segs.push_back({ SegKind::Cubic, cur, c1, c2, p1 });
                last_ctrl = c2;
                cur = p1;
                prev_cmd = up;
            } else if (up == 'S') {
                float x2, y2, x, y;
                if (!read_num(x2) || !read_num(y2) || !read_num(x) || !read_num(y)) break;
                Vec2 c1 = (prev_cmd == 'C' || prev_cmd == 'S') ? (cur * 2.0f - last_ctrl) : cur;
                Vec2 c2 = rel ? (cur + Vec2(x2, y2)) : Vec2(x2, y2);
                Vec2 p1 = rel ? (cur + Vec2(x, y))   : Vec2(x, y);
                cur_contour.segs.push_back({ SegKind::Cubic, cur, c1, c2, p1 });
                last_ctrl = c2;
                cur = p1;
                prev_cmd = up;
            } else if (up == 'Q') {
                float x1, y1, x, y;
                if (!read_num(x1) || !read_num(y1) || !read_num(x) || !read_num(y)) break;
                Vec2 q1 = rel ? (cur + Vec2(x1, y1)) : Vec2(x1, y1);
                Vec2 p1 = rel ? (cur + Vec2(x, y))   : Vec2(x, y);
                cur_contour.segs.push_back({ SegKind::Quad, cur, q1, p1, {} });
                last_ctrl = q1;
                cur = p1;
                prev_cmd = up;
            } else if (up == 'T') {
                float x, y;
                if (!read_num(x) || !read_num(y)) break;
                Vec2 q1 = (prev_cmd == 'Q' || prev_cmd == 'T') ? (cur * 2.0f - last_ctrl) : cur;
                Vec2 p1 = rel ? (cur + Vec2(x, y)) : Vec2(x, y);
                cur_contour.segs.push_back({ SegKind::Quad, cur, q1, p1, {} });
                last_ctrl = q1;
                cur = p1;
                prev_cmd = up;
            } else if (up == 'A') {
                float rx, ry, rot, x, y;
                bool large_arc = false, sweep = false;
                if (!read_num(rx) || !read_num(ry) || !read_num(rot) ||
                    !read_flag(large_arc) || !read_flag(sweep) ||
                    !read_num(x) || !read_num(y)) break;
                Vec2 p1 = rel ? (cur + Vec2(x, y)) : Vec2(x, y);
                emit_svg_elliptical_arc(cur_contour, cur, rx, ry, rot, large_arc, sweep, p1);
                cur = p1;
                last_ctrl = cur;
                prev_cmd = up;
            } else {
                break;
            }
        }
        flush_contour();
    }

private:
    static constexpr size_t kMaxXmlNodes = 65536;

    const std::string& m_s;
    size_t             m_n = 0;
    size_t             m_p = 0;
    size_t             m_node_count = 0;

    void skip_sep() {
        while (m_p < m_n && (std::isspace(static_cast<unsigned char>(m_s[m_p])) || m_s[m_p] == ',')) ++m_p;
    }

    bool read_flag(bool& out) {
        skip_sep();
        if (m_p >= m_n) return false;
        if (m_s[m_p] == '0') { out = false; ++m_p; return true; }
        if (m_s[m_p] == '1') { out = true;  ++m_p; return true; }
        return false;
    }

    bool read_num(float& out) {
        skip_sep();
        if (m_p >= m_n) return false;
        const char* start = m_s.c_str() + m_p;
        char* endp = nullptr;
        double v = std::strtod(start, &endp);
        if (endp == start) return false;
        m_p = static_cast<size_t>(endp - m_s.c_str());
        return narrow_clamped_coord(v, out);
    }
};

struct SvgStyleState {
    ColorRGBA          current_color  = ColorRGBA::from_srgb_u8(0, 0, 0, 255);
    PaintDef           fill{};
    FillRule           fill_rule      = FillRule::NonZero;
    float              fill_opacity   = 1.0f;
    PaintDef           stroke{};
    float              stroke_width   = 1.0f;
    float              stroke_opacity = 1.0f;
    LineCap            line_cap       = LineCap::Butt;
    LineJoin           line_join      = LineJoin::Miter;
    float              miter_limit    = 4.0f;
    std::vector<float> dash_array;
    float              dash_offset    = 0.0f;
    float              opacity        = 1.0f;
    bool               visible        = true;

    // Text inheritance attributes
    std::string        font_family    = "Segoe UI";
    float              font_size      = 32.0f;
    float              font_weight    = 400.0f;
    bool               font_italic    = false;
    int                text_anchor    = 0; // 0=start, 1=middle, 2=end
};

struct SvgGradEntry {
    PaintDef    def;
    std::string href;
};

struct SvgDocContext {
    std::vector<CssRule>                            css_rules;
    std::unordered_map<std::string, SvgGradEntry>   grads;
    std::unordered_map<std::string, const XmlNode*> id_map;
    std::unordered_map<std::string, const XmlNode*> clip_map;
    std::unordered_map<std::string, const XmlNode*> mask_map;
    float                                           vw = 512.0f;
    float                                           vh = 512.0f;
};

std::unordered_map<std::string, std::string> resolve_node_attrs(
    const XmlNode&              node,
    const std::vector<CssRule>& css_rules)
{
    // Specificity order per SVG/CSS spec: presentation attributes < CSS rules (by specificity, order) < inline style=""
    std::unordered_map<std::string, std::string> merged = node.attrs;

    if (!css_rules.empty()) {
        std::vector<const CssRule*> matched;
        for (const auto& r : css_rules) {
            if (node_matches_rule(node, r)) matched.push_back(&r);
        }
        std::sort(matched.begin(), matched.end(), [](const CssRule* a, const CssRule* b) {
            if (a->specificity != b->specificity) return a->specificity < b->specificity;
            return a->order < b->order;
        });
        for (const CssRule* r : matched) {
            for (const auto& kv : r->props) {
                merged[kv.first] = kv.second;
            }
        }
    }

    auto it = node.attrs.find("style");
    if (it != node.attrs.end() && !it->second.empty()) {
        parse_css_declarations(it->second, merged);
    }
    return merged;
}

void collect_gradients(
    const XmlNode&                                node,
    const std::vector<CssRule>&                   css_rules,
    std::unordered_map<std::string, SvgGradEntry>& grads,
    float                                         vw,
    float                                         vh)
{
    if (node.tag == "lineargradient" || node.tag == "radialgradient") {
        auto id_it = node.attrs.find("id");
        if (id_it != node.attrs.end() && !id_it->second.empty()) {
            SvgGradEntry entry;
            entry.def.kind = (node.tag == "lineargradient") ? PaintKind::LinearGradient : PaintKind::RadialGradient;
            auto gu = node.attrs.find("gradientunits");
            entry.def.object_bbox_units = (gu == node.attrs.end() || to_lower_ascii(gu->second) != "userspaceonuse");
            float ref_x = entry.def.object_bbox_units ? 1.0f : vw;
            float ref_y = entry.def.object_bbox_units ? 1.0f : vh;

            if (entry.def.kind == PaintKind::LinearGradient) {
                entry.def.x0 = 0.0f; entry.def.y0 = 0.0f; entry.def.x1 = ref_x; entry.def.y1 = 0.0f;
                auto ax0 = node.attrs.find("x1"); if (ax0 != node.attrs.end()) parse_float_str(ax0->second, entry.def.x0, ref_x);
                auto ay0 = node.attrs.find("y1"); if (ay0 != node.attrs.end()) parse_float_str(ay0->second, entry.def.y0, ref_y);
                auto ax1 = node.attrs.find("x2"); if (ax1 != node.attrs.end()) parse_float_str(ax1->second, entry.def.x1, ref_x);
                auto ay1 = node.attrs.find("y2"); if (ay1 != node.attrs.end()) parse_float_str(ay1->second, entry.def.y1, ref_y);
            } else {
                entry.def.x0 = 0.5f * ref_x; entry.def.y0 = 0.5f * ref_y;
                entry.def.radius = 0.5f * (std::max)(ref_x, ref_y);
                auto acx = node.attrs.find("cx"); if (acx != node.attrs.end()) parse_float_str(acx->second, entry.def.x0, ref_x);
                auto acy = node.attrs.find("cy"); if (acy != node.attrs.end()) parse_float_str(acy->second, entry.def.y0, ref_y);
                auto ar  = node.attrs.find("r");  if (ar  != node.attrs.end()) parse_float_str(ar->second,  entry.def.radius, (std::max)(ref_x, ref_y));
                entry.def.x1 = entry.def.x0; entry.def.y1 = entry.def.y0;
                auto afx = node.attrs.find("fx"); if (afx != node.attrs.end()) parse_float_str(afx->second, entry.def.x1, ref_x);
                auto afy = node.attrs.find("fy"); if (afy != node.attrs.end()) parse_float_str(afy->second, entry.def.y1, ref_y);
            }

            auto gt = node.attrs.find("gradienttransform");
            if (gt != node.attrs.end() && !gt->second.empty()) {
                Mat2D gm = parse_svg_transform(gt->second);
                Vec2 p0 = gm.apply({ entry.def.x0, entry.def.y0 });
                Vec2 p1 = gm.apply({ entry.def.x1, entry.def.y1 });
                entry.def.x0 = p0.x; entry.def.y0 = p0.y;
                entry.def.x1 = p1.x; entry.def.y1 = p1.y;
                if (entry.def.kind == PaintKind::RadialGradient) {
                    entry.def.radius *= gm.avg_scale();
                }
            }

            auto sm = node.attrs.find("spreadmethod");
            if (sm != node.attrs.end()) {
                std::string sv = to_lower_ascii(sm->second);
                if (sv == "reflect") entry.def.spread_mode = 1;
                else if (sv == "repeat") entry.def.spread_mode = 2;
            }

            auto hr = node.attrs.find("href");
            if (hr != node.attrs.end() && !hr->second.empty()) {
                entry.href = (hr->second[0] == '#') ? hr->second.substr(1) : hr->second;
            }

            for (const auto& ch : node.children) {
                if (ch.tag != "stop") continue;
                auto ma = resolve_node_attrs(ch, css_rules);
                GradientStop gs;
                auto off_it = ma.find("offset");
                if (off_it != ma.end()) {
                    parse_float_str(off_it->second, gs.offset, 1.0f);
                    gs.offset = clamp_f(gs.offset, 0.0f, 1.0f);
                }
                auto col_it = ma.find("stop-color");
                if (col_it != ma.end()) parse_css_color(col_it->second, gs.color);
                auto op_it = ma.find("stop-opacity");
                if (op_it != ma.end()) {
                    float so = 1.0f;
                    if (parse_float_str(op_it->second, so, 1.0f)) gs.color.a *= clamp_f(so, 0.0f, 1.0f);
                }
                entry.def.stops.push_back(gs);
            }
            grads[id_it->second] = std::move(entry);
        }
    }
    for (const auto& ch : node.children) {
        collect_gradients(ch, css_rules, grads, vw, vh);
    }
}

void resolve_gradient_hrefs(std::unordered_map<std::string, SvgGradEntry>& grads) {
    for (auto& kv : grads) {
        if (kv.second.def.stops.empty() && !kv.second.href.empty()) {
            std::string cur = kv.second.href;
            for (int hop = 0; hop < 8 && !cur.empty(); ++hop) {
                auto it = grads.find(cur);
                if (it == grads.end()) break;
                if (!it->second.def.stops.empty()) {
                    kv.second.def.stops = it->second.def.stops;
                    break;
                }
                if (it->second.href == cur) break;
                cur = it->second.href;
            }
        }
        std::sort(kv.second.def.stops.begin(), kv.second.def.stops.end(),
                  [](const GradientStop& a, const GradientStop& b) { return a.offset < b.offset; });
    }
}

bool parse_paint_attr(
    const std::string&                             val,
    const std::unordered_map<std::string, SvgGradEntry>& grads,
    const ColorRGBA&                               current_color,
    PaintDef&                                      out)
{
    std::string s = trim_ascii(val);
    std::string lo = to_lower_ascii(s);
    if (lo == "none") {
        out = PaintDef{};
        out.kind = PaintKind::None;
        return true;
    }
    if (lo.rfind("url(", 0) == 0) {
        std::string id = extract_url_id(s);
        if (!id.empty()) {
            auto it = grads.find(id);
            if (it != grads.end()) {
                out = it->second.def;
                return true;
            }
        }
        return false;
    }
    ColorRGBA col{};
    if (parse_css_color(s, col, &current_color)) {
        out = PaintDef{};
        out.kind  = PaintKind::Solid;
        out.solid = col;
        return true;
    }
    return false;
}

SvgStyleState apply_node_style(
    const std::unordered_map<std::string, std::string>& attrs,
    const SvgStyleState&                                parent,
    const SvgDocContext&                                ctx)
{
    SvgStyleState st = parent;

    auto disp = attrs.find("display");
    if (disp != attrs.end() && to_lower_ascii(disp->second) == "none") st.visible = false;
    auto vis = attrs.find("visibility");
    if (vis != attrs.end() && to_lower_ascii(vis->second) == "hidden") st.visible = false;

    auto col_it = attrs.find("color");
    if (col_it != attrs.end()) {
        ColorRGBA c{};
        if (parse_css_color(col_it->second, c, &parent.current_color)) {
            st.current_color = c;
        }
    }

    auto op = attrs.find("opacity");
    if (op != attrs.end()) {
        float v = 1.0f;
        if (parse_float_str(op->second, v, 1.0f)) st.opacity *= clamp_f(v, 0.0f, 1.0f);
    }
    auto fill = attrs.find("fill");
    if (fill != attrs.end()) parse_paint_attr(fill->second, ctx.grads, st.current_color, st.fill);

    auto fo = attrs.find("fill-opacity");
    if (fo != attrs.end()) {
        float v = 1.0f;
        if (parse_float_str(fo->second, v, 1.0f)) st.fill_opacity = clamp_f(v, 0.0f, 1.0f);
    }
    auto fr = attrs.find("fill-rule");
    if (fr != attrs.end()) {
        st.fill_rule = (to_lower_ascii(fr->second) == "evenodd") ? FillRule::EvenOdd : FillRule::NonZero;
    }

    auto stroke = attrs.find("stroke");
    if (stroke != attrs.end()) parse_paint_attr(stroke->second, ctx.grads, st.current_color, st.stroke);

    auto so = attrs.find("stroke-opacity");
    if (so != attrs.end()) {
        float v = 1.0f;
        if (parse_float_str(so->second, v, 1.0f)) st.stroke_opacity = clamp_f(v, 0.0f, 1.0f);
    }
    auto sw = attrs.find("stroke-width");
    if (sw != attrs.end()) {
        float v = 1.0f;
        if (parse_float_str(sw->second, v, ctx.vw)) st.stroke_width = (std::max)(v, 0.0f);
    }
    auto lc = attrs.find("stroke-linecap");
    if (lc != attrs.end()) {
        std::string v = to_lower_ascii(lc->second);
        if (v == "round") st.line_cap = LineCap::Round;
        else if (v == "square") st.line_cap = LineCap::Square;
        else st.line_cap = LineCap::Butt;
    }
    auto lj = attrs.find("stroke-linejoin");
    if (lj != attrs.end()) {
        std::string v = to_lower_ascii(lj->second);
        if (v == "round") st.line_join = LineJoin::Round;
        else if (v == "bevel") st.line_join = LineJoin::Bevel;
        else st.line_join = LineJoin::Miter;
    }
    auto ml = attrs.find("stroke-miterlimit");
    if (ml != attrs.end()) {
        float v = 4.0f;
        if (parse_float_str(ml->second, v, 1.0f)) st.miter_limit = (std::max)(v, 1.0f);
    }
    auto da = attrs.find("stroke-dasharray");
    if (da != attrs.end()) {
        if (to_lower_ascii(da->second) == "none") st.dash_array.clear();
        else st.dash_array = parse_number_list(da->second);
    }
    auto dof = attrs.find("stroke-dashoffset");
    if (dof != attrs.end()) {
        float v = 0.0f;
        if (parse_float_str(dof->second, v, ctx.vw)) st.dash_offset = v;
    }

    // Typography attributes
    auto ff = attrs.find("font-family");
    if (ff != attrs.end() && !ff->second.empty()) {
        std::string fam = ff->second;
        size_t comma = fam.find(',');
        if (comma != std::string::npos) fam = fam.substr(0, comma);
        fam = trim_ascii(fam);
        while (!fam.empty() && (fam.front() == '\'' || fam.front() == '"')) fam.erase(fam.begin());
        while (!fam.empty() && (fam.back() == '\'' || fam.back() == '"')) fam.pop_back();
        if (!fam.empty()) st.font_family = std::move(fam);
    }
    auto fs = attrs.find("font-size");
    if (fs != attrs.end()) {
        float v = st.font_size;
        if (parse_float_str(fs->second, v, st.font_size) && v > 0.5f) st.font_size = v;
    }
    auto fw = attrs.find("font-weight");
    if (fw != attrs.end()) {
        std::string v = to_lower_ascii(trim_ascii(fw->second));
        if (v == "bold" || v == "bolder") st.font_weight = 700.0f;
        else if (v == "normal") st.font_weight = 400.0f;
        else if (v == "lighter") st.font_weight = 300.0f;
        else {
            float num = 400.0f;
            if (parse_float_str(v, num, 1.0f)) st.font_weight = clamp_f(num, 100.0f, 950.0f);
        }
    }
    auto fst = attrs.find("font-style");
    if (fst != attrs.end()) {
        std::string v = to_lower_ascii(trim_ascii(fst->second));
        st.font_italic = (v == "italic" || v == "oblique");
    }
    auto ta = attrs.find("text-anchor");
    if (ta != attrs.end()) {
        std::string v = to_lower_ascii(trim_ascii(ta->second));
        if (v == "middle") st.text_anchor = 1;
        else if (v == "end") st.text_anchor = 2;
        else st.text_anchor = 0;
    }

    return st;
}

void emit_ellipse_contour(std::vector<PathSubContour>& contours, float cx, float cy, float rx, float ry) {
    if (rx <= 1e-5f || ry <= 1e-5f) return;
    constexpr float kKappa = 0.5522847498307936f;
    float kx = rx * kKappa;
    float ky = ry * kKappa;
    PathSubContour c;
    c.closed = true;
    c.segs.push_back({ SegKind::Cubic, {cx + rx, cy}, {cx + rx, cy + ky}, {cx + kx, cy + ry}, {cx, cy + ry} });
    c.segs.push_back({ SegKind::Cubic, {cx, cy + ry}, {cx - kx, cy + ry}, {cx - rx, cy + ky}, {cx - rx, cy} });
    c.segs.push_back({ SegKind::Cubic, {cx - rx, cy}, {cx - rx, cy - ky}, {cx - kx, cy - ry}, {cx, cy - ry} });
    c.segs.push_back({ SegKind::Cubic, {cx, cy - ry}, {cx + kx, cy - ry}, {cx + rx, cy - ky}, {cx + rx, cy} });
    contours.push_back(std::move(c));
}

bool build_primitive_contours(
    const XmlNode&                                      node,
    const std::unordered_map<std::string, std::string>& attrs,
    const SvgStyleState&                                st,
    float                                               vw,
    float                                               vh,
    std::vector<PathSubContour>&                        out_contours,
    bool&                                               out_is_line)
{
    out_is_line = false;
    auto attr_f = [&](const char* k, float def, float ref) -> float {
        auto it = attrs.find(k);
        if (it == attrs.end()) return def;
        float v = def;
        parse_float_str(it->second, v, ref);
        return v;
    };

    if (node.tag == "path") {
        auto dit = attrs.find("d");
        if (dit != attrs.end()) {
            SvgPathParser pp(dit->second);
            pp.parse(out_contours);
        }
        return true;
    }
    if (node.tag == "rect") {
        float x = attr_f("x", 0.0f, vw);
        float y = attr_f("y", 0.0f, vh);
        float w = attr_f("width", 0.0f, vw);
        float h = attr_f("height", 0.0f, vh);
        if (w > 1e-4f && h > 1e-4f) {
            float rx = attr_f("rx", -1.0f, vw);
            float ry = attr_f("ry", -1.0f, vh);
            if (rx < 0.0f && ry >= 0.0f) rx = ry;
            if (ry < 0.0f && rx >= 0.0f) ry = rx;
            rx = clamp_f(rx < 0.0f ? 0.0f : rx, 0.0f, w * 0.5f);
            ry = clamp_f(ry < 0.0f ? 0.0f : ry, 0.0f, h * 0.5f);
            PathSubContour c;
            c.closed = true;
            if (rx < 1e-3f || ry < 1e-3f) {
                Vec2 p0{ x, y }, p1{ x + w, y }, p2{ x + w, y + h }, p3{ x, y + h };
                c.segs.push_back({ SegKind::Line, p0, p1, {}, {} });
                c.segs.push_back({ SegKind::Line, p1, p2, {}, {} });
                c.segs.push_back({ SegKind::Line, p2, p3, {}, {} });
                c.segs.push_back({ SegKind::Line, p3, p0, {}, {} });
            } else {
                constexpr float kKappa = 0.5522847498307936f;
                float kx = rx * kKappa, ky = ry * kKappa;
                float x1 = x + w, y1 = y + h;
                c.segs.push_back({ SegKind::Line,  {x + rx, y}, {x1 - rx, y}, {}, {} });
                c.segs.push_back({ SegKind::Cubic, {x1 - rx, y}, {x1 - rx + kx, y}, {x1, y + ry - ky}, {x1, y + ry} });
                c.segs.push_back({ SegKind::Line,  {x1, y + ry}, {x1, y1 - ry}, {}, {} });
                c.segs.push_back({ SegKind::Cubic, {x1, y1 - ry}, {x1, y1 - ry + ky}, {x1 - rx + kx, y1}, {x1 - rx, y1} });
                c.segs.push_back({ SegKind::Line,  {x1 - rx, y1}, {x + rx, y1}, {}, {} });
                c.segs.push_back({ SegKind::Cubic, {x + rx, y1}, {x + rx - kx, y1}, {x, y1 - ry + ky}, {x, y1 - ry} });
                c.segs.push_back({ SegKind::Line,  {x, y1 - ry}, {x, y + ry}, {}, {} });
                c.segs.push_back({ SegKind::Cubic, {x, y + ry}, {x, y + ry - ky}, {x + rx - kx, y}, {x + rx, y} });
            }
            out_contours.push_back(std::move(c));
        }
        return true;
    }
    if (node.tag == "circle") {
        float cx = attr_f("cx", 0.0f, vw);
        float cy = attr_f("cy", 0.0f, vh);
        float r  = attr_f("r",  0.0f, (std::min)(vw, vh));
        emit_ellipse_contour(out_contours, cx, cy, r, r);
        return true;
    }
    if (node.tag == "ellipse") {
        float cx = attr_f("cx", 0.0f, vw);
        float cy = attr_f("cy", 0.0f, vh);
        float rx = attr_f("rx", 0.0f, vw);
        float ry = attr_f("ry", 0.0f, vh);
        emit_ellipse_contour(out_contours, cx, cy, rx, ry);
        return true;
    }
    if (node.tag == "line") {
        out_is_line = true;
        float x1 = attr_f("x1", 0.0f, vw);
        float y1 = attr_f("y1", 0.0f, vh);
        float x2 = attr_f("x2", 0.0f, vw);
        float y2 = attr_f("y2", 0.0f, vh);
        PathSubContour c;
        c.closed = false;
        c.segs.push_back({ SegKind::Line, {x1, y1}, {x2, y2}, {}, {} });
        out_contours.push_back(std::move(c));
        return true;
    }
    if (node.tag == "polygon" || node.tag == "polyline") {
        auto pit = attrs.find("points");
        if (pit != attrs.end()) {
            auto nums = parse_number_list(pit->second);
            if (nums.size() >= 4) {
                PathSubContour c;
                c.closed = (node.tag == "polygon");
                size_t cnt = nums.size() / 2;
                for (size_t i = 0; i + 1 < cnt; ++i) {
                    c.segs.push_back({ SegKind::Line, {nums[i * 2], nums[i * 2 + 1]},
                                       {nums[(i + 1) * 2], nums[(i + 1) * 2 + 1]}, {}, {} });
                }
                if (c.closed && cnt >= 3) {
                    c.segs.push_back({ SegKind::Line, {nums[(cnt - 1) * 2], nums[(cnt - 1) * 2 + 1]},
                                       {nums[0], nums[1]}, {}, {} });
                }
                out_contours.push_back(std::move(c));
            }
        }
        return true;
    }
    if (node.tag == "text") {
        float base_x = attr_f("x", 0.0f, vw) + attr_f("dx", 0.0f, vw);
        float base_y = attr_f("y", 0.0f, vh) + attr_f("dy", 0.0f, vh);
        float pen_x  = base_x;
        float pen_y  = base_y;

        auto emit_text_span = [&](const std::string& utf8, const SvgStyleState& sp_st, float sx, float sy) -> float {
            std::string trimmed = utf8;
            // Collapse SVG whitespace runs
            std::string clean;
            clean.reserve(trimmed.size());
            bool prev_ws = false;
            for (char ch : trimmed) {
                if (ch == '\r' || ch == '\n' || ch == '\t' || ch == ' ') {
                    if (!prev_ws) clean.push_back(' ');
                    prev_ws = true;
                } else {
                    clean.push_back(ch);
                    prev_ws = false;
                }
            }
            clean = trim_ascii(clean);
            if (clean.empty()) return 0.0f;

            std::vector<PathSubContour> tc;
            float adv = 0.0f;
            if (extract_svg_text_contours(
                    utf8_to_wide(clean),
                    utf8_to_wide(sp_st.font_family),
                    sp_st.font_size,
                    sp_st.font_weight,
                    sp_st.font_italic,
                    sp_st.text_anchor,
                    tc,
                    &adv)) {
                for (auto& c : tc) {
                    for (auto& s : c.segs) {
                        s.p0.x += sx; s.p0.y += sy;
                        s.p1.x += sx; s.p1.y += sy;
                        if (s.kind == SegKind::Quad || s.kind == SegKind::Cubic) { s.p2.x += sx; s.p2.y += sy; }
                        if (s.kind == SegKind::Cubic) { s.p3.x += sx; s.p3.y += sy; }
                    }
                    out_contours.push_back(std::move(c));
                }
            }
            return adv;
        };

        if (!node.text.empty()) {
            pen_x += emit_text_span(node.text, st, pen_x, pen_y);
        }
        for (const auto& ch : node.children) {
            if (ch.tag != "tspan") continue;
            float tx = pen_x, ty = pen_y;
            auto xit = ch.attrs.find("x"); if (xit != ch.attrs.end()) parse_float_str(xit->second, tx, vw);
            auto yit = ch.attrs.find("y"); if (yit != ch.attrs.end()) parse_float_str(yit->second, ty, vh);
            auto dxit = ch.attrs.find("dx"); if (dxit != ch.attrs.end()) { float dv = 0; if (parse_float_str(dxit->second, dv, vw)) tx += dv; }
            auto dyit = ch.attrs.find("dy"); if (dyit != ch.attrs.end()) { float dv = 0; if (parse_float_str(dyit->second, dv, vh)) ty += dv; }
            float adv = emit_text_span(ch.text, st, tx, ty);
            pen_x = tx + adv;
            pen_y = ty;
        }
        return true;
    }
    return false;
}

void transform_contours_inplace(std::vector<PathSubContour>& contours, const Mat2D& m) {
    for (auto& c : contours) {
        for (auto& s : c.segs) {
            s.p0 = m.apply(s.p0);
            s.p1 = m.apply(s.p1);
            if (s.kind == SegKind::Quad || s.kind == SegKind::Cubic) s.p2 = m.apply(s.p2);
            if (s.kind == SegKind::Cubic) s.p3 = m.apply(s.p3);
        }
    }
}

void collect_clippath_contours(
    const XmlNode&                   node,
    const Mat2D&                     cur_xform,
    const SvgDocContext&             ctx,
    std::vector<PathSubContour>&     out_contours,
    FillRule&                        out_rule,
    std::unordered_set<std::string>& visited_use,
    int                              depth)
{
    if (depth > 24) return;
    auto attrs = resolve_node_attrs(node, ctx.css_rules);
    Mat2D xform = cur_xform;
    auto tr_it = attrs.find("transform");
    if (tr_it != attrs.end() && !tr_it->second.empty()) {
        xform = xform * parse_svg_transform(tr_it->second);
    }
    auto cr = attrs.find("clip-rule");
    if (cr != attrs.end() && to_lower_ascii(cr->second) == "evenodd") {
        out_rule = FillRule::EvenOdd;
    }

    if (node.tag == "use") {
        auto h_it = attrs.find("href");
        if (h_it != attrs.end() && !h_it->second.empty()) {
            std::string ref_id = (h_it->second[0] == '#') ? h_it->second.substr(1) : h_it->second;
            if (!ref_id.empty() && visited_use.find(ref_id) == visited_use.end()) {
                auto target = ctx.id_map.find(ref_id);
                if (target != ctx.id_map.end() && target->second) {
                    float ux = 0.0f, uy = 0.0f;
                    auto xit = attrs.find("x"); if (xit != attrs.end()) parse_float_str(xit->second, ux, ctx.vw);
                    auto yit = attrs.find("y"); if (yit != attrs.end()) parse_float_str(yit->second, uy, ctx.vh);
                    visited_use.insert(ref_id);
                    collect_clippath_contours(*target->second, xform * Mat2D::translate(ux, uy), ctx, out_contours, out_rule, visited_use, depth + 1);
                    visited_use.erase(ref_id);
                }
            }
        }
        return;
    }

    SvgStyleState dummy_st;
    dummy_st = apply_node_style(attrs, dummy_st, ctx);
    std::vector<PathSubContour> local_c;
    bool is_line = false;
    if (build_primitive_contours(node, attrs, dummy_st, ctx.vw, ctx.vh, local_c, is_line)) {
        if (!local_c.empty()) {
            transform_contours_inplace(local_c, xform);
            for (auto& c : local_c) out_contours.push_back(std::move(c));
        }
        return;
    }
    for (const auto& ch : node.children) {
        collect_clippath_contours(ch, xform, ctx, out_contours, out_rule, visited_use, depth + 1);
    }
}

void compute_shapes_bbox(const std::vector<VectorShape>& shapes, size_t start_idx, float& x0, float& y0, float& x1, float& y1) {
    x0 = 1e30f; y0 = 1e30f; x1 = -1e30f; y1 = -1e30f;
    for (size_t i = start_idx; i < shapes.size(); ++i) {
        const auto& sh = shapes[i];
        if (sh.node_kind != ShapeNodeKind::Path) continue;
        for (const auto& c : sh.contours) {
            for (const auto& s : c.segs) {
                auto acc = [&](Vec2 p) {
                    Vec2 q = sh.transform.apply(p);
                    x0 = (std::min)(x0, q.x); y0 = (std::min)(y0, q.y);
                    x1 = (std::max)(x1, q.x); y1 = (std::max)(y1, q.y);
                };
                acc(s.p0); acc(s.p1);
                if (s.kind == SegKind::Quad || s.kind == SegKind::Cubic) acc(s.p2);
                if (s.kind == SegKind::Cubic) acc(s.p3);
            }
        }
    }
}

void walk_svg_node(
    const XmlNode&                     node,
    const Mat2D&                       parent_xform,
    const SvgStyleState&               parent_style,
    const std::vector<ClipContourRef>& parent_clips,
    const SvgDocContext&               ctx,
    VectorScene&                       scene,
    std::unordered_set<std::string>&   visited_use,
    bool                               allow_def_node,
    bool                               ignore_own_mask,
    int                                depth,
    int                                mask_depth)
{
    if (depth > 64) return;
    if (node.tag == "defs" || node.tag == "style" || node.tag == "title" ||
        node.tag == "desc" || node.tag == "metadata" || node.tag == "clippath" ||
        node.tag == "mask" || node.tag == "lineargradient" || node.tag == "radialgradient") {
        return;
    }
    if (node.tag == "symbol" && !allow_def_node) {
        return;
    }

    auto attrs = resolve_node_attrs(node, ctx.css_rules);
    SvgStyleState st = apply_node_style(attrs, parent_style, ctx);
    if (!st.visible || st.opacity <= 1e-4f) return;

    Mat2D xform = parent_xform;
    auto tr_it = attrs.find("transform");
    if (tr_it != attrs.end() && !tr_it->second.empty()) {
        xform = xform * parse_svg_transform(tr_it->second);
    }

    // Handle <mask> reference (wraps this node/group in MaskedGroupBegin -> content -> MaskedGroupMatte -> mask -> MaskedGroupEnd)
    if (!ignore_own_mask && mask_depth < 4) {
        auto mask_it = attrs.find("mask");
        if (mask_it != attrs.end() && !mask_it->second.empty()) {
            std::string mid = extract_url_id(mask_it->second);
            auto found_mask = ctx.mask_map.find(mid);
            if (!mid.empty() && found_mask != ctx.mask_map.end() && found_mask->second &&
                visited_use.find("mask:" + mid) == visited_use.end()) {
                const XmlNode* mnode = found_mask->second;
                auto mattrs = resolve_node_attrs(*mnode, ctx.css_rules);
                MaskMode mmode = MaskMode::Luma;
                auto mt = mattrs.find("mask-type");
                if (mt != mattrs.end() && to_lower_ascii(mt->second) == "alpha") {
                    mmode = MaskMode::Alpha;
                }
                bool content_bbox = false;
                auto mcu = mattrs.find("maskcontentunits");
                if (mcu != mattrs.end() && to_lower_ascii(mcu->second) == "objectboundingbox") {
                    content_bbox = true;
                }

                VectorShape m_begin{};
                m_begin.node_kind = ShapeNodeKind::MaskedGroupBegin;
                m_begin.mask_mode = mmode;
                scene.shapes.push_back(std::move(m_begin));

                const size_t content_start = scene.shapes.size();
                visited_use.insert("mask:" + mid);
                walk_svg_node(node, parent_xform, parent_style, parent_clips, ctx, scene, visited_use, allow_def_node, true, depth + 1, mask_depth + 1);

                VectorShape m_matte{};
                m_matte.node_kind = ShapeNodeKind::MaskedGroupMatte;
                m_matte.mask_mode = mmode;
                scene.shapes.push_back(std::move(m_matte));

                Mat2D mask_xform = xform;
                if (content_bbox) {
                    float bx0, by0, bx1, by1;
                    compute_shapes_bbox(scene.shapes, content_start, bx0, by0, bx1, by1);
                    if (bx1 > bx0 && by1 > by0) {
                        mask_xform = Mat2D::translate(bx0, by0) * Mat2D::scale(bx1 - bx0, by1 - by0);
                    }
                }
                SvgStyleState mask_root_st{};
                mask_root_st.fill.kind  = PaintKind::Solid;
                mask_root_st.fill.solid = ColorRGBA::from_srgb_u8(255, 255, 255, 255);
                mask_root_st.stroke.kind = PaintKind::None;
                mask_root_st = apply_node_style(mattrs, mask_root_st, ctx);
                std::vector<ClipContourRef> no_clips;
                for (const auto& mch : mnode->children) {
                    walk_svg_node(mch, mask_xform, mask_root_st, no_clips, ctx, scene, visited_use, false, false, depth + 1, mask_depth + 1);
                }
                visited_use.erase("mask:" + mid);

                VectorShape m_end{};
                m_end.node_kind = ShapeNodeKind::MaskedGroupEnd;
                m_end.mask_mode = mmode;
                scene.shapes.push_back(std::move(m_end));
                return;
            }
        }
    }

    // Handle clip-path="url(#id)" (hardware 4xMSAA stencil clipping, composable with parent clips!)
    std::vector<ClipContourRef> active_clips = parent_clips;
    auto cp_it = attrs.find("clip-path");
    if (cp_it != attrs.end() && !cp_it->second.empty()) {
        std::string cid = extract_url_id(cp_it->second);
        auto found_cp = ctx.clip_map.find(cid);
        if (!cid.empty() && found_cp != ctx.clip_map.end() && found_cp->second) {
            const XmlNode* cpnode = found_cp->second;
            auto cpattrs = resolve_node_attrs(*cpnode, ctx.css_rules);
            bool is_bbox = false;
            auto cpu = cpattrs.find("clippathunits");
            if (cpu != cpattrs.end() && to_lower_ascii(cpu->second) == "objectboundingbox") {
                is_bbox = true;
            }
            ClipContourRef cref{};
            cref.object_bbox_units = is_bbox;
            cref.transform         = is_bbox ? Mat2D::identity() : xform;
            cref.op                = active_clips.empty() ? ClipCombineOp::Add : ClipCombineOp::Intersect;
            cref.fill_rule         = FillRule::NonZero;
            for (const auto& cpch : cpnode->children) {
                collect_clippath_contours(cpch, Mat2D::identity(), ctx, cref.contours, cref.fill_rule, visited_use, 0);
            }
            if (!cref.contours.empty()) {
                active_clips.push_back(std::move(cref));
            }
        }
    }

    // Handle <use href="#id"> / <use xlink:href="#id">
    if (node.tag == "use") {
        auto h_it = attrs.find("href");
        if (h_it != attrs.end() && !h_it->second.empty()) {
            std::string ref_id = (h_it->second[0] == '#') ? h_it->second.substr(1) : h_it->second;
            if (!ref_id.empty() && visited_use.find(ref_id) == visited_use.end()) {
                auto target = ctx.id_map.find(ref_id);
                if (target != ctx.id_map.end() && target->second) {
                    float ux = 0.0f, uy = 0.0f;
                    auto xit = attrs.find("x"); if (xit != attrs.end()) parse_float_str(xit->second, ux, ctx.vw);
                    auto yit = attrs.find("y"); if (yit != attrs.end()) parse_float_str(yit->second, uy, ctx.vh);
                    Mat2D use_xform = xform * Mat2D::translate(ux, uy);

                    // Support <symbol viewBox="..."> scaling when <use width="..." height="..."> is given
                    if (target->second->tag == "symbol") {
                        auto svb = target->second->attrs.find("viewbox");
                        auto uw  = attrs.find("width");
                        auto uh  = attrs.find("height");
                        if (svb != target->second->attrs.end() && uw != attrs.end() && uh != attrs.end()) {
                            auto nums = parse_number_list(svb->second);
                            float tw = 0.0f, th = 0.0f;
                            if (nums.size() >= 4 && nums[2] > 1e-4f && nums[3] > 1e-4f &&
                                parse_float_str(uw->second, tw, ctx.vw) && parse_float_str(uh->second, th, ctx.vh) &&
                                tw > 0.0f && th > 0.0f) {
                                use_xform = use_xform * Mat2D::scale(tw / nums[2], th / nums[3]) * Mat2D::translate(-nums[0], -nums[1]);
                            }
                        }
                    }

                    visited_use.insert(ref_id);
                    walk_svg_node(*target->second, use_xform, st, active_clips, ctx, scene, visited_use, true, false, depth + 1, mask_depth);
                    visited_use.erase(ref_id);
                }
            }
        }
        return;
    }

    VectorShape sh;
    sh.transform      = xform;
    sh.fill           = st.fill;
    sh.fill_rule      = st.fill_rule;
    sh.fill_opacity   = st.fill_opacity;
    sh.stroke         = st.stroke;
    sh.stroke_width   = st.stroke_width;
    sh.stroke_opacity = st.stroke_opacity;
    sh.line_cap       = st.line_cap;
    sh.line_join      = st.line_join;
    sh.miter_limit    = st.miter_limit;
    sh.dash_array     = st.dash_array;
    sh.dash_offset    = st.dash_offset;
    sh.opacity        = st.opacity;
    sh.clips          = active_clips;

    bool is_line = false;
    bool is_geom = build_primitive_contours(node, attrs, st, ctx.vw, ctx.vh, sh.contours, is_line);
    if (is_line) sh.fill.kind = PaintKind::None;

    if (is_geom) {
        if (!sh.contours.empty()) {
            scene.shapes.push_back(std::move(sh));
        }
        return;
    }

    if (node.tag == "g" || node.tag == "symbol") {
        scene.layer_count++;
    }
    for (const auto& ch : node.children) {
        walk_svg_node(ch, xform, st, active_clips, ctx, scene, visited_use, false, false, depth + 1, mask_depth);
    }
}

const XmlNode* find_svg_root(const XmlNode& node) {
    if (node.tag == "svg") return &node;
    for (const auto& ch : node.children) {
        if (const XmlNode* found = find_svg_root(ch)) return found;
    }
    return nullptr;
}

}

bool parse_svg_text(const std::string& xml_utf8, VectorScene& out_scene) {
    out_scene = VectorScene{};
    if (xml_utf8.empty()) return false;

    XmlParser parser(xml_utf8);
    XmlNode doc;
    if (!parser.parse(doc)) return false;

    const XmlNode* svg = find_svg_root(doc);
    if (!svg) return false;

    float vx = 0.0f, vy = 0.0f, vw = 0.0f, vh = 0.0f;
    auto vb_it = svg->attrs.find("viewbox");
    if (vb_it != svg->attrs.end()) {
        auto nums = parse_number_list(vb_it->second);
        if (nums.size() >= 4 && nums[2] > 0.0f && nums[3] > 0.0f) {
            vx = nums[0]; vy = nums[1]; vw = nums[2]; vh = nums[3];
        }
    }
    if (vw <= 0.0f || vh <= 0.0f) {
        auto wi = svg->attrs.find("width");
        auto hi = svg->attrs.find("height");
        if (wi != svg->attrs.end()) parse_float_str(wi->second, vw, 512.0f);
        if (hi != svg->attrs.end()) parse_float_str(hi->second, vh, 512.0f);
    }
    if (vw <= 0.0f) vw = 512.0f;
    if (vh <= 0.0f) vh = 512.0f;

    out_scene.view_x = vx;
    out_scene.view_y = vy;
    out_scene.view_w = vw;
    out_scene.view_h = vh;
    out_scene.layer_count = 1;

    SvgDocContext ctx{};
    ctx.vw = vw;
    ctx.vh = vh;
    collect_styles_and_ids(*svg, ctx.css_rules, ctx.id_map, ctx.clip_map, ctx.mask_map);
    collect_gradients(*svg, ctx.css_rules, ctx.grads, vw, vh);
    resolve_gradient_hrefs(ctx.grads);

    SvgStyleState root_style;
    root_style.fill.kind    = PaintKind::Solid;
    root_style.fill.solid   = ColorRGBA::from_srgb_u8(0, 0, 0, 255);
    root_style.stroke.kind  = PaintKind::None;
    root_style.stroke_width = 1.0f;

    std::vector<ClipContourRef> no_clips;
    std::unordered_set<std::string> visited_use;
    walk_svg_node(*svg, Mat2D::identity(), root_style, no_clips, ctx, out_scene, visited_use, false, false, 0, 0);

    bool has_path = false;
    for (const auto& s : out_scene.shapes) {
        if (s.node_kind == ShapeNodeKind::Path && !s.contours.empty()) {
            has_path = true;
            break;
        }
    }
    out_scene.valid = has_path;
    return out_scene.valid;
}

bool load_svg_file(const std::wstring& path, VectorScene& out_scene) {
    std::string text;
    if (!read_file_text_w(path, text)) return false;
    return parse_svg_text(text, out_scene);
}

}

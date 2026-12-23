#include "svg_engine.hpp"

#include <cctype>

namespace textvec {

namespace {

struct XmlNode {
    std::string                               tag;
    std::unordered_map<std::string, std::string> attrs;
    std::vector<XmlNode>                      children;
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
    const std::string& m_s;
    size_t             m_n = 0;
    size_t             m_p = 0;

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

    void skip_comment_or_pi() {
        if (starts_with("<!--")) {
            size_t end = m_s.find("-->", m_p + 4);
            m_p = (end == std::string::npos) ? m_n : (end + 3);
        } else if (starts_with("<![CDATA[")) {
            size_t end = m_s.find("]]>", m_p + 9);
            m_p = (end == std::string::npos) ? m_n : (end + 3);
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
        if (depth > 64) return;
        while (m_p < m_n) {
            size_t lt = m_s.find('<', m_p);
            if (lt == std::string::npos) {
                m_p = m_n;
                return;
            }
            m_p = lt;

            if (starts_with("<!--") || starts_with("<?") || starts_with("<!")) {
                skip_comment_or_pi();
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

bool parse_css_color(const std::string& raw, ColorRGBA& out) {
    std::string s = to_lower_ascii(trim_ascii(raw));
    if (s.empty() || s == "none") return false;
    if (s == "transparent") {
        out = { 0, 0, 0, 0 };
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
            for (char& ch : body) if (ch == '/') ch = ',';
            auto nums = parse_number_list(body);
            if (nums.size() >= 3) {
                bool pct = (body.find('%') != std::string::npos);
                float div = pct ? 100.0f : 255.0f;
                float r = clamp_f(nums[0] / div, 0.0f, 1.0f);
                float g = clamp_f(nums[1] / div, 0.0f, 1.0f);
                float b = clamp_f(nums[2] / div, 0.0f, 1.0f);
                float a = (nums.size() >= 4) ? clamp_f(nums[3], 0.0f, 1.0f) : 1.0f;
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
        { "snow", 0xFFFAFA }, { "currentcolor", 0x000000 }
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

void emit_svg_elliptical_arc(
    PathSubContour& c,
    Vec2            p0,
    float           rx,
    float           ry,
    float           x_axis_rot_deg,
    bool            large_arc,
    bool            sweep,
    Vec2            p1)
{
    if (len2_sq(p1 - p0) < 1e-8f) return;
    rx = std::abs(rx);
    ry = std::abs(ry);
    if (rx < 1e-5f || ry < 1e-5f) {
        c.segs.push_back({ SegKind::Line, p0, p1, {}, {} });
        return;
    }

    float phi = x_axis_rot_deg * kDegToRad;
    float cphi = std::cos(phi);
    float sphi = std::sin(phi);

    float dx2 = 0.5f * (p0.x - p1.x);
    float dy2 = 0.5f * (p0.y - p1.y);
    float x1p =  cphi * dx2 + sphi * dy2;
    float y1p = -sphi * dx2 + cphi * dy2;

    float rx2 = rx * rx;
    float ry2 = ry * ry;
    float x1p2 = x1p * x1p;
    float y1p2 = y1p * y1p;
    float lambda = x1p2 / rx2 + y1p2 / ry2;
    if (lambda > 1.0f) {
        float sq = std::sqrt(lambda);
        rx *= sq;
        ry *= sq;
        rx2 = rx * rx;
        ry2 = ry * ry;
    }

    float num = (std::max)(0.0f, rx2 * ry2 - rx2 * y1p2 - ry2 * x1p2);
    float den = (std::max)(rx2 * y1p2 + ry2 * x1p2, 1e-10f);
    float coef = std::sqrt(num / den);
    if (large_arc == sweep) coef = -coef;
    float cxp =  coef * (rx * y1p / ry);
    float cyp = -coef * (ry * x1p / rx);

    float cx = cphi * cxp - sphi * cyp + 0.5f * (p0.x + p1.x);
    float cy = sphi * cxp + cphi * cyp + 0.5f * (p0.y + p1.y);

    auto vec_angle = [](Vec2 u, Vec2 v) -> float {
        float dp = clamp_f(dot2(u, v) / (std::max)(len2(u) * len2(v), 1e-10f), -1.0f, 1.0f);
        float a = std::acos(dp);
        return (cross2(u, v) < 0.0f) ? -a : a;
    };

    Vec2 v1{ (x1p - cxp) / rx, (y1p - cyp) / ry };
    Vec2 v2{ (-x1p - cxp) / rx, (-y1p - cyp) / ry };
    float theta1 = vec_angle({ 1.0f, 0.0f }, v1);
    float dtheta = vec_angle(v1, v2);
    if (!sweep && dtheta > 0.0f) dtheta -= kTwoPi;
    else if (sweep && dtheta < 0.0f) dtheta += kTwoPi;

    int segs = clamp_i(static_cast<int>(std::ceil(std::abs(dtheta) / (kPi * 0.5f))), 1, 16);
    float step = dtheta / static_cast<float>(segs);
    float alpha = (4.0f / 3.0f) * std::tan(step * 0.25f);

    auto arc_pt = [&](float ang) -> Vec2 {
        float ex = rx * std::cos(ang);
        float ey = ry * std::sin(ang);
        return { cx + cphi * ex - sphi * ey, cy + sphi * ex + cphi * ey };
    };
    auto arc_tan = [&](float ang) -> Vec2 {
        float tx = -rx * std::sin(ang);
        float ty =  ry * std::cos(ang);
        return { cphi * tx - sphi * ty, sphi * tx + cphi * ty };
    };

    Vec2 cur = p0;
    for (int i = 0; i < segs; ++i) {
        float a0 = theta1 + static_cast<float>(i) * step;
        float a1 = a0 + step;
        Vec2 end_pt = (i + 1 == segs) ? p1 : arc_pt(a1);
        Vec2 c1 = cur + arc_tan(a0) * alpha;
        Vec2 c2 = end_pt - arc_tan(a1) * alpha;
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
                cmd = 0; // Prevent infinite loop if stray numbers follow Z/z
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
    const std::string& m_s;
    size_t             m_n = 0;
    size_t             m_p = 0;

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
};

struct SvgGradEntry {
    PaintDef    def;
    std::string href;
};

std::unordered_map<std::string, std::string> merge_style_attrs(const XmlNode& node) {
    std::unordered_map<std::string, std::string> merged = node.attrs;
    auto it = node.attrs.find("style");
    if (it != node.attrs.end()) {
        const std::string& st = it->second;
        size_t p = 0;
        while (p < st.size()) {
            size_t semi = st.find(';', p);
            if (semi == std::string::npos) semi = st.size();
            size_t colon = st.find(':', p);
            if (colon != std::string::npos && colon < semi) {
                std::string k = to_lower_ascii(trim_ascii(st.substr(p, colon - p)));
                std::string v = trim_ascii(st.substr(colon + 1, semi - colon - 1));
                if (!k.empty()) merged[k] = std::move(v);
            }
            p = semi + 1;
        }
    }
    return merged;
}

void collect_gradients(const XmlNode& node, std::unordered_map<std::string, SvgGradEntry>& grads, float vw, float vh) {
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
                auto ma = merge_style_attrs(ch);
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
        collect_gradients(ch, grads, vw, vh);
    }
}

void resolve_gradient_hrefs(std::unordered_map<std::string, SvgGradEntry>& grads) {
    for (auto& kv : grads) {
        if (kv.second.def.stops.empty() && !kv.second.href.empty()) {
            auto it = grads.find(kv.second.href);
            if (it != grads.end() && !it->second.def.stops.empty()) {
                kv.second.def.stops = it->second.def.stops;
            }
        }
        std::sort(kv.second.def.stops.begin(), kv.second.def.stops.end(),
                  [](const GradientStop& a, const GradientStop& b) { return a.offset < b.offset; });
    }
}

bool parse_paint_attr(const std::string& val, const std::unordered_map<std::string, SvgGradEntry>& grads, PaintDef& out) {
    std::string s = trim_ascii(val);
    std::string lo = to_lower_ascii(s);
    if (lo == "none") {
        out = PaintDef{};
        out.kind = PaintKind::None;
        return true;
    }
    if (lo.rfind("url(", 0) == 0) {
        size_t hash = s.find('#');
        size_t rp   = s.rfind(')');
        if (hash != std::string::npos && rp != std::string::npos && rp > hash + 1) {
            std::string id = trim_ascii(s.substr(hash + 1, rp - hash - 1));
            while (!id.empty() && (id.back() == '\'' || id.back() == '"')) id.pop_back();
            auto it = grads.find(id);
            if (it != grads.end()) {
                out = it->second.def;
                return true;
            }
        }
        return false;
    }
    ColorRGBA col{};
    if (parse_css_color(s, col)) {
        out = PaintDef{};
        out.kind  = PaintKind::Solid;
        out.solid = col;
        return true;
    }
    return false;
}

SvgStyleState apply_node_style(
    const XmlNode&                                    node,
    const SvgStyleState&                              parent,
    const std::unordered_map<std::string, SvgGradEntry>& grads,
    float                                             vw)
{
    SvgStyleState st = parent;
    auto attrs = merge_style_attrs(node);

    auto disp = attrs.find("display");
    if (disp != attrs.end() && to_lower_ascii(disp->second) == "none") st.visible = false;
    auto vis = attrs.find("visibility");
    if (vis != attrs.end() && to_lower_ascii(vis->second) == "hidden") st.visible = false;

    auto op = attrs.find("opacity");
    if (op != attrs.end()) {
        float v = 1.0f;
        if (parse_float_str(op->second, v, 1.0f)) st.opacity *= clamp_f(v, 0.0f, 1.0f);
    }
    auto fill = attrs.find("fill");
    if (fill != attrs.end()) parse_paint_attr(fill->second, grads, st.fill);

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
    if (stroke != attrs.end()) parse_paint_attr(stroke->second, grads, st.stroke);

    auto so = attrs.find("stroke-opacity");
    if (so != attrs.end()) {
        float v = 1.0f;
        if (parse_float_str(so->second, v, 1.0f)) st.stroke_opacity = clamp_f(v, 0.0f, 1.0f);
    }
    auto sw = attrs.find("stroke-width");
    if (sw != attrs.end()) {
        float v = 1.0f;
        if (parse_float_str(sw->second, v, vw)) st.stroke_width = (std::max)(v, 0.0f);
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
        if (parse_float_str(dof->second, v, vw)) st.dash_offset = v;
    }
    return st;
}

void emit_ellipse_contour(VectorShape& sh, float cx, float cy, float rx, float ry) {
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
    sh.contours.push_back(std::move(c));
}

void walk_svg_node(
    const XmlNode&                                    node,
    const Mat2D&                                      parent_xform,
    const SvgStyleState&                              parent_style,
    const std::unordered_map<std::string, SvgGradEntry>& grads,
    VectorScene&                                      scene,
    int                                               depth)
{
    if (depth > 64) return;
    if (node.tag == "defs" || node.tag == "style" || node.tag == "title" ||
        node.tag == "desc" || node.tag == "metadata" || node.tag == "clippath" ||
        node.tag == "mask" || node.tag == "lineargradient" || node.tag == "radialgradient") {
        return;
    }

    SvgStyleState st = apply_node_style(node, parent_style, grads, scene.view_w);
    if (!st.visible || st.opacity <= 1e-4f) return;

    Mat2D xform = parent_xform;
    auto tr_it = node.attrs.find("transform");
    if (tr_it != node.attrs.end() && !tr_it->second.empty()) {
        xform = xform * parse_svg_transform(tr_it->second);
    }

    auto attr_f = [&](const char* k, float def, float ref) -> float {
        auto it = node.attrs.find(k);
        if (it == node.attrs.end()) return def;
        float v = def;
        parse_float_str(it->second, v, ref);
        return v;
    };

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

    bool is_geom = false;
    if (node.tag == "path") {
        is_geom = true;
        auto dit = node.attrs.find("d");
        if (dit != node.attrs.end()) {
            SvgPathParser pp(dit->second);
            pp.parse(sh.contours);
        }
    } else if (node.tag == "rect") {
        is_geom = true;
        float x = attr_f("x", 0.0f, scene.view_w);
        float y = attr_f("y", 0.0f, scene.view_h);
        float w = attr_f("width", 0.0f, scene.view_w);
        float h = attr_f("height", 0.0f, scene.view_h);
        if (w > 1e-4f && h > 1e-4f) {
            float rx = attr_f("rx", -1.0f, scene.view_w);
            float ry = attr_f("ry", -1.0f, scene.view_h);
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
            sh.contours.push_back(std::move(c));
        }
    } else if (node.tag == "circle") {
        is_geom = true;
        float cx = attr_f("cx", 0.0f, scene.view_w);
        float cy = attr_f("cy", 0.0f, scene.view_h);
        float r  = attr_f("r",  0.0f, (std::min)(scene.view_w, scene.view_h));
        emit_ellipse_contour(sh, cx, cy, r, r);
    } else if (node.tag == "ellipse") {
        is_geom = true;
        float cx = attr_f("cx", 0.0f, scene.view_w);
        float cy = attr_f("cy", 0.0f, scene.view_h);
        float rx = attr_f("rx", 0.0f, scene.view_w);
        float ry = attr_f("ry", 0.0f, scene.view_h);
        emit_ellipse_contour(sh, cx, cy, rx, ry);
    } else if (node.tag == "line") {
        is_geom = true;
        float x1 = attr_f("x1", 0.0f, scene.view_w);
        float y1 = attr_f("y1", 0.0f, scene.view_h);
        float x2 = attr_f("x2", 0.0f, scene.view_w);
        float y2 = attr_f("y2", 0.0f, scene.view_h);
        PathSubContour c;
        c.closed = false;
        c.segs.push_back({ SegKind::Line, {x1, y1}, {x2, y2}, {}, {} });
        sh.contours.push_back(std::move(c));
        sh.fill.kind = PaintKind::None;
    } else if (node.tag == "polygon" || node.tag == "polyline") {
        is_geom = true;
        auto pit = node.attrs.find("points");
        if (pit != node.attrs.end()) {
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
                sh.contours.push_back(std::move(c));
            }
        }
    }

    if (is_geom && !sh.contours.empty()) {
        scene.shapes.push_back(std::move(sh));
        return;
    }

    if (node.tag == "g") {
        scene.layer_count++;
    }
    for (const auto& ch : node.children) {
        walk_svg_node(ch, xform, st, grads, scene, depth + 1);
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

    std::unordered_map<std::string, SvgGradEntry> grads;
    collect_gradients(*svg, grads, vw, vh);
    resolve_gradient_hrefs(grads);

    SvgStyleState root_style;
    root_style.fill.kind  = PaintKind::Solid;
    root_style.fill.solid = ColorRGBA::from_srgb_u8(0, 0, 0, 255);
    root_style.stroke.kind = PaintKind::None;
    root_style.stroke_width = 1.0f;

    walk_svg_node(*svg, Mat2D::identity(), root_style, grads, out_scene, 0);
    out_scene.valid = !out_scene.shapes.empty();
    return out_scene.valid;
}

bool load_svg_file(const std::wstring& path, VectorScene& out_scene) {
    std::string text;
    if (!read_file_text_w(path, text)) return false;
    return parse_svg_text(text, out_scene);
}

}

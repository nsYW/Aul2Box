#include "grade_state.hpp"

#include <sstream>

namespace scio {

namespace {

constexpr float kPi = 3.14159265358979323846f;

struct ScopedFile {
    FILE* fp = nullptr;
    ScopedFile() = default;
    explicit ScopedFile(FILE* f) noexcept : fp(f) {}
    ~ScopedFile() { close(); }
    ScopedFile(const ScopedFile&) = delete;
    ScopedFile& operator=(const ScopedFile&) = delete;
    void close() noexcept {
        if (fp) {
            std::fclose(fp);
            fp = nullptr;
        }
    }
};

void clamp_disk(float& dx, float& dy) noexcept {
    if (!std::isfinite(dx)) dx = 0.0f;
    if (!std::isfinite(dy)) dy = 0.0f;
    const float r2 = dx * dx + dy * dy;
    if (r2 > 1.0f) {
        const float inv = 1.0f / std::sqrt(r2);
        dx *= inv;
        dy *= inv;
    }
}

void sanitize_curve(std::vector<CurvePoint>& pts) {
    if (pts.size() < 2) {
        pts = { { 0.0f, 0.0f }, { 1.0f, 1.0f } };
        return;
    }
    for (auto& p : pts) {
        p.x = clamp_f(p.x, 0.0f, 1.0f);
        p.y = clamp_f(p.y, 0.0f, 1.0f);
    }
    std::sort(pts.begin(), pts.end(), [](const CurvePoint& a, const CurvePoint& b) {
        return a.x < b.x;
    });
    if (pts.size() > static_cast<size_t>(kMaxCurvePoints)) {
        pts.resize(static_cast<size_t>(kMaxCurvePoints));
    }
    // Enforce endpoints at x=0 and x=1, and strictly increasing X
    pts.front().x = 0.0f;
    pts.back().x  = 1.0f;
    for (size_t i = 1; i + 1 < pts.size(); ++i) {
        const float lo = pts[i - 1].x + 0.005f;
        const float hi = 1.0f - 0.005f * static_cast<float>(pts.size() - 1 - i);
        pts[i].x = std::clamp(pts[i].x, lo, (std::max)(lo, hi));
    }
}

bool is_identity_curve(const std::vector<CurvePoint>& pts) noexcept {
    if (pts.size() != 2) return false;
    return std::abs(pts[0].x) < 1e-4f && std::abs(pts[0].y) < 1e-4f &&
           std::abs(pts[1].x - 1.0f) < 1e-4f && std::abs(pts[1].y - 1.0f) < 1e-4f;
}

bool parse_curve_str(const std::string& val, std::vector<CurvePoint>& out) {
    std::vector<CurvePoint> parsed;
    size_t pos = 0;
    while (pos < val.size()) {
        size_t comma = val.find(',', pos);
        std::string tok = (comma == std::string::npos) ? val.substr(pos) : val.substr(pos, comma - pos);
        size_t colon = tok.find(':');
        if (colon != std::string::npos) {
            const std::string sx = tok.substr(0, colon);
            const std::string sy = tok.substr(colon + 1);
            char* ex = nullptr;
            char* ey = nullptr;
            float x = std::strtof(sx.c_str(), &ex);
            float y = std::strtof(sy.c_str(), &ey);
            if (ex != sx.c_str() && ey != sy.c_str() && std::isfinite(x) && std::isfinite(y)) {
                parsed.push_back({ std::clamp(x, 0.0f, 1.0f), std::clamp(y, 0.0f, 1.0f) });
            }
        }
        if (comma == std::string::npos) break;
        pos = comma + 1;
    }
    if (parsed.size() >= 2) {
        sanitize_curve(parsed);
        out = std::move(parsed);
        return true;
    }
    return false;
}

bool parse_floats_csv(const std::string& val, float* dst, int expected) {
    int count = 0;
    size_t pos = 0;
    while (pos < val.size() && count < expected) {
        size_t comma = val.find(',', pos);
        std::string tok = (comma == std::string::npos) ? val.substr(pos) : val.substr(pos, comma - pos);
        char* endp = nullptr;
        float v = std::strtof(tok.c_str(), &endp);
        if (endp == tok.c_str() || !std::isfinite(v)) return false;
        dst[count++] = v;
        if (comma == std::string::npos) break;
        pos = comma + 1;
    }
    return count == expected;
}

std::string format_curve_str(const std::vector<CurvePoint>& pts) {
    std::string s;
    char buf[48];
    for (size_t i = 0; i < pts.size(); ++i) {
        if (i > 0) s.push_back(',');
        std::snprintf(buf, sizeof(buf), "%.4f:%.4f",
                      static_cast<double>(pts[i].x), static_cast<double>(pts[i].y));
        s += buf;
    }
    return s;
}

} // namespace

GradeSlotData::GradeSlotData() {
    reset_all();
}

void GradeSlotData::reset_all() {
    for (int ch = 0; ch < kGradeChCount; ++ch) {
        reset_channel(ch);
    }
    lift       = WheelState{};
    gamma      = WheelState{};
    gain       = WheelState{};
    contrast   = 0.0f;
    saturation = 0.0f;
    temp       = 0.0f;
    tint       = 0.0f;
}

void GradeSlotData::reset_channel(int ch) {
    if (ch < 0 || ch >= kGradeChCount) return;
    curves[static_cast<size_t>(ch)] = { { 0.0f, 0.0f }, { 1.0f, 1.0f } };
}

void hsv_to_rgb_f(float h, float s, float v, float& r, float& g, float& b) noexcept {
    if (!std::isfinite(h)) h = 0.0f;
    h = h - std::floor(h);
    s = clamp_f(s, 0.0f, 1.0f);
    v = clamp_f(v, 0.0f, 1.0f);
    const float h6 = h * 6.0f;
    const int   sector = ((static_cast<int>(std::floor(h6)) % 6) + 6) % 6;
    const float f = h6 - std::floor(h6);
    const float p = v * (1.0f - s);
    const float q = v * (1.0f - s * f);
    const float t = v * (1.0f - s * (1.0f - f));
    switch (sector) {
        case 0: r = v; g = t; b = p; break;
        case 1: r = q; g = v; b = p; break;
        case 2: r = p; g = v; b = t; break;
        case 3: r = p; g = q; b = v; break;
        case 4: r = t; g = p; b = v; break;
        default: r = v; g = p; b = q; break;
    }
}

void wheel_xy_to_rgb_tint(float dx, float dy, float out_rgb[3]) noexcept {
    clamp_disk(dx, dy);
    const float rad = std::min(1.0f, std::sqrt(dx * dx + dy * dy));
    if (rad < 1e-5f) {
        out_rgb[0] = 0.0f;
        out_rgb[1] = 0.0f;
        out_rgb[2] = 0.0f;
        return;
    }
    const float angle = std::atan2(-dy, dx);
    float hue = angle / (2.0f * kPi);
    if (hue < 0.0f) hue += 1.0f;
    float r = 0.0f, g = 0.0f, b = 0.0f;
    hsv_to_rgb_f(hue, 1.0f, 1.0f, r, g, b);
    const float mean = (r + g + b) * (1.0f / 3.0f);
    out_rgb[0] = (r - mean) * rad;
    out_rgb[1] = (g - mean) * rad;
    out_rgb[2] = (b - mean) * rad;
}

void bake_monotone_curve_256(const std::vector<CurvePoint>& pts, std::array<float, 256>& out_lut) noexcept {
    const size_t n = pts.size();
    if (n < 2) {
        for (size_t i = 0; i < 256; ++i) {
            out_lut[i] = static_cast<float>(i) / 255.0f;
        }
        return;
    }

    float h[kMaxCurvePoints]{};
    float d[kMaxCurvePoints]{};
    float m[kMaxCurvePoints]{};
    const size_t count = (std::min)(n, static_cast<size_t>(kMaxCurvePoints));

    for (size_t k = 0; k + 1 < count; ++k) {
        h[k] = (std::max)(pts[k + 1].x - pts[k].x, 1e-5f);
        d[k] = (pts[k + 1].y - pts[k].y) / h[k];
    }

    m[0] = d[0];
    m[count - 1] = d[count - 2];

    for (size_t k = 1; k + 1 < count; ++k) {
        if (d[k - 1] * d[k] <= 0.0f) {
            m[k] = 0.0f;
        } else {
            // Fritsch-Butland weighted harmonic mean for non-uniform knots
            const float w1 = 2.0f * h[k] + h[k - 1];
            const float w2 = h[k] + 2.0f * h[k - 1];
            m[k] = (w1 + w2) / (w1 / d[k - 1] + w2 / d[k]);
        }
    }

    // Fritsch-Carlson overshoot prevention (strict monotonicity)
    for (size_t k = 0; k + 1 < count; ++k) {
        if (std::abs(d[k]) < 1e-7f) {
            m[k]     = 0.0f;
            m[k + 1] = 0.0f;
        } else {
            const float alpha = m[k] / d[k];
            const float beta  = m[k + 1] / d[k];
            const float s2    = alpha * alpha + beta * beta;
            if (s2 > 9.0f) {
                const float tau = 3.0f / std::sqrt(s2);
                m[k]     = tau * alpha * d[k];
                m[k + 1] = tau * beta  * d[k];
            }
        }
    }

    size_t seg = 0;
    for (size_t i = 0; i < 256; ++i) {
        const float x = static_cast<float>(i) / 255.0f;
        if (x <= pts[0].x) {
            out_lut[i] = std::clamp(pts[0].y, 0.0f, 1.0f);
            continue;
        }
        if (x >= pts[count - 1].x) {
            out_lut[i] = std::clamp(pts[count - 1].y, 0.0f, 1.0f);
            continue;
        }
        while (seg + 2 < count && x > pts[seg + 1].x) {
            ++seg;
        }
        const float t  = std::clamp((x - pts[seg].x) / h[seg], 0.0f, 1.0f);
        const float t2 = t * t;
        const float t3 = t2 * t;
        const float h00 =  2.0f * t3 - 3.0f * t2 + 1.0f;
        const float h10 =         t3 - 2.0f * t2 + t;
        const float h01 = -2.0f * t3 + 3.0f * t2;
        const float h11 =         t3 -        t2;
        const float y = h00 * pts[seg].y + h10 * h[seg] * m[seg]
                      + h01 * pts[seg + 1].y + h11 * h[seg] * m[seg + 1];
        out_lut[i] = std::clamp(std::isfinite(y) ? y : x, 0.0f, 1.0f);
    }
}

float eval_lut256_linear(const std::array<float, 256>& lut, float x) noexcept {
    const float fx = clamp_f(x, 0.0f, 1.0f) * 255.0f;
    const size_t i0 = (std::min)(static_cast<size_t>(fx), static_cast<size_t>(254));
    const float frac = fx - static_cast<float>(i0);
    return clamp_f(lut[i0] + (lut[i0 + 1] - lut[i0]) * frac, 0.0f, 1.0f);
}

void evaluate_grade_rgb(const BakedGradeSlot& baked, float r, float g, float b,
                        float& out_r, float& out_g, float& out_b) noexcept {
    float c[3] = {
        clamp_f(r, 0.0f, 1.0f),
        clamp_f(g, 0.0f, 1.0f),
        clamp_f(b, 0.0f, 1.0f)
    };

    // 1. White balance (Temp / Tint) with luma preservation
    if (std::abs(baked.temp) > 1e-5f || std::abs(baked.tint) > 1e-5f) {
        float wb[3] = {
            (std::max)(1.0f + baked.temp * 0.24f, 0.10f),
            (std::max)(1.0f + baked.tint * 0.18f, 0.10f),
            (std::max)(1.0f - baked.temp * 0.24f, 0.10f)
        };
        const float wb_lum = (std::max)(0.2126f * wb[0] + 0.7152f * wb[1] + 0.0722f * wb[2], 0.10f);
        for (int i = 0; i < 3; ++i) {
            c[i] = std::clamp(c[i] * (wb[i] / wb_lum), 0.0f, 1.0f);
        }
    }

    // 2. 3-Way Lift / Gamma / Gain
    for (int i = 0; i < 3; ++i) {
        const float lift_off = baked.lift_rgb[i] * 0.35f + baked.lift_y * 0.25f;
        const float gain_mul = (std::max)(1.0f + baked.gain_rgb[i] * 0.65f + baked.gain_y * 0.50f, 0.05f);
        const float gam_pow  = std::clamp(std::exp2(-(baked.gamma_rgb[i] * 0.75f + baked.gamma_y * 0.65f)), 0.25f, 4.0f);

        float v = c[i] + lift_off * (1.0f - c[i]);
        v = clamp_f(v * gain_mul, 0.0f, 1.0f);
        v = (v > 0.0f) ? std::pow((std::max)(v, 1e-7f), gam_pow) : 0.0f;
        c[i] = clamp_f(v, 0.0f, 1.0f);
    }

    // 3. Contrast (pivot 0.5)
    if (std::abs(baked.contrast) > 1e-5f) {
        const float con_scale = std::exp2(baked.contrast * 1.15f);
        for (int i = 0; i < 3; ++i) {
            c[i] = std::clamp((c[i] - 0.5f) * con_scale + 0.5f, 0.0f, 1.0f);
        }
    }

    // 4. Saturation (Rec.709 luma)
    if (std::abs(baked.saturation) > 1e-5f) {
        const float sat_mul = (std::max)(0.0f, 1.0f + baked.saturation);
        const float lum = 0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2];
        for (int i = 0; i < 3; ++i) {
            c[i] = std::clamp(lum + (c[i] - lum) * sat_mul, 0.0f, 1.0f);
        }
    }

    // 5. Tone Curves (256-entry Master-composed R/G/B LUTs)
    out_r = eval_lut256_linear(baked.lut_r, c[0]);
    out_g = eval_lut256_linear(baked.lut_g, c[1]);
    out_b = eval_lut256_linear(baked.lut_b, c[2]);
}

GradeStateStore::GradeStateStore() {
    for (int i = 0; i < kGradeSlotCount; ++i) {
        m_versions[static_cast<size_t>(i)].store(1ULL, std::memory_order_relaxed);
        bake_slot(m_slots[static_cast<size_t>(i)], 1ULL, m_baked[static_cast<size_t>(i)]);
    }
}

void GradeStateStore::sanitize_slot(GradeSlotData& d) {
    for (int ch = 0; ch < kGradeChCount; ++ch) {
        sanitize_curve(d.curves[static_cast<size_t>(ch)]);
    }
    clamp_disk(d.lift.dx, d.lift.dy);
    clamp_disk(d.gamma.dx, d.gamma.dy);
    clamp_disk(d.gain.dx, d.gain.dy);
    d.lift.luma  = clamp_f(d.lift.luma,  -1.0f, 1.0f);
    d.gamma.luma = clamp_f(d.gamma.luma, -1.0f, 1.0f);
    d.gain.luma  = clamp_f(d.gain.luma,  -1.0f, 1.0f);
    d.contrast   = clamp_f(d.contrast,   -1.0f, 1.0f);
    d.saturation = clamp_f(d.saturation, -1.0f, 1.0f);
    d.temp       = clamp_f(d.temp,       -1.0f, 1.0f);
    d.tint       = clamp_f(d.tint,       -1.0f, 1.0f);
}

void GradeStateStore::bake_slot(const GradeSlotData& src, uint64_t ver, BakedGradeSlot& dst) {
    dst.version = ver;

    std::array<float, 256> raw_r{}, raw_g{}, raw_b{};
    bake_monotone_curve_256(src.curves[kGradeChMaster], dst.lut_master);
    bake_monotone_curve_256(src.curves[kGradeChR],      raw_r);
    bake_monotone_curve_256(src.curves[kGradeChG],      raw_g);
    bake_monotone_curve_256(src.curves[kGradeChB],      raw_b);

    // Compose: per-channel(Master(x))
    for (size_t i = 0; i < 256; ++i) {
        const float m = dst.lut_master[i];
        dst.lut_r[i] = eval_lut256_linear(raw_r, m);
        dst.lut_g[i] = eval_lut256_linear(raw_g, m);
        dst.lut_b[i] = eval_lut256_linear(raw_b, m);
    }

    for (int k = 0; k < 9; ++k) {
        const float x = static_cast<float>(k) / 8.0f;
        dst.key_master[static_cast<size_t>(k)] = eval_lut256_linear(dst.lut_master, x);
        dst.key_r[static_cast<size_t>(k)]      = eval_lut256_linear(dst.lut_r, x);
        dst.key_g[static_cast<size_t>(k)]      = eval_lut256_linear(dst.lut_g, x);
        dst.key_b[static_cast<size_t>(k)]      = eval_lut256_linear(dst.lut_b, x);
    }

    wheel_xy_to_rgb_tint(src.lift.dx,  src.lift.dy,  dst.lift_rgb);
    wheel_xy_to_rgb_tint(src.gamma.dx, src.gamma.dy, dst.gamma_rgb);
    wheel_xy_to_rgb_tint(src.gain.dx,  src.gain.dy,  dst.gain_rgb);
    dst.lift_y     = src.lift.luma;
    dst.gamma_y    = src.gamma.luma;
    dst.gain_y     = src.gain.luma;
    dst.contrast   = src.contrast;
    dst.saturation = src.saturation;
    dst.temp       = src.temp;
    dst.tint       = src.tint;

    const bool curves_id = is_identity_curve(src.curves[0]) &&
                           is_identity_curve(src.curves[1]) &&
                           is_identity_curve(src.curves[2]) &&
                           is_identity_curve(src.curves[3]);
    const bool wheels_id = std::abs(src.lift.dx) < 1e-4f && std::abs(src.lift.dy) < 1e-4f && std::abs(src.lift.luma) < 1e-4f &&
                           std::abs(src.gamma.dx) < 1e-4f && std::abs(src.gamma.dy) < 1e-4f && std::abs(src.gamma.luma) < 1e-4f &&
                           std::abs(src.gain.dx) < 1e-4f && std::abs(src.gain.dy) < 1e-4f && std::abs(src.gain.luma) < 1e-4f &&
                           std::abs(src.contrast) < 1e-4f && std::abs(src.saturation) < 1e-4f &&
                           std::abs(src.temp) < 1e-4f && std::abs(src.tint) < 1e-4f;
    dst.active = !(curves_id && wheels_id);
}

GradeSlotData GradeStateStore::get_slot_data(int slot_idx) const {
    const int s = clamp_i(slot_idx, 0, kGradeSlotCount - 1);
    std::lock_guard<std::mutex> lk(m_mtx);
    return m_slots[static_cast<size_t>(s)];
}

BakedGradeSlot GradeStateStore::get_baked(int slot_idx) const {
    const int s = clamp_i(slot_idx, 0, kGradeSlotCount - 1);
    std::lock_guard<std::mutex> lk(m_mtx);
    return m_baked[static_cast<size_t>(s)];
}

uint64_t GradeStateStore::get_version(int slot_idx) const noexcept {
    const int s = clamp_i(slot_idx, 0, kGradeSlotCount - 1);
    return m_versions[static_cast<size_t>(s)].load(std::memory_order_acquire);
}

void GradeStateStore::set_slot_data(int slot_idx, const GradeSlotData& data, bool mark_dirty) {
    const int s = clamp_i(slot_idx, 0, kGradeSlotCount - 1);
    GradeSlotData clean = data;
    sanitize_slot(clean);

    std::lock_guard<std::mutex> lk(m_mtx);
    const uint64_t new_ver = m_versions[static_cast<size_t>(s)].load(std::memory_order_relaxed) + 1ULL;
    m_slots[static_cast<size_t>(s)] = std::move(clean);
    bake_slot(m_slots[static_cast<size_t>(s)], new_ver, m_baked[static_cast<size_t>(s)]);
    m_versions[static_cast<size_t>(s)].store(new_ver, std::memory_order_release);
    if (mark_dirty) {
        m_dirty.store(true, std::memory_order_release);
    }
}

void GradeStateStore::reset_slot(int slot_idx) {
    GradeSlotData clean;
    clean.reset_all();
    set_slot_data(slot_idx, clean, true);
}

void GradeStateStore::reset_slot_channel(int slot_idx, int ch) {
    const int s = clamp_i(slot_idx, 0, kGradeSlotCount - 1);
    std::lock_guard<std::mutex> lk(m_mtx);
    m_slots[static_cast<size_t>(s)].reset_channel(ch);
    const uint64_t new_ver = m_versions[static_cast<size_t>(s)].load(std::memory_order_relaxed) + 1ULL;
    bake_slot(m_slots[static_cast<size_t>(s)], new_ver, m_baked[static_cast<size_t>(s)]);
    m_versions[static_cast<size_t>(s)].store(new_ver, std::memory_order_release);
    m_dirty.store(true, std::memory_order_release);
}

void GradeStateStore::set_wheel_and_sliders(
    int slot_idx,
    const WheelState& lift,
    const WheelState& gamma,
    const WheelState& gain,
    float contrast, float saturation, float temp, float tint) {
    const int s = clamp_i(slot_idx, 0, kGradeSlotCount - 1);
    std::lock_guard<std::mutex> lk(m_mtx);
    GradeSlotData& d = m_slots[static_cast<size_t>(s)];
    d.lift       = lift;
    d.gamma      = gamma;
    d.gain       = gain;
    d.contrast   = contrast;
    d.saturation = saturation;
    d.temp       = temp;
    d.tint       = tint;
    sanitize_slot(d);
    const uint64_t new_ver = m_versions[static_cast<size_t>(s)].load(std::memory_order_relaxed) + 1ULL;
    bake_slot(d, new_ver, m_baked[static_cast<size_t>(s)]);
    m_versions[static_cast<size_t>(s)].store(new_ver, std::memory_order_release);
    m_dirty.store(true, std::memory_order_release);
}

void GradeStateStore::set_active_ui_slot(int slot_idx) noexcept {
    m_active_ui_slot.store(clamp_i(slot_idx, 0, kGradeSlotCount - 1), std::memory_order_relaxed);
}

bool GradeStateStore::fill_lut_rgba8(int slot_idx, uint8_t* dst, int width, int height) const noexcept {
    if (!dst || width < 256 || height < 1) return false;
    const BakedGradeSlot b = get_baked(slot_idx);
    auto to_u8 = [](float v) -> uint8_t {
        return static_cast<uint8_t>(std::clamp(std::lround(static_cast<double>(clamp_f(v, 0.0f, 1.0f)) * 255.0), 0L, 255L));
    };
    for (int i = 0; i < 256; ++i) {
        const size_t idx = static_cast<size_t>(i);
        dst[i * 4 + 0] = to_u8(b.lut_r[idx]);
        dst[i * 4 + 1] = to_u8(b.lut_g[idx]);
        dst[i * 4 + 2] = to_u8(b.lut_b[idx]);
        dst[i * 4 + 3] = 255u;
    }
    return true;
}

bool GradeStateStore::export_baked_cube_lut(const BakedGradeSlot& baked, LPCWSTR title_tag, LPCWSTR path, int size_3d) {
    if (!path || path[0] == L'\0') return false;
    const int n = clamp_i(size_3d, 2, 65);

    std::string tag_u8 = (title_tag && title_tag[0] != L'\0') ? wide_to_utf8(title_tag) : std::string("Grade");
    for (char& ch : tag_u8) {
        if (ch == '"' || ch == '\r' || ch == '\n') ch = ' ';
    }

    FILE* raw_fp = nullptr;
    if (_wfopen_s(&raw_fp, path, L"wb") != 0 || !raw_fp) {
        return false;
    }
    ScopedFile file(raw_fp);

    std::fprintf(file.fp, "# Exported by Aul2Box ColorIO Grading Panel\n");
    std::fprintf(file.fp, "TITLE \"Aul2Box %s\"\n", tag_u8.c_str());
    std::fprintf(file.fp, "DOMAIN_MIN 0.0 0.0 0.0\n");
    std::fprintf(file.fp, "DOMAIN_MAX 1.0 1.0 1.0\n");
    std::fprintf(file.fp, "LUT_3D_SIZE %d\n", n);

    const float inv = 1.0f / static_cast<float>(n - 1);
    for (int bi = 0; bi < n; ++bi) {
        const float bf = static_cast<float>(bi) * inv;
        for (int gi = 0; gi < n; ++gi) {
            const float gf = static_cast<float>(gi) * inv;
            for (int ri = 0; ri < n; ++ri) {
                const float rf = static_cast<float>(ri) * inv;
                float or_f = 0.0f, og_f = 0.0f, ob_f = 0.0f;
                evaluate_grade_rgb(baked, rf, gf, bf, or_f, og_f, ob_f);
                std::fprintf(file.fp, "%.6f %.6f %.6f\n",
                             static_cast<double>(or_f),
                             static_cast<double>(og_f),
                             static_cast<double>(ob_f));
            }
        }
    }

    const bool ok = (std::ferror(file.fp) == 0);
    file.close();
    return ok;
}

bool GradeStateStore::export_cube_lut(int slot_idx, LPCWSTR path, int size_3d) const {
    if (!path || path[0] == L'\0') return false;
    const int s = clamp_i(slot_idx, 0, kGradeSlotCount - 1);
    const BakedGradeSlot baked = get_baked(s);
    wchar_t tag[32];
    std::swprintf(tag, 32, L"Grade Slot %d", s + 1);
    return export_baked_cube_lut(baked, tag, path, size_3d);
}

uint64_t generate_grade_instance_uid() noexcept {
    static std::atomic<uint32_t> s_seq{ 1u };
    const uint64_t t = GetTickCount64() & 0xFFFFFFFFULL;
    const uint64_t n = static_cast<uint64_t>(s_seq.fetch_add(1u, std::memory_order_relaxed));
    uint64_t uid = ((t << 24) ^ (n * 2654435761ULL)) & 0x7FFFFFFFFFFFFFFFULL;
    if (uid == 0ULL) uid = 1ULL;
    return uid;
}

uint64_t make_object_grade_key(int64_t effect_id, uint64_t instance_uid) noexcept {
    if (effect_id != 0) {
        return (static_cast<uint64_t>(effect_id) & 0x7FFFFFFFFFFFFFFFULL) | (1ULL << 63);
    }
    return instance_uid & 0x7FFFFFFFFFFFFFFFULL;
}

void pack_grade_data(const GradeSlotData& src, uint64_t uid, uint64_t rev, PackedObjectGrade& dst) noexcept {
    dst = PackedObjectGrade{};
    dst.magic        = kPackedGradeMagic;
    dst.version      = kPackedGradeVersion;
    dst.instance_uid = uid;
    dst.revision     = rev;

    for (int ch = 0; ch < kGradeChCount; ++ch) {
        const auto& pts = src.curves[static_cast<size_t>(ch)];
        const size_t n = std::clamp<size_t>(pts.size(), 2u, static_cast<size_t>(kMaxCurvePoints));
        dst.pt_count[ch] = static_cast<uint8_t>(n);
        if (pts.size() >= 2u) {
            for (size_t i = 0; i < n; ++i) {
                dst.pt_x[ch][i] = clamp_f(pts[i].x, 0.0f, 1.0f);
                dst.pt_y[ch][i] = clamp_f(pts[i].y, 0.0f, 1.0f);
            }
        } else {
            dst.pt_count[ch] = 2u;
            dst.pt_x[ch][0] = 0.0f; dst.pt_y[ch][0] = 0.0f;
            dst.pt_x[ch][1] = 1.0f; dst.pt_y[ch][1] = 1.0f;
        }
    }

    dst.lift[0]  = clamp_f(src.lift.dx,   -1.0f, 1.0f);
    dst.lift[1]  = clamp_f(src.lift.dy,   -1.0f, 1.0f);
    dst.lift[2]  = clamp_f(src.lift.luma, -1.0f, 1.0f);

    dst.gamma[0] = clamp_f(src.gamma.dx,   -1.0f, 1.0f);
    dst.gamma[1] = clamp_f(src.gamma.dy,   -1.0f, 1.0f);
    dst.gamma[2] = clamp_f(src.gamma.luma, -1.0f, 1.0f);

    dst.gain[0]  = clamp_f(src.gain.dx,   -1.0f, 1.0f);
    dst.gain[1]  = clamp_f(src.gain.dy,   -1.0f, 1.0f);
    dst.gain[2]  = clamp_f(src.gain.luma, -1.0f, 1.0f);

    dst.contrast   = clamp_f(src.contrast,   -1.0f, 1.0f);
    dst.saturation = clamp_f(src.saturation, -1.0f, 1.0f);
    dst.temp       = clamp_f(src.temp,       -1.0f, 1.0f);
    dst.tint       = clamp_f(src.tint,       -1.0f, 1.0f);
}

bool unpack_grade_data(const PackedObjectGrade& src, GradeSlotData& dst) {
    dst.reset_all();
    if (src.magic != kPackedGradeMagic || src.version != kPackedGradeVersion) {
        return false;
    }

    for (int ch = 0; ch < kGradeChCount; ++ch) {
        const int n = clamp_i(static_cast<int>(src.pt_count[ch]), 2, kMaxCurvePoints);
        std::vector<CurvePoint> pts;
        pts.reserve(static_cast<size_t>(n));
        for (int i = 0; i < n; ++i) {
            pts.push_back({ clamp_f(src.pt_x[ch][i], 0.0f, 1.0f), clamp_f(src.pt_y[ch][i], 0.0f, 1.0f) });
        }
        sanitize_curve(pts);
        dst.curves[static_cast<size_t>(ch)] = std::move(pts);
    }

    dst.lift.dx    = src.lift[0];
    dst.lift.dy    = src.lift[1];
    dst.lift.luma  = src.lift[2];
    dst.gamma.dx   = src.gamma[0];
    dst.gamma.dy   = src.gamma[1];
    dst.gamma.luma = src.gamma[2];
    dst.gain.dx    = src.gain[0];
    dst.gain.dy    = src.gain[1];
    dst.gain.luma  = src.gain[2];
    dst.contrast   = src.contrast;
    dst.saturation = src.saturation;
    dst.temp       = src.temp;
    dst.tint       = src.tint;
    clamp_disk(dst.lift.dx,  dst.lift.dy);
    clamp_disk(dst.gamma.dx, dst.gamma.dy);
    clamp_disk(dst.gain.dx,  dst.gain.dy);
    dst.lift.luma  = clamp_f(dst.lift.luma,  -1.0f, 1.0f);
    dst.gamma.luma = clamp_f(dst.gamma.luma, -1.0f, 1.0f);
    dst.gain.luma  = clamp_f(dst.gain.luma,  -1.0f, 1.0f);
    dst.contrast   = clamp_f(dst.contrast,   -1.0f, 1.0f);
    dst.saturation = clamp_f(dst.saturation, -1.0f, 1.0f);
    dst.temp       = clamp_f(dst.temp,       -1.0f, 1.0f);
    dst.tint       = clamp_f(dst.tint,       -1.0f, 1.0f);
    return true;
}

uint64_t hash_packed_grade(const PackedObjectGrade& p) noexcept {
    uint64_t h = 14695981039346656037ULL;
    auto mix_bytes = [&](const void* ptr, size_t len) {
        const auto* b = static_cast<const uint8_t*>(ptr);
        for (size_t i = 0; i < len; ++i) {
            h ^= static_cast<uint64_t>(b[i]);
            h *= 1099511628211ULL;
        }
    };
    mix_bytes(p.pt_count, sizeof(p.pt_count));
    for (int ch = 0; ch < kGradeChCount; ++ch) {
        const int n = clamp_i(static_cast<int>(p.pt_count[ch]), 0, kMaxCurvePoints);
        if (n > 0) {
            mix_bytes(p.pt_x[ch], static_cast<size_t>(n) * sizeof(float));
            mix_bytes(p.pt_y[ch], static_cast<size_t>(n) * sizeof(float));
        }
    }
    mix_bytes(p.lift,       sizeof(p.lift));
    mix_bytes(p.gamma,      sizeof(p.gamma));
    mix_bytes(p.gain,       sizeof(p.gain));
    mix_bytes(&p.contrast,  sizeof(p.contrast));
    mix_bytes(&p.saturation,sizeof(p.saturation));
    mix_bytes(&p.temp,      sizeof(p.temp));
    mix_bytes(&p.tint,      sizeof(p.tint));
    return h;
}

void GradeStateStore::bind_object(const BoundObjectTarget& target, const PackedObjectGrade& initial_packed) {
    GradeSlotData clean;
    unpack_grade_data(initial_packed, clean);
    sanitize_slot(clean);

    const uint64_t uid = (initial_packed.instance_uid != 0ULL) ? initial_packed.instance_uid : target.instance_uid;
    const uint64_t key = (target.runtime_key != 0ULL) ? target.runtime_key : make_object_grade_key(target.effect_id, uid);

    std::lock_guard<std::mutex> lk(m_mtx);
    ObjectGradeEntry& e = m_objects[key];
    e.instance_uid = (uid != 0ULL) ? uid : generate_grade_instance_uid();
    e.revision     = (std::max)(e.revision, (std::max)(initial_packed.revision, 1ULL));
    e.data         = clean;
    pack_grade_data(e.data, e.instance_uid, e.revision, e.packed);
    e.last_seen_hash      = hash_packed_grade(e.packed);
    e.has_pending_ui_edit = false;
    bake_slot(e.data, e.revision, e.baked);

    m_bound_target              = target;
    m_bound_target.active       = true;
    m_bound_target.runtime_key  = key;
    m_bound_target.instance_uid = e.instance_uid;
    m_object_bound.store(true, std::memory_order_release);
}

void GradeStateStore::unbind_object() {
    std::lock_guard<std::mutex> lk(m_mtx);
    m_bound_target = BoundObjectTarget{};
    m_object_bound.store(false, std::memory_order_release);
}

BoundObjectTarget GradeStateStore::bound_object() const {
    std::lock_guard<std::mutex> lk(m_mtx);
    return m_bound_target;
}

GradeSlotData GradeStateStore::get_active_data() const {
    std::lock_guard<std::mutex> lk(m_mtx);
    if (m_bound_target.active) {
        auto it = m_objects.find(m_bound_target.runtime_key);
        if (it != m_objects.end()) return it->second.data;
    }
    const int s = clamp_i(m_active_ui_slot.load(std::memory_order_relaxed), 0, kGradeSlotCount - 1);
    return m_slots[static_cast<size_t>(s)];
}

BakedGradeSlot GradeStateStore::get_active_baked() const {
    std::lock_guard<std::mutex> lk(m_mtx);
    if (m_bound_target.active) {
        auto it = m_objects.find(m_bound_target.runtime_key);
        if (it != m_objects.end()) return it->second.baked;
    }
    const int s = clamp_i(m_active_ui_slot.load(std::memory_order_relaxed), 0, kGradeSlotCount - 1);
    return m_baked[static_cast<size_t>(s)];
}

void GradeStateStore::set_active_data(const GradeSlotData& data, bool mark_dirty) {
    GradeSlotData clean = data;
    sanitize_slot(clean);

    std::lock_guard<std::mutex> lk(m_mtx);
    if (m_bound_target.active) {
        ObjectGradeEntry& e = m_objects[m_bound_target.runtime_key];
        if (e.instance_uid == 0ULL) {
            e.instance_uid = (m_bound_target.instance_uid != 0ULL) ? m_bound_target.instance_uid : generate_grade_instance_uid();
        }
        e.revision += 1ULL;
        e.data      = std::move(clean);
        pack_grade_data(e.data, e.instance_uid, e.revision, e.packed);
        e.last_seen_hash      = hash_packed_grade(e.packed);
        e.has_pending_ui_edit = true;
        bake_slot(e.data, e.revision, e.baked);
        return;
    }

    const int s = clamp_i(m_active_ui_slot.load(std::memory_order_relaxed), 0, kGradeSlotCount - 1);
    const uint64_t new_ver = m_versions[static_cast<size_t>(s)].load(std::memory_order_relaxed) + 1ULL;
    m_slots[static_cast<size_t>(s)] = std::move(clean);
    bake_slot(m_slots[static_cast<size_t>(s)], new_ver, m_baked[static_cast<size_t>(s)]);
    m_versions[static_cast<size_t>(s)].store(new_ver, std::memory_order_release);
    if (mark_dirty) {
        m_dirty.store(true, std::memory_order_release);
    }
}

void GradeStateStore::reset_active() {
    GradeSlotData clean;
    clean.reset_all();
    set_active_data(clean, true);
}

void GradeStateStore::reset_active_channel(int ch) {
    std::lock_guard<std::mutex> lk(m_mtx);
    if (m_bound_target.active) {
        ObjectGradeEntry& e = m_objects[m_bound_target.runtime_key];
        if (e.instance_uid == 0ULL) {
            e.instance_uid = (m_bound_target.instance_uid != 0ULL) ? m_bound_target.instance_uid : generate_grade_instance_uid();
        }
        e.data.reset_channel(ch);
        e.revision += 1ULL;
        pack_grade_data(e.data, e.instance_uid, e.revision, e.packed);
        e.last_seen_hash      = hash_packed_grade(e.packed);
        e.has_pending_ui_edit = true;
        bake_slot(e.data, e.revision, e.baked);
        return;
    }

    const int s = clamp_i(m_active_ui_slot.load(std::memory_order_relaxed), 0, kGradeSlotCount - 1);
    m_slots[static_cast<size_t>(s)].reset_channel(ch);
    const uint64_t new_ver = m_versions[static_cast<size_t>(s)].load(std::memory_order_relaxed) + 1ULL;
    bake_slot(m_slots[static_cast<size_t>(s)], new_ver, m_baked[static_cast<size_t>(s)]);
    m_versions[static_cast<size_t>(s)].store(new_ver, std::memory_order_release);
    m_dirty.store(true, std::memory_order_release);
}

bool GradeStateStore::export_active_cube_lut(LPCWSTR path, int size_3d) const {
    BakedGradeSlot baked;
    std::wstring tag;
    {
        std::lock_guard<std::mutex> lk(m_mtx);
        if (m_bound_target.active) {
            auto it = m_objects.find(m_bound_target.runtime_key);
            if (it != m_objects.end()) baked = it->second.baked;
            tag = m_bound_target.display_label.empty() ? L"Object Grade" : m_bound_target.display_label;
        } else {
            const int s = clamp_i(m_active_ui_slot.load(std::memory_order_relaxed), 0, kGradeSlotCount - 1);
            baked = m_baked[static_cast<size_t>(s)];
            wchar_t buf[32];
            std::swprintf(buf, 32, L"Grade Slot %d", s + 1);
            tag = buf;
        }
    }
    return export_baked_cube_lut(baked, tag.c_str(), path, size_3d);
}

bool GradeStateStore::get_bound_commit_payload(
    BoundObjectTarget& out_target, PackedObjectGrade& out_packed, uint64_t& out_hash) const {
    std::lock_guard<std::mutex> lk(m_mtx);
    if (!m_bound_target.active) return false;
    auto it = m_objects.find(m_bound_target.runtime_key);
    if (it == m_objects.end()) return false;
    out_target = m_bound_target;
    out_packed = it->second.packed;
    out_hash   = it->second.last_seen_hash;
    return true;
}

void GradeStateStore::mark_bound_committed(
    uint64_t runtime_key, uint64_t rev, uint64_t content_hash, int hint_layer, int hint_frame) {
    std::lock_guard<std::mutex> lk(m_mtx);
    auto it = m_objects.find(runtime_key);
    if (it != m_objects.end()) {
        if (it->second.revision == rev) {
            it->second.has_pending_ui_edit = false;
            it->second.last_seen_hash      = content_hash;
        }
    }
    if (m_bound_target.active && m_bound_target.runtime_key == runtime_key) {
        if (hint_layer >= 0) m_bound_target.hint_layer = hint_layer;
        if (hint_frame >= 0) m_bound_target.hint_frame = hint_frame;
    }
}

BakedGradeSlot GradeStateStore::sync_filter_object_grade(
    int64_t effect_id, PackedObjectGrade& io_packed, bool& out_ui_needs_repaint) {
    out_ui_needs_repaint = false;
    if (io_packed.magic != kPackedGradeMagic || io_packed.version != kPackedGradeVersion) {
        io_packed = PackedObjectGrade{};
        io_packed.instance_uid = generate_grade_instance_uid();
        io_packed.revision     = 1ULL;
    } else if (io_packed.instance_uid == 0ULL) {
        io_packed.instance_uid = generate_grade_instance_uid();
    }

    const uint64_t key     = make_object_grade_key(effect_id, io_packed.instance_uid);
    const uint64_t uid_key = make_object_grade_key(0, io_packed.instance_uid);

    std::lock_guard<std::mutex> lk(m_mtx);

    // Prevent unbounded growth if hundreds of transient objects were edited over a long session
    if (m_objects.size() > 256u) {
        for (auto it = m_objects.begin(); it != m_objects.end(); ) {
            if ((!m_bound_target.active || it->first != m_bound_target.runtime_key) && !it->second.has_pending_ui_edit) {
                it = m_objects.erase(it);
                if (m_objects.size() <= 192u) break;
            } else {
                ++it;
            }
        }
    }

    auto it = m_objects.find(key);
    if (it == m_objects.end() && effect_id != 0) {
        auto it_uid = m_objects.find(uid_key);
        if (it_uid != m_objects.end()) {
            // Migrate UID-keyed binding cleanly once effect_id becomes known
            ObjectGradeEntry moved = std::move(it_uid->second);
            m_objects.erase(it_uid);
            auto ins = m_objects.emplace(key, std::move(moved));
            it = ins.first;
            if (m_bound_target.active && m_bound_target.runtime_key == uid_key) {
                m_bound_target.runtime_key = key;
                m_bound_target.effect_id   = effect_id;
            }
        }
    }

    if (it != m_objects.end() && it->second.has_pending_ui_edit) {
        io_packed = it->second.packed;
        return it->second.baked;
    }

    const uint64_t h = hash_packed_grade(io_packed);
    if (it == m_objects.end()) {
        ObjectGradeEntry e{};
        unpack_grade_data(io_packed, e.data);
        sanitize_slot(e.data);
        e.instance_uid        = io_packed.instance_uid;
        e.revision            = (std::max)(io_packed.revision, 1ULL);
        e.packed              = io_packed;
        e.last_seen_hash      = h;
        e.has_pending_ui_edit = false;
        bake_slot(e.data, e.revision, e.baked);
        auto ins = m_objects.emplace(key, std::move(e));
        return ins.first->second.baked;
    }

    if (it->second.last_seen_hash != h) {
        // Host changed FILTER_ITEM_DATA (Undo, Redo, or project load) -> sync UI from host!
        unpack_grade_data(io_packed, it->second.data);
        sanitize_slot(it->second.data);
        it->second.instance_uid   = io_packed.instance_uid;
        it->second.revision       = (std::max)(io_packed.revision, 1ULL);
        it->second.packed         = io_packed;
        it->second.last_seen_hash = h;
        bake_slot(it->second.data, it->second.revision, it->second.baked);
        if (m_bound_target.active && m_bound_target.runtime_key == key) {
            out_ui_needs_repaint = true;
        }
    }
    return it->second.baked;
}

std::wstring GradeStateStore::default_ini_path() {
    wchar_t buf[MAX_PATH * 2]{};
    DWORD n = GetEnvironmentVariableW(L"APPDATA", buf, static_cast<DWORD>(std::size(buf)));
    std::wstring dir;
    if (n > 0 && n < std::size(buf)) {
        dir = std::wstring(buf, n) + L"\\Aul2Box";
    } else {
        n = GetEnvironmentVariableW(L"USERPROFILE", buf, static_cast<DWORD>(std::size(buf)));
        if (n > 0 && n < std::size(buf)) {
            dir = std::wstring(buf, n) + L"\\AppData\\Roaming\\Aul2Box";
        }
    }
    if (dir.empty()) return {};
    return dir + L"\\colorio_grade_slots.ini";
}

bool GradeStateStore::load_from_disk(LPCWSTR custom_path) {
    const std::wstring path = (custom_path && custom_path[0] != L'\0') ? std::wstring(custom_path) : default_ini_path();
    if (path.empty()) return false;

    FILE* raw_fp = nullptr;
    if (_wfopen_s(&raw_fp, path.c_str(), L"rb") != 0 || !raw_fp) {
        return false;
    }
    ScopedFile file(raw_fp);

    std::string content;
    char chunk[4096];
    size_t rd = 0;
    while ((rd = std::fread(chunk, 1, sizeof(chunk), file.fp)) > 0) {
        content.append(chunk, rd);
        if (content.size() > 1024u * 1024u) break; // safety cap 1MB
    }
    file.close();

    std::array<GradeSlotData, kGradeSlotCount> loaded;
    int cur_slot = -1;
    int loaded_active = 0;

    std::istringstream iss(content);
    std::string line;
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == ';' || line[0] == '#') continue;

        if (line.front() == '[' && line.back() == ']') {
            std::string sec = line.substr(1, line.size() - 2);
            if (sec.rfind("Slot", 0) == 0) {
                int idx = std::atoi(sec.c_str() + 4) - 1;
                cur_slot = (idx >= 0 && idx < kGradeSlotCount) ? idx : -1;
            } else {
                cur_slot = -1;
            }
            continue;
        }

        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string key = line.substr(0, eq);
        std::string val = line.substr(eq + 1);

        if (cur_slot < 0) {
            if (key == "active_slot") {
                loaded_active = clamp_i(std::atoi(val.c_str()) - 1, 0, kGradeSlotCount - 1);
            }
            continue;
        }

        GradeSlotData& d = loaded[static_cast<size_t>(cur_slot)];
        if (key == "curve_m") {
            parse_curve_str(val, d.curves[kGradeChMaster]);
        } else if (key == "curve_r") {
            parse_curve_str(val, d.curves[kGradeChR]);
        } else if (key == "curve_g") {
            parse_curve_str(val, d.curves[kGradeChG]);
        } else if (key == "curve_b") {
            parse_curve_str(val, d.curves[kGradeChB]);
        } else if (key == "lift") {
            float v[3]{};
            if (parse_floats_csv(val, v, 3)) { d.lift.dx = v[0]; d.lift.dy = v[1]; d.lift.luma = v[2]; }
        } else if (key == "gamma") {
            float v[3]{};
            if (parse_floats_csv(val, v, 3)) { d.gamma.dx = v[0]; d.gamma.dy = v[1]; d.gamma.luma = v[2]; }
        } else if (key == "gain") {
            float v[3]{};
            if (parse_floats_csv(val, v, 3)) { d.gain.dx = v[0]; d.gain.dy = v[1]; d.gain.luma = v[2]; }
        } else if (key == "sliders") {
            float v[4]{};
            if (parse_floats_csv(val, v, 4)) {
                d.contrast   = v[0];
                d.saturation = v[1];
                d.temp       = v[2];
                d.tint       = v[3];
            }
        }
    }

    {
        std::lock_guard<std::mutex> lk(m_mtx);
        for (int i = 0; i < kGradeSlotCount; ++i) {
            sanitize_slot(loaded[static_cast<size_t>(i)]);
            const uint64_t new_ver = m_versions[static_cast<size_t>(i)].load(std::memory_order_relaxed) + 1ULL;
            m_slots[static_cast<size_t>(i)] = std::move(loaded[static_cast<size_t>(i)]);
            bake_slot(m_slots[static_cast<size_t>(i)], new_ver, m_baked[static_cast<size_t>(i)]);
            m_versions[static_cast<size_t>(i)].store(new_ver, std::memory_order_release);
        }
    }
    m_active_ui_slot.store(loaded_active, std::memory_order_relaxed);
    m_dirty.store(false, std::memory_order_release);
    return true;
}

bool GradeStateStore::save_to_disk(LPCWSTR custom_path) {
    const std::wstring path = (custom_path && custom_path[0] != L'\0') ? std::wstring(custom_path) : default_ini_path();
    if (path.empty()) return false;

    const size_t slash = path.find_last_of(L"\\/");
    if (slash != std::wstring::npos) {
        const std::wstring parent = path.substr(0, slash);
        CreateDirectoryW(parent.c_str(), nullptr);
    }

    std::array<GradeSlotData, kGradeSlotCount> snap;
    {
        std::lock_guard<std::mutex> lk(m_mtx);
        snap = m_slots;
    }
    const int active_s = m_active_ui_slot.load(std::memory_order_relaxed);

    const std::wstring tmp_path = path + L".tmp";
    FILE* raw_fp = nullptr;
    if (_wfopen_s(&raw_fp, tmp_path.c_str(), L"wb") != 0 || !raw_fp) {
        return false;
    }
    ScopedFile file(raw_fp);

    std::fprintf(file.fp, "[Aul2BoxColorIOGrade]\nversion=1\nactive_slot=%d\n\n", active_s + 1);
    for (int i = 0; i < kGradeSlotCount; ++i) {
        const GradeSlotData& d = snap[static_cast<size_t>(i)];
        std::fprintf(file.fp, "[Slot%d]\n", i + 1);
        std::fprintf(file.fp, "curve_m=%s\n", format_curve_str(d.curves[kGradeChMaster]).c_str());
        std::fprintf(file.fp, "curve_r=%s\n", format_curve_str(d.curves[kGradeChR]).c_str());
        std::fprintf(file.fp, "curve_g=%s\n", format_curve_str(d.curves[kGradeChG]).c_str());
        std::fprintf(file.fp, "curve_b=%s\n", format_curve_str(d.curves[kGradeChB]).c_str());
        std::fprintf(file.fp, "lift=%.4f,%.4f,%.4f\n",
                     static_cast<double>(d.lift.dx), static_cast<double>(d.lift.dy), static_cast<double>(d.lift.luma));
        std::fprintf(file.fp, "gamma=%.4f,%.4f,%.4f\n",
                     static_cast<double>(d.gamma.dx), static_cast<double>(d.gamma.dy), static_cast<double>(d.gamma.luma));
        std::fprintf(file.fp, "gain=%.4f,%.4f,%.4f\n",
                     static_cast<double>(d.gain.dx), static_cast<double>(d.gain.dy), static_cast<double>(d.gain.luma));
        std::fprintf(file.fp, "sliders=%.4f,%.4f,%.4f,%.4f\n\n",
                     static_cast<double>(d.contrast), static_cast<double>(d.saturation),
                     static_cast<double>(d.temp), static_cast<double>(d.tint));
    }

    const bool write_ok = (std::ferror(file.fp) == 0);
    file.close();
    if (!write_ok) {
        DeleteFileW(tmp_path.c_str());
        return false;
    }

    if (!MoveFileExW(tmp_path.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        // Fallback if MOVEFILE_WRITE_THROUGH not supported on network/ram drive
        if (!MoveFileExW(tmp_path.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) {
            DeleteFileW(tmp_path.c_str());
            return false;
        }
    }
    m_dirty.store(false, std::memory_order_release);
    return true;
}

bool GradeStateStore::save_if_dirty(LPCWSTR custom_path) {
    if (!m_dirty.load(std::memory_order_acquire)) return true;
    return save_to_disk(custom_path);
}

} // namespace scio

#pragma once

#include "common_colorio.hpp"

namespace scio {

inline constexpr int kGradeSlotCount  = 16;
inline constexpr int kGradeChCount    = 4; // 0=Master, 1=R, 2=G, 3=B
inline constexpr int kMaxCurvePoints  = 16;

inline constexpr int kGradeChMaster   = 0;
inline constexpr int kGradeChR        = 1;
inline constexpr int kGradeChG        = 2;
inline constexpr int kGradeChB        = 3;

struct CurvePoint {
    float x = 0.0f;
    float y = 0.0f;
};

struct WheelState {
    float dx   = 0.0f; // [-1, 1], clamped to unit disk dx^2 + dy^2 <= 1
    float dy   = 0.0f; // [-1, 1], screen-space (+X right, +Y down; hue angle = atan2(-dy, dx))
    float luma = 0.0f; // [-1, 1]
};

struct GradeSlotData {
    std::array<std::vector<CurvePoint>, kGradeChCount> curves;
    WheelState lift{};
    WheelState gamma{};
    WheelState gain{};
    float contrast   = 0.0f; // [-1, 1]
    float saturation = 0.0f; // [-1, 1]
    float temp       = 0.0f; // [-1, 1]
    float tint       = 0.0f; // [-1, 1]

    GradeSlotData();
    void reset_all();
    void reset_channel(int ch);
};

struct BakedGradeSlot {
    bool     active  = false;
    uint64_t version = 1;

    std::array<float, 256> lut_master{};
    std::array<float, 256> lut_r{};
    std::array<float, 256> lut_g{};
    std::array<float, 256> lut_b{};

    std::array<float, 9> key_master{};
    std::array<float, 9> key_r{};
    std::array<float, 9> key_g{};
    std::array<float, 9> key_b{};

    float lift_rgb[3]  = { 0.0f, 0.0f, 0.0f };
    float lift_y       = 0.0f;
    float gamma_rgb[3] = { 0.0f, 0.0f, 0.0f };
    float gamma_y      = 0.0f;
    float gain_rgb[3]  = { 0.0f, 0.0f, 0.0f };
    float gain_y       = 0.0f;

    float contrast   = 0.0f;
    float saturation = 0.0f;
    float temp       = 0.0f;
    float tint       = 0.0f;
};

// Shared deterministic math helpers (identical to HLSL shader and .cube exporter)
void wheel_xy_to_rgb_tint(float dx, float dy, float out_rgb[3]) noexcept;
void hsv_to_rgb_f(float h, float s, float v, float& r, float& g, float& b) noexcept;

// Fritsch-Carlson / Fritsch-Butland monotone cubic Hermite spline evaluation for sorted points
void bake_monotone_curve_256(const std::vector<CurvePoint>& pts, std::array<float, 256>& out_lut) noexcept;
float eval_lut256_linear(const std::array<float, 256>& lut, float x) noexcept;
void evaluate_grade_rgb(const BakedGradeSlot& baked, float r, float g, float b,
                        float& out_r, float& out_g, float& out_b) noexcept;

class GradeStateStore {
public:
    GradeStateStore();
    ~GradeStateStore() = default;

    GradeStateStore(const GradeStateStore&) = delete;
    GradeStateStore& operator=(const GradeStateStore&) = delete;

    // Zero-based slot index (0..15)
    GradeSlotData  get_slot_data(int slot_idx) const;
    BakedGradeSlot get_baked(int slot_idx) const;
    uint64_t       get_version(int slot_idx) const noexcept;

    void set_slot_data(int slot_idx, const GradeSlotData& data, bool mark_dirty = true);
    void reset_slot(int slot_idx);
    void reset_slot_channel(int slot_idx, int ch);

    // Convenience setters for UI drag/scripting
    void set_wheel_and_sliders(int slot_idx,
                               const WheelState& lift,
                               const WheelState& gamma,
                               const WheelState& gain,
                               float contrast, float saturation, float temp, float tint);

    int  active_ui_slot() const noexcept { return m_active_ui_slot.load(std::memory_order_relaxed); }
    void set_active_ui_slot(int slot_idx) noexcept;

    // Fill 256x1 RGBA8 pixel buffer (R=lut_r, G=lut_g, B=lut_b, A=255)
    bool fill_lut_rgba8(int slot_idx, uint8_t* dst, int width, int height) const noexcept;

    // Export combined Curves + 3-Way Wheels to standard 33x33x33 Adobe .cube 3D LUT
    bool export_cube_lut(int slot_idx, LPCWSTR path, int size_3d = 33) const;

    // Persistence to %APPDATA%\Aul2Box\colorio_grade_slots.ini (or custom path for testing)
    static std::wstring default_ini_path();
    bool load_from_disk(LPCWSTR custom_path = nullptr);
    bool save_to_disk(LPCWSTR custom_path = nullptr);
    bool save_if_dirty(LPCWSTR custom_path = nullptr);

private:
    static void sanitize_slot(GradeSlotData& d);
    static void bake_slot(const GradeSlotData& src, uint64_t ver, BakedGradeSlot& dst);

    mutable std::mutex m_mtx;
    std::array<GradeSlotData, kGradeSlotCount>         m_slots;
    std::array<BakedGradeSlot, kGradeSlotCount>        m_baked;
    std::array<std::atomic<uint64_t>, kGradeSlotCount> m_versions;
    std::atomic<int>                                   m_active_ui_slot{ 0 };
    std::atomic<bool>                                  m_dirty{ false };
};

} // namespace scio

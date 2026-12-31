#pragma once

#include "common_colorio.hpp"
#include <type_traits>
#include <unordered_map>

namespace scio {

inline constexpr int kGradeSlotCount  = 16;
inline constexpr int kGradeChCount    = 4; // 0=Master, 1=R, 2=G, 3=B
inline constexpr int kMaxCurvePoints  = 16;

inline constexpr int kGradeChMaster   = 0;
inline constexpr int kGradeChR        = 1;
inline constexpr int kGradeChG        = 2;
inline constexpr int kGradeChB        = 3;

inline constexpr uint32_t kPackedGradeMagic   = 0x4743494Fu; // 'OICG'
inline constexpr uint32_t kPackedGradeVersion = 1u;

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

// Fixed-size POD struct stored directly inside AviUtl2 FILTER_ITEM_DATA (< 1KB, auto-persisted in .aup2)
struct PackedObjectGrade {
    uint32_t magic        = kPackedGradeMagic;
    uint32_t version      = kPackedGradeVersion;
    uint64_t instance_uid = 0ULL;
    uint64_t revision     = 1ULL;
    uint8_t  pt_count[kGradeChCount] = { 2u, 2u, 2u, 2u };
    float    pt_x[kGradeChCount][kMaxCurvePoints];
    float    pt_y[kGradeChCount][kMaxCurvePoints];
    float    lift[3]      = { 0.0f, 0.0f, 0.0f };
    float    gamma[3]     = { 0.0f, 0.0f, 0.0f };
    float    gain[3]      = { 0.0f, 0.0f, 0.0f };
    float    contrast     = 0.0f;
    float    saturation   = 0.0f;
    float    temp         = 0.0f;
    float    tint         = 0.0f;

    PackedObjectGrade() noexcept {
        for (int ch = 0; ch < kGradeChCount; ++ch) {
            pt_count[ch] = 2u;
            for (int i = 0; i < kMaxCurvePoints; ++i) {
                pt_x[ch][i] = 0.0f;
                pt_y[ch][i] = 0.0f;
            }
            pt_x[ch][0] = 0.0f;
            pt_y[ch][0] = 0.0f;
            pt_x[ch][1] = 1.0f;
            pt_y[ch][1] = 1.0f;
        }
    }
};
static_assert(std::is_trivially_copyable_v<PackedObjectGrade>, "PackedObjectGrade must be trivially copyable for FILTER_ITEM_DATA");
static_assert(sizeof(PackedObjectGrade) <= 4096, "PackedObjectGrade must stay well below 16KB FILTER_ITEM_DATA limit");

struct BoundObjectTarget {
    bool         active       = false;
    uint64_t     runtime_key  = 0ULL; // Registry key (effect_id-backed or instance_uid-backed)
    int64_t      effect_id    = 0;    // AviUtl2 per-launch unique effect ID (0 if unavailable)
    int64_t      object_id    = 0;    // AviUtl2 per-launch unique object ID (0 if unavailable)
    uint64_t     instance_uid = 0ULL; // Persistent UID inside PackedObjectGrade
    int          hint_layer   = -1;   // Last known timeline layer
    int          hint_frame   = -1;   // Last known timeline frame
    std::wstring effect_name;         // e.g. L"ColorIO Curves & Wheels" or ":1"
    std::wstring display_label;       // Friendly label for UI top bar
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

// Per-object FILTER_ITEM_DATA serialization & identity helpers
uint64_t generate_grade_instance_uid() noexcept;
uint64_t make_object_grade_key(int64_t effect_id, uint64_t instance_uid) noexcept;
void     pack_grade_data(const GradeSlotData& src, uint64_t uid, uint64_t rev, PackedObjectGrade& dst) noexcept;
bool     unpack_grade_data(const PackedObjectGrade& src, GradeSlotData& dst);
uint64_t hash_packed_grade(const PackedObjectGrade& p) noexcept;

class GradeStateStore {
public:
    GradeStateStore();
    ~GradeStateStore() = default;

    GradeStateStore(const GradeStateStore&) = delete;
    GradeStateStore& operator=(const GradeStateStore&) = delete;

    // Zero-based global slot index (0..15)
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

    // Per-object native filter binding (safe key-based synchronization; never stores raw FILTER_ITEM_DATA*)
    void              bind_object(const BoundObjectTarget& target, const PackedObjectGrade& initial_packed);
    void              unbind_object();
    BoundObjectTarget bound_object() const;
    bool              is_object_bound() const noexcept { return m_object_bound.load(std::memory_order_acquire); }

    // Active target helpers (operate on bound object if bound, otherwise active global slot)
    GradeSlotData  get_active_data() const;
    BakedGradeSlot get_active_baked() const;
    void           set_active_data(const GradeSlotData& data, bool mark_dirty = true);
    void           reset_active();
    void           reset_active_channel(int ch);
    bool           export_active_cube_lut(LPCWSTR path, int size_3d = 33) const;

    // Host edit-section sync helpers for bound object
    bool get_bound_commit_payload(BoundObjectTarget& out_target, PackedObjectGrade& out_packed, uint64_t& out_hash) const;
    void mark_bound_committed(uint64_t runtime_key, uint64_t rev, uint64_t content_hash, int hint_layer, int hint_frame);

    // Called from native filter func_proc_video (thread-safe, handles Undo/Redo & live UI edits cleanly)
    BakedGradeSlot sync_filter_object_grade(int64_t effect_id, PackedObjectGrade& io_packed, bool& out_ui_needs_repaint);

    // Fill 256x1 RGBA8 pixel buffer (R=lut_r, G=lut_g, B=lut_b, A=255)
    bool fill_lut_rgba8(int slot_idx, uint8_t* dst, int width, int height) const noexcept;

    // Export combined Curves + 3-Way Wheels to standard 33x33x33 Adobe .cube 3D LUT
    bool export_cube_lut(int slot_idx, LPCWSTR path, int size_3d = 33) const;
    static bool export_baked_cube_lut(const BakedGradeSlot& baked, LPCWSTR title_tag, LPCWSTR path, int size_3d = 33);

    // Persistence to %APPDATA%\Aul2Box\colorio_grade_slots.ini (or custom path for testing)
    static std::wstring default_ini_path();
    bool load_from_disk(LPCWSTR custom_path = nullptr);
    bool save_to_disk(LPCWSTR custom_path = nullptr);
    bool save_if_dirty(LPCWSTR custom_path = nullptr);

private:
    struct ObjectGradeEntry {
        GradeSlotData     data;
        BakedGradeSlot    baked;
        PackedObjectGrade packed;
        uint64_t          instance_uid        = 0ULL;
        uint64_t          revision            = 1ULL;
        uint64_t          last_seen_hash      = 0ULL;
        bool              has_pending_ui_edit = false;
    };

    static void sanitize_slot(GradeSlotData& d);
    static void bake_slot(const GradeSlotData& src, uint64_t ver, BakedGradeSlot& dst);

    mutable std::mutex m_mtx;
    std::array<GradeSlotData, kGradeSlotCount>         m_slots;
    std::array<BakedGradeSlot, kGradeSlotCount>        m_baked;
    std::array<std::atomic<uint64_t>, kGradeSlotCount> m_versions;
    std::atomic<int>                                   m_active_ui_slot{ 0 };
    std::atomic<bool>                                  m_dirty{ false };

    std::atomic<bool>                                  m_object_bound{ false };
    BoundObjectTarget                                  m_bound_target{};
    std::unordered_map<uint64_t, ObjectGradeEntry>     m_objects;
};

} // namespace scio

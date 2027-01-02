#pragma once
#include <cstdint>
#include <type_traits>

namespace scio {
inline constexpr int kGradeChCount    = 4; // 0=Master, 1=R, 2=G, 3=B
inline constexpr int kMaxCurvePoints  = 16;

inline constexpr uint32_t kPackedGradeMagic   = 0x4743494Fu; // 'OICG'
inline constexpr uint32_t kPackedGradeVersion = 1u;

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

} // namespace scio

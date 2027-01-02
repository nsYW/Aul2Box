#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace qfx {

struct ParamChange;

enum class ItemKind : uint8_t {
    FilterEffect = 0, // Script2 .anm2 or built-in filter effect
    CustomObject = 1, // Script2 .obj2 or built-in/input media object
    Camera       = 2, // Script2 .cam2 or camera control/effect
    Scene        = 3, // Script2 .scn2 or transition/scene change
    NativePlugin = 4, // Native .aux2 filter/input plugin (ColorIO, CompKit, etc.)
    PresetObject = 5, // Native AviUtl2 .object preset / alias file
    Shortcut     = 6,
    ChangedItem  = 7,
};

enum class FilterMode : uint8_t {
    All      = 0,
    Effects  = 1,
    Objects  = 2, // '@' prefix
    Presets  = 3, // '#' prefix
    Plugins  = 4, // '!' prefix
    Camera   = 5, // '$' prefix
};

struct CatalogItem {
    std::wstring effect_name;     // Exact AviUtl2 effect.name (e.g. L"動感ブラー@Aul2Box_Blur") or preset stem
    std::wstring display_zh;      // Active localized display name (Chinese preferred)
    std::wstring display_en;      // English localized display name (if available)
    std::wstring category;        // Localized category / label (e.g. L"Aul2Box\\模糊与发光")
    std::wstring tooltip;         // Short 1-line description from [Tips.*] or --information
    std::wstring file_path;       // Full file path for PresetObject or Script2 source
    ItemKind     kind             = ItemKind::FilterEffect;
    bool         is_input_object  = false; // True for .obj2 / built-in input / FLAG_INPUT plugins

    std::shared_ptr<const ParamChange> change; // Only in the per-window parameter list

    // Precomputed lowercase search keys for sub-millisecond interactive filtering
    std::wstring key_zh_lower;
    std::wstring key_en_lower;
    std::wstring key_eff_lower;
    std::wstring key_cat_lower;
    std::string  pinyin_zh;       // Compact Pinyin initials + ASCII alnum of display_zh
    std::string  pinyin_cat;      // Compact Pinyin initials + ASCII alnum of category
};

struct RankedResult {
    size_t item_index = 0;
    int    score      = 0;
};

struct DisplayRow {
    bool         is_folder    = false;
    size_t       item_index   = 0;                     // Valid when !is_folder
    int          score        = 0;                     // Valid when !is_folder (search mode)
    std::wstring folder_key;                           // Unique key for expand/collapse state
    std::wstring folder_title;                         // Display name for folder header row
    size_t       folder_count = 0;                     // Child item count in this folder
    bool         expanded     = true;                  // Expand state for folder header row
    ItemKind     folder_kind  = ItemKind::FilterEffect;// Representative kind for folder icon tint
};

struct IndexStats {
    size_t total_items   = 0;
    size_t filter_count  = 0;
    size_t object_count  = 0;
    size_t camera_count  = 0;
    size_t scene_count   = 0;
    size_t plugin_count  = 0;
    size_t preset_count  = 0;
    size_t hidden_skipped = 0;
    double scan_ms       = 0.0;
};

// Default browse priority (higher = earlier): FilterEffect first, NativePlugin LAST.
inline int default_kind_rank_score(ItemKind kind) noexcept {
    switch (kind) {
        case ItemKind::FilterEffect: return 40;
        case ItemKind::CustomObject: return 30;
        case ItemKind::Camera:       return 28;
        case ItemKind::Scene:        return 26;
        case ItemKind::PresetObject: return 20;
        case ItemKind::Shortcut:
        case ItemKind::ChangedItem:
        case ItemKind::NativePlugin: return 0;
    }
    return 0;
}

inline const wchar_t* item_kind_badge(ItemKind kind) noexcept {
    switch (kind) {
        case ItemKind::FilterEffect: return L"效果";
        case ItemKind::CustomObject: return L"物件";
        case ItemKind::Camera:       return L"摄像";
        case ItemKind::Scene:        return L"转场";
        case ItemKind::Shortcut:     return L"命令";
        case ItemKind::ChangedItem:  return L"重置";
        case ItemKind::NativePlugin: return L"插件";
        case ItemKind::PresetObject: return L"预设";
    }
    return L"效果";
}

} // namespace qfx

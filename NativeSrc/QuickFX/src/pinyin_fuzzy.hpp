#pragma once

#include "quickfx_types.hpp"

#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace qfx {

// UTF-8 <-> UTF-16 conversion helpers
std::wstring utf8_to_wide(std::string_view s);
std::string  wide_to_utf8(std::wstring_view s);

// Lowercase helper (ASCII + Latin)
std::wstring to_lower_copy(std::wstring_view s);
std::string  to_lower_ascii(std::string_view s);
std::wstring trim_ws(std::wstring_view s);
std::string_view trim_sv(std::string_view s);

// Map a single CJK Unified Ideograph to its lowercase Pinyin initial ('a'..'z'), or '\0' if unknown
char hanzi_to_pinyin_initial(wchar_t ch) noexcept;

// Build compact lowercase Pinyin initial + ASCII alphanumeric string (e.g. L"动感模糊" -> "dgmh")
std::string build_pinyin_initials(std::wstring_view text);

// Populate precomputed search fields on a CatalogItem
void prepare_search_keys(CatalogItem& item);

// Parse optional prefix filter ('@', '#', '!', '$') and rank catalog items
struct QuerySpec {
    FilterMode   mode = FilterMode::All;
    std::wstring clean_query;
};

QuerySpec parse_query_prefix(std::wstring_view raw_query, FilterMode ui_chip_mode = FilterMode::All);

std::vector<RankedResult> rank_catalog(
    const std::vector<CatalogItem>& items,
    std::wstring_view raw_query,
    FilterMode ui_chip_mode,
    const std::unordered_map<std::wstring, uint32_t>& mru_ranks,
    size_t max_results = 128);

// Folder classification & collapsible hierarchy builder (used when query is empty)
struct FolderGroupSpec {
    std::wstring key;
    std::wstring title;
    int          tier             = 0; // 0=FilterEffect, 1=Object/Cam/Scene, 2=Preset, 3=NativePlugin
    int          sub_order        = 50;
    ItemKind     kind             = ItemKind::FilterEffect;
    bool         default_expanded = false;
};

FolderGroupSpec classify_item_folder(const CatalogItem& item);

// Build flat DisplayRow list (folder headers + expanded children) for empty-query browsing.
// Respects FilterMode, places FilterEffect folders first and NativePlugin ("原生插件") LAST & collapsed by default.
std::vector<DisplayRow> build_folder_display_rows(
    const std::vector<CatalogItem>& items,
    FilterMode mode,
    const std::unordered_map<std::wstring, bool>& expand_overrides,
    const std::unordered_map<std::wstring, uint32_t>& mru_ranks,
    size_t* out_total_items = nullptr);

} // namespace qfx

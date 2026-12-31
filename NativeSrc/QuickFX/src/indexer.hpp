#pragma once

#include "quickfx_types.hpp"

#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

struct EDIT_HANDLE;
struct CONFIG_HANDLE;

namespace qfx {

struct LocalizationMap {
    std::unordered_map<std::wstring, std::wstring> zh_names;   // Active language (Chinese preferred)
    std::unordered_map<std::wstring, std::wstring> en_names;   // English fallback names
    std::unordered_map<std::wstring, std::wstring> tips;       // [Tips.<name>] effect.name
};

class CatalogIndex {
public:
    // Resolve candidate AviUtl2 data roots (config app_data_path, DLL grandparent, C:\ProgramData\aviutl2)
    static std::vector<std::filesystem::path> resolve_data_roots(
        const std::wstring& config_app_data,
        const std::wstring& dll_module_path);

    // Detect active language from <root>\aviutl2.ini [Translate] Language=...
    static std::wstring detect_active_language(const std::vector<std::filesystem::path>& roots);

    // Parse a single .aul2 file into target maps (fast zero-copy line scanner)
    static void parse_aul2_file(
        const std::filesystem::path& file_path,
        std::unordered_map<std::wstring, std::wstring>& names_out,
        std::unordered_map<std::wstring, std::wstring>* tips_out = nullptr);

    // Rebuild full catalog from disk roots + optional live AviUtl2 host enumeration
    void rebuild(
        const std::vector<std::filesystem::path>& roots,
        EDIT_HANDLE* edit_handle = nullptr,
        const std::wstring& language_override = L"",
        bool show_hidden = false);

    // Fast preset-only rescan (e.g. right after saving a new .object preset)
    void refresh_presets_only(const std::vector<std::filesystem::path>& roots);

    // Record an MRU hit for an effect/preset
    void record_mru(const std::wstring& effect_name);

    const std::vector<CatalogItem>& items() const noexcept { return items_; }
    const IndexStats& stats() const noexcept { return stats_; }
    const std::unordered_map<std::wstring, uint32_t>& mru_ranks() const noexcept { return mru_ranks_; }
    const std::vector<std::filesystem::path>& last_roots() const noexcept { return last_roots_; }

    // Sanitize user-entered preset filename & save UTF-8 .object file to <root>\Alias\Aul2Box\<name>.object
    static std::wstring sanitize_preset_filename(std::wstring_view raw_name);
    static bool save_object_alias_file(
        const std::filesystem::path& data_root,
        std::wstring_view preset_name,
        std::string_view utf8_alias_content,
        std::filesystem::path& out_saved_path);

    // Read UTF-8 .object file content (stripping UTF-8 BOM if present)
    static bool read_utf8_file(const std::filesystem::path& file_path, std::string& out_bytes);

private:
    void load_localizations(
        const std::vector<std::filesystem::path>& roots,
        const std::wstring& active_lang,
        LocalizationMap& loc);

    void scan_script_directory(
        const std::filesystem::path& script_dir,
        const LocalizationMap& loc,
        std::unordered_map<std::wstring, size_t>& seen_by_key);

    void scan_script_file(
        const std::filesystem::path& file_path,
        ItemKind kind,
        const LocalizationMap& loc,
        std::unordered_map<std::wstring, size_t>& seen_by_key);

    void scan_preset_directory(
        const std::filesystem::path& base_dir,
        const std::wstring& root_tag,
        std::unordered_map<std::wstring, size_t>& seen_preset_stems);

    void merge_host_effects(
        EDIT_HANDLE* edit_handle,
        const LocalizationMap& loc,
        std::unordered_map<std::wstring, size_t>& seen_by_key);

    void append_builtin_and_native_fallbacks(
        const LocalizationMap& loc,
        const std::wstring& active_lang,
        std::unordered_map<std::wstring, size_t>& seen_by_key);

    void recompute_stats(double elapsed_ms);

    std::vector<CatalogItem>                   items_;
    bool                                       show_hidden_ = false;
    IndexStats                                 stats_;
    std::unordered_map<std::wstring, uint32_t> mru_ranks_;
    uint32_t                                   mru_counter_ = 0;
    std::vector<std::filesystem::path>         last_roots_;
};

} // namespace qfx

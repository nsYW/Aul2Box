#pragma once

#include <Windows.h>
#include <algorithm>
#include <string>
#include <string_view>

// An import format, not a general file reader. Only numerical transform
// statements and control defaults can cross the script-module boundary.
// The Particle script still parses these as data with its bounded grammar.
namespace gfxcore::particle_animation {

constexpr DWORD max_bytes = 32 * 1024;

inline bool read_local(const char* path, std::string& data) {
    if (!path) return false;
    const int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, nullptr, 0);
    if (count < 8 || count > 32760) return false;
    std::wstring full(count, L'\0');
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, full.data(), count)) return false;
    full.pop_back();
    std::replace(full.begin(), full.end(), L'/', L'\\');
    if (!((full[0] >= L'A' && full[0] <= L'Z') || (full[0] >= L'a' && full[0] <= L'z')) ||
        full[1] != L':' || full[2] != L'\\' || full.find_first_of(L":*?<>|\"", 3) != full.npos) return false;
    const auto ext = full.rfind(L'.');
    if (ext == full.npos || (_wcsicmp(full.c_str()+ext, L".anm2") &&
        _wcsicmp(full.c_str()+ext, L".anm") && _wcsicmp(full.c_str()+ext, L".txt"))) return false;
    const auto drive = GetDriveTypeW(full.substr(0,3).c_str());
    if (drive != DRIVE_FIXED && drive != DRIVE_REMOVABLE) return false;

    const auto is_cloud_reparse = [](const std::wstring& p) noexcept {
        WIN32_FIND_DATAW fd{};
        HANDLE h = FindFirstFileW(p.c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE) return false;
        FindClose(h);
        return (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0 &&
               (fd.dwReserved0 & 0xFFFF0FFFu) == 0x9000001Au;
    };

    // Use the literal local namespace, including for long Unicode paths.
    // Refuse dot components, NTFS streams, symlinks and junctions; allow OneDrive Cloud Files.
    full.insert(0, L"\\\\?\\");
    bool leaf_cloud = false;
    for (size_t start = 7;;) {
        const size_t end = full.find(L'\\', start);
        const size_t limit = end == full.npos ? full.size() : end;
        if (limit == start || full[limit-1] == L'.' || full[limit-1] == L' ') return false;
        const std::wstring prefix = full.substr(0, limit);
        const DWORD attr = GetFileAttributesW(prefix.c_str());
        if (attr == INVALID_FILE_ATTRIBUTES) return false;
        if (attr & FILE_ATTRIBUTE_REPARSE_POINT) {
            if (!is_cloud_reparse(prefix)) return false;
            if (end == full.npos) leaf_cloud = true;
        }
        if (end == full.npos) break;
        start = end + 1;
    }
    struct LocalFile {
        HANDLE h;
        ~LocalFile() { if (h != INVALID_HANDLE_VALUE) CloseHandle(h); }
    } file{CreateFileW(full.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                       leaf_cloud ? FILE_ATTRIBUTE_NORMAL : FILE_FLAG_OPEN_REPARSE_POINT, nullptr)};
    BY_HANDLE_FILE_INFORMATION info{};
    if (file.h == INVALID_HANDLE_VALUE || GetFileType(file.h) != FILE_TYPE_DISK ||
        !GetFileInformationByHandle(file.h, &info) || !info.nFileSizeLow || info.nFileSizeHigh ||
        info.nFileSizeLow > max_bytes || info.nNumberOfLinks != 1 ||
        (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ||
        ((info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) && !leaf_cloud)) return false;
    std::wstring final_path(full.size()+1, L'\0');
    if (GetFinalPathNameByHandleW(file.h, final_path.data(), static_cast<DWORD>(final_path.size()), 0)
        != full.size() || CompareStringOrdinal(final_path.c_str(), -1, full.c_str(), -1, TRUE) != CSTR_EQUAL)
        return false;
    data.resize(info.nFileSizeLow);
    DWORD bytes = 0;
    return ReadFile(file.h, data.data(), info.nFileSizeLow, &bytes, nullptr) &&
           bytes == info.nFileSizeLow && data.find('\0') == data.npos;
}

inline std::string_view trim(std::string_view s) {
    const auto first = s.find_first_not_of(" \t");
    return first == s.npos ? std::string_view{} : s.substr(first, s.find_last_not_of(" \t")-first+1);
}

inline bool transform(std::string_view lhs) {
    return lhs == "obj.ox" || lhs == "obj.oy" || lhs == "obj.oz" ||
           lhs == "obj.x" || lhs == "obj.y" || lhs == "obj.z" ||
           lhs == "obj.rx" || lhs == "obj.ry" || lhs == "obj.rz" ||
           lhs == "obj.zoom" || lhs == "obj.alpha" || lhs == "obj.aspect";
}

constexpr char identifiers[] = "_abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";

inline bool import_line(std::string_view line, std::string& out, bool& changed) {
    // Normalize numerical Script2 tables and V1 dialog defaults. Names and
    // decimal literals only. Never forward labels or execute dialog code.
    if (line.substr(0, 8) == "--value@" || line.substr(0, 9) == "--dialog:") {
        const bool dialog = line[2] == 'd';
        const auto colon = line.find(':');
        if (colon == line.npos) return false;
        for (auto rest = line.substr(colon+1); !rest.empty();) {
            const auto end = rest.find(';');
            auto field = trim(rest.substr(0,end));
            if (field.empty()) break;
            if (!dialog && end != rest.npos) return false;
            rest = end == rest.npos ? std::string_view{} : rest.substr(end+1);
            const auto comma = field.find(',');
            if (comma == field.npos) return false;
            auto value = trim(field.substr(comma+1));
            auto key = line.substr(8,colon-8);
            if (dialog) {
                if (value.substr(0,6) != "local ") return false;
                const auto eq = value.find('=');
                if (eq == value.npos) return false;
                key = trim(value.substr(6,eq-6));
                value = trim(value.substr(eq+1));
            }
            if (key.empty() || key.find_first_not_of(identifiers) != key.npos ||
                value.empty() || value.find_first_not_of("0123456789eE+-,.{} \t") != value.npos)
                return false;
            out.append("--value@").append(key).append(":,").append(value).push_back('\n');
        }
        return true;
    }
    if (line.substr(0, 7) == "--track" || line.substr(0, 7) == "--check") {
        const auto colon = line.find(':');
        const auto comma = line.find(',', colon);
        if (colon == line.npos || comma == line.npos) return false;
        auto key = line.substr(7, colon-7);
        if (!key.empty() && key.front() == '@') key.remove_prefix(1);
        const auto values = line.substr(comma);
        if (key.empty() || key.find_first_not_of(identifiers) != key.npos ||
            values.find_first_not_of("0123456789eE+-,. \t") != values.npos) return false;
        // UI labels may be CP932. They never enter the UTF-8 module result.
        out.append(line.substr(0, colon+1)).append(values).push_back('\n');
        return true;
    }
    line = trim(line.substr(0, line.find("--")));
    if (line.empty()) return true;
    if (line.find_first_not_of("_abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789"
                               " \t.+-*/^%(),;=<>~[]") != line.npos) return false;
    for (auto rest = line; !rest.empty();) {
        const auto split = rest.find(';');
        auto term = trim(rest.substr(0, split));
        rest = split == rest.npos ? std::string_view{} : rest.substr(split+1);
        if (term.empty() || term == "return" || term == "else" || term == "end" ||
            term.substr(0,22) == "function particle_anm(" ||
            ((term.substr(0,2) == "if" || term.substr(0,6) == "elseif") &&
             term.size() > 5 && term.substr(term.size()-4) == "then")) continue;
        if (term.substr(0,6) == "local ") term = trim(term.substr(6));
        const auto eq = term.find('=');
        if (eq == term.npos || eq+1 == term.size() || term[eq+1] == '=') return false;
        const auto lhs = trim(term.substr(0,eq));
        if (transform(lhs)) changed = true;
        else {
            const auto sep = lhs.find(',');
            const auto first = trim(lhs.substr(0,sep));
            if (first.empty() || first.find_first_not_of(identifiers) != first.npos) return false;
            if (sep != lhs.npos) {
                const auto second = trim(lhs.substr(sep+1));
                if (second.empty() || second.find_first_not_of(identifiers) != second.npos ||
                    trim(term.substr(eq+1)).substr(0,10) != "math.modf(") return false;
            }
        }
    }
    out.append(line).push_back('\n');
    return true;
}

inline std::string load(const char* path) {
    std::string data;
    if (!read_local(path, data)) return {};
    std::string_view src(data);
    if (src.substr(0,3) == "\xef\xbb\xbf") src.remove_prefix(3);
    std::string out;
    bool valid = true, changed = false, any = false;
    size_t section = 0;
    auto finish = [&] {
        if (!valid) {
            // Keep numbering when an unrelated section uses unsupported Lua.
            out.resize(section);
            out.append("!\n");
        } else if (changed) any = true;
    };
    while (!src.empty()) {
        const size_t end = src.find_first_of("\r\n");
        auto line = trim(src.substr(0, end));
        src.remove_prefix(end == src.npos ? src.size() : end+1);
        if (line.empty()) continue;
        if (line.front() == '@') {
            if (!section && !valid) return {};
            finish();
            out.append("@\n");
            section = out.size();
            valid = true;
            changed = false;
        } else if (valid) valid = import_line(line, out, changed);
    }
    finish();
    if (!any || out.size() > max_bytes) return {};
    return out;
}

} // namespace gfxcore::particle_animation

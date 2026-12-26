#pragma once

#include <algorithm>
#include <cwchar>
#include <initializer_list>
#include <string>
#include <string_view>

#include "cache2.h"

namespace sopt {

enum class MediaKind { unknown, image, audio, video };

// A single container may be used by separate audio and video objects.
// Prefer the role of the source object, even for extensionless input.
inline MediaKind prewarm_kind(const wchar_t* effect, const std::wstring& path) {
    const std::wstring_view name = effect ? effect : L"";
    if (name == L"音声ファイル") return MediaKind::audio;
    if (name == L"画像ファイル") return MediaKind::image;

    const auto pos = path.find_last_of(L"./\\");
    if (pos == std::wstring::npos || path[pos] != L'.' || pos + 1 == path.size()) {
        return name == L"動画ファイル" ? MediaKind::video : MediaKind::unknown;
    }
    const wchar_t* ext = path.c_str() + pos + 1;
    auto matches = [ext](std::initializer_list<const wchar_t*> types) {
        return std::any_of(types.begin(), types.end(), [ext](const wchar_t* type) {
            return _wcsicmp(ext, type) == 0;
        });
    };
    if (matches({L"wav", L"wave", L"mp3", L"flac", L"aac", L"m4a", L"ogg", L"opus",
                 L"wma", L"aif", L"aiff", L"ac3", L"alac", L"mka", L"w64", L"weba"}))
        return MediaKind::audio;
    if (matches({L"png", L"jpg", L"jpeg", L"webp", L"bmp", L"tga", L"tif", L"tiff"}))
        return MediaKind::image;
    if (name == L"動画ファイル" ||
        matches({L"avi", L"mp4", L"mov", L"mkv", L"webm", L"m4v", L"wmv", L"mpg",
                 L"mpeg", L"ts", L"mts", L"m2ts", L"flv", L"mxf", L"ogv"}))
        return MediaKind::video;
    // Custom scripts also expose ファイル for data files and lookup tables.
    return MediaKind::unknown;
}

inline bool prewarm_file(CACHE_HANDLE& cache, MediaKind kind, const wchar_t* path) {
    switch (kind) {
    case MediaKind::image:
        return cache.get_image_file_cache && cache.get_image_file_cache(path);
    case MediaKind::audio: {
        AUDIO_INFO info{};
        return cache.get_audio_file_info && cache.get_audio_file_info(path, &info, sizeof(info));
    }
    case MediaKind::video: {
        VIDEO_INFO info{};
        return cache.get_video_file_info && cache.get_video_file_info(path, &info, sizeof(info));
    }
    default:
        return false;
    }
}

} // namespace sopt

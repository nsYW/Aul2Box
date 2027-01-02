#include "indexer.hpp"
#include "pinyin_fuzzy.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <plugin2.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>

namespace qfx {

namespace fs = std::filesystem;

namespace {

bool read_file_fast(const fs::path& p, std::string& out) {
    HANDLE h = CreateFileW(
        p.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;

    LARGE_INTEGER sz{};
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart < 0 || sz.QuadPart > 32 * 1024 * 1024) {
        CloseHandle(h);
        return false;
    }

    out.resize(static_cast<size_t>(sz.QuadPart));
    size_t total = 0;
    bool read_ok = true;
    while (total < out.size()) {
        const DWORD chunk = static_cast<DWORD>(std::min<size_t>(out.size() - total, 4 * 1024 * 1024));
        DWORD rd = 0;
        if (!ReadFile(h, out.data() + total, chunk, &rd, nullptr)) {
            read_ok = false;
            break;
        }
        if (rd == 0) {
            break;
        }
        total += rd;
    }
    CloseHandle(h);
    if (!read_ok) {
        out.clear();
        return false;
    }
    out.resize(total);

    // Strip UTF-8 BOM if present
    if (out.size() >= 3 &&
        static_cast<unsigned char>(out[0]) == 0xEF &&
        static_cast<unsigned char>(out[1]) == 0xBB &&
        static_cast<unsigned char>(out[2]) == 0xBF) {
        out.erase(0, 3);
    }
    return true;
}

bool write_new_preset(fs::path& target, std::string_view bytes) {
    static std::atomic<uint64_t> s_tmp_seq{ 0 };
    std::error_code ec;
    fs::create_directories(target.parent_path(), ec);

    fs::path tmp;
    HANDLE h = INVALID_HANDLE_VALUE;
    for (int attempt = 0; attempt < 16; ++attempt) {
        const uint64_t seq = s_tmp_seq.fetch_add(1, std::memory_order_relaxed);
        tmp = target;
        tmp += L"." + std::to_wstring(GetCurrentProcessId()) + L"." +
            std::to_wstring(GetCurrentThreadId()) + L"." + std::to_wstring(seq) + L".tmp";
        h = CreateFileW(
            tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h != INVALID_HANDLE_VALUE) break;
        const DWORD err = GetLastError();
        if (err != ERROR_FILE_EXISTS && err != ERROR_ALREADY_EXISTS) return false;
    }
    if (h == INVALID_HANDLE_VALUE) return false;

    size_t written = 0;
    bool ok = true;
    while (written < bytes.size()) {
        const DWORD chunk = static_cast<DWORD>(std::min<size_t>(bytes.size() - written, 4 * 1024 * 1024));
        DWORD wr = 0;
        if (!WriteFile(h, bytes.data() + written, chunk, &wr, nullptr) || wr == 0) {
            ok = false;
            break;
        }
        written += wr;
    }
    ok = ok && FlushFileBuffers(h);
    CloseHandle(h);

    if (!ok) {
        DeleteFileW(tmp.c_str());
        return false;
    }
    // QuickFX only offers Save, without an overwrite prompt. Keep existing aliases
    // intact even if two names become identical after sanitization.
    const fs::path base = target.parent_path() / target.stem();
    for (unsigned suffix = 1; suffix <= 10000; ++suffix) {
        if (suffix > 1) {
            target = base.wstring() + L" (" + std::to_wstring(suffix) + L").object";
        }
        if (MoveFileExW(tmp.c_str(), target.c_str(), MOVEFILE_WRITE_THROUGH)) return true;
        const DWORD err = GetLastError();
        if (err != ERROR_ALREADY_EXISTS && err != ERROR_FILE_EXISTS) break;
    }
    DeleteFileW(tmp.c_str());
    return false;
}

bool starts_with_sv(std::string_view s, std::string_view prefix) noexcept {
    return s.size() >= prefix.size() && s.compare(0, prefix.size(), prefix) == 0;
}

bool iequals_w(std::wstring_view a, std::wstring_view b) noexcept {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        wchar_t ca = a[i];
        wchar_t cb = b[i];
        if (ca >= L'A' && ca <= L'Z') ca = static_cast<wchar_t>(ca - L'A' + L'a');
        if (cb >= L'A' && cb <= L'Z') cb = static_cast<wchar_t>(cb - L'A' + L'a');
        if (ca != cb) return false;
    }
    return true;
}

bool is_internal_hidden_effect(std::wstring_view name) noexcept {
    if (name.find(L"::Dispatch") != std::wstring_view::npos) return true;
    if (name == L"GfxCore Layer Output") return true;
    if (name == L"GfxCore HDR Radiance GI" || name == L"GfxCore HDR Cinematic Post") return true;
    if (name == L"ColorIO GPU Scopes" || name == L"ColorIO ACES & Log Grading") return true;
    if (name == L"CompKit Flow Retime & Datamosh" || name == L"CompKit IBK Pro Chroma Keyer" ||
        name == L"CompKit Optical Flares" || name == L"CompKit Z-Defocus") return true;
    if (name == L"Mesh3D Scene Light" || name == L"Mesh3D Scene Material") return true;
    if (name == L"ParticleFX GPU 1M Particles" || name == L"ParticleFX GPU Layer Dissolve" ||
        name == L"ParticleFX GPU 2D MLS-MPM") return true;
    if (name == L"SmartFX Joint Denoise") return true;
    if (name.size() >= 12 && name.compare(0, 12, L"PerfOpt Fast") == 0) return true;
    return false;
}

bool is_aul2box_native_plugin_name(std::wstring_view name) noexcept {
    static constexpr std::wstring_view kPrefixes[] = {
        L"AudioKit ",
        L"ColorIO ",
        L"CompKit ",
        L"GfxCore ",
        L"Mesh3D ",
        L"ParticleFX ",
        L"PerfOpt ",
        L"SmartFX ",
        L"TextVec ",
    };
    for (auto p : kPrefixes) {
        if (name.size() >= p.size() && name.compare(0, p.size(), p) == 0) return true;
    }
    return false;
}

std::wstring translate_category_label(
    const std::wstring& raw_label,
    const LocalizationMap& loc)
{
    if (raw_label.empty()) return {};
    auto it = loc.zh_names.find(raw_label);
    if (it != loc.zh_names.end() && !it->second.empty()) {
        return it->second;
    }
    // Try translating each backslash segment independently
    std::wstring out;
    size_t pos = 0;
    while (pos <= raw_label.size()) {
        const size_t sep = raw_label.find(L'\\', pos);
        const std::wstring seg = (sep == std::wstring::npos)
            ? raw_label.substr(pos)
            : raw_label.substr(pos, sep - pos);
        if (!out.empty()) out.push_back(L'\\');
        auto sit = loc.zh_names.find(seg);
        if (sit != loc.zh_names.end() && !sit->second.empty()) {
            out += sit->second;
        } else {
            out += seg;
        }
        if (sep == std::wstring::npos) break;
        pos = sep + 1;
    }
    return out;
}

void apply_localization_to_item(CatalogItem& item, const LocalizationMap& loc) {
    auto zit = loc.zh_names.find(item.effect_name);
    if (zit != loc.zh_names.end() && !zit->second.empty()) {
        item.display_zh = zit->second;
    } else if (item.display_zh.empty()) {
        // Strip @Pack suffix for cleaner fallback display if untranslated
        const size_t at_pos = item.effect_name.find(L'@');
        item.display_zh = (at_pos != std::wstring::npos && at_pos > 0)
            ? item.effect_name.substr(0, at_pos)
            : item.effect_name;
    }

    auto eit = loc.en_names.find(item.effect_name);
    if (eit != loc.en_names.end() && !eit->second.empty()) {
        item.display_en = eit->second;
    }

    auto tit = loc.tips.find(item.effect_name);
    if (tit != loc.tips.end() && !tit->second.empty()) {
        item.tooltip = tit->second;
    }

    if (!item.category.empty()) {
        item.category = translate_category_label(item.category, loc);
    }
}

std::wstring collapse_tooltip_one_line(std::wstring_view raw) {
    std::wstring out;
    out.reserve(std::min<size_t>(raw.size(), 160));
    for (size_t i = 0; i < raw.size() && out.size() < 150; ++i) {
        if (raw[i] == L'\\' && i + 1 < raw.size() && raw[i + 1] == L'n') {
            out.push_back(L' ');
            ++i;
            continue;
        }
        if (raw[i] == L'\r' || raw[i] == L'\n') {
            out.push_back(L' ');
            continue;
        }
        out.push_back(raw[i]);
    }
    return trim_ws(out);
}

struct BuiltinSpec {
    const wchar_t* effect_name;
    const wchar_t* fallback_zh;
    const wchar_t* fallback_en;
    const wchar_t* category;
    ItemKind       kind;
    bool           is_input;
};

constexpr BuiltinSpec kBuiltinAndNativeSpecs[] = {
    // Core AviUtl2 built-in filter effects
    { L"ぼかし", L"模糊", L"Blur", L"内置\\模糊", ItemKind::FilterEffect, false },
    { L"レンズブラー", L"镜头模糊", L"Lens Blur", L"内置\\模糊", ItemKind::FilterEffect, false },
    { L"放射ブラー", L"放射模糊", L"Radial Blur", L"内置\\模糊", ItemKind::FilterEffect, false },
    { L"方向ブラー", L"方向模糊", L"Directional Blur", L"内置\\模糊", ItemKind::FilterEffect, false },
    { L"境界ぼかし", L"边缘模糊", L"Edge Blur", L"内置\\模糊", ItemKind::FilterEffect, false },
    { L"モーションブラー", L"运动模糊", L"Motion Blur", L"内置\\模糊", ItemKind::FilterEffect, false },
    { L"グロー", L"辉光", L"Glow", L"内置\\光效", ItemKind::FilterEffect, false },
    { L"発光", L"发光", L"Light Emission", L"内置\\光效", ItemKind::FilterEffect, false },
    { L"閃光", L"闪光", L"Flash", L"内置\\光效", ItemKind::FilterEffect, false },
    { L"拡散光", L"扩散光", L"Diffuse Light", L"内置\\光效", ItemKind::FilterEffect, false },
    { L"色調補正", L"色调修正", L"Color Correction", L"内置\\调色", ItemKind::FilterEffect, false },
    { L"拡張色調補正", L"扩展色调修正", L"Extended Color Correction", L"内置\\调色", ItemKind::FilterEffect, false },
    { L"グラデーション", L"渐变", L"Gradient", L"内置\\调色", ItemKind::FilterEffect, false },
    { L"グラデーションマップ", L"渐变映射", L"Gradient Map", L"内置\\调色", ItemKind::FilterEffect, false },
    { L"単色化", L"单色化", L"Monochromatic", L"内置\\调色", ItemKind::FilterEffect, false },
    { L"色ずれ", L"RGB分离", L"Color Shift", L"内置\\风格", ItemKind::FilterEffect, false },
    { L"縁取り", L"描边", L"Border", L"内置\\装饰", ItemKind::FilterEffect, false },
    { L"ドロップシャドウ", L"投影", L"Drop Shadow", L"内置\\装饰", ItemKind::FilterEffect, false },
    { L"凸エッジ", L"边缘斜面", L"Bevel Edge", L"内置\\装饰", ItemKind::FilterEffect, false },
    { L"クリッピング", L"裁剪遮罩", L"Clipping", L"内置\\遮罩", ItemKind::FilterEffect, false },
    { L"斜めクリッピング", L"斜向裁剪", L"Diagonal Clipping", L"内置\\遮罩", ItemKind::FilterEffect, false },
    { L"マスク", L"遮罩", L"Mask", L"内置\\遮罩", ItemKind::FilterEffect, false },
    { L"クロマキー", L"色度键", L"Chroma Key", L"内置\\抠像", ItemKind::FilterEffect, false },
    { L"ルミナンスキー", L"亮度键", L"Luminance Key", L"内置\\抠像", ItemKind::FilterEffect, false },
    { L"カラーキー", L"色键", L"Color Key", L"内置\\抠像", ItemKind::FilterEffect, false },
    { L"リサイズ", L"尺寸调整", L"Resize", L"内置\\变换", ItemKind::FilterEffect, false },
    { L"シャープ", L"锐化", L"Sharpen", L"内置\\处理", ItemKind::FilterEffect, false },
    { L"ノイズ", L"噪波", L"Noise", L"内置\\风格", ItemKind::FilterEffect, false },
    { L"モザイク", L"马赛克", L"Mosaic", L"内置\\风格", ItemKind::FilterEffect, false },
    { L"波紋", L"波纹", L"Ripple", L"内置\\变形", ItemKind::FilterEffect, false },
    { L"ラスター", L"光栅", L"Raster", L"内置\\变形", ItemKind::FilterEffect, false },
    { L"極座標変換", L"极坐标变换", L"Polar Transform", L"内置\\变形", ItemKind::FilterEffect, false },
    { L"ディスプレイスメントマップ", L"置换映射", L"Displacement Map", L"内置\\变形", ItemKind::FilterEffect, false },
    { L"フェード", L"淡化", L"Fade", L"内置\\动画", ItemKind::FilterEffect, false },
    { L"ワイプ", L"擦除", L"Wipe", L"内置\\动画", ItemKind::FilterEffect, false },
    { L"振動", L"振动", L"Vibration", L"内置\\动画", ItemKind::FilterEffect, false },
    { L"オフスクリーン描画", L"离屏渲染", L"Offscreen Draw", L"内置\\渲染", ItemKind::FilterEffect, false },
    { L"画像ループ", L"图像拼贴", L"Image Loop", L"内置\\排列", ItemKind::FilterEffect, false },
    { L"オブジェクト分割", L"物件分割", L"Object Split", L"内置\\排列", ItemKind::FilterEffect, false },
    { L"領域拡張", L"区域扩展", L"Extend Region", L"内置\\变换", ItemKind::FilterEffect, false },
    { L"座標", L"坐标", L"Position", L"内置\\变换", ItemKind::FilterEffect, false },
    { L"拡大率", L"缩放率", L"Zoom", L"内置\\变换", ItemKind::FilterEffect, false },
    { L"透明度", L"透明度", L"Alpha", L"内置\\变换", ItemKind::FilterEffect, false },
    { L"回転", L"旋转", L"Rotation", L"内置\\变换", ItemKind::FilterEffect, false },

    // Core AviUtl2 built-in input / control objects
    { L"テキスト", L"文本", L"Text", L"内置\\物件", ItemKind::CustomObject, true },
    { L"図形", L"图形", L"Figure", L"内置\\物件", ItemKind::CustomObject, true },
    { L"フィルタオブジェクト", L"滤镜物件 (调整层)", L"Filter Object", L"内置\\控制", ItemKind::CustomObject, true },
    { L"グループ制御", L"组控制", L"Group Control", L"内置\\控制", ItemKind::CustomObject, true },
    { L"カメラ制御", L"摄像机控制", L"Camera Control", L"内置\\摄像机", ItemKind::Camera, true },
    { L"シーン", L"合成场景", L"Scene", L"内置\\物件", ItemKind::CustomObject, true },
    { L"フレームバッファ", L"帧缓存", L"Frame Buffer", L"内置\\物件", ItemKind::CustomObject, true },
    { L"音声波形表示", L"显示音频波形", L"Audio Waveform", L"内置\\音频", ItemKind::CustomObject, true },
    { L"シーンチェンジ", L"转场效果", L"Scene Change", L"内置\\转场", ItemKind::Scene, true },

    // Aul2Box Native Plugins (.aux2)
    { L"ColorIO ACES & Log Grading", L"ColorIO ACES 2.0 电影调色", L"ColorIO ACES & Log Grading", L"调色与读写", ItemKind::NativePlugin, false },
    { L"ColorIO Curves & Wheels", L"色调曲线与三色轮", L"ColorIO Curves & Wheels", L"调色与读写", ItemKind::NativePlugin, false },
    { L"ColorIO GPU Scopes", L"ColorIO GPU 示波器", L"ColorIO GPU Scopes", L"调色与读写", ItemKind::NativePlugin, false },
    { L"CompKit RSMB Motion Blur", L"CompKit 光流运动模糊 (RSMB)", L"CompKit RSMB Motion Blur", L"混合与光流", ItemKind::NativePlugin, false },
    { L"CompKit Flow Retime & Datamosh", L"CompKit 光流变速与故障艺术", L"CompKit Flow Retime & Datamosh", L"混合与光流", ItemKind::NativePlugin, false },
    { L"CompKit Temporal Denoise & Deflicker", L"CompKit 时域降噪与去闪烁", L"CompKit Temporal Denoise & Deflicker", L"混合与光流", ItemKind::NativePlugin, false },
    { L"CompKit Planar Stabilizer", L"CompKit 平面防抖稳定器", L"CompKit Planar Stabilizer", L"混合与光流", ItemKind::NativePlugin, false },
    { L"CompKit IBK Pro Chroma Keyer", L"CompKit IBK 专业色键抠像", L"CompKit IBK Pro Chroma Keyer", L"混合与光流", ItemKind::NativePlugin, false },
    { L"CompKit Bezier Roto Mask", L"CompKit 贝塞尔遮罩 (Roto)", L"CompKit Bezier Roto Mask", L"混合与光流", ItemKind::NativePlugin, false },
    { L"CompKit 4-Point Planar Tracker", L"CompKit 四点平面追踪", L"CompKit 4-Point Planar Tracker", L"混合与光流", ItemKind::NativePlugin, false },
    { L"CompKit Optical Flares", L"CompKit 光学镜头耀斑", L"CompKit Optical Flares", L"混合与光流", ItemKind::NativePlugin, false },
    { L"CompKit Z-Defocus", L"CompKit 景深散景 (Z-Defocus)", L"CompKit Z-Defocus", L"混合与光流", ItemKind::NativePlugin, false },
    { L"GfxCore HDR Radiance GI", L"GfxCore HDR 辐射全局光照", L"GfxCore HDR Radiance GI", L"GfxCore", ItemKind::NativePlugin, false },
    { L"GfxCore HDR Cinematic Post", L"GfxCore HDR 电影后期管线", L"GfxCore HDR Cinematic Post", L"GfxCore", ItemKind::NativePlugin, false },
    { L"Mesh3D PBR Model", L"Mesh3D PBR 三维模型", L"Mesh3D PBR Model", L"3D渲染", ItemKind::NativePlugin, true },
    { L"Mesh3D Scene", L"Mesh3D 光追场景合成", L"Mesh3D Scene", L"3D渲染", ItemKind::NativePlugin, false },
    { L"ParticleFX GPU 1M Particles", L"ParticleFX GPU 百万粒子", L"ParticleFX GPU 1M Particles", L"粒子系统", ItemKind::NativePlugin, true },
    { L"ParticleFX GPU Layer Dissolve", L"ParticleFX 图层粒子消散", L"ParticleFX GPU Layer Dissolve", L"粒子系统", ItemKind::NativePlugin, false },
    { L"ParticleFX 3D Volumetric Clouds", L"ParticleFX 3D 体积云", L"ParticleFX 3D Volumetric Clouds", L"粒子系统", ItemKind::NativePlugin, true },
    { L"ParticleFX 3D Volumetric Fire & Smoke", L"ParticleFX 3D 体积火焰与烟雾", L"ParticleFX 3D Volumetric Fire & Smoke", L"粒子系统", ItemKind::NativePlugin, false },
    { L"ParticleFX GPU 2D MLS-MPM", L"ParticleFX GPU 2D 流体模拟", L"ParticleFX GPU 2D MLS-MPM", L"粒子系统", ItemKind::NativePlugin, false },
    { L"SmartFX Anime4K-v4 SuperRes", L"SmartFX Anime4K 超分辨率", L"SmartFX Anime4K-v4 SuperRes", L"智能图像", ItemKind::NativePlugin, false },
    { L"SmartFX Depth & 3D Relight", L"SmartFX 深度估计与 3D 重打光", L"SmartFX Depth & 3D Relight", L"智能图像", ItemKind::NativePlugin, false },
    { L"SmartFX Smart Matting", L"SmartFX 智能边缘抠像", L"SmartFX Smart Matting", L"智能图像", ItemKind::NativePlugin, false },
    { L"SmartFX Joint Denoise", L"SmartFX 联合降噪", L"SmartFX Joint Denoise", L"智能图像", ItemKind::NativePlugin, false },
    { L"SmartFX RIFE Frame Interp", L"SmartFX 光流补帧", L"SmartFX RIFE Frame Interp", L"智能图像", ItemKind::NativePlugin, false },
    { L"SmartFX LaMa Inpaint", L"SmartFX 智能修复补全", L"SmartFX LaMa Inpaint", L"智能图像", ItemKind::NativePlugin, false },
    { L"TextVec SVG & Lottie", L"TextVec SVG 与 Lottie 矢量动画", L"TextVec SVG & Lottie", L"矢量与文字", ItemKind::NativePlugin, true },
    { L"TextVec Rich MTSDF Text", L"TextVec MTSDF 矢量文字", L"TextVec Rich MTSDF Text", L"矢量与文字", ItemKind::NativePlugin, true },
    { L"TextVec Shape Layer", L"TextVec 矢量形状图层", L"TextVec Shape Layer", L"矢量与文字", ItemKind::NativePlugin, true },
    { L"AudioKit Parametric EQ & Tilt", L"AudioKit 8 段参数均衡与频谱倾斜", L"AudioKit Parametric EQ & Tilt", L"音频处理", ItemKind::NativePlugin, false },
    { L"AudioKit Dynamics & LUFS", L"AudioKit 三段动态压缩与 LUFS 响度", L"AudioKit Dynamics & LUFS", L"音频处理", ItemKind::NativePlugin, false },
    { L"AudioKit Hadamard FDN Reverb", L"AudioKit Hadamard 混响", L"AudioKit Hadamard FDN Reverb", L"音频处理", ItemKind::NativePlugin, false },
    { L"AudioKit Pitch & Vocal Tools", L"AudioKit 变调与人声工具", L"AudioKit Pitch & Vocal Tools", L"音频处理", ItemKind::NativePlugin, false },
    { L"AudioKit Spectral De-Noise", L"AudioKit STFT 频谱降噪", L"AudioKit Spectral De-Noise", L"音频处理", ItemKind::NativePlugin, false },
};

} // namespace

std::vector<fs::path> CatalogIndex::resolve_data_roots(
    const std::wstring& config_app_data,
    const std::wstring& dll_module_path)
{
    std::vector<fs::path> candidates;
    auto push_unique = [&](const fs::path& p) {
        if (p.empty()) return;
        std::error_code ec;
        if (!fs::exists(p, ec) || !fs::is_directory(p, ec)) return;
        fs::path norm = fs::weakly_canonical(p, ec);
        if (ec) norm = p.lexically_normal();
        const std::wstring key = to_lower_copy(norm.wstring());
        for (const auto& existing : candidates) {
            if (to_lower_copy(existing.wstring()) == key) return;
        }
        candidates.push_back(std::move(norm));
    };

    if (!config_app_data.empty()) {
        push_unique(fs::path(config_app_data));
    }

    if (!dll_module_path.empty()) {
        // Expect <root>\Plugin\QuickFX\QuickFX.aux2 -> grandparent of parent
        fs::path p(dll_module_path);
        fs::path dir = p.parent_path();
        if (!dir.empty()) {
            fs::path p1 = dir.parent_path();
            if (!p1.empty()) {
                if (iequals_w(p1.filename().wstring(), L"Plugin")) {
                    push_unique(p1.parent_path());
                } else {
                    push_unique(p1);
                }
            }
        }
    }

    push_unique(fs::path(L"C:\\ProgramData\\aviutl2"));
    return candidates;
}

std::wstring CatalogIndex::detect_active_language(const std::vector<fs::path>& roots) {
    // 1. Check aviutl2.ini [Translate] Language=...
    for (const auto& root : roots) {
        const fs::path ini = root / L"aviutl2.ini";
        std::string content;
        if (!read_file_fast(ini, content)) continue;

        bool in_translate = false;
        size_t pos = 0;
        while (pos < content.size()) {
            size_t end = content.find('\n', pos);
            if (end == std::string::npos) end = content.size();
            std::string_view line = trim_sv(std::string_view(content).substr(pos, end - pos));
            pos = (end < content.size()) ? end + 1 : content.size();

            if (line.empty() || line[0] == ';') continue;
            if (line.front() == '[' && line.back() == ']') {
                in_translate = (line == "[Translate]");
                continue;
            }
            if (in_translate && starts_with_sv(line, "Language=")) {
                const std::string_view val = trim_sv(line.substr(9));
                if (!val.empty()) {
                    return utf8_to_wide(val);
                }
            }
        }
    }

    // 2. When aviutl2.ini has no [Translate] Language= entry, AviUtl2 is using its
    //    built-in Japanese default ("Default"). Do NOT force 简体中文!
    return L"Default";
}

void CatalogIndex::parse_aul2_file(
    const fs::path& file_path,
    std::unordered_map<std::wstring, std::wstring>& names_out,
    std::unordered_map<std::wstring, std::wstring>* tips_out)
{
    std::string content;
    if (!read_file_fast(file_path, content)) return;

    enum class SecKind { Other, Effect, Scoped, Tips };
    SecKind sec_kind = SecKind::Other;
    std::string_view current_section;
    std::string_view current_tip_target;

    size_t pos = 0;
    while (pos < content.size()) {
        size_t end = content.find('\n', pos);
        if (end == std::string::npos) end = content.size();
        std::string_view line = trim_sv(std::string_view(content).substr(pos, end - pos));
        pos = (end < content.size()) ? end + 1 : content.size();

        if (line.empty() || line[0] == ';') continue;

        if (line.front() == '[' && line.back() == ']') {
            current_section = line.substr(1, line.size() - 2);
            if (current_section == "Effect") {
                sec_kind = SecKind::Effect;
            } else if (starts_with_sv(current_section, "Tips.")) {
                sec_kind = SecKind::Tips;
                current_tip_target = current_section.substr(5);
            } else if (current_section == "Language" || current_section == "Menu" ||
                       current_section == "Message" || current_section == "Dialog" ||
                       current_section == "Name" || current_section == "Setup") {
                sec_kind = SecKind::Other;
            } else {
                sec_kind = SecKind::Scoped;
            }
            continue;
        }

        if (sec_kind == SecKind::Other) continue;

        const size_t eq = line.find('=');
        if (eq == std::string_view::npos || eq == 0) continue;

        const std::string_view key = line.substr(0, eq);
        const std::string_view val = line.substr(eq + 1);
        if (val.empty()) continue;

        if (sec_kind == SecKind::Effect) {
            names_out[utf8_to_wide(key)] = utf8_to_wide(val);
        } else if (sec_kind == SecKind::Scoped) {
            // AviUtl2 scoped rule: inside [<EffectName>], <EffectName>=<LocalizedTitle>
            if (key == current_section) {
                names_out[utf8_to_wide(key)] = utf8_to_wide(val);
            }
        } else if (sec_kind == SecKind::Tips && tips_out != nullptr) {
            if (key == "effect.name" && !current_tip_target.empty()) {
                (*tips_out)[utf8_to_wide(current_tip_target)] =
                    collapse_tooltip_one_line(utf8_to_wide(val));
            }
        }
    }
}

void CatalogIndex::load_localizations(
    const std::vector<fs::path>& roots,
    const std::wstring& active_lang,
    LocalizationMap& loc)
{
    auto collect_matching = [&](const std::wstring& prefix) {
        std::vector<fs::path> files;
        for (const auto& root : roots) {
            const fs::path lang_dir = root / L"Language";
            std::error_code ec;
            if (!fs::is_directory(lang_dir, ec)) continue;
            for (const auto& entry : fs::directory_iterator(lang_dir, ec)) {
                std::error_code item_ec;
                if (!entry.is_regular_file(item_ec) || item_ec) continue;
                const fs::path& p = entry.path();
                if (!iequals_w(p.extension().wstring(), L".aul2")) continue;
                const std::wstring stem = p.stem().wstring();
                if (iequals_w(stem, prefix) ||
                    (stem.size() > prefix.size() &&
                     iequals_w(std::wstring_view(stem).substr(0, prefix.size()), prefix) &&
                     stem[prefix.size()] == L'.')) {
                    files.push_back(p);
                }
            }
        }
        // Base file (<Lang>.aul2) first, then diff overlays (<Lang>.<Pack>.aul2) sorted
        std::sort(files.begin(), files.end(), [](const fs::path& a, const fs::path& b) {
            const auto sa = a.filename().wstring();
            const auto sb = b.filename().wstring();
            const size_t da = static_cast<size_t>(std::count(sa.begin(), sa.end(), L'.'));
            const size_t db = static_cast<size_t>(std::count(sb.begin(), sb.end(), L'.'));
            if (da != db) return da < db;
            return sa < sb;
        });
        return files;
    };

    // 1. Default fallback
    for (const auto& f : collect_matching(L"Default")) {
        parse_aul2_file(f, loc.zh_names, &loc.tips);
    }
    // 2. English names (always populated for English search queries!)
    for (const auto& f : collect_matching(L"English")) {
        parse_aul2_file(f, loc.en_names, nullptr);
    }
    // 3. Active language overlays (overrides Default)
    if (!active_lang.empty() && !iequals_w(active_lang, L"Default")) {
        for (const auto& f : collect_matching(active_lang)) {
            parse_aul2_file(f, loc.zh_names, &loc.tips);
        }
    }
}

void CatalogIndex::scan_script_file(
    const fs::path& file_path,
    ItemKind kind,
    const LocalizationMap& loc,
    std::unordered_map<std::wstring, size_t>& seen_by_key)
{
    std::string content;
    if (!read_file_fast(file_path, content)) return;

    const std::wstring filename = file_path.filename().wstring();
    const std::wstring stem     = file_path.stem().wstring();
    const bool is_multi_pack    = !stem.empty() && stem[0] == L'@';
    const std::wstring pack_tag = is_multi_pack ? stem.substr(1) : stem;

    auto commit_section = [&](const std::wstring& section_name,
                              const std::wstring& label,
                              const std::wstring& info,
                              bool hide_menu) {
        if (section_name.empty()) return;

        std::wstring effect_id = is_multi_pack
            ? (section_name + L"@" + pack_tag)
            : section_name;

        const std::wstring dedup_key = L"S:" + effect_id;
        if (seen_by_key.find(dedup_key) != seen_by_key.end()) return;
        if (hide_menu && !show_hidden_) {
            // Host enumeration must not reinsert a hidden section as a public effect.
            seen_by_key.emplace(dedup_key, std::wstring::npos);
            ++stats_.hidden_skipped;
            return;
        }

        CatalogItem item;
        item.effect_name     = std::move(effect_id);
        item.category        = label;
        item.tooltip         = collapse_tooltip_one_line(info);
        item.file_path       = file_path.wstring();
        item.kind            = kind;
        item.is_input_object = (kind == ItemKind::CustomObject || kind == ItemKind::Scene);

        apply_localization_to_item(item, loc);
        prepare_search_keys(item);

        seen_by_key[dedup_key] = items_.size();
        items_.push_back(std::move(item));
    };

    if (!is_multi_pack) {
        // Single-script file: scan header directives before first non-comment Lua line
        std::wstring label;
        std::wstring info;
        bool hide_menu = false;

        size_t pos = 0;
        size_t lines_scanned = 0;
        while (pos < content.size() && lines_scanned < 96) {
            size_t end = content.find('\n', pos);
            if (end == std::string::npos) end = content.size();
            std::string_view line = trim_sv(std::string_view(content).substr(pos, end - pos));
            pos = (end < content.size()) ? end + 1 : content.size();
            ++lines_scanned;

            if (line.empty()) continue;
            if (!starts_with_sv(line, "--")) break;
            if (starts_with_sv(line, "--[[")) break;

            if (line == "--hidemenu") {
                hide_menu = true;
            } else if (starts_with_sv(line, "--label:")) {
                label = utf8_to_wide(trim_sv(line.substr(8)));
            } else if (starts_with_sv(line, "--information:")) {
                info = utf8_to_wide(trim_sv(line.substr(14)));
            }
        }
        commit_section(stem, label, info, hide_menu);
        return;
    }

    // Multi-script @Pack.ext file: split by @SectionName at column 0 (ignoring --[=*[...]=*] blocks)
    bool in_section        = false;
    bool in_header         = false;
    bool in_block_comment  = false;
    std::string block_close_delim;
    std::wstring cur_name;
    std::wstring cur_label;
    std::wstring cur_info;
    bool cur_hide = false;

    size_t pos = 0;
    while (pos < content.size()) {
        size_t end = content.find('\n', pos);
        if (end == std::string::npos) end = content.size();
        std::string_view raw_line = std::string_view(content).substr(pos, end - pos);
        pos = (end < content.size()) ? end + 1 : content.size();

        // Strip trailing CR
        if (!raw_line.empty() && raw_line.back() == '\r') {
            raw_line.remove_suffix(1);
        }

        if (in_block_comment) {
            if (raw_line.find(block_close_delim) != std::string_view::npos) {
                in_block_comment = false;
                block_close_delim.clear();
            }
            continue;
        }

        // Track HLSL/Lua multiline comment blocks (--[[ ... ]], --[=[ ... ]=]) so '@' inside never triggers
        std::string_view trimmed_raw = trim_sv(raw_line);
        if (starts_with_sv(trimmed_raw, "--[")) {
            size_t eq_end = 3;
            while (eq_end < trimmed_raw.size() && trimmed_raw[eq_end] == '=') ++eq_end;
            if (eq_end < trimmed_raw.size() && trimmed_raw[eq_end] == '[') {
                std::string close_delim;
                close_delim.push_back(']');
                close_delim.append(eq_end - 3, '=');
                close_delim.push_back(']');
                if (trimmed_raw.find(close_delim, eq_end + 1) == std::string_view::npos) {
                    in_block_comment = true;
                    block_close_delim = std::move(close_delim);
                }
                in_header = false;
                continue;
            }
        }

        if (!raw_line.empty() && raw_line[0] == '@') {
            if (in_section) {
                commit_section(cur_name, cur_label, cur_info, cur_hide);
            }
            cur_name  = utf8_to_wide(trim_sv(raw_line.substr(1)));
            cur_label.clear();
            cur_info.clear();
            cur_hide  = false;
            in_section = !cur_name.empty();
            in_header  = in_section;
            continue;
        }

        if (!in_header) continue;

        std::string_view line = trim_sv(raw_line);
        if (line.empty()) continue;
        if (!starts_with_sv(line, "--")) {
            in_header = false;
            continue;
        }

        if (line == "--hidemenu") {
            cur_hide = true;
        } else if (starts_with_sv(line, "--label:")) {
            cur_label = utf8_to_wide(trim_sv(line.substr(8)));
        } else if (starts_with_sv(line, "--information:")) {
            cur_info = utf8_to_wide(trim_sv(line.substr(14)));
        }
    }

    if (in_section) {
        commit_section(cur_name, cur_label, cur_info, cur_hide);
    }
}

void CatalogIndex::scan_script_directory(
    const fs::path& script_dir,
    const LocalizationMap& loc,
    std::unordered_map<std::wstring, size_t>& seen_by_key)
{
    std::error_code ec;
    if (!fs::is_directory(script_dir, ec)) return;

    auto handle_entry = [&](const fs::path& p) {
        const std::wstring ext = to_lower_copy(p.extension().wstring());
        if (ext == L".anm2") {
            scan_script_file(p, ItemKind::FilterEffect, loc, seen_by_key);
        } else if (ext == L".obj2") {
            scan_script_file(p, ItemKind::CustomObject, loc, seen_by_key);
        } else if (ext == L".cam2") {
            scan_script_file(p, ItemKind::Camera, loc, seen_by_key);
        } else if (ext == L".scn2") {
            scan_script_file(p, ItemKind::Scene, loc, seen_by_key);
        }
    };

    fs::recursive_directory_iterator it(
        script_dir, fs::directory_options::skip_permission_denied, ec);
    fs::recursive_directory_iterator end_it;
    for (; it != end_it && !ec; it.increment(ec)) {
        if (it.depth() > 3) {
            it.disable_recursion_pending();
            continue;
        }
        std::error_code item_ec;
        if (it->is_regular_file(item_ec) && !item_ec) {
            handle_entry(it->path());
        }
    }
}

void CatalogIndex::scan_preset_directory(
    const fs::path& base_dir,
    const std::wstring& root_tag,
    std::unordered_map<std::wstring, size_t>& seen_preset_stems)
{
    std::error_code ec;
    if (!fs::is_directory(base_dir, ec)) return;

    fs::recursive_directory_iterator it(
        base_dir, fs::directory_options::skip_permission_denied, ec);
    fs::recursive_directory_iterator end_it;
    for (; it != end_it && !ec; it.increment(ec)) {
        if (it.depth() > 4) {
            it.disable_recursion_pending();
            continue;
        }
        std::error_code item_ec;
        if (!it->is_regular_file(item_ec) || item_ec) continue;
        const fs::path& p = it->path();
        if (!iequals_w(p.extension().wstring(), L".object")) continue;

        // Deduplicate presets by normalized filename stem across Alias\ and Preset\
        // (caller scans Alias\ first so Alias\ always takes precedence over Preset\).
        const std::wstring norm_stem = to_lower_copy(trim_ws(p.stem().wstring()));
        if (norm_stem.empty()) continue;
        if (seen_preset_stems.find(norm_stem) != seen_preset_stems.end()) continue;

        std::error_code rel_ec;
        fs::path rel = fs::relative(p.parent_path(), base_dir, rel_ec);
        std::wstring cat = root_tag;
        if (!rel_ec && !rel.empty() && rel != L".") {
            cat += L"\\";
            cat += rel.wstring();
        }

        CatalogItem item;
        item.effect_name     = p.stem().wstring();
        item.display_zh      = p.stem().wstring();
        item.category        = std::move(cat);
        item.tooltip         = L".object \u9884\u8BBE: " + p.filename().wstring();
        item.file_path       = p.wstring();
        item.kind            = ItemKind::PresetObject;
        item.is_input_object = true;
        prepare_search_keys(item);

        seen_preset_stems[norm_stem] = items_.size();
        items_.push_back(std::move(item));
    }
}

void CatalogIndex::merge_host_effects(
    EDIT_HANDLE* edit_handle,
    const LocalizationMap& loc,
    std::unordered_map<std::wstring, size_t>& seen_by_key)
{
    if (!edit_handle || !edit_handle->enum_effect_name) return;

    struct EnumCtx {
        CatalogIndex* self;
        const LocalizationMap* loc;
        std::unordered_map<std::wstring, size_t>* seen;
    };
    EnumCtx ctx{ this, &loc, &seen_by_key };

    auto cb = [](void* param, LPCWSTR name, int type, int flag) {
        if (!param || !name || !name[0]) return;
        try {
            auto* c = static_cast<EnumCtx*>(param);
            const std::wstring wname(name);
            if (is_internal_hidden_effect(wname)) return;
            // Skip output nodes (標準描画, 音声再生, etc.)
            if (type == EDIT_HANDLE::EFFECT_TYPE_OUTPUT) return;

            const std::wstring dedup_key = L"S:" + wname;
            if (c->seen->find(dedup_key) != c->seen->end()) return;

            CatalogItem item;
            item.effect_name = wname;

            const bool is_native = is_aul2box_native_plugin_name(wname);
            if (is_native) {
                item.kind            = ItemKind::NativePlugin;
                item.is_input_object = (type == EDIT_HANDLE::EFFECT_TYPE_INPUT);
                item.category        = L"Aul2Box\\\u539F\u751F\u63D2\u4EF6";
            } else if (type == EDIT_HANDLE::EFFECT_TYPE_INPUT) {
                item.kind            = ItemKind::CustomObject;
                item.is_input_object = true;
                item.category        = L"\u5185\u7F6E\\\u7269\u4EF6";
            } else if (type == EDIT_HANDLE::EFFECT_TYPE_TRANSITION) {
                item.kind            = ItemKind::Scene;
                item.is_input_object = true;
                item.category        = L"\u5185\u7F6E\\\u8F6C\u573A";
            } else if (type == EDIT_HANDLE::EFFECT_TYPE_CONTROL) {
                item.kind            = (flag & EDIT_HANDLE::EFFECT_FLAG_CAMERA)
                                       ? ItemKind::Camera : ItemKind::CustomObject;
                item.is_input_object = true;
                item.category        = L"\u5185\u7F6E\\\u63A7\u5236";
            } else {
                item.kind            = (flag & EDIT_HANDLE::EFFECT_FLAG_CAMERA)
                                       ? ItemKind::Camera : ItemKind::FilterEffect;
                item.is_input_object = false;
                item.category        = L"\u5185\u7F6E\\\u6548\u679C";
            }

            apply_localization_to_item(item, *c->loc);
            prepare_search_keys(item);

            (*c->seen)[dedup_key] = c->self->items_.size();
            c->self->items_.push_back(std::move(item));
        } catch (...) {
        }
    };

    edit_handle->enum_effect_name(&ctx, cb);
}

void CatalogIndex::append_builtin_and_native_fallbacks(
    const LocalizationMap& loc,
    const std::wstring& active_lang,
    std::unordered_map<std::wstring, size_t>& seen_by_key)
{
    const bool is_default_ja = active_lang.empty() || iequals_w(active_lang, L"Default");
    const bool is_english    = iequals_w(active_lang, L"English");
    for (const auto& spec : kBuiltinAndNativeSpecs) {
        const std::wstring wname(spec.effect_name);
        const std::wstring dedup_key = L"S:" + wname;
        if (seen_by_key.find(dedup_key) != seen_by_key.end()) continue;

        CatalogItem item;
        item.effect_name     = wname;
        item.display_zh      = is_default_ja ? wname : (is_english ? spec.fallback_en : spec.fallback_zh);
        item.display_en      = spec.fallback_en;
        item.category        = spec.category;
        item.kind            = spec.kind;
        item.is_input_object = spec.is_input;

        // Allow .aul2 overrides if available
        auto zit = loc.zh_names.find(wname);
        if (zit != loc.zh_names.end() && !zit->second.empty()) {
            item.display_zh = zit->second;
        }
        auto eit = loc.en_names.find(wname);
        if (eit != loc.en_names.end() && !eit->second.empty()) {
            item.display_en = eit->second;
        }
        auto tit = loc.tips.find(wname);
        if (tit != loc.tips.end() && !tit->second.empty()) {
            item.tooltip = tit->second;
        }
        // Localize category name if translated in active .aul2
        auto cit = loc.zh_names.find(item.category);
        if (cit != loc.zh_names.end() && !cit->second.empty()) {
            item.category = cit->second;
        }

        prepare_search_keys(item);
        seen_by_key[dedup_key] = items_.size();
        items_.push_back(std::move(item));
    }
}

void CatalogIndex::recompute_stats(double elapsed_ms) {
    const size_t hidden = stats_.hidden_skipped;
    stats_ = IndexStats{};
    stats_.hidden_skipped = hidden;
    stats_.total_items    = items_.size();
    stats_.scan_ms        = elapsed_ms;

    for (const auto& item : items_) {
        switch (item.kind) {
            case ItemKind::FilterEffect: ++stats_.filter_count; break;
            case ItemKind::CustomObject: ++stats_.object_count; break;
            case ItemKind::Camera:       ++stats_.camera_count; break;
            case ItemKind::Scene:        ++stats_.scene_count;  break;
            case ItemKind::NativePlugin: ++stats_.plugin_count; break;
            case ItemKind::PresetObject: ++stats_.preset_count; break;
            case ItemKind::Shortcut:
            case ItemKind::ChangedItem: break; // Window-specific, never indexed
        }
    }
}

void CatalogIndex::rebuild(
    const std::vector<fs::path>& roots,
    EDIT_HANDLE* edit_handle,
    const std::wstring& language_override,
    bool show_hidden)
{
    const auto t0 = std::chrono::steady_clock::now();

    show_hidden_ = show_hidden;
    items_.clear();
    stats_ = IndexStats{};
    last_roots_ = roots;

    const std::wstring active_lang = language_override.empty()
        ? detect_active_language(roots)
        : language_override;

    LocalizationMap loc;
    load_localizations(roots, active_lang, loc);

    std::unordered_map<std::wstring, size_t> seen_by_key;
    std::unordered_map<std::wstring, size_t> seen_preset_stems;
    seen_by_key.reserve(512);

    // 1. Scan Script2 files across roots
    for (const auto& root : roots) {
        scan_script_directory(root / L"Script", loc, seen_by_key);
    }

    // 2. Scan native .object presets across Alias\ FIRST, then Preset\
    //    Deduplicated by normalized filename stem so Alias\ always wins over Preset\.
    for (const auto& root : roots) {
        scan_preset_directory(root / L"Alias", L"Alias", seen_preset_stems);
    }
    for (const auto& root : roots) {
        scan_preset_directory(root / L"Preset", L"Preset", seen_preset_stems);
    }

    // 3. Merge live host-registered effects (if running inside AviUtl2)
    merge_host_effects(edit_handle, loc, seen_by_key);

    // 4. Append curated built-in & Aul2Box native filter plugin fallbacks (deduped)
    append_builtin_and_native_fallbacks(loc, active_lang, seen_by_key);

    const auto t1 = std::chrono::steady_clock::now();
    const double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
    recompute_stats(ms);
}

void CatalogIndex::refresh_presets_only(const std::vector<fs::path>& roots) {
    const auto t0 = std::chrono::steady_clock::now();

    // Remove existing PresetObject entries and rescan Preset/ & Alias/
    items_.erase(
        std::remove_if(items_.begin(), items_.end(),
            [](const CatalogItem& it) { return it.kind == ItemKind::PresetObject; }),
        items_.end());

    std::unordered_map<std::wstring, size_t> seen_preset_stems;
    for (const auto& root : roots) {
        scan_preset_directory(root / L"Alias", L"Alias", seen_preset_stems);
    }
    for (const auto& root : roots) {
        scan_preset_directory(root / L"Preset", L"Preset", seen_preset_stems);
    }

    const auto t1 = std::chrono::steady_clock::now();
    const double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
    recompute_stats(ms);
}

void CatalogIndex::record_mru(const std::wstring& effect_name) {
    if (effect_name.empty()) return;
    mru_ranks_[effect_name] = ++mru_counter_;
}

std::wstring CatalogIndex::sanitize_preset_filename(std::wstring_view raw_name) {
    std::wstring trimmed = trim_ws(raw_name);
    // Strip trailing .object if user typed it
    if (trimmed.size() >= 7 && iequals_w(std::wstring_view(trimmed).substr(trimmed.size() - 7), L".object")) {
        trimmed.resize(trimmed.size() - 7);
        trimmed = trim_ws(trimmed);
    }

    std::wstring clean;
    clean.reserve(trimmed.size());
    for (wchar_t ch : trimmed) {
        if (ch < 0x20 || ch == 0x7F || ch == L'\\' || ch == L'/' || ch == L':' ||
            ch == L'*' || ch == L'?' || ch == L'"' || ch == L'<' ||
            ch == L'>' || ch == L'|') {
            clean.push_back(L'_');
        } else {
            clean.push_back(ch);
        }
    }
    if (clean.size() > 96) {
        clean.resize(96);
    }
    while (!clean.empty() && (clean.back() == L'.' || clean.back() == L' ')) {
        clean.pop_back();
    }
    if (clean.empty()) {
        clean = L"QuickFX_Preset";
    }
    // Guard Windows reserved DOS device names (CON, PRN, AUX, NUL, COM1..9, LPT1..9, with or without dot suffix)
    const size_t dot_pos = clean.find(L'.');
    const std::wstring_view base = (dot_pos == std::wstring::npos)
        ? std::wstring_view(clean)
        : std::wstring_view(clean).substr(0, dot_pos);
    const bool is_reserved =
        iequals_w(base, L"CON") || iequals_w(base, L"PRN") ||
        iequals_w(base, L"AUX") || iequals_w(base, L"NUL") ||
        (base.size() == 4 &&
         (iequals_w(base.substr(0, 3), L"COM") || iequals_w(base.substr(0, 3), L"LPT")) &&
         base[3] >= L'1' && base[3] <= L'9');
    if (is_reserved) {
        clean.insert(clean.begin(), L'_');
    }
    return clean;
}

bool CatalogIndex::save_object_alias_file(
    const fs::path& data_root,
    std::wstring_view preset_name,
    std::string_view utf8_alias_content,
    fs::path& out_saved_path)
{
    if (data_root.empty() || utf8_alias_content.empty()) return false;
    const std::wstring clean = sanitize_preset_filename(preset_name);
    fs::path target = data_root / L"Alias" / L"Aul2Box" / (clean + L".object");
    if (!write_new_preset(target, utf8_alias_content)) {
        return false;
    }
    out_saved_path = target;
    return true;
}

bool CatalogIndex::read_utf8_file(const fs::path& file_path, std::string& out_bytes) {
    return read_file_fast(file_path, out_bytes);
}

} // namespace qfx

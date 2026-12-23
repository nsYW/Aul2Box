# Aul2Box v2.0.0 User Manual

> **English** | [简体中文](../zh-CN/USER_MANUAL.md) | [日本語](../ja/USER_MANUAL.md) | [한국어](../ko/USER_MANUAL.md) | [Repository Home](../../README.md) | [API Reference](API_REFERENCE.md) | [Script Authoring Guide](SCRIPT_AUTHORING_GUIDE.md) | [GitHub](https://github.com/nsYW/Aul2Box)
>
> Complete unified rewritten Script2 suite, HLSL 5.0 GPU shader library, and 9 native `.aux2` plugins for **AviUtl ExEdit2 (AviUtl2, x64 / LuaJIT 2.1 / D3D11 FP16 Linear HDR)**.
> All native binaries are built strictly against the official `aviutl2_sdk` with **zero binary hooks, zero memory patches, static `/MT` CRT, and Windows system DLLs only** (`RequiredVersion() == 2003500`).

---

## Table of Contents

1. [System Requirements & Directory Layout](#1-system-requirements--directory-layout)
2. [Installation, Upgrades, Runtime Isolation & Clean Uninstall](#2-installation-upgrades-runtime-isolation--clean-uninstall)
3. [All 9 Native `.aux2` Plugins & Shared GPU Bus Workflows](#3-all-9-native-aux2-plugins--shared-gpu-bus-workflows)
4. [Complete Index of All 48 User Scripts (26 `@Aul2Box_*` / 129 `@` Sub-Scripts)](#4-complete-index-of-all-48-user-scripts-26-aul2box_--129--sub-scripts)
5. [Performance Tuning & Troubleshooting](#5-performance-tuning--troubleshooting)

---

## 1. System Requirements & Directory Layout

### 1.1 Runtime Requirements

| Requirement | Minimum | Notes |
|---|---|---|
| OS & Architecture | Windows 10 / 11 **64-bit (`x86_64`)** | AviUtl2 has completely dropped 32-bit DLL support |
| Host Version | **AviUtl ExEdit2 v2.00 beta35 (`2003500`)** or newer | v2.1.10+ / v2.1.23+ recommended for `FLAG_HIDEMENU`, drag-and-drop import, and latest host APIs |
| Processor | **AVX2**-capable x64 CPU | Matches `aviutl2.exe`; every Aul2Box binary dynamically dispatches AVX2/SSE2 via runtime CPUID/XGETBV |
| GPU | **Direct3D 11.3+** with **ROV** support | Internal pixel pipeline operates in 64-bit `R16G16B16A16_FLOAT` premultiplied linear HDR |
| External Runtimes | **No VC++ Redistributable required** | All 10 native binaries compile with static `/MT`, CFG, CETCOMPAT, ASLR, and DEP |

### 1.2 Delivery Directory Structure

The workspace keeps all 844 original AviUtl1 files untouched and provides two standalone delivery roots:

```text
_Aul2Box_AviUtl2/                            # Complete AviUtl2 rewrite delivery root
├── Aul2Box_Complete_v2.0.0.au2pkg.zip       # All-in-one release package (Recommended)
├── Aul2Box_Core_v2.0.0.au2pkg.zip           # Core Script2 suite + GfxCore package
├── Aul2Box_Studio_v2.0.0.au2pkg.zip         # All 9 native .aux2 plugins + core engine
├── Aul2Box_PerfOpt_v2.0.0.au2pkg.zip        # Zero-hook performance & monitor package
├── Plugin/                                 # 9 native x64 .aux2 plugins (70 exports / 97 precompiled DXBC)
│   ├── AudioKit/AudioKit.aux2
│   ├── ColorIO/ColorIO.aux2
│   ├── CompKit/CompKit.aux2
│   ├── GfxCore/GfxCore.aux2
│   ├── Mesh3D/Mesh3D.aux2
│   ├── ParticleFX/ParticleFX.aux2
│   ├── PerfOpt/PerfOpt.aux2
│   ├── SmartFX/SmartFX.aux2
│   └── TextVec/TextVec.aux2
├── Script/                                 # Unified core + 48 user scripts (49 Script2 files / 196 HLSL shaders)
│   ├── aul2box.lua                          # Unified LuaJIT 2.1 core library (require("aul2box"), 18 sections)
│   ├── aul2box_core.mod2                    # Unified x64 C++20/AVX2 native script module (183 exports)
│   ├── @Aul2Box_Shader.anm2                 # Unified hidden HLSL 5.0 shader library (10 sections / 53 shaders)
│   ├── [Aul2Box_Pack]/                      # 26 @Aul2Box_* bundles / 129 focused @ sub-scripts (all 5 categories)
│   ├── [Aul2Box_FX]/                        # 10 flagship HDR / GPU / physics scripts
│   ├── [ExEdit_Plus]/                      # 5 classic ExEdit extension packs (55 sub-scripts)
│   ├── [ColorIO]/                          # ColorIO_ACES.anm2 companion script
│   ├── [CompKit]/                          # CompKit_ProFX.anm2 companion script
│   ├── [Mesh3D]/                           # Mesh3D_HardwarePBR.obj2 companion script
│   ├── [ParticleFX]/                       # ParticleFX_GPU.obj2 companion script
│   ├── [PerfOpt]/                          # PerfOpt_ProfilerHUD.anm2 companion script
│   ├── [SmartFX]/                          # SmartFX_NeuralFX.anm2 companion script
│   └── [TextVec]/                          # TextVec_Motion.obj2 companion script
├── Language/                               # 4-language differential localization packs (.aul2, UTF-8 no BOM)
│   ├── Default.{Aul2Box_Pack,Aul2Box_Plugins,ExEdit_Plus,GfxCore,PerfOpt}.aul2
│   ├── 简体中文.{Aul2Box_Pack,Aul2Box_Plugins,ExEdit_Plus,GfxCore,PerfOpt}.aul2
│   ├── English.{Aul2Box_Pack,Aul2Box_Plugins,ExEdit_Plus,GfxCore,PerfOpt}.aul2
│   └── 한국어.{Aul2Box_Pack,Aul2Box_Plugins,ExEdit_Plus,GfxCore,PerfOpt}.aul2
├── Tools/
│   └── perfopt_cli.py                      # Offline Script2/HLSL/PE auditor & auto-fixer CLI
├── NativeSrc/                              # Full C++20 source for all 10 binaries + PublicSDK/aul2box_bus.hpp
└── Docs/                                   # Multi-language manuals, API reference & authoring guide
    ├── en/
    ├── zh-CN/
    ├── ja/
    └── ko/

_Aul2Box_AviUtl1/                            # AviUtl1 (Lua 5.1 / CP932) preserved & bug-fixed edition
```

---

## 2. Installation, Upgrades, Runtime Isolation & Clean Uninstall

### 2.1 Installer vs Portable Data Directory (`%AppData%`)

AviUtl2 resolves its user data directory (`%AppData%`) at startup as follows:

| Mode | Detection Condition | Effective Install Path |
|---|---|---|
| **Installed (Default)** | No `data\` folder next to `aviutl2.exe` | `C:\ProgramData\aviutl2\` (`Plugin\`, `Script\`, `Language\`, `Log\`, ...) |
| **Portable** | A `data\` folder exists next to `aviutl2.exe` | `<aviutl2.exe directory>\data\` (`Plugin\`, `Script\`, `Language\`, `Log\`, ...) |

> **Subfolder Depth Rule**: AviUtl2 scans only the **root and 1st-level subfolders** inside `Plugin\`, `Script\`, `Font\`, and `Alias\` (e.g., `Script\[Aul2Box_Pack]\@Aul2Box_Blur.anm2` is loaded, whereas `Script\A\B\Foo.anm2` is silently ignored). Never nest an extra folder when installing manually.

### 2.2 Choosing Among the 4 `.au2pkg.zip` Release Tiers

All 4 packages pass `au2kit.py pkg validate` with 0 errors and 0 warnings, strictly conforming to AviUtl2's 8 official root directories and `uninstallSubFolderFile=1`. Download from [GitHub Releases (`https://github.com/nsYW/Aul2Box/releases`)](https://github.com/nsYW/Aul2Box/releases), **drag-and-drop your chosen `.au2pkg.zip` directly onto the AviUtl2 window**, confirm the prompt, and restart AviUtl2 to install or upgrade in place:

| Package File | Included Components | Recommended For |
|---|---|---|
| **`Aul2Box_Complete_v2.0.0.au2pkg.zip`** *(Recommended)* | All 9 `.aux2` plugins + `aul2box_core.mod2` + `aul2box.lua` + `@Aul2Box_Shader.anm2` + all 48 user scripts (26 `[Aul2Box_Pack]` / 129 `@` + 10 `[Aul2Box_FX]` + 5 `[ExEdit_Plus]` + 7 companions) + 4-language `.aul2` packs + `perfopt_cli.py` + docs | Most users — complete turnkey suite with full cross-plugin GPU bus integration |
| **`Aul2Box_Core_v2.0.0.au2pkg.zip`** | `GfxCore.aux2` + `aul2box_core.mod2` + `aul2box.lua` + `@Aul2Box_Shader.anm2` + 26 `[Aul2Box_Pack]` (129 `@`) + 10 `[Aul2Box_FX]` + 5 `[ExEdit_Plus]` + matching 4-language `.aul2` packs | Lightweight editors who want the entire rewritten Script2 suite + core GPU hub |
| **`Aul2Box_Studio_v2.0.0.au2pkg.zip`** | All 9 `.aux2` plugins + `aul2box_core.mod2` + `aul2box.lua` + `@Aul2Box_Shader.anm2` + 7 plugin companion scripts + matching 4-language `.aul2` packs | Compositors focused on native hardware 3D/AI/Optical Flow/Audio/Color/Vector engines with a lean script menu |
| **`Aul2Box_PerfOpt_v2.0.0.au2pkg.zip`** | `PerfOpt.aux2` + `aul2box.lua` + `PerfOpt_ProfilerHUD.anm2` + `Plugin/PerfOpt/Tools/perfopt_cli.py` + 4-language `PerfOpt.aul2` | Users who want only zero-hook GPU fast filters, the Performance Monitor dock, and the CLI auditor |

> **Automatic 4-Language Localization**: `Language\` ships differential `.aul2` packs for **`Default` (Japanese), `简体中文` (Simplified Chinese), `English`, and `한국어` (Korean)** across 5 pack files per language (`Aul2Box_Pack`, `Aul2Box_Plugins`, `ExEdit_Plus`, `GfxCore`, `PerfOpt`). Switching AviUtl2's UI language automatically localizes every script name, parameter label, tooltip, plugin menu, and dock window without manual merging.

### 2.3 Weekly-Update Immunity & Runtime Isolation

Aul2Box is engineered at the ABI, D3D11 pipeline, and runtime levels to stay resilient across frequent AviUtl2 updates and alongside third-party plugins:

1. **Zero Binary Hooks**: 0 Detours, 0 memory patches, 0 hardcoded `aviutl2.exe` offsets — never tampers with host or plugin IATs or message loops.
2. **Static `/MT` CRT Isolation**: Zero external `vcruntime140.dll` / `msvcp140.dll` dependencies, preventing CRT version mismatches across plugins.
3. **Safe System DLL Loading**: Optional system DLLs (DirectML / DirectWrite / DXGI) load strictly with `LOAD_LIBRARY_SEARCH_SYSTEM32`.
4. **Full `D3D11StateGuard` Preservation**: All 8 GPU plugins save and restore full IA/VS/PS/CS/RS/OM state around `proc_video` and never call destructive `ClearState()`, preserving host ROV OIT blending and external GPU frame pipelines.
5. **Cooperative Export Yielding**: During video export (`is_saving == true`), `PerfOpt` pauses background pre-warming so it never contends for VRAM bandwidth or CPU cores, and immediately releases transient pools upon `on_clear_cache`.

### 2.4 Preserved AviUtl1 Edition (`_Aul2Box_AviUtl1`)

The sibling `_Aul2Box_AviUtl1\` directory preserves an algorithmically optimized and bug-fixed edition for classic **AviUtl 1.10 + ExEdit 0.92 (32-bit / Lua 5.1 / Shift-JIS CP932)**:
- Preserves the original 844-file structure plus pure Lua 5.1 `mathlib.lua` (845 files total).
- All 467 scripts pass live `lua.dll` (Lua 5.1.4) syntax and CP932 encoding verification, including fixes for 5 regex escape bugs in `[さつき]\ANM_ssd\*`.
- Do **not** mix `_Aul2Box_AviUtl1\` into an AviUtl2 data folder.

### 2.5 Clean Uninstallation

#### Option A: Via AviUtl2 Package Manager (Recommended)
1. Open the AviUtl2 Package Manager, select installed `Aul2Box_*` packages, and uninstall.
2. Because `package.ini` sets `uninstallSubFolderFile=1` and every binary's `DllMain` only calls `DisableThreadLibraryCalls` (never self-pinning DLL refcounts), restarting AviUtl2 removes all subdirectories cleanly.

#### Option B: Manual Cleanup
1. Close AviUtl2.
2. Under `%AppData%` (`C:\ProgramData\aviutl2\` or portable `<exe_dir>\data\`), delete:
   - `Plugin\`: `AudioKit\`, `ColorIO\`, `CompKit\`, `GfxCore\`, `Mesh3D\`, `ParticleFX\`, `PerfOpt\`, `SmartFX\`, `TextVec\`
   - `Script\`: `aul2box.lua`, `aul2box_core.mod2`, `@Aul2Box_Shader.anm2`, plus `[Aul2Box_Pack]\`, `[Aul2Box_FX]\`, `[ExEdit_Plus]\`, `[ColorIO]\`, `[CompKit]\`, `[Mesh3D]\`, `[ParticleFX]\`, `[PerfOpt]\`, `[SmartFX]\`, `[TextVec]\`
   - `Language\`: `{Default,简体中文,English,한국어}.{Aul2Box_Pack,Aul2Box_Plugins,ExEdit_Plus,GfxCore,PerfOpt}.aul2`
3. Relaunch AviUtl2.

---

## 3. All 9 Native `.aux2` Plugins & Shared GPU Bus Workflows

### 3.1 Plugin Overview

| # | Plugin Path | English Name | Precompiled DXBC | Script Module | Companion Script | Key Windows / Menus / I/O |
|---|---|---|---:|---|---|---|
| 1 | `Plugin\GfxCore\GfxCore.aux2` | GfxCore Zero-Copy HDR GPU Hub | 11 | `GfxCore_GPU` | `[Aul2Box_FX]\*` (auto-accelerated) | 2 HDR filters + exports `STBN` blue-noise bus |
| 2 | `Plugin\PerfOpt\PerfOpt.aux2` | PerfOpt Zero-Hook Performance & Profiler Hub | 16 | `PerfOpt` | `[PerfOpt]\PerfOpt_ProfilerHUD.anm2` | Dock `PerfOpt Performance Monitor` + Menu `PerfOpt Audit Timeline` + 6 fast GPU filters |
| 3 | `Plugin\AudioKit\AudioKit.aux2` | AudioKit Native Audio DSP & AMV Automator | 0 (AVX2) | `AudioKit_Bridge` | `B.soundregister()` | 4 audio DSP filters + 4 undoable BPM/beat/onset Edit & Object menu actions |
| 4 | `Plugin\Mesh3D\Mesh3D.aux2` | Mesh3D Hardware DirectX 11 4×MSAA PBR Engine | 6 | `Mesh3D` | `[Mesh3D]\Mesh3D_HardwarePBR.obj2` | 1 3D PBR media object + exports `3D Depth` bus |
| 5 | `Plugin\SmartFX\SmartFX.aux2` | SmartFX Zero-Cloud On-Device GPU AI Hub | 15 | `SmartFX` | `[SmartFX]\SmartFX_NeuralFX.anm2` | 4 GPU AI filters (optional local ONNX/DirectML) + exports `Depth`/`Normal`/`Matte` |
| 6 | `Plugin\ParticleFX\ParticleFX.aux2` | ParticleFX GPU 1M-Particle & 3D Volumetric Engine | 14 | `ParticleFX` | `[ParticleFX]\ParticleFX_GPU.obj2` | 2 media objects + 1 volumetric fire/smoke/fog filter; consumes `Depth` & `STBN` |
| 7 | `Plugin\CompKit\CompKit.aux2` | CompKit GPU Optical Flow & Pro Compositing Suite | 24 | `CompKit` | `[CompKit]\CompKit_ProFX.anm2` | 8 pro compositing filters + exports `Flow` + consumes `Depth`/`Matte`/`STBN` |
| 8 | `Plugin\ColorIO\ColorIO.aux2` | ColorIO ACES 2.0 Grading, GPU Scopes & Native HDR I/O | 3 | `ColorIO` | `[ColorIO]\ColorIO_ACES.anm2` | Dock `ColorIO Video Scopes` + 2 filters + native `.exr`/`.hdr`/`.pfm` HF64 I/O |
| 9 | `Plugin\TextVec\TextVec.aux2` | TextVec Native SVG/Lottie & MTSDF Typography Engine | 8 | `TextVec` | `[TextVec]\TextVec_Motion.obj2` | 3 4×MSAA HDR vector objects + SVG/Lottie `.json` drag-and-drop |

> Note: Every GPU plugin (all except audio-only `AudioKit.aux2`) also registers a hidden zero-copy dispatch filter (`<Name>::Dispatch`, auto-hidden via `FLAG_HIDEMENU` on host >= v2.1.10) enabling companion and user scripts to run native compute shaders directly in VRAM.

### 3.2 Per-Plugin Capabilities & Entry Points

#### 1. `GfxCore.aux2` (Zero-Copy HDR GPU Hub)
- **Capabilities**: Zero-copy HDR D3D11 compute engine hosting Sannikov 2D Radiance Cascades GI, Jimenez 13-Tap 6-Mip anti-flicker Bloom, persistent VRAM 2D MacCormack Navier-Stokes fluid, JFA+1 exact Euclidean SDF, anisotropic Kuwahara painting, 7-band Cauchy spectral dispersion, AgX / Khronos PBR Neutral tone mapping, and 16-slot tetrahedral 3D LUTs.
- **Filter Entries** (`GfxCore`): `GfxCore HDR Radiance GI`, `GfxCore HDR Cinematic Post`.
- **Scripts**: Automatically leveraged by `B.gpu_dispatch()`, `FX_RadianceGI.anm2`, `FX_CinematicPost.anm2`, and `FX_FluidSim2D.anm2`.
- **Bus Export**: 64×64×16 `R8_UNORM` 3D spatio-temporal blue noise (`GfxCore_GetStbnSRV`).

#### 2. `PerfOpt.aux2` (Zero-Hook Performance & Profiler Hub)
- **Capabilities**: Precompiled DXBC everyday filters, tiny 1.2 KB GPU reduction (luma/bbox/256-bin histogram), live DXGI VRAM & host RAM governance, async cache pre-warming, and one-click timeline bottleneck auditing.
- **UI Entries**: View menu → **`PerfOpt Performance Monitor`** dock; Settings menu → **`PerfOpt Audit Timeline`**.
- **6 Fast Zero-Copy Filters** (`PerfOpt`):
  - `PerfOpt Fast Blur` (16×16 LDS separable Gaussian + Dual-Kawase)
  - `PerfOpt Fast Glow` (Karis anti-flicker soft-knee HDR glow with anamorphic stretch)
  - `PerfOpt Fast Outline & Shadow` (JFA+1 $O(\log N)$ antialiased outline & shadow)
  - `PerfOpt Fast Resize & Anime4K` (Lanczos-3 / Catmull-Rom / Anime4K-v4 / FidelityFX CAS)
  - `PerfOpt Fast Oklab Chroma Key` (perceptually uniform Oklab keying + luma-preserving despill)
  - `PerfOpt Fast Noise & Grain` (OpenSimplex2S fBm + PCG/IGN HDR film grain)
- **Companion & CLI**: `Script\[PerfOpt]\PerfOpt_ProfilerHUD.anm2`, `Tools\perfopt_cli.py`.
- **Bus Hub**: Exports `PerfOpt_RegisterMemoryConsumer`, `PerfOpt_UnregisterMemoryConsumer`, and `PerfOpt_ReportMetrics`.

#### 3. `AudioKit.aux2` (Native Audio DSP & AMV Beat Automator)
- **Capabilities**: AVX2-accelerated 32-bit float stereo real-time DSP, ITU-R BS.1770-4 loudness metering & limiting (4× oversampled true-peak lookahead), 8-channel orthogonal Hadamard FDN reverb, WSOLA pitch shift, mid/side vocal isolation/removal, and dependency-free WAV BPM/beat/onset MIR with undoable timeline automation.
- **4 Native Audio Filters** (`AudioKit`):
  - `AudioKit Parametric EQ & Tilt` (6-band EQ + spectral tilt)
  - `AudioKit Dynamics & LUFS` (3-band Linkwitz-Riley 24 dB/oct LR4 compressor + BS.1770-4 limiter)
  - `AudioKit Hadamard FDN Reverb` (8-ch orthogonal FDN with HF damping, M/S width, Haas delay)
  - `AudioKit Pitch & Vocal Tools` (WSOLA pitch shifting + vocal isolation/removal + sub-bass retention)
- **Edit & Object Context Menu Actions** (`AudioKit`, 100% Undo-safe):
  - `AudioKit: Auto-Detect BPM & Set Grid`
  - `AudioKit: Auto-Mark Beats on Timeline`
  - `AudioKit: Auto-Mark Kick/Snare Onsets`
  - `AudioKit: Auto-Split/Midpoint Selected Object on Beats`
- **Lua Bridge**: `B.soundregister(path, layer, frame, length)` and `obj.module("AudioKit_Bridge")`.

#### 4. `Mesh3D.aux2` (Hardware DirectX 11 4×MSAA PBR Engine)
- **Capabilities**: True hardware-rasterized D3D11 4×MSAA PBR 3D renderer supporting **`.glb` / `.gltf` / `.obj` / `.pmd` / `.pmx`** models plus 5 procedural primitives, 2048×2048 PCF soft shadows, anisotropic GGX, clearcoat, Belcour-Barla thin-film iridescence, dual-quaternion skinning, live AviUtl2 camera synchronization, and interactive 3D gizmo anchors.
- **Media Object** (`Mesh3D`): `Mesh3D PBR Model`.
- **Companion**: `Script\[Mesh3D]\Mesh3D_HardwarePBR.obj2`.
- **Bus Export**: Linear `R32_FLOAT` 3D depth map (`Mesh3D_GetLastDepthSRV`).

#### 5. `SmartFX.aux2` (Zero-Cloud On-Device GPU AI Hub)
- **Capabilities**: Out-of-the-box local GPU compute vision shaders with **optional local `.onnx` DirectML GPU inference** (e.g., Depth Anything V2 / BiRefNet / MODNet / Anime4K ONNX) — zero cloud uploads.
- **4 GPU AI Filters** (`SmartFX`):
  - `SmartFX Anime4K-v4 SuperRes`
  - `SmartFX Depth & 3D Relight` (3D Relight + Fog / Depth Map / Tangent Normals / Depth Fog)
  - `SmartFX Smart Matting` (trimap-free saliency + color guided filter + premultiplied edge decontamination)
  - `SmartFX Joint Denoise` (3×3 patch Joint NLM + joint bilateral edge-preserving filter)
- **Companion**: `Script\[SmartFX]\SmartFX_NeuralFX.anm2`.
- **Bus Exports**: Monocular depth (`SmartFX_GetLastDepthSRV`), tangent normals (`SmartFX_GetLastNormalSRV`), and foreground soft matte (`SmartFX_GetLastMatteSRV`).

#### 6. `ParticleFX.aux2` (GPU 1M-Particle, GPU 2D MLS-MPM & 3D Volumetric Engine)
- **Capabilities**: Persistent D3D11 compute particle system up to 1,048,576 particles (OpenSimplex2S 3D curl + Lorenz/Aizawa/Thomas/Halvorsen strange attractors + Bitonic depth sort), 65K+ particle GPU 2D MLS-MPM 4-material continuum (Liquid/Jelly/Snow/Sand), Nubis Perlin-Worley 3D volumetric clouds (dual-lobe Henyey-Greenstein silver lining), and blackbody volumetric fire/explosions/smoke/depth-aware god-ray fog.
- **Media Objects & Filter** (`ParticleFX`):
  - Media Objects: `ParticleFX GPU 1M Particles`, `ParticleFX 3D Volumetric Clouds`
  - Filter: `ParticleFX 3D Volumetric Fire & Smoke`
- **Companion**: `Script\[ParticleFX]\ParticleFX_GPU.obj2`.
- **Bus Consumption**: Reads `Mesh3D`/`SmartFX` shared depth for volumetric occlusion and `GfxCore` STBN blue noise to eliminate raymarch banding.

#### 7. `CompKit.aux2` (GPU Optical Flow & Pro Compositing Suite)
- **Capabilities**: 4-level pyramidal GPU bidirectional optical flow (24 precompiled DXBC compute shaders) powering RSMB motion blur, optical-flow retiming & velocity-advected Datamosh, SVGF temporal denoise & deflicker, One-Euro planar video stabilization, IBK dual-matte chroma keying (Oklab despill + light wrap), interactive `ANCHOR_HANDLE` Bezier Roto masking, physical multi-element HDR Optical Flares, shared-depth polygonal/cat's-eye Z-Defocus, SmartVector UV tracking, and Burt-Adelson 5-level Laplacian multi-band blending.
- **8 Pro Compositing Filters** (`CompKit`):
  - `CompKit RSMB Motion Blur`
  - `CompKit Flow Retime & Datamosh`
  - `CompKit Temporal Denoise & Deflicker`
  - `CompKit Planar Stabilizer`
  - `CompKit IBK Pro Chroma Keyer`
  - `CompKit Bezier Roto Mask` (interactive on-canvas Bezier handles)
  - `CompKit Optical Flares` (interactive on-canvas light anchor)
  - `CompKit Z-Defocus`
- **Companion**: `Script\[CompKit]\CompKit_ProFX.anm2`.
- **Bus Export/Consumption**: Exports dense optical flow (`CompKit_GetLastFlowSRV`); Z-Defocus consumes `Mesh3D`/`SmartFX` depth + `GfxCore` STBN; Laplacian Blend consumes `SmartFX` Matte.

#### 8. `ColorIO.aux2` (ACES 2.0 Grading, GPU Scopes & Native HDR I/O)
- **Capabilities**: End-to-end 64-bit FP16 linear cinema color management with 10 camera Log/HDR IDTs (Linear / sRGB / Sony S-Log3 / Canon C-Log3 / Panasonic V-Log / ARRI LogC4 / Apple Log / RED Log3G10 / Rec.2100 PQ / HLG), Bradford chromatic adaptation WB, 3-way Lift/Gamma/Gain, 6-sector Hue-vs-Hue & Hue-vs-Sat curves, Sat-vs-Lum roll-off, 7 cinema ODTs (Linear / ACES 2.0 / AgX / AgX Punchy / Khronos PBR Neutral / Rec.2100 PQ / sRGB), 4-way LDS GPU atomic scopes, and lossless native HDR image I/O.
- **Dock, Filters & I/O** (`ColorIO`):
  - Dock: View menu → **`ColorIO Video Scopes`** (Quad / Luma Waveform / RGB Parade / Rec.709 & Oklab Vectorscope / CIE 1931 xy Chromaticity)
  - Filters: `ColorIO ACES & Log Grading`, `ColorIO GPU Scopes`
  - Native I/O: Direct read/write of **`.exr` (OpenEXR Half/Float + RLE), `.hdr`/`.pic` (Radiance RGBE), and `.pfm` (Portable FloatMap)** in native AviUtl2 `HF64` linear precision, with drag-and-drop import and project-level preference persistence.
- **Companion**: `Script\[ColorIO]\ColorIO_ACES.anm2`.

#### 9. `TextVec.aux2` (Native SVG/Lottie & MTSDF Typography Engine)
- **Capabilities**: Zero-dependency native SVG & Lottie `.json` vector animator (4×MSAA + HDR boost + Trim Paths + animated dashes + Wiggle + Path Offset), DirectWrite Variable Fonts (`wght` / `wdth` / `slnt`) & COLR color emoji, analytical 4-channel MTSDF typography (razor-sharp at 1000%+ zoom with dual outlines, bevel, glow, and drop shadow), and parametric Motion Graphics Shape Layers.
- **3 Media Objects & Drag-and-Drop** (`TextVec`):
  - `TextVec SVG & Lottie`, `TextVec Rich MTSDF Text`, `TextVec Shape Layer`
  - Drop `.svg` or Lottie `.json` directly onto the AviUtl2 timeline (v2.1.10+) to instantiate vector layers automatically.
- **Companion**: `Script\[TextVec]\TextVec_Motion.obj2`.

---

### 3.3 Cross-Plugin Zero-Copy GPU Bus (`aul2box_bus`) Workflows

Plugins share GPU textures on the same `ID3D11Device` through `aul2box_bus.hpp`'s owning RAII `ScopedSrvRef` (**0 bytes PCIe copy, 0 duplicate VRAM allocations, zero hard link coupling**):

```mermaid
flowchart LR
    Gfx["GfxCore.aux2<br/>STBN 64x64x16 Blue Noise"] -->|STBN SRV| Comp["CompKit.aux2<br/>Z-Defocus / Laplacian Blend"]
    Gfx -->|STBN SRV| Part["ParticleFX.aux2<br/>Clouds / Fire / Fog"]
    Mesh["Mesh3D.aux2<br/>4xMSAA PBR Scene"] -->|3D Depth SRV| Comp
    Mesh -->|3D Depth SRV| Part
    Smart["SmartFX.aux2<br/>Monocular Depth / Normal / Matte"] -->|AI Depth SRV| Comp
    Smart -->|AI Depth SRV| Part
    Smart -->|AI Matte SRV| Comp
    Comp -->|Flow SRV| Down["Downstream / 3rd-Party C++ Plugins"]
    Perf["PerfOpt.aux2<br/>Cooperative VRAM Governance & Telemetry"] -.->|Pressure Eviction Callbacks| Color["ColorIO & Registered Consumers"]
```

**4 Recommended Multi-Plugin Workflows**:

1. **3D Models or Live Footage → Physical Bokeh (`Mesh3D` / `SmartFX` → `CompKit Z-Defocus`)**:
   Place `Mesh3D PBR Model` (or add `SmartFX Depth & 3D Relight` to video), stack `CompKit Z-Defocus` with `Depth Source = Auto`, and dial `Focal Depth` & aperture blades for true 3D defocus without exporting grayscale depth passes.
2. **Depth-Occluded Volumetric Fog & God Rays (`Mesh3D` / `SmartFX` → `ParticleFX 3D Volumetric Fire & Smoke`)**:
   Produce depth via `Mesh3D` or `SmartFX`, stack `ParticleFX 3D Volumetric Fire & Smoke` in Fog/God-Ray mode with external depth enabled; rays occlude cleanly behind foreground geometry and automatically sample `GfxCore` STBN blue noise to eliminate banding.
3. **AI Matting → Seamless Multi-Band Compositing (`SmartFX Smart Matting` → `CompKit` Laplacian Blend)**:
   Generate a shared `Matte SRV` on the foreground via `SmartFX Smart Matting`, then run `CompKit.prepare_laplacian_blend` (`mask_mode=0`) for Burt-Adelson 5-level multi-band blending that eliminates harsh color seams.
4. **End-to-End Linear HDR Grading & Scopes (`Mesh3D`/`ParticleFX`/`GfxCore` → `ColorIO`)**:
   Leave upstream generators in `Linear HDR` passthrough to preserve >1.0 specular peaks, place `ColorIO ACES & Log Grading` on an upper filter object for unified AgX / ACES 2.0 tone mapping, and finish with `ColorIO GPU Scopes` driving the `ColorIO Video Scopes` dock.

---

### 3.4 RTX 5090 Hardware Reference Benchmarks

Measured on **NVIDIA GeForce RTX 5090 / 24-Thread x64** (Hardware D3D11 Feature Level `11_1`, Debug Layer ON):

| Module & Workload | Resolution / Scale | Measured Time | Effective FPS / Accuracy |
|---|---|---:|---|
| `PerfOpt.aux2` FidelityFX CAS (18×18 LDS HDR) | 1920×1080 FP16 | **0.070 ms/frame** | >14,000 FPS, 0 NaN/Inf |
| `GfxCore.aux2` Jimenez 13-Tap 6-Mip Bloom | 1920×1080 FP16 | **0.150 ms/frame** | ~6,667 FPS, 0 NaN/Inf |
| `Mesh3D.aux2` 4×MSAA PBR + 2048² Shadow Map | 1920×1080 FP16 | **0.154 ms/frame** | **6,499 FPS** (~871× vs CPU 134 ms) |
| `ColorIO.aux2` 4-Way LDS GPU Scopes (incl. 116 KB readback) | 1920×1080 stride=1 | **0.220 ms/frame** | 4,545 FPS (all 2,073,600 px) |
| `CompKit.aux2` Burt-Adelson 5-Level Laplacian Blend | 1920×1080 FP16 | **0.309 ms/frame** | **3,240 FPS** |
| `SmartFX.aux2` Depth + MS-GGX + WRS Relight | 1920×1080 FP16 | **0.341 ms/frame** | **2,936 FPS** |
| `ParticleFX.aux2` GPU Particles (262,144 particles) | 1920×1080 FP16 | **0.481 ms/frame** | **2,079 FPS** |
| `CompKit.aux2` 4-Level GPU Optical Flow + RSMB | 1920×1080 FP16 | **0.572 ms/frame** | **1,750 FPS** |
| `ParticleFX.aux2` GPU Particles (1,048,576 / 1M particles) | 1920×1080 FP16 | **1.016 ms/frame** | **984 FPS**, 0 NaN/Inf |
| `ParticleFX.aux2` GPU 2D MLS-MPM (65,536 Snow SVD particles) | 128×128 grid / 1080p | **1.479 ms/frame** | **676 FPS**, 0 NaN/Inf |
| `ParticleFX.aux2` 3D Volumetric Clouds (48-step raymarch) | 1920×1080 FP16 | **3.449 ms/frame** | 290 FPS |
| `aul2box_core.mod2` Screened Poisson Exact 2D DCT-II | 64×64 / 97×63 | **0.339 ms / 0.832 ms** | `seamless offset err = 0` |
| `aul2box_core.mod2` 3D PGA Motor AVX2 Batch Transform | 10,000 points | **0.600 ms** | `isometry err = 2.9e-6` |
| `aul2box_core.mod2` CPU 2D MLS-MPM (AVX2) | 16,380 particles × 8 substeps | **13.08 ms/frame** | 63/63 core unit tests passed |
| `AudioKit.aux2` DSP + Beat MIR (AVX2) | 48 kHz Stereo | Real-time, 0 drops | BS.1770-4 `-19.993 LUFS` (target `-20.0`), LR4 ripple `< 0.028 dB`, 120 BPM error `0` frames |

---

## 4. Complete Index of All 48 User Scripts (26 `@Aul2Box_*` / 129 `@` Sub-Scripts)

All **48 user scripts** (plus hidden `Script\@Aul2Box_Shader.anm2`, totaling **49 Script2 files and 196 embedded HLSL 5.0 shaders**) are organized into 4 suites:
- **`[Aul2Box_Pack]\`**: **26 `@Aul2Box_*` multi-section bundles / 129 focused `@Section` sub-scripts** across all 5 AviUtl2 categories (**16** `.anm2`, **7** `.obj2`, **1** `.tra2`, **1** `.cam2`, **1** `.scn2`), using concise Japanese base `@Section` names & compact labels automatically translated via the 4-language `.aul2` pack set.
- **`[Aul2Box_FX]\`**: **10 flagship HDR / GPU / physics scripts** (6 `.anm2` + 4 `.obj2`).
- **`[ExEdit_Plus]\`**: **5 classic ExEdit extension packs** (**55** classic sub-scripts).
- **Native Plugin Companions**: **7 scripts** (4 `.anm2` + 3 `.obj2`).

### 4.0 Five Signature Workflow Highlights

1. **12-Section Stackable `rikky`-Style Particle Pipeline (`@Aul2Box_Particle.anm2`)**:
   - Instant single-effect use: attach **`@粒子本体`** to any image/text/shape to turn it into sprite particles immediately;
   - **Modular stackable mode**: enable `待機合成` (Defer Composite) on `@粒子本体`, stack any combination of modifiers below it — **`@発生パス`** (Grid/Sphere/Ring/Line/Helix/Heart), **`@寿命と表裏`** (Life Scale/Fade/Flip), **`@回転と向`** (3D Spin/Billboard/Velocity Align), **`@風と乱流`** (Gravity/Wind/3D Curl/Vortex/Drag), **`@集結と引力`** (Anchor Attract/Repel/Funnel), **`@衝突バウンド`** (Floor/Wall/Sphere Bounce), **`@変色と音`** (Oklab Color/Color Bus/Audio Band), **`@軌跡と線`** (Ribbon Trails/Plexus Links) — and terminate with **`@粒子出力`** (Sub-Animation/Depth Sort/Blend/Batch Render). Zero-GC state passes via `_G._AUL2_BUS.particle_pipe` (`B.bus.particle_pipe`). Also includes standalone **`@粒子化崩解`** (Pixel Shatter / Voronoi Glass / MLS-MPM 4-material disintegration) and **`@格子粒子`**.
2. **Zero-Copy GPU Luma Map → 8-Shape Analytic Halftone Cutout (`@Aul2Box_Mask.anm2`)**:
   - Attach **`@輝度マップ保存`** to any driver layer (slots `1..16`; channel Luma/Alpha/R/G/B; optional hide source) to stash the texture directly in VRAM (`cache:aul2_luma_1..16`, metadata via `B.bus.set_luma`, 0 CPU readbacks);
   - Attach **`@ハーフトーン抜`** to the target layer with Driver = `保存輝度` or `複合` on the same slot — HLSL binds `cache:aul2_luma_N` straight to `t1` and cuts out **8 `fwidth`-antialiased geometric halftone shapes** (Circle / Square / Diamond / Hexagon / Triangle / Line Screen / Morphing Cross / 5-Point Star)! The saved slot also drives **`@図形マスク`** directly.
3. **Ultra-Simple 1-Script Puppet Pin Warp (`@Aul2Box_Lens.anm2` → `@パペット`)**:
   - Single-script **2–12 interactive puppet pins** with Auto/Manual reference placement and Rigid/Similarity/Elastic MLS models — uses native `aul2box_core.puppet_deform` and seamlessly falls back to the 12-pin GPU shader `mls_puppet12_hdr`.
4. **Clean Anti-Black-Edge Random Strip Warp (`@Aul2Box_Stylize.anm2` → `@ランダム帯`)**:
   - Clean block/random/sine/grid-step strip displacement at arbitrary angles with end-taper protection, optional RGB split, and default **`自動鏡` (Auto-Mirror)** edge wrapping that eliminates black gaps.
5. **Cross-Layer Screen Color Picker & Oklab Bus (`@Aul2Box_PixelCloud.anm2` → `@色取得`)**:
   - Place **`@色取得`** (`送信のみ` or `送信と表示`) on a source/background layer to sample 1–8 anchor points and extract a K=2..8 Oklab palette into `_G._AUL2_BUS.colors[1..16]`; downstream layers receive it with `@色取得` (`受信再着色`: Average / Nearest / Luma Ramp / Duotone), or feed `@変色と音` particles and `@定番色調` so motion graphics react live to footage color.

---

### 4.1 Animation Effects / Filters (`.anm2`, 27 Files)

#### A. `[Aul2Box_Pack]` 16 `@Aul2Box_*.anm2` Bundles / 91 Focused `@Section` Sub-Scripts

> Note: Canonical Japanese `@Section` keys match AviUtl2 `.aup2` / `.aul2` identifiers verbatim and display in English automatically when `English.Aul2Box_Pack.aul2` is active.

| # | Script File & Menu Group | Canonical `@Section` | English Role & Built-In Modes |
|---:|---|---|---|
| 1 | `@Aul2Box_Audio.anm2`<br/>`Aul2Box\音連動` (2) | `@音リアクト` | Audio Reactive FX: 84-bin CQT / 12-pitch Chroma / Beat Onset / 3-Band + 2nd-order spring + HDR glow & 7-band CA |
| | | `@音声バス` | Audio Bus Publisher: extracts 6 MIR metrics into `_G._AUL2_BUS.audio` for tracks, particles & cross-layer sync |
| 2 | `@Aul2Box_Blur.anm2`<br/>`Aul2Box\ぼかし` (7) | `@抗閃光発光` | Anti-Flicker HDR Bloom: Jimenez 13-Tap Bloom / Dual-Kawase Karis Glow |
| | | `@CAS鮮鋭化` | AMD FidelityFX CAS Contrast-Adaptive Sharpening |
| | | `@光条星芒` | Multi-ray diffraction Star Glint with spectral fringe dispersion |
| | | `@レンズボケ` | Lens Bokeh: Polygonal Iris Bokeh (Circle/5–9 blades) / Linear Gaussian / Tilt-Shift DOF |
| | | `@動感ブラー` | Motion Blur: Spin / Radial / Directional / Swirl / Hard Smear (Spin/Radial/Dir) / One-Sided Comet |
| | | `@エッジ保持` | Edge-Preserving & Scatter Blur: Bilateral / Guided / Median / Random Scatter (Dir/Spin/Radial) |
| | | `@畳み込み核` | 8 Custom 3×3 & 5×5 Convolution Kernel Presets (Sharpen/Edge/Emboss/Smooth/Highpass/Boost/1st & 2nd Deriv) |
| 3 | `@Aul2Box_Color.anm2`<br/>`Aul2Box\色調補正` (8) | `@シネマ調色` | Cinema Grade: Oklab/Oklch adjustments + 6 tone mappers (Off / AgX / AgX Punchy / Khronos PBR Neutral / ACES / Reinhard) |
| | | `@グラデ地図` | Gradient Map & 2D Spatial Gradients: Luma Map / Linear / Radial / Conical / 4-Corner / Rainbow (Oklab/Oklch/Linear) |
| | | `@3DLUT` | 3D `.cube` Tetrahedral LUT, 3 built-in film looks (Teal-Orange/Kodak/Neon) & Wasserstein Reference Color Transfer |
| | | `@減色と形態` | Color Quantization (GPU/Wu/K-Means++) + Morphology (Dilate/Erode/Open/Close/Grad/TopHat/BlackHat) + Adaptive Threshold |
| | | `@ディザ二値` | 7 Dither & Binarize modes: IGN / R2 / Bayer / Ostromoukhov Error Diffusion / Otsu Auto / Fixed / STBN Blue Noise |
| | | `@印刷網点` | Print Halftone: CMYK / Mono / Line / RGB / Spot × 5 dot shapes (Circle/Diamond/Square/Line/Cross, alpha-aware) |
| | | `@ハレーション` | Dual-Layer Physical Film Halation |
| | | `@定番色調` | 15 Classic Color Presets & Tools: Bleach Bypass / Metal / Gold / Tritone / Pastel / Sepia / Invert / Mono / S-Curve / Neon / Shadow-Highlight / Channel Mix / Selective Color / Dual Heatmaps + Color Bus |
| 4 | `@Aul2Box_Fracture.anm2`<br/>`Aul2Box\破壊分割` (5) | `@ガラス破砕` | Voronoi Radial Shatter Physics / Cracked Glass Refraction |
| | | `@斬撃カット` | Katana Flash Slash + Parallel / Radial / Random-Angle Multi-Slicer |
| | | `@ジグソー` | Interlocking Jigsaw Puzzle Piece Shatter & Reassembly |
| | | `@ドミノ倒壊` | Horizontal/Vertical Domino Topple Chain + Bottom/Top/Center-Wave Tile Collapse |
| | | `@燃焼と溶解` | Blackbody HDR Burn / Viscous Fluid Melt Drip / 4- or 8-Connected Component (CCL) Auto-Split |
| 5 | `@Aul2Box_LayerBus.anm2`<br/>`Aul2Box\レイヤ連携` (6) | `@残像遅延` | Multi-Frame Afterimage Trail & Orbit Echo (Oklab hue shift, Normal/Add/Screen) |
| | | `@共有バッファ` | Cross-Layer Buffer Save / Load / 7 Blend Modes / Multi-Screen PiP Split |
| | | `@ボーンIK` | 2D/3D Bone Chain & FABRIK Inverse Kinematics (Define+Draw / Define Only / Child Follow) |
| | | `@疑似グループ` | Pseudo-Group Transform Bus (Parent Send / Child Delayed Follow & Quaternion Orbit) |
| | | `@視差配置` | Depth-Linked Multi-Plane Parallax Layout with automatic apparent-size compensation |
| | | `@前フレーム差` | Frame-to-Frame Motion Difference Extractor (Luma/RGB/Perceptual/Chroma → Motion/Mask/Neon/Heatmap) |
| 6 | `@Aul2Box_Layout3D.anm2`<br/>`Aul2Box\3D配置` (4) | `@3D配列` | 5 3D Layouts: Fibonacci Sphere / Lat-Lon Sphere / Polygon Orbit / Prism UV / 3D Grid |
| | | `@3D螺旋軌道` | PGA Motor ScLERP Spiral / Bishop RMF Spline Orbit / Constant-Arc-Length 3D Helix |
| | | `@3D貼付立体` | Layer-Mapped 3D Primitives: Cube / Sphere / Cylinder / Cone / Torus / 360° Equirectangular Dome |
| | | `@追従目標点` | Publishes current layer's 3D position to Camera Auto-Follow bus (`B.bus.set_target`) |
| 7 | `@Aul2Box_Lens.anm2`<br/>`Aul2Box\レンズ変形` (6) | **`@パペット`** | **Ultra-Simple 1-Script Puppet Pin Warp** (2–12 pins, Auto/Manual layout, Rigid/Similarity/Elastic MLS, Native/GPU) |
| | | `@レンズ歪み` | Brown-Conrady / Kannala-Brandt Fisheye / Optics Compensation / Polar + 5 Samplers (incl. EWA) + 7-Band CA |
| | | `@四点透視` | DLT 4-Point Perspective Homography (EWA antialiasing & 4 edge modes) |
| | | `@等角変形` | Analytic `SampleGrad` Conformal Warps: Mobius / Escher Droste Spiral / Poincare Hyperbolic Disk |
| | | `@タイル配置` | AE Motion Tile & 4-Way Seamless Mirror |
| | | `@光学波紋` | 10 Optical/Ripple Warps: Pinch / Wobble / Ripple 495 / Curved Wrap / Scroll / Optical Camo / Glass Sphere / Cat's-Eye Bokeh / Inertial Shake / UV Displace |
| 8 | `@Aul2Box_Light.anm2`<br/>`Aul2Box\光とGI` (4) | `@2D間接光` | 2D Radiance Cascades Real-Time GI (4 composites) / 2.5D Horizon Ambient Occlusion (GTAO) |
| | | `@体積光線` | Volumetric God Rays / Animated Water Caustics |
| | | `@プラズマ弧` | Saber-Style SDF Contour Plasma & Electric Arcs |
| | | `@光フレア` | Anamorphic Flare / 2.5D PBR Relighting / Planar Mirror / Screen-Space Reflections (SSR) |
| 9 | `@Aul2Box_Mask.anm2`<br/>`Aul2Box\マスク合成` (7) | **`@輝度マップ保存`** | **Zero-Copy GPU Luma/Mask Map Saver** (stores Luma/Alpha/R/G/B into `cache:aul2_luma_1..16`) |
| | | **`@ハーフトーン抜`** | **8-Shape Analytic `fwidth` Halftone Alpha Cutout** (Circle/Square/Diamond/Hex/Tri/Line/Cross/Star; Self/Linear/Radial/**Saved Luma `t1` Zero-Copy**/Hybrid) |
| | | `@図形マスク` | 8 Analytic Shape Masks: Rounded Rect / Grid / Mosaic / Diagonal Bands / Star / Wave / Noise / Saved Luma Slot |
| | | `@高度合成` | 36 HDR Blend Modes (sRGB/Linear/Oklab) + Alpha Cleanup / Despill / Keying |
| | | `@多帯域融合` | Burt-Adelson Multi-Band Laplacian Pyramid Blend / Screened Poisson Seamless Cloning |
| | | `@影とリム光` | Long Shadow / Area-Light Cone Shadow / Inner Shadow / 2D Rim Light / Shadow+Light / Cutout Edge / JFA Exact SDF Outline |
| | | `@解析ワイプ` | 5 Analytic Wipes: Clock / Radial Blinds / Fan / Diagonal / Luma Wipe |
| 10 | `@Aul2Box_Motion.anm2`<br/>`Aul2Box\動き演出` (8) | `@定番登場` | 5 Kinetic Entrances/Exits: TV Power On-Off / Elastic Pop / Stretch / Split / Stepped Strobe |
| | | `@カード折紙` | Card Front/Back Flip / Origami Fold / Slide Cut / Twitch Pulse |
| | | `@立体化` | Pixel 3D Extrusion (`aul2box_core.extrude_3d`) |
| | | `@展開と立方` | Box Unfold / Rubik's Cube / Vanishing-Point Room / Spiral Twister |
| | | `@複製配列` | Repeater (Linear/Radial/Grid/3D Helix) & Partition/Flex Dynamic Split |
| | | `@枠と輪郭` | Region Frame (4 styles) / GPU SDF Outline / `marching_squares` Contour Tracer |
| | | `@塗りと焦げ` | Zigzag Paint / Split / Pour Fill / Aura Emit / Film Burn |
| | | `@硝子と斜影` | Aero Frosted Glass Gloss / Diagonal Hatched Drop Shadow |
| 11 | `@Aul2Box_Particle.anm2`<br/>`Aul2Box\粒子` (12) | **`@粒子本体`** | **Stackable Particle Emitter** (6 emitter shapes; standalone draw or `待機合成` deferred pipeline) |
| | | `@発生パス` | Emission Path Modifier (Grid / Sphere / Ring / Line / Helix / Heart) |
| | | `@寿命と表裏` | Life Scale Curve (Linear/EaseOut/Arch/Elastic), Fade & Front/Back Flip Modifier |
| | | `@回転と向` | 3D Rotation, Camera Billboard, Velocity Alignment & Fixed Orientation Modifier |
| | | `@風と乱流` | Gravity, Directional Wind, 3D Curl Turbulence, Vortex & Air Drag Modifier |
| | | `@集結と引力` | Interactive Anchor Attraction/Repulsion & Funnel Convergence Modifier |
| | | `@衝突バウンド` | Floor, Side Wall & Sphere Bounce Collision Modifier |
| | | `@変色と音` | Oklab 2-Color/Rainbow/Velocity Tint, **Color Bus (`バス色`)** & Audio Band Reactive Modifier |
| | | `@軌跡と線` | Particle Ribbon Trails & Nearest-Neighbor Plexus Connecting Lines Modifier |
| | | `@粒子化崩解` | Pixel Shatter (TA-ready) / Voronoi Glass Shatter / 2D MLS-MPM 4-Material Continuum Disintegration |
| | | `@格子粒子` | Grid-Mask Particle Dissolve & Reveal Animation (4 sweep modes) |
| | | **`@粒子出力`** | **Stackable Particle Pipeline Renderer** (Sub-Anim / Depth Sort / 4 Blends / Tempbuffer or Direct 3D) |
| 12 | `@Aul2Box_Physics2D.anm2`<br/>`Aul2Box\粒子` (1) | `@2D剛体` | 2D Rigid Body Layer Connector (Dynamic/Static/Kinematic × Box/Circle/RoundBox/Capsule/Triangle; pairs with `@2D物理場`) |
| 13 | `@Aul2Box_PixelCloud.anm2`<br/>`Aul2Box\取色点群` (5) | **`@色取得`** | **Screen Color Picker, Oklab Palette Extractor & Cross-Layer Color Bus** (Send / Send+Swatches / Receive 4 Recolor modes) |
| | | `@点群変形` | Optimal Transport Point-Cloud Morphing (Sinkhorn OT / 3D Hilbert; Registered Cloud or 5 presets) |
| | | `@3D点群` | 3D Vertex Cloud, Wireframe Mesh & Constellation Links (GEN-VERTEX) |
| | | `@ドット立体` | GPU Dot Matrix (Circle/Square/Diamond/Hex/LED) & 3D Cube Voxelization |
| | | `@モザイク画` | Procedural Tile Mosaic Art (Ring/Diamond/Block/Frame/Cross/Auto-Mix) |
| 14 | `@Aul2Box_Stylize.anm2`<br/>`Aul2Box\スタイル` (7) | **`@ランダム帯`** | **Clean Random Strip & Block Warp** (Block/Random/Sine/Grid-Step, Auto-Mirror edge protection, Taper, RGB Split) |
| | | `@油絵筆致` | Anisotropic Kuwahara Oil Paint / Analytic Cross-Hatching / 3D GGX Voronoi Pointillism |
| | | `@線画スケッチ` | 12 Line-Art & Sketch modes: DoG / Scharr / Canny / Rough Line / Rough Edge / B&W & Color Pencil / Manga / Detail Boost / RF & NC / Dry Brush |
| | | `@ピクセル整列` | Fast Oklab Pixel Sorting (4 dirs) / Fractal Crystal / Offset Tiles / Voronoi / Honeycomb Bevel |
| | | `@デジタル崩壊` | PCG Glitch / Scanline Modulator / JPEG Artifacts / DCT Block Corruption |
| | | `@VHSテープ` | Physical NTSC YIQ Analog VHS Degradation / LED & CRT Low-Res Dot Matrix |
| | | `@クラフト加工` | Emboss / Watercolor Bleed / Layered Paper Cutout / Frosted Glass / Cel Shading |
| 15 | `@Aul2Box_Text.anm2`<br/>`Aul2Box\文字演出` (4) | `@TA定番演出` | 25 One-Click Kinetic TA Presets + 2nd-Order Spring Custom Ease + Typewriter (4 char order modes) |
| | | `@文字グリッチ` | Cipher Decode / Mojibake Glitch / IME Conversion Style (5 character sets) |
| | | `@文字ビート` | CQT Pitch & Band Beat-Sync Per-Char Bounce + Spring + Flash |
| | | `@文字組版` | 9 Text Layouts: Karaoke Sweep / Vertical Roll / Auto Background Box / Highlighter / Wave / Circle / 3D Helix / Fan / Tracking Align |
| 16 | `@Aul2Box_Utility.anm2`<br/>`Aul2Box\便利機能` (5) | `@ドット拡大` | Crisp Integer Nearest-Neighbor Pixel-Art Upscaler with optional pixel grid overlay |
| | | `@画面フィット` | Auto Canvas Fit (6 fit modes × 9 alignments + integer scale snapping) |
| | | `@XY微調整` | Independent XY Scale, Pivot Offset, Crop, Flip & Precision Coordinate/Rotation Adjustment (Add/Overwrite) |
| | | `@画像入出力` | Windows WIC Single/Sequence Image Loader & Safe PNG Exporter |
| | | `@間引と素数` | Strobe Frame-Hold Posterizer / Prime Sieve Badge Generator (`prime_sieve`) |

#### B. `[Aul2Box_FX]` Flagship Standalone Filters (6 Files)

| # | Script File | English Name | Menu Path | Built-In Modes & Typical Uses |
|---:|---|---|---|---|
| 17 | `[Aul2Box_FX]\FX_CinematicPost.anm2` | **Cinematic HDR Post Stack** | `Aul2Box_FX\Cinematic PostFX` | 5 tone mappers (AgX/PBR Neutral/ACES/Reinhard/Pass) + 6 LUT/transfer sources + Kuwahara / Kawase Bloom / 7-Band CA |
| 18 | `[Aul2Box_FX]\FX_FluidSim2D.anm2` | **2D MacCormack Fluid & Reaction-Diffusion** | `Aul2Box_FX\Fluid & Physics Sim` | 4 solvers (Auto GPU→CPU→HLSL / CPU / HLSL / Gray-Scott) + 4 emitters + 3 views + 4 Gray-Scott patterns |
| 19 | `[Aul2Box_FX]\FX_RadianceGI.anm2` | **2D Radiance Cascades GI** | `Aul2Box_FX\Lighting & GI` | 2 backends (Auto GPU→HLSL / HLSL) + 4 composite modes (HDR Add / Albedo Bounce / Irradiance / Full Glow) |
| 20 | `[Aul2Box_FX]\FX_Relight25D.anm2` | **2.5D PBR Relighting & Optics** | `Aul2Box_FX\Lighting & GI` | 3 height sources + Point/Dir light + JFA auto-bevel normals + Aniso GGX/Clearcoat/Sheen/Iridescence + GTAO/SSR/God Rays/Caustics |
| 21 | `[Aul2Box_FX]\FX_TurbulenceWarp.anm2` | **Turbulence & Geometric Warp Suite** | `Aul2Box_FX\Turbulence & Warp` | 9 modes: Bridson SDF Curl / OpenSimplex2S / Perlin-Worley & Voronoi / Gabor & Phasor / Liquify / MLS Rigid / Conformal & EWA / POM / Page Curl |
| 22 | `[Aul2Box_FX]\FX_XPBD_Physics.anm2` | **Unified XPBD Physics (Shatter/Cloth/Soft)** | `Aul2Box_FX\Fluid & Physics Sim` | 3 engines: Voronoi Shatter / XPBD Cloth Flag / XPBD Soft Body with deterministic timeline scrubbing |

#### C. `[ExEdit_Plus]` Classic Extension Animation Pack (1 File, 25 Sub-Scripts)

| # | Script File | English Name | Menu Path | All 25 Sub-Scripts |
|---:|---|---|---|---|
| 23 | `[ExEdit_Plus]\@ExEdit_Plus.anm2` | **ExEdit Aul2Box Animation Pack** | `ExEdit Aul2Box` | Tremble / Pendulum / Bound / ZoomCoordinate(Individual) / FromOffscreen / FromRandom / FromReducing / FromAbove / FromBouncing / FromSpreading / FromRising / FromNowhere / RepeatMove / RotateCoordinate(Individual) / Cube(Camera) / Sphere(Camera) / Shatter / Blink / FromBlinking / Transformation / Transformation(Camera) / Reel Spin / Kaleidoscope / CircleLayout / RandomLayout |

#### D. Native `.aux2` Companion Animation Filters (4 Files)

| # | Script File | English Name | Menu Path | Modes |
|---:|---|---|---|---|
| 24 | `[ColorIO]\ColorIO_ACES.anm2` | **ColorIO ACES 2.0 Cinema Grading** | `ColorIO\ACES Color Grading` | 10 Log/HDR IDTs × 7 ODTs + Bradford WB + LGG + 6-sector curves + Scopes bridge (with HLSL fallback) |
| 25 | `[CompKit]\CompKit_ProFX.anm2` | **CompKit ProFX Unified VFX Suite** | `CompKit` | 7 modes: RSMB / Flow Retime & Datamosh / SVGF Denoise / IBK Keyer / Optical Flares / Z-Defocus / Planar Stabilizer |
| 26 | `[PerfOpt]\PerfOpt_ProfilerHUD.anm2` | **PerfOpt Live Profiler HUD & Benchmark** | `PerfOpt\Profiler & Optimization` | 3 modes: Live Telemetry HUD / LuaJIT Trace & NYI X-Ray / Fast GPU Blur/Glow/Outline Benchmark |
| 27 | `[SmartFX]\SmartFX_NeuralFX.anm2` | **SmartFX NeuralFX Unified Suite** | `SmartFX\NeuralFX` | 4 modes: Anime4K-v4 / Monocular Depth & 3D Relight / Guided Smart Matting / Joint NLM Denoise (with HLSL fallback) |

---

### 4.2 Custom Objects (`.obj2`, 15 Files)

#### A. `[Aul2Box_Pack]` 7 `@Aul2Box_*.obj2` Bundles / 24 Focused `@Section` Sub-Scripts

| # | Script File & Menu Group | Canonical `@Section` | English Role & Built-In Modes |
|---:|---|---|---|
| 28 | `@Aul2Box_GFX.obj2`<br/>`Aul2Box\図形生成` (8) | `@インク飛沫` | Viscous `smin` Ink Splatter & Paint Splash Generator |
| | | `@紙飛行機` | 3D Origami Paper Airplane Flock & Multi-Color Confetti Generator |
| | | `@スマート矢印` | Analytic SDF Smart Arrows: Straight / Cubic Bezier / Arc / Double-Ended / Callout Pointer |
| | | `@魔法陣HUD` | Procedural Geometric Magic Circle & Sci-Fi Target-Lock HUD |
| | | `@和柄模様` | 7 Traditional Japanese & Graphic Seamless Patterns (Ichimatsu / Houndstooth / Yagasuri / Asanoha / Tartan / Polka / Stripes) |
| | | `@装飾枠線` | 6 Decorative Borders: Dashed Box / Barcode / Wobbly Frame / Scribble / Ruled Lines / CAD Grid |
| | | `@分岐稲妻` | Recursive Branching Lightning Plasma with HDR Corona Glow |
| | | `@時計と図表` | Clock / Pie & Bar Charts / Tournament Bracket / Retro Fake Window UI / 5×7 Dot Matrix Text |
| 29 | `@Aul2Box_Model3D.obj2`<br/>`Aul2Box\3D図形` (2) | `@3Dモデル` | Wavefront `.OBJ` & MMD `.PMD` loader with Loop subdivision & 8×8 tiled PBR rasterizer (4 tone mappers) |
| | | `@基本3D立体` | 8 Procedural 3D Primitives (Sphere / Box / Torus / 5 Platonic Solids) PBR rasterizer |
| 30 | `@Aul2Box_PhysicsWorld.obj2`<br/>`Aul2Box\粒子` (1) | `@2D物理場` | 2D Rigid Body Physics World Manager (gravity, walls, sloped terrain, debug wireframe/velocity; pairs with `@2D剛体`) |
| 31 | `@Aul2Box_Sim.obj2`<br/>`Aul2Box\物理生成` (4) | `@10万粒子` | 100K AVX2 SoA Particles (4 emitters × 5 force fields incl. Lorenz/Aizawa/Thomas/Halvorsen attractors) |
| | | `@連結と群衆` | Spatial-Hash Plexus Link Network & 3D Boids Flocking Simulation |
| | | `@流体と波紋` | 6 Visual Sims: 2D MacCormack Ink Fluid / Interference Ripples / Iridescent Soap Bubbles / 3D Snow / 3D Rain / Speed Lines |
| | | `@連続体MPM` | 8 Continuum & Physics Modes: 2D MLS-MPM (Liquid/Jelly/Snow/Sand) + Unified XPBD (Rigid/Cloth/Soft/Fracture) |
| 32 | `@Aul2Box_Spectrum.obj2`<br/>`Aul2Box\音図形` (3) | `@棒スペクトル` | 84-Bin 12-TET Musical CQT Spectrum Bars (2D Bars / 3D Perspective Mountain Grid) |
| | | `@円スペクトル` | Circular Radial Spectrum Ring / 12-Pitch Harmonic Chromagram Wheel |
| | | `@波形オシロ` | Rolling Time-Domain Oscilloscope / HDR Neon Waveform Ribbon |
| 33 | `@Aul2Box_Spline.obj2`<br/>`Aul2Box\曲線パス` (3) | `@滑らか曲線` | 4 Smooth Curves (Catmull-Rom / Bezier / TCB / GL5 Rational NURBS) × 4 stroke width profiles |
| | | `@3Dリボン` | Twist-Free Wang Bishop RMF 3D Ribbon / Tube / Cross-Ribbon (Helix / Lissajous / Free + PGA Twist) |
| | | `@移動軌跡線` | Live Motion Trail Ribbon (Auto-Track / Target Bus Follow / Procedural Orbit) |
| 34 | `@Aul2Box_Text3D.obj2`<br/>`Aul2Box\文字図形` (3) | `@立体文字` | 3D PBR Extruded Text / 3-Channel MSDF Vector Text / 3D Neon Wireframe Outlines |
| | | `@ネオン面取字` | Analytic $C^2$ SDF Bevel & Neon Contour Typography (Chamfer / Round / Smooth $C^2$ profiles + specular) |
| | | `@パス文字` | Text-on-Path Layout (Arc / Circle / Sine Wave / Cubic Bezier) |

#### B. `[Aul2Box_FX]`, `[ExEdit_Plus]` & Native Plugin Companion Objects (8 Files)

| # | Script File | English Name | Menu Path | Modes |
|---:|---|---|---|---|
| 35 | `[Aul2Box_FX]\FX_AudioMIR.obj2` | **84-Bin 12-TET CQT Audio Visualizer** | `Aul2Box_FX\Audio MIR` | 84-key CQT Bars + Chroma Ring / Circular Harmonic Mandala / 7-Octave Pitch Spiral |
| 36 | `[Aul2Box_FX]\FX_PBR_3D.obj2` | **3D Z-Buffered PBR Renderer** | `Aul2Box_FX\3D Rendering` | 5 models (Sphere/Torus/Cube/DQ-Skinned Twist Torus/`.obj`) × 4 tone mappers + Turquin multi-scatter & thin-film |
| 37 | `[Aul2Box_FX]\FX_Particles100K.obj2` | **100K AVX2 Particles & RMF Ribbons** | `Aul2Box_FX\Fluid & Physics Sim` | 8 force fields (Curl/4 Attractors/Biot-Savart/Boids/SPH) + Bishop RMF 3D ribbons + layer SDF collision |
| 38 | `[Aul2Box_FX]\FX_SDF_Raymarch.obj2` | **3D SDF Raymarching Studio** | `Aul2Box_FX\3D Rendering` | 4 procedural 3D presets (Iridescent CSG / Glass Prism / Helical Lattice / Twisted Monolith, pure GPU HLSL) |
| 39 | `[ExEdit_Plus]\@ExEdit_Plus.obj2` | **ExEdit Aul2Box Object Pack** | `ExEdit Aul2Box` | **15 sub-objects**: Speed Lines / Scanlines / Counter / LensFlare / Cloud / Star / Snow / Rain / RandomItem(Camera) / LineTrace / Fan Shape / Polygon / BokehLightAmount / Flare / WaterSurface |
| 40 | `[Mesh3D]\Mesh3D_HardwarePBR.obj2` | **Mesh3D Hardware PBR 3D Bridge** | `Mesh3D` | 6 model sources (5 procedural + `.glb`/`.gltf`/`.obj`/`.pmx`) × 6 views × 5 tone mappers |
| 41 | `[ParticleFX]\ParticleFX_GPU.obj2` | **ParticleFX GPU Particles & Volumetrics** | `ParticleFX\GPU Volumetric & 1M Particles` | 4 modes: 1M GPU Particles / 3D Volumetric Clouds / 3D Volumetric Fire & Smoke / Depth God-Ray Fog |
| 42 | `[TextVec]\TextVec_Motion.obj2` | **TextVec SVG/Lottie, MTSDF & Shapes** | `TextVec\Vector & MTSDF Motion` | 3 engines: SVG & Lottie Vector / DirectWrite Variable Fonts & MTSDF / Parametric MG Shape Layer |

---

### 4.3 Motion Tracks (`.tra2`, 2 Files)

| # | Script File & Menu Group | Canonical `@Section` | English Role & Built-In Modes |
|---:|---|---|---|
| 43 | `[Aul2Box_Pack]\@Aul2Box_Ease.tra2`<br/>`Aul2Box\イージング` (4) | `@解析補間`<br/>`@物理バネ`<br/>`@ベジェ速度`<br/>`@間引と音連動` | - **`@解析補間`**: 41 Penner easings / Centripetal Catmull-Rom / TCB / Euler Clothoid ($G^2$) / Wang-Hash Stepped & Smooth Random<br/>- **`@物理バネ`**: AE-grade 2×2 matrix-exponential analytical 2nd-order spring ($C^1$ endpoint closure)<br/>- **`@ベジェ速度`**: AE Keyframe Velocity Influence Graph / $10^{-15}$ Newton-Raphson Cubic Bezier<br/>- **`@間引と音連動`**: Posterized step-hold / Audio Bus (`_G._AUL2_BUS.audio`) reactive link |
| 44 | `[ExEdit_Plus]\@ExEdit_Plus.tra2`<br/>`ExEdit Aul2Box` (2) | `@補間移動` / `@回転` | Classic Interpolation & Continuous Rotation |

---

### 4.4 Camera Controls (`.cam2`, 2 Files)

| # | Script File & Menu Group | Canonical `@Section` | English Role & Built-In Modes |
|---:|---|---|---|
| 45 | `[Aul2Box_Pack]\@Aul2Box_Camera.cam2`<br/>`Aul2Box\カメラ` (4) | `@螺旋カメラ`<br/>`@カメラ揺れ`<br/>`@平行カメラ`<br/>`@自動追従` | - **`@螺旋カメラ`**: 3D PGA Motor ScLERP rigid spiral camera (6 easings) / Smooth Orbit / Native MMD `.vmd` camera import<br/>- **`@カメラ揺れ`**: Multi-frequency damped inertial 3D shake / Handheld breathing & smartphone motion<br/>- **`@平行カメラ`**: Ultra-narrow-FOV Orthographic & Isometric projection camera<br/>- **`@自動追従`**: Cross-layer target auto-follow (from `@追従目標点`) / Camera state bus save & relative offset restore |
| 46 | `[ExEdit_Plus]\@ExEdit_Plus.cam2`<br/>`ExEdit Aul2Box` (3) | `@手ぶれ` / `@目標中心回転` / `@目標サイズ固定視野角` | Classic CameraShake / RotateBaseTarget / ViewAngleBaseTarget (Dolly Zoom) |

---

### 4.5 Scene Transitions (`.scn2`, 2 Files)

| # | Script File & Menu Group | Canonical `@Section` | English Role & Built-In Modes |
|---:|---|---|---|
| 47 | `[Aul2Box_Pack]\@Aul2Box_Transition.scn2`<br/>`Aul2Box\切替演出` (6) | `@多帯域切替`<br/>`@網点ディザ切`<br/>`@シャッター切`<br/>`@3D回転切替`<br/>`@モザイク切替`<br/>`@波紋と閃光切` | - **`@多帯域切替`**: Burt-Adelson 4-level Laplacian multi-band blend (Directional / Radial / Full)<br/>- **`@網点ディザ切`**: Halftone dots / 8×8 Bayer dither / Non-uniform luma dissolve<br/>- **`@シャッター切`**: Mechanical multi-blade shutter / Iris open & close / Diagonal blinds<br/>- **`@3D回転切替`**: Horizontal & vertical 3D cube spin / 3D depth swap / 3D cylinder roll<br/>- **`@モザイク切替`**: Mosaic T / Grid tile reveal / Split slide<br/>- **`@波紋と閃光切`**: Geodesic organic ripple / High-speed Whip Pan, Zoom & Spin / HDR Flash |
| 48 | `[ExEdit_Plus]\@ExEdit_Plus.scn2`<br/>`ExEdit Aul2Box` (10) | `@発光` / `@レンズブラー` / `@ドア` / `@起き上がる` / `@リール回転(シーン)` / `@図形ワイプ` / `@図形で隠す` / `@図形で隠す(放射)` / `@砕け散る(シーン)` / `@ページめくり` | 10 Classic transitions: Bloom / LensBlur / Door / Stand Up / Reel Spin / Figure Wipe / Figure Hide / Radial Figure Hide / Shatter / Page Curl |

---

## 5. Performance Tuning & Troubleshooting

### 5.1 Using the `PerfOpt` Performance Monitor Dock

Open View → **`PerfOpt Performance Monitor`** inside AviUtl2:
- **Frame Time (ms)**: Live `EMA`, `P95`, and `Max` frame times compared directly against your frame budget (`16.67 ms` at 60 FPS).
- **DXGI VRAM & Host RAM**: Real-time GPU memory usage vs OS DXGI budget and host working set, color-coded green (`OK`), amber (`WARN`), and red (`CRIT`).
- **Top Hotspots**: Highlights the slowest scripts/filters and crucially **`RB` (GPU→CPU Readback count)** — any script with `RB > 0` every frame is a prime candidate to replace with a `PerfOpt` fast filter or pure HLSL shader.
- **Quick Actions**:
  - **`Audit Timeline`**: One-click scan for heavy blur/outline stacks, legacy pixel readback scripts, and excessive nesting.
  - **`Purge VRAM Pool`**: Immediately flushes `PerfOpt` VRAM pools and broadcasts cooperative eviction across registered plugins.
  - **`Reset Stats`**: Clears historical counters for clean before/after comparisons.

> For an on-canvas telemetry overlay or live LuaJIT Trace/NYI abort diagnostics, attach `Script\[PerfOpt]\PerfOpt_ProfilerHUD.anm2` to an upper filter object.

### 5.2 Offline Auditing with `Tools\perfopt_cli.py`

Requires Python 3.9+ (installed at `Plugin\PerfOpt\Tools\perfopt_cli.py` in release packages, or `Tools\perfopt_cli.py` in this repo):

```powershell
# 1. Audit Script2 files (including real fxc.exe /WX /Ges /O3 shader compilation)
python Tools\perfopt_cli.py audit-scripts "C:\ProgramData\aviutl2\Script"

# 2. Fast static LuaJIT / NaN / BOM audit (HIGH+ severity, skip fxc)
python Tools\perfopt_cli.py audit-scripts "C:\ProgramData\aviutl2\Script" --no-fxc --severity HIGH

# 3. Audit x64 .aux2 / .mod2 PE security hardening & AVX2 isolation
python Tools\perfopt_cli.py audit-binaries "C:\ProgramData\aviutl2\Plugin"

# 4. Preview safe automated fixes (strip UTF-8 BOM, fix common LuaJIT pitfalls; dry-run)
python Tools\perfopt_cli.py fix --dry-run "C:\ProgramData\aviutl2\Script\MyPack"

# 5. Apply safe fixes in place (outputs strict UTF-8 without BOM)
python Tools\perfopt_cli.py fix --apply "C:\ProgramData\aviutl2\Script\MyPack"

# 6. Generate a full Markdown health & performance report
python Tools\perfopt_cli.py report "C:\ProgramData\aviutl2" -o au2_health_report.md
```

### 5.3 Log Diagnostics & Common Issues

AviUtl2 logs live in **`C:\ProgramData\aviutl2\Log\`** (or portable `<aviutl2.exe dir>\data\Log\`). Open the newest timestamped log when troubleshooting:

| Symptom | Common Cause | Resolution |
|---|---|---|
| Scripts/plugins missing after install | AviUtl2 was not restarted, or files were nested deeper than 1 subfolder | Restart AviUtl2; ensure `Script\` and `Plugin\` contain at most 1 subfolder level (e.g., `Script\[Aul2Box_Pack]\@Aul2Box_Blur.anm2`) |
| "Clear Cache" doesn't refresh edited `--track@` sliders | AviUtl2's Clear Cache reloads Lua & HLSL only — **not header parameter declarations** | Restart AviUtl2 after adding/editing `--track@`, `--select@`, or `--check@` headers |
| Log reports `RequiredVersion` mismatch | Host is older than AviUtl2 v2.00 beta35 (`2003500`) | Upgrade AviUtl2 to the latest release (v2.1.23+ recommended) |
| Embedded HLSL compile error in log | Third-party edit triggered `/WX` warning-as-error in `--[[pixelshader@...]]` | Run `perfopt_cli.py audit-scripts <script>` to locate exact `X3556`/`X3577` lines |
| `@連続体MPM`, `@立体化`, or `@3Dモデル` reports missing native module | Copied scripts without placing `aul2box_core.mod2` or `aul2box.lua` in `Script\` root | Ensure `Script\aul2box.lua`, `Script\aul2box_core.mod2`, and `Script\@Aul2Box_Shader.anm2` sit in the `Script\` root |
| `@粒子本体` + stacked modifiers produce no output | `待機合成` (Defer Composite) is checked on `@粒子本体` without a terminating `@粒子出力` | Add `@粒子出力` at the end of the effect stack, or uncheck `待機合成` for single-section use |
| `@ハーフトーン抜` with `保存輝度` shows no mask | Driver layer lacks `@輝度マップ保存` or slot numbers (`1..16`) don't match | Place driver layer above target layer (smaller layer index) with matching slot numbers |
| Custom `.onnx` path ignored in `SmartFX` | UNC network path blocked (NTLM leak protection) or DirectML/ONNX Runtime not present | Place `.onnx` models on a local drive; built-in 15 precompiled CNN/guided-filter shaders work out of the box without `.onnx` |
| High VRAM usage during 4K multi-layer export | Concurrent history pools across multiple GPU plugins | Click `Purge VRAM Pool` in `PerfOpt Performance Monitor` or run `Edit -> Clear Cache`; set `Sample Stride` to `2` or `4` in `ColorIO GPU Scopes` |

For bug reports, feature requests, or support, please open an issue on [GitHub Issues (`https://github.com/nsYW/Aul2Box/issues`)](https://github.com/nsYW/Aul2Box/issues) or visit the [Aul2Box Repository](https://github.com/nsYW/Aul2Box).

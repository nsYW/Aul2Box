[English](README.md) | [简体中文](README.zh-CN.md) | [日本語](README.ja.md) | [한국어](README.ko.md) | [GitHub Repository](https://github.com/nsYW/Aul2Box) | [Releases](https://github.com/nsYW/Aul2Box/releases) | [Issues](https://github.com/nsYW/Aul2Box/issues)

# Aul2Box v2.0.0 for AviUtl ExEdit2 (AviUtl2)

> **Unified Native x64 Plugins, Zero-Copy D3D11 FP16 GPU Engines, HLSL 5.0 Shader Library & Complete Rewritten Script2 Suite for AviUtl ExEdit2 (AviUtl2).**

Built strictly on the official `aviutl2_sdk` C ABI (**zero binary hooks, zero memory patches, static `/MT` CRT, Windows system DLLs only**, `RequiredVersion() == 2003500`), Aul2Box delivers hardware-accelerated rendering, real-time profiling, and **129 focused `@` sub-scripts** across all five AviUtl2 script categories with full weekly-update immunity and clean runtime isolation.

---

## Architecture Highlights

All core math, geometry, color science, easing, zero-GC profiling, HLSL 5.0 shaders, and native compute modules converge into **three single canonical entry points** (zero duplicated core libraries, zero legacy shims):

1. **`Script/aul2box.lua` (`local B = require("aul2box")`)** — Unified 18-module LuaJIT 2.1 core library covering NaN-safe math & bitwise ops, 3D Vec3/Quat/DualQuat/Dual AD, 3D Projective Geometric Algebra `R_{3,0,1}` Motors (`B.pga`), Oklab/Oklch/JzAzBz/CIEDE2000 & AgX / Khronos PBR Neutral tone mapping, 3D `.cube` LUTs, Wang double-reflection Bishop RMF (`B.bishop_frame`), GL5 arc-length rational NURBS (`B.nurbs`), Bertolazzi-Frego Clothoids (`B.clothoid`), AE-grade 2×2 matrix-exponential analytical springs (`B.spring`), 60+ easings, Philox/PCG32/IGN/R2/OpenSimplex2S/Curl/Worley noise, 2D MLS-MPM continuum physics (`B.mpm`), PDE/topology wrappers, 35 high-level GPU shader pipelines, zero-GC memory pools & profiler (`B.opt`), plus **6 cross-layer & creative modules** (`B.bus`, `B.caps`/`B.has_plugin`, `B.harmony`, `B.utf8`, `B.time`, `B.poly`).
2. **`Script/aul2box_core.mod2`** — Unified x64 C++20/AVX2 native script module (**183** exported functions via `obj.module("aul2box_core")` / `B.core()`), linking **zero** Lua DLL symbols so it runs identically under both LuaJIT 2.1 and `--script:lua` (Lua 5.1).
3. **`Script/@Aul2Box_Shader.anm2`** — Unified hidden HLSL 5.0 shader library (**10** `--hidemenu` sections, **53** shaders; **196** embedded HLSL 5.0 shaders across all **49** Script2 files in the suite, 100% compiled clean under `fxc.exe /WX /Ges /O3` with IEEE-754 finiteness guards).

---

## 9 Native `.aux2` Plugins & Cross-Plugin Zero-Copy GPU Bus

All **10** x64 native binaries (`aul2box_core.mod2` + 9 `.aux2` plugins) export **253** script functions (**183** in `aul2box_core.mod2` + **70** across the 9 `.aux2` plugins) and embed **97** precompiled DXBC shaders. GPU plugins exchange textures directly on the shared `ID3D11Device` via header-only [`NativeSrc/PublicSDK/aul2box_bus.hpp`](NativeSrc/PublicSDK/aul2box_bus.hpp) (`ScopedSrvRef`, 0 bytes PCIe copy, 0 `LoadLibraryW` pinning):

| Binary | Script Module | Exports | Precompiled DXBC | Core Capabilities |
|---|---|---:|---:|---|
| `Script/aul2box_core.mod2` | `aul2box_core` | 183 | 0 (AVX2/SSE2) | 3D PBR rasterizer, BVH, AVX2 particles/fluid/XPBD, 2D MLS-MPM, Shewchuk predicates, DCT-II Poisson, Heat Geodesics, Helmholtz, VMD/glyph/WIC I/O |
| `Plugin/GfxCore/GfxCore.aux2` | `GfxCore_GPU` | 10 | 11 | Zero-copy HDR 2D Radiance Cascades GI, Jimenez 13-Tap 6-Mip Bloom, MacCormack fluid, JFA+1 SDF, Anisotropic Kuwahara, 3D LUT; exports `STBN` 3D blue-noise bus |
| `Plugin/PerfOpt/PerfOpt.aux2` | `PerfOpt` | 16 | 16 | Zero-hook fast DXBC filters (Blur/Glow/Outline/Anime4K-CAS/Oklab Key/Noise), 1.2 KB GPU reduction, live dockable Performance Monitor, Timeline Auditor & VRAM governance bus |
| `Plugin/AudioKit/AudioKit.aux2` | `AudioKit_Bridge` | 4 | 0 (AVX2) | 6-band EQ, 3-band LR4 Dynamics + BS.1770-4 LUFS limiter, 8-ch Hadamard FDN Reverb, WSOLA pitch/vocal tools, undoable BPM/beat/onset timeline automation |
| `Plugin/Mesh3D/Mesh3D.aux2` | `Mesh3D` | 5 | 6 | Hardware D3D11 4×MSAA PBR, 2048² PCF soft shadows, `.glb`/`.gltf`/`.obj`/`.pmd`/`.pmx` loader, dual-quat skinning, camera sync; exports `3D Depth` bus |
| `Plugin/SmartFX/SmartFX.aux2` | `SmartFX` | 6 | 15 | Zero-cloud GPU AI hub (Anime4K-v4, Monocular Depth & 3D Relight, Guided-Filter Smart Matting, Joint NLM Denoise + optional local `.onnx`/DirectML); exports `Depth`/`Normal`/`Matte` |
| `Plugin/ParticleFX/ParticleFX.aux2` | `ParticleFX` | 6 | 14 | 1M GPU compute particles, 65K+ GPU 2D MLS-MPM, Nubis 3D volumetric clouds, volumetric fire/smoke/god-ray fog; consumes `Depth` & `STBN` |
| `Plugin/CompKit/CompKit.aux2` | `CompKit` | 11 | 24 | 4-level GPU optical flow (RSMB, Retime/Datamosh, SVGF denoise, Planar Stabilizer, SmartVector UV), IBK keyer, interactive Bezier Roto, HDR Optical Flares, Z-Defocus, 5-level Laplacian Blend; exports `Flow` |
| `Plugin/ColorIO/ColorIO.aux2` | `ColorIO` | 6 | 3 | ACES 2.0 / 10 Cinema Log IDTs / 7 ODTs, 4-way LDS GPU Video Scopes dock (Waveform/Parade/Vectorscope/CIE 1931), native `.exr`/`.hdr`/`.pfm` HF64 I/O |
| `Plugin/TextVec/TextVec.aux2` | `TextVec` | 6 | 8 | Native SVG & Lottie `.json` (4×MSAA HDR + drag-and-drop), DirectWrite variable fonts + COLR emoji, analytical 4-channel MTSDF typography, MG Shape Layers |

---

## Hardware Benchmarks (RTX 5090 / 1920×1080 FP16)

Measured on **NVIDIA GeForce RTX 5090 / 24-Thread x64** (Hardware D3D11 Feature Level `11_1`, `D3D11_CREATE_DEVICE_DEBUG` ON):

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

## Rewritten Script2 Ecosystem (48 User Scripts + 4-Language `.aul2`)

All scripts strictly obey AviUtl2's maximum 1-level subfolder rule (`Script/<Folder>/*.{anm2,obj2,tra2,cam2,scn2}`), UTF-8 without BOM, and pass live `luaJIT.dll` + `fxc.exe /WX /Ges /O3` verification:

- **`Script/[Aul2Box_Pack]/` — 26 `@Aul2Box_*` Bundles / 129 Focused `@Section` Sub-Scripts** across all **5** AviUtl2 categories (**16** `.anm2`, **7** `.obj2`, **1** `.tra2`, **1** `.cam2`, **1** `.scn2`), featuring:
  - **12-Section Stackable `rikky`-Style Particle Pipeline (`@Aul2Box_Particle.anm2`)**: `@粒子本体` (deferred emit) → stack any modifiers (`@発生パス`, `@寿命と表裏`, `@回転と向`, `@風と乱流`, `@集結と引力`, `@衝突バウンド`, `@変色と音`, `@軌跡と線`) → `@粒子出力`, plus standalone `@粒子化崩解` & `@格子粒子`.
  - **Zero-Copy GPU Luma Map → 8-Shape Analytic Halftone Cutout (`@Aul2Box_Mask.anm2`)**: `@輝度マップ保存` (`cache:aul2_luma_1..16`) feeds `fwidth`-antialiased 8-shape `@ハーフトーン抜` and `@図形マスク` directly in VRAM with 0 CPU readbacks.
  - **Ultra-Simple 1-Script Puppet Pin Warp (`@Aul2Box_Lens.anm2` → `@パペット`)**: 2–12 interactive pins with auto/manual layout and native/GPU MLS fallback.
  - **Clean Anti-Black-Edge Random Strip Warp (`@Aul2Box_Stylize.anm2` → `@ランダム帯`)** with automatic mirror wrapping.
  - **Cross-Layer Screen Color Bus (`@Aul2Box_PixelCloud.anm2` → `@色取得`)**: 1–8 point sampling & Oklab K-Means palette sharing across layers and particles.
- **`Script/[Aul2Box_FX]/` — 10 Flagship HDR / GPU / Physics Scripts** (`FX_RadianceGI`, `FX_Relight25D`, `FX_CinematicPost`, `FX_FluidSim2D`, `FX_TurbulenceWarp`, `FX_XPBD_Physics`, `FX_AudioMIR`, `FX_PBR_3D`, `FX_Particles100K`, `FX_SDF_Raymarch`).
- **`Script/[ExEdit_Plus]/` — 5 Classic ExEdit Extension Packs** (`@ExEdit_Plus.{anm2,obj2,cam2,scn2,tra2}` — **55** classic sub-scripts upgraded for AviUtl2).
- **7 Native `.aux2` Companion Scripts** (`ColorIO_ACES`, `CompKit_ProFX`, `Mesh3D_HardwarePBR`, `ParticleFX_GPU`, `PerfOpt_ProfilerHUD`, `SmartFX_NeuralFX`, `TextVec_Motion`).
- **4-Language Differential `.aul2` Localization Packs** (`Default` Japanese, `简体中文`, `English`, `한국어`): concise Japanese base labels automatically localize across menus, controls, docks, and tooltips.

---

## Installation (4 Drag-and-Drop `.au2pkg.zip` Release Tiers)

Download your chosen tier from [GitHub Releases](https://github.com/nsYW/Aul2Box/releases) and **drag-and-drop the `.au2pkg.zip` directly onto the AviUtl2 window**, confirm the prompt, and restart AviUtl2. All 4 tiers pass `au2kit pkg validate` with 0 errors and declare `uninstallSubFolderFile=1` for clean one-click removal:

| Release Package | Included Components | Best For |
|---|---|---|
| **`Aul2Box_Complete_v2.0.0.au2pkg.zip`** *(Recommended)* | All 9 `.aux2` plugins + `aul2box_core.mod2` + `aul2box.lua` + `@Aul2Box_Shader.anm2` + all 48 user scripts (26 `[Aul2Box_Pack]` / 129 `@` + 10 `[Aul2Box_FX]` + 5 `[ExEdit_Plus]` + 7 companions) + 4-language `.aul2` packs + `perfopt_cli.py` + docs | Full out-of-the-box experience with complete cross-plugin bus integration |
| **`Aul2Box_Core_v2.0.0.au2pkg.zip`** | `GfxCore.aux2` + unified core (`aul2box.lua` / `aul2box_core.mod2` / `@Aul2Box_Shader.anm2`) + all 26 `[Aul2Box_Pack]` (129 `@`) + 10 `[Aul2Box_FX]` + 5 `[ExEdit_Plus]` + matching `.aul2` packs | Lightweight editors wanting the complete Script2 library + core GPU hub |
| **`Aul2Box_Studio_v2.0.0.au2pkg.zip`** | All 9 `.aux2` engines + unified core + 7 native plugin companion scripts + matching `.aul2` packs | Advanced compositors focusing on native 3D/AI/Optical Flow/Color/Audio/Vector plugins with a minimal script menu |
| **`Aul2Box_PerfOpt_v2.0.0.au2pkg.zip`** | `PerfOpt.aux2` + `aul2box.lua` + `PerfOpt_ProfilerHUD.anm2` + `Plugin/PerfOpt/Tools/perfopt_cli.py` + `.aul2` packs | Users wanting only zero-hook GPU fast filters, the Performance Monitor dock, and the CLI auditor |

---

## Weekly-Update Immunity, Security & Runtime Isolation

- **Zero Binary Hooks / Zero Memory Patches**: 0 Detours, 0 hardcoded `aviutl2.exe` RVAs/offsets; 100% official `aviutl2_sdk` C ABI with runtime host-version gating (`RequiredVersion() == 2003500`; `FLAG_HIDEMENU`, `FLAG_USERDATA`, `EDIT_SECTION`, and `CACHE_HANDLE` tail extensions checked dynamically).
- **Clean Runtime & D3D11 Isolation**: Static `/MT` CRT eliminates runtime DLL version clashes; optional system DLLs load strictly via `LOAD_LIBRARY_SEARCH_SYSTEM32`; all 8 GPU plugins wrap `proc_video` in a complete IA/VS/PS/CS/RS/OM `D3D11StateGuard` (zero `ClearState()` calls); and `PerfOpt` pauses background pre-warming during video export (`is_saving`).
- **Hardened & Stress-Test Verified**: Every binary ships with `/MT /GS /sdl /guard:cf /CETCOMPAT`, ASLR/HEVA/DEP, and runtime CPUID-guarded AVX2 isolation. All **252/252** malformed-input fuzz checks pass with **0** D3D11 Debug Layer warnings/errors, **0** COM leaks, and **0** handle leaks.

---

## Building from Source & CLI Auditing

```powershell
# Build all 10 x64 native binaries (requires MSVC x64 C++20 & Windows SDK fxc.exe)
NativeSrc\build_all.bat

# Audit Script2 files (LuaJIT NYI/GC, NaN safety, UTF-8 BOM & fxc.exe /WX /Ges /O3)
python Tools\perfopt_cli.py audit-scripts "Script"

# Audit native x64 PE security hardening & AVX2 ISA isolation
python Tools\perfopt_cli.py audit-binaries "Plugin"
```

---

## Documentation

- [User Manual (English)](Docs/en/USER_MANUAL.md) — System requirements, installation, all 9 `.aux2` plugins, shared GPU bus workflows, complete index of all 48 user scripts (including all 26 `@Aul2Box_*` / 129 `@` sub-scripts), and troubleshooting.
- [API Reference (English)](Docs/en/API_REFERENCE.md) — Complete developer reference for `aul2box.lua` (all 18 sections incl. `B.bus`, `B.caps`, `B.harmony`, `B.utf8`, `B.time`, `B.poly`), all 183 `aul2box_core.mod2` exports, all 53 `@Aul2Box_Shader.anm2` HLSL shaders, all 70 `.aux2` exports, and `aul2box_bus.hpp`.
- [Script Authoring Guide (English)](Docs/en/SCRIPT_AUTHORING_GUIDE.md) — AviUtl2 Script2 header directives, verified runtime pitfalls, Japanese-base + 4-language `.aul2` convention, stackable `@` pipeline patterns, and 6 runnable templates verified against `luaJIT.dll` & `fxc.exe`.
- [GitHub Repository (`nsYW/Aul2Box`)](https://github.com/nsYW/Aul2Box) — Source code, [Releases](https://github.com/nsYW/Aul2Box/releases), and [Issue Tracker](https://github.com/nsYW/Aul2Box/issues).
- [License (MIT)](LICENSE)

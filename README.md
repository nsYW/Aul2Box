[English](README.md) | [简体中文](README.zh-CN.md) | [日本語](README.ja.md) | [한국어](README.ko.md) | [GitHub Repository](https://github.com/nsYW/Aul2Box) | [Releases](https://github.com/nsYW/Aul2Box/releases) | [Issues](https://github.com/nsYW/Aul2Box/issues)

# Aul2Box for AviUtl ExEdit2 (AviUtl2)

[![Platform](https://img.shields.io/badge/Platform-Windows%20x64-0078D6?style=flat-square)](https://github.com/nsYW/Aul2Box)
[![AviUtl2](https://img.shields.io/badge/AviUtl2-v2.00%20beta35%2B-6C5CE7?style=flat-square)](https://github.com/nsYW/Aul2Box/releases)
[![Native](https://img.shields.io/badge/C%2B%2B20%20%7C%20AVX2%20%7C%20D3D11%20FP16-289%20Exports%20%2F%20462%20GPU%20Shaders-00B894?style=flat-square)](Docs/en/API_REFERENCE.md)
[![License: MIT](https://img.shields.io/badge/License-MIT-FDCB6E?style=flat-square)](LICENSE)

> **Unified Native x64 Plugins, Zero-Copy D3D11 FP16 GPU Engines, HLSL 5.0 Shader Library & Complete Rewritten Script2 Suite for AviUtl ExEdit2 (AviUtl2).**

Built strictly on the official `aviutl2_sdk` C ABI (**zero binary hooks, zero memory patches, static `/MT` CRT, Windows system DLLs only**, `RequiredVersion() == 2003500`), Aul2Box delivers hardware-accelerated rendering, real-time GPU timestamp profiling, and **195 unified preset-driven `@` sub-scripts** (powered by `--select` + `--group@` + `--hide@` dynamic UI) across all five AviUtl2 script categories (**257** total user-selectable Script2 items / **268** total effect keys) with full weekly-update immunity and clean runtime isolation.

---

## Visual Showcase Gallery

Real GPU-rendered outputs generated directly by Aul2Box's native D3D11 FP16 & HLSL 5.0 shaders:

| 2D Analytic SDF, CSG & Mixbox Spectral Mixing | HDR 2D Radiance Cascades GI & ACES 2.0 Cinema Post |
| :---: | :---: |
| ![2D SDF, CSG & Mixbox Showcase](Docs/assets/showcase_2d_sdf_jigsaw.png) | ![HDR Cinema GI & ACES Showcase](Docs/assets/showcase_hdr_cinema_gi.png) |
| **Hardware 4×MSAA 3D PBR + 1M Radix-Sorted Particles** | **4-Way LDS GPU Video Scopes & Live Audio MIR / LUFS** |
| ![3D PBR & GPU Particles Showcase](Docs/assets/showcase_3d_pbr_particles.png) | ![GPU Scopes & Audio MIR Showcase](Docs/assets/showcase_scopes_audio.png) |

---

## Architecture Highlights

All core math, 2D/3D geometry, color science, easing, zero-GC profiling, HLSL 5.0 shaders, and native compute modules converge into **three single canonical entry points** (zero duplicated core libraries, zero legacy shims):

1. **`Script/aul2box.lua` (`local B = require("aul2box")`)** — Unified **25-section / 269 top-level symbol** LuaJIT 2.1 core library covering NaN-safe math, 3D Vec3/Quat/DualQuat/Dual AD, 3D Projective Geometric Algebra `R_{3,0,1}` Motors (`B.pga`), Oklab/Oklch/JzAzBz/CIEDE2000 & AgX/PBR Neutral tone mapping, Bishop RMF (`B.bishop_frame`), GL5 rational NURBS (`B.nurbs`), Clothoids (`B.clothoid`), AE-grade analytical springs (`B.spring`), 60+ easings, Philox/PCG32/IGN/R2/OpenSimplex2S/Curl/Worley noise, 2D MLS-MPM (`B.mpm`), zero-GC pools & profiler (`B.opt`), cross-layer bus & creative helpers (`B.bus`, `B.caps`, `B.harmony`, `B.utf8`, `B.time`, `B.poly`), plus a **complete 2D Motion-Graphics Suite**: `B.vec2`, `B.mat2d` (with stack), `B.mat3`, `B.aabb2`/`B.obb2`/`B.rect`, `B.bezier2`, `B.hobby_curve`, **36** `B.sdf` IQ 2D primitives & CSG/domain ops, `B.mixbox` Kubelka-Munk spectral pigment mixing, `B.oklch_gamut_clip`, `B.blend2d`, `B.layout2d` (Flexbox/Grid/Anchor), `B.geom2d_extra` (visibility polygon, Truchet, Penrose, secondary motion), and `B.phys2d`.
2. **`Script/aul2box_core.mod2`** — Unified x64 C++20/AVX2 native script module (**211** exported functions = `183` core + `28` new 2D vector/vision/physics/generation exports via `obj.module("aul2box_core")` / `B.core()`), linking **zero** Lua DLL symbols so it runs identically under both LuaJIT 2.1 and `--script:lua` (Lua 5.1).
3. **`Script/@Aul2Box_Shader.anm2`** — Unified hidden HLSL 5.0 shader library (**11** `--hidemenu` sections, **58** shaders including `@SDF_IQ2D`; **331** embedded HLSL 5.0 shaders across all **39** Script2 files = **326** `ps_5_0` + **5** `cs_5_0`, 100% compiled clean under `fxc.exe /WX /Ges /O3` with IEEE-754 finiteness guards).

---

## 9 Native `.aux2` Plugins & Cross-Plugin Zero-Copy GPU Bus (v2.0)

All **10** x64 native binaries (`aul2box_core.mod2` + 9 `.aux2` plugins) export **289** script functions (**211** in `aul2box_core.mod2` + **78** across the 9 `.aux2` plugins) and embed **131** precompiled DXBC shaders (**462** total GPU shaders across the suite). Plugins exchange textures, versioned AOV metadata (`Aul2AovMeta`), live audio MIR telemetry (`Aul2AudioLiveBus`), and non-blocking GPU timestamps (`Aul2GpuTimerRing`) via header-only [`NativeSrc/PublicSDK/aul2box_bus.hpp`](NativeSrc/PublicSDK/aul2box_bus.hpp) v2.0 and [`NativeSrc/PublicSDK/d3d11_state_guard.hpp`](NativeSrc/PublicSDK/d3d11_state_guard.hpp) (`ScopedSrvRef`, 0 bytes PCIe copy, 0 `LoadLibraryW` pinning):

| Binary | Script Module | Exports | Embedded DXBC | Core Capabilities & Latest Upgrades |
|---|---|---:|---:|---|
| `Script/aul2box_core.mod2` | `aul2box_core` | 211 | 0 (AVX2/SSE2) | 3D PBR, BVH, AVX2 particles/fluid/XPBD, 2D MLS-MPM, Shewchuk predicates, DCT-II Poisson, Heat Geodesics, Helmholtz, plus **28** 2D vector/CDT/SVG/FFT/Canny/RANSAC/inpaint/seam-carve/IK/A*/ORCA/WFC exports |
| `Plugin/GfxCore/GfxCore.aux2` | `GfxCore_GPU` | 10 | 13 | Zero-copy HDR 2D Radiance Cascades GI, Jimenez 13-Tap 6-Mip Bloom, MacCormack fluid, JFA+1 SDF, Anisotropic Kuwahara, 3D LUT; exports `STBN` 3D blue-noise bus & `Aul2AovMeta` |
| `Plugin/PerfOpt/PerfOpt.aux2` | `PerfOpt` | 16 | 16 | **Real D3D11 hardware GPU Timestamps (`Aul2GpuTimerRing`) + DXGI `Trim()`**, Bus v2 (`Aul2Box_BusRegisterPluginV2` / `PerfOpt_ReportGpuMetrics`), 6 fast DXBC filters, 1.2 KB GPU reduction, live Performance Monitor dock & Timeline Auditor |
| `Plugin/AudioKit/AudioKit.aux2` | `AudioKit_Bridge` | 5 | 0 (AVX2) | **8-Band Parametric EQ & Tilt**, **O(1) 4× True-Peak Lookahead Limiter** + BS.1770-4 LUFS, **FFT Convolution Reverb** + Hadamard FDN, **Spectral De-Noise**, **Live LUFS Dock & Real-Time MIR Bus** (`AudioKit_GetLiveBus` / `live_bus()`), WSOLA & undoable BPM automation |
| `Plugin/Mesh3D/Mesh3D.aux2` | `Mesh3D` | 5 | 14 | Hardware D3D11 4×MSAA PBR, **HDRI IBL**, **PCSS soft shadows**, **Shadow Catcher**, **XeGTAO**, **512-bone / VMD motion / Morph targets**, `.glb`/`.gltf`/`.obj`/`.pmd`/`.pmx`; exports `3D Depth` + `Normal` + `Aul2AovMeta` |
| `Plugin/SmartFX/SmartFX.aux2` | `SmartFX` | 9 | 21 | **Zero-Copy D3D11↔D3D12 DirectML interop**, **RVM** video matting, **RIFE** frame interpolation, **SAM2** segmentation, **LaMa** inpainting, **4K tiled super-resolution**, Anime4K-v4, Monocular Depth & 3D Relight, `inspect_model()`; exports `Depth`/`Normal`/`Matte` |
| `Plugin/ParticleFX/ParticleFX.aux2` | `ParticleFX` | 6 | 22 | **1M Radix-Sorted GPU Particles + Depth-Buffer Collision**, **256² RGB Pixel-Melting GPU 2D MLS-MPM**, Nubis 3D volumetric clouds, volumetric fire/smoke/god-ray fog; consumes `Depth` & `STBN` |
| `Plugin/CompKit/CompKit.aux2` | `CompKit` | 13 | 34 | **McGuire Tile-Max RSMB**, **Bidirectional Occlusion-Aware Flow Retime** & Datamosh, **4-Point Planar Tracker**, **Multi-Spline Bezier Roto**, **Depth-Peeling Z-Defocus**, SVGF, IBK keyer, HDR Optical Flares, SmartVector UV, 5-level Laplacian Blend; exports `Flow` |
| `Plugin/ColorIO/ColorIO.aux2` | `ColorIO` | 8 | 3 | **ACES 2.0**, **`.cube` 3D LUT** (`ColorIO_GetLut3DSRV`), **OpenEXR ZIP Compression & Multi-Layer AOV** (`set_exr_aov_layer`/`list_exr_layers`), 10 Cinema Log IDTs / 7 ODTs, 4-way LDS GPU Video Scopes dock, native `.exr`/`.hdr`/`.pfm` HF64 I/O |
| `Plugin/TextVec/TextVec.aux2` | `TextVec` | 6 | 8 | **SVG2 & Lottie v2** (4×MSAA HDR + drag-and-drop), **Vertical CJK**, **COLRv1** color glyphs, **LRU Glyph Atlas**, DirectWrite variable fonts, analytical 4-channel MTSDF typography, MG Shape Layers |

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

## Rewritten Script2 Ecosystem (38 User Scripts / 257 Selectable Items + 20 `.aul2` Packs)

All scripts strictly obey AviUtl2's maximum 1-level subfolder rule (`Script/<Folder>/*.{anm2,obj2,tra2,cam2,scn2}`), UTF-8 without BOM, and pass live `luaJIT.dll` + `fxc.exe /WX /Ges /O3` verification (**331** embedded HLSL 5.0 shaders = **326** `ps_5_0` + **5** `cs_5_0` across **39** Script2 files):

- **`Script/[Aul2Box_Pack]/` — 26 `@Aul2Box_*` Bundles / 195 Unified Preset-Driven `@Section` Sub-Scripts** across all **5** AviUtl2 categories (**16** `.anm2` / **139** `@`, **7** `.obj2` / **41** `@`, **1** `.scn2` / **6** `@`, **1** `.cam2` / **4** `@`, **1** `.tra2` / **5** `@`), adopting a "Core Engine + Preset" dynamic UI architecture (`--select` + `--group@` + `--hide@`) that unifies all flagship HDR/GPU/physics engines into one menu with zero duplication and full modern GPU/AVX2 coverage of **1,277 audited classic AviUtl1 scripts**, featuring:
  - **16-Section Stackable `rikky`-Style Particle Pipeline (`@Aul2Box_Particle.anm2`)**: `@粒子本体` (deferred emit + per-particle jitter `個別ばらつき`) → stack any of 12 modifiers (`@発生パス`, `@寿命と表裏`, `@回転と向`, `@風と乱流`, `@集結と引力`, `@衝突バウンド`, `@変色と音`, `@軌跡と線`, `@粒子分裂`, `@粒子素材` incl. Video Source `動画素材`, `@粒子衛星`, `@粒子時間場`) → `@粒子出力` (all **18** sub-animations + `_G._AUL2_BUS.particle_hooks` custom hook `po_hook_id`), plus standalone `@粒子化崩解` & `@格子粒子`.
  - **Zero-Copy GPU Luma Map → Unified Halftone & Polygon Mask Engine (`@Aul2Box_Mask.anm2`)**: `@輝度マップ保存` (`cache:aul2_luma_1..16`) feeds unified `@ハーフトーン抜` (8-shape `fwidth`-antialiased Halftone Cutout / 5-shape Polygon Mosaic Mask w/ Luma Map / 3–16-vertex Polygon Local Effect) and `@図形マスク` directly in VRAM with 0 CPU readbacks, alongside `@高度合成` (48 HDR blends + BFS Transparent Bucket Fill + Checkerboard Alpha + Color Extract), `@特殊クリップ` (incl. Edge Noise Blur), `@筆跡マスク`, `@背景差分抜`, and `@滑らか縁取`.
  - **Unified HDR GI, Optical Flare/Relight, Cinema Post, Bokeh/Motion Blur, 3D Voxel & Cross-Layer Bus Engines**: `@2D間接光` (full GfxCore Radiance Cascades GI + JFA SDF + 2.5D GTAO), `@光学フレア` (Optical Lens Flare / Anamorphic / 2.5D PBR Relighting + Iridescence / Glow Relight / Prism Halo), `@シネマ調色` (AgX / GfxCore Cinema Post / Classic RGB / Mono-Duotone / Aniso Kuwahara & Grain), `@レンズボケ` (Thin-Lens Bokeh / Camera DOF / Tilt-Shift / Depth-Map Bokeh / Custom Image Kernel Bokeh), `@動感ブラー` (Directional / Radial / Rotational / Auto-Velocity Motion Blur / One-Side Blur), `@画素3D展開` (6-Face Lit Voxels / 3D Shatter / Retro 2.5D Extrude / Multi-Layer Depth Stack), shared 3D lighting bus (`@3D光源` → `@3D材質光`), and expanded cross-layer bus suite (`@レイヤ連動駆動`, `@座標レイアウト槽`, `@バス追従配置`, `@共有バッファ` 60-frame ring history & clone link, `@中点無視設定` → `@中点無視`).
  - **Unified Random Trigger, Manga/CMYK Toon, Fluid/XPBD/100K/SDF/MIR, Typography & Procedural UI**: `@ランダムフィルタ` (2-threshold + interval engine with 7 presets: Random Raster / Random Color Shift / Twitch / Clean Strip Warp / Random Blink-Scale / Custom Threshold / Random Monochromatic), `@質感トゥーン` (Manga Toon / CMYK 4-Plate Print Halftone / Mono Halftone / Character Halftone / Alpha-Mask Shape Tile), 7-section unified TA suite (`@Aul2Box_Text.anm2` with `@TA定番演出`, `@TA空間場`, `@切抜枠文字`, `@文字統合`) + Japanese IME/Ateji typing (`@打鍵変換`) & per-character free layout (`@自在文字配置`), `@光学波紋` (incl. Turbulence Warp & Sharp Geometric Twirl) & `@流体反応` (2D MacCormack Fluid & Gray-Scott), `@2D剛体` (2D Rigid + XPBD Voronoi Shatter/Cloth/Softbody), `@10万粒子` (100K AVX2 SoA + Vortex/Boids/SPH + SDF Collision + RMF Ribbons), `@3Dモデル` & `@基本3D立体` (DQ Twist Torus + PBR + SDF Raymarch CSG + 26-hedron + Cube Grid), `@棒スペクトル` & `@3D立体波形` (84-Bin CQT / 12-Bin Chromagram / 3D Wave Grid / Spherical Audio Particles), visual multi-Bezier curve editor (`@ベジェ軌道` → `@ベジェ速度`), 1-script puppet warp (`@パペット` w/ per-pin weight/Z/bus pin), cross-layer color bus (`@色取得`), and 19-section procedural graphics/UI/timeline/sprite-font suite (`@Aul2Box_GFX.obj2`).
- **`Script/[ExEdit_Plus]/` — 5 Classic ExEdit Extension Packs** (`@ExEdit_Plus.{anm2,obj2,cam2,scn2,tra2}` — **55** classic sub-scripts upgraded for AviUtl2).
- **7 Native `.aux2` Companion Scripts** (`ColorIO_ACES`, `CompKit_ProFX`, `Mesh3D_HardwarePBR`, `ParticleFX_GPU`, `PerfOpt_ProfilerHUD`, `SmartFX_NeuralFX`, `TextVec_Motion`).
- **20 Differential `.aul2` Localization Packs (4 Languages × 5 Packs)** (`Default` Japanese, `简体中文`, `English`, `한국어`): concise Japanese base labels automatically localize across menus, controls, docks, and tooltips.

---

## 1-Click Install & 4 Drag-and-Drop `.au2pkg.zip` Release Tiers

### Option 1: 1-Click PowerShell Installer (`install_aul2box.ps1`)
Auto-detects AviUtl2 (`C:\ProgramData\aviutl2` or portable `data\`), creates timestamped backups, preserves third-party plugins & base AviUtl2 language files, and supports live developer NTFS junctions (`-DevLink`) and manifest-tracked clean uninstall (`-Uninstall`):

```powershell
.\install_aul2box.ps1                      # 1-click Complete install (or double-click install_aul2box.bat)
.\install_aul2box.ps1 -Tier Core           # Install Core / Studio / PerfOpt tier
.\install_aul2box.ps1 -DevLink             # Developer mode: NTFS junctions to Git clone
.\install_aul2box.ps1 -Uninstall           # Cleanly remove only Aul2Box manifest files
```

### Option 2: Drag-and-Drop `.au2pkg.zip` from [GitHub Releases](https://github.com/nsYW/Aul2Box/releases)
Download your chosen tier and **drag-and-drop the `.au2pkg.zip` directly onto the AviUtl2 window**, confirm the prompt, and restart AviUtl2 (all 4 tiers declare `uninstallSubFolderFile=1` for one-click removal):

| Release Package | Included Components | Best For |
|---|---|---|
| **`Aul2Box_Complete_v1.0.0.au2pkg.zip`** *(Recommended)* | All 9 `.aux2` plugins + `aul2box_core.mod2` + `aul2box.lua` + `@Aul2Box_Shader.anm2` + all 38 user scripts (26 `[Aul2Box_Pack]` / 195 `@` + 5 `[ExEdit_Plus]` / 55 `@` + 7 companions = 257 items) + 20 `.aul2` packs + `perfopt_cli.py` + docs | Full out-of-the-box experience with complete cross-plugin bus integration |
| **`Aul2Box_Core_v1.0.0.au2pkg.zip`** | `GfxCore.aux2` + unified core (`aul2box.lua` / `aul2box_core.mod2` / `@Aul2Box_Shader.anm2`) + all 26 `[Aul2Box_Pack]` (195 `@`) + 5 `[ExEdit_Plus]` (55 `@`) + matching `.aul2` packs | Lightweight editors wanting the complete Script2 library + core GPU hub |
| **`Aul2Box_Studio_v1.0.0.au2pkg.zip`** | All 9 `.aux2` engines + unified core + 7 native plugin companion scripts + matching `.aul2` packs | Advanced compositors focusing on native 3D/AI/Optical Flow/Color/Audio/Vector plugins with a minimal script menu |
| **`Aul2Box_PerfOpt_v1.0.0.au2pkg.zip`** | `PerfOpt.aux2` + `aul2box.lua` + `PerfOpt_ProfilerHUD.anm2` + `Plugin/PerfOpt/Tools/perfopt_cli.py` + `.aul2` packs | Users wanting only zero-hook GPU fast filters, the Performance Monitor dock, and the CLI auditor |

---

## Weekly-Update Immunity, Security & Runtime Isolation

- **Zero Binary Hooks / Zero Memory Patches**: 0 Detours, 0 hardcoded `aviutl2.exe` RVAs/offsets; 100% official `aviutl2_sdk` C ABI with runtime host-version gating (`RequiredVersion() == 2003500`; `FLAG_HIDEMENU`, `FLAG_USERDATA`, `EDIT_SECTION`, and `CACHE_HANDLE` tail extensions checked dynamically).
- **Clean Runtime & D3D11 Isolation**: Static `/MT` CRT eliminates runtime DLL version clashes; optional system DLLs load strictly via `LOAD_LIBRARY_SEARCH_SYSTEM32`; all 8 GPU plugins wrap `proc_video` in a complete IA/VS/PS/CS/RS/OM `D3D11StateGuard` (zero `ClearState()` calls); and `PerfOpt` pauses background pre-warming during video export (`is_saving`).
- **Hardened & Stress-Test Verified**: Every binary ships with `/MT /GS /sdl /guard:cf /CETCOMPAT`, ASLR/HEVA/DEP, and runtime CPUID-guarded AVX2 isolation. All **252/252** malformed-input fuzz checks pass with **0** D3D11 Debug Layer warnings/errors, **0** COM leaks, and **0** handle leaks.

---

## Demo Projects, VS Code LuaLS, Unified Build & Automated Verification

- **Ready-to-Open Demo Projects (`Examples/`)**: Explore [`Examples/01_2D_MotionGraphics_Showcase.aup2`](Examples/01_2D_MotionGraphics_Showcase.aup2), [`Examples/02_HDR_Cinema_Color_Lighting.aup2`](Examples/02_HDR_Cinema_Color_Lighting.aup2), and [`Examples/03_3D_Particles_Voxel_Audio.aup2`](Examples/03_3D_Particles_Voxel_Audio.aup2) (see [`Examples/README.md`](Examples/README.md)).
- **VS Code LuaLS Autocomplete (`Tools/LuaLS/`)**: Open this repository directly in VS Code with the LuaLS extension (`.luarc.json` is pre-configured for `Tools/LuaLS/aviutl2.meta.lua` & `Tools/LuaLS/aul2box.meta.lua`) for full hover docs and type checking on `obj.*`, `B.*`, `aul2box_core`, and all 9 `.aux2` modules.

```powershell
# One-command unified CMake + Ninja build (auto-discovers VS 2022/2026, fxc.exe, CMake & Ninja; zero hardcoded paths)
.\build_all.ps1
.\build_all.ps1 -RunTests                   # Build + run native CTest verification suites

# All-in-one repository verification & cross-file count/localization sync check
python Tools/verify_all.py
python Tools/au2_sync_check.py

# Offline Script2 HLSL/LuaJIT/NaN audit & x64 PE security hardening audit
python Tools/perfopt_cli.py audit-scripts "Script"
python Tools/perfopt_cli.py audit-binaries "Plugin"
```

---

## Documentation

- [User Manual (English)](Docs/en/USER_MANUAL.md) — System requirements, 1-click & `.au2pkg.zip` installation, all 9 `.aux2` plugins, shared GPU bus workflows, complete index of all 38 user scripts / 257 selectable items, and troubleshooting.
- [API Reference (English)](Docs/en/API_REFERENCE.md) — Complete developer reference for `aul2box.lua` (all 25 sections / 269 symbols), all 211 `aul2box_core.mod2` exports, all 58 `@Aul2Box_Shader.anm2` HLSL shaders (incl. `@SDF_IQ2D`), all 78 `.aux2` exports, `aul2box_bus.hpp` v2.0 & `D3D11StateGuard`.
- [Script Authoring Guide (English)](Docs/en/SCRIPT_AUTHORING_GUIDE.md) — AviUtl2 Script2 header directives, modern runtime APIs (`computeshader`, `--filter`, `bpm_list`, `saving`, `scene_id`), verified pitfalls, VS Code LuaLS setup, and 6 runnable templates.
- [GitHub Repository (`nsYW/Aul2Box`)](https://github.com/nsYW/Aul2Box) — Source code, [Releases](https://github.com/nsYW/Aul2Box/releases), and [Issue Tracker](https://github.com/nsYW/Aul2Box/issues).
- [License (MIT)](LICENSE)

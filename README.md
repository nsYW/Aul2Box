[English](README.md) | [简体中文](README.zh-CN.md) | [日本語](README.ja.md) | [한국어](README.ko.md) | [GitHub Repository](https://github.com/nsYW/Aul2Box) | [Releases](https://github.com/nsYW/Aul2Box/releases) | [Issues](https://github.com/nsYW/Aul2Box/issues)

# Aul2Box for AviUtl2 — 3D, particles, motion graphics, GPU effects and developer SDK

[![Platform](https://img.shields.io/badge/Platform-Windows%20x64-0078D6?style=flat-square)](https://github.com/nsYW/Aul2Box)
[![AviUtl2](https://img.shields.io/badge/AviUtl2-v2.00%20beta35%2B-6C5CE7?style=flat-square)](https://github.com/nsYW/Aul2Box/releases)
[![Native](https://img.shields.io/badge/C%2B%2B20%20%7C%20AVX2%20%7C%20D3D11%20FP16-340%20Exports%20%2F%20616%20GPU%20Shaders-00B894?style=flat-square)](Docs/en/API_REFERENCE.md)
[![License: MIT](https://img.shields.io/badge/License-MIT-FDCB6E?style=flat-square)](LICENSE)

Aul2Box brings **11 native binaries** (10 `.aux2` plugins including `QuickFX.aux2` + `aul2box_core.mod2`) and **157 selectable script items** to AviUtl ExEdit2 (AviUtl2) for compositing, color grading, text animation, 3D rendering, particle simulation and audio analysis.

[Preset browser and projects](Examples/Gallery.html) · 18 editable projects and 255 QuickFX presets. Search by ABX ID. Projects 08 and 13 contain flashing.

**Aul2Box** contains ported and remade effects. Open **GfxCore** in the appropriate effect or object menu for the nine plugin panels and native filters. Building the embedded shaders requires Python 3.9+ and Windows SDK fxc.

**GfxCore automatic output**

On AviUtl2 2.1.18 or later, supported video effects and Script2 pixel passes can composite FP16 images directly when they run last before standard drawing. No menu action or output filter is required. When layer 1 is completely empty, visible and unlocked, Mesh3D adds one shared Group Control for lower media with group control and standard drawing enabled. This marks the project as modified. Saving retains the control. Undoing or deleting it prevents reinsertion in this scene until the project is reopened. AviUtl2 handles complex clipping and unsupported blends.

The group can composite shapes, images, video, text, scenes and waveforms after 47 built-in image effects and 16 built-in animations. AviUtl2 still runs those effects and its Lua runtime. The group also supports an 8-bit alpha mask for simple 2D clipping from the layer above.

With layer 1 occupied, nine additional Aul2Box effects and objects can submit their finished image directly to GfxCore. This only applies to a single image at the end of the video chain. If another video effect follows, AviUtl2 continues processing it.

Requirements · AviUtl2 x64 beta35+ (`RequiredVersion() == 2003500`) · LuaJIT 2.1 · Direct3D 11 FP16 HDR

[Host frame comparisons (Chinese)](Docs/zh-CN/HOST_VALIDATION.md) · [Validation and performance data (Chinese)](Docs/zh-CN/DEEP_VALIDATION.md)

---

## Motion previews

| [03 · Wanxiang Particles](Examples/03_3D_Particles_Voxel_Audio.aup2) | [17 · Dynamics lab](Examples/17_Dynamics_Lab.aup2) | [18 · 3D studio](Examples/18_3D_Studio.aup2) |
| --- | --- | --- |
| ![Wanxiang Particles](Examples/Previews/facets.gif) | ![Dynamics lab](Examples/Previews/orbit.gif) | ![3D studio](Examples/Previews/film.gif) |

These previews are rendered separately. Open a project from its title.

## Visual Showcase Gallery

Real GPU-rendered outputs generated directly by Aul2Box's native D3D11 FP16 & HLSL 5.0 shaders:

| 2D Analytic SDF, CSG & Mixbox Spectral Mixing | HDR 2D Radiance Cascades GI & ACES 2.0 Cinema Post |
| :---: | :---: |
| ![2D SDF, CSG & Mixbox Showcase](Docs/assets/showcase_2d_sdf_jigsaw.png) | ![HDR Cinema GI & ACES Showcase](Docs/assets/showcase_hdr_cinema_gi.png) |
| **Hardware 4×MSAA 3D PBR + 1M Radix-Sorted Particles** | **4-Way LDS GPU Video Scopes & Live Audio MIR / LUFS** |
| ![3D PBR & GPU Particles Showcase](Docs/assets/showcase_3d_pbr_particles.png) | ![GPU Scopes & Audio MIR Showcase](Docs/assets/showcase_scopes_audio.png) |

---

## Architecture

1. **`Script/aul2box.lua` (`local B = require("aul2box")`)** — LuaJIT 2.1 library with **24 common functions (`B.common`) and 48 API groups (`B.api`)** covering NaN-safe math, 3D Vec3/Quat/DualQuat/Dual AD, 3D Projective Geometric Algebra `R_{3,0,1}` Motors (`B.pga`), Oklab/Oklch/JzAzBz/CIEDE2000 & AgX/PBR Neutral tone mapping, Bishop RMF (`B.bishop_frame`), GL5 rational NURBS (`B.nurbs`), Clothoids (`B.clothoid`), AE-grade analytical springs (`B.spring`), 51 motion preset options (00–50), Philox/PCG32/IGN/R2/OpenSimplex2S/Curl/Worley noise, 2D MLS-MPM (`B.mpm`), zero-GC pools & profiler (`B.opt`), cross-layer bus & creative helpers (`B.bus`, `B.caps`, `B.harmony`, `B.utf8`, `B.time`, `B.poly`), plus a **complete 2D Motion-Graphics Suite**: `B.vec2`, `B.mat2d` (with stack), `B.mat3`, `B.aabb2`/`B.obb2`/`B.rect`, `B.bezier2`, `B.hobby_curve`, **36** `B.sdf` IQ 2D primitives & CSG/domain ops, `B.mixbox` Kubelka-Munk spectral pigment mixing, `B.oklch_gamut_clip`, `B.blend2d`, `B.layout2d` (Flexbox/Grid/Anchor), `B.geom2d_extra` (visibility polygon, Truchet, Penrose, secondary motion), and `B.phys2d`.
2. **`Script/aul2box_core.mod2`** — The C++20/AVX2 core provides **221** exports via `B.core()`. It has no static Lua dependency. Curve sampling, motion, Boids, particle flight and emitter integration use isolated states when LuaJIT.dll is already loaded. The suite can also calculate the curves in Lua.
3. **`Script/@Aul2Box_Shader.anm2`** — Unified hidden HLSL 5.0 shader library (**12** `--hidemenu` sections, **76** shaders including `@SDF_IQ2D`; **432** embedded HLSL 5.0 shaders across all **44** Script2 files = **417** `ps_5_0` + **15** `cs_5_0`, 100% compiled clean under `fxc.exe /WX /Ges /O3` with IEEE-754 finiteness guards).

```mermaid
flowchart LR
    subgraph ScriptCore["Script core"]
        Lua["aul2box.lua<br/>B.common · 24 / B.api · 48"]
        Mod["aul2box_core.mod2<br/>C++20 / AVX2 · 221"]
        Shd["@Aul2Box_Shader.anm2<br/>12 / 76 HLSL 5.0"]
    end

    subgraph UserScripts["43 user scripts · 157 items"]
        Pack["[Aul2Box_Pack]<br/>30 @Aul2Box_* · 157"]
        ExP["[ExEdit_Plus]<br/>5 @ExEdit_Plus · 55"]
        CompS["8 companion scripts"]
    end

    subgraph NativeAux["10 .aux2 · 119 Lua / 184 DXBC"]
        Gfx["GfxCore.aux2<br/>STBN / GI / Bloom"]
        Perf["PerfOpt.aux2<br/>Filters / profiling / VRAM"]
        Audio["AudioKit.aux2<br/>AVX2 DSP / LUFS / BPM"]
        Mesh["Mesh3D.aux2<br/>4xMSAA PBR / 3D Depth"]
        Smart["SmartFX.aux2<br/>AI Depth / Normal / Matte"]
        Part["ParticleFX.aux2<br/>1M / MLS-MPM / Clouds"]
        Comp["CompKit.aux2<br/>RSMB / Z-Defocus / IBK"]
        Color["ColorIO.aux2<br/>ACES 2.0 / Scopes / EXR"]
        TextV["TextVec.aux2<br/>SVG / Lottie / MTSDF"]
        Quick["QuickFX.aux2<br/>Launcher / 255 Presets / Control Center"]
    end

    UserScripts --> Lua
    Lua --> Mod
    Lua --> Shd
    CompS --> NativeAux
    Gfx -->|STBN SRV| Comp
    Gfx -->|STBN SRV| Part
    Mesh -->|3D Depth SRV| Comp
    Mesh -->|3D Depth SRV| Part
    Smart -->|AI Depth & Matte SRV| Comp
    Smart -->|AI Depth SRV| Part
    Perf -.->|VRAM reclamation and timing| NativeAux
```

---

## Native modules and the zero-copy GPU bus (v2.0)

The **11** x64 native binaries (10 `.aux2` plugins + `aul2box_core.mod2`) export **340** functions (221 in the core and 119 in the plugins). **616** GPU shaders = **432** HLSL + **184** DXBC.

Mesh3D can draw eligible objects in a shared group. GfxCore handles selected effect calls and offscreen particle batches. AviUtl2 still runs the project, other built-in effects and the Lua VM.

`NativeSrc/PublicSDK/aul2box_bus.hpp` · Depth / Normal / Matte / Flow / STBN / 3D LUT

| Binary | Script module | Exports | DXBC | Features |
|---|---|---:|---:|---|
| `Script/aul2box_core.mod2` | `aul2box_core` | 221 | 0 (AVX2/SSE2) | 3D PBR, BVH, AVX2 particles/fluid/XPBD, 2D MLS-MPM, Shewchuk predicates, DCT-II Poisson, Heat Geodesics, Helmholtz, plus **28** 2D vector/CDT/SVG/FFT/Canny/RANSAC/inpaint/seam-carve/IK/A*/ORCA/WFC exports |
| `Plugin/GfxCore/GfxCore.aux2` | `GfxCore_GPU` | 24 | 18 | Zero-copy HDR 2D Radiance Cascades GI, Jimenez 13-Tap 6-Mip Bloom, MacCormack fluid, JFA+1 SDF, Anisotropic Kuwahara, 3D LUT; exports `STBN` 3D blue-noise bus & `Aul2AovMeta` |
| `Plugin/PerfOpt/PerfOpt.aux2` | `PerfOpt` | 17 | 16 | **Real D3D11 hardware GPU Timestamps (`Aul2GpuTimerRing`) + DXGI `Trim()`**, Bus v2 (`Aul2Box_BusRegisterPluginV2` / `PerfOpt_ReportGpuMetrics`), 6 fast DXBC filters, 1.2 KB GPU reduction, live Performance Monitor dock & Timeline Auditor |
| `Plugin/AudioKit/AudioKit.aux2` | `AudioKit_Bridge` | 7 | 1 | **8-Band Parametric EQ & Tilt**, **O(1) 4× True-Peak Lookahead Limiter** + BS.1770-4 LUFS, **FFT Convolution Reverb** + Hadamard FDN, **Spectral De-Noise**, **Live LUFS Dock & Real-Time MIR Bus** (`AudioKit_GetLiveBus` / `live_bus()`), WSOLA & undoable BPM automation |
| `Plugin/Mesh3D/Mesh3D.aux2` | `Mesh3D` | 12 | 44 | Hardware D3D11 4×MSAA PBR, **HDRI IBL**, **PCSS soft shadows**, **Shadow Catcher**, **XeGTAO**, **512-bone / VMD motion / Morph targets**, `.glb`/`.gltf`/`.obj`/`.pmd`/`.pmx`; exports `3D Depth` + `Normal` + `Aul2AovMeta` |
| `Plugin/SmartFX/SmartFX.aux2` | `SmartFX` | 10 | 21 | **Zero-Copy D3D11↔D3D12 DirectML interop**, **RVM** video matting, **RIFE** frame interpolation, **SAM2** segmentation, **LaMa** inpainting, **4K tiled super-resolution**, Anime4K-v4, Monocular Depth & 3D Relight, `inspect_model()`; exports `Depth`/`Normal`/`Matte` |
| `Plugin/ParticleFX/ParticleFX.aux2` | `ParticleFX` | 7 | 38 | **1M Radix-Sorted GPU Particles + Depth-Buffer Collision**, **256² RGB Pixel-Melting GPU 2D MLS-MPM**, Nubis 3D volumetric clouds, volumetric fire/smoke/god-ray fog; consumes `Depth` & `STBN` |
| `Plugin/CompKit/CompKit.aux2` | `CompKit` | 14 | 34 | **McGuire Tile-Max RSMB**, **Bidirectional Occlusion-Aware Flow Retime** & Datamosh, **4-Point Planar Tracker**, **Multi-Spline Bezier Roto**, **Depth-Peeling Z-Defocus**, SVGF, IBK keyer, HDR Optical Flares, SmartVector UV, 5-level Laplacian Blend; exports `Flow` |
| `Plugin/ColorIO/ColorIO.aux2` | `ColorIO` | 19 | 4 | **ACES 2.0**, **`.cube` 3D LUT** (`ColorIO_GetLut3DSRV`), **OpenEXR ZIP Compression & Multi-Layer AOV** (`set_exr_aov_layer`/`list_exr_layers`), 10 Cinema Log IDTs / 7 ODTs, 4-way LDS GPU Video Scopes dock, native `.exr`/`.hdr`/`.pfm` HF64 I/O |
| `Plugin/TextVec/TextVec.aux2` | `TextVec` | 9 | 8 | **SVG2 & Lottie v2** (4×MSAA HDR + drag-and-drop), **Vertical CJK**, **COLRv1** color glyphs, **LRU Glyph Atlas**, DirectWrite variable fonts, analytical 4-channel MTSDF typography, MG Shape Layers |
| `Plugin/QuickFX/QuickFX.aux2` | — | 0 | 0 | **Unified QuickFX launcher & Control Center dock** (`Ctrl+Space` fuzzy search across 4 languages/Pinyin, **255** one-click presets, plugin toggles and view shortcuts) |

---

## Hardware Benchmarks (RTX 50 Series / 1920×1080 FP16)

NVIDIA GeForce RTX 50 Series · 32.0.16.2147 · MSVC 19.52 x64 Release · D3D11 FL 11_1 · Debug Layer ON

Native kernel measurements exclude timeline playback, compositing outside the tested effect and encoding. ColorIO reports P50 / P95 in ms after 4 warm-ups and 32 samples. The synchronized path includes a second submission to collect the first readback.

| Module & Workload | Resolution / Scale | Measured Time | Timing scope |
|---|---|---:|---|
| `PerfOpt.aux2` FidelityFX CAS (18×18 LDS HDR) | 1920×1080 FP16 | 0.089 ms | Synchronized batch mean (n=10) |
| `GfxCore.aux2` Jimenez 13-Tap 6-Mip Bloom | 1920×1080 FP16 | 0.206 ms | Synchronized batch mean (n=10) |
| `Mesh3D.aux2` 4×MSAA PBR + 2048² Shadow Map | 1920×1080 FP16 | 0.476 ms | Synchronized batch mean (n=20) |
| `ColorIO.aux2` Scopes | 1920×1080 stride=1 | 0.0349 / 0.1607 ms | CPU submission |
| `ColorIO.aux2` Scopes | 1920×1080 stride=1 | 0.0695 / 0.1871 ms | GPU timestamps |
| `ColorIO.aux2` Scopes | 1920×1080 stride=1 | 0.2323 / 0.5885 ms | Synchronized readback |
| `CompKit.aux2` Burt-Adelson 5-Level Laplacian Blend | 1920×1080 FP16 | 0.266 ms | Synchronized batch mean (n=10) |
| `ParticleFX.aux2` GPU Particles (262,144 particles) | 1920×1080 FP16 | 0.388 ms | GPU timestamp mean |
| `CompKit.aux2` 4-Level GPU Optical Flow + RSMB | 1920×1080 FP16 | 0.501 ms | Synchronized batch mean (n=8) |
| `ParticleFX.aux2` GPU Particles (1,048,576 / 1M particles) | 1920×1080 FP16 | 0.865 ms | GPU timestamp mean |
| `ParticleFX.aux2` GPU 2D MLS-MPM (65,536 Snow SVD particles) | 256×256 grid / 1080p | 1.679 ms | GPU timestamp mean |
| `ParticleFX.aux2` 3D Volumetric Clouds (48-step raymarch) | 1920×1080 FP16 | 0.937 ms | GPU timestamp mean |

---

## Script2 and localization

**43** user scripts · **157** selectable items · **363** effect keys · UTF-8

- `Script/[Aul2Box_Pack]/` — **30** / **157** (`.anm2` 19/126 · `.obj2` 8/19 · `.scn2` 1/1 · `.cam2` 1/7 · `.tra2` 1/4) · `--select` + `--group@` + `--hide@`
- `Script/[ExEdit_Plus]/` — **5** / **55** (`.anm2` 25 · `.obj2` 15 · `.cam2` 3 · `.scn2` 10 · `.tra2` 2) · Existing projects only
- 8 companion scripts · `ColorIO_ACES`, `CompKit_ProFX`, `GfxCore_Render`, `Mesh3D_HardwarePBR`, `ParticleFX_GPU`, `PerfOpt_ProfilerHUD`, `SmartFX_NeuralFX`, `TextVec_Motion`
- 20 `.aul2` · 4 × 5 (`Default` 日本語 / 简体中文 / English / 한국어) · Menus, controls, panels and tooltips follow the interface language. Project keys stay in Japanese.

### Featured workflows

- **[Projection & Material Layers](Docs/zh-CN/PROJECTION_LAYERS.md)** builds wave surfaces, point grids, spherical materials and underwater scatter from native shapes, or overprints text and relights Mesh3D world normals.
- **Wanxiang Particles** emits the current image continuously. The background image, lines and faces start hidden. Choose from 12 modifiers under **Combine modifiers**. Existing projects can still use external modifiers and particle output.
- **[Lifecycle Curve Mode](Docs/en/PARTICLE_ANIMATION.md)** includes slowing sparks, spreading smoke, a burst and spin reversal. Add **Wanxiang Particle Lifetime and Forces** immediately before the emitter to edit size, opacity, speed and spin at birth, a custom midpoint and the end of life.
- **[Component rigs](Examples/Rigs/README.md)** · Compound Paths / Contact Cascade / Spatial Relay
- **Spatial Effect Field** publishes one of eight fields to a shared slot. Move a box through the scene to stagger strokes and clones or deflect individual particles.
- **Zero-Copy GPU Luma Map → Unified Halftone & Polygon Mask Engine (`@Aul2Box_Mask.anm2`)**: `@輝度マップ保存` (`cache:aul2_luma_1..16`) feeds unified `@ハーフトーン抜` (8-shape `fwidth`-antialiased Halftone Cutout / 5-shape Polygon Mosaic Mask w/ Luma Map / 3–16-vertex Polygon Local Effect) and `@図形マスク` directly in VRAM with 0 CPU readbacks, alongside `@高度合成` (48 HDR blends + BFS Transparent Bucket Fill + Checkerboard Alpha + Color Extract), `@特殊クリップ` (incl. Edge Noise Blur), `@筆跡マスク`, `@背景差分抜`, and `@滑らか縁取`.
- **Unified HDR GI, Optical Flare/Relight, Cinema Post, Bokeh/Motion Blur, 3D Voxel & Cross-Layer Bus Engines**: `@2D間接光` (full GfxCore Radiance Cascades GI + JFA SDF + 2.5D GTAO), `@光学フレア` (Optical Lens Flare / Anamorphic / 2.5D PBR Relighting + Iridescence / Glow Relight / Prism Halo), `@シネマ調色` (AgX / GfxCore Cinema Post / Classic RGB / Mono-Duotone / Aniso Kuwahara & Grain), `@レンズボケ` (Thin-Lens Bokeh / Camera DOF / Tilt-Shift / Depth-Map Bokeh / Custom Image Kernel Bokeh), `@動感ブラー` (Directional / Radial / Rotational / Auto-Velocity Motion Blur / One-Side Blur), `@画素3D展開` (6-Face Lit Voxels / 3D Shatter / Retro 2.5D Extrude / Multi-Layer Depth Stack), shared 3D lighting bus (`@3D光源` → `@3D材質光`), and expanded cross-layer bus suite (`@レイヤ連動駆動`, `@座標レイアウト槽`, `@バス追従配置`, `@共有バッファ` 60-frame ring history & clone link, `@中点無視設定` → `@中点無視`).
- **Unified Random Trigger, Manga/CMYK Toon, Fluid/XPBD/100K/SDF/MIR, Typography & Procedural UI**: `@ランダムフィルタ` (2-threshold + interval engine with 7 presets: Random Raster / Random Color Shift / Twitch / Clean Strip Warp / Random Blink-Scale / Custom Threshold / Random Monochromatic), `@質感トゥーン` (Manga Toon / CMYK 4-Plate Print Halftone / Mono Halftone / Character Halftone / Alpha-Mask Shape Tile), 7-section unified TA suite (`@Aul2Box_Text.anm2` with `@TA定番演出`, `@TA空間場`, `@切抜枠文字`, `@文字統合`) + Japanese IME/Ateji typing (`@打鍵変換`) & per-character free layout (`@自在文字配置`), `@光学波紋` (incl. Turbulence Warp & Sharp Geometric Twirl) & `@流体反応` (2D MacCormack Fluid & Gray-Scott), `@2D剛体` (2D Rigid + XPBD Voronoi Shatter/Cloth/Softbody), `@10万粒子` (100K AVX2 SoA + Vortex/Boids/SPH + SDF Collision + RMF Ribbons), `@3Dモデル` & `@基本3D立体` (DQ Twist Torus + PBR + SDF Raymarch CSG + 26-hedron + Cube Grid), `@棒スペクトル` & `@3D立体波形` (84-Bin CQT / 12-Bin Chromagram / 3D Wave Grid / Spherical Audio Particles), visual multi-Bezier curve editor (`@ベジェ軌道` → `@ベジェ速度`), 1-script puppet warp (`@パペット` w/ per-pin weight/Z/bus pin), cross-layer color bus (`@色取得`), and 19-section procedural graphics/UI/timeline/sprite-font suite (`@Aul2Box_GFX.obj2`).
- **2D MLS-MPM** · Liquid, jelly, snow and sand · `@連続体MPM` / `@粒子化崩解` / `B.mpm` / `ParticleFX.aux2`

---

## Installation

Download the release packages from [GitHub Releases](https://github.com/nsYW/Aul2Box/releases). **Drag `Aul2Box_v1.0.1.au2pkg.zip` directly into the main AviUtl2 window** without extracting, confirm the installation, and restart AviUtl2.

| Release Package | Included Components | How to Use |
|---|---|---|
| **`Aul2Box_v1.0.1.au2pkg.zip`** *(Main Installer)* | All 11 native binaries (10 `.aux2` plugins + `aul2box_core.mod2`) + all scripts & 19 `aul2_lib` modules (`aul2box.lua` / `aul2_sdk.lua` / `@Aul2Box_Shader.anm2` / 30 `[Aul2Box_Pack]` / 5 `[ExEdit_Plus]` / 8 plugin companions) + all 20 four-language `.aul2` packs + all 255 QuickFX presets + `perfopt_cli.py` + user manuals | Drag and drop directly into the AviUtl2 window to install everything cleanly |
| **`Aul2Box_Examples_v1.0.1.zip`** *(Optional Examples)* | 25 editable `.aup2` example projects (`Examples/` + `Examples/Rigs/`), `Gallery.html`, preview animations, SDK samples, and `README*.md` | Unzip anywhere on your drive and open `.aup2` projects freely without cluttering `C:\ProgramData\aviutl2\` |

> For custom source builds, `python Tools/package_au2pkg.py --tier perfopt` can still produce a standalone PerfOpt-only archive (`Aul2Box_PerfOpt_v1.0.1.au2pkg.zip`).

### AviUtl2 data directory

If `data\` exists beside `aviutl2.exe`, AviUtl2 uses that portable directory. Otherwise it uses `C:\ProgramData\aviutl2\`. Keep just one level of subfolders under `Plugin` and `Script`.

---

## Runtime isolation and hardening

- Use the official `aviutl2_sdk` C ABI without binary hooks, memory patches or fixed offsets.
- The 8 GPU plugins restore drawing state with `D3D11StateGuard`. PerfOpt limits background monitoring during export.
- `/MT /GS /sdl /guard:cf /CETCOMPAT` · ASLR / DEP · CPUID / AVX2 · 252/252 malformed input tests passed

---

## Examples, LuaLS, builds and verification

```text
Aul2Box/
├── Examples/      *.aup2
├── Plugin/        *.aux2
├── Script/        aul2box.lua · aul2box_core.mod2 · @Aul2Box_Shader.anm2
├── Language/      *.aul2
├── Tools/         LuaLS/ · build_all.ps1 · verify_all.py · package_au2pkg.py
├── NativeSrc/     PublicSDK/ · Samples/
└── Docs/          zh-CN/ · en/ · ja/ · ko/
```

- **Ready-to-Open Demo Projects (`Examples/`)**: Explore [`Examples/01_2D_MotionGraphics_Showcase.aup2`](Examples/01_2D_MotionGraphics_Showcase.aup2), [`Examples/02_HDR_Cinema_Color_Lighting.aup2`](Examples/02_HDR_Cinema_Color_Lighting.aup2), and [`Examples/03_3D_Particles_Voxel_Audio.aup2`](Examples/03_3D_Particles_Voxel_Audio.aup2) (see [`Examples/README.md`](Examples/README.md)).
- **Zero-Lock-In Third-Party SDK (`Script/aul2_sdk.lua`)**: Fuse Aul2Box into vanilla `obj.*` with `local ok, aul2 = pcall(require, "aul2_sdk"); local obj = ok and aul2.wrap(obj) or obj` (optional `{ accelerate = true }`) for fast filters, quad batching, 3D camera/light sync, audio, frame slots, `aul2.math`, and `aul2.engine` with automatic fallback ([API reference](Docs/en/API_REFERENCE.md)).
- **VS Code LuaLS Autocomplete (`Tools/LuaLS/`)**: Open this repository directly in VS Code with the LuaLS extension (`.luarc.json` is pre-configured for `Tools/LuaLS/aviutl2.meta.lua` & `Tools/LuaLS/aul2box.meta.lua`) for full hover docs and type checking on `obj.*`, `B.*`, `aul2box_core`, and all 9 `.aux2` modules.

```powershell
.\Tools\build_all.ps1 -RunTests
python Tools/verify_all.py --warp --require-luajit
python Tools/test_compat.py
python Tools/au2_sync_check.py
python Tools/perfopt_cli.py audit-scripts "Script"
python Tools/perfopt_cli.py audit-binaries "Plugin"
```

---

## Documentation

- [User manual](Docs/en/USER_MANUAL.md)
- [API reference](Docs/en/API_REFERENCE.md)
- [Script authoring and optimization guide](Docs/en/SCRIPT_AUTHORING_GUIDE.md)
- [MIT License](LICENSE)

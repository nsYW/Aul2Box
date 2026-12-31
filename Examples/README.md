# Aul2Box Showcase Projects (`.aup2`)

Ready-to-open **AviUtl ExEdit2 (AviUtl2)** demonstration projects requiring **zero external media files**. Every scene is constructed purely from built-in AviUtl2 Shape/Text objects, consolidated `[Aul2Box_Pack]` Script2 suites (26 files / 195 `@Sections`, part of the 38 user Script2 files / 257 selectable items / 331 embedded HLSL shaders), and native Aul2Box `.aux2` GPU plugins (9 hubs / 131 precompiled DXBC shaders; 462 GPU shaders total, `1920x1080`, `60 fps`, `48 kHz`).

## Prerequisites

1. Install **`Aul2Box_Complete_v1.0.0.au2pkg.zip`** by dragging and dropping it onto the AviUtl2 window and restarting AviUtl2.
2. Open any `.aup2` file below via **File -> Open Project** (or drag and drop onto the AviUtl2 timeline).

---

## Included Showcase Projects

| File | Duration | Featured Plugins & Scripts |
|---|---:|---|
| [`01_2D_MotionGraphics_Showcase.aup2`](01_2D_MotionGraphics_Showcase.aup2) | 10 s (600 f) | `@ベジェ軌道` + `@ベジェ速度` (shared visual curve bus), `@分割登場`, `@個別遅延`, `@ベジェ移動`, `@スライド切替`, `@ジグソー` (C1 cubic-Bezier beveled fracture), `@動的グリッド` (2D BSP), `@ランダムフィルタ` (`ランダムフィルタ@Aul2Box_Stylize`) |
| [`02_HDR_Cinema_Color_Lighting.aup2`](02_HDR_Cinema_Color_Lighting.aup2) | 10 s (600 f) | `@3D光源` + `@3D材質光` (multi-light GGX bus), `@特殊クリップ`, `@硝子と斜影` (frosted glass), `@2D間接光` (Radiance Cascades GI), `@光学フレア` (procedural HDR lens flare), `GfxCore HDR Cinematic Post` (Karis Bloom + Halation + Kodak 2383 + AgX), `ColorIO ACES & Log Grading` (ACES 2.0 JMh) |
| [`03_3D_Particles_Voxel_Audio.aup2`](03_3D_Particles_Voxel_Audio.aup2) | 10 s (600 f) | `@3Dトンネル`, `Mesh3D PBR Model` (4xMSAA PBR + DQ skinning + PCSS + XeGTAO + Depth bus), `ParticleFX GPU 1M Particles` (262K Lorenz attractor particles w/ 3D depth collision), `ParticleFX GPU 2D MLS-MPM` (65K live text melt), `@画素3D展開` (voxel torus morph), `@3D立体波形` (3D ring spectrum), `@色彩スコープ` (live waveform HUD) |

---

## Visual Previews

| 2D SDF + Mixbox + Jigsaw | HDR Cinema Radiance GI + Bloom |
|---|---|
| ![2D SDF Jigsaw Showcase](../Docs/assets/showcase_2d_sdf_jigsaw.png) | ![HDR Cinema GI Showcase](../Docs/assets/showcase_hdr_cinema_gi.png) |

| 3D Hardware PBR + GPU Particles | ColorIO 4-Way GPU Scopes + ACES 2.0 |
|---|---|
| ![3D PBR Particles Showcase](../Docs/assets/showcase_3d_pbr_particles.png) | ![ColorIO Scopes Showcase](../Docs/assets/showcase_scopes_audio.png) |

---

## Tips for Exploring

- **Preview Curve Bus (`01_2D_MotionGraphics_Showcase.aup2`)**: Uncheck `出力非表示` on Layer 2 (`ベジェ軌道@Aul2Box_Spline`) to inspect and interactively edit the cubic-Bezier velocity graph driving Layer 3 (`ベジェ速度@Aul2Box_Ease`).
- **Live ColorIO Dock (`02_HDR_Cinema_Color_Lighting.aup2`)**: Open **View -> ColorIO GPU Video Scopes** while scrubbing Layer 8 to watch real-time 16-bit HDR Waveform, RGB Parade, Vectorscope, and CIE 1931 xy telemetry.
- **Audio Reactivity (`03_3D_Particles_Voxel_Audio.aup2`)**: Drop any `.wav` or `.mp3` track onto Layer 9 to drive Layer 6 (`3D立体波形@Aul2Box_Spectrum`) in real time.

---

## Third-Party `aul2_sdk` Runnable Script Samples (`SDK_Samples/`)

Copy any `.anm2` file from [`SDK_Samples/`](SDK_Samples/) into your AviUtl2 `Script/` folder (also bundled inside the `Studio` and `Complete` `.au2pkg.zip` packages under `Plugin/GfxCore/SDK_Samples/`). Every sample follows the **zero-lock-in** contract: when Aul2Box is installed it uses GPU/AVX2/bus acceleration, and when Aul2Box is absent it falls back cleanly to vanilla AviUtl2 `obj.*` with zero errors.

| Sample Script | SDK APIs Demonstrated | Graceful Vanilla Fallback |
|---|---|---|
| [`01_SDK_FastBlurGlow.anm2`](SDK_Samples/01_SDK_FastBlurGlow.anm2) | `aul2.fx.blur`, `aul2.fx.glow`, `--filter` canvas safety | `obj.effect("ぼかし", ...)` & `obj.effect("発光", ...)` |
| [`02_SDK_BatchRingCards.anm2`](SDK_Samples/02_SDK_BatchRingCards.anm2) | `aul2.batch.quads`, `aul2.math.bezier_lut`, `aul2.math.ease` | Pure-Lua easing + single batched `obj.drawpoly(verts, 4, alpha)` |
| [`03_SDK_3DLightProject.anm2`](SDK_Samples/03_SDK_3DLightProject.anm2) | `aul2.scene.camera` (edit/render sync), `aul2.scene.light`, `aul2.scene.project` | `obj.getoption("camera_param")` + pure-Lua pinhole projection |
| [`04_SDK_AudioReactiveMask.anm2`](SDK_Samples/04_SDK_AudioReactiveMask.anm2) | `aul2.audio.level`, `aul2.audio.bpm`, `aul2.mem.publish`, `aul2.mem.read` | `obj.getaudio` spectrum + `obj.getinfo("bpm")` + `obj.copybuffer` |

See the full SDK documentation in [English](../Docs/en/THIRD_PARTY_SDK.md) or [简体中文](../Docs/zh-CN/THIRD_PARTY_SDK.md).

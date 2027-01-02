# Changelog

All notable changes to **Aul2Box** for AviUtl ExEdit2 (AviUtl2) are documented in this file.

The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/) and [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

---

## [1.0.1] — 2027-01-02

### Added
- **AE Pixel Sorter-Class Pixel Shadow & Span Controls (`@ピクセル整列` / `@信号グリッチ`)**:
  - Added directional **Pixel Shadow** (`ピクセル影%`, `影の長さpx`, `影の色`) casting crisp depth shadows along span origins and across adjacent unsorted pixels while preserving alpha.
  - Added deterministic **Random Span Break** (`区間ランダム分割%`), **Span Cycle** (`区間シフト%`), **Span Feather** (`境界フェザーpx`), and **Free Angle** (`自由角度`).
- **Authentic LED Wall Grid (`@VHSテープ` / `@信号グリッチ`)**: Upgraded `npr_led_crt` default to rounded-rectangle RGB vertical phosphor subpixels (`角丸RGB画素`) with optional circular dot matrix (`円形ドット`).
- **3D Paper Plane Flight Directions (`@紙飛行機`)**: Added 3D depth flight (`奥から手前へ` screen-in→out, `手前から奥へ` screen-out→in, and `3D自由方向` with pitch elevation `上下仰角`).
- **External / Layer / MaskBus Luma Wipe Sources (`@解析ワイプ` / `@マスクと切り抜き`)**: Luma wipe now supports current image, external image file, timeline layer, and MaskBus slot (1–16).
- **Pre-built Entrance Manual Progress & Out-of-the-Box Defaults (`@入場と分割`)**: Added `時間で自動再生` + `進行度(%)` toggle and visible non-zero default deltas for modes 8–12.
- **Unified `aul2.wrap(obj)` SDK Proxy & Multi-Level 3D Null Hierarchy**: Non-intrusive SDK augmentation proxy (`aul2_sdk.lua`) + multi-level 3D Null parent-child TRS chain (`anchor_link.lua`) + multi-segment 3D spatial Bezier tangent handles (`curves3d.lua` / `PathBus`).
- **7 New Interactive Rig Examples (`Examples/Rigs/*.aup2`) & 6 New Presets (`Preset/Aul2Box/*.object`)** (25 examples, 255 presets total).

### Changed
- **2-Package Release Simplification**: Consolidated 4 confusing `.au2pkg` tiers into 2 clean release artifacts — **`Aul2Box_v1.0.1.au2pkg.zip`** (single unified installer with all 11 native binaries, scripts, 19 `aul2_lib` modules, 20 four-language `.aul2` packs, 255 presets, and user manuals; zero internal dev docs) + **`Aul2Box_Examples_v1.0.1.zip`** (25 editable `.aup2` projects + gallery).
- **Structural Deduplication & Cold-Start Slimming**:
  - Unified all **8** native GPU command queues into a single generic `aul2_queue::BoundedCommandQueue` template in `NativeSrc/PublicSDK/aul2_queue_ttl.hpp` (-784 plugin queue lines).
  - Reduced Script2 Lua duplication by **87.8%** (13,602 → 1,666 lines, 1.5% overall) and eliminated all verbatim duplicate Script2 HLSL blocks (**432 declarations = 432 unique shaders**, removing 220 lines of dead HLSL).
  - Split monolithic `particle_rt.lua` (7,773 lines) into domain lazy modules (`text_anim.lua`, `mesh_shapes.lua`, `audio_rt.lua`, `particle_rt.lua`) and slimmed eager `Script/aul2box.lua` by **-34.5%** (8,230 → 5,388 lines via `opt.lua`, `bus_fx.lua`, `core_ext.lua`).
  - Decluttered primary menus by moving low-level bus nodes (`@マスクバス発行`, `@ワープ統合出力`) to `Aul2Box\便利機能`.
- **CI/CD & Build Speedup**: Added `pip`, `sccache`, `script_dxbc_cache`, and `vcpkg` binary caching, parallel `ctest --parallel 4`, strict `$LASTEXITCODE` / `--strict` guards, and fixed MSVC Debug `/O2` + `/RTC1` (`D8016`) conflict.

### Fixed
- **ColorIO Grading Dock (`Aul2Box 调色台`)**: Fixed right/bottom white blank margins across all window sizes and 100%–200% DPI by syncing child rect to the AviUtl2 host container; suppressed redundant inner `×` when hosted so closing takes a single click without leaving an empty white shell.
- **Camera, PathBus & Cross-Scene Safety**: Fixed `sc_pbus_spring` normalized travel response, horizontal XY/XZ PathBus 90° roll & dual-rail banking, 5-pose shutter exposure sampling of PathBus/rig tracks, cross-VM `global` + `(scene_id, reference_frame)` PathBus isolation, `@螺旋カメラ` Mode 4 target-layer time & paused spring re-integration, `host_camera::read` narrow-FOV distance cap (`5e6f`), `anchor_link.local_point` 3D ray-plane intersection, `B.bus.virtual_group` quaternion composition + stale render-stamp guards, closed-loop RMF/curvature seams, and `@統一クローン配列` `"linear"` polyline dispatch.
- **Visual & Runtime QA Fixes**:
  - `@枠と輪郭`: Cleaned outward glow/expansion in `区域边框` and replaced disconnected quads with miter/round-joined non-blowout ribbons for wide `轮廓追踪` strokes.
  - `@時間置換`: Eliminated D3D11 RTV/SRV self-read hazard via `acc0`/`acc1` ping-pong buffers and hardened movie-frame size fallback.
  - `@光学フレア` & `@レンズフレア光源`: Offset secondary anchor defaults away from `(0,0)` center gizmo (`(180,110)` / `(160,90)`).
  - `@タイル配置`: Made「画面全体に敷き詰める」scale-aware across `obj.zoom` / Standard Drawing `拡大率` with symmetric even padding.
  - `@特殊クリップ` (`境界ノイズ暈`): Added automatic `expand_object` padding to prevent edge clipping.
  - `B.individual_delay`: Cached per-frame invariant `t_now` baseline track queries (cutting 100-piece host queries by >50%).
  - Core safety: Hoisted `_H.safe_clamp` in `aul2box.lua` (fixing nil export), guarded `hex_rgb01` against `±Inf` → `NaN` in `@Aul2Box_Transition.scn2`, and restored `package.path` cleanly in `@Aul2Box_Fracture.anm2` / `@Aul2Box_Layout3D.anm2`.

---

## [1.0.0] — 2026-12-24

### Added
- **Unified Portable CMake + Ninja Build System**:
  - Root [`CMakeLists.txt`](CMakeLists.txt), [`Tools/build_all.ps1`](Tools/build_all.ps1), and per-target `NativeSrc/*/CMakeLists.txt` with zero hardcoded workstation paths (`vswhere.exe` + Windows SDK `fxc.exe` auto-discovery).
  - Vendored official MIT-licensed `aviutl2_sdk` headers under [`ThirdParty/aviutl2_sdk/`](ThirdParty/aviutl2_sdk/) with `-DAVIUTL2_SDK_DIR=...` override support.
  - Full CTest integration (`-DAUL2_BUILD_TESTS=ON`) covering all 10 native unit and D3D11 suites (with automatic `D3D_DRIVER_TYPE_WARP` fallback for headless CI runners).
- **10 Hardened Native x64 Binaries (`RequiredVersion() == 2003500`, `/W4 /WX /MT /GS /sdl /guard:cf /CETCOMPAT`, zero binary hooks)**:
  - **`Script/aul2box_core.mod2`** (**211** C++20/AVX2+SSE2 exports): 2D vector geometry/offset/SVG/CDT, 2D vision/FFT/RANSAC/Guided Filter/Telea/skeleton/seam carving, 2D physics joints/raycast/IK/A*/ORCA/BlueNoise/WFC, MLS-MPM, PGA, topology, rigid-body/XPBD, and audio DSP.
  - **9 `.aux2` Native GPU/Audio/Vector/AI Plugins** (**78** Lua bridge exports, **131** precompiled DXBC shaders):
    - `PerfOpt.aux2` (16 DXBC): hardware triple-buffered GPU Timestamp Ring, dual GPU+CPU Performance Monitor dock, `IDXGIDevice3::Trim()`, zero-churn UAV/SRV pool, and 6 zero-hook GPU fast filters.
    - `GfxCore.aux2` (13 DXBC): 8-cascade 2D Radiance Cascades GI, exterior JFA SDF, Kawase HDR Bloom, Halation + cinema film stock emulation + Gate Weave, 2-pass Kuwahara, AgX + 3D LUT, and `Aul2Box_GetAovMeta`.
    - `SmartFX.aux2` (21 DXBC): zero-copy D3D11/D3D12 Shared NT-Handle DirectML, dynamic multi-IO (RVM/RIFE/SAM2/LaMa), 512px Hanning overlap-tiled 4K/8K SR, monocular depth + temporal stabilization, and GPU fallbacks.
    - `ColorIO.aux2` (3 DXBC): `.cube` 3D LUT with GPU tetrahedral interpolation, ACEScg AP1 wide-gamut, ACES 2.0 CAM/JMh DRT, pure-C++20 OpenEXR (NONE/RLE/ZIPS/ZIP16 + tiled/AOV), and async GPU scopes.
    - `Mesh3D.aux2` (14 DXBC): 4xMSAA hardware PBR, HDRI/Nishita IBL cubemap + BRDF LUT, 16-tap PCSS + Alpha-Cutout shadows + Shadow Catcher, XeGTAO, 512-bone + `.vmd` + Morphs, and Min-Depth MSAA resolve.
    - `ParticleFX.aux2` (22 DXBC): 1M GPU particles with 4-pass 16-bit GPU radix sort, Depth SRV collision, live layer RGB+Alpha dissolve, 256^2 RGB pixel-melting GPU MLS-MPM, and half-res bilateral volumetric clouds/fire/fog.
    - `CompKit.aux2` (34 DXBC): McGuire TileMax/NeighborMax RSMB, bidirectional optical-flow retime, SVGF temporal denoise, IBK clean-plate/edge-extend/light-wrap, 8-spline Boolean roto, 4-pt planar tracker, depth-peel Z-Defocus, and async 6-DOF stabilizer.
    - `TextVec.aux2` (8 DXBC): SVG (`<style>/<use>/<clipPath>/<mask>/<text>`), Lottie (Precomp/Matte/Mask/Repeater/Gradient), DirectWrite vertical CJK/word-wrap/COLRv1, and 2048^2 LRU MTSDF glyph atlas.
    - `AudioKit.aux2`: 8-band parametric EQ, O(1) 4x True-Peak limiter + 4-bus sidechain ducking, zero-latency partitioned FFT convolution reverb, STFT Wiener spectral de-noise, lock-free `AudioKit_GetLiveBus`, and HiDPI live EBU R128 LUFS dock.
  - **Public Inter-Plugin Bus SDK (`NativeSrc/PublicSDK/aul2box_bus.hpp` & `d3d11_state_guard.hpp`)** + compilable third-party `.aux2` sample under [`NativeSrc/Samples/ThirdPartyBusSample/`](NativeSrc/Samples/ThirdPartyBusSample/).
- **Unified "Core Engine + Preset" Script2 Suite & Embedded HLSL 5.0 Library**:
  - `Script/aul2box.lua` (**25 sections / 269 `B.*` symbols**, zero-GC hot paths, dual LuaJIT + Lua 5.1 compatible).
  - `Script/@Aul2Box_Shader.anm2` (**11 `--hidemenu` sections / 58 HLSL shaders** including `@SDF_IQ2D`).
  - **38** user Script2 files (**257** selectable items / **268** total Script2 effect keys across **26** `[Aul2Box_Pack]` / **195** unified preset-driven `@Sections`, **5** `[ExEdit_Plus]` / **55** `@Sections`, and **7** native plugin companions) embedding **331** strict HLSL 5.0 shaders (**326** `ps_5_0` + **5** `cs_5_0`; **462** total GPU shaders across the suite).
  - **Zero-Duplication "Core Engine + Preset" Dynamic UI (`--select` + `--group@` + `--hide@`)**: All flagship HDR/GPU/physics/audio engines are consolidated cleanly inside `[Aul2Box_Pack]` with zero dual menus and zero capability loss — including unified `@ランダムフィルタ` (7 presets), `@質感トゥーン` (Manga/CMYK/Mono/Character Halftone/Alpha Shape Tile), `@2D間接光` (full GfxCore Radiance Cascades GI + JFA SDF), `@光学フレア` (Optical/Anamorphic/2.5D PBR Relight/Glow/Prism), `@レンズボケ` (Thin-Lens/Camera DOF/Tilt-Shift/Depth-Map/Custom Image Kernel), `@動感ブラー` (Dir/Radial/Spin/Auto-Velocity/One-Side), `@シネマ調色` (AgX/GfxCore Cinema Post/Classic RGB/Mono-Duotone/Kuwahara), `@画素3D展開` (6-Face Voxels/3D Shatter/Retro 2.5D/Multi-Layer Extrude), `@ハーフトーン抜` (Halftone/Polygon Mosaic/Polygon Local FX), `@TA定番演出` & `@TA空間場`, `@光学波紋` (incl. Turbulence Warp & Sharp Geometric Twirl) & `@流体反応`, `@2D剛体` (Rigid + XPBD Shatter/Cloth/Softbody), `@10万粒子` (100K AVX2 + Vortex/Boids/SPH + SDF Collision + RMF Ribbons), `@3Dモデル` & `@基本3D立体` (DQ Twist Torus + PBR + SDF Raymarch CSG + 26-hedron + Cube Grid), `@棒スペクトル` & `@3D立体波形` (84-Bin CQT / 12-Bin Chromagram / 3D Wave Grid / Spherical Audio Particles), and expanded cross-layer bus workflows (`@レイヤ連動駆動`, `@座標レイアウト槽`, `@バス追従配置`, `@共有バッファ` 60-frame ring history & clone link, `@中点無視設定` → `@中点無視`, `@自在文字配置`).
- **4-Language Differential Localization, Creator DX & Release Tooling**:
  - **20** `.aul2` localization packs (`Default`, `English`, `简体中文`, `한국어` x 5 packs) + complete 4-language manuals, API references, authoring guides, and classic migration guides under `Docs/{en,zh-CN,ja,ko}/`.
  - VS Code LuaLS type stubs ([`.luarc.json`](.luarc.json), `Tools/LuaLS/{aul2box,aviutl2}.meta.lua`), 3 validated `.aup2` demos under [`Examples/`](Examples/), and GPU-rendered showcase gallery under `Docs/assets/`.
  - [`Tools/package_au2pkg.py`](Tools/package_au2pkg.py), [`Tools/au2_sync_check.py`](Tools/au2_sync_check.py), [`Tools/verify_all.py`](Tools/verify_all.py) + [`Tools/headless_shader_test.cpp`](Tools/headless_shader_test.cpp), [`Tools/perfopt_cli.py`](Tools/perfopt_cli.py), [`Tools/install_aul2box.ps1`](Tools/install_aul2box.ps1), and GitHub Actions CI/Release workflows.

### Fixed & Restored (Full Source Audit Remediation)
- **Systemic Bug Remediation Across All 38 User Script2 Files**:
  - Eliminated all **85** erroneous `obj.clearbuffer(..., 0x000000)` opaque-black buffer clears across 13 Script2 files (restoring clean alpha transparency in `@Aul2Box_Text3D`, `@Aul2Box_Spectrum`, `@Aul2Box_Sim`, `@Aul2Box_GFX`, `Mesh3D_HardwarePBR`, and more) and added a permanent static gate in `Tools/verify_all.py`.
  - Resolved **45+** algorithmic, API, stride, and crash bugs (including `@等角変形` Analytic-AA Mobius/Swirl swap, `@流体反応` opaque blackout & draw order, `@音多角形` `obj.getaudio` signature, `@個別遅延` zoom delay dead code, `@ボーンIK` 3D stride, `@螺旋カメラ` double roll & `@平行カメラ` pitch inversion, `PerfOpt_ProfilerHUD` `blend="none"` punch-through, `[ExEdit_Plus]` `@簡易変形` nil crash & enum conversions, opaque-video no-ops, +35% overexposure, missing `領域拡張` on non-filter effects, invalid `--hide@` syntax, and dead UI/cbuffer bindings).
- **21 Restored Classic P0 Workflows & 6 New `@Sections`**:
  - Added `@バス追従配置` (activating live consumers for `table_cells` & `stroke_tip`), `@レイヤ連動駆動` (cross-layer kinematics/audio/mirror driver), `@座標レイアウト槽` (per-item layout morph & transform parameter bus), `@自在文字配置` (per-character font/size/color/anchor layout), and pure-Lua `@中点無視設定` + `@中点無視` (keyframe midpoint-ignoring interpolation).
  - Restored full implementations across existing engines: 3D camera `culling` front/back card (`@カード折紙`), 4 full `@展開と立方` modes, BFS anchor Transparent Bucket Fill & Checkerboard Alpha & Color Extract (`@高度合成`), Edge Noise Blur (`@特殊クリップ`), 3D Blind (`@巻物と渦3D`), Background Window Cutout (`@硝子と斜影`), Fade+Alpha (`@定番登場`), 6-Edge Frame Bar Anim & 8-Shape Area Frame (`@枠と輪郭`), Custom Image Kernel Bokeh (`@レンズボケ`), true binary line-bundle `Modulator` (`@デジタル崩壊`), Random Monochromatic (`@ランダムフィルタ`), Character Halftone & Alpha Shape Tile (`@質感トゥーン`), Emboss Tile (`@低ポリ幾何`), Color-Keeping Edges (`@線画スケッチ`), Dither Gradient (`@ディザ二値`), Per-Channel RGB Dilate/Erode (`@減色と形態`), Cyclic Bit Shift (`@色域ミキサ`), Sharp Geometric Twirl (`@光学波紋`), per-pin Puppet weight/depth/bus binding (`@パペット`), Spherical Shatter & Endless Refracted Glass (`@ガラス破砕`), Regular Polyhedra / 26-hedron / 3D Gear (`@3D貼付立体`), Cube Grid (`@基本3D立体`), Radial Burst Plexus (`@連結と群衆`), Multi-Point Camera Tour (`@自動追従`), IMU Gyro Shake (`@カメラ揺れ`), Ring/Sector Timer (`@時計と図表`), Polyline Arrow (`@スマート矢印`), 3D Wave Grid & Spherical Audio Particles (`@3D立体波形`), Multi-Ray Spotlight (`@3D光源`), Percent Position (`@画面フィット`), Ateji Conversion (`@打鍵変換`), 60-Frame Ring History & Clone Link (`@共有バッファ`), plus complete `rikky` particle parity (`動画素材`, all **18** `po_sub` sub-animations, `個別ばらつき`, `po_hook_id`).
- **4-Language Documentation Sync**:
  - Updated `USER_MANUAL.md` across all 4 languages to cover all **257** selectable items, documented the expanded `_G._AUL2_BUS` channels in `API_REFERENCE.md`, removed the legacy migration guide files, and synchronized verified counts (**39** Script2 files / **257** user items / **268** effect keys / **331** Script2 HLSL = **326** `ps_5_0` + **5** `cs_5_0` / **462** total GPU shaders) across all 4 languages.

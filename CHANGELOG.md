# Changelog

All notable changes to **Aul2Box** for AviUtl ExEdit2 (AviUtl2) are documented in this file.

The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/) and [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

---

## [1.0.0] — 2026-12-24

### Added
- **Unified Portable CMake + Ninja Build System**:
  - Root [`CMakeLists.txt`](CMakeLists.txt), [`build_all.ps1`](build_all.ps1), [`build_all.bat`](build_all.bat), and per-target `NativeSrc/*/CMakeLists.txt` with zero hardcoded workstation paths (`vswhere.exe` + Windows SDK `fxc.exe` auto-discovery).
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
  - **38** user Script2 files (**249** selectable items / **260** total Script2 effect keys across **26** `[Aul2Box_Pack]` / **187** unified preset-driven `@Sections`, **5** `[ExEdit_Plus]` / **55** `@Sections`, and **7** native plugin companions) embedding **292** strict HLSL 5.0 shaders (**287** `ps_5_0` + **5** `cs_5_0`; **423** total GPU shaders across the suite).
  - **Zero-Duplication "Core Engine + Preset" Dynamic UI (`--select` + `--group@` + `--hide@`)**: All flagship HDR/GPU/physics/audio engines are consolidated cleanly inside `[Aul2Box_Pack]` with zero dual menus and zero capability loss — including unified `@ランダムフィルタ` (6 presets), `@質感トゥーン` (Manga/CMYK/Mono Halftone), `@2D間接光` (full GfxCore Radiance Cascades GI + JFA SDF), `@光学フレア` (Optical/Anamorphic/2.5D PBR Relight/Glow/Prism), `@レンズボケ` (Thin-Lens/Camera DOF/Tilt-Shift/Depth-Map), `@動感ブラー` (Dir/Radial/Spin/Auto-Velocity/One-Side), `@シネマ調色` (AgX/GfxCore Cinema Post/Classic RGB/Mono-Duotone/Kuwahara), `@画素3D展開` (6-Face Voxels/3D Shatter/Retro 2.5D/Multi-Layer Extrude), `@ハーフトーン抜` (Halftone/Polygon Mosaic/Polygon Local FX), `@TA定番演出` & `@TA空間場`, `@光学波紋` (incl. Turbulence Warp) & `@流体反応`, `@2D剛体` (Rigid + XPBD Shatter/Cloth/Softbody), `@10万粒子` (100K AVX2 + Vortex/Boids/SPH + SDF Collision + RMF Ribbons), `@3Dモデル` & `@基本3D立体` (DQ Twist Torus + PBR + SDF Raymarch CSG), and `@棒スペクトル` (84-Bin CQT / 12-Bin Chromagram / Rolling Spectrogram).
- **4-Language Differential Localization, Creator DX & Release Tooling**:
  - **20** `.aul2` localization packs (`Default`, `English`, `简体中文`, `한국어` x 5 packs) + complete 4-language manuals, API references, authoring guides, and classic migration guides under `Docs/{en,zh-CN,ja,ko}/`.
  - VS Code LuaLS type stubs ([`.luarc.json`](.luarc.json), `Tools/LuaLS/{aul2box,aviutl2}.meta.lua`), 3 validated `.aup2` demos under [`Examples/`](Examples/), and GPU-rendered showcase gallery under `Docs/assets/`.
  - [`Tools/package_au2pkg.py`](Tools/package_au2pkg.py), [`Tools/au2_sync_check.py`](Tools/au2_sync_check.py), [`Tools/verify_all.py`](Tools/verify_all.py) + [`Tools/headless_shader_test.cpp`](Tools/headless_shader_test.cpp), [`Tools/perfopt_cli.py`](Tools/perfopt_cli.py), 1-click [`install_aul2box.ps1`](install_aul2box.ps1) / [`install_aul2box.bat`](install_aul2box.bat), and GitHub Actions CI/Release workflows.

# Changelog

All notable changes to **Aul2Box** for AviUtl ExEdit2 (AviUtl2) are documented in this file.

The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/) and [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

---

## [2.1.0] — 2026-12-24

### Added
- **Unified Portable CMake + Ninja Build System**:
  - Added root [`CMakeLists.txt`](CMakeLists.txt), [`build_all.ps1`](build_all.ps1), [`build_all.bat`](build_all.bat), and per-target `NativeSrc/*/CMakeLists.txt` with zero hardcoded local workstation paths (`vswhere.exe` + Windows SDK `fxc.exe` auto-discovery).
  - Vendored official MIT-licensed `aviutl2_sdk` headers under [`ThirdParty/aviutl2_sdk/`](ThirdParty/aviutl2_sdk/) with `-DAVIUTL2_SDK_DIR=...` override support.
  - Added CTest integration (`-DAUL2_BUILD_TESTS=ON`) covering all 10 native unit/D3D11 suites (with automatic `D3D_DRIVER_TYPE_WARP` fallback for headless runners).
- **Public Inter-Plugin Bus SDK v2.0 (`NativeSrc/PublicSDK/aul2box_bus.hpp`)**:
  - Added `Aul2AovMeta` (`Aul2Box_GetAovMeta`), `Aul2AudioLiveBus` (`AudioKit_GetLiveBus`), `Aul2Box_BusRegisterPluginV2`, `PerfOpt_ReportGpuMetrics`, and triple-buffered non-blocking hardware GPU timestamp ring (`Aul2GpuTimerRing` / `ScopedGpuTimer`).
  - Consolidated the canonical full-pipeline `D3D11StateGuard` into [`NativeSrc/PublicSDK/d3d11_state_guard.hpp`](NativeSrc/PublicSDK/d3d11_state_guard.hpp), eliminating 8-way per-plugin header drift.
  - Added compilable third-party C++20 `.aux2` plugin sample under [`NativeSrc/Samples/ThirdPartyBusSample/`](NativeSrc/Samples/ThirdPartyBusSample/).
- **Expanded Native GPU & Script2 Shader Pipelines**:
  - Upgraded native precompiled DXBC shaders across the 9 `.aux2` hubs from **97 -> 131** (including `Mesh3D` XeGTAO + IBL prefilter/BRDF LUT + MSAA resolve, `ParticleFX` 4-pass 16-bit GPU radix sort + layer RGB emission + depth-buffer collision + half-res bilateral clouds + 256^2 RGB MLS-MPM, `CompKit` IBK cleanplate stack + tile-max RSMB/Z-Defocus, `SmartFX` temporal depth EMA & NCHW pack/unpack, and `GfxCore` separable structure tensor).
  - Expanded embedded Script2 HLSL 5.0 shaders across all 49 Script2 files to **287** (**282** pixel shaders + **5** compute shaders; **58** in `@Aul2Box_Shader.anm2`).
- **In-Repo Release Engineering, CI/CD & Visual Regression Infrastructure**:
  - [`Tools/package_au2pkg.py`](Tools/package_au2pkg.py): self-contained 4-tier `.au2pkg.zip` builder with dynamic counts, deterministic ZIP output, SHA-256 checksums, and built-in strict AviUtl2 8-root validation.
  - [`Tools/au2_sync_check.py`](Tools/au2_sync_check.py) + [`Tools/au2_api_baseline.json`](Tools/au2_api_baseline.json): weekly AviUtl2 update API/ABI diff & built-in effect-key collision checker (baselined on AviUtl2 `v2.1.23`).
  - [`Tools/verify_all.py`](Tools/verify_all.py) + [`Tools/headless_shader_test.cpp`](Tools/headless_shader_test.cpp): full in-repo 4-gate verifier (287/287 strict `fxc /WX /Ges /O3`, UTF-8/LF/hygiene/`.aul2`/Markdown links, all 272 user `@Sections` live LuaJIT execution & NaN/Inf fuzzing, and 30-shader headless HW/WARP D3D11 visual regression suite).
  - [`install_aul2box.ps1`](install_aul2box.ps1) & [`install_aul2box.bat`](install_aul2box.bat): 1-click installer supporting auto-detection, safe backups, `-Tier`, `-DevLink` NTFS junctions, and `-Uninstall`.
  - [`.github/workflows/ci.yml`](.github/workflows/ci.yml) & [`.github/workflows/release.yml`](.github/workflows/release.yml): automated PR build/test/visual verification and tag-driven GitHub Releases with `SHA256SUMS.txt`.
  - Community & compliance docs: [`THIRD_PARTY_LICENSES.md`](THIRD_PARTY_LICENSES.md), [`CHANGELOG.md`](CHANGELOG.md), [`CONTRIBUTING.md`](CONTRIBUTING.md), [`SECURITY.md`](SECURITY.md), and structured GitHub issue forms.

### Changed
- Standardized `/W4 /WX /MT /GS /sdl /guard:cf /CETCOMPAT` across all 10 native binaries (including `aul2box_core.mod2`).
- Improved cross-platform test portability by removing hardcoded local paths and adding WARP fallback across all GPU test binaries.

---

## [2.0.0] — 2026-12-23

### Added
- Initial public release of **Aul2Box** for AviUtl ExEdit2 (`RequiredVersion() == 2003500`, zero binary hooks, static `/MT` CRT).
- **10 Native x64 Binaries**: `aul2box_core.mod2` (183 exports) + 9 `.aux2` plugins (`GfxCore`, `PerfOpt`, `AudioKit`, `Mesh3D`, `SmartFX`, `ParticleFX`, `CompKit`, `ColorIO`, `TextVec`) with 97 precompiled DXBC shaders and zero-copy D3D11 shared SRV bus v1.
- **Unified Script2 Suite**: `Script/aul2box.lua` (18 modules), `Script/@Aul2Box_Shader.anm2` (53 HLSL shaders), 26 `[Aul2Box_Pack]` bundles (200 `@Sections`), 10 `[Aul2Box_FX]` flagship scripts, 5 `[ExEdit_Plus]` bundles (55 `@Sections`), and 7 native plugin companion scripts (**272** total selectable user items).
- **4-Language Differential Localization**: 20 `.aul2` packs (`Default`, `English`, `简体中文`, `한국어` × 5 packs) plus complete 4-language documentation under `Docs/{en,zh-CN,ja,ko}/`.
- **Offline Static Auditor**: `Tools/perfopt_cli.py` for LuaJIT trace/GC/NaN checks, strict `fxc.exe` verification, and PE security + AVX2 isolation auditing.

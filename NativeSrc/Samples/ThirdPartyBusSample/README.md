# ThirdPartyBusSample — Aul2Box Bus SDK v2.0 Consumer Sample (`.aux2`)

Minimal, self-contained C++20 AviUtl2 `.aux2` plugin demonstrating how independent third-party plugins integrate with **Aul2Box Bus SDK v2.0** ([`aul2box_bus.hpp`](../../PublicSDK/aul2box_bus.hpp)) and the canonical full-pipeline [`D3D11StateGuard`](../../PublicSDK/d3d11_state_guard.hpp) with **zero external library dependencies** and **zero DLL pinning**.

## Demonstrated Bus SDK v2.0 Integrations

| Provider Plugin | Bus API Used | Purpose |
|---|---|---|
| `GfxCore.aux2` | `acquire_stbn_srv(dev)` | Zero-copy 64×64×16 `R8_UNORM` spatiotemporal blue-noise `Texture3D` SRV |
| `Mesh3D.aux2` / `SmartFX.aux2` | `acquire_best_depth_srv(dev, prefer_3d)` + `get_3d_aov_meta` / `get_ai_aov_meta` | Zero-copy depth buffer SRV + versioned `Aul2AovMeta` (`depth_near`, `depth_far`, `view_proj`, `flags`) |
| `CompKit.aux2` | `acquire_flow_srv(dev)` + `get_comp_aov_meta` | Zero-copy optical flow motion vectors SRV + AOV metadata |
| `AudioKit.aux2` | `get_audio_live_bus(&audio_bus)` | Real-time `Aul2AudioLiveBus` MIR telemetry (`bpm`, `beat`, `onset`, `rms`, `lufs_momentary`, `bass/mid/treble`) |
| `PerfOpt.aux2` | `ScopedMemoryConsumer`, `Aul2GpuTimerRing` / `ScopedGpuTimer`, `report_gpu_metrics` | Cooperative VRAM eviction governor + non-blocking triple-buffered D3D11 GPU timestamp measurement + live monitor reporting |

All lookups use `GetModuleHandleW` + `GetProcAddress` exclusively (never `LoadLibraryW`), so:
1. Your plugin loads and runs cleanly even if none of the Aul2Box plugins are installed.
2. Uninstalling or updating Aul2Box via `.au2pkg.zip` is never blocked by pinned module references.
3. Every acquired `ID3D11ShaderResourceView*` is deterministically released by `ScopedSrvRef` on scope exit.

## Building

From an x64 Native Tools Command Prompt (or PowerShell after running `vcvars64.bat`):

```powershell
cmake -S NativeSrc/Samples/ThirdPartyBusSample -B build_sample -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build_sample --parallel
```

To build from an external project tree outside the Aul2Box repository, point CMake to your Aul2Box checkout:

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DAUL2BOX_ROOT="C:/path/to/Aul2Box"
cmake --build build --parallel
```

The build emits `ThirdPartyBusSample.aux2` hardened with `/std:c++20 /MT /GS /sdl /guard:cf /W4 /WX` and `/CETCOMPAT /DYNAMICBASE /HIGHENTROPYVA /NXCOMPAT /GUARD:CF`.

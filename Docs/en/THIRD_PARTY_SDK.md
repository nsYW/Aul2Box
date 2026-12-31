# Aul2Box Third-Party Developer SDK Guide

> **English** | [简体中文](../zh-CN/THIRD_PARTY_SDK.md)
>
> **Purpose**: A thin, **zero-lock-in** public Lua & C++ ABI facade for AviUtl2 script authors and plugin developers.
> **Stability Promise**: Exported namespaces, function names, argument positions, and return contracts stay backward-compatible. Even when end users **do not have Aul2Box installed**, scripts degrade gracefully to vanilla AviUtl2 `obj.*` and deterministic pure-Lua math with zero runtime errors.

---

## 1. 5-Line Zero-Lock-In Adoption Template

```lua
--track@radius:Blur Radius,0,400,48,1
local ok, aul2 = pcall(require, "aul2_sdk")
if ok then
    aul2.fx.blur(obj, radius) -- Uses PerfOpt GPU compute when Aul2Box is installed (radius >= 16), else vanilla blur
else
    obj.effect("ぼかし", "範囲", radius) -- Runs cleanly even with zero dependencies installed
end
```

VS Code users can add [Tools/LuaLS/aul2_sdk.meta.lua](../../Tools/LuaLS/aul2_sdk.meta.lua) to `.luarc.json` (`workspace.library`) for full autocompletion and type checking.

---

## 2. Six Public Namespaces at a Glance

| Namespace | Core Entry Points | When Aul2Box Is Installed | Automatic Fallback When Absent |
|---|---|---|---|
| **Metadata** | `api_version` (`1`), `version` (`"1.0.0"`), `available()`, `has(cap)` | Probes `perfopt` / `gfxcore` / `mesh3d` / `core` | Returns `false` |
| **`aul2.fx`** | `blur`, `glow`, `outline`, `chromakey`, `noise`, `resize`, `stats` | `PerfOpt.aux2` precompiled D3D11 compute shaders (separable blur / mip glow / JFA outline / Oklab / LDS stats) | Falls back to vanilla `obj.effect(...)` |
| **`aul2.batch`** | `quads(obj, cap)` -> `:add` / `:add_rect` / `:flush(alpha)` | `GfxCore` GPU batched draw submission | Falls back to single-call `obj.drawpoly(verts, 4, alpha)` |
| **`aul2.scene`** | `camera(obj)`, `light(obj, slot)`, `project(obj, x, y, z, cam)` | Syncs edit-view (`camera_mode == 2`) with `Mesh3D` orbit camera + shared 3D light bus | Falls back to `obj.getoption("camera_param")` |
| **`aul2.audio`** | `level(obj, band)`, `bpm(obj)` | Reads shared timeline-wide audio band/beat/BPM cache (zero duplicate FFT) | Returns `0.0` / `nil` |
| **`aul2.math`** | `clamp`, `lerp`, `smoothstep`, `rand01`, `ease`, `bezier_lut`, `fbm3`, `quat` | `aul2box_core.mod2` SSE2/AVX2 native C++20 kernels | Deterministic NaN-safe pure-Lua equivalents |
| **`aul2.mem`** | `slot(name)`, `publish(obj, slot)`, `read(obj, slot)`, `pingpong(a, b)` | Zero-copy same-frame VRAM `cache:` slot sharing & Ping-Pong | Direct `obj.copybuffer` / `obj.pixelshader` |

---

### Optional shared engines

The six basic namespaces are supplemented by 11 lazy-loaded modules. Check the module you need. Missing companion files can leave individual entries nil even when the runtime is available.

- [`aul2_path_cloner.lua`](../../Script/aul2_path_cloner.lua) · `engine.path`, `engine.field93`, `engine.cloner`
- [`aul2_mask_vector.lua`](../../Script/aul2_mask_vector.lua) · `engine.mask`, `engine.vector`
- [`aul2_warp_field.lua`](../../Script/aul2_warp_field.lua) · `engine.warp_core`, `engine.fluid_field`, `engine.track`
- [`aul2_time_delay.lua`](../../Script/aul2_time_delay.lua) · `engine.time_delay`, `engine.mod`, `engine.scene3d`

```lua
local ok, sdk = pcall(require, "aul2_sdk")
local path = ok and sdk.engine and sdk.engine.path
if path and path.get(1) then
    local point = path.sample(1, 0.5)
end
```

[C++ Bus SDK](../../NativeSrc/PublicSDK/aul2box_bus.hpp) · [C++ sample](../../NativeSrc/Samples/ThirdPartyBusSample/README.md) · [LuaLS](../../Tools/LuaLS/aul2_sdk.meta.lua)

## 3. Ready-to-Use `.anm2` Sample Scripts (`Examples/SDK_Samples/`)

Copy any `.anm2` file below into your AviUtl2 `Script/` folder (also packaged under `Plugin/GfxCore/SDK_Samples/` in the `Studio` and `Complete` `.au2pkg.zip` distributions). All 4 samples are automatically syntax-checked, executed, and NaN/Inf-fuzzed by `Tools/test_aul2_sdk.py` in **both** SDK-present and SDK-absent fallback modes:

| Sample Script | SDK APIs Demonstrated | Graceful Vanilla Fallback |
|---|---|---|
| [`01_SDK_FastBlurGlow.anm2`](../../Examples/SDK_Samples/01_SDK_FastBlurGlow.anm2) | `aul2.fx.blur` & `aul2.fx.glow` zero-readback GPU filters + `--filter` safety | Vanilla `obj.effect("ぼかし", ...)` & `obj.effect("発光", ...)` |
| [`02_SDK_BatchRingCards.anm2`](../../Examples/SDK_Samples/02_SDK_BatchRingCards.anm2) | `aul2.batch.quads` high-count card ring + `aul2.math.bezier_lut` / `aul2.math.ease` | Pure-Lua easing + single batched `obj.drawpoly(verts, 4, alpha)` |
| [`03_SDK_3DLightProject.anm2`](../../Examples/SDK_Samples/03_SDK_3DLightProject.anm2) | `aul2.scene.camera` (edit-view & render-view consistent) + `aul2.scene.light` + `aul2.scene.project` | `obj.getoption("camera_param")` + pure-Lua pinhole projection |
| [`04_SDK_AudioReactiveMask.anm2`](../../Examples/SDK_Samples/04_SDK_AudioReactiveMask.anm2) | `aul2.audio.level` / `aul2.audio.bpm` + `aul2.mem.publish` / `aul2.mem.read` zero-copy VRAM slots | `obj.getaudio` spectrum + `obj.getinfo("bpm")` + `obj.copybuffer` |

See [Examples/README.md](../../Examples/README.md) for the full showcase project index.

---

## 4. C/C++ Native Plugin Bus Integration

Native `.aux2` / `.auf2` plugin authors can drop in the single-header C ABI bridge [NativeSrc/PublicSDK/aul2box_bus.hpp](../../NativeSrc/PublicSDK/aul2box_bus.hpp) (see working reference plugin [NativeSrc/Samples/ThirdPartyBusSample](../../NativeSrc/Samples/ThirdPartyBusSample)) to read `Mesh3D` depth/normal buffers, share `GfxCore` STBN blue noise, and register cooperative VRAM-pressure trim callbacks.

# Aul2Box Complete API Reference Manual

## Tier 1: Recommended Quick Start (`aul2.wrap(obj)` Non-Intrusive Empowerment)

Third-party scripts should start with `Script/aul2_sdk.lua`. Two lines fuse Aul2Box directly into AviUtl2's native `obj.*` with **zero lock-in** — when Aul2Box is absent, scripts automatically fall back to vanilla `obj` and deterministic pure-Lua math:

```lua
local ok, aul2 = pcall(require, "aul2_sdk")
local obj = ok and aul2.wrap(obj) or obj
-- Optional transparent acceleration: local obj = ok and aul2.wrap(obj, { accelerate = true }) or obj

if obj.blur then
    obj:blur(24)
    obj:glow({ intensity = 1.2, radius = 20 })
else
    obj.effect("ぼかし", "範囲", 24)
end
```

- **Methods bound on `obj:`** (all native `obj.draw` / `obj.effect` / `obj.ox` reads & writes pass through; call `aul2.unwrap(obj)` to recover the raw host object):
  - **Fast GPU filters & stats**: `obj:blur(radius[, opts])` · `obj:glow([opts])` · `obj:outline([opts])` · `obj:chromakey([opts])` · `obj:noise([opts])` · `obj:resize([opts])` · `obj:stats([alpha_threshold])`
  - **Zero-GC quad batching**: `obj:quads([capacity])` (`:add` / `:add_rect` / `:flush`)
  - **Unified 3D scene & Edit-View sync**: `obj:camera()` · `obj:light([slot])` · `obj:project(wx, wy, wz[, cam])`
  - **Shared audio & tempo**: `obj:audio_level([band, source, layer])` · `obj:bpm([source, layer])`
  - **Zero-copy frame slots & ping-pong**: `obj:publish(slot[, src])` · `obj:read(slot[, dst])` · `obj:pingpong([buf_a, buf_b])`
- **Optional `{ accelerate = true }`**: transparently accelerates standard `obj.effect("ぼかし" / "発光" / "縁取り" / "クロマキー" / "ノイズ", ...)` when parameters match native fast paths (falling back cleanly otherwise) and syncs Edit-View `obj.getoption("camera_param")`.
- **Deterministic math & shared engine facades**:
  - `aul2.math`: `clamp` · `lerp` · `smoothstep` · `rand01` · `ease` · `bezier_lut` · `fbm3` · `quat`
  - `aul2.engine`: `path` · `field93` · `cloner` · `mask` · `vector` · `warp_core` · `fluid_field` · `track` · `time_delay` · `mod` · `scene3d`

---

## Tier 2: Common Utilities (`B.common` 24 Functions + 12 Shortcuts)

For lower-level math, geometry, or shader control, load `local B = require("aul2box")`. Use `B.common` for 24 common functions and `B.api` for 48 groups. Twelve groups also have direct shortcuts on `B`. Existing Lua functions and all **340** native registrations remain available.

Use `obj.draw(...)` for single draws and `obj.effect(...)` for light effects. For batches, write `local B = require("aul2box")` then `local obj = B.bind(obj)`. Binding preserves these two host functions and handles multi-face `drawpoly` and sampling options. Standalone shader calls go directly to the host. `B.unbind(obj)` returns the host object. Partial native writes raise an error to prevent a second draw.

The six `vm_*` batch functions use C++20 with runtime AVX2 or SSE2 selection. The host runs Lua. Loading the library leaves JIT settings unchanged. Use `B.motion("batch", ...)` for batched easing. Call `B.render.effect(obj, name, ...)` explicitly for glow or large blurs. Native blur starts at range 16. Off-center radial blur requires at least 40 and a suitable image size.

With the camera active, Mesh3D handles single-object `obj.draw` and textured or vertex-colored `obj.drawpoly`. Billboard options 1, 2 and 3 cancel yaw, yaw and pitch, or all three camera angles. A single card or triangle can use the 13 framebuffer modes. Special blends also support front-facing flat batches, disjoint tiles and isolated batches at varying depths. A varying-depth batch accepts up to 128 triangles or 64 quads. If the projected triangles cannot overlap, they share one draw. Otherwise the GPU sorts the fragments at each pixel. As the camera orbits, ordinary coplanar cards on higher-numbered timeline layers stay in front. Later draws win on the same layer. Distinct depths still determine occlusion. The host handles split cards in nested groups when their depth order is uncertain. Colors at coplanar overlaps may differ from the host.

Use each line independently in an image effect. Gaussian radius is the standard deviation in pixels. Directional blur takes degrees and pixels. Vortex strength is in degrees and radius is a percentage of half the image height. Zero strength leaves the image unchanged.

```lua
local B = require("aul2box")
B.blur("gaussian", {radius=20})
B.blur("motion", {angle=45, length=50})
B.warp("vortex", {strength=80})
```

Images and layers return a cache name, width and height, or `nil` on failure. Layer numbers start at 1. The raw current frame is read without additional effects. Use different cache names for simultaneous inputs.

```lua
local B = require("aul2box")
local texture, w, h = B.source("layer", 3, "tone")
local image = B.source("image", "D:/texture.png", "paper")
if texture then
    B.composite("laplacian", "object", "object", texture, {})
end
```

Module aliases are listed below. Use `capabilities` to query features, `status` for a submission token and `clear` for the selected module’s `clear_cache` only. Missing modules or methods return `nil` and a reason. Unknown actions raise an error. Native calls preserve argument order and multiple returns. `prepare_*` only prepares requests.

`core` · `gfx` · `audio` · `mesh3d` · `particlefx` · `smartfx` · `perfopt` · `colorio` · `compkit` · `textvec`

```lua
local B = require("aul2box")
local caps, err = B.api.module("capabilities", "gfx")
local r, g, b = B.color("from_hex", 0xff8040)
local t = B.common.saturate(0.5)
local u = B.motion("preset", 3, t, 0, 1, 1)
```

<details>
<summary>Tier 3: Advanced Full Catalog (24 <code>B.common</code> + 48 <code>B.api</code> groups / 340 Native Exports)</summary>

<!-- lua-api -->

- `B.common.clamp` · `B.common.saturate` · `B.common.lerp` · `B.common.rand01`
- `B.common.motion_time` · `B.common.motion_ease` · `B.common.ease` · `B.common.centripetal_catmull_rom`
- `B.common.hex_to_rgb` · `B.common.rgb_to_hex` · `B.common.oklab_lerp` · `B.common.rgb_to_oklab`
- `B.common.earcut` · `B.common.clip_polygon_halfplane` · `B.common.quat_from_euler_zyx_deg` · `B.common.quat_rotate`
- `B.common.external_map` · `B.common.dual_kawase_bloom` · `B.common.gpu_dispatch` · `B.common.capture_framebuffer`
- `B.common.read_audio_block` · `B.common.ring_spectrum` · `B.common.dynamics2_new` · `B.common.dynamics2_step`

| Lua | action |
|---|---|
| `B.api.module` | `has`, `list`, `capabilities`, `status`, `clear`, `check` |
| `B.api.source` / `B.source` | `image`, `layer`, `cache`, `framebuffer`, `open`, `save`, `directory` |
| `B.api.blur` / `B.blur` | `gaussian`, `motion`, `bokeh`, `shake`, `prepare` |
| `B.api.warp` / `B.warp` | `vortex`, `lens`, `mobius`, `poincare`, `turbulence`, `ewa`, `mls`, `page_curl`, `displace` |
| `B.api.composite` / `B.composite` | `laplacian`, `pigment`, `poisson`, `poisson_pixels`, `prepare_laplacian`, `prepare_roto`, `prepare_key`, `prepare_denoise`, `prepare_depth`, `prepare_flares` |
| `B.api.color` / `B.color` | `from_hex`, `to_hex`, `mix`, `delta`, `kelvin`, `lab`, `lch`, `srgb_to_linear`, `linear_to_srgb`, `rgb_to_oklab`, `oklab_to_rgb`, `rgb_to_oklch`, `oklch_to_rgb`, `rgb_to_jzazbz`, `jzazbz_to_rgb`, `ciede2000`, `transfer` |
| `B.api.noise` / `B.noise` | `texture`, `simplex2`, `simplex3`, `curl2`, `curl3`, `fbm`, `ridged2`, `ridged3`, `worley`, `blue_noise_2d`, `curl_noise_2d`, `curl_noise_3d`, `curl_noise_3d_batch`, `gabor_noise`, `perlin_worley`, `phasor_noise`, `simplex2s_2d`, `simplex2s_2d_batch`, `simplex2s_3d`, `simplex2s_3d_batch`, `simplex2s_4d`, `turb_jordan`, `turb_swiss`, `worley_smin` |
| `B.api.motion` / `B.motion` | `ease`, `preset`, `bezier`, `time`, `remaining`, `publish`, `slot`, `delay`, `cubic_bezier`, `bezier_lut`, `batch` |
| `B.api.particle` / `B.particle` | `register`, `plexus`, `animation`, `links`, `flight`, `boids_batch`, `integrate`, `create`, `emit`, `field`, `clear_fields`, `collider`, `step`, `boids`, `sph`, `ribbons`, `sort`, `stats`, `hash`, `render`, `prepare`, `prepare_clouds`, `prepare_fire_smoke` |
| `B.api.physics` / `B.physics` | `create`, `body`, `plane`, `joint`, `step`, `bodies`, `raycast`, `destroy` |
| `B.api.scene` / `B.scene` | `create`, `light`, `mesh`, `primitive`, `camera`, `render`, `camera_view`, `draw`, `host_view` |
| `B.api.material` / `B.material` | `set`, `bake`, `ibl`, `brdf` |
| `B.api.audio` / `B.audio` | `read`, `normalize`, `ring`, `level`, `media`, `tempo`, `block`, `analyze`, `fft`, `cqt`, `create`, `beats`, `sample`, `band`, `bus`, `lufs`, `register` |
| `B.api.light` | `bloom`, `jimenez`, `halation`, `bevel`, `plasma`, `shadow`, `glint`, `normal`, `relight`, `rays`, `caustics`, `dispersion`, `radiance`, `ssr`, `ao` |
| `B.api.filter` | `sharpen`, `vhs`, `kuwahara`, `classic`, `guided`, `inpaint`, `sort`, `resize`, `resize_into`, `seam` |
| `B.api.tone` | `aces`, `agx`, `neutral`, `batch`, `texture`, `prepare`, `open_grade`, `close_grade`, `toggle_grade`, `grade_visible`, `grade_slot`, `grade_version`, `grade_lut`, `grade_wheels`, `reset_grade`, `export_grade` |
| `B.api.palette` | `cluster`, `quantize`, `dither`, `blue`, `stbn` |
| `B.api.lut` | `create`, `load`, `eval`, `export`, `fill`, `apply`, `parse`, `make`, `upload`, `render`, `prepare`, `set` |
| `B.api.scope` | `stats`, `preferences`, `exr_layers`, `prepare`, `exr_select` |
| `B.api.analysis` | `edges`, `components`, `distance`, `features`, `skeleton`, `persistence` |
| `B.api.flow` | `compute`, `sample`, `stats`, `warp`, `prepare_retime`, `prepare_blur`, `prepare_uv` |
| `B.api.tracking` | `homography`, `ransac`, `align`, `phase`, `prepare`, `prepare_stabilizer`, `project` |
| `B.api.transform` | `dual_quat`, `pga`, `batch`, `slerp`, `squad`, `quat`, `euler`, `rotate` |
| `B.api.curve` | `catmull`, `bezier`, `derivative`, `length`, `table`, `sample`, `hobby`, `create`, `distance`, `nurbs_arclen` |
| `B.api.polygon` | `triangulate`, `clip`, `moments`, `geom_earcut`, `earcut_triangulate`, `cdt`, `boolean`, `voronoi`, `hull`, `offset`, `simplify`, `inset`, `orient2d`, `incircle`, `winding_2d`, `winding_3d` |
| `B.api.shape` | `morph`, `hilbert`, `match`, `contour`, `svg`, `stroke`, `split`, `tiles`, `objects`, `prepare`, `prepare_svg`, `info` |
| `B.api.text` | `msdf`, `outline`, `glyph`, `prepare`, `render_strokes`, `split_strokes`, `animate`, `glitch`, `beat` |
| `B.api.mesh` | `load`, `skin`, `extrude`, `bevel`, `subdivide`, `geodesic`, `frames`, `view`, `info`, `preload`, `prepare_geometry`, `prepare_render`, `depth_camera`, `scene_light`, `publish_light`, `render_light_3d` |
| `B.api.spatial` | `build`, `raycast`, `morton`, `hilbert`, `sample`, `distance`, `combine` |
| `B.api.deform` | `create`, `solve`, `points`, `puppet` |
| `B.api.ik` | `solve`, `limited`, `two_bone` |
| `B.api.animation` | `load`, `camera`, `free`, `entrance`, `grid`, `split` |
| `B.api.layout` | `pack`, `graph`, `relax`, `wfc` |
| `B.api.path` | `find`, `crowd`, `match` |
| `B.api.sample` | `sphere`, `disk`, `ign`, `r2` |
| `B.api.random` | `pcg`, `philox`, `uniform`, `create`, `next`, `float` |
| `B.api.signal` | `fft`, `inverse`, `create`, `update`, `smooth`, `one_euro_create`, `one_euro_step` |
| `B.api.dynamics` | `create`, `step`, `spring`, `new`, `advance` |
| `B.api.math` | `dual`, `eigen`, `svd2`, `svd3`, `primes`, `clamp`, `saturate`, `lerp` |
| `B.api.fluid` | `create`, `inject`, `obstacle`, `step`, `export`, `stats`, `helmholtz`, `vortex`, `frame`, `prepare`, `gpu`, `reaction` |
| `B.api.mpm` | `create`, `image`, `rect`, `clear`, `info`, `render`, `step`, `prepare` |
| `B.api.xpbd` | `create`, `cloth`, `rigid`, `soft`, `fracture`, `vertices`, `body`, `poly`, `hash`, `step` |
| `B.api.gpu` | `dispatch`, `params`, `prepare_agx_spectral`, `prepare_jfa_sdf`, `prepare_kawase_bloom`, `prepare_kuwahara`, `prepare_radiance_cascades`, `prepare_spectrum`, `prepare_chain`, `prepare_quads`, `prepare_shader`, `prepare_builtin`, `history_has`, `prepare_history_fetch`, `prepare_history_push`, `prepare_param_cache_fetch`, `prepare_param_cache_store`, `lens_preset`, `clear_vram` |
| `B.api.smart` | `inspect`, `prepare_anime4k`, `prepare_denoise`, `prepare_depth_relight`, `prepare_frame_interp`, `prepare_inpaint`, `prepare_matting` |
| `B.api.fast` | `prepare_anime4k`, `prepare_cas`, `prepare_glow`, `prepare_outline`, `prepare_noise_grain`, `prepare_oklab_key` |
| `B.api.metrics` | `histogram`, `stats`, `read`, `prepare`, `purge`, `time`, `alert`, `record` |
| `B.api.resource` | `destroy`, `is_valid`, `wrap`, `count`, `info`, `stats`, `purge`, `sse2`, `budget` |
| `B.api.clipboard` | `get`, `set` |

<!-- /lua-api -->

</details>

## Legacy reference numbering

> The following index uses v1.0.0 numbering. RC4 adds two script files, seven menu entries and two native exports. See the [migration notes in Chinese](../zh-CN/CLASSIC_COMPATIBILITY.md).

> **English** | [简体中文](../zh-CN/API_REFERENCE.md) | [日本語](../ja/API_REFERENCE.md) | [한국어](../ko/API_REFERENCE.md) | [Repository Home](../../README.md) | [User Manual](USER_MANUAL.md) | [Script Authoring Guide](SCRIPT_AUTHORING_GUIDE.md) | [GitHub](https://github.com/nsYW/Aul2Box)
>
> Complete developer reference for **Aul2Box (`_Aul2Box_AviUtl2`)**, covering all four canonical programming interfaces:
> 1. **`Script/aul2box.lua`** (`local B = require("aul2box")`) — Full **25-section / 271 top-level symbol** LuaJIT 2.1 library including zero-GC `B.opt`, `B.bus`, `B.caps`, `B.harmony`, `B.utf8`, `B.time`, `B.poly`, and the complete 2D math/Bezier/SDF/spectral/layout/native suite (`B.vec2`, `B.mat2d`, `B.mat3`, `B.aabb2`/`B.obb2`/`B.rect`, `B.bezier2`, `B.hobby_curve`, `B.sdf`, `B.mixbox`, `B.oklch_gamut_clip`, `B.blend2d`, `B.layout2d`, `B.geom2d_extra`, `B.phys2d`)
> 2. **`Script/aul2box_core.mod2`** (`obj.module("aul2box_core")`) — All **221** C++20/AVX2 native script exports
> 3. **`Script/@Aul2Box_Shader.anm2`** — All **12 `--hidemenu` sections / 73 embedded HLSL 5.0 shaders** (including `@SDF_IQ2D`) with exact per-float `cbuffer constant0` layouts
> 4. **All 9 `.aux2` Native Plugins** — All **97** `obj.module(...)` exports, zero-copy `::Dispatch` protocol, **`NativeSrc/PublicSDK/aul2box_bus.hpp` v2.0**, and **`NativeSrc/PublicSDK/d3d11_state_guard.hpp`**

---

## Table of Contents

- [Section 1 — `local B = require("aul2box")` Complete LuaJIT 2.1 API](#section-1--local-b--requireaul2box-complete-luajit-21-api)
  - [1.1 Loading Pattern, Version Constants & Lazy Native Bridges](#11-loading-pattern-version-constants--lazy-native-bridges)
  - [1.2 NaN-Safe Scalar Math, Interpolation & Bitwise Ops](#12-nan-safe-scalar-math-interpolation--bitwise-ops)
  - [1.3 3D Vectors, Quaternions, Dual Quaternions & Dual Numbers (AD)](#13-3d-vectors-quaternions-dual-quaternions--dual-numbers-ad)
  - [1.4 Color Science, Physical Shading, Tone Mapping & 3D LUTs](#14-color-science-physical-shading-tone-mapping--3d-luts)
  - [1.5 Hashing, Counter PRNGs, Low-Discrepancy Sequences & Noise](#15-hashing-counter-prngs-low-discrepancy-sequences--noise)
  - [1.6 Analytic Easings, Splines, IK & Filters](#16-analytic-easings-splines-ik--filters)
  - [1.7 Advanced Geometry, Motion Control & Continuum Physics](#17-advanced-geometry-motion-control--continuum-physics)
  - [1.8 High-Level GPU Shader Pipelines (`@Aul2Box_Shader` Bridge)](#18-high-level-gpu-shader-pipelines-aul2box_shader-bridge)
  - [1.9 Zero-GC Performance, Memory Pools & Profiling (`B.opt`)](#19-zero-gc-performance-memory-pools--profiling-bopt)
  - [1.10 Cross-Layer Communication Bus (`B.bus`)](#110-cross-layer-communication-bus-bbus)
  - [1.11 Native Plugin Capability Probe (`B.caps` / `B.has_plugin`)](#111-native-plugin-capability-probe-bcaps--bhas_plugin)
  - [1.12 Oklch Perceptual Color Harmony & WCAG 2.1 Contrast (`B.harmony`)](#112-oklch-perceptual-color-harmony--wcag-21-contrast-bharmony)
  - [1.13 LuaJIT 2.1 UTF-8 Safe CJK String Toolkit (`B.utf8`)](#113-luajit-21-utf-8-safe-cjk-string-toolkit-butf8)
  - [1.14 Timeline & Stagger Helpers (`B.time`)](#114-timeline--stagger-helpers-btime)
  - [1.15 2D Robust Polygon Geometry (`B.poly`)](#115-2d-robust-polygon-geometry-bpoly)
  - [1.16 First-Class 2D Math (`B.vec2`, `B.mat2d`, `B.mat3`, `B.aabb2`, `B.obb2`, `B.rect`)](#116-first-class-2d-math-bvec2-bmat2d-bmat3-baabb2-bobb2-brect)
  - [1.17 2D Bezier Toolkit & John Hobby Aesthetic Spline (`B.bezier2`, `B.hobby_curve`)](#117-2d-bezier-toolkit--john-hobby-aesthetic-spline-bbezier2-bhobby_curve)
  - [1.18 Full IQ 2D SDF Library & CSG / Domain Operators (`B.sdf`)](#118-full-iq-2d-sdf-library--csg--domain-operators-bsdf)
  - [1.19 Spectral Pigment Mixing, Exact Oklch Gamut Clipping & 2D Compositing (`B.mixbox`, `B.oklch_gamut_clip`, `B.blend2d`)](#119-spectral-pigment-mixing-exact-oklch-gamut-clipping--2d-compositing-bmixbox-boklch_gamut_clip-bblend2d)
  - [1.20 2D Automatic Motion-Graphics Layout Engine (`B.layout2d`)](#120-2d-automatic-motion-graphics-layout-engine-blayout2d)
  - [1.21 2D Visibility Polygon, Truchet, Penrose Tiling & Secondary Motion (`B.geom2d_extra`)](#121-2d-visibility-polygon-truchet-penrose-tiling--secondary-motion-bgeom2d_extra)
  - [1.22 Unified 2D Native Core Wrappers (`B.phys2d`, 2D CV/IK/AI/Gen) & `@SDF_IQ2D` GPU Dispatch](#122-unified-2d-native-core-wrappers-bphys2d-2d-cvikaigen--sdf_iq2d-gpu-dispatch)
- [Section 2 — `obj.module("aul2box_core")` All 221 C++20/AVX2 Native Exports](#section-2--objmoduleaul2box_core-all-221-c20avx2-native-exports)
- [Section 3 — `@Aul2Box_Shader.anm2` All 73 Embedded HLSL 5.0 Shaders](#section-3--aul2box_shaderanm2-all-73-embedded-hlsl-50-shaders)
- [Section 4 — All 9 `.aux2` Plugin Bridges (97 Exports), `aul2box_bus.hpp` v2.0 & `D3D11StateGuard`](#section-4--all-9-aux2-plugin-bridges-97-exports-aul2box_bushpp-v20--d3d11stateguard)

---

## Section 1 — `local B = require("aul2box")` Complete LuaJIT 2.1 API

### 1.1 Loading Pattern, Version Constants & Lazy Native Bridges

Because AviUtl2 sets `package.path` relative to a subfolder script's own directory, use this safe loader compatible with both `Script\` root and 1st-level subfolders:

```lua
local function load_aul2box()
    local ok, mod = pcall(require, "aul2box")
    if ok and mod then return mod end
    if obj and type(obj.getinfo) == "function" then
        local sp = (obj.getinfo("script_path") or ""):gsub("[/\\]+$", "")
        if sp ~= "" then
            local old = package.path
            package.path = sp .. "\\?.lua;" .. sp .. "\\..\\?.lua;" .. old
            ok, mod = pcall(require, "aul2box")
            package.path = old
            if ok and mod then return mod end
        end
    end
    return nil
end
local B = load_aul2box()
```

#### Environment & Feature Constants

| Symbol | Type | Description |
|---|---|---|
| `B._VERSION` | `string` | `"1.0.0-au2"` |
| `B._NAME` | `string` | `"aul2box"` |
| `B._TARGET` | `string` | `"AviUtl2"` |
| `B._HAS_JIT` / `_HAS_FFI` / `_HAS_BIT` | `boolean` | Feature flags for LuaJIT, `ffi`, and `bit` |
| `B._HAS_TABLE_NEW` / `_HAS_TABLE_CLEAR` / `_HAS_STRING_BUFFER` | `boolean` | Feature flags for LuaJIT 2.1 `table.new`, `table.clear`, `string.buffer` |
| `B._HAS_JIT_UTIL` / `_HAS_JIT_PROFILE` | `boolean` | Feature flags for `jit.util` and `jit.profile` |
| `B.raw_type(v)` | `function` | Cached original `type` reference (immune to global shadowing, JIT-friendly) |

#### Lazy Native Module Bridges

| Signature | Return | Description |
|---|---|---|
| `B.core()` / `B.native()` | `table \| nil` | Lazily loads and caches `obj.module("aul2box_core")` (`B.native` is an alias) |
| `B.gpu_native()` | `table \| nil` | Lazily loads and caches `obj.module("GfxCore_GPU")` |
| `B.audio_native()` | `table \| nil` | Lazily loads and caches `obj.module("AudioKit_Bridge")` |
| `B.reset_core_probe()` | `nil` | Clears cached probes for `aul2box_core`, `GfxCore_GPU`, `AudioKit_Bridge`, and `B.caps`/`B.has_plugin` |
| `B.soundregister(path, layer, frame, length)` | `boolean \| nil` | Calls `AudioKit_Bridge.soundregister` to undoably insert an audio clip on the timeline |
| `B.has_core()` / `B.has_native()` | `boolean` | Returns whether `aul2box_core.mod2` is available |
| `B.has_gpu_native()` | `boolean` | Returns whether `GfxCore.aux2` (`GfxCore_GPU`) is available |
| `B.has_audio_native()` | `boolean` | Returns whether `AudioKit.aux2` (`AudioKit_Bridge`) is available |
| `B.has_shader()` | `boolean` | Returns whether the host provides `obj.pixelshader` |

---

### 1.2 NaN-Safe Scalar Math, Interpolation & Bitwise Ops

> **NaN Safety Guarantee**: Standard `math.min`/`math.max` and `<`/`>` comparisons let `NaN` slip through. `aul2box.lua` uses IEEE-754 **negated comparisons** (`not (x >= lo and x <= hi)`) throughout so `NaN`, `±Inf`, and `nil` collapse safely to finite defaults without ever poisoning C++ or HLSL.

| Signature | Return | Description |
|---|---|---|
| `B.min(a, b, ...)` / `B.min_safe(a, b, ...)` | `number` | NaN-safe minimum (2-arg fast path + vararg; ignores `NaN`) |
| `B.max(a, b, ...)` / `B.max_safe(a, b, ...)` | `number` | NaN-safe maximum |
| `B.clamp(x, lo, hi)` / `B.clamp_safe(x, lo, hi)` | `number` | NaN-safe clamp to `[lo, hi]` (returns `lo` if `x` is `NaN`) |
| `B.saturate(x)` / `B.saturate_safe(x)` | `number` | NaN-safe clamp to `[0.0, 1.0]` |
| `B.is_finite(x)` | `boolean` | `true` iff `type(x) == "number"` and neither `NaN` nor `±Inf` |
| `B.safe_num(x, default)` | `number` | Returns `x` if finite, else `default or 0.0` |
| `B.fast_div(a, b, default)` | `number` | Division guarded against zero/non-finite (`|b| <= 1e-30` returns `default or 0.0`) |
| `B.in_bounds(x, y, w, h)` | `boolean` | 0-based bounds check `0 <= x < w and 0 <= y < h` (`false` on `NaN`) |
| `B.in_bounds1(x, y, w, h)` | `boolean` | 1-based bounds check `1 <= x <= w and 1 <= y <= h` (`false` on `NaN`) |
| `B.lerp(a, b, t)` | `number` | Linear interpolation `a + (b - a) * t` |
| `B.smoothstep(edge0, edge1, x)` | `number` | Cubic Hermite smoothstep $3t^2 - 2t^3$ (zero-span guarded) |
| `B.smootherstep(edge0, edge1, x)` | `number` | Ken Perlin quintic $C^2$ smoothstep $6t^5 - 15t^4 + 10t^3$ |
| `B.cbrt(x)` | `number` | Sign-preserving real cube root (required for Oklab) |
| `B.fma_horner(x, c0, c1, ...)` | `number` | Horner polynomial evaluation (varargs or coefficient table) |
| `B.band(a, b, ...)` / `B.bor(...)` / `B.bxor(...)` / `B.bnot(a)` | `integer` | 32-bit bitwise ops (uses LuaJIT `bit.*` with pure-Lua fallback) |
| `B.lshift(a, n)` / `B.rshift(a, n)` / `B.arshift(a, n)` / `B.tobit(x)` / `B.shift(a, n)` | `integer` | Logical left/right shift, arithmetic right shift, 32-bit wrap, signed shift (`n >= 0` left, `n < 0` right) |

---

### 1.3 3D Vectors, Quaternions, Dual Quaternions & Dual Numbers (AD)

#### Zero-Allocation Scalar 3D Vector & Quaternion Functions

| Signature | Return | Description |
|---|---|---|
| `B.vec3_add(ax, ay, az, bx, by, bz)` | `x, y, z` | Vector addition |
| `B.vec3_sub(ax, ay, az, bx, by, bz)` | `x, y, z` | Vector subtraction |
| `B.vec3_scale(ax, ay, az, s)` | `x, y, z` | Scalar multiplication |
| `B.vec3_dot(ax, ay, az, bx, by, bz)` | `number` | Dot product |
| `B.vec3_cross(ax, ay, az, bx, by, bz)` | `x, y, z` | Cross product |
| `B.vec3_len_sq(ax, ay, az)` / `B.vec3_len(ax, ay, az)` | `number` | Squared length / Euclidean norm |
| `B.vec3_normalize(ax, ay, az)` | `nx, ny, nz` | Zero-safe normalization (returns `0, 0, 0` on zero vector) |
| `B.vec3_lerp(ax, ay, az, bx, by, bz, t)` | `x, y, z` | Componentwise linear interpolation |
| `B.vec3_reflect(ix, iy, iz, nx, ny, nz)` | `rx, ry, rz` | Specular reflection $I - 2(I\cdot N)N$ |
| `B.quat_identity()` | `1, 0, 0, 0` | Identity quaternion `(w, x, y, z)` |
| `B.quat_normalize(w, x, y, z)` | `w, x, y, z` | Normalization (degenerate returns `1, 0, 0, 0`) |
| `B.quat_conj(w, x, y, z)` | `w, -x, -y, -z` | Quaternion conjugate |
| `B.quat_mul(w1, x1, y1, z1, w2, x2, y2, z2)` | `w, x, y, z` | Hamilton product |
| `B.quat_from_euler_zyx(rx, ry, rz)` / `B.quat_from_euler_zyx_rad` | `w, x, y, z` | ZYX radians Euler → quaternion |
| `B.quat_from_euler_zyx_deg(rx_deg, ry_deg, rz_deg)` | `w, x, y, z` | ZYX degrees Euler → quaternion (matches AviUtl2 `rx/ry/rz`) |
| `B.quat_to_euler_zyx(w, x, y, z)` / `B.quat_to_euler_zyx_rad` | `rx, ry, rz` | Quaternion → ZYX radians Euler (gimbal-lock guarded) |
| `B.quat_to_euler_zyx_deg(w, x, y, z)` | `rx_deg, ry_deg, rz_deg` | Quaternion → ZYX degrees Euler |
| `B.quat_from_axis_angle(ax, ay, az, rad)` | `w, x, y, z` | Axis-angle → unit quaternion |
| `B.quat_rotate(w, qx, qy, qz, vx, vy, vz)` | `rx, ry, rz` | Rotates a 3D vector by quaternion |
| `B.quat_slerp(w1, x1, y1, z1, w2, x2, y2, z2, t)` | `w, x, y, z` | Shortest-path SLERP (auto-NLERP near zero angle) |
| `B.quat_shortest_arc(ax, ay, az, bx, by, bz)` | `w, x, y, z` | Shortest-arc rotation from `a` to `b` (handles 180° antiparallel) |
| `B.rodrigues_rotate(vx, vy, vz, nx, ny, nz, rad)` | `rx, ry, rz` | Rodrigues axis-angle rotation |

#### Object-Oriented Wrappers: `B.Quat`, `B.DualQuat`, `B.Dual`

- **`B.quat(w, x, y, z)` / `B.Quat`**: `Quat.from_axis_angle(ax, ay, az, rad)`, `Quat.from_euler(rx, ry, rz)`, `Quat.slerp(a, b, t)`, `*` (`__mul`), and instance methods `:norm()`, `:normalize()`, `:conj()`, `:rotate_vec(vx, vy, vz)`, `:log()`, `:exp()`.
- **`B.dual_quat(qr, qd)` / `B.DualQuat`**: `DualQuat.from_rt(qr, tx, ty, tz)`, `DualQuat.blend(dqs, weights)`, `DualQuat.sclerp(a, b, t)`, plus `:normalize()`, `:translation()`, `:transform_point(px, py, pz)`.
- **`B.dual(v, d)` / `B.Dual`** (forward-mode automatic differentiation $v + d\varepsilon, \varepsilon^2 = 0$): overloads `+`, `-`, unary `-`, `*`, `/`, `^`, plus `Dual.sin`, `Dual.cos`, `Dual.tan`, `Dual.exp`, `Dual.log`, `Dual.sqrt`, `Dual.abs`, `Dual.smoothstep`.

---

### 1.4 Color Science, Physical Shading, Tone Mapping & 3D LUTs

| Signature | Return | Description |
|---|---|---|
| `B.srgb_to_linear(r[, g, b])` | `lr[, lg, lb]` | IEC 61966-2-1 sRGB → linear light (1 scalar or 3 RGB args) |
| `B.linear_to_srgb(r[, g, b])` | `sr[, sg, sb]` | Linear light → sRGB (1 or 3 args) |
| `B.linear_rgb_to_oklab(lr, lg, lb)` / `B.oklab_to_linear_rgb(L, a, b)` | `L, a, b` / `lr, lg, lb` | Linear Rec.709 ↔ Bjorn Ottosson Oklab |
| `B.rgb_to_oklab(r, g, b)` / `B.oklab_to_rgb(L, a, b)` | `L, a, b` / `r, g, b` | sRGB `[0, 1]` ↔ Oklab |
| `B.rgb_to_oklch(r, g, b)` / `B.oklch_to_rgb(L, C, h)` | `L, C, h_rad` / `r, g, b` | sRGB `[0, 1]` ↔ polar Oklch (`h` in radians) |
| `B.oklab_lerp(r1, g1, b1, r2, g2, b2, t)` / `B.lerp_oklab(...)` | `r, g, b` | Perceptually uniform Oklab interpolation between two sRGB colors |
| `B.oklab_delta_e(r1, g1, b1, r2, g2, b2)` | `number` | Euclidean Oklab perceptual color distance $\Delta E$ |
| `B.rgb_to_jzazbz(r, g, b[, ref_nits])` / `B.jzazbz_to_rgb(Jz, az, bz[, ref_nits])` | `Jz, az, bz` / `r, g, b` | HDR perceptual space JzAzBz (`ref_nits` default `203.0`) |
| `B.ciede2000(L1, a1, b1, L2, a2, b2)` | `number` | Exact CIE $\Delta E_{00}$ color difference |
| `B.blackbody_rgb(kelvin)` | `r, g, b` | Physical blackbody radiation (1000 K – 40000 K) → `[0, 1]` RGB |
| `B.ggx_brdf(nx,ny,nz, vx,vy,vz, lx,ly,lz, rough, metallic, f0r,f0g,f0b)` | `r, g, b` | Isotropic GGX Cook-Torrance microfacet PBR BRDF |
| `B.aces_filmic(r, g, b)` | `r, g, b` | Narkowicz ACES Filmic tone mapping fit |
| `B.tonemap_agx(r, g, b[, punchy])` | `r, g, b` | AgX cinema tone mapping (`punchy=true` enables punchy contrast) |
| `B.tonemap_pbr_neutral(r, g, b)` | `r, g, b` | Official **Khronos PBR Neutral (2024-05)** linear HDR → `[0, 1]` |
| `B.hex_to_rgb(col)` / `B.rgb_to_hex(r, g, b)` | `r, g, b` `[0,1]` / `0xRRGGBB` | 24-bit hex ↔ float `[0, 1]` RGB (`hex_to_rgb` also accepts `{r,g,b}`) |
| `B.rgb_from_int(col)` / `B.rgb_to_int(r, g, b)` | `r, g, b` `[0,255]` / `0xRRGGBB` | 24-bit int color ↔ 8-bit `[0, 255]` channel bytes |
| `B.parse_cube_lut(filepath)` | `lut_tbl \| nil` | Parses Adobe `.cube` 3D LUT → `{ size = N, data = {...} }` |
| `B.make_procedural_lut(size, preset)` | `lut_tbl` | Generates procedural 3D LUT (`"teal_orange"`, `"kodak2383"`, `"cyberpunk"`, etc.) |
| `B.upload_lut3d_cache(lut, cache_name)` | `ok, N` | Packs 3D LUT into an `(N*N) × N` 2D strip in `cache:...` for GPU sampling |
| `B.apply_lut3d(target, src, lut_cache, opts)` | `boolean` | Runs GPU tetrahedral 3D LUT via `lut3d_tetra@CinematicPost@Aul2Box_Shader` |

---

### 1.5 Hashing, Counter PRNGs, Low-Discrepancy Sequences & Noise

| Signature | Return | Description |
|---|---|---|
| `B.hash_u32(x)` / `B.hash2(x, y[, seed])` / `B.hash3(x, y, z[, seed])` | `uint32` | Stateless 32-bit avalanche integer hash (Murmur3 fmix32 style) |
| `B.rand01(seed, id, frame)` | `number` `[0, 1)` | Deterministic stateless frame-safe PRNG (scrubbing-invariant) |
| `B.philox4x32(c0, c1, c2, c3, k0, k1)` | `r0, r1, r2, r3` `[0, 1)` | Counter-based Philox4×32-10 parallel PRNG |
| `B.pcg32_new(seed, seq)` / `B.pcg32_next(st)` / `B.pcg32_float(st)` | `state` / `uint32` / `[0, 1)` | Stateful PCG32 stream PRNG |
| `B.ign(x, y[, frame])` | `number` `[0, 1)` | Jimenez Interleaved Gradient Noise |
| `B.r2_seq(n)` | `u, v` `[0, 1)` | Roberts 2D golden plastic constant low-discrepancy $R_2$ sequence |
| `B.simplex2(x, y)` / `B.simplex2_grad(x, y)` | `val` / `val, dx, dy` | 2D Simplex noise and analytic gradient |
| `B.simplex3(x, y, z)` / `B.simplex3_grad(x, y, z)` | `val` / `val, dx, dy, dz` | 3D Simplex noise and analytic gradient |
| `B.simplex2s_2d(x, y[, seed])` / `B.simplex2s_3d(x, y, z[, seed])` | `val, dx, dy[, dz]` | OpenSimplex2S + analytic derivatives (delegates to AVX2 `aul2box_core` if loaded) |
| `B.curl2(x, y)` / `B.curl3(x, y, z)` | `vx, vy[, vz]` | Divergence-free 2D/3D curl field from Simplex gradients |
| `B.curl_2d(x, y[, seed])` / `B.curl_3d(x, y, z[, seed])` | `vx, vy[, vz]` | Divergence-free 2D/3D curl field from OpenSimplex2S gradients |
| `B.fbm2(x, y, oct, lac, gain)` / `B.fbm3(x, y, z, oct, lac, gain)` | `number` | 2D/3D fractional Brownian motion (fBm) |
| `B.ridged2(x, y, oct, lac, gain)` / `B.ridged3(x, y, z, oct, lac, gain)` | `number` | 2D/3D ridged multifractal noise |
| `B.domain_warp2(x, y, strength, oct, lac, gain)` | `number` | Second-order domain-warped fBm |
| `B.worley2(x, y[, jitter])` | `f1, f2` | 2D Worley cellular noise (nearest & 2nd-nearest Euclidean distances) |

---

### 1.6 Analytic Easings, Splines, IK & Filters

| Signature / Table | Return | Description |
|---|---|---|
| `B.ease(id, t, b, c, d[, s, a, p, table_mode])` | `number` | Unified easing entry: `id` by name or integer `1..41`; `table_mode`: `"detarame"` (default) or `"original"` |
| `B.motion_ease(obj, t, mode, id, slot, x1, y1, x2, y2)` | `number` | Mode `1` has 51 numbered choices. `00` holds until the end, `01` is linear and `02–50` are 49 nonlinear curves. Modes `2` and `3` use a shared slot and custom Bézier handles, respectively. |
| `B.easing` | `table` | 41 indexed easings and seven additional names. `spring` aliases `outSpring` and `poleZero` aliases `secondOrder`. |
| `B.ft_detarame` / `B.ft_original` | `table[1..41]` | 41-entry easing tables matching community `detarame` and `original` index orderings |
| `B.centripetal_catmull_rom(t, p0x..p3z[, alpha])` | `x, y, z` | Scalar 3D Centripetal Catmull-Rom (`alpha=0.5`, cusp-free) |
| `B.catmull_rom_eval(p0, p1, p2, p3, u[, alpha])` | `x, y, z` | Table-point `{x,y,z}` Catmull-Rom wrapper |
| `B.bezier3_eval(u, p0, p1, p2, p3)` / `B.bezier3_deriv(...)` | `number` | 1D cubic Bezier value and 1st derivative |
| `B.bezier3_arc_length(u, x0..z3)` / `B.bezier3_invert_arc_length(s, x0..z3[, total_len])` | `len` / `u` | 3D cubic Bezier 5-point Gauss-Legendre arc length & arc-length inversion |
| `B.arc_length_integrate(speed_fn, u0, u1)` | `number` | 5-point Gauss-Legendre integration for arbitrary speed functions |
| `B.arc_length_table(curve_fn, segments)` / `B.arc_length_eval(tbl, s_norm)` | `tbl` / `x, y, z` | Constant-arc-length lookup table builder and `s_norm ∈ [0,1]` evaluator |
| `B.one_euro_new(f_min, beta, d_cutoff, x0)` / `B.one_euro_step(st, x, dt)` | `state` / `number` | Casiez (2012) adaptive low-pass **One-Euro filter** |
| `B.fabrik_solve(joints, target[, iters, tol, pole])` | `joints_out` | 3D **FABRIK** IK chain solver (auto-flattens `{x,y,z}` tables and delegates to `aul2box_core.fabrik_solve` when available) |

---

### 1.7 Advanced Geometry, Motion Control & Continuum Physics

#### A. 3D Projective Geometric Algebra `R_{3,0,1}` Motors (`B.pga`)

8-component rigid-motion motor $M = s + e_{23}\mathbf{e}_{23} + e_{31}\mathbf{e}_{31} + e_{12}\mathbf{e}_{12} + e_{01}\mathbf{e}_{01} + e_{02}\mathbf{e}_{02} + e_{03}\mathbf{e}_{03} + e_{0123}\mathbf{e}_{0123}$, unifying 3D rotation and translation with zero gimbal lock and bi-invariant screw interpolation (ScLERP). Methods are exposed on both `B.pga` and the `B.pga.Motor` metatable (with `*` composition).

| Signature | Return | Description |
|---|---|---|
| `B.pga.new(s, e23, e31, e12, e01, e02, e03, e0123)` | `Motor` | Constructs an 8-component PGA Motor directly |
| `B.pga.identity()` | `Motor` | Identity motor `(1, 0, 0, 0, 0, 0, 0, 0)` |
| `B.pga.from_trs(tx, ty, tz, a, b, c[, d])` | `Motor` | 7 args: `(tx,ty,tz, qx,qy,qz,qw)`; 6 args: `(tx,ty,tz, rx_deg,ry_deg,rz_deg)`; 3 args: pure translation |
| `B.pga.from_axis_angle_trans(ax, ay, az, rad, tx, ty, tz)` | `Motor` | Axis-angle rotation + translation |
| `B.pga.mul(m1, m2)` / `m1 * m2` | `Motor` | Geometric product rigid transform composition |
| `B.pga.rev(m)` / `B.pga.dual(m)` | `Motor` | Reversion $\tilde{M}$ / Poincare dual $M^*$ |
| `B.pga.norm(m)` / `B.pga.normalize(m)` | `Motor` | Exact Study normalization projecting onto $M\tilde{M} = 1$ |
| `B.pga.to_quat_trans(m)` | `qw, qx, qy, qz, tx, ty, tz` | Extracts equivalent unit quaternion and translation |
| `B.pga.to_mat4(m)` | `table[1..16]` | Converts to 16-element row-major 4×4 rigid matrix |
| `B.pga.transform_point(m, px, py, pz)` | `x, y, z` | 18-FLOP fused sandwich product $X' = M X \tilde{M}$ |
| `B.pga.transform_dir(m, vx, vy, vz)` | `x, y, z` | Rotates a 3D direction vector (translation-free) |
| `B.pga.exp(w1, w2, w3, v1, v2, v3)` | `Motor` | Singularity-free analytic exponential map $\exp(B)$ (also accepts 6-key bivector table) |
| `B.pga.log(m)` | `{e23,e31,e12,e01,e02,e03}` | Singularity-free analytic logarithm $\log(M)$ (0/0-free at $\theta \to 0$ and $\theta \to \pi$) |
| `B.pga.sclerp(m0, m1, t)` | `Motor` | Bi-invariant Screw Linear Interpolation `m0 * exp(t * log(~m0 * m1))` |
| `B.pga.karcher_mean(motors, weights)` | `Motor` | Weighted Riemannian Karcher mean on $SE(3)$ |
| `B.pga.to_array(m)` / `B.pga.from_array(a)` | `table[1..8]` / `Motor` | 8-element flat array conversion (for `aul2box_core.pga_sclerp` / `pga_batch_transform`) |

#### B. Wang Double-Reflection Twist-Free Frames (`B.bishop_frame`)

| Signature | Return | Description |
|---|---|---|
| `B.rmf_double_reflection(x0,y0,z0, t0x,t0y,t0z, r0x,r0y,r0z, x1,y1,z1, t1x,t1y,t1z)` | `r1x,r1y,r1z, s1x,s1y,s1z` | Single-step Wang (2008) $O(h^4)$ Rotation-Minimizing Frame propagation |
| `B.bishop_frame(pts[, closed, init_up])` | `frames[1..N]` | Builds Bishop frames for `pts = {{x,y,z}, ...}`; `closed=true` applies **closed-loop holonomy twist closure**. Each frame has orthonormal `{ t, r, s }` |
| `B.rmf_frames(pts[, init_up])` | `frames[1..N]` | Shorthand for `B.bishop_frame(pts, false, init_up)` |

#### C. Rational NURBS & 5-Point Gauss-Legendre Arc-Length Inversion (`B.nurbs`)

| Signature | Return | Description |
|---|---|---|
| `B.nurbs.new(pts, weights, knots, degree)` | `NurbsCurve` | Constructs a rational B-spline (optional `weights`/`knots`/`degree`, auto-generates clamped uniform knots, default degree 3) |
| `B.nurbs.eval(c, u)` / `c:eval(u)` | `px, py, pz` | Cox-de Boor curve evaluation |
| `B.nurbs.deriv1(c, u)` / `c:deriv1(u)` | `px,py,pz, dx,dy,dz` | Position + analytic 1st derivative (tangent) |
| `B.nurbs.deriv2(c, u)` / `c:deriv2(u)` | `px..pz, dx..dz, ddx..ddz, kappa` | Position + 1st/2nd derivatives + analytic curvature $\kappa$ |
| `B.nurbs.build_arclen(c[, segments])` / `c:build_arclen(segments)` | `ArcLut` | Builds a 5-point Gauss-Legendre arc-length table (`lut.total` = total arc length) |
| `B.nurbs.arc_to_u(lut, s)` / `lut:arc_to_u(s)` / `lut:invert(s)` | `u` | Bisection + 10-step guarded Newton-Raphson arc-length inversion (`s ∈ [0, lut.total]`, $10^{-8} L$ accuracy) |

#### D. Euler Spiral Clothoids (`B.clothoid`)

| Signature | Return | Description |
|---|---|---|
| `B.clothoid.fresnel_cs(x)` | `C, S` | High-precision Fresnel integrals $C(x), S(x)$ |
| `B.clothoid.fit_g1(x0, y0, th0, x1, y1, th1)` | `{x0,y0,th0,k0,dk,L}` | Bertolazzi-Frego analytic $G^1$ two-point tangent clothoid fit |
| `B.clothoid.eval(seg, s)` | `x, y, th, k` | Evaluates position, heading, and curvature at arc length `s ∈ [0, seg.L]` |

#### E. AE-Grade 2×2 Matrix-Exponential Springs & Bezier Velocity (`B.spring`)

| Signature | Return | Description |
|---|---|---|
| `B.spring.step(y, v, target, dt, freq, zeta, r[, target_vel])` | `y_next, v_next` | Exact 2×2 matrix-exponential 2nd-order step — **unconditionally stable for any $dt > 0$** |
| `B.spring.unit_step(u, freq, zeta, r[, smooth_end])` | `number` | Closed-form unit step response $u \in [0, 1]$ (`smooth_end=true` adds $C^1$ endpoint closure at $u=1$) |
| `B.dynamics2_new(f, zeta, r, x0)` / `B.dynamics2_step(st, x, dt[, xd])` | `state` / `y, yd` | Streaming 2nd-order dynamics wrapper (`B.spring.pole_zero_step` aliases `B.dynamics2_step`) |
| `B.spring_eval(t, x0, v0, target, omega, zeta)` | `y, v` | Closed-form angular-frequency $\omega$ spring evaluation |
| `B.cubic_bezier_solve_x(t, x1, x2)` | `u` | Horner Newton-Raphson + bisection solver for $B_x(u) = t$ |
| `B.spring.bezier_eval_vel(t, x1, y1, x2, y2)` / `B.cubic_bezier(...)` | `y, dy_dt` | Cubic Bezier value and exact instantaneous slope $dy/dt$ |
| `B.cubic_bezier_ease(t, x1, y1, x2, y2)` | `y` | Scalar easing value `y` only |
| `B.spring.ae_influence_to_bezier(in_inf, in_spd, out_inf, out_spd, dur, dv)` | `x1, y1, x2, y2` | Lossless conversion of After Effects Keyframe Velocity (Influence % / Speed) → cubic Bezier control points |

#### F. General Geometry, Conformal Maps, SDF & Number Theory

| Signature | Return | Description |
|---|---|---|
| `B.taubin_smooth(pts[, closed, iters, lambda, mu])` | `pts_out` | Shrinkage-free Taubin $\lambda\mid\mu$ 2D/3D polyline smoothing |
| `B.conformal.mobius_from_3pts(z1, z2, z3, w1, w2, w3)` | `a, b, c, d` | Complex Mobius transform mapping `(z1,z2,z3)` → `(w1,w2,w3)` as `{re, im}` |
| `B.sdf.smin_cubic(a, b, k)` | `d, weight_a` | Cubic polynomial smooth-minimum SDF and blend factor |
| `B.sdf.bezier(px, py, ax, ay, bx, by, cx, cy)` | `dist, nx, ny` | Exact analytic 2D quadratic Bezier signed distance and unit gradient |
| `B.fibonacci_sphere(i, n[, radius])` | `x, y, z, nx, ny, nz` | `i`-th Fibonacci golden-angle uniform sphere point and normal |
| `B.solve_homography_dlt(s1x..s4y, d1x..d4y)` / `B.homography_apply(H, x, y)` | `H[1..9]` / `dx, dy` | 4-point DLT perspective homography solver and projection |
| `B.SpatialHashGrid.new(cell_size[, is_3d])` | `grid` | $O(1)$ neighborhood spatial hash grid: `:clear()`, `:insert(id, x, y[, z])`, `:query_radius(x, y, r, out_or_cb[, z])` |
| `B.morton3d(x, y, z)` | `uint32` | 30-bit 3D Morton Z-Order code (10 bits/axis `0..1023`) |
| `B.clip_polygon_halfplane(poly, ax, ay, bx, by)` | `poly_out` | Sutherland-Hodgman 2D half-plane polygon clip |
| `B.polygon_moments(poly)` | `area, cx, cy, I, signed_area` | 2D polygon area, centroid, and moment of inertia |
| `B.earcut(coords[, hole_indices, dim])` | `tris` | Mapbox Earcut 2D concave/holed triangulation (auto-delegates to native core when loaded) |
| `B.is_prime(n)` / `B.prime_nth(k)` / `B.prime_count(limit)` / `B.primes_upto(limit)` | `bool`/`int`/`table` | Deterministic Miller-Rabin primality test and Wheel-30 prime sieve |

#### G. 2D MLS-MPM 4-Material Continuum Physics (`B.mpm`) & PDE/Topology Wrappers

| Signature / Constant | Return | Description |
|---|---|---|
| `B.mpm.MAT_LIQUID` / `MAT_JELLY` / `MAT_SNOW` / `MAT_SAND` | `0 / 1 / 2 / 3` | Constitutive material enums (Liquid / Neo-Hookean Jelly / SVD Plastic Snow / Drucker-Prager Sand) |
| `B.mpm.available()` | `boolean` | Checks whether `aul2box_core.mpm_create` is ready |
| `B.mpm.create(grid_res, max_particles)` | `handle \| nil` | Creates a 2D MLS-MPM instance (`grid_res ∈ [16,256]`, `max_particles ∈ [64,200000]`) |
| `B.mpm.clear(h)` / `B.mpm.destroy(h)` | `boolean` | Clears particle state / destroys native handle |
| `B.mpm.add_rect(h, x0, y0, x1, y1, mat, r, g, b, vx, vy, spacing)` | `int` | Seeds particles in normalized `[0,1]^2` rect (*note*: saturates `r,g,b` to `[0,1]`; call `B.core().mpm_add_rect(...)` for `0..255` byte colors) |
| `B.mpm.add_image(h, data, w, h_img, mat, stride, vx, vy)` | `int` | Samples particles directly from `obj.getpixeldata` RGBA pixels |
| `B.mpm.step(h, target_frame, substeps, gx, gy, young, nu, theta_c, theta_s, friction_deg)` | `boolean` | Deterministically steps to `target_frame` (periodic snapshots allow arbitrary scrubbing) |
| `B.mpm.render(h, dst, w, h_img, radius)` | `boolean` | Soft-splat rasterizes particles into RGBA pixel buffer `dst` |
| `B.mpm.info(h)` | `table \| nil` | Returns `{ count, active_tiles, frame, grid_res }` |
| `B.geodesic_heat(mask_data, seed_x, seed_y, w, h, out_data)` | `boolean` | Crane Heat Method geodesic distance field (`aul2box_core.geodesic_heat_2d`) |
| `B.helmholtz_decompose(vx_tbl, vy_tbl, w, h)` | `result \| nil` | 2D vector field Hodge-Helmholtz orthogonal decomposition |
| `B.poisson_blend(src_data, dst_data, mask_data, w, h[, screen_alpha])` | `boolean` | Exact 2D DCT-II Screened Poisson seamless cloning |
| `B.winding_2d(px, py, poly_xy)` | `number` | Jacobson (2013) generalized 2D winding number (accepts `{{x,y},...}` or flat array) |
| `B.orient2d(ax, ay, bx, by, cx, cy)` / `B.incircle(ax,ay, bx,by, cx,cy, dx,dy)` | `number` | Shewchuk adaptive FMA exact 2D orientation & incircle predicates |
| `B.persistence_filter(data, w, h[, min_persistence])` | `boolean` | 2D 0-dimensional persistent homology topological denoising |

---

### 1.8 High-Level GPU Shader Pipelines (`@Aul2Box_Shader` Bridge)

- **`B.gpu_dispatch(op, params)`** → `ok, backend` (`"native_gpu"` / `"hlsl"` / `"unsupported_op"`): unified zero-copy GPU entry point. Uses `GfxCore::Dispatch` when `GfxCore.aux2` is loaded and `target == "object" and src == "object"`, seamlessly falling back to `@Aul2Box_Shader.anm2` HLSL otherwise. Supported `op`: `"jfa_sdf"`, `"radiance_cascades"`, `"kawase_bloom"`, `"kuwahara"`, `"fluid_step"`, `"agx_tonemap"`, `"lut3d"`.
- **35 High-Level One-Call GPU Wrappers** (`fn(target, src, opts)` or explicit auxiliary textures, returning `true` or cache name):
  - **SDF & GI**: `B.jfa_sdf`, `B.radiance_cascades_2d`, `B.sdf_bevel_neon`, `B.saber_plasma_sdf`, `B.shadow_area_cone`
  - **Bloom & PostFX**: `B.dual_kawase_bloom`, `B.jimenez_bloom`, `B.cas_sharpen`, `B.film_halation`, `B.bokeh_catseye`, `B.sapphire_glint`, `B.inertial_shake_blur`, `B.ntsc_vhs_yiq`, `B.anisotropic_kuwahara`, `B.spectral_dispersion`, `B.agx_tonemap`, `B.dither_stbn`, `B.dither_bluenoise`, `B.laplacian_blend(target, src_a, src_b, opts)`
  - **2.5D Lighting & 3D**: `B.auto_normal`, `B.relight_25d`, `B.god_rays`, `B.caustics`, `B.ssr_2d(target, src, normal_cache, opts)`, `B.gtao_25d(target, src, normal_cache, opts)`, `B.raymarch_3d(target, opts)`
  - **Noise, Warp & Fluid**: `B.noise_gen`, `B.curl_turbulence_warp`, `B.mls_deform(target, src, p_pts, q_pts, opts)`, `B.conformal_lens`, `B.conformal_mobius_droste`, `B.conformal_poincare_tile`, `B.pom_displace(target, src, height_src, opts)`, `B.page_curl(target, front_src, back_src, opts)`, `B.flow_advect(target, src, flow_src, opts)`, `B.fluid_gpu_step(opts)`, `B.gray_scott_step(target, state_a, state_b, mask, opts)`

---

### 1.9 Zero-GC Performance, Memory Pools & Profiling (`B.opt`)

`B.opt` equips Script2 authors to achieve **0 bytes/frame GC pressure, 0 Trace Aborts, and 0 unnecessary PCIe readbacks**, deeply integrated with `PerfOpt.aux2`.

#### A. Runtime Probes, JIT Tuning & VRAM Info

| Signature | Return | Description |
|---|---|---|
| `B.opt.native()` / `B.opt.reset_native_probe()` / `B.opt.has_native()` | `table \| nil` / `bool` | Lazy binding to `obj.module("PerfOpt")` |
| `B.opt.is_saving()` | `boolean` | Detects AviUtl2 export/render mode (`obj.getinfo("saving")`) |
| `B.opt.cache_gen()` | `number` | Monotonic host cache generation counter from `PerfOpt.aux2` (increments on Clear Cache) |
| `B.opt.vram_info()` | `table` | `{ available, vram_used_mb, vram_budget_mb, pool_mb, pool_kb, ram_ws_mb, ram_mb, ram_private_mb, pressure, evictions, cache_gen }` |
| `B.opt.jit_tune(profile)` | `ok, name_or_err` | Only explicit calls change shared JIT settings. Accepts `"render"`, `"balanced"`, `"throughput"`, `"loop_heavy"`, `"default"` |
| `B.opt.info()` | `table` | Complete VM & plugin capability snapshot (`vm`, `is_luajit`, `jit_on`, `jit_flags`, `jit_profile`, `has_ffi`, `has_native`, `has_core`, `has_shader`, `has_computeshader`, ...) |

#### B. Zero-GC Containers & Memory Pools

| Symbol / Methods | Description |
|---|---|
| `B.opt.table_new(narr, nrec)` / `B.opt.table_clear(t)` / `B.opt.strbuf_new(cap)` | Pre-allocated tables, in-place clear without freeing backing storage, `string.buffer` zero-copy builder |
| `B.opt.math_fast` | Full NaN-safe math/bitwise helpers plus `lut1d(name, n, fn, x_min, x_max)` (FFI `float[]` 1D LUT with `:sample(x)`), `install_nan_safe_math()` / `uninstall_nan_safe_math()` |
| `B.opt.FrameArena.new(opts)` / `B.opt.arena.new(opts)` | Per-frame arena allocator (auto-resets by `rendering_id`): `:begin_frame()`, `:reset()`, `:table(narr, nrec)`, `:f32(n)`, `:f64(n)`, `:i32(n)`, `:u32(n)`, `:stats()` |
| `B.opt.Pool` / `B.opt.pool` | Named static reuse pools: `.f32/.f64/.i32/.u32(tag, n)` (power-of-2 growth), `.table(tag, narr, nrec)`, `.clear_all()` |
| `B.opt.SoAVec3.new(cap[, dtype])` / `B.opt.soa_vec3(cap[, dtype])` | Contiguous FFI Structure-of-Arrays 3D float container (`"f32"` default / `"f64"`): `:reset()`, `:reserve(n)`, `:push(x,y,z)`, `:get(i)`, `:set(i,x,y,z)`, `:swap_remove(i)`, `:fill(x,y,z,n)` |
| `B.opt.poly_batch(max_quads[, opts])` | Zero-GC batched quad emitter for `obj.drawpoly`: `:begin(w, h[, opts])`, `:quad(x0..z3, u0..v3)`, `:sprite(cx,cy,cz, hw,hh, rot_rad, u0,v0,u1,v1)`, `:sort_back_to_front(cam_x,cam_y,cam_z)`, `:flush(alpha)` |

#### C. Caching, Shader Packing, Ping-Pong & `PerfOpt` Fast Path

| Signature | Return | Description |
|---|---|---|
| `B.opt.memo_hash(...)` | `int32` | Zero-string-allocation multi-argument FNV-1a numeric hash |
| `B.opt.memo(key, sig, compute_fn[, max_entries])` / `B.opt.lru(...)` | `val, hit` | Namespaced LRU memoization cache |
| `B.opt.memo_stats(key)` / `B.opt.memo_invalidate([key])` | `table` / `nil` | Inspects hit/eviction stats or invalidates namespace(s) |
| `B.opt.frame_cache` | `table` | `rendering_id`-scoped single-frame cache: `.get`, `.set`, `.get_or_compute`, `.clear` |
| `B.opt.shader_pack` / `B.opt.cb(n)` | `table` | Zero-allocation HLSL constant table reuse: `.cb(n)`, `.pack4(...)`, `.pack8(...)`, `.pack12(...)`, `.pack16(...)` |
| `B.opt.PingPong(buf_a, buf_b)` / `B.opt.shader_pack.pingpong(...)` | `PingPong` | Multi-pass shader ping-pong scheduler: `:begin(src)`, `:pixelshader(...)`, `:finish_into(...)`, `:finish(final_target)` |
| `B.opt.gpu_fast(op, params)` | `ok, backend[, res]` | One-call `PerfOpt::Dispatch` precompiled DXBC fast path (`"blur"`, `"glow"`, `"outline"`, `"shadow"`, `"resize"`, `"anime4k"`, `"chromakey"`, `"noise"`, `"grain"`, `"stats"`, `"histogram"`, `"bbox"`) |

#### D. Microsecond Profiling, Trace Abort X-Ray & Readback Audits

| Signature | Return | Description |
|---|---|---|
| `B.opt.now_us()` / `B.opt.set_clock(fn_us)` | `number` | High-resolution microsecond clock (`PerfOpt.qpc_us()` → `obj.getinfo("clock")`) |
| `B.opt.profile_begin(tag)` / `B.opt.profile_end(tag)` | `start_us` / `dt_us, gc_kb` | Scoped microsecond & Lua GC delta timing (auto-reported to `PerfOpt` dock) |
| `B.opt.profile(tag, fn, ...)` | `r1..r4` | Wraps and profiles a single function call |
| `B.opt.profile_report([tag])` / `B.opt.profile_reset([tag])` | `table` / `nil` | Descending EMA report (`calls`, `last_us`, `ema_us`, `p95_us`, `max_us`) |
| `B.opt.trace_audit.start([reset])` / `.stop()` / `.report()` | `ok, msg` / `table` | Live `jit.attach` LuaJIT Trace compile & Abort/NYI hotspot capture (flat aliases: `B.opt.trace_audit_start/stop/report`) |
| `B.opt.readback_audit_start()` / `_stop()` / `_report()` / `_reset()` | `table` | Tracks `obj.getpixeldata`, `obj.putpixeldata`, `getpixel`, `putpixel`, `copypixel` call counts and stall microseconds |

---

### 1.10 Cross-Layer Communication Bus (`B.bus`)

`B.bus` provides a bounded, stale-frame-evicting cross-layer communication bus backed by `_G._AUL2_BUS` (`MAX_BUS_SLOTS = 64`, `MAX_LUMA_SLOTS = 16`, `MAX_PARTICLE_ENTRIES = 256`), powering cross-layer color sharing, camera target tracking, audio MIR broadcasting, zero-copy GPU luma cache slots, bone IK, pseudo-groups, and stackable particle pipelines.

| Signature | Return | Description |
|---|---|---|
| `B.bus.raw()` | `table` | Returns or initializes the underlying `_G._AUL2_BUS` table |
| `B.bus.set_color(ch, data)` / `B.bus.get_color(ch)` | `data \| nil` | Sets/gets color or Oklab palette payload (`ch`: `1..64` integer or non-empty string key; `data == nil` deletes) |
| `B.bus.set_target(slot, x, y, z[, frame])` / `B.bus.get_target(slot)` | `table \| nil` | Sets/gets 3D camera target `{ x, y, z, frame }` (reuses existing table in place to avoid GC; also accepts a table as `x` or all-`nil` to delete; `frame` defaults to `obj.frame`) |
| `B.bus.set_audio(ch, data)` / `B.bus.get_audio(ch)` | `data \| nil` | Sets/gets cross-layer audio MIR payload (shared across `@音声バス`, `@間引と音連動`, `@変色と音`) |
| `B.bus.set_buffer(slot, meta)` / `B.bus.get_buffer(slot)` | `meta \| nil` | Sets/gets shared image buffer metadata (`1..64` or string key) |
| `B.bus.luma_cache_name(slot)` | `string` | Clamps `slot` to `1..16` and returns canonical GPU cache name `"cache:aul2_luma_<slot>"` (0 CPU readbacks) |
| `B.bus.set_luma(slot, meta)` / `B.bus.get_luma(slot)` | `meta \| nil` | Sets/gets metadata for GPU luma/mask slot `1..16` (e.g., `{ channel, w, h, frame, valid }`) |
| `B.bus.set_bone(slot, data)` / `B.bus.get_bone(slot)` | `data \| nil` | Sets/gets cross-layer 2D/3D bone chain & FABRIK joint payload |
| `B.bus.set_group(slot, data)` / `B.bus.get_group(slot)` | `data \| nil` | Sets/gets pseudo-group parent/child transform payload |
| `B.bus.particle_pipe(obj_id, frame, reset)` | `table` | Acquires or reuses stackable particle pipeline state `{ id, frame, particles, count }`; `obj_id` defaults to `obj.layer or 1`; `reset == true` or non-zero clears tables in place via `table.clear` (0 GC) and auto-prunes stale frames beyond 256 entries |

#### Active `_G._AUL2_BUS` Channels

| Channel Key | Producers → Consumers | Payload Summary |
|---|---|---|
| `audio` | `@音声バス` → `@間引と音連動`, `@変色と音` (`B.bus.set_audio`/`get_audio`) | 6-metric audio MIR payload (band levels, onset/beat & frame stamp) |
| `lights3d` | `@3D光源` → `@3D材質光`, `@3D点群`, `@画素3D展開` | Multi-light 3D slot table (`slots`: point/directional/spot pos, dir, color, intensity) |
| `buffers` | `@共有バッファ` → `@高度合成`, `@レンズボケ`, `@光学波紋`, `@画像モーフ`, `@背景差分抜`, `@色彩スコープ` (`B.bus.set_buffer`/`get_buffer`) | Cross-layer saved image buffer slot metadata (`w`, `h`, `frame`, cache ref) |
| `luma` (`luma_masks` / `lumamap`) | `@輝度マップ保存` → `@ハーフトーン抜`, `@図形マスク`, `@輝度伸縮光` (`B.bus.set_luma`/`get_luma` + `cache:aul2_luma_1..16`) | Zero-copy GPU luma/mask slot metadata (`1..16`: channel, dimensions, frame, valid flag) |
| `groups` | `@疑似グループ` ↔ `@疑似グループ`, `@個別遅延` (`B.bus.set_group`/`get_group`) | Pseudo-group parent transform & quaternion orbit state per slot |
| `bones` | `@ボーンIK` → `@ボーンIK`, `@パペット` (`B.bus.set_bone`/`get_bone`) | 2D/3D bone chain & FABRIK solved joint positions per slot |
| `cam_targets` | `@追従目標点` → `@自動追従`, `@移動軌跡線`, `@3D光源`, `@色取得`, `@3D点群` (`B.bus.set_target`/`get_target`) | 3D camera & motion follow targets `{ x, y, z, frame }` |
| `bezier` (alias `bezier_slots`) | `@ベジェ軌道` → `@ベジェ速度` | 257-entry monotonic `x → y` LUT & control curve slots for Newton-Raphson track easing |
| `trackline` | `@Trackingライン` → `@Trackingライン適用` | Sampled 2D/3D path points `pts`, base offset `ox/oy/oz`, `is3d` & `frame` per slot (`1..16`) |
| `kinematics` | `@レイヤ連動駆動` → `@レイヤ連動駆動`, `@Trackingライン適用`, `@個別遅延`, `@自動追従` | Per-slot frame history of layer position, velocity, acceleration, rotation, zoom & alpha |
| `layout_slots` | `@座標レイアウト槽` (Parent → Child) | Per-object layout coordinate snapshots (`ox/oy/oz`, `rx/ry/rz`, `zoom`, `alpha`) for layout morphing |
| `param_slots` | `@座標レイアウト槽` (Send → Receive) | Cross-layer full transform snapshot (`x..z`, `ox..oz`, `cx..cz`, `rx..rz`, `sx..sz`, `zoom`, `aspect`, `alpha`) |
| `gradients` | `@グラデ地図` ↔ `@TA空間場` | Shared multi-stop Oklab gradient tables (`stops[1..8]` with `{ r, g, b, p }`) for cross-layer morphing |
| `table_cells` | `@テーブル罫線` → `@バス追従配置` | Table cell centers, widths & heights indexed by slot (`[slot]` & `.latest`) for auto cell placement |
| `stroke_tip` | `@塗りと焦げ` → `@バス追従配置` | Live stroke head position & tangent angle `{ x, y, deg, frame }` keyed by layer/latest |
| `custom_tr` | `@編集画面UI` → user scripts | 4-channel custom trackbar HUD widget values (`a..d`, `[1..4]`, normalized `raw_a..raw_d`, `min`/`max`) |
| `ignore_mid` (plus `ignore_mid_layer`) | `@中点無視設定` → `@中点無視` | Midpoint-ignore CSV mask set, `all` flag, `ease`, `penner` ID & `frame` per slot and layer |
| `particle_hooks` | User scripts → `@粒子出力` | Custom per-particle Lua hook callbacks `_G._AUL2_BUS.particle_hooks[hook_id]` (`function(particle, ctx)`) |

---

### 1.11 Native Plugin Capability Probe (`B.caps` / `B.has_plugin`)

Eliminates boilerplate `pcall(obj.module, ...)` checks by lazily probing and caching all 10 Aul2Box native modules plus arbitrary third-party `obj.module` names. Automatically invalidates caches whenever `obj.module` changes or `B.reset_core_probe()` is called.

| Signature | Return | Description |
|---|---|---|
| `B.caps([refresh])` | `table` | Returns cached boolean map `{ core, gfx, perfopt, audio, mesh3d, smartfx, particlefx, compkit, colorio, textvec }`; `refresh == true` forces re-probing (`audio` checks `"AudioKit"` with fallback `"AudioKit_Bridge"`) |
| `B.has_plugin(name)` | `boolean` | Returns whether a native plugin is loaded; accepts short keys (`"core"`, `"gfx"`, `"audio"`, `"compkit"`, ...), canonical module names (`"aul2box_core"`, `"GfxCore_GPU"`, `"AudioKit_Bridge"`), or any third-party `obj.module` name |

---

### 1.12 Oklch Perceptual Color Harmony & WCAG 2.1 Contrast (`B.harmony`)

All color harmony generators rotate hue in perceptually uniform **Oklch** space and perform **12-step binary-search chroma gamut mapping** at constant `L` and `h` so every output stays strictly within sRGB gamut. Inputs accept `0xRRGGBB` integers, `"RRGGBB"` / `"#RRGGBB"` strings, or `{r, g, b}` tables.

| Signature | Return | Description |
|---|---|---|
| `B.harmony.complement(hex)` | `hex` (`0xRRGGBB`) | Oklch complementary color (`+180°`) |
| `B.harmony.triad(hex)` | `c0, c120, c240` | Triadic harmony (`0°`, `+120°`, `+240°`) |
| `B.harmony.analogous(hex[, deg=30])` | `c_minus, c0, c_plus` | Analogous harmony (`-deg`, `0°`, `+deg`) |
| `B.harmony.split_complement(hex[, deg=30])` | `c0, c1, c2` | Split-complementary harmony (`0°`, `180° - deg`, `180° + deg`) |
| `B.harmony.tetrad(hex)` | `c0, c90, c180, c270` | Tetradic harmony (`0°`, `+90°`, `+180°`, `+270°`) |
| `B.harmony.relative_luminance(hex)` | `number` `[0, 1]` | WCAG 2.1 Rec.709 linear relative luminance `0.2126*R + 0.7152*G + 0.0722*B` |
| `B.harmony.contrast_ratio(c1, c2)` | `number` `[1, 21]` | WCAG 2.1 contrast ratio `(Lmax + 0.05) / (Lmin + 0.05)` (AA body text >= `4.5`) |
| `B.harmony.best_text_color(bg_hex[, light_hex=0xffffff, dark_hex=0x000000])` | `best_hex, ratio` | Selects whichever foreground candidate achieves the higher contrast ratio against `bg_hex` |

---

### 1.13 LuaJIT 2.1 UTF-8 Safe CJK String Toolkit (`B.utf8`)

Supplies RFC 3629-strict UTF-8 operations missing from LuaJIT 2.1's Lua 5.1 standard library. Rejects overlong sequences and UTF-16 surrogates (`0xD800..0xDFFF`), advancing 1 byte and yielding `0xFFFD` on malformed input.

| Signature | Return | Description |
|---|---|---|
| `B.utf8.codepoint(s[, byte_pos=1])` | `cp \| nil, next_byte_pos` | Decodes the Unicode codepoint at `byte_pos` (supports negative offsets) and returns the next byte position |
| `B.utf8.len(s)` | `integer` | Counts UTF-8 characters (codepoints), not bytes |
| `B.utf8.char(...)` | `string` | Encodes 0..N Unicode codepoints to UTF-8 (skips invalid/surrogate values, reuses internal buffer) |
| `B.utf8.chars(s)` | `string[]` | Splits `s` into a pre-allocated array of single-character UTF-8 strings |
| `B.utf8.sub(s, i[, j=-1])` | `string` | Character-indexed substring slice supporting negative indices (never splits CJK/Emoji sequences) |
| `B.utf8.is_cjk(cp_or_str)` | `boolean` | Tests whether a codepoint or leading character is CJK/Kana/Fullwidth (Unified Ideographs, Ext A, Ext B–G `0x20000..0x323AF`, Hiragana, Katakana, CJK Punctuation, Compatibility, Fullwidth) |

---

### 1.14 Timeline & Stagger Helpers (`B.time`)

Stateless, NaN-safe helpers for timeline progress, staggered per-item animation, and periodic waveforms.

| Signature | Return | Description |
|---|---|---|
| `B.time.progress(frame, total[, in_f=0, out_f=total])` | `number` `[0, 1]` | Normalized progress across `[in_f, out_f]`; negative `out_f` counts back from `total` (`e = total + out_f`) |
| `B.time.stagger(t, idx, num[, overlap=0.5])` | `number` `[0, 1]` | Per-item sub-progress for 0-based `idx ∈ [0, num-1]` across global progress `t ∈ [0, 1]` with `overlap ∈ [0, 1]` |
| `B.time.loop(t[, period=1.0])` | `number` `[0, period)` | Periodic sawtooth wrap (`period <= 0` returns `0.0`) |
| `B.time.pingpong(t[, period=1.0])` | `number` `[0, period]` | Symmetric triangle wave (`0 → period → 0` with half-cycle `period`) |
| `B.time.posterize(t[, steps=1.0])` | `number` | Stepped time quantization (`math.floor(t * steps) / steps`) |

---

### 1.15 2D Robust Polygon Geometry (`B.poly`)

Exact-predicate 2D polygon boolean and offsetting toolkit powered by Shewchuk `B.orient2d` and exact winding numbers. Auto-detects three input representations: **`{{x, y}, ...}`**, **`{{x = x, y = y}, ...}`**, and **flat arrays `{x1, y1, x2, y2, ...}`** (`poly.area` also accepts multi-polygon lists `{{{x,y},...}, ...}`).

| Signature | Return | Description |
|---|---|---|
| `B.poly.area(pts)` | `number` | Signed shoelace area (`> 0` CCW, `< 0` CW; sums across multi-polygon lists) |
| `B.poly.is_ccw(pts)` | `boolean` | `true` iff `poly.area(pts) > 0.0` |
| `B.poly.clip_convex(subject, clip)` | `ring` (`{{x,y},...}`) | Sutherland-Hodgman convex clipping with degenerate/collinear vertex simplification |
| `B.poly.boolean_op(polyA, polyB, op)` | `ring[]` | Exact 2D polygon boolean operations for arbitrary simple concave polygons (`op`: `"union"`, `"intersect"`/`"intersection"`, `"diff"`/`"difference"`/`"subtract"`); splits collinear overlaps, classifies by exact winding number, traces smallest-CW-turn loops, and sorts results descending by area |
| `B.poly.offset(pts, dist[, miter_limit=2.0])` | `ring` (`{{x,y},...}`) | Signed outward (`dist > 0`) or inward (`dist < 0`) polygon offset with exact bevel clamping at `miter_limit * |dist|` and inward self-inversion collapse guard |

---

### 1.16 First-Class 2D Math (`B.vec2`, `B.mat2d`, `B.mat3`, `B.aabb2`, `B.obb2`, `B.rect`)

Zero-GC scalar-or-table 2D vector algebra, 2×3 SVG/Canvas affine matrices with an allocation-free transform stack, 3×3 homography matrices, and 2D bounding primitives.

| Namespace / Signature | Return | Description |
|---|---|---|
| `B.vec2(x, y)` / `B.vec2.add/sub/mul/div/scale` | `vec2` or `x, y` | Supports operator overloading (`+`, `-`, `*`, `/`, unary `-`, `==`, `tostring`) and zero-GC scalar pair calls |
| `B.vec2.dot`, `cross`, `len2`, `len`, `norm`, `perp`, `rot`, `angle`, `angle_between` | `number` / `x, y` | Dot/2D perp-dot cross, length, safe unit normalize, 90° CCW perpendicular, rotation, signed angle |
| `B.vec2.lerp`, `slerp`, `clamp_len`, `reflect`, `project`, `dist2`, `dist`, `min`, `max`, `abs`, `floor` | `x, y` / `number` | Linear & spherical 2D interpolation, length clamping, reflection, projection, componentwise ops |
| `B.mat2d.identity/translate/rotate/scale/skew/mul/det/invert` | `mat2d` (`{a,b,c,d,tx,ty}`) | Standard 2×3 affine matrix ops (all accept an optional reusable `out` table for 0 GC) |
| `B.mat2d.transform_pt/transform_vec/transform_poly`, `decompose`, `compose` | `x, y` / `pts` / TRS | Transforms points, direction vectors, or polygons; decomposes/composes `(tx, ty, rot, sx, sy, skew)` |
| `B.mat2d.stack()` | `Stack` | Pre-allocated hierarchical transform stack with `:depth()`, `:current()`, `:reset()`, `:push()`, `:pop()`, `:concat(m)`, `:translate(tx,ty)`, `:rotate(rad)`, `:scale(sx,sy)`, `:skew(kx,ky)`, `:transform_pt(x,y)`, `:transform_vec(x,y)` |
| `B.mat3.identity/mul/det/invert/from_mat2d/from_quad/apply_pt` | `mat3[9]` / `x, y` | 3×3 projective homography matrices, 4-point quad solver (`from_quad`), perspective projection (`apply_pt`) |
| `B.aabb2.from_pts/union/overlaps/intersect/contains_pt/pad/expand/center/size` | `aabb` / `bool` / scalars | Axis-aligned bounding box `{minx, miny, maxx, maxy}` |
| `B.obb2.new(cx,cy,hx,hy,angle)`, `corners`, `aabb`, `contains_pt`, `sat_overlap(a,b)` | `obb` / `bool` | Oriented 2D bounding box with exact Separating Axis Theorem (SAT) overlap test |
| `B.rect.from_pts/from_aabb/to_aabb/union/overlaps/intersect/contains_pt/pad/inset/expand/center/size/anchor/fit_aspect` | `rect` (`{x,y,w,h}`) | UI/layout rectangle toolkit including CSS-style `fit_aspect(container, src_w, src_h, mode)` (`"contain"` / `"cover"` / `"fill"`) |

---

### 1.17 2D Bezier Toolkit & John Hobby Aesthetic Spline (`B.bezier2`, `B.hobby_curve`)

| Signature | Return | Description |
|---|---|---|
| `B.bezier2.q_to_cubic(x0,y0, x1,y1, x2,y2)` | `8 numbers` | Exact degree elevation from quadratic to cubic Bezier |
| `B.bezier2.eval/deriv/deriv2/tangent/normal/curvature(t, x0,y0, x1,y1, x2,y2[, x3,y3])` | `x, y` / `number` | Evaluates quadratic (6 coords) or cubic (8 coords) position, 1st/2nd derivatives, unit tangent/normal & signed curvature $\kappa(t)$ |
| `B.bezier2.split(t, ...)` | `left, right` | Exact de Casteljau subdivision at `t ∈ [0,1]` |
| `B.bezier2.extrema(...)` / `tight_bbox(...)` | `ts` / `minx,miny,maxx,maxy` | Analytic $x,y$ extrema and exact tight bounding box |
| `B.bezier2.length(..., t_end)` / `arc_lut(..., n_segs)` | `number` / `lut` | GL5 arc length & constant-speed arc-length lookup table (`lut.t_at_s(s_norm)`, `lut.eval_s(s_norm)`) |
| `B.bezier2.closest_pt(px, py, ...)` | `t, cx, cy, dist` | Closest point on curve via sampled bracketing + Newton-Raphson refinement |
| `B.bezier2.intersect(c1, c2[, tol])` | `hits[]` | Curve-curve subdivision intersection solver (`{t1, t2, x, y}`) |
| `B.bezier2.flatten(..., tol)` / `offset_approx(dist, ..., tol)` | `pts` / `cubics[]` | Adaptive flatness polyline tessellation & Tiller-Hanson parallel offset approximation |
| `B.hobby_curve(pts[, closed=false, tension=1.0])` | `cubics[]` | John D. Hobby (1986) MetaPost/Illustrator aesthetic $G^2$-smooth cubic Bezier spline solver solving the tridiagonal mock-curvature system |

---

### 1.18 Full IQ 2D SDF Library & CSG / Domain Operators (`B.sdf`)

All **36** functions (**22** exact analytic 2D SDF primitives + **14** CSG, rounding, domain repetition & numerical gradient operators):

| Group | Functions (`B.sdf.*`) |
|---|---|
| **Analytic 2D Primitives (22)** | `circle(px,py,r)`, `box(px,py,bx,by)`, `rounded_box(px,py,bx,by,r_tr,r_br,r_tl,r_bl)`, `oriented_box(px,py,ax,ay,bx,by,th)`, `chamfer_box(px,py,bx,by,chamfer)`, `segment(px,py,ax,ay,bx,by)`, `capsule(px,py,ax,ay,bx,by,r)`, `triangle(px,py,x0,y0,x1,y1,x2,y2)`, `polygon(px,py,poly)`, `ngon(px,py,r,n)`, `star(px,py,r,n,m)`, `pie(px,py,half_ang,r)`, `arc(px,py,half_ang,ra,rb)`, `ring(px,py,a,b,c)`, `ellipse(px,py,a,b)`, `parabola(px,py,k)`, `horseshoe(px,py,half_ang,r,w_len,w_th)`, `cross(px,py,bx,by,r)`, `heart(px,py,scale)`, `egg(px,py,ra,rb)`, `moon(px,py,d,ra,rb)`, `bezier(px,py,ax,ay,bx,by,cx,cy)` |
| **CSG & Smooth Blend Ops (9)** | `op_union(a,b)`, `op_sub(a,b)`, `op_isect(a,b)`, `op_smin(a,b,k)`, `op_smax(a,b,k)`, `op_smin_exp(a,b,k)`, `smin_cubic(a,b,k)`, `op_chamfer_union(a,b,r)`, `op_stairs_union(a,b,r,n)` |
| **Shell, Domain & Gradient Ops (5)** | `op_onion(d,th)`, `op_round(d,r)`, `op_repeat(px,py,sx,sy[,lx,ly])`, `op_repeat_polar(px,py,n)`, `grad2d(fn,px,py[,eps])` |

---

### 1.19 Spectral Pigment Mixing, Exact Oklch Gamut Clipping & 2D Compositing (`B.mixbox`, `B.oklch_gamut_clip`, `B.blend2d`)

| Signature | Return | Description |
|---|---|---|
| `B.mixbox.rgb_to_latent(sr, sg, sb)` | `cR, cY, cB, cW, resR, resG, resB` | Decomposes sRGB color into 2-constant 7-band Kubelka-Munk RYBW pigment concentration + linear residual |
| `B.mixbox.latent_to_rgb(cR, cY, cB, cW, resR, resG, resB)` | `sr, sg, sb` | Reconstructs sRGB color from Kubelka-Munk pigment latent space |
| `B.mixbox.mix(r1,g1,b1, r2,g2,b2, t)` / `mix_hex(h1, h2, t)` / `mix_n(colors, weights)` | `r, g, b` / `hex` | Physically plausible subtractive pigment mixing (e.g., blue + yellow → vibrant green instead of muddy gray) |
| `B.oklch_gamut_clip(L, C, h[, mode="preserve_L"])` | `sr, sg, sb, L_out, C_out` | Bjorn Ottosson exact Oklch cusp-intersection sRGB gamut mapping (`mode`: `"preserve_L"`, `"adaptive"`/`"soft"`, `"project_cusp"`, `"project_05"`) |
| `B.blend2d.clear/src/dst/src_over/dst_over/src_in/dst_in/src_out/dst_out/src_atop/dst_atop/xor` | `r, g, b, a` | All 12 exact premultiplied Porter-Duff compositing operators (`B.blend2d.porter_duff(op, ...)`) |
| `B.blend2d.blend_rgb(mode, sr,sg,sb, dr,dg,db)` / `B.blend2d.composite(mode, sr,sg,sb,sa, dr,dg,db,da[, opacity=1])` | `r, g, b[, a]` | Full W3C separable/non-separable blend modes (`normal`, `multiply`, `screen`, `overlay`, `darken`, `lighten`, `color_dodge`, `color_burn`, `hard_light`, `soft_light`, `difference`, `exclusion`, `hue`, `saturation`, `color`, `luminosity`, `oklab`, `spectral`) |

---

### 1.20 2D Automatic Motion-Graphics Layout Engine (`B.layout2d`)

| Signature | Return | Description |
|---|---|---|
| `B.layout2d.flex(container, items[, opts])` | `rects[]` (`{x,y,w,h,cx,cy,...}`) | CSS Flexbox layout engine supporting `direction` (`"row"`/`"column"`), `wrap`, `justify` (`"start"`/`"center"`/`"end"`/`"space-between"`/`"space-around"`/`"space-evenly"`), `align`, `gap`, `padding`, and per-item `grow`/`shrink`/`basis`/`align_self` |
| `B.layout2d.grid(container, items[, opts])` | `rects[]` | 2D Grid layout supporting fixed pixel, `fr` fractional tracks, `cols`/`rows`, `col_gap`/`row_gap`, `padding`, and per-item `col_span`/`row_span` |
| `B.layout2d.anchor(container, items)` | `rects[]` | Responsive pin/anchor layout (`anchor_x`/`anchor_y`, `pivot_x`/`pivot_y`, `offset_x`/`offset_y`, `margin_*`) |

---

### 1.21 2D Visibility Polygon, Truchet, Penrose Tiling & Secondary Motion (`B.geom2d_extra`)

| Signature | Return | Description |
|---|---|---|
| `B.geom2d_extra.visibility_poly(ox, oy, segments[, max_radius])` | `ring` (`{{x,y},...}`) | Exact $O(N \log N)$ angular-sweep 2D visibility polygon around origin `(ox, oy)` against obstacle line segments |
| `B.geom2d_extra.truchet_multiscale(x0, y0, size, max_depth, seed, split_prob)` | `tiles[]` | Hierarchical quadtree multi-scale Truchet arc/wing tile generator |
| `B.geom2d_extra.penrose_tiling(mode, radius, subdivisions)` | `tiles[]` | Exact deflation aperiodic Penrose P2 (Kite & Dart) / P3 (Rhombus) tiling generator |
| `B.geom2d_extra.squash_stretch(vx, vy[, strength, max_scale])` | `sx, sy, angle` | Volume-preserving ($s_x \cdot s_y = 1$) velocity-aligned squash-and-stretch transform |
| `B.geom2d_extra.follow_through(vals, delay, spr, zeta, dt)` | `vals_out[]` | Spring-coupled delayed secondary-motion chain |
| `B.geom2d_extra.overshoot_ease(t[, freq, decay, amp])` | `number` | Analytical damped-sinusoid overshoot easing |
| `B.geom2d_extra.wiggle(t[, freq, amp, octaves, amp_mult, seed])` | `dx, dy` | Smooth AE-compatible multi-octave procedural 2D wiggle |
| `B.geom2d_extra.path_follow_2d(pts, t[, closed, bank_amt])` | `x, y, angle, bank` | Constant-speed polyline path follower with curvature-proportional banking |

---

### 1.22 Unified 2D Native Core Wrappers (`B.phys2d`, 2D CV/IK/AI/Gen) & `@SDF_IQ2D` GPU Dispatch

Automatically delegates to `aul2box_core.mod2` when available, with graceful pure-Lua fallbacks for portable scripts:

| Group | Signatures |
|---|---|
| **2D Vector / Vision Wrappers** | `B.svg_path_parse(d[, flat_tol])`, `B.stroke_expand_2d(pts, width[, opts])`, `B.fft2d_forward(re, im, w, h)`, `B.fft2d_inverse(re, im, w, h)`, `B.phase_corr_2d(imgA, imgB, w, h)`, `B.guided_filter_2d(src, guide, w, h, radius, eps[, subsample])`, `B.canny_edges_2d(src, dst, w, h, low_th, high_th[, sigma])`, `B.detect_features_2d(src, w, h, max_pts, quality, min_dist)`, `B.ransac_homography_2d(src_pts, dst_pts, thresh, max_iters[, seed])`, `B.inpaint_2d(src, mask, dst, w, h, radius[, method])`, `B.skeleton_2d(mask, dst, w, h[, max_iters])`, `B.seam_carve_2d(src, dst, w, h, new_w, new_h)` |
| **2D IK / Path / Crowd / Gen** | `B.ik2d_two_bone(rx,ry, tx,ty, l1,l2[, bend_dir])`, `B.ik2d_fabrik_limited(joints, target, limits, iters, tol)`, `B.path2d_astar(grid, w, h, sx,sy, gx,gy[, allow_diag])`, `B.crowd2d_orca_step(agents, dt, neighbor_dist, time_horizon)`, `B.blue_noise_2d(w, h, n_pts, seed)`, `B.wfc_2d(w, h, rules, seed[, max_attempts])` |
| **2D Rigid Physics (`B.phys2d`)** | `B.phys2d.available()`, `create(scale)`, `add_body(h, ...)`, `add_polygon(h, ...)`, `add_plane(h, ...)`, `add_joint(h, ...)`, `raycast(h, x0,y0, x1,y1)`, `step(h, target_frame, fps, substeps)`, `get_bodies(h)`, `destroy(h)` |
| **`@SDF_IQ2D` GPU Wrappers** | `B.sdf_iq2d_prim(target, opts)`, `B.sdf_iq2d_csg(target, opts)`, `B.mixbox_blend_gpu(target, src_a, src_b, opts)`, `B.guided_filter_gpu(target, src, guide, opts)`, `B.page_curl_lit(target, front, back, opts)` |

---

## Section 2 — `obj.module("aul2box_core")` All 221 C++20/AVX2 Native Exports

`Script\aul2box_core.mod2` is an official `module2.h` x64 native module linking **zero** Lua DLL symbols (`RequiredVersion() == 2003500`, identical behavior under LuaJIT 2.1 and Lua 5.1). Acquire via `local core = obj.module("aul2box_core")` or `local core = B.core()`.

### Handle Lifecycle & Memory Safety Contract

- All `*_create`, `bvh_build`, `lut3d_load_cube`, `flow_dis_compute`, `edt_exact`, `vmd_load`, etc. return a **53-bit salted generational `double` handle** (forged or freed handles trigger `set_error` safely without crashing).
- **Explicit Destruction**: call `core.destroy(h)` (or `phys2d_destroy` / `vmd_free`) when finished.
- **Automatic GC Wrapping (Recommended)**: `local guard = core.wrap_handle(h)` returns a proxy table with `__gc`, automatically freeing `h` upon garbage collection.
- **Monitoring & Purge**: `core.handle_count()` inspects live handles; `core.stats()` / `core.info()` report RAM & AVX2 status; `core.purge_cache(kind)` purges internal caches.
- **Pixel Buffer Convention**: All `data`/`dst` image arguments expect tightly packed `w * h * 4` byte `PIXEL_RGBA` userdata returned by `obj.getpixeldata("object", "rgba")`.

---

### 2.1 Runtime Diagnostics, SIMD Control & Handle Management (9)

| # | Function | Parameters | Return & Description |
|---:|---|---|---|
| 1 | `info` | `()` | `table { version, host_ver, avx2_hw, fma3_hw, avx512_hw, avx2_active, threads, ram_used, ram_budget, live_handles }` |
| 2 | `stats` | `()` | Same as `info()`, returning live memory & handle telemetry |
| 3 | `set_force_sse2` | `(force=false)` | `bool avx2_active`; forces SSE2 fallback when `true` |
| 4 | `set_ram_budget` | `(mb=512)` | `bool`; sets internal RAM cap (`64..2048 MB`) |
| 5 | `purge_cache` | `(kind=0)` | `double freed_bytes`; purges cached handles (`0` = all categories) |
| 6 | `destroy` | `(h)` | `bool`; safely destroys any `aul2box_core` generational handle |
| 7 | `is_valid` | `(h)` | `bool`; checks whether `h` is currently valid |
| 8 | `handle_count` | `()` | `int`; total live handles across all categories |
| 9 | `wrap_handle` | `(h)` | `userdata_table` (with `__gc` / `__tostring`); auto-destroys handle on GC |

---

### 2.2 3D PBR Tiled Rasterizer, Geometry Processing & BVH Raycasting (19)

| # | Function | Parameters | Return & Description |
|---:|---|---|---|
| 10 | `pbr_scene_create` | `(w=512, h=512, bg_r=0.02, bg_g=0.025, bg_b=0.035, bg_a=0.0)` | `handle`; creates 8×8 tiled depth-buffered PBR scene (`w,h ∈ [1,4096]`) |
| 11 | `pbr_set_camera` | `(h, px,py,pz, tx,ty,tz, fov_deg=45, z_near=0.1, z_far=100)` | `bool`; sets perspective camera pose, FOV, and clip planes |
| 12 | `pbr_add_light` | `(h, kind=0, x,y,z, r,g,b, radius=10, cast_shadow=true, dx,dy,dz, inner_deg=25, outer_deg=45)` | `int light_idx`; adds light (up to 16; `kind`: `0`=Dir / `1`=Point / `2`=Spot) |
| 13 | `pbr_set_ibl_sh` | `(h, coeffs27)` | `bool`; sets L2 spherical harmonics IBL (27 floats = 9 bands × RGB) |
| 14 | `pbr_bake_sh_from_env` | `(env_rgba, w, h)` | `double[27]`; bakes L2 SH coefficients from equirectangular environment map |
| 15 | `pbr_add_primitive` | `(h, kind="sphere", p0=1.0, p1=0.35, segs=24, rings=16, tx=0, ty=0, tz=0)` | `int mesh_idx`; adds procedural primitive (`"sphere"`, `"cube"`, `"torus"`, `"plane"`, ...) |
| 16 | `pbr_add_mesh` | `(h, verts_xyz, indices)` | `int mesh_idx`; uploads flat vertex & triangle index arrays |
| 17 | `pbr_load_obj` | `(h, path_or_text, is_text=false)` | `int mesh_idx`; loads Wavefront `.obj` file or inline OBJ text |
| 18 | `pbr_set_material` | `(h, mesh_idx, r,g,b, metallic=0, rough=0.4, aniso=0, clearcoat=0, sheen=0, irid=0, film_nm=400, bump=0)` | `bool`; configures anisotropic GGX / clearcoat / sheen / thin-film iridescence |
| 19 | `pbr_skin_dq` | `(verts_xyz, bone_idx, bone_wts, bone_dqs)` | `double[]`; Kavan dual-quaternion skinning (DQS) vertex deformation |
| 20 | `pbr_render` | `(h, dst_rgba, w, h_px, tonemap=0, exposure=0, punchy=0[, bg_alpha_ovr])` | `bool`; renders PBR scene into `dst_rgba` (`tonemap`: `0`=AgX / `1`=PBR Neutral / `2`=ACES / `3`=sRGB) |
| 21 | `geom_earcut` | `(pts_xy)` | `int[]`; Mapbox Earcut 2D flat-polygon triangulation |
| 22 | `geom_extrude_bevel` | `(poly_xy, depth=0.5, bevel=0.05)` | `double[] verts, int[] indices`; 2D contour → beveled 3D extrusion |
| 23 | `geom_subdivide_loop` | `(verts_xyz, indices, levels=1)` | `double[] verts, int[] indices`; Loop triangle mesh subdivision (`1..4` levels) |
| 24 | `geom_marching_squares` | `(field, w, h, iso=0.5)` | `double[] segs`; 2D scalar field iso-contour segment extraction |
| 25 | `geom_poisson_disk` | `(w=100, h=100, r=10, seed=42, max_pts=20000)` | `double[] pts_xy`; Bridson blue-noise Poisson disk sampling |
| 26 | `geom_fibonacci_sphere` | `(n=128)` | `double[] pts_xyz`; batch Fibonacci sphere points (up to 200,000) |
| 27 | `bvh_build` | `(verts_xyz, indices)` | `handle`; builds SAH bounding volume hierarchy (BVH) |
| 28 | `bvh_raycast` | `(h, ox,oy,oz, dx,dy,dz, tmax=1e6)` | `hit, t, tri_idx, u, v, nx, ny, nz`; BVH ray-triangle intersection |

---

### 2.3 AVX2 Particles, 2D MacCormack Fluid & Unified XPBD Physics (28)

| # | Function | Parameters | Return & Description |
|---:|---|---|---|
| 29 | `particle_create` | `(capacity=100000, seed=1337)` | `handle`; creates deterministic AVX2 SoA particle system |
| 30 | `particle_emit` | `(h, count=1000, shape="sphere", cx,cy,cz, radius=50, speed=20, life=5)` | `int emitted`; spawns particles (`"sphere"`, `"box"`, `"ring"`, `"point"`, ...) |
| 31 | `particle_add_field` | `(h, kind="curl", p0=0.02, p1=50, p2=1, p3=100, p4=5)` | `int field_count`; adds force field (`"curl"`, `"gravity"`, `"vortex"`, `"lorenz"`, `"aizawa"`, `"thomas"`, `"halvorsen"`, ...) |
| 32 | `particle_clear_fields` | `(h)` | `bool`; clears all attached force fields |
| 33 | `particle_set_sdf_collider` | `(h, edt_handle, restitution=0.5, friction=0.2)` | `bool`; binds an `edt_exact` 2D distance field as particle collider |
| 34 | `particle_step_frame` | `(h, target_frame, fps=60, substeps=1)` | `int cur_frame`; deterministic step to `target_frame` (periodic snapshots) |
| 35 | `particle_boids_step` | `(h, r_sep=15, r_nbr=35, dt=1/60)` | `bool`; spatial-hash Boids flocking step (separation/alignment/cohesion) |
| 36 | `particle_sph_step` | `(h, h_rad=16, rho0=1, stiff=50, dt=1/60)` | `bool`; Smoothed Particle Hydrodynamics (SPH) update |
| 37 | `particle_sort_depth` | `(h, cam_x,cam_y,cam_z, fwd_x,fwd_y,fwd_z, back_to_front=true)` | `int alive`; sorts alive particles by camera depth |
| 38 | `particle_build_ribbons` | `(h, max_ribbons=32, width=4.0)` | `double[] verts`; builds twist-free Bishop 3D ribbon strips from trail history |
| 39 | `particle_get_stats` | `(h)` | `table` (7 stats: alive count, capacity, current frame, ...) |
| 40 | `particle_state_hash` | `(h)` | `string`; 64-bit deterministic state checksum hex string |
| 41 | `particle_render_rgba` | `(h, dst_rgba, w, h_px, cam_xyz, tgt_xyz, fov=45, size_scale=1, blend=0, col_a=-1, col_b=-1)` | `bool`; soft-rasterizes particles into `dst_rgba` (`blend`: `0`=Add / `1`=Alpha) |
| 42 | `fluid_create` | `(gw=128, gh=128, visc=0.0002, vort=12, dissip=0.998)` | `handle`; creates 2D MacCormack Navier-Stokes fluid solver (`16..1024`) |
| 43 | `fluid_inject` | `(h, x, y, vx, vy, dr, dg, db, radius=8)` | `bool`; injects velocity impulse and HDR dye |
| 44 | `fluid_set_obstacle` | `(h, cx, cy, r=10)` | `bool`; adds circular solid obstacle to fluid grid |
| 45 | `fluid_step_frame` | `(h, target_frame, fps=60)` | `int cur_frame`; deterministically advances fluid grid |
| 46 | `fluid_export_rgba` | `(h, dst_rgba, w, h_px, mode=0)` | `bool`; exports field (`mode`: `0`=Dye / `1`=Velocity / `2`=Vorticity) |
| 47 | `fluid_get_stats` | `(h)` | `table stats, string hash`; grid metrics and state hash |
| 48 | `xpbd_create` | `(gx=0, gy=980, gz=0, floor_y=500, has_floor=true)` | `handle`; creates unified Extended Position Based Dynamics (XPBD) world |
| 49 | `xpbd_add_rigid` | `(h, px,py,pz, vx,vy,vz, mass=1, radius=10, restitution=0.4)` | `int rigid_id`; adds rigid sphere body |
| 50 | `xpbd_add_cloth` | `(h, nx=10, ny=10, width=200, height=200, compliance=1e-6, bend_comp=1e-3)` | `int base_idx, int vert_count`; adds rectangular cloth mesh (stretch + bending) |
| 51 | `xpbd_add_softbody` | `(h, verts_xy, tris_idx, compliance=1e-4)` | `int base_idx`; adds a 2D elastic triangle mesh |
| 52 | `xpbd_fracture_voronoi` | `(h, width=400, height=400, num_sites=24, imp_x=0, imp_y=0, force=300, seed=101)` | `int spawned`; spawns Voronoi fracture rigid shards from impact point |
| 53 | `xpbd_step_frame` | `(h, target_frame, fps=60, substeps=6)` | `int cur_frame`; deterministic physics step (`substeps ∈ [1,16]`) |
| 54 | `xpbd_get_rigid` | `(h, rigid_id)` | `double[10]`; rigid body position, quaternion orientation, and velocity |
| 55 | `xpbd_get_cloth_verts` | `(h)` | `double[]`; current 3D positions of all cloth/softbody vertices |
| 56 | `xpbd_state_hash` | `(h)` | `string`; deterministic physics state hash |

---

### 2.4 Color Science, Tone Mapping, 3D LUT & Wasserstein Transfer (20)

| # | Function | Parameters | Return & Description |
|---:|---|---|---|
| 57 | `srgb_to_linear` | `(r, g, b)` | `lr, lg, lb`; sRGB → linear light |
| 58 | `linear_to_srgb` | `(lr, lg, lb)` | `r, g, b`; linear light → sRGB |
| 59 | `rgb_to_oklab` | `(r, g, b)` | `L, a, b`; sRGB → Oklab |
| 60 | `oklab_to_rgb` | `(L, a, b)` | `r, g, b`; Oklab → sRGB |
| 61 | `rgb_to_oklch` | `(r, g, b)` | `L, C, h`; sRGB → Oklch |
| 62 | `oklch_to_rgb` | `(L, C, h)` | `r, g, b`; Oklch → sRGB |
| 63 | `rgb_to_jzazbz` | `(lr, lg, lb, ref_nits=203)` | `Jz, az, bz`; linear HDR RGB → JzAzBz |
| 64 | `jzazbz_to_rgb` | `(Jz, az, bz, ref_nits=203)` | `lr, lg, lb`; JzAzBz → linear HDR RGB |
| 65 | `ciede2000` | `(L1,a1,b1, L2,a2,b2)` | `double deltaE`; exact CIE $\Delta E_{00}$ |
| 66 | `tonemap_agx` | `(r, g, b, exposure=0, punchy=false)` | `r, g, b`; AgX tone mapping |
| 67 | `tonemap_pbr_neutral` | `(r, g, b)` | `r, g, b`; Khronos PBR Neutral tone mapping |
| 68 | `tonemap_aces` | `(r, g, b)` | `r, g, b`; ACES Filmic tone mapping |
| 69 | `tonemap_rgba_batch` | `(rgba, w, h, exposure=0, punchy=0)` | `bool`; AVX2 in-place batch AgX tone mapping |
| 70 | `lut3d_load_cube` | `(path_or_text, is_text=false)` | `handle`; loads `.cube` 3D LUT (`size ∈ [2,65]`) |
| 71 | `lut3d_create_identity` | `(size=33)` | `handle`; creates identity 3D LUT |
| 72 | `lut3d_eval` | `(h, r, g, b)` | `or, og, ob`; single-point tetrahedral LUT lookup |
| 73 | `lut3d_apply_rgba` | `(h, rgba, w, h_px, strength=1.0)` | `bool`; AVX2 batch tetrahedral 3D LUT on `rgba` |
| 74 | `lut3d_export_strip` | `(h, dst_rgba, w, h_px)` | `bool`; exports 3D LUT to `(N*N) × N` 2D GPU strip |
| 75 | `lut3d_fill_strip` | `(dst_rgba, pw, ph, N, table_rgb)` | `bool`; writes `N^3*3` float table directly into strip buffer |
| 76 | `color_transfer_wasserstein` | `(src_rgba, sw, sh, ref_rgba, rw, rh, iters=20)` | `handle`; Sliced Wasserstein optimal-transport color transfer → 3D LUT handle |

---

### 2.5 DIS Optical Flow, Mesh Deformation, Resampling, Exact EDT & Dithering (13)

| # | Function | Parameters | Return & Description |
|---:|---|---|---|
| 77 | `flow_dis_compute` | `(prev_rgba, curr_rgba, w, h, levels=4)` | `handle`; multi-scale Dense Inverse Search (DIS) 2D optical flow |
| 78 | `flow_sample` | `(h, x, y)` | `vx, vy`; bilinear flow vector lookup at `(x, y)` |
| 79 | `flow_stats` | `(h)` | `mean_u, mean_v`; global mean optical flow drift |
| 80 | `flow_warp_rgba` | `(h, src_rgba, dst_rgba, w, h_px, scale=1.0)` | `bool`; warps image by flow field |
| 81 | `mls_deform_points` | `(pts_xy, p_src_xy, q_dst_xy, mode=0, alpha=1.0)` | `double[]`; Schaefer MLS point deformation (`mode`: `0`=Rigid / `1`=Similarity / `2`=Affine) |
| 82 | `mls_warp_rgba` | `(src_rgba, dst_rgba, w, h, p_xy, q_xy, mode=0, alpha=1.0)` | `bool`; whole-image MLS puppet warp |
| 83 | `arap_create` | `(verts_xy, tris_idx, pin_indices)` | `handle`; pre-factored Cholesky 2D As-Rigid-As-Possible deformation solver |
| 84 | `arap_solve` | `(h, target_xy, iters=6)` | `double[] verts_xy`; iterative ARAP solve (`iters ∈ [1,20]`) |
| 85 | `ewa_warp_rgba` | `(src_rgba, dst_rgba, sw, sh, dw, dh, H9)` | `bool`; anisotropic Elliptical Weighted Average (EWA) homography resampling |
| 86 | `lanczos3_resize_rgba` | `(src_rgba, dst_rgba, sw, sh, dw, dh, antialias=false)` | `bool`; separable Lanczos-3 resize |
| 87 | `edt_exact` | `(src_rgba, w, h, alpha_thresh=128)` | `handle`; Felzenszwalb-Huttenlocher $O(N)$ exact Euclidean signed distance transform |
| 88 | `sdf_sample` | `(h, x, y)` | `dist, nx, ny`; samples exact signed distance and unit outward normal |
| 89 | `dither_ostromoukhov` | `(rgba, w, h, levels=2)` | `bool`; Ostromoukhov variable-coefficient error-diffusion dithering (`levels ∈ [2,64]`) |

---

### 2.6 Procedural Noise, Turbulence, Biot-Savart Vortices & PRNG (19)

| # | Function | Parameters | Return & Description |
|---:|---|---|---|
| 90 | `simplex2s_2d` | `(x, y, seed=0)` | `v, dx, dy`; 2D OpenSimplex2S + analytic gradient |
| 91 | `simplex2s_3d` | `(x, y, z, seed=0)` | `v, dx, dy, dz`; 3D OpenSimplex2S + analytic gradient |
| 92 | `simplex2s_4d` | `(x, y, z, w, seed=0)` | `v, dx, dy, dz, dw`; 4D OpenSimplex2S + analytic gradient |
| 93 | `simplex2s_2d_batch` | `(xs, ys, seed=0)` | `double[] v, dx, dy`; AVX2 batch 2D noise (up to 200,000 points) |
| 94 | `simplex2s_3d_batch` | `(xs, ys, zs, seed=0)` | `double[] v, dx, dy, dz`; AVX2 batch 3D noise |
| 95 | `curl_noise_2d` | `(x, y, seed=0[, edt_h, d0=20])` | `vx, vy`; 2D divergence-free curl noise (optional `edt_h` Bridson boundary slip) |
| 96 | `curl_noise_3d` | `(x, y, z, seed=0, freq=1.0)` | `vx, vy, vz`; 3D divergence-free curl noise |
| 97 | `curl_noise_3d_batch` | `(xs, ys, zs, seed=0, freq=1.0, amp=1.0)` | `double[] vx, vy, vz`; AVX2 batch 3D curl field |
| 98 | `perlin_worley` | `(x, y, seed=0)` | `double`; Nubis volumetric cloud Perlin-Worley composite noise |
| 99 | `worley_smin` | `(x, y, k=0.1, seed=0)` | `smin_f1, edge_d, cell_id`; smooth-min Worley & Voronoi edge distance |
| 100 | `gabor_noise` | `(x, y, freq=2, ang=0, bw=1, seed=0)` | `double`; anisotropic band-pass Gabor noise |
| 101 | `phasor_noise` | `(x, y, freq=2, ang=0, bw=1, seed=0)` | `sin_phase, phase`; anisotropic phasor stripe noise |
| 102 | `turb_swiss` | `(x, y, oct=5, lac=2, gain=0.5, warp=0.15, seed=0)` | `val, dx, dy`; Swiss erosion derivative-warped turbulence |
| 103 | `turb_jordan` | `(x, y, oct=5, lac=2, gain=0.5, damp=0.4, seed=0)` | `val, dx, dy`; Jordan ridged turbulence |
| 104 | `vortex_biot_savart` | `(x, y, z, filaments_arr)` | `vx, vy, vz`; 3D vortex-filament Biot-Savart induced velocity |
| 105 | `prng_philox` | `(c0, c1, c2, c3, k0=1, k1=2)` | `double[4]`; Philox4×32-10 4-lane `[0,1)` floats |
| 106 | `prng_pcg32` | `(seed=1)` | `double`; PCG32 `[0,1)` float |
| 107 | `ign` | `(x, y)` | `double`; Interleaved Gradient Noise |
| 108 | `r2_seq` | `(n=1)` | `u, v`; Roberts 2D $R_2$ low-discrepancy sequence |

---

### 2.7 Curves, Frames, Dynamics Filters, IK, Optimal Transport, Codes & Linear Algebra (24)

| # | Function | Parameters | Return & Description |
|---:|---|---|---|
| 109 | `cubic_bezier` | `(t, x1=0.25, y1=0.1, x2=0.25, y2=1.0)` | `y, dy_dt`; high-precision cubic Bezier & derivative |
| 110 | `spline_create` | `(pts_xyz, kind=0, T=0, C=0, B=0)` | `handle, total_len`; arc-length 3D spline (`0`=Centripetal Catmull-Rom / `1`=TCB) |
| 111 | `spline_eval_arclen` | `(h, s_norm)` | `px,py,pz, tx,ty,tz`; position and unit tangent at normalized arc length `s_norm ∈ [0,1]` |
| 112 | `rmf_bishop_frames` | `(pts_xyz, up_x=0, up_y=1, up_z=0)` | `double[]`; batch 9-float `{T, R, S}` Bishop frames per point |
| 113 | `dynamics2_create` | `(f=2, zeta=0.5, r=0, x0=0)` | `handle`; 2nd-order dynamics filter |
| 114 | `dynamics2_step` | `(h, x, dt=1/60)` | `y, yd`; advances 2nd-order dynamics |
| 115 | `one_euro_create` | `(f_min=1, beta=0.05, d_cut=1)` | `handle`; One-Euro adaptive low-pass filter |
| 116 | `one_euro_step` | `(h, x, dt=1/60)` | `y`; advances One-Euro filter |
| 117 | `fabrik_solve` | `(joints_xyz, tx,ty,tz, iters=12, tol=1e-5)` | `double[]`; FABRIK 3D IK chain solver |
| 118 | `ot_sinkhorn` | `(pts_a_xy, pts_b_xy, eps=0.05, iters=60)` | `double[] P`; entropic Sinkhorn 2D optimal transport matrix (max 256 pts/side) |
| 119 | `morph_hilbert_match` | `(pts_a_xyz, pts_b_xyz)` | `int[] perm`; fast equal-size 3D point-cloud correspondence via 3D Hilbert curve |
| 120 | `morton3d_encode` | `(x, y, z)` | `double code`; 30-bit 3D Morton code (`0..1023`/axis) |
| 121 | `hilbert3d_encode` | `(x, y, z)` | `double code`; 30-bit 3D Hilbert space-filling code |
| 122 | `quat_slerp` | `(ax,ay,az,aw, bx,by,bz,bw, t=0.5)` | `qx, qy, qz, qw`; quaternion SLERP (note `x,y,z,w` order) |
| 123 | `quat_squad` | `(q4_16doubles, t=0.5)` | `qx, qy, qz, qw`; $C^1$ spherical cubic quaternion spline (SQUAD) |
| 124 | `dual_quat_sclerp` | `(dq_a8, dq_b8, t=0.5, legacy=0)` | `double[8]`; dual-quaternion ScLERP |
| 125 | `dual_num_eval` | `(op="sin", a, da=1, b=0, db=0)` | `val, dval`; dual-number unary/binary AD operator |
| 126 | `svd3x3` | `(mat9)` | `double[9] U, double[3] S, double[9] V`; 3×3 singular value decomposition |
| 127 | `eigen_sym3x3` | `(mat9)` | `double[3] vals, double[9] vecs`; 3×3 symmetric eigendecomposition |
| 128 | `homography_dlt` | `(src_xy, dst_xy)` | `double[9] H`; DLT homography solver (4+ correspondences) |
| 129 | `kabsch_align` | `(pts_a_xyz, pts_b_xyz, allow_scale=false)` | `double[9] R, double[3] t, double scale`; Kabsch / Umeyama 3D rigid/similarity alignment |
| 130 | `kalman_create` | `(q=0.01, r=0.1)` | `handle`; 1D position-velocity linear Kalman filter |
| 131 | `kalman_update` | `(h, meas, dt=1/60)` | `x, v`; Kalman filter update |
| 132 | `savgol_filter` | `(arr, win=7, deg=2, deriv=0)` | `double[]`; Savitzky-Golay polynomial smoothing / differentiation |

---

### 2.8 Audio FFT & Music Information Retrieval MIR (4)

| # | Function | Parameters | Return & Description |
|---:|---|---|---|
| 133 | `audio_fft` | `(pcm_arr, win_kind=0, amplitude=false)` | `double[] mag, double[] phase`; real FFT (`0`=Hann / `1`=Blackman–Harris / `2`=Rectangular) |
| 134 | `audio_mir_create` | `(sample_rate=48000)` | `handle`; stateful MIR analysis context |
| 135 | `audio_cqt` | `(h, pcm_arr[, sr])` | `double[84] cqt_bins, double[12] chroma`; 84-bin 12-TET CQT + 12-pitch chromagram |
| 136 | `audio_analyze` | `(h, pcm_arr[, sr, dt=1/60])` | `table` (9 keys: 3-band energy, spectral flux, beat onset, RMS, centroid, ...) |

---

### 2.9 Font Outlines, MSDF & Procedural Layouts (5)

| # | Function | Parameters | Return & Description |
|---:|---|---|---|
| 137 | `font_outline` | `(font="Arial", codepoint=65, em=100, tol=0.35)` | `double[] pts, int[] tris, int contours`; glyph contour & triangulation |
| 138 | `font_msdf_generate` | `(font="Arial", codepoint=65, dst_rgba, w=64, h=64, px_range=4)` | `bool`; 3-channel MSDF glyph texture (max 512×512) |
| 139 | `layout_circle_pack` | `(w=500, h=500, target_n=100, r_min=5, r_max=40, seed=7)` | `double[] xyr`; non-overlapping circle packing |
| 140 | `layout_lloyd_voronoi` | `(pts_xy, w=256, h=256, iters=5)` | `double[] pts_xy`; Lloyd Voronoi centroidal relaxation |
| 141 | `layout_graph_fr` | `(pos_xy, edges_idx, w=400, h=400, iters=30)` | `double[] pos_xy`; Fruchterman-Reingold force-directed graph layout |

---

### 2.10 Glyph Extraction, 2D Rigid Physics, Morphology, VMD Camera & WIC/System I/O (24)

| # | Function | Parameters | Return & Description |
|---:|---|---|---|
| 142 | `glyph_extract` | `(text_or_cp, font="Meiryo", em=128, bold=false, italic=false, flatness=0)` | Metatable glyph object (or 5 returns: `verts, indices, w, h, contour_cnt`) |
| 143 | `earcut_triangulate` | `(pts_xy[, hole_indices])` | `int[] tris`; Mapbox Earcut triangulation with hole support |
| 144 | `phys2d_create` | `(scale=1.0)` | `handle`; 2D rigid-body physics world |
| 145 | `phys2d_add_body` | `(h, id, type=1, shape=1, x,y, sx,sy, angle_deg, vx,vy, angvel_deg, mass=1, fric=0.5, rest=0.6, gx=0, gy=9.8)` | `int body_id`; adds 2D static/dynamic rigid body (max 1024) |
| 146 | `phys2d_add_plane` | `(h, dir_str_or_nx, pos_or_ny, ...)` | `int plane_count`; adds half-space collision boundary (max 64) |
| 147 | `phys2d_step` | `(h, target_frame, fps=60, substeps=4)` | `int cur_frame`; deterministic 2D rigid step |
| 148 | `phys2d_get_bodies` | `(h)` | `double[] flat, int count`; exports all body poses and velocities |
| 149 | `phys2d_destroy` | `(h)` | `bool`; destroys 2D physics world handle |
| 150 | `pixel_sort` | `(rgba, w, h, mode=0, angle=0, lo=0.15, hi=0.85, reverse=false)` | `bool`; 8-key fast pixel sorting (Rec.709 / Oklab L / Hue / Sat / R / G / B / Oklab C) |
| 151 | `resize_into` | `(src_rgba, sw, sh, dst_rgba, dw, dh, interp=4)` | `bool`; 5-filter resize (`0`=Nearest .. `4`=Lanczos-3) |
| 152 | `morph_2d` | `(rgba, w, h, rx=1, ry=rx, op=0, shape=0)` | `bool`; 2D morphology (`0`=Dilate / `1`=Erode / `2`=Open / `3`=Close / `4`=Grad / `5`=TopHat / `6`=BlackHat) |
| 153 | `puppet_deform` | `(rgba, w, h, src_pins_xy, dst_pins_xy, density=4, mode=0, alpha=1.0)` | `bool`; grid-accelerated in-place MLS puppet deformation |
| 154 | `extrude_3d` | `(rgba, w, h, thickness=100, thresh=128, mode=0, zoom=100, eps=0.75, crease=45, cam_x=0, cam_y=0, cam_z=-1024)` | Metatable 3D contour extrusion result (or `quad_count, verts, uvs, normals, order`) |
| 155 | `vmd_load` | `(path_utf8)` | `handle, int keyframe_count`; loads MMD `.vmd` camera motion (bounds & UNC-safe) |
| 156 | `vmd_get_camera` | `(h, frame=0, scale=30.0)` | `table` (9 interpolated camera keys: position, target, rotation, FOV, ...) |
| 157 | `vmd_free` | `(h)` | `bool`; frees VMD handle |
| 158 | `dir_list` | `(dir_utf8[, ext_filter])` | `string[]`; lists local directory entries (rejects UNC paths) |
| 159 | `save_png` | `(rgba, w, h, path_utf8)` | `bool`; saves RGBA buffer as PNG via Windows WIC |
| 160 | `load_image_wic` | `(path_utf8[, dst_rgba, dw, dh])` | `ok, src_w, src_h`; queries dimensions (1 arg) or decodes into RGBA buffer |
| 161 | `prime_sieve` | `(n)` | `int[]`; all primes `<= n` (max `5,000,000`) |
| 162 | `clipboard_get` | `()` | `string`; reads UTF-8 text from Windows clipboard |
| 163 | `clipboard_set` | `(text_utf8)` | `bool`; writes UTF-8 text to Windows clipboard |
| 164 | `ccl_label` | `(rgba, w, h, thresh=128, conn=8)` | Metatable connected-component result (or `num_labels, areas, bboxes`; `conn` = `4` or `8`) |
| 165 | `kmeans_oklab` | `(rgba, w, h, K=8, max_iter=15, apply=false)` | `int[] palette_rgb, int[] counts`; Oklab K-Means++ palette extraction (quantizes in place if `apply=true`) |

---

### 2.11 2D MLS-MPM Continuum, 3D PGA, Shewchuk Predicates, Winding & PDEs (18)

| # | Function | Parameters | Return & Description |
|---:|---|---|---|
| 166 | `mpm_create` | `(grid_res=64, max_p=32768)` | `handle`; 8×8 Morton sparse-block 2D MLS-MPM (`grid_res ∈ [16,256]`, `max_p ∈ [1,200000]`) |
| 167 | `mpm_clear` | `(h)` | `bool`; clears all particles and snapshots |
| 168 | `mpm_add_rect` | `(h, x0,y0, x1,y1, mat=0, cr=255, cg=255, cb=255, vx=0, vy=0, spacing)` | `int added`; seeds `[0,1]^2` rect (`mat`: `0`=Liquid/`1`=Jelly/`2`=Snow/`3`=Sand; `cr,cg,cb ∈ [0,255]`) |
| 169 | `mpm_add_image` | `(h, rgba, w, h_px, mat=1, stride=2, vx=0, vy=0)` | `int added`; samples opaque pixels from RGBA image |
| 170 | `mpm_step` | `(h, target_frame, substeps=8, gx=0, gy=9.8, young=14000, nu=0.25, theta_c=0.025, theta_s=0.0075, fric_deg=35)` | `int cur_frame`; AVX2 MLS-MPM step with periodic snapshots (max 600-frame catch-up) |
| 171 | `mpm_render` | `(h, dst_rgba, w, h_px, radius=2.5)` | `bool`; multithreaded soft-kernel particle splatting into `dst_rgba` |
| 172 | `mpm_info` | `(h)` | `table { count, active_tiles, frame, grid_res }` |
| 173 | `svd2x2` | `(a, b, c, d)` | `double[10]`; branchless closed-form 2×2 signed SVD (`U[4], sig[2], V[4]`) |
| 174 | `pga_sclerp` | `(m0_arr8, m1_arr8, t=0.5)` | `double[8]`; 3D PGA Motor screw linear interpolation |
| 175 | `pga_batch_transform` | `(m_arr8, pts_xyz)` | `double[]`; AVX2 batch PGA sandwich-product point transform (max 1,000,000 pts) |
| 176 | `orient2d` | `(ax,ay, bx,by, cx,cy)` | `double`; Shewchuk adaptive FMA exact 2D orientation (`>0` CCW, `<0` CW, `0` collinear) |
| 177 | `incircle` | `(ax,ay, bx,by, cx,cy, dx,dy)` | `double`; Shewchuk adaptive FMA exact 2D incircle (`>0` inside) |
| 178 | `winding_2d` | `(px, py, poly_xy, closed=true)` | `double`; Jacobson (2013) 2D generalized winding number (`0.5` on boundary) |
| 179 | `winding_3d` | `(px, py, pz, verts_xyz, tris_idx)` | `double`; Van Oosterom-Strackee 3D solid-angle generalized winding number |
| 180 | `persistence_filter_2d` | `(rgba, w, h, min_pers=0.1)` | `table` (2 keys: kept/pruned extrema); 0-D persistent homology denoising |
| 181 | `geodesic_heat_2d` | `(mask_rgba, sx, sy, w, h, out_buf, out_raw_float=false)` | `double max_dist`; Crane Heat Method obstacle-aware 2D geodesic distance |
| 182 | `helmholtz_decompose_2d` | `(vx_arr, vy_arr, w, h)` | Metatable decomposition (or 4 arrays: `div_free_x, div_free_y, curl_free_x, curl_free_y`) |
| 183 | `poisson_blend_2d` | `(src_rgba, dst_rgba, mask_rgba, w, h, screen_alpha=0.002)` | `bool`; exact 2D DCT-II Screened Poisson seamless blending (writes into `dst_rgba`) |

---

### 2.12 2D Vector Geometry, Offset, SVG & CDT Triangulation (10)

| # | Function | Parameters | Return & Description |
|---:|---|---|---|
| 184 | `poly2d_boolean` | `(subj_contours, clip_contours, op=0, fill_rule=1[, subj_sizes, clip_sizes])` | Contour list (`op`: `0`=Union/`1`=Intersect/`2`=Diff/`3`=XOR; `fill_rule`: `0`=EvenOdd/`1`=NonZero/`2`=Positive/`3`=Negative) |
| 185 | `poly2d_offset` | `(contours, delta, join="miter"\|0..2, miter_limit=2.0, arc_tol=0.25[, sizes])` | Contour list; exact signed 2D polygon offset (`"miter"`/`0`, `"round"`/`1`, `"bevel"`/`2`) |
| 186 | `poly2d_simplify_rdp` | `(pts_xy, eps=1.0, closed=false)` | `double[]`; Ramer-Douglas-Peucker simplification (diameter-pair split when `closed=true`) |
| 187 | `poly2d_convex_hull` | `(pts_xy)` | `double[]`; Andrew monotone chain exact CCW convex hull (Shewchuk `orient2d`) |
| 188 | `poly2d_clipped_voronoi` | `(sites_xy, bounds_xy4, lloyd_iters=0)` | Contour list; exact half-plane clipped Voronoi cells with optional Lloyd relaxation (`0..64` iters) |
| 189 | `poly2d_straight_skeleton_inset` | `(contours, dist=1.0)` | Contour list; roof/straight-skeleton inward polygon inset |
| 190 | `svg_path_parse` | `(d_str, flat_tol=0.5)` | Metatable subpath list (or `flat_pts, contour_sizes`); parses full SVG `M/L/H/V/C/S/Q/T/A/Z` path data |
| 191 | `stroke_expand_2d` | `(pts_xy, width_or_arr, closed=false, cap=0, join=1, miter_limit=4.0)` | Contour list; uniform or per-vertex variable-width polyline stroke expansion (`cap`: Butt/Round/Square) |
| 192 | `shape_morph_match_2d` | `(poly_a_xy, poly_b_xy, sample_n=64)` | Metatable `{a, b, shift, cost}` (or 4 values); arc-length resampled optimal cyclic alignment for twist-free shape morphing |
| 193 | `cdt_triangulate_2d` | `(outer_xy, holes, steiner_xy)` | `int[] indices, double[] verts_xy`; Constrained Delaunay Triangulation with holes and Steiner points |

---

### 2.13 2D Vision, Frequency Domain & Image Processing (10)

| # | Function | Parameters | Return & Description |
|---:|---|---|---|
| 194 | `fft2d_forward` | `(re_arr, im_arr, w, h)` | `double[] out_re, double[] out_im`; radix-2/Bluestein 2D forward FFT |
| 195 | `fft2d_inverse` | `(re_arr, im_arr, w, h)` | `double[] out_re, double[] out_im`; normalized 2D inverse FFT |
| 196 | `phase_corr_2d` | `(imgA_rgba_or_luma, imgB_rgba_or_luma, w, h)` | `table { dx, dy, response }`; FFT sub-pixel phase correlation translation registration (`4..4096`) |
| 197 | `guided_filter_2d` | `(src_rgba, guide_rgba, w, h, radius=4, eps=0.01[, dst_rgba])` | `bool`; $O(N)$ He-Sun-Tang edge-preserving guided filter (`radius ∈ [1,256]`) |
| 198 | `canny_edges_2d` | `(src_rgba, w, h, lo_th=0.08, hi_th=0.20[, dst_rgba])` | `int edge_count`; Gaussian + Scharr + sub-pixel NMS + hysteresis Canny edge detector |
| 199 | `detect_features_2d` | `(src_rgba, w, h, max_pts=200, thresh=0.01, min_dist=3.0)` | Metatable feature list (or `flat_xys, count`); Shi-Tomasi minimum-eigenvalue corner detector |
| 200 | `ransac_homography_2d` | `(src_xy, dst_xy, reproj_th=3.0, max_iters=1000, affine_only=false)` | Metatable `{H, inliers, inlier_mask, ok}` (or `H[9], inliers, ok`); adaptive RANSAC DLT homography / affine estimator |
| 201 | `inpaint_2d` | `(pix_rgba, mask_rgba, w, h, radius=5)` | `bool ok, int inpainted_px`; Telea Fast Marching Method (FMM) boundary-guided inpainting |
| 202 | `skeleton_2d` | `(pix_rgba, w, h, thresh=128)` | Metatable `{mask, branches, ...}` (or `mask, flat_branches, branch_sizes`); Zhang-Suen topological thinning + branch extraction |
| 203 | `seam_carve_2d` | `(pix_rgba, w, h, new_w, new_h[, dst_rgba])` | `bool ok, int out_w, int out_h`; forward-energy dynamic-programming content-aware retargeting |

---

### 2.14 2D Physics Joints, Kinematics, Pathfinding, Crowd & Procedural Generation (8)

| # | Function | Parameters | Return & Description |
|---:|---|---|---|
| 204 | `phys2d_add_joint` | `(h, body_a_id, body_b_id, jtype="distance"\|0..4, ax, ay, bx, by, ...)` | `int joint_id`; adds constraint joint (`"distance"`/`0`, `"spring"`/`1`, `"revolute"`/`2`, `"weld"`/`3`, `"rope"`/`4`; up to 1024 joints) |
| 205 | `phys2d_raycast` | `(h, ox, oy, dx, dy, max_dist=1e6)` | Metatable `{hit, t, hx, hy, nx, ny, body_id}` (or 7 values); exact 2D raycast against circles, capsules & convex polygons |
| 206 | `ik2d_two_bone` | `(ax,ay, tx,ty, l1,l2, bend=+1)` | `table { jx, jy, ex, ey, ang1, ang2 }`; analytical Law-of-Cosines 2-bone IK solver |
| 207 | `ik2d_fabrik_limited` | `(joints_xy, tx,ty, min_angles, max_angles, iters=16)` | `double[] joints_xy`; hinge-angle-constrained 2D FABRIK multi-joint IK solver |
| 208 | `path2d_astar` | `(grid_ints, gw, gh, sx,sy, gx,gy, allow_diag=true)` | `double[] path_xy`; binary-heap A* grid pathfinding (`gw,gh <= 2048`, octile/Manhattan heuristic) |
| 209 | `crowd2d_orca_step` | `(agents_arr, dt=1/60, radius=10, max_speed=100, tau=2.0)` | `double[] new_vels_xy`; multithreaded ORCA (Optimal Reciprocal Collision Avoidance) half-plane LP velocity step |
| 210 | `blue_noise_2d` | `(size=32, seed=0)` | `double[size*size]`; Ulichney Void-and-Cluster toroidal 2D blue-noise threshold map (`size ∈ [4,128]`) |
| 211 | `wfc_2d` | `(gw=16, gh=16, preset="pipes"\|0..4, seed=0)` | `int[gw*gh]`; Shannon-entropy Wave Function Collapse tile solver (`"pipes"`/`"circuit"`/`"maze"`/`"dungeon"`/`"island"`) |
| 212 | `palette_quantize` | `(rgba,w,h,count,median,apply,fixed,refine)` | `rgb24[]` |
| 213 | `classic_filter` | `(rgba,w,h,op,...,compat)` | `bool`, `op=0..10` |
| 214 | `vm_bezier_lut` | `(x1,y1,x2,y2,n)` | `y[1..n]` · `B.motion("bezier_lut",...)` |
| 215 | `vm_nurbs_arclen` | `(xyzw,degree,n)` | `s[1..n]` · `B.api.curve("nurbs_arclen",...)` |
| 216 | `proximity_links` | `(xyz,radius,limit)` | `{i,j,weight,...}` · `B.particle("links",...)` |
| 217 | `vm_particle_flight` | `(count,seed,w,h,depth,travel,path,columns,sx,sy)` | `B.particle("flight",...)` |
| 218 | `vm_motion_batch` | `(cols,rows,order,seed,progress,delay,mode,id,x1,y1,x2,y2)` | `B.motion("batch",...)` → `number[]` / `false` |
| 219 | `vm_boids_step` | `(px,py,pz,vx,vy,vz,steps,dt,radius,separation,alignment,cohesion,speed,hw,hh,hd)` | `B.particle("boids_batch",...)` 6 equal arrays of 1–2000 values each, 1–90 steps. Returns flat X/Y/Z/VX/VY/VZ planes or `false` to retry in Lua. |
| 220 | `vm_particle_integrate` | `(emitter[16],forces[7/9],jitter[4],collider?[14],attractor?,path?)` | `B.particle("integrate",...)` Batch of 1–3000 candidates. Each returns 18 values, or 22 with the collision array. Age −1 denotes an inactive candidate. Optional force entries 8 and 9 specify curl strength (0–1200, enabled above 0.1) and frequency (0.0005–0.1) together. Requires deferred output, seed ≤ 2147483647 and native curl support. Retry in Lua on `false`. |

The emitter uses a private VM for batches of at least 32 candidates. It preserves the ParticleFX GPU path. Stateful modifiers, trails and curl fields use the previous simulation path. Angles are radians and times are seconds. Set `rate=0` for one burst. Set `standaloneCount=0` for deferred output.

```lua
emitter = {firstId, count, seed, burst, time, rate, life, stagger, shape, radius,
           direction, spread, speed, width, height, standaloneCount}
forces  = {accel, gravity, windX, windY, windZ, drag, swirl}
jitter  = {speedJitter, lifeJitter, gravityJitter, windJitter}  -- [0, 1]
packed  = B.particle("integrate", emitter, forces, jitter)
-- [age, life, u1..u6, j0..j3, x, y, z, vx, vy, vz] x count
```

For deferred output you can append a fourth array. Set unused widths and radii to zero. Sphere types 0–3 select exterior, interior, upper and lower hemisphere. Each result then has 22 fields. The last four give the position and age at first impact, with age −1 for no impact.

```lua
collider = {floorOn, floorY, wallWidth, boxHeight, boxDepth, sphereRadius, sphereType,
            restitution, friction, scatter, centerX, centerY, centerZ, dynamicRadius}
packed = B.particle("integrate", emitter, forces, jitter, collider)
-- [age, life, u1..u6, j0..j3, x, y, z, vx, vy, vz, hitX, hitY, hitZ, hitAge] x count
```

To add an attractor or a source path, skip earlier optional arrays with `{}`. Append XYZ triples for up to 6 attractor points and up to 16 path points. Tours 0–3 use the fixed target, nearest target, particle ID or particle age. Shapes 0–5 are grid, sphere, ring, line, spiral and heart. A polyline of two or more points overrides the shape. Without a collider each result still has 18 values.

```lua
attractor = {strength, radius, targetX, targetY, targetZ, captureRadius, tour,
             killOnArrival, stopOnArrival, ax1, ay1, az1, ax2, ay2, az2}
path = {shape, radius, columns, rows, layers, offsetX, offsetY, hollow, polar,
        dualCone, elevation, verticalSpread, x1, y1, z1, x2, y2, z2}
packed = B.particle("integrate", emitter, forces, jitter, {}, attractor, path)
```

The flight function returns flat point records. With zero columns each record holds X, Y, Z, U, V and hue. A positive column count selects grid motion and returns only X, Y and Z. Paths 0, 1 and 2 select bounce, wrap and fly-through.

---

## Section 3 — `@Aul2Box_Shader.anm2` All 73 Embedded HLSL 5.0 Shaders

`Script/@Aul2Box_Shader.anm2` contains **12 `--hidemenu` sections and 74 HLSL 5.0 shaders** (part of **356** total embedded HLSL 5.0 shaders across all 42 Script2 files: **342** `ps_5_0` + **14** `cs_5_0`) compiled cleanly under `fxc.exe /WX /Ges /O3`, operating in AviUtl2's native FP16 premultiplied-alpha pipeline with IEEE-754 finiteness guards.

**Cross-Script Invocation Syntax**:
```lua
obj.pixelshader(
    "entry@Section@Aul2Box_Shader",   -- Full qualified name listed below
    dst_target,                      -- "object" | "tempbuffer" | "cache:xxx" | "framebuffer"
    resources,                       -- Single string or { t0, t1, ... } (nil if no textures)
    constants,                       -- Lua float array; 1-based index k+1 maps to cbuffer [k]
    blend,                           -- "copy" | "draw" | "add" | "mask"
    sampler                          -- Required when s0 is declared: "clamp" | "clip" | "loop" | "mirror" | "dot"
)
```

> **Index Mapping**: HLSL `cbuffer constant0 : register(b0)` 0-based float offset `[k]` maps to Lua `constants[k + 1]` (1-based).

---

### 3.1 `@SDF_JFA` (3 — Jump Flooding Exact 2D Euclidean Distance Field)

| # | Qualified Shader Name | Textures (`t*`) / Sampler (`s*`) | `cbuffer constant0` Per-Float Layout (`[0..N-1]`) |
|---:|---|---|---|
| 1 | `jfa_seed@SDF_JFA@Aul2Box_Shader` | `t0`: `src` / no `s0` | `[0] width`, `[1] height`, `[2] alphaThresh`, `[3] pad0` |
| 2 | `jfa_step@SDF_JFA@Aul2Box_Shader` | `t0`: `prevJfa` / no `s0` | `[0] width`, `[1] height`, `[2] stepPx`, `[3] pad0` |
| 3 | `jfa_sdf@SDF_JFA@Aul2Box_Shader` | `t0`: `jfaTex`, `t1`: `origTex` / no `s0` | `[0] width`, `[1] height`, `[2] mode`, `[3] outlineW`, `[4] glowRadius`, `[5] glowIntensity`, `[6] bevelRadius`, `[7] contourFreq`, `[8] outR`, `[9] outG`, `[10] outB`, `[11] glowR`, `[12] glowG`, `[13] glowB`, `[14] outerOnly`, `[15] pad0` |

### 3.2 `@RadianceCascades` (3 — Sannikov 2024 2D Radiance Cascades GI)

| # | Qualified Shader Name | Textures (`t*`) / Sampler (`s*`) | `cbuffer constant0` Per-Float Layout (`[0..N-1]`) |
|---:|---|---|---|
| 4 | `rc_prepare@RadianceCascades@Aul2Box_Shader` | `t0`: `src` / no `s0` | `[0] emissiveThresh`, `[1] emissiveBoost`, `[2] occluderThresh`, `[3] saturation`, `[4] tintR`, `[5] tintG`, `[6] tintB`, `[7] srgbInput` |
| 5 | `rc_cascade@RadianceCascades@Aul2Box_Shader` | `t0`: `sceneRad`, `t1`: `sceneSDF`, `t2`: `upperCasc` / `s0`: `smp` | `[0] width`, `[1] height`, `[2] cascadeIdx`, `[3] numCascades`, `[4] baseSpacing`, `[5] baseInterval`, `[6] maxSteps`, `[7] useSDF`, `[8] skyR`, `[9] skyG`, `[10] skyB`, `[11] rayBias` |
| 6 | `rc_resolve@RadianceCascades@Aul2Box_Shader` | `t0`: `cascade0`, `t1`: `origSrc` / no `s0` | `[0] width`, `[1] height`, `[2] baseSpacing`, `[3] giStrength`, `[4] exposure`, `[5] compositeMode`, `[6] useAgX`, `[7] srgbOutput`, `[8] ambientR`, `[9] ambientG`, `[10] ambientB`, `[11] pad0` |

### 3.3 `@LightingPBR` (6 — 2.5D PBR Relight, Auto-Normal, God Rays, Caustics, SSR & GTAO)

| # | Qualified Shader Name | Textures (`t*`) / Sampler (`s*`) | `cbuffer constant0` Per-Float Layout (`[0..N-1]`) |
|---:|---|---|---|
| 7 | `relight_pbr@LightingPBR@Aul2Box_Shader` | `t0`: `albedoTex`, `t1`: `normalTex` / no `s0` | `[0] width`, `[1] height`, `[2] lightX`, `[3] lightY`, `[4] lightZ`, `[5] lightR`, `[6] lightG`, `[7] lightB`, `[8] lightIntensity`, `[9] lightType`, `[10] metallic`, `[11] roughness`, `[12] anisotropy`, `[13] anisoAngle`, `[14] clearcoat`, `[15] clearcoatRough`, `[16] sheen`, `[17] sheenRough`, `[18] iridWeight`, `[19] iridThicknessNm`, `[20] iridIOR`, `[21] envStrength`, `[22] skyR`, `[23] skyG`, `[24] skyB`, `[25] groundR`, `[26] groundG`, `[27] groundB`, `[28] rimStrength`, `[29] exposure`, `[30] useAgX`, `[31] srgbIO` |
| 8 | `auto_normal@LightingPBR@Aul2Box_Shader` | `t0`: `src`, `t1`: `sdfTex` / no `s0` | `[0] width`, `[1] height`, `[2] strength`, `[3] bevelWidth`, `[4] bevelHeight`, `[5] useSDF`, `[6] heightMode`, `[7] radiusPx` |
| 9 | `god_rays@LightingPBR@Aul2Box_Shader` | `t0`: `src` / `s0`: `smp` | `[0] width`, `[1] height`, `[2] lightU`, `[3] lightV`, `[4] density`, `[5] weight`, `[6] decay`, `[7] exposure`, `[8] numSamples`, `[9] hgG`, `[10] tintR`, `[11] tintG`, `[12] tintB`, `[13] thresh`, `[14] blendMode`, `[15] frameSeed` |
| 10 | `caustics@LightingPBR@Aul2Box_Shader` | `t0`: `src` / no `s0` | `[0] width`, `[1] height`, `[2] time`, `[3] scale`, `[4] depth`, `[5] intensity`, `[6] dispersion`, `[7] speed`, `[8] octaves`, `[9] blendMode`, `[10] colR`, `[11] colG`, `[12] colB`, `[13] pad0` |
| 11 | `ssr_2d@LightingPBR@Aul2Box_Shader` | `t0`: `colorTex`, `t1`: `normalTex` / `s0`: `smp` | `[0] width`, `[1] height`, `[2] maxDistPx`, `[3] steps`, `[4] thickness`, `[5] roughness`, `[6] fresnelF0`, `[7] strength`, `[8] heightScale`, `[9] planeMode`, `[10] planeY`, `[11] pad0` |
| 12 | `gtao_25d@LightingPBR@Aul2Box_Shader` | `t0`: `colorTex`, `t1`: `normalTex` / `s0`: `smp` | `[0] width`, `[1] height`, `[2] radiusPx`, `[3] slices`, `[4] stepsPerSlice`, `[5] heightScale`, `[6] power`, `[7] multiBounce`, `[8] outputMode`, `[9] frameSeed`, `[10] pad0`, `[11] pad1` |

### 3.4 `@NoiseTurbulence` (5 — OpenSimplex2S, Bridson Curl, Worley, Gabor/Phasor & Blue Noise Dither)

| # | Qualified Shader Name | Textures (`t*`) / Sampler (`s*`) | `cbuffer constant0` Per-Float Layout (`[0..N-1]`) |
|---:|---|---|---|
| 13 | `curl_warp@NoiseTurbulence@Aul2Box_Shader` | `t0`: `src`, `t1`: `sdfTex` / `s0`: `smp` | `[0] width`, `[1] height`, `[2] scale`, `[3] time`, `[4] seed`, `[5] strengthPx`, `[6] octaves`, `[7] warpLevels`, `[8] useSDF`, `[9] sdfRampPx`, `[10] advectSteps`, `[11] outputMode` |
| 14 | `perlin_worley@NoiseTurbulence@Aul2Box_Shader` | `t0`: `src` / no `s0` | `[0] width`, `[1] height`, `[2] scale`, `[3] time`, `[4] seed`, `[5] mode`, `[6] octaves`, `[7] jitter`, `[8] smoothK`, `[9] edgeWidth`, `[10] blendAmt`, `[11] pad0`, `[12] col1R`, `[13] col1G`, `[14] col1B`, `[15] col2R`, `[16] col2G`, `[17] col2B` |
| 15 | `gabor_phasor@NoiseTurbulence@Aul2Box_Shader` | `t0`: `src` / no `s0` | `[0] width`, `[1] height`, `[2] scale`, `[3] freq`, `[4] angleRad`, `[5] bandwidth`, `[6] time`, `[7] seed`, `[8] mode`, `[9] profile`, `[10] contrast`, `[11] blendAmt`, `[12] col1R`, `[13] col1G`, `[14] col1B`, `[15] col2R`, `[16] col2G`, `[17] col2B`, `[18] pad0`, `[19] pad1` |
| 16 | `simplex2s_fbm@NoiseTurbulence@Aul2Box_Shader` | `t0`: `src` / no `s0` | `[0] width`, `[1] height`, `[2] scale`, `[3] time`, `[4] seed`, `[5] octaves`, `[6] lacunarity`, `[7] gain`, `[8] warpStrength`, `[9] mode`, `[10] blendAmt`, `[11] contrast`, `[12] col1R`, `[13] col1G`, `[14] col1B`, `[15] col2R`, `[16] col2G`, `[17] col2B`, `[18] pad0`, `[19] pad1` |
| 17 | `dither_bluenoise@NoiseTurbulence@Aul2Box_Shader` | `t0`: `src` / no `s0` | `[0] width`, `[1] height`, `[2] bits`, `[3] mode`, `[4] strength`, `[5] frameIdx`, `[6] monochrome`, `[7] pad0` |

### 3.5 `@DeformWarp` (5 — MLS Rigid, Conformal/EWA Lens, POM, Page Curl & Flow Advect)

| # | Qualified Shader Name | Textures (`t*`) / Sampler (`s*`) | `cbuffer constant0` Per-Float Layout (`[0..N-1]`) |
|---:|---|---|---|
| 18 | `mls_rigid@DeformWarp@Aul2Box_Shader` | `t0`: `src` / `s0`: `smp` | `[0] width`, `[1] height`, `[2] numPins`, `[3] mode`, `[4] alphaPow`, `[5] filterMode`, `[6] pad0`, `[7] pad1`, `[8..23] p0x,p0y .. p7x,p7y` (8 source pins), `[24..39] q0x,q0y .. q7x,q7y` (8 target pins) |
| 19 | `conformal_lens@DeformWarp@Aul2Box_Shader` | `t0`: `src` / `s0`: `smp` | `[0] width`, `[1] height`, `[2] mode`, `[3] p0`, `[4] p1`, `[5] p2`, `[6] p3`, `[7] p4`, `[8] p5`, `[9] centerU`, `[10] centerV`, `[11] zoom`, `[12] filterMode`, `[13] pad0`, `[14] pad1`, `[15] pad2` |
| 20 | `pom_displace@DeformWarp@Aul2Box_Shader` | `t0`: `albedoTex`, `t1`: `heightTex` / `s0`: `smp` | `[0] width`, `[1] height`, `[2] viewX`, `[3] viewY`, `[4] heightScale`, `[5] steps`, `[6] shadowEnable`, `[7] lightX`, `[8] lightY`, `[9] lightZ`, `[10] shadowStrength`, `[11] useLumaHeight` |
| 21 | `page_curl@DeformWarp@Aul2Box_Shader` | `t0`: `frontTex`, `t1`: `backTex` / `s0`: `smp` | `[0] width`, `[1] height`, `[2] progress`, `[3] angleRad`, `[4] radiusPx`, `[5] backTint`, `[6] shadowStr`, `[7] specStr`, `[8] useBackTex`, `[9] pad0`, `[10] pad1`, `[11] pad2` |
| 22 | `flow_advect@DeformWarp@Aul2Box_Shader` | `t0`: `src`, `t1`: `flowTex` / `s0`: `smp` | `[0] width`, `[1] height`, `[2] mode`, `[3] strength`, `[4] steps`, `[5] centerU`, `[6] centerV`, `[7] brushRadius`, `[8] brushAngle`, `[9] shutterBlur`, `[10] useFlowTex`, `[11] frameSeed` |

### 3.6 `@CinematicPost` (7 — Dual-Kawase Bloom, Anisotropic Kuwahara, 7-Band CA, AgX/Oklab & 3D LUT)

| # | Qualified Shader Name | Textures (`t*`) / Sampler (`s*`) | `cbuffer constant0` Per-Float Layout (`[0..N-1]`) |
|---:|---|---|---|
| 23 | `kawase_down@CinematicPost@Aul2Box_Shader` | `t0`: `src` / `s0`: `smp` | `[0] invW`, `[1] invH`, `[2] offset`, `[3] isPrefilter`, `[4] threshold`, `[5] softKnee`, `[6] clampMax`, `[7] pad0` |
| 24 | `kuwahara_aniso@CinematicPost@Aul2Box_Shader` | `t0`: `src`, `t1`: `tensorTex` / `s0`: `smp` | `[0] width`, `[1] height`, `[2] radius`, `[3] sharpness`, `[4] alphaEcc`, `[5] qPower`, `[6] pad0`, `[7] pad1` |
| 25 | `tonemap_color@CinematicPost@Aul2Box_Shader` | `t0`: `src` / no `s0` | `[0] mode`, `[1] exposureEV`, `[2] punchySat`, `[3] outLinear`, `[4] srgbInput`, `[5] okLightness`, `[6] okChroma`, `[7] okHueRad`, `[8] tempShift`, `[9] tintShift`, `[10] contrast`, `[11] vignette` |
| 26 | `kawase_up@CinematicPost@Aul2Box_Shader` | `t0`: `lowMip`, `t1`: `highTex` / `s0`: `smp` | `[0] invW`, `[1] invH`, `[2] offset`, `[3] weight`, `[4] isFinalComposite`, `[5] origGain`, `[6] tintR`, `[7] tintG`, `[8] tintB`, `[9] pad0`, `[10] pad1`, `[11] pad2` |
| 27 | `kuwahara_tensor@CinematicPost@Aul2Box_Shader` | `t0`: `src` / no `s0` | `[0] width`, `[1] height`, `[2] sigmaRho`, `[3] pad0` |
| 28 | `spectral_ca@CinematicPost@Aul2Box_Shader` | `t0`: `src` / `s0`: `smp` | `[0] width`, `[1] height`, `[2] strength`, `[3] centerU`, `[4] centerV`, `[5] radialPow`, `[6] tangential`, `[7] falloff` |
| 29 | `lut3d_tetra@CinematicPost@Aul2Box_Shader` | `t0`: `src`, `t1`: `lutTex` / no `s0` | `[0] lutSize`, `[1] strength`, `[2] layoutMode`, `[3] pad0` |

### 3.7 `@FluidReaction` (6 — MacCormack Navier-Stokes Fluid & Gray-Scott Reaction-Diffusion)

| # | Qualified Shader Name | Textures (`t*`) / Sampler (`s*`) | `cbuffer constant0` Per-Float Layout (`[0..N-1]`) |
|---:|---|---|---|
| 30 | `fluid_advect@FluidReaction@Aul2Box_Shader` | `t0`: `velTex`, `t1`: `qtyTex`, `t2`: `obsTex` / `s0`: `smp` | `[0] width`, `[1] height`, `[2] dt`, `[3] dissipation`, `[4] useMacCormack`, `[5] useObstacle`, `[6] splatU`, `[7] splatV`, `[8] splatRadius`, `[9] splatVal0`, `[10] splatVal1`, `[11] splatVal2`, `[12] splatVal3`, `[13] splatActive`, `[14] isVelocity`, `[15] pad0` |
| 31 | `gray_scott@FluidReaction@Aul2Box_Shader` | `t0`: `stateTex`, `t1`: `maskTex` / no `s0` | `[0] width`, `[1] height`, `[2] dt`, `[3] feed`, `[4] kill`, `[5] diffU`, `[6] diffV`, `[7] seedU`, `[8] seedV`, `[9] seedRadius`, `[10] seedActive`, `[11] useMask`, `[12] vizMode`, `[13] col1R`, `[14] col1G`, `[15] col1B`, `[16] col2R`, `[17] col2G`, `[18] col2B`, `[19] pad0` |
| 32 | `fluid_vorticity@FluidReaction@Aul2Box_Shader` | `t0`: `velTex` / no `s0` | `[0] width`, `[1] height`, `[2] dt`, `[3] curlStrength` |
| 33 | `fluid_divergence@FluidReaction@Aul2Box_Shader` | `t0`: `velTex`, `t1`: `obsTex` / no `s0` | `[0] width`, `[1] height`, `[2] useObstacle`, `[3] pad0` |
| 34 | `fluid_jacobi@FluidReaction@Aul2Box_Shader` | `t0`: `presTex`, `t1`: `divTex`, `t2`: `obsTex` / no `s0` | `[0] width`, `[1] height`, `[2] omega`, `[3] useObstacle` |
| 35 | `fluid_project@FluidReaction@Aul2Box_Shader` | `t0`: `velTex`, `t1`: `presTex`, `t2`: `obsTex` / no `s0` | `[0] width`, `[1] height`, `[2] useObstacle`, `[3] pad0` |

### 3.8 `@SDF_Raymarch3D` (1 — 3D Implicit SDF Raymarching)

| # | Qualified Shader Name | Textures (`t*`) / Sampler (`s*`) | `cbuffer constant0` Per-Float Layout (`[0..N-1]`) |
|---:|---|---|---|
| 36 | `raymarch_csg@SDF_Raymarch3D@Aul2Box_Shader` | no `t*` / no `s0` | `[0] width`, `[1] height`, `[2] time`, `[3] scenePreset`, `[4] camPosX`, `[5] camPosY`, `[6] camPosZ`, `[7] camTgtX`, `[8] camTgtY`, `[9] camTgtZ`, `[10] fovDeg`, `[11] blendK`, `[12] twistAmt`, `[13] repeatSpan`, `[14] metallic`, `[15] roughness`, `[16] iridWeight`, `[17] iridThickNm`, `[18] glassIOR`, `[19] glowStrength`, `[20] lightAzim`, `[21] lightElev`, `[22] exposure`, `[23] useAgX`, `[24] bgTransparent`, `[25] baseR`, `[26] baseG`, `[27] baseB`, `[28] accentR`, `[29] accentG`, `[30] accentB`, `[31] pad0` |

### 3.9 `@FrontierGeom` (4 — Analytic SDF Shapes/Bevel, Mobius Droste & Poincare Tiling)

| # | Qualified Shader Name | Textures (`t*`) / Sampler (`s*`) | `cbuffer constant0` Per-Float Layout (`[0..N-1]`) |
|---:|---|---|---|
| 37 | `sdf_analytic_shapes@FrontierGeom@Aul2Box_Shader` | no `t*` / no `s0` | `[0] w`, `[1] h`, `[2] time`, `[3] shapeType`, `[4] p0`, `[5] p1`, `[6] p2`, `[7] p3`, `[8] smoothK`, `[9] bevelW`, `[10] neonW`, `[11] mode`, `[12] col1R`, `[13] col1G`, `[14] col1B`, `[15] col2R`, `[16] col2G`, `[17] col2B`, `[18] pad0`, `[19] pad1` |
| 38 | `sdf_bevel_neon@FrontierGeom@Aul2Box_Shader` | `t0`: `srcTex`, `t1`: `sdfTex` / `s0`: `smp` | `[0] w`, `[1] h`, `[2] bevelW`, `[3] bevelSlope`, `[4] profile`, `[5] neonW`, `[6] neonOff`, `[7] neonInt`, `[8] lAzim`, `[9] lElev`, `[10] cR`, `[11] cG`, `[12] cB`, `[13] lR`, `[14] lG`, `[15] lB`, `[16] specPow`, `[17] pad0`, `[18] pad1`, `[19] pad2` |
| 39 | `conformal_mobius_droste@FrontierGeom@Aul2Box_Shader` | `t0`: `srcTex` / `s0`: `smp` | `[0] w`, `[1] h`, `[2] mode`, `[3] r1`, `[4] r2`, `[5] branches`, `[6] twists`, `[7] zoom`, `[8] rotRad`, `[9] shiftX`, `[10] shiftY`, `[11] time` |
| 40 | `conformal_poincare_tile@FrontierGeom@Aul2Box_Shader` | `t0`: `srcTex` / `s0`: `smp` | `[0] w`, `[1] h`, `[2] pN`, `[3] qN`, `[4] zoom`, `[5] rotRad`, `[6] panX`, `[7] panY`, `[8] edgeW`, `[9] parityTint`, `[10] pad0`, `[11] pad1` |

### 3.10 `@FrontierVFX` (13 — Jimenez Bloom, CAS, Halation, Cat's-Eye, STBN, Laplacian Blend, Saber & VHS)

| # | Qualified Shader Name | Textures (`t*`) / Sampler (`s*`) | `cbuffer constant0` Per-Float Layout (`[0..N-1]`) |
|---:|---|---|---|
| 41 | `bloom_karis_down@FrontierVFX@Aul2Box_Shader` | `t0`: `srcTex` / `s0`: `smp` | `[0] texelX`, `[1] texelY`, `[2] useKaris`, `[3] thresh`, `[4] softKnee`, `[5] clampMax`, `[6] pad0`, `[7] pad1` |
| 42 | `bloom_tent_up@FrontierVFX@Aul2Box_Shader` | `t0`: `lowMip`, `t1`: `highTex` / `s0`: `smp` | `[0] texelX`, `[1] texelY`, `[2] weight`, `[3] isFinal`, `[4] origGain`, `[5] tintR`, `[6] tintG`, `[7] tintB` |
| 43 | `cas_sharpen@FrontierVFX@Aul2Box_Shader` | `t0`: `srcTex` / no `s0` | `[0] w`, `[1] h`, `[2] sharpness`, `[3] hdrMode` |
| 44 | `film_halation@FrontierVFX@Aul2Box_Shader` | `t0`: `origTex`, `t1`: `mip1Tex`, `t2`: `mip2Tex` / `s0`: `smp` | `[0] w`, `[1] h`, `[2] intensity`, `[3] tailMix`, `[4] wR`, `[5] wG`, `[6] wB`, `[7] srgbIO` |
| 45 | `bokeh_catseye@FrontierVFX@Aul2Box_Shader` | `t0`: `srcTex` / `s0`: `smp` | `[0] w`, `[1] h`, `[2] radius`, `[3] catseye`, `[4] barrelRatio`, `[5] hiBoost`, `[6] locaShift`, `[7] frameIdx` |
| 46 | `dither_stbn@FrontierVFX@Aul2Box_Shader` | `t0`: `srcTex` / no `s0` | `[0] w`, `[1] h`, `[2] bits`, `[3] strength`, `[4] frameIdx`, `[5] mode`, `[6] pad0`, `[7] pad1` |
| 47 | `laplacian_reduce@FrontierVFX@Aul2Box_Shader` | `t0`: `srcTex` / `s0`: `smp` | `[0] stepX`, `[1] stepY`, `[2] pad0`, `[3] pad1` |
| 48 | `laplacian_expand_blend@FrontierVFX@Aul2Box_Shader` | `t0`: `gaCur`, `t1`: `gbCur`, `t2`: `gaLow`, `t3`: `gbLow`, `t4`: `accLow` / `s0`: `smp` | `[0] w`, `[1] h`, `[2] split`, `[3] feather`, `[4] dirX`, `[5] dirY`, `[6] maskMode`, `[7] isBase` |
| 49 | `saber_plasma_sdf@FrontierVFX@Aul2Box_Shader` | `t0`: `srcTex`, `t1`: `sdfTex` / `s0`: `smp` | `[0] w`, `[1] h`, `[2] time`, `[3] coreW`, `[4] glowSpread`, `[5] intensity`, `[6] flickerAmp`, `[7] noiseScale`, `[8] noiseAmp`, `[9] compMode`, `[10] cR`, `[11] cG`, `[12] cB`, `[13] gR`, `[14] gG`, `[15] gB` |
| 50 | `shadow_area_cone@FrontierVFX@Aul2Box_Shader` | `t0`: `srcTex` / `s0`: `smp` | `[0] w`, `[1] h`, `[2] angleRad`, `[3] lengthPx`, `[4] softness`, `[5] opacity`, `[6] falloff`, `[7] shadowOnly`, `[8] sR`, `[9] sG`, `[10] sB`, `[11] frameIdx` |
| 51 | `sapphire_glint@FrontierVFX@Aul2Box_Shader` | `t0`: `srcTex` / `s0`: `smp` | `[0] w`, `[1] h`, `[2] thresh`, `[3] intensity`, `[4] rayLen`, `[5] rays`, `[6] angleRad`, `[7] chroma`, `[8] tR`, `[9] tG`, `[10] tB`, `[11] pad0` |
| 52 | `inertial_shake_blur@FrontierVFX@Aul2Box_Shader` | `t0`: `srcTex` / `s0`: `smp` | `[0] w`, `[1] h`, `[2] dx`, `[3] dy`, `[4] rotRad`, `[5] zoom`, `[6] velX`, `[7] velY`, `[8] velRot`, `[9] shutter`, `[10] wrapMode`, `[11] frameIdx` |
| 53 | `ntsc_vhs_yiq@FrontierVFX@Aul2Box_Shader` | `t0`: `srcTex` / `s0`: `smp` | `[0] w`, `[1] h`, `[2] time`, `[3] chromaBlur`, `[4] crosstalk`, `[5] headSwitch`, `[6] trackNoise`, `[7] scanlines` |

### 3.11 `@SDF_IQ2D` (6 — Analytic IQ 2D SDF Primitives, CSG, Mixbox Spectral Blend, Guided Filter & Lit Page Curl)

| # | Qualified Shader Name | Textures (`t*`) / Sampler (`s*`) | `cbuffer constant0` Per-Float Layout (`[0..N-1]`) |
|---:|---|---|---|
| 54 | `sdf_iq2d_prim@SDF_IQ2D@Aul2Box_Shader` | none / none | `[0] w`, `[1] h`, `[2] shapeId` (`0..14`), `[3] cx`, `[4] cy`, `[5] rotRad`, `[6] scale`, `[7..10] p0..p3`, `[11] extra0`, `[12] extra1`, `[13] roundRad`, `[14] onionThick`, `[15] repeatMode`, `[16] repeatP0`, `[17] repeatP1`, `[18] outlineW`, `[19] glowRad`, `[20] glowInt`, `[21..24] fillRGBA`, `[25..27] outRGB`, `[28..30] glowRGB`, `[31] pad0` |
| 55 | `sdf_iq2d_csg@SDF_IQ2D@Aul2Box_Shader` | none / none | `[0] w`, `[1] h`, `[2] csgOp` (`0..6`), `[3] smoothK`, `[4] steps`, `[5] shapeA`, `[6] ax`, `[7] ay`, `[8] aSizeX`, `[9] aSizeY`, `[10] aRot`, `[11] shapeB`, `[12] bx`, `[13] by`, `[14] bSizeX`, `[15] bSizeY`, `[16] bRot`, `[17] bevelW`, `[18] lightAzim`, `[19] specStr`, `[20..22] col1RGB`, `[23..25] col2RGB`, `[26] pad0`, `[27] pad1` |
| 56 | `mixbox_spectral_blend@SDF_IQ2D@Aul2Box_Shader` | `t0`: `texA`, `t1`: `texB` / `s0`: `smp` | `[0] mixFactor`, `[1] useTexB`, `[2] gradMode`, `[3] gradAngle`, `[4..6] tintRGB`, `[7..9] tint2RGB`, `[10] strength`, `[11] pad0` |
| 57 | `guided_filter_2d_ps@SDF_IQ2D@Aul2Box_Shader` | `t0`: `srcTex`, `t1`: `guideTex` / `s0`: `smp` | `[0] w`, `[1] h`, `[2] radius` (`1..32`), `[3] eps`, `[4] useGuide`, `[5] strength`, `[6] lumaOnly`, `[7] pad0` |
| 58 | `page_curl_lit@SDF_IQ2D@Aul2Box_Shader` | `t0`: `frontTex`, `t1`: `backTex` / `s0`: `smp` | `[0] width`, `[1] height`, `[2] progress`, `[3] angleRad`, `[4] radiusPx`, `[5] backTint`, `[6] shadowStr`, `[7] specStr`, `[8] useBackTex`, `[9] lightAzim`, `[10] lightElev`, `[11] roughness`, `[12] ambientStr`, `[13..15] backRGB` |
| 59 | `aul2_builtin_color@SDF_IQ2D@Aul2Box_Shader` | `t0` → `src` | `[0..2] value`, `[3] mode` (0 RGB, 1 RGB + Y, 2 ΔY, 3 gain) |
| 60 | `aul2_builtin_mosaic@SDF_IQ2D@Aul2Box_Shader` | `cs_5_0` | `tileSize` |
| 61 | `aul2_builtin_shift@SDF_IQ2D@Aul2Box_Shader` | `ps_5_0` | `delta.xy, padding.xy, pairIndex` |
| 62 | `aul2_builtin_radial@SDF_IQ2D@Aul2Box_Shader` | `cs_5_0` | `strength, samples, padding.xy, reserved.xy, firstGroupY` |
| 63 | `aul2_builtin_direction@SDF_IQ2D@Aul2Box_Shader` | `cs_5_0` | `sampleStep.xy, padding.xy, radius, signedRun, firstGroupY` |
| 64 | `aul2_builtin_mask@SDF_IQ2D@Aul2Box_Shader` | `ps_5_0` | `t0 × t1.a` |
| 65 | `aul2_builtin_geometry@SDF_IQ2D@Aul2Box_Shader` | `ps_5_0` | `outputHeight` |
| 66 | `aul2_builtin_polar@SDF_IQ2D@Aul2Box_Shader` | `ps_5_0` | `outerRadius, centerWidth` |
| 67 | `aul2_builtin_gradient@SDF_IQ2D@Aul2Box_Shader` | `ps_5_0` | `firstStop, lastStop, centerY, span` |
| 68 | `aul2_builtin_bevel@SDF_IQ2D@Aul2Box_Shader` | `ps_5_0` | `direction, width, gain` |
| 69 | `aul2_builtin_raster@SDF_IQ2D@Aul2Box_Shader` | `cs_5_0` | `wavelength, phase, amplitude` |
| 70 | `aul2_builtin_ripple@SDF_IQ2D@Aul2Box_Shader` | `ps_5_0` | `center, wavelength, height, travel` |
| 71 | `aul2_builtin_lens_prefix@SDF_IQ2D@Aul2Box_Shader` | `cs_5_0` | `dimensions, samplePitch, diameter` |
| 72 | `aul2_builtin_lens@SDF_IQ2D@Aul2Box_Shader` | `cs_5_0` | `radius, batches, firstGroupY, norm, samplePitch, diameter, reserved, spans[254]` |
| 73 | `aul2_builtin_lens_reduce@SDF_IQ2D@Aul2Box_Shader` | `cs_5_0` | `dimensions, samplePitch` |

---

## Section 4 — All 9 `.aux2` Plugin Bridges (97 Exports), `aul2box_bus.hpp` v2.0 & `D3D11StateGuard`

### 4.1 Two-Stage Zero-Copy `::Dispatch` Pattern

Every GPU `.aux2` plugin (all 8 except audio-only `AudioKit.aux2`) uses a **zero-copy two-stage dispatch protocol**, completely eliminating GPU→CPU readbacks:

```lua
-- Stage 1: Enqueue parameters and obtain a single-use 31-bit generational token
local mod = obj.module("CompKit")
if mod then
    local tok = mod.prepare_rsmb({
        shutter_angle = 180,
        samples = 12,
        sensitivity = 1.0,
        max_blur_px = 64,
    })
    -- Stage 2: Execute directly in-place on the D3D11 FP16 VRAM texture on RenderVideoWorker
    if tok and tok > 0 then
        obj.effect("CompKit::Dispatch", "token", tok)
    end
end
```

> All `::Dispatch` filters accept both `"token"` (integer) and `"token_str"` (string) and automatically register `FLAG_HIDEMENU` on host >= `v2.1.10 (2011000)`.

---

### 4.2 Complete `obj.module(...)` Export Index for All 9 `.aux2` Plugins (97 Exports)

All eight GPU modules also export `dispatch_status(token)`. Query it immediately after `obj.effect`. Values 0, 1, 2 and 3 mean unknown, submitted, unavailable and possibly partially written. Avoid applying the effect twice after status 3. GfxCore_GPU also exposes `fluid_frame(id, width, height, paired, multigrid=false)`, returning the last simulated frame or −1 for a cold state.

#### 1. `obj.module("PerfOpt")` — `PerfOpt.aux2` (17 exports, dispatch `PerfOpt::Dispatch`)

| Signature | Return & Description |
|---|---|
| `qpc_us()` | `double`; monotonic high-resolution QPC timestamp in microseconds |
| `record_metric(name, us, gc_kb, draws, readbacks)` | `bool`; pushes a custom timing sample to the Performance Monitor dock |
| `record_alert(severity, text)` | `bool`; logs a performance alert (`severity`: `0..2`) |
| `get_metrics()` | `table { fps_est, last_us, ema_us, p95_us, max_us, vram_used_mb, vram_budget_mb, ram_mb, pool_kb, evictions, cache_gen, total_draws, total_readbacks, alert_count, pressure_level, shader_count }` |
| `prepare_fast_blur(radius=8, aspect=0, quality=0, keep_alpha=false, legacy_radius=false)` | `int token`; LDS separable Gaussian / Dual-Kawase blur (`quality`: `0..2`) |
| `prepare_fast_glow(threshold=0.8, soft_knee=0.5, intensity=1.0, radius=24, blend_mode=0, tint_r=1, tint_g=1, tint_b=1, anamorphic=0, legacy_radius=false)` | `int token`; Karis anti-flicker HDR glow |
| `prepare_fast_outline(ol_w=6, ol_r=1, ol_g=1, ol_b=1, ol_a=1, sh_x=8, sh_y=8, sh_blur=10, sh_r=0, sh_g=0, sh_b=0, sh_a=0.65, alpha_thresh=0.5)` | `int token`; JFA+1 $O(\log N)$ exact Euclidean outline & shadow |
| `prepare_anime4k(scale=1, filter_mode=0, strength=0.75, line_thin=0.25, anti_ring=0.85, cas_hdr=true)` | `int token`; resize & Anime4K/CAS enhancement (`filter_mode`: `0..3`) |
| `prepare_cas(strength=0.85, hdr_mode=true, scale=1.0)` | `int token`; FidelityFX CAS contrast-adaptive sharpening shortcut |
| `prepare_oklab_key(r, g, b, tol=0.22, soft=0.10, despill=0.85, feather=0.5, choke=0, view_matte=false)` | `int token`; perceptually uniform Oklab chroma keyer |
| `prepare_noise_grain(mode=0, strength=0.08, scale=32, octaves=4, speed=1, chroma=0.25, seed=0)` | `int token`; OpenSimplex2S fBm / HDR film grain |
| `prepare_stats(alpha_thresh=0.01)` | `int token`; runs 1.2 KB GPU reduction without modifying image |
| `get_last_stats()` | `table { min_x, min_y, max_x, max_y, mean_luma, max_luma, alpha_pixels, total_pixels, non_finite_pixels, valid }, int[256] hist` |
| `get_last_histogram()` | `int[256]`; 256-bin luminance histogram from last GPU reduction |
| `purge_caches()` | `bool`; releases `PerfOpt` VRAM pools and broadcasts cooperative eviction |
| `get_capabilities()` | `table { api_version, host_version, shader_count, max_vram_mb, pool_kb, has_hidemenu, has_read_section, has_event_listener, has_d3d_device, zero_copy_hdr }` |

#### 2. `obj.module("CompKit")` — `CompKit.aux2` (14 exports, dispatch `CompKit::Dispatch`)

> All `prepare_*` functions accept either a **single named-key table `{ ... }`** or **positional arguments**.

| Signature | Return & Description |
|---|---|
| `prepare_rsmb(tbl \| shutter_angle, samples, sensitivity, max_blur_px, center_weight, viz_mode)` | `int token`; 4-level GPU optical flow + McGuire tile-max velocity RSMB motion blur (table also supports `instance_override`) |
| `prepare_retime_mosh(tbl \| mode, blend_t, advect_scale, refresh_rate, block_size, motion_thresh, reset_mosh)` | `int token`; bidirectional occlusion-aware flow retiming (`mode=0`) / velocity-advected Datamosh (`mode=1`) |
| `prepare_svgf(tbl \| temporal_strength, clamp_sigma, spatial_strength, sigma_luma, sigma_chroma, deflicker, atrous_passes, max_history)` | `int token`; SVGF temporal denoise & deflicker |
| `prepare_ibk_key(tbl \| screen_type, clip_black, clip_white, edge_softness, despill, choke, light_wrap, view_mode)` | `int token`; IBK dual-matte keyer (table adds `screen_hex`/`screen_balance`/`screen_gain`/`wrap_radius`/`wrap_hex`/`edge_extend`) |
| `prepare_bezier_roto(tbl)` | `int token`; multi-spline interactive Bezier Roto with per-node inner/outer edge feathering & boolean mask ops |
| `prepare_planar_track(tbl)` | `int token`; 4-point planar homography tracker (`output_mode`, `border_mode`, `reset_track`, quad corners & corner-pin warp) |
| `prepare_optical_flares(tbl \| light_x, light_y, intensity, scale, chroma_disp, anamorphic, starburst, blades, ghost_str, hoop_str, dirt_str, flare_only)` | `int token`; physical multi-element HDR optical flares (table adds `blade_rot`/`tint_hex`) |
| `prepare_z_defocus(tbl \| depth_source, focal_depth, aperture, max_coc, blades, highlight_boost, invert_depth, viz_mode, catseye, barrel_ratio)` | `int token`; depth-peeling shared-depth polygonal/cat's-eye Z-Defocus (`depth_source`: `0`=Auto / `1`=Mesh3D / `2`=SmartFX / `3`=Luma / `4`=Radial) |
| `prepare_stabilizer(tbl \| strength, min_cutoff, beta)` | `int token`; planar optical flow + One-Euro stabilizer (table adds `stab_rotation`/`stab_scale`/`auto_zoom`/`max_zoom`/`border_mode`/`reset_track`) |
| `prepare_smartvector_uv(tbl \| output_mode, occ_sigma, blend, use_lighting, reset_ref, inst)` | `int token`; accumulated-flow SmartVector UV tracking |
| `prepare_laplacian_blend(tbl \| mask_mode, levels, param0, param1, param2, param3, capture_b, inst)` | `int token`; Burt-Adelson multi-level Laplacian blend (auto-reads `SmartFX` shared Matte SRV) |
| `clear_cache()` | `int freed_kb`; clears flow/SVGF history and transient pools |
| `get_capabilities()` | `table { api_version, shader_count, vram_budget_mb, vram_used_kb, has_hidemenu, has_anchor_handle, has_optical_flow, has_mesh3d_depth, has_smartfx_depth, host_version, has_catseye_bokeh, has_smartvector, has_laplacian_blend }` |

#### 3. `obj.module("GfxCore_GPU")` — `GfxCore.aux2` (19 exports, dispatch `GfxCore::Dispatch`)

`B.particle("animation", path)` calls `GfxCore_GPU.particle_animation(path)`. Supply the absolute local path of a regular `.anm`, `.anm2` or `.txt` file up to 32 KiB. The result contains numerical transform statements, section boundaries and parameter defaults. Rejected input returns an empty string. The particle script parses the data without running user code.

`B.api.gpu("lens_preset", path)` / `GfxCore_GPU.lens_preset(path)` Reads a local OFP v3 or AULENS 1 file. The first value is 1 for success or 0 for failure. Each visible element adds 32 values.

`prepare_builtin(kind, a, b, ...) → token`

The following mode IDs describe the low-level API. GfxCore accepts symmetric transparent padding (0) and cropping (1) with integer horizontal and vertical margins per side. Mode 2 takes RGB24 and a preserve-luminance flag (0 or 1). Mode 3 takes brightness (0–200) and zero. Mode 4 takes equal luminance and saturation values (0–200).

Blur with expanded or fixed bounds (5/6), diagonal clipping by Y or angle (7/8), edge blur (9), mosaic (10), six channel shifts (11–16), directional blur (17), horizontal mirror seam (18), centered circular mask (19), polar coordinates (20), centered radial blur (21). The mask uses host circle coverage. Mode 13 of `prepare_quads` draws one transformed image into the temporary buffer. The legacy 20-number rows take pixel UVs, while five-number vertices take normalized UVs.

For a supported host call, use the original effect name with the bound object. Raw forms for lens blur, gradient, bevel, raster and ripple follow in that order. A gradient stop of −1 preserves the input color. Time is the object clock in seconds. Random and vertical raster operations use the host.

Choose one form per call. The low-level function returns a token for `B.render.submit(obj, "gfx", gfx, token)`. Prefer the bound `obj.effect` to check the receipt and handle fallback. The supported lens blur radius is 0–100.

```text
gfx.prepare_builtin(22, radius, 0)
gfx.prepare_builtin(23, color1, color2, centerY, width)
gfx.prepare_builtin(24, width, angle, height)
gfx.prepare_builtin(25, amplitude, wavelength, cycle, obj.time)
gfx.prepare_builtin(26, wavelength, height, speed, centerX, centerY, obj.time)
```

`prepare_quads(9, data, w, h, 0, 0, 0) → token`

`B.render.sprites(obj, vertices, alpha)` accepts 1–4096 ordered quads using one source texture, a scalar or per-quad opacity, and normal blending in `tempbuffer` with culling and billboard disabled. Mode 9 packs each vertex as `x,y,z,u,v,alpha`. Check `sprite_draws` and `sprite_fallbacks` in `get_capabilities()` for GPU submissions and host drawing.

Use `B.render.drawpoly(obj, vertices, arity, alpha)` for ordinary offscreen polygons with up to 16384 vertices per batch. Modes 10 and 11 take colored quads and triangles with straight RGB in `x,y,z,r,g,b,a` order. Mode 12 takes textured triangles in the mode 9 format. Set argument five of `prepare_quads` to 1 to test SDK drawing.

For repeated geometry on the framebuffer, call `B.render.instances(obj, face, xyz, alpha)`. Supply three or four local vertices in `{x,y,z,u,v}` or `{x,y,z,r,g,b,a}` format and translations in a flat `{x1,y1,z1,x2,y2,z2,...}` array. One batch supports 21,845 triangles or 4,096 quads. Opacity defaults to 1. If the call returns `false`, draw the vertices normally.

`B.render.drawpoly(obj, vertices, arity, alpha, order)` preserves submission order for coplanar faces by default. Pass `"camera"` to match the SDK camera queue for the first batch of multiple equal-Z faces with a special blend, default sampling, no culling and no billboarding. Overlapping faces may then change order as the camera moves.

`prepare_shader(name, target, sources, constants, sampler, x, y, z) → token`

`prepare_shader(name, "object", sources, constants, sampler, x, y, z, effect_id) → token`

Use B.render.final_pixel only for the last pixel pass writing to the current object. It supplies the current effect ID. Use B.render.pixel if drawing, transforms or further image processing follow.

The [GfxCore rendering API v1](../../NativeSrc/PublicSDK/gfxcore_render_api.h) accepts D3D11 textures directly from other plugins. get_capabilities() exposes render_api, native_draws, script_draws, standard_draws and render_fallbacks. Counters accumulate since plugin load. The top group calls draw_standard for eligible built-in shapes, images, videos and text. It checks the group, target ID and standard output. Standard draws can follow the host's color correction, blur, monochrome, outline, mosaic and color shift filters. Simple flat clips retain the host's mask pass. Other active filters, nested groups and complex clips stay with the host. standard_draws counts successful submissions only.

Use B.render.final_compute for the last compute pass writing to the object. With suite dispatchers use B.render.submit(obj, key, mod, token, start, true) only for the final command. Omit the last argument for intermediate textures or subsequent drawing.

`prepare_shader(name, target, sources, constants, sampler, 0, 0, 0, slot, steps) → token`

Run 2 to 32 pixel shader passes. Each pass sets the constant at the one-based slot to the corresponding value in steps and feeds its output into the first texture input of the next pass.

Use `B.render.pixel(obj, ...)` or `B.render.compute(obj, ...)` to submit built-in shaders. They check the dispatch receipt and fall back to Script2 when the native pass cannot start.

| Signature | Return & Description |
|---|---|
| `prepare_radiance_cascades(num_cascades, interval_base, gi_intensity, emission_boost, absorption, amb_r, amb_g, amb_b, luma_thresh)` | `int token`; zero-copy 2D Radiance Cascades GI |
| `prepare_fluid_step(sim_id, dt, viscosity, vorticity, dissipation, pressure_iters, splat_x, splat_y, splat_fx, splat_fy, splat_radius, dye_r, dye_g, dye_b, blend, reset, use_src_obstacle, paired=false, splat_history=nil, multigrid=false)` | `int token`; persistent VRAM 2D MacCormack Navier-Stokes fluid step |
| `prepare_kawase_bloom(threshold, soft_knee, intensity, radius, mip_levels, scatter, tint_r, tint_g, tint_b)` | `int token`; Jimenez 13-Tap 6-Mip anti-flicker bloom |
| `prepare_kuwahara(radius, sharpness, eccentricity, alpha_aniso)` | `int token`; Kyprianidis 8-sector anisotropic Kuwahara oil painting |
| `prepare_jfa_sdf(alpha_thresh, max_dist, output_mode, glow_strength, outline_width, glow_r, glow_g, glow_b)` | `int token`; JFA+1 Euclidean SDF & neon contour |
| `prepare_lut3d(lut_slot=0, lut_strength=1, exposure_ev=0, enable_agx=1, dispersion=0, vignette=0, grain=0, contrast=1, sat=1, halation=0, halation_tail=0.55)` | `int token`; tetrahedral 3D LUT + AgX post pipeline |
| `prepare_agx_spectral(lut_slot=0, lut_strength=0, exposure_ev=0, enable_agx=2, dispersion=0.015, vignette=0, grain=0, contrast=1, sat=1, halation=0, halation_tail=0.55)` | `int token`; AgX + 7-band Cauchy dispersion + film halation |
| `set_lut3d(slot, size, float_array)` | `bool`; uploads `size^3 × 3` (or `× 4`) 3D LUT to VRAM slot (`slot ∈ [0,15]`, `size ∈ [2,65]`) |
| `clear_vram_cache()` | `bool`; clears all persistent fluid states and VRAM pools |
| `get_capabilities()` | `table { api_version, host_version, shader_count, max_vram_mb, vram_used_kb, active_fluid_sims, loaded_luts, has_hidemenu, queue_capacity, queue_pending, zero_copy_hdr }` |

#### 4. `obj.module("ParticleFX")` — `ParticleFX.aux2` (7 exports, dispatch `ParticleFX::Dispatch`)

| Signature | Return & Description |
|---|---|
| `prepare_particles(sim_id, count, emitter, attractor, curl_str, curl_freq, attr_force, gravity, vortex, drag, shape, blend, size, hdr_int, col_a_hex, col_b_hex, cam_yaw, cam_pitch, orbit_spd, cam_dist, emit_rad, init_spd, life_sec, seed, floor_on, floor_y, restit, use_obs, width, height, reset)` | `int token`; up to 1,048,576 GPU compute particles |
| `prepare_clouds(coverage, density, sun_azim, sun_elev, sun_int, silver_lining, wind_spd, cloud_bot, cloud_top, march_steps, tonemap, ev, comp_src, sun_hex, sky_hex, sim_time, width, height)` | `int token`; Nubis Perlin-Worley 3D volumetric cloud raymarching |
| `prepare_fire_smoke(mode, temp_k, curl_turb, density, emit_boost, rise_spd, plume_scale, smoke_ext, march_steps, tonemap, comp_src, sim_time, light_x, light_y, godray_int, light_hex, use_ext_depth, width, height)` | `int token`; `mode=0..2` blackbody fire/explosion/smoke; `mode=3` depth-aware volumetric fog & god rays |
| `prepare_mpm_2d(sim_id, count, mat_id, emitter, grav_y, stiffness, viscosity, fric_deg, radius, hdr_int, col_a_hex, col_b_hex, seed, tonemap, comp_src, use_obs, substeps, reset, width, height)` | `int token`; GPU compute 2D MLS-MPM (`0`=Liquid/`1`=Jelly/`2`=Snow/`3`=Sand) |
| `clear_cache()` | `bool`; frees persistent GPU particle & MPM VRAM buffers |
| `get_capabilities()` | `table { api_version, host_version, shader_count, max_particles, max_vram_mb, vram_used_kb, active_particle_sims, has_hidemenu, queue_capacity, queue_pending, zero_copy_hdr, external_depth_linked, has_mpm_2d }` |

#### 5. `obj.module("AudioKit_Bridge")` — `AudioKit.aux2` (6 exports, no `::Dispatch`)

| Signature | Return & Description |
|---|---|
| `soundregister(path_utf8[, layer, frame, length])` | `bool`; asynchronously & undoably adds an audio object to the timeline via `EDIT_SECTION` |
| `analyze_wav_beats(path_utf8[, fps=60])` | Read-only metatable object (`.bpm`, `.phase_sec`, `.duration_sec`, `.sample_rate`, `.ok`, `.beat_frames`, `.onset_frames`, `.beat_times`, `.onset_times`); older hosts return `table, beat_frames, onset_frames` |
| `measure_lufs(left_pcm_arr[, sample_rate=48000, right_pcm_arr])` | `double lufs`; exact ITU-R BS.1770-4 integrated loudness (`-70.0` on silence) |
| `live_bus()` | `table { frame_id, rms, peak, lufs_momentary, lufs_short, lufs_integrated, true_peak_dbtp, true_peak_hold_dbtp, gain_reduction_db, bass, mid, treble, beat, onset, bpm, pitch_hz, ... }`; zero-copy real-time audio MIR & EBU R128 loudness snapshot |
| `get_capabilities()` | `table { api_version, host_version, avx2_enabled, has_cache_handle, has_edit_handle, msg_window_ready, filter_count, edit_menu_count, soundregister_queued, soundregister_applied }` |

#### 6. `obj.module("Mesh3D")` — `Mesh3D.aux2` (6 exports, dispatch `Mesh3D::Dispatch`)

| Signature | Return & Description |
|---|---|
| `prepare_render(opts_tbl)` | `int token`; renders hardware 4×MSAA PBR scene. Common keys: `width`, `height`, `model_type` (`0..5`), `model_path` (`.glb`/`.gltf`/`.obj`/`.pmd`/`.pmx`), `ground_plane`, `sort_transparent`, `weighted_oit`, `exact_oit`, `shading_mode` (`0..5`), `tx`/`ty`/`tz`, `rx`/`ry`/`rz`, `scale`, `anim_time`, `anim_clip`, `dq_twist`, `sync_camera`, `cam_scale`, `cam_yaw`/`cam_pitch`/`cam_dist`/`cam_fov` (or `cam_x/y/z`, `target_x/y/z`, `cam_roll`), `albedo_hex`/`metallic`/`roughness`/`anisotropy`/`clearcoat`/`iridescence`/`film_nm`, `key_azim`/`key_elev`/`key_intensity`/`key_hex`, `rim_intensity`/`rim_hex`, `ibl_intensity`, `cast_shadows`, `tonemap`, `exposure_ev` |
| `preload_mesh(path_utf8)` | `bool`; pre-parses and caches an external 3D mesh |
| `get_mesh_info(path_utf8)` | `table { vertices, indices, triangles, submeshes, materials, textures, bones, animations, valid }` |
| `clear_cache()` | `bool`; frees cached meshes and MSAA/Shadow targets |
| `get_capabilities()` | `table { api_version, host_version, shader_count, msaa_samples, shadow_map_size, max_bones, cached_models, vram_used_kb, queue_pending, has_hidemenu, has_depth_export, hardware_pbr }` |

#### 7. `obj.module("TextVec")` — `TextVec.aux2` (7 exports, dispatch `TextVec::Dispatch`)

| Signature | Return & Description |
|---|---|
| `prepare_svg_lottie(opts_tbl)` | `int token`; renders SVG/Lottie animation. Keys: `width`, `height`, `time`, `file_path`, `preset` (`0..2`), `trim_start`/`trim_end`/`trim_offset`, `stroke_scale`, `dash_len`/`dash_gap`/`dash_offset`, `path_offset`, `wiggle_amp`/`wiggle_freq`, `speed`, `loop_mode`, `manual_time`, `scale`, `rotate`, `pos_x`/`pos_y`, `hdr_boost` |
| `prepare_mtsdf_text(opts_tbl)` | `int token`; renders DirectWrite variable-font 4-channel MTSDF text. Keys: `width`, `height`, `text`, `font`, `align`, `weight` (`100..900`), `width_axis` (`50..200`), `slant` (`-20..20`), `tracking`, `line_spacing`, `font_size`, `zoom`, `rotate`, `pos_x`/`pos_y`, `fill_hex`, `fill_opacity`, `hdr_boost`, `outline_width`, `outline_hex1`/`outline_hex2`, `bevel`, `glow_radius`/`glow_intensity`/`glow_hex`, `shadow_*` |
| `prepare_shape(opts_tbl)` | `int token`; renders parametric MG shape layer. Keys: `width`, `height`, `time`, `shape_type` (`0..4`), `size_w`/`size_h`, `corner_radius`, `points`, `inner_ratio`, `trim_*`, `dash_*`, `path_offset`, `wiggle_*`, `fill_mode`, `fill_hex1`/`fill_hex2`, `grad_angle`, `fill_opacity`, `stroke_width`/`stroke_hex`/`stroke_hdr`, `line_cap`/`line_join`, `scale`, `rotate` |
| `get_file_info(path_utf8)` | `table { valid, format, width, height, fps, duration_ms, shapes, layers }` |
| `clear_cache()` | `bool`; releases MTSDF glyph atlas and vector file cache |
| `get_capabilities()` | `table { api_version, host_version, shader_count, msaa_samples, dwrite_available, varfont_available, colr_available, mtsdf_tile_size, has_hidemenu, has_file_drop, vram_used_kb, cached_glyphs, cached_files }` |

#### 8. `obj.module("SmartFX")` — `SmartFX.aux2` (10 exports, dispatch `SmartFX::Dispatch`)

| Signature | Return & Description |
|---|---|
| `prepare_anime4k(strength=1, line_thin=0.35, deblur=0.75, anti_ring=0.8, passes=1[, onnx_path])` | `int token`; Anime4K-v4 CNN & 4K tiled zero-copy D3D11↔D3D12 DirectML super-resolution |
| `prepare_depth_relight(out_mode=0, depth_scale=1, norm_str=3, lx=0.4, ly=-0.35, lz=1.1, lr=1, lg=0.95, lb=0.86, lint=1.6, rim=0.45, amb=0.35, fog_dens=0.25, fr=0.43, fg=0.56, fb=0.72[, onnx_path])` | `int token`; monocular depth + 2.5D PBR relight & depth fog (updates shared Depth/Normal SRV + `Aul2AovMeta`) |
| `prepare_matting(out_mode=0, sens=1, thresh=0.38, soft=0.18, guided_rad=4, edge_refine=0.85, center_prior=0.25, decon=0.65[, onnx_path])` | `int token`; trimap-free smart matting, RVM recurrent video matting & SAM2 prompt segmentation (updates shared Matte SRV) |
| `prepare_denoise(strength=0.75, sigma_luma=0.12, sigma_chroma=0.22, radius=3, detail_preserve=0.25[, onnx_path])` | `int token`; 3×3 patch Joint NLM + joint bilateral / DirectML neural denoise |
| `prepare_frame_interp(tbl \| timestep=0.5, reset_history=false[, onnx_path])` | `int token`; RIFE optical-flow / DirectML neural intermediate frame synthesis |
| `prepare_inpaint(tbl \| mask_mode, box_x, box_y, box_w, box_h, feather[, onnx_path])` | `int token`; LaMa / FMM GPU object removal & inpainting (`mask_mode`: `0..2`) |
| `inspect_model(onnx_path)` | `table { valid, archetype, input_count, output_count, in_channels, in_w, in_h, ... }`; inspects local `.onnx` tensor layout & model archetype (SR / Depth / RVM / RIFE / SAM2 / LaMa) |
| `clear_cache()` | `bool`; frees shared depth/normal/matte textures and DirectML/ONNX sessions |
| `get_capabilities()` | `table { api_version, host_version, shader_count, has_directml, has_ort, has_dml_ep, ort_api_version, cached_sessions, max_vram_mb, vram_used_kb, has_hidemenu, queue_capacity, queue_pending, has_depth_srv, has_normal_srv, has_matte_srv, zero_copy_hdr }` |

#### 9. `obj.module("ColorIO")` — `ColorIO.aux2` (9 exports, dispatch `ColorIO::Dispatch`)

| Signature | Return & Description |
|---|---|
| `prepare_aces_grade(idt=0, odt=2, ev=0, temp=0, tint=0, contrast=1, sh=0, mid=0, hi=0, sat=1, lift_r,g,b,m, gam_r,g,b,m, gain_r,g,b,m, hvh[0..5], hvs[0..5], sat_sh=0, sat_hi=0, mix=1, offset_r,g,b,m, peak_nits=1000, lut_path, lut_strength=0, lut_space=0, legacy_peak=0)` | `int token`; ACES 2.0 / 10 Log IDTs / Bradford WB / LGG / 6-sector curves / `.cube` 3D LUT / 7 ODTs |
| `prepare_scopes(use_oklab_vec=false, is_linear=false, hdr_ceil=1.25, stride=1, display_mode=-1)` | `int token`; drives the `ColorIO Video Scopes` dock via 4-way LDS GPU atomic histograms |
| `get_last_scope_stats()` | `table { valid, total_pixels, hdr_over100_pixels, clip_zero_pixels, non_finite_pixels, max_luma, max_r, max_g, max_b, mean_luma, waveform_nonzero, parade_r_nonzero, parade_g_nonzero, parade_b_nonzero, vector_nonzero, cie_nonzero }` |
| `get_project_prefs()` | `table { default_idt, default_odt, scope_mode, scope_vector_oklab, exr_compression, exr_half_float }` |
| `set_exr_aov_layer(layer_name)` | `bool`; selects the active OpenEXR multi-layer AOV channel group (e.g., `"RGB"`, `"diffuse"`, `"depth"`) |
| `list_exr_layers(path_utf8)` | `string`; comma-separated list of AOV layer groups discovered in an OpenEXR file |
| `clear_cache()` | `bool`; frees scratch VRAM pool & 3D LUT textures |
| `get_capabilities()` | `table { api_version, host_version, shader_count, idt_count, odt_count, pool_kb, has_hidemenu, has_exr_rle, has_hdr_rgbe, has_pfm, has_opt_bus, has_shared_depth, has_shared_flow, zero_copy_hdr }` |

---

### 4.3 `NativeSrc/PublicSDK/aul2box_bus.hpp` (v2.0) & `d3d11_state_guard.hpp` C++ SDK Reference

`aul2box_bus.hpp` is a **header-only (C++17/C++20), zero-dependency, zero-link-coupling** public SDK (`kBusSdkVersion = 20000u`, 100% backward-compatible with v1 `10200u`). It discovers loaded plugins strictly via `GetModuleHandleW` + `GetProcAddress` — **never calling `LoadLibraryW`** — so it never pins any `.aux2` reference count and preserves clean `.au2pkg` hot-uninstallation.

#### Exported C-ABI Symbols & Texture Formats (v1 + v2.0)

| Provider | Exported C-ABI Symbol | RAII / Typed Helper (`aul2box_bus::`) | DXGI Format / Struct & Purpose |
|---|---|---|---|
| `GfxCore.aux2` | `GfxCore_GetStbnSRV` | `acquire_stbn_srv(dev)` | `Texture3D` 64×64×16 `R8_UNORM` spatio-temporal blue noise |
| `Mesh3D.aux2` | `Mesh3D_GetLastDepthSRV` / `Mesh3D_GetLastNormalSRV` / `Mesh3D_GetLastMotionSRV` / `Mesh3D_GetLastObjectIdSRV` | `acquire_3d_depth_srv(dev)` / `acquire_3d_normal_srv(dev)` / `acquire_3d_motion_srv(dev)` / `acquire_3d_object_id_srv(dev)` | `R32_FLOAT` linear depth, normals, 3D screen-space motion vectors, Object ID / Cryptomatte |
| `SmartFX.aux2` | `SmartFX_GetLastDepthSRV` / `SmartFX_GetLastNormalSRV` / `SmartFX_GetLastMatteSRV` | `acquire_ai_depth_srv(dev)` / `acquire_best_depth_srv(dev, prefer_3d)` / `acquire_normal_srv(dev)` / `acquire_matte_srv(dev)` | `R32_FLOAT` monocular depth, `R16G16B16A16_FLOAT` normals, `R16_FLOAT`/`R32_FLOAT` matte |
| `CompKit.aux2` | `CompKit_GetLastFlowSRV` | `acquire_flow_srv(dev)` | `Texture2D` `R16G16_FLOAT` / `R32G32_FLOAT` dense bidirectional optical flow |
| `ColorIO.aux2` | `ColorIO_GetLut3DSRV` | `acquire_color_lut3d_srv(dev)` | `Texture3D` active `.cube` 3D LUT SRV |
| Any AOV producer | `Aul2Box_GetAovMeta` | `get_aov_meta(mod, channel_id, &meta)` / `get_3d_aov_meta` / `get_ai_aov_meta` / `get_comp_aov_meta` | Versioned **`Aul2AovMeta`** (`struct_size`, `frame_id`, `width`, `height`, `flags` [`kAovFlag*`], `depth_near`, `depth_far`, `view_proj[16]`, `gpu_time_ms`) |
| `AudioKit.aux2` | `AudioKit_GetLiveBus` | `get_audio_live_bus(&bus)` | Versioned **`Aul2AudioLiveBus`** (`struct_size`, `frame_id`, `rms`, `peak`, `lufs_momentary`, `lufs_short`, `bass`, `mid`, `treble`, `beat`, `onset`, `bpm`, `pitch_hz`) |
| `PerfOpt.aux2` | `Aul2Box_BusRegisterPluginV2` / `PerfOpt_ReportGpuMetrics` / `PerfOpt_RegisterMemoryConsumer` / `PerfOpt_UnregisterMemoryConsumer` / `PerfOpt_ReportMetrics` | `register_plugin_v2(...)` / `ScopedMemoryConsumer` / `report_gpu_metrics(...)` / `report_metrics(...)` | Bus v2 plugin registration (auto-falls back to v1), cooperative VRAM eviction (`kPressureOk=0`, `Warn=1`, `Crit=2`), and true CPU + hardware GPU millisecond telemetry |

#### Bus SDK v2.0 C++ Helpers (`Aul2GpuTimerRing` & `D3D11StateGuard`)

- **`aul2box_bus::Aul2GpuTimerRing` & `ScopedGpuTimer`** (`aul2box_bus.hpp`): Triple-buffered non-blocking hardware D3D11 GPU timestamp query ring (`D3D11_QUERY_TIMESTAMP_DISJOINT` + `TIMESTAMP` start/end). Polls finished slots strictly with `D3D11_ASYNC_GETDATA_DONOTFLUSH` (**zero GPU pipeline stall**), tracks both latest (`last_ms()`) and exponential moving average (`ema_ms()`), auto-resets if `ID3D11Device*` changes, and releases all COM queries deterministically in `reset()` / destructor.
- **`aul2box_bus::D3D11StateGuard`** (`NativeSrc/PublicSDK/d3d11_state_guard.hpp`): Full-pipeline RAII ImmediateContext state guard saving and restoring **IA** (InputLayout, 4 VBs, IB, Topology), **VS/PS/CS** (Shaders, 8 CBs, 16 SRVs, 8 Samplers, plus 8 CS UAVs preserving append/consume counters), **GS/HS/DS**, **RS** (State, 16 Viewports, 16 ScissorRects), and **OM** (8 RTVs + DSV, BlendState, DepthStencilState). Provides `unbind_hazards()`, `unbind_compute_io()`, and `flush_vram_reclaim()` while strictly prohibiting destructive `ID3D11DeviceContext::ClearState()`.

> **Ownership & Thread-Safety Contract (Bus SDK v1.1+ / v2.0)**: Each `*_GetLast*SRV()` export `AddRef()`s under the provider's mutex and returns an **owning** `ID3D11ShaderResourceView*`. `aul2box_bus::acquire_*_srv(dev)` adopts ownership via `ScopedSrvRef::attach` (no extra `AddRef`), verifies matching `ID3D11Device`, and deterministically calls `Release()` on scope exit. **Always wrap `func_proc_video` in `D3D11StateGuard` (or unbind SRVs manually) before returning to AviUtl2.**

#### External C++ `.aux2` / `.auf2` Plugin Integration Example (Bus SDK v2.0)

```cpp
#include "aul2box_bus.hpp"
#include "d3d11_state_guard.hpp"

// 1. Cooperative VRAM consumer (unregister explicitly in UninitializePlugin; never rely on DllMain static dtors!)
static aul2box_bus::ScopedMemoryConsumer* g_mem_consumer = nullptr;
static aul2box_bus::Aul2GpuTimerRing      g_gpu_timer;

static uint64_t on_vram_pressure(int pressure_level, void* userdata) {
    auto* engine = static_cast<MyGpuEngine*>(userdata);
    if (!engine) return 0ULL;
    return (pressure_level >= aul2box_bus::kPressureCrit)
        ? engine->purge_all_scratch()
        : engine->evict_cold_lru();
}

void my_init_bus(MyGpuEngine* engine) {
    if (!g_mem_consumer) g_mem_consumer = new aul2box_bus::ScopedMemoryConsumer();
    // register_now() invokes Aul2Box_BusRegisterPluginV2 with automatic v1 fallback
    g_mem_consumer->register_now("MyPlugin", &on_vram_pressure, engine);
}

void my_uninit_bus() {
    g_gpu_timer.reset();
    if (g_mem_consumer) {
        g_mem_consumer->unregister();
        delete g_mem_consumer;
        g_mem_consumer = nullptr;
    }
}

// 2. Zero-copy Depth/STBN + AOV metadata + Live Audio MIR + non-blocking GPU timer inside func_proc_video
void my_render_pass(ID3D11Device* dev, ID3D11DeviceContext* ctx) {
    aul2box_bus::D3D11StateGuard state_guard(ctx);
    aul2box_bus::ScopedGpuTimer  gpu_scope(g_gpu_timer, dev, ctx);

    Aul2AovMeta depth_meta{};
    const bool has_meta = aul2box_bus::get_3d_aov_meta(&depth_meta, aul2box_bus::kAovChannelDepth);
    Aul2AudioLiveBus audio{};
    const bool has_audio = aul2box_bus::get_audio_live_bus(&audio);

    aul2box_bus::ScopedSrvRef depth = aul2box_bus::acquire_best_depth_srv(dev, /*prefer_3d=*/true);
    aul2box_bus::ScopedSrvRef stbn  = aul2box_bus::acquire_stbn_srv(dev);

    ID3D11ShaderResourceView* srvs[2] = { depth.get(), stbn.get() };
    ctx->CSSetShaderResources(1, 2, srvs);
    // ... Dispatch Compute Shader (driven by depth_meta.view_proj / audio.beat) ...
    state_guard.unbind_compute_io();

    aul2box_bus::report_gpu_metrics("MyPlugin.Render", /*cpu_us=*/45.0, g_gpu_timer.last_ms(), 0.0, 1, 0);
}
```

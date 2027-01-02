# AviUtl2 + Aul2Box Script Authoring & Performance Guide

> The following index uses v1.0.0 numbering. RC4 adds two script files, seven menu entries and two native exports. See the [migration notes in Chinese](../zh-CN/CLASSIC_COMPATIBILITY.md).

> **English** | [简体中文](../zh-CN/SCRIPT_AUTHORING_GUIDE.md) | [日本語](../ja/SCRIPT_AUTHORING_GUIDE.md) | [한국어](../ko/SCRIPT_AUTHORING_GUIDE.md) | [Repository Home](../../README.md) | [User Manual](USER_MANUAL.md) | [API Reference](API_REFERENCE.md) | [GitHub](https://github.com/nsYW/Aul2Box)
>
> Practical developer handbook for authoring high-performance, crash-free, zero-GC Script2 effects on **AviUtl ExEdit2 (AviUtl2, LuaJIT 2.1 / D3D11 FP16)** and **Aul2Box (`aul2box.lua` / `aul2box_core.mod2` / `@Aul2Box_Shader.anm2`)**.
> Every rule is verified against live AviUtl2 and automated CI checks (`Tools/verify_all.py`), and all **6 runnable templates pass live `luaJIT.dll` syntax checks and Windows SDK `fxc.exe /WX /Ges /O3` strict compilation** out of the box.

> **Recommended Zero-Lock-In Quick Start for Third-Party Scripts**: Start with `local ok, aul2 = pcall(require, "aul2_sdk"); local obj = ok and aul2.wrap(obj) or obj` (optionally `{ accelerate = true }`) to gain `obj:blur/glow/outline/quads/camera/light/audio_level/publish`, `aul2.math`, and `aul2.engine` while staying 100% compatible with vanilla `obj.*` when Aul2Box is absent. See the [API Reference](API_REFERENCE.md).

---

## Table of Contents

1. [All 5 AviUtl2 Script2 Formats & Header Directive Reference](#1-all-5-aviutl2-script2-formats--header-directive-reference)
2. [Field-Tested Pitfalls & Aul2Box Architecture Patterns](#2-field-tested-pitfalls--aul2box-architecture-patterns)
3. [6 Runnable Production Templates](#3-6-runnable-production-templates)
4. [Offline Validation, Shader Compilation & Packaging Workflow](#4-offline-validation-shader-compilation--packaging-workflow)

---

## 1. All 5 AviUtl2 Script2 Formats & Header Directive Reference

### 1.1 Script Extensions & Organization

| Extension | Category | Encoding | Default Lua VM | Primary Output Pattern |
|---|---|---|---|---|
| **`.anm2`** | Animation Effect / Filter (add `--filter` for Filter Objects) | **UTF-8 no BOM** | `luaJIT.dll` (2.1) | Mutates `obj.ox/oy/oz/rx/ry/rz/sx/sy/sz/alpha` or runs `obj.pixelshader` / `obj.computeshader` / `obj.drawpoly` |
| **`.obj2`** | Custom Object (media source on timeline) | **UTF-8 no BOM** | `luaJIT.dll` (2.1) | `obj.load(...)` / `obj.setoption("drawtarget", ...)` / `obj.drawpoly(...)` |
| **`.tra2`** | Track Movement (drives keyframe slider interpolation) | **UTF-8 no BOM** | `luaJIT.dll` (2.1) | Reads `obj.getpoint(...)` and **`return`**s the interpolated numeric value |
| **`.cam2`** | Camera Control Effect | **UTF-8 no BOM** | `luaJIT.dll` (2.1) | Reads/writes `obj.getoption("camera_param")` / `obj.setoption("camera_param", cam)` |
| **`.scn2`** | Scene Transition | **UTF-8 no BOM** | `luaJIT.dll` (2.1) | Reads `obj.getvalue("scenechange")` (`0..1`), blending `object` (incoming) and `framebuffer` (outgoing) |

- **Single-section script**: filename does not start with `@` (e.g., `MyEffect.anm2`); canonical key is `MyEffect`.
- **Multi-section pack**: filename **must start with `@`** (e.g., `@MyPack.anm2`), split by column-0 `@SubName` headers; canonical key is **`SubName@MyPack`** — used simultaneously for `.aup2` serialization, `.aul2` sections `[SubName@MyPack]`, and cross-script shaders `entry@SubName@MyPack`.

### 1.2 Complete Header Directive Cheat Sheet

All `--` directives must appear at the very top of each script (or `@SubName` section) **before any executable Lua code**:

| Directive Syntax | Lua Binding Type & Behavior |
|---|---|
| `--track@var:Label,min,max,def[,step[,zeroName[,opScale]]]` | Numeric slider (`step`: `1`, `0.1`, `0.01`, `0.001`, ...; `zeroName`: display string at 0; `opScale <= 1.0`: drag travel scale) |
| `--trackgroup@v1,v2[,v3]:PersistKey` | Groups 2 or 3 **already-declared** `--track@` sliders into a linked vector widget |
| `--check@var:Label,def` | **Type Trap**: `def` of `0`/`1` binds Lua **`number` (`0`/`1`)**; `true`/`false` binds **`boolean` (`true`/`false`)**! Never mix `if var == 1` with `if var` |
| `--checksection@var:Label,defBool[,perSecBool]` | Midpoint-aware boolean toggle; evaluates to `2` in `--hide@` when per-section mode is active |
| `--select@var:Label[=defVal],OptA=0,OptB=1,...` | Dropdown selector; Lua receives the selected integer `valN` |
| `--color@var:Label,def[,options]` | Color picker (`0xRRGGBB`, `0xAARRGGBB` with `alpha`, or `nil`); `options` separated by `\|`: `undefined`, `alpha` |
| `--colorlist@var:L1[\|L2],d1[\|d2],maxNum[,options]` | Dynamic color stops; Lua receives 1-based table `var[i].col`, `var[i].pos` (`undefined`/`position`/`fixed`/`alpha`) |
| `--file@var:Label` / `--folder@var:Label` | File/folder picker returning UTF-8 path (supports drag-and-drop onto panel) |
| `--font@var:Label,DefaultFont` | Font picker returning font family string |
| `--figure@var:Label,DefaultFigure` | Built-in shape or SVG path picker |
| `--text@var:Label,Default` / `--string@var:Label,Default` | Multiline / single-line text box; double-quoted defaults support `\n`, `\t`, `\"`, `\\` |
| `--value@var:Label,Default` | Generic value box whose Lua type follows `Default` (`0`, `"0"`, `{0,0,0}`; commonly paired with `obj.setanchor`) |
| `--data@name:byteSize` | Persistent binary block (max 16 KB), accessed via `local ptr, size = obj.data("name")` for `.mod2` |
| `--group[@var]:GroupName[,defaultOpenBool]` / `--group` | Collapsible parameter group start/end; named `--group@var:` can be toggled by `--hide@` |
| `--separator[@var]:Title` | Optional named visual divider |
| `--hide@targetVar[:condVar(==\|~=\|>\|<)int]` | Conditionally hides a widget/group/separator (omit `:cond` to hide permanently). `condVar` supports checks, selects, file/folder (`0`/`1`), plus built-ins **`filter`** (`0`/`1`), **`input`** (`0..3`), **`output`** (`0..3`) |
| `--label:Category[\SubCategory]` | Menu path in AviUtl2's Add menu (backslash `\` delimiter) |
| `--filter` | Enables `.anm2` on **Filter Objects** (`obj.getinfo("filter") == true` at runtime) |
| `--information:Text` | Version/info text shown in Script Info |
| `--require:2003500` | Minimum host version integer (`major*1000000 + minor*10000 + patch*100 + sub`) |
| `--hidemenu` | Hides the script from user menus (used by shared shader hubs like `@Aul2Box_Shader.anm2`) |
| `--script:luaJIT` / `--script:lua` | Selects Lua VM (`.anm2` etc. default to `luaJIT`) |
| `--[[pixelshader@entry: ... ]]` / `--[[computeshader@entry: ... ]]` | Embeds HLSL 5.0 pixel/compute shader (use `--[=[pixelshader@entry: ... ]=]` if HLSL contains `]]`) |
| `.tra2` only: `--twopoint` / `--speed:a,d` / `--timecontrol` / `--param:[Label[/check\|/select/A=0/B=1],]def` | Ignore midpoints / accel-decel defaults / time curve / track parameters (returned in order by `obj.getpoint("param")`) |

> **Five Iron Laws of `--filter` Objects**: When `obj.getinfo("filter") == true`: (1) `object` IS the current framebuffer and `framebuffer` is undefined; (2) **never alter the final canvas dimensions** (restore any temporary size changes); (3) **never leave residual mutations on `obj.ox/oy/oz/rx/ry/rz/zoom/alpha`**; (4) downstream filters continue running after `obj.draw()`; (5) 0-arg `obj.effect()` is a no-op.

### 1.3 Modern AviUtl2 Script2 Runtime APIs Used in Aul2Box

Aul2Box actively utilizes AviUtl2's modern Script2 surface across all 39 Script2 files:

| Feature / API | Role in Aul2Box | Usage Pattern & Best Practices |
|---|---|---|
| **`obj.computeshader`** (`cs_5_0`) | GPU histogram, waveform, vectorscope & adaptive dither reduction (**5** compute shaders in `@Aul2Box_Color.anm2` & `@Aul2Box_GFX.obj2`) | Bind `RWTexture2D` / `RWStructuredBuffer` UAVs and dispatch threadgroups `(ceil(w/16), ceil(h/16), 1)` to eliminate CPU pixel readbacks (`obj.getpixeldata`) |
| **`--filter`** | Filter-Object compatibility (**55** sections/files across 9 scripts) | Gate canvas-resizing or transform paths with `if not obj.getinfo("filter") then ... end`, and hide inapplicable controls via `--hide@var:filter==1` |
| **`obj.getinfo("bpm_list")`** | Native timeline BPM grid & tempo-change reading (`@Aul2Box_Spectrum`, `@Aul2Box_Audio`, `@Aul2Box_Motion`, `@Aul2Box_Text`) | Query tempo entries `{ {time=..., bpm=..., beat=...}, ... }` for frame-accurate beat quantization without external audio analysis |
| **`obj.getinfo("saving")`** | Distinguishes final video export (`true`) from interactive preview (`false`) across 10 scripts | Disable debug HUD overlays during export, or raise supersampling / raymarch step quality when `obj.getinfo("saving") == true` |
| **`obj.scene_id`** | Isolates per-scene state across multi-scene `.aup2` projects (10 simulation & bus scripts) | Always include `obj.scene_id` in cache/pool keys (e.g., `string.format("s%d_l%d_i%d", obj.scene_id or 0, obj.layer or 0, obj.id or 0)`) so Root and Sub-Scenes never collide |
| **`--group@` & `--hide@`** | Clean collapsible groups & mode-reactive inspector UI (**343** `--group@` and **670** `--hide@` directives across 29 files) | Name every optional parameter group `--group@g_adv:Advanced,false` and toggle the entire block with a single `--hide@g_adv:mode~=2` |

```lua
-- Modern AviUtl2 runtime guard snippet (multi-scene + export quality + BPM grid)
local is_filter = obj.getinfo("filter")
local is_saving = obj.getinfo("saving")
local scene_id  = obj.scene_id or 0
local state_key = (scene_id * 65536) + (obj.id or obj.layer or 0)
local steps     = is_saving and 64 or 24
local bpm_list  = obj.getinfo("bpm_list") -- table of timeline tempo grid markers (may be nil/empty)
```

---

## 2. Field-Tested Pitfalls & Aul2Box Architecture Patterns

### Pitfall 1: Global Canonical Key Collisions Across Different Extensions

AviUtl2 keys `.aup2` saves, `.aul2` lookups, and cross-script shader entries by `<SubName>@<FileStemWithoutLeading@>` **without the file extension**.
- **Broken**: `@MyPack.anm2` defines `@砕け散る` AND `@MyPack.scn2` also defines `@砕け散る` → both collide on `砕け散る@MyPack`, clobbering parameters, translations, and shaders!
- **Correct**: Disambiguate section names across extensions (e.g., `@ExEdit_Plus.anm2` uses `@砕け散る` while `@ExEdit_Plus.scn2` uses `@砕け散る(シーン)`).

### Pitfall 2: Encoding, Subfolder Depth, Forbidden `=` & Hot-Reload Limits

1. **Strict UTF-8 without BOM**: A UTF-8 BOM (`EF BB BF`) silently breaks the first header directive (`--track@`) or `[Language]`.
2. **Maximum 1-Level Subfolder**: `%AppData%\Script\` scans only root and **1st-level subfolders** (e.g., `Script\[Aul2Box_Pack]\@Aul2Box_Blur.anm2`); deeper folders are ignored.
3. **Avoid extra `=` in control labels/options**: `.aul2` is `Key=Value` INI; avoid `=` inside labels and dropdown item names.
4. **Clear Cache does NOT reload header directives**: `Edit -> Clear Cache` reloads Lua & HLSL code, **never** `--track@`/`--check@`/`--select@`/`--hide@` declarations — restart AviUtl2 after editing headers.
5. **Breaking `obj.getpixeldata` / `obj.putpixeldata` signatures**: AviUtl2 defaults to **`"rgba"`** (not v1 BGRA), 0-arg `getpixeldata()` returns nil, and 1-arg `putpixeldata(data)` errors; always write `local data, w, h = obj.getpixeldata("object", "rgba")` and `obj.putpixeldata("object", data, w, h, "rgba")`.

### Pitfall 3: AviUtl2 `luaJIT.dll` Sandbox Inventory

| API Group | Status | Notes |
|---|---|---|
| `os`, `debug`, **`ffi.C`** | **Removed / Disabled** | Stripped by the host so scripts cannot invoke arbitrary OS calls or native symbols |
| `require("ffi")` (structs/arrays/pointers) | **Available** | `ffi.cdef`, `ffi.new("float[?]", n)`, `ffi.cast("uint8_t*", data)`, `ffi.copy` work for zero-GC buffers |
| `bit`, `jit`, `jit.opt`, `jit.util`, `table.new`, `table.clear`, `string.buffer` | **Available** | Safely feature-probed by `aul2box.lua` (`B._HAS_*`) |
| Inline Script Control (`スクリプト制御`) | **Strict Sandbox** | Only `table`, `string`, `math` — no `require`/`ffi`/`io` |
| `require("mod")` path encoding | **UTF-8 → CP932** | Subfolder scripts loading root `aul2box.lua` must use the `obj.getinfo("script_path")` fallback loader |

### Pitfall 4: Zero-GC & Trace-Abort (NYI) Discipline in LuaJIT 2.1

1. **No anonymous closures (`BC_FNEW`) or temporary sub-tables inside hot loops**: hoist `table.sort` comparators to module scope and use `B.opt.SoAVec3`, `B.opt.Pool`, or `B.opt.FrameArena`.
2. **Cache globals/fields outside loops**: `local sin, cos, floor = math.sin, math.cos, math.floor` and `local tp = B.pga.transform_point`.
3. **Avoid per-frame `pairs()`, `table.insert()`, and `string.format()` inside inner loops**: prefer numeric `for i = 1, n`, `t[i] = v`, `B.opt.table_new` + `B.opt.table_clear`, and `B.opt.memo_hash(...)`.
4. **Eliminate unnecessary `obj.getpixeldata` / `obj.putpixeldata`**: each VRAM↔RAM stall costs **4.5–9 ms** at 1080p–4K. Write `--[[pixelshader@...]]` or call `@Aul2Box_Shader` / `.aux2` zero-copy pipelines with `B.opt.PingPong` + `B.opt.shader_pack.pack4..16`.
5. **Measure, don't guess**: use `B.opt.trace_audit.start()/report()` and `B.opt.readback_audit_start()/report()` during development.

### Pitfall 5: `NaN` / `±Inf` & Manual Slider Out-of-Range DoS

Users can type arbitrary numbers (or expression-generated `0/0`, `1/0`) into any trackbar input box:

- **Never clamp with `math.min` / `math.max` alone**: `NaN < lo` and `NaN > hi` are both `false`, allowing `NaN` to blow up pixels or loop counts!
- **Use negated comparisons** (or `B.clamp` / `B.safe_num`):
  ```lua
  local function safe_clamp(x, lo, hi, def)
      if type(x) ~= "number" or not (x >= lo and x <= hi) then
          if type(x) ~= "number" or x ~= x then return def end
          if x < lo then return lo end
          if x > hi then return hi end
          return def
      end
      return x
  end
  ```
- **Enforce hard upper caps** before allocating buffers (`<= 16384` canvas, `<= 4096` FX buffers) or entering particle/iteration loops.

### Pitfall 6: Strict HLSL 5.0 (`/WX /Ges /O3`) & FP16 Premultiplied Alpha

AviUtl2 compiles embedded shaders with `D3DCompile(..., Flags1 = 0x00048800)` = **`/WX` (warnings as errors) + `/Ges` + `/O3`** targeting `ps_5_0` / `cs_5_0`. **A single warning aborts shader loading!**

| Trap | Broken Code | Strict-Clean Fix |
|---|---|---|
| **`isnan()`/`isinf()` triggers `X3577`** | `isnan(v) \|\| isinf(v)` | IEEE-754 bitmask: `(asuint(v) & 0x7F800000u) == 0x7F800000u` |
| **Signed int division (`X3556`) / neg `pow` (`X3571`)** | `int q = idx / 4;` or `pow(x, p)` | Use **`uint`** for integer div/mod; guard `pow(max(x, 1e-6), p)` |
| **`normalize(0)` / `atan2(0,0)` yields NaN** | `normalize(v)`, `atan2(p.y, p.x)` | `(dot(v,v) > 1e-12) ? v * rsqrt(dot(v,v)) : float2(1,0)`; guard `x*x + y*y > 1e-12` |
| **Invalid pixel shader entry signature** | Custom `VS_OUT` or `SV_PrimitiveID` | `D3DReflect` accepts **only**: `(float4 pos : SV_Position) : SV_Target` or `(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target` |
| **Implicit `cbuffer` 16-byte padding mismatch** | `float a; float3 col;` (HLSL pads 3 floats, Lua array is packed!) | Declare scalar `float` fields or explicitly pad to 4-float groups before any `float4` |
| **Forgetting FP16 premultiplied alpha** | Applying contrast/gamma straight to `src.Sample(...).rgb` | **Un-premultiply** `rgb = p.rgb / max(a, 1e-5)` → grade → **re-premultiply** `return float4(rgb * a, a);` |

### Pitfall 7: Japanese-Base Short-Label + 4-Language `.aul2` Localization Convention

All 26 Aul2Box `@Aul2Box_*` bundles follow the **Japanese-Base Short-Label + 4-Language `.aul2`** pattern:

1. **Concise 2–5 character Japanese base labels**: AviUtl2's property inspector has a narrow label column where verbose base strings clip. Using crisp Japanese base `@Section` names and short parameter labels (e.g., `@パペット`, `方式`, `種類`, `強度`, `帯幅`) gives Japanese Default users zero-overhead ergonomics while keeping `.aup2` persistence keys compact and stable across every language.
2. **4-Language differential `.aul2` pack set**: Place `<Lang>.<Pack>.aul2` in `%AppData%\Language\` covering **`Default`**, **`简体中文`**, **`English`**, and **`한국어`** — UTF-8 without BOM, `;` comments only (never `#`), and a single `[Language]` section per file.
3. **`yyy::xxx` disambiguation prefix difference**:
   - Given `--track@r_rad:blur::半径,0,100,10,1`:
   - In **`[<CanonicalName>]`** (UI labels), write **only the text after the last `::`**: `半径=Blur Radius`
   - In **`[Tips.<CanonicalName>]`** (tooltips), write the **full prefixed key**: `blur::半径=Gaussian blur radius in pixels`
4. **`--label:` menu translations** belong in global **`[Effect]`** (e.g., `Aul2Box\ぼかし=Aul2Box\Blur & Bokeh`); there is no `[Script]` section.

### Pattern 8: Stackable `@` Multi-Section Pipelines (`B.bus.particle_pipe` & `B.bus.luma_cache_name`)

Rather than packing 60 controls into a monolithic script, decompose complex workflows into composable `@Section` pipelines modeled on `@Aul2Box_Particle.anm2` and `@Aul2Box_Mask.anm2`:

#### A. Stackable Modifier Chain on One Object (`B.bus.particle_pipe`)

An Emitter `@Section` seeds/resets state (with an optional `defer` flag) → arbitrary Modifier `@Sections` mutate `pipe.particles` in place → a Renderer `@Section` flushes once (`B.bus.particle_pipe` reuses tables via `table.clear` for 0 GC and caps at 256 entries):

```lua
-- Emitter section: reset=true clears in-place with zero GC
local function emit_stage(B, defer_draw, count)
    local pid = (obj.id ~= nil) and obj.id or (obj.layer or 1)
    local pipe = B.bus.particle_pipe(pid, obj.frame, true)
    pipe.count = count
    for i = 1, count do
        pipe.particles[i] = pipe.particles[i] or {}
        local p = pipe.particles[i]
        p.x, p.y, p.z, p.vx, p.vy = 0, 0, 0, (i - count * 0.5) * 4, -120
    end
    if not defer_draw then
        -- Standalone mode when Defer Composite is unchecked
        pipe.rendered = true
    end
end

-- Modifier section (e.g., @風と乱流): mutates pipe.particles for the same pid
local function wind_modifier(B, wind_x, dt)
    local pid = (obj.id ~= nil) and obj.id or (obj.layer or 1)
    local pipe = B.bus.particle_pipe(pid, obj.frame, false)
    for i = 1, pipe.count do
        local p = pipe.particles[i]
        p.vx = p.vx + wind_x * dt
        p.x  = p.x + p.vx * dt
    end
end
```

#### B. Zero-Copy Cross-Layer GPU Cache Handoff (`B.bus.luma_cache_name`)

A producer layer copies its VRAM texture into `cache:aul2_luma_1..16` and publishes metadata via `B.bus.set_luma`; downstream layers bind that cache directly as `t1` in `obj.pixelshader` with **0 CPU pixel readbacks**:

```lua
-- Producer (e.g., @輝度マップ保存)
local function save_luma_slot(B, slot, chan_idx)
    local cache_key = B.bus.luma_cache_name(slot) -- "cache:aul2_luma_1" .. "cache:aul2_luma_16"
    obj.copybuffer(cache_key, "object")
    B.bus.set_luma(slot, {
        channel = chan_idx,
        w = obj.w, h = obj.h,
        frame = obj.frame,
        valid = true,
    })
end

-- Consumer (e.g., @ハーフトーン抜)
local function sample_luma_slot(B, slot, shader_name, consts)
    local meta = B.bus.get_luma(slot)
    if meta and meta.valid then
        local cache_key = B.bus.luma_cache_name(slot)
        obj.pixelshader(shader_name, "object", { "object", cache_key }, consts, "copy", "clamp")
    end
end
```

---

## 3. 6 Runnable Production Templates

> Save any of the 6 templates below into `C:\ProgramData\aviutl2\Script\` (or portable `data\Script\`). All 6 pass live `luaJIT.dll` syntax checks (via `$env:AVIUTL2_DIR`) and strict Windows SDK `fxc.exe /WX /Ges /O3` verification (**0 errors, 0 warnings**).

### Template 1: Minimal Adaptive-UI Animation Filter (`Demo_AdaptiveGrade.anm2`)

Demonstrates `--filter` compatibility, `--hide@` conditional UI, negated-comparison NaN clamping, and premultiplied FP16 un-premultiply/re-premultiply HLSL.

```lua
--information:Demo_AdaptiveGrade v1.0 — Adaptive UI & NaN-Safe Animation Filter Template
--label:Aul2Box_Demo\Basic
--filter
--select@mode:Mode=0,Exposure & Contrast=0,Vignette=1
--track@gain:Exposure Gain,0,400,100,0.5
--track@contrast:Contrast,20,300,100,1
--track@vig_str:Vignette Strength,0,100,40,1
--track@vig_rad:Vignette Radius,10,150,75,1
--check@clamp_hdr:Clamp to SDR,false
--hide@gain:mode~=0
--hide@contrast:mode~=0
--hide@vig_str:mode~=1
--hide@vig_rad:mode~=1

--[[pixelshader@ps_grade:
Texture2D src : register(t0);

cbuffer constant0 : register(b0) {
    float mode;
    float gain;
    float contrast;
    float clampHdr;
    float vigStr;
    float vigRad;
    float width;
    float height;
};

bool is_nonfinite(float v) {
    return (asuint(v) & 0x7F800000u) == 0x7F800000u;
}

float3 sanitize3(float3 v) {
    return float3(
        is_nonfinite(v.x) ? 0.0 : v.x,
        is_nonfinite(v.y) ? 0.0 : v.y,
        is_nonfinite(v.z) ? 0.0 : v.z
    );
}

float4 ps_grade(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target {
    int3 coord = int3(int(pos.x), int(pos.y), 0);
    float4 p = src.Load(coord);
    float a = is_nonfinite(p.a) ? 0.0 : saturate(p.a);
    float invA = (a > 1e-5) ? (1.0 / a) : 0.0;
    float3 rgb = sanitize3(p.rgb) * invA;

    if (mode < 0.5) {
        rgb = (rgb - 0.5) * contrast + 0.5;
        rgb *= gain;
    } else {
        float2 d = (uv - 0.5) * 2.0;
        float aspect = (height > 0.5) ? (width / height) : 1.0;
        d.x *= aspect;
        float r = length(d);
        float mask = 1.0 - smoothstep(vigRad * 0.5, max(vigRad, 0.05), r) * vigStr;
        rgb *= saturate(mask);
    }

    rgb = max(rgb, 0.0);
    if (clampHdr > 0.5) {
        rgb = min(rgb, 1.0);
    }
    return float4(rgb * a, a);
}
]]

local function safe_clamp(x, lo, hi, def)
    if type(x) ~= "number" or not (x >= lo and x <= hi) then
        if type(x) ~= "number" or x ~= x then
            return def
        end
        if x < lo then return lo end
        if x > hi then return hi end
        return def
    end
    return x
end

local m_val   = math.floor(safe_clamp(mode, 0, 1, 0) + 0.5)
local g_val   = safe_clamp(gain, 0, 400, 100) * 0.01
local c_val   = safe_clamp(contrast, 20, 300, 100) * 0.01
local v_str   = safe_clamp(vig_str, 0, 100, 40) * 0.01
local v_rad   = safe_clamp(vig_rad, 10, 150, 75) * 0.01
local hdr_c   = (clamp_hdr == true or clamp_hdr == 1) and 1.0 or 0.0
local w       = math.max(1, math.floor(safe_clamp(obj.w, 1, 16384, 1)))
local h       = math.max(1, math.floor(safe_clamp(obj.h, 1, 16384, 1)))

obj.pixelshader("ps_grade", "object", "object", {
    m_val, g_val, c_val, hdr_c,
    v_str, v_rad, w, h
}, "copy")
```

---

### Template 2: Zero-Allocation Multi-Pass GPU Pipeline via `aul2box` + `@Aul2Box_Shader` (`Demo_MultiPassGlow.anm2`)

Chains `B.jimenez_bloom`, `B.opt.PingPong`, `B.opt.shader_pack.pack4/pack12`, and cross-script `@Aul2Box_Shader.anm2` shaders with **0 CPU readbacks** and **0 per-frame table allocations**.

```lua
--information:Demo_MultiPassGlow v1.0 — Zero-Alloc Multi-Pass GPU Filter Template via B.opt.PingPong
--label:Aul2Box_Demo\GPU Pipeline
--filter
--track@bloom_int:Bloom Intensity,0,300,85,1
--track@bloom_th:Bloom Threshold,0,400,80,1
--track@cas_str:CAS Sharpen,0,100,35,1
--track@ev:Exposure EV,-4,4,0,0.05
--select@tm_mode:Tone Map=0,AgX Standard=0,Khronos PBR Neutral=1,ACES Filmic=2,Off=4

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
if not B or not B.has_shader() then return end

local w = B.clamp(math.floor(B.safe_num(obj.w, 1)), 1, 16384)
local h = B.clamp(math.floor(B.safe_num(obj.h, 1)), 1, 16384)
local b_int = B.clamp(bloom_int, 0, 300) * 0.01
local b_th  = B.clamp(bloom_th, 0, 400) * 0.01
local c_str = B.clamp(cas_str, 0, 100) * 0.01
local ev_v  = B.clamp(ev, -4.0, 4.0)
local tm_v  = math.floor(B.clamp(tm_mode, 0, 4) + 0.5)

-- Reuse module-level PingPong scheduler and constant packers for 0 per-frame GC
local pp = B.opt.PingPong("cache:demo_pp0", "cache:demo_pp1")
local sp = B.opt.shader_pack

-- Pass 1: Jimenez 13-Tap Anti-Flicker Bloom (writes to object)
if b_int > 1e-4 then
    B.jimenez_bloom("object", "object", {
        w = w, h = h,
        threshold = b_th,
        soft_knee = 0.5,
        intensity = b_int,
        levels = 4,
    })
end

pp:begin("object")

-- Pass 2: AMD FidelityFX CAS Contrast-Adaptive Sharpening (zero-alloc pack4)
if c_str > 1e-4 then
    pp:pixelshader(
        "cas_sharpen@FrontierVFX@Aul2Box_Shader",
        sp.pack4(w, h, c_str, 1.0),
        "copy", "clamp"
    )
end

-- Pass 3: AgX / PBR Neutral / ACES Tone Mapping directly back into "object"
pp:finish_into(
    "tonemap_color@CinematicPost@Aul2Box_Shader",
    "object",
    sp.pack12(
        tm_v, ev_v, 0.0, 0.0,
        1.0,  0.0,  1.0, 0.0,
        0.0,  0.0,  1.0, 0.0
    ),
    "copy", "clamp"
)
```

---

### Template 3: Strict Inline HLSL 5.0 Shader (`Demo_StrictHLSL_ChromaVignette.anm2`)

Showcases `fxc.exe /WX /Ges /O3` zero-warning HLSL: IEEE-754 bitmask finiteness checks, `safe_dir`/`safe_atan2`, `uint` division, premultiplied FP16 chromatic dispersion, and 4-float `cbuffer` alignment.

```lua
--information:Demo_StrictHLSL_ChromaVignette v1.0 — Strict HLSL 5.0 (/WX /Ges /O3) & FP16 Premul Alpha Template
--label:Aul2Box_Demo\HLSL Shader
--filter
--track@ca_px:Radial CA (px),0,40,6,0.1
--track@swirl_deg:Edge Swirl (deg),-45,45,0,0.5
--track@rings:Quantize Steps,0,32,0,1
--color@tint:Edge Tint,0x38bdf8

--[[pixelshader@ps_strict_fx:
Texture2D src : register(t0);
SamplerState smp : register(s0);

// Strictly packed in 4-float (16-byte) groups to prevent implicit padding drift
cbuffer constant0 : register(b0) {
    float width;
    float height;
    float caPx;
    float swirlRad;
    float rings;
    float tintR;
    float tintG;
    float tintB;
};

bool is_bad_f32(float v) {
    // IEEE-754 bitmask NaN/Inf check avoids X3577 under /WX /O3
    return (asuint(v) & 0x7F800000u) == 0x7F800000u;
}

float4 sanitize_premul(float4 c) {
    float a = is_bad_f32(c.a) ? 0.0 : saturate(c.a);
    float r = is_bad_f32(c.r) ? 0.0 : max(c.r, 0.0);
    float g = is_bad_f32(c.g) ? 0.0 : max(c.g, 0.0);
    float b = is_bad_f32(c.b) ? 0.0 : max(c.b, 0.0);
    return float4(r, g, b, a);
}

float2 safe_dir(float2 v) {
    float len2 = dot(v, v);
    return (len2 > 1e-12) ? (v * rsqrt(len2)) : float2(1.0, 0.0);
}

float safe_atan2(float y, float x) {
    return ((x * x + y * y) > 1e-12) ? atan2(y, x) : 0.0;
}

float4 ps_strict_fx(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target {
    float2 invRes = float2(1.0 / max(width, 1.0), 1.0 / max(height, 1.0));
    float2 p = uv - 0.5;
    float r = length(p);
    float ang = safe_atan2(p.y, p.x) + swirlRad * r * r;
    float2 uvRot = float2(cos(ang), sin(ang)) * r + 0.5;

    // Sample premultiplied RGB channels radially without dark fringe bleeding
    float2 dir = safe_dir(p) * (caPx * r) * invRes;
    float4 cR = sanitize_premul(src.Sample(smp, uvRot + dir));
    float4 cG = sanitize_premul(src.Sample(smp, uvRot));
    float4 cB = sanitize_premul(src.Sample(smp, uvRot - dir));

    float a = saturate((cR.a + cG.a + cB.a) * (1.0 / 3.0));
    if (a <= 1e-5) {
        return float4(0.0, 0.0, 0.0, 0.0);
    }

    // Un-premultiply -> color math -> re-premultiply
    float3 rgb = float3(
        (cR.a > 1e-5) ? (cR.r / cR.a) : 0.0,
        (cG.a > 1e-5) ? (cG.g / cG.a) : 0.0,
        (cB.a > 1e-5) ? (cB.b / cB.a) : 0.0
    );

    // Unsigned integer math avoids signed division warning X3556
    uint steps = uint(max(rings, 0.0));
    if (steps >= 2u) {
        uint denom = steps - 1u;
        float fDenom = float(denom);
        float3 q = floor(saturate(rgb) * fDenom + 0.5) / fDenom;
        rgb = q;
    }

    // Subtle edge tint
    float edgeW = saturate(r * 1.41421356);
    float3 tintCol = float3(tintR, tintG, tintB);
    rgb = lerp(rgb, rgb * (0.65 + 0.70 * tintCol), edgeW * edgeW * 0.5);

    return float4(max(rgb, 0.0) * a, a);
}
]]

local function safe_num(v, lo, hi, def)
    if type(v) ~= "number" or v ~= v then return def end
    if v < lo then return lo end
    if v > hi then return hi end
    return v
end

local w = math.max(1, math.floor(safe_num(obj.w, 1, 16384, 1)))
local h = math.max(1, math.floor(safe_num(obj.h, 1, 16384, 1)))
local ca = safe_num(ca_px, 0, 40, 6)
local sw = safe_num(swirl_deg, -45, 45, 0) * (math.pi / 180.0)
local rg = math.floor(safe_num(rings, 0, 32, 0) + 0.5)
local col = math.floor(safe_num(tint, 0, 0xFFFFFF, 0x38bdf8))
local tr = (math.floor(col / 65536) % 256) / 255.0
local tg = (math.floor(col / 256) % 256) / 255.0
local tb = (col % 256) / 255.0

obj.pixelshader("ps_strict_fx", "object", "object", {
    w, h, ca, sw,
    rg, tr, tg, tb
}, "copy", "clamp")
```

---

### Template 4: Twist-Free 3D Ribbon Object via `B.pga` + `B.bishop_frame` (`Demo_PGABishopRibbon.obj2`)

Combines closed-loop Wang double-reflection Bishop RMF, 3D PGA Motor `B.pga.sclerp` rigid pose interpolation, Oklab color interpolation, and zero-GC `B.opt.poly_batch` quad submission (**0 warnings** in `perfopt_cli.py`).

```lua
--information:Demo_PGABishopRibbon v1.0 — Twist-Free 3D Ribbon Object via B.pga + B.bishop_frame
--label:Aul2Box_Demo\3D Geometry
--track@radius:Knot Radius,40,600,220,1
--track@ribbon_w:Ribbon Width,4,120,28,0.5
--track@segs:Segments,16,256,96,1
--track@twist_turns:PGA Twist Turns,-4,4,1,0.1
--track@rot_speed:Spin Speed (deg/s),-360,360,45,1
--color@col_a:Start Color,0x38bdf8
--color@col_b:End Color,0xf472b6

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
if not B then return end

local sin, cos = math.sin, math.cos
local two_pi   = math.pi * 2.0

local R     = B.clamp(radius, 40, 600)
local halfW = B.clamp(ribbon_w, 4, 120) * 0.5
local N     = math.floor(B.clamp(segs, 16, 256) + 0.5)
local turns = B.clamp(twist_turns, -4, 4)
local spd   = B.clamp(rot_speed, -360, 360)
local t_sec = B.safe_num(obj.time, 0.0)

-- 1. Build closed 3D trefoil knot centerline
local pts = B.opt.table_new(N, 0)
for i = 1, N do
    local u = ((i - 1) / N) * two_pi
    local px = (sin(u) + 2.0 * sin(2.0 * u)) * (R * 0.38)
    local py = (cos(u) - 2.0 * cos(2.0 * u)) * (R * 0.38)
    local pz = -sin(3.0 * u) * (R * 0.35)
    pts[i] = { px, py, pz }
end

-- 2. Closed Wang double-reflection Bishop RMF (includes holonomy twist closure)
local frames = B.bishop_frame(pts, true, { 0.0, 1.0, 0.0 })

-- 3. Global 3D PGA Motor screw-interpolated rigid pose
local m_start = B.pga.from_trs(0, 0, 0, 15, t_sec * spd, 0)
local m_end   = B.pga.from_trs(0, 0, 0, 35, t_sec * spd + 120, 20)
local m_pose  = B.pga.sclerp(m_start, m_end, 0.5 + 0.5 * sin(t_sec * 0.8))

-- 4. Perceptually uniform Oklab tint + zero-GC batched quad submission
local r1, g1, b1 = B.hex_to_rgb(col_a)
local r2, g2, b2 = B.hex_to_rgb(col_b)
local lr, lg, lb = B.oklab_lerp(r1, g1, b1, r2, g2, b2, 0.5 + 0.5 * sin(t_sec * 1.2))
obj.load("figure", "四角形", B.rgb_to_hex(lr, lg, lb), 64)

local batch = B.opt.poly_batch(N)
batch:begin(obj.w, obj.h)

local transform_point = B.pga.transform_point
for i = 1, N do
    local j = (i < N) and (i + 1) or 1
    local p0, p1 = pts[i], pts[j]
    local f0, f1 = frames[i], frames[j]

    local a0 = ((i - 1) / N) * two_pi * turns
    local a1 = (i / N) * two_pi * turns
    local c0, s0 = cos(a0), sin(a0)
    local c1, s1 = cos(a1), sin(a1)

    local n0x = (f0.r[1] * c0 + f0.s[1] * s0) * halfW
    local n0y = (f0.r[2] * c0 + f0.s[2] * s0) * halfW
    local n0z = (f0.r[3] * c0 + f0.s[3] * s0) * halfW

    local n1x = (f1.r[1] * c1 + f1.s[1] * s1) * halfW
    local n1y = (f1.r[2] * c1 + f1.s[2] * s1) * halfW
    local n1z = (f1.r[3] * c1 + f1.s[3] * s1) * halfW

    local x0, y0, z0 = transform_point(m_pose, p0[1] - n0x, p0[2] - n0y, p0[3] - n0z)
    local x1, y1, z1 = transform_point(m_pose, p0[1] + n0x, p0[2] + n0y, p0[3] + n0z)
    local x2, y2, z2 = transform_point(m_pose, p1[1] + n1x, p1[2] + n1y, p1[3] + n1z)
    local x3, y3, z3 = transform_point(m_pose, p1[1] - n1x, p1[2] - n1y, p1[3] - n1z)

    local u0 = (i - 1) / N
    local u1 = i / N
    batch:quad(x0, y0, z0, x1, y1, z1, x2, y2, z2, x3, y3, z3, u0, 0, u0, 1, u1, 1, u1, 0)
end

batch:flush(1.0)
```

---

### Template 5: AE Matrix-Exponential Physical Spring Track (`Demo_AESpring.tra2`)

Uses `B.spring.unit_step` (exact 2×2 matrix-exponential analytical solution) and `B.spring.ae_influence_to_bezier` for 100% scrubbing-deterministic springs and AE keyframe velocity curves.

```lua
--information:Demo_AESpring v1.0 — AE Matrix-Exponential Physical Spring Track Template via B.spring
--label:Aul2Box_Demo\Motion Tracks
--speed:0,0
--param:Curve Mode/select/2nd-Order Spring (Matrix Exp)=0/AE Velocity Influence Bezier=1,0
--param:Natural Freq f (Hz) or Out Influence (%),2.5
--param:Damping zeta or In Influence (%),0.45
--param:Response r or Endpoint Smooth (0-1),0.0
--param:Span Entire Object (Ignore Midpoints)/check,0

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
local mode, p1, p2, p3, span_all = obj.getpoint("param")

local function snum(v, lo, hi, def)
    local n = tonumber(v)
    if type(n) ~= "number" or n ~= n then return def end
    if n < lo then return lo end
    if n > hi then return hi end
    return n
end

local num = obj.getpoint("num") or 2
if num < 2 then return obj.getpoint(0) or 0.0 end

local is_span = (snum(span_all, 0, 1, 0) >= 0.5)
local idx, frac
if is_span then
    local t_now = obj.getpoint("time") or 0.0
    local t0    = obj.getpoint("time", 0) or 0.0
    local t1    = obj.getpoint("time", num - 1) or 1.0
    local dur   = math.max(t1 - t0, 1e-6)
    idx  = 0
    frac = snum((t_now - t0) / dur, 0.0, 1.0, 0.0)
else
    local raw_i = obj.getpoint("index") or 0.0
    idx  = math.floor(raw_i)
    if idx < 0 then idx = 0 end
    if idx > num - 2 then idx = num - 2 end
    frac = snum(raw_i - idx, 0.0, 1.0, 0.0)
end

local v0 = obj.getpoint(idx) or 0.0
local v1 = obj.getpoint(is_span and (num - 1) or (idx + 1)) or v0
local m  = math.floor(snum(mode, 0, 1, 0) + 0.5)

local u = frac
if B and B.spring then
    if m == 0 then
        -- Unconditionally stable analytical 2x2 matrix exponential; 0 drift when scrubbing
        local freq = snum(p1, 0.1, 20.0, 2.5)
        local zeta = snum(p2, 0.05, 4.0, 0.45)
        local resp = snum(p3, -2.0, 4.0, 0.0)
        u = B.spring.unit_step(frac, freq, zeta, resp, true)
    else
        -- After Effects Keyframe Velocity (Influence / Speed) -> cubic Bezier
        local out_inf = snum(p1, 1.0, 100.0, 65.0)
        local in_inf  = snum(p2, 1.0, 100.0, 65.0)
        local x1, y1, x2, y2 = B.spring.ae_influence_to_bezier(in_inf, 0.0, out_inf, 0.0, 1.0, 1.0)
        u = B.spring.bezier_eval_vel(frac, x1, y1, x2, y2)
    end
end

return v0 + (v1 - v0) * u
```

---

### Template 6: 2D MLS-MPM 4-Material Continuum Physics Object (`Demo_MLS_MPM.obj2`)

Demonstrates Liquid/Jelly/Snow/Sand continuum physics via `B.mpm`, isolated per `obj.effect_id` with explicit `B.mpm.destroy` cleanup on parameter change to guarantee 0 handle leaks.

> **Performance Note**: This template runs on the CPU AVX2 kernel (`aul2box_core.mod2`). For 65,536-particle 600+ FPS zero-readback GPU simulation at 1080p/4K, call `obj.module("ParticleFX").prepare_mpm_2d(...)` + `obj.effect("ParticleFX::Dispatch", "token", tok)`.

```lua
--information:Demo_MLS_MPM v1.0 — 2D MLS-MPM 4-Material Continuum Physics Object via B.mpm
--label:Aul2Box_Demo\Physics
--track@canvas_w:Canvas Width,128,1920,640,16
--track@canvas_h:Canvas Height,128,1080,360,16
--select@mat_id:Material=1,Liquid=0,Jelly=1,Snow=2,Sand=3
--track@grid_res:Grid Res,32,192,96,8
--track@max_p:Max Particles,500,32000,4000,500
--track@grav_y:Gravity Y,-30,30,9.8,0.2
--track@young:Young Modulus,100,200000,14000,200
--track@draw_rad:Particle Radius,1,10,3.0,0.2
--color@col_left:Left Block Color,0x38bdf8
--color@col_right:Right Block Color,0xf472b6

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
if not B or not B.mpm or not B.mpm.available() then
    obj.setfont("Segoe UI", 28, 0, 0xffffff)
    obj.load("text", "Requires Script\\aul2box_core.mod2 for 2D MLS-MPM")
    return
end

local cw   = math.floor(B.clamp(canvas_w, 128, 1920) + 0.5)
local ch   = math.floor(B.clamp(canvas_h, 128, 1080) + 0.5)
local mat  = math.floor(B.clamp(mat_id, 0, 3) + 0.5)
local gres = math.floor(B.clamp(grid_res, 32, 192) + 0.5)
local mp   = math.floor(B.clamp(max_p, 500, 32000) + 0.5)
local gy   = B.clamp(grav_y, -30.0, 30.0)
local E_y  = B.clamp(young, 100.0, 200000.0)
local rad  = B.clamp(draw_rad, 1.0, 10.0)
local frm  = math.max(0, math.floor(B.safe_num(obj.frame, 0)))

-- Cache simulation handle per effect_id and explicitly destroy on parameter change
_G._DEMO_MPM_POOL = _G._DEMO_MPM_POOL or {}
local key = tostring(obj.effect_id or obj.id or obj.layer or 0)
local sig = string.format("%d|%d|%d|%d|%d", mat, gres, mp, col_left or 0, col_right or 0)
local ent = _G._DEMO_MPM_POOL[key]

if not ent or ent.sig ~= sig then
    if ent and ent.h then
        B.mpm.destroy(ent.h)
    end
    local h = B.mpm.create(gres, mp)
    if not h then return end

    -- Call core.mpm_add_rect directly for exact 0..255 RGB bytes (or use B.mpm.add_image)
    local core = B.core()
    local r1, g1, b1 = B.rgb_from_int(col_left or 0x38bdf8)
    local r2, g2, b2 = B.rgb_from_int(col_right or 0xf472b6)
    local spacing = 0.012
    core.mpm_add_rect(h, 0.16, 0.22, 0.42, 0.52, mat, r1, g1, b1,  1.6, -0.3, spacing)
    core.mpm_add_rect(h, 0.58, 0.22, 0.84, 0.52, mat, r2, g2, b2, -1.6, -0.3, spacing)

    ent = { h = h, sig = sig }
    _G._DEMO_MPM_POOL[key] = ent
end

-- Deterministic stepping with internal periodic snapshots for arbitrary scrubbing
B.mpm.step(ent.h, frm, 8, 0.0, gy, E_y, 0.22, 0.025, 0.0075, 35.0)

-- Create canvas and rasterize
obj.setoption("drawtarget", "tempbuffer", cw, ch)
obj.clearbuffer("tempbuffer", cw, ch)
obj.copybuffer("object", "tempbuffer")
local pdata, pw, ph = obj.getpixeldata("object", "rgba")
if pdata and pw and ph then
    B.mpm.render(ent.h, pdata, pw, ph, rad)
    obj.putpixeldata("object", pdata, pw, ph, "rgba")
end
```

---

## 4. Offline Validation, Shader Compilation & Packaging Workflow

Run these portable checks from the repository root in Windows PowerShell before launching AviUtl2 (set `$env:AVIUTL2_DIR` to your AviUtl2 installation folder if it is not in the default location):

### Step 1: Unified Verification & Sync Audit (`Tools/verify_all.py` & `Tools/au2_sync_check.py`)

```powershell
# Run the complete verification suite: Script2 directives, UTF-8/LF hygiene,
# Windows SDK fxc.exe /WX /Ges /O3 compilation of all 288 Script2 HLSL shaders,
# live luaJIT.dll syntax checks, .aul2 lint, and PE hardening checks
python Tools/verify_all.py

# Verify cross-file manifest counts, .aul2 synchronization, and documentation consistency
python Tools/au2_sync_check.py
```

### Step 2: `Tools/perfopt_cli.py` Performance, HLSL & Binary Hardening Audit

```powershell
# Parallel audit for LuaJIT GC/NYI, NaN safety, UTF-8 BOM, readbacks & HLSL
python Tools/perfopt_cli.py audit-scripts "Script" --jobs 8

# Audit all 10 native x64 binaries (PE hardening, /MT CRT, AVX2 isolation & DXBC count)
python Tools/perfopt_cli.py audit-binaries "Plugin"

# Preview and apply safe automated fixes (outputs strict UTF-8 without BOM)
python Tools/perfopt_cli.py fix --dry-run "MyPack"
python Tools/perfopt_cli.py fix --apply "MyPack"

# Generate Markdown health & performance report
python Tools/perfopt_cli.py report "MyPack" -o mypack_audit.md
```

### Step 3: Live `luaJIT.dll` Syntax Verification (Portable via `$env:AVIUTL2_DIR`)

Catches LuaJIT 2.1 compiler constraints (200-local limit, `goto` scope rules, syntax errors) with 100% fidelity against the exact runtime shipped by AviUtl2:

```powershell
$env:AVIUTL2_DIR = "C:\Program Files\AviUtl2"  # Adjust to your AviUtl2 folder (containing luaJIT.dll)
python -c "import ctypes, os, sys; dll=os.path.join(os.environ['AVIUTL2_DIR'],'luaJIT.dll'); lj=ctypes.CDLL(dll); lj.luaL_newstate.restype=ctypes.c_void_p; lj.luaL_loadbuffer.argtypes=[ctypes.c_void_p,ctypes.c_char_p,ctypes.c_size_t,ctypes.c_char_p]; lj.luaL_loadbuffer.restype=ctypes.c_int; L=lj.luaL_newstate(); raw=open(sys.argv[1],'rb').read(); rc=lj.luaL_loadbuffer(L,raw,len(raw),b'@check'); print('PASS' if rc==0 else f'FAIL rc={rc}'); sys.exit(rc)" "MyPack/Demo_PGABishopRibbon.obj2"
```

### Step 4: Unified CMake + Ninja Native Build (`Tools/build_all.ps1`)

Zero hardcoded paths — auto-discovers Visual Studio 2022/2026 (`vswhere.exe`), Windows SDK `fxc.exe`, CMake, and Ninja to build all **10** native x64 binaries and run CTest:

```powershell
# Full parallel Release build (stages aul2box_core.mod2 + 9 .aux2 plugins)
.\Tools\build_all.ps1

# Build and execute the native CTest verification suite
.\Tools\build_all.ps1 -RunTests

# Incremental rebuild of a single plugin target
.\Tools\build_all.ps1 -Target CompKit
```

### Step 5: VS Code LuaLS Autocomplete Setup (`Tools/LuaLS/`)

Aul2Box ships Lua Language Server (`LuaLS` / `sumneko.lua`) type annotations in `Tools/LuaLS/` covering the AviUtl2 `obj.*` runtime, all **25** sections of `aul2box.lua` (`B.*`), all **211** `aul2box_core.mod2` native functions, and all **9** `.aux2` script modules.

Add a `.luarc.json` file to your script project root (or open the Aul2Box repository directly in VS Code):

```json
{
  "$schema": "https://raw.githubusercontent.com/LuaLS/vscode-lua/master/setting/schema.json",
  "runtime.version": "LuaJIT",
  "workspace.library": [
    "Tools/LuaLS"
  ],
  "diagnostics.globals": [
    "obj"
  ]
}
```

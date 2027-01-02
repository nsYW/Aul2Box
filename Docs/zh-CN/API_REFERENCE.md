# Aul2Box 扩展函数库完整参考手册

## Tier 1：推荐默认入口（`aul2.wrap(obj)` 非侵入式增强，零锁定）

第三方脚本推荐优先通过 `Script/aul2_sdk.lua` 接入。只需两行即可将 Aul2Box 能力无缝融合到 AviUtl2 原生 `obj.*`；未安装 Aul2Box 时自动退回原生 `obj` 与纯 Lua 确定性算法，实现 **零锁定（Zero Lock-In）**：

```lua
local ok, aul2 = pcall(require, "aul2_sdk")
local obj = ok and aul2.wrap(obj) or obj
-- 可选透传加速：local obj = ok and aul2.wrap(obj, { accelerate = true }) or obj

if obj.blur then
    obj:blur(24)
    obj:glow({ intensity = 1.2, radius = 20 })
else
    obj.effect("ぼかし", "範囲", 24)
end
```

- **绑定到 `obj:` 的全部方法**（均保留原有 `obj.draw` / `obj.effect` / `obj.ox` 等读写语义，可用 `aul2.unwrap(obj)` 取回原对象）：
  - **高速滤镜与统计**：`obj:blur(radius[, opts])` · `obj:glow([opts])` · `obj:outline([opts])` · `obj:chromakey([opts])` · `obj:noise([opts])` · `obj:resize([opts])` · `obj:stats([alpha_threshold])`
  - **零 GC 批处理**：`obj:quads([capacity])`（`:add` / `:add_rect` / `:flush`）
  - **统一 3D 场景与编辑视角同步**：`obj:camera()` · `obj:light([slot])` · `obj:project(wx, wy, wz[, cam])`
  - **共享音频与节拍**：`obj:audio_level([band, source, layer])` · `obj:bpm([source, layer])`
  - **同帧零拷贝缓存与乒乓管线**：`obj:publish(slot[, src])` · `obj:read(slot[, dst])` · `obj:pingpong([buf_a, buf_b])`
- **可选 `{ accelerate = true }`**：透明拦截标准 `obj.effect("ぼかし" / "発光" / "縁取り" / "クロマキー" / "ノイズ", ...)`（符合阈值与参数约束时走原生 GPU 加速，否则回退宿主）以及编辑模式下的 `obj.getoption("camera_param")` 视角同步。
- **确定性数学与共享引擎门面**：
  - `aul2.math`：`clamp` · `lerp` · `smoothstep` · `rand01` · `ease` · `bezier_lut` · `fbm3` · `quat`
  - `aul2.engine`：`path` · `field93` · `cloner` · `mask` · `vector` · `warp_core` · `fluid_field` · `track` · `time_delay` · `mod` · `scene3d`

---

## Tier 2：常用工具库（`B.common` 24 个函数 + 12 个快捷分组）

需要更细粒度的算法或着色器控制时，直接加载 `local B = require("aul2box")`，使用 `B.common` 的 24 个常用函数，或从 `B.api` 的 48 个分组中选择操作。12 个高频组也可直接写成 `B.组名`。原有 Lua 函数和全部 **340** 个原生方法继续可用。

单次绘制用 `obj.draw(...)`，轻型效果用 `obj.effect(...)`。需要批量绘制时，在 `local B = require("aul2box")` 后使用 `local obj = B.bind(obj)`。绑定保留这两个宿主函数，处理多面 `drawpoly` 和采样设置。单次着色器调用也保持直连。`B.unbind(obj)` 取回原对象。原生写入不完整时会报错，防止同一帧重复绘制。

六个 `vm_*` 批处理入口使用 C++20，运行时选择 AVX2 或 SSE2。脚本继续由宿主执行，加载共享库不改变 JIT 参数。可用 `B.motion("batch", ...)` 批量计算缓动。`B.render.effect(obj, name, ...)` 供辉光和大核模糊显式调用。模糊范围从 16 起尝试原生处理，偏心放射模糊从 40 起，还需通过画面尺寸和参数检查。

开启相机后，Mesh3D 可绘制单物件的 `obj.draw` 和带纹理或顶点色的 `obj.drawpoly`。广告牌模式 1、2、3 分别抵消水平转向、水平和俯仰转向、全部相机旋转。单张图片、单个三角形或四边形支持 13 种画面混合。同批特殊混合支持正对相机的平面、可确认分离的拼贴和独立的异深度批次。异深度批次最多支持 128 个三角形或 64 个四边形。投影范围互不重叠的三角形可一次绘制，其余批次由 GPU 逐像素排序。相机转动时，普通共面媒体按时间轴图层叠放，图层编号较大的在前。同一层内后画的在前。物件有实际深度差时按远近遮挡。嵌套组内经过分割且无法确认深度顺序的物件仍由宿主绘制。共面重叠处的颜色可能与宿主不同。

以下示例可分别放在图像效果中。高斯半径表示标准差，单位为像素。方向模糊用角度和像素长度，漩涡强度用度数，半径为画面高度的百分比乘以 0.5。传入零强度可保持原图。

```lua
local B = require("aul2box")
B.blur("gaussian", {radius=20})
B.blur("motion", {angle=45, length=50})
B.warp("vortex", {strength=80})
```

图片和图层会复制到指定缓存，返回缓存名、宽和高，失败返回 `nil`。图层编号从 1 开始，读取当前帧原素材，跳过附加效果。要同时使用多张图，分别指定缓存名。

```lua
local B = require("aul2box")
local texture, w, h = B.source("layer", 3, "tone")
local image = B.source("image", "D:/texture.png", "paper")
if texture then
    B.composite("laplacian", "object", "object", texture, {})
end
```

模块名可用下列短名。`capabilities` 查询能力，`status` 查询提交令牌，`clear` 只调用指定模块的 `clear_cache`。模块或方法缺失时返回 `nil` 和原因。无效的操作名会报错。原生操作保留原参数顺序和多返回值，`prepare_*` 只准备请求。

`core` · `gfx` · `audio` · `mesh3d` · `particlefx` · `smartfx` · `perfopt` · `colorio` · `compkit` · `textvec`

```lua
local B = require("aul2box")
local caps, err = B.api.module("capabilities", "gfx")
local r, g, b = B.color("from_hex", 0xff8040)
local t = B.common.saturate(0.5)
local u = B.motion("preset", 3, t, 0, 1, 1)
```

<details>
<summary>Tier 3：高级全量目录（24 个 <code>B.common</code> + 48 组 <code>B.api</code> / 340 原生导出）</summary>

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

## 旧版接口编号索引

> 以下索引保留 v1.0.0 的编号。RC4 新增 2 份脚本、7 个菜单入口和 2 个原生导出，详见[迁移与验证说明](CLASSIC_COMPATIBILITY.md)。

> [English](../en/API_REFERENCE.md) | **简体中文** | [日本語](../ja/API_REFERENCE.md) | [한국어](../ko/API_REFERENCE.md) | [项目主页](../../README.zh-CN.md) | [用户说明书](USER_MANUAL.md) | [脚本开发指南](SCRIPT_AUTHORING_GUIDE.md) | [GitHub](https://github.com/nsYW/Aul2Box)
>
> 本文档为 **Aul2Box (`_Aul2Box_AviUtl2`)** 的全量开发者参考手册，涵盖四大权威编程接口：
> 1. **`Script/aul2box.lua`**（`local B = require("aul2box")`）全 **25 分区 / 271 个顶层符号** LuaJIT 2.1 函数库（含零 GC `B.opt`、`B.bus`、`B.caps`、`B.harmony`、`B.utf8`、`B.time`、`B.poly` 以及全新 2D 数学/贝塞尔/SDF/光谱混色/布局/原生封装体系 `B.vec2`、`B.mat2d`、`B.mat3`、`B.aabb2`/`B.obb2`/`B.rect`、`B.bezier2`、`B.hobby_curve`、`B.sdf`、`B.mixbox`、`B.oklch_gamut_clip`、`B.blend2d`、`B.layout2d`、`B.geom2d_extra`、`B.phys2d`）
> 2. **`Script/aul2box_core.mod2`**（`obj.module("aul2box_core")`）全部 **221** 个 C++20/AVX2 原生脚本导出
> 3. **`Script/@Aul2Box_Shader.anm2`** 全部 **12 个 `--hidemenu` 分段 / 73 个内置 HLSL 5.0 着色器**（含新增 `@SDF_IQ2D`）与 `cbuffer constant0` 逐 float 布局
> 4. **9 个 `.aux2` 原生插件**全部 **97** 个 `obj.module(...)` 桥接导出、`::Dispatch` 零拷贝调度、**`NativeSrc/PublicSDK/aul2box_bus.hpp` v2.0** 与 **`NativeSrc/PublicSDK/d3d11_state_guard.hpp`**

---

## 目录

- [Section 1 — `local B = require("aul2box")` 全量 LuaJIT API 手册](#section-1--local-b--requireaul2box-全量-luajit-api-手册)
  - [1.1 加载范式、版本常量与惰性原生桥接](#11-加载范式版本常量与惰性原生桥接)
  - [1.2 NaN 安全基础数学、插值与位运算](#12-nan-安全基础数学插值与位运算)
  - [1.3 3D 向量、四元数、双四元数与自动微分对偶数](#13-3d-向量四元数双四元数与自动微分对偶数)
  - [1.4 色彩科学、物理着色、色调映射与 3D LUT](#14-色彩科学物理着色色调映射与-3d-lut)
  - [1.5 哈希、计数器 PRNG、低差异序列与程序化噪波](#15-哈希计数器-prng低差异序列与程序化噪波)
  - [1.6 解析缓动、传统样条、IK 与滤波器](#16-解析缓动传统样条ik-与滤波器)
  - [1.7 前沿几何、运动控制与连续体物理扩展](#17-前沿几何运动控制与连续体物理扩展)
  - [1.8 高层 GPU 着色器管线封装（`@Aul2Box_Shader` 桥接）](#18-高层-gpu-着色器管线封装aul2box_shader-桥接)
  - [1.9 零 GC 性能、内存池与分析库 `B.opt`](#19-零-gc-性能内存池与分析库-bopt)
  - [1.10 跨图层通信总线 `B.bus`](#110-跨图层通信总线-bbus)
  - [1.11 原生插件能力探测 `B.caps` / `B.has_plugin`](#111-原生插件能力探测-bcaps--bhas_plugin)
  - [1.12 Oklch 感知和谐配色与 WCAG 2.1 对比度 `B.harmony`](#112-oklch-感知和谐配色与-wcag-21-对比度-bharmony)
  - [1.13 LuaJIT 2.1 UTF-8 安全 CJK 字符串工具 `B.utf8`](#113-luajit-21-utf-8-安全-cjk-字符串工具-butf8)
  - [1.14 时间轴进度与交错动画辅助 `B.time`](#114-时间轴进度与交错动画辅助-btime)
  - [1.15 精确 2D 多边形几何运算 `B.poly`](#115-精确-2d-多边形几何运算-bpoly)
  - [1.16 一等 2D 数学体系（`B.vec2`、`B.mat2d`、`B.mat3`、`B.aabb2`、`B.obb2`、`B.rect`）](#116-一等-2d-数学体系bvec2bmat2dbmat3baabb2bobb2brect)
  - [1.17 2D 贝塞尔曲线完整工具与 John Hobby 审美样条（`B.bezier2`、`B.hobby_curve`）](#117-2d-贝塞尔曲线完整工具与-john-hobby-审美样条bbezier2bhobby_curve)
  - [1.18 完整 IQ 2D SDF 图元库与 CSG / 域操作符（`B.sdf`）](#118-完整-iq-2d-sdf-图元库与-csg--域操作符bsdf)
  - [1.19 光谱颜料混色、精确 Oklch 色域裁切与 2D 合成（`B.mixbox`、`B.oklch_gamut_clip`、`B.blend2d`）](#119-光谱颜料混色精确-oklch-色域裁切与-2d-合成bmixboxboklch_gamut_clipbblend2d)
  - [1.20 2D 自动动态图形排版引擎（`B.layout2d`）](#120-2d-自动动态图形排版引擎blayout2d)
  - [1.21 精确 2D 可见多边形、多尺度 Truchet、Penrose 密铺与次级运动（`B.geom2d_extra`）](#121-精确-2d-可见多边形多尺度-truchetpenrose-密铺与次级运动bgeom2d_extra)
  - [1.22 统一 2D 原生核心封装（`B.phys2d`、视觉/IK/AI/生成）与 `@SDF_IQ2D` GPU 调度](#122-统一-2d-原生核心封装bphys2d视觉ikai生成与-sdf_iq2d-gpu-调度)
- [Section 2 — `obj.module("aul2box_core")` 全量 221 个 C++20/AVX2 原生函数索引](#section-2--objmoduleaul2box_core-全量-221-个-c20avx2-原生函数索引)
- [Section 3 — `@Aul2Box_Shader.anm2` 全部 73 个内置 HLSL 5.0 着色器接口表](#section-3--aul2box_shaderanm2-全部-73-个内置-hlsl-50-着色器接口表)
- [Section 4 — 9 个 `.aux2` 原生插件 Lua 桥接接口（97 导出）、`aul2box_bus.hpp` v2.0 与 `D3D11StateGuard`](#section-4--9-个-aux2-原生插件-lua-桥接接口97-导出aul2box_bushpp-v20-与-d3d11stateguard)

---

## Section 1 — `local B = require("aul2box")` 全量 LuaJIT API 手册

### 1.1 加载范式、版本常量与惰性原生桥接

由于 AviUtl2 运行子目录脚本时会将 `package.path` 设为当前脚本目录，建议采用如下安全加载写法（兼容 `Script\` 根目录及 1 级子目录）：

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

#### 环境与能力常量

| 符号 | 类型 | 说明 |
|---|---|---|
| `B._VERSION` | `string` | `"1.0.0-au2"` |
| `B._NAME` | `string` | `"aul2box"` |
| `B._TARGET` | `string` | `"AviUtl2"` |
| `B._HAS_JIT` / `_HAS_FFI` / `_HAS_BIT` | `boolean` | 检测当前 Lua VM 是否具备 LuaJIT、`ffi`、`bit` |
| `B._HAS_TABLE_NEW` / `_HAS_TABLE_CLEAR` / `_HAS_STRING_BUFFER` | `boolean` | 检测 LuaJIT 2.1 扩展库 `table.new`、`table.clear`、`string.buffer` |
| `B._HAS_JIT_UTIL` / `_HAS_JIT_PROFILE` | `boolean` | 检测 `jit.util`、`jit.profile` 是否可用 |
| `B.raw_type(v)` | `function` | 缓存的原始 `type` 函数引用（防全局篡改且利于 JIT 内联） |

#### 惰性原生模块桥接

| 函数签名 | 返回值 | 说明 |
|---|---|---|
| `B.core()` / `B.native()` | `table \| nil` | 惰性调用 `obj.module("aul2box_core")` 并缓存结果（`B.native` 为别名） |
| `B.gpu_native()` | `table \| nil` | 惰性调用 `obj.module("GfxCore_GPU")` 并缓存结果 |
| `B.audio_native()` | `table \| nil` | 惰性调用 `obj.module("AudioKit_Bridge")` 并缓存结果 |
| `B.reset_core_probe()` | `nil` | 清空 `aul2box_core` / `GfxCore_GPU` / `AudioKit_Bridge` 以及 `B.caps`/`B.has_plugin` 全部探测缓存，允许重新探测 |
| `B.soundregister(path, layer, frame, length)` | `boolean \| nil` | 调用 `AudioKit_Bridge.soundregister` 在时间轴安全且可撤销地插入音频文件对象 |
| `B.has_core()` / `B.has_native()` | `boolean` | 返回 `aul2box_core.mod2` 是否已就绪 |
| `B.has_gpu_native()` | `boolean` | 返回 `GfxCore.aux2` (`GfxCore_GPU`) 是否已就绪 |
| `B.has_audio_native()` | `boolean` | 返回 `AudioKit.aux2` (`AudioKit_Bridge`) 是否已就绪 |
| `B.has_shader()` | `boolean` | 返回宿主是否提供 `obj.pixelshader` |

---

### 1.2 NaN 安全基础数学、插值与位运算

> **NaN 安全保证**：LuaJIT 原生 `math.min` / `math.max` 与普通 `<`/`>` 比较在遇到 `NaN` 时会放行 `NaN`。`aul2box.lua` 全线采用 IEEE-754 **否定比较**（例如 `not (x >= lo and x <= hi)`），确保任何 `NaN` / `±Inf` / `nil` 输入都被安全折叠至有限默认值，绝不向 C++ 或 HLSL 传播非有限值。

| 函数签名 | 返回值 | 说明 |
|---|---|---|
| `B.min(a, b, ...)` / `B.min_safe(a, b, ...)` | `number` | NaN 安全最小值（2 参快路径 + 可变参；忽略 `NaN`） |
| `B.max(a, b, ...)` / `B.max_safe(a, b, ...)` | `number` | NaN 安全最大值 |
| `B.clamp(x, lo, hi)` / `B.clamp_safe(x, lo, hi)` | `number` | NaN 安全闭区间夹紧 `[lo, hi]`（`x` 为 `NaN` 时返回 `lo`） |
| `B.saturate(x)` / `B.saturate_safe(x)` | `number` | NaN 安全夹紧至 `[0.0, 1.0]` |
| `B.is_finite(x)` | `boolean` | 仅当 `type(x) == "number"` 且非 `NaN`/`±Inf` 时返回 `true` |
| `B.safe_num(x, default)` | `number` | 若 `x` 有限则返回 `x`，否则返回 `default or 0.0` |
| `B.fast_div(a, b, default)` | `number` | 零除/非有限防护除法（`|b| <= 1e-30` 返回 `default or 0.0`） |
| `B.in_bounds(x, y, w, h)` | `boolean` | 0 基越界检查 `0 <= x < w and 0 <= y < h`（`NaN` 返回 `false`） |
| `B.in_bounds1(x, y, w, h)` | `boolean` | 1 基越界检查 `1 <= x <= w and 1 <= y <= h`（`NaN` 返回 `false`） |
| `B.lerp(a, b, t)` | `number` | 线性插值 `a + (b - a) * t` |
| `B.smoothstep(edge0, edge1, x)` | `number` | 经典 3 次 Hermite 平滑阶跃 $3t^2 - 2t^3$（自动防零除） |
| `B.smootherstep(edge0, edge1, x)` | `number` | Ken Perlin 5 次 $C^2$ 平滑阶跃 $6t^5 - 15t^4 + 10t^3$ |
| `B.cbrt(x)` | `number` | 支持负数的精确立方根（Oklab 转换必备） |
| `B.fma_horner(x, c0, c1, ...)` | `number` | Horner 嵌套多项式求值（支持变参或系数表） |
| `B.band(a, b, ...)` / `B.bor(a, b, ...)` / `B.bxor(a, b, ...)` / `B.bnot(a)` | `integer` | 32 位位运算（优先走 LuaJIT `bit.*`，无 `bit` 时自动纯 Lua 回退） |
| `B.lshift(a, n)` / `B.rshift(a, n)` / `B.arshift(a, n)` / `B.tobit(x)` / `B.shift(a, n)` | `integer` | 逻辑左移、逻辑右移、算术右移、32 位截断、双向移位（`n >= 0` 左移，`n < 0` 右移） |

---

### 1.3 3D 向量、四元数、双四元数与自动微分对偶数

#### 无分配纯标量 3D 向量与四元数（适合热循环零 GC）

| 函数签名 | 返回值 | 说明 |
|---|---|---|
| `B.vec3_add(ax, ay, az, bx, by, bz)` | `x, y, z` | 向量加 |
| `B.vec3_sub(ax, ay, az, bx, by, bz)` | `x, y, z` | 向量减 |
| `B.vec3_scale(ax, ay, az, s)` | `x, y, z` | 标量数乘 |
| `B.vec3_dot(ax, ay, az, bx, by, bz)` | `number` | 点积 |
| `B.vec3_cross(ax, ay, az, bx, by, bz)` | `x, y, z` | 叉积 |
| `B.vec3_len_sq(ax, ay, az)` / `B.vec3_len(ax, ay, az)` | `number` | 模长平方 / 欧氏模长 |
| `B.vec3_normalize(ax, ay, az)` | `nx, ny, nz` | 零长度安全单位化（零向量返回 `0, 0, 0`） |
| `B.vec3_lerp(ax, ay, az, bx, by, bz, t)` | `x, y, z` | 3D 向量线性插值 |
| `B.vec3_reflect(ix, iy, iz, nx, ny, nz)` | `rx, ry, rz` | 镜面反射向量 $I - 2(I\cdot N)N$ |
| `B.quat_identity()` | `1, 0, 0, 0` | 单位四元数 `(w, x, y, z)` |
| `B.quat_normalize(w, x, y, z)` | `w, x, y, z` | 单位化（退化时返回 `1, 0, 0, 0`） |
| `B.quat_conj(w, x, y, z)` | `w, -x, -y, -z` | 四元数共轭 |
| `B.quat_mul(w1, x1, y1, z1, w2, x2, y2, z2)` | `w, x, y, z` | Hamilton 乘积 |
| `B.quat_from_euler_zyx(rx, ry, rz)` / `B.quat_from_euler_zyx_rad` | `w, x, y, z` | ZYX 弧度欧拉角转四元数 |
| `B.quat_from_euler_zyx_deg(rx_deg, ry_deg, rz_deg)` | `w, x, y, z` | ZYX 角度欧拉角转四元数（匹配 AviUtl2 `rx/ry/rz`） |
| `B.quat_to_euler_zyx(w, x, y, z)` / `B.quat_to_euler_zyx_rad` | `rx, ry, rz` | 四元数转 ZYX 弧度欧拉角（万向锁奇点保护） |
| `B.quat_to_euler_zyx_deg(w, x, y, z)` | `rx_deg, ry_deg, rz_deg` | 四元数转 ZYX 角度欧拉角 |
| `B.quat_from_axis_angle(ax, ay, az, rad)` | `w, x, y, z` | 旋转轴与弧度角转单位四元数 |
| `B.quat_rotate(w, qx, qy, qz, vx, vy, vz)` | `rx, ry, rz` | 旋转 3D 向量 |
| `B.quat_slerp(w1, x1, y1, z1, w2, x2, y2, z2, t)` | `w, x, y, z` | 最短路径球面线性插值（近零夹角自动 NLERP） |
| `B.quat_shortest_arc(ax, ay, az, bx, by, bz)` | `w, x, y, z` | 旋转向量 `a` 至 `b` 的最短弧四元数（含反向 $180^\circ$ 处理） |
| `B.rodrigues_rotate(vx, vy, vz, nx, ny, nz, rad)` | `rx, ry, rz` | Rodrigues 轴角旋转公式 |

#### 面向对象封装：`B.Quat`、`B.DualQuat`、`B.Dual`

- **`B.quat(w, x, y, z)` / `B.Quat`**：支持 `Quat.from_axis_angle(ax, ay, az, rad)`、`Quat.from_euler(rx, ry, rz)`、`Quat.slerp(a, b, t)`、运算符 `*` (`__mul`) 及实例方法 `:norm()`、`:normalize()`、`:conj()`、`:rotate_vec(vx, vy, vz)`、`:log()`、`:exp()`。
- **`B.dual_quat(qr, qd)` / `B.DualQuat`**：支持 `DualQuat.from_rt(qr, tx, ty, tz)`、`DualQuat.blend(dqs, weights)`、`DualQuat.sclerp(a, b, t)` 及实例方法 `:normalize()`、`:translation()`、`:transform_point(px, py, pz)`。
- **`B.dual(v, d)` / `B.Dual`**（前向模式自动微分 $v + d\varepsilon, \varepsilon^2 = 0$）：重载 `+`、`-`、一元 `-`、`*`、`/`、`^`，并提供解析求导函数 `Dual.sin`、`Dual.cos`、`Dual.tan`、`Dual.exp`、`Dual.log`、`Dual.sqrt`、`Dual.abs`、`Dual.smoothstep`。

---

### 1.4 色彩科学、物理着色、色调映射与 3D LUT

| 函数签名 | 返回值 | 说明 |
|---|---|---|
| `B.srgb_to_linear(r[, g, b])` | `lr[, lg, lb]` | IEC 61966-2-1 sRGB → 线性光；兼容 1 参标量或 3 参 RGB |
| `B.linear_to_srgb(r[, g, b])` | `sr[, sg, sb]` | 线性光 → sRGB；兼容 1 参或 3 参 |
| `B.linear_rgb_to_oklab(lr, lg, lb)` / `B.oklab_to_linear_rgb(L, a, b)` | `L, a, b` / `lr, lg, lb` | 线性 Rec.709 ↔ Bjorn Ottosson Oklab 互转 |
| `B.rgb_to_oklab(r, g, b)` / `B.oklab_to_rgb(L, a, b)` | `L, a, b` / `r, g, b` | sRGB `[0, 1]` ↔ Oklab 互转 |
| `B.rgb_to_oklch(r, g, b)` / `B.oklch_to_rgb(L, C, h)` | `L, C, h_rad` / `r, g, b` | sRGB `[0, 1]` ↔ Oklch 极坐标（`h` 为弧度） |
| `B.oklab_lerp(r1, g1, b1, r2, g2, b2, t)` / `B.lerp_oklab(...)` | `r, g, b` | 在感知均匀 Oklab 空间插值两种 sRGB 颜色 |
| `B.oklab_delta_e(r1, g1, b1, r2, g2, b2)` | `number` | Oklab 欧氏感知色差 $\Delta E$ |
| `B.rgb_to_jzazbz(r, g, b[, ref_nits])` / `B.jzazbz_to_rgb(Jz, az, bz[, ref_nits])` | `Jz, az, bz` / `r, g, b` | HDR 感知均匀色彩空间 JzAzBz（`ref_nits` 默认 `203.0`） |
| `B.ciede2000(L1, a1, b1, L2, a2, b2)` | `number` | 精确 CIE $\Delta E_{00}$ 色差公式 |
| `B.blackbody_rgb(kelvin)` | `r, g, b` | 物理黑体辐射色温（1000 K – 40000 K）转 `[0, 1]` RGB |
| `B.ggx_brdf(nx,ny,nz, vx,vy,vz, lx,ly,lz, rough, metallic, f0r,f0g,f0b)` | `r, g, b` | 各向同性 GGX Cook-Torrance 微表面 PBR 着色求值 |
| `B.aces_filmic(r, g, b)` | `r, g, b` | Narkowicz ACES Filmic 拟合色调映射 |
| `B.tonemap_agx(r, g, b[, punchy])` | `r, g, b` | AgX 电影色调映射（`punchy` 默认 `false`，设 `true` 启用浓郁对比） |
| `B.tonemap_pbr_neutral(r, g, b)` | `r, g, b` | 官方 **Khronos PBR Neutral (2024-05)** 线性 HDR → 线性 `[0, 1]` 映射 |
| `B.hex_to_rgb(col)` / `B.rgb_to_hex(r, g, b)` | `r, g, b` `[0,1]` / `0xRRGGBB` | 24 位十六进制色与浮点 `[0, 1]` RGB 互转（`hex_to_rgb` 也接受 `{r,g,b}` 表） |
| `B.rgb_from_int(col)` / `B.rgb_to_int(r, g, b)` | `r, g, b` `[0,255]` / `0xRRGGBB` | 24 位整数色与 8-bit `[0, 255]` 字节分量互转 |
| `B.parse_cube_lut(filepath)` | `lut_tbl \| nil` | 解析 Adobe `.cube` 3D LUT 文件，返回 `{ size = N, data = {...} }` |
| `B.make_procedural_lut(size, preset)` | `lut_tbl` | 程序化生成 3D LUT（`preset`: `"teal_orange"` / `"kodak2383"` / `"cyberpunk"` 等） |
| `B.upload_lut3d_cache(lut, cache_name)` | `ok, N` | 将 3D LUT 打包为 `(N*N) × N` 2D 条带上传至 AviUtl2 `cache:...` 供 GPU 采样 |
| `B.apply_lut3d(target, src, lut_cache, opts)` | `boolean` | 调用 `lut3d_tetra@CinematicPost@Aul2Box_Shader` 执行 GPU 四面体 3D LUT 查找 |

---

### 1.5 哈希、计数器 PRNG、低差异序列与程序化噪波

| 函数签名 | 返回值 | 说明 |
|---|---|---|
| `B.hash_u32(x)` / `B.hash2(x, y[, seed])` / `B.hash3(x, y, z[, seed])` | `uint32` | 无状态 32 位雪崩整数哈希（Murmur3 fmix32 风格） |
| `B.rand01(seed, id, frame)` | `number` `[0, 1)` | 确定性无状态帧安全随机数（时间轴任意跳转结果一致） |
| `B.philox4x32(c0, c1, c2, c3, k0, k1)` | `r0, r1, r2, r3` `[0, 1)` | 计数器型密码级 Philox4×32-10 随机数生成器 |
| `B.pcg32_new(seed, seq)` / `B.pcg32_next(st)` / `B.pcg32_float(st)` | `state` / `uint32` / `[0, 1)` | PCG32 状态流式伪随机数生成器 |
| `B.ign(x, y[, frame])` | `number` `[0, 1)` | Jimenez Interleaved Gradient Noise 蓝噪波近似 |
| `B.r2_seq(n)` | `u, v` `[0, 1)` | Roberts 2D 黄金塑料常数低差异 $R_2$ 准随机序列 |
| `B.simplex2(x, y)` / `B.simplex2_grad(x, y)` | `val` / `val, dx, dy` | 2D Simplex 噪波及解析梯度 |
| `B.simplex3(x, y, z)` / `B.simplex3_grad(x, y, z)` | `val` / `val, dx, dy, dz` | 3D Simplex 噪波及解析梯度 |
| `B.simplex2s_2d(x, y[, seed])` / `B.simplex2s_3d(x, y, z[, seed])` | `val, dx, dy[, dz]` | OpenSimplex2S 超平滑噪波+解析导数（存在 `aul2box_core` 时自动委派 AVX2 原生实现） |
| `B.curl2(x, y)` / `B.curl3(x, y, z)` | `vx, vy[, vz]` | 基于 Simplex 解析梯度的 2D/3D 无散度旋度场 |
| `B.curl_2d(x, y[, seed])` / `B.curl_3d(x, y, z[, seed])` | `vx, vy[, vz]` | 基于 OpenSimplex2S 解析梯度的 2D/3D 无散度旋度场 |
| `B.fbm2(x, y, oct, lac, gain)` / `B.fbm3(x, y, z, oct, lac, gain)` | `number` | 2D/3D 分形布朗运动（fBm） |
| `B.ridged2(x, y, oct, lac, gain)` / `B.ridged3(x, y, z, oct, lac, gain)` | `number` | 2D/3D 山脊多频分形噪波 |
| `B.domain_warp2(x, y, strength, oct, lac, gain)` | `number` | 二阶域扭曲 fBm |
| `B.worley2(x, y[, jitter])` | `f1, f2` | 2D Worley 细胞距离噪波（返回最近/次近欧氏距离） |

---

### 1.6 解析缓动、传统样条、IK 与滤波器

| 函数签名 / 表 | 返回值 | 说明 |
|---|---|---|
| `B.ease(id, t, b, c, d[, s, a, p, table_mode])` | `number` | 统一缓动入口：`id` 可为字符串名或整数 `1..41`；`table_mode` 可选 `"detarame"`（默认）或 `"original"` |
| `B.motion_ease(obj, t, mode, id, slot, x1, y1, x2, y2)` | `number` | 模式 `1` 提供 51 个编号选项。`00` 保持至末尾跳变，`01` 线性，`02–50` 为 49 条非线性曲线。模式 `2` 读取共享曲线槽，模式 `3` 使用自定义贝塞尔控制点。 |
| `B.easing` | `table` | 41 个编号缓动，另有 7 个命名入口。其中 `spring` 与 `outSpring` 同义，`poleZero` 与 `secondOrder` 同义。 |
| `B.ft_detarame` / `B.ft_original` | `table[1..41]` | 分别兼容社区 `detarame` 与 `original` 编号排序的 41 项缓动函数表 |
| `B.centripetal_catmull_rom(t, p0x..p3z[, alpha])` | `x, y, z` | 向心 Catmull-Rom 3D 标量求值（`alpha` 默认 `0.5`，无尖点自交） |
| `B.catmull_rom_eval(p0, p1, p2, p3, u[, alpha])` | `x, y, z` | 表坐标 `{x,y,z}` 版 Catmull-Rom 封装 |
| `B.bezier3_eval(u, p0, p1, p2, p3)` / `B.bezier3_deriv(...)` | `number` | 1D 三次贝塞尔求值与一阶导数 |
| `B.bezier3_arc_length(u, x0..z3)` / `B.bezier3_invert_arc_length(s, x0..z3[, total_len])` | `len` / `u` | 3D 三次贝塞尔 5 点 Gauss-Legendre 弧长积分与等弧长参数反演 |
| `B.arc_length_integrate(speed_fn, u0, u1)` | `number` | 任意速度回调的 5 点 Gauss-Legendre 数值积分 |
| `B.arc_length_table(curve_fn, segments)` / `B.arc_length_eval(tbl, s_norm)` | `tbl` / `x, y, z` | 任意参数曲线的等弧长查找表构建与按归一化弧长 `s_norm ∈ [0,1]` 采样 |
| `B.one_euro_new(f_min, beta, d_cutoff, x0)` / `B.one_euro_step(st, x, dt)` | `state` / `number` | Casiez 2012 自适应低通 **One-Euro 滤波器**（低速稳抖、高速零延迟） |
| `B.fabrik_solve(joints, target[, iters, tol, pole])` | `joints_out` | 3D **FABRIK** 逆运动学链求解器（自动平铺 `{x,y,z}` 表并优先委派 `aul2box_core.fabrik_solve`） |

---

### 1.7 前沿几何、运动控制与连续体物理扩展

#### A. 3D 射影几何代数 `R_{3,0,1}` 马达 (`B.pga`)

8 分量刚体运动马达 $M = s + e_{23}\mathbf{e}_{23} + e_{31}\mathbf{e}_{31} + e_{12}\mathbf{e}_{12} + e_{01}\mathbf{e}_{01} + e_{02}\mathbf{e}_{02} + e_{03}\mathbf{e}_{03} + e_{0123}\mathbf{e}_{0123}$，统一表达 3D 旋转与平移，彻底消除万向锁且满足双不变螺旋插值（ScLERP）。所有方法同时挂在 `B.pga` 模块与 `B.pga.Motor` 元表上（支持 `m1 * m2`）。

| 函数签名 | 返回值 | 说明 |
|---|---|---|
| `B.pga.new(s, e23, e31, e12, e01, e02, e03, e0123)` | `Motor` | 直接构造 8 分量 PGA Motor |
| `B.pga.identity()` | `Motor` | 单位马达 `(1, 0, 0, 0, 0, 0, 0, 0)` |
| `B.pga.from_trs(tx, ty, tz, a, b, c[, d])` | `Motor` | 7 参接受 `(tx,ty,tz, qx,qy,qz,qw)`；6 参接受 `(tx,ty,tz, rx_deg,ry_deg,rz_deg)`；3 参纯平移 |
| `B.pga.from_axis_angle_trans(ax, ay, az, rad, tx, ty, tz)` | `Motor` | 轴角旋转 + 平移构造 Motor |
| `B.pga.mul(m1, m2)` / `m1 * m2` | `Motor` | 几何积复合刚体变换 |
| `B.pga.rev(m)` / `B.pga.dual(m)` | `Motor` | 逆序共轭 $\tilde{M}$ / 庞加莱对偶 $M^*$ |
| `B.pga.norm(m)` / `B.pga.normalize(m)` | `Motor` | Study 精确归一化，投影到 $M\tilde{M} = 1$ 流形 |
| `B.pga.to_quat_trans(m)` | `qw, qx, qy, qz, tx, ty, tz` | 提取等效单位四元数与平移向量 |
| `B.pga.to_mat4(m)` | `table[1..16]` | 转为 16 元素行主序 4×4 刚体矩阵 `{r00,r01,r02,tx, ...}` |
| `B.pga.transform_point(m, px, py, pz)` | `x, y, z` | 18-FLOP 融合三明治积 $X' = M X \tilde{M}$ 变换 3D 点 |
| `B.pga.transform_dir(m, vx, vy, vz)` | `x, y, z` | 仅旋转 3D 方向向量（不含平移） |
| `B.pga.exp(w1, w2, w3, v1, v2, v3)` | `Motor` | 无奇点解析指数映射 $\exp(B)$（亦接受 6 键二重向量表） |
| `B.pga.log(m)` | `{e23,e31,e12,e01,e02,e03}` | 无奇点解析对数映射 $\log(M)$（$\theta \to 0$ 与 $\theta \to \pi$ 零 `0/0`） |
| `B.pga.sclerp(m0, m1, t)` | `Motor` | 双不变螺旋线性插值 `m0 * exp(t * log(~m0 * m1))` |
| `B.pga.karcher_mean(motors, weights)` | `Motor` | $SE(3)$ 流形上的加权 Karcher 黎曼均值 |
| `B.pga.to_array(m)` / `B.pga.from_array(a)` | `table[1..8]` / `Motor` | 8 元素数组互转（便于传给 `aul2box_core.pga_sclerp` / `pga_batch_transform`） |

#### B. Wang 双反射无扭转标架 (`B.bishop_frame`)

| 函数签名 | 返回值 | 说明 |
|---|---|---|
| `B.rmf_double_reflection(x0,y0,z0, t0x,t0y,t0z, r0x,r0y,r0z, x1,y1,z1, t1x,t1y,t1z)` | `r1x,r1y,r1z, s1x,s1y,s1z` | 单步 Wang (2008) 双反射 $O(h^4)$ 旋转最小化标架推进 |
| `B.bishop_frame(pts[, closed, init_up])` | `frames[1..N]` | 对点列 `pts = {{x,y,z}, ...}` 生成全路径 Bishop 标架；`closed=true` 时自动执行**闭环和乐扭转闭合补偿**。每个元素为 `{ t = {tx,ty,tz}, r = {rx,ry,rz}, s = {sx,sy,sz} }`（单位正交切/法/副法基） |
| `B.rmf_frames(pts[, init_up])` | `frames[1..N]` | `B.bishop_frame(pts, false, init_up)` 的开曲线简写 |

#### C. 有理 NURBS 与 5 点 Gauss-Legendre 等弧长反演 (`B.nurbs`)

| 函数签名 | 返回值 | 说明 |
|---|---|---|
| `B.nurbs.new(pts, weights, knots, degree)` | `NurbsCurve` | 构造有理 B 样条曲线（`weights`/`knots`/`degree` 可省略，自动生成 clamped 均匀节点向量与默认 3 次） |
| `B.nurbs.eval(c, u)` / `c:eval(u)` | `px, py, pz` | Cox-de Boor 求值 |
| `B.nurbs.deriv1(c, u)` / `c:deriv1(u)` | `px,py,pz, dx,dy,dz` | 位置 + 解析一阶导数（切矢） |
| `B.nurbs.deriv2(c, u)` / `c:deriv2(u)` | `px..pz, dx..dz, ddx..ddz, kappa` | 位置 + 一/二阶导数 + 解析曲率 $\kappa$ |
| `B.nurbs.build_arclen(c[, segments])` / `c:build_arclen(segments)` | `ArcLut` | 构建 5 点 Gauss-Legendre 弧长查找表（`lut.total` 为总弧长） |
| `B.nurbs.arc_to_u(lut, s)` / `lut:arc_to_u(s)` / `lut:invert(s)` | `u` | 二分定位 + 10 步保护 Newton-Raphson 将弧长 `s ∈ [0, lut.total]` 精确反演至参数 `u`（精度 $10^{-8} L$） |

#### D. 欧拉螺线 Clothoid (`B.clothoid`)

| 函数签名 | 返回值 | 说明 |
|---|---|---|
| `B.clothoid.fresnel_cs(x)` | `C, S` | 高精度 Fresnel 积分 $C(x), S(x)$ |
| `B.clothoid.fit_g1(x0, y0, th0, x1, y1, th1)` | `{x0,y0,th0,k0,dk,L}` | Bertolazzi-Frego $G^1$ 双向切角欧拉螺线解析拟合 |
| `B.clothoid.eval(seg, s)` | `x, y, th, k` | 按弧长 `s ∈ [0, seg.L]` 精确采样位置、切角与曲率 |

#### E. AE 级 2×2 矩阵指数解析弹簧与贝塞尔速度曲线 (`B.spring`)

| 函数签名 | 返回值 | 说明 |
|---|---|---|
| `B.spring.step(y, v, target, dt, freq, zeta, r[, target_vel])` | `y_next, v_next` | 2×2 精确矩阵指数二阶系统步进，**对任意 $dt > 0$ 无条件稳定**，支持任意时间轴拖拽零发散 |
| `B.spring.unit_step(u, freq, zeta, r[, smooth_end])` | `number` | 闭式单位阶跃响应 $u \in [0, 1]$，`smooth_end=true` 时加 $C^1$ 末端平滑闭合消除 $u=1$ 跳变 |
| `B.dynamics2_new(f, zeta, r, x0)` / `B.dynamics2_step(st, x, dt[, xd])` | `state` / `y, yd` | 流式二阶动力学封装（`B.spring.pole_zero_step` 为 `B.dynamics2_step` 别名） |
| `B.spring_eval(t, x0, v0, target, omega, zeta)` | `y, v` | 角频率 $\omega$ 形式的闭式弹簧求值 |
| `B.cubic_bezier_solve_x(t, x1, x2)` | `u` | Horner Newton-Raphson + 二分保护反解 $B_x(u) = t$ |
| `B.spring.bezier_eval_vel(t, x1, y1, x2, y2)` / `B.cubic_bezier(...)` | `y, dy_dt` | 求三次贝塞尔纵坐标及精确瞬时速度斜率 $dy/dt$ |
| `B.cubic_bezier_ease(t, x1, y1, x2, y2)` | `y` | 仅返回缓动值 `y` |
| `B.spring.ae_influence_to_bezier(in_inf, in_spd, out_inf, out_spd, dur, dv)` | `x1, y1, x2, y2` | 将 After Effects Keyframe Velocity（Influence 百分比与 Speed）无损转换为标准三次贝塞尔控制点 |

#### F. 通用几何、共形、SDF 与数论工具

| 函数签名 | 返回值 | 说明 |
|---|---|---|
| `B.taubin_smooth(pts[, closed, iters, lambda, mu])` | `pts_out` | 无收缩 Taubin $\lambda\mid\mu$ 2D/3D 折线平滑 |
| `B.conformal.mobius_from_3pts(z1, z2, z3, w1, w2, w3)` | `a, b, c, d` | 计算将复平面三点 `(z1,z2,z3)` 映射至 `(w1,w2,w3)` 的莫比乌斯系数 `{re, im}` |
| `B.sdf.smin_cubic(a, b, k)` | `d, weight_a` | 立方多项式平滑最小融合 SDF 及混合权重 |
| `B.sdf.bezier(px, py, ax, ay, bx, by, cx, cy)` | `dist, nx, ny` | 2D 二次贝塞尔精确解析有符号距离与单位梯度 |
| `B.fibonacci_sphere(i, n[, radius])` | `x, y, z, nx, ny, nz` | 第 `i` 个 Fibonacci 黄金角球面均匀分布点与法线 |
| `B.solve_homography_dlt(s1x..s4y, d1x..d4y)` / `B.homography_apply(H, x, y)` | `H[1..9]` / `dx, dy` | 四点透视单应矩阵 DLT 求解与点投影 |
| `B.SpatialHashGrid.new(cell_size[, is_3d])` | `grid` | $O(1)$ 邻域查询空间哈希网格，提供 `:clear()`、`:insert(id, x, y[, z])`、`:query_radius(x, y, r, out_or_cb[, z])` |
| `B.morton3d(x, y, z)` | `uint32` | 30 位 3D Morton Z-Order 编码（每轴 10-bit `0..1023`） |
| `B.clip_polygon_halfplane(poly, ax, ay, bx, by)` | `poly_out` | Sutherland-Hodgman 2D 多边形半平面裁切 |
| `B.polygon_moments(poly)` | `area, cx, cy, I, signed_area` | 2D 多边形面积、质心与绕质心转动惯量 |
| `B.earcut(coords[, hole_indices, dim])` | `tris` | Mapbox Earcut 2D 凹多边形/带孔三角剖分（有原生模块时自动加速） |
| `B.is_prime(n)` / `B.prime_nth(k)` / `B.prime_count(limit)` / `B.primes_upto(limit)` | `bool`/`int`/`table` | 确定性 Miller-Rabin 素性检测与 Wheel-30 筛法 |

#### G. 2D MLS-MPM 四材质连续体物理 (`B.mpm`) 与前沿 PDE/拓扑封装

| 函数签名 / 常量 | 返回值 | 说明 |
|---|---|---|
| `B.mpm.MAT_LIQUID` / `MAT_JELLY` / `MAT_SNOW` / `MAT_SAND` | `0 / 1 / 2 / 3` | 四种本构材质枚举（弱可压液体 / Neo-Hookean 果冻 / 塑性 SVD 积雪 / Drucker-Prager 流沙） |
| `B.mpm.available()` | `boolean` | 检查 `aul2box_core.mpm_create` 是否可用 |
| `B.mpm.create(grid_res, max_particles)` | `handle \| nil` | 创建 2D MLS-MPM 实例（`grid_res ∈ [16,256]`，`max_particles ∈ [64,200000]`） |
| `B.mpm.clear(h)` / `B.mpm.destroy(h)` | `boolean` | 清空粒子状态 / 销毁原生句柄释放内存 |
| `B.mpm.add_rect(h, x0, y0, x1, y1, mat, r, g, b, vx, vy, spacing)` | `int` | 矩形区域撒播粒子（归一化坐标 `[0,1]`）。*注*：本封装对 `r,g,b` 执行 `saturate` `[0,1]`，若需传入完整 `0..255` RGB 字节色可直接调用 `B.core().mpm_add_rect(...)` 或 `B.mpm.add_image(...)` |
| `B.mpm.add_image(h, data, w, h_img, mat, stride, vx, vy)` | `int` | 从 `obj.getpixeldata` RGBA 图像按 `stride` 步长采样粒子并保留原图像素颜色 |
| `B.mpm.step(h, target_frame, substeps, gx, gy, young, nu, theta_c, theta_s, friction_deg)` | `boolean` | 确定性推进至 `target_frame`（内置周期快照支持任意向前/向后时间轴拖拽；底层 `c.mpm_step` 返回当前帧号 `cur_frame`） |
| `B.mpm.render(h, dst, w, h_img, radius)` | `boolean` | 将粒子软核光栅化写入 RGBA 像素缓冲 `dst` |
| `B.mpm.info(h)` | `table \| nil` | 返回 `{ count, active_tiles, frame, grid_res }` |
| `B.geodesic_heat(mask_data, seed_x, seed_y, w, h, out_data)` | `boolean` | Crane 热方法测地距离场（委派 `aul2box_core.geodesic_heat_2d`） |
| `B.helmholtz_decompose(vx_tbl, vy_tbl, w, h)` | `result \| nil` | 2D 矢量场 Hodge-Helmholtz 正交分解（无散旋流 + 无旋梯度场） |
| `B.poisson_blend(src_data, dst_data, mask_data, w, h[, screen_alpha])` | `boolean` | 精确 2D DCT-II 屏蔽泊松无缝克隆融合 |
| `B.winding_2d(px, py, poly_xy)` | `number` | Jacobson 2013 广义绕数（同时接受 `{{x,y},...}` 点对表与扁平数组，有原生核时自动加速） |
| `B.orient2d(ax, ay, bx, by, cx, cy)` / `B.incircle(ax,ay, bx,by, cx,cy, dx,dy)` | `number` | Shewchuk 自适应 FMA 精确 2D 方向与外接圆几何谓词（自动委派原生核） |
| `B.persistence_filter(data, w, h[, min_persistence])` | `boolean` | 2D 持久同调（0 维拓扑持续度）去噪滤波 |

---

### 1.8 高层 GPU 着色器管线封装（`@Aul2Box_Shader` 桥接）

- **`B.gpu_dispatch(op, params)`** → `ok, backend`（`"native_gpu"` / `"hlsl"` / `"unsupported_op"`）：统一零拷贝 GPU 调度入口。当 `GfxCore.aux2` 已安装且 `target == "object" and src == "object"` 时优先经 `GfxCore::Dispatch` 零拷贝运行，否则无缝回退至 `@Aul2Box_Shader.anm2` HLSL 管线。支持 `op`：`"jfa_sdf"`、`"radiance_cascades"`、`"kawase_bloom"`、`"kuwahara"`、`"fluid_step"`、`"agx_tonemap"`、`"lut3d"`。
- **35 个高层一键 GPU 管线封装**（统一签名 `fn(target, src, opts)` 或指定辅助纹理参数，成功返回 `true` 或缓存名）：
  - **距离场与全局光照**：`B.jfa_sdf`、`B.radiance_cascades_2d`、`B.sdf_bevel_neon`、`B.saber_plasma_sdf`、`B.shadow_area_cone`
  - **后期辉光与光学**：`B.dual_kawase_bloom`、`B.jimenez_bloom`、`B.cas_sharpen`、`B.film_halation`、`B.bokeh_catseye`、`B.sapphire_glint`、`B.inertial_shake_blur`、`B.ntsc_vhs_yiq`、`B.anisotropic_kuwahara`、`B.spectral_dispersion`、`B.agx_tonemap`、`B.dither_stbn`、`B.dither_bluenoise`、`B.laplacian_blend(target, src_a, src_b, opts)`
  - **2.5D 光照与几何**：`B.auto_normal`、`B.relight_25d`、`B.god_rays`、`B.caustics`、`B.ssr_2d(target, src, normal_cache, opts)`、`B.gtao_25d(target, src, normal_cache, opts)`、`B.raymarch_3d(target, opts)`
  - **噪波、变形与流体**：`B.noise_gen`、`B.curl_turbulence_warp`、`B.mls_deform(target, src, p_pts, q_pts, opts)`、`B.conformal_lens`、`B.conformal_mobius_droste`、`B.conformal_poincare_tile`、`B.pom_displace(target, src, height_src, opts)`、`B.page_curl(target, front_src, back_src, opts)`、`B.flow_advect(target, src, flow_src, opts)`、`B.fluid_gpu_step(opts)`、`B.gray_scott_step(target, state_a, state_b, mask, opts)`

---

### 1.9 零 GC 性能、内存池与分析库 `B.opt`

`B.opt` 旨在帮助 Script2 作者编写 **0 字节/帧 GC 分配、0 Trace Abort、0 非必要 PCIe 回读** 的高性能 LuaJIT 脚本，并与 `PerfOpt.aux2` 深度联动。

#### A. 运行时探测、JIT 调优与显存信息

| 函数签名 | 返回值 | 说明 |
|---|---|---|
| `B.opt.native()` / `B.opt.reset_native_probe()` / `B.opt.has_native()` | `table \| nil` / `bool` | 惰性绑定 `obj.module("PerfOpt")` |
| `B.opt.is_saving()` | `boolean` | 检测 AviUtl2 当前是否处于导出渲染阶段 (`obj.getinfo("saving")`) |
| `B.opt.cache_gen()` | `number` | 获取 `PerfOpt.aux2` 维护的宿主缓存代数（用户执行「清除缓存」后自增，便于脚本自动失效自定义缓存） |
| `B.opt.vram_info()` | `table` | 返回 `{ available, vram_used_mb, vram_budget_mb, pool_mb, pool_kb, ram_ws_mb, ram_mb, ram_private_mb, pressure, evictions, cache_gen }` |
| `B.opt.jit_tune(profile)` | `ok, name_or_err` | 只有显式调用才修改共享的 JIT 参数。支持 `"render"`, `"balanced"`, `"throughput"`, `"loop_heavy"`, `"default"` |
| `B.opt.info()` | `table` | 返回完整 VM 与插件能力快照（`vm`, `is_luajit`, `jit_on`, `jit_flags`, `jit_profile`, `has_ffi`, `has_native`, `has_core`, `has_shader`, `has_computeshader` 等） |

#### B. 零 GC 数据结构与内存池

| 符号 / 方法 | 说明 |
|---|---|
| `B.opt.table_new(narr, nrec)` / `B.opt.table_clear(t)` / `B.opt.strbuf_new(cap)` | 预分配数组/哈希表槽位、原地清空不释放底层数组、`string.buffer` 零拷贝拼接缓冲 |
| `B.opt.math_fast` | 含全套 NaN 安全数学/位运算函数，额外提供 `lut1d(name, n, fn, x_min, x_max)`（返回带 `:sample(x)` 线性插值的 FFI `float[]` 1D 查找表）、`install_nan_safe_math()` / `uninstall_nan_safe_math()` |
| `B.opt.FrameArena.new(opts)` / `B.opt.arena.new(opts)` | 帧级竞技场分配器：`:begin_frame()`（按 `rendering_id` 自动复位）、`:reset()`、`:table(narr, nrec)`、`:f32(n)`、`:f64(n)`、`:i32(n)`、`:u32(n)`、`:stats()` |
| `B.opt.Pool` / `B.opt.pool` | 全局命名静态复用池：`.f32(tag, n)`、`.f64(tag, n)`、`.i32(tag, n)`、`.u32(tag, n)`（返回 `buf, cap`，自动按 2 的幂扩容）、`.table(tag, narr, nrec)`（返回已清空的复用表）、`.clear_all()` |
| `B.opt.SoAVec3.new(cap[, dtype])` / `B.opt.soa_vec3(cap[, dtype])` | Structure-of-Arrays 三维浮点容器（`dtype`: `"f32"` 默认 / `"f64"`），使用 FFI 连续数组消除 Lua 表装箱；方法：`:reset()`、`:reserve(n)`、`:push(x,y,z)`（返回 0 基索引）、`:get(i)`、`:set(i,x,y,z)`、`:swap_remove(i)`、`:fill(x,y,z,n)` |
| `B.opt.poly_batch(max_quads[, opts])` | 零 GC 批量四边形绘制器（自动打包为 AviUtl2 归一化顶点数组并单次/分块提交 `obj.drawpoly`）：`:begin(w, h[, opts])`、`:quad(x0..z3, u0..v3)`、`:sprite(cx,cy,cz, hw,hh, rot_rad, u0,v0,u1,v1)`、`:sort_back_to_front(cam_x,cam_y,cam_z)`、`:flush(alpha)` |

#### C. 多级缓存、着色器打包、乒乓缓冲与 `PerfOpt` 快速通道

| 函数签名 | 返回值 | 说明 |
|---|---|---|
| `B.opt.memo_hash(...)` | `int32` | 零字符串分配的多参数 FNV-1a 数值签名哈希 |
| `B.opt.memo(key, sig, compute_fn[, max_entries])` / `B.opt.lru(...)` | `val, hit` | 命名空间 LRU 记忆化缓存（默认容量上限自动淘汰冷项） |
| `B.opt.memo_stats(key)` / `B.opt.memo_invalidate([key])` | `table` / `nil` | 查询命中率/淘汰统计或失效指定/全部命名空间 |
| `B.opt.frame_cache` | `table` | 绑定当前 `rendering_id` 的单帧共享缓存：`.get(key, sig)`、`.set(key, sig, val)`、`.get_or_compute(key, sig, fn)`、`.clear()` |
| `B.opt.shader_pack` / `B.opt.cb(n)` | `table` | 零分配 HLSL 常量表复用器：`.cb(n)`、`.pack4(...)`、`.pack8(...)`、`.pack12(...)`、`.pack16(...)` |
| `B.opt.PingPong(buf_a, buf_b)` / `B.opt.shader_pack.pingpong(...)` | `PingPong` | 多 Pass 着色器零分配乒乓调度器：`:begin(src_buf)`、`:pixelshader(name, consts, blend, sampler, extra)`、`:finish_into(name, final_target, consts, blend, sampler, extra)`、`:finish(final_target)` |
| `B.opt.gpu_fast(op, params)` | `ok, backend[, res]` | 一键走 `PerfOpt::Dispatch` 预编译 DXBC 快路径；支持 `op`: `"blur"`/`"fast_blur"`、`"glow"`/`"fast_glow"`、`"outline"`/`"shadow"`、`"resize"`/`"anime4k"`、`"chromakey"`/`"oklab_key"`、`"noise"`/`"grain"`、`"stats"`/`"histogram"`/`"bbox"`（`stats` 会直接返回 GPU 1.2 KB 规约统计表） |

#### D. 微秒级性能剖析、Trace Abort 透视与回读审计

| 函数签名 | 返回值 | 说明 |
|---|---|---|
| `B.opt.now_us()` / `B.opt.set_clock(fn_us)` | `number` | 高精度微秒时钟（优先走 `PerfOpt.qpc_us()`，其次 `obj.getinfo("clock")`） |
| `B.opt.profile_begin(tag)` / `B.opt.profile_end(tag)` | `start_us` / `dt_us, gc_kb` | 区间微秒耗时与 Lua GC 增量测量（若存在 `PerfOpt` 自动上报至停靠监控窗） |
| `B.opt.profile(tag, fn, ...)` | `r1..r4` | 包装单次函数调用并记录耗时 |
| `B.opt.profile_report([tag])` / `B.opt.profile_reset([tag])` | `table` / `nil` | 获取按 EMA 耗时降序排列的报告（含 `calls`, `last_us`, `ema_us`, `p95_us`, `max_us`） |
| `B.opt.trace_audit.start([reset])` / `.stop()` / `.report()` | `ok, msg` / `table` | 通过 `jit.attach` 实时捕获 LuaJIT Trace 编译成功数与 Abort/NYI 热点位置（等价平铺函数：`B.opt.trace_audit_start([reset])`、`B.opt.trace_audit_stop()`、`B.opt.trace_audit_report()`） |
| `B.opt.readback_audit_start()` / `B.opt.readback_audit_stop()` / `B.opt.readback_audit_report()` / `B.opt.readback_audit_reset()` | `table` | 统计脚本期间 `obj.getpixeldata`、`obj.putpixeldata`、`getpixel`/`putpixel`/`copypixel` 触发次数与总回读阻塞微秒数 |


---

### 1.10 跨图层通信总线 `B.bus`

`B.bus` 为跨图层取色、摄像机自动追随、音频 MIR 共享、零拷贝 GPU 亮度图槽、骨骼 IK、伪编组及可堆叠粒子管线提供有界内存的统一全局总线（底层存储在 `_G._AUL2_BUS`，内置容量上限与过期帧自动淘汰：`MAX_BUS_SLOTS = 64`、`MAX_LUMA_SLOTS = 16`、`MAX_PARTICLE_ENTRIES = 256`）。

| 函数签名 | 返回值 | 说明 |
|---|---|---|
| `B.bus.raw()` | `table` | 返回或初始化底层 `_G._AUL2_BUS` 根表 |
| `B.bus.set_color(ch, data)` / `B.bus.get_color(ch)` | `data \| nil` | 写入或读取颜色/Oklab 色板通道（`ch` 支持 `1..64` 整数或非空字符串键；`data == nil` 删除槽位） |
| `B.bus.set_target(slot, x, y, z[, frame])` / `B.bus.get_target(slot)` | `table \| nil` | 写入或读取 3D 摄像机追踪目标点 `{ x, y, z, frame }`（支持就地复写防 GC、直接传表 `set_target(slot, tbl)` 或全 `nil` 清除；`frame` 缺省取 `obj.frame`） |
| `B.bus.set_audio(ch, data)` / `B.bus.get_audio(ch)` | `data \| nil` | 写入或读取跨图层音频 MIR 指标通道（供 `@音声バス`、`@間引と音連動`、`@変色と音` 共享） |
| `B.bus.set_buffer(slot, meta)` / `B.bus.get_buffer(slot)` | `meta \| nil` | 写入或读取共享图像缓存元信息（`1..64` 或字符串键） |
| `B.bus.luma_cache_name(slot)` | `string` | 将 `slot` 夹紧至 `1..16` 并返回规范 GPU 缓存名 `"cache:aul2_luma_<slot>"`（0 次 CPU 回读） |
| `B.bus.set_luma(slot, meta)` / `B.bus.get_luma(slot)` | `meta \| nil` | 写入或读取亮度/遮罩缓存槽 `1..16` 的元信息（如 `{ channel, w, h, frame, valid }`） |
| `B.bus.set_bone(slot, data)` / `B.bus.get_bone(slot)` | `data \| nil` | 写入或读取跨图层 2D/3D 骨骼链与 FABRIK 节点数据 |
| `B.bus.set_group(slot, data)` / `B.bus.get_group(slot)` | `data \| nil` | 写入或读取伪编组父子变换总线数据 |
| `B.bus.particle_pipe(obj_id, frame, reset)` | `table` | 获取或复用可堆叠粒子管线状态 `{ id, frame, particles, count }`；`obj_id` 缺省取 `obj.layer or 1`；`reset` 为 `true` 或非零数值时用 `table.clear` 零 GC 清空复用，条目超 `256` 自动清理过期帧 |

#### 活跃 `_G._AUL2_BUS` 通道总览

| 通道键名 | 发布端 → 消费端 | 载荷结构与用途 |
|---|---|---|
| `audio` | `@音声バス` → `@間引と音連動`、`@変色と音`（`B.bus.set_audio`/`get_audio`） | 6 项音频 MIR 指标（频段能量、节拍/鼓点与帧号） |
| `lights3d` | `@3D光源` → `@3D材質光`、`@3D点群`、`@画素3D展開` | 共享 3D 多灯光槽表（`slots`：点光/平行光/聚光灯位置、方向、颜色与强度） |
| `buffers` | `@共有バッファ` → `@高度合成`、`@レンズボケ`、`@光学波紋`、`@画像モーフ`、`@背景差分抜`、`@色彩スコープ`（`B.bus.set_buffer`/`get_buffer`） | 跨图层共享图像缓存元信息（宽高、帧号与缓存引用） |
| `luma`（底层键 `luma_masks` / `lumamap`） | `@輝度マップ保存` → `@ハーフトーン抜`、`@図形マスク`、`@輝度伸縮光`（`B.bus.set_luma`/`get_luma` + `cache:aul2_luma_1..16`） | 零拷贝 GPU 亮度/遮罩槽 `1..16` 元信息（通道、尺寸、帧号与有效标志） |
| `groups` | `@疑似グループ` ↔ `@疑似グループ`、`@個別遅延`（`B.bus.set_group`/`get_group`） | 伪编组父层变换与四元数公转槽数据 |
| `bones` | `@ボーンIK` → `@ボーンIK`、`@パペット`（`B.bus.set_bone`/`get_bone`） | 2D/3D 骨骼链与 FABRIK 逆运动学关节坐标槽 |
| `cam_targets` | `@追従目標点` → `@自動追従`、`@移動軌跡線`、`@3D光源`、`@色取得`、`@3D点群`（`B.bus.set_target`/`get_target`） | 3D 摄像机与运动轨迹追踪目标点 `{ x, y, z, frame }` |
| `bezier`（镜像键 `bezier_slots`） | `@ベジェ軌道` → `@ベジェ速度` | 257 点单调 `x → y` LUT 与曲线控制槽，供 Newton-Raphson 轨道缓动读取 |
| `trackline` | `@Trackingライン` → `@Trackingライン適用` | 2D/3D 追踪路径采样点 `pts`、基坐标偏移 `ox/oy/oz`、`is3d` 与 `frame`（槽 `1..16`） |
| `kinematics` | `@レイヤ連動駆動` → `@レイヤ連動駆動`、`@Trackingライン適用`、`@個別遅延`、`@自動追従` | 按槽记录的图层位置、速度、加速度、旋转、缩放与不透明度逐帧历史 |
| `layout_slots` | `@座標レイアウト槽`（父层快照 → 子层变形） | 个别对象坐标布局快照（`ox..oz`, `rx..rz`, `zoom`, `alpha`），用于重排变形 |
| `param_slots` | `@座標レイアウト槽`（发送 → 接收） | 跨图层全变换参数总线（`x..z`, `ox..oz`, `cx..cz`, `rx..rz`, `sx..sz`, `zoom`, `aspect`, `alpha`） |
| `gradients` | `@グラデ地図` ↔ `@TA空間場` | 共享多色标 Oklab 渐变表（`stops[1..8]`：`{ r, g, b, p }`）与跨层渐变插值 |
| `table_cells` | `@テーブル罫線` → `@バス追従配置` | 表格各单元格中心坐标与宽高表（`[slot]` 与 `.latest`），用于自动入格排布 |
| `stroke_tip` | `@塗りと焦げ` → `@バス追従配置` | 实时笔迹前端位置与切线角度 `{ x, y, deg, frame }`（按图层与最新记录） |
| `custom_tr` | `@編集画面UI` → 自定义脚本 | 4 通道自定义轨道条 HUD 控件输出（`a..d`、`[1..4]`、归一化 `raw_a..raw_d`、`min`/`max`） |
| `ignore_mid`（及 `ignore_mid_layer`） | `@中点無視設定` → `@中点無視` | 忽略中间点掩码集合 `mask`、整体化开关 `all`、缓动类型 `ease`、`penner` 编号与 `frame` |
| `particle_hooks` | 自定义脚本 → `@粒子出力` | 逐粒子自定义 Lua 回调表 `_G._AUL2_BUS.particle_hooks[hook_id]`（`function(particle, ctx)`） |

---

### 1.11 原生插件能力探测 `B.caps` / `B.has_plugin`

无需手工 `pcall(obj.module, ...)`，统一惰性探测并缓存全部 10 个 Aul2Box 原生模块及任意第三方 `obj.module` 的就绪状态；当宿主更换 `obj.module` 函数引用或调用 `B.reset_core_probe()` 时自动失效缓存。

| 函数签名 | 返回值 | 说明 |
|---|---|---|
| `B.caps([refresh])` | `table` | 返回含 10 个布尔键的缓存表：`{ core, gfx, perfopt, audio, mesh3d, smartfx, particlefx, compkit, colorio, textvec }`；`refresh == true` 强制重新探测（`audio` 自动探测 `AudioKit` 并回退 `AudioKit_Bridge`） |
| `B.has_plugin(name)` | `boolean` | 探测指定插件是否已加载：`name` 支持短键（如 `"core"`、`"gfx"`、`"audio"`、`"compkit"`）、规范模块名（如 `"aul2box_core"`、`"GfxCore_GPU"`、`"AudioKit_Bridge"`）或任意第三方 `obj.module` 名称 |

---

### 1.12 Oklch 感知和谐配色与 WCAG 2.1 对比度 `B.harmony`

所有配色函数在感知均匀的 **Oklch** 空间旋转色相，并在保持亮度 `L` 与色相 `h` 不变的前提下通过 **12 步二分法色度域映射（Gamut Mapping）** 将结果严格裁剪回合法 sRGB 色域；输入颜色同时兼容 `0xRRGGBB` 整数、`"RRGGBB"` / `"#RRGGBB"` 十六进制字符串与 `{r, g, b}` 表。

| 函数签名 | 返回值 | 说明 |
|---|---|---|
| `B.harmony.complement(hex)` | `hex` (`0xRRGGBB`) | 返回 Oklch 互补色（色相 `+180°`） |
| `B.harmony.triad(hex)` | `c0, c120, c240` | 返回三等分和谐色组（`0°`, `+120°`, `+240°`） |
| `B.harmony.analogous(hex[, deg=30])` | `c_minus, c0, c_plus` | 返回邻近色组（`-deg`, `0°`, `+deg`） |
| `B.harmony.split_complement(hex[, deg=30])` | `c0, c1, c2` | 返回分裂互补色组（`0°`, `180° - deg`, `180° + deg`） |
| `B.harmony.tetrad(hex)` | `c0, c90, c180, c270` | 返回四色矩形配色组（`0°`, `+90°`, `+180°`, `+270°`） |
| `B.harmony.relative_luminance(hex)` | `number` `[0, 1]` | 按 WCAG 2.1 规范计算 Rec.709 线性相对亮度 `0.2126*R + 0.7152*G + 0.0722*B` |
| `B.harmony.contrast_ratio(c1, c2)` | `number` `[1, 21]` | 计算两色之间的 WCAG 2.1 对比度 `(Lmax + 0.05) / (Lmin + 0.05)`（AA 正文要求 `>= 4.5`） |
| `B.harmony.best_text_color(bg_hex[, light_hex=0xffffff, dark_hex=0x000000])` | `best_hex, ratio` | 在浅色/深色候选中自动选择与背景对比度更高的文字颜色并返回对应对比度 |

---

### 1.13 LuaJIT 2.1 UTF-8 安全 CJK 字符串工具 `B.utf8`

弥补 LuaJIT 2.1（基于 Lua 5.1 标准库）缺少原生 `utf8` 库的短板，严格遵循 RFC 3629 校验（拒绝过长编码与 UTF-16 代理项 `0xD800..0xDFFF`，非法字节安全步进 1 字节并返回 `0xFFFD`）。

| 函数签名 | 返回值 | 说明 |
|---|---|---|
| `B.utf8.codepoint(s[, byte_pos=1])` | `cp \| nil, next_byte_pos` | 解码字节偏移 `byte_pos`（支持负索引）处的 Unicode 码点并返回下一字符字节位置 |
| `B.utf8.len(s)` | `integer` | 统计 UTF-8 字符数（非字节数） |
| `B.utf8.char(...)` | `string` | 将 0..N 个 Unicode 码点编码为 UTF-8 字符串（自动跳过非法码点与代理项，复用内部缓冲） |
| `B.utf8.chars(s)` | `string[]` | 将字符串拆分为按字符索引的 UTF-8 单字符数组（`table.new` 预分配） |
| `B.utf8.sub(s, i[, j=-1])` | `string` | 按**字符位置**截取子串，支持负索引（与 Lua `string.sub` 语义一致但不切断多字节中文/日文/韩文/Emoji） |
| `B.utf8.is_cjk(cp_or_str)` | `boolean` | 判断码点或首字符是否属于中日韩文字与全角符号（覆盖 CJK 统一表意文字、扩展 A 及扩展 B–G `0x20000..0x323AF`、平假名、片假名、CJK 标点、兼容表意与全角区） |

---

### 1.14 时间轴进度与交错动画辅助 `B.time`

专为时间轴动画、逐字交错入场（Stagger）与周期循环波形设计的 NaN 安全无状态辅助函数。

| 函数签名 | 返回值 | 说明 |
|---|---|---|
| `B.time.progress(frame, total[, in_f=0, out_f=total])` | `number` `[0, 1]` | 计算区间归一化进度；当 `out_f < 0` 时自动从末端倒数（`end_f = total + out_f`），对 `span <= 0` 与非有限值安全防护 |
| `B.time.stagger(t, idx, num[, overlap=0.5])` | `number` `[0, 1]` | 计算第 `idx`（0 基，`0..num-1`）个元素在总进度 `t ∈ [0,1]` 下的交错子进度；`overlap ∈ [0,1]` 控制相邻元素重叠比例 |
| `B.time.loop(t[, period=1.0])` | `number` `[0, period)` | 周期锯齿循环取模（`period <= 0` 返回 `0.0`） |
| `B.time.pingpong(t[, period=1.0])` | `number` `[0, period]` | 对称往复三角波（半周期为 `period`，`0 → period → 0` 往复） |
| `B.time.posterize(t[, steps=1.0])` | `number` | 时间阶梯量化（抽帧卡顿效果 `math.floor(t * steps) / steps`） |

---

### 1.15 精确 2D 多边形几何运算 `B.poly`

基于 Shewchuk 自适应精确方向谓词 `B.orient2d` 与精确绕数算法构建的纯 LuaJIT 2D 多边形布尔与偏置库。所有输入自动识别三种点列格式：**`{{x, y}, ...}`**、**`{{x = x, y = y}, ...}`** 与 **扁平数组 `{x1, y1, x2, y2, ...}`**（`poly.area` 还额外支持多边形列表 `{{{x,y},...}, ...}`）。

| 函数签名 | 返回值 | 说明 |
|---|---|---|
| `B.poly.area(pts)` | `number` | 计算 2D 多边形有向面积（鞋带公式：`> 0` 为逆时针 CCW，`< 0` 为顺时针 CW；传入多边形列表时返回总面积） |
| `B.poly.is_ccw(pts)` | `boolean` | 判断多边形绕向是否为逆时针（`poly.area(pts) > 0.0`） |
| `B.poly.clip_convex(subject, clip)` | `ring` (`{{x,y},...}`) | Sutherland-Hodgman 凸多边形裁切，自动去除退化重复点与共线冗余点 |
| `B.poly.boolean_op(polyA, polyB, op)` | `ring[]` | 支持任意简单凹多边形的精确 2D 布尔运算（`op` 支持 `"union"`、`"intersect"`/`"intersection"`、`"diff"`/`"difference"`/`"subtract"`），采用精确边求交 + 共线切分 + 绕数分类 + 最小顺时针转角闭环追踪，结果按有向面积降序排列 |
| `B.poly.offset(pts, dist[, miter_limit=2.0])` | `ring` (`{{x,y},...}`) | 有向多边形外扩（`dist > 0`）或内缩（`dist < 0`），外尖角超 `miter_limit` 自动精确倒斜角（Bevel）限制长度，内缩翻转坍缩时安全返回空表 `{}` |

---

### 1.16 一等 2D 数学体系（`B.vec2`、`B.mat2d`、`B.mat3`、`B.aabb2`、`B.obb2`、`B.rect`）

零 GC 标量/对象双模式 2D 向量代数、SVG/Canvas 风格 2×3 仿射矩阵与预分配变换栈、3×3 单应性透视矩阵及 2D 包围盒图元。

| 命名空间 / 签名 | 返回值 | 说明 |
|---|---|---|
| `B.vec2(x, y)` / `B.vec2.add/sub/mul/div/scale` | `vec2` 或 `x, y` | 支持元表运算符重载（`+` `-` `*` `/` 取负 `==` `tostring`）与零 GC 标量双返回值调用 |
| `B.vec2.dot`, `cross`, `len2`, `len`, `norm`, `perp`, `rot`, `angle`, `angle_between` | `number` / `x, y` | 点积、2D 叉积、长度、安全归一化、逆时针 90° 法向、旋转、夹角 |
| `B.vec2.lerp`, `slerp`, `clamp_len`, `reflect`, `project`, `dist2`, `dist`, `min`, `max`, `abs`, `floor` | `x, y` / `number` | 线性与球面 2D 插值、长度截断、反射、投影与逐分量运算 |
| `B.mat2d.identity/translate/rotate/scale/skew/mul/det/invert` | `mat2d` (`{a,b,c,d,tx,ty}`) | 2×3 仿射矩阵全套运算（均支持传入复用 `out` 表实现零 GC） |
| `B.mat2d.transform_pt/transform_vec/transform_poly`, `decompose`, `compose` | `x, y` / `pts` / TRS | 变换点/方向向量/多边形；分解与合成 `(tx, ty, rot, sx, sy, skew)` |
| `B.mat2d.stack()` | `Stack` | 预分配层级变换栈：`:depth()`, `:current()`, `:reset()`, `:push()`, `:pop()`, `:concat(m)`, `:translate(tx,ty)`, `:rotate(rad)`, `:scale(sx,sy)`, `:skew(kx,ky)`, `:transform_pt(x,y)`, `:transform_vec(x,y)` |
| `B.mat3.identity/mul/det/invert/from_mat2d/from_quad/apply_pt` | `mat3[9]` / `x, y` | 3×3 单应性矩阵、四点透视求解（`from_quad`）与透视点映射（`apply_pt`） |
| `B.aabb2.from_pts/union/overlaps/intersect/contains_pt/pad/expand/center/size` | `aabb` / `bool` / 标量 | 轴对齐包围盒 `{minx, miny, maxx, maxy}` |
| `B.obb2.new(cx,cy,hx,hy,angle)`, `corners`, `aabb`, `contains_pt`, `sat_overlap(a,b)` | `obb` / `bool` | 旋转 2D 有向包围盒与精确分离轴定理（SAT）相交检测 |
| `B.rect.from_pts/from_aabb/to_aabb/union/overlaps/intersect/contains_pt/pad/inset/expand/center/size/anchor/fit_aspect` | `rect` (`{x,y,w,h}`) | UI 排版矩形工具集，含 `fit_aspect(container, src_w, src_h, mode)`（`"contain"` / `"cover"` / `"fill"`） |

---

### 1.17 2D 贝塞尔曲线完整工具与 John Hobby 审美样条（`B.bezier2`、`B.hobby_curve`）

| 函数签名 | 返回值 | 说明 |
|---|---|---|
| `B.bezier2.q_to_cubic(x0,y0, x1,y1, x2,y2)` | `8 numbers` | 二次贝塞尔精确升阶为三次贝塞尔 |
| `B.bezier2.eval/deriv/deriv2/tangent/normal/curvature(t, x0,y0, x1,y1, x2,y2[, x3,y3])` | `x, y` / `number` | 支持二次（6 坐标）与三次（8 坐标）求值、一/二阶导、单位切线/法线与有符号曲率 $\kappa(t)$ |
| `B.bezier2.split(t, ...)` | `left, right` | 精确 de Casteljau 曲线分割 |
| `B.bezier2.extrema(...)` / `tight_bbox(...)` | `ts` / `minx,miny,maxx,maxy` | 解析 $x,y$ 极值点与紧致包围盒 |
| `B.bezier2.length(..., t_end)` / `arc_lut(..., n_segs)` | `number` / `lut` | GL5 弧长积分与等弧长查表（`lut.t_at_s(s_norm)`, `lut.eval_s(s_norm)`） |
| `B.bezier2.closest_pt(px, py, ...)` | `t, cx, cy, dist` | 曲线最近点求解（采样括号 + Newton-Raphson 精化） |
| `B.bezier2.intersect(c1, c2[, tol])` | `hits[]` | 曲线-曲线细分求交（返回 `{t1, t2, x, y}`） |
| `B.bezier2.flatten(..., tol)` / `offset_approx(dist, ..., tol)` | `pts` / `cubics[]` | 自适应平坦度折线离散与 Tiller-Hanson 平行等距偏移近似 |
| `B.hobby_curve(pts[, closed=false, tension=1.0])` | `cubics[]` | John D. Hobby (1986) MetaPost/Illustrator 审美 $G^2$ 平滑三次样条（三对角拟曲率方程精确求解） |

---

### 1.18 完整 IQ 2D SDF 图元库与 CSG / 域操作符（`B.sdf`）

共 **36** 个函数（**22** 个精确解析 IQ 2D SDF 图元 + **14** 个布尔 CSG、圆角、域重复与梯度算子）：

| 类别 | 函数清单（`B.sdf.*`） |
|---|---|
| **解析 2D 图元（22 个）** | `circle(px,py,r)`, `box(px,py,bx,by)`, `rounded_box(px,py,bx,by,r_tr,r_br,r_tl,r_bl)`, `oriented_box(px,py,ax,ay,bx,by,th)`, `chamfer_box(px,py,bx,by,chamfer)`, `segment(px,py,ax,ay,bx,by)`, `capsule(px,py,ax,ay,bx,by,r)`, `triangle(px,py,x0,y0,x1,y1,x2,y2)`, `polygon(px,py,poly)`, `ngon(px,py,r,n)`, `star(px,py,r,n,m)`, `pie(px,py,half_ang,r)`, `arc(px,py,half_ang,ra,rb)`, `ring(px,py,a,b,c)`, `ellipse(px,py,a,b)`, `parabola(px,py,k)`, `horseshoe(px,py,half_ang,r,w_len,w_th)`, `cross(px,py,bx,by,r)`, `heart(px,py,scale)`, `egg(px,py,ra,rb)`, `moon(px,py,d,ra,rb)`, `bezier(px,py,ax,ay,bx,by,cx,cy)` |
| **CSG 与平滑混合（9 个）** | `op_union(a,b)`, `op_sub(a,b)`, `op_isect(a,b)`, `op_smin(a,b,k)`, `op_smax(a,b,k)`, `op_smin_exp(a,b,k)`, `smin_cubic(a,b,k)`, `op_chamfer_union(a,b,r)`, `op_stairs_union(a,b,r,n)` |
| **壳层、域重复与梯度（5 个）** | `op_onion(d,th)`, `op_round(d,r)`, `op_repeat(px,py,sx,sy[,lx,ly])`, `op_repeat_polar(px,py,n)`, `grad2d(fn,px,py[,eps])` |

---

### 1.19 光谱颜料混色、精确 Oklch 色域裁切与 2D 合成（`B.mixbox`、`B.oklch_gamut_clip`、`B.blend2d`）

| 函数签名 | 返回值 | 说明 |
|---|---|---|
| `B.mixbox.rgb_to_latent(sr, sg, sb)` | `cR, cY, cB, cW, resR, resG, resB` | 将 sRGB 分解为双常数 7 波段 Kubelka-Munk RYBW 颜料潜空间浓度与线性残差 |
| `B.mixbox.latent_to_rgb(cR, cY, cB, cW, resR, resG, resB)` | `sr, sg, sb` | 从 Kubelka-Munk 颜料潜空间重建 sRGB 颜色 |
| `B.mixbox.mix(r1,g1,b1, r2,g2,b2, t)` / `mix_hex(h1, h2, t)` / `mix_n(colors, weights)` | `r, g, b` / `hex` | 物理减色颜料混合（例如蓝 + 黄自然混合出鲜明绿色，不再发灰） |
| `B.oklch_gamut_clip(L, C, h[, mode="preserve_L"])` | `sr, sg, sb, L_out, C_out` | Bjorn Ottosson 精确 Oklch 尖点求交 sRGB 色域映射（`mode`: `"preserve_L"`, `"adaptive"`/`"soft"`, `"project_cusp"`, `"project_05"`） |
| `B.blend2d.clear/src/dst/src_over/dst_over/src_in/dst_in/src_out/dst_out/src_atop/dst_atop/xor` | `r, g, b, a` | 全部 12 种精确预乘 Porter-Duff 合成算子（`B.blend2d.porter_duff(op, ...)`） |
| `B.blend2d.blend_rgb(mode, sr,sg,sb, dr,dg,db)` / `B.blend2d.composite(mode, sr,sg,sb,sa, dr,dg,db,da[, opacity=1])` | `r, g, b[, a]` | 完整 W3C 可分/不可分混合模式（含 `normal`, `multiply`, `screen`, `overlay`, `color_dodge/burn`, `hard/soft_light`, `difference`, `exclusion`, `hue/saturation/color/luminosity`, `oklab`, `spectral`） |

---

### 1.20 2D 自动动态图形排版引擎（`B.layout2d`）

| 函数签名 | 返回值 | 说明 |
|---|---|---|
| `B.layout2d.flex(container, items[, opts])` | `rects[]` (`{x,y,w,h,cx,cy,...}`) | CSS Flexbox 排版引擎：支持 `direction`（`"row"`/`"column"`）、`wrap`、`justify`、`align`、`gap`、`padding` 与单项 `grow`/`shrink`/`basis`/`align_self` |
| `B.layout2d.grid(container, items[, opts])` | `rects[]` | 2D 网格排版：支持定宽、`fr` 弹性轨道、`cols`/`rows`、`col_gap`/`row_gap`、`padding` 与 `col_span`/`row_span` |
| `B.layout2d.anchor(container, items)` | `rects[]` | 响应式锚点定位排版（`anchor_x`/`anchor_y`、`pivot_x`/`pivot_y`、`offset_x`/`offset_y`、`margin_*`） |

---

### 1.21 精确 2D 可见多边形、多尺度 Truchet、Penrose 密铺与次级运动（`B.geom2d_extra`）

| 函数签名 | 返回值 | 说明 |
|---|---|---|
| `B.geom2d_extra.visibility_poly(ox, oy, segments[, max_radius])` | `ring` (`{{x,y},...}`) | 精确 $O(N \log N)$ 角扫描 2D 可见性多边形（适配 2D 射线阴影与照明） |
| `B.geom2d_extra.truchet_multiscale(x0, y0, size, max_depth, seed, split_prob)` | `tiles[]` | 四叉树多尺度 Truchet 曲线瓦片生成器 |
| `B.geom2d_extra.penrose_tiling(mode, radius, subdivisions)` | `tiles[]` | 精确非周期 Penrose P2（风筝与飞镖）/ P3（菱形）细分密铺生成器 |
| `B.geom2d_extra.squash_stretch(vx, vy[, strength, max_scale])` | `sx, sy, angle` | 面积守恒（$s_x \cdot s_y = 1$）速度对齐挤压拉伸变换 |
| `B.geom2d_extra.follow_through(vals, delay, spr, zeta, dt)` | `vals_out[]` | 弹簧耦合延迟跟随次级运动链 |
| `B.geom2d_extra.overshoot_ease(t[, freq, decay, amp])` | `number` | 解析阻尼正弦过冲缓动 |
| `B.geom2d_extra.wiggle(t[, freq, amp, octaves, amp_mult, seed])` | `dx, dy` | 平滑 AE 兼容多倍频程序化 2D 抖动 |
| `B.geom2d_extra.path_follow_2d(pts, t[, closed, bank_amt])` | `x, y, angle, bank` | 等弧长路径跟随与曲率自适应倾斜角 |

---

### 1.22 统一 2D 原生核心封装（`B.phys2d`、视觉/IK/AI/生成）与 `@SDF_IQ2D` GPU 调度

优先委派至 `aul2box_core.mod2` 硬件加速实现，缺失原生模块时优雅降级至纯 Lua 实现：

| 类别 | 函数清单 |
|---|---|
| **2D 矢量 / 视觉封装** | `B.svg_path_parse(d[, flat_tol])`, `B.stroke_expand_2d(pts, width[, opts])`, `B.fft2d_forward(re, im, w, h)`, `B.fft2d_inverse(re, im, w, h)`, `B.phase_corr_2d(imgA, imgB, w, h)`, `B.guided_filter_2d(src, guide, w, h, radius, eps[, subsample])`, `B.canny_edges_2d(src, dst, w, h, low_th, high_th[, sigma])`, `B.detect_features_2d(src, w, h, max_pts, quality, min_dist)`, `B.ransac_homography_2d(src_pts, dst_pts, thresh, max_iters[, seed])`, `B.inpaint_2d(src, mask, dst, w, h, radius[, method])`, `B.skeleton_2d(mask, dst, w, h[, max_iters])`, `B.seam_carve_2d(src, dst, w, h, new_w, new_h)` |
| **2D IK / 寻路 / 群体 / 生成** | `B.ik2d_two_bone(rx,ry, tx,ty, l1,l2[, bend_dir])`, `B.ik2d_fabrik_limited(joints, target, limits, iters, tol)`, `B.path2d_astar(grid, w, h, sx,sy, gx,gy[, allow_diag])`, `B.crowd2d_orca_step(agents, dt, neighbor_dist, time_horizon)`, `B.blue_noise_2d(w, h, n_pts, seed)`, `B.wfc_2d(w, h, rules, seed[, max_attempts])` |
| **2D 刚体与关节 (`B.phys2d`)** | `B.phys2d.available()`, `create(scale)`, `add_body(h, ...)`, `add_polygon(h, ...)`, `add_plane(h, ...)`, `add_joint(h, ...)`, `raycast(h, x0,y0, x1,y1)`, `step(h, target_frame, fps, substeps)`, `get_bodies(h)`, `destroy(h)` |
| **`@SDF_IQ2D` GPU 快捷管线** | `B.sdf_iq2d_prim(target, opts)`, `B.sdf_iq2d_csg(target, opts)`, `B.mixbox_blend_gpu(target, src_a, src_b, opts)`, `B.guided_filter_gpu(target, src, guide, opts)`, `B.page_curl_lit(target, front, back, opts)` |

---

## Section 2 — `obj.module("aul2box_core")` 全量 221 个 C++20/AVX2 原生函数索引

`Script\aul2box_core.mod2` 是零 Lua 符号链接的官方 `module2.h` x64 原生模块（`RequiredVersion() == 2003500`，支持 LuaJIT 2.1 与 Lua 5.1 双 VM），通过 `local core = obj.module("aul2box_core")` 或 `local core = B.core()` 获取。

### 句柄生命周期与内存安全规范

- 所有 `*_create`、`bvh_build`、`lut3d_load_cube`、`flow_dis_compute`、`edt_exact`、`vmd_load` 等函数返回一个 **53-bit 加盐分代 `double` 句柄**（伪造或已销毁句柄调用时会触发 `set_error` 而绝不越界崩溃）。
- **显式释放**：不再使用时调用 `core.destroy(h)`（或对应 `phys2d_destroy` / `vmd_free`）。
- **自动 GC 托管（推荐）**：调用 `local guard = core.wrap_handle(h)` 获得带 `__gc` 元方法的代理表；当脚本不再引用 `guard` 且 Lua 垃圾回收触发时，底层句柄自动销毁。
- **监控与回收**：调用 `core.handle_count()` 监测实时存活句柄数，调用 `core.stats()` / `core.info()` 查看 RAM 占用与 AVX2 状态，调用 `core.purge_cache(kind)` 主动清理缓存。
- **像素缓冲约定**：所有接受 `data` / `dst` 的图像函数均接收 `obj.getpixeldata("object", "rgba")` 返回的 `PIXEL_RGBA`（Tightly-packed `w * h * 4` 字节直通 Alpha）Lua UserData。

---

### 2.1 运行时诊断、SIMD 控制与句柄管理（9 个）

| # | 函数名 | 参数 | 返回值与说明 |
|---:|---|---|---|
| 1 | `info` | `()` | `table { version, host_ver, avx2_hw, fma3_hw, avx512_hw, avx2_active, threads, ram_used, ram_budget, live_handles }` |
| 2 | `stats` | `()` | 同 `info()`，返回实时内存与句柄统计表 |
| 3 | `set_force_sse2` | `(force=false)` | `bool avx2_active`；设 `true` 强制回退 SSE2 核（便于精度/兼容性排查） |
| 4 | `set_ram_budget` | `(mb=512)` | `bool`；设置内存预算上限（`64..2048 MB`） |
| 5 | `purge_cache` | `(kind=0)` | `double freed_bytes`；清理指定类别（`0`=全部）内部缓存句柄 |
| 6 | `destroy` | `(h)` | `bool`；安全销毁任意类型的 `aul2box_core` 分代句柄 |
| 7 | `is_valid` | `(h)` | `bool`；检验句柄当前是否有效 |
| 8 | `handle_count` | `()` | `int`；返回当前全局存活句柄总数 |
| 9 | `wrap_handle` | `(h)` | `userdata_table`（带 `__gc` / `__tostring`）；托管句柄随 GC 自动释放 |

---

### 2.2 3D PBR 瓦片光栅化、几何处理与 BVH 光线求交（19 个）

| # | 函数名 | 参数 | 返回值与说明 |
|---:|---|---|---|
| 10 | `pbr_scene_create` | `(w=512, h=512, bg_r=0.02, bg_g=0.025, bg_b=0.035, bg_a=0.0)` | `handle`；创建 8×8 瓦片深度缓冲 PBR 场景（`w,h ∈ [1,4096]`） |
| 11 | `pbr_set_camera` | `(h, px,py,pz, tx,ty,tz, fov_deg=45, z_near=0.1, z_far=100)` | `bool`；设置透视相机位置、目标、视场角与裁剪面 |
| 12 | `pbr_add_light` | `(h, kind=0, x,y,z, r,g,b, radius=10, cast_shadow=true, dx,dy,dz, inner_deg=25, outer_deg=45)` | `int light_idx`；添加光源（最多 16 盏，`kind`: `0`=平行光 / `1`=点光 / `2`=聚光） |
| 13 | `pbr_set_ibl_sh` | `(h, coeffs27)` | `bool`；设置 L2 球谐环境光（27 元素浮点数组，9 阶 × RGB） |
| 14 | `pbr_bake_sh_from_env` | `(env_rgba, w, h)` | `double[27]`；从等距柱状环境贴图烘焙 L2 球谐系数 |
| 15 | `pbr_add_primitive` | `(h, kind="sphere", p0=1.0, p1=0.35, segs=24, rings=16, tx=0, ty=0, tz=0)` | `int mesh_idx`；添加程序化 3D 基元（`"sphere"`, `"cube"`, `"torus"`, `"plane"` 等） |
| 16 | `pbr_add_mesh` | `(h, verts_xyz, indices)` | `int mesh_idx`；导入扁平顶点与三角索引网格 |
| 17 | `pbr_load_obj` | `(h, path_or_text, is_text=false)` | `int mesh_idx`；加载 Wavefront `.obj` 文件或内联 OBJ 文本 |
| 18 | `pbr_set_material` | `(h, mesh_idx, r,g,b, metallic=0, rough=0.4, aniso=0, clearcoat=0, sheen=0, irid=0, film_nm=400, bump=0)` | `bool`；设置完整各向异性 GGX / 清漆 / 丝绒 / 薄膜干涉 PBR 材质 |
| 19 | `pbr_skin_dq` | `(verts_xyz, bone_idx, bone_wts, bone_dqs)` | `double[]`；Kavan 双四元数线性混合蒙皮（DQS）变形顶点 |
| 20 | `pbr_render` | `(h, dst_rgba, w, h_px, tonemap=0, exposure=0, punchy=0[, bg_alpha_ovr])` | `bool`；渲染 PBR 场景至 `dst_rgba`（`tonemap`: `0`=AgX / `1`=PBR Neutral / `2`=ACES / `3`=sRGB） |
| 21 | `geom_earcut` | `(pts_xy)` | `int[]`；Mapbox Earcut 2D 扁平多边形三角剖分 |
| 22 | `geom_extrude_bevel` | `(poly_xy, depth=0.5, bevel=0.05)` | `double[] verts, int[] indices`；2D 轮廓带倒角 3D 立体挤出 |
| 23 | `geom_subdivide_loop` | `(verts_xyz, indices, levels=1)` | `double[] verts, int[] indices`；Loop 三角网格曲面细分（`1..4` 级） |
| 24 | `geom_marching_squares` | `(field, w, h, iso=0.5)` | `double[] segs`；2D 标量场等值线提取（返回线段端点扁平坐标） |
| 25 | `geom_poisson_disk` | `(w=100, h=100, r=10, seed=42, max_pts=20000)` | `double[] pts_xy`；Bridson 蓝噪波泊松圆盘均匀采样 |
| 26 | `geom_fibonacci_sphere` | `(n=128)` | `double[] pts_xyz`；批量生成 `n` 个 Fibonacci 单位球面点（最多 200,000 点） |
| 27 | `bvh_build` | `(verts_xyz, indices)` | `handle`；构建 SAH 加速层次包围盒（BVH） |
| 28 | `bvh_raycast` | `(h, ox,oy,oz, dx,dy,dz, tmax=1e6)` | `hit, t, tri_idx, u, v, nx, ny, nz`；BVH 射线求交 |

---

### 2.3 AVX2 粒子系统、2D MacCormack 流体与统一 XPBD 物理（28 个）

| # | 函数名 | 参数 | 返回值与说明 |
|---:|---|---|---|
| 29 | `particle_create` | `(capacity=100000, seed=1337)` | `handle`；创建确定性 AVX2 SoA 粒子系统 |
| 30 | `particle_emit` | `(h, count=1000, shape="sphere", cx,cy,cz, radius=50, speed=20, life=5)` | `int emitted`；发射粒子（`shape`: `"sphere"`, `"box"`, `"ring"`, `"point"` 等） |
| 31 | `particle_add_field` | `(h, kind="curl", p0=0.02, p1=50, p2=1, p3=100, p4=5)` | `int field_count`；添加力场（`"curl"`, `"gravity"`, `"vortex"`, `"lorenz"`, `"aizawa"`, `"thomas"`, `"halvorsen"` 等） |
| 32 | `particle_clear_fields` | `(h)` | `bool`；清空全部附加力场 |
| 33 | `particle_set_sdf_collider` | `(h, edt_handle, restitution=0.5, friction=0.2)` | `bool`；绑定 `edt_exact` 生成的 2D 距离场作为粒子反弹碰撞体 |
| 34 | `particle_step_frame` | `(h, target_frame, fps=60, substeps=1)` | `int cur_frame`；确定性推进至 `target_frame`（支持周期快照时间轴回拖） |
| 35 | `particle_boids_step` | `(h, r_sep=15, r_nbr=35, dt=1/60)` | `bool`；执行一步空间哈希 Boids 群集（分离/对齐/凝聚） |
| 36 | `particle_sph_step` | `(h, h_rad=16, rho0=1, stiff=50, dt=1/60)` | `bool`；执行一步 SPH 光滑粒子流体力学更新 |
| 37 | `particle_sort_depth` | `(h, cam_x,cam_y,cam_z, fwd_x,fwd_y,fwd_z, back_to_front=true)` | `int alive`；按相机深度排序存活粒子 |
| 38 | `particle_build_ribbons` | `(h, max_ribbons=32, width=4.0)` | `double[] verts`；从粒子轨迹历史构建 Bishop 无扭转 3D 丝带顶点 |
| 39 | `particle_get_stats` | `(h)` | `table`（7 项统计：存活数、容量、当前帧等） |
| 40 | `particle_state_hash` | `(h)` | `string`；返回 64-bit 确定性状态校验哈希十六进制串 |
| 41 | `particle_render_rgba` | `(h, dst_rgba, w, h_px, cam_xyz, tgt_xyz, fov=45, size_scale=1, blend=0, col_a=-1, col_b=-1)` | `bool`；将粒子软光栅化写入 `dst_rgba`（`blend`: `0`=加法 / `1`=Alpha 混合） |
| 42 | `fluid_create` | `(gw=128, gh=128, visc=0.0002, vort=12, dissip=0.998)` | `handle`；创建 2D MacCormack 纳维-斯托克斯流体仿真器（`16..1024`） |
| 43 | `fluid_inject` | `(h, x, y, vx, vy, dr, dg, db, radius=8)` | `bool`；向指定坐标注入速度冲量与 HDR 染料 |
| 44 | `fluid_set_obstacle` | `(h, cx, cy, r=10)` | `bool`；在流体网格设置圆形障碍物 |
| 45 | `fluid_step_frame` | `(h, target_frame, fps=60)` | `int cur_frame`；确定性推进流体网格至目标帧 |
| 46 | `fluid_export_rgba` | `(h, dst_rgba, w, h_px, mode=0)` | `bool`；导出流体场图像（`mode`: `0`=染料 / `1`=速度 / `2`=涡度） |
| 47 | `fluid_get_stats` | `(h)` | `table stats, string hash`；返回网格统计与状态哈希 |
| 48 | `xpbd_create` | `(gx=0, gy=980, gz=0, floor_y=500, has_floor=true)` | `handle`；创建统一 XPBD 扩展位置动力学物理世界 |
| 49 | `xpbd_add_rigid` | `(h, px,py,pz, vx,vy,vz, mass=1, radius=10, restitution=0.4)` | `int rigid_id`；添加球形刚体 |
| 50 | `xpbd_add_cloth` | `(h, nx=10, ny=10, width=200, height=200, compliance=1e-6, bend_comp=1e-3)` | `int base_idx, int vert_count`；添加矩形布料网格（含距离与弯曲约束） |
| 51 | `xpbd_add_softbody` | `(h, verts_xy, tris_idx, compliance=1e-4)` | `int base_idx`；添加二维三角网格弹性软体 |
| 52 | `xpbd_fracture_voronoi` | `(h, width=400, height=400, num_sites=24, imp_x=0, imp_y=0, force=300, seed=101)` | `int spawned`；从冲击点生成 Voronoi 破碎刚体碎片 |
| 53 | `xpbd_step_frame` | `(h, target_frame, fps=60, substeps=6)` | `int cur_frame`；确定性步进物理世界（`substeps ∈ [1,16]`） |
| 54 | `xpbd_get_rigid` | `(h, rigid_id)` | `double[10]`；获取刚体位置、姿态四元数与速度状态 |
| 55 | `xpbd_get_cloth_verts` | `(h)` | `double[]`；获取全部布料/软体顶点当前 3D 坐标 |
| 56 | `xpbd_state_hash` | `(h)` | `string`；返回物理状态确定性校验哈希 |

---

### 2.4 色彩科学、色调映射、3D LUT 与 Wasserstein 迁色（20 个）

| # | 函数名 | 参数 | 返回值与说明 |
|---:|---|---|---|
| 57 | `srgb_to_linear` | `(r, g, b)` | `lr, lg, lb`；sRGB → 线性光 |
| 58 | `linear_to_srgb` | `(lr, lg, lb)` | `r, g, b`；线性光 → sRGB |
| 59 | `rgb_to_oklab` | `(r, g, b)` | `L, a, b`；sRGB → Oklab |
| 60 | `oklab_to_rgb` | `(L, a, b)` | `r, g, b`；Oklab → sRGB |
| 61 | `rgb_to_oklch` | `(r, g, b)` | `L, C, h`；sRGB → Oklch |
| 62 | `oklch_to_rgb` | `(L, C, h)` | `r, g, b`；Oklch → sRGB |
| 63 | `rgb_to_jzazbz` | `(lr, lg, lb, ref_nits=203)` | `Jz, az, bz`；线性 HDR RGB → JzAzBz |
| 64 | `jzazbz_to_rgb` | `(Jz, az, bz, ref_nits=203)` | `lr, lg, lb`；JzAzBz → 线性 HDR RGB |
| 65 | `ciede2000` | `(L1,a1,b1, L2,a2,b2)` | `double deltaE`；精确 CIE $\Delta E_{00}$ 色差 |
| 66 | `tonemap_agx` | `(r, g, b, exposure=0, punchy=false)` | `r, g, b`；AgX 色调映射 |
| 67 | `tonemap_pbr_neutral` | `(r, g, b)` | `r, g, b`；Khronos PBR Neutral 色调映射 |
| 68 | `tonemap_aces` | `(r, g, b)` | `r, g, b`；ACES Filmic 色调映射 |
| 69 | `tonemap_rgba_batch` | `(rgba, w, h, exposure=0, punchy=0)` | `bool`；AVX2 批量原地 AgX 图像色调映射 |
| 70 | `lut3d_load_cube` | `(path_or_text, is_text=false)` | `handle`；加载 `.cube` 3D LUT（`size ∈ [2,65]`） |
| 71 | `lut3d_create_identity` | `(size=33)` | `handle`；创建单位 3D LUT |
| 72 | `lut3d_eval` | `(h, r, g, b)` | `or, og, ob`；单点四面体插值求值 |
| 73 | `lut3d_apply_rgba` | `(h, rgba, w, h_px, strength=1.0)` | `bool`；AVX2 批量对 `rgba` 应用四面体 3D LUT |
| 74 | `lut3d_export_strip` | `(h, dst_rgba, w, h_px)` | `bool`；将 3D LUT 导出为 `(N*N) × N` 2D 条带图供 GPU 采样 |
| 75 | `lut3d_fill_strip` | `(dst_rgba, pw, ph, N, table_rgb)` | `bool`；直接将 `N^3*3` 浮点表写入 `(N*N) × N` 条带缓冲 |
| 76 | `color_transfer_wasserstein` | `(src_rgba, sw, sh, ref_rgba, rw, rh, iters=20)` | `handle`；计算切片 Wasserstein 最优传输色彩迁移并生成 3D LUT 句柄 |

---

### 2.5 DIS 光流、网格变形、抗锯齿重采样、精确 EDT 与抖动（13 个）

| # | 函数名 | 参数 | 返回值与说明 |
|---:|---|---|---|
| 77 | `flow_dis_compute` | `(prev_rgba, curr_rgba, w, h, levels=4)` | `handle`；计算多尺度稠密逆搜索（DIS）2D 光流场 |
| 78 | `flow_sample` | `(h, x, y)` | `vx, vy`；双线性采样 `(x, y)` 处光流矢量 |
| 79 | `flow_stats` | `(h)` | `mean_u, mean_v`；返回全局平均光流漂移 |
| 80 | `flow_warp_rgba` | `(h, src_rgba, dst_rgba, w, h_px, scale=1.0)` | `bool`；按光流场重投影扭曲图像 |
| 81 | `mls_deform_points` | `(pts_xy, p_src_xy, q_dst_xy, mode=0, alpha=1.0)` | `double[]`；Schaefer MLS 变形点集（`mode`: `0`=刚性 / `1`=相似 / `2`=仿射） |
| 82 | `mls_warp_rgba` | `(src_rgba, dst_rgba, w, h, p_xy, q_xy, mode=0, alpha=1.0)` | `bool`；MLS 柔性控制点整图扭曲 |
| 83 | `arap_create` | `(verts_xy, tris_idx, pin_indices)` | `handle`；预分解 2D As-Rigid-As-Possible Cholesky 刚性变形求解器 |
| 84 | `arap_solve` | `(h, target_xy, iters=6)` | `double[] verts_xy`；迭代求解 ARAP 变形顶点（`iters ∈ [1,20]`） |
| 85 | `ewa_warp_rgba` | `(src_rgba, dst_rgba, sw, sh, dw, dh, H9)` | `bool`；基于 3×3 单应矩阵 `H9` 的各向异性椭圆加权平均（EWA）抗锯齿重采样 |
| 86 | `lanczos3_resize_rgba` | `(src_rgba, dst_rgba, sw, sh, dw, dh, antialias=false)` | `bool`；高精度分离 Lanczos-3 缩放 |
| 87 | `edt_exact` | `(src_rgba, w, h, alpha_thresh=128)` | `handle`；Felzenszwalb-Huttenlocher $O(N)$ 精确欧氏有符号距离场（EDT） |
| 88 | `sdf_sample` | `(h, x, y)` | `dist, nx, ny`；采样精确有符号距离与单位外法线 |
| 89 | `dither_ostromoukhov` | `(rgba, w, h, levels=2)` | `bool`；Ostromoukhov 可变系数无虫纹误差扩散抖动（`levels ∈ [2,64]`） |

---

### 2.6 程序化噪波、湍流、毕奥-萨伐尔涡旋与 PRNG（19 个）

| # | 函数名 | 参数 | 返回值与说明 |
|---:|---|---|---|
| 90 | `simplex2s_2d` | `(x, y, seed=0)` | `v, dx, dy`；2D OpenSimplex2S 及解析梯度 |
| 91 | `simplex2s_3d` | `(x, y, z, seed=0)` | `v, dx, dy, dz`；3D OpenSimplex2S 及解析梯度 |
| 92 | `simplex2s_4d` | `(x, y, z, w, seed=0)` | `v, dx, dy, dz, dw`；4D OpenSimplex2S 及解析梯度 |
| 93 | `simplex2s_2d_batch` | `(xs, ys, seed=0)` | `double[] v, dx, dy`；AVX2 批量 2D 噪波（最多 200,000 点） |
| 94 | `simplex2s_3d_batch` | `(xs, ys, zs, seed=0)` | `double[] v, dx, dy, dz`；AVX2 批量 3D 噪波 |
| 95 | `curl_noise_2d` | `(x, y, seed=0[, edt_h, d0=20])` | `vx, vy`；2D 无散度旋度噪波（可选传入 `edt_h` 实现 Bridson 边界绕流） |
| 96 | `curl_noise_3d` | `(x, y, z, seed=0, freq=1.0)` | `vx, vy, vz`；3D 无散度旋度噪波 |
| 97 | `curl_noise_3d_batch` | `(xs, ys, zs, seed=0, freq=1.0, amp=1.0)` | `double[] vx, vy, vz`；AVX2 批量 3D 旋度场 |
| 98 | `perlin_worley` | `(x, y, seed=0)` | `double`；Nubis 体积云 Perlin-Worley 复合噪波 |
| 99 | `worley_smin` | `(x, y, k=0.1, seed=0)` | `smin_f1, edge_d, cell_id`；平滑最小 Worley 细胞距离与 Voronoi 边界距 |
| 100 | `gabor_noise` | `(x, y, freq=2, ang=0, bw=1, seed=0)` | `double`；各向异性带通 Gabor 噪波 |
| 101 | `phasor_noise` | `(x, y, freq=2, ang=0, bw=1, seed=0)` | `sin_phase, phase`；各向异性相量条纹噪波 |
| 102 | `turb_swiss` | `(x, y, oct=5, lac=2, gain=0.5, warp=0.15, seed=0)` | `val, dx, dy`；Swiss 侵蚀导数扭曲湍流 |
| 103 | `turb_jordan` | `(x, y, oct=5, lac=2, gain=0.5, damp=0.4, seed=0)` | `val, dx, dy`；Jordan 折叠山脊湍流 |
| 104 | `vortex_biot_savart` | `(x, y, z, filaments_arr)` | `vx, vy, vz`；3D 涡丝毕奥-萨伐尔诱导速度场 |
| 105 | `prng_philox` | `(c0, c1, c2, c3, k0=1, k1=2)` | `double[4]`；Philox4×32-10 四路 `[0,1)` 随机数 |
| 106 | `prng_pcg32` | `(seed=1)` | `double`；PCG32 单次 `[0,1)` 随机数 |
| 107 | `ign` | `(x, y)` | `double`；Interleaved Gradient Noise |
| 108 | `r2_seq` | `(n=1)` | `u, v`；Roberts 2D $R_2$ 低差异准随机序列 |

---

### 2.7 曲线、标架、动力学滤波、IK、最优传输、编码与线性代数（24 个）

| # | 函数名 | 参数 | 返回值与说明 |
|---:|---|---|---|
| 109 | `cubic_bezier` | `(t, x1=0.25, y1=0.1, x2=0.25, y2=1.0)` | `y, dy_dt`；高精度三次贝塞尔求值与斜率 |
| 110 | `spline_create` | `(pts_xyz, kind=0, T=0, C=0, B=0)` | `handle, total_len`；创建等弧长 3D 样条（`kind`: `0`=向心 Catmull-Rom / `1`=TCB） |
| 111 | `spline_eval_arclen` | `(h, s_norm)` | `px,py,pz, tx,ty,tz`；按归一化弧长 `s_norm ∈ [0,1]` 采样位置与单位切矢 |
| 112 | `rmf_bishop_frames` | `(pts_xyz, up_x=0, up_y=1, up_z=0)` | `double[]`；批量计算每点 9 分量 `{T, R, S}` Bishop 无扭转标架 |
| 113 | `dynamics2_create` | `(f=2, zeta=0.5, r=0, x0=0)` | `handle`；创建二阶动力学滤波器 |
| 114 | `dynamics2_step` | `(h, x, dt=1/60)` | `y, yd`；推进一步二阶动力学 |
| 115 | `one_euro_create` | `(f_min=1, beta=0.05, d_cut=1)` | `handle`；创建 One-Euro 自适应低通滤波器 |
| 116 | `one_euro_step` | `(h, x, dt=1/60)` | `y`；推进一步 One-Euro 滤波 |
| 117 | `fabrik_solve` | `(joints_xyz, tx,ty,tz, iters=12, tol=1e-5)` | `double[]`；FABRIK 3D 逆运动学链求解 |
| 118 | `ot_sinkhorn` | `(pts_a_xy, pts_b_xy, eps=0.05, iters=60)` | `double[] P`；熵正则 Sinkhorn 2D 最优传输矩阵（每侧上限 256 点） |
| 119 | `morph_hilbert_match` | `(pts_a_xyz, pts_b_xyz)` | `int[] perm`；基于 3D Hilbert 曲线的大规模等大小点云快速形变匹配 |
| 120 | `morton3d_encode` | `(x, y, z)` | `double code`；30-bit 3D Morton 编码（每轴 `0..1023`） |
| 121 | `hilbert3d_encode` | `(x, y, z)` | `double code`；30-bit 3D Hilbert 空间填充曲线编码 |
| 122 | `quat_slerp` | `(ax,ay,az,aw, bx,by,bz,bw, t=0.5)` | `qx, qy, qz, qw`；四元数球面插值（注意 `x,y,z,w` 序） |
| 123 | `quat_squad` | `(q4_16doubles, t=0.5)` | `qx, qy, qz, qw`；4 四元数 $C^1$ 球面三次样条插值（SQUAD） |
| 124 | `dual_quat_sclerp` | `(dq_a8, dq_b8, t=0.5, legacy=0)` | `double[8]`；双四元数 ScLERP 螺旋插值 |
| 125 | `dual_num_eval` | `(op="sin", a, da=1, b=0, db=0)` | `val, dval`；对偶数单/二元自动微分算子求值 |
| 126 | `svd3x3` | `(mat9)` | `double[9] U, double[3] S, double[9] V`；3×3 奇异值分解 |
| 127 | `eigen_sym3x3` | `(mat9)` | `double[3] vals, double[9] vecs`；3×3 对称矩阵特征值/特征向量 |
| 128 | `homography_dlt` | `(src_xy, dst_xy)` | `double[9] H`；DLT 四点以上透视单应矩阵求解 |
| 129 | `kabsch_align` | `(pts_a_xyz, pts_b_xyz, allow_scale=false)` | `double[9] R, double[3] t, double scale`；Kabsch / Umeyama 3D 点云刚体/相似配准 |
| 130 | `kalman_create` | `(q=0.01, r=0.1)` | `handle`；创建 1D 位置-速度线性卡尔曼滤波器 |
| 131 | `kalman_update` | `(h, meas, dt=1/60)` | `x, v`；更新卡尔曼滤波状态 |
| 132 | `savgol_filter` | `(arr, win=7, deg=2, deriv=0)` | `double[]`；Savitzky-Golay 保峰多项式平滑/数值求导滤波 |

---

### 2.8 音频 FFT 与音乐信息检索 MIR（4 个）

| # | 函数名 | 参数 | 返回值与说明 |
|---:|---|---|---|
| 133 | `audio_fft` | `(pcm_arr, win_kind=0, amplitude=false)` | `double[] mag, double[] phase`；实数 FFT 频谱幅度与相位（`win_kind`: `0`=Hann / `1`=Blackman–Harris / `2`=Rectangular） |
| 134 | `audio_mir_create` | `(sample_rate=48000)` | `handle`；创建带状态历史缓冲的音乐信息检索（MIR）上下文 |
| 135 | `audio_cqt` | `(h, pcm_arr[, sr])` | `double[84] cqt_bins, double[12] chroma`；84 音阶十二平均律常数 Q 变换与 12 音级色度图 |
| 136 | `audio_analyze` | `(h, pcm_arr[, sr, dt=1/60])` | `table`（9 键：3 频段能量、频谱通量、鼓点瞬态、RMS、质心等） |

---

### 2.9 字体轮廓、MSDF 与程序化图形布局（5 个）

| # | 函数名 | 参数 | 返回值与说明 |
|---:|---|---|---|
| 137 | `font_outline` | `(font="Arial", codepoint=65, em=100, tol=0.35)` | `double[] pts, int[] tris, int contours`；提取单字形轮廓折线与三角化索引 |
| 138 | `font_msdf_generate` | `(font="Arial", codepoint=65, dst_rgba, w=64, h=64, px_range=4)` | `bool`；生成 3 通道多符号距离场（MSDF）贴图（上限 512×512） |
| 139 | `layout_circle_pack` | `(w=500, h=500, target_n=100, r_min=5, r_max=40, seed=7)` | `double[] xyr`；无重叠随机圆填充布局 |
| 140 | `layout_lloyd_voronoi` | `(pts_xy, w=256, h=256, iters=5)` | `double[] pts_xy`；Lloyd Voronoi 质心松弛均匀化 |
| 141 | `layout_graph_fr` | `(pos_xy, edges_idx, w=400, h=400, iters=30)` | `double[] pos_xy`；Fruchterman-Reingold 力导向图布局 |

---

### 2.10 字形提取、2D 刚体、图像形态学、VMD 摄像机与系统 WIC/IO（24 个）

| # | 函数名 | 参数 | 返回值与说明 |
|---:|---|---|---|
| 142 | `glyph_extract` | `(text_or_cp, font="Meiryo", em=128, bold=false, italic=false, flatness=0)` | 返回带元表的字形结果对象（或 5 返回值：`verts, indices, w, h, contour_cnt`） |
| 143 | `earcut_triangulate` | `(pts_xy[, hole_indices])` | `int[] tris`；支持内孔列表的 Mapbox Earcut 三角剖分 |
| 144 | `phys2d_create` | `(scale=1.0)` | `handle`；创建 2D 刚体物理世界（支持像素↔物理单位比例 `scale`） |
| 145 | `phys2d_add_body` | `(h, id, type=1, shape=1, x,y, sx,sy, angle_deg, vx,vy, angvel_deg, mass=1, fric=0.5, rest=0.6, gx=0, gy=9.8)` | `int body_id`；添加 2D 静态/动态刚体（上限 1024 个） |
| 146 | `phys2d_add_plane` | `(h, dir_str_or_nx, pos_or_ny, ...)` | `int plane_count`；添加半空间碰撞边界（最多 64 面） |
| 147 | `phys2d_step` | `(h, target_frame, fps=60, substeps=4)` | `int cur_frame`；确定性推进 2D 刚体世界 |
| 148 | `phys2d_get_bodies` | `(h)` | `double[] flat, int count`；导出全部 2D 刚体位姿与速度 |
| 149 | `phys2d_destroy` | `(h)` | `bool`；销毁 2D 物理世界句柄 |
| 150 | `pixel_sort` | `(rgba, w, h, mode=0, angle=0, lo=0.15, hi=0.85, reverse=false)` | `bool`；8 排序键（Rec.709 / Oklab L / Hue / Sat / R / G / B / Oklab C）高速像素排序 |
| 151 | `resize_into` | `(src_rgba, sw, sh, dst_rgba, dw, dh, interp=4)` | `bool`；5 种插值模式缩放图像（`0`=最近邻 .. `4`=Lanczos-3） |
| 152 | `morph_2d` | `(rgba, w, h, rx=1, ry=rx, op=0, shape=0)` | `bool`；2D 数学形态学（`op`: `0`=膨胀 / `1`=腐蚀 / `2`=开 / `3`=闭 / `4`=梯度 / `5`=顶帽 / `6`=黑帽） |
| 153 | `puppet_deform` | `(rgba, w, h, src_pins_xy, dst_pins_xy, density=4, mode=0, alpha=1.0)` | `bool`；网格化 MLS 柔性木偶原地变形 |
| 154 | `extrude_3d` | `(rgba, w, h, thickness=100, thresh=128, mode=0, zoom=100, eps=0.75, crease=45, cam_x=0, cam_y=0, cam_z=-1024)` | 返回带元表的 3D 轮廓挤出结果（或 `quad_count, verts, uvs, normals, order`） |
| 155 | `vmd_load` | `(path_utf8)` | `handle, int keyframe_count`；加载 MMD `.vmd` 摄像机动作文件（防越界与 UNC 泄漏） |
| 156 | `vmd_get_camera` | `(h, frame=0, scale=30.0)` | `table`（9 键：摄像机位置、目标、旋转角、FOV 等插值参数） |
| 157 | `vmd_free` | `(h)` | `bool`；释放 VMD 句柄 |
| 158 | `dir_list` | `(dir_utf8[, ext_filter])` | `string[]`；枚举本地目录文件列表（拒绝 UNC 路径） |
| 159 | `save_png` | `(rgba, w, h, path_utf8)` | `bool`；通过 Windows WIC 将 RGBA 缓冲保存为 PNG |
| 160 | `load_image_wic` | `(path_utf8[, dst_rgba, dw, dh])` | `ok, src_w, src_h`；仅传路径时查询尺寸；传入缓冲时通过 WIC 解码填充 RGBA |
| 161 | `prime_sieve` | `(n)` | `int[]`；生成 `<= n` 的全部素数（上限 `5,000,000`） |
| 162 | `clipboard_get` | `()` | `string`；读取 Windows 剪贴板 UTF-8 文本 |
| 163 | `clipboard_set` | `(text_utf8)` | `bool`；写入 UTF-8 文本至 Windows 剪贴板 |
| 164 | `ccl_label` | `(rgba, w, h, thresh=128, conn=8)` | 返回带元表的连通域结果（或 `num_labels, areas, bboxes`；`conn` 为 `4` 或 `8`） |
| 165 | `kmeans_oklab` | `(rgba, w, h, K=8, max_iter=15, apply=false)` | `int[] palette_rgb, int[] counts`；Oklab 感知空间 K-Means++ 调色板提取（`apply=true` 时原地量化） |

---

### 2.11 2D MLS-MPM 连续体、3D PGA、Shewchuk 谓词、绕数与 PDE（18 个）

| # | 函数名 | 参数 | 返回值与说明 |
|---:|---|---|---|
| 166 | `mpm_create` | `(grid_res=64, max_p=32768)` | `handle`；创建 8×8 Morton 稀疏块 2D MLS-MPM 仿真器（`grid_res ∈ [16,256]`，`max_p ∈ [1,200000]`） |
| 167 | `mpm_clear` | `(h)` | `bool`；清空所有粒子与快照 |
| 168 | `mpm_add_rect` | `(h, x0,y0, x1,y1, mat=0, cr=255, cg=255, cb=255, vx=0, vy=0, spacing)` | `int added`；在 `[0,1]^2` 矩形区域撒播粒子（`mat`: `0`=液/`1`=果冻/`2`=雪/`3`=砂；`cr,cg,cb ∈ [0,255]`） |
| 169 | `mpm_add_image` | `(h, rgba, w, h_px, mat=1, stride=2, vx=0, vy=0)` | `int added`；从 RGBA 图像非透明像素采样粒子 |
| 170 | `mpm_step` | `(h, target_frame, substeps=8, gx=0, gy=9.8, young=14000, nu=0.25, theta_c=0.025, theta_s=0.0075, fric_deg=35)` | `int cur_frame`；AVX2 推进 MLS-MPM 至目标帧（内置周期快照，单次最大追帧 600） |
| 171 | `mpm_render` | `(h, dst_rgba, w, h_px, radius=2.5)` | `bool`；多线程将粒子核光栅化输出至 `dst_rgba` |
| 172 | `mpm_info` | `(h)` | `table { count, active_tiles, frame, grid_res }` |
| 173 | `svd2x2` | `(a, b, c, d)` | `double[10]`；闭式无分支 2×2 有符号 SVD（`U[4], sig[2], V[4]`） |
| 174 | `pga_sclerp` | `(m0_arr8, m1_arr8, t=0.5)` | `double[8]`；3D PGA Motor 螺旋线性插值 |
| 175 | `pga_batch_transform` | `(m_arr8, pts_xyz)` | `double[]`；AVX2 批量 PGA 三明治积变换 3D 点云（上限 1,000,000 点） |
| 176 | `orient2d` | `(ax,ay, bx,by, cx,cy)` | `double`；Shewchuk 自适应精确 FMA 2D 方向谓词（`>0` 逆时针，`<0` 顺时针，`0` 共线） |
| 177 | `incircle` | `(ax,ay, bx,by, cx,cy, dx,dy)` | `double`；Shewchuk 自适应精确 FMA 2D 外接圆谓词（`>0` 在圆内） |
| 178 | `winding_2d` | `(px, py, poly_xy, closed=true)` | `double`；Jacobson 2013 2D 广义绕数（边界上返回 `0.5`） |
| 179 | `winding_3d` | `(px, py, pz, verts_xyz, tris_idx)` | `double`；Van Oosterom-Strackee 3D 立体角广义绕数（适用于非封闭/自交网格内外判定） |
| 180 | `persistence_filter_2d` | `(rgba, w, h, min_pers=0.1)` | `table`（2 键：保留/滤除极值点数）；0 维持久同调拓扑降噪 |
| 181 | `geodesic_heat_2d` | `(mask_rgba, sx, sy, w, h, out_buf, out_raw_float=false)` | `double max_dist`；Crane 热方法 2D 障碍物绕行测地距离场 |
| 182 | `helmholtz_decompose_2d` | `(vx_arr, vy_arr, w, h)` | 返回带元表的分解对象（或 4 数组：`div_free_x, div_free_y, curl_free_x, curl_free_y`） |
| 183 | `poisson_blend_2d` | `(src_rgba, dst_rgba, mask_rgba, w, h, screen_alpha=0.002)` | `bool`；精确 2D DCT-II 屏蔽泊松方程无缝融合（直接写入 `dst_rgba`） |

---

### 2.12 2D 矢量几何、偏置、SVG 解析与受限 Delaunay 三角化（10 个 — 新增）

| # | 函数名 | 参数 | 返回值与说明 |
|---:|---|---|---|
| 184 | `poly2d_boolean` | `(subj_contours, clip_contours, op=0, fill_rule=1[, subj_sizes, clip_sizes])` | 轮廓列表（`op`: `0`=并/`1`=交/`2`=差/`3`=异或；`fill_rule`: `0`=EvenOdd/`1`=NonZero/`2`=Positive/`3`=Negative） |
| 185 | `poly2d_offset` | `(contours, delta, join="miter"\|0..2, miter_limit=2.0, arc_tol=0.25[, sizes])` | 轮廓列表；精确有向 2D 多边形内外偏置（`"miter"`/`0`、`"round"`/`1`、`"bevel"`/`2`） |
| 186 | `poly2d_simplify_rdp` | `(pts_xy, eps=1.0, closed=false)` | `double[]`；Ramer-Douglas-Peucker 折线/闭合轮廓抽稀（闭合模式按直径点对拆分） |
| 187 | `poly2d_convex_hull` | `(pts_xy)` | `double[]`；Andrew 单调链逆时针精确凸包（Shewchuk `orient2d`） |
| 188 | `poly2d_clipped_voronoi` | `(sites_xy, bounds_xy4, lloyd_iters=0)` | 轮廓列表；半平面精确裁切 Voronoi 胞元（支持 `0..64` 次 Lloyd 弛豫） |
| 189 | `poly2d_straight_skeleton_inset` | `(contours, dist=1.0)` | 轮廓列表；直骨架（Straight Skeleton）内缩轮廓生成 |
| 190 | `svg_path_parse` | `(d_str, flat_tol=0.5)` | 元表子路径列表（或 `flat_pts, contour_sizes`）；解析完整 SVG `M/L/H/V/C/S/Q/T/A/Z` 路径 |
| 191 | `stroke_expand_2d` | `(pts_xy, width_or_arr, closed=false, cap=0, join=1, miter_limit=4.0)` | 轮廓列表；等宽或逐顶点变宽 2D 描边展开（支持平头/圆头/方头端点与多种拐角） |
| 192 | `shape_morph_match_2d` | `(poly_a_xy, poly_b_xy, sample_n=64)` | 元表 `{a, b, shift, cost}`（或 4 值）；等弧长重采样 + 最优循环对齐，消除形状变形扭转 |
| 193 | `cdt_triangulate_2d` | `(outer_xy, holes, steiner_xy)` | `int[] indices, double[] verts_xy`；支持孔洞与 Steiner 点的受限 Delaunay 三角剖分 |

---

### 2.13 2D 计算机视觉、频域变换与图像处理（10 个 — 新增）

| # | 函数名 | 参数 | 返回值与说明 |
|---:|---|---|---|
| 194 | `fft2d_forward` | `(re_arr, im_arr, w, h)` | `double[] out_re, double[] out_im`；基-2 / Bluestein 任意尺寸 2D 正向 FFT |
| 195 | `fft2d_inverse` | `(re_arr, im_arr, w, h)` | `double[] out_re, double[] out_im`；归一化 2D 逆向 FFT |
| 196 | `phase_corr_2d` | `(imgA_rgba_or_luma, imgB_rgba_or_luma, w, h)` | `table { dx, dy, response }`；FFT 亚像素相位相关平移配准（尺寸 `4..4096`） |
| 197 | `guided_filter_2d` | `(src_rgba, guide_rgba, w, h, radius=4, eps=0.01[, dst_rgba])` | `bool`；$O(N)$ He-Sun-Tang 引导保边滤波（`radius ∈ [1,256]`） |
| 198 | `canny_edges_2d` | `(src_rgba, w, h, lo_th=0.08, hi_th=0.20[, dst_rgba])` | `int edge_count`；高斯平滑 + Scharr 梯度 + 亚像素 NMS + 双阈值滞后 Canny 边缘检测 |
| 199 | `detect_features_2d` | `(src_rgba, w, h, max_pts=200, thresh=0.01, min_dist=3.0)` | 元表特征列表（或 `flat_xys, count`）；Shi-Tomasi 最小特征值角点检测 |
| 200 | `ransac_homography_2d` | `(src_xy, dst_xy, reproj_th=3.0, max_iters=1000, affine_only=false)` | 元表 `{H, inliers, inlier_mask, ok}`（或 `H[9], inliers, ok`）；自适应 RANSAC DLT 单应性/仿射估计 |
| 201 | `inpaint_2d` | `(pix_rgba, mask_rgba, w, h, radius=5)` | `bool ok, int inpainted_px`；Telea 快速行进法（FMM）边界引导图像修复 |
| 202 | `skeleton_2d` | `(pix_rgba, w, h, thresh=128)` | 元表 `{mask, branches, ...}`（或 `mask, flat_branches, branch_sizes`）；Zhang-Suen 拓扑细化与骨架分支提取 |
| 203 | `seam_carve_2d` | `(pix_rgba, w, h, new_w, new_h[, dst_rgba])` | `bool ok, int out_w, int out_h`；前向能量动态规划内容感知缩放（Seam Carving） |

---

### 2.14 2D 物理关节、运动学、寻路、群体避障与程序生成（8 个 — 新增）

| # | 函数名 | 参数 | 返回值与说明 |
|---:|---|---|---|
| 204 | `phys2d_add_joint` | `(h, body_a_id, body_b_id, jtype="distance"\|0..4, ax, ay, bx, by, ...)` | `int joint_id`；添加 2D 物理约束关节（`"distance"`/`0`、`"spring"`/`1`、`"revolute"`/`2`、`"weld"`/`3`、`"rope"`/`4`，上限 1024） |
| 205 | `phys2d_raycast` | `(h, ox, oy, dx, dy, max_dist=1e6)` | 元表 `{hit, t, hx, hy, nx, ny, body_id}`（或 7 值）；对圆/胶囊/凸多边形刚体精确 2D 射线求交 |
| 206 | `ik2d_two_bone` | `(ax,ay, tx,ty, l1,l2, bend=+1)` | `table { jx, jy, ex, ey, ang1, ang2 }`；余弦定理解析 2 骨骼 IK 求解 |
| 207 | `ik2d_fabrik_limited` | `(joints_xy, tx,ty, min_angles, max_angles, iters=16)` | `double[] joints_xy`；带铰链角度限制的多关节 2D FABRIK 逆运动学 |
| 208 | `path2d_astar` | `(grid_ints, gw, gh, sx,sy, gx,gy, allow_diag=true)` | `double[] path_xy`；二叉堆 2D 网格 A* 寻路（最大 2048×2048） |
| 209 | `crowd2d_orca_step` | `(agents_arr, dt=1/60, radius=10, max_speed=100, tau=2.0)` | `double[] new_vels_xy`；多线程 ORCA 互惠速度障碍群体避障线性规划求解 |
| 210 | `blue_noise_2d` | `(size=32, seed=0)` | `double[size*size]`；Ulichney Void-and-Cluster 环面 2D 蓝噪波阈值图（`size ∈ [4,128]`） |
| 211 | `wfc_2d` | `(gw=16, gh=16, preset="pipes"\|0..4, seed=0)` | `int[gw*gh]`；香农熵波函数坍缩（WFC）瓦片求解器（`"pipes"`/`"circuit"`/`"maze"`/`"dungeon"`/`"island"`） |
| 212 | `palette_quantize` | `(rgba,w,h,count,median,apply,fixed,refine)` | `rgb24[]` |
| 213 | `classic_filter` | `(rgba,w,h,op,...,compat)` | `bool`, `op=0..10` |
| 214 | `vm_bezier_lut` | `(x1,y1,x2,y2,n)` | `y[1..n]` · `B.motion("bezier_lut",...)` |
| 215 | `vm_nurbs_arclen` | `(xyzw,degree,n)` | `s[1..n]` · `B.api.curve("nurbs_arclen",...)` |
| 216 | `proximity_links` | `(xyz,radius,limit)` | `{i,j,weight,...}` · `B.particle("links",...)` |
| 217 | `vm_particle_flight` | `(count,seed,w,h,depth,travel,path,columns,sx,sy)` | `B.particle("flight",...)` |
| 218 | `vm_motion_batch` | `(cols,rows,order,seed,progress,delay,mode,id,x1,y1,x2,y2)` | `B.motion("batch",...)` → `number[]` / `false` |
| 219 | `vm_boids_step` | `(px,py,pz,vx,vy,vz,steps,dt,radius,separation,alignment,cohesion,speed,hw,hh,hd)` | `B.particle("boids_batch",...)` 6 组等长数组，每组 1–2000 个数，计算 1–90 步。依次返回 X/Y/Z/VX/VY/VZ 拼接成的一维数组，返回 `false` 时由 Lua 原路径重算。 |
| 220 | `vm_particle_integrate` | `(emitter[16],forces[7/9],jitter[4],collider?[14],attractor?,path?)` | `B.particle("integrate",...)` 批量处理 1–3000 个候选粒子，每个返回 18 个值，传入碰撞数组时返回 22 个。年龄 −1 表示未激活。力数组末尾可同时追加卷曲强度（0–1200，超过 0.1 启用）和频率（0.0005–0.1），仅适用于延后输出、种子 ≤ 2147483647 且具有原生卷曲函数的情况。返回 `false` 时用 Lua 重算。 |

粒子候选达到 32 个时，脚本自动启用独立 VM 批处理。ParticleFX 仍优先使用 GPU，带状态的修饰器、轨迹和卷曲力场沿用原有模拟路径。角度用弧度，时间用秒。`rate=0` 表示单次发射，`standaloneCount=0` 表示交给后续粒子输出。

```lua
emitter = {firstId, count, seed, burst, time, rate, life, stagger, shape, radius,
           direction, spread, speed, width, height, standaloneCount}
forces  = {accel, gravity, windX, windY, windZ, drag, swirl}
jitter  = {speedJitter, lifeJitter, gravityJitter, windJitter}  -- [0, 1]
packed  = B.particle("integrate", emitter, forces, jitter)
-- [age, life, u1..u6, j0..j3, x, y, z, vx, vy, vz] x count
```

交给后续粒子输出时，可传入第四个碰撞数组。不启用的尺寸和半径填 0，球体类型 0–3 依次对应球外、球内、上半球、下半球。此时每个候选返回 22 个数，末尾 4 个数为首次碰撞的位置和碰撞时的粒子年龄，未碰撞时年龄为 −1。

```lua
collider = {floorOn, floorY, wallWidth, boxHeight, boxDepth, sphereRadius, sphereType,
            restitution, friction, scatter, centerX, centerY, centerZ, dynamicRadius}
packed = B.particle("integrate", emitter, forces, jitter, collider)
-- [age, life, u1..u6, j0..j3, x, y, z, vx, vy, vz, hitX, hitY, hitZ, hitAge] x count
```

追加引力或发射路径时，用 `{}` 跳过前面的可选数组。每个坐标按 X、Y、Z 追加，引力目标最多 6 个，路径点最多 16 个。巡回方式 0–3 依次为固定目标、最近目标、按粒子编号、按粒子年龄。路径形状 0–5 依次为网格、球面、圆环、直线、螺旋、心形。传入至少两个路径点会改用折线。未启用碰撞时，每个候选仍返回 18 个数。

```lua
attractor = {strength, radius, targetX, targetY, targetZ, captureRadius, tour,
             killOnArrival, stopOnArrival, ax1, ay1, az1, ax2, ay2, az2}
path = {shape, radius, columns, rows, layers, offsetX, offsetY, hollow, polar,
        dualCone, elevation, verticalSpread, x1, y1, z1, x2, y2, z2}
packed = B.particle("integrate", emitter, forces, jitter, {}, attractor, path)
```

飞行计算按点返回一维数组。列数为零时每点包含 X、Y、Z、U、V 和色相，列数为正时按网格计算，每点仅返回 X、Y、Z。路径 0、1、2 分别对应反弹、循环和穿梭。

---

## Section 3 — `@Aul2Box_Shader.anm2` 全部 73 个内置 HLSL 5.0 着色器接口表

`Script/@Aul2Box_Shader.anm2` 包含 **12 个 `--hidemenu` 分段、74 个严格通过 `fxc.exe /WX /Ges /O3` 的 HLSL 5.0 着色器**（全套 42 份 Script2 文件共内嵌 **356** 个 HLSL 5.0 着色器：**342** 个 `ps_5_0` + **14** 个 `cs_5_0`），全部运行于 AviUtl2 原生 FP16 预乘 Alpha 管线并内置 IEEE-754 非有限值防护。

**跨脚本调用语法**：
```lua
obj.pixelshader(
    "entry@Section@Aul2Box_Shader",   -- 下表所列完整调用名
    dst_target,                      -- "object" | "tempbuffer" | "cache:xxx" | "framebuffer"
    resources,                       -- 单字符串或数组 { t0, t1, ... }（无纹理时传 nil）
    constants,                       -- Lua 浮点数组，按 1-based 下标依次映射到下表 [0], [1], ...
    blend,                           -- "copy" | "draw" | "add" | "mask"
    sampler                          -- 需要 s0 时传入 "clamp" | "clip" | "loop" | "mirror" | "dot"
)
```

> **索引映射说明**：HLSL `cbuffer constant0 : register(b0)` 偏移 `[k]`（0 基）对应 Lua 常量表 `constants[k + 1]`（1 基）。

---

### 3.1 `@SDF_JFA`（3 个 — Jump Flooding 精确 2D 欧氏距离场）

| # | 完整调用名 | 纹理槽位 (`t*`) / 采样器 (`s*`) | `cbuffer constant0` 逐 float 布局 (`[0..N-1]`) |
|---:|---|---|---|
| 1 | `jfa_seed@SDF_JFA@Aul2Box_Shader` | `t0`: `src` / 无 `s0` | `[0] width`, `[1] height`, `[2] alphaThresh`, `[3] pad0` |
| 2 | `jfa_step@SDF_JFA@Aul2Box_Shader` | `t0`: `prevJfa` / 无 `s0` | `[0] width`, `[1] height`, `[2] stepPx`, `[3] pad0` |
| 3 | `jfa_sdf@SDF_JFA@Aul2Box_Shader` | `t0`: `jfaTex`, `t1`: `origTex` / 无 `s0` | `[0] width`, `[1] height`, `[2] mode`, `[3] outlineW`, `[4] glowRadius`, `[5] glowIntensity`, `[6] bevelRadius`, `[7] contourFreq`, `[8] outR`, `[9] outG`, `[10] outB`, `[11] glowR`, `[12] glowG`, `[13] glowB`, `[14] outerOnly`, `[15] pad0` |

### 3.2 `@RadianceCascades`（3 个 — Sannikov 2024 2D 辐射度级联全局光照）

| # | 完整调用名 | 纹理槽位 (`t*`) / 采样器 (`s*`) | `cbuffer constant0` 逐 float 布局 (`[0..N-1]`) |
|---:|---|---|---|
| 4 | `rc_prepare@RadianceCascades@Aul2Box_Shader` | `t0`: `src` / 无 `s0` | `[0] emissiveThresh`, `[1] emissiveBoost`, `[2] occluderThresh`, `[3] saturation`, `[4] tintR`, `[5] tintG`, `[6] tintB`, `[7] srgbInput` |
| 5 | `rc_cascade@RadianceCascades@Aul2Box_Shader` | `t0`: `sceneRad`, `t1`: `sceneSDF`, `t2`: `upperCasc` / `s0`: `smp` | `[0] width`, `[1] height`, `[2] cascadeIdx`, `[3] numCascades`, `[4] baseSpacing`, `[5] baseInterval`, `[6] maxSteps`, `[7] useSDF`, `[8] skyR`, `[9] skyG`, `[10] skyB`, `[11] rayBias` |
| 6 | `rc_resolve@RadianceCascades@Aul2Box_Shader` | `t0`: `cascade0`, `t1`: `origSrc` / 无 `s0` | `[0] width`, `[1] height`, `[2] baseSpacing`, `[3] giStrength`, `[4] exposure`, `[5] compositeMode`, `[6] useAgX`, `[7] srgbOutput`, `[8] ambientR`, `[9] ambientG`, `[10] ambientB`, `[11] pad0` |

### 3.3 `@LightingPBR`（6 个 — 2.5D PBR 重打光、自动法线、耶稣光、焦散、SSR 与 GTAO）

| # | 完整调用名 | 纹理槽位 (`t*`) / 采样器 (`s*`) | `cbuffer constant0` 逐 float 布局 (`[0..N-1]`) |
|---:|---|---|---|
| 7 | `relight_pbr@LightingPBR@Aul2Box_Shader` | `t0`: `albedoTex`, `t1`: `normalTex` / 无 `s0` | `[0] width`, `[1] height`, `[2] lightX`, `[3] lightY`, `[4] lightZ`, `[5] lightR`, `[6] lightG`, `[7] lightB`, `[8] lightIntensity`, `[9] lightType`, `[10] metallic`, `[11] roughness`, `[12] anisotropy`, `[13] anisoAngle`, `[14] clearcoat`, `[15] clearcoatRough`, `[16] sheen`, `[17] sheenRough`, `[18] iridWeight`, `[19] iridThicknessNm`, `[20] iridIOR`, `[21] envStrength`, `[22] skyR`, `[23] skyG`, `[24] skyB`, `[25] groundR`, `[26] groundG`, `[27] groundB`, `[28] rimStrength`, `[29] exposure`, `[30] useAgX`, `[31] srgbIO` |
| 8 | `auto_normal@LightingPBR@Aul2Box_Shader` | `t0`: `src`, `t1`: `sdfTex` / 无 `s0` | `[0] width`, `[1] height`, `[2] strength`, `[3] bevelWidth`, `[4] bevelHeight`, `[5] useSDF`, `[6] heightMode`, `[7] radiusPx` |
| 9 | `god_rays@LightingPBR@Aul2Box_Shader` | `t0`: `src` / `s0`: `smp` | `[0] width`, `[1] height`, `[2] lightU`, `[3] lightV`, `[4] density`, `[5] weight`, `[6] decay`, `[7] exposure`, `[8] numSamples`, `[9] hgG`, `[10] tintR`, `[11] tintG`, `[12] tintB`, `[13] thresh`, `[14] blendMode`, `[15] frameSeed` |
| 10 | `caustics@LightingPBR@Aul2Box_Shader` | `t0`: `src` / 无 `s0` | `[0] width`, `[1] height`, `[2] time`, `[3] scale`, `[4] depth`, `[5] intensity`, `[6] dispersion`, `[7] speed`, `[8] octaves`, `[9] blendMode`, `[10] colR`, `[11] colG`, `[12] colB`, `[13] pad0` |
| 11 | `ssr_2d@LightingPBR@Aul2Box_Shader` | `t0`: `colorTex`, `t1`: `normalTex` / `s0`: `smp` | `[0] width`, `[1] height`, `[2] maxDistPx`, `[3] steps`, `[4] thickness`, `[5] roughness`, `[6] fresnelF0`, `[7] strength`, `[8] heightScale`, `[9] planeMode`, `[10] planeY`, `[11] pad0` |
| 12 | `gtao_25d@LightingPBR@Aul2Box_Shader` | `t0`: `colorTex`, `t1`: `normalTex` / `s0`: `smp` | `[0] width`, `[1] height`, `[2] radiusPx`, `[3] slices`, `[4] stepsPerSlice`, `[5] heightScale`, `[6] power`, `[7] multiBounce`, `[8] outputMode`, `[9] frameSeed`, `[10] pad0`, `[11] pad1` |

### 3.4 `@NoiseTurbulence`（5 个 — OpenSimplex2S、Bridson Curl、Worley、Gabor/Phasor 与蓝噪波抖动）

| # | 完整调用名 | 纹理槽位 (`t*`) / 采样器 (`s*`) | `cbuffer constant0` 逐 float 布局 (`[0..N-1]`) |
|---:|---|---|---|
| 13 | `curl_warp@NoiseTurbulence@Aul2Box_Shader` | `t0`: `src`, `t1`: `sdfTex` / `s0`: `smp` | `[0] width`, `[1] height`, `[2] scale`, `[3] time`, `[4] seed`, `[5] strengthPx`, `[6] octaves`, `[7] warpLevels`, `[8] useSDF`, `[9] sdfRampPx`, `[10] advectSteps`, `[11] outputMode` |
| 14 | `perlin_worley@NoiseTurbulence@Aul2Box_Shader` | `t0`: `src` / 无 `s0` | `[0] width`, `[1] height`, `[2] scale`, `[3] time`, `[4] seed`, `[5] mode`, `[6] octaves`, `[7] jitter`, `[8] smoothK`, `[9] edgeWidth`, `[10] blendAmt`, `[11] pad0`, `[12] col1R`, `[13] col1G`, `[14] col1B`, `[15] col2R`, `[16] col2G`, `[17] col2B` |
| 15 | `gabor_phasor@NoiseTurbulence@Aul2Box_Shader` | `t0`: `src` / 无 `s0` | `[0] width`, `[1] height`, `[2] scale`, `[3] freq`, `[4] angleRad`, `[5] bandwidth`, `[6] time`, `[7] seed`, `[8] mode`, `[9] profile`, `[10] contrast`, `[11] blendAmt`, `[12] col1R`, `[13] col1G`, `[14] col1B`, `[15] col2R`, `[16] col2G`, `[17] col2B`, `[18] pad0`, `[19] pad1` |
| 16 | `simplex2s_fbm@NoiseTurbulence@Aul2Box_Shader` | `t0`: `src` / 无 `s0` | `[0] width`, `[1] height`, `[2] scale`, `[3] time`, `[4] seed`, `[5] octaves`, `[6] lacunarity`, `[7] gain`, `[8] warpStrength`, `[9] mode`, `[10] blendAmt`, `[11] contrast`, `[12] col1R`, `[13] col1G`, `[14] col1B`, `[15] col2R`, `[16] col2G`, `[17] col2B`, `[18] pad0`, `[19] pad1` |
| 17 | `dither_bluenoise@NoiseTurbulence@Aul2Box_Shader` | `t0`: `src` / 无 `s0` | `[0] width`, `[1] height`, `[2] bits`, `[3] mode`, `[4] strength`, `[5] frameIdx`, `[6] monochrome`, `[7] pad0` |

### 3.5 `@DeformWarp`（5 个 — MLS 刚性、共形/EWA 镜头、POM 视差、解析卷页与流场平流）

| # | 完整调用名 | 纹理槽位 (`t*`) / 采样器 (`s*`) | `cbuffer constant0` 逐 float 布局 (`[0..N-1]`) |
|---:|---|---|---|
| 18 | `mls_rigid@DeformWarp@Aul2Box_Shader` | `t0`: `src` / `s0`: `smp` | `[0] width`, `[1] height`, `[2] numPins`, `[3] mode`, `[4] alphaPow`, `[5] filterMode`, `[6] pad0`, `[7] pad1`, `[8..23] p0x,p0y .. p7x,p7y`（源点 8 对）, `[24..39] q0x,q0y .. q7x,q7y`（目标点 8 对） |
| 19 | `conformal_lens@DeformWarp@Aul2Box_Shader` | `t0`: `src` / `s0`: `smp` | `[0] width`, `[1] height`, `[2] mode`, `[3] p0`, `[4] p1`, `[5] p2`, `[6] p3`, `[7] p4`, `[8] p5`, `[9] centerU`, `[10] centerV`, `[11] zoom`, `[12] filterMode`, `[13] pad0`, `[14] pad1`, `[15] pad2` |
| 20 | `pom_displace@DeformWarp@Aul2Box_Shader` | `t0`: `albedoTex`, `t1`: `heightTex` / `s0`: `smp` | `[0] width`, `[1] height`, `[2] viewX`, `[3] viewY`, `[4] heightScale`, `[5] steps`, `[6] shadowEnable`, `[7] lightX`, `[8] lightY`, `[9] lightZ`, `[10] shadowStrength`, `[11] useLumaHeight` |
| 21 | `page_curl@DeformWarp@Aul2Box_Shader` | `t0`: `frontTex`, `t1`: `backTex` / `s0`: `smp` | `[0] width`, `[1] height`, `[2] progress`, `[3] angleRad`, `[4] radiusPx`, `[5] backTint`, `[6] shadowStr`, `[7] specStr`, `[8] useBackTex`, `[9] pad0`, `[10] pad1`, `[11] pad2` |
| 22 | `flow_advect@DeformWarp@Aul2Box_Shader` | `t0`: `src`, `t1`: `flowTex` / `s0`: `smp` | `[0] width`, `[1] height`, `[2] mode`, `[3] strength`, `[4] steps`, `[5] centerU`, `[6] centerV`, `[7] brushRadius`, `[8] brushAngle`, `[9] shutterBlur`, `[10] useFlowTex`, `[11] frameSeed` |

### 3.6 `@CinematicPost`（7 个 — Dual-Kawase 辉光、各向异性 Kuwahara、7 波段色散、AgX/Oklab 与四面体 3D LUT）

| # | 完整调用名 | 纹理槽位 (`t*`) / 采样器 (`s*`) | `cbuffer constant0` 逐 float 布局 (`[0..N-1]`) |
|---:|---|---|---|
| 23 | `kawase_down@CinematicPost@Aul2Box_Shader` | `t0`: `src` / `s0`: `smp` | `[0] invW`, `[1] invH`, `[2] offset`, `[3] isPrefilter`, `[4] threshold`, `[5] softKnee`, `[6] clampMax`, `[7] pad0` |
| 24 | `kuwahara_aniso@CinematicPost@Aul2Box_Shader` | `t0`: `src`, `t1`: `tensorTex` / `s0`: `smp` | `[0] width`, `[1] height`, `[2] radius`, `[3] sharpness`, `[4] alphaEcc`, `[5] qPower`, `[6] pad0`, `[7] pad1` |
| 25 | `tonemap_color@CinematicPost@Aul2Box_Shader` | `t0`: `src` / 无 `s0` | `[0] mode`, `[1] exposureEV`, `[2] punchySat`, `[3] outLinear`, `[4] srgbInput`, `[5] okLightness`, `[6] okChroma`, `[7] okHueRad`, `[8] tempShift`, `[9] tintShift`, `[10] contrast`, `[11] vignette` |
| 26 | `kawase_up@CinematicPost@Aul2Box_Shader` | `t0`: `lowMip`, `t1`: `highTex` / `s0`: `smp` | `[0] invW`, `[1] invH`, `[2] offset`, `[3] weight`, `[4] isFinalComposite`, `[5] origGain`, `[6] tintR`, `[7] tintG`, `[8] tintB`, `[9] pad0`, `[10] pad1`, `[11] pad2` |
| 27 | `kuwahara_tensor@CinematicPost@Aul2Box_Shader` | `t0`: `src` / 无 `s0` | `[0] width`, `[1] height`, `[2] sigmaRho`, `[3] pad0` |
| 28 | `spectral_ca@CinematicPost@Aul2Box_Shader` | `t0`: `src` / `s0`: `smp` | `[0] width`, `[1] height`, `[2] strength`, `[3] centerU`, `[4] centerV`, `[5] radialPow`, `[6] tangential`, `[7] falloff` |
| 29 | `lut3d_tetra@CinematicPost@Aul2Box_Shader` | `t0`: `src`, `t1`: `lutTex` / 无 `s0` | `[0] lutSize`, `[1] strength`, `[2] layoutMode`, `[3] pad0` |

### 3.7 `@FluidReaction`（6 个 — MacCormack 纳维-斯托克斯流体与 Gray-Scott 反应扩散）

| # | 完整调用名 | 纹理槽位 (`t*`) / 采样器 (`s*`) | `cbuffer constant0` 逐 float 布局 (`[0..N-1]`) |
|---:|---|---|---|
| 30 | `fluid_advect@FluidReaction@Aul2Box_Shader` | `t0`: `velTex`, `t1`: `qtyTex`, `t2`: `obsTex` / `s0`: `smp` | `[0] width`, `[1] height`, `[2] dt`, `[3] dissipation`, `[4] useMacCormack`, `[5] useObstacle`, `[6] splatU`, `[7] splatV`, `[8] splatRadius`, `[9] splatVal0`, `[10] splatVal1`, `[11] splatVal2`, `[12] splatVal3`, `[13] splatActive`, `[14] isVelocity`, `[15] pad0` |
| 31 | `gray_scott@FluidReaction@Aul2Box_Shader` | `t0`: `stateTex`, `t1`: `maskTex` / 无 `s0` | `[0] width`, `[1] height`, `[2] dt`, `[3] feed`, `[4] kill`, `[5] diffU`, `[6] diffV`, `[7] seedU`, `[8] seedV`, `[9] seedRadius`, `[10] seedActive`, `[11] useMask`, `[12] vizMode`, `[13] col1R`, `[14] col1G`, `[15] col1B`, `[16] col2R`, `[17] col2G`, `[18] col2B`, `[19] pad0` |
| 32 | `fluid_vorticity@FluidReaction@Aul2Box_Shader` | `t0`: `velTex` / 无 `s0` | `[0] width`, `[1] height`, `[2] dt`, `[3] curlStrength` |
| 33 | `fluid_divergence@FluidReaction@Aul2Box_Shader` | `t0`: `velTex`, `t1`: `obsTex` / 无 `s0` | `[0] width`, `[1] height`, `[2] useObstacle`, `[3] pad0` |
| 34 | `fluid_jacobi@FluidReaction@Aul2Box_Shader` | `t0`: `presTex`, `t1`: `divTex`, `t2`: `obsTex` / 无 `s0` | `[0] width`, `[1] height`, `[2] omega`, `[3] useObstacle` |
| 35 | `fluid_project@FluidReaction@Aul2Box_Shader` | `t0`: `velTex`, `t1`: `presTex`, `t2`: `obsTex` / 无 `s0` | `[0] width`, `[1] height`, `[2] useObstacle`, `[3] pad0` |

### 3.8 `@SDF_Raymarch3D`（1 个 — 3D 隐式有符号距离场光线步进）

| # | 完整调用名 | 纹理槽位 (`t*`) / 采样器 (`s*`) | `cbuffer constant0` 逐 float 布局 (`[0..N-1]`) |
|---:|---|---|---|
| 36 | `raymarch_csg@SDF_Raymarch3D@Aul2Box_Shader` | 无 `t*` / 无 `s0` | `[0] width`, `[1] height`, `[2] time`, `[3] scenePreset`, `[4] camPosX`, `[5] camPosY`, `[6] camPosZ`, `[7] camTgtX`, `[8] camTgtY`, `[9] camTgtZ`, `[10] fovDeg`, `[11] blendK`, `[12] twistAmt`, `[13] repeatSpan`, `[14] metallic`, `[15] roughness`, `[16] iridWeight`, `[17] iridThickNm`, `[18] glassIOR`, `[19] glowStrength`, `[20] lightAzim`, `[21] lightElev`, `[22] exposure`, `[23] useAgX`, `[24] bgTransparent`, `[25] baseR`, `[26] baseG`, `[27] baseB`, `[28] accentR`, `[29] accentG`, `[30] accentB`, `[31] pad0` |

### 3.9 `@FrontierGeom`（4 个 — 解析 SDF 形状/倒角、莫比乌斯 Droste 与庞加莱双曲平铺）

| # | 完整调用名 | 纹理槽位 (`t*`) / 采样器 (`s*`) | `cbuffer constant0` 逐 float 布局 (`[0..N-1]`) |
|---:|---|---|---|
| 37 | `sdf_analytic_shapes@FrontierGeom@Aul2Box_Shader` | 无 `t*` / 无 `s0` | `[0] w`, `[1] h`, `[2] time`, `[3] shapeType`, `[4] p0`, `[5] p1`, `[6] p2`, `[7] p3`, `[8] smoothK`, `[9] bevelW`, `[10] neonW`, `[11] mode`, `[12] col1R`, `[13] col1G`, `[14] col1B`, `[15] col2R`, `[16] col2G`, `[17] col2B`, `[18] pad0`, `[19] pad1` |
| 38 | `sdf_bevel_neon@FrontierGeom@Aul2Box_Shader` | `t0`: `srcTex`, `t1`: `sdfTex` / `s0`: `smp` | `[0] w`, `[1] h`, `[2] bevelW`, `[3] bevelSlope`, `[4] profile`, `[5] neonW`, `[6] neonOff`, `[7] neonInt`, `[8] lAzim`, `[9] lElev`, `[10] cR`, `[11] cG`, `[12] cB`, `[13] lR`, `[14] lG`, `[15] lB`, `[16] specPow`, `[17] pad0`, `[18] pad1`, `[19] pad2` |
| 39 | `conformal_mobius_droste@FrontierGeom@Aul2Box_Shader` | `t0`: `srcTex` / `s0`: `smp` | `[0] w`, `[1] h`, `[2] mode`, `[3] r1`, `[4] r2`, `[5] branches`, `[6] twists`, `[7] zoom`, `[8] rotRad`, `[9] shiftX`, `[10] shiftY`, `[11] time` |
| 40 | `conformal_poincare_tile@FrontierGeom@Aul2Box_Shader` | `t0`: `srcTex` / `s0`: `smp` | `[0] w`, `[1] h`, `[2] pN`, `[3] qN`, `[4] zoom`, `[5] rotRad`, `[6] panX`, `[7] panY`, `[8] edgeW`, `[9] parityTint`, `[10] pad0`, `[11] pad1` |

### 3.10 `@FrontierVFX`（13 个 — Jimenez Bloom、CAS、胶片光晕、猫眼散景、STBN、拉普拉斯融合、电弧与 VHS）

| # | 完整调用名 | 纹理槽位 (`t*`) / 采样器 (`s*`) | `cbuffer constant0` 逐 float 布局 (`[0..N-1]`) |
|---:|---|---|---|
| 41 | `bloom_karis_down@FrontierVFX@Aul2Box_Shader` | `t0`: `srcTex` / `s0`: `smp` | `[0] texelX`, `[1] texelY`, `[2] useKaris`, `[3] thresh`, `[4] softKnee`, `[5] clampMax`, `[6] pad0`, `[7] pad1` |
| 42 | `bloom_tent_up@FrontierVFX@Aul2Box_Shader` | `t0`: `lowMip`, `t1`: `highTex` / `s0`: `smp` | `[0] texelX`, `[1] texelY`, `[2] weight`, `[3] isFinal`, `[4] origGain`, `[5] tintR`, `[6] tintG`, `[7] tintB` |
| 43 | `cas_sharpen@FrontierVFX@Aul2Box_Shader` | `t0`: `srcTex` / 无 `s0` | `[0] w`, `[1] h`, `[2] sharpness`, `[3] hdrMode` |
| 44 | `film_halation@FrontierVFX@Aul2Box_Shader` | `t0`: `origTex`, `t1`: `mip1Tex`, `t2`: `mip2Tex` / `s0`: `smp` | `[0] w`, `[1] h`, `[2] intensity`, `[3] tailMix`, `[4] wR`, `[5] wG`, `[6] wB`, `[7] srgbIO` |
| 45 | `bokeh_catseye@FrontierVFX@Aul2Box_Shader` | `t0`: `srcTex` / `s0`: `smp` | `[0] w`, `[1] h`, `[2] radius`, `[3] catseye`, `[4] barrelRatio`, `[5] hiBoost`, `[6] locaShift`, `[7] frameIdx` |
| 46 | `dither_stbn@FrontierVFX@Aul2Box_Shader` | `t0`: `srcTex` / 无 `s0` | `[0] w`, `[1] h`, `[2] bits`, `[3] strength`, `[4] frameIdx`, `[5] mode`, `[6] pad0`, `[7] pad1` |
| 47 | `laplacian_reduce@FrontierVFX@Aul2Box_Shader` | `t0`: `srcTex` / `s0`: `smp` | `[0] stepX`, `[1] stepY`, `[2] pad0`, `[3] pad1` |
| 48 | `laplacian_expand_blend@FrontierVFX@Aul2Box_Shader` | `t0`: `gaCur`, `t1`: `gbCur`, `t2`: `gaLow`, `t3`: `gbLow`, `t4`: `accLow` / `s0`: `smp` | `[0] w`, `[1] h`, `[2] split`, `[3] feather`, `[4] dirX`, `[5] dirY`, `[6] maskMode`, `[7] isBase` |
| 49 | `saber_plasma_sdf@FrontierVFX@Aul2Box_Shader` | `t0`: `srcTex`, `t1`: `sdfTex` / `s0`: `smp` | `[0] w`, `[1] h`, `[2] time`, `[3] coreW`, `[4] glowSpread`, `[5] intensity`, `[6] flickerAmp`, `[7] noiseScale`, `[8] noiseAmp`, `[9] compMode`, `[10] cR`, `[11] cG`, `[12] cB`, `[13] gR`, `[14] gG`, `[15] gB` |
| 50 | `shadow_area_cone@FrontierVFX@Aul2Box_Shader` | `t0`: `srcTex` / `s0`: `smp` | `[0] w`, `[1] h`, `[2] angleRad`, `[3] lengthPx`, `[4] softness`, `[5] opacity`, `[6] falloff`, `[7] shadowOnly`, `[8] sR`, `[9] sG`, `[10] sB`, `[11] frameIdx` |
| 51 | `sapphire_glint@FrontierVFX@Aul2Box_Shader` | `t0`: `srcTex` / `s0`: `smp` | `[0] w`, `[1] h`, `[2] thresh`, `[3] intensity`, `[4] rayLen`, `[5] rays`, `[6] angleRad`, `[7] chroma`, `[8] tR`, `[9] tG`, `[10] tB`, `[11] pad0` |
| 52 | `inertial_shake_blur@FrontierVFX@Aul2Box_Shader` | `t0`: `srcTex` / `s0`: `smp` | `[0] w`, `[1] h`, `[2] dx`, `[3] dy`, `[4] rotRad`, `[5] zoom`, `[6] velX`, `[7] velY`, `[8] velRot`, `[9] shutter`, `[10] wrapMode`, `[11] frameIdx` |
| 53 | `ntsc_vhs_yiq@FrontierVFX@Aul2Box_Shader` | `t0`: `srcTex` / `s0`: `smp` | `[0] w`, `[1] h`, `[2] time`, `[3] chromaBlur`, `[4] crosstalk`, `[5] headSwitch`, `[6] trackNoise`, `[7] scanlines` |

### 3.11 `@SDF_IQ2D`（6 个 — 解析 IQ 2D SDF 图元、CSG、Mixbox 光谱混色、引导滤波与光照翻页）

| # | 完整调用名 | 纹理槽位 (`t*`) / 采样器 (`s*`) | `cbuffer constant0` 逐 float 布局 (`[0..N-1]`) |
|---:|---|---|---|
| 54 | `sdf_iq2d_prim@SDF_IQ2D@Aul2Box_Shader` | 无 / 无 | `[0] w`, `[1] h`, `[2] shapeId` (`0..14`), `[3] cx`, `[4] cy`, `[5] rotRad`, `[6] scale`, `[7..10] p0..p3`, `[11] extra0`, `[12] extra1`, `[13] roundRad`, `[14] onionThick`, `[15] repeatMode`, `[16] repeatP0`, `[17] repeatP1`, `[18] outlineW`, `[19] glowRad`, `[20] glowInt`, `[21..24] fillRGBA`, `[25..27] outRGB`, `[28..30] glowRGB`, `[31] pad0` |
| 55 | `sdf_iq2d_csg@SDF_IQ2D@Aul2Box_Shader` | 无 / 无 | `[0] w`, `[1] h`, `[2] csgOp` (`0..6`), `[3] smoothK`, `[4] steps`, `[5] shapeA`, `[6] ax`, `[7] ay`, `[8] aSizeX`, `[9] aSizeY`, `[10] aRot`, `[11] shapeB`, `[12] bx`, `[13] by`, `[14] bSizeX`, `[15] bSizeY`, `[16] bRot`, `[17] bevelW`, `[18] lightAzim`, `[19] specStr`, `[20..22] col1RGB`, `[23..25] col2RGB`, `[26] pad0`, `[27] pad1` |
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

## Section 4 — 9 个 `.aux2` 原生插件 Lua 桥接接口（97 导出）、`aul2box_bus.hpp` v2.0 与 `D3D11StateGuard`

### 4.1 两段式零拷贝 `::Dispatch` 调度范式

除纯音频插件 `AudioKit.aux2` 外，其余 8 个 GPU `.aux2` 插件均采用**零拷贝两段式调度协议**，彻底避免 `obj.getpixeldata` / `obj.putpixeldata` 引起的 GPU→CPU 同步回读：

```lua
-- 第 1 步：向原生模块压入命令，获取一次性 31-bit 分代整数令牌 (token)
local mod = obj.module("CompKit")
if mod then
    local tok = mod.prepare_rsmb({
        shutter_angle = 180,
        samples = 12,
        sensitivity = 1.0,
        max_blur_px = 64,
    })
    -- 第 2 步：在 AviUtl2 RenderVideoWorker 线程上直接对当前 D3D11 FP16 显存纹理原地执行
    if tok and tok > 0 then
        obj.effect("CompKit::Dispatch", "token", tok)
    end
end
```

> 所有 `::Dispatch` 滤镜均支持 `"token"`（整数）与 `"token_str"`（字符串）两个参数，且在宿主 >= `v2.1.10 (2011000)` 自动附加 `FLAG_HIDEMENU` 隐藏于用户滤镜菜单。

---

### 4.2 全部 9 个 `.aux2` 插件 `obj.module(...)` 导出索引（共 97 个）

8 个 GPU 模块均追加 `dispatch_status(token)`。在 `obj.effect` 后立即查询。0 为未知，1 为已提交，2 为未执行，3 为可能已部分写入，遇 3 请勿重复应用。GfxCore_GPU 另提供 `fluid_frame(id, width, height, paired, multigrid=false)`，返回已模拟到的帧，冷启动返回 −1。

#### 1. `obj.module("PerfOpt")` — `PerfOpt.aux2`（17 个导出，调度滤镜 `PerfOpt::Dispatch`）

| 函数签名 | 返回值与说明 |
|---|---|
| `qpc_us()` | `double`；单调高精度 QPC 微秒时间戳 |
| `record_metric(name, us, gc_kb, draws, readbacks)` | `bool`；上报自定义性能样本至停靠监控面板 |
| `record_alert(severity, text)` | `bool`；写入性能预警记录（`severity`: `0..2`） |
| `get_metrics()` | `table { fps_est, last_us, ema_us, p95_us, max_us, vram_used_mb, vram_budget_mb, ram_mb, pool_kb, evictions, cache_gen, total_draws, total_readbacks, alert_count, pressure_level, shader_count }` |
| `prepare_fast_blur(radius=8, aspect=0, quality=0, keep_alpha=false, legacy_radius=false)` | `int token`；LDS 分离高斯 / Dual-Kawase 高速模糊（`quality`: `0..2`） |
| `prepare_fast_glow(threshold=0.8, soft_knee=0.5, intensity=1.0, radius=24, blend_mode=0, tint_r=1, tint_g=1, tint_b=1, anamorphic=0, legacy_radius=false)` | `int token`；Karis 防闪烁 HDR 辉光 |
| `prepare_fast_outline(ol_w=6, ol_r=1, ol_g=1, ol_b=1, ol_a=1, sh_x=8, sh_y=8, sh_blur=10, sh_r=0, sh_g=0, sh_b=0, sh_a=0.65, alpha_thresh=0.5)` | `int token`；JFA+1 $O(\log N)$ 精确欧氏描边与投影 |
| `prepare_anime4k(scale=1, filter_mode=0, strength=0.75, line_thin=0.25, anti_ring=0.85, cas_hdr=true)` | `int token`；缩放与 Anime4K/CAS 增强（`filter_mode`: `0..3`） |
| `prepare_cas(strength=0.85, hdr_mode=true, scale=1.0)` | `int token`；FidelityFX CAS 对比度自适应锐化快捷入口 |
| `prepare_oklab_key(r, g, b, tol=0.22, soft=0.10, despill=0.85, feather=0.5, choke=0, view_matte=false)` | `int token`；Oklab 感知均匀色度抠像 |
| `prepare_noise_grain(mode=0, strength=0.08, scale=32, octaves=4, speed=1, chroma=0.25, seed=0)` | `int token`；OpenSimplex2S fBm / HDR 胶片颗粒 |
| `prepare_stats(alpha_thresh=0.01)` | `int token`；触发 1.2 KB 极小 GPU 规约统计（不修改原图） |
| `get_last_stats()` | `table { min_x, min_y, max_x, max_y, mean_luma, max_luma, alpha_pixels, total_pixels, non_finite_pixels, valid }, int[256] hist` |
| `get_last_histogram()` | `int[256]`；获取最近一次 GPU 规约的 256 桶亮度直方图 |
| `purge_caches()` | `bool`；立即释放 `PerfOpt` 显存池并广播协同回收 |
| `get_capabilities()` | `table { api_version, host_version, shader_count, max_vram_mb, pool_kb, has_hidemenu, has_read_section, has_event_listener, has_d3d_device, zero_copy_hdr }` |

#### 2. `obj.module("CompKit")` — `CompKit.aux2`（14 个导出，调度滤镜 `CompKit::Dispatch`）

> 所有 `prepare_*` 均同时支持**单参数命名表 `{ ... }`** 与**位置参数**两种传参方式。

| 函数签名 | 返回值与说明 |
|---|---|
| `prepare_rsmb(tbl \| shutter_angle, samples, sensitivity, max_blur_px, center_weight, viz_mode)` | `int token`；4 级 GPU 光流 + McGuire 分块最大速度 RSMB 运动模糊（亦支持 `instance_override`） |
| `prepare_retime_mosh(tbl \| mode, blend_t, advect_scale, refresh_rate, block_size, motion_thresh, reset_mosh)` | `int token`；双向遮挡感知光流补帧 (`mode=0`) / 速度平流 Datamosh (`mode=1`) |
| `prepare_svgf(tbl \| temporal_strength, clamp_sigma, spatial_strength, sigma_luma, sigma_chroma, deflicker, atrous_passes, max_history)` | `int token`；SVGF 时域降噪与曝光去闪烁 |
| `prepare_ibk_key(tbl \| screen_type, clip_black, clip_white, edge_softness, despill, choke, light_wrap, view_mode)` | `int token`；IBK 双遮罩抠像（表模式额外支持 `screen_hex`/`screen_balance`/`screen_gain`/`wrap_radius`/`wrap_hex`/`edge_extend`） |
| `prepare_bezier_roto(tbl)` | `int token`；多曲线交互式贝塞尔 Roto（逐节点内外羽化与布尔蒙版合成） |
| `prepare_planar_track(tbl)` | `int token`；4 点平面单应性追踪器（`output_mode`、`border_mode`、`reset_track` 与四角贴图变形） |
| `prepare_optical_flares(tbl \| light_x, light_y, intensity, scale, chroma_disp, anamorphic, starburst, blades, ghost_str, hoop_str, dirt_str, flare_only)` | `int token`；多镜片物理 HDR 光学耀斑（表模式额外支持 `blade_rot`/`tint_hex`） |
| `prepare_z_defocus(tbl \| depth_source, focal_depth, aperture, max_coc, blades, highlight_boost, invert_depth, viz_mode, catseye, barrel_ratio)` | `int token`；深度剥离共享深度多边形/猫眼 Z-Defocus（`depth_source`: `0`=自动 / `1`=Mesh3D / `2`=SmartFX / `3`=亮度 / `4`=径向） |
| `prepare_stabilizer(tbl \| strength, min_cutoff, beta)` | `int token`；平面光流 + One-Euro 视频增稳（表模式支持 `stab_rotation`/`stab_scale`/`auto_zoom`/`max_zoom`/`border_mode`/`reset_track`） |
| `prepare_smartvector_uv(tbl \| output_mode, occ_sigma, blend, use_lighting, reset_ref, inst)` | `int token`；长序列累积光流 SmartVector UV 追踪贴图 |
| `prepare_laplacian_blend(tbl \| mask_mode, levels, param0, param1, param2, param3, capture_b, inst)` | `int token`；Burt-Adelson 多级拉普拉斯无接缝多频段融合（自动读取 `SmartFX` 共享 Matte SRV） |
| `clear_cache()` | `int freed_kb`；清理光流/SVGF 历史帧与临时纹理池 |
| `get_capabilities()` | `table { api_version, shader_count, vram_budget_mb, vram_used_kb, has_hidemenu, has_anchor_handle, has_optical_flow, has_mesh3d_depth, has_smartfx_depth, host_version, has_catseye_bokeh, has_smartvector, has_laplacian_blend }` |

#### 3. `obj.module("GfxCore_GPU")` — `GfxCore.aux2`（19 个导出，调度滤镜 `GfxCore::Dispatch`）

`B.particle("animation", path)` 调用 `GfxCore_GPU.particle_animation(path)`。传入本地普通文件的绝对路径，支持不超过 32 KiB 的 `.anm`、`.anm2` 和 `.txt`。返回内容包含数值变换公式、段落分隔符和参数默认值，拒绝导入时返回空字符串。粒子脚本只解析公式，不执行用户代码。

`B.api.gpu("lens_preset", path)` / `GfxCore_GPU.lens_preset(path)` 读取本地 OFP v3 或 AULENS 1。首项为成功标记（1 或 0），其后每个可见镜片占 32 个数。

`prepare_builtin(kind, a, b, ...) → token`

下表列出底层接口的模式编号。模式 0 对称扩展透明边缘，模式 1 对称裁剪，a、b 分别为水平和竖直方向单侧的整数像素。模式 2 接受 RGB24 和保留亮度开关（0 或 1）。模式 3 接受明亮度（0–200）和 0。模式 4 接受相等的亮度与饱和度（0–200）。

模式 5/6 为扩边或固定尺寸模糊，7/8 为按 Y 坐标或角度斜切，9 为边界模糊，10 为马赛克，11–16 为六种色偏，17 为方向模糊，18 为上下镜像，19 为居中圆形遮罩，20 为极坐标变换，21 为居中放射模糊。遮罩的圆形覆盖图由宿主生成。`prepare_quads` 模式 13 将单张图按变换绘入临时缓冲。旧式 20 数值行使用像素 UV，五数值顶点使用归一化 UV。

绑定后可直接调用原效果名。下面依次为镜头模糊、渐变、凸边缘、光栅扭曲和波纹的原生调用形式。渐变端点取 −1 时保留原色。时间使用物件内秒数。随机振幅与纵向光栅扭曲仍交给宿主。

每次只选择一种形式。低层调用返回命令令牌，仍需调用 `B.render.submit(obj, "gfx", gfx, token)` 提交。通常直接用绑定后的 `obj.effect`，它会检查回执和回退条件。镜头模糊半径范围为 0–100。

```text
gfx.prepare_builtin(22, radius, 0)
gfx.prepare_builtin(23, color1, color2, centerY, width)
gfx.prepare_builtin(24, width, angle, height)
gfx.prepare_builtin(25, amplitude, wavelength, cycle, obj.time)
gfx.prepare_builtin(26, wavelength, height, speed, centerX, centerY, obj.time)
```

`prepare_quads(9, data, w, h, 0, 0, 0) → token`

`B.render.sprites(obj, vertices, alpha)` 按顺序提交 1 到 4096 个同贴图四边形，透明系数可统一设置或逐块给出。目标须为 `tempbuffer`，使用普通混合，关闭剔除和公告板。模式 9 按 `x,y,z,u,v,alpha` 打包顶点。通过 `get_capabilities()` 中的 `sprite_draws` 和 `sprite_fallbacks` 区分 GPU 提交与宿主代绘。

用 `B.render.drawpoly(obj, vertices, arity, alpha)` 提交普通离屏多边形。每批最多 16384 个顶点。模式 10、11 分别处理彩色四边形和三角形，顶点格式为 `x,y,z,r,g,b,a`，RGB 未预乘。模式 12 处理纹理三角形，顶点格式同模式 9。仅用于测试时将 `prepare_quads` 的第五个参数设为 1，可请求 SDK 绘制。

在 `framebuffer` 上，可用 `B.render.instances(obj, face, xyz, alpha)` 绘制形状和贴图相同、位置不同的图元。每个顶点为 `{x,y,z,u,v}` 或 `{x,y,z,r,g,b,a}`。`face` 含 3 或 4 个局部顶点，`xyz` 按 `{x1,y1,z1,x2,y2,z2,...}` 排列。每批最多 21,845 个三角形或 4,096 个四边形。整批不透明度默认为 1。返回 `false` 时调用方应使用普通绘制。

`B.render.drawpoly(obj, vertices, arity, alpha, order)` 默认按提交顺序稳定处理共面图元。需要与原版相机的遮挡顺序一致时，可传 `"camera"`。该选项只影响首批、默认采样、无剔除和公告板、同一 Z 值且使用特殊混合的多个图元。它通过 SDK 相机队列绘制，重叠区可能随视角换序。

`prepare_shader(name, target, sources, constants, sampler, x, y, z) → token`

`prepare_shader(name, "object", sources, constants, sampler, x, y, z, effect_id) → token`

仅在写入当前物件的最后一次像素着色时使用 B.render.final_pixel。它会传入当前效果 ID。后面还有绘制、变换或其他图像处理时，请使用 B.render.pixel。

[GfxCore 渲染 API v1](../../NativeSrc/PublicSDK/gfxcore_render_api.h) 允许其他插件直接传入 D3D11 纹理。调用 get_capabilities() 可读 render_api、native_draws、script_draws、standard_draws 和 render_fallbacks。计数从插件加载起累计。顶层共享组会为符合条件的内置图形、图片、视频和文本调用 draw_standard。它核验组、目标 ID 和标准描画。支持宿主先完成色调校正、模糊、单色化、描边、马赛克和色偏，再提交标准绘制。单层平面剪贴可在宿主遮罩内提交。其他视频效果、嵌套组和复杂剪贴交回宿主。standard_draws 仅统计成功提交。

计算着色最后写回物件时可以用 B.render.final_compute。对使用套件调度器的命令，仅在最后一次提交时传 B.render.submit(obj, key, mod, token, start, true)。中间纹理或需要继续绘制时省略最后一项。

`prepare_shader(name, target, sources, constants, sampler, 0, 0, 0, slot, steps) → token`

批量执行 2 至 32 轮像素着色。slot 从 1 开始，每轮用 steps 中的对应值替换该常量，并将输出作为下一轮的第一张输入纹理。

建议用 `B.render.pixel(obj, ...)` 或 `B.render.compute(obj, ...)` 提交套件着色器。它们检查执行回执，原生通道无法启动时交给 Script2。

| 函数签名 | 返回值与说明 |
|---|---|
| `prepare_radiance_cascades(num_cascades, interval_base, gi_intensity, emission_boost, absorption, amb_r, amb_g, amb_b, luma_thresh)` | `int token`；2D Radiance Cascades 零拷贝全局光照 |
| `prepare_fluid_step(sim_id, dt, viscosity, vorticity, dissipation, pressure_iters, splat_x, splat_y, splat_fx, splat_fy, splat_radius, dye_r, dye_g, dye_b, blend, reset, use_src_obstacle, paired=false, splat_history=nil, multigrid=false)` | `int token`；持久化显存 2D MacCormack 纳维-斯托克斯流体步进 |
| `prepare_kawase_bloom(threshold, soft_knee, intensity, radius, mip_levels, scatter, tint_r, tint_g, tint_b)` | `int token`；Jimenez 13-Tap 6-Mip 抗闪烁辉光 |
| `prepare_kuwahara(radius, sharpness, eccentricity, alpha_aniso)` | `int token`；Kyprianidis 各向异性 8 扇区 Kuwahara 油画 |
| `prepare_jfa_sdf(alpha_thresh, max_dist, output_mode, glow_strength, outline_width, glow_r, glow_g, glow_b)` | `int token`；JFA+1 欧氏 SDF 距离场与霓虹轮廓 |
| `prepare_lut3d(lut_slot=0, lut_strength=1, exposure_ev=0, enable_agx=1, dispersion=0, vignette=0, grain=0, contrast=1, sat=1, halation=0, halation_tail=0.55)` | `int token`；四面体 3D LUT + AgX 后期管线 |
| `prepare_agx_spectral(lut_slot=0, lut_strength=0, exposure_ev=0, enable_agx=2, dispersion=0.015, vignette=0, grain=0, contrast=1, sat=1, halation=0, halation_tail=0.55)` | `int token`；AgX + 7 波段柯西色散 + 胶片光晕后期管线 |
| `set_lut3d(slot, size, float_array)` | `bool`；上传 `size^3 × 3`（或 `× 4`）3D LUT 数据至显存槽位（`slot ∈ [0,15]`，`size ∈ [2,65]`） |
| `clear_vram_cache()` | `bool`；清空所有持久流体状态与显存池 |
| `get_capabilities()` | `table { api_version, host_version, shader_count, max_vram_mb, vram_used_kb, active_fluid_sims, loaded_luts, has_hidemenu, queue_capacity, queue_pending, zero_copy_hdr }` |

#### 4. `obj.module("ParticleFX")` — `ParticleFX.aux2`（7 个导出，调度滤镜 `ParticleFX::Dispatch`）

| 函数签名 | 返回值与说明 |
|---|---|
| `prepare_particles(sim_id, count, emitter, attractor, curl_str, curl_freq, attr_force, gravity, vortex, drag, shape, blend, size, hdr_int, col_a_hex, col_b_hex, cam_yaw, cam_pitch, orbit_spd, cam_dist, emit_rad, init_spd, life_sec, seed, floor_on, floor_y, restit, use_obs, width, height, reset)` | `int token`；百万级 GPU Compute 粒子仿真与渲染（`count` 最高 1,048,576） |
| `prepare_clouds(coverage, density, sun_azim, sun_elev, sun_int, silver_lining, wind_spd, cloud_bot, cloud_top, march_steps, tonemap, ev, comp_src, sun_hex, sky_hex, sim_time, width, height)` | `int token`；Nubis Perlin-Worley 3D 体积云海光线步进 |
| `prepare_fire_smoke(mode, temp_k, curl_turb, density, emit_boost, rise_spd, plume_scale, smoke_ext, march_steps, tonemap, comp_src, sim_time, light_x, light_y, godray_int, light_hex, use_ext_depth, width, height)` | `int token`；`mode=0..2` 黑体体积火/爆炸/浓烟；`mode=3` 深度感知体积雾与聚光丁达尔光束 |
| `prepare_mpm_2d(sim_id, count, mat_id, emitter, grav_y, stiffness, viscosity, fric_deg, radius, hdr_int, col_a_hex, col_b_hex, seed, tonemap, comp_src, use_obs, substeps, reset, width, height)` | `int token`；GPU Compute 2D MLS-MPM 四材质连续体（`mat_id`: `0`=液/`1`=果冻/`2`=雪/`3`=砂） |
| `clear_cache()` | `bool`；释放持久化 GPU 粒子/MPM 显存缓冲 |
| `get_capabilities()` | `table { api_version, host_version, shader_count, max_particles, max_vram_mb, vram_used_kb, active_particle_sims, has_hidemenu, queue_capacity, queue_pending, zero_copy_hdr, external_depth_linked, has_mpm_2d }` |

#### 5. `obj.module("AudioKit_Bridge")` — `AudioKit.aux2`（6 个导出，无 `::Dispatch`）

| 函数签名 | 返回值与说明 |
|---|---|
| `soundregister(path_utf8[, layer, frame, length])` | `bool`；通过内部异步消息队列与 `EDIT_SECTION` 可撤销地向时间轴添加音频媒体对象 |
| `analyze_wav_beats(path_utf8[, fps=60])` | 返回只读元表对象（属性 `.bpm`, `.phase_sec`, `.duration_sec`, `.sample_rate`, `.ok`, `.beat_frames`, `.onset_frames`, `.beat_times`, `.onset_times`）；旧版宿主降级返回 `table, beat_frames, onset_frames` |
| `measure_lufs(left_pcm_arr[, sample_rate=48000, right_pcm_arr])` | `double lufs`；精确 ITU-R BS.1770-4 积分响度测量（静音返回 `-70.0`） |
| `live_bus()` | `table { frame_id, rms, peak, lufs_momentary, lufs_short, lufs_integrated, true_peak_dbtp, true_peak_hold_dbtp, gain_reduction_db, bass, mid, treble, beat, onset, bpm, pitch_hz, ... }`；零拷贝实时音频 MIR 与 EBU R128 响度快照 |
| `get_capabilities()` | `table { api_version, host_version, avx2_enabled, has_cache_handle, has_edit_handle, msg_window_ready, filter_count, edit_menu_count, soundregister_queued, soundregister_applied }` |

#### 6. `obj.module("Mesh3D")` — `Mesh3D.aux2`（6 个导出，调度滤镜 `Mesh3D::Dispatch`）

| 函数签名 | 返回值与说明 |
|---|---|
| `prepare_render(opts_tbl)` | `int token`；接收配置表渲染硬件 4×MSAA PBR 场景。常用键：`width`, `height`, `model_type` (`0..5`), `model_path` (`.glb`/`.gltf`/`.obj`/`.pmd`/`.pmx`), `ground_plane`, `sort_transparent`, `weighted_oit`, `exact_oit`, `shading_mode` (`0..5`), `tx`/`ty`/`tz`, `rx`/`ry`/`rz`, `scale`, `anim_time`, `anim_clip`, `dq_twist`, `sync_camera`, `cam_scale`, `cam_yaw`/`cam_pitch`/`cam_dist`/`cam_fov`（或显式 `cam_x/y/z`, `target_x/y/z`, `cam_roll`）, `albedo_hex`/`metallic`/`roughness`/`anisotropy`/`clearcoat`/`iridescence`/`film_nm`, `key_azim`/`key_elev`/`key_intensity`/`key_hex`, `rim_intensity`/`rim_hex`, `ibl_intensity`, `cast_shadows`, `tonemap`, `exposure_ev` |
| `preload_mesh(path_utf8)` | `bool`；提前解析并缓存外部 3D 模型至内存/显存 |
| `get_mesh_info(path_utf8)` | `table { vertices, indices, triangles, submeshes, materials, textures, bones, animations, valid }` |
| `clear_cache()` | `bool`；释放已缓存的 3D 模型与 MSAA/Shadow 渲染目标 |
| `get_capabilities()` | `table { api_version, host_version, shader_count, msaa_samples, shadow_map_size, max_bones, cached_models, vram_used_kb, queue_pending, has_hidemenu, has_depth_export, hardware_pbr }` |

#### 7. `obj.module("TextVec")` — `TextVec.aux2`（7 个导出，调度滤镜 `TextVec::Dispatch`）

| 函数签名 | 返回值与说明 |
|---|---|
| `prepare_svg_lottie(opts_tbl)` | `int token`；渲染 SVG/Lottie 矢量动画。常用键：`width`, `height`, `time`, `file_path`, `preset` (`0..2`), `trim_start`/`trim_end`/`trim_offset`, `stroke_scale`, `dash_len`/`dash_gap`/`dash_offset`, `path_offset`, `wiggle_amp`/`wiggle_freq`, `speed`, `loop_mode`, `manual_time`, `scale`, `rotate`, `pos_x`/`pos_y`, `hdr_boost` |
| `prepare_mtsdf_text(opts_tbl)` | `int token`；渲染 DirectWrite 可变字体 4 通道 MTSDF 排版。常用键：`width`, `height`, `text`, `font`, `align`, `weight` (`100..900`), `width_axis` (`50..200`), `slant` (`-20..20`), `tracking`, `line_spacing`, `font_size`, `zoom`, `rotate`, `pos_x`/`pos_y`, `fill_hex`, `fill_opacity`, `hdr_boost`, `outline_width`, `outline_hex1`/`outline_hex2`, `bevel`, `glow_radius`/`glow_intensity`/`glow_hex`, `shadow_*` |
| `prepare_shape(opts_tbl)` | `int token`；渲染 MG 参数化形状图层。常用键：`width`, `height`, `time`, `shape_type` (`0..4`), `size_w`/`size_h`, `corner_radius`, `points`, `inner_ratio`, `trim_*`, `dash_*`, `path_offset`, `wiggle_*`, `fill_mode`, `fill_hex1`/`fill_hex2`, `grad_angle`, `fill_opacity`, `stroke_width`/`stroke_hex`/`stroke_hdr`, `line_cap`/`line_join`, `scale`, `rotate` |
| `get_file_info(path_utf8)` | `table { valid, format, width, height, fps, duration_ms, shapes, layers }` |
| `clear_cache()` | `bool`；释放 MTSDF 字形图集与矢量文件缓存 |
| `get_capabilities()` | `table { api_version, host_version, shader_count, msaa_samples, dwrite_available, varfont_available, colr_available, mtsdf_tile_size, has_hidemenu, has_file_drop, vram_used_kb, cached_glyphs, cached_files }` |

#### 8. `obj.module("SmartFX")` — `SmartFX.aux2`（10 个导出，调度滤镜 `SmartFX::Dispatch`）

| 函数签名 | 返回值与说明 |
|---|---|
| `prepare_anime4k(strength=1, line_thin=0.35, deblur=0.75, anti_ring=0.8, passes=1[, onnx_path])` | `int token`；Anime4K-v4 CNN 与 4K 分块零拷贝 D3D11↔D3D12 DirectML 超分 |
| `prepare_depth_relight(out_mode=0, depth_scale=1, norm_str=3, lx=0.4, ly=-0.35, lz=1.1, lr=1, lg=0.95, lb=0.86, lint=1.6, rim=0.45, amb=0.35, fog_dens=0.25, fr=0.43, fg=0.56, fb=0.72[, onnx_path])` | `int token`；单目深度估计 + 2.5D PBR 重打光与深度雾（同步刷新共享 Depth/Normal SRV 与 `Aul2AovMeta`） |
| `prepare_matting(out_mode=0, sens=1, thresh=0.38, soft=0.18, guided_rad=4, edge_refine=0.85, center_prior=0.25, decon=0.65[, onnx_path])` | `int token`；免 Trimap 智能抠像、RVM 循环视频抠像与 SAM2 提示分割（同步刷新共享 Matte SRV） |
| `prepare_denoise(strength=0.75, sigma_luma=0.12, sigma_chroma=0.22, radius=3, detail_preserve=0.25[, onnx_path])` | `int token`；3×3 块 Joint NLM + 联合双边 / DirectML 神经降噪 |
| `prepare_frame_interp(tbl \| timestep=0.5, reset_history=false[, onnx_path])` | `int token`；RIFE 光流 / DirectML 神经补帧插值 |
| `prepare_inpaint(tbl \| mask_mode, box_x, box_y, box_w, box_h, feather[, onnx_path])` | `int token`；LaMa / FMM GPU 物体擦除与内容修复（`mask_mode`: `0..2`） |
| `inspect_model(onnx_path)` | `table { valid, archetype, input_count, output_count, in_channels, in_w, in_h, ... }`；离线探测本地 `.onnx` 张量布局与模型架构（SR / Depth / RVM / RIFE / SAM2 / LaMa） |
| `clear_cache()` | `bool`；释放共享深度/法线/抠像纹理与 DirectML/ONNX 会话缓存 |
| `get_capabilities()` | `table { api_version, host_version, shader_count, has_directml, has_ort, has_dml_ep, ort_api_version, cached_sessions, max_vram_mb, vram_used_kb, has_hidemenu, queue_capacity, queue_pending, has_depth_srv, has_normal_srv, has_matte_srv, zero_copy_hdr }` |

#### 9. `obj.module("ColorIO")` — `ColorIO.aux2`（9 个导出，调度滤镜 `ColorIO::Dispatch`）

| 函数签名 | 返回值与说明 |
|---|---|
| `prepare_aces_grade(idt=0, odt=2, ev=0, temp=0, tint=0, contrast=1, sh=0, mid=0, hi=0, sat=1, lift_r,g,b,m, gam_r,g,b,m, gain_r,g,b,m, hvh[0..5], hvs[0..5], sat_sh=0, sat_hi=0, mix=1, offset_r,g,b,m, peak_nits=1000, lut_path, lut_strength=0, lut_space=0, legacy_peak=0)` | `int token`；37 参 ACES 2.0 / 10 Log IDT / Bradford WB / LGG / 6 扇区曲线 / `.cube` 3D LUT / 7 ODT 调色管线 |
| `prepare_scopes(use_oklab_vec=false, is_linear=false, hdr_ceil=1.25, stride=1, display_mode=-1)` | `int token`；驱动停靠窗「视频示波器」采集当前帧（4 路 LDS GPU 原子直方图） |
| `get_last_scope_stats()` | `table { valid, total_pixels, hdr_over100_pixels, clip_zero_pixels, non_finite_pixels, max_luma, max_r, max_g, max_b, mean_luma, waveform_nonzero, parade_r_nonzero, parade_g_nonzero, parade_b_nonzero, vector_nonzero, cie_nonzero }` |
| `get_project_prefs()` | `table { default_idt, default_odt, scope_mode, scope_vector_oklab, exr_compression, exr_half_float }` |
| `set_exr_aov_layer(layer_name)` | `bool`；切换当前 OpenEXR 多层 AOV 通道组（如 `"RGB"`、`"diffuse"`、`"depth"`） |
| `list_exr_layers(path_utf8)` | `string`；以逗号分隔返回 OpenEXR 文件包含的全部 AOV 图层名称 |
| `clear_cache()` | `bool`；清理显存暂存池与 3D LUT 纹理 |
| `get_capabilities()` | `table { api_version, host_version, shader_count, idt_count, odt_count, pool_kb, has_hidemenu, has_exr_rle, has_hdr_rgbe, has_pfm, has_opt_bus, has_shared_depth, has_shared_flow, zero_copy_hdr }` |

---

### 4.3 `NativeSrc/PublicSDK/aul2box_bus.hpp`（v2.0）与 `d3d11_state_guard.hpp` C++ 开发参考

`aul2box_bus.hpp` 是**纯头文件（Header-Only, C++17/C++20）、零外部依赖、零硬链接耦合**的跨插件公共 SDK（`kBusSdkVersion = 20000u`，100% 向后兼容 v1 `10200u`）。它只通过 `GetModuleHandleW` + `GetProcAddress` 动态发现已加载模块，**绝不调用 `LoadLibraryW`**，不会锁定任何 `.aux2` 的引用计数，完全兼容 AviUtl2 `.au2pkg` 热卸载。

#### 导出符号、纹理格式与 v2.0 结构清单

| 提供者模块 | 导出 C-ABI 符号 | 辅助获取函数（`aul2box_bus::`） | DXGI 纹理格式 / 结构体与用途 |
|---|---|---|---|
| `GfxCore.aux2` | `GfxCore_GetStbnSRV` | `acquire_stbn_srv(dev)` | `Texture3D` 64×64×16 `R8_UNORM` 时空蓝噪波 |
| `Mesh3D.aux2` | `Mesh3D_GetLastDepthSRV` / `Mesh3D_GetLastNormalSRV` / `Mesh3D_GetLastMotionSRV` / `Mesh3D_GetLastObjectIdSRV` | `acquire_3d_depth_srv(dev)` / `acquire_3d_normal_srv(dev)` / `acquire_3d_motion_srv(dev)` / `acquire_3d_object_id_srv(dev)` | `R32_FLOAT` 线性深度、表面法线、3D 屏幕运动矢量、Object ID / Cryptomatte |
| `SmartFX.aux2` | `SmartFX_GetLastDepthSRV` / `SmartFX_GetLastNormalSRV` / `SmartFX_GetLastMatteSRV` | `acquire_ai_depth_srv(dev)` / `acquire_best_depth_srv(dev, prefer_3d)` / `acquire_normal_srv(dev)` / `acquire_matte_srv(dev)` | `R32_FLOAT` 单目深度、`R16G16B16A16_FLOAT` 法线、`R16_FLOAT`/`R32_FLOAT` 软遮罩 |
| `CompKit.aux2` | `CompKit_GetLastFlowSRV` | `acquire_flow_srv(dev)` | `Texture2D` `R16G16_FLOAT` / `R32G32_FLOAT` 稠密双向光流矢量 |
| `ColorIO.aux2` | `ColorIO_GetLut3DSRV` | `acquire_color_lut3d_srv(dev)` | `Texture3D` 当前生效的 `.cube` 3D LUT SRV |
| 任意 AOV 生产者 | `Aul2Box_GetAovMeta` | `get_aov_meta(mod, channel_id, &meta)` / `get_3d_aov_meta` / `get_ai_aov_meta` / `get_comp_aov_meta` | 带版本号 **`Aul2AovMeta`**（`struct_size`, `frame_id`, `width`, `height`, `flags` [`kAovFlag*`], `depth_near`, `depth_far`, `view_proj[16]`, `gpu_time_ms`） |
| `AudioKit.aux2` | `AudioKit_GetLiveBus` | `get_audio_live_bus(&bus)` | 带版本号 **`Aul2AudioLiveBus`**（`struct_size`, `frame_id`, `rms`, `peak`, `lufs_momentary`, `lufs_short`, `bass`, `mid`, `treble`, `beat`, `onset`, `bpm`, `pitch_hz`） |
| `PerfOpt.aux2` | `Aul2Box_BusRegisterPluginV2` / `PerfOpt_ReportGpuMetrics` / `PerfOpt_RegisterMemoryConsumer` / `PerfOpt_UnregisterMemoryConsumer` / `PerfOpt_ReportMetrics` | `register_plugin_v2(...)` / `ScopedMemoryConsumer` / `report_gpu_metrics(...)` / `report_metrics(...)` | Bus v2 插件注册（自动回退 v1）、协同 VRAM 回收（`kPressureOk=0`, `Warn=1`, `Crit=2`）及真实 CPU + 硬件 GPU 毫秒级遥测 |

#### Bus SDK v2.0 核心 C++ 工具类（`Aul2GpuTimerRing` 与 `D3D11StateGuard`）

- **`aul2box_bus::Aul2GpuTimerRing` & `ScopedGpuTimer`**（`aul2box_bus.hpp`）：三缓冲非阻塞硬件 D3D11 GPU 时间戳查询环（`DISJOINT` + `TIMESTAMP_START` + `TIMESTAMP_END`）。严格使用 `D3D11_ASYNC_GETDATA_DONOTFLUSH` 轮询已完成槽位（**零管线停顿**），同时维护最新值 `last_ms()` 与平滑均值 `ema_ms()`，宿主 `ID3D11Device*` 变化时自动重建，并在 `reset()` / 析构时确定性释放全部 COM 查询对象。
- **`aul2box_bus::D3D11StateGuard`**（`NativeSrc/PublicSDK/d3d11_state_guard.hpp`）：全管线 RAII `ID3D11DeviceContext` 状态守卫，完整保存并还原 **IA**（InputLayout、4 VB、IB、Topology）、**VS/PS/CS**（Shader、8 CB、16 SRV、8 Sampler 及保留计数器的 8 CS UAV）、**GS/HS/DS**、**RS**（State、16 Viewport、16 ScissorRect）与 **OM**（8 RTV + DSV、BlendState、DepthStencilState）。提供 `unbind_hazards()`、`unbind_compute_io()` 与 `flush_vram_reclaim()`，严禁调用破坏性的 `ClearState()`。

> **所有权与线程安全契约 (Bus SDK v1.1+ / v2.0)**：每个 `*_GetLast*SRV()` 导出在提供者内部互斥锁保护下执行 `AddRef()` 并返回**拥有所有权**的 `ID3D11ShaderResourceView*`。`aul2box_bus::acquire_*_srv(dev)` 会立即以 `ScopedSrvRef::attach` 接管所有权（无二次 `AddRef`），验证 `ID3D11Device` 一致性并在作用域退出时确定性调用 `Release()`。**务必在 `func_proc_video` 中使用 `D3D11StateGuard`（或手动解绑 SRV 槽位）再返回宿主**。

#### 外部 C++ `.aux2` / `.auf2` 插件集成范例（Bus SDK v2.0）

```cpp
#include "aul2box_bus.hpp"
#include "d3d11_state_guard.hpp"

// 1. 插件级协同显存消费者（注意：必须在 UninitializePlugin 显式反注册，切勿依赖 DllMain 静态析构！）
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
    // register_now() 内部调用 register_plugin_v2，旧版 PerfOpt 自动回退 v1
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

// 2. 在 func_proc_video 中零拷贝获取上游 Depth/STBN + AOV 元数据 + 音频 MIR 并上报真实 GPU 耗时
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
    // ... Dispatch Compute Shader（可用 depth_meta.view_proj / audio.beat 驱动）...
    state_guard.unbind_compute_io();

    aul2box_bus::report_gpu_metrics("MyPlugin.Render", /*cpu_us=*/45.0, g_gpu_timer.last_ms(), 0.0, 1, 0);
}
```

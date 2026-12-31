# Aul2Box 第三方开发者 SDK 指南

> **简体中文** | [English](../en/THIRD_PARTY_SDK.md)
>
> **定位**：面向 AviUtl2 脚本作者与插件开发者的**极薄、零绑架**公开入口。
> **核心承诺**：稳定保持导出命名空间、函数名、参数顺序与返回值契约；即使终端用户**未安装 Aul2Box**，脚本也可零报错自动回退至 AviUtl2 原生 `obj.*` 与纯 Lua 算法。

---

## 1. 5 行零绑架接入模板（推荐标准写法）

```lua
--track@radius:模糊半径,0,400,48,1
local ok, aul2 = pcall(require, "aul2_sdk")
if ok then
    aul2.fx.blur(obj, radius) -- 装了 Aul2Box 且半径>=16 自动走 PerfOpt GPU，否则自动回退原版ぼかし
else
    obj.effect("ぼかし", "範囲", radius) -- 用户没装任何依赖也能直接运行
end
```

VS Code 用户可将 [Tools/LuaLS/aul2_sdk.meta.lua](../../Tools/LuaLS/aul2_sdk.meta.lua) 加入 `.luarc.json` 的 `workspace.library`，即可获得完整自动补全与类型检查。

---

## 2. 六大命名空间速查

| 命名空间 | 核心入口 | 装了 Aul2Box 走什么 | 未安装时自动降级 |
|---|---|---|---|
| **元信息** | `api_version` (`1`)、`version` (`"1.0.0"`)、`available()`、`has(cap)` | 探测 `perfopt` / `gfxcore` / `mesh3d` / `core` | 返回 `false` |
| **`aul2.fx`** | `blur` / `glow` / `outline` / `chromakey` / `noise` / `resize` / `stats` | `PerfOpt.aux2` 预编译 GPU 计算着色器（JFA/可分离模糊/Mip 辉光/Oklab/LDS 统计） | 自动回退宿主原生 `obj.effect(...)` |
| **`aul2.batch`** | `quads(obj, cap)` → `:add` / `:add_rect` / `:flush(alpha)` | `GfxCore` GPU 批量/共享实例提交 | 自动回退单次 `obj.drawpoly(verts, 4, alpha)` |
| **`aul2.scene`** | `camera(obj)` / `light(obj, slot)` / `project(obj, x, y, z, cam)` | 编辑视角（`camera_mode == 2`）自动对齐 `Mesh3D` 右键轨道相机 + 统一灯光总线 | 回退 `obj.getoption("camera_param")` |
| **`aul2.audio`** | `level(obj, band)` / `bpm(obj)` | 读取全局共享频段/低音/节拍缓存（全时间轴零重复分析） | 返回 `0.0` / `nil` |
| **`aul2.math`** | `clamp` / `lerp` / `smoothstep` / `rand01` / `ease` / `bezier_lut` / `fbm3` / `quat` | `aul2box_core.mod2` SSE2/AVX2 原生 C++20 数值核 | 确定性纯 Lua 等价实现（全防 `NaN`） |
| **`aul2.mem`** | `slot(name)` / `publish(obj, slot)` / `read(obj, slot)` / `pingpong(a, b)` | 同帧零拷贝 VRAM `cache:` 共享槽与 Ping-Pong | 直接基于 `obj.copybuffer` / `obj.pixelshader` |

---

### 按需加载的共享引擎

六组基础接口之外，另有 11 个可选模块。请检查具体模块。缺少配套 Lua 文件时，对应字段可能为 `nil`，单看 `available()` 无法判断全部模块能否使用。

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

## 3. 实用 15 行 Cookbook 示例

### 示例 1：批量绘制 500 张旋转卡片（零 GC + 自动合批）
```lua
local ok, aul2 = pcall(require, "aul2_sdk")
if ok then
    local q = aul2.batch.quads(obj, 500)
    for i = 1, 500 do
        local a = i * 0.25 + obj.time
        q:add_rect(math.cos(a) * i * 0.8, math.sin(a) * i * 0.5, -i * 2, 40, 40, a * 30)
    end
    q:flush(1.0)
end
```

### 示例 2：编辑视角 & 正式渲染完全一致的 3D 屏幕投影
```lua
local aul2 = require("aul2_sdk")
local cam = aul2.scene.camera(obj) -- 右键旋转编辑视角自动对齐 Mesh3D 深度视角
local light = aul2.scene.light(obj, 1)
if cam and light then
    local sx, sy, depth_m = aul2.scene.project(obj, light.x, light.y, light.z, cam)
    if sx then obj.ox, obj.oy = sx, sy end
end
```

### 示例 3：接入全局音频节拍与 AVX2 贝塞尔缓动
```lua
local aul2 = require("aul2_sdk")
local beat = aul2.audio.level(obj, 5) -- 1=总音量 2=低音 5=节拍脉冲
local lut = aul2.math.bezier_lut(0.16, 1.0, 0.3, 1.0, 64)
local idx = math.floor(aul2.math.clamp(beat, 0, 1) * 63) + 1
obj.zoom = 1.0 + lut[idx] * 0.35
```

### 示例 4：零拷贝跨层传递显存遮罩
```lua
-- 上游图层：把当前处理完的显存画面发布到命名槽
local aul2 = require("aul2_sdk")
aul2.mem.publish(obj, "my_mask")

-- 下游图层：直接按槽名传给着色器或 copybuffer（全程零 CPU 回读）
local mask_buf = aul2.mem.slot("my_mask")
obj.pixelshader("my_ps", "object", {"object", mask_buf}, {1.0}, "copy", "clamp")
```

### 示例 5：C/C++ 插件接入跨插件显存总线
原生 `.aux2` / `.auf2` 开发者可直接拷贝单头文件 [NativeSrc/PublicSDK/aul2box_bus.hpp](../../NativeSrc/PublicSDK/aul2box_bus.hpp)（参考示例见 [NativeSrc/Samples/ThirdPartyBusSample](../../NativeSrc/Samples/ThirdPartyBusSample)），以纯 C ABI 读取 `Mesh3D` 深度/法线、共享 `GfxCore` STBN 蓝噪波，并注册显存压力协同回收回调。

---

## 4. 开箱即用的 4 份完整 `.anm2` 示例脚本（`Examples/SDK_Samples/`）

以下 4 份完整脚本可直接复制到 AviUtl2 的 `Script/` 目录（或从 `Studio` / `Complete` 发行包的 `Plugin/GfxCore/SDK_Samples/` 中提取），并均已通过 `Tools/test_aul2_sdk.py` 在**已安装 Aul2Box** 与**未安装 Aul2Box（纯原版回退）** 双模式及 `NaN`/`±Inf` 模糊测试下的自动化验证：

| 示例脚本 | 演示的 SDK 能力 | 无 Aul2Box 时的零报错回退 |
|---|---|---|
| [`01_SDK_FastBlurGlow.anm2`](../../Examples/SDK_Samples/01_SDK_FastBlurGlow.anm2) | `aul2.fx.blur` / `aul2.fx.glow` 零回读 GPU 加速与 `--filter` 安全保护 | 自动回退原生 `obj.effect("ぼかし", ...)` 与 `obj.effect("発光", ...)` |
| [`02_SDK_BatchRingCards.anm2`](../../Examples/SDK_Samples/02_SDK_BatchRingCards.anm2) | `aul2.batch.quads` 高数量卡片环合批 + `aul2.math.bezier_lut` / `aul2.math.ease` | 自动回退纯 Lua 缓动与单次合批 `obj.drawpoly(verts, 4, alpha)` |
| [`03_SDK_3DLightProject.anm2`](../../Examples/SDK_Samples/03_SDK_3DLightProject.anm2) | `aul2.scene.camera`（编辑视角与渲染视角一致）+ `aul2.scene.light` + `aul2.scene.project` | 自动回退 `obj.getoption("camera_param")` 与纯 Lua 针孔投影 |
| [`04_SDK_AudioReactiveMask.anm2`](../../Examples/SDK_Samples/04_SDK_AudioReactiveMask.anm2) | `aul2.audio.level` / `aul2.audio.bpm` 共享音频总线 + `aul2.mem.publish` / `aul2.mem.read` 零拷贝显存槽 | 自动回退 `obj.getaudio` 频谱 + `obj.getinfo("bpm")` + `obj.copybuffer` |

更多展示工程见 [Examples/README.md](../../Examples/README.md)。

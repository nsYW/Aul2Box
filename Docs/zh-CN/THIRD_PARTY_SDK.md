# Aul2Box 第三方开发者 SDK 指南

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

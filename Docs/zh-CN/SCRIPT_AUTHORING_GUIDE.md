# AviUtl2 + Aul2Box 脚本编写与性能优化实战指南

> 以下索引保留 v1.0.0 的编号。RC4 新增 2 份脚本、7 个菜单入口和 2 个原生导出，详见[迁移与验证说明](CLASSIC_COMPATIBILITY.md)。

> [English](../en/SCRIPT_AUTHORING_GUIDE.md) | **简体中文** | [日本語](../ja/SCRIPT_AUTHORING_GUIDE.md) | [한국어](../ko/SCRIPT_AUTHORING_GUIDE.md) | [项目主页](../../README.zh-CN.md) | [用户说明书](USER_MANUAL.md) | [API 参考手册](API_REFERENCE.md) | [GitHub](https://github.com/nsYW/Aul2Box)
>
> 本指南面向希望基于 **AviUtl ExEdit2 (AviUtl2, LuaJIT 2.1 / D3D11 FP16)** 与 **Aul2Box (`aul2box.lua` / `aul2box_core.mod2` / `@Aul2Box_Shader.anm2`)** 开发高性能、零崩溃、零 GC 抖动 Script2 脚本的开发者。
> 文中所有规则均经 AviUtl2 实机与自动化脚本（`Tools/verify_all.py`）全面验证，文末 **6 个完整实战模板均已通过真实 `luaJIT.dll` 语法检查与 Windows SDK `fxc.exe /WX /Ges /O3` 严格编译验证**，可直接复制到 `%AppData%\Script\` 运行。

> **第三方脚本零锁定快速接入（推荐）**：只需 `local ok, aul2 = pcall(require, "aul2_sdk"); local obj = ok and aul2.wrap(obj) or obj`（可选 `{ accelerate = true }`），即可在保持标准 `obj.*` 完全兼容的前提下调用 `obj:blur/glow/outline/quads/camera/light/audio_level/publish` 与 `aul2.math` / `aul2.engine`；未安装 Aul2Box 时自动退回原生宿主与确定性纯 Lua 实现。详见 [API 参考手册](API_REFERENCE.md)。

---

## 目录

1. [AviUtl2 五大脚本格式与完整头部指令速查](#1-aviutl2-五大脚本格式与完整头部指令速查)
2. [实战避坑指南与 Aul2Box 架构范式](#2-实战避坑指南与-aul2box-架构范式)
3. [6 个可直接运行的完整实战模板](#3-6-个可直接运行的完整实战模板)
4. [脚本自检、着色器验证与自动优化工作流](#4-脚本自检着色器验证与自动优化工作流)

---

## 1. AviUtl2 五大脚本格式与完整头部指令速查

### 1.1 五大脚本扩展名与组织形式

| 扩展名 | 类别 | 默认编码 | 默认 Lua VM | 典型入口/输出方式 |
|---|---|---|---|---|
| **`.anm2`** | 动画效果 / 滤镜（加 `--filter` 支持滤镜对象） | **UTF-8 无 BOM** | `luaJIT.dll` (2.1) | 修改 `obj.ox/oy/oz/rx/ry/rz/sx/sy/sz/alpha` 或执行 `obj.pixelshader` / `obj.computeshader` / `obj.drawpoly` |
| **`.obj2`** | 自定义对象（作为媒体源置于时间轴） | **UTF-8 无 BOM** | `luaJIT.dll` (2.1) | `obj.load(...)` / `obj.setoption("drawtarget", ...)` / `obj.drawpoly(...)` |
| **`.tra2`** | 轨迹曲线（驱动任意滑块关键帧插值） | **UTF-8 无 BOM** | `luaJIT.dll` (2.1) | 读取 `obj.getpoint(...)` 并 **`return`** 当前帧插值数值 |
| **`.cam2`** | 摄像机控制效果 | **UTF-8 无 BOM** | `luaJIT.dll` (2.1) | 读写 `obj.getoption("camera_param")` / `obj.setoption("camera_param", cam)` |
| **`.scn2`** | 场景转场 | **UTF-8 无 BOM** | `luaJIT.dll` (2.1) | 读取 `obj.getvalue("scenechange")` (`0..1`)，融合 `object`（新画面）与 `framebuffer`（旧画面） |

- **单文件脚本**：文件名不以 `@` 开头（如 `MyEffect.anm2`），规范内部键为 `MyEffect`。
- **多节脚本包**：文件名**必须以 `@` 开头**（如 `@MyPack.anm2`），文件内用顶格 `@SubName` 分节，规范内部键为 **`SubName@MyPack`**。该键同时用于 `.aup2` 工程持久化、`.aul2` 翻译节 `[SubName@MyPack]` 以及跨脚本着色器调用 `entry@SubName@MyPack`。

### 1.2 全部头部指令速查表

所有 `--` 头部指令必须写在每个脚本（或 `@SubName` 分节）的**最顶部、可执行 Lua 代码之前**：

| 指令语法 | Lua 绑定类型与行为说明 |
|---|---|
| `--track@var:标签,min,max,def[,step[,zeroName[,opScale]]]` | 滑块数值；`step` 支持 `1` / `0.1` / `0.01` / `0.001` 等；`zeroName` 为值为 0 时的显示文本；`opScale <= 1.0` 缩放滑块操作行程 |
| `--trackgroup@v1,v2[,v3]:持久键名` | 将 2 或 3 个**已声明的** `--track@` 绑定为联动向量控件（`持久键名` 在 UI 隐藏但用于工程保存） |
| `--check@var:标签,def` | **类型陷阱**：`def` 写 `0`/`1` 时 Lua 收到 **`number` (`0`/`1`)**；写 `true`/`false` 时 Lua 收到 **`boolean` (`true`/`false`)**！切勿混用 `if var == 1` 与 `if var` |
| `--checksection@var:标签,defBool[,perSecBool]` | 支持中间点分段的布尔勾选框；在 `--hide@` 条件中分段模式激活时值为 `2` |
| `--select@var:标签[=defVal],项A=0,项B=1,...` | 下拉菜单，Lua 收到对应整数 `valN` |
| `--color@var:标签,def[,options]` | 颜色选择器，`def` 为 `0xRRGGBB`、`0xAARRGGBB`（配 `alpha`）或 `nil`；`options` 用 `\|` 分隔，支持 `undefined`、`alpha` |
| `--colorlist@var:L1[\|L2],d1[\|d2],maxNum[,options]` | 动态多色列表，Lua 收到 1 基表数组 `var[i].col`、`var[i].pos`；`options` 支持 `undefined`/`position`/`fixed`/`alpha` |
| `--file@var:标签` / `--folder@var:标签` | 文件/文件夹选择器，返回展开路径变量后的 UTF-8 路径串（支持直接拖放文件至面板） |
| `--font@var:标签,默认字体` | 字体名选择器，返回字体名字符串 |
| `--figure@var:标签,默认图形` | 图形选择器（支持内置图形与 SVG 路径），返回字符串 |
| `--text@var:标签,默认值` / `--string@var:标签,默认值` | 多行 / 单行文本框；默认值用 `"..."` 包裹时支持 `\n`/`\t`/`\"`/`\\` 转义 |
| `--value@var:标签,默认值` | 通用值框，Lua 类型由 `默认值` 推断（数字 `0` / 字符串 `"0"` / 表 `{0,0,0}`，常配合 `obj.setanchor` 保存锚点） |
| `--data@name:byteSize` | 持久化二进制块（上限 16 KB），Lua 通过 `local ptr, size = obj.data("name")` 获取供 `.mod2` 读写 |
| `--group[@var]:分组名[,defaultOpenBool]` / `--group` | 折叠参数分组开始与结束（裸 `--group` 关闭分组）；命名 `--group@var:...` 可被 `--hide@` 控制整组显隐 |
| `--separator[@var]:标题` | 可选命名的视觉分割线 |
| `--hide@targetVar[:condVar(==\|~=\|>\|<)int]` | 条件隐藏控件/分组/分割线；省略 `:cond` 则恒定隐藏（如隐藏锚点存储表）。`condVar` 支持勾选框、下拉框、文件/目录 (`0`/`1`) 以及内置 **`filter`** (`0`/`1`)、**`input`** (`0..3`)、**`output`** (`0..3`) |
| `--label:一级分类[\二级分类]` | 指定添加菜单中的子菜单路径（使用反斜杠 `\` 分层） |
| `--filter` | 声明 `.anm2` 支持作为**滤镜对象**使用（运行时 `obj.getinfo("filter") == true`） |
| `--information:描述文本` | 在「其他 → 脚本信息」中展示的版本与说明文本 |
| `--require:2003500` | 声明最低宿主版本整数（公式：`major*1000000 + minor*10000 + patch*100 + sub`） |
| `--hidemenu` | 从用户菜单隐藏该脚本（常用于公共着色器库如 `@Aul2Box_Shader.anm2`） |
| `--script:luaJIT` / `--script:lua` | 指定该脚本使用的 Lua VM（`.anm2` 等默认为 `luaJIT`） |
| `--[[pixelshader@entry: ... ]]` / `--[[computeshader@entry: ... ]]` | 嵌入 HLSL 5.0 像素/计算着色器（若 HLSL 中含 `]]` 可改用长括号 `--[=[pixelshader@entry: ... ]=]`） |
| `.tra2` 专属：`--twopoint` / `--speed:a,d` / `--timecontrol` / `--param:[标签[/check\|/select/A=0/B=1],]def` | 忽略中间点 / 加减速勾选初值 / 时间控制曲线 / 轨迹参数（可写多行，由 `obj.getpoint("param")` 按序返回） |

> **`--filter` 滤镜对象 5 条铁律**：当 `obj.getinfo("filter") == true` 时：(1) `object` 缓冲即当前帧缓冲，而 `framebuffer` 内容未定义；(2) **禁止改变最终画布尺寸**（临时改动必须在结束前恢复）；(3) **禁止残留修改 `obj.ox/oy/oz/rx/ry/rz/zoom/alpha` 等变换属性**；(4) `obj.draw()` 之后下游滤镜仍会继续执行；(5) 无参 `obj.effect()` 为空操作。

### 1.3 Aul2Box 深度使用的 AviUtl2 现代运行时特性

Aul2Box 在全套 39 份 Script2 脚本中全面采用了 AviUtl2 的现代运行时接口：

| 特性 / 接口 | 在 Aul2Box 中的应用 | 推荐实战用法 |
|---|---|---|
| **`obj.computeshader`** (`cs_5_0`) | GPU 直方图、示波器与自适应抖动统计（`@Aul2Box_Color.anm2` 与 `@Aul2Box_GFX.obj2` 内嵌 **5** 个计算着色器） | 绑定 `RWTexture2D` / `RWStructuredBuffer` UAV 并按 `(ceil(w/16), ceil(h/16), 1)` 派发线程组，彻底消除 `obj.getpixeldata` CPU 回读 |
| **`--filter`** | 滤镜对象原生支持（覆盖 9 个文件 / **55** 处声明） | 用 `if not obj.getinfo("filter") then ... end` 保护尺寸/变换路径，并配合 `--hide@var:filter==1` 自动隐藏不适用控件 |
| **`obj.getinfo("bpm_list")`** | 直接读取时间轴原生的 BPM 节拍网格（`@Aul2Box_Spectrum`、`@Aul2Box_Audio`、`@Aul2Box_Motion`、`@Aul2Box_Text`） | 获取 `{ {time=..., bpm=..., beat=...}, ... }` 变速节拍表，无需额外音频解码即可做精确踩点动画 |
| **`obj.getinfo("saving")`** | 区分最终视频导出（`true`）与交互预览（`false`），已用于 10 份脚本 | 导出期自动关闭调试 HUD，或对光线步进/过采样效果自动提高步数与画质 |
| **`obj.scene_id`** | 多场景（Root / Scene 1..N）状态隔离，已用于 10 份物理与总线脚本 | 将 `obj.scene_id` 编入缓存池/模拟句柄键（如 `(obj.scene_id or 0) * 65536 + (obj.id or obj.layer or 0)`），防止不同场景在全局池中串状态 |
| **`--group@` 与 `--hide@`** | 折叠参数组与模式联动隐藏（覆盖 29 个文件，共 **343** 处 `--group@` 与 **670** 处 `--hide@`） | 为可选高级区命名为 `--group@g_adv:高级参数,false`，用单行 `--hide@g_adv:mode~=2` 整组显隐，大幅保持检查器清爽 |

```lua
-- AviUtl2 现代运行时防护片段（多场景隔离 + 导出画质切换 + 原生 BPM 网格）
local is_filter = obj.getinfo("filter")
local is_saving = obj.getinfo("saving")
local scene_id  = obj.scene_id or 0
local state_key = (scene_id * 65536) + (obj.id or obj.layer or 0)
local steps     = is_saving and 64 or 24
local bpm_list  = obj.getinfo("bpm_list") -- 时间轴 BPM 网格列表（未设置时可能为 nil/空表）
```

---

## 2. 实战避坑指南与 Aul2Box 架构范式

### 坑 1：全局唯一效果键冲突（不同后缀 `@File` 禁止同名 `@Section`）

AviUtl2 在 `.aup2` 序列化、`.aul2` 词条查询及跨脚本着色器索引中，使用 `<SubName>@<FileStemWithoutLeading@>` 作为全局键，**不附带文件后缀**。
- **错误示例**：`@MyPack.anm2` 含 `@砕け散る`，同时 `@MyPack.scn2` 也含 `@砕け散る` → 两者规范键同为 `砕け散る@MyPack`，导致参数、翻译与着色器互相覆盖！
- **正确做法**：在不同后缀的同名 `@` 包中主动区分分节名，例如 `@ExEdit_Plus.anm2` 使用 `@砕け散る` 而 `@ExEdit_Plus.scn2` 使用 `@砕け散る(シーン)`。

### 坑 2：编码、目录深度、控件名禁 `=` 与热重载边界

1. **严格 UTF-8 无 BOM**：Script2 文件和 `.aul2` 若带 UTF-8 BOM (`EF BB BF`)，会导致首行指令 `--track@` 或 `[Language]` 失效！
2. **至多 1 级子目录**：`%AppData%\Script\` 仅扫描根目录与 **1 级子目录**（如 `Script\[Aul2Box_Pack]\@Aul2Box_Blur.anm2`）；放到 2 级子目录会被宿主静默忽略。
3. **控件名/下拉项禁用多余 `=` 字符**：`.aul2` 是标准 `Key=Value` INI 格式，且静态审计工具按 `=` 拆分；控件标签与选项名中应杜绝 `=`（可改用中文冒号或括号）。
4. **「清除缓存」不重载头文件指令**：`编辑 -> 清除缓存` 会热重载 Lua 代码与重新编译内嵌 HLSL，但**不会重新解析 `--track@`/`--check@`/`--select@`/`--hide@` 等头部声明**——修改参数定义后必须重启 AviUtl2。
5. **`obj.getpixeldata` / `obj.putpixeldata` 破坏性签名变化**：AviUtl2 默认格式是 **`"rgba"`**（非 v1 的 BGRA），且 0 参 `obj.getpixeldata()` 返回空、1 参 `obj.putpixeldata(data)` 报错；必须写完整签名 `local data, w, h = obj.getpixeldata("object", "rgba")` 与 `obj.putpixeldata("object", data, w, h, "rgba")`。

### 坑 3：AviUtl2 精简 `luaJIT.dll` 沙箱可用/禁用 API 清单

| 类别 | 状态 | 说明 |
|---|---|---|
| `os`、`debug`、**`ffi.C`** | **全局移除 / 禁用** | 宿主移除 `luaopen_os`、`luaopen_debug` 并剥离 `ffi.C`，防止脚本直接执行任意系统调用或任意 C 符号 |
| `require("ffi")`（结构体/数组/指针） | **可用** | `ffi.cdef`、`ffi.new("float[?]", n)`、`ffi.cast("uint8_t*", data)`、`ffi.copy` 均正常可用（用于零 GC `SoAVec3` 与像素操作） |
| `bit`、`jit`、`jit.opt`、`jit.util`、`table.new`、`table.clear`、`string.buffer` | **可用** | `aul2box.lua` 已通过 `B._HAS_*` 做好安全探测与回退 |
| 内联「脚本控制 (`スクリプト制御`)」 | **强沙箱** | 仅开放 `table`、`string`、`math`，不可用 `require`/`ffi`/`io` |
| `require("mod")` 路径编码 | **UTF-8 → CP932** | 宿主包装 `_G.require` 将 UTF-8 模块名转为 Shift-JIS 查找；子目录脚本查找 `Script\` 根目录的 `aul2box.lua` 时，务必使用 `obj.getinfo("script_path")` 回退加载器 |

### 坑 4：LuaJIT 零 GC 与防 Trace Abort（NYI）铁律

LuaJIT 2.1 在触发 Trace 编译后速度接近 C，但下列写法会瞬间引发 Trace Abort（回退解释器）或每帧制造数百 KB 垃圾触发 GC 卡顿：

1. **禁止在热循环中创建匿名闭包（`BC_FNEW`）或临时子表**：例如每迭代 `pts[i] = {x, y, z}` 或 `table.sort(t, function(a, b) ... end)`。应将比较函数提升到模块顶层，或使用 `B.opt.SoAVec3` / `B.opt.Pool` / `B.opt.FrameArena`。
2. **禁止热循环内做全局表查找**：循环外缓存 `local sin, cos, floor = math.sin, math.cos, math.floor` 以及 `local tp = B.pga.transform_point`。
3. **禁止在每帧使用 `pairs()`、`table.insert()`、`string.format()` 拼接循环体**：优先用数值 `for i = 1, n`、`t[i] = v`、`B.opt.table_new` + `B.opt.table_clear`、`B.opt.memo_hash(...)`。
4. **杜绝无谓的 `obj.getpixeldata` / `obj.putpixeldata`**：1080p–4K 下单次 VRAM↔RAM 同步回读耗时 **4.5–9 ms**；所有逐像素效果一律写 `--[[pixelshader@...]]` 或调用 `@Aul2Box_Shader` / `.aux2` 零拷贝管线。多 Pass GPU 滤镜用 `B.opt.PingPong` + `B.opt.shader_pack.pack4..16` 实现 0 表分配。
5. **实测 Trace 诊断**：开发阶段用 `B.opt.trace_audit.start()` / `B.opt.trace_audit.report()` 与 `B.opt.readback_audit_start()` / `B.opt.readback_audit_report()` 抓出隐藏的 NYI 中止点与回读瓶颈。

### 坑 5：防 `NaN` / `±Inf` 与 TrackBar 手动输入越界 DoS

AviUtl2 允许用户在任意滑块输入框中手动键入远超 `[min, max]` 的数值（甚至 `99999999` 或表达式产生的 `0/0`、`1/0`）：

- **绝不要用 `math.min` / `math.max` 直接夹紧**：若 `x` 为 `NaN`，`if x < lo` 与 `if x > hi` 全为 `false`，`NaN` 会直接穿透并炸毁整帧图像或让 `for i = 1, n` 死循环/内存爆炸！
- **标准否定比较写法**（或直接用 `B.clamp` / `B.safe_num`）：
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
- **硬上限防护**：所有影响画布尺寸（`<= 16384`，或特效缓冲 `<= 4096`）、粒子数、迭代次数、多边形段数、模糊半径的参数，**必须**在进入循环或创建缓冲前做显式硬上限夹紧。

### 坑 6：严格 HLSL 5.0 (`/WX /Ges /O3`) 与 FP16 预乘 Alpha 铁律

AviUtl2 宿主编译内嵌着色器时强制使用 `D3DCompile(..., Flags1 = 0x00048800)` = **`/WX`（警告即报错）+ `/Ges`（严格模式）+ `/O3`**，Profile 为 `ps_5_0` / `cs_5_0`。**哪怕一个编译器警告也会导致整个着色器加载失败！**

| 致命陷阱 | 错误写法 | 正确写法 |
|---|---|---|
| **NaN/Inf 检测触发 `X3577`** | `isnan(v) \|\| isinf(v)`（`/O3` 下部分版本触发告警/优化消除） | 使用 IEEE-754 位掩码：`(asuint(v) & 0x7F800000u) == 0x7F800000u` |
| **有符号整数除法触发 `X3556` / `X3571`** | `int q = idx / 4;` 或 `pow(x, p)` 中 `x` 可能为负 | 整数除模一律用 **`uint`**；`pow(max(x, 1e-6), p)` 防负底数 |
| **`normalize(0)` / `atan2(0,0)` 产生 NaN** | `normalize(v)`、`atan2(p.y, p.x)` | `(dot(v,v) > 1e-12) ? v * rsqrt(dot(v,v)) : float2(1,0)`；`atan2` 前先判 `x*x + y*y > 1e-12` |
| **像素着色器入口签名不合法** | 自定义 `VS_OUT` 结构体或加 `SV_PrimitiveID` | 宿主 `D3DReflect` **仅接受两种签名**：`(float4 pos : SV_Position) : SV_Target` 或 `(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target` |
| **`cbuffer` 跨 16 字节对齐错位** | `float a; float3 col;`（HLSL 自动在 `a` 后塞 3 个 float 空洞，但 Lua 常量表是紧密连续 float！） | 尽量全用 `float` 标量声明，或显式凑齐每组 4 个 `float`（用 `pad0` 占位）再声明 `float4` |
| **忘记 FP16 预乘 Alpha 导致黑边/过曝** | 直接对 `src.Sample(...)` 的 `.rgb` 做对比度/Gamma/色彩空间变换 | 先**解预乘** `rgb = p.rgb / max(a, 1e-5)` → 色彩计算 → **重预乘** `return float4(rgb * a, a);` |

### 坑 7：日语基底短标签 + 4 语种 `.aul2` 差分本地化规范

Aul2Box 全部 26 个 `@Aul2Box_*` 套件采用「**精炼日语短标签基底 + 4 语种 `.aul2` 差分包**」标准，推荐第三方脚本同样采用：

1. **为什么选用 2–5 字日语短标签作基底**：AviUtl2 属性检查器的左侧标签列宽度非常紧凑，过长的中/英文原始标签会被截断省略；以精炼日语短标签（如 `@パペット`、`方式`、`種類`、`強度`、`帯幅`）作为脚本源基准，既保证日语默认用户零翻译即可自然使用，也让 `.aup2` 工程键保持稳定、简短且跨语言完全兼容。
2. **4 语种 `.aul2` 文件集**：放在 `%AppData%\Language\`，按 `<语言名>.<套件名>.aul2` 命名，统一提供 **`Default`**（日语补充与悬浮提示）、**`简体中文`**、**`English`**、**`한국어`** 4 套，**UTF-8 无 BOM**，注释一律使用 `;`（勿用 `#`），全文件只保留一个 `[Language]` 头节。
3. **`yyy::xxx` 命名空间前缀的核心差异**（极易写错！）：
   - 当脚本参数使用内部消歧前缀（如 `--track@r_rad:blur::半径,0,100,10,1`）时：
   - 在 UI 标签翻译节 **`[<CanonicalName>]`** 中，键名**只写最后一个 `::` 后面的显示部分**：`半径=模糊半径`
   - 在悬浮提示节 **`[Tips.<CanonicalName>]`** 中，键名**必须写带 `yyy::` 前缀的完整内部名**：`blur::半径=设置高斯模糊像素半径`
4. **`--label:` 菜单层级翻译位置**：必须在全局 **`[Effect]`** 节中翻译（例如 `Aul2Box\ぼかし=Aul2Box\模糊与散景`），AviUtl2 **不存在** `[Script]` 翻译节。

### 范式 8：可堆叠 `@` 多节管线设计（`B.bus.particle_pipe` 与 `B.bus.luma_cache_name`）

当特效功能丰富时，与其把 60 个参数塞进单个臃肿脚本，不如效仿 `@Aul2Box_Particle.anm2`（`rikky` 风格可堆叠粒子管线）与 `@Aul2Box_Mask.anm2`（零拷贝 GPU 亮度图总线），将脚本拆分为**短小、可自由组合的 `@Section` 管线**：

#### A. 同对象可堆叠修饰器链（`B.bus.particle_pipe`）

发射节创建/重置管线（支持勾选 `defer` 延迟绘制）→ 任意下游修饰节原地改写 `pipe.particles` → 终点渲染节一次批绘制（底层由 `B.bus.particle_pipe` 使用 `table.clear` 零 GC 复用并限制最多 256 槽位防泄漏）：

```lua
-- 发射节：reset=true 原地清空复用，不制造 GC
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
        -- 未勾选“待機合成”时立即单独绘制
        pipe.rendered = true
    end
end

-- 修饰节（例如 @風と乱流）：只读改同一 pid 的 pipe.particles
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

#### B. 跨图层零拷贝 GPU 缓存交接（`B.bus.luma_cache_name`）

生产者图层用 `obj.copybuffer` 将纹理留在显存槽 `cache:aul2_luma_1..16` 并通过 `B.bus.set_luma` 记录元数据；消费者图层直接把该缓存名作为 `t1` 传入 `obj.pixelshader`，全程 **0 次 CPU 像素回读**：

```lua
-- 生产者（如 @輝度マップ保存）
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

-- 消费者（如 @ハーフトーン抜）
local function sample_luma_slot(B, slot, shader_name, consts)
    local meta = B.bus.get_luma(slot)
    if meta and meta.valid then
        local cache_key = B.bus.luma_cache_name(slot)
        obj.pixelshader(shader_name, "object", { "object", cache_key }, consts, "copy", "clamp")
    end
end
```

---

## 3. 6 个可直接运行的完整实战模板

> 以下 6 个模板均可直接保存为对应文件名并放入 `C:\ProgramData\aviutl2\Script\`（或便携版 `data\Script\`），全部实测通过真实 `luaJIT.dll` 语法编译（由 `$env:AVIUTL2_DIR` 定位）与 Windows SDK `fxc.exe /WX /Ges /O3` 严格校验（**0 错误、0 警告**）。

### 模板 1：最小自适应 UI 动画滤镜（`Demo_AdaptiveGrade.anm2`）

演示 `--filter` 滤镜对象兼容、`--hide@` 条件联动界面、否定比较 NaN 安全夹紧，以及 FP16 预乘 Alpha 解乘/重乘像素着色器。

```lua
--information:Demo_AdaptiveGrade v1.0 — 自适应 UI 与 NaN 安全动画滤镜模板
--label:Aul2Box_Demo\基础模板
--filter
--select@mode:处理模式=0,亮度与对比度=0,局部暗角=1
--track@gain:曝光增益,0,400,100,0.5
--track@contrast:对比度,20,300,100,1
--track@vig_str:暗角强度,0,100,40,1
--track@vig_rad:暗角半径,10,150,75,1
--check@clamp_hdr:钳位至SDR范围,false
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

### 模板 2：调用 `aul2box` + `@Aul2Box_Shader` 的多 Pass GPU 滤镜（`Demo_MultiPassGlow.anm2`）

演示零分配串联 `B.jimenez_bloom`、`B.opt.PingPong`、`B.opt.shader_pack.pack4/pack12` 与 `@Aul2Box_Shader.anm2` 跨脚本着色器调用（全链路 0 次 CPU 像素回读）。

```lua
--information:Demo_MultiPassGlow v1.0 — B.opt.PingPong 零分配多 Pass GPU 滤镜模板
--label:Aul2Box_Demo\GPU管线
--filter
--track@bloom_int:辉光强度,0,300,85,1
--track@bloom_th:辉光阈值,0,400,80,1
--track@cas_str:CAS锐化,0,100,35,1
--track@ev:曝光EV,-4,4,0,0.05
--select@tm_mode:色调映射=0,AgX标准=0,Khronos PBR Neutral=1,ACES Filmic=2,关闭=4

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

-- 模块级复用 PingPong 实例与预分配常量打包表，避免每帧产生 GC
local pp = B.opt.PingPong("cache:demo_pp0", "cache:demo_pp1")
local sp = B.opt.shader_pack

-- Pass 1: Jimenez 13-Tap 抗闪烁辉光（写入 object）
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

-- Pass 2: AMD FidelityFX CAS 对比度自适应锐化（复用 pack4 零分配）
if c_str > 1e-4 then
    pp:pixelshader(
        "cas_sharpen@FrontierVFX@Aul2Box_Shader",
        sp.pack4(w, h, c_str, 1.0),
        "copy", "clamp"
    )
end

-- Pass 3: AgX / PBR Neutral / ACES 色调映射并直接写回 "object"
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

### 模板 3：自定义内联严格 HLSL 5.0 着色器（`Demo_StrictHLSL_ChromaVignette.anm2`）

完整示范 `fxc.exe /WX /Ges /O3` 零警告范式：IEEE-754 位掩码防 NaN/Inf、`safe_dir`/`safe_atan2`、`uint` 除法、FP16 预乘 Alpha 色散与 `cbuffer` 4-float 对齐。

```lua
--information:Demo_StrictHLSL_ChromaVignette v1.0 — 严格 HLSL 5.0 (/WX /Ges /O3) 与 FP16 预乘 Alpha 模板
--label:Aul2Box_Demo\HLSL着色器
--filter
--track@ca_px:径向色散(px),0,40,6,0.1
--track@swirl_deg:边缘微旋(度),-45,45,0,0.5
--track@rings:定量量化级数,0,32,0,1
--color@tint:边缘色调,0x38bdf8

--[[pixelshader@ps_strict_fx:
Texture2D src : register(t0);
SamplerState smp : register(s0);

// 严格按 4-float (16 字节) 对齐打包，杜绝隐式 padding 错位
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
    // IEEE-754 位掩码检测 NaN/Inf，避免 /WX 下 isnan()/isinf() 触发 X3577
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

    // 径向 3 通道色散采样（在预乘空间分别采样，避免黑边渗色）
    float2 dir = safe_dir(p) * (caPx * r) * invRes;
    float4 cR = sanitize_premul(src.Sample(smp, uvRot + dir));
    float4 cG = sanitize_premul(src.Sample(smp, uvRot));
    float4 cB = sanitize_premul(src.Sample(smp, uvRot - dir));

    float a = saturate((cR.a + cG.a + cB.a) * (1.0 / 3.0));
    if (a <= 1e-5) {
        return float4(0.0, 0.0, 0.0, 0.0);
    }

    // 解预乘 (Un-premultiply) -> 色彩空间运算 -> 重预乘 (Re-premultiply)
    float3 rgb = float3(
        (cR.a > 1e-5) ? (cR.r / cR.a) : 0.0,
        (cG.a > 1e-5) ? (cG.g / cG.a) : 0.0,
        (cB.a > 1e-5) ? (cB.b / cB.a) : 0.0
    );

    // 演示无符号整数除法（使用 uint 避免有符号除法警告 X3556）
    uint steps = uint(max(rings, 0.0));
    if (steps >= 2u) {
        uint denom = steps - 1u;
        float fDenom = float(denom);
        float3 q = floor(saturate(rgb) * fDenom + 0.5) / fDenom;
        rgb = q;
    }

    // 边缘色调微染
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

### 模板 4：基于 `B.pga` + `B.bishop_frame` 的 3D 无扭转丝带物件（`Demo_PGABishopRibbon.obj2`）

结合 Wang 双反射闭合 Bishop 无扭转标架、3D 射影几何代数 `B.pga.sclerp` 螺旋刚体姿态、Oklab 色彩插值与 `B.opt.poly_batch` 零 GC 批量提交，在 `perfopt_cli.py` 静态审计中达到 **0 条告警**。

```lua
--information:Demo_PGABishopRibbon v1.0 — 基于 B.pga + B.bishop_frame 的 3D 无扭转丝带自定义物件模板
--label:Aul2Box_Demo\3D几何
--track@radius:环面半径,40,600,220,1
--track@ribbon_w:丝带宽度,4,120,28,0.5
--track@segs:分段数,16,256,96,1
--track@twist_turns:PGA螺旋扭转,-4,4,1,0.1
--track@rot_speed:自转速度(度/秒),-360,360,45,1
--color@col_a:起始颜色,0x38bdf8
--color@col_b:结束颜色,0xf472b6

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

-- 1. 构造 3D 闭合三叶结中心线采样点
local pts = B.opt.table_new(N, 0)
for i = 1, N do
    local u = ((i - 1) / N) * two_pi
    local px = (sin(u) + 2.0 * sin(2.0 * u)) * (R * 0.38)
    local py = (cos(u) - 2.0 * cos(2.0 * u)) * (R * 0.38)
    local pz = -sin(3.0 * u) * (R * 0.35)
    pts[i] = { px, py, pz }
end

-- 2. 用 Wang 双反射 Bishop RMF 计算闭合无扭转标架（含 holonomy 扭转闭合补偿）
--    每个 frames[i] 包含单位正交基 { t = {tx,ty,tz}, r = {rx,ry,rz}, s = {sx,sy,sz} }
local frames = B.bishop_frame(pts, true, { 0.0, 1.0, 0.0 })

-- 3. 用 3D PGA Motor 做全局刚体螺旋姿态变换
local m_start = B.pga.from_trs(0, 0, 0, 15, t_sec * spd, 0)
local m_end   = B.pga.from_trs(0, 0, 0, 35, t_sec * spd + 120, 20)
local m_pose  = B.pga.sclerp(m_start, m_end, 0.5 + 0.5 * sin(t_sec * 0.8))

-- 4. 在 Oklab 感知均匀空间插值丝带色彩，并用 B.opt.poly_batch 零 GC 批量提交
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

### 模板 5：基于 `B.spring` 的 AE 物理弹簧轨迹脚本（`Demo_AESpring.tra2`）

利用 `B.spring.unit_step`（精确 2×2 矩阵指数解析解）与 `B.spring.ae_influence_to_bezier`，实现时间轴任意跳转 100% 确定、无数值发散的弹性与 AE 速度曲线轨迹。

```lua
--information:Demo_AESpring v1.0 — 基于 B.spring 的 AE 矩阵指数物理弹簧轨迹模板
--label:Aul2Box_Demo\轨迹曲线
--speed:0,0
--param:曲线模式/select/二阶弹簧物理(矩阵指数)=0/AE速度影响度贝塞尔=1,0
--param:自然频率f(Hz)／Out影响度(%),2.5
--param:阻尼比zeta／In影响度(%),0.45
--param:前瞻响应r／首尾平滑(0-1),0.0
--param:全区间通算(忽略中间点)/check,0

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
        -- 无条件稳定的解析 2x2 矩阵指数响应，任意拖拽时间轴确定性零漂移
        local freq = snum(p1, 0.1, 20.0, 2.5)
        local zeta = snum(p2, 0.05, 4.0, 0.45)
        local resp = snum(p3, -2.0, 4.0, 0.0)
        u = B.spring.unit_step(frac, freq, zeta, resp, true)
    else
        -- After Effects Keyframe Velocity (Influence / Speed) 转三次贝塞尔
        local out_inf = snum(p1, 1.0, 100.0, 65.0)
        local in_inf  = snum(p2, 1.0, 100.0, 65.0)
        local x1, y1, x2, y2 = B.spring.ae_influence_to_bezier(in_inf, 0.0, out_inf, 0.0, 1.0, 1.0)
        u = B.spring.bezier_eval_vel(frac, x1, y1, x2, y2)
    end
end

return v0 + (v1 - v0) * u
```

---

### 模板 6：调用 `B.mpm`（2D MLS-MPM）的连续介质物理物件（`Demo_MLS_MPM.obj2`）

演示四材质连续体物理仿真（液体/果冻/积雪/流沙）、按 `obj.effect_id` 隔离实例缓存并在参数变更时安全 `B.mpm.destroy` 防止原生句柄泄漏。

> **性能提示**：本模板调用 CPU AVX2 核 (`aul2box_core.mod2`)，支持精细的图像像素采样与任意小分辨率渲染；若需在 1080p/4K 下实现 65,536 粒子 600+ FPS 零回读实时运算，可直接通过 `obj.module("ParticleFX").prepare_mpm_2d(...)` + `obj.effect("ParticleFX::Dispatch", "token", tok)` 走全 GPU Compute 管线。

```lua
--information:Demo_MLS_MPM v1.0 — 调用 B.mpm (2D MLS-MPM 四材质连续体) 的物理物件模板
--label:Aul2Box_Demo\物理仿真
--track@canvas_w:画布宽度,128,1920,640,16
--track@canvas_h:画布高度,128,1080,360,16
--select@mat_id:连续体材质=1,液体(Liquid)=0,果冻(Jelly)=1,积雪(Snow)=2,流沙(Sand)=3
--track@grid_res:网格分辨率,32,192,96,8
--track@max_p:最大粒子数,500,32000,4000,500
--track@grav_y:重力Y,-30,30,9.8,0.2
--track@young:杨氏模量,100,200000,14000,200
--track@draw_rad:渲染粒子半径,1,10,3.0,0.2
--color@col_left:左块颜色,0x38bdf8
--color@col_right:右块颜色,0xf472b6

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
    obj.setfont("MS UI Gothic", 28, 0, 0xffffff)
    obj.load("text", "需要 Script\\aul2box_core.mod2 支持 2D MLS-MPM")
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

-- 按 effect_id 缓存仿真句柄，并在参数变更时显式 destroy 旧句柄防泄漏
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

    -- 使用原生 core.mpm_add_rect 传入精确 0..255 RGB 字节色（也可使用 B.mpm.add_image）
    local core = B.core()
    local r1, g1, b1 = B.rgb_from_int(col_left or 0x38bdf8)
    local r2, g2, b2 = B.rgb_from_int(col_right or 0xf472b6)
    local spacing = 0.012
    core.mpm_add_rect(h, 0.16, 0.22, 0.42, 0.52, mat, r1, g1, b1,  1.6, -0.3, spacing)
    core.mpm_add_rect(h, 0.58, 0.22, 0.84, 0.52, mat, r2, g2, b2, -1.6, -0.3, spacing)

    ent = { h = h, sig = sig }
    _G._DEMO_MPM_POOL[key] = ent
end

-- 确定性步进至当前帧（内部带周期快照，支持时间轴任意前后拖拽）
B.mpm.step(ent.h, frm, 8, 0.0, gy, E_y, 0.22, 0.025, 0.0075, 35.0)

-- 创建输出画布并光栅化渲染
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

## 4. 脚本自检、着色器验证与自动优化工作流

每次编写或修改 Script2 脚本后，推荐在仓库根目录的 Windows PowerShell 中按以下 5 步可移植离线流水线自检后再启动 AviUtl2（如 AviUtl2 不在默认路径，只需设置 `$env:AVIUTL2_DIR`）：

### 第 1 步：一键全量校验与同步审计（`Tools/verify_all.py` & `Tools/au2_sync_check.py`）

```powershell
# 全量校验：Script2 头部指令、UTF-8/LF 规范、Windows SDK fxc.exe /WX /Ges /O3 实编全部 288 个脚本着色器、
# 真实 luaJIT.dll 语法检查、.aul2 语言包审计与二进制加固检查
python Tools/verify_all.py

# 校验脚本/插件清单计数、.aul2 多语言词条同步与文档引用一致性
python Tools/au2_sync_check.py
```

### 第 2 步：`Tools/perfopt_cli.py` 性能、HLSL 与二进制加固深度审计

```powershell
# 对整个脚本目录进行 LuaJIT GC/NYI、NaN 安全、BOM、回读热点与 HLSL 并发审计
python Tools/perfopt_cli.py audit-scripts "Script" --jobs 8

# 审计全部 10 个 x64 原生二进制的 PE 加固、/MT 静态库、AVX2 隔离与 DXBC 数量
python Tools/perfopt_cli.py audit-binaries "Plugin"

# 预览并应用安全的自动化修复（默认 --dry-run 不改写文件；输出严格 UTF-8 无 BOM）
python Tools/perfopt_cli.py fix --dry-run "MyPack"
python Tools/perfopt_cli.py fix --apply "MyPack"

# 生成包含综合健康分与热点清单的 Markdown 体检报告
python Tools/perfopt_cli.py report "MyPack" -o mypack_audit.md
```

### 第 3 步：真实 `luaJIT.dll` 语法校验（通过 `$env:AVIUTL2_DIR` 零硬编码定位）

使用 AviUtl2 自带的 `luaJIT.dll` 可以 100% 提前捕获 LuaJIT 2.1 词法/语法限制（如超过 200 个局部变量、`goto` 跳转作用域冲突等）：

```powershell
$env:AVIUTL2_DIR = "C:\Program Files\AviUtl2"  # 按本机 AviUtl2 安装目录（含 luaJIT.dll）修改
python -c "import ctypes, os, sys; dll=os.path.join(os.environ['AVIUTL2_DIR'],'luaJIT.dll'); lj=ctypes.CDLL(dll); lj.luaL_newstate.restype=ctypes.c_void_p; lj.luaL_loadbuffer.argtypes=[ctypes.c_void_p,ctypes.c_char_p,ctypes.c_size_t,ctypes.c_char_p]; lj.luaL_loadbuffer.restype=ctypes.c_int; L=lj.luaL_newstate(); raw=open(sys.argv[1],'rb').read(); rc=lj.luaL_loadbuffer(L,raw,len(raw),b'@check'); print('PASS' if rc==0 else f'FAIL rc={rc}'); sys.exit(rc)" "MyPack/Demo_PGABishopRibbon.obj2"
```

### 第 4 步：统一 CMake + Ninja 一键原生构建（`Tools/build_all.ps1`）

零本机硬编码路径——通过 `vswhere.exe` 自动发现 Visual Studio 2022/2026、Windows SDK `fxc.exe`、CMake 与 Ninja，一键并行编译全部 **10** 个原生 x64 二进制并执行 CTest：

```powershell
# 全量并行 Release 构建（自动同步 aul2box_core.mod2 与 9 个 .aux2 插件）
.\Tools\build_all.ps1

# 构建并运行全部原生 CTest 单元测试套件
.\Tools\build_all.ps1 -RunTests

# 增量单独重建指定插件目标
.\Tools\build_all.ps1 -Target CompKit
```

### 第 5 步：VS Code LuaLS 智能补全配置（`Tools/LuaLS/`）

Aul2Box 在 `Tools/LuaLS/` 内置了完整的 Lua Language Server（`LuaLS` / `sumneko.lua`）类型标注定义，覆盖 AviUtl2 原生 `obj.*` 接口、`aul2box.lua` 全部 **25** 个模块分区（`B.*`）、`aul2box_core.mod2` 全部 **211** 个原生函数以及全部 **9** 个 `.aux2` 插件脚本模块。

在脚本工程根目录创建 `.luarc.json`（或在 VS Code 中直接打开 Aul2Box 仓库根目录）即可开启悬停文档与参数提示：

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

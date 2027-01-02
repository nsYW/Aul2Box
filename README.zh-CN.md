[English](README.md) | [简体中文](README.zh-CN.md) | [日本語](README.ja.md) | [한국어](README.ko.md) | [GitHub 仓库](https://github.com/nsYW/Aul2Box) | [发行版下载](https://github.com/nsYW/Aul2Box/releases) | [问题反馈](https://github.com/nsYW/Aul2Box/issues)

# Aul2Box｜AviUtl2 视觉创作工具箱 — 3D、粒子、动画、GPU 特效与开发者 SDK

[![Platform](https://img.shields.io/badge/Platform-Windows%20x64-0078D6?style=flat-square)](https://github.com/nsYW/Aul2Box)
[![AviUtl2](https://img.shields.io/badge/AviUtl2-v2.00%20beta35%2B-6C5CE7?style=flat-square)](https://github.com/nsYW/Aul2Box/releases)
[![Native](https://img.shields.io/badge/C%2B%2B20%20%7C%20AVX2%20%7C%20D3D11%20FP16-340%20%E5%AF%BC%E5%87%BA%20%2F%20616%20GPU%20%E7%9D%80%E8%89%B2%E5%99%A8-00B894?style=flat-square)](Docs/zh-CN/API_REFERENCE.md)
[![License: MIT](https://img.shields.io/badge/License-MIT-FDCB6E?style=flat-square)](LICENSE)

Aul2Box 为 AviUtl ExEdit2（AviUtl2）提供 **11 个原生二进制模块**（含 `QuickFX.aux2` 在内的 10 个 `.aux2` 插件 + `aul2box_core.mod2`）和 **157 个可选脚本项目**，覆盖合成、调色、文字动画、3D 渲染、粒子模拟和音频分析。

[预设与案例索引](Examples/Gallery.html) · 18 个可编辑工程和 255 个 QuickFX 预设。按 ABX 编号搜索。08 和 13 含快速闪烁。

**Aul2Box** 收纳移植和重制效果。九个插件的主面板和原生滤镜在对应菜单的 **GfxCore** 下。编译内嵌着色器需要 Python 3.9+ 和 Windows SDK 的 fxc。

**GfxCore 自动输出**

在 AviUtl2 2.1.18 及以上版本，支持的套件视频效果或 Script2 像素着色器位于标准描画前的最后一步时，可直接合成 FP16 图像。无需点击接管菜单或添加输出滤镜。图层 1 完全空闲、可见且未锁定时，Mesh3D 会为下方启用组控制和标准描画的媒体自动添加一个共享组控制。它会修改工程，保存后保留。撤销或删除后，本次打开期间不会自动补回。复杂剪贴和不支持的混合仍由 AviUtl2 绘制。

共享组可在 47 种内置图像效果和 16 种内置动画之后合成图形、图片、视频、文本、场景和音频波形，也能为简单的二维上层剪贴写入 8 位透明度遮罩。内置效果和 Lua 运行库仍由 AviUtl2 执行。

图层 1 已占用时，另有 9 个 Aul2Box 效果和物件能在视频处理链末尾把单张成图直接交给 GfxCore。后面还有视频效果时，AviUtl2 会继续处理。

运行环境 · AviUtl2 x64 beta35+ (`RequiredVersion() == 2003500`) · LuaJIT 2.1 · Direct3D 11 FP16 HDR

[宿主逐帧验证](Docs/zh-CN/HOST_VALIDATION.md) · [深度验证与性能数据](Docs/zh-CN/DEEP_VALIDATION.md)

---

## 精选效果动图

| [03 · 万象粒子](Examples/03_3D_Particles_Voxel_Audio.aup2) | [17 · 动力学实验室](Examples/17_Dynamics_Lab.aup2) | [18 · 三维摄影棚](Examples/18_3D_Studio.aup2) |
| --- | --- | --- |
| ![万象粒子](Examples/Previews/facets.gif) | ![动力学实验室](Examples/Previews/orbit.gif) | ![三维摄影棚](Examples/Previews/film.gif) |

动图按示例参数单独渲染，点击标题打开对应工程。

## 实机 GPU 渲染画廊

以下全部画面均由 Aul2Box 原生 D3D11 FP16 与 HLSL 5.0 管线在 GPU 上实时渲染输出：

| 2D 解析 SDF、CSG 与 Mixbox 光谱颜料混色 | HDR 2D Radiance Cascades GI 与 ACES 2.0 电影后期 |
| :---: | :---: |
| ![2D SDF、CSG 与 Mixbox 展示](Docs/assets/showcase_2d_sdf_jigsaw.png) | ![HDR 电影级 GI 与 ACES 调色展示](Docs/assets/showcase_hdr_cinema_gi.png) |
| **硬件 4×MSAA 3D PBR + 百万基数排序 GPU 粒子** | **4 路 LDS GPU 视频示波器与实时音频 MIR / LUFS** |
| ![3D PBR 与 GPU 粒子展示](Docs/assets/showcase_3d_pbr_particles.png) | ![GPU 示波器与音频 MIR 展示](Docs/assets/showcase_scopes_audio.png) |

---

## 核心架构

1. **`Script/aul2box.lua`（`local B = require("aul2box")`）** — LuaJIT 2.1 核心库提供 **24 个常用函数（`B.common`）和 48 组接口（`B.api`）**，涵盖 NaN 安全数学、3D 向量/四元数/双四元数/自动微分对偶数、3D 射影几何代数 `R_{3,0,1}` 马达 (`B.pga`)、Oklab/Oklch/JzAzBz/CIEDE2000 与 AgX/PBR Neutral 色调映射、Bishop RMF (`B.bishop_frame`)、GL5 有理 NURBS (`B.nurbs`)、欧拉螺线 (`B.clothoid`)、AE 级解析弹簧 (`B.spring`)、51 个运动预设选项（00–50）、Philox/PCG32/IGN/R2/OpenSimplex2S/旋度/Worley 噪波、2D MLS-MPM (`B.mpm`)、零 GC 内存池与分析器 (`B.opt`)、跨层与创作模块（`B.bus`、`B.caps`、`B.harmony`、`B.utf8`、`B.time`、`B.poly`），以及**完整 2D 动态图形套件**：`B.vec2`、`B.mat2d`（含变换栈）、`B.mat3`、`B.aabb2`/`B.obb2`/`B.rect`、`B.bezier2`、`B.hobby_curve`、**36** 个 `B.sdf` IQ 2D 图元与 CSG/域算子、`B.mixbox` Kubelka-Munk 光谱颜料混色、`B.oklch_gamut_clip`、`B.blend2d`、`B.layout2d`（Flexbox/Grid/Anchor）、`B.geom2d_extra`（可见多边形、Truchet、Penrose、次级运动）与 `B.phys2d`。
2. **`Script/aul2box_core.mod2`** — C++20/AVX2 核心通过 `B.core()` 提供 **221** 个导出函数，无需静态链接 Lua。曲线采样、运动批处理、群集模拟、粒子飞行和发射积分在已加载 LuaJIT.dll 时使用独立状态，套件也保留 Lua 计算路径。
3. **`Script/@Aul2Box_Shader.anm2`** — 统一隐藏 HLSL 5.0 着色器库（**12** 个 `--hidemenu` 分节、**76** 个内嵌着色器，含新增 `@SDF_IQ2D`；全套件 **44** 份 Script2 文件共内嵌 **432** 个 HLSL 5.0 着色器 = **417** 个 `ps_5_0` + **15** 个 `cs_5_0`，100% 通过 `fxc.exe /WX /Ges /O3` 且具备 IEEE-754 有限值防护）。

```mermaid
flowchart LR
    subgraph ScriptCore["脚本核心"]
        Lua["aul2box.lua<br/>B.common · 24 / B.api · 48"]
        Mod["aul2box_core.mod2<br/>C++20 / AVX2 · 221"]
        Shd["@Aul2Box_Shader.anm2<br/>12 / 76 HLSL 5.0"]
    end

    subgraph UserScripts["43 份用户脚本 · 157 项"]
        Pack["[Aul2Box_Pack]<br/>30 @Aul2Box_* · 157"]
        ExP["[ExEdit_Plus]<br/>5 @ExEdit_Plus · 55"]
        CompS["8 份伴生脚本"]
    end

    subgraph NativeAux["10 .aux2 · 119 Lua / 184 DXBC"]
        Gfx["GfxCore.aux2<br/>STBN / GI / Bloom"]
        Perf["PerfOpt.aux2<br/>高速滤镜 / 性能分析 / VRAM"]
        Audio["AudioKit.aux2<br/>AVX2 DSP / LUFS / BPM"]
        Mesh["Mesh3D.aux2<br/>4xMSAA PBR / 3D Depth"]
        Smart["SmartFX.aux2<br/>AI Depth / Normal / Matte"]
        Part["ParticleFX.aux2<br/>1M / MLS-MPM / Clouds"]
        Comp["CompKit.aux2<br/>RSMB / Z-Defocus / IBK"]
        Color["ColorIO.aux2<br/>ACES 2.0 / Scopes / EXR"]
        TextV["TextVec.aux2<br/>SVG / Lottie / MTSDF"]
        Quick["QuickFX.aux2<br/>快捷面板 / 255 预设 / 控制中心"]
    end

    UserScripts --> Lua
    Lua --> Mod
    Lua --> Shd
    CompS --> NativeAux
    Gfx -->|STBN SRV| Comp
    Gfx -->|STBN SRV| Part
    Mesh -->|3D Depth SRV| Comp
    Mesh -->|3D Depth SRV| Part
    Smart -->|AI Depth & Matte SRV| Comp
    Smart -->|AI Depth SRV| Part
    Perf -.->|显存回收与计时| NativeAux
```

---

## 原生模块与零拷贝 GPU 总线 (v2.0)

**11** 个 x64 原生二进制模块（10 个 `.aux2` 插件 + `aul2box_core.mod2`）共导出 **340** 个函数（核心库 221 个，插件 119 个）。 **616** 个 GPU 着色器 = **432** HLSL + **184** DXBC.

Mesh3D 可在共享组中绘制符合条件的物件，GfxCore 处理部分脚本内置效果调用和离屏粒子批次。工程调度、其余内置效果和 Lua 虚拟机仍由 AviUtl2 管理。

`NativeSrc/PublicSDK/aul2box_bus.hpp` · Depth / Normal / Matte / Flow / STBN / 3D LUT

| 二进制文件 | 脚本模块 | 导出数 | DXBC | 功能 |
|---|---|---:|---:|---|
| `Script/aul2box_core.mod2` | `aul2box_core` | 221 | 0 (AVX2/SSE2) | 3D PBR、BVH、AVX2 粒子/流体/XPBD、2D MLS-MPM、Shewchuk 谓词、DCT-II 泊松、热测地线、Helmholtz，及 **28** 项 2D 矢量/CDT/SVG/FFT/Canny/RANSAC/修复/Seam Carve/IK/A*/ORCA/WFC 导出 |
| `Plugin/GfxCore/GfxCore.aux2` | `GfxCore_GPU` | 24 | 18 | 零拷贝 HDR 2D Radiance Cascades GI、Jimenez 13-Tap 6-Mip 辉光、MacCormack 流体、JFA+1 SDF、各向异性 Kuwahara、3D LUT；导出 `STBN` 3D 蓝噪波与 `Aul2AovMeta` |
| `Plugin/PerfOpt/PerfOpt.aux2` | `PerfOpt` | 17 | 16 | **真 D3D11 硬件 GPU 时间戳 (`Aul2GpuTimerRing`) + DXGI `Trim()` 显存回收**、Bus v2（`Aul2Box_BusRegisterPluginV2` / `PerfOpt_ReportGpuMetrics`）、6 项高速 DXBC 滤镜、1.2 KB GPU 规约、实时性能监控面板与时间轴审计 |
| `Plugin/AudioKit/AudioKit.aux2` | `AudioKit_Bridge` | 7 | 1 | **8 段参数均衡**、**O(1) 4× 真峰值前瞻限制器** + BS.1770-4 LUFS、**FFT 分区卷积混响** + Hadamard FDN、**频谱降噪**、**实时 LUFS 停靠窗与 MIR 总线**（`AudioKit_GetLiveBus` / `live_bus()`）、WSOLA 与可撤销 BPM 自动化 |
| `Plugin/Mesh3D/Mesh3D.aux2` | `Mesh3D` | 12 | 44 | 硬件 D3D11 4×MSAA PBR、**HDRI IBL**、**PCSS 变半影软阴影**、**Shadow Catcher 阴影捕手**、**XeGTAO**、**512 骨骼 / VMD 动作 / 表情形态键**、`.glb`/`.gltf`/`.obj`/`.pmd`/`.pmx`；导出 `3D Depth` + `Normal` + `Aul2AovMeta` |
| `Plugin/SmartFX/SmartFX.aux2` | `SmartFX` | 10 | 21 | **零拷贝 D3D11↔D3D12 DirectML 互操作**、**RVM** 视频抠像、**RIFE** 神经补帧、**SAM2** 提示分割、**LaMa** 擦除修复、**4K 分块超分**、Anime4K-v4、单目深度 3D 重打光、`inspect_model()`；导出 `Depth`/`Normal`/`Matte` |
| `Plugin/ParticleFX/ParticleFX.aux2` | `ParticleFX` | 7 | 38 | **百万基数排序 GPU 粒子 + 深度缓冲碰撞**、**256² RGB 像素融解 GPU 2D MLS-MPM**、Nubis 3D 体积云海、体积火/烟/丁达尔雾；消费 `Depth` 与 `STBN` |
| `Plugin/CompKit/CompKit.aux2` | `CompKit` | 14 | 34 | **McGuire 分块最大速度 RSMB**、**双向遮挡感知光流补帧**与 Datamosh、**4 点平面追踪器**、**多曲线贝塞尔 Roto**、**深度剥离 Z-Defocus**、SVGF、IBK 抠像、HDR 光学耀斑、SmartVector UV、5 级拉普拉斯融合；导出 `Flow` |
| `Plugin/ColorIO/ColorIO.aux2` | `ColorIO` | 19 | 4 | **ACES 2.0**、**`.cube` 3D LUT**（`ColorIO_GetLut3DSRV`）、**OpenEXR ZIP 压缩与多层 AOV**（`set_exr_aov_layer`/`list_exr_layers`）、10 种电影 Log IDT / 7 种 ODT、4 路 LDS GPU 视频示波器停靠窗、原生 `.exr`/`.hdr`/`.pfm` HF64 读写 |
| `Plugin/TextVec/TextVec.aux2` | `TextVec` | 9 | 8 | **SVG2 与 Lottie v2**（4×MSAA HDR + 直接拖放）、**竖排 CJK 排版**、**COLRv1** 彩色矢量字形、**LRU 字形图集**、DirectWrite 可变字体、解析 4 通道 MTSDF 文字、MG 形状图层 |
| `Plugin/QuickFX/QuickFX.aux2` | — | 0 | 0 | **统一 QuickFX 快捷检索与控制中心停靠窗**（`Ctrl+Space` 四语/拼音模糊搜索、**255** 个一键预设、插件开关与视图快捷入口） |

---

## 实机硬件基准测试（RTX 50 系列 / 1920×1080 FP16）

NVIDIA GeForce RTX 50 系列 · 32.0.16.2147 · MSVC 19.52 x64 Release · D3D11 FL 11_1 · Debug Layer ON

时间只覆盖被测效果，不含时间线回放、其他效果合成和编码。ColorIO 预热 4 次，取 32 次样本，按 P50 / P95 列出毫秒数。同步路径包含为收取前一笔结果而做的下一次提交。

| 模块与测试负载 | 分辨率 / 规模 | 实测耗时 | 计时范围 |
|---|---|---:|---|
| `PerfOpt.aux2` FidelityFX CAS (18×18 LDS HDR) | 1920×1080 FP16 | 0.089 ms | 批量同步均值 (n=10) |
| `GfxCore.aux2` Jimenez 13-Tap 6-Mip Bloom | 1920×1080 FP16 | 0.206 ms | 批量同步均值 (n=10) |
| `Mesh3D.aux2` 4×MSAA PBR + 2048² 软阴影 | 1920×1080 FP16 | 0.476 ms | 批量同步均值 (n=20) |
| `ColorIO.aux2` Scopes | 1920×1080 stride=1 | 0.0349 / 0.1607 ms | CPU 提交 |
| `ColorIO.aux2` Scopes | 1920×1080 stride=1 | 0.0695 / 0.1871 ms | GPU 时间戳 |
| `ColorIO.aux2` Scopes | 1920×1080 stride=1 | 0.2323 / 0.5885 ms | 同步回读 |
| `CompKit.aux2` Burt-Adelson 5 级拉普拉斯融合 | 1920×1080 FP16 | 0.266 ms | 批量同步均值 (n=10) |
| `ParticleFX.aux2` GPU 粒子系统（262,144 粒子） | 1920×1080 FP16 | 0.388 ms | GPU 时间戳均值 |
| `CompKit.aux2` 4 级 GPU 光流 + RSMB 运动模糊 | 1920×1080 FP16 | 0.501 ms | 批量同步均值 (n=8) |
| `ParticleFX.aux2` GPU 粒子系统（1,048,576 / 1M 粒子） | 1920×1080 FP16 | 0.865 ms | GPU 时间戳均值 |
| `ParticleFX.aux2` GPU 2D MLS-MPM（65,536 Snow SVD 粒子） | 256×256 网格 / 1080p | 1.679 ms | GPU 时间戳均值 |
| `ParticleFX.aux2` 3D 体积云（48 步光线步进） | 1920×1080 FP16 | 0.937 ms | GPU 时间戳均值 |

---

## Script2 脚本与语言包

**43** 份用户脚本 · **157** 个可选项 · **363** 个效果键 · UTF-8

- `Script/[Aul2Box_Pack]/` — **30** / **157** (`.anm2` 19/126 · `.obj2` 8/19 · `.scn2` 1/1 · `.cam2` 1/7 · `.tra2` 1/4) · `--select` + `--group@` + `--hide@`
- `Script/[ExEdit_Plus]/` — **5** / **55** (`.anm2` 25 · `.obj2` 15 · `.cam2` 3 · `.scn2` 10 · `.tra2` 2) · 仅旧工程使用
- 8 份原生插件伴生脚本 · `ColorIO_ACES`, `CompKit_ProFX`, `GfxCore_Render`, `Mesh3D_HardwarePBR`, `ParticleFX_GPU`, `PerfOpt_ProfilerHUD`, `SmartFX_NeuralFX`, `TextVec_Motion`
- 20 `.aul2` · 4 × 5 (`Default` 日本語 / 简体中文 / English / 한국어) · 菜单、控件、停靠窗与提示随界面语言切换，工程保留日文键名。

### 典型工作流

- **[投影与材质图层](Docs/zh-CN/PROJECTION_LAYERS.md)** 可从原生图形生成波面、点阵、球面材质和水下散射，也可给文字叠印或对 Mesh3D 世界法线重新布光。
- **万象粒子**默认持续发射当前物件贴图，隐藏原图、连线和三角面。可在「修饰器组合」勾选汇聚与引力等 12 类修饰器。旧工程的外接修饰器和粒子输出仍可使用。
- **[生命周期](Docs/zh-CN/PARTICLE_ANIMATION.md)** 可直接选火花减速、烟雾扩散、瞬间爆发或自转反向。把「万象粒子 · 生命周期与作用力」放在本体前，还能按出生、中段、消失设置大小、不透明度、速度与自转。
- **[组件联动示例](Examples/Rigs/README.md)** · Compound Paths / Contact Cascade / Spatial Relay
- **空间效应场** 可将八种场发布到同一槽位。移动一个长方体，让笔画依次入场、克隆物件依次展开、粒子随位置改变轨迹。
- **零拷贝 GPU 亮度图 → 统一网点镂空与多边形遮罩引擎（`@Aul2Box_Mask.anm2`）**：`@輝度マップ保存` 将任意图层亮度/Alpha/RGB 存入 `cache:aul2_luma_1..16`（0 次 CPU 回读），供下游统一 `@ハーフトーン抜`（8 形状 `fwidth` 抗锯齿网点镂空 / 5 形状亮度图驱动多角马赛克遮罩 / 3–16 顶点多边形局部特效）与 `@図形マスク` 直接在显存采样；另含 `@高度合成`（48 种 HDR 混合 + BFS 透明油漆桶 + 市松棋盘透明 + 色抽出）、`@特殊クリップ`（含边界噪波虚化）、`@筆跡マスク`、`@背景差分抜` 与 `@滑らか縁取`。
- **统一 HDR 全局光照、光学耀斑/重打光、电影调色、镜头散景/动感模糊与跨层总线引擎**：`@2D間接光`（全套 GfxCore Radiance Cascades GI + JFA SDF + 2.5D GTAO）、`@光学フレア`（光学镜头耀斑 / 宽银幕光条 / 2.5D PBR 法线重打光与虹彩 / 辉光重打光 / 棱镜光环）、`@シネマ調色`（AgX / GfxCore 电影后期 / 经典 RGB 色调 / 单色双色调 / 各向异性 Kuwahara 与颗粒）、`@レンズボケ`（薄透镜散景 / 3D 摄像机深度景深 / 移轴 / 深度图散景 / 自定义图像核散景）、`@動感ブラー`（方向 / 放射 / 旋转 / 轨迹自动速度模糊 / 单侧模糊）、`@画素3D展開`（6 面光照体素 / 3D 碎片散落 / 复古 2.5D 立体 / 多层深度挤出）、共享 3D 光源总线（`@3D光源` → `@3D材質光`）与扩展跨层协同总线（`@レイヤ連動駆動`、`@座標レイアウト槽`、`@バス追従配置`、`@共有バッファ` 60 帧环缓与复制链接、`@中点無視設定` → `@中点無視`）。
- **统一随机触发滤镜、网点漫画、流体/XPBD/十万粒子/SDF/MIR、逐字 TA 与程序化 UI 生成**：`@ランダムフィルタ`（双阈值+间隔统一引擎，7 套预设覆盖随机光栅 / 随机色移 / Twitch 抽动 / 防黑边随机条带 / 随机明灭缩放 / 自定义阈值 / 随机单色化）、`@質感トゥーン`（漫画网点赛璐璐 / CMYK 四版印刷网点 / 单色网点 / 文字网点 / 透明判定图形排列）、7 节统一文字特效套件（`@Aul2Box_Text.anm2`：`@TA定番演出`、`@TA空間場`、`@切抜枠文字`、`@文字統合`）+ 日语打字/当て字转换（`@打鍵変換`）与单字自在排版（`@自在文字配置`）、`@光学波紋`（含湍流扭曲与几何漩涡）与 `@流体反応`（2D MacCormack 流体与 Gray-Scott）、`@2D剛体`（2D 刚体 + XPBD Voronoi 破碎/布料/软体）、`@10万粒子`（十万 AVX2 SoA + 涡流/群聚/SPH + SDF 碰撞 + RMF 光带）、`@3Dモデル` 与 `@基本3D立体`（DQ 扭转环 + PBR + SDF 光线步进 CSG + 二十六面体/立方体网格）、`@棒スペクトル` 与 `@3D立体波形`（84 音阶 CQT / 12 音色度图 / 3D 波浪网格 / 球面音频粒子）、可视化多段贝塞尔曲线编辑器（`@ベジェ軌道` → `@ベジェ速度`）、单脚本木偶钉（`@パペット` 含单钉刚性/深度/总线绑钉）、跨层取色总线（`@色取得`）以及 19 节程序化图形/UI/时间轴/精灵字体套件（`@Aul2Box_GFX.obj2`）。
- **2D MLS-MPM** · 液体、果冻、雪泥和流沙 · `@連続体MPM` / `@粒子化崩解` / `B.mpm` / `ParticleFX.aux2`

---

## 安装方法

从 [GitHub Releases](https://github.com/nsYW/Aul2Box/releases) 下载发行包，**无需解压，直接将 `Aul2Box_v1.0.1.au2pkg.zip` 拖入 AviUtl2 主窗口**，按提示确认并重启即可完成全量安装。

| 发行包名称 | 包含内容 | 使用方式 |
|---|---|---|
| **`Aul2Box_v1.0.1.au2pkg.zip`**（**主安装包**） | 全部 11 个原生二进制模块（10 个 `.aux2` 插件 + `aul2box_core.mod2`）+ 全部脚本与 19 个 `aul2_lib` 模块（`aul2box.lua` / `aul2_sdk.lua` / `@Aul2Box_Shader.anm2` / 30 `[Aul2Box_Pack]` / 5 `[ExEdit_Plus]` / 8 份伴生脚本）+ 全部 20 份四语 `.aul2` 语言包 + 全部 255 个 QuickFX 预设 + `perfopt_cli.py` + 用户手册 | 直接拖入 AviUtl2 主窗口一键安装全部组件 |
| **`Aul2Box_Examples_v1.0.1.zip`**（**可选示例包**） | 25 个可编辑 `.aup2` 示例工程（`Examples/` + `Examples/Rigs/`）、`Gallery.html` 预设与案例索引、预览动图、SDK 示例与 `README*.md` | 解压到任意目录即可自由打开 `.aup2` 工程，不污染 `C:\ProgramData\aviutl2\` |

> 如需自行源码构建精简包，可使用 `python Tools/package_au2pkg.py --tier perfopt` 单独生成 `Aul2Box_PerfOpt_v1.0.1.au2pkg.zip`。

### AviUtl2 数据目录

若 `aviutl2.exe` 旁有 `data\` 文件夹，使用该便携版目录。否则使用 `C:\ProgramData\aviutl2\`。请保留 `Plugin` 和 `Script` 下的一级子目录结构。

---

## 运行时隔离与安全加固

- 通过官方 `aviutl2_sdk` 的 C ABI 调用宿主，避免二进制 Hook、内存补丁和固定地址依赖。
- 8 个 GPU 插件使用 `D3D11StateGuard` 恢复绘制状态。导出时 PerfOpt 抑制后台监测。
- `/MT /GS /sdl /guard:cf /CETCOMPAT` · ASLR / DEP · CPUID / AVX2 · 畸形输入测试 252/252 通过

---

## 示例工程、LuaLS、构建与验证

```text
Aul2Box/
├── Examples/      *.aup2
├── Plugin/        *.aux2
├── Script/        aul2box.lua · aul2box_core.mod2 · @Aul2Box_Shader.anm2
├── Language/      *.aul2
├── Tools/         LuaLS/ · build_all.ps1 · verify_all.py · package_au2pkg.py
├── NativeSrc/     PublicSDK/ · Samples/
└── Docs/          zh-CN/ · en/ · ja/ · ko/
```

- **开箱即用示例工程（`Examples/`）**：直接用 AviUtl2 打开 [`Examples/01_2D_MotionGraphics_Showcase.aup2`](Examples/01_2D_MotionGraphics_Showcase.aup2)、[`Examples/02_HDR_Cinema_Color_Lighting.aup2`](Examples/02_HDR_Cinema_Color_Lighting.aup2) 与 [`Examples/03_3D_Particles_Voxel_Audio.aup2`](Examples/03_3D_Particles_Voxel_Audio.aup2)（详见 [`Examples/README.md`](Examples/README.md)）。
- **零锁定第三方脚本 SDK（`Script/aul2_sdk.lua`）**：只需 `local ok, aul2 = pcall(require, "aul2_sdk"); local obj = ok and aul2.wrap(obj) or obj`（可选 `{ accelerate = true }`），即可非侵入式为原生 `obj.*` 注入高速滤镜、零 GC 批处理、3D 相机/光源、音频、同帧槽位与 `aul2.math`/`aul2.engine`，无 Aul2Box 时自动降级（详见[开发接口参考](Docs/zh-CN/API_REFERENCE.md)）。
- **VS Code LuaLS 智能补全（`Tools/LuaLS/`）**：仓库根目录已预置 `.luarc.json`（指向 `Tools/LuaLS/aviutl2.meta.lua` 与 `Tools/LuaLS/aul2box.meta.lua`），用 VS Code 打开即可获得 `obj.*`、`B.*`、`aul2box_core` 与全部 9 个 `.aux2` 模块的悬停提示与类型校验。

```powershell
.\Tools\build_all.ps1 -RunTests
python Tools/verify_all.py --warp --require-luajit
python Tools/test_compat.py
python Tools/au2_sync_check.py
python Tools/perfopt_cli.py audit-scripts "Script"
python Tools/perfopt_cli.py audit-binaries "Plugin"
```

---

## 文档导航

- [用户手册](Docs/zh-CN/USER_MANUAL.md)
- [开发接口参考](Docs/zh-CN/API_REFERENCE.md)
- [脚本编写与性能优化指南](Docs/zh-CN/SCRIPT_AUTHORING_GUIDE.md)
- [MIT License](LICENSE)

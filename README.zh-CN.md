[English](README.md) | [简体中文](README.zh-CN.md) | [日本語](README.ja.md) | [한국어](README.ko.md) | [GitHub 仓库](https://github.com/nsYW/Aul2Box) | [发行版下载](https://github.com/nsYW/Aul2Box/releases) | [问题反馈](https://github.com/nsYW/Aul2Box/issues)

# Aul2Box — AviUtl ExEdit2 (AviUtl2) 统一原生插件、GPU 着色器与 Script2 全量工具箱

[![Platform](https://img.shields.io/badge/Platform-Windows%20x64-0078D6?style=flat-square)](https://github.com/nsYW/Aul2Box)
[![AviUtl2](https://img.shields.io/badge/AviUtl2-v2.00%20beta35%2B-6C5CE7?style=flat-square)](https://github.com/nsYW/Aul2Box/releases)
[![Native](https://img.shields.io/badge/C%2B%2B20%20%7C%20AVX2%20%7C%20D3D11%20FP16-289%20%E5%AF%BC%E5%87%BA%20%2F%20462%20GPU%20%E7%9D%80%E8%89%B2%E5%99%A8-00B894?style=flat-square)](Docs/zh-CN/API_REFERENCE.md)
[![License: MIT](https://img.shields.io/badge/License-MIT-FDCB6E?style=flat-square)](LICENSE)

> 面向 **AviUtl ExEdit2 (AviUtl2, x64 / LuaJIT 2.1 / D3D11 FP16 线性 HDR)** 的统一重写脚本库、零拷贝 GPU 渲染引擎与 9 大原生 `.aux2` 插件套件。

全部原生二进制严格基于官方 `aviutl2_sdk` C ABI 构建（**零二进制 Hook、零内存补丁、静态 `/MT` 运行库、仅依赖 Windows 系统 DLL**，`RequiredVersion() == 2003500`），提供硬件级实时渲染、真硬件 GPU 时间戳性能分析与覆盖 AviUtl2 全部五大脚本类别的 **195 个「核心引擎 + 预设」统一 `@` 子脚本**（采用 `--select` + `--group@` + `--hide@` 动态 UI；全套件 **257** 个可选 Script2 项目 / **268** 个总效果键），天然免疫宿主每周高频更新并具备完整的运行时与 D3D11 状态隔离。

---

## 实机 GPU 渲染画廊

以下全部画面均由 Aul2Box 原生 D3D11 FP16 与 HLSL 5.0 管线在 GPU 上实时渲染输出：

| 2D 解析 SDF、CSG 与 Mixbox 光谱颜料混色 | HDR 2D Radiance Cascades GI 与 ACES 2.0 电影后期 |
| :---: | :---: |
| ![2D SDF、CSG 与 Mixbox 展示](Docs/assets/showcase_2d_sdf_jigsaw.png) | ![HDR 电影级 GI 与 ACES 调色展示](Docs/assets/showcase_hdr_cinema_gi.png) |
| **硬件 4×MSAA 3D PBR + 百万基数排序 GPU 粒子** | **4 路 LDS GPU 视频示波器与实时音频 MIR / LUFS** |
| ![3D PBR 与 GPU 粒子展示](Docs/assets/showcase_3d_pbr_particles.png) | ![GPU 示波器与音频 MIR 展示](Docs/assets/showcase_scopes_audio.png) |

---

## 核心统一架构

所有数学、2D/3D 几何、色彩科学、缓动、零 GC 性能分析、HLSL 5.0 着色器与原生计算模块均收敛至**三大单一权威入口**（零重复核心库、零遗留桥接层）：

1. **`Script/aul2box.lua`（`local B = require("aul2box")`）** — 统一 **25 分区 / 269 个顶层符号** LuaJIT 2.1 核心库，整合 NaN 安全数学、3D 向量/四元数/双四元数/自动微分对偶数、3D 射影几何代数 `R_{3,0,1}` 马达 (`B.pga`)、Oklab/Oklch/JzAzBz/CIEDE2000 与 AgX/PBR Neutral 色调映射、Bishop RMF (`B.bishop_frame`)、GL5 有理 NURBS (`B.nurbs`)、欧拉螺线 (`B.clothoid`)、AE 级解析弹簧 (`B.spring`)、60+ 缓动、Philox/PCG32/IGN/R2/OpenSimplex2S/旋度/Worley 噪波、2D MLS-MPM (`B.mpm`)、零 GC 内存池与分析器 (`B.opt`)、跨层与创作模块（`B.bus`、`B.caps`、`B.harmony`、`B.utf8`、`B.time`、`B.poly`），以及**完整 2D 动态图形套件**：`B.vec2`、`B.mat2d`（含变换栈）、`B.mat3`、`B.aabb2`/`B.obb2`/`B.rect`、`B.bezier2`、`B.hobby_curve`、**36** 个 `B.sdf` IQ 2D 图元与 CSG/域算子、`B.mixbox` Kubelka-Munk 光谱颜料混色、`B.oklch_gamut_clip`、`B.blend2d`、`B.layout2d`（Flexbox/Grid/Anchor）、`B.geom2d_extra`（可见多边形、Truchet、Penrose、次级运动）与 `B.phys2d`。
2. **`Script/aul2box_core.mod2`** — 统一 x64 C++20/AVX2 原生脚本模块（**211** 个导出函数 = 原 `183` + 新增 `28` 个 2D 矢量/视觉/物理/生成导出，经 `obj.module("aul2box_core")` / `B.core()` 惰性绑定），**零链接** Lua DLL 符号，在 LuaJIT 2.1 与 `--script:lua` (Lua 5.1) 双 VM 下完全一致运行。
3. **`Script/@Aul2Box_Shader.anm2`** — 统一隐藏 HLSL 5.0 着色器库（**11** 个 `--hidemenu` 分节、**58** 个内嵌着色器，含新增 `@SDF_IQ2D`；全套件 **39** 份 Script2 文件共内嵌 **331** 个 HLSL 5.0 着色器 = **326** 个 `ps_5_0` + **5** 个 `cs_5_0`，100% 通过 `fxc.exe /WX /Ges /O3` 且具备 IEEE-754 有限值防护）。

---

## 9 大原生 `.aux2` 插件与跨插件零拷贝 GPU 总线（v2.0）

全部 **10** 个 x64 原生二进制（`aul2box_core.mod2` + 9 个 `.aux2` 插件）共导出 **289** 个脚本函数（`aul2box_core.mod2` 211 个 + 9 个 `.aux2` 共 78 个）并内置 **131** 组预编译 DXBC 着色器（全套件合计 **462** 个 GPU 着色器）。插件间通过纯头文件 [`NativeSrc/PublicSDK/aul2box_bus.hpp`](NativeSrc/PublicSDK/aul2box_bus.hpp) v2.0 与 [`NativeSrc/PublicSDK/d3d11_state_guard.hpp`](NativeSrc/PublicSDK/d3d11_state_guard.hpp) 直接共享显存纹理、AOV 元数据（`Aul2AovMeta`）、实时音频 MIR（`Aul2AudioLiveBus`）与非阻塞 GPU 硬件时间戳（`Aul2GpuTimerRing`）：

| 二进制文件 | 脚本模块名 | 导出数 | 内置 DXBC | 核心能力与最新升级 |
|---|---|---:|---:|---|
| `Script/aul2box_core.mod2` | `aul2box_core` | 211 | 0 (AVX2/SSE2) | 3D PBR、BVH、AVX2 粒子/流体/XPBD、2D MLS-MPM、Shewchuk 谓词、DCT-II 泊松、热测地线、Helmholtz，及 **28** 项 2D 矢量/CDT/SVG/FFT/Canny/RANSAC/修复/Seam Carve/IK/A*/ORCA/WFC 导出 |
| `Plugin/GfxCore/GfxCore.aux2` | `GfxCore_GPU` | 10 | 13 | 零拷贝 HDR 2D Radiance Cascades GI、Jimenez 13-Tap 6-Mip 辉光、MacCormack 流体、JFA+1 SDF、各向异性 Kuwahara、3D LUT；导出 `STBN` 3D 蓝噪波与 `Aul2AovMeta` |
| `Plugin/PerfOpt/PerfOpt.aux2` | `PerfOpt` | 16 | 16 | **真 D3D11 硬件 GPU 时间戳 (`Aul2GpuTimerRing`) + DXGI `Trim()` 显存回收**、Bus v2（`Aul2Box_BusRegisterPluginV2` / `PerfOpt_ReportGpuMetrics`）、6 项高速 DXBC 滤镜、1.2 KB GPU 规约、实时性能监控面板与时间轴审计 |
| `Plugin/AudioKit/AudioKit.aux2` | `AudioKit_Bridge` | 5 | 0 (AVX2) | **8 段参数均衡**、**O(1) 4× 真峰值前瞻限制器** + BS.1770-4 LUFS、**FFT 分区卷积混响** + Hadamard FDN、**频谱降噪**、**实时 LUFS 停靠窗与 MIR 总线**（`AudioKit_GetLiveBus` / `live_bus()`）、WSOLA 与可撤销 BPM 自动化 |
| `Plugin/Mesh3D/Mesh3D.aux2` | `Mesh3D` | 5 | 14 | 硬件 D3D11 4×MSAA PBR、**HDRI IBL**、**PCSS 变半影软阴影**、**Shadow Catcher 阴影捕手**、**XeGTAO**、**512 骨骼 / VMD 动作 / 表情形态键**、`.glb`/`.gltf`/`.obj`/`.pmd`/`.pmx`；导出 `3D Depth` + `Normal` + `Aul2AovMeta` |
| `Plugin/SmartFX/SmartFX.aux2` | `SmartFX` | 9 | 21 | **零拷贝 D3D11↔D3D12 DirectML 互操作**、**RVM** 视频抠像、**RIFE** 神经补帧、**SAM2** 提示分割、**LaMa** 擦除修复、**4K 分块超分**、Anime4K-v4、单目深度 3D 重打光、`inspect_model()`；导出 `Depth`/`Normal`/`Matte` |
| `Plugin/ParticleFX/ParticleFX.aux2` | `ParticleFX` | 6 | 22 | **百万基数排序 GPU 粒子 + 深度缓冲碰撞**、**256² RGB 像素融解 GPU 2D MLS-MPM**、Nubis 3D 体积云海、体积火/烟/丁达尔雾；消费 `Depth` 与 `STBN` |
| `Plugin/CompKit/CompKit.aux2` | `CompKit` | 13 | 34 | **McGuire 分块最大速度 RSMB**、**双向遮挡感知光流补帧**与 Datamosh、**4 点平面追踪器**、**多曲线贝塞尔 Roto**、**深度剥离 Z-Defocus**、SVGF、IBK 抠像、HDR 光学耀斑、SmartVector UV、5 级拉普拉斯融合；导出 `Flow` |
| `Plugin/ColorIO/ColorIO.aux2` | `ColorIO` | 8 | 3 | **ACES 2.0**、**`.cube` 3D LUT**（`ColorIO_GetLut3DSRV`）、**OpenEXR ZIP 压缩与多层 AOV**（`set_exr_aov_layer`/`list_exr_layers`）、10 种电影 Log IDT / 7 种 ODT、4 路 LDS GPU 视频示波器停靠窗、原生 `.exr`/`.hdr`/`.pfm` HF64 读写 |
| `Plugin/TextVec/TextVec.aux2` | `TextVec` | 6 | 8 | **SVG2 与 Lottie v2**（4×MSAA HDR + 直接拖放）、**竖排 CJK 排版**、**COLRv1** 彩色矢量字形、**LRU 字形图集**、DirectWrite 可变字体、解析 4 通道 MTSDF 文字、MG 形状图层 |

---

## 实机硬件基准测试（RTX 5090 / 1920×1080 FP16）

以下数据均在 **NVIDIA GeForce RTX 5090 / 24-Thread x64**（Hardware D3D11 Feature Level `11_1`，`D3D11_CREATE_DEVICE_DEBUG` 开启）实测取得：

| 模块与测试负载 | 分辨率 / 规模 | 实测耗时 | 等效帧率 / 精度指标 |
|---|---|---:|---|
| `PerfOpt.aux2` FidelityFX CAS (18×18 LDS HDR) | 1920×1080 FP16 | **0.070 ms/frame** | >14,000 FPS，0 NaN/Inf |
| `GfxCore.aux2` Jimenez 13-Tap 6-Mip Bloom | 1920×1080 FP16 | **0.150 ms/frame** | ~6,667 FPS，0 NaN/Inf |
| `Mesh3D.aux2` 4×MSAA PBR + 2048² 软阴影 | 1920×1080 FP16 | **0.154 ms/frame** | **6,499 FPS**（~871× 对比 CPU 134 ms） |
| `ColorIO.aux2` 4 路 LDS GPU 示波器（含 116 KB 回读） | 1920×1080 stride=1 | **0.220 ms/frame** | 4,545 FPS（2,073,600 px 全量统计） |
| `CompKit.aux2` Burt-Adelson 5 级拉普拉斯融合 | 1920×1080 FP16 | **0.309 ms/frame** | **3,240 FPS** |
| `SmartFX.aux2` 单目深度 + MS-GGX + WRS 重打光 | 1920×1080 FP16 | **0.341 ms/frame** | **2,936 FPS** |
| `ParticleFX.aux2` GPU 粒子系统（262,144 粒子） | 1920×1080 FP16 | **0.481 ms/frame** | **2,079 FPS** |
| `CompKit.aux2` 4 级 GPU 光流 + RSMB 运动模糊 | 1920×1080 FP16 | **0.572 ms/frame** | **1,750 FPS** |
| `ParticleFX.aux2` GPU 粒子系统（1,048,576 / 1M 粒子） | 1920×1080 FP16 | **1.016 ms/frame** | **984 FPS**，0 NaN/Inf |
| `ParticleFX.aux2` GPU 2D MLS-MPM（65,536 Snow SVD 粒子） | 128×128 网格 / 1080p | **1.479 ms/frame** | **676 FPS**，0 NaN/Inf |
| `ParticleFX.aux2` 3D 体积云（48 步光线步进） | 1920×1080 FP16 | **3.449 ms/frame** | 290 FPS |
| `aul2box_core.mod2` 屏蔽泊松精确 2D DCT-II | 64×64 / 97×63 | **0.339 ms / 0.832 ms** | `seamless offset err = 0` |
| `aul2box_core.mod2` 3D PGA 马达 AVX2 批量变换 | 10,000 点 | **0.600 ms** | `isometry err = 2.9e-6` |
| `aul2box_core.mod2` CPU 2D MLS-MPM（AVX2） | 16,380 粒子 × 8 子步 | **13.08 ms/frame** | 63/63 核心单元测试全通过 |
| `AudioKit.aux2` DSP + 节拍 MIR（AVX2） | 48 kHz 立体声 | 实时零掉帧 | BS.1770-4 `-19.993 LUFS`（目标 `-20.0`），LR4 纹波 `< 0.028 dB`，120 BPM 帧误差 `0` |

---

## 全量重写 Script2 生态（38 份用户脚本 / 257 个可选项 + 20 份 `.aul2` 语言包）

全部脚本严格满足 AviUtl2 至多 1 级子目录规范（`Script/<子目录>/*.{anm2,obj2,tra2,cam2,scn2}`）、UTF-8 无 BOM，全量通过真实 `luaJIT.dll` 与 `fxc.exe /WX /Ges /O3` 校验（**39** 份 Script2 文件共内嵌 **331** 个 HLSL 5.0 着色器 = **326** 个 `ps_5_0` + **5** 个 `cs_5_0`）：

- **`Script/[Aul2Box_Pack]/` — 26 个 `@Aul2Box_*` 套件 / 195 个「核心引擎 + 预设」统一 `@Section` 子脚本**，覆盖 AviUtl2 全部 **5** 大脚本类别（**16** `.anm2` / **139** 节、**7** `.obj2` / **41** 节、**1** `.scn2` / **6** 节、**1** `.cam2` / **4** 节、**1** `.tra2` / **5** 节），全面采用 `--select` + `--group@` + `--hide@` 动态参数 UI，将所有旗舰 HDR / GPU / 物理引擎收敛至单一统一菜单（零双菜单冗余、零能力折损），完整覆盖 **1,277 项经典 AviUtl1 审计脚本工作流**，核心亮点包括：
  - **16 节可堆叠 `rikky` 风格粒子管线（`@Aul2Box_Particle.anm2`）**：由 `@粒子本体`（勾选 `待機合成`、支持 `個別ばらつき` 逐粒子微调）起手，自由叠加 12 种修饰器（`@発生パス`、`@寿命と表裏`、`@回転と向`、`@風と乱流`、`@集結と引力`、`@衝突バウンド`、`@変色と音`、`@軌跡と線`、`@粒子分裂`、`@粒子素材`［含 `動画素材`］、`@粒子衛星`、`@粒子時間場`），最后由 `@粒子出力`（全部 **18** 种粒子子动画 + `_G._AUL2_BUS.particle_hooks` 自定义 Hook `po_hook_id`）统一渲染；另含独立 `@粒子化崩解` 与 `@格子粒子`。
  - **零拷贝 GPU 亮度图 → 统一网点镂空与多边形遮罩引擎（`@Aul2Box_Mask.anm2`）**：`@輝度マップ保存` 将任意图层亮度/Alpha/RGB 存入 `cache:aul2_luma_1..16`（0 次 CPU 回读），供下游统一 `@ハーフトーン抜`（8 形状 `fwidth` 抗锯齿网点镂空 / 5 形状亮度图驱动多角马赛克遮罩 / 3–16 顶点多边形局部特效）与 `@図形マスク` 直接在显存采样；另含 `@高度合成`（48 种 HDR 混合 + BFS 透明油漆桶 + 市松棋盘透明 + 色抽出）、`@特殊クリップ`（含边界噪波虚化）、`@筆跡マスク`、`@背景差分抜` 与 `@滑らか縁取`。
  - **统一 HDR 全局光照、光学耀斑/重打光、电影调色、镜头散景/动感模糊与跨层总线引擎**：`@2D間接光`（全套 GfxCore Radiance Cascades GI + JFA SDF + 2.5D GTAO）、`@光学フレア`（光学镜头耀斑 / 宽银幕光条 / 2.5D PBR 法线重打光与虹彩 / 辉光重打光 / 棱镜光环）、`@シネマ調色`（AgX / GfxCore 电影后期 / 经典 RGB 色调 / 单色双色调 / 各向异性 Kuwahara 与颗粒）、`@レンズボケ`（薄透镜散景 / 3D 摄像机深度景深 / 移轴 / 深度图散景 / 自定义图像核散景）、`@動感ブラー`（方向 / 放射 / 旋转 / 轨迹自动速度模糊 / 单侧模糊）、`@画素3D展開`（6 面光照体素 / 3D 碎片散落 / 复古 2.5D 立体 / 多层深度挤出）、共享 3D 光源总线（`@3D光源` → `@3D材質光`）与扩展跨层协同总线（`@レイヤ連動駆動`、`@座標レイアウト槽`、`@バス追従配置`、`@共有バッファ` 60 帧环缓与复制链接、`@中点無視設定` → `@中点無視`）。
  - **统一随机触发滤镜、网点漫画、流体/XPBD/十万粒子/SDF/MIR、逐字 TA 与程序化 UI 生成**：`@ランダムフィルタ`（双阈值+间隔统一引擎，7 套预设覆盖随机光栅 / 随机色移 / Twitch 抽动 / 防黑边随机条带 / 随机明灭缩放 / 自定义阈值 / 随机单色化）、`@質感トゥーン`（漫画网点赛璐璐 / CMYK 四版印刷网点 / 单色网点 / 文字网点 / 透明判定图形排列）、7 节统一文字特效套件（`@Aul2Box_Text.anm2`：`@TA定番演出`、`@TA空間場`、`@切抜枠文字`、`@文字統合`）+ 日语打字/当て字转换（`@打鍵変換`）与单字自在排版（`@自在文字配置`）、`@光学波紋`（含湍流扭曲与几何漩涡）与 `@流体反応`（2D MacCormack 流体与 Gray-Scott）、`@2D剛体`（2D 刚体 + XPBD Voronoi 破碎/布料/软体）、`@10万粒子`（十万 AVX2 SoA + 涡流/群聚/SPH + SDF 碰撞 + RMF 光带）、`@3Dモデル` 与 `@基本3D立体`（DQ 扭转环 + PBR + SDF 光线步进 CSG + 二十六面体/立方体网格）、`@棒スペクトル` 与 `@3D立体波形`（84 音阶 CQT / 12 音色度图 / 3D 波浪网格 / 球面音频粒子）、可视化多段贝塞尔曲线编辑器（`@ベジェ軌道` → `@ベジェ速度`）、单脚本木偶钉（`@パペット` 含单钉刚性/深度/总线绑钉）、跨层取色总线（`@色取得`）以及 19 节程序化图形/UI/时间轴/精灵字体套件（`@Aul2Box_GFX.obj2`）。
- **`Script/[ExEdit_Plus]/` — 5 个经典扩展编辑补全套件**（`@ExEdit_Plus.{anm2,obj2,cam2,scn2,tra2}`，共 **55** 个经典子脚本）。
- **7 个原生 `.aux2` 插件伴生脚本**（`ColorIO_ACES`、`CompKit_ProFX`、`Mesh3D_HardwarePBR`、`ParticleFX_GPU`、`PerfOpt_ProfilerHUD`、`SmartFX_NeuralFX`、`TextVec_Motion`）。
- **20 份 4 语种差分 `.aul2` 语言包（4 语种 × 5 包）**（`Default` 日语基准、`简体中文`、`English`、`한국어`）：精炼日语短标签基底，切换界面语言时自动同步本地化菜单、控件、停靠窗与悬浮提示。

---

## 一键安装与 4 份拖放即装 `.au2pkg.zip` 发行包

### 方式一：一键 PowerShell 安装器（`install_aul2box.ps1`）
自动探测 AviUtl2 数据目录（`C:\ProgramData\aviutl2` 或便携版 `data\`），覆盖前自动时间戳备份，绝不触碰第三方插件与 AviUtl2 基础语言文件，并支持开发者 NTFS 软链热重载（`-DevLink`）与清单级干净卸载（`-Uninstall`）：

```powershell
.\install_aul2box.ps1                      # 一键安装完整版（或双击 install_aul2box.bat）
.\install_aul2box.ps1 -Tier Core           # 选择 Core / Studio / PerfOpt 分级
.\install_aul2box.ps1 -DevLink             # 开发者模式：创建 NTFS 目录联接直接联动 Git 仓库
.\install_aul2box.ps1 -Uninstall           # 仅精准移除清单记录的 Aul2Box 文件
```

### 方式二：从 [GitHub Releases](https://github.com/nsYW/Aul2Box/releases) 拖放安装 `.au2pkg.zip`
下载所需版本，**直接将 `.au2pkg.zip` 拖放到 AviUtl2 主窗口**，按弹窗确认并重启即可完成安装或原地升级（全包声明 `uninstallSubFolderFile=1` 支持一键卸载）：

| 发行包名称 | 包含核心组件 | 适用人群 |
|---|---|---|
| **`Aul2Box_Complete_v1.0.0.au2pkg.zip`**（**推荐**） | 全部 9 个 `.aux2` + `aul2box_core.mod2` + `aul2box.lua` + `@Aul2Box_Shader.anm2` + 全部 38 份用户脚本（26 `[Aul2Box_Pack]` / 195 `@` + 5 `[ExEdit_Plus]` / 55 `@` + 7 伴生脚本 = 257 项）+ 20 份 `.aul2` + `perfopt_cli.py` + 文档 | 绝大多数用户的首选，一步到位，全总线联动开箱即用 |
| **`Aul2Box_Core_v1.0.0.au2pkg.zip`** | `GfxCore.aux2` + 统一核心库（`aul2box.lua` / `aul2box_core.mod2` / `@Aul2Box_Shader.anm2`）+ 26 `[Aul2Box_Pack]`（195 `@`）+ 5 `[ExEdit_Plus]`（55 `@`）+ 对应 `.aul2` | 只需要全套脚本与核心图形引擎的轻量剪辑用户 |
| **`Aul2Box_Studio_v1.0.0.au2pkg.zip`** | 全部 9 个 `.aux2` 引擎 + 统一核心库 + 7 个原生插件伴生脚本 + 对应 `.aul2` | 专注使用原生 3D/AI/光流/调色/音频/矢量引擎且希望保持脚本菜单精简的进阶用户 |
| **`Aul2Box_PerfOpt_v1.0.0.au2pkg.zip`** | `PerfOpt.aux2` + `aul2box.lua` + `PerfOpt_ProfilerHUD.anm2` + `Plugin/PerfOpt/Tools/perfopt_cli.py` + 对应 `.aul2` | 仅需零 Hook 高速滤镜、实时性能监控面板与离线脚本审计工具的用户 |

---

## 周更免疫、安全加固与运行时隔离

- **零二进制 Hook / 零内存补丁**：0 Detours、0 硬编码 `aviutl2.exe` 偏移；100% 官方 `aviutl2_sdk` C ABI，运行期按宿主版本号动态开关扩展特性（`RequiredVersion() == 2003500`，动态门控 `FLAG_HIDEMENU`、`FLAG_USERDATA`、`EDIT_SECTION` 与 `CACHE_HANDLE`）。
- **干净的运行时与 D3D11 状态隔离**：静态 `/MT` 运行库彻底杜绝外部 C++ 运行库版本冲突；可选系统 DLL 严格使用 `LOAD_LIBRARY_SEARCH_SYSTEM32` 加载；全部 8 个 GPU 插件在 `proc_video` 入口/出口完整保存并还原 IA/VS/PS/CS/RS/OM 状态（绝不调用 `ClearState()`）；导出渲染期（`is_saving`）自动暂停后台预热并响应宿主缓存清理。
- **二进制安全加固与压力验证**：全部 10 个二进制启用 `/MT /GS /sdl /guard:cf /CETCOMPAT`、ASLR/HEVA/DEP 与 CPUID 运行时 AVX2 隔离；**252/252** 恶意输入模糊测试全通过，**0** D3D11 调试层报错、**0** COM 泄漏、**0** 句柄泄漏。

---

## 示例工程、VS Code LuaLS 补全、一键构建与自动化校验

- **开箱即用示例工程（`Examples/`）**：直接用 AviUtl2 打开 [`Examples/01_2D_MotionGraphics_Showcase.aup2`](Examples/01_2D_MotionGraphics_Showcase.aup2)、[`Examples/02_HDR_Cinema_Color_Lighting.aup2`](Examples/02_HDR_Cinema_Color_Lighting.aup2) 与 [`Examples/03_3D_Particles_Voxel_Audio.aup2`](Examples/03_3D_Particles_Voxel_Audio.aup2)（详见 [`Examples/README.md`](Examples/README.md)）。
- **VS Code LuaLS 智能补全（`Tools/LuaLS/`）**：仓库根目录已预置 `.luarc.json`（指向 `Tools/LuaLS/aviutl2.meta.lua` 与 `Tools/LuaLS/aul2box.meta.lua`），用 VS Code 打开即可获得 `obj.*`、`B.*`、`aul2box_core` 与全部 9 个 `.aux2` 模块的悬停提示与类型校验。

```powershell
# 统一 CMake + Ninja 一键构建全部 10 个 x64 原生二进制（自动发现 VS 2022/2026、fxc.exe、CMake 与 Ninja，零硬编码路径）
.\build_all.ps1
.\build_all.ps1 -RunTests                   # 构建并运行全部原生 CTest 单元测试

# 全仓库一站式验证与跨文件计数/本地化同步检查
python Tools/verify_all.py
python Tools/au2_sync_check.py

# 离线审计 Script2 脚本（LuaJIT NYI/GC、NaN、HLSL /WX /Ges /O3）与 PE 二进制安全加固
python Tools/perfopt_cli.py audit-scripts "Script"
python Tools/perfopt_cli.py audit-binaries "Plugin"
```

---

## 完整文档导航

- [用户使用说明书（简体中文）](Docs/zh-CN/USER_MANUAL.md) — 运行环境、一键与拖放安装、9 大 `.aux2` 插件详解、零拷贝共享总线实战、全部 38 份用户脚本 / 257 个可选项完整索引与排错指南。
- [扩展函数库完整参考手册（简体中文）](Docs/zh-CN/API_REFERENCE.md) — `aul2box.lua` 全 25 分区 / 269 符号、`aul2box_core.mod2` 全部 211 导出、`@Aul2Box_Shader.anm2` 全部 58 着色器（含 `@SDF_IQ2D`）、9 插件 78 导出、`aul2box_bus.hpp` v2.0 与 `D3D11StateGuard`。
- [脚本编写与性能优化实战指南（简体中文）](Docs/zh-CN/SCRIPT_AUTHORING_GUIDE.md) — AviUtl2 Script2 头部指令与现代运行时特性（`computeshader`/`--filter`/`bpm_list`/`saving`/`scene_id`）、实机避坑、VS Code LuaLS 配置及 6 份实战模板。
- [GitHub 仓库 (`nsYW/Aul2Box`)](https://github.com/nsYW/Aul2Box) — 源码仓库、[Releases 安装包下载](https://github.com/nsYW/Aul2Box/releases) 与 [Issues 问题反馈](https://github.com/nsYW/Aul2Box/issues)。
- [开源许可证（MIT）](LICENSE)

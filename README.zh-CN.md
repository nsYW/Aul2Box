[English](README.md) | [简体中文](README.zh-CN.md) | [日本語](README.ja.md) | [한국어](README.ko.md) | [GitHub 仓库](https://github.com/nsYW/Aul2Box) | [发行版下载](https://github.com/nsYW/Aul2Box/releases) | [问题反馈](https://github.com/nsYW/Aul2Box/issues)

# Aul2Box v2.0.0 — AviUtl ExEdit2 (AviUtl2) 统一原生插件、GPU 着色器与 Script2 全量工具箱

> 面向 **AviUtl ExEdit2 (AviUtl2, x64 / LuaJIT 2.1 / D3D11 FP16 线性 HDR)** 的统一重写脚本库、零拷贝 GPU 渲染引擎与 9 大原生 `.aux2` 插件套件。

全部原生二进制严格基于官方 `aviutl2_sdk` C ABI 构建（**零二进制 Hook、零内存补丁、静态 `/MT` 运行库、仅依赖 Windows 系统 DLL**，`RequiredVersion() == 2003500`），提供硬件级实时渲染、性能分析与覆盖 AviUtl2 全部五大脚本类别的 **200 个精炼 `@` 子脚本**（全套件 **272** 个可选 Script2 项目），天然免疫宿主每周高频更新并具备完整的运行时与 D3D11 状态隔离。

---

## 核心统一架构

所有数学、几何、色彩科学、缓动、零 GC 性能分析、HLSL 5.0 着色器与原生计算模块均收敛至**三大单一权威入口**（零重复核心库、零遗留桥接层）：

1. **`Script/aul2box.lua`（`local B = require("aul2box")`）** — 统一 18 分区 LuaJIT 2.1 核心库，整合 NaN 安全数学与位运算、3D 向量/四元数/双四元数/自动微分对偶数、3D 射影几何代数 `R_{3,0,1}` 马达 (`B.pga`)、Oklab/Oklch/JzAzBz/CIEDE2000 与 AgX / Khronos PBR Neutral 色调映射、3D `.cube` LUT、Wang 双反射 Bishop RMF (`B.bishop_frame`)、5 点 Gauss-Legendre 等弧长有理 NURBS (`B.nurbs`)、Bertolazzi-Frego 欧拉螺线 (`B.clothoid`)、AE 级 2×2 矩阵指数解析弹簧 (`B.spring`)、60+ 解析缓动、Philox/PCG32/IGN/R2/OpenSimplex2S/旋度/Worley 噪波、2D MLS-MPM 四材质连续体 (`B.mpm`)、PDE/拓扑封装、35 个高层 GPU 着色器管线、零 GC 内存池与性能分析库 (`B.opt`)，以及 **6 个跨图层与创作扩展模块**（`B.bus`、`B.caps`/`B.has_plugin`、`B.harmony`、`B.utf8`、`B.time`、`B.poly`）。
2. **`Script/aul2box_core.mod2`** — 统一 x64 C++20/AVX2 原生脚本模块（**183** 个导出函数，经 `obj.module("aul2box_core")` / `B.core()` 惰性绑定），**零链接** Lua DLL 符号，在 LuaJIT 2.1 与 `--script:lua` (Lua 5.1) 双 VM 下完全一致运行。
3. **`Script/@Aul2Box_Shader.anm2`** — 统一隐藏 HLSL 5.0 着色器库（**10** 个 `--hidemenu` 分节、**53** 个内嵌着色器；全套件 **49** 份 Script2 文件共含 **268** 个内嵌 HLSL 5.0 着色器，100% 通过 `fxc.exe /WX /Ges /O3` 且具备 IEEE-754 有限值防护）。

---

## 9 大原生 `.aux2` 插件与跨插件零拷贝 GPU 总线

全部 **10** 个 x64 原生二进制（`aul2box_core.mod2` + 9 个 `.aux2` 插件）共导出 **253** 个脚本函数（`aul2box_core.mod2` 183 个 + 9 个 `.aux2` 共 70 个）并内置 **97** 组预编译 DXBC 着色器。GPU 插件间通过纯头文件 [`NativeSrc/PublicSDK/aul2box_bus.hpp`](NativeSrc/PublicSDK/aul2box_bus.hpp)（RAII `ScopedSrvRef`，0 字节 PCIe 拷贝、绝不调用 `LoadLibraryW` 锁死引用计数）在同一 `ID3D11Device` 上直接共享显存纹理：

| 二进制文件 | 脚本模块名 | 导出数 | 预编译 DXBC | 核心能力 |
|---|---|---:|---:|---|
| `Script/aul2box_core.mod2` | `aul2box_core` | 183 | 0 (AVX2/SSE2) | 3D PBR 瓦片光栅化、BVH、AVX2 粒子/流体/XPBD、2D MLS-MPM、Shewchuk 精确谓词、DCT-II 屏蔽泊松、热测地线、Helmholtz、VMD/字形/WIC 读写 |
| `Plugin/GfxCore/GfxCore.aux2` | `GfxCore_GPU` | 10 | 11 | 零拷贝 HDR 2D Radiance Cascades 全局光照、Jimenez 13-Tap 6-Mip 辉光、MacCormack 流体、JFA+1 SDF、各向异性 Kuwahara、3D LUT；导出 `STBN` 3D 蓝噪波总线 |
| `Plugin/PerfOpt/PerfOpt.aux2` | `PerfOpt` | 16 | 16 | 零 Hook 高速 DXBC 滤镜（模糊/辉光/描边/Anime4K-CAS/Oklab 抠像/噪波）、1.2 KB GPU 规约、停靠「实时性能监控面板」、时间轴审计与协同显存治理总线 |
| `Plugin/AudioKit/AudioKit.aux2` | `AudioKit_Bridge` | 4 | 0 (AVX2) | 6 段参数均衡、三段 LR4 动态压缩 + BS.1770-4 LUFS 限制器、8 通道 Hadamard FDN 混响、WSOLA 变调/人声工具、可撤销 BPM/节拍/鼓点时间轴自动化 |
| `Plugin/Mesh3D/Mesh3D.aux2` | `Mesh3D` | 5 | 6 | 硬件 D3D11 4×MSAA PBR、2048² PCF 软阴影、`.glb`/`.gltf`/`.obj`/`.pmd`/`.pmx` 加载、双四元数蒙皮、摄像机同步；导出 `3D Depth` 总线 |
| `Plugin/SmartFX/SmartFX.aux2` | `SmartFX` | 6 | 15 | 零云端端侧 GPU AI 枢纽（Anime4K-v4、单目深度与 3D 重打光、引导滤波智能抠像、Joint NLM 降噪 + 可选本地 `.onnx`/DirectML）；导出 `Depth`/`Normal`/`Matte` |
| `Plugin/ParticleFX/ParticleFX.aux2` | `ParticleFX` | 6 | 14 | 百万级 GPU 计算粒子、65K+ GPU 2D MLS-MPM、Nubis 3D 体积云海、体积火/烟/丁达尔雾；消费 `Depth` 与 `STBN` |
| `Plugin/CompKit/CompKit.aux2` | `CompKit` | 11 | 24 | 4 级 GPU 光流（RSMB、补帧/Datamosh、SVGF 降噪、平面增稳、SmartVector UV）、IBK 抠像、交互式贝塞尔 Roto、HDR 光学耀斑、Z-Defocus、5 级拉普拉斯融合；导出 `Flow` |
| `Plugin/ColorIO/ColorIO.aux2` | `ColorIO` | 6 | 3 | ACES 2.0 / 10 种电影 Log IDT / 7 种 ODT、4 路 LDS GPU「视频示波器」停靠窗（波形/分量/矢量/CIE 1931）、原生 `.exr`/`.hdr`/`.pfm` HF64 读写 |
| `Plugin/TextVec/TextVec.aux2` | `TextVec` | 6 | 8 | 原生 SVG 与 Lottie `.json`（4×MSAA HDR + 直接拖放）、DirectWrite 可变字体 + COLR Emoji、解析 4 通道 MTSDF 矢量文字、MG 形状图层 |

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

## 全量重写 Script2 生态（48 份用户脚本 / 272 个可选项 + 20 份 `.aul2` 语言包）

全部脚本严格满足 AviUtl2 至多 1 级子目录规范（`Script/<子目录>/*.{anm2,obj2,tra2,cam2,scn2}`）、UTF-8 无 BOM，全量通过真实 `luaJIT.dll` 与 `fxc.exe /WX /Ges /O3` 校验（49 份 Script2 文件共内嵌 **268** 个 HLSL 5.0 着色器）：

- **`Script/[Aul2Box_Pack]/` — 26 个 `@Aul2Box_*` 套件 / 200 个聚焦 `@Section` 子脚本**，覆盖 AviUtl2 全部 **5** 大脚本类别（**16** `.anm2` / **147** 节、**7** `.obj2` / **39** 节、**1** `.scn2` / **6** 节、**1** `.cam2` / **4** 节、**1** `.tra2` / **4** 节），完整覆盖 **1,277 项经典 AviUtl1 审计脚本工作流**，核心亮点包括：
  - **16 节可堆叠 `rikky` 风格粒子管线（`@Aul2Box_Particle.anm2`）**：由 `@粒子本体`（勾选 `待機合成`）起手，自由叠加 12 种修饰器（`@発生パス`、`@寿命と表裏`、`@回転と向`、`@風と乱流`、`@集結と引力`、`@衝突バウンド`、`@変色と音`、`@軌跡と線`、`@粒子分裂`、`@粒子素材`、`@粒子衛星`、`@粒子時間場`），最后由 `@粒子出力` 统一渲染；另含独立 `@粒子化崩解` 与 `@格子粒子`。
  - **零拷贝 GPU 亮度图 → 8 形状解析网点镂空与多边形遮罩（`@Aul2Box_Mask.anm2`）**：`@輝度マップ保存` 将任意图层亮度/Alpha/RGB 存入 `cache:aul2_luma_1..16`（0 次 CPU 回读），供下游 8 形状 `fwidth` 抗锯齿 `@ハーフトーン抜`、`@図形マスク` 与 `@多角モザ抜` 直接在显存采样；另含 `@特殊クリップ`、`@多角部分効果`、`@筆跡マスク`、`@背景差分抜` 与 `@滑らか縁取`。
  - **画素 3D 展开、程序化光学耀斑与多灯 3D 光源总线（`@Aul2Box_PixelCloud.anm2` / `@Aul2Box_Light.anm2`）**：`@画素3D展開`（HSLAUVWR 驱动 6 形状变形、光照与连线）、`@光学フレア`（100% 程序化多镜片 HDR 耀斑）、共享 3D 光源总线（`@3D光源` → `@3D材質光`），以及轨道速度自动模糊与 3D 摄像机景深（`@自動ブラー`、`@深度ボケ`）。
  - **全套逐字 TA、可视化贝塞尔轨道与程序化 UI/图元生成**：10 节文字特效套件（`@Aul2Box_Text.anm2` 含 `@TA拡張演出`/`@TA空間場`/`@TA自由配置`/`@TA着色`/`@切抜枠文字`/`@文字統合`）+ 日语打字转换（`@打鍵変換`）、可视化多段贝塞尔曲线编辑器（`@ベジェ軌道` → `@ベジェ速度`）、单脚本木偶钉（`@パペット`）、防黑边随机条带（`@ランダム帯`）、跨层取色总线（`@色取得`）以及 19 节程序化图形/UI/时间轴/精灵字体套件（`@Aul2Box_GFX.obj2`）。
- **`Script/[Aul2Box_FX]/` — 10 个旗舰 HDR / GPU / 物理脚本**（`FX_RadianceGI`、`FX_Relight25D`、`FX_CinematicPost`、`FX_FluidSim2D`、`FX_TurbulenceWarp`、`FX_XPBD_Physics`、`FX_AudioMIR`、`FX_PBR_3D`、`FX_Particles100K`、`FX_SDF_Raymarch`）。
- **`Script/[ExEdit_Plus]/` — 5 个经典扩展编辑补全套件**（`@ExEdit_Plus.{anm2,obj2,cam2,scn2,tra2}`，共 **55** 个经典子脚本）。
- **7 个原生 `.aux2` 插件伴生脚本**（`ColorIO_ACES`、`CompKit_ProFX`、`Mesh3D_HardwarePBR`、`ParticleFX_GPU`、`PerfOpt_ProfilerHUD`、`SmartFX_NeuralFX`、`TextVec_Motion`）。
- **20 份 4 语种差分 `.aul2` 语言包（4 语种 × 5 包）**（`Default` 日语基准、`简体中文`、`English`、`한국어`）：精炼日语短标签基底，切换界面语言时自动同步本地化菜单、控件、停靠窗与悬浮提示。

---

## 安装方式（4 份拖放即装 `.au2pkg.zip` 发行包）

从 [GitHub Releases](https://github.com/nsYW/Aul2Box/releases) 下载所需版本，**直接将 `.au2pkg.zip` 拖放到 AviUtl2 主窗口**，按弹窗确认并重启即可完成安装或覆盖升级。全部 4 份包均通过 `au2kit pkg validate` 0 错误校验并声明 `uninstallSubFolderFile=1` 支持一键干净卸载：

| 发行包名称 | 包含核心组件 | 适用人群 |
|---|---|---|
| **`Aul2Box_Complete_v2.0.0.au2pkg.zip`**（**推荐**） | 全部 9 个 `.aux2` + `aul2box_core.mod2` + `aul2box.lua` + `@Aul2Box_Shader.anm2` + 全部 48 份用户脚本（26 `[Aul2Box_Pack]` / 200 `@` + 10 `[Aul2Box_FX]` + 5 `[ExEdit_Plus]` / 55 `@` + 7 伴生脚本 = 272 项）+ 20 份 `.aul2` + `perfopt_cli.py` + 文档 | 绝大多数用户的首选，一步到位，全总线联动开箱即用 |
| **`Aul2Box_Core_v2.0.0.au2pkg.zip`** | `GfxCore.aux2` + 统一核心库（`aul2box.lua` / `aul2box_core.mod2` / `@Aul2Box_Shader.anm2`）+ 26 `[Aul2Box_Pack]`（200 `@`）+ 10 `[Aul2Box_FX]` + 5 `[ExEdit_Plus]`（55 `@`）+ 对应 `.aul2` | 只需要全套脚本与核心图形引擎的轻量剪辑用户 |
| **`Aul2Box_Studio_v2.0.0.au2pkg.zip`** | 全部 9 个 `.aux2` 引擎 + 统一核心库 + 7 个原生插件伴生脚本 + 对应 `.aul2` | 专注使用原生 3D/AI/光流/调色/音频/矢量引擎且希望保持脚本菜单精简的进阶用户 |
| **`Aul2Box_PerfOpt_v2.0.0.au2pkg.zip`** | `PerfOpt.aux2` + `aul2box.lua` + `PerfOpt_ProfilerHUD.anm2` + `Plugin/PerfOpt/Tools/perfopt_cli.py` + 对应 `.aul2` | 仅需零 Hook 高速滤镜、实时性能监控面板与离线脚本审计工具的用户 |

---

## 周更免疫、安全加固与运行时隔离

- **零二进制 Hook / 零内存补丁**：0 Detours、0 硬编码 `aviutl2.exe` 偏移；100% 官方 `aviutl2_sdk` C ABI，运行期按宿主版本号动态开关扩展特性（`RequiredVersion() == 2003500`，动态门控 `FLAG_HIDEMENU`、`FLAG_USERDATA`、`EDIT_SECTION` 与 `CACHE_HANDLE`）。
- **干净的运行时与 D3D11 状态隔离**：静态 `/MT` 运行库彻底杜绝外部 C++ 运行库版本冲突；可选系统 DLL 严格使用 `LOAD_LIBRARY_SEARCH_SYSTEM32` 加载；全部 8 个 GPU 插件在 `proc_video` 入口/出口完整保存并还原 IA/VS/PS/CS/RS/OM 状态（绝不调用 `ClearState()`）；导出渲染期（`is_saving`）自动暂停后台预热并响应宿主缓存清理。
- **二进制安全加固与压力验证**：全部 10 个二进制启用 `/MT /GS /sdl /guard:cf /CETCOMPAT`、ASLR/HEVA/DEP 与 CPUID 运行时 AVX2 隔离；**252/252** 恶意输入模糊测试全通过，**0** D3D11 调试层报错、**0** COM 泄漏、**0** 句柄泄漏。

---

## 从源码构建与 CLI 审计

```powershell
# 一键构建全部 10 个 x64 原生二进制（需 MSVC x64 C++20 与 Windows SDK fxc.exe）
NativeSrc\build_all.bat

# 审计 Script2 脚本（LuaJIT NYI/GC、NaN 安全、UTF-8 BOM 与 fxc.exe /WX /Ges /O3 编译）
python Tools\perfopt_cli.py audit-scripts "Script"

# 审计 x64 原生二进制 PE 安全加固与 AVX2 指令集隔离
python Tools\perfopt_cli.py audit-binaries "Plugin"
```

---

## 完整文档导航

- [用户使用说明书（简体中文）](Docs/zh-CN/USER_MANUAL.md) — 运行环境、拖放安装、9 大 `.aux2` 插件详解、零拷贝共享总线实战、全部 48 份用户脚本 / 272 个可选项（含 26 `@Aul2Box_*` / 200 `@` 子脚本）完整索引与排错指南。
- [经典 AviUtl1 效果迁移速查表（简体中文）](Docs/zh-CN/CLASSIC_MIGRATION_GUIDE.md) — 覆盖全部 1,277 项经典 AviUtl1 脚本工作流、按 13 大视觉类别与经典作者包整理的「旧效果 → Aul2Box 新子脚本」极速定位指南。
- [扩展函数库完整参考手册（简体中文）](Docs/zh-CN/API_REFERENCE.md) — `aul2box.lua` 全 18 分区（含 `B.bus`、`B.caps`、`B.harmony`、`B.utf8`、`B.time`、`B.poly`）、`aul2box_core.mod2` 全部 183 导出、`@Aul2Box_Shader.anm2` 全部 53 着色器、9 插件 70 导出与 `aul2box_bus.hpp` 开发参考。
- [脚本编写与性能优化实战指南（简体中文）](Docs/zh-CN/SCRIPT_AUTHORING_GUIDE.md) — AviUtl2 Script2 头部指令速查、实机验证避坑指南、日语短标签 + 4 语种 `.aul2` 规范、可堆叠 `@` 管线范式及 6 份经 `luaJIT.dll` 与 `fxc.exe` 实测通过的实战模板。
- [GitHub 仓库 (`nsYW/Aul2Box`)](https://github.com/nsYW/Aul2Box) — 源码仓库、[Releases 安装包下载](https://github.com/nsYW/Aul2Box/releases) 与 [Issues 问题反馈](https://github.com/nsYW/Aul2Box/issues)。
- [开源许可证（MIT）](LICENSE)

# Aul2Box 用户使用说明书

> 九个插件的面板和原生滤镜都在 **GfxCore** 下，移植与重制效果仍在 **Aul2Box** 下。**扩展编辑增强** 的 55 个旧入口已从添加菜单移除，已有工程仍可加载。

> 以下索引保留 v1.0.0 的编号。RC4 新增 2 份脚本、7 个菜单入口和 2 个原生导出，详见[迁移与验证说明](CLASSIC_COMPATIBILITY.md)。

> [English](../en/USER_MANUAL.md) | **简体中文** | [日本語](../ja/USER_MANUAL.md) | [한국어](../ko/USER_MANUAL.md) | [项目主页](../../README.zh-CN.md) | [API 参考手册](API_REFERENCE.md) | [脚本开发指南](SCRIPT_AUTHORING_GUIDE.md) | [GitHub](https://github.com/nsYW/Aul2Box)
>
> 面向 **AviUtl ExEdit2 (AviUtl2, x64 / LuaJIT 2.1 / D3D11 FP16 线性 HDR)** 的统一重写脚本、GPU 着色器库与 9 大原生 `.aux2` 插件全量工具箱。
> 全部原生二进制严格基于官方 `aviutl2_sdk` 构建，**零二进制 Hook、零内存补丁、静态 `/MT` 运行库、仅依赖 Windows 系统 DLL**，`RequiredVersion() == 2003500`。

## QuickFX 命令与参数重置

按 **Alt+Q** 或 **Ctrl+Shift+Space**。在 AviUtl2 2.1.25 及以上版本，弹窗与停靠面板支持以下操作。

- 输入 `>` 搜索宿主命令，例如 `>下一帧` 或 `>Next frame`。按 Enter 执行。命令列表包含常用操作和当前数据目录 `keyboard.ini` 中记录的命令。实际可用性取决于当前编辑状态。
- 先选中一个物件，再输入 `?`，可筛选与当前默认值不同的参数。按 Enter 查看并确认单项重置。**重置会替换该项的关键帧**，其他参数保持原状。换物件或调整默认值后按 F5 刷新。
- 锁定的图层与效果、宿主无法读取默认值的参数会跳过。二进制数据仅支持 ColorIO 曲线与色轮，恢复整组调色时保留物件实例标识。

启用 Mesh3D 摄像机同步后，AviUtl2 2.1.22 起优先读取物件实际应用的相机，支持 cam2 的上方向和倾斜角。独立编辑视角、脚本明确指定的相机和旧版兼容读取继续保留。

---

## 实机 GPU 渲染画廊

| 2D 解析 SDF、CSG 与 Mixbox 光谱颜料混色 | HDR 2D Radiance Cascades GI 与 ACES 2.0 电影后期 |
| :---: | :---: |
| ![2D SDF、CSG 与 Mixbox 展示](../assets/showcase_2d_sdf_jigsaw.png) | ![HDR 电影级 GI 与 ACES 调色展示](../assets/showcase_hdr_cinema_gi.png) |
| **硬件 4×MSAA 3D PBR + 百万基数排序 GPU 粒子** | **4 路 LDS GPU 视频示波器与实时音频 MIR / LUFS** |
| ![3D PBR 与 GPU 粒子展示](../assets/showcase_3d_pbr_particles.png) | ![GPU 示波器与音频 MIR 展示](../assets/showcase_scopes_audio.png) |

---

## 目录

1. [系统要求与目录结构](#1-系统要求与目录结构)
2. [安装、升级、运行时隔离与干净卸载](#2-安装升级运行时隔离与干净卸载)
3. [9 个原生 `.aux2` 插件详解与共享总线联动](#3-9-个原生-aux2-插件详解与共享总线联动)
4. [全部 38 个用户脚本速查手册（257 项：含 26 个 `@Aul2Box_*` / 195 个 `@` 子脚本）](#4-全部-38-个用户脚本速查手册257-项含-26-个-aul2box_--195-个--子脚本)
5. [性能调优与排错指南](#5-性能调优与排错指南)

---

## 1. 系统要求与目录结构

### 1.1 运行环境要求

| 项目 | 最低要求 | 说明 |
|---|---|---|
| 操作系统与架构 | Windows 10 / 11 **64 位 (`x86_64`)** | AviUtl2 已彻底移除 32 位 DLL 支持 |
| 宿主版本 | **AviUtl ExEdit2 v2.00 beta35 (`2003500`)** 以上 | 推荐使用 v2.1.10+ / v2.1.23+ 以启用 `FLAG_HIDEMENU`、文件拖放导入与全部最新接口 |
| 处理器 | 支持 **AVX2** 的 x64 CPU | 与 `aviutl2.exe` 宿主一致；所有 Aul2Box 原生模块在运行时通过 CPUID/XGETBV 动态分发 AVX2/SSE2 |
| 显卡 | 支持 **Direct3D 11.3+** 与 **ROV** 的独显/核显 | 内部像素管线为 64-bit `R16G16B16A16_FLOAT` 预乘线性 HDR |
| 外部运行库 | **无需安装 VC++ Redistributable** | 全部 10 个原生二进制均采用静态 `/MT` 编译并启用 CFG / CETCOMPAT / ASLR / DEP |

### 1.2 交付目录结构

工作区保持原版 AviUtl1 844 个文件零改动，提供两套独立目录：

```text
_Aul2Box_AviUtl2/                            # AviUtl2 完整重写版交付根目录
├── Aul2Box_Complete_v1.0.0.au2pkg.zip       # 全量一体化安装包（推荐）
├── Aul2Box_Core_v1.0.0.au2pkg.zip           # 核心脚本与 GfxCore 包
├── Aul2Box_Studio_v1.0.0.au2pkg.zip         # 9 原生插件 + 核心引擎包
├── Aul2Box_PerfOpt_v1.0.0.au2pkg.zip        # 零 Hook 性能加速与监控包
├── Examples/                                # 开箱即用演示工程 .aup2（01_2D / 02_HDR / 03_3D）
├── Plugin/                                 # 9 个原生 x64 .aux2 插件（87 导出 / 136 组内置 DXBC）
│   ├── AudioKit/AudioKit.aux2
│   ├── ColorIO/ColorIO.aux2
│   ├── CompKit/CompKit.aux2
│   ├── GfxCore/GfxCore.aux2
│   ├── Mesh3D/Mesh3D.aux2
│   ├── ParticleFX/ParticleFX.aux2
│   ├── PerfOpt/PerfOpt.aux2
│   ├── SmartFX/SmartFX.aux2
│   └── TextVec/TextVec.aux2
├── Script/                                 # 统一核心库 + 38 个用户脚本（共 39 份 Script2 / 331 HLSL：326 PS + 5 CS）
│   ├── aul2box.lua                          # 统一 LuaJIT 2.1 核心库 (25 分区 / 271 顶层符号)
│   ├── aul2box_core.mod2                    # 统一 x64 C++20/AVX2 原生脚本模块 (211 导出)
│   ├── @Aul2Box_Shader.anm2                 # 统一隐藏 HLSL 5.0 着色器库 (11 节 / 58 着色器)
│   ├── [Aul2Box_Pack]/                      # 26 个 @Aul2Box_* 精炼套件 / 195 个统一预设驱动 @ 子脚本（覆盖全部 5 大类）
│   ├── [ExEdit_Plus]/                      # 5 个扩展编辑补全套件（55 个经典子脚本）
│   ├── [ColorIO]/                          # ColorIO_ACES.anm2 伴生脚本
│   ├── [CompKit]/                          # CompKit_ProFX.anm2 伴生脚本
│   ├── [Mesh3D]/                           # Mesh3D_HardwarePBR.obj2 伴生脚本
│   ├── [ParticleFX]/                       # ParticleFX_GPU.obj2 伴生脚本
│   ├── [PerfOpt]/                          # PerfOpt_ProfilerHUD.anm2 伴生脚本
│   ├── [SmartFX]/                          # SmartFX_NeuralFX.anm2 伴生脚本
│   └── [TextVec]/                          # TextVec_Motion.obj2 伴生脚本
├── Language/                               # 4 语种差分多语包 (.aul2, UTF-8 无 BOM)
│   ├── Default.{Aul2Box_Pack,Aul2Box_Plugins,ExEdit_Plus,GfxCore,PerfOpt}.aul2
│   ├── 简体中文.{Aul2Box_Pack,Aul2Box_Plugins,ExEdit_Plus,GfxCore,PerfOpt}.aul2
│   ├── English.{Aul2Box_Pack,Aul2Box_Plugins,ExEdit_Plus,GfxCore,PerfOpt}.aul2
│   └── 한국어.{Aul2Box_Pack,Aul2Box_Plugins,ExEdit_Plus,GfxCore,PerfOpt}.aul2
├── Tools/                                  # build_all.ps1 / verify_all.py / au2_sync_check.py / perfopt_cli.py / LuaLS/
├── NativeSrc/                              # 10 个原生模块完整 C++20 源码与 PublicSDK v2.0
└── Docs/                                   # 多语种说明书、API 参考、脚本开发指南与渲染画廊 assets/
    ├── zh-CN/
    ├── en/
    ├── ja/
    └── ko/

_Aul2Box_AviUtl1/                            # AviUtl1 (Lua 5.1 / CP932) 算法优化与缺陷修复保留版
```

---

## 2. 安装、升级、运行时隔离与干净卸载

### 2.1 安装版 vs 便携版数据目录 (`%AppData%`)

AviUtl2 启动时按如下规则确定用户数据目录（即 `%AppData%`）：

| 运行模式 | 判定条件 | 插件与脚本实际安装路径 |
|---|---|---|
| **安装版（默认）** | `aviutl2.exe` 同级目录**不存在** `data\` 文件夹 | `C:\ProgramData\aviutl2\`（下含 `Plugin\`、`Script\`、`Language\`、`Log\` 等） |
| **便携版（Portable）** | `aviutl2.exe` 同级目录**存在** `data\` 文件夹 | `<aviutl2.exe所在目录>\data\`（下含 `Plugin\`、`Script\`、`Language\`、`Log\` 等） |

> **关键目录层级规则**：AviUtl2 对 `Plugin\`、`Script\`、`Font\`、`Alias\` 仅自动扫描**根目录与 1 级子目录**（例如 `Script\[Aul2Box_Pack]\@Aul2Box_Blur.anm2` 有效，但 `Script\A\B\Foo.anm2` 不会被发现）。请勿在手动拷贝时多嵌套一层文件夹。

### 2.2 选择 `.au2pkg.zip` 安装包

**拖放式 `.au2pkg.zip` 发行包**：全部 4 份包严格遵循 AviUtl2 官方 8 顶层目录与 `uninstallSubFolderFile=1` 规范。前往 [GitHub Releases (`https://github.com/nsYW/Aul2Box/releases`)](https://github.com/nsYW/Aul2Box/releases) 下载后，**直接将 `.au2pkg.zip` 拖放到 AviUtl2 主窗口**，按弹窗确认并重启即可完成安装或覆盖升级：

| 安装包文件名 | 包含核心组件 | 适用场景 |
|---|---|---|
| **`Aul2Box_Complete_v1.0.0.au2pkg.zip`**（**推荐**） | 全部 9 个 `.aux2` + `aul2box_core.mod2` + `aul2box.lua` + `@Aul2Box_Shader.anm2` + 全部 38 个用户脚本（26 `[Aul2Box_Pack]` / 195 `@` + 5 `[ExEdit_Plus]` / 55 `@` + 7 伴生脚本 = 257 项）+ 20 份 `.aul2` + `perfopt_cli.py` + 文档 | 绝大多数用户的首选，一步到位，全总线联动开箱即用 |
| **`Aul2Box_Core_v1.0.0.au2pkg.zip`** | `GfxCore.aux2` + `aul2box_core.mod2` + `aul2box.lua` + `@Aul2Box_Shader.anm2` + 26 `[Aul2Box_Pack]`（195 `@`）+ 5 `[ExEdit_Plus]`（55 `@`）+ 对应 4 语种 `.aul2` | 只需要全套脚本与核心图形引擎、暂不装其他 8 个原生引擎的轻量剪辑用户 |
| **`Aul2Box_Studio_v1.0.0.au2pkg.zip`** | 全部 9 个 `.aux2` + `aul2box_core.mod2` + `aul2box.lua` + `@Aul2Box_Shader.anm2` + 7 个插件伴生脚本 + 对应 4 语种 `.aul2` | 偏重使用原生硬件插件（3D/AI/光流/音频/调色/矢量）且想保持脚本菜单精简的进阶用户 |
| **`Aul2Box_PerfOpt_v1.0.0.au2pkg.zip`** | `PerfOpt.aux2` + `aul2box.lua` + `PerfOpt_ProfilerHUD.anm2` + `Plugin/PerfOpt/Tools/perfopt_cli.py` + 4 语种 `PerfOpt.aul2` | 仅需零 Hook 性能加速滤镜、实时性能监控面板与脚本审计工具的用户 |

> **4 语种自动本地化**：`Language\` 内置 **`Default`（日语基准）、`简体中文`、`English`、`한국어`** 4 套差分 `.aul2` 语言包（每语种覆盖 `Aul2Box_Pack`、`Aul2Box_Plugins`、`ExEdit_Plus`、`GfxCore`、`PerfOpt` 5 份）。当 AviUtl2 界面语言切换时，全部脚本名、参数名、工具提示、插件菜单与停靠窗自动同步切换，无需任何手工合并。
>
> **示例工程与 VS Code LuaLS**：安装完成后，可直接用 AviUtl2 打开 [`Examples/01_2D_MotionGraphics_Showcase.aup2`](../../Examples/01_2D_MotionGraphics_Showcase.aup2)、[`Examples/02_HDR_Cinema_Color_Lighting.aup2`](../../Examples/02_HDR_Cinema_Color_Lighting.aup2) 或 [`Examples/03_3D_Particles_Voxel_Audio.aup2`](../../Examples/03_3D_Particles_Voxel_Audio.aup2) 体验预设时间轴；在 VS Code 打开仓库即可通过根目录 `.luarc.json` 自动启用 `Tools/LuaLS/` 智能补全。

### 2.3 周更免疫与运行时隔离设计

Aul2Box 经过专门的 ABI、D3D11 管线与运行时隔离设计，确保与 AviUtl2 宿主高频更新及各类第三方输入/输出/滤镜插件长期稳定运行：

1. **零二进制 Hook**：全套件 0 Detours、0 内存补丁、0 硬编码偏移，不劫持宿主或其它插件的导入表与消息循环。
2. **静态 `/MT` 运行库隔离**：不依赖外部 `vcruntime140.dll` / `msvcp140.dll`，彻底杜绝 C++ 运行库版本冲突。
3. **系统 DLL 安全加载**：DirectML / DirectWrite / DXGI 等可选系统库均严格使用 `LOAD_LIBRARY_SEARCH_SYSTEM32` 加载，不劫持插件目录中的同名字体或多媒体库。
4. **完整 D3D11 状态保护 (`D3D11StateGuard`)**：全部 8 个 GPU 插件在 `proc_video` 入口/出口完整保存并还原 IA/VS/PS/CS/RS/OM 管线状态，绝不调用破坏性的 `ClearState()`，不会干扰宿主 ROV OIT 混合或外部 GPU 帧管线。
5. **导出期协同避让**：当 AviUtl2 进入视频导出阶段（`is_saving == true`），`PerfOpt` 自动暂停后台异步预热线程，避免在导出期间争夺显存带宽与 CPU 核心；收到宿主「清除缓存」指令时通过 `on_clear_cache` 立即释放临时显存池。

### 2.4 AviUtl1 保留版 (`_Aul2Box_AviUtl1`) 说明

工作区同级的 `_Aul2Box_AviUtl1\` 目录为面向经典 **AviUtl 1.10 + ExEdit 0.92 (32 位 / Lua 5.1 / Shift-JIS CP932)** 用户的算法优化与缺陷修复保留版：
- 保持与原版一致的 **844 个对应原版文件结构 + 纯 Lua 5.1 `mathlib.lua`**（共 845 个文件）。
- 全部 **467 份脚本**已通过真实 `lua.dll` (Lua 5.1.4) 语法与 CP932 编码校验，并修复了原版 `[さつき]\ANM_ssd\*` 中的 5 处正则表达式转义缺陷。
- 注意：`_Aul2Box_AviUtl1\` 仅供 AviUtl 1.10 使用，**请勿**将其与 `_Aul2Box_AviUtl2\` 混装在同一 AviUtl2 数据目录中。

### 2.5 干净卸载步骤

#### 方式 A：通过 AviUtl2 包管理器卸载（推荐）
1. 在 AviUtl2 菜单打开包管理列表，选择已安装的 `Aul2Box_*` 包执行卸载。
2. 由于 `package.ini` 声明了 `uninstallSubFolderFile=1`，且所有二进制的 `DllMain` 仅调用 `DisableThreadLibraryCalls`（绝不自锁 DLL 引用计数），重启 AviUtl2 后相关子目录会被干净移除。

#### 方式 B：手动彻底清理
1. 关闭 AviUtl2。
2. 在 `%AppData%`（`C:\ProgramData\aviutl2\` 或便携版 `<exe_dir>\data\`）中删除：
   - `Plugin\` 下的 `AudioKit\`、`ColorIO\`、`CompKit\`、`GfxCore\`、`Mesh3D\`、`ParticleFX\`、`PerfOpt\`、`SmartFX\`、`TextVec\`
   - `Script\` 下的 `aul2box.lua`、`aul2box_core.mod2`、`@Aul2Box_Shader.anm2`，以及 `[Aul2Box_Pack]\`、`[ExEdit_Plus]\`、`[ColorIO]\`、`[CompKit]\`、`[Mesh3D]\`、`[ParticleFX]\`、`[PerfOpt]\`、`[SmartFX]\`、`[TextVec]\`
   - `Language\` 下的 `{Default,简体中文,English,한국어}.{Aul2Box_Pack,Aul2Box_Plugins,ExEdit_Plus,GfxCore,PerfOpt}.aul2`
3. 启动 AviUtl2 即可恢复纯净环境。

---

## 3. 9 个原生 `.aux2` 插件详解与共享总线联动

### 3.1 总览表

| # | 插件路径 | 中文名称 | 内置 DXBC | 脚本模块名 | 伴生脚本 | 典型窗口 / 菜单 / I/O 入口 |
|---|---|---|---:|---|---|---|
| 1 | `Plugin\GfxCore\GfxCore.aux2` | 图形引擎 GPU 扩展 | 13 | `GfxCore_GPU` (10) | `[Aul2Box_Pack]`（`@2D間接光`/`@シネマ調色`/`@流体反応` 自动加速） | 2 个 HDR 滤镜 + 导出 `STBN` 蓝噪波与 `Aul2AovMeta` |
| 2 | `Plugin\PerfOpt\PerfOpt.aux2` | 性能优化核心扩展 | 16 | `PerfOpt` (16) | `[PerfOpt]\PerfOpt_ProfilerHUD.anm2` | 停靠窗「实时性能监控面板」（真 D3D11 GPU 时间戳 + DXGI `Trim()`）+ 时间轴审计 + 6 个高速滤镜 |
| 3 | `Plugin\AudioKit\AudioKit.aux2` | 原生音频 DSP 与 AMV 节拍自动化 | 0 (AVX2) | `AudioKit_Bridge` (5) | `B.soundregister()` / `live_bus()` | 实时 LUFS 停靠窗与 MIR 总线 + 8 段 EQ / O(1) 真峰值限制器 / FFT 卷积混响 / 频谱降噪 + 4 项 BPM 自动化 |
| 4 | `Plugin\Mesh3D\Mesh3D.aux2` | 硬件 D3D11 4×MSAA PBR 三维引擎 | 14 | `Mesh3D` (5) | `[Mesh3D]\Mesh3D_HardwarePBR.obj2` | 3D PBR 媒体对象（HDRI IBL / PCSS / Shadow Catcher / XeGTAO / 512 骨骼 + VMD + 形态键）+ 导出 `3D Depth`/`Normal` |
| 5 | `Plugin\SmartFX\SmartFX.aux2` | 零云端端侧 GPU AI 视觉枢纽 | 21 | `SmartFX` (9) | `[SmartFX]\SmartFX_NeuralFX.anm2` | 零拷贝 D3D11↔D3D12 DirectML + RVM / RIFE / SAM2 / LaMa / 4K 分块超分 + 导出 `Depth`/`Normal`/`Matte` |
| 6 | `Plugin\ParticleFX\ParticleFX.aux2` | GPU 百万粒子与 3D 体积光效引擎 | 22 | `ParticleFX` (6) | `[ParticleFX]\ParticleFX_GPU.obj2` | 百万基数排序粒子 + 深度碰撞、256² RGB 像素融解 MLS-MPM、体积云/火/雾；消费 `Depth` & `STBN` |
| 7 | `Plugin\CompKit\CompKit.aux2` | GPU 光流与影视级合成特效套件 | 34 | `CompKit` (13) | `[CompKit]\CompKit_ProFX.anm2` | McGuire RSMB、双向光流补帧、4 点平面追踪、多曲线 Roto、深度剥离 Z-Defocus、IBK、耀斑；导出 `Flow` |
| 8 | `Plugin\ColorIO\ColorIO.aux2` | ACES 2.0 调色、示波器与 HDR 读写 | 3 | `ColorIO` (8) | `[ColorIO]\ColorIO_ACES.anm2` | 停靠窗「视频示波器」+ ACES 2.0 / `.cube` 3D LUT + OpenEXR ZIP 压缩与多层 AOV / `.hdr` / `.pfm` HF64 读写 |
| 9 | `Plugin\TextVec\TextVec.aux2` | 原生 SVG/Lottie 与 MTSDF 字体引擎 | 8 | `TextVec` (6) | `[TextVec]\TextVec_Motion.obj2` | SVG2 / Lottie v2 拖放、竖排 CJK、COLRv1、LRU 图集、可变字体与 4 通道 MTSDF |

> 注：除 `AudioKit.aux2`（纯音频）外，其余 8 个 GPU 插件均额外注册了一个隐藏零拷贝调度桥接滤镜（`<Name>::Dispatch`，v2.1.10+ 自动隐藏于菜单），供配套脚本与用户自定义脚本无缝调用原生计算管线。

### 3.2 逐插件核心能力与入口详解

#### 1. `GfxCore.aux2`（图形引擎 GPU 扩展）
- **核心能力**：零拷贝 HDR D3D11 计算引擎，内置 Sannikov 2D Radiance Cascades 全局光照、Jimenez 13-Tap 6-Mip 抗闪烁辉光、MacCormack 2D 纳维-斯托克斯持久显存流体、JFA+1 精确欧氏 SDF、各向异性 Kuwahara 油画、7 波段柯西色散、AgX/PBR Neutral 色调映射及 16 槽位四面体 3D LUT。
- **滤镜入口**（菜单分类：`图形引擎`）：
  - `HDR 2D 全局光照` (`GfxCore HDR Radiance GI`)
  - `HDR 后期调色与辉光` (`GfxCore HDR Cinematic Post`)
- **配套脚本**：`Script\aul2box.lua` 中的 `B.gpu_dispatch()` 与 `[Aul2Box_Pack]` 中的 `@Aul2Box_Light.anm2 :: @2D間接光`、`@Aul2Box_Color.anm2 :: @シネマ調色`（GfxCore 电影后期预设）、`@Aul2Box_Lens.anm2 :: @流体反応` 均会自动优先接入 `GfxCore.aux2`。
- **总线产出**：导出 64×64×16 `R8_UNORM` 3D 时空蓝噪波纹理 (`GfxCore_GetStbnSRV`)。

#### 2. `PerfOpt.aux2`（性能优化核心扩展）
- **核心能力**：零 Hook 高速预编译 DXBC 日常滤镜、**真三缓冲 D3D11 硬件 GPU 时间戳（`Aul2GpuTimerRing`）**、**DXGI `Trim()` 主动显存回收**、1.2 KB 极小回读 GPU 亮度/包围盒/256 桶直方图规约、DXGI 显存与宿主内存实时治理、后台异步缓存预热与时间轴一键瓶颈审计。
- **窗口与菜单入口**：
  - 停靠面板：`表示` / 视图菜单 → **`实时性能监控面板`** (`PerfOpt Performance Monitor`)
  - 设置菜单：**`时间轴性能检查`** (`PerfOpt Audit Timeline`)
- **6 个日常零拷贝高速滤镜**（菜单分类：`性能优化`）：
  - `高速模糊` (`PerfOpt Fast Blur`，16×16 LDS 分离高斯 + Dual-Kawase)
  - `高速辉光` (`PerfOpt Fast Glow`，Karis 防闪烁软膝 HDR 辉光，支持宽银幕拉伸)
  - `高速描边与投影` (`PerfOpt Fast Outline & Shadow`，JFA+1 $O(\log N)$ 精确抗锯齿描边与阴影)
  - `高速缩放与锐化` (`PerfOpt Fast Resize & Anime4K`，Lanczos-3 / Catmull-Rom / Anime4K-v4 / FidelityFX CAS)
  - `高速色度抠像` (`PerfOpt Fast Oklab Chroma Key`，Oklab 感知均匀抠像 + 保亮度溢色消除)
  - `高速噪波与颗粒` (`PerfOpt Fast Noise & Grain`，OpenSimplex2S fBm + PCG/IGN HDR 胶片颗粒)
- **配套脚本与工具**：`Script\[PerfOpt]\PerfOpt_ProfilerHUD.anm2`、`Tools\perfopt_cli.py`。
- **总线中枢（v2.0）**：导出 `Aul2Box_BusRegisterPluginV2`、`PerfOpt_ReportGpuMetrics`、`PerfOpt_RegisterMemoryConsumer`、`PerfOpt_UnregisterMemoryConsumer` 与 `PerfOpt_ReportMetrics`。

#### 3. `AudioKit.aux2`（原生音频 DSP 与 AMV 节拍自动化）

**BPM 同步**的自动和指定图层模式跟随音频或视频片段。播放范围或无移动模式下，从素材起点按片段已播放时间和速度推算当前拍位。播放位置已有关键帧时，跟随宿主插值。Flux 跟随实际音头。

- **核心能力**：AVX2 优化 32-bit 浮点立体声实时处理器，涵盖 **8 段参数均衡与频谱倾斜**、**O(1) 4× 过采样真峰值前瞻限制器** + ITU-R BS.1770-4 响度、**FFT 分区卷积混响** + 8 通道 Hadamard FDN、**频谱降噪**、WSOLA 变调与人声提取/消音、**实时 LUFS 停靠窗与实时音频 MIR 总线（`AudioKit_GetLiveBus` / `live_bus()`）**，以及零依赖 WAV 节拍/BPM MIR 与可撤销时间轴自动化。
- **原生音频滤镜与停靠窗**（菜单分类：`音频处理`）：
  - `AudioKit 8 段参数均衡与频谱倾斜` (`AudioKit Parametric EQ & Tilt`)
  - `AudioKit 三段动态压缩与 LUFS 响度限制` (`AudioKit Dynamics & LUFS`，LR4 分频 + O(1) 真峰值限制)
  - `AudioKit 卷积与 Hadamard FDN 混响` (`AudioKit Hadamard FDN Reverb`，FFT 分区 IR 卷积 + 8 通道 FDN)
  - `AudioKit 变调、人声与频谱降噪` (`AudioKit Pitch & Vocal Tools`，WSOLA 变调 + 人声提取/消音 + 频谱降噪)
  - 实时 LUFS 停靠窗与 `AudioKit_GetLiveBus`（实时向插件与脚本发布 RMS/LUFS/低中高频/节拍/鼓点/BPM）
- **编辑菜单 & 对象右键菜单**（`音频处理` 组，全操作支持 AviUtl2 原生撤销 Undo）：
  - `音频处理: 自动检测 BPM 并设置网格`
  - `音频处理: 在时间轴自动标记节拍`
  - `音频处理: 自动标记底鼓/军鼓鼓点瞬态`
  - `音频处理: 按节拍自动为选中对象添加中间点/分段`
- **Lua 桥接**：`B.soundregister(...)` 与 `obj.module("AudioKit_Bridge")`（含 `live_bus()`）。

#### 4. `Mesh3D.aux2`（硬件 DirectX 11 4×MSAA PBR 三维引擎）
- **核心能力**：真硬件光栅化 D3D11 4×MSAA PBR 三维引擎（**14** 组内置 DXBC），支持加载外部 **`.glb` / `.gltf` / `.obj` / `.pmd` / `.pmx`** 及 5 种程序化几何体，内置 **HDRI IBL 环境光照**、**PCSS 变半影软阴影**、**Shadow Catcher 阴影捕手**、**XeGTAO 环境光遮蔽**、**512 骨骼蒙皮 / VMD 动作 / 形态键（Morph）**、各向异性 GGX、清漆层、薄膜干涉虹彩、AviUtl2 摄像机实时同步与交互式 3D Gizmo。
- **媒体对象入口**（添加对象 → `3D渲染`）：`Mesh3D PBR Model`。
- **配套脚本**：`Script\[Mesh3D]\Mesh3D_HardwarePBR.obj2`。
- **总线产出**：线性深度图 `R32_FLOAT` (`Mesh3D_GetLastDepthSRV`)、法线 (`Mesh3D_GetLastNormalSRV`) 与 `Aul2AovMeta` (`Aul2Box_GetAovMeta`)。

#### 5. `SmartFX.aux2`（零云端端侧 GPU AI 视觉处理枢纽）
- **核心能力**：**21** 组内置 DXBC 着色器 + **零拷贝 D3D11↔D3D12 DirectML GPU 互操作**，零云端上传即可本地推理 `.onnx` 模型。全面支持 **RVM** 循环视频抠像、**RIFE** 神经补帧、**SAM2** 提示分割、**LaMa** 擦除修复、**4K 分块超分**、Anime4K-v4、Depth Anything V2 / BiRefNet / MODNet 与 `inspect_model()` 模型探测。
- **GPU AI 滤镜与脚本能力**（菜单分类：`智能图像`）：
  - `SmartFX Anime4K-v4 超分辨率与线稿修复`（含 4K 分块 DirectML 超分）
  - `SmartFX 单目深度估计与 3D 重打光`
  - `SmartFX 智能前景抠像 (引导滤波 / RVM / SAM2)`
  - `SmartFX 联合非局部均值保边降噪`
  - 并通过 `SmartFX_NeuralFX.anm2` / `obj.module("SmartFX")` 提供 `prepare_frame_interp`（RIFE 补帧）与 `prepare_inpaint`（LaMa 物体擦除）
- **配套脚本**：`Script\[SmartFX]\SmartFX_NeuralFX.anm2`。
- **总线产出**：单目深度 (`SmartFX_GetLastDepthSRV`)、法线 (`SmartFX_GetLastNormalSRV`)、前景软遮罩 (`SmartFX_GetLastMatteSRV`) 与 `Aul2AovMeta`。

#### 6. `ParticleFX.aux2`（GPU 百万级粒子、GPU 2D MLS-MPM 与 3D 体积光效引擎）
- **核心能力**：基于 D3D11 Compute Shader（**22** 组内置 DXBC）的 **1,048,576 基数排序 GPU 粒子系统 + 深度缓冲碰撞**（3D 旋度场 + 4 种混沌吸引子）、**256² 网格 RGB 像素融解 GPU 2D MLS-MPM** 四材质连续体（液/果冻/雪/砂）、Nubis Perlin-Worley 3D 体积云海与黑体辐射体积火/爆炸/浓烟/深度丁达尔雾。
- **媒体对象与滤镜入口**（分类：`粒子烟云`）：`ParticleFX GPU 1M Particles`、`ParticleFX 3D Volumetric Clouds`、`ParticleFX 3D Volumetric Fire & Smoke`。
- **配套脚本**：`Script\[ParticleFX]\ParticleFX_GPU.obj2`。
- **总线消费**：读取 `Mesh3D`/`SmartFX` 共享深度实现粒子碰撞与体积遮蔽，读取 `GfxCore` STBN 蓝噪波消除光线步进条带。

#### 7. `CompKit.aux2`（GPU 光流与影视级合成特效套件）
- **核心能力**：4 级金字塔 GPU 双向光流引擎（**34** 组内置 DXBC 计算着色器），覆盖 **McGuire 分块最大速度 RSMB** 运动模糊、**双向遮挡感知光流补帧**与 Datamosh、**4 点平面单应性追踪器**、**多曲线交互式 `ANCHOR_HANDLE` 贝塞尔 Roto**、**深度剥离多边形/猫眼 Z-Defocus**、SVGF 时域降噪去闪烁、One-Euro 平面增稳、IBK 双遮罩抠像（Oklab 溢色消除 + 边缘扩展 + 光包裹）、多镜片 HDR 光学耀斑、SmartVector UV 与 Burt-Adelson 5 级拉普拉斯融合。
- **影视级合成滤镜**（菜单分类：`合成跟踪`）：`CompKit RSMB Motion Blur`、`CompKit Flow Retime & Datamosh`、`CompKit Temporal Denoise & Deflicker`、`CompKit Planar Stabilizer`（含 `prepare_planar_track` 4 点平面追踪）、`CompKit IBK Pro Chroma Keyer`、`CompKit Bezier Roto Mask`、`CompKit Optical Flares`、`CompKit Z-Defocus`。
- **配套脚本**：`Script\[CompKit]\CompKit_ProFX.anm2`。
- **总线产出与消费**：导出光流矢量场 (`CompKit_GetLastFlowSRV`) 与 `Aul2AovMeta`；Z-Defocus 消费深度与 STBN；拉普拉斯融合消费 `SmartFX` Matte。

##### Datamosh 运动故障

在「数字故障」里选「数字破损与压缩」→「Datamosh 运动故障」，再选「算法类型」。想要方块断裂时，在上一级选「Datamosh 宏块撕裂」。两种模式都处理已解码的画面，源文件保持不变。

- 用有运动的片段试「空间加权」「平均与累加」和「运动镜像」。前 3、5、10 或 15 帧平均处理的是运动向量。脚本跳帧时会尝试按视频播放位置读取上一帧。仅在尺寸一致时补入该帧。没有可用的上一帧时，从当前画面重新积累。勾选重置会持续显示原图，取消后恢复效果。
- 静态图片也可以用平移、旋转、缩放、随机块、方向扫掠和波形。降低「每帧恢复原图」能延长残影。「故障混合量」只影响最终显示，设为 0 时历史仍在更新。
- 用 Swap 把另一段视频的运动施加到当前物件。脚本的「运动图层」填其他图层编号，0 表示已合成的背景。独立原生滤镜直接使用背景。

#### 8. `ColorIO.aux2`（ACES 2.0 调色、GPU 示波器与原生 HDR 读写套件）
- **核心能力**：全线性 64-bit FP16 电影色彩管理工作流，涵盖 **ACES 2.0**、**`.cube` 3D LUT**（含共享 `ColorIO_GetLut3DSRV`）、10 种摄影机 Log/HDR IDT、Bradford 白平衡、三路 LGG、6 扇区曲线、7 种 ODT、4 路 LDS GPU 示波器，以及 **OpenEXR ZIP 压缩 + 多层 AOV**（`set_exr_aov_layer` / `list_exr_layers`）无损 HDR 编解码。
- **停靠窗口、滤镜与 I/O 入口**（分类：`调色与读写`）：停靠窗「视频示波器」(`ColorIO Video Scopes`)、滤镜 `ColorIO ACES & Log Grading` / `ColorIO GPU Scopes`、原生读写 `.exr`（Half/Float + ZIP/RLE + 多层 AOV）/ `.hdr` / `.pfm`（`HF64` 线性精度）。
- **配套脚本**：`Script\[ColorIO]\ColorIO_ACES.anm2`。

#### 9. `TextVec.aux2`（原生 SVG/Lottie 矢量与 MTSDF 可变字体引擎）
- **核心能力**：零外部依赖原生 **SVG2 与 Lottie v2 `.json`** 矢量动画解析器（4×MSAA + HDR 自发光 + Trim Paths + 流动虚线 + Wiggle + 路径偏移）、**竖排 CJK 排版**、**COLRv1** 彩色矢量字形、**LRU 字形图集**、DirectWrite 可变字体（`wght`/`wdth`/`slnt`）、解析 4 通道 MTSDF 文字及参数化 MG 形状图层。
- **3 个媒体对象与文件拖放入口**（添加对象 → `矢量与文字`）：`TextVec SVG & Lottie`、`TextVec Rich MTSDF Text`、`TextVec Shape Layer`，支持 `.svg` / Lottie `.json` 直接拖入时间轴。
- **配套脚本**：`Script\[TextVec]\TextVec_Motion.obj2`。

---

### 3.3 跨插件零拷贝共享显存总线 (`aul2box_bus`) 联动玩法

所有 `.aux2` 插件之间不采用硬链接，而是通过 `aul2box_bus.hpp` 的引用计数 `ScopedSrvRef` 在同一 `ID3D11Device` 上直接共享 GPU 纹理（**0 字节 PCIe 拷贝、0 显存重复分配**）：

```mermaid
flowchart LR
    Gfx["GfxCore.aux2<br/>STBN 64x64x16 蓝噪波"] -->|STBN SRV| Comp["CompKit.aux2<br/>Z-Defocus / 拉普拉斯融合"]
    Gfx -->|STBN SRV| Part["ParticleFX.aux2<br/>体积云 / 体积火 / 体积雾"]
    Mesh["Mesh3D.aux2<br/>4xMSAA PBR 场景"] -->|3D Depth SRV| Comp
    Mesh -->|3D Depth SRV| Part
    Smart["SmartFX.aux2<br/>单目深度 / 法线 / 抠像"] -->|AI Depth SRV| Comp
    Smart -->|AI Depth SRV| Part
    Smart -->|AI Matte SRV| Comp
    Comp -->|Flow SRV| Down["下游插件 / 第三方 C++ 插件"]
    Perf["PerfOpt.aux2<br/>协同显存治理与遥测总线"] -.->|压力水位回收回调| Color["ColorIO 等已注册消费者"]
```

**4 种推荐联动实战工作流**：

1. **3D 模型 / 实拍素材 → 物理景深散景 (`Mesh3D` / `SmartFX` → `CompKit Z-Defocus`)**
   - 在图层上添加 `Mesh3D PBR Model`（或对实拍视频添加 `SmartFX 单目深度估计与 3D 重打光`），随后在同一对象或上方滤镜对象叠加 `CompKit 共享深度 Z-Defocus 真实散景`。
   - 将 `Depth Source` 设为「自动」或指定 `Mesh3D`/`SmartFX` 共享深度，即可调节焦平面 `Focal Depth` 与光圈叶片数，获得真 3D 前后景虚化，无需手动导出灰度深度图。
2. **深度遮挡体积雾与丁达尔光束 (`Mesh3D` / `SmartFX` → `ParticleFX 3D Volumetric Fire & Smoke`)**
   - 先由 `Mesh3D` 或 `SmartFX` 产生场景深度，再叠加 `ParticleFX 3D 体积火焰、浓烟与丁达尔雾`（模式选体积雾/聚光光束并勾选 `Use SmartFX/Mesh3D Depth`）。
   - 体积雾会自动根据前景与背景深度进行正确遮挡与距离衰减，且自动读取 `GfxCore` 的时空蓝噪波 (`STBN`) 消除光线步进条带。
3. **AI 智能抠像 → 拉普拉斯多频段无缝合成 (`SmartFX Smart Matting` → `CompKit` 拉普拉斯融合)**
   - 在前景图层先运行 `SmartFX 智能前景抠像 (引导滤波)` 自动生成共享 `Matte SRV`，再通过 `CompKit.prepare_laplacian_blend`（`mask_mode=0` 优先使用总线 Matte）与背景图层执行 Burt-Adelson 5 级拉普拉斯多频段融合，消除生硬扣边色差。
4. **全链路 HDR 调色与实时示波器监看 (`Mesh3D`/`ParticleFX`/`GfxCore` → `ColorIO`)**
   - 上游特效选择 `Linear HDR` 直通输出保留 >1.0 高光能量，在顶层滤镜对象添加 `ColorIO ACES 2.0 与电影 Log 调色` 做统一 AgX / ACES 2.0 电影映射，并在末尾加 `ColorIO 实时 GPU 示波器采集` 驱动停靠窗「视频示波器」实时监看波形与色域。

---

### 3.4 RTX 5090 实测参考性能

以下数据均在 **NVIDIA GeForce RTX 5090 / 24-Thread x64**（Hardware D3D11 Feature Level `11_1`，Debug Layer 开启）实测取得：

| 插件 / 模块与测试负载 | 分辨率 / 规模 | 实测耗时 | 参考等效帧率 / 精度 |
|---|---|---:|---|
| `PerfOpt.aux2` FidelityFX CAS (18×18 LDS HDR) | 1920×1080 FP16 | **0.070 ms/frame** | >14,000 FPS，0 NaN/Inf |
| `GfxCore.aux2` Jimenez 13-Tap 6-Mip Bloom | 1920×1080 FP16 | **0.150 ms/frame** | ~6,667 FPS，0 NaN/Inf |
| `Mesh3D.aux2` 4×MSAA PBR + 2048² 软阴影 | 1920×1080 FP16 | **0.154 ms/frame** | **6,499 FPS**（相对 CPU 134 ms 提速 ~871×） |
| `ColorIO.aux2` 4 路 LDS GPU 示波器（含 116 KB 回读） | 1920×1080 stride=1 | **0.220 ms/frame** | 4,545 FPS（全像素 2,073,600 px 统计） |
| `CompKit.aux2` Burt-Adelson 5 级拉普拉斯融合 | 1920×1080 FP16 | **0.309 ms/frame** | **3,240 FPS** |
| `SmartFX.aux2` 单目深度 + MS-GGX + WRS 重打光 | 1920×1080 FP16 | **0.341 ms/frame** | **2,936 FPS** |
| `ParticleFX.aux2` GPU 粒子系统（262,144 粒子） | 1920×1080 FP16 | **0.481 ms/frame** | **2,079 FPS** |
| `CompKit.aux2` 4 级 GPU 光流 + RSMB 运动模糊 | 1920×1080 FP16 | **0.572 ms/frame** | **1,750 FPS** |
| `ParticleFX.aux2` GPU 粒子系统（1,048,576 / 1M 粒子） | 1920×1080 FP16 | **1.016 ms/frame** | **984 FPS**，0 NaN/Inf |
| `ParticleFX.aux2` GPU 2D MLS-MPM（65,536 Snow SVD 粒子） | 128×128 网格 / 1080p | **1.479 ms/frame** | **676 FPS**，0 NaN/Inf |
| `ParticleFX.aux2` 3D 体积云（48 步光线步进） | 1920×1080 FP16 | **3.449 ms/frame** | 290 FPS |
| `aul2box_core.mod2` 屏蔽泊松精确 2D DCT-II | 64×64 / 97×63 | **0.339 ms / 0.832 ms** | 无缝偏移误差 `0` |
| `aul2box_core.mod2` 3D PGA 马达 AVX2 批量变换 | 10,000 点 | **0.600 ms** | 等距误差 `2.9e-6` |
| `aul2box_core.mod2` CPU 2D MLS-MPM（AVX2） | 16,380 粒子 × 8 子步 | **13.08 ms/frame** | 63/63 核心单元测试全通过 |
| `AudioKit.aux2` DSP + 节拍 MIR（AVX2） | 48 kHz 立体声 | 实时零掉帧 | BS.1770-4 `-19.993 LUFS`（目标 `-20.0`），LR4 纹波 `< 0.028 dB`，120 BPM 帧误差 `0` |

---

## 4. 全部 38 个用户脚本速查手册（257 项：含 26 个 `@Aul2Box_*` / 195 个 `@` 子脚本）

全部 **38 个用户脚本**（**257** 个可选 Script2 项目 / **268** 个总效果键，另含 1 份隐藏公共着色器库 `Script/@Aul2Box_Shader.anm2`，共 **39 份 Script2 文件、331 个内嵌 HLSL 5.0 着色器 = 326 `ps_5_0` + 5 `cs_5_0`**，叠加上 9 大插件 **136** 组预编译 DXBC 共 **467** 组 GPU 着色器）收敛为 3 大清爽套件（原全部独立旗舰 HDR / GPU / 物理 / MIR 引擎已全部吸收进 `[Aul2Box_Pack]`，通过 `--select` + `--group@` + `--hide@` 动态 UI 一站调度，零双菜单冗余、零能力折损）：
- **`[Aul2Box_Pack]\`**：**26 个 `@Aul2Box_*` 多节精炼包 / 195 个「核心引擎 + 预设」统一 `@Section` 子脚本**（16 `.anm2` / **139** 节、7 `.obj2` / **41** 节、1 `.scn2` / **6** 节、1 `.cam2` / **4** 节、1 `.tra2` / **5** 节），以精炼日语 `@` 节名与短控件标签为基准，配合 20 份 4 语种 `.aul2` 实时翻译。
- **`[ExEdit_Plus]\`**：**5 个扩展编辑补全套件**（共 **55 个经典子脚本**）。
- **原生插件伴生脚本**：**7 个**（4 `.anm2` + 3 `.obj2`）。

### 4.0 明星实战管线亮点

1. **万象粒子** (`@Aul2Box_Particle.anm2`)
   - 在「修饰器组合」中直接启用需要的项目。新建物件默认持续发射当前物件贴图。
   - 「寿命曲线模式」可直接选动态预设。要单独控制出生、中段、消失时的大小、不透明度、速度和自转，可在本体前添加「万象粒子 · 生命周期与作用力」。[详细步骤](PARTICLE_ANIMATION.md) · [按空间场联动](EFFECT_FIELD_AUDIT.md#空间场与流体场)
   - 「粒子间作用力与碰撞 → 作用方式」提供相互吸引、相互排斥和近斥远吸。要在接触时弹开，选带「＋碰撞」的模式。只调整作用力时，在紧挨本体前的「万象粒子 · 生命周期与作用力」中将生命周期预设设为「不附加变化」，勾选「自定义范围与强度」。
   - 旧工程的外接修饰器按以下顺序读取。**`@発生パス`**（格子/球面/环/线/螺旋/心形）→ **`@寿命と表裏`**（缩放曲线/淡入淡出/表里翻转）→ **`@回転と向`**（3D 旋转/公告板/朝向速度）→ **`@風と乱流`**（重力/风/3D Curl 旋度/涡流/阻尼）→ **`@集結と引力`**（锚点吸引/排斥/漏斗聚集）→ **`@衝突バウンド`**（地面/侧壁/球体碰撞弹跳）→ **`@変色と音`**（Oklab 变色/跨层色总线/音频联动）→ **`@軌跡と線`**（丝带拖尾/邻域 Plexus 连线）→ **`@粒子分裂`**（空中/碰撞分裂、圆周球面公转与摇晃跳跃）→ **`@粒子素材`**（文字拆解/文件夹连番/格子切图/正多面体/玻璃水滴）→ **`@粒子衛星`**（卫星浮游炮/行星同心环/螺旋卫星）→ **`@粒子時間場`**（LFO 时间伸缩/加减速曲线/冻结窗/逆行脉冲）——最后挂载 **`@粒子出力`**（子动画/深度排序/混合模式/统一批绘制）一帧渲染完毕！全部数据经 `_G._AUL2_BUS.particle_pipe`（`B.bus.particle_pipe`）零 GC 传递。另内置独立 **`@粒子化崩解`**（像素爆散/Voronoi 玻璃碎散/MLS-MPM 四材质崩解）与 **`@格子粒子`**。
2. **零拷贝 GPU 亮度图保存 → 统一网点镂空与多边形遮罩引擎（`@Aul2Box_Mask.anm2`）**：
   - 在遮罩驱动图层上添加 **`@輝度マップ保存`**（选槽位 `1..16` 与通道：亮度/透明/R/G/B，可勾选「隐藏原图」），以零拷贝 `obj.copybuffer` 写入 `cache:aul2_luma_1..16` 并通过 `B.bus.set_luma` 发布元信息；
   - 在目标图层添加统一 **`@ハーフトーン抜`**，一键切换 **8 种 `fwidth` 解析抗锯齿网点镂空**（直连 `cache:aul2_luma_N` 到 `t1`、0 次 CPU 回读）、**5 形状多角马赛克遮罩**（支持亮度图驱动）与 **3–16 顶点多边形局部特效**！亮度槽同样可直接驱动 **`@図形マスク`** 与 **`@輝度伸縮光`**。
3. **统一画素 3D 展开、HDR GI/耀斑/电影调色、镜头散景/动感模糊与可视化贝塞尔曲线**：
   - **`@画素3D展開`**（`@Aul2Box_PixelCloud.anm2`）统一整合 6 面光照体素（HSLAUVWR + 6 形态 + Plexus）、3D 碎片散落、复古 2.5D 立体与多层立体挤出（`extrude_3d`）；
   - **`@2D間接光`**（完整 GfxCore Radiance Cascades GI + JFA SDF + 2.5D GTAO）、**`@光学フレア`**（光学镜头耀斑 / 宽银幕光条 / 2.5D PBR 法线重打光与虹彩 / 辉光重打光 / 棱镜光环）与 **`@3D光源` → `@3D材質光`**（`@Aul2Box_Light.anm2`）统一光影管线，并搭配 **`@シネマ調色`**（AgX / GfxCore 电影后期 / 经典 RGB / 单色双色调 / Kuwahara）、**`@レンズボケ`**（薄透镜 / 摄像机深度景深 / 移轴 / 深度图）与 **`@動感ブラー`**（方向 / 放射 / 旋转 / 自动速度追随 / 单侧）；
   - **`@ベジェ軌道` → `@ベジェ速度`**（`@Aul2Box_Spline.obj2` → `@Aul2Box_Ease.tra2`）将可视化多段贝塞尔轨道编辑器直接接入 $10^{-15}$ Newton-Raphson 精确轨道缓动槽。
4. **统一随机触发滤镜（`@ランダムフィルタ`）、单脚本木偶钉（`@パペット`）与跨层取色总线（`@色取得`）**：
   - **`@Aul2Box_Stylize.anm2 :: @ランダムフィルタ`**：双阈值 + 切换间隔统一引擎，6 套动态预设涵盖随机光栅、随机色移、Twitch 抽动、默认 `自動鏡` 防黑边随机条带、随机明灭缩放与自定义阈值；
   - **`@Aul2Box_Lens.anm2 :: @パペット`**：2–12 个交互锚点钉、刚性权重、深度叠加排序与刚体/相似/弹性 MLS 变形（原生/GPU 双核）；
   - **`@Aul2Box_PixelCloud.anm2 :: @色取得`**：1–8 锚点取色与 Oklab K-Means++ 色板提取，经 `_G._AUL2_BUS.colors[1..16]` 跨层联动再着色、`@シネマ調色`、`@TA空間場` 与 `@変色と音`。

---

### 4.1 动画效果 / 滤镜（`.anm2`，共 21 个文件）

#### A. `[Aul2Box_Pack]` 16 个 `@Aul2Box_*.anm2` 文件 / 139 个统一预设驱动 `@Section` 子脚本

> 说明：表中列出 AviUtl2 源码中的规范 `@Section` 节名、中文含义与主要内置预设/模式；加载 `简体中文.Aul2Box_Pack.aul2` 后界面自动中文化，且统一引擎均以 `--select` + `--group@` + `--hide@` 动态折叠非当前预设参数。

| # | 脚本文件与菜单分组 | `@Section` 节名（规范名） | 中文功能说明与内置预设/模式 |
|---:|---|---|---|
| 1 | `@Aul2Box_Audio.anm2`<br/>`Aul2Box\音連動`（3 节） | `@音リアクト` | 音乐驱动变形/发光：84 音阶 CQT / 12 音高 / 鼓点瞬态 / 3 频段 + 二阶弹簧 + XY 伸缩、方向模糊、HDR 辉光与 7 波段色散 |
| | | `@音声バス` | 音频总线发布器：提取 6 项 MIR 指标发布至 `_G._AUL2_BUS.audio`，驱动轨道/粒子/其他图层 |
| | | `@画像波形` | 图像纹理音频频谱：自图层 UV 切分 2D 块状 VU / 3D 立体柱 / 3D 圆柱卷轴音频频谱 |
| 2 | `@Aul2Box_Blur.anm2`<br/>`Aul2Box\ぼかし`（8 节） | `@抗閃光発光` | 抗闪烁 HDR 辉光：Jimenez 13-Tap 发光 / Dual-Kawase Karis 辉光 |
| | | `@CAS鮮鋭化` | AMD FidelityFX CAS 对比度自适应锐化 |
| | | `@光条星芒` | 多光束衍射星芒闪耀（含分光色差边缘） |
| | | **`@レンズボケ`** | **统一镜头散景与景深**：薄透镜散景（圆/5–9 边形光圈、线性高斯）/ 3D 摄像机深度景深（焦点平面/球面、距离淡出与深度雾）/ 移轴 / 深度图散景 |
| | | **`@動感ブラー`** | **统一动感运动模糊**：方向 / 放射 / 旋转（含旋涡与硬涂抹）/ 自动速度追随（XY/Z/RZ 轨迹速度 + 速度联动色差）/ 单侧拖尾彗星模糊 |
| | | `@エッジ保持` | 保边与散射滤波：双边滤波 / 导向滤波 / 中值滤波 / 随机散射（方向/旋转/放射/像素扩散）/ Kuwahara 油画 / 保边锐化 |
| | | `@畳み込み核` | 8 种 3×3 与 5×5 卷积核预设（锐化/轮廓/浮雕/平滑/高通/强调/一阶与二阶微分） |
| | | `@領域内処理` | 严格保 Alpha 轮廓的区域内模糊/马赛克 & 四顶点锚点透视马赛克/局部模糊 |
| 3 | `@Aul2Box_Color.anm2`<br/>`Aul2Box\色調補正`（10 节） | **`@シネマ調色`** | **统一电影调色与经典色阶**：AgX/Oklab 电影调色（6 种色调映射）/ GfxCore 电影后期（Bloom、7 波段色散、LUT）/ 经典 RGB 加减叠与 16 种色阶预设 + 色总线 / 单色·双色调 / 各向异性 Kuwahara 油画与颗粒 |
| | | `@グラデ地図` | 多点 Oklab 渐变映射、阶梯色调分离、三/四色调、色彩循环（Colorama）与 2D 空间渐变（线性/放射/圆锥/四角/彩虹） |
| | | `@3DLUT` | 3D `.cube` 四面体 LUT、3 套内置电影 LUT（青橙/银盐/霓虹）与 Wasserstein 参考图迁色 |
| | | `@減色と形態` | 减色量化（GPU/Wu/K-Means++）+ 形态学（膨胀/腐蚀/开/闭/梯度/白帽/黑帽）+ 自适应二值化 |
| | | `@ディザ二値` | 11 种抖动与二值化：IGN / R2 / Bayer / 4 核误差扩散 / 大津 / 固定 / STBN / Kittler 最小误差 / 均值 / 比例 / 噪波二值（含 RGB/RGBA 独立通道与擦除进度） |
| | | `@ハレーション` | 双层物理胶片红晕光晕（Halation） |
| | | `@階調カーブ` | 色调曲线套件：5 点单调样条曲线 / 图像驱动曲线 / 扩展对比度 / 数值伽马 / 金属反相 / 抛物线霓虹 |
| | | `@色域ミキサ` | 色域与通道混合：3×4 RGB 矩阵 / 6 轴黑白 / 特定色域转换 / 通道互换（RGB/A/亮度/HSV）/ 频带阈值 / 基准色变换 |
| | | `@自動補正` | 自动曝光与直方图校正：FFI 256 级 CDF 直方图均衡 / 空间遮罩暗部高光还原 / 照明均匀化去偏置 / 3 种颗粒粒状化 |
| | | `@環境馴染み` | 环境色自动融合：背景帧自动同化（变色龙 Oklab 融合）、跨层总线同步与自动逆光光包裹（Light Wrap） |
| 4 | `@Aul2Box_Fracture.anm2`<br/>`Aul2Box\破壊分割`（5 节） | `@ガラス破砕` | Voronoi 径向物理碎裂 / 裂纹玻璃折射 |
| | | `@斬撃カット` | 一刀斩击闪光 + 平行 / 放射 / 乱角 / 同心圆环（圆/方/六角/星）/ 多轴乱格子切片（含 3D 厚度与边缘轮廓光） |
| | | `@ジグソー` | 4 段 C1 三次贝塞尔平滑咬合拼图碎散、GPU 像素级刻痕倒角、3D 纸板厚边与多方向时差重组 |
| | | `@ドミノ倒壊` | 横/纵多米诺连锁倒塌 + 下/上/中心波纹/斜向崩落停止 + 6 面 3D 块状厚度挤出 |
| | | `@燃焼と溶解` | 黑体辐射 HDR 燃烧 / 流体滴落融解 / 4 或 8 邻域连通域（CCL）自动拆散 |
| 5 | `@Aul2Box_LayerBus.anm2`<br/>`Aul2Box\レイヤ連携`（13 节） | `@残像遅延` | 最高 64 段多帧历史残像与 8-DOF 三维轨道回声（Oklab 双色渐变、随机抖动、反向绘制） |
| | | `@共有バッファ` | 跨图层图像缓冲保存 / 读取 / 7 种混合合成 / 多画面画中画 PiP |
| | | `@ボーンIK` | 2D/3D 骨骼链与 FABRIK 逆运动学（定义+显示 / 仅定义 / 子图层追随） |
| | | `@疑似グループ` | 伪编组变换总线（父层发送 / 子层延迟跟随与四元数公转） |
| | | `@視差配置` | 深度联动多平面视差排布（自动补偿表观大小） |
| | | `@前フレーム差` | 前后帧运动差分提取（亮度/RGB/感知/彩度差 → 动作提取/黑白遮罩/霓虹光/热力图） |
| | | `@個別遅延` | 逐字/个别对象 10-DOF 关键帧延迟（6 种触发顺序、自动时长补偿、周期时间波动与因果物理弹簧超调） |
| | | `@レイヤ連結線` | 跨图层与个别对象 2D/3D 连接线、贝塞尔曲线、圆弧与星座连线网 |
| | | `@2D投影追従` | 3D→2D 摄像机透视投影 HUD 跟随总线与摄像机视线目标同步 |
| | | `@範囲変化` | 跨图层与个别对象放射近接范围场变化（排斥 / 吸引 / 手动曲线） |
| | | `@バス追従配置` | 总线追踪排布：表格单元格自动入格（联动 `@テーブル罫線` 单元格总线，支持缩放填充与内边距）与锯齿笔迹先端追踪（联动 `@塗りと焦げ` 笔尖总线与切线朝向旋转） |
| | | `@レイヤ連動駆動` | 图层联动驱动：运动学状态记录（坐标/速度/加速度/旋转/缩放/不透明度）、目标属性与滤镜驱动（模糊/发光/马赛克）、音频频段驱动与镜像对称父子 |
| | | `@座標レイアウト槽` | 坐标布局总线槽：个别对象坐标布局快照与重排变形（`_G._AUL2_BUS.layout_slots`，支持顺序/随机/移位/属性继承）与跨层全变换参数收发（`param_slots`） |
| 6 | `@Aul2Box_Layout3D.anm2`<br/>`Aul2Box\3D配置`（7 节） | `@3D配列` | 7 种 3D 阵列：Fibonacci 黄金角球面 / 经纬球面 / 多边轨道 / 多角柱 UV / 3D 立方网格 / 阶梯圆环 / 双重球面 |
| | | `@3D螺旋軌道` | PGA 马达 ScLERP 螺旋插值 / Bishop RMF 曲线轨道 / 等弧长 3D 螺旋 |
| | | `@3D貼付立体` | 图层贴附 3D 几何体：立方体 / 球体 / 圆柱 / 圆锥 / 圆环 / 360° 全景天球 |
| | | `@追従目標点` | 将当前图层 3D 坐标发布至摄像机自动追随总线（`B.bus.set_target`） |
| | | `@ベジェ移動` | 二次/三次/多段 3D 贝塞尔锚点移动（等弧长匀速、切线朝向与 TA 沿曲线排列文字） |
| | | `@連番配列` | 相位差视频与序列帧实例化 3D 阵列（网格 / 圆形 / 随机散落 / 球状排布） |
| | | `@3D円軌道` | 单层 X/Y/Z 轴 3D 圆轨道排布与多角柱/圆筒/球面多 UV 贴图映射 |
| 7 | `@Aul2Box_Lens.anm2`<br/>`Aul2Box\レンズ変形`（11 节） | **`@パペット`** | **极简 1 脚本木偶钉变形**（2–12 交互钉、刚性权重、深度叠加排序、自动/手动刚体/相似/弹性 MLS、原生/GPU 双核） |
| | | `@レンズ歪み` | Brown-Conrady 畸变 / Kannala-Brandt 鱼眼 / 光学畸变校正 / 极坐标 + 5 种重采样（含 EWA）+ 7 波段色散与暗角 |
| | | `@四点透視` | DLT 四点透视单应变换（支持 EWA 抗锯齿与 4 种边缘处理） |
| | | `@等角変形` | 解析 `SampleGrad` 共形变形：莫比乌斯变换 / Droste 德罗斯特螺旋 / 庞加莱双曲圆盘 |
| | | `@タイル配置` | AE 动态拼贴（Motion Tile）与四向无缝镜像 |
| | | **`@光学波紋`** | **11 种光学波纹与湍流变形**：捏合 / 果冻晃动 / 波纹 495 / 曲面卷绕 / 卷轴 / 光学迷彩 / 背景折射玻璃球 / 猫眼散景 / 惯性震动 / 3 源共享槽 UV 置换 / **湍流扭曲**（`乱流ワープ`：Bridson SDF 旋度、OpenSimplex2S、Perlin-Worley/Voronoi、Gabor/Phasor、液化、POM 与解析卷页） |
| | | `@伸縮と変形` | 四边独立伸缩 / GPU 旋转万花筒 / 3D 蝴蝶振翅 / 音频多边形变形 / GPU 360° 全方位镜像 |
| | | `@風揺れ布` | 摆锤风吹摇曳+横向重复 / 四边固定 3D Simplex-fBm 旗帜飘动（带法线光照）/ GPU 网格摇曳 |
| | | `@画像モーフ` | 双向 MLS 2D 图像形变（Morph）/ 多边形网格 3D 变形 / GPU 多边形边界果冻弹性晃动 |
| | | `@輝度伸縮光` | GPU HLSL 亮度驱动放射伸缩挤出 + 体积光之壁投影（支持亮度图总线联动） |
| | | **`@流体反応`** | **2D MacCormack 纳维-斯托克斯流体烟墨与 Gray-Scott 反应扩散**（4 求解器：自动 GPU→CPU→HLSL / 确定性 CPU / HLSL 流体 / 反应扩散，4 轨道发射源、墨水/速度/涡度视图与轮廓障碍） |
| 8 | `@Aul2Box_Light.anm2`<br/>`Aul2Box\光とGI`（6 节） | **`@2D間接光`** | **完整 GfxCore GPU 2D Radiance Cascades 全局光照 + JFA SDF 遮蔽**（自动 GPU→HLSL、4 种合成、前发光、AgX）与 2.5D 地平线环境光遮蔽（GTAO） |
| | | `@体積光線` | 体积丁达尔耶稣光 / 水面波动焦散光纹 |
| | | `@プラズマ弧` | SDF 轮廓等离子体与电击能量弧 |
| | | **`@光学フレア`** | **统一光学耀斑与 2.5D PBR 重打光**：光学镜头耀斑（多镜片/单元素）/ 宽银幕光条 / 2.5D 法线 PBR 重打光与虹彩、SSR / 辉光重打光 / 棱镜光环 |
| | | `@3D光源` | 共享 3D 多灯光源总线发布器（`_G._AUL2_BUS.lights3d`：点光源 / 平行光 / 体积聚光灯锥可视化） |
| | | `@3D材質光` | 共享 3D 光源总线联动着色：Blinn-Phong / GGX 物理高光、3D 玻璃折射、阴影着色与法线视图 |
| 9 | `@Aul2Box_Mask.anm2`<br/>`Aul2Box\マスク合成`（11 节） | **`@輝度マップ保存`** | **零拷贝 GPU 亮度/遮罩图保存**（将亮度/Alpha/R/G/B 存入 `cache:aul2_luma_1..16`） |
| | | **`@ハーフトーン抜`** | **统一网点镂空与多边形遮罩引擎**：8 形状解析 `fwidth` 网点 Alpha 镂空（保存亮度 `t1` 零拷贝）/ 5 形状多角马赛克遮罩（含亮度图驱动）/ 3–16 顶点任意多边形局部特效（马赛克/模糊/着色/发光/轮廓/切出/3D 抠出） |
| | | `@図形マスク` | 8 种解析图形遮罩：圆角矩形 / 网格 / 马赛克 / 斜条带 / 多角星 / 波形 / 噪波 / 保存亮度槽 |
| | | `@高度合成` | 42 种 HDR（sRGB/Linear/Oklab）高级混合模式 + 直接叠加、5 种 Alpha 裁切与 Alpha 净化/去溢色/抠像 |
| | | `@多帯域融合` | Burt-Adelson 拉普拉斯多频段融合 / 屏蔽泊松（Screened Poisson）无缝克隆 |
| | | `@影とリム光` | 长投影 / 面积光锥形软影 / 真内阴影 / 2D 边缘轮廓光 / 影与光组合 / 镂空描边 / JFA SDF 描边 / 新拟态（凸起/凹陷）/ 跨层抠出描边 / 缩放描边 |
| | | `@解析ワイプ` | 5 种解析擦除：时钟 / 放射百叶窗 / 扇形 / 斜向 / 亮度擦除 |
| | | `@特殊クリップ` | 8 种特殊裁切：单侧羽化 / 锯齿圆 / 三角切角 / 斜三角 / 缺口切槽 / 反转斜切 / 强化斜切 / 四点变形裁切 |
| | | `@筆跡マスク` | 最多 16 控制点样条笔迹画刷遮罩（渐进绘制、可变粗细、羽化、显现/擦除/轨迹涂色） |
| | | `@背景差分抜` | GPU HLSL 背景差分色度/亮度抠像（首帧自动采样 / 共享槽 / 下层画面、RGB/Oklab/色度/亮度度量、去溢色与遮罩输出） |
| | | `@滑らか縁取` | GPU 解析 SDF 光滑融球多层描边、双色渐变边框与内外发光 |
| 10 | `@Aul2Box_Motion.anm2`<br/>`Aul2Box\動き演出`（15 节） | `@定番登場` | 5 种经典动态入退场：TV 开关机 / 弹性入场 / 伸缩入场 / 分割入场 / 抽帧卡顿 |
| | | `@カード折紙` | 卡片正反面翻转 / 折纸折叠 / 滑动切入 / Twitch 脉冲 / 3D 翻页 / 虹膜快门 |
| | | `@展開と立方` | 长方体展开 / 魔方旋转 / 消失点透视空间 / 螺旋扭曲器 |
| | | `@複製配列` | Repeater 阵列（直线/放射/网格/3D 螺旋/伸缩分割/波形复制/3D 重复阵列） |
| | | `@枠と輪郭` | 区域装饰框（4 样式）/ GPU SDF 轮廓线 / `marching_squares` 轮廓追踪描线 |
| | | `@塗りと焦げ` | 锯齿涂抹 / 分裂 / 倾倒填充 / 气场能量释放 / 胶片灼烧 |
| | | `@硝子と斜影` | 背景透视 Aero 磨砂玻璃 / 自画面磨砂玻璃 / 斜线排线投影 |
| | | `@分割登場` | 4 种分割入退场（切片 / 3D 旋转 / 方块格子 / 明灭 × 5 触发顺序） |
| | | `@スライド切替` | 多层时差色块与图像擦除切换（直线条带 / 圆多角 / 扇幕 / 斜楔 / 滑棒） |
| | | `@動的グリッド` | 递归 2D BSP 蒙德里安/便当网格、1D 弹性伸缩自动排布与图像 BSP 分割 |
| | | `@巻物と渦3D` | 3D 阿基米德螺旋卷轴 / 双开 3D 门 / 3D 漩涡漏斗网格变形 |
| | | `@周回と軌道` | 圆周运动 / 多重随机旋转 / CR 随机轨道 / 层间同步多层震动 / 9 切片路径变形 / 3D 轨迹带贴附 |
| | | `@パズル組替` | 15 拼图与 10 种网格重组 / 扁平几何图形爆发 / 多层几何菱形转场 |
| | | `@弾幕と追向` | 放射碰壁反弹弹幕 / 多波环形弹幕 / BPM 格子明灭 / 按移动矢量自动朝向运动方向 |
| | | `@Trackingライン適用` | Tracking 追踪线应用：2–16 锚点 Easy 轨迹线、读取 `@Trackingライン` 共享总线的线轨追随与前后多份复制、跨层运动轨迹排布 |
| 11 | `@Aul2Box_Particle.anm2`<br/>`Aul2Box\粒子`（18 节） | **万象粒子** (`@粒子本体`) | 万象粒子 · 生命周期与作用力 (`@万象粒子の寿命`) |
| | | `@発生パス` | 粒子发射路径修饰器（网格 / 球面 / 圆环 / 直线 / 螺旋 / 心形） |
| | | `@寿命と表裏` | 粒子寿命缩放曲线（直线/减速/山形/弹性）、淡入淡出与前后表里翻转 |
| | | `@回転と向` | 粒子 3D 旋转、公告板朝向镜头、沿速度方向对齐、固定角度 |
| | | `@風と乱流` | 重力、定向风、3D Curl 无散度湍流、涡旋场与空气阻力 |
| | | `@集結と引力` | 交互锚点吸引/排斥与漏斗聚集场 |
| | | `@衝突バウンド` | 地面、侧壁与球体碰撞反弹修饰器 |
| | | `@変色と音` | Oklab 双色/彩虹/速度变色、**色总线联动 (`バス色`)** 与音频频段响应 |
| | | `@軌跡と線` | 粒子丝带拖尾与邻域 Plexus 粒子连线修饰器 |
| | | `@粒子化崩解` | 像素爆散（支持逐字 TA）/ Voronoi 玻璃碎散 / 2D MLS-MPM 四材质连续体崩解 |
| | | `@格子粒子` | 网格遮罩粒子溶解与汇聚出现（4 种推进方向） |
| | | **`@粒子出力`** | **可堆叠粒子管线渲染终点**（子动画/深度排序/4 种混合/虚拟缓冲或 3D 直绘） |
| | | `@粒子分裂` | 粒子空中分裂 / 碰撞分裂 / 圆周与球面公转 / 摇晃跳跃 / 急停修饰器 |
| | | `@粒子素材` | 多素材粒子精灵供给器（文字拆解 / 文件夹连番 / 格子切图 / 正多面体 / 玻璃水滴） |
| | | `@粒子衛星` | 粒子卫星浮游炮、同心行星环与螺旋公转轨道修饰器 |
| | | `@粒子時間場` | 粒子 LFO 时间伸缩、加减速曲线、冻结窗口与逆行脉冲修饰器 |
| 12 | `@Aul2Box_Physics2D.anm2`<br/>`Aul2Box\粒子`（1 节） | **`@2D剛体`** | **统一 2D 物理与 XPBD 引擎**：2D 刚体图层连接器（动态/静态/运动学 × 5 碰撞体，配合 `@2D物理場`）/ XPBD Voronoi 泰森破碎 / XPBD 布料旗帜 / XPBD 果冻软体 |
| 13 | `@Aul2Box_PixelCloud.anm2`<br/>`Aul2Box\取色点群`（5 节） | **`@色取得`** | **屏幕取色、Oklab 色板提取与跨层色总线**（发送 / 发送+色带展示 / 接收 4 种再着色） |
| | | `@点群変形` | 点云最优传输形变（Sinkhorn OT / 3D Hilbert 曲线，支持注册点云与 5 预设形状） |
| | | `@3D点群` | 3D 顶点点云、线框网格与星座连线（GEN-VERTEX） |
| | | `@モザイク画` | 程序化几何瓷砖马赛克（环/菱/块/框/十字/自动混合）、本地照片文件夹匹配马赛克画与多重 Perlin 马赛克 |
| | | **`@画素3D展開`** | **统一画素 3D 展开与立体挤出引擎**：6 面光照体素（HSLAUVWR 驱动、6 种目标形态、Blinn-Phong、景深与 Plexus）/ 3D 碎片散落 / 复古 2.5D 点阵立体 / 多层立体挤出（`extrude_3d`） |
| 14 | `@Aul2Box_Stylize.anm2`<br/>`Aul2Box\スタイル`（12 节） | **`@ランダムフィルタ`** | **统一随机触发滤镜**：双阈值 + 切换间隔统一引擎，6 套预设——随机光栅 / 随机色移 / Twitch 抽动 / 自动镜像随机条带 / 随机明灭缩放 / 自定义阈值 |
| | | `@油絵筆致` | 各向异性 Kuwahara 油画 / 解析漫画排线 / 3D GGX Voronoi 点彩 |
| | | `@線画スケッチ` | 12 种线稿与素描：DoG / Scharr / Canny / 手绘线 / 粗糙边 / 黑白与彩色铅笔 / 漫画 / 细节增强 / 保边 RF&NC / 干笔刷 |
| | | `@ピクセル整列` | Oklab 高速像素排序（4 方向）/ 分形结晶 / 错位瓷砖 / Voronoi / 蜂巢倒角 |
| | | `@デジタル崩壊` | PCG 数字故障 / 扫描线调制 / 真实 JPEG 劣化 / DCT 块崩溃 |
| | | `@VHSテープ` | 物理 NTSC YIQ 模拟录像带劣化 / LED & CRT 点阵低分辨率 |
| | | `@クラフト加工` | 浮雕 / 水彩晕染 / 剪纸多层 / 磨砂玻璃 / 赛璐璐色块 |
| | | `@ペン版画調` | GPU 5 种版画与素描（钢笔画 / 笔记纸 / 粉笔木炭 / 石膏浮雕 / 8 方向手绘草线） |
| | | `@引き延ばし` | 三带中央伸缩 / 手动与自动方向像素拉丝拉伸 / 边缘夹紧拉伸 |
| | | `@等高線` | 梯度归一化抗锯齿地形等高线 / 分层设色地形图 / 3D Z 轴堆叠台地 |
| | | **`@質感トゥーン`** | **统一网点与漫画赛璐璐**：漫画网点与墨线轮廓 / CMYK 四版、RGB 三版、3 专色与报纸印刷网点 / 单色点网与线网 |
| | | `@低ポリ幾何` | Delaunay 低多边形三角剖分 / 错位段差马赛克 / 多轴精细色散偏移 / 多级重采样马赛克 |
| 15 | `@Aul2Box_Text.anm2`<br/>`Aul2Box\文字演出`（7 节） | **`@TA定番演出`** | **统一逐字文本动画引擎**：经典登场（27 套预设 + 弹簧 + 打字机）/ 扩展 TA（10 套：分裂/阴阳玉/随机字/Q 弹/起身/串珠/轨迹/指定序/逐行/单轴模糊）/ 自由配置与圆形（6 模式：逐字锚点/编号偏移/随机轴心/延迟轨迹/个别缩放旋转） |
| | | `@文字グリッチ` | 文字密码解码 / 乱码故障 / 输入法候选变换风（5 套字符集） |
| | | `@文字ビート` | CQT 音高与频段驱动逐字弹跳 + 二阶弹簧 + 闪光 |
| | | `@文字組版` | 9 种排版：卡拉 OK 歌词扫掠 / 竖向字幕卷轴 / 自动背景框 / 荧光划线 / 波浪 / 圆形 / 3D 螺旋 / 扇形 / 字距对齐 |
| | | **`@TA空間場`** | **统一 TA 空间场与逐字着色**：3D 空间场（5 效果器：球面波纹/点线平面/3D 噪波/圆环焦点/放射投影）/ 逐字 Oklab 着色与渐变（4 模式 + 色总线）/ 空间+着色 1-Pass 复合 |
| | | `@切抜枠文字` | 剪报与装饰框文字：剪报拼贴风 / 5 种图形框 / 吊绳摇摆 / 折带框 / 缎带循环 |
| | | `@文字統合` | 文字整合与立体模式：合并为单张画布 / 中间点联动 / 立体文字立方体 / 音频体素文字 |
| 16 | `@Aul2Box_Utility.anm2`<br/>`Aul2Box\便利機能`（9 节） | `@ドット拡大` | 整数最近邻像素画无损放大与像素网格线显示 |
| | | `@画面フィット` | 自动画布适配（6 种贴合模式 × 9 方向对齐 + 整数倍率吸附） |
| | | `@XY微調整` | 独立 XY 缩放、轴心微调、四边裁切、镜像翻转与精密坐标旋转（叠加/覆盖） |
| | | `@画像入出力` | Windows WIC 单张/序列帧图像导入与安全 PNG/BMP 导出 |
| | | `@間引と素数` | 频闪抽帧保持（Posterize）/ 素数筛徽章显示（`prime_sieve`） |
| | | `@スロット切替` | 文件夹图片/视频老虎机轮播、10 种无缝过渡与随机片段切换 |
| | | `@4対3端埋め` | 4:3 与竖屏 9:16 转 16:9 两侧黑边 GPU 放大模糊/镜像模糊/延边/渐变填充 |
| | | `@可変動画` | 速度积分可变变速、倒放与往复循环视频/序列帧播放器 |
| | | `@中点無視設定` | 忽略中间点设置：将忽略中间点编号 CSV 掩码、整体化开关与缓动类型发布至 `_G._AUL2_BUS.ignore_mid`，供 `@Aul2Box_Ease.tra2 :: @中点無視` 联动 |

#### B. `[ExEdit_Plus]` 扩展编辑补全动画包（1 个文件，含 25 个子脚本）

| # | 脚本文件 | 中文显示名 | 菜单路径 | 全部内置子脚本（25 个） |
|---:|---|---|---|---|
| 17 | `[ExEdit_Plus]\@ExEdit_Plus.anm2` | **扩展编辑增强动画包** | 仅旧工程使用 | 震动 / 摆动 / 弹跳 / 坐标缩放(物件独立化) / 画面外入场 / 随机方向入场 / 缩放入场 / 随机间隔降落入场 / 弹跳入场 / 展开入场 / 弹出入场 / 随机入场 / 往复运动 / 坐标旋转(物件独立化) / 正方体(摄像机控制) / 球体(摄像机控制) / 破碎 / 闪烁 / 闪烁入场 / 简易变形 / 简易变形(摄像机控制) / 胶片滚动 / 万花筒 / 圆轨分布 / 随机分布 |

#### C. 原生插件伴生动画滤镜（4 个）

| # | 脚本文件 | 中文显示名 | 菜单路径 | 全部内置模式 |
|---:|---|---|---|---|
| 18 | `[ColorIO]\ColorIO_ACES.anm2` | **ColorIO ACES 2.0 调色与示波器桥接** | `GfxCore` | 10 Log/HDR IDT × 7 ODT + Bradford 白平衡 + LGG + 6 扇区曲线 + 示波器桥接（内置 HLSL 回退） |
| 19 | `[CompKit]\CompKit_ProFX.anm2` | **CompKit 影视级光流与合成特效集成** | `GfxCore` | 7 模式：RSMB 运动模糊 / 光流补帧与 Datamosh / SVGF 去闪烁降噪 / IBK 抠像 / 光学耀斑 / Z-Defocus / 平面增稳 |
| 20 | `[PerfOpt]\PerfOpt_ProfilerHUD.anm2` | **PerfOpt 实时性能分析 HUD 与基准测试** | `GfxCore` | 3 模式：实时性能遥测 HUD / LuaJIT Trace & NYI 审计浮层 / GPU 模糊、辉光、描边基准对比 |
| 21 | `[SmartFX]\SmartFX_NeuralFX.anm2` | **SmartFX 神经网络视觉特效集成** | `GfxCore` | 4 模式：Anime4K-v4 超分 / 单目深度与 3D 重打光 / 智能前景抠像 / Joint NLM 保边降噪（含 HLSL 回退） |

---

### 4.2 自定义对象（`.obj2`，共 11 个文件）

#### A. `[Aul2Box_Pack]` 7 个 `@Aul2Box_*.obj2` 文件 / 41 个统一预设驱动 `@Section` 子脚本

| # | 脚本文件与菜单分组 | `@Section` 节名（规范名） | 中文功能说明与内置预设/模式 |
|---:|---|---|---|
| 22 | `@Aul2Box_GFX.obj2`<br/>`Aul2Box\図形生成`（20 节） | `@インク飛沫` | 粘性 `smin` 墨水飞溅与液体泼墨生成器 |
| | | `@紙飛行機` | 3D 折纸飞机群与多彩纸屑彩带生成器 |
| | | `@スマート矢印` | 解析 SDF 智能箭头：直线 / 三次贝塞尔曲线 / 圆弧 / 双向箭头 / 标注意见引出线 |
| | | `@魔法陣HUD` | 程序化几何魔法阵（环形文字与 `{n/m}` 星形多边形）与科幻目标锁定 HUD |
| | | `@和柄模様` | 8 种传统和风与几何无缝图案（市松/千鸟格/交错矢絣/麻叶/4 色苏格兰格/波点/条纹/棋盘格，支持透明背景） |
| | | `@装飾枠線` | 6 种装饰线条：虚线框 / CODE128 条形码 / 抖动波浪框 / 乱麻线 / 表格罫线 / CAD 网格 |
| | | `@分岐稲妻` | 递归分叉闪电等离子体与 HDR 电晕发光 |
| | | `@時計と図表` | 时钟（9 款表盘+步进秒针）/ 饼图与柱状图 / 任意 N 队种子赛程表 / 活动切换复古伪窗口 UI / 5×7 点阵文字 |
| | | `@レンズフレア光源` | 光学耀斑（独立光源）。手动拖动或选择 3D 空间光源编号、Mesh3D 场景光源图层。支持 4 种组合和 9 种单独元素，平行光默认关闭。[使用与实测](OPTICAL_FLARES.md) |
| | | `@光学と質感` | 6 种 HLSL 光学与氛围生成：星芒闪耀 / 双重虹环 / 林间光斑 / 烫金全息箔 / 怀旧噪点 / 旭日放射 |
| | | `@動的図形` | 7 种动态几何图形：随机线条 / 波浪粒子 / 随机游走 / 随机圆环 / 仪表盘 / 星形括号 / 颤动多边形 |
| | | `@UI基本図形` | 5 种 HLSL UI 基础控件：圆角矩形 / 菱形 / 光泽水润框 / 胶囊标签 / 3D 按钮（常规/悬停/按下/禁用） |
| | | `@運動図形` | 4 种运动图形：滚动 2D 正多边形 / 滚动 3D 多面体 / 挤压弹跳物理球 / 蠕动波浪条 |
| | | `@順次出現形` | 4 种顺序显现图形：依次图元列 / 依次柱列 / 旋转涡轮叶片 / 六角蜂巢网格（4 种出场顺序） |
| | | `@色彩スコープ` | 画布内实时色彩示波器（读取下层画面/共享槽 → RGB 亮度直方图 / 波形监视器 / 矢量示波器） |
| | | `@テーブル罫線` | 表格罫线生成器（不等距分割、斜线、单元格合并、表头底色与单元格中心坐标总线发布） |
| | | `@造形図形` | 6 种造型图元：任意 3D 多边形 / 22 型拼图块 / 葫芦 / 色相环 / 扑克牌 / 星轨与多芒星 |
| | | `@スプライト字` | 精灵位图字体渲染器（外部 PNG 网格字表、补零数字 HUD 计数器、字距与对齐） |
| | | `@編集画面UI` | 仿视频剪辑软件时间轴 UI（刻度尺、多层片段、播放头、音频波形轨道与窗口边框，3 套主题） |
| | | `@計測補助` | 画面测量辅助（3D 摄像机 XYZ 坐标轴、透视地面网格与半透明量角器，导出渲染自动隐藏） |
| 23 | `@Aul2Box_Model3D.obj2`<br/>`Aul2Box\3D図形`（3 节） | **`@3Dモデル`** | **统一 3D PBR 模型渲染器**：Wavefront `.OBJ` / MMD `.PMD` 加载 + 双四元数扭转环（DQ 蒙皮）+ PBR 基元（球/环/立方）+ Loop 细分、丝绒/凹凸法线/轮廓光/地面、PCF 软阴影与 AgX |
| | | **`@基本3D立体`** | **统一 3D 基元与 SDF 光线步进**：8 种 PBR 几何基元（球/立方体/圆环/5 柏拉图多面体）+ **`SDFレイマーチCSG`** 预设（4 套纯 GPU HLSL 3D SDF 场景：虹彩 CSG / 水晶棱镜 / 无限螺旋 / 扭转巨碑） |
| | | `@3Dトンネル` | 赛博刻面 3D 隧道与飞行圆环网格（波浪扭曲、立体面/线框/面+线/发光点与距离雾） |
| 24 | `@Aul2Box_PhysicsWorld.obj2`<br/>`Aul2Box\粒子`（1 节） | `@2D物理場` | 2D 刚体物理世界控制器（重力、四边界壁、斜面地形与碰撞框/速度调试渲染，联动 `@2D剛体`） |
| 25 | `@Aul2Box_Sim.obj2`<br/>`Aul2Box\物理生成`（4 节） | **`@10万粒子`** | **十万级 AVX2 SoA 粒子与光带系统**：4 发射器 × 9 力场（Curl/4 吸引子/3D 雨/涡流/Boids 群聚/SPH 流体）+ JFA SDF 图层碰撞 + Bishop RMF 3D 光带 |
| | | `@連結と群衆` | 空间哈希 Plexus 连线网络、3D Boids 鸟群集群仿真与正多面体网格线 |
| | | `@流体と波紋` | 6 种动态视觉：2D MacCormack 烟墨流体 / 干涉波纹 / 薄膜虹彩肥皂泡 / 3D 雪 / 3D 雨 / 集中线 |
| | | `@連続体MPM` | 8 种连续体与物理：2D MLS-MPM（液/果冻/塑性雪/流沙）+ 统一 XPBD（刚体/布料/软体/破碎） |
| 26 | `@Aul2Box_Spectrum.obj2`<br/>`Aul2Box\音図形`（4 节） | **`@棒スペクトル`** | **统一柱状与音频 MIR 频谱**：2D 柱状 / 3D 透视山脉 / 历史波 / 3D 波带 + **84 音阶 CQT**（柱+环 / 环形曼陀罗 / 7 八度螺旋）、**12 音色度图**与**滚动时序频谱图**预设 |
| | | `@円スペクトル` | 圆形放射频谱光环 / 12 音级和声色度轮盘 / 3D 音频球体 |
| | | `@波形オシロ` | 滚动时间波形示波器 / HDR 霓虹发光波形丝带 |
| | | `@3D立体波形` | 6 种 3D 立体音频波形（3D 柱 / 彩色板 / 线框立方体 / 环形跑道 / 同心圆 / 球面波形） |
| 27 | `@Aul2Box_Spline.obj2`<br/>`Aul2Box\曲線パス`（5 节） | `@滑らか曲線` | 4 种平滑曲线（Catmull-Rom / 贝塞尔 / TCB / GL5 有理 NURBS）× 4 种装饰线宽轮廓 |
| | | `@3Dリボン` | Wang 双反射 Bishop RMF 无扭转 3D 丝带/圆管/十字带（螺旋/利萨茹/自由曲线 + PGA 扭转） |
| | | `@移動軌跡線` | 实时运动历史轨迹线（自动追尾 / 读取目标总线 / 程序化轨道生成） |
| | | `@ベジェ軌道` | 可视化多段贝塞尔轨道编辑器（兼容 93 多贝塞尔轨道，直接发布曲线槽至 `@Aul2Box_Ease.tra2 :: @ベジェ速度`） |
| | | `@Trackingライン` | Tracking 追踪线（2D/3D）：2–16 锚点 7 种路径（CR/折线/贝塞尔/螺旋/锯齿/环/直角折线）连续丝带与图章绘制、全轨迹引导线及 `_G._AUL2_BUS.trackline` 总线发布 |
| 28 | `@Aul2Box_Text3D.obj2`<br/>`Aul2Box\文字図形`（5 节） | `@立体文字` | 3D PBR 立体挤出文字 / 3 通道 MSDF 矢量文字 / 3D 霓虹线框文字 |
| | | `@ネオン面取字` | 解析 $C^2$ SDF 倒角浮雕文字（斜切/圆弧/光滑 $C^2$ 三种截面 + 镜面高光 + 霓虹轮廓） |
| | | `@パス文字` | 沿路径排布文字（圆弧 / 圆周 / 正弦波 / 三次贝塞尔曲线） |
| | | `@打鍵変換` | 日语 IME 电脑打字 / 手机九宫格多按输入 / Unicode 码位偏移 / 字符互换 / 随机字体生成器 |
| | | `@自在文字配置` | 自由文字排布：逐字 CSV 独立覆写字体、字号、颜色、Z 深度、Z 旋转与纵横比 + 最多 32 个可拖拽 XY 锚点及随机 3D 漂移 |

#### B. `[ExEdit_Plus]` 与原生插件伴生对象（4 个文件）

| # | 脚本文件 | 中文显示名 | 菜单路径 | 全部内置模式 |
|---:|---|---|---|---|
| 29 | `[ExEdit_Plus]\@ExEdit_Plus.obj2` | **扩展编辑增强对象包** | 仅旧工程使用 | **15 子对象**：集中线 / 扫描线 / 计数器 / 镜头光晕 / 云 / 星 / 雪 / 雨 / 零碎随机分布(摄像机控制) / 线条(运动轨迹) / 扇形 / 多边形 / 朦胧光晕 / 耀光 / 水面 |
| 30 | `[Mesh3D]\Mesh3D_HardwarePBR.obj2` | **Mesh3D 硬件 PBR 3D 渲染桥接** | `GfxCore` | 6 模型源（5 程序化 + `.glb`/`.gltf`/`.obj`/`.pmx`）× 6 渲染视图 × 5 色调映射 |
| 31 | `[ParticleFX]\ParticleFX_GPU.obj2` | **ParticleFX GPU 百万粒子与体积特效** | `GfxCore` | 4 大模式：GPU 百万粒子 / 3D 体积云海 / 3D 体积火球与浓烟 / 体积雾与丁达尔光束 |
| 32 | `[TextVec]\TextVec_Motion.obj2` | **TextVec 矢量、可变字体与形状图层** | `GfxCore` | 3 引擎：SVG & Lottie 动画 / DirectWrite 可变字体与 MTSDF 排版 / MG 参数化形状图层 |

---

### 4.3 运动轨迹（`.tra2`，共 2 个文件）

| # | 脚本文件与菜单分组 | `@Section` 子脚本 | 中文功能说明与内置模式 |
|---:|---|---|---|
| 33 | `[Aul2Box_Pack]\@Aul2Box_Ease.tra2`<br/>`Aul2Box\イージング`（5 节） | `@解析補間`<br/>`@物理バネ`<br/>`@ベジェ速度`<br/>`@間引と音連動`<br/>`@中点無視` | - **`@解析補間`**：41 种 Penner 缓动 / 向心 Catmull-Rom / TCB / 欧拉螺线 Clothoid ($G^2$) / Wang 哈希离散、平滑与阈值随机<br/>- **`@物理バネ`**：AE 级 2×2 矩阵指数解析二阶弹簧（含 $C^1$ 末端闭合与弹性过冲回弹）<br/>- **`@ベジェ速度`**：AE 速度影响度曲线 / 精确 $10^{-15}$ Newton-Raphson 三次贝塞尔 / 读取 `@ベジェ軌道` 视觉轨道槽<br/>- **`@間引と音連動`**：抽帧阶梯量化（Posterize）/ 音频总线（`_G._AUL2_BUS.audio`）联动驱动<br/>- **`@中点無視`**：选择性忽略中间点过渡，与 `@中点無視設定`（`_G._AUL2_BUS.ignore_mid`）联动实现指定中间点平滑贯通插值 |
| 34 | `[ExEdit_Plus]\@ExEdit_Plus.tra2`<br/>仅旧工程使用（2 节） | `@補間移動` / `@回転` | 经典平滑曲线插值运动与连续角度旋转 |

---

### 4.4 摄像机控制（`.cam2`，共 2 个文件）

| # | 脚本文件与菜单分组 | `@Section` 子脚本 | 中文功能说明与内置模式 |
|---:|---|---|---|
| 35 | `[Aul2Box_Pack]\@Aul2Box_Camera.cam2`<br/>`Aul2Box\カメラ`（4 节） | `@螺旋カメラ`<br/>`@カメラ揺れ`<br/>`@平行カメラ`<br/>`@自動追従` | - **`@螺旋カメラ`**：3D PGA 马达刚体螺旋插值（ScLERP，6 缓动）/ 平滑环绕轨道 / 原生 MMD `.vmd` 摄像机导入 / 摇镜首振 / 图层追随<br/>- **`@カメラ揺れ`**：多频阻尼惯性 3D 震动 / 手持呼吸漂移与手机拍摄晃动<br/>- **`@平行カメラ`**：超窄 FOV 近似正交平行投影（Orthographic）与等角（Isometric）视图<br/>- **`@自動追従`**：读取 `@追従目標点` 跨层目标总线自动追随 / 摄像机状态总线保存与相对叠加修正 |
| 36 | `[ExEdit_Plus]\@ExEdit_Plus.cam2`<br/>仅旧工程使用（3 节） | `@手ぶれ` / `@目標中心回転` / `@目標サイズ固定視野角` | 经典手持微晃 / 围绕目标公转 / 滑动变焦（Dolly Zoom） |

---

### 4.5 场景转场（`.scn2`，共 2 个文件）

| # | 脚本文件与菜单分组 | `@Section` 子脚本 | 中文功能说明与内置模式 |
|---:|---|---|---|
| 37 | `[Aul2Box_Pack]\@Aul2Box_Transition.scn2`<br/>`Aul2Box\切替演出`（6 节） | `@多帯域切替`<br/>`@網点ディザ切`<br/>`@シャッター切`<br/>`@3D回転切替`<br/>`@モザイク切替`<br/>`@波紋と閃光切` | - **`@多帯域切替`**：Burt-Adelson 4 级拉普拉斯多频段融合（方向/放射/全面）<br/>- **`@網点ディザ切`**：网点渐变切 / 8×8 Bayer / Floyd-Steinberg 误差扩散擦除 / 亮度非均匀溶解<br/>- **`@シャッター切`**：机械多叶片快门 / 虹膜扩张与收缩 / 斜向百叶窗<br/>- **`@3D回転切替`**：横/纵 3D 立方体翻转 / 3D 深度互换 / 3D 圆柱 / N 角柱旋转 / 格子立方翻转 / 分割滑行<br/>- **`@モザイク切替`**：马赛克切换 / 网格矩形瓦片切换 / 分割滑行切换<br/>- **`@波紋と閃光切`**：测地有机波纹 / 高速甩镜（Whip Pan）/ HDR 闪光闪烁 / 波点虹膜 / 多中心同心水波纹 |
| 38 | `[ExEdit_Plus]\@ExEdit_Plus.scn2`<br/>仅旧工程使用（10 节） | `@発光` / `@レンズブラー` / `@ドア` / `@起き上がる` / `@リール回転(シーン)` / `@図形ワイプ` / `@図形で隠す` / `@図形で隠す(放射)` / `@砕け散る(シーン)` / `@ページめくり` | 10 种经典实用转场（发光、镜头模糊、门、起身、胶片滚动、图形擦除/掩盖、破碎与翻页） |

---

## 5. 性能调优与排错指南

### 5.1 使用 `PerfOpt` 实时性能监控停靠窗

在 AviUtl2 中打开 **`实时性能监控面板`** (`PerfOpt Performance Monitor`) 停靠窗：
- **Frame Time (ms)**：实时展示单帧耗时的 `EMA`（指数移动平均）、`P95` 与 `Max` 峰值，一眼判断是否达到工程帧率预算（例如 60 FPS 为 `16.67 ms`）。
- **DXGI VRAM & Host RAM**：实时监控显卡已用显存 / 操作系统分配的 DXGI 预算及宿主工作集内存，压力状态按绿 (`OK`) / 琥珀 (`WARN`) / 红 (`CRIT`) 分级。
- **Top Hotspots 热点榜单**：列出最耗时的脚本与滤镜，以及关键的 **`RB`（Readback，GPU→CPU 像素回读次数）**——若某个脚本每帧出现 `RB > 0` 且耗时高，优先考虑替换为 `PerfOpt` 高速滤镜或纯 HLSL 脚本。
- **面板快捷操作按钮**：
  - **`Audit Timeline`（时间轴性能检查）**：一键扫描当前时间轴（也可从设置菜单触发），定位重型模糊/描边堆叠、高开销旧式回读脚本与过深嵌套。
  - **`Purge VRAM Pool`**：立即清理 `PerfOpt` 显存池并向所有已注册消费者广播释放缓存。
  - **`Reset Stats`**：清空历史累计热点数据，便于对比优化前后的帧耗时。

> 如需直接在预览画面上叠加遥测指标或实时查看 LuaJIT Trace 编译/中止（NYI）统计，可在顶层滤镜对象添加 `Script\[PerfOpt]\PerfOpt_ProfilerHUD.anm2`。

### 5.2 自动化校验、一键构建与 `Tools/perfopt_cli.py` 离线审计命令

需 Python 3.9+（安装完整包后位于 `Plugin\PerfOpt\Tools\perfopt_cli.py`，仓库根目录位于 `Tools/`）：

```powershell
# 0. 全仓库一站式自动化校验与计数/本地化同步审计（在仓库根目录执行）
python Tools/verify_all.py
python Tools/au2_sync_check.py

# 0b. 统一 CMake + Ninja 一键编译全部 10 个原生 x64 二进制并运行 CTest
.\Tools\build_all.ps1 -RunTests

# 1. 审计指定目录或单个 Script2 脚本（含真实 fxc.exe /WX /Ges /O3 编译检查）
python Tools/perfopt_cli.py audit-scripts "C:\ProgramData\aviutl2\Script"

# 2. 快速跳过 fxc 仅做 LuaJIT / NaN / BOM 静态审计，并只看 HIGH 及以上问题
python Tools/perfopt_cli.py audit-scripts "C:\ProgramData\aviutl2\Script" --no-fxc --severity HIGH

# 3. 审计 .aux2 / .mod2 等 x64 原生二进制的 PE 安全加固与 AVX2 隔离状态
python Tools/perfopt_cli.py audit-binaries "C:\ProgramData\aviutl2\Plugin"

# 4. 预览并应用安全自动修复（输出严格 UTF-8 无 BOM）
python Tools/perfopt_cli.py fix --dry-run "C:\ProgramData\aviutl2\Script\MyPack"
python Tools/perfopt_cli.py fix --apply "C:\ProgramData\aviutl2\Script\MyPack"

# 5. 生成完整 Markdown 健康度与性能评分报告
python Tools/perfopt_cli.py report "C:\ProgramData\aviutl2" -o au2_health_report.md
```

### 5.3 日志诊断与常见问题排错

AviUtl2 启动和运行日志默认位于 **`C:\ProgramData\aviutl2\Log\`**（便携版位于 `<aviutl2.exe所在目录>\data\Log\`）。遇到异常时请按最新时间戳打开日志文件并检索关键前缀：

| 现象 | 常见原因 | 排查与解决方法 |
|---|---|---|
| 拖放安装后菜单中找不到新脚本/插件 | 未重启 AviUtl2；或手动解压时多套了一层目录（超过 1 级子目录） | 重启 AviUtl2；核对 `Script\` 与 `Plugin\` 下仅允许 1 级子目录（如 `Script\[Aul2Box_Pack]\@Aul2Box_Blur.anm2`） |
| 修改脚本参数头后「清除缓存」无效 | AviUtl2 的「清除缓存」只重载 Lua 代码与 HLSL 着色器，**不重载 `--track@` 等头部参数定义** | 新增或修改 `--track@`/`--select@`/`--check@` 后必须重启 AviUtl2 |
| 日志提示 `RequiredVersion` 不满足 | 宿主 AviUtl2 版本早于 v2.00 beta35 (`2003500`) | 升级 AviUtl2 至最新稳定版（推荐 v2.1.23+） |
| 日志中 HLSL 编译失败 | 第三方修改了脚本中的 `--[[pixelshader@...]]` 触发 `/WX` 警告即错误 | 用 `perfopt_cli.py audit-scripts <脚本>` 定位具体行号与 `X3556`/`X3577` 警告 |
| `@連続体MPM`、`@画素3D展開` 或 `@3Dモデル` 提示缺少原生模块 | 仅拷贝了脚本但未同时放置 `Script\aul2box_core.mod2` 或 `Script\aul2box.lua` | 确认 `Script\aul2box.lua`、`Script\aul2box_core.mod2` 与 `Script\@Aul2Box_Shader.anm2` 均位于 `Script\` 根目录 |
| 万象粒子 | 旧工程的外接修饰器按以下顺序读取。 | 在「修饰器组合」中直接启用需要的项目。新建物件默认持续发射当前物件贴图。 |
| `@ハーフトーン抜` 选 `保存輝度` 无变化 | 上游驱动层未挂 `@輝度マップ保存`，或两处槽位编号 (`1..16`) 不一致 | 确认驱动图层位于当前图层上方（更小图层号）并设置相同的 `スロット` / `輝度槽` 编号 |
| `SmartFX` 挂载自定义 `.onnx` 无效 | 路径包含 UNC 网络共享（出于安全防 NTLM 泄漏被拦截）或系统未安装 DirectML/ONNX Runtime | 将 `.onnx` 模型置于本地磁盘目录；未指定 `.onnx` 时内置 21 组 DXBC 着色器默认直接生效 |
| 4K 多层特效导出时显存占用偏高 | 多插件历史帧池并发占用显存 | 在「实时性能监控面板」点击 `Purge VRAM Pool`，或在 AviUtl2 执行 `编辑 -> 清除缓存`；在 `ColorIO` 示波器滤镜中将 `Sample Stride` 设为 `2` 或 `4` 降低采集开销 |

如遇到问题或有功能建议，欢迎前往 [GitHub Issues (`https://github.com/nsYW/Aul2Box/issues`)](https://github.com/nsYW/Aul2Box/issues) 反馈，或访问 [Aul2Box 开源仓库](https://github.com/nsYW/Aul2Box)。

## 耀斑、卡片舞蹈与自动稳像

- 在自定义物件里添加 **光学耀斑（独立光源）**。展开「动态遮挡」可用同一相机下先绘制的 Mesh3D 模型挡住光源。「亮度联动」可选音量、低音、节拍或光源处背景亮度。详见[耀斑使用说明](OPTICAL_FLARES.md)。
- 给媒体添加 **物件分割＋ → 卡片舞蹈**，先选「行波」预览。也可以用当前图像、图层、外部图片、分形噪波、分频音量或节拍驱动。映射图默认取亮度，勾选 RGB 后，红、绿、蓝分别控制 X、Y、Z 位移和旋转。首尾延迟为负时反向启动，起效时长大于零时应用缓动。
- 在 **CompKit → 6自由度增稳** 勾选「自动稳像」，从片头顺播。算法保留持续摇镜，局部修正抖动并自动裁边。裁边达到缩放上限后用镜像补边。跳帧会重新建立轨迹。

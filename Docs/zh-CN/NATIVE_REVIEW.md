# 原生插件与控制中心审查

控制中心列出 10 个插件、46 项设置。本轮修改后，**10 项能跟踪到实际处理代码，36 项仅保存**。后者包括九个引擎的总开关。即使界面已保存关闭状态，这些引擎仍会运行。控制中心已为中、日、英、韩四种语言标出「仅保存」和实际加载状态。清理缓存、打开面板等一次性按钮另计。

审查覆盖设置声明、持久化、插件重载、数据消费点和部分高风险路径。实际编译并运行了 QuickFX、AudioKit、CompKit、ParticleFX 和 GfxCore 的专项测试，含 PerfOpt 联动清理。其余模块以静态追踪为主，没有对九个引擎逐帧测量全部组合，也没有据此认定某个开关导致了宿主黑屏。

## 按优先级处理

| 优先级 | 问题 | 复现或判断依据 | 结果 |
| --- | --- | --- | --- |
| P0 | 同名预设可覆盖已有文件 | 在 QuickFX 中保存两份名称相同或过滤非法字符后同名的物件。原写入逻辑用相同临时路径并允许最终替换已有目标 | 已修。独占新建临时文件，提交时禁止覆盖。重名自动追加 ` (2)`、` (3)` 等后缀，测试同时核对原文件和新文件内容 |
| P1 | 控制中心菜单失效 | `QuickFX/src/plugin_main.cpp` 的注册流程在初始化窗口前销毁了控制中心。模拟宿主注册后，枚举当前线程窗口无法找到控制中心，旧版测试在 `center_created` 失败 | 已修。保留实例直至卸载，销毁后注销窗口类。用实际编译的插件和模拟宿主回归 |
| P1 | 多项节拍设置同时修改时漏写 | 向 `AudioKit/src/audio_mir.cpp` 的 `set_mir_settings` 同时传入 `{45,260,true,150,8}`。原代码用短路或串联多个带写入副作用的 `exchange`，第一项变化后跳过后续赋值 | 已修。逐项执行交换，最后统一决定是否清理分析缓存。测试覆盖全部字段和还原操作 |
| P1 | QuickFX 部分设置只改变状态文字 | 默认分类、隐藏兼容脚本、最大搜索结果没有贯通索引与弹窗。宿主枚举还可能把被隐藏的脚本重新加入索引 | 已修。重载后刷新隐藏项索引，下一次打开应用默认分类，搜索数量按 20–200 限制。分类浏览保留完整清单。关闭启动器会收起弹窗并阻止重新唤起 |
| P1 | 引擎设置保存成功后处理结果不变 | 对照下面的清单。多处设置只写入原子变量，读取点集中在 `kCtrlGetStatus` | 已修界面误导，36 项处理端仍待接入。保存失败时显示提示。外部直接查询插件的状态字符串仍可能读到配置值 |
| P1 | 缓存清理丢弃尚未执行的命令 | CompKit 与 ParticleFX 两种命令队列均能独立复现令牌失效。GPU 执行测试须检查回执和实际像素 | 已修。八个插件共 22 处运行中清理路径移除队列清空，保留卸载和原有容量限制。三组 D3D11 专项回归通过 |
| P2 | 配置范围和缓存预算不够精确 | AudioKit 缓存只统计功率包络，控制中心将启用能力编码在插件名与行号上，批量恢复默认值可能部分写入 | 待修。详见下文 |

## 46 项设置逐项去向

以 `NativeSrc/PublicSDK/aul2box_control.hpp` 的 `SettingSpec` 表为起点，追踪 `read_setting`、`kCtrlReloadSettings`、原子变量读写，直到实际计算、内存分配、索引、窗口行为或帧输出。仅持久化、打印日志、返回状态文字均归入「仅保存」。本表限定于**控制中心的同名设置**，脚本参数和引擎既有独立功能仍可生效。

| 模块 | 生效 | 仅保存 | 处理端证据或复核点 |
| --- | --- | --- | --- |
| AudioKit | `bpm_min`、`bpm_max`、`prefer_high_bpm`、`beat_sensitivity`、`cache_limit_mb` | `enabled` | `plugin_main.cpp` 将五项送入 `MirSettings`。`audio_mir.cpp` 使用搜索边界、倍速偏好、瞬态灵敏度和包络预算 |
| ColorIO | 0 | `enabled`、`default_working_space`、`lut_quality`、`auto_hdr_tonemap`、`scope_refresh_fps` | `scope_window.hpp/.cpp` 仍以 120 ms 刷新示波器 |
| CompKit | 0 | `enabled`、`flow_quality`、`flow_cache_mb`、`use_half_float` | `plugin_main.cpp` 读配置并报告状态，未传到光流引擎和缓存分配 |
| GfxCore | 0 | `enabled`、`hdr_precision`、`bloom_quality`、`stbn_dither`、`vram_pool_mb` | `frame_pool.hpp` 的 64/128 MiB 限制独立于控制中心预算 |
| Mesh3D | 0 | `enabled`、`msaa_mode`、`shadow_res`、`enable_oit`、`max_vram_mb` | `common_mesh3d.hpp` 中 `kShadowMapSize` 固定 2048，`gpu_renderer.cpp` 仍按该常量分配和设置视口 |
| ParticleFX | 0 | `enabled`、`max_particles_k`、`substeps`、`gpu_sort` | `common_volfx.hpp` 与 `mod_volfx.cpp` 的 1,048,576 上限未接入面板默认的 100 千。直接启用该默认限制会截断大型工程 |
| PerfOpt | 0 | `enabled`、`vram_budget_mb`、`auto_evict`、`telemetry_hz` | `dock_panel.hpp/.cpp` 使用 250 ms 定时器，面板所填刷新率不会改变此定时器 |
| QuickFX | `enabled`、`enable_hotkey`、`default_filter`、`show_hidden`、`max_results` | 0 | `plugin_main.cpp` 传递设置，`indexer.cpp` 控制可见性，`popup_ui.cpp` 控制分类与搜索数量。内部派发入口保持隐藏 |
| SmartFX | 0 | `enabled`、`use_directml`、`fp16_inference`、`max_infer_res` | `dml_ort_engine.cpp` 独立探测后端。关闭控制中心的 DirectML 选项不能据此断定正在使用 CPU |
| TextVec | 0 | `enabled`、`glyph_cache_max`、`stroke_precision`、`mtsdf_size` | `common_textvec.hpp` 的 2048 图集、64 像素图块仍按固定值使用 |

### 建议先接通的设置

1. 先将「是否生效」「何时生效」写入公共设置表，取代 `QuickFX/src/control_center.cpp` 的 `live_setting` 行号判断。插件查询同时报告配置值、实际值和未生效原因。给每个设置加一组改变前后的行为断言。
2. 先做可直接观测的示波器刷新、性能面板刷新和缓存上限。以定时器周期、实际留存量、回收次数验收。AudioKit 现有预算按每帧 16 字节的功率包络估算，保留至少一条，另有节拍和瞬态向量及解码工作内存。应明确预算口径并覆盖单个超大文件。
3. 九个总开关需要逐一确定禁用时的原图、音频、空物件或宿主回退语义。验证脚本和原生入口都遵守同一开关，且禁用后不会把未生成的目标当作成功输出。
4. 改变采样、阴影尺寸、精度或推理后端时，在帧边界切换资源，让缓存键包含有关配置。对不支持的硬件显示实际降级结果。恢复默认值时逐项检查写入结果，避免 `reset_plugin_defaults` 丢失失败状态。

## 派发、算法边界与重复代码

`Script/aul2box.lua` 的 `render.submit` 通过宿主效果入口提交命令，`NativeSrc/PublicSDK/aul2_dispatch.hpp` 提供回执。多套引擎各自维护命令队列。下面的最小实验在 MSVC 上独立运行，分别构造 `scomp::CompCommandQueue` / `scomp::CompGpuCommand` 和 `volfx::CommandQueue` / `volfx::VolCommand`，以空命令执行三条序列。

| 序列 | CompKit | ParticleFX |
| --- | --- | --- |
| 入队后立刻消费该令牌 | 成功 | 成功 |
| 入队、`clear()`、消费原令牌 | 失败 | 失败 |
| 入队、再入队 512 次、消费原令牌 | 失败 | 失败 |

表中的 `clear()` 是直接清空命令队列，仍用于卸载。修复前，宿主清缓存、Lua 清理函数、控制中心和显存压力回调中有 22 处直接清空该队列。此时在途令牌会失效，`filter_compkit.cpp` 和 `filter_volfx.cpp` 在 `consume` 失败时仍可返回 `true`。因此只检查宿主回调返回值会漏掉问题。

修复后，ColorIO、CompKit、GfxCore、Mesh3D、ParticleFX、PerfOpt、SmartFX 和 TextVec 各保留一处卸载时的队列清空，紧接着释放队列。GPU 缓存和模拟历史仍按原有逻辑释放。只有命令本身跨清理保留，时域状态可能重建。AudioKit 的声音登记队列在 UI 关闭时清理，不属于此类问题。

没有增加额外队列。六个图像处理队列各有 512 个槽，Mesh3D 和 TextVec 各限 256 条。持续入队仍可能复用陈旧槽位，拒绝旧令牌可防止执行错误的新命令。未将队列改成无限等待，也未承诺超过容量仍能消费旧令牌。

| 专项测试 | 实测结果 |
| --- | --- |
| `test_compkit_d3d11` | 先准备景深命令，再依次用 Lua、宿主、控制中心清缓存。首次提交回执为 `submitted`，对同一令牌再次提交返回 `unavailable` |
| `test_particlefx_d3d11` | 262,144 粒子首帧准备后经历相同三次清理，提交成功。另连续准备 1,025 个未消费请求，队列仍受 512 槽限制并正常卸载 |
| `test_gfxcore_d3d11` | 实际加载同目录构建的 PerfOpt，先准备辉光再触发协同清理。GfxCore 报告的缓存显存降至 0 KB，原令牌提交成功，读回像素有变化且无非有限值 |

以上按固定调用顺序插入清理，覆盖可复现的入队到消费间隙。并发极限调度和超额入队时的背压仍需单独验证。

CompKit、ParticleFX、GfxCore、ColorIO 的队列共享大量令牌槽位、代际校验与清理逻辑。建议先抽出经过边界测试的公共令牌机制，再由各模块管理命令载荷和资源寿命。避免跨引擎共用同一把锁。另可按业务拆分 `aul2box_core/src/noise_math_mir_typo.cpp`，并为 Mesh3D、ParticleFX、CompKit 的大型 GPU 实现分别隔离资源管理、命令执行和错误恢复。

QuickFX 的脚本索引覆盖 `.anm2`、`.obj2`、`.cam2`、`.scn2`。缓动 `.tra2` 属于参数移动方式，适合提供可搜索的用法入口，直接套用添加效果命令会选错目标。

## 统计和回归口径

原生代码快照统计了各模块的 `src`、`shaders` 及 `PublicSDK`，扩展名含 C/C++、头文件、HLSL 与内联文件，剔除 `tests`、`generated` 和文件名含 `dxbc` 的文件。共 **306 个文件、133,018 行**，包含空行和注释。规模只用于定位审查范围。

| 模块 | 文件 | 行数 | 模块 | 文件 | 行数 |
| --- | ---: | ---: | --- | ---: | ---: |
| AudioKit | 26 | 7,468 | ParticleFX | 20 | 9,767 |
| ColorIO | 22 | 11,581 | PerfOpt | 27 | 6,912 |
| CompKit | 22 | 10,575 | QuickFX | 10 | 5,519 |
| GfxCore | 39 | 12,391 | SmartFX | 21 | 8,712 |
| Mesh3D | 60 | 19,557 | TextVec | 26 | 13,551 |
| aul2box_core | 20 | 24,359 | PublicSDK | 13 | 2,626 |

专项测试使用独立构建目录、MSVC C++20、CMake 与 Ninja，启用 `AUL2_BUILD_TESTS`，关闭 `AUL2_STAGE_OUTPUTS` 和 `AUL2_UPDATE_IN_TREE_DXBC`。构建 `test_audio_mir`、`test_quickfx` 后以 CTest 筛选 `^(test_quickfx|test_audio_mir)$`，两项均通过。QuickFX 使用模拟宿主，测试实际插件注册、控制中心窗口、搜索、隐藏项、禁用状态、同名预设以及 BPM 同步的中文归类。四份插件语言表均核对了「仅保存」、加载状态、保存按钮与写入失败提示。此次回归没有启动正式安装的 AviUtl2。

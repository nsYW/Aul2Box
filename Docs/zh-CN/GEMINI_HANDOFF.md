# Aul2Box 未结项交接清单

核对基线为本地工作区，HEAD 是 `423d37e`，包含大量未提交修改和新增文件。直接读取当前目录。仅检出这个提交会缺少本轮改动和测试。行号是定位提示，以函数名为准。建议逐项记录复现输入、修复前后数值和仍有的限制。不要覆盖用户的改动，不改正式安装、信任设置或推送。

## 第一批，已确认的实现缺口

1. **控制中心 46 项中有 36 项仅保存**。先读 [逐引擎设置表](NATIVE_REVIEW.md)，检查 `NativeSrc/PublicSDK/aul2box_control.hpp` 的 SettingSpec 和 `NativeSrc/QuickFX/src/control_center.cpp:43` 的 live_setting。九个引擎的 enabled 以及 27 个其他选项仍无有效消费路径。面板已标明「仅保存」。先核对 ColorIO 示波器及 PerfOpt 采样定时器，再接缓存预算、图像质量和总开关。Mesh3D 的 common_mesh3d.hpp:56 固定 2048，gpu_renderer.cpp:258 仍按该值分配阴影贴图。改 shadow_res 后核对贴图实际尺寸、视口、采样步长和旧资源释放。ParticleFX 的面板默认 100 千，硬上限 1,048,576，直接套默认上限会截断原本正常的大场景。禁用路径应逐类验证画面、音频、空物件和回退结果。不要只改状态文字。
2. **批量恢复默认值丢失写入结果**。aul2box_control.hpp:274 的 reset_plugin_defaults 返回 void 且忽略 write_int 的结果。调用点在 QuickFX/src/control_center.cpp:458、480。用隔离配置模拟第 N 项失败，检查单插件与全部重置是否报告失败、重新读回已写入值、避免面板与实际值不一致。用设置键和能力元数据替换依赖行号的 live_setting。
3. **音频缓存预算口径不完整**。NativeSrc/AudioKit/src/audio_mir.cpp:854 只按 power 长度计费，至少保留一条。节拍和瞬态数组等驻留数据未计入。分别测单条超预算、多个文件、缩小预算和分析中的峰值。明确面板控制的常驻范围，单独报告瞬时解码内存。

## 第二批，有代码证据，仍需复现对画面的影响

- **满队列与时域历史**。CompKit/src/filter_compkit.cpp:1146 与 ParticleFX/src/filter_volfx.cpp:664 在 consume 失败时仍返回 true。旧令牌过期已有复现，最终画面是否缺失取决于派发回执与 Lua 回退。测试首次入队后再写 255、256、257 或 511、512、513 条再消费，核对实际回执、回退次数、输出像素与 Alpha。不要把宿主回调的 true 当作成功证据，也不要允许旧令牌消费新命令。运行中清缓存丢在途命令的 22 处调用已修，仍要验证清理前后 Datamosh 和粒子模拟的历史重建。
- **相机追踪可能复用旧目标**。在 Script/[Aul2Box_Pack]/ 下检查 @Aul2Box_Layout3D.anm2:2025–2060 的 cam_targets 和 @Aul2Box_Camera.cam2:2189–2195、2282–2288。目标按槽存储，弹簧状态键依赖层号和效果号。用两个场景复用相同层、槽、效果号，交换发布次序，删目标、倒放、跳帧、同帧重算。与独立启动顺播到同帧的 camera_param 对照。现有数值测试没有证明串场已经发生。
- **254 项未观察到读取**。见 [逐项 CSV](CONTROLS_REVIEW.csv)，146 项在可见入口，108 项在隐藏入口。先核对统一克隆阵列 67 项、槽切换 12 项、动感模糊和边框轮廓各 8 项。补上素材、有效槽、音频、选定模式及非首帧，逐项改变参数并比较派发内容和输出。区分缺测试输入、可见条件不对、被读取但无输出差异和确实未接线。不要按 CSV 批量删参。
- **长阴影**。@Aul2Box_Mask.anm2:6582 仍有额外 16,777,216 像素预算及宿主 image_max 限制。16,384 是长度参数上限。用细线、半透明边缘、4K 斜向、双向、透视、渐变和柔边检查尾部裁切、锚点及帧耗时。未与 AE 或 aodaruma 做同素材对比。

## 第三批，能力边界和重构候选

- **摄像机**已有空间路径、机身 XYZ 拆轴和附加旋转。目标三轴共享 sc_et_id。跟随目标没有通用空对象父子层级和空间切线手柄。先用工程 10 核对五点轨迹。两点走直线、B 样条不穿过全部控制点属于预期。
- **中间点**。@Aul2Box_Ease.tra2 第 545–552 行的编号、区间、步长及三个额外点仅在定格与音频联动入口。普通连续缓动可考虑复用 Script/aul2box.lua 的 B.track_points。工程 16 用七个不等距时刻测试首尾、奇偶、指定跳点、缩放仍经过全部点。宿主时间轴依旧共享分段。
- **遮罩与场**。查 [决策表](EFFECT_FIELD_DECISIONS.csv) 和 [适用性报告](EFFECT_FIELD_AUDIT.md)。12 个 MaskBus 候选、4 个需按模式判断、7 个空间场候选，文字故障可考虑局部进度。附加粒子仍取解析近似，未直接采样完整 GPU 流体速度。优先验证未选槽时零额外复制、50% 权重不重复相乘、跨场景和倒放不串槽。不要为所有效果统一加控件。
- **冗余**。见 [紧致度报告](SCRIPT_COMPACTNESS.md)。像素展开、取色、马赛克画、骨骼 IK 四组有效 Lua 相同，后续副本共 2,698 行。共享实现前先对照新旧入口、参数默认值、预乘 Alpha 和四语映射。保留旧工程 ID。

## 验收与交付

此前通过的 22 项 CTest、98 项 D3D11 图像回归、529 次案例关键帧执行和模拟相机轨迹不能替代实际宿主验收。优先使用 [相机](../../Examples/10_Cameras.aup2)、[中间点](../../Examples/16_Midpoints.aup2)、[阴影](../../Examples/04_Shadow_and_Light.aup2)、[粒子与场](../../Examples/06_Lens_and_Shapes.aup2)、[故障](../../Examples/07_Finish.aup2) 和 [BPM](../../Examples/13_BPM.aup2)。工程 13 含闪烁，手动 120 BPM 不能证明自动识别准确，需另加已知拍速的授权素材核对变速和首拍偏移。

新工程尚未逐一在 AviUtl2 完整导出。复用已有隔离环境，遵循本机临时目录要求，先比较顺播、随机定位和导出结果，再跑 Tools/test_gallery.py、test_compat.py、test_effect_fields.py、test_long_shadow.py、test_bpm_sync.py、verify_all.py --require-luajit 和相关原生测试。变更参数时同步中、日、英、韩及预设生成源。

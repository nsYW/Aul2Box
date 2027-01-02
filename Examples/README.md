# Aul2Box · 预设与案例工程

从 [Gallery.html](Gallery.html) 搜索脚本名、ABX 编号或参数。用 **Complete** 版，在 AviUtl2 打开同目录的 `.aup2`。需要单独取用时，在 QuickFX 搜索编号。预设保存一个可编辑物件，跨层追踪、共用槽和转场需要相邻素材，请从对应工程一起复制相关图层。若安装为软件包，工程位于 `Plugin/GfxCore/Examples`，预设位于 `Preset/Aul2Box`。

- English · Open [Gallery.html](Gallery.html), select English and search by ABX ID. Use the full project for layered scenes. BPM includes flashing and fast motion.
- 日本語 · [Gallery.html](Gallery.html) で日本語を選択し、ABX 番号で検索します。レイヤー連携には作例をご利用ください。BPM 作例には点滅と高速移動があります。
- 한국어 · [Gallery.html](Gallery.html)에서 한국어를 선택하고 ABX 번호로 검색하세요. 레이어 연동은 프로젝트로 확인하세요. BPM 예제에는 깜박임과 빠른 동작이 있습니다.

## [组件组合示例 · Rigs](Rigs/README.md)

| 工程 | 简体中文 | 日本語 | English | 한국어 |
| --- | --- | --- | --- | --- |
| [Field Title](Rigs/Field_Title.aup2) | 两层粒子网络为移动标题留白 | 動く見出しを避ける二層の粒子網 | Two particle networks leave space for a moving title | 움직이는 제목을 피하는 두 겹의 파티클 망 |
| [Wing Handoff](Rigs/Wing_Handoff.aup2) | 分段振翅、笔画继承速度、正负电荷 | 羽ばたき、画の速度継承、正負の電荷 | Wing flex, stroke velocity and electric charges | 날개 휨, 획의 속도 상속 및 전하 |

## 精选效果动图

| [03 · 万象粒子](03_3D_Particles_Voxel_Audio.aup2) | [17 · 动力学实验室](17_Dynamics_Lab.aup2) | [18 · 三维摄影棚](18_3D_Studio.aup2) |
| --- | --- | --- |
| ![万象粒子](Previews/facets.gif) | ![动力学实验室](Previews/orbit.gif) | ![三维摄影棚](Previews/film.gif) |

03 在 00:26 展示近邻连接与三角面，17 在 00:08 展示中心引力，18 在 00:08 展示薄膜厚度变化。动图单独渲染。前两张取脚本计算的坐标，另绘连线、轨迹和配色，动力学增加到 24 个小球。第三张由 Mesh3D 绘制，加入环绕视角。

### 连续甩镜 · [高清 MP4](Previews/whip.mp4)

![六镜连续甩镜](Previews/whip.gif)

在相邻切点添加「高级转场 → 镜头运动转场」，将「镜头回弹与惯性」设为「惯性连甩 (Glide)」。相邻转场首尾相接，尽量让上一镜的运动方向延续到下一镜。需要落地感时改用 Bounce，需要越过目标再回摆时选 Elastic。强度设为 0 可恢复原有时序。

这六段连续甩镜使用原创三维画面，通过转场脚本的 Lua 和 HLSL 离线渲染。共用运动强度 100、交界柔化 22、拖影采样 32、拖影长度 114，其余参数沿用各自预设。惯性时长为首尾各自占转场的比例。

| 转场预设 | 甩镜加速幅度 | 惯性强度 | 惯性时长 | 其他调整 |
| --- | ---: | ---: | ---: | --- |
| 光学拉伸 · 右甩 | 130 | 11% | 34% | 默认 |
| 缩放 · 快速推进 | 126 | 9% | 38% | 旋转 +32°，缩放 −0.50 档 |
| 旋转 · 顺时针 | 144 | 10% | 34% | 旋转 −24°，缩放 +0.32 档 |
| 甩镜 · 斜上 | 116 | 9% | 34% | 旋转 +4° |
| 缩放 · 快速拉远 | 126 | 10% | 38% | 旋转 +36°，缩放 +0.45 档 |
| 甩镜 · 向左 | 114 | 11% | 34% | 旋转 +5°，平移距离 −32 |

## 18 个可编辑工程

[四语索引](Gallery.html) 顶部有 8 个可展开的分镜表，时间码按各工程的实际帧率计算。01–03 采用 1920 × 1080、60 fps，04–18 采用 1280 × 720、30 fps。08 和 13 含快速闪烁。

| 工程 | 定位与操作 |
| --- | --- |
| [01 二维运动设计](01_2D_MotionGraphics_Showcase.aup2) · 10 秒 | 第 2 层贝塞尔曲线图控制第 3 层标题，拖动第 4 层中间点改变星形轨迹。00:03 转入拼图和逐字延迟，00:06.5 开始重排网格。 |
| [02 电影灯光与调色](02_HDR_Cinema_Color_Lighting.aup2) · 10 秒 | 第 2 层点光源驱动第 7 层镜头耀斑。第 4 层金属粗糙度由 12 增至 62。切换第 8 层查看调色差异。 |
| [03 粒子实验室](03_3D_Particles_Voxel_Audio.aup2) · 52 秒 | 打开时定位到 **00:47，第 3 层**。只选一个「万象粒子」，把子动画改为「无」，再把叠加动作改为「无」，观察点、线、面如何同步变化。 |
| [04 光效](04_Shadow_and_Light.aup2) · 57 秒 | 00:45 修改 PULSE 文字看轮廓，00:49 看等离子弧，00:53 移动第 2 层点光源，切换第 3 层遮挡。 |
| [13 BPM 同步](13_BPM.aup2) · 100 秒 | 01:09 开始倒数，01:12 起依次演示四窗接力、错拍角窗、逐列特写和双色轮换。01:28 起用时间轴网格驱动多层动画。前段有快速闪烁。 |
| [17 动力学实验室](17_Dynamics_Lab.aup2) · 36 秒 | 00:00 落字，00:04 骨牌，00:08 中心引力，00:12 中心斥力，00:16 零重力下左右两枚磁体，00:20 摆杆、弹簧和电机。00:24 起依次为布料、软体、破碎。复制刚体时带上第 2 层物理场，同一组要用相同的物理场 ID。 |
| [18 三维摄影棚](18_3D_Studio.aup2) · 28 秒 | 每 4 秒换镜。依次调节金属粗糙度与环境反射、主光与阴影、薄膜、挤出文字、45 个立方体的间距、双模型相机视差和模型粒子化。 |

### 03 号的十段粒子练习

- 00:10、00:14、00:18 · 发射与力场。连续发射与三段生命周期、移动汇聚点与涡旋、粒子互撞。
- 00:22、00:26、00:30 · 点线面网络。对照同种子的飞行连线与三角面，再把 FLOW 换成自己的文字看像素释放。
- 00:34、00:38、00:42 · 逐粒附加动画。字符拆分、圆环残像、逐粒表达式与引力。可将 [Particle-Orbit.txt](Particle-Orbit.txt) 作为附加动画文件使用。
- 00:46 · 一个发射器同时设置弹入、上升螺旋和动态三角网。连线与三角面默认关闭，本镜头显式开启。

常规发射和部分子动画由 ParticleFX 计算。逐粒表达式、素材拆分和高级修饰组合自动进入脚本路径，同时模拟最多 3000 个主粒子。此时使用素材贴图和邻近点连接，采样、深度、材质及碰撞与 GPU 路径有差异。旧工程可继续读取原有的外接方式。

## 建议从这里开始

先看 [18 秒综合短片](15_Motion_Studio.aup2)。每 3 秒换镜，依次展示长阴影、相机视差、环形粒子、曲线与弹跳、节拍、描边标题。第 15 层有 5 个转场。替换标题或图形时保留同物件的后续效果即可。新工程用 1280 × 720、30 fps、48 kHz，不绑定外部文件。索引从 0 帧计数，宿主若从 1 计数，请加一帧。

| 工程 | 如何观察 |
| --- | --- |
| [04 阴影与光](04_Shadow_and_Light.aup2) | 第一个镜头为 980 像素实色长影。00:12 看 4096 像素，00:42 看 16384 像素的设定。画布和显存预算决定实际可见长度。 |
| [05 文字与运动](05_Type_and_Motion.aup2) | 逐字弹入、独立延迟、轨迹和拼贴。观察逐字与整层的差别。 |
| [06 形状与力场](06_Lens_and_Shapes.aup2) | 00:33 起依次是遮罩与模糊、流体与布料、扭曲链。尾部有贴图、点线面和粒子汇聚。 |
| [07 调色与故障](07_Finish.aup2) | 尾部比较 CrushJPG、随机宏块、运动估计、几何变换与波浪。播放几帧后再看历史效果。 |
| [08 自定义物件](08_Objects.aup2) | 00:03 放射冲击线。00:54 左右对照平滑与随机闪烁。右侧第 4 层速度为 1 时，刷新间隔 1 为逐帧重排，2 为每两帧重排。闪烁强度调到 0 或取消勾选即恢复平滑运动。 |
| [09 联动](09_Rigs.aup2) | 复制发送与接收图层时保持相同槽号，避免在同一时段重复占槽。 |
| [10 摄像机](10_Cameras.aup2) | 开头 9 秒是连续镜头 ORBIT。选第 2 层的空间曲线摄像机，可在九个关键位置分别调整机位和注视点，也可以单独设置 XYZ 轴的缓动。虚拟空对象在轨迹上叠加公转、俯仰、翻滚、距离和视角变化。00:24、00:27、00:30、00:33 用相同的五个点对比直线、Catmull–Rom、张力曲线和 B 样条。00:36 看分轴，00:39 看附加旋转与距离。00:21 和 00:42 分别追踪目标和机身。 |
| [11 转场](11_Transitions.aup2) | 从 00:03 起每隔 3 秒切换一次，每次持续 27 帧。带加号的片段是工程内的形状转场。00:24 菱形网点，00:30 扇形帷幕，00:36 斜楔，00:42 七叶光圈，00:51 圆形与六边形。数字仍对应原 QuickFX 编号。 |
| [12 缓动库](12_Easing.aup2) | 黄色为所选缓动，薄荷色为等速。包含全部 51 个常用选项和 4 种其他用法。索引图由实际脚本采样。 |
| [13 BPM 同步](13_BPM.aup2) | **有反色、快速闪烁及运动**。前段用 120 BPM 手动时钟演示 23 种样式和两种组合。音频面板与频谱两个片段需自行加有声素材。 |
| [14 GfxCore](14_GfxCore.aup2) | 逐个演示 8 个随插件提供的脚本。AudioKit 相关演示在 13 中，QuickFX 是搜索工具。 |
| [16 中间点对照](16_Midpoints.aup2) | 七个关键时刻分别在 0、21、57、75、134、153、179 帧。六排小球共用时间点，缩放全部经过，X 分别保留全部、只用首尾、跳奇数、跳偶数、自动 PCHIP、跳过第 1、3、4 个中间点并定格。第 6 秒起，贝塞尔曲线物件联动三排小球。 |

## 中间点怎么选

- 只让某个属性跳点，可在该属性选「常用缓动 → 中间点 → 按下方编号跳过」。第一个中间点为 1，首尾始终保留。跳过 1、3、4 可把起点和终点设为 1、3，间隔设为 2，再额外指定 4。
- 想减少折线拐角，可选「智能跨段缓动」的 PCHIP。自动模式会简化冗余点并保留停顿边界。需要精确经过的点可选全部保留。
- 16 号工程前 6 秒的六排小球共用时间轴。X 可以跨过中间点，缩放依然可以逐点变化。移动或删除时间轴上的点仍会影响其他属性，编号也会随插入和删除变化。
- **16 号 · 00:06–00:12**　选第 2 层的贝塞尔曲线物件，拖动手柄。三排小球的 X 都读取 1 号曲线槽。白色逐点缓动，黄色按时间与位置自动跳过共线的第 1、3、4 个中间点并保留两次转向，橙色只看首尾。三排的缩放都保留全部中间点。改动黄色小球的 X 后，自动跳过的点会重新计算。

## 03 开场

前 6 秒第 2 层相机只控制第 3 层模型，体素和示波器保留原有专用脚本。可在第 9 层加入有声素材，驱动第 6 层音频可视化器。后续十段粒子动画无需外部素材。

## Visual Previews

| 2D SDF + Mixbox + Jigsaw | HDR Cinema Radiance GI + Bloom |
|---|---|
| ![2D SDF Jigsaw Showcase](../Docs/assets/showcase_2d_sdf_jigsaw.png) | ![HDR Cinema GI Showcase](../Docs/assets/showcase_hdr_cinema_gi.png) |

| 3D Hardware PBR + GPU Particles | ColorIO 4-Way GPU Scopes + ACES 2.0 |
|---|---|
| ![3D PBR Particles Showcase](../Docs/assets/showcase_3d_pbr_particles.png) | ![ColorIO Scopes Showcase](../Docs/assets/showcase_scopes_audio.png) |

---

## Third-Party `aul2_sdk` Runnable Script Samples (`SDK_Samples/`)

Copy any `.anm2` file from [`SDK_Samples/`](SDK_Samples/) into your AviUtl2 `Script/` folder (also bundled inside the `Studio` and `Complete` `.au2pkg.zip` packages under `Plugin/GfxCore/SDK_Samples/`). Every sample follows the **zero-lock-in** contract: when Aul2Box is installed it uses GPU/AVX2/bus acceleration, and when Aul2Box is absent it falls back cleanly to vanilla AviUtl2 `obj.*` with zero errors.

| Sample Script | SDK APIs Demonstrated | Graceful Vanilla Fallback |
|---|---|---|
| [`01_SDK_FastBlurGlow.anm2`](SDK_Samples/01_SDK_FastBlurGlow.anm2) | `aul2.fx.blur`, `aul2.fx.glow`, `--filter` canvas safety | `obj.effect("ぼかし", ...)` & `obj.effect("発光", ...)` |
| [`02_SDK_BatchRingCards.anm2`](SDK_Samples/02_SDK_BatchRingCards.anm2) | `aul2.batch.quads`, `aul2.math.bezier_lut`, `aul2.math.ease` | Pure-Lua easing + single batched `obj.drawpoly(verts, 4, alpha)` |
| [`03_SDK_3DLightProject.anm2`](SDK_Samples/03_SDK_3DLightProject.anm2) | `aul2.scene.camera` (edit/render sync), `aul2.scene.light`, `aul2.scene.project` | `obj.getoption("camera_param")` + pure-Lua pinhole projection |
| [`04_SDK_AudioReactiveMask.anm2`](SDK_Samples/04_SDK_AudioReactiveMask.anm2) | `aul2.audio.level`, `aul2.audio.bpm`, `aul2.mem.publish`, `aul2.mem.read` | `obj.getaudio` spectrum + `obj.getinfo("bpm")` + `obj.copybuffer` |

See the full SDK documentation in [English](../Docs/en/THIRD_PARTY_SDK.md) or [简体中文](../Docs/zh-CN/THIRD_PARTY_SDK.md).

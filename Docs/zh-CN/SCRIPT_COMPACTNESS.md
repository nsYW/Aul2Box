# Script2 脚本紧致度审查

菜单入口中有 11,725 行 Lua 在隐藏段也能逐字找到，占菜单 Lua 的 21.8%。优先共享重复算法，保留旧入口的名称、参数编号和默认值。同一组参数声明可以从一份规格生成后放回各入口。

## 范围与工作量

扫描 `Script/` 中 53 个源码文件，包括 329 个 Script2 分节和 11 个 Lua 文件。文件位置从 `Script/` 开始，行号从 1 开始。此表不计原生二进制、语言包和测试。

|用途|分节或模块|参数与可见性|Lua 算法与调用|HLSL|元数据、空行与注释|
|---|---:|---:|---:|---:|---:|
|菜单入口|124|14,948|53,840|18,879|6,276|
|包内隐藏段|131|11,105|37,757|11,036|4,400|
|ExEdit 旧入口|55|692|2,669|330|364|
|引擎隐藏段|7|1,219|1,268|1,533|335|
|公共着色器|12|0|6|5,779|1,057|
|Lua 共享模块|11|0|28,931|0|2,543|
|合计|340|27,964|124,471|37,557|14,975|

204,967 行中，`--hide@` 占 UI 的 15,953 行（57.0%）。隐藏段依据 `--hidemenu` 和目录归类，包含旧工程兼容入口和被其他效果引用的实现。隐藏状态不能证明代码可以删除。Lua 包含函数定义、常量表、参数转换、算法及宿主调用，行数不能代表帧耗时。

## 精确重复

按路径、分节和行号建立连续 12 行窗口，保留缩进和行内注释，仅统一换行。空行、整行注释和类型边界会中断窗口。只统计已有相同窗口的后续出现，重叠行合并。文首的菜单行另按两边入口角色统计，不区分出现先后。下列是重复覆盖量，不能直接换算成可删除行数。

|类型|重复覆盖行|类型内占比|最长连续片段|第一处|第二处|
|---|---:|---:|---:|---|---|
|Lua|16,433|13.2%|403|`[Aul2Box_Pack]/@Aul2Box_Spectrum.obj2:681` 棒スペクトル|`[Aul2Box_Pack]/@Aul2Box_Spectrum.obj2:3577` 音声ビジュアライザー|
|UI|2,785|10.0%|630|`[Aul2Box_Pack]/@Aul2Box_Particle.anm2:8141` 画素3D展開|`[Aul2Box_Pack]/@Aul2Box_PixelCloud.anm2:3293` 画素3D展開|
|HLSL|1,178|3.1%|35|`[Aul2Box_Pack]/@Aul2Box_PixelCloud.anm2:2748` モザイク画|`[Aul2Box_Pack]/@Aul2Box_Stylize.anm2:10063` モザイク画|

以完整分节的有效 Lua 行序列再比一次，4 组完全相同，后续副本共 2,698 行。此口径忽略 UI、元数据、空行和着色器，与上表重叠。

|有效 Lua 行|各入口位置|
|---:|---|
|1,662|`[Aul2Box_Pack]/@Aul2Box_Particle.anm2:8136` 画素3D展開、`[Aul2Box_Pack]/@Aul2Box_PixelCloud.anm2:3288` 画素3D展開|
|484|`[Aul2Box_Pack]/@Aul2Box_Color.anm2:8244` 色取得、`[Aul2Box_Pack]/@Aul2Box_PixelCloud.anm2:1` 色取得|
|334|`[Aul2Box_Pack]/@Aul2Box_PixelCloud.anm2:2667` モザイク画、`[Aul2Box_Pack]/@Aul2Box_Stylize.anm2:9983` モザイク画|
|218|`[Aul2Box_Pack]/@Aul2Box_LayerBus.anm2:1317` ボーンIK、`[Aul2Box_Pack]/@Aul2Box_Lens.anm2:7906` ボーンIK|

按完整着色器正文逐字比对，409 处声明有 405 份不同正文。以下总行数包含正文内的注释和空行。GfxCore 编译目录已按名称检查冲突，主要风险是多处维护时改漏。

|着色器|每份正文行数|位置|
|---|---:|---|
|`ps_pc_recolor_bus`|64|`[Aul2Box_Pack]/@Aul2Box_Color.anm2:8344` 色取得、`[Aul2Box_Pack]/@Aul2Box_PixelCloud.anm2:102` 色取得|
|`ps_boundary_noise_blur`|108|`[Aul2Box_Pack]/@Aul2Box_Mask.anm2:2819` ハーフトーン抜、`[Aul2Box_Pack]/@Aul2Box_Mask.anm2:6252` 影とリム光、`[Aul2Box_Pack]/@Aul2Box_Mask.anm2:7818` 特殊クリップ|
|`ps_pc_mosaic_art`|132|`[Aul2Box_Pack]/@Aul2Box_PixelCloud.anm2:2698` モザイク画、`[Aul2Box_Pack]/@Aul2Box_Stylize.anm2:10013` モザイク画|

## 入口与分库风险

- 296 个分节或模块共 704 行直接加载 `aul2box`，其中包含保护调用。另有 159 行相同的 `_abgpu` 包缓存查询，以及 329 行以 `package.path` 赋值开头的代码，含路径恢复。这些是静态出现次数，不能推断每帧加载次数。
- 局部函数声明数量为 `safe_require` 29、`safe_clamp` 153、`safe_num` 98、`safe_int` 71、`hex_rgb01` 63、`quat_rot` 24。同名函数的越界、非有限数和缺省值策略需要单独核对。
- 已调整 `[Aul2Box_Pack]/@Aul2Box_Spline.obj2:76` 滑らか曲線 等 9 个独立入口，先尝试加载，必要时临时补上脚本目录和上级目录，恢复搜索路径后再使用缓动，移除永久追加路径和重复加载。
- 检查 `aul2box.lua:7590` aul2box 的初始化顺序。初次审查时，在调用初始化函数前就设置了加载完成标志。隔离 LuaJIT 中让 `particle_rt` 首次初始化抛错，第二次换成成功实现，读取 `B.text_beat` 得到 `first=false retry=true result=nil calls=1`。已修复。失败时恢复入口及加载状态，复测得到 first=false retry=true result=function calls=2。
- 文字动画 `aul2_lib/particle_rt.lua:725` particle_rt、网格绘制 `aul2_lib/particle_rt.lua:4254` particle_rt 和环形频谱 `aul2_lib/particle_rt.lua:5045` particle_rt 都在同一粒子模块。首次调用其中一项就会加载整个模块。先按文本动画、网格、音频测冷启动，再决定分库边界。
- `aul2box.lua:6047` aul2box 与 `aul2_lib/particle_rt.lua:6083` particle_rt 保留相同的短四元数旋转实现。可复用 `B.quat_rotate`，先核对参数顺序、坐标系和是否归一化。

## 建议的精简顺序

|顺序|精简点|回归要求|
|---|---|---|
|1|保留已修复的重试逻辑，进一步统一新旧入口的加载函数。|模拟缺模块、加载抛错和下次成功，核对路径与已有定制函数。|
|2|将完整 Lua 相同的入口改为共享实现，保留各自的参数表。先做像素展开和取色。|同一素材和种子，比对可见入口与旧工程的画面、Alpha 及引用层。|
|3|粒子积分及分裂有 251 行连续重复。`[Aul2Box_Pack]/@Aul2Box_Particle.anm2:4484` 粒子本体 与 `[Aul2Box_Pack]/@Aul2Box_Particle.anm2:13267` 粒子出力。|同种子顺播、跳帧、停止、粒子修饰器与碰撞。|
|4|频谱条和灯格批量绘制有 403 行连续重复。`[Aul2Box_Pack]/@Aul2Box_Spectrum.obj2:681` 棒スペクトル 与 `[Aul2Box_Pack]/@Aul2Box_Spectrum.obj2:3577` 音声ビジュアライザー。|核对镜像、峰值、灯格和临时缓冲恢复。|
|5|遮罩擦除顺序有 143 行连续重复。`[Aul2Box_Pack]/@Aul2Box_Mask.anm2:1420` マスクと切り抜き 与 `[Aul2Box_Pack]/@Aul2Box_Mask.anm2:7201` 解析ワイプ。|校验首尾帧、随机种子与反向次序。|
|6|NURBS 与弧长查找表有 121 行连续重复。`[Aul2Box_Pack]/@Aul2Box_Spline.obj2:268` 滑らか曲線 与 `[Aul2Box_Pack]/@Aul2Box_Spline.obj2:4379` パスと曲線。|校验闭环接缝、重复控制点和速度。|
|7|同名同正文着色器从单一源码生成，保留 Script2 入口作用域。|同时测试 GfxCore 静态库和宿主直接编译。|
|8|给重复 UI 建一份参数定义，生成时展开分组、可见性和四语文案。|比较参数名、顺序、默认值、枚举 ID 及每种模式的显示条件。|

## 复查

在工程根目录执行 `python -B Tools/audit_compactness.py` 可查看当前统计，`--check` 检查文档是否过期，`--write` 更新本报告。`--probe-lazy` 使用 `LUAJIT_DLL` 指定的运行库，在新建的独立虚拟机内复现初始化失败，修复后的期望结果为 `first=false retry=true result=function calls=2`。

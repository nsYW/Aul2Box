# AviUtl2 示例导出回归

在仓库根目录使用 Windows、MSVC x64、Python 3.11 以上版本和 NumPy。可选的无损封装需要带 FFV1 的 FFmpeg。测试插件只用于专用便携实例，依赖包含 `EDIT_HANDLE::output_file` 的宿主，已在 2.1.24 验证。不要将测试插件放入日常使用的插件目录。

首轮会在输出目录内编译插件，复制宿主程序文件，并把待测完整安装包展开到独立的 `portable/data` 目录。首次启动可用 `--interactive` 查看宿主的确认窗口。选择尚不存在的输出目录，每轮预留约 11.2 GB。再次使用同一测试目录时，等上轮进程退出后再启动，且只复用相同安装布局的包。不要把正式宿主数据目录指定为 `--profile`。

```powershell
$hostDir = "D:/software/AviUtl2"
$pkg = "release/Aul2Box_Complete_v1.0.1-rc.3.au2pkg.zip"
$qa = "Tools/host_regression"
python "$qa/run.py" --host $hostDir --package $pkg --out qa-first --interactive
python "$qa/run.py" --host $hostDir --package $pkg --out qa-second --profile qa-first/portable
foreach ($n in "01","02","03") {
    python "$qa/compare.py" "qa-first/$n" "qa-second/$n" "qa-reports/repeat$n"
    if ($LASTEXITCODE) { throw "Mismatch $n" }
    python "$qa/lossless.py" "qa-first/$n" "qa-movies/$n.mkv"
    if ($LASTEXITCODE) { throw "Codec validation failed $n" }
}
```

每个用例保存输入工程、宿主回写副本、原始视频、PCM、轨道清单和输出事件。默认检查 600 帧完整性、音频长度、宿主错误、同一工程和所有画面字节。CSV 的帧号从 0 起算。JSON 记录输入和音频 SHA-256、不同帧数、变化像素数及误差。比较已知输入更改或旧版自身波动时才使用 `--allow-input-change`、`--allow-host-errors` 或 `--measure-only`。新版本重复性验证不使用这些参数。

8K 模糊长采样用 `test_perfopt_d3d11.exe <PerfOpt.aux2> --tail-bench`。六组分辨率及半径对照用 `--blur-bench`。测量时避免同时运行宿主渲染。

旧版脚本、原 DLL 和多角形逐帧对照见[两代宿主的隔离回归](legacy/README.md)。

## Mesh3D 多视角和深度

这里使用已安装 Aul2Box 的 AviUtl2，无需加载上面的测试插件。请在独立的测试目录下指定尚未使用的文件名。

    python -B Tools/host_regression/mesh_scene.py generate F:/CodexTemp/mesh-test/Mesh3D-Depth.aup2

用 AviUtl2 打开生成的工程，保持 640×360、30 fps，选择文件导出中的 AVI 文件导出，以无压缩 RGB24 输出所有 216 帧。

    python -B Tools/host_regression/mesh_scene.py verify F:/CodexTemp/mesh-test/Mesh3D.avi --report F:/CodexTemp/mesh-test/Mesh3D-results.json

每段有 12 个固定视角。检查器逐像素比较 6 组图层换序结果，检查单模型、粗糙度和透明度对照是否有变化，并拒绝空帧及组内重复视角。对照检查用于识别参数失效，不能证明材质与其他渲染器一致。

右键拖动属于独立的编辑视角测试。暂停在第 1 帧，启用编辑视角，绕到背面。球和方块应交换左右位置，立方体的侧面应随拖动显露。回到正式摄像机后再核对材质和前后遮挡。

### 回放右键绕转轨迹

轨迹 CSV 首行为 `eye_x,eye_y,eye_z,focal_px`。前三列使用 Mesh3D 世界坐标，焦距以 640×360 画面中的像素为单位。回放以原点为目标，保持水平，位置按宿主轨道精度保留两位小数。平移目标或带滚转的机位需要额外的姿态数据。

    python -B Tools/host_regression/mesh_scene.py generate F:/CodexTemp/mesh-test/Orbit.aup2 --orbit F:/CodexTemp/mesh-test/poses.csv

在 AviUtl2 中用时间轴摄像机完整导出无压缩 RGB24 AVI。前半段按原顺序绘制，后半段交换两层并重复机位。

    python -B Tools/host_regression/mesh_scene.py verify F:/CodexTemp/mesh-test/Orbit.avi --orbit F:/CodexTemp/mesh-test/poses.csv --report F:/CodexTemp/mesh-test/Orbit.json

AVI 检查只比较图层换序、运动与空帧。另可运行原生测试，用相同轨迹在 256×256 测试画布上对比模拟编辑投影与时间轴相机，三组透明度均要求 FP16 画面完全一致。

    test_mesh3d_d3d11.exe C:/ProgramData/aviutl2/Plugin/Mesh3D/Mesh3D.aux2 --orbit F:/CodexTemp/mesh-test/poses.csv

直接验证宿主编辑视角时，需要在右键旋转期间另行采集界面标线叠加前的帧缓冲。发行插件不记录用户画面。

### 平移、滚转与极点

    python -B Tools/host_regression/mesh_scene.py generate F:/CodexTemp/mesh-test/Extreme.aup2 --extreme --editor-dir F:/CodexTemp/mesh-test/Edit
    python -B Tools/host_regression/mesh_scene.py verify F:/CodexTemp/mesh-test/Extreme.avi --extreme --report F:/CodexTemp/mesh-test/Extreme.json

先在 AviUtl2 中完整导出总工程为无压缩 RGB24 AVI，再运行第二条命令。前 36 帧覆盖 9 组相机位置和目标点，每组的滚转角依次为 0°、37.25°、180°、−90°。后 36 帧交换两个模型所在图层。检查器要求前半段每帧都不同、无空帧，且图层换序后 RGB24 逐像素相同。

自由视点在一个合成中只保存一组位置和目标点。逐个打开 Edit 中的 9 个小工程，在灰色摄像机图标的自由编辑模式下暂停，用方向键逐帧查看。每个工程各有 4 帧。自由编辑时用首个共享深度的 Mesh3D 模型上的“编辑视角滚转”，导出时用摄像机控制的“斜度”。前者默认 0°，仅影响该组 Mesh3D 模型，宿主网格不会跟着滚转。

完全竖直时，宿主投影保留了高度和上下方向，丢失了水平坐标。Mesh3D 在载入工程时按合成读取 `display.camera`。移动时用可测的视点和视线更新旋转中心，经过极点时保留该中心的 X、Z。时间轴摄像机的高度和朝向相同也不能证明它与自由视点重合。

如果从头到尾都保持完全竖直，宿主投影无法反映新增的纯水平位移。此时保留已知中心，投影恢复后再更新。缺少工程记录和有效观测时，自由视点求解会报告失败，交给原有的宿主绘制路径处理。

### 独立自由视点与极点穿越

    python -B Tools/host_regression/mesh_scene.py generate F:/CodexTemp/mesh-test/Poles.aup2 --poles --editor-dir F:/CodexTemp/mesh-test/PolesEdit
    python -B Tools/host_regression/mesh_scene.py verify F:/CodexTemp/mesh-test/Poles.avi --poles --report F:/CodexTemp/mesh-test/Poles.json

总工程为 128 帧。16 个编辑工程各有 8 帧，相机轨道故意偏移 X −240、Z +128 像素，高度、朝向和自由视点相同。自由视点依次覆盖上下极点的多组平移位置和穿过极点的五个采样点，水平偏移依次为 −12.5、−0.01、0、+0.01、+12.5 像素。各组先测试四个滚转角，再交换图层复测。

以 0 为起点，编辑工程编号 i 的第 j 帧对应总工程的第 `4*i + j%4 + 64*(j//4)` 帧。检查器验证完整 AVI、画面变化和换序结果。自由视点与正式画面的比较需要额外采集叠加标线之前的帧缓冲。按工程加载的视点序列与鼠标连续拖动属于两项独立测试。

## 内置媒体的自动接入回归

使用 AviUtl2 2.1.24 的独立便携测试目录。准备非系统盘的空白测试目录，放入宿主程序及运行库，在根目录建立空文件 `qa.marker` 和 `data` 目录。在 `data/Plugin` 下按安装布局放置 GfxCore 和 Mesh3D。用本目录 `run.py` 的 `compile_client` 在独立编译目录构建当前 `export.cpp`，仅将生成的 `export.aux2` 复制为该测试目录中的 `data/Plugin/QAExport.aux2`。此客户端只供隔离环境使用。首次授权请在该测试目录按宿主正常流程处理。

已有授权的隔离环境可以原地复用。先确认宿主已退出，核对 `qa.marker`、插件路径和版本。保留该目录及其宿主设置，不复制授权配置。后续编译、对照报告和其他中间产物另用非系统盘上的独立目录。以下命令中的路径替换为保留的测试目录，不要传入工作工程或个人安装目录。

```powershell
python -B Tools/host_regression/standard_output.py --profile "F:/CodexTemp/本轮独立目录/portable"
```

脚本会设置当前子进程的测试标记和临时目录。它要求没有同名工程及原始帧，逐组打开临时工程、记录标准绘制成功数及回退数、验证导出完整性和非黑画面，逐帧比较 BGR 摘要，再清理该组生成的帧、音频和快照。基础图形比较 180 帧的原生和自动模式。三层交叉测试比较六种排列各 30 帧的输出，另检查摄像机确实移动。60 层透明测试比较正序、倒序与交错顺序各 12 帧，并核对中心像素的理论颜色。若进程超时，工具保留该实例的文件并显示 PID，避免删除仍在使用的输出。

### 内置效果与上层剪贴

在同一个已授权目录运行以下命令，需要 NumPy。

```powershell
python -B Tools/host_regression/standard_output.py --profile "F:/CodexTemp/本轮独立目录/portable" --filters
```

对照工程在空顶层使用原生组控制，保持下方物件的图层编号不变，避免振动的随机序列改变。第一组让 46 种效果各持续 3 帧，第二组让带模糊的方形给圆形提供 18 帧剪贴遮罩。工具检查保存后的效果名、参数值和剪贴标记，并比较每个像素。自动组必须分别处理 276 次和 54 次回调，回退数为零，BGR8 每通道最大差值不超过 1。回调数包含完全透明时跳过的绘制及单独的 A8 遮罩写入。

### 独立物件、剪贴、摄像机与 120 层透明

以下测试在同一独立环境运行，依赖 NumPy。

```powershell
python -B Tools/host_regression/layer_cases.py --profile "F:/CodexTemp/本轮独立目录/portable"
```

先把 3 张 50% 透明度的平面紧邻排列，再将它们按正序和倒序每隔 80 层排布。三种配置都要求每帧 3 次标准绘制、零回退，画面哈希相同。工具还会核对宿主保存的快照中是否保留了测试所用层号。

二维对照有 17 组，包括 3 × 2 物件分割、独立平铺、分离阴影、逐字文本、上游与下游特殊混合、专用遮罩和内层组变换。同一批用例分别在紧邻图层和间隔 80 层的布局下运行，每种布局要求 156 次标准绘制、零回退，二维最大通道误差不得超过 1。移动摄像机下另测 7 组独立物件及嵌套变换、13 种混合模式，报告逐像素误差并检查快照与实际回调数。3D 的颜色与宿主存在差异，不能把这项结果作为像素一致的证明。最后用 120 张透明平面验证三种排列，要求中央颜色与解析值相差不超过 1，且调换排列后整帧哈希不变。测试生成工程仅写在指定配置目录里。

### 内置动画逐帧对照

```powershell
python -B Tools/host_regression/motion_cases.py --profile "F:/CodexTemp/本轮独立目录/portable"
```

在相同图层上对照 16 种内置动画，每项 6 帧。原生对照用目标层数为零的组占住首层。自动组应有 192 次提交且无回退。检查工程快照中的效果名，按帧统计 BGR8 最大通道差、变化像素数和平均绝对误差。倒伏、横向展开等运动存在局部采样误差，阈值用于发现回归，不代表逐像素一致。

加上 `--sampling` 可单独验证 46 组缩放、平面旋转和倾斜角度，覆盖加强采样的临界值。平面旋转和缩放要求最大通道差不超过 1，倾斜角度单独检查。

### 原生与自动合成取帧对比

在上述独立环境可运行三轮交替对照。每组使用同一份素材和变换轨道，原生对照在生成临时工程时将物件层号整体减一以占用顶层。不会编辑原文件。测试检查每轮内的输出帧数、非黑画面、预期提交计数和各路径在不同轮次间的帧摘要。基础图形要求与原生完全相同，多层混合和深度场景单独报告差异帧数。

```powershell
python -B Tools/host_regression/standard_output.py --profile "F:/CodexTemp/本轮独立目录/portable" --benchmark 3 --pixels
```

四组工程分别测试基础图形、25 层混合、移动摄像机和 60 层透明叠加。加上 `--pixels` 时需要 NumPy，首轮逐帧比较所有 BGR8 像素。参考帧临时文件在指定目录中创建，比完首轮立即关闭并删除。后续各轮分别核对原生和自动路径的每帧摘要。报告中的 `changed_pixels` 是整段有差异的像素数，`over_one` 统计任一通道差值大于 1 的像素数，`mean_abs_delta` 是所有通道的平均绝对差。省略 `--pixels` 可只查帧摘要和计时。

测试输出的 video_us 是每次完整导出在取帧函数内的累计微秒数。写盘和启动时间未计入，不能当成播放器帧率。实际数据见[渲染审查](../../Docs/zh-CN/RENDER_AUDIT.md)。

### 首层已有素材时的脚本提交

使用同一套已授权的 GfxCore、Mesh3D 和 QAExport，执行下列命令。

```powershell
python -B Tools/host_regression/script_cases.py --profile "F:/CodexTemp/本轮独立目录/portable"
```

临时工程用内置脚本控制执行 `aul2box.lua` 中的提交函数，直接从宿主加载 GfxCore 模块。测量静态图形、平移、后续模糊、移动摄像机、13 种混合、三色调着色器和 Kawase 辉光。后两个对照执行同一 GPU 效果，由宿主完成最后绘制。另用共享组核对摄像机结果。检查导出帧、无黑帧、混合类型、提交数与预期的回退数。不会在隔离目录安装额外脚本。用 `python -B Tools/test_lua_present.py` 另测套件内的 9 个脚本入口，这部分使用模拟宿主。

### 共享组、内置效果与离屏批量绘制

在同一套已授权的独立环境中顺序执行。每次导出后清理临时工程、视频和对照帧。每个目录同一时间只能运行一个宿主进程。

```powershell
$profileDir = 'F:/CodexTemp/本轮独立目录/portable'
python -B Tools/host_regression/draw_cases.py --profile "$profileDir"
python -B Tools/host_regression/effect_cases.py --profile "$profileDir"
python -B Tools/host_regression/effect_cases.py --profile "$profileDir" --lens-wide-sweep
python -B Tools/host_regression/frame_draw_cases.py --profile "$profileDir"
python -B Tools/host_regression/draw_options_cases.py --profile "$profileDir"
python -B Tools/host_regression/camera_draw_cases.py --profile "$profileDir"
python -B Tools/host_regression/camera_billboard_cases.py --profile "$profileDir"
python -B Tools/host_regression/camera_blend_cases.py --profile "$profileDir" --coplanar
python -B Tools/host_regression/coplanar_order.py --profile "$profileDir"
python -B Tools/host_regression/radial_cases.py --profile "$profileDir"
python -B Tools/host_regression/noise_cases.py --profile "$profileDir"
python -B Tools/host_regression/random_raster_cases.py --profile "$profileDir"
python -B Tools/host_regression/group_coverage.py --profile "$profileDir"
python -B Tools/host_regression/layer_cases.py --profile "$profileDir"
python -B Tools/host_regression/bind_cases.py --profile "$profileDir"
python -B Tools/host_regression/bind_cases.py --profile "$profileDir" --present
python -B Tools/host_regression/bind_cases.py --profile "$profileDir" --exedit --present
python -B Tools/host_regression/camera_coverage.py --profile "$profileDir" --full
python -B Tools/host_regression/sprite_cases.py --profile "$profileDir"
python -B Tools/host_regression/sprite_cases.py --profile "$profileDir" --dense
python -B Tools/host_regression/sprite_cases.py --profile "$profileDir" --mesh
python -B Tools/host_regression/blend_cases.py --profile "$profileDir"
python -B Tools/render_coverage.py --check
```

- `draw_cases.py` 对比 10 组实际输出，另查 57 个单图分节及画面外入场的单副本条件。用 `--only sparse` 可单测相隔 80 层的前一物件读取。
- `effect_cases.py` 从工作区读取效果包装函数。145 帧各含两个物件，只有收到 GPU 成功回执才提交最终图像。`--lens-wide-sweep` 按 5 批对比 1 至 1000 的整数半径，另测舍入和上限，合计 1003 帧。
- 对 `effect_cases.py` 或 `frame_draw_cases.py` 加上 `--matched`，会再导出一份含相同内嵌库、仍用原物件调用的对照。先核对这份对照和不带库的原始帧哈希完全一致，再比较三组视频处理时间。计时包含脚本解析成本，不能当成独立 GPU 耗时。
- `blend_cases.py` 对照正常绘制与特殊混合。画面和后接模糊的效果链各 65 帧，临时缓冲 90 帧。每种模式覆盖图片、三角形、28 项顶点色表格、同批重叠和纹理四边形。比较所有 BGR 通道，核实提交回执。
- `sprite_cases.py --mesh` 使用 60 帧确定性的 64 × 64 网格，比较宿主、展开的三角形和直接提交 XYZ 的输出。该项只测绘制，不计物理模拟。
- `camera_billboard_cases.py` 对比 48 帧。覆盖独立和成组的图片、三角形及四边形，核实三种广告牌朝向均生效。
- `camera_blend_cases.py` 覆盖 13 种混合模式。744 帧常规对照的各通道最大差为 1。斜视下 24 帧同深度重叠批次单报宿主差值。加 `--coplanar` 后还会导出 26 帧共面独立绘制对照。两类共面测试均使用以下物理前后顺序检查。
- `coplanar_order.py` 以原版相机导出的 Z 偏移 −0.125 与 +0.125 为前后顺序参照，BGR 最大通道差超过 30 的像素参与判别。复杂图元与分组仅检查上下左右相邻像素也能区分顺序的区域，减少参照位移造成的边缘变化。完全共面时应更接近前置参照。脚本还会回放两种非零深度，要求全帧最大通道差不超过 1。
- `radial_cases.py` 检查偏心放射模糊的接入条件和画面，使用 `--benchmark` 可追加大半径计时。
- `camera_draw_cases.py` 将原始脚本和本地绑定脚本各导出 208 帧。固定或移动摄像机各测普通与分组场景，核对 240 次画面回执。所有普通采样通道最多相差一级。点采样单帧最多允许 4 个像素超出一级，通道差至多三级，单独报告。
- `noise_cases.py` 对照列噪声的两条尺寸门槛和奇偶尺寸，检查加速和回退次数。默认输出 640 × 360，`--benchmark` 另测大图。
- `draw_options_cases.py` 每批检查 4 组，每组 45 帧。含越界 UV、五种采样器、正反面、法线、强制混合、组变换、临时缓冲、单位矩阵组和带关键帧的嵌套组。检查逐像素差异和成功回执。
- `random_raster_cases.py` 比较两种宽度的波形标尺，并用 3839 × 2160、3840 × 2160、3841 × 2161 和 2160 × 3840 的输入检查门槛。比较区域是 640 × 360 的导出画面。
- `frame_draw_cases.py` 对比三种物件姿态下的 45 个脚本。包含屏幕直接绘制、纹理和顶点色、三角形和四边形、连续提交、两次绘制间改变图像，以及插件点采样。每种姿态要求 51 次脚本绘制回执，逐像素通道差最多为 1。
- `group_coverage.py` 核对组绘制、分片、嵌套剪贴和相机回退。用 `--only camera-base` 验证两层和三层共面图，用 `--only camera-split` 验证分割、循环贴图与独立阴影。共面组会逐帧导出各自的轮廓，重叠区外仍要求最大通道差不超过 1。
- `layer_cases.py` 逐像素对照特殊混合、独立分片、文字、阴影和深度顺序。2D 和 13 种相机混合检查峰值 1。相机独立物件另报每项误差，120 层透明物件按三种顺序比较帧哈希。
- `bind_cases.py` 分别在奇数、偶数尺寸的临时缓冲调用 31 种原写法。每帧核对成功回执数，`--present` 另测终端合成，均要求单通道最大差值不超过 1。加上 `--exedit` 切换到集中线、扇形和单副本画面外入场的 12 帧对照。
- `camera_coverage.py --full` 追加完整的 180 帧环绕。短抽样会漏掉第 105 帧的轮廓测试。另检验 3 组 9 帧的调用路径及 6 组 10 帧的交叉遮挡，检查深度顺序、无关物件隔离和逐像素误差。
- `sprite_cases.py` 依次导出原始脚本、插件 GPU 和强制 SDK 路径，通过计数器确认分支。第 0 到 47 帧逐组测试纹理四边形、色彩四边形、色彩三角形、纹理三角形，余下 29 帧覆盖缩放和长宽比。`--dense` 额外单测逐块变更透明度时的顶点容量。
- `render_coverage.py --json` 提供源码位置。修改分发或增加脚本后用 `--write` 生成清单。

## 极限批次和剪贴

在已授权的测试实例上，以下命令逐项运行。第一项校验图元序号跨越低位边界后能否保持原有顺序。第二、三项对照无共享组的宿主输出。最后两项启用严格阈值，任何超差都返回失败。

```powershell
python -B Tools/host_regression/ordered_batches.py --profile $qa
python -B Tools/host_regression/camera_blend_cases.py --profile $qa --max-input
python -B Tools/host_regression/camera_blend_cases.py --profile $qa --limits
python -B Tools/host_regression/camera_blend_cases.py --profile $qa --mixed-input
python -B Tools/host_regression/camera_blend_cases.py --profile $qa --mixed-quads
python -B Tools/host_regression/layer_cases.py --profile $qa --strict-clips
python -B Tools/host_regression/half_output.py --profile $qa --exact
```


### 转换精度与换段

先设置 `$qa` 指向已授权的隔离目录。保持首轮原版为参照，查看两边各自的重复导出。只在同一时间运行一个实例。测试目录的相机脚本和共享库需要与工作区一致。

`--layer-ramp` 从 1 层逐帧增加到 60 层，使用同一组相机和透明素材。核对 1,830 次提交和每帧全画幅 RGBA16F。单独运行时可加 `--exact` 检查每一位。

当首轮比较中某帧有 1 到 16 个像素的通道绝对差超过 1/255 时，`outlier_samples` 记录帧号、从零开始的图像坐标和两边的预乘 RGBA。每个用例最多记录 256 个样本，只收录能完整放下的帧。`frame_errors` 仍统计全部差异，包括大范围换序和未收录的样本。

```powershell
python -B Tools/host_regression/half_output.py --profile $qa --layer-ramp
python -B Tools/host_regression/half_output.py --profile $qa --sampling --strict
python -B Tools/host_regression/half_output.py --profile $qa --polygons --strict
python -B Tools/host_regression/half_output.py --profile $qa --sweep --strict
python -B Tools/host_regression/half_output.py --profile $qa --depth-offsets --host-repeats 1 --active-repeats 1 --exact
python -B Tools/host_regression/half_output.py --profile $qa --wide-offsets --strict
python -B Tools/host_regression/half_output.py --profile $qa --holds --exact
python -B Tools/host_regression/half_output.py --profile $qa --group-components --active-repeats 1 --stable
python -B Tools/host_regression/half_output.py --profile $qa --stacked-clips --host-repeats 1 --active-repeats 1 --stable
python -B Tools/host_regression/half_output.py --profile $qa --stacked-matrix --stable --active-repeats 1 --host-repeats 1
python -B Tools/host_regression/half_output.py --profile $qa --stacked-stress
python -B Tools/host_regression/half_output.py --profile $qa --offset-cuts --active-repeats 1 --stable
python -B Tools/host_regression/half_output.py --profile $qa --clip-cuts --host-repeats 1 --active-repeats 1 --exact
python -B Tools/host_regression/group_coverage.py --profile $qa --only deep-masks
python -B Tools/host_regression/group_coverage.py --profile $qa --only deep-color
python -B Tools/host_regression/transition_kernels.py --profile $qa
```

`--stacked-clips` 测四组原有的层数和混合方式。`--stacked-matrix` 保持同一层数的坐标与深度偏移不变，补测剩下 12 组。层数为 2、17、33、65，混合为普通、加算、乘算和滤色。用 `--stable` 检查静止镜头下切点前后的插件帧及重复导出。原版自身的换序与两边的像素差分别记录。`--stacked-stress` 在六个插件工程中每三帧重新开始内层组，共 1,152 帧。该项只检查插件导出的稳定性。

`deep-color` 用 65 层组、斜切模糊遮罩和四种特殊混合检查分割图形与文字。每帧须同时看得到原版和插件绘制的前景。`transition_kernels.py` 在脚本控制中直接提交亮度键和模糊滑动着色器，检查派发状态及画面变化。完整场景切换另测。

`--holds` 固定斜视第 25 帧的相机，分别在 0、+0.01、+0.10 三个深度上切换嵌套剪贴组。`--clip-cuts` 固定相机与画面内容，分开控制两个物件和组控制的换段。帧索引从 0 开始，`host_changes` 与 `plugin_changes` 表示各自第一次导出和同一导出首帧的差异。静止画面出现变化或与原版不同都会触发严格检查。保留超限时的 JSON 输出。

`--group-components` 固定相机和两张素材，每三帧重启内层组，依次测无变换、平移、旋转、缩放和组合。每组 192 帧。`--stable` 要求插件同一轮静态画面不跳变，重复导出还须与插件首轮逐帧相同。原版和插件间的所有差异仍写进 JSON。可同时加 `--strict` 检查 1/255 阈值，或用 `--exact` 检查逐位一致性。

`--offset-cuts` 对同一组控制保留组合变换，只改变下方素材的 Z，依次为 −0.01、+0.01、−0.10、+0.10。每组三帧一段，共 64 段。核对 `host_changes` 与 `plugin_changes` 可区分两方各自的换序。

`--stacked-clips` 保留索引 24 的镜头和两个剪贴物件，分别放进 2、17、33、65 层带位移和旋转的分组。最内层每三帧重启，四组分别采用普通、加算、乘算和滤色。每组 24 帧，要求 48 次标准绘制和零回退，检查工程另存结果中实际启用的特殊混合。

`--mixed-input` 逐项改动最后一个三角形的 XYZ 和 RGBA。`--mixed-quads` 逐项改动第 64 或 65 个四边形的 XYZ 和 UV。两者都测静止与移动相机，分别导出 42 和 80 帧。加入 `--plugin-first` 可交换导出顺序，加入 `--pixel-report` 和新的 CSV 路径可保留逐帧差异。

`standard_output.py --benchmark 3` 可加 `--pixel-report` 和新的 CSV 路径，记录首对的全部帧并复核后续成对导出的摘要。`camera_blend_cases.py` 可分别选择 `--installed`、`--limits`、`--max-input`、`--instances`，每次给 `--pixel-report` 一个新路径。第二轮加 `--plugin-first` 交替顺序。批次测试的 case 0 为静止，case 1 为移动。

在 `--installed` 后加 `--sequence` 可把九个常规相机用例按原顺序放到同一工程的 744 帧中。每段使用各自的物件和相机。逐帧记录仍按原用例编号和段内帧号写出，便于与九次独立导出比较。计时仅覆盖整个工程，须和分开导出的耗时分列。检查两种导出顺序下的 1,135 次脚本提交、回退数和逐帧差值。

## 跨物件传递与单色化

以下命令使用已获准的隔离配置，输出目录须在非系统盘且本次新建。每个 CSV 文件必须尚不存在。每次只运行一个宿主。

```powershell
python -B Tools/host_regression/trajectory_bus.py --profile $profile --output "$work/linear.csv"
python -B Tools/host_regression/trajectory_bus.py --profile $profile --curve --output "$work/curve.csv"
python -B Tools/host_regression/scene_buffers.py --profile $profile --output "$work/layers.csv"
```

289 号测试从工作区读取实际轨迹发布及跟随代码。在两个独立的内联脚本中运行，名义时长 15,400 帧，采样率为 500%，导出 11 个指定位置。直线对照解析位置与角度。曲线测试包含三维控制点、摆动和重力，对照同一脚本内的完整求值。两者都要求 8 位 BGR 逐像素一致。

235 号测试分别运行共享图像发布端和三路合成端，前景在当前物件和第三个槽位之间切换。原版对照使用相同尺寸的三张半透明画面顺序绘制。内联控制不能加载 Lua 模块，因此测试从源码抽取总线和提交函数。每帧要求两次原生着色器回执，禁用测试脚本内的其他着色器路径，逐通道容差为 1。上述用例不覆盖完整菜单交互。一代与二代单色化的运行方式见 `legacy/README.md`。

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

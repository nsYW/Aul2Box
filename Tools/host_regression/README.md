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

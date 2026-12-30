# 两代宿主的隔离回归

仅供开发测试。目录中的代码不进入发行包。不要向日常使用的宿主安装测试滤镜，测试副本也不要作为日常编辑器使用。

## 环境

Windows、MSVC、Python 3.11 或更高版本、NumPy、Pillow。测试程序只从指定的本地副本读取宿主和旧依赖。旧脚本和 DLL 会以本机进程运行，请只使用可信的来源。单独的工作目录可以隔离配置，无法限制原生代码的文件访问权限。

| 环境变量 | 内容 |
| --- | --- |
| `AUL2_QA_OUT` | 已创建的测试目录，使用简短的 ASCII 路径。四轮完整对照和新版入口导出需要约 16 GB 空间 |
| `AVIUTL1_DIR` | 旧版宿主所在目录，含 ExEdit、lua51、rikky_module、rikky_memory 和 `exe_files/ffmpeg.exe` |
| `AUL2_LEGACY_SOURCE` | 旧版脚本树，文件和入口名称须与映射表一致 |
| `AUL2_QA_EXTRAS` | 另一个本地依赖目录，含 `extbuffer.lua`、`extbuffer_core.dll` 与 `script/[93]/fan_clipping.lua` |
| `AUL2_QA_PORTABLE_BASE` | 已配置的专用 AviUtl2 便携测试副本，含 `qa.marker`、data/Script 和本项目的 QAExport 输出插件 |
| `AUL2_QA_CORE` | 可选。已构建的 x64 模块文件。未指定时沿用便携测试副本中的模块 |

程序只会在专用副本内替换已有的同名脚本和模块。没有自动确认、重写许可清单或更改信任设置的逻辑。配置不齐时先停止检查缺失项。不要把正式数据目录当作测试目录。

## 编译与执行

在仓库根目录运行。把 `$vc` 指向包含 vcvars32.bat 的目录，`$sdk` 指向包含 aviutl/FilterPlugin.hpp 的本地 aviutl_exedit_sdk 头文件目录。每次运行使用新前缀。

```powershell
$qa = "Tools/host_regression/legacy"
& "$qa/build.cmd" $vc $sdk $env:AUL2_QA_OUT
python -X utf8 "$qa/routes.py" matrix
python -X utf8 "$qa/short_audio.py" short
python -X utf8 "$qa/audio2.py" wav-export
python -X utf8 "$qa/modern.py" current matrix
python -X utf8 "$qa/audit.py" matrix current report93
python -X utf8 "$qa/observe.py" observation
python -X utf8 "$qa/polygon.py" 1 old-0
python -X utf8 "$qa/polygon.py" 2 new-0
python -X utf8 "$qa/polygon.py" 1 old-1 --light
python -X utf8 "$qa/polygon.py" 2 new-1 --light
python -X utf8 "$qa/compare_polygon.py" old new report-polygon
```

默认检查 93 个旧编号。历史组 10、11 涉及模型转换和渐变编辑器，只有在复测历史清单并设置 `AUL2_QA_INCLUDE_OPTIONAL=1` 时才随整套运行。可在最后一行追加改动前的黑底输出目录名（以 `-0` 结尾），逐字节检查前四种模式。如有对应的 `-1` 目录，同步核对白底。两次运行须使用相同场景和图块排列。测试不会自动删除原始输出。

## 旧版依赖复查

第三方 GradationEditor 不纳入移植。1113–1119 号只检查新版替代用法，旧版标为 `out-of-scope`，不会触发补测。历史组 11 的夹具只用于重现旧记录。

这一步只运行隔离的 AviUtl 1.x、32 位 DLL 参照程序和离线脚本。沿用上面的 `$vc`、`$sdk` 以及四个旧版路径变量。旧宿主目录还须有 `ocv_module.dll` 和 `opencv_{core,imgcodecs,imgproc,photo}300.dll`。准备全新的测试目录，避免覆盖已有报告。

```powershell
$qa = "Tools/host_regression/legacy"
$out = $env:AUL2_QA_OUT
$env:TEMP = $env:TMP = $env:TMPDIR = $out
& "$qa/build.cmd" $vc $sdk $out
& Tools/legacy_pixels/build_reference.cmd $vc $out
python -B -X utf8 Tools/check_legacy_workflows.py $env:AUL2_LEGACY_SOURCE "$out/checks.csv" "$out/budget.dll"
python -B -X utf8 "$qa/verify_dependencies.py" "$out/checks.csv" "$out/native.csv"
```

最后一条命令可加 `--review-only` 只核对复查表中的 288 项。工具核对两代脚本内容摘要、映射步骤及顺序，保留原始错误，再对离线失败或用 `pcall` 跳过依赖的脚本补跑两组参数。任一帧缺调用、返回异常、出现非有限物件参数、输出长度不符或进程异常退出都会失败。每批在 `$out` 下独立运行，读完帧摘要就移除该批临时文件。

207、677 号各使用一个旧宿主进程，仅对这两个子进程设置 `OMP_NUM_THREADS=1`。脚本读取种子为 2731 的 64×64 RGB 测试图。工具逐帧检查中心 64×64 区域，排线默认值须产生多级灰度，减色默认值和变参须恰好产生 5、6 种颜色。两种参数的序列摘要必须不同。旧宿主在默认线程设置下曾出现输出完成后异常退出，因此每轮仍须检查进程退出码。

`offline` 记录离线 LuaJIT 状态，`optional` 列出离线触发的外部依赖，`setup` 标明测试副本修正、适配器或独立 DLL 结果。`ref_sha256` 为旧宿主 320×240 BGR 序列摘要，或独立 DLL 的 RGBA 缓冲、导出文件摘要。56 号插值轨道共用 57 号帧。仅做离线调用时该列留空。具体边界见[依赖复查记录](../../../Docs/zh-CN/LEGACY_DEPENDENCIES.md)。

## 如何解读

- `routes.py` 按组启动真正的 32 位 AviUtl。SDK 滤镜在独立项目中导入 EXO，再逐帧读取过滤后画面。对大多数入口，测试器把入口体、前置逻辑和显式控件值放进动画效果包装器。56 号通过原生轨道插值接口读取 57 号的音频数据。每个入口都检查两组输入和各帧的返回状态，允许宿主对同一帧多次求值。空帧与相同图像不会自动视为行为等价。
- 音频使用 48 kHz、60 fps，每帧 800 个双声道采样。分别限定输出的视频帧数和音频长度。SDK 在 EXO 导入前逐帧确认可读采样，避免缺尾音轨进入旧 DLL。第三轮独立单帧参照在相同的时间线上覆盖所有偏移位置。校验每个频段、三帧均值和同帧重复求值。
- `audio2.py` 在隔离副本中同步当前 PerfOpt，确认光标、预览和显示位置均为第 0 帧，导出 19 个短 WAV 和音量驱动的位置轨道。逐样本比较双声道 PCM 并检查有声、静音时的标记位置。检查保存工程中的十个实际插值参数。开头 120 帧内的 WAV 必须保留，以覆盖 PerfOpt 的预读窗口。每次启动前将隔离目录内前一次日志归档到 `prior-logs`，当次日志有错误仍会失败。
- `host1.init(media=...)` 先创建校验过的 AVI 副本，再用 SDK 检查每帧采样。`reject_fixture=True` 仅用于故意截断的反向验证，仍执行 SDK 预检。
- `short_audio.py` 覆盖 1、2、3、4、8、24 帧效果、单帧 AVI 和三种故意截短的音轨。单帧文件导入时旧宿主按静态图处理，SDK 临时追加同一源并在导出前还原长度。测试要求确有脚本调用、进程正常结束且输出长度正确。记录位于 `short-sources/audio.json`。
- `observe.py` 复查 30 个曾经输出相同的入口。两组各四帧，记录变化像素、逐帧状态和原生调用结果。木偶变形的 DLL 依赖准确的脚本名和滤镜顺序，测试在副本内按系统 ANSI 代码页映射 CP932 文件名。输出见 `observation-report/observed.csv`。
- `modern.py` 读取同一批编号的所有候选映射，使用 AviUtl2 输出插件导出 600 帧。默认前 424 帧包含 106 条映射的两组输入。其余帧覆盖 TA 的三类文字动画。`audit.py` 核对归一化工程、帧号、非黑帧与哈希。两代入口的场景并非一一相同，逐项表只证明指定环境和测试数据下的可运行性。
- `compare_polygon.py` 对黑底亮色及白底暗色各 600 帧分别比较。固定旧版 320×240，AviUtl2 使用 1920×1080 中的 5 个 320×240 图块，无缩放。校验保存后的坐标、颜色、宽度、透明度、重复次数和模式。逐像素数据是合成后 8 位 BGR，包含背景。`above_one` 表示任一通道误差大于 1 的像素数，`mae` 为每通道平均绝对误差。`translucent` 只含 17%、37%、50%、81% 透明度的 960 帧。

## 509 号纯色淡入淡出

按上文配置旧宿主和编译 `legacyqa.auf`。本地原件位于仓库同级的 `[さつき]/@FIGURE.obj`，`AUL2_LEGACY_SOURCE` 指向包含 `exedit.obj` 和 `mathlib.lua` 的旧版整理目录。使用新的工作目录前缀运行以下命令。

```powershell
python -B Tools/host_regression/legacy/fade.py fade-check --profile $env:AUL2_QA_PORTABLE_BASE
```

将独立原件分节装入一代自定义物件，二代隔离副本的脚本控制分别执行新版两个分支。比较 36 帧全画面合成 BGR，检查颜色均匀、各段有动画、两条新版分支逐帧摘要相同且对一代最大通道差不超过 1。结果写到本次前缀下的 `comparison.csv`。未覆盖菜单和非默认缓动。

## 989 号单色化强度和淡出

```powershell
python -B Tools/host_regression/legacy/tint.py tint-check --profile $env:AUL2_QA_PORTABLE_BASE
```

一代取本机原件 `[テツ]/@フェード+α.scn` 的单色化段落，固定场景进度 0.5，保持淡出不透明度为一半。三组纯色各 11 级，计算强度从 0 到 5,000。检查 100 及以上输出相同，低于 100 时颜色确实变化。使用二代隔离目录时，从工作区提取转场强度计算和共享库效果提交函数。非零强度要求一次成功的插件回执。直接使用 `obj.draw` 的不透明度绘制，提前提交整幅画面会漏掉这一步。逐帧检查 320×240 全部像素，最大通道差超过 1 时失败。工作目录下的 `paired.csv` 保存三组的 BGR 和差异。没有指定 `--profile` 时仅核对一代饱和行为。

## 缺尾音轨与顶点专项

对短 AVI 可运行 `python Tools/repair_legacy_audio.py source.avi fixed.avi --ffmpeg 路径`。限定为连续时间戳的视频和单条 16 位小端单声道或立体声 PCM 音轨。仅补齐缺失的采样，不复原缺失的声音。程序核对视频包校验值、时间戳和原有 PCM 内容，再发布新文件。已有输出不会被覆盖。未修改第三方 DLL。

对照基线时运行 `python Tools/host_regression/legacy/compare_joins.py old previous new joins`。三个前缀均指向同一测试根目录下成对的 `-0` 和 `-1` 导出目录。每个顶点附近取半线宽加两像素的圆形区域，重叠只计一次。独立尖角集可在四条 `polygon.py` 、`compare_polygon.py` 及 `compare_joins.py` 命令中同时增加 `--corners`，并使用新的目录前缀。

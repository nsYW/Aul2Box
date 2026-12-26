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

## 如何解读

- `routes.py` 按组启动真正的 32 位 AviUtl。SDK 滤镜在独立项目中导入 EXO，再逐帧读取过滤后画面。对大多数入口，测试器把入口体、前置逻辑和显式控件值放进动画效果包装器。56 号通过原生轨道插值接口读取 57 号的音频数据。每个入口都检查两组输入和各帧的返回状态，允许宿主对同一帧多次求值。空帧与相同图像不会自动视为行为等价。
- 音频使用 48 kHz、60 fps，每帧 800 个双声道采样。分别限定输出的视频帧数和音频长度。SDK 在 EXO 导入前逐帧确认可读采样，避免缺尾音轨进入旧 DLL。第三轮独立单帧参照在相同的时间线上覆盖所有偏移位置。校验每个频段、三帧均值和同帧重复求值。
- `audio2.py` 在隔离副本中同步当前 PerfOpt，确认光标、预览和显示位置均为第 0 帧，导出 19 个短 WAV 和音量驱动的位置轨道。逐样本比较双声道 PCM 并检查有声、静音时的标记位置。检查保存工程中的十个实际插值参数。开头 120 帧内的 WAV 必须保留，以覆盖 PerfOpt 的预读窗口。每次启动前将隔离目录内前一次日志归档到 `prior-logs`，当次日志有错误仍会失败。
- `host1.init(media=...)` 先创建校验过的 AVI 副本，再用 SDK 检查每帧采样。`reject_fixture=True` 仅用于故意截断的反向验证，仍执行 SDK 预检。
- `short_audio.py` 覆盖 1、2、3、4、8、24 帧效果、单帧 AVI 和三种故意截短的音轨。单帧文件导入时旧宿主按静态图处理，SDK 临时追加同一源并在导出前还原长度。测试要求确有脚本调用、进程正常结束且输出长度正确。记录位于 `short-sources/audio.json`。
- `observe.py` 复查 30 个曾经输出相同的入口。两组各四帧，记录变化像素、逐帧状态和原生调用结果。木偶变形的 DLL 依赖准确的脚本名和滤镜顺序，测试在副本内按系统 ANSI 代码页映射 CP932 文件名。输出见 `observation-report/observed.csv`。
- `modern.py` 读取同一批编号的所有候选映射，使用 AviUtl2 输出插件导出 600 帧。默认前 424 帧包含 106 条映射的两组输入。其余帧覆盖 TA 的三类文字动画。`audit.py` 核对归一化工程、帧号、非黑帧与哈希。两代入口的场景并非一一相同，逐项表只证明指定环境和测试数据下的可运行性。
- `compare_polygon.py` 对黑底亮色及白底暗色各 600 帧分别比较。固定旧版 320×240，AviUtl2 使用 1920×1080 中的 5 个 320×240 图块，无缩放。校验保存后的坐标、颜色、宽度、透明度、重复次数和模式。逐像素数据是合成后 8 位 BGR，包含背景。`above_one` 表示任一通道误差大于 1 的像素数，`mae` 为每通道平均绝对误差。`translucent` 只含 17%、37%、50%、81% 透明度的 960 帧。

## 缺尾音轨与顶点专项

对短 AVI 可运行 `python Tools/repair_legacy_audio.py source.avi fixed.avi --ffmpeg 路径`。限定为连续时间戳的视频和单条 16 位小端单声道或立体声 PCM 音轨。仅补齐缺失的采样，不复原缺失的声音。程序核对视频包校验值、时间戳和原有 PCM 内容，再发布新文件。已有输出不会被覆盖。未修改第三方 DLL。

对照基线时运行 `python Tools/host_regression/legacy/compare_joins.py old previous new joins`。三个前缀均指向同一测试根目录下成对的 `-0` 和 `-1` 导出目录。每个顶点附近取半线宽加两像素的圆形区域，重叠只计一次。独立尖角集可在四条 `polygon.py` 、`compare_polygon.py` 及 `compare_joins.py` 命令中同时增加 `--corners`，并使用新的目录前缀。

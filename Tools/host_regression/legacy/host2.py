"""Use a copy of a previously configured portable SDK regression instance."""

import os
import shutil
import subprocess
import time
from pathlib import Path

from host1 import here, project, target

v2 = here / "host-v2"
head = (
    (Path(__file__).resolve().parents[1] / "compat" / "01_compat.aup2")
    .read_text("utf-8-sig")
    .split("[0]\n")[0]
)


def make(
    i,
    start,
    end,
    x,
    y=0,
    mode=0,
    n=3,
    rad=110,
    w=5,
    aspect=0,
    alpha=25,
    fill=1,
    col=0xFFFFFF,
    repeat=1,
    offset=0,
    pts=(0, -55, 48, 27, -48, 27),
):
    return f"""[{i}]
layer={i % 5}
frame={start},{end}
[{i}.0]
effect.name=多角形@ExEdit_Plus
ライン幅={w}
頂点数={n}
固定ｻｲｽﾞ={rad}
縦横比={aspect}
色={col:06x}
座標={",".join(map(str, pts))}
繰り返し描画数={repeat}
繰り返し分周=1
簡易塗り潰し={fill}
高精度境界={int(mode == 2)}
境界16倍={int(mode == 3)}
境界を通常合成={int(mode == 1)}
旧走査線近似={int(mode == 4)}
[{i}.1]
effect.name=標準描画
X={x:.2f}
Y={y:.2f}
Z=0.00
Group=1
中心X=0.00
中心Y=0.00
中心Z=0.00
Group3=1
X軸回転=0.00
Y軸回転=0.00
Z軸回転={offset:.2f}
Group2=1
拡大率=100.000
縦横比=0.000
透明度={alpha:.2f}
合成モード=通常
"""


def run(name, source, limit=120, files=(), *, sync_perfopt=False):
    folder = target(name)
    folder.mkdir()
    if not v2.exists():
        template = Path(os.environ["AUL2_QA_PORTABLE_BASE"]).resolve(strict=True)
        if not (template / "qa.marker").is_file() or template in v2.parents:
            raise ValueError("Expected a dedicated QA profile outside the destination")
        shutil.copytree(template, v2)
    # Existing portable regression profile; don't edit its permissions.
    if not (v2 / "qa.marker").is_file() or (v2 / "frames.bgr").exists() or v2.resolve().parent != here:
        raise ValueError("Unexpected profile or unsaved output")
    for part in ("[ExEdit_Plus]/@ExEdit_Plus.obj2", "aul2box.lua", *files):
        st = v2 / "data" / "Script" / part
        if not st.is_file() or v2 not in st.resolve().parents:
            raise FileNotFoundError(st)
        shutil.copyfile(project / "Script" / part, st)
    if sync_perfopt:
        perf = "Plugin/PerfOpt/PerfOpt.aux2"
        plugin = v2 / "data" / perf
        if not plugin.is_file() or v2 not in plugin.resolve().parents:
            raise FileNotFoundError(plugin)
        shutil.copyfile(project / perf, plugin)
    if "AUL2_QA_CORE" in os.environ:
        core = v2 / "data/Script/aul2box_core.mod2"
        if not core.is_file() or v2 not in core.resolve().parents:
            raise FileNotFoundError(core)
        shutil.copyfile(os.environ["AUL2_QA_CORE"], core)
    # The portable host retains error-only logs between exports. Archive
    # previous logs separately, then check every new log for this run.
    for previous in (v2 / "data/Log").glob("*.log"):
        archive = folder / "prior-logs"
        archive.mkdir(exist_ok=True)
        previous.rename(archive / previous.name)
    log = v2 / "events.txt"
    if log.exists():
        log.rename(folder / "old-events.txt")
    (v2 / "project.aup2").write_text(source, encoding="utf-8", newline="\n")
    start = subprocess.STARTUPINFO()
    start.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    start.wShowWindow = subprocess.SW_HIDE
    p = subprocess.Popen(
        [v2 / "aviutl2.exe", v2 / "project.aup2"],
        cwd=v2,
        startupinfo=start,
        env=dict(os.environ, AUL2_QA_PORTABLE="1"),
    )
    print("qa2", p.pid, flush=True)
    t = time.monotonic()
    last = ""
    while p.poll() is None:
        # The QA exporter briefly holds an exclusive lock while appending.
        # Keep the timeout active and poll again once its write completes.
        try:
            status = log.read_text("ascii", errors="replace") if log.exists() else ""
        except PermissionError:
            status = last
        if status != last:
            print(status[len(last) :].strip(), flush=True)
            last = status
        if (
            time.monotonic() - t > limit
            or "failed" in status
            or ("frame 0" not in status and time.monotonic() - t > 26)
        ):
            p.kill()
            p.wait()
            break
        time.sleep(0.5)
    print("exit", p.returncode)
    for f in ("events.txt", "frames.bgr", "audio.pcm", "project.aup2", "tracks.txt", "normalized.aup2"):
        if (v2 / f).exists():
            (v2 / f).rename(folder / f)
    for f in (v2 / "data/Log").glob("*.log"):
        shutil.copyfile(f, folder / f.name)
        err = [l for l in f.read_text("utf8", errors="replace").splitlines() if "[ERROR]" in l]
        if err:
            raise RuntimeError(err[:2])
    if p.returncode or "closed_output 1" not in (folder / "events.txt").read_text("ascii"):
        raise RuntimeError("export failed")
    return folder

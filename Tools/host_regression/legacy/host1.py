"""Run the legacy SDK probe in a new, disposable directory."""

import os
import shutil
import subprocess
import sys
from pathlib import Path

here = Path(os.environ["AUL2_QA_OUT"]).resolve(strict=True)
legacy = Path(os.environ["AVIUTL1_DIR"]).resolve(strict=True)
original = Path(os.environ["AUL2_LEGACY_SOURCE"]).resolve(strict=True)
project = Path(__file__).resolve().parents[3]


def target(name):
    d = here / name
    if d.resolve().parent != here or d.exists():
        raise ValueError("Use a new directory directly under AUL2_QA_OUT")
    str(d).encode("cp932")
    return d


def base(w, h, n):
    p = here / f"pcm60-{w}-{h}-{n}.avi"
    if not p.exists():
        subprocess.run(
            [
                legacy / "exe_files/ffmpeg.exe",
                "-loglevel",
                "error",
                "-f",
                "lavfi",
                "-i",
                f"color=c=black:s={w}x{h}:r=60,trim=end_frame={n}",
                "-f",
                "lavfi",
                "-i",
                # Bound each stream independently. Stopping the muxer at
                # the last video frame drops the last PCM block on short AVIs.
                (
                    "aevalsrc=if(eq(mod(n\\,600)\\,0)\\,0.4\\,0):s=48000,"
                    f"atrim=end_sample={n * 800},asetnsamples=n=800:p=0"
                ),
                "-ac",
                "2",
                "-c:a",
                "pcm_s16le",
                "-c:v",
                "rawvideo",
                "-pix_fmt",
                "bgr24",
                p,
            ],
            check=True,
        )
    return p


def init(d, w=320, h=240, n=4, *, media=None, reject_fixture=False):
    d.mkdir()
    (d / "qa.marker").touch()
    for f in ["aviutl.exe", "exedit.auf", "exedit.aui", "exedit.ini", "lua51.dll", "pthreadGC2.dll"]:
        shutil.copyfile(legacy / f, d / f)
    shutil.copyfile(here / "legacyqa.auf", d / "legacyqa.auf")
    shutil.copyfile(original / "exedit.obj", d / "exedit.obj")
    shutil.copyfile(original / "mathlib.lua", d / "mathlib.lua")
    if media is None:
        os.link(base(w, h, n), d / "base.avi")
    else:
        # Only negative controls may present truncated media to the SDK
        # preflight. Never import an unverified EXO with external media.
        (d / "check-pcm.marker").touch()
        if reject_fixture:
            os.link(media, d / "base.avi")
        else:
            sys.path.insert(0, str(project / "Tools"))
            try:
                from repair_legacy_audio import repair
            finally:
                sys.path.pop(0)
            added = repair(media, d / "base.avi", legacy / "exe_files/ffmpeg.exe")
            (d / "padded-samples.txt").write_text(str(added), encoding="ascii")
    return f"""[exedit]
width={w}
height={h}
rate=60
scale=1
length={n}
audio_rate=48000
audio_ch=2
"""


def render(d, src, timeout=10, *, single_thread_omp=False):
    (d / "timeline.exo").write_text(src, encoding="cp932", newline="\r\n")
    start = subprocess.STARTUPINFO()
    start.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    start.wShowWindow = subprocess.SW_HIDE
    env = dict(os.environ, AUL2_V1_QA="1")
    if single_thread_omp:
        # Scope the legacy OpenMP setting to this one disposable process.
        env["OMP_NUM_THREADS"] = "1"
    p = subprocess.Popen([d / "aviutl.exe"], cwd=d, startupinfo=start, env=env)
    print("test", d.name, p.pid, flush=True)
    try:
        p.wait(timeout=timeout)
    except subprocess.TimeoutExpired:
        print("test timeout", flush=True)
        p.kill()
        p.wait()
    print("exit", p.returncode)
    if (d / "probe.log").exists():
        print((d / "probe.log").read_text("cp932", errors="replace")[-438:])
    if p.returncode or "finished" not in (d / "probe.log").read_text("cp932", errors="replace"):
        raise RuntimeError(f"{d.name} failed, exit={p.returncode:#x}")
    n = int(src.split("length=", 1)[1].splitlines()[0])
    if (d / "output.bgr").stat().st_size != n * 320 * 240 * 3:
        raise RuntimeError("incomplete frame stream")

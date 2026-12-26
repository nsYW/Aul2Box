"""Compile a test-only SDK client and export the three bundled examples with portable AviUtl2."""
from pathlib import Path
import argparse
import os
import shutil
import subprocess
import sys
import time
import zipfile

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "Tools"))
from verify_all import find_vs_vcvars64


def compile_client(folder):
    src = Path(__file__).with_name("export.cpp").resolve()
    inc = ROOT / "ThirdParty" / "aviutl2_sdk"
    bat = folder / "compile.cmd"
    # Pass Unicode paths through the environment, not the active console codepage.
    bat.write_text('@echo off\ncall "%VCVARS%" >nul || exit /b 1\n'
                   'cl /nologo /O2 /EHsc /std:c++20 /MT /W4 /WX /utf-8 /wd4828 /LD '
                   '/I"%AUL2_SDK%" "%AUL2_CLIENT%" user32.lib /link /OUT:export.aux2\n',encoding="ascii")
    subprocess.run(["cmd.exe","/d","/c",bat.name],cwd=folder,check=True,
                   env=dict(os.environ, VCVARS=find_vs_vcvars64(), AUL2_SDK=str(inc),AUL2_CLIENT=str(src)))


def prepare(args):
    folder=(args.profile or args.out/"portable").resolve()
    if folder.exists():
        if not (folder/"qa.marker").is_file() or not (folder/"data").is_dir():
            raise RuntimeError("Expected a dedicated QA host profile")
        if (folder/"frames.bgr").exists():
            raise RuntimeError("Prior frames still present")
    else:
        folder.mkdir()
        for src in args.host.iterdir():
            if src.is_file() and src.name not in ("aviutl2_setup.exe","aviutl.ini"):
                shutil.copyfile(src,folder/src.name)
        (folder/"qa.marker").touch()
    data=folder/"data"
    data.mkdir(exist_ok=True)
    with zipfile.ZipFile(args.package) as z:
        for item in z.namelist():
            if item.startswith(("Plugin/","Script/","Language/")):
                z.extract(item,data)
    shutil.copyfile(args.out/"export.aux2",data/"Plugin"/"QAExport.aux2")
    return folder


def export(args, sample, folder):
    case=args.out/sample.name[:2]
    case.mkdir()
    if (folder/"events.txt").exists():
        (folder/"events.txt").rename(case/"prior.txt")
    existing={p.name: p.stat().st_size for p in (folder/"data"/"Log").glob("*.log")}
    shutil.copyfile(sample,folder/"project.aup2")
    start=subprocess.STARTUPINFO()
    if not args.interactive:
        start.dwFlags |= subprocess.STARTF_USESHOWWINDOW
        start.wShowWindow=subprocess.SW_HIDE
    proc=subprocess.Popen([str(folder/"aviutl2.exe"),str(folder/"project.aup2")],cwd=folder,startupinfo=start,
                          env=dict(os.environ,AUL2_QA_PORTABLE="1"))
    print(f"Host {proc.pid} exporting {sample.name}",flush=True)
    log=folder/"events.txt"
    last=""
    start_time=time.monotonic()
    while proc.poll() is None:
        if time.monotonic()-start_time > args.timeout:
            raise TimeoutError(f"Inspect portable AviUtl2 PID {proc.pid} in {folder}")
        if log.exists():
            status=log.read_text(encoding="ascii").splitlines()
            if status and status[-1]!=last:
                last=status[-1]
                print(last,flush=True)
                if "failed" in last:
                    raise RuntimeError(f"Host reported {last}")
        time.sleep(1)
    if proc.returncode or not log.exists() or "closed_output 1" not in log.read_text(encoding="ascii"):
        raise RuntimeError(f"Host exit {proc.returncode}, inspect {folder}")
    if (folder/"frames.bgr").stat().st_size != 600*1920*1080*3:
        raise ValueError("Incomplete export")
    if (folder/"audio.pcm").stat().st_size != 480000*2*2:
        raise ValueError("Incomplete audio")
    for name in ("events.txt","frames.bgr","audio.pcm","project.aup2","tracks.txt","normalized.aup2"):
        (folder/name).rename(case/name)
    if "snapshot 1" not in (case/"events.txt").read_text(encoding="ascii"):
        raise ValueError("Host did not save project snapshot")
    # Check that the host actually recognized scripted Bezier keyframes.
    saved=(case/"normalized.aup2").read_text(encoding="utf-8-sig").splitlines()
    for line in sample.read_text(encoding="utf-8-sig").splitlines():
        if "@Aul2Box_Ease," in line and "|" in line and line not in saved:
            raise ValueError(f"Host dropped motion track {line}")
    for path in (folder/"data"/"Log").glob("*.log"):
        if path.stat().st_size != existing.get(path.name):
            shutil.copyfile(path,case/path.name)
            if "[ERROR]" in path.read_text(encoding="utf-8",errors="replace"):
                print(f"Host error recorded in {case/path.name}",flush=True)
                if not args.allow_host_errors:
                    raise RuntimeError("Host reported an error")


if __name__ == "__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--interactive",action="store_true")
    parser.add_argument("--allow-host-errors",action="store_true",help="Only for diagnostic baselines")
    parser.add_argument("--timeout",type=int,default=600,help="Seconds per project")
    parser.add_argument("--profile",type=Path,help="Reuse an existing dedicated QA portable directory")
    parser.add_argument("--host",type=Path,required=True)
    parser.add_argument("--package",type=Path,required=True)
    parser.add_argument("--out",type=Path,required=True)
    parser.add_argument("--source",type=Path,default=ROOT/"Examples")
    parser.add_argument("--examples",nargs="+",default=["01","02","03"])
    args=parser.parse_args()
    args.out=args.out.resolve()
    args.out.mkdir(parents=True,exist_ok=False)
    compile_client(args.out)
    profile=prepare(args)
    for prefix in args.examples:
        project, = [p for p in args.source.glob("*.aup2") if p.name[:2]==prefix]
        export(args,project,profile)

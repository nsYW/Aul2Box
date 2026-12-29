"""Build two disposable AviUtl2 projects that exercise the direct and grouped native routes."""
from pathlib import Path
import json
import re
import shutil
import sys

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "Tools"))
import test_native_api as api
from host_regression import run, compare

HERE = Path(__file__).resolve().parent


def lua(value):
    if isinstance(value, dict):
        return "{" + ",".join('['+lua(k)+']='+lua(v) for k, v in value.items()) + "}"
    if isinstance(value, (tuple, list)):
        return "{" + ",".join(map(lua, value)) + "}"
    return json.dumps(value, ensure_ascii=False)


def setup(work, host, binaries):
    work.mkdir()
    run.compile_client(work)
    folder = work / "portable"
    folder.mkdir()
    for f in host.iterdir():
        if f.is_file() and f.name not in ("aviutl2_setup.exe", "aviutl.ini"):
            shutil.copyfile(f, folder/f.name)
    (folder/"qa.marker").touch()
    script = folder/"data/Script"
    plugins = folder/"data/Plugin"
    script.mkdir(parents=True)
    plugins.mkdir()
    shutil.copyfile(work/"export.aux2", plugins/"QAExport.aux2")
    api.fixtures(folder)
    y, x = np.mgrid[0:360, 0:640]
    rgb = np.stack([x*255//639, y*255//359, ((x//17 ^ y//17) & 1)*160+50], axis=2)
    rgb[(x-253)**2+(y-165)**2 < 103**2] = [245, 122, 45]
    Image.fromarray(rgb.astype(np.uint8)).save(folder/"input.bmp")
    routes = api.routes()
    dispatchers = {}
    for k in routes:
        file = api.binary_path(binaries,k,True)
        shutil.copyfile(file, (script if k=="core" else plugins)/file.name)
        dispatchers[k]=file.stem
    shutil.copyfile(api.lua_api.LIBRARY, script/"aul2box.lua")
    write_projects(work, folder, script, routes, dispatchers)


def write_projects(work, folder, script, routes, dispatchers):
    source=api.lua_api.LIBRARY.read_text(encoding="utf-8")
    modules = dict(re.findall(r'{ key = "(\w+)",\s+mod = "(\w+)"', source))
    # Additional GPU calls share the matrix frames to keep the project at 600 frames.
    matrix_jobs={"prepare_builtin","prepare_shader","prepare_chain","prepare_spectrum","prepare_quads"}
    jobs=sorted((k,n) for k in routes for n in routes[k]
                if n.startswith("prepare_") and not (k=="gfx" and n in matrix_jobs))
    jobs.extend(("core",n) for n in ("dither_ostromoukhov","tonemap_rgba_batch","pixel_sort","kmeans_oklab",
                                     "canny_edges_2d","morph_2d","classic_filter"))
    assert len(jobs)==50
    code=(HERE/"project.lua").read_text(encoding="utf8")
    matrix=(HERE/"host_matrix.lua").read_text(encoding="utf8")
    core="\n".join((HERE / f).read_text(encoding="utf8") for f in ("core_cases.lua","core_fixtures.lua"))
    matrix=matrix.replace("-- Insert core cases",core.replace('io.open("test.cube"', 'io.open(path("test.cube")'))
    code=code.replace("-- Insert matrix",matrix)
    code=code.replace("-- Insert requests",(HERE/"gpu_cases.lua").read_text(encoding="utf8"))
    for field,value in dict(ROOT=str(folder), ROUTES=routes,JOBS=jobs,MODULES=modules,DISPATCHERS=dispatchers).items():
        code=code.replace("__"+field+"__",lua(value))
    (script/"@NativeQA.anm2").write_text(code,encoding="utf-8")
    camera=(HERE/"camera.lua").read_text(encoding="utf8")
    (script/"@Aul2Box_Shader.anm2").write_text(camera.replace("__ROOT__",lua(str(folder))),encoding="utf8")
    base=next((ROOT/"Examples").glob("01*.aup2")).read_text(encoding="utf-8-sig").split("\n[1]\n")[0]
    base=base.replace("2D_MotionGraphics_Showcase","Aul2Box Native API").replace("cursor.frame=240","cursor.frame=0")
    for idx in range(2):
        project=base.replace("[0.1]",f"[0.1]\neffect.name=NativeCheck@NativeQA\nUnified={idx}\n[0.2]")
        project+=f"""\n[1]
layer=1
frame=0,179
[1.0]
effect.name=音声ファイル
ファイル={folder / "input.wav"}
再生位置=0.00
再生速度=100.00
[1.1]
effect.name=音声再生
音量=100.00
左右=0.00
[2]
layer=2
frame=588,599
[2.0]
effect.name=カメラ制御
X=440.00
Y=-100.00
Z=-820.00
目標X=0.00
目標Y=0.00
目標Z=0.00
傾き=20.00
視野角=45.00
対象レイヤー数=1
[3]
layer=3
frame=588,599
[3.0]
effect.name=Mesh3D PBR Model
Width=640
Height=360
Model Source=Rounded Cube
Ground Mode=Off
Camera Scale (px/u)=151
Rot Y=24
Base Albedo=fa3d18
Metallic=0.22
Roughness=0.19
Sync Object Time=0
Sync AviUtl2 Camera=1
Draw Mesh in AviUtl2=1
[3.1]
effect.name=標準描画
X=0.00
Y=0.00
Z=0.00
拡大率=100.00
グループ制御=1
"""
        (work/f"0{idx}.aup2").write_text(project+"\n",encoding="utf-8")
    (work/"jobs.json").write_text(json.dumps(jobs),encoding="utf-8")

def check_inserted_audio(case):
    snapshot=(case/"normalized.aup2").read_text(encoding="utf-8-sig")
    if (case/"register.request").read_text(encoding="ascii")!="queued":
        raise ValueError("No audio was queued during preview")
    blocks=re.split(r"(?m)^\[\d+\]\n",snapshot)[1:]
    pcm=np.fromfile(case/"audio.pcm",dtype="<i2").reshape(600,800,2)
    expected=np.zeros_like(pcm)
    expected[:180]=pcm[:180]
    for layer,first,length in ((9,240,75),(8,359,1)):
        marker=f"layer={layer}\nframe={first},{first+length-1}\n"
        matches=[block for block in blocks if block.startswith(marker) and "input.wav" in block]
        if len(matches)!=1 or not np.any(pcm[:length]):
            raise ValueError(f"Missing test audio on layer {layer}")
        expected[first:first+length]=pcm[:length]
    if not np.array_equal(pcm,expected):
        raise ValueError("Inserted samples or silence between clips differ from the source track")


def export_case(work, idx, insert_audio=False):
    import os
    import subprocess
    folder=work/"portable"
    case=work/f"0{idx}"
    case.mkdir()
    if (folder/"frames.bgr").exists() or (folder/"trace.tsv").exists():
        raise RuntimeError("Previous test outputs still present")
    shutil.copyfile(work/f"0{idx}.aup2", folder/"project.aup2")
    (folder/"mode.txt").write_text(str(idx),encoding="ascii")
    request=folder/"register.request"
    if request.exists():
        raise RuntimeError("Previous audio request still present")
    if insert_audio:
        request.write_text("pending",encoding="ascii")
    logs=folder/"data/Log"
    previous={p.name:p.stat().st_size for p in logs.glob("*.log")}
    env=dict(os.environ, AUL2_QA_PORTABLE="1", TEMP=str(work), TMP=str(work), TMPDIR=str(work))
    subprocess.run([work/"host.exe","--export"],cwd=folder,env=env,check=True,timeout=200)
    for name in ("events.txt","frames.bgr","audio.pcm","project.aup2","normalized.aup2","trace.tsv","calls.log","views.tsv"):
        (folder/name).rename(case/name)
    for path in logs.glob("*.log"):
        with path.open("rb") as stream:
            stream.seek(previous.get(path.name,0))
            lines=stream.read()
        if lines:
            (case/path.name).write_bytes(lines)
    if insert_audio:
        request.rename(case/request.name)
        check_inserted_audio(case)
    events=compare.inspect(case)
    if events["silent"] or events["errors"]:
        raise RuntimeError(f"Audio or SDK error {events}")
    trace=(case/"trace.tsv").read_text(encoding="utf8").splitlines()
    jobs=json.loads((work/"jobs.json").read_text(encoding="utf8"))
    seen=set()
    for line in trace:
        frame, mode, owner, name, result=line.split("\t",4)
        i=int(frame)
        if mode!=str(idx) or jobs[i//12]!=[owner,name] or result!="ok":
            raise ValueError(line)
        seen.add(i)
    if seen!=set(range(600)):
        raise ValueError("Missing frame callbacks")
    views=(case/"views.tsv").read_text(encoding="utf8").splitlines()
    if len(views)<12 or any(v.split("\t")[1]!=str(idx) for v in views):
        raise ValueError("Missing camera callback")
    calls={l.split("\t")[1] for l in (case/"calls.log").read_text(encoding="utf8").splitlines()}
    calls.add("mesh3d.capture_view")
    expected={k+"."+name for k, methods in api.routes().items() for name in methods}
    if calls!=expected:
        raise ValueError(f"Missing callbacks {expected ^ calls}")
    return case


def check_projects(before, after):
    a=(before/"project.aup2").read_bytes()
    b=(after/"project.aup2").read_bytes()
    if a.count(b"Unified=0")!=1 or a.replace(b"Unified=0",b"Unified=1")!=b:
        raise ValueError("Projects must differ only in the Unified switch")
    for idx, folder in enumerate((before,after)):
        if f"Unified={idx}" not in (folder/"normalized.aup2").read_text(encoding="utf-8-sig"):
            raise ValueError("AviUtl2 did not persist the requested switch")
        lines=(folder/"views.tsv").read_text(encoding="utf-8").splitlines()
        if {int(row.split("\t")[0]) for row in lines}!=set(range(12)):
            raise ValueError("Incomplete camera sequence")


def main():
    import argparse
    import os
    from host_regression import lossless

    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--work",type=Path,required=True,help="Dedicated disposable host directory")
    cli.add_argument("--insert-audio",action="store_true",help="Test queued audio edits in the private host before export")
    cli.add_argument("--prepare",action="store_true",help="Create the portable test profile")
    cli.add_argument("--host",type=Path)
    cli.add_argument("--bin",type=Path)
    cli.add_argument("--report",type=Path,help="Path prefix for the frame CSV and JSON")
    cli.add_argument("--ffmpeg",type=Path,help="Also encode and verify a single lossless MKV")
    args=cli.parse_args()
    work=args.work.resolve()
    if work.drive.upper()==os.environ.get("SystemDrive","C:").upper():
        cli.error("Use a non-system drive for the portable host")
    if args.prepare:
        if not args.host or not args.bin or work.exists():
            cli.error("Use --host and --bin with a new --work directory")
        setup(work,args.host,args.bin)
        api.compile_host(work)
        return
    if not args.report or not (work/"portable/qa.marker").is_file():
        cli.error("Specify --report and a prepared, trusted QA profile")
    if shutil.disk_usage(work).free<8*1024**3:
        cli.error("At least 8 GiB of free scratch space is needed")
    before=export_case(work,0,args.insert_audio)
    after=export_case(work,1,args.insert_audio)
    check_projects(before,after)
    if not compare.compare(before,after,args.report,allow_input_change=True):
        raise SystemExit("Host output mismatch")
    if args.ffmpeg:
        lossless.encode(args.ffmpeg,after,args.report.with_suffix(".mkv"))
    for case in (before,after):
        for name in ("frames.bgr","audio.pcm"):
            item=case/name
            if item.resolve(strict=True)!=item or item.is_symlink() or not item.is_file():
                raise RuntimeError(f"Unexpected output path {item}")
            item.unlink()


if __name__=="__main__":
    main()

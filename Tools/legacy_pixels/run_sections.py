"""Run trusted legacy pixel-filter bodies in isolated x86 processes.

Dependencies are supplied by the user, never installed in the editor. Host
operations which need a renderer are recorded separately from DLL writebacks.
"""

import argparse
import csv
import hashlib
import re
import subprocess
import sys
import tempfile
from collections import Counter
from pathlib import Path

import numpy as np
from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from check_legacy_workflows import ROUTES, controls, literal, load_sources

PROBE = r"""
local ptr,w,h,work,copy=...
local slot=0
local obj={w=w,h=h,screen_w=w,screen_h=h,x=0,y=0,z=0,frame=12,time=.4,totalframe=60,totaltime=2,
           framerate=30,layer=1,index=0,num=1,alpha=.5,zoom=1,ox=0,oy=0,oz=0,rx=0,ry=0,rz=0}
local writes,host=0,{}
obj.getpixeldata=function(mode)
 if mode=="work" then return work,w,h end
 if mode=="alloc" then return copy,w,h end
 return ptr,w,h
end
obj.putpixeldata=function(p)
 if p~=ptr and p~=work and p~=copy then host.external_storage=true;return end
 slot=p==work and 1 or p==copy and 2 or 0
 writes=writes+1
end
obj.getpixel=function(x,y) if not x then return w,h end;host.pixel_sample=true;return 0x806040,.5 end
obj.getinfo=function(key)
 if key=="script_path" then return "mock\\script\\" end
 if key=="saving" then return false end
 if key=="version" then return 10000 end
 return 8192,8192
end
obj.pixeloption=function() host.pixeloption=true end
obj.setanchor=function() end
obj.getoption=function(key) if key=="track_mode" then return 0 end end
obj.getvalue=function(key,time)
 if key=="scenechange" then return .45 end
 if key=="zoom" then return 100 end
 return obj[key] or 0
end
obj.rand=function(lo,hi) return math.floor((lo+hi)/2) end
for _,key in ipairs({"effect","copybuffer","load","draw","drawpoly","setoption","setfont"}) do
 local k=key
 obj[k]=function() host[k]=true end
end
local env={obj=obj,debug_print=function() host.debug_print=true end,math=math,string=string,table=table,pairs=pairs,ipairs=ipairs,
 type=type,tostring=tostring,tonumber=tonumber,unpack=unpack,select=select,assert=assert,error=error,pcall=pcall}
_G.obj=obj
env.io={open=function() host.unavailable_file=true;return nil end}
env.package={path="?.lua;",cpath="mock\\?.dll;mock\\script\\?.dll;"}
env._G=env
-- Physics reads the controller's ap21* variables through lua_getglobal.
-- Keep the controller and the module in the same isolated Lua state.
setmetatable(env,{
 __newindex=function(t,k,v)
   if string.sub(k,1,4)=="ap21" then _G[k]=v
   else
     rawset(t,k,v)
     if library=="kakeami" and _G[k]==nil then _G[k]=v end
   end
 end,
 __index=function(t,k) if string.sub(k,1,4)=="ap21" then return _G[k] end end,
})
env.require=function(name)
 assert(name==library,"unavailable: "..name)
 env[name]=assert(_G[name],"missing module")
 return env[name]
end
function env.RGB(r,g,b)
 if not g then return math.floor(r/65536)%256,math.floor(r/256)%256,r%256 end
 return r*65536+g*256+b
end
function invoke(s)
 local f=assert(loadstring(s,"legacy"))
 setfenv(f,env)
 f()
end
function result()
 local keys={}
 for k in pairs(host) do keys[#keys+1]=k end
 table.sort(keys)
 return writes.."|"..table.concat(keys,","),tostring(slot)
end
"""


def run(args, work):
    old, _, modules = load_sources(args.source)
    with ROUTES.open(encoding="utf-8") as f:
        files = {int(row["id"]): (row["legacy_file"], row["legacy_section"]) for row in csv.DictReader(f)}
    counts = Counter()
    fixture = np.random.default_rng(71).integers(0, 256, (64, 64, 4), dtype="u1")
    color = fixture.copy()
    # Controlled local input, no picker or user media.
    yy, xx = np.ogrid[-8:9, -8:9]
    Image.fromarray(((xx * xx + yy * yy < 64) * 255).astype("uint8")).convert("RGB").save(work / "mask.bmp")
    with args.output.open("x", encoding="utf-8-sig", newline="") as out:
        writer = csv.writer(out)
        writer.writerow(
            [
                "id",
                "name",
                "variant",
                "module",
                "status",
                "writes",
                "host_calls",
                "changed",
                "alpha_changed",
                "output_sha256",
                "dll_sha256",
            ]
        )
        # Only trusted local operations. SaveImage receives a guarded path
        # in an isolated temporary directory, never a dialog or user path.
        extra = [
            171,
            172,
            173,
            190,
            772,
            773,
            787,
            862,
            870,
            880,
            897,
            899,
            911,
            916,
            917,
            923,
            924,
            926,
            931,
            933,
            934,
            1049,
            1050,
            *range(1102, 1108),
            *range(1120, 1129),
            1134,
            1137,
            1139,
            1143,
            1146,
        ]
        implicit = [
            151,
            328,
            1142,
            788,
            887,
            1108,
            1109,
            1110,
            206,
            207,
            *range(268, 273),
            1129,
            1130,
            1133,
            1135,
            *range(1038, 1045),
            1045,
            1046,
            1047,
            1048,
            191,
            316,
            317,
            343,
            346,
            351,
            358,
        ]
        for idx in sorted([*implicit, *range(665, 692), *range(693, 749), *extra]):
            if args.only and idx not in args.only:
                continue
            file, name = files[idx]
            body = old[file, name]
            if "getpixeldata" not in body and idx not in implicit:
                continue
            if idx == 887:  # Requires the implicit Lua 5.1 vararg table "arg".
                mod = "lua51"
                dll = args.legacy / "lua51.dll"
            elif 665 <= idx <= 691:
                mod = "ocv_module"
                dll = args.legacy / (mod + ".dll")
            else:
                names = re.findall(r"""require\s*\(?\s*["']([A-Za-z_0-9]+)""", body)
                if idx == 151:
                    mod = "gradationmapping"
                elif idx == 788:
                    mod = "T_LineFill_Module"
                elif 1038 <= idx <= 1044:
                    mod = "AviPhysics2D_v1"
                else:
                    mod = "hkmod" if idx >= 1049 else names[0]
                local_dll = (args.source / file).with_name(mod + ".dll")
                candidates = [local_dll] if local_dll.exists() else list(args.source.rglob(mod + ".dll"))
                if len(candidates) != 1:
                    raise ValueError((idx, mod, candidates))
                dll = candidates[0]
            fixture = color.copy()
            if idx == 733:
                # Chalk/charcoal expects the image after the host monochrome pass.
                fixture[:, :, :3] = color[:, :, 1:2]
            fixture.tofile(work / "input.bin")
            digest = hashlib.sha256(dll.read_bytes()).hexdigest()
            for alt in [False, True]:
                if (
                    (idx == 733 and not alt and not args.include_chalk_default)
                    or idx == 1134
                    or 268 <= idx <= 272
                ):
                    # The v1 DLL exits abnormally without the complete editor pass.
                    counts["requires host"] += 1
                    writer.writerow(
                        [
                            idx,
                            name,
                            "changed" if alt else "default",
                            mod,
                            "requires host",
                            "",
                            "",
                            "",
                            "",
                            "",
                            digest,
                        ]
                    )
                    continue
                source = PROBE + f'\nlibrary="{mod}"\n'
                save = {1108: "png", 1109: "jpg", 1110: "bmp"}.get(idx)
                if save:
                    helper = modules[Path(file).with_name("SaveImage.lua")]
                    dest = work / ("test_12." + save)
                    source += "invoke(" + literal(helper) + ")\n"
                    source += "local expected=" + literal(dest.as_posix()) + "\n"
                    source += r"""
local saveapi={}
for _,k in ipairs({"SavePNG","SaveJPG","SaveBMP"}) do
  local fn=hkmod[k]
  saveapi[k]=function(...)
    assert(select(-1,...)==expected,"export refused: unexpected file")
    return fn(...)
  end
end
env.require=function(name)
  assert(name=="hkmod" or name=="SaveImage")
  env.hkmod=saveapi
end
"""
                if idx == 1142:
                    # Only the trusted font utilities supplied with this script.
                    local = {k: modules[Path(file).with_name(k + ".lua")] for k in ("PolygonText", "sjis")}
                    local["mathlib"] = modules[Path("mathlib.lua")]
                    source += (
                        "local scripts={" + ",".join(k + "=" + literal(v) for k, v in local.items()) + "}\n"
                    )
                    source += r"""
local require_module=env.require
local imported={}
env.setmetatable=setmetatable
env.require=function(k)
 if not scripts[k] then return require_module(k) end
 if imported[k]==nil then
   local f=assert(loadstring(scripts[k],k))
   setfenv(f,env)
   imported[k]=f() or true
 end
 return imported[k]
end
"""
                if idx in (1129, 1133):
                    helper = modules[Path(file).with_name("hkBlend.lua")]
                    source += (
                        "env.dofile=function() invoke("
                        + literal(helper)
                        + ") end\nenv.obj.filter=env.obj.effect\n"
                    )
                if idx in (735, 1121, 1126, 1128):
                    # v1 may have the module already loaded by the preceding filter.
                    source += "env.require(library)\n"
                chain = {
                    788: [787, 788],
                    172: [171, 172],
                    173: [171, 172, 173],
                    207: [206, 207],
                    726: [724, 725, 726],
                    1038: [1044, 1038],
                    1039: [1044, 1038, 1044, 1039],
                    1040: [1044, 1040],
                    1041: [1044, 1040, 1041],
                    1042: [1044, 1040, 1041, 1042],
                    1043: [1044, 1040, 1041, 1042, 1044, 1043],
                }
                for j in chain.get(idx, [idx]):
                    if j == idx and j in chain:
                        source += "writes=0;host={}\n"
                    chunk = old[files[j]]
                    extra = 'file="mask.bmp"' if idx == 681 else ""
                    if idx == 1142 and alt:
                        extra = 'str="A"'
                    if idx == 151:
                        extra = 'imagepath="mask.bmp"'
                    if save:
                        extra = "filename=" + literal((work / "test_%f").as_posix())
                    source += (
                        "invoke("
                        + literal(controls(chunk, alt, extra))
                        + ")\ninvoke("
                        + literal(chunk)
                        + ")\n"
                    )
                source += "return result()\n"
                output = work / f"{idx}-{int(alt)}.bin"
                try:
                    proc = subprocess.run(
                        check=False,
                        args=[
                            args.reference,
                            args.legacy / "lua51.dll",
                            "--lua-only" if idx == 887 else dll,
                            work / "input.bin",
                            output,
                        ],
                        cwd=work,
                        input=source.encode("utf-8"),
                        capture_output=True,
                        timeout=8,
                    )
                    if proc.returncode:
                        raise ValueError(
                            f"exit {proc.returncode} "
                            + (proc.stderr or proc.stdout).decode("utf-8", "replace").strip()[:160]
                        )
                    writes, host = proc.stdout.decode("ascii").strip().split("|")
                    data = np.fromfile(output, dtype="u1").reshape(fixture.shape)
                    delta = data != fixture
                    status = "host" if host else ("written" if int(writes) else "no write")
                    if save and alt:
                        if not dest.exists():
                            raise ValueError("missing export")
                        with Image.open(dest) as image:
                            image.load()
                            if image.size != (64, 64):
                                raise ValueError("wrong exported dimensions")
                        status = "exported"
                    fields = [
                        writes,
                        host,
                        np.count_nonzero(delta.any(2)),
                        np.count_nonzero(delta[:, :, 3]),
                        hashlib.sha256(
                            dest.read_bytes() if status == "exported" else data.tobytes()
                        ).hexdigest(),
                    ]
                except (ValueError, subprocess.TimeoutExpired) as exc:
                    status = str(exc)[:160]
                    fields = [""] * 5
                counts[status] += 1
                writer.writerow([idx, name, "changed" if alt else "default", mod, status, *fields, digest])
    print(counts.most_common(12))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ["source", "legacy", "reference", "output"]:
        parser.add_argument(key, type=lambda s: Path(s).resolve())
    parser.add_argument("--only", type=int, nargs="+")
    parser.add_argument(
        "--include-chalk-default",
        action="store_true",
        help="Retry v1 chalk default in a child process (known to exit abnormally without the host)",
    )
    with tempfile.TemporaryDirectory() as tmp:
        run(parser.parse_args(), Path(tmp))

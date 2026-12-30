"""Exercise each v1 route and its v2 candidates offline in a mock LuaJIT host.

Use a trusted local v1 tree. The legacy environment exposes no package loader,
filesystem or native modules. This is a behavioral smoke test, not a renderer.
"""

import argparse
import csv
import ctypes
import hashlib
import re
from collections import Counter, defaultdict
from pathlib import Path

from legacy_compat import EXCLUDED, TYPES, decode, sections
from verify_all import (
    LuaJITVM,
    _build_mock_host_lua,
    _parse_header_bindings,
    find_luajit_dll,
    split_bundle,
)

SCRIPT = Path(__file__).resolve().parents[1] / "Script"
ROUTES = Path(__file__).with_name("legacy_routes.csv")
# Keep the lookup IDs and exercise our own alternatives. The external
# editor itself is outside the V1 port and dependency audit.
REFERENCE_ONLY = {
    "[白水]/@グラデーションエディタ.anm": "GradationEditor",
    "[白水]/@グラデーションエディタ.obj": "GradationEditor",
}

# v1 effects that read globals written by a preceding filter or object.
# The parent is executed with its own controls in the same fresh environment.
SETUP = {
    **dict.fromkeys(range(2, 15), 1),
    **dict.fromkeys(range(16, 26), 15),
    **dict.fromkeys(range(754, 770), 753),
    **dict.fromkeys(range(946, 963), 963),
    **dict.fromkeys(range(1009, 1015), 1004),
    **dict.fromkeys(range(312, 316), 311),
    **{i: i - 1 for i in range(572, 585, 2)},
    **{i + 1: i for i in [799, 802, 805, 808]},
    466: 465,
    644: 643,
    645: 643,
    646: 643,
    648: 647,
    649: 647,
    650: 647,
    771: 770,
    7: (1, 2, 3),
    **dict.fromkeys(range(8, 14), (1, 2)),
    24: (26, 15),
    31: 28,
    56: 57,
    84: 83,
    86: 83,
    104: 103,
    107: 106,
    157: 156,
    164: 163,
    276: 275,
    277: 275,
    305: 304,
    308: 307,
    314: (311, 312, 313),
    256: 251,
    652: 651,
    654: 653,
    315: (311, 313),
    470: 469,
    472: 471,
    486: 485,
    488: 487,
    495: 494,
    551: 550,
    598: 597,
    750: 749,
    790: 770,
    801: (799, 800),
    804: (802, 803),
    807: (805, 806),
    810: (808, 809),
    814: 813,
    817: 816,
    828: 827,
    349: 348,
    832: 830,
    841: 838,
    843: 842,
    850: 846,
    851: (846, 850),
    1055: 1054,
    1056: 1054,
    1131: 1054,
}

# These two analyzers read the previous two spectrum buffers immediately,
# before any complete window exists on the first frame.
AUDIO_HISTORY = """if not GA_buf then
 local _,_,a=obj.getaudio(nil,'audiobuffer','spectrum',256)
 local _,_,b=obj.getaudio(nil,'audiobuffer','spectrum',256)
 GA_buf={[obj.layer]={a,b}}
end"""

HOST = r"""
jit.off()
local safe={}
for k in ("ipairs pairs next select unpack tonumber tostring assert error type rawget rawset rawequal setmetatable "..
          "RGB HSV SHIFT AND OR XOR"):gmatch("%S+") do safe[k]=_G[k] end
function probe(code,init,old,alt,lib,parents)
 local o=__aul2_make_obj(alt and 17 or 12,60,alt and 17/30 or .4,2,false)
 o.screen_w,o.screen_h=320,180
 if alt then o.w,o.h,o.index,o.num,o.alpha=63,61,2,5,.43 end
 local calls,initial={},{}
 local function note(k) calls[k]=(calls[k] or 0)+1 end
 if old then
   o.getpixeldata=function() return {},o.w,o.h end
   o.data=nil
   o.module=nil
   o.getinfo=function(k)
     if k=="version" then return 10000 end
     if k=="script_path" then return "" end
     if k=="camera" then return {x=0,y=0,z=-720,tx=0,ty=0,tz=0,ux=0,uy=1,uz=0,d=720,rz=0} end
   end
 end
 for k,f in pairs(o) do
   if type(f)=="function" then
     local key,fn=k,f
     o[key]=function(...) note(key);return fn(...) end
   end
 end
 local env={obj=o}
 if old then
   for k,v in pairs(safe) do env[k]=v end
   for _,k in ipairs({"string","table","math","bit"}) do
     env[k]={}
     for name,v in pairs(_G[k]) do env[k][name]=v end
   end
   -- The host's local dialog variables can shadow a builtin in the
   -- section without replacing _G.type in imported modules.
   env._G=setmetatable({type=type},{__index=env,__newindex=env})
   env.os={clock=function() note("mock_clock");return o.time end}
   -- v1 returns the buffer as a third result when passed nil.
   o.getaudio=function(buf,file,kind,size)
     note("getaudio")
     local data=buf or {}
     local n=kind=="fourier" and 1024 or math.min(65536,math.max(0,math.floor(size or 1024)))
     for i=1,n do
       data[i]=kind=="pcm" and math.floor(16384*math.sin(i*.1)) or math.floor(3000/(1+i*.01))
     end
     if not buf then return n,48000,data end
     return n,48000
   end
   env.print=function() note('print') end
   -- The mock never opens a file or loads packages from these virtual paths.
   env.package={loaded={},path="?.lua;mock\\script\\?.lua;",cpath="?.dll;mock\\script\\?.dll;"}
   env.debug_print=function() note("debug_print") end
   local info=o.getinfo
   o.getinfo=function(k)
     if k=="image_max" then return 4096,4096 end
     if k=="layer_max" then return 32 end
     if k=="frame_max" then return 600 end
     if k=="filter" or k=="saving" then return false end
     if k=="bpm" then return 120 end
     if k=="script_path" then return "mock\\script\\" end
     return info(k)
   end
   local get=o.getvalue
   o.getvalue=function(k,t,s)
     if type(k)=="number" then return o["track"..k] or 0 end
     local layer,key=tostring(k):match("^layer(%d+)%.(.*)$")
     if layer then
       if tonumber(layer)>4 then return nil end
       k=key
     end
     if k=="zoom" then return 100 end
     if k=="alpha" then return o.alpha end
     if k=="time" and s then return s<0 and o.totaltime or math.min(s,o.totaltime) end
     if k=="cx" or k=="cy" or k=="cz" then return 0 end
     if k=="pos" then return o.x,o.y,o.z end
     if k=="angle" then return o.rx,o.ry,o.rz end
     if k=="center" then return o.cx,o.cy,o.cz end
     return get(k,t,s)
   end
   o.interpolation=function(t,...)
     local args={...}
     local count=select("#",...)/4
     local out={}
     for i=1,count do
       local a,b,c,d=args[i],args[i+count],args[i+count*2],args[i+count*3]
       out[i]=b+.5*t*((c-a)+t*((2*a-5*b+4*c-d)+t*(3*(b-c)+d-a)))
     end
     return unpack(out)
   end
   -- Mix both seeds. The generic linear mock repeatedly picked the same
   -- grid cells in the puzzle's collision-resolution loop.
   if code:find('require("puzzle")',1,true) then
     o.rand=function(lo,hi,a,b)
       note("rand")
       local f=math.sin((a or 1)*12.9898+(b or o.frame)*78.233)*43758.5453
       return math.floor(lo+(hi-lo+1)*(f-math.floor(f)))
     end
   end
   env.rand=o.rand
   env.pcall=function(fn,...)
     local function check(ok,...)
       if not ok and tostring((...)):find("instruction budget",1,true) then error("instruction budget",0) end
       return ok,...
     end
     return check(pcall(fn,...))
   end
   env.io={open=function(path)
     note("unavailable_file")
     return nil,"fixture file not present"
   end}
   -- In-memory geometry for the line-file and path import probes.
   local line
   env.io.input=function(path)
     assert(path=="profile.txt")
     line=0
     note("fixture_lines")
     return true
   end
   env.io.read=function(mode)
     assert(line and mode=="*l")
     line=line+1
     return ({"0","2","4","1","0"})[line]
   end
   env.dofile=function(path)
     if path=="motion.lua" then
       note("fixture_motion")
       return {baseaxis={0,0,0},normalize={1,1,1},rxyz={{0,0,0,0},{5,10,15,2000}},xyz={{1,2,3,2000}}}
     end
     local k=tostring(path):match("([^/\\]+)%.lua$")
     if not k or not lib[k] then error("fixture:missing Lua data",0) end
     return env.require(k)
   end
   env.log=env.print
   o.filter=o.effect
   o.copypixel=function() note("copypixel") end
   local point=o.getpoint
   o.getpoint=function(k,...)
     if k=="param" and o.param~=nil then return o.param end
     return point(k,...)
   end
   local opt=o.getoption
   o.getoption=function(k,...)
     if k=="script_name" and env.next_script then return env.next_script end
     if k=="section_num" then return 2 end
     if k=="section" then return o.time>=1 and 1 or 0 end
     if k=="multi_object" then return o.num>1 end
     return opt(k,...)
   end
   local pixeltype
   o.pixeloption=function(k,value)
     note("pixeloption")
     if k=="type" then pixeltype=value end
   end
   o.putpixel=function() note("putpixel") end
   local oldpixel=o.getpixel
   o.getpixel=function(x,y,format)
     format=format or pixeltype
     if format=="yc" then return 2048,0,0,4096 end
     return oldpixel(x,y,format)
   end
   o.load=function(kind)
     o.w,o.h=64,64
     note("load")
     if kind=="movie" or kind=="video" or kind==nil or kind=="" or tostring(kind):match("%.avi$") then return 2 end
     return true
   end
   env.require=function(k)
     local cache=env.package.loaded
     if cache[k] then return cache[k] end
     if k=="math" or k=="string" or k=="table" or k=="bit" then return env[k] end
     if not lib[k] then note("external."..tostring(k)); error("external:"..tostring(k),0) end
     cache[k]=true
     local f=assert(loadstring(lib[k],k))
     setfenv(f,env)
     cache[k]=f() or env[k] or true
     return cache[k]
   end
 else
   setmetatable(env,{__index=_G})
   _G.obj=o
 end
 local function chunk(str,label)
   local f=assert(loadstring(str,label))
   setfenv(f,env)
   return f()
 end
 local function go()
   if parents then
     for _,entry in ipairs(parents) do
       local last=o.index
       for j=entry[3] and 0 or last,entry[3] and o.num-1 or last do
         o.index=j
         chunk(entry[1],"parent_controls")
         chunk(entry[2],"parent")
       end
       env.next_script=nil
       o.index=last
     end
     calls={}
   end
   if old and alt and o.index>0 and code:find("obj.index",1,true)
      and not code:find("rikky_parent_control",1,true)
      and not code:find("RPT.waveoption",1,true) then
     -- Simulate earlier characters of the same object. Keep shared Lua
     -- globals, but give every invocation a fresh set of object fields.
     local snapshot={}
     for k,v in pairs(o) do snapshot[k]=v end
     for j=0,snapshot.index-1 do
       o.index=j
       chunk(init,"controls")
       chunk(code,"previous")
       for k,v in pairs(snapshot) do o[k]=v end
     end
     calls={}
   end
   chunk(init,"controls")
   for k,v in pairs(o) do if type(v)=="number" then initial[k]=v end end
   local result=chunk(code,"section")
   if result~=nil then note("return") end
   for k,v in pairs(initial) do
     if o[k]~=v then
       if type(o[k])=="number" then assert(o[k]==o[k] and math.abs(o[k])<math.huge,"nonfinite:"..k) end
       note("state."..k)
     end
   end
 end
 math.randomseed(123)
 local ok,why=pcall(go)
 local log={}
 for name,n in pairs(calls) do log[#log+1]=name.."="..n end
 table.sort(log)
 return (ok and "ok" or tostring(why)).."\31"..table.concat(log,";")
end
"""


def literal(s):
    eq = "="
    while "]" + eq + "]" in s:
        eq += "="
    return "[" + eq + "[\n" + s + "]" + eq + "]"


def controls(source, alt, extra):
    # v1 files may have introductory long comments before the controls.
    source = re.sub(r"--\[(=*)\[.*?\]\1\]", "", source, flags=re.DOTALL)
    source = re.sub(r"(?m)^(--dialog:.*)$", lambda m: re.sub(r",\s*local\s+", ",", m[1]), source)
    source = re.sub(r"(?m)^(--(?:check|track)\d+:.*?);[ \t]*$", r"\1", source)
    pre, _ = _parse_header_bindings(source, 0)
    if "--file:" in source:
        pre += '\nfile=""'
    for param in re.findall(r"(?m)^--param:(.*)$", source):
        if "," not in param:
            pre += "\n" + ("" if "=" in param else "obj.param=") + param.strip()
    if alt:
        for key, num, values in re.findall(r"(?m)^--track(?:@(\w+)|(\d+)):[^,]+,(.+)$", source):
            try:
                lo, hi, default, *more = map(float, values.split(","))
                step = more[0] if more else 1
                value = default + step if default + step <= hi else max(lo, default - step)
            except ValueError:
                continue
            pre += f"\n{key or 'obj.track' + num}={value}"
        if "--check0:" in source:
            pre += "\nobj.check0=not obj.check0"
    # Movement methods take positional arguments via obj.getpoint, not Lua
    # panel bindings. Retain the host implementation for every other query.
    if extra.startswith("param") and re.fullmatch(r"param\d+=-?[\d.]+(?:;param\d+=-?[\d.]+)*", extra):
        values = re.findall(r"(?m)^--param:.*?,([-.0-9]+)$", source)
        for setting in extra.split(";"):
            index, value = setting[5:].split("=")
            values[int(index) - 1] = value
        extra = ("local get=obj.getpoint\nobj.getpoint=function(k,...) "
                 'if k=="param" then return ' + ",".join(values) + " end return get(k,...) end")
    return pre + "\n" + extra


def load_sources(root):
    old, modern, modules = {}, {}, {}
    for path in sorted(root.rglob("*")):
        if not path.is_file() or path.name in EXCLUDED:
            continue
        if path.suffix.lower() == ".lua":
            modules[path.relative_to(root)] = decode(path)
        if path.suffix.lower() not in TYPES:
            continue
        body = decode(path)
        if path.suffix.lower() == ".obj" and re.search(r"(?m)^v\s+[-0-9.]", body):
            continue
        for title, source in sections(path, body):
            key = path.relative_to(root).as_posix(), title
            if key in old:
                raise ValueError(key)
            old[key] = source
    for p in sorted(SCRIPT.rglob("*")):
        if p.is_file() and p.suffix.lower()[:-1] in TYPES and p.suffix.endswith("2"):
            for title, source in split_bundle(decode(p), p.stem):
                modern[p.relative_to(SCRIPT).as_posix(), title] = source
    return old, modern, modules


def main(vm, args):
    old, modern, modules = load_sources(args.source)
    routes = defaultdict(list)
    with ROUTES.open(encoding="utf-8") as stream:
        for row in csv.DictReader(stream):
            routes[row["legacy_file"], row["legacy_section"]].append(row)
    if set(routes) != set(old) or len(routes) != 1238:
        raise ValueError(f"Source changed. Unmatched routes: {list(set(routes) ^ set(old))[:10]}")

    helper = ctypes.CDLL(str(args.budget.resolve()))
    helper.budget.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int]

    def run(s, limit=0):
        if not helper.budget(vm.lib._handle, vm.L, limit):
            raise RuntimeError("Missing LuaJIT hook API")
        ok, msg = vm.run(s, "offline")
        if not ok:
            raise RuntimeError(msg)
        return msg

    preload = "package.preload.aul2box=assert(loadstring(" + literal(decode(SCRIPT / "aul2box.lua")) + "))"
    run(_build_mock_host_lua(SCRIPT) + "\n" + preload + "\n" + HOST + "\nreturn 'ok'")
    for path, body in modules.items():
        run(f"libs=libs or {{}};libs[ {literal(path.as_posix())} ]={literal(body)};return 'ok'")
    counts = Counter()
    keys = {int(rows[0]["id"]): key for key, rows in routes.items()}
    with args.output.open("x", newline="", encoding="utf-8-sig") as out:
        log = csv.writer(out)
        log.writerow(
            [
                "id",
                "file",
                "title",
                "variant",
                "relation",
                "target",
                "controls",
                "legacy_status",
                "legacy_calls",
                "new_status",
                "new_calls",
                "source_sha256",
                "target_sha256",
                "setup_id",
                "fixture",
            ]
        )
        for key, candidates in routes.items():
            source = old[key]
            refs = sorted(modules, key=lambda p: len(set(p.parts[:-1]) & set(Path(key[0]).parts[:-1])))
            refs = {
                p.stem: p.as_posix()
                for p in refs
                if p.parent in Path(key[0]).parents
                or p.parent == Path(".")
                or (p.parent.name == "skin" and p.parent.parent in Path(key[0]).parents)
                or (Path(key[0]).parts[0] == "[93]" or key[0] in (keys[79][0], keys[92][0]))
                and p.as_posix() == "[Undofish]/easing.lua"
                or key[0] == keys[158][0]
                and p.as_posix() in ("[rikky]/easing.lua", "[rikky]/easing_aviutl.lua")
            }
            lib = "{" + ",".join(f"[ {literal(k)} ]=libs[ {literal(p)} ]" for k, p in refs.items()) + "}"

            def one(code, alt, extra="", legacy=False, front=None, lib=lib):
                flag = lambda v: str(bool(v)).lower()
                pre = controls(code, alt, extra)
                args = ""
                if front:
                    parents = []
                    for i in front if isinstance(front, tuple) else [front]:
                        body = old[keys[i]]
                        fixture = {
                            106: "obj.check0=true",
                            251: "obj.frame=0;obj.time=0",
                            749: 'next_script="TrackingラインEasy(頂点追加)@TrackingラインEasy"',
                            813: 'next_script="モーフィング-ポイント追加@モーフィング"',
                        }.get(i, "")
                        if i == 275:
                            fixture = "obj.track0=" + ("2" if alt else "1")
                        prefix = literal(controls(body, False, fixture))
                        multi = flag(i in (26, 103, 106, 275, 550))
                        parents.append("{" + prefix + "," + literal(body) + "," + multi + "}")
                    args = ",{" + ",".join(parents) + "}"
                return run(
                    f"return probe({literal(code)},{literal(pre)},{flag(legacy)},{flag(alt)},{lib if legacy else 'nil'}{args})",
                    (160_000_000 if code == old[keys[359]] else 16_000_000) if legacy else 0,
                ).split(chr(31))

            for alt in [False, True]:
                front = SETUP.get(int(candidates[0]["id"]))
                extra = {
                    14: 'require("flat_shader")',
                    40: "layer={-10,5,20}",
                    # 51 reads package.loaded.easing on entry. On a cold
                    # load its own pcall assigns a boolean to the curve table.
                    51: 'require("easing")',
                    114: "obj.ox=25;obj.oy=8",
                    104: "name=tostring(obj.layer)",
                    107: "name=tostring(obj.layer)",
                    123: AUDIO_HISTORY,
                    126: AUDIO_HISTORY,
                    237: r"filetable={[[mock\a.avi]],[[mock\b.avi]]}",
                    256: 'ATYPING("Test")',
                    295: 'moviepath={"a.avi","b.avi"};movieposi={{0,10000},{0,10000}}',
                    239: 'file="motion.lua"',
                    258: 'text="Test"',
                    303: 'text="Test"',
                    306: 'text="Test"',
                    797: 'file="profile.txt"',
                    878: "tar1=1;tar2=2",
                    879: "tar1=1;tar2=2",
                    1084: 'file="fixture001.png"',
                }.get(int(candidates[0]["id"]), "")
                if key[0] in REFERENCE_ONLY:
                    status, trace = "out-of-scope", ""
                    counts["old excluded"] += 1
                else:
                    status, trace = one(source, alt, extra, legacy=True, front=front)
                    counts["old " + ("ran" if status == "ok" else
                                     "dependency" if status.startswith("external:") else "blocked")] += 1
                for row in candidates:
                    title = row["current_section"]
                    target = modern[row["current_file"], title]
                    ns, nt = one(target, alt, row["controls"])
                    counts["new " + ("ran" if ns == "ok" else "blocked")] += 1
                    log.writerow(
                        [
                            row["id"],
                            *key,
                            "changed" if alt else "default",
                            row["relation"],
                            title,
                            row["controls"],
                            status,
                            trace,
                            ns,
                            nt,
                            *(hashlib.sha256(x.encode()).hexdigest() for x in [source, target]),
                            front or "",
                            extra,
                        ]
                    )
    print(len(routes), "routes", dict(counts))
    return int(counts["new blocked"] > 0)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("budget", type=Path)
    args = parser.parse_args()
    vm = LuaJITVM(find_luajit_dll(None))
    try:
        raise SystemExit(main(vm, args))
    finally:
        vm.close()

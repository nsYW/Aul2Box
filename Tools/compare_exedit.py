"""Offline differential trace of the five ExEdit bundles against a trusted v1 tree.

This executes the specified old scripts and mathlib.lua in LuaJIT. It does not
launch the editor or render pixels. The full trace includes state changes and
effect calls. Geometry additionally reports differences in the draw arguments,
return value and object state independently of setup and cleanup.
"""
import argparse
import csv
import hashlib
import re
from collections import Counter
from itertools import zip_longest
from pathlib import Path

from legacy_compat import decode
from verify_all import LuaJITVM, _parse_header_bindings, find_luajit_dll, split_bundle

SCRIPT = Path(__file__).resolve().parents[1] / "Script"
EXTENSIONS = ("anm", "cam", "obj", "scn", "tra")
OPTIONS = {
    "周辺ボケ光量": "classic_extent=1",
    "ランダム間隔で落ちながら登場": "classic_alpha=1",
    "簡易変形": "classic_corners=1\ndiv=8",
    "簡易変形(カメラ制御)": "classic_corners=1\nclassic_filter_order=1",
    "雲": "classic_cloud=1",
    "ランダム小物配置(カメラ制御)": "classic_scatter=1",
    "リール回転(シーン)": "classic_reel=1",
    "図形で隠す": "classic_tint=1",
    "図形で隠す(放射)": "classic_tint=1",
}
# Both sides receive the same non-default controls for additional probes.
EXTRA = {
    "ランダム間隔で落ちながら登場": ["obj.track0=-1\nobj.check0=false"],
    "簡易変形": [f"mode={mode}\ndiv=4\nobj.track0=60" for mode in (2,0,3,4)],
    "リール回転": ["obj.track0=-3\nobj.check0=true", "obj.track0=5\nobj.track1=0"],
    "万華鏡": ["num=8\nln=3\nobj.track3=17", "mask=1\nrsync=1\nsize=256\nobj.track0=27"],
    "レンズフレア": ["c_num=5\nl_alp=0.6\nobj.track0=-195", "c_alp=0\nr_alp=0"],
    "周辺ボケ光量": ["obj.check0=true\nadjust=1\ncolshf=74", "obj.track0=0\nobj.track1=130"],
    "フレア": ["obj.track2=4\nh_num=3\nc_alp=0.25", "obj.track3=0\nblink=0"],
    "水面": ["obj.track3=28\nres=28\nhw=8", "obj.track0=0\nobj.track1=7"],
    "簡易変形(カメラ制御)": [f"mode={mode}\ndiv=4\nobj.track0=70" for mode in (3,0,2,4)],
    "リール回転(シーン)": ["obj.track0=-3\nobj.check0=true"],
    "図形で隠す": ["num=13\ncolor=0xffaa33\nrot=51"],
    "図形で隠す(放射)": ["num=17\nspeed=345\nrot=-21"],
    "多角形": ["fill=1\nr_num=3\nr_frq=2", "obj.track1=3\nobj.track2=200"],
    "雲": ["obj.track3=35\nobj.track1=175\nres=16"],
    "ランダム小物配置(カメラ制御)": [f"obj.track0=4\nobj.track3={mode}" for mode in range(7)],
}

HOST = r"""
function RGB(r,g,b)
 if g then return r*65536+g*256+b end
 return math.floor(r/65536)%256,math.floor(r/256)%256,r%256
end
function trial(fn,fr,profile,link)
 local t=fr/60
 local logs={}
 local function fmt(x)
  if type(x)=='table' then
    local items={}
    for k,v in pairs(x) do if type(v)~="function" then items[#items+1]=tostring(k).."="..fmt(v) end end
    table.sort(items);return "{"..table.concat(items,",").."}"
  end
  if type(x)=='number' then assert(x==x and math.abs(x)<math.huge,'nonfinite trace');return math.abs(x)<1e-12 and '0' or string.format("%.12g",x) end
  if x=="tmp" then return "tempbuffer" elseif x=="frm" then return "framebuffer" elseif x=="obj" then return "object" end
  return tostring(x)
 end
 local function log(key,...)
   local v={key}
   for j=1,select('#',...) do v[#v+1]=fmt(select(j,...)) end
   logs[#logs+1]=table.concat(v,':')
 end
 local cam={x=45,y=30,z=-720,tx=33,ty=17,tz=7,ux=0,uy=1,uz=0,rz=8,d=760}
 local o={id=12,layer=4,index=profile==1 and 3 or 0,num=profile==1 and 9 or 1,
  w=profile==1 and 641 or 320,h=profile==1 and 357 or 180,screen_w=1280,screen_h=720,
  time=t,totaltime=2,framerate=60,frame=fr,totalframe=120,
  cx=0,cy=0,cz=0,ox=2,oy=3,oz=1,x=30,y=50,z=0,rx=0,ry=0,rz=4,zoom=1,aspect=0,alpha=0.85}
 local function record(key) return function(...) log(key,...) end end
 for _,k in ipairs({'draw','drawpoly','effect','copybuffer','setanchor','setfont','setoption','load','pixelshader','clearbuffer'}) do o[k]=record(k) end
 o.drawpoly=function(x,...)
   if type(x)=='table' and type(x[1])=='table' then
     local mode,alpha=...
     if #x[1]==5 and (mode==3 or mode==4) then
       assert(#x%mode==0, "incomplete face")
       for j=1,#x,mode do
         local data={}
         for k=0,3 do
          local vv=x[j+math.min(k,mode-1)]
          for t=1,3 do data[k*3+t]=vv[t] end
          if #vv>3 then data[13+k*2]=vv[4]*o.w;data[14+k*2]=vv[5]*o.h end
         end
         if alpha then data[#data+1]=alpha end
         log('drawpoly',unpack(data))
       end
     else
       for _,v in ipairs(x) do
         local tmp={unpack(v)}
         if mode then tmp[#tmp+1]=mode end
         log('drawpoly',unpack(tmp))
       end
     end
   else log('drawpoly',x,...) end
 end
 o.getpixel=function()return o.w,o.h end
 o.getinfo=function()return 8192,8192 end
 o.getoption=function(k)
  if k=='camera_param' then return cam elseif k=="track_mode" then return profile elseif k=='multi_object' then return profile==1 end
  return false
 end
 o.rand=function(lo,hi,a,b)
  local x=math.sin((a or 1)*.13+(b or 2)*1.31)*342.194
  return lo+math.floor((x-math.floor(x))*(hi-lo+1))
 end
 o.getvalue=function(k,v)
  if k=='scenechange' then return fr/120 end
  if k=='zoom' then return 100 end
  if k=='x' then return 100*(v or t) end
  if k=='y' then return 20+100*(v or t)^2 end
  return o[k] or 0
 end
 o.getpoint=function(k,off,count)
  if k=='index' then return fr/120 end
  if k=='num' then return 4 end
  if k=='default' then return 0 end
  if k=='link' then return link,3 end
  if k=='param' then
    return 100
  end
  if k=='timecontrol' then return fr/120 end
  if k=='time' then return off or fr/120 end
  if type(k)=='string' then return false end
  local q=k+(off or 0)*.1
  if count==3 then return 25*k, 11*k*k+9, 3*k*k*k end
  return 25*q+11
 end
 local env=setmetatable({obj=o},{__index=_G})
 o.setanchor=function(k,n,...)
   log("setanchor",k,n,...)
   if k=="pos" and type(env[k])=="table" then
      local t=env[k]
      local size=#t
      if size>0 and n==8 and (size==8 or size==12) then
        for i=1,size do t[size+i]=t[i] end
      end
   end
 end
 setfenv(fn,env)
 local z=fn()
 log('return',z)
 log('state',o,cam)
 return table.concat(logs,'\n')
end
return 'OK'
"""

SAMPLES = r"""
local out={}
for _,f in ipairs({0,1,9,37,60,96,119}) do
    for profile=0,1 do
        local a=trial(oldfn,f,profile,profile)
        local b=trial(newfn,f,profile,profile)
        out[#out+1]=table.concat({f,profile,a,b},string.char(30))
    end
end
return table.concat(out,string.char(31))
"""


def pairs(old):
    for ext in EXTENSIONS:
        path = old / ("exedit." + ext)
        current = SCRIPT / "[ExEdit_Plus]" / ("@ExEdit_Plus." + ext + "2")
        sections = dict(split_bundle(decode(current), current.stem))
        for title, source in split_bundle(decode(path), path.stem):
            name = title + "(シーン)" if ext == "scn" and title in ("リール回転", "砕け散る") else title
            yield ext, name, source, sections.pop(name)
        if sections:
            raise ValueError(f"Unpaired sections in {current.name}: {list(sections)}")


def normalize(trace):
    # Same conventions as the original audit. Keep a separate before-normalization
    # comparison so that changes to the interface mapping cannot hide a regression.
    result = []
    for line in trace.splitlines():
        if line.startswith("setanchor:"):
            line = re.sub(r":\{[^}]*\}", "", line)
        if line.startswith("setoption:antialias:"):
            continue
        if line.startswith("effect:"):
            line = re.sub(":(?:マスク|ノイズ)の種類:", ":type:", line)
        if line.startswith("draw:") and line.count(":") == 3:
            line += ":1:1:0:0:0"
        if line.startswith("effect:ノイズ:"):
            line = line.replace(":合成モード:", ":mode:")
        if line.startswith("effect:グラデーション:"):
            line = line.replace(":開始色:", ":color:").replace(":終了色::", ":no_color2:1:")
        result.append({"setoption:blend:0": "setoption:blend:none",
                       "setoption:blend:1": "setoption:blend:add"}.get(line, line))
    return result


def geometry(name, lines):
    result = []
    for line in lines:
        if line == "draw" and name == "リール回転(シーン)" and "copybuffer:object:tempbuffer" in lines:
            continue  # Output blit from the modern reel effect.
        if name == "多角形" and line.startswith("drawpoly:"):
            line = ":".join(line.split(":")[:13])  # Legacy defaults to the whole texture.
        if line == "draw" or line.startswith(("drawpoly:", "draw:", "state:", "return:")):
            result.append(line)
    return result


def draw_state(lines):
    """Keep the blend, target and culling state at each draw, plus non-UI calls.

    The unmodified trace is audited separately. Do not assume the undocumented
    alpha_mix computes alpha_max, or discard state changes before a later draw.
    """
    output = []
    state = {"blend": "none", "drawtarget": "framebuffer", "culling": "0"}
    for line in lines:
        if line.startswith("setoption:"):
            _, key, value = line.split(":", 2)
            if key in state:
                state[key] = value
                continue
            if key == "focus_mode":
                continue
        if line.startswith("effect:グラデーション:"):
            line = line.replace(":終了色:", ":color2:").replace(":color::", ":no_color:1:")
        if line == "draw" or line.startswith(("draw:", "drawpoly:")):
            output.append("active:" + "|".join(state.values()))
        output.append(line)
    return output


def first_difference(a, b):
    return next(((x[:350], y[:350]) for x, y in zip_longest(a, b, fillvalue="") if x != y), ("", ""))


def function(label, source, settings):
    defaults, _ = _parse_header_bindings(source, 0)
    return f"function {label}()\n{defaults}\n{settings}\n{source}\nend\n"


def compare(vm, old, report, extended):
    def run(program):
        ok, answer = vm.run(program, "exedit")
        if not ok:
            raise ValueError(answer)
        return answer

    for module, path in (("mathlib", old / "mathlib.lua"), ("aul2box", SCRIPT / "aul2box.lua")):
        run(f"package.loaded.{module}=(function()\n{decode(path)}\nend)()\nreturn 'ready'")
    run(HOST)
    stats = Counter()
    with report.open("x", encoding="utf-8-sig", newline="") as stream:
        writer = csv.writer(stream)
        writer.writerow(["type", "effect", "variant", "frame", "profile", "expanded_equal", "normalized_equal",
                         "geometry_equal", "first_old", "first_new", "geometry_old", "geometry_new",
                         "old_sha256", "new_sha256", "draw_state_equal", "active_old", "active_new"])
        for ext, name, previous, current in pairs(old):
            stats["sections"] += 1
            settings = [""] + (EXTRA.get(name, []) if extended else [])
            for variant, extra in enumerate(settings):
                program = function("oldfn", previous, extra)
                program += function("newfn", current, OPTIONS.get(name, "") + "\n" + extra)
                try:
                    records = run(program + SAMPLES).split(chr(31))
                except ValueError as e:
                    raise ValueError(f"{name} variant {variant}: {e}") from e
                if len(records) != 14:
                    raise ValueError(f"Incomplete samples for {name}")
                for record in records:
                    frame, profile, x, y = record.split(chr(30))
                    a, b = normalize(x), normalize(y)
                    ga, gb = geometry(name, a), geometry(name, b)
                    da, db = draw_state(a), draw_state(b)
                    stats["draw_state_equal"] += da == db
                    stats["other_draw_differences"] += name != "多角形" and da != db
                    stats["samples"] += 1
                    stats["expanded_equal"] += x == y
                    stats["normalized_equal"] += a == b
                    stats["geometry_equal"] += ga == gb
                    writer.writerow([ext, name, variant, frame, profile, int(x == y), int(a == b), int(ga == gb),
                                     *first_difference(a, b), *first_difference(ga, gb),
                                     hashlib.sha256(x.encode()).hexdigest(), hashlib.sha256(y.encode()).hexdigest(),
                                     int(da == db), *first_difference(da, db)])
    return stats


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, help="Trusted folder containing exedit.* and mathlib.lua")
    parser.add_argument("report", type=Path, help="New CSV file outside the source tree")
    parser.add_argument("--extended", action="store_true", help="Include non-default controls")
    args = parser.parse_args()
    if args.report.suffix.lower() != ".csv" or args.source.resolve() in args.report.resolve().parents:
        parser.error("Choose a new CSV outside the legacy directory")
    vm = LuaJITVM(find_luajit_dll(None))
    try:
        summary = compare(vm, args.source, args.report, args.extended)
        print(dict(summary))
        if (summary["sections"] != 55 or summary["geometry_equal"] != summary["samples"]
                or summary["other_draw_differences"]):
            raise SystemExit(1)
    finally:
        vm.close()

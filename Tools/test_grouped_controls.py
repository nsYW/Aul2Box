"""Check grouped panels, saved parameter keys and the geometry of small fragments."""

from collections import Counter
from pathlib import Path
import re

import verify_all as verify
from test_entrance import check_visibility

ROOT = Path(__file__).resolve().parents[1]
SCRIPT = ROOT / "Script"
PACK = SCRIPT / "[Aul2Box_Pack]"
GROUPS = {
    "Spectrum": ("棒スペクトル", "円スペクトル"),
    "Layout3D": ("3D螺旋軌道", "3D円軌道"),
    "Motion": ("入場と分割", "定番登場", "分割登場"),
    "GFX": ("動的図形", "運動図形", "順次出現形"),
    "LayerBus": ("残像遅延", "個別遅延"),
    "Text": ("文字アニメーション", "TA定番演出"),
}


def controls(body):
    for line in body.splitlines():
        hit = re.match(r"--(\w+)@([^:]+):([^,=]+)(.*)", line)
        if hit and hit[1] != "hide":
            yield hit.groups()


def check_localization(panels):
    for lang in ("Default", "English", "简体中文", "한국어"):
        source = (ROOT / "Language" / f"{lang}.Aul2Box_Pack.aul2").read_text(encoding="utf-8")
        sections = {
            section: dict(line.split("=", 1) for line in contents.splitlines() if "=" in line)
            for section, contents in re.findall(r"(?ms)^\[(.+?)\]\n(.*?)(?=^\[|\Z)", source)
        }
        for pack, body in panels.items():
            title = GROUPS[pack][0] + "@Aul2Box_" + pack
            labels, tips = sections[title], sections["Tips." + title]
            assert sections["Effect"][title] == labels[title] and tips["effect.name"]
            keys = []
            for kind, _, label, rest in controls(body):
                for key in label.split("|"):
                    assert labels.get(key), (lang, title, key)
                if kind not in ("group", "trackgroup"):
                    key = label.split("|")[0]
                    keys.append(key)
                    assert tips.get(key), (lang, title, key)
                if kind == "select":
                    values = [labels[p.split("=")[0]] for p in rest.split(",")[1:]]
                    assert all(values) and len(values) == len(set(values)), (lang, title, label)
                if kind == "track":
                    # Other units can change the saved value on each load/save cycle.
                    assert rest.split(",")[4] in ("1", "0.1", "0.01", "0.001"), (title, label)
            assert not [key for key, count in Counter(keys).items() if count > 1], title
        shard = "画素3D展開@Aul2Box_PixelCloud"
        for key in ("破片幅", "旧版の分割制限"):
            assert sections[shard][key] and sections["Tips." + shard][key]


def check_panels():
    panels = {}
    for pack, (name, *legacy) in GROUPS.items():
        path = next(PACK.glob(f"@Aul2Box_{pack}.*"))
        entries = dict(verify.split_bundle(path.read_text(encoding="utf-8"), path.stem))
        assert all("--hidemenu" in entries[old] for old in legacy)
        if pack == "LayerBus":
            assert "--hidemenu" in entries[name]
            moved = dict(verify.split_bundle((PACK / "@Aul2Box_Motion.anm2").read_text(encoding="utf-8"), "@Aul2Box_Motion"))
            assert "--hidemenu" not in moved[name]
        elif pack == "Spectrum":
            assert "--hidemenu" in entries[name]
            assert "--hidemenu" not in entries["音声ビジュアライザー"]
        elif pack == "Text":
            assert "--hidemenu" in entries[name]
            assert "--hidemenu" not in entries["文字標準アニメ"]
        else:
            assert "--hidemenu" not in entries[name]
        if pack == "Text":
            assert all("--hidemenu" not in entries[old] for old in ("文字ビート", "文字グリッチ"))
        panels[pack] = entries[name]
    check_localization(panels)
    show = {name: check_visibility(body) for name, body in panels.items()}
    for mode in range(10):
        fields = show["Spectrum"](bar_mode=mode)
        assert ("m1_radius" in fields) == (mode >= 7)
        assert ("m1_gap" in fields) == (mode in (7, 8))
        assert ("mir_smooth" in fields) == (4 <= mode <= 6)
    for mode in range(7):
        fields = show["Layout3D"](orb_mode=mode)
        assert ("co_rad" in fields) == (mode >= 3)
        assert ("co_sides" in fields) == (mode > 3)
        assert ("count" in fields) == (mode < 3)
    for mode in range(7):
        fields = show["Motion"](km_type=mode, sp_move=1, sp_scale=1, sp_turn=1, sp_fade=1)
        for key in ("sp_cols", "sp_rows", "km_tile_x", "km_tile_zoom", "km_tile_rot", "sp_alpha"):
            assert (key in fields) == (mode == 3)
        assert not fields.intersection(("km_cut", "sp_mode", "sp_vcut"))
    fields = show["Motion"](km_type=3, sp_move=0, sp_scale=0, sp_turn=0, sp_fade=0)
    assert not fields.intersection(("km_tile_x", "km_tile_zoom", "km_tile_rot", "sp_alpha"))
    for mode in range(16):
        fields = show["GFX"](dg_mode=mode)
        assert ("kn_sz" in fields) == (8 <= mode < 12)
        assert ("sq_order" in fields) == (mode >= 12)
        assert {"dg_w", "dg_h", "dg_c1"} <= fields
    fields = show["LayerBus"]()
    assert "dd_eng" in fields and "dm_order" not in fields
    for mask in range(4):
        fields = show["Text"](ta_cat=3, beat_on=mask & 1, glitch_on=mask >> 1)
        assert ("m5_band" in fields) == bool(mask & 1)
        assert ("gl_mode" in fields) == bool(mask & 2)
        assert not fields.intersection(("preset", "tx_mode", "fl_mode"))


def check_shards():
    path = PACK / "@Aul2Box_PixelCloud.anm2"
    body = dict(verify.split_bundle(path.read_text(encoding="utf-8"), path.stem))["画素3D展開"]
    bindings, _ = verify._parse_header_bindings(body, 0)
    lib = (SCRIPT / "aul2box.lua").read_text(encoding="utf-8")
    code = "\n".join([
        verify._build_mock_host_lua(SCRIPT),
        'package.preload["aul2box"]=assert(loadstring([====[' + lib + ']====]))',
        'local init=assert(loadstring([====[' + bindings + ']====]))',
        'local draw=assert(loadstring([====[' + body + ']====]))',
        r"""
local B=require("aul2box")
local o=__aul2_make_obj(0,60,0,0,false)
o.w,o.h,o.screen_w,o.screen_h=300,160,640,360
o.ox,o.oy,o.cx,o.cy,o.index,o.num=0,0,0,0,0,1
o.time,o.totaltime,o.framerate=.6,1,60
o.getinfo=function(k)
    if k=="image_max" then return 8192,8192 end
    if k=="rendering_id" then return 143 end
    return false
end
o.getvalue=function(k,t)
    if k=="x" then return t*100 end
    if k=="alpha" then return .25+t*.25 end
    if k=="zoom" then return 100+50*t end
    if k=="sx" or k=="sy" or k=="sz" then return 1+.5*t end
    return 0
end
local function children(isolate)
    local n=0
    o.multiobject=function(count,fn)
        assert(count==6)
        local ords={}
        for i=0,count-1 do
            o.index,o.num=i,count
            fn()
            n=n+1
            local rank=B.piece_order(o,12,i,count,3)
            assert(not ords[rank])
            ords[rank]=true
            assert(B.piece_order(o,6,i,count,3)==(i%3)/2)
            assert(B.piece_order(o,7,i,count,3)==math.floor(i/3))
            local ox=o.ox
            B.individual_delay(o,{dm_delay=100,dm_order=6,dm_span=1,dm_total=.4,dm_comp=0})
            local want=ox-(isolate==1 and 0 or (i%3)*20)
            assert(math.abs(o.ox-want)<.00001,o.ox.." vs "..want)
        end
        o.index,o.num=0,1
    end
    B.split_objects(o,0,3,2,1,1,{isolate=isolate})
    assert(n==6)
end
children(0)
children(1)
local function grid(nx,ny,mutate)
    local v={}
    o.drawpoly=function(batch,kind,alpha)
        assert(kind==4)
        for _,p in ipairs(batch) do
            v[#v+1]=string.format("%.4f,%.4f,%.4f,%.4f",p[1],p[2],p[3],alpha)
        end
    end
    local cfg={cols=nx,rows=ny,progress=50,auto=0,dir=0,duration=1,span=40,order=0,seed=5,
               x=0,y=0,z=0,scale=100,rx=0,ry=0,rz=0,aspect=0,transparency=0,spread=0,angle=0,cone=360}
    if mutate then for k,value in pairs(mutate) do cfg[k]=value end end
    B.grid_entry(o,cfg)
    return table.concat(v,"/"),#v
end
for _,n in ipairs({{1,4},{4,1},{3,2}}) do
    local x,y=n[1],n[2]
    local base,count=grid(x,y)
    assert(count==x*y*4)
    for _,param in ipairs({{x=100},{y=-30},{z=80},{rx=45},{ry=50},{rz=180},
                            {scale=50},{transparency=75},{spread=80},{aspect=50}}) do
        assert(grid(x,y,param)~=base)
    end
    assert(grid(x,y,{progress=100})=="")
    assert(grid(x,y,{x=50,ease=function(u) return u end})~=grid(x,y,{x=50}))
end
local function visit(kind, width, legacy)
    local o=__aul2_make_obj(0,60,0,0,false)
    o.w,o.h=1280,720
    o.getpixel=function() return o.w,o.h end
    o.getpixeldata=nil
    local vertices=0
    o.drawpoly=function(v,n,alpha)
        assert(n==(kind==1 and 3 or 4) and #v%n==0 and #v<=12288)
        vertices=vertices+#v
    end
    local env=setmetatable({obj=o},{__index=_G})
    _G.obj=o
    setfenv(init,env)()
    env.p3_preset,env.sh_kind,env.sh_cell,env.sh_legacy=1,kind,width,legacy
    env.p3_cam3d,env.sh_prog=1,0
    setfenv(draw,env)()
    local step=width
    if legacy==1 then step=math.max(width,kind==2 and 32 or 29) end
    local pieces=math.ceil(o.w/step)*math.ceil(o.h/step)
    assert(vertices==pieces*({4,6,24})[kind+1],kind.." "..width.." "..vertices)
end
for kind=0,2 do
    for _,width in ipairs({6,7,20,32,48,96}) do visit(kind,width,0) end
    visit(kind,6,1)
end
return "Grouped controls, localization and fragment geometry passed"
""",
    ])
    vm = verify.LuaJITVM(verify.find_luajit_dll(None))
    try:
        ok, message = vm.run(code, "grouped")
        assert ok, message
        print(message)
    finally:
        vm.close()


def check_unique_control_labels():
    """Guard against duplicate raw control labels within any section (causes AviUtl2 --hide@ leakage)."""
    for path in sorted(PACK.glob("@Aul2Box_*")):
        for section, body in verify.split_bundle(path.read_text(encoding="utf-8"), path.stem):
            labels = []
            for line in body.splitlines():
                if line.startswith("--[[") or (line.strip() and not line.startswith("--")):
                    break
                hit = re.match(r"^--(track|check|select|color|colorlist|file|folder|font|figure|text|string|value)@(\w+):(.+)$", line)
                if hit:
                    kind, _, spec = hit.groups()
                    lbl = spec.split(",", 1)[0].split("=", 1)[0] if kind == "select" else spec.split(",", 1)[0]
                    labels.append(lbl)
            dups = {k: c for k, c in Counter(labels).items() if c > 1}
            assert not dups, f"Duplicate control labels in {section}@{path.stem}: {dups}"


if __name__ == "__main__":
    check_panels()
    check_unique_control_labels()
    check_shards()

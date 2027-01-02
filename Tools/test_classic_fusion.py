"""Single-entry migration checks, with optional reference formulas from the local V1 tree.

The tests exercise the actual registered V2 routes. V1 is run only with explicit
inputs in a narrow math/object environment and without any native dependency.
"""

import argparse
import csv
import re
from pathlib import Path

from audit_classic_routes import COMPAT_SUCCESSORS, LANGS, describe, preset
from audit_controls import Header
from check_legacy_workflows import ROUTES, SCRIPT, controls, literal
from group_families import translations
from legacy_compat import decode, sections
from test_classic_routes import run
from verify_all import LuaJITVM, _bind_host_controls, _build_mock_host_lua, find_luajit_dll, split_bundle

IDS = {26, 27, 53, 56, 95, 96, 169, 367, 564, 586, 892, 1018, 1019, 1037, 1040, 1041, 1042, 1043, 1083, 1119}


# Validate the complete installed path as well as the 20 numerical fixtures.
# The other 16 reference formulas live in test_classic_group_text.py.
PANEL_IDS = IDS | {35, 36, 108, *range(208, 216), 542, *range(651, 655)}


def scripts(root=SCRIPT.parent, installed=False):
    found = set()
    menus = set()
    files = {}
    lang = {k: (root / "Language" / f"{k}.Aul2Box_Pack.aul2").read_text("utf-8-sig") for k in LANGS}
    cache = (root / "aviutl2.ini").read_text("utf-8-sig") if installed else ""
    out = ["local modern,init,v1={},{},{}"]
    with ROUTES.open(encoding="utf8") as file:
        for row in csv.DictReader(file):
            key = int(row["id"])
            if key not in PANEL_IDS:
                continue
            assert key not in found and row["relation"] != "sequence"
            found.add(key)
            path = root / "Script" / row["current_file"]
            if path not in files:
                files[path] = dict(split_bundle(path.read_text("utf-8-sig"), path.stem))
            title = row["current_section"]
            code = files[path][title]
            name = title + path.stem
            if "--hidemenu" in code.splitlines():
                succ = COMPAT_SUCCESSORS.get((path.name, title))
                assert succ is not None, (key, name)
                sp = root / "Script" / succ[0]
                if sp not in files:
                    files[sp] = dict(split_bundle(sp.read_text("utf-8-sig"), sp.stem))
                assert "--hidemenu" not in files[sp][succ[1]].splitlines(), (key, name, succ)
            assert re.search(r"(?m)^--label:Aul2Box", code), (key, name)
            if installed:
                kind = "Movement" if path.suffix == ".tra2" else "Effect"
                section = kind + "." + name
                assert translations(cache, section).get("hide") == "0", (key, section, "hidden")
                src = SCRIPT / row["current_file"]
                repo = dict(split_bundle(src.read_text("utf-8-sig"), src.stem))
                assert code == repo[title], (key, name, "installed section differs from workspace")
            menus.add(name)
            labels = preset(code, row["controls"])
            header = Header(code)
            state = {k: v[0] for k, v in header.domains.items()}
            # A sequence of clicks must be possible from the initial panel. A
            # visible child inside a hidden group is still inaccessible.
            for setting in row["controls"].split(";"):
                control, value = setting.split("=")
                group = header.parents.get(control)
                assert header.visible(control, state) and (not group or header.visible(group, state)), (key, control, group)
                state[control] = float(value)
            localized = {k: {name: translations(text, name)} for k, text in lang.items()}
            paths = describe(localized, title, path, labels)
            if installed:
                print(f'#{key} {paths["简体中文"]}')
            out.append(f"modern[{key}]=assert(loadstring({literal(_bind_host_controls(code))},'script {key}'))")
            bindings = controls(code, False, row["controls"])
            out.append(f"init[{key}]=assert(loadstring({literal(bindings)}))")
            original = SCRIPT.parents[1] / row["legacy_file"]
            if key in {56, 95, 96, 564, 586, 892, 1018, 1019, 1119} and original.is_file():
                code = dict(sections(original, decode(original)))[row["legacy_section"]]
                out.append(f"v1[{key}]=assert(loadstring({literal(code)},'legacy {key}'))")
    assert found == PANEL_IDS
    print(f"Verified {len(found)} routes, {len(menus)} public menu entries, {len(lang)} languages")
    return "\n".join(out)


CHECK = r"""
local B=require("aul2box")
B.core=function() end
local calls={}
B.render.pixel=function(o,key,dest,src,cb)
    calls[key]=cb
end
B.render.final_pixel=B.render.pixel
local function sample()
    local o=__aul2_make_obj(12,60,.4,2,false)
    o.w,o.h,o.layer,o.scene_id,o.frame_s,o.framerate=320,180,2,3,0,30
    o.getinfo=function() return false end
    o.copybuffer=function() return true end
    o.rand=function(a,b,c,d) return a+((c*157+d*313)% (b-a+1)) end
    o.getaudio=function(buf,_,kind,n)
        assert(kind=="spectrum")
        buf=buf or {}
        for i=1,n do buf[i]=i*4 end
        buf[1]=2000
        return n,48000,buf
    end
    return o
end
local function apply(k,o,args)
    local env=setmetatable({obj=o},{__index=_G})
    setfenv(init[k],env)()
    for key,value in pairs(args or {}) do env[key]=value end
    return setfenv(modern[k],env)()
end
local function reference(k,o,args)
    local env={obj=o,math=math,ipairs=ipairs}
    for key,value in pairs(args or {}) do env[key]=value end
    return setfenv(v1[k],env)()
end
local peak,n=0,0
local function near(a,b)
    local delta=math.abs(a-b)
    if not (delta<1e-8) then error(string.format("%.12g %.12g",a,b),2) end
    peak,n=math.max(peak,delta),n+1
end
local function axis(key)
    return ({rx=11,ry=23,rz=48,x=40,y=-20,z=30})[key:match("[^.]+$")]
end
do
    _G._AUL2_BUS=nil
    local o=sample()
    o.getvalue=axis
    o.x,o.y,o.z,o.ox,o.oy,o.oz=0,0,0,0,0,0
    apply(26,o,{l3_kind=1,l3_target_layer=1,l3_vis=0})
    local lights=_AUL2_BUS.lights3d.slots
    near(lights[1].dx,40/math.sqrt(2900))
    o.rx,o.ry,o.rz=90,90,90
    apply(26,o,{l3_kind=1,l3_target_layer=1,l3_vis=0})
    near(lights[1].dx,30/math.sqrt(2900))
    near(lights[1].dy,20/math.sqrt(2900))
    near(lights[1].dz,40/math.sqrt(2900))
    o.frame_s,o.frame=10,2
    local prev=B.render.final_pixel
    B.render.final_pixel=function() return false end
    apply(27,o,{m3_source=2})
    assert(lights[1])
    B.render.final_pixel=prev
    apply(27,o,{m3_source=2})
    assert(not lights[1] and calls.ps_material3d_lit[20]==1)
    local figures,text=0
    o.load=function(kind,t)
        if kind=="figure" then figures=figures+1 end
        if kind=="text" then text=t end
    end
    apply(169,o,{m3_diff=73,m3_rough=39})
    assert(figures==4 and text:match("73.0%%") and text:match("39.0%%"))
end
do
    local function target(old)
        local o=sample()
        o.getvalue=axis
        o.rx,o.ry,o.rz,o.check0=17,24,-30,true
        if old then reference(95,o) else apply(95,o) end
        return o
    end
    local a=target(false)
    assert(a.rx==6 and a.ry==1 and a.rz==-78)
    if v1[95] then
        local b=target(true)
        for _,k in ipairs{"rx","ry","rz"} do near(a[k],b[k]) end
    end
    local function camera(old,delay,pos,tgt,relative,rot)
        local o=sample()
        local cam={x=20,y=135,z=-600,tx=20,ty=65,tz=30,ux=0,uy=-1,uz=0,rz=5}
        o.getoption=function() return cam end
        o.setoption=function(key,c) assert(key=="camera_param" and c==cam) end
        o.getvalue=function(key,time)
            assert(key:match(relative and "^layer3%." or "^layer1%."))
            near(time,math.max(0,.4+delay*.001))
            return axis(key)+time*108
        end
        if old then
            o.track0,o.track1,o.track2,o.track3,o.check0=1,pos,tgt,delay,relative
            reference(96,o,{rot=rot})
        else
            apply(96,o,{tr_at=delay,tr_pos=pos,tr_point=tgt,tr_relative=relative and 1 or 0,tr_rot=rot})
        end
        return cam
    end
    for _,d in ipairs{-700,-24,185} do
        for _,p in ipairs{0,50,200} do
            for _,t in ipairs{0,100,183} do
                for _,relative in ipairs{false,true} do
                    for r=0,1 do
                        local a=camera(false,d,p,t,relative,r)
                        if v1[96] then
                            local b=camera(true,d,p,t,relative,r)
                            for k,v in pairs(a) do near(v,b[k]) end
                        end
                    end
                end
            end
        end
    end
end
do
    local function track(t,code)
        local o=sample()
        o.getpoint=function(key)
            if key=="param" then return code end
            if key=="index" then return t end
            if key=="link" then return 0 end
            if key=="default" then return 55 end
            if key=="num" then return 2 end
            if key==0 then return 0 end
            if key==1 then return 100 end
        end
        return o
    end
    Bezier_flow={[1]={[0]=0,.8,1}}
    near(apply(53,track(.25)),40)
    Bezier_flow=nil
    assert(apply(53,track(.25))>0)
    near(apply(56,track(.25)),100*(1+20.79)/64)
    if v1[56] then
        AUDIOBUF={.27,.61,.11,mean=.33}
        near(apply(56,track(.25)),reference(56,track(.25,0),{AUDIOBUF=AUDIOBUF}))
        AUDIOBUF=nil
    end
    if v1[892] then
        for i=0,99 do near(apply(892,track(i*.01)),reference(892,track(i*.01,-16254050))) end
    end
end
do
    local function grid(opts)
        local o=sample()
        local options={blend="none",billboard=0,culling=0,drawtarget="framebuffer"}
        o.getoption=function(k) return options[k] end
        o.setoption=function(k,v) options[k]=v end
        local vertices={}
        o.drawpoly=function(poly)
            for _,pt in ipairs(poly) do
                for _,v in ipairs(pt) do vertices[#vertices+1]=string.format("%.12g",v) end
            end
        end
        _G._AUL2_BUS=nil
        apply(367,o,opts)
        assert(#vertices>0 and not _AUL2_BUS.particle_pipe[o.id] and options.drawtarget=="framebuffer")
        return table.concat(vertices,",")
    end
    local combined=grid()
    assert(combined==grid({po_extra=0,po_stack="dual 0 60 20 45\ngrid 12 20 15 1"}))
    assert(combined~=grid({po_extra=5}) and combined~=grid({po_extra=14}))
end
do
    apply(564,sample(),{adc_fix=1})
    near(calls.motion_blur_hdr[4],.4*.6*.6)
    if v1[564] then
        local o=sample()
        o.track0,o.track1,o.track2=1,0,40
        o.effect=function(_,_,amount)
            near(calls.motion_blur_hdr[4],amount*.01)
        end
        reference(564,o,{beki=2,mode=0,x=0,y=0,fix=1})
    end
    for split=0,2 do
        local o=sample()
        local count=0
        o.drawpoly=function(poly,arity)
            assert(#poly==4 and arity==4)
            count=count+1
        end
        apply(586,o,{ab_chroma=35,ab_ctype=split})
        local cb=calls.ps_auto_vel_blur_path
        near(cb[3],0)
        near(cb[4],20)
        near(cb[8],7)
        -- Five base bars, the selected band on top, then the threshold.
        assert(cb[9]==split and count==7)
        if v1[586] then
            local prev=sample()
            prev.track0,prev.track1,prev.track2,prev.track3=1200,1,10,90
            prev.effect=function(fx,_,amount)
                if fx=="色ずれ" then near(amount,cb[8]) end
                if fx=="方向ブラー" then near(amount,cb[4]) end
            end
            local legacy_count=0
            prev.drawpoly=function() legacy_count=legacy_count+1 end
            reference(586,prev,{div=5,iro=35,iro_ty=split,hojo=1,hh=100,string={format=string.format}})
            assert(legacy_count==count)
        end
        calls.ps_auto_vel_blur_path=nil
        apply(586,sample(),{mb_gate=2000,mb_preview=0})
        assert(calls.ps_auto_vel_blur_path==nil)
    end
    local glass=sample()
    local draws=0
    glass.draw=function() draws=draws+1 end
    calls.ps_mot_aeroglass_bg=nil
    apply(1083,glass,{gs_text_canvas=1})
    assert(draws==4 and not calls.ps_mot_aeroglass_bg)
    apply(1083,sample(),{gs_text_canvas=0})
    near(calls.ps_mot_aeroglass_bg[23],5)
    near(calls.ps_mot_aeroglass_bg[24],.7)
    apply(1083,sample(),{gs_text_canvas=0,gs_size=0,gs_text_edge=0,gs_text_mix=0})
    near(calls.ps_mot_aeroglass_bg[12],0)
    near(calls.ps_mot_aeroglass_bg[23],0)
    near(calls.ps_mot_aeroglass_bg[24],0)
end
do
    for _,id in ipairs{1040,1041,1042,1043} do
        _G._AUL2_BUS=nil
        apply(id,sample())
        local w=_AUL2_BUS.phys2d[1]
        local _,sp=next(w.specs)
        assert(sp.body_type==2)
        if id==1041 or id==1042 then
            assert(sp.eccentric and sp.eccentric[2]==180)
            if id==1042 then assert(sp.eccentric[6]==50) end
        end
        if id==1043 then near(calls.ps_p2d_shape_clip[4],.85) end
    end
    _G._AUL2_BUS=nil
    apply(1037,sample(),{ap_ax=4,ap_density=2,ap_f=.2,ap_b=.45})
    local c=_AUL2_BUS.phys2d[1].cfg.common
    assert(c.ax==4 and c.density==2 and c.friction==.2 and c.bounce==.45)
end
do
    local function sphere(id,old,phase,jitter)
        local o=sample()
        o.track0,o.track1,o.track2,o.track3=100,100,phase,jitter
        o.rx,o.ry,o.rz=12,25,-42
        o.effect=function() end
        local points={}
        o.draw=function(x,y,z,s) points[#points+1]={x,y,z,s} end
        if old then
            reference(id,o,{dia1="円",dia2=0xffffff,dia3=4000,dia_size=10,dia_retu=5,
                      dia_density=5,dia_asp=100,K_AUD=1,upper=500,lower=50,K_AUD2=0,
                      dia_framenum=7,H_num=3,diaS=2})
        else
            apply(id,o,{v3_lat_phase=phase,v3_lat_jitter=jitter,v3_lat_frames=7})
        end
        return points
    end
    for _,id in ipairs{1018,1019} do
        for _,p in ipairs{0,.23,-1.7} do
            for _,j in ipairs{0,10} do
                local a=sphere(id,false,p,j)
                assert(#a>0)
                if v1[id] then
                    local b=sphere(id,true,p,j)
                    assert(#a==#b)
                    for i,row in ipairs(a) do
                        for k,v in ipairs(row) do near(v,b[i][k]) end
                    end
                end
            end
        end
    end
end
do
    _G._AUL2_BUS=nil
    local o=sample()
    apply(1119,o,{gr2_n=12,gr2_seed=3,gr2_lut_hue=57})
    local cb=calls.ps_grad_row_lut
    assert(cb[6]==0 and cb[11]==12 and B.bus.render_buffer(o,1))
    if v1[1119] then
        o.track0,o.track1,o.track2,o.track3,o.check0=12,360,100,100,true
        local stops
        reference(1119,o,{id=1,Seed=3,hBase=57,sMin=100,vMin=100,package={loaded={GradationEditor=true}},
                          HSV=function(h,s,v) return {h/360,s*.01,v*.01} end,
                          GradationEditor={SetGradationData=function(_,t) stops=t end}})
        table.sort(stops,function(a,b) return a.point<b.point end)
        for i,stop in ipairs(stops) do
            for k,v in ipairs(stop.value) do near(cb[8+4*i+k],v) end
            near(cb[12+4*i],stop.point*.01)
        end
    end
end
local loaded=0
for _ in pairs(v1) do loaded=loaded+1 end
return string.format("20 routes exercised, %d local references, %d numeric assertions, peak %.9g.",loaded,n,peak)
"""


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--installed", type=Path, help="Read scripts, translations and menu cache from this AviUtl2 data directory")
    args = parser.parse_args()
    root = args.installed or SCRIPT.parent
    program = scripts(root, installed=bool(args.installed))
    vm = LuaJITVM(find_luajit_dll(None))
    try:
        core = (root / "Script/aul2box.lua").read_text("utf-8-sig")
        bootstrap = _build_mock_host_lua(root / "Script") + "\npackage.preload.aul2box=assert(loadstring(" + literal(core) + "))\n"
        run(vm, bootstrap + "\nreturn 'ok'", "mock")
        print(run(vm, program + CHECK, "single-entry fixtures"))
    finally:
        vm.close()

"""Exercise render scheduling with AviUtl2 LuaJIT and an instrumented host."""
from pathlib import Path
import re

import verify_all as v

SCRIPT = Path(__file__).resolve().parents[1] / "Script"


def check_plugin_menus():
    root = SCRIPT.parent
    panels = []
    for path in SCRIPT.rglob("*"):
        if path.suffix in {".anm2", ".obj2", ".cam2", ".tra2", ".scn2"}:
            source = path.read_text(encoding="utf-8-sig")
            if path.parent.name == "[ExEdit_Plus]":
                for title, body in v.split_bundle(source, path.stem):
                    assert "--hidemenu" in body.splitlines(), (path, title)
            labels = re.findall(r"^--label:(.+)$", source, re.M)
            panels.extend([path.name for label in labels if label == "GfxCore"])
            assert all(label == "GfxCore" or (label.startswith("Aul2Box\\") and
                       not label.endswith("プラグイン")) for label in labels), path
    assert len(panels) == len(set(panels)) == 9, panels
    owners = set()
    for path in (root / "NativeSrc").glob("*/src/*.cpp"):
        text = path.read_text(encoding="utf-8-sig")
        tables = re.findall(r'FILTER_PLUGIN_TABLE\s+\w+\s*=\s*\{([^;]*?)\};', text, re.S)
        for table in tables:
            names = re.findall(r'L"([^"]*)"', table)
            assert len(names) >= 2 and (names[1] == "GfxCore" or (names[0] == "ColorIO Curves & Wheels" and names[1] == "Aul2Box\\\\色調補正")), (path, names[:2])
            owners.add(path.parent.parent.name)
    assert len(owners) == 9, owners
    for path in (root / "Language").glob("*.aul2"):
        labels = re.findall(r"^GfxCore=(.+)$", path.read_text(encoding="utf-8-sig"), re.M)
        assert all(label == "GfxCore" for label in labels), path


def program():
    yield v._build_mock_host_lua(SCRIPT)
    lib = (SCRIPT / "aul2box.lua").read_text(encoding="utf8")
    yield f'package.preload.aul2box=assert(loadstring([====[{lib}]====]))'
    for tag, filename, title in (("model", "Model3D.obj2", "立体モデル"),
                                 ("label", "Text3D.obj2", "立体文字"),
                                 ("color", "Color.anm2", "シネマ調色")):
        path = SCRIPT / "[Aul2Box_Pack]" / ("@Aul2Box_" + filename)
        body = dict(v.split_bundle(path.read_text(encoding="utf8"), path.stem))[title]
        init, _ = v._parse_header_bindings(body, 0)
        for name, source in (("init_" + tag, init), (tag, v._bind_host_controls(body))):
            yield f'local {name}=assert(loadstring([====[{source}]====],"{name}"))'
    yield r"""
local B=require("aul2box")
do
    local status,submitted,pixel,compute=1,0,0,0
    local pass
    local mod={
        prepare_shader=function(...) pass={...}; return 93 end,
        dispatch_status=function(id) assert(id==93); return status end
    }
    local host={
        module=function(k) if k=="GfxCore_GPU" then return mod end end,
        effect=function(k,_,id,_,s)
            assert(k=="GfxCore::Dispatch" and id==93 and s=="93")
            submitted=submitted+1
        end,
        pixelshader=function() pixel=pixel+1 end,
        computeshader=function() compute=compute+1 end
    }
    local function draw(blend)
        return B.render.pixel(host,"jfa_seed","object","object",{42},blend,"dot")
    end
    assert(draw("copy") and pass[3][1]=="object" and pass[4][1]==42 and pass[5]==5 and pass[6]==0)
    assert(B.render.compute(host,"crush_scan",{"object"},"object",{},5))
    assert(pass[2]=="object" and pass[5]==0 and pass[6]==5 and pass[7]==1 and pass[8]==1)
    assert(submitted==2 and pixel==0 and compute==0)
    draw("add")
    B.render.compute(host,"multi",{"object","tempbuffer"},"object",{})
    assert(submitted==2 and pixel==1 and compute==1)
    status=2
    draw()
    assert(submitted==3 and pixel==2)
    status=3
    assert(not pcall(draw,"copy") and submitted==4 and pixel==2)
    status=1
    assert(B.render.jump(host,"jfa_step","cache:end","object",128,128,64,true))
    assert(pass[9]==3 and #pass==10 and table.concat(pass[10],",")=="64,32,16,8,4,2,1,1")
    assert(B.render.jump(host,"jfa_step","cache:end","object",128,128,64,false))
    assert(pass[9]==3 and #pass[10]==7 and submitted==6)
    host.effect_id=901
    assert(B.render.final_pixel(host,"jfa_seed","object","object",{},"copy","dot"))
    assert(#pass==9 and pass[9]==901)
    assert(B.render.final_pixel(host,"jfa_seed","tempbuffer","object",{},"copy","dot"))
    assert(#pass==8)
    assert(draw("copy") and #pass==8 and submitted==9)
    mod.dispatch_status=nil
    draw("copy")
    assert(submitted==9 and pixel==3)
    mod.dispatch_status=function(id) return 1 end
    assert(B.render.final_compute(host,"crush_scan",{"object"},"object",{},3,4,1))
    assert(#pass==9 and pass[6]==3 and pass[7]==4 and pass[9]==901)
    assert(B.render.final_compute(host,"histogram","cache:hist","object",{},1,1,1))
    assert(#pass==8)
    local old_prepare=mod.prepare_shader
    mod.prepare_shader=function(...)
        if select("#",...)==9 then return 0 end
        return old_prepare(...)
    end
    assert(B.render.final_pixel(host,"jfa_seed","object","object",{},"copy","dot"))
    assert(#pass==8 and submitted==12)
    mod.prepare_shader=old_prepare
    mod.dispatch_status=function() return 2 end
    B.render.final_pixel(host,"jfa_seed","object","object",{},"copy","dot")
    B.render.final_compute(host,"crush_scan",{"object"},"object",{},3,4,1)
    assert(submitted==14 and pixel==4 and compute==2)
    mod.dispatch_status=function() return 3 end
    assert(not pcall(B.render.final_pixel,host,"jfa_seed","object","object",{},"copy","dot"))
    assert(submitted==15 and pixel==4)
    mod.dispatch_status=function() return 1 end
    local marker
    host.effect=function(k,_,id,_,s) assert(id==93);marker=s end
    assert(B.render.submit(host,"gfx",mod,93,nil,true) and marker=="93@901")
    assert(B.render.submit(host,"gfx",mod,93) and marker=="93")
    host.effect_id=9007199254740991
    assert(B.render.submit(host,"gfx",mod,93,nil,true) and marker=="93@9007199254740991")
    host.effect_id=1.1
    assert(B.render.submit(host,"gfx",mod,93,nil,true) and marker=="93")
end
local events={}
local function record(op) events[#events+1]=op end
B.has_gpu_native=function() return true end
local accepted=true
B.gpu_chain=function(passes)
    local names={}
    for i,p in ipairs(passes) do names[i]=p[1] end
    record(table.concat(names,"+"))
    return accepted
end
B.gpu_dispatch=function(op) record(op) end
B.spectral_dispersion=function() record("dispersion") end
local push,flush=B.gpu_pipeline()
push("a",{w=32,h=16}); push("b",{w=32,h=32}); flush()
assert(table.concat(events,",")=="a,b")
local function run(fn, init, args, filter)
    local o=__aul2_make_obj(10,120,1/3,4,false)
    if fn==label then
        local prior=o.getoption
        o.getoption=function(key,...)
            if key=="camera_mode" then return filter and 2 or 0 end
            if key=="camera_param" then return {x=73,y=5,z=-800,tx=0,ty=0,tz=0} end
            if prior then return prior(key,...) end
        end
    end
    local getinfo=o.getinfo
    o.getinfo=function(k,...)
        if k=="filter" then return filter end
        return getinfo(k,...)
    end
    o.effect=function(k) if k=="領域拡張" then record("expand") end end
    _G.obj=o
    local env=setmetatable({obj=o},{__index=_G})
    setfenv(init,env)()
    for k,val in pairs(args) do env[k]=val end
    if args.family_mode==1 then
        for _,k in ipairs({"subdiv_lvl","rot_x","rot_y"}) do
            if env["p1_"..k]~=nil then env["p1_"..k]=args[k] end
        end
    end
    setfenv(fn,env)()
end
local function grade(filter,ca,want)
    events={}
    run(color,init_color,{cc_preset=1,fx_gpu_fast=1,fx_en_kuw=1,fx_en_bloom=1,
        fx_bl_int=1,fx_ca_str=ca,fx_tm_mode=0,fx_ok_l=0,fx_ok_h=0,fx_temp=0,fx_tint=0},filter)
    local got=table.concat(events,",")
    assert(got==want,got.." vs "..want)
end
grade(true,0,"kuwahara+kawase_bloom+agx_tonemap")
grade(false,0,"kuwahara,expand,kawase_bloom+agx_tonemap")
grade(true,1,"kuwahara+kawase_bloom,dispersion,agx_tonemap")
accepted=false
grade(true,0,"kuwahara+kawase_bloom+agx_tonemap,kuwahara,kawase_bloom,agx_tonemap")
local builds,draws=0,0
local core={geom_subdivide_loop=function(v,i) builds=builds+1; return v,i end}
B.core=function() return core end
local first
local route,host_view=B.draw_mesh_pbr,B.host_mesh_view
B.host_mesh_view=function() return false end
B.draw_mesh_pbr=function(o,v,idx,req)
    assert(#v>=9 and #idx>=3)
    assert(req.pose==1 and math.abs(req.qx^2+req.qy^2+req.qz^2+req.qw^2-1)<1e-6)
    if first then
        assert(first[1]==v[1] and first[2]==v[2] and first[3]==v[3] and first[4]~=req.qx)
    end
    if draws<4 then assert(req.sheen==.7 and req.bump==.45 and req.sx==1.5) end
    first={v[1],v[2],v[3],req.qx}
    v[1]=1e7
    draws=draws+1
    return true
end
for _,args in ipairs({{family_mode=0,fmt_mode=3,render_style=0,mat_sheen=.7,mat_bump=.45,scale_x=1.5},
                      {family_mode=1,prim_kind=2,wireframe=0}}) do
    first=nil
    args.subdiv_lvl=1
    for n=1,3 do
        args.rot_x=n*18
        args.rot_y=n*10
        run(model,init_model,args,false)
        assert(math.abs(first[1])<100)
    end
    args.subdiv_lvl=2
    first=nil
    run(model,init_model,args,false)
end
assert(builds==4 and draws==8,builds.."/"..draws)
local misses=0
local function make() misses=misses+1; return {0,0,0,0,1,0,1,0,0},{0,1,2} end
local function fail() error("not ready") end
for i=1,2 do B.mesh_template({"bad"},make,{geom_subdivide_loop=fail},1) end
assert(misses==2)
for i=1,12 do B.mesh_template({"evict",i},make,nil,0) end
B.mesh_template({"evict",1},make,nil,0)
assert(misses==15)
B.draw_mesh_pbr,B.host_mesh_view=route,host_view
local captured
core.glyph_extract=function()
    local pts={0,0,10,18,20,0}
    return {num_contours=1,contours={pts},vertices=pts,indices={0,1,2},width=24,height=20}
end
local module={prepare_geometry=function(req,v,ix,g)
    captured={req,v,ix,g}
    return 491
end}
local original=B.render.module
B.render.module=function(o,key) if key=="mesh3d" then return module end; return original(o,key) end
local submits=0
B.render.submit=function(o,key,mod,token,start,final)
    if key=="mesh3d" and token==491 then
        assert(final==captured[1].host_mesh, "mesh owner must follow camera geometry")
        submits=submits+1
    end
    return true
end
for _,camera in ipairs({false,true}) do
    captured=nil
    run(label,init_label,{content="AA",render_mode=0,extrude_depth=40},camera)
    assert(captured,"missing extruded text")
    local req,v,ix,g=unpack(captured)
    assert(#ix==#g*3 and g[1]==1 and g[#g]==2 and #g>4)
    if camera then assert(req.cam_x==73 and req.cam_y==5) else assert(req.cam_z==4.4) end
    for i=1,#ix do assert(ix[i]>=0 and ix[i]<#v/3) end
end
assert(submits==2,submits)
return "Passed extruded text groups and camera, ordered GPU submissions, fallback, resizing, camera-space mesh reuse, invalidation and eviction"
"""


if __name__ == "__main__":
    check_plugin_menus()
    vm = v.LuaJITVM(v.find_luajit_dll(None))
    try:
        ok, msg = vm.run("\n".join(program()), "render_routes")
        if not ok:
            raise RuntimeError(msg)
        print(msg)
    finally:
        vm.close()

"""Exercise the actual MaskBus, field and easing consumers in LuaJIT with a mocked Script2 host."""
import argparse
import os
import re
from pathlib import Path

from verify_all import (
    LuaJITVM, _bind_host_controls, _build_mock_host_lua, _parse_header_bindings,
    find_luajit_dll, split_bundle,
)

SCRIPT = Path(__file__).resolve().parents[1] / "Script"

COMMON = r"""
local ffi = require("ffi")
local B = require("aul2box")
local Mask = require("aul2_mask_vector").MaskBus
local WF = require("aul2_warp_field")
local PC = require("aul2_path_cloner")
local W, F = WF.WarpCore, WF.FieldFluidBus
local fr, ref, reads, pass, fail = 47, false, 0, nil, false
local function near(x, y) assert(math.abs(x-y)<1e-6, tostring(x).." vs "..tostring(y)) end
local o = {scene_id=0, frame=5, frame_s=10, w=2, h=1, time=.25, totaltime=1}
o.getinfo = function(name)
    if name=="reference_frame" then return ref end
    if name=="rendering_id" then return fr end
end
o.copybuffer = function() end
o.clearbuffer = function() end
o.getpixeldata = function(buf,fmt)
    reads=reads+1
    assert(buf==Mask.buf_name(1) and fmt=="rgba")
    return ffi.new("uint8_t[8]", {1,2,3,0,4,5,6,255}),2,1
end
o.pixelshader = function(name,dst,src,params)
    pass = {src=src, params=params, name=name}
    if fail then return false end
end
obj=o
_G._AUL2_BUS={}
"""

TESTS = {
    "mask": """
local rec=assert(Mask.publish(o,1))
assert(not Mask.get(0,o) and not Mask.get(17,o) and not Mask.publish(o,0))
assert(Mask.apply_effect_mask(o,"before",1))
assert(reads==0 and pass.src[3]==rec.buf)
local outer={}
_G._AUL2_PIX_PIN=outer
local v=assert(rec:prepare_cpu(o))
assert(rawequal(v,rec:prepare_cpu(o)) and reads==1 and outer==_G._AUL2_PIX_PIN)
collectgarbage()
local w,dx,dy=v.eval(0,0)
near(w,.5) near(dx,1) near(dy,0)
near(v.eval(-.5,0),0) near(v.eval(.5,0),1)
near(v.eval(0/0,0),0) near(v.eval(1,0),0)
o.frame_s=8 o.frame=7
assert(Mask.get(1,o)==rec)
for _,mode in ipairs({"scene","frame","reference","batch"}) do
    o.scene_id=mode=="scene" and 1 or 0
    o.frame=mode=="frame" and 8 or 7
    ref=mode=="reference"
    fr=mode=="batch" and 48 or 47
    assert(not Mask.get(1,o) and not rec:prepare_cpu(o))
end
assert(Mask.publish(o,1,{bool_op=1}) and pass.params[6]==0)
assert(Mask.publish(o,1,{bool_op=1}) and pass.params[6]==1)
fail=true
assert(not Mask.publish(o,1) and not Mask.get(1,o))
for i,v in ipairs({.25,.75,.25,.5625,.5}) do near(Mask.combine_value(.75,.25,i-1),v) end
""",
    "cloner": """
local function clones(f,ms)
    return PC.Cloner.compute_transforms(o,{count=3,step_x=.5,field=f,mask_slot=ms})
end
local plain=clones(nil,0)
for i,t in ipairs(clones({mode=0,ox=200},0)) do
    near(t.x,plain[i].x) near(t.alpha,1) near(t.weight,0)
end
assert(Mask.publish(o,1))
for i,t in ipairs(clones(nil,1)) do near(t.alpha,(i-1)*.5) end
for _,mode in ipairs({1,2,3,5}) do
    for i,t in ipairs(clones({shape=7,slot=1,mode=mode,ox=10})) do
        near(t.weight,(i-1)*.5)
        near(t.x,plain[i].x+(i-1)*5)
    end
end
assert(reads==1)
o.frame=40
for i,t in ipairs(clones(nil,1)) do near(t.alpha,plain[i].alpha) end
_G._AUL2_BUS.masks[1]={w=100,h=200,buf="stale"}
near(PC.Field93.eval(o,0,0,0,1,1,{shape=7,slot=1}),0)
""",
    "warp": """
local rec=assert(F.publish(o,1,{kind=1,angle_deg=90}))
near(rec.dir_x,0) near(rec.dir_y,1)
near(pass.params[7],0) near(pass.params[8],1)
near(F.publish(o,1,{angle_rad=math.pi}).dir_x,-1)
near(F.publish(o,1,{dir_x=3,dir_y=4}).dir_y,.8)
assert(not F.get(0,o) and not F.get(9,o))
assert(Mask.publish(o,1))
local w=W.accumulate_stage(o,1,4,{fslot=1,mask_slot=1})
assert(w.valid and w.stages==1 and pass.params[16]==1 and pass.src[3]==Mask.buf_name(1))
assert(reads==0)
o.frame_s=0 o.frame=15
assert(W.get(1,o)==w and F.get(1,o))
o.frame=16
assert(not W.get(1,o) and not F.get(1,o))
assert(W.resolve(o,1) and pass.params[9]==0)
_G._AUL2_BUS.buffers={[2]={name="unrelated"}}
for _,i in ipairs({1,2}) do
    W.accumulate_stage(o,1,4,{fslot=1,mask_slot=i})
    assert(pass.params[16]==0 and pass.src[3]=="object" and pass.params[18]==1)
end
fail=true
assert(not W.accumulate_stage(o,1,0,{}).valid)
""",
    "fields": """
local bus=B.bus.raw()
bus.targets={[1]={x=900}}
bus.cam_targets={[1]={x=800}}
assert(not B.bus.effect_field(o,1))
local rec=B.bus.stamp_render({x=42},o)
_G._AUL2_TA_FIELDS={[1]=rec}
bus.ta_fields={[1]=rec}
bus.field={[1]=rec}
assert(B.bus.effect_field(o,1)==rec)
fr=48
assert(not B.bus.effect_field(o,1))
fr=47 ref=true
assert(not B.bus.effect_field(o,1))
ref=false o.scene_id=1
assert(not B.bus.effect_field(o,1))
bus.field[B.bus.render_key(o,1)]=B.bus.stamp_render({x=88},o)
near(B.bus.effect_field(o,1).x,88)
o.frame=123
assert(not B.bus.effect_field(o,1))
""",
    "easing": """
near(B.motion_time(o,0),.25)
near(B.motion_time(o,1,2),.0625)
near(B.motion_time(o,3,nil,nil,0,0,1,1),.25)
for i=0,50 do
    near(B.motion_ease(o,0,1,i),0)
    near(B.motion_ease(o,1,1,i),1)
    B.publish_preset(o,1,i)
    for j=1,63 do
        local t=j/64
        near(B.motion_ease(o,t,2,nil,1), B.motion_ease(o,t,1,i))
    end
end
o.frame=42
near(B.motion_time(o,2,nil,1),.25)
""",
}

PARTICLE = """
local raw_type, math_floor, math_min, math_max, math_sin=type,math.floor,math.min,math.max,math.sin
assert(Mask.publish(o,1))
%s
local m=assert(maskbus_record(1))
local ok,x,y=sample_maskbus(m,1,4,.5,0,0,0,240,2,1)
assert(ok and x==.5 and y==0 and reads==1)
local ok2,x2=sample_maskbus(m,1,4,-.5,0,0,0,240,2,1)
assert(ok2 and x2>-.5 and reads==1)
local ff = F.publish(o,1,{kind=1,angle_deg=90})
local vx,vy=sample_fluid_field(ff,1,0,0,0,0,640,360)
assert(vy>0 and ff:matches(o))
local ax,ay=F.sample_vel(1,.5,.5,0,0)
near(vx,ax*100) near(vy,ay*100)
o.frame=42
assert(not maskbus_record(1) and not ff:matches(o))
"""


def check_chains(vm):
    scripts = {}
    for group in ("Mask", "Lens", "Blur"):
        path = SCRIPT / "[Aul2Box_Pack]" / f"@Aul2Box_{group}.anm2"
        scripts.update(split_bundle(path.read_text("utf-8-sig"), path.stem))
    ok, err = vm.run(_build_mock_host_lua(SCRIPT), "host")
    assert ok, err
    chains = [
        ("マスクバス発行", "mb_source=1 mb_slot=1 mb_preview=0 mb_apply_self=0",
         "レンズボケ", "em_slot=1 bokeh_radius=24", "ps_maskbus_compose", "__aul2_maskbus_1"),
        ("流体力場バス", "ff_slot=1 ff_kind=1 ff_dir=80 ff_preview=0 ff_amp=145",
         "風揺れ布", "wc_mode=4 fw_fslot=1", "ps_wind_fbm_displace", "__aul2_ffield_1"),
        ("流体力場バス", "ff_slot=2 ff_kind=2 ff_preview=0",
         "ワープ統合出力", "wp_stage=4 wp_slot=1 wp_fslot=2 wp_reset=1 wp_action=1 wp_str=20",
         "ps_warp_accum", "__aul2_ffield_2"),
    ]
    for pub, config, reader, options, shader, texture in chains:
        setup = """
_G._AUL2_BUS = {}
obj=__aul2_make_obj(15,60,0.5,2,false)
calls={}
obj.pixelshader=function(name,dst,src,constants)
    calls[#calls+1]=name.."::"..(type(src)=="table" and table.concat(src,"|") or tostring(src))
end
"""
        ok, err = vm.run(setup, "start")
        assert ok, err
        for name, parameters in [(pub, config), (reader, options)]:
            section = scripts[name]
            assert "--hidemenu" not in section.splitlines()
            prelude, _ = _parse_header_bindings(section, 0)
            ok, err = vm.run(prelude + "\n" + parameters + "\n" + _bind_host_controls(section), name)
            assert ok, err
        ok, log = vm.run('return table.concat(calls,"\\n")', "log")
        assert ok and any(shader in row and texture in row for row in log.splitlines()), log
        print(f"PASS {pub} -> {reader}")


def check_mask_modes(vm):
    """Run both mask states for every main selector, providing motion, defocus and sound."""
    setup = """
_G._AUL2_BUS={}
obj=__aul2_make_obj(15,60,.5,2,false)
obj.z=450
obj.getvalue=function(k,t)
    if k=="x" and type(t)=="number" then return t*800 end
    return 0
end
require("aul2box").read_audio_block=function(_,_,n)
    local x={}
    for j=1,n do x[j]=3200 end
    return true,n,44100,x
end
pre,post=0,0
obj.copybuffer=function(dst)
    if dst=="cache:__aul2_emask_pre" then pre=pre+1 end
end
obj.pixelshader=function(name,dst,src,constants)
    if name:find("ps_maskbus_compose",1,true) then
        assert(pre==1 and src[3]==require("aul2_mask_vector").MaskBus.buf_name(1))
        post=post+1
    end
end
assert(require("aul2_mask_vector").MaskBus.publish(obj,1))
"""
    checks = 0
    for path in sorted((SCRIPT / "[Aul2Box_Pack]").glob("*.anm2")):
        for title, body in split_bundle(path.read_text("utf-8-sig"), path.stem):
            if "--select@em_slot:" not in body:
                continue
            control, options = re.search(r"(?m)^--select@(\w+):(.+)$", body).groups()
            init, _ = _parse_header_bindings(body, 0)
            for value in re.findall(r"=(-?\d+)(?:,|$)", options)[1:]:
                for enabled in (0, 1):
                    label = f"{title} {control}={value} em_slot={enabled}"
                    params = f"{control}={value} em_slot={enabled}"
                    ok, err = vm.run(f"{setup}\n{init}\n{params}\n" + _bind_host_controls(body), label)
                    assert ok, (label, err)
                    ok, counts = vm.run('return pre.."/"..post', label)
                    assert ok and counts == f"{enabled}/{enabled}", (label, counts)
                    checks += 1
    assert checks > 0
    print(f"PASS {checks} MaskBus toggle cases")


def check_spatial_chains(vm):
    """Run complete consumers against an actual TA publisher, then skip a frame."""
    scripts = {}
    for group in ("Text", "Particle", "Motion", "Fracture"):
        path = SCRIPT / "[Aul2Box_Pack]" / f"@Aul2Box_{group}.anm2"
        scripts.update(split_bundle(path.read_text("utf-8-sig"), path.stem))
    consumers = {
        "文字標準アニメ": "ta_ef_mode=1 ta_ef_slot=1",
        "形状分割": "sh_ef_mode=1 sh_ef_slot=1",
        "破片と崩壊": "fr_ef_mode=1 fr_ef_slot=1",
        "粒子本体": "ef_mode=1 ef_slot=1 ef_str=100 ef_rad=240",
    }
    setup = """
obj=__aul2_make_obj(15,60,.5,2,false)
_G._AUL2_BUS={}
local bus=require("aul2box").bus
original=bus.effect_field
bus.effect_field=function(o,s)
    local value=original(o,s)
    observed=value~=nil
    return value
end
"""
    ok, err = vm.run(setup, "spatial")
    assert ok, err

    def run(title, config):
        body = scripts[title]
        init, _ = _parse_header_bindings(body, 0)
        ok, err = vm.run(init + "\n" + config + "\n" + _bind_host_controls(body), title)
        assert ok, (title, err)

    run("TA空間場", "ef_slot=1 ef_preview=0 tas_cat=0")
    for expected, frame in (("true", 15), ("false", 32)):
        for title, params in consumers.items():
            run(title, f"obj=__aul2_make_obj({frame},60,.5,2,false) observed=nil {params}")
            assert vm.run("return tostring(observed)") == (True, expected), (title, frame)
    vm.run('require("aul2box").bus.effect_field=original')
    print("PASS TA field -> 4 consumers, same/expired frame")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--luajit-dll", type=Path, default=os.environ.get("LUAJIT_DLL"))
    args = parser.parse_args()
    dll = find_luajit_dll(args.luajit_dll)
    if not dll:
        parser.error("Supply --luajit-dll or LUAJIT_DLL")
    tests = TESTS.copy()
    particle = SCRIPT / "[Aul2Box_Pack]" / "@Aul2Box_Particle.anm2"
    engine_src = (SCRIPT / "aul2_lib" / "particle_engine.lua").read_text("utf-8-sig")
    for title, body in split_bundle(particle.read_text("utf-8-sig"), particle.stem):
        if title in {"粒子本体", "粒子出力"}:
            if "local function maskbus_record" in body:
                src = body
            else:
                assert 'B.lib("particle_engine")' in body, title
                src = engine_src
            start = src.index("local function maskbus_record")
            end = src.index("\nend\n", src.index("local function sample_fluid_field", start)) + 5
            tests[title] = PARTICLE % src[start:end]
    assert len(tests) == len(TESTS) + 2
    vm = LuaJITVM(dll)
    try:
        preload_entries = [(name, SCRIPT / f"{name}.lua") for name in ("aul2box", "aul2_path_cloner", "aul2_mask_vector", "aul2_warp_field")]
        for mod_path in sorted((SCRIPT / "aul2_lib").glob("*.lua")):
            preload_entries.append((f"aul2_lib.{mod_path.stem}", mod_path))
        pack_dir = SCRIPT / "[Aul2Box_Pack]"
        if pack_dir.is_dir():
            for mod_path in sorted(pack_dir.glob("*.lua")):
                preload_entries.append((mod_path.stem, mod_path))
        for mod_key, mod_path in preload_entries:
            src = mod_path.read_text("utf-8-sig")
            eq = "===="
            while "]" + eq + "]" in src:
                eq += "="
            ok, err = vm.run(f'package.preload["{mod_key}"]=function(...) return assert(loadstring([{eq}[\n{src}\n]{eq}], "@{mod_path.name}"))(...) end', mod_key)
            if not ok:
                raise RuntimeError(err)
        for name, test in tests.items():
            ok, err = vm.run(COMMON + test, name)
            if not ok:
                raise RuntimeError(f"{name}: {err}")
            print(f"PASS {name}")
        check_chains(vm)
        check_spatial_chains(vm)
        check_mask_modes(vm)
    finally:
        vm.close()


if __name__ == "__main__":
    main()

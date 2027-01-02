"""Replay actual Aul2Box effects against a shared LuaJIT host and validate their handoffs."""
import verify_all as v
from test_particle_handoff import source as particle_source
from test_physics_units import PACK, SCRIPT


def source():
    yield from list(particle_source())[:-1]
    for name, path in (("aul2_geometry_support", PACK), ("aul2_path_cloner", SCRIPT),
                       ("aul2_mask_vector", SCRIPT), ("aul2_lib.shot_link", SCRIPT)):
        src = (path / (name.replace(".", "/") + ".lua")).read_text("utf-8-sig")
        yield f'package.preload["{name}"]=assert(loadstring([====[{src}]====],"@{name}"))'
    for label, filename, name in (("life", "Particle", "万象粒子の寿命"),
                                  ("link", "Projection", "運動リンク")):
        path = PACK / ("@Aul2Box_" + filename + ".anm2")
        body = dict(v.split_bundle(path.read_text("utf-8-sig"), path.stem))[name]
        setup, _ = v._parse_header_bindings(body, 0)
        body = v._bind_host_controls(body)
        yield f'effects.{label}={{assert(loadstring([====[{setup}]====])),assert(loadstring([====[{body}]====],"@{label}"))}}'
    yield r"""
local function actor(frame)
    local o=sample(frame)
    o.screen_w,o.screen_h,o.framerate,o.originframe=960,540,30,frame
    o.id=42
    return o
end
local function solve(frame,threshold,mode)
    local o=actor(frame)
    run("body",o,{p2_out=1,p2_limit=threshold or 100,p2_repeat=mode or 0,p2_vx=60})
    return assert(B.bus.motion(o,1),"motion missing")
end
reset()
local warm
for i=0,27 do warm=solve(i) end
local h=assert(warm.hit,"no plane contact")
assert(h.ny==-1 and h.impulse>0 and h.speed>=100 and h.time>0)
near(warm.age,27/30-h.time)
reset()
local cold=solve(27)
near(warm.hit.time,cold.hit.time)
near(warm.hit.x,cold.hit.x)
assert(not solve(2).hit)
near(solve(27).age,warm.age)
local o=actor(27)
o.scene_id=2
assert(not B.bus.motion(o,1))
o.scene_id=0
local saved=o.getinfo
o.getinfo=function(k) if k=="rendering_id" then return 49 end return false end
assert(not B.bus.motion(o,1))
o.getinfo=saved
assert(B.bus.motion(o,1) and not B.bus.motion(actor(28),1))
global={}
local receiver=actor(27)
run("link",receiver,{src=3,input=1,output=2,field=3,target=4})
local copy=assert(B.bus.motion(o,2))
near(copy.x,h.x); near(copy.y,h.y)
near(B.bus.effect_field(o,3).x,copy.x)
near(B.bus.get_target(4).x,copy.x)
local shot=require("aul2_lib.shot_link")
near(shot.point(o,global,4)[2],h.y)
assert(not shot.point(actor(28),global,4))
local ref=actor(27)
ref.getinfo=function(k) if k=="rendering_id" then return 47 end return k=="reference_frame" end
assert(not B.bus.motion(ref,1) and not B.bus.effect_field(ref,3))
local req
local mod={get_capabilities=function()return {has_particle_field=1,has_lifetime_spin=1}end,
    prepare_particles=function(what)req=what return 1 end,dispatch_status=function()return 1 end}
o.module=function(k) if k=="ParticleFX" then return mod end end
o.effect=function() end
local function emit(lag)
    req=nil
    o.alpha=1
    run("life",o,{g_link=1,g_link_delay=lag,g_age_mode=0})
    run("emitter",o,{p_prewarm=0})
    return req
end
assert(not emit(4),"particles emitted before impact")
assert(emit(.01),"missing impact emission")
near(req.time,warm.age-.01)
local x,y=B.bus.contact_local(o,h)
near(req.origin_x,x); near(req.origin_y,y)
assert(not solve(27,4000).hit)
assert(not emit(0))
B.bus.publish_motion(o,1,nil)
assert(not B.bus.motion(o,1))

reset()
local later=solve(90,80,1)
assert(later.hit and later.hit.time>h.time,"latest contact did not advance")
near(solve(90,80,0).hit.time,h.time)
local geom=require("aul2_geometry_support")
local points={{0,0,0,10,0,0},{10,0,0,0,0,10}}
local curved=geom.cubic(points,4,false,1)
assert(#curved==5)
near(curved[3].x,5);near(curved[3].y,7.5)
near(geom.cubic(points,4,true,0)[3].y,0)
local calls=0
local poly={morph_match=function(a,b,n) calls=calls+1; return a,b end}
local function match(x) geom.align(poly,{{0,0},{x,0}},{{0,1},{0,2}},2) end
match(1);match(1);match(2);assert(calls==2)
for i=3,11 do match(i) end
match(1);assert(calls==12)
local m=geom.view({w=80,h=64,rz=31,cx=2,cy=1,zoom=1.7},123,234,2,1.5,-14)
for i,v in ipairs(geom.relative(m,m)) do near(v,({1,0,0,0,1,0})[i]) end
local paths=require("aul2_path_cloner").PathBus
local obj=actor(7)
paths.publish(obj,3,curved,{closed=false})
assert(paths.current(obj,3))
assert(not paths.current(actor(8),3))
run('link',obj,{src=1,path=3,output=4,pos=0})
near(B.bus.motion(obj,4).x,20)
return "OK"
"""


if __name__ == "__main__":
    vm = v.LuaJITVM(v.find_luajit_dll(None))
    try:
        ok, result = vm.run("\n".join(source()))
        if not ok:
            raise RuntimeError(result)
        print("Motion links:", result)
    finally:
        vm.close()

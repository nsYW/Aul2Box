"""Exercise the unit/delay/rigid -> particle bridge in the actual packed Lua sections."""
import group_particles as groups
import verify_all as v
from test_physics_units import script, PACK


def source():
    setup = list(script())
    yield from setup[:-1]
    text = setup[-1].split("for mode=1,3 do",1)[0]
    for label, filename, name in (("emitter","Particle",groups.BODY),("offset","Motion","独立遅延")):
        path=PACK / ("@Aul2Box_"+filename+".anm2")
        section=dict(v.split_bundle(path.read_text("utf-8-sig"),path.stem))[name]
        default=v._parse_header_bindings(section,0)[0]
        yield f'effects.{label}={{assert(loadstring([====[{default}]====])),assert(loadstring([====[{v._bind_host_controls(section)}]====],"@{label}"))}}'
    yield text
    yield r"""
reset()
local o=sample(4)
o.id=112
o.num,o.index=2,1
o.time,o.framerate=4/30,30
run('offset',o,{id_delay=200,id_comp=0})
local clock=assert(_AUL2_BUS.particle_clock)
assert(clock.waiting and clock.time==0)
local req
local mod={get_capabilities=function()return {has_particle_field=1}end,
  prepare_particles=function(what)req=what return 1 end,dispatch_status=function()return 1 end}
o.module=function(k)if k=='ParticleFX' then return mod end end
o.effect=function() end
run('emitter',o,{g_source=8})
assert(not req and o.alpha==0)
o.alpha=1
o.index=0
run('emitter',o,{g_source=8,p_prewarm=0})
assert(req and req.source==1)
near(req.time,4/30)
o.index=1
run('offset',o,{id_delay=50,id_comp=0})
run('emitter',o,{g_source=8,p_prewarm=0})
near(req.time,4/30-.05)
run('body',o,{p2_vx=80})
local rec=assert(_AUL2_BUS.particle_body)
assert(rec:matches(o) and rec.index==1 and #rec.anchors==1)
assert(rec.anchors[1].vx>0)
local lo,hi=1e9,-1e9
o.drawpoly=function(v)
  for _,p in ipairs(v)do lo=math.min(lo,p[1]);hi=math.max(hi,p[1])end
end
local function render()
  o.w,o.h=72,32
  lo,hi=1e9,-1e9
  run('emitter',o,{g_source=8,p_prewarm=0,p_speed=0,g_points=1,g_grav=0,g_wind=0,g_sprite=3,g_size=1})
  assert(lo<=hi,"emitter did not draw")
  return .5*(lo+hi)
end
local first=render()
rec.anchors[1].vx=0
local second=render()
assert(second>first,"velocity was lost")
rec.anchors[1].x=60
assert(math.abs(render()-second-60)<.01)
rec.anchors[1].wake={n=1,fps=30,-10,5,-10,5}
assert(math.abs(render()-second-50)<.01)
o.frame,o.originframe=5,5
req=nil
run('emitter',o,{g_source=8,p_prewarm=0})
assert(req and req.source==1,"stale body leaked")
reset()
local n=sample(4)
n.id=123
n.num,n.index=2,0
run("text",n,{ta_unit=2,ta_auto=0,ta_prog=50})
run("body",n,{p2_shape=5})
local combined=assert(_AUL2_BUS.particle_body)
assert(combined:matches(n) and #combined.anchors==2)
assert(combined.anchors[1].x~=combined.anchors[2].x,"merged centers")

-- Resolve the downstream base emitter, not a frame-old particle record.
-- Turning the emitter around should reverse both the reaction and the
-- velocity seen by the following emitter. Test both world entry points.
local opts={p2_jet_mass=.001,p2_gscale=0,p2_mass=1,p2_rest=0}
local props={["放出元"]="単位・剛体",["射出角"]=0,["毎秒の放出数"]=200,
    ["放出パターン"]="連続放出",["待機合成"]="通常放出",["初速"]=300,["拡散角"]=0}
local function recoil(frame,managed,waiting)
    local a=sample(frame)
    a.id,a.time,a.framerate=122,frame/30,30
    if managed then run("field",sample(frame),{world_id=1,debug_mode=0}) end
    local gv=a.getvalue
    a.getvalue=function(k,name,t)
        if k=="粒子本体@Aul2Box_Particle" then return props[name] end
        return gv(k,name,t)
    end
    if waiting then
        _AUL2_BUS.particle_clock=B.bus.stamp_render({
            id=a.id,layer=a.layer,num=a.num,index=a.index,time=0,waiting=true},a)
    end
    run("body",a,opts)
    local body=world(1).last_states[3001]
    local anchor=_AUL2_BUS.particle_body.anchors[1]
    near(anchor.vx,body.vx)
    return body.vx,body.x,anchor.wake
end
for _,managed in ipairs({false,true}) do
    reset()
    local vx0,x0,trail=recoil(25,managed)
    assert(vx0 < -40 and x0<20, "missing jet reaction "..vx0)
    assert(trail.n==8)
    local _,prior=recoil(20,managed)
    near(trail[11],prior-x0)
    recoil(3,managed)
    local vx1,x1,replayed=recoil(25,managed)
    near(vx0,vx1);near(x0,x1)
    for j=1,#trail do near(replayed[j],trail[j]) end
    reset()
    for j=0,24 do recoil(j,managed) end
    local vx2,x2=recoil(25,managed)
    near(vx0,vx2);near(x0,x2)
    props["射出角"]=180
    near(recoil(25,managed),-vx0)
    opts.p2_mass=2
    near(recoil(25,managed),-vx0*.5)
    opts.p2_mass=1
    props["射出角"],props["拡散角"]=0,360
    near(recoil(25,managed),0)
    props["拡散角"]=0
    props["放出元"]="矩形面"
    near(recoil(25,managed),0)
    props["放出元"]="単位・剛体"
    opts.p2_jet_mass=0
    near(recoil(25,managed),0)
    opts.p2_jet_mass=.001
    reset()
    near(recoil(25,managed,true),0)
end
reset()
props["放出パターン"],props["単発の総数"],props["発生時間"]="一回のみ",100,.2
local peak=recoil(6,false)
assert(peak < -28 and peak > -30)
assert(recoil(30,false)>peak,"single emission continued forever")
return 'OK'
"""


if __name__ == "__main__":
    vm = v.LuaJITVM(v.find_luajit_dll(None))
    try:
        ok, result = vm.run("\n".join(source()))
        if not ok:
            raise RuntimeError(result)
        print("Particle handoff:",result)
    finally:
        vm.close()

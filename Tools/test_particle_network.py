"""Exercise the Wanxiang network controls in the same LuaJIT as the other panel tests."""
import group_particles as groups
import verify_all as v
from test_particle_field import SCRIPT, BUNDLE


def source():
    sections = dict(v.split_bundle(BUNDLE.read_text(encoding="utf8"), BUNDLE.stem))
    yield v._build_mock_host_lua(SCRIPT)
    lib = (SCRIPT / "aul2box.lua").read_text(encoding="utf8")
    yield f"package.preload.aul2box=assert(loadstring([====[{lib}]====]))"
    for var, key in (("modifier", "万象粒子の寿命"), ("panel", groups.BODY)):
        body = sections[key]
        assert len(groups.controls(body)) <= 200
        defaults = v._parse_header_bindings(body, 0)[0]
        yield f"local {var}_init=assert(loadstring([====[{defaults}]====]))"
        yield f"local {var}=assert(loadstring([====[{v._bind_host_controls(body)}]====]))"
    yield r"""
local B=require("aul2box")
local o=__aul2_make_obj(207,611,6.9,20.36,false)
o.w,o.h,o.screen_w,o.screen_h,o.id,o.effect_id=1280,720,1280,720,901,101
local m=setmetatable({obj=o},{__index=_G})
local e=setmetatable({obj=o},{__index=_G})
setfenv(modifier_init,m)()
setfenv(panel_init,e)()
e.g_points,e.g_line_on,e.g_face_on,e.g_reach=0,1,1,128
e.g_sprite,e.g_rate,e.g_count=0,280,5000
m.g_age_mode,m.g_net_guard,m.g_net_fade,m.g_net_cx=0,85,22,40
local request
local mod={
    get_capabilities=function()return {has_particle_field=1,has_network_clearance=1}end,
    prepare_particles=function(f) request=f return 101 end,
    dispatch_status=function()return 1 end
}
o.module=function(k) if k=="ParticleFX" then return mod end end
o.effect=function()end
setfenv(modifier,m)()
setfenv(panel,e)()
assert(request and request.points==0 and request.net_guard==.85 and request.net_feather==.22)
assert(request.net_x==40 and request.net_y==0 and request.net_w==480 and request.net_h==160)
setfenv(panel,e)()
assert(request.net_guard==0 and request.net_feather==.45,"modifier leaked beyond one draw")
local f={net_x=0,net_y=0,net_w=100,net_h=50,net_guard=1}
local function p(x,y) return {x=x,y=y} end
local clear=B.particle_graph_clearance
assert(clear(f,p(-100,0),p(100,0))==0,"crossing line")
assert(clear(f,p(-100,-100),p(100,-100),p(0,100))==0,"enclosing facet")
assert(clear(f,p(0,100),p(100,-100),p(-100,-100))==0,"opposite winding")
assert(clear(f,p(-100,25),p(100,25))==1,"outer boundary")
assert(math.abs(clear(f,p(-100,20),p(100,20))-.5)<1e-6,"soft rim")
assert(clear(f,p(0,0),p(0,0))==0,"zero length")
local total=0
o.drawpoly=function(verts)
    for _,v in ipairs(verts) do total=total+v[#v] end
end
o.copybuffer=function()return true end
o.setoption=function()end
o.getoption=function(k)return k=="drawtarget" and "framebuffer" or "none" end
local function flat(strength)
    request.net_guard,request.net_w,request.net_h=strength,10000,10000
    total=0
    B.render.flat_particles(o,request,1280,720)
    return total
end
local all=flat(0)
assert(all>0 and flat(1)==0 and math.abs(flat(.5)/all-.5)<1e-4,"flat fallback")
-- No network-capable plugin, no dots, and too many emitters for the
-- lightweight flat renderer. The script stack must still submit geometry.
local old,loader=mod,o.module
mod={get_capabilities=function()return {has_particle_field=1}end,
     prepare_particles=function()error("unsupported native graph path")end}
o.module=function(k) if k=="ParticleFX" then return mod end end
e.g_rate,e.g_count=800,2100
total=0
setfenv(modifier,m)()
setfenv(panel,e)()
assert(total>0 and B.last_particle_fallback,"graph-only fallback")
mod,o.module=old,loader
local function custom(strength)
    m.g_net_guard,m.g_net_w,m.g_net_h=strength,10000,10000
    e.join_wf,e.g_rate,e.g_count=1,70,3000
    total=0
    setfenv(modifier,m)()
    setfenv(panel,e)()
    return total
end
local sum=custom(0)
assert(sum>0 and custom(100)==0 and math.abs(custom(50)/sum-.5)<1e-4,"stack fallback")
e.p_pattern,e.g_total,e.g_points,e.g_line_on,e.g_face_on=1,3001,1,0,0
setfenv(panel,e)()
local d=B.last_particle_fallback
assert(d and d.limit==3000 and d.requested==3001 and d.status=="particle_script_limit")
e.join_wf=0
setfenv(panel,e)()
assert(not B.last_particle_fallback and request.count==3001)
return "Network controls passed: one-shot binding, geometry, both Lua fallbacks and limit diagnostics"
"""


if __name__ == "__main__":
    vm = v.LuaJITVM(v.find_luajit_dll(None))
    try:
        ok, message = vm.run("\n".join(source()), "particle_network")
        if not ok:
            raise RuntimeError(message)
        print(message)
    finally:
        vm.close()

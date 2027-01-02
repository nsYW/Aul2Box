"""Exercise camera-projected conics, their paired arcs, depth and live lighting."""
import re

import perfopt_cli
import verify_all as v
from test_physics_units import PACK, SCRIPT, script


def source():
    boiler = list(script())
    yield from boiler[:-1]
    for name, folder in (("aul2_geometry_support", PACK), ("aul2_sdk", SCRIPT),
                         ("aul2_lib.geom2d", SCRIPT)):
        src = (folder / (name.replace(".", "/") + ".lua")).read_text("utf-8-sig")
        yield f'package.preload["{name}"]=assert(loadstring([====[{src}]====],"@{name}"))'
    yield boiler[-1].split("for mode=1,3 do", 1)[0]
    path = PACK / "@Aul2Box_Projection.anm2"
    sections = dict(v.split_bundle(path.read_text("utf-8-sig"), path.stem))
    fxc = perfopt_cli.find_fxc()
    for tag, name in (("arc", "楕円弧"), ("depth", "奥行きリンク"), ("normal", "法線反射"),
                      ("motion", "運動リンク")):
        body = sections[name]
        errors = []
        v._audit_script2_static_contracts(str(path), name, body, errors)
        assert not errors, errors
        if fxc:
            for shader, src in re.findall(r"--\[\[pixelshader@([^:]+):(.*?)\]\]", body, re.S):
                result = perfopt_cli.compile_hlsl_fxc(fxc, (str(path), 1, "pixelshader", shader, src))
                if not result.compiled:
                    raise RuntimeError(result.error_msg)
        setup, _ = v._parse_header_bindings(body, 0)
        yield f'effects.{tag}={{assert(loadstring([====[{setup}]====])),assert(loadstring([====[{v._bind_host_controls(body)}]====],"@{tag}"))}}'
    yield r"""
global={}
reset()
local last
local function actor(n)
 local o=sample(n or 27)
 o.originframe=n or 27
 o.zoom,o.sx,o.sy,o.x,o.y,o.cx,o.cy,o.ox,o.oy,o.rz,o.alpha=1,1,1,0,0,0,0,0,0,0,1
 o.w,o.h=960,540
 o.getoption=function(k) if k=="camera_mode" then return 0 end end
 o.clearbuffer=function() end
 o.copybuffer=function() return true end
 o.pixelshader=function(shader,dst,src,cb) last={shader=shader,src=src,cb=cb} end
 return o
end
local function draw(values,o)
 o=o or actor()
 last=nil
 run("arc",o,values)
 return last and last.cb
end
local o=actor()
local axis={rx=75,ry=50,px=7,py=-10,angle=90,orbit=90,outslot=1}
local cb=draw(axis)
near(cb[20],0)
local m=B.bus.motion(o,1)
near(m.x,-43); near(m.y,-10);near(m.magnification,1)
local cam={x=0,y=0,z=-800,tx=0,ty=0,tz=0,ux=0,uy=-1,uz=0,rz=0,d=900,dt=0}
B.bus.publish_view(o,global,2,cam)
local p={rx=75,ry=120,incl=30,lens=2,orbit=90,outslot=3,halfarc=1,shiftx=12,shifty=-25}
cb=draw(p)
near(cb[20],1)
near(cb[24],1)
local function check(c,x,y,ax,ay)
 local z=c[33]*x+c[34]*y+c[35]
 near((c[25]*x+c[26]*y+c[27])/z,ax)
 near((c[29]*x+c[30]*y+c[31])/z,ay)
end
m=B.bus.motion(o,3)
near(m.x,12);near(m.y,120*math.cos(math.rad(30))*900/860-25)
near(m.camera_depth,860);near(m.magnification,900/860)
check(cb,m.x,m.y,0,1)
check(cb,12+75*900/800,-25,1,0)
local paired=draw({arcsrc=3,halfarc=2})
near(paired[24],2)
for i=25,84 do near(cb[i],paired[i]) end
local body=actor()
run("motion",body,{src=2,input=3,followzoom=1})
near(body.ox,m.x);near(body.oy,m.y);near(body.zoom,900/860)
run("depth",body,{depthslot=3,write=2})
near(B.bus.read_render("layer_depth",o,2).depth,860)
local clipped=draw({arcsrc=3,occslot=2,halfarc=2})
near(clipped[88],1);near(clipped[92],860);near(clipped[93],800)
assert(last.src=="cache:abx_z_2")
B.bus.publish_view(o,global,4,cam)
local unrelated=draw({lens=4,occslot=2})
near(unrelated[88],0)
assert(last.src=="object")
-- The target moves when the camera rolls. A rendered frame cannot supply
-- geometry for an old camera packet or for a second scene.
cam.rz=90
B.bus.publish_view(o,global,2,cam)
local c=draw(p)
local v=B.bus.motion(o,3)
near(v.x,12-(m.y+25));near(v.y,-25)
check(c,v.x,v.y,0,1)
assert(not draw({arcsrc=3},actor(28)))
local foreign=actor()
foreign.scene_id=1
assert(not draw(p,foreign))
assert(not draw({arcsrc=3},foreign))
assert(B.bus.motion(o,3))
local exposure={}
for i=-2,2 do
 local row={}
 for k,w in pairs(cam) do row[k]=w end
 row.dt=i*.003
 row.x=i*15
 exposure[i+3]=row
end
B.bus.publish_view(o,global,2,cam,exposure)
local multi=draw(p)
near(multi[20],5)
near(multi[36],-.006)
near(multi[84],.006)
for i=25,36 do near(multi[i+24],c[i]) end
near(B.bus.motion(o,3).x,v.x)
assert(not draw({lens=5,outslot=3}))
assert(not B.bus.motion(o,3))
assert(not draw({arcsrc=3}))
-- Read only current-frame shared buffers and material light packets.
local pool=B.bus.raw()
pool.buffers={[19]=B.bus.stamp_render({name="cache:map",w=64,h=32},o)}
local lamp={kind=0,x=0,y=0,z=-120,dx=0,dy=0,dz=1,r=.9,g=.45,b=.1,
 intensity=2,radius=12,falloff=400,cone_deg=90,softness=.15}
B.bus.publish_material_light(o,global,1,lamp)
run("normal",o,{envslot=19,envamount=70,envyaw=180,lamp=1})
assert(last.src[2]=="cache:map")
near(last.cb[16],.7);near(last.cb[20],.5)
near(last.cb[23],-1)
assert(last.cb[24]>0 and last.cb[24]<2)
near(last.cb[25],.9)
run("normal",actor(28),{envslot=19,lamp=1})
assert(last.src=="object")
near(last.cb[16],0)
near(last.cb[24],0)
-- Shared texture names survive a VM boundary. A clear invalidates even a
-- local copy, and a render from another time must not reuse the texture.
local tag=B.bus.stamp_render({},o)
global.Aul2Box_shared_27=tag.frame..":"..tag.batch
run("normal",o,{envslot=27,envamount=42})
assert(last.src[2]=="cache:aul2_bus_27")
near(last.cb[16],.42)
assert(not B.bus.shared_texture(actor(28),global,27))
global.Aul2Box_shared_19=""
assert(not B.bus.shared_texture(o,global,19))
return "OK"
"""


if __name__ == "__main__":
    vm = v.LuaJITVM(v.find_luajit_dll(None))
    try:
        ok, result = vm.run("\n".join(source()))
        if not ok:
            raise RuntimeError(result)
        print("Projected arcs:", result)
    finally:
        vm.close()

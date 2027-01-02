"""Exercise the shared camera shutter, relative trajectory and actual blur panel."""
import re

import perfopt_cli
from test_motion_easing import PACK, SCRIPT, bundle, v


def program():
    yield v._build_mock_host_lua(SCRIPT)
    for key in ("aul2box", "aul2_sdk", "aul2_lib.shot_link", "aul2_geometry_support", "aul2_path_cloner"):
        root = PACK if key == "aul2_geometry_support" else SCRIPT
        code = (root / (key.replace(".", "/") + ".lua")).read_text("utf-8-sig")
        yield f'package.preload["{key}"]=assert(loadstring([====[{code}]====],"@{key}"))'
    for tag, filename, panel in (("rail", "@Aul2Box_Camera.cam2", "空間曲線カメラ"),
                                 ("blur", "@Aul2Box_Blur.anm2", "動感ブラー")):
        body = bundle(filename)[panel]
        errors = []
        v._audit_script2_static_contracts(filename, panel, body, errors)
        assert not errors, errors
        setup, _ = v._parse_header_bindings(body, 0)
        yield f'local {tag}={{assert(loadstring([====[{setup}]====])),assert(loadstring([====[{v._bind_host_controls(body)}]====],"@{tag}"))}}'
        if tag == "blur":
            name = "ps_auto_vel_blur_path"
            shader = re.search(r"--\[\[pixelshader@" + name + r":(.*?)\]\]", body, re.S)[1]
            fxc = perfopt_cli.find_fxc()
            if fxc:
                result = perfopt_cli.compile_hlsl_fxc(fxc, (filename, 1, "pixelshader", name, shader))
                assert result.compiled, result.error_msg
                print(name, "compiled with FXC")
    yield r"""
local B=require("aul2box")
local link=require("aul2_lib.shot_link")
local g={}
local function run(f,o,params)
    local t=setmetatable({obj=o,global=g},{__index=_G})
    setfenv(f[1],t)()
    for k,v in pairs(params) do t[k]=v end
    return setfenv(f[2],t)()
end
local count=0
local function near(a,b)
    assert(math.abs(a-b)<1e-6, tostring(a).." vs "..tostring(b))
    count=count+1
end
local batch,ref=8,false
local o={frame=60,originframe=200,time=1,totaltime=2,framerate=60,scene_id=3,
         x=0,y=0,z=0,rx=0,ry=0,rz=0,zoom=1,w=64,h=32,alpha=1,layer=5}
o.getinfo=function(k)
    if k=="reference_frame" then return ref end
    if k=="rendering_id" then return batch end
end
local speed=1200
local function publish(angle)
    local cam={x=0,y=0,z=-1000,tx=0,ty=0,tz=0,ux=0,uy=-1,uz=0,d=1000,rz=0}
    o.getoption=function(k) if k=="camera_param" then return cam elseif k=="section_num" then return 1 end end
    o.setoption=function(k,v) assert(k=="camera_param");cam=v end
    o.getvalue=function(k,t,u)
        if k=="カメラ制御" then k,t=t,u end
        if k=="x" or k=="目標X" then return (t-o.time)*speed end
        if k=="z" then return -1000 end
        return 0
    end
    run(rail,o,{sc_path_mode=0,sc_view_slot=4,sc_exposure=angle})
    near(cam.x,0); near(cam.d,1000)
    assert(B.bus.read_view(o,g,4))
    return B.bus.read_exposure(o,g,4)
end
assert(not publish(0))
local p=publish(180)
for i=1,5 do
    near(p[i].dt,(i-3)/480); near(p[i].x,(i-3)*2.5); near(p[i].tx,p[i].x)
end
ref=true; assert(not B.bus.read_exposure(o,g,4)); ref=false
batch=9; assert(not B.bus.read_exposure(o,g,4)); batch=8
o.scene_id=4; assert(not B.bus.read_exposure(o,g,4)); o.scene_id=3
o.originframe=201; assert(not B.bus.read_exposure(o,g,4)); o.originframe=200
assert(not B.bus.read_exposure(o,g,1))
speed=600; near(publish(180)[5].x,2.5)
speed=1200; p=publish(180)
local function object(dx,dr,dz)
    o.getvalue=function(k,t)
        if k=="zoom" then return 100+dz*(t-1) end
        if k=="rz" then return dr*(t-1) end
        if k=="x" then return dx*(t-1) end
        return 0
    end
end
object(1200,0,0)
local a,m=link.exposure(o,p,90,1,200,true,true,false)
near(m,0)
object(0,0,0)
a,m=link.exposure(o,p,90,1,200,true,true,false)
near(m,5); near(a[1][1],5); near(a[5][1],-5)
local cb
o.copybuffer=function() return true end
o.effect=function() end
o.pixelshader=function(name,dst,src,params)
    if name=="ps_auto_vel_blur_path" then cb=params end
end
run(blur,o,{mb_preset=3,ab_path=2,ab_view=4,ab_shutter=90,ab_gain=100})
assert(cb and #cb==32)
near(cb[12],1); near(cb[13],5); near(cb[29],-5)
object(1200,240,480)
local b,peak,r,z=link.exposure(o,nil,180,1,3,true,true,false)
near(peak,3);near(r,math.rad(1));near(z,.02)
near(b[3][1],0)
b=link.exposure(o,nil,180,1,30,false,false,true)
near(b[1][1],-10);near(b[5][1],0);near(b[1][3],0);near(b[1][4],0)
o.time=0
local first=publish(360)
near(first[1].dt,0); near(first[5].dt,1/120)
o.time=2
near(publish(360)[5].dt,0)
assert(not publish(0))

-- P1 Fix 3: Shutter-exposure 5-pose sampling captures PathBus auto-time, manual track.sc_pbus_u, and rig tracks
do
    local PC = require("aul2_path_cloner")
    o.time = 1.0
    o.totaltime = 2.0
    o.frame = 60
    o.originframe = 200
    PC.PathBus.publish(o, 7, {{0,0,-1000},{1200,0,-1000}}, {curve_type="polyline", samples=32, global=g})
    local cam = {x=0,y=0,z=-1000,tx=0,ty=0,tz=0,ux=0,uy=-1,uz=0,d=1000,rz=0}
    o.getoption = function(k) if k=="camera_param" then return cam elseif k=="section_num" then return 1 end end
    o.setoption = function(k,v) cam=v end
    o.getvalue = function(k,t) return 0 end
    run(rail, o, {sc_path_mode=0, sc_view_slot=5, sc_exposure=180, sc_body_path=7, sc_pbus_auto=1})
    local ep = B.bus.read_exposure(o, g, 5)
    assert(ep and ep[1].x < ep[3].x - 1.0 and ep[5].x > ep[3].x + 1.0,
        "PathBus auto-time exposure must capture velocity: "..tostring(ep and ep[1].x).." "..tostring(ep and ep[5].x))

    -- Manual track.sc_pbus_u + track.sc_rig_dolly / yaw / fov velocity
    cam = {x=0,y=0,z=-1000,tx=0,ty=0,tz=0,ux=0,uy=-1,uz=0,d=1000,rz=0}
    o.getvalue = function(k,t)
        if k == "track.sc_pbus_u" then return 50.0 + (t - 1.0) * 100.0 end
        if k == "track.sc_rig_yaw" then return (t - 1.0) * 120.0 end
        if k == "track.sc_rig_dolly" then return (t - 1.0) * 200.0 end
        if k == "track.sc_rig_fov" then return (t - 1.0) * 60.0 end
        return 0
    end
    run(rail, o, {sc_path_mode=0, sc_view_slot=6, sc_exposure=180, sc_body_path=7, sc_pbus_auto=0, sc_pbus_u=50})
    local ep2 = B.bus.read_exposure(o, g, 6)
    assert(ep2 and ep2[1].x ~= ep2[5].x and ep2[1].d ~= ep2[5].d,
        "Manual track.sc_pbus_u and rig tracks must vary across 5 exposure poses")
    count = count + 4
end
return count.." exposure checks passed"
"""


if __name__ == "__main__":
    vm = v.LuaJITVM(v.find_luajit_dll(None))
    try:
        ok, report = vm.run("\n".join(program()), "camera_exposure")
        if not ok:
            raise RuntimeError(report)
        print(report)
    finally:
        vm.close()

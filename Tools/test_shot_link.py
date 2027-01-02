"""Exercise the real scripts with a cleared Lua bus and a shared host global."""
from test_motion_easing import SCRIPT, bundle, v

def program():
    yield v._build_mock_host_lua(SCRIPT)
    for key in ("aul2box","aul2_sdk","aul2_lib.shot_link"):
        source=(SCRIPT/(key.replace(".","/")+".lua")).read_text("utf8")
        yield f'package.preload["{key}"]=assert(loadstring([====[{source}]====]))'
    for var, path, name in (("cut","Transition.scn2","複合トランジション"),
                            ("quick","Camera.cam2","かんたんカメラ"),
                            ("track","Ease.tra2","ベジェ速度"),
                            ("target","Layout3D.anm2","追従目標点")):
        body=bundle("@Aul2Box_"+path)[name]
        init="" if var=="track" else v._parse_header_bindings(body,0)[0]
        yield f'local {var}={{assert(loadstring([====[{init}]====])),assert(loadstring([====[{body}]====],"{var}"))}}'
    yield r"""
local B=require("aul2box")
local L=require("aul2_lib.shot_link")
local g={}
local function run(f,h,opt)
    local t=setmetatable({obj=h,global=g},{__index=_G})
    setfenv(f[1],t)()
    for k,v in pairs(opt) do t[k]=v end
    return setfenv(f[2],t)()
end
local n=0
local function near(x,y) assert(math.abs(x-y)<1e-5,x.." vs "..y);n=n+1 end
for _,frame in ipairs({39,18,42,49,32,1,58,7,1,18}) do
    local o=__aul2_make_obj(frame,61,frame/60,61/60,false)
    o.frame,o.originframe,o.frame_s,o.totalframe=frame,frame,0,61
    o.scene_id=0
    local phase=frame/60
    local camera={x=0,y=0,z=-1024,d=1024,tx=0,ty=0,tz=0,ux=0,uy=-1,uz=0,rz=0}
    o.getoption=function(k)
        if k=="camera_param" then return camera end
        if k=="camera_mode" then return 1 end
    end
    o.getinfo=function(k) if k=="rendering_id" then return 7 end end
    o.setoption=function(k,v) if k=="camera_param" then camera=v end end
    o.w,o.h=1920,1080
    o.x,o.y,o.z,o.ox,o.oy,o.oz,o.zoom,o.rz=-480+frame,0,0,0,0,0,1,15
    run(target,o,{cam_target_slot=1,pub_on=1})
    o.x,o.z,o.zoom,o.rz=960,1024,4,-15
    run(target,o,{cam_target_slot=2,pub_on=1})
    L.publish_curve(o,g,3,{preset=42})
    _G._AUL2_BUS=nil
    local u=phase^2*(3-2*phase)
    local trackObj={getinfo=o.getinfo}
    trackObj.getpoint=function(k,v)
        if k=="param" then return 2,0,0,0,0,0,3 end
        if k=="frame_s" then return 0 end
        if k=="framerate" then return 60 end
        if k=="time" then return phase end
        if k=="num" then return 2 end
        if k=="timecontrol" then return phase end
        if k==0 then return 7 end
        if k==1 then return 17 end
    end
    near(run(track,trackObj,{}),7+10*u)
    near(L.point(o,g,1)[1],-480+frame)
    near(L.point(o,g,2)[1],480)
    near(L.point(o,g,2)[3],2)
    run(quick,o,{qc_timing=6,qc_slot=3,qc_shot=1})
    near(camera.z,-1024*2^(-.82*u))
    local cb
    o.getvalue=function(k) return phase end
    o.module=function() return nil end
    o.draw=function() end
    o.pixelshader=function(name,dst,src,c) cb=c end
    run(cut,o,{family_mode=9,mt_kind=5,mt_fit=1,mt_arc=20,mt_shutter=0,ease_mode=2,ease_slot=3})
    local ax,bx=.25+frame/1920,.75
    local px,py=ax+(bx-ax)*u,.5+4*.2*u*(1-u)*(bx-ax)*1920/1080
    for i=9,13,4 do
        local c,s=cb[i],cb[i+1]
        near(cb[i+2]+c*px-s*py/cb[1],i==9 and ax or bx)
        near(cb[i+3]+s*px*cb[1]+c*py,.5)
        near(c,math.cos(math.rad(30)*(i==9 and u or u-1))*2^(-(i==9 and u or u-1)))
    end
    o.originframe=frame+1
    assert(not L.point(o,g,1))
    o.originframe=frame;o.scene_id=1
    assert(not L.point(o,g,2))
end
return n.." shot-link checks passed"
"""

if __name__=="__main__":
    vm=v.LuaJITVM(v.find_luajit_dll(None))
    try:
        ok,result=vm.run(chr(10).join(program()),"shot_link")
        if not ok: raise RuntimeError(result)
        print(result)
    finally:
        vm.close()

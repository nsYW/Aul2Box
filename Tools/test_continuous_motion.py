"""Run actual camera, interpolation and focal-match scripts without starting AviUtl2."""
import re

import perfopt_cli
from test_entrance import check_visibility
from test_motion_easing import SCRIPT, bundle, v


def program(panel):
    yield v._build_mock_host_lua(SCRIPT)
    lib = (SCRIPT / "aul2box.lua").read_text(encoding="utf-8")
    yield f"package.preload.aul2box=assert(loadstring([====[{lib}]====]))"
    for var, body in (("track", bundle("@Aul2Box_Ease.tra2")["連続ベジェ"]),
                      ("rail", bundle("@Aul2Box_Camera.cam2")["空間曲線カメラ"]),
                      ("cut", panel)):
        setup = "" if var == "track" else v._parse_header_bindings(body, 0)[0]
        yield f'local {var}={{assert(loadstring([====[{setup}]====])),assert(loadstring([====[{body}]====],"{var}"))}}'
    yield r"""
local function run(f,host,opts)
    local env=setmetatable({obj=host},{__index=_G})
    setfenv(f[1],env)()
    for k,x in pairs(opts or {}) do env[k]=x end
    return setfenv(f[2],env)()
end
local checks=0
local function near(a,b,tol)
    assert(math.abs(a-b)<(tol or 1e-6),tostring(a)..' vs '..tostring(b))
    checks=checks+1
end
local times={0,.15,.61,1.5,2}
local values={0,5,40,46,114}
local function segment(t)
    local i=1
    while i<#times-1 and times[i+1]<=t do i=i+1 end
    return i,(t-times[i])/(times[i+1]-times[i])
end
local function curve(t,a,m)
    local i,u=segment(t)
    return run(track,{getpoint=function(k,j)
        if k=='num' then return #times end
        if k=='param' then return m or 4,0,0 end
        if k=='time' then return times[j+1] end
        if k=='timecontrol' then return i-1+u end
        return a[k+1]
    end})
end
local function camera(t,lead,mode,clock)
    local function source(k,s)
        local i,u=segment(s)
        if k=='z' then return -1120 end
        if k=='x' or k=='目標X' then return values[i]+(values[i+1]-values[i])*u end
        return 0
    end
    local state={x=source('x',t)+17,y=0,z=-1120,tx=source('目標X',t),ty=0,tz=0,d=1024,rz=0,ux=0,uy=-1,uz=0}
    local host={time=t,totaltime=2,framerate=60,frame=60*t}
    host.getoption=function(k) if k=='camera_param' then return state elseif k=='section_num' then return 4 end end
    host.getvalue=function(k,v,f)
        if k=='time' then return times[f==-1 and 5 or f+1] end
        if k=='カメラ制御' then return source(v,f) end
        return source(k,v)
    end
    host.setoption=function(k,c) state=c end
    run(rail,host,{sc_path_mode=mode or 4,sc_look=lead,sc_clock=clock or 0})
    return state
end
-- Scrambled time order catches dependence on cached previous-frame state.
local angles={350,10,-5,15,-170}
for j=0,400 do
    local t=(j*83%401)/200
    local c=camera(t,200)
    local i,u=segment(t)
    near(c.x-17,curve(t,values))
    near(c.tx,curve(math.min(t+.2,2),values))
    near(curve(t,angles,5),curve(t,{350,370,355,375,550}))
    assert(c.x-17>=values[i]-1e-7 and c.x-17<=values[i+1]+1e-7)
    near(curve(t,{4,4,4,4,4}),4)
end
near(curve(.15,{0,180,0,-180,0},5),180)
near(curve(1.5,{0,180,0,-180,0},5),-180)
near(curve(2,{0,360,720,1080,1440},4),1440)
near(curve(2,{0,360,720,1080,1440},5),0)
near(camera(.55,200,0).tx,40+6*(.75-.61)/(.89))
for clock=1,2 do
    near(camera(.55,200,4,clock).tx,camera(.75,0,4,clock).tx)
end
for _,t in ipairs({.15,.61,1.5}) do
    local h=.0001
    local function f(dt) return curve(t+dt*h,values) end
    -- One-sided third-order derivatives at nonuniform joins.
    local function accel(s) return (2*f(0)-5*f(s)+4*f(2*s)-f(3*s))/(h*h) end
    near(accel(1),0,.05)
    near(accel(-1),0,.05)
    near((f(1)-f(0))/h,(f(0)-f(-1))/h,1e-3)
end
local function match(t,kind,shutter,roll,aspect)
    local o=__aul2_make_obj(19,24,19/30,.8,false)
    o.totalframe,o.w,o.h=24,aspect*1080,1080
    o.getvalue=function(k) assert(k=='scenechange'); return t end
    local cb,loaded,draws=nil,nil,0
    o.module=function() return nil end
    o.load=function(x) loaded=x end
    o.draw=function() draws=draws+1 end
    o.pixelshader=function(name,target,src,c,blend,edge)
        assert(name:match('^[^@]+')=='scn_match_focus' and target=='object' and #src==2)
        assert(src[1]=='object' and src[2]=='framebuffer' and blend=='copy' and edge=='clamp')
        cb=c
    end
    run(cut,o,{family_mode=9,mt_kind=kind,mt_ax=36,mt_ay=42,mt_bx=61,mt_by=68,
               mt_roll=roll,mt_zoom=2,mt_shutter=shutter,ease_mode=4,ease_pick=43})
    assert(draws==1)
    if t==0 or t==1 then
        assert(not cb and loaded==(t==1 and 'framebuffer' or nil))
        return
    end
    assert(#cb==56)
    near(cb[1],aspect)
    near(cb[2],shutter==0 and 1 or 6)
    local ax=kind==4 and .36 or .25+.5*(kind%2)
    local ay=kind==4 and .42 or (kind<2 and .25 or .75)
    for i=1,cb[2] do
        local dt=((i-.5)/cb[2]-.5)*shutter/360/23
        local p=t+dt
        p=p^3*(10+p*(6*p-15))
        local x,y=ax+(.61-ax)*p,ay+(.68-ay)*p
        local function point(j,u,v)
            local c,s=cb[j],cb[j+1]
            near(cb[j+2]+c*x-s*y/aspect,u)
            near(cb[j+3]+s*x*aspect+c*y,v)
        end
        point(9+(i-1)*8,ax,ay)
        point(13+(i-1)*8,.61,.68)
        assert(cb[i+2]>=0 and cb[i+2]<=1)
        if kind<4 and t==.5 then near(cb[i+2],0) end
    end
end
for kind=0,4 do
    for _,aspect in ipairs({16/9,9/16}) do
        for _,t in ipairs({0,.14,.5,.9,1}) do
            match(t,kind,180,57,aspect)
            match(t,kind,0,-120,aspect)
        end
    end
end
return checks.." motion checks passed"
"""


def main():
    panel = bundle("@Aul2Box_Transition.scn2")["複合トランジション"]
    visible = check_visibility(panel[panel.index("--group@grp_page5:"):])
    assert "mt_ax" in visible(family_mode=9, mt_kind=4)
    assert "mt_ax" not in visible(family_mode=9, mt_kind=3)
    for i in range(9):
        assert not any(k.startswith("mt_") for k in visible(family_mode=i))
    vm = v.LuaJITVM(v.find_luajit_dll(None))
    try:
        ok, report = vm.run("\n".join(program(panel)), "continuous_motion")
        if not ok:
            raise RuntimeError(report)
        print(report)
    finally:
        vm.close()
    fxc = perfopt_cli.find_fxc()
    if fxc:
        name = "scn_match_focus"
        shader = re.search(r"--\[\[pixelshader@" + name + r":(.*?)\]\]", panel, re.S)[1]
        result = perfopt_cli.compile_hlsl_fxc(fxc, ("@Aul2Box_Transition.scn2", 1, "pixelshader", name, shader))
        if not result.compiled:
            raise RuntimeError(result.error_msg)
        print(name, "compiled with FXC")


if __name__ == "__main__":
    main()

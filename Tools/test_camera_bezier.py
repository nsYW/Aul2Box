"""Check camera and track scripts with the same LuaJIT harness as test_motion_easing."""
from test_motion_easing import SCRIPT, bundle, v


def program():
    yield v._build_mock_host_lua(SCRIPT)
    lib = (SCRIPT / "aul2box.lua").read_text("utf-8")
    yield f'package.preload.aul2box=assert(loadstring([====[{lib}]====]))'
    yield "local B=require('aul2box')"
    cam = bundle("@Aul2Box_Camera.cam2")
    track = bundle("@Aul2Box_Ease.tra2")
    for var, body in (("quick", cam["かんたんカメラ"]), ("rail", cam["空間曲線カメラ"]),
                      ("spiral", cam["螺旋カメラ"]), ("multi", track["連続ベジェ"])):
        setup = v._parse_header_bindings(body, 0)[0] if var != "multi" else ""
        yield f'local {var}={{assert(loadstring([====[{setup}]====])),assert(loadstring([====[{body}]====],"{var}"))}}'
    yield r"""
local function run(f,o,params)
    local env=setmetatable({obj=o},{__index=_G})
    setfenv(f[1],env)()
    for k,v in pairs(params or {}) do env[k]=v end
    return setfenv(f[2],env)()
end
local n=0
local function near(a,b,tol)
    assert(math.abs(a-b)<(tol or 1e-6), tostring(a).." vs "..tostring(b))
    n=n+1
end
local function camera(frame,opts)
    local c={x=100,y=54,z=-925,tx=100,ty=54,tz=75,ux=0,uy=-1,uz=0,d=902,rz=7}
    local o={frame=frame,totalframe=121,time=frame/60,totaltime=121/60,framerate=60}
    o.getoption=function(k) assert(k=="camera_param");return c end
    o.setoption=function(k,v) assert(k=="camera_param"); c=v end
    run(quick,o,opts)
    return c
end
for i=1,8 do
    local c=camera(0,{qc_shot=i})
    near(c.x,100);near(c.y,54);near(c.z,-925);near(c.d,902)
    for j=1,5 do
        for f=0,120,5 do
            local c=camera(f,{qc_shot=i,qc_timing=j})
            local r=camera(120-f,{qc_shot=i,qc_timing=j,qc_reverse=1})
            local m=camera(0,{qc_shot=i,qc_timing=j,qc_manual=1,qc_progress=100*f/120})
            for k,v in pairs(c) do near(v,r[k]);near(v,m[k]) end
            local x,y,z=c.x-c.tx,c.y-c.ty,c.z-c.tz
            near(x*c.ux+y*c.uy+z*c.uz,0)
            near(c.ux^2+c.uy^2+c.uz^2,1)
            if i==7 then near(c.d/math.sqrt(x*x+y*y+z*z),.902) end
        end
    end
end
near(camera(120,{qc_shot=4}).x,100)
near(camera(120,{qc_shot=4}).z,-925)
near(camera(60,{qc_shot=3,qc_mirror=1}).x+camera(60,{qc_shot=3}).x,200)
local points={0,.12,.64,1.73,2}
local data={x={0,20,210,650,690},y={0,92,114,50,3},z={-1100,-1130,-1150,-1060,-920},
            ['目標X']={0,10,23,225,252},['目標Y']={0,0,0,0,0},['目標Z']={0,0,0,0,0}}
local function val(k,t)
    local a=data[k]
    local i=1
    while i<4 and t>=points[i+1] do i=i+1 end
    return a[i]+(a[i+1]-a[i])*(t-points[i])/(points[i+1]-points[i])
end
local function move(t,mode)
    local o={frame=t*60,time=t,totaltime=2,framerate=60}
    local cam={x=val('x',t),y=val('y',t),z=val('z',t),tx=val('目標X',t),ty=0,tz=0,ux=0,uy=-1,uz=0,d=1024,rz=0}
    o.getoption=function(k) if k=='camera_param' then return cam elseif k=='section_num' then return 4 end end
    o.getvalue=function(k,v,f)
        if k=='time' then return points[f==-1 and 5 or f+1] end
        if k=='カメラ制御' then return val(v,f) end
        return val(k,v)
    end
    o.setoption=function(k,v) cam=v end
    run(rail,o,{sc_clock=mode})
    return cam
end
local summary={}
for clock=0,2 do
    local prev=move(0,clock);near(prev.x,0)
    local lo,hi,first=1e8,0,nil
    for j=1,120 do
        local c=move(j/60,clock)
        local d=math.sqrt((c.x-prev.x)^2+(c.y-prev.y)^2+(c.z-prev.z)^2)
        lo,hi=math.min(d,lo),math.max(d,hi)
        first=first or d
        prev=c
    end
    near(prev.x,690);near(prev.tx,252)
    if clock==0 then for i,t in ipairs(points) do near(move(t,0).x,data.x[i]) end end
    if clock==1 then assert(hi/lo<1.035,hi/lo) end
    if clock==2 then assert(first<.05,first) end
    summary[#summary+1]=string.format("%.5f..%.5f",lo,hi)
end
local function bez(time,values,t,mode,ends,skip)
    local count=#values
    local idx=0
    while idx<count-2 and time[idx+2]<=t do idx=idx+1 end
    idx=idx+(t-time[idx+1])/(time[idx+2]-time[idx+1])
    local function get(k,i)
        if k=='num' then return count end
        if k=='time' then if i~=nil then return time[i+1] end return t end
        if k=='timecontrol' then if i=='index' then return idx else return t end end
        if k=='index' then return 0 end
        if k=='param' then return mode,ends,skip end
        return values[k+1]
    end
    return run(multi,{getpoint=get})
end
for i=0,100 do
    local u=i/100
    local t=3*u*(1-u)^2*.13+3*u*u*(1-u)*.69+u^3
    near(bez({0,.13,.69,1,2,3,4},{0,100,-120,0,-15,-15,0},t,2),3*u*(1-u)^2*100-360*u*u*(1-u))
    near(bez({0,1,2,3,4},{10,40,10,40,10},2+2*u,3),10+60*u*(1-u))
    near(bez({0,1,2},{0,30,0},2*u,2),60*u*(1-u))
    near(bez({0,1,2,3,4},{0,0,0,50,93},3+u,2),50+43*u)
    near(bez({0,1,2,3},{0,20,20,0},1+u,0),20)
    local v=bez({0,1,1.07,3},{0,10,60,70},1+.07*u,0)
    assert(v>=10-1e-5 and v<=60+1e-5)
end
local f=function(t,m)return bez({0,.15,.86,1.22,4},{-10,10,23,24,41},t,m) end
for _,t in ipairs({.15,.86,1.22}) do
    local dt=.0000001
    near((f(t+dt,0)-f(t,0))/dt,(f(t,0)-f(t-dt,0))/dt,.002)
    near((f(t+dt,1)-f(t,1))/dt,0,.001)
end

-- P1 Fix 5: @螺旋カメラ Mode 4 queries layer<N>.time before applying tr_at offset
do
    local c = {x=0,y=0,z=-1000,tx=0,ty=0,tz=0,ux=0,uy=-1,uz=0,d=1000,rz=0}
    local sampled_at = nil
    local o = {frame=120,time=2.0,totaltime=4.0,framerate=60,layer=1,scene_id=0,frame_s=0}
    o.getoption = function(k) if k=="camera_param" then return c end end
    o.setoption = function(k,v) c=v end
    o.getvalue = function(k, t)
        if k == "layer3.time" then return 0.5 end
        if k == "layer3.x" then sampled_at = t; return t * 100.0 end
        if k == "layer3.y" or k == "layer3.z" then return 0 end
        return 0
    end
    run(spiral, o, {cam_mode=4, tr_link=1, tr_layer=3, tr_at=100, tr_pos=100, tr_point=100})
    near(sampled_at, 0.6, 1e-6)
    near(c.x, 60.0, 1e-5)
    near(c.tx, 60.0, 1e-5)
end

-- P1 Fix 12: @螺旋カメラ spring same-frame re-integration & scene/ref isolation
do
    _G._AU2_CAM_ORB = nil
    local function run_orb(fr, scene, is_ref, yaw)
        local c = {x=0,y=0,z=-1000,tx=0,ty=0,tz=0,ux=0,uy=-1,uz=0,d=1000,rz=0}
        local o = {frame=fr,time=fr/60,totaltime=4.0,framerate=60,layer=2,effect_id=1,scene_id=scene,frame_s=0}
        o.getinfo = function(k) if k=="reference_frame" then return is_ref end end
        o.getoption = function(k) if k=="camera_param" then return c end end
        o.setoption = function(k,v) c=v end
        run(spiral, o, {cam_mode=1, orb_yaw=yaw, orb_speed=0, orb_pitch=0, orb_dist=100, orb_spring_hz=4.0, orb_zeta=0.85})
        return c
    end
    run_orb(0, 0, false, 0)
    local c1a = run_orb(1, 0, false, 90)
    -- Re-evaluating the same frame with edited parameter re-integrates from prev_state
    local c1b = run_orb(1, 0, false, 180)
    assert(math.abs(c1b.x - c1a.x) > 1.0, "same-frame re-eval must respond to parameter edit")
    -- Reference-frame and Scene 1 must not clobber Scene 0 state
    local c_ref = run_orb(1, 0, true, -90)
    local c_sc1 = run_orb(1, 1, false, -90)
    local c1c = run_orb(1, 0, false, 180)
    near(c1c.x, c1b.x, 1e-6)
    assert(c_ref.x < 0 and c_sc1.x < 0)
end
return string.format("%d checks. Camera distance/frame: %s",n,table.concat(summary,", "))
"""


if __name__ == "__main__":
    vm = v.LuaJITVM(v.find_luajit_dll(None))
    try:
        ok, report = vm.run("\n".join(program()))
        if not ok:
            raise RuntimeError(report)
        print(report)
    finally:
        vm.close()


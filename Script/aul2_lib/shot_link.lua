-- Exchange just the current render's numbers between camera, object and scene scripts.
local M={}
local function key(o,slot,kind)
    local info=o.getinfo
    local scene=o.scene_id or 0
    local ref=info and info("reference_frame")==true and 1 or 0
    local k=table.concat({"Aul2Box_cut",kind,scene,ref,slot},"_")
    local frame=o.originframe
    if frame==nil and o.frame==nil and o.getpoint then
        local start,fps,sec=o.getpoint("frame_s"),o.getpoint("framerate"),o.getpoint("time")
        if type(start)=="number" and type(fps)=="number" and type(sec)=="number" then
            frame=start+math.floor(sec*fps+.5)
        end
    end
    frame=math.floor(frame or ((o.frame_s or 0)+(o.frame or 0)))
    return k,tostring(frame)..":"..tostring(info and info("rendering_id") or 0).."|"
end
local function read(o,g,slot,kind)
    if not g then return end
    local k,stamp=key(o,slot,kind)
    local str=g[k]
    if type(str)~="string" or #str>24576 or str:sub(1,#stamp)~=stamp then return end
    local a={}
    for s in str:sub(#stamp+1):gmatch("[^,]+") do
        local x=tonumber(s)
        if not x or not (math.abs(x)<1e8) then return end
        a[#a+1]=x
    end
    return a
end
function M.publish_curve(o,g,slot,r)
    if not g then return end
    local k,stamp=key(o,slot,"curve")
    if r.preset then g[k]=stamp..r.preset
    elseif r.x1 then g[k]=stamp..table.concat({r.x1,r.y1,r.x2,r.y2},",")
    elseif r.lut and r.n and r.n>=4 and r.n<=1024 then
        g[k]=stamp..table.concat(r.lut,",",0,r.n)
    else g[k]="" end
end
function M.clock(B,o,g,slot)
    local a=read(o,g,slot,"curve")
    return function(t)
        if t<=0 then return 0 elseif t>=1 then return 1 end
        if a and #a==1 then return B.motion_ease(o,t,1,a[1]) end
        if a and #a==4 then return B.cubic_bezier_ease(t,a[1],a[2],a[3],a[4]) end
        if a and #a>=5 then
            local p=t*(#a-1)
            local i=math.min(#a-2,math.floor(p))
            return a[1+i]+(a[2+i]-a[1+i])*(p-i)
        end
        return B.motion_slot(t,slot,o)
    end
end
function M.publish_point(o,g,slot,rec)
    local x,y,scale,roll=rec.x,rec.y,o.zoom or 1,rec.rz or 0
    local ok,mode=pcall(o.getoption,"camera_mode")
    if ok and type(mode)=="number" and mode>0 then
        local loaded,sdk=pcall(require,"aul2_sdk")
        local cam=loaded and sdk.scene.camera(o)
        if cam then
            local depth
            x,y,depth=sdk.scene.project(o,x,y,rec.z,cam)
            if not depth then
                if g then local k=key(o,slot,"point"); g[k]="" end
                return
            end
            scale=scale*cam.d/(256*depth)
            roll=roll+(cam.rz or 0)
        end
    end
    rec.screen={x,y,scale,roll}
    if g then
        local k,stamp=key(o,slot,"point")
        g[k]=stamp..table.concat(rec.screen,",")
    end
end
function M.point(o,g,slot)
    local point=read(o,g,slot,"point")
    if point and #point==4 then return point end
    local scope=_G._AUL2_BUS
    local by=scope and scope.cam_targets_by_scene
    local info=o.getinfo
    local scene=o.scene_id or 0
    if info and info("reference_frame")==true then scene="ref_"..scene end
    local group=by and by[scene]
    local t=group and group[slot]
    if t and t.frame_abs==math.floor(o.originframe or ((o.frame_s or 0)+(o.frame or 0)))
       and (t.batch or 0)==(info and info("rendering_id") or 0) then return t.screen end
end
-- Five samples in the current object's local pixel units. Pure track reads
-- let a seek and sequential playback use exactly the same shutter interval.
function M.exposure(o,poses,angle,gain,limit,rotate,scale,backward)
    if type(o.getvalue)~="function" or gain<=0 then return end
    local project=poses and require("aul2_sdk").scene.project
    local now=o.time or 0
    local last=math.max(now,o.totaltime or now)
    local duration=angle/(360*math.max(o.framerate or 60,1))
    local function read(key,t,default)
        local ok,v=pcall(o.getvalue,key,t)
        if ok and type(v)=="number" and math.abs(v)<1e8 then return v end
        return default
    end
    local function pose(i)
        local c=poses and poses[i]
        local t=math.min(last,math.max(0,now+(c and c.dt or (i-(backward and 5 or 3))*duration*.25)))
        local x=read("x",t,o.x or 0)+(o.ox or 0)
        local y=read("y",t,o.y or 0)+(o.oy or 0)
        local z=read("z",t,o.z or 0)+(o.oz or 0)
        local r=read("rz",t,o.rz or 0)
        local s=read("zoom",t,100*(o.zoom or 1))*.01
        if c then
            local depth
            x,y,depth=project(o,x,y,z,c)
            if not depth or depth<=1e-5 then return end
            s=s*c.d/(256*depth)
            r=r+c.rz
        end
        if s<1e-5 then return end
        return {x,y,r,s}
    end
    local mid=pose(not poses and backward and 5 or 3)
    if not mid then return end
    local a=-math.rad(mid[3])
    local co,si=math.cos(a)/mid[4],math.sin(a)/mid[4]
    local result={}
    local peak,turn,zoom=0,0,0
    for i=1,5 do
        local v=pose(i)
        if not v then return end
        local dx,dy=(v[1]-mid[1])*gain,(v[2]-mid[2])*gain
        local x,y=dx*co-dy*si,dx*si+dy*co
        local dist=math.sqrt(x*x+y*y)
        if dist>limit then x,y=x*limit/dist,y*limit/dist;dist=limit end
        local delta=math.rad((v[3]-mid[3]+180)%360-180)*gain
        local r=rotate and math.max(-.9,math.min(.9,delta)) or 0
        local k=scale and math.max(-.325,math.min(.325,(v[4]/mid[4]-1)*gain)) or 0
        result[i]={x,y,r,k}
        peak,turn,zoom=math.max(peak,dist),math.max(turn,math.abs(r)),math.max(zoom,math.abs(k))
    end
    return result,peak,turn,zoom
end
return M

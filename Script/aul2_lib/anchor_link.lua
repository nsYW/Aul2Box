-- Projected parents reuse ShotLink's scene, pass, reference and frame checks.
-- Never cache a parent here. Re-evaluating the same frame can edit the anchor.
local M={}
local DEG2RAD=math.pi/180
local RAD2DEG=180/math.pi
local function load(o,name)
    return require("aul2_geometry_support").load(o,name)
end
local function has_camera(o)
    if type(o.getoption)~="function" then return false end
    local ok,mode=pcall(o.getoption,"camera_mode")
    return ok and type(mode)=="number" and mode>0
end
local function valid(v)
    return type(v)=="number" and v==v and math.abs(v)<1e8
end
local function num(v,def)
    return valid(v) and v or (def or 0)
end
local function norm3(x,y,z)
    local l=math.sqrt(x*x+y*y+z*z)
    if l>1e-10 then
        local inv=1/l
        return x*inv,y*inv,z*inv,l
    end
end
local function basis_zyx(rx,ry,rz)
    local arx,ary,arz=num(rx,0)*DEG2RAD,num(ry,0)*DEG2RAD,num(rz,0)*DEG2RAD
    local cx,sx=math.cos(arx),math.sin(arx)
    local cy,sy=math.cos(ary),math.sin(ary)
    local cz,sz=math.cos(arz),math.sin(arz)
    -- Columns of R = Rz(rz) * Ry(ry) * Rx(rx)
    local exx,exy,exz=cy*cz, cy*sz, -sy
    local eyx,eyy,eyz=sx*sy*cz-cx*sz, sx*sy*sz+cx*cz, sx*cy
    local ezx,ezy,ezz=cx*sy*cz+sx*sz, cx*sy*sz-sx*cz, cx*cy
    return exx,exy,exz, eyx,eyy,eyz, ezx,ezy,ezz
end
local function quat_from_euler_zyx(rx,ry,rz)
    local hx,hy,hz=num(rx,0)*DEG2RAD*.5,num(ry,0)*DEG2RAD*.5,num(rz,0)*DEG2RAD*.5
    local cx,sx=math.cos(hx),math.sin(hx)
    local cy,sy=math.cos(hy),math.sin(hy)
    local cz,sz=math.cos(hz),math.sin(hz)
    return cx*cy*cz+sx*sy*sz,
           sx*cy*cz-cx*sy*sz,
           cx*sy*cz+sx*cy*sz,
           cx*cy*sz-sx*sy*cz
end
local function quat_norm(w,x,y,z)
    local l=math.sqrt(w*w+x*x+y*y+z*z)
    if l>1e-12 then
        local inv=1/l
        return w*inv,x*inv,y*inv,z*inv
    end
    return 1,0,0,0
end
local function quat_mul(w1,x1,y1,z1,w2,x2,y2,z2)
    return quat_norm(
        w1*w2-x1*x2-y1*y2-z1*z2,
        w1*x2+x1*w2+y1*z2-z1*y2,
        w1*y2-x1*z2+y1*w2+z1*x2,
        w1*z2+x1*y2-y1*x2+z1*w2
    )
end
local function quat_rot(w,x,y,z,vx,vy,vz)
    local tx=2*(y*vz-z*vy)
    local ty=2*(z*vx-x*vz)
    local tz=2*(x*vy-y*vx)
    return vx+w*tx+(y*tz-z*ty),
           vy+w*ty+(z*tx-x*tz),
           vz+w*tz+(x*ty-y*tx)
end
local function quat_to_euler_zyx(w,x,y,z)
    w,x,y,z=quat_norm(w,x,y,z)
    local sinp=2*(w*y-z*x)
    local ry
    if sinp>=1 then ry=math.pi*.5
    elseif sinp<=-1 then ry=-math.pi*.5
    else ry=math.asin(sinp) end
    local rx=math.atan2(2*(w*x+y*z),1-2*(x*x+y*y))
    local rz=math.atan2(2*(w*z+x*y),1-2*(y*y+z*z))
    return rx*RAD2DEG,ry*RAD2DEG,rz*RAD2DEG
end
local function point(o,g,slot)
    if not valid(slot) or slot<1 or slot>16 then return end
    local p=load(o,"aul2_lib.shot_link").point(o,g,math.floor(slot+.5))
    if type(p)=="table" and valid(p[1]) and valid(p[2]) and valid(p[3]) and valid(p[4]) then
        return p
    end
end

-- Screen coordinates are relative to the scene centre. Under Camera Control,
-- intersect the camera ray through the projected parent point with the
-- receiver's true 3D local plane (respecting rx, ry, rz and pivot cx/cy/cz).
function M.local_point(o,g,bus,slot,x,y)
    local p=point(o,g,slot)
    if not p then return x,y end
    local z_scale=num(o.zoom,1)
    local sx_tot=z_scale*num(o.sx,1)
    local sy_tot=z_scale*num(o.sy,1)
    if math.abs(sx_tot)<1e-6 or math.abs(sy_tot)<1e-6 then return x,y end
    if has_camera(o) then
        local sdk=load(o,"aul2_sdk").scene
        local cam=sdk.camera(o)
        if not cam or not valid(cam.d) or cam.d<=0 then return x,y end
        if cam.mode~=0 then
            local fx,fy,fz=norm3(num(cam.tx,0)-num(cam.x,0),num(cam.ty,0)-num(cam.y,0),num(cam.tz,0)-num(cam.z,-1024))
            if not fx then return x,y end
            local ux,uy,uz=num(cam.ux,0),num(cam.uy,-1),num(cam.uz,0)
            local rx,ry,rz=norm3(fy*uz-fz*uy,fz*ux-fx*uz,fx*uy-fy*ux)
            if not rx then rx,ry,rz=1,0,0 end
            local bx,by,bz=fy*rz-fz*ry,fz*rx-fx*rz,fx*ry-fy*rx
            -- Undo camera roll to recover view-plane coordinates (dx, dy)
            local ang=num(cam.rz,0)*DEG2RAD
            local co,si=math.cos(ang),math.sin(ang)
            local dx= p[1]*co+p[2]*si
            local dy=-p[1]*si+p[2]*co
            local inv_d=1/cam.d
            local rdx=rx*(dx*inv_d)+bx*(dy*inv_d)+fx
            local rdy=ry*(dx*inv_d)+by*(dy*inv_d)+fy
            local rdz=rz*(dx*inv_d)+bz*(dy*inv_d)+fz
            -- Receiver 3D basis from rx, ry, rz and plane origin
            local exx,exy,exz,eyx,eyy,eyz,ezx,ezy,ezz=basis_zyx(o.rx,o.ry,o.rz)
            local denom=rdx*ezx+rdy*ezy+rdz*ezz
            if math.abs(denom)<1e-6 then return x,y end
            local cz_off=num(o.cz,0)*num(o.sz,1)*z_scale
            local pox=num(o.x,0)+num(o.ox,0)-cz_off*ezx
            local poy=num(o.y,0)+num(o.oy,0)-cz_off*ezy
            local poz=num(o.z,0)+num(o.oz,0)-cz_off*ezz
            local camx,camy,camz=num(cam.x,0),num(cam.y,0),num(cam.z,-1024)
            local t=((pox-camx)*ezx+(poy-camy)*ezy+(poz-camz)*ezz)/denom
            if not valid(t) or t<=1e-5 then return x,y end
            local wx,wy,wz=camx+t*rdx-pox,camy+t*rdy-poy,camz+t*rdz-poz
            local a=(wx*exx+wy*exy+wz*exz)/sx_tot+num(o.cx,0)
            local b=(wx*eyx+wy*eyy+wz*eyz)/sy_tot+num(o.cy,0)
            if valid(a) and valid(b) then return a,b end
            return x,y
        end
    end
    local a,b=bus.contact_local(o,{x=p[1],y=p[2]})
    if valid(a) and valid(b) then return a,b end
    return x,y
end

-- The child is a 2D overlay. The parent may be a projected 3D target.
function M.child(o,g,slot,x,y)
    if has_camera(o) then return end
    local p=point(o,g,slot)
    if not p then return end
    local a=math.rad(p[4])
    local cs,sn=math.cos(a)*p[3],math.sin(a)*p[3]
    return p[1]+cs*x-sn*y,p[2]+sn*x+cs*y,p[4],p[3]
end

-- Multi-level 3D Null / parent-child TRS scene-graph helpers keyed by
-- (scene_id, reference_frame, slot) with cycle guard & cross-VM global mirror.
local function null3d_stamp(o)
    local scene=0
    local ref=false
    local frame_abs=0
    local batch=0
    if type(o)=="table" then
        scene=math.floor(num(o.scene_id,0)+.5)
        local info=o.getinfo
        if type(info)=="function" then
            local ok1,r1=pcall(info,"reference_frame")
            if ok1 and r1==true then ref=true end
            local ok2,r2=pcall(info,"rendering_id")
            if ok2 and valid(r2) then batch=r2 end
        end
        local fr=math.floor(num(o.frame,0)+.5)
        frame_abs=math.floor(num(o.originframe,num(o.frame_s,0)+fr)+.5)
    end
    local scope=ref and ("ref_"..tostring(scene)) or tostring(scene)
    local pass=string.format("%d:%d:%d:%d|",scene,frame_abs,batch,ref and 1 or 0)
    return scene,ref,frame_abs,batch,scope,pass
end

local function null3d_key(scope,slot)
    return scope.."_"..tostring(slot)
end

local function null3d_matches(rec,scene,ref,frame_abs,batch)
    if type(rec)~="table" then return false end
    if rec.scene_id~=scene then return false end
    if (rec.reference==true)~=ref then return false end
    if rec.frame_abs~=nil and rec.frame_abs~=frame_abs then return false end
    if rec.batch~=nil and rec.batch~=batch then return false end
    return true
end

local function null3d_read_raw(o,slot,g)
    local s=math.floor(num(slot,0)+.5)
    if s<1 or s>32 then return nil end
    local scene,ref,frame_abs,batch,scope,pass=null3d_stamp(o)
    local key=null3d_key(scope,s)
    local bus=_G._AUL2_BUS
    local pool=type(bus)=="table" and bus.nulls3d or nil
    local rec=type(pool)=="table" and pool[key] or nil
    if null3d_matches(rec,scene,ref,frame_abs,batch) then
        return rec
    end
    local gt=(type(g)=="table" and g) or (type(_G.global)=="table" and _G.global) or nil
    if gt then
        local raw=gt["Aul2Box_null3d_"..key]
        if type(raw)=="string" and #raw<=1024 and raw:sub(1,#pass)==pass then
            local a={}
            for tok in raw:sub(#pass+1):gmatch("[^,]+") do
                local v=tonumber(tok)
                if not valid(v) then return nil end
                a[#a+1]=v
            end
            if #a>=17 then
                local qw,qx,qy,qz=quat_norm(a[4],a[5],a[6],a[7])
                local rx,ry,rz=quat_to_euler_zyx(qw,qx,qy,qz)
                return {
                    slot=s,
                    x=a[1],y=a[2],z=a[3],
                    qw=qw,qx=qx,qy=qy,qz=qz,
                    rx=rx,ry=ry,rz=rz,
                    sx=a[8],sy=a[9],sz=a[10],
                    cx=a[11],cy=a[12],cz=a[13],
                    parent_slot=(a[14]>=1) and math.floor(a[14]+.5) or nil,
                    local_x=a[15],local_y=a[16],local_z=a[17],
                    local_qw=a[18] or qw,local_qx=a[19] or qx,local_qy=a[20] or qy,local_qz=a[21] or qz,
                    local_sx=a[22] or a[8],local_sy=a[23] or a[9],local_sz=a[24] or a[10],
                    scene_id=scene,reference=ref,frame_abs=frame_abs,batch=batch,
                }
            end
        end
    end
    return nil
end

local function compose_trs(parent,lx,ly,lz,lqw,lqx,lqy,lqz,lsx,lsy,lsz)
    local dx=(lx-num(parent.cx,0))*num(parent.sx,1)
    local dy=(ly-num(parent.cy,0))*num(parent.sy,1)
    local dz=(lz-num(parent.cz,0))*num(parent.sz,1)
    local rx_d,ry_d,rz_d=quat_rot(parent.qw,parent.qx,parent.qy,parent.qz,dx,dy,dz)
    local wx,wy,wz=parent.x+rx_d,parent.y+ry_d,parent.z+rz_d
    local wqw,wqx,wqy,wqz=quat_mul(parent.qw,parent.qx,parent.qy,parent.qz,lqw,lqx,lqy,lqz)
    local wrx,wry,wrz=quat_to_euler_zyx(wqw,wqx,wqy,wqz)
    return {
        x=wx,y=wy,z=wz,
        qw=wqw,qx=wqx,qy=wqy,qz=wqz,
        rx=wrx,ry=wry,rz=wrz,
        sx=num(parent.sx,1)*lsx,
        sy=num(parent.sy,1)*lsy,
        sz=num(parent.sz,1)*lsz,
    }
end

function M.resolve_3d(o,slot,opts)
    local s=math.floor(num(slot,0)+.5)
    if s<1 or s>32 then return nil end
    local g=type(opts)=="table" and opts.global or nil
    local chain={}
    local visited={}
    local cur=s
    local cycled=false
    for _=1,32 do
        if visited[cur] then cycled=true; break end
        visited[cur]=true
        local rec=null3d_read_raw(o,cur,g)
        if not rec then break end
        chain[#chain+1]=rec
        local ps=rec.parent_slot
        if not valid(ps) or ps<1 or ps>32 then break end
        cur=math.floor(ps+.5)
    end
    if #chain==0 then return nil end
    local root=chain[#chain]
    local acc={
        x=num(root.local_x~=nil and root.local_x or root.x,0),
        y=num(root.local_y~=nil and root.local_y or root.y,0),
        z=num(root.local_z~=nil and root.local_z or root.z,0),
        qw=num(root.local_qw~=nil and root.local_qw or root.qw,1),
        qx=num(root.local_qx~=nil and root.local_qx or root.qx,0),
        qy=num(root.local_qy~=nil and root.local_qy or root.qy,0),
        qz=num(root.local_qz~=nil and root.local_qz or root.qz,0),
        sx=num(root.local_sx~=nil and root.local_sx or root.sx,1),
        sy=num(root.local_sy~=nil and root.local_sy or root.sy,1),
        sz=num(root.local_sz~=nil and root.local_sz or root.sz,1),
        cx=num(root.cx,0),cy=num(root.cy,0),cz=num(root.cz,0),
    }
    acc.qw,acc.qx,acc.qy,acc.qz=quat_norm(acc.qw,acc.qx,acc.qy,acc.qz)
    acc.rx,acc.ry,acc.rz=quat_to_euler_zyx(acc.qw,acc.qx,acc.qy,acc.qz)
    for i=#chain-1,1,-1 do
        local node=chain[i]
        local lx=num(node.local_x~=nil and node.local_x or node.x,0)
        local ly=num(node.local_y~=nil and node.local_y or node.y,0)
        local lz=num(node.local_z~=nil and node.local_z or node.z,0)
        local lqw,lqx,lqy,lqz=quat_norm(
            num(node.local_qw~=nil and node.local_qw or node.qw,1),
            num(node.local_qx~=nil and node.local_qx or node.qx,0),
            num(node.local_qy~=nil and node.local_qy or node.qy,0),
            num(node.local_qz~=nil and node.local_qz or node.qz,0)
        )
        local lsx=num(node.local_sx~=nil and node.local_sx or node.sx,1)
        local lsy=num(node.local_sy~=nil and node.local_sy or node.sy,1)
        local lsz=num(node.local_sz~=nil and node.local_sz or node.sz,1)
        acc=compose_trs(acc,lx,ly,lz,lqw,lqx,lqy,lqz,lsx,lsy,lsz)
        acc.cx,acc.cy,acc.cz=num(node.cx,0),num(node.cy,0),num(node.cz,0)
    end
    acc.slot=s
    acc.depth=#chain
    acc.cycled=cycled
    return acc
end

function M.publish_3d(o,slot,opts)
    local s=math.floor(num(slot,0)+.5)
    if s<1 or s>32 then return nil end
    opts=type(opts)=="table" and opts or {}
    local scene,ref,frame_abs,batch,scope,pass=null3d_stamp(o)
    local z_scale=num(o and o.zoom,1)
    local lx=num(opts.x,num(o and o.x,0)+num(o and o.ox,0))
    local ly=num(opts.y,num(o and o.y,0)+num(o and o.oy,0))
    local lz=num(opts.z,num(o and o.z,0)+num(o and o.oz,0))
    local lrx=num(opts.rx,num(o and o.rx,0))
    local lry=num(opts.ry,num(o and o.ry,0))
    local lrz=num(opts.rz,num(o and o.rz,0))
    local lqw,lqx,lqy,lqz
    if valid(opts.qw) and valid(opts.qx) and valid(opts.qy) and valid(opts.qz) then
        lqw,lqx,lqy,lqz=quat_norm(opts.qw,opts.qx,opts.qy,opts.qz)
        lrx,lry,lrz=quat_to_euler_zyx(lqw,lqx,lqy,lqz)
    else
        lqw,lqx,lqy,lqz=quat_from_euler_zyx(lrx,lry,lrz)
    end
    local lsx=num(opts.sx,num(o and o.sx,1)*z_scale)
    local lsy=num(opts.sy,num(o and o.sy,1)*z_scale)
    local lsz=num(opts.sz,num(o and o.sz,1)*z_scale)
    local cx=num(opts.cx,num(o and o.cx,0))
    local cy=num(opts.cy,num(o and o.cy,0))
    local cz=num(opts.cz,num(o and o.cz,0))
    local ps=opts.parent_slot and math.floor(num(opts.parent_slot,0)+.5) or nil
    if ps and (ps<1 or ps>32 or ps==s) then ps=nil end

    local wx,wy,wz,wqw,wqx,wqy,wqz,wrx,wry,wrz,wsx,wsy,wsz=lx,ly,lz,lqw,lqx,lqy,lqz,lrx,lry,lrz,lsx,lsy,lsz
    if ps then
        local parent=M.resolve_3d(o,ps,{global=opts.global})
        if parent then
            local comp=compose_trs(parent,lx,ly,lz,lqw,lqx,lqy,lqz,lsx,lsy,lsz)
            wx,wy,wz=comp.x,comp.y,comp.z
            wqw,wqx,wqy,wqz=comp.qw,comp.qx,comp.qy,comp.qz
            wrx,wry,wrz=comp.rx,comp.ry,comp.rz
            wsx,wsy,wsz=comp.sx,comp.sy,comp.sz
        end
    end

    local entry={
        slot=s,parent_slot=ps,
        x=wx,y=wy,z=wz,
        qw=wqw,qx=wqx,qy=wqy,qz=wqz,
        rx=wrx,ry=wry,rz=wrz,
        sx=wsx,sy=wsy,sz=wsz,
        cx=cx,cy=cy,cz=cz,
        local_x=lx,local_y=ly,local_z=lz,
        local_qw=lqw,local_qx=lqx,local_qy=lqy,local_qz=lqz,
        local_rx=lrx,local_ry=lry,local_rz=lrz,
        local_sx=lsx,local_sy=lsy,local_sz=lsz,
        scene_id=scene,reference=ref,frame_abs=frame_abs,batch=batch,
    }
    _G._AUL2_BUS=_G._AUL2_BUS or {}
    _G._AUL2_BUS.nulls3d=_G._AUL2_BUS.nulls3d or {}
    local key=null3d_key(scope,s)
    _G._AUL2_BUS.nulls3d[key]=entry

    local gt=(type(opts.global)=="table" and opts.global) or (type(_G.global)=="table" and _G.global) or nil
    if gt then
        gt["Aul2Box_null3d_"..key]=pass..table.concat({
            wx,wy,wz,wqw,wqx,wqy,wqz,wsx,wsy,wsz,cx,cy,cz,ps or 0,
            lx,ly,lz,lqw,lqx,lqy,lqz,lsx,lsy,lsz
        },",")
    end
    return entry
end

function M.child_3d(o,slot,opts)
    opts=type(opts)=="table" and opts or {}
    local parent=M.resolve_3d(o,slot,opts)
    if not parent then return nil end
    local z_scale=num(o and o.zoom,1)
    local lx=num(opts.x,num(o and o.x,0)+num(o and o.ox,0))
    local ly=num(opts.y,num(o and o.y,0)+num(o and o.oy,0))
    local lz=num(opts.z,num(o and o.z,0)+num(o and o.oz,0))
    local lrx=num(opts.rx,num(o and o.rx,0))
    local lry=num(opts.ry,num(o and o.ry,0))
    local lrz=num(opts.rz,num(o and o.rz,0))
    local lqw,lqx,lqy,lqz=quat_from_euler_zyx(lrx,lry,lrz)
    local lsx=num(opts.sx,num(o and o.sx,1)*z_scale)
    local lsy=num(opts.sy,num(o and o.sy,1)*z_scale)
    local lsz=num(opts.sz,num(o and o.sz,1)*z_scale)
    local p_eff={
        x=parent.x,y=parent.y,z=parent.z,
        qw=opts.inherit_rot==false and 1 or parent.qw,
        qx=opts.inherit_rot==false and 0 or parent.qx,
        qy=opts.inherit_rot==false and 0 or parent.qy,
        qz=opts.inherit_rot==false and 0 or parent.qz,
        sx=opts.inherit_scale==false and 1 or parent.sx,
        sy=opts.inherit_scale==false and 1 or parent.sy,
        sz=opts.inherit_scale==false and 1 or parent.sz,
        cx=parent.cx,cy=parent.cy,cz=parent.cz,
    }
    local comp=compose_trs(p_eff,lx,ly,lz,lqw,lqx,lqy,lqz,lsx,lsy,lsz)
    local w=math.max(0,math.min(1,num(opts.weight,1)))
    if w<1-1e-6 then
        comp.x=lx+(comp.x-lx)*w
        comp.y=ly+(comp.y-ly)*w
        comp.z=lz+(comp.z-lz)*w
        comp.rx=lrx+(comp.rx-lrx)*w
        comp.ry=lry+(comp.ry-lry)*w
        comp.rz=lrz+(comp.rz-lrz)*w
        comp.qw,comp.qx,comp.qy,comp.qz=quat_from_euler_zyx(comp.rx,comp.ry,comp.rz)
        comp.sx=lsx+(comp.sx-lsx)*w
        comp.sy=lsy+(comp.sy-lsy)*w
        comp.sz=lsz+(comp.sz-lsz)*w
    end
    if opts.apply and type(o)=="table" then
        o.ox=comp.x-num(o.x,0)
        o.oy=comp.y-num(o.y,0)
        o.oz=comp.z-num(o.z,0)
        if opts.inherit_rot~=false then
            o.rx,o.ry,o.rz=comp.rx,comp.ry,comp.rz
        end
        if opts.inherit_scale~=false then
            local inv_z=(math.abs(z_scale)>1e-6) and (1/z_scale) or 1
            o.sx,o.sy,o.sz=comp.sx*inv_z,comp.sy*inv_z,comp.sz*inv_z
        end
    end
    comp.parent=parent
    return comp
end

-- Read a configured track, never execute an expression or render a source.
-- getvalue(layer, effect, item) selects the source active at this instant.
function M.scalar(o,layer,fx,key,offset)
    if layer<1 or layer>10000 or type(o.getvalue)~="function" then return end
    if type(fx)~="string" or type(key)~="string" then return end
    fx,key=fx:match("^%s*(.-)%s*$"),key:match("^%s*(.-)%s*$")
    if fx=="" or key=="" then return end
    local ok,v
    if offset==0 then
        ok,v=pcall(o.getvalue,layer,fx,key)
    else
        ok,v=pcall(o.getvalue,"layer"..layer..".time")
        if not ok or not valid(v) then return end
        ok,v=pcall(o.getvalue,layer,fx,key,v+offset*.001)
    end
    if ok and valid(v) then return v end
end

function M.channel(o,g,slot,index)
    local p=point(o,g,slot)
    if p then return p[index]*(index==3 and 100 or 1) end
end
return M

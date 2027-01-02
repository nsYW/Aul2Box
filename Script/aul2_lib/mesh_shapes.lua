-- Aul2Box Lazy Submodule: mesh_shapes (3D Mesh/PBR Helpers, Fluid Source, SDF Mesh, Paint Motion & Geometric Shapes)
return function(B, H)
    local raw_type     = _G.type
    local math_abs     = math.abs
    local math_asin    = math.asin
    local math_atan2   = math.atan2
    local math_ceil    = math.ceil
    local math_cos     = math.cos
    local math_exp     = math.exp
    local math_floor   = math.floor
    local math_log     = math.log
    local math_max     = math.max
    local math_min     = math.min
    local math_pi      = math.pi
    local math_sin     = math.sin
    local math_sqrt    = math.sqrt
    local math_tan     = math.tan
    local select       = select
    local pairs        = pairs
    local ipairs       = ipairs
    local pcall        = pcall
    local tonumber     = tonumber
    local tostring     = tostring
    local TWO_PI       = 2.0 * math.pi
    local DEG2RAD      = math.pi / 180.0
    local RAD2DEG      = 180.0 / math.pi
    local jit          = H.jit
    local ffi          = H.ffi
    local tnew         = H.tnew
    local HAS_JIT      = H.HAS_JIT
    local HAS_FFI      = H.HAS_FFI
    local HAS_BIT      = H.HAS_BIT
    local clamp        = H.clamp
    local saturate     = H.saturate
    local is_finite    = H.is_finite
    local safe_num     = H.safe_num
    local band         = H.band
    local bor          = H.bor
    local bxor         = H.bxor
    local lshift       = H.lshift
    local rshift       = H.rshift
    local tobit        = H.tobit
    local shift        = H.shift
    local bxor32       = H.bxor32
    local rshift32     = H.rshift32
    local umul32       = H.umul32
    local motion_batch = H.motion_batch
    local safe_clamp   = H.safe_clamp


-- Signed distance in camera space. Project the normal into local coordinates once per object.
function B.focus_plane(o,lock,offset,near_start,near_fade,far_start,far_fade)
    local function num(v,d) return type(v)=="number" and v>=-1e7 and v<=1e7 and v or d end
    local c={}
    if type(o.getoption)=="function" then
        local ok,cam=pcall(o.getoption,"camera_param")
        if ok and type(cam)=="table" then c=cam end
    end
    local x,y,z=num(c.x,0),num(c.y,0),num(c.z,-1024)
    local nx,ny,nz=num(c.tx,0)-x,num(c.ty,0)-y,num(c.tz,0)-z
    local len=math.sqrt(nx*nx+ny*ny+nz*nz)
    if len>1e-6 then nx,ny,nz=nx/len,ny/len,nz/len else nx,ny,nz,len=0,0,1,1024 end
    local d=(num(o.x,0)+num(o.ox,0)-x)*nx+(num(o.y,0)+num(o.oy,0)-y)*ny+
            (num(o.z,0)+num(o.oz,0)-z)*nz-((lock==true or lock==1) and len or 1024)-num(offset,0)
    local w,rx,ry,rz=B.quat_from_euler_zyx_deg(num(o.rx,0),num(o.ry,0),num(o.rz,0))
    nx,ny,nz=B.quat_rotate(w,-rx,-ry,-rz,nx,ny,nz)
    nx,ny,nz=nx*num(o.sx,1),ny*num(o.sy,1),nz*num(o.sz,1)
    d=d-nx*num(o.cx,0)-ny*num(o.cy,0)-nz*num(o.cz,0)
    local nstart,nfade=num(near_start,100),math.max(.1,num(near_fade,300))
    local fstart,ffade=num(far_start,100),math.max(.1,num(far_fade,300))
    return function(px,py,pz)
        local depth=d+nx*(px or 0)+ny*(py or 0)+nz*(pz or 0)
        local t=depth<0 and (-depth-nstart)/nfade or (depth-fstart)/ffade
        return depth,math.max(0,math.min(1,t))
    end
end

-- Host camera modes 1 (render) and 2 (editor) both consume world vertices.
-- The editor camera can differ from the keyframed camera. Pass the actual
-- view and projection distance from this draw, including the edit view.
function B.mesh_camera(o,req)
    if not req.sync_camera or not req.host_mesh or type(o.getoption)~="function" then return false end
    local ok,mode=pcall(o.getoption,"camera_mode")
    if not ok or (mode~=1 and mode~=2) then return false end
    local got,c=pcall(o.getoption,"camera_param")
    if not got or type(c)~="table" or not (c.x and c.y and c.z and c.tx and c.ty and c.tz) then return false end
    req.camera_in_pixels=true
    req.cam_x,req.cam_y,req.cam_z=c.x,c.y,c.z
    req.target_x,req.target_y,req.target_z=c.tx,c.ty,c.tz
    req.cam_roll,req.focal_px=c.rz or 0,c.d or 0
    req.cam_ux,req.cam_uy,req.cam_uz=c.ux or 0,c.uy or -1,c.uz or 0
    req.script_camera,req.use_explicit_cam=true,true
    return true
end

-- Reuse immutable object-space topology across frames. Callers receive a
-- private position array for posing/rotation and read-only indices/groups.
-- Never enter this cache with file, animated SDF, or skinned geometry.
do
    local entries, total, max_values = {}, 0, 1024 * 1024
    local function positions(src)
        local copy = tnew and tnew(#src, 0) or {}
        for i=1,#src do copy[i]=src[i] end
        return copy
    end
    local function equal_args(a,b)
        local n=a.n or #a
        if n~=(b.n or #b) then return false end
        for i=1,n do if a[i]~=b[i] then return false end end
        return true
    end
    function B.mesh_template(key, make, core, level)
        local subdivide = level>0 and core and core.geom_subdivide_loop
        for i=1,#entries do
            local e=entries[i]
            if e.level==level and e.fn==subdivide and equal_args(e.key,key) then
                if i>1 then table.remove(entries,i); table.insert(entries,1,e) end
                return positions(e.v),e.idx,e.grp
            end
        end
        local v,idx,grp=make()
        if not v or not idx then return v,idx,grp end
        if level>0 then
            if raw_type(subdivide)~="function" then return v,idx,grp end
            local ok,sv,si=pcall(subdivide,v,idx,level)
            if not ok or raw_type(sv)~="table" or raw_type(si)~="table" or #sv<9 or #si<3 then
                return v,idx,grp
            end
            v,idx,grp=sv,si,nil
        end
        local size=#v+#idx+(grp and #grp or 0)
        if size>max_values then return v,idx,grp end
        while #entries>=8 or total+size>max_values do
            total=total-table.remove(entries).size
        end
        table.insert(entries,1,{key=key,level=level,fn=subdivide,v=positions(v),idx=idx,grp=grp,size=size})
        total=total+size
        return v,idx,grp
    end
end

function B.draw_mesh_pbr(o,verts,idx,req,groups)
    if type(o.module)~="function" or type(o.effect)~="function" then return false end
    req.host_mesh=req.host_mesh~=false
    req.sync_camera=req.host_mesh
    if req.host_mesh then
        if not B.mesh_camera(o,req) then return false end
    else
        -- Image output uses the script's frontal camera. Model transforms
        -- can be supplied as a quaternion and XYZ scale for the vertex shader.
        req.use_explicit_cam=true
        req.cam_x,req.cam_y,req.cam_z=0,0,req.cam_dist or 4.2
        req.target_x,req.target_y,req.target_z=0,0,0
    end
    local mod=B.render.module(o,"mesh3d")
    if not mod or type(mod.prepare_geometry)~="function" then return false end
    local ok,token=pcall(mod.prepare_geometry,B.native_params(req),verts,idx,groups or {})
    if not ok or type(token)~="number" or token<=0 then return false end
    o.clearbuffer("object",req.width,req.height)
    return B.render.submit(o,"mesh3d",mod,token,nil,req.host_mesh)
end

function B.host_mesh_view(o,mode)
    local function option(name)
        if type(o.getoption)~="function" then return end
        local ok,value=pcall(o.getoption,name)
        if ok then return value end
    end
    local active=option("camera_mode")
    local direct=mode==1 or mode==true or (mode~=2 and (active==1 or active==2))
    local c=direct and option("camera_param")
    local eye={x=0,y=0,z=-1024,dx=0,dy=0,dz=1}
    if type(c)=="table" and type(c.x)=="number" and type(c.y)=="number" and type(c.z)=="number" then
        eye.x,eye.y,eye.z=c.x,c.y,c.z
        eye.dx,eye.dy,eye.dz=(c.tx or 0)-c.x,(c.ty or 0)-c.y,(c.tz or 0)-c.z
    end
    function eye:direction(x,y,z,scale,dist)
        if direct then return self.x/scale-x,-self.y/scale-y,-self.z/scale-z end
        return -x,-y,dist-z
    end
    function eye:order(x,y,z,legacy)
        if direct then return -(x*self.dx+y*self.dy+z*self.dz) end
        return legacy
    end
    return direct,eye
end

-- Sample a small copy so tracking a 4K source never reads the full frame back to Lua.
function B.fluid_source(o, framebuffer, luma)
    o = B.bind(o)
    local ffi=require("ffi")
    local w,h=96,54
    if framebuffer then o.copybuffer("object","framebuffer") end
    o.setoption("drawtarget","tempbuffer",w,h)
    o.clearbuffer("tempbuffer",w,h)
    local ok,err=pcall(o.drawpoly,{{-48,-27,0,0,0},{48,-27,0,1,0},{48,27,0,1,1},{-48,27,0,0,1}},4,1)
    o.setoption("drawtarget","framebuffer")
    if not ok then error(err) end
    local buf,pw,ph=o.getpixeldata("tempbuffer","rgba")
    if not buf or not pw or not ph or pw<1 or ph<1 then return end
    local outer=_G._AUL2_PIX_PIN
    _G._AUL2_PIX_PIN=buf
    local p=ffi.cast("const uint8_t*",buf)
    local mass,x,y,r,g,b=0,0,0,0,0,0
    for j=0,ph-1 do
        for i=0,pw-1 do
            local k=(j*pw+i)*4
            local a=p[k+3]/255
            if a>0 then
                local red,green,blue=p[k]/255,p[k+1]/255,p[k+2]/255
                if luma then a=a*(0.2126*red+0.7152*green+0.0722*blue) end
                mass=mass+a
                x,y=x+(i+0.5)*a,y+(j+0.5)*a
                r,g,b=r+red*a,g+green*a,b+blue*a
            end
        end
    end
    _G._AUL2_PIX_PIN=outer
    if mass<=1e-6 then return end
    return {x/(mass*pw),y/(mass*ph),r/mass,g/mass,b/mass}
end

-- Surface nets for the four raymarch_csg fields. One vertex per intersected
-- cell, with a quad across each sign-changing lattice edge.
function B.sdf_mesh(preset,t,k,twist,rep)
    local sin,cos,sqrt,abs,min,max=math.sin,math.cos,math.sqrt,math.abs,math.min,math.max
    local function mix(a,b,r)
        local u=max(0,1-abs(a-b)/r)
        return min(a,b)-u*u*u*r/6
    end
    local function length(x,y,z) return sqrt(x*x+y*y+z*z) end
    local function rotate(x,y,a)
        local c,s=cos(a),sin(a)
        return c*x-s*y,s*x+c*y
    end
    local function torus(x,y,z,r,w) return length(sqrt(x*x+z*z)-r,y,0)-w end
    local function tile(v) return (v-rep*max(-3,min(3,math.floor(v/rep+0.5))))*2.6 end
    local function field(x,y,z)
        x,z=rotate(x,z,twist*y)
        if preset==0 then
            local a,c=rotate(x,z,t*.55)
            local b
            a,b=rotate(a,y,t*.35)
            local ring=torus(a,b,c,1.05,.28)
            a,b,c=abs(a)-.42,abs(b)-.42,abs(c)-.42
            local box=length(max(0,a),max(0,b),max(0,c))+min(max(a,b,c),0)-.12
            local p=length(x-1.1*sin(t*1.1),y-.65*cos(t*.9),z-.85*cos(t*1.3))-.42
            local q=length(x+cos(t*.8),y-.7*sin(t*1.2),z-.9*sin(t*.7))-.38
            return mix(mix(ring,box,k),mix(p,q,k),k)
        elseif preset==1 then
            x,z=rotate(x,z,t*.45)
            local core=length(x,y-.2*sin(t*1.6),z)-.34
            y,z=rotate(y,z,t*.3)
            local r=length(x,y,z)
            local crystal=mix((abs(x)+abs(y)+abs(z)-1.35)*.57735027,r-.92,k*.6)
            return min(core,-mix(-crystal,r-.52,.12))
        elseif preset==2 then
            local a,b,c=tile(x),tile(y),tile(z+t*.8)
            local g=abs(sin(a)*cos(b)+sin(b)*cos(c)+sin(c)*cos(a))/2.6-.11
            return min(torus(x,z,y,1.45,.14),-mix(-g,1.65-length(x,y,z),.08))
        end
        x,z=rotate(x,z,t*.4)
        return mix(mix(length(x,max(0,abs(y)-1.1),z)-.34,
            length(max(0,abs(x)-1.1),y,z)-.28,k),torus(x,z,y,1.05,.18),k)
    end
    local n=preset==2 and 32 or 26
    local row,plane,step=n+1,(n+1)^2,4/n
    local d,ids,v,idx={},{},{},{}
    for z=0,n do for y=0,n do for x=0,n do
        d[1+x+row*y+plane*z]=field(x*step-2,y*step-2,z*step-2)
    end end end
    local dir={1,row,plane}
    local edges={}
    for a=1,3 do
        for j=0,1 do for l=0,1 do
            local b,c=a%3+1,(a+1)%3+1
            local e={0,0,0}
            e[b],e[c]=j,l
            edges[#edges+1]={j*dir[b]+l*dir[c],dir[a],e[1],e[2],e[3],a}
        end end
    end
    local function quad(i,a,b)
        local u,w,h,q=ids[i],ids[i-a],ids[i-a-b],ids[i-b]
        if not (u and w and h and q) then return end
        if d[i]>=0 then w,q=q,w end
        local j=#idx
        idx[j+1],idx[j+2],idx[j+3],idx[j+4],idx[j+5],idx[j+6]=u,w,h,u,h,q
    end
    for z=0,n-1 do for y=0,n-1 do for x=0,n-1 do
        local i=1+x+y*row+z*plane
        local a,b,c,count=0,0,0,0
        for j=1,12 do
            local e=edges[j]
            local l,r=d[i+e[1]],d[i+e[1]+e[2]]
            if (l<0)~=(r<0) then
                local f=l/(l-r)
                count=count+1
                a,b,c=a+e[3],b+e[4],c+e[5]
                if j<=4 then a=a+f elseif j<=8 then b=b+f else c=c+f end
            end
        end
        if count>0 then
            local q=#v
            ids[i]=q/3
            v[q+1],v[q+2],v[q+3]=(x+a/count)*step-2,(y+b/count)*step-2,(z+c/count)*step-2
            if y*z>0 and (d[i]<0)~=(d[i+1]<0) then quad(i,row,plane) end
            if z*x>0 and (d[i]<0)~=(d[i+row]<0) then quad(i,plane,1) end
            if x*y>0 and (d[i]<0)~=(d[i+plane]<0) then quad(i,1,row) end
        end
    end end end
    return v,idx
end

function B.paint_motion(obj,
    cb_preset, cb_prog, cb_size, cb_dens, cb_ang, cb_soft, cb_glow,
    cb_c1, cb_c2, cb_ox, cb_oy, cb_keep, cb_seed, cb_wave2,
    cb_wave2_col, cb_body_a, ease_mode, ease_id, ease_slot, ease_x1, ease_y1,
    ease_x2, ease_y2)
    obj = B.bind(obj)
    local raw_type   = _G.type
    local math_abs   = math.abs
    local math_atan2 = math.atan2
    local math_cos   = math.cos
    local math_floor = math.floor
    local math_max   = math.max
    local math_min   = math.min
    local math_sin   = math.sin
    local math_sqrt  = math.sqrt
    local DEG2RAD    = math.pi / 180.0

    local function safe_clamp(v, lo, hi, def)
        if raw_type(v) ~= "number" or not (v >= -1e300 and v <= 1e300) then return def end
        if not (v >= lo) then return lo end
        if not (v <= hi) then return hi end
        return v
    end
    local function hex_rgb01(col)
        local c = math_floor(safe_clamp(tonumber(col), 0, 16777215, 0))
        return (math_floor(c / 65536) % 256) / 255.0, (math_floor(c / 256) % 256) / 255.0, (c % 256) / 255.0
    end
    local function hash01(i, salt, sd)
        if B and raw_type(B.philox4x32) == "function" then return (B.philox4x32(i, salt, sd, 17, 101, 202)) end
        local x = math_sin(i * 127.1 + salt * 311.7 + sd * 74.7) * 43758.5453123
        return x - math_floor(x)
    end
    local function clip_halfplane(poly, ax, ay, bx, by)
        if B and raw_type(B.clip_polygon_halfplane) == "function" then return B.clip_polygon_halfplane(poly, ax, ay, bx, by) end
        local n = #poly
        if n < 3 then return {} end
        local ex, ey = bx - ax, by - ay
        local out, on = {}, 0
        local px, py = poly[n][1], poly[n][2]
        local dp = ex * (py - ay) - ey * (px - ax)
        for i = 1, n do
            local qx, qy = poly[i][1], poly[i][2]
            local dq = ex * (qy - ay) - ey * (qx - ax)
            if dq >= 0.0 then
                if dp < 0.0 then local t = dp / (dp - dq); on = on + 1; out[on] = { px + (qx - px) * t, py + (qy - py) * t } end
                on = on + 1; out[on] = { qx, qy }
            elseif dp >= 0.0 then
                local t = dp / (dp - dq); on = on + 1; out[on] = { px + (qx - px) * t, py + (qy - py) * t }
            end
            px, py, dp = qx, qy, dq
        end
        return out
    end

    local w, h = obj.getpixel()
    if raw_type(w) ~= "number" or raw_type(h) ~= "number" or not (w >= 1 and w <= 8192 and h >= 1 and h <= 8192) then return end

    local pr      = math_floor(safe_clamp(cb_preset, 0, 4, 0) + 0.5)
    local prog    = safe_clamp(cb_prog, 0.0, 100.0, 45.0) * 0.01
    local sz      = safe_clamp(cb_size, 1.0, 200.0, 14.0)
    local dens    = safe_clamp(cb_dens, 1.0, 64.0, 12.0)
    local ang_rad = safe_clamp(cb_ang, -360.0, 360.0, 45.0) * DEG2RAD
    local soft_v  = safe_clamp(cb_soft, 0.0, 100.0, 24.0)
    local glow_v  = safe_clamp(cb_glow, 0.0, 6.0, 1.6)
    local c1r, c1g, c1b = hex_rgb01(cb_c1)
    local c2r, c2g, c2b = hex_rgb01(cb_c2)
    local ox, oy  = safe_clamp(cb_ox, -400.0, 400.0, 18.0), safe_clamp(cb_oy, -400.0, 400.0, 18.0)
    local keep_fg = (cb_keep ~= 0) and 1.0 or 0.0
    local seed_v  = math_floor(safe_clamp(cb_seed, 1, 9999, 101) + 0.5)
    local w2_on   = (cb_wave2 ~= 0)
    local w2r, w2g, w2b = hex_rgb01(cb_wave2_col)
    local body_a  = safe_clamp(cb_body_a, 0.0, 100.0, 0.0) * 0.01
    local cur_t   = safe_clamp(obj.time, 0.0, 1e6, 0.0)
    if ease_mode ~= 0 and B and B.motion_ease then
        prog = safe_clamp(B.motion_ease(obj, prog, ease_mode, ease_id, ease_slot, ease_x1, ease_y1, ease_x2, ease_y2), 0, 1, prog)
        cur_t = B.motion_time(obj, ease_mode, ease_id, ease_slot, ease_x1, ease_y1, ease_x2, ease_y2)
    end
    local has_ps  = (raw_type(obj.pixelshader) == "function")

    if pr == 0 then
        -- Alpha-silhouette scanline zig-zag stroke reveal + live tip bus export
        local drew_zz = false
        local ok_ffi, ffi = pcall(require, "ffi")
        if ok_ffi and ffi and raw_type(obj.getpixeldata) == "function" then
            local data, pw, ph = obj.getpixeldata("object", "rgba")
            if data and pw and ph and pw >= 2 and ph >= 2 then
                _G._AUL2_PIX_PIN = data
                local px_u8 = ffi.cast("const uint8_t*", data)
                local ca, sa = math_cos(ang_rad), math_sin(ang_rad)
                local hw, hh = w * 0.5, h * 0.5
                local bands = math_max(4, math_min(64, math_floor(dens + 0.5)))
                local extent_x = math_abs(hw * ca) + math_abs(hh * sa)
                local extent_y = math_abs(hw * sa) + math_abs(hh * ca)
                local pts, pn = {}, 0
                local n_samp = 64
                for bi = 0, bands - 1 do
                    local v_rot = -extent_y + (bi + 0.5) * (2.0 * extent_y / bands)
                    local min_u, max_u = nil, nil
                    for si = 0, n_samp do
                        local u_rot = -extent_x + (si / n_samp) * (2.0 * extent_x)
                        local lx = u_rot * ca - v_rot * sa
                        local ly = u_rot * sa + v_rot * ca
                        local ix = math_floor(lx + hw)
                        local iy = math_floor(ly + hh)
                        if ix >= 0 and ix < pw and iy >= 0 and iy < ph then
                            if px_u8[(iy * pw + ix) * 4 + 3] > 24 then
                                if not min_u then min_u = u_rot end
                                max_u = u_rot
                            end
                        end
                    end
                    if min_u and max_u then
                        local dir_rev = (bi % 2 == 1)
                        local u_a = dir_rev and max_u or min_u
                        local u_b = dir_rev and min_u or max_u
                        local wob = (hash01(bi, 17, seed_v) - 0.5) * (soft_v * 0.35)
                        local ax, ay = u_a * ca - (v_rot + wob) * sa, u_a * sa + (v_rot + wob) * ca
                        local bx, by = u_b * ca - (v_rot - wob) * sa, u_b * sa + (v_rot - wob) * ca
                        pn = pn + 1; pts[pn] = { ax, ay }
                        pn = pn + 1; pts[pn] = { bx, by }
                    end
                end
                _G._AUL2_PIX_PIN = nil
                if pn >= 2 then
                    local cum = { [1] = 0.0 }
                    local tot_l = 0.0
                    for i = 2, pn do
                        local ddx, ddy = pts[i][1] - pts[i - 1][1], pts[i][2] - pts[i - 1][2]
                        tot_l = tot_l + math_sqrt(ddx * ddx + ddy * ddy)
                        cum[i] = tot_l
                    end
                    local target_l = tot_l * prog
                    local tip_x, tip_y, tip_deg = pts[1][1], pts[1][2], 0.0
                    local half_bw = math_max(2.0, sz * 0.65)
                    local verts, vn = {}, 0
                    local invW, invH = 1.0 / w, 1.0 / h
                    local CAP_N = 8
                    local cap_c, cap_s = {}, {}
                    local cap_step = (2.0 * math.pi) / CAP_N
                    for k = 0, CAP_N do
                        local a = k * cap_step
                        cap_c[k], cap_s[k] = math_cos(a), math_sin(a)
                    end
                    local function mk_v(px, py, r, g, b)
                        if keep_fg > 0.5 then
                            return { px, py, 0.0, math_max(0.0, math_min(1.0, (px + hw) * invW)), math_max(0.0, math_min(1.0, (py + hh) * invH)) }
                        end
                        return { px, py, 0.0, r, g, b, 1.0 }
                    end
                    local function emit_disc(cx, cy, r, g, b)
                        local vc = mk_v(cx, cy, r, g, b)
                        local px0, py0 = cx + half_bw * cap_c[0], cy + half_bw * cap_s[0]
                        local v0 = mk_v(px0, py0, r, g, b)
                        for k = 1, CAP_N do
                            local px1, py1 = cx + half_bw * cap_c[k], cy + half_bw * cap_s[k]
                            local v1 = mk_v(px1, py1, r, g, b)
                            verts[vn + 1], verts[vn + 2], verts[vn + 3] = vc, v0, v1
                            vn = vn + 3
                            v0 = v1
                        end
                    end
                    local started = false
                    for i = 2, pn do
                        local l0, l1 = cum[i - 1], cum[i]
                        if l0 <= target_l then
                            local seg_f = (l1 > l0 + 1e-4) and math_min(1.0, (target_l - l0) / (l1 - l0)) or 1.0
                            local ax, ay = pts[i - 1][1], pts[i - 1][2]
                            local bx = ax + (pts[i][1] - ax) * seg_f
                            local by = ay + (pts[i][2] - ay) * seg_f
                            local ddx, ddy = bx - ax, by - ay
                            local sl = math_sqrt(ddx * ddx + ddy * ddy)
                            if sl > 1e-4 then
                                tip_x, tip_y = bx, by
                                tip_deg = math_atan2(ddy, ddx) * (180.0 / math.pi)
                                local nx, ny = -ddy * (half_bw / sl), ddx * (half_bw / sl)
                                local u0 = (i - 1) / pn
                                local u1 = ((i - 1) + seg_f) / pn
                                local r0 = c1r + (c2r - c1r) * u0
                                local g0 = c1g + (c2g - c1g) * u0
                                local b0 = c1b + (c2b - c1b) * u0
                                local r1 = c1r + (c2r - c1r) * u1
                                local g1 = c1g + (c2g - c1g) * u1
                                local b1 = c1b + (c2b - c1b) * u1
                                if not started then
                                    emit_disc(ax, ay, r0, g0, b0)
                                    started = true
                                end
                                local v0 = mk_v(ax - nx, ay - ny, r0, g0, b0)
                                local v1 = mk_v(bx - nx, by - ny, r1, g1, b1)
                                local v2 = mk_v(bx + nx, by + ny, r1, g1, b1)
                                local v3 = mk_v(ax + nx, ay + ny, r0, g0, b0)
                                verts[vn + 1], verts[vn + 2], verts[vn + 3] = v0, v1, v2
                                verts[vn + 4], verts[vn + 5], verts[vn + 6] = v0, v2, v3
                                vn = vn + 6
                                emit_disc(bx, by, r1, g1, b1)
                            end
                        end
                    end
                    _G._AUL2_BUS = _G._AUL2_BUS or {}
                    local st_bus = _G._AUL2_BUS.stroke_tip
                    if raw_type(st_bus) ~= "table" then
                        st_bus = {}
                        _G._AUL2_BUS.stroke_tip = st_bus
                    end
                    local st_cnt = 0
                    for _ in pairs(st_bus) do st_cnt = st_cnt + 1; if st_cnt > 64 then break end end
                    if st_cnt > 64 then
                        st_bus = {}
                        _G._AUL2_BUS.stroke_tip = st_bus
                    end
                    local lay_i = math_floor(safe_clamp(obj.layer, 0, 10000, 0))
                    local eid_i = math_floor(safe_clamp(obj.effect_id, 0, 2147483647, 0))
                    local scn_i = math_floor(safe_clamp(obj.scene_id, 0, 10000, 0))
                    local tip_entry = {
                        x = safe_clamp(obj.x, -1e5, 1e5, 0.0) + tip_x,
                        y = safe_clamp(obj.y, -1e5, 1e5, 0.0) + tip_y,
                        deg = tip_deg,
                        frame = math_floor(safe_clamp(obj.frame, 0, 1e7, 0)),
                        layer = lay_i,
                        effect_id = eid_i,
                        scene_id = scn_i
                    }
                    local tip_key = "s" .. tostring(scn_i) .. "_l" .. tostring(lay_i) .. "_e" .. tostring(eid_i)
                    B.bus.stamp_render(tip_entry,obj)
                    st_bus[tip_key] = tip_entry
                    if lay_i > 0 then st_bus[lay_i] = tip_entry end
                    st_bus.latest = tip_entry
                    if vn >= 3 then
                        obj.drawpoly(verts, 3, 1.0)
                        drew_zz = true
                    elseif prog <= 1e-4 then
                        obj.alpha = 0.0
                        drew_zz = true
                    end
                end
            end
        end
        if not drew_zz and has_ps then
            B.render.pixel(obj,"ps_mot_craftfill@塗りと焦げ@Aul2Box_Motion", "object", "object", { w, h, 0.0, prog, dens, sz, ang_rad, soft_v * 0.01, cur_t, keep_fg, c1r, c1g, c1b, c2r, c2g, c2b, -1.0, 0.0, 0.0, 0.0 }, "copy", "clamp")
        end
    elseif pr == 1 then
        if has_ps then
            local gap_max = math_max(sz * 3.5, math_sqrt(ox * ox + oy * oy) + 48.0)
            B.render.pixel(obj,"ps_mot_split_tear@塗りと焦げ@Aul2Box_Motion", "object", "object", {
                w, h, prog, ang_rad, gap_max, soft_v * 0.01, dens, ox, oy, seed_v, c1r, c1g, c1b, glow_v, 0.0, 0.0
            }, "copy", "clamp")
        end
    elseif pr == 2 and has_ps then
        B.render.pixel(obj,"ps_mot_craftfill@塗りと焦げ@Aul2Box_Motion", "object", "object", { w, h, 1.0, prog, dens, sz, ang_rad, soft_v * 0.01, cur_t, keep_fg, c1r, c1g, c1b, c2r, c2g, c2b, w2_on and w2r or -1.0, w2g, w2b, body_a }, "copy", "clamp")
    elseif pr == 3 and has_ps then
        local aura_sc = math_max(sz * 2.5, 16.0)
        local is_flt = (raw_type(obj.getinfo) == "function") and (obj.getinfo("filter") == true) or false
        if (not is_flt) and raw_type(obj.effect) == "function" then
            local pad = math_min(160, math_floor(aura_sc * (0.55 + prog * 0.65) + 8.0))
            local px = math_min(pad, math_max(0, math_floor((8192 - w) * 0.5)))
            local py = math_min(pad, math_max(0, math_floor((8192 - h) * 0.5)))
            if px > 0 or py > 0 then
                B.render.expand_object(obj,px,py)
                local nw, nh = obj.getpixel()
                if raw_type(nw) == "number" and raw_type(nh) == "number" and nw > 0 and nh > 0 then w, h = nw, nh end
            end
        end
        B.render.pixel(obj,"ps_mot_auraburn@塗りと焦げ@Aul2Box_Motion", "object", "object", { w, h, 0.0, prog, aura_sc, glow_v, cur_t, seed_v, c1r, c1g, c1b, c2r, c2g, c2b, keep_fg, 0.0 }, "copy", "clamp")
    elseif has_ps then
        B.render.pixel(obj,"ps_mot_auraburn@塗りと焦げ@Aul2Box_Motion", "object", "object", { w, h, 1.0, prog, math_max(sz * 3.5, 24.0), glow_v, cur_t, seed_v, c1r, c1g, c1b, c2r, c2g, c2b, keep_fg, 0.0 }, "copy", "clamp")
    end
end

function B.circular_layout(obj, cfg)
    obj = B.bind(obj)
    local raw_type   = _G.type
    local math_cos   = math.cos
    local math_floor = math.floor
    local math_max   = math.max
    local math_min   = math.min
    local math_pi    = math.pi
    local math_sin   = math.sin
    local math_tan   = math.tan
    local DEG2RAD    = math_pi / 180.0

    local function safe_clamp(v, lo, hi, def)
        if raw_type(v) ~= "number" or not (v >= -1e300 and v <= 1e300) then return def end
        if not (v >= lo) then return lo end
        if not (v <= hi) then return hi end
        return v
    end

    local mode   = math_floor(safe_clamp(cfg.co_mode, 0, 3, 0) + 0.5)
    local axis   = math_floor(safe_clamp(cfg.co_axis, 0, 2, 1) + 0.5)
    local face   = math_floor(safe_clamp(cfg.co_face, 0, 3, 1) + 0.5)
    local rad    = safe_clamp(cfg.co_rad, -4000.0, 4000.0, 260.0)
    local ang_d  = safe_clamp(cfg.co_ang, -3600.0, 3600.0, 0.0) + safe_clamp(cfg.co_spd, -720.0, 720.0, 0.0) * safe_clamp(obj.time, 0.0, 1e6, 0.0)
    local pitch  = safe_clamp(cfg.co_pitch, -2000.0, 2000.0, 0.0)
    local sides  = math_floor(safe_clamp(cfg.co_sides, 3, 72, 12) + 0.5)
    local rings  = math_floor(safe_clamp(cfg.co_rings, 1, 48, 8) + 0.5)
    local arc_d  = safe_clamp(cfg.co_arc, 10.0, 360.0, 360.0)
    local bend_f = safe_clamp(cfg.co_bend, 0.0, 500.0, 100.0) * 0.01
    local twist  = safe_clamp(cfg.co_twist, -720.0, 720.0, 0.0)
    local gap    = safe_clamp(cfg.co_gap, -200.0, 200.0, 0.0)
    local inward = (cfg.co_inward ~= 0)

    if mode == 0 then
        local idx = math_floor(safe_clamp(obj.index, 0, 100000, 0))
        local num = math_max(1, math_floor(safe_clamp(obj.num, 1, 100000, 1)))
        local step_a = (num > 1) and (arc_d * (idx / num)) or 0.0
        local total_a = ang_d + step_a
        local ar = total_a * DEG2RAD
        local ca, sa = math_cos(ar), math_sin(ar)
        local ax_off = pitch * (total_a / 360.0)
        local dx, dy, dz = 0.0, 0.0, 0.0
        local drx, dry, drz = 0.0, 0.0, 0.0

        if axis == 0 then
            -- Orbit in YZ plane around X axis
            dx, dy, dz = ax_off, -rad * sa, -rad * ca
            if face == 1 then drx = total_a
            elseif face == 2 then drx = total_a + 180.0
            elseif face == 3 then drx = total_a + 90.0 end
        elseif axis == 1 then
            -- Orbit in XZ plane around Y axis
            dx, dy, dz = rad * sa, ax_off, -rad * ca
            if face == 1 then dry = -total_a
            elseif face == 2 then dry = -total_a + 180.0
            elseif face == 3 then dry = -total_a + 90.0 end
        else
            -- Orbit in XY plane around Z axis
            dx, dy, dz = rad * sa, -rad * ca, ax_off
            if face == 1 then drz = total_a
            elseif face == 2 then drz = total_a + 180.0
            elseif face == 3 then drz = total_a + 90.0 end
        end

        obj.ox = safe_clamp(obj.ox, -1e5, 1e5, 0.0) + dx
        obj.oy = safe_clamp(obj.oy, -1e5, 1e5, 0.0) + dy
        obj.oz = safe_clamp(obj.oz, -1e5, 1e5, 0.0) + dz
        obj.rx = safe_clamp(obj.rx, -1e5, 1e5, 0.0) + drx
        obj.ry = safe_clamp(obj.ry, -1e5, 1e5, 0.0) + dry
        obj.rz = safe_clamp(obj.rz, -1e5, 1e5, 0.0) + drz
        return
    end

    local w, h = obj.getpixel()
    if raw_type(w) ~= "number" or raw_type(h) ~= "number" or not (w >= 1 and w <= 8192 and h >= 1 and h <= 8192) then return end

    if B.render.quads(obj,8,{axis=axis,rad=rad,angle=ang_d,sides=sides,rings=rings,
        arc=arc_d,bend=bend_f,twist=twist,gap=gap,inward=inward and 1 or 0},w,h,mode) then return end

    local function orient_axis(vx, vy, vz)
        if axis == 0 then return vy, -vx, vz
        elseif axis == 2 then return vx, vz, -vy end
        return vx, vy, vz
    end

    local verts, vn = {}, 0
    local function push_q(x0, y0, z0, u0, v0, x1, y1, z1, u1, v1, x2, y2, z2, u2, v2, x3, y3, z3, u3, v3)
        local ax0, ay0, az0 = orient_axis(x0, y0, z0)
        local ax1, ay1, az1 = orient_axis(x1, y1, z1)
        local ax2, ay2, az2 = orient_axis(x2, y2, z2)
        local ax3, ay3, az3 = orient_axis(x3, y3, z3)
        if inward then
            verts[vn + 1] = { ax3, ay3, az3, 1.0 - u3, v3 }
            verts[vn + 2] = { ax2, ay2, az2, 1.0 - u2, v2 }
            verts[vn + 3] = { ax1, ay1, az1, 1.0 - u1, v1 }
            verts[vn + 4] = { ax0, ay0, az0, 1.0 - u0, v0 }
        else
            verts[vn + 1] = { ax0, ay0, az0, u0, v0 }
            verts[vn + 2] = { ax1, ay1, az1, u1, v1 }
            verts[vn + 3] = { ax2, ay2, az2, u2, v2 }
            verts[vn + 4] = { ax3, ay3, az3, u3, v3 }
        end
        vn = vn + 4
    end

    if mode == 1 then
        -- Polygonal prism UV mapping (flat panel segments)
        local seg_w = w / sides
        local seg_h = h / rings
        local half_sw, half_sh = seg_w * 0.5, seg_h * 0.5
        local tan_p = math_tan(math_pi / sides)
        local r_base = (tan_p > 1e-4) and (half_sw / tan_p) or (w / 6.2831853)
        local r_eff = math_max(4.0, r_base + (rad - 260.0))
        local total_h = h + (rings - 1) * gap
        local du, dv = 1.0 / sides, 1.0 / rings
        for ri = 0, rings - 1 do
            local cy = -total_h * 0.5 + half_sh + ri * (seg_h + gap)
            local y0, y1 = cy - half_sh, cy + half_sh
            local tw_r = twist * ((ri / math_max(1, rings - 1)) - 0.5)
            local v0, v1 = ri * dv, (ri + 1) * dv
            for si = 0, sides - 1 do
                local a = (ang_d + tw_r + (si + 0.5) * (arc_d / sides)) * DEG2RAD
                local sA, cA = math_sin(a), math_cos(a)
                local cx, cz = r_eff * sA, -r_eff * cA
                local tx, tz = half_sw * cA, half_sw * sA
                local u0, u1 = si * du, (si + 1) * du
                push_q(cx - tx, y0, cz - tz, u0, v0, cx + tx, y0, cz + tz, u1, v0,
                       cx + tx, y1, cz + tz, u1, v1, cx - tx, y1, cz - tz, u0, v1)
            end
        end
    elseif mode == 2 then
        -- Smooth curved cylinder UV mapping with continuous flat->cylinder bend (0..500%)
        local R = math_max(8.0, rad)
        local hh = h * 0.5
        local arc_r = arc_d * DEG2RAD
        local ca_g, sa_g = math_cos(ang_d * DEG2RAD), math_sin(ang_d * DEG2RAD)
        local function cyl_pt(u, y_v, tw)
            local lx, lz
            if bend_f <= 1e-4 then
                lx = (u - 0.5) * (R * arc_r) + tw * R
                lz = -R
            else
                local rb = math_max(4.0, R / bend_f)
                local a = ((u - 0.5) * arc_r + tw) * bend_f
                lx = rb * math_sin(a)
                lz = -rb * math_cos(a) + (rb - R)
            end
            return lx * ca_g - lz * sa_g, y_v, lx * sa_g + lz * ca_g
        end
        for ri = 0, rings - 1 do
            local v0, v1 = ri / rings, (ri + 1) / rings
            local y0, y1 = -hh + v0 * h, -hh + v1 * h
            local tw0 = (v0 - 0.5) * twist * DEG2RAD
            local tw1 = (v1 - 0.5) * twist * DEG2RAD
            for si = 0, sides - 1 do
                local u0, u1 = si / sides, (si + 1) / sides
                local x00, y00, z00 = cyl_pt(u0, y0, tw0)
                local x10, y10, z10 = cyl_pt(u1, y0, tw0)
                local x11, y11, z11 = cyl_pt(u1, y1, tw1)
                local x01, y01, z01 = cyl_pt(u0, y1, tw1)
                push_q(x00, y00, z00, u0, v0, x10, y10, z10, u1, v0,
                       x11, y11, z11, u1, v1, x01, y01, z01, u0, v1)
            end
        end
    else
        -- Smooth spherical patch UV mapping with continuous flat->sphere bend (0..500%)
        local R = math_max(8.0, rad)
        local lon_r = arc_d * DEG2RAD
        local lat_r = math_min(math_pi, math_max(0.1, (arc_d / 360.0) * math_pi))
        local ca_g, sa_g = math_cos(ang_d * DEG2RAD), math_sin(ang_d * DEG2RAD)
        local function sph_pt(u, v)
            local lx, ly, lz
            if bend_f <= 1e-4 then
                lx = (u - 0.5) * (R * lon_r)
                ly = (v - 0.5) * (R * lat_r)
                lz = -R
            else
                local rb = math_max(4.0, R / bend_f)
                local th = (u - 0.5) * (lon_r * bend_f)
                local ph = math_max(-math_pi * 0.5, math_min(math_pi * 0.5, (v - 0.5) * (lat_r * bend_f)))
                local cp, sp = math_cos(ph), math_sin(ph)
                lx = rb * cp * math_sin(th)
                ly = rb * sp
                lz = -rb * cp * math_cos(th) + (rb - R)
            end
            return lx * ca_g - lz * sa_g, ly, lx * sa_g + lz * ca_g
        end
        for ri = 0, rings - 1 do
            local v0, v1 = ri / rings, (ri + 1) / rings
            for si = 0, sides - 1 do
                local u0, u1 = si / sides, (si + 1) / sides
                local x00, y00, z00 = sph_pt(u0, v0)
                local x10, y10, z10 = sph_pt(u1, v0)
                local x11, y11, z11 = sph_pt(u1, v1)
                local x01, y01, z01 = sph_pt(u0, v1)
                push_q(x00, y00, z00, u0, v0, x10, y10, z10, u1, v0,
                       x11, y11, z11, u1, v1, x01, y01, z01, u0, v1)
            end
        end
    end
    if vn >= 4 then obj.drawpoly(verts, 4, 1.0) end
end

function B.kinetic_shapes(obj, cfg)
    local raw_type   = _G.type
    local math_abs   = math.abs
    local math_cos   = math.cos
    local math_floor = math.floor
    local math_max   = math.max
    local math_min   = math.min
    local math_pi    = math.pi
    local math_sin   = math.sin
    local math_sqrt  = math.sqrt
    local table_sort = table.sort
    local TWO_PI     = 2.0 * math_pi
    local DEG2RAD    = math_pi / 180.0

    local function safe_clamp(v, lo, hi, def)
        if raw_type(v) ~= "number" or not (v >= -1e300 and v <= 1e300) then return def end
        if not (v >= lo) then return lo end
        if not (v <= hi) then return hi end
        return v
    end
    local function hex_rgb01(col)
        local c = math_floor(safe_clamp(tonumber(col), 0, 16777215, 0))
        return (math_floor(c / 65536) % 256) / 255.0, (math_floor(c / 256) % 256) / 255.0, (c % 256) / 255.0
    end

    local w     = math_floor(safe_clamp(cfg.kn_w, 64, 4096, 1280) + 0.5)
    local h     = math_floor(safe_clamp(cfg.kn_h, 64, 4096, 720) + 0.5)
    local mode  = math_floor(safe_clamp(cfg.kn_mode, 0, 3, 0) + 0.5)
    local sz    = safe_clamp(cfg.kn_sz, 12, 600, 90)
    local N     = math_floor(safe_clamp(cfg.kn_sides, 3, 16, 5) + 0.5)
    local thick = safe_clamp(cfg.kn_thick, 8, 400, 72)
    local spd   = safe_clamp(cfg.kn_spd, -500, 500, 140)
    local slope = safe_clamp(cfg.kn_slope, -60, 60, 0) * DEG2RAD
    local grav  = safe_clamp(cfg.kn_grav, 100, 4000, 1400)
    local rest  = safe_clamp(cfg.kn_rest, 10, 98, 82) * 0.01
    local trail = math_floor(safe_clamp(cfg.kn_trail, 0, 48, 16) + 0.5)
    local lw_f  = safe_clamp(cfg.kn_lw, 0, 100, 0) * 0.01
    local sd    = math_floor(safe_clamp(cfg.kn_seed, 1, 9999, 2026) + 0.5)
    local sd_u1 = (math_sin(sd * 127.1 + 31.7) * 43758.5453123) % 1.0
    local sd_u2 = (math_sin(sd * 311.7 + 73.3) * 43758.5453123) % 1.0
    local t     = safe_clamp(cfg.motion_time or obj.time, 0, 1e6, 0)
    local c1r, c1g, c1b = hex_rgb01(cfg.kn_c1)
    local c2r, c2g, c2b = hex_rgb01(cfg.kn_c2)

    obj.setoption("drawtarget", "tempbuffer", w, h)
    obj.clearbuffer("tempbuffer", w, h)
    local batch = B.render.color_batch()
    local push_tri = batch.triangle
    local function push_seg(x0, y0, x1, y1, hw, r, g, b, a)
        local dx, dy = x1 - x0, y1 - y0
        local l = math_sqrt(dx*dx + dy*dy)
        if l < 1e-4 then return end
        local nx, ny = (-dy/l)*hw, (dx/l)*hw
        push_tri(x0+nx, y0+ny, x1+nx, y1+ny, x1-nx, y1-ny, r, g, b, a)
        push_tri(x0+nx, y0+ny, x1-nx, y1-ny, x0-nx, y0-ny, r, g, b, a)
    end

    local function rolling_center_and_angle(R, sides, step_pos)
        local half_sec = math_pi / sides
        local edge_l = 2.0 * R * math_sin(half_sec)
        local apothem = R * math_cos(half_sec)
        local step_i = math_floor(step_pos)
        local frac_s = step_pos - step_i
        local piv_x = (step_i + 0.5) * edge_l
        local rot_step = frac_s * (TWO_PI / sides)
        local cx_rel = -edge_l * 0.5
        local cy_rel = -apothem
        local ca, sa = math_cos(rot_step), math_sin(rot_step)
        local cx = piv_x + cx_rel * ca - cy_rel * sa
        local cy = cx_rel * sa + cy_rel * ca
        local total_rot = step_pos * (TWO_PI / sides)
        return cx, cy, total_rot, edge_l
    end

    if mode == 0 or mode == 1 then
        local R = sz
        local half_sec = math_pi / N
        local edge_l = 2.0 * R * math_sin(half_sec)
        local span_w = w * 0.84
        local dist = (spd * t + sd_u1 * edge_l * 4.0) % math_max(span_w, edge_l)
        local step_pos = (dist - span_w * 0.5) / math_max(edge_l, 1.0)
        local cx0, cy0, total_rot = rolling_center_and_angle(R, N, step_pos)
        local ground_y = h * 0.24
        local cs, ss = math_cos(slope), math_sin(slope)
        local function to_world(lx, ly)
            return lx * cs - ly * ss, ground_y + lx * ss + ly * cs
        end
        local gx0, gy0 = to_world(-w * 0.52, 0)
        local gx1, gy1 = to_world( w * 0.52, 0)
        push_seg(gx0, gy0, gx1, gy1, 2.0, c2r, c2g, c2b, 0.55)

        local base_ang = math_pi * 0.5 + half_sec
        if mode == 0 then
            local pts = {}
            for k = 0, N - 1 do
                local a = base_ang + total_rot + (k / N) * TWO_PI
                local wx, wy = to_world(cx0 + math_cos(a) * R, cy0 + math_sin(a) * R)
                pts[k + 1] = { wx, wy }
            end
            local wcx, wcy = to_world(cx0, cy0)
            if lw_f < 0.02 then
                for k = 1, N do
                    local p0, p1 = pts[k], pts[(k % N) + 1]
                    local sh = 0.78 + 0.25 * (k / N)
                    push_tri(wcx, wcy, p0[1], p0[2], p1[1], p1[2], c1r*sh, c1g*sh, c1b*sh, 0.96)
                end
            else
                local hw = math_max(2.0, R * lw_f * 0.25)
                for k = 1, N do
                    local p0, p1 = pts[k], pts[(k % N) + 1]
                    push_seg(p0[1], p0[2], p1[1], p1[2], hw, c1r, c1g, c1b, 0.98)
                end
            end
            push_seg(wcx, wcy, pts[1][1], pts[1][2], 2.5, c2r, c2g, c2b, 0.95)
        else
            local focal = math_max(w, h) * 1.15
            local cam_z = focal * 1.1
            local pitch, yaw = 0.32, 0.36
            local cp, sp = math_cos(pitch), math_sin(pitch)
            local cy_a, sy_a = math_cos(yaw), math_sin(yaw)
            local function proj3(x, y, z)
                local x1 = x * cy_a - z * sy_a
                local z1 = x * sy_a + z * cy_a
                local y2 = y * cp - z1 * sp
                local z2 = y * sp + z1 * cp
                local sc = focal / math_max(cam_z + z2, 120.0)
                return x1 * sc, y2 * sc, z2
            end
            local hz = thick * 0.5
            local f_pts, b_pts = {}, {}
            for k = 0, N - 1 do
                local a = base_ang + total_rot + (k / N) * TWO_PI
                local wx, wy = to_world(cx0 + math_cos(a) * R, cy0 + math_sin(a) * R)
                f_pts[k + 1] = { proj3(wx, wy, -hz) }
                b_pts[k + 1] = { proj3(wx, wy,  hz) }
            end
            local wcx, wcy = to_world(cx0, cy0)
            local fcx, fcy, fcz = proj3(wcx, wcy, -hz)
            local bcx, bcy, bcz = proj3(wcx, wcy,  hz)
            local faces = {}
            for k = 1, N do
                local kn = (k % N) + 1
                local f0, f1, b0, b1 = f_pts[k], f_pts[kn], b_pts[k], b_pts[kn]
                local sh_side = 0.55 + 0.42 * math_abs(math_cos((k / N) * TWO_PI + total_rot))
                faces[#faces+1] = { z = 0.25*(f0[3]+f1[3]+b1[3]+b0[3]), q = { f0[1],f0[2], f1[1],f1[2], b1[1],b1[2], b0[1],b0[2] }, r=c2r*sh_side, g=c2g*sh_side, b=c2b*sh_side }
                faces[#faces+1] = { z = (fcz+f0[3]+f1[3])/3.0, tri = { fcx,fcy, f0[1],f0[2], f1[1],f1[2] }, r=c1r*1.05, g=c1g*1.05, b=c1b*1.05 }
                faces[#faces+1] = { z = (bcz+b0[3]+b1[3])/3.0, tri = { bcx,bcy, b1[1],b1[2], b0[1],b0[2] }, r=c1r*0.65, g=c1g*0.65, b=c1b*0.65 }
            end
            table_sort(faces, function(a, b) return a.z > b.z end)
            for i = 1, #faces do
                local fc = faces[i]
                if fc.tri then
                    local tr = fc.tri
                    push_tri(tr[1], tr[2], tr[3], tr[4], tr[5], tr[6], fc.r, fc.g, fc.b, 0.96)
                else
                    local q = fc.q
                    push_tri(q[1],q[2], q[3],q[4], q[5],q[6], fc.r, fc.g, fc.b, 0.96)
                    push_tri(q[1],q[2], q[5],q[6], q[7],q[8], fc.r, fc.g, fc.b, 0.96)
                end
            end
        end
    elseif mode == 2 then
        local bw, bh = w * 0.40, h * 0.36
        local R = math_min(sz * 0.5, math_min(bw, bh) * 0.45)
        local sub_dt = 1.0 / 120.0
        local steps = math_min(math_floor(t / sub_dt + 0.5), 4800)
        local px, py = -bw * (0.45 + 0.35 * sd_u1), -bh * (0.35 + 0.40 * sd_u2)
        local vx, vy = spd * (2.0 + 0.8 * sd_u1), -120.0 - 160.0 * sd_u2
        local sq_x, sq_y = 1.0, 1.0
        local hist = {}
        for st = 1, steps do
            vy = vy + grav * sub_dt
            px = px + vx * sub_dt
            py = py + vy * sub_dt
            sq_x = sq_x + (1.0 - sq_x) * 0.14
            sq_y = sq_y + (1.0 - sq_y) * 0.14
            if py + R > bh then
                py = bh - R
                if math_abs(vy) > 45.0 then
                    local imp = math_min(0.42, math_abs(vy) / 2200.0)
                    sq_x, sq_y = 1.0 + imp, 1.0 / (1.0 + imp)
                    vy = -vy * rest
                    vx = vx * 0.97
                else
                    vy = 0.0
                end
            elseif py - R < -bh then
                py = -bh + R; vy = -vy * rest
            end
            if px + R > bw then
                px = bw - R; vx = -vx * rest; sq_x, sq_y = 0.78, 1.28
            elseif px - R < -bw then
                px = -bw + R; vx = -vx * rest; sq_x, sq_y = 0.78, 1.28
            end
            if trail > 0 and st > steps - trail * 4 and (st % 4 == 0) then
                hist[#hist + 1] = { px, py }
            end
        end
        push_seg(-bw, bh, bw, bh, 2.0, c2r, c2g, c2b, 0.5)
        for hi = 1, #hist do
            local u = hi / math_max(#hist, 1)
            local tr = R * (0.25 + 0.55 * u)
            local al = u * u * 0.45
            for s = 0, 11 do
                local a0, a1 = (s/12)*TWO_PI, ((s+1)/12)*TWO_PI
                push_tri(hist[hi][1], hist[hi][2], hist[hi][1]+math_cos(a0)*tr, hist[hi][2]+math_sin(a0)*tr, hist[hi][1]+math_cos(a1)*tr, hist[hi][2]+math_sin(a1)*tr, c2r, c2g, c2b, al)
            end
        end
        local rx, ry = R * sq_x, R * sq_y
        for s = 0, 27 do
            local a0, a1 = (s/28)*TWO_PI, ((s+1)/28)*TWO_PI
            local sh = 0.72 + 0.32 * math_cos(a0 + 0.8)
            push_tri(px, py, px + math_cos(a0)*rx, py + math_sin(a0)*ry, px + math_cos(a1)*rx, py + math_sin(a1)*ry, c1r*sh, c1g*sh, c1b*sh, 0.98)
        end
    else
        local segs = 48
        local body_len = math_max(120.0, sz * 4.2)
        local base_h = math_max(12.0, thick * 0.55)
        local phase = t * (spd * 0.045) + sd_u1 * TWO_PI
        local crawl_x = ((spd * 0.45 * t + sd_u2 * w + w * 0.5) % w) - w * 0.5
        local prev_tx, prev_ty, prev_bx, prev_by = nil, nil, nil, nil
        for i = 0, segs do
            local u = i / segs
            local pinch = 1.0 + 0.14 * math_sin(phase - u * TWO_PI * 1.5)
            local lx = crawl_x + (u - 0.5) * body_len * pinch
            local taper = math_sin(u * math_pi)
            local wave = math_max(0.0, math_sin(u * TWO_PI * 1.5 - phase)) * base_h * 0.85 * taper
            local hh = base_h * (0.20 + 0.85 * taper)
            local top_y = -wave - hh
            local bot_y = -wave * 0.55 + hh * 0.25
            if prev_tx ~= nil then
                local cr = c1r + (c2r - c1r) * u
                local cg = c1g + (c2g - c1g) * u
                local cb = c1b + (c2b - c1b) * u
                push_tri(prev_tx, prev_ty, lx, top_y, lx, bot_y, cr, cg, cb, 0.96)
                push_tri(prev_tx, prev_ty, lx, bot_y, prev_bx, prev_by, cr*0.82, cg*0.82, cb*0.82, 0.96)
            end
            prev_tx, prev_ty, prev_bx, prev_by = lx, top_y, lx, bot_y
        end
    end

    batch.draw(obj,false)
    obj.copybuffer("object", "tempbuffer")
    obj.setoption("drawtarget", "framebuffer")
end

function B.sequential_shapes(obj, cfg)
    local raw_type   = _G.type
    local math_abs   = math.abs
    local math_cos   = math.cos
    local math_floor = math.floor
    local math_max   = math.max
    local math_min   = math.min
    local math_pi    = math.pi
    local math_sin   = math.sin
    local math_sqrt  = math.sqrt
    local TWO_PI     = 2.0 * math_pi
    local DEG2RAD    = math_pi / 180.0

    local function safe_clamp(v, lo, hi, def)
        if raw_type(v) ~= "number" or not (v >= -1e300 and v <= 1e300) then return def end
        if not (v >= lo) then return lo end
        if not (v <= hi) then return hi end
        return v
    end
    local function hex_rgb01(col)
        local c = math_floor(safe_clamp(tonumber(col), 0, 16777215, 0))
        return (math_floor(c / 65536) % 256) / 255.0, (math_floor(c / 256) % 256) / 255.0, (c % 256) / 255.0
    end
    local function hash01(k, sd)
        local s = math_sin(k * 127.1 + sd * 311.7) * 43758.5453123
        return s - math_floor(s)
    end
    local function ease_out_back(u)
        if u <= 0.0 then return 0.0 elseif u >= 1.0 then return 1.0 end
        local x = u - 1.0
        return 1.0 + 2.4 * x * x * x + 1.4 * x * x
    end

    local w     = math_floor(safe_clamp(cfg.sq_w, 64, 4096, 1280) + 0.5)
    local h     = math_floor(safe_clamp(cfg.sq_h, 64, 4096, 720) + 0.5)
    local mode  = math_floor(safe_clamp(cfg.sq_mode, 0, 3, 0) + 0.5)
    local order = math_floor(safe_clamp(cfg.sq_order, 0, 3, 0) + 0.5)
    local prog  = safe_clamp(cfg.sq_prog, 0, 100, 85) * 0.01
    local rows  = math_floor(safe_clamp(cfg.sq_rows, 1, 16, 4) + 0.5)
    local cols  = math_floor(safe_clamp(cfg.sq_cols, 1, 32, 8) + 0.5)
    local bw    = safe_clamp(cfg.sq_bw, 8, 400, 56)
    local bh    = safe_clamp(cfg.sq_bh, 8, 400, 56)
    local gap   = safe_clamp(cfg.sq_gap, 0, 200, 18)
    local ang   = safe_clamp(cfg.sq_ang, -360, 360, 0) * DEG2RAD
    local delay = safe_clamp(cfg.sq_delay, 0, 90, 45) * 0.01
    local lw_f  = safe_clamp(cfg.sq_lw, 0, 100, 0) * 0.01
    local sd    = math_floor(safe_clamp(cfg.sq_seed, 1, 9999, 2026) + 0.5)
    local t     = safe_clamp(cfg.motion_time or obj.time, 0, 1e6, 0)
    local c1r, c1g, c1b = hex_rgb01(cfg.sq_c1)
    local c2r, c2g, c2b = hex_rgb01(cfg.sq_c2)

    local function item_prog(idx, total)
        local u = (total > 1) and ((idx - 1) / (total - 1)) or 0.0
        if order == 1 then u = 1.0 - u
        elseif order == 2 then u = math_abs(u * 2.0 - 1.0)
        elseif order == 3 then u = hash01(idx, sd) end
        local win = math_max(0.08, 1.0 - delay)
        local p = (prog - u * delay) / win
        if p < 0.0 then p = 0.0 elseif p > 1.0 then p = 1.0 end
        return p
    end

    obj.setoption("drawtarget", "tempbuffer", w, h)
    obj.clearbuffer("tempbuffer", w, h)
    local batch = B.render.color_batch()
    local push_tri = batch.triangle
    local function push_poly(cx, cy, rx, ry, sides, rot0, hollow_f, r, g, b, a)
        if rx <= 0.3 or ry <= 0.3 or a <= 0.01 then return end
        if hollow_f < 0.02 then
            for s = 0, sides - 1 do
                local a0, a1 = rot0 + (s/sides)*TWO_PI, rot0 + ((s+1)/sides)*TWO_PI
                push_tri(cx, cy, cx+math_cos(a0)*rx, cy+math_sin(a0)*ry, cx+math_cos(a1)*rx, cy+math_sin(a1)*ry, r, g, b, a)
            end
        else
            local ri_f = math_max(0.05, 1.0 - hollow_f)
            for s = 0, sides - 1 do
                local a0, a1 = rot0 + (s/sides)*TWO_PI, rot0 + ((s+1)/sides)*TWO_PI
                local c0, s0, c1, s1 = math_cos(a0), math_sin(a0), math_cos(a1), math_sin(a1)
                local x0, y0 = cx + c0*rx, cy + s0*ry
                local x1, y1 = cx + c1*rx, cy + s1*ry
                local ix0, iy0 = cx + c0*rx*ri_f, cy + s0*ry*ri_f
                local ix1, iy1 = cx + c1*rx*ri_f, cy + s1*ry*ri_f
                push_tri(ix0, iy0, x0, y0, x1, y1, r, g, b, a)
                push_tri(ix0, iy0, x1, y1, ix1, iy1, r, g, b, a)
            end
        end
    end

    if mode == 0 then
        local total = rows * cols
        local step_x, step_y = bw + gap, bh + gap
        local x0 = -(cols - 1) * step_x * 0.5
        local y0 = -(rows - 1) * step_y * 0.5
        local idx = 0
        for r = 0, rows - 1 do
            for c = 0, cols - 1 do
                idx = idx + 1
                local p = item_prog(idx, total)
                if p > 1e-4 then
                    local sc = math_max(0.0, (cfg.custom_ease and p or ease_out_back(p)))
                    local u = (total > 1) and ((idx - 1) / (total - 1)) or 0.0
                    local cr, cg, cb = c1r + (c2r - c1r) * u, c1g + (c2g - c1g) * u, c1b + (c2b - c1b) * u
                    push_poly(x0 + c * step_x, y0 + r * step_y, bw * 0.5 * sc, bh * 0.5 * sc, 4, ang + math_pi * 0.25, lw_f, cr, cg, cb, math_min(1.0, p * 2.2))
                end
            end
        end
    elseif mode == 1 then
        local n_bars = cols
        local step_x = bw + gap
        local start_x = -(n_bars - 1) * step_x * 0.5
        local ca, sa = math_cos(ang), math_sin(ang)
        local function rot(x, y) return x * ca - y * sa, x * sa + y * ca end
        local bar_h_full = bh * math_max(2.0, rows)
        for i = 1, n_bars do
            local p = item_prog(i, n_bars)
            if p > 1e-4 then
                local ep = cfg.custom_ease and p or 1.0 - (1.0 - p) * (1.0 - p) * (1.0 - p)
                local u = (n_bars > 1) and ((i - 1) / (n_bars - 1)) or 0.0
                local cr, cg, cb = c1r + (c2r - c1r) * u, c1g + (c2g - c1g) * u, c1b + (c2b - c1b) * u
                local cx = start_x + (i - 1) * step_x
                local hw = bw * 0.5
                local y_bot = bar_h_full * 0.5
                local y_top = y_bot - bar_h_full * ep
                local ax, ay = rot(cx - hw, y_top); local bx, by = rot(cx + hw, y_top)
                local cxp, cyp = rot(cx + hw, y_bot); local dx, dy = rot(cx - hw, y_bot)
                push_tri(ax, ay, bx, by, cxp, cyp, cr, cg, cb, 0.96)
                push_tri(ax, ay, cxp, cyp, dx, dy, cr, cg, cb, 0.96)
            end
        end
    elseif mode == 2 then
        local blades = math_max(3, cols)
        local inner_r = math_max(12.0, gap * 1.4)
        local outer_r = inner_r + bh * 2.6
        local rot_all = ang + t * 1.35
        for i = 1, blades do
            local p = item_prog(i, blades)
            if p > 1e-4 then
                local ep = (cfg.custom_ease and p or ease_out_back(p))
                local u = (i - 1) / blades
                local cr, cg, cb = c1r + (c2r - c1r) * u, c1g + (c2g - c1g) * u, c1b + (c2b - c1b) * u
                local a0 = rot_all + u * TWO_PI
                local span_a = (TWO_PI / blades) * 0.52 * math_min(1.0, ep)
                local r_o = inner_r + (outer_r - inner_r) * math_min(1.15, ep)
                local twist_a = 0.28 + (bw * 0.004)
                local p0x, p0y = math_cos(a0) * inner_r, math_sin(a0) * inner_r
                local p1x, p1y = math_cos(a0 + span_a) * inner_r, math_sin(a0 + span_a) * inner_r
                local p2x, p2y = math_cos(a0 + span_a + twist_a) * r_o, math_sin(a0 + span_a + twist_a) * r_o
                local p3x, p3y = math_cos(a0 + twist_a * 0.45) * r_o, math_sin(a0 + twist_a * 0.45) * r_o
                push_tri(p0x, p0y, p1x, p1y, p2x, p2y, cr, cg, cb, 0.95)
                push_tri(p0x, p0y, p2x, p2y, p3x, p3y, cr * 0.85, cg * 0.85, cb * 0.85, 0.95)
            end
        end
    else
        local rings = math_max(1, math_min(7, rows))
        local hex_r = math_max(10.0, bw * 0.6)
        local pitch = hex_r * 1.7320508 + gap
        local cells = {}
        for q = -rings, rings do
            for r = -rings, rings do
                local s = -q - r
                local dist = math_max(math_abs(q), math_max(math_abs(r), math_abs(s)))
                if dist <= rings then
                    cells[#cells + 1] = {
                        px = pitch * (q + r * 0.5),
                        py = pitch * (r * 0.8660254),
                        ring = dist
                    }
                end
            end
        end
        local total = #cells
        for i = 1, total do
            local c = cells[i]
            local p = item_prog(i, total)
            if p > 1e-4 then
                local sc = math_max(0.0, (cfg.custom_ease and p or ease_out_back(p)))
                local u = c.ring / math_max(rings, 1)
                local cr, cg, cb = c1r + (c2r - c1r) * u, c1g + (c2g - c1g) * u, c1b + (c2b - c1b) * u
                push_poly(c.px, c.py, hex_r * sc, hex_r * sc, 6, ang + math_pi / 6.0, lw_f, cr, cg, cb, math_min(1.0, p * 2.0))
            end
        end
    end

    batch.draw(obj,false)
    obj.copybuffer("object", "tempbuffer")
    obj.setoption("drawtarget", "framebuffer")
end

end

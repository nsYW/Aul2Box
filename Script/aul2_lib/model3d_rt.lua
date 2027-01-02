-- Aul2Box 3D Model & Primitive Shared Runtime (UTF-8 without BOM, LF)
-- Shared by @3Dモデル, @基本3D立体, and @立体モデル in @Aul2Box_Model3D.obj2
local M = {}

local raw_type   = _G.type
local math_abs   = math.abs
local math_asin  = math.asin
local math_atan2 = math.atan2 or math.atan
local math_cos   = math.cos
local math_deg   = math.deg
local math_floor = math.floor
local math_huge  = math.huge
local math_max   = math.max
local math_min   = math.min
local math_pi    = math.pi
local math_sin   = math.sin
local math_sqrt  = math.sqrt
local math_tan   = math.tan
local str_byte   = string.byte
local tbl_sort   = table.sort
local pcall      = pcall
local select     = select
local tonumber   = tonumber

local TWO_PI  = math_pi * 2.0
local DEG2RAD = math_pi / 180.0

local function sort_asc_z1(a, b) return a[1] < b[1] end

local function safe_clamp(v, lo, hi, def)
    local x = tonumber(v)
    if not x or x ~= x or x == math_huge or x == -math_huge then return def end
    if x < lo then return lo elseif x > hi then return hi end
    return x
end

local function unpack_rgb01(col)
    local c = math_floor(safe_clamp(col, 0, 16777215, 0)) % 16777216
    if c < 0 then c = c + 16777216 end
    local r = math_floor(c / 65536)
    local rem = c - r * 65536
    return r / 255.0, math_floor(rem / 256) / 255.0, (rem % 256) / 255.0
end

local function srgb_to_lin(c)
    return (c <= 0.04045) and (c / 12.92) or (((c + 0.055) / 1.055) ^ 2.4)
end

local function lin_to_srgb(c)
    if c <= 0.0 then return 0.0 elseif c >= 1.0 then return 1.0 end
    return (c <= 0.0031308) and (12.92 * c) or (1.055 * (c ^ (1.0 / 2.4)) - 0.055)
end

local function quat_from_euler_deg(B, rx, ry, rz)
    if B and raw_type(B.quat_from_euler_zyx_deg) == "function" then
        return B.quat_from_euler_zyx_deg(rx, ry, rz)
    end
    local hx, hy, hz = rx * DEG2RAD * 0.5, ry * DEG2RAD * 0.5, rz * DEG2RAD * 0.5
    local cx, sx, cy, sy, cz, sz = math_cos(hx), math_sin(hx), math_cos(hy), math_sin(hy), math_cos(hz), math_sin(hz)
    return cx*cy*cz + sx*sy*sz, sx*cy*cz - cx*sy*sz, cx*sy*cz + sx*cy*sz, cx*cy*sz - sx*sy*cz
end

local function quat_rot(qw, qx, qy, qz, vx, vy, vz)
    local tx = 2.0 * (qy * vz - qz * vy)
    local ty = 2.0 * (qz * vx - qx * vz)
    local tz = 2.0 * (qx * vy - qy * vx)
    return vx + qw*tx + (qy*tz - qz*ty), vy + qw*ty + (qz*tx - qx*tz), vz + qw*tz + (qx*ty - qy*tx)
end

local function hash01_m3(i, salt)
    local x = math_sin(i * 127.1 + salt * 311.7) * 43758.5453123
    return x - math_floor(x)
end

local function noise3_disp(x, y, z, freq, ph)
    local fx, fy, fz = x * freq, y * freq, z * freq
    local nx = math_sin(fy * 1.7 + ph) * 0.6 + math_cos(fz * 2.3 - ph * 0.7) * 0.4
    local ny = math_cos(fz * 1.9 + ph * 1.1) * 0.6 + math_sin(fx * 2.1 + ph * 0.8) * 0.4
    local nz = math_sin(fx * 1.5 - ph * 0.9) * 0.6 + math_cos(fy * 2.5 + ph * 0.6) * 0.4
    return nx, ny, nz
end

local function get_aul2box(obj)
    local B = package and package.loaded and package.loaded.aul2box
    if raw_type(B) == "table" then return B end
    local ok, mod = pcall(require, "aul2box")
    if ok and raw_type(mod) == "table" then return mod end
    if obj and raw_type(obj.getinfo) == "function" and package and raw_type(package.path) == "string" then
        local okd, sp = pcall(obj.getinfo, "script_path")
        if okd and raw_type(sp) == "string" and sp ~= "" then
            sp = sp:gsub("[/\\]+$", "")
            local parent = sp:gsub("[/\\][^/\\]+$", "")
            local old = package.path
            package.path = sp .. "/?.lua;" .. parent .. "/?.lua;" .. old
            ok, mod = pcall(require, "aul2box")
            package.path = old
            if ok and raw_type(mod) == "table" then return mod end
        end
    end
    return nil
end

local function resolve_light_bus(obj, lx, ly, lz, az, el, light_az, light_el, lr_s, lg_s, lb_s, light_col, l_int)
    local bus = _G._AUL2_BUS
    local slots = bus and bus.lights3d and bus.lights3d.slots
    if raw_type(slots) ~= "table" then
        return lx, ly, lz, az, el, light_az, light_el, lr_s, lg_s, lb_s, light_col, l_int
    end
    local cur_sc = obj.scene_id
    local cur_tl = (obj.originframe ~= nil and tonumber(obj.originframe))
        or ((tonumber(obj.frame_s) or 0) + (tonumber(obj.frame) or 0))
    local best = nil
    for si = 1, 8 do
        local s = slots[si]
        if raw_type(s) == "table" and (tonumber(s.intensity) or 0) > 1e-4 then
            if (cur_sc == nil or s.scene == nil or s.scene == cur_sc) and
               (cur_tl == nil or s.timeline == nil or s.timeline == cur_tl) then
                best = s
                break
            end
        end
    end
    if best then
        local ox = (tonumber(obj.x) or 0) + (tonumber(obj.ox) or 0)
        local oy = (tonumber(obj.y) or 0) + (tonumber(obj.oy) or 0)
        local oz = (tonumber(obj.z) or 0) + (tonumber(obj.oz) or 0)
        local vx, vy, vz
        if (tonumber(best.kind) or 0) == 1 then
            vx = -(tonumber(best.dx) or 0.0)
            vy =  (tonumber(best.dy) or 0.0)
            vz =  (tonumber(best.dz) or -1.0)
        else
            vx =  ((tonumber(best.x) or 0.0) - ox)
            vy = -((tonumber(best.y) or 0.0) - oy)
            vz = -((tonumber(best.z) or 0.0) - oz)
        end
        local vl = math_sqrt(vx * vx + vy * vy + vz * vz)
        if vl > 1e-5 then
            lx, ly, lz = vx / vl, vy / vl, vz / vl
            light_el = math_deg(math_asin(math_max(-1.0, math_min(1.0, ly))))
            light_az = math_deg(math_atan2(lx, lz))
            az, el = light_az * DEG2RAD, light_el * DEG2RAD
        end
        lr_s = math_max(0.0, math_min(1.0, tonumber(best.r) or lr_s))
        lg_s = math_max(0.0, math_min(1.0, tonumber(best.g) or lg_s))
        lb_s = math_max(0.0, math_min(1.0, tonumber(best.b) or lb_s))
        light_col = math_floor(lr_s * 255.0 + 0.5) * 65536
                  + math_floor(lg_s * 255.0 + 0.5) * 256
                  + math_floor(lb_s * 255.0 + 0.5)
        l_int = math_max(0.0, math_min(20.0, (tonumber(best.intensity) or 1.4) * 3.0))
    end
    return lx, ly, lz, az, el, light_az, light_el, lr_s, lg_s, lb_s, light_col, l_int
end

-- ============================================================================
-- Shared Primitive Builders (preserving outward-normal winding & L08 fixes)
-- ============================================================================

local function make_box(sx, sy, sz)
    local hx, hy, hz = sx * 0.5, sy * 0.5, sz * 0.5
    return { -hx,-hy,hz, hx,-hy,hz, hx,hy,hz, -hx,hy,hz, -hx,-hy,-hz, hx,-hy,-hz, hx,hy,-hz, -hx,hy,-hz },
           { 0,1,2, 0,2,3, 5,4,7, 5,7,6, 4,0,3, 4,3,7, 1,5,6, 1,6,2, 3,2,6, 3,6,7, 4,5,1, 4,1,0 }
end

local function make_pbr_cube(sz, split_faces)
    if split_faces then
        local h = sz * 0.5
        return {
            -h,-h, h,  h,-h, h,  h, h, h, -h, h, h,
             h,-h,-h, -h,-h,-h, -h, h,-h,  h, h,-h,
            -h,-h,-h, -h,-h, h, -h, h, h, -h, h,-h,
             h,-h, h,  h,-h,-h,  h, h,-h,  h, h, h,
            -h, h, h,  h, h, h,  h, h,-h, -h, h,-h,
            -h,-h,-h,  h,-h,-h,  h,-h, h, -h,-h, h,
        }, {
             0, 1, 2,  0, 2, 3,  4, 5, 6,  4, 6, 7,
             8, 9,10,  8,10,11, 12,13,14, 12,14,15,
            16,17,18, 16,18,19, 20,21,22, 20,22,23,
        }
    end
    return make_box(sz, sz, sz)
end

local function make_sphere(rad, segs, rings)
    local verts, idx, vn, ic = {}, {}, 0, 0
    for r = 0, rings do
        local phi = (r / rings) * math_pi
        local sp, cp = math_sin(phi), math_cos(phi)
        for s = 0, segs do
            local th = (s / segs) * TWO_PI
            verts[vn+1] = rad * sp * math_cos(th)
            verts[vn+2] = rad * cp
            verts[vn+3] = rad * sp * math_sin(th)
            vn = vn + 3
        end
    end
    local stride = segs + 1
    for r = 0, rings - 1 do
        for s = 0, segs - 1 do
            local a, b = r * stride + s, (r + 1) * stride + s
            idx[ic+1] = a;   idx[ic+2] = a+1; idx[ic+3] = b
            idx[ic+4] = a+1; idx[ic+5] = b+1; idx[ic+6] = b
            ic = ic + 6
        end
    end
    return verts, idx
end

local function make_pbr_torus(R, r, nu, nv)
    local v, id, vn, ic = {}, {}, 0, 0
    for iu = 0, nu - 1 do
        local u = (iu / nu) * TWO_PI
        local cu, su = math_cos(u), math_sin(u)
        for iv = 0, nv - 1 do
            local vv = (iv / nv) * TWO_PI
            local rr = R + r * math_cos(vv)
            v[vn+1] = rr * cu; v[vn+2] = r * math_sin(vv); v[vn+3] = rr * su; vn = vn + 3
            local a = iu * nv + iv
            local b = ((iu + 1) % nu) * nv + iv
            local c = ((iu + 1) % nu) * nv + ((iv + 1) % nv)
            local d = iu * nv + ((iv + 1) % nv)
            id[ic+1] = a; id[ic+2] = c; id[ic+3] = b
            id[ic+4] = a; id[ic+5] = d; id[ic+6] = c
            ic = ic + 6
        end
    end
    return v, id
end

local function make_torus(R, r, segs, rings)
    local verts, idx, vn, ic = {}, {}, 0, 0
    for i = 0, segs do
        local u = (i / segs) * TWO_PI
        local cu, su = math_cos(u), math_sin(u)
        for j = 0, rings do
            local v = (j / rings) * TWO_PI
            local rr = R + r * math_cos(v)
            verts[vn+1] = rr * cu; verts[vn+2] = r * math_sin(v); verts[vn+3] = rr * su
            vn = vn + 3
        end
    end
    local stride = rings + 1
    for i = 0, segs - 1 do
        for j = 0, rings - 1 do
            local a, b = i * stride + j, (i + 1) * stride + j
            idx[ic+1] = a;   idx[ic+2] = a+1; idx[ic+3] = b
            idx[ic+4] = a+1; idx[ic+5] = b+1; idx[ic+6] = b
            ic = ic + 6
        end
    end
    return verts, idx
end

local function make_icosa(rad)
    local t = (1.0 + math_sqrt(5.0)) * 0.5
    local raw_v = { -1,t,0, 1,t,0, -1,-t,0, 1,-t,0, 0,-1,t, 0,1,t, 0,-1,-t, 0,1,-t, t,0,-1, t,0,1, -t,0,-1, -t,0,1 }
    local idx = {
        0,11,5, 0,5,1, 0,1,7, 0,7,10, 0,10,11, 1,5,9, 5,11,4, 11,10,2, 10,7,6, 7,1,8,
        3,9,4, 3,4,2, 3,2,6, 3,6,8, 3,8,9, 4,9,5, 2,4,11, 6,2,10, 8,6,7, 9,8,1
    }
    local verts = {}
    for i = 1, #raw_v, 3 do
        local x, y, z = raw_v[i], raw_v[i+1], raw_v[i+2]
        local sc = rad / math_sqrt(x*x + y*y + z*z)
        verts[i], verts[i+1], verts[i+2] = x * sc, y * sc, z * sc
    end
    return verts, idx
end

local function make_platonic(kind, rad)
    local raw_v, idx
    if kind == 0 then
        raw_v = { 1,1,1, 1,-1,-1, -1,1,-1, -1,-1,1 }
        idx = { 0,2,1, 0,1,3, 0,3,2, 1,2,3 }
    elseif kind == 1 then
        return make_box(rad * 1.1547, rad * 1.1547, rad * 1.1547)
    elseif kind == 2 then
        raw_v = { 1,0,0, -1,0,0, 0,1,0, 0,-1,0, 0,0,1, 0,0,-1 }
        idx = { 0,2,4, 4,2,1, 1,2,5, 5,2,0, 4,3,0, 1,3,4, 5,3,1, 0,3,5 }
    elseif kind == 3 then
        local phi = (1.0 + math_sqrt(5.0)) * 0.5
        local ip = 1.0 / phi
        raw_v = {
            1,1,1, 1,1,-1, 1,-1,1, 1,-1,-1, -1,1,1, -1,1,-1, -1,-1,1, -1,-1,-1,
            0,ip,phi, 0,-ip,phi, 0,ip,-phi, 0,-ip,-phi, ip,phi,0, -ip,phi,0,
            ip,-phi,0, -ip,-phi,0, phi,0,ip, phi,0,-ip, -phi,0,ip, -phi,0,-ip
        }
        local pent = {
            {0,8,9,2,16}, {0,16,17,1,12}, {0,12,13,4,8}, {1,17,3,11,10},
            {1,10,5,13,12}, {2,9,6,15,14}, {2,14,3,17,16}, {3,14,15,7,11},
            {4,13,5,19,18}, {4,18,6,9,8}, {5,10,11,7,19}, {6,18,19,7,15}
        }
        idx = {}
        local ni = 0
        for f = 1, 12 do
            local p = pent[f]
            for k = 2, 4 do
                idx[ni+1] = p[1]; idx[ni+2] = p[k]; idx[ni+3] = p[k+1]; ni = ni + 3
            end
        end
    else
        return make_icosa(rad)
    end
    local verts = {}
    for i = 1, #raw_v, 3 do
        local x, y, z = raw_v[i], raw_v[i+1], raw_v[i+2]
        local l = math_sqrt(x*x + y*y + z*z)
        local sc = (l > 1e-9) and (rad / l) or 1.0
        verts[i], verts[i+1], verts[i+2] = x * sc, y * sc, z * sc
    end
    return verts, idx
end

local function make_rhombicuboctahedron(rad, cut_pct, prim_frame)
    local h = rad * 0.78
    local cut = math_max(0.02, math_min(0.98, cut_pct * 0.01))
    local a = h * (1.0 - 0.58578644 * cut)
    local verts = {
        -a, -a,  h,   a, -a,  h,   a,  a,  h,  -a,  a,  h,
         a, -a, -h,  -a, -a, -h,  -a,  a, -h,   a,  a, -h,
         h, -a,  a,   h, -a, -a,   h,  a, -a,   h,  a,  a,
        -h, -a, -a,  -h, -a,  a,  -h,  a,  a,  -h,  a, -a,
        -a,  h,  a,   a,  h,  a,   a,  h, -a,  -a,  h, -a,
        -a, -h, -a,   a, -h, -a,   a, -h,  a,  -a, -h,  a,
    }
    local idx, grp = {}, {}
    local ni, ng = 0, 0
    local function add_tri_out(i0, i1, i2, g)
        local b0, b1, b2 = i0 * 3, i1 * 3, i2 * 3
        local x0, y0, z0 = verts[b0+1], verts[b0+2], verts[b0+3]
        local x1, y1, z1 = verts[b1+1], verts[b1+2], verts[b1+3]
        local x2, y2, z2 = verts[b2+1], verts[b2+2], verts[b2+3]
        local ux, uy, uz = x1 - x0, y1 - y0, z1 - z0
        local vx, vy, vz = x2 - x0, y2 - y0, z2 - z0
        local nx, ny, nz = uy*vz - uz*vy, uz*vx - ux*vz, ux*vy - uy*vx
        if nx*(x0+x1+x2) + ny*(y0+y1+y2) + nz*(z0+z1+z2) < 0.0 then i1, i2 = i2, i1 end
        idx[ni+1] = i0; idx[ni+2] = i1; idx[ni+3] = i2; ni = ni + 3
        ng = ng + 1; grp[ng] = g
    end
    local function add_quad(i0, i1, i2, i3, g)
        add_tri_out(i0, i1, i2, g)
        add_tri_out(i0, i2, i3, g)
    end
    local inset = safe_clamp(prim_frame, 0, 100, 100) * 0.01
    for f = 0, 5 do
        local b = f * 4
        if inset >= 1 then
            add_quad(b, b+1, b+2, b+3, 1)
        elseif inset > 0 then
            local inner = #verts / 3
            for i = 0, 3 do
                local p, q = (b + i) * 3, (b + (i + 2) % 4) * 3
                for c = 1, 3 do
                    verts[#verts+1] = verts[p+c] + (verts[q+c] - verts[p+c]) * (inset * 0.5)
                end
            end
            for i = 0, 3 do
                local j = (i + 1) % 4
                add_quad(b + i, b + j, inner + j, inner + i, 1)
            end
        end
    end
    add_quad(1, 8, 11, 2, 2);   add_quad(9, 4, 7, 10, 2)
    add_quad(5, 12, 15, 6, 2);  add_quad(13, 0, 3, 14, 2)
    add_quad(3, 2, 17, 16, 2);  add_quad(11, 10, 18, 17, 2)
    add_quad(7, 6, 19, 18, 2);  add_quad(15, 14, 16, 19, 2)
    add_quad(0, 1, 22, 23, 2);  add_quad(8, 9, 21, 22, 2)
    add_quad(4, 5, 20, 21, 2);  add_quad(12, 13, 23, 20, 2)
    add_tri_out(2, 11, 17, 3);  add_tri_out(10, 7, 18, 3)
    add_tri_out(6, 15, 19, 3);  add_tri_out(14, 3, 16, 3)
    add_tri_out(1, 22, 8, 3);   add_tri_out(9, 21, 4, 3)
    add_tri_out(5, 20, 12, 3);  add_tri_out(13, 23, 0, 3)
    return verts, idx, grp
end

local function make_cube_lattice(nx, ny, nz, csz, spread)
    local verts, idx = {}, {}
    local vn, ni = 0, 0
    local hs = csz * 0.5
    local ox0, oy0, oz0 = (nx - 1) * 0.5 * spread, (ny - 1) * 0.5 * spread, (nz - 1) * 0.5 * spread
    local c_idx = { 0,1,2, 0,2,3, 5,4,7, 5,7,6, 4,0,3, 4,3,7, 1,5,6, 1,6,2, 3,2,6, 3,6,7, 4,5,1, 4,1,0 }
    for iz = 0, nz - 1 do
        local cz = iz * spread - oz0
        for iy = 0, ny - 1 do
            local cy = iy * spread - oy0
            for ix = 0, nx - 1 do
                local cx = ix * spread - ox0
                local base = math_floor(vn / 3)
                verts[vn+1]=cx-hs;  verts[vn+2]=cy-hs;  verts[vn+3]=cz+hs
                verts[vn+4]=cx+hs;  verts[vn+5]=cy-hs;  verts[vn+6]=cz+hs
                verts[vn+7]=cx+hs;  verts[vn+8]=cy+hs;  verts[vn+9]=cz+hs
                verts[vn+10]=cx-hs; verts[vn+11]=cy+hs; verts[vn+12]=cz+hs
                verts[vn+13]=cx-hs; verts[vn+14]=cy-hs; verts[vn+15]=cz-hs
                verts[vn+16]=cx+hs; verts[vn+17]=cy-hs; verts[vn+18]=cz-hs
                verts[vn+19]=cx+hs; verts[vn+20]=cy+hs; verts[vn+21]=cz-hs
                verts[vn+22]=cx-hs; verts[vn+23]=cy+hs; verts[vn+24]=cz-hs
                vn = vn + 24
                for k = 1, 36 do idx[ni + k] = base + c_idx[k] end
                ni = ni + 36
            end
        end
    end
    return verts, idx
end

-- ============================================================================
-- Mesh Loaders (OBJ / PMD)
-- ============================================================================

local function normalize_mesh(verts, vn, scale_v, do_norm)
    local cx, cy, cz, sc = 0.0, 0.0, 0.0, scale_v
    if do_norm then
        local minx, miny, minz, maxx, maxy, maxz = 1e30, 1e30, 1e30, -1e30, -1e30, -1e30
        for i = 1, vn, 3 do
            local x, y, z = verts[i], verts[i+1], verts[i+2]
            if x < minx then minx = x end; if x > maxx then maxx = x end
            if y < miny then miny = y end; if y > maxy then maxy = y end
            if z < minz then minz = z end; if z > maxz then maxz = z end
        end
        cx, cy, cz = 0.5*(minx+maxx), 0.5*(miny+maxy), 0.5*(minz+maxz)
        local ext = math_max(maxx-minx, math_max(maxy-miny, maxz-minz))
        sc = ((ext > 1e-6) and (2.2 / ext) or 1.0) * scale_v
        for i = 1, vn, 3 do
            verts[i], verts[i+1], verts[i+2] = (verts[i]-cx)*sc, (verts[i+1]-cy)*sc, (verts[i+2]-cz)*sc
        end
    else
        for i = 1, vn do verts[i] = verts[i] * scale_v end
    end
    return cx, cy, cz, sc
end

local function load_obj_mesh(path, scale_v, do_norm)
    if raw_type(path) ~= "string" or path == "" or not (io and raw_type(io.open) == "function") then return nil, nil end
    local f = io.open(path, "rb")
    if not f then return nil, nil end
    local verts, idx, vn, in_c = {}, {}, 0, 0
    for line in f:lines() do
        local b1 = line:byte(1)
        if b1 == 118 and line:byte(2) == 32 then
            local x, y, z = line:match("^v%s+([%-%d%.eE%+]+)%s+([%-%d%.eE%+]+)%s+([%-%d%.eE%+]+)")
            if x then
                verts[vn+1] = tonumber(x) or 0.0
                verts[vn+2] = tonumber(y) or 0.0
                verts[vn+3] = tonumber(z) or 0.0
                vn = vn + 3
            end
        elseif b1 == 102 and line:byte(2) == 32 then
            local fv, fn, nv = {}, 0, math_floor(vn / 3)
            for tok in line:sub(3):gmatch("%S+") do
                local vi = tonumber(tok:match("^([%-]?%d+)"))
                if vi then
                    if vi < 0 then vi = nv + 1 + vi end
                    if vi >= 1 and vi <= nv then fn = fn + 1; fv[fn] = vi - 1 end
                end
            end
            for k = 2, fn - 1 do
                idx[in_c+1] = fv[1]; idx[in_c+2] = fv[k]; idx[in_c+3] = fv[k+1]; in_c = in_c + 3
            end
        end
    end
    f:close()
    if vn < 9 or in_c < 3 then return nil, nil end
    normalize_mesh(verts, vn, scale_v, do_norm)
    return verts, idx
end

local function read_u16le(s, pos)
    local b1, b2 = str_byte(s, pos, pos + 1)
    return b2 and (b1 + b2 * 256) or nil
end

local function read_u32le(s, pos)
    local b1, b2, b3, b4 = str_byte(s, pos, pos + 3)
    return b4 and (b1 + b2 * 256 + b3 * 65536 + b4 * 16777216) or nil
end

local function read_f32le(s, pos)
    local b1, b2, b3, b4 = str_byte(s, pos, pos + 3)
    if not b4 then return 0.0 end
    local sign = (b4 >= 128) and -1.0 or 1.0
    local exp = (b4 % 128) * 2 + math_floor(b3 / 128)
    local mant = ((b3 % 128) * 65536 + b2 * 256 + b1) / 8388608.0
    if exp == 255 then return 0.0 end
    if exp == 0 then return sign * mant * (2.0 ^ -126) end
    return sign * (1.0 + mant) * (2.0 ^ (exp - 127))
end

local function load_pmd_mesh(path, scale_v, do_norm, pmd_skip)
    if raw_type(path) ~= "string" or path == "" or not (io and raw_type(io.open) == "function") then return nil, nil, nil end
    local f = io.open(path, "rb")
    if not f then return nil, nil, nil end
    local raw = f:read(32 * 1024 * 1024)
    f:close()
    if not raw or #raw < 287 or raw:sub(1, 3) ~= "Pmd" then return nil, nil, nil end
    local nv = read_u32le(raw, 284)
    if not nv or nv < 3 or nv > 200000 or 287 + nv * 38 + 4 > #raw then return nil, nil, nil end
    local verts, vb0, vb1, vbw, p = {}, {}, {}, {}, 288
    for i = 1, nv do
        local b = (i - 1) * 3
        verts[b+1] = read_f32le(raw, p); verts[b+2] = read_f32le(raw, p+4); verts[b+3] = read_f32le(raw, p+8)
        vb0[i] = read_u16le(raw, p + 32) or 0
        vb1[i] = read_u16le(raw, p + 34) or 0
        vbw[i] = (str_byte(raw, p + 36) or 100) * 0.01
        p = p + 38
    end
    local v_end = 287 + nv * 38
    local ni = read_u32le(raw, v_end + 1)
    if not ni or ni < 3 or ni > 600000 or v_end + 4 + ni * 2 > #raw then return nil, nil, nil end
    local idx, in_c, ip = {}, 0, v_end + 5
    for _ = 1, ni do
        local f0 = read_u16le(raw, ip); ip = ip + 2
        if f0 and f0 < nv then in_c = in_c + 1; idx[in_c] = f0 end
    end
    in_c = math_floor(in_c / 3) * 3
    if in_c < 3 then return nil, nil, nil end
    while #idx > in_c do idx[#idx] = nil end
    local cx, cy, cz, sc = normalize_mesh(verts, nv * 3, scale_v, do_norm)
    local pmd_skin = nil
    local mat_pos = v_end + 4 + ni * 2 + 1
    if mat_pos + 3 <= #raw then
        local nm = read_u32le(raw, mat_pos)
        local bone_cnt_pos = mat_pos + 4 + (nm or 0) * 70
        if nm and nm <= 5000 and bone_cnt_pos + 1 <= #raw then
            if raw_type(pmd_skip) == "table" and #pmd_skip > 0 and in_c == ni then
                local skip, ends, total = {}, {}, 0
                for _, m in ipairs(pmd_skip) do
                    if raw_type(m) == "number" and m >= 1 and m <= nm then skip[math_floor(m)] = true end
                end
                for m = 1, nm do
                    local size = read_u32le(raw, mat_pos + 4 + (m - 1) * 70 + 46)
                    if not size or size % 3 ~= 0 or size > ni - total then break end
                    total = total + size
                    ends[m] = total
                end
                if total == ni and #ends == nm then
                    local k, first = 0, 1
                    for m = 1, nm do
                        if not skip[m] then
                            for j = first, ends[m] do k = k + 1; idx[k] = idx[j] end
                        end
                        first = ends[m] + 1
                    end
                    for j = k + 1, ni do idx[j] = nil end
                end
            end
            local nb = read_u16le(raw, bone_cnt_pos)
            if nb and nb > 0 and nb <= 2048 and bone_cnt_pos + 2 + nb * 39 - 1 <= #raw then
                local b_parent, b_hx, b_hy, b_hz = {}, {}, {}, {}
                local bp = bone_cnt_pos + 2
                for bi = 0, nb - 1 do
                    b_parent[bi] = read_u16le(raw, bp + 20) or 65535
                    b_hx[bi] = (read_f32le(raw, bp + 27) - cx) * sc
                    b_hy[bi] = (read_f32le(raw, bp + 31) - cy) * sc
                    b_hz[bi] = (read_f32le(raw, bp + 35) - cz) * sc
                    bp = bp + 39
                end
                pmd_skin = { nv = nv, nb = nb, vb0 = vb0, vb1 = vb1, vbw = vbw, parent = b_parent, hx = b_hx, hy = b_hy, hz = b_hz }
            end
        end
    end
    return verts, idx, pmd_skin
end

-- ============================================================================
-- Shared Software Projection, Wireframe & Shaded Triangle Drawers
-- ============================================================================

local function project_pt(x, y, z, cam_sync, world_sc, c_dist, focal)
    if cam_sync then
        return x * world_sc, -y * world_sc, -z * world_sc
    end
    local dz = math_max(0.05, c_dist - z)
    local s = focal / dz
    return x * s, -y * s, -z * 100.0
end

local function push_seg_3d(dst, n, x0, y0, z0, x1, y1, z1, lw_p, pr, pg, pb, a, cam_sync)
    local dx, dy = x1 - x0, y1 - y0
    local l = math_sqrt(dx*dx + dy*dy)
    if l < 1e-3 then
        if not cam_sync then return n end
        local nx, ny = lw_p, 0.0
        dst[n+1] = { x0+nx, y0+ny, z0, pr, pg, pb, a }
        dst[n+2] = { x1+nx, y1+ny, z1, pr, pg, pb, a }
        dst[n+3] = { x1-nx, y1-ny, z1, pr, pg, pb, a }
        dst[n+4] = { x0-nx, y0-ny, z0, pr, pg, pb, a }
        return n + 4
    end
    local nx, ny = (-dy / l) * lw_p, (dx / l) * lw_p
    dst[n+1] = { x0+nx, y0+ny, z0, pr, pg, pb, a }
    dst[n+2] = { x1+nx, y1+ny, z1, pr, pg, pb, a }
    dst[n+3] = { x1-nx, y1-ny, z1, pr, pg, pb, a }
    dst[n+4] = { x0-nx, y0-ny, z0, pr, pg, pb, a }
    return n + 4
end

local function draw_wireframe(obj, verts, idx, out_w, ar, ag, ab, er, eg, eb, emit_v, cam_sync, world_sc, c_dist, focal)
    local line_w, seen, wverts, wn = math_max(1.0, out_w * 0.0028), {}, {}, 0
    local wr = math_min(1.0, ar * 0.85 + er * emit_v)
    local wg = math_min(1.0, ag * 0.85 + eg * emit_v)
    local wb = math_min(1.0, ab * 0.85 + eb * emit_v)
    local function add_edge(i0, i1)
        if i0 > i1 then i0, i1 = i1, i0 end
        local key = i0 * 1048576 + i1
        if seen[key] then return end
        seen[key] = true
        local b0, b1 = i0 * 3, i1 * 3
        local x0, y0, z0 = project_pt(verts[b0+1], verts[b0+2], verts[b0+3], cam_sync, world_sc, c_dist, focal)
        local x1, y1, z1 = project_pt(verts[b1+1], verts[b1+2], verts[b1+3], cam_sync, world_sc, c_dist, focal)
        wn = push_seg_3d(wverts, wn, x0, y0, z0, x1, y1, z1, line_w, wr, wg, wb, 1.0, cam_sync)
    end
    for i = 1, #idx, 3 do
        add_edge(idx[i], idx[i+1])
        add_edge(idx[i+1], idx[i+2])
        add_edge(idx[i+2], idx[i])
    end
    if wn >= 4 then obj.drawpoly(wverts, 4, 1.0) end
end

local function draw_shaded_tris(obj, verts, idx, st)
    local face_grp = st.face_grp
    local c2r, c2g, c2b = st.c2r, st.c2g, st.c2b
    local c3r, c3g, c3b = st.c3r, st.c3g, st.c3b
    local is_sil = st.is_sil
    local cam_sync, mesh_eye = st.cam_sync, st.mesh_eye
    local world_sc, c_dist, focal = st.world_sc, st.c_dist, st.focal
    local ar, ag, ab = st.ar, st.ag, st.ab
    local lr_s, lg_s, lb_s = st.lr_s, st.lg_s, st.lb_s
    local er, eg, eb, emit_v = st.er, st.eg, st.eb, st.emit_v
    local lx, ly, lz, l_int, ibl_v = st.lx, st.ly, st.lz, st.l_int, st.ibl_v
    local metal, spec_pow = st.metal, st.spec_pow

    local tris, tn, ti_cnt = {}, 0, 0
    for i = 1, #idx, 3 do
        ti_cnt = ti_cnt + 1
        local b0, b1, b2 = idx[i]*3, idx[i+1]*3, idx[i+2]*3
        local x0, y0, z0 = verts[b0+1], verts[b0+2], verts[b0+3]
        local x1, y1, z1 = verts[b1+1], verts[b1+2], verts[b1+3]
        local x2, y2, z2 = verts[b2+1], verts[b2+2], verts[b2+3]
        local ux, uy, uz, vx, vy, vz = x1-x0, y1-y0, z1-z0, x2-x0, y2-y0, z2-z0
        local nx, ny, nz = uy*vz - uz*vy, uz*vx - ux*vz, ux*vy - uy*vx
        local nl = math_sqrt(nx*nx + ny*ny + nz*nz)
        if nl > 1e-8 then
            nx, ny, nz = nx/nl, ny/nl, nz/nl
            local cx, cy, cz = (x0+x1+x2)/3.0, (y0+y1+y2)/3.0, (z0+z1+z2)/3.0
            local vx_c, vy_c, vz_c = mesh_eye:direction(cx, cy, cz, world_sc, c_dist)
            local vl = math_sqrt(vx_c*vx_c + vy_c*vy_c + vz_c*vz_c) + 1e-6
            vx_c, vy_c, vz_c = vx_c/vl, vy_c/vl, vz_c/vl
            if cam_sync or is_sil or (nx*vx_c + ny*vy_c + nz*vz_c > -0.1) then
                local fr, fg, fb = ar, ag, ab
                if face_grp then
                    local g = face_grp[ti_cnt]
                    if g == 2 then fr, fg, fb = c2r, c2g, c2b
                    elseif g == 3 then fr, fg, fb = c3r, c3g, c3b end
                end
                local rr, rg, rb = fr, fg, fb
                if not is_sil then
                    local ndl = cam_sync and math_abs(nx*lx + ny*ly + nz*lz) or math_max(0.0, nx*lx + ny*ly + nz*lz)
                    local hx, hy, hz = lx+vx_c, ly+vy_c, lz+vz_c
                    local ndh = math_max(0.0, (nx*hx + ny*hy + nz*hz) / (math_sqrt(hx*hx + hy*hy + hz*hz) + 1e-6))
                    local spec = (ndh ^ math_min(spec_pow, 128.0)) * (0.25 + 0.75*metal) * l_int * 0.25
                    local shade = 0.22*ibl_v + ndl*l_int*0.28*(1.0 - metal*0.75)
                    rr = lin_to_srgb(srgb_to_lin(fr)*shade + spec*srgb_to_lin(lr_s) + er*emit_v)
                    rg = lin_to_srgb(srgb_to_lin(fg)*shade + spec*srgb_to_lin(lg_s) + eg*emit_v)
                    rb = lin_to_srgb(srgb_to_lin(fb)*shade + spec*srgb_to_lin(lb_s) + eb*emit_v)
                end
                local sx0, sy0, sz0 = project_pt(x0, y0, z0, cam_sync, world_sc, c_dist, focal)
                local sx1, sy1, sz1 = project_pt(x1, y1, z1, cam_sync, world_sc, c_dist, focal)
                local sx2, sy2, sz2 = project_pt(x2, y2, z2, cam_sync, world_sc, c_dist, focal)
                tn = tn + 1
                tris[tn] = { mesh_eye:order(sx0+sx1+sx2, sy0+sy1+sy2, sz0+sz1+sz2, cz), sx0, sy0, sz0, sx1, sy1, sz1, sx2, sy2, sz2, rr, rg, rb }
            end
        end
    end
    if tn > 1 then tbl_sort(tris, sort_asc_z1) end
    local tverts, tvn = {}, 0
    for i = 1, tn do
        local tr = tris[i]
        tvn = tvn + 1; tverts[tvn] = { tr[2], tr[3], tr[4], tr[11], tr[12], tr[13], 1.0 }
        tvn = tvn + 1; tverts[tvn] = { tr[5], tr[6], tr[7], tr[11], tr[12], tr[13], 1.0 }
        tvn = tvn + 1; tverts[tvn] = { tr[8], tr[9], tr[10], tr[11], tr[12], tr[13], 1.0 }
    end
    if tvn >= 3 then obj.drawpoly(tverts, 3, 1.0) end
end

local function render_sgfx_pbr(obj, _abpx, sgfx, verts, idx, cfg)
    local out_w, out_h = cfg.out_w, cfg.out_h
    local rendered, sc, sc_gc = false, nil, nil
    local ok_run = pcall(function()
        sc = sgfx.pbr_scene_create(out_w, out_h)
        if not sc or sc < 0 then return end
        if raw_type(sgfx.wrap_handle) == "function" then
            local ok_w, ud = pcall(sgfx.wrap_handle, sc)
            if ok_w then sc_gc = ud end
        end
        local cam_x, cam_y, cam_z = 0.0, 0.0, cfg.c_dist
        sgfx.pbr_set_camera(sc, cam_x, cam_y, cam_z, 0.0, 0.0, 0.0, cfg.c_fov, 0.1, 100.0)
        local lmul = cfg.light_mul
        sgfx.pbr_add_light(sc, 0, cfg.lx * lmul, cfg.ly * lmul, cfg.lz * lmul,
            srgb_to_lin(cfg.lr_s) * cfg.l_int, srgb_to_lin(cfg.lg_s) * cfg.l_int, srgb_to_lin(cfg.lb_s) * cfg.l_int,
            cfg.light_range, cfg.cast_shadow)
        if cfg.rim_v and cfg.rim_v > 0.01 then
            sgfx.pbr_add_light(sc, 1, -cam_x * 0.8, 2.2, -cam_z * 0.8,
                srgb_to_lin(cfg.rr_s) * cfg.rim_v, srgb_to_lin(cfg.rg_s) * cfg.rim_v, srgb_to_lin(cfg.rb_s) * cfg.rim_v,
                16.0, false)
        else
            sgfx.pbr_add_light(sc, 0, -cfg.lx, -cfg.ly * 0.4 + 0.3, -cfg.lz,
                0.35 * cfg.ibl_v, 0.45 * cfg.ibl_v, 0.65 * cfg.ibl_v, 10.0, false)
        end
        local ibl_v = cfg.ibl_v
        sgfx.pbr_set_ibl_sh(sc, {
            0.22*ibl_v,0.25*ibl_v,0.30*ibl_v, 0.09*ibl_v,0.11*ibl_v,0.15*ibl_v,
            0.04*ibl_v,0.04*ibl_v,0.05*ibl_v, 0.03*ibl_v,0.03*ibl_v,0.03*ibl_v,
            0,0,0, 0,0,0, 0,0,0, 0,0,0, 0,0,0
        })
        if cfg.face_grp then
            local g_idx = { {}, {}, {} }
            local g_col = { { cfg.ar, cfg.ag, cfg.ab }, { cfg.c2r, cfg.c2g, cfg.c2b }, { cfg.c3r, cfg.c3g, cfg.c3b } }
            for ti = 1, #cfg.face_grp do
                local gi = cfg.face_grp[ti]
                local dst_i = g_idx[gi]
                local base_i = (ti - 1) * 3
                dst_i[#dst_i+1] = idx[base_i+1]; dst_i[#dst_i+1] = idx[base_i+2]; dst_i[#dst_i+1] = idx[base_i+3]
            end
            for gi = 1, 3 do
                if #g_idx[gi] >= 3 then
                    local mid = sgfx.pbr_add_mesh(sc, verts, g_idx[gi])
                    local gc = g_col[gi]
                    sgfx.pbr_set_material(sc, mid, srgb_to_lin(gc[1]), srgb_to_lin(gc[2]), srgb_to_lin(gc[3]),
                        cfg.metal_v, cfg.rough_v, cfg.aniso_v, cfg.cc_v, cfg.sheen_v, cfg.irid_v, cfg.film_v, cfg.bump_v)
                end
            end
        else
            local mid = sgfx.pbr_add_mesh(sc, verts, idx)
            sgfx.pbr_set_material(sc, mid, srgb_to_lin(cfg.ar), srgb_to_lin(cfg.ag), srgb_to_lin(cfg.ab),
                cfg.metal_v, cfg.rough_v, cfg.aniso_v, cfg.cc_v, cfg.sheen_v, cfg.irid_v, cfg.film_v, cfg.bump_v)
        end
        if cfg.use_floor and raw_type(sgfx.pbr_add_primitive) == "function" then
            local fl_id = sgfx.pbr_add_primitive(sc, "plane", 8.0, 0.0, 8, 8, 0.0, -1.55, 0.0)
            sgfx.pbr_set_material(sc, fl_id, 0.14, 0.15, 0.18, 0.1, 0.45, 0.0, 0.1, 0.0, 0.0, 400.0, 0.0)
        end
        obj.clearbuffer("object", out_w, out_h)
        local dst, rw, rh = obj.getpixeldata("object", "rgba")
        if dst and rw == out_w and rh == out_h then
            _G._AUL2_PIX_PIN = dst
            local ok_pr = pcall(sgfx.pbr_render, sc, dst, rw, rh, cfg.tm_mode, cfg.exp_v, cfg.punchy, cfg.bg_a)
            if ok_pr then
                obj.putpixeldata("object", dst, rw, rh, "rgba")
                rendered = true
            end
            _G._AUL2_PIX_PIN = nil
        end
    end)
    _G._AUL2_PIX_PIN = nil
    if sc and raw_type(sgfx.destroy) == "function" then pcall(sgfx.destroy, sc) end
    sc_gc = nil
    if ok_run and rendered then
        if raw_type(obj.pixelshader) == "function" and cfg.emit_v > 1e-4 then
            _abpx(obj, cfg.emit_shader, "object", "object",
                { cfg.emit_v, cfg.er, cfg.eg, cfg.eb, 0.0, 0.0, 0.0, 0.0 }, "copy", "clamp")
        end
        return true
    end
    return false
end

-- ============================================================================
-- 1. @3Dモデル / @立体モデル (family_mode == 0)
-- ============================================================================

local function build_model_geometry(P, B, sgfx, rstyle, t_now, rot_y)
    local fmt = math_floor(safe_clamp(P.fmt_mode, 0, 5, 0))
    local msc = safe_clamp(P.model_scale, 0.01, 100.0, 1.0)
    local sx_v = safe_clamp(P.scale_x, 0.01, 10.0, 1.0)
    local sy_v = safe_clamp(P.scale_y, 0.01, 10.0, 1.0)
    local sz_v = safe_clamp(P.scale_z, 0.01, 10.0, 1.0)
    local b_idx = math_floor(safe_clamp(P.bone_idx, 0, 128, 0))
    local b_rx = safe_clamp(P.bone_rx, -360.0, 360.0, 0.0)
    local b_ry = safe_clamp(P.bone_ry, -360.0, 360.0, 0.0)
    local b_rz = safe_clamp(P.bone_rz, -360.0, 360.0, 0.0)
    local subdiv = math_floor(safe_clamp(P.subdiv_lvl, 0, 3, 0))
    local twist_deg = safe_clamp(P.dq_twist, 0.0, 180.0, 45.0)
    local verts, idx, pmd_skin

    if fmt == 0 then
        verts, idx = load_obj_mesh(P.model_file, msc, (P.auto_norm ~= 0))
    elseif fmt == 1 then
        verts, idx, pmd_skin = M.load_pmd_mesh(P.model_file, msc, (P.auto_norm ~= 0), P.pmd_skip)
    elseif fmt == 2 then
        local nu, nv = 32, 16
        local raw_v, bidx, bwts = {}, {}, {}
        idx = {}
        for iu = 0, nu - 1 do
            local u = (iu / nu) * TWO_PI
            local cu, su = math_cos(u), math_sin(u)
            for iv = 0, nv - 1 do
                local vv = (iv / nv) * TWO_PI
                local r = 1.05 + 0.34 * math_cos(vv)
                raw_v[#raw_v+1] = r * cu; raw_v[#raw_v+1] = 0.34 * math_sin(vv); raw_v[#raw_v+1] = r * su
                local w1 = 0.5 + 0.5 * math_sin(u)
                local w0 = 1.0 - w1
                bidx[#bidx+1] = 0; bidx[#bidx+1] = 1; bidx[#bidx+1] = 0; bidx[#bidx+1] = 0
                bwts[#bwts+1] = w0; bwts[#bwts+1] = w1; bwts[#bwts+1] = 0; bwts[#bwts+1] = 0
                local a = iu * nv + iv
                local b = ((iu + 1) % nu) * nv + iv
                local c = ((iu + 1) % nu) * nv + ((iv + 1) % nv)
                local d = iu * nv + ((iv + 1) % nv)
                idx[#idx+1] = a; idx[#idx+1] = b; idx[#idx+1] = c
                idx[#idx+1] = a; idx[#idx+1] = c; idx[#idx+1] = d
            end
        end
        local tw = twist_deg * DEG2RAD * math_sin(t_now * 1.6)
        local ty_off = 0.12 * math_sin(t_now * 2.0)
        if B and B.Quat and B.DualQuat then
            local q0 = B.Quat.from_axis_angle(0, 1, 0, -tw)
            local q1 = B.Quat.from_axis_angle(1, 0, 0,  tw)
            local dq0 = B.DualQuat.from_rt(q0, 0.0,  ty_off, 0.0)
            local dq1 = B.DualQuat.from_rt(q1, 0.0, -ty_off, 0.0)
            if sgfx and raw_type(sgfx.pbr_skin_dq) == "function" then
                local bdqs = {
                    dq0.r.x, dq0.r.y, dq0.r.z, dq0.r.w, dq0.d.x, dq0.d.y, dq0.d.z, dq0.d.w,
                    dq1.r.x, dq1.r.y, dq1.r.z, dq1.r.w, dq1.d.x, dq1.d.y, dq1.d.z, dq1.d.w,
                }
                local ok_sk, sk = pcall(sgfx.pbr_skin_dq, raw_v, bidx, bwts, bdqs)
                verts = (ok_sk and raw_type(sk) == "table" and #sk >= 9) and sk or raw_v
            else
                verts = {}
                local dqs = { dq0, dq1 }
                local vi = 1
                for k = 1, #raw_v, 3 do
                    local wb = (vi - 1) * 4
                    local dq_b = B.DualQuat.blend(dqs, { bwts[wb + 1], bwts[wb + 2] })
                    verts[k], verts[k+1], verts[k+2] = dq_b:transform_point(raw_v[k], raw_v[k+1], raw_v[k+2])
                    vi = vi + 1
                end
            end
        else
            verts = raw_v
        end
    else
        local function procedural()
            if fmt == 3 then return make_sphere(1.25, 36, 24) end
            if fmt == 4 then return make_pbr_torus(1.1, 0.38, 36, 20) end
            return make_pbr_cube(1.35, rstyle == 0 and subdiv == 0)
        end
        verts, idx = B.mesh_template({ "model", fmt, rstyle == 0 }, procedural, sgfx, subdiv)
    end
    if not verts or not idx then verts, idx = make_icosa(1.15) end

    if fmt < 3 and subdiv > 0 and sgfx and raw_type(sgfx.geom_subdivide_loop) == "function" then
        local ok_sd, nv_arr, ni_arr = pcall(sgfx.geom_subdivide_loop, verts, idx, subdiv)
        if ok_sd and raw_type(nv_arr) == "table" and raw_type(ni_arr) == "table" and #nv_arr >= 9 and #ni_arr >= 3 then
            verts, idx = nv_arr, ni_arr
            pmd_skin = nil
        end
    end

    -- Manual per-bone posing (true PMD hierarchy when PMD loaded, smooth regional bend joint on OBJ/procedural meshes)
    if b_idx >= 1 and (math_abs(b_rx) > 1e-4 or math_abs(b_ry) > 1e-4 or math_abs(b_rz) > 1e-4) then
        local bqw, bqx, bqy, bqz = quat_from_euler_deg(B, b_rx, b_ry, b_rz)
        local nv_tot = math_floor(#verts / 3)
        if pmd_skin and b_idx <= pmd_skin.nb and pmd_skin.nv == nv_tot then
            local target_b = b_idx - 1
            local affected = { [target_b] = true }
            for bi = 0, pmd_skin.nb - 1 do
                local cur = bi
                for _ = 1, 64 do
                    if cur == target_b then affected[bi] = true; break end
                    local par = pmd_skin.parent[cur]
                    if not par or par >= pmd_skin.nb or par == cur then break end
                    cur = par
                end
            end
            local px, py, pz = pmd_skin.hx[target_b] or 0.0, pmd_skin.hy[target_b] or 0.0, pmd_skin.hz[target_b] or 0.0
            for vi = 1, nv_tot do
                local a0 = affected[pmd_skin.vb0[vi]] and pmd_skin.vbw[vi] or 0.0
                local a1 = affected[pmd_skin.vb1[vi]] and (1.0 - pmd_skin.vbw[vi]) or 0.0
                local w_eff = a0 + a1
                if w_eff > 1e-4 then
                    local k = (vi - 1) * 3
                    local vx, vy, vz = verts[k+1] - px, verts[k+2] - py, verts[k+3] - pz
                    local rvx, rvy, rvz = quat_rot(bqw, bqx, bqy, bqz, vx, vy, vz)
                    verts[k+1] = verts[k+1] + (px + rvx - verts[k+1]) * w_eff
                    verts[k+2] = verts[k+2] + (py + rvy - verts[k+2]) * w_eff
                    verts[k+3] = verts[k+3] + (pz + rvz - verts[k+3]) * w_eff
                end
            end
        else
            local miny, maxy = 1e30, -1e30
            for i = 2, #verts, 3 do
                if verts[i] < miny then miny = verts[i] end
                if verts[i] > maxy then maxy = verts[i] end
            end
            local span_y = math_max(maxy - miny, 0.2)
            local pivot_y = miny + span_y * (((b_idx - 1) % 8) / 8.0)
            local trans_w = span_y * 0.22
            for i = 1, #verts, 3 do
                local vx, vy, vz = verts[i], verts[i+1], verts[i+2]
                if vy > pivot_y - trans_w then
                    local u = math_max(0.0, math_min(1.0, (vy - (pivot_y - trans_w)) / (2.0 * trans_w)))
                    local w_eff = u * u * (3.0 - 2.0 * u)
                    local rvx, rvy, rvz = quat_rot(bqw, bqx, bqy, bqz, vx, vy - pivot_y, vz)
                    verts[i]   = vx + (rvx - vx) * w_eff
                    verts[i+1] = vy + (pivot_y + rvy - vy) * w_eff
                    verts[i+2] = vz + (rvz - vz) * w_eff
                end
            end
        end
    end

    local spin_y = safe_clamp(P.auto_spin, -720.0, 720.0, 30.0) * t_now
    local rx_deg = safe_clamp(P.rot_x, -3600.0, 3600.0, 15.0)
    local ry_deg = safe_clamp(rot_y, -3600.0, 3600.0, 0.0) + spin_y
    local rz_deg = safe_clamp(P.rot_z, -3600.0, 3600.0, 0.0)
    local qw, qx, qy, qz = quat_from_euler_deg(B, rx_deg, ry_deg, rz_deg)
    return verts, idx, { qx = qx, qy = qy, qz = qz, qw = qw, sx = sx_v, sy = sy_v, sz = sz_v }
end

local function draw_model_progressive(obj, verts, idx, P, obj_prog, custom_ease, t_now, cam_sync, mesh_eye, world_sc, c_dist, focal, lx, ly, lz, l_int, ibl_v, er, eg, eb, emit_v)
    local m_prog_raw = safe_clamp(obj_prog, -100.0, 100.0, 100.0)
    local m_delay = safe_clamp(P.obj_delay, 0.0, 95.0, 45.0) * 0.01
    local m_shuf = (P.obj_shuffle ~= 0 and P.obj_shuffle ~= false)
    local m_namp = safe_clamp(P.obj_namp, 0.0, 3.0, 0.0)
    local m_nfreq = safe_clamp(P.obj_nfreq, 0.1, 10.0, 1.8)
    local m_nwind = safe_clamp(P.obj_nwind, -5.0, 5.0, 0.8)
    local m_fop = safe_clamp(P.obj_fopac, 0.0, 100.0, 65.0) * 0.01
    local m_fr, m_fg, m_fb = unpack_rgb01(P.obj_fcol)
    local m_eop = safe_clamp(P.obj_eopac, 0.0, 100.0, 90.0) * 0.01
    local m_ew = safe_clamp(P.obj_ewidth, 0.5, 12.0, 1.8)
    local m_er, m_eg, m_eb = unpack_rgb01(P.obj_ecol)
    local m_vop = safe_clamp(P.obj_vopac, 0.0, 100.0, 100.0) * 0.01
    local m_vs = safe_clamp(P.obj_vsize, 1.0, 24.0, 4.0)
    local m_vr, m_vg, m_vb = unpack_rgb01(P.obj_vcol)

    local prog_abs = math_abs(m_prog_raw) * 0.01
    local is_rev = (m_prog_raw < 0.0)
    local span = math_max(1.0 - m_delay, 0.04)
    local ph_w = t_now * m_nwind
    local nv_tot = math_floor(#verts / 3)
    local n_tris = math_floor(#idx / 3)

    local mv = {}
    for vi = 1, nv_tot do
        local b = (vi - 1) * 3
        local vx, vy, vz = verts[b+1], verts[b+2], verts[b+3]
        if m_namp > 1e-4 then
            local nx_d, ny_d, nz_d = noise3_disp(vx, vy, vz, m_nfreq, ph_w)
            local env_n = 0.25 + 0.75 * (1.0 - prog_abs)
            vx = vx + nx_d * m_namp * env_n
            vy = vy + ny_d * m_namp * env_n
            vz = vz + nz_d * m_namp * env_n
        end
        mv[b+1], mv[b+2], mv[b+3] = vx, vy, vz
    end

    if m_fop > 1e-3 and n_tris > 0 then
        local ftris, ftn = {}, 0
        for ti = 0, n_tris - 1 do
            local ord = m_shuf and hash01_m3(ti + 1, 13) or (ti / math_max(n_tris - 1, 1))
            local lp = math_max(0.0, math_min(1.0, (prog_abs - ord * m_delay) / span))
            if is_rev then lp = 1.0 - lp end
            if lp > 1e-3 then
                local sc_f = custom_ease and lp or lp * lp * (3.0 - 2.0 * lp)
                local b0, b1, b2 = idx[ti*3+1]*3, idx[ti*3+2]*3, idx[ti*3+3]*3
                local x0, y0, z0 = mv[b0+1], mv[b0+2], mv[b0+3]
                local x1, y1, z1 = mv[b1+1], mv[b1+2], mv[b1+3]
                local x2, y2, z2 = mv[b2+1], mv[b2+2], mv[b2+3]
                local cx, cy, cz = (x0+x1+x2)/3.0, (y0+y1+y2)/3.0, (z0+z1+z2)/3.0
                x0, y0, z0 = cx + (x0 - cx)*sc_f, cy + (y0 - cy)*sc_f, cz + (z0 - cz)*sc_f
                x1, y1, z1 = cx + (x1 - cx)*sc_f, cy + (y1 - cy)*sc_f, cz + (z1 - cz)*sc_f
                x2, y2, z2 = cx + (x2 - cx)*sc_f, cy + (y2 - cy)*sc_f, cz + (z2 - cz)*sc_f
                local ux, uy, uz, vx, vy, vz = x1-x0, y1-y0, z1-z0, x2-x0, y2-y0, z2-z0
                local nx, ny, nz = uy*vz - uz*vy, uz*vx - ux*vz, ux*vy - uy*vx
                local nl = math_sqrt(nx*nx + ny*ny + nz*nz)
                local shade = 0.45 * ibl_v + 0.35
                if nl > 1e-8 then
                    nx, ny, nz = nx/nl, ny/nl, nz/nl
                    local ndl = math_abs(nx*lx + ny*ly + nz*lz)
                    shade = 0.28 * ibl_v + ndl * l_int * 0.26
                end
                local fa = math_min(1.0, m_fop * sc_f)
                local rr = math_min(1.0, m_fr * shade + er * emit_v) * fa
                local rg = math_min(1.0, m_fg * shade + eg * emit_v) * fa
                local rb = math_min(1.0, m_fb * shade + eb * emit_v) * fa
                local sx0, sy0, sz0 = project_pt(x0, y0, z0, cam_sync, world_sc, c_dist, focal)
                local sx1, sy1, sz1 = project_pt(x1, y1, z1, cam_sync, world_sc, c_dist, focal)
                local sx2, sy2, sz2 = project_pt(x2, y2, z2, cam_sync, world_sc, c_dist, focal)
                ftn = ftn + 1
                ftris[ftn] = { mesh_eye:order(sx0+sx1+sx2, sy0+sy1+sy2, sz0+sz1+sz2, cz), sx0, sy0, sz0, sx1, sy1, sz1, sx2, sy2, sz2, rr, rg, rb, fa }
            end
        end
        if ftn > 1 then tbl_sort(ftris, sort_asc_z1) end
        local tverts, tvn = {}, 0
        for i = 1, ftn do
            local tr = ftris[i]
            tverts[tvn+1] = { tr[2], tr[3], tr[4], tr[11], tr[12], tr[13], tr[14] }
            tverts[tvn+2] = { tr[5], tr[6], tr[7], tr[11], tr[12], tr[13], tr[14] }
            tverts[tvn+3] = { tr[8], tr[9], tr[10], tr[11], tr[12], tr[13], tr[14] }
            tvn = tvn + 3
        end
        if tvn >= 3 then obj.drawpoly(tverts, 3, 1.0) end
    end

    if m_eop > 1e-3 and n_tris > 0 then
        local seen, edges, en = {}, {}, 0
        for i = 1, #idx, 3 do
            local e0, e1, e2 = idx[i], idx[i+1], idx[i+2]
            local pairs_e = { e0, e1, e1, e2, e2, e0 }
            for k = 1, 6, 2 do
                local a, b = pairs_e[k], pairs_e[k+1]
                if a > b then a, b = b, a end
                local key = a * 1048576 + b
                if not seen[key] then seen[key] = true; en = en + 1; edges[en] = { a, b } end
            end
        end
        local everts, evn = {}, 0
        local hw_e = m_ew * 0.5
        for ei = 1, en do
            local ord = m_shuf and hash01_m3(ei, 29) or ((ei - 1) / math_max(en - 1, 1))
            local lp = math_max(0.0, math_min(1.0, (prog_abs - ord * m_delay) / span))
            if is_rev then lp = 1.0 - lp end
            if lp > 1e-3 then
                local e = edges[ei]
                local b0, b1 = e[1]*3, e[2]*3
                local x0, y0, z0 = project_pt(mv[b0+1], mv[b0+2], mv[b0+3], cam_sync, world_sc, c_dist, focal)
                local x1, y1, z1 = project_pt(mv[b1+1], mv[b1+2], mv[b1+3], cam_sync, world_sc, c_dist, focal)
                local ex1 = x0 + (x1 - x0) * lp
                local ey1 = y0 + (y1 - y0) * lp
                local ez1 = z0 + (z1 - z0) * lp
                local ea = math_min(1.0, m_eop * math_min(1.0, lp * 2.0))
                evn = push_seg_3d(everts, evn, x0, y0, z0, ex1, ey1, ez1, hw_e, m_er * ea, m_eg * ea, m_eb * ea, ea, cam_sync)
            end
        end
        if evn >= 4 then obj.drawpoly(everts, 4, 1.0) end
    end

    if m_vop > 1e-3 and nv_tot > 0 then
        local vverts, vvn = {}, 0
        for vi = 1, nv_tot do
            local ord = m_shuf and hash01_m3(vi, 53) or ((vi - 1) / math_max(nv_tot - 1, 1))
            local lp = math_max(0.0, math_min(1.0, (prog_abs - ord * m_delay) / span))
            if is_rev then lp = 1.0 - lp end
            if lp > 1e-3 then
                local b = (vi - 1) * 3
                local sx, sy, sz = project_pt(mv[b+1], mv[b+2], mv[b+3], cam_sync, world_sc, c_dist, focal)
                local r = math_max(0.6, m_vs * 0.5 * lp)
                local va = math_min(1.0, m_vop * lp)
                local pr, pg, pb = m_vr * va, m_vg * va, m_vb * va
                vverts[vvn+1] = { sx - r, sy - r, sz, pr, pg, pb, va }
                vverts[vvn+2] = { sx + r, sy - r, sz, pr, pg, pb, va }
                vverts[vvn+3] = { sx + r, sy + r, sz, pr, pg, pb, va }
                vverts[vvn+4] = { sx - r, sy + r, sz, pr, pg, pb, va }
                vvn = vvn + 4
            end
        end
        if vvn >= 4 then obj.drawpoly(vverts, 4, 1.0) end
    end
end

function M.run_model(obj, P, emit_shader)
    local B = get_aul2box(obj)
    obj = B and B.bind and B.bind(obj) or obj
    local _abpx = B and B.render and B.render.pixel or function(o, ...) return o.pixelshader(...) end

    local ease_mode = P.ease_mode == 4 and 1 or P.ease_mode
    local ease_id = P.ease_mode == 4 and P.ease_pick or P.ease_id
    local motion_time = obj.time
    local obj_prog = P.obj_prog
    local custom_ease = ease_mode and ease_mode ~= 0
    if custom_ease and B then
        if P.render_style ~= 4 or P.timing_scope ~= 2 then
            motion_time = B.motion_time(obj, ease_mode, ease_id, P.ease_slot, P.ease_x1, P.ease_y1, P.ease_x2, P.ease_y2)
        end
        if P.render_style == 4 and P.timing_scope ~= 1 then
            obj_prog = B.motion_ease(obj, math_abs(obj_prog) * 0.01, ease_mode, ease_id, P.ease_slot, P.ease_x1, P.ease_y1, P.ease_x2, P.ease_y2) * (obj_prog < 0 and -100 or 100)
        end
    end

    local rot_y = P.rot_y
    if B and B.frame_audio_level and P.audio_signal and P.audio_signal ~= 0 then
        rot_y = safe_clamp(rot_y, -3600, 3600, 0) + B.frame_audio_level(obj, P.audio_signal) * safe_clamp(P.audio_spin, -360, 360, 30)
    end

    local rstyle = math_floor(safe_clamp(P.render_style, 0, 4, 0))
    local cam_sync, mesh_eye = B.host_mesh_view(obj, P.sync_cam)
    local t_now = safe_clamp(motion_time, 0.0, 1e6, 0.0)
    local sgfx = (B and B.core and B.core())
        or (obj and raw_type(obj.module) == "function" and select(2, pcall(obj.module, "aul2box_core"))) or nil

    local verts, idx, pose = build_model_geometry(P, B, sgfx, rstyle, t_now, rot_y)
    if idx and #idx == 0 then obj.clearbuffer("object", 1, 1); return end

    local out_w = math_floor(safe_clamp(P.res_w, 64, 2048, 512))
    local out_h = math_floor(safe_clamp(P.res_h, 64, 2048, 512))
    local ar, ag, ab = unpack_rgb01(P.mat_albedo)
    local light_col = P.light_col
    local lr_s, lg_s, lb_s = unpack_rgb01(light_col)
    local er, eg, eb = unpack_rgb01(P.mat_emit_col)
    local emit_v = safe_clamp(P.mat_emit, 0.0, 5.0, 0.0)
    local light_az, light_el = P.light_az, P.light_el
    local az, el = safe_clamp(light_az, -180.0, 180.0, 38.0) * DEG2RAD, safe_clamp(light_el, -89.0, 89.0, 48.0) * DEG2RAD
    local lx, ly, lz = math_cos(el)*math_sin(az), math_sin(el), math_cos(el)*math_cos(az)
    local l_int = safe_clamp(P.light_int, 0.0, 20.0, 4.5)
    lx, ly, lz, az, el, light_az, light_el, lr_s, lg_s, lb_s, light_col, l_int =
        resolve_light_bus(obj, lx, ly, lz, az, el, light_az, light_el, lr_s, lg_s, lb_s, light_col, l_int)
    local ibl_v = safe_clamp(P.ibl_int, 0.0, 5.0, 0.85)
    local c_dist = safe_clamp(P.cam_dist, 1.2, 20.0, 4.2)
    local c_fov = safe_clamp(P.cam_fov, 15.0, 120.0, 42.0)

    if rstyle == 0 and B and B.draw_mesh_pbr then
        if B.draw_mesh_pbr(obj, verts, idx, {
            pose = 1, qx = pose.qx, qy = pose.qy, qz = pose.qz, qw = pose.qw, sx = pose.sx, sy = pose.sy, sz = pose.sz,
            sheen = P.mat_sheen, bump = P.mat_bump,
            width = out_w, height = out_h, cam_scale = out_h * 0.32,
            host_mesh = cam_sync, cam_dist = c_dist, cam_fov = c_fov, ground_y = cam_sync and -1.35 or -1.55,
            opaque_background = P.bg_trans == 0 or P.bg_trans == false,
            agx_punchy = not cam_sync and safe_clamp(P.agx_punchy, 0, 1, 0.35) or 0,
            albedo_hex = P.mat_albedo, metallic = P.mat_metallic, roughness = P.mat_rough,
            anisotropy = P.mat_aniso, clearcoat = P.mat_clearcoat, iridescence = P.mat_irid, film_nm = P.mat_film_nm,
            emit_hex = P.mat_emit_col, emissive_boost = emit_v,
            key_azim = 90 - light_az, key_elev = light_el, key_intensity = l_int, key_hex = light_col,
            ibl_intensity = ibl_v, cast_shadows = P.cast_shadow == 1 or P.cast_shadow == true,
            rim_intensity = P.rim_int, rim_hex = P.rim_col, ground_plane = P.show_floor == 1 or P.show_floor == true,
            tonemap = ((P.tonemap or 0) + 1) % 5, exposure_ev = P.exposure,
        }) then return end
    end

    for i = 1, #verts, 3 do
        verts[i], verts[i+1], verts[i+2] = quat_rot(pose.qw, pose.qx, pose.qy, pose.qz,
            verts[i]*pose.sx, verts[i+1]*pose.sy, verts[i+2]*pose.sz)
    end

    if rstyle == 0 and (not cam_sync) and sgfx and raw_type(sgfx.pbr_scene_create) == "function" and raw_type(sgfx.pbr_render) == "function" then
        local rr_s, rg_s, rb_s = unpack_rgb01(P.rim_col)
        local tm_sel = math_floor(safe_clamp(P.tonemap, 0, 4, 0))
        local tm_mode, punchy = 0, safe_clamp(P.agx_punchy, 0.0, 1.0, 0.35)
        if tm_sel == 1 then tm_mode, punchy = 0, 1.0
        elseif tm_sel == 2 then tm_mode, punchy = 1, 0.0
        elseif tm_sel == 3 then tm_mode, punchy = 2, 0.0
        elseif tm_sel == 4 then tm_mode, punchy = 3, 0.0 end
        if render_sgfx_pbr(obj, _abpx, sgfx, verts, idx, {
            out_w = out_w, out_h = out_h, c_dist = c_dist, c_fov = c_fov,
            lx = lx, ly = ly, lz = lz, light_mul = 5.0, light_range = 12.0,
            lr_s = lr_s, lg_s = lg_s, lb_s = lb_s, l_int = l_int,
            cast_shadow = (P.cast_shadow ~= 0),
            rim_v = safe_clamp(P.rim_int, 0.0, 10.0, 0.0), rr_s = rr_s, rg_s = rg_s, rb_s = rb_s,
            ibl_v = ibl_v, ar = ar, ag = ag, ab = ab,
            metal_v = safe_clamp(P.mat_metallic, 0, 1, 0.25), rough_v = safe_clamp(P.mat_rough, 0.045, 1, 0.32),
            aniso_v = safe_clamp(P.mat_aniso, -0.95, 0.95, 0.0), cc_v = safe_clamp(P.mat_clearcoat, 0, 1, 0.15),
            sheen_v = safe_clamp(P.mat_sheen, 0.0, 1.0, 0.0), irid_v = safe_clamp(P.mat_irid, 0, 1, 0.0),
            film_v = safe_clamp(P.mat_film_nm, 50, 1500, 420.0), bump_v = safe_clamp(P.mat_bump, 0.0, 3.0, 0.0),
            use_floor = (P.show_floor ~= 0 and P.show_floor ~= false),
            tm_mode = tm_mode, punchy = punchy, exp_v = safe_clamp(P.exposure, -4, 4, 0.0),
            bg_a = (P.bg_trans ~= 0) and 0.0 or 1.0,
            emit_v = emit_v, er = er, eg = eg, eb = eb, emit_shader = emit_shader or "m3d_emit_model",
        }) then return end
    end

    obj.load("figure", "四角形", 0xffffff, 4)
    local focal = (out_h * 0.5) / math_tan(c_fov * 0.5 * DEG2RAD)
    local world_sc = out_h * 0.32
    local metal = safe_clamp(P.mat_metallic, 0.0, 1.0, 0.25)
    local rough = safe_clamp(P.mat_rough, 0.05, 1.0, 0.32)
    local spec_pow = math_max(2.0, (2.0 / (rough * rough)) - 2.0)

    if rstyle == 4 then
        return draw_model_progressive(obj, verts, idx, P, obj_prog, custom_ease, t_now,
            cam_sync, mesh_eye, world_sc, c_dist, focal, lx, ly, lz, l_int, ibl_v, er, eg, eb, emit_v)
    elseif rstyle == 1 then
        draw_wireframe(obj, verts, idx, out_w, ar, ag, ab, er, eg, eb, emit_v, cam_sync, world_sc, c_dist, focal)
        return
    elseif rstyle == 2 then
        local pr_sz = math_max(1.2, out_w * 0.0045)
        local wr, wg, wb = math_min(1.0, ar + er*emit_v), math_min(1.0, ag + eg*emit_v), math_min(1.0, ab + eb*emit_v)
        local pverts, pn = {}, 0
        for i = 1, #verts, 3 do
            local sx, sy, sz = project_pt(verts[i], verts[i+1], verts[i+2], cam_sync, world_sc, c_dist, focal)
            pverts[pn+1] = { sx - pr_sz, sy - pr_sz, sz, wr, wg, wb, 1.0 }
            pverts[pn+2] = { sx + pr_sz, sy - pr_sz, sz, wr, wg, wb, 1.0 }
            pverts[pn+3] = { sx + pr_sz, sy + pr_sz, sz, wr, wg, wb, 1.0 }
            pverts[pn+4] = { sx - pr_sz, sy + pr_sz, sz, wr, wg, wb, 1.0 }
            pn = pn + 4
        end
        if pn >= 4 then obj.drawpoly(pverts, 4, 1.0) end
        return
    end

    draw_shaded_tris(obj, verts, idx, {
        is_sil = (rstyle == 3), cam_sync = cam_sync, mesh_eye = mesh_eye,
        world_sc = world_sc, c_dist = c_dist, focal = focal,
        ar = ar, ag = ag, ab = ab, lr_s = lr_s, lg_s = lg_s, lb_s = lb_s,
        er = er, eg = eg, eb = eb, emit_v = emit_v,
        lx = lx, ly = ly, lz = lz, l_int = l_int, ibl_v = ibl_v, metal = metal, spec_pow = spec_pow,
    })
end

-- ============================================================================
-- 2. @基本3D立体 / @立体モデル (family_mode == 1)
-- ============================================================================

local function render_sdf_raymarch(obj, B, _abpx, P, motion_time, rot_x, rot_y, mat_metallic, mat_rough, mat_irid, mat_film_nm, light_az, light_el, tonemap, exposure, bg_trans)
    local _, _, _, _, _, laz, lel = resolve_light_bus(obj, 0, 0, 1, 0, 0, light_az, light_el, 1, 1, 1, 0xffffff, 1)
    light_az, light_el = laz, lel
    local sw = math_floor(safe_clamp(P.res_w, 64, 3840, 1280))
    local sh = math_floor(safe_clamp(P.res_h, 64, 2160, 720))
    obj.setoption("drawtarget", "tempbuffer", sw, sh)
    obj.clearbuffer("tempbuffer", sw, sh)
    obj.copybuffer("object", "tempbuffer")
    obj.setoption("drawtarget", "framebuffer")
    local t_s = safe_clamp(motion_time, 0.0, 1e6, 0.0)
    local dist_override = safe_clamp(P.sdf_cam_dist, 0, 14.0, 0)
    local fov_override = safe_clamp(P.sdf_cam_fov, 0, 110.0, 0)
    local dist_s = safe_clamp(dist_override > 0 and dist_override or P.cam_dist, 1.5, 14.0, 4.2)
    local fov_s = safe_clamp(fov_override > 0 and fov_override or P.cam_fov, 20.0, 110.0, 45.0)
    local yaw = (safe_clamp(rot_y, -3600.0, 3600.0, 25.0) + safe_clamp(P.auto_spin, -720.0, 720.0, 18.0) * t_s) * DEG2RAD
    local pit = safe_clamp(rot_x, -75.0, 75.0, 14.0) * DEG2RAD
    local roll_rad = safe_clamp(P.rot_z, -3600.0, 3600.0, 0.0) * DEG2RAD
    local cx = dist_s * math_cos(pit) * math_sin(yaw)
    local cy = dist_s * math_sin(pit)
    local cz = dist_s * math_cos(pit) * math_cos(yaw)
    local exp_lin = safe_clamp(2.0 ^ safe_clamp(exposure, -4.0, 4.0, 0.2), 0.1, 4.0, 1.15)
    local tm_s = math_floor(safe_clamp(tonemap, 0, 3, 0))
    local tm_code = (tm_s == 0) and 1.0 or ((tm_s == 1) and 2.0 or ((tm_s == 2) and 0.0 or 3.0))
    local br_s, bg_s, bb_s = unpack_rgb01(P.mat_albedo)
    local ar_s, ag_s, ab_s = unpack_rgb01(P.mat_emit_col)
    local ok_rm = false
    if raw_type(obj.pixelshader) == "function" then
        ok_rm = pcall(_abpx, obj, "raymarch_csg@SDF_Raymarch3D@Aul2Box_Shader", "object", nil, {
            sw, sh, t_s * safe_clamp(P.sdf_speed, -4.0, 4.0, 1.0),
            math_floor(safe_clamp(P.sdf_preset, 0, 3, 0)),
            cx, cy, cz,
            0.0, 0.0, 0.0,
            fov_s,
            safe_clamp(P.sdf_blend_k, 0.02, 1.5, 0.45),
            safe_clamp(P.sdf_twist, -2.0, 2.0, 0.0),
            safe_clamp(P.sdf_rep, 1.8, 6.0, 2.8),
            safe_clamp(mat_metallic, 0.0, 1.0, 0.85),
            safe_clamp(mat_rough, 0.05, 1.0, 0.18),
            safe_clamp(mat_irid, 0.0, 1.0, 0.75),
            safe_clamp(mat_film_nm, 100.0, 1200.0, 480.0),
            safe_clamp(P.sdf_ior, 1.05, 2.4, 1.48),
            safe_clamp(P.sdf_glow, 0.0, 4.0, 0.45),
            safe_clamp(light_az, -180.0, 180.0, 45.0) * DEG2RAD,
            safe_clamp(light_el, -20.0, 89.0, 40.0) * DEG2RAD,
            exp_lin, tm_code,
            (bg_trans ~= 0 and bg_trans ~= false) and 1.0 or 0.0,
            br_s, bg_s, bb_s, ar_s, ag_s, ab_s, roll_rad
        }, "copy", "clamp")
    end
    if not ok_rm and B and raw_type(B.raymarch_3d) == "function" then
        B.raymarch_3d("object", {
            w = sw, h = sh,
            time           = t_s * safe_clamp(P.sdf_speed, -4.0, 4.0, 1.0),
            preset         = math_floor(safe_clamp(P.sdf_preset, 0, 3, 0)),
            cam_x = cx, cam_y = cy, cam_z = cz,
            tgt_x = 0.0, tgt_y = 0.0, tgt_z = 0.0,
            fov            = fov_s,
            blend_k        = safe_clamp(P.sdf_blend_k, 0.02, 1.5, 0.45),
            twist          = safe_clamp(P.sdf_twist, -2.0, 2.0, 0.0),
            repeat_span    = safe_clamp(P.sdf_rep, 1.8, 6.0, 2.8),
            metallic       = safe_clamp(mat_metallic, 0.0, 1.0, 0.85),
            roughness      = safe_clamp(mat_rough, 0.05, 1.0, 0.18),
            irid_weight    = safe_clamp(mat_irid, 0.0, 1.0, 0.75),
            irid_thick_nm  = safe_clamp(mat_film_nm, 100.0, 1200.0, 480.0),
            glass_ior      = safe_clamp(P.sdf_ior, 1.05, 2.4, 1.48),
            glow           = safe_clamp(P.sdf_glow, 0.0, 4.0, 0.45),
            light_azim_deg = safe_clamp(light_az, -180.0, 180.0, 45.0),
            light_elev_deg = safe_clamp(light_el, -20.0, 89.0, 40.0),
            exposure       = exp_lin,
            use_agx        = (tm_s <= 1),
            transparent_bg = (bg_trans ~= 0 and bg_trans ~= false),
            base_color     = math_floor(safe_clamp(P.mat_albedo, 0, 16777215, 0xd8e2f0)),
            accent_color   = math_floor(safe_clamp(P.mat_emit_col, 0, 16777215, 0x33ccff)),
        })
    end
end

function M.run_primitive(obj, P, emit_shader)
    local B = get_aul2box(obj)
    obj = B and B.bind and B.bind(obj) or obj
    local _abpx = B and B.render and B.render.pixel or function(o, ...) return o.pixelshader(...) end

    local ease_mode = P.ease_mode == 4 and 1 or P.ease_mode
    local ease_id = P.ease_mode == 4 and P.ease_pick or P.ease_id
    local motion_time = obj.time
    if ease_mode and ease_mode ~= 0 and B then
        motion_time = B.motion_time(obj, ease_mode, ease_id, P.ease_slot, P.ease_x1, P.ease_y1, P.ease_x2, P.ease_y2)
    end

    local rot_y = P.rot_y
    if B and B.frame_audio_level and P.audio_signal and P.audio_signal ~= 0 then
        rot_y = safe_clamp(rot_y, -3600, 3600, 0) + B.frame_audio_level(obj, P.audio_signal) * safe_clamp(P.audio_spin, -360, 360, 30)
    end

    local pk = math_floor(safe_clamp(P.prim_kind, 0, 10, 0))
    local cam3d_p, mesh_eye = B.host_mesh_view(obj, P.prim_cam3d)
    local mat_metallic, mat_rough, mat_irid, mat_film_nm = P.mat_metallic, P.mat_rough, P.mat_irid, P.mat_film_nm
    local light_az, light_el, tonemap, exposure, bg_trans = P.light_az, P.light_el, P.tonemap, P.exposure, P.bg_trans
    local rot_x, mat_emit, subdiv_lvl = P.rot_x, P.mat_emit, P.subdiv_lvl
    local wireframe = (P.wireframe == true or P.wireframe == 1) and 1 or 0
    if pk == 8 then
        if P.sdf_view == 1 or P.sdf_view == true then rot_x = cam3d_p and P.sdf_mesh_x or P.sdf_pitch end
        if P.sdf_override == 1 or P.sdf_override == true then
            mat_metallic, mat_rough = P.sdf_mat_metallic, P.sdf_mat_rough
            mat_irid, mat_film_nm = P.sdf_mat_irid, P.sdf_mat_film_nm
            light_az, light_el = P.sdf_light_az, P.sdf_light_el
            tonemap, exposure, bg_trans = P.sdf_tonemap, P.sdf_exposure, P.sdf_bg_trans
        end
        mat_emit, wireframe, subdiv_lvl = P.sdf_glow, 0, 0
    end
    if pk == 8 and not cam3d_p then
        return render_sdf_raymarch(obj, B, _abpx, P, motion_time, rot_x, rot_y,
            mat_metallic, mat_rough, mat_irid, mat_film_nm, light_az, light_el, tonemap, exposure, bg_trans)
    end

    local function make_primitive()
        local rad = safe_clamp(P.prim_rad, 0.1, 5.0, 1.15)
        local segs = math_floor(safe_clamp(P.prim_segs, 8, 64, 32))
        local rings = math_floor(safe_clamp(P.prim_rings, 6, 48, 20))
        local p_cut = safe_clamp(P.prim_cut, 0.0, 100.0, 42.0)
        local g_nx = math_floor(safe_clamp(P.cg_nx, 1, 12, 4))
        local g_ny = math_floor(safe_clamp(P.cg_ny, 1, 12, 4))
        local g_nz = math_floor(safe_clamp(P.cg_nz, 1, 12, 4))
        local g_sz = safe_clamp(P.cg_size, 0.05, 2.0, 0.28)
        local g_sp = safe_clamp(P.cg_spread, 0.1, 3.0, 0.55)
        if pk == 0 then
            return make_sphere(rad, segs, rings)
        elseif pk == 1 then
            return make_box(safe_clamp(P.cb_sx, 0.1, 5.0, 1.5), safe_clamp(P.cb_sy, 0.1, 5.0, 1.5), safe_clamp(P.cb_sz, 0.1, 5.0, 1.5))
        elseif pk == 2 then
            return make_torus(rad, safe_clamp(P.tr_minor, 0.05, 2.5, 0.36), segs, rings)
        elseif pk == 8 then
            return B.sdf_mesh(P.sdf_preset, motion_time * P.sdf_speed, P.sdf_blend_k, P.sdf_twist, P.sdf_rep)
        elseif pk == 9 then
            return make_rhombicuboctahedron(rad, p_cut, P.prim_frame)
        elseif pk == 10 then
            return make_cube_lattice(g_nx, g_ny, g_nz, g_sz, g_sp)
        else
            return make_platonic(pk - 3, rad)
        end
    end

    local c2r, c2g, c2b = unpack_rgb01(P.prim_c2)
    local c3r, c3g, c3b = unpack_rgb01(P.prim_c3)
    local sgfx = (B and B.core and B.core())
        or (obj and raw_type(obj.module) == "function" and select(2, pcall(obj.module, "aul2box_core"))) or nil
    local subdiv = math_floor(safe_clamp(subdiv_lvl, 0, 3, 0))
    local verts, idx, face_grp
    if pk == 8 then
        verts, idx, face_grp = make_primitive()
    else
        local key = {
            n = 15, "primitive", pk, P.prim_rad, P.prim_segs, P.prim_rings, P.prim_cut,
            P.cb_sx, P.cb_sy, P.cb_sz, P.tr_minor, P.cg_nx, P.cg_ny, P.cg_nz, P.cg_size, P.cg_spread
        }
        if pk == 9 then key.n, key[16] = 16, P.prim_frame end
        verts, idx, face_grp = B.mesh_template(key, make_primitive, sgfx, pk == 10 and 0 or subdiv)
    end

    local spin_y = safe_clamp(P.auto_spin, -720.0, 720.0, 30.0) * safe_clamp(motion_time, 0.0, 1e6, 0.0)
    local qw, qx, qy, qz = quat_from_euler_deg(B,
        safe_clamp(rot_x, -3600.0, 3600.0, 15.0),
        safe_clamp(rot_y, -3600.0, 3600.0, 0.0) + spin_y,
        safe_clamp(P.rot_z, -3600.0, 3600.0, 0.0))
    local out_w = math_floor(safe_clamp(P.res_w, 64, 3840, 512))
    local out_h = math_floor(safe_clamp(P.res_h, 64, 2160, 512))
    local ar, ag, ab = unpack_rgb01(P.mat_albedo)
    local light_col = P.light_col
    local lr_s, lg_s, lb_s = unpack_rgb01(light_col)
    local er, eg, eb = unpack_rgb01(P.mat_emit_col)
    local emit_v = safe_clamp(mat_emit, 0.0, 5.0, 0.0)
    local az, el = safe_clamp(light_az, -180.0, 180.0, 38.0) * DEG2RAD, safe_clamp(light_el, -89.0, 89.0, 48.0) * DEG2RAD
    local lx, ly, lz = math_cos(el)*math_sin(az), math_sin(el), math_cos(el)*math_cos(az)
    local l_int = safe_clamp(P.light_int, 0.0, 20.0, 4.5)
    lx, ly, lz, az, el, light_az, light_el, lr_s, lg_s, lb_s, light_col, l_int =
        resolve_light_bus(obj, lx, ly, lz, az, el, light_az, light_el, lr_s, lg_s, lb_s, light_col, l_int)
    local ibl_v = safe_clamp(P.ibl_int, 0.0, 5.0, 0.85)
    local c_dist = safe_clamp(P.cam_dist, 1.2, 20.0, 4.2)
    local c_fov = safe_clamp(P.cam_fov, 15.0, 120.0, 42.0)

    if wireframe == 0 and B and B.draw_mesh_pbr then
        if B.draw_mesh_pbr(obj, verts, idx, {
            width = out_w, height = out_h, cam_scale = out_h * 0.30,
            pose = 1, qx = qx, qy = qy, qz = qz, qw = qw, sx = 1, sy = 1, sz = 1,
            host_mesh = cam3d_p, cam_dist = c_dist, cam_fov = c_fov,
            opaque_background = bg_trans == 0 or bg_trans == false,
            albedo_hex = P.mat_albedo, metallic = mat_metallic, roughness = mat_rough,
            anisotropy = P.mat_aniso, clearcoat = P.mat_clearcoat, iridescence = mat_irid, film_nm = mat_film_nm,
            emit_hex = P.mat_emit_col, emissive_boost = emit_v,
            key_azim = 90 - light_az, key_elev = light_el, key_intensity = l_int, key_hex = light_col,
            ibl_intensity = ibl_v, cast_shadows = P.cast_shadow == 1 or P.cast_shadow == true,
            facet2 = P.prim_c2, facet3 = P.prim_c3, ground_plane = false,
            tonemap = ((tonemap or 0) + 1) % 5, exposure_ev = exposure,
        }, face_grp) then return end
    end

    for i = 1, #verts, 3 do
        verts[i], verts[i+1], verts[i+2] = quat_rot(qw, qx, qy, qz, verts[i], verts[i+1], verts[i+2])
    end

    if wireframe == 0 and (not cam3d_p) and sgfx and raw_type(sgfx.pbr_scene_create) == "function" and raw_type(sgfx.pbr_render) == "function" then
        local tm_sel = math_floor(safe_clamp(tonemap, 0, 3, 0))
        local tm_mode, punchy = 0, 0.0
        if tm_sel == 1 then tm_mode, punchy = 0, 1.0 elseif tm_sel == 2 then tm_mode = 1 elseif tm_sel == 3 then tm_mode = 2 end
        if render_sgfx_pbr(obj, _abpx, sgfx, verts, idx, {
            out_w = out_w, out_h = out_h, c_dist = c_dist, c_fov = c_fov,
            lx = lx, ly = ly, lz = lz, light_mul = 1.0, light_range = 10.0,
            lr_s = lr_s, lg_s = lg_s, lb_s = lb_s, l_int = l_int,
            cast_shadow = (P.cast_shadow ~= 0),
            ibl_v = ibl_v, ar = ar, ag = ag, ab = ab,
            face_grp = face_grp, c2r = c2r, c2g = c2g, c2b = c2b, c3r = c3r, c3g = c3g, c3b = c3b,
            metal_v = safe_clamp(mat_metallic, 0, 1, 0.25), rough_v = safe_clamp(mat_rough, 0.05, 1, 0.32),
            aniso_v = safe_clamp(P.mat_aniso, -0.95, 0.95, 0.0), cc_v = safe_clamp(P.mat_clearcoat, 0, 1, 0.15),
            sheen_v = 0.0, irid_v = safe_clamp(mat_irid, 0, 1, 0.0),
            film_v = safe_clamp(mat_film_nm, 50, 1500, 420.0), bump_v = 0.0,
            use_floor = false,
            tm_mode = tm_mode, punchy = punchy, exp_v = safe_clamp(exposure, -4, 4, 0.0),
            bg_a = (bg_trans ~= 0) and 0.0 or 1.0,
            emit_v = emit_v, er = er, eg = eg, eb = eb, emit_shader = emit_shader or "m3d_emit_prim",
        }) then return end
    end

    obj.load("figure", "四角形", 0xffffff, 4)
    local focal = (out_h * 0.5) / math_tan(c_fov * 0.5 * DEG2RAD)
    local world_sc = out_h * 0.30
    local metal = safe_clamp(mat_metallic, 0.0, 1.0, 0.25)
    local rough = safe_clamp(mat_rough, 0.05, 1.0, 0.32)
    local spec_pow = math_max(2.0, (2.0 / (rough * rough)) - 2.0)

    if wireframe ~= 0 then
        draw_wireframe(obj, verts, idx, out_w, ar, ag, ab, er, eg, eb, emit_v, cam3d_p, world_sc, c_dist, focal)
        return
    end

    draw_shaded_tris(obj, verts, idx, {
        face_grp = face_grp, c2r = c2r, c2g = c2g, c2b = c2b, c3r = c3r, c3g = c3g, c3b = c3b,
        is_sil = false, cam_sync = cam3d_p, mesh_eye = mesh_eye,
        world_sc = world_sc, c_dist = c_dist, focal = focal,
        ar = ar, ag = ag, ab = ab, lr_s = lr_s, lg_s = lg_s, lb_s = lb_s,
        er = er, eg = eg, eb = eb, emit_v = emit_v,
        lx = lx, ly = ly, lz = lz, l_int = l_int, ibl_v = ibl_v, metal = metal, spec_pow = spec_pow,
    })
end

M.make_box = make_box
M.make_pbr_cube = make_pbr_cube
M.make_sphere = make_sphere
M.make_pbr_torus = make_pbr_torus
M.make_torus = make_torus
M.make_icosa = make_icosa
M.make_platonic = make_platonic
M.make_rhombicuboctahedron = make_rhombicuboctahedron
M.make_cube_lattice = make_cube_lattice
M.load_obj_mesh = load_obj_mesh
M.load_pmd_mesh = load_pmd_mesh

return M

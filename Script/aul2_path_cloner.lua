-- aul2_path_cloner.lua — Aul2Box Unified Core Engine Track 1
-- PathBus v2 (3D Spline + Arc-Length LUT + Bishop RMF + Curvature)
-- Field93 (Universal 93 Spatial Influence Field + Modulator Weight Engine)
-- Cloner (Unified MoGraph/AE Cloner & Repeater Engine)
-- Zero global leaks! Uses _G._AUL2_BUS exclusively for cross-layer shared runtime bus.

local raw_type   = _G.type
local tonumber   = tonumber
local pcall      = pcall
local require    = require
local math_abs   = math.abs
local math_acos  = math.acos
local math_asin  = math.asin
local math_atan2 = math.atan2
local math_cos   = math.cos
local math_exp   = math.exp
local math_floor = math.floor
local math_huge  = math.huge
local math_max   = math.max
local math_min   = math.min
local math_pi    = math.pi
local math_sin   = math.sin
local math_sqrt  = math.sqrt
local tbl_sort   = table.sort

local PI           = math_pi
local TWO_PI       = 2.0 * math_pi
local HALF_PI      = 0.5 * math_pi
local DEG2RAD      = math_pi / 180.0
local RAD2DEG      = 180.0 / math_pi
local GOLDEN_ANGLE = math_pi * (3.0 - math_sqrt(5.0))
local U32_MOD      = 4294967296.0

local _bit_ok, _bit = pcall(require, "bit")
if not _bit_ok or raw_type(_bit) ~= "table" then _bit = nil end

local _ffi_ok, _ffi = pcall(require, "ffi")
if not _ffi_ok or raw_type(_ffi) ~= "table" then _ffi = nil end

-- ============================================================================
-- 0. Safe Math, Vector3, Quaternion, Philox PRNG & Bus Helpers
-- ============================================================================

local function safe_num(v, def)
    if raw_type(v) == "number" and v == v and v ~= math_huge and v ~= -math_huge then
        return v
    end
    local n = tonumber(v)
    if n and n == n and n ~= math_huge and n ~= -math_huge then
        return n
    end
    return def or 0.0
end

local function clamp(x, lo, hi)
    x = safe_num(x, lo)
    if x < lo then return lo end
    if x > hi then return hi end
    return x
end

local function saturate(x)
    x = safe_num(x, 0.0)
    if x <= 0.0 then return 0.0 end
    if x >= 1.0 then return 1.0 end
    return x
end

local function clamp_int(v, lo, hi, def)
    local n = math_floor(safe_num(v, def or lo) + 0.5)
    if n < lo then return lo end
    if n > hi then return hi end
    return n
end

local function smoothstep01(t)
    t = saturate(t)
    return t * t * (3.0 - 2.0 * t)
end

local function smootherstep01(t)
    t = saturate(t)
    return t * t * t * (t * (t * 6.0 - 15.0) + 10.0)
end

local function vec3_norm(x, y, z)
    x, y, z = safe_num(x, 0.0), safe_num(y, 0.0), safe_num(z, 0.0)
    local l2 = x * x + y * y + z * z
    if l2 <= 1e-24 then return 1.0, 0.0, 0.0 end
    local inv = 1.0 / math_sqrt(l2)
    return x * inv, y * inv, z * inv
end

local function vec3_cross(ax, ay, az, bx, by, bz)
    return ay * bz - az * by, az * bx - ax * bz, ax * by - ay * bx
end

local function quat_mul(w1, x1, y1, z1, w2, x2, y2, z2)
    return w1 * w2 - x1 * x2 - y1 * y2 - z1 * z2,
           w1 * x2 + x1 * w2 + y1 * z2 - z1 * y2,
           w1 * y2 - x1 * z2 + y1 * w2 + z1 * x2,
           w1 * z2 + x1 * y2 - y1 * x2 + z1 * w2
end

local function quat_rot(qw, qx, qy, qz, vx, vy, vz)
    local tx = 2.0 * (qy * vz - qz * vy)
    local ty = 2.0 * (qz * vx - qx * vz)
    local tz = 2.0 * (qx * vy - qy * vx)
    return vx + qw * tx + (qy * tz - qz * ty),
           vy + qw * ty + (qz * tx - qx * tz),
           vz + qw * tz + (qx * ty - qy * tx)
end

local function quat_from_euler_zyx_deg(rx, ry, rz)
    local hx = safe_num(rx, 0.0) * DEG2RAD * 0.5
    local hy = safe_num(ry, 0.0) * DEG2RAD * 0.5
    local hz = safe_num(rz, 0.0) * DEG2RAD * 0.5
    local cx, sx = math_cos(hx), math_sin(hx)
    local cy, sy = math_cos(hy), math_sin(hy)
    local cz, sz = math_cos(hz), math_sin(hz)
    return cx * cy * cz + sx * sy * sz,
           sx * cy * cz - cx * sy * sz,
           cx * sy * cz + sx * cy * sz,
           cx * cy * sz - sx * sy * cz
end

local function quat_to_euler_zyx_deg(w, x, y, z)
    local n2 = w * w + x * x + y * y + z * z
    if n2 > 1e-24 then
        local inv = 1.0 / math_sqrt(n2)
        w, x, y, z = w * inv, x * inv, y * inv, z * inv
    else
        return 0.0, 0.0, 0.0
    end
    local sinp = 2.0 * (w * y - z * x)
    local ry
    if sinp >= 1.0 then
        ry = HALF_PI
    elseif sinp <= -1.0 then
        ry = -HALF_PI
    else
        ry = math_asin(sinp)
    end
    local rx = math_atan2(2.0 * (w * x + y * z), 1.0 - 2.0 * (x * x + y * y))
    local rz = math_atan2(2.0 * (w * z + x * y), 1.0 - 2.0 * (y * y + z * z))
    return rx * RAD2DEG, ry * RAD2DEG, rz * RAD2DEG
end

local function quat_from_axis_angle(ax, ay, az, rad)
    ax, ay, az = vec3_norm(ax, ay, az)
    local h = safe_num(rad, 0.0) * 0.5
    local s = math_sin(h)
    return math_cos(h), ax * s, ay * s, az * s
end

-- Convert orthonormal right-handed basis (X=tangent, Y=normal, Z=binormal) to ZYX Euler degrees
local function basis_to_euler_zyx_deg(xx, xy, xz, yx, yy, yz, zx, zy, zz)
    -- Rotation matrix columns: col0=(xx,xy,xz), col1=(yx,yy,yz), col2=(zx,zy,zz)
    -- For R = Rz * Ry * Rx:
    -- R[2][0] = -sin(ry) -> xz = -sin(ry)
    local sy = clamp(-xz, -1.0, 1.0)
    local ry = math_asin(sy)
    local cy = math_cos(ry)
    local rx, rz
    if math_abs(cy) > 1e-5 then
        rx = math_atan2(yz, zz)
        rz = math_atan2(xy, xx)
    else
        rx = math_atan2(-zy, yy)
        rz = 0.0
    end
    return rx * RAD2DEG, ry * RAD2DEG, rz * RAD2DEG
end

local function quat_shortest_arc(ax, ay, az, bx, by, bz)
    ax, ay, az = vec3_norm(ax, ay, az)
    bx, by, bz = vec3_norm(bx, by, bz)
    local d = ax * bx + ay * by + az * bz
    if d < -0.999999 then
        local ox, oy, oz
        if math_abs(ax) < 0.9 then
            ox, oy, oz = 0.0, az, -ay
        else
            ox, oy, oz = -az, 0.0, ax
        end
        ox, oy, oz = vec3_norm(ox, oy, oz)
        return 0.0, ox, oy, oz
    end
    local cx, cy, cz = vec3_cross(ax, ay, az, bx, by, bz)
    local qw = 1.0 + d
    local inv = 1.0 / math_sqrt(qw * qw + cx * cx + cy * cy + cz * cz)
    return qw * inv, cx * inv, cy * inv, cz * inv
end

-- Lazy aul2box & aul2box_core lookup (avoids cyclic requires and never leaks globals)
local function get_aul2box()
    local loaded = package and package.loaded and package.loaded.aul2box
    if raw_type(loaded) == "table" then return loaded end
    if loaded == true then return nil end
    if raw_type(require) == "function" then
        local ok, mod = pcall(require, "aul2box")
        if ok and raw_type(mod) == "table" then return mod end
    end
    return nil
end

local function resolve_core(obj)
    if raw_type(obj) == "table" and raw_type(obj.module) == "function" then
        local ok, core = pcall(obj.module, "aul2box_core")
        if ok and raw_type(core) == "table" then return core end
    end
    local B = get_aul2box()
    if B and raw_type(B.core) == "function" then
        local ok, core = pcall(B.core)
        if ok and raw_type(core) == "table" then return core end
    end
    return nil
end

local function ensure_bus()
    local g = _G._AUL2_BUS
    if raw_type(g) ~= "table" then
        g = {}
        _G._AUL2_BUS = g
    end
    return g
end

local function ensure_bus_sub(name)
    local g = ensure_bus()
    local sub = g[name]
    if raw_type(sub) ~= "table" then
        sub = {}
        g[name] = sub
    end
    return sub
end

local function make_stamp(obj)
    if raw_type(obj) ~= "table" then
        return { scene_id = 0, origin_frame = 0, frame = 0, rendering_id = 0, reference = false }
    end
    local info = obj.getinfo
    local rid = 0
    local ref = false
    if raw_type(info) == "function" then
        local ok1, r1 = pcall(info, "rendering_id")
        if ok1 and raw_type(r1) == "number" then rid = r1 end
        local ok2, r2 = pcall(info, "reference_frame")
        if ok2 and r2 == true then ref = true end
    end
    local frame = math_floor(safe_num(obj.frame, 0.0) + 0.5)
    local oframe = math_floor(safe_num(obj.originframe, safe_num(obj.frame_s, 0.0) + frame) + 0.5)
    return {
        scene_id     = math_floor(safe_num(obj.scene_id, 0.0) + 0.5),
        origin_frame = oframe,
        frame        = frame,
        rendering_id = rid,
        reference    = ref,
    }
end

-- Deterministic Philox 4x32-10 PRNG (pure Lua fallback + B.philox4x32 fast path)
local function to_u32(x)
    x = math_floor(safe_num(x, 0.0)) % U32_MOD
    if x < 0 then x = x + U32_MOD end
    return x
end

local function mul32_lohi(a, b)
    a, b = to_u32(a), to_u32(b)
    local a_lo = a % 65536
    local a_hi = (a - a_lo) / 65536
    local b_lo = b % 65536
    local b_hi = (b - b_lo) / 65536
    local p0 = a_lo * b_lo
    local p1 = a_lo * b_hi + a_hi * b_lo
    local p2 = a_hi * b_hi
    local p1_lo = p1 % 65536
    local p1_hi = (p1 - p1_lo) / 65536
    local lo = p0 + p1_lo * 65536
    local carry = math_floor(lo / U32_MOD)
    lo = lo - carry * U32_MOD
    local hi = (p2 + p1_hi + carry) % U32_MOD
    return lo, hi
end

local function bxor32(a, b)
    if _bit then
        local v = _bit.bxor(a, b)
        if v < 0 then v = v + U32_MOD end
        return v
    end
    a, b = to_u32(a), to_u32(b)
    local r, p = 0, 1
    while a > 0 or b > 0 do
        local ra, rb = a % 2, b % 2
        if ra ~= rb then r = r + p end
        a = (a - ra) * 0.5
        b = (b - rb) * 0.5
        p = p * 2
    end
    return r
end

local function philox4x32_floats(c0, c1, c2, c3, k0, k1)
    local B = get_aul2box()
    if B and raw_type(B.philox4x32) == "function" then
        local r0, r1, r2, r3 = B.philox4x32(c0, c1, c2, c3, k0, k1)
        if raw_type(r0) == "number" and raw_type(r1) == "number"
            and raw_type(r2) == "number" and raw_type(r3) == "number"
            and r0 == r0 and r1 == r1 and r2 == r2 and r3 == r3 then
            if r0 >= 0.0 and r0 <= 1.0 and r1 >= 0.0 and r1 <= 1.0
                and r2 >= 0.0 and r2 <= 1.0 and r3 >= 0.0 and r3 <= 1.0
                and (r0 ~= math_floor(r0) or r1 ~= math_floor(r1)
                    or r2 ~= math_floor(r2) or r3 ~= math_floor(r3)
                    or (r0 == 0.0 and r1 == 0.0 and r2 == 0.0 and r3 == 0.0)) then
                return r0, r1, r2, r3
            end
            local inv = 1.0 / U32_MOD
            return to_u32(r0) * inv, to_u32(r1) * inv, to_u32(r2) * inv, to_u32(r3) * inv
        end
    end
    local x0, x1, x2, x3 = to_u32(c0), to_u32(c1), to_u32(c2), to_u32(c3)
    local key0, key1 = to_u32(k0), to_u32(k1)
    local M0, M1 = 0xD2511F53, 0xCD9E8D57
    local W0, W1 = 0x9E3779B9, 0xBB67AE85
    for _ = 1, 7 do
        local lo0, hi0 = mul32_lohi(M0, x0)
        local lo1, hi1 = mul32_lohi(M1, x2)
        local nx0 = bxor32(bxor32(hi1, x1), key0)
        local nx1 = lo1
        local nx2 = bxor32(bxor32(hi0, x3), key1)
        local nx3 = lo0
        x0, x1, x2, x3 = nx0, nx1, nx2, nx3
        key0 = (key0 + W0) % U32_MOD
        key1 = (key1 + W1) % U32_MOD
    end
    local inv = 1.0 / U32_MOD
    return x0 * inv, x1 * inv, x2 * inv, x3 * inv
end

-- ============================================================================
-- 1. Analytical Easing & 2nd-Order Spring Evaluator (0..50)
-- ============================================================================

local function eval_spring_step(t, omega, zeta)
    t = safe_num(t, 0.0)
    if t <= 0.0 then return 0.0 end
    omega = math_max(safe_num(omega, 12.0), 1e-4)
    zeta = clamp(safe_num(zeta, 0.55), 0.05, 4.0)
    local wnt = omega * t
    if zeta < 0.999 then
        local sq = math_sqrt(1.0 - zeta * zeta)
        local wd = omega * sq
        local e = math_exp(-zeta * wnt)
        return 1.0 - e * (math_cos(wd * t) + (zeta / sq) * math_sin(wd * t))
    elseif zeta <= 1.001 then
        local e = math_exp(-wnt)
        return 1.0 - e * (1.0 + wnt)
    else
        local sq = math_sqrt(zeta * zeta - 1.0)
        local r1 = -omega * (zeta - sq)
        local r2 = -omega * (zeta + sq)
        local e1 = math_exp(r1 * t)
        local e2 = math_exp(r2 * t)
        return 1.0 - (r2 * e1 - r1 * e2) / (r2 - r1)
    end
end

local function pure_ease_eval(id, t)
    id = clamp_int(id, 0, 50, 1)
    t = saturate(t)
    if id == 0 then return (t >= 1.0) and 1.0 or 0.0 end
    if id == 1 then return t end
    if id == 42 then return smoothstep01(t) end
    if id == 43 then return smootherstep01(t) end
    if id == 44 then return 1.0 - eval_spring_step(1.0 - t, 14.0, 0.45) end
    if id == 45 then return eval_spring_step(t, 14.0, 0.45) end
    if id == 46 then
        if t < 0.5 then return 0.5 * (1.0 - eval_spring_step(1.0 - t * 2.0, 14.0, 0.5)) end
        return 0.5 + 0.5 * eval_spring_step(t * 2.0 - 1.0, 14.0, 0.5)
    end
    if id == 47 then
        if t < 0.5 then return 0.5 * eval_spring_step(t * 2.0, 14.0, 0.5) end
        return 0.5 + 0.5 * (1.0 - eval_spring_step(2.0 - t * 2.0, 14.0, 0.5))
    end
    if id == 48 then return eval_spring_step(t, 12.0, 1.0) end
    if id == 49 then return t * t * (2.26 - 1.26 * t) end
    if id == 50 then local u = 1.0 - t; return 1.0 - u * u * (2.26 - 1.26 * u) end

    -- Standard Penner families 2..41 (each family has 4 variants: In, Out, InOut, OutIn)
    local fam = math_floor((id - 2) / 4)
    local var = (id - 2) % 4
    local function base_in(u)
        if fam == 0 then return u * u
        elseif fam == 1 then return u * u * u
        elseif fam == 2 then return u * u * u * u
        elseif fam == 3 then return u * u * u * u * u
        elseif fam == 4 then return 1.0 - math_cos(u * HALF_PI)
        elseif fam == 5 then return (u <= 0.0) and 0.0 or (2.0 ^ (10.0 * (u - 1.0)))
        elseif fam == 6 then return 1.0 - math_sqrt(math_max(0.0, 1.0 - u * u))
        elseif fam == 7 then
            if u <= 0.0 or u >= 1.0 then return u end
            return -(2.0 ^ (10.0 * (u - 1.0))) * math_sin((u - 1.075) * TWO_PI / 0.3)
        elseif fam == 8 then
            local s = 1.70158
            return u * u * ((s + 1.0) * u - s)
        else
            -- Bounce In = 1 - Bounce Out(1 - u)
            local v = 1.0 - u
            local b
            if v < 1.0 / 2.75 then
                b = 7.5625 * v * v
            elseif v < 2.0 / 2.75 then
                v = v - 1.5 / 2.75; b = 7.5625 * v * v + 0.75
            elseif v < 2.5 / 2.75 then
                v = v - 2.25 / 2.75; b = 7.5625 * v * v + 0.9375
            else
                v = v - 2.625 / 2.75; b = 7.5625 * v * v + 0.984375
            end
            return 1.0 - b
        end
    end
    if var == 0 then return base_in(t)
    elseif var == 1 then return 1.0 - base_in(1.0 - t)
    elseif var == 2 then
        if t < 0.5 then return 0.5 * base_in(t * 2.0) end
        return 1.0 - 0.5 * base_in(2.0 - t * 2.0)
    else
        if t < 0.5 then return 0.5 * (1.0 - base_in(1.0 - t * 2.0)) end
        return 0.5 + 0.5 * base_in(t * 2.0 - 1.0)
    end
end

local function eval_ease(obj, t, ease_id)
    if ease_id == nil then return saturate(t) end
    local id = clamp_int(ease_id, 0, 50, 1)
    if id == 1 then return saturate(t) end
    local B = get_aul2box()
    if B then
        if raw_type(B.ease_eval) == "function" then
            local ok, v = pcall(B.ease_eval, id, t)
            if ok and raw_type(v) == "number" and v == v then return v end
        end
        if raw_type(B.motion_ease) == "function" then
            local ok, v = pcall(B.motion_ease, obj, t, 1, id)
            if ok and raw_type(v) == "number" and v == v then return v end
        end
    end
    return pure_ease_eval(id, t)
end

-- ============================================================================
-- 2. PathBus v2 — 3D Spline, Uniform Arc-Length LUT, Bishop RMF & Curvature
-- ============================================================================

local PathBus = {}

local function unpack_trs_frames(res, n)
    if raw_type(res) ~= "table" or #res < n then return nil end
    local frames = {}
    for i = 1, n do
        local f = res[i]
        if raw_type(f) ~= "table" or not f.t or not f.r or not f.s then return nil end
        frames[i] = {
            tx = safe_num(f.t[1], 1), ty = safe_num(f.t[2], 0), tz = safe_num(f.t[3], 0),
            nx = safe_num(f.r[1], 0), ny = safe_num(f.r[2], 1), nz = safe_num(f.r[3], 0),
            bx = safe_num(f.s[1], 0), by = safe_num(f.s[2], 0), bz = safe_num(f.s[3], 1),
        }
    end
    return frames
end

local function unpack_flat_rmf(res, n)
    if raw_type(res) ~= "table" or #res < n * 9 or raw_type(res[1]) ~= "number" then return nil end
    local frames = {}
    for i = 1, n do
        local b = (i - 1) * 9
        frames[i] = {
            tx = safe_num(res[b + 1], 1), ty = safe_num(res[b + 2], 0), tz = safe_num(res[b + 3], 0),
            nx = safe_num(res[b + 4], 0), ny = safe_num(res[b + 5], 1), nz = safe_num(res[b + 6], 0),
            bx = safe_num(res[b + 7], 0), by = safe_num(res[b + 8], 0), bz = safe_num(res[b + 9], 1),
        }
    end
    return frames
end

local function compute_bishop_frames(pts_xyz, closed, init_up, obj)
    local n = #pts_xyz
    if n == 0 then return {} end
    if n == 1 then
        return { { tx = 1.0, ty = 0.0, tz = 0.0, nx = 0.0, ny = 1.0, nz = 0.0, bx = 0.0, by = 0.0, bz = 1.0 } }
    end

    -- When a closed loop repeats its first vertex at the end, compute frames on the unique ring
    -- and copy frame[1] onto frame[n] for exact seam continuity.
    local repeated_seam = false
    local work_pts = pts_xyz
    if closed and n >= 3 then
        local p1, pn = pts_xyz[1], pts_xyz[n]
        local dx, dy, dz = pn[1] - p1[1], pn[2] - p1[2], pn[3] - p1[3]
        if dx * dx + dy * dy + dz * dz <= 1e-12 then
            repeated_seam = true
            work_pts = {}
            for i = 1, n - 1 do work_pts[i] = pts_xyz[i] end
        end
    end
    local wn = #work_pts

    -- 1. Try native aul2box_core rmf_bishop_frames for open curves (expects flat 3N + up xyz, returns 9N)
    local core = resolve_core(obj)
    if core and not closed then
        local fn = core.rmf_bishop_frames or core.rmf_bishop_frame
        if raw_type(fn) == "function" then
            local flat = {}
            for i = 1, wn do
                local p = work_pts[i]
                local b = (i - 1) * 3
                flat[b + 1], flat[b + 2], flat[b + 3] = p[1], p[2], p[3]
            end
            local ux, uy, uz = 0.0, 0.0, 1.0
            if raw_type(init_up) == "table" then
                ux, uy, uz = safe_num(init_up[1], 0.0), safe_num(init_up[2], 0.0), safe_num(init_up[3], 1.0)
            end
            local ok, res = pcall(fn, flat, ux, uy, uz)
            local frames = ok and (unpack_flat_rmf(res, wn) or unpack_trs_frames(res, wn)) or nil
            if frames then return frames end
        end
    end

    -- 2. Delegate to canonical Bishop RMF in aul2_lib/curves3d.lua via aul2box
    local B = get_aul2box()
    if B and raw_type(B.bishop_frame) == "function" then
        local up = (raw_type(init_up) == "table") and init_up or { 0.0, 0.0, 1.0 }
        local ok, res = pcall(B.bishop_frame, work_pts, closed == true, up)
        local frames = ok and unpack_trs_frames(res, wn) or nil
        if frames then
            if repeated_seam then
                local f1 = frames[1]
                frames[n] = { tx = f1.tx, ty = f1.ty, tz = f1.tz, nx = f1.nx, ny = f1.ny, nz = f1.nz, bx = f1.bx, by = f1.by, bz = f1.bz }
            end
            return frames
        end
    end

    -- 3. Minimal standalone orthonormal fallback (only if aul2box is unavailable)
    local frames = {}
    local ux, uy, uz = 0.0, 0.0, 1.0
    if raw_type(init_up) == "table" then
        ux, uy, uz = safe_num(init_up[1], 0.0), safe_num(init_up[2], 0.0), safe_num(init_up[3], 1.0)
    end
    for i = 1, wn do
        local p0 = work_pts[closed and ((i == 1) and wn or (i - 1)) or ((i == 1) and 1 or (i - 1))]
        local p1 = work_pts[closed and ((i == wn) and 1 or (i + 1)) or ((i == wn) and wn or (i + 1))]
        local tx, ty, tz = vec3_norm(p1[1] - p0[1], p1[2] - p0[2], p1[3] - p0[3])
        local rx, ry, rz = ux, uy, uz
        if math_abs(tx * rx + ty * ry + tz * rz) > 0.94 then
            rx, ry, rz = (math_abs(ty) < 0.9) and 0.0 or 1.0, (math_abs(ty) < 0.9) and 1.0 or 0.0, 0.0
        end
        local d = rx * tx + ry * ty + rz * tz
        local nx, ny, nz = vec3_norm(rx - d * tx, ry - d * ty, rz - d * tz)
        local bx, by, bz = vec3_norm(vec3_cross(tx, ty, tz, nx, ny, nz))
        frames[i] = { tx = tx, ty = ty, tz = tz, nx = nx, ny = ny, nz = nz, bx = bx, by = by, bz = bz }
    end
    if repeated_seam then
        local f1 = frames[1]
        frames[n] = { tx = f1.tx, ty = f1.ty, tz = f1.tz, nx = f1.nx, ny = f1.ny, nz = f1.nz, bx = f1.bx, by = f1.by, bz = f1.bz }
    end
    return frames
end

local function eval_centripetal_catmull(u, x0, y0, z0, x1, y1, z1, x2, y2, z2, x3, y3, z3)
    local function knot_dt(ax, ay, az, bx, by, bz)
        local d2 = (bx - ax) * (bx - ax) + (by - ay) * (by - ay) + (bz - az) * (bz - az)
        local dt = (d2 > 1e-18) and (d2 ^ 0.25) or 1e-4
        return dt
    end
    local dt0 = knot_dt(x0, y0, z0, x1, y1, z1)
    local dt1 = knot_dt(x1, y1, z1, x2, y2, z2)
    local dt2 = knot_dt(x2, y2, z2, x3, y3, z3)
    local t0 = 0.0
    local t1 = dt0
    local t2 = t1 + dt1
    local t3 = t2 + dt2
    local t = t1 + saturate(u) * (t2 - t1)

    local function lerp3(ax, ay, az, bx, by, bz, ta, tb, tt)
        local denom = tb - ta
        local f = (math_abs(denom) > 1e-12) and ((tt - ta) / denom) or 0.0
        return ax + (bx - ax) * f, ay + (by - ay) * f, az + (bz - az) * f
    end
    local a1x, a1y, a1z = lerp3(x0, y0, z0, x1, y1, z1, t0, t1, t)
    local a2x, a2y, a2z = lerp3(x1, y1, z1, x2, y2, z2, t1, t2, t)
    local a3x, a3y, a3z = lerp3(x2, y2, z2, x3, y3, z3, t2, t3, t)
    local b1x, b1y, b1z = lerp3(a1x, a1y, a1z, a2x, a2y, a2z, t0, t2, t)
    local b2x, b2y, b2z = lerp3(a2x, a2y, a2z, a3x, a3y, a3z, t1, t3, t)
    return lerp3(b1x, b1y, b1z, b2x, b2y, b2z, t1, t2, t)
end

local function normalize_ctrl_pts(ctrl_pts, opts)
    local out = {}
    if raw_type(ctrl_pts) ~= "table" then return out, false end
    local n = #ctrl_pts
    if n == 0 then return out, false end

    local is3d = opts and opts.is3d
    if (opts and opts.flat) or raw_type(ctrl_pts[1]) == "number" then
        local stride = (opts and opts.stride) or ((is3d == false) and 2 or 3)
        local count = math_floor(n / stride)
        local has_z = false
        for i = 1, count do
            local b = (i - 1) * stride
            local px = safe_num(ctrl_pts[b + 1], 0.0)
            local py = safe_num(ctrl_pts[b + 2], 0.0)
            local pz = (stride >= 3) and safe_num(ctrl_pts[b + 3], 0.0) or 0.0
            if math_abs(pz) > 1e-6 then has_z = true end
            out[i] = { px, py, pz }
        end
        return out, (is3d ~= nil) and (is3d == true) or has_z
    end

    local has_z = false
    for i = 1, n do
        local p = ctrl_pts[i]
        if raw_type(p) == "table" then
            local px = safe_num(p.x ~= nil and p.x or p[1], 0.0)
            local py = safe_num(p.y ~= nil and p.y or p[2], 0.0)
            local pz = safe_num(p.z ~= nil and p.z or p[3], 0.0)
            if math_abs(pz) > 1e-6 then has_z = true end
            out[#out + 1] = { px, py, pz }
        end
    end
    return out, (is3d ~= nil) and (is3d == true) or has_z
end

local function make_curve_evaluator(cpts, opts)
    local n = #cpts
    local closed = (opts and opts.closed == true) or false
    local ctype = opts and opts.curve_type or "catmull"
    if ctype == 0 then ctype = "catmull"
    elseif ctype == 1 then ctype = "bezier"
    elseif ctype == 2 or ctype == "linear" then ctype = "polyline"
    elseif ctype == 3 then ctype = "tcb"
    elseif ctype == 5 then ctype = "bezier_handles" end
    local has_handles = raw_type(opts) == "table" and (raw_type(opts.handles_in) == "table" or raw_type(opts.handles_out) == "table")
    if ctype == "bezier" and has_handles then ctype = "bezier_handles" end

    if n == 1 then
        local p = cpts[1]
        return function() return p[1], p[2], p[3] end
    end

    -- Try native aul2box_core spline_create / spline_eval_arclen for open Catmull-Rom / TCB curves
    local core = resolve_core(opts and opts.obj)
    local eval_sym = core and (core.spline_eval_arclen or core.spline_eval) or nil
    if core and not closed and raw_type(core.spline_create) == "function" and raw_type(eval_sym) == "function"
        and (ctype == "catmull" or ctype == "tcb") and n >= 2 then
        local flat = {}
        for i = 1, n do
            local b = (i - 1) * 3
            flat[b + 1], flat[b + 2], flat[b + 3] = cpts[i][1], cpts[i][2], cpts[i][3]
        end
        local kind_id = (ctype == "tcb") and 1 or 0
        local T_v = safe_num(opts and opts.tcb_t, 0.0)
        local C_v = safe_num(opts and opts.tcb_c, 0.0)
        local B_v = safe_num(opts and opts.tcb_b, 0.0)
        local ok_c, handle = pcall(core.spline_create, flat, kind_id, T_v, C_v, B_v)
        if ok_c and handle then
            local ok_t, tx, ty, tz = pcall(eval_sym, handle, 0.5)
            if ok_t and raw_type(tx) == "number" and tx == tx and raw_type(ty) == "number" and raw_type(tz) == "number" then
                return function(u)
                    local ok, x, y, z = pcall(eval_sym, handle, saturate(u))
                    if ok and raw_type(x) == "number" and x == x then
                        return x, safe_num(y, 0.0), safe_num(z, 0.0)
                    end
                    return cpts[1][1], cpts[1][2], cpts[1][3]
                end, function()
                    if raw_type(core.destroy) == "function" then pcall(core.destroy, handle) end
                end
            else
                if raw_type(core.destroy) == "function" then pcall(core.destroy, handle) end
            end
        end
    end

    local segs = closed and n or (n - 1)
    if ctype == "polyline" or n == 2 and not closed then
        return function(u)
            local s = saturate(u) * segs
            local i = math_max(0, math_min(segs - 1, math_floor(s)))
            local f = clamp(s - i, 0.0, 1.0)
            local p1 = cpts[i + 1]
            local p2 = cpts[closed and ((i + 1) % n + 1) or math_min(n, i + 2)]
            return p1[1] + (p2[1] - p1[1]) * f,
                   p1[2] + (p2[2] - p1[2]) * f,
                   p1[3] + (p2[3] - p1[3]) * f
        end
    elseif ctype == "bezier_handles" then
        local h_in = raw_type(opts and opts.handles_in) == "table" and opts.handles_in or nil
        local h_out = raw_type(opts and opts.handles_out) == "table" and opts.handles_out or nil
        local h_abs = (opts and opts.handles_absolute == true)
        local function getp(k)
            if closed then return cpts[((k - 1) % n) + 1] end
            if k < 1 then return cpts[1] end
            if k > n then return cpts[n] end
            return cpts[k]
        end
        local function read_h(tbl, idx)
            if not tbl then return nil end
            local h = tbl[idx]
            if raw_type(h) ~= "table" then return nil end
            return safe_num(h.x ~= nil and h.x or h[1], 0.0),
                   safe_num(h.y ~= nil and h.y or h[2], 0.0),
                   safe_num(h.z ~= nil and h.z or h[3], 0.0)
        end
        return function(u)
            local s = saturate(u) * segs
            local i = math_max(0, math_min(segs - 1, math_floor(s)))
            local f = clamp(s - i, 0.0, 1.0)
            local k1 = i + 1
            local k2 = closed and ((i + 1) % n + 1) or math_min(n, k1 + 1)
            local p1, p2 = cpts[k1], cpts[k2]
            local h1x, h1y, h1z
            local ox, oy, oz = read_h(h_out, k1)
            if ox ~= nil then
                if h_abs then h1x, h1y, h1z = ox, oy, oz
                else h1x, h1y, h1z = p1[1] + ox, p1[2] + oy, p1[3] + oz end
            else
                local p0 = getp(k1 - 1)
                h1x, h1y, h1z = p1[1] + (p2[1] - p0[1]) / 6.0, p1[2] + (p2[2] - p0[2]) / 6.0, p1[3] + (p2[3] - p0[3]) / 6.0
            end
            local h2x, h2y, h2z
            local ix, iy, iz = read_h(h_in, k2)
            if ix ~= nil then
                if h_abs then h2x, h2y, h2z = ix, iy, iz
                else h2x, h2y, h2z = p2[1] + ix, p2[2] + iy, p2[3] + iz end
            else
                local p3 = getp(k2 + 1)
                h2x, h2y, h2z = p2[1] - (p3[1] - p1[1]) / 6.0, p2[2] - (p3[2] - p1[2]) / 6.0, p2[3] - (p3[3] - p1[3]) / 6.0
            end
            local om = 1.0 - f
            local b0, b1, b2, b3 = om * om * om, 3.0 * om * om * f, 3.0 * om * f * f, f * f * f
            return b0 * p1[1] + b1 * h1x + b2 * h2x + b3 * p2[1],
                   b0 * p1[2] + b1 * h1y + b2 * h2y + b3 * p2[2],
                   b0 * p1[3] + b1 * h1z + b2 * h2z + b3 * p2[3]
        end
    elseif ctype == "bezier" then
        if n == 4 and not closed then
            local p0, p1, p2, p3 = cpts[1], cpts[2], cpts[3], cpts[4]
            return function(u)
                u = saturate(u)
                local om = 1.0 - u
                local b0, b1, b2, b3 = om * om * om, 3.0 * om * om * u, 3.0 * om * u * u, u * u * u
                return b0 * p0[1] + b1 * p1[1] + b2 * p2[1] + b3 * p3[1],
                       b0 * p0[2] + b1 * p1[2] + b2 * p2[2] + b3 * p3[2],
                       b0 * p0[3] + b1 * p1[3] + b2 * p2[3] + b3 * p3[3]
            end
        elseif n == 3 and not closed then
            local p0, p1, p2 = cpts[1], cpts[2], cpts[3]
            return function(u)
                u = saturate(u)
                local om = 1.0 - u
                local b0, b1, b2 = om * om, 2.0 * om * u, u * u
                return b0 * p0[1] + b1 * p1[1] + b2 * p2[1],
                       b0 * p0[2] + b1 * p1[2] + b2 * p2[2],
                       b0 * p0[3] + b1 * p1[3] + b2 * p2[3]
            end
        else
            local function getp(k)
                if closed then return cpts[((k - 1) % n) + 1] end
                if k < 1 then return cpts[1] end
                if k > n then return cpts[n] end
                return cpts[k]
            end
            return function(u)
                local s = saturate(u) * segs
                local i = math_max(0, math_min(segs - 1, math_floor(s)))
                local f = clamp(s - i, 0.0, 1.0)
                local p0, p1, p2, p3 = getp(i), getp(i + 1), getp(i + 2), getp(i + 3)
                local h1x, h1y, h1z = p1[1] + (p2[1] - p0[1]) / 6.0, p1[2] + (p2[2] - p0[2]) / 6.0, p1[3] + (p2[3] - p0[3]) / 6.0
                local h2x, h2y, h2z = p2[1] - (p3[1] - p1[1]) / 6.0, p2[2] - (p3[2] - p1[2]) / 6.0, p2[3] - (p3[3] - p1[3]) / 6.0
                local om = 1.0 - f
                local b0, b1, b2, b3 = om * om * om, 3.0 * om * om * f, 3.0 * om * f * f, f * f * f
                return b0 * p1[1] + b1 * h1x + b2 * h2x + b3 * p2[1],
                       b0 * p1[2] + b1 * h1y + b2 * h2y + b3 * p2[2],
                       b0 * p1[3] + b1 * h1z + b2 * h2z + b3 * p2[3]
            end
        end
    else
        local T_val = safe_num(opts and opts.tcb_t, 0.0)
        local C_val = safe_num(opts and opts.tcb_c, 0.0)
        local B_val = safe_num(opts and opts.tcb_b, 0.0)
        local use_tcb = (ctype == "tcb")
        local function getp(k)
            if closed then
                local p = cpts[((k - 1) % n) + 1]
                return p[1], p[2], p[3]
            end
            if k < 1 then
                local a, b = cpts[1], cpts[2]
                return 2.0 * a[1] - b[1], 2.0 * a[2] - b[2], 2.0 * a[3] - b[3]
            elseif k > n then
                local a, b = cpts[n], cpts[n - 1]
                return 2.0 * a[1] - b[1], 2.0 * a[2] - b[2], 2.0 * a[3] - b[3]
            end
            local p = cpts[k]
            return p[1], p[2], p[3]
        end
        return function(u)
            local s = saturate(u) * segs
            local i = math_max(0, math_min(segs - 1, math_floor(s)))
            local f = clamp(s - i, 0.0, 1.0)
            local x0, y0, z0 = getp(i)
            local x1, y1, z1 = getp(i + 1)
            local x2, y2, z2 = getp(i + 2)
            local x3, y3, z3 = getp(i + 3)
            if use_tcb then
                local a1 = 0.5 * (1.0 - T_val) * (1.0 + B_val) * (1.0 + C_val)
                local b1 = 0.5 * (1.0 - T_val) * (1.0 - B_val) * (1.0 - C_val)
                local a2 = 0.5 * (1.0 - T_val) * (1.0 + B_val) * (1.0 - C_val)
                local b2 = 0.5 * (1.0 - T_val) * (1.0 - B_val) * (1.0 + C_val)
                local dx12, dy12, dz12 = x2 - x1, y2 - y1, z2 - z1
                local m1x, m1y, m1z = a1 * (x1 - x0) + b1 * dx12, a1 * (y1 - y0) + b1 * dy12, a1 * (z1 - z0) + b1 * dz12
                local m2x, m2y, m2z = a2 * dx12 + b2 * (x3 - x2), a2 * dy12 + b2 * (y3 - y2), a2 * dz12 + b2 * (z3 - z2)
                return (((m1x + m2x - 2.0 * dx12) * f + (3.0 * dx12 - 2.0 * m1x - m2x)) * f + m1x) * f + x1,
                       (((m1y + m2y - 2.0 * dy12) * f + (3.0 * dy12 - 2.0 * m1y - m2y)) * f + m1y) * f + y1,
                       (((m1z + m2z - 2.0 * dz12) * f + (3.0 * dz12 - 2.0 * m1z - m2z)) * f + m1z) * f + z1
            end
            return eval_centripetal_catmull(f, x0, y0, z0, x1, y1, z1, x2, y2, z2, x3, y3, z3)
        end
    end
end

function PathBus.build(ctrl_pts, opts)
    opts = raw_type(opts) == "table" and opts or {}
    local closed = (opts.closed == true)
    local samples = clamp_int(opts.samples, 2, 2048, 128)
    local ox = safe_num(opts.ox, 0.0)
    local oy = safe_num(opts.oy, 0.0)
    local oz = safe_num(opts.oz, 0.0)

    local sampled_xyz = {}
    local is3d = (opts.is3d == true)

    if opts.pre_sampled == true and raw_type(ctrl_pts) == "table" and #ctrl_pts >= 2 then
        local norm_pts, det3d = normalize_ctrl_pts(ctrl_pts, opts)
        is3d = (opts.is3d ~= nil) and (opts.is3d == true) or det3d
        sampled_xyz = norm_pts
        if closed and #sampled_xyz >= 2 then
            local p1, pn = sampled_xyz[1], sampled_xyz[#sampled_xyz]
            local dx, dy, dz = pn[1] - p1[1], pn[2] - p1[2], pn[3] - p1[3]
            if dx * dx + dy * dy + dz * dz > 1e-12 then
                sampled_xyz[#sampled_xyz + 1] = { p1[1], p1[2], p1[3] }
            end
        end
    else
        local eval_fn, cleanup_fn
        if raw_type(opts.eval_fn) == "function" then
            eval_fn = opts.eval_fn
            if opts.is3d == nil then is3d = true end
        else
            local cpts, det3d = normalize_ctrl_pts(ctrl_pts, opts)
            is3d = (opts.is3d ~= nil) and (opts.is3d == true) or det3d
            if #cpts == 0 then
                return {
                    pts = {}, cum_len = {}, total_len = 0.0,
                    closed = closed, is3d = is3d, ox = ox, oy = oy, oz = oz,
                    stamp = make_stamp(opts.obj),
                }
            end
            eval_fn, cleanup_fn = make_curve_evaluator(cpts, opts)
        end

        -- Dense pass for uniform arc-length resampling
        local dense_n = math_max(samples * 2, 128)
        local d_x, d_y, d_z, d_s = {}, {}, {}, {}
        local acc = 0.0
        local inv_dn = 1.0 / (dense_n - 1)
        for i = 1, dense_n do
            local u = (i - 1) * inv_dn
            local x, y, z = eval_fn(u)
            x, y, z = safe_num(x, 0.0), safe_num(y, 0.0), safe_num(z, 0.0)
            d_x[i], d_y[i], d_z[i] = x, y, z
            if i > 1 then
                local dx, dy, dz = x - d_x[i - 1], y - d_y[i - 1], z - d_z[i - 1]
                acc = acc + math_sqrt(dx * dx + dy * dy + dz * dz)
            end
            d_s[i] = acc
        end
        if cleanup_fn then cleanup_fn() end

        if acc <= 1e-9 then
            local inv_s = 1.0 / (samples - 1)
            for i = 1, samples do
                local idx_d = clamp_int(1 + (i - 1) * inv_s * (dense_n - 1), 1, dense_n, 1)
                sampled_xyz[i] = { d_x[idx_d], d_y[idx_d], d_z[idx_d] }
            end
        else
            local inv_s = 1.0 / (samples - 1)
            local cursor = 1
            for i = 1, samples do
                local target_s = (i - 1) * inv_s * acc
                while cursor < dense_n - 1 and d_s[cursor + 1] < target_s do
                    cursor = cursor + 1
                end
                local s0, s1 = d_s[cursor], d_s[cursor + 1]
                local span = s1 - s0
                local f = (span > 1e-12) and clamp((target_s - s0) / span, 0.0, 1.0) or 0.0
                sampled_xyz[i] = {
                    d_x[cursor] + (d_x[cursor + 1] - d_x[cursor]) * f,
                    d_y[cursor] + (d_y[cursor + 1] - d_y[cursor]) * f,
                    d_z[cursor] + (d_z[cursor + 1] - d_z[cursor]) * f,
                }
            end
        end
    end

    local n = #sampled_xyz
    local cum_len = {}
    local total_len = 0.0
    for i = 1, n do
        if i > 1 then
            local a, b = sampled_xyz[i - 1], sampled_xyz[i]
            local dx, dy, dz = b[1] - a[1], b[2] - a[2], b[3] - a[3]
            total_len = total_len + math_sqrt(dx * dx + dy * dy + dz * dz)
        end
        cum_len[i] = total_len
    end

    local frames = compute_bishop_frames(sampled_xyz, closed, opts.init_up, opts.obj)
    local repeated_seam = false
    local close_len = 0.0
    if closed and n >= 3 then
        local p1, pn = sampled_xyz[1], sampled_xyz[n]
        local cdx, cdy, cdz = pn[1] - p1[1], pn[2] - p1[2], pn[3] - p1[3]
        local cd2 = cdx * cdx + cdy * cdy + cdz * cdz
        if cd2 <= 1e-12 then
            repeated_seam = true
        else
            close_len = math_sqrt(cd2)
        end
    end

    local dtx_arr, dty_arr, dtz_arr = {}, {}, {}
    local crx_arr, cry_arr, crz_arr = {}, {}, {}
    local sum_crx, sum_cry, sum_crz = 0.0, 0.0, 0.0
    for i = 1, n do
        local i0, i1, ds
        if closed and repeated_seam then
            if i == 1 or i == n then
                i0, i1 = n - 1, 2
                ds = (total_len - cum_len[n - 1]) + (cum_len[2] - cum_len[1])
            else
                i0, i1 = i - 1, i + 1
                ds = cum_len[i1] - cum_len[i0]
            end
        elseif closed then
            if i == 1 then
                i0, i1 = n, math_min(n, 2)
                ds = close_len + (cum_len[i1] - cum_len[1])
            elseif i == n then
                i0, i1 = math_max(1, n - 1), 1
                ds = (cum_len[n] - cum_len[i0]) + close_len
            else
                i0, i1 = i - 1, i + 1
                ds = cum_len[i1] - cum_len[i0]
            end
        else
            i0, i1 = math_max(1, i - 1), math_min(n, i + 1)
            ds = cum_len[i1] - cum_len[i0]
        end
        ds = math_max(ds, 1e-6)
        local f = frames[i]
        local f0, f1 = frames[i0], frames[i1]
        local dtx = (f1.tx - f0.tx) / ds
        local dty = (f1.ty - f0.ty) / ds
        local dtz = (f1.tz - f0.tz) / ds
        dtx_arr[i], dty_arr[i], dtz_arr[i] = dtx, dty, dtz
        local cx_k, cy_k, cz_k = vec3_cross(f.tx, f.ty, f.tz, dtx, dty, dtz)
        crx_arr[i], cry_arr[i], crz_arr[i] = cx_k, cy_k, cz_k
        sum_crx = sum_crx + math_abs(cx_k)
        sum_cry = sum_cry + math_abs(cy_k)
        sum_crz = sum_crz + math_abs(cz_k)
    end

    -- Choose one consistent plane normal for signed curvature across the entire path
    -- so planar XY/XZ/YZ and 3D banking curves never vanish or flip sign from arbitrary init_up.
    local kappa_axis = 3 -- 3: XY (+Z), 2: XZ (AviUtl2 world up -Y), 1: YZ (+X)
    if is3d then
        if sum_cry >= sum_crz and sum_cry >= sum_crx then
            kappa_axis = 2
        elseif sum_crx > sum_crz then
            kappa_axis = 1
        end
    end

    local pts = {}
    for i = 1, n do
        local p = sampled_xyz[i]
        local f = frames[i]
        local kappa
        if kappa_axis == 2 then
            kappa = safe_num(-cry_arr[i], 0.0)
        elseif kappa_axis == 1 then
            kappa = safe_num(crx_arr[i], 0.0)
        else
            kappa = safe_num(crz_arr[i], 0.0)
        end
        pts[i] = {
            x = p[1], y = p[2], z = p[3],
            tx = f.tx, ty = f.ty, tz = f.tz,
            nx = f.nx, ny = f.ny, nz = f.nz,
            bx = f.bx, by = f.by, bz = f.bz,
            kx = safe_num(dtx_arr[i], 0.0),
            ky = safe_num(dty_arr[i], 0.0),
            kz = safe_num(dtz_arr[i], 0.0),
            s = cum_len[i],
            kappa = kappa,
        }
    end

    return {
        pts       = pts,
        cum_len   = cum_len,
        total_len = total_len,
        closed    = closed,
        is3d      = is3d,
        ox        = ox,
        oy        = oy,
        oz        = oz,
        stamp     = make_stamp(opts.obj),
    }
end

local function path_scope_key(st, slot)
    local sc = (raw_type(st) == "table" and st.scene_id) or 0
    local rf = (raw_type(st) == "table" and st.reference == true)
    if rf then
        return "ref_" .. tostring(sc) .. "_" .. tostring(slot)
    end
    if sc == 0 then return slot end
    return tostring(sc) .. "_" .. tostring(slot)
end

local function path_pass_prefix(st)
    return string.format("%d:%d:%d:%d|",
        (raw_type(st) == "table" and st.scene_id) or 0,
        (raw_type(st) == "table" and st.origin_frame) or 0,
        (raw_type(st) == "table" and st.rendering_id) or 0,
        (raw_type(st) == "table" and st.reference == true) and 1 or 0)
end

local _path_vm_cache = {}

local function serialize_path_entry(entry)
    local pts = entry and entry.pts
    if raw_type(pts) ~= "table" or #pts < 2 then return nil end
    local n = #pts
    local max_n = 256
    local out = {
        string.format("%d,%d,%.6g,%.6g,%.6g",
            entry.closed and 1 or 0,
            entry.is3d and 1 or 0,
            safe_num(entry.ox, 0.0),
            safe_num(entry.oy, 0.0),
            safe_num(entry.oz, 0.0)),
    }
    if n <= max_n then
        for i = 1, n do
            local p = pts[i]
            out[#out + 1] = string.format("%.6g,%.6g,%.6g", safe_num(p.x, 0.0), safe_num(p.y, 0.0), safe_num(p.z, 0.0))
        end
    else
        for i = 0, max_n - 1 do
            local idx = clamp_int(1 + (i / (max_n - 1)) * (n - 1), 1, n, 1)
            local p = pts[idx]
            out[#out + 1] = string.format("%.6g,%.6g,%.6g", safe_num(p.x, 0.0), safe_num(p.y, 0.0), safe_num(p.z, 0.0))
        end
    end
    return path_pass_prefix(entry.stamp) .. table.concat(out, ";")
end

local function deserialize_path_entry(raw, obj, slot, now)
    local prefix = path_pass_prefix(now)
    if raw_type(raw) ~= "string" or #raw > 32768 or raw:sub(1, #prefix) ~= prefix then
        return nil
    end
    local skey = path_scope_key(now, slot)
    local cached = _path_vm_cache[skey]
    if cached and cached.raw == raw then
        return cached.entry
    end
    local body = raw:sub(#prefix + 1)
    local first = true
    local closed, is3d, ox, oy, oz = false, false, 0.0, 0.0, 0.0
    local pts = {}
    for seg in body:gmatch("[^;]+") do
        local vals = {}
        for tok in seg:gmatch("[^,]+") do
            local v = tonumber(tok)
            if not v or v ~= v or math_abs(v) >= 1e8 then return nil end
            vals[#vals + 1] = v
        end
        if first then
            if #vals ~= 5 then return nil end
            closed = (vals[1] ~= 0)
            is3d = (vals[2] ~= 0)
            ox, oy, oz = vals[3], vals[4], vals[5]
            first = false
        else
            if #vals ~= 3 then return nil end
            pts[#pts + 1] = { vals[1], vals[2], vals[3] }
            if #pts > 2048 then return nil end
        end
    end
    if #pts < 2 then return nil end
    local built = PathBus.build(pts, {
        pre_sampled = true,
        closed = closed,
        is3d = is3d,
        ox = ox, oy = oy, oz = oz,
        obj = obj,
    })
    built.slot = slot
    built.stamp = now
    _path_vm_cache[skey] = { raw = raw, entry = built }
    return built
end

function PathBus.publish(obj, slot, ctrl_pts, opts)
    local s = clamp_int(slot, 1, 32, 1)
    local build_opts = {}
    if raw_type(opts) == "table" then
        for k, v in pairs(opts) do build_opts[k] = v end
    end
    build_opts.obj = obj
    if raw_type(obj) == "table" then
        if build_opts.ox == nil then build_opts.ox = safe_num(obj.x, 0.0) + safe_num(obj.ox, 0.0) end
        if build_opts.oy == nil then build_opts.oy = safe_num(obj.y, 0.0) + safe_num(obj.oy, 0.0) end
        if build_opts.oz == nil then build_opts.oz = safe_num(obj.z, 0.0) + safe_num(obj.oz, 0.0) end
    end

    local entry = PathBus.build(ctrl_pts, build_opts)
    entry.slot = s
    entry.stamp = make_stamp(obj)

    local st = entry.stamp
    local skey = path_scope_key(st, s)
    local paths = ensure_bus_sub("paths")
    paths[skey] = entry

    -- Mirror published path to AviUtl2 cross-VM global table when available
    local gt = (raw_type(build_opts.global) == "table" and build_opts.global)
        or (raw_type(_G.global) == "table" and _G.global) or nil
    if gt then
        local payload = serialize_path_entry(entry)
        if payload then
            gt["Aul2Box_path_" .. tostring(skey)] = payload
        end
    end

    -- Maintain backward compatibility with _G._AUL2_BUS.trackline[slot] for @Trackingライン適用
    if not build_opts.skip_trackline then
        local trackline = ensure_bus_sub("trackline")
        local n = #entry.pts
        local tip = (n > 0) and entry.pts[n] or nil
        local pass_key = path_pass_prefix(st)
        local tl_rec = {
            pts          = entry.pts,
            count        = n,
            x            = tip and tip.x or 0.0,
            y            = tip and tip.y or 0.0,
            scene        = st.scene_id,
            timeline     = st.origin_frame,
            rendering_id = st.rendering_id,
            reference    = st.reference,
            stamp        = st,
            pass         = pass_key,
            ox           = entry.ox,
            oy           = entry.oy,
            oz           = entry.oz,
            is3d         = entry.is3d,
            frame        = st.frame,
        }
        trackline[skey] = tl_rec
    end
    return entry
end

function PathBus.get(slot)
    local s = clamp_int(slot, 1, 32, 0)
    if s < 1 then return nil end
    local g = _G._AUL2_BUS
    if raw_type(g) ~= "table" then return nil end
    local paths = g.paths
    if raw_type(paths) == "table" and raw_type(paths[s]) == "table" then
        return paths[s]
    end
    -- Graceful fallback: upgrade legacy trackline[slot] into a valid PathBus entry
    local tl = raw_type(g.trackline) == "table" and g.trackline[s]
    if raw_type(tl) == "table" and raw_type(tl.pts) == "table" and #tl.pts >= 2 then
        local built = PathBus.build(tl.pts, {
            pre_sampled = true,
            closed = false,
            is3d = (tl.is3d == true),
            ox = safe_num(tl.ox, 0.0),
            oy = safe_num(tl.oy, 0.0),
            oz = safe_num(tl.oz, 0.0),
        })
        built.slot = s
        return built
    end
    return nil
end

local function stamp_matches_now(info, now)
    if raw_type(info) ~= "table" then return false end
    local t = info.stamp
    if raw_type(t) == "table" then
        return t.scene_id == now.scene_id
           and t.origin_frame == now.origin_frame
           and t.rendering_id == now.rendering_id
           and (t.reference == true) == (now.reference == true)
    end
    if info.scene ~= nil or info.timeline ~= nil then
        if info.scene ~= now.scene_id or info.timeline ~= now.origin_frame then return false end
        if info.rendering_id ~= nil and info.rendering_id ~= now.rendering_id then return false end
        if info.reference ~= nil then
            if (info.reference == true) ~= (now.reference == true) then return false end
        elseif now.reference then
            return false
        end
        return true
    end
    return false
end

local function upgrade_trackline_entry(slot, tl)
    if raw_type(tl) ~= "table" or raw_type(tl.pts) ~= "table" or #tl.pts < 2 then return nil end
    local built = PathBus.build(tl.pts, {
        pre_sampled = true,
        closed = false,
        is3d = (tl.is3d == true),
        ox = safe_num(tl.ox, 0.0),
        oy = safe_num(tl.oy, 0.0),
        oz = safe_num(tl.oz, 0.0),
    })
    built.slot = slot
    if raw_type(tl.stamp) == "table" then built.stamp = tl.stamp end
    return built
end

-- Both vector publishers and native curves can share slots. Reject old passes,
-- including a reference-frame evaluation at the same timeline position.
function PathBus.current(obj, slot, g_override)
    local s = clamp_int(slot, 0, 32, 0)
    if s < 1 then return nil end
    local now = make_stamp(obj)
    local skey = path_scope_key(now, s)
    local g = _G._AUL2_BUS
    if raw_type(g) == "table" then
        local paths = raw_type(g.paths) == "table" and g.paths or nil
        if paths then
            local path = paths[skey]
            if raw_type(path) == "table" and stamp_matches_now(path, now) then
                return path
            end
            if skey ~= s then
                local legacy = paths[s]
                if raw_type(legacy) == "table" and stamp_matches_now(legacy, now) then
                    return legacy
                end
            end
        end
        local tls = raw_type(g.trackline) == "table" and g.trackline or nil
        if tls then
            local tl = tls[skey]
            if raw_type(tl) == "table" and stamp_matches_now(tl, now) then
                return upgrade_trackline_entry(s, tl)
            end
            if skey ~= s then
                local legacy_tl = tls[s]
                if raw_type(legacy_tl) == "table" and stamp_matches_now(legacy_tl, now) then
                    return upgrade_trackline_entry(s, legacy_tl)
                end
            end
        end
    end
    -- Cross-VM fallback via AviUtl2 global table (strictly pass-stamped & scoped)
    local gt = (raw_type(g_override) == "table" and g_override)
        or (raw_type(_G.global) == "table" and _G.global) or nil
    if gt then
        local raw = gt["Aul2Box_path_" .. tostring(skey)]
        if raw_type(raw) == "string" then
            return deserialize_path_entry(raw, obj, s, now)
        end
    end
    return nil
end

local function sample_legacy_path_entry(entry, su)
    local fn = raw_type(entry.sample) == "function" and entry.sample
        or (raw_type(entry.eval) == "function" and entry.eval) or nil
    if fn then
        local ok, a, b, c, d, e, f = pcall(fn, su)
        if ok then
            if raw_type(a) == "table" then
                local tx, ty, tz = safe_num(a.tx, 1.0), safe_num(a.ty, 0.0), safe_num(a.tz, 0.0)
                local tl = math_sqrt(tx * tx + ty * ty + tz * tz) + 1e-6
                return safe_num(a.x or a[1], 0.0), safe_num(a.y or a[2], 0.0), safe_num(a.z or a[3], 0.0),
                       tx / tl, ty / tl, tz / tl
            elseif raw_type(a) == "number" and raw_type(b) == "number" then
                local tx, ty, tz = safe_num(d, 1.0), safe_num(e, 0.0), safe_num(f, 0.0)
                local tl = math_sqrt(tx * tx + ty * ty + tz * tz) + 1e-6
                return safe_num(a, 0.0), safe_num(b, 0.0), safe_num(c, 0.0), tx / tl, ty / tl, tz / tl
            end
        end
    end
    local pts = raw_type(entry.points) == "table" and entry.points or (#entry >= 2 and entry or nil)
    if pts and #pts >= 2 then
        local n = #pts
        local s = su * (n - 1)
        local i0 = math_min(n - 1, math_floor(s) + 1)
        local f = s - (i0 - 1)
        local pa, pb = pts[i0], pts[i0 + 1]
        if raw_type(pa) == "table" and raw_type(pb) == "table" then
            local ax, ay, az = safe_num(pa.x or pa[1], 0.0), safe_num(pa.y or pa[2], 0.0), safe_num(pa.z or pa[3], 0.0)
            local bx, by, bz = safe_num(pb.x or pb[1], 0.0), safe_num(pb.y or pb[2], 0.0), safe_num(pb.z or pb[3], 0.0)
            local dx, dy, dz = bx - ax, by - ay, bz - az
            local dl = math_sqrt(dx * dx + dy * dy + dz * dz) + 1e-6
            return ax + dx * f, ay + dy * f, az + dz * f, dx / dl, dy / dl, dz / dl
        end
    end
    if raw_type(entry.flat) == "table" then
        local stride = math_max(2, math_floor(safe_num(entry.stride, 3)))
        local n = math_floor(#entry.flat / stride)
        if n >= 2 then
            local s = clamp(su, 0.0, 1.0) * (n - 1)
            local i0 = math_min(n - 2, math_floor(s))
            local f = s - i0
            local o0, o1 = i0 * stride, (i0 + 1) * stride
            local ax, ay = safe_num(entry.flat[o0 + 1], 0.0), safe_num(entry.flat[o0 + 2], 0.0)
            local az = (stride >= 3) and safe_num(entry.flat[o0 + 3], 0.0) or 0.0
            local bx, by = safe_num(entry.flat[o1 + 1], 0.0), safe_num(entry.flat[o1 + 2], 0.0)
            local bz = (stride >= 3) and safe_num(entry.flat[o1 + 3], 0.0) or 0.0
            local dx, dy, dz = bx - ax, by - ay, bz - az
            local dl = math_sqrt(dx * dx + dy * dy + dz * dz) + 1e-6
            return ax + dx * f, ay + dy * f, az + dz * f, dx / dl, dy / dl, dz / dl
        end
    end
    return nil
end

-- Unified slot sampler shared by particle emitters and legacy callers.
-- Standard PathBus entries (pts + stamp) use PathBus.current + PathBus.sample;
-- untagged legacy tables (points / flat / eval) fall through a single adapter.
function PathBus.sample_slot(obj, slot, u, opts)
    local s = clamp_int(slot, 0, 32, 0)
    if s < 1 then return nil end
    local entry = nil
    if raw_type(obj) == "table" then
        entry = PathBus.current(obj, s)
        if not entry and not (raw_type(opts) == "table" and opts.require_stamp == true) then
            local g = _G._AUL2_BUS
            local raw = raw_type(g) == "table" and raw_type(g.paths) == "table" and g.paths[s] or nil
            if raw_type(raw) == "table" and raw.stamp == nil and raw.scene == nil and raw.timeline == nil then
                entry = raw
            end
        end
    else
        entry = PathBus.get(s)
    end
    if raw_type(entry) ~= "table" then return nil end
    if raw_type(entry.pts) == "table" and #entry.pts >= 1 then
        return PathBus.sample(entry, u)
    end
    return sample_legacy_path_entry(entry, saturate(safe_num(u, 0.0)))
end

function PathBus.sample(path_or_slot, u, opts)
    local path = path_or_slot
    if raw_type(path_or_slot) == "number" then
        path = PathBus.get(path_or_slot)
    end
    if raw_type(path) ~= "table" or raw_type(path.pts) ~= "table" then
        return 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0, 0.0
    end
    local pts = path.pts
    local n = #pts
    if n == 0 then
        return 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0, 0.0
    end
    if n == 1 then
        local p = pts[1]
        return safe_num(p.x, 0.0), safe_num(p.y, 0.0), safe_num(p.z, 0.0),
               safe_num(p.tx, 1.0), safe_num(p.ty, 0.0), safe_num(p.tz, 0.0),
               safe_num(p.nx, 0.0), safe_num(p.ny, 1.0), safe_num(p.nz, 0.0),
               safe_num(p.bx, 0.0), safe_num(p.by, 0.0), safe_num(p.bz, 1.0),
               safe_num(p.kappa, 0.0)
    end

    local t = safe_num(u, 0.0)
    if path.closed then
        t = t % 1.0
        if t < 0.0 then t = t + 1.0 end
    else
        if t <= 0.0 then t = 0.0 elseif t >= 1.0 then t = 1.0 end
    end

    local by_time = (raw_type(opts) == "table" and opts.mode == "time")
    local cum = path.cum_len
    local total = safe_num(path.total_len, 0.0)
    local lo, hi, f
    if not by_time and raw_type(cum) == "table" and #cum >= n and total > 1e-9 then
        local target = t * total
        lo, hi = 1, n
        while lo + 1 < hi do
            local mid = math_floor((lo + hi) * 0.5)
            if cum[mid] <= target then
                lo = mid
            else
                hi = mid
            end
        end
        local span = cum[hi] - cum[lo]
        f = (span > 1e-12) and clamp((target - cum[lo]) / span, 0.0, 1.0) or 0.0
    else
        local scaled = t * (n - 1)
        lo = clamp_int(math_floor(scaled) + 1, 1, n - 1, 1)
        hi = lo + 1
        f = clamp(scaled - (lo - 1), 0.0, 1.0)
    end

    local a, b = pts[lo], pts[hi]
    local x = a.x + (b.x - a.x) * f
    local y = a.y + (b.y - a.y) * f
    local z = a.z + (b.z - a.z) * f
    local tx, ty, tz = vec3_norm(a.tx + (b.tx - a.tx) * f, a.ty + (b.ty - a.ty) * f, a.tz + (b.tz - a.tz) * f)
    local nx = a.nx + (b.nx - a.nx) * f
    local ny = a.ny + (b.ny - a.ny) * f
    local nz = a.nz + (b.nz - a.nz) * f
    local dn = nx * tx + ny * ty + nz * tz
    nx, ny, nz = vec3_norm(nx - dn * tx, ny - dn * ty, nz - dn * tz)
    local bx, by, bz = vec3_norm(vec3_cross(tx, ty, tz, nx, ny, nz))
    local kappa = safe_num(a.kappa, 0.0) + (safe_num(b.kappa, 0.0) - safe_num(a.kappa, 0.0)) * f
    return x, y, z, tx, ty, tz, nx, ny, nz, bx, by, bz, kappa
end

-- Singularity-guarded 3D Bishop-frame pose sampler shared by objects, camera body, and camera target.
-- Basis convention: local +X = forward tangent T, local +Y = normal N, local +Z = binormal B = T x N.
-- Matches 2D atan2(ty, tx) -> rz when moving in XY plane; avoids gimbal flips on pure-Z / near-vertical / closed loops.
function PathBus.sample_pose(path_or_slot, u, opts)
    local o = raw_type(opts) == "table" and opts or {}
    local path = path_or_slot
    if raw_type(path_or_slot) == "number" then
        path = PathBus.get(path_or_slot)
    end
    local x, y, z, tx, ty, tz, nx, ny, nz, bx, by, bz, kappa = PathBus.sample(path, u, o)
    local rev = (o.reverse == true)
    if rev then
        tx, ty, tz = -tx, -ty, -tz
        bx, by, bz = -bx, -by, -bz
        kappa = -kappa
    end
    local la = safe_num(o.look_ahead, 0.0)
    if math_abs(la) > 1e-5 and raw_type(path) == "table" and raw_type(path.pts) == "table" and #path.pts >= 2 then
        local u2 = safe_num(u, 0.0) + (rev and -la or la)
        if not path.closed then u2 = clamp(u2, 0.0, 1.0) end
        local x2, y2, z2 = PathBus.sample(path, u2, o)
        local dx, dy, dz = x2 - x, y2 - y, z2 - z
        local d2 = dx * dx + dy * dy + dz * dz
        if d2 > 1e-8 then
            local dl = math_sqrt(d2)
            tx, ty, tz = dx / dl, dy / dl, dz / dl
            local dn = nx * tx + ny * ty + nz * tz
            local pnx, pny, pnz = nx - dn * tx, ny - dn * ty, nz - dn * tz
            local pnl2 = pnx * pnx + pny * pny + pnz * pnz
            if pnl2 < 1e-8 then
                -- Fallback orthogonal vector when look-ahead tangent aligns with prior normal
                local ax, ay, az = (math_abs(ty) < 0.9) and 0.0 or 1.0, (math_abs(ty) < 0.9) and 1.0 or 0.0, 0.0
                pnx, pny, pnz = vec3_cross(tx, ty, tz, ax, ay, az)
            end
            nx, ny, nz = vec3_norm(pnx, pny, pnz)
            bx, by, bz = vec3_norm(vec3_cross(tx, ty, tz, nx, ny, nz))
        end
    end
    local bank_deg = safe_num(o.bank_deg, 0.0) + safe_num(o.roll_deg, 0.0)
    local bank_gain = safe_num(o.bank_gain, 0.0)
    if math_abs(bank_gain) > 1e-6 then
        bank_deg = bank_deg + math.atan(kappa * bank_gain) * (180.0 / math_pi)
    end
    if math_abs(bank_deg) > 1e-6 then
        local rad = bank_deg * (math_pi / 180.0)
        local cr, sr = math_cos(rad), math_sin(rad)
        local rnx, rny, rnz = nx * cr + bx * sr, ny * cr + by * sr, nz * cr + bz * sr
        local rbx, rby, rbz = bx * cr - nx * sr, by * cr - ny * sr, bz * cr - nz * sr
        nx, ny, nz = vec3_norm(rnx, rny, rnz)
        bx, by, bz = vec3_norm(rbx, rby, rbz)
    end
    -- Extract ZYX Euler (rz, ry, rx) from rotation matrix R = [T, N, B] with singularity guard at |tz| -> 1
    local sy = clamp(-tz, -1.0, 1.0)
    local ry_rad = math.asin(sy)
    local rx_rad, rz_rad
    if math_abs(sy) < 0.99999 then
        rx_rad = math_atan2(nz, bz)
        rz_rad = math_atan2(ty, tx)
    else
        -- Gimbal pole (pure +/-Z tangent): lock rx=0 and resolve roll/yaw smoothly from N
        rx_rad = 0.0
        rz_rad = math_atan2(-nx, ny)
    end
    local RAD2DEG = 180.0 / math_pi
    return {
        x = x, y = y, z = z,
        rx = safe_num(rx_rad * RAD2DEG, 0.0),
        ry = safe_num(ry_rad * RAD2DEG, 0.0),
        rz = safe_num(rz_rad * RAD2DEG, 0.0),
        tx = tx, ty = ty, tz = tz,
        nx = nx, ny = ny, nz = nz,
        bx = bx, by = by, bz = bz,
        kappa = kappa,
        bank = safe_num(bank_deg, 0.0),
    }
end

function PathBus.sample_pose_slot(obj, slot, u, opts)
    local entry = (raw_type(obj) == "table") and PathBus.current(obj, slot) or PathBus.get(slot)
    if raw_type(entry) ~= "table" or raw_type(entry.pts) ~= "table" or #entry.pts < 1 then
        return nil
    end
    return PathBus.sample_pose(entry, u, opts)
end

-- Extract ordered boundary contour from current object alpha and publish to PathBus
function PathBus.publish_from_alpha(obj, slot, max_pts, opts)
    if raw_type(obj) ~= "table" then return nil end
    local w = math_floor(safe_num(obj.w, 0.0))
    local h = math_floor(safe_num(obj.h, 0.0))
    if (w <= 0 or h <= 0) and raw_type(obj.getpixel) == "function" then
        local ok, gw, gh = pcall(obj.getpixel)
        if ok then w, h = math_floor(safe_num(gw, 0.0)), math_floor(safe_num(gh, 0.0)) end
    end
    if w < 2 or h < 2 then return nil end

    local limit = clamp_int(max_pts, 4, 256, 64)
    local thresh = clamp(safe_num(opts and opts.threshold, 0.5), 0.01, 0.99)

    -- Downsample alpha grid to max 96x96 for fast, predictable contour extraction
    local max_dim = 96
    local scale = math_max(w / max_dim, h / max_dim, 1.0)
    local gw = math_max(4, math_floor(w / scale + 0.5))
    local gh = math_max(4, math_floor(h / scale + 0.5))
    local alpha_grid = {}

    local got_pixels = false
    if _ffi and raw_type(obj.getpixeldata) == "function" then
        local ok, data, pw, ph = pcall(obj.getpixeldata, "object", "rgba")
        if ok and data and raw_type(pw) == "number" and raw_type(ph) == "number" and pw >= 2 and ph >= 2 then
            local raw_ptr = _ffi.cast("const uint8_t*", data)
            if raw_ptr == nil then return nil end
            local outer = _G._AUL2_PIX_PIN
            _G._AUL2_PIX_PIN = data
            for gy = 0, gh - 1 do
                local py = math_min(ph - 1, math_floor((gy + 0.5) * ph / gh))
                local row_off = py * pw * 4
                for gx = 0, gw - 1 do
                    local px = math_min(pw - 1, math_floor((gx + 0.5) * pw / gw))
                    alpha_grid[gy * gw + gx + 1] = raw_ptr[row_off + px * 4 + 3] / 255.0
                end
            end
            _G._AUL2_PIX_PIN = outer
            got_pixels = true
        end
    end

    if not got_pixels and raw_type(obj.getpixel) == "function" then
        for gy = 0, gh - 1 do
            local py = math_min(h - 1, math_floor((gy + 0.5) * h / gh))
            for gx = 0, gw - 1 do
                local px = math_min(w - 1, math_floor((gx + 0.5) * w / gw))
                local ok, _, a = pcall(obj.getpixel, px, py)
                alpha_grid[gy * gw + gx + 1] = (ok and raw_type(a) == "number") and clamp(a, 0.0, 1.0) or 0.0
            end
        end
        got_pixels = true
    end
    if not got_pixels then return nil end

    -- Marching Squares edge extraction -> chain into longest closed contour
    local function sample_g(gx, gy)
        if gx < 0 or gx >= gw or gy < 0 or gy >= gh then return 0.0 end
        return alpha_grid[gy * gw + gx + 1] or 0.0
    end
    local function interp_e(v0, v1)
        local d = v1 - v0
        if math_abs(d) < 1e-6 then return 0.5 end
        return clamp((thresh - v0) / d, 0.0, 1.0)
    end
    local function ekey(x, y)
        return math_floor((x + 2.0) * 16.0 + 0.5) * 65536 + math_floor((y + 2.0) * 16.0 + 0.5)
    end

    local adj = {}
    local coords = {}
    local seg_count = 0
    local function add_seg(ax, ay, bx, by)
        local ka, kb = ekey(ax, ay), ekey(bx, by)
        if ka == kb then return end
        coords[ka] = coords[ka] or { ax, ay }
        coords[kb] = coords[kb] or { bx, by }
        adj[ka] = adj[ka] or {}
        adj[kb] = adj[kb] or {}
        adj[ka][#adj[ka] + 1] = kb
        adj[kb][#adj[kb] + 1] = ka
        seg_count = seg_count + 1
    end

    -- Edge table for 16 marching squares cases (0=top, 1=right, 2=bottom, 3=left)
    local MS_CASES = {
        [1]  = { 3, 2 }, [2]  = { 2, 1 }, [3]  = { 3, 1 }, [4]  = { 0, 1 },
        [5]  = { 3, 0, 2, 1 }, [6]  = { 0, 2 }, [7]  = { 3, 0 }, [8]  = { 3, 0 },
        [9]  = { 0, 2 }, [10] = { 0, 1, 3, 2 }, [11] = { 0, 1 }, [12] = { 3, 1 },
        [13] = { 2, 1 }, [14] = { 3, 2 },
    }

    for gy = -1, gh - 1 do
        for gx = -1, gw - 1 do
            local v0 = sample_g(gx,     gy)
            local v1 = sample_g(gx + 1, gy)
            local v2 = sample_g(gx + 1, gy + 1)
            local v3 = sample_g(gx,     gy + 1)
            local mask = ((v0 >= thresh) and 8 or 0)
                       + ((v1 >= thresh) and 4 or 0)
                       + ((v2 >= thresh) and 2 or 0)
                       + ((v3 >= thresh) and 1 or 0)
            local edges = MS_CASES[mask]
            if edges then
                local ex = {
                    [0] = gx + interp_e(v0, v1),
                    [1] = gx + 1.0,
                    [2] = gx + interp_e(v3, v2),
                    [3] = gx * 1.0,
                }
                local ey = {
                    [0] = gy * 1.0,
                    [1] = gy + interp_e(v1, v2),
                    [2] = gy + 1.0,
                    [3] = gy + interp_e(v0, v3),
                }
                for e = 1, #edges, 2 do
                    local ea, eb = edges[e], edges[e + 1]
                    add_seg(ex[ea], ey[ea], ex[eb], ey[eb])
                end
            end
        end
    end

    if seg_count < 3 then return nil end

    -- Chain vertices into longest ordered polyline/loop
    local visited = {}
    local best_chain = {}
    for start_k in pairs(adj) do
        if not visited[start_k] then
            local chain = {}
            local cur = start_k
            local prev = nil
            local guard = 0
            while cur and not visited[cur] and guard < 8192 do
                visited[cur] = true
                chain[#chain + 1] = coords[cur]
                local nbrs = adj[cur]
                local nxt = nil
                if nbrs then
                    for j = 1, #nbrs do
                        local cand = nbrs[j]
                        if cand ~= prev and not visited[cand] then
                            nxt = cand
                            break
                        end
                    end
                end
                prev = cur
                cur = nxt
                guard = guard + 1
            end
            if #chain > #best_chain then
                best_chain = chain
            end
        end
    end

    if #best_chain < 3 then return nil end

    -- Resample contour to <= max_pts in object-centered coordinates
    local sx, sy = w / gw, h / gh
    local hw, hh = w * 0.5, h * 0.5
    local raw_len = #best_chain
    local out_n = math_min(raw_len, limit)
    local contour = {}
    for i = 1, out_n do
        local idx = clamp_int(1 + (i - 1) * (raw_len - 1) / math_max(out_n - 1, 1), 1, raw_len, 1)
        local c = best_chain[idx]
        contour[i] = { (c[1] + 0.5) * sx - hw, (c[2] + 0.5) * sy - hh, 0.0 }
    end

    return PathBus.publish(obj, slot, contour, {
        closed     = true,
        is3d       = false,
        curve_type = "catmull",
        samples    = limit,
    })
end

-- ============================================================================
-- 3. Field93 — Universal Spatial Influence Field + Modulator Weight Engine
-- ============================================================================

local Field93 = {}

-- Pure-Lua deterministic 3D gradient noise & fBm fallback (for Shape 2: 3D Curl/fBm)
local function hash3(ix, iy, iz, seed)
    local h = ((ix % 65521) * 374761393 + (iy % 65521) * 668265263 + (iz % 65521) * 1597334677 + (seed % 65521) * 1274126177) % 2147483647
    if h < 0 then h = h + 2147483647 end
    local s = math_sin(h * 0.0001731 + 1.37) * 43758.5453123
    return s - math_floor(s)
end

local function value_noise3(x, y, z, seed)
    local ix, iy, iz = math_floor(x), math_floor(y), math_floor(z)
    local fx, fy, fz = x - ix, y - iy, z - iz
    local ux = fx * fx * (3.0 - 2.0 * fx)
    local uy = fy * fy * (3.0 - 2.0 * fy)
    local uz = fz * fz * (3.0 - 2.0 * fz)
    local n000 = hash3(ix,     iy,     iz,     seed)
    local n100 = hash3(ix + 1, iy,     iz,     seed)
    local n010 = hash3(ix,     iy + 1, iz,     seed)
    local n110 = hash3(ix + 1, iy + 1, iz,     seed)
    local n001 = hash3(ix,     iy,     iz + 1, seed)
    local n101 = hash3(ix + 1, iy,     iz + 1, seed)
    local n011 = hash3(ix,     iy + 1, iz + 1, seed)
    local n111 = hash3(ix + 1, iy + 1, iz + 1, seed)
    local nx00 = n000 + (n100 - n000) * ux
    local nx10 = n010 + (n110 - n010) * ux
    local nx01 = n001 + (n101 - n001) * ux
    local nx11 = n011 + (n111 - n011) * ux
    local nxy0 = nx00 + (nx10 - nx00) * uy
    local nxy1 = nx01 + (nx11 - nx01) * uy
    return (nxy0 + (nxy1 - nxy0) * uz) * 2.0 - 1.0
end

local function eval_fbm3(x, y, z, octaves, seed)
    local B = get_aul2box()
    if B and raw_type(B.fbm3) == "function" then
        local ok, v = pcall(B.fbm3, x + seed * 13.7, y - seed * 7.3, z + seed * 5.1, octaves, 2.0, 0.5)
        if ok and raw_type(v) == "number" and v == v then return v end
    end
    local sum, amp, freq, norm = 0.0, 0.5, 1.0, 0.0
    for _ = 1, octaves do
        sum = sum + amp * value_noise3(x * freq, y * freq, z * freq, seed)
        norm = norm + amp
        amp = amp * 0.5
        freq = freq * 2.02
    end
    return (norm > 1e-9) and (sum / norm) or 0.0
end

local function eval_audio_weight(obj, cfg, idx, total)
    local band = clamp_int(cfg.band, 0, 4, 0)
    local gain = safe_num(cfg.audio_gain, 1.5)
    local thresh = clamp(safe_num(cfg.audio_thresh, 0.05), 0.0, 0.99)
    local slot = clamp_int(cfg.slot, 0, 32, 0)
    local raw = 0.0

    -- 1. Check Audio Bus slot if requested (validate scene, frame, rendering_id & reference_frame)
    local g = _G._AUL2_BUS
    local ab = (slot > 0 and raw_type(g) == "table" and raw_type(g.audio) == "table" and raw_type(g.audio[slot]) == "table") and g.audio[slot] or nil
    if ab and raw_type(obj) == "table" then
        local ok_ctx = true
        if ab.scene_id ~= nil and obj.scene_id ~= nil and ab.scene_id ~= obj.scene_id then
            ok_ctx = false
        end
        if ok_ctx and ab.published_frame ~= nil then
            local cur_abs = (raw_type(obj.frame_s) == "number" and raw_type(obj.frame) == "number")
                and (obj.frame_s + obj.frame) or (raw_type(obj.frame) == "number" and obj.frame or nil)
            if cur_abs ~= nil and math_abs(ab.published_frame - cur_abs) > 1e-6 then ok_ctx = false end
        end
        if ok_ctx and raw_type(obj.getinfo) == "function" then
            if ab.rendering_id ~= nil then
                local ok_r, rid = pcall(obj.getinfo, "rendering_id")
                if ok_r and rid ~= nil and rid ~= ab.rendering_id then ok_ctx = false end
            end
            if ok_ctx and ab.reference_frame ~= nil then
                local ok_rf, rf = pcall(obj.getinfo, "reference_frame")
                if ok_rf and (rf == true) ~= (ab.reference_frame == true) then ok_ctx = false end
            end
        end
        if not ok_ctx then ab = nil end
    end
    if ab then
        if band == 1 then raw = safe_num(ab.low or ab.bass or ab.sub or ab.rms, 0.0)
        elseif band == 2 then raw = safe_num(ab.mid or ab.rms, 0.0)
        elseif band == 3 then raw = safe_num(ab.high or ab.treble or ab.rms, 0.0)
        elseif band == 4 then raw = safe_num(ab.beat or ab.bpm_pulse or ab.kick or ab.rms, 0.0)
        else raw = safe_num(ab.rms or ab.level or ab.beat, 0.0) end
    else
        -- 2. Try aul2box B.frame_audio_level / B.media_audio
        local B = get_aul2box()
        if B and raw_type(obj) == "table" then
            if raw_type(B.frame_audio_level) == "function" then
                local map_band = ({ [0] = 1, [1] = 2, [2] = 3, [3] = 4, [4] = 5 })[band] or 1
                local ok, lv = pcall(B.frame_audio_level, obj, map_band, 0, 0)
                if ok and raw_type(lv) == "number" and lv == lv then raw = lv end
            elseif raw_type(B.media_audio) == "function" then
                local ok, m = pcall(B.media_audio, obj, 0, 0)
                if ok and raw_type(m) == "table" then
                    if band == 1 then raw = safe_num(m.bass, 0.0)
                    elseif band == 2 then raw = safe_num(m.mid, 0.0)
                    elseif band == 3 then raw = safe_num(m.treble, 0.0)
                    elseif band == 4 then raw = safe_num(m.beat or m.kick, 0.0)
                    else raw = safe_num(m.rms, 0.0) end
                end
            end
        end
        -- 3. Fallback to obj.getaudio spectrum
        if raw <= 1e-6 and raw_type(obj) == "table" and raw_type(obj.getaudio) == "function" then
            local ok, n, _, buf = pcall(obj.getaudio, nil, "audiobuffer", "spectrum", 64)
            if ok and raw_type(buf) == "table" and raw_type(n) == "number" and n > 0 then
                local i0, i1 = 1, n
                if band == 1 then i0, i1 = 1, math_max(1, math_floor(n * 0.2))
                elseif band == 2 then i0, i1 = math_max(1, math_floor(n * 0.2)), math_max(2, math_floor(n * 0.6))
                elseif band == 3 then i0, i1 = math_max(1, math_floor(n * 0.6)), n
                elseif band == 4 then i0, i1 = 1, math_max(1, math_floor(n * 0.12)) end
                local sum, cnt = 0.0, 0
                for i = i0, math_min(i1, #buf) do
                    sum = sum + math_abs(safe_num(buf[i], 0.0))
                    cnt = cnt + 1
                end
                if cnt > 0 then raw = sum / cnt end
            end
        end
    end

    local w = saturate((raw - thresh) / math_max(1.0 - thresh, 1e-4) * gain)
    -- Optional per-index wave modulation when wave_spread > 0
    local spread = safe_num(cfg.audio_spread, 0.0)
    if spread > 1e-4 and total > 1 then
        local u = (idx - 1) / (total - 1)
        local t = safe_num(cfg.time, raw_type(obj) == "table" and obj.time or 0.0)
        local mod = 0.5 + 0.5 * math_sin(u * TWO_PI * spread - t * 6.0)
        w = saturate(w * (0.35 + 0.65 * mod))
    end
    return w
end

local function mask_record(obj, slot)
    local g = _G._AUL2_BUS
    if raw_type(g) ~= "table" or raw_type(g.masks) ~= "table" then return nil end
    local m = g.masks[slot]
    if raw_type(m) == "table" and raw_type(m.prepare_cpu) == "function" then
        return m:prepare_cpu(obj)
    end
    return m
end

local function sample_mask_slot(obj, slot, x, y, z, m)
    if m == nil then m = mask_record(obj, slot) end
    if raw_type(m) == "number" then return saturate(m), 0.0, 0.0 end
    if raw_type(m) ~= "table" then return 0.0, 0.0, 0.0 end

    if raw_type(m.sample) == "function" then
        local ok, w, gx, gy = pcall(m.sample, x, y, obj)
        if ok and raw_type(w) == "number" then
            return saturate(w), safe_num(gx, 0.0), safe_num(gy, 0.0)
        end
    end
    if raw_type(m.eval) == "function" then
        local ok, w, gx, gy = pcall(m.eval, x, y, z, obj)
        if ok and raw_type(w) == "number" then
            return saturate(w), safe_num(gx, 0.0), safe_num(gy, 0.0)
        end
    end

    local buf = m.alpha or m.data
    local mw = math_floor(safe_num(m.w, 0.0))
    local mh = math_floor(safe_num(m.h, 0.0))
    if buf and mw >= 2 and mh >= 2 then
        local function at(px, py)
            px = clamp_int(px, 0, mw - 1, 0)
            py = clamp_int(py, 0, mh - 1, 0)
            if raw_type(buf) == "table" then
                return saturate(safe_num(buf[py * mw + px + 1], 0.0))
            end
            local ok, v = pcall(function() return buf[py * mw + px] end)
            if ok and raw_type(v) == "number" then
                return saturate((v > 1.0) and (v / 255.0) or v)
            end
            return 0.0
        end
        local fx = x + mw * 0.5
        local fy = y + mh * 0.5
        if fx < 0.0 or fx >= mw or fy < 0.0 or fy >= mh then return 0.0, 0.0, 0.0 end
        local ix, iy = math_floor(fx), math_floor(fy)
        local ux, uy = fx - ix, fy - iy
        local v00, v10 = at(ix, iy), at(ix + 1, iy)
        local v01, v11 = at(ix, iy + 1), at(ix + 1, iy + 1)
        local v0 = v00 + (v10 - v00) * ux
        local v1 = v01 + (v11 - v01) * ux
        local w = saturate(v0 + (v1 - v0) * uy)
        local gx = (v10 - v00) * (1.0 - uy) + (v11 - v01) * uy
        local gy = (v01 - v00) * (1.0 - ux) + (v11 - v10) * ux
        return w, gx, gy
    end

    if m.value ~= nil or (m.w ~= nil and m.h == nil and m.buf == nil) then
        return saturate(safe_num(m.value or m.w, 0.0)), 0.0, 0.0
    end
    return 0.0, 0.0, 0.0
end

-- Evaluate universal Field93 weight w ∈ [0, 1] and optional directional push (dx, dy, dz)
function Field93.eval(obj, x, y, z, idx, total, cfg, prepared_mask)
    cfg = raw_type(cfg) == "table" and cfg or {}
    x = safe_num(x, 0.0)
    y = safe_num(y, 0.0)
    z = safe_num(z, 0.0)
    idx = clamp_int(idx, 1, 1000000, 1)
    total = clamp_int(total, 1, 1000000, 1)

    local shape = clamp_int(cfg.shape, 0, 8, 0)
    local cx = safe_num(cfg.cx ~= nil and cfg.cx or (raw_type(cfg.center) == "table" and cfg.center[1]), 0.0)
    local cy = safe_num(cfg.cy ~= nil and cfg.cy or (raw_type(cfg.center) == "table" and cfg.center[2]), 0.0)
    local cz = safe_num(cfg.cz ~= nil and cfg.cz or (raw_type(cfg.center) == "table" and cfg.center[3]), 0.0)
    local radius = math_max(safe_num(cfg.radius, 300.0), 1e-4)
    local falloff = math_max(safe_num(cfg.falloff ~= nil and cfg.falloff or cfg.fade, 150.0), 0.0)
    local time = safe_num(cfg.time, raw_type(obj) == "table" and safe_num(obj.time, 0.0) or 0.0)

    local w = 0.0
    local dx, dy, dz = 0.0, 0.0, 0.0

    if shape == 0 then
        -- 0 = Sphere Ripple
        local rx, ry, rz = x - cx, y - cy, z - cz
        local d = math_sqrt(rx * rx + ry * ry + rz * rz)
        if d > 1e-6 then
            dx, dy, dz = rx / d, ry / d, rz / d
        else
            dx, dy, dz = 0.0, -1.0, 0.0
        end
        if falloff <= 1e-6 then
            w = (d <= radius) and 1.0 or 0.0
        else
            w = 1.0 - saturate((d - radius) / falloff)
        end
        local rfreq = safe_num(cfg.ripple_freq, 0.0)
        if rfreq > 1e-5 then
            local rspd = safe_num(cfg.ripple_speed, 4.0)
            local ramp = clamp(safe_num(cfg.ripple_amp, 0.5), 0.0, 1.0)
            local wave = 0.5 + 0.5 * math_sin(d * rfreq * 0.05 - time * rspd)
            w = w * ((1.0 - ramp) + ramp * wave)
        end
    elseif shape == 1 then
        -- 1 = Point / Line / Segment / Plane (using cfg.p0, cfg.p1)
        local p0 = raw_type(cfg.p0) == "table" and cfg.p0 or { cx, cy, cz }
        local p0x, p0y, p0z = safe_num(p0[1], cx), safe_num(p0[2], cy), safe_num(p0[3], cz)
        local p1 = raw_type(cfg.p1) == "table" and cfg.p1 or nil
        local is_plane = (cfg.plane == true or cfg.plane == 1 or cfg.submode == 2)
        if is_plane then
            local nx, ny, nz
            if p1 then
                nx, ny, nz = vec3_norm(safe_num(p1[1], p0x) - p0x, safe_num(p1[2], p0y - 1.0) - p0y, safe_num(p1[3], p0z) - p0z)
            elseif raw_type(cfg.normal) == "table" then
                nx, ny, nz = vec3_norm(cfg.normal[1], cfg.normal[2], cfg.normal[3])
            else
                nx, ny, nz = 0.0, -1.0, 0.0
            end
            local sd = (x - p0x) * nx + (y - p0y) * ny + (z - p0z) * nz
            dx, dy, dz = nx, ny, nz
            if cfg.halfspace == true then
                if falloff <= 1e-6 then
                    w = (sd <= radius) and 1.0 or 0.0
                else
                    w = 1.0 - saturate((sd - radius) / falloff)
                end
            else
                local ad = math_abs(sd)
                w = (falloff <= 1e-6) and ((ad <= radius) and 1.0 or 0.0) or (1.0 - saturate((ad - radius) / falloff))
            end
        elseif p1 then
            local p1x, p1y, p1z = safe_num(p1[1], p0x), safe_num(p1[2], p0y), safe_num(p1[3], p0z)
            local vx, vy, vz = p1x - p0x, p1y - p0y, p1z - p0z
            local len2 = vx * vx + vy * vy + vz * vz
            local qx, qy, qz = p0x, p0y, p0z
            if len2 > 1e-12 then
                local proj = ((x - p0x) * vx + (y - p0y) * vy + (z - p0z) * vz) / len2
                if cfg.infinite_line ~= true and cfg.submode ~= 1 then
                    proj = saturate(proj)
                end
                qx, qy, qz = p0x + vx * proj, p0y + vy * proj, p0z + vz * proj
            end
            local rx, ry, rz = x - qx, y - qy, z - qz
            local d = math_sqrt(rx * rx + ry * ry + rz * rz)
            if d > 1e-6 then dx, dy, dz = rx / d, ry / d, rz / d else dx, dy, dz = 0.0, -1.0, 0.0 end
            w = (falloff <= 1e-6) and ((d <= radius) and 1.0 or 0.0) or (1.0 - saturate((d - radius) / falloff))
        else
            local rx, ry, rz = x - p0x, y - p0y, z - p0z
            local d = math_sqrt(rx * rx + ry * ry + rz * rz)
            if d > 1e-6 then dx, dy, dz = rx / d, ry / d, rz / d else dx, dy, dz = 0.0, -1.0, 0.0 end
            w = (falloff <= 1e-6) and ((d <= radius) and 1.0 or 0.0) or (1.0 - saturate((d - radius) / falloff))
        end
    elseif shape == 2 then
        -- 2 = 3D Curl / fBm Noise
        local freq = math_max(safe_num(cfg.noise_freq, 0.004), 1e-5)
        local spd = safe_num(cfg.noise_speed, 0.5)
        local oct = clamp_int(cfg.octaves, 1, 5, 3)
        local seed = safe_num(cfg.seed, 1.0)
        local nx = (x - cx) * freq
        local ny = (y - cy) * freq
        local nz = (z - cz) * freq + time * spd
        local fval = eval_fbm3(nx, ny, nz, oct, seed)
        w = saturate(fval * 0.5 + 0.5)
        -- Finite-difference curl of 3-component potential field
        local eps = 0.04
        local px1 = eval_fbm3(nx, ny + eps, nz, 2, seed + 11.3)
        local px0 = eval_fbm3(nx, ny - eps, nz, 2, seed + 11.3)
        local py1 = eval_fbm3(nx, ny, nz + eps, 2, seed + 23.7)
        local py0 = eval_fbm3(nx, ny, nz - eps, 2, seed + 23.7)
        local pz1 = eval_fbm3(nx + eps, ny, nz, 2, seed + 37.1)
        local pz0 = eval_fbm3(nx - eps, ny, nz, 2, seed + 37.1)
        local qx1 = eval_fbm3(nx + eps, ny, nz, 2, seed + 11.3)
        local qx0 = eval_fbm3(nx - eps, ny, nz, 2, seed + 11.3)
        local qy1 = eval_fbm3(nx, ny + eps, nz, 2, seed + 23.7)
        local qy0 = eval_fbm3(nx, ny - eps, nz, 2, seed + 23.7)
        local qz1 = eval_fbm3(nx, ny, nz + eps, 2, seed + 37.1)
        local qz0 = eval_fbm3(nx, ny, nz - eps, 2, seed + 37.1)
        dx, dy, dz = vec3_norm((qz1 - qz0) - (py1 - py0), (px1 - px0) - (pz1 - pz0), (qy1 - qy0) - (qx1 - qx0))
        if cfg.bounded == true then
            local rx, ry, rz = x - cx, y - cy, z - cz
            local d = math_sqrt(rx * rx + ry * ry + rz * rz)
            local env = (falloff <= 1e-6) and ((d <= radius) and 1.0 or 0.0) or (1.0 - saturate((d - radius) / falloff))
            w = w * env
        end
    elseif shape == 3 then
        -- 3 = Ring Focus (radial ring + optional angular sector)
        local rx, ry, rz = x - cx, y - cy, z - cz
        local r2d = math_sqrt(rx * rx + ry * ry)
        local r3d = math_sqrt(rx * rx + ry * ry + rz * rz)
        local dist_r = (cfg.ring_3d == true) and r3d or r2d
        local band_w = math_max(falloff, 1.0)
        local wr = 1.0 - saturate(math_abs(dist_r - radius) / band_w)
        local arc_deg = clamp(safe_num(cfg.ring_arc, 360.0), 1.0, 360.0)
        local wa = 1.0
        if arc_deg < 359.5 then
            local target_deg = safe_num(cfg.ring_angle, 0.0)
            local cur_deg = math_atan2(ry, rx) * RAD2DEG
            local diff = ((cur_deg - target_deg + 180.0) % 360.0) - 180.0
            local half_arc = arc_deg * 0.5
            local a_fade = math_max(safe_num(cfg.ring_arc_fade, 15.0), 1e-4)
            wa = 1.0 - saturate((math_abs(diff) - half_arc) / a_fade)
        end
        w = wr * wa
        if r2d > 1e-6 then dx, dy, dz = rx / r2d, ry / r2d, 0.0 else dx, dy, dz = 1.0, 0.0, 0.0 end
    elseif shape == 4 then
        -- 4 = Camera DOF Focus
        local cam = nil
        if raw_type(obj) == "table" and raw_type(obj.getoption) == "function" then
            local ok, cp = pcall(obj.getoption, "camera_param")
            if ok and raw_type(cp) == "table" then cam = cp end
        end
        local cam_x = safe_num(cam and cam.x, 0.0)
        local cam_y = safe_num(cam and cam.y, 0.0)
        local cam_z = safe_num(cam and cam.z, -1024.0)
        local tx = safe_num(cam and cam.tx, 0.0)
        local ty = safe_num(cam and cam.ty, 0.0)
        local tz = safe_num(cam and cam.tz, 0.0)
        local fx, fy, fz = vec3_norm(tx - cam_x, ty - cam_y, tz - cam_z)
        local wx = x + (raw_type(obj) == "table" and safe_num(obj.x, 0.0) or 0.0)
        local wy = y + (raw_type(obj) == "table" and safe_num(obj.y, 0.0) or 0.0)
        local wz = z + (raw_type(obj) == "table" and safe_num(obj.z, 0.0) or 0.0)
        local depth = (wx - cam_x) * fx + (wy - cam_y) * fy + (wz - cam_z) * fz
        local focus_dist = safe_num(cfg.focus_dist, radius > 1.0 and radius or 1024.0)
        local dof_range = math_max(falloff, 1.0)
        w = 1.0 - saturate(math_abs(depth - focus_dist) / dof_range)
        dx, dy, dz = fx, fy, fz
    elseif shape == 5 then
        -- 5 = Audio Beat / Band
        w = eval_audio_weight(obj, cfg, idx, total)
        local rx, ry, rz = x - cx, y - cy, z - cz
        local d = math_sqrt(rx * rx + ry * ry + rz * rz)
        if d > 1e-6 then dx, dy, dz = rx / d, ry / d, rz / d else dx, dy, dz = 0.0, -1.0, 0.0 end
    elseif shape == 6 then
        -- 6 = Modulator Bus Slot (_G._AUL2_BUS.modulators[1..16])
        local slot = math_floor(safe_num(cfg.slot, 0) + 0.5)
        if slot >= 1 and slot <= 16 then
            local g = _G._AUL2_BUS
            local mod = raw_type(g) == "table" and raw_type(g.modulators) == "table" and g.modulators[slot] or nil
            if raw_type(mod) == "number" then
                w = saturate(mod)
            elseif raw_type(mod) == "table" then
                local ctx_ok = true
                if raw_type(obj) == "table" then
                    if raw_type(mod.matches) == "function" then
                        ctx_ok = mod:matches(obj)
                    elseif mod.scene_id ~= nil and obj.scene_id ~= nil and mod.scene_id ~= obj.scene_id then
                        ctx_ok = false
                    end
                end
                if ctx_ok then
                    if raw_type(mod.eval) == "function" then
                        local ok, mv, mdx, mdy, mdz = pcall(mod.eval, obj, x, y, z, idx, total)
                        if ok and raw_type(mv) == "number" then
                            w = saturate(mv)
                            dx, dy, dz = safe_num(mdx, 0.0), safe_num(mdy, 0.0), safe_num(mdz, 0.0)
                        end
                    else
                        local mv = mod.val01
                        if mv == nil then mv = mod.value end
                        if mv == nil then mv = mod.v end
                        if mv == nil then mv = mod.weight end
                        if mv == nil then mv = mod.w end
                        w = saturate(safe_num(mv, 0.0))
                        dx = safe_num(mod.dx ~= nil and mod.dx or mod.x, 0.0)
                        dy = safe_num(mod.dy ~= nil and mod.dy or mod.y, 0.0)
                        dz = safe_num(mod.dz ~= nil and mod.dz or mod.z, 0.0)
                    end
                end
            end
        end
    elseif shape == 8 then
        -- A published TA field is already weighted by the source. Cloner
        -- controls below scale the response, including its normal push.
        if prepared_mask and prepared_mask.ta_sample then
            w,dx,dy,dz=prepared_mask.ta_sample(x,y,z,idx,total)
        else
            local B=get_aul2box()
            local bus=B and B.bus
            if not (obj and bus and bus.field_weight) then return 0,0,0,0 end
            local rec=bus.effect_field(obj,clamp_int(cfg.slot,1,8,1))
            w,dx,dy,dz=bus.field_weight(obj,rec,x+safe_num(obj.ox,0),y+safe_num(obj.oy,0),z+safe_num(obj.oz,0),idx,total)
        end
        if w==nil then return 0,0,0,0 end
        w=saturate(math_abs(w))
    else
        -- 7 = MaskBus Slot (_G._AUL2_BUS.masks[slot])
        local slot = clamp_int(cfg.slot, 1, 32, 1)
        local gx, gy
        w, gx, gy = sample_mask_slot(obj, slot, x, y, z, prepared_mask)
        dx, dy, dz = gx, gy, 0.0
    end

    if cfg.invert == true or cfg.invert == 1 then
        w = 1.0 - w
    end

    if cfg.ease_id ~= nil then
        w = eval_ease(obj, w, cfg.ease_id)
    elseif shape == 0 or shape == 1 or shape == 3 or shape == 4 then
        w = smoothstep01(w)
    end

    local strength = safe_num(cfg.strength, 1.0)
    w = saturate(w * strength)
    return w, safe_num(dx, 0.0), safe_num(dy, 0.0), safe_num(dz, 0.0)
end

-- Combine base weight & field weight:
-- 0=base, 1=mul, 2=add(clamped), 3=field_only, 4=sub(clamped), 5=max
function Field93.combine(w_base, w_field, mode)
    local a = saturate(w_base)
    local b = saturate(w_field)
    local m = clamp_int(mode, 0, 5, 1)
    if m == 0 then return a
    elseif m == 1 then return saturate(a * b)
    elseif m == 2 then return saturate(a + b)
    elseif m == 3 then return b
    elseif m == 4 then return saturate(a - b)
    else return (a >= b) and a or b end
end

-- ============================================================================
-- 4. Cloner — Unified MoGraph / AE-Style Distribution + Effector + Draw Engine
-- ============================================================================

local Cloner = {}

local function reorder_u(idx, count, order, seed)
    if count <= 1 then return 0.0 end
    local u = (idx - 1) / (count - 1)
    local o = clamp_int(order, 0, 4, 0)
    if o == 0 then return u
    elseif o == 1 then return 1.0 - u
    elseif o == 2 then return math_abs(u * 2.0 - 1.0)
    elseif o == 3 then return 1.0 - math_abs(u * 2.0 - 1.0)
    else
        local r0 = philox4x32_floats(idx, count, 17, 0, seed, 97)
        return r0
    end
end

local function get_time_delay()
    local B = get_aul2box()
    if B and raw_type(B.engine) == "table" then
        local ok_e, td = pcall(function() return B.engine.time_delay end)
        if ok_e and raw_type(td) == "table" and raw_type(td.push_frame) == "function" then
            return td
        end
        local ok_d, tdd = pcall(function() return B.engine.delay end)
        if ok_d and raw_type(tdd) == "table" and raw_type(tdd.push_frame) == "function" then
            return tdd
        end
    end
    local loaded = package and package.loaded and package.loaded.aul2_time_delay
    if raw_type(loaded) == "table" then
        if raw_type(loaded.TimeDelayCore) == "table" and raw_type(loaded.TimeDelayCore.push_frame) == "function" then
            return loaded.TimeDelayCore
        end
        if raw_type(loaded.push_frame) == "function" then return loaded end
    end
    if raw_type(require) == "function" then
        local ok, mod = pcall(require, "aul2_time_delay")
        if ok and raw_type(mod) == "table" then
            if raw_type(mod.TimeDelayCore) == "table" and raw_type(mod.TimeDelayCore.push_frame) == "function" then
                return mod.TimeDelayCore
            end
            if raw_type(mod.push_frame) == "function" then return mod end
        end
    end
    return nil
end

Cloner.get_time_delay = get_time_delay

local function map_indep_order_to_cloner(ord, rev)
    local o = math_floor(safe_num(ord, 0.0) + 0.5)
    local mapped = 0
    if o == 0 then mapped = 0
    elseif o == 1 then mapped = 1
    elseif o == 2 or o == 8 or o == 9 or o == 10 then mapped = 2
    elseif o == 3 then mapped = 3
    elseif o == 4 or o == 12 then mapped = 4
    else mapped = 0 end
    if rev then
        if mapped == 0 then mapped = 1
        elseif mapped == 1 then mapped = 0
        elseif mapped == 2 then mapped = 3
        elseif mapped == 3 then mapped = 2 end
    end
    return mapped
end

local function lookup_delay_override(obj, eff_count, cur_step_f, cur_mode, cur_order, cur_sp_freq, cur_seed)
    local step_f = clamp(safe_num(cur_step_f, 0.0), 0.0, 30.0)
    local mode = clamp_int(cur_mode, 0, 2, 0)
    local order = clamp_int(cur_order, 0, 4, 0)
    local sp_freq = safe_num(cur_sp_freq, 0.0)
    local d_seed = clamp_int(cur_seed, 0, 999999, 1)
    local rand_f = 0.0
    if step_f > 1e-4 or raw_type(obj) ~= "table" then
        return step_f, mode, order, sp_freq, d_seed, rand_f, false
    end
    local bus = _G._AUL2_BUS
    local ov_map = (raw_type(bus) == "table") and bus.cloner_delay_override or nil
    if raw_type(ov_map) ~= "table" then
        return step_f, mode, order, sp_freq, d_seed, rand_f, false
    end
    local sc_num = math_floor(safe_num(obj.scene_id, 0.0) + 0.5)
    local ly_num = math_floor(safe_num(obj.layer, 0.0) + 0.5)
    local lkey = tostring(sc_num) .. ":" .. tostring(ly_num)
    local ov = ov_map[lkey]
    if raw_type(ov) ~= "table" then
        ov = ov_map[tostring(obj.scene_id or 0) .. ":" .. tostring(obj.layer or 0)]
    end
    if raw_type(ov) ~= "table" then
        return step_f, mode, order, sp_freq, d_seed, rand_f, false
    end
    if ov.field and ov.field.matches and not ov.field.matches(ov.field,obj) then
        return step_f,mode,order,sp_freq,d_seed,rand_f,false
    end
    local cur_f = safe_num(obj.frame, 0.0)
    if raw_type(ov.frame) == "number" and ov.frame == ov.frame and math_abs(cur_f - ov.frame) > 2.0 then
        return step_f, mode, order, sp_freq, d_seed, rand_f, false
    end
    local fps = math_max(1.0, safe_num(obj.framerate, 60.0))
    local span_mode = math_floor(safe_num(ov.span, 0.0) + 0.5)
    local signed_val
    if span_mode == 1 then
        signed_val = safe_num(ov.total, 0.6)
        step_f = math_abs(signed_val) * fps / math_max(1, eff_count - 1)
    else
        signed_val = safe_num(ov.delay_ms, 60.0)
        step_f = math_abs(signed_val) * 0.001 * fps
    end
    step_f = clamp(step_f, 0.0, 30.0)
    if step_f <= 1e-4 then
        return 0.0, mode, order, sp_freq, d_seed, 0.0, false
    end
    local rev = (ov.rev == true or safe_num(ov.rev, 0.0) >= 0.5)
    if signed_val < 0.0 then rev = not rev end
    order = map_indep_order_to_cloner(ov.order, rev)
    mode = 0 -- BOTH animated pose lag + 64-frame VRAM video time-echo
    local spr = safe_num(ov.spr, 0.0)
    if spr > 0.0 and sp_freq <= 1e-4 then
        sp_freq = 1.5 + (clamp(spr, 0.0, 100.0) / 100.0) * 4.5
    end
    if raw_type(ov.seed) == "number" and ov.seed == ov.seed then
        d_seed = clamp_int(ov.seed, 0, 999999, d_seed)
    end
    local r_ms = math_max(0.0, safe_num(ov.rand, 0.0))
    if r_ms > 1e-4 then
        rand_f = clamp(r_ms * 0.001 * fps, 0.0, 30.0)
    end
    return step_f, mode, order, sp_freq, d_seed, rand_f, true, ov.field, rev
end

Cloner.resolve_delay_override = lookup_delay_override

local function eval_stagger_factor(obj, idx, count, cfg, dt_sec)
    local prog = clamp(safe_num(cfg.progress, 1.0), 0.0, 1.0)
    local delay = clamp(safe_num(cfg.delay, 0.0), 0.0, 0.95)
    local order = clamp_int(cfg.delay_order, 0, 4, 0)
    local seed = clamp_int(cfg.seed, 0, 999999, 1)

    if dt_sec and dt_sec > 1e-5 and prog < 0.99999 then
        local total_t = math_max(0.25, raw_type(obj) == "table" and safe_num(obj.totaltime, 1.0) or 1.0)
        prog = saturate(prog - dt_sec / total_t)
    end

    -- Cross-track TimeDelayCore hook (published bus or direct canonical module)
    local g = _G._AUL2_BUS
    local delay_fn = (raw_type(g) == "table" and raw_type(g.delay_eval) == "function") and g.delay_eval or nil
    if not delay_fn and delay > 1e-5 then
        local ok_td, td = pcall(require, "aul2_time_delay")
        if ok_td and raw_type(td) == "table" and raw_type(td.TimeDelayCore) == "table" then
            delay_fn = td.TimeDelayCore.eval_stagger
        end
    end
    if delay > 1e-5 and raw_type(delay_fn) == "function" then
        local ok, v = pcall(delay_fn, obj, idx - 1, count, {
            order = order,
            seed = seed,
            delay_ms = delay * 1000.0,
            time = prog * math_max(0.25, raw_type(obj) == "table" and safe_num(obj.totaltime, 1.0) or 1.0),
            spring_omega = (safe_num(cfg.spring_freq, 0.0) > 1e-4) and (safe_num(cfg.spring_freq, 0.0) * TWO_PI) or nil,
            spring_zeta = (safe_num(cfg.spring_zeta, 0.0) > 1e-4) and safe_num(cfg.spring_zeta, 0.6) or nil,
        })
        if ok then
            if raw_type(v) == "number" and v == v then
                return clamp(v, 0.0, 2.0)
            elseif raw_type(v) == "table" then
                local sv = (safe_num(cfg.spring_freq, 0.0) > 1e-4 and raw_type(v.spring_val) == "number") and v.spring_val or v.progress
                if raw_type(sv) == "number" and sv == sv then
                    return clamp(sv, 0.0, 2.0)
                end
            end
        end
    end

    if prog >= 0.99999 and delay <= 1e-5 then return 1.0 end
    if prog <= 1e-6 then return 0.0 end

    local u_ord = reorder_u(idx, count, order, seed)
    local local_p
    if delay <= 1e-5 then
        local_p = prog
    else
        local window = math_max(1.0 - delay, 0.05)
        local_p = saturate((prog - u_ord * delay) / window)
    end

    local sp_zeta = safe_num(cfg.spring_zeta, 0.0)
    local sp_freq = safe_num(cfg.spring_freq, 0.0)
    if sp_zeta > 1e-4 and sp_freq > 1e-4 then
        return clamp(eval_spring_step(local_p, sp_freq * TWO_PI, sp_zeta), 0.0, 2.0)
    end
    return smoothstep01(local_p)
end

function Cloner.compute_transforms(obj, cfg)
    cfg = raw_type(cfg) == "table" and cfg or {}
    local layout = clamp_int(cfg.layout, 0, 6, 0)
    local seed = clamp_int(cfg.seed, 0, 999999, 1)
    local centered = (cfg.center ~= false and cfg.center ~= 0)

    local count = clamp_int(cfg.count, 1, 1024, 8)
    local nx = clamp_int(cfg.nx, 1, 32, 4)
    local ny = clamp_int(cfg.ny, 1, 32, 3)
    local nz = clamp_int(cfg.nz, 1, 32, 1)
    if layout == 1 then
        count = math_min(nx * ny * nz, 2048)
    end

    local sx_step = safe_num(cfg.step_x, 120.0)
    local sy_step = safe_num(cfg.step_y, 0.0)
    local sz_step = safe_num(cfg.step_z, 0.0)
    if layout == 1 then
        sy_step = safe_num(cfg.step_y, 120.0)
        sz_step = safe_num(cfg.step_z, 120.0)
    end

    local radius = safe_num(cfg.radius, 240.0)
    local radius_end = safe_num(cfg.radius_end, radius)
    local arc_deg = safe_num(cfg.arc_deg, 360.0)
    local phase_rad = safe_num(cfg.phase_deg, 0.0) * DEG2RAD
    local turns = safe_num(cfg.turns, 2.0)
    local height = safe_num(cfg.height, 360.0)
    local plane_axis = clamp_int(cfg.plane_axis, 0, 2, 0) -- 0=XY, 1=XZ, 2=YZ

    local step_rx = safe_num(cfg.step_rx, 0.0)
    local step_ry = safe_num(cfg.step_ry, 0.0)
    local step_rz = safe_num(cfg.step_rz, 0.0)
    local step_scale = safe_num(cfg.step_scale, 0.0) -- delta per clone in fractional units (e.g. -0.05)
    local step_alpha = safe_num(cfg.step_alpha, 0.0) -- delta per clone in fractional units
    local base_scale = math_max(safe_num(cfg.base_scale, 1.0), 0.0)
    local base_alpha = clamp(safe_num(cfg.base_alpha, 1.0), 0.0, 1.0)

    local orient = (cfg.orient == true or cfg.orient == 1)
    local bank_deg = safe_num(cfg.bank, 0.0)
    local billboard = (cfg.billboard == true or cfg.billboard == 1)

    -- PathBus setup for layout 5
    local path_entry = nil
    local trim0 = clamp(safe_num(cfg.trim0, 0.0), 0.0, 1.0)
    local trim1 = clamp(safe_num(cfg.trim1, 1.0), 0.0, 1.0)
    local path_offset = safe_num(cfg.path_offset, 0.0)
    local path_loop = (cfg.path_loop == true or cfg.path_loop == 1)
    local path_world = (cfg.use_path_origin == true or cfg.use_path_origin == 1)
    local path_ox, path_oy, path_oz = 0.0, 0.0, 0.0
    if layout == 5 then
        if raw_type(cfg.path) == "table" then
            path_entry = cfg.path
        elseif cfg.allow_stale_path == true then
            path_entry = PathBus.get(cfg.path_slot or 1)
        else
            path_entry = PathBus.current(obj, cfg.path_slot or 1)
        end
        if path_entry and path_world and raw_type(obj) == "table" then
            path_ox = safe_num(path_entry.ox, 0.0) - safe_num(obj.x, 0.0)
            path_oy = safe_num(path_entry.oy, 0.0) - safe_num(obj.y, 0.0)
            path_oz = safe_num(path_entry.oz, 0.0) - safe_num(obj.z, 0.0)
        end
    end

    -- Field93 & MaskBus effector config
    local fcfg = raw_type(cfg.field) == "table" and cfg.field or nil
    local f_mode = fcfg and clamp_int(fcfg.mode, 0, 5, 1) or 0
    local f_active = (fcfg ~= nil and f_mode ~= 0)
    local mask_slot = clamp_int(cfg.mask_slot, 0, 32, 0)
    local mask_combine = clamp_int(cfg.mask_combine, 0, 5, 1)
    local mask_invert = (cfg.mask_invert == true or cfg.mask_invert == 1)
    -- Prepare the CPU view just once per batch. A missing/expired mask is a no-op.
    local field_view = f_active and fcfg.shape == 7 and mask_record(obj, fcfg.slot or 1) or false
    if f_active and fcfg.shape == 7 and not field_view then f_active = false end
    local mask_view = mask_slot > 0 and mask_combine ~= 0 and mask_record(obj, mask_slot)
    local mask_cfg = mask_view and { shape = 7, slot = mask_slot, invert = mask_invert, strength = 1.0 } or nil

    local fx_ox = fcfg and safe_num(fcfg.ox, 0.0) or 0.0
    local fx_oy = fcfg and safe_num(fcfg.oy, 0.0) or 0.0
    local fx_oz = fcfg and safe_num(fcfg.oz, 0.0) or 0.0
    local fx_push = fcfg and safe_num(fcfg.push, 0.0) or 0.0
    local fx_rx = fcfg and safe_num(fcfg.rx, 0.0) or 0.0
    local fx_ry = fcfg and safe_num(fcfg.ry, 0.0) or 0.0
    local fx_rz = fcfg and safe_num(fcfg.rz, 0.0) or 0.0
    local fx_scale = fcfg and safe_num(fcfg.scale, 0.0) or 0.0
    local fx_alpha = fcfg and safe_num(fcfg.alpha, 0.0) or 0.0

    -- Global rotation quaternion
    local g_rx = safe_num(cfg.rot_x, 0.0)
    local g_ry = safe_num(cfg.rot_y, 0.0)
    local g_rz = safe_num(cfg.rot_z, 0.0)
    local has_grot = (math_abs(g_rx) > 1e-5 or math_abs(g_ry) > 1e-5 or math_abs(g_rz) > 1e-5)
    local gqw, gqx, gqy, gqz = 1.0, 0.0, 0.0, 0.0
    if has_grot then
        gqw, gqx, gqy, gqz = quat_from_euler_zyx_deg(g_rx, g_ry, g_rz)
    end

    -- Camera info (for billboard & depth sort)
    local cam = nil
    local cam_mode = 0
    if raw_type(obj) == "table" and raw_type(obj.getoption) == "function" then
        local ok_m, cm = pcall(obj.getoption, "camera_mode")
        if ok_m and raw_type(cm) == "number" then cam_mode = cm end
        if billboard or cfg.depth_sort == true or (cfg.depth_sort ~= false and cam_mode ~= 0) then
            local ok_c, cp = pcall(obj.getoption, "camera_param")
            if ok_c and raw_type(cp) == "table" then cam = cp end
        end
    end
    local cam_x = safe_num(cam and cam.x, 0.0)
    local cam_y = safe_num(cam and cam.y, 0.0)
    local cam_z = safe_num(cam and cam.z, -1024.0)
    local cam_tx = safe_num(cam and cam.tx, 0.0)
    local cam_ty = safe_num(cam and cam.ty, 0.0)
    local cam_tz = safe_num(cam and cam.tz, 0.0)
    local view_x, view_y, view_z = vec3_norm(cam_tx - cam_x, cam_ty - cam_y, cam_tz - cam_z)
    local obj_wx = raw_type(obj) == "table" and safe_num(obj.x, 0.0) or 0.0
    local obj_wy = raw_type(obj) == "table" and safe_num(obj.y, 0.0) or 0.0
    local obj_wz = raw_type(obj) == "table" and safe_num(obj.z, 0.0) or 0.0

    local sc_x = math_abs(safe_num(cfg.scatter_x, radius))
    local sc_y = math_abs(safe_num(cfg.scatter_y, radius))
    local sc_z = math_abs(safe_num(cfg.scatter_z, radius))
    local sc_rot = math_abs(safe_num(cfg.scatter_rot, 0.0))
    local sc_scl = math_abs(safe_num(cfg.scatter_scale, 0.0))

    -- Clone Delay (TimeDelayCore x Cloner engine link: per-clone frame delay & animated pose stagger)
    local eff_step_f, eff_d_mode, eff_d_order, eff_sp_freq, eff_d_seed, eff_rand_f, ov_applied, ov_field, ov_rev =
        lookup_delay_override(obj, count, cfg.clone_delay_f, cfg.clone_delay_mode, cfg.delay_order, cfg.spring_freq, cfg.delay_seed or seed)
    if not ov_applied then
        eff_rand_f = clamp(safe_num(cfg.clone_delay_rand_f, 0.0), 0.0, 30.0)
        eff_d_seed = clamp_int(cfg.delay_seed, 0, 999999, seed)
    end
    local stagger_cfg = cfg
    if ov_applied and (eff_d_order ~= clamp_int(cfg.delay_order, 0, 4, 0) or math_abs(eff_sp_freq - safe_num(cfg.spring_freq, 0.0)) > 1e-5) then
        stagger_cfg = {
            progress = cfg.progress,
            delay = cfg.delay,
            delay_order = eff_d_order,
            seed = eff_d_seed,
            spring_freq = eff_sp_freq,
            spring_zeta = cfg.spring_zeta,
        }
    end
    local dly = {
        step_f   = eff_step_f,
        rand_f   = eff_rand_f,
        mode     = eff_d_mode,
        order    = eff_d_order,
        seed     = eff_d_seed,
        fps      = clamp(raw_type(obj) == "table" and obj.framerate or 60.0, 1.0, 240.0),
        t_now    = raw_type(obj) == "table" and safe_num(obj.time, 0.0) or 0.0,
        total_t  = math_max(1e-4, raw_type(obj) == "table" and safe_num(obj.totaltime, 1.0) or 1.0),
        has_gv   = raw_type(obj) == "table" and raw_type(obj.getvalue) == "function",
    }
    dly.pose_on = (dly.step_f > 1e-4) and (dly.mode == 0 or dly.mode == 2)
    dly.time_on = (dly.step_f > 1e-4) and (dly.mode == 0 or dly.mode == 1)
    if f_active and fcfg.shape==8 then
        local B=get_aul2box()
        local bus=B and B.bus
        local rec=bus and bus.field_weight and bus.effect_field(obj,clamp_int(fcfg.slot,1,8,1))
        if rec then
            field_view={ta_sample=function(x,y,z,i,n)
                if has_grot then x,y,z=quat_rot(gqw,gqx,gqy,gqz,x,y,z) end
                local w,dx,dy,dz=bus.field_weight(obj,rec,x+safe_num(obj.ox,0),y+safe_num(obj.oy,0),z+safe_num(obj.oz,0),i,n)
                field_view.sign=w and w<0 and -1 or 1
                if has_grot and w then
                    dx,dy,dz=quat_rot(gqw,-gqx,-gqy,-gqz,safe_num(dx,0),safe_num(dy,0),safe_num(dz,0))
                end
                return w,dx,dy,dz
            end}
        else
            f_active=false
        end
    end
    if ov_field and safe_num(ov_field.field_mix,1)>0 and count>1 then
        local B=get_aul2box()
        local bus=B and B.bus
        local rec=bus and bus.field_delay and bus.effect_field(obj,ov_field.field_slot)
        if rec then
            -- Evaluate the undelayed clone centre. The time offset may move
            -- it along the curve but must not feed back into field sampling.
            function dly.adjust(i,frames,x,y,z)
                if has_grot then x,y,z=quat_rot(gqw,gqx,gqy,gqz,x,y,z) end
                local base=reorder_u(i,count,dly.order,dly.seed)
                local u=ov_rev and dly.order~=4 and (1-base) or base
                u=bus.field_delay(obj,rec,ov_field,u,x+safe_num(obj.ox,0),y+safe_num(obj.oy,0),z+safe_num(obj.oz,0),i,count)
                if ov_rev then u=1-u end
                frames=math_max(0,frames+(u-base)*(count-1)*dly.step_f)
                local dt=frames/dly.fps
                return frames,dt,math_max(0,dly.t_now-dt)
            end
        end
    end
    if dly.pose_on and dly.has_gv then
        local function gv0(k, def)
            local ok_v, val = pcall(obj.getvalue, k, dly.t_now)
            return (ok_v and raw_type(val) == "number" and val == val) and val or def
        end
        dly.bx, dly.by, dly.bz = gv0("x", 0.0), gv0("y", 0.0), gv0("z", 0.0)
        dly.brx, dly.bry, dly.brz = gv0("rx", 0.0), gv0("ry", 0.0), gv0("rz", 0.0)
        dly.bzm = math_max(1e-3, gv0("zoom", 100.0))
        dly.bal = math_max(1e-3, gv0("alpha", 1.0))
    end

    local items = {}
    local inv_cm1 = (count > 1) and (1.0 / (count - 1)) or 0.0

    for i = 1, count do
        local u = (i - 1) * inv_cm1
        local delay_frames = 0.0
        local dt_sec = 0.0
        local t_delayed = dly.t_now
        if dly.step_f > 1e-4 and count > 1 then
            delay_frames = reorder_u(i, count, dly.order, dly.seed) * (count - 1) * dly.step_f
            if dly.rand_f > 1e-4 then
                local rr = philox4x32_floats(i, dly.seed, 313, 0, dly.seed + 53, 89)
                delay_frames = delay_frames + rr * dly.rand_f
            end
            dt_sec = delay_frames / dly.fps
            t_delayed = math_max(0.0, dly.t_now - dt_sec)
        end
        local x, y, z = 0.0, 0.0, 0.0
        local rx, ry, rz = 0.0, 0.0, 0.0
        local sx, sy = base_scale, base_scale
        local alpha = base_alpha

        if layout == 0 then
            -- 0 = Linear
            local k = centered and ((i - 1) - (count - 1) * 0.5) or (i - 1)
            x, y, z = k * sx_step, k * sy_step, k * sz_step
        elseif layout == 1 then
            -- 1 = 2D/3D Grid
            local idx0 = i - 1
            local ix = idx0 % nx
            local iy = math_floor(idx0 / nx) % ny
            local iz = math_floor(idx0 / (nx * ny))
            local cx0 = centered and ((nx - 1) * 0.5) or 0.0
            local cy0 = centered and ((ny - 1) * 0.5) or 0.0
            local cz0 = centered and ((nz - 1) * 0.5) or 0.0
            x = (ix - cx0) * sx_step
            y = (iy - cy0) * sy_step
            z = (iz - cz0) * sz_step
        elseif layout == 2 then
            -- 2 = Radial / Ring
            local denom = (math_abs(arc_deg) >= 359.5) and count or math_max(count - 1, 1)
            local ang = phase_rad + ((i - 1) / denom) * (arc_deg * DEG2RAD)
            local ca, sa = math_cos(ang), math_sin(ang)
            if plane_axis == 0 then
                x, y, z = ca * radius, sa * radius, 0.0
                if orient then rz = ang * RAD2DEG + 90.0 end
            elseif plane_axis == 1 then
                x, y, z = ca * radius, 0.0, sa * radius
                if orient then ry = -ang * RAD2DEG + 90.0 end
            else
                x, y, z = 0.0, ca * radius, sa * radius
                if orient then rx = ang * RAD2DEG end
            end
        elseif layout == 3 then
            -- 3 = 3D Helix
            local rad = radius + (radius_end - radius) * u
            local ang = phase_rad + u * turns * TWO_PI
            local ca, sa = math_cos(ang), math_sin(ang)
            x = ca * rad
            y = (u - 0.5) * height
            z = sa * rad
            if orient then
                local tx, ty, tz = vec3_norm(-sa * rad * turns * TWO_PI, height, ca * rad * turns * TWO_PI)
                local nx_h, ny_h, nz_h = vec3_norm(ca, 0.0, sa)
                local bx_h, by_h, bz_h = vec3_norm(vec3_cross(tx, ty, tz, nx_h, ny_h, nz_h))
                nx_h, ny_h, nz_h = vec3_norm(vec3_cross(bx_h, by_h, bz_h, tx, ty, tz))
                rx, ry, rz = basis_to_euler_zyx_deg(tx, ty, tz, nx_h, ny_h, nz_h, bx_h, by_h, bz_h)
            end
        elseif layout == 4 then
            -- 4 = Fibonacci Sphere
            local fy = 1.0 - (2.0 * (i - 0.5) / count)
            local r_xz = math_sqrt(math_max(0.0, 1.0 - fy * fy))
            local theta = GOLDEN_ANGLE * (i - 1) + phase_rad
            local nx_s = math_cos(theta) * r_xz
            local ny_s = fy
            local nz_s = math_sin(theta) * r_xz
            x, y, z = nx_s * radius, ny_s * radius, nz_s * radius
            if orient then
                local qw, qx, qy, qz = quat_shortest_arc(0.0, 0.0, -1.0, nx_s, ny_s, nz_s)
                rx, ry, rz = quat_to_euler_zyx_deg(qw, qx, qy, qz)
            end
        elseif layout == 5 then
            -- 5 = PathBus Distribution
            local raw_u = trim0 + (trim1 - trim0) * u + path_offset
            if dly.adjust then
                local v=((path_entry and path_entry.closed) or path_loop) and raw_u%1 or saturate(raw_u)
                if path_entry then
                    local px,py,pz=PathBus.sample(path_entry,v)
                    x,y,z=px+path_ox,py+path_oy,pz+path_oz
                else
                    x=(v-.5)*radius*2
                end
                delay_frames,dt_sec,t_delayed=dly.adjust(i,delay_frames,x,y,z)
            end
            if dly.pose_on and dt_sec > 1e-5 and (math_abs(path_offset) > 1e-5 or path_loop) then
                raw_u = raw_u - (dt_sec / dly.total_t) * (math_abs(path_offset) > 1e-5 and path_offset or 1.0)
            end
            local sample_u
            if (path_entry and path_entry.closed) or path_loop then
                sample_u = raw_u % 1.0
                if sample_u < 0.0 then sample_u = sample_u + 1.0 end
            else
                sample_u = saturate(raw_u)
            end
            if path_entry then
                local px, py, pz, tx, ty, tz, nx_p, ny_p, nz_p, bx_p, by_p, bz_p, kappa = PathBus.sample(path_entry, sample_u)
                x, y, z = px + path_ox, py + path_oy, pz + path_oz
                if orient then
                    if math_abs(bank_deg) > 1e-4 then
                        local bank_rad = (bank_deg * DEG2RAD) * clamp(kappa * 80.0, -2.5, 2.5)
                        local cb, sb = math_cos(bank_rad), math_sin(bank_rad)
                        local nnx = nx_p * cb + bx_p * sb
                        local nny = ny_p * cb + by_p * sb
                        local nnz = nz_p * cb + bz_p * sb
                        local nbx = -nx_p * sb + bx_p * cb
                        local nby = -ny_p * sb + by_p * cb
                        local nbz = -nz_p * sb + bz_p * cb
                        nx_p, ny_p, nz_p, bx_p, by_p, bz_p = nnx, nny, nnz, nbx, nby, nbz
                    end
                    rx, ry, rz = basis_to_euler_zyx_deg(tx, ty, tz, nx_p, ny_p, nz_p, bx_p, by_p, bz_p)
                end
            else
                -- Graceful fallback when PathBus slot is empty
                x = (sample_u - 0.5) * radius * 2.0
                y, z = 0.0, 0.0
            end
        else
            -- 6 = Deterministic Philox 3D Scatter
            local r0, r1, r2, r3 = philox4x32_floats(i, seed, 101, 0, seed + 13, 37)
            local r4, r5, r6, r7 = philox4x32_floats(i, seed, 211, 1, seed + 29, 71)
            x = (r0 * 2.0 - 1.0) * sc_x
            y = (r1 * 2.0 - 1.0) * sc_y
            z = (r2 * 2.0 - 1.0) * sc_z
            if sc_rot > 1e-4 then
                rx = (r4 * 2.0 - 1.0) * sc_rot
                ry = (r5 * 2.0 - 1.0) * sc_rot
                rz = (r6 * 2.0 - 1.0) * sc_rot
            end
            if sc_scl > 1e-4 then
                local sm = math_max(0.05, 1.0 + (r7 * 2.0 - 1.0) * sc_scl)
                sx, sy = sx * sm, sy * sm
            end
            local _ = r3 -- reserved deterministic lane
        end

        if dly.adjust and layout~=5 then
            delay_frames,dt_sec,t_delayed=dly.adjust(i,delay_frames,x,y,z)
        end
        -- Step progression
        local step_k = i - 1
        rx = rx + step_rx * step_k
        ry = ry + step_ry * step_k
        rz = rz + step_rz * step_k
        if math_abs(step_scale) > 1e-6 then
            local sm = math_max(0.0, 1.0 + step_scale * step_k)
            sx, sy = sx * sm, sy * sm
        end
        if math_abs(step_alpha) > 1e-6 then
            alpha = saturate(alpha + step_alpha * step_k)
        end

        -- Pose / Animation stagger cascade from object timeline keyframes
        if dly.pose_on and dt_sec > 1e-5 and dly.has_gv then
            local function gvd(k, def)
                local ok_v, val = pcall(obj.getvalue, k, t_delayed)
                return (ok_v and raw_type(val) == "number" and val == val) and val or def
            end
            x = x + (gvd("x", dly.bx) - dly.bx)
            y = y + (gvd("y", dly.by) - dly.by)
            z = z + (gvd("z", dly.bz) - dly.bz)
            rx = rx + (gvd("rx", dly.brx) - dly.brx)
            ry = ry + (gvd("ry", dly.bry) - dly.bry)
            rz = rz + (gvd("rz", dly.brz) - dly.brz)
            local zr = clamp(gvd("zoom", dly.bzm) / dly.bzm, 0.0, 8.0)
            sx, sy = sx * zr, sy * zr
            alpha = saturate(alpha * clamp(gvd("alpha", dly.bal) / dly.bal, 0.0, 2.0))
        end

        -- TimeDelay / Stagger + Spring pop-in response
        local st_fac = eval_stagger_factor(obj, i, count, stagger_cfg, dly.pose_on and dt_sec or 0.0)
        if st_fac < 0.99999 then
            sx = sx * st_fac
            sy = sy * st_fac
            alpha = saturate(alpha * saturate(st_fac * 2.0))
        end

        -- Field93 + MaskBus effector evaluation (with delayed wave/noise time when pose delay is active)
        local weight = 0.0
        local fdx, fdy, fdz = 0.0, 0.0, 0.0
        if f_active then
            local wf
            if dly.pose_on and dt_sec > 1e-5 then
                local prev_ft = fcfg.time
                fcfg.time = t_delayed
                wf, fdx, fdy, fdz = Field93.eval(obj, x, y, z, i, count, fcfg, field_view)
                fcfg.time = prev_ft
            else
                wf, fdx, fdy, fdz = Field93.eval(obj, x, y, z, i, count, fcfg, field_view)
            end
            -- Additional and maximum influence operate on the displacement
            -- still pending in the stagger. A settled clone has none left.
            local base = (f_mode == 2 or f_mode == 5) and (1.0 - saturate(st_fac)) or 1.0
            weight = Field93.combine(base, wf, f_mode)
        end
        if mask_cfg then
            local wm, mdx, mdy, mdz = Field93.eval(obj, x, y, z, i, count, mask_cfg, mask_view)
            if f_active then
                weight = Field93.combine(weight, wm, mask_combine)
            else
                weight = wm
                fdx, fdy, fdz = mdx, mdy, mdz
            end
        end

        if weight > 1e-6 then
            if f_active then
                local signed=(fcfg.shape==8 and field_view.sign or 1)*weight
                x = x + (fx_ox + fdx * fx_push) * signed
                y = y + (fx_oy + fdy * fx_push) * signed
                z = z + (fx_oz + fdz * fx_push) * signed
                rx = rx + fx_rx * signed
                ry = ry + fx_ry * signed
                rz = rz + fx_rz * signed
                local fs = math_max(0.0, 1.0 + fx_scale * signed)
                sx, sy = sx * fs, sy * fs
                alpha = saturate(alpha * math_max(0.0, 1.0 + fx_alpha * weight))
            elseif mask_cfg then
                -- MaskBus standalone modulates clone visibility/scale cleanly
                alpha = saturate(alpha * weight)
            end
        elseif mask_cfg and not f_active then
            alpha = 0.0
        end

        -- Apply global rotation
        if has_grot then
            x, y, z = quat_rot(gqw, gqx, gqy, gqz, x, y, z)
            local lqw, lqx, lqy, lqz = quat_from_euler_zyx_deg(rx, ry, rz)
            local cqw, cqx, cqy, cqz = quat_mul(gqw, gqx, gqy, gqz, lqw, lqx, lqy, lqz)
            rx, ry, rz = quat_to_euler_zyx_deg(cqw, cqx, cqy, cqz)
        end

        -- Optional camera-facing billboard
        if billboard then
            local tox = cam_x - (obj_wx + x)
            local toy = cam_y - (obj_wy + y)
            local toz = cam_z - (obj_wz + z)
            local qw, qx, qy, qz = quat_shortest_arc(0.0, 0.0, -1.0, tox, toy, toz)
            local brx, bry, brz = quat_to_euler_zyx_deg(qw, qx, qy, qz)
            rx, ry, rz = brx, bry, brz + rz
        end

        local depth = (obj_wx + x - cam_x) * view_x + (obj_wy + y - cam_y) * view_y + (obj_wz + z - cam_z) * view_z
        items[i] = {
            x = safe_num(x, 0.0), y = safe_num(y, 0.0), z = safe_num(z, 0.0),
            rx = safe_num(rx, 0.0), ry = safe_num(ry, 0.0), rz = safe_num(rz, 0.0),
            sx = math_max(0.0, safe_num(sx, 1.0)), sy = math_max(0.0, safe_num(sy, 1.0)),
            alpha = saturate(alpha),
            u = u,
            idx = i,
            color_t = saturate(f_active and weight or u),
            weight = saturate(weight),
            delay_frames = delay_frames,
            t_delayed = t_delayed,
            _depth = depth,
        }
    end

    -- Depth sort back-to-front under AviUtl2 Camera Control (or when explicitly enabled)
    local do_sort = (cfg.depth_sort == true) or (cfg.depth_sort ~= false and cam_mode ~= 0)
    if do_sort and #items > 1 then
        tbl_sort(items, function(a, b)
            if math_abs(a._depth - b._depth) < 1e-6 then return a.idx < b.idx end
            return a._depth > b._depth
        end)
    end
    for i = 1, #items do items[i]._depth = nil end
    return items,dly.step_f,dly.mode
end

-- Draw clones cleanly via world-space obj.draw(...) by default (full scene viewport & Camera Control),
-- or canvas-local GPU sprite batching ONLY when caller explicitly passes opts.gpu_batch == "canvas"
function Cloner.draw(obj, items, opts)
    if raw_type(obj) ~= "table" or raw_type(items) ~= "table" then return 0 end
    local n = #items
    if n == 0 then
        if opts and opts.hide_empty then obj.alpha = 0.0 end
        return 0
    end

    opts = raw_type(opts) == "table" and opts or {}

    local d_step_f = clamp(safe_num(opts.clone_delay_f, 0.0), 0.0, 30.0)
    local d_mode = clamp_int(opts.clone_delay_mode, 0, 2, 0)
    local has_item_delay = false
    if d_step_f <= 1e-4 and (d_mode == 0 or d_mode == 1) then
        for i = 1, n do
            if safe_num(items[i].delay_frames, 0.0) > 1e-4 then
                has_item_delay = true
                break
            end
        end
    end
    local time_echo_on = ((d_step_f > 1e-4) or has_item_delay) and (d_mode == 0 or d_mode == 1)

    -- Canvas-local GPU sprite batching clips inside object's w*h canvas; opt-in only via gpu_batch == "canvas"
    if n > 128 and opts.gpu_batch == "canvas" and not opts.per_clone_time and not time_echo_on then
        local B = get_aul2box()
        local w = safe_num(obj.w, 0.0)
        local h = safe_num(obj.h, 0.0)
        if B and raw_type(B.render) == "table" and raw_type(B.render.sprites) == "function" and w > 0 and h > 0 then
            local uniform_a = nil
            local can_batch = true
            for i = 1, n do
                local it = items[i]
                if it.alpha > 1e-4 and it.sx > 1e-5 and it.sy > 1e-5 then
                    if uniform_a == nil then
                        uniform_a = it.alpha
                    elseif math_abs(it.alpha - uniform_a) > 1e-3 then
                        can_batch = false
                        break
                    end
                end
            end
            if can_batch and uniform_a ~= nil then
                local hw, hh = w * 0.5, h * 0.5
                local verts, vn = {}, 0
                local drawn = 0
                for i = 1, n do
                    local it = items[i]
                    if it.alpha > 1e-4 and it.sx > 1e-5 and it.sy > 1e-5 then
                        local qw, qx, qy, qz = quat_from_euler_zyx_deg(it.rx, it.ry, it.rz)
                        local rx_x, rx_y, rx_z = quat_rot(qw, qx, qy, qz, hw * it.sx, 0.0, 0.0)
                        local ry_x, ry_y, ry_z = quat_rot(qw, qx, qy, qz, 0.0, hh * it.sy, 0.0)
                        local cx, cy, cz = it.x, it.y, it.z
                        vn = vn + 1; verts[vn] = { cx - rx_x - ry_x, cy - rx_y - ry_y, cz - rx_z - ry_z, 0.0, 0.0 }
                        vn = vn + 1; verts[vn] = { cx + rx_x - ry_x, cy + rx_y - ry_y, cz + rx_z - ry_z, 1.0, 0.0 }
                        vn = vn + 1; verts[vn] = { cx + rx_x + ry_x, cy + rx_y + ry_y, cz + rx_z + ry_z, 1.0, 1.0 }
                        vn = vn + 1; verts[vn] = { cx - rx_x + ry_x, cy - rx_y + ry_y, cz - rx_z + ry_z, 0.0, 1.0 }
                        drawn = drawn + 1
                    end
                end
                if vn >= 4 and vn <= 16384 then
                    local ok, sent = pcall(B.render.sprites, obj, verts, uniform_a, 4)
                    if ok and sent == true then return drawn end
                end
            end
        end
    end

    if raw_type(obj.draw) ~= "function" then return 0 end

    -- TimeDelayCore 64-frame VRAM ring integration: record current frame once, fetch per-clone delayed frame
    local echo = nil
    if time_echo_on and raw_type(obj.copybuffer) == "function" then
        local td = get_time_delay()
        if td and raw_type(td.push_frame) == "function" and raw_type(td.fetch_frame) == "function" then
            local cur_f = math_floor(safe_num(obj.frame, 0.0) + 0.5)
            local is_ref = (raw_type(obj.getinfo) == "function" and select(2, pcall(obj.getinfo, "reference_frame")) == true)
            local rkey = (is_ref and "cloner_ref_" or "cloner_")
                .. tostring(math_floor(safe_num(obj.scene_id, 0.0))) .. "_"
                .. tostring(math_floor(safe_num(obj.id, safe_num(obj.layer, 0.0)))) .. "_"
                .. tostring(math_floor(safe_num(obj.effect_id, 0.0))) .. "_"
                .. tostring(math_floor(safe_num(obj.index, 0.0)))
            local cur_cache = "cache:__aul2_cloner_cur"
            local saved_ok = (obj.copybuffer(cur_cache, "object") ~= false)
            td.push_frame(obj, rkey, cur_f, 64, "object")
            if saved_ok then
                echo = {
                    td = td,
                    key = rkey,
                    cur_f = cur_f,
                    active_f = cur_f,
                    cur_cache = cur_cache,
                }
            end
        end
    end

    local orig_sx, orig_sy = obj.sx, obj.sy
    local touched_scale = false
    local drawn = 0
    for i = 1, n do
        local it = items[i]
        local a = saturate(it.alpha)
        local sx = math_max(0.0, safe_num(it.sx, 1.0))
        local sy = math_max(0.0, safe_num(it.sy, 1.0))
        if a > 1e-4 and sx > 1e-5 and sy > 1e-5 then
            if echo then
                local df = safe_num(it.delay_frames, (safe_num(it.idx, i) - 1.0) * d_step_f)
                local target_f = math_max(0, math_floor(echo.cur_f - df + 0.5))
                if target_f ~= echo.active_f then
                    if target_f == echo.cur_f then
                        obj.copybuffer("object", echo.cur_cache)
                        echo.active_f = echo.cur_f
                    else
                        local fetched = echo.td.fetch_frame(obj, echo.key, target_f, "object", { preserve_object = false })
                        if fetched then
                            echo.active_f = target_f
                        elseif echo.active_f ~= echo.cur_f then
                            obj.copybuffer("object", echo.cur_cache)
                            echo.active_f = echo.cur_f
                        end
                    end
                end
            end
            if math_abs(sx - sy) > 1e-5 then
                obj.sx = (orig_sx or 1.0) * sx
                obj.sy = (orig_sy or 1.0) * sy
                touched_scale = true
                obj.draw(it.x, it.y, it.z, 1.0, a, it.rx, it.ry, it.rz)
            else
                if touched_scale then
                    obj.sx, obj.sy = orig_sx, orig_sy
                    touched_scale = false
                end
                obj.draw(it.x, it.y, it.z, sx, a, it.rx, it.ry, it.rz)
            end
            drawn = drawn + 1
        end
    end
    if echo and echo.active_f ~= echo.cur_f then
        obj.copybuffer("object", echo.cur_cache)
    end
    if touched_scale then
        obj.sx, obj.sy = orig_sx, orig_sy
    end
    if drawn == 0 and opts.hide_empty then
        obj.alpha = 0.0
    end
    return drawn
end

return {
    _VERSION = "2.0.0",
    PathBus  = PathBus,
    Field93  = Field93,
    Cloner   = Cloner,
}

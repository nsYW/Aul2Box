-- Aul2Box Fracture Shared Runtime (glass shatter, slash cut, jigsaw, domino, crumble)
local M = {}

local raw_type   = _G.type
local tonumber   = tonumber
local pcall      = pcall
local math_abs   = math.abs
local math_ceil  = math.ceil
local math_cos   = math.cos
local math_floor = math.floor
local math_huge  = math.huge
local math_max   = math.max
local math_min   = math.min
local math_pi    = math.pi
local math_rad   = math.rad
local math_sin   = math.sin
local math_sqrt  = math.sqrt
local table_sort = table.sort
local DEG2RAD    = math_pi / 180.0
local TWO_PI     = 2.0 * math_pi

local function safe_clamp(v, lo, hi, def)
    local x = tonumber(v)
    if not x or x ~= x or x == math_huge or x == -math_huge then return def end
    if x < lo then return lo elseif x > hi then return hi end
    return x
end

local function sat01(x)
    if x <= 0.0 then return 0.0 elseif x >= 1.0 then return 1.0 end
    return x
end

local function hash01(i, salt, sd)
    local x = math_sin(i * 127.1 + salt * 311.7 + sd * 74.7) * 43758.5453123
    return x - math_floor(x)
end

-- Exact integer hash matching HLSL jg_h01_u bit-for-bit
local function hash01_u(e, salt, sd)
    local h = ((e % 32749) * 1597 + (salt % 32749) * 3571 + (sd % 32749) * 7919) % 32749
    h = (h * h + h * 251 + 17) % 32749
    return h / 32749.0
end

local function unpack_rgb01(col, def)
    local c = math_floor(safe_clamp(col, 0, 16777215, def or 0)) % 16777216
    if c < 0 then c = c + 16777216 end
    local r = math_floor(c / 65536)
    local rem = c - r * 65536
    return r / 255.0, math_floor(rem / 256) / 255.0, (rem % 256) / 255.0
end

local function quat_rotate_vec(qw, qx, qy, qz, vx, vy, vz)
    local tx = 2.0 * (qy * vz - qz * vy)
    local ty = 2.0 * (qz * vx - qx * vz)
    local tz = 2.0 * (qx * vy - qy * vx)
    return vx + qw * tx + (qy * tz - qz * ty),
           vy + qw * ty + (qz * tx - qx * tz),
           vz + qw * tz + (qx * ty - qy * tx)
end

local function euler_quat(rx, ry, rz)
    local hx, hy, hz = rx * 0.5, ry * 0.5, rz * 0.5
    local cx, sx = math_cos(hx), math_sin(hx)
    local cy, sy = math_cos(hy), math_sin(hy)
    local cz, sz = math_cos(hz), math_sin(hz)
    return cx * cy * cz - sx * sy * sz,
           cx * sy * sz + sx * cy * cz,
           cx * sy * cz - sx * cy * sz,
           cx * cy * sz + sx * sy * cz
end

local function clip_halfplane(B, poly, ax, ay, bx, by)
    if B and raw_type(B.clip_polygon_halfplane) == "function" then
        return B.clip_polygon_halfplane(poly, ax, ay, bx, by)
    end
    local n = #poly
    if n < 3 then return {} end
    local ex, ey = bx - ax, by - ay
    local out, out_n = {}, 0
    local px, py = poly[n][1], poly[n][2]
    local dp = ex * (py - ay) - ey * (px - ax)
    for i = 1, n do
        local qx, qy = poly[i][1], poly[i][2]
        local dq = ex * (qy - ay) - ey * (qx - ax)
        if dq >= 0.0 then
            if dp < 0.0 then
                local t = dp / (dp - dq)
                out_n = out_n + 1; out[out_n] = { px + (qx - px) * t, py + (qy - py) * t }
            end
            out_n = out_n + 1; out[out_n] = { qx, qy }
        elseif dp >= 0.0 then
            local t = dp / (dp - dq)
            out_n = out_n + 1; out[out_n] = { px + (qx - px) * t, py + (qy - py) * t }
        end
        px, py, dp = qx, qy, dq
    end
    return out
end

local function poly_moments(B, poly, with_inertia)
    if B and raw_type(B.polygon_moments) == "function" then return B.polygon_moments(poly) end
    local n = #poly
    if n < 3 then return 0.0, 0.0, 0.0, 0.0, 0.0 end
    local a2, cx6, cy6, i12 = 0.0, 0.0, 0.0, 0.0
    local x0, y0 = poly[n][1], poly[n][2]
    for i = 1, n do
        local x1, y1 = poly[i][1], poly[i][2]
        local cr = x0 * y1 - x1 * y0
        a2 = a2 + cr; cx6 = cx6 + (x0 + x1) * cr; cy6 = cy6 + (y0 + y1) * cr
        if with_inertia then
            i12 = i12 + cr * (x0 * x0 + x0 * x1 + x1 * x1 + y0 * y0 + y0 * y1 + y1 * y1)
        end
        x0, y0 = x1, y1
    end
    local area = math_abs(a2 * 0.5)
    if area < 1e-12 then return 0.0, 0.0, 0.0, 0.0, 0.0 end
    local cx, cy = cx6 / (3.0 * a2), cy6 / (3.0 * a2)
    local inertia = with_inertia and math_max(1e-6, math_abs(i12 / 12.0) - area * (cx * cx + cy * cy)) or 1.0
    return area, cx, cy, inertia, a2 * 0.5
end

local function resolve_ease(p)
    local em = p.ease_mode
    local eid = (em == 4) and p.ease_pick or p.ease_id
    if em == 4 then em = 1 end
    return em, eid
end

function M.make_effect_field(obj, B, p)
    local fr_ef_mode = p.fr_ef_mode
    if fr_ef_mode ~= 1 and fr_ef_mode ~= 2 then return nil end
    local em = math_floor(safe_clamp(fr_ef_mode, 0, 2, 0) + 0.5)
    local smul = safe_clamp(p.fr_ef_str, 0.0, 200.0, 100.0) * 0.01
    if smul <= 1e-5 then return nil end
    local t_val = safe_clamp(obj and obj.time, 0.0, 1e6, 0.0)
    local eval_w
    if em == 2 then
        local rad = math_max(20.0, safe_clamp(p.fr_ef_rad, 20.0, 2000.0, 320.0))
        local fade = math_max(20.0, rad * 0.45)
        local inner = rad - fade
        eval_w = function(px, py, pz)
            local d = math_sqrt(px * px + py * py + pz * pz)
            local u = sat01(1.0 - math_max(0.0, d - inner) / fade)
            return u * u * (3.0 - 2.0 * u)
        end
    else
        local sl = math_floor(safe_clamp(p.fr_ef_slot, 1, 8, 1) + 0.5)
        local core = B
        if raw_type(core) ~= "table" then
            local ok, mod = pcall(require, "aul2box")
            core = ok and mod or nil
        end
        local rec = core and core.bus and core.bus.effect_field(obj, sl)
        if not rec then return nil
        elseif raw_type(rec) == "function" then
            eval_w = function(px, py, pz)
                local ok, wv = pcall(rec, px, py, pz, t_val)
                return (ok and raw_type(wv) == "number") and sat01(wv) or 0.0
            end
        elseif raw_type(rec) == "table" and (raw_type(rec.eval) == "function" or raw_type(rec.sample) == "function") then
            local fn = raw_type(rec.eval) == "function" and rec.eval or rec.sample
            eval_w = function(px, py, pz)
                local ok, wv
                if rec.eval_takes_obj then ok, wv = pcall(fn, obj, px, py, pz, t_val)
                else ok, wv = pcall(fn, px, py, pz, t_val) end
                return (ok and raw_type(wv) == "number") and sat01(wv) or 0.0
            end
        elseif raw_type(rec) == "table" then
            local is_w = (rec.is_world == true or rec.space == "world")
            local own_x = is_w and safe_clamp(obj and obj.x, -1e6, 1e6, 0.0) or 0.0
            local own_y = is_w and safe_clamp(obj and obj.y, -1e6, 1e6, 0.0) or 0.0
            local own_z = is_w and safe_clamp(obj and obj.z, -1e6, 1e6, 0.0) or 0.0
            local pts = raw_type(rec.pts) == "table" and rec.pts or (raw_type(rec.pos) == "table" and rec.pos or nil)
            local ax = (tonumber(rec.x or rec.cx or rec.ax or (pts and pts[1])) or 0.0) - own_x
            local ay = (tonumber(rec.y or rec.cy or rec.ay or (pts and pts[2])) or 0.0) - own_y
            local az = (tonumber(rec.z or rec.cz or rec.az or (pts and pts[3])) or 0.0) - own_z
            local bx = (tonumber(rec.bx or (pts and pts[4])) or (ax + 220.0)) - own_x
            local by = (tonumber(rec.by or (pts and pts[5])) or ay) - own_y
            local bz = (tonumber(rec.bz or (pts and pts[6])) or az) - own_z
            local rad = math_max(1.0, tonumber(rec.rad or rec.radius or rec.r) or 320.0)
            local fade = math_max(1.0, tonumber(rec.fade or rec.falloff) or (rad * 0.45))
            local inner = math_max(0.0, rad - fade)
            local fm = math_floor(tonumber(rec.mode or rec.shape) or 0)
            local gm = math_floor(tonumber(rec.geom) or 0)
            local fstr = tonumber(rec.str or rec.strength)
            if fstr == nil then fstr = 1.0 elseif rec.str_is_pct then fstr = fstr * 0.01 end
            local fabs = math_min(5.0, math_abs(fstr))
            local inv_on = (rec.invert == true or rec.invert == 1 or rec.inv == true or rec.inv == 1)
            local wave_n = tonumber(rec.wave) or 0.0
            local wspd = tonumber(rec.wspd) or 2.0
            local nfrq = math_max(1e-4, tonumber(rec.nfrq or rec.noise_freq) or 0.008)
            local nspd = tonumber(rec.nspd or rec.noise_speed) or 0.8
            eval_w = function(px, py, pz)
                local wv = 0.0
                if fm == 1 and gm >= 1 then
                    local abx, aby, abz = bx - ax, by - ay, bz - az
                    local ab2 = abx * abx + aby * aby + abz * abz
                    local dist
                    if gm == 3 and ab2 > 1e-6 then
                        local abl = math_sqrt(ab2)
                        dist = math_max(0.0, ((px - ax) * abx + (py - ay) * aby + (pz - az) * abz) / abl)
                    elseif ab2 > 1e-6 then
                        local proj = ((px - ax) * abx + (py - ay) * aby + (pz - az) * abz) / ab2
                        if gm == 2 then proj = sat01(proj) end
                        local rx, ry, rz = px - (ax + abx * proj), py - (ay + aby * proj), pz - (az + abz * proj)
                        dist = math_sqrt(rx * rx + ry * ry + rz * rz)
                    else
                        local rx, ry, rz = px - ax, py - ay, pz - az
                        dist = math_sqrt(rx * rx + ry * ry + rz * rz)
                    end
                    local u = sat01(1.0 - math_max(0.0, dist - inner) / fade)
                    wv = u * u * (3.0 - 2.0 * u)
                elseif fm == 2 then
                    local vx, vy, vz = (px - ax) * nfrq, (py - ay) * nfrq, (pz - az) * nfrq + t_val * nspd
                    wv = sat01(0.5 + 0.5 * math_sin(vx * 3.1 + vy * 1.7 + vz * 2.3) * math_cos(vy * 2.9 - vz * 1.9 + vx * 1.3))
                elseif fm == 3 then
                    local rx, ry = px - ax, py - ay
                    local u = sat01(1.0 - math_abs(math_sqrt(rx * rx + ry * ry) - rad) / fade)
                    wv = u * u * (3.0 - 2.0 * u)
                else
                    local rx, ry, rz = px - ax, py - ay, pz - az
                    local dist = math_sqrt(rx * rx + ry * ry + rz * rz)
                    local u = sat01(1.0 - math_max(0.0, dist - inner) / fade)
                    wv = u * u * (3.0 - 2.0 * u)
                    if wave_n > 1e-4 then
                        wv = wv * (0.35 + 0.65 * (0.5 + 0.5 * math_cos(TWO_PI * wave_n * (dist / rad) - t_val * wspd)))
                    end
                end
                if inv_on then wv = 1.0 - wv end
                return sat01(wv * fabs)
            end
        else
            eval_w = function() return 0.0 end
        end
    end
    return function(base_p, px, py, pz)
        local w01 = eval_w(px or 0.0, py or 0.0, pz or 0.0)
        if base_p <= 1e-5 then return sat01(w01 * smul) end
        if smul <= 1.0 then return sat01(base_p * ((1.0 - smul) + smul * w01)) end
        return sat01(base_p * w01 * smul)
    end
end

function M.run_glass(obj, B, p, sync)
    obj = B and B.bind and B.bind(obj) or obj
    local _abpx = B and B.render and B.render.pixel or function(o, ...) return o.pixelshader(...) end
    local _ablast = B and B.render and B.render.final_pixel or _abpx
    local ease_mode, ease_id = resolve_ease(p)
    local motion_time = obj.time
    local sh_prog = p.sh_prog
    if ease_mode and ease_mode ~= 0 then
        local eb = B or require("aul2box")
        if p.gl_mode == 3 and p.timing_scope ~= 2 then
            motion_time = eb.motion_time(obj, ease_mode, ease_id, p.ease_slot, p.ease_x1, p.ease_y1, p.ease_x2, p.ease_y2)
        end
        if p.gl_mode ~= 3 or p.timing_scope ~= 1 then
            sh_prog = eb.motion_ease(obj, sh_prog * 0.01, ease_mode, ease_id, p.ease_slot, p.ease_x1, p.ease_y1, p.ease_x2, p.ease_y2) * 100
        end
    end

    local w, h = obj.getpixel()
    if not w or w <= 0 or not h or h <= 0 then return end

    local mode = math_floor(safe_clamp(p.gl_mode, 0, 3, 0) + 0.5)
    local prog = safe_clamp(sh_prog, 0.0, 100.0, 35.0) * 0.01
    local sd = math_floor(safe_clamp(p.sh_seed, 0, 99999, 1))
    local fr_ef_prog = p._ef_prog
    local sfx = p._shader_suffix or ""

    if mode == 1 then
        if raw_type(obj.pixelshader) ~= "function" then return end
        local tr, tg, tb = unpack_rgb01(p.gl_tint, 0)
        local p_sh = fr_ef_prog and fr_ef_prog(prog, 0.0, 0.0, 0.0) or prog
        _ablast(obj, "fbm_cracked_glass" .. sfx, "object", "object", {
            w, h,
            safe_clamp(p.gl_count, 2.0, 60.0, 14.0),
            safe_clamp(p.gl_refract, 0.0, 100.0, 28.0),
            safe_clamp(p.gl_edge, 0.0, 300.0, 140.0) * 0.01,
            p_sh, tr, tg, tb,
            safe_clamp(p.gl_tint_amt, 0.0, 100.0, 18.0) * 0.01,
            sd, 0.0
        }, "copy", "clamp")
        return
    elseif mode == 2 then
        -- Mode 2: 3D Shattering Textured Sphere with Shard Thickness, Radial Delay, Tangential Spin & 3D Gravity
        local R_out = safe_clamp(p.sh_sph_r, 20.0, 2000.0, 260.0)
        local thick = safe_clamp(p.sh_thick, 0.0, 120.0, 18.0)
        local R_in  = math_max(2.0, R_out - thick)
        local nv    = math_floor(safe_clamp(p.sh_sph_div, 4, 32, 12) + 0.5)
        local nu    = math_min(48, nv * 2)
        local dly_s = safe_clamp(p.sh_sph_delay, 0.0, 100.0, 35.0) * 0.01
        local vr    = safe_clamp(p.sh_sph_vr, -1000.0, 1000.0, 140.0)
        local grav_y = safe_clamp(p.sh_sph_grav, -2000.0, 2000.0, 520.0)
        local sp_rot = safe_clamp(p.sh_sph_spin, 0.0, 1000.0, 260.0) * DEG2RAD
        local r_lim = safe_clamp(p.sh_sph_lim, 0.0, 2000.0, 0.0)
        local er, eg, eb = unpack_rgb01(p.sh_sph_ecol, 0)

        local gu, gv = {}, {}
        local stride = nu + 1
        local jit_u = 0.34 / nu
        local jit_v = 0.34 / nv
        for iy = 0, nv do
            local base_v = iy / nv
            local row = iy * stride
            for ix = 0, nu do
                local base_u = ix / nu
                local uu, vv = base_u, base_v
                if ix > 0 and ix < nu then
                    uu = math_max(0.0, math_min(1.0, base_u + (hash01(row + ix, 11, sd) * 2.0 - 1.0) * jit_u))
                end
                if iy > 0 and iy < nv then
                    vv = math_max(0.0, math_min(1.0, base_v + (hash01(row + ix, 17, sd) * 2.0 - 1.0) * jit_v))
                end
                gu[row + ix + 1] = uu
                gv[row + ix + 1] = vv
            end
            gv[row + nu + 1] = gv[row + 1]
        end

        local shards, sn = {}, 0
        local time_max = prog * 1.65
        for iy = 0, nv - 1 do
            local r0, r1 = iy * stride, (iy + 1) * stride
            for ix = 0, nu - 1 do
                local k0, k1, k2, k3 = r0 + ix + 1, r0 + ix + 2, r1 + ix + 2, r1 + ix + 1
                local us = { gu[k0], gu[k1], gu[k2], gu[k3] }
                local vs = { gv[k0], gv[k1], gv[k2], gv[k3] }
                local po, pi_v = {}, {}
                local gx, gy, gz = 0.0, 0.0, 0.0
                for c = 1, 4 do
                    local phi = math_pi * vs[c]
                    local th  = 2.0 * math_pi * us[c] + math_pi
                    local sp, cp = math_sin(phi), math_cos(phi)
                    local st, ct = math_sin(th), math_cos(th)
                    local dx, dy, dz = sp * st, -cp, -sp * ct
                    po[c]   = { R_out * dx, R_out * dy, R_out * dz }
                    pi_v[c] = { R_in  * dx, R_in  * dy, R_in  * dz }
                    gx = gx + po[c][1] + pi_v[c][1]
                    gy = gy + po[c][2] + pi_v[c][2]
                    gz = gz + po[c][3] + pi_v[c][3]
                end
                gx, gy, gz = gx * 0.125, gy * 0.125, gz * 0.125

                local cid = iy * nu + ix + 1
                local dist_front = math_sqrt(gx * gx + gy * gy + (gz + R_out) * (gz + R_out))
                local delay_u = math_min(1.0, dist_front / math_max(2.0 * R_out, 1.0))
                local tmax_i = fr_ef_prog and (fr_ef_prog(prog, gx, gy, gz) * 1.65) or time_max
                local lt = tmax_i - delay_u * dly_s * 1.25
                if r_lim > 0.5 and dist_front > r_lim then lt = 0.0 end
                if lt < 0.0 then lt = 0.0 end

                local g_len = math_sqrt(gx * gx + gy * gy + gz * gz)
                local inv_g = (g_len > 1e-4) and (1.0 / g_len) or 0.0
                local h_len = math_sqrt(gx * gx + gz * gz)
                local inv_h = (h_len > 1e-4) and (1.0 / h_len) or 0.0
                local spd_out = R_out * (1.2 + 0.9 * hash01(cid, 23, sd)) * (1.0 / (0.45 + delay_u))
                local vx = gx * inv_g * spd_out + (-gz * inv_h) * vr + (hash01(cid, 29, sd) * 2.0 - 1.0) * R_out * 0.35
                local vy = gy * inv_g * spd_out + (hash01(cid, 31, sd) * 2.0 - 1.0) * R_out * 0.35
                local vz = gz * inv_g * spd_out + ( gx * inv_h) * vr + (hash01(cid, 37, sd) * 2.0 - 1.0) * R_out * 0.35

                local cx = gx + vx * lt
                local cy = gy + vy * lt + 0.5 * grav_y * lt * lt
                local cz = gz + vz * lt

                local qw, qx, qy, qz = euler_quat(
                    (hash01(cid, 41, sd) * 2.0 - 1.0) * sp_rot * lt,
                    (hash01(cid, 43, sd) * 2.0 - 1.0) * sp_rot * lt,
                    (hash01(cid, 47, sd) * 2.0 - 1.0) * sp_rot * lt
                )

                local wo, wi_v = {}, {}
                for c = 1, 4 do
                    local rxo, ryo, rzo = quat_rotate_vec(qw, qx, qy, qz, po[c][1] - gx, po[c][2] - gy, po[c][3] - gz)
                    wo[c] = { cx + rxo, cy + ryo, cz + rzo, us[c], vs[c] }
                    if thick > 0.2 then
                        local rxi, ryi, rzi = quat_rotate_vec(qw, qx, qy, qz, pi_v[c][1] - gx, pi_v[c][2] - gy, pi_v[c][3] - gz)
                        wi_v[c] = { cx + rxi, cy + ryi, cz + rzi }
                    end
                end
                local nx, ny, nz = quat_rotate_vec(qw, qx, qy, qz, gx * inv_g, gy * inv_g, gz * inv_g)
                sn = sn + 1
                shards[sn] = { z = cz, wo = wo, wi = wi_v, nx = nx, ny = ny, nz = nz }
            end
        end

        table_sort(shards, function(a, b) return a.z > b.z end)

        local tex_v, tvn = {}, 0
        local side_v, svn = {}, 0
        for si = 1, sn do
            local s = shards[si]
            local wo, wi = s.wo, s.wi
            if thick > 0.2 and wi then
                local ndl = math_max(0.0, s.nx * -0.45 + s.ny * -0.55 + s.nz * -0.70)
                local il = 0.22 + 0.35 * (1.0 - ndl)
                local ir, ig, ib = er * il, eg * il, eb * il
                side_v[svn + 1] = { wi[4][1], wi[4][2], wi[4][3], ir, ig, ib, 1.0 }
                side_v[svn + 2] = { wi[3][1], wi[3][2], wi[3][3], ir, ig, ib, 1.0 }
                side_v[svn + 3] = { wi[2][1], wi[2][2], wi[2][3], ir, ig, ib, 1.0 }
                side_v[svn + 4] = { wi[1][1], wi[1][2], wi[1][3], ir, ig, ib, 1.0 }
                svn = svn + 4
                for e = 1, 4 do
                    local en = (e < 4) and (e + 1) or 1
                    local sl = 0.40 + 0.55 * ((e == 1 or e == 4) and 0.85 or 0.45)
                    local sr, sg, sb = math_min(1.0, er * sl), math_min(1.0, eg * sl), math_min(1.0, eb * sl)
                    side_v[svn + 1] = { wo[e][1],  wo[e][2],  wo[e][3],  sr, sg, sb, 1.0 }
                    side_v[svn + 2] = { wi[e][1],  wi[e][2],  wi[e][3],  sr, sg, sb, 1.0 }
                    side_v[svn + 3] = { wi[en][1], wi[en][2], wi[en][3], sr, sg, sb, 1.0 }
                    side_v[svn + 4] = { wo[en][1], wo[en][2], wo[en][3], sr, sg, sb, 1.0 }
                    svn = svn + 4
                end
            end
            tex_v[tvn + 1] = wo[1]; tex_v[tvn + 2] = wo[2]; tex_v[tvn + 3] = wo[3]; tex_v[tvn + 4] = wo[4]
            tvn = tvn + 4
        end
        if svn >= 4 then obj.drawpoly(side_v, 4, 1.0) end
        if tvn >= 4 then obj.drawpoly(tex_v, 4, 1.0) end
        return
    elseif mode == 3 then
        -- Mode 3: Endless Drifting 3D Translucent Refractive Glass Shards (Blurred Refraction + Thickness + Specular)
        local gsz      = safe_clamp(p.sh_end_sz, 16.0, 600.0, 110.0)
        local n_sh     = math_floor(safe_clamp(p.sh_end_cnt, 4, 160, 36) + 0.5)
        local ref_amt  = safe_clamp(p.sh_end_ref, 0.0, 300.0, 32.0)
        local spd      = safe_clamp(p.sh_end_spd, -500.0, 500.0, 90.0)
        local rot_spd  = safe_clamp(p.sh_end_rot, 0.0, 500.0, 85.0) * DEG2RAD
        local blur_px  = safe_clamp(p.sh_end_blur, 0.0, 60.0, 10.0)
        local thk_px   = safe_clamp(p.sh_end_thk, 0.0, 40.0, 6.0)
        local spec_str = safe_clamp(p.sh_end_spec, 0.0, 200.0, 85.0) * 0.01
        local g_alpha  = safe_clamp(p.sh_end_alp, 0.0, 100.0, 28.0) * 0.01
        local show_bg  = (p.sh_end_orig ~= 0)
        local has_ps   = (raw_type(obj.pixelshader) == "function")
        local cur_t    = safe_clamp(motion_time, 0.0, 1e6, 0.0) + prog * 4.0

        local hw, hh = w * 0.5, h * 0.5
        local invW, invH = 1.0 / w, 1.0 / h
        local wrap_w = w + gsz * 1.4
        local wrap_h = h + gsz * 1.4
        local hgsz   = gsz * 0.5

        if show_bg then obj.draw() end

        local used_blur = false
        if has_ps and blur_px > 0.1 and raw_type(obj.copybuffer) == "function" then
            obj.copybuffer("cache:aul2_gl_orig", "object")
            _abpx(obj, "ps_gl_endless_blur" .. sfx, "object", "cache:aul2_gl_orig", { w, h, blur_px, 0.0 }, "copy", "clamp")
            used_blur = true
        end

        local ref_v, rvn = {}, 0
        local edge_v, evn = {}, 0
        local spec_v, sv2 = {}, 0

        for i = 1, n_sh do
            local v_mul = 0.45 + 1.10 * hash01(i, 101, sd)
            local raw_y = hash01(i, 103, sd) * wrap_h + spd * cur_t * v_mul
            local cyc   = math_floor(raw_y / wrap_h)
            local py    = (raw_y - cyc * wrap_h) - wrap_h * 0.5
            local px    = (hash01(i + cyc * 37, 107, sd) - 0.5) * wrap_w
            local sc_s  = 0.35 + 0.90 * (hash01(i + cyc * 13, 109, sd) ^ 1.35)
            local sz_i  = hgsz * sc_s

            local a1 = hash01(i, 113, sd) * 6.2831853 + (hash01(i, 127, sd) * 2.0 - 1.0) * rot_spd * cur_t
            local a2 = hash01(i, 131, sd) * 6.2831853 + (hash01(i, 137, sd) * 2.0 - 1.0) * rot_spd * cur_t
            local a3 = hash01(i, 139, sd) * 6.2831853 + (hash01(i, 149, sd) * 2.0 - 1.0) * rot_spd * cur_t
            local qw, qx, qy, qz = euler_quat(a1, a2, a3)

            local nx, ny, nz = quat_rotate_vec(qw, qx, qy, qz, 0.0, 0.0, -1.0)
            local loc = {
                { -sz_i * (0.55 + 0.9 * hash01(i, 151, sd)), -sz_i * (0.55 + 0.9 * hash01(i, 157, sd)) },
                {  sz_i * (0.55 + 0.9 * hash01(i, 163, sd)), -sz_i * (0.55 + 0.9 * hash01(i, 167, sd)) },
                {  sz_i * (0.55 + 0.9 * hash01(i, 173, sd)),  sz_i * (0.55 + 0.9 * hash01(i, 179, sd)) },
                { -sz_i * (0.55 + 0.9 * hash01(i, 181, sd)),  sz_i * (0.55 + 0.9 * hash01(i, 191, sd)) }
            }
            local pts = {}
            local u_off = nx * ref_amt * invW
            local v_off = ny * ref_amt * invH
            for c = 1, 4 do
                local rxp, ryp, rzp = quat_rotate_vec(qw, qx, qy, qz, loc[c][1], loc[c][2], 0.0)
                local wx, wy, wz = px + rxp, py + ryp, rzp * 0.35
                local uu = math_max(0.0, math_min(1.0, (wx + hw) * invW + u_off))
                local vv = math_max(0.0, math_min(1.0, (wy + hh) * invH + v_off))
                pts[c] = { wx, wy, wz, uu, vv }
            end

            ref_v[rvn + 1] = pts[1]; ref_v[rvn + 2] = pts[2]; ref_v[rvn + 3] = pts[3]; ref_v[rvn + 4] = pts[4]
            rvn = rvn + 4

            local th_x, th_y, th_z = nx * thk_px, ny * thk_px, nz * thk_px
            if thk_px > 0.2 then
                local ea = math_min(0.85, 0.22 + g_alpha * 0.65)
                local er_c, eg_c, eb_c = 0.80 * ea, 0.93 * ea, 1.0 * ea
                for e = 1, 4 do
                    local en = (e < 4) and (e + 1) or 1
                    edge_v[evn + 1] = { pts[e][1],        pts[e][2],        pts[e][3],        er_c, eg_c, eb_c, ea }
                    edge_v[evn + 2] = { pts[e][1] + th_x, pts[e][2] + th_y, pts[e][3] + th_z, er_c, eg_c, eb_c, ea }
                    edge_v[evn + 3] = { pts[en][1] + th_x, pts[en][2] + th_y, pts[en][3] + th_z, er_c, eg_c, eb_c, ea }
                    edge_v[evn + 4] = { pts[en][1],       pts[en][2],       pts[en][3],       er_c, eg_c, eb_c, ea }
                    evn = evn + 4
                end
            end

            local ndh = math_abs(nx * 0.32 + ny * -0.36 + nz * -0.87)
            local sp_glint = (ndh ^ 12.0) * spec_str * 0.85
            local fres = (1.0 - math_abs(nz))
            local gl_a = math_min(1.0, g_alpha * 0.55 + fres * fres * 0.28 + sp_glint)
            if gl_a > 0.01 then
                local sr = math_min(1.0, (0.72 + sp_glint * 0.65) * gl_a)
                local sg = math_min(1.0, (0.88 + sp_glint * 0.45) * gl_a)
                local sb = math_min(1.0, (1.00 + sp_glint * 0.30) * gl_a)
                spec_v[sv2 + 1] = { pts[1][1], pts[1][2], pts[1][3] - 0.5, sr, sg, sb, gl_a }
                spec_v[sv2 + 2] = { pts[2][1], pts[2][2], pts[2][3] - 0.5, sr, sg, sb, gl_a }
                spec_v[sv2 + 3] = { pts[3][1], pts[3][2], pts[3][3] - 0.5, sr, sg, sb, gl_a }
                spec_v[sv2 + 4] = { pts[4][1], pts[4][2], pts[4][3] - 0.5, sr, sg, sb, gl_a }
                sv2 = sv2 + 4
            end
        end

        if rvn >= 4 then obj.drawpoly(ref_v, 4, 1.0) end
        if evn >= 4 then obj.drawpoly(edge_v, 4, 1.0) end
        if sv2 >= 4 then
            obj.setoption("blend", "add")
            obj.drawpoly(spec_v, 4, 1.0)
            obj.setoption("blend", "none")
        end
        if used_blur then obj.copybuffer("object", "cache:aul2_gl_orig") end
        return
    end

    if p.sh_anchor ~= 0 and raw_type(obj.setanchor) == "function" then
        pcall(obj.setanchor, "sh_ix,sh_iy", 0)
        if sync then sync() end
    end
    if prog <= 1e-5 and not fr_ef_prog then return end

    local n_sites = math_floor(safe_clamp(p.sh_count, 4, 120, 36))
    local ix = safe_clamp(p.sh_ix, -2000.0, 2000.0, 0.0)
    local iy = safe_clamp(p.sh_iy, -2000.0, 2000.0, 0.0)
    local radial_bias = safe_clamp(p.sh_radial, 0.0, 100.0, 65.0) * 0.01
    local blast = safe_clamp(p.sh_blast, 0.0, 2000.0, 420.0)
    local grav = safe_clamp(p.sh_grav, -2000.0, 2000.0, 680.0)
    local spin_spd = safe_clamp(p.sh_spin, 0.0, 1000.0, 260.0) * DEG2RAD
    local z_depth = safe_clamp(p.sh_depth, 0.0, 2000.0, 320.0)

    local hw, hh = w * 0.5, h * 0.5
    local invW, invH = 1.0 / w, 1.0 / h
    local maxR = math_sqrt(w * w + h * h) * 0.72

    local sx, sy = {}, {}
    for i = 1, n_sites do
        local u1, u2 = hash01(i, 1, sd), hash01(i, 2, sd)
        local ux, uy = (u1 - 0.5) * w * 0.96, (u2 - 0.5) * h * 0.96
        local ang = (i - 0.5 + (u1 - 0.5) * 0.65) * (2.0 * math_pi / n_sites) * 2.6180339887
        local r_rad = (u2 * u2) * maxR
        local rx = math_max(-hw * 0.98, math_min(hw * 0.98, ix + math_cos(ang) * r_rad))
        local ry = math_max(-hh * 0.98, math_min(hh * 0.98, iy + math_sin(ang) * r_rad))
        sx[i] = ux + (rx - ux) * radial_bias
        sy[i] = uy + (ry - uy) * radial_bias
    end

    local avg_area = (w * h) / n_sites
    local steps = 12
    local drag = 0.25
    local verts, vn = {}, 0

    for i = 1, n_sites do
        local six, siy = sx[i], sy[i]
        local poly = { { -hw, -hh }, { hw, -hh }, { hw, hh }, { -hw, hh } }
        for j = 1, n_sites do
            if j ~= i then
                local dx, dy = sx[j] - six, sy[j] - siy
                if dx * dx + dy * dy > 1e-6 then
                    local mx, my = 0.5 * (six + sx[j]), 0.5 * (siy + sy[j])
                    poly = clip_halfplane(B, poly, mx, my, mx - dy, my + dx)
                    if #poly < 3 then break end
                end
            end
        end
        if #poly >= 3 then
            local area, cx, cy, inertia = poly_moments(B, poly, true)
            if area > 1.0 then
                local mass_ratio = math_max(0.25, math_min(4.0, area / math_max(avg_area, 1.0)))
                local inv_sqrt_m = 1.0 / math_sqrt(mass_ratio)
                local inv_i = math_max(0.3, math_min(3.0, math_sqrt(avg_area * avg_area / math_max(inertia, 1.0))))
                local rdx, rdy = cx - ix, cy - iy
                local dist = math_sqrt(rdx * rdx + rdy * rdy) + 1e-3
                local falloff = 1.0 / (0.35 + dist / math_max(maxR * 0.55, 1.0))
                local jitter_v = 0.65 + 0.70 * hash01(i, 3, sd)
                local vx = (rdx / dist) * blast * falloff * inv_sqrt_m * jitter_v
                local vy = (rdy / dist) * blast * falloff * inv_sqrt_m * jitter_v
                local vz = (hash01(i, 4, sd) * 2.0 - 0.75) * z_depth * falloff * inv_sqrt_m
                local wx = (hash01(i, 5, sd) * 2.0 - 1.0) * spin_spd * inv_i
                local wy = (hash01(i, 6, sd) * 2.0 - 1.0) * spin_spd * inv_i
                local wz = (hash01(i, 7, sd) * 2.0 - 1.0) * spin_spd * inv_i

                local px, py, pz = cx, cy, 0.0
                local qw, qx, qy, qz = 1.0, 0.0, 0.0, 0.0
                local p_sh = fr_ef_prog and fr_ef_prog(prog, cx, cy, 0.0) or prog
                local dt_i = (p_sh * 1.5) / steps
                if p_sh > 1e-5 then
                    for _ = 1, steps do
                        local ax, ay, az = -drag * vx, grav - drag * vy, -drag * vz
                        vx = vx + 0.5 * ax * dt_i; vy = vy + 0.5 * ay * dt_i; vz = vz + 0.5 * az * dt_i
                        px = px + vx * dt_i; py = py + vy * dt_i; pz = pz + vz * dt_i
                        ax, ay, az = -drag * vx, grav - drag * vy, -drag * vz
                        vx = vx + 0.5 * ax * dt_i; vy = vy + 0.5 * ay * dt_i; vz = vz + 0.5 * az * dt_i
                        local dqw = 0.5 * (-wx * qx - wy * qy - wz * qz)
                        local dqx = 0.5 * ( wx * qw + wy * qz - wz * qy)
                        local dqy = 0.5 * (-wx * qz + wy * qw + wz * qx)
                        local dqz = 0.5 * ( wx * qy - wy * qx + wz * qw)
                        qw, qx, qy, qz = qw + dqw * dt_i, qx + dqx * dt_i, qy + dqy * dt_i, qz + dqz * dt_i
                        local qlen = math_sqrt(qw * qw + qx * qx + qy * qy + qz * qz)
                        if qlen > 1e-12 then
                            local iq = 1.0 / qlen
                            qw, qx, qy, qz = qw * iq, qx * iq, qy * iq, qz * iq
                        end
                    end
                end

                local tx0, ty0, tz0 = quat_rotate_vec(qw, qx, qy, qz, poly[1][1] - cx, poly[1][2] - cy, 0.0)
                local p0x, p0y, p0z = px + tx0, py + ty0, pz + tz0
                local u0, v0 = (poly[1][1] + hw) * invW, (poly[1][2] + hh) * invH
                for k = 2, #poly - 1 do
                    local lx1, ly1 = poly[k][1], poly[k][2]
                    local lx2, ly2 = poly[k + 1][1], poly[k + 1][2]
                    local tx1, ty1, tz1 = quat_rotate_vec(qw, qx, qy, qz, lx1 - cx, ly1 - cy, 0.0)
                    local tx2, ty2, tz2 = quat_rotate_vec(qw, qx, qy, qz, lx2 - cx, ly2 - cy, 0.0)
                    vn = vn + 1; verts[vn] = { p0x, p0y, p0z, u0, v0 }
                    vn = vn + 1; verts[vn] = { px + tx1, py + ty1, pz + tz1, (lx1 + hw) * invW, (ly1 + hh) * invH }
                    vn = vn + 1; verts[vn] = { px + tx2, py + ty2, pz + tz2, (lx2 + hw) * invW, (ly2 + hh) * invH }
                end
            end
        end
    end
    if vn >= 3 then
        obj.drawpoly(verts, 3, (p.sh_fade ~= 0) and (1.0 - prog * prog) or 1.0)
    end
end

function M.run_slash(obj, B, p, sync)
    obj = B and B.bind and B.bind(obj) or obj
    local ease_mode, ease_id = resolve_ease(p)
    local sw_prog = p.sw_prog
    local custom_ease = ease_mode and ease_mode ~= 0
    if custom_ease then
        local eb = B or require("aul2box")
        sw_prog = eb.motion_ease(obj, sw_prog * 0.01, ease_mode, ease_id, p.ease_slot, p.ease_x1, p.ease_y1, p.ease_x2, p.ease_y2) * 100
    end

    local w, h = obj.getpixel()
    if not w or w <= 0 or not h or h <= 0 then return end

    local mode = math_floor(safe_clamp(p.cut_mode, 0, 5, 0) + 0.5)
    local prog = safe_clamp(sw_prog, 0.0, 100.0, 45.0) * 0.01
    local base_ang = safe_clamp(p.sw_ang, -180.0, 180.0, -28.0) * DEG2RAD
    local slide_amt = safe_clamp(p.sw_slide, 0.0, 1500.0, 220.0)
    local sd = math_floor(safe_clamp(p.sw_seed, 0, 99999, 1))
    local thick_px = safe_clamp(p.sl_thick, 0.0, 80.0, 0.0)
    local rim_str = safe_clamp(p.sl_rim, 0.0, 200.0, 55.0) * 0.01
    local er, eg, eb = unpack_rgb01(p.sl_edge_col, 0)
    local tilt_rad = safe_clamp(p.sl_tilt, -60.0, 60.0, 0.0) * DEG2RAD
    local stagger = safe_clamp(p.sl_stagger, 0.0, 85.0, 0.0) * 0.01
    local hw, hh = w * 0.5, h * 0.5
    local invW, invH = 1.0 / w, 1.0 / h
    local fr_ef_prog = p._ef_prog

    local function shade_edge(enx, eny, enz)
        local diff = math_max(0.0, enx * -0.45 + eny * -0.55 + enz * -0.70)
        local rim = (1.0 - math_abs(enz))
        local rim_glow = rim * rim * rim_str
        local l = 0.35 + 0.65 * diff
        return math_min(1.0, er * l + rim_glow * (0.65 + 0.35 * er)),
               math_min(1.0, eg * l + rim_glow * (0.65 + 0.35 * eg)),
               math_min(1.0, eb * l + rim_glow * (0.65 + 0.35 * eb))
    end

    local function emit_poly_3d(poly, cx, cy, ox, oy, oz, rx, ry, rz, side_v, svn, front_v, fvn)
        local qw, qx, qy, qz = euler_quat(rx, ry, rz)
        local fnx, fny, fnz = quat_rotate_vec(qw, qx, qy, qz, 0.0, 0.0, -1.0)
        local np = #poly
        if thick_px > 0.2 and np >= 3 then
            local bdx, bdy, bdz = quat_rotate_vec(qw, qx, qy, qz, 0.0, 0.0, thick_px)
            for k = 1, np do
                local kn = (k < np) and (k + 1) or 1
                local lx0, ly0 = poly[k][1], poly[k][2]
                local lx1, ly1 = poly[kn][1], poly[kn][2]
                local ex, ey = lx1 - lx0, ly1 - ly0
                local elen = math_sqrt(ex * ex + ey * ey)
                if elen > 1e-4 then
                    local enx, eny, enz = quat_rotate_vec(qw, qx, qy, qz, ey / elen, -ex / elen, 0.0)
                    local sr, sg, sb = shade_edge(enx, eny, enz)
                    local tx0, ty0, tz0 = quat_rotate_vec(qw, qx, qy, qz, lx0 - cx, ly0 - cy, 0.0)
                    local tx1, ty1, tz1 = quat_rotate_vec(qw, qx, qy, qz, lx1 - cx, ly1 - cy, 0.0)
                    local fx0, fy0, fz0 = cx + ox + tx0, cy + oy + ty0, oz + tz0
                    local fx1, fy1, fz1 = cx + ox + tx1, cy + oy + ty1, oz + tz1
                    svn = svn + 1; side_v[svn] = { fx0,       fy0,       fz0,       sr, sg, sb, 1.0 }
                    svn = svn + 1; side_v[svn] = { fx0 + bdx, fy0 + bdy, fz0 + bdz, sr, sg, sb, 1.0 }
                    svn = svn + 1; side_v[svn] = { fx1 + bdx, fy1 + bdy, fz1 + bdz, sr, sg, sb, 1.0 }
                    svn = svn + 1; side_v[svn] = { fx1,       fy1,       fz1,       sr, sg, sb, 1.0 }
                end
            end
        end
        local x0, y0 = poly[1][1], poly[1][2]
        local tx0, ty0, tz0 = quat_rotate_vec(qw, qx, qy, qz, x0 - cx, y0 - cy, 0.0)
        local px0, py0, pz0 = cx + ox + tx0, cy + oy + ty0, oz + tz0
        local u0, v0 = math_max(0.0, math_min(1.0, (x0 + hw) * invW)), math_max(0.0, math_min(1.0, (y0 + hh) * invH))
        for k = 2, np - 1 do
            local x1, y1, x2, y2 = poly[k][1], poly[k][2], poly[k + 1][1], poly[k + 1][2]
            local tx1, ty1, tz1 = quat_rotate_vec(qw, qx, qy, qz, x1 - cx, y1 - cy, 0.0)
            local tx2, ty2, tz2 = quat_rotate_vec(qw, qx, qy, qz, x2 - cx, y2 - cy, 0.0)
            fvn = fvn + 1; front_v[fvn] = { px0, py0, pz0, u0, v0, fnx, fny, fnz }
            fvn = fvn + 1; front_v[fvn] = { cx + ox + tx1, cy + oy + ty1, oz + tz1, math_max(0.0, math_min(1.0, (x1 + hw) * invW)), math_max(0.0, math_min(1.0, (y1 + hh) * invH)), fnx, fny, fnz }
            fvn = fvn + 1; front_v[fvn] = { cx + ox + tx2, cy + oy + ty2, oz + tz2, math_max(0.0, math_min(1.0, (x2 + hw) * invW)), math_max(0.0, math_min(1.0, (y2 + hh) * invH)), fnx, fny, fnz }
        end
        return svn, fvn
    end

    if mode == 0 then
        if prog <= 1e-5 and not fr_ef_prog then return end
        local n_cuts = math_floor(safe_clamp(p.sw_strikes, 0, 8, 0))
        if n_cuts == 0 then n_cuts = math_floor(safe_clamp(p.sw_cuts, 1, 8, 1)) end
        local pause_frac = safe_clamp(p.sw_pause, 0.0, 60.0, 22.0) * 0.01
        local grav = safe_clamp(p.sw_grav, 0.0, 2000.0, 480.0)
        local flash_str = safe_clamp(p.sw_flash, 0.0, 3.0, 1.8)
        local fr, fg, fb = unpack_rgb01(p.sw_col, 0)
        local maxR = math_sqrt(hw * hw + hh * hh)
        local flash_end = 0.14
        local move_start = math_min(0.85, flash_end + pause_frac)

        local cut_ax, cut_ay, cut_tx, cut_ty = {}, {}, {}, {}
        local polys = { { { -hw, -hh }, { hw, -hh }, { hw, hh }, { -hw, hh } } }
        for c = 1, n_cuts do
            local ang = base_ang
            local ax, ay = 0.0, 0.0
            if c > 1 then
                ang = base_ang + (hash01(c, 31, sd) - 0.5) * 1.4
                local off_d = (hash01(c, 37, sd) - 0.5) * maxR * 0.9
                ax, ay = -math_sin(ang) * off_d, math_cos(ang) * off_d
            end
            local tx, ty = math_cos(ang), math_sin(ang)
            cut_ax[c], cut_ay[c], cut_tx[c], cut_ty[c] = ax, ay, tx, ty
            local next_polys, nn = {}, 0
            for pi = 1, #polys do
                local pa = clip_halfplane(B, polys[pi], ax, ay, ax + tx, ay + ty)
                local pb = clip_halfplane(B, polys[pi], ax, ay, ax - tx, ay - ty)
                if #pa >= 3 then nn = nn + 1; next_polys[nn] = pa end
                if #pb >= 3 then nn = nn + 1; next_polys[nn] = pb end
                if nn >= 96 then break end
            end
            polys = next_polys
        end

        local t0x, t0y = cut_tx[1], cut_ty[1]
        local n0x, n0y = -t0y, t0x
        local vib_amp = (prog > flash_end * 0.5 and prog <= move_start) and (2.5 * (1.0 - (prog - flash_end * 0.5) / math_max(move_start, 0.1))) or 0.0
        local side_v, svn, front_v, fvn = {}, 0, {}, 0
        for pi = 1, #polys do
            local poly = polys[pi]
            local area, cx, cy = poly_moments(B, poly, false)
            if area > 1.0 then
                local p_i = fr_ef_prog and fr_ef_prog(prog, cx, cy, 0.0) or prog
                local mu_i = (p_i > move_start) and ((p_i - move_start) / math_max(1.0 - move_start, 0.05)) or 0.0
                local me_i = mu_i * mu_i
                local sgn = ((cx - cut_ax[1]) * n0x + (cy - cut_ay[1]) * n0y >= 0.0) and 1.0 or -1.0
                local jitter = (n_cuts > 1) and (0.65 + 0.7 * hash01(pi, 41, sd)) or 1.0
                local shear = slide_amt * me_i * sgn * jitter
                local gap_sep = 16.0 * mu_i * sgn
                local drop_y = (sgn > 0.0 and 0.65 or 0.25) * grav * me_i * (0.7 + 0.6 * hash01(pi, 43, sd))
                local vib_x = (hash01(pi, 47, sd) - 0.5) * 2.0 * vib_amp * math_sin(p_i * 140.0)
                local vib_y = (hash01(pi, 53, sd) - 0.5) * 2.0 * vib_amp * math_cos(p_i * 140.0)
                local ox = t0x * shear + n0x * gap_sep + vib_x
                local oy = t0y * shear + n0y * gap_sep + drop_y + vib_y
                local rot_a = sgn * me_i * (0.12 + 0.18 * hash01(pi, 59, sd))
                svn, fvn = emit_poly_3d(poly, cx, cy, ox, oy, 0.0, tilt_rad * me_i * sgn, tilt_rad * me_i * 0.5, rot_a, side_v, svn, front_v, fvn)
            end
        end
        if svn >= 4 then obj.drawpoly(side_v, 4, 1.0) end
        if fvn >= 3 then obj.drawpoly(front_v, 3, 1.0) end
        if flash_str > 0.01 and prog < move_start + 0.25 then
            local sweep = math_min(1.0, prog / math_max(flash_end, 0.02))
            local decay = (prog <= flash_end) and 1.0 or math_max(0.0, 1.0 - (prog - flash_end) / math_max(move_start + 0.25 - flash_end, 0.05))
            local fa = math_min(1.0, decay * flash_str * 0.75)
            if fa > 0.01 then
                local gverts, gn, beam_len = {}, 0, maxR * 1.25
                for c = 1, n_cuts do
                    local ax, ay, tx, ty = cut_ax[c], cut_ay[c], cut_tx[c], cut_ty[c]
                    local nx, ny = -ty, tx
                    local s0, s1 = -beam_len, -beam_len + 2.0 * beam_len * sweep
                    local half_w = (4.0 + 18.0 * decay * flash_str) * (c == 1 and 1.0 or 0.7)
                    local p0x, p0y, p1x, p1y = ax + tx * s0, ay + ty * s0, ax + tx * s1, ay + ty * s1
                    local a0x, a0y, b0x, b0y = p0x + nx * half_w, p0y + ny * half_w, p0x - nx * half_w, p0y - ny * half_w
                    local a1x, a1y, b1x, b1y = p1x + nx * half_w, p1y + ny * half_w, p1x - nx * half_w, p1y - ny * half_w
                    local pr, pg, pb = fr * fa, fg * fa, fb * fa
                    gn = gn + 1; gverts[gn] = { a0x, a0y, -1.0, pr, pg, pb, fa * 0.55 }
                    gn = gn + 1; gverts[gn] = { a1x, a1y, -1.0, pr, pg, pb, fa * 0.55 }
                    gn = gn + 1; gverts[gn] = { b1x, b1y, -1.0, pr, pg, pb, fa * 0.55 }
                    gn = gn + 1; gverts[gn] = { a0x, a0y, -1.0, pr, pg, pb, fa * 0.55 }
                    gn = gn + 1; gverts[gn] = { b1x, b1y, -1.0, pr, pg, pb, fa * 0.55 }
                    gn = gn + 1; gverts[gn] = { b0x, b0y, -1.0, pr, pg, pb, fa * 0.55 }
                    local cw = half_w * 0.28
                    gn = gn + 1; gverts[gn] = { p0x + nx * cw, p0y + ny * cw, -2.0, fa, fa, fa, fa }
                    gn = gn + 1; gverts[gn] = { p1x + nx * cw, p1y + ny * cw, -2.0, fa, fa, fa, fa }
                    gn = gn + 1; gverts[gn] = { p1x - nx * cw, p1y - ny * cw, -2.0, fa, fa, fa, fa }
                    gn = gn + 1; gverts[gn] = { p0x + nx * cw, p0y + ny * cw, -2.0, fa, fa, fa, fa }
                    gn = gn + 1; gverts[gn] = { p1x - nx * cw, p1y - ny * cw, -2.0, fa, fa, fa, fa }
                    gn = gn + 1; gverts[gn] = { p0x - nx * cw, p0y - ny * cw, -2.0, fa, fa, fa, fa }
                end
                obj.setoption("blend", "add"); obj.drawpoly(gverts, 3); obj.setoption("blend", "none")
            end
        end
        return
    end

    local cnt = math_floor(safe_clamp(p.sw_cuts, 2, 64, 8))
    local selected = math_floor(safe_clamp((mode == 3 and p.sw_random) or (mode == 4 and p.sw_rings) or p.sw_parts, 0, 64, 0))
    if mode ~= 5 and selected >= 2 then cnt = selected end
    local span = math_max(1.0 - stagger, 0.05)
    local w_rand = safe_clamp(p.sw_w_rand, 0.0, 100.0, 0.0) * 0.01
    local move_ang_rad = safe_clamp(p.sw_move_ang, -180.0, 180.0, 0.0) * DEG2RAD
    local ord_mode = math_floor(safe_clamp(p.sw_order, 0, 4, 0) + 0.5)
    local z_rand = safe_clamp(p.sw_z_rand, 0.0, 1000.0, 0.0)

    local function calc_ord(idx, total, salt)
        if total <= 1 then return 0.0 end
        local lin = idx / (total - 1)
        if ord_mode == 1 then return 1.0 - lin
        elseif ord_mode == 2 then return math_abs(lin - 0.5) * 2.0
        elseif ord_mode == 3 then return 1.0 - math_abs(lin - 0.5) * 2.0
        elseif ord_mode == 4 then return hash01(idx + 1, salt, sd)
        end
        return lin
    end

    -- Mode 4: Concentric Ring Slicer
    if mode == 4 then
        if p.sw_c_anc ~= 0 and raw_type(obj.setanchor) == "function" then
            pcall(obj.setanchor, "sw_cx,sw_cy", 0)
            if sync then sync() end
        end
        local rcx = safe_clamp(p.sw_cx, -2000.0, 2000.0, 0.0)
        local rcy = safe_clamp(p.sw_cy, -2000.0, 2000.0, 0.0)
        local n_rings = math_min(cnt, 36)
        local rshape = math_floor(safe_clamp(p.sl_ring_shape, 0, 3, 0) + 0.5)
        local d1 = math_sqrt((hw + math_abs(rcx)) * (hw + math_abs(rcx)) + (hh + math_abs(rcy)) * (hh + math_abs(rcy)))
        local maxR = math_max(d1, math_sqrt(hw * hw + hh * hh))
        local segs = (rshape == 0) and 48 or ((rshape == 1) and 4 or ((rshape == 2) and 6 or 10))
        local spread_max = safe_clamp(p.sl_spread, 0.0, 400.0, 24.0)

        local r_edges = { [0] = 0.0 }
        local r_wsum = 0.0
        local r_ws = {}
        for ri = 1, n_rings do
            local rw = 1.0 + (hash01(ri, 107, sd) * 2.0 - 1.0) * (w_rand * 0.78)
            r_ws[ri] = math_max(0.15, rw)
            r_wsum = r_wsum + r_ws[ri]
        end
        local r_acc = 0.0
        for ri = 1, n_rings do
            r_acc = r_acc + r_ws[ri] / math_max(r_wsum, 1e-4)
            r_edges[ri] = r_acc * maxR
        end

        local function ring_pt(r, k)
            local a = (k / segs) * 2.0 * math_pi + (rshape == 1 and (math_pi * 0.25) or (-math_pi * 0.5))
            local rad = r
            if rshape == 1 then
                rad = r * 1.41421356
            elseif rshape == 2 then
                rad = r * (1.0 / 0.8660254)
            elseif rshape == 3 then
                rad = (k % 2 == 0) and (r / 0.52) or r
            end
            return rcx + math_cos(a) * rad, rcy + math_sin(a) * rad
        end

        local ring_order = {}
        for ri = 0, n_rings - 1 do
            local ord = calc_ord(ri, n_rings, 113)
            local r_mid = 0.5 * (r_edges[ri] + r_edges[ri + 1])
            local p_r = fr_ef_prog and fr_ef_prog(prog, rcx + r_mid, rcy, 0.0) or prog
            local lp = math_max(0.0, math_min(1.0, (p_r - ord * stagger) / span))
            local le = custom_ease and lp or lp * lp * (3.0 - 2.0 * lp)
            local oz = -spread_max * 0.45 * le * ((n_rings - ri) / n_rings) + (hash01(ri + 1, 127, sd) * 2.0 - 1.0) * z_rand * le
            ring_order[ri + 1] = { ri = ri, le = le, oz = oz }
        end
        table_sort(ring_order, function(a, b) return a.oz > b.oz end)

        local side_v, svn, front_v, fvn = {}, 0, {}, 0
        for idx = 1, n_rings do
            local it = ring_order[idx]
            local ri, le, oz = it.ri, it.le, it.oz
            local r0, r1 = r_edges[ri], r_edges[ri + 1]
            local sgn = (ri % 2 == 0) and 1.0 or -1.0
            local rot_a = base_ang * le + sgn * (slide_amt * 0.015) * le
            local r_exp = spread_max * 0.25 * le * (ri / n_rings)
            local qw, qx, qy, qz = euler_quat(tilt_rad * le * sgn, tilt_rad * le * 0.5, rot_a)
            local fnx, fny, fnz = quat_rotate_vec(qw, qx, qy, qz, 0.0, 0.0, -1.0)
            local bdx, bdy, bdz = quat_rotate_vec(qw, qx, qy, qz, 0.0, 0.0, thick_px)

            for k = 0, segs - 1 do
                local kn = (k + 1) % segs
                local ix0, iy0 = ring_pt(r0, k)
                local ix1, iy1 = ring_pt(r0, kn)
                local ox0, oy0 = ring_pt(r1, k)
                local ox1, oy1 = ring_pt(r1, kn)

                local qpoly = (ri == 0)
                    and { { rcx, rcy }, { ox0, oy0 }, { ox1, oy1 } }
                    or  { { ix0, iy0 }, { ox0, oy0 }, { ox1, oy1 }, { ix1, iy1 } }
                qpoly = clip_halfplane(B, qpoly, -hw, -hh,  hw, -hh)
                qpoly = clip_halfplane(B, qpoly,  hw, -hh,  hw,  hh)
                qpoly = clip_halfplane(B, qpoly,  hw,  hh, -hw,  hh)
                qpoly = clip_halfplane(B, qpoly, -hw,  hh, -hw, -hh)
                if #qpoly >= 3 then
                    local sc_r = (r1 > 1e-4) and ((r1 + r_exp) / r1) or 1.0
                    if thick_px > 0.2 then
                        local np = #qpoly
                        for ei = 1, np do
                            local en = (ei < np) and (ei + 1) or 1
                            local ax, ay = (qpoly[ei][1] - rcx) * sc_r, (qpoly[ei][2] - rcy) * sc_r
                            local bx, by = (qpoly[en][1] - rcx) * sc_r, (qpoly[en][2] - rcy) * sc_r
                            local ex, ey = bx - ax, by - ay
                            local el = math_sqrt(ex * ex + ey * ey)
                            if el > 1e-4 then
                                local enx, eny, enz = quat_rotate_vec(qw, qx, qy, qz, ey / el, -ex / el, 0.0)
                                local sr, sg, sb = shade_edge(enx, eny, enz)
                                local rx0, ry0, rz0 = quat_rotate_vec(qw, qx, qy, qz, ax, ay, 0.0)
                                local rx1, ry1, rz1 = quat_rotate_vec(qw, qx, qy, qz, bx, by, 0.0)
                                svn = svn + 1; side_v[svn] = { rcx + rx0,       rcy + ry0,       oz + rz0,       sr, sg, sb, 1.0 }
                                svn = svn + 1; side_v[svn] = { rcx + rx0 + bdx, rcy + ry0 + bdy, oz + rz0 + bdz, sr, sg, sb, 1.0 }
                                svn = svn + 1; side_v[svn] = { rcx + rx1 + bdx, rcy + ry1 + bdy, oz + rz1 + bdz, sr, sg, sb, 1.0 }
                                svn = svn + 1; side_v[svn] = { rcx + rx1,       rcy + ry1,       oz + rz1,       sr, sg, sb, 1.0 }
                            end
                        end
                    end
                    local p0x, p0y = qpoly[1][1], qpoly[1][2]
                    local rx0, ry0, rz0 = quat_rotate_vec(qw, qx, qy, qz, (p0x - rcx) * sc_r, (p0y - rcy) * sc_r, 0.0)
                    local u0, v0 = math_max(0.0, math_min(1.0, (p0x + hw) * invW)), math_max(0.0, math_min(1.0, (p0y + hh) * invH))
                    for m = 2, #qpoly - 1 do
                        local p1x, p1y, p2x, p2y = qpoly[m][1], qpoly[m][2], qpoly[m + 1][1], qpoly[m + 1][2]
                        local rx1, ry1, rz1 = quat_rotate_vec(qw, qx, qy, qz, (p1x - rcx) * sc_r, (p1y - rcy) * sc_r, 0.0)
                        local rx2, ry2, rz2 = quat_rotate_vec(qw, qx, qy, qz, (p2x - rcx) * sc_r, (p2y - rcy) * sc_r, 0.0)
                        fvn = fvn + 1; front_v[fvn] = { rcx + rx0, rcy + ry0, oz + rz0, u0, v0, fnx, fny, fnz }
                        fvn = fvn + 1; front_v[fvn] = { rcx + rx1, rcy + ry1, oz + rz1, math_max(0.0, math_min(1.0, (p1x + hw) * invW)), math_max(0.0, math_min(1.0, (p1y + hh) * invH)), fnx, fny, fnz }
                        fvn = fvn + 1; front_v[fvn] = { rcx + rx2, rcy + ry2, oz + rz2, math_max(0.0, math_min(1.0, (p2x + hw) * invW)), math_max(0.0, math_min(1.0, (p2y + hh) * invH)), fnx, fny, fnz }
                    end
                end
            end
        end
        if svn >= 4 then obj.drawpoly(side_v, 4, 1.0) end
        if fvn >= 3 then obj.drawpoly(front_v, 3, 1.0) end
        return
    end

    local spread_max = safe_clamp(p.sl_spread, 0.0, 400.0, 24.0)
    local base_poly = { { -hw, -hh }, { hw, -hh }, { hw, hh }, { -hw, hh } }
    local piece_list, pn = {}, 0

    if mode == 1 then
        local tx, ty = math_cos(base_ang), math_sin(base_ang)
        local nx, ny = -ty, tx
        local mv_rad = base_ang + move_ang_rad
        local mx, my = math_cos(mv_rad), math_sin(mv_rad)
        local ext = math_abs(nx * hw) + math_abs(ny * hh)
        local ws, wsum = {}, 0.0
        for k = 1, cnt do
            local wk = 1.0 + (hash01(k, 101, sd) * 2.0 - 1.0) * (w_rand * 0.82)
            ws[k] = math_max(0.15, wk)
            wsum = wsum + ws[k]
        end
        local d_cur = -ext
        for k = 0, cnt - 1 do
            local step = (2.0 * ext) * (ws[k + 1] / math_max(wsum, 1e-4))
            local d0 = d_cur
            local d1 = d_cur + step
            d_cur = d1
            local poly = clip_halfplane(B, base_poly, d0 * nx, d0 * ny, d0 * nx + tx, d0 * ny + ty)
            poly = clip_halfplane(B, poly, d1 * nx, d1 * ny, d1 * nx - tx, d1 * ny - ty)
            if #poly >= 3 then
                local _, cx, cy = poly_moments(B, poly, false)
                local ord = calc_ord(k, cnt, 109)
                local p_k = fr_ef_prog and fr_ef_prog(prog, cx, cy, 0.0) or prog
                local lp = math_max(0.0, math_min(1.0, (p_k - ord * stagger) / span))
                local sgn = (k % 2 == 0) and 1.0 or -1.0
                local ck = k - (cnt - 1) * 0.5
                local zj = (hash01(k + 1, 131, sd) * 2.0 - 1.0) * z_rand * lp
                pn = pn + 1
                piece_list[pn] = {
                    poly = poly, cx = cx, cy = cy,
                    ox = mx * (slide_amt * lp) * sgn + nx * (spread_max * lp) * ck,
                    oy = my * (slide_amt * lp) * sgn + ny * (spread_max * lp) * ck,
                    oz = -spread_max * 0.2 * lp * sgn + zj,
                    rx = tilt_rad * lp * sgn, ry = tilt_rad * lp * 0.4, rz = 0.0
                }
            end
        end
    elseif mode == 2 then
        local ws, wsum = {}, 0.0
        for k = 1, cnt do
            local wk = 1.0 + (hash01(k, 103, sd) * 2.0 - 1.0) * (w_rand * 0.75)
            ws[k] = math_max(0.2, wk)
            wsum = wsum + ws[k]
        end
        local a_cur = base_ang
        for k = 0, cnt - 1 do
            local a0 = a_cur
            local a1 = a_cur + (2.0 * math_pi) * (ws[k + 1] / math_max(wsum, 1e-4))
            a_cur = a1
            local poly = clip_halfplane(B, base_poly, 0.0, 0.0, math_cos(a0), math_sin(a0))
            poly = clip_halfplane(B, poly, 0.0, 0.0, -math_cos(a1), -math_sin(a1))
            if #poly >= 3 then
                local _, cx, cy = poly_moments(B, poly, false)
                local ord = calc_ord(k, cnt, 111)
                local p_k = fr_ef_prog and fr_ef_prog(prog, cx, cy, 0.0) or prog
                local lp = math_max(0.0, math_min(1.0, (p_k - ord * stagger) / span))
                local mid = 0.5 * (a0 + a1) + move_ang_rad
                local rxv, ryv = math_cos(mid), math_sin(mid)
                local zj = (hash01(k + 1, 137, sd) * 2.0 - 1.0) * z_rand * lp
                pn = pn + 1
                piece_list[pn] = {
                    poly = poly, cx = cx, cy = cy,
                    ox = rxv * (spread_max * lp) - ryv * (slide_amt * lp) * 0.35,
                    oy = ryv * (spread_max * lp) + rxv * (slide_amt * lp) * 0.35,
                    oz = zj,
                    rx = tilt_rad * lp * ryv, ry = -tilt_rad * lp * rxv, rz = 0.0
                }
            end
        end
    elseif mode == 5 then
        local n_ax = math_floor(safe_clamp(p.sw_grid, 0, 12, 0))
        if n_ax < 2 then n_ax = math_max(2, math_min(12, math_floor(math_sqrt(cnt * 2) + 0.5))) end
        local ang2 = base_ang + safe_clamp(p.sl_ang2, -180.0, 180.0, 90.0) * DEG2RAD
        local t1x, t1y = math_cos(base_ang), math_sin(base_ang)
        local n1x, n1y = -t1y, t1x
        local t2x, t2y = math_cos(ang2), math_sin(ang2)
        local n2x, n2y = -t2y, t2x
        local ext1 = math_abs(n1x * hw) + math_abs(n1y * hh)
        local ext2 = math_abs(n2x * hw) + math_abs(n2y * hh)
        local wr_eff = 0.45 + 0.55 * w_rand

        local function rand_cuts(n_seg, ext, salt)
            local ws, sum = {}, 0.0
            for i = 1, n_seg do
                local wi = 1.0 + (hash01(i, salt, sd) * 2.0 - 1.0) * (0.72 * wr_eff)
                ws[i] = math_max(0.18, wi); sum = sum + ws[i]
            end
            local pos = { -ext }
            local acc = -ext
            for i = 1, n_seg do
                acc = acc + (2.0 * ext) * (ws[i] / sum)
                pos[i + 1] = acc
            end
            return pos
        end
        local c1 = rand_cuts(n_ax, ext1, 61)
        local c2 = rand_cuts(n_ax, ext2, 67)
        local n_tot5 = n_ax * n_ax
        for i = 1, n_ax do
            local p_row = clip_halfplane(B, base_poly, c1[i] * n1x, c1[i] * n1y, c1[i] * n1x + t1x, c1[i] * n1y + t1y)
            p_row = clip_halfplane(B, p_row, c1[i + 1] * n1x, c1[i + 1] * n1y, c1[i + 1] * n1x - t1x, c1[i + 1] * n1y - t1y)
            if #p_row >= 3 then
                for j = 1, n_ax do
                    local cell = clip_halfplane(B, p_row, c2[j] * n2x, c2[j] * n2y, c2[j] * n2x + t2x, c2[j] * n2y + t2y)
                    cell = clip_halfplane(B, cell, c2[j + 1] * n2x, c2[j + 1] * n2y, c2[j + 1] * n2x - t2x, c2[j + 1] * n2y - t2y)
                    if #cell >= 3 then
                        local area, cx, cy = poly_moments(B, cell, false)
                        if area > 1.0 then
                            local cid = i * 31 + j
                            local seq_i = (i - 1) * n_ax + (j - 1)
                            local ord = calc_ord(seq_i, n_tot5, 71)
                            local p_c = fr_ef_prog and fr_ef_prog(prog, cx, cy, 0.0) or prog
                            local lp = math_max(0.0, math_min(1.0, (p_c - ord * stagger) / span))
                            local dist = math_sqrt(cx * cx + cy * cy) + 1e-3
                            local sgn = ((i + j) % 2 == 0) and 1.0 or -1.0
                            local sa = hash01(cid, 73, sd) * 2.0 * math_pi + move_ang_rad
                            local zj = (hash01(cid, 89, sd) - 0.5) * (spread_max * 0.9 + z_rand * 2.0) * lp
                            pn = pn + 1
                            piece_list[pn] = {
                                poly = cell, cx = cx, cy = cy,
                                ox = (cx / dist) * (spread_max * lp) + math_cos(sa) * (slide_amt * lp) * (0.25 + 0.75 * hash01(cid, 79, sd)),
                                oy = (cy / dist) * (spread_max * lp) + math_sin(sa) * (slide_amt * lp) * (0.25 + 0.75 * hash01(cid, 83, sd)),
                                oz = zj,
                                rx = tilt_rad * lp * sgn,
                                ry = tilt_rad * lp * (hash01(cid, 97, sd) - 0.5) * 2.0,
                                rz = 0.0
                            }
                        end
                    end
                end
            end
        end
    else
        local polys = { base_poly }
        local cuts = math_min(cnt, 24)
        local maxR = math_sqrt(hw * hw + hh * hh)
        for c = 1, cuts do
            local ca = base_ang + (hash01(c, 11, sd) - 0.5) * math_pi
            local tx, ty = math_cos(ca), math_sin(ca)
            local dist = (hash01(c, 12, sd) * 1.4 - 0.7) * maxR
            local ax, ay = -ty * dist, tx * dist
            local next_polys, nn = {}, 0
            for pi = 1, #polys do
                local pa = clip_halfplane(B, polys[pi], ax, ay, ax + tx, ay + ty)
                local pb = clip_halfplane(B, polys[pi], ax, ay, ax - tx, ay - ty)
                if #pa >= 3 then nn = nn + 1; next_polys[nn] = pa end
                if #pb >= 3 then nn = nn + 1; next_polys[nn] = pb end
                if nn >= 180 then break end
            end
            polys = next_polys
        end
        local n_p3 = #polys
        for pi = 1, n_p3 do
            local area, cx, cy = poly_moments(B, polys[pi], false)
            if area > 1.0 then
                local ord = calc_ord(pi - 1, n_p3, 17)
                local p_c = fr_ef_prog and fr_ef_prog(prog, cx, cy, 0.0) or prog
                local lp = math_max(0.0, math_min(1.0, (p_c - ord * stagger) / span))
                local l = math_sqrt(cx * cx + cy * cy) + 1e-3
                local sa = hash01(pi, 19, sd) * 2.0 * math_pi + move_ang_rad
                local zj = (hash01(pi, 31, sd) - 0.5) * (spread_max * 0.6 + z_rand * 2.0) * lp
                pn = pn + 1
                piece_list[pn] = {
                    poly = polys[pi], cx = cx, cy = cy,
                    ox = (cx / l) * (spread_max * lp) + math_cos(sa) * (slide_amt * lp) * (0.3 + 0.7 * hash01(pi, 23, sd)),
                    oy = (cy / l) * (spread_max * lp) + math_sin(sa) * (slide_amt * lp) * (0.3 + 0.7 * hash01(pi, 29, sd)),
                    oz = zj,
                    rx = tilt_rad * lp * (hash01(pi, 37, sd) - 0.5) * 2.0,
                    ry = tilt_rad * lp * (hash01(pi, 41, sd) - 0.5) * 2.0,
                    rz = 0.0
                }
            end
        end
    end

    if pn > 1 then
        table_sort(piece_list, function(a, b) return a.oz > b.oz end)
    end

    local side_v, svn, front_v, fvn = {}, 0, {}, 0
    for i = 1, pn do
        local pc = piece_list[i]
        svn, fvn = emit_poly_3d(pc.poly, pc.cx, pc.cy, pc.ox, pc.oy, pc.oz, pc.rx, pc.ry, pc.rz, side_v, svn, front_v, fvn)
    end
    if svn >= 4 then obj.drawpoly(side_v, 4, 1.0) end
    if fvn >= 3 then obj.drawpoly(front_v, 3, 1.0) end
end

local function eval_cubic(p0, p1, p2, p3, t)
    local mt = 1.0 - t
    local mt2, t2 = mt * mt, t * t
    return mt2 * mt * p0 + 3.0 * mt2 * t * p1 + 3.0 * mt * t2 * p2 + t2 * t * p3
end

function M.run_jigsaw(obj, B, p)
    obj = B and B.bind and B.bind(obj) or obj
    local _abpx = B and B.render and B.render.pixel or function(o, ...) return o.pixelshader(...) end
    local ease_mode, ease_id = resolve_ease(p)
    local jg_prog = p.jg_prog
    local custom_ease = ease_mode and ease_mode ~= 0
    if custom_ease then
        local eb = B or require("aul2box")
        jg_prog = eb.motion_ease(obj, jg_prog * 0.01, ease_mode, ease_id, p.ease_slot, p.ease_x1, p.ease_y1, p.ease_x2, p.ease_y2) * 100
    end

    local w, h = obj.getpixel()
    if not w or w <= 0 or not h or h <= 0 then return end

    local raw_p = safe_clamp(jg_prog, 0.0, 100.0, 40.0) * 0.01
    local prog = (p.jg_assemble ~= 0) and (1.0 - raw_p) or raw_p
    local cols = math_floor(safe_clamp(p.jg_cols, 2, 16, 5))
    local rows = math_floor(safe_clamp(p.jg_rows, 2, 16, 4))
    local tab_ratio = safe_clamp(p.jg_tab, 0.0, 40.0, 22.0) * 0.01
    local qual = math_floor(safe_clamp(p.jg_qual, 0, 2, 1))
    local bevel_amt = safe_clamp(p.jg_bevel, 0.0, 100.0, 38.0) * 0.01
    local thick_px = safe_clamp(p.jg_thick, 0.0, 24.0, 4.0)
    local spread = safe_clamp(p.jg_spread, 0.0, 1500.0, 320.0)
    local z_depth = safe_clamp(p.jg_depth, 0.0, 1500.0, 260.0)
    local rot_deg = safe_clamp(p.jg_rot, 0.0, 720.0, 180.0)
    local stagger = safe_clamp(p.jg_stagger, 0.0, 85.0, 38.0) * 0.01
    local dir_mode = math_floor(safe_clamp(p.jg_dir, 0, 3, 0))
    local sd = math_floor(safe_clamp(p.jg_seed, 0, 99999, 1))
    local has_ps = (raw_type(obj.pixelshader) == "function")
    local fr_ef_prog = p._ef_prog
    local sfx = p._shader_suffix or ""

    if bevel_amt > 1e-4 and has_ps then
        _abpx(obj, "ps_jig_bevel" .. sfx, "object", "object", {
            w, h, cols, rows, tab_ratio, bevel_amt, sd, 0.0
        }, "copy", "clamp")
    end
    if prog <= 1e-5 and not fr_ef_prog then return end

    local hw, hh = w * 0.5, h * 0.5
    local invW, invH = 1.0 / w, 1.0 / h
    local cw, ch = w / cols, h / rows
    local tab_h = math_min(cw, ch) * tab_ratio
    local seg_steps = (qual == 0) and 6 or ((qual == 2) and 12 or 8)

    local function append_smooth_jigsaw_edge(coords, cn, ax, ay, bx, by, tab_sgn, edge_shift, neck_scale, height_scale, rev_dir)
        if tab_sgn == 0 or tab_h <= 1e-4 then
            cn = cn + 1; coords[cn] = ax; cn = cn + 1; coords[cn] = ay
            return cn
        end
        local sx, sy, ex, ey
        if rev_dir then sx, sy, ex, ey = bx, by, ax, ay
        else sx, sy, ex, ey = ax, ay, bx, by end
        local dx, dy = ex - sx, ey - sy
        local len = math_sqrt(dx * dx + dy * dy)
        if len <= 1e-5 then return cn end
        local h_eff = tab_h * height_scale
        local nx, ny = (-dy / len) * tab_sgn * h_eff, (dx / len) * tab_sgn * h_eff

        local c = 0.5 + edge_shift
        local nw = 0.068 * neck_scale
        local segs_u = {
            { 0.0,    c - 0.22,                c - 0.018 * neck_scale,  c - nw },
            { c - nw, c - 0.1405 * neck_scale, c - 0.160 * neck_scale,  c },
            { c,      c + 0.160 * neck_scale,  c + 0.1405 * neck_scale, c + nw },
            { c + nw, c + 0.018 * neck_scale,  c + 0.22,                1.0 },
        }
        local segs_v = {
            { 0.0,  -0.05, -0.02, 0.28 },
            { 0.28,  0.715, 1.00, 1.00 },
            { 1.00,  1.00,  0.715, 0.28 },
            { 0.28, -0.02, -0.05, 0.0 },
        }

        if not rev_dir then
            for s = 1, 4 do
                local su, sv = segs_u[s], segs_v[s]
                local k_start = (s == 1) and 0 or 1
                local k_end = (s == 4) and (seg_steps - 1) or seg_steps
                for k = k_start, k_end do
                    local t = k / seg_steps
                    local u = eval_cubic(su[1], su[2], su[3], su[4], t)
                    local v = eval_cubic(sv[1], sv[2], sv[3], sv[4], t)
                    cn = cn + 1; coords[cn] = sx + dx * u + nx * v
                    cn = cn + 1; coords[cn] = sy + dy * u + ny * v
                end
            end
        else
            for s = 4, 1, -1 do
                local su, sv = segs_u[s], segs_v[s]
                local k_start = (s == 4) and seg_steps or (seg_steps - 1)
                local k_end = (s == 1) and 1 or 0
                for k = k_start, k_end, -1 do
                    local t = k / seg_steps
                    local u = eval_cubic(su[1], su[2], su[3], su[4], t)
                    local v = eval_cubic(sv[1], sv[2], sv[3], sv[4], t)
                    cn = cn + 1; coords[cn] = sx + dx * u + nx * v
                    cn = cn + 1; coords[cn] = sy + dy * u + ny * v
                end
            end
        end
        return cn
    end

    local v_tab, v_sh, v_nk, v_ht = {}, {}, {}, {}
    for r = 0, rows - 1 do
        for c = 1, cols - 1 do
            local key = r * cols + c
            local e = r * 31 + c
            v_tab[key] = (hash01_u(e, 71, sd) >= 0.5) and 1 or -1
            v_sh[key]  = (hash01_u(e, 131, sd) - 0.5) * 0.06
            v_nk[key]  = 0.90 + 0.20 * hash01_u(e, 137, sd)
            v_ht[key]  = 0.90 + 0.20 * hash01_u(e, 139, sd)
        end
    end
    local h_tab, h_sh, h_nk, h_ht = {}, {}, {}, {}
    for r = 1, rows - 1 do
        for c = 0, cols - 1 do
            local key = r * cols + c
            local e = r * 37 + c
            h_tab[key] = (hash01_u(e, 79, sd) >= 0.5) and 1 or -1
            h_sh[key]  = (hash01_u(e, 149, sd) - 0.5) * 0.06
            h_nk[key]  = 0.90 + 0.20 * hash01_u(e, 151, sd)
            h_ht[key]  = 0.90 + 0.20 * hash01_u(e, 157, sd)
        end
    end

    local use_earcut = (B and raw_type(B.earcut) == "function")
    local span = math_max(1.0 - stagger, 0.05)
    local max_d = math_sqrt(hw * hw + hh * hh) + 1e-3

    local pieces, pn = {}, 0
    for r = 0, rows - 1 do
        local y0, y1 = -hh + r * ch, -hh + (r + 1) * ch
        for c = 0, cols - 1 do
            local x0, x1 = -hw + c * cw, -hw + (c + 1) * cw
            local cx, cy = (x0 + x1) * 0.5, (y0 + y1) * 0.5
            local pid = r * cols + c + 1

            local delay_u
            if dir_mode == 1 then
                delay_u = math_sqrt(cx * cx + cy * cy) / max_d
            elseif dir_mode == 2 then
                delay_u = (cols > 1) and (c / (cols - 1)) or 0.0
            elseif dir_mode == 3 then
                delay_u = (rows > 1) and (r / (rows - 1)) or 0.0
            else
                delay_u = hash01(pid, 83, sd)
            end
            local p_i = fr_ef_prog and fr_ef_prog(prog, cx, cy, 0.0) or prog
            local u = math_max(0.0, math_min(1.0, (p_i - delay_u * stagger) / span))
            local ue = custom_ease and u or u * u * (3.0 - 2.0 * u)

            local coords, cn = {}, 0
            if r > 0 then
                local k = r * cols + c
                cn = append_smooth_jigsaw_edge(coords, cn, x0, y0, x1, y0, h_tab[k], h_sh[k], h_nk[k], h_ht[k], false)
            else
                cn = cn + 1; coords[cn] = x0; cn = cn + 1; coords[cn] = y0
            end
            if c < cols - 1 then
                local k = r * cols + (c + 1)
                cn = append_smooth_jigsaw_edge(coords, cn, x1, y0, x1, y1, v_tab[k], v_sh[k], v_nk[k], v_ht[k], false)
            else
                cn = cn + 1; coords[cn] = x1; cn = cn + 1; coords[cn] = y0
            end
            if r < rows - 1 then
                local k = (r + 1) * cols + c
                cn = append_smooth_jigsaw_edge(coords, cn, x1, y1, x0, y1, h_tab[k], h_sh[k], h_nk[k], h_ht[k], true)
            else
                cn = cn + 1; coords[cn] = x1; cn = cn + 1; coords[cn] = y1
            end
            if c > 0 then
                local k = r * cols + c
                cn = append_smooth_jigsaw_edge(coords, cn, x0, y1, x0, y0, v_tab[k], v_sh[k], v_nk[k], v_ht[k], true)
            else
                cn = cn + 1; coords[cn] = x0; cn = cn + 1; coords[cn] = y1
            end

            local dist = math_sqrt(cx * cx + cy * cy) + 1e-3
            local lift_z = -math_sin(math_min(1.0, ue * 2.0) * math_pi * 0.5) * 18.0 * ue
            local tx = ((cx / dist) * 0.65 + (hash01(pid, 89, sd) - 0.5) * 0.85) * spread * ue
            local ty = ((cy / dist) * 0.65 + (hash01(pid, 97, sd) - 0.5) * 0.85) * spread * ue
            local tz = lift_z + (hash01(pid, 101, sd) * 2.0 - 0.8) * z_depth * ue

            local qw, qx, qy, qz = euler_quat(
                (hash01(pid, 103, sd) * 2.0 - 1.0) * rot_deg * DEG2RAD * ue,
                (hash01(pid, 107, sd) * 2.0 - 1.0) * rot_deg * DEG2RAD * ue,
                (hash01(pid, 109, sd) * 2.0 - 1.0) * rot_deg * DEG2RAD * ue
            )
            local fnx, fny, fnz = quat_rotate_vec(qw, qx, qy, qz, 0.0, 0.0, -1.0)

            pn = pn + 1
            pieces[pn] = {
                cx = cx, cy = cy, px = cx + tx, py = cy + ty, pz = tz,
                qw = qw, qx = qx, qy = qy, qz = qz,
                fnx = fnx, fny = fny, fnz = fnz,
                ue = ue, coords = coords, cn = cn
            }
        end
    end

    table_sort(pieces, function(a, b) return a.pz > b.pz end)

    local side_verts, svn = {}, 0
    local back_verts, bvn = {}, 0
    local front_verts, vn = {}, 0
    local want_thick = (thick_px > 0.2)

    for idx = 1, pn do
        local pc = pieces[idx]
        local cx, cy = pc.cx, pc.cy
        local px, py, pz = pc.px, pc.py, pc.pz
        local qw, qx, qy, qz = pc.qw, pc.qx, pc.qy, pc.qz
        local fnx, fny, fnz = pc.fnx, pc.fny, pc.fnz
        local coords, cn = pc.coords, pc.cn
        local npts = math_floor(cn * 0.5)
        local draw_thick = (want_thick and pc.ue > 1e-4)
        local bnx, bny, bnz = 0.0, 0.0, 0.0
        if draw_thick then
            bnx, bny, bnz = quat_rotate_vec(qw, qx, qy, qz, 0.0, 0.0, thick_px)
            for k = 1, npts do
                local kn = (k < npts) and (k + 1) or 1
                local lx0, ly0 = coords[(k - 1) * 2 + 1], coords[(k - 1) * 2 + 2]
                local lx1, ly1 = coords[(kn - 1) * 2 + 1], coords[(kn - 1) * 2 + 2]
                local ex, ey = lx1 - lx0, ly1 - ly0
                local elen = math_sqrt(ex * ex + ey * ey)
                if elen > 1e-4 then
                    local enx, eny, enz = quat_rotate_vec(qw, qx, qy, qz, ey / elen, -ex / elen, 0.0)
                    local tx0, ty0, tz0 = quat_rotate_vec(qw, qx, qy, qz, lx0 - cx, ly0 - cy, 0.0)
                    local tx1, ty1, tz1 = quat_rotate_vec(qw, qx, qy, qz, lx1 - cx, ly1 - cy, 0.0)
                    local u0 = math_max(0.0, math_min(1.0, (lx0 + hw) * invW))
                    local v0 = math_max(0.0, math_min(1.0, (ly0 + hh) * invH))
                    local u1 = math_max(0.0, math_min(1.0, (lx1 + hw) * invW))
                    local v1 = math_max(0.0, math_min(1.0, (ly1 + hh) * invH))
                    local fx0, fy0, fz0 = px + tx0, py + ty0, pz + tz0
                    local fx1, fy1, fz1 = px + tx1, py + ty1, pz + tz1
                    svn = svn + 1; side_verts[svn] = { fx0,       fy0,       fz0,       u0, v0, enx, eny, enz }
                    svn = svn + 1; side_verts[svn] = { fx0 + bnx, fy0 + bny, fz0 + bnz, u0, v0, enx, eny, enz }
                    svn = svn + 1; side_verts[svn] = { fx1 + bnx, fy1 + bny, fz1 + bnz, u1, v1, enx, eny, enz }
                    svn = svn + 1; side_verts[svn] = { fx1,       fy1,       fz1,       u1, v1, enx, eny, enz }
                end
            end
        end

        local flipped = (draw_thick and fnz > 0.0)
        if use_earcut then
            local tris = B.earcut(coords, nil, 2)
            for k = 1, #tris, 3 do
                local i0, i1, i2 = tris[k], tris[k + 1], tris[k + 2]
                if i0 and i1 and i2 then
                    local lx0, ly0 = coords[(i0 - 1) * 2 + 1], coords[(i0 - 1) * 2 + 2]
                    local lx1, ly1 = coords[(i1 - 1) * 2 + 1], coords[(i1 - 1) * 2 + 2]
                    local lx2, ly2 = coords[(i2 - 1) * 2 + 1], coords[(i2 - 1) * 2 + 2]
                    local tx0, ty0, tz0 = quat_rotate_vec(qw, qx, qy, qz, lx0 - cx, ly0 - cy, 0.0)
                    local tx1, ty1, tz1 = quat_rotate_vec(qw, qx, qy, qz, lx1 - cx, ly1 - cy, 0.0)
                    local tx2, ty2, tz2 = quat_rotate_vec(qw, qx, qy, qz, lx2 - cx, ly2 - cy, 0.0)
                    local u0 = math_max(0.0, math_min(1.0, (lx0 + hw) * invW))
                    local v0 = math_max(0.0, math_min(1.0, (ly0 + hh) * invH))
                    local u1 = math_max(0.0, math_min(1.0, (lx1 + hw) * invW))
                    local v1 = math_max(0.0, math_min(1.0, (ly1 + hh) * invH))
                    local u2 = math_max(0.0, math_min(1.0, (lx2 + hw) * invW))
                    local v2 = math_max(0.0, math_min(1.0, (ly2 + hh) * invH))
                    if flipped then
                        bvn = bvn + 1; back_verts[bvn] = { px + tx0 + bnx, py + ty0 + bny, pz + tz0 + bnz, u0, v0, -fnx, -fny, -fnz }
                        bvn = bvn + 1; back_verts[bvn] = { px + tx2 + bnx, py + ty2 + bny, pz + tz2 + bnz, u2, v2, -fnx, -fny, -fnz }
                        bvn = bvn + 1; back_verts[bvn] = { px + tx1 + bnx, py + ty1 + bny, pz + tz1 + bnz, u1, v1, -fnx, -fny, -fnz }
                    else
                        vn = vn + 1; front_verts[vn] = { px + tx0, py + ty0, pz + tz0, u0, v0, fnx, fny, fnz }
                        vn = vn + 1; front_verts[vn] = { px + tx1, py + ty1, pz + tz1, u1, v1, fnx, fny, fnz }
                        vn = vn + 1; front_verts[vn] = { px + tx2, py + ty2, pz + tz2, u2, v2, fnx, fny, fnz }
                    end
                end
            end
        else
            local uc, vc = (cx + hw) * invW, (cy + hh) * invH
            for k = 1, npts do
                local kn = (k < npts) and (k + 1) or 1
                local lx1, ly1 = coords[(k - 1) * 2 + 1], coords[(k - 1) * 2 + 2]
                local lx2, ly2 = coords[(kn - 1) * 2 + 1], coords[(kn - 1) * 2 + 2]
                local tx1, ty1, tz1 = quat_rotate_vec(qw, qx, qy, qz, lx1 - cx, ly1 - cy, 0.0)
                local tx2, ty2, tz2 = quat_rotate_vec(qw, qx, qy, qz, lx2 - cx, ly2 - cy, 0.0)
                vn = vn + 1; front_verts[vn] = { px, py, pz, uc, vc, fnx, fny, fnz }
                vn = vn + 1; front_verts[vn] = { px + tx1, py + ty1, pz + tz1, math_max(0.0, math_min(1.0, (lx1 + hw) * invW)), math_max(0.0, math_min(1.0, (ly1 + hh) * invH)), fnx, fny, fnz }
                vn = vn + 1; front_verts[vn] = { px + tx2, py + ty2, pz + tz2, math_max(0.0, math_min(1.0, (lx2 + hw) * invW)), math_max(0.0, math_min(1.0, (ly2 + hh) * invH)), fnx, fny, fnz }
            end
        end
    end

    if (svn >= 4 or bvn >= 3) and has_ps and raw_type(obj.copybuffer) == "function" then
        obj.copybuffer("cache:aul2_jig_front", "object")
        _abpx(obj, "ps_jig_bevel" .. sfx, "object", "cache:aul2_jig_front", {
            w, h, cols, rows, tab_ratio, bevel_amt, sd, 1.0
        }, "copy", "clamp")
        if svn >= 4 then obj.drawpoly(side_verts, 4, 1.0) end
        if bvn >= 3 then obj.drawpoly(back_verts, 3, 1.0) end
        obj.copybuffer("object", "cache:aul2_jig_front")
    end
    if vn >= 3 then obj.drawpoly(front_verts, 3, 1.0) end
end

function M.run_domino(obj, B, p)
    obj = B and B.bind and B.bind(obj) or obj
    local ease_mode, ease_id = resolve_ease(p)
    local dm_prog = p.dm_prog
    if ease_mode and ease_mode ~= 0 then
        local eb = B or require("aul2box")
        dm_prog = eb.motion_ease(obj, dm_prog * 0.01, ease_mode, ease_id, p.ease_slot, p.ease_x1, p.ease_y1, p.ease_x2, p.ease_y2) * 100
    end

    local w, h = obj.getpixel()
    if not w or w <= 0 or not h or h <= 0 then return end

    local raw_prog = safe_clamp(dm_prog, 0.0, 100.0, 45.0) * 0.01
    local style = math_floor(safe_clamp(p.dm_style, 0, 5, 0) + 0.5)
    local layout = math_floor(safe_clamp(p.dm_layout, 0, 2, 0) + 0.5)
    local prog = raw_prog
    local f1 = safe_clamp(p.dm_frz1, 0.0, 100.0, 100.0) * 0.01
    local f2 = math_max(f1, safe_clamp(p.dm_frz2, 0.0, 100.0, 100.0) * 0.01)
    if f2 > f1 + 1e-4 then
        local total_active = math_max(1.0 - (f2 - f1), 0.05)
        if raw_prog < f1 then
            prog = raw_prog / total_active
        elseif raw_prog <= f2 then
            prog = f1 / total_active
        else
            prog = (raw_prog - (f2 - f1)) / total_active
        end
        prog = math_max(0.0, math_min(1.0, prog))
    end
    local fr_ef_prog = p._ef_prog
    if prog <= 1e-5 and not fr_ef_prog then return end

    local cols = math_floor(safe_clamp(p.dm_cols, 1, 32, 10))
    local rows = math_floor(safe_clamp(p.dm_rows, 1, 32, 6))
    if layout == 1 then
        if style == 1 then cols = 1 else rows = 1 end
    elseif layout == 0 then
        if style == 0 then rows = 1 elseif style == 1 then cols = 1 end
    end

    local stagger = safe_clamp(p.dm_stagger, 5.0, 90.0, 55.0) * 0.01
    local max_pitch = safe_clamp(p.dm_pitch, 15.0, 360.0, 95.0) * DEG2RAD
    local grav = safe_clamp(p.dm_grav, 0.0, 2000.0, 640.0)
    local z_push = safe_clamp(p.dm_depth, -1000.0, 1000.0, 180.0)
    local thick = safe_clamp(p.dm_thick, 0.0, 120.0, 0.0)
    local sr0, sg0, sb0 = unpack_rgb01(p.dm_side_col, 0x475569)
    local ob_ang = safe_clamp(p.dm_ang, -180.0, 180.0, 35.0) * DEG2RAD
    local ob_cx, ob_cy = math_cos(ob_ang), math_sin(ob_ang)
    local spin_x = safe_clamp(p.dm_spin_x, -720.0, 720.0, 0.0) * DEG2RAD
    local spin_y = safe_clamp(p.dm_spin_y, -720.0, 720.0, 0.0) * DEG2RAD
    local spin_z = safe_clamp(p.dm_spin_z, -720.0, 720.0, 0.0) * DEG2RAD
    local sd = math_floor(safe_clamp(p.dm_seed, 0, 99999, 1))

    local hw, hh = w * 0.5, h * 0.5
    local invW, invH = 1.0 / w, 1.0 / h
    local cw, ch = w / cols, h / rows
    local span = math_max(1.0 - stagger, 0.05)

    local blocks, bn = {}, 0
    for r = 0, rows - 1 do
        local y0, y1 = -hh + r * ch, -hh + (r + 1) * ch
        local v0, v1 = (y0 + hh) * invH, (y1 + hh) * invH
        for c = 0, cols - 1 do
            local x0, x1 = -hw + c * cw, -hw + (c + 1) * cw
            local u0, u1 = (x0 + hw) * invW, (x1 + hw) * invW
            local tid = r * cols + c + 1
            local jit = (hash01(tid, 127, sd) - 0.5) * 0.12
            local ord
            if style == 0 then
                ord = (cols > 1) and (c / (cols - 1)) or 0.0
            elseif style == 1 then
                ord = (rows > 1) and (r / (rows - 1)) or 0.0
            elseif style == 2 then
                ord = ((rows > 1) and ((rows - 1 - r) / (rows - 1)) or 0.0) * 0.8 + ((cols > 1) and (c / (cols - 1)) or 0.0) * 0.2 + jit
            elseif style == 3 then
                ord = ((rows > 1) and (r / (rows - 1)) or 0.0) * 0.8 + ((cols > 1) and (c / (cols - 1)) or 0.0) * 0.2 + jit
            elseif style == 4 then
                local nx = (cols > 1) and (c / (cols - 1) - 0.5) or 0.0
                local ny = (rows > 1) and (r / (rows - 1) - 0.5) or 0.0
                ord = math_min(1.0, math_sqrt(nx * nx + ny * ny) * 1.42) + jit
            else
                local nx = (cols > 1) and (c / (cols - 1) - 0.5) or 0.0
                local ny = (rows > 1) and (r / (rows - 1) - 0.5) or 0.0
                local proj = (nx * ob_cx + ny * ob_cy) / math_max(math_abs(ob_cx) + math_abs(ob_cy), 1e-4) + 0.5
                ord = proj + jit * 0.75
            end
            ord = math_max(0.0, math_min(1.0, ord))
            local piv_x, piv_y = (x0 + x1) * 0.5, (y0 + y1) * 0.5
            local p_b = fr_ef_prog and fr_ef_prog(prog, piv_x, piv_y, 0.0) or prog
            local lu = math_max(0.0, math_min(1.0, (p_b - ord * stagger) / span))
            local lu2 = lu * lu

            local ax, ay, az, off_x, off_y, off_z = 0.0, 0.0, 0.0, 0.0, 0.0, 0.0
            if layout == 2 then
                local d_rad = math_sqrt(piv_x * piv_x + piv_y * piv_y)
                local inv_r = (d_rad > 1e-4) and (1.0 / d_rad) or 0.0
                local rx_dir, ry_dir = piv_x * inv_r, piv_y * inv_r
                local r_ord = math_min(1.0, d_rad / math_max(math_sqrt(hw * hw + hh * hh), 1.0))
                local r_lu = math_max(0.0, math_min(1.0, (p_b - r_ord * stagger) / span))
                local r_lu2 = r_lu * r_lu
                lu2 = r_lu2
                ax = -ry_dir * max_pitch * r_lu2
                ay =  rx_dir * max_pitch * r_lu2
                off_x = rx_dir * (grav * 0.28) * r_lu2
                off_y = ry_dir * (grav * 0.28) * r_lu2 + grav * 0.35 * r_lu2 * r_lu
                off_z = z_push * 0.55 * r_lu2
            elseif layout == 1 then
                if style == 1 then
                    piv_y = y1; ax = -max_pitch * lu2; off_y = grav * 0.22 * lu2 * lu; off_z = z_push * 0.45 * lu2
                else
                    piv_x = x1; ay = max_pitch * lu2; off_y = grav * 0.18 * lu2 * lu; off_z = z_push * 0.45 * lu2
                end
            elseif style == 0 then
                piv_x = x1; ay = max_pitch * lu2; off_y = grav * 0.18 * lu2 * lu; off_z = z_push * 0.35 * lu2
            elseif style == 1 then
                piv_y = y1; ax = -max_pitch * lu2; off_y = grav * 0.22 * lu2 * lu; off_z = z_push * 0.35 * lu2
            elseif style == 5 then
                ax = max_pitch * lu2 * (0.65 + 0.7 * hash01(tid, 131, sd))
                ay = max_pitch * lu2 * (0.55 + 0.7 * hash01(tid, 137, sd)) * ((ob_cx >= 0) and 1.0 or -1.0)
                az = (hash01(tid, 139, sd) - 0.5) * max_pitch * 0.75 * lu2
                off_x = ob_cx * grav * 0.35 * lu2 + (hash01(tid, 149, sd) - 0.5) * 60.0 * lu2
                off_y = ob_cy * grav * 0.35 * lu2 + grav * 0.75 * lu2 * (0.7 + 0.6 * hash01(tid, 151, sd))
                off_z = z_push * lu * (0.5 + 0.9 * hash01(tid, 157, sd))
            else
                ax = max_pitch * lu2 * (0.7 + 0.6 * hash01(tid, 131, sd))
                ay = (hash01(tid, 137, sd) - 0.5) * max_pitch * 0.9 * lu2
                az = (hash01(tid, 139, sd) - 0.5) * max_pitch * 0.6 * lu2
                off_x = (hash01(tid, 149, sd) - 0.5) * 90.0 * lu2
                off_y = grav * lu2 * (0.75 + 0.5 * hash01(tid, 151, sd))
                off_z = z_push * lu * (0.6 + 0.8 * hash01(tid, 157, sd))
            end

            ax = ax + (hash01(tid, 163, sd) * 2.0 - 1.0) * spin_x * lu2
            ay = ay + (hash01(tid, 167, sd) * 2.0 - 1.0) * spin_y * lu2
            az = az + (hash01(tid, 173, sd) * 2.0 - 1.0) * spin_z * lu2

            local qw, qx, qy, qz = euler_quat(ax, ay, az)

            bn = bn + 1
            blocks[bn] = {
                x0 = x0, x1 = x1, y0 = y0, y1 = y1, u0 = u0, u1 = u1, v0 = v0, v1 = v1,
                piv_x = piv_x, piv_y = piv_y, bx = piv_x + off_x, by = piv_y + off_y, oz = off_z,
                qw = qw, qx = qx, qy = qy, qz = qz
            }
        end
    end

    if thick <= 0.15 then
        local verts, vn = {}, 0
        for bi = 1, bn do
            local b = blocks[bi]
            local p0x, p0y, p0z = quat_rotate_vec(b.qw, b.qx, b.qy, b.qz, b.x0 - b.piv_x, b.y0 - b.piv_y, 0.0)
            local p1x, p1y, p1z = quat_rotate_vec(b.qw, b.qx, b.qy, b.qz, b.x1 - b.piv_x, b.y0 - b.piv_y, 0.0)
            local p2x, p2y, p2z = quat_rotate_vec(b.qw, b.qx, b.qy, b.qz, b.x1 - b.piv_x, b.y1 - b.piv_y, 0.0)
            local p3x, p3y, p3z = quat_rotate_vec(b.qw, b.qx, b.qy, b.qz, b.x0 - b.piv_x, b.y1 - b.piv_y, 0.0)
            local v_tl = { b.bx + p0x, b.by + p0y, b.oz + p0z, b.u0, b.v0 }
            local v_tr = { b.bx + p1x, b.by + p1y, b.oz + p1z, b.u1, b.v0 }
            local v_br = { b.bx + p2x, b.by + p2y, b.oz + p2z, b.u1, b.v1 }
            local v_bl = { b.bx + p3x, b.by + p3y, b.oz + p3z, b.u0, b.v1 }
            vn = vn + 1; verts[vn] = v_tl; vn = vn + 1; verts[vn] = v_tr; vn = vn + 1; verts[vn] = v_br
            vn = vn + 1; verts[vn] = v_tl; vn = vn + 1; verts[vn] = v_br; vn = vn + 1; verts[vn] = v_bl
        end
        if vn >= 3 then obj.drawpoly(verts, 3, 1.0) end
        return
    end

    table_sort(blocks, function(a, b) return a.oz > b.oz end)

    local side_v, svn = {}, 0
    local tex_v, tvn = {}, 0
    local function push_side_quad(ax, ay, az, bx, by, bz, cx, cy, cz, dx, dy, dz, nx, ny, nz)
        if nz > 0.12 then return end
        local diff = math_max(0.0, nx * -0.45 + ny * -0.55 + nz * -0.70)
        local lit = 0.30 + 0.70 * diff
        local r, g, bl = math_min(1.0, sr0 * lit), math_min(1.0, sg0 * lit), math_min(1.0, sb0 * lit)
        svn = svn + 1; side_v[svn] = { ax, ay, az, r, g, bl, 1.0 }
        svn = svn + 1; side_v[svn] = { bx, by, bz, r, g, bl, 1.0 }
        svn = svn + 1; side_v[svn] = { cx, cy, cz, r, g, bl, 1.0 }
        svn = svn + 1; side_v[svn] = { dx, dy, dz, r, g, bl, 1.0 }
    end

    for bi = 1, bn do
        local b = blocks[bi]
        local qw, qx, qy, qz = b.qw, b.qx, b.qy, b.qz
        local lx0, lx1 = b.x0 - b.piv_x, b.x1 - b.piv_x
        local ly0, ly1 = b.y0 - b.piv_y, b.y1 - b.piv_y
        local bx, by, oz = b.bx, b.by, b.oz

        local f0x, f0y, f0z = quat_rotate_vec(qw, qx, qy, qz, lx0, ly0, 0.0)
        local f1x, f1y, f1z = quat_rotate_vec(qw, qx, qy, qz, lx1, ly0, 0.0)
        local f2x, f2y, f2z = quat_rotate_vec(qw, qx, qy, qz, lx1, ly1, 0.0)
        local f3x, f3y, f3z = quat_rotate_vec(qw, qx, qy, qz, lx0, ly1, 0.0)
        local ddx, ddy, ddz = quat_rotate_vec(qw, qx, qy, qz, 0.0, 0.0, thick)

        f0x, f0y, f0z = bx + f0x, by + f0y, oz + f0z
        f1x, f1y, f1z = bx + f1x, by + f1y, oz + f1z
        f2x, f2y, f2z = bx + f2x, by + f2y, oz + f2z
        f3x, f3y, f3z = bx + f3x, by + f3y, oz + f3z

        local b0x, b0y, b0z = f0x + ddx, f0y + ddy, f0z + ddz
        local b1x, b1y, b1z = f1x + ddx, f1y + ddy, f1z + ddz
        local b2x, b2y, b2z = f2x + ddx, f2y + ddy, f2z + ddz
        local b3x, b3y, b3z = f3x + ddx, f3y + ddy, f3z + ddz

        local fnx, fny, fnz = quat_rotate_vec(qw, qx, qy, qz, 0.0, 0.0, -1.0)
        local tnx, tny, tnz = quat_rotate_vec(qw, qx, qy, qz, 0.0, -1.0, 0.0)
        local rnx, rny, rnz = quat_rotate_vec(qw, qx, qy, qz, 1.0, 0.0, 0.0)

        push_side_quad(b0x, b0y, b0z, b1x, b1y, b1z, f1x, f1y, f1z, f0x, f0y, f0z,  tnx,  tny,  tnz)
        push_side_quad(f3x, f3y, f3z, f2x, f2y, f2z, b2x, b2y, b2z, b3x, b3y, b3z, -tnx, -tny, -tnz)
        push_side_quad(f1x, f1y, f1z, b1x, b1y, b1z, b2x, b2y, b2z, f2x, f2y, f2z,  rnx,  rny,  rnz)
        push_side_quad(b0x, b0y, b0z, f0x, f0y, f0z, f3x, f3y, f3z, b3x, b3y, b3z, -rnx, -rny, -rnz)

        if fnz <= 0.05 then
            local v_tl = { f0x, f0y, f0z, b.u0, b.v0, fnx, fny, fnz }
            local v_tr = { f1x, f1y, f1z, b.u1, b.v0, fnx, fny, fnz }
            local v_br = { f2x, f2y, f2z, b.u1, b.v1, fnx, fny, fnz }
            local v_bl = { f3x, f3y, f3z, b.u0, b.v1, fnx, fny, fnz }
            tvn = tvn + 1; tex_v[tvn] = v_tl; tvn = tvn + 1; tex_v[tvn] = v_tr; tvn = tvn + 1; tex_v[tvn] = v_br
            tvn = tvn + 1; tex_v[tvn] = v_tl; tvn = tvn + 1; tex_v[tvn] = v_br; tvn = tvn + 1; tex_v[tvn] = v_bl
        else
            local v_tl = { b1x, b1y, b1z, b.u1, b.v0, -fnx, -fny, -fnz }
            local v_tr = { b0x, b0y, b0z, b.u0, b.v0, -fnx, -fny, -fnz }
            local v_br = { b3x, b3y, b3z, b.u0, b.v1, -fnx, -fny, -fnz }
            local v_bl = { b2x, b2y, b2z, b.u1, b.v1, -fnx, -fny, -fnz }
            tvn = tvn + 1; tex_v[tvn] = v_tl; tvn = tvn + 1; tex_v[tvn] = v_tr; tvn = tvn + 1; tex_v[tvn] = v_br
            tvn = tvn + 1; tex_v[tvn] = v_tl; tvn = tvn + 1; tex_v[tvn] = v_br; tvn = tvn + 1; tex_v[tvn] = v_bl
        end
    end

    if svn >= 4 then obj.drawpoly(side_v, 4, 1.0) end
    if tvn >= 3 then obj.drawpoly(tex_v, 3, 1.0) end
end

function M.run_crumble(obj, B, p)
    B = B or require("aul2box")
    local o = B.bind and B.bind(obj) or obj
    local w, h = o.w, o.h
    if not w or not h or w < 1 or h < 1 then return end
    local t = o.time or 0
    local ease_mode, ease_id = resolve_ease(p)
    if ease_mode and ease_mode ~= 0 then
        t = B.motion_time(o, ease_mode, ease_id, p.ease_slot, p.ease_x1, p.ease_y1, p.ease_x2, p.ease_y2)
    end
    local start, resume = p.cf_freeze or 0, p.cf_resume or 0
    local pause = math_max(0, resume - start)
    if start > 0 and resume == 0 then t = math_min(t, start)
    else t = t - math_min(pause, math_max(0, t - start)) end
    if p.cf_reverse == 1 then t = math_max(0, (o.totaltime or 0) - pause - t) end
    local deg = p.cf_axis or 0
    local axis = math_rad(deg)
    local ca, sa = math_cos(axis), math_sin(axis)
    local dir = math_rad(p.cf_dir or 0)
    local dx, dy = math_sin(dir), math_cos(dir)
    local cell = math_max(10, math_floor(p.cf_size or 50))
    local seed, mode = p.cf_seed or 0, p.cf_order or 0
    local scramble = mode == 2 or mode == 5
    local delay = (p.cf_delay or 200) * 0.001
    local noise = math_min(100, math_abs(p.cf_noise or 20))
    local rand = o.rand
    local fr_ef_prog = p._ef_prog

    local quadrant = deg >= 0 and math_max(0, math_ceil(deg / 90) - 1) or math_floor((deg + 360) / 90)
    local angle = math_rad(2 * (deg - quadrant * 90))
    local c, s = math_cos(angle), math_sin(angle)
    local x, y = {}, {}
    local function corner(k, px, py)
        local j = (k - 1 - quadrant) % 4 + 1
        x[j], y[j] = px, py
    end
    corner(1, w * c * 0.5, (h + w * s) * 0.5)
    corner(2, -(w + h * s) * 0.5, h * c * 0.5)
    corner(3, -w * c * 0.5, -(h + w * s) * 0.5)
    corner(4, (w + h * s) * 0.5, -h * c * 0.5)
    local lx = math_sqrt((x[3] - x[4]) ^ 2 + (y[3] - y[4]) ^ 2)
    local ly = math_sqrt((x[3] - x[2]) ^ 2 + (y[3] - y[2]) ^ 2)
    local nx, ny = math_max(1, math_ceil(lx / cell)), math_max(1, math_ceil(ly / cell))
    local count = nx * ny
    local function padded(pt)
        local d = math_floor(math_max(math_abs(pt[1] - pt[3]), math_abs(pt[2] - pt[4])))
        return d + d % 2
    end
    local rw, rh = padded(x), padded(y)
    if rw > w or rh > h then
        local target = o.getoption("drawtarget") or "framebuffer"
        if o.setoption("drawtarget", "tempbuffer", rw, rh) == false then return end
        o.draw()
        o.load("tempbuffer")
        o.setoption("drawtarget", target)
    end

    local perm = {}
    if scramble or mode == 3 then
        local size = scramble and count or ny
        local where = {}
        for i = 1, size do perm[i], where[i] = i, i end
        for i = 1, size do
            local v
            if scramble then v = (rand(1, nx, 3 * i + ny, seed) - 1) * ny + rand(1, ny, 7 * i + nx, seed)
            else v = rand(1, ny, 3 * i + nx, seed) end
            local j, old = where[v], perm[i]
            perm[i], perm[j], where[v], where[old] = v, old, i, j
        end
    end
    local function vertex(i, j)
        local a, b = (i - 1) / nx, (j - 1) / ny
        local px = (x[3] * (1 - a) + x[4] * a) * (1 - b) + (x[2] * (1 - a) + x[1] * a) * b
        local py = (y[3] * (1 - a) + y[4] * a) * (1 - b) + (y[2] * (1 - a) + y[1] * a) * b
        if mode < 4 then
            local edgeX, edgeY = i == 1 or i == nx + 1, j == 1 or j == ny + 1
            local span = (edgeX or edgeY) and 50 or 40
            local u, v = 0, 0
            if not edgeX then u = lx / nx * rand(-span, span, rand(0, 999, 11 * i, 7 * j), seed) * 0.01 end
            if not edgeY then
                local key = i == nx + 1 and rand(0, 999, 7 * i, 3 * j) or rand(0, 999, 3 * i, 7 * j)
                v = ly / ny * rand(-span, span, key, seed) * 0.01
            end
            px, py = px + u * ca + v * sa, py + u * sa - v * ca
        end
        return px, py
    end
    local function bounds(pair, a, b)
        if raw_type(pair) == "table" then a, b = tonumber(pair[1]) or a, tonumber(pair[2]) or b end
        return math_min(a, b), math_max(a, b)
    end
    local ax, bx = bounds(p.cf_rx, -200, 200)
    local ay, by = bounds(p.cf_ry, -200, 200)
    local az, bz = bounds(p.cf_rz, 100, 200)
    local verts = {}
    for serial = count, 1, -1 do
        local pp, qq, i, j, rank, variation
        if scramble then
            pp, qq = math_floor((serial - 1) / ny) + 1, (serial - 1) % ny + 1
            local id = perm[serial] - 1
            i, j = math_floor(id / ny) + 1, id % ny + 1
            rank, variation = serial - 1, serial == count and 0 or 1
        else
            local row = math_floor((serial - 1) / nx) + 1
            i, j = (count - serial) % nx + 1, perm[row] or row
            pp, qq = i, j
            rank, variation = row - 1, 1
            if mode == 1 then
                rank = rank - row * (row - 1) / (2 * ny)
                variation = 1 - (2 * row - 1) / ny
            end
        end
        local ax0, ay0 = vertex(i, j)
        local ax1, ay1 = vertex(i + 1, j)
        local ax2, ay2 = vertex(i + 1, j + 1)
        local ax3, ay3 = vertex(i, j + 1)
        local mx, my = (ax0 + ax1 + ax2 + ax3) * 0.25, (ay0 + ay1 + ay2 + ay3) * 0.25
        local jitter = variation * rand(-noise, noise, 3 * qq + 7 * pp + count, seed) * 0.01
        local dt = math_max(0, t - delay * math_max(0, rank + jitter))
        if fr_ef_prog then
            local ef_m = fr_ef_prog(1.0, mx, my, 0.0)
            dt = math_max(0, (t + 0.35 * ef_m) - delay * math_max(0, rank + jitter)) * ef_m
        end
        local spread = rand(-noise, noise, 5 * qq + 13 * pp + count, seed)
        if not scramble then
            local side = 2 * pp - nx - 1
            spread = spread * 0.5 + (side == 0 and 0 or (side < 0 and -1 or 1) * (p.cf_scatter or 0) / math_min(pp, nx + 1 - pp))
            pp, qq = qq, pp
        end
        local gravity = (p.cf_gravity or 500) * (scramble and serial == count and 2 or 1)
        local px = mx + (gravity * dx + spread * math_abs(dy)) * dt * dt * 0.5
        local py = my + (gravity * dy + spread * math_abs(dx)) * dt * dt * 0.5
        local pz = -(p.cf_z or 100) * dt
        local rx = math_rad(dt * rand(ax, bx, 3 * pp + 7 * qq + nx + ny, seed))
        local ry = math_rad(dt * rand(ay, by, 7 * pp + 11 * qq + nx + ny, seed))
        local rz = math_rad(dt * rand(az, bz, 11 * pp + 3 * qq + nx + ny, seed))
        local cx, sx = math_cos(rx), math_sin(rx)
        local cy, sy = math_cos(ry), math_sin(ry)
        local cz, sz = math_cos(rz), math_sin(rz)
        local function emit(u, v)
            local xx, yy = u - mx, v - my
            local a, b = xx * cz - yy * sz, xx * sz + yy * cz
            verts[#verts + 1] = { px + a * cy, py + b * cx + a * sy * sx, pz + b * sx - a * sy * cx, u / rw + 0.5, v / rh + 0.5 }
        end
        emit(ax0, ay0); emit(ax1, ay1); emit(ax2, ay2); emit(ax3, ay3)
        if #verts >= 4096 then o.drawpoly(verts, 4, 1); verts = {} end
    end
    if #verts > 0 then o.drawpoly(verts, 4, 1) end
end

return M

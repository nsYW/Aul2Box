-- aul2_warp_field.lua (AviUtl2 / LuaJIT 2.1 x64 + Lua 5.1 fallback, UTF-8 without BOM, LF)
-- Track 3 Unified Core Engine Foundation:
--   1. WarpCore      : Lossless STMap / FP-safe UV Displacement Chain (Slot 1..8)
--   2. FieldFluidBus : Unified GPU 2D Fluid + Analytic Curl/fBm/Vortex/Radial Force Field Bus (Slot 1..8)
--   3. TrackBus      : Unified 2D Point / 4-Point Planar / Centroid / Optical Flow Tracking Bus (Slot 1..16)
-- Zero global leaks: touches ONLY _G._AUL2_BUS for runtime cross-layer communication.

local raw_type   = _G.type
local math_abs   = math.abs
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
local pcall      = pcall
local tonumber   = tonumber
local tostring   = tostring
local package_t  = package

local DEG2RAD = math_pi / 180.0
local RAD2DEG = 180.0 / math_pi

local SHADER_WARP_ACCUM   = "ps_warp_accum@ワープ統合出力@Aul2Box_Lens"
local SHADER_WARP_RESOLVE = "ps_warp_resolve@ワープ統合出力@Aul2Box_Lens"
local SHADER_FFIELD_BAKE  = "ps_ffield_bake@流体力場バス@Aul2Box_Lens"

local DEFAULT_UV_MAX_RANGE = 0.5
local DEFAULT_VEL_RANGE    = 2.0

-- ============================================================================
-- NaN-Proof Math & Bus Helpers
-- ============================================================================

local function is_finite(x)
    return raw_type(x) == "number" and (x == x) and (x ~= math_huge) and (x ~= -math_huge)
end

local function safe_num(x, def)
    if raw_type(x) == "number" and (x == x) and (x ~= math_huge) and (x ~= -math_huge) then
        return x
    end
    local n = tonumber(x)
    if n and (n == n) and (n ~= math_huge) and (n ~= -math_huge) then
        return n
    end
    return def
end

local function clamp(x, lo, hi, def)
    local v = safe_num(x, def or lo)
    if v < lo then return lo end
    if v > hi then return hi end
    return v
end

local function clamp_int(x, lo, hi, def)
    return math_floor(clamp(x, lo, hi, def) + 0.5)
end

local function get_aul2box()
    local loaded = package_t and package_t.loaded
    if raw_type(loaded) == "table" and raw_type(loaded.aul2box) == "table" then
        return loaded.aul2box
    end
    if raw_type(_G.require) == "function" then
        local ok, mod = pcall(_G.require, "aul2box")
        if ok and raw_type(mod) == "table" then
            return mod
        end
    end
    return nil
end

local function ensure_bus_sub(key)
    local bus = _G._AUL2_BUS
    if raw_type(bus) ~= "table" then
        bus = {}
        _G._AUL2_BUS = bus
    end
    local sub = bus[key]
    if raw_type(sub) ~= "table" then
        sub = {}
        bus[key] = sub
    end
    return sub
end

local function peek_bus_sub(key)
    local bus = _G._AUL2_BUS
    if raw_type(bus) ~= "table" then return nil end
    local sub = bus[key]
    if raw_type(sub) ~= "table" then return nil end
    return sub
end

local function make_render_stamp(obj)
    if raw_type(obj) ~= "table" then
        return "0:0:0:0", 0, 0, 0, false
    end
    local scene = clamp_int(obj.scene_id, -100000, 100000, 0)
    local frame = math_floor(safe_num(obj.originframe, safe_num(obj.frame_s, 0) + safe_num(obj.frame, 0)))
    local batch = 0
    local is_ref = false
    if raw_type(obj.getinfo) == "function" then
        local ok_b, b = pcall(obj.getinfo, "rendering_id")
        if ok_b and is_finite(b) then batch = math_floor(b + 0.5) end
        local ok_r, r = pcall(obj.getinfo, "reference_frame")
        if ok_r and r == true then is_ref = true end
    end
    local stamp = tostring(scene) .. ":" .. tostring(frame) .. ":" .. tostring(batch) .. ":" .. (is_ref and "1" or "0")
    return stamp, scene, frame, batch, is_ref
end

local function get_obj_wh(obj, w_opt, h_opt)
    local w = is_finite(w_opt) and w_opt or nil
    local h = is_finite(h_opt) and h_opt or nil
    if (not w or not h) and raw_type(obj) == "table" then
        if is_finite(obj.w) and is_finite(obj.h) and obj.w > 0 and obj.h > 0 then
            w = w or obj.w
            h = h or obj.h
        elseif raw_type(obj.getpixel) == "function" then
            local ok, pw, ph = pcall(obj.getpixel)
            if ok and is_finite(pw) and is_finite(ph) and pw > 0 and ph > 0 then
                w = w or pw
                h = h or ph
            end
        end
    end
    w = clamp_int(w, 1, 8192, 640)
    h = clamp_int(h, 1, 8192, 360)
    return w, h
end

local function dispatch_pixel(obj, shader_name, target, source, constants, blend, sampler, is_final)
    if raw_type(obj) ~= "table" then return false end
    local B = get_aul2box()
    if B and raw_type(B.render) == "table" then
        local fn = (is_final and raw_type(B.render.final_pixel) == "function")
            and B.render.final_pixel or B.render.pixel
        if raw_type(fn) == "function" then
            local ok, res = pcall(fn, obj, shader_name, target, source, constants, blend or "copy", sampler or "clamp")
            if ok and res ~= false then return true end
        end
    end
    if raw_type(obj.pixelshader) == "function" then
        local ok, res = pcall(obj.pixelshader, shader_name, target, source, constants, blend or "copy", sampler or "clamp")
        return ok and res ~= false
    end
    return false
end

local function resolve_mask_bus_buffer(obj, mask_slot)
    local ms = clamp_int(mask_slot, 0, 17, 0)
    if ms <= 0 or ms > 16 then return nil end
    local masks = peek_bus_sub("masks")
    if masks then
        local rec = masks[ms]
        if raw_type(rec) == "table" then
            if rec.matches and not rec:matches(obj) then return nil end
            local b = rec.buf or rec.name or rec.cache
            if raw_type(b) == "string" and b ~= "" then return b end
        elseif raw_type(rec) == "string" and rec ~= "" then
            return rec
        end
    end
    -- A buffer or luma map with the same number belongs to a different bus.
    return nil
end

local function read_slot(kind, slot, limit, obj)
    local s = clamp_int(slot, 0, limit + 1, 0)
    if s < 1 or s > limit then return nil end
    local tbl = peek_bus_sub(kind)
    local rec = tbl and tbl[s]
    if raw_type(rec) ~= "table" then return nil end
    if obj and rec.stamp ~= make_render_stamp(obj) then return nil end
    return rec
end

-- ============================================================================
-- Deterministic Smooth Value Noise & 3D Curl / fBm Evaluators (CPU counterpart)
-- Matches HLSL ps_ffield_bake & ps_warp_accum mathematically.
-- ============================================================================

local function hash31(ix, iy, iz, sd)
    local h = math_sin(ix * 127.1 + iy * 311.7 + iz * 74.7 + sd * 19.19) * 43758.5453123
    return (h - math_floor(h)) * 2.0 - 1.0
end

local function vnoise3(x, y, z, sd)
    local ix = math_floor(x)
    local iy = math_floor(y)
    local iz = math_floor(z)
    local fx = x - ix
    local fy = y - iy
    local fz = z - iz
    local ux = fx * fx * fx * (fx * (fx * 6.0 - 15.0) + 10.0)
    local uy = fy * fy * fy * (fy * (fy * 6.0 - 15.0) + 10.0)
    local uz = fz * fz * fz * (fz * (fz * 6.0 - 15.0) + 10.0)

    local n000 = hash31(ix,     iy,     iz,     sd)
    local n100 = hash31(ix + 1, iy,     iz,     sd)
    local n010 = hash31(ix,     iy + 1, iz,     sd)
    local n110 = hash31(ix + 1, iy + 1, iz,     sd)
    local n001 = hash31(ix,     iy,     iz + 1, sd)
    local n101 = hash31(ix + 1, iy,     iz + 1, sd)
    local n011 = hash31(ix,     iy + 1, iz + 1, sd)
    local n111 = hash31(ix + 1, iy + 1, iz + 1, sd)

    local nx00 = n000 + (n100 - n000) * ux
    local nx10 = n010 + (n110 - n010) * ux
    local nx01 = n001 + (n101 - n001) * ux
    local nx11 = n011 + (n111 - n011) * ux
    local nxy0 = nx00 + (nx10 - nx00) * uy
    local nxy1 = nx01 + (nx11 - nx01) * uy
    return nxy0 + (nxy1 - nxy0) * uz
end

local function fbm3(x, y, z, octaves, sd)
    local sum, amp, norm = 0.0, 0.5, 0.0
    local qx, qy, qz = x, y, z
    local oct = clamp_int(octaves, 1, 5, 3)
    for i = 0, oct - 1 do
        sum = sum + amp * vnoise3(qx, qy, qz, sd + i * 19.7)
        norm = norm + amp
        qx = qx * 2.03 + 11.3
        qy = qy * 2.03 + 7.1
        qz = qz * 2.03 + 3.7
        amp = amp * 0.52
    end
    return (norm > 1e-6) and (sum / norm) or 0.0
end

local function curl3(x, y, z, octaves, sd)
    local eps = 0.025
    local inv2e = 0.5 / eps
    -- 3-component vector potential A = (Ax, Ay, Az) -> curl(A) = (dAz/dy - dAy/dz, dAx/dz - dAz/dx, dAy/dx - dAx/dy)
    local az_py = fbm3(x, y + eps, z, octaves, sd)
    local az_my = fbm3(x, y - eps, z, octaves, sd)
    local az_px = fbm3(x + eps, y, z, octaves, sd)
    local az_mx = fbm3(x - eps, y, z, octaves, sd)

    local ay_pz = fbm3(x + 17.3, y + 9.1, z + eps, octaves, sd + 37.0)
    local ay_mz = fbm3(x + 17.3, y + 9.1, z - eps, octaves, sd + 37.0)
    local ay_px = fbm3(x + 17.3 + eps, y + 9.1, z, octaves, sd + 37.0)
    local ay_mx = fbm3(x + 17.3 - eps, y + 9.1, z, octaves, sd + 37.0)

    local ax_pz = fbm3(x + 31.7, y + 23.4, z + eps, octaves, sd + 73.0)
    local ax_mz = fbm3(x + 31.7, y + 23.4, z - eps, octaves, sd + 73.0)
    local ax_py = fbm3(x + 31.7, y + 23.4 + eps, z, octaves, sd + 73.0)
    local ax_my = fbm3(x + 31.7, y + 23.4 - eps, z, octaves, sd + 73.0)

    local vx = ((az_py - az_my) - (ay_pz - ay_mz)) * inv2e * 0.5
    local vy = ((ax_pz - ax_mz) - (az_px - az_mx)) * inv2e * 0.5
    local vz = ((ay_px - ay_mx) - (ax_py - ax_my)) * inv2e * 0.5
    return vx, vy, vz
end

-- ============================================================================
-- 1. FieldFluidBus (_G._AUL2_BUS.fluid_fields[1..8])
-- ============================================================================

local FieldFluidBus = {}

local function matches_render(rec, obj)
    return rec.stamp == make_render_stamp(obj)
end

function FieldFluidBus.buffer_name(slot)
    return "cache:__aul2_ffield_" .. tostring(clamp_int(slot, 1, 8, 1))
end

function FieldFluidBus.get(slot, obj)
    return read_slot("fluid_fields", slot, 8, obj)
end

function FieldFluidBus.publish(obj, slot, cfg)
    cfg = (raw_type(cfg) == "table") and cfg or {}
    local s = clamp_int(slot, 1, 8, 1)
    local w, h = get_obj_wh(obj, cfg.w, cfg.h)
    local kind = clamp_int(cfg.kind, 0, 4, 0)
    local amp = clamp(cfg.amp, -20.0, 20.0, 1.0)
    local freq = clamp(cfg.freq, 0.05, 64.0, 3.0)
    local speed = clamp(cfg.speed, -32.0, 32.0, 1.0)

    local dir_x = safe_num(cfg.dir_x, nil)
    local dir_y = safe_num(cfg.dir_y, nil)
    if dir_x == nil or dir_y == nil then
        local ang = safe_num(cfg.angle_rad, nil)
        if ang == nil then
            ang = clamp(cfg.angle_deg, -3600.0, 3600.0, 0.0) * DEG2RAD
        end
        dir_x = math_cos(ang)
        dir_y = math_sin(ang)
    else
        local dlen = math_sqrt(dir_x * dir_x + dir_y * dir_y)
        if dlen > 1e-6 then
            dir_x = dir_x / dlen
            dir_y = dir_y / dlen
        else
            dir_x, dir_y = 1.0, 0.0
        end
    end

    local cx = clamp(cfg.cx, -4.0, 5.0, 0.5)
    local cy = clamp(cfg.cy, -4.0, 5.0, 0.5)
    local cz = clamp(cfg.cz, -1000.0, 1000.0, 0.0)
    local radius = clamp(cfg.radius, 0.02, 4.0, 0.55)
    local seed = clamp(cfg.seed, 0.0, 99999.0, 1.0)
    local t_sec = clamp(
        cfg.time ~= nil and cfg.time or (raw_type(obj) == "table" and obj.time or 0.0),
        -1e6, 1e6, 0.0
    )
    local vel_range = clamp(cfg.vel_range, 0.1, 32.0, DEFAULT_VEL_RANGE)
    local buf = FieldFluidBus.buffer_name(s)
    local stamp, scene, frame, batch, is_ref = make_render_stamp(obj)

    local has_fluid_tex = false
    local fluid_vel_buf = "object"
    local native_fluid = false

    -- Kind 4: GfxCore 2D MacCormack Navier-Stokes Fluid Simulation (with seamless Curl fallback)
    if kind == 4 and raw_type(obj) == "table" then
        local B = get_aul2box()
        local pfx = "cache:__aul2_ffsim_" .. tostring(s) .. "_"
        local va, vb = pfx .. "va", pfx .. "vb"
        local da, db = pfx .. "da", pfx .. "db"
        local div_b, pa, pb, obs_b = pfx .. "div", pfx .. "pa", pfx .. "pb", pfx .. "obs"
        local sim_w = math_min(w, 512)
        local sim_h = math_min(h, 512)
        if B and raw_type(B.fluid_gpu_step) == "function" and raw_type(obj.clearbuffer) == "function" then
            local ok_f, res_f = pcall(B.fluid_gpu_step, {
                w = sim_w, h = sim_h,
                vel_a = va, vel_b = vb, dye_a = da, dye_b = db,
                div = div_b, pr_a = pa, pr_b = pb, obs = obs_b,
                dt = clamp(cfg.dt, 0.001, 2.0, 0.65),
                maccormack = (cfg.maccormack ~= false),
                vel_dissipation = clamp(cfg.dissipation, 0.8, 0.999, 0.985),
                dye_dissipation = clamp(cfg.dissipation, 0.8, 0.999, 0.988),
                vorticity = clamp(cfg.vorticity, 0.0, 40.0, 14.0),
                pressure_iters = clamp_int(cfg.pressure_iters, 4, 32, 12),
                splat_active = true,
                splat_u = clamp(cx, 0.05, 0.95, 0.5),
                splat_v = clamp(cy, 0.05, 0.95, 0.5),
                splat_radius = clamp(radius * 0.25, 0.02, 0.35, 0.08),
                splat_fx = dir_x * amp * 45.0,
                splat_fy = dir_y * amp * 45.0,
                reset = (cfg.reset == true or cfg.reset == 1),
                use_obstacle = false,
            })
            if ok_f and res_f then
                has_fluid_tex = true
                fluid_vel_buf = va
                native_fluid = true
            end
        end
    end

    local shader_name = cfg.local_shader and "ps_ffield_bake" or SHADER_FFIELD_BAKE
    local has_gpu_tex = false
    if raw_type(obj) == "table" and (raw_type(obj.pixelshader) == "function" or get_aul2box() ~= nil) then
        if raw_type(obj.clearbuffer) == "function" then
            pcall(obj.clearbuffer, buf, w, h)
        end
        local bake_consts = {
            w, h, kind, amp,
            freq, speed, dir_x, dir_y,
            cx, cy, radius, seed,
            t_sec, vel_range, has_fluid_tex and 1.0 or 0.0, 0.0,
            0.0, 0.0, 0.0, 0.0
        }
        has_gpu_tex = dispatch_pixel(obj, shader_name, buf, fluid_vel_buf, bake_consts, "copy", "clamp", false)

        local preview = clamp_int(cfg.preview, 0, 2, 0)
        if preview > 0 then
            local ptarget = cfg.preview_target or "object"
            local prev_consts = {
                w, h, kind, amp,
                freq, speed, dir_x, dir_y,
                cx, cy, radius, seed,
                t_sec, vel_range, has_fluid_tex and 1.0 or 0.0, preview,
                0.0, 0.0, 0.0, 0.0
            }
            dispatch_pixel(obj, shader_name, ptarget, fluid_vel_buf, prev_consts, "copy", "clamp",
                cfg.final ~= false and ptarget == "object")
        end
    end

    local rec = {
        slot = s,
        kind = kind,
        amp = amp,
        freq = freq,
        speed = speed,
        dir_x = dir_x,
        dir_y = dir_y,
        cx = cx,
        cy = cy,
        cz = cz,
        radius = radius,
        seed = seed,
        time = t_sec,
        vel_range = vel_range,
        buf = buf,
        w = w,
        h = h,
        has_gpu_tex = has_gpu_tex,
        sample_vel = FieldFluidBus.sample_vel,
        matches = matches_render,
        native_fluid = native_fluid,
        stamp = stamp,
        scene = scene,
        frame = frame,
        batch = batch,
        reference = is_ref,
    }
    local tbl = ensure_bus_sub("fluid_fields")
    tbl[s] = rec
    return rec
end

function FieldFluidBus.sample_vel(slot, x, y, z, t, obj)
    local rec = FieldFluidBus.get(slot, obj)
    if not rec then
        return 0.0, 0.0, 0.0, 0.0
    end
    local px = safe_num(x, rec.cx or 0.5)
    local py = safe_num(y, rec.cy or 0.5)
    local pz = safe_num(z, rec.cz or 0.0)
    local ts = (t ~= nil and is_finite(t)) and t or safe_num(rec.time, 0.0)

    local kind = rec.kind or 0
    local amp = safe_num(rec.amp, 1.0)
    local freq = math_max(safe_num(rec.freq, 3.0), 0.05)
    local spd = safe_num(rec.speed, 1.0)
    local sd = safe_num(rec.seed, 1.0)
    local cx = safe_num(rec.cx, 0.5)
    local cy = safe_num(rec.cy, 0.5)
    local cz = safe_num(rec.cz, 0.0)
    local rad = math_max(safe_num(rec.radius, 0.55), 0.02)
    local dx = safe_num(rec.dir_x, 1.0)
    local dy = safe_num(rec.dir_y, 0.0)

    local vx, vy, vz, sc = 0.0, 0.0, 0.0, 0.0

    if kind == 0 or kind == 4 then
        -- 2D/3D Curl Turbulence (and Fluid Sim analytic counterpart)
        local oct = (kind == 4) and 4 or 3
        local qx = (px - cx) * freq
        local qy = (py - cy) * freq
        local qz = (pz - cz) * freq + ts * spd * 0.45
        local cvx, cvy, cvz = curl3(qx, qy, qz, oct, sd)
        local boost = (kind == 4) and 1.25 or 1.0
        vx = cvx * amp * boost
        vy = cvy * amp * boost
        vz = cvz * amp * boost
        sc = math_sqrt(vx * vx + vy * vy + vz * vz)
    elseif kind == 1 then
        -- fBm Directional Wind
        local gx = px * freq - dx * ts * spd
        local gy = py * freq - dy * ts * spd
        local gz = pz * freq + ts * spd * 0.35
        local gust = 0.72 + 0.45 * fbm3(gx * 0.35, gy * 0.35, gz * 0.5 + 13.1, 2, sd + 71.0)
        local nx = fbm3(gx, gy, gz, 3, sd)
        local ny = fbm3(gx + 17.3, gy + 9.1, gz + 5.7, 3, sd + 37.0)
        local nz = fbm3(gx + 31.1, gy + 19.7, gz + 11.3, 2, sd + 83.0)
        vx = (dx * gust + nx * 0.55) * amp
        vy = (dy * gust + ny * 0.55) * amp
        vz = (nz * 0.40) * amp
        sc = clamp(gust * math_abs(amp), 0.0, 1e6, 0.0)
    elseif kind == 2 then
        -- Vortex Swirl (Rankine profile + smooth Gaussian radial decay)
        local rx = px - cx
        local ry = py - cy
        local rz = pz - cz
        local r2 = rx * rx + ry * ry
        local r = math_sqrt(r2 + 1e-8)
        local falloff = math_exp(-r2 / (rad * rad))
        local core = (r / (r + rad * 0.18)) * falloff
        local swirl = amp * core * (1.0 + 0.12 * math_sin(r * freq * 6.2831853 - ts * spd * 2.5))
        local tx = -ry / r
        local ty = rx / r
        vx = tx * swirl - (rx / r) * swirl * 0.12
        vy = ty * swirl - (ry / r) * swirl * 0.12
        vz = math_sin(rz * freq + ts * spd) * amp * falloff * 0.15
        sc = falloff
    elseif kind == 3 then
        -- Radial Burst / Attract (positive amp = outward burst, negative = inward attract)
        local rx = px - cx
        local ry = py - cy
        local rz = pz - cz
        local r2 = rx * rx + ry * ry + rz * rz
        local r = math_sqrt(r2 + 1e-8)
        local falloff = math_exp(-r2 / (rad * rad))
        local wave = 0.85 + 0.15 * math_cos(r * freq * 4.0 - ts * spd * 3.0)
        local mag = amp * (r / (r + rad * 0.15)) * falloff * wave
        vx = (rx / r) * mag
        vy = (ry / r) * mag
        vz = (rz / r) * mag
        sc = math_abs(mag)
    end

    return safe_num(vx, 0.0), safe_num(vy, 0.0), safe_num(vz, 0.0), safe_num(sc, 0.0)
end

-- ============================================================================
-- 2. TrackBus (_G._AUL2_BUS.tracks[1..16])
-- ============================================================================

local TrackBus = {}

local function scan_pixel_feature(obj, kind, w, h, search_x, search_y, search_r, thresh)
    if raw_type(obj) ~= "table" or raw_type(obj.getpixel) ~= "function" then
        return nil, nil, 0.0
    end
    local hw, hh = w * 0.5, h * 0.5
    local cx_px = hw + clamp(search_x, -hw, hw, 0.0)
    local cy_px = hh + clamp(search_y, -hh, hh, 0.0)
    local sr = clamp(search_r, 8.0, math_max(w, h), math_max(w, h) * 0.5)

    local x0, x1, y0, y1
    if kind == 1 then
        x0 = clamp_int(cx_px - sr, 0, w - 1, 0)
        x1 = clamp_int(cx_px + sr, 0, w - 1, w - 1)
        y0 = clamp_int(cy_px - sr, 0, h - 1, 0)
        y1 = clamp_int(cy_px + sr, 0, h - 1, h - 1)
    else
        x0, x1, y0, y1 = 0, w - 1, 0, h - 1
    end

    local span_x = math_max(1, x1 - x0)
    local span_y = math_max(1, y1 - y0)
    local step_x = math_max(1, math_floor(span_x / 20))
    local step_y = math_max(1, math_floor(span_y / 20))

    local sum_w, sum_x, sum_y, peak_w = 0.0, 0.0, 0.0, 0.0
    local th = clamp(thresh, 0.0, 0.99, 0.65)
    local py = y0
    while py <= y1 do
        local px = x0
        while px <= x1 do
            local ok, r, g, b, a = pcall(obj.getpixel, px, py, "rgb")
            if ok and is_finite(r) and is_finite(g) and is_finite(b) then
                local av = is_finite(a) and clamp(a, 0.0, 1.0, 1.0) or 1.0
                if av > 0.01 then
                    local wt
                    if kind == 1 then
                        local lum = (0.2126 * r + 0.7152 * g + 0.0722 * b) / 255.0
                        local exc = lum - th
                        wt = (exc > 0.0) and (exc * exc * av) or 0.0
                    else
                        wt = av
                    end
                    if wt > 0.0 then
                        sum_w = sum_w + wt
                        sum_x = sum_x + (px - hw) * wt
                        sum_y = sum_y + (py - hh) * wt
                        if wt > peak_w then peak_w = wt end
                    end
                end
            end
            px = px + step_x
        end
        py = py + step_y
    end
    if sum_w > 1e-6 then
        local conf = clamp(peak_w * 2.5, 0.05, 1.0, 0.5)
        return sum_x / sum_w, sum_y / sum_w, conf
    end
    return nil, nil, 0.0
end

local function make_rect_corners(cx, cy, w, h, scale, rot_deg)
    local hw = w * 0.5 * scale
    local hh = h * 0.5 * scale
    local rad = rot_deg * DEG2RAD
    local cs, sn = math_cos(rad), math_sin(rad)
    local function xform(lx, ly)
        return cx + lx * cs - ly * sn, cy + lx * sn + ly * cs
    end
    local x0, y0 = xform(-hw, -hh)
    local x1, y1 = xform( hw, -hh)
    local x2, y2 = xform( hw,  hh)
    local x3, y3 = xform(-hw,  hh)
    return { x0 = x0, y0 = y0, x1 = x1, y1 = y1, x2 = x2, y2 = y2, x3 = x3, y3 = y3 }
end

function TrackBus.get(slot, obj)
    return read_slot("tracks", slot, 16, obj)
end

function TrackBus.publish(obj, slot, cfg)
    cfg = (raw_type(cfg) == "table") and cfg or {}
    local s = clamp_int(slot, 1, 16, 1)
    local w, h = get_obj_wh(obj, cfg.w, cfg.h)
    local kind = clamp_int(cfg.kind, 0, 3, 0)
    local stamp, scene, frame, batch, is_ref = make_render_stamp(obj)

    local obj_x = (raw_type(obj) == "table") and (safe_num(obj.x, 0.0) + safe_num(obj.ox, 0.0)) or 0.0
    local obj_y = (raw_type(obj) == "table") and (safe_num(obj.y, 0.0) + safe_num(obj.oy, 0.0)) or 0.0
    local obj_z = (raw_type(obj) == "table") and (safe_num(obj.z, 0.0) + safe_num(obj.oz, 0.0)) or 0.0
    local obj_sc = (raw_type(obj) == "table") and clamp(obj.zoom, 0.001, 1000.0, 1.0) or 1.0
    local obj_rz = (raw_type(obj) == "table") and safe_num(obj.rz, 0.0) or 0.0

    local off_x = safe_num(cfg.ox, 0.0)
    local off_y = safe_num(cfg.oy, 0.0)

    local tx = (cfg.x ~= nil) and safe_num(cfg.x, obj_x) or (obj_x + off_x)
    local ty = (cfg.y ~= nil) and safe_num(cfg.y, obj_y) or (obj_y + off_y)
    local tz = (cfg.z ~= nil) and safe_num(cfg.z, obj_z) or obj_z
    local scale = (cfg.scale ~= nil) and clamp(cfg.scale, 0.001, 1000.0, obj_sc) or obj_sc
    local rot_deg = (cfg.rot_deg ~= nil) and safe_num(cfg.rot_deg, obj_rz) or obj_rz
    local conf = clamp(cfg.conf, 0.0, 1.0, 1.0)
    local corners = nil

    if kind == 1 then
        -- Bright-Spot Auto-Track
        if cfg.x == nil or cfg.y == nil then
            if cfg.scan_pixels ~= false then
                local fx, fy, fc = scan_pixel_feature(obj, 1, w, h, off_x, off_y, cfg.radius or 180.0, cfg.thresh or 0.65)
                if fx and fy then
                    tx = obj_x + fx
                    ty = obj_y + fy
                    conf = fc
                else
                    conf = 0.25
                end
            end
        end
    elseif kind == 2 then
        -- 4-Point Planar Anchor
        local c = cfg.corners
        if raw_type(c) == "table" then
            local x0, y0, x1, y1, x2, y2, x3, y3
            if c.x0 ~= nil then
                x0, y0 = safe_num(c.x0, -w * 0.35), safe_num(c.y0, -h * 0.35)
                x1, y1 = safe_num(c.x1,  w * 0.35), safe_num(c.y1, -h * 0.35)
                x2, y2 = safe_num(c.x2,  w * 0.35), safe_num(c.y2,  h * 0.35)
                x3, y3 = safe_num(c.x3, -w * 0.35), safe_num(c.y3,  h * 0.35)
            else
                x0, y0 = safe_num(c[1], -w * 0.35), safe_num(c[2], -h * 0.35)
                x1, y1 = safe_num(c[3],  w * 0.35), safe_num(c[4], -h * 0.35)
                x2, y2 = safe_num(c[5],  w * 0.35), safe_num(c[6],  h * 0.35)
                x3, y3 = safe_num(c[7], -w * 0.35), safe_num(c[8],  h * 0.35)
            end
            corners = {
                x0 = obj_x + x0, y0 = obj_y + y0,
                x1 = obj_x + x1, y1 = obj_y + y1,
                x2 = obj_x + x2, y2 = obj_y + y2,
                x3 = obj_x + x3, y3 = obj_y + y3,
            }
            if cfg.x == nil then tx = (corners.x0 + corners.x1 + corners.x2 + corners.x3) * 0.25 + off_x end
            if cfg.y == nil then ty = (corners.y0 + corners.y1 + corners.y2 + corners.y3) * 0.25 + off_y end
            local top_dx, top_dy = corners.x1 - corners.x0, corners.y1 - corners.y0
            local bot_dx, bot_dy = corners.x2 - corners.x3, corners.y2 - corners.y3
            local avg_dx, avg_dy = (top_dx + bot_dx) * 0.5, (top_dy + bot_dy) * 0.5
            local top_len = math_sqrt(top_dx * top_dx + top_dy * top_dy)
            local side_dx, side_dy = corners.x3 - corners.x0, corners.y3 - corners.y0
            local side_len = math_sqrt(side_dx * side_dx + side_dy * side_dy)
            if cfg.rot_deg == nil and (math_abs(avg_dx) + math_abs(avg_dy)) > 1e-5 then
                rot_deg = math_atan2(avg_dy, avg_dx) * RAD2DEG
            end
            if cfg.scale == nil then
                local ref_w = math_max(w * 0.7, 1.0)
                local ref_h = math_max(h * 0.7, 1.0)
                scale = clamp(0.5 * (top_len / ref_w + side_len / ref_h), 0.01, 100.0, 1.0)
            end
        end
    elseif kind == 3 then
        -- Object Centroid / CompKit Optical Flow
        local ck_flow = peek_bus_sub("compkit_flow")
        local cf = ck_flow and ck_flow[s]
        if raw_type(cf) == "table" and is_finite(cf.x) and is_finite(cf.y) then
            tx = safe_num(cf.x, tx) + off_x
            ty = safe_num(cf.y, ty) + off_y
            conf = clamp(cf.conf, 0.0, 1.0, 0.95)
        elseif cfg.x == nil or cfg.y == nil then
            if cfg.scan_pixels ~= false then
                local fx, fy, fc = scan_pixel_feature(obj, 3, w, h, off_x, off_y, math_max(w, h), 0.0)
                if fx and fy then
                    tx = obj_x + fx + off_x
                    ty = obj_y + fy + off_y
                    conf = fc
                end
            end
        end
    end

    if not corners then
        corners = make_rect_corners(tx, ty, w, h, scale, rot_deg)
    end

    -- Frame-to-frame motion delta & optional exponential smoothing
    local hist = ensure_bus_sub("tracks_hist")
    local prev = hist[s]
    local smooth = clamp(cfg.smooth, 0.0, 0.95, 0.0)
    local dx, dy = 0.0, 0.0
    if raw_type(prev) == "table" and prev.scene == scene then
        local df = frame - (prev.frame or frame)
        if df == 1 or df == 0 then
            if smooth > 1e-4 and df == 1 then
                tx = prev.x + (tx - prev.x) * (1.0 - smooth)
                ty = prev.y + (ty - prev.y) * (1.0 - smooth)
            end
            dx = (cfg.dx ~= nil) and safe_num(cfg.dx, 0.0) or (tx - prev.x)
            dy = (cfg.dy ~= nil) and safe_num(cfg.dy, 0.0) or (ty - prev.y)
        elseif cfg.dx ~= nil or cfg.dy ~= nil then
            dx = safe_num(cfg.dx, 0.0)
            dy = safe_num(cfg.dy, 0.0)
        end
    else
        dx = safe_num(cfg.dx, 0.0)
        dy = safe_num(cfg.dy, 0.0)
    end

    local rec = {
        slot = s,
        kind = kind,
        x = safe_num(tx, 0.0),
        y = safe_num(ty, 0.0),
        z = safe_num(tz, 0.0),
        dx = safe_num(dx, 0.0),
        dy = safe_num(dy, 0.0),
        scale = clamp(scale, 0.001, 1000.0, 1.0),
        rot_deg = safe_num(rot_deg, 0.0),
        corners = corners,
        conf = clamp(conf, 0.0, 1.0, 1.0),
        frame = frame,
        stamp = stamp,
        scene = scene,
        batch = batch,
        reference = is_ref,
        w = w,
        h = h,
    }
    local tbl = ensure_bus_sub("tracks")
    tbl[s] = rec
    hist[s] = { x = rec.x, y = rec.y, frame = frame, scene = scene }
    return rec
end

function TrackBus.eval_offset(slot, ref_x, ref_y)
    local rx = safe_num(ref_x, 0.0)
    local ry = safe_num(ref_y, 0.0)
    local rec = TrackBus.get(slot)
    if not rec then
        return rx, ry, 0.0, 0.0, 0.0, 1.0
    end
    local tx = safe_num(rec.x, 0.0) + rx
    local ty = safe_num(rec.y, 0.0) + ry
    local dx = safe_num(rec.dx, 0.0)
    local dy = safe_num(rec.dy, 0.0)
    local rot_deg = safe_num(rec.rot_deg, 0.0)
    local scale = clamp(rec.scale, 0.001, 1000.0, 1.0)
    return tx, ty, dx, dy, rot_deg, scale
end

-- ============================================================================
-- 3. WarpCore (_G._AUL2_BUS.warp[1..8])
-- ============================================================================

local WarpCore = {}

function WarpCore.buffer_name(slot)
    return "cache:__aul2_uv_field_" .. tostring(clamp_int(slot, 1, 8, 1))
end

local function warp_scratch_name(slot)
    return "cache:__aul2_uv_tmp_" .. tostring(clamp_int(slot, 1, 8, 1))
end

function WarpCore.get(slot, obj)
    return read_slot("warp", slot, 8, obj)
end

function WarpCore.clear(obj, slot, w, h, max_range, opts)
    local s = clamp_int(slot, 1, 8, 1)
    local rw, rh = get_obj_wh(obj, w, h)
    local mr = clamp(max_range, 0.05, 4.0, DEFAULT_UV_MAX_RANGE)
    local buf = WarpCore.buffer_name(s)
    local stamp, scene, frame, batch, is_ref = make_render_stamp(obj)

    if raw_type(obj) == "table" then
        if raw_type(obj.clearbuffer) == "function" then
            pcall(obj.clearbuffer, buf, rw, rh)
        end
        local sh = (raw_type(opts) == "table" and opts.local_shader) and "ps_warp_accum" or SHADER_WARP_ACCUM
        local clr_consts = {
            rw, rh, -1.0, 0.0,
            0.0, 0.0, 1.0, 0.0,
            0.5, 0.5, 0.5, 0.0,
            0.0, 0.0, mr, 0.0,
            0.0, 0.0, 0.0, 0.0,
            0.0, 1.0, 0.0, 0.0
        }
        dispatch_pixel(obj, sh, buf, { "object", "object", "object" }, clr_consts, "copy", "clamp", false)
    end

    local rec = {
        slot = s,
        buf = buf,
        w = rw,
        h = rh,
        max_range = mr,
        stages = 0,
        valid = true,
        stamp = stamp,
        scene = scene,
        frame = frame,
        batch = batch,
        reference = is_ref,
    }
    local tbl = ensure_bus_sub("warp")
    tbl[s] = rec
    return rec
end

function WarpCore.accumulate_stage(obj, slot, stage_kind, params)
    params = (raw_type(params) == "table") and params or {}
    local s = clamp_int(slot, 1, 8, 1)
    local kind = clamp_int(stage_kind, 0, 6, 0)
    local w, h = get_obj_wh(obj, params.w, params.h)
    local mr = clamp(params.max_range, 0.05, 4.0, DEFAULT_UV_MAX_RANGE)
    local stamp, scene, frame, batch, is_ref = make_render_stamp(obj)

    local rec = WarpCore.get(s)
    local need_init = (not rec) or (not rec.valid) or (params.reset == true) or (params.reset == 1)
        or (rec.w ~= w) or (rec.h ~= h)
        or rec.scene ~= scene or rec.reference ~= is_ref
        or (params.preserve_across_frames ~= true and rec.stamp ~= stamp)

    if need_init then
        rec = WarpCore.clear(obj, s, w, h, mr, { local_shader = params.local_shader })
    end

    local buf = rec.buf
    local scratch = warp_scratch_name(s)
    local has_prev = (rec.stages and rec.stages > 0) and 1.0 or 0.0
    local prev_tex = "object"

    if has_prev > 0.5 and raw_type(obj) == "table" and raw_type(obj.copybuffer) == "function" then
        local ok_cp, cp_res = pcall(obj.copybuffer, scratch, buf)
        if ok_cp and cp_res ~= false then
            prev_tex = scratch
        else
            prev_tex = buf
        end
    elseif has_prev > 0.5 then
        prev_tex = buf
    end

    local strength = clamp(params.strength, -10.0, 10.0, 0.25)
    local scale_v  = clamp(params.scale, -10.0, 10.0, 0.0)
    local freq_v   = clamp(params.freq, 0.05, 64.0, 4.0)
    local speed_v  = clamp(params.speed, -32.0, 32.0, 1.0)
    local center_u = clamp(params.cx, -4.0, 5.0, 0.5)
    local center_v = clamp(params.cy, -4.0, 5.0, 0.5)
    local radius_v = clamp(params.radius, 0.02, 4.0, 0.6)
    local angle_r  = (params.angle_rad ~= nil) and safe_num(params.angle_rad, 0.0)
        or (clamp(params.angle_deg, -3600.0, 3600.0, 0.0) * DEG2RAD)
    local t_sec = clamp(
        params.time ~= nil and params.time or (raw_type(obj) == "table" and obj.time or 0.0),
        -1e6, 1e6, 0.0
    )
    local seed_v = clamp(params.seed, 0.0, 99999.0, 1.0)

    local aux_tex = "object"
    local aux_mode = 0.0
    local track_dx, track_dy, track_rot, track_scale = 0.0, 0.0, 0.0, 1.0
    local fluid_kind = 0.0

    if kind == 4 then
        -- Stage 4: FieldFluidBus Slot
        local fslot = clamp_int(params.fslot or params.field_slot, 1, 8, 1)
        local frec = FieldFluidBus.get(fslot, obj)
        if frec then
            scale_v = clamp(frec.vel_range, 0.1, 32.0, DEFAULT_VEL_RANGE)
            if frec.has_gpu_tex and raw_type(frec.buf) == "string" and frec.buf ~= "" then
                aux_tex = frec.buf
                aux_mode = 0.0 -- GPU velocity texture mode
            else
                -- Analytic fallback directly from descriptor
                aux_mode = 1.0
                fluid_kind = clamp_int(frec.kind, 0, 3, 0)
                strength = strength * safe_num(frec.amp, 1.0)
                freq_v = safe_num(frec.freq, freq_v)
                speed_v = safe_num(frec.speed, speed_v)
                center_u = safe_num(frec.cx, center_u)
                center_v = safe_num(frec.cy, center_v)
                radius_v = safe_num(frec.radius, radius_v)
                seed_v = safe_num(frec.seed, seed_v)
                t_sec = safe_num(frec.time, t_sec)
                track_dx = safe_num(frec.dir_x, 1.0)
                track_dy = safe_num(frec.dir_y, 0.0)
            end
        else
            -- No published field yet: default gentle curl fallback
            aux_mode = 1.0
            fluid_kind = 0.0
        end
    elseif kind == 5 then
        -- Stage 5: TrackBus Flow / Follow
        local tslot = clamp_int(params.tslot or params.track_slot, 1, 16, 1)
        local trec = TrackBus.get(tslot, obj)
        if trec then
            center_u = clamp(0.5 + safe_num(trec.x, 0.0) / math_max(w, 1), -2.0, 3.0, 0.5)
            center_v = clamp(0.5 + safe_num(trec.y, 0.0) / math_max(h, 1), -2.0, 3.0, 0.5)
            track_dx = safe_num(trec.dx, 0.0) / math_max(w, 1)
            track_dy = safe_num(trec.dy, 0.0) / math_max(h, 1)
            -- If frame delta is zero (static anchor), allow offset displacement from screen center
            if math_abs(track_dx) < 1e-6 and math_abs(track_dy) < 1e-6 and params.use_position_offset ~= false then
                track_dx = safe_num(trec.x, 0.0) / math_max(w, 1)
                track_dy = safe_num(trec.y, 0.0) / math_max(h, 1)
            end
            track_rot = safe_num(trec.rot_deg, 0.0) * DEG2RAD
            track_scale = clamp(trec.scale, 0.05, 20.0, 1.0)
        end
    elseif kind == 6 then
        -- Stage 6: Custom UV / Luma Map (via B.resolve_map or explicit map_buf)
        aux_mode = clamp_int(params.map_type, 0, 1, 0)
        if raw_type(params.map_buf) == "string" and params.map_buf ~= "" then
            aux_tex = params.map_buf
        else
            local B = get_aul2box()
            if B and raw_type(B.resolve_map) == "function" then
                local cache_m = "cache:__aul2_wmap_" .. tostring(s)
                local ok_m, resolved = pcall(
                    B.resolve_map, obj,
                    params.map_mode or 1,
                    params.map_slot or 0,
                    params.map_file or "",
                    params.map_layer or 0,
                    cache_m,
                    nil
                )
                if ok_m and raw_type(resolved) == "string" and resolved ~= "" then
                    aux_tex = resolved
                end
            end
        end
    end

    -- Optional MaskBus weighting
    local mask_buf = resolve_mask_bus_buffer(obj, params.mask_slot)
    local has_mask = mask_buf and 1.0 or 0.0
    local mask_inv = (params.mask_invert == true or params.mask_invert == 1) and 1.0 or 0.0
    local mask_tex = mask_buf or "object"

    local shader_name = params.local_shader and "ps_warp_accum" or SHADER_WARP_ACCUM
    local consts = {
        w, h, kind, has_prev,
        strength, scale_v, freq_v, speed_v,
        center_u, center_v, radius_v, angle_r,
        t_sec, seed_v, rec.max_range, has_mask,
        mask_inv, aux_mode, track_dx, track_dy,
        track_rot, track_scale, fluid_kind, 0.0
    }
    local ok_d = dispatch_pixel(obj, shader_name, buf, { prev_tex, aux_tex, mask_tex }, consts, "copy", "clamp", false)

    rec.valid = ok_d
    if ok_d then
        rec.stages = (rec.stages or 0) + 1
        -- The packed field stores 0.5 + displacement/max_range. Its range
        -- is a conservative bound even for an externally supplied flow map.
        -- Keep the bound in UV units across all stages, without a GPU readback.
        local cap=rec.max_range*.5
        local ax,ay=cap,cap
        local gain=math_abs(strength)
        if kind==0 then
            local x=math_max(math_abs(center_u),math_abs(1-center_u))
            local y=math_max(math_abs(center_v),math_abs(1-center_v))
            local r2=(x*w/h)^2+y*y
            local f=r2*(gain+math_abs(scale_v)*r2)
            ax,ay=x*f,y*f
        elseif kind==2 then
            ax,ay=.12*gain*h/w,.12*gain
        elseif kind==3 then
            local r=.43*radius_v*(math_abs(angle_r+strength*2.5)+.65*math_abs(scale_v))
            ax,ay=r*h/w,r
        elseif kind==5 and (track_rot==0 or strength==0) and (track_scale==1 or strength==0) then
            ax,ay=gain*math_abs(track_dx),gain*math_abs(track_dy)
        elseif gain==0 then
            ax,ay=0,0
        end
        rec.reach_x=math_min(cap,(rec.reach_x or 0)+ax)
        rec.reach_y=math_min(cap,(rec.reach_y or 0)+ay)
    end
    rec.last_stage = kind
    rec.stamp = stamp
    rec.scene = scene
    rec.frame = frame
    rec.batch = batch
    rec.reference = is_ref
    rec.gpu_ok = ok_d
    return rec
end

function WarpCore.resolve(obj, slot, opts)
    opts = (raw_type(opts) == "table") and opts or {}
    local s = clamp_int(slot, 1, 8, 1)
    local rec = WarpCore.get(s, obj)
    local w, h = get_obj_wh(obj, opts.w or (rec and rec.w), opts.h or (rec and rec.h))
    local mr = rec and clamp(rec.max_range, 0.05, 4.0, DEFAULT_UV_MAX_RANGE) or DEFAULT_UV_MAX_RANGE
    local has_uv = (rec and rec.valid and (rec.stages or 0) > 0) and 1.0 or 0.0
    local uv_buf = (has_uv > 0.5 and rec.buf) or "object"

    local sampler_mode = clamp_int(opts.sampler, 0, 3, 1)
    local edge_mode = clamp_int(opts.edge, 0, 3, 0)
    local chroma = clamp(opts.chroma, 0.0, 1.0, 0.0)
    local amount = clamp(opts.amount, -5.0, 5.0, 1.0)
    local preview = clamp_int(opts.preview, 0, 1, 0)

    local target = opts.target or "object"
    local src = opts.src or "object"
    local is_final = (opts.final == true) and (target == "object")
    local shader_name = opts.local_shader and "ps_warp_resolve" or SHADER_WARP_RESOLVE

    local smp_str = "clamp"
    if edge_mode == 0 then smp_str = "clip"
    elseif edge_mode == 2 then smp_str = "mirror"
    elseif edge_mode == 3 then smp_str = "loop"
    end

    local consts = {
        w, h, mr, sampler_mode,
        edge_mode, chroma, amount, preview,
        has_uv, 0.0, 0.0, 0.0
    }
    if has_uv>0 and preview==0 and edge_mode==0 and amount~=0 and target=="object" and src=="object"
        and opts.fix_size~=true and opts.fix_size~=1 then
        local B=get_aul2box()
        local scale=math_abs(amount)*(1+.08*chroma)
        local dx,dy=(rec.reach_x or mr*.5)*scale*w,(rec.reach_y or mr*.5)*scale*h
        if (dx>0 or dy>0) and B and B.render and B.render.canvas_pixel then
            local guard=sampler_mode==0 and 1 or 3
            return B.render.canvas_pixel(obj,shader_name,{src,uv_buf},consts,"clip",
                dx>0 and dx+guard or 0,dy>0 and dy+guard or 0,not is_final)~=false
        end
    end
    consts[13],consts[14],consts[15],consts[16]=0,0,0,0
    return dispatch_pixel(obj, shader_name, target, { src, uv_buf }, consts, "copy", smp_str, is_final)
end

return {
    _VERSION      = "1.0.0",
    WarpCore      = WarpCore,
    FieldFluidBus = FieldFluidBus,
    TrackBus      = TrackBus,
}

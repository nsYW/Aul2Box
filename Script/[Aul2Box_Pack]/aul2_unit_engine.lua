-- aul2_unit_engine.lua (AviUtl2 / LuaJIT 2.1 x64 + Lua 5.1 compatible, UTF-8 without BOM, LF)
-- Unified Unit Stream, Ordering, Stagger, Easing, Text Clustering & Volume-Preserving Squash-Stretch Engine

local U = {}
U._VERSION = "1.0.0-au2"
U._NAME    = "aul2_unit_engine"

local raw_type   = _G.type
local math_abs   = math.abs
local math_cos   = math.cos
local math_exp   = math.exp
local math_floor = math.floor
local math_huge  = math.huge
local math_max   = math.max
local math_min   = math.min
local math_pi    = math.pi
local math_pow   = math.pow
local math_sin   = math.sin
local math_sqrt  = math.sqrt
local tostring   = tostring
local tonumber   = tonumber
local ipairs     = ipairs

local PI     = math_pi
local TWO_PI = 2.0 * math_pi
local HALF_PI = 0.5 * math_pi

-- ============================================================================
-- 1. NaN-Safe Math & Deterministic Hash Helpers

local function is_finite(x)
    return raw_type(x) == "number" and (x == x) and (x ~= math_huge) and (x ~= -math_huge)
end

local function safe_num(x, def)
    if raw_type(x) == "number" and (x == x) and (x ~= math_huge) and (x ~= -math_huge) then
        return x
    end
    return def or 0.0
end

local function clamp(x, lo, hi)
    if not (lo == lo) then lo = 0.0 end
    if not (hi == hi) then hi = lo end
    if lo > hi then lo, hi = hi, lo end
    if not (x >= lo) then return lo end
    if not (x <= hi) then return hi end
    return x
end

local function saturate(x)
    if not (x >= 0.0) then return 0.0 end
    if not (x <= 1.0) then return 1.0 end
    return x
end

local function smoothstep01(x)
    local t = saturate(x)
    return t * t * (3.0 - 2.0 * t)
end

local function hash01(idx, seed)
    local i = math_floor(safe_num(idx, 0.0) + 0.5)
    local s = math_floor(safe_num(seed, 1.0) + 0.5)
    local v = math_sin(i * 127.1 + s * 311.7 + 74.7) * 43758.5453123
    return v - math_floor(v)
end

U.is_finite    = is_finite
U.safe_num     = safe_num
U.clamp        = clamp
U.saturate     = saturate
U.smoothstep01 = smoothstep01
U.hash01       = hash01

-- ============================================================================
-- 2. Standardized Unit Stream Bus (_G._AUL2_BUS.units)

local function ensure_bus_units()
    local bus = _G._AUL2_BUS
    if raw_type(bus) ~= "table" then
        bus = {}
        _G._AUL2_BUS = bus
    end
    local units_map = bus.units
    if raw_type(units_map) ~= "table" then
        units_map = {}
        bus.units = units_map
    end
    return units_map
end

local function bus_key(layer, scene_id)
    local sid = math_floor(safe_num(tonumber(scene_id), 0) + 0.5)
    local lyr = math_floor(safe_num(tonumber(layer), 0) + 0.5)
    return tostring(sid) .. ":" .. tostring(lyr)
end

function U.publish_units(layer, scene_id, frame, units)
    local map = ensure_bus_units()
    local key = bus_key(layer, scene_id)
    local f   = math_floor(safe_num(tonumber(frame), 0) + 0.5)
    local out = {}
    if raw_type(units) == "table" then
        local total = #units
        for i = 1, total do
            local src = units[i]
            if raw_type(src) == "table" then
                local idx = math_floor(safe_num(src.idx, i - 1) + 0.5)
                local tot = math_max(1, math_floor(safe_num(src.total, total) + 0.5))
                local cx  = safe_num(src.cx, 0.0)
                local cy  = safe_num(src.cy, 0.0)
                local w   = math_max(0.0, safe_num(src.w, 0.0))
                local h   = math_max(0.0, safe_num(src.h, 0.0))
                local hw, hh = w * 0.5, h * 0.5
                local par = src.parity
                if raw_type(par) ~= "number" or (par ~= 1 and par ~= -1) then
                    par = ((idx % 2) ~= 0) and 1 or -1
                end
                out[#out + 1] = {
                    idx      = idx,
                    total    = tot,
                    group_id = math_floor(safe_num(src.group_id, 0) + 0.5),
                    char_idx = math_floor(safe_num(src.char_idx, idx) + 0.5),
                    parity   = par,
                    cx       = cx,
                    cy       = cy,
                    w        = w,
                    h        = h,
                    min_x    = safe_num(src.min_x, cx - hw),
                    min_y    = safe_num(src.min_y, cy - hh),
                    max_x    = safe_num(src.max_x, cx + hw),
                    max_y    = safe_num(src.max_y, cy + hh),
                }
            end
        end
    end
    local rec = {
        frame    = f,
        scene_id = math_floor(safe_num(tonumber(scene_id), 0) + 0.5),
        layer    = math_floor(safe_num(tonumber(layer), 0) + 0.5),
        count    = #out,
        units    = out,
    }
    map[key] = rec
    return rec
end

function U.get_units(layer, scene_id, frame)
    local bus = _G._AUL2_BUS
    if raw_type(bus) ~= "table" or raw_type(bus.units) ~= "table" then
        return nil
    end
    local rec = bus.units[bus_key(layer, scene_id)]
    if raw_type(rec) ~= "table" or raw_type(rec.units) ~= "table" then
        return nil
    end
    if frame ~= nil then
        local f = math_floor(safe_num(tonumber(frame), 0) + 0.5)
        if rec.frame ~= f then
            return nil
        end
    end
    return rec.units, rec
end

function U.clear_units(layer, scene_id)
    local bus = _G._AUL2_BUS
    if raw_type(bus) == "table" and raw_type(bus.units) == "table" then
        bus.units[bus_key(layer, scene_id)] = nil
    end
end

-- ============================================================================
-- 3. Unified Unit Ordering & Stagger

-- order_mode:
--   0 = 昇順 (ascending)
--   1 = 降順 (descending)
--   2 = 中央から (from center)
--   3 = ランダム (deterministic random)
--   4 = 両端から (from edges)
--   5 = 交互(偶奇) (even/odd interleaved)
--   6 = 交互(両端) (alternating from ends)
-- Returns: order_u in [0, 1], alt_sign (+1 for odd idx, -1 for even idx)
function U.eval_order_t(idx, total, order_mode, seed)
    local n = math_max(1, math_floor(safe_num(total, 1) + 0.5))
    local i = math_floor(safe_num(idx, 0) + 0.5)
    if i < 0 then i = 0 elseif i >= n then i = n - 1 end
    local alt_sign = ((i % 2) ~= 0) and 1 or -1
    if n <= 1 then
        return 0.0, alt_sign
    end
    local mode = math_floor(safe_num(order_mode, 0) + 0.5)
    local denom = n - 1
    local u = 0.0
    if mode == 0 then
        u = i / denom
    elseif mode == 1 then
        u = 1.0 - (i / denom)
    elseif mode == 2 then
        local mid = denom * 0.5
        u = (mid > 0.0) and (math_abs(i - mid) / mid) or 0.0
    elseif mode == 3 then
        u = hash01(i, safe_num(seed, 101))
    elseif mode == 4 then
        local mid = denom * 0.5
        u = (mid > 0.0) and (1.0 - math_abs(i - mid) / mid) or 0.0
    elseif mode == 5 then
        local half = math_floor((n + 1) * 0.5)
        if (i % 2) == 0 then
            local k = math_floor(i * 0.5)
            u = (half > 1) and (0.5 * (k / (half - 1)) * 0.9) or 0.0
        else
            local odd_n = n - half
            local k = math_floor((i - 1) * 0.5)
            u = 0.5 + ((odd_n > 1) and (0.5 * (k / (odd_n - 1))) or 0.5)
        end
    elseif mode == 6 then
        local rank
        if i <= math_floor(denom * 0.5) then
            rank = i * 2
        else
            rank = (denom - i) * 2 + 1
        end
        u = rank / denom
    else
        u = i / denom
    end
    return saturate(u), alt_sign
end

-- Computes smooth per-unit local progress u in [0, 1]
function U.eval_stagger(raw_t, order_u, duration, stagger)
    local t    = safe_num(raw_t, 0.0)
    local ou   = saturate(safe_num(order_u, 0.0))
    local dur  = math_max(1e-4, safe_num(duration, 0.6))
    local stag = math_max(0.0, safe_num(stagger, 0.0))
    return saturate((t - ou * stag) / dur)
end

-- ============================================================================
-- 4. 51-Curve Easing Evaluator (delegates to aul2box.motion_ease + pure fallback)

local function fallback_bounce_out(t)
    if t < (1.0 / 2.75) then
        return 7.5625 * t * t
    elseif t < (2.0 / 2.75) then
        t = t - (1.5 / 2.75)
        return 7.5625 * t * t + 0.75
    elseif t < (2.5 / 2.75) then
        t = t - (2.25 / 2.75)
        return 7.5625 * t * t + 0.9375
    else
        t = t - (2.625 / 2.75)
        return 7.5625 * t * t + 0.984375
    end
end

local function fallback_back_in(t)
    local s = 1.70158
    return t * t * ((s + 1.0) * t - s)
end

local function fallback_back_out(t)
    local s = 1.70158
    local u = t - 1.0
    return u * u * ((s + 1.0) * u + s) + 1.0
end

local function fallback_elastic_in(t)
    if t <= 0.0 then return 0.0 end
    if t >= 1.0 then return 1.0 end
    return -math_pow(2.0, 10.0 * (t - 1.0)) * math_sin((t - 1.075) * TWO_PI / 0.3)
end

local function fallback_elastic_out(t)
    if t <= 0.0 then return 0.0 end
    if t >= 1.0 then return 1.0 end
    return math_pow(2.0, -10.0 * t) * math_sin((t - 0.075) * TWO_PI / 0.3) + 1.0
end

local function fallback_spring_out(t)
    if t <= 0.0 then return 0.0 end
    if t >= 1.0 then return 1.0 end
    local tail = (t < 0.85) and 1.0 or (1.0 - smoothstep01((t - 0.85) / 0.15))
    return 1.0 - math_exp(-6.0 * t) * math_cos(TWO_PI * 2.2 * t) * tail
end

local function eval_quad_family(t, sub, p)
    if sub == 0 then
        return math_pow(t, p)
    elseif sub == 1 then
        return 1.0 - math_pow(1.0 - t, p)
    elseif sub == 2 then
        if t < 0.5 then return 0.5 * math_pow(t * 2.0, p) end
        return 1.0 - 0.5 * math_pow((1.0 - t) * 2.0, p)
    else
        if t < 0.5 then return 0.5 * (1.0 - math_pow(1.0 - t * 2.0, p)) end
        return 0.5 + 0.5 * math_pow(t * 2.0 - 1.0, p)
    end
end

local function fallback_ease(id, t)
    id = math_floor(clamp(safe_num(id, 1), 0, 50) + 0.5)
    if id == 0 then return (t >= 1.0) and 1.0 or 0.0 end
    if id == 1 then return t end
    if id <= 5 then return eval_quad_family(t, id - 2, 2.0) end
    if id <= 9 then return eval_quad_family(t, id - 6, 3.0) end
    if id <= 13 then return eval_quad_family(t, id - 10, 4.0) end
    if id <= 17 then return eval_quad_family(t, id - 14, 5.0) end
    if id == 18 then return 1.0 - math_cos(t * HALF_PI) end
    if id == 19 then return math_sin(t * HALF_PI) end
    if id == 20 then return 0.5 - 0.5 * math_cos(t * PI) end
    if id == 21 then
        return (t < 0.5) and (0.5 * math_sin(t * PI)) or (1.0 - 0.5 * math_cos((t - 0.5) * PI))
    end
    if id == 22 then return (t <= 0.0) and 0.0 or math_pow(2.0, 10.0 * (t - 1.0)) end
    if id == 23 then return (t >= 1.0) and 1.0 or (1.0 - math_pow(2.0, -10.0 * t)) end
    if id == 24 then
        if t < 0.5 then return 0.5 * math_pow(2.0, 20.0 * t - 10.0) end
        return 1.0 - 0.5 * math_pow(2.0, -20.0 * t + 10.0)
    end
    if id == 25 then
        if t < 0.5 then return 0.5 * (1.0 - math_pow(2.0, -20.0 * t)) end
        return 0.5 + 0.5 * math_pow(2.0, 20.0 * (t - 1.0))
    end
    if id == 26 then return 1.0 - math_sqrt(math_max(0.0, 1.0 - t * t)) end
    if id == 27 then local u = t - 1.0; return math_sqrt(math_max(0.0, 1.0 - u * u)) end
    if id == 28 then
        if t < 0.5 then return 0.5 * (1.0 - math_sqrt(math_max(0.0, 1.0 - 4.0 * t * t))) end
        local u = 2.0 * t - 2.0
        return 0.5 * (math_sqrt(math_max(0.0, 1.0 - u * u)) + 1.0)
    end
    if id == 29 then
        if t < 0.5 then local u = 2.0 * t - 1.0; return 0.5 * math_sqrt(math_max(0.0, 1.0 - u * u)) end
        local u = 2.0 * t - 1.0
        return 0.5 + 0.5 * (1.0 - math_sqrt(math_max(0.0, 1.0 - u * u)))
    end
    if id == 30 then return fallback_elastic_in(t) end
    if id == 31 then return fallback_elastic_out(t) end
    if id == 32 then
        return (t < 0.5) and (0.5 * fallback_elastic_in(t * 2.0)) or (0.5 + 0.5 * fallback_elastic_out(t * 2.0 - 1.0))
    end
    if id == 33 then
        return (t < 0.5) and (0.5 * fallback_elastic_out(t * 2.0)) or (0.5 + 0.5 * fallback_elastic_in(t * 2.0 - 1.0))
    end
    if id == 34 then return fallback_back_in(t) end
    if id == 35 then return fallback_back_out(t) end
    if id == 36 then
        return (t < 0.5) and (0.5 * fallback_back_in(t * 2.0)) or (0.5 + 0.5 * fallback_back_out(t * 2.0 - 1.0))
    end
    if id == 37 then
        return (t < 0.5) and (0.5 * fallback_back_out(t * 2.0)) or (0.5 + 0.5 * fallback_back_in(t * 2.0 - 1.0))
    end
    if id == 38 then return 1.0 - fallback_bounce_out(1.0 - t) end
    if id == 39 then return fallback_bounce_out(t) end
    if id == 40 then
        return (t < 0.5) and (0.5 * (1.0 - fallback_bounce_out(1.0 - t * 2.0))) or (0.5 + 0.5 * fallback_bounce_out(t * 2.0 - 1.0))
    end
    if id == 41 then
        return (t < 0.5) and (0.5 * fallback_bounce_out(t * 2.0)) or (0.5 + 0.5 * (1.0 - fallback_bounce_out(2.0 - t * 2.0)))
    end
    if id == 42 then return t * t * (3.0 - 2.0 * t) end
    if id == 43 then return t * t * t * (10.0 + t * (6.0 * t - 15.0)) end
    if id == 44 then return 1.0 - fallback_spring_out(1.0 - t) end
    if id == 45 then return fallback_spring_out(t) end
    if id == 46 then
        return (t < 0.5) and (0.5 * (1.0 - fallback_spring_out(1.0 - t * 2.0))) or (0.5 + 0.5 * fallback_spring_out(t * 2.0 - 1.0))
    end
    if id == 47 then
        return (t < 0.5) and (0.5 * fallback_spring_out(t * 2.0)) or (0.5 + 0.5 * (1.0 - fallback_spring_out(2.0 - t * 2.0)))
    end
    if id == 48 then
        local e = math_exp(-8.0 * t)
        return 1.0 - e * (1.0 + 8.0 * t) * (1.0 - t)
    end
    if id == 49 then return t * t * (2.0 - t) * 0.5 + t * t * t * 0.5 end
    return 1.0 - (1.0 - t) * (1.0 - t) * (1.0 + t) * 0.5 - (1.0 - t) * (1.0 - t) * (1.0 - t) * 0.5
end

function U.eval_ease(u, ease_id, B)
    local t = safe_num(u, 0.0)
    if t <= 0.0 then return 0.0 end
    if t >= 1.0 then return 1.0 end
    local id = math_floor(clamp(safe_num(ease_id, 1), 0, 50) + 0.5)
    local lib = B
    if raw_type(lib) ~= "table" and package and raw_type(package.loaded) == "table" then
        lib = package.loaded.aul2box
    end
    if raw_type(lib) == "table" and raw_type(lib.motion_ease) == "function" then
        local res = lib.motion_ease(nil, t, 1, id)
        if is_finite(res) then return res end
    end
    return fallback_ease(id, t)
end

-- ============================================================================
-- 5. Volume-Preserving Cartoon PV / Puyopuyo Kinematics Engine

local function tail_window(t, start_t)
    local s0 = start_t or 0.85
    if t <= s0 then return 1.0 end
    if t >= 1.0 then return 0.0 end
    return 1.0 - smoothstep01((t - s0) / (1.0 - s0))
end

local function vol_squash(e)
    local ec = clamp(safe_num(e, 0.0), -0.82, 3.0)
    local sx = math_max(0.05, 1.0 + ec)
    local sy = 1.0 / sx
    return sx, sy
end

-- Evaluates cartoon squash & stretch presets (0..6).
-- Returns { sx, sy, skew_x, dx, dy, rot_deg, alpha }
function U.eval_squash_stretch(t, preset_id, opts)
    opts = raw_type(opts) == "table" and opts or {}
    local pid   = math_floor(clamp(safe_num(preset_id, 0), 0, 6) + 0.5)
    local amp   = clamp(safe_num(opts.amp, 1.0), 0.0, 3.0)
    local freq  = clamp(safe_num(opts.freq, 2.5), 0.25, 20.0)
    local damp  = clamp(safe_num(opts.damp, 4.5), 0.2, 20.0)
    local inv   = (opts.xy_invert == true) or (safe_num(opts.xy_invert, 0) ~= 0)
    local sign  = (safe_num(opts.alt_sign, 1) < 0) and -1.0 or 1.0
    local ref_w = math_max(16.0, safe_num(opts.ref_w, 200.0))
    local ref_h = math_max(16.0, safe_num(opts.ref_h, 200.0))
    local rt    = safe_num(t, 0.0)

    local sx, sy, skew_x, dx, dy, rot_deg, alpha = 1.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0

    if pid == 0 then
        -- 0: ぷよ弾み登場 (Classic Puyopuyo volume-preserving jelly pop-in)
        local u = saturate(rt)
        if u <= 0.0 then
            sx, sy, alpha = 0.01, 0.01, 0.0
        elseif u >= 1.0 then
            sx, sy, alpha = 1.0, 1.0, 1.0
        else
            local g = math_min(1.0, u / 0.22)
            local base_s = 0.01 + 0.99 * (1.0 - (1.0 - g) * (1.0 - g) * (1.0 - g))
            local w_end = tail_window(u, 0.84)
            local e = 0.42 * amp * math_exp(-damp * u) * math_sin(TWO_PI * freq * u - 0.35 * PI) * w_end
            local vsx, vsy = vol_squash(e)
            sx = base_s * vsx
            sy = base_s * vsy
            alpha = smoothstep01(u / 0.14)
        end

    elseif pid == 1 then
        -- 1: 着地つぶれバウンド (Gravity drop -> floor impact squash -> secondary hop -> settle)
        local u = saturate(rt)
        if u <= 0.0 then
            sx, sy = vol_squash(-0.22 * amp)
            dy = -ref_h * 0.95 * amp
            alpha = 0.0
        elseif u >= 1.0 then
            sx, sy, dy, alpha = 1.0, 1.0, 0.0, 1.0
        else
            alpha = smoothstep01(u / 0.10)
            local t_hit = 0.34
            if u < t_hit then
                local p = u / t_hit
                dy = -ref_h * 0.95 * amp * (1.0 - p * p)
                local e = -0.30 * amp * (0.25 + 0.75 * p)
                sx, sy = vol_squash(e)
            else
                local u2 = (u - t_hit) / (1.0 - t_hit)
                local w_end = tail_window(u2, 0.82)
                -- Damped impact squash (cos(0) = +1 -> sx > 1, sy < 1 right on touch)
                local e = 0.52 * amp * math_exp(-damp * u2) * math_cos(TWO_PI * freq * u2) * w_end
                sx, sy = vol_squash(e)
                -- Secondary parabolic hop off ground (dy <= 0)
                if u2 < 0.58 then
                    local hp = u2 / 0.58
                    local hop_arc = math_sin(PI * hp)
                    dy = -ref_h * 0.28 * amp * math_exp(-damp * 0.35 * u2) * hop_arc * w_end
                elseif u2 < 0.84 then
                    local hp = (u2 - 0.58) / 0.26
                    local hop_arc = math_sin(PI * hp)
                    dy = -ref_h * 0.08 * amp * math_exp(-damp * 0.5 * u2) * hop_arc * w_end
                else
                    dy = 0.0
                end
            end
        end

    elseif pid == 2 then
        -- 2: 横スライド慣性伸び (Fast whip-in slide with velocity stretch + braking squash + settle)
        local u = saturate(rt)
        if u <= 0.0 then
            sx, sy = vol_squash(0.35 * amp)
            dx = -sign * ref_w * 1.15 * amp
            skew_x = sign * 0.30 * amp
            alpha = 0.0
        elseif u >= 1.0 then
            sx, sy, skew_x, dx, alpha = 1.0, 1.0, 0.0, 0.0, 1.0
        else
            alpha = smoothstep01(u / 0.14)
            local w_end = tail_window(u, 0.84)
            local t_brake = 0.38
            if u < t_brake then
                local p = u / t_brake
                local ease_in = 1.0 - (1.0 - p) * (1.0 - p) * (1.0 - p)
                local vel = (1.0 - p) * (1.0 - p)
                dx = -sign * ref_w * 1.15 * amp * (1.0 - ease_in)
                local e = 0.44 * amp * (0.25 + 0.75 * vel)
                sx, sy = vol_squash(e)
                skew_x = sign * 0.38 * amp * (0.2 + 0.8 * vel)
            else
                local u2 = (u - t_brake) / (1.0 - t_brake)
                local dec = math_exp(-damp * u2) * w_end
                local osc = math_cos(TWO_PI * freq * u2)
                -- Braking overshoot on X + horizontal compression (sx < 1, sy > 1 at u2 = 0)
                dx = sign * ref_w * 0.16 * amp * dec * math_sin(TWO_PI * math_max(0.5, freq * 0.65) * u2)
                local e = -0.36 * amp * dec * osc
                sx, sy = vol_squash(e)
                skew_x = -sign * 0.34 * amp * dec * osc
            end
        end

    elseif pid == 3 then
        -- 3: ゴム過伸展 (Rubber-band elastic pop with dramatic overshoot)
        local u = saturate(rt)
        if u <= 0.0 then
            sx, sy, alpha = 0.01, 0.01, 0.0
        elseif u >= 1.0 then
            sx, sy, rot_deg, alpha = 1.0, 1.0, 0.0, 1.0
        else
            alpha = smoothstep01(u / 0.12)
            local w_end = tail_window(u, 0.85)
            local g = math_min(1.0, u / 0.18)
            local base_s = 0.01 + 0.99 * (1.0 - (1.0 - g) * (1.0 - g) * (1.0 - g))
            local dec = math_exp(-damp * 0.72 * u) * w_end
            local over = 0.55 * amp * dec * math_sin(TWO_PI * math_max(0.5, freq * 0.75) * u)
            local s_uni = math_max(0.01, base_s + over)
            local e = 0.22 * amp * dec * math_cos(TWO_PI * freq * u)
            local vsx, vsy = vol_squash(e)
            sx = s_uni * vsx
            sy = s_uni * vsy
            rot_deg = sign * 8.0 * amp * dec * math_sin(TWO_PI * math_max(0.5, freq * 0.6) * u)
        end

    elseif pid == 4 then
        -- 4: 鼓動ぷよループ (Continuous rhythmic jelly pulse loop with volume conservation & BPM)
        if amp <= 1e-6 then
            sx, sy = 1.0, 1.0
        else
            local bpm = safe_num(opts.bpm, 120.0)
            local ph
            if opts.time_sec ~= nil and bpm > 0.01 then
                local beats = safe_num(opts.time_sec, 0.0) * (bpm / 60.0)
                ph = beats - math_floor(beats)
            else
                ph = rt - math_floor(rt)
            end
            -- Smooth periodic envelope so ph=0 and ph=1 join seamlessly
            local attack = smoothstep01(ph / 0.08)
            local release = tail_window(ph, 0.86)
            local env = attack * release
            local dec = math_exp(-damp * 0.65 * ph) * env
            local e = 0.34 * amp * dec * math_sin(TWO_PI * math_max(1.0, freq * 0.75) * ph)
            local pulse = 1.0 + 0.12 * amp * math_exp(-damp * 1.1 * ph) * math_sin(PI * math_min(1.0, ph * 3.0)) * env
            local vsx, vsy = vol_squash(e)
            sx = pulse * vsx
            sy = pulse * vsy
            skew_x = sign * 0.06 * amp * dec * math_sin(TWO_PI * math_max(1.0, freq * 0.5) * ph)
        end
        alpha = 1.0

    elseif pid == 5 then
        -- 5: ゼリー揺れ傾き (Damped horizontal skew + subtle vertical squash jelly wobble)
        local u = saturate(rt)
        if u <= 0.0 or u >= 1.0 or amp <= 1e-6 then
            sx, sy, skew_x, rot_deg, alpha = 1.0, 1.0, 0.0, 0.0, 1.0
        else
            local w_end = tail_window(u, 0.84)
            local dec = math_exp(-damp * u) * w_end
            local wave = math_sin(TWO_PI * freq * u)
            skew_x = sign * 0.48 * amp * dec * wave
            local sq = 0.20 * amp * dec * (0.5 - 0.5 * math_cos(TWO_PI * freq * 2.0 * u))
            sx, sy = vol_squash(sq)
            rot_deg = sign * 5.5 * amp * dec * wave
            alpha = 1.0
        end

    else
        -- 6: 退場つぶれ飛び出し (Anticipation squash down -> high-speed stretched launch out)
        local u = saturate(rt)
        if u <= 0.0 then
            sx, sy, dy, alpha = 1.0, 1.0, 0.0, 1.0
        elseif u >= 1.0 then
            sx, sy = vol_squash(-0.48 * amp)
            dy = -ref_h * 1.40 * amp
            alpha = 0.0
        else
            local t_launch = 0.36
            if u < t_launch then
                local p = u / t_launch
                local crouch = math_sin(PI * math_min(1.0, p * 0.85))
                local e = 0.48 * amp * crouch
                sx, sy = vol_squash(e)
                dy = ref_h * 0.08 * amp * crouch
                alpha = 1.0
            else
                local u2 = (u - t_launch) / (1.0 - t_launch)
                local launch = u2 * u2
                local e = -0.52 * amp * smoothstep01(u2 / 0.28)
                sx, sy = vol_squash(e)
                dy = -ref_h * 1.40 * amp * (launch * (0.4 + 0.6 * u2))
                alpha = 1.0 - smoothstep01((u - 0.62) / 0.38)
            end
        end
    end

    if inv then
        sx, sy = sy, sx
        skew_x = -skew_x
        rot_deg = -rot_deg
    end

    sx = math_max(0.01, safe_num(sx, 1.0))
    sy = math_max(0.01, safe_num(sy, 1.0))
    skew_x = clamp(safe_num(skew_x, 0.0), -4.0, 4.0)
    dx = safe_num(dx, 0.0)
    dy = safe_num(dy, 0.0)
    rot_deg = safe_num(rot_deg, 0.0)
    alpha = saturate(safe_num(alpha, 1.0))

    return {
        sx      = sx,
        sy      = sy,
        skew_x  = skew_x,
        dx      = dx,
        dy      = dy,
        rot_deg = rot_deg,
        alpha   = alpha,
    }
end

-- ============================================================================
-- 6. Text Unit Clustering Helper (for @Aul2Box_Text.anm2 individual objects)

-- gran_mode:
--   0 = 文字 (per character)
--   1 = 単語 (word clusters detected by horizontal gaps or line jumps)
--   2 = 行   (line clusters detected by Y-line jumps)
--   3 = 偶奇グループ (2 groups: even vs odd)
-- Returns: (unit_idx, unit_total, alt_sign)
function U.cluster_text_units(obj, gran_mode)
    local gm  = math_floor(clamp(safe_num(gran_mode, 0), 0, 3) + 0.5)
    local idx = math_max(0, math_floor(safe_num(obj and obj.index, 0) + 0.5))
    local num = math_max(1, math_floor(safe_num(obj and obj.num, 1) + 0.5))
    if idx >= num then idx = num - 1 end

    if num <= 1 or gm == 0 then
        local alt = ((idx % 2) ~= 0) and 1 or -1
        return idx, num, alt
    end

    if gm == 3 then
        local u_idx = idx % 2
        local u_tot = 2
        local alt = (u_idx ~= 0) and 1 or -1
        return u_idx, u_tot, alt
    end

    -- Stateful pass tracker over AviUtl2's sequential obj.index = 0 .. num-1 calls
    local bus = _G._AUL2_BUS
    if raw_type(bus) ~= "table" then
        bus = {}
        _G._AUL2_BUS = bus
    end
    local tc = bus.text_cluster
    if raw_type(tc) ~= "table" then
        tc = {}
        bus.text_cluster = tc
    end

    local eff_id = (obj and obj.effect_id) or 0
    local is_ref = (obj and raw_type(obj.getinfo) == "function" and obj.getinfo("reference_frame") == true) and 1 or 0
    local rid = (obj and raw_type(obj.getinfo) == "function" and obj.getinfo("rendering_id")) or 0
    local key = bus_key(obj and obj.layer or 0, obj and obj.scene_id or 0) .. ":" .. tostring(eff_id) .. ":" .. tostring(is_ref)
    local fr  = math_floor(safe_num(obj and obj.frame, 0) + 0.5)
    local ox  = safe_num(obj and obj.ox, 0.0)
    local oy  = safe_num(obj and obj.oy, 0.0)
    local w   = math_max(0.0, safe_num(obj and obj.w, 0.0))
    local h   = math_max(0.0, safe_num(obj and obj.h, 0.0))

    local st = tc[key]
    if raw_type(st) ~= "table" then
        st = {
            frame = -1, num = 0, last_idx = -1, pass_id = -1,
            word_id = 0, line_id = 0,
            word_total = 0, line_total = 0,
            prev_x = ox, prev_y = oy, prev_w = w, prev_h = h,
        }
        tc[key] = st
    end

    if idx == 0 or st.frame ~= fr or st.num ~= num or idx <= st.last_idx or st.pass_id ~= rid then
        st.word_total = 0
        st.line_total = 0
        st.frame      = fr
        st.num        = num
        st.pass_id    = rid
        st.last_idx   = idx
        st.word_id    = 0
        st.line_id    = 0
        st.prev_x     = ox
        st.prev_y     = oy
        st.prev_w     = w
        st.prev_h     = h
    else
        local ref_h = math_max(h, st.prev_h, 8.0)
        local ref_w = math_max(math_min(w, st.prev_w), 4.0)
        local dy    = math_abs(oy - st.prev_y)
        local line_jump = (dy > ref_h * 0.55) or (ox < st.prev_x - math_max(w, st.prev_w, 8.0) * 1.5 and dy > 2.0)

        if line_jump then
            st.line_id = st.line_id + 1
            st.word_id = st.word_id + 1
        else
            -- Gap between right edge of previous char and left edge of current char
            local gap = (ox - w * 0.5) - (st.prev_x + st.prev_w * 0.5)
            local back_jump = (ox < st.prev_x - math_max(st.prev_w * 0.25, 2.0))
            if (w <= 0.5 and st.prev_w > 0.5) or gap > math_max(4.0, ref_w * 0.45) or back_jump then
                st.word_id = st.word_id + 1
            end
        end

        st.last_idx = idx
        st.prev_x   = ox
        st.prev_y   = oy
        st.prev_w   = w
        st.prev_h   = h
    end

    if idx == num - 1 then
        st.word_total = st.word_id + 1
        st.line_total = st.line_id + 1
    end

    local u_idx, u_tot
    if gm == 1 then
        u_idx = st.word_id
        u_tot = (st.word_total >= u_idx + 1) and st.word_total or math_max(u_idx + 1, math_floor((num + 2) / 3))
    else
        u_idx = st.line_id
        u_tot = (st.line_total >= u_idx + 1) and st.line_total or math_max(u_idx + 1, 1)
    end
    local alt = ((u_idx % 2) ~= 0) and 1 or -1
    return u_idx, u_tot, alt
end

-- ============================================================================
-- 7. Raster Text Segmentation Engine (FFI-Accelerated + Pure-Lua Fallback)
-- Modes: "char", "word", "line", "radical", "stroke"

local math_ceil  = math.ceil
local table_sort = table.sort
local table_remove = table.remove
local pcall      = pcall
local require    = require
local setmetatable = setmetatable

local _HAS_FFI, _FFI = pcall(require, "ffi")
if not _HAS_FFI then _FFI = nil end

local SEG_ALPHA_TH   = 24
local SEG_MAX_PIXELS = 4096 * 4096
local SEG_CACHE_MAX  = 16
local SEG_MODES = {
    char    = "char",
    word    = "word",
    line    = "line",
    radical = "radical",
    stroke  = "stroke",
}

local function ensure_seg_cache()
    local bus = _G._AUL2_BUS
    if raw_type(bus) ~= "table" then
        bus = {}
        _G._AUL2_BUS = bus
    end
    local sc = bus.unit_seg_cache
    if raw_type(sc) ~= "table" then
        sc = { order = {}, map = {}, max_entries = SEG_CACHE_MAX, hits = 0 }
        bus.unit_seg_cache = sc
    end
    return sc
end

local function lru_get(sc, key)
    local entry = sc.map[key]
    if not entry then return nil end
    local ord = sc.order
    local n = #ord
    if ord[n] ~= key then
        for i = 1, n do
            if ord[i] == key then
                table_remove(ord, i)
                break
            end
        end
        ord[#ord + 1] = key
    end
    sc.hits = (sc.hits or 0) + 1
    return entry
end

local function lru_put(sc, key, entry)
    local ord = sc.order
    if sc.map[key] == nil then
        local cap = sc.max_entries or SEG_CACHE_MAX
        while #ord >= cap do
            local old_k = table_remove(ord, 1)
            if old_k ~= nil then
                sc.map[old_k] = nil
            end
        end
        ord[#ord + 1] = key
    end
    sc.map[key] = entry
end

-- Detects horizontal row bands separated by >= 2 empty rows.
local function detect_line_bands(mask, w, h)
    local lines = {}
    local in_band = false
    local y_start = 0
    local last_non_empty = -1
    local empty_run = 0
    for y = 0, h - 1 do
        local row_off = y * w
        local any_fg = false
        for x = 0, w - 1 do
            if mask[row_off + x] ~= 0 then
                any_fg = true
                break
            end
        end
        if any_fg then
            if not in_band then
                in_band = true
                y_start = y
            end
            last_non_empty = y
            empty_run = 0
        else
            if in_band then
                empty_run = empty_run + 1
                if empty_run >= 2 then
                    lines[#lines + 1] = { y0 = y_start, y1 = last_non_empty }
                    in_band = false
                    empty_run = 0
                end
            end
        end
    end
    if in_band then
        lines[#lines + 1] = { y0 = y_start, y1 = last_non_empty }
    end
    return lines
end

-- 2-pass Union-Find CCL over rows [y0..y1], conn = 4 or 8.
-- Returns raw_labels (0-based array of length w*h, only valid in [y0..y1]), comps list.
local function run_ccl_band(mask, w, h, y0, y1, conn, use_ffi)
    local band_h = y1 - y0 + 1
    local total = w * band_h
    local raw = use_ffi and _FFI.new("int32_t[?]", total) or {}
    if not use_ffi then
        for i = 0, total - 1 do raw[i] = 0 end
    end
    local parent = {}
    local next_id = 0

    local function find_root(a)
        local r = a
        while parent[r] ~= r do
            parent[r] = parent[parent[r]]
            r = parent[r]
        end
        return r
    end

    local function union_roots(a, b)
        local ra = find_root(a)
        local rb = find_root(b)
        if ra == rb then return ra end
        if ra < rb then
            parent[rb] = ra
            return ra
        else
            parent[ra] = rb
            return rb
        end
    end

    local is8 = (conn == 8)
    for ly = 0, band_h - 1 do
        local y = y0 + ly
        local m_row = y * w
        local r_row = ly * w
        local r_up = (ly - 1) * w
        for x = 0, w - 1 do
            if mask[m_row + x] ~= 0 then
                local best = 0
                if x > 0 then
                    local lv = raw[r_row + x - 1]
                    if lv > 0 then best = lv end
                end
                if ly > 0 then
                    local uv = raw[r_up + x]
                    if uv > 0 then
                        best = (best == 0) and uv or union_roots(best, uv)
                    end
                    if is8 then
                        if x > 0 then
                            local ul = raw[r_up + x - 1]
                            if ul > 0 then
                                best = (best == 0) and ul or union_roots(best, ul)
                            end
                        end
                        if x + 1 < w then
                            local ur = raw[r_up + x + 1]
                            if ur > 0 then
                                best = (best == 0) and ur or union_roots(best, ur)
                            end
                        end
                    end
                end
                if best == 0 then
                    next_id = next_id + 1
                    parent[next_id] = next_id
                    raw[r_row + x] = next_id
                else
                    raw[r_row + x] = best
                end
            end
        end
    end

    if next_id == 0 then
        return raw, {}
    end

    -- Flatten roots to compact sequential 1..K IDs (separate map so parent[] stays intact for find_root)
    local flat_map = {}
    local root_map = {}
    local comps = {}
    local comp_cnt = 0
    for i = 1, next_id do
        local r = find_root(i)
        local cid = root_map[r]
        if not cid then
            comp_cnt = comp_cnt + 1
            cid = comp_cnt
            root_map[r] = cid
            comps[cid] = {
                cid   = cid,
                min_x = w, min_y = h,
                max_x = -1, max_y = -1,
                area  = 0,
            }
        end
        flat_map[i] = cid
    end

    for ly = 0, band_h - 1 do
        local y = y0 + ly
        local r_row = ly * w
        for x = 0, w - 1 do
            local v = raw[r_row + x]
            if v > 0 then
                local cid = flat_map[v]
                raw[r_row + x] = cid
                local c = comps[cid]
                c.area = c.area + 1
                if x < c.min_x then c.min_x = x end
                if x > c.max_x then c.max_x = x end
                if y < c.min_y then c.min_y = y end
                if y > c.max_y then c.max_y = y end
            end
        end
    end

    for i = 1, comp_cnt do
        local c = comps[i]
        c.w  = c.max_x - c.min_x + 1
        c.h  = c.max_y - c.min_y + 1
        c.cx = c.min_x + c.w * 0.5
        c.cy = c.min_y + c.h * 0.5
    end
    return raw, comps
end

-- Cap unit count by iteratively merging the smallest unit with its nearest neighbor.
-- Returns updated list of groups (each with .members, .area, .min_x..max_y, .cx, .cy).
local function cap_groups_by_merge(groups, max_n)
    while #groups > max_n do
        local min_i = 1
        local min_a = groups[1].area
        for i = 2, #groups do
            if groups[i].area < min_a then
                min_a = groups[i].area
                min_i = i
            end
        end
        local src = groups[min_i]
        local best_j = (min_i == 1) and 2 or 1
        local best_d2 = math_huge
        local sx, sy = src.cx, src.cy
        local sp = src.parent_id
        for j = 1, #groups do
            if j ~= min_i then
                local g = groups[j]
                local dx = g.cx - sx
                local dy = g.cy - sy
                local d2 = dx * dx + dy * dy
                if sp ~= nil and g.parent_id == sp then
                    d2 = d2 * 0.25
                end
                if d2 < best_d2 then
                    best_d2 = d2
                    best_j = j
                end
            end
        end
        local dst = groups[best_j]
        if src.min_x < dst.min_x then dst.min_x = src.min_x end
        if src.min_y < dst.min_y then dst.min_y = src.min_y end
        if src.max_x > dst.max_x then dst.max_x = src.max_x end
        if src.max_y > dst.max_y then dst.max_y = src.max_y end
        dst.area = dst.area + src.area
        dst.w  = dst.max_x - dst.min_x + 1
        dst.h  = dst.max_y - dst.min_y + 1
        dst.cx = dst.min_x + dst.w * 0.5
        dst.cy = dst.min_y + dst.h * 0.5
        local dm = dst.members
        local sm = src.members
        for k = 1, #sm do
            dm[#dm + 1] = sm[k]
        end
        table_remove(groups, min_i)
    end
    return groups
end

local function assign_line_idx(cy, lines)
    if #lines <= 1 then return 1 end
    local best_l = 1
    local best_d = math_huge
    for i = 1, #lines do
        local ln = lines[i]
        if cy >= ln.y0 and cy <= ln.y1 then
            return i
        end
        local mid = (ln.y0 + ln.y1) * 0.5
        local d = math_abs(cy - mid)
        if d < best_d then
            best_d = d
            best_l = i
        end
    end
    return best_l
end

-- 1-pass in-place staircase/elbow cleanup preserving 8-connectivity (A == 1).
local function clean_skeleton_elbows(sk, cw, ch, pw)
    for ly = 1, ch do
        local row = ly * pw
        for lx = 1, cw do
            local p = row + lx
            if sk[p] ~= 0 then
                local p2 = sk[p - pw]
                local p3 = sk[p - pw + 1]
                local p4 = sk[p + 1]
                local p5 = sk[p + pw + 1]
                local p6 = sk[p + pw]
                local p7 = sk[p + pw - 1]
                local p8 = sk[p - 1]
                local p9 = sk[p - pw - 1]
                local A = (1 - p2) * p3 + (1 - p3) * p4 + (1 - p4) * p5 + (1 - p5) * p6
                        + (1 - p6) * p7 + (1 - p7) * p8 + (1 - p8) * p9 + (1 - p9) * p2
                if A == 1 then
                    if (p2 == 1 and p4 == 1 and p7 == 0)
                        or (p4 == 1 and p6 == 1 and p9 == 0)
                        or (p6 == 1 and p8 == 1 and p3 == 0)
                        or (p8 == 1 and p2 == 1 and p5 == 0) then
                        sk[p] = 0
                    end
                end
            end
        end
    end
end

-- Fast iterative Zhang-Suen thinning on a 1px zero-padded (cw+2)x(ch+2) grid,
-- followed by 1px elbow cleanup and short terminal spur pruning.
local function zhang_suen_thin(bm, cw, ch, est_sw, use_ffi)
    local pw = cw + 2
    local ph = ch + 2
    local n_pad = pw * ph
    local sk = use_ffi and _FFI.new("uint8_t[?]", n_pad) or {}
    local del_buf = use_ffi and _FFI.new("int32_t[?]", n_pad) or {}
    if not use_ffi then
        for i = 0, n_pad - 1 do sk[i] = 0 end
    end
    for ly = 0, ch - 1 do
        local s_row = ly * cw
        local d_row = (ly + 1) * pw + 1
        for lx = 0, cw - 1 do
            if bm[s_row + lx] ~= 0 then
                sk[d_row + lx] = 1
            end
        end
    end

    local max_iter = math_max(12, math_min(40, math_ceil(est_sw * 1.5) + 4))
    for _ = 1, max_iter do
        local dn1 = 0
        for ly = 1, ch do
            local row = ly * pw
            for lx = 1, cw do
                local p = row + lx
                if sk[p] ~= 0 then
                    local p2 = sk[p - pw]
                    local p3 = sk[p - pw + 1]
                    local p4 = sk[p + 1]
                    local p5 = sk[p + pw + 1]
                    local p6 = sk[p + pw]
                    local p7 = sk[p + pw - 1]
                    local p8 = sk[p - 1]
                    local p9 = sk[p - pw - 1]
                    local B = p2 + p3 + p4 + p5 + p6 + p7 + p8 + p9
                    if B >= 2 and B <= 6 and (p2 * p4 * p6 == 0) and (p4 * p6 * p8 == 0) then
                        local A = (1 - p2) * p3 + (1 - p3) * p4 + (1 - p4) * p5 + (1 - p5) * p6
                                + (1 - p6) * p7 + (1 - p7) * p8 + (1 - p8) * p9 + (1 - p9) * p2
                        if A == 1 then
                            del_buf[dn1] = p
                            dn1 = dn1 + 1
                        end
                    end
                end
            end
        end
        for i = 0, dn1 - 1 do sk[del_buf[i]] = 0 end

        local dn2 = 0
        for ly = 1, ch do
            local row = ly * pw
            for lx = 1, cw do
                local p = row + lx
                if sk[p] ~= 0 then
                    local p2 = sk[p - pw]
                    local p3 = sk[p - pw + 1]
                    local p4 = sk[p + 1]
                    local p5 = sk[p + pw + 1]
                    local p6 = sk[p + pw]
                    local p7 = sk[p + pw - 1]
                    local p8 = sk[p - 1]
                    local p9 = sk[p - pw - 1]
                    local B = p2 + p3 + p4 + p5 + p6 + p7 + p8 + p9
                    if B >= 2 and B <= 6 and (p2 * p4 * p8 == 0) and (p2 * p6 * p8 == 0) then
                        local A = (1 - p2) * p3 + (1 - p3) * p4 + (1 - p4) * p5 + (1 - p5) * p6
                                + (1 - p6) * p7 + (1 - p7) * p8 + (1 - p8) * p9 + (1 - p9) * p2
                        if A == 1 then
                            del_buf[dn2] = p
                            dn2 = dn2 + 1
                        end
                    end
                end
            end
        end
        for i = 0, dn2 - 1 do sk[del_buf[i]] = 0 end
        if dn1 == 0 and dn2 == 0 then break end
    end

    clean_skeleton_elbows(sk, cw, ch, pw)

    -- Prune short fishtail noise spurs (<= spur_max) attached to true T/Y/X junctions (Rutovitz A >= 3)
    local spur_max = math_max(2, math_min(6, math_floor(est_sw * 0.75 + 0.5)))
    local nb_off = { -pw, -pw + 1, 1, pw + 1, pw, pw - 1, -1, -pw - 1 }
    local function sk_topo(p)
        local p2 = sk[p - pw]
        local p3 = sk[p - pw + 1]
        local p4 = sk[p + 1]
        local p5 = sk[p + pw + 1]
        local p6 = sk[p + pw]
        local p7 = sk[p + pw - 1]
        local p8 = sk[p - 1]
        local p9 = sk[p - pw - 1]
        local B = p2 + p3 + p4 + p5 + p6 + p7 + p8 + p9
        local A = (1 - p2) * p3 + (1 - p3) * p4 + (1 - p4) * p5 + (1 - p5) * p6
                + (1 - p6) * p7 + (1 - p7) * p8 + (1 - p8) * p9 + (1 - p9) * p2
        return B, A
    end
    for _ = 1, 2 do
        local pruned_any = false
        for ly = 1, ch do
            local row = ly * pw
            for lx = 1, cw do
                local p0 = row + lx
                if sk[p0] ~= 0 then
                    local b0, a0 = sk_topo(p0)
                    if a0 == 1 and b0 <= 2 then
                        local chain = { p0 }
                        local prev = -1
                        local cur = p0
                        local hit_junc = false
                        for _ = 1, spur_max do
                            local nxt = -1
                            for k = 1, 8 do
                                local nb = cur + nb_off[k]
                                if nb ~= prev and sk[nb] ~= 0 then
                                    nxt = nb
                                    break
                                end
                            end
                            if nxt < 0 then break end
                            local bn, an = sk_topo(nxt)
                            if an >= 3 or (bn >= 4 and an >= 2) then
                                hit_junc = true
                                break
                            elseif an == 1 and bn <= 2 then
                                break
                            end
                            chain[#chain + 1] = nxt
                            prev = cur
                            cur = nxt
                        end
                        if hit_junc and #chain <= spur_max then
                            for ci = 1, #chain do
                                sk[chain[ci]] = 0
                            end
                            pruned_any = true
                        end
                    end
                end
            end
        end
        if not pruned_any then break end
        clean_skeleton_elbows(sk, cw, ch, pw)
    end

    return sk, pw, ph
end

-- Decomposes a 1px skeleton (with junc[] marked) into ordered non-branching open arcs,
-- using junction-blocked 8-connectivity and sharp-corner splitting for closed loops / L-bends.
local function extract_skeleton_arcs(sk, junc, cw, ch, pw, est_sw, use_ffi)
    local n_pad = pw * (ch + 2)
    local visited = use_ffi and _FFI.new("uint8_t[?]", n_pad) or {}
    if not use_ffi then
        for i = 0, n_pad - 1 do visited[i] = 0 end
    end
    local q = use_ffi and _FFI.new("int32_t[?]", n_pad) or {}

    local function can_step_diag(p, dx, dy)
        return (junc[p + dx] == 0) and (junc[p + dy * pw] == 0)
    end

    local function collect_neighbors(p, out_nbs)
        local cnt = 0
        -- 4 cardinal neighbors
        local n1 = p - pw
        if sk[n1] ~= 0 and junc[n1] == 0 then cnt = cnt + 1; out_nbs[cnt] = n1 end
        local n2 = p + 1
        if sk[n2] ~= 0 and junc[n2] == 0 then cnt = cnt + 1; out_nbs[cnt] = n2 end
        local n3 = p + pw
        if sk[n3] ~= 0 and junc[n3] == 0 then cnt = cnt + 1; out_nbs[cnt] = n3 end
        local n4 = p - 1
        if sk[n4] ~= 0 and junc[n4] == 0 then cnt = cnt + 1; out_nbs[cnt] = n4 end
        -- 4 diagonal neighbors (blocked across any junction pixel!)
        local d1 = p - pw + 1
        if sk[d1] ~= 0 and junc[d1] == 0 and can_step_diag(p, 1, -1) then cnt = cnt + 1; out_nbs[cnt] = d1 end
        local d2 = p + pw + 1
        if sk[d2] ~= 0 and junc[d2] == 0 and can_step_diag(p, 1, 1) then cnt = cnt + 1; out_nbs[cnt] = d2 end
        local d3 = p + pw - 1
        if sk[d3] ~= 0 and junc[d3] == 0 and can_step_diag(p, -1, 1) then cnt = cnt + 1; out_nbs[cnt] = d3 end
        local d4 = p - pw - 1
        if sk[d4] ~= 0 and junc[d4] == 0 and can_step_diag(p, -1, -1) then cnt = cnt + 1; out_nbs[cnt] = d4 end
        return cnt
    end

    local arcs = {}
    local tmp_nbs = {}
    local min_corner_len = math_max(14, math_floor(est_sw * 3.4))
    local min_arm_len = math_max(6, math_floor(est_sw * 1.4))
    local chord_k = math_max(3, math_min(6, math_floor(est_sw * 0.9 + 0.5)))

    local function push_arc(pts_list)
        local n = #pts_list
        if n < 1 then return end
        arcs[#arcs + 1] = { pts = pts_list, len = n }
    end

    for ly = 1, ch do
        local row = ly * pw
        for lx = 1, cw do
            local p0 = row + lx
            if sk[p0] ~= 0 and junc[p0] == 0 and visited[p0] == 0 then
                -- BFS to gather this connected non-junction skeleton component
                local comp_pts = {}
                local qh, qt = 0, 0
                visited[p0] = 1
                q[qt] = p0; qt = qt + 1
                local ep_start = -1
                while qh < qt do
                    local cur = q[qh]; qh = qh + 1
                    comp_pts[#comp_pts + 1] = cur
                    local nc = collect_neighbors(cur, tmp_nbs)
                    if nc <= 1 and ep_start < 0 then ep_start = cur end
                    for k = 1, nc do
                        local nb = tmp_nbs[k]
                        if visited[nb] == 0 then
                            visited[nb] = 1
                            q[qt] = nb; qt = qt + 1
                        end
                    end
                end

                local is_closed = (ep_start < 0 and #comp_pts >= 4)
                local start_p = (ep_start >= 0) and ep_start or comp_pts[1]

                -- Order pixels along the 1px chain via greedy walk
                local ordered = {}
                local in_ord = {}
                local cur = start_p
                while cur >= 0 do
                    ordered[#ordered + 1] = cur
                    in_ord[cur] = true
                    local nc = collect_neighbors(cur, tmp_nbs)
                    local nxt = -1
                    for k = 1, nc do
                        local nb = tmp_nbs[k]
                        if not in_ord[nb] then
                            nxt = nb
                            break
                        end
                    end
                    cur = nxt
                end
                -- Append any stray pixel missed in an odd loop corner
                if #ordered < #comp_pts then
                    for ci = 1, #comp_pts do
                        local cp = comp_pts[ci]
                        if not in_ord[cp] then
                            ordered[#ordered + 1] = cp
                        end
                    end
                end

                local L = #ordered
                if L < min_corner_len then
                    push_arc(ordered)
                else
                    -- Detect sharp corners (bend >= 73 deg, cos_t <= 0.28) along ordered chain
                    local k_step = math_min(chord_k, math_max(2, math_floor(L * 0.22)))
                    local cos_arr = {}
                    local ox = {}
                    local oy = {}
                    for i = 1, L do
                        local p = ordered[i]
                        local py = math_floor(p / pw)
                        ox[i] = p - py * pw
                        oy[i] = py
                        cos_arr[i] = 1.0
                    end
                    local i_lo = is_closed and 1 or (k_step + 1)
                    local i_hi = is_closed and L or (L - k_step)
                    for i = i_lo, i_hi do
                        local ip = i - k_step
                        local inx = i + k_step
                        if is_closed then
                            if ip < 1 then ip = ip + L end
                            if inx > L then inx = inx - L end
                        end
                        local dx1 = ox[i] - ox[ip]
                        local dy1 = oy[i] - oy[ip]
                        local dx2 = ox[inx] - ox[i]
                        local dy2 = oy[inx] - oy[i]
                        local m2 = (dx1 * dx1 + dy1 * dy1) * (dx2 * dx2 + dy2 * dy2)
                        if m2 > 1e-6 then
                            cos_arr[i] = (dx1 * dx2 + dy1 * dy2) / math_sqrt(m2)
                        end
                    end

                    local cuts = {}
                    local min_sp = math_max(5, k_step + 2)
                    local cos_th = is_closed and 0.50 or 0.24
                    for i = i_lo, i_hi do
                        local cv = cos_arr[i]
                        if cv <= cos_th then
                            local is_min = true
                            for d = -k_step, k_step do
                                if d ~= 0 then
                                    local j = i + d
                                    if is_closed then
                                        if j < 1 then j = j + L elseif j > L then j = j - L end
                                    end
                                    if j >= 1 and j <= L then
                                        if cos_arr[j] < cv or (cos_arr[j] == cv and j < i) then
                                            is_min = false
                                            break
                                        end
                                    end
                                end
                            end
                            if is_min then
                                if #cuts == 0 or (i - cuts[#cuts]) >= min_sp then
                                    if is_closed or (i >= min_arm_len and (L - i) >= min_arm_len) then
                                        cuts[#cuts + 1] = i
                                    end
                                end
                            end
                        end
                    end

                    if is_closed and #cuts >= 2 then
                        -- Check wrap spacing between last and first cut
                        if (L - cuts[#cuts] + cuts[1]) < min_sp then
                            table_remove(cuts, #cuts)
                        end
                        if #cuts >= 2 then
                            for ci = 1, #cuts do
                                local c0 = cuts[ci]
                                local c1 = (ci < #cuts) and cuts[ci + 1] or cuts[1]
                                local sub = {}
                                local idx = c0
                                while true do
                                    idx = idx + 1
                                    if idx > L then idx = 1 end
                                    if idx == c1 then break end
                                    sub[#sub + 1] = ordered[idx]
                                    if #sub >= L then break end
                                end
                                if #sub >= 1 then push_arc(sub) end
                            end
                        else
                            push_arc(ordered)
                        end
                    elseif (not is_closed) and #cuts >= 1 then
                        local prev_i = 1
                        for ci = 1, #cuts do
                            local c_i = cuts[ci]
                            local sub = {}
                            for k = prev_i, c_i - 1 do sub[#sub + 1] = ordered[k] end
                            if #sub >= 1 then push_arc(sub) end
                            prev_i = c_i + 1
                        end
                        local tail = {}
                        for k = prev_i, L do tail[#tail + 1] = ordered[k] end
                        if #tail >= 1 then push_arc(tail) end
                    else
                        push_arc(ordered)
                    end
                end
            end
        end
    end

    return arcs
end

-- Sub-splits a single connected component into crisp calligraphic stroke units via:
-- 1) 2-pass 3-4 Chamfer Distance Transform (stroke thickness estimate)
-- 2) Fast Zhang-Suen Thinning -> exact 1px 8-connected medial-axis skeleton + spur pruning
-- 3) Topological junction (deg >= 3) + sharp-corner (closed loops / L-bends) decomposition
-- 4) Collinear opposite-branch merging across junctions (十->2, 木->4, 本->5, 体->7)
-- 5) Multi-source geodesic BFS Voronoi propagation back onto 100% of component foreground
-- 6) Minuscule pixel-island post-merge (zero dust fragments on thin 2px AND thick 24px fonts).
local function split_component_strokes(raw_ccl, w, comp, stroke_map, out_groups, next_uid, use_ffi)
    local x0, y0, x1, y1 = comp.min_x, comp.min_y, comp.max_x, comp.max_y
    local cw, ch = x1 - x0 + 1, y1 - y0 + 1
    local c_id = comp.cid
    local area = comp.area
    local fill = area / math_max(1, cw * ch)

    local function emit_single()
        local uid = next_uid
        next_uid = next_uid + 1
        for ly = 0, ch - 1 do
            local g_row = (y0 + ly) * w + x0
            for lx = 0, cw - 1 do
                if raw_ccl[g_row + lx] == c_id then
                    stroke_map[g_row + lx] = uid
                end
            end
        end
        out_groups[#out_groups + 1] = {
            min_x = x0, min_y = y0, max_x = x1, max_y = y1,
            w = cw, h = ch, cx = comp.cx, cy = comp.cy,
            area = area, parent_id = c_id, members = { uid },
        }
        return next_uid
    end

    -- Keep tiny dots or solid filled shapes as a single unit
    if area <= 28 or math_max(cw, ch) <= 8 or (fill > 0.85 and math_min(cw, ch) > 0.55 * math_max(cw, ch) and area <= 450) then
        return emit_single()
    end

    local n_loc = cw * ch
    local bm = use_ffi and _FFI.new("uint8_t[?]", n_loc) or {}
    local dt = use_ffi and _FFI.new("int16_t[?]", n_loc) or {}
    local INF_DT = 30000
    for ly = 0, ch - 1 do
        local g_row = (y0 + ly) * w + x0
        local l_row = ly * cw
        for lx = 0, cw - 1 do
            if raw_ccl[g_row + lx] == c_id then
                bm[l_row + lx] = 1
                dt[l_row + lx] = INF_DT
            else
                bm[l_row + lx] = 0
                dt[l_row + lx] = 0
            end
        end
    end

    -- 2-pass 3-4 Chamfer Distance Transform (estimate typical stroke width est_sw)
    for ly = 0, ch - 1 do
        local l_row = ly * cw
        local u_row = (ly - 1) * cw
        for lx = 0, cw - 1 do
            local p = l_row + lx
            if bm[p] ~= 0 then
                local d = dt[p]
                local up = (ly > 0) and dt[u_row + lx] or 0
                local lf = (lx > 0) and dt[p - 1] or 0
                local ul = (ly > 0 and lx > 0) and dt[u_row + lx - 1] or 0
                local ur = (ly > 0 and lx + 1 < cw) and dt[u_row + lx + 1] or 0
                if up + 3 < d then d = up + 3 end
                if lf + 3 < d then d = lf + 3 end
                if ul + 4 < d then d = ul + 4 end
                if ur + 4 < d then d = ur + 4 end
                dt[p] = d
            end
        end
    end
    for ly = ch - 1, 0, -1 do
        local l_row = ly * cw
        local b_row = (ly + 1) * cw
        for lx = cw - 1, 0, -1 do
            local p = l_row + lx
            if bm[p] ~= 0 then
                local d = dt[p]
                local dn = (ly + 1 < ch) and dt[b_row + lx] or 0
                local rt = (lx + 1 < cw) and dt[p + 1] or 0
                local dl = (ly + 1 < ch and lx > 0) and dt[b_row + lx - 1] or 0
                local dr = (ly + 1 < ch and lx + 1 < cw) and dt[b_row + lx + 1] or 0
                if dn + 3 < d then d = dn + 3 end
                if rt + 3 < d then d = rt + 3 end
                if dl + 4 < d then d = dl + 4 end
                if dr + 4 < d then d = dr + 4 end
                dt[p] = d
            end
        end
    end

    local hist = {}
    local max_dt = 0
    local ridge_cnt = 0
    for ly = 0, ch - 1 do
        local l_row = ly * cw
        for lx = 0, cw - 1 do
            local p = l_row + lx
            local d = dt[p]
            if d > 0 then
                local up = (ly > 0) and dt[p - cw] or 0
                local dn = (ly + 1 < ch) and dt[p + cw] or 0
                local lf = (lx > 0) and dt[p - 1] or 0
                local rt = (lx + 1 < cw) and dt[p + 1] or 0
                if d >= up and d >= dn and d >= lf and d >= rt then
                    hist[d] = (hist[d] or 0) + 1
                    ridge_cnt = ridge_cnt + 1
                    if d > max_dt then max_dt = d end
                end
            end
        end
    end
    local r_med_dt = 3
    if ridge_cnt > 0 then
        local target = math_max(1, math_floor(ridge_cnt * 0.55 + 0.5))
        local acc = 0
        for d = 1, max_dt do
            local c_v = hist[d]
            if c_v then
                acc = acc + c_v
                if acc >= target then
                    r_med_dt = d
                    break
                end
            end
        end
    end
    local r_med = clamp(r_med_dt / 3.0, 1.0, math_max(cw, ch) * 0.25)
    local est_sw = 2.0 * r_med

    -- Keep small single-stroke dots/commas (e.g. 灬, 氵, ，) intact without over-splitting
    if area <= math_max(80, math_floor(est_sw * est_sw * 4.5))
        and math_max(cw, ch) <= math_max(20, math_floor(est_sw * 5.2)) then
        return emit_single()
    end

    -- Zhang-Suen thinning -> 1px medial-axis skeleton
    local sk, pw, ph = zhang_suen_thin(bm, cw, ch, est_sw, use_ffi)
    local n_pad = pw * ph

    -- Mark all true T/Y/X junction pixels via Rutovitz crossing number (A >= 3, or B >= 4 & A >= 2)
    -- so diagonal staircase pixels on curves (B == 3, A == 2) are NEVER falsely flagged as junctions.
    local junc = use_ffi and _FFI.new("uint8_t[?]", n_pad) or {}
    if not use_ffi then
        for i = 0, n_pad - 1 do junc[i] = 0 end
    end
    for ly = 1, ch do
        local row = ly * pw
        for lx = 1, cw do
            local p = row + lx
            if sk[p] ~= 0 then
                local p2 = sk[p - pw]
                local p3 = sk[p - pw + 1]
                local p4 = sk[p + 1]
                local p5 = sk[p + pw + 1]
                local p6 = sk[p + pw]
                local p7 = sk[p + pw - 1]
                local p8 = sk[p - 1]
                local p9 = sk[p - pw - 1]
                local B = p2 + p3 + p4 + p5 + p6 + p7 + p8 + p9
                if B >= 3 then
                    local A = (1 - p2) * p3 + (1 - p3) * p4 + (1 - p4) * p5 + (1 - p5) * p6
                            + (1 - p6) * p7 + (1 - p7) * p8 + (1 - p8) * p9 + (1 - p9) * p2
                    if A >= 3 or (B >= 4 and A >= 2) then
                        junc[p] = 1
                    end
                end
            end
        end
    end

    -- Extract pure non-branching open skeleton arcs
    local raw_arcs = extract_skeleton_arcs(sk, junc, cw, ch, pw, est_sw, use_ffi)

    -- Filter out tiny noise arcs (< min_arc_len) if >= 2 real arcs remain
    local min_arc_len = math_max(3, math_floor(est_sw * 0.75))
    local arcs = {}
    for i = 1, #raw_arcs do
        if raw_arcs[i].len >= min_arc_len then
            arcs[#arcs + 1] = raw_arcs[i]
        end
    end
    if #arcs < 2 then
        if #raw_arcs >= 2 then
            arcs = raw_arcs
        else
            return emit_single()
        end
    end

    -- Helper to compute endpoint coordinates & outward unit tangent vectors for collinear merging
    local tan_step = math_max(3, math_min(8, math_floor(est_sw * 1.1 + 0.5)))
    local function build_arc_node(pts)
        local n = #pts
        local p0 = pts[1]
        local p1 = pts[n]
        local y0p = math_floor(p0 / pw); local x0p = p0 - y0p * pw
        local y1p = math_floor(p1 / pw); local x1p = p1 - y1p * pw
        local s0 = math_min(n, 1 + tan_step)
        local s1 = math_max(1, n - tan_step)
        local ps0 = pts[s0]; local ys0 = math_floor(ps0 / pw); local xs0 = ps0 - ys0 * pw
        local ps1 = pts[s1]; local ys1 = math_floor(ps1 / pw); local xs1 = ps1 - ys1 * pw
        local tx0, ty0 = x0p - xs0, y0p - ys0
        local m0 = math_sqrt(tx0 * tx0 + ty0 * ty0)
        if m0 > 1e-6 then tx0 = tx0 / m0; ty0 = ty0 / m0 else tx0, ty0 = 0, 0 end
        local tx1, ty1 = x1p - xs1, y1p - ys1
        local m1 = math_sqrt(tx1 * tx1 + ty1 * ty1)
        if m1 > 1e-6 then tx1 = tx1 / m1; ty1 = ty1 / m1 else tx1, ty1 = 0, 0 end
        return {
            pts = pts,
            e = {
                { x = x0p, y = y0p, tx = tx0, ty = ty0 },
                { x = x1p, y = y1p, tx = tx1, ty = ty1 },
            },
        }
    end

    local function near_junc(mx, my)
        local ix = math_floor(mx + 0.5)
        local iy = math_floor(my + 0.5)
        for dy = -2, 2 do
            local yy = iy + dy
            if yy >= 1 and yy <= ch then
                local row = yy * pw
                for dx = -2, 2 do
                    local xx = ix + dx
                    if xx >= 1 and xx <= cw and junc[row + xx] ~= 0 then
                        return true
                    end
                end
            end
        end
        return false
    end

    local clusters = {}
    for i = 1, #arcs do
        clusters[i] = build_arc_node(arcs[i].pts)
    end

    -- Greedily merge collinear opposite branches meeting across a junction pixel
    local merge_dist = math_max(4.5, est_sw * 1.65)
    local merge_d2 = merge_dist * merge_dist
    local did_merge = true
    while did_merge and #clusters > 1 do
        did_merge = false
        local bi, bj, be1, be2 = 0, 0, 1, 1
        local best_score = -1.0
        for i = 1, #clusters - 1 do
            local a = clusters[i]
            for j = i + 1, #clusters do
                local b = clusters[j]
                for ea = 1, 2 do
                    local pa = a.e[ea]
                    if pa.tx ~= 0 or pa.ty ~= 0 then
                        for eb = 1, 2 do
                            local pb = b.e[eb]
                            if pb.tx ~= 0 or pb.ty ~= 0 then
                                local dx = pb.x - pa.x
                                local dy = pb.y - pa.y
                                local d2 = dx * dx + dy * dy
                                if d2 <= merge_d2 then
                                    local dot_t = pa.tx * pb.tx + pa.ty * pb.ty
                                    if dot_t <= -0.84 then
                                        local align_ok = true
                                        if d2 > 0.5 then
                                            local inv_d = 1.0 / math_sqrt(d2)
                                            local vx, vy = dx * inv_d, dy * inv_d
                                            if (pa.tx * vx + pa.ty * vy) < 0.74 or (pb.tx * (-vx) + pb.ty * (-vy)) < 0.74 then
                                                align_ok = false
                                            end
                                        end
                                        if align_ok and near_junc((pa.x + pb.x) * 0.5, (pa.y + pb.y) * 0.5) then
                                            local score = (-dot_t) - math_sqrt(d2) * 0.02
                                            if score > best_score then
                                                best_score = score
                                                bi, bj, be1, be2 = i, j, ea, eb
                                            end
                                        end
                                    end
                                end
                            end
                        end
                    end
                end
            end
        end
        if bi > 0 then
            local a, b = clusters[bi], clusters[bj]
            local pa_pts, pb_pts = a.pts, b.pts
            local merged_pts = {}
            -- Orient pa_pts so joined end be1 is at the tail
            if be1 == 1 then
                for k = #pa_pts, 1, -1 do merged_pts[#merged_pts + 1] = pa_pts[k] end
            else
                for k = 1, #pa_pts do merged_pts[#merged_pts + 1] = pa_pts[k] end
            end
            -- Orient pb_pts so joined end be2 is at the head
            if be2 == 1 then
                for k = 1, #pb_pts do merged_pts[#merged_pts + 1] = pb_pts[k] end
            else
                for k = #pb_pts, 1, -1 do merged_pts[#merged_pts + 1] = pb_pts[k] end
            end
            clusters[bi] = build_arc_node(merged_pts)
            table_remove(clusters, bj)
            did_merge = true
        end
    end

    if #clusters < 2 then
        return emit_single()
    end

    -- Multi-source geodesic BFS Voronoi propagation from skeleton arcs onto all bm==1 foreground pixels
    local assign = use_ffi and _FFI.new("int16_t[?]", n_loc) or {}
    local q_arr = use_ffi and _FFI.new("int32_t[?]", n_loc) or {}
    if not use_ffi then
        for i = 0, n_loc - 1 do assign[i] = 0 end
    end
    local q_head, q_tail = 0, 0
    local n_cl = #clusters
    for ci = 1, n_cl do
        local pts = clusters[ci].pts
        for k = 1, #pts do
            local pp = pts[k]
            local py = math_floor(pp / pw) - 1
            local px = (pp - (py + 1) * pw) - 1
            if px >= 0 and px < cw and py >= 0 and py < ch then
                local lp = py * cw + px
                if bm[lp] ~= 0 and assign[lp] == 0 then
                    assign[lp] = ci
                    q_arr[q_tail] = lp
                    q_tail = q_tail + 1
                end
            end
        end
    end

    while q_head < q_tail do
        local p = q_arr[q_head]
        q_head = q_head + 1
        local cl = assign[p]
        local ly = math_floor(p / cw)
        local lx = p - ly * cw
        if lx > 0 then
            local nb = p - 1
            if bm[nb] ~= 0 and assign[nb] == 0 then
                assign[nb] = cl; q_arr[q_tail] = nb; q_tail = q_tail + 1
            end
        end
        if lx + 1 < cw then
            local nb = p + 1
            if bm[nb] ~= 0 and assign[nb] == 0 then
                assign[nb] = cl; q_arr[q_tail] = nb; q_tail = q_tail + 1
            end
        end
        if ly > 0 then
            local nb = p - cw
            if bm[nb] ~= 0 and assign[nb] == 0 then
                assign[nb] = cl; q_arr[q_tail] = nb; q_tail = q_tail + 1
            end
        end
        if ly + 1 < ch then
            local nb = p + cw
            if bm[nb] ~= 0 and assign[nb] == 0 then
                assign[nb] = cl; q_arr[q_tail] = nb; q_tail = q_tail + 1
            end
        end
    end

    -- 8-neighbor fallback pass for any diagonal-only foreground pixels
    local any_unassigned = false
    for p = 0, n_loc - 1 do
        if bm[p] ~= 0 and assign[p] == 0 then
            any_unassigned = true
            break
        end
    end
    if any_unassigned then
        q_head, q_tail = 0, 0
        for p = 0, n_loc - 1 do
            if assign[p] > 0 then
                q_arr[q_tail] = p; q_tail = q_tail + 1
            end
        end
        local ddx = { -1, 0, 1, -1, 1, -1, 0, 1 }
        local ddy = { -1, -1, -1, 0, 0, 1, 1, 1 }
        while q_head < q_tail do
            local p = q_arr[q_head]; q_head = q_head + 1
            local cl = assign[p]
            local ly = math_floor(p / cw)
            local lx = p - ly * cw
            for k = 1, 8 do
                local nx = lx + ddx[k]
                local ny = ly + ddy[k]
                if nx >= 0 and nx < cw and ny >= 0 and ny < ch then
                    local nb = ny * cw + nx
                    if bm[nb] ~= 0 and assign[nb] == 0 then
                        assign[nb] = cl; q_arr[q_tail] = nb; q_tail = q_tail + 1
                    end
                end
            end
        end
    end

    -- Post-merge minuscule pixel islands into their most-adjacent stroke neighbor
    local cl_area = {}
    local remap = {}
    for ci = 1, n_cl do
        cl_area[ci] = 0
        remap[ci] = ci
    end
    for p = 0, n_loc - 1 do
        if bm[p] ~= 0 then
            local cl = assign[p]
            if cl <= 0 then cl = 1; assign[p] = 1 end
            cl_area[cl] = cl_area[cl] + 1
        end
    end

    local min_px_area = math_max(8, math_floor(est_sw * est_sw * 0.45))
    local active_cnt = 0
    for ci = 1, n_cl do
        if cl_area[ci] > 0 then active_cnt = active_cnt + 1 end
    end
    if active_cnt > 1 then
        local function find_cl(c)
            while remap[c] ~= c do
                remap[c] = remap[remap[c]]
                c = remap[c]
            end
            return c
        end
        local adj_pass = true
        while adj_pass and active_cnt > 1 do
            adj_pass = false
            local tiny_c = 0
            local tiny_a = min_px_area
            for ci = 1, n_cl do
                if remap[ci] == ci and cl_area[ci] > 0 and cl_area[ci] < tiny_a then
                    tiny_a = cl_area[ci]
                    tiny_c = ci
                end
            end
            if tiny_c == 0 then break end
            local border_cnt = {}
            local best_nb, best_b = 0, -1
            for ly = 0, ch - 1 do
                local row = ly * cw
                for lx = 0, cw - 1 do
                    local p = row + lx
                    if bm[p] ~= 0 and find_cl(assign[p]) == tiny_c then
                        local nbs = {
                            (lx > 0) and (p - 1) or -1,
                            (lx + 1 < cw) and (p + 1) or -1,
                            (ly > 0) and (p - cw) or -1,
                            (ly + 1 < ch) and (p + cw) or -1,
                        }
                        for k = 1, 4 do
                            local np = nbs[k]
                            if np >= 0 and bm[np] ~= 0 then
                                local nc = find_cl(assign[np])
                                if nc ~= tiny_c then
                                    local bc = (border_cnt[nc] or 0) + 1
                                    border_cnt[nc] = bc
                                    if bc > best_b then
                                        best_b = bc
                                        best_nb = nc
                                    end
                                end
                            end
                        end
                    end
                end
            end
            if best_nb == 0 then
                -- Fallback: pick largest active neighbor
                local max_a = -1
                for ci = 1, n_cl do
                    if remap[ci] == ci and ci ~= tiny_c and cl_area[ci] > max_a then
                        max_a = cl_area[ci]
                        best_nb = ci
                    end
                end
            end
            if best_nb > 0 then
                remap[tiny_c] = best_nb
                cl_area[best_nb] = cl_area[best_nb] + cl_area[tiny_c]
                cl_area[tiny_c] = 0
                active_cnt = active_cnt - 1
                adj_pass = true
            end
        end
        for p = 0, n_loc - 1 do
            if bm[p] ~= 0 then
                assign[p] = find_cl(assign[p])
            end
        end
    end

    if active_cnt < 2 then
        return emit_single()
    end

    -- Emit each resulting stroke cluster with exact recomputed bbox
    local cl_meta = {}
    local cl_to_uid = {}
    for ci = 1, n_cl do
        if remap[ci] == ci and cl_area[ci] > 0 then
            local uid = next_uid
            next_uid = next_uid + 1
            cl_to_uid[ci] = uid
            cl_meta[uid] = {
                uid = uid,
                min_x = x1, min_y = y1, max_x = x0, max_y = y0, area = 0,
            }
        end
    end
    for ly = 0, ch - 1 do
        local gy = y0 + ly
        local g_row = gy * w + x0
        local l_row = ly * cw
        for lx = 0, cw - 1 do
            local p = l_row + lx
            if bm[p] ~= 0 then
                local cl = assign[p]
                local uid = cl_to_uid[cl]
                if not uid then
                    for _, u0 in pairs(cl_to_uid) do uid = u0; break end
                end
                local m = cl_meta[uid]
                local gx = x0 + lx
                stroke_map[g_row + lx] = uid
                m.area = m.area + 1
                if gx < m.min_x then m.min_x = gx end
                if gx > m.max_x then m.max_x = gx end
                if gy < m.min_y then m.min_y = gy end
                if gy > m.max_y then m.max_y = gy end
            end
        end
    end

    for ci = 1, n_cl do
        local uid = cl_to_uid[ci]
        if uid then
            local m = cl_meta[uid]
            if m and m.area > 0 then
                local mw = m.max_x - m.min_x + 1
                local mh = m.max_y - m.min_y + 1
                out_groups[#out_groups + 1] = {
                    min_x = m.min_x, min_y = m.min_y, max_x = m.max_x, max_y = m.max_y,
                    w = mw, h = mh,
                    cx = m.min_x + mw * 0.5, cy = m.min_y + mh * 0.5,
                    area = m.area, parent_id = c_id, members = { uid },
                }
            end
        end
    end
    return next_uid
end

-- U.segment_image(obj, mode)
-- mode: "char", "word", "line", "radical", "stroke"
-- Returns cached segmentation table:
--   { w, h, mode, labels, units, src_rgba, is_ffi, cache_key }
-- or nil gracefully if getpixeldata unavailable or image is empty/oversized.
function U.segment_image(obj, mode)
    if raw_type(obj) ~= "table" and raw_type(obj) ~= "userdata" then return nil end
    if raw_type(obj.getpixeldata) ~= "function" then return nil end
    local smode = SEG_MODES[mode] or "char"

    local ok_g, data, pw, ph = pcall(obj.getpixeldata, "object", "rgba")
    if not ok_g or data == nil or not is_finite(pw) or not is_finite(ph) then
        return nil
    end
    local w = math_floor(pw + 0.5)
    local h = math_floor(ph + 0.5)
    if w < 2 or h < 2 or (w * h) > SEG_MAX_PIXELS then
        return nil
    end

    local total_px = w * h
    local is_tbl = (raw_type(data) == "table")
    local use_ffi = (not is_tbl) and (_FFI ~= nil)
    local ptr_u8 = nil
    if is_tbl then
        if #data < total_px * 4 then return nil end
    else
        if not use_ffi then return nil end
        _G._AUL2_PIX_PIN = data
        local ok_c, cast_p = pcall(_FFI.cast, "const uint8_t*", data)
        if not ok_c or not cast_p then
            _G._AUL2_PIX_PIN = nil
            return nil
        end
        ptr_u8 = cast_p
    end

    -- Deterministic sampled RGBA fingerprint hash (O(4096))
    local step = math_max(1, math_floor(total_px / 4096))
    local h1, h2, nz_cnt, smp_cnt = 216613626, 374761393, 0, 0
    if use_ffi then
        for p = 0, total_px - 1, step do
            smp_cnt = smp_cnt + 1
            local o = p * 4
            local a = ptr_u8[o + 3]
            if a >= SEG_ALPHA_TH then
                nz_cnt = nz_cnt + 1
                h1 = (h1 * 131 + a + (p % 251) + 1) % 2147483647
                h2 = (h2 * 65599 + ptr_u8[o] * 3 + ptr_u8[o + 1] * 5 + ptr_u8[o + 2] * 7 + a * 11 + (p % 997)) % 2147483647
            else
                h1 = (h1 * 37 + a + 1) % 2147483647
            end
        end
        local lp = (total_px - 1) * 4
        h1 = (h1 * 131 + ptr_u8[lp + 3] + 1) % 2147483647
    else
        for p = 0, total_px - 1, step do
            smp_cnt = smp_cnt + 1
            local o = p * 4
            local a = data[o + 4] or 0
            if a >= SEG_ALPHA_TH then
                nz_cnt = nz_cnt + 1
                h1 = (h1 * 131 + a + (p % 251) + 1) % 2147483647
                h2 = (h2 * 65599 + (data[o + 1] or 0) * 3 + (data[o + 2] or 0) * 5 + (data[o + 3] or 0) * 7 + a * 11 + (p % 997)) % 2147483647
            else
                h1 = (h1 * 37 + a + 1) % 2147483647
            end
        end
        local lp = (total_px - 1) * 4
        h1 = (h1 * 131 + (data[lp + 4] or 0) + 1) % 2147483647
    end

    -- Fast skip for fully opaque solid frames (e.g., full-frame video/image with no alpha cutouts)
    if smp_cnt >= 64 and nz_cnt == smp_cnt then
        local border_trans = false
        if use_ffi then
            for bx = 0, w - 1, math_max(1, math_floor(w / 16)) do
                if ptr_u8[bx * 4 + 3] < SEG_ALPHA_TH or ptr_u8[((h - 1) * w + bx) * 4 + 3] < SEG_ALPHA_TH then
                    border_trans = true; break
                end
            end
        else
            for bx = 0, w - 1, math_max(1, math_floor(w / 16)) do
                if (data[bx * 4 + 4] or 0) < SEG_ALPHA_TH or (data[((h - 1) * w + bx) * 4 + 4] or 0) < SEG_ALPHA_TH then
                    border_trans = true; break
                end
            end
        end
        if not border_trans then
            if use_ffi then _G._AUL2_PIX_PIN = nil end
            return nil
        end
    end

    local cache_key = tostring(w) .. "x" .. tostring(h) .. ":" .. smode .. ":" .. tostring(h1) .. ":" .. tostring(h2) .. ":" .. tostring(nz_cnt)
    local sc = ensure_seg_cache()
    local cached = lru_get(sc, cache_key)
    if cached then
        if use_ffi then _G._AUL2_PIX_PIN = nil end
        return cached
    end

    -- Snapshot original RGBA bytes & build adaptive solid foreground mask (prevents faint AA fringes from bridging adjacent chars)
    local src_rgba
    local mask
    local fg_count = 0
    local max_a = 0
    if use_ffi then
        src_rgba = _FFI.new("uint8_t[?]", total_px * 4)
        _FFI.copy(src_rgba, ptr_u8, total_px * 4)
        _G._AUL2_PIX_PIN = nil
        for p = 0, total_px - 1 do
            local a = src_rgba[p * 4 + 3]
            if a > max_a then
                max_a = a
                if max_a == 255 then break end
            end
        end
        local alpha_th = math_min(80, math_max(SEG_ALPHA_TH, math_floor(max_a * 0.28)))
        mask = _FFI.new("uint8_t[?]", total_px)
        for p = 0, total_px - 1 do
            if src_rgba[p * 4 + 3] >= alpha_th then
                mask[p] = 1
                fg_count = fg_count + 1
            end
        end
    else
        src_rgba = {}
        mask = {}
        local n_bytes = total_px * 4
        for i = 1, n_bytes do
            src_rgba[i] = data[i] or 0
        end
        for p = 0, total_px - 1 do
            local a = src_rgba[p * 4 + 4]
            if a > max_a then
                max_a = a
                if max_a == 255 then break end
            end
        end
        local alpha_th = math_min(80, math_max(SEG_ALPHA_TH, math_floor(max_a * 0.28)))
        for p = 0, total_px - 1 do
            if src_rgba[p * 4 + 4] >= alpha_th then
                mask[p] = 1
                fg_count = fg_count + 1
            else
                mask[p] = 0
            end
        end
    end
    local alpha_th = math_min(80, math_max(SEG_ALPHA_TH, math_floor(max_a * 0.28)))

    if fg_count == 0 then
        return nil
    end

    local labels = use_ffi and _FFI.new("int16_t[?]", total_px) or {}
    if not use_ffi then
        for p = 0, total_px - 1 do labels[p] = 0 end
    end

    local lines = detect_line_bands(mask, w, h)
    local final_units = {}

    if smode == "line" then
        local uid = 0
        for li = 1, #lines do
            local ln = lines[li]
            local min_x, max_x = w, -1
            local min_y, max_y = h, -1
            local area = 0
            for y = ln.y0, ln.y1 do
                local row = y * w
                for x = 0, w - 1 do
                    if mask[row + x] ~= 0 then
                        area = area + 1
                        if x < min_x then min_x = x end
                        if x > max_x then max_x = x end
                        if y < min_y then min_y = y end
                        if y > max_y then max_y = y end
                    end
                end
            end
            if area >= 4 or #lines == 1 then
                uid = uid + 1
                for y = ln.y0, ln.y1 do
                    local row = y * w
                    for x = min_x, max_x do
                        if mask[row + x] ~= 0 then
                            labels[row + x] = uid
                        end
                    end
                end
                final_units[uid] = { min_x = min_x, min_y = min_y, max_x = max_x, max_y = max_y }
            end
        end

    elseif smode == "word" then
        local sum_lh = 0
        for li = 1, #lines do
            sum_lh = sum_lh + (lines[li].y1 - lines[li].y0 + 1)
        end
        local avg_lh = (#lines > 0) and (sum_lh / #lines) or h
        local word_gap = math_max(4.0, avg_lh * 0.38)
        local uid = 0
        for li = 1, #lines do
            local ln = lines[li]
            local runs = {}
            local in_r, rx0 = false, 0
            for x = 0, w - 1 do
                local any_fg = false
                for y = ln.y0, ln.y1 do
                    if mask[y * w + x] ~= 0 then
                        any_fg = true
                        break
                    end
                end
                if any_fg then
                    if not in_r then in_r = true; rx0 = x end
                elseif in_r then
                    runs[#runs + 1] = { x0 = rx0, x1 = x - 1 }
                    in_r = false
                end
            end
            if in_r then
                runs[#runs + 1] = { x0 = rx0, x1 = w - 1 }
            end
            local merged_runs = {}
            for ri = 1, #runs do
                local cur = runs[ri]
                local prev = merged_runs[#merged_runs]
                if prev and (cur.x0 - prev.x1 - 1) <= word_gap then
                    prev.x1 = cur.x1
                else
                    merged_runs[#merged_runs + 1] = { x0 = cur.x0, x1 = cur.x1 }
                end
            end
            for mi = 1, #merged_runs do
                local mr = merged_runs[mi]
                local min_x, max_x = w, -1
                local min_y, max_y = h, -1
                local area = 0
                for y = ln.y0, ln.y1 do
                    local row = y * w
                    for x = mr.x0, mr.x1 do
                        if mask[row + x] ~= 0 then
                            area = area + 1
                            if x < min_x then min_x = x end
                            if x > max_x then max_x = x end
                            if y < min_y then min_y = y end
                            if y > max_y then max_y = y end
                        end
                    end
                end
                if area >= 4 or (#lines == 1 and #merged_runs == 1) then
                    uid = uid + 1
                    for y = min_y, max_y do
                        local row = y * w
                        for x = min_x, max_x do
                            if mask[row + x] ~= 0 then
                                labels[row + x] = uid
                            end
                        end
                    end
                    final_units[uid] = { min_x = min_x, min_y = min_y, max_x = max_x, max_y = max_y }
                end
            end
        end

    elseif smode == "char" then
        local uid = 0
        for li = 1, #lines do
            local ln = lines[li]
            local line_h = math_max(2, ln.y1 - ln.y0 + 1)
            local raw_b, comps = run_ccl_band(mask, w, h, ln.y0, ln.y1, 4, use_ffi)
            local groups = {}
            for ci = 1, #comps do
                local c = comps[ci]
                if c.area >= 3 or #comps == 1 then
                    groups[#groups + 1] = {
                        min_x = c.min_x, min_y = c.min_y,
                        max_x = c.max_x, max_y = c.max_y,
                        w = c.w, h = c.h, cx = c.cx, cy = c.cy,
                        area = c.area, members = { c.cid },
                    }
                end
            end
            table_sort(groups, function(a, b)
                if a.min_x ~= b.min_x then return a.min_x < b.min_x end
                return a.min_y < b.min_y
            end)

            local function merge_two(a, b)
                if b.min_x < a.min_x then a.min_x = b.min_x end
                if b.min_y < a.min_y then a.min_y = b.min_y end
                if b.max_x > a.max_x then a.max_x = b.max_x end
                if b.max_y > a.max_y then a.max_y = b.max_y end
                a.w = a.max_x - a.min_x + 1
                a.h = a.max_y - a.min_y + 1
                a.cx = a.min_x + a.w * 0.5
                a.cy = a.min_y + a.h * 0.5
                a.area = a.area + b.area
                local dm, sm = a.members, b.members
                for k = 1, #sm do dm[#dm + 1] = sm[k] end
            end

            -- Pass A: Merge vertically stacked / X-overlapping components (e.g. 广, 无, 三, i, !, 炁, 元)
            local changed = true
            while changed and #groups > 1 do
                changed = false
                local i = 1
                while i < #groups do
                    local a = groups[i]
                    local merged_i = false
                    for j = i + 1, #groups do
                        local b = groups[j]
                        if b.min_x > a.max_x + 1 then break end
                        local ov = math_min(a.max_x, b.max_x) - math_max(a.min_x, b.min_x) + 1
                        local y_ov = math_min(a.max_y, b.max_y) - math_max(a.min_y, b.min_y) + 1
                        local comb_w = math_max(a.max_x, b.max_x) - math_min(a.min_x, b.min_x) + 1
                        local max_w = math_max(a.w, b.w)
                        local w_lim = (y_ov <= 2) and (line_h * 1.12) or (line_h * 1.06)
                        if ov >= 1 and (comb_w <= w_lim or comb_w <= max_w + 2) then
                            merge_two(a, b)
                            table_remove(groups, j)
                            changed = true
                            merged_i = true
                            break
                        end
                    end
                    if not merged_i then i = i + 1 end
                end
            end

            -- Detect whether this line has CJK full-cell glyphs vs proportional Latin text
            local cjk_cell_cnt = 0
            for gi = 1, #groups do
                local g = groups[gi]
                if g.w >= line_h * 0.74 and g.h >= line_h * 0.65 then
                    cjk_cell_cnt = cjk_cell_cnt + 1
                end
            end
            local is_cjk_line = (cjk_cell_cnt >= 2) or (cjk_cell_cnt >= 1 and #groups <= 5)

            local function is_punct_mark(g)
                return (g.w <= line_h * 0.34 and g.h <= line_h * 0.48 and g.min_y >= ln.y0 + line_h * 0.38)
            end
            local function is_top_mark(g)
                return (g.w <= line_h * 0.32 and g.h <= line_h * 0.42 and g.max_y <= ln.y0 + line_h * 0.50)
            end

            -- Pass B1: Greedy smallest-gap-first merging for tight left-right CJK/Kana radicals (混, 体, 汉, 州, 洲, 林, が)
            local tight_gap_max = math_max(2.0, line_h * 0.11)
            local rad_gap_max   = math_max(3.0, line_h * 0.16)
            local latin_gap_max = math_max(2.0, line_h * 0.06)
            local cell_w_max    = line_h * 1.06
            local dist_c_max    = line_h * 1.02
            local m_again = true
            while m_again and #groups > 1 do
                m_again = false
                local best_i, best_g = 0, math_huge
                for i = 1, #groups - 1 do
                    local a = groups[i]
                    local b = groups[i + 1]
                    if (not is_punct_mark(a)) and (not is_punct_mark(b)) then
                        local gap = b.min_x - a.max_x - 1
                        local comb_w = math_max(a.max_x, b.max_x) - math_min(a.min_x, b.min_x) + 1
                        if gap <= rad_gap_max and comb_w <= cell_w_max then
                            local dx = b.cx - a.cx
                            local dy = b.cy - a.cy
                            local dc = math_sqrt(dx * dx + dy * dy)
                            local min_h = math_min(a.h, b.h)
                            local max_h = math_max(a.h, b.h)
                            local y_ov = math_min(a.max_y, b.max_y) - math_max(a.min_y, b.min_y) + 1
                            local dakuten_ok = is_top_mark(b) and (a.h >= line_h * 0.55) and (gap <= tight_gap_max)
                            local quote_ok = is_top_mark(a) and is_top_mark(b) and (gap <= tight_gap_max)
                            local h_ratio = is_cjk_line and 0.44 or 0.72
                            local vert_compat = (min_h >= max_h * h_ratio) and (y_ov >= min_h * 0.45)
                            local narrow_rad = (math_min(a.w, b.w) <= line_h * 0.48)
                            local allow = false
                            if quote_ok or dakuten_ok then
                                allow = true
                            elseif is_cjk_line and vert_compat and dc <= dist_c_max and (gap <= tight_gap_max or narrow_rad) then
                                allow = true
                            elseif (not is_cjk_line) and gap <= latin_gap_max and comb_w >= line_h * 0.78 and min_h >= line_h * 0.76 and vert_compat then
                                allow = true
                            end
                            if allow and gap < best_g then
                                best_g = gap
                                best_i = i
                            end
                        end
                    end
                end
                if best_i > 0 then
                    merge_two(groups[best_i], groups[best_i + 1])
                    table_remove(groups, best_i + 1)
                    m_again = true
                end
            end

            -- Pass B2: CJK split-glyph merge for wide-internal-gap characters (八, 川, 州, 心, 火)
            local cjk_after = 0
            for gi = 1, #groups do
                local g = groups[gi]
                if g.w >= line_h * 0.74 and g.h >= line_h * 0.65 then
                    cjk_after = cjk_after + 1
                end
            end
            local cjk_ratio = cjk_after / math_max(1, #groups)
            if (cjk_after >= 2 and cjk_ratio >= 0.35)
                or (cjk_after >= 1 and #groups <= 3) then
                local split_gap_max = math_max(4.0, line_h * 0.34)
                local split_again = true
                while split_again and #groups > 1 do
                    split_again = false
                    local best_i, best_g = 0, math_huge
                    for i = 1, #groups - 1 do
                        local a = groups[i]
                        local b = groups[i + 1]
                        if (not is_punct_mark(a)) and (not is_punct_mark(b))
                            and a.w <= line_h * 0.56 and b.w <= line_h * 0.56
                            and a.h >= line_h * 0.58 and b.h >= line_h * 0.58 then
                            local gap = b.min_x - a.max_x - 1
                            local comb_w = math_max(a.max_x, b.max_x) - math_min(a.min_x, b.min_x) + 1
                            if gap <= split_gap_max and comb_w <= line_h * 1.05 then
                                if gap < best_g then
                                    best_g = gap
                                    best_i = i
                                end
                            end
                        end
                    end
                    if best_i > 0 then
                        merge_two(groups[best_i], groups[best_i + 1])
                        table_remove(groups, best_i + 1)
                        split_again = true
                    end
                end
            end

            table_sort(groups, function(a, b)
                if a.min_x ~= b.min_x then return a.min_x < b.min_x end
                return a.min_y < b.min_y
            end)

            local cid_to_uid = {}
            for gi = 1, #groups do
                uid = uid + 1
                local g = groups[gi]
                final_units[uid] = { min_x = g.min_x, min_y = g.min_y, max_x = g.max_x, max_y = g.max_y }
                for k = 1, #g.members do
                    cid_to_uid[g.members[k]] = uid
                end
            end
            local band_h = ln.y1 - ln.y0 + 1
            for ly = 0, band_h - 1 do
                local g_row = (ln.y0 + ly) * w
                local r_row = ly * w
                for x = 0, w - 1 do
                    local cid = raw_b[r_row + x]
                    if cid > 0 then
                        local u_out = cid_to_uid[cid]
                        if u_out then
                            labels[g_row + x] = u_out
                        end
                    end
                end
            end
        end

    elseif smode == "radical" then
        local raw_all, comps = run_ccl_band(mask, w, h, 0, h - 1, 8, use_ffi)
        local groups = {}
        for ci = 1, #comps do
            local c = comps[ci]
            if c.area >= 4 or #comps == 1 then
                groups[#groups + 1] = {
                    min_x = c.min_x, min_y = c.min_y,
                    max_x = c.max_x, max_y = c.max_y,
                    w = c.w, h = c.h, cx = c.cx, cy = c.cy,
                    area = c.area, members = { c.cid },
                }
            end
        end
        if #groups > 128 then
            cap_groups_by_merge(groups, 128)
        end
        for gi = 1, #groups do
            groups[gi].line_idx = assign_line_idx(groups[gi].cy, lines)
        end
        table_sort(groups, function(a, b)
            if a.line_idx ~= b.line_idx then return a.line_idx < b.line_idx end
            if a.cx ~= b.cx then return a.cx < b.cx end
            return a.cy < b.cy
        end)
        local cid_to_uid = {}
        for gi = 1, #groups do
            local g = groups[gi]
            final_units[gi] = { min_x = g.min_x, min_y = g.min_y, max_x = g.max_x, max_y = g.max_y }
            for k = 1, #g.members do
                cid_to_uid[g.members[k]] = gi
            end
        end
        for p = 0, total_px - 1 do
            local cid = raw_all[p]
            if cid > 0 then
                local u_out = cid_to_uid[cid]
                if u_out then labels[p] = u_out end
            end
        end

    else
        -- "stroke": 8-CCL radicals + Chamfer DT & directional run-length junction sub-splitting
        local raw_all, comps = run_ccl_band(mask, w, h, 0, h - 1, 8, use_ffi)
        local stroke_map = use_ffi and _FFI.new("int32_t[?]", total_px) or {}
        if not use_ffi then
            for p = 0, total_px - 1 do stroke_map[p] = 0 end
        end
        local groups = {}
        local next_uid = 1
        for ci = 1, #comps do
            local c = comps[ci]
            if c.area >= 4 or #comps == 1 then
                next_uid = split_component_strokes(raw_all, w, c, stroke_map, groups, next_uid, use_ffi)
            end
        end
        if #groups > 160 then
            cap_groups_by_merge(groups, 160)
        end
        for gi = 1, #groups do
            groups[gi].line_idx = assign_line_idx(groups[gi].cy, lines)
        end
        table_sort(groups, function(a, b)
            if a.line_idx ~= b.line_idx then return a.line_idx < b.line_idx end
            if a.cx ~= b.cx then return a.cx < b.cx end
            return a.cy < b.cy
        end)
        local sid_to_uid = {}
        for gi = 1, #groups do
            local g = groups[gi]
            final_units[gi] = { min_x = g.min_x, min_y = g.min_y, max_x = g.max_x, max_y = g.max_y }
            for k = 1, #g.members do
                sid_to_uid[g.members[k]] = gi
            end
        end
        for p = 0, total_px - 1 do
            local sid = stroke_map[p]
            if sid > 0 then
                local u_out = sid_to_uid[sid]
                if u_out then labels[p] = u_out end
            end
        end
    end

    local n_units = #final_units
    if n_units == 0 then
        return nil
    end

    -- 2-pass anti-aliased fringe recovery (1 <= a < alpha_th) inherits strongest adjacent labeled pixel
    local function get_alpha_at(p)
        return use_ffi and src_rgba[p * 4 + 3] or src_rgba[p * 4 + 4]
    end
    for pass = 1, 2 do
        local updates_p = {}
        local updates_l = {}
        local ucnt = 0
        for y = 0, h - 1 do
            local row = y * w
            for x = 0, w - 1 do
                local p = row + x
                if labels[p] == 0 then
                    local a = get_alpha_at(p)
                    if a >= 1 and a < alpha_th then
                        local best_nb, best_a = 0, -1
                        if x > 0 and labels[p - 1] > 0 then
                            local na = get_alpha_at(p - 1)
                            if na > best_a then best_a = na; best_nb = labels[p - 1] end
                        end
                        if x + 1 < w and labels[p + 1] > 0 then
                            local na = get_alpha_at(p + 1)
                            if na > best_a then best_a = na; best_nb = labels[p + 1] end
                        end
                        if y > 0 and labels[p - w] > 0 then
                            local na = get_alpha_at(p - w)
                            if na > best_a then best_a = na; best_nb = labels[p - w] end
                        end
                        if y + 1 < h and labels[p + w] > 0 then
                            local na = get_alpha_at(p + w)
                            if na > best_a then best_a = na; best_nb = labels[p + w] end
                        end
                        if best_nb == 0 and pass == 2 then
                            if x > 0 and y > 0 and labels[p - w - 1] > 0 then best_nb = labels[p - w - 1]
                            elseif x + 1 < w and y > 0 and labels[p - w + 1] > 0 then best_nb = labels[p - w + 1]
                            elseif x > 0 and y + 1 < h and labels[p + w - 1] > 0 then best_nb = labels[p + w - 1]
                            elseif x + 1 < w and y + 1 < h and labels[p + w + 1] > 0 then best_nb = labels[p + w + 1] end
                        end
                        if best_nb > 0 then
                            ucnt = ucnt + 1
                            updates_p[ucnt] = p
                            updates_l[ucnt] = best_nb
                        end
                    end
                end
            end
        end
        if ucnt == 0 then break end
        for k = 1, ucnt do
            local p = updates_p[k]
            local nb = updates_l[k]
            labels[p] = nb
            local py = math_floor(p / w)
            local px = p - py * w
            local fu = final_units[nb]
            if px < fu.min_x then fu.min_x = px end
            if px > fu.max_x then fu.max_x = px end
            if py < fu.min_y then fu.min_y = py end
            if py > fu.max_y then fu.max_y = py end
        end
    end

    -- Finalize unit metadata (cx, cy relative to image center w/2, h/2)
    local hw, hh = w * 0.5, h * 0.5
    local units = {}
    for i = 1, n_units do
        local fu = final_units[i]
        local uw = math_max(1, fu.max_x - fu.min_x + 1)
        local uh = math_max(1, fu.max_y - fu.min_y + 1)
        units[i] = {
            id     = i,
            idx    = i - 1,
            label  = i,
            min_x  = fu.min_x,
            min_y  = fu.min_y,
            max_x  = fu.max_x,
            max_y  = fu.max_y,
            w      = uw,
            h      = uh,
            cx     = (fu.min_x + uw * 0.5) - hw,
            cy     = (fu.min_y + uh * 0.5) - hh,
            mask_w = w,
            mask_h = h,
        }
    end

    local seg = {
        w        = w,
        h        = h,
        mode     = smode,
        labels   = labels,
        units    = units,
        src_rgba = src_rgba,
        is_ffi   = use_ffi,
        cache_key = cache_key,
    }
    lru_put(sc, cache_key, seg)
    return seg
end

-- ============================================================================
-- 8. Segmented Per-Unit Renderer (obj.multiobject + Auto-Padded tempbuffer Fallback)

-- Render the native vector units into separate cells just once, even when
-- two strokes touch or cross in the original glyph. No host pixel pointer
-- survives this call. CCL already supplies an owned, masked atlas.
function U.stroke_atlas(obj, rec)
    if not _FFI then return end
    local n = #rec.items
    if n < 1 or n > 4096 then return end
    local key = rec.key
    local cached = _G._AUL2_BUS.stroke_tiles
    if cached and cached.cache_key == key and #cached.units == n then return cached end
    local seg = {mode=rec.mode, units={}, is_ffi=true, atlas=true, cache_key=key,
                 canvas_w=rec.w, canvas_h=rec.h}
    if rec.entry then
        local entry = rec.entry
        seg.w, seg.h = entry.atlas_w, entry.atlas_h
        seg.storage = entry.atlas_pix
        seg.src_rgba = _FFI.cast("const uint8_t*", seg.storage)
        for i=1,n do
            local a = entry.units[i]
            if a.ax+a.bw > seg.w or a.ay+a.bh > seg.h then return end
            seg.units[i] = {id=i, min_x=a.ax, min_y=a.ay, w=a.bw, h=a.bh, cx=a.cx, cy=a.cy}
        end
    elseif rec.vector then
        local v = rec.vector
        local tv = obj.module("TextVec")
        if not tv or not tv.render_stroke_units then return end
        local x,y,aw,rh = 1,1,1,0
        local row = math_min(4096, math_max(512, math_ceil(v.w)*2))
        for i=1,n do
            local a = v.units[i]
            local w,h = math_ceil(a.w)+2, math_ceil(a.h)+2
            if x>1 and x+w+1>row then x,y,rh=1,y+rh+1,0 end
            if x+w+1>4096 or y+h+1>4096 then return end
            seg.units[i] = {id=i, min_x=x, min_y=y, w=w, h=h,
                            cx=a.cx-v.w*.5, cy=a.cy-v.h*.5}
            x=x+w+1
            aw,rh=math_max(aw,x),math_max(rh,h)
        end
        seg.w,seg.h=aw,y+rh+1
        local tr = {stride=6}
        for i,a in ipairs(seg.units) do
            local b=(i-1)*6
            tr[b+1]=a.min_x+(a.w-seg.w)*.5-a.cx
            tr[b+2]=a.min_y+(a.h-seg.h)*.5-a.cy
            tr[b+3],tr[b+4],tr[b+5],tr[b+6]=0,1,1,1
        end
        local prev = (obj.getoption and obj.getoption("drawtarget")) or "framebuffer"
        local ok = pcall(function()
            obj.setoption("drawtarget","tempbuffer",seg.w,seg.h)
            obj.clearbuffer("tempbuffer",seg.w,seg.h)
            local dst,w,h = obj.getpixeldata("tempbuffer","rgba")
            if not dst or w~=seg.w or h~=seg.h then return end
            _G._AUL2_PIX_PIN=dst
            local done=tv.render_stroke_units(dst,w,h,v.text,v.font,v.size,v.weight,
                                               false,v.mode,v.r,v.g,v.b,tr)
            if done==false then return end
            seg.src_rgba=_FFI.new("uint8_t[?]", w*h*4)
            _FFI.copy(seg.src_rgba,dst,w*h*4)
        end)
        _G._AUL2_PIX_PIN=nil
        pcall(obj.setoption,"drawtarget",prev)
        if not ok or not seg.src_rgba then return end
    else
        return
    end
    _G._AUL2_BUS.stroke_tiles=seg
    return seg
end

local function upload_unit_tile(obj, seg, unit, buf_name, stage_via_temp)
    if raw_type(obj.clearbuffer) ~= "function"
        or raw_type(obj.getpixeldata) ~= "function"
        or raw_type(obj.putpixeldata) ~= "function" then
        return false
    end
    local uw, uh = unit.w, unit.h
    if uw < 1 or uh < 1 then return false end

    -- In AviUtl2, staging via tempbuffer + copybuffer("object","tempbuffer")
    -- guarantees obj.w/obj.h and GPU textures sync cleanly to the tile size.
    local use_stage = (buf_name == "object")
        and (raw_type(obj.copybuffer) == "function")
    local work_buf = buf_name
    local prev_target = nil
    if use_stage then
        if stage_via_temp and raw_type(obj.setoption) == "function" then
            prev_target = (raw_type(obj.getoption) == "function" and obj.getoption("drawtarget")) or "framebuffer"
            work_buf = "tempbuffer"
            pcall(obj.setoption, "drawtarget", "tempbuffer", uw, uh)
        else
            work_buf = "cache:__aul2_unit_tile"
        end
    end

    local ok_cl = pcall(obj.clearbuffer, work_buf, uw, uh)
    if not ok_cl and use_stage then
        if prev_target then pcall(obj.setoption, "drawtarget", prev_target) end
        use_stage = false
        prev_target = nil
        work_buf = buf_name
        obj.clearbuffer(work_buf, uw, uh)
    end
    local ok_g, dst, dw, dh = pcall(obj.getpixeldata, work_buf, "rgba")
    if (not ok_g or dst == nil or not is_finite(dw) or not is_finite(dh)) and use_stage then
        if prev_target then pcall(obj.setoption, "drawtarget", prev_target) end
        use_stage = false
        prev_target = nil
        work_buf = buf_name
        obj.clearbuffer(work_buf, uw, uh)
        ok_g, dst, dw, dh = pcall(obj.getpixeldata, work_buf, "rgba")
    end
    if not ok_g or dst == nil or not is_finite(dw) or not is_finite(dh) then
        if prev_target then pcall(obj.setoption, "drawtarget", prev_target) end
        return false
    end
    local tw = math_floor(dw + 0.5)
    local th = math_floor(dh + 0.5)
    if tw < 1 or th < 1 then
        if prev_target then pcall(obj.setoption, "drawtarget", prev_target) end
        return false
    end

    local cw = math_min(uw, tw)
    local ch = math_min(uh, th)
    local x0, y0 = unit.min_x, unit.min_y
    local uid = unit.id
    local sw = seg.w
    local labels = seg.labels
    local src_rgba = seg.src_rgba

    if raw_type(dst) == "table" then
        if tw > cw or th > ch then
            local nb = tw * th * 4
            for i = 1, nb do dst[i] = 0 end
        end
        if seg.is_ffi then
            for ly = 0, ch - 1 do
                local s_row = (y0 + ly) * sw + x0
                local d_row = ly * tw
                for lx = 0, cw - 1 do
                    local sp = s_row + lx
                    local di = (d_row + lx) * 4
                    if seg.atlas or labels[sp] == uid then
                        local si = sp * 4
                        dst[di + 1] = src_rgba[si]
                        dst[di + 2] = src_rgba[si + 1]
                        dst[di + 3] = src_rgba[si + 2]
                        dst[di + 4] = src_rgba[si + 3]
                    else
                        dst[di + 1] = 0; dst[di + 2] = 0; dst[di + 3] = 0; dst[di + 4] = 0
                    end
                end
            end
        else
            for ly = 0, ch - 1 do
                local s_row = (y0 + ly) * sw + x0
                local d_row = ly * tw
                for lx = 0, cw - 1 do
                    local sp = s_row + lx
                    local di = (d_row + lx) * 4
                    if seg.atlas or labels[sp] == uid then
                        local si = sp * 4
                        dst[di + 1] = src_rgba[si + 1]
                        dst[di + 2] = src_rgba[si + 2]
                        dst[di + 3] = src_rgba[si + 3]
                        dst[di + 4] = src_rgba[si + 4]
                    else
                        dst[di + 1] = 0; dst[di + 2] = 0; dst[di + 3] = 0; dst[di + 4] = 0
                    end
                end
            end
        end
        pcall(obj.putpixeldata, work_buf, dst, tw, th, "rgba")
        if use_stage then
            pcall(obj.copybuffer, buf_name, work_buf)
            if prev_target then pcall(obj.setoption, "drawtarget", prev_target) end
        end
        return true
    end

    if not _FFI then
        if prev_target then pcall(obj.setoption, "drawtarget", prev_target) end
        return false
    end
    _G._AUL2_PIX_PIN = dst
    local ok_c, dst_u32 = pcall(_FFI.cast, "uint32_t*", dst)
    if not ok_c or not dst_u32 then
        _G._AUL2_PIX_PIN = nil
        if prev_target then pcall(obj.setoption, "drawtarget", prev_target) end
        return false
    end
    if tw > cw or th > ch then
        _FFI.fill(dst_u32, tw * th * 4, 0)
    end
    if seg.is_ffi then
        local src_u32 = _FFI.cast("const uint32_t*", src_rgba)
        for ly = 0, ch - 1 do
            local s_row = (y0 + ly) * sw + x0
            local d_row = ly * tw
            for lx = 0, cw - 1 do
                local sp = s_row + lx
                dst_u32[d_row + lx] = (seg.atlas or labels[sp] == uid) and src_u32[sp] or 0
            end
        end
    else
        local dst_u8 = _FFI.cast("uint8_t*", dst)
        for ly = 0, ch - 1 do
            local s_row = (y0 + ly) * sw + x0
            local d_row = ly * tw
            for lx = 0, cw - 1 do
                local sp = s_row + lx
                local di = (d_row + lx) * 4
                if seg.atlas or labels[sp] == uid then
                    local si = sp * 4
                    dst_u8[di]     = src_rgba[si + 1] or 0
                    dst_u8[di + 1] = src_rgba[si + 2] or 0
                    dst_u8[di + 2] = src_rgba[si + 3] or 0
                    dst_u8[di + 3] = src_rgba[si + 4] or 0
                else
                    dst_u32[d_row + lx] = 0
                end
            end
        end
    end
    pcall(obj.putpixeldata, work_buf, dst, tw, th, "rgba")
    _G._AUL2_PIX_PIN = nil
    if use_stage then
        pcall(obj.copybuffer, buf_name, work_buf)
        if prev_target then pcall(obj.setoption, "drawtarget", prev_target) end
    end
    return true
end

-- U.render_segmented_units(obj, seg, eval_unit_fn, opts)
-- Renders segmented units either via native AviUtl2 obj.multiobject (when single-object & non-filter)
-- or via auto-padded tempbuffer composite (when obj.num > 1, filter object, or fallback).
-- eval_unit_fn(unit_idx_0based, unit_total, unit, target_obj, is_child_obj)
function U.render_segmented_units(obj, seg, eval_unit_fn, opts)
    if not seg or raw_type(seg.units) ~= "table" then return false end
    local units = seg.units
    local n = #units
    if n < 1 then return false end
    if raw_type(eval_unit_fn) ~= "function" then return false end
    opts = raw_type(opts) == "table" and opts or {}

    local ox0 = safe_num(obj.ox, 0.0)
    local oy0 = safe_num(obj.oy, 0.0)
    local oz0 = safe_num(obj.oz, 0.0)
    local cx0 = safe_num(obj.cx, 0.0)
    local cy0 = safe_num(obj.cy, 0.0)
    local has_cz = (raw_type(obj.cz) == "number")
    local cz0 = has_cz and safe_num(obj.cz, 0.0) or 0.0
    local rx0 = safe_num(obj.rx, 0.0)
    local ry0 = safe_num(obj.ry, 0.0)
    local rz0 = safe_num(obj.rz, 0.0)
    local sx0 = safe_num(obj.sx, 1.0)
    local sy0 = safe_num(obj.sy, 1.0)
    local has_sz = (raw_type(obj.sz) == "number")
    local sz0 = has_sz and safe_num(obj.sz, 1.0) or 1.0
    local zoom0  = safe_num(obj.zoom, 1.0)
    local alpha0 = safe_num(obj.alpha, 1.0)

    local function restore_parent()
        obj.ox, obj.oy, obj.oz = ox0, oy0, oz0
        obj.cx, obj.cy = cx0, cy0
        if has_cz then obj.cz = cz0 end
        obj.rx, obj.ry, obj.rz = rx0, ry0, rz0
        obj.sx, obj.sy = sx0, sy0
        if has_sz then obj.sz = sz0 end
        obj.zoom, obj.alpha = zoom0, alpha0
    end

    local is_filter = (raw_type(obj.getinfo) == "function" and obj.getinfo("filter") == true)
    local orig_num = math_max(1, math_floor(safe_num(obj.num, 1) + 0.5))
    local allow_mo = (opts.allow_multiobject ~= false)
        and (not is_filter)
        and (orig_num <= 1)
        and (raw_type(obj.multiobject) == "function")

    -- Only a live multiobject call can safely share a complete sibling layout.
    -- Do not reuse the layer-only unit list across objects or render passes.
    local bridge = not opts.physics and _G._AUL2_BUS
    local function describe(composite)
        local B = package and package.loaded and package.loaded.aul2box
        if not (bridge and B and B.bus and B.bus.stamp_render) then return end
        return B.bus.stamp_render({
            id=obj.id, layer=obj.layer, seg=seg, num=composite and orig_num or n,
            index=composite and obj.index or nil, composite=composite,
            ox=ox0, oy=oy0, cx=cx0, cy=cy0, sx=sx0, sy=sy0, zoom=zoom0, rz=rz0,
        }, obj)
    end
    if allow_mo and n >= 2 then
        local function run_child()
            local ci = math_floor(safe_num(obj.index, 0) + 0.5)
            local u = units[ci + 1]
            if not u then
                if raw_type(obj.clearbuffer) == "function" then
                    obj.clearbuffer("object", 1, 1)
                end
                obj.alpha = 0.0
                return
            end
            upload_unit_tile(obj, seg, u, "object", true)
            obj.ox = ox0 + (u.cx - cx0) * sx0 * zoom0
            obj.oy = oy0 + (u.cy - cy0) * sy0 * zoom0
            obj.oz = oz0 - cz0
            obj.cx, obj.cy = 0.0, 0.0
            if has_cz then obj.cz = 0.0 end
            obj.rx, obj.ry, obj.rz = rx0, ry0, rz0
            obj.sx, obj.sy = sx0, sy0
            if has_sz then obj.sz = sz0 end
            obj.zoom, obj.alpha = zoom0, alpha0
            eval_unit_fn(ci, n, u, obj, true)
        end
        local previous = bridge and bridge.rigid_layout
        if bridge then bridge.rigid_layout = describe(false) end
        local ok_mo, err_mo = pcall(obj.multiobject, n, run_child)
        if bridge then bridge.rigid_layout = previous end
        restore_parent()
        if not ok_mo then error(err_mo, 0) end
        return true
    end

    -- Composite path (obj.num > 1 sub-splitting, filter object, or host without multiobject)
    if raw_type(obj.setoption) ~= "function"
        or raw_type(obj.copybuffer) ~= "function"
        or raw_type(obj.draw) ~= "function" then
        return false
    end

    local states = {}
    local max_abs_x = (seg.canvas_w or seg.w) * 0.5
    local max_abs_y = (seg.canvas_h or seg.h) * 0.5
    local proxy_mt = {
        __index = function(_, k)
            if k == "pixelshader" or k == "effect" or k == "draw" or k == "drawpoly" then
                return nil
            end
            return obj[k]
        end,
    }

    for i = 1, n do
        local u = units[i]
        local px = setmetatable({
            index = i - 1, num = n,
            ox = ox0 + u.cx, oy = oy0 + u.cy, oz = oz0,
            -- Proxy coordinates stay in the source raster. Sampling a world
            -- field needs the same projected centre as the multiobject path.
            _aul2_field_x = (u.cx-cx0)*sx0*zoom0-u.cx,
            _aul2_field_y = (u.cy-cy0)*sy0*zoom0-u.cy,
            _aul2_field_z = -cz0,
            cx = 0.0, cy = 0.0, cz = 0.0,
            rx = 0.0, ry = 0.0, rz = 0.0,
            sx = 1.0, sy = 1.0, sz = 1.0,
            zoom = 1.0, alpha = 1.0,
            w = u.w, h = u.h,
        }, proxy_mt)
        eval_unit_fn(i - 1, n, u, px, false)
        local dx = safe_num(px.ox, ox0 + u.cx) - ox0
        local dy = safe_num(px.oy, oy0 + u.cy) - oy0
        local dz = safe_num(px.oz, oz0) - oz0
        local r_x = safe_num(px.rx, 0.0)
        local r_y = safe_num(px.ry, 0.0)
        local r_z = safe_num(px.rz, 0.0)
        local s_x = math_max(0.001, math_abs(safe_num(px.sx, 1.0)))
        local s_y = math_max(0.001, math_abs(safe_num(px.sy, 1.0)))
        local zm  = math_max(0.0, safe_num(px.zoom, 1.0))
        local alp = saturate(safe_num(px.alpha, 1.0))
        states[i] = {
            ox = dx, oy = dy, oz = dz,
            cx = safe_num(px.cx, 0.0), cy = safe_num(px.cy, 0.0), cz = safe_num(px.cz, 0.0),
            rx = r_x, ry = r_y, rz = r_z,
            sx = s_x, sy = s_y,
            zoom = zm, alpha = alp,
        }
        if alp > 0.001 and zm > 0.001 then
            local rad = 0.5 * math_sqrt((u.w * s_x * zm) ^ 2 + (u.h * s_y * zm) ^ 2) + 4.0
            local ex = math_abs(dx) + rad
            local ey = math_abs(dy) + rad
            if ex > max_abs_x then max_abs_x = ex end
            if ey > max_abs_y then max_abs_y = ey end
        end
    end

    local lim_w, lim_h = 4096, 4096
    if raw_type(obj.getinfo) == "function" then
        local ok_im, im_w, im_h = pcall(obj.getinfo, "image_max")
        if ok_im and is_finite(im_w) and is_finite(im_h) then
            lim_w = math_min(lim_w, math_max(64, math_floor(im_w)))
            lim_h = math_min(lim_h, math_max(64, math_floor(im_h)))
        end
    end
    local out_w = math_min(lim_w, math_max(seg.canvas_w or seg.w, math_ceil(max_abs_x * 2.0)))
    local out_h = math_min(lim_h, math_max(seg.canvas_h or seg.h, math_ceil(max_abs_y * 2.0)))

    local prev_target = (raw_type(obj.getoption) == "function" and obj.getoption("drawtarget")) or "framebuffer"
    local ok_draw, err_draw = pcall(function()
        obj.setoption("drawtarget", "tempbuffer", out_w, out_h)
        obj.clearbuffer("tempbuffer", out_w, out_h)
        for i = 1, n do
            local st = states[i]
            if st.alpha > 0.001 and st.zoom > 0.001 then
                if upload_unit_tile(obj, seg, units[i], "object", false) then
                    obj.ox, obj.oy, obj.oz = 0.0, 0.0, 0.0
                    obj.cx, obj.cy = st.cx, st.cy
                    if has_cz then obj.cz = st.cz end
                    obj.rx, obj.ry, obj.rz = 0.0, 0.0, 0.0
                    obj.sx, obj.sy = st.sx, st.sy
                    if has_sz then obj.sz = 1.0 end
                    obj.zoom, obj.alpha = 1.0, 1.0
                    obj.draw(st.ox, st.oy, st.oz, st.zoom, st.alpha, st.rx, st.ry, st.rz)
                end
            end
        end
        obj.copybuffer("object", "tempbuffer")
    end)
    pcall(obj.setoption, "drawtarget", prev_target)
    restore_parent()
    if not ok_draw then
        error(err_draw, 0)
    end
    -- Nested individual text cannot create another host multiobject. Keep the
    -- exact masked tiles and per-unit poses until the following rigid effect.
    if bridge then
        local rec = describe(true)
        if rec then
            rec.states, rec.w, rec.h = states, out_w, out_h
            bridge.rigid_layout = rec
        end
    end
    return true
end

return U

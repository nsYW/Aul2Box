-- aul2_time_delay.lua — Aul2Box Unified Core Engine (Track 4)
-- Provides TimeDelayCore, ModulatorBus (Slot 1..16), and Scene3DBus.
-- Strict zero-global-leak module: only accesses _G._AUL2_BUS for shared runtime state.

local raw_type   = _G.type
local math_abs   = math.abs
local math_atan2 = math.atan2
local math_ceil  = math.ceil
local math_cos   = math.cos
local math_exp   = math.exp
local math_floor = math.floor
local math_huge  = math.huge
local math_max   = math.max
local math_min   = math.min
local math_pi    = math.pi
local math_sin   = math.sin
local math_sqrt  = math.sqrt
local str_byte   = string.byte
local str_format = string.format
local pairs      = pairs
local pcall      = pcall
local tonumber   = tonumber
local tostring   = tostring

local TWO_PI  = 2.0 * math_pi
local DEG2RAD = math_pi / 180.0
local RAD2DEG = 180.0 / math_pi

-- ============================================================================
-- Internal NaN-safe helpers & lazy aul2box bridge
-- ============================================================================

local function is_finite(x)
    return raw_type(x) == "number" and x == x and x ~= math_huge and x ~= -math_huge
end

local function safe_num(x, def)
    if raw_type(x) == "boolean" then return x and 1.0 or 0.0 end
    if is_finite(x) then return x end
    return def or 0.0
end

local function clamp(x, lo, hi, def)
    local v = safe_num(x, def ~= nil and def or lo)
    if v < lo then return lo end
    if v > hi then return hi end
    return v
end

local function sat01(x)
    if not is_finite(x) then return 0.0 end
    if x <= 0.0 then return 0.0 end
    if x >= 1.0 then return 1.0 end
    return x
end

local function lerp(a, b, t)
    return a + (b - a) * t
end

local function smoothstep01(t)
    local u = sat01(t)
    return u * u * (3.0 - 2.0 * u)
end

local function ensure_bus()
    local bus = _G._AUL2_BUS
    if raw_type(bus) ~= "table" then
        bus = {}
        _G._AUL2_BUS = bus
    end
    return bus
end

local function get_aul2box()
    local loaded = package and package.loaded
    local B = loaded and loaded.aul2box
    if raw_type(B) == "table" then return B end
    local ok, mod = pcall(require, "aul2box")
    if ok and raw_type(mod) == "table" then return mod end
    return nil
end

local function get_gfx_module(obj)
    local B = get_aul2box()
    if B and B.render and raw_type(B.render.module) == "function" then
        local ok, m = pcall(B.render.module, obj, "gfx")
        if ok and raw_type(m) == "table" then return m end
    end
    if raw_type(obj) == "table" and raw_type(obj.module) == "function" then
        local ok, m = pcall(obj.module, "GfxCore_GPU")
        if ok and raw_type(m) == "table" then return m end
    end
    return nil
end

local function submit_gfx_token(obj, gfx, token)
    if not is_finite(token) or token <= 0 or token > 2147483647 then return false end
    local B = get_aul2box()
    if B and B.render and raw_type(B.render.submit) == "function" then
        return B.render.submit(obj, "gfx", gfx, token)
    end
    if raw_type(obj) ~= "table" or raw_type(obj.effect) ~= "function" then return false end
    local ok = pcall(obj.effect, "GfxCore::Dispatch", "token", token, "token_str", tostring(token))
    if not ok then return false end
    if raw_type(gfx.dispatch_status) == "function" then
        local ok_s, st = pcall(gfx.dispatch_status, token)
        return ok_s and (st == 1 or st == true)
    end
    return true
end

local function hash_key_hex(key)
    local s = tostring(key or "default")
    -- Bit-exact 32-bit FNV-1a in IEEE-754 double (all intermediates < 2^41)
    local h = 2166136261
    for i = 1, #s do
        local c = str_byte(s, i)
        local a, b, r, p = h, c, 0, 1
        for _ = 1, 8 do
            local ra = a % 2
            local rb = b % 2
            if ra ~= rb then r = r + p end
            a = (a - ra) * 0.5
            b = (b - rb) * 0.5
            p = p * 2
        end
        h = r + a * 256
        local lo = h % 65536
        local hi = (h - lo) / 65536
        h = (lo * 16777619 + ((hi * 16777619) % 65536) * 65536) % 4294967296
    end
    return str_format("%08x", h)
end

local function hash01(i, salt, seed)
    local x = math_sin(i * 127.1 + salt * 311.7 + seed * 74.7) * 43758.5453123
    return x - math_floor(x)
end

-- Exact closed-form 2nd-order linear spring step response (y(t), dy/dt(t))
-- 100% deterministic for any arbitrary t >= 0 (scrub/jump-proof).
local function eval_spring_closed_form(t, x0, v0, target, omega, zeta)
    local B = get_aul2box()
    if B and raw_type(B.spring_eval) == "function" then
        local ok, y, yd = pcall(B.spring_eval, t, x0, v0, target, omega, zeta)
        if ok and is_finite(y) then
            return y, is_finite(yd) and yd or 0.0
        end
    end
    t = clamp(t, 0.0, 1e6, 0.0)
    if t <= 0.0 then return x0, v0 end
    local w0 = math_max(safe_num(omega, 12.0), 1e-4)
    local z  = math_max(safe_num(zeta, 0.5), 1e-4)
    local dx = x0 - target
    if z < 0.9995 then
        local wd = w0 * math_sqrt(1.0 - z * z)
        local e  = math_exp(-z * w0 * t)
        local c  = math_cos(wd * t)
        local s  = math_sin(wd * t)
        local a  = dx
        local b  = (v0 + z * w0 * dx) / wd
        local y  = target + e * (a * c + b * s)
        local yd = e * ((b * wd - a * z * w0) * c - (a * wd + b * z * w0) * s)
        return y, yd
    elseif z <= 1.0005 then
        local e  = math_exp(-w0 * t)
        local a  = dx
        local b  = v0 + w0 * dx
        local y  = target + e * (a + b * t)
        local yd = e * (b - w0 * (a + b * t))
        return y, yd
    else
        local sr = math_sqrt(z * z - 1.0)
        local r1 = -w0 * (z - sr)
        local r2 = -w0 * (z + sr)
        local denom = r1 - r2
        local c1 = (v0 - r2 * dx) / denom
        local c2 = dx - c1
        local e1 = math_exp(r1 * t)
        local e2 = math_exp(r2 * t)
        return target + c1 * e1 + c2 * e2, c1 * r1 * e1 + c2 * r2 * e2
    end
end

local function hex_to_rgb01(col)
    local c = math_floor(clamp(tonumber(col), 0, 16777215, 0xffffff))
    return (math_floor(c / 65536) % 256) / 255.0,
           (math_floor(c / 256) % 256) / 255.0,
           (c % 256) / 255.0
end

local function safe_obj_dims(obj)
    if raw_type(obj) ~= "table" then return 0, 0 end
    local w = safe_num(obj.w, 0)
    local h = safe_num(obj.h, 0)
    if (w < 1 or h < 1) and raw_type(obj.getpixel) == "function" then
        local ok, gw, gh = pcall(obj.getpixel)
        if ok and is_finite(gw) and is_finite(gh) then
            w, h = gw, gh
        end
    end
    return math_floor(clamp(w, 0, 16384, 0)), math_floor(clamp(h, 0, 16384, 0))
end

-- ============================================================================
-- 1. TimeDelayCore — GPU VRAM Ring + Deterministic Hybrid Fetch + Stagger/Spring
-- ============================================================================

local TimeDelayCore = {}

local RING_MAX_KEYS   = 16
local RING_MAX_FRAMES = 64

local function get_ring_store()
    local bus = ensure_bus()
    local store = bus.time_delay_ring
    if raw_type(store) ~= "table" then
        store = { entries = {}, seq = 0 }
        bus.time_delay_ring = store
    end
    if raw_type(store.entries) ~= "table" then store.entries = {} end
    if not is_finite(store.seq) then store.seq = 0 end
    return store
end

local function evict_ring_store(store, keep_key)
    local entries = store.entries
    local cnt = 0
    local oldest_k, oldest_seq = nil, math_huge
    for k, st in pairs(entries) do
        if raw_type(st) == "table" then
            cnt = cnt + 1
            if k ~= keep_key then
                local sq = safe_num(st.seq, 0)
                if sq < oldest_seq then
                    oldest_seq = sq
                    oldest_k = k
                end
            end
        else
            entries[k] = nil
        end
    end
    if cnt > RING_MAX_KEYS and oldest_k ~= nil then
        entries[oldest_k] = nil
    end
end

function TimeDelayCore.has_gpu_ring(obj)
    if raw_type(obj) ~= "table" or raw_type(obj.effect) ~= "function" then return false end
    local gfx = get_gfx_module(obj)
    return raw_type(gfx) == "table"
        and raw_type(gfx.prepare_history_push) == "function"
        and raw_type(gfx.prepare_history_fetch) == "function"
        and raw_type(gfx.history_has) == "function"
        and raw_type(gfx.dispatch_status) == "function"
end

function TimeDelayCore.push_frame(obj, key, frame_idx, max_frames, src_buf)
    if raw_type(obj) ~= "table" then return false, "invalid_obj" end
    local key_str = tostring(key or "default")
    local fidx = math_floor(safe_num(frame_idx, safe_num(obj.frame, 0)) + 0.5)
    if fidx < 0 then return false, "invalid_frame" end
    local cap = math_floor(clamp(max_frames, 1, RING_MAX_FRAMES, 32))
    local source = src_buf or "object"

    -- Fast Path 1: GfxCore zero-CPU-readback VRAM History Ring
    if source == "object" and TimeDelayCore.has_gpu_ring(obj) then
        local gfx = get_gfx_module(obj)
        local ok_p, tok = pcall(gfx.prepare_history_push, key_str, fidx, cap)
        if ok_p and submit_gfx_token(obj, gfx, tok) then
            return true, "gfxcore"
        end
    end

    -- Fast Path 2: AviUtl2 GPU cache: ring (zero CPU getpixeldata/putpixeldata readback)
    if raw_type(obj.copybuffer) ~= "function" then return false, "no_copybuffer" end
    local w, h = safe_obj_dims(obj)
    if w < 1 or h < 1 then return false, "invalid_dims" end

    local store = get_ring_store()
    store.seq = store.seq + 1
    local st = store.entries[key_str]
    if raw_type(st) ~= "table" or st.w ~= w or st.h ~= h or st.max_frames ~= cap then
        st = {
            hash       = hash_key_hex(key_str),
            w          = w,
            h          = h,
            max_frames = cap,
            slots      = {},
            seq        = store.seq,
        }
        store.entries[key_str] = st
        evict_ring_store(store, key_str)
    else
        st.seq = store.seq
    end

    local slot = fidx % cap
    local slot_buf = "cache:__aul2_td_ring_" .. st.hash .. "_" .. tostring(slot)
    local ok_c, res = pcall(obj.copybuffer, slot_buf, source)
    if ok_c and res ~= false then
        st.slots[slot] = fidx
        return true, "cache"
    end
    return false, "copy_failed"
end

function TimeDelayCore.has_frame(obj, key, target_frame)
    if raw_type(obj) ~= "table" then return false end
    local key_str = tostring(key or "default")
    local tf = math_floor(safe_num(target_frame, -1) + 0.5)
    if tf < 0 then return false end
    local w, h = safe_obj_dims(obj)

    if TimeDelayCore.has_gpu_ring(obj) then
        local gfx = get_gfx_module(obj)
        local ok_h, hit = pcall(gfx.history_has, key_str, tf, w, h)
        if ok_h and hit == true then return true end
    end

    local store = get_ring_store()
    local st = store.entries[key_str]
    if raw_type(st) == "table" and st.w == w and st.h == h and st.max_frames > 0 then
        local slot = tf % st.max_frames
        if st.slots[slot] == tf then return true end
    end
    return false
end

function TimeDelayCore.fetch_frame(obj, key, target_frame, out_cache_name, opts)
    if raw_type(obj) ~= "table" then return nil, "invalid_obj" end
    local o = raw_type(opts) == "table" and opts or nil
    local key_str = tostring(key or "default")
    local tf = math_floor(safe_num(target_frame, -1) + 0.5)
    if tf < 0 then return nil, "invalid_frame" end
    local dst_buf = (raw_type(out_cache_name) == "string" and out_cache_name ~= "") and out_cache_name or nil
    local preserve_obj = (o and o.preserve_object == true)

    -- 1. Deterministic video-clip direct decode (100% jump/scrub-proof!)
    if not (o and o.skip_movie == true) and raw_type(obj.getvalue) == "function" and raw_type(obj.load) == "function" then
        local ok_f, file = pcall(obj.getvalue, "動画ファイル", "ファイル")
        if ok_f and raw_type(file) == "string" and file ~= "" then
            local fps = clamp(obj.framerate, 1.0, 240.0, 60.0)
            local max_f = math_max(0, math_floor(safe_num(obj.totalframe, 1)) - 1)
            local finish = max_f / fps
            local when = (o and is_finite(o.when)) and clamp(o.when, 0.0, finish, 0.0) or clamp(tf / fps, 0.0, finish, 0.0)
            local ok_pos, pos = pcall(obj.getvalue, "動画ファイル", "再生位置", when, 0)
            pos = (ok_pos and is_finite(pos) and pos >= 0.0 and pos < 1e8) and pos or when

            local saved_obj = nil
            if preserve_obj and dst_buf and dst_buf ~= "object" and raw_type(obj.copybuffer) == "function" then
                saved_obj = "cache:__aul2_td_save_obj"
                if obj.copybuffer(saved_obj, "object") == false then saved_obj = nil end
            end

            local ok_l, dur = pcall(obj.load, "movie", file, pos)
            local loaded_ok = ok_l and is_finite(dur) and dur ~= 0 and safe_num(obj.w, 0) >= 1 and safe_num(obj.h, 0) >= 1
            if loaded_ok then
                local result_buf = "object"
                if dst_buf and dst_buf ~= "object" and raw_type(obj.copybuffer) == "function" then
                    if obj.copybuffer(dst_buf, "object") ~= false then
                        result_buf = dst_buf
                    else
                        loaded_ok = false
                    end
                end
                if saved_obj then pcall(obj.copybuffer, "object", saved_obj) end
                if loaded_ok then return result_buf, "movie" end
            elseif saved_obj then
                pcall(obj.copybuffer, "object", saved_obj)
            end
        end
    end

    local w, h = safe_obj_dims(obj)

    -- 2. GfxCore zero-CPU-readback VRAM History Ring
    if TimeDelayCore.has_gpu_ring(obj) then
        local gfx = get_gfx_module(obj)
        local ok_h, hit = pcall(gfx.history_has, key_str, tf, w, h)
        if ok_h and hit == true then
            local saved_obj = nil
            if preserve_obj and dst_buf and dst_buf ~= "object" and raw_type(obj.copybuffer) == "function" then
                saved_obj = "cache:__aul2_td_save_obj"
                if obj.copybuffer(saved_obj, "object") == false then saved_obj = nil end
            end
            local ok_f, tok = pcall(gfx.prepare_history_fetch, key_str, tf)
            local fetched = ok_f and submit_gfx_token(obj, gfx, tok)
            if fetched then
                local result_buf = "object"
                if dst_buf and dst_buf ~= "object" and raw_type(obj.copybuffer) == "function" then
                    if obj.copybuffer(dst_buf, "object") ~= false then
                        result_buf = dst_buf
                    else
                        fetched = false
                    end
                end
                if saved_obj then pcall(obj.copybuffer, "object", saved_obj) end
                if fetched then return result_buf, "gfxcore" end
            elseif saved_obj then
                pcall(obj.copybuffer, "object", saved_obj)
            end
        end
    end

    -- 3. AviUtl2 GPU cache: ring buffer
    local store = get_ring_store()
    local st = store.entries[key_str]
    if raw_type(st) == "table" and st.w == w and st.h == h and st.max_frames > 0 then
        local slot = tf % st.max_frames
        if st.slots[slot] == tf then
            store.seq = store.seq + 1
            st.seq = store.seq
            local slot_buf = "cache:__aul2_td_ring_" .. st.hash .. "_" .. tostring(slot)
            if dst_buf and dst_buf ~= slot_buf and raw_type(obj.copybuffer) == "function" then
                local ok_c, res = pcall(obj.copybuffer, dst_buf, slot_buf)
                if ok_c and res ~= false then return dst_buf, "cache" end
                return nil, "copy_failed"
            end
            return slot_buf, "cache"
        end
    end

    return nil, "miss"
end

-- Standalone fallback for spatial/shuffle ordering modes 6..13 when aul2box.piece_order is unavailable
local function eval_order_u(obj, ord, idx, total, seed, cfg)
    if total <= 1 then return 0.0 end
    local lin = idx / (total - 1)
    if ord == 0 then
        return lin
    elseif ord == 1 then
        return 1.0 - lin
    elseif ord == 2 then
        return math_abs(lin - 0.5) * 2.0
    elseif ord == 3 then
        return 1.0 - math_abs(lin - 0.5) * 2.0
    elseif ord == 4 then
        return hash01(idx + 1, 17, seed)
    elseif ord == 5 then
        return (idx % 2 == 0) and (lin * 0.5) or (0.5 + lin * 0.5)
    elseif ord == 13 then
        return 0.0
    end

    local B = get_aul2box()
    if B and raw_type(B.piece_order) == "function" and raw_type(obj) == "table" then
        local ok, u = pcall(B.piece_order, obj, ord, idx, total, seed)
        if ok and is_finite(u) then return sat01(u) end
    end

    -- Pure mathematical fallback for modes 6..12
    local cols = math_max(1, math_floor(safe_num(cfg and cfg.cols, math_ceil(math_sqrt(total)))))
    local rows = math_max(1, math_floor(safe_num(cfg and cfg.rows, math_ceil(total / cols))))
    local col = idx % cols
    local row = math_floor(idx / cols)
    local nx = (cols > 1) and (col / (cols - 1)) or 0.5
    local ny = (rows > 1) and (row / (rows - 1)) or 0.5
    if ord == 6 then
        return nx
    elseif ord == 7 then
        return ny
    elseif ord == 8 then
        return math_abs(nx - 0.5) * 2.0
    elseif ord == 9 then
        return math_abs(ny - 0.5) * 2.0
    elseif ord == 10 then
        local dx, dy = nx - 0.5, ny - 0.5
        return sat01(math_sqrt(dx * dx + dy * dy) * 1.41421356237)
    elseif ord == 11 then
        return sat01((nx + ny) * 0.5)
    elseif ord == 12 then
        -- Deterministic permutation via modular coprime stride + hash tie-break
        local n = total
        local step = math_max(1, math_floor(n * 0.61803398875))
        local function gcd(a, b)
            while b ~= 0 do a, b = b, a % b end
            return a
        end
        while gcd(step, n) ~= 1 do step = step + 1 end
        local perm_idx = ((idx + math_abs(math_floor(seed))) * step) % n
        return perm_idx / (n - 1)
    end
    return lin
end

local function resolve_field93_weight(cfg,o,i,n)
    if is_finite(cfg.field_weight) then
        return clamp(cfg.field_weight, 0.0, 4.0, 1.0)
    end
    local w
    if is_finite(cfg.field_slot) and cfg.field_slot>0 then
        local B=get_aul2box()
        if not (o and B and B.bus and B.bus.field_weight) then return nil end
        local rec=B.bus.effect_field(o,cfg.field_slot)
        w=B.bus.field_weight(o,rec,cfg.pos_x,cfg.pos_y,cfg.pos_z,i+1,n)
        if w==nil then return nil end
        w=sat01(math_abs(w))
    elseif is_finite(cfg.pos_x) and is_finite(cfg.pos_y) and safe_num(cfg.field_radius,0)>1e-4 then
        -- Explicit local radius is the legacy centre-out order.
        local dx=cfg.pos_x-safe_num(cfg.field_cx,0)
        local dy=cfg.pos_y-safe_num(cfg.field_cy,0)
        local dz=safe_num(cfg.pos_z,0)-safe_num(cfg.field_cz,0)
        w=sat01(math_sqrt(dx*dx+dy*dy+dz*dz)/cfg.field_radius)
    else
        return nil
    end
    if cfg.field_invert==true or cfg.field_invert==1 then w=1-w end
    return w
end

function TimeDelayCore.eval_stagger(obj, idx, total, cfg)
    local c = raw_type(cfg) == "table" and cfg or {}
    local o = raw_type(obj) == "table" and obj or nil

    local i = math_floor(clamp(idx ~= nil and idx or (o and o.index or 0), 0, 1000000, 0))
    local n = math_max(1, math_floor(clamp(total ~= nil and total or (o and o.num or 1), 1, 1000000, 1)))
    local fps = clamp(c.fps or (o and o.framerate), 1.0, 240.0, 60.0)
    local total_t = math_max(1e-4, clamp(c.duration or c.total_t or (o and o.totaltime), 1e-4, 1e6, 1.0))
    local t_now = clamp(c.time ~= nil and c.time or (o and o.time), 0.0, total_t,
                        (o and safe_num(o.frame, 0) / fps) or 0.0)

    local ord    = math_floor(clamp(c.order ~= nil and c.order or c.dm_order, 0, 13, 0))
    local rev    = (safe_num(c.reverse ~= nil and c.reverse or c.dm_rev, 0) >= 0.5)
    local comp   = (safe_num(c.compensate ~= nil and c.compensate or c.dm_comp, 1) >= 0.5)
    local seed   = math_floor(clamp(c.seed ~= nil and c.seed or c.dm_seed, -99999, 99999, 1))
    local span_m = math_floor(clamp(c.span_mode ~= nil and c.span_mode or c.dm_span, 0, 1, 0))
    local d_ms   = clamp(c.delay_ms ~= nil and c.delay_ms or c.dm_delay, -5000.0, 5000.0, 60.0)
    local r_ms   = clamp(c.rand_ms ~= nil and c.rand_ms or c.dm_rand, 0.0, 2000.0, 0.0)
    local wob_ms = clamp(c.wobble_ms ~= nil and c.wobble_ms or c.dm_wob, 0.0, 2000.0, 0.0)
    local wper   = math_max(0.05, clamp(c.wobble_period ~= nil and c.wobble_period or c.dm_wper, 0.05, 60.0, 1.2))

    local u_ord = eval_order_u(o, ord, i, n, seed, c)
    local fw = resolve_field93_weight(c,o,i,n)
    if fw ~= nil then
        local fmix = clamp(c.field_mix, 0.0, 1.0, 1.0)
        if c.field_mode == "replace" or c.field_mode == 0 or ord == 13 then
            u_ord = lerp(u_ord, sat01(fw), fmix)
        else
            u_ord = lerp(u_ord, clamp(u_ord * fw, 0.0, 1.0, u_ord), fmix)
        end
    end

    if rev then u_ord = 1.0 - u_ord end
    local span_n = math_max(0, n - 1)
    if span_m == 1 then
        local tot_s = clamp(c.total_delay ~= nil and c.total_delay or c.dm_total, -60.0, 60.0, 0.6)
        d_ms = (tot_s * 1000.0) / math_max(1, span_n)
    end

    local step_sec = d_ms * 0.001
    local rand_sec = (r_ms * 0.001) * hash01(i + 1, 31, seed)
    local wob_sec  = (wob_ms * 0.001) * math_sin((t_now / wper) * TWO_PI + hash01(i + 1, 47, seed) * TWO_PI)
    local max_span = math_abs(step_sec) * span_n + (r_ms * 0.001)
    local offset_s = step_sec * span_n * u_ord + ((step_sec >= 0.0) and rand_sec or -rand_sec)

    if span_m == 1 and comp and max_span + (1.0 / fps) >= total_t then
        local limit = math_max(0.0, total_t - 1.0 / fps)
        offset_s = offset_s * limit / math_max(1e-6, max_span)
        max_span = limit
    end

    local t_eval
    if comp and max_span > 1e-5 and total_t > max_span + 1e-4 then
        local scale_t = total_t / math_max(total_t - max_span, 1e-4)
        if step_sec >= 0.0 then
            t_eval = (t_now - offset_s) * scale_t + wob_sec
        else
            t_eval = (t_now - (max_span + offset_s)) * scale_t + wob_sec
        end
    else
        t_eval = t_now - offset_s + wob_sec
    end
    t_eval = clamp(t_eval, 0.0, total_t, 0.0)

    local prog = sat01(t_eval / total_t)
    if raw_type(c.ease) == "function" then
        local ok_e, ep = pcall(c.ease, prog)
        if ok_e and is_finite(ep) then prog = clamp(ep, -2.0, 3.0, prog) end
    elseif raw_type(c.ease) == "table" then
        local B = get_aul2box()
        if B and raw_type(B.motion_ease) == "function" then
            local e = c.ease
            local ok_e, ep = pcall(B.motion_ease, o, prog, e.mode or 1, e.id or 12, e.slot or 1, e.x1, e.y1, e.x2, e.y2)
            if ok_e and is_finite(ep) then prog = clamp(ep, -2.0, 3.0, prog) end
        end
    end
    t_eval = total_t * sat01(prog)

    -- Analytical 2nd-order damped spring lag (100% jump-safe closed-form response)
    local spr_amt = clamp(c.spring ~= nil and c.spring or c.dm_spr, 0.0, 100.0, 0.0)
    local spr_val, spr_vel = prog, 0.0
    if spr_amt > 1e-4 or is_finite(c.spring_omega) then
        local spr_u = (spr_amt > 1.0) and (spr_amt * 0.01) or spr_amt
        local omega = clamp(c.spring_omega, 0.5, 100.0, 10.0 + 16.0 * spr_u)
        local zeta  = clamp(c.spring_zeta, 0.04, 3.0, 0.82 - 0.62 * sat01(spr_u))
        local dt_s  = math_max(0.0, t_now - offset_s)
        local target = safe_num(c.spring_target, 1.0)
        local start_v = safe_num(c.spring_start, 0.0)
        local y, yd = eval_spring_closed_form(dt_s, start_v, 0.0, target, omega, zeta)
        spr_val, spr_vel = y, yd
    end

    return {
        u_ord        = u_ord,
        delay_sec    = offset_s,
        t_eval       = t_eval,
        progress     = prog,
        spring_val   = spr_val,
        spring_vel   = spr_vel,
        field_weight = fw,
    }
end

-- ============================================================================
-- 2. ModulatorBus — Shared Slot 1..16 LFO / Wiggle / Audio / Ease / Spring
-- ============================================================================

local ModulatorBus = {}

local function get_mod_store()
    local bus = ensure_bus()
    local mods = bus.modulators
    if raw_type(mods) ~= "table" then
        mods = {}
        bus.modulators = mods
    end
    return mods
end

local function catmull_rom(p0, p1, p2, p3, t)
    local t2 = t * t
    local t3 = t2 * t
    return 0.5 * (
        (2.0 * p1)
        + (-p0 + p2) * t
        + (2.0 * p0 - 5.0 * p1 + 4.0 * p2 - p3) * t2
        + (-p0 + 3.0 * p1 - 3.0 * p2 + p3) * t3
    )
end

local function sample_audio_level(obj, band)
    local b = math_floor(clamp(band, 1, 13, 5))
    local B = get_aul2box()
    if B and raw_type(B.frame_audio_level) == "function" then
        local ok, lvl = pcall(B.frame_audio_level, obj, b)
        if ok and is_finite(lvl) then return sat01(lvl) end
    end
    if B and raw_type(B.media_audio) == "function" then
        local ok, m = pcall(B.media_audio, obj)
        if ok and raw_type(m) == "table" then
            local v = m.beat or m.energy or m.rms or m.low or 0.0
            if is_finite(v) then return sat01(v) end
        end
    end
    if raw_type(obj) == "table" and raw_type(obj.getaudio) == "function" then
        local buf = {}
        local ok_a, n_got = pcall(obj.getaudio, buf, "audiobuffer", "spectrum", 32)
        if ok_a and is_finite(n_got) and n_got > 0 then
            local n = math_min(math_floor(n_got), 32)
            local i0, i1 = 1, n
            if b == 2 or b == 6 then i0, i1 = 1, math_max(1, math_floor(n * 0.25))
            elseif b == 3 or b == 7 then i0, i1 = math_max(1, math_floor(n * 0.25)), math_max(1, math_floor(n * 0.65))
            elseif b == 4 or b == 8 then i0, i1 = math_max(1, math_floor(n * 0.65)), n end
            local acc, cnt = 0.0, 0
            for i = i0, i1 do
                local v = tonumber(buf[i]) or 0.0
                if is_finite(v) and v > 0.0 then acc = acc + v end
                cnt = cnt + 1
            end
            if cnt > 0 then return sat01((acc / cnt) / 2200.0) end
        end
    end
    return 0.0
end

function ModulatorBus.publish(obj, slot, cfg)
    local sl = math_floor(clamp(slot, 1, 16, 1))
    local c = raw_type(cfg) == "table" and cfg or {}
    local o = raw_type(obj) == "table" and obj or nil

    local fps = clamp(c.fps or (o and o.framerate), 1.0, 240.0, 60.0)
    local frame = math_floor(clamp(c.frame ~= nil and c.frame or (o and o.frame), 0, 1e7, 0))
    local t_now = clamp(c.time ~= nil and c.time or (o and o.time), 0.0, 1e6, frame / fps)
    local total_t = math_max(1e-4, clamp(c.total_t or (o and o.totaltime), 1e-4, 1e6, 1.0))

    local mode   = math_floor(clamp(c.mode, 0, 4, 0))
    local wave   = math_floor(clamp(c.wave, 0, 3, 0))
    local freq   = clamp(c.freq, 0.001, 60.0, 1.0)
    local phase  = safe_num(c.phase, 0.0) -- degrees
    local phase_u = phase / 360.0
    local amp    = clamp(c.amp, 0.0, 10.0, 1.0)
    local offset = clamp(c.offset ~= nil and c.offset or c.bias, -2.0, 2.0, 0.0)
    local seed   = math_floor(clamp(c.seed, -99999, 99999, 1))
    local invert = (safe_num(c.invert, 0) >= 0.5)

    local raw_bi  = 0.0
    local raw_uni = 0.5

    if mode == 0 then
        -- LFO: 0=Sine, 1=Triangle, 2=Sawtooth, 3=Square
        local p = (t_now * freq + phase_u) % 1.0
        if p < 0.0 then p = p + 1.0 end
        if wave == 0 then
            raw_bi = math_sin(p * TWO_PI)
        elseif wave == 1 then
            raw_bi = 1.0 - 4.0 * math_abs(((p + 0.25) % 1.0) - 0.5)
        elseif wave == 2 then
            raw_bi = p * 2.0 - 1.0
        else
            local duty = clamp(c.duty, 0.05, 0.95, 0.5)
            raw_bi = (p < duty) and 1.0 or -1.0
        end
        raw_uni = raw_bi * 0.5 + 0.5
    elseif mode == 1 then
        -- Smooth Wiggle: C1-smooth Catmull-Rom random lattice (100% scrub-safe)
        local u = t_now * freq + phase_u * 4.0
        local k = math_floor(u)
        local f = u - k
        local p0 = hash01(k - 1, 13, seed) * 2.0 - 1.0
        local p1 = hash01(k,     13, seed) * 2.0 - 1.0
        local p2 = hash01(k + 1, 13, seed) * 2.0 - 1.0
        local p3 = hash01(k + 2, 13, seed) * 2.0 - 1.0
        raw_bi  = clamp(catmull_rom(p0, p1, p2, p3, f), -1.0, 1.0, 0.0)
        raw_uni = raw_bi * 0.5 + 0.5
    elseif mode == 2 then
        -- AudioKit Beat/Band Envelope
        raw_uni = sample_audio_level(o, c.band or 5)
        raw_bi  = raw_uni * 2.0 - 1.0
    elseif mode == 3 then
        -- Easing Curve Progress
        local loop_m = math_floor(clamp(c.loop_mode, 0, 2, 1))
        local u_raw
        if loop_m == 0 then
            u_raw = sat01((t_now / total_t) + phase_u)
        elseif loop_m == 1 then
            u_raw = (t_now * freq + phase_u) % 1.0
            if u_raw < 0.0 then u_raw = u_raw + 1.0 end
        else
            local cyc = (t_now * freq + phase_u) % 2.0
            if cyc < 0.0 then cyc = cyc + 2.0 end
            u_raw = (cyc <= 1.0) and cyc or (2.0 - cyc)
        end
        local B = get_aul2box()
        if B and raw_type(B.motion_ease) == "function" then
            local em = math_floor(clamp(c.ease_mode, 1, 3, 1))
            local eid = math_floor(clamp(c.ease_id, 0, 50, 12))
            local esl = math_floor(clamp(c.ease_slot, 1, 16, 1))
            local ok_e, ev = pcall(B.motion_ease, o, u_raw, em, eid, esl, c.ease_x1, c.ease_y1, c.ease_x2, c.ease_y2)
            raw_uni = (ok_e and is_finite(ev)) and ev or smoothstep01(u_raw)
        else
            raw_uni = smoothstep01(u_raw)
        end
        raw_bi = clamp(raw_uni * 2.0 - 1.0, -2.0, 2.0, 0.0)
    else
        -- Mode 4: Spring Follower (analytical 2nd-order spring response, 100% scrub-safe)
        local omega = clamp(c.spring_omega, 0.5, 60.0, 12.0)
        local zeta  = clamp(c.spring_zeta, 0.05, 2.5, 0.35)
        local period = 1.0 / math_max(freq, 0.01)
        local t_shift = math_max(0.0, t_now + phase_u * period)
        local cycle_idx = math_floor(t_shift / period)
        local t_local = t_shift - cycle_idx * period
        local start_v = (cycle_idx % 2 == 0) and 0.0 or 1.0
        local target_v = 1.0 - start_v
        local y = eval_spring_closed_form(t_local, start_v, 0.0, target_v, omega, zeta)
        raw_uni = y
        raw_bi  = y * 2.0 - 1.0
    end

    if invert then
        raw_uni = 1.0 - raw_uni
        raw_bi  = -raw_bi
    end

    local val01 = raw_uni * amp + offset
    local bipolar = raw_bi * amp + offset
    if c.clamp_output ~= false then
        val01 = sat01(val01)
        bipolar = clamp(bipolar, -1.0, 1.0, 0.0)
    end

    local rec = {
        slot        = sl,
        mode        = mode,
        val01       = val01,
        bipolar     = bipolar,
        raw01       = raw_uni,
        raw_bipolar = raw_bi,
        amp         = amp,
        offset      = offset,
        frame       = frame,
        time        = t_now,
        scene_id    = o and safe_num(o.scene_id, 0) or 0,
    }
    local B = get_aul2box()
    if o and B and B.bus and raw_type(B.bus.stamp_render) == "function" then
        B.bus.stamp_render(rec, o)
    end
    local mods = get_mod_store()
    mods[sl] = rec
    return rec
end

function ModulatorBus.get(slot, obj)
    local sl = math_floor(safe_num(slot, 0))
    if sl < 1 or sl > 16 then return nil end
    local bus = _G._AUL2_BUS
    local mods = raw_type(bus) == "table" and bus.modulators
    local rec = raw_type(mods) == "table" and mods[sl]
    if raw_type(rec) ~= "table" then return nil end
    if raw_type(obj) == "table" then
        if raw_type(rec.matches) == "function" then
            if not rec:matches(obj) then return nil end
        elseif rec.scene_id ~= nil and obj.scene_id ~= nil and rec.scene_id ~= obj.scene_id then
            return nil
        end
    end
    return rec
end

function ModulatorBus.eval(slot, default_val, opts)
    local o = raw_type(opts) == "table" and opts or nil
    local ctx_obj = (raw_type(default_val) == "table") and default_val or (o and o.obj) or nil
    local def_v = (raw_type(default_val) == "table") and 0.0 or safe_num(default_val, 0.0)
    local rec = ModulatorBus.get(slot, ctx_obj)
    if not rec then
        return def_v, 0.0, nil
    end
    local v = (o and o.bipolar == true) and safe_num(rec.bipolar, 0.0)
        or safe_num(rec.val01 ~= nil and rec.val01 or (rec.value ~= nil and rec.value or (rec.v ~= nil and rec.v or (rec.weight ~= nil and rec.weight or rec.w))), 0.0)
    if o and o.smooth then
        if o.bipolar == true then
            local u = smoothstep01(v * 0.5 + 0.5)
            v = u * 2.0 - 1.0
        else
            v = smoothstep01(v)
        end
    end
    if o and is_finite(o.min) and is_finite(o.max) then
        local u = (o.bipolar == true) and (v * 0.5 + 0.5) or v
        v = lerp(o.min, o.max, u)
    end
    return v, safe_num(rec.bipolar, 0.0), rec
end

-- ============================================================================
-- 3. Scene3DBus — Standardized Camera / 3D Lights / Mesh3D Scene & Depth Bridge
-- ============================================================================

local Scene3DBus = {}

function Scene3DBus.get_camera(obj)
    local cam = {
        active = false,
        x = 0.0, y = 0.0, z = -1024.0,
        tx = 0.0, ty = 0.0, tz = 0.0,
        rx = 0.0, ry = 0.0, rz = 0.0,
        ux = 0.0, uy = -1.0, uz = 0.0,
        focal = 1024.0,
        aspect = 16.0 / 9.0,
    }
    if raw_type(obj) ~= "table" then return cam end

    local sw = safe_num(obj.screen_w, 1920.0)
    local sh = safe_num(obj.screen_h, 1080.0)
    if sw > 0.0 and sh > 0.0 then cam.aspect = sw / sh end

    if raw_type(obj.getoption) == "function" then
        local ok_m, cmode = pcall(obj.getoption, "camera_mode")
        if ok_m and (cmode == 1 or cmode == true) then
            cam.active = true
        end
        local ok_p, cp = pcall(obj.getoption, "camera_param")
        if ok_p and raw_type(cp) == "table" then
            cam.x     = safe_num(cp.x,  cam.x)
            cam.y     = safe_num(cp.y,  cam.y)
            cam.z     = safe_num(cp.z,  cam.z)
            cam.tx    = safe_num(cp.tx, cam.tx)
            cam.ty    = safe_num(cp.ty, cam.ty)
            cam.tz    = safe_num(cp.tz, cam.tz)
            cam.ux    = safe_num(cp.ux, cam.ux)
            cam.uy    = safe_num(cp.uy, cam.uy)
            cam.uz    = safe_num(cp.uz, cam.uz)
            cam.rz    = safe_num(cp.rz, cam.rz)
            cam.focal = math_max(1.0, safe_num(cp.d, cam.focal))

            local dx = cam.tx - cam.x
            local dy = cam.ty - cam.y
            local dz = cam.tz - cam.z
            local horiz = math_sqrt(dx * dx + dz * dz)
            if horiz > 1e-6 or math_abs(dy) > 1e-6 then
                cam.ry = math_atan2(dx, dz) * RAD2DEG
                cam.rx = -math_atan2(dy, math_max(horiz, 1e-6)) * RAD2DEG
            end
        end
    end
    return cam
end

local function normalize_light(src)
    if raw_type(src) ~= "table" then return nil end
    local r = is_finite(src.r) and src.r or nil
    local g = is_finite(src.g) and src.g or nil
    local b = is_finite(src.b) and src.b or nil
    if r == nil or g == nil or b == nil then
        r, g, b = hex_to_rgb01(src.col or src.color or 0xffffff)
    end
    local dx = safe_num(src.dir_x ~= nil and src.dir_x or src.dx, 0.0)
    local dy = safe_num(src.dir_y ~= nil and src.dir_y or src.dy, 0.0)
    local dz = safe_num(src.dir_z ~= nil and src.dir_z or src.dz, 1.0)
    local dl = math_sqrt(dx * dx + dy * dy + dz * dz)
    if dl > 1e-6 then
        dx, dy, dz = dx / dl, dy / dl, dz / dl
    else
        dx, dy, dz = 0.0, 0.0, 1.0
    end
    return {
        x         = safe_num(src.x, 0.0),
        y         = safe_num(src.y, 0.0),
        z         = safe_num(src.z, -512.0),
        r         = clamp(r, 0.0, 64.0, 1.0),
        g         = clamp(g, 0.0, 64.0, 1.0),
        b         = clamp(b, 0.0, 64.0, 1.0),
        intensity = clamp(src.intensity, 0.0, 64.0, 1.0),
        kind      = math_floor(clamp(src.kind, 0, 3, 0)), -- 0=point, 1=directional, 2=spot, 3=ambient
        dir_x     = dx,
        dir_y     = dy,
        dir_z     = dz,
    }
end

function Scene3DBus.publish_light(slot, light_cfg)
    local sl = math_floor(clamp(slot, 1, 16, 1))
    local bus = ensure_bus()
    if raw_type(bus.lights3d) ~= "table" then bus.lights3d = {} end
    if light_cfg == nil then
        bus.lights3d[sl] = nil
        return nil
    end
    local norm = normalize_light(light_cfg)
    bus.lights3d[sl] = norm
    return norm
end

function Scene3DBus.get_lights()
    local out = {}
    local bus = _G._AUL2_BUS
    if raw_type(bus) ~= "table" then return out end
    local src = raw_type(bus.lights3d) == "table" and bus.lights3d
        or (raw_type(bus.scene3d) == "table" and raw_type(bus.scene3d.lights) == "table" and bus.scene3d.lights)
        or nil
    if not src then return out end

    -- Preserve deterministic slot order 1..16 while also supporting arbitrary array tables
    local n = 0
    for i = 1, 16 do
        local item = src[i]
        if raw_type(item) == "table" then
            local norm = normalize_light(item)
            if norm then
                n = n + 1
                out[n] = norm
            end
        end
    end
    return out
end

function Scene3DBus.query_mesh3d_scene(obj)
    local info = {
        has_scene   = false,
        has_depth   = false,
        near_z      = 1.0,
        far_z       = 10000.0,
        has_ibl     = false,
        light_count = 0,
    }
    local bus = _G._AUL2_BUS
    if raw_type(bus) == "table" then
        local m3 = raw_type(bus.mesh3d) == "table" and bus.mesh3d
            or (raw_type(bus.scene3d) == "table" and bus.scene3d)
            or nil
        if m3 then
            if m3.has_scene == true or m3.active == true or safe_num(m3.mesh_count, 0) > 0 then
                info.has_scene = true
            end
            if m3.has_depth == true or m3.depth_ready == true or safe_num(m3.has_depth, 0) >= 0.5 then
                info.has_depth = true
            end
            if m3.has_ibl == true or safe_num(m3.has_ibl, 0) >= 0.5 then
                info.has_ibl = true
            end
            if is_finite(m3.near_z) and m3.near_z > 0.0 then info.near_z = m3.near_z end
            if is_finite(m3.far_z) and m3.far_z > info.near_z then info.far_z = m3.far_z end
        end
        info.light_count = #Scene3DBus.get_lights()
    end

    if raw_type(obj) == "table" then
        local B = get_aul2box()
        local mod = nil
        if B and B.render and raw_type(B.render.module) == "function" then
            local ok_m, m = pcall(B.render.module, obj, "mesh3d")
            if ok_m and raw_type(m) == "table" then mod = m end
        elseif raw_type(obj.module) == "function" then
            local ok_m, m = pcall(obj.module, "Mesh3D")
            if ok_m and raw_type(m) == "table" then mod = m end
        end
        if mod and raw_type(mod.get_capabilities) == "function" then
            local ok_c, caps = pcall(mod.get_capabilities)
            if ok_c and raw_type(caps) == "table" then
                if safe_num(caps.active_scene, 0) > 0 or safe_num(caps.scene_meshes, 0) > 0 or safe_num(caps.has_scene, 0) > 0 then
                    info.has_scene = true
                end
                if safe_num(caps.has_depth, 0) > 0 or safe_num(caps.depth_valid, 0) > 0 then
                    info.has_depth = true
                end
                if safe_num(caps.has_ibl, 0) > 0 then
                    info.has_ibl = true
                end
                if is_finite(caps.near_z) and caps.near_z > 0.0 then info.near_z = caps.near_z end
                if is_finite(caps.far_z) and caps.far_z > info.near_z then info.far_z = caps.far_z end
            end
        end
    end

    return info
end

function Scene3DBus.project_point(cam, px, py, pz)
    if raw_type(cam) ~= "table" then return px, py, pz, 1.0 end
    local fx = cam.tx - cam.x
    local fy = cam.ty - cam.y
    local fz = cam.tz - cam.z
    local fl = math_sqrt(fx * fx + fy * fy + fz * fz)
    if fl <= 1e-6 then fx, fy, fz = 0.0, 0.0, 1.0 else fx, fy, fz = fx / fl, fy / fl, fz / fl end

    local ux, uy, uz = cam.ux or 0.0, cam.uy or -1.0, cam.uz or 0.0
    -- Right = Up x Forward (left-handed AviUtl2 screen coordinates: +X right, +Y down, +Z forward)
    local rx = uy * fz - uz * fy
    local ry = uz * fx - ux * fz
    local rz = ux * fy - uy * fx
    local rl = math_sqrt(rx * rx + ry * ry + rz * rz)
    if rl <= 1e-6 then rx, ry, rz = 1.0, 0.0, 0.0 else rx, ry, rz = rx / rl, ry / rl, rz / rl end

    -- Re-orthogonalize screen-down axis (+Y = Forward x Right)
    local dx_u = fy * rz - fz * ry
    local dy_u = fz * rx - fx * rz
    local dz_u = fx * ry - fy * rx

    local vx, vy, vz = px - cam.x, py - cam.y, pz - cam.z
    local cx = vx * rx + vy * ry + vz * rz
    local cy = vx * dx_u + vy * dy_u + vz * dz_u
    local cz = vx * fx + vy * fy + vz * fz
    local focal = math_max(1.0, safe_num(cam.focal, 1024.0))
    local scale = focal / math_max(cz, 1.0)
    return cx * scale, cy * scale, cz, scale
end

-- Publish delay_eval onto _G._AUL2_BUS so Cloner (Track 1) and other modules can reuse it automatically
do
    local bus = ensure_bus()
    bus.delay_eval = TimeDelayCore.eval_stagger
end

return {
    TimeDelayCore = TimeDelayCore,
    ModulatorBus  = ModulatorBus,
    Scene3DBus    = Scene3DBus,
}

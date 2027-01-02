-- aul2_mask_vector.lua — Aul2Box Unified Core Engine Track 2
-- Standalone zero-global-leak LuaJIT module providing:
--   1. MaskBus     (Slot 1..16 universal mask + JFA Euclidean SDF bus + drop-in Effect Mask)
--   2. VectorShape (Lossless parametric vector geometry + offset + AE Trim Paths + GPU render
--                   + dual MaskBus & PathBus/Trackline publishing)
--
-- Shared runtime bus: ONLY touches `_G._AUL2_BUS` (never leaks any other global!).

local raw_type   = _G.type
local pcall      = pcall
local tonumber   = tonumber
local tostring   = tostring
local math_abs   = math.abs
local math_atan2 = math.atan2
local math_ceil  = math.ceil
local math_cos   = math.cos
local math_floor = math.floor
local math_huge  = math.huge
local math_max   = math.max
local math_min   = math.min
local math_pi    = math.pi
local math_sin   = math.sin
local math_sqrt  = math.sqrt

local TWO_PI  = math_pi * 2.0
local DEG2RAD = math_pi / 180.0

local ok_tnew, tnew = pcall(require, "table.new")
if not ok_tnew or raw_type(tnew) ~= "function" then tnew = nil end

local function new_arr(n)
    return tnew and tnew(n, 0) or {}
end

local function safe_num(x, lo, hi, def)
    local v = tonumber(x)
    if not v or v ~= v or v == math_huge or v == -math_huge then
        return def
    end
    if lo ~= nil and v < lo then return lo end
    if hi ~= nil and v > hi then return hi end
    return v
end

local function safe_int(x, lo, hi, def)
    return math_floor(safe_num(x, lo, hi, def) + 0.5)
end

local function clamp(x, lo, hi)
    if not (x >= lo) then return lo end
    if not (x <= hi) then return hi end
    return x
end

local function hex_to_rgb(col)
    local c = tonumber(col)
    if not c or c ~= c or c == math_huge or c == -math_huge then c = 0xffffff end
    c = math_floor(c) % 16777216
    if c < 0 then c = c + 16777216 end
    return (math_floor(c / 65536) % 256) / 255.0,
           (math_floor(c / 256) % 256) / 255.0,
           (c % 256) / 255.0
end

local _cached_aul2box = false
local function get_aul2box()
    if _cached_aul2box ~= false then return _cached_aul2box end
    local loaded = package and package.loaded and package.loaded.aul2box
    if raw_type(loaded) == "table" then
        _cached_aul2box = loaded
        return loaded
    end
    local ok, mod = pcall(require, "aul2box")
    if ok and raw_type(mod) == "table" then
        _cached_aul2box = mod
        return mod
    end
    _cached_aul2box = nil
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

local function make_stamp(obj)
    if raw_type(obj) ~= "table" then return "0:0:0:0" end
    local sc = obj.scene_id or 0
    local fr = math_floor(obj.originframe or ((obj.frame_s or 0) + (obj.frame or 0)))
    local rid = 0
    local ref = 0
    if raw_type(obj.getinfo) == "function" then
        rid = obj.getinfo("rendering_id") or 0
        ref = (obj.getinfo("reference_frame") == true) and 1 or 0
    end
    return tostring(sc) .. ":" .. tostring(fr) .. ":" .. tostring(rid) .. ":" .. tostring(ref)
end

local function run_pixel(obj, shader, target, src, constants, blend, sampler, is_final)
    local B = get_aul2box()
    if B and raw_type(B.render) == "table" then
        if is_final and raw_type(B.render.final_pixel) == "function" then
            return B.render.final_pixel(obj, shader, target, src, constants, blend, sampler)
        end
        if raw_type(B.render.pixel) == "function" then
            return B.render.pixel(obj, shader, target, src, constants, blend, sampler)
        end
    end
    if raw_type(obj) == "table" and raw_type(obj.pixelshader) == "function" then
        return obj.pixelshader(shader, target, src, constants, blend, sampler)
    end
    return false
end

local function run_drawpoly(obj, ...)
    local B = get_aul2box()
    if B and raw_type(B.render) == "table" and raw_type(B.render.drawpoly) == "function" then
        return B.render.drawpoly(obj, ...)
    end
    if raw_type(obj) == "table" and raw_type(obj.drawpoly) == "function" then
        return obj.drawpoly(...)
    end
    return false
end

-- ============================================================================
-- 1. MaskBus & SDF Core (Slot 1..16)
-- ============================================================================

local MaskBus = {}
local MASK_PREP_SHADER    = "ps_maskbus_prep@マスクバス発行@Aul2Box_Mask"
local MASK_COMPOSE_SHADER = "ps_maskbus_compose@マスクバス発行@Aul2Box_Mask"
local MASK_BUF_PREFIX     = "cache:__aul2_maskbus_"
local _mask_version_seq   = 0

function MaskBus.buf_name(slot)
    local s = safe_int(slot, 1, 16, 1)
    return MASK_BUF_PREFIX .. tostring(s)
end

-- Exact scalar boolean algebra (matches HLSL ps_maskbus_prep stage 0)
-- bool_op: 0=Replace, 1=Union(max), 2=Intersect(min), 3=Subtract(a*(1-b)), 4=XOR(abs(a-b))
function MaskBus.combine_value(prev, cur, bool_op)
    local a = clamp(safe_num(prev, 0.0, 1.0, 0.0), 0.0, 1.0)
    local b = clamp(safe_num(cur, 0.0, 1.0, 0.0), 0.0, 1.0)
    local op = safe_int(bool_op, 0, 4, 0)
    if op == 1 then
        return (a > b) and a or b
    elseif op == 2 then
        return (a < b) and a or b
    elseif op == 3 then
        return a * (1.0 - b)
    elseif op == 4 then
        return math_abs(a - b)
    end
    return b
end

local function mask_matches(rec, obj)
    return rec.stamp == make_stamp(obj)
end

-- Only CPU consumers request this view. Keep one owned Alpha plane per published
-- version, never the host object or its pixel pointer. GPU users pay no readback.
local function copy_alpha(ffi, data, count)
    local rgba = ffi.cast("const uint8_t *", data)
    if rgba == nil then return end
    local a = ffi.new("uint8_t[?]", count)
    for i = 0, count - 1 do a[i] = rgba[i * 4 + 3] end
    return a
end

local function prepare_cpu(rec, obj)
    if not rec:matches(obj) then return nil end
    if rec.cpu then return rec.cpu end
    if raw_type(obj.getpixeldata) ~= "function" then return nil end
    local loaded, ffi = pcall(require, "ffi")
    if not loaded then return nil end
    local ok, data, w, h = pcall(obj.getpixeldata, rec.buf, "rgba")
    if not ok or not data or w ~= rec.w or h ~= rec.h then return nil end
    local pin = _G._AUL2_PIX_PIN
    _G._AUL2_PIX_PIN = data
    local copied, a = pcall(copy_alpha, ffi, data, w * h)
    _G._AUL2_PIX_PIN = pin
    if not copied or not a then return nil end
    local function eval(x, y)
        -- Object origin is at its centre. Pixel centres are half a pixel in.
        local px, py = x + w * 0.5, y + h * 0.5
        if not (px >= 0 and px < w and py >= 0 and py < h) then return 0, 0, 0 end
        px, py = clamp(px - 0.5, 0, w - 1), clamp(py - 0.5, 0, h - 1)
        local ix, iy = math_floor(px), math_floor(py)
        local i, j = iy * w + ix, math_min(iy + 1, h - 1) * w + ix
        local d = ix + 1 < w and 1 or 0
        local u, v = px - ix, py - iy
        local dx0, dx1 = a[i+d] - a[i], a[j+d] - a[j]
        local top, bottom = a[i] + u * dx0, a[j] + u * dx1
        return (top + v * (bottom - top)) / 255, (dx0 + v * (dx1 - dx0)) / 255, (bottom - top) / 255
    end
    rec.cpu = {eval = eval, width = w, height = h}
    return rec.cpu
end

function MaskBus.get(slot, obj)
    local s = safe_int(slot, 0, 17, 0)
    if s < 1 or s > 16 then return nil end
    local g = _G._AUL2_BUS
    if raw_type(g) ~= "table" or raw_type(g.masks) ~= "table" then return nil end
    local rec = g.masks[s]
    if raw_type(rec) ~= "table" or raw_type(rec.buf) ~= "string" or rec.buf == "" then
        return nil
    end
    if not (rec.w and rec.h and rec.w > 0 and rec.h > 0) then
        return nil
    end
    if raw_type(obj) == "table" then
        if rec.matches and not rec:matches(obj) then return nil end
        if rec.scene ~= nil and rec.scene ~= (obj.scene_id or 0) then return nil end
    end
    return rec
end

function MaskBus.clear(slot)
    local s = safe_int(slot, 0, 17, 0)
    if s < 1 or s > 16 then return false end
    local g = _G._AUL2_BUS
    if raw_type(g) == "table" and raw_type(g.masks) == "table" then
        g.masks[s] = nil
        return true
    end
    return false
end

local function resolve_mask_source(obj, opts)
    if raw_type(opts.src_buf) == "string" and opts.src_buf ~= "" then
        local sm = safe_int(opts.extract_mode, 0, 2, 0)
        return opts.src_buf, sm
    end
    local src_kind = safe_int(opts.source, 0, 5, 0)
    if src_kind == 0 then
        return "object", 0
    elseif src_kind == 1 then
        return "object", 1
    elseif src_kind == 2 then
        return "object", 2
    elseif src_kind == 3 then
        -- SmartFX AI Matte (check shared bus matte slots, graceful fallback to object alpha)
        local g = _G._AUL2_BUS
        if raw_type(g) == "table" then
            local ai = g.smartfx_matte or g.ai_matte
            if raw_type(ai) == "table" and raw_type(ai.buf) == "string" and ai.buf ~= "" then
                return ai.buf, 0
            end
            if raw_type(ai) == "string" and ai ~= "" then
                return ai, 0
            end
        end
        return "object", 0
    elseif src_kind == 4 then
        -- Reference Layer via B.resolve_map
        local B = get_aul2box()
        local ref_ch = safe_int(opts.ref_channel, 0, 1, 0)
        if B and raw_type(B.resolve_map) == "function" then
            local ref_buf = B.resolve_map(obj, 4, 0, nil, opts.ref_layer, "cache:__aul2_mb_ref")
            if raw_type(ref_buf) == "string" and ref_buf ~= "" then
                return ref_buf, ref_ch
            end
        end
        return "object", ref_ch
    else
        -- Image File via B.resolve_map
        local B = get_aul2box()
        local ref_ch = safe_int(opts.ref_channel, 0, 1, 0)
        if B and raw_type(B.resolve_map) == "function" and raw_type(opts.file) == "string" and opts.file ~= "" then
            local file_buf = B.resolve_map(obj, 3, 0, opts.file, nil, "cache:__aul2_mb_file")
            if raw_type(file_buf) == "string" and file_buf ~= "" then
                return file_buf, ref_ch
            end
        end
        return "object", ref_ch
    end
end

function MaskBus.publish(obj, slot, opts)
    if raw_type(obj) ~= "table" then return nil end
    opts = raw_type(opts) == "table" and opts or {}

    local w = safe_int(opts.w or obj.w, 0, 65535, 0)
    local h = safe_int(opts.h or obj.h, 0, 65535, 0)
    if w <= 0 or h <= 0 then return nil end

    local s = safe_int(slot, 0, 17, 1)
    if s < 1 or s > 16 then return nil end
    local target_buf = MASK_BUF_PREFIX .. tostring(s)
    local g = ensure_bus()
    if raw_type(g.masks) ~= "table" then g.masks = {} end

    local prev_rec = MaskBus.get(s, obj)
    local bool_op  = safe_int(opts.bool_op, 0, 4, 0)
    local has_prev = bool_op ~= 0 and prev_rec ~= nil and raw_type(obj.copybuffer) == "function"
    local prev_buf = target_buf
    if has_prev then
        prev_buf = "cache:__aul2_mb_prev"
        has_prev = obj.copybuffer(prev_buf, prev_rec.buf) ~= false
    end

    local src_buf, extract_mode = resolve_mask_source(obj, opts)
    local expand  = safe_num(opts.expand, -200.0, 200.0, 0.0)
    local feather = safe_num(opts.feather, 0.0, 200.0, 0.0)
    local invert  = (opts.invert and opts.invert ~= 0) and 1.0 or 0.0
    local opacity = safe_num(opts.opacity, 0.0, 1.0, 1.0)
    local kr, kg, kb = hex_to_rgb(opts.key_color or 0x00ff00)
    local ktol  = safe_num(opts.key_tol, 0.0, 1.0, 0.25)
    local ksoft = safe_num(opts.key_soft, 0.0, 1.0, 0.15)

    -- A failed overwrite must not publish a cleared or partially written buffer.
    g.masks[s] = nil
    if raw_type(obj.clearbuffer) == "function" then
        if obj.clearbuffer(target_buf, w, h) == false then return nil end
    end

    local need_morph = (math_abs(expand) >= 0.05) or (feather >= 0.05)
    local has_sdf = false
    local sdf_buf = nil

    if not need_morph then
        -- Fast single-pass GPU extract + boolean combine + invert directly into slot buffer
        local aux_in = has_prev and prev_buf or src_buf
        if run_pixel(obj, MASK_PREP_SHADER, target_buf, { src_buf, aux_in }, {
            w, h, 0.0, extract_mode,
            bool_op, has_prev and 1.0 or 0.0, 0.0, 0.0,
            invert, kr, kg, kb,
            ktol, ksoft, 0.0, opacity
        }, "copy", "clamp", false) == false then return nil end
    else
        -- Pass 1: Extract + boolean combine (un-inverted) into raw buffer
        local raw_buf = "cache:__aul2_mb_raw"
        if raw_type(obj.clearbuffer) == "function" then
            obj.clearbuffer(raw_buf, w, h)
        end
        local aux_in = has_prev and prev_buf or src_buf
        if run_pixel(obj, MASK_PREP_SHADER, raw_buf, { src_buf, aux_in }, {
            w, h, 0.0, extract_mode,
            bool_op, has_prev and 1.0 or 0.0, 0.0, 0.0,
            0.0, kr, kg, kb,
            ktol, ksoft, 0.0, 1.0
        }, "copy", "clamp", false) == false then return nil end

        -- Pass 2: Exact JFA Euclidean SDF (via B.jfa_sdf / GfxCore_GPU) when expand != 0
        -- or large radius requested; smooth HLSL multi-ring fallback otherwise
        local B = get_aul2box()
        local try_jfa = (opts.use_jfa ~= false) and (math_abs(expand) >= 0.5 or feather >= 12.0)
        if try_jfa and B and (raw_type(B.jfa_sdf) == "function" or raw_type(B.gpu_dispatch) == "function") then
            local cand_sdf = "cache:__aul2_mb_sdf_" .. tostring(s)
            local max_d = math_min(256.0, math_abs(expand) + feather + 8.0)
            local ok_jfa = false
            local prev_global_obj = _G.obj
            if prev_global_obj == nil then _G.obj = obj end
            if raw_type(B.gpu_dispatch) == "function" and raw_type(B.has_gpu_native) == "function" and B.has_gpu_native() then
                local ok_call, ok_res = pcall(B.gpu_dispatch, "jfa_sdf", {
                    target = cand_sdf, src = raw_buf, w = w, h = h,
                    alpha_thresh = 0.5, mode = 0, max_dist = max_d, extra_pass = false
                })
                ok_jfa = ok_call and (ok_res ~= false)
            elseif raw_type(B.jfa_sdf) == "function" then
                local ok_call, ok_res = pcall(B.jfa_sdf, cand_sdf, raw_buf, {
                    w = w, h = h, alpha_thresh = 0.5, mode = 0, max_dist = max_d, extra_pass = false
                })
                ok_jfa = ok_call and (ok_res ~= false)
            end
            if prev_global_obj == nil then _G.obj = nil end
            if ok_jfa then
                has_sdf = true
                sdf_buf = cand_sdf
            end
        end

        if has_sdf and sdf_buf then
            if run_pixel(obj, MASK_PREP_SHADER, target_buf, { raw_buf, sdf_buf }, {
                w, h, 2.0, 0.0,
                0.0, 0.0, expand, feather,
                invert, 0.0, 0.0, 0.0,
                0.0, 0.0, 0.0, opacity
            }, "copy", "clamp", false) == false then return nil end
        else
            -- Smooth multi-ring HLSL SDF morphology & Gaussian radial feather fallback
            if run_pixel(obj, MASK_PREP_SHADER, target_buf, { raw_buf, raw_buf }, {
                w, h, 1.0, 0.0,
                0.0, 0.0, expand, feather,
                invert, 0.0, 0.0, 0.0,
                0.0, 0.0, 0.0, opacity
            }, "copy", "clamp", false) == false then return nil end
        end
    end

    _mask_version_seq = _mask_version_seq + 1
    local rec = {
        buf     = target_buf,
        w       = w,
        h       = h,
        stamp   = make_stamp(obj),
        matches = mask_matches,
        prepare_cpu = prepare_cpu,
        version = _mask_version_seq,
        scene   = obj.scene_id or 0,
        frame   = obj.frame or 0,
        has_sdf = has_sdf,
        sdf_buf = sdf_buf,
    }
    g.masks[s] = rec
    return rec
end

-- Universal AE-style Effect Mask drop-in helper:
-- Composites lerp(pre_buf, post_buf, mask * opacity) on GPU via ps_maskbus_compose.
-- Zero-overhead no-op when slot == 0 or slot is empty.
function MaskBus.apply_effect_mask(obj, pre_buf, slot, opts)
    local s = safe_int(slot, 0, 17, 0)
    if s <= 0 or s > 16 then return false end
    local rec = MaskBus.get(s, obj)
    if not rec then return false end
    if raw_type(obj) ~= "table" then return false end

    opts = raw_type(opts) == "table" and opts or {}
    local w = safe_int(opts.w or obj.w, 0, 65535, 0)
    local h = safe_int(opts.h or obj.h, 0, 65535, 0)
    if w <= 0 or h <= 0 then return false end

    local pre  = (raw_type(pre_buf) == "string" and pre_buf ~= "") and pre_buf or "cache:__aul2_emask_pre"
    local post = (raw_type(opts.post_buf) == "string" and opts.post_buf ~= "") and opts.post_buf or "object"
    local dst  = (raw_type(opts.target) == "string" and opts.target ~= "") and opts.target or "object"
    local op   = safe_num(opts.opacity, 0.0, 1.0, 1.0)
    local inv  = (opts.invert and opts.invert ~= 0) and 1.0 or 0.0
    local exp  = safe_num(opts.expand, -200.0, 200.0, 0.0)
    local fth  = safe_num(opts.feather, 0.0, 200.0, 0.0)
    local is_final = (opts.final_write == true)

    return run_pixel(obj, MASK_COMPOSE_SHADER, dst, { pre, post, rec.buf }, {
        w, h, op, inv,
        exp, fth, 0.0, rec.w or w,
        rec.h or h, 0.0, 0.0, 0.0
    }, "copy", "clamp", is_final) ~= false
end

-- ============================================================================
-- 2. VectorShape Core (Parametric Geometry + Offset + Trim + GPU + PathBus)
-- ============================================================================

local VectorShape = {}

local function pt_xy(p)
    local x = safe_num(p.x ~= nil and p.x or p[1], -1e6, 1e6, 0.0)
    local y = safe_num(p.y ~= nil and p.y or p[2], -1e6, 1e6, 0.0)
    local z = safe_num(p.z ~= nil and p.z or p[3], -1e6, 1e6, 0.0)
    return x, y, z
end

local function make_pt(x, y, z)
    return { x = x, y = y, z = z or 0.0 }
end

local function apply_xform(pts, cx, cy, cz, rot_rad, sx, sy)
    local need_rot = math_abs(rot_rad) > 1e-7
    local need_scl = math_abs(sx - 1.0) > 1e-7 or math_abs(sy - 1.0) > 1e-7
    local need_trn = math_abs(cx) > 1e-7 or math_abs(cy) > 1e-7 or math_abs(cz) > 1e-7
    if not (need_rot or need_scl or need_trn) then return pts end
    local ca = need_rot and math_cos(rot_rad) or 1.0
    local sa = need_rot and math_sin(rot_rad) or 0.0
    for i = 1, #pts do
        local p = pts[i]
        local x = p.x * sx
        local y = p.y * sy
        if need_rot then
            local rx = x * ca - y * sa
            local ry = x * sa + y * ca
            x, y = rx, ry
        end
        p.x = x + cx
        p.y = y + cy
        p.z = (p.z or 0.0) + cz
    end
    return pts
end

-- Build high-precision ordered 2D/3D polyline contours for 6 parametric shapes:
--   0 = Rounded Rect (w, h, corner_r)
--   1 = Ellipse / Circle (rx, ry, segs)
--   2 = Regular Polygon (sides, radius)
--   3 = Star (points, outer_r, inner_r)
--   4 = Superellipse / Squircle (rx, ry, exponent)
--   5 = Free Cubic Bezier / Anchor Loop (pts, closed, tension)
function VectorShape.build_points(shape_type, cfg)
    cfg = raw_type(cfg) == "table" and cfg or {}
    local st = safe_int(shape_type, 0, 5, 0)
    local cx = safe_num(cfg.cx, -1e6, 1e6, 0.0)
    local cy = safe_num(cfg.cy, -1e6, 1e6, 0.0)
    local cz = safe_num(cfg.cz, -1e6, 1e6, 0.0)
    local rot_rad = safe_num(cfg.rot_rad, -100.0, 100.0, safe_num(cfg.rot_deg, -3600.0, 3600.0, 0.0) * DEG2RAD)
    local sx = safe_num(cfg.scale_x, 0.001, 1000.0, 1.0)
    local sy = safe_num(cfg.scale_y, 0.001, 1000.0, 1.0)
    local closed = true
    local pts

    if st == 0 then
        -- 0: Rounded Rect
        local w = safe_num(cfg.w, 1.0, 32768.0, 320.0)
        local h = safe_num(cfg.h, 1.0, 32768.0, 200.0)
        local hw, hh = w * 0.5, h * 0.5
        local cr = clamp(safe_num(cfg.corner_r, 0.0, 16384.0, 32.0), 0.0, math_min(hw, hh))
        if cr < 0.25 then
            pts = {
                make_pt(-hw, -hh, 0.0),
                make_pt( hw, -hh, 0.0),
                make_pt( hw,  hh, 0.0),
                make_pt(-hw,  hh, 0.0),
            }
        else
            local segs = safe_int(cfg.segs, 4, 64, 16)
            pts = new_arr(segs * 4)
            local k = 0
            local corners = {
                {  hw - cr, -hh + cr, -math_pi * 0.5, 0.0 },
                {  hw - cr,  hh - cr,  0.0,           math_pi * 0.5 },
                { -hw + cr,  hh - cr,  math_pi * 0.5, math_pi },
                { -hw + cr, -hh + cr,  math_pi,       math_pi * 1.5 },
            }
            for c = 1, 4 do
                local cc = corners[c]
                local ccx, ccy, a0, a1 = cc[1], cc[2], cc[3], cc[4]
                for i = 0, segs - 1 do
                    local a = a0 + (a1 - a0) * (i / segs)
                    k = k + 1
                    pts[k] = make_pt(ccx + math_cos(a) * cr, ccy + math_sin(a) * cr, 0.0)
                end
            end
        end

    elseif st == 1 then
        -- 1: Ellipse / Circle
        local rx = safe_num(cfg.rx, 0.5, 16384.0, safe_num(cfg.w, 1.0, 32768.0, 320.0) * 0.5)
        local ry = safe_num(cfg.ry, 0.5, 16384.0, safe_num(cfg.h, 1.0, 32768.0, 200.0) * 0.5)
        local segs = safe_int(cfg.segs, 8, 512, 96)
        pts = new_arr(segs)
        for i = 0, segs - 1 do
            local a = -math_pi * 0.5 + TWO_PI * (i / segs)
            pts[i + 1] = make_pt(math_cos(a) * rx, math_sin(a) * ry, 0.0)
        end

    elseif st == 2 then
        -- 2: Regular Polygon
        local sides = safe_int(cfg.sides, 3, 64, 6)
        local rx = safe_num(cfg.rx or cfg.radius, 0.5, 16384.0, safe_num(cfg.w, 1.0, 32768.0, 320.0) * 0.5)
        local ry = safe_num(cfg.ry or cfg.radius, 0.5, 16384.0, (cfg.h ~= nil and safe_num(cfg.h, 1.0, 32768.0, 320.0) * 0.5) or rx)
        pts = new_arr(sides)
        for i = 0, sides - 1 do
            local a = -math_pi * 0.5 + TWO_PI * (i / sides)
            pts[i + 1] = make_pt(math_cos(a) * rx, math_sin(a) * ry, 0.0)
        end

    elseif st == 3 then
        -- 3: Star
        local npts = safe_int(cfg.points or cfg.sides, 3, 64, 5)
        local out_rx = safe_num(cfg.outer_r, 0.5, 16384.0, safe_num(cfg.w, 1.0, 32768.0, 320.0) * 0.5)
        local out_ry = safe_num(cfg.outer_ry or cfg.outer_r, 0.5, 16384.0, (cfg.h ~= nil and safe_num(cfg.h, 1.0, 32768.0, 320.0) * 0.5) or out_rx)
        local inner_ratio
        if cfg.inner_r ~= nil then
            inner_ratio = clamp(safe_num(cfg.inner_r, 0.05, 16384.0, out_rx * 0.45) / math_max(out_rx, 1e-4), 0.01, 2.0)
        else
            inner_ratio = clamp(safe_num(cfg.inner_ratio, 0.05, 0.98, 0.45), 0.05, 0.98)
        end
        local in_rx = out_rx * inner_ratio
        local in_ry = out_ry * inner_ratio
        local total = npts * 2
        pts = new_arr(total)
        for i = 0, total - 1 do
            local a = -math_pi * 0.5 + TWO_PI * (i / total)
            local is_outer = (i % 2 == 0)
            local rx = is_outer and out_rx or in_rx
            local ry = is_outer and out_ry or in_ry
            pts[i + 1] = make_pt(math_cos(a) * rx, math_sin(a) * ry, 0.0)
        end

    elseif st == 4 then
        -- 4: Superellipse / Squircle: |x/rx|^n + |y/ry|^n = 1
        local rx = safe_num(cfg.rx, 0.5, 16384.0, safe_num(cfg.w, 1.0, 32768.0, 320.0) * 0.5)
        local ry = safe_num(cfg.ry, 0.5, 16384.0, safe_num(cfg.h, 1.0, 32768.0, 200.0) * 0.5)
        local exp_n = safe_num(cfg.exponent, 0.2, 20.0, 4.0)
        local p_inv = 2.0 / exp_n
        local segs = safe_int(cfg.segs, 16, 512, 128)
        pts = new_arr(segs)
        for i = 0, segs - 1 do
            local a = -math_pi * 0.5 + TWO_PI * (i / segs)
            local ca, sa = math_cos(a), math_sin(a)
            local x = ((ca >= 0.0) and 1.0 or -1.0) * (math_abs(ca) ^ p_inv) * rx
            local y = ((sa >= 0.0) and 1.0 or -1.0) * (math_abs(sa) ^ p_inv) * ry
            pts[i + 1] = make_pt(x, y, 0.0)
        end

    else
        -- 5: Free Cubic Bezier / Anchor Loop
        closed = (cfg.closed ~= false and cfg.closed ~= 0)
        local raw = cfg.pts
        local anchors = {}
        if raw_type(raw) == "table" and #raw > 0 then
            if raw_type(raw[1]) == "number" then
                -- Flat {x1, y1, x2, y2, ...} from obj.setanchor
                local n = math_floor(#raw / 2)
                for i = 1, n do
                    anchors[i] = make_pt(
                        safe_num(raw[i * 2 - 1], -1e6, 1e6, 0.0),
                        safe_num(raw[i * 2],     -1e6, 1e6, 0.0),
                        0.0
                    )
                end
            else
                for i = 1, #raw do
                    local rp = raw[i]
                    if raw_type(rp) == "table" then
                        local x, y, z = pt_xy(rp)
                        anchors[#anchors + 1] = {
                            x = x, y = y, z = z,
                            in_x = rp.in_x, in_y = rp.in_y,
                            out_x = rp.out_x, out_y = rp.out_y
                        }
                    end
                end
            end
        end
        if #anchors < 2 then
            local hw = safe_num(cfg.w, 8.0, 32768.0, 320.0) * 0.45
            local hh = safe_num(cfg.h, 8.0, 32768.0, 200.0) * 0.45
            anchors = {
                make_pt(  0.0, -hh, 0.0),
                make_pt(   hw, 0.0, 0.0),
                make_pt(  0.0,  hh, 0.0),
                make_pt(  -hw, 0.0, 0.0),
            }
        end

        local n = #anchors
        local tension = clamp(safe_num(cfg.tension, 0.0, 1.0, 0.5), 0.0, 1.0)
        local span_segs = safe_int(cfg.segs_per_span, 2, 64, 16)
        local spans = closed and n or (n - 1)
        pts = new_arr(spans * span_segs + 1)
        local k = 0

        for i = 1, spans do
            local i0 = closed and (((i - 2) % n) + 1) or math_max(1, i - 1)
            local i1 = i
            local i2 = closed and ((i % n) + 1) or math_min(n, i + 1)
            local i3 = closed and (((i + 1) % n) + 1) or math_min(n, i + 2)
            local p0, p1, p2, p3 = anchors[i0], anchors[i1], anchors[i2], anchors[i3]

            -- Explicit cubic Bezier handles if provided, else Catmull-Rom cardinal tangents
            local c1x = p1.out_x or (p1.x + (p2.x - p0.x) * (tension / 3.0))
            local c1y = p1.out_y or (p1.y + (p2.y - p0.y) * (tension / 3.0))
            local c2x = p2.in_x  or (p2.x - (p3.x - p1.x) * (tension / 3.0))
            local c2y = p2.in_y  or (p2.y - (p3.y - p1.y) * (tension / 3.0))

            local last_j = (not closed and i == spans) and span_segs or (span_segs - 1)
            for j = 0, last_j do
                local t = j / span_segs
                local mt = 1.0 - t
                local b0 = mt * mt * mt
                local b1 = 3.0 * mt * mt * t
                local b2 = 3.0 * mt * t * t
                local b3 = t * t * t
                k = k + 1
                pts[k] = make_pt(
                    b0 * p1.x + b1 * c1x + b2 * c2x + b3 * p2.x,
                    b0 * p1.y + b1 * c1y + b2 * c2y + b3 * p2.y,
                    (p1.z or 0.0) + ((p2.z or 0.0) - (p1.z or 0.0)) * t
                )
            end
        end
    end

    apply_xform(pts, cx, cy, cz, rot_rad, sx, sy)
    return pts, closed
end

local function signed_area_2d(pts)
    local n = #pts
    if n < 3 then return 0.0 end
    local area = 0.0
    for i = 1, n do
        local j = (i % n) + 1
        local ax, ay = pt_xy(pts[i])
        local bx, by = pt_xy(pts[j])
        area = area + (ax * by - bx * ay)
    end
    return area * 0.5
end

-- Miter-clamped equidistant normal inset/outset (delta in px: >0 outward, <0 inward)
function VectorShape.offset_polygon(pts, delta, closed, miter_limit)
    if raw_type(pts) ~= "table" or #pts < 2 then return {} end
    local n = #pts
    local d = safe_num(delta, -4096.0, 4096.0, 0.0)
    local is_closed = (closed ~= false)
    local out = new_arr(n)

    if math_abs(d) < 1e-5 then
        for i = 1, n do
            local x, y, z = pt_xy(pts[i])
            out[i] = make_pt(x, y, z)
        end
        return out
    end

    -- Determine outward normal handedness so +delta ALWAYS expands outward on closed loops!
    -- In screen space (+X right, +Y down):
    --   CW polygon has signed_area > 0, outward normal of edge (dx, dy) is (dy, -dx).
    --   CCW polygon has signed_area < 0, outward normal of edge (dx, dy) is (-dy, dx).
    local sign_n = 1.0
    if is_closed and n >= 3 then
        local area = signed_area_2d(pts)
        sign_n = (area >= 0.0) and 1.0 or -1.0
    end
    local mlim = safe_num(miter_limit, 1.0, 16.0, 4.0)
    local min_cos = 1.0 / mlim

    local function edge_normal(ax, ay, bx, by)
        local dx, dy = bx - ax, by - ay
        local len = math_sqrt(dx * dx + dy * dy)
        if len < 1e-7 then return nil, nil end
        local inv = 1.0 / len
        return sign_n * dy * inv, -sign_n * dx * inv
    end

    for i = 1, n do
        local px, py, pz = pt_xy(pts[i])
        local has_prev = is_closed or (i > 1)
        local has_next = is_closed or (i < n)
        local n0x, n0y, n1x, n1y

        if has_prev then
            local prev_i = (i > 1) and (i - 1) or n
            local ax, ay = pt_xy(pts[prev_i])
            n0x, n0y = edge_normal(ax, ay, px, py)
        end
        if has_next then
            local next_i = (i < n) and (i + 1) or 1
            local bx, by = pt_xy(pts[next_i])
            n1x, n1y = edge_normal(px, py, bx, by)
        end

        local ox, oy = 0.0, 0.0
        if n0x and n1x then
            local bx = n0x + n1x
            local by = n0y + n1y
            local bl = math_sqrt(bx * bx + by * by)
            if bl > 1e-6 then
                bx, by = bx / bl, by / bl
                local denom = math_max(bx * n0x + by * n0y, min_cos)
                local scale = d / denom
                ox, oy = bx * scale, by * scale
            else
                ox, oy = n0x * d, n0y * d
            end
        elseif n1x then
            ox, oy = n1x * d, n1y * d
        elseif n0x then
            ox, oy = n0x * d, n0y * d
        end
        out[i] = make_pt(px + ox, py + oy, pz)
    end
    return out
end

local function build_arc_table(pts, closed)
    local n = #pts
    local segs = closed and n or (n - 1)
    local cum = new_arr(segs + 1)
    cum[1] = 0.0
    local total = 0.0
    for i = 1, segs do
        local a = pts[i]
        local b = pts[(i % n) + 1]
        local ax, ay, az = pt_xy(a)
        local bx, by, bz = pt_xy(b)
        local dx, dy, dz = bx - ax, by - ay, bz - az
        total = total + math_sqrt(dx * dx + dy * dy + dz * dz)
        cum[i + 1] = total
    end
    return cum, total, segs
end

local function sample_at_dist(pts, cum, total, segs, dist, closed)
    local n = #pts
    if dist <= 0.0 or total <= 1e-9 then
        local x, y, z = pt_xy(pts[1])
        return make_pt(x, y, z), 1
    end
    if dist >= total then
        local last_p = closed and pts[1] or pts[n]
        local x, y, z = pt_xy(last_p)
        return make_pt(x, y, z), segs
    end
    -- Binary search segment
    local lo, hi = 1, segs
    while lo < hi do
        local mid = math_floor((lo + hi) * 0.5)
        if cum[mid + 1] < dist then
            lo = mid + 1
        else
            hi = mid
        end
    end
    local s0, s1 = cum[lo], cum[lo + 1]
    local seg_len = s1 - s0
    local u = (seg_len > 1e-9) and clamp((dist - s0) / seg_len, 0.0, 1.0) or 0.0
    local ax, ay, az = pt_xy(pts[lo])
    local bx, by, bz = pt_xy(pts[(lo % n) + 1])
    return make_pt(ax + (bx - ax) * u, ay + (by - ay) * u, az + (bz - az) * u), lo
end

local function slice_linear_range(pts, cum, total, segs, closed, d0, d1, out)
    local n = #pts
    local p_start, seg_start = sample_at_dist(pts, cum, total, segs, d0, closed)
    local p_end, seg_end     = sample_at_dist(pts, cum, total, segs, d1, closed)
    if #out == 0 then
        out[1] = p_start
    else
        local last = out[#out]
        if math_abs(last.x - p_start.x) > 1e-4 or math_abs(last.y - p_start.y) > 1e-4 or math_abs((last.z or 0.0) - (p_start.z or 0.0)) > 1e-4 then
            out[#out + 1] = p_start
        end
    end
    for seg = seg_start, seg_end - 1 do
        local vx, vy, vz = pt_xy(pts[(seg % n) + 1])
        local last = out[#out]
        if math_abs(last.x - vx) > 1e-4 or math_abs(last.y - vy) > 1e-4 or math_abs((last.z or 0.0) - (vz or 0.0)) > 1e-4 then
            out[#out + 1] = make_pt(vx, vy, vz)
        end
    end
    local last = out[#out]
    if math_abs(last.x - p_end.x) > 1e-4 or math_abs(last.y - p_end.y) > 1e-4 or math_abs((last.z or 0.0) - (p_end.z or 0.0)) > 1e-4 then
        out[#out + 1] = p_end
    end
end

-- Exact arc-length AE Trim Paths slicing
-- trim0, trim1 in [0, 1]; offset in turns (e.g. 0.25 = quarter turn, wraps seamlessly on closed loops)
function VectorShape.trim_path(pts, trim0, trim1, offset, closed)
    if raw_type(pts) ~= "table" or #pts < 2 then return {}, false end
    local is_closed = (closed ~= false)
    local t0 = clamp(safe_num(trim0, 0.0, 1.0, 0.0), 0.0, 1.0)
    local t1 = clamp(safe_num(trim1, 0.0, 1.0, 1.0), 0.0, 1.0)
    if t0 > t1 then t0, t1 = t1, t0 end
    local span = t1 - t0
    if span <= 1e-6 then return {}, false end

    local off = safe_num(offset, -1000.0, 1000.0, 0.0)
    off = off - math_floor(off) -- wrap into [0, 1)

    if span >= 1.0 - 1e-6 and math_abs(off) <= 1e-6 then
        local copy = new_arr(#pts)
        for i = 1, #pts do
            local x, y, z = pt_xy(pts[i])
            copy[i] = make_pt(x, y, z)
        end
        return copy, is_closed
    end

    local cum, total, segs = build_arc_table(pts, is_closed)
    if total <= 1e-9 then return {}, false end

    local out = {}
    if is_closed then
        local s0 = (t0 + off) % 1.0
        local s1 = s0 + span
        if s1 <= 1.0 + 1e-7 then
            slice_linear_range(pts, cum, total, segs, true, s0 * total, math_min(s1, 1.0) * total, out)
        else
            -- Wrap seamlessly across the 1.0 -> 0.0 seam
            slice_linear_range(pts, cum, total, segs, true, s0 * total, total, out)
            slice_linear_range(pts, cum, total, segs, true, 0.0, (s1 - 1.0) * total, out)
        end
        return out, (span >= 1.0 - 1e-6)
    else
        local s0 = clamp(t0 + off, 0.0, 1.0)
        local s1 = clamp(t1 + off, 0.0, 1.0)
        if s1 - s0 <= 1e-6 then return {}, false end
        slice_linear_range(pts, cum, total, segs, false, s0 * total, s1 * total, out)
        return out, false
    end
end

-- Publish vector contour directly into BOTH `_G._AUL2_BUS.paths[slot]` AND `_G._AUL2_BUS.trackline[slot]`
-- Exact PathBus schema: { pts = {{x,y,z, tx,ty,tz, nx,ny,nz, bx,by,bz, s, kappa}, ...},
--                         cum_len, total_len, closed, is3d=false, ox, oy, oz }
function VectorShape.publish_to_pathbus(obj, slot, pts, closed)
    obj = raw_type(obj) == "table" and obj or {}
    local s = safe_int(slot, 0, 32, 0)
    if s < 1 or s > 32 then return nil end
    if raw_type(pts) ~= "table" or #pts < 2 then return nil end

    local is_closed = (closed ~= false)
    local n = #pts
    local cum, total, segs = build_arc_table(pts, is_closed)
    local inv_total = (total > 1e-9) and (1.0 / total) or 0.0

    local out_n = is_closed and (n + 1) or n
    local out_pts = new_arr(out_n)
    local ox = (raw_type(obj) == "table") and (safe_num(obj.x, -1e6, 1e6, 0.0) + safe_num(obj.ox, -1e6, 1e6, 0.0)) or 0.0
    local oy = (raw_type(obj) == "table") and (safe_num(obj.y, -1e6, 1e6, 0.0) + safe_num(obj.oy, -1e6, 1e6, 0.0)) or 0.0
    local oz = (raw_type(obj) == "table") and (safe_num(obj.z, -1e6, 1e6, 0.0) + safe_num(obj.oz, -1e6, 1e6, 0.0)) or 0.0

    for i = 1, out_n do
        local idx = (i <= n) and i or 1
        local prev_idx = (idx > 1) and (idx - 1) or (is_closed and n or 1)
        local next_idx = (idx < n) and (idx + 1) or (is_closed and 1 or n)
        local px, py, pz = pt_xy(pts[idx])
        local ax, ay, az = pt_xy(pts[prev_idx])
        local bx, by, bz = pt_xy(pts[next_idx])

        local tdx, tdy, tdz = bx - ax, by - ay, bz - az
        local tlen = math_sqrt(tdx * tdx + tdy * tdy + tdz * tdz)
        local tx, ty, tz = 1.0, 0.0, 0.0
        if tlen > 1e-8 then
            tx, ty, tz = tdx / tlen, tdy / tlen, tdz / tlen
        end
        local nx, ny, nz = -ty, tx, 0.0
        local bnx, bny, bnz = 0.0, 0.0, 1.0

        -- Discrete signed curvature kappa = dtheta / ds
        local kappa = 0.0
        local d1x, d1y = px - ax, py - ay
        local d2x, d2y = bx - px, by - py
        local l1 = math_sqrt(d1x * d1x + d1y * d1y)
        local l2 = math_sqrt(d2x * d2x + d2y * d2y)
        if l1 > 1e-6 and l2 > 1e-6 then
            local cross = (d1x * d2y - d1y * d2x) / (l1 * l2)
            local dotp  = (d1x * d2x + d1y * d2y) / (l1 * l2)
            local dtheta = math_atan2(cross, dotp)
            kappa = dtheta / ((l1 + l2) * 0.5)
        end

        local arc_s = (cum[i] or total) * inv_total
        out_pts[i] = {
            x = px, y = py, z = pz,
            tx = tx, ty = ty, tz = tz,
            nx = nx, ny = ny, nz = nz,
            bx = bnx, by = bny, bz = bnz,
            s = clamp(arc_s, 0.0, 1.0),
            kappa = kappa,
        }
    end

    local g = ensure_bus()
    if raw_type(g.paths) ~= "table" then g.paths = {} end
    if raw_type(g.trackline) ~= "table" then g.trackline = {} end

    local rec = {
        pts       = out_pts,
        count     = out_n,
        cum_len   = cum,
        total_len = total,
        closed    = is_closed,
        is3d      = false,
        ox        = ox,
        oy        = oy,
        oz        = oz,
        x         = out_pts[1].x,
        y         = out_pts[1].y,
        scene     = (raw_type(obj) == "table" and obj.scene_id) or 0,
        frame     = (raw_type(obj) == "table" and obj.frame) or 0,
        timeline  = (raw_type(obj) == "table") and ((obj.frame_s or 0) + (obj.frame or 0)) or 0,
        stamp = {scene_id=obj.scene_id or 0, origin_frame=obj.originframe or ((obj.frame_s or 0)+(obj.frame or 0)),
                 rendering_id=obj.getinfo and obj.getinfo("rendering_id") or 0,
                 reference=obj.getinfo and obj.getinfo("reference_frame")==true or false},
    }
    g.paths[s]     = rec
    g.trackline[s] = rec
    return rec
end

-- Ear-clipping 2D polygon triangulation (handles convex, concave, stars, free loops)
local function triangulate_2d(pts)
    local n = #pts
    if n < 3 then return {} end

    local verts = new_arr(n)
    local area = signed_area_2d(pts)
    -- Normalize to CCW (negative screen-space area -> standard math cross > 0 inside)
    local flip = (area > 0.0)
    for i = 1, n do
        local idx = flip and (n - i + 1) or i
        local x, y = pt_xy(pts[idx])
        verts[i] = { x = x, y = y, idx = idx }
    end

    local function cross2(ax, ay, bx, by, cx, cy)
        return (bx - ax) * (cy - ay) - (by - ay) * (cx - ax)
    end

    local function pt_in_tri(px, py, ax, ay, bx, by, cx, cy)
        local c1 = cross2(ax, ay, bx, by, px, py)
        local c2 = cross2(bx, by, cx, cy, px, py)
        local c3 = cross2(cx, cy, ax, ay, px, py)
        return (c1 <= 1e-6 and c2 <= 1e-6 and c3 <= 1e-6) or (c1 >= -1e-6 and c2 >= -1e-6 and c3 >= -1e-6)
    end

    local tris = {}
    local rem = n
    local guard = n * n + 16
    local i = 1
    while rem > 3 and guard > 0 do
        guard = guard - 1
        local prev_i = (i > 1) and (i - 1) or rem
        local next_i = (i < rem) and (i + 1) or 1
        local a, b, c = verts[prev_i], verts[i], verts[next_i]
        -- Since normalized area <= 0, ear corner has cross2(a, b, c) <= 0
        if cross2(a.x, a.y, b.x, b.y, c.x, c.y) <= -1e-7 then
            local has_inside = false
            for j = 1, rem do
                if j ~= prev_i and j ~= i and j ~= next_i then
                    local p = verts[j]
                    if pt_in_tri(p.x, p.y, a.x, a.y, b.x, b.y, c.x, c.y) then
                        has_inside = true
                        break
                    end
                end
            end
            if not has_inside then
                tris[#tris + 1] = { a, b, c }
                table.remove(verts, i)
                rem = rem - 1
                if i > rem then i = 1 end
            else
                i = (i % rem) + 1
            end
        else
            i = (i % rem) + 1
        end
    end
    if rem == 3 then
        tris[#tris + 1] = { verts[1], verts[2], verts[3] }
    end
    return tris
end

-- Helper: generate a 64x16 pure-GPU anti-aliased gradient swatch via ps_maskbus_prep stage 3
local function make_gpu_swatch(obj, buf_name, col1, col2, opacity, is_aa_ramp)
    local r1, g1, b1 = hex_to_rgb(col1)
    local r2, g2, b2 = hex_to_rgb(col2 or col1)
    local op = clamp(safe_num(opacity, 0.0, 1.0, 1.0), 0.0, 1.0)
    if raw_type(obj.clearbuffer) == "function" then
        obj.clearbuffer(buf_name, 64, 16)
    end
    run_pixel(obj, MASK_PREP_SHADER, buf_name, { buf_name, buf_name }, {
        64.0, 16.0, 3.0, is_aa_ramp and 1.0 or 0.0,
        0.0, 0.0, 0.0, 0.0,
        0.0, r1, g1, b1,
        r2, g2, b2, op
    }, "copy", "clamp", false)
end

-- Render a dashed & tapered anti-aliased polyline stroke onto active drawtarget using current "object" 64x16 AA swatch
local function draw_tapered_stroke(obj, pts, closed, stroke_w, dash_len, gap_len, taper0, taper1)
    local n = #pts
    if n < 2 or stroke_w <= 0.05 then return end

    local cum, total, segs = build_arc_table(pts, closed)
    if total <= 1e-6 then return end

    local function draw_polyline_strip(poly, poly_closed, s_start, s_span)
        local m = #poly
        if m < 2 then return end
        local pcum, ptotal, psegs = build_arc_table(poly, poly_closed)
        local inv_t = (ptotal > 1e-6) and (1.0 / ptotal) or 0.0

        local half_w_arr = new_arr(m)
        local nx_arr = new_arr(m)
        local ny_arr = new_arr(m)
        local u_arr  = new_arr(m)

        for i = 1, m do
            local s_loc = clamp((pcum[i] or 0.0) * inv_t, 0.0, 1.0)
            local s_glb = clamp(s_start + s_loc * s_span, 0.0, 1.0)
            u_arr[i] = s_glb * 63.0

            local tap = 1.0
            if taper0 > 1e-4 and s_loc < taper0 then
                tap = tap * (s_loc / taper0)
            end
            if taper1 > 1e-4 and (1.0 - s_loc) < taper1 then
                tap = tap * ((1.0 - s_loc) / taper1)
            end
            -- Add +1.5px AA pad matching the V=0..15 smooth alpha ramp in swatch
            half_w_arr[i] = math_max(0.25, stroke_w * 0.5 * tap) + 1.25

            local prev_i = (i > 1) and (i - 1) or (poly_closed and m or 1)
            local next_i = (i < m) and (i + 1) or (poly_closed and 1 or m)
            local ax, ay = pt_xy(poly[prev_i])
            local px, py = pt_xy(poly[i])
            local bx, by = pt_xy(poly[next_i])

            local n0x, n0y, n1x, n1y
            if i > 1 or poly_closed then
                local dx, dy = px - ax, py - ay
                local l = math_sqrt(dx * dx + dy * dy)
                if l > 1e-6 then n0x, n0y = -dy / l, dx / l end
            end
            if i < m or poly_closed then
                local dx, dy = bx - px, by - py
                local l = math_sqrt(dx * dx + dy * dy)
                if l > 1e-6 then n1x, n1y = -dy / l, dx / l end
            end
            if n0x and n1x then
                local mx, my = n0x + n1x, n0y + n1y
                local ml = math_sqrt(mx * mx + my * my)
                if ml > 1e-5 then
                    mx, my = mx / ml, my / ml
                    local denom = math_max(mx * n0x + my * n0y, 0.35)
                    nx_arr[i], ny_arr[i] = mx / denom, my / denom
                else
                    nx_arr[i], ny_arr[i] = n0x, n0y
                end
            elseif n1x then
                nx_arr[i], ny_arr[i] = n1x, n1y
            elseif n0x then
                nx_arr[i], ny_arr[i] = n0x, n0y
            else
                nx_arr[i], ny_arr[i] = 0.0, 1.0
            end
        end

        local batch = {}
        local b_n = 0
        for seg = 1, psegs do
            local i0 = seg
            local i1 = (seg % m) + 1
            local x0, y0 = pt_xy(poly[i0])
            local x1, y1 = pt_xy(poly[i1])
            local hw0, hw1 = half_w_arr[i0], half_w_arr[i1]
            local lx0, ly0 = x0 - nx_arr[i0] * hw0, y0 - ny_arr[i0] * hw0
            local rx0, ry0 = x0 + nx_arr[i0] * hw0, y0 + ny_arr[i0] * hw0
            local lx1, ly1 = x1 - nx_arr[i1] * hw1, y1 - ny_arr[i1] * hw1
            local rx1, ry1 = x1 + nx_arr[i1] * hw1, y1 + ny_arr[i1] * hw1
            local u0, u1 = u_arr[i0], u_arr[i1]

            batch[b_n + 1] = { lx0, ly0, 0.0, u0, 0.0 }
            batch[b_n + 2] = { lx1, ly1, 0.0, u1, 0.0 }
            batch[b_n + 3] = { rx1, ry1, 0.0, u1, 15.0 }
            batch[b_n + 4] = { rx0, ry0, 0.0, u0, 15.0 }
            b_n = b_n + 4
            if b_n >= 2048 then
                run_drawpoly(obj, batch, 4, 1.0)
                batch = {}
                b_n = 0
            end
        end
        if b_n > 0 then
            run_drawpoly(obj, batch, 4, 1.0)
        end
    end

    if dash_len > 0.5 and gap_len > 0.5 then
        local period = dash_len + gap_len
        local d = 0.0
        local max_dashes = 512
        local cnt = 0
        while d < total - 1e-4 and cnt < max_dashes do
            local d1 = math_min(d + dash_len, total)
            local sub = {}
            slice_linear_range(pts, cum, total, segs, closed, d, d1, sub)
            if #sub >= 2 then
                draw_polyline_strip(sub, false, d / total, (d1 - d) / total)
            end
            d = d + period
            cnt = cnt + 1
        end
    else
        draw_polyline_strip(pts, closed, 0.0, 1.0)
    end
end

-- Crisp GPU Vector Renderer (fill + AA edge fringe + tapered/dashed stroke + gradient)
-- with automatic publishing to MaskBus (`mask_slot`) AND PathBus (`path_slot`)!
function VectorShape.render_gpu(obj, pts, cfg)
    if raw_type(obj) ~= "table" then return false end
    cfg = raw_type(cfg) == "table" and cfg or {}

    local w = safe_int(cfg.canvas_w or obj.w, 0, 65535, 0)
    local h = safe_int(cfg.canvas_h or obj.h, 0, 65535, 0)
    if w <= 0 or h <= 0 then return false end

    local is_closed = (cfg.closed ~= false)
    local work_pts = pts
    if raw_type(work_pts) ~= "table" or #work_pts < 2 then
        work_pts, is_closed = VectorShape.build_points(cfg.shape_type or 0, cfg)
    end

    -- 1. Optional Offset Path
    local offset_px = safe_num(cfg.offset_px, -200.0, 200.0, 0.0)
    if math_abs(offset_px) >= 0.05 and #work_pts >= 2 then
        work_pts = VectorShape.offset_polygon(work_pts, offset_px, is_closed)
    end

    -- 2. Optional AE Trim Paths
    local trim0 = clamp(safe_num(cfg.trim0, 0.0, 1.0, 0.0), 0.0, 1.0)
    local trim1 = clamp(safe_num(cfg.trim1, 0.0, 1.0, 1.0), 0.0, 1.0)
    local trim_off = safe_num(cfg.trim_offset, -1000.0, 1000.0, 0.0)
    local stroke_pts, stroke_closed = work_pts, is_closed
    if math_abs(trim0) > 1e-5 or math_abs(trim1 - 1.0) > 1e-5 or math_abs(trim_off) > 1e-5 then
        stroke_pts, stroke_closed = VectorShape.trim_path(work_pts, trim0, trim1, trim_off, is_closed)
    end

    -- 3. Auto-publish to PathBus (if path_slot > 0)
    local path_slot = safe_int(cfg.path_slot, 0, 32, 0)
    if path_slot > 0 and #stroke_pts >= 2 then
        VectorShape.publish_to_pathbus(obj, path_slot, stroke_pts, stroke_closed)
    end

    -- 4. Save original image for compositing
    local orig_buf = "cache:__aul2_vs_orig"
    if raw_type(obj.copybuffer) == "function" then
        obj.copybuffer(orig_buf, "object")
    end

    -- 5. Render Fill + AA Edge Fringe + Tapered/Dashed Stroke onto tempbuffer
    local old_target = (raw_type(obj.getoption) == "function") and obj.getoption("drawtarget") or "framebuffer"
    local fill_on    = (cfg.fill_on ~= false and cfg.fill_on ~= 0) and is_closed and (#work_pts >= 3)
    local stroke_on  = (cfg.stroke_on ~= false and cfg.stroke_on ~= 0) and (#stroke_pts >= 2)
    local fill_op    = clamp(safe_num(cfg.fill_opacity, 0.0, 1.0, 1.0), 0.0, 1.0)
    local stroke_op  = clamp(safe_num(cfg.stroke_opacity, 0.0, 1.0, 1.0), 0.0, 1.0)
    local stroke_w   = safe_num(cfg.stroke_w, 0.0, 400.0, 6.0)

    if raw_type(obj.setoption) == "function" then
        obj.setoption("drawtarget", "tempbuffer", w, h)
    end
    if raw_type(obj.clearbuffer) == "function" then
        obj.clearbuffer("tempbuffer", w, h)
    end

    -- Compute bounding box for smooth gradient UV projection
    local min_x, max_x = 1e9, -1e9
    for i = 1, #work_pts do
        local px = work_pts[i].x
        if px < min_x then min_x = px end
        if px > max_x then max_x = px end
    end
    local span_x = math_max(max_x - min_x, 1.0)

    -- 5a. Fill Pass (ear-clipped triangles + 1.5px hardware-AA perimeter strip)
    if fill_on and fill_op > 1e-4 then
        local swatch = "cache:__aul2_vs_swatch"
        make_gpu_swatch(obj, swatch, cfg.fill_col or 0x38bdf8, cfg.fill_col2 or cfg.fill_col or 0x38bdf8, fill_op, false)
        if raw_type(obj.copybuffer) == "function" then
            obj.copybuffer("object", swatch)
        end
        local tris = triangulate_2d(work_pts)
        if #tris > 0 then
            local batch = {}
            local b_n = 0
            for i = 1, #tris do
                local t = tris[i]
                local a, b, c = t[1], t[2], t[3]
                local ua = clamp((a.x - min_x) / span_x, 0.0, 1.0) * 63.0
                local ub = clamp((b.x - min_x) / span_x, 0.0, 1.0) * 63.0
                local uc = clamp((c.x - min_x) / span_x, 0.0, 1.0) * 63.0
                batch[b_n + 1] = { a.x, a.y, 0.0, ua, 8.0 }
                batch[b_n + 2] = { b.x, b.y, 0.0, ub, 8.0 }
                batch[b_n + 3] = { c.x, c.y, 0.0, uc, 8.0 }
                b_n = b_n + 3
                if b_n >= 3072 then
                    run_drawpoly(obj, batch, 3, 1.0)
                    batch = {}
                    b_n = 0
                end
            end
            if b_n > 0 then
                run_drawpoly(obj, batch, 3, 1.0)
            end
        end
        -- Crisp 1.5px anti-aliased edge fringe when no stroke covers the boundary
        if not stroke_on or stroke_w < 1.0 then
            make_gpu_swatch(obj, swatch, cfg.fill_col or 0x38bdf8, cfg.fill_col2 or cfg.fill_col or 0x38bdf8, fill_op, true)
            if raw_type(obj.copybuffer) == "function" then
                obj.copybuffer("object", swatch)
            end
            draw_tapered_stroke(obj, work_pts, true, 1.25, 0.0, 0.0, 0.0, 0.0)
        end
    end

    -- 5b. Stroke Pass (anti-aliased tapered / dashed stroke)
    if stroke_on and stroke_op > 1e-4 and stroke_w > 0.05 then
        local swatch = "cache:__aul2_vs_swatch"
        make_gpu_swatch(obj, swatch, cfg.stroke_col or 0xffffff, cfg.stroke_col2 or cfg.stroke_col or 0xffffff, stroke_op, true)
        if raw_type(obj.copybuffer) == "function" then
            obj.copybuffer("object", swatch)
        end
        local dash_l = safe_num(cfg.dash_len, 0.0, 2000.0, 0.0)
        local gap_l  = safe_num(cfg.gap_len,  0.0, 2000.0, 12.0)
        local tap0   = clamp(safe_num(cfg.taper0, 0.0, 1.0, 0.0), 0.0, 1.0)
        local tap1   = clamp(safe_num(cfg.taper1, 0.0, 1.0, 0.0), 0.0, 1.0)
        draw_tapered_stroke(obj, stroke_pts, stroke_closed, stroke_w, dash_l, gap_l, tap0, tap1)
    end

    if raw_type(obj.setoption) == "function" then
        obj.setoption("drawtarget", old_target)
    end

    -- Save rendered shape buffer
    local shape_buf = "cache:__aul2_vs_shape"
    if raw_type(obj.copybuffer) == "function" then
        obj.copybuffer(shape_buf, "tempbuffer")
    end

    -- 6. Auto-publish to MaskBus (if mask_slot > 0)
    local mask_slot = safe_int(cfg.mask_slot, 0, 16, 0)
    if mask_slot > 0 then
        MaskBus.publish(obj, mask_slot, {
            src_buf = shape_buf,
            extract_mode = 0,
            bool_op = safe_int(cfg.mask_bool, 0, 4, 0),
            expand  = safe_num(cfg.mask_expand, -200.0, 200.0, 0.0),
            feather = safe_num(cfg.mask_feather, 0.0, 200.0, 0.0),
            invert  = cfg.mask_invert,
            w = w, h = h,
        })
    end

    -- 7. Final Composite Output onto "object"
    local comp_mode = safe_int(cfg.comp_mode, 0, 2, 0)
    local is_final  = (cfg.final_write == true)
    if comp_mode == 0 then
        -- 0 = Shape Only
        if raw_type(obj.copybuffer) == "function" then
            obj.copybuffer("object", shape_buf)
        end
    elseif comp_mode == 1 then
        -- 1 = Composite Vector Shape over Original (Source-Over premultiplied)
        if raw_type(obj.copybuffer) == "function" then
            obj.copybuffer("object", orig_buf)
        end
        run_pixel(obj, MASK_COMPOSE_SHADER, "object", { orig_buf, shape_buf, shape_buf }, {
            w, h, 1.0, 0.0,
            0.0, 0.0, 1.0, w,
            h, 0.0, 0.0, 0.0
        }, "copy", "clamp", is_final)
    else
        -- 2 = Mask Cutout Original by Vector Shape
        if raw_type(obj.copybuffer) == "function" then
            obj.copybuffer("object", orig_buf)
        end
        local inv = (cfg.comp_invert and cfg.comp_invert ~= 0) and 1.0 or 0.0
        run_pixel(obj, MASK_COMPOSE_SHADER, "object", { orig_buf, orig_buf, shape_buf }, {
            w, h, 1.0, inv,
            0.0, 0.0, 2.0, w,
            h, 0.0, 0.0, 0.0
        }, "copy", "clamp", is_final)
    end

    return true, work_pts, stroke_pts
end

function MaskBus.run_slice_ring_wipe(obj, cfg)
    local w, h = cfg.w, cfg.h
    local wt = cfg.wt
    local cu, cv = cfg.cu, cfg.cv
    local ang_deg, ang_rad = cfg.ang_deg, cfg.ang_rad
    local shader = cfg.shader or "slice_ring_hdr"
    local px_fn = cfg.px or function(o, ...) return o.pixelshader(...) end
    local last_fn = cfg.last or px_fn

    local count = safe_int(cfg.wipe_count, 1, wt == 5 and 20 or 100, 5)
    local width = wt == 6 and safe_num(cfg.ring_width, 5, 500, 200) * 0.5 or 0
    local cb = { w, h, cu * w, cv * h, safe_num(cfg.wipe_feather, 0, 100, 2), count, width, safe_int(cfg.ring_shape, 0, 8, 0) }
    -- CircleSlicer offsets each disk independently; spacing is based on the unadjusted diameter.
    local diameter = math_min(w, h)
    local extra = safe_num(cfg.ring_size, -200, 1000, 0)
    local t = safe_num(cfg.wipe_progress, wt == 5 and -100 or 0, 100, 50) * 0.01
    local direction = t < 0 and -1 or 1
    t = math_abs(t)
    local amount = safe_num(cfg.ring_random, 0, 100, 0) * 0.01
    local seed = safe_int(cfg.ring_seed, 0, 99999, 2018)
    local lag = safe_num(cfg.wipe_stagger, 0, 100, 0) * 0.01
    local order = safe_int(cfg.ring_order, 0, 4, 0)
    local function noise(i, k)
        local x = math_sin(seed * 0.09461 + i * 93.147 + k * 17.53) * 43758.5453
        return x - math_floor(x)
    end
    local seq = {}
    for i = 0, count - 1 do seq[i] = i end
    if wt == 5 and order == 4 then
        -- Local L'Ecuyer TW223 stream for LuaJIT's seeded Fisher-Yates permutation.
        -- Other effects share math.random, so leave that stream untouched.
        local function shuffled()
            local ffi, bit = require("ffi"), require("bit")
            local bits, value = ffi.new("uint64_t[1]"), ffi.new("double[1]")
            local x = seed
            local function initial()
                x = x * math_pi + 2.718281828459045
                value[0] = x
                ffi.copy(bits, value, 8)
                return bits[0]
            end
            local a, b, c, d = initial(), initial(), initial(), initial()
            local l, r, xor = bit.lshift, bit.rshift, bit.bxor
            local function advance(v, trim, tap, shift)
                return xor(l(r(v, trim), trim + shift), r(xor(l(v, tap), v), 64 - trim - shift))
            end
            local mask = ffi.new("uint64_t", 4503599627370495)
            local indices = {}
            for k = 1, count + 9 do
                a, b = advance(a, 1, 31, 18), advance(b, 6, 19, 28)
                c, d = advance(c, 9, 24, 7), advance(d, 17, 21, 8)
                if k > 10 then
                    local f = tonumber(bit.band(xor(a, b, c, d), mask)) / 4503599627370496
                    local i = count + 10 - k
                    indices[i] = math_floor(f * (i + 1))
                end
            end
            return indices
        end
        local function shuffled_pure()
            local function bxor32(a, b)
                local r, p = 0, 1
                while a > 0 or b > 0 do
                    local aa, bb = a % 2, b % 2
                    if aa ~= bb then r = r + p end
                    a, b, p = (a - aa) * 0.5, (b - bb) * 0.5, p * 2
                end
                return r
            end
            local function shl64(hi, lo, n)
                if n == 0 then return hi, lo end
                if n >= 32 then
                    local k = n - 32
                    local m = 2 ^ (32 - k)
                    return (lo % m) * (2 ^ k), 0
                end
                local m = 2 ^ (32 - n)
                local s = 2 ^ n
                return (hi % m) * s + math_floor(lo / m), (lo % m) * s
            end
            local function shr64(hi, lo, n)
                if n == 0 then return hi, lo end
                if n >= 32 then return 0, math_floor(hi / (2 ^ (n - 32))) end
                local s = 2 ^ n
                return math_floor(hi / s), math_floor(lo / s) + (hi % s) * (2 ^ (32 - n))
            end
            local function adv(hi, lo, trim, tap, shift)
                local r1h, r1l = shr64(hi, lo, trim)
                local a1h, a1l = shl64(r1h, r1l, trim + shift)
                local t1h, t1l = shl64(hi, lo, tap)
                local xh, xl = bxor32(t1h, hi), bxor32(t1l, lo)
                local b1h, b1l = shr64(xh, xl, 64 - trim - shift)
                return bxor32(a1h, b1h), bxor32(a1l, b1l)
            end
            local x = seed
            local function initial()
                x = x * math_pi + 2.718281828459045
                local m, e = math.frexp(x)
                local f = (m * 2 - 1) * 1048576
                local hm = math_floor(f)
                return (e + 1022) * 1048576 + hm, math_floor((f - hm) * 4294967296)
            end
            local ah, al = initial()
            local bh, bl = initial()
            local ch, cl = initial()
            local dh, dl = initial()
            local indices = {}
            for k = 1, count + 9 do
                ah, al = adv(ah, al, 1, 31, 18)
                bh, bl = adv(bh, bl, 6, 19, 28)
                ch, cl = adv(ch, cl, 9, 24, 7)
                dh, dl = adv(dh, dl, 17, 21, 8)
                if k > 10 then
                    local xh = bxor32(bxor32(ah, bh), bxor32(ch, dh))
                    local xl = bxor32(bxor32(al, bl), bxor32(cl, dl))
                    local f = ((xh % 1048576) * 4294967296 + xl) / 4503599627370496
                    local i = count + 10 - k
                    indices[i] = math_floor(f * (i + 1))
                end
            end
            return indices
        end
        local ok, indices = pcall(shuffled)
        if not ok then ok, indices = pcall(shuffled_pure) end
        for i = count - 1, 1, -1 do
            local j = ok and indices[i] or math_floor(noise(i, 3) * (i + 1))
            seq[i], seq[j] = seq[j], seq[i]
        end
    end
    local function ring_rand(lo, hi, i)
        if raw_type(obj.rand) == "function" then
            local ok, v = pcall(obj.rand, lo, hi, seed, i)
            if ok and raw_type(v) == "number" and v >= math_floor(math_min(lo, hi)) and v <= math_ceil(math_max(lo, hi)) then return v end
        end
        if hi <= lo then return lo end
        local r = lo < 0 and 1 - noise(i, 1) or noise(i, 2)
        return lo + (hi - lo) * r
    end
    local rz = wt == 6 and (obj.getvalue("rz") or obj.rz or 0) or 0
    local ring_vary = cfg.ring_vary
    local ring_ease = cfg.ring_ease
    local ring_alt = cfg.ring_alt
    local ring_parts = cfg.ring_parts
    local current, visible = diameter, count
    for i = 0, 19 do
        local angle
        local next_diameter = current
        if wt == 5 and i < visible then
            if ring_vary == 1 then
                next_diameter = current - ring_rand(10, current / count * 2.5, i)
            elseif i < count - 1 then
                next_diameter = diameter - diameter / (count - 1) * (i + 1)
            end
        end
        if wt == 6 then
            angle = (i % 2 == 0 and 1 or -2) * (rz + ang_deg) * DEG2RAD * t
        else
            local rank = order == 1 and count - 1 - i or order == 2 and math_abs(count - 1 - 2 * i)
                or order == 3 and count - math_abs(count - 1 - 2 * i) or seq[i] or i
            if direction < 0 then rank = count - 1 - rank end
            local progress = math_max(0, math_min(1, t * (1 + lag * (count - 1)) - lag * rank))
            if ring_ease and i < visible then progress = ring_ease(progress * 100) * 0.01 end
            local sign = 1
            if ring_alt == 1 then
                sign = i % 2 == 0 and -1 or 1
            elseif amount > 0 and i < visible then
                local scale = ring_vary == 1 and 1000 or 100
                sign = 1 + amount * (ring_rand(-scale, scale, i) / scale - 1)
            end
            angle = ang_rad + direction * sign * safe_num(cfg.ring_rot, -3600, 3600, 360) * DEG2RAD * progress
            if i < visible and ring_vary == 1 and next_diameter <= 0 then visible = i end
        end
        local k = 9 + 4 * i
        cb[k], cb[k + 1], cb[k + 2], cb[k + 3] = math_cos(angle), math_sin(angle), (current + extra) * 0.5, 0
        current = next_diameter
    end
    cb[6] = visible
    if wt == 6 then
        -- Legacy MaskingSlider accumulates into a square of the longer side.
        -- Rotate the object and each mask together, then apply the object offset.
        local side = math_max(w, h)
        cb[12], cb[16], cb[19], cb[20] = obj.ox or 0, obj.oy or 0, w, h
        if w ~= h and obj.getinfo("filter") ~= true and raw_type(obj.clearbuffer) == "function" then
            local dst = "cache:__aul2_mask_slider"
            if obj.clearbuffer(dst, side, side) ~= false then
                cb[19], cb[20] = side, side
                if px_fn(obj, shader, dst, "object", cb, "copy", "clamp") ~= false
                    and obj.copybuffer("object", dst) then return end
                cb[19], cb[20] = w, h
            end
        end
    else
        cb[12], cb[16] = (diameter + extra) * 0.5, ring_parts == 1 and 1 or 2
    end
    if wt == 5 and visible > 0 and ring_parts == 1 and raw_type(obj.multiobject) == "function" and obj.getinfo("filter") ~= true then
        -- Nested disks let the host run downstream filters separately on each child.
        local function slice()
            local k = 9 + 4 * (obj.index or 0)
            local disk = { w, h, cu * w, cv * h, cb[5], 1, 0, 0, cb[k], cb[k + 1], cb[k + 2], cb[12] }
            for j = 13, 88 do disk[j] = 0 end
            px_fn(obj, shader, "object", "object", disk, "copy", "clamp")
        end
        obj.multiobject(visible, slice)
        return
    end
    last_fn(obj, shader, "object", "object", cb, "copy", "clamp")
end

return {
    MaskBus     = MaskBus,
    VectorShape = VectorShape,
}

-- Aul2Box Shared FX Pack Runtime (Transition, Mask, Stylize, Motion)
-- Loaded on demand via B.lib("fx_pack_rt"). UTF-8 without BOM, LF.
local M = {}

local raw_type   = _G.type
local tonumber   = tonumber
local tostring   = tostring
local pcall      = pcall
local pairs      = pairs
local ipairs     = ipairs
local math_abs   = math.abs
local math_acos  = math.acos
local math_atan  = math.atan
local math_atan2 = math.atan2 or function(y, x) return math.atan(y, x) end
local math_ceil  = math.ceil
local math_cos   = math.cos
local math_exp   = math.exp
local math_floor = math.floor
local math_huge  = math.huge
local math_max   = math.max
local math_min   = math.min
local math_pi    = math.pi
local math_rad   = math.rad
local math_sin   = math.sin
local math_sqrt  = math.sqrt
local math_tan   = math.tan
local tbl_concat = table.concat
local tbl_sort   = table.sort
local DEG2RAD    = math_pi / 180.0
local RAD2DEG    = 180.0 / math_pi
local INV_PI     = 1.0 / math_pi

local ok_ffi_mod, ffi_mod = pcall(require, "ffi")
if not ok_ffi_mod or raw_type(ffi_mod) ~= "table" then ffi_mod = nil end

-- ============================================================================
-- 0. Shared Primitives & Helpers
-- ============================================================================

local function is_finite(x)
    return raw_type(x) == "number" and x == x and x ~= math_huge and x ~= -math_huge
end

local function clamp(x, lo, hi, def)
    if not is_finite(x) then return def or lo end
    if not (x >= lo) then return lo end
    if not (x <= hi) then return hi end
    return x
end

local function safe_clamp(v, lo, hi, def)
    if raw_type(v) ~= "number" or not (v >= -1e300 and v <= 1e300) then return def end
    if not (v >= lo) then return lo end
    if not (v <= hi) then return hi end
    return v
end

local function safe_num(x, lo, hi, def)
    local v = tonumber(x)
    if not v or not (v >= lo and v <= hi) then
        if not v or v ~= v then return def end
        if v < lo then return lo end
        if v > hi then return hi end
        return def
    end
    return v
end

local function safe_int(x, lo, hi, def)
    return math_floor(safe_num(x, lo, hi, def) + 0.5)
end

local function sat01(x)
    if not (x >= 0.0) then return 0.0 end
    if not (x <= 1.0) then return 1.0 end
    return x
end

local function hex_rgb01(col)
    local c = math_floor(safe_clamp(tonumber(col), 0, 16777215, 0))
    return (math_floor(c / 65536) % 256) / 255.0,
           (math_floor(c / 256) % 256) / 255.0,
           (c % 256) / 255.0
end

local function unpack_rgb01(col, def_hex)
    local n = tonumber(col)
    if not n or n ~= n or n == math_huge or n == -math_huge then n = def_hex or 0 end
    local c = math_floor(n) % 16777216
    if c < 0 then c = c + 16777216 end
    return (math_floor(c / 65536) % 256) / 255.0,
           (math_floor(c / 256) % 256) / 255.0,
           (c % 256) / 255.0
end

local function safe_hex_rgb(B, col, dr, dg, db)
    local c = clamp(col, 0, 16777215, -1)
    if c < 0 then return dr, dg, db end
    c = math_floor(c)
    if B and raw_type(B.hex_to_rgb) == "function" then return B.hex_to_rgb(c) end
    return (math_floor(c / 65536) % 256) / 255.0,
           (math_floor(c / 256) % 256) / 255.0,
           (c % 256) / 255.0
end

local function safe_require_local(obj, name)
    local ok, mod = pcall(require, name)
    if ok and mod then return mod end
    if package and raw_type(package.path) == "string" then
        local old_p = package.path
        local sp = (raw_type(obj) == "table" and raw_type(obj.getinfo) == "function")
            and (obj.getinfo("script_path") or ""):gsub("[/\\]+$", "") or ""
        if sp ~= "" then
            package.path = old_p .. ";" .. sp .. "\\?.lua;" .. sp .. "\\..\\?.lua"
            ok, mod = pcall(require, name)
            package.path = old_p
            if ok and mod then return mod end
        end
    end
    if raw_type(loadfile) == "function" then
        local ch = loadfile("Script/" .. name .. ".lua") or loadfile(name .. ".lua") or loadfile("../Script/" .. name .. ".lua")
        if raw_type(ch) == "function" then
            local ok2, res = pcall(ch)
            if ok2 and res ~= nil then
                if package and raw_type(package.loaded) == "table" then package.loaded[name] = res end
                return res
            end
        end
    end
    return nil
end

local function get_px(B)
    return (B and B.render and B.render.pixel) or function(o, ...) return o.pixelshader(...) end
end

local function get_last(B, em_on)
    local px = get_px(B)
    if em_on then return px end
    return (B and B.render and B.render.final_pixel) or px
end

local function get_cs(B, em_on)
    if not em_on and B and B.render and B.render.final_compute then return B.render.final_compute end
    return (B and B.render and B.render.compute) or function(o, ...) return o.computeshader(...) end
end

local function sh_name(base, suffix)
    return (suffix and suffix ~= "") and (base .. suffix) or base
end

function M.capture_rgba(obj, buf_name, max_dim, src_w, src_h)
    if not ffi_mod or raw_type(obj.getpixeldata) ~= "function" then return nil end
    local read_buf = buf_name
    local ow, oh = src_w or 0, src_h or 0
    if ow > 0 and oh > 0 and (ow > max_dim or oh > max_dim or (ow * oh * 4) > 16777216) then
        local sc = math_min(max_dim / ow, max_dim / oh, math_sqrt(16777216.0 / (ow * oh * 4.0)))
        local sw, sh = math_max(1, math_floor(ow * sc)), math_max(1, math_floor(oh * sc))
        if raw_type(obj.setoption) == "function" and raw_type(obj.drawpoly) == "function" then
            obj.setoption("drawtarget", "tempbuffer", sw, sh)
            obj.clearbuffer("tempbuffer", sw, sh)
            local hsw, hsh = sw * 0.5, sh * 0.5
            obj.drawpoly({
                { -hsw, -hsh, 0.0, 0.0, 0.0 }, {  hsw, -hsh, 0.0, 1.0, 0.0 },
                {  hsw,  hsh, 0.0, 1.0, 1.0 }, { -hsw,  hsh, 0.0, 0.0, 1.0 }
            }, 4, 1.0)
            obj.setoption("drawtarget", "framebuffer")
            read_buf = "tempbuffer"
        end
    end
    local ok, data, pw, ph = pcall(obj.getpixeldata, read_buf, "rgba")
    if not ok or not data or raw_type(pw) ~= "number" or raw_type(ph) ~= "number" then return nil end
    if pw <= 0 or ph <= 0 or pw > max_dim or ph > max_dim then return nil end
    local nbytes = pw * ph * 4
    if nbytes <= 0 or nbytes > 16777216 then return nil end
    local ok_n, copy_buf = pcall(ffi_mod.new, "uint8_t[?]", nbytes)
    if not ok_n or not copy_buf then return nil end
    if not pcall(ffi_mod.copy, copy_buf, data, nbytes) then return nil end
    return { buf = copy_buf, w = pw, h = ph, orig_w = ow > 0 and ow or pw, orig_h = oh > 0 and oh or ph, nbytes = nbytes }
end

function M.upload_rgba(obj, cache_name, snap)
    if not ffi_mod or not snap or not snap.buf then return false end
    if raw_type(obj.clearbuffer) ~= "function" or raw_type(obj.getpixeldata) ~= "function" or raw_type(obj.putpixeldata) ~= "function" then
        return false
    end
    obj.clearbuffer(cache_name, snap.w, snap.h)
    local ok_g, dst, dw, dh = pcall(obj.getpixeldata, cache_name, "rgba")
    if not ok_g or not dst or dw ~= snap.w or dh ~= snap.h then return false end
    if not pcall(ffi_mod.copy, dst, snap.buf, snap.nbytes) then return false end
    local ok, uploaded = pcall(obj.putpixeldata, cache_name, dst, dw, dh, "rgba")
    return ok and uploaded ~= false
end

function M.clip_halfplane(B, poly, ax, ay, bx, by)
    if B and raw_type(B.clip_polygon_halfplane) == "function" then
        return B.clip_polygon_halfplane(poly, ax, ay, bx, by)
    end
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

function M.load_cached_image_file(obj, B, fpath, dst_cache, cache_field, use_layer, layer_idx, tmp_save)
    if use_layer == 1 then
        local bmod = B or safe_require_local(obj, "aul2box")
        return bmod and bmod.external_map and (bmod.external_map(obj, layer_idx, dst_cache) ~= nil) or false
    end
    if raw_type(fpath) ~= "string" or fpath == "" or #fpath > 260 or fpath:find("[%z\1-\31]") then return false end
    _G._AUL2_BUS = _G._AUL2_BUS or {}
    local pcache = _G._AUL2_BUS[cache_field]
    if raw_type(pcache) ~= "table" then
        pcache = { order = {}, map = {} }
        _G._AUL2_BUS[cache_field] = pcache
    end
    local entry = pcache.map[fpath]
    if entry and entry.buf and entry.w >= 1 and entry.h >= 1 and raw_type(obj.putpixeldata) == "function" then
        obj.clearbuffer(dst_cache, entry.w, entry.h)
        if pcall(obj.putpixeldata, dst_cache, entry.buf, entry.w, entry.h, "rgba") then return true end
    end
    local ok_ld = false
    local nat = B and B.core and B.core() or nil
    if nat and raw_type(nat.load_image_wic) == "function" then
        local ok_q, ok_img, sw, sh = pcall(nat.load_image_wic, fpath)
        if ok_q and ok_img and raw_type(sw) == "number" and raw_type(sh) == "number" and sw >= 1 and sh >= 1 then
            local dw, dh = math_max(1, math_min(4096, math_floor(sw))), math_max(1, math_min(4096, math_floor(sh)))
            if ffi_mod then
                local ok_a, cbuf = pcall(ffi_mod.new, "uint8_t[?]", dw * dh * 4)
                if ok_a and cbuf ~= nil then
                    local ok_l, ok_px = pcall(nat.load_image_wic, fpath, cbuf, dw, dh)
                    if ok_l and ok_px then
                        obj.clearbuffer(dst_cache, dw, dh)
                        if pcall(obj.putpixeldata, dst_cache, cbuf, dw, dh, "rgba") then
                            ok_ld = true
                            pcache.map[fpath] = { buf = cbuf, w = dw, h = dh }
                            pcache.order[#pcache.order + 1] = fpath
                        end
                    end
                end
            end
        end
    end
    if not ok_ld and raw_type(obj.load) == "function" then
        obj.copybuffer(tmp_save, "object")
        local bmod = B or safe_require_local(obj, "aul2box")
        if bmod and bmod.load_material and bmod.load_material(obj, fpath) then
            obj.copybuffer(dst_cache, "object")
            ok_ld = true
            if ffi_mod and raw_type(obj.getpixeldata) == "function" then
                local ok_g, src_p, pw, ph = pcall(obj.getpixeldata, "object", "rgba")
                if ok_g and src_p and raw_type(pw) == "number" and raw_type(ph) == "number" and pw >= 1 and ph >= 1 and pw <= 4096 and ph <= 4096 then
                    local ok_a, cbuf = pcall(ffi_mod.new, "uint8_t[?]", pw * ph * 4)
                    if ok_a and cbuf ~= nil then
                        _G._AUL2_PIX_PIN = src_p
                        pcall(ffi_mod.copy, cbuf, src_p, pw * ph * 4)
                        _G._AUL2_PIX_PIN = nil
                        pcache.map[fpath] = { buf = cbuf, w = pw, h = ph }
                        pcache.order[#pcache.order + 1] = fpath
                    end
                end
            end
        end
        obj.copybuffer("object", tmp_save)
    end
    if #pcache.order > 6 then
        local keep_e = pcache.map[fpath]
        pcache.map = {}; pcache.order = {}
        if keep_e then pcache.map[fpath] = keep_e; pcache.order[1] = fpath end
    end
    return ok_ld
end

function M.build_sorted_stops(clist, defs)
    local stops = {}
    if raw_type(clist) == "table" and #clist > 0 then
        local n = math_min(8, #clist)
        for i = 1, n do
            local it = clist[i]
            local col_v = (raw_type(it) == "table" and it.col) or defs[((i - 1) % #defs) + 1]
            local pos_v = (raw_type(it) == "table" and raw_type(it.pos) == "number") and it.pos or ((n > 1) and ((i - 1) / (n - 1)) or 0.0)
            local r, g, b = hex_rgb01(col_v)
            stops[i] = { r = r, g = g, b = b, pos = safe_clamp(pos_v, 0.0, 1.0, (n > 1) and ((i - 1) / (n - 1)) or 0.0) }
        end
        for i = 2, n do
            local key = stops[i]
            local j = i - 1
            while j >= 1 and stops[j].pos > key.pos do
                stops[j + 1] = stops[j]
                j = j - 1
            end
            stops[j + 1] = key
        end
        return stops, n
    end
    local n = math_min(8, #defs)
    for i = 1, n do
        local r, g, b = hex_rgb01(defs[i])
        stops[i] = { r = r, g = g, b = b, pos = (n > 1) and ((i - 1) / (n - 1)) or 0.0 }
    end
    return stops, n
end

function M.emask_begin(obj, em_slot)
    local s = math_floor((tonumber(em_slot) or 0) + 0.5)
    if s <= 0 then return nil end
    local mod = safe_require_local(obj, "aul2_mask_vector")
    if mod and mod.MaskBus and mod.MaskBus.get(s, obj) ~= nil then
        obj.copybuffer("cache:__aul2_emask_pre", "object")
        return { mod = mod, slot = s }
    end
    return nil
end

function M.emask_end(obj, ctx, em_opacity, em_inv)
    if not ctx then return end
    local op = tonumber(em_opacity) or 100.0
    if op < 0.0 then op = 0.0 elseif op > 100.0 then op = 100.0 end
    ctx.mod.MaskBus.apply_effect_mask(obj, "cache:__aul2_emask_pre", ctx.slot, {
        opacity = op * 0.01,
        invert = (em_inv and em_inv ~= 0),
        final_write = true
    })
end

-- ============================================================================
-- 1. Transition Runtimes (@Aul2Box_Transition.scn2)
-- ============================================================================

local function tr_ease_params(P)
    local em = P.ease_mode == 4 and 1 or P.ease_mode
    local eid = P.ease_mode == 4 and P.ease_pick or P.ease_id
    return em, eid
end

local function tr_apply_ease(obj, B, u, ez, P, unclamped)
    local em, eid = tr_ease_params(P)
    if em and em ~= 0 and B and B.motion_ease then
        local v = B.motion_ease(obj, u, em, eid, P.ease_slot, P.ease_x1, P.ease_y1, P.ease_x2, P.ease_y2)
        return unclamped and v or clamp(v, 0.0, 1.0, u)
    end
    u = clamp(u, 0.0, 1.0, 0.0)
    if ez == 1 then return u * u * (3.0 - 2.0 * u)
    elseif ez == 2 then return (B and B.ease_in_out_cubic) and B.ease_in_out_cubic(u) or (u < 0.5 and 4*u^3 or 1 - (-2*u+2)^3/2)
    elseif ez == 3 then return (B and B.ease_in_out_quart) and B.ease_in_out_quart(u) or (u < 0.5 and 8*u^4 or 1 - (-2*u+2)^4/2)
    elseif ez == 4 then return (B and B.ease_in_out_expo) and B.ease_in_out_expo(u) or u end
    return u
end

local function tr_backdrop(obj, B, kind, path, layer, start, cache_key)
    local cache = "cache:__aul2_scene_bg"
    if kind == 4 and raw_type(cache_key) == "string" and cache_key ~= "" then
        local key = "cache:" .. cache_key:gsub("^cache:", "")
        local ok, valid = pcall(obj.copybuffer, cache, key)
        if ok and valid then return cache end
        return
    end
    if kind == 3 and B and B.external_map then return B.external_map(obj, layer, cache) end
    if raw_type(path) ~= "string" or path == "" then return end
    if kind == 1 and B and B.external_map then return B.external_map(obj, path, cache) end
    if kind ~= 2 then return end
    local source = "cache:__aul2_scene_saved"
    if not obj.copybuffer(source, "object") then return end
    local ok, loaded = pcall(obj.load, "movie", path, math_max(0, (obj.time or 0) + (start or 0)))
    local copied, success = false, false
    if ok and loaded and obj.w > 0 and obj.h > 0 then copied, success = pcall(obj.copybuffer, cache, "object") end
    assert(obj.copybuffer("object", source), "Could not restore scene")
    if copied and success then return cache end
end

local function tr_prep_standard(obj, B, P)
    obj = (B and B.bind) and B.bind(obj) or obj
    local px = get_px(B)
    local t = tr_apply_ease(obj, B, clamp(obj.getvalue("scenechange"), 0.0, 1.0, 0.5), math_floor(clamp(P.tr_ease, 0, 4, 2)), P, false)
    local w, h = obj.w, obj.h
    if not w or not h or w <= 0 or h <= 0 or t <= 1e-4 then obj.draw(); return nil end
    if t >= 1.0 - 1e-4 then obj.load("framebuffer"); obj.draw(); return nil end
    return obj, px, w, h, t
end

function M.tr_multiband(obj, B, buf_a, buf_b, P, suffix)
    local px, w, h, t
    obj, px, w, h, t = tr_prep_standard(obj, B, P)
    if not obj then return end
    if P.lp_mat == 5 and B and B.bus and B.bus.render_buffer then
        local function shared(slot) return B.bus.shared_texture(obj, P.global, slot) end
        local base, post = shared(P.lp_base), shared(P.lp_post)
        local front = P.lp_front == 0 and buf_a or shared(P.lp_front)
        if base and post and front then
            local over = "ps_lb_buf_blend@共有バッファ@Aul2Box_LayerBus"
            local scratch = "cache:__aul2_scene_processed"
            local cb = { 0, 1, 0, 0 }
            if obj.copybuffer(scratch, base) and
               px(obj, over, scratch, { base, post }, cb, "copy", "clamp") ~= false and
               px(obj, over, "object", { scratch, front }, cb, "copy", "clamp") ~= false then
                obj.draw()
                return
            end
        end
    end
    local background = P.lp_mat ~= 0 and tr_backdrop(obj, B, P.lp_mat, P.lp_path, P.lp_layer, P.lp_start, P.lp_cache) or nil
    local shp = math_floor(clamp(P.lp_shape, 0, 2, 0))
    local fth = clamp(P.lp_feather, 2.0, 100.0, 24.0) * 0.01
    local ang = clamp(P.lp_angle, -180.0, 180.0, 0.0)
    if not background and shp ~= 2 and B and raw_type(B.laplacian_blend) == "function" then
        B.laplacian_blend("object", buf_b, buf_a, {
            w = w, h = h, progress = t, feather = fth, angle_deg = ang, mask_mode = shp
        })
    else
        local rad = ang * DEG2RAD
        px(obj, sh_name("scn_lap_mix", suffix), "object", { buf_a, buf_b, background or buf_b }, {
            w, h, t, fth, shp, math_cos(rad), math_sin(rad), background and 1.0 or 0.0
        }, "copy", "clamp")
    end
    obj.draw()
end

function M.tr_halftone_dither(obj, B, buf_a, buf_b, P, suffix)
    local px, w, h, t
    obj, px, w, h, t = tr_prep_standard(obj, B, P)
    if not obj then return end
    if math_floor(clamp(P.sub_mode, 0, 1, 0)) == 0 then
        local rad = clamp(P.htw_angle, -180.0, 180.0, 0.0) * DEG2RAD
        local htype = math_floor(clamp(P.htw_type, 0, 4, 0) + 0.5)
        local hsz = clamp(P.htw_size, 2.0, 128.0, 16.0)
        local hgrad = clamp(P.htw_grad, 5.0, 100.0, 40.0) * 0.01
        local hlum = clamp(P.htw_luma, 0.0, 100.0, 30.0) * 0.01
        local ca_v, sa_v = math_cos(rad), math_sin(rad)
        local fs_done = false
        if htype == 4 and ffi_mod and raw_type(obj.clearbuffer) == "function"
           and raw_type(obj.getpixeldata) == "function" and raw_type(obj.putpixeldata) == "function" then
            local cell_q = math_max(1.0, hsz * 0.25)
            local gw = math_max(8, math_min(256, math_floor(w / cell_q + 0.5)))
            local gh = math_max(8, math_min(256, math_floor(h / cell_q + 0.5)))
            local mname = "cache:aul2_fs_mask"
            obj.clearbuffer(mname, gw, gh)
            px(obj, sh_name("scn_fs_prep", suffix), mname, buf_a, {
                t, ca_v, sa_v, hgrad, hlum, 0.0, 0.0, 0.0
            }, "copy", "clamp")
            local ok_g, ptr, pw, ph = pcall(obj.getpixeldata, mname, "rgba")
            if ok_g and ptr and pw == gw and ph == gh then
                _G._AUL2_PIX_PIN = ptr
                local u8 = ffi_mod.cast("uint8_t*", ptr)
                local cur_row = ffi_mod.new("float[?]", gw + 2)
                local nxt_row = ffi_mod.new("float[?]", gw + 2)
                local k7, k3, k5, k1 = 7.0 / 16.0, 3.0 / 16.0, 5.0 / 16.0, 1.0 / 16.0
                for y = 0, gh - 1 do
                    for x = 0, gw - 1 do
                        cur_row[x + 1] = u8[(y * gw + x) * 4] * (1.0 / 255.0) + nxt_row[x + 1]
                        nxt_row[x + 1] = 0.0
                    end
                    if (y % 2) == 0 then
                        for x = 0, gw - 1 do
                            local old_v = cur_row[x + 1]
                            local new_v = (old_v >= 0.5) and 1.0 or 0.0
                            local err = old_v - new_v
                            local out_b = (new_v > 0.5) and 255 or 0
                            local idx = (y * gw + x) * 4
                            u8[idx] = out_b; u8[idx + 1] = out_b; u8[idx + 2] = out_b; u8[idx + 3] = 255
                            cur_row[x + 2] = cur_row[x + 2] + err * k7
                            nxt_row[x]     = nxt_row[x]     + err * k3
                            nxt_row[x + 1] = nxt_row[x + 1] + err * k5
                            nxt_row[x + 2] = nxt_row[x + 2] + err * k1
                        end
                    else
                        for x = gw - 1, 0, -1 do
                            local old_v = cur_row[x + 1]
                            local new_v = (old_v >= 0.5) and 1.0 or 0.0
                            local err = old_v - new_v
                            local out_b = (new_v > 0.5) and 255 or 0
                            local idx = (y * gw + x) * 4
                            u8[idx] = out_b; u8[idx + 1] = out_b; u8[idx + 2] = out_b; u8[idx + 3] = 255
                            cur_row[x]     = cur_row[x]     + err * k7
                            nxt_row[x + 2] = nxt_row[x + 2] + err * k3
                            nxt_row[x + 1] = nxt_row[x + 1] + err * k5
                            nxt_row[x]     = nxt_row[x]     + err * k1
                        end
                    end
                end
                obj.putpixeldata(mname, ptr, gw, gh, "rgba")
                _G._AUL2_PIX_PIN = nil
                px(obj, sh_name("scn_fs_apply", suffix), "object", { buf_a, buf_b, mname }, {
                    0.0, 0.0, 0.0, 0.0
                }, "copy", "dot")
                fs_done = true
            end
        end
        if not fs_done then
            px(obj, sh_name("scn_halftone_dither", suffix), "object", { buf_a, buf_b }, {
                t, htype, hsz, ca_v, sa_v, hgrad, hlum, 0.0
            }, "copy", "clamp")
        end
    else
        local lr, lg, lb = safe_hex_rgb(B, P.lm_col, 0.22, 0.74, 0.97)
        px(obj, sh_name("scn_luma_dissolve", suffix), "object", { buf_a, buf_b }, {
            t,
            clamp(P.lm_soft, 1.0, 100.0, 18.0) * 0.01,
            math_floor(clamp(P.lm_src, 0, 2, 0)),
            clamp(P.lm_glow, 0.0, 3.0, 0.45),
            (P.lm_invert ~= 0) and 1.0 or 0.0,
            lr, lg, lb
        }, "copy", "clamp")
    end
    obj.draw()
end

function M.tr_shutter(obj, B, buf_a, buf_b, P, suffix)
    local px, w, h, t
    obj, px, w, h, t = tr_prep_standard(obj, B, P)
    if not obj then return end
    local sm = math_floor(clamp(P.sub_mode, 0, 3, 0))
    if sm < 3 then
        local sr, sg, sb = safe_hex_rgb(B, P.sht_col, 0.12, 0.16, 0.23)
        px(obj, sh_name("scn_shutter_iris", suffix), "object", { buf_a, buf_b }, {
            w, h, t, sm,
            math_floor(clamp(P.sht_blades, 3, 16, 6)),
            clamp(P.sht_twist, -180.0, 180.0, 42.0) * DEG2RAD,
            clamp(P.sht_feather, 0.0, 20.0, 1.5) * 0.01,
            sr, sg, sb, 0.0, 0.0
        }, "copy", "clamp")
    else
        local rad = clamp(P.bld_angle, -180.0, 180.0, 35.0) * DEG2RAD
        px(obj, sh_name("scn_diag_blinds", suffix), "object", { buf_a, buf_b }, {
            w, h, t,
            math_floor(clamp(P.bld_count, 2, 80, 12)),
            math_cos(rad), math_sin(rad),
            clamp(P.bld_stagger, 0.0, 80.0, 25.0) * 0.01,
            clamp(P.bld_feather, 0.0, 20.0, 1.2)
        }, "copy", "clamp")
    end
    obj.draw()
end

function M.tr_cube3d(obj, B, buf_a, buf_b, P, suffix)
    local px, w, h, t
    obj, px, w, h, t = tr_prep_standard(obj, B, P)
    if not obj then return end
    local br, bg, bb = safe_hex_rgb(B, P.cub_bg, 0.035, 0.05, 0.086)
    local ctype = math_floor(clamp(P.cub_type, 0, P.max_ctype or 7, 0) + 0.5)
    local fov_v = clamp(P.cub_fov, 0.2, 2.5, 1.0)
    local sh_v  = clamp(P.cub_shade, 0.0, 1.0, 0.45)
    local dir_s = (P.cub_dir ~= 0) and -1.0 or 1.0
    if ctype >= 8 then
        local a = math_rad(P.cub_angle)
        local c, s = math_cos(a), math_sin(a)
        local span = w * math_abs(c) + h * math_abs(s)
        local strips = math_max(1, math_ceil(w / 12.8))
        local radius = P.cub_curve
        local page = (ctype == 9)
        if dir_s < 0 then
            local cache = "cache:__aul2_roll_incoming"
            if not obj.copybuffer(cache, "framebuffer") then obj.draw(); return end
            obj.draw()
            if not obj.copybuffer("object", cache) then return end
            t = 1 - t
        end
        local function curl(u)
            local dt = math_max(0, t - u)
            local theta = dt * span / radius
            local dx = (span + 3 * radius) * dt
            if page and theta > math_pi then return dx + radius * (theta - math_pi), -2 * radius end
            return dx - radius * math_sin(theta), radius * (math_cos(theta) - 1)
        end
        local rect = { { -w/2, -h/2 }, { w/2, -h/2 }, { w/2, h/2 }, { -w/2, h/2 } }
        for _, v in ipairs(rect) do v[3] = 0.5 + (v[1] * c - v[2] * s) / span end
        local function clip(poly, u, sgn)
            local out = {}
            local prev = poly[#poly]
            if not prev then return out end
            local d = (prev[3] - u) * sgn
            for _, v in ipairs(poly) do
                local q = (v[3] - u) * sgn
                if d * q < 0 then
                    local r = d / (d - q)
                    out[#out + 1] = { prev[1] + r * (v[1] - prev[1]), prev[2] + r * (v[2] - prev[2]), u }
                end
                if q >= 0 then out[#out + 1] = v end
                prev, d = v, q
            end
            return out
        end
        local batch = {}
        for i = strips, 1, -1 do
            local l, r = (i - 1) / strips, i / strips
            if not page and span * (t - l) >= radius * math_pi * 1.5 then break end
            local poly = clip(clip(rect, l, 1), r, -1)
            local x0, z0 = curl(l)
            local x1, z1 = curl(r)
            for k, v in ipairs(poly) do
                local weight = (v[3] - l) * strips
                local dx = x0 + weight * (x1 - x0)
                poly[k] = { v[1] + dx * c, v[2] - dx * s, z0 + weight * (z1 - z0), v[1] / w + 0.5, v[2] / h + 0.5 }
            end
            for k = 3, #poly do
                local n = #batch
                batch[n + 1], batch[n + 2], batch[n + 3] = poly[1], poly[k - 1], poly[k]
            end
        end
        if #batch > 0 then obj.drawpoly(batch, 3, 1) end
        return
    elseif ctype <= 3 then
        px(obj, sh_name("scn_cube_swap_roll", suffix), "object", { buf_a, buf_b }, {
            t, ctype, fov_v, sh_v, dir_s, br, bg, bb
        }, "copy", "clamp")
    else
        local p0, p1, p2, p3 = 0.0, 0.0, 0.0, clamp(P.cub_roll_r, 4.0, 60.0, 18.0) * 0.01
        if ctype == 4 then
            p0 = math_floor(clamp(P.cub_sides, 3, 10, 6) + 0.5)
        elseif ctype == 5 then
            p0 = math_floor(clamp(P.cub_cols, 1, 16, 4) + 0.5)
            p1 = math_floor(clamp(P.cub_rows, 1, 16, 3) + 0.5)
            p2 = clamp(P.cub_stagger, 0.0, 85.0, 40.0) * 0.01
        else
            p0 = math_floor(clamp(P.cub_strips, 2, 32, 8) + 0.5)
            p1 = clamp(P.cub_angle, -180.0, 180.0, 0.0) * DEG2RAD
            p2 = clamp(P.cub_stagger2, 0.0, 85.0, 35.0) * 0.01
        end
        px(obj, sh_name("scn_prism_grid_slide", suffix), "object", { buf_a, buf_b }, {
            w, h, t, ctype - 4, fov_v, sh_v, dir_s,
            br, bg, bb, p0, p1, p2, p3, 0.0, 0.0
        }, "copy", "clamp")
    end
    obj.draw()
end

function M.tr_mosaic(obj, B, buf_a, buf_b, P, suffix)
    local px, w, h, t
    obj, px, w, h, t = tr_prep_standard(obj, B, P)
    if not obj then return end
    local sm = math_floor(clamp(P.sub_mode, 0, 6, 0) + 0.5)
    if sm == 0 then
        px(obj, sh_name("scn_mosaic_t", suffix), "object", { buf_a, buf_b }, {
            w, h, t,
            clamp(P.mos_max, 4.0, 256.0, 48.0),
            (P.mos_aspect ~= 0) and 1.0 or 0.0,
            clamp(P.mos_curve, 0.5, 4.0, 1.5),
            0.0, 0.0, 0.0, 0.0, 0.0, 0.0
        }, "copy", "clamp")
    elseif sm == 1 then
        px(obj, sh_name("scn_rect_tile", suffix), "object", { buf_a, buf_b }, {
            t,
            math_floor(clamp(P.rct_cols, 2, 64, 12)),
            math_floor(clamp(P.rct_rows, 2, 64, 8)),
            math_floor(clamp(P.rct_order, 0, 4, 2)),
            math_floor(clamp(P.rct_style, 0, 2, 0)),
            clamp(P.rct_stagger, 0.0, 90.0, 55.0) * 0.01,
            math_floor(clamp(P.rct_seed, 1, 99999, 77)),
            0.0
        }, "copy", "clamp")
    elseif sm == 5 then
        px(obj, sh_name("scn_rand_line", suffix), "object", { buf_a, buf_b }, {
            t,
            math_floor(clamp(P.rln_count, 2, 300, 40)),
            (P.rln_vert ~= 0) and 1.0 or 0.0,
            clamp(P.rln_jitter, 0.0, 80.0, 40.0) * 0.01,
            math_floor(clamp(P.rln_seed, 1, 99999, 123)),
            0.0, 0.0, 0.0
        }, "copy", "clamp")
    elseif sm == 6 then
        local rad = clamp(P.chv_angle, -3600.0, 3600.0, 0.0) * DEG2RAD
        px(obj, sh_name("scn_chevron_t", suffix), "object", { buf_a, buf_b }, {
            w, h, t,
            clamp(P.chv_width, 5.0, 1000.0, 100.0),
            math_cos(rad), math_sin(rad),
            clamp(P.chv_tip, 0.0, 50.0, 35.0) * 0.01,
            clamp(P.chv_height, 4.0, 400.0, 50.0)
        }, "copy", "clamp")
    else
        local rad = clamp(P.spl_angle, -180.0, 180.0, 0.0) * DEG2RAD
        px(obj, sh_name("scn_split_slide", suffix), "object", { buf_a, buf_b }, {
            w, h, t,
            math_floor(clamp(P.spl_count, 2, 64, 10)),
            math_cos(rad), math_sin(rad),
            clamp(P.spl_stagger, 0.0, 85.0, 35.0) * 0.01,
            (P.spl_push ~= 0) and 1.0 or 0.0,
            clamp(P.spl_shadow, 0.0, 1.0, 0.35),
            0.0, 0.0, 0.0
        }, "copy", "clamp")
    end
    obj.draw()
end

function M.tr_ripple_flash(obj, B, buf_a, buf_b, P, suffix)
    obj = (B and B.bind) and B.bind(obj) or obj
    local px = get_px(B)
    local em, eid = tr_ease_params(P)
    local raw = clamp(obj.getvalue("scenechange"), 0.0, 1.0, 0.5)
    local sm = math_floor(clamp(P.sub_mode, 0, 4, 0) + 0.5)
    local ez = math_floor(clamp(P.tr_ease, 0, 4, 2))
    local t, offset, motionTime, reboundSpeed
    if sm == 1 and B and B.whip_motion then
        t, offset, motionTime, reboundSpeed = B.whip_motion(raw,
            function(u) return tr_apply_ease(obj, B, u, ez, P, true) end,
            em == 1 and eid, P.whp_response, P.whp_kick, P.whp_tail, em == 2 and P.ease_slot, obj, true)
    else
        t, offset = clamp(tr_apply_ease(obj, B, raw, ez, P, true), 0, 1, raw), 0
    end
    local w, h = obj.w, obj.h
    if not w or not h or w <= 0 or h <= 0 or (offset == 0 and t <= 1e-4) then obj.draw(); return end
    if not reboundSpeed and offset == 0 and t >= 1.0 - 1e-4 then obj.load("framebuffer"); obj.draw(); return end
    if sm == 0 then
        px(obj, sh_name("scn_organic_ripple", suffix), "object", { buf_a, buf_b }, {
            w, h, t,
            0.5 + clamp(P.geo_cx, -50.0, 50.0, 0.0) * 0.01,
            0.5 + clamp(P.geo_cy, -50.0, 50.0, 0.0) * 0.01,
            clamp(P.geo_freq, 0.0, 24.0, 8.0),
            clamp(P.geo_warp, 0.0, 1.5, 0.35),
            clamp(P.geo_feather, 1.0, 60.0, 12.0) * 0.01,
            clamp(P.geo_refract, 0.0, 1.0, 0.28),
            math_floor(clamp(P.geo_seed, 1, 99999, 2026)),
            0.0, 0.0
        }, "copy", "clamp")
    elseif sm == 1 then
        local rad = clamp(P.whp_angle, -180.0, 180.0, 0.0) * DEG2RAD
        px(obj, sh_name("scn_whip_warp", suffix), "object", { buf_a, buf_b }, {
            w, h, t,
            math_floor(clamp(P.whp_type, 0, 3, 0)),
            math_cos(rad), math_sin(rad),
            clamp(P.whp_blur, 0.0, 2.0, 1.1),
            clamp(P.whp_chroma, 0.0, 2.0, 0.55),
            clamp(P.whp_zoom_amt, 0.2, 4.0, 1.6),
            clamp(obj.frame, 0.0, 1e7, 0.0), offset, math_min(0.5, math_abs(reboundSpeed or 0) * 0.12)
        }, "copy", "clamp")
    elseif sm == 2 then
        local fr, fg, fb = safe_hex_rgb(B, P.fls_col, 1.0, 1.0, 1.0)
        px(obj, sh_name("scn_flash_blink", suffix), "object", { buf_a, buf_b }, {
            t,
            math_floor(clamp(P.fls_type, 0, 2, 0)),
            fr, fg, fb,
            clamp(P.fls_pow, 0.5, 8.0, 3.0),
            math_floor(clamp(P.fls_freq, 1, 24, 6)),
            clamp(P.fls_chroma, 0.0, 1.0, 0.25),
            (P.fls_soft ~= 0) and 1.0 or 0.0,
            clamp(P.fls_accel, -80.0, 80.0, 0.0) * 0.01,
            0.0, 0.0
        }, "copy", "clamp")
    elseif sm == 3 then
        local background = P.dot_mat ~= 0 and tr_backdrop(obj, B, P.dot_mat, P.dot_path, P.dot_layer, P.dot_start) or nil
        local bgr, bgg, bgb = safe_hex_rgb(B, P.dot_bg, 0.96, 0.45, 0.71)
        local dtr, dtg, dtb = safe_hex_rgb(B, P.dot_col, 1.0, 1.0, 1.0)
        local amax = P.dot_ang_max or 180.0
        local dang = clamp(P.dot_ang, -amax, amax, 35.0) * DEG2RAD
        if P.dot_classic and P.dot_classic ~= 0 then
            local seed = math_floor(P.dot_seed)
            local dx, dy = math_cos(dang), -math_sin(dang)
            local diagonal = math_sqrt(w * w + h * h)
            local approach = diagonal * 0.5 * (1 - clamp((t - 0.2) / 0.7, 0, 1, 0))
            local close = math_min(1, t / 0.3)
            local start = P.dot_classic == 1 and diagonal or w * 0.5
            local u = {
                w, h, t, 0, bgr, bgg, bgb, background and 1 or 0, dtr, dtg, dtb, clamp((t - 0.5) / 0.42, 0, 1, 0),
                0, 0, obj.rand(-w * 6 / 11, w * 6 / 11, seed, 0), obj.rand(-h * 6 / 11, h * 6 / 11, seed, 0),
                -dx * approach, -dy * approach, start * (1 - close) + obj.rand(300, 400, seed, 0) * 0.5 * close,
                150 + (math_max(w, h) * 2 / 3 - 150) * math_max(0, (t - 0.7) / 0.3)
            }
            local speed = 0
            for i = 1, math_floor(P.dot_count) * 10 do
                speed = (P.dot_drift + obj.rand(0, math_abs(P.dot_ang), i, seed)) * 5
                local x = obj.rand(-w * 2, w * 2, i, seed * 3) + dx * t * speed
                local y = obj.rand(-h * 2, h * 2, i, seed * 7) + dy * t * speed
                local r = obj.rand(100, 400, i, seed * 11) * 0.5
                if math_abs(x) <= w * 0.5 + r + 1 and math_abs(y) <= h * 0.5 + r + 1 then
                    local k = #u
                    u[k + 1], u[k + 2], u[k + 3], u[k + 4] = x, y, r, (r + 0.5) ^ 2
                    u[4] = u[4] + 1
                end
            end
            local slide = speed * math_max(0, (t - 0.2) / 0.8)
            u[13], u[14] = dx * slide, dy * slide
            for k = #u + 1, 1300 do u[k] = 0 end
            px(obj, sh_name("scn_polka_classic", suffix), "object", { buf_a, buf_b, background or buf_b }, u, "copy", "clamp")
            obj.draw()
            return
        end
        px(obj, sh_name("scn_polka_iris", suffix), "object", { buf_a, buf_b, background or buf_b }, {
            w, h, t,
            clamp(P.dot_count, 3.0, 32.0, 10.0),
            clamp(P.dot_drift, -200.0, 200.0, 60.0),
            clamp(P.dot_iris, 0.0, 100.0, 75.0) * 0.01,
            bgr, bgg, bgb, dtr, dtg, dtb,
            math_floor(clamp(P.dot_seed, 1, 99999, 101)),
            math_cos(dang), -math_sin(dang), background and 1.0 or 0.0
        }, "copy", "clamp")
    else
        px(obj, sh_name("scn_multi_ripple", suffix), "object", { buf_a, buf_b }, {
            w, h, t,
            math_floor(clamp(P.mr_count, 2, 15, 6) + 0.5),
            clamp(P.mr_freq, 1.0, 30.0, 10.0),
            clamp(P.mr_refract, 0.0, 1.0, 0.35),
            clamp(P.mr_stagger, 0.0, 75.0, 45.0) * 0.01,
            clamp(P.mr_feather, 1.0, 40.0, 10.0) * 0.01,
            math_floor(clamp(P.mr_seed, 1, 99999, 303)),
            0.0, 0.0, 0.0
        }, "copy", "clamp")
    end
    obj.draw()
end

local LENS_STYLES = {
    { 180, 1.00,   0,  0.00, 1,  0.00,    0, 0.0,  0, 0.015, 1.6 },
    {   0, 1.00,   0,  0.00, 1,  0.00,    0, 0.0,  0, 0.015, 1.6 },
    { -90, 1.00,   0,  0.00, 1,  0.00,    0, 0.0,  0, 0.015, 1.6 },
    {  90, 1.00,   0,  0.00, 1,  0.00,    0, 0.0,  0, 0.015, 1.6 },
    { 180, 1.65, -10, -0.18, 1,  0.55,    0, 0.0,  9, 0.060, 3.2 },
    {   0, 1.65,  10, -0.18, 1,  0.55,    0, 0.0,  9, 0.060, 3.2 },
    { -35, 1.35,  28,  0.32, 2,  0.85,   18, 0.0, 14, 0.065, 3.0 },
    {   0, 0.00,   0,  3.20, 3,  0.82,    0, 0.0, 12, 0.095, 2.7 },
    {   0, 0.00,   0, -3.20, 2,  0.90,    0, 0.0, 12, 0.095, 2.7 },
    {   0, 0.00, 180,  0.00, 1,  0.00,    0, 0.0,  3, 0.055, 2.2 },
    {   0, 0.00,-180,  0.00, 1,  0.00,    0, 0.0,  3, 0.055, 2.2 },
    {   0, 0.00, 270,  2.50, 1,  0.30,    0, 0.0, 10, 0.055, 2.8 },
    {   0, 0.00,  45,  1.85, 3,  0.65,  310, 0.0, 14, 0.050, 2.2 },
    {   0, 0.00, -45, -1.85, 2,  0.85, -310, 0.0, 14, 0.050, 2.2 },
    {   0, 1.30,  -8,  0.00, 2,  1.00,    0, 0.0, 10, 0.075, 2.7 },
    { 180, 2.50,   0,  0.00, 1, -0.30,    0, 2.0,  4, 0.025, 2.0 },
    {   0, 0.00, 270,  0.40, 1,  0.20,   22, 3.0,  6, 0.020, 2.0 },
    { -90, 1.40,   0, -0.30, 3,  0.45,    0, 0.0, 46, 0.080, 3.5 },
    {   0, 0.00,   0,  0.00, 4,  0.70,    0, 0.0,  0, 0.040, 2.0, 0, 135 },
    { 180, 1.20,  -4,  0.00, 4,  0.60,    0, 0.0,  7, 0.045, 2.6, 1, 140 },
    {   0, 1.20,   4,  0.00, 4,  0.60,    0, 0.0,  7, 0.045, 2.6, 1, 140 },
    {   0, 0.00,   0,  1.35, 4,  0.80,    0, 0.0,  9, 0.050, 2.3, 0, 145 },
    {   0, 0.00, 180,  0.55, 4,  0.55,   15, 0.0,  5, 0.045, 2.4, 0, 125 }
}

function M.tr_lens_slide(obj, B, a, b, P, suffix)
    obj = (B and B.bind) and B.bind(obj) or obj
    local px = get_px(B)
    local em, eid = tr_ease_params(P)
    local style = LENS_STYLES[1 + math_floor(clamp(P.ls_style, 0, #LENS_STYLES - 1, 4))]
    local raw = clamp(obj.getvalue("scenechange"), 0, 1, 0.5)
    local w, h = obj.w, obj.h
    if not w or not h or w < 1 or h < 1 or raw <= 0 then obj.draw(); return end
    if raw >= 1 then obj.load("framebuffer"); obj.draw(); return end
    local function camera_phase(u)
        if em ~= 0 and B and B.motion_ease then
            return B.motion_ease(obj, u, em, eid, P.ease_slot, P.ease_x1, P.ease_y1, P.ease_x2, P.ease_y2)
        end
        local speed = clamp(P.ls_speed, 0, 200, 100) * 0.01
        local glide = P.ls_response == 3 and math_min(1, clamp(P.ls_kick, 0, 30, 8) * 0.125) or 0
        local boost = 1 + glide * (0.55 + 1.35 * math_max(0, speed - 1) ^ 2)
        local k = 1 + (style[11] - 1) * speed * boost
        local pa, pb = u ^ k, (1 - u) ^ k
        local phase = pa / (pa + pb)
        return phase, k * phase * (1 - phase) / math_max(1e-9, u * (1 - u))
    end
    local t, offset, motionTime, reboundSpeed, glideRate
    if B and B.whip_motion then
        t, offset, motionTime, reboundSpeed, glideRate = B.whip_motion(raw, camera_phase, em == 1 and eid,
            P.ls_response, P.ls_kick, P.ls_tail, em == 2 and P.ease_slot, obj)
    else
        t, offset, motionTime = clamp(camera_phase(raw), 0, 1, raw), 0, raw
    end
    local choice = math_floor(clamp(P.ls_lens, 0, 4, 0))
    local lens = choice == 0 and style[5] or choice
    if not reboundSpeed and offset == 0 and lens ~= 4 then
        if t <= 0 then obj.draw(); return end
        if t >= 1 then obj.load("framebuffer"); obj.draw(); return end
    end
    local weight = clamp(P.ls_strength, 0, 200, 100) * 0.01
    if P.ls_signal and P.ls_signal > 0 and B and B.frame_audio_level then
        local level = B.frame_audio_level(obj, P.ls_signal)
        weight = math_min(2, weight * (1 + level * clamp(P.ls_boost, 0, 300, 100) * 0.01))
    end
    local recoil = math_min(0.5, math_abs(reboundSpeed or 0) * 0.12)
    local pulse = math_max((4 * t * (1 - t)) ^ 2, recoil)
    local angle = math_rad(style[1] + clamp(P.ls_angle, -180, 180, 0))
    local ax, ay = math_cos(angle), math_sin(angle)
    local distance = (style[2] + clamp(P.ls_dist, -300, 300, 0) * 0.01) * weight
    if distance < 0 then ax, ay, distance = -ax, -ay, -distance end
    local span = math_abs(ax) * w + math_abs(ay) * h
    local spin = math_rad(style[3] + clamp(P.ls_spin, -720, 720, 0)) * weight
    local zoom = clamp((style[4] + clamp(P.ls_zoom, -4, 4, 0)) * weight, -5, 5)
    if motionTime == 1 and distance == 0 and spin == 0 and zoom == 0 then zoom = 1.5 * weight end
    local base = choice ~= 0 and style[6] == 0 and 0.6 or style[6]
    local adjust = clamp(P.ls_distort, -200, 200, 0) * 0.01
    local distortion = (base + adjust) * pulse * weight
    local halfFov = 1.28
    local dx, dy, stretchScale = 0, 0, 1
    if lens == 4 then
        local automatic = choice == 0
        local dir = automatic and style[12] or clamp(P.ls_axis, 0, 3, 0)
        if dir == 1 then dx, dy = ax, ay
        elseif dir == 2 then dx = 1
        elseif dir == 3 then dy = 1 end
        local clock = automatic and 0 or clamp(P.ls_clock, 0, 2, 0)
        local envelope = 1
        if clock ~= 2 then
            local duration = automatic and 1 or clamp(P.ls_span, 1, 100, 100) * 0.01
            local u = math_min(1, math_abs(2 * (clock == 1 and t or motionTime or raw) - 1) / duration)
            envelope = math_max((1 - u * u) ^ 2, recoil)
            if automatic and glideRate and distance > 0 then envelope = math_sqrt(envelope * pulse) end
        end
        local fov = automatic and style[13] or clamp(P.ls_fov, 0, 175, 125)
        local fit = automatic and 0 or clamp(P.ls_fit, 0, 100, 0) * 0.01
        distortion = math_tan(math_rad(fov * 0.5)) * (1 + 0.5 * adjust) ^ 2 * weight * envelope
        halfFov = math_atan(distortion)
        if halfFov > 1e-6 then stretchScale = 1 + fit * (distortion / halfFov - 1) end
    elseif lens > 1 then
        if distortion < 0 then lens, distortion = 5 - lens, -distortion end
        if distortion > 1 then
            halfFov = math_min(1.5, math_atan(math_tan(halfFov) * distortion))
            distortion = 1.0
        end
    end
    local twist = math_rad(style[7] + clamp(P.ls_twist, -720, 720, 0)) * pulse * weight
    local tiles = math_max(0.125, 1.0 + (style[8] + clamp(P.ls_tile, -6, 8, 0)) * pulse * weight)
    local rgb = (style[9] + clamp(P.ls_rgb, -128, 128, 0)) * pulse * weight
    local exposure = pulse
    if glideRate then
        local edge = math_min(1, 8 * math_min(raw, 1 - raw))
        exposure = math_min(2.5, glideRate / 2.25) * edge * edge * (3 - 2 * edge)
    end
    local shutter = P.ls_samples == 0 and 0 or math_min(0.32, style[10] * clamp(P.ls_trail, 0, 250, 100) * 0.01 * exposure)
    px(obj, sh_name("scn_lens_slide", suffix), "object", { a, b }, {
        w, h, t, clamp(P.ls_blend, 0, 100, 10) * 0.005,
        0.5 + clamp(P.ls_x, -50, 50, 0) * 0.01, 0.5 + clamp(P.ls_y, -50, 50, 0) * 0.01,
        ax * span * distance / w, ay * span * distance / h,
        ax, ay, math_min(1, distance), clamp(P.ls_edge, 0, 2, 0),
        spin, zoom, twist, tiles,
        lens, distortion, halfFov, math_tan(halfFov),
        shutter, math_floor(clamp(P.ls_samples, 1, 32, 8)), rgb, math_min(1, weight),
        offset, dx, dy, stretchScale
    }, "copy", "clamp")
    obj.draw()
end

-- ============================================================================
-- 2. Mask Runtimes (@Aul2Box_Mask.anm2)
-- ============================================================================

local function quat_rot_3d(qw, qx, qy, qz, vx, vy, vz)
    local tx = 2.0 * (qy * vz - qz * vy)
    local ty = 2.0 * (qz * vx - qx * vz)
    local tz = 2.0 * (qx * vy - qy * vx)
    return vx + qw * tx + (qy * tz - qz * ty),
           vy + qw * ty + (qz * tx - qx * tz),
           vz + qw * tz + (qx * ty - qy * tx)
end

local function mask_resolve_luma_slot(obj, B, slot, path)
    if raw_type(path) == "number" or (raw_type(path) == "string" and path ~= "") then
        local bmod = B or safe_require_local(obj, "aul2box")
        local map = bmod and bmod.external_map and bmod.external_map(obj, path)
        return map ~= nil, map or "object", 0
    end
    local bmod = B or safe_require_local(obj, "aul2box")
    local meta = bmod and bmod.bus and bmod.bus.render_buffer(obj, slot, true)
    if meta then return true, meta.name, safe_int(meta.channel, 0, 4, 0) end
    return false, "object", 0
end

local function mask_dot_args(P, args, shift, circle)
    local n = #args
    local override = circle and P.hm_preset == 1 and safe_int(P.pm_coverage, 0, 2, 0) or 0
    local enabled = circle and (override == 2 or (override == 0 and (P.dot_coverage == true or P.dot_coverage == 1)))
    args[n] = enabled and 1 or 0
    if not enabled then
        for i = 1, 16 do args[n + i] = 0 end
        return args
    end
    local function cap(r, h)
        if r <= h then return 0 end
        return r * r * math_acos(h / r) - h * math_sqrt(r * r - h * h)
    end
    local a = 0.5 * math_sqrt(1 + shift * shift)
    local b = 0.5 * math_sqrt(1 + (1 - shift) ^ 2)
    args[n + 1], args[n + 16] = 2 * a * b, 0.5
    for k = 1, 14 do
        local target = 1 - (1 - math_pi * 0.25) * (k / 15) ^ 2
        local lo, hi = 0.5, args[n + k]
        for _ = 1, 16 do
            local r = (lo + hi) * 0.5
            local area = math_pi * r * r - 2 * (cap(r, 0.5) + cap(r, a) + cap(r, b))
            if area < target then lo = r else hi = r end
        end
        args[n + 1 + k] = (lo + hi) * 0.5
    end
    return args
end

function M.mask_halftone(obj, B, P, suffix)
    obj = (B and B.bind) and B.bind(obj) or obj
    local px = get_px(B)
    local last = get_last(B, false)
    local em, eid = tr_ease_params(P)
    local motion_time = obj.time
    local progress, pm_prog = P.progress, P.pm_prog
    if em and em ~= 0 then
        local bmod = B or require("aul2box")
        motion_time = bmod.motion_time(obj, em, eid, P.ease_slot, P.ease_x1, P.ease_y1, P.ease_x2, P.ease_y2)
        local function ease_percent(v)
            return bmod.motion_ease(obj, v * 0.01, em, eid, P.ease_slot, P.ease_x1, P.ease_y1, P.ease_x2, P.ease_y2) * 100
        end
        progress = ease_percent(progress)
        pm_prog = ease_percent(pm_prog)
    end
    local w, h = obj.w, obj.h
    if not (w and h and w > 0 and h > 0 and w < 65536 and h < 65536) then return end
    local preset = safe_int(P.hm_preset, 0, 2, 0)
    if preset == 1 then
        local sh   = safe_int(P.pm_shape, 0, 4, 0)
        local ap   = safe_int(P.pm_appear, 0, 7, 0)
        local od   = safe_int(P.pm_order, 0, 3, 0)
        local prog = safe_num(pm_prog, 0.0, 100.0, 50.0) * 0.01
        local indv = safe_num(P.pm_indv, 0.0, 100.0, 0.0) * 0.01
        local onum = safe_int(obj.num, 1, 10000, 1)
        local oidx = safe_int(obj.index, 0, onum - 1, 0)
        if onum > 1 and indv > 1e-4 then
            local span_i = 1.0 - indv * ((onum - 1.0) / onum)
            local off_i  = (oidx / onum) * indv
            prog = math_max(0.0, math_min(1.0, (prog - off_i) / math_max(span_i, 0.02)))
        end
        local cell = safe_num(P.pm_cell, 4.0, 300.0, 40.0)
        local a1   = safe_num(P.pm_ang1, -3600.0, 3600.0, 0.0) * DEG2RAD
        local a2   = safe_num(P.pm_ang2, -3600.0, 3600.0, 90.0) * DEG2RAD
        local dirA = safe_num(P.pm_dir, -3600.0, 3600.0, 0.0) * DEG2RAD
        local brk  = safe_num(P.pm_brick, 0.0, 100.0, 0.0) * 0.01
        local sx   = safe_num(P.pm_sx, -100.0, 100.0, 0.0) * 0.01
        local sy   = safe_num(P.pm_sy, -100.0, 100.0, 0.0) * 0.01
        local stg  = safe_num(P.pm_stagger, 0.0, 95.0, 45.0) * 0.01
        local sft  = safe_num(P.pm_soft, 0.0, 100.0, 8.0) * 0.01
        local rnd  = safe_num(P.pm_rand, 0.0, 100.0, 0.0) * 0.01
        local sd   = safe_int(P.pm_seed, 0, 99999, 1)
        local rord = (P.pm_rev_ord and P.pm_rev_ord ~= 0) and 1.0 or 0.0
        local inv  = (P.pm_inv and P.pm_inv ~= 0) and 1.0 or 0.0
        local slot = safe_int(P.pm_slot, 1, 16, 1)
        local done = false
        local shn = sh_name("ps_poly_mosaic_mask", suffix)
        if od == 3 then
            local has_luma, cname, lch = mask_resolve_luma_slot(obj, B, slot, P.pm_file_use == 1 and P.pm_file_layer or P.pm_file)
            if has_luma then
                local ok = pcall(px, obj, shn, "object", { "object", cname }, mask_dot_args(P, {
                    w, h, sh, ap, od, prog, cell, a1, a2, dirA, brk, sx, sy, stg, sft, rnd, sd, rord, inv, 1.0, lch, 0.0, 0.0, 0.0
                }, brk, sh == 3), "copy", "clamp")
                if ok then done = true end
            end
        end
        if not done then
            last(obj, shn, "object", { "object", "object" }, mask_dot_args(P, {
                w, h, sh, ap, od, prog, cell, a1, a2, dirA, brk, sx, sy, stg, sft, rnd, sd, rord, inv, 0.0, 0.0, 0.0, 0.0, 0.0
            }, brk, sh == 3), "copy", "clamp")
        end
    elseif preset == 2 then
        local op = safe_int(P.pr_op, 0, 12, 0)
        local is_filter = (raw_type(obj.getinfo) == "function") and (obj.getinfo("filter") == true) or false
        local is_saving = (raw_type(obj.getinfo) == "function") and (obj.getinfo("saving") == true) or false
        local bmod = B or safe_require_local(obj, "aul2box")
        local bus = bmod.bus
        local chain = bus.raw()
        local poly = chain.extra_polygon or {}
        chain.extra_polygon = poly
        local key = bus.render_key(obj, tbl_concat({ obj.id or 0, obj.layer or 0, obj.index or 0 }, "/"))
        local prior = poly[key]
        if prior and not prior:matches(obj) then prior = nil end
        if P.pr_send ~= 1 then poly[key] = nil end
        if op == 6 and P.pr_send ~= 1 and not is_filter and raw_type(obj.effect) == "function" then
            obj.effect()
            local nw, nh = tonumber(obj.w), tonumber(obj.h)
            if nw and nh and nw == nw and nh == nh and nw > 0 and nh > 0 and nw < 65536 and nh < 65536 then
                w, h = nw, nh
            end
        end
        local n = safe_int(P.pr_n, 3, 16, 5)
        local hw, hh = w * 0.5, h * 0.5
        local r0 = math_min(hw, hh) * 0.62
        local def_pts = {}
        for i = 1, n do
            local a = (i - 1) * (2.0 * math_pi / n) - math_pi * 0.5
            def_pts[i * 2 - 1] = math_cos(a) * r0
            def_pts[i * 2]     = math_sin(a) * r0
        end
        local init_pts = {}
        local raw_pts = P.get_pr_pts and P.get_pr_pts() or P.pr_pts
        local cur_tbl = (raw_type(raw_pts) == "table") and raw_pts or nil
        for i = 1, n do
            local xi, yi = i * 2 - 1, i * 2
            init_pts[xi] = (cur_tbl and raw_type(cur_tbl[xi]) == "number") and safe_num(cur_tbl[xi], -8192.0, 8192.0, def_pts[xi]) or def_pts[xi]
            init_pts[yi] = (cur_tbl and raw_type(cur_tbl[yi]) == "number") and safe_num(cur_tbl[yi], -8192.0, 8192.0, def_pts[yi]) or def_pts[yi]
        end
        if P.pr_guide and P.pr_guide ~= 0 and not is_saving and raw_type(obj.setanchor) == "function" then
            obj.setanchor("pr_pts", n, "loop", "color", 0x38bdf8, init_pts)
        end
        local live_pts = P.get_pr_pts and P.get_pr_pts() or P.pr_pts
        local pts = (raw_type(live_pts) == "table" and #live_pts >= n * 2) and live_pts or init_pts
        if prior or P.pr_send == 1 then
            local joined = prior and prior.points or {}
            for j = 1, math_min(8192 - #joined, n * 2) do
                joined[#joined + 1] = safe_num(pts[j], -8192, 8192, def_pts[j])
            end
            if P.pr_send == 1 then
                poly[key] = bus.stamp_render({ points = joined }, obj)
                return
            end
            pts, n = joined, #joined / 2
        end
        local coords_local, cb_verts = {}, {}
        local cx, cy = 0.0, 0.0
        local max_i = math_max(96, n)
        for i = 1, max_i do
            if i <= n then
                local lx = safe_num(pts[i * 2 - 1], -8192.0, 8192.0, def_pts[i * 2 - 1])
                local ly = safe_num(pts[i * 2],     -8192.0, 8192.0, def_pts[i * 2])
                coords_local[i * 2 - 1] = lx
                coords_local[i * 2]     = ly
                cx = cx + lx; cy = cy + ly
                if i <= 96 then cb_verts[i * 2 - 1] = lx + hw; cb_verts[i * 2] = ly + hh end
            elseif i <= 96 then
                cb_verts[i * 2 - 1] = 0.0; cb_verts[i * 2] = 0.0
            end
        end
        cx, cy = cx / n, cy / n
        local str   = safe_num(P.pr_str, 0.0, 100.0, 65.0) * 0.01
        local rad   = safe_num(P.pr_rad, 1.0, 120.0, 16.0)
        local fth   = safe_num(P.pr_fth, 0.0, 100.0, 3.0)
        local inv   = (P.pr_inv and P.pr_inv ~= 0) and 1.0 or 0.0
        local cr, cg, cb = unpack_rgb01(P.pr_col, 0x38bdf8)
        local erase = (P.pr_erase and P.pr_erase ~= 0) and 1.0 or 0.0
        local mx    = safe_num(P.pr_mx, -2000.0, 2000.0, 0.0)
        local my    = safe_num(P.pr_my, -2000.0, 2000.0, 0.0)
        local lslot = safe_int(P.pr_lslot, 0, 16, 0)
        local lth   = safe_num(P.pr_lth, 0.0, 100.0, 50.0) * 0.01
        local has_luma, cname, lch = false, "object", 0
        if lslot >= 1 or (P.pr_file_use == 1 or (raw_type(P.pr_file) == "string" and P.pr_file ~= "")) then
            has_luma, cname, lch = mask_resolve_luma_slot(obj, B, lslot, P.pr_file_use == 1 and P.pr_file_layer or P.pr_file)
        end
        local phue = safe_num(P.pr_hue, -180.0, 180.0, 0.0) / 360.0
        local psat = safe_num(P.pr_sat, 0.0, 300.0, 130.0) * 0.01
        local pbri = safe_num(P.pr_bri, 0.0, 300.0, 110.0) * 0.01
        local pcnt = safe_num(P.pr_cnt, 0.0, 300.0, 115.0) * 0.01
        local vspd = safe_num(P.pr_vspd, 0.0, 30.0, 8.0)
        local vt   = safe_num(motion_time, 0.0, 1e6, 0.0) * vspd * 6.2831853
        local vamp = rad * str
        local vibx = (math_sin(vt * 1.73 + 0.4) + 0.5 * math_cos(vt * 3.11 + 1.2)) * vamp * 0.65
        local viby = (math_cos(vt * 2.19 + 0.9) + 0.5 * math_sin(vt * 3.83 + 2.1)) * vamp * 0.65
        local cb_args = {
            w, h, op, math_min(n, 96), str, rad, fth, inv,
            cr, cg, cb, erase, mx, my, has_luma and 1.0 or 0.0, lch,
            lth, phue, psat, pbri, pcnt, vibx, viby, 0.0, 0.0, 0.0, 0.0, 0.0
        }
        for i = 1, 192 do cb_args[#cb_args + 1] = cb_verts[i] end
        if op ~= 6 then
            local shn = sh_name("ps_poly_region_fx", suffix)
            local done = false
            if has_luma then
                local ok = pcall(px, obj, shn, "object", { "object", cname }, cb_args, "copy", "clamp")
                if ok then done = true end
            end
            if not done then
                cb_args[15] = 0.0; cb_args[16] = 0.0
                last(obj, shn, "object", { "object", "object" }, cb_args, "copy", "clamp")
            end
            return
        end
        local tris = nil
        if bmod and raw_type(bmod.earcut) == "function" then
            local ok_e, res_e = pcall(bmod.earcut, coords_local, nil, 2)
            if ok_e and raw_type(res_e) == "table" and #res_e >= 3 then tris = res_e end
        end
        if not tris then
            tris = {}
            for k = 2, n - 1 do tris[#tris + 1] = 1; tris[#tris + 1] = k; tris[#tris + 1] = k + 1 end
        end
        local thick = safe_num(P.pr_thick, 0.0, 300.0, 28.0)
        local rx_r = safe_num(P.pr_rx, -180.0, 180.0, 0.0) * DEG2RAD * 0.5
        local ry_r = safe_num(P.pr_ry, -180.0, 180.0, 0.0) * DEG2RAD * 0.5
        local cxr, sxr, cyr, syr = math_cos(rx_r), math_sin(rx_r), math_cos(ry_r), math_sin(ry_r)
        local qw, qx, qy, qz = cxr * cyr, sxr * cyr, cxr * syr, -sxr * syr
        local fnx, fny, fnz = quat_rot_3d(qw, qx, qy, qz, 0.0, 0.0, -1.0)
        local bdx, bdy, bdz = quat_rot_3d(qw, qx, qy, qz, 0.0, 0.0, thick)
        local invW, invH = 1.0 / w, 1.0 / h
        local side_v, svn = {}, 0
        local front_v, fvn = {}, 0
        local back_v, bvn = {}, 0
        if thick > 0.2 then
            for k = 1, n do
                local kn = (k < n) and (k + 1) or 1
                local lx0, ly0 = coords_local[k * 2 - 1], coords_local[k * 2]
                local lx1, ly1 = coords_local[kn * 2 - 1], coords_local[kn * 2]
                local ex, ey = lx1 - lx0, ly1 - ly0
                local elen = math_sqrt(ex * ex + ey * ey)
                if elen > 1e-4 then
                    local enx, eny, enz = quat_rot_3d(qw, qx, qy, qz, ey / elen, -ex / elen, 0.0)
                    local lit = 0.35 + 0.65 * math_max(0.0, enx * -0.45 + eny * -0.55 + enz * -0.70)
                    local sr, sg, sb = math_min(1.0, cr * lit), math_min(1.0, cg * lit), math_min(1.0, cb * lit)
                    local tx0, ty0, tz0 = quat_rot_3d(qw, qx, qy, qz, lx0 - cx, ly0 - cy, 0.0)
                    local tx1, ty1, tz1 = quat_rot_3d(qw, qx, qy, qz, lx1 - cx, ly1 - cy, 0.0)
                    local fx0, fy0, fz0 = cx + mx + tx0, cy + my + ty0, tz0
                    local fx1, fy1, fz1 = cx + mx + tx1, cy + my + ty1, tz1
                    svn = svn + 1; side_v[svn] = { fx0, fy0, fz0, sr, sg, sb, 1.0 }
                    svn = svn + 1; side_v[svn] = { fx0 + bdx, fy0 + bdy, fz0 + bdz, sr, sg, sb, 1.0 }
                    svn = svn + 1; side_v[svn] = { fx1 + bdx, fy1 + bdy, fz1 + bdz, sr, sg, sb, 1.0 }
                    svn = svn + 1; side_v[svn] = { fx1, fy1, fz1, sr, sg, sb, 1.0 }
                end
            end
        end
        for k = 1, #tris, 3 do
            local i0, i1, i2 = tris[k], tris[k + 1], tris[k + 2]
            if i0 and i1 and i2 and i0 <= n and i1 <= n and i2 <= n then
                local lx0, ly0 = coords_local[i0 * 2 - 1], coords_local[i0 * 2]
                local lx1, ly1 = coords_local[i1 * 2 - 1], coords_local[i1 * 2]
                local lx2, ly2 = coords_local[i2 * 2 - 1], coords_local[i2 * 2]
                local tx0, ty0, tz0 = quat_rot_3d(qw, qx, qy, qz, lx0 - cx, ly0 - cy, 0.0)
                local tx1, ty1, tz1 = quat_rot_3d(qw, qx, qy, qz, lx1 - cx, ly1 - cy, 0.0)
                local tx2, ty2, tz2 = quat_rot_3d(qw, qx, qy, qz, lx2 - cx, ly2 - cy, 0.0)
                local u0, v0 = math_max(0.0, math_min(1.0, (lx0 + hw) * invW)), math_max(0.0, math_min(1.0, (ly0 + hh) * invH))
                local u1, v1 = math_max(0.0, math_min(1.0, (lx1 + hw) * invW)), math_max(0.0, math_min(1.0, (ly1 + hh) * invH))
                local u2, v2 = math_max(0.0, math_min(1.0, (lx2 + hw) * invW)), math_max(0.0, math_min(1.0, (ly2 + hh) * invH))
                fvn = fvn + 1; front_v[fvn] = { cx + mx + tx0, cy + my + ty0, tz0, u0, v0, fnx, fny, fnz }
                fvn = fvn + 1; front_v[fvn] = { cx + mx + tx1, cy + my + ty1, tz1, u1, v1, fnx, fny, fnz }
                fvn = fvn + 1; front_v[fvn] = { cx + mx + tx2, cy + my + ty2, tz2, u2, v2, fnx, fny, fnz }
                if thick > 0.2 then
                    bvn = bvn + 1; back_v[bvn] = { cx + mx + tx0 + bdx, cy + my + ty0 + bdy, tz0 + bdz, u0, v0, -fnx, -fny, -fnz }
                    bvn = bvn + 1; back_v[bvn] = { cx + mx + tx2 + bdx, cy + my + ty2 + bdy, tz2 + bdz, u2, v2, -fnx, -fny, -fnz }
                    bvn = bvn + 1; back_v[bvn] = { cx + mx + tx1 + bdx, cy + my + ty1 + bdy, tz1 + bdz, u1, v1, -fnx, -fny, -fnz }
                end
            end
        end
        local function draw_batched(verts, arity)
            local vn = #verts
            if vn < arity then return end
            local limit = 3072
            if vn <= limit then obj.drawpoly(verts, arity, 1.0); return end
            for s = 1, vn, limit do
                local e = math_min(vn, s + limit - 1)
                local chunk = {}
                for k = s, e do chunk[#chunk + 1] = verts[k] end
                if #chunk >= arity then obj.drawpoly(chunk, arity, 1.0) end
            end
        end
        local function draw_order()
            if fnz <= 0.0 then
                draw_batched(back_v, 3); draw_batched(side_v, 4); draw_batched(front_v, 3)
            else
                draw_batched(front_v, 3); draw_batched(side_v, 4); draw_batched(back_v, 3)
            end
        end
        if is_filter then
            obj.copybuffer("cache:aul2_pr_orig", "object")
            obj.setoption("drawtarget", "tempbuffer", w, h)
            obj.clearbuffer("tempbuffer", w, h)
            if erase < 0.5 then obj.draw(); obj.copybuffer("object", "cache:aul2_pr_orig") end
            draw_order()
            obj.copybuffer("object", "tempbuffer")
            obj.setoption("drawtarget", "framebuffer")
        else
            if erase < 0.5 then
                obj.copybuffer("cache:aul2_pr_orig", "object")
                obj.draw()
                obj.copybuffer("object", "cache:aul2_pr_orig")
            end
            draw_order()
        end
    else
        local sh   = safe_int(P.ht_shape, 0, 7, 0)
        local drv  = safe_int(P.ht_driver, 0, 6, 0)
        local slot = safe_int(P.luma_slot, 1, 16, 1)
        local pit  = safe_num(P.dot_size, 2.0, 160.0, 16.0)
        local pang = safe_num(P.pat_ang, -360.0, 360.0, 0.0) * DEG2RAD
        local gang = safe_num(P.grad_ang, -360.0, 360.0, 0.0) * DEG2RAD
        local prog = safe_num(progress, 0.0, 100.0, 50.0) * 0.01
        local fth  = safe_num(P.feather, 0.0, 100.0, 50.0) * 0.01
        local inv  = (P.invert_m and P.invert_m ~= 0) and 1.0 or 0.0
        local sx   = safe_num(P.ht_sx, -100.0, 100.0, 0.0) * 0.01
        local sy   = safe_num(P.ht_sy, -100.0, 100.0, 0.0) * 0.01
        local brk  = safe_num(P.ht_brick, 0.0, 100.0, 0.0) * 0.01
        local rnd  = safe_num(P.ht_rand, 0.0, 100.0, 0.0) * 0.01
        local sd   = safe_int(P.ht_seed, 0, 99999, 1)
        local done = false
        local shn = sh_name("alpha_halftone_mask", suffix)
        if drv == 3 or drv == 4 then
            local has_luma, cname, lch = mask_resolve_luma_slot(obj, B, slot, P.ht_file_use == 1 and P.ht_file_layer or P.ht_file)
            if has_luma then
                local ok = pcall(px, obj, shn, "object", { "object", cname }, mask_dot_args(P, {
                    w, h, sh, drv, pit, pang, gang, prog, fth, inv, 1.0, lch, sx, sy, brk, rnd, sd, 0.0, 0.0, 0.0
                }, brk, sh == 0), "copy", "clamp")
                if ok then done = true end
            end
        end
        if not done then
            last(obj, shn, "object", { "object", "object" }, mask_dot_args(P, {
                w, h, sh, drv, pit, pang, gang, prog, fth, inv, 0.0, 0.0, sx, sy, brk, rnd, sd, 0.0, 0.0, 0.0
            }, brk, sh == 0), "copy", "clamp")
        end
    end
end

function M.mask_geom(obj, B, P, suffix)
    local px = get_px(B)
    local last = get_last(B, false)
    local em, eid = tr_ease_params(P)
    local motion_time = obj.time
    local gm_param1 = P.gm_param1
    if em and em ~= 0 then
        local bmod = B or require("aul2box")
        if P.gm_type == 6 and P.timing_scope ~= 2 then
            motion_time = bmod.motion_time(obj, em, eid, P.ease_slot, P.ease_x1, P.ease_y1, P.ease_x2, P.ease_y2)
        end
        if P.gm_type ~= 6 or P.timing_scope ~= 1 then
            gm_param1 = bmod.motion_ease(obj, gm_param1 * 0.01, em, eid, P.ease_slot, P.ease_x1, P.ease_y1, P.ease_x2, P.ease_y2) * 100
        end
    end
    local w, h = obj.w, obj.h
    if not (w and h and w > 0 and h > 0 and w < 65536 and h < 65536) then return end
    local mtype = safe_int(P.gm_type, 0, 7, 0)
    local p1 = safe_num(gm_param1, 0.0, 100.0, 25.0) * 0.01
    local ring_w = safe_num(P.gm_ring_w, 0.0, 500.0, 0.0)
    local cols = safe_num(P.gm_cols, 1.0, 64.0, 6.0)
    local rows = safe_num(P.gm_rows, 1.0, 64.0, 4.0)
    local ang = safe_num(P.gm_angle, -360.0, 360.0, 0.0) * DEG2RAD
    local fth = safe_num(P.gm_feather, 0.0, 100.0, 1.5)
    local sd = safe_int(P.gm_seed, 0, 9999, 1)
    local inv = (P.gm_invert and P.gm_invert ~= 0) and 1.0 or 0.0
    local cur_t = safe_num(motion_time, 0.0, 1e6, 0.0)
    local nvx = safe_num(P.gm_nvx, -20.0, 20.0, 0.0) * cur_t
    local nvy = safe_num(P.gm_nvy, -20.0, 20.0, 0.0) * cur_t
    local nvt = safe_num(P.gm_nvt, -20.0, 20.0, 0.0) * cur_t
    local mx = safe_num(P.gm_mx, -4000.0, 4000.0, 0.0)
    local my = safe_num(P.gm_my, -4000.0, 4000.0, 0.0)
    local msc = safe_num(P.gm_mscale, 10.0, 500.0, 100.0) * 0.01
    local mdil = safe_num(P.gm_mdilate, -40.0, 40.0, 0.0)
    local mamt = safe_num(P.gm_mamt, 0.0, 100.0, 100.0) * 0.01
    local done = false
    local shn = sh_name("geom_pattern_mask", suffix)
    if mtype == 7 then
        local slot = safe_int(P.gm_slot, 1, 16, 1)
        local cname, has_luma, lch = nil, false, 0
        if P.gm_file_use == 1 or (raw_type(P.gm_file) == "string" and P.gm_file ~= "") then
            local bmod = B or safe_require_local(obj, "aul2box")
            cname = bmod and bmod.external_map and bmod.external_map(obj, P.gm_file_use == 1 and P.gm_file_layer or P.gm_file)
            has_luma = cname ~= nil
        else
            local bmod = B or safe_require_local(obj, "aul2box")
            local meta = bmod and bmod.bus and bmod.bus.render_buffer(obj, slot, true)
            if meta then cname, has_luma, lch = meta.name, true, safe_int(meta.channel, 0, 4, 0) end
        end
        if has_luma then
            local ok = pcall(px, obj, shn, "object", { "object", cname }, {
                w, h, mtype, p1, cols, rows, ang, fth, sd, inv, 1.0, lch,
                ring_w, nvx, nvy, nvt, mx, my, msc, mdil, mamt, 0.0, 0.0, 0.0
            }, "copy", "clamp")
            if ok then done = true end
        end
    end
    if not done then
        last(obj, shn, "object", { "object", "object" }, {
            w, h, mtype, p1, cols, rows, ang, fth, sd, inv, 0.0, 0.0,
            ring_w, nvx, nvy, nvt, mx, my, msc, mdil, mamt, 0.0, 0.0, 0.0
        }, "copy", "clamp")
    end
end

function M.mask_analytic_wipe(obj, B, P, suffix)
    local px = get_px(B)
    local last = get_last(B, false)
    local em, eid = tr_ease_params(P)
    local wipe_progress, wipe_af2, ring_ease = P.wipe_progress, P.wipe_af2, nil
    if em and em ~= 0 then
        local bmod = B or require("aul2box")
        local function ease_percent(v)
            return bmod.motion_ease(obj, v * 0.01, em, eid, P.ease_slot, P.ease_x1, P.ease_y1, P.ease_x2, P.ease_y2) * 100
        end
        if P.wipe_type == 5 then ring_ease = ease_percent else wipe_progress = ease_percent(wipe_progress) end
        wipe_af2 = ease_percent(wipe_af2)
    end
    local w, h = obj.w, obj.h
    if not (w and h and w > 0 and h > 0 and w < 65536 and h < 65536) then return end
    local wt = safe_int(P.wipe_type, 0, 6, 0)
    if wt == 0 and P.wipe_sym and P.wipe_sym ~= 0 then wt = 2 end
    if wt ~= 4 and raw_type(obj.setanchor) == "function" then
        obj.setanchor("wipe_cx,wipe_cy", 0, "small")
    end
    local wcx, wcy = P.wipe_cx, P.wipe_cy
    if P.get_center then wcx, wcy = P.get_center() end
    local ang_deg = safe_num(P.wipe_angle, -3600.0, 3600.0, 0.0)
    local ang_rad = ang_deg * DEG2RAD
    if wt == 3 and P.wipe_auto_diag and P.wipe_auto_diag ~= 0 then
        ang_rad = math_atan2(h, w) + ang_rad
    end
    local end_span = wt == 4 and safe_num(P.wipe_luma_dir, 0, 100, 0) * 0.01 or 0.0
    if wt == 0 and P.wipe_use_end and P.wipe_use_end ~= 0 then
        local end_deg = safe_num(P.wipe_end_ang, -3600.0, 3600.0, 360.0)
        end_span = safe_num((end_deg - ang_deg) / 360.0, -1.0, 1.0, 1.0)
    end
    local cu = 0.5 + safe_num(wcx, -4000.0, 4000.0, 0.0) / w
    local cv = 0.5 + safe_num(wcy, -4000.0, 4000.0, 0.0) / h
    if wt >= 5 then
        local mb = (B and B.mask and B.mask.run_slice_ring_wipe) and B.mask or nil
        if not mb then
            local m = safe_require_local(obj, "aul2_mask_vector")
            mb = m and m.MaskBus or nil
        end
        if mb and mb.run_slice_ring_wipe then
            mb.run_slice_ring_wipe(obj, {
                w = w, h = h, wt = wt, cu = cu, cv = cv, ang_deg = ang_deg, ang_rad = ang_rad,
                wipe_count = P.wipe_count, ring_width = P.ring_width, wipe_feather = P.wipe_feather,
                ring_shape = P.ring_shape, ring_size = P.ring_size, wipe_progress = wipe_progress,
                ring_random = P.ring_random, ring_seed = P.ring_seed, wipe_stagger = P.wipe_stagger,
                ring_order = P.ring_order, ring_vary = P.ring_vary, ring_ease = ring_ease,
                ring_alt = P.ring_alt, ring_rot = P.ring_rot, ring_parts = P.ring_parts,
                shader = sh_name("slice_ring_hdr", suffix), px = px, last = last,
            })
        end
        return
    end
    local luma_buf, use_ext_luma, luma_ch = "object", 0.0, 0.0
    if wt == 4 then
        local lsrc = safe_int(P.wipe_luma_src, 0, 3, 0)
        if lsrc == 1 then
            local bmod = B or safe_require_local(obj, "aul2box")
            local fpath = raw_type(P.wipe_luma_file) == "string" and P.wipe_luma_file or ""
            if fpath ~= "" and bmod then
                local resolved = (raw_type(bmod.resolve_map) == "function")
                    and bmod.resolve_map(obj, 3, 0, fpath, nil, "cache:__aul2_wipe_luma")
                    or (raw_type(bmod.external_map) == "function" and bmod.external_map(obj, fpath, "cache:__aul2_wipe_luma") or nil)
                if raw_type(resolved) == "string" and resolved ~= "" then
                    luma_buf, use_ext_luma, luma_ch = resolved, 1.0, 0.0
                end
            end
        elseif lsrc == 2 then
            local bmod = B or safe_require_local(obj, "aul2box")
            local lyr = safe_int(P.wipe_luma_layer, 1, 9999, 1)
            if bmod then
                local resolved = (raw_type(bmod.resolve_map) == "function")
                    and bmod.resolve_map(obj, 4, 0, nil, lyr, "cache:__aul2_wipe_luma")
                    or (raw_type(bmod.external_map) == "function" and bmod.external_map(obj, lyr, "cache:__aul2_wipe_luma") or nil)
                if raw_type(resolved) == "string" and resolved ~= "" then
                    luma_buf, use_ext_luma, luma_ch = resolved, 1.0, 0.0
                end
            end
        elseif lsrc == 3 then
            local slot = safe_int(P.wipe_luma_slot, 1, 16, 1)
            local mv = safe_require_local(obj, "aul2_mask_vector")
            local rec = mv and mv.MaskBus and mv.MaskBus.get and mv.MaskBus.get(slot, obj) or nil
            if rec and raw_type(rec.buf) == "string" and rec.buf ~= "" then
                luma_buf, use_ext_luma, luma_ch = rec.buf, 1.0, 1.0
            else
                local bmod = B or safe_require_local(obj, "aul2box")
                local meta = bmod and bmod.bus and bmod.bus.render_buffer and bmod.bus.render_buffer(obj, slot, true) or nil
                if meta and raw_type(meta.name) == "string" and meta.name ~= "" then
                    luma_buf, use_ext_luma, luma_ch = meta.name, 1.0, (safe_int(meta.channel, 0, 4, 0) == 1) and 1.0 or 0.0
                end
            end
        end
    end
    last(obj, sh_name("analytic_wipe_hdr", suffix), "object", { "object", luma_buf }, {
        w, h, wt,
        safe_num(wipe_progress, 0.0, 100.0, 50.0) * 0.01,
        ang_rad,
        safe_num(P.wipe_count, 1.0, 100.0, 8.0),
        safe_num(P.wipe_feather, 0.0, 100.0, 2.0) * 0.01,
        cu, cv,
        (P.wipe_invert and P.wipe_invert ~= 0) and 1.0 or 0.0,
        safe_num(wipe_af2, 0.0, 100.0, 0.0) * 0.01,
        end_span,
        (P.wipe_cw and P.wipe_cw ~= 0) and 1.0 or 0.0,
        ((wt == 3 and P.wipe_slats == 1) or (wt == 1 and P.wipe_fan == 1)) and 1.0 or 0.0,
        (P.wipe_cross2 and P.wipe_cross2 ~= 0) and 1.0 or 0.0,
        safe_num(P.wipe_stagger, 0.0, 95.0, 0.0) * 0.01,
        use_ext_luma, luma_ch, 0.0, 0.0
    }, "copy", use_ext_luma > 0.5 and "clamp" or "dot")
end

local function solve_h_clip(src_pts, dst_pts)
    local A, b = {}, {}
    for i = 1, 4 do
        local x, y = src_pts[i * 2 - 1], src_pts[i * 2]
        local u, v = dst_pts[i * 2 - 1], dst_pts[i * 2]
        A[i * 2 - 1] = { x, y, 1.0, 0.0, 0.0, 0.0, -u * x, -u * y }
        b[i * 2 - 1] = u
        A[i * 2]     = { 0.0, 0.0, 0.0, x, y, 1.0, -v * x, -v * y }
        b[i * 2]     = v
    end
    for col = 1, 8 do
        local piv, best = col, math_abs(A[col][col])
        for row = col + 1, 8 do
            local val = math_abs(A[row][col])
            if val > best then best = val; piv = row end
        end
        if best < 1e-12 then return { 1, 0, 0, 0, 1, 0, 0, 0, 1 } end
        if piv ~= col then A[col], A[piv] = A[piv], A[col]; b[col], b[piv] = b[piv], b[col] end
        local diag = A[col][col]
        for row = col + 1, 8 do
            local f = A[row][col] / diag
            for k = col, 8 do A[row][k] = A[row][k] - f * A[col][k] end
            b[row] = b[row] - f * b[col]
        end
    end
    local hv = { 0, 0, 0, 0, 0, 0, 0, 0, 1.0 }
    for row = 8, 1, -1 do
        local s = b[row]
        for k = row + 1, 8 do s = s - A[row][k] * hv[k] end
        hv[row] = s / A[row][row]
    end
    return hv
end

function M.mask_special_clip(obj, B, P, suffix)
    local last = get_last(B, false)
    local em, eid = tr_ease_params(P)
    local motion_time = obj.time
    local qd_prog = P.qd_prog
    if em and em ~= 0 and P.sp_mode >= 3 and P.sp_mode ~= 4 and P.sp_mode ~= 5 and P.sp_mode ~= 6 then
        local bmod = B or require("aul2box")
        motion_time = bmod.motion_time(obj, em, eid, P.ease_slot, P.ease_x1, P.ease_y1, P.ease_x2, P.ease_y2)
        qd_prog = bmod.motion_ease(obj, qd_prog * 0.01, em, eid, P.ease_slot, P.ease_x1, P.ease_y1, P.ease_x2, P.ease_y2) * 100
    end
    local w, h = obj.w, obj.h
    if not (w and h and w > 0 and h > 0 and w < 65536 and h < 65536) then return end
    local cm = safe_int(P.sp_mode, 0, 8, 0)
    local inv = (P.sp_inv and P.sp_inv ~= 0) and 1.0 or 0.0
    local cx = safe_num(P.sp_cx, -4000.0, 4000.0, 0.0)
    local cy = safe_num(P.sp_cy, -4000.0, 4000.0, 0.0)
    local fth = safe_num(P.sp_fth, 0.0, 200.0, 1.5)
    local sd = safe_int(P.sp_seed, 0, 99999, 42)
    if cm == 8 then
        local bn_edge = safe_num(P.bn_edge, 1.0, 120.0, 18.0)
        if not (raw_type(obj.getinfo) == "function" and obj.getinfo("filter")) then
            local bmod = B or safe_require_local(obj, "aul2box")
            if bmod and bmod.render and raw_type(bmod.render.expand_object) == "function" then
                local pad = math_min(256, math_ceil(bn_edge + fth + 2))
                if pad > 0 then
                    bmod.render.expand_object(obj, pad, pad)
                    w, h = obj.w, obj.h
                end
            end
        end
        local asp = safe_num(P.bn_asp, -100.0, 100.0, 0.0) * 0.01
        local ax = (asp > 0.0) and (1.0 + asp * 3.0) or 1.0
        local ay = (asp < 0.0) and (1.0 - asp * 3.0) or 1.0
        local ph = safe_num(motion_time, 0.0, 1e6, 0.0) * safe_num(P.bn_spd, -20.0, 20.0, 1.0)
        last(obj, sh_name("ps_boundary_noise_blur", suffix), "object", "object", {
            w, h,
            bn_edge,
            safe_num(P.bn_freq, 1.0, 120.0, 16.0),
            ax, ay, ph,
            safe_num(P.bn_str, 0.0, 100.0, 75.0) * 0.01,
            safe_int(P.bn_ntype, 0, 3, 0),
            fth, sd, inv
        }, "copy", "clamp")
        return
    end
    local p0, p1, p2, p3, p6 = 0.0, 0.0, 0.0, 0.0, 0.0
    local H = { 1.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0 }
    if cm == 0 then
        p0 = safe_num(P.eb_top, 0.0, 2000.0, 0.0)
        p1 = safe_num(P.eb_bot, 0.0, 2000.0, 80.0)
        p2 = safe_num(P.eb_left, 0.0, 2000.0, 0.0)
        p3 = safe_num(P.eb_right, 0.0, 2000.0, 0.0)
        p6 = (P.eb_smooth and P.eb_smooth ~= 0) and 1.0 or 0.0
    elseif cm == 1 then
        p0 = safe_num(P.gz_cell, 4.0, 300.0, 24.0)
        p1 = safe_num(P.gz_rad, 0.0, 2000.0, 200.0)
        p2 = safe_int(P.gz_teeth, 0, 32, 0)
        p3 = safe_num(P.gz_tdepth, 0.0, 80.0, 20.0) * 0.01
    elseif cm == 2 then
        p0 = safe_num(P.tr_w, 5.0, 500.0, 48.0)
        p1 = safe_num(P.tr_h, 0.0, 1000.0, 48.0)
        p2 = safe_num(P.tr_off, -2000.0, 2000.0, 0.0)
        local emask = 0
        if P.tr_top and P.tr_top ~= 0 then emask = emask + 1 end
        if P.tr_bot and P.tr_bot ~= 0 then emask = emask + 2 end
        if P.tr_left and P.tr_left ~= 0 then emask = emask + 4 end
        if P.tr_right and P.tr_right ~= 0 then emask = emask + 8 end
        p3 = emask
    elseif cm == 3 then
        p0 = safe_num(P.tr_w, 5.0, 500.0, 48.0)
        p1 = safe_num(P.tr_h, 0.0, 1000.0, 48.0)
        p2 = safe_num(P.tr_ang, -3600.0, 3600.0, 0.0) * DEG2RAD
        p3 = safe_num(P.tr_off, -2000.0, 2000.0, 0.0) + safe_num(P.tr_speed, -500.0, 500.0, 0.0) * safe_num(motion_time, 0.0, 1e6, 0.0)
    elseif cm == 4 then
        p0 = safe_int(P.sl_cnt, 1, 48, 6)
        p1 = safe_num(P.sl_size, 1.0, 1000.0, 60.0)
        p2 = safe_num(P.sl_ang, -3600.0, 3600.0, 0.0) * DEG2RAD
        p3 = safe_num(P.sl_step, -180.0, 180.0, 30.0) * DEG2RAD
    elseif cm == 5 then
        p0 = safe_int(P.sl_inverse, 0, 48, 0)
        if p0 == 0 then p0 = safe_int(P.sl_cnt, 1, 16, 4) end
        p1 = safe_num(P.sl_ang, -3600.0, 3600.0, 0.0) * DEG2RAD
        p2 = safe_num(P.sl_step, -180.0, 180.0, 30.0) * DEG2RAD
        p6 = (P.sl_rand and P.sl_rand ~= 0) and 1.0 or 0.0
    elseif cm == 6 then
        p0 = safe_int(P.sl_cnt, 1, 48, 6)
        p1 = safe_num(P.sl_size, 1.0, 1000.0, 40.0)
        p2 = safe_num(P.sl_ang, -3600.0, 3600.0, 0.0) * DEG2RAD
        p3 = safe_num(P.sl_inc, 0.0, 300.0, 0.0) * 0.01
        p6 = (P.sl_rand and P.sl_rand ~= 0) and 1.0 or 0.0
    else
        local hw, hh = w * 0.5, h * 0.5
        local def_pts = { -hw * 0.75, -hh * 0.75, hw * 0.75, -hh * 0.75, hw * 0.75, hh * 0.75, -hw * 0.75, hh * 0.75 }
        local def_pts2 = { -hw * 0.45, -hh * 0.55, hw * 0.55, -hh * 0.45, hw * 0.45, hh * 0.55, -hw * 0.55, hh * 0.45 }
        local is_saving = (raw_type(obj.getinfo) == "function") and (obj.getinfo("saving") == true) or false
        local morph_on = (P.qd_morph_on and P.qd_morph_on ~= 0)
        if P.qd_anchor and P.qd_anchor ~= 0 and not is_saving and raw_type(obj.setanchor) == "function" then
            obj.setanchor("qd_pts", 4, "loop", "color", 0x38bdf8, def_pts)
            if morph_on then obj.setanchor("qd_pts2", 4, "loop", "color", 0xf97316, def_pts2) end
        end
        local lpts, lpts2 = P.qd_pts, P.qd_pts2
        if P.get_qd_pts then lpts, lpts2 = P.get_qd_pts() end
        local pts = (raw_type(lpts) == "table" and #lpts >= 8) and lpts or def_pts
        local pts2 = (raw_type(lpts2) == "table" and #lpts2 >= 8) and lpts2 or def_pts2
        local mp = morph_on and (safe_num(qd_prog, 0.0, 100.0, 0.0) * 0.01) or 0.0
        local q_uv = {}
        for i = 1, 4 do
            local x1 = safe_num(pts[i * 2 - 1], -8192.0, 8192.0, def_pts[i * 2 - 1])
            local y1 = safe_num(pts[i * 2],     -8192.0, 8192.0, def_pts[i * 2])
            if morph_on then
                local x2 = safe_num(pts2[i * 2 - 1], -8192.0, 8192.0, def_pts2[i * 2 - 1])
                local y2 = safe_num(pts2[i * 2],     -8192.0, 8192.0, def_pts2[i * 2])
                x1 = x1 + (x2 - x1) * mp; y1 = y1 + (y2 - y1) * mp
            end
            q_uv[i * 2 - 1] = (x1 + hw) / w
            q_uv[i * 2]     = (y1 + hh) / h
        end
        H = solve_h_clip(q_uv, { 0.0, 0.0, 1.0, 0.0, 1.0, 1.0, 0.0, 1.0 })
        p0 = safe_int(P.qd_shape, 0, 3, 0)
        if P.qd_shape == 4 and obj.getinfo("filter") ~= true then
            local key = "cache:__aul2_qd_source"
            if obj.copybuffer(key, "object") then
                local method = safe_int(P.qd_geom, 0, 4, 4)
                local size = method == 4 and math_min(2048, math_max(128, w, h)) or safe_int(P.qd_size, 1, 2000, 100)
                local line = math_floor(safe_num(P.qd_line, 0, 50, 0) * size * 0.01 + 0.5)
                if method ~= 4 and line == 0 then line = 4000 end
                local ok, loaded = pcall(obj.load, "figure", P.qd_fig or "円", 0xffffff, size, line)
                local shape = "cache:__aul2_qd_shape"
                local got = ok and loaded ~= false
                if got and method ~= 4 then
                    local div = safe_int(P.qd_div, 1, 50, 8)
                    local max_dim = math_max(w, h)
                    local arity = method < 2 and 3 or 4
                    local function render_grid()
                        local _abpoly = (B and B.render and B.render.drawpoly) or function(o, ...) return o.drawpoly(...) end
                        local tw, th = w, h
                        if method % 2 == 1 then
                            local candidates = {}
                            if max_dim <= 8192 then candidates[#candidates + 1] = 2 end
                            if max_dim > 4096 and max_dim < 8192 then candidates[#candidates + 1] = 8192 / max_dim end
                            candidates[#candidates + 1] = 1
                            local opened = false
                            for _, cand in ipairs(candidates) do
                                local cw, ch = math_max(1, math_floor(w * cand + 0.5)), math_max(1, math_floor(h * cand + 0.5))
                                if obj.setoption("drawtarget", "tempbuffer", cw, ch) ~= false then
                                    tw, th, opened = cw, ch, true
                                    break
                                end
                            end
                            if not opened then return false end
                        else
                            if obj.setoption("drawtarget", "tempbuffer", tw, th) == false then return false end
                        end
                        obj.clearbuffer("tempbuffer", tw, th)
                        local batch, prev = {}, {}
                        for j = 0, div do
                            local v = j / div
                            local ax = q_uv[1] + (q_uv[7] - q_uv[1]) * v
                            local ay = q_uv[2] + (q_uv[8] - q_uv[2]) * v
                            local bx = q_uv[3] + (q_uv[5] - q_uv[3]) * v
                            local by = q_uv[4] + (q_uv[6] - q_uv[4]) * v
                            local row = {}
                            for i = 0, div do
                                local u = i / div
                                row[i] = { (ax + (bx - ax) * u - 0.5) * tw, (ay + (by - ay) * u - 0.5) * th, 0, u, v }
                                if i > 0 and j > 0 then
                                    local n = #batch
                                    batch[n + 1], batch[n + 2], batch[n + 3] = prev[i - 1], prev[i], row[i]
                                    if arity == 3 then batch[n + 4], batch[n + 5], batch[n + 6] = prev[i - 1], row[i], row[i - 1]
                                    else batch[n + 4] = row[i - 1] end
                                    if #batch >= 3072 then
                                        if _abpoly(obj, batch, arity, 1) == false then return false end
                                        batch = {}
                                    end
                                end
                            end
                            prev = row
                        end
                        if #batch > 0 and _abpoly(obj, batch, arity, 1) == false then return false end
                        return obj.copybuffer(shape, "tempbuffer")
                    end
                    local old_target = obj.getoption("drawtarget") or "framebuffer"
                    local rendered, ready = pcall(render_grid)
                    obj.setoption("drawtarget", old_target)
                    got = rendered and ready
                    if got then H = { 1, 0, 0, 0, 1, 0, 0, 0, 1 } end
                elseif got then
                    got = obj.copybuffer(shape, "object")
                end
                if not obj.copybuffer("object", key) then return end
                if got then
                    local ssx = method % 2 == 0 and method ~= 4 and 0 or 0.25 / w
                    local ssy = method % 2 == 0 and method ~= 4 and 0 or 0.25 / h
                    last(obj, sh_name("ps_quad_figure", suffix), "object", { "object", shape }, {
                        H[1], H[2], H[3], H[4], H[5], H[6], H[7], H[8], H[9], inv, ssx, ssy
                    }, "copy", "clamp")
                    return
                end
            end
        end
        p1 = safe_num(P.qd_line, 0.0, 50.0, 0.0) * 0.02
    end
    last(obj, sh_name("ps_special_clip_hdr", suffix), "object", "object", {
        w, h, cm, inv, p0, p1, p2, p3, cx, cy, p6, 0.0,
        H[1], H[2], H[3], H[4], H[5], H[6], H[7], H[8], H[9], fth, sd, 0.0
    }, "copy", "dot")
end

-- ============================================================================
-- 3. Stylize Runtimes (@Aul2Box_Stylize.anm2)
-- ============================================================================

local MOSH_SCATTER = { [0]=12, [1]=13, [2]=14, [3]=15, [4]=76, [5]=77, [6]=78, [7]=79 }
local MOSH_MOTION  = { [0]=6,  [1]=0,  [2]=5,  [3]=6,  [4]=30, [5]=31 }
local MOSH_GEOM    = { [0]=1,  [1]=2,  [2]=3,  [3]=4,  [4]=10, [5]=11 }
local MOSH_FX      = { [0]=40, [1]=41, [2]=45, [3]=47, [4]=49, [5]=51, [6]=65 }

function M.sty_digital_decay(obj, B, P, suffix, em_on)
    local last = get_last(B, em_on)
    local cs = get_cs(B, em_on)
    local em, eid = tr_ease_params(P)
    local motion_frame = obj.frame
    if em and em ~= 0 and P.dg_mode ~= 1 and P.dg_mode ~= 2 and P.dg_mode ~= 5 and P.dg_mode ~= 6 then
        local bmod = B or require("aul2box")
        local motion_time = bmod.motion_time(obj, em, eid, P.ease_slot, P.ease_x1, P.ease_y1, P.ease_x2, P.ease_y2)
        if motion_time ~= obj.time then
            motion_frame = math_floor(math_max(0, motion_time) * (obj.framerate or 60) + 0.5)
        end
    end
    local w, h = obj.w, obj.h
    if not (w and h and w > 0 and h > 0 and w < 65536 and h < 65536) then return end
    local dm = safe_int(P.dg_mode, 0, 6, 0)
    if dm >= 5 then
        local bmod = (raw_type(B) == "table" and B.render) and B or safe_require_local(obj, "aul2box")
        if raw_type(bmod) ~= "table" or not bmod.render then bmod = nil end
        local id = tonumber(obj.effect_id)
        if not id or id <= 0 then id = tonumber(obj.id) or tonumber(obj.layer) or 0 end
        local key = ((id % 2147483647) * 65537 + (tonumber(obj.index) or 0) * 17 + 12) % 2147483647
        local family = safe_int(P.mosh_group, 0, 4, 0)
        local profile = 12
        local codec = safe_int(P.mosh_codec, 0, 2, 1)
        if family == 0 then
            profile = MOSH_SCATTER[safe_int(P.mosh_scatter, 0, 7, 0)] or 12
        elseif family == 1 then
            local pm = safe_int(P.mosh_path, 0, 5, 0)
            profile = MOSH_MOTION[pm] or 0
            if pm == 0 then codec = 2 end
        elseif family == 2 then
            profile = MOSH_GEOM[safe_int(P.mosh_geom, 0, 5, 0)] or 1
        elseif family == 3 then
            profile = MOSH_FX[safe_int(P.mosh_fx, 0, 6, 0)] or 40
        elseif family == 4 then
            profile = 75
        end
        local req = {
            mode = dm - 4, instance_id = key + 1, advect_scale = safe_num(P.mosh_gain, 0, 6, 1.2),
            refresh_rate = safe_num(P.mosh_refresh, 0, 100, 4) * 0.01, block_size = safe_int(P.mosh_size, 8, 64, 16),
            motion_profile = profile, codec_tear = codec,
            scatter_density = safe_num(P.mosh_density, 2, 100, 55) * 0.01,
            block_vary = safe_num(P.mosh_vary, 0, 100, 50) * 0.01,
            dir_angle = safe_num(P.mosh_dir, -180, 180, 0),
            dir_bias = safe_num(P.mosh_bias, -100, 100, 0) * 0.01,
            motion_mix = safe_num(P.mosh_motion_mix, 0, 100, 25) * 0.01,
            pan_x = P.mosh_pan_x, pan_y = P.mosh_pan_y,
            angle = P.mosh_angle, zoom = P.mosh_zoom,
            center_x = family == 2 and P.mosh_center_x or 0, center_y = family == 2 and P.mosh_center_y or 0,
            mosh_speed = P.mosh_speed, mosh_phase = P.mosh_phase, mosh_cycles = P.mosh_cycles,
            mosh_amplitude = family == 0 and P.mosh_distance or P.mosh_amplitude,
            mosh_seed = P.mosh_seed, mosh_hold = P.mosh_hold, mosh_tile = P.mosh_tile,
            mosh_ramp = (P.mosh_ramp or 0) * 0.01, mosh_mix = (P.mosh_mix or 100) * 0.01, donor_layer = P.mosh_layer or 0,
            motion_thresh = safe_num(P.mosh_gate, 0, 8, 0.25), reset_mosh = P.mosh_reset == 1 or P.mosh_reset == true
        }
        if P.mosh_signal and P.mosh_signal > 0 and bmod and bmod.frame_audio_level then
            local level = bmod.frame_audio_level(obj, P.mosh_signal)
            req.advect_scale = math_min(6, req.advect_scale * (1 + level * safe_num(P.mosh_boost, 0, 300, 100) * 0.01))
        end
        local shader = sh_name("aul2_mosh_damage", suffix)
        if bmod and bmod.render.datamosh then
            bmod.render.datamosh(obj, req, shader)
        elseif dm == 6 and not req.reset_mosh and req.advect_scale > 0 and req.refresh_rate < 1 then
            last(obj, shader, "object", { "object", "object" }, {
                w, h, (obj.frame or 0) % 65536, req.mode, req.advect_scale, req.refresh_rate,
                req.block_size, req.motion_thresh
            }, "copy", "clamp")
        end
        return
    end
    if dm == 4 then
        local seed = safe_int(P.cr_seed, 0, 10000, 0)
        if P.cr_time == 1 then seed = seed + math_floor((motion_frame or 0) / safe_int(P.cr_hold, 1, 120, 3)) end
        cs(obj, sh_name("crush_scan", suffix), "object", "object", {
            w, h, safe_int(P.cr_count, 0, 1000, 190), safe_num(P.cr_quality, 1, 100, 75) * 0.01,
            seed, safe_num(P.cr_shift, 0, 100, 65) * 0.01, safe_num(P.cr_chroma, 0, 200, 100) * 0.01, safe_int(P.cr_tail, 0, 3, 0),
            safe_num(P.cr_start, 0, 100, 3) * 0.01, safe_num(P.cr_end, 0, 100, 44) * 0.01,
            safe_num(P.cr_damage, 0, 100, 82) * 0.01, safe_num(P.cr_repeat, 0, 100, 24) * 0.01
        }, math_ceil(w / 8), math_ceil(h / 8), 1)
        return
    end
    local dig_step = 0
    if P.dig_anim and P.dig_anim ~= 0 then
        local t_fps = safe_num(P.dig_fps, 0.0, 60.0, 12.0)
        if t_fps > 0.01 then
            local fr_rate = math_max(1.0, tonumber(obj.framerate) or 60.0)
            dig_step = math_floor((safe_num(motion_frame, 0.0, 1e6, 0.0) / fr_rate) * t_fps + 1e-6)
        else
            dig_step = safe_int(motion_frame, 0, 1e6, 0)
        end
    end
    local sd = safe_int(P.dig_seed, 0, 9999, 1) + dig_step
    local inten = safe_num(P.dig_intensity, 0.0, 100.0, 55.0) * 0.01
    local sc = safe_num(P.dig_scale, 1.0, 64.0, 8.0)
    if dm == 1 then
        last(obj, sh_name("npr_modulator", suffix), "object", "object", {
            w, h,
            safe_int(P.mod_lines, 1, 100, 10), safe_int(P.mod_gap, 0, 100, 2),
            safe_num(P.mod_w, 1.0, 32.0, 2.0), safe_int(P.mod_dir, 0, 4, 0),
            safe_num(P.mod_thresh, 0.0, 255.0, 128.0) / 255.0,
            (P.mod_inv and P.mod_inv ~= 0) and 1.0 or 0.0,
            safe_num(P.mod_wa, 0.0, 100.0, 100.0) * 0.01,
            safe_num(P.mod_ba, 0.0, 100.0, 100.0) * 0.01, 0.0, 0.0
        }, "copy", "clamp")
    elseif dm == 3 then
        last(obj, sh_name("npr_crush_jpg", suffix), "object", "object", {
            w, h, sc, inten, safe_num(P.dig_corrupt, 0.0, 100.0, 25.0) * 0.01, sd, 0.0, 0.0
        }, "copy", "clamp")
    else
        local fb = (dm == 0) and 1 or 2
        local shp = (dm == 0) and safe_int(P.dg_pcg_shape, 0, 2, 2) or 0
        last(obj, sh_name("npr_pcg_glitch", suffix), "object", "object", {
            w, h, inten, sc, fb, safe_num(P.dig_quality, 1.0, 100.0, 15.0), sd, shp
        }, "copy", "clamp")
    end
end

function M.sty_vhs(obj, B, P, suffix, em_on)
    local last = get_last(B, em_on)
    local em, eid = tr_ease_params(P)
    local motion_time = obj.time
    if em and em ~= 0 and P.vh_mode ~= 1 then
        local bmod = B or require("aul2box")
        motion_time = bmod.motion_time(obj, em, eid, P.ease_slot, P.ease_x1, P.ease_y1, P.ease_x2, P.ease_y2)
    end
    local w, h = obj.w, obj.h
    if not (w and h and w > 0 and h > 0 and w < 65536 and h < 65536) then return end
    local vm = safe_int(P.vh_mode, 0, 2, 0)
    if vm == 0 then
        local t = safe_num(motion_time, 0.0, 1e6, 0.0) * safe_num(P.vhs_speed, 0.0, 4.0, 1.0)
        local cb = safe_num(P.vhs_cblur, 0.0, 24.0, 3.5)
        local xt = safe_num(P.vhs_xtalk, 0.0, 2.0, 0.45)
        local hs = safe_num(P.vhs_hsw, 0.0, 2.0, 0.55)
        local tr = safe_num(P.vhs_track, 0.0, 2.0, 0.35)
        local sc = safe_num(P.vhs_scan, 0.0, 1.0, 0.3)
        local r_amt = safe_num(P.vhs_roll_amt, -100.0, 100.0, 28.0) * 0.01
        local r_dir = safe_int(P.vhs_roll_dir, 0, 2, 0)
        local r_spd = safe_num(P.vhs_roll_spd, 0.05, 4.0, 0.55)
        local r_wid = safe_num(P.vhs_roll_w, 2.0, 60.0, 14.0) * 0.01
        local bmod = B or safe_require_local(obj, "aul2box")
        if bmod and raw_type(bmod.ntsc_vhs_yiq) == "function" then
            local ok = pcall(bmod.ntsc_vhs_yiq, "object", "object", {
                w = w, h = h, time = t,
                chroma_blur = cb, crosstalk = xt, head_switch = hs,
                tracking_noise = tr, scanlines = sc,
                roll_amount = r_amt, roll_dir = r_dir, roll_speed = r_spd, roll_width = r_wid
            })
            if ok then return end
        end
        last(obj, sh_name("npr_vhs_local", suffix), "object", "object", {
            w, h, t, cb, xt, hs, tr, sc, r_amt, r_dir, r_spd, r_wid
        }, "copy", "clamp")
    elseif vm == 1 then
        local cr, cg, cb = unpack_rgb01(P.led_col, 0)
        last(obj, sh_name("npr_led_crt", suffix), "object", "object", {
            w, h,
            safe_num(P.led_size, 2.0, 120.0, 12.0),
            safe_num(P.led_glow, 0.0, 100.0, 65.0) * 0.01,
            safe_num(P.led_gap, 0.0, 100.0, 25.0) * 0.01,
            cr, cg, cb,
            safe_int(P.led_shape, 0, 1, 0), 0.0, 0.0, 0.0
        }, "copy", "clamp")
    else
        local fps_v = safe_num(P.sn_fps, 1.0, 60.0, 30.0)
        local tick_v = math_floor(safe_num(motion_time, 0.0, 1e6, 0.0) * fps_v)
        last(obj, sh_name("npr_color_snow", suffix), "object", "object", {
            safe_num(P.sn_str, 0.0, 100.0, 60.0) * 0.01,
            safe_num(P.sn_chroma, 0.0, 100.0, 85.0) * 0.01,
            safe_num(P.sn_scale, 1.0, 32.0, 1.0),
            tick_v, safe_int(P.sn_seed, 0, 9999, 1), 0.0, 0.0, 0.0
        }, "copy", "clamp")
    end
end

local function ps_hash01(a, b, seed)
    local h = (a * 374761393 + b * 668265263 + seed * 2147483647) % 2147483647
    h = ((h * 1274126177) % 2147483647)
    if h < 0 then h = h + 2147483647 end
    return (h % 65536) / 65536.0
end

local function ps_eval_key16(r, g, b, skey)
    if skey == 0 then
        local v = (0.2126 * r + 0.7152 * g + 0.0722 * b) * (65535.0 / 255.0)
        return math_floor(clamp(v, 0.0, 65535.0, 0.0) + 0.5)
    elseif skey == 1 or skey == 7 then
        local rf, gf, bf = r * (1.0 / 255.0), g * (1.0 / 255.0), b * (1.0 / 255.0)
        local l = math_max(0.41222147 * rf + 0.53633254 * gf + 0.05144599 * bf, 0.0) ^ (1.0 / 3.0)
        local m = math_max(0.21190350 * rf + 0.68069955 * gf + 0.10739696 * bf, 0.0) ^ (1.0 / 3.0)
        local s = math_max(0.08830246 * rf + 0.28171884 * gf + 0.62997870 * bf, 0.0) ^ (1.0 / 3.0)
        if skey == 1 then
            local okL = sat01(0.21045426 * l + 0.79361779 * m - 0.00407205 * s)
            return math_floor(okL * 65535.0 + 0.5)
        else
            local okA = 1.97799850 * l - 2.42859220 * m + 0.45059371 * s
            local okB = 0.02590404 * l + 0.78277177 * m - 0.80867577 * s
            local okC = sat01(math_sqrt(okA * okA + okB * okB) * 2.5)
            return math_floor(okC * 65535.0 + 0.5)
        end
    elseif skey == 2 or skey == 3 then
        local mx = math_max(r, g, b)
        local mn = math_min(r, g, b)
        local d = mx - mn
        if skey == 3 then
            local sat = (mx > 0) and (d / mx) or 0.0
            return math_floor(sat * 65535.0 + 0.5)
        end
        if d <= 0 then return 0 end
        local hue
        if mx == r then
            hue = (g - b) / d + ((g < b) and 6.0 or 0.0)
        elseif mx == g then
            hue = (b - r) / d + 2.0
        else
            hue = (r - g) / d + 4.0
        end
        hue = (hue * (1.0 / 6.0)) % 1.0
        return math_floor(hue * 65535.0 + 0.5)
    elseif skey == 4 then
        return r * 257
    elseif skey == 5 then
        return g * 257
    else
        return b * 257
    end
end

local function ps_sort_span_ffi(span_k, span_p, tmp_k, tmp_p, cnt, len, rev)
    if len <= 48 then
        for i = 1, len - 1 do
            local ki = span_k[i]
            local pi = span_p[i]
            local j = i - 1
            while j >= 0 and span_k[j] > ki do
                span_k[j + 1] = span_k[j]
                span_p[j + 1] = span_p[j]
                j = j - 1
            end
            span_k[j + 1] = ki
            span_p[j + 1] = pi
        end
    else
        -- 2-pass stable 8-bit radix sort on uint16 keys (O(len), zero recursion)
        for b = 0, 255 do cnt[b] = 0 end
        for i = 0, len - 1 do
            local bucket = span_k[i] % 256
            cnt[bucket] = cnt[bucket] + 1
        end
        local sum = 0
        for b = 0, 255 do
            local c = cnt[b]
            cnt[b] = sum
            sum = sum + c
        end
        for i = 0, len - 1 do
            local k = span_k[i]
            local bucket = k % 256
            local pos = cnt[bucket]
            cnt[bucket] = pos + 1
            tmp_k[pos] = k
            tmp_p[pos] = span_p[i]
        end
        for b = 0, 255 do cnt[b] = 0 end
        for i = 0, len - 1 do
            local bucket = math_floor(tmp_k[i] * (1.0 / 256.0))
            cnt[bucket] = cnt[bucket] + 1
        end
        sum = 0
        for b = 0, 255 do
            local c = cnt[b]
            cnt[b] = sum
            sum = sum + c
        end
        for i = 0, len - 1 do
            local k = tmp_k[i]
            local bucket = math_floor(k * (1.0 / 256.0))
            local pos = cnt[bucket]
            cnt[bucket] = pos + 1
            span_k[pos] = k
            span_p[pos] = tmp_p[i]
        end
    end
    if rev then
        local lo_i, hi_i = 0, len - 1
        while lo_i < hi_i do
            local tp = span_p[lo_i]
            span_p[lo_i] = span_p[hi_i]
            span_p[hi_i] = tp
            lo_i = lo_i + 1
            hi_i = hi_i - 1
        end
    end
end

local function ps_run_ae_ffi(obj, skey, eff_ang, rev, lo, hi, ps_sz, ps_bg, ps_shadow, ps_sh_len, sh_r, sh_g, sh_b, ps_rand_len, ps_cycle, ps_feather, ps_seed)
    if not (ffi_mod and raw_type(obj.getpixeldata) == "function" and raw_type(obj.putpixeldata) == "function") then
        return false
    end
    local ok_g, d, pw, ph = pcall(obj.getpixeldata, "object", "rgba")
    if not (ok_g and d and pw and ph and pw > 0 and ph > 0) then return false end
    local total_px = pw * ph
    if total_px <= 0 or total_px > 33554432 then return false end

    local _pin_d = d
    local prev_pin = _G._AUL2_PIX_PIN
    _G._AUL2_PIX_PIN = d

    local ok_run = pcall(function()
        local out_u8 = ffi_mod.cast("uint8_t*", d)
        local nbytes = total_px * 4
        local orig_u8 = ffi_mod.new("uint8_t[?]", nbytes)
        ffi_mod.copy(orig_u8, out_u8, nbytes)
        local orig_u32 = ffi_mod.cast("const uint32_t*", orig_u8)
        local out_u32 = ffi_mod.cast("uint32_t*", out_u8)

        local mask = ffi_mod.new("uint8_t[?]", total_px)
        local keys = ffi_mod.new("uint16_t[?]", total_px)
        local lo255, hi255 = lo * 255.0, hi * 255.0
        for i = 0, total_px - 1 do
            local off = i * 4
            local a = orig_u8[off + 3]
            if a > 0 then
                local r, g, b = orig_u8[off], orig_u8[off + 1], orig_u8[off + 2]
                local lum = 0.2126 * r + 0.7152 * g + 0.0722 * b
                if lum >= lo255 and lum <= hi255 then
                    mask[i] = 1
                    keys[i] = ps_eval_key16(r, g, b, skey)
                end
            end
        end

        local sh_map = (ps_shadow > 1e-4) and ffi_mod.new("float[?]", total_px) or nil
        local max_line = math_max(pw, ph) * 2 + 4
        local coords = ffi_mod.new("int32_t[?]", max_line)
        local span_k = ffi_mod.new("uint16_t[?]", max_line)
        local span_p = ffi_mod.new("uint32_t[?]", max_line)
        local tmp_k  = ffi_mod.new("uint16_t[?]", max_line)
        local tmp_p  = ffi_mod.new("uint32_t[?]", max_line)
        local cnt    = ffi_mod.new("int32_t[256]")

        local norm_ang = eff_ang % 360.0
        if norm_ang < 0.0 then norm_ang = norm_ang + 360.0 end
        local is_horiz = (math_abs(norm_ang) < 1e-3) or (math_abs(norm_ang - 180.0) < 1e-3) or (math_abs(norm_ang - 360.0) < 1e-3)
        local is_vert  = (math_abs(norm_ang - 90.0) < 1e-3) or (math_abs(norm_ang - 270.0) < 1e-3)
        local base_rev = rev
        if math_abs(norm_ang - 180.0) < 1e-3 or math_abs(norm_ang - 270.0) < 1e-3 then
            base_rev = not base_rev
        end

        local perp_dx, perp_dy
        if is_horiz then
            perp_dx, perp_dy = 0, 1
        elseif is_vert then
            perp_dx, perp_dy = 1, 0
        else
            local rad = norm_ang * DEG2RAD
            perp_dx = math_floor(-math_sin(rad) + 0.5)
            perp_dy = math_floor(math_cos(rad) + 0.5)
            if perp_dx == 0 and perp_dy == 0 then perp_dy = 1 end
        end

        local sh_steps = math_max(1, math_ceil(ps_sh_len))
        local use_feather = (ps_feather > 1e-4)
        local use_bg = (ps_bg > 0.5)
        local inv_sh_len = 1.0 / math_max(ps_sh_len, 1.0)
        local perp_w1 = math_exp(-2.2 * 2.2 / math_max(ps_sh_len, 4.0)) * ps_shadow * 0.65
        local perp_w2 = math_exp(-2.2 * 4.4 / math_max(ps_sh_len, 4.0)) * ps_shadow * 0.32

        local function process_line(cn, line_id, line_rev)
            local i = 0
            while i < cn do
                while i < cn and mask[coords[i]] == 0 do i = i + 1 end
                local s0 = i
                while i < cn and mask[coords[i]] ~= 0 do i = i + 1 end
                local s1 = i - 1
                if s1 > s0 then
                    local cur = s0
                    local sub_i = 0
                    while cur <= s1 do
                        local rem = s1 - cur + 1
                        local sub_end = s1
                        if ps_rand_len > 1e-4 and rem > 4 then
                            local h1 = ps_hash01(line_id, cur * 31 + sub_i * 17, ps_seed)
                            local h2 = ps_hash01(line_id * 7 + 13, cur + sub_i * 53, ps_seed + 19)
                            local target = math_max(4.0, rem * (1.0 - 0.88 * ps_rand_len) + ps_rand_len * (6.0 + h1 * 48.0 + h2 * 24.0))
                            local seg_len = math_max(3, math_floor(target + 0.5))
                            if seg_len < rem then sub_end = cur + seg_len - 1 end
                        end
                        local len = sub_end - cur + 1
                        if len > 1 then
                            for k = 0, len - 1 do
                                local pidx = coords[cur + k]
                                span_k[k] = keys[pidx]
                                span_p[k] = orig_u32[pidx]
                            end
                            ps_sort_span_ffi(span_k, span_p, tmp_k, tmp_p, cnt, len, line_rev)

                            local shift = 0
                            if math_abs(ps_cycle) > 1e-4 then
                                shift = math_floor(ps_cycle * len + 0.5) % len
                                if shift < 0 then shift = shift + len end
                            end

                            for k = 0, len - 1 do
                                local pidx = coords[cur + k]
                                local src_k = k - shift
                                if src_k < 0 then src_k = src_k + len end
                                local packed = span_p[src_k]
                                local w_sort = 1.0
                                if use_feather then
                                    local ed = math_min(k, len - 1 - k)
                                    if ed < ps_feather then
                                        local t = sat01((ed + 0.5) / ps_feather)
                                        w_sort = t * t * (3.0 - 2.0 * t)
                                    end
                                end
                                if w_sort >= 0.9999 and not use_bg then
                                    out_u32[pidx] = packed
                                else
                                    local off = pidx * 4
                                    local sr = packed % 256
                                    local sg = math_floor(packed * (1.0 / 256.0)) % 256
                                    local sb = math_floor(packed * (1.0 / 65536.0)) % 256
                                    local sa = math_floor(packed * (1.0 / 16777216.0)) % 256
                                    local or_, og_, ob_, oa_ = orig_u8[off], orig_u8[off + 1], orig_u8[off + 2], orig_u8[off + 3]
                                    if w_sort < 0.9999 then
                                        local invw = 1.0 - w_sort
                                        sr = math_floor(or_ * invw + sr * w_sort + 0.5)
                                        sg = math_floor(og_ * invw + sg * w_sort + 0.5)
                                        sb = math_floor(ob_ * invw + sb * w_sort + 0.5)
                                        sa = math_floor(oa_ * invw + sa * w_sort + 0.5)
                                    end
                                    if use_bg then
                                        if or_ > sr then sr = or_ end
                                        if og_ > sg then sg = og_ end
                                        if ob_ > sb then sb = ob_ end
                                        if oa_ > sa then sa = oa_ end
                                    end
                                    out_u8[off]     = sr
                                    out_u8[off + 1] = sg
                                    out_u8[off + 2] = sb
                                    out_u8[off + 3] = sa
                                end
                            end

                            -- AE Pixel Sorter-class directional Pixel Shadow
                            if sh_map ~= nil then
                                -- 1. Inner span gradient shadow at the dark/start edge of the ribbon
                                local inner_len = math_min(ps_sh_len, len * 0.45)
                                local inner_n = math_floor(inner_len)
                                if inner_n >= 1 then
                                    local inv_in = 1.0 / math_max(inner_len, 1.0)
                                    for j = 0, inner_n - 1 do
                                        local u = (j + 0.5) * inv_in
                                        local in_w = math_exp(-2.6 * u) * ps_shadow * 0.58
                                        local pos_k = line_rev and (sub_end - j) or (cur + j)
                                        local pidx = coords[pos_k]
                                        if in_w > sh_map[pidx] then sh_map[pidx] = in_w end
                                    end
                                end
                                -- 2. Cast drop shadow extending sh_len px PAST span end along sort direction
                                local step = line_rev and -1 or 1
                                local end_pos = line_rev and cur or sub_end
                                for d_step = 1, sh_steps do
                                    local tpos = end_pos + step * d_step
                                    if tpos < 0 or tpos >= cn then break end
                                    local w_cast = math_exp(-2.2 * d_step * inv_sh_len) * ps_shadow
                                    local pidx = coords[tpos]
                                    if w_cast > sh_map[pidx] then sh_map[pidx] = w_cast end
                                    -- Soft diagonal end-cap onto 1px perpendicular neighbor
                                    local px_x = pidx % pw
                                    local px_y = math_floor(pidx / pw)
                                    local nx, ny = px_x + perp_dx, px_y + perp_dy
                                    if nx >= 0 and nx < pw and ny >= 0 and ny < ph then
                                        local nidx = ny * pw + nx
                                        if mask[nidx] == 0 then
                                            local w_diag = w_cast * 0.50
                                            if w_diag > sh_map[nidx] then sh_map[nidx] = w_diag end
                                        end
                                    end
                                end
                                -- 3. Subtle 1-2px perpendicular drop shadow alongside sorted ribbon onto unsorted neighbors
                                if ps_sh_len >= 2.0 then
                                    for k = cur, sub_end do
                                        local pidx = coords[k]
                                        local px_x = pidx % pw
                                        local px_y = math_floor(pidx / pw)
                                        local nx1, ny1 = px_x + perp_dx, px_y + perp_dy
                                        if nx1 >= 0 and nx1 < pw and ny1 >= 0 and ny1 < ph then
                                            local n1 = ny1 * pw + nx1
                                            if mask[n1] == 0 and perp_w1 > sh_map[n1] then
                                                sh_map[n1] = perp_w1
                                            end
                                            local nx2, ny2 = nx1 + perp_dx, ny1 + perp_dy
                                            if nx2 >= 0 and nx2 < pw and ny2 >= 0 and ny2 < ph then
                                                local n2 = ny2 * pw + nx2
                                                if mask[n2] == 0 and perp_w2 > sh_map[n2] then
                                                    sh_map[n2] = perp_w2
                                                end
                                            end
                                        end
                                    end
                                end
                            end
                        end
                        cur = sub_end + 1
                        sub_i = sub_i + 1
                    end
                end
            end
        end

        if is_horiz then
            for y = 0, ph - 1 do
                local row = y * pw
                for x = 0, pw - 1 do coords[x] = row + x end
                process_line(pw, math_floor(y / ps_sz), base_rev)
            end
        elseif is_vert then
            for x = 0, pw - 1 do
                for y = 0, ph - 1 do coords[y] = y * pw + x end
                process_line(ph, math_floor(x / ps_sz), base_rev)
            end
        else
            local rad = norm_ang * DEG2RAD
            local dx, dy = math_cos(rad), math_sin(rad)
            if math_abs(dx) >= math_abs(dy) then
                local slope = dy / dx
                local line_rev = (dx < 0.0) and (not rev) or rev
                local y_off = ffi_mod.new("int32_t[?]", pw)
                for x = 0, pw - 1 do y_off[x] = math_floor(slope * x + 0.5) end
                local pad_b = math_ceil(math_abs(slope) * pw) + 2
                local lid = 0
                for b = -pad_b, ph + pad_b do
                    local cn = 0
                    for x = 0, pw - 1 do
                        local y = b + y_off[x]
                        if y >= 0 and y < ph then
                            coords[cn] = y * pw + x
                            cn = cn + 1
                        end
                    end
                    if cn > 1 then process_line(cn, math_floor(lid / ps_sz), line_rev) end
                    lid = lid + 1
                end
            else
                local slope = dx / dy
                local line_rev = (dy < 0.0) and (not rev) or rev
                local x_off = ffi_mod.new("int32_t[?]", ph)
                for y = 0, ph - 1 do x_off[y] = math_floor(slope * y + 0.5) end
                local pad_b = math_ceil(math_abs(slope) * ph) + 2
                local lid = 0
                for b = -pad_b, pw + pad_b do
                    local cn = 0
                    for y = 0, ph - 1 do
                        local x = b + x_off[y]
                        if x >= 0 and x < pw then
                            coords[cn] = y * pw + x
                            cn = cn + 1
                        end
                    end
                    if cn > 1 then process_line(cn, math_floor(lid / ps_sz), line_rev) end
                    lid = lid + 1
                end
            end
        end

        if sh_map ~= nil then
            for idx = 0, total_px - 1 do
                local sw = sh_map[idx]
                if sw > 1e-5 then
                    local off = idx * 4
                    if out_u8[off + 3] > 0 then
                        if sw > 1.0 then sw = 1.0 end
                        local inv = 1.0 - sw
                        out_u8[off]     = math_floor(out_u8[off]     * inv + sh_r * sw + 0.5)
                        out_u8[off + 1] = math_floor(out_u8[off + 1] * inv + sh_g * sw + 0.5)
                        out_u8[off + 2] = math_floor(out_u8[off + 2] * inv + sh_b * sw + 0.5)
                    end
                end
            end
        end
    end)

    if ok_run then
        pcall(obj.putpixeldata, "object", d, pw, ph, "rgba")
    end
    _G._AUL2_PIX_PIN = prev_pin
    return ok_run
end

function M.sty_pixel_sort(obj, B, P, suffix, em_on)
    local last = get_last(B, em_on)
    local w, h = obj.w, obj.h
    if not (w and h and w > 0 and h > 0 and w < 65536 and h < 65536) then return end
    local pm = safe_int(P.px_mode, 0, 4, 0)
    if pm == 0 then
        local bmod = B or safe_require_local(obj, "aul2box")
        local nat = bmod and raw_type(bmod.core) == "function" and bmod.core() or nil
        local dir = safe_int(P.ps_dir, 1, 4, 1)
        local skey = safe_int(P.ps_sort_key, 0, 7, 1)
        local base_v = safe_num(P.ps_base_lum, 0.0, 4096.0, 2048.0) / 4096.0
        local half_w = safe_num(P.ps_width, 0.0, 4096.0, 1200.0) / 8192.0
        local lo, hi = math_max(0.0, base_v - half_w), math_min(1.0, base_v + half_w)
        local ps_sz = safe_int(P.ps_size, 1, 16, 1)
        local ps_st = safe_num(P.ps_stretch, 0.0, 100.0, 0.0) * 0.01
        local ps_sd = safe_int(P.ps_sdir, 0, 3, 0)
        local ps_prev = (P.ps_preview and P.ps_preview ~= 0) and 1.0 or 0.0
        local ps_bg = (P.ps_blend_bg and P.ps_blend_bg ~= 0) and 1.0 or 0.0
        local ps_shadow = safe_num(P.ps_shadow, 0.0, 100.0, 0.0) * 0.01
        local ps_sh_len = safe_num(P.ps_sh_len, 1.0, 80.0, 14.0)
        local sh_r, sh_g, sh_b = unpack_rgb01(P.ps_sh_col, 0x080c14)
        local ps_rand_len = safe_num(P.ps_rand_len, 0.0, 100.0, 0.0) * 0.01
        local ps_cycle = safe_num(P.ps_cycle, -100.0, 100.0, 0.0) * 0.01
        local ps_feather = safe_num(P.ps_feather, 0.0, 32.0, 0.0)
        local ps_angle = safe_num(P.ps_angle, -180.0, 180.0, 0.0)
        local ps_seed = safe_int(P.mos_seed, 0, 9999, 1)
        local ae_fx = (ps_shadow > 1e-4) or (ps_rand_len > 1e-4) or (math_abs(ps_cycle) > 1e-4) or (ps_feather > 1e-4)
        local base_angle = (dir == 3 or dir == 4) and 90.0 or 0.0
        local eff_angle = base_angle + ps_angle
        local rev = (dir == 2 or dir == 4)
        local done = false
        if not ae_fx and ps_sz == 1 and ps_st <= 1e-4 and ps_sd == 0 and ps_prev < 0.5 and ps_bg < 0.5 and nat and raw_type(nat.pixel_sort) == "function" then
            local d, pw, ph = obj.getpixeldata("object", "rgba")
            if d and pw and ph and pw > 0 and ph > 0 then
                local _pin_d = d
                local prev_pin = _G._AUL2_PIX_PIN
                _G._AUL2_PIX_PIN = d
                if pcall(nat.pixel_sort, d, pw, ph, skey, eff_angle, lo, hi, rev) then
                    obj.putpixeldata("object", d, pw, ph, "rgba")
                    done = true
                end
                _G._AUL2_PIX_PIN = prev_pin
            end
        end
        if not done and ps_prev < 0.5 and (ae_fx or math_abs(ps_angle) > 1e-4) then
            done = ps_run_ae_ffi(
                obj, skey, eff_angle, rev, lo, hi, ps_sz, ps_bg,
                ps_shadow, ps_sh_len, sh_r * 255.0, sh_g * 255.0, sh_b * 255.0,
                ps_rand_len, ps_cycle, ps_feather, ps_seed
            )
        end
        if not done then
            last(obj, sh_name("npr_pixelsort_gpu", suffix), "object", "object", {
                w, h, dir, lo, hi, skey, ps_sz, ps_st, ps_sd, ps_prev, ps_bg, 0.0
            }, "copy", "clamp")
        end
    elseif pm <= 3 then
        local br, bg, bb = unpack_rgb01(P.mos_bcol, 0)
        last(obj, sh_name("npr_mosaic", suffix), "object", "object", {
            w, h, pm - 1,
            safe_num(P.mos_size, 4.0, 200.0, 24.0),
            safe_num(P.mos_warp, 0.0, 100.0, 55.0),
            safe_num(P.mos_border, 0.0, 12.0, 1.5),
            br, bg, bb, safe_int(P.mos_seed, 0, 9999, 1), 0.0, 0.0
        }, "copy", "clamp")
    else
        local cr, cg, cb = unpack_rgb01(P.mos_bcol, 0)
        last(obj, sh_name("npr_honeycomb_ps", suffix), "object", "object", {
            w, h,
            safe_num(P.mos_size, 4.0, 200.0, 24.0),
            safe_num(P.mos_warp, 0.0, 100.0, 55.0) * 0.01,
            safe_num(P.mos_border, 0.0, 12.0, 1.5) / 12.0,
            cr, cg, cb,
            math_rad(safe_num(P.mos_rot, -180.0, 180.0, 0.0)),
            safe_num(P.mos_gap, 0.0, 50.0, 0.0) * 0.01,
            (P.mos_sharp_bg and P.mos_sharp_bg ~= 0) and 1.0 or 0.0, 0.0
        }, "copy", "clamp")
    end
end

function M.sty_oil_paint(obj, B, P, suffix, em_on)
    local px = get_px(B)
    local last = get_last(B, em_on)
    local w, h = obj.w, obj.h
    if not (w and h and w > 0 and h > 0 and w < 65536 and h < 65536) then return end
    local sm = safe_int(P.st_mode, 0, 2, 0)
    if sm == 0 then
        local mix = safe_num(P.kuw_mix, 0.0, 100.0, 100.0) * 0.01
        if mix <= 1e-4 then return end
        obj.clearbuffer("cache:aul2_kuw_t", w, h)
        px(obj, sh_name("npr_kuw_tensor", suffix), "cache:aul2_kuw_t", "object",
            { w, h, safe_num(P.kuw_rho, 0.75, 4.0, 1.5), 0.0 }, "copy", "clamp")
        last(obj, sh_name("npr_kuw_aniso", suffix), "object", { "object", "cache:aul2_kuw_t" }, {
            w, h,
            safe_num(P.kuw_rad, 1.0, 8.0, 4.0), safe_num(P.kuw_sharp, 0.5, 20.0, 8.0),
            safe_num(P.kuw_ecc, 0.25, 4.0, 1.0), safe_num(P.kuw_q, 1.0, 16.0, 8.0),
            mix, 0.0
        }, "copy", "clamp")
    elseif sm == 1 then
        local ir, ig, ib = unpack_rgb01(P.kake_ink, 0)
        local pr, pg, pb = unpack_rgb01(P.kake_paper, 0)
        local flags = ((P.kake_inv and P.kake_inv ~= 0) and 1 or 0) + ((P.kake_paper_a and P.kake_paper_a ~= 0) and 2 or 0)
        last(obj, sh_name("npr_kakeami", suffix), "object", "object", {
            safe_num(P.kake_bri, 0.0, 200.0, 100.0) * 0.01,
            safe_num(P.kake_con, 0.0, 300.0, 150.0) * 0.01,
            safe_num(P.kake_dens, 2.0, 40.0, 8.0), safe_num(P.kake_bold, 0.05, 0.95, 0.28),
            math_rad(safe_num(P.kake_ang, -360.0, 360.0, 45.0)),
            safe_int(P.kake_layers, 1, 4, 4), safe_num(P.kake_thresh, -0.5, 0.5, 0.0),
            ir, ig, ib, pr, pg, pb, flags, w, h,
            safe_int(P.kake_shape, 0, 4, 0),
            safe_num(P.kake_jitter, 0.0, 100.0, 0.0) * 0.01,
            safe_num(P.kake_blk_th, 0.0, 100.0, 10.0) * 0.01,
            safe_num(P.kake_wht_th, 0.0, 100.0, 92.0) * 0.01,
            (P.kake_line_pass and P.kake_line_pass ~= 0) and 1.0 or 0.0,
            0.0, 0.0, 0.0
        }, "copy", "clamp")
    else
        local br, bg, bb = unpack_rgb01(P.pt_bg, 0)
        last(obj, sh_name("npr_pointillism_ggx", suffix), "object", "object", {
            w, h,
            safe_num(P.pt_size, 3.0, 80.0, 14.0),
            safe_num(P.pt_jitter, 0.0, 100.0, 75.0) * 0.01,
            safe_num(P.pt_ggx, 0.0, 250.0, 90.0) * 0.01,
            safe_num(P.pt_rough, 0.08, 1.0, 0.32),
            math_rad(safe_num(P.pt_lang, -360.0, 360.0, -45.0)),
            safe_num(P.pt_gap, 0.0, 0.6, 0.12),
            br, bg, bb, (P.pt_bg_trans and P.pt_bg_trans ~= 0) and 1.0 or 0.0,
            safe_int(P.pt_seed, 0, 9999, 1), 0.0, 0.0, 0.0
        }, "copy", "clamp")
    end
end

function M.sty_lineart(obj, B, P, suffix, em_on)
    local last = get_last(B, em_on)
    local em, eid = tr_ease_params(P)
    local motion_time = obj.time
    if em and em ~= 0 and P.ln_mode >= 3 and P.ln_mode <= 4 then
        local bmod = B or require("aul2box")
        motion_time = bmod.motion_time(obj, em, eid, P.ease_slot, P.ease_x1, P.ease_y1, P.ease_x2, P.ease_y2)
    end
    local w, h = obj.w, obj.h
    if not (w and h and w > 0 and h > 0 and w < 65536 and h < 65536) then return end
    local lm = safe_int(P.ln_mode, 0, 11, 0)
    if lm <= 4 then
        local lr, lg, lb = unpack_rgb01(P.line_col, 0)
        local br, bg, bb = unpack_rgb01(P.line_bg, 0)
        local t_phase = safe_num(motion_time, 0.0, 1e6, 0.0) * safe_num(P.line_spd, 0.0, 10.0, 0.0)
        last(obj, sh_name("npr_lineart", suffix), "object", "object", {
            w, h, lm,
            safe_num(P.line_thresh, 1.0, 200.0, 35.0), safe_num(P.line_thick, 0.5, 12.0, 2.0),
            safe_num(P.line_rough, 0.0, 100.0, 35.0), lr, lg, lb, br, bg, bb,
            safe_num(P.line_mix, 0.0, 100.0, 0.0) * 0.01,
            (P.line_trans and P.line_trans ~= 0) and 1.0 or 0.0,
            safe_int(P.line_seed, 0, 9999, 1), safe_num(P.line_th2, 0.0, 200.0, 15.0),
            (P.line_keep_col and P.line_keep_col ~= 0) and 1.0 or 0.0,
            (P.line_alpha_src and P.line_alpha_src ~= 0) and 1.0 or 0.0,
            (P.line_rgb_edge and P.line_rgb_edge ~= 0) and 1.0 or 0.0,
            safe_num(P.line_ox, -100.0, 100.0, 0.0), safe_num(P.line_oy, -100.0, 100.0, 0.0),
            t_phase, 0.0, 0.0
        }, "copy", "clamp")
    elseif lm <= 10 then
        local mix = safe_num(P.dt_mix, 0.0, 100.0, 100.0) * 0.01
        if mix <= 1e-4 then return end
        last(obj, sh_name("npr_dt_fallback", suffix), "object", "object", {
            w, h, lm - 5,
            safe_num(P.dt_sigma_s, 1.0, 200.0, 60.0),
            safe_num(P.dt_sigma_r, 0.01, 1.0, 0.25),
            safe_num(P.dt_shade, 0.01, 0.5, 0.05), mix, 0.0
        }, "copy", "clamp")
    else
        local mix = safe_num(P.dry_mix, 0.0, 100.0, 100.0) * 0.01
        if mix <= 1e-4 then return end
        last(obj, sh_name("npr_drybrush_ps", suffix), "object", "object", {
            w, h,
            safe_num(P.dry_str, 0.0, 100.0, 75.0) * 0.01,
            safe_num(P.dry_scale, 1.0, 40.0, 4.0),
            math_rad(safe_num(P.dry_ang, -360.0, 360.0, -45.0)),
            safe_num(P.dry_det, 1.0, 16.0, 6.0), mix,
            safe_int(P.dry_seed, 0, 9999, 1)
        }, "copy", "clamp")
    end
end

function M.sty_craft(obj, B, P, suffix, em_on)
    local last = get_last(B, em_on)
    local w, h = obj.w, obj.h
    if not (w and h and w > 0 and h > 0 and w < 65536 and h < 65536) then return end
    local mix = safe_num(P.cr_mix, 0.0, 100.0, 100.0) * 0.01
    if mix <= 1e-4 then return end
    local cr, cg, cb = unpack_rgb01(P.cr_col, 0)
    last(obj, sh_name("npr_craft_gallery", suffix), "object", "object", {
        w, h,
        safe_int(P.cr_mode, 0, 4, 0),
        safe_num(P.cr_strength, 0.0, 100.0, 75.0) * 0.01,
        safe_num(P.cr_scale, 1.0, 40.0, 4.0),
        math_rad(safe_num(P.cr_angle, -360.0, 360.0, -45.0)),
        safe_num(P.cr_detail, 1.0, 16.0, 6.0), mix,
        cr, cg, cb, safe_int(P.cr_seed, 0, 9999, 1)
    }, "copy", "clamp")
end

function M.sty_pen_print(obj, B, P, suffix, em_on)
    local px = get_px(B)
    local last = get_last(B, em_on)
    local w, h = obj.w, obj.h
    if not (w and h and w > 0 and h > 0 and w < 65536 and h < 65536) then return end
    local mode = safe_int(P.pg_mode, 0, 4, 0)
    local th = safe_num(P.pg_thresh, 5.0, 95.0, 50.0) * 0.01
    local aux_buf = "object"
    local prep_sh = sh_name("ps_pg_prep", suffix)
    if mode == 3 then
        local sig = math_max(safe_num(P.pg_len, 2.0, 48.0, 14.0) * 0.35, 0.8)
        obj.copybuffer("cache:aul2_pg_a1", "object")
        obj.copybuffer("cache:aul2_pg_a2", "object")
        px(obj, prep_sh, "cache:aul2_pg_a1", "object", { w, h, 0.0, sig, th, 1.0 / w, 0.0, 0.0 }, "copy", "clamp")
        px(obj, prep_sh, "cache:aul2_pg_a2", "cache:aul2_pg_a1", { w, h, 1.0, sig, th, 0.0, 1.0 / h, 0.0 }, "copy", "clamp")
        aux_buf = "cache:aul2_pg_a2"
    elseif mode == 4 then
        obj.copybuffer("cache:aul2_pg_ed", "object")
        local lo_e = math_max(0.01, (1.0 - th) * 0.16)
        px(obj, prep_sh, "cache:aul2_pg_ed", "object", { w, h, 2.0, lo_e, lo_e + 0.18, 0.0, 0.0, 0.0 }, "copy", "clamp")
        aux_buf = "cache:aul2_pg_ed"
    end
    local dr, dg, db = unpack_rgb01(P.pg_dark, 0xffffff)
    local lr, lg, lb = unpack_rgb01(P.pg_light, 0xffffff)
    last(obj, sh_name("ps_pen_print_5", suffix), "object", { "object", aux_buf }, {
        w, h, mode, th,
        safe_num(P.pg_len, 2.0, 48.0, 14.0),
        safe_num(P.pg_ang, -360.0, 360.0, 45.0) * DEG2RAD,
        safe_num(P.pg_bal, 0.0, 100.0, 50.0) * 0.01,
        safe_num(P.pg_grain, 0.0, 100.0, 45.0) * 0.01,
        safe_num(P.pg_relief, 0.0, 200.0, 75.0) * 0.01,
        safe_int(P.pg_dirs, 1, 8, 4),
        safe_num(P.pg_mix, 0.0, 100.0, 0.0) * 0.01,
        safe_int(P.pg_seed, 0, 9999, 1),
        dr, dg, db, 0.0, lr, lg, lb, 0.0
    }, "copy", "clamp")
end

local function solve_spot_pinv(r1, g1, b1, r2, g2, b2, r3, g3, b3)
    local a00, a01, a02 = 1.0 - r1, 1.0 - r2, 1.0 - r3
    local a10, a11, a12 = 1.0 - g1, 1.0 - g2, 1.0 - g3
    local a20, a21, a22 = 1.0 - b1, 1.0 - b2, 1.0 - b3
    local lam = 0.015
    local g00 = a00*a00 + a10*a10 + a20*a20 + lam
    local g01 = a00*a01 + a10*a11 + a20*a21
    local g02 = a00*a02 + a10*a12 + a20*a22
    local g11 = a01*a01 + a11*a11 + a21*a21 + lam
    local g12 = a01*a02 + a11*a12 + a21*a22
    local g22 = a02*a02 + a12*a12 + a22*a22 + lam
    local c00 = g11*g22 - g12*g12
    local c01 = g02*g12 - g01*g22
    local c02 = g01*g12 - g02*g11
    local c11 = g00*g22 - g02*g02
    local c12 = g01*g02 - g00*g12
    local c22 = g00*g11 - g01*g01
    local det = g00*c00 + g01*c01 + g02*c02
    if math_abs(det) < 1e-8 then return 1,0,0, 0,1,0, 0,0,1 end
    local id = 1.0 / det
    local i00, i01, i02 = c00*id, c01*id, c02*id
    local i11, i12, i22 = c11*id, c12*id, c22*id
    return i00*a00 + i01*a01 + i02*a02, i00*a10 + i01*a11 + i02*a12, i00*a20 + i01*a21 + i02*a22,
           i01*a00 + i11*a01 + i12*a02, i01*a10 + i11*a11 + i12*a12, i01*a20 + i11*a21 + i12*a22,
           i02*a00 + i12*a01 + i22*a02, i02*a10 + i12*a11 + i22*a12, i02*a20 + i12*a21 + i22*a22
end

local function split_utf8_chars(s)
    local out = {}
    if raw_type(s) ~= "string" or s == "" then return out end
    local i, len = 1, #s
    while i <= len do
        local b = string.byte(s, i)
        local n = (b >= 240) and 4 or ((b >= 224) and 3 or ((b >= 192) and 2 or 1))
        local ch = string.sub(s, i, math_min(len, i + n - 1))
        if ch ~= "" and ch ~= "\r" and ch ~= "\n" then out[#out + 1] = ch end
        i = i + n
    end
    return out
end

local TT_FIG_NAMES = { [0] = "円", [1] = "四角形", [2] = "三角形", [3] = "五角形", [4] = "六角形", [5] = "星型" }

function M.sty_toon_tex(obj, B, P, suffix, em_on)
    obj = (B and B.bind) and B.bind(obj) or obj
    local px = get_px(B)
    local last = get_last(B, em_on)
    local w, h = obj.w, obj.h
    if not (w and h and w > 0 and h > 0 and w < 65536 and h < 65536) then return end
    local mode = safe_int(P.tt_mode, 0, 4, 0)
    local mix_v = safe_num(P.tt_mix, 0.0, 100.0, 100.0) * 0.01
    if mix_v <= 1e-4 then return end
    local ir, ig, ib = unpack_rgb01(P.tt_ink, 0xffffff)
    local pr, pg, pb = unpack_rgb01(P.tt_paper, 0xffffff)
    if mode == 0 then
        local pat_m = safe_int(P.tt_pat, 0, 6, 0)
        local sl = safe_int(P.tt_slot, 1, 16, 1)
        local pat_texs = { "object", "object", "object", "object" }
        local bus_cnt = 0
        if pat_m == 6 then
            local bmod = B or require("aul2box")
            local function tone(i, source)
                local tex = bmod.external_map(obj, source, "cache:aul2_tone_" .. i)
                if tex then
                    if bus_cnt == 0 then for j = 1, i - 1 do pat_texs[j] = tex end end
                    pat_texs[i] = tex; bus_cnt = i
                elseif i > 1 then pat_texs[i] = pat_texs[i - 1] end
            end
            local count = safe_int(P.tt_count, 1, 4, 1)
            tone(1, P.tt_src1 == 1 and P.tt_layer1 or P.tt_img1)
            if count >= 2 then tone(2, P.tt_src2 == 1 and P.tt_layer2 or P.tt_img2) end
            if count >= 3 then tone(3, P.tt_src3 == 1 and P.tt_layer3 or P.tt_img3) end
            if count >= 4 then tone(4, P.tt_src4 == 1 and P.tt_layer4 or P.tt_img4) end
            if bus_cnt > 0 then bus_cnt = count else pat_m = 0 end
        elseif pat_m == 4 then
            local bus = _G._AUL2_BUS
            local bufs = bus and raw_type(bus.buffers) == "table" and bus.buffers or nil
            if bufs then
                local bmod = B or require("aul2box")
                local csv = (raw_type(P.tt_band_slots) == "string") and P.tt_band_slots or ""
                for tok in string.gmatch(csv, "[^,%s]+") do
                    local si = safe_int(tok, 1, 16, 0)
                    if si >= 1 and si <= 16 then
                        local meta = bmod.bus.render_buffer(obj, si)
                        if meta and raw_type(meta.name) == "string" and bus_cnt < 4 then
                            bus_cnt = bus_cnt + 1; pat_texs[bus_cnt] = meta.name
                        end
                    end
                end
                if bus_cnt == 0 then
                    local meta = bmod.bus.render_buffer(obj, sl)
                    if meta and raw_type(meta.name) == "string" then bus_cnt = 1; pat_texs[1] = meta.name end
                end
                if bus_cnt > 0 then
                    for k = bus_cnt + 1, 4 do pat_texs[k] = pat_texs[bus_cnt] end
                end
            end
        end
        last(obj, sh_name("ps_screentone_toon", suffix), "object",
            { "object", pat_texs[1], pat_texs[2], pat_texs[3], pat_texs[4] }, {
            w, h,
            safe_int(P.tt_bands, 3, 8, 4), pat_m,
            safe_num(P.tt_scale, 2.0, 64.0, 8.0),
            safe_num(P.tt_pat == 6 and P.tt_rotate or P.tt_ang, -360.0, 360.0, 45.0) * DEG2RAD,
            safe_num(P.tt_pstr, 0.0, 100.0, 65.0) * 0.01,
            safe_num(P.tt_smooth, 0.0, 6.0, 2.0),
            safe_num(P.tt_bias, -50.0, 50.0, 0.0) * 0.01,
            safe_num(P.tt_edge_w, 0.0, 6.0, 1.6),
            safe_num(P.tt_edge_t, 5.0, 100.0, 26.0) * 0.01,
            (P.tt_keepc and P.tt_keepc ~= 0) and 1.0 or 0.0,
            (bus_cnt > 0) and 1.0 or 0.0, mix_v,
            ir, ig, ib, pr, pg, pb,
            math_max(1, bus_cnt), pat_m == 6 and P.tt_fit or 0, pat_m == 6 and P.tt_blend or 0, 0.0
        }, "copy", "clamp")
    elseif mode == 1 or mode == 2 then
        local ht_m
        if mode == 1 then
            local pl = safe_int(P.ht_plate, 0, 4, 0)
            ht_m = (pl == 0) and 0 or ((pl == 1) and 3 or ((pl == 3) and 5 or 4))
        else
            ht_m = (safe_int(P.ht_mono_type, 0, 1, 0) == 1) and 2 or 1
        end
        local s1r, s1g, s1b = unpack_rgb01(P.ht_spot1, 0xffffff)
        local s2r, s2g, s2b = unpack_rgb01(P.ht_spot2, 0xffffff)
        local s3r, s3g, s3b = unpack_rgb01(P.ht_spot3, 0xffffff)
        local m00, m01, m02, m10, m11, m12, m20, m21, m22 = solve_spot_pinv(s1r, s1g, s1b, s2r, s2g, s2b, s3r, s3g, s3b)
        if mode == 1 and P.ht_plate == 4 then
            s1r, s1g, s1b, s2r, s2g, s2b, s3r, s3g, s3b = 0, 1, 1, 1, 0, 1, 1, 1, 0
            m00, m01, m02, m10, m11, m12, m20, m21, m22 = 1, 0, 0, 0, 1, 0, 0, 0, 1
        end
        last(obj, sh_name("ps_tt_halftone", suffix), "object", "object", {
            w, h, ht_m,
            safe_num(P.ht_freq, 4.0, 200.0, 48.0),
            safe_num(P.ht_angle, -360.0, 360.0, 15.0) * DEG2RAD,
            safe_num(P.ht_contrast, 0.2, 3.0, 1.15),
            pr, pg, pb,
            safe_int(P.ht_shape, 0, 4, 0), safe_int(P.ht_bg_mode, 0, 2, 0),
            (P.ht_stagger and P.ht_stagger ~= 0) and 1.0 or 0.0,
            (mode == 1) and safe_num(P.ht_plate_shift, 0.0, 40.0, 0.0) or 0.0,
            ir, ig, ib, (P.ht_invert and P.ht_invert ~= 0) and 1.0 or 0.0,
            s1r, s1g, s1b, s2r, s2g, s2b, m00, s3r, s3g, s3b, m01,
            m02, m10, m11, m12, m20, m21, m22, mix_v,
            safe_num(P.ht_ang_c, -180.0, 180.0, 15.0) * DEG2RAD,
            safe_num(P.ht_ang_m, -180.0, 180.0, 75.0) * DEG2RAD,
            safe_num(P.ht_ang_y, -180.0, 180.0, 0.0) * DEG2RAD, 0.0
        }, "copy", "dot")
    else
        if not (ffi_mod and raw_type(obj.getpixeldata) == "function"
                and raw_type(obj.setoption) == "function" and raw_type(obj.draw) == "function") then
            return
        end
        local cell_sz  = safe_num(P.ht_cell_sz, 6.0, 200.0, 24.0)
        local grid_m   = safe_int(P.ht_grid_mode, 0, 2, 0)
        local gap_x    = safe_num(P.ht_gap_x, 40.0, 300.0, 100.0) * 0.01
        local gap_y    = safe_num(P.ht_gap_y, 40.0, 300.0, 100.0) * 0.01
        local keep_col = (P.ht_keep_col and P.ht_keep_col ~= 0)
        local inv_flag = (P.ht_inv and P.ht_inv ~= 0)
        local rot_deg  = safe_num(P.ht_rep_rot, -360.0, 360.0, 0.0)
        local char_sc  = safe_num(P.ht_char_sc, 20.0, 300.0, 100.0) * 0.01
        local fig_lw   = safe_num(P.ht_fig_lw, 0.0, 200.0, 0.0)
        local fig_id   = safe_int(P.ht_rep_fig, 0, 5, 0)
        local ink_hex  = safe_int(P.tt_ink, 0, 16777215, 0x14141c)
        local step_x = math_max(4.0, cell_sz * gap_x)
        local step_y = math_max(4.0, cell_sz * gap_y * ((grid_m == 2) and 0.8660254 or 1.0))
        local max_cells = keep_col and 1200 or 3200
        local est_n = math_ceil(w / step_x) * math_ceil(h / step_y)
        if est_n > max_cells then
            local fac = math_sqrt(est_n / max_cells)
            step_x = step_x * fac; step_y = step_y * fac
        end
        obj.copybuffer("cache:aul2_tt_orig", "object")
        local ok_g, pix_data, pw, ph = pcall(obj.getpixeldata, "object", "rgba")
        if not (ok_g and pix_data and pw and ph and pw > 0 and ph > 0) then return end
        local ok_c, p8 = pcall(ffi_mod.cast, "const uint8_t*", pix_data)
        if not (ok_c and p8 ~= nil) then return end
        _G._AUL2_PIX_PIN = pix_data
        local chars = split_utf8_chars(P.ht_char)
        if #chars == 0 then chars[1] = "＋" end
        while #chars > 8 do chars[#chars] = nil end
        local n_chars = #chars
        local sx_arr, sy_arr, sc_arr, cr_arr, cg_arr, cb_arr, ca_arr, ci_arr = {}, {}, {}, {}, {}, {}, {}, {}
        local sn = 0
        local hw, hh = w * 0.5, h * 0.5
        local rows, cols = math_ceil(h / step_y), math_ceil(w / step_x)
        local sx_pix, sy_pix = (pw - 1) / math_max(w, 1.0), (ph - 1) / math_max(h, 1.0)
        for r = 0, rows - 1 do
            local py = (r + 0.5) * step_y
            if py <= h + step_y * 0.25 then
                local row_off = ((grid_m == 1 or grid_m == 2) and (r % 2 == 1)) and (step_x * 0.5) or 0.0
                for c = 0, cols - 1 do
                    local px_c = (c + 0.5) * step_x + row_off
                    if px_c >= 0.0 and px_c < w then
                        local ix = math_max(0, math_min(pw - 1, math_floor(px_c * sx_pix + 0.5)))
                        local iy = math_max(0, math_min(ph - 1, math_floor(py * sy_pix + 0.5)))
                        local o = (iy * pw + ix) * 4
                        local a01 = p8[o + 3] * (1.0 / 255.0)
                        local r01, g01, b01 = p8[o] * (1.0 / 255.0), p8[o + 1] * (1.0 / 255.0), p8[o + 2] * (1.0 / 255.0)
                        if mode == 3 then
                            if a01 > 0.02 then
                                local lum = 0.2126 * r01 + 0.7152 * g01 + 0.0722 * b01
                                local val = inv_flag and (1.0 - lum) or lum
                                if val > 0.03 then
                                    sn = sn + 1
                                    sx_arr[sn], sy_arr[sn] = px_c - hw, py - hh
                                    sc_arr[sn] = (0.18 + 0.82 * val) * char_sc
                                    cr_arr[sn] = keep_col and r01 or ir
                                    cg_arr[sn] = keep_col and g01 or ig
                                    cb_arr[sn] = keep_col and b01 or ib
                                    ca_arr[sn] = a01
                                    ci_arr[sn] = (n_chars > 1) and math_min(n_chars, math_floor(val * n_chars) + 1) or 1
                                end
                            end
                        else
                            local pass_a = inv_flag and (1.0 - a01) or a01
                            if pass_a > 0.04 then
                                sn = sn + 1
                                sx_arr[sn], sy_arr[sn] = px_c - hw, py - hh
                                sc_arr[sn] = math_min(1.0, pass_a)
                                cr_arr[sn] = (keep_col and a01 > 0.04) and r01 or ir
                                cg_arr[sn] = (keep_col and a01 > 0.04) and g01 or ig
                                cb_arr[sn] = (keep_col and a01 > 0.04) and b01 or ib
                                ca_arr[sn] = pass_a; ci_arr[sn] = 1
                            end
                        end
                    end
                end
            end
        end
        p8, pix_data, _G._AUL2_PIX_PIN = nil, nil, nil
        obj.setoption("drawtarget", "tempbuffer", w, h)
        obj.clearbuffer("tempbuffer", w, h)
        local tint_sh = sh_name("ps_tt_tint_mix", suffix)
        if sn > 0 and raw_type(obj.load) == "function" then
            local base_col = keep_col and 0xffffff or ink_hex
            if mode == 3 then
                local fname = (raw_type(P.ht_font) == "string" and P.ht_font ~= "") and P.ht_font or "Meiryo"
                local pt_sz = math_max(8, math_floor(cell_sz * 1.1 + 0.5))
                for k = 1, n_chars do
                    if raw_type(obj.setfont) == "function" then pcall(obj.setfont, fname, pt_sz, 0, base_col) end
                    pcall(obj.load, "text", chars[k])
                    obj.copybuffer("cache:aul2_tt_g" .. tostring(k), "object")
                end
                local cur_g = 0
                for i = 1, sn do
                    local gi = ci_arr[i]
                    local gbuf = "cache:aul2_tt_g" .. tostring(gi)
                    if keep_col then
                        px(obj, tint_sh, "object", { gbuf, gbuf }, { cr_arr[i], cg_arr[i], cb_arr[i], 1.0, 0.0, 0.0, 0.0, 0.0 }, "copy", "clamp")
                    elseif cur_g ~= gi then
                        obj.copybuffer("object", gbuf); cur_g = gi
                    end
                    obj.draw(sx_arr[i], sy_arr[i], 0, sc_arr[i], ca_arr[i], 0, 0, rot_deg)
                end
            else
                local fig_sz = math_max(4, math_floor(cell_sz + 0.5))
                local lw_arg = (fig_lw > 0.05) and math_max(1, math_floor(fig_lw + 0.5)) or 4000
                pcall(obj.load, "figure", TT_FIG_NAMES[fig_id] or "円", base_col, fig_sz, lw_arg)
                obj.copybuffer("cache:aul2_tt_g1", "object")
                for i = 1, sn do
                    if keep_col then
                        px(obj, tint_sh, "object", { "cache:aul2_tt_g1", "cache:aul2_tt_g1" }, { cr_arr[i], cg_arr[i], cb_arr[i], 1.0, 0.0, 0.0, 0.0, 0.0 }, "copy", "clamp")
                    end
                    obj.draw(sx_arr[i], sy_arr[i], 0, sc_arr[i], ca_arr[i], 0, 0, rot_deg)
                end
            end
        end
        obj.setoption("drawtarget", "framebuffer")
        if mix_v < 0.999 then
            last(obj, tint_sh, "object", { "cache:aul2_tt_orig", "tempbuffer" }, { 0.0, 0.0, 0.0, mix_v, 1.0, 0.0, 0.0, 0.0 }, "copy", "clamp")
        else
            obj.copybuffer("object", "tempbuffer")
        end
    end
end

function M.sty_prev_frame_diff(obj, B, P, suffix)
    obj = (B and B.bind) and B.bind(obj) or obj
    local px = get_px(B)
    local last = get_last(B, false)
    local w, h = obj.getpixel()
    if raw_type(w) ~= "number" or raw_type(h) ~= "number" or not (w >= 1 and h >= 1) then return end
    w, h = math_floor(safe_clamp(w, 1, 8192, 1)), math_floor(safe_clamp(h, 1, 8192, 1))
    local frame = math_floor(safe_clamp(obj.frame, 0, 10000000, 0))
    local has_ps = (raw_type(obj.pixelshader) == "function")
    local is_ref = (raw_type(obj.getinfo) == "function") and (obj.getinfo("reference_frame") == true) or false
    local inst_key = tostring(obj.scene_id or 0) .. ":" .. tostring(obj.layer or 0) .. ":" .. tostring(obj.index or 0) .. ":" .. tostring(obj.effect_id or 1)
    _G._AUL2_BUS = _G._AUL2_BUS or {}
    _G._AUL2_BUS.prevdiff = _G._AUL2_BUS.prevdiff or {}
    _G._AUL2_BUS.prevdiff_seq = (_G._AUL2_BUS.prevdiff_seq or 0) + 1
    local pd_pool = _G._AUL2_BUS.prevdiff
    local slot = pd_pool[inst_key]
    if raw_type(slot) ~= "table" then
        local cnt, oldest_k, oldest_seq = 0, nil, math_huge
        for k, v in pairs(pd_pool) do
            cnt = cnt + 1
            local sq = (raw_type(v) == "table" and v.seq) or 0
            if sq < oldest_seq then oldest_seq = sq; oldest_k = k end
        end
        if cnt >= 16 and oldest_k then pd_pool[oldest_k] = nil end
        slot = { cur = nil, prev = nil, last_frame = -9999, seq = _G._AUL2_BUS.prevdiff_seq }
        pd_pool[inst_key] = slot
    else
        slot.seq = _G._AUL2_BUS.prevdiff_seq
    end
    local has_prev, ref_snap, same_frame = false, nil, false
    if not is_ref then
        if frame == slot.last_frame then
            same_frame = true
            slot.cur = M.capture_rgba(obj, "object", 2048, w, h)
            ref_snap = slot.prev
        elseif frame == slot.last_frame + 1 and raw_type(slot.cur) == "table" and slot.cur.orig_w == w and slot.cur.orig_h == h then
            local cur_snap = M.capture_rgba(obj, "object", 2048, w, h)
            slot.prev = slot.cur
            slot.cur = cur_snap
            slot.accum_prev = slot.accum
            slot.last_frame = frame
            ref_snap = slot.prev
        else
            local cur_snap = M.capture_rgba(obj, "object", 2048, w, h)
            slot.prev = nil; slot.cur = cur_snap
            slot.accum_prev = nil; slot.accum = nil
            slot.last_frame = frame; ref_snap = nil
        end
    else
        if frame == slot.last_frame then same_frame = true; ref_snap = slot.prev
        elseif frame == slot.last_frame + 1 then ref_snap = slot.cur end
    end
    if raw_type(ref_snap) == "table" and ref_snap.orig_w == w and ref_snap.orig_h == h then
        if M.upload_rgba(obj, "cache:aul2_lb_prev", ref_snap) then has_prev = true end
    end
    if has_ps then
        local gr, gg, gb = hex_rgb01(P.fd_col)
        px(obj, sh_name("ps_lb_frame_diff", suffix), "object", { "object", has_prev and "cache:aul2_lb_prev" or "object" }, {
            math_floor(safe_clamp(P.fd_metric, 0, 3, 2)), safe_clamp(P.fd_gain, 0.5, 20.0, 4.5),
            safe_clamp(P.fd_th, 0.0, 60.0, 6.0) * 0.01, safe_clamp(P.fd_soft, 0.5, 50.0, 8.0) * 0.01,
            math_floor(safe_clamp(P.fd_out, 0, 3, 2)), gr, gg, gb
        }, "copy", "clamp")
        local accum_on = (safe_clamp(P.fd_accum, 0, 1, 0) >= 0.5)
        if accum_on then
            local a_decay = safe_clamp(P.fd_adecay, 0.0, 100.0, 94.0) * 0.01
            local reset_s = safe_clamp(P.fd_reset_s, 0.0, 60.0, 0.0)
            local bg_on = (safe_clamp(P.fd_bg_on, 0, 1, 0) >= 0.5)
            local bgr, bgg, bgb = hex_rgb01(P.fd_bgcol)
            local t_now = safe_clamp(obj.time, 0.0, 1e6, 0.0)
            local cur_bucket = (reset_s > 0.01) and math_floor(t_now / reset_s) or 0
            local acc_src = (is_ref and not same_frame) and slot.accum or slot.accum_prev
            local need_reset = (not has_prev) or (frame == 0) or (acc_src == nil) or (slot.accum_w ~= w or slot.accum_h ~= h)
            if reset_s > 0.01 and slot.reset_bucket ~= cur_bucket then need_reset = true end
            local has_acc = false
            if not need_reset and raw_type(acc_src) == "table" then
                if M.upload_rgba(obj, "cache:aul2_lb_acc", acc_src) then has_acc = true end
            end
            local acc_sh = sh_name("ps_lb_frame_diff_acc", suffix)
            if has_acc then
                obj.copybuffer("cache:aul2_lb_curd", "object")
                px(obj, acc_sh, "object", { "cache:aul2_lb_curd", "cache:aul2_lb_acc" }, {
                    a_decay, bgr, bgg, bgb, 0.0, 0.0, 0.0, 0.0
                }, "copy", "clamp")
            end
            if not is_ref then
                slot.accum = M.capture_rgba(obj, "object", 2048, w, h)
                slot.accum_w = w; slot.accum_h = h; slot.reset_bucket = cur_bucket
            end
            if bg_on then
                obj.copybuffer("cache:aul2_lb_curd", "object")
                last(obj, acc_sh, "object", { "cache:aul2_lb_curd", "cache:aul2_lb_curd" }, {
                    0.0, bgr, bgg, bgb, 1.0, 0.0, 0.0, 0.0
                }, "copy", "clamp")
            end
        else
            slot.accum = nil; slot.accum_prev = nil
        end
    end
end

-- ============================================================================
-- 4. Motion Runtimes (@Aul2Box_Motion.anm2)
-- ============================================================================

local function eval_centripetal_cr(cr_fn, u, p0x, p0y, p0z, p1x, p1y, p1z, p2x, p2y, p2z, p3x, p3y, p3z)
    if cr_fn then
        local ok_v, rx, ry, rz = pcall(cr_fn, u, p0x, p0y, p0z, p1x, p1y, p1z, p2x, p2y, p2z, p3x, p3y, p3z, 0.5)
        if ok_v and is_finite(rx) and is_finite(ry) and is_finite(rz) then return rx, ry, rz end
    end
    local dx01, dy01, dz01 = p1x - p0x, p1y - p0y, p1z - p0z
    local dx12, dy12, dz12 = p2x - p1x, p2y - p1y, p2z - p1z
    local dx23, dy23, dz23 = p3x - p2x, p3y - p2y, p3z - p2z
    local d01 = dx01 * dx01 + dy01 * dy01 + dz01 * dz01
    local d12 = dx12 * dx12 + dy12 * dy12 + dz12 * dz12
    local d23 = dx23 * dx23 + dy23 * dy23 + dz23 * dz23
    local dt01 = (d01 > 1e-24) and (d01 ^ 0.25) or 1e-6
    local dt12 = (d12 > 1e-24) and (d12 ^ 0.25) or 1e-6
    local dt23 = (d23 > 1e-24) and (d23 ^ 0.25) or 1e-6
    local t0, t1, t2, t3 = 0.0, dt01, dt01 + dt12, dt01 + dt12 + dt23
    local t = t1 + u * dt12
    local w01, w10 = (t1 - t) / dt01, (t - t0) / dt01
    local a1x, a1y, a1z = w01 * p0x + w10 * p1x, w01 * p0y + w10 * p1y, w01 * p0z + w10 * p1z
    local w12, w21 = (t2 - t) / dt12, (t - t1) / dt12
    local a2x, a2y, a2z = w12 * p1x + w21 * p2x, w12 * p1y + w21 * p2y, w12 * p1z + w21 * p2z
    local w23, w32 = (t3 - t) / dt23, (t - t2) / dt23
    local a3x, a3y, a3z = w23 * p2x + w32 * p3x, w23 * p2y + w32 * p3y, w23 * p2z + w32 * p3z
    local inv20, inv31 = 1.0 / (t2 - t0), 1.0 / (t3 - t1)
    local b1x, b1y, b1z = ((t2 - t) * a1x + (t - t0) * a2x) * inv20, ((t2 - t) * a1y + (t - t0) * a2y) * inv20, ((t2 - t) * a1z + (t - t0) * a2z) * inv20
    local b2x, b2y, b2z = ((t3 - t) * a2x + (t - t1) * a3x) * inv31, ((t3 - t) * a2y + (t - t1) * a3y) * inv31, ((t3 - t) * a2z + (t - t1) * a3z) * inv31
    return w12 * b1x + w21 * b2x, w12 * b1y + w21 * b2y, w12 * b1z + w21 * b2z
end

local function eval_tcb(u, tens, p0x, p0y, p0z, p1x, p1y, p1z, p2x, p2y, p2z, p3x, p3y, p3z)
    local u2 = u * u
    local u3 = u2 * u
    local h00, h10, h01, h11 = 2.0 * u3 - 3.0 * u2 + 1.0, u3 - 2.0 * u2 + u, -2.0 * u3 + 3.0 * u2, u3 - u2
    local s = 0.5 * (1.0 - tens)
    local m1x, m1y, m1z = s * (p2x - p0x), s * (p2y - p0y), s * (p2z - p0z)
    local m2x, m2y, m2z = s * (p3x - p1x), s * (p3y - p1y), s * (p3z - p1z)
    return h00 * p1x + h10 * m1x + h01 * p2x + h11 * m2x,
           h00 * p1y + h10 * m1y + h01 * p2y + h11 * m2y,
           h00 * p1z + h10 * m1z + h01 * p2z + h11 * m2z
end

local function eval_bspline(u, p0x, p0y, p0z, p1x, p1y, p1z, p2x, p2y, p2z, p3x, p3y, p3z)
    local om, u2 = 1.0 - u, u * u
    local u3 = u2 * u
    local w0 = (om * om * om) * (1.0 / 6.0)
    local w1 = (3.0 * u3 - 6.0 * u2 + 4.0) * (1.0 / 6.0)
    local w2 = (-3.0 * u3 + 3.0 * u2 + 3.0 * u + 1.0) * (1.0 / 6.0)
    local w3 = u3 * (1.0 / 6.0)
    return w0 * p0x + w1 * p1x + w2 * p2x + w3 * p3x,
           w0 * p0y + w1 * p1y + w2 * p2y + w3 * p3y,
           w0 * p0z + w1 * p1z + w2 * p2z + w3 * p3z
end

local function discover_midpoint_times(obj, total_t)
    local N, times, valid = 2, {}, false
    if raw_type(obj.getoption) == "function" then
        local ok_s, sn = pcall(obj.getoption, "section_num")
        if ok_s and is_finite(sn) and sn >= 1 then
            local cand_n = math_min(1024, math_floor(sn + 0.5) + 1)
            if cand_n >= 2 then
                local mono, prev, cand_t = true, -1e18, {}
                for i = 0, cand_n - 1 do
                    local sec_i = (i == cand_n - 1) and -1 or i
                    local oki, ti = pcall(obj.getvalue, "time", 0, sec_i)
                    if not oki or not is_finite(ti) then
                        if i == 0 then ti = 0.0
                        elseif i == cand_n - 1 then ti = total_t
                        else mono = false; break end
                    end
                    if ti < prev - 1e-6 then mono = false; break end
                    if ti < prev then ti = prev end
                    cand_t[i] = ti; prev = ti
                end
                if mono and (cand_t[cand_n - 1] > cand_t[0] + 1e-6) then
                    N, times, valid = cand_n, cand_t, true
                end
            end
        end
    end
    if not valid then N, times = 2, { [0] = 0.0, [1] = total_t } end
    return N, times
end

local function find_seg_arr(t_arr, count, tq)
    if tq <= t_arr[0] then return 0, 0.0 end
    if tq >= t_arr[count - 1] then return count - 2, 1.0 end
    local lo, hi = 0, count - 2
    while lo < hi do
        local mid = math_floor((lo + hi + 1) * 0.5)
        if t_arr[mid] <= tq then lo = mid else hi = mid - 1 end
    end
    local dt_s = t_arr[lo + 1] - t_arr[lo]
    local u_s = (dt_s > 1e-9) and clamp((tq - t_arr[lo]) / dt_s, 0.0, 1.0, 0.0) or 0.0
    return lo, u_s
end

function M.mot_spatial_axis(obj, B, P)
    local cr_fn, me_fn = nil, nil
    if B then
        local ok_cr, fn_cr = pcall(function() return B.centripetal_catmull_rom end)
        if ok_cr and raw_type(fn_cr) == "function" then cr_fn = fn_cr end
        local ok_me, fn_me = pcall(function() return B.motion_ease end)
        if ok_me and raw_type(fn_me) == "function" then me_fn = fn_me end
    end
    local max_id = P.max_id or 50
    local path_mode = math_floor(clamp(P.path_mode, 0, 3, 0) + 0.5)
    local tension   = (path_mode == 2) and (clamp(P.tension, -100.0, 100.0, 0.0) * 0.01) or 0.0
    local smooth_w  = (path_mode ~= 0) and (clamp(P.smooth, 0.0, 100.0, 100.0) * 0.01) or 0.0
    local skip_flat = (P.skip_flat ~= 0 and P.skip_flat ~= false and P.skip_flat ~= nil)
    local sep_on    = (P.sep_on ~= 0 and P.sep_on ~= false and P.sep_on ~= nil)
    local sr_on     = (P.sr_on ~= 0 and P.sr_on ~= false and P.sr_on ~= nil)
    local ease_src  = (sep_on or sr_on) and math_floor(clamp(P.ease_src, 0, 1, 0) + 0.5) or 0

    local ex_id, ey_id, ez_id, dx_t, dy_t, dz_t = 0, 0, 0, 0.0, 0.0, 0.0
    if sep_on then
        ex_id = math_floor(clamp(P.ex_id, 0, max_id, 0) + 0.5)
        ey_id = math_floor(clamp(P.ey_id, 0, max_id, 0) + 0.5)
        ez_id = math_floor(clamp(P.ez_id, 0, max_id, 0) + 0.5)
        dx_t  = clamp(P.dx_t, -50.0, 50.0, 0.0)
        dy_t  = clamp(P.dy_t, -50.0, 50.0, 0.0)
        dz_t  = clamp(P.dz_t, -50.0, 50.0, 0.0)
    end
    local sep_x = sep_on and (ex_id > 0 or math_abs(dx_t) > 1e-4)
    local sep_y = sep_on and (ey_id > 0 or math_abs(dy_t) > 1e-4)
    local sep_z = sep_on and (ez_id > 0 or math_abs(dz_t) > 1e-4)
    local sep_pos_active = sep_x or sep_y or sep_z

    local esx_id, esy_id, erz_id, dsx_t, dsy_t, drz_t = 0, 0, 0, 0.0, 0.0, 0.0
    if sr_on then
        esx_id = math_floor(clamp(P.esx_id, 0, max_id, 0) + 0.5)
        esy_id = math_floor(clamp(P.esy_id, 0, max_id, 0) + 0.5)
        erz_id = math_floor(clamp(P.erz_id, 0, max_id, 0) + 0.5)
        dsx_t  = clamp(P.dsx_t, -50.0, 50.0, 0.0)
        dsy_t  = clamp(P.dsy_t, -50.0, 50.0, 0.0)
        drz_t  = clamp(P.drz_t, -50.0, 50.0, 0.0)
    end
    local sep_sx = sr_on and (esx_id > 0 or math_abs(dsx_t) > 1e-4)
    local sep_sy = sr_on and (esy_id > 0 or math_abs(dsy_t) > 1e-4)
    local sep_rz = sr_on and (erz_id > 0 or math_abs(drz_t) > 1e-4)
    local sr_active = sep_sx or sep_sy or sep_rz

    local orient_mode = math_floor(clamp(P.orient, 0, 2, 0) + 0.5)
    local orient_w    = (orient_mode ~= 0) and (clamp(P.orient_w, 0.0, 100.0, 100.0) * 0.01) or 0.0
    local orient_off  = (orient_mode ~= 0) and clamp(P.orient_off, -360.0, 360.0, 0.0) or 0.0
    local bank_amt    = (orient_mode ~= 0) and (clamp(P.bank, -100.0, 100.0, 0.0) * 0.01) or 0.0
    local orient_on   = (orient_mode ~= 0) and (orient_w > 1e-5)

    local want_curve  = (path_mode ~= 0 and smooth_w > 1e-5)
    local need_pos    = want_curve or sep_pos_active or orient_on
    if (not need_pos) and (not sr_active) then return end
    if raw_type(obj.getvalue) ~= "function" then return end

    local total_t = clamp(obj.totaltime, 1e-4, 1e6, 1.0)
    local t_now   = clamp(obj.time, 0.0, total_t, 0.0)
    local fps     = clamp(obj.framerate, 1.0, 1000.0, 60.0)
    local N, times = discover_midpoint_times(obj, total_t)
    if N < 2 or not (times[N - 1] > times[0] + 1e-6) then return end
    local t_min, t_max = times[0], times[N - 1]
    local t_clamped = clamp(t_now, t_min, t_max, t_min)

    local function eval_axis_ease(u, id, delay_pct)
        local d = clamp(delay_pct, -50.0, 50.0, 0.0) * 0.01
        local ur = u
        if d > 1e-6 then ur = clamp((u - d) / (1.0 - d), 0.0, 1.0, 0.0)
        elseif d < -1e-6 then ur = clamp(u / (1.0 + d), 0.0, 1.0, 0.0) end
        local eid = math_floor(clamp(id, 0, max_id, 0) + 0.5)
        if eid <= 0 then return ur end
        if max_id > 50 and eid >= 101 and eid <= 116 then
            if me_fn then
                local ok_v, v = pcall(me_fn, obj, ur, 2, 0, eid - 100)
                if ok_v and is_finite(v) then return v end
            end
            return ur
        end
        if ease_src == 1 then
            local slot = math_floor(clamp(eid, 1, 16, 1) + 0.5)
            if me_fn then
                local ok_v, v = pcall(me_fn, obj, ur, 2, 0, slot)
                if ok_v and is_finite(v) then return v end
            end
            return ur
        end
        if me_fn then
            local ok_v, v = pcall(me_fn, obj, ur, 1, eid)
            if ok_v and is_finite(v) then return v end
        end
        if eid == 2 then return ur * ur end
        if eid == 3 then return 1.0 - (1.0 - ur) * (1.0 - ur) end
        if eid == 22 then return (ur <= 0.0) and 0.0 or (2.0 ^ (10.0 * (ur - 1.0))) end
        if eid == 23 then return (ur >= 1.0) and 1.0 or (1.0 - 2.0 ^ (-10.0 * ur)) end
        return ur
    end

    local function sample_channel(prop, lo, hi, fallback_val)
        local ok_c, cv = pcall(obj.getvalue, prop, t_clamped)
        if not ok_c or not is_finite(cv) then ok_c, cv = pcall(obj.getvalue, prop) end
        local cur = (ok_c and is_finite(cv)) and clamp(cv, lo, hi, fallback_val) or fallback_val
        local arr = {}
        local vmin, vmax = math_huge, -math_huge
        for i = 0, N - 1 do
            local ok, v = pcall(obj.getvalue, prop, times[i])
            if not ok or not is_finite(v) then
                local flat = {}
                for j = 0, N - 1 do flat[j] = cur end
                return flat, false, cur
            end
            local cv_i = clamp(v, lo, hi, cur)
            arr[i] = cv_i
            if cv_i < vmin then vmin = cv_i end
            if cv_i > vmax then vmax = cv_i end
        end
        return arr, ((vmax - vmin) > 1e-5), cur
    end

    local function extract_1d_keys(vals)
        if (not skip_flat) or N <= 2 then return times, vals, N end
        local vmin, vmax = vals[0], vals[0]
        for i = 1, N - 1 do
            local v = vals[i]
            if v < vmin then vmin = v end
            if v > vmax then vmax = v end
        end
        local tol = math_max(1e-4, (vmax - vmin) * 1e-3)
        local kt, kv = { [0] = times[0] }, { [0] = vals[0] }
        local cnt, last_i = 1, 0
        for i = 1, N - 2 do
            local ti, vi = times[i], vals[i]
            local t_prev, v_prev = times[i - 1], vals[i - 1]
            local t_next, v_next = times[i + 1], vals[i + 1]
            local t_lk, v_lk = times[last_i], vals[last_i]
            local skip = false
            local dt_loc, dt_sp = t_next - t_prev, t_next - t_lk
            if dt_loc > 1e-9 and dt_sp > 1e-9 then
                local pred_loc = v_prev + (v_next - v_prev) * ((ti - t_prev) / dt_loc)
                local pred_sp  = v_lk + (v_next - v_lk) * ((ti - t_lk) / dt_sp)
                if math_abs(vi - pred_loc) <= tol and math_abs(vi - pred_sp) <= tol then skip = true end
            elseif math_abs(vi - v_lk) <= tol then skip = true end
            if not skip then kt[cnt] = ti; kv[cnt] = vi; cnt = cnt + 1; last_i = i end
        end
        kt[cnt], kv[cnt] = times[N - 1], vals[N - 1]
        return kt, kv, cnt + 1
    end

    local function eval_1d_eased(kt, kv, cnt, tq, id, delay_pct)
        local seg, u_s = find_seg_arr(kt, cnt, tq)
        local v1, v2 = kv[seg], kv[seg + 1]
        if math_abs(v2 - v1) <= 1e-9 then return v1 end
        return v1 + (v2 - v1) * eval_axis_ease(u_s, id, delay_pct)
    end

    if need_pos then
        if (not want_curve) and (not orient_on) then
            if sep_x then
                local kx, x_var, cur_x = sample_channel("x", -1e7, 1e7, 0.0)
                if x_var then
                    local kt, kv, cnt = extract_1d_keys(kx)
                    local nox = (is_finite(obj.ox) and obj.ox or 0.0) + (eval_1d_eased(kt, kv, cnt, t_clamped, ex_id, dx_t) - cur_x)
                    if is_finite(nox) then obj.ox = nox end
                end
            end
            if sep_y then
                local ky, y_var, cur_y = sample_channel("y", -1e7, 1e7, 0.0)
                if y_var then
                    local kt, kv, cnt = extract_1d_keys(ky)
                    local noy = (is_finite(obj.oy) and obj.oy or 0.0) + (eval_1d_eased(kt, kv, cnt, t_clamped, ey_id, dy_t) - cur_y)
                    if is_finite(noy) then obj.oy = noy end
                end
            end
            if sep_z then
                local kz, z_var, cur_z = sample_channel("z", -1e7, 1e7, 0.0)
                if z_var then
                    local kt, kv, cnt = extract_1d_keys(kz)
                    local noz = (is_finite(obj.oz) and obj.oz or 0.0) + (eval_1d_eased(kt, kv, cnt, t_clamped, ez_id, dz_t) - cur_z)
                    if is_finite(noz) then obj.oz = noz end
                end
            end
        else
            local kx, x_var, cur_x = sample_channel("x", -1e7, 1e7, 0.0)
            local ky, y_var, cur_y = sample_channel("y", -1e7, 1e7, 0.0)
            local kz, z_var, cur_z = sample_channel("z", -1e7, 1e7, 0.0)
            if x_var or y_var or z_var then
                local wx, wy, wz = kx, ky, kz
                local wp_idx, M_cnt = nil, N
                if skip_flat and N >= 3 then
                    wx, wy, wz = { [0] = kx[0] }, { [0] = ky[0] }, { [0] = kz[0] }
                    wp_idx, M_cnt = { [0] = 0 }, 1
                    for i = 1, N - 1 do
                        local dx, dy, dz = kx[i] - wx[M_cnt - 1], ky[i] - wy[M_cnt - 1], kz[i] - wz[M_cnt - 1]
                        if (dx * dx + dy * dy + dz * dz) >= 1e-8 then
                            wx[M_cnt], wy[M_cnt], wz[M_cnt] = kx[i], ky[i], kz[i]
                            wp_idx[i] = M_cnt; M_cnt = M_cnt + 1
                        else
                            wp_idx[i] = M_cnt - 1
                        end
                    end
                end
                local path_active = want_curve and (M_cnt >= 3)
                local function get_ctrl(idx)
                    if idx < 0 then return 2.0 * wx[0] - wx[1], 2.0 * wy[0] - wy[1], 2.0 * wz[0] - wz[1]
                    elseif idx > M_cnt - 1 then return 2.0 * wx[M_cnt - 1] - wx[M_cnt - 2], 2.0 * wy[M_cnt - 1] - wy[M_cnt - 2], 2.0 * wz[M_cnt - 1] - wz[M_cnt - 2] end
                    return wx[idx], wy[idx], wz[idx]
                end
                local function eval_spline_seg(raw_seg, u_val)
                    local p1x, p1y, p1z = kx[raw_seg], ky[raw_seg], kz[raw_seg]
                    local p2x, p2y, p2z = kx[raw_seg + 1], ky[raw_seg + 1], kz[raw_seg + 1]
                    local ddx, ddy, ddz = p2x - p1x, p2y - p1y, p2z - p1z
                    if (ddx * ddx + ddy * ddy + ddz * ddz) < 1e-8 then return p1x, p1y, p1z end
                    local lx, ly, lz = p1x + ddx * u_val, p1y + ddy * u_val, p1z + ddz * u_val
                    if not path_active then return lx, ly, lz end
                    local w_seg = wp_idx and wp_idx[raw_seg] or raw_seg
                    if w_seg >= M_cnt - 1 or (wp_idx and wp_idx[raw_seg + 1] == w_seg) then return p1x, p1y, p1z end
                    local w1x, w1y, w1z = wx[w_seg], wy[w_seg], wz[w_seg]
                    local w2x, w2y, w2z = wx[w_seg + 1], wy[w_seg + 1], wz[w_seg + 1]
                    local p0x, p0y, p0z = get_ctrl(w_seg - 1)
                    local p3x, p3y, p3z = get_ctrl(w_seg + 2)
                    local sx, sy, sz
                    if path_mode == 1 then sx, sy, sz = eval_centripetal_cr(cr_fn, u_val, p0x, p0y, p0z, w1x, w1y, w1z, w2x, w2y, w2z, p3x, p3y, p3z)
                    elseif path_mode == 2 then sx, sy, sz = eval_tcb(u_val, tension, p0x, p0y, p0z, w1x, w1y, w1z, w2x, w2y, w2z, p3x, p3y, p3z)
                    else sx, sy, sz = eval_bspline(u_val, p0x, p0y, p0z, w1x, w1y, w1z, w2x, w2y, w2z, p3x, p3y, p3z) end
                    return lx + (sx - lx) * smooth_w, ly + (sy - ly) * smooth_w, lz + (sz - lz) * smooth_w
                end
                local ex_t, ex_v, ex_n
                local ey_t, ey_v, ey_n
                local ez_t, ez_v, ez_n
                if sep_x and x_var then ex_t, ex_v, ex_n = extract_1d_keys(kx) end
                if sep_y and y_var then ey_t, ey_v, ey_n = extract_1d_keys(ky) end
                if sep_z and z_var then ez_t, ez_v, ez_n = extract_1d_keys(kz) end
                local use_1d_x = sep_x and x_var and ((not path_active) or (skip_flat and ex_n < N))
                local use_1d_y = sep_y and y_var and ((not path_active) or (skip_flat and ey_n < N))
                local use_1d_z = sep_z and z_var and ((not path_active) or (skip_flat and ez_n < N))
                local function eval_native_axis(prop, karr, seg, u_s, tq)
                    local ok, v = pcall(obj.getvalue, prop, tq)
                    if ok and is_finite(v) then return clamp(v, -1e7, 1e7, karr[seg]) end
                    return karr[seg] + (karr[seg + 1] - karr[seg]) * u_s
                end
                local function eval_effective_pos(tq)
                    local seg, u_s = find_seg_arr(times, N, tq)
                    local lin_x = kx[seg] + (kx[seg + 1] - kx[seg]) * u_s
                    local lin_y = ky[seg] + (ky[seg + 1] - ky[seg]) * u_s
                    local lin_z = kz[seg] + (kz[seg + 1] - kz[seg]) * u_s
                    local spx, spy, spz = lin_x, lin_y, lin_z
                    if path_active then spx, spy, spz = eval_spline_seg(seg, u_s) end
                    local rx, ry, rz
                    if sep_x and x_var then
                        rx = use_1d_x and eval_1d_eased(ex_t, ex_v, ex_n, tq, ex_id, dx_t) or eval_spline_seg(seg, eval_axis_ease(u_s, ex_id, dx_t))
                    else
                        local nx = eval_native_axis("x", kx, seg, u_s, tq)
                        rx = path_active and (nx + (spx - lin_x)) or nx
                    end
                    if sep_y and y_var then
                        if use_1d_y then ry = eval_1d_eased(ey_t, ey_v, ey_n, tq, ey_id, dy_t)
                        else local _, py = eval_spline_seg(seg, eval_axis_ease(u_s, ey_id, dy_t)); ry = py end
                    else
                        local ny = eval_native_axis("y", ky, seg, u_s, tq)
                        ry = path_active and (ny + (spy - lin_y)) or ny
                    end
                    if sep_z and z_var then
                        if use_1d_z then rz = eval_1d_eased(ez_t, ez_v, ez_n, tq, ez_id, dz_t)
                        else local _, _, pz = eval_spline_seg(seg, eval_axis_ease(u_s, ez_id, dz_t)); rz = pz end
                    else
                        local nz = eval_native_axis("z", kz, seg, u_s, tq)
                        rz = path_active and (nz + (spz - lin_z)) or nz
                    end
                    return rx, ry, rz
                end
                local cur_px, cur_py, cur_pz = eval_effective_pos(t_clamped)
                if path_active or sep_pos_active then
                    local ox0 = is_finite(obj.ox) and obj.ox or 0.0
                    local oy0 = is_finite(obj.oy) and obj.oy or 0.0
                    local oz0 = is_finite(obj.oz) and obj.oz or 0.0
                    local dx_out, dy_out, dz_out = cur_px - cur_x, cur_py - cur_y, cur_pz - cur_z
                    if is_finite(dx_out) and (path_active or (sep_x and x_var)) then obj.ox = ox0 + dx_out end
                    if is_finite(dy_out) and (path_active or (sep_y and y_var)) then obj.oy = oy0 + dy_out end
                    if is_finite(dz_out) and (path_active or (sep_z and z_var)) then obj.oz = oz0 + dz_out end
                end
                if orient_on then
                    local span = math_max(1e-4, t_max - t_min)
                    local dt = clamp(0.25 / fps, 1e-4, math_min(0.02, span * 0.25), 0.004)
                    if span >= 2.0 * dt then
                        local vx, vy, vz, ax, ay, az
                        local inv2dt, invdt2 = 0.5 / dt, 1.0 / (dt * dt)
                        if t_clamped - dt < t_min then
                            local p0x, p0y, p0z = eval_effective_pos(t_min)
                            local p1x, p1y, p1z = eval_effective_pos(t_min + dt)
                            local p2x, p2y, p2z = eval_effective_pos(t_min + 2.0 * dt)
                            vx, vy, vz = (-3.0 * p0x + 4.0 * p1x - p2x) * inv2dt, (-3.0 * p0y + 4.0 * p1y - p2y) * inv2dt, (-3.0 * p0z + 4.0 * p1z - p2z) * inv2dt
                            ax, ay, az = (p0x - 2.0 * p1x + p2x) * invdt2, (p0y - 2.0 * p1y + p2y) * invdt2, (p0z - 2.0 * p1z + p2z) * invdt2
                        elseif t_clamped + dt > t_max then
                            local p0x, p0y, p0z = eval_effective_pos(t_max - 2.0 * dt)
                            local p1x, p1y, p1z = eval_effective_pos(t_max - dt)
                            local p2x, p2y, p2z = eval_effective_pos(t_max)
                            vx, vy, vz = (p0x - 4.0 * p1x + 3.0 * p2x) * inv2dt, (p0y - 4.0 * p1y + 3.0 * p2y) * inv2dt, (p0z - 4.0 * p1z + 3.0 * p2z) * inv2dt
                            ax, ay, az = (p0x - 2.0 * p1x + p2x) * invdt2, (p0y - 2.0 * p1y + p2y) * invdt2, (p0z - 2.0 * p1z + p2z) * invdt2
                        else
                            local pmx, pmy, pmz = eval_effective_pos(t_clamped - dt)
                            local ppx, ppy, ppz = eval_effective_pos(t_clamped + dt)
                            vx, vy, vz = (ppx - pmx) * inv2dt, (ppy - pmy) * inv2dt, (ppz - pmz) * inv2dt
                            ax, ay, az = (ppx - 2.0 * cur_px + pmx) * invdt2, (ppy - 2.0 * cur_py + pmy) * invdt2, (ppz - 2.0 * cur_pz + pmz) * invdt2
                        end
                        local spd2 = vx * vx + vy * vy + vz * vz
                        if is_finite(spd2) and spd2 > 1e-8 then
                            if orient_mode == 1 then
                                local spd2d = math_sqrt(vx * vx + vy * vy)
                                if spd2d > 1e-4 then
                                    local ang_deg = math_atan2(vy, vx) * RAD2DEG + orient_off
                                    local nrz = (is_finite(obj.rz) and obj.rz or 0.0) + ang_deg * orient_w
                                    if is_finite(nrz) then obj.rz = nrz end
                                    if math_abs(bank_amt) > 1e-5 then
                                        local kappa = (vx * ay - vy * ax) / (spd2d * spd2d * spd2d + 1e-6)
                                        local bdeg = clamp(kappa * 800.0, -45.0, 45.0, 0.0) * bank_amt * orient_w
                                        local nry = (is_finite(obj.ry) and obj.ry or 0.0) + bdeg
                                        if is_finite(nry) then obj.ry = nry end
                                    end
                                end
                            else
                                local spd = math_sqrt(spd2)
                                if spd > 1e-4 then
                                    local horiz = math_sqrt(vx * vx + vz * vz)
                                    local yaw_deg = math_atan2(vx, vz) * RAD2DEG
                                    local pit_deg = -math_atan2(vy, horiz) * RAD2DEG
                                    local bdeg = 0.0
                                    if math_abs(bank_amt) > 1e-5 then
                                        local cry = vz * ax - vx * az
                                        local omega = -cry / (spd2 + 1e-6)
                                        bdeg = bank_amt * 45.0 * (2.0 * INV_PI) * math_atan(omega * 1.2) * (spd / (spd + 10.0))
                                    end
                                    local nrx = (is_finite(obj.rx) and obj.rx or 0.0) + pit_deg * orient_w
                                    local nry = (is_finite(obj.ry) and obj.ry or 0.0) + yaw_deg * orient_w
                                    local nrz = (is_finite(obj.rz) and obj.rz or 0.0) + (orient_off + bdeg) * orient_w
                                    if is_finite(nrx) then obj.rx = nrx end
                                    if is_finite(nry) then obj.ry = nry end
                                    if is_finite(nrz) then obj.rz = nrz end
                                end
                            end
                        end
                    end
                end
            end
        end
    end

    if sr_active then
        if sep_sx or sep_sy then
            local ksx, sx_var, cur_sx = sample_channel("sx", -1e4, 1e4, 1.0)
            local ksy, sy_var, cur_sy = sample_channel("sy", -1e4, 1e4, 1.0)
            if (not sx_var) and (not sy_var) then
                local kzm, zm_var, cur_zm = sample_channel("zoom", -1e6, 1e6, 100.0)
                if zm_var then
                    ksx, ksy = {}, {}
                    for i = 0, N - 1 do local sc = kzm[i] * 0.01; ksx[i] = sc; ksy[i] = sc end
                    cur_sx, cur_sy, sx_var, sy_var = cur_zm * 0.01, cur_zm * 0.01, true, true
                end
            end
            if sep_sx and sx_var and math_abs(cur_sx) > 1e-4 then
                local kt, kv, cnt = extract_1d_keys(ksx)
                local ratio = clamp(eval_1d_eased(kt, kv, cnt, t_clamped, esx_id, dsx_t) / cur_sx, -100.0, 100.0, 1.0)
                local nsx = (is_finite(obj.sx) and obj.sx or 1.0) * ratio
                if is_finite(nsx) then obj.sx = nsx end
            end
            if sep_sy and sy_var and math_abs(cur_sy) > 1e-4 then
                local kt, kv, cnt = extract_1d_keys(ksy)
                local ratio = clamp(eval_1d_eased(kt, kv, cnt, t_clamped, esy_id, dsy_t) / cur_sy, -100.0, 100.0, 1.0)
                local nsy = (is_finite(obj.sy) and obj.sy or 1.0) * ratio
                if is_finite(nsy) then obj.sy = nsy end
            end
        end
        if sep_rz then
            local krz, rz_var, cur_rz = sample_channel("rz", -1e6, 1e6, 0.0)
            if rz_var then
                local kt, kv, cnt = extract_1d_keys(krz)
                local nrz = (is_finite(obj.rz) and obj.rz or 0.0) + (eval_1d_eased(kt, kv, cnt, t_clamped, erz_id, drz_t) - cur_rz)
                if is_finite(nrz) then obj.rz = nrz end
            end
        end
    end
end

local function evict_delay_pool(delay_pool, keep_key)
    while true do
        local cnt, tot_b, oldest_k, oldest_seq = 0, 0, nil, math_huge
        for k, r in pairs(delay_pool) do
            if raw_type(r) == "table" then
                cnt = cnt + 1; tot_b = tot_b + (r.bytes or 0)
                if k ~= keep_key then
                    local sq = r.seq or 0
                    if sq < oldest_seq then oldest_seq = sq; oldest_k = k end
                end
            else
                delay_pool[k] = nil
            end
        end
        if cnt <= 6 and tot_b <= 134217728 then break end
        if oldest_k then
            delay_pool[oldest_k] = nil
        else
            local cur_r = delay_pool[keep_key]
            local hd = (raw_type(cur_r) == "table" and cur_r.head) or 1
            local tl = (raw_type(cur_r) == "table" and cur_r.tail) or 1
            if raw_type(cur_r) == "table" and raw_type(cur_r.order) == "table" and (tl - hd) > 1 then
                local ev_f = cur_r.order[hd]
                cur_r.order[hd] = nil; cur_r.head = hd + 1
                if ev_f ~= nil then
                    local ev_s = cur_r.frames[ev_f]
                    if raw_type(ev_s) == "table" then cur_r.bytes = math_max(0, (cur_r.bytes or 0) - (ev_s.nbytes or 0)) end
                    cur_r.frames[ev_f] = nil
                end
            else
                break
            end
        end
    end
end

function M.mot_afterimage_delay(obj, B, P, shader_name)
    obj = (B and B.bind) and B.bind(obj) or obj
    local px = get_px(B)
    local em, eid = tr_ease_params(P)
    local motion = em and em ~= 0 and B and B.motion_ease and function(u)
        return B.motion_ease(obj, u, em, eid, P.ease_slot, P.ease_x1, P.ease_y1, P.ease_x2, P.ease_y2)
    end
    local function safe_gv(name, t_sec, fallback)
        if raw_type(obj.getvalue) == "function" then
            local ok, v = pcall(obj.getvalue, name, t_sec)
            if ok and raw_type(v) == "number" and v >= -1e300 and v <= 1e300 then return v end
        end
        return fallback
    end
    local w, h = obj.getpixel()
    if raw_type(w) ~= "number" or raw_type(h) ~= "number" or not (w >= 1 and h >= 1) then return end
    w, h = math_floor(safe_clamp(w, 1, 8192, 1)), math_floor(safe_clamp(h, 1, 8192, 1))
    local fps = safe_clamp(obj.framerate, 1.0, 240.0, 60.0)
    local frame = math_floor(safe_clamp(obj.frame, 0, 10000000, 0))
    local t_now = safe_clamp(obj.time, 0.0, 1e6, frame / fps)
    local has_ps = (raw_type(obj.pixelshader) == "function")
    local is_ref = (raw_type(obj.getinfo) == "function") and (obj.getinfo("reference_frame") == true) or false
    local inst_key = tostring(obj.scene_id or 0) .. ":" .. tostring(obj.layer or 0) .. ":" .. tostring(obj.index or 0) .. ":" .. tostring(obj.effect_id or 1)
    _G._AUL2_BUS = _G._AUL2_BUS or {}
    _G._AUL2_BUS.delay = _G._AUL2_BUS.delay or {}
    _G._AUL2_BUS.delay_seq = (_G._AUL2_BUS.delay_seq or 0) + 1
    local delay_pool = _G._AUL2_BUS.delay
    local engine   = math_floor(safe_clamp(P.dd_eng, 0, 1, 0))
    local max_taps = (engine == 1) and 200 or 64
    local taps     = math_floor(safe_clamp(P.dd_taps, 1, max_taps, 8))
    local delay_f  = safe_clamp(P.dd_delay, 0.2, 24.0, 1.5)
    local decay    = safe_clamp(P.dd_decay, 0.1, 0.98, 0.78)
    local hue_step = safe_clamp(P.dd_hue, -360.0, 360.0, 18.0) * DEG2RAD
    local tint_amt = safe_clamp(P.dd_tamt, 0.0, 100.0, 25.0) * 0.01
    local tr1, tg1, tb1 = hex_rgb01(P.dd_tint)
    local tr2, tg2, tb2 = hex_rgb01(P.dd_tint2)
    local grad_on  = (safe_clamp(P.dd_grad, 0, 1, 0) >= 0.5)
    local clist_on = (safe_clamp(P.dd_use_clist, 0, 1, 0) >= 0.5)
    local rand_amt = safe_clamp(P.dd_rand, 0.0, 100.0, 0.0) * 0.01
    local rand_p   = math_min(2.0, rand_amt + safe_clamp(P.dd_randp, 0.0, 100.0, 0.0) * 0.01)
    local rand_s   = math_min(2.0, rand_amt + safe_clamp(P.dd_rands, 0.0, 100.0, 0.0) * 0.01)
    local rand_t   = math_min(2.0, rand_amt + safe_clamp(P.dd_randt, 0.0, 100.0, 0.0) * 0.01)
    local rand_sd  = math_floor(safe_clamp(P.dd_seed, 0, 99999, 1))
    local in_delay = safe_clamp(P.dd_indelay, -30.0, 30.0, 0.0)
    local in_ord   = math_floor(safe_clamp(P.dd_inord, 0, 3, 0))
    local add_dx   = safe_clamp(P.dd_dx, -300.0, 300.0, -16.0)
    local add_dy   = safe_clamp(P.dd_dy, -300.0, 300.0, 0.0)
    local d_scale  = safe_clamp(P.dd_dsc, -30.0, 30.0, -2.0) * 0.01
    local d_rot    = safe_clamp(P.dd_drot, -60.0, 60.0, 0.0)
    local blend_m  = math_floor(safe_clamp(P.dd_blend, 0, 2, 0))
    local front_on = (safe_clamp(P.dd_front, 0, 1, 1) >= 0.5)
    local rev_on   = (safe_clamp(P.dd_rev, 0, 1, 0) >= 0.5)
    local pad_px   = math_floor(safe_clamp(P.dd_pad, 0, 800, 0))
    local c_stops = {}
    if clist_on and raw_type(P.dd_cols) == "table" and #P.dd_cols > 0 then
        local n_raw, max_p = math_min(#P.dd_cols, 8), 0.0
        for i = 1, n_raw do
            local it = P.dd_cols[i]
            local pv = (raw_type(it) == "table" and it.pos ~= nil) and safe_clamp(tonumber(it.pos), 0.0, 100.0, 0.0) or ((n_raw > 1) and ((i - 1) / (n_raw - 1)) or 0.0)
            if pv > max_p then max_p = pv end
        end
        local p_div = (max_p > 1.001) and 100.0 or 1.0
        for i = 1, n_raw do
            local it = P.dd_cols[i]
            local cv = (raw_type(it) == "table") and (it.col or 0xffffff) or tonumber(it) or 0xffffff
            local pv = (raw_type(it) == "table" and it.pos ~= nil) and (safe_clamp(tonumber(it.pos), 0.0, 100.0, 0.0) / p_div) or ((n_raw > 1) and ((i - 1) / (n_raw - 1)) or 0.0)
            local cr, cg, cb = hex_rgb01(cv)
            c_stops[i] = { r = cr, g = cg, b = cb, p = sat01(pv) }
        end
        tbl_sort(c_stops, function(a, b) return a.p < b.p end)
    end
    local function sample_clist(u)
        local ns = #c_stops
        if ns == 0 then return tr1, tg1, tb1 end
        if ns == 1 or u <= c_stops[1].p then return c_stops[1].r, c_stops[1].g, c_stops[1].b end
        if u >= c_stops[ns].p then return c_stops[ns].r, c_stops[ns].g, c_stops[ns].b end
        for i = 1, ns - 1 do
            local a, b = c_stops[i], c_stops[i + 1]
            if u <= b.p then
                local span = b.p - a.p
                local f = (span > 1e-6) and ((u - a.p) / span) or 0.0
                return a.r + (b.r - a.r) * f, a.g + (b.g - a.g) * f, a.b + (b.b - a.b) * f
            end
        end
        return c_stops[ns].r, c_stops[ns].g, c_stops[ns].b
    end
    local function h01_d(k, salt)
        local x = math_sin(k * 127.1 + salt * 311.7 + (obj.index or 0) * 53.3 + rand_sd * 74.7) * 43758.5453123
        return x - math_floor(x)
    end
    local ind_off_f = 0.0
    local o_idx = math_floor(safe_clamp(obj.index, 0, 100000, 0))
    local o_num = math_max(1, math_floor(safe_clamp(obj.num, 1, 100000, 1)))
    if o_num > 1 and math_abs(in_delay) > 1e-4 and not (B and B.split_delay_disabled and B.split_delay_disabled(obj)) then
        local lin = o_idx / (o_num - 1)
        local u_i = lin
        if in_ord == 1 then u_i = 1.0 - lin
        elseif in_ord == 2 then u_i = math_abs(lin - 0.5) * 2.0
        elseif in_ord == 3 then u_i = h01_d(o_idx + 1, 91) end
        ind_off_f = in_delay * (o_num - 1) * u_i
    end
    local TD = safe_require_local(obj, "aul2_time_delay")
    local td_core = (raw_type(TD) == "table") and TD.TimeDelayCore or nil
    local use_gpu_ring = (engine == 0 and td_core ~= nil and td_core.has_gpu_ring(obj))
    local gpu_ring_key = "delay:" .. inst_key
    local ring = delay_pool[inst_key]
    if engine == 0 then
        local max_hist = math_min(48, math_max(8, math_floor(taps * delay_f + 4)))
        if use_gpu_ring then
            if not is_ref then td_core.push_frame(obj, gpu_ring_key, frame, max_hist, "object") end
            if ring ~= nil then delay_pool[inst_key] = nil; ring = nil end
        else
            if raw_type(ring) ~= "table" or ring.w ~= w or ring.h ~= h then
                ring = { w = w, h = h, frames = {}, order = {}, head = 1, tail = 1, bytes = 0, seq = _G._AUL2_BUS.delay_seq }
                delay_pool[inst_key] = ring
            else
                ring.seq = _G._AUL2_BUS.delay_seq
                if raw_type(ring.head) ~= "number" then ring.head = 1; ring.tail = #ring.order + 1 end
            end
            if not is_ref and not ring.frames[frame] then
                local snap = M.capture_rgba(obj, "object", 2048, w, h)
                if snap then
                    ring.order[ring.tail] = frame; ring.tail = ring.tail + 1
                    ring.frames[frame] = snap
                    ring.bytes = (ring.bytes or 0) + (snap.nbytes or 0)
                    while (ring.tail - ring.head) > max_hist do
                        local ev = ring.order[ring.head]
                        ring.order[ring.head] = nil; ring.head = ring.head + 1
                        if ev ~= nil then
                            local ev_s = ring.frames[ev]
                            if raw_type(ev_s) == "table" then ring.bytes = math_max(0, (ring.bytes or 0) - (ev_s.nbytes or 0)) end
                            ring.frames[ev] = nil
                        end
                    end
                    evict_delay_pool(delay_pool, inst_key)
                end
            end
        end
    elseif ring ~= nil then
        delay_pool[inst_key] = nil; ring = nil
    end
    local cur_x  = safe_gv("x", t_now, safe_clamp(obj.x, -1e5, 1e5, 0.0))
    local cur_y  = safe_gv("y", t_now, safe_clamp(obj.y, -1e5, 1e5, 0.0))
    local cur_z  = safe_gv("z", t_now, safe_clamp(obj.z, -1e5, 1e5, 0.0))
    local cur_rx = safe_gv("rx", t_now, safe_clamp(obj.rx, -1e5, 1e5, 0.0))
    local cur_ry = safe_gv("ry", t_now, safe_clamp(obj.ry, -1e5, 1e5, 0.0))
    local cur_rz = safe_gv("rz", t_now, safe_clamp(obj.rz, -1e5, 1e5, 0.0))
    local cur_zm = math_max(1.0, safe_gv("zoom", t_now, safe_clamp(obj.zoom, 0.01, 100.0, 1.0) * 100.0))
    local cur_al = math_max(1e-4, safe_gv("alpha", t_now, safe_clamp(obj.alpha, 0.0, 1.0, 1.0)))
    local trail, mx, my = {}, pad_px, pad_px
    local blend_str = (blend_m == 1) and "add" or ((blend_m == 2) and "screen" or "none")
    local k_from, k_to, k_step = taps, 1, -1
    if rev_on then k_from, k_to, k_step = 1, taps, 1 end
    local timing = motion and taps >= 128 and B and B.motion_samples and
        B.motion_samples(obj, taps, em, eid, P.ease_slot, P.ease_x1, P.ease_y1, P.ease_x2, P.ease_y2)
    local last_up_f = -1
    for k = k_from, k_to, k_step do
        local frac = k / taps
        local jt = rand_t * (h01_d(k, 1) - 0.5) * delay_f * 1.5
        local lag = motion and math_max(0, math_min(1, timing and timing[k] or motion(frac))) * taps or k
        local lag_f = lag * delay_f + ind_off_f + jt
        local t_past = math_max(0.0, t_now - lag_f / fps)
        local past_f = math_max(0, math_floor(frame - lag_f + 0.5))
        local jx = rand_p * (h01_d(k, 2) - 0.5) * 90.0 * frac
        local jy = rand_p * (h01_d(k, 3) - 0.5) * 90.0 * frac
        local js = math_max(0.05, 1.0 + rand_s * (h01_d(k, 4) - 0.5) * 0.45)
        local px_t  = safe_gv("x", t_past, cur_x) - cur_x + add_dx * k + jx
        local py_t  = safe_gv("y", t_past, cur_y) - cur_y + add_dy * k + jy
        local pz_t  = safe_gv("z", t_past, cur_z) - cur_z
        local prx = safe_gv("rx", t_past, cur_rx) - cur_rx
        local pry = safe_gv("ry", t_past, cur_ry) - cur_ry
        local prz = (safe_gv("rz", t_past, cur_rz) - cur_rz) + d_rot * k
        local pzm = math_max(1.0, safe_gv("zoom", t_past, cur_zm))
        local pal = sat01(safe_gv("alpha", t_past, cur_al))
        local sc  = math_max(0.02, (pzm / cur_zm) * math_max(0.05, 1.0 + d_scale * k) * js)
        local tap_a = sat01((decay ^ k) * math_min(1.0, pal / cur_al))
        trail[k] = { past_f, px_t, py_t, pz_t, prx, pry, prz, sc, tap_a }
        if tap_a > 0 then
            local angle = math_rad(prz)
            local c, s = math_abs(math_cos(angle)), math_abs(math_sin(angle))
            local bw, bh = (w * c + h * s) * sc, (w * s + h * c) * sc
            if prx ~= 0 or pry ~= 0 then bw = math_sqrt(w * w + h * h) * sc; bh = bw end
            mx = math_max(mx, math_abs(px_t) + (bw - w) * 0.5)
            my = math_max(my, math_abs(py_t) + (bh - h) * 0.5)
        end
    end
    if B and B.render and B.render.margins then
        mx, my = B.render.margins(obj, mx, my)
    else
        mx = math_max(0, math_min(math_ceil(mx), math_floor((8192 - w) * 0.5)))
        my = math_max(0, math_min(math_ceil(my), math_floor((8192 - h) * 0.5)))
    end
    local tw, th = w + 2 * mx, h + 2 * my
    obj.copybuffer("cache:aul2_delay_orig", "object")
    obj.setoption("drawtarget", "tempbuffer", tw, th)
    obj.clearbuffer("tempbuffer", tw, th)
    for k = k_from, k_to, k_step do
        local frac = k / taps
        local row = trail[k]
        local past_f, px_t, py_t, pz_t, prx, pry, prz, sc, tap_a = row[1], row[2], row[3], row[4], row[5], row[6], row[7], row[8], row[9]
        local src_buf, tap_snap = "cache:aul2_delay_orig", nil
        if engine == 0 then
            if use_gpu_ring then
                if last_up_f == past_f then
                    src_buf = "cache:aul2_delay_tap"
                else
                    local got_buf = td_core.fetch_frame(obj, gpu_ring_key, past_f, "cache:aul2_delay_tap", { skip_movie = true })
                    if got_buf then last_up_f = past_f; src_buf = got_buf end
                end
            elseif raw_type(ring) == "table" and ring.frames[past_f] then
                tap_snap = ring.frames[past_f]
                if last_up_f == past_f then
                    src_buf = "cache:aul2_delay_tap"
                elseif M.upload_rgba(obj, "cache:aul2_delay_tap", tap_snap) then
                    last_up_f = past_f; src_buf = "cache:aul2_delay_tap"
                else
                    tap_snap = nil
                end
            end
        end
        local tr, tg, tb = tr1, tg1, tb1
        if clist_on and #c_stops > 0 then
            tr, tg, tb = sample_clist(frac)
        elseif grad_on then
            tr = tr1 + (tr2 - tr1) * frac; tg = tg1 + (tg2 - tg1) * frac; tb = tb1 + (tb2 - tb1) * frac
        end
        local draw_sc = sc
        local need_upscale = (tap_snap ~= nil and (tap_snap.w ~= w or tap_snap.h ~= h))
        if has_ps and (math_abs(hue_step) > 1e-4 or tint_amt > 1e-4 or need_upscale) then
            if need_upscale then obj.clearbuffer("object", w, h) end
            px(obj, shader_name, "object", src_buf, {
                hue_step * k, tr, tg, tb, tint_amt * frac, 1.0, 1.0, 0.0
            }, "copy", "clamp")
        else
            obj.copybuffer("object", src_buf)
            if need_upscale and tap_snap.w > 0 then draw_sc = sc * (w / tap_snap.w) end
        end
        obj.setoption("blend", blend_str)
        obj.draw(px_t, py_t, pz_t, draw_sc, tap_a, prx, pry, prz)
    end
    if front_on then
        obj.copybuffer("object", "cache:aul2_delay_orig")
        obj.setoption("blend", "none")
        obj.draw(0, 0, 0, 1.0, 1.0)
    end
    obj.setoption("blend", "none")
    obj.copybuffer("object", "tempbuffer")
    obj.setoption("drawtarget", "framebuffer")
end

function M.mot_auraburn(obj, B, P, shader_name)
    local w, h = obj.getpixel()
    if raw_type(w) ~= "number" or raw_type(h) ~= "number" or w < 1 or h < 1 then return end
    local sz = math_max(1.0, math_min(200.0, tonumber(P.cb_size) or 14.0))
    local prog = math_max(0.0, math_min(100.0, tonumber(P.cb_prog) or 45.0)) * 0.01
    if P.ease_mode ~= 0 and B and raw_type(B.motion_ease) == "function" then
        prog = math_max(0.0, math_min(1.0, B.motion_ease(obj, prog, P.ease_mode, P.ease_id, P.ease_slot, P.ease_x1, P.ease_y1, P.ease_x2, P.ease_y2)))
    end
    local glow_v = math_max(0.0, math_min(6.0, tonumber(P.cb_glow) or 1.6))
    local keep_fg = (P.cb_keep == 1 or P.cb_keep == true) and 1.0 or 0.0
    local seed_v = math_max(1.0, math_min(9999.0, tonumber(P.cb_seed) or 101.0))
    local cur_t = tonumber(obj.time) or 0.0
    local c1 = math_floor(tonumber(P.cb_c1) or 0x38bdf8)
    local c2 = math_floor(tonumber(P.cb_c2) or 0xf97316)
    local c1r, c1g, c1b = (math_floor(c1 / 65536) % 256) / 255.0, (math_floor(c1 / 256) % 256) / 255.0, (c1 % 256) / 255.0
    local c2r, c2g, c2b = (math_floor(c2 / 65536) % 256) / 255.0, (math_floor(c2 / 256) % 256) / 255.0, (c2 % 256) / 255.0
    local is_flt = (raw_type(obj.getinfo) == "function") and (obj.getinfo("filter") == true) or false
    local pad_used = 0
    if (not is_flt) and raw_type(obj.effect) == "function" then
        local pad = math_min(256, math_floor(sz * 2.4 + 40))
        local px = math_min(pad, math_max(0, math_floor((8192 - w) * 0.5)))
        local py = math_min(pad, math_max(0, math_floor((8192 - h) * 0.5)))
        if px > 0 or py > 0 then
            B.render.expand_object(obj, px, py)
            local nw, nh = obj.getpixel()
            if raw_type(nw) == "number" and raw_type(nh) == "number" and nw > 0 and nh > 0 then w, h = nw, nh end
            pad_used = math_min(px, py)
        end
    end
    local aura_sc = math_max(sz * 2.2, 16.0)
    B.render.pixel(obj, shader_name, "object", "object", {
        w, h, 0.0, prog, aura_sc, glow_v, cur_t, seed_v,
        c1r, c1g, c1b, c2r, c2g, c2b, keep_fg, pad_used
    }, "copy", "clamp")
end

return M

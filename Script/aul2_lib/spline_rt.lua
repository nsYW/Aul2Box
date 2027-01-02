-- Aul2Box Spline, Trail & Tracking Line Shared Runtime (UTF-8 without BOM, LF)
-- Shared by @滑らか曲線, @移動軌跡線, @Trackingライン, and @パスと曲線 in @Aul2Box_Spline.obj2
local M = {}

local raw_type   = _G.type
local math_abs   = math.abs
local math_atan2 = math.atan2 or math.atan
local math_ceil  = math.ceil
local math_cos   = math.cos
local math_floor = math.floor
local math_huge  = math.huge
local math_max   = math.max
local math_min   = math.min
local math_pi    = math.pi
local math_sin   = math.sin
local math_sqrt  = math.sqrt
local math_tan   = math.tan
local str_format = string.format
local tbl_concat = table.concat
local tbl_insert = table.insert
local tbl_remove = table.remove
local tbl_sort   = table.sort
local pairs      = pairs
local ipairs     = ipairs
local pcall      = pcall
local tonumber   = tonumber
local tostring   = tostring

local TWO_PI  = math_pi * 2.0
local DEG2RAD = math_pi / 180.0

local GL5_T = { 0.0469100770306680, 0.2307653449471585, 0.5, 0.7692346550528415, 0.9530899229693319 }
local GL5_W = { 0.1184634425280945, 0.2393143352496832, 0.2844444444444444, 0.2393143352496832, 0.1184634425280945 }

local function get_aul2box(obj)
    local B = package and package.loaded and package.loaded.aul2box
    if raw_type(B) == "table" then return true, B end
    local ok, mod = pcall(require, "aul2box")
    if not ok and package and raw_type(package.path) == "string" and obj and raw_type(obj.getinfo) == "function" then
        local okd, dir = pcall(obj.getinfo, "script_path")
        if okd and raw_type(dir) == "string" and dir ~= "" then
            local path = package.path
            package.path = dir .. "/?.lua;" .. dir .. "/../?.lua;" .. path
            ok, mod = pcall(require, "aul2box")
            package.path = path
        end
    end
    ok = ok and raw_type(mod) == "table"
    return ok, ok and mod or nil
end

local function safe_num(v, def)
    local x = tonumber(v)
    if not x or x ~= x or x == math_huge or x == -math_huge then return def end
    return x
end

local function safe_clamp(v, lo, hi, def)
    local x = safe_num(v, def)
    if x < lo then return lo elseif x > hi then return hi end
    return x
end

local function safe_range(v, lo, hi, def)
    if raw_type(v) ~= "number" or v ~= v or not (v >= -1e300 and v <= 1e300) then return def end
    if v < lo then return lo elseif v > hi then return hi end
    return v
end

local function safe_int(v, lo, hi, def)
    return math_floor(safe_range(v, lo, hi, def) + 0.5)
end

local function vec3_norm(x, y, z)
    local l2 = x*x + y*y + z*z
    if l2 <= 1e-24 then return 0.0, 0.0, 1.0 end
    local inv = 1.0 / math_sqrt(l2)
    return x * inv, y * inv, z * inv
end

local function norm3(x, y, z)
    local l = math_sqrt(x*x + y*y + z*z)
    if l < 1e-6 then return 1.0, 0.0, 0.0 end
    local inv = 1.0 / l
    return x * inv, y * inv, z * inv
end

local function vec3_cross(ax, ay, az, bx, by, bz)
    return ay*bz - az*by, az*bx - ax*bz, ax*by - ay*bx
end

local function unpack_rgb01(col)
    local c = math_floor(safe_clamp(col, 0, 16777215, 0)) % 16777216
    if c < 0 then c = c + 16777216 end
    local r = math_floor(c / 65536)
    local rem = c - r * 65536
    return r / 255.0, math_floor(rem / 256) / 255.0, (rem % 256) / 255.0
end

local function hex_rgb(col, def)
    local c = math_floor(safe_range(tonumber(col), 0, 16777215, def))
    return (math_floor(c / 65536) % 256) / 255.0, (math_floor(c / 256) % 256) / 255.0, (c % 256) / 255.0
end

local function oklab_lerp_rgb(B, r1, g1, b1, r2, g2, b2, t)
    if B and raw_type(B.oklab_lerp) == "function" then
        return B.oklab_lerp(r1, g1, b1, r2, g2, b2, t)
    end
    return r1 + (r2 - r1) * t, g1 + (g2 - g1) * t, b1 + (b2 - b1) * t
end

local function sort_stop_pos(a, b) return a.pos < b.pos end

local function build_color_stops(cols)
    local stops = {}
    if raw_type(cols) == "table" and #cols > 0 then
        local nc = #cols
        for i = 1, nc do
            local entry = cols[i]
            local col = (raw_type(entry) == "table" and entry.col) or 0x38bdf8
            local pos = (raw_type(entry) == "table" and entry.pos) or ((nc > 1) and ((i - 1) / (nc - 1)) or 0.0)
            local r, g, b = unpack_rgb01(col)
            stops[i] = { pos = math_max(0.0, math_min(1.0, pos)), r = r, g = g, b = b }
        end
        tbl_sort(stops, sort_stop_pos)
    else
        stops[1] = { pos = 0.0, r = 0x38 / 255.0, g = 0xbd / 255.0, b = 0xf8 / 255.0 }
        stops[2] = { pos = 1.0, r = 0xf4 / 255.0, g = 0x72 / 255.0, b = 0xb6 / 255.0 }
    end
    return stops
end

local function sample_gradient(B, stops, u)
    local n = #stops
    if n == 1 or u <= stops[1].pos then return stops[1].r, stops[1].g, stops[1].b end
    if u >= stops[n].pos then return stops[n].r, stops[n].g, stops[n].b end
    for i = 1, n - 1 do
        local s0, s1 = stops[i], stops[i + 1]
        if u <= s1.pos then
            local span = s1.pos - s0.pos
            return oklab_lerp_rgb(B, s0.r, s0.g, s0.b, s1.r, s1.g, s1.b, (span > 1e-6) and ((u - s0.pos) / span) or 0.0)
        end
    end
    return stops[n].r, stops[n].g, stops[n].b
end

local function rotate_hue_rgb(r, g, b, deg)
    if math_abs(deg) < 1e-4 then return r, g, b end
    local rad = deg * DEG2RAD
    local ca, sa = math_cos(rad), math_sin(rad)
    local k = (1.0 - ca) / 3.0
    local s3 = sa * 0.577350269
    local nr = (ca + k) * r + (k - s3) * g + (k + s3) * b
    local ng = (k + s3) * r + (ca + k) * g + (k - s3) * b
    local nb = (k - s3) * r + (k + s3) * g + (ca + k) * b
    return math_max(0.0, math_min(1.0, nr)), math_max(0.0, math_min(1.0, ng)), math_max(0.0, math_min(1.0, nb))
end

local function curve_noise2(B, x, y)
    if B and raw_type(B.simplex2) == "function" then return B.simplex2(x, y) end
    return 0.55*math_sin(x*2.13 + y*1.37) + 0.30*math_cos(x*4.31 - y*2.71) + 0.15*math_sin(x*8.17 + y*5.03)
end

-- ============================================================================
-- 1. @滑らか曲線 / @パスと曲線 (family_mode == 0)
-- ============================================================================

function M.run_smooth(obj, P, anchor_fn, sync_fn, g)
    local _abok, B = get_aul2box(obj)
    obj = _abok and B.bind and B.bind(obj) or obj
    local ease_mode = P.ease_mode == 4 and 1 or P.ease_mode
    local ease_id = P.ease_mode == 4 and P.ease_pick or P.ease_id
    local motion_time = obj.time
    local trim_start, trim_end = P.trim_start, P.trim_end
    if ease_mode and ease_mode ~= 0 and _abok then
        if P.timing_scope ~= 2 then
            motion_time = B.motion_time(obj, ease_mode, ease_id, P.ease_slot, P.ease_x1, P.ease_y1, P.ease_x2, P.ease_y2)
        end
        if P.timing_scope ~= 1 then
            local function ease_percent(v)
                return B.motion_ease(obj, v * 0.01, ease_mode, ease_id, P.ease_slot, P.ease_x1, P.ease_y1, P.ease_x2, P.ease_y2) * 100
            end
            trim_start = ease_percent(trim_start)
            trim_end = ease_percent(trim_end)
        end
    end

    local ctype = math_floor(safe_clamp(P.curve_type, 0, 4, 0))
    local n_ctrl = math_floor(safe_clamp(P.pt_count, 2, 16, 4))
    local is_3d, is_loop = (P.anchor_3d ~= 0), (P.closed_loop ~= 0)
    local stride = is_3d and 3 or 2
    _G._AU2_SPLINE_STRIDE = _G._AU2_SPLINE_STRIDE or {}
    local skey = tostring(obj.id or (tostring(obj.scene_id or 0) .. ":" .. tostring(obj.layer or 0) .. ":" .. tostring(obj.effect_id or 1)))
    local prev_stride = _G._AU2_SPLINE_STRIDE[skey]
    local cur_tbl = (raw_type(P.pts) == "table") and P.pts or nil
    if not prev_stride and cur_tbl then
        if #cur_tbl == n_ctrl * 3 then prev_stride = 3
        elseif #cur_tbl == n_ctrl * 2 then prev_stride = 2
        else prev_stride = (#cur_tbl % 3 == 0 and #cur_tbl % 2 ~= 0) and 3 or stride end
    end
    prev_stride = prev_stride or stride
    local def_pts = {}
    for i = 1, n_ctrl do
        local fx = ((i - 1) / math_max(1, n_ctrl - 1) - 0.5) * 600.0
        local px_i, py_i, pz_i = fx, 0.0, 0.0
        if cur_tbl then
            local s_use = (#cur_tbl == n_ctrl * stride) and stride
                          or ((#cur_tbl == n_ctrl * 3) and 3
                          or ((#cur_tbl == n_ctrl * 2) and 2 or prev_stride))
            local bi = (i - 1) * s_use
            if cur_tbl[bi + 1] ~= nil and cur_tbl[bi + 2] ~= nil then
                px_i = safe_num(cur_tbl[bi + 1], fx)
                py_i = safe_num(cur_tbl[bi + 2], 0.0)
                if is_3d and s_use == 3 and cur_tbl[bi + 3] ~= nil then
                    pz_i = safe_num(cur_tbl[bi + 3], 0.0)
                end
            end
        end
        local oi = (i - 1) * stride
        def_pts[oi + 1] = px_i
        def_pts[oi + 2] = py_i
        if is_3d then def_pts[oi + 3] = pz_i end
    end
    if prev_stride ~= stride and cur_tbl then
        for k = #cur_tbl, 1, -1 do cur_tbl[k] = nil end
        for k = 1, #def_pts do cur_tbl[k] = def_pts[k] end
    end
    do
        local cnt, k0 = 0, nil
        for k in pairs(_G._AU2_SPLINE_STRIDE) do cnt = cnt + 1; if k ~= skey and not k0 then k0 = k end end
        if cnt >= 64 and k0 then _G._AU2_SPLINE_STRIDE[k0] = nil end
        _G._AU2_SPLINE_STRIDE[skey] = stride
    end
    if raw_type(obj.setanchor) == "function" then
        local sa = anchor_fn or obj.setanchor
        local got = is_3d and sa("pts", n_ctrl, "xyz", is_loop and "loop" or "line", "color", 0x38bdf8, def_pts)
                          or  sa("pts", n_ctrl, is_loop and "loop" or "line", "color", 0x38bdf8, def_pts)
        if sync_fn then sync_fn() end
        if raw_type(got) == "number" and got == got and got >= 2 then n_ctrl = math_min(16, math_floor(got)) end
    end
    local src_pts = (raw_type(P.pts) == "table" and #P.pts >= n_ctrl * stride) and P.pts or def_pts
    local cx, cy, cz = {}, {}, {}
    for i = 1, n_ctrl do
        local base = (i - 1) * stride
        cx[i] = safe_num(src_pts[base + 1], ((i - 1) / math_max(1, n_ctrl - 1) - 0.5) * 600.0)
        cy[i] = safe_num(src_pts[base + 2], 0.0)
        cz[i] = is_3d and safe_num(src_pts[base + 3], 0.0) or 0.0
    end

    local eval_curve, nurbs_arclut
    if B and B.build_spline_evaluator then
        eval_curve, nurbs_arclut = B.build_spline_evaluator({
            ctype = ctype, n_ctrl = n_ctrl, cx = cx, cy = cy, cz = cz, is_loop = is_loop,
            nurbs_w_mid = P.nurbs_w_mid, nurbs_deg = P.nurbs_deg,
            tcb_t = P.tcb_t, tcb_c = P.tcb_c, tcb_b = P.tcb_b,
        })
    else
        eval_curve = function(u)
            local segs = is_loop and n_ctrl or (n_ctrl - 1)
            if segs < 1 then return cx[1], cy[1], cz[1] end
            local s = u * segs
            local i = math_max(0, math_min(segs - 1, math_floor(s)))
            local f = math_max(0.0, math_min(1.0, s - i))
            local i1 = i + 1
            local i2 = is_loop and ((i + 1) % n_ctrl + 1) or math_min(n_ctrl, i1 + 1)
            return cx[i1] + (cx[i2] - cx[i1]) * f, cy[i1] + (cy[i2] - cy[i1]) * f, cz[i1] + (cz[i2] - cz[i1]) * f
        end
    end

    obj.load("figure", "四角形", 0xffffff, 4)
    local t_start = safe_clamp(trim_start, 0.0, 100.0, 0.0) * 0.01
    local t_end   = safe_clamp(trim_end, 0.0, 100.0, 100.0) * 0.01
    if t_end <= t_start + 1e-5 then obj.clearbuffer("object", 1, 1); return end

    local divs = math_floor(safe_clamp(P.divisions, 16, 256, 96))
    local do_arc, do_rmf, do_shade = (P.arc_uniform ~= 0), (P.use_rmf ~= 0), (P.use_shading ~= 0)
    local w_start = safe_clamp(P.width_start, 0.5, 300.0, 22.0)
    local w_end   = safe_clamp(P.width_end, 0.5, 300.0, 6.0)
    local t_pow   = safe_clamp(P.taper_pow, 0.2, 4.0, 1.0)
    local prof_mode = math_floor(safe_clamp(P.tm_profile, 0, 3, 0))
    local dash_cnt  = safe_clamp(P.tm_dash_cnt, 0.0, 64.0, 0.0)
    local dash_duty = safe_clamp(P.tm_dash_duty, 5.0, 95.0, 55.0) * 0.01
    local dash_ph   = safe_clamp(P.tm_dash_phase, -10.0, 10.0, 0.0)
    local halo_amt  = safe_clamp(P.tm_halo_amt, 0.0, 2.0, 0.0)
    local halo_sc   = safe_clamp(P.tm_halo_scale, 1.2, 6.0, 2.4)
    local cap_st    = math_floor(safe_clamp(P.tm_cap_start, 0, 3, 0))
    local cap_ed    = math_floor(safe_clamp(P.tm_cap_end, 0, 3, 0))
    local cap_sz    = safe_clamp(P.tm_cap_size, 0.5, 8.0, 2.6)
    local show_mk   = (P.tm_markers ~= 0)
    local mk_sz     = safe_clamp(P.tm_marker_sz, 2.0, 80.0, 10.0)
    local n_amp     = safe_clamp(P.tm_noise_amp, 0.0, 300.0, 0.0)
    local n_freq    = safe_clamp(P.tm_noise_freq, 0.5, 24.0, 4.0)
    local n_spd     = safe_clamp(P.tm_noise_spd, -10.0, 10.0, 1.5)
    local hollow_r  = safe_clamp(P.tm_hollow, 0.0, 95.0, 0.0) * 0.01
    local strands   = math_floor(safe_clamp(P.rb_strands, 1, 32, 1))
    local s_jitter  = safe_clamp(P.rb_jitter, 0.0, 200.0, 18.0)
    local hue_rng   = safe_clamp(P.rb_hue_rng, 0.0, 360.0, 60.0)
    local cur_time  = safe_clamp(motion_time, 0.0, 1e6, 0.0)

    local n_bins, lut, total_len = 64, nil, 0.0
    if do_arc and not nurbs_arclut then
        lut = { [0] = 0.0 }
        local du = 1.0 / n_bins
        for i = 0, n_bins - 1 do
            local u0, seg_l = i * du, 0.0
            for g = 1, 5 do
                local um = u0 + GL5_T[g] * du
                local ua, ub = math_max(0.0, um - 1e-4), math_min(1.0, um + 1e-4)
                local x0, y0, z0 = eval_curve(ua)
                local x1, y1, z1 = eval_curve(ub)
                local dh = math_max(ub - ua, 1e-9)
                local dx, dy, dz = (x1 - x0) / dh, (y1 - y0) / dh, (z1 - z0) / dh
                seg_l = seg_l + GL5_W[g] * math_sqrt(dx*dx + dy*dy + dz*dz)
            end
            total_len = total_len + seg_l * du
            lut[i + 1] = total_len
        end
    end
    local function invert_arclen(sn)
        if total_len <= 1e-9 then return sn end
        local tgt = math_max(0.0, math_min(1.0, sn)) * total_len
        local lo, hi = 0, n_bins
        while lo + 1 < hi do
            local m = math_floor((lo + hi) * 0.5)
            if lut[m] <= tgt then lo = m else hi = m end
        end
        local sp = lut[hi] - lut[lo]
        return (lo + ((sp > 1e-12) and ((tgt - lut[lo]) / sp) or 0.0)) / n_bins
    end

    local stops = build_color_stops(P.ribbon_cols)
    local px, py, pz, tx, ty, tz, hw_arr, cr_arr, cg_arr, cb_arr = {}, {}, {}, {}, {}, {}, {}, {}, {}, {}
    for i = 0, divs do
        local frac = i / divs
        local sn = t_start + (t_end - t_start) * frac
        local u = (nurbs_arclut and do_arc) and nurbs_arclut:arc_to_u(sn * nurbs_arclut.total) or (do_arc and invert_arclen(sn) or sn)
        px[i], py[i], pz[i] = eval_curve(u)
        local base_w = w_start + (w_end - w_start) * (frac ^ t_pow)
        if prof_mode == 1 then
            base_w = math_max(w_start, w_end) * (math_max(0.0, math_sin(frac * math_pi)) ^ t_pow)
        elseif prof_mode == 2 then
            base_w = math_max(w_start, w_end) * (0.04 + 0.96 * (math_max(0.0, 1.0 - frac) ^ (t_pow * 1.8)))
        elseif prof_mode == 3 then
            base_w = base_w * (0.55 + 0.45 * math_sin(frac * TWO_PI * 4.0 - cur_time * 4.0))
        end
        hw_arr[i] = math_max(0.25, base_w * 0.5)
        cr_arr[i], cg_arr[i], cb_arr[i] = sample_gradient(B, stops, frac)
    end
    if n_amp > 1e-4 then
        for i = 0, divs do
            local frac = i / divs
            local sn = t_start + (t_end - t_start) * frac
            local env_s = 0.15 + 0.85 * (is_loop and 1.0 or math_sin(frac * math_pi))
            px[i] = px[i] + curve_noise2(B, sn * n_freq, cur_time * n_spd + 1.3) * n_amp * env_s
            py[i] = py[i] + curve_noise2(B, sn * n_freq + 19.7, cur_time * n_spd + 7.1) * n_amp * env_s
            pz[i] = pz[i] + curve_noise2(B, sn * n_freq + 43.3, cur_time * n_spd + 13.9) * n_amp * env_s * 0.65
        end
    end
    local full_loop = is_loop and (t_start <= 1e-4) and (t_end >= 1.0 - 1e-4)
    for i = 0, divs do
        local i0, i1
        if full_loop and (i == 0 or i == divs) then
            i0, i1 = math_max(0, divs - 1), math_min(divs, 1)
        else
            i0, i1 = math_max(0, i - 1), math_min(divs, i + 1)
        end
        tx[i], ty[i], tz[i] = vec3_norm(px[i1] - px[i0], py[i1] - py[i0], pz[i1] - pz[i0])
    end

    local rx, ry, rz, bx, by, bz = {}, {}, {}, {}, {}, {}
    do
        local _pb_s = math_floor(safe_clamp(P.pb_pub_slot, 0, 32, 0))
        if _pb_s >= 1 then
            local _pok, _PC = pcall(require, "aul2_path_cloner")
            if _pok and raw_type(_PC) == "table" and _PC.PathBus then
                local _pb_pts = {}
                for i = 0, divs do _pb_pts[i + 1] = { px[i], py[i], pz[i] } end
                _PC.PathBus.publish(obj, _pb_s, _pb_pts, { pre_sampled = true, closed = full_loop, is3d = is_3d, global = g })
            end
        end
    end
    if do_rmf and B and raw_type(B.bishop_frame) == "function" then
        local pts_in = {}
        for i = 0, divs do pts_in[i + 1] = { px[i], py[i], pz[i] } end
        local frames = B.bishop_frame(pts_in, full_loop, { 0.0, 0.0, 1.0 })
        for i = 0, divs do
            local f = frames[i + 1]
            if f then
                tx[i], ty[i], tz[i] = f.t[1], f.t[2], f.t[3]
                rx[i], ry[i], rz[i] = f.r[1], f.r[2], f.r[3]
                bx[i], by[i], bz[i] = f.s[1], f.s[2], f.s[3]
            end
        end
    else
        for i = 0, divs do
            local ux, uy, uz = 0.0, 0.0, 1.0
            if math_abs(tx[i]*ux + ty[i]*uy + tz[i]*uz) > 0.94 then ux, uy, uz = 0.0, 1.0, 0.0 end
            rx[i], ry[i], rz[i] = vec3_norm(vec3_cross(ux, uy, uz, tx[i], ty[i], tz[i]))
            bx[i], by[i], bz[i] = vec3_cross(tx[i], ty[i], tz[i], rx[i], ry[i], rz[i])
        end
    end

    local lx, ly, lz = vec3_norm(0.45, -0.55, -0.70)
    local verts, vn, halo_verts, hvn = {}, 0, {}, 0
    local function push_quad(x0,y0,z0,r0,g0,b0, x1,y1,z1,r1,g1,b1, x2,y2,z2,r2,g2,b2, x3,y3,z3,r3,g3,b3)
        verts[vn+1] = { x0, y0, z0, r0, g0, b0, 1.0 }
        verts[vn+2] = { x1, y1, z1, r1, g1, b1, 1.0 }
        verts[vn+3] = { x2, y2, z2, r2, g2, b2, 1.0 }
        verts[vn+4] = { x3, y3, z3, r3, g3, b3, 1.0 }
        vn = vn + 4
    end
    local function push_halo(x0,y0,z0, x1,y1,z1, x2,y2,z2, x3,y3,z3, r,g,b,a)
        local pr, pg, pb = r * a, g * a, b * a
        halo_verts[hvn+1] = { x0, y0, z0, pr, pg, pb, a }
        halo_verts[hvn+2] = { x1, y1, z1, pr, pg, pb, a }
        halo_verts[hvn+3] = { x2, y2, z2, pr, pg, pb, a }
        halo_verts[hvn+4] = { x3, y3, z3, pr, pg, pb, a }
        hvn = hvn + 4
    end

    local function draw_strands()
        for si = 1, strands do
            local su = (strands > 1) and ((si - 1) / (strands - 1) - 0.5) or 0.0
            local h_deg = su * hue_rng
            local ang_s = (si - 1) * 2.39996323
            local jr_base = (strands > 1) and (s_jitter * (0.28 + 0.72 * ((si * 0.61803399) % 1.0))) or 0.0
            local j_ca, j_sa = math_cos(ang_s), math_sin(ang_s)
            local s_wmul = (strands > 1) and math_max(0.35, 1.0 / math_sqrt(strands * 0.45)) or 1.0
            for i = 0, divs - 1 do
                local draw_seg = true
                if dash_cnt > 0.01 then
                    local cyc = (((i + 0.5) / divs) * dash_cnt + dash_ph * cur_time) % 1.0
                    if cyc < 0.0 then cyc = cyc + 1.0 end
                    draw_seg = (cyc <= dash_duty)
                end
                if draw_seg then
                    local j = i + 1
                    local s0 = do_shade and (0.55 + 0.55 * math_abs(bx[i]*lx + by[i]*ly + bz[i]*lz)) or 1.0
                    local s1 = do_shade and (0.55 + 0.55 * math_abs(bx[j]*lx + by[j]*ly + bz[j]*lz)) or 1.0
                    local cr0, cg0, cb0 = rotate_hue_rgb(cr_arr[i], cg_arr[i], cb_arr[i], h_deg)
                    local cr1, cg1, cb1 = rotate_hue_rgb(cr_arr[j], cg_arr[j], cb_arr[j], h_deg)
                    local r0, g0, b0 = math_min(1, cr0*s0), math_min(1, cg0*s0), math_min(1, cb0*s0)
                    local r1, g1, b1 = math_min(1, cr1*s1), math_min(1, cg1*s1), math_min(1, cb1*s1)
                    local w0, w1 = hw_arr[i] * s_wmul, hw_arr[j] * s_wmul
                    local ox0, oy0, oz0, ox1, oy1, oz1 = 0.0, 0.0, 0.0, 0.0, 0.0, 0.0
                    if jr_base > 1e-4 then
                        local fi, fj = i / divs, j / divs
                        local wi = jr_base * (0.35 + 0.65 * math_sin(fi * TWO_PI * 2.0 + si * 1.7 + cur_time * 1.4))
                        local wj = jr_base * (0.35 + 0.65 * math_sin(fj * TWO_PI * 2.0 + si * 1.7 + cur_time * 1.4))
                        ox0 = (rx[i]*j_ca + bx[i]*j_sa) * wi; oy0 = (ry[i]*j_ca + by[i]*j_sa) * wi; oz0 = (rz[i]*j_ca + bz[i]*j_sa) * wi
                        ox1 = (rx[j]*j_ca + bx[j]*j_sa) * wj; oy1 = (ry[j]*j_ca + by[j]*j_sa) * wj; oz1 = (rz[j]*j_ca + bz[j]*j_sa) * wj
                    end
                    local p0x, p0y, p0z = px[i] + ox0, py[i] + oy0, pz[i] + oz0
                    local p1x, p1y, p1z = px[j] + ox1, py[j] + oy1, pz[j] + oz1
                    if hollow_r > 0.01 then
                        local in0, in1 = w0 * hollow_r, w1 * hollow_r
                        push_quad(p0x+rx[i]*w0, p0y+ry[i]*w0, p0z+rz[i]*w0, r0,g0,b0,
                                  p1x+rx[j]*w1, p1y+ry[j]*w1, p1z+rz[j]*w1, r1,g1,b1,
                                  p1x+rx[j]*in1, p1y+ry[j]*in1, p1z+rz[j]*in1, r1,g1,b1,
                                  p0x+rx[i]*in0, p0y+ry[i]*in0, p0z+rz[i]*in0, r0,g0,b0)
                        push_quad(p0x-rx[i]*in0, p0y-ry[i]*in0, p0z-rz[i]*in0, r0,g0,b0,
                                  p1x-rx[j]*in1, p1y-ry[j]*in1, p1z-rz[j]*in1, r1,g1,b1,
                                  p1x-rx[j]*w1, p1y-ry[j]*w1, p1z-rz[j]*w1, r1,g1,b1,
                                  p0x-rx[i]*w0, p0y-ry[i]*w0, p0z-rz[i]*w0, r0,g0,b0)
                    else
                        push_quad(p0x+rx[i]*w0, p0y+ry[i]*w0, p0z+rz[i]*w0, r0,g0,b0,
                                  p1x+rx[j]*w1, p1y+ry[j]*w1, p1z+rz[j]*w1, r1,g1,b1,
                                  p1x-rx[j]*w1, p1y-ry[j]*w1, p1z-rz[j]*w1, r1,g1,b1,
                                  p0x-rx[i]*w0, p0y-ry[i]*w0, p0z-rz[i]*w0, r0,g0,b0)
                    end
                    if halo_amt > 0.01 then
                        local hw0, hw1 = w0 * halo_sc, w1 * halo_sc
                        push_halo(p0x+rx[i]*hw0, p0y+ry[i]*hw0, p0z+rz[i]*hw0,
                                  p1x+rx[j]*hw1, p1y+ry[j]*hw1, p1z+rz[j]*hw1,
                                  p1x-rx[j]*hw1, p1y-ry[j]*hw1, p1z-rz[j]*hw1,
                                  p0x-rx[i]*hw0, p0y-ry[i]*hw0, p0z-rz[i]*hw0,
                                  (cr0+cr1)*0.5, (cg0+cg1)*0.5, (cb0+cb1)*0.5, math_min(0.85, 0.32 * halo_amt))
                        if hollow_r <= 0.01 then
                            local cw0, cw1 = w0 * 0.42, w1 * 0.42
                            push_halo(p0x+rx[i]*cw0, p0y+ry[i]*cw0, p0z+rz[i]*cw0,
                                      p1x+rx[j]*cw1, p1y+ry[j]*cw1, p1z+rz[j]*cw1,
                                      p1x-rx[j]*cw1, p1y-ry[j]*cw1, p1z-rz[j]*cw1,
                                      p0x-rx[i]*cw0, p0y-ry[i]*cw0, p0z-rz[i]*cw0, 1,1,1, math_min(0.95, 0.55 * halo_amt))
                        end
                    end
                end
            end
        end
    end
    draw_strands()

    if hollow_r > 0.01 and not full_loop then
        local function push_endbar(idx_pt, dir_sgn)
            local w_e = hw_arr[idx_pt]
            local bar_t = math_max(1.0, w_e * (1.0 - hollow_r))
            local r_e, g_e, b_e = cr_arr[idx_pt], cg_arr[idx_pt], cb_arr[idx_pt]
            local ax, ay, az = px[idx_pt], py[idx_pt], pz[idx_pt]
            local bx_e, by_e, bz_e = ax + tx[idx_pt]*dir_sgn*bar_t, ay + ty[idx_pt]*dir_sgn*bar_t, az + tz[idx_pt]*dir_sgn*bar_t
            push_quad(ax+rx[idx_pt]*w_e, ay+ry[idx_pt]*w_e, az+rz[idx_pt]*w_e, r_e,g_e,b_e,
                      bx_e+rx[idx_pt]*w_e, by_e+ry[idx_pt]*w_e, bz_e+rz[idx_pt]*w_e, r_e,g_e,b_e,
                      bx_e-rx[idx_pt]*w_e, by_e-ry[idx_pt]*w_e, bz_e-rz[idx_pt]*w_e, r_e,g_e,b_e,
                      ax-rx[idx_pt]*w_e, ay-ry[idx_pt]*w_e, az-rz[idx_pt]*w_e, r_e,g_e,b_e)
        end
        push_endbar(0, -1.0)
        push_endbar(divs, 1.0)
    end

    local function emit_cap(idx_pt, dir_sgn, cap_kind)
        if cap_kind == 0 then return end
        local cx_p, cy_p, cz_p = px[idx_pt], py[idx_pt], pz[idx_pt]
        local dtx, dty, dtz = tx[idx_pt]*dir_sgn, ty[idx_pt]*dir_sgn, tz[idx_pt]*dir_sgn
        local drx, dry, drz, dbx, dby, dbz = rx[idx_pt], ry[idx_pt], rz[idx_pt], bx[idx_pt], by[idx_pt], bz[idx_pt]
        local sz = math_max(hw_arr[idx_pt], 2.0) * cap_sz
        local cr, cg, cb = cr_arr[idx_pt], cg_arr[idx_pt], cb_arr[idx_pt]
        if cap_kind == 1 then
            local tipx, tipy, tipz = cx_p + dtx*(sz*1.65), cy_p + dty*(sz*1.65), cz_p + dtz*(sz*1.65)
            local backx, backy, backz = cx_p - dtx*(sz*0.35), cy_p - dty*(sz*0.35), cz_p - dtz*(sz*0.35)
            for p = 1, 2 do
                local ax, ay, az = (p == 1) and drx or dbx, (p == 1) and dry or dby, (p == 1) and drz or dbz
                push_quad(tipx,tipy,tipz,cr,cg,cb, backx+ax*sz,backy+ay*sz,backz+az*sz,cr,cg,cb, cx_p,cy_p,cz_p,cr,cg,cb, backx-ax*sz,backy-ay*sz,backz-az*sz,cr,cg,cb)
            end
        elseif cap_kind == 2 then
            local tipx, tipy, tipz = cx_p + dtx*sz, cy_p + dty*sz, cz_p + dtz*sz
            local backx, backy, backz = cx_p - dtx*sz, cy_p - dty*sz, cz_p - dtz*sz
            for p = 1, 2 do
                local ax, ay, az = (p == 1) and drx or dbx, (p == 1) and dry or dby, (p == 1) and drz or dbz
                push_quad(tipx,tipy,tipz,cr,cg,cb, cx_p+ax*sz*0.72,cy_p+ay*sz*0.72,cz_p+az*sz*0.72,cr,cg,cb, backx,backy,backz,cr,cg,cb, cx_p-ax*sz*0.72,cy_p-ay*sz*0.72,cz_p-az*sz*0.72,cr,cg,cb)
            end
        else
            local r_dot = sz * 0.75
            for k = 0, 11 do
                local a0, a1 = (k / 12) * TWO_PI, ((k + 1) / 12) * TWO_PI
                local c0, s0, c1, s1 = math_cos(a0), math_sin(a0), math_cos(a1), math_sin(a1)
                push_quad(cx_p,cy_p,cz_p,cr,cg,cb, cx_p+(dtx*c0+drx*s0)*r_dot,cy_p+(dty*c0+dry*s0)*r_dot,cz_p+(dtz*c0+drz*s0)*r_dot,cr,cg,cb,
                          cx_p+(dtx*c1+drx*s1)*r_dot,cy_p+(dty*c1+dry*s1)*r_dot,cz_p+(dtz*c1+drz*s1)*r_dot,cr,cg,cb, cx_p,cy_p,cz_p,cr,cg,cb)
            end
        end
    end
    emit_cap(0, -1.0, cap_st)
    emit_cap(divs, 1.0, cap_ed)

    if show_mk then
        for i = 1, n_ctrl do
            local mr, mg, mb = sample_gradient(B, stops, (n_ctrl > 1) and ((i - 1) / (n_ctrl - 1)) or 0.0)
            local mx, my, mz = cx[i], cy[i], cz[i]
            push_quad(mx,my-mk_sz,mz,mr,mg,mb, mx+mk_sz,my,mz,mr,mg,mb, mx,my+mk_sz,mz,mr,mg,mb, mx-mk_sz,my,mz,mr,mg,mb)
            push_quad(mx,my-mk_sz,mz,mr,mg,mb, mx,my,mz+mk_sz,mr,mg,mb, mx,my+mk_sz,mz,mr,mg,mb, mx,my,mz-mk_sz,mr,mg,mb)
        end
    end

    if vn < 4 and hvn < 4 then obj.alpha = 0.0; return end
    if vn >= 4 then obj.drawpoly(verts, 4, 1.0) end
    if hvn >= 4 then obj.setoption("blend", "add"); obj.drawpoly(halo_verts, 4, 1.0); obj.setoption("blend", "none") end
end

-- ============================================================================
-- 2. @移動軌跡線 / @パスと曲線 (family_mode == 1)
-- ============================================================================

function M.run_trail(obj, P, g)
    local _abok, B = get_aul2box(obj)
    obj = _abok and B.bind and B.bind(obj) or obj
    local ease_mode = P.ease_mode == 4 and 1 or P.ease_mode
    local ease_id = P.ease_mode == 4 and P.ease_pick or P.ease_id
    local motion_time = obj.time
    if ease_mode and ease_mode ~= 0 and _abok then
        motion_time = B.motion_time(obj, ease_mode, ease_id, P.ease_slot, P.ease_x1, P.ease_y1, P.ease_x2, P.ease_y2)
    end

    local stops = build_color_stops(P.trail_cols)
    local mode = math_floor(safe_clamp(P.src_mode, 0, 2, 0))
    local slot = math_floor(safe_clamp(P.bus_slot, 1, 16, 1))
    local n_len = math_floor(safe_clamp(P.trail_len, 4, 120, 36))
    local hw0 = safe_clamp(P.head_w, 1.0, 200.0, 22.0) * 0.5
    local hw1 = safe_clamp(P.tail_w, 0.0, 100.0, 1.5) * 0.5
    local t_pow = safe_clamp(P.taper_pow, 0.2, 4.0, 1.3)
    local h_amt = safe_clamp(P.halo_amt, 0.0, 2.0, 0.75)
    local h_sc = safe_clamp(P.halo_sc, 1.2, 6.0, 2.4)
    local rad = safe_clamp(P.orb_rad, 20.0, 1200.0, 220.0)
    local spd = safe_clamp(P.orb_spd, -10.0, 10.0, 2.2)
    local jamp = safe_clamp(P.jitter_amp, 0.0, 120.0, 0.0)
    local t_now = safe_clamp(motion_time, 0.0, 1e6, 0.0)
    local fps = math_max(1.0, safe_clamp(obj.framerate, 1.0, 1000.0, 60.0))
    local frame = math_floor(safe_clamp(obj.frame, 0, 1e7, 0))

    local pts_list = {}
    if mode == 2 then
        local span_t = n_len / fps
        for i = 0, n_len - 1 do
            local ti = t_now - (i / math_max(1, n_len - 1)) * span_t
            local ph = ti * spd
            local x = math_cos(ph) * rad + math_cos(ph * 2.3) * rad * 0.25
            local y = math_sin(ph * 1.5) * rad * 0.65
            local z = math_sin(ph) * rad * 0.75
            pts_list[i + 1] = { x, y, z }
        end
    else
        local cur_scene = obj.scene_id or 0
        local is_ref = (raw_type(obj.getinfo) == "function" and select(2, pcall(obj.getinfo, "reference_frame")) == true)
        local cur_batch = (raw_type(obj.getinfo) == "function" and select(2, pcall(obj.getinfo, "rendering_id"))) or nil
        local fr_s = math_floor(safe_clamp(obj.frame_s, -1e7, 1e7, 0))
        local cur_abs_frame = math_floor(safe_clamp(obj.originframe, -1e7, 1e7, fr_s + frame))
        local scene_key = is_ref and ("ref_" .. tostring(cur_scene)) or cur_scene
        local function trail_target_valid(entry)
            if raw_type(entry) ~= "table" then return false end
            if entry.scene_id ~= nil and entry.scene_id ~= cur_scene then return false end
            if entry.scene ~= nil and entry.scene ~= cur_scene then return false end
            if entry.reference ~= nil and (entry.reference == true) ~= is_ref then return false end
            if entry.scene_id == nil and entry.scene == nil and is_ref then return false end
            local pf = (entry.frame_abs ~= nil) and entry.frame_abs or entry.published_frame
            if pf ~= nil and pf ~= cur_abs_frame then return false end
            if entry.batch ~= nil and cur_batch ~= nil and entry.batch ~= cur_batch then return false end
            return true
        end
        local cx, cy, cz = 0.0, 0.0, 0.0
        if mode == 1 then
            local bus = _G._AUL2_BUS
            local by_sc = (raw_type(bus) == "table" and raw_type(bus.cam_targets_by_scene) == "table") and bus.cam_targets_by_scene[scene_key] or nil
            local tgt = (raw_type(by_sc) == "table") and by_sc[slot] or nil
            if not trail_target_valid(tgt) then
                local legacy = (raw_type(bus) == "table" and raw_type(bus.cam_targets) == "table") and bus.cam_targets[slot] or nil
                tgt = (not is_ref and cur_scene == 0 and trail_target_valid(legacy)) and legacy or nil
            end
            if not tgt then
                local ok_al, al = pcall(require, "aul2_lib.anchor_link")
                if ok_al and raw_type(al) == "table" and raw_type(al.resolve_3d) == "function" then
                    tgt = al.resolve_3d(obj, slot, { global = g })
                end
            end
            if raw_type(tgt) == "table" then
                cx = safe_clamp(tgt.x, -1e6, 1e6, 0.0) - safe_clamp(obj.x, -1e6, 1e6, 0.0)
                cy = safe_clamp(tgt.y, -1e6, 1e6, 0.0) - safe_clamp(obj.y, -1e6, 1e6, 0.0)
                cz = safe_clamp(tgt.z, -1e6, 1e6, 0.0) - safe_clamp(obj.z, -1e6, 1e6, 0.0)
            end
        else
            cx = safe_clamp(obj.x, -1e6, 1e6, 0.0) + safe_clamp(obj.ox, -1e6, 1e6, 0.0)
            cy = safe_clamp(obj.y, -1e6, 1e6, 0.0) + safe_clamp(obj.oy, -1e6, 1e6, 0.0)
            cz = safe_clamp(obj.z, -1e6, 1e6, 0.0) + safe_clamp(obj.oz, -1e6, 1e6, 0.0)
        end
        _G._AU2_TRAIL_HIST = _G._AU2_TRAIL_HIST or {}
        _G._AU2_TRAIL_SEQ = (_G._AU2_TRAIL_SEQ or 0) + 1
        local base_key = tostring(cur_scene) .. ":" .. tostring(obj.layer or 0) .. ":" .. tostring(obj.effect_id or 1) .. ":" .. tostring(obj.id or 0) .. ":" .. tostring(fr_s)
        local key = (is_ref and "ref:" or "") .. base_key
        local st = _G._AU2_TRAIL_HIST[key]
        if is_ref then
            -- Preserve main-pass history cleanly on reference-frame passes without mutating main state
            local src = _G._AU2_TRAIL_HIST[base_key]
            local ref_pts = { { cx, cy, cz } }
            if raw_type(src) == "table" and raw_type(src.pts) == "table" and raw_type(src.frames) == "table" then
                for i = 1, #src.pts do
                    if src.frames[i] ~= nil and src.frames[i] < frame and #ref_pts < n_len then
                        local p = src.pts[i]
                        ref_pts[#ref_pts + 1] = { p[1], p[2], p[3] }
                    end
                end
            end
            st = { last_frame = frame, pts = ref_pts, frames = { frame }, seq = _G._AU2_TRAIL_SEQ }
            _G._AU2_TRAIL_HIST[key] = st
        elseif not st or frame == 0 or (frame - st.last_frame) > 120 then
            local n_live, old_k, old_s = 0, nil, math_huge
            for hk, hv in pairs(_G._AU2_TRAIL_HIST) do
                if hk ~= key then
                    n_live = n_live + 1
                    local hs = (raw_type(hv) == "table" and hv.seq) or 0
                    if hs < old_s then old_s = hs; old_k = hk end
                end
            end
            if n_live >= 32 and old_k then _G._AU2_TRAIL_HIST[old_k] = nil end
            st = { last_frame = frame, pts = { { cx, cy, cz } }, frames = { frame }, seq = _G._AU2_TRAIL_SEQ }
            _G._AU2_TRAIL_HIST[key] = st
        elseif frame < st.last_frame then
            -- Graceful backward seek: trim only samples strictly newer than `frame` when inside recorded window
            local f_arr = raw_type(st.frames) == "table" and st.frames or {}
            local oldest = f_arr[#f_arr]
            if oldest ~= nil and frame >= oldest then
                while #f_arr > 0 and f_arr[1] > frame do
                    tbl_remove(st.pts, 1)
                    tbl_remove(f_arr, 1)
                end
                if #f_arr > 0 and f_arr[1] == frame then
                    st.pts[1] = { cx, cy, cz }
                else
                    tbl_insert(st.pts, 1, { cx, cy, cz })
                    tbl_insert(f_arr, 1, frame)
                    while #st.pts > n_len do tbl_remove(st.pts); tbl_remove(f_arr) end
                end
                st.frames = f_arr
                st.last_frame = frame
                st.seq = _G._AU2_TRAIL_SEQ
            else
                st = { last_frame = frame, pts = { { cx, cy, cz } }, frames = { frame }, seq = _G._AU2_TRAIL_SEQ }
                _G._AU2_TRAIL_HIST[key] = st
            end
        elseif frame > st.last_frame then
            st.frames = raw_type(st.frames) == "table" and st.frames or {}
            tbl_insert(st.pts, 1, { cx, cy, cz })
            tbl_insert(st.frames, 1, frame)
            while #st.pts > n_len do tbl_remove(st.pts); tbl_remove(st.frames) end
            st.last_frame = frame
            st.seq = _G._AU2_TRAIL_SEQ
        else
            st.pts[1] = { cx, cy, cz }
            if raw_type(st.frames) == "table" then st.frames[1] = frame end
            st.seq = _G._AU2_TRAIL_SEQ
        end
        local ox_b = (mode == 0) and cx or 0.0
        local oy_b = (mode == 0) and cy or 0.0
        local oz_b = (mode == 0) and cz or 0.0
        for i = 1, #st.pts do
            pts_list[i] = { st.pts[i][1] - ox_b, st.pts[i][2] - oy_b, st.pts[i][3] - oz_b }
        end
        if #pts_list < 2 then
            local ph = t_now * spd
            for i = 1, 8 do
                local d = (i - 1) * 14.0
                pts_list[i] = { -d * math_cos(ph), -d * math_sin(ph) * 0.4, 0.0 }
            end
        end
    end

    obj.load("figure", "四角形", 0xffffff, 4)
    local np = #pts_list
    if np < 2 then return end
    if jamp > 1e-4 then
        for i = 2, np do
            local u = (i - 1) / (np - 1)
            pts_list[i][1] = pts_list[i][1] + math_sin(u * 12.0 + t_now * 6.0) * jamp * u
            pts_list[i][2] = pts_list[i][2] + math_cos(u * 11.0 - t_now * 5.3) * jamp * u
        end
    end

    local verts, vn, halo_verts, hvn = {}, 0, {}, 0
    local function push_q(x0,y0,z0,r0,g0,b0,a0, x1,y1,z1,r1,g1,b1,a1, x2,y2,z2,r2,g2,b2,a2, x3,y3,z3,r3,g3,b3,a3, dst, is_h)
        if is_h then
            halo_verts[hvn+1] = { x0,y0,z0, r0*a0,g0*a0,b0*a0, a0 }
            halo_verts[hvn+2] = { x1,y1,z1, r1*a1,g1*a1,b1*a1, a1 }
            halo_verts[hvn+3] = { x2,y2,z2, r2*a2,g2*a2,b2*a2, a2 }
            halo_verts[hvn+4] = { x3,y3,z3, r3*a3,g3*a3,b3*a3, a3 }
            hvn = hvn + 4
        else
            verts[vn+1] = { x0,y0,z0, r0*a0,g0*a0,b0*a0, a0 }
            verts[vn+2] = { x1,y1,z1, r1*a1,g1*a1,b1*a1, a1 }
            verts[vn+3] = { x2,y2,z2, r2*a2,g2*a2,b2*a2, a2 }
            verts[vn+4] = { x3,y3,z3, r3*a3,g3*a3,b3*a3, a3 }
            vn = vn + 4
        end
    end

    local nx_arr, ny_arr = {}, {}
    for i = 1, np do
        local p0 = pts_list[math_max(1, i - 1)]
        local p1 = pts_list[math_min(np, i + 1)]
        local dx, dy = p1[1] - p0[1], p1[2] - p0[2]
        local dl = math_sqrt(dx*dx + dy*dy)
        if dl > 1e-4 then nx_arr[i], ny_arr[i] = -dy / dl, dx / dl else nx_arr[i], ny_arr[i] = 0.0, 1.0 end
    end

    for i = 1, np - 1 do
        local u0, u1 = (i - 1) / (np - 1), i / (np - 1)
        local w0 = hw0 + (hw1 - hw0) * (u0 ^ t_pow)
        local w1 = hw0 + (hw1 - hw0) * (u1 ^ t_pow)
        local a0, a1 = (1.0 - u0 * 0.88), (1.0 - u1 * 0.88)
        local r0, g0, b0 = sample_gradient(B, stops, u0)
        local r1, g1, b1 = sample_gradient(B, stops, u1)
        local p0, p1 = pts_list[i], pts_list[i + 1]
        push_q(p0[1]+nx_arr[i]*w0, p0[2]+ny_arr[i]*w0, p0[3], r0,g0,b0,a0,
               p1[1]+nx_arr[i+1]*w1, p1[2]+ny_arr[i+1]*w1, p1[3], r1,g1,b1,a1,
               p1[1]-nx_arr[i+1]*w1, p1[2]-ny_arr[i+1]*w1, p1[3], r1,g1,b1,a1,
               p0[1]-nx_arr[i]*w0, p0[2]-ny_arr[i]*w0, p0[3], r0,g0,b0,a0, verts, false)
        if h_amt > 0.01 then
            local gw0, gw1 = w0 * h_sc, w1 * h_sc
            local ga0, ga1 = math_min(0.85, 0.35 * h_amt * a0), math_min(0.85, 0.35 * h_amt * a1)
            push_q(p0[1]+nx_arr[i]*gw0, p0[2]+ny_arr[i]*gw0, p0[3], r0,g0,b0,ga0,
                   p1[1]+nx_arr[i+1]*gw1, p1[2]+ny_arr[i+1]*gw1, p1[3], r1,g1,b1,ga1,
                   p1[1]-nx_arr[i+1]*gw1, p1[2]-ny_arr[i+1]*gw1, p1[3], r1,g1,b1,ga1,
                   p0[1]-nx_arr[i]*gw0, p0[2]-ny_arr[i]*gw0, p0[3], r0,g0,b0,ga0, halo_verts, true)
        end
    end

    if P.head_dot ~= 0 then
        local hp = pts_list[1]
        local hr, hg, hb = sample_gradient(B, stops, 0.0)
        local dr = math_max(2.0, hw0 * 1.15)
        for k = 0, 11 do
            local a0, a1 = (k / 12) * TWO_PI, ((k + 1) / 12) * TWO_PI
            push_q(hp[1],hp[2],hp[3],hr,hg,hb,1.0, hp[1]+math_cos(a0)*dr,hp[2]+math_sin(a0)*dr,hp[3],hr,hg,hb,0.95,
                   hp[1]+math_cos(a1)*dr,hp[2]+math_sin(a1)*dr,hp[3],hr,hg,hb,0.95, hp[1],hp[2],hp[3],hr,hg,hb,1.0, verts, false)
        end
    end

    if vn < 4 and hvn < 4 then obj.alpha = 0.0; return end
    if vn >= 4 then obj.drawpoly(verts, 4, 1.0) end
    if hvn >= 4 then obj.setoption("blend", "add"); obj.drawpoly(halo_verts, 4, 1.0); obj.setoption("blend", "none") end
end

-- ============================================================================
-- 3. @Trackingライン / @パスと曲線 (family_mode == 2)
-- ============================================================================

local function reorder_media(list, order)
    if raw_type(order) ~= "table" then return list end
    local ordered = {}
    for j = 1, #order do
        local id = order[j]
        if raw_type(id) == "number" and list[id] then ordered[#ordered + 1] = list[id] end
    end
    for j = #ordered + 1, #list do ordered[j] = list[j] end
    return ordered
end
M.reorder_media = reorder_media

local function eval_cr(p0, p1, p2, p3, t)
    local t2 = t * t
    local t3 = t2 * t
    local x = 0.5 * ((2 * p1[1]) + (-p0[1] + p2[1]) * t + (2 * p0[1] - 5 * p1[1] + 4 * p2[1] - p3[1]) * t2 + (-p0[1] + 3 * p1[1] - 3 * p2[1] + p3[1]) * t3)
    local y = 0.5 * ((2 * p1[2]) + (-p0[2] + p2[2]) * t + (2 * p0[2] - 5 * p1[2] + 4 * p2[2] - p3[2]) * t2 + (-p0[2] + 3 * p1[2] - 3 * p2[2] + p3[2]) * t3)
    local z = 0.5 * ((2 * p1[3]) + (-p0[3] + p2[3]) * t + (2 * p0[3] - 5 * p1[3] + 4 * p2[3] - p3[3]) * t2 + (-p0[3] + 3 * p1[3] - 3 * p2[3] + p3[3]) * t3)
    return x, y, z
end

local function tracking_step_frame(i, tx, ty, tz, nx, ny, nz)
    if i == 1 then
        local ux, uy, uz = 0.0, 0.0, 1.0
        if math_abs(tz) > 0.92 then ux, uy, uz = 0.0, 1.0, 0.0 end
        nx, ny, nz = norm3(vec3_cross(tx, ty, tz, ux, uy, uz))
    else
        local dotn = nx * tx + ny * ty + nz * tz
        nx, ny, nz = norm3(nx - tx * dotn, ny - ty * dotn, nz - tz * dotn)
    end
    local bx, by, bz = norm3(vec3_cross(tx, ty, tz, nx, ny, nz))
    return nx, ny, nz, bx, by, bz
end

local function paint_tracking_media(obj, _abok, B, P, n_output, visible_point, is_dash_on, signed_random)
    local files = {}
    local path = raw_type(P.tl_dir) == "string" and P.tl_dir or ""
    if path ~= "" and _abok and B.core and B.media_files then
        local entries = B.media_files(obj, B.core(), path, "")
        local limit = safe_int(P.tl_count, 1, 1000, 10)
        local videos = 0
        for _, file in ipairs(entries) do
            local ext = raw_type(file) == "string" and file:lower():match("%.([%w]+)$")
            if ext then
                local is_video = ({ avi=1, mp4=1, mov=1, mkv=1, wmv=1, m4v=1, webm=1 })[ext]
                if is_video then
                    videos = videos + 1
                    files[#files + 1] = { file, videos }
                elseif ({ png=1, jpg=1, jpeg=1, bmp=1, tif=1, tiff=1, gif=1, webp=1 })[ext] then
                    files[#files + 1] = { file }
                end
                if #files >= limit then break end
            end
        end
    end
    files = reorder_media(files, P.tl_order)
    local width = safe_range(P.tl_width, 1, 1000, 100)
    local height = safe_range(P.tl_height, 0, 1000, 40) * 0.5
    local shift = safe_range(P.tl_shift, -90000, 90000, 0)
    local tie = raw_type(P.tl_tie) == "string" and P.tl_tie ~= "" and { P.tl_tie } or nil
    local function profile(keys, t, default, extend)
        if raw_type(keys) ~= "table" or #keys == 0 then return default end
        local n = #keys
        local q = 1 + math_max(0, math_min(1, t)) * (n - 1)
        local i = math_floor(q)
        local a = safe_range(keys[i], -90000, 90000, default)
        if i >= n then return a end
        local b = safe_range(keys[i + 1], -90000, 90000, default)
        local lo = safe_range(keys[i - 1], -90000, 90000, extend and 2 * a - b or a)
        local hi = safe_range(keys[i + 2], -90000, 90000, extend and 2 * b - a or b)
        local f = q - i
        return a + 0.5 * f * (b - lo + f * (2 * lo - 5 * a + 4 * b - hi + f * (3 * (a - b) - lo + hi)))
    end
    local function layer(is_tie)
        local current, verts, dist = nil, {}, shift
        local repeat_mode = safe_int(P.tl_repeat, 0, 3, 0)
        local visible = 0
        for i = 2, n_output do
            local a, b = visible_point(i - 1), visible_point(i)
            visible = visible + math_sqrt((a.x - b.x)^2 + (a.y - b.y)^2 + (a.z - b.z)^2)
        end
        local left, right = 0, 0
        if repeat_mode > 0 then
            left = math_min(width - 1, visible, safe_range(P.tl_left, 0, 2000, 0))
            right = math_min(width - left - 1, visible - left, safe_range(P.tl_right, 0, 2000, 0))
        end
        local period = width - left - right
        if repeat_mode == 2 then dist = dist - (visible - left - right) end
        local cell = math_floor(dist / period)
        local phase = dist / period - cell
        local function length_at(index)
            if repeat_mode ~= 3 then return period end
            local scale = 1 + signed_random(index, 6) * safe_range(P.tl_rnd_width, 0, 100, 50) * 0.02
            return math_max(1, period * scale)
        end
        local size = length_at(cell)
        local walked = 0
        local function flush()
            if #verts > 0 then obj.drawpoly(verts, 4, 1); verts = {} end
        end
        local function begin(file)
            if file.missing then return false end
            if current == file then return true end
            flush()
            current = file
            local ok, result
            if file[2] then
                local offset = raw_type(P.tl_ofs) == "table" and P.tl_ofs[file[2]] or 0
                local t = math_max(0, (obj.time or 0) + safe_range(offset, -1e5, 1e5, 0))
                ok, result = pcall(obj.load, "movie", file[1], t)
            else
                ok, result = pcall(obj.load, "image", file[1])
            end
            if not ok or result == false or not obj.w or not obj.h or obj.w <= 0 or obj.h <= 0 then
                file.missing = true
                return false
            end
            return true
        end
        for i = 2, n_output do
            local a, b = visible_point(i - 1), visible_point(i)
            local dx, dy, dz = b.x - a.x, b.y - a.y, b.z - a.z
            local len = math_sqrt(dx*dx + dy*dy + dz*dz)
            local function edge(t, u, sign)
                local nx = -(a.ty + (b.ty - a.ty) * t)
                local ny = a.tx + (b.tx - a.tx) * t
                local sf = a.sf + (b.sf - a.sf) * t
                local level = sign * height * (is_tie and 1.15 or 1) * profile(P.tl_widths, sf, 100, false) * 0.01
                local depth = profile(P.tl_depths, sf, 0, true)
                local scale = level / math_max(1e-6, math_sqrt(nx*nx + ny*ny))
                return { a.x + t*dx + nx*scale, a.y + t*dy + ny*scale, a.z + t*dz + depth, u, sign > 0 and 1 or 0 }
            end

            local step = 0
            while step < len - 1e-9 do
                local u, delta, slope
                if walked < left - 1e-6 then
                    u, delta, slope = walked / width, math_min(len - step, left - walked), 1 / width
                elseif walked >= visible - right - 1e-6 then
                    u, delta, slope = 1 - (visible - walked) / width, len - step, 1 / width
                else
                    u = (left + phase * period) / width
                    delta = math_min(len - step, visible - right - walked, (1 - phase) * size)
                    slope = period / (size * width)
                end
                if delta <= 0 then break end
                if is_dash_on(a.sf) then
                    local index = is_tie and 1 or (cell % #files) + 1
                    if not is_tie and P.tl_reverse == 1 then index = #files + 1 - index end
                    if begin(is_tie and tie or files[index]) then
                        local v = math_min(1, u + delta * slope)
                        verts[#verts + 1] = edge(step / len, u, -1)
                        verts[#verts + 1] = edge((step + delta) / len, v, -1)
                        verts[#verts + 1] = edge((step + delta) / len, v, 1)
                        verts[#verts + 1] = edge(step / len, u, 1)
                        if #verts >= 4096 then flush() end
                    end
                end
                if walked >= left - 1e-6 and walked < visible - right - 1e-6 then
                    phase = phase + delta / size
                    if phase >= 1 - 1e-9 then
                        phase, cell = 0, cell + 1
                        size = length_at(cell)
                    end
                end
                step, walked = step + delta, walked + delta
            end
        end
        flush()
    end
    if tie then layer(true) end
    if #files > 0 then layer(false) end
    return tie or #files > 0 or path ~= ""
end

function M.run_tracking(obj, P, env_global, anchor_fn, sync_fn)
    local _abok, B = get_aul2box(obj)
    obj = _abok and B.bind and B.bind(obj) or obj
    local ease_mode = P.ease_mode == 4 and 1 or P.ease_mode
    local ease_id = P.ease_mode == 4 and P.ease_pick or P.ease_id
    local motion_time = obj.time
    local tl_prog = P.tl_prog
    if ease_mode and ease_mode ~= 0 and _abok then
        if P.timing_scope ~= 2 then
            motion_time = B.motion_time(obj, ease_mode, ease_id, P.ease_slot, P.ease_x1, P.ease_y1, P.ease_x2, P.ease_y2)
        end
        if P.timing_scope ~= 1 then
            tl_prog = B.motion_ease(obj, tl_prog * 0.01, ease_mode, ease_id, P.ease_slot, P.ease_x1, P.ease_y1, P.ease_x2, P.ease_y2) * 100
        end
    end

    local mode     = safe_int(P.tl_mode, 0, 8, 0)
    local closed   = mode == 5 or (P.tl_closed == 1 and (mode == 1 or mode >= 7))
    local draw_m   = safe_int(P.tl_draw, 0, 4, 0)
    local npts     = safe_int(P.tl_npts, 2, 64, 4)
    local is3d     = (P.tl_3d and P.tl_3d ~= 0)
    local prog     = safe_range(tl_prog, 0.0, 100.0, 100.0) * 0.01
    local win_len  = safe_range(P.tl_len, 1.0, 100.0, 100.0) * 0.01
    local steps    = safe_int(P.tl_steps, 8, 500, 96)
    local slot     = safe_int(P.tl_slot, 1, 16, 1)

    local w0       = safe_range(P.tl_w0, 0.5, 300.0, 16.0)
    local wm       = safe_range(P.tl_wm, 0.5, 300.0, 12.0)
    local w1       = safe_range(P.tl_w1, 0.5, 300.0, 4.0)
    local r1, g1, b1 = hex_rgb(P.tl_col1, 0x38bdf8)
    local r2, g2, b2 = hex_rgb(P.tl_col2, 0xf472b6)
    local afade    = safe_range(P.tl_afade, 0.0, 100.0, 25.0) * 0.01
    local guide_on = (P.tl_guide_on and P.tl_guide_on ~= 0)
    local gr_c, gg_c, gb_c = hex_rgb(P.tl_guide_col, 0x64748b)
    local guide_w  = safe_range(P.tl_guide_w, 0.5, 100.0, 4.0)
    local fig_name = (raw_type(P.tl_fig) == "string" and P.tl_fig ~= "") and P.tl_fig or "円"
    local billb    = (P.tl_billb and P.tl_billb ~= 0)

    local sp_turns = safe_range(P.tl_sp_turns, 0.5, 20.0, 3.0)
    local sp_amp   = safe_range(P.tl_sp_amp, 1.0, 600.0, 60.0)
    local dash_iv  = safe_range(P.tl_dash, 0.0, 100.0, 0.0)
    local dash_gap = safe_range(P.tl_dgap, 5.0, 95.0, 45.0) * 0.01

    local wob_amp  = safe_range(P.tl_wob, 0.0, 300.0, 0.0)
    local wob_frq  = safe_range(P.tl_wfreq, 0.2, 20.0, 3.0)
    local grav_v   = safe_range(P.tl_grav, -300.0, 300.0, 0.0)
    local copies   = safe_int(P.tl_copies, 1, 16, 1)
    local spread   = safe_range(P.tl_spread, 0.0, 300.0, 24.0)
    local twist_r  = safe_range(P.tl_twist, -720.0, 720.0, 90.0) * DEG2RAD
    local cur_t    = safe_range(motion_time, 0.0, 1e6, 0.0)

    -- Build fallback anchor table matching exact 2D/3D stride & npts
    local stride = is3d and 3 or 2
    local def_pts = {}
    local cur_tbl = (raw_type(P.tl_pts) == "table") and P.tl_pts or nil
    _G._AU2_TL_STRIDE = _G._AU2_TL_STRIDE or {}
    local tl_skey = tostring(obj.id or (tostring(obj.scene_id or 0) .. ":" .. tostring(obj.layer or 0) .. ":" .. tostring(obj.effect_id or 1)))
    local stored_stride = _G._AU2_TL_STRIDE[tl_skey]
    local prev_stride
    if cur_tbl then
        if #cur_tbl == npts * 3 then prev_stride = 3
        elseif #cur_tbl == npts * 2 then prev_stride = 2
        elseif stored_stride == 3 or stored_stride == 2 then prev_stride = stored_stride
        else prev_stride = (#cur_tbl % 3 == 0 and #cur_tbl % 2 ~= 0) and 3 or 2 end
    else
        prev_stride = stored_stride or stride
    end
    for i = 1, npts do
        local u = (npts > 1) and ((i - 1) / (npts - 1)) or 0.5
        local fx = -320.0 + u * 640.0
        local fy = math_sin(u * math_pi * 2.0) * 120.0
        local fz = is3d and (math_cos(u * math_pi * 2.0) * 100.0) or 0.0
        local px, py, pz = fx, fy, fz
        if cur_tbl then
            local s_use = (#cur_tbl == npts * stride) and stride or prev_stride
            local pi = (i - 1) * s_use
            if cur_tbl[pi + 1] ~= nil and cur_tbl[pi + 2] ~= nil then
                px = safe_range(cur_tbl[pi + 1], -8000.0, 8000.0, fx)
                py = safe_range(cur_tbl[pi + 2], -8000.0, 8000.0, fy)
                if is3d and s_use == 3 and cur_tbl[pi + 3] ~= nil then
                    pz = safe_range(cur_tbl[pi + 3], -8000.0, 8000.0, fz)
                end
            end
        end
        local oi = (i - 1) * stride
        def_pts[oi + 1] = px
        def_pts[oi + 2] = py
        if is3d then def_pts[oi + 3] = pz end
    end
    if prev_stride ~= stride and cur_tbl then
        for k = #cur_tbl, 1, -1 do cur_tbl[k] = nil end
        for k = 1, #def_pts do cur_tbl[k] = def_pts[k] end
    end
    do
        local cnt, k0 = 0, nil
        for k in pairs(_G._AU2_TL_STRIDE) do cnt = cnt + 1; if k ~= tl_skey and not k0 then k0 = k end end
        if cnt >= 64 and k0 then _G._AU2_TL_STRIDE[k0] = nil end
        _G._AU2_TL_STRIDE[tl_skey] = stride
    end

    local sa = anchor_fn or obj.setanchor
    if raw_type(obj.setanchor) == "function" then
        local opt_line = closed and "loop" or "line"
        if is3d then
            pcall(sa, "tl_pts", npts, opt_line, "xyz", "color", 0x38bdf8, def_pts)
        else
            pcall(sa, "tl_pts", npts, opt_line, "color", 0x38bdf8, def_pts)
        end
        if sync_fn then sync_fn() end
    end

    local src_pts = (raw_type(P.tl_pts) == "table" and #P.tl_pts >= npts * stride) and P.tl_pts or def_pts
    local cp = {}
    for i = 1, npts do
        local oi = (i - 1) * stride
        cp[i] = {
            safe_range(src_pts[oi + 1], -8000.0, 8000.0, def_pts[oi + 1]),
            safe_range(src_pts[oi + 2], -8000.0, 8000.0, def_pts[oi + 2]),
            is3d and safe_range(src_pts[oi + 3], -8000.0, 8000.0, def_pts[oi + 3] or 0.0) or 0.0,
        }
    end

    local extra = safe_int(P.tl_extra, 0, 16, 0)
    if extra > 0 then
        local init = {}
        for i = 1, extra do
            for k = 1, stride do
                local j = (i - 1) * stride + k
                init[j] = safe_range(raw_type(P.tl_append) == "table" and P.tl_append[j] or nil, -8000, 8000,
                    cp[npts][k] + (k == 1 and 30 * i or 0))
            end
        end
        if raw_type(obj.setanchor) == "function" then
            if is3d then sa("tl_append", extra, "line", "xyz", "color", 0xf6b330, init)
            else sa("tl_append", extra, "line", "color", 0xf6b330, init) end
            if sync_fn then sync_fn() end
        end
        for i = 1, extra do
            local j = (i - 1) * stride
            cp[npts + i] = { init[j + 1], init[j + 2], is3d and init[j + 3] or 0 }
        end
        npts = npts + extra
    end
    if raw_type(P.tl_more) == "table" then
        local a = P.tl_more
        for k = 1, #a - stride + 1, stride do
            npts = npts + 1
            cp[npts] = {
                safe_range(a[k], -8000, 8000, 0),
                safe_range(a[k + 1], -8000, 8000, 0),
                is3d and safe_range(a[k + 2], -8000, 8000, 0) or 0,
            }
        end
    end

    local function eval_bezier(u)
        if u < 0.0 then u = 0.0 elseif u > 1.0 then u = 1.0 end
        if npts <= 1 then return cp[1][1], cp[1][2], cp[1][3] end
        if npts <= 4 and not closed then
            local tmp = {}
            for i = 1, npts do tmp[i] = { cp[i][1], cp[i][2], cp[i][3] } end
            for r = 1, npts - 1 do
                for i = 1, npts - r do
                    tmp[i][1] = tmp[i][1] + (tmp[i + 1][1] - tmp[i][1]) * u
                    tmp[i][2] = tmp[i][2] + (tmp[i + 1][2] - tmp[i][2]) * u
                    tmp[i][3] = tmp[i][3] + (tmp[i + 1][3] - tmp[i][3]) * u
                end
            end
            return tmp[1][1], tmp[1][2], tmp[1][3]
        end
        -- Piecewise cubic Bezier segments interpolating through all control points with C1 tangents
        local segs = closed and npts or (npts - 1)
        local function getp(k)
            if closed then return cp[((k - 1) % npts) + 1] end
            if k < 1 then return cp[1] end
            if k > npts then return cp[npts] end
            return cp[k]
        end
        local s = u * segs
        local i = math_max(0, math_min(segs - 1, math_floor(s)))
        local f = math_max(0.0, math_min(1.0, s - i))
        local p0, p1, p2, p3 = getp(i), getp(i + 1), getp(i + 2), getp(i + 3)
        local h1x, h1y, h1z = p1[1] + (p2[1] - p0[1]) / 6.0, p1[2] + (p2[2] - p0[2]) / 6.0, p1[3] + (p2[3] - p0[3]) / 6.0
        local h2x, h2y, h2z = p2[1] - (p3[1] - p1[1]) / 6.0, p2[2] - (p3[2] - p1[2]) / 6.0, p2[3] - (p3[3] - p1[3]) / 6.0
        local om = 1.0 - f
        local om2, f2 = om * om, f * f
        local b0, b1, b2, b3 = om2 * om, 3.0 * om2 * f, 3.0 * om * f2, f2 * f
        return b0 * p1[1] + b1 * h1x + b2 * h2x + b3 * p2[1],
               b0 * p1[2] + b1 * h1y + b2 * h2y + b3 * p2[2],
               b0 * p1[3] + b1 * h1z + b2 * h2z + b3 * p2[3]
    end

    if mode >= 7 and not closed then
        local function reflected(a, b) return { 2*a[1] - b[1], 2*a[2] - b[2], 2*a[3] - b[3] } end
        cp[0], cp[npts + 1] = reflected(cp[1], cp[2]), reflected(cp[npts], cp[npts - 1])
    end

    local function eval_base(u)
        if u < 0.0 then u = 0.0 elseif u > 1.0 then u = 1.0 end
        if mode == 2 then return eval_bezier(u) end
        local segs = closed and npts or (npts - 1)
        if segs < 1 then return cp[1][1], cp[1][2], cp[1][3] end
        local s = u * segs
        local si = math_floor(s)
        if si >= segs then si = segs - 1 end
        local lt = s - si
        local i1 = si + 1
        local i2 = closed and ((si + 1) % npts + 1) or math_min(npts, i1 + 1)
        if mode >= 7 then
            local center = lt <= 0.5 and i1 or i2
            local a = cp[closed and (center - 2) % npts + 1 or center - 1]
            local b = cp[center]
            local c = cp[closed and center % npts + 1 or center + 1]
            local lu = lt <= 0.5 and lt + 0.5 or lt - 0.5
            local wa, wc
            if mode == 7 then
                wa, wc = 0.5 * (1 - lu)^2, 0.5 * lu * lu
            else
                local q = math_tan(math_pi * 0.25 * lu)
                wa, wc = 0.5 * (1 - q)^2 / (1 + q*q), q*q / (1 + q*q)
            end
            local wb = 1 - wa - wc
            return a[1]*wa + b[1]*wb + c[1]*wc, a[2]*wa + b[2]*wb + c[2]*wc, a[3]*wa + b[3]*wb + c[3]*wc
        elseif mode == 1 then
            local a, b = cp[i1], cp[i2]
            return a[1] + (b[1] - a[1]) * lt, a[2] + (b[2] - a[2]) * lt, a[3] + (b[3] - a[3]) * lt
        elseif mode == 6 then
            local a, b = cp[i1], cp[i2]
            local dx, dy = math_abs(b[1] - a[1]), math_abs(b[2] - a[2])
            local dz = is3d and math_abs(b[3] - a[3]) or 0.0
            local tot = dx + dy + dz
            if tot < 1e-6 then return a[1], a[2], a[3] end
            local d = lt * tot
            if d <= dx then
                local fx = (dx > 1e-6) and (d / dx) or 1.0
                return a[1] + (b[1] - a[1]) * fx, a[2], a[3]
            elseif d <= dx + dy then
                local fy = (dy > 1e-6) and ((d - dx) / dy) or 1.0
                return b[1], a[2] + (b[2] - a[2]) * fy, a[3]
            else
                local fz = (dz > 1e-6) and ((d - dx - dy) / dz) or 1.0
                return b[1], b[2], a[3] + (b[3] - a[3]) * fz
            end
        end
        local i0 = closed and ((si - 1 + npts) % npts + 1) or math_max(1, i1 - 1)
        local i3 = closed and ((si + 2) % npts + 1) or math_min(npts, i2 + 1)
        return eval_cr(cp[i0], cp[i1], cp[i2], cp[i3], lt)
    end

    local precision = math_ceil(safe_range(P.tl_precision, 0, 500, 0))
    if precision > 0 then
        local fps = math_max(0.001, obj.framerate or 30)
        local hz = math_max(1, math_floor(fps * precision * 0.01))
        steps = math_max(1, math_floor((obj.totalframe or 1) * hz / fps))
    end
    local dense_n = math_max(steps * 2, 160)
    if precision > 0 then
        dense_n = math_min(65536, steps)
    elseif mode == 1 or mode >= 7 then
        dense_n = (closed and npts or npts - 1) * (mode == 1 and 1 or steps)
    end
    local raw_pts = {}
    local cum_len = { 0.0 }
    for i = 0, dense_n do
        local u = i / dense_n
        local x, y, z = eval_base(u)
        raw_pts[i + 1] = { x, y, z, u }
        if i > 0 then
            local p = raw_pts[i]
            local dx, dy, dz = x - p[1], y - p[2], z - p[3]
            cum_len[i + 1] = cum_len[i] + math_sqrt(dx*dx + dy*dy + dz*dz)
        end
    end
    local total_len = cum_len[dense_n + 1]
    if total_len < 1e-4 then total_len = 1.0 end

    if mode == 3 or mode == 4 then
        local mod_pts = {}
        local mod_len = { 0.0 }
        for i = 1, dense_n + 1 do
            local p = raw_pts[i]
            local p_prev = raw_pts[math_max(1, i - 1)]
            local p_next = raw_pts[math_min(dense_n + 1, i + 1)]
            local tx, ty, tz = norm3(p_next[1] - p_prev[1], p_next[2] - p_prev[2], p_next[3] - p_prev[3])
            local ux, uy, uz = 0.0, 0.0, 1.0
            if math_abs(tz) > 0.92 then ux, uy, uz = 0.0, 1.0, 0.0 end
            local nx, ny, nz = norm3(vec3_cross(tx, ty, tz, ux, uy, uz))
            local bx, by, bz = norm3(vec3_cross(tx, ty, tz, nx, ny, nz))
            local s_norm = cum_len[i] / total_len
            local env = math_sin(s_norm * math_pi)
            local ox, oy, oz = p[1], p[2], p[3]
            if mode == 3 then
                local ang = s_norm * sp_turns * TWO_PI
                local r_cur = sp_amp * (0.25 + 0.75 * env)
                if is3d then
                    ox = ox + (nx * math_cos(ang) + bx * math_sin(ang)) * r_cur
                    oy = oy + (ny * math_cos(ang) + by * math_sin(ang)) * r_cur
                    oz = oz + (nz * math_cos(ang) + bz * math_sin(ang)) * r_cur
                else
                    ox = ox + nx * math_cos(ang) * r_cur + tx * math_sin(ang) * r_cur * 0.35
                    oy = oy + ny * math_cos(ang) * r_cur + ty * math_sin(ang) * r_cur * 0.35
                end
            else
                local ph = (s_norm * sp_turns * 2.0) % 2.0
                local tri = (ph < 1.0) and (2.0 * ph - 1.0) or (3.0 - 2.0 * ph)
                local amp_cur = sp_amp * (0.2 + 0.8 * env) * tri
                ox = ox + nx * amp_cur
                oy = oy + ny * amp_cur
                oz = oz + nz * amp_cur
            end
            mod_pts[i] = { ox, oy, oz, s_norm }
            if i > 1 then
                local pp = mod_pts[i - 1]
                local dx, dy, dz = ox - pp[1], oy - pp[2], oz - pp[3]
                mod_len[i] = mod_len[i - 1] + math_sqrt(dx*dx + dy*dy + dz*dz)
            end
        end
        raw_pts = mod_pts
        cum_len = mod_len
        total_len = math_max(cum_len[dense_n + 1], 1.0)
    end

    local function sample_arc(s_frac)
        if s_frac <= 0.0 then return raw_pts[1][1], raw_pts[1][2], raw_pts[1][3] end
        if s_frac >= 1.0 then return raw_pts[dense_n + 1][1], raw_pts[dense_n + 1][2], raw_pts[dense_n + 1][3] end
        local target = s_frac * total_len
        local lo, hi = 1, dense_n + 1
        while lo + 1 < hi do
            local mid = math_floor((lo + hi) * 0.5)
            if cum_len[mid] <= target then lo = mid else hi = mid end
        end
        local l0, l1 = cum_len[lo], cum_len[hi]
        local a = (l1 > l0 + 1e-6) and ((target - l0) / (l1 - l0)) or 0.0
        local p0, p1 = raw_pts[lo], raw_pts[hi]
        return p0[1] + (p1[1] - p0[1]) * a, p0[2] + (p1[2] - p0[2]) * a, p0[3] + (p1[3] - p0[3]) * a
    end

    local s_end = prog
    local s_start = math_max(0.0, s_end - win_len)
    local span = s_end - s_start
    local vis_pts, n_vis = {}, 0
    if span > 1e-5 then
        if precision > 0 then
            local first, last = math_floor(s_start * steps), math_floor(s_end * steps)
            s_start, span, n_vis = first / steps, (last - first) / steps, math_max(1, last - first)
        else
            n_vis = math_max(2, math_floor(steps * math_max(0.15, span) + 0.5))
        end
    end
    local function sample_visible(i, n)
        local frac = i / n
        local sf = s_start + frac * span
        local x, y, z = sample_arc(sf)
        local tail_f = 1.0 - frac
        if wob_amp > 1e-3 then
            local w1s = math_sin(sf * wob_frq * 12.0 - cur_t * 6.0)
            local w2s = math_cos(sf * wob_frq * 19.0 + cur_t * 4.7)
            x = x + w1s * wob_amp * tail_f * 0.65
            y = y + w2s * wob_amp * tail_f
            if is3d then z = z + math_sin(sf * wob_frq * 15.0 + cur_t * 5.2) * wob_amp * tail_f * 0.65 end
        end
        if math_abs(grav_v) > 1e-3 then
            y = y + grav_v * tail_f * tail_f
        end
        return { x = x, y = y, z = z, t = frac, sf = sf }
    end
    if n_vis > 0 then
        local n = math_min(65536, n_vis)
        for i = 0, n do vis_pts[i + 1] = sample_visible(i, n) end
    end
    for i = 1, #vis_pts do
        local p0 = vis_pts[math_max(1, i - 1)]
        local p1 = vis_pts[math_min(#vis_pts, i + 1)]
        vis_pts[i].tx, vis_pts[i].ty, vis_pts[i].tz = norm3(p1.x - p0.x, p1.y - p0.y, p1.z - p0.z)
    end

    _G._AUL2_BUS = _G._AUL2_BUS or {}
    _G._AUL2_BUS.trackline = _G._AUL2_BUS.trackline or {}
    local center_x, center_y = sample_arc(prog)
    if P.tl_legacy_center == 1 and not is3d then
        local right_angle = mode == 6 and npts > 2
        local count = right_angle and npts * 2 or npts
        local s = (prog % 1) * (closed and count or count - 1)
        local k = math_floor(s)
        local u = s - k
        local a, b, c, d
        if right_angle then
            local j = math_floor(k / 2)
            local p, q = cp[(j + 1) % npts + 1], cp[(j + 2) % npts + 1]
            local turn = { q[1], p[2] }
            if k % 2 == 0 then b, c = p, turn else b, c = turn, q end
            a, d = b, c
        else
            b, c = cp[k + 1], cp[(k + 1) % npts + 1]
            if mode == 1 or npts == 2 then
                a, d = b, c
            else
                a = not closed and k == 0 and b or cp[(k - 1) % npts + 1]
                d = not closed and k == npts - 2 and c or cp[(k + 2) % npts + 1]
            end
        end
        local x, y
        if raw_type(obj.interpolation) == "function" then
            x, y = obj.interpolation(u, a[1], a[2], b[1], b[2], c[1], c[2], d[1], d[2])
            if raw_type(y) ~= "number" then x = nil end
        end
        local zoom = safe_range(obj.zoom, -10000, 10000, 1)
        center_x = safe_range(x, -1e7, 1e7, b[1] + u * (c[1] - b[1])) * zoom
        center_y = safe_range(y, -1e7, 1e7, b[2] + u * (c[2] - b[2])) * zoom
    end
    _G._AUL2_BUS.trackline[slot] = {
        pts = vis_pts,
        count = n_vis > 0 and n_vis + 1 or 0,
        at = n_vis + 1 > #vis_pts and n_vis > 0 and function(i)
            if i < 1 or i > n_vis + 1 then return nil end
            local a = sample_visible(math_max(0, i - 2), n_vis)
            local p = sample_visible(i - 1, n_vis)
            local b = sample_visible(math_min(i, n_vis), n_vis)
            p.tx, p.ty, p.tz = norm3(b.x - a.x, b.y - a.y, b.z - a.z)
            return p
        end or nil,
        x = center_x,
        y = center_y,
        scene = obj.scene_id,
        timeline = (obj.frame_s or 0) + (obj.frame or 0),
        ox = safe_range(obj.x, -1e6, 1e6, 0.0) + safe_range(obj.ox, -1e6, 1e6, 0.0),
        oy = safe_range(obj.y, -1e6, 1e6, 0.0) + safe_range(obj.oy, -1e6, 1e6, 0.0),
        oz = safe_range(obj.z, -1e6, 1e6, 0.0) + safe_range(obj.oz, -1e6, 1e6, 0.0),
        is3d = is3d,
        frame = safe_int(obj.frame, 0, 1e8, 0),
    }
    do
        local _pok, _PC = pcall(require, "aul2_path_cloner")
        if _pok and raw_type(_PC) == "table" and _PC.PathBus and #vis_pts >= 2 then
            _PC.PathBus.publish(obj, slot, vis_pts, { pre_sampled = true, closed = closed, is3d = is3d, skip_trackline = true, global = env_global })
        end
    end

    if env_global then
        local info = obj.getinfo
        local pass = tbl_concat({
            obj.scene_id or 0,
            obj.originframe or (obj.frame_s or 0) + (obj.frame or 0),
            info and info("rendering_id") or 0,
            info and info("reference_frame") == true and 1 or 0,
        }, ":") .. "|"
        local path = _G._AUL2_BUS.trackline[slot]
        local key = "Aul2Box_track_" .. slot
        path.pass = pass
        if n_vis == 0 or dense_n > 65536 then
            env_global[key] = ""
        else
            local st_n = mode == 1 and not closed and npts == 2 and total_len / dense_n > 1e-6 and dense_n or 1
            local buf = {
                pass,
                str_format("%d,%d,%d,%.17g,%.17g,%.17g,%.17g,%.17g,%.17g,%.17g,%.17g,%.17g,%.17g;",
                    n_vis, dense_n / st_n, is3d and 1 or 0, path.ox, path.oy, path.oz,
                    total_len, s_start, span, wob_amp, wob_frq, grav_v, cur_t),
            }
            for i = 1, dense_n + 1, st_n do
                local q = raw_pts[i]
                buf[#buf + 1] = str_format("%24.17g%24.17g%24.17g%24.17g", q[1], q[2], q[3], cum_len[i])
            end
            env_global[key] = tbl_concat(buf)
        end
    end

    if guide_on and #raw_pts >= 2 then
        local gverts, gvn = {}, 0
        local ghw, ga = guide_w * 0.5, 0.45
        local gpr, gpg, gpb = gr_c * ga, gg_c * ga, gb_c * ga
        local gnx, gny, gnz = 0.0, 1.0, 0.0
        local glx0, gly0, glz0, grx0, gry0, grz0
        local gn = precision > 0 and steps or dense_n
        local function guide_point(i)
            if gn == dense_n then return raw_pts[i] end
            return { sample_arc((i - 1) / gn) }
        end
        local p0, p, p1 = guide_point(1), guide_point(1), guide_point(2)
        for i = 1, gn + 1 do
            if i > 1 then p0, p, p1 = p, p1, guide_point(math_min(gn + 1, i + 1)) end
            local tx, ty, tz = norm3(p1[1] - p0[1], p1[2] - p0[2], p1[3] - p0[3])
            if is3d then
                gnx, gny, gnz = tracking_step_frame(i, tx, ty, tz, gnx, gny, gnz)
            else
                gnx, gny, gnz = -ty, tx, 0.0
            end
            local lx, ly, lz = p[1] - gnx * ghw, p[2] - gny * ghw, p[3] - gnz * ghw
            local rx, ry, rz = p[1] + gnx * ghw, p[2] + gny * ghw, p[3] + gnz * ghw
            if i > 1 then
                gverts[gvn+1] = { glx0, gly0, glz0, gpr, gpg, gpb, ga }
                gverts[gvn+2] = { grx0, gry0, grz0, gpr, gpg, gpb, ga }
                gverts[gvn+3] = { rx,   ry,   rz,   gpr, gpg, gpb, ga }
                gverts[gvn+4] = { lx,   ly,   lz,   gpr, gpg, gpb, ga }
                gvn = gvn + 4
                if gvn >= 4096 then obj.drawpoly(gverts, 4, 1); gverts, gvn = {}, 0 end
            end
            glx0, gly0, glz0, grx0, gry0, grz0 = lx, ly, lz, rx, ry, rz
        end
        if gvn >= 4 then obj.drawpoly(gverts, 4, 1.0) end
    end

    if #vis_pts < 2 and draw_m ~= 4 then
        if not guide_on then obj.alpha = 0.0 end
        return
    end

    local n_output = n_vis > 0 and n_vis + 1 or 0
    local visible_point
    if n_output == #vis_pts then
        visible_point = function(i) return vis_pts[i] end
    else
        local prev, cur, next_pt, index
        visible_point = function(i)
            if i == index then return cur end
            if index and i == index + 1 then
                prev, cur = cur, next_pt
            else
                prev = sample_visible(math_max(0, i - 2), n_vis)
                cur = sample_visible(i - 1, n_vis)
            end
            next_pt = sample_visible(math_min(n_vis, i), n_vis)
            cur.tx, cur.ty, cur.tz = norm3(next_pt.x - prev.x, next_pt.y - prev.y, next_pt.z - prev.z)
            index = i
            return cur
        end
    end

    local function eval_width(frac)
        if frac <= 0.5 then return w0 + (wm - w0) * (frac * 2.0) end
        return wm + (w1 - wm) * ((frac - 0.5) * 2.0)
    end

    local function is_dash_on(sf)
        if dash_iv <= 0.01 then return true end
        return ((sf * (100.0 / dash_iv)) % 1.0) >= dash_gap
    end

    local seed = safe_int(P.tl_seed, 0, 100000, 0)
    local function signed_random(i, channel)
        local k = channel * 1000 + seed
        if raw_type(obj.rand) == "function" then
            return safe_range(obj.rand(-50000, 50000, i, k), -50000, 50000, 0) * 0.00001
        end
        return ((math_sin(i * 127.1 + k * 311.7) * 43758.5453) % 1) - 0.5
    end

    if draw_m == 4 then
        local count = safe_int(P.tl_samples, 1, 5000, 10)
        if closed then count = math_max(1, count - 1) end
        local first = 1 + math_floor((count - 1) * s_start)
        local last = 1 + math_floor((count - 1) * s_end)
        local direction = P.tl_back == 1 and -1 or 1
        if direction == -1 then first, last = last, first end
        if P.tl_head == 1 then first = last end
        local loaded = false
        if raw_type(P.tl_source) == "string" and P.tl_source ~= "" then
            local ok, value = pcall(obj.load, "image", P.tl_source)
            loaded = ok and value ~= false and obj.w > 0 and obj.h > 0
        end
        if not loaded then obj.load("figure", fig_name, P.tl_col1 or 0x38bdf8, w0) end
        local function key_curve(keys, t, base)
            if raw_type(keys) ~= "table" or #keys < 1 then return base end
            local n = math_min(1024, #keys)
            local p = t * (n - 1) + 1
            local i = math_floor(p)
            local function at(j) return safe_range(keys[math_max(1, math_min(j, n))], -36000, 36000, base) end
            local a, b, c, d = at(i - 1), at(i), at(i + 1), at(i + 2)
            local u = p - i
            if raw_type(obj.interpolation) == "function" then
                local v = obj.interpolation(u, a, b, c, d)
                if raw_type(v) == "number" and v == v then return v end
            end
            return b + u * 0.5 * (c - a + u * (2*a - 5*b + 4*c - d + u * (3*(b - c) + d - a)))
        end
        local jitter = safe_range(P.tl_jitter, 0, 100, 0) * 0.01
        local function delta(i, channel, v, def)
            if jitter == 0 then return 0 end
            local amplitude = safe_range(v, 0, 10000, def)
            if raw_type(obj.rand) == "function" then
                local half = amplitude * 0.5
                return safe_range(obj.rand(-half, half, i, channel * 1000 + seed), math_floor(-half), math_ceil(half), 0) * jitter
            end
            return signed_random(i, channel) * amplitude * jitter
        end
        local span_n = closed and count or math_max(1, count - 1)
        for i = first, last, direction do
            local u = (i - 1) / span_n
            local x, y, z = sample_arc(u)
            local angle = key_curve(P.tl_r_curve, i / count, 0) + delta(i, 5, P.tl_drift_r, 180)
            if P.tl_align == 1 then
                local a, b = sample_arc(closed and ((i - 2) % span_n) / span_n or (i - 2) / span_n)
                local c, d = sample_arc(closed and (i % span_n) / span_n or i / span_n)
                angle = angle + math_atan2(d - b, c - a) * 180 / math_pi
            end
            local scale = key_curve(P.tl_s_curve, i / count, 100) * 0.01 * (1 + delta(i, 3, P.tl_drift_s, 80) * 0.01)
            local alpha = (1 - key_curve(P.tl_a_curve, i / count, 0) * 0.01) * (1 + delta(i, 4, P.tl_drift_a, 50) * 0.01)
            obj.draw(x + delta(i, 1, P.tl_drift_x, 100), y + delta(i, 2, P.tl_drift_y, 100), z, scale, math_max(0, math_min(1, alpha)), 0, 0, angle)
        end
        return
    end

    local function gradient(t)
        local half = safe_range(P.tl_grad_w, 0, 200, 200) * 0.005
        local center = safe_range(P.tl_grad_at, 1, 200, 100) * 0.005
        if half == 0 then return t >= center and 1 or 0 end
        return math_max(0, math_min(1, 0.5 + (t - center) / (2 * half)))
    end

    if draw_m == 3 then
        if paint_tracking_media(obj, _abok, B, P, n_output, visible_point, is_dash_on, signed_random) then return end
        draw_m = 1
    end

    if draw_m == 0 or draw_m == 2 then
        local verts, vn, flushed = {}, 0, false
        for ci = 1, copies do
            local c_ang0 = (copies > 1) and ((ci - 1) / copies * TWO_PI) or 0.0
            local c_rad  = (copies > 1) and spread or 0.0
            local nx, ny, nz = 0.0, 1.0, 0.0
            local bx, by, bz = 0.0, 0.0, 1.0
            local lx0, ly0, lz0, rx0, ry0, rz0, cr0, cg0, cb0, ca0
            local has_prev = false
            for i = 1, n_output do
                local p = visible_point(i)
                local tx, ty, tz = p.tx, p.ty, p.tz
                nx, ny, nz, bx, by, bz = tracking_step_frame(i, tx, ty, tz, nx, ny, nz)
                local ang_c = c_ang0 + p.t * twist_r
                local cc, cs = math_cos(ang_c), math_sin(ang_c)
                local px = p.x + (nx * cc + bx * cs) * c_rad
                local py = p.y + (ny * cc + by * cs) * c_rad
                local pz = p.z + (nz * cc + bz * cs) * c_rad

                local hw = eval_width(p.t) * 0.5
                local snx, sny, snz = nx, ny, nz
                if not is3d then snx, sny, snz = -ty, tx, 0.0 end
                local lx, ly, lz = px - snx * hw, py - sny * hw, pz - snz * hw
                local rx, ry, rz = px + snx * hw, py + sny * hw, pz + snz * hw

                local color_u = gradient(p.t)
                local cr = r2 + (r1 - r2) * color_u
                local cg = g2 + (g1 - g2) * color_u
                local cb = b2 + (b1 - b2) * color_u
                local ca = (1.0 - afade) + afade * p.t
                if ca < 0.0 then ca = 0.0 elseif ca > 1.0 then ca = 1.0 end

                local on_d = is_dash_on(p.sf)
                if has_prev and on_d then
                    local pr0, pg0, pb0 = cr0 * ca0, cg0 * ca0, cb0 * ca0
                    local pr1, pg1, pb1 = cr * ca, cg * ca, cb * ca
                    verts[vn+1] = { lx0, ly0, lz0, pr0, pg0, pb0, ca0 }
                    verts[vn+2] = { rx0, ry0, rz0, pr0, pg0, pb0, ca0 }
                    verts[vn+3] = { rx,  ry,  rz,  pr1, pg1, pb1, ca  }
                    verts[vn+4] = { lx,  ly,  lz,  pr1, pg1, pb1, ca  }
                    vn = vn + 4
                    if vn >= 4096 then
                        obj.drawpoly(verts, 4, 1)
                        verts, vn, flushed = {}, 0, true
                    end
                end
                lx0, ly0, lz0, rx0, ry0, rz0 = lx, ly, lz, rx, ry, rz
                cr0, cg0, cb0, ca0 = cr, cg, cb, ca
                has_prev = on_d
            end
        end
        if vn >= 4 then
            obj.drawpoly(verts, 4, 1.0)
        elseif draw_m == 0 and not flushed then
            obj.alpha = 0.0
        end
    end

    if draw_m == 1 or draw_m == 2 then
        local base_sz = math_max(4, math_min(256, math_floor(math_max(w0, math_max(wm, w1)) * 2.0 + 0.5)))
        local function pack_hex(rr, gg, bb)
            local ri = math_max(0, math_min(255, math_floor(rr * 255.0 + 0.5)))
            local gi = math_max(0, math_min(255, math_floor(gg * 255.0 + 0.5)))
            local bi = math_max(0, math_min(255, math_floor(bb * 255.0 + 0.5)))
            return ri * 65536 + gi * 256 + bi
        end
        local last_hex = -1
        local function ensure_fig(hex_c)
            if hex_c ~= last_hex and raw_type(obj.load) == "function" then
                obj.load("figure", fig_name, hex_c, base_sz)
                last_hex = hex_c
            end
        end
        if billb and raw_type(obj.setoption) == "function" then
            obj.setoption("billboard", 3)
        end
        local stride_s = (draw_m == 2) and math_max(1, math_floor(n_output / 16)) or 1
        local stamps_drawn = 0
        for ci = 1, copies do
            local c_ang0 = (copies > 1) and ((ci - 1) / copies * TWO_PI) or 0.0
            local c_rad  = (copies > 1) and spread or 0.0
            local nx, ny, nz = 0.0, 1.0, 0.0
            local bx, by, bz = 0.0, 0.0, 1.0
            for i = 1, n_output do
                local p = visible_point(i)
                nx, ny, nz, bx, by, bz = tracking_step_frame(i, p.tx, p.ty, p.tz, nx, ny, nz)
                if ((i - 1) % stride_s) == 0 and is_dash_on(p.sf) then
                    local ang_c = c_ang0 + p.t * twist_r
                    local cc, cs = math_cos(ang_c), math_sin(ang_c)
                    local px = p.x + (nx * cc + bx * cs) * c_rad
                    local py = p.y + (ny * cc + by * cs) * c_rad
                    local pz = p.z + (nz * cc + bz * cs) * c_rad
                    local qt = math_floor(gradient(p.t) * 31.0 + 0.5) / 31.0
                    local cr = r2 + (r1 - r2) * qt
                    local cg = g2 + (g1 - g2) * qt
                    local cb = b2 + (b1 - b2) * qt
                    ensure_fig(pack_hex(cr, cg, cb))
                    local wcur = eval_width(p.t) * ((draw_m == 2) and 1.35 or 1.0)
                    local sc = math_max(0.02, wcur / math_max(base_sz, 1.0))
                    local ca = math_max(0.0, math_min(1.0, (1.0 - afade) + afade * p.t))
                    local rz = (not billb) and (math_atan2(p.ty, p.tx) * (180.0 / math_pi)) or 0.0
                    obj.draw(px, py, pz, sc, ca, 0.0, 0.0, rz)
                    stamps_drawn = stamps_drawn + 1
                end
            end
        end
        if draw_m == 2 then
            local ph = visible_point(n_output)
            ensure_fig(pack_hex(r1, g1, b1))
            local sc_h = math_max(0.05, (math_max(w1, 4.0) * 1.8) / math_max(base_sz, 1.0))
            obj.draw(ph.x, ph.y, ph.z, sc_h, 1.0, 0.0, 0.0, 0.0)
            stamps_drawn = stamps_drawn + 1
        end
        if draw_m == 1 and stamps_drawn == 0 then
            obj.alpha = 0.0
        end
    end
end

return M

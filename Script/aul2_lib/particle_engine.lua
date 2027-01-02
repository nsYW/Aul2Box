-- Aul2Box Particle Shared Engine & Modifiers (particle_engine)
local M = {}

local raw_type   = _G.type
local tonumber   = tonumber
local tostring   = tostring
local pairs      = pairs
local pcall      = pcall
local math_abs   = math.abs
local math_atan2 = math.atan2
local math_ceil  = math.ceil
local math_cos   = math.cos
local math_floor = math.floor
local math_max   = math.max
local math_min   = math.min
local math_pi    = math.pi
local math_sin   = math.sin
local math_sqrt  = math.sqrt
local tbl_sort   = table.sort
local str_byte   = string.byte
local str_sub    = string.sub
local str_lower  = string.lower
local TWO_PI     = 2.0 * math_pi
local DEG2RAD    = math_pi / 180.0
local GOLDEN_ANG = 2.39996322972865332

local function safe_clamp(v, lo, hi, def)
    if raw_type(v) == "boolean" then v = v and 1 or 0 end
    if raw_type(v) ~= "number" or not (v >= -1e300 and v <= 1e300) then return def end
    if not (v >= lo) then return lo end
    if not (v <= hi) then return hi end
    return v
end

local function sat01(x)
    if not (x >= 0.0) then return 0.0 end
    if not (x <= 1.0) then return 1.0 end
    return x
end

local function smoothstep01(x)
    local t = sat01(x)
    return t * t * (3.0 - 2.0 * t)
end

local function hex_rgb01(col)
    local c = math_floor(safe_clamp(tonumber(col), 0, 16777215, 0))
    return (math_floor(c / 65536) % 256) / 255.0,
           (math_floor(c / 256) % 256) / 255.0,
           (c % 256) / 255.0
end

local function fast_curl3(x, y, z, sd, freq)
    local ax = x * freq + sd * 0.0173
    local ay = y * freq - sd * 0.0291
    local az = z * freq + sd * 0.0137
    local c1x, s1x = math_cos(ax * 1.13 + ay * 0.67), math_sin(ax * 1.13 + ay * 0.67)
    local c1y, s1y = math_cos(ay * 1.29 - az * 0.71), math_sin(ay * 1.29 - az * 0.71)
    local c1z, s1z = math_cos(az * 1.07 + ax * 0.83), math_sin(az * 1.07 + ax * 0.83)
    local vx = 1.29 * c1y * s1z - 0.71 * s1y * c1x + 0.55 * math_sin(ay * 2.31 - az * 1.87 + 1.1)
    local vy = 1.07 * c1z * s1x - 0.83 * s1z * c1y + 0.55 * math_cos(az * 2.17 + ax * 1.93 - 0.7)
    local vz = 1.13 * c1x * s1y - 0.67 * s1x * c1z + 0.55 * math_sin(ax * 2.41 + ay * 1.79 + 2.3)
    return vx * 0.62, vy * 0.62, vz * 0.62
end

local function quat_from_euler(rx, ry, rz, B)
    if B and raw_type(B.quat_from_euler_zyx) == "function" then
        return B.quat_from_euler_zyx(rx, ry, rz)
    end
    local hx, hy, hz = rx * 0.5, ry * 0.5, rz * 0.5
    local cx, sx = math_cos(hx), math_sin(hx)
    local cy, sy = math_cos(hy), math_sin(hy)
    local cz, sz = math_cos(hz), math_sin(hz)
    return cx * cy * cz - sx * sy * sz,
           cx * sy * sz + sx * cy * cz,
           cx * sy * cz - sx * cy * sz,
           cx * cy * sz + sx * sy * cz
end

local function quat_rot(qw, qx, qy, qz, vx, vy, vz)
    local tx = 2.0 * (qy * vz - qz * vy)
    local ty = 2.0 * (qz * vx - qx * vz)
    local tz = 2.0 * (qx * vy - qy * vx)
    return vx + qw * tx + (qy * tz - qz * ty),
           vy + qw * ty + (qz * tx - qx * tz),
           vz + qw * tz + (qx * ty - qy * tx)
end

local function split_utf8_chars(s)
    local out = {}
    if raw_type(s) ~= "string" or #s == 0 then return out end
    local i, n, k = 1, #s, 0
    while i <= n and k < 64 do
        local b = str_byte(s, i)
        local step = 1
        if b >= 240 then step = 4
        elseif b >= 224 then step = 3
        elseif b >= 192 then step = 2 end
        local ch = str_sub(s, i, i + step - 1)
        if ch ~= " " and ch ~= "\t" and ch ~= "\r" and ch ~= "\n" then
            k = k + 1
            out[k] = ch
        end
        i = i + step
    end
    return out
end

local function split_text_lines(s)
    local out = {}
    if raw_type(s) ~= "string" or #s == 0 then return out end
    local norm = s:gsub("\\n", "\n"):gsub("|", "\n")
    local k = 0
    for ln in (norm .. "\n"):gmatch("(.-)\n") do
        local tr = ln:match("^%s*(.-)%s*$")
        if tr ~= "" then
            k = k + 1
            out[k] = tr
            if k >= 64 then break end
        end
    end
    return out
end

local function is_img_file(path)
    if raw_type(path) ~= "string" then return false end
    local ext = str_lower(path:match("%.([A-Za-z0-9]+)$") or "")
    return ext == "png" or ext == "jpg" or ext == "jpeg" or ext == "bmp" or ext == "webp"
end

local function get_pipe(obj)
    local pid = (obj.id ~= nil) and obj.id or (obj.layer or 0)
    local bus = _G._AUL2_BUS and _G._AUL2_BUS.particle_pipe
    local pipe = bus and bus[pid]
    if raw_type(pipe) ~= "table" then return nil end
    return pipe
end

M.safe_clamp      = safe_clamp
M.sat01           = sat01
M.smoothstep01    = smoothstep01
M.hex_rgb01       = hex_rgb01
M.fast_curl3      = fast_curl3
M.quat_from_euler = quat_from_euler
M.quat_rot        = quat_rot

-- ============================================================================
-- 12 Particle Pipeline Modifiers
-- ============================================================================

function M.mod_emit_path(obj, p, sync)
    local wp_n = math_floor(safe_clamp(p.ep_wpn, 0, 16, 0))
    if wp_n >= 2 and raw_type(obj.setanchor) == "function" then
        pcall(obj.setanchor, "ep_wps", wp_n, "xyz", "line", "color", 0x38bdf8)
        if sync then sync() end
    end
    local pipe = get_pipe(obj)
    if not pipe then return end

    local wps = {}
    if wp_n >= 2 and raw_type(p.ep_wps) == "table" then
        for k = 1, wp_n do
            wps[k] = {
                safe_clamp(tonumber(p.ep_wps[(k - 1) * 3 + 1]), -4000.0, 4000.0, 0.0),
                safe_clamp(tonumber(p.ep_wps[(k - 1) * 3 + 2]), -4000.0, 4000.0, 0.0),
                safe_clamp(tonumber(p.ep_wps[(k - 1) * 3 + 3]), -4000.0, 4000.0, 0.0)
            }
        end
    end

    local from_alpha = (safe_clamp(p.ep_from_alpha, 0, 1, 0) >= 0.5)
    local alpha_pts = nil
    if from_alpha and raw_type(obj.getpixeldata) == "function" then
        local ok_ffi, ffi = pcall(require, "ffi")
        if ok_ffi and raw_type(ffi) == "table" then
            local ok_pd, alpha_d, aw, ah = pcall(obj.getpixeldata, "object", "rgba")
            if ok_pd and alpha_d and raw_type(aw) == "number" and raw_type(ah) == "number" and aw > 0 and ah > 0 then
                _G._AUL2_PIX_PIN = alpha_d
                local ok_c, aptr = pcall(ffi.cast, "const uint8_t*", alpha_d)
                if ok_c and aptr ~= nil then
                    alpha_pts = {}
                    local an = 0
                    local step_a = math_max(2, math_ceil(math_sqrt((aw * ah) / 900.0)))
                    local hwa, hha = aw * 0.5, ah * 0.5
                    for y = 0, ah - 1, step_a do
                        local row_o = y * aw
                        for x = 0, aw - 1, step_a do
                            if aptr[(row_o + x) * 4 + 3] >= 24 then
                                an = an + 1
                                alpha_pts[an] = { x - hwa, y - hha }
                                if an >= 1024 then break end
                            end
                        end
                        if an >= 1024 then break end
                    end
                end
                aptr = nil
                _G._AUL2_PIX_PIN = nil
            end
        end
    end

    pipe.path = {
        shape      = math_floor(safe_clamp(p.ep_shape, 0, 6, 0)),
        path_slot  = math_floor(safe_clamp(p.ep_path_slot, 1, 32, 1)),
        mask_slot  = math_floor(safe_clamp(p.ep_mask_slot, 0, 16, 0)),
        radius     = safe_clamp(p.ep_rad, 10.0, 1600.0, 240.0),
        cols       = math_floor(safe_clamp(p.ep_cols, 2, 32, 8)),
        rows       = math_floor(safe_clamp(p.ep_rows, 2, 32, 6)),
        zgrid      = math_floor(safe_clamp(p.ep_zgrid, 1, 16, 1)),
        ox         = safe_clamp(p.ep_ox, -2000.0, 2000.0, 0.0),
        oy         = safe_clamp(p.ep_oy, -2000.0, 2000.0, 0.0),
        dir_rad    = safe_clamp(p.ep_dir, -360.0, 360.0, -90.0) * DEG2RAD,
        spread_rad = safe_clamp(p.ep_spr, 0.0, 360.0, 90.0) * DEG2RAD,
        zdir_rad   = safe_clamp(p.ep_zdir, -90.0, 90.0, 0.0) * DEG2RAD,
        zspr_rad   = safe_clamp(p.ep_zspr, 0.0, 180.0, 45.0) * DEG2RAD,
        dual_cone  = (safe_clamp(p.ep_dual_cone, 0, 1, 0) >= 0.5),
        from_alpha = from_alpha,
        alpha_pts  = alpha_pts,
        polar      = (safe_clamp(p.ep_polar, 0, 1, 0) >= 0.5),
        hollow     = safe_clamp(p.ep_hollow, 0.0, 95.0, 0.0) * 0.01,
        wps        = wps,
        spd_mult   = safe_clamp(p.ep_vmult, 0.0, 400.0, 100.0) * 0.01
    }
end

function M.mod_life_side(obj, p)
    local pipe = get_pipe(obj)
    if not pipe then return end
    pipe.life_mod = {
        sc0       = safe_clamp(p.ls_sc0, 0.5, 400.0, 100.0) * 0.01,
        sc1       = safe_clamp(p.ls_sc1, 0.0, 400.0, 25.0) * 0.01,
        curve     = math_floor(safe_clamp(p.ls_curve, 0, 3, 0)),
        fade_in   = safe_clamp(p.ls_fin, 0.0, 50.0, 12.0) * 0.01,
        fade_out  = safe_clamp(p.ls_fout, 0.0, 100.0, 85.0) * 0.01,
        two_sided = (safe_clamp(p.ls_two, 0, 1, 0) >= 0.5),
        back_col  = math_floor(safe_clamp(tonumber(p.ls_bcol), 0, 16777215, 0xf59e0b)),
        back_img  = (p.ls_bimg_use == 1 and p.ls_bimg_layer or p.ls_bimg) or "",
        back_flip = (safe_clamp(p.ls_bflip, 0, 1, 1) >= 0.5),
        rev_order = (safe_clamp(p.ls_rev_ord, 0, 1, 0) >= 0.5),
        rev_time  = (safe_clamp(p.ls_rev_time, 0, 1, 0) >= 0.5)
    }
end

function M.mod_rotate(obj, p)
    local pipe = get_pipe(obj)
    if not pipe then return end
    pipe.orient = {
        mode      = math_floor(safe_clamp(p.ro_mode, 0, 3, 0)),
        sx        = safe_clamp(p.ro_sx, -1440.0, 1440.0, 120.0) * DEG2RAD,
        sy        = safe_clamp(p.ro_sy, -1440.0, 1440.0, 160.0) * DEG2RAD,
        sz        = safe_clamp(p.ro_sz, -1440.0, 1440.0, 90.0) * DEG2RAD,
        rand_spin = safe_clamp(p.ro_rand, 0.0, 100.0, 80.0) * 0.01,
        base_ang  = safe_clamp(p.ro_ang, -360.0, 360.0, 0.0) * DEG2RAD,
        sway_spd  = safe_clamp(p.ro_sway_spd, 0.0, 20.0, 0.0),
        sway_amp  = safe_clamp(p.ro_sway_amp, 0.0, 180.0, 0.0) * DEG2RAD,
        acc       = safe_clamp(p.ro_acc, -720.0, 720.0, 0.0) * DEG2RAD
    }
end

function M.mod_wind_force(obj, p)
    local pipe = get_pipe(obj)
    if not pipe then return end
    pipe.forces = {
        grav_y     = safe_clamp(p.wf_gy, -2400.0, 2400.0, 320.0),
        wind_x     = safe_clamp(p.wf_wx, -2400.0, 2400.0, 0.0),
        wind_y     = safe_clamp(p.wf_wy, -2400.0, 2400.0, 0.0),
        wind_z     = safe_clamp(p.wf_wz, -2400.0, 2400.0, 0.0),
        curl_str   = safe_clamp(p.wf_curl, 0.0, 1200.0, 95.0),
        curl_freq  = safe_clamp(p.wf_freq, 0.0005, 0.1, 0.008),
        swirl      = safe_clamp(p.wf_swirl, -1200.0, 1200.0, 0.0),
        drag       = safe_clamp(p.wf_drag, 0.0, 4.0, 0.28),
        fluid_slot = math_floor(safe_clamp(p.wf_fluid_slot, 0, 8, 0)),
        fluid_gain = safe_clamp(p.wf_fluid_gain, 0.0, 400.0, 100.0) * 0.01
    }
end

function M.mod_attract(obj, p, sync)
    local str_v = safe_clamp(p.at_str, -1600.0, 1600.0, 320.0)
    local fun_v = safe_clamp(p.at_funnel, 0.0, 100.0, 0.0) * 0.01
    local wp_n  = math_floor(safe_clamp(p.at_wpn, 1, 6, 1))
    if (math_abs(str_v) > 1e-3 or fun_v > 1e-3) and raw_type(obj.setanchor) == "function" then
        if wp_n > 1 then
            pcall(obj.setanchor, "at_wps", wp_n, "xyz", "line", "color", 0xfacc15)
        else
            pcall(obj.setanchor, "at_x,at_y", 0, "small")
        end
        if sync then sync() end
    end
    local pipe = get_pipe(obj)
    if not pipe then return end

    local ax0 = safe_clamp(p.at_x, -4000.0, 4000.0, 0.0)
    local ay0 = safe_clamp(p.at_y, -4000.0, 4000.0, 0.0)
    local az0 = safe_clamp(p.at_z, -4000.0, 4000.0, 0.0)
    local wps = {}
    if wp_n > 1 and raw_type(p.at_wps) == "table" then
        for k = 1, wp_n do
            wps[k] = {
                safe_clamp(tonumber(p.at_wps[(k - 1) * 3 + 1]), -4000.0, 4000.0, ax0),
                safe_clamp(tonumber(p.at_wps[(k - 1) * 3 + 2]), -4000.0, 4000.0, ay0),
                safe_clamp(tonumber(p.at_wps[(k - 1) * 3 + 3]), -4000.0, 4000.0, az0)
            }
        end
    else
        wps[1] = { ax0, ay0, az0 }
    end

    pipe.attractor = {
        str      = str_v,
        x        = ax0,
        y        = ay0,
        z        = az0,
        radius   = safe_clamp(p.at_rad, 20.0, 2400.0, 480.0),
        funnel   = fun_v,
        wps      = wps,
        tour     = math_floor(safe_clamp(p.at_tour, 0, 3, 0)),
        kill_arr = (safe_clamp(p.at_kill, 0, 1, 0) >= 0.5),
        stop_arr = (safe_clamp(p.at_stop, 0, 1, 0) >= 0.5),
        cap_rad  = safe_clamp(p.at_cap, 4.0, 300.0, 28.0)
    }
end

function M.mod_collide(obj, p)
    local pipe = get_pipe(obj)
    if not pipe then return end
    pipe.collide = {
        floor_on   = (safe_clamp(p.co_flr, 0, 1, 1) >= 0.5),
        floor_y    = safe_clamp(p.co_fy, -2000.0, 2000.0, 260.0),
        wall_on    = (safe_clamp(p.co_wall, 0, 1, 0) >= 0.5),
        wall_x     = safe_clamp(p.co_wx, 40.0, 2400.0, 520.0),
        box6_on    = (safe_clamp(p.co_box6, 0, 1, 0) >= 0.5),
        box_y      = safe_clamp(p.co_by, 40.0, 2400.0, 520.0),
        box_z      = safe_clamp(p.co_bz, 40.0, 2400.0, 520.0),
        sph_on     = (safe_clamp(p.co_sph, 0, 1, 0) >= 0.5),
        sph_r      = safe_clamp(p.co_sr, 20.0, 800.0, 140.0),
        sph_type   = math_floor(safe_clamp(p.co_spht, 0, 3, 0)),
        rest       = safe_clamp(p.co_rest, 0.0, 1.0, 0.65),
        fric       = safe_clamp(p.co_fric, 0.0, 1.0, 0.2),
        irreg      = safe_clamp(p.co_irr, 0.0, 100.0, 0.0) * 0.01,
        layer_slot = math_floor(safe_clamp(p.co_layer_slot, 0, 16, 0)),
        guide_on   = (safe_clamp(p.co_guide, 0, 1, 0) >= 0.5)
    }
end

function M.mod_color_audio(obj, B, p)
    local pipe = get_pipe(obj)
    if not pipe then return end

    local aud_on = (safe_clamp(p.ca_aud, 0, 1, 0) >= 0.5)
    local band   = math_floor(safe_clamp(p.ca_band, 0, 12, 1))
    local aud_lvl = 0.0

    if aud_on and band >= 4 then
        local eb = B or require("aul2box")
        aud_lvl = eb.frame_audio_level(obj, band + 1)
    elseif aud_on and raw_type(obj.getaudio) == "function" then
        local buf = {}
        local ok_a, n_got = pcall(obj.getaudio, buf, "audiobuffer", "spectrum", 32)
        if ok_a and raw_type(n_got) == "number" and n_got > 0 then
            local i0, i1 = 1, math_min(n_got, 32)
            if band == 1 then i0, i1 = 1, math_max(1, math_floor(i1 * 0.25))
            elseif band == 2 then i0, i1 = math_max(1, math_floor(i1 * 0.25)), math_max(1, math_floor(i1 * 0.65))
            elseif band == 3 then i0, i1 = math_max(1, math_floor(i1 * 0.65)), i1 end
            local acc, cnt = 0.0, 0
            for i = i0, i1 do
                local v = tonumber(buf[i]) or 0.0
                if v == v and v > 0.0 then acc = acc + v end
                cnt = cnt + 1
            end
            if cnt > 0 then
                aud_lvl = sat01((acc / cnt) / 2200.0)
            end
        end
    end

    local c0r, c0g, c0b = hex_rgb01(p.ca_c0)
    local c1r, c1g, c1b = hex_rgb01(p.ca_c1)
    local col_list = {}
    if raw_type(p.ca_cols) == "table" and #p.ca_cols > 0 then
        for k = 1, #p.ca_cols do
            local ent = p.ca_cols[k]
            local def_p = (#p.ca_cols > 1) and ((k - 1) / (#p.ca_cols - 1)) or 0.0
            if raw_type(ent) == "table" and ent.col ~= nil then
                local er, eg, eb = hex_rgb01(ent.col)
                local ep = safe_clamp(tonumber(ent.pos), 0.0, 100.0, def_p)
                if ep > 1.0 then ep = ep * 0.01 end
                col_list[#col_list + 1] = { r = er, g = eg, b = eb, pos = sat01(ep) }
            elseif raw_type(ent) == "number" then
                local er, eg, eb = hex_rgb01(ent)
                col_list[#col_list + 1] = { r = er, g = eg, b = eb, pos = def_p }
            end
        end
        if #col_list > 1 then
            tbl_sort(col_list, function(a, b) return a.pos < b.pos end)
        end
    end

    local mod_slot = math_floor(safe_clamp(p.ca_mod_slot, 0, 16, 0))
    local mod_amt  = safe_clamp(p.ca_mod_amt, 0.0, 300.0, 100.0) * 0.01
    local mod_lvl  = 0.0
    if mod_slot > 0 then
        local mrec = _G._AUL2_BUS and _G._AUL2_BUS.modulators and _G._AUL2_BUS.modulators[mod_slot]
        if raw_type(mrec) == "table" and raw_type(mrec.val01) == "number" then
            mod_lvl = sat01(mrec.val01)
        end
    end

    pipe.color = {
        mode        = math_floor(safe_clamp(p.ca_mode, 0, 5, 1)),
        c0r = c0r, c0g = c0g, c0b = c0b,
        c1r = c1r, c1g = c1g, c1b = c1b,
        col_list    = col_list,
        mix         = safe_clamp(p.ca_mix, 0.0, 100.0, 75.0) * 0.01,
        bus_ch      = math_floor(safe_clamp(p.ca_ch, 1, 16, 1)),
        on_bounce   = (safe_clamp(p.ca_on_bounce, 0, 1, 0) >= 0.5),
        fx_type     = math_floor(safe_clamp(p.ca_fx_type, 0, 4, 0)),
        fx_amt      = safe_clamp(p.ca_fx_amt, 0.0, 100.0, 45.0) * 0.01,
        audio_on    = aud_on,
        audio_lvl   = aud_lvl,
        audio_sc    = safe_clamp(p.ca_asc, 0.0, 300.0, 60.0) * 0.01,
        audio_burst = safe_clamp(p.ca_abrst, 0.0, 300.0, 45.0) * 0.01,
        audio_freq  = safe_clamp(p.ca_afreq, 0.0, 300.0, 0.0) * 0.01,
        mod_slot    = mod_slot,
        mod_lvl     = mod_lvl,
        mod_amt     = mod_amt
    }
end

function M.mod_trail_link(obj, p)
    local pipe = get_pipe(obj)
    if not pipe then return end
    local lr, lg, lb = hex_rgb01(p.tl_col)
    local mr, mg, mb = hex_rgb01(p.tl_mcol)
    pipe.trail = {
        trail_on    = (safe_clamp(p.tl_tr, 0, 1, 1) >= 0.5),
        trail_style = math_floor(safe_clamp(p.tl_style, 0, 1, 0)),
        trail_n     = math_floor(safe_clamp(p.tl_tn, 2, 32, 6)),
        trail_w     = safe_clamp(p.tl_tw, 0.5, 32.0, 4.0),
        trail_fade  = safe_clamp(p.tl_tf, 10.0, 100.0, 85.0) * 0.01,
        trail_grav  = safe_clamp(p.tl_tgrav, -1200.0, 1200.0, 0.0),
        link_on     = (safe_clamp(p.tl_lk, 0, 1, 0) >= 0.5),
        link_dist   = safe_clamp(p.tl_ld, 16.0, 400.0, 110.0),
        link_max    = math_floor(safe_clamp(p.tl_lm, 1, 6, 3)),
        link_w      = safe_clamp(p.tl_lw, 0.5, 16.0, 1.8),
        lr = lr, lg = lg, lb = lb,
        mesh_on     = (safe_clamp(p.tl_mesh, 0, 1, 0) >= 0.5),
        mesh_area   = safe_clamp(p.tl_marea, 100.0, 80000.0, 14000.0),
        mesh_alpha  = safe_clamp(p.tl_malp, 0.0, 100.0, 32.0) * 0.01,
        mr = mr, mg = mg, mb = mb
    }
end

function M.mod_split(obj, p)
    local pipe = get_pipe(obj)
    if not pipe then return end
    pipe.split_mod = {
        mode        = math_floor(safe_clamp(p.ps_mode, 0, 5, 0)),
        cnt         = math_floor(safe_clamp(p.ps_cnt, 1, 16, 5)),
        at_u        = safe_clamp(p.ps_at, 5.0, 95.0, 45.0) * 0.01,
        spd         = safe_clamp(p.ps_spd, 0.0, 1600.0, 220.0),
        child_sc    = safe_clamp(p.ps_sc, 10.0, 150.0, 55.0) * 0.01,
        orad        = safe_clamp(p.ps_orad, 10.0, 1200.0, 160.0),
        ospd_rad    = safe_clamp(p.ps_ospd, -720.0, 720.0, 180.0) * DEG2RAD,
        tilt_rad    = safe_clamp(p.ps_tilt, -90.0, 90.0, 22.0) * DEG2RAD,
        amp         = safe_clamp(p.ps_amp, 0.0, 400.0, 45.0),
        freq        = safe_clamp(p.ps_freq, 0.2, 20.0, 3.5),
        keep_parent = (safe_clamp(p.ps_keep, 0, 1, 0) >= 0.5)
    }
end

function M.mod_material(obj, B, p)
    local pipe = get_pipe(obj)
    if not pipe then return end

    local pm_type = p.pm_type or 0
    local stype = math_floor(safe_clamp(pm_type, 0, 6, 0))
    local byline_on = (safe_clamp(p.pm_byline, 0, 1, 0) >= 0.5)
    local chars = nil
    local files = nil

    if stype == 0 then
        local src_txt = (raw_type(p.pm_text) == "string" and p.pm_text ~= "") and p.pm_text or "AUL2BOX"
        chars = byline_on and split_text_lines(src_txt) or split_utf8_chars(src_txt)
        if #chars == 0 then chars = { "A", "U", "L", "2" } end
    elseif stype == 6 then
        local file = raw_type(p.pm_vid) == "string" and p.pm_vid or ""
        local spec = raw_type(p.pm_text) == "string" and p.pm_text or ""
        local count, width = spec:match("^%s*(%d+)[%s,]*(%d*)%s*$")
        local stem, ext = file:match("^(.*)%.([%w]+)$")
        local tail = stem and stem:match("(%d+)$")
        local digits = math_floor(safe_clamp(tonumber(width) or (tail and #tail) or 4, 1, 8, 4))
        files = {}
        if tail and #tail >= digits then
            local prefix = stem:sub(1, -1 - digits)
            for i = 1, math_floor(safe_clamp(tonumber(count) or 10, 1, 500, 10)) do
                files[i] = prefix .. string.format("%0" .. digits .. "d", i) .. "." .. ext
            end
        end
        stype = 1
    elseif stype == 1 then
        local dir_s = (raw_type(p.pm_dir) == "string") and p.pm_dir:gsub("[/\\]+$", "") or ""
        if dir_s ~= "" then
            _G._AUL2_BUS.psrc_dir_cache = _G._AUL2_BUS.psrc_dir_cache or {}
            local cached = _G._AUL2_BUS.psrc_dir_cache[dir_s]
            if raw_type(cached) == "table" then
                files = cached
            else
                files = {}
                local nat = B and B.core() or nil
                if nat and raw_type(nat.dir_list) == "function" then
                    local ok_d, list = pcall(nat.dir_list, dir_s)
                    if ok_d and raw_type(list) == "table" then
                        local fn = 0
                        for idx = 1, #list do
                            local item = list[idx]
                            if is_img_file(item) then
                                local full = item
                                if not full:match("^[A-Za-z]:") and not full:match("^[/\\]") then
                                    full = dir_s .. "\\" .. item
                                end
                                fn = fn + 1
                                files[fn] = full
                                if fn >= 64 then break end
                            end
                        end
                    end
                end
                local dcache = _G._AUL2_BUS.psrc_dir_cache
                local dcnt, dk0 = 0, nil
                for dk in pairs(dcache) do dcnt = dcnt + 1; if not dk0 then dk0 = dk end end
                if dcnt >= 32 and dk0 then dcache[dk0] = nil end
                dcache[dir_s] = files
            end
        end
    end

    local fr, fg, fb = hex_rgb01(p.pm_fcol)
    local vkr, vkg, vkb = hex_rgb01(p.pm_vkcol)
    pipe.source_mod = {
        type      = stype,
        numbered  = pm_type == 6,
        pick      = pm_type == 6 and 1 or math_floor(safe_clamp(p.pm_pick, 0, 2, 0)),
        cut_shape = math_floor(safe_clamp(p.pm_cut_shape, 0, 4, 0)),
        byline    = byline_on,
        chars     = chars,
        font      = (raw_type(p.pm_font) == "string" and p.pm_font ~= "") and p.pm_font or "Meiryo",
        fsz       = math_floor(safe_clamp(p.pm_fsz, 12, 256, 64)),
        fcol      = math_floor(safe_clamp(tonumber(p.pm_fcol), 0, 16777215, 0x38bdf8)),
        fr = fr, fg = fg, fb = fb,
        files     = files,
        cols      = math_floor(safe_clamp(p.pm_cols, 1, 16, 4)),
        rows      = math_floor(safe_clamp(p.pm_rows, 1, 16, 4)),
        solid     = math_floor(safe_clamp(p.pm_solid, 0, 5, 1)),
        ior       = safe_clamp(p.pm_ior, 0.0, 100.0, 65.0) * 0.01,
        spec      = safe_clamp(p.pm_spec, 0.0, 300.0, 140.0) * 0.01,
        rim       = safe_clamp(p.pm_rim, 0.0, 250.0, 110.0) * 0.01,
        vid_path  = (raw_type(p.pm_vid) == "string") and p.pm_vid or "",
        vpos      = safe_clamp(p.pm_vpos, 0.0, 600.0, 0.0),
        vspd      = safe_clamp(p.pm_vspd, -4.0, 4.0, 1.0),
        vrand_pos = safe_clamp(p.pm_vrand_pos, 0.0, 60.0, 0.0),
        vrand_spd = safe_clamp(p.pm_vrand_spd, 0.0, 200.0, 0.0) * 0.01,
        vsync     = (safe_clamp(p.pm_vsync, 0, 1, 0) >= 0.5),
        vkey      = math_floor(safe_clamp(p.pm_vkey, 0, 2, 0)),
        vkr = vkr, vkg = vkg, vkb = vkb,
        vktol     = safe_clamp(p.pm_vktol, 1.0, 100.0, 28.0) * 0.01
    }
end

function M.mod_satellite(obj, p)
    local pipe = get_pipe(obj)
    if not pipe then return end
    local r_in  = safe_clamp(p.sat_rin, 8.0, 600.0, 48.0)
    local r_out = math_max(r_in, safe_clamp(p.sat_rout, 16.0, 900.0, 110.0))
    local tr, tg, tb = hex_rgb01(p.sat_tcol)
    pipe.sat_mod = {
        mode        = math_floor(safe_clamp(p.sat_mode, 0, 3, 2)),
        cnt         = math_floor(safe_clamp(p.sat_cnt, 1, 12, 4)),
        rings       = math_floor(safe_clamp(p.sat_rings, 1, 5, 2)),
        r_in        = r_in,
        r_out       = r_out,
        omega       = safe_clamp(p.sat_spd, -720.0, 720.0, 210.0) * DEG2RAD,
        tilt_rad    = safe_clamp(p.sat_tilt, -90.0, 90.0, 28.0) * DEG2RAD,
        sc_ratio    = safe_clamp(p.sat_sc, 5.0, 120.0, 38.0) * 0.01,
        alpha_ratio = safe_clamp(p.sat_alp, 5.0, 100.0, 82.0) * 0.01,
        tether      = (safe_clamp(p.sat_teth, 0, 1, 0) >= 0.5),
        tether_w    = safe_clamp(p.sat_tw, 0.4, 8.0, 1.2),
        tr = tr, tg = tg, tb = tb
    }
end

function M.mod_time_field(obj, p)
    local pipe = get_pipe(obj)
    if not pipe then return end
    local pt_mode = p.pt_mode or 0
    local direct = pt_mode > 3
    pipe.time_mod = {
        progress   = direct and safe_clamp(p.pt_dur, -9999, 9999, 3) or nil,
        show_rate  = direct and pt_mode % 2 == 1,
        adjust_end = pt_mode >= 6,
        target     = direct and 0 or math_floor(safe_clamp(p.pt_target, 0, 4, 0)),
        mode       = math_floor(safe_clamp(pt_mode, 0, 3, 0)),
        scale      = safe_clamp(p.pt_scale, 0.0, 400.0, 100.0) * 0.01,
        amp        = safe_clamp(p.pt_amp, 0.0, 200.0, 75.0) * 0.01,
        freq       = safe_clamp(p.pt_freq, 0.05, 10.0, 0.8),
        phase      = safe_clamp(p.pt_phase, -360.0, 360.0, 0.0) * DEG2RAD,
        dur        = safe_clamp(p.pt_dur, 0.2, 30.0, 3.0),
        curve_p    = safe_clamp(p.pt_pow, 0.2, 6.0, 2.2),
        ease_dir   = math_floor(safe_clamp(p.pt_edir, 0, 2, 2)),
        duty       = safe_clamp(p.pt_duty, 5.0, 90.0, 45.0) * 0.01,
        offset     = safe_clamp(p.pt_off, -10.0, 10.0, 0.0)
    }
end

-- ============================================================================
-- Shared Particle Simulation & Output Renderer (used by @粒子本体 & @粒子出力)
-- ============================================================================

function M.run_output(obj, B, cfg)
    local po_sub         = cfg.po_sub
    local po_samp        = cfg.po_samp
    local po_sfreq       = cfg.po_sfreq
    local po_extra       = cfg.po_extra
    local po_custom_mode = cfg.po_custom_mode
    local po_anim        = cfg.po_anim
    local po_stack       = cfg.po_stack
    local po_hook_id     = cfg.po_hook_id
    local po_sort        = cfg.po_sort
    local po_custom_id   = cfg.po_custom_id
    local po_effect_id   = cfg.po_effect_id
    local po_arg1        = cfg.po_arg1
    local po_arg2        = cfg.po_arg2
    local po_arg3        = cfg.po_arg3
    local po_relative    = cfg.po_relative
    local po_args        = cfg.po_args
    local po_ranges      = cfg.po_ranges
    local po_col1        = cfg.po_col1
    local po_col2        = cfg.po_col2
    local po_blend       = cfg.po_blend
    local po_tgt         = cfg.po_tgt
    local po_pad         = cfg.po_pad
    local po_alpha       = cfg.po_alpha
    local po_scale       = cfg.po_scale
    local _sh_sfx        = cfg._shader_suffix or ""
    local _abgpu = B
    if raw_type(_abgpu) ~= "table" then
        local ok, m = pcall(require, "aul2box")
        if ok and raw_type(m) == "table" then _abgpu = m end
    end
    B = _abgpu
    obj = _abgpu and _abgpu.bind and _abgpu.bind(obj) or obj
    local _abpx = _abgpu and _abgpu.render and _abgpu.render.pixel or function(o, ...) return o.pixelshader(...) end

    local function oklab_mix_rgb(r1, g1, b1, r2, g2, b2, u)
        if B and raw_type(B.mix_oklab) == "function" then
            return B.mix_oklab(r1, g1, b1, r2, g2, b2, u)
        end
        local t = sat01(u)
        return r1 + (r2 - r1) * t, g1 + (g2 - g1) * t, b1 + (b2 - b1) * t
    end

    local function spectrum_rgb(u)
        local t = (u % 1.0) * TWO_PI
        return sat01(0.5 + 0.5 * math_sin(t)),
               sat01(0.5 + 0.5 * math_sin(t + 2.0943951)),
               sat01(0.5 + 0.5 * math_sin(t + 4.1887902))
    end

    local function pcg_new(seed, seq)
        if B and raw_type(B.pcg32_new) == "function" then return B.pcg32_new(seed, seq) end
        return { s = (math_floor(seed) * 1664525 + math_floor(seq) * 1013904223 + 1) % 4294967296 }
    end

    local function pcg_f(st)
        if B and raw_type(B.pcg32_float) == "function" then return B.pcg32_float(st) end
        st.s = (st.s * 1664525 + 1013904223) % 4294967296
        return st.s * 2.3283064365386963e-10
    end

    local function quat_from_euler_b(rx, ry, rz)
        return quat_from_euler(rx, ry, rz, B)
    end
local function push_line_quad(verts, vn, ax, ay, az, bx, by, bz, half_w, r, g, b, a)
    local dx, dy = bx - ax, by - ay
    local len = math_sqrt(dx * dx + dy * dy)
    if len < 1e-4 then return vn end
    local nx = -dy * (half_w / len)
    local ny =  dx * (half_w / len)
    local pr, pg, pb = r * a, g * a, b * a
    verts[vn + 1] = { ax - nx, ay - ny, az, pr, pg, pb, a }
    verts[vn + 2] = { bx - nx, by - ny, bz, pr, pg, pb, a }
    verts[vn + 3] = { bx + nx, by + ny, bz, pr, pg, pb, a }
    verts[vn + 4] = { ax + nx, ay + ny, az, pr, pg, pb, a }
    return vn + 4
end

local function push_tri_col(verts, vn, x0, y0, z0, x1, y1, z1, x2, y2, z2, r, g, b, a)
    local pr, pg, pb = r * a, g * a, b * a
    verts[vn + 1] = { x0, y0, z0, pr, pg, pb, a }
    verts[vn + 2] = { x1, y1, z1, pr, pg, pb, a }
    verts[vn + 3] = { x2, y2, z2, pr, pg, pb, a }
    return vn + 3
end

local function eval_time_field(t_base, tm)
    if not tm then return t_base end
    local m = tm.mode or 0
    local scale = tm.scale or 1.0
    local amp = tm.amp or 0.0
    local freq = tm.freq or 1.0
    local ph = tm.phase or 0.0
    local t_out = t_base * scale
    if m == 0 then
        local w_f = math_max(freq * TWO_PI, 1e-3)
        t_out = t_out + (amp / w_f) * (math_sin(t_base * w_f + ph) - math_sin(ph))
    elseif m == 1 then
        local dur = math_max(tm.dur or 3.0, 0.05)
        local u = sat01(t_base / dur)
        local p = math_max(0.15, tm.curve_p or 2.0)
        local warped = (tm.ease_dir == 1) and (1.0 - ((1.0 - u) ^ p))
            or ((tm.ease_dir == 2) and ((u < 0.5) and (0.5 * ((2.0 * u) ^ p)) or (1.0 - 0.5 * ((2.0 - 2.0 * u) ^ p)))
            or (u ^ p))
        t_out = (t_base >= dur) and (dur * scale + (t_base - dur) * scale) or (warped * dur * scale)
    elseif m == 2 then
        local per = math_max(1.0 / math_max(freq, 0.05), 0.1)
        local duty = sat01(tm.duty or 0.45)
        local cyc = math_floor(t_base / per)
        local frac = (t_base - cyc * per) / per
        local active_u = (frac < duty) and 0.0 or ((frac - duty) / math_max(1.0 - duty, 0.05))
        t_out = (cyc + active_u) * per * (1.0 - duty) * scale
    else
        local w_f = math_max(freq * TWO_PI, 1e-3)
        local pulse = math_sin(t_base * w_f + ph)
        t_out = t_out - math_max(0.0, pulse) * amp * 0.45
    end
    return math_max(0.0, t_out + (tm.offset or 0.0))
end

local function eval_param_lfo(t_base, tm)
    if not tm then return 1.0 end
    local m = tm.mode or 0
    local base_s = tm.scale or 1.0
    local amp = tm.amp or 0.0
    local freq = tm.freq or 1.0
    local ph = tm.phase or 0.0
    local t_e = math_max(0.0, t_base + (tm.offset or 0.0))
    if m == 0 then
        return base_s + amp * math_sin(t_e * freq * TWO_PI + ph)
    elseif m == 1 then
        local dur = math_max(tm.dur or 3.0, 0.05)
        local u = sat01(t_e / dur)
        local p = math_max(0.15, tm.curve_p or 2.0)
        local wv = (tm.ease_dir == 1) and (1.0 - ((1.0 - u) ^ p))
            or ((tm.ease_dir == 2) and ((u < 0.5) and (0.5 * ((2.0 * u) ^ p)) or (1.0 - 0.5 * ((2.0 - 2.0 * u) ^ p)))
            or (u ^ p))
        return base_s * (0.2 + 1.6 * wv)
    elseif m == 2 then
        local per = math_max(1.0 / math_max(freq, 0.05), 0.1)
        local duty = sat01(tm.duty or 0.45)
        local frac = (t_e / per) % 1.0
        return (frac < duty) and 0.0 or base_s
    else
        local pulse = math_max(0.0, math_sin(t_e * freq * TWO_PI + ph))
        return base_s * (1.0 - 2.0 * pulse * math_min(amp, 1.5))
    end
end

local function sample_polyline(wps, u)
    local n = #wps
    if n <= 0 then return 0.0, 0.0, 0.0, 1.0, 0.0, 0.0 end
    if n == 1 then return wps[1][1], wps[1][2], wps[1][3], 1.0, 0.0, 0.0 end
    local s = sat01(u) * (n - 1)
    local i0 = math_min(n - 1, math_floor(s) + 1)
    local f = s - (i0 - 1)
    local a, b = wps[i0], wps[i0 + 1]
    local dx, dy, dz = b[1] - a[1], b[2] - a[2], b[3] - a[3]
    local dl = math_sqrt(dx * dx + dy * dy + dz * dz) + 1e-5
    return a[1] + dx * f, a[2] + dy * f, a[3] + dz * f, dx / dl, dy / dl, dz / dl
end

local function sample_pathbus(slot, u)
    local ok, pc = pcall(require, "aul2_path_cloner")
    local bus = ok and raw_type(pc) == "table" and pc.PathBus
    if raw_type(bus) ~= "table" or raw_type(bus.sample_slot) ~= "function" then return nil end
    return bus.sample_slot(obj, slot, u)
end

local function maskbus_record(slot)
    local bus = _G._AUL2_BUS
    local masks = raw_type(bus) == "table" and bus.masks
    local m = raw_type(masks) == "table" and masks[slot]
    if raw_type(m) ~= "table" then return nil end
    if raw_type(m.prepare_cpu) == "function" then return m:prepare_cpu(obj) end
    return m
end

local function sample_maskbus(m, slot, idx, px, py, u1, u2, rad, scr_w, scr_h)
    if raw_type(m.sample_inside) == "function" then
        local ok, a, b, c = pcall(m.sample_inside, u1, u2, idx)
        if ok then
            if raw_type(a) == "boolean" then return a, tonumber(b) or px, tonumber(c) or py end
            if raw_type(a) == "number" and raw_type(b) == "number" then return true, a, b end
        end
    end
    local pts = raw_type(m.points) == "table" and m.points or (raw_type(m.alpha_pts) == "table" and m.alpha_pts or nil)
    if pts and #pts > 0 then
        local pt = pts[((idx - 1) % #pts) + 1]
        if raw_type(pt) == "table" then
            return true, tonumber(pt.x or pt[1]) or px, tonumber(pt.y or pt[2]) or py
        end
    end
    local eval_fn = raw_type(m.eval) == "function" and m.eval
        or (raw_type(m.contains) == "function" and m.contains)
        or (raw_type(m.sample) == "function" and m.sample) or nil
    local sdf_fn = raw_type(m.sdf) == "function" and m.sdf or nil
    local function is_inside(x, y)
        if sdf_fn then
            local ok, d = pcall(sdf_fn, x, y)
            return ok and raw_type(d) == "number" and d <= 0.0
        elseif eval_fn then
            local ok, v = pcall(eval_fn, x, y)
            if not ok then return false end
            if raw_type(v) == "boolean" then return v end
            return raw_type(v) == "number" and v >= 0.1
        elseif raw_type(m.grid) == "table" or raw_type(m.data) == "table" then
            local arr = m.grid or m.data
            local gw = math_max(1, math_floor(tonumber(m.w or m.nx) or 0))
            local gh = math_max(1, math_floor(tonumber(m.h or m.ny) or 0))
            if gw < 1 or gh < 1 then return true end
            local bw = tonumber(m.width) or scr_w
            local bh = tonumber(m.height) or scr_h
            local gx = math_floor((x / math_max(bw, 1.0) + 0.5) * gw)
            local gy = math_floor((y / math_max(bh, 1.0) + 0.5) * gh)
            if gx < 0 or gx >= gw or gy < 0 or gy >= gh then return false end
            local val = tonumber(arr[gy * gw + gx + 1]) or 0.0
            return val >= 0.1
        elseif raw_type(m.rx) == "number" and raw_type(m.ry) == "number" and m.rx > 1e-4 and m.ry > 1e-4 then
            local dx = (x - (tonumber(m.cx or m.x) or 0.0)) / m.rx
            local dy = (y - (tonumber(m.cy or m.y) or 0.0)) / m.ry
            if m.shape == "rect" or m.shape == "box" then
                return math_abs(dx) <= 1.0 and math_abs(dy) <= 1.0
            end
            return (dx * dx + dy * dy) <= 1.0
        end
        return true
    end
    if is_inside(px, py) then return true, px, py end
    local cx0 = tonumber(m.cx or m.x) or 0.0
    local cy0 = tonumber(m.cy or m.y) or 0.0
    local span_x = tonumber(m.rx) and (m.rx * 2.0) or tonumber(m.width) or math_min(scr_w, math_max(rad * 2.0, 256.0))
    local span_y = tonumber(m.ry) and (m.ry * 2.0) or tonumber(m.height) or math_min(scr_h, math_max(rad * 2.0, 256.0))
    for att = 1, 16 do
        local hx = math_sin(idx * 127.1 + att * 311.7 + slot * 53.3) * 43758.5453123
        local hy = math_sin(idx * 269.5 + att * 183.3 + slot * 97.1) * 43758.5453123
        hx = hx - math_floor(hx)
        hy = hy - math_floor(hy)
        local tx = cx0 + (hx - 0.5) * span_x
        local ty = cy0 + (hy - 0.5) * span_y
        if is_inside(tx, ty) then return true, tx, ty end
    end
    return false, px, py
end

local function sample_fluid_field(ff, slot, px, py, pz, t, scr_w, scr_h)
    if ff.sample_vel then
        -- Analytic CPU fields use normalized positions. One unit is 100 px/s².
        local w, h = math_max(1, scr_w), math_max(1, scr_h)
        local vx, vy, vz = ff.sample_vel(slot, .5 + px / w, .5 + py / h, pz / math_max(w,h), t)
        return vx * 100, vy * 100, vz * 100
    end
    local fn = raw_type(ff.sample) == "function" and ff.sample
        or (raw_type(ff.eval) == "function" and ff.eval) or nil
    if fn then
        local ok, fx, fy, fz = pcall(fn, px, py, t, pz)
        if ok then
            if raw_type(fx) == "table" then
                return tonumber(fx.vx or fx.x or fx[1]) or 0.0,
                       tonumber(fx.vy or fx.y or fx[2]) or 0.0,
                       tonumber(fx.vz or fx.z or fx[3]) or 0.0
            elseif raw_type(fx) == "number" and raw_type(fy) == "number" then
                return fx, fy, tonumber(fz) or 0.0
            end
        end
    end
    if raw_type(ff.vx) == "table" and raw_type(ff.vy) == "table" then
        local nx = math_max(1, math_floor(tonumber(ff.nx or ff.w) or 0))
        local ny = math_max(1, math_floor(tonumber(ff.ny or ff.h) or 0))
        if nx >= 2 and ny >= 2 then
            local bw = tonumber(ff.width) or scr_w
            local bh = tonumber(ff.height) or scr_h
            local u = sat01(px / math_max(bw, 1.0) + 0.5) * (nx - 1)
            local v = sat01(py / math_max(bh, 1.0) + 0.5) * (ny - 1)
            local x0 = math_min(nx - 2, math_floor(u))
            local y0 = math_min(ny - 2, math_floor(v))
            local fx_u, fy_v = u - x0, v - y0
            local i00 = y0 * nx + x0 + 1
            local i10 = i00 + 1
            local i01 = i00 + nx
            local i11 = i01 + 1
            local vx = ((ff.vx[i00] or 0.0) * (1.0 - fx_u) + (ff.vx[i10] or 0.0) * fx_u) * (1.0 - fy_v)
                     + ((ff.vx[i01] or 0.0) * (1.0 - fx_u) + (ff.vx[i11] or 0.0) * fx_u) * fy_v
            local vy = ((ff.vy[i00] or 0.0) * (1.0 - fx_u) + (ff.vy[i10] or 0.0) * fx_u) * (1.0 - fy_v)
                     + ((ff.vy[i01] or 0.0) * (1.0 - fx_u) + (ff.vy[i11] or 0.0) * fx_u) * fy_v
            local sc = tonumber(ff.strength or ff.scale) or 1.0
            return vx * sc, vy * sc, 0.0
        end
    end
    local wx = tonumber(ff.wind_x) or 0.0
    local wy = tonumber(ff.wind_y) or 0.0
    local wz = tonumber(ff.wind_z) or 0.0
    local curl_s = tonumber(ff.curl or ff.curl_str or ff.turbulence) or 0.0
    if math_abs(curl_s) > 1e-4 then
        local fq = tonumber(ff.freq or ff.curl_freq) or 0.008
        local cx, cy, cz = fast_curl3(px, py, pz + t * 24.0, math_floor(tonumber(ff.seed) or slot), fq)
        wx, wy, wz = wx + cx * curl_s, wy + cy * curl_s, wz + cz * curl_s
    end
    local vort = tonumber(ff.vortex or ff.swirl) or 0.0
    if math_abs(vort) > 1e-4 then
        local dx = px - (tonumber(ff.cx or ff.x) or 0.0)
        local dy = py - (tonumber(ff.cy or ff.y) or 0.0)
        local inv_r = 1.0 / math_sqrt(dx * dx + dy * dy + 400.0)
        wx = wx - dy * inv_r * vort
        wy = wy + dx * inv_r * vort
    end
    local sc = tonumber(ff.strength or ff.gain) or 1.0
    return wx * sc, wy * sc, wz * sc
end

local function sample_col_list(list, u)
    local n = #list
    if n <= 0 then return 1.0, 1.0, 1.0 end
    if n == 1 then return list[1].r, list[1].g, list[1].b end
    local t = sat01(u)
    if t <= list[1].pos then return list[1].r, list[1].g, list[1].b end
    if t >= list[n].pos then return list[n].r, list[n].g, list[n].b end
    for k = 1, n - 1 do
        local a, b = list[k], list[k + 1]
        if t >= a.pos and t <= b.pos then
            local span = math_max(b.pos - a.pos, 1e-5)
            return oklab_mix_rgb(a.r, a.g, a.b, b.r, b.g, b.b, (t - a.pos) / span)
        end
    end
    return list[n].r, list[n].g, list[n].b
end

local function resolve_dyn_collider(slot, fallback_r)
    if not slot or slot <= 0 or not _G._AUL2_BUS then return nil end
    local b = _G._AUL2_BUS
    local cur_scene = obj.scene_id or 0
    local is_ref = (raw_type(obj.getinfo) == "function") and (obj.getinfo("reference_frame") == true) or false
    local cur_batch = (raw_type(obj.getinfo) == "function") and obj.getinfo("rendering_id") or nil
    local cur_f = math_floor(safe_clamp(obj.frame, 0, 1e7, 0) + 0.5)
    local cur_abs = math_floor(safe_clamp(obj.originframe, -1e7, 1e7, safe_clamp(obj.frame_s, -1e7, 1e7, 0) + cur_f) + 0.5)
    local b_mod = _abgpu and _abgpu.bus or nil
    local rkey = (b_mod and raw_type(b_mod.render_key) == "function") and b_mod.render_key(obj, slot) or slot

    local function valid_ctx(e)
        if raw_type(e) ~= "table" then return false end
        if raw_type(e.matches) == "function" and not e:matches(obj) then return false end
        if e.scene ~= nil and e.scene ~= cur_scene then return false end
        if e.scene_id ~= nil and e.scene_id ~= cur_scene then return false end
        if e.reference ~= nil and (e.reference == true) ~= is_ref then return false end
        if e.scene == nil and e.scene_id == nil and (cur_scene ~= 0 or is_ref) then return false end
        local pub_f = (e.frame_abs ~= nil) and e.frame_abs or e.published_frame
        if pub_f ~= nil and pub_f ~= cur_abs then return false end
        if e.batch ~= nil and cur_batch ~= nil and e.batch ~= cur_batch then return false end
        return true
    end

    local function extract_col(ent)
        if not valid_ctx(ent) then return nil end
        local src = nil
        local hist = (raw_type(ent.history) == "table") and ent.history or ((raw_type(ent.hist) == "table") and ent.hist or nil)
        if hist then
            local hf = cur_f
            if b_mod and raw_type(b_mod.history_frame) == "function" and ent.start ~= nil then
                hf = b_mod.history_frame(ent, obj, cur_f)
            end
            if hf ~= nil and raw_type(hist[hf]) == "table" and valid_ctx(hist[hf]) then
                src = hist[hf]
            end
        end
        if not src then
            local snap = (raw_type(ent.latest) == "table") and ent.latest or ((raw_type(ent.cur) == "table") and ent.cur or nil)
            if snap and valid_ctx(snap) then src = snap else src = ent end
        end
        local cx = tonumber(src.x or src.cx or src[1])
        local cy = tonumber(src.y or src.cy or src[2])
        local cz = tonumber(src.z or src.cz or src[3]) or 0.0
        if cx and cy then
            local rad = tonumber(src.radius or src.r or ent.radius or ent.r) or fallback_r or 120.0
            return { x = cx, y = cy, z = cz, r = math_max(12.0, math_min(2000.0, rad)) }
        end
        return nil
    end

    local tbls = { b.targets, b.kinematics, b.cam_targets, b.nodes3d, b.groups }
    for ti = 1, #tbls do
        local tb = tbls[ti]
        if raw_type(tb) == "table" then
            local ent = tb[rkey]
            if ent == nil and rkey ~= slot then ent = tb[slot] or tb[tostring(slot)] end
            if raw_type(ent) == "table" then
                local col = extract_col(ent)
                if col then return col end
            end
        end
    end
    return nil
end

local PLATONIC_DATA = {
    [0] = {
        v = { { 1, 1, 1 }, { -1, -1, 1 }, { -1, 1, -1 }, { 1, -1, -1 } },
        f = { { 1, 2, 3 }, { 1, 4, 2 }, { 1, 3, 4 }, { 2, 4, 3 } }
    },
    [1] = {
        v = {
            { -1, -1, -1 }, { 1, -1, -1 }, { 1, 1, -1 }, { -1, 1, -1 },
            { -1, -1,  1 }, { 1, -1,  1 }, { 1, 1,  1 }, { -1, 1,  1 }
        },
        f = {
            { 1, 2, 3 }, { 1, 3, 4 }, { 5, 7, 6 }, { 5, 8, 7 },
            { 1, 6, 2 }, { 1, 5, 6 }, { 4, 3, 7 }, { 4, 7, 8 },
            { 2, 6, 7 }, { 2, 7, 3 }, { 1, 4, 8 }, { 1, 8, 5 }
        }
    },
    [2] = {
        v = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } },
        f = {
            { 1, 3, 5 }, { 3, 2, 5 }, { 2, 4, 5 }, { 4, 1, 5 },
            { 3, 1, 6 }, { 2, 3, 6 }, { 4, 2, 6 }, { 1, 4, 6 }
        }
    },
    [3] = {
        v = {
            { -0.5257, 0.8507, 0 }, { 0.5257, 0.8507, 0 }, { -0.5257, -0.8507, 0 }, { 0.5257, -0.8507, 0 },
            { 0, -0.5257, 0.8507 }, { 0, 0.5257, 0.8507 }, { 0, -0.5257, -0.8507 }, { 0, 0.5257, -0.8507 },
            { 0.8507, 0, -0.5257 }, { 0.8507, 0, 0.5257 }, { -0.8507, 0, -0.5257 }, { -0.8507, 0, 0.5257 }
        },
        f = {
            { 1, 12, 6 }, { 1, 6, 2 }, { 1, 2, 8 }, { 1, 8, 11 }, { 1, 11, 12 },
            { 2, 6, 10 }, { 6, 12, 5 }, { 12, 11, 3 }, { 11, 8, 7 }, { 8, 2, 9 },
            { 4, 10, 5 }, { 4, 5, 3 }, { 4, 3, 7 }, { 4, 7, 9 }, { 4, 9, 10 },
            { 5, 10, 6 }, { 3, 5, 12 }, { 7, 3, 11 }, { 9, 7, 8 }, { 10, 9, 2 }
        }
    }
}

-- Manual 02: later emissions cover earlier ones on the same plane.
-- Include the insertion index for children that share the same particle ID.
local function sort_desc_z(a,b) return a.z>b.z or (a.z==b.z and a.ordinal<b.ordinal) end
local function sort_asc_z(a,b) return a.z<b.z or (a.z==b.z and a.ordinal>b.ordinal) end

local pid = (obj.id ~= nil) and obj.id or (obj.layer or 0)
local bus = _G._AUL2_BUS and _G._AUL2_BUS.particle_pipe
local pipe = bus and bus[pid]
if raw_type(pipe) ~= "table" then return end

-- The automatic emitter and the legacy output share one simulation and one
-- animated particle list. Explicit modifiers take priority over field defaults.
if pipe.shared then
    local f=pipe.shared
    local function on(v) return v==true or v==1 end
    local function pct(x) return safe_clamp(x,0,100,0)*.01 end
    if not pipe.forces then
        pipe.forces={grav_y=f.g_grav,wind_x=f.g_wind,drag=f.g_drag,
                     curl_str=on(f.g_turb_on) and f.g_turb or 0,curl_freq=.008*f.g_freq}
    end
    if not pipe.orient then
        pipe.orient={mode=0,sx=0,sy=0,sz=f.g_rot*DEG2RAD,rand_spin=0}
    end
    if not pipe.life_mod then
        if pipe.age_profile then
            -- The full sampled curves already include both fades and the end scale.
            pipe.life_mod={sc0=1,sc1=1,fade_in=0,fade_out=0,curve=0}
            pipe.age_profile.size, pipe.age_profile.alpha = pipe.age_profile.full_size, pipe.age_profile.full_alpha
        else
            pipe.life_mod={sc0=1,sc1=f.g_end*.01,fade_in=pct(f.g_in),fade_out=0,curve=0}
            pipe.fade_tail=pct(f.g_out)
        end
    end
    if pipe.path and (f.g_source==0 or f.g_source==7) then
        pipe.path.dir_rad,pipe.path.spread_rad=pipe.dir_rad,pipe.spread_rad
    end
    local t=pipe.trail or {}
    t.link_on=on(f.g_line_on) and f.g_line>0
    t.mesh_on=on(f.g_face_on) and f.g_face>0
    t.link_dist,t.link_w,t.link_max=f.g_reach,f.g_width,3
    t.graph=f._graph
    t.link_alpha,t.mesh_alpha=pct(f.g_line),pct(f.g_face)
    t.mesh_area=math_max(10,f.g_reach*f.g_reach*.5)
    t.lr,t.lg,t.lb=hex_rgb01(f.g_a)
    t.mr,t.mg,t.mb=hex_rgb01(f.g_b)
    pipe.trail=t
    pipe.limit=pipe.emit_mode==1 and math_min(3000,math_max(1,math_floor(f.g_count))) or 3000
    pipe.burst=math_min(pipe.limit,pipe.burst)
end

local has_ps  = (raw_type(obj.pixelshader) == "function")
local nat     = B and B.core() or nil

local C = {
    w = pipe.w, h = pipe.h, hw = pipe.w * 0.5, hh = pipe.h * 0.5,
    emit_mode = pipe.emit_mode or 0,
    cnt = pipe.count, life = pipe.life, stagger = pipe.stagger, sd = pipe.seed,
    accel = pipe.accel or 0.0,
    jit = pipe.jitter or { spd = 0.45, life = 0.0, sc = 0.0, alp = 0.0, rot = 0.0, grav = 0.0, wind = 0.0 },
    sub_anim = math_floor(safe_clamp(po_sub, 0, 18, 0)),
    sub_amp  = safe_clamp(po_samp, 0.0, 200.0, 40.0),
    sub_freq = safe_clamp(po_sfreq, 0.5, 30.0, 6.0),
    custom_mode = math_floor(safe_clamp(po_custom_mode, 0, 8, 0)),
    hook_id  = math_floor(safe_clamp(po_hook_id, 0, 999, 0)),
    do_sort  = (safe_clamp(po_sort, 0, 1, 1) >= 0.5),
    blend_m  = math_floor(safe_clamp(po_blend, 0, 3, 0)),
    out_tgt  = math_floor(safe_clamp(po_tgt, 0, 1, 0)),
    pad_px   = math_max(pipe.pad or 0, math_floor(safe_clamp(po_pad, 0, 1200, 320))),
    g_alpha  = safe_clamp(po_alpha, 0.0, 100.0, 100.0) * 0.01,
    g_scale  = safe_clamp(po_scale, 5.0, 400.0, 100.0) * 0.01,
    pm = pipe.path, lm = pipe.life_mod, om = pipe.orient, fm = pipe.forces,
    am = pipe.attractor, cm = pipe.collide, clm = pipe.color, tm = pipe.trail,
    spm = pipe.split_mod, srcm = pipe.source_mod, satm = pipe.sat_mod, timm = pipe.time_mod,
    burst_n = math_max(1, math_floor(pipe.burst or 1)),
    scr_w   = safe_clamp(obj.screen_w, 64, 8192, 1280),
    scr_h   = safe_clamp(obj.screen_h, 64, 8192, 720)
}
if pipe.shared then
    C.g_alpha=C.g_alpha*safe_clamp(pipe.shared.g_alpha,0,100,85)*.01
    C.blend_m=(pipe.shared.g_blend==0) and 1 or 0
    C.out_tgt=0
end
local pt_tgt = (C.timm and C.timm.target) or 0
local pt_mul = (C.timm and pt_tgt ~= 0) and eval_param_lfo(pipe.time, C.timm) or 1.0
C.t_now = (pt_tgt == 0) and eval_time_field(pipe.time, C.timm) or pipe.time
local total_t = math_max(pipe.total_time or 5.0, 0.05)
local raw_t   = pipe.raw_time or C.t_now
if C.timm and C.timm.progress then
    local tm=C.timm
    local fps=math_max(1,pipe.fps or 30)
    local t=math_max(0,obj.time or 0)
    local function read(key,tau)
        local ok,val=pcall(obj.getvalue,key,tau)
        return ok and safe_clamp(val,-9999,9999,nil)
    end
    local key
    for _,name in ipairs({"track.pt_dur","pt_dur","曲線時間・進行秒"}) do
        local v=read(name,t)
        if v and math_abs(v-tm.progress)<.0001 then key=name; break end
    end
    if key and tm.show_rate then
        local a,b=math_max(t-1/fps,0),math_min(total_t,t+1/fps)
        local left,right=read(key,a),read(key,b)
        if a<b and left and right then C.rate=(right-left)/(b-a) end
    end
    if tm.adjust_end then
        if pipe.endkill and key then
            -- Bound the optional end scan for long projects.
            local count=math_min(1800,math_ceil(total_t*fps))
            local span=total_t
            for j=0,count do total_t=math_max(total_t,read(key,j*span/count) or 0) end
        end
        total_t=math_max(total_t,tm.progress)
    end
    raw_t=math_min(total_t,tm.progress)
    C.t_now=raw_t
end
C.rev_order   = C.lm and C.lm.rev_order or false
C.rev_time    = C.lm and C.lm.rev_time or false
C.back_img    = C.lm and C.lm.back_img or ""
if C.rev_time then
    local rev_span = (C.emit_mode == 1) and math_max(total_t + (pipe.prewarm or 0.0), C.life) or math_max(C.stagger + C.life, total_t)
    C.t_now = math_max(0.0, rev_span - C.t_now)
end
C.end_fade = (pipe.endkill and total_t > 0.05) and smoothstep01((total_t - raw_t) / math_min(0.45, total_t * 0.3)) or 1.0

local aud_lvl = (C.clm and C.clm.audio_on) and C.clm.audio_lvl or 0.0
local mod_lvl = (C.clm and C.clm.mod_slot and C.clm.mod_slot > 0) and ((C.clm.mod_lvl or 0.0) * (C.clm.mod_amt or 1.0)) or 0.0
C.aud_freq_mul = (1.0 + aud_lvl * (C.clm and C.clm.audio_freq or 0.0)) * (1.0 + mod_lvl * 0.5)
C.dir_rad   = C.pm and C.pm.dir_rad or pipe.dir_rad
C.spr_rad   = (C.pm and C.pm.spread_rad or pipe.spread_rad) * ((pt_tgt == 2) and math_max(0.0, pt_mul) or 1.0)
C.spd       = pipe.speed * (C.pm and C.pm.spd_mult or 1.0) * (1.0 + aud_lvl * (C.clm and C.clm.audio_burst or 0.0)) * (1.0 + mod_lvl * 0.5) * ((pt_tgt == 1) and math_max(0.0, pt_mul) or 1.0)
C.base_sc   = pipe.scale * C.g_scale * (1.0 + aud_lvl * (C.clm and C.clm.audio_sc or 0.0)) * (1.0 + mod_lvl * 0.5) * ((pt_tgt == 4) and math_max(0.05, pt_mul) or 1.0)
C.grav_y    = C.fm and C.fm.grav_y or 240.0
C.wind_x    = C.fm and C.fm.wind_x or 0.0
C.wind_y    = C.fm and C.fm.wind_y or 0.0
C.wind_z    = C.fm and C.fm.wind_z or 0.0
C.curl_str  = C.fm and C.fm.curl_str or 0.0
C.curl_freq = C.fm and C.fm.curl_freq or 0.008
C.swirl_str = C.fm and C.fm.swirl or 0.0
C.drag      = C.fm and C.fm.drag or 0.25
C.fluid_slot = C.fm and C.fm.fluid_slot or 0
C.fluid_gain = C.fm and C.fm.fluid_gain or 1.0
if C.fluid_slot > 0 then
    local fields = _G._AUL2_BUS and _G._AUL2_BUS.fluid_fields
    local ff = raw_type(fields) == "table" and fields[C.fluid_slot]
    if raw_type(ff) == "table" and (not ff.matches or ff:matches(obj)) then
        C.fluid_record = ff
    else
        C.fluid_slot = 0
    end
end
C.sc0       = C.lm and C.lm.sc0 or 1.0
C.sc1       = C.lm and C.lm.sc1 or 0.25
C.sc_curve  = C.lm and C.lm.curve or 0
C.fade_in   = C.lm and C.lm.fade_in or 0.12
C.fade_out  = C.lm and C.lm.fade_out or 0.85
C.two_sided = C.lm and C.lm.two_sided or false
C.back_flip = (C.lm ~= nil) and C.lm.back_flip or true
C.bkr, C.bkg, C.bkb = hex_rgb01(C.lm and C.lm.back_col or 0xf59e0b)
local rot_lfo = (pt_tgt == 3) and pt_mul or 1.0
C.o_mode    = C.om and C.om.mode or 0
C.o_sx      = (C.om and C.om.sx or (140.0 * DEG2RAD)) * rot_lfo
C.o_sy      = (C.om and C.om.sy or (140.0 * DEG2RAD)) * rot_lfo
C.o_sz      = (C.om and C.om.sz or (140.0 * DEG2RAD)) * rot_lfo
C.o_rand    = C.om and C.om.rand_spin or 0.85
C.o_base    = C.om and C.om.base_ang or 0.0
C.o_sway_spd = C.om and C.om.sway_spd or 0.0
C.o_sway_amp = C.om and C.om.sway_amp or 0.0
C.o_acc      = (C.om and C.om.acc or 0.0) * rot_lfo
C.col_mode  = C.clm and C.clm.mode or 0
C.col_mix   = C.clm and C.clm.mix or 0.0
C.col_list  = C.clm and C.clm.col_list or nil
C.on_bounce = C.clm and C.clm.on_bounce or false
C.fx_type   = C.clm and C.clm.fx_type or 0
C.fx_amt    = C.clm and C.clm.fx_amt or 0.0
C.c0r, C.c0g, C.c0b = C.clm and C.clm.c0r or 0.22, C.clm and C.clm.c0g or 0.74, C.clm and C.clm.c0b or 0.97
C.c1r, C.c1g, C.c1b = C.clm and C.clm.c1r or 0.96, C.clm and C.clm.c1g or 0.25, C.clm and C.clm.c1b or 0.37
C.bus_pal = nil
if C.col_mode == 4 and _G._AUL2_BUS.colors then
    local cb = _G._AUL2_BUS.colors[C.clm.bus_ch or 1]
    if raw_type(cb) == "table" and (not cb.matches or cb:matches(obj)) then
        C.bus_pal = (raw_type(cb.palette) == "table" and #cb.palette > 0) and cb.palette or cb.colors
    end
end
C.trail_on  = C.tm and C.tm.trail_on or false
C.trail_n   = C.tm and C.tm.trail_n or 6
C.link_on   = C.tm and C.tm.link_on or false
C.mesh_on   = C.tm and C.tm.mesh_on or false
C.n_buckets = ((C.col_mode ~= 0 or C.fx_type ~= 0 or C.on_bounce) and has_ps) and 6 or 1
C.dyn_col   = (C.cm and C.cm.layer_slot and C.cm.layer_slot > 0) and resolve_dyn_collider(C.cm.layer_slot, C.cm.sph_r) or nil
C.hook_fn   = nil
if C.hook_id > 0 and _G._AUL2_BUS and raw_type(_G._AUL2_BUS.particle_hooks) == "table" then
    local hf = _G._AUL2_BUS.particle_hooks[C.hook_id]
    if raw_type(hf) == "function" then C.hook_fn = hf end
end

-- Parse a numeric transform subset. Never compile or run imported Lua.
-- Programs have bounded arithmetic, no loops, host access or persistent state.
local function animation_program(inline, external, title, slot)
    local controls,declared={},{}
    local function remember(k)
        if not declared[k] then
            assert(#controls<128,"control limit")
            controls[#controls+1],declared[k]=k,true
        end
    end
    local plan = {ops={}, hooks={}, effects={}, defaults={}, jitter={}}
    local aliases = {
        objtime="time", objframe="frame", objtotaltime="totaltime",
        objtotalframe="totalframe", objindex="index", ["math.pi"]="pi",
        ["obj.x"]="ox", ["obj.y"]="oy", ["obj.z"]="oz"
    }
    local writable = {ox=true,oy=true,oz=true,rx=true,ry=true,rz=true,zoom=true,alpha=true,aspect=true}
    local names = {time=true,frame=true,totaltime=true,totalframe=true,index=true,
        framerate=true,pi=true,u=true,vx=true,vy=true,vz=true,w=true,h=true,
        screen_w=true,screen_h=true}
    for k in pairs(writable) do names[k]=true end
    local function key(s)
        if aliases[s] then return aliases[s] end
        return (s:gsub("^obj%.",""):gsub("^objtrack(%d+)$","track%1"):gsub("^objcheck(%d+)$","check%1"))
    end
    local ops = {
        ["+"]={1,function(a,b) return a+b end}, ["-"]={1,function(a,b) return a-b end},
        ["*"]={2,function(a,b) return a*b end}, ["/"]={2,function(a,b) return a/b end},
        ["%"]={2,function(a,b) return a%b end}, ["^"]={4,function(a,b) return a^b end}
    }
    local unary = {sin=math.sin, cos=math.cos, tan=math.tan, abs=math.abs, floor=math.floor,
        ceil=math.ceil, sqrt=math.sqrt, rad=math.rad, deg=math.deg, exp=math.exp}
    local binary = {min=math.min, max=math.max, atan2=math.atan2}
    local budget = 512
    local function expression(src)
        local pos, token = 1
        local function advance()
            budget = budget - 1
            assert(budget>=0,"expression limit")
            pos = src:find("%S",pos)
            if not pos then token="" return end
            token = src:match("^[%a_][%w_%.]*",pos) or src:match("^%d+%.?%d*[Ee][+-]?%d+",pos)
                or src:match("^%d+%.?%d*",pos) or src:match("^%.%d+",pos) or src:sub(pos,pos)
            pos = pos+#token
        end
        local function take(s)
            assert(token==s,"expected "..s)
            advance()
        end
        local function parse(minimum,depth)
            assert(depth<=16,"expression nesting limit")
            local name = token
            assert(name~="","missing operand")
            advance()
            local n, left = tonumber(name)
            if n then
                left=function() return n end
            elseif name=="-" or name=="+" then
                local item=parse(3,depth+1)
                left=name=="-" and function(e) return -item(e) end or item
            elseif name=="(" then
                left=parse(1,depth+1)
                take(")")
            elseif token=="(" then
                advance()
                local fn=(name:gsub("^math%.",""))
                local f=unary[fn] or binary[fn]
                local a=parse(1,depth+1)
                if unary[fn] then
                    left=function(e) return f(a(e)) end
                elseif binary[fn] then
                    take(",")
                    local b=parse(1,depth+1)
                    left=function(e) return f(a(e),b(e)) end
                elseif fn=="rand" or fn=="obj.rand" then
                    take(",")
                    local b=parse(1,depth+1)
                    take(",")
                    local channel=parse(1,depth+1)
                    if token=="," then
                        take(",")
                        local step=parse(1,depth+1)
                        left=function(e)
                            local lo,hi=math_floor(a(e)),math_floor(b(e))
                            return lo+math_floor((hi-lo+1)*e.random(e.seed,math_floor(channel(e)),math_floor(step(e))))
                        end
                    else
                        left=function(e)
                            local lo,hi=a(e),b(e)
                            return lo+(hi-lo)*e.random(e.seed,e.index,math_floor(channel(e)))
                        end
                    end
                else error("unsupported function "..name) end
                take(")")
            else
                local k=key(name)
                if token=="[" then
                    advance()
                    assert(token:match("^%d+$") and #token<=2,"expected literal table index")
                    k=k.."["..token.."]"
                    advance()
                    take("]")
                end
                assert(names[k],"unknown input "..name)
                left=function(e) return e[k] end
            end
            while ops[token] and ops[token][1]>=minimum do
                local op, exponent=ops[token],token=="^"
                advance()
                local l, r=left, parse(op[1]+(exponent and 0 or 1),depth+1)
                left=function(e) return op[2](l(e),r(e)) end
            end
            return left
        end
        advance()
        local value=parse(1,1)
        assert(token=="","trailing tokens")
        return value
    end
    -- A conditional may only skip forward. Reserve slots at parse time
    -- and patch each exit to its own matching end before touching particles.
    local tests={
        ["=="]=function(a,b) return a==b end, ["~="]=function(a,b) return a~=b end,
        [">"]=function(a,b) return a>b end, ["<"]=function(a,b) return a<b end,
        [">="]=function(a,b) return a>=b end, ["<="]=function(a,b) return a<=b end
    }
    local function predicate(condition)
        local l,op,r=condition:match("^(.-)%s*([~=<>]=?)%s*(.+)$")
        if not op then
            local val=expression(condition)
            return function(e) return val(e)~=0 end
        end
        local test=assert(tests[op],"invalid comparison")
        local a,b=expression(l),expression(r)
        return function(e) return test(a(e),b(e)) end
    end
    -- Converted files lose the numbered controls from the original panel.
    -- Restore the defaults for the supported standard wrappers. Inline
    -- assignments such as objtrack1=90 take precedence on every particle.
    if external:match("function%s+particle_anm%s*%(") then
        local defaults={
            ["振り子"]={2,30,0}, ["反復移動"]={20,100,0,0},
            ["弾む"]={20,150,0,0}, ["拡大縮小して登場"]={0.3,300,check=1},
            ["広がって登場"]={0.3,check=0}, ["弾んで登場"]={2,200,4},
            ["起き上がって登場"]={0.6,2}, ["点滅"]={1,50,100,75},
            ["点滅して登場"]={1,1,check=0},
            ["ランダム間隔で落ちながら登場"]={0.5,0.25,200,check=1}
        }
        local args=defaults[title]
        if args then
            for i,v in ipairs(args) do
                local k="track"..(i-1)
                names[k],plan.defaults[k]="var",v
            end
            if args.check then names.check0,plan.defaults.check0="var",args.check end
        end
    end
    -- Numeric motion lines belong to the panel, never to imported scripts.
    local motion_fields={
        emitspread={4,5}, sway={4,7}, jump={5,6}, wander={2,3}, grid={3,4},
        front={1,1}, scalevary={1,2}, alphavary={1,2}, ringvary={1,2},
        scatter={3,9}, orbit={4,12}, active={2,16}, emit={2,16}, mesh={1,12}, stamp={3,9}, uses={1,17}, positional={1,1}, refine={1,1}, maskgrid={4,6}, activity={1,3},
        vary={1,14}, tune={1,10}, dual={4,4}, launchz={3,3}, fxsync={1,11}, fxlink={1,11}, scattertime={2,9}, scatterplane={1,4}, frequency={1,2}, tinttime={3,8}, gravity={2,3}
    }
    local section,branches,code=1,{},plan.ops
    local function statement(line,from_panel)
        local directive,id=line:match("^(%a+)%s+(%d+)$")
        assert(#code<128,"statement limit")
        local cond=line:match("^if%s*%((.*)%)%s*then$") or line:match("^if%s+(.+)%s+then$")
        local elif=line:match("^elseif%s*%((.*)%)%s*then$") or line:match("^elseif%s+(.+)%s+then$")
        if cond then
            assert(#branches<8,"condition nesting limit")
            local ins={test=predicate(cond)}
            code[#code+1]=ins
            branches[#branches+1]={pending=ins}
            return
        elseif elif or line=="else" then
            local branch=branches[#branches]
            assert(branch and branch.pending,"unexpected else")
            local exit={}
            code[#code+1]=exit
            branch[#branch+1]=exit
            branch.pending.fail=#code+1
            branch.pending=nil
            if elif then
                branch.pending={test=predicate(elif)}
                code[#code+1]=branch.pending
            end
            return
        elseif line=="end" then
            local branch=table.remove(branches)
            assert(branch,"unexpected end")
            if branch.pending then branch.pending.fail=#code+1 end
            for _,exit in ipairs(branch) do exit.jump=#code+1 end
            return
        elseif line=="return" then
            code[#code+1]={jump=math.huge}
            return
        end
        -- Randomise imported tracks after inline overrides and before the file.
        if from_panel and directive=="range" then
            -- Manual 20: a scalar skips just this stage for collision/trail
            -- refinement. It is still evaluated for the visible particle.
            local ordinal=tonumber(id)
            assert(#branches==0 and ordinal>=1 and ordinal<=16,"expected range 1..16")
            plan.skip_refine=plan.skip_refine or {}
            plan.skip_refine[ordinal]=true
            return
        end
        if from_panel and line:match("^range%s+") then
            local slot,item,sub,lo,hi=line:match("^range%s+(%d+)%s+(%d+)%s+(%d+)%s+([%+%-%.%deE]+)%s+([%+%-%.%deE]+)$")
            if sub then
                sub=tonumber(sub)
                assert(sub>=1 and sub<=64,"invalid range component")
            else
                slot,item,lo,hi=line:match("^range%s+(%d+)%s+(%d+)%s+([%+%-%.%deE]+)%s+([%+%-%.%deE]+)$")
            end
            slot,item,lo,hi=tonumber(slot),tonumber(item),tonumber(lo),tonumber(hi)
            plan.ranges=plan.ranges or {}
            assert(#branches==0 and #plan.ranges<16 and slot and slot>=1 and slot<=999 and item and item>=1 and item<=64
                and lo and hi and lo>=-1e6 and lo<=hi and hi<=1e6,"expected range slot item min max")
            plan.ranges[#plan.ranges+1]={slot,item,lo,hi,component=sub}
            return
        end
        if from_panel and line:match("^jitter%s+") then
            local k,lo,hi=line:match("^jitter%s+(%d+)%s+([%+%-%.%d]+)%s+([%+%-%.%d]+)$")
            k,lo,hi=tonumber(k),tonumber(lo),tonumber(hi)
            assert(#branches==0 and k and k<=15 and lo and hi and lo>=-1e6 and lo<=hi and hi<=1e6,"expected jitter 0..15 min max")
            plan.jitter[k]={lo,hi}
            names["track"..k]="var"
            return
        end
        if from_panel then
            local name,args=line:match("^(%a+)%s+(.+)$")
            local limits=motion_fields[name]
            if limits then
                local values={}
                for value in args:gmatch("%S+") do
                    local j=#values+1
                    if name=="scatter" and (j==6 or j==7) then
                        if value=="-" then
                            values[j==6 and "keep_speed" or "keep_accel"]=true
                            value="0"
                        elseif value:sub(-1)=="%" then
                            values[j==6 and "vary_speed" or "vary_accel"]=true
                            value=value:sub(1,-2)
                        end
                    elseif name=="scatterplane" and j<=2 and value=="r" then
                        values[j==1 and "yaw" or "roll"]=true
                        value="0"
                    end
                    local n=tonumber(value)
                    assert(n and n>=-16777215 and n<=16777215 and #values<limits[2],"invalid "..name)
                    values[#values+1]=n
                end
                assert(#branches==0 and #values>=limits[1],"invalid "..name)
                if name=="scatterplane" then
                    -- A single angle denotes vertical rotation. A lone r
                    -- randomises both angles, once per emission batch.
                    if #values==1 then
                        values[2],values[1],values.roll=values[1],0,values.yaw
                    end
                    if values.yaw then values[3]=1 end
                    if values.roll then values[4]=1 end
                end
                if name=="uses" or name=="positional" or name=="refine" or name=="front" then
                    for _,v in ipairs(values) do assert(v==0 or v==1,"expected 0 or 1") end
                end
                if name=="active" or name=="emit" then
                    assert(#values%2==0,"expected pairs of start/end times")
                    for i=1,#values,2 do
                        assert(values[i]>=(values[i-1] or 0) and values[i+1]>values[i],"overlapping time windows")
                    end
                end
                plan.motion=plan.motion or {}
                plan.motion[name]=values
                return
            end
        end
        if from_panel and directive then
            assert(#branches==0,"directives must be top level")
            id=tonumber(id)
            if directive=="relative" then
                assert(id==0 or id==1,"expected relative 0 or 1")
                plan.relative=id
                return
            end
            assert(id>=1 and id<=999,"invalid ID")
            if directive=="source" then plan.source=id return end
            if directive=="section" then section=id return end
            local list=directive=="effect" and plan.effects or directive=="hook" and plan.hooks
            assert(list and #list<(directive=="effect" and 10 or 8),"invalid callback directive or too many callbacks")
            list[#list+1]=id
            return
        end
        local first,second,argument=line:match("^([%a_][%w_]*)%s*,%s*([%a_][%w_]*)%s*=%s*math%.modf%((.*)%)$")
        if first then
            local f=expression(argument)
            for _,name in ipairs({first,second}) do
                assert(not names[name] or names[name]=="var","reserved name")
                names[name]="var"
            end
            code[#code+1]={first,f,second}
            return
        end
        local lhs,rhs=line:match("^([%a_][%w_%.]*)%s*=%s*(.+)$")
        assert(lhs,"expected a numeric assignment")
        local k=key(lhs)
        assert(writable[k] or (not lhs:find("%.") and not (names[k] and names[k]~="var")),
            "unsupported target "..lhs)
        local f=expression(rhs)
        if not writable[k] then names[k]="var" end
        code[#code+1]={k,f}
    end
    local function values(name,raw)
        local list=raw:match("^%s*{(.-)}%s*$")
        local index=0
        for field in ((list or raw)..","):gmatch("(.-),") do
            index=index+1
            local val=tonumber(field)
            local k=list and name.."["..index.."]" or name
            assert(index<=64 and (list or index==1) and val and math.abs(val)<=1e12 and
                (not names[k] or names[k]=="var"),"invalid numeric default")
            remember(k)
            names[k],plan.defaults[k]="var",val
        end
    end
    local function read(src,from_panel)
        assert(#src<=32768,"animation too large")
        local part,wrapper=0,false
        for line in src:gsub("^\239\187\191",""):gmatch("[^\r\n]+") do
            if line:find("^%s*@") then
                part=part+1
            elseif part==0 or part==section then
                local track,spec=line:match("^%s*%-%-track@?([%w_]+):(.*)")
                local check,setting=line:match("^%s*%-%-check@?([%w_]+):(.*)")
                local name,raw=line:match("^%s*%-%-value@([%w_]+):[^,]*,(.*)")
                local dialog=line:match("^%s*%-%-dialog:(.*)")
                if name then
                    values(name,raw)
                elseif dialog then
                    for field in dialog:gmatch("[^;]+") do
                        local k,val=field:match("^[^,]*,%s*local%s+([%w_]+)%s*=%s*(.+)$")
                        assert(k,"expected numeric dialog default")
                        values(k,val)
                    end
                elseif track or check then
                    local name=tonumber(track or check) and (track and "track"..track or "check"..check) or track or check
                    local val=tonumber(track and spec:match("^[^,]*,[^,]*,[^,]*,([^,]+)") or
                        (setting or ""):match("^[^,]*,([^,]+)"))
                    assert(val and (not names[name] or names[name]=="var"),"invalid track")
                    remember(name)
                    plan.defaults[name]=val
                    names[name]="var"
                else
                    line=line:gsub("%-%-.*$",""):match("^%s*(.-)%s*$")
                    if not from_panel and line:match("^function%s+particle_anm%([%w_,%s]*%)$") then
                        assert(not wrapper,"nested functions")
                        wrapper=true
                    elseif wrapper and #branches==0 and line=="end" then
                        wrapper=false
                    else
                        for item in line:gmatch("[^;]+") do
                            local s=item:match("^%s*(.-)%s*$"):gsub("^local%s+","")
                            if s~="" then statement(s,from_panel) end
                        end
                    end
                end
            end
        end
        assert(#branches==0 and not wrapper and (section==1 or section<=part or from_panel),"missing function end or section")
    end
    read(inline,true)
    if next(plan.jitter) or plan.ranges then code[#code+1]={jitter=true} end
    read(external,false)
    if plan.ranges then
        local keys={}
        for _,prefix in ipairs({"track","check"}) do
            for j=0,63 do
                local name=prefix..j
                if names[name] then keys[#keys+1]=name end
            end
        end
        for _,name in ipairs(controls) do
            if not name:match("^track%d+$") and not name:match("^check%d+$") then keys[#keys+1]=name end
        end
        -- Both V1 range formats count each list as a single dialog item.
        -- Only the five-number form targets one of its components.
        local grouped={}
        for _,name in ipairs(keys) do
            local base=name:match("^(.-)%[%d+%]$") or name
            if grouped[#grouped]~=base then grouped[#grouped+1]=base end
        end
        for _,range in ipairs(plan.ranges) do
            if range[1]==(slot or section) then
                if range.component then
                    local root=grouped[range[2]]
                    local field=root and (root.."["..range.component.."]")
                    if field and names[field] then range.key=field end
                else
                    local root=grouped[range[2]]
                    -- Older Aul2Box expressions can still address a flat component.
                    range.key=(root and names[root] and root) or keys[range[2]] or ("track"..(range[2]-1))
                end
            end
        end
    end
    return plan
end

local function builtin_effect(id)
    -- Registered callbacks can override the presets without evaluating file contents as Lua.
    if id==901 then return function(o,c)
        o.rz=(o.rz or 0)+(c.params[1] or 180)*c.time+(c.params[2] or 0)
    end end
    if id==902 then return function(o,c)
        local amp=(c.params[1] or 35)*.01
        local rate=c.params[2] or 1
        o.zoom=(o.zoom or 1)*math_max(.001,1+amp*math_sin(TWO_PI*rate*c.time))
    end end
    if id==903 then return function(o,c)
        local dx,dy=c.params[1] or 12,c.params[2] or 0
        local alpha=sat01((c.params[3] or 40)*.01)
        c.draw(-dx,-dy,0,1,alpha)
    end end
end

local function animation_config()
    C.extra=math_floor(safe_clamp(po_extra,0,28,0))
    local cmode=C.custom_mode or 0
    local raw_inline=raw_type(po_stack)=="string" and po_stack or ""
    local raw_path=raw_type(po_anim)=="string" and po_anim or ""
    local inline=(cmode==0 or cmode==8) and raw_inline or ""
    local path=(cmode==0 or cmode==7) and raw_path or ""
    if C.extra>=5 then
        local preset={
            [5]="grid 12 20 15 1",
            [6]="emitspread 150 80 60 10 101",
            [7]="sway 80 0 30 180 1",
            [8]="jump 0 -100 0 60 18 50",
            [9]="scatter 600 175 90 0 1 340",
            [10]="orbit 120 0 0 120 0 320",
            [11]="active 0 0.5 1 1.8 2 99999",
            [12]="mesh 1 12000 20 1",
            [13]="vary 0 0 0 0 0 0 0 0 50 30 20 10 2 1; tune 25 60 -100 -200 -90 -40 0 0 0 -360",
            [14]="dual 0 60 20 45",
            [15]="emit 0 0.9 1.7 3.4 4 99999",
            [16]="source 1", [17]="source 2", [18]="source 3", [19]="source 4", [20]="source 5",
            [21]="maskgrid 0 16 16 0", [22]="maskgrid 0 16 16 1",
            [23]="dual 0 60 20 45\ngrid 12 20 15 1",
            [24]="stamp 0 2 5 0 100 16711680",
            [25]="source 6; src1=24; src2=6; figure1=0; figure2=2; color1=16767488; color2=32767",
            [26]="source 7; src1=24; arg1=1",
            [27]="effect 901; range 1 1 -240 240",
            [28]="effect 902; effect 903; range 1 1 20 50; range 2 1 8 30",

        }
        inline=preset[C.extra].."\n"..inline
        C.extra=0
    end
    -- The old output panel can also carry the original tuples directly.
    -- Two-element rows keep their existing ctx.random channel semantics.
    if raw_type(po_ranges)=="table" then
        for i=1,16 do
            local r=po_ranges[i]
            if raw_type(r)=="number" and r>=1 and r<=16 and r%1==0 then
                inline=inline.."\nrange "..r
            elseif raw_type(r)=="table" and (#r==4 or #r==5) then
                local slot,item,sub,lo,hi=r[1],r[2],#r==5 and r[3] or 1,r[#r-1],r[#r]
                local function index(x,max)
                    return raw_type(x)=="number" and x>=1 and x<=max and x%1==0
                end
                if index(slot,999) and index(item,64) and index(sub,64)
                    and raw_type(lo)=="number" and raw_type(hi)=="number" and lo>=-1e6 and lo<=hi and hi<=1e6 then
                    inline=inline.."\nrange "..table.concat(r," ")
                end
            end
        end
    end
    if inline=="" and path=="" then return end
    local cache=_G._AUL2_BUS
    local function warn(msg)
        if cache.particle_animation_warning~=msg and raw_type(debug_print)=="function" then
            pcall(debug_print,"Aul2Box particle animation: "..msg)
        end
        cache.particle_animation_warning=msg
    end
    -- Additional files use the native local transform reader exclusively.
    -- A separate program per slot keeps defaults and local variables private.
    local programs=cache.particle_animation_slots or {}
    cache.particle_animation_slots=programs
    local extra,lines={},{}
    if #inline>32768 then warn("animation too large") return end
    for line in inline:gmatch("[^\r\n]+") do
        local section,file=line:match("^%s*append%s+(%d+)%s*(.-)%s*$")
        if section then
            if #extra>=15 or tonumber(section)<1 or tonumber(section)>999 then
                warn("expected append 1..999 [file], up to 15 extra animations")
                return
            end
            extra[#extra+1]={section,file~="" and file or path}
        else
            lines[#lines+1]=line
        end
    end
    local function compile(ordinal,path,inline)
        local slot=#extra>0 and ordinal or nil
        local data=""
        if path~="" then
            -- Script Control may have no io library. Import only numerical
            -- transform data via the installed module, including Unicode paths.
            local ok,v=pcall(function()
                local gfx=obj.module("GfxCore_GPU")
                return gfx.particle_animation(path)
            end)
            if ok and raw_type(v)=="string" and #v>0 and #v<=32768 then
                data=v
            elseif ordinal==1 and io and raw_type(io.open)=="function" then
                ok,v=pcall(function()
                    local f=io.open(path,"rb")
                    if not f then return end
                    local read_ok,bytes=pcall(f.read,f,32769)
                    f:close()
                    if read_ok and bytes and #bytes<=32768 then return bytes end
                end)
                if ok and v then data=v end
            end
            if data=="" then warn("cannot import animation or file exceeds 32 KiB") end
        end
        local title=path:match("([^/\\]+)@標準%.txt$") or ""
        -- Legacy wrappers requiring draw calls use matching built-in renderers.
        if path:match("格子マスク%.txt$") then title="格子マスク" end
        local entry=programs[ordinal]
        if not entry or entry.slot~=slot or entry.inline~=inline or entry.data~=data or entry.title~=title then
            local ok,result=pcall(animation_program,inline,data,title,slot)
            if not ok then
                local fallback=data:match("function%s+particle_anm%s*%(") and ({
                    ["震える"]=1, ["画面外から登場"]=5, ["ランダム方向から登場"]=6,
                    ["何処からともなく登場"]=12, ["砕け散る"]=14, ["リール回転"]=16,
                    ["万華鏡"]=17, ["格子マスク"]=18
                })[title]
                if fallback and ordinal==1 then
                    warn(title.." -> built-in child animation "..fallback)
                    ok,result=pcall(animation_program,inline,"",nil,slot)
                    if ok then result.fallback=fallback end
                else
                    warn(tostring(result))
                    if data~="" and inline~="" then ok,result=pcall(animation_program,inline,"",nil,slot) end
                end
            end
            entry={slot=slot,inline=inline,data=data,title=title,plan=ok and result or nil}
            programs[ordinal]=entry
        end
        return entry.plan
    end
    C.plan=compile(1,path,table.concat(lines,"\n"))
    C.chain=nil
    if C.plan and #extra>0 then
        local ranges={}
        for _,r in ipairs(C.plan.ranges or {}) do
            ranges[#ranges+1]="range "..(r.component and table.concat({r[1],r[2],r.component,r[3],r[4]}," ") or table.concat(r," ",1,4))
        end
        C.chain={}
        for j,row in ipairs(extra) do
            local plan=compile(j+1,row[2],"section "..row[1].."\n"..table.concat(ranges,"\n"))
            if plan and #plan.ops>0 then
                plan.ordinal=j+1
                C.chain[#C.chain+1]=plan
            end
        end
    end
    if C.plan then
        if C.plan.fallback and C.sub_anim==0 then C.sub_anim=C.plan.fallback end
        if C.plan.source then
            C.source_id=C.plan.source
            if C.source_id>7 and not (B and B.particle_sources and B.particle_sources[C.source_id]) then
                warn("unregistered source "..C.source_id)
            end
        end
        if C.plan.relative~=nil then C.relative=C.plan.relative end
        for _,id in ipairs(C.plan.hooks) do
            local fn=cache.particle_hooks and cache.particle_hooks[id]
            if raw_type(fn)=="function" then C.hooks[#C.hooks+1]=fn else warn("unregistered hook "..id) end
        end
        for _,id in ipairs(C.plan.effects) do
            local fn=(B and B.particle_effects and B.particle_effects[id]) or builtin_effect(id)
            if raw_type(fn)=="function" then C.effects[#C.effects+1]=fn else warn("unregistered effect "..id) end
        end
    end
end

local function play_animation(plan,e,it)
    for k,v in pairs(plan.defaults) do e[k]=v end
    local code,pc=plan.ops,1
    while pc<=#code do
        local op=code[pc]
        if op.jitter then
            local sync=C.plan.motion and C.plan.motion.fxsync
            local synced=sync and (#sync==1 and sync[1] or sync[plan.ordinal or 1])==1
            local id=synced and math_floor((it.id-1)/C.burst_n)+1 or it.id
            for channel,range in pairs(plan.jitter) do
                local k="track"..channel
                local delta=range[1]+(range[2]-range[1])*e.random(C.sd,id,channel+1)
                e[k]=(e[k] or 0)+delta
            end
            if plan.ranges then
                for idx,range in ipairs(plan.ranges) do
                    if range.key then
                        local v=range[3]+(range[4]-range[3])*e.random(C.sd,id,100+idx)
                        e[range.key]=range.key:match("^check") and math_floor(v+.5) or v
                    end
                end
            end
            pc=pc+1
        elseif op.test then
            pc=op.test(e) and pc+1 or op.fail
        elseif op.jump then
            pc=op.jump
        else
            local value=op[2](e)
            if not (value>=-1e12 and value<=1e12) then return false end
            if op[3] then
                e[op[1]],e[op[3]]=math.modf(value)
            else
                e[op[1]]=value
            end
            pc=pc+1
        end
    end
    return true
end

local function animate_item(it,refining)
    local skip=refining and C.plan and C.plan.skip_refine
    local age, duration=it.age,it.duration
    local fps=pipe.fps or 30
    local e={ox=0,oy=0,oz=0,rx=0,ry=0,rz=0,zoom=1,alpha=1,aspect=0,time=age,totaltime=duration,
        screen_w=C.scr_w,screen_h=C.scr_h,
        frame=math_floor(age*fps+0.5),totalframe=math_floor(duration*fps+0.5),index=it.id-1,
        framerate=fps,pi=math_pi,u=it.age_u,vx=it.vx,vy=it.vy,vz=it.vz,w=C.w,h=C.h,
        random=B and B.rand01,seed=C.sd}
    local phase=age*TWO_PI
    if C.extra==1 then
        e.ox,e.oy=32*math_cos(phase),32*math_sin(phase)
    elseif C.extra==2 then
        e.zoom=1+0.35*math_sin(phase)
    elseif C.extra==3 then
        e.rz=45*math_sin(phase)
    elseif C.extra==4 then
        local r=20+60*e.u
        e.ox,e.oy,e.oz=r*math_cos(phase),-120*e.u,r*math_sin(phase)
    end
    local cm=C.custom_mode or 0
    if cm>=1 and cm<=6 then
        local pid_ph=(it.id*GOLDEN_ANG)%TWO_PI
        local pid_var=0.85+0.30*(math_abs(math_sin(it.id*12.9898+(C.sd or 0)*0.017))%1.0)
        if cm==1 then
            local w=math_sin(age*1.6*TWO_PI*pid_var+pid_ph)
            e.zoom=e.zoom*(1.0+0.32*w)
            e.alpha=e.alpha*(0.85+0.15*w)
        elseif cm==2 then
            local ph1=age*0.85*TWO_PI*pid_var+pid_ph
            local ph2=age*0.55*TWO_PI*pid_var+pid_ph*1.7
            e.ox=e.ox+18.0*math_sin(ph2)
            e.oy=e.oy+28.0*math_sin(ph1)
            e.oz=e.oz+16.0*math_cos(ph2)
            e.rz=e.rz+8.0*math_cos(ph1)
        elseif cm==3 then
            local tw=0.5+0.5*math_sin(age*3.2*TWO_PI*pid_var+pid_ph)
            local tw2=0.5+0.5*math_cos(age*1.9*TWO_PI+pid_ph*2.3)
            e.alpha=e.alpha*(0.18+0.82*(tw*tw*(0.7+0.3*tw2)))
            e.zoom=e.zoom*(0.92+0.16*tw)
        elseif cm==4 then
            local sp=age*1.4*TWO_PI*pid_var+pid_ph
            local rad=18.0+48.0*e.u
            e.ox=e.ox+rad*math_cos(sp)
            e.oy=e.oy-24.0*e.u+rad*0.35*math_sin(sp*0.5)
            e.oz=e.oz+rad*math_sin(sp)
            e.rz=e.rz+age*240.0*pid_var
            e.ry=e.ry+age*120.0*((it.id%2==0) and 1.0 or -1.0)
        elseif cm==5 then
            local cyc=(age*1.5*pid_var+it.id*0.381966)%1.0
            local hop=math_abs(math_sin(cyc*math_pi))
            local damp=1.0-0.35*e.u
            e.oy=e.oy-54.0*hop*damp
            local sq=(hop<0.2) and (1.0-hop*5.0) or 0.0
            e.zoom=e.zoom*(1.0+0.18*sq-0.06*hop)
            e.aspect=e.aspect-0.22*sq+0.08*hop
        else
            local step_t=math_floor(age*18.0+(it.id%7)*0.14)
            local h1=math_sin(step_t*127.1+it.id*311.7+(C.sd or 0)*19.3)*43758.5453123; h1=h1-math_floor(h1)
            local h2=math_sin(step_t*269.5+it.id*183.3+(C.sd or 0)*37.1)*43758.5453123; h2=h2-math_floor(h2)
            local h3=math_sin(step_t*419.2+it.id*97.7+(C.sd or 0)*53.7)*43758.5453123; h3=h3-math_floor(h3)
            local burst=(h3>0.68) and 1.0 or 0.22
            e.ox=e.ox+(h1*2.0-1.0)*42.0*burst
            e.oy=e.oy+(h2*2.0-1.0)*16.0*burst
            e.rz=e.rz+(h3*2.0-1.0)*18.0*burst
            if h3>0.86 then e.alpha=e.alpha*0.45; e.aspect=e.aspect+(h1>0.5 and 0.25 or -0.25) end
        end
    end
    if C.plan and not (skip and skip[1]) and not play_animation(C.plan,e,it) then return end
    if C.chain then
        for _,plan in ipairs(C.chain) do
            if not (skip and skip[plan.ordinal]) then
                local slot={ox=e.ox,oy=e.oy,oz=e.oz,rx=e.rx,ry=e.ry,rz=e.rz,
                    zoom=e.zoom,alpha=e.alpha,aspect=e.aspect,time=e.time,totaltime=e.totaltime,
                    screen_w=e.screen_w,screen_h=e.screen_h,frame=e.frame,totalframe=e.totalframe,
                    index=e.index,framerate=e.framerate,pi=e.pi,u=e.u,vx=e.vx,vy=e.vy,vz=e.vz,
                    w=e.w,h=e.h,random=e.random,seed=e.seed}
                if play_animation(plan,slot,it) then
                    e.ox,e.oy,e.oz,e.rx,e.ry,e.rz=slot.ox,slot.oy,slot.oz,slot.rx,slot.ry,slot.rz
                    e.zoom,e.alpha,e.aspect=slot.zoom,slot.alpha,slot.aspect
                end
            end
        end
    end
    if (C.source_id or 0)>0 or #C.effects>0 then it.inputs=e end
    it.x,it.y,it.z=safe_clamp(it.x+e.ox,-1e6,1e6,it.x),
        safe_clamp(it.y+e.oy,-1e6,1e6,it.y),safe_clamp(it.z+e.oz,-1e6,1e6,it.z)
    it.sc,it.a=safe_clamp(it.sc*e.zoom,0,100,it.sc),sat01(it.a*e.alpha)
    if e.aspect~=0 then it.aspect=safe_clamp(e.aspect,-1,1,0) end
    if e.rx~=0 or e.ry~=0 or e.rz~=0 then
        it.rx,it.ry,it.rz=it.rx+e.rx*DEG2RAD,it.ry+e.ry*DEG2RAD,it.rz+e.rz*DEG2RAD
        it.qw,it.qx,it.qy,it.qz=quat_from_euler_b(it.rx,it.ry,it.rz)
        it.roll=it.rz
    end
end

C.hooks,C.effects={},{}
C.source_id,C.relative=po_custom_id,po_relative
if C.hook_fn then C.hooks[1]=C.hook_fn end
animation_config()


-- Absolute indices and age make the same motion reproducible on a seek.
local function motion_rand(id,salt)
    -- PCG returns the old state before applying the stream increment.
    -- Mix the channel into the seed so one-shot draws are independent.
    return pcg_f(pcg_new(C.sd+id*7919+salt*104729,salt*97+13))*2-1
end

-- Manual 09 uses positive percentages and negative, absolute widths.
local function variation_width(base,v)
    if not v then return 0 end
    return v<0 and -v or math_abs(base)*v*.01
end

-- A scalar varies the two endpoints together. An explicit pair draws
-- independently even if the two widths are equal (manual 09).
local function vary_endpoints(d,first,last,id,salt)
    local r=motion_rand(id,salt)
    local s=d[2] and motion_rand(id,salt+1) or r
    return first+variation_width(first,d[1])*r,last+variation_width(last,d[2] or d[1])*s
end

-- Manual 01 counts groups per ten seconds. A seeded period keeps
-- late seeks bounded without replaying the entire emission history.
local function emission_clock(d)
    local freq=math_min(d[1],50000)
    local width=variation_width(freq,d[2])
    local n=width==0 and 1 or 256
    local clock={[0]=0}
    for k=1,n do
        clock[k]=clock[k-1]+10/math_max(.01,freq+width*motion_rand(k,105))
    end
    local period=clock[n]
    local function birth(i)
        return math_floor(i/n)*period+clock[i%n]
    end
    local function group(t)
        if t<0 then return -1 end
        local first=math_floor(t/period)*n
        local hi=first+n+1
        while hi>first+1 do
            local mid=math_floor((first+hi)*.5)
            if birth(mid)<=t then first=mid else hi=mid end
        end
        return first
    end
    return birth,group
end

local function tint_progress(d,id,t)
    local function ms(k)
        local v=d[k] or 0
        return math_max(0,v+variation_width(v,d[4+k])*motion_rand(id,110+k))
    end
    local start,fade,hold,finish=ms(1),ms(2),ms(3),ms(4)
    if finish>0 then t=math_min(t,finish) end
    if t<start then return 0 end
    local period=fade+hold
    if period<=0 then return 1 end
    local step=math_floor((t-start)/period)
    local u=fade>0 and sat01((t-start-step*period)/fade) or 1
    return step%2==0 and u or 1-u
end

local function window_age(windows,t)
    local elapsed=0
    for j=1,#windows,2 do
        if t<windows[j] then break end
        elapsed=elapsed+math_min(t,windows[j+1])-windows[j]
    end
    return elapsed
end

local function emitting(windows,t)
    for j=1,#windows,2 do
        if t>=windows[j] and t<windows[j+1] then return true end
    end
    return false
end

local function drift(d,i,x,y,z)
    local k=(i-1)/math_max(1,math_floor(d[4]))
    local a=math_floor(k)
    local t=k-a
    t=t+(smoothstep01(t)-t)*sat01((d[5] or 0)/101)
    local function offset(j)
        return d[j]*(motion_rand(a,20+j)*(1-t)+motion_rand(a+1,20+j)*t)
    end
    return x+offset(1),y+offset(2),z+offset(3)
end

local function on_grid(d,x,y,z)
    local function snap(q,s)
        return math_abs(s)>1e-6 and math_floor(q/s+0.5)*s or q
    end
    if d[4]~=1 then return snap(x,d[1]),snap(y,d[2]),snap(z,d[3]) end
    local r=math_sqrt(x*x+y*y)
    local rho=snap(math_sqrt(r*r+z*z),d[1])
    local a=snap(math_atan2(y,x),d[2]*DEG2RAD)
    -- The polar step measures inclination from +Z, not elevation from XY.
    local b=snap(math_atan2(r,z),d[3]*DEG2RAD)
    return rho*math_cos(a)*math_sin(b),rho*math_sin(a)*math_sin(b),rho*math_cos(b)
end

local function movement(m,p,x,y,z,t)
    local id=p.i
    if m.orbit then
        local d=m.orbit
        local cx,cy,cz=d[1],d[2],d[3]
        if d[10]==1 then cx,cy,cz=p.ox,p.oy,p.oz
        elseif d[10]==2 then
            cx,cy,cz=cx*motion_rand(id,8),cy*motion_rand(id,9),cz*motion_rand(id,10)
        end
        local dx,dy,dz=x-cx,y-cy,z-cz
        local tilt=(d[7] or 0)*DEG2RAD
        local c,s=math_cos(tilt),math_sin(tilt)
        dy,dz=dy*c+dz*s,dz*c-dy*s
        local speed=d[4]+(d[9] or 0)*motion_rand(id,5)
        local acceleration=d[8] or 0
        local span=t
        if d[11]==1 and speed*acceleration<0 then span=math_min(t,-speed/acceleration) end
        local a=math_atan2(dy,dx)+(speed+0.5*acceleration*span)*span*DEG2RAD
        local r=math_sqrt(dx*dx+dy*dy)+(d[5] or 0)*t
        if d[6] and d[6]>0 then r=math_min(r,d[6]) end
        if d[12]~=1 then r=math_max(0,r) end
        dx,dy=r*math_cos(a),r*math_sin(a)
        x,y,z=cx+dx,cy+dy*c-dz*s,cz+dy*s+dz*c
    end
    if m.sway then
        local d=m.sway
        local rate=d[4]+variation_width(d[4],d[6])*motion_rand(id,6)
        local amp=math_sin(rate*t*DEG2RAD)
        local r=motion_rand(id,7)
        local dx=d[1]+variation_width(d[1],d[7])*r
        local dy=d[2]+variation_width(d[2],d[7])*r
        local dz=d[3]+variation_width(d[3],d[7])*r
        if d[5]==1 then
            local theta=math_atan2(p.vy,p.vx)
            local phi=math_atan2(p.vz,math_sqrt(p.vx*p.vx+p.vy*p.vy))
            dy,dz=dy*math_cos(phi)-dz*math_sin(phi),dy*math_sin(phi)+dz*math_cos(phi)
            dx,dy=dy*math_cos(theta)-dx*math_sin(theta),dy*math_sin(theta)+dx*math_cos(theta)
        end
        x,y,z=x+dx*amp,y+dy*amp,z+dz*amp
    end

    local function irregular(prob,frames,salt)
        local q=t*(pipe.fps or 30)/math_max(1,frames)
        local window=math_floor(q)
        return motion_rand(id,salt+window)*50+50<prob,q-window,window
    end
    if m.jump then
        local d=m.jump
        local ok,u=irregular(d[4],d[5],300)
        if ok then
            local b=math_sin(math_pi*math_min(1,u*(d[6] or 50)*0.02))
            x,y,z=x+b*d[1],y+b*d[2],z+b*d[3]
        end
    end
    if m.wander then
        local d=m.wander
        local ok,u,k=irregular(d[1],d[2],600)
        if ok then
            local b=(d[3] or 100)*math_sin(math_pi*u)
            x,y,z=x+b*motion_rand(id,k*3+400),y+b*motion_rand(id,k*3+401),z+b*motion_rand(id,k*3+402)
        end
    end
    if m.grid then return on_grid(m.grid,x,y,z) end
    return x,y,z
end

local function scatter_times(m,p)
    local d,opts=m.scatter,m.scattertime
    local batch=math_floor((p.i-1)/C.burst_n)+1
    local start,stop=d[1],d[4] or 0
    if opts then
        local s=opts[5]==1 and batch or p.i
        if start>0 then start=start+variation_width(start,opts[3])*motion_rand(opts[6]==1 and p.i or s,94) end
        if stop>0 then stop=stop+variation_width(stop,opts[4])*motion_rand(opts[7]==1 and p.i or s,95) end
        local delay=opts[2]+variation_width(opts[2],opts[8])*motion_rand(s,96)
        if opts[2]>0 and delay>0 then
            if opts[1]==1 then
                if d[8]==1 then p.delay_stop=delay*.001;stop=0
                elseif start>0 then stop=start+delay end
            elseif opts[1]==2 and d[8]~=1 and stop>0 then start=stop+delay end
        end
    end
    -- A zero time disables timed dispersion. Collision triggers are separate.
    p.scatter_at=start>0 and start*.001 or math.huge
    p.stop_at=math_max(0,stop*.001)
end

local function scatter(d,p,vx,vy,vz,cur_t)
    if not p.dispersed and ((d[8]==1 and p.bounced) or (d[8]~=1 and cur_t>=p.scatter_at)) then
        p.dispersed=true
        if d[8]==1 then p.scatter_at=p.b_age or cur_t end
        if p.delay_stop then p.stop_at=p.scatter_at+p.delay_stop end
        local n=C.burst_n
        local phase=(d[5]==1 and n>1) and ((p.i-1)%n)/(n-1) or p.spread_xy or p.u4
        local a=math_atan2(vy,vx)
        local b=math_atan2(vz,math_sqrt(vx*vx+vy*vy))
        local da=(phase-0.5)*d[2]*DEG2RAD
        local db=((p.spread_z or p.u5)-0.5)*d[3]*DEG2RAD
        local v=math_sqrt(vx*vx+vy*vy+vz*vz)
        if d.vary_speed then
            v=v+variation_width(v,d[6])*motion_rand(p.i,117)
        elseif d[6] and not d.keep_speed then v=d[6] end
        if d.vary_accel then
            local accel=p.accel or C.accel
            p.accel=accel+variation_width(accel,d[7])*motion_rand(p.i,118)
        elseif d[7] and not d.keep_accel then p.accel=d[7] end
        local plane=C.plan.motion.scatterplane
        if plane then
            local group=math_floor((p.i-1)/n)+1
            local yaw=plane[3]==1 and motion_rand(group,109)*math_pi or plane[1]*DEG2RAD
            local roll=plane[4]==1 and motion_rand(group,110)*math_pi or plane[2]*DEG2RAD
            local x,y,z=v*math_cos(da)*math_cos(db),v*math_sin(da)*math_cos(db),v*math_sin(db)
            y,z=y*math_cos(roll)-z*math_sin(roll),y*math_sin(roll)+z*math_cos(roll)
            x,z=x*math_cos(b)-z*math_sin(b),x*math_sin(b)+z*math_cos(b)
            vx,vy,vz=x*math_cos(a+yaw)-y*math_sin(a+yaw),x*math_sin(a+yaw)+y*math_cos(a+yaw),z
        else
            a,b=a+da,b+db
            vx,vy,vz=v*math_cos(a)*math_cos(b),v*math_sin(a)*math_cos(b),v*math_sin(b)
        end
    end
    if not p.halted and p.stop_at>0 and cur_t>=p.stop_at then
        p.halted=true
        return 0,0,0
    end
    return vx,vy,vz
end

-- A layer mask can be sampled without opening its files. The saved source
-- must be restored before animations read or draw the current particle.
local function mask_grid(d,first,last)
    local layer=math_floor(d[1])
    if layer==obj.layer then layer=0 end
    local saved="cache:aul2_maskgrid_"..tostring(pid)
    if layer>0 and obj.copybuffer(saved,"object")==false then return end
    local ok,points=pcall(function()
        if layer>0 and not B.load_material(obj,layer) then return end
        local w,h=obj.getpixel()
        if not w or not h or w<1 or h<1 then return end
        local sx,sy=math_max(1,math_floor(d[2])),math_max(1,math_floor(d[3]))
        local stride=d[6]==1 and 1 or math_max(1,math_ceil(math_sqrt((w/sx)*(h/sy)/4096)))
        local threshold=sat01((d[5] or 50)*0.01)
        local pts,head={},{}
        -- Only live particle IDs consume samples. A second pass is needed
        -- solely when a large mask wraps at a late point in the timeline.
        local function scan(period)
            local n=0
            for y=0,h-1,sy*stride do
                for x=0,w-1,sx*stride do
                    local _,a=obj.getpixel(x,y,"col")
                    if raw_type(a)=="number" and (a>=threshold)~=(d[4]==1) then
                        n=n+1
                        if period then
                            local index=first+(n-first)%period
                            if index<=last then pts[index]={x-w*.5,y-h*.5} end
                        else
                            if n<=3000 or n>=first then
                                local p={x-w*.5,y-h*.5}
                                if n<=3000 then head[n]=p end
                                if n>=first then pts[n]=p end
                            end
                            if n==last then return n end
                        end
                    end
                end
            end
            return n
        end
        local n=scan()
        if n>0 and n<last then
            if n<=3000 then
                for i=first,last do pts[i]=head[(i-1)%n+1] end
            else scan(n) end
        end
        return pts
    end)
    if layer>0 then obj.copybuffer("object",saved) end
    return ok and points or nil
end

local function stage_mode(list,i)
    if not list then return 0 end
    return (#list==1 and list[1] or list[i]) or 0
end

local function linked_progress(mode,u,duration,scatter_at)
    if mode==0 then return u end
    local mid=scatter_at or duration
    local t=u*duration
    if mode==1 then return sat01((t-mid)/math_max(1e-6,duration-mid)) end
    return sat01(t/math_max(1e-6,mid))
end

local function sim_particles()
    local motion=C.plan and C.plan.motion
    if motion and motion.front then C.rev_order=motion.front[1]==1 end
    local launch=motion and motion.launchz
    local gravity=motion and motion.gravity
    if gravity then
        C.grav_y=gravity[2]
        if gravity[3] then C.drag=math_max(0,gravity[3]) end
    end
    local plist, pcnt = {}, 0
    local line_verts, lvn = {}, 0
    local pm, am, cm, tm, spm, satm = C.pm, C.am, C.cm, C.tm, C.spm, C.satm
    local mask_view = pm and pm.mask_slot and pm.mask_slot > 0 and maskbus_record(pm.mask_slot)
    local t_now, life, cnt, sd, burst_n = C.t_now, C.life, C.cnt, C.sd, C.burst_n
    local dir_rad, spr_rad, spd = C.dir_rad, C.spr_rad, C.spd
    local jit = C.jit
    local accel_v = C.accel
    local dyn_col = C.dyn_col
    local has_curl = (C.curl_str > 0.1)
    local curl_batch_fn = (has_curl and nat and raw_type(nat.curl_noise_3d_batch) == "function") and nat.curl_noise_3d_batch or nil
    local has_animation = C.extra~=0 or C.plan~=nil or (C.custom_mode>=1 and C.custom_mode<=6)
    local refine=motion and motion.refine and motion.refine[1]==1
    local function sample_animation(p,t)
        local q={x=0,y=0,z=0,vx=p.vx,vy=p.vy,vz=p.vz,sc=1,a=1,rx=0,ry=0,rz=0,
            qw=1,qx=0,qy=0,qz=0,id=p.i,age=t,duration=p.p_life,age_u=sat01(t/p.p_life)}
        if pcall(animate_item,q,true) then return q end
    end

    local scatter_at
    local emission_batch
    local function add_item(px, py, pz, sc, alpha, qw, qx, qy, qz, b_idx, idx_id, age_u_v, roll_v, age_v, rx_v, ry_v, rz_v, vx_v, vy_v, vz_v, duration, child_age)
        if pipe and pipe.effect_field then
            local s_id = (idx_id or 0) * 0.137
            local fx, fy, fz, fsc, fal = pipe.effect_field(px, py, pz, s_id, s_id * 1.31, s_id * 1.73, age_v)
            px, py, pz = px + fx, py + fy, pz + fz
            sc = sc * fsc
            alpha = sat01(alpha * fal)
        end
        if sc * C.w < .08 or alpha <= 1e-3 then return end
        local it = {
            x = px, y = py, z = pz, sc = sc, a = alpha,
            qw = qw, qx = qx, qy = qy, qz = qz, b = b_idx,
            scatter_at=scatter_at, batch=emission_batch, id = idx_id, age_u = age_u_v, age = age_v or 0.0, roll = roll_v or 0.0,
            rx = rx_v or 0.0, ry = ry_v or 0.0, rz = rz_v or (roll_v or 0.0),
            vx = vx_v or 0.0, vy = vy_v or 0.0, vz = vz_v or 0.0, kill = false
        }
        if has_animation then
            it.duration = duration or life
            if child_age then
                it.age = child_age
                it.age_u = sat01(child_age / it.duration)
            end
            if C.extra~=0 or (C.custom_mode>=1 and C.custom_mode<=6) or (C.plan and #C.plan.ops>0) then
                pcall(animate_item,it)
                if it.sc*C.w<.08 or it.a<=1e-3 then return end
            end
        end
        for h=1,#C.hooks do
            local hook_fn = C.hooks[h]
            local hook_ctx = {
                time=t_now,total_time=total_t,life=life,count=cnt,
                frame=pipe.frame,fps=pipe.fps,width=C.w,height=C.h,
                particle_time=it.age,particle_life=it.duration or duration or life,
                particle_frame=math_floor(it.age*(pipe.fps or 30)+0.5)
            }
            -- A throwing hook must not leave a half-mutated simulation record.
            local candidate = {}
            for k,v in pairs(it) do candidate[k] = v end
            if pcall(hook_fn, candidate, hook_ctx) then
                if candidate.kill then return end
                local scale = safe_clamp(candidate.sc, 0, 100, it.sc)
                local opacity = safe_clamp(candidate.a, 0, 1, it.a)
                if scale <= 1e-3 or opacity <= 1e-3 then return end
                candidate.sc, candidate.a = scale, opacity
                candidate.x = safe_clamp(candidate.x, -1e6, 1e6, it.x)
                candidate.y = safe_clamp(candidate.y, -1e6, 1e6, it.y)
                candidate.z = safe_clamp(candidate.z, -1e6, 1e6, it.z)
                candidate.rx = safe_clamp(candidate.rx, -1e5, 1e5, it.rx)
                candidate.ry = safe_clamp(candidate.ry, -1e5, 1e5, it.ry)
                candidate.rz = safe_clamp(candidate.rz, -1e5, 1e5, it.rz)
                if candidate.rx ~= it.rx or candidate.ry ~= it.ry or candidate.rz ~= it.rz then
                    candidate.qw, candidate.qx, candidate.qy, candidate.qz = quat_from_euler_b(
                        candidate.rx, candidate.ry, candidate.rz)
                    candidate.roll = candidate.rz
                end
                for k,v in pairs(it) do
                    if raw_type(v) == "number" then
                        candidate[k] = safe_clamp(candidate[k], -1e12, 1e12, v)
                    end
                end
                it = candidate
            end
        end
        pcnt = pcnt + 1
        it.ordinal=pcnt
        plist[pcnt] = it
    end

    -- Pass 1: Spawn all alive particles into lockstep state array
    local i_start, i_end = 1, math_min(3000, math_max(1, math_floor(cnt * C.aud_freq_mul + 0.5)))
    local rate_ps = math_max(0.5, cnt * C.aud_freq_mul)
    -- Rikky manual 09: positive widths are percentages of the base.
    -- Negative widths are absolute units, even when the base is zero.
    local tune=motion and motion.tune
    local function width(base,k)
        return variation_width(base,tune[k])
    end
    local lifeWidth=tune and width(life,1) or 0
    local birth_clock
    if C.emit_mode == 1 then
        local max_life_p=life*(1+jit.life)+lifeWidth
        local first,last
        if motion and motion.frequency then
            if motion.frequency[1]<=0 then return {},0,{},0 end
            local group
            birth_clock,group=emission_clock(motion.frequency)
            first,last=group(t_now-max_life_p),group(t_now)
        else
            first=math_floor((t_now-max_life_p)*rate_ps/burst_n)
            last=math_floor(t_now*rate_ps/burst_n)
        end
        -- Keep complete bursts both on birth and when the window wraps.
        i_start=math_max(0,first,last+1-math_floor((pipe.limit or 3000)/burst_n))*burst_n+1
        i_end=(last+1)*burst_n
    end
    local mask=motion and motion.maskgrid and mask_grid(motion.maskgrid,i_start,i_end)
    if mask and not mask[i_start] then return {},0,{},0 end
    local span_cnt = math_max(1, i_end - i_start + 1)
    local step_cap = (span_cnt > 1500) and 6 or ((span_cnt > 600) and 10 or 24)
    if C.trail_on and C.trail_n > step_cap then step_cap = C.trail_n end

    local alive, n_alive = {}, 0
    local max_steps = 0
    -- Integrate in the private VM, preserving per-substep SIMD groups for curl.
    -- Leave trails, sampled image sources and Lua-only curl noise on their own path.
    local batch
    local split_history = spm and (spm.mode==0 or spm.mode==5)
    -- Polar and explicit waypoint distributions override the hidden path
    -- selector. Do not pass a dormant PathBus enum to the numeric VM (0..5).
    local native_path=pm
    if pm and pm.shape==6 and (pm.polar or (pm.wps and #pm.wps>=2)) then
        native_path={shape=0}
        for k,v in pairs(pm) do if k~="shape" then native_path[k]=v end end
    end
    local sampled_source = (pipe.shared and pipe.shared.anchors) or (pm and pm.from_alpha and pm.alpha_pts and #pm.alpha_pts>0)
        or (native_path and native_path.shape==6 and native_path.path_slot and native_path.path_slot>0)
        or (pm and pm.mask_slot and pm.mask_slot>0)
        or (C.fluid_slot and C.fluid_slot>0)
    if span_cnt >= 32 and life>=.05 and life<=30 and not (pipe.age_profile or motion or sampled_source or split_history or C.trail_on)
        and (not has_curl or curl_batch_fn)
        and B and B.particle_window then
        local forces={accel_v,C.grav_y,C.wind_x,C.wind_y,C.wind_z,C.drag,C.swirl_str}
        if has_curl then forces[8],forces[9]=C.curl_str,C.curl_freq end
        batch = B.particle_window({
            i_start,span_cnt,sd,burst_n,t_now,C.emit_mode==1 and rate_ps or 0,life,C.stagger,
            pipe.shape,pipe.radius,dir_rad,spr_rad,spd,C.scr_w,C.scr_h,0
        }, forces, jit, cm, dyn_col, am, native_path)
    end
    if batch then
        local stride = cm and 22 or 18
        for k = 0, #batch-1, stride do
            local age, lifespan = batch[k+1], batch[k+2]
            if age >= 0 then
                n_alive = n_alive + 1
                alive[n_alive] = {
                    i = i_start+k/stride, age = age, age_u = sat01(age/lifespan), eff_age = age, p_life = lifespan,
                    u1=batch[k+3],u2=batch[k+4],u3=batch[k+5],u4=batch[k+6],u5=batch[k+7],u6=batch[k+8],
                    sc_jit = math_max(.05,1+(batch[k+10]-.5)*2*jit.sc),
                    alp_jit = math_max(0,1-batch[k+11]*jit.alp),
                    rot_jit = 1+(batch[k+12]-.5)*2*jit.rot,
                    px=batch[k+13],py=batch[k+14],pz=batch[k+15],
                    vx=batch[k+16],vy=batch[k+17],vz=batch[k+18],
                    bounced=cm and batch[k+22]>=0 or false,
                    b_px=cm and batch[k+19],b_py=cm and batch[k+20],
                    b_pz=cm and batch[k+21],b_age=cm and batch[k+22]
                }
            end
        end
    end
    -- A complete batch goes straight to pass 3 (max_steps stays zero).
    for i = i_start, (batch and 0 or i_end) do
        local grp_i = math_floor((i - 1) / burst_n)
        local st_g = pcg_new(sd + grp_i * 4093, grp_i * 53 + 7)
        local ug = pcg_f(st_g)
        local sync=motion and motion.scattertime
        local initial_id=sync and sync[5]==1 and grp_i*burst_n+1 or i
        local st=pcg_new(sd+initial_id*7919,initial_id*101+17)
        local u0 = (burst_n > 1) and ug or pcg_f(st)
        local u1, u2, u3 = pcg_f(st), pcg_f(st), pcg_f(st)
        local u4, u5, u6 = pcg_f(st), pcg_f(st), pcg_f(st)
        local uj0, uj1, uj2, uj3 = pcg_f(st), pcg_f(st), pcg_f(st), pcg_f(st)

        local birth_t = birth_clock and birth_clock(grp_i) or
            ((C.emit_mode == 1) and ((grp_i * burst_n) / rate_ps) or (u0 * C.stagger))
        local p_life = math_max(math_min(.05,life), life * (1.0 + (uj0 - 0.5) * 2.0 * jit.life))
        if lifeWidth>0 then p_life=math_max(math_min(.05,life),p_life+lifeWidth*motion_rand(initial_id,86)) end
        local age = t_now - birth_t
        if birth_t<=t_now and age >= 0.0 and age <= p_life and
            (not motion or not motion.emit or emitting(motion.emit,birth_t)) then
            local age_u = sat01(age / p_life)
            local px, py, pz = 0.0, 0.0, 0.0
            local path_tx, path_ty, path_tz = nil, nil, nil
            local idx_n = ((i - 1) % math_max(span_cnt, 1)) + 1

            if pm then
                local pr = pm.radius
                local hol = pm.hollow or 0.0
                local r_fill = pr * (hol + (1.0 - hol) * math_sqrt(u2))
                if pm.from_alpha and pm.alpha_pts and #pm.alpha_pts > 0 then
                    local ap = pm.alpha_pts[((i - 1) % #pm.alpha_pts) + 1]
                    px = ap[1] + (u1 - 0.5) * 2.5
                    py = ap[2] + (u2 - 0.5) * 2.5
                    pz = (u3 - 0.5) * pr * 0.1
                elseif pm.wps and #pm.wps >= 2 then
                    local lu = (idx_n - 1) / math_max(span_cnt - 1, 1)
                    px, py, pz, path_tx, path_ty, path_tz = sample_polyline(pm.wps, lu)
                    px = px + (u1 - 0.5) * pr * 0.25
                    py = py + (u2 - 0.5) * pr * 0.25
                    pz = pz + (u3 - 0.5) * pr * 0.25
                elseif pm.polar then
                    local th, ph_a = u1 * TWO_PI, (u3 - 0.5) * math_pi
                    px = math_cos(th) * math_cos(ph_a) * r_fill
                    py = math_sin(th) * math_cos(ph_a) * r_fill
                    pz = math_sin(ph_a) * r_fill
                elseif pm.shape == 0 then
                    local zg = math_max(1, pm.zgrid or 1)
                    local plane_sz = math_max(1, pm.cols * pm.rows)
                    local pi_g = (i - 1) % plane_sz
                    local zi_g = math_floor((i - 1) / plane_sz) % zg
                    px = ((pi_g % pm.cols + 0.5) / pm.cols - 0.5) * pr * 2.0
                    py = ((math_floor(pi_g / pm.cols) % pm.rows + 0.5) / pm.rows - 0.5) * pr * 2.0
                    if zg > 1 then
                        pz = ((zi_g + 0.5) / zg - 0.5) * pr * 2.0
                    end
                    if hol > 1e-4 then
                        local gr = math_sqrt(px * px + py * py)
                        if gr > 1e-4 then
                            local nr = hol * pr + (1.0 - hol) * gr
                            px, py = px * (nr / gr), py * (nr / gr)
                        else
                            px = hol * pr
                        end
                    end
                elseif pm.shape == 1 then
                    local ny = 1.0 - (2.0 * (idx_n - 1) + 1.0) / span_cnt
                    local rr = math_sqrt(math_max(0.0, 1.0 - ny * ny))
                    local th = GOLDEN_ANG * (i - 1)
                    px, py, pz = rr * math_cos(th) * r_fill, ny * r_fill, rr * math_sin(th) * r_fill
                elseif pm.shape == 2 then
                    local th = ((idx_n - 1) / span_cnt) * TWO_PI
                    px, py, pz = math_cos(th) * r_fill, math_sin(th) * r_fill, (u3 - 0.5) * pr * 0.2
                elseif pm.shape == 3 then
                    local lu_n = ((idx_n - 1) / math_max(span_cnt - 1, 1) - 0.5) * 2.0
                    local lu_s = (hol > 1e-4) and ((lu_n >= 0.0 and 1.0 or -1.0) * (hol + (1.0 - hol) * math_abs(lu_n))) or lu_n
                    local lu = lu_s * pr
                    px = math_cos(dir_rad + math_pi * 0.5) * lu
                    py = math_sin(dir_rad + math_pi * 0.5) * lu
                elseif pm.shape == 4 then
                    local u = (idx_n - 1) / math_max(span_cnt - 1, 1)
                    local th = u * TWO_PI * 3.0
                    px = math_cos(th) * pr * (hol + (1.0 - hol) * u)
                    py = math_sin(th) * pr * (hol + (1.0 - hol) * u)
                    pz = (u - 0.5) * pr * 0.8
                elseif pm.shape == 6 and pm.path_slot and pm.path_slot > 0 then
                    local lu = (idx_n - 1) / math_max(span_cnt - 1, 1)
                    local sx, sy, sz, stx, sty, stz = sample_pathbus(pm.path_slot, lu)
                    if sx ~= nil then
                        px, py, pz, path_tx, path_ty, path_tz = sx, sy, sz, stx, sty, stz
                    else
                        local th = ((idx_n - 1) / span_cnt) * TWO_PI
                        px, py, pz = math_cos(th) * r_fill, math_sin(th) * r_fill, (u3 - 0.5) * pr * 0.1
                    end
                else
                    local th = ((idx_n - 1) / span_cnt) * TWO_PI
                    local hsc = (hol > 1e-4) and math_max(0.05, 1.0 - hol * (1.0 - u2)) or 1.0
                    local st = math_sin(th)
                    px = 16.0 * (st * st * st) * (pr / 17.0) * hsc
                    py = -(13.0 * math_cos(th) - 5.0 * math_cos(2.0 * th) - 2.0 * math_cos(3.0 * th) - math_cos(4.0 * th)) * (pr / 17.0) * hsc
                end
                px, py = px + pm.ox, py + pm.oy
            else
                local erad, sh = pipe.radius, pipe.shape
                if sh == 1 then
                    px, py, pz = (u1 - 0.5) * 2.0 * erad, (u2 - 0.5) * 2.0 * erad, (u3 - 0.5) * 2.0 * erad
                elseif sh == 2 then
                    local ny = 1.0 - (2.0 * (idx_n - 1) + 1.0) / span_cnt
                    local rr = math_sqrt(math_max(0.0, 1.0 - ny * ny))
                    local th = GOLDEN_ANG * (i - 1) + u1 * 0.25
                    local ru = erad * (0.45 + 0.55 * u2)
                    px, py, pz = rr * math_cos(th) * ru, ny * ru, rr * math_sin(th) * ru
                elseif sh == 3 then
                    local th, ru = u1 * TWO_PI, erad * (0.85 + 0.3 * u2)
                    px, py, pz = math_cos(th) * ru, math_sin(th) * ru, (u3 - 0.5) * erad * 0.2
                elseif sh == 4 then
                    local lu = (u1 - 0.5) * 2.0 * erad
                    px, py, pz = math_cos(dir_rad + math_pi * 0.5) * lu, math_sin(dir_rad + math_pi * 0.5) * lu, (u2 - 0.5) * erad * 0.15
                elseif sh == 5 then
                    px, py, pz = (u1 - 0.5) * C.scr_w, (u2 - 0.5) * C.scr_h, (u3 - 0.5) * erad
                end
            end

            -- The fixed-step solver can supply a recent local path including
            -- turns and impacts. Legacy sources keep their velocity estimate.
            local anchor_alpha=1
            if pipe.shared and pipe.shared.anchors then
                local anchors=pipe.shared.anchors
                local anchor=anchors[1+(i-1)%#anchors]
                local lag=.24*(1-math.exp(-age/.24))
                local ax,ay=-lag*anchor.vx,-lag*anchor.vy
                local wake=anchor.wake
                if wake then
                    local u=math_min(wake.n,lag*wake.fps)
                    local a=math_floor(u)
                    local i1,i2=2*a+1,2*math_min(a+1,wake.n)+1
                    ax=wake[i1]+(wake[i2]-wake[i1])*(u-a)
                    ay=wake[i1+1]+(wake[i2+1]-wake[i1+1])*(u-a)
                end
                px,py,pz=px+anchor.x+ax,py+anchor.y+ay,pz+anchor.z
                anchor_alpha=anchor.alpha
            end
            local mask_ok = anchor_alpha>0
            if mask_view and mask_ok then
                mask_ok, px, py = sample_maskbus(mask_view, pm.mask_slot, i, px, py, u1, u2, pm.radius or 240.0, C.scr_w, C.scr_h)
            end
            if mask then
                local pos=mask[i]
                px,py,pz=pos[1],pos[2],0
            end
            if motion and motion.emitspread then px,py,pz=drift(motion.emitspread,i,px,py,pz) end
            local ang = dir_rad + (u4 - 0.5) * spr_rad
            local elev = ((pm and pm.zdir_rad) or 0.0) + (u5 - 0.5) * ((pm and pm.zspr_rad) or (spr_rad * 0.5))
            if launch then elev=(launch[1]+(u5-.5)*launch[2])*DEG2RAD end
            if motion and motion.dual and i%2==0 then
                local d=motion.dual
                ang,elev=(d[1]+d[2]*(u4-0.5))*DEG2RAD,(d[3]+d[4]*(u5-0.5))*DEG2RAD
            elseif pm and pm.dual_cone and (i % 2 == 0) then
                ang = ang + math_pi
                elev = -elev
            end
            local vmag = spd * math_max(0.0, 1.0 + (u6 - 0.5) * 2.0 * jit.spd)
            local vary=motion and motion.vary
            if vary then vmag=vmag+vary[1]*motion_rand(initial_id,16) end
            if tune then vmag=vmag+width(spd,2)*motion_rand(initial_id,87) end
            local ce = math_cos(elev)
            local vx, vy, vz = math_cos(ang) * ce * vmag, math_sin(ang) * ce * vmag, math_sin(elev) * vmag
            if path_tx ~= nil then
                vx = vx * 0.4 + path_tx * vmag * 0.6
                vy = vy * 0.4 + path_ty * vmag * 0.6
                vz = vz * 0.4 + path_tz * vmag * 0.6
            end

            local eff_age = (spm and spm.mode == 5) and math_min(age, spm.at_u * p_life) or age
            local idle=0
            if motion and motion.active then
                local opt=motion.activity or {}
                local finish=birth_t+eff_age
                local moving
                if opt[1]==1 then moving=window_age(motion.active,eff_age)
                elseif opt[2]==1 then
                    moving=0
                    for j=1,#motion.active,2 do
                        if motion.active[j+1]>birth_t then
                            moving=math_max(0,finish-math_max(motion.active[j],birth_t))
                            break
                        end
                    end
                else moving=window_age(motion.active,finish)-window_age(motion.active,birth_t) end
                if opt[3]==1 then idle=math_max(0,eff_age-moving) end
                eff_age=moving
            end
            if pipe.age_profile then
                local profile = pipe.age_profile
                eff_age = p_life * profile.sample(profile.distance, eff_age / p_life)
            end
            local steps = math_max(C.trail_on and C.trail_n or 1, math_min(step_cap, math_ceil(eff_age * 16.0)))
            if mask_ok then
            if steps > max_steps then max_steps = steps end
            n_alive = n_alive + 1
            alive[n_alive] = {
                i = i, u1 = u1, u2 = u2, u3 = u3, u4 = u4, u5 = u5, u6 = u6,
                age = age, age_u = age_u, eff_age = eff_age, p_life = p_life,
                ox=px, oy=py, oz=pz, idle=idle, anchor_alpha=anchor_alpha,
                accel=vary and (accel_v+(vary[2] or 0)*motion_rand(initial_id,17)),
                gx=vary and (vary[3] or 0)*motion_rand(initial_id,18),
                gy=vary and (vary[4] or 0)*motion_rand(initial_id,19),
                gz=vary and (vary[5] or 0)*motion_rand(initial_id,20),
                g_mul = 1.0 + (uj1 - 0.5) * 2.0 * jit.grav,
                w_mul = 1.0 + (uj2 - 0.5) * 2.0 * jit.wind,
                sc_jit = math_max(0.05, 1.0 + (uj1 - 0.5) * 2.0 * jit.sc),
                alp_jit = math_max(0.0, 1.0 - uj2 * jit.alp),
                rot_jit = 1.0 + (uj3 - 0.5) * 2.0 * jit.rot,
                px = px, py = py, pz = pz, vx = vx, vy = vy, vz = vz,
                steps = steps, sub_dt = (steps > 0) and (eff_age / steps) or 0.0,
                hist = C.trail_on and {} or nil, hn = 0, rec_start = steps - C.trail_n,
                killed = false, stopped = false, bounced = false,
                b_px = 0.0, b_py = 0.0, b_pz = 0.0, b_age = 0.0,
                split_px = px, split_py = py, split_pz = pz, split_captured = false,
                split_t = (spm and spm.mode == 0) and (spm.at_u * p_life) or -1.0
            }
            if sync and sync[5]==1 then
                -- The group shares its launch but not the post-split angles.
                local prop=alive[n_alive]
                prop.spread_xy=(motion_rand(i,106)+1)*.5
                prop.spread_z=(motion_rand(i,107)+1)*.5
            end
            if tune then
                local prop=alive[n_alive]
                prop.accel=(prop.accel or accel_v)+width(accel_v,3)*motion_rand(initial_id,88)
                prop.gx=(prop.gx or 0)+width(gravity and gravity[1] or 0,4)*motion_rand(initial_id,89)
                prop.gy=(prop.gy or 0)+width(C.grav_y,5)*motion_rand(initial_id,90)
                prop.gz=(prop.gz or 0)+width(launch and launch[3] or 0,6)*motion_rand(initial_id,91)
                local wind=math_sqrt(C.wind_x^2+C.wind_y^2+C.wind_z^2)
                if wind>1e-8 then prop.w_mul=prop.w_mul+width(wind,7)*motion_rand(initial_id,92)/wind end
            end
            end
        end
    end

    -- Pass 2: Lockstep integration & collider wireframe preview guide (shared in particle_rt)
    if B and B.particle_integrate_pass2 then
        lvn = B.particle_integrate_pass2({
            alive = alive, n_alive = n_alive, max_steps = max_steps, t_now = t_now, C = C, sd = sd,
            curl_batch_fn = curl_batch_fn, has_curl = has_curl, fast_curl3 = fast_curl3,
            sample_fluid_field = sample_fluid_field, motion = motion, scatter_times = scatter_times,
            scatter = scatter, movement = movement, refine = refine, sample_animation = sample_animation,
            gravity = gravity, launch = launch, accel_v = accel_v, am = am, cm = cm, dyn_col = dyn_col,
            push_line_quad = push_line_quad, line_verts = line_verts, lvn = lvn,
        })
    end

    -- Pass 3: Post-step finalize & render list emission
    for ai = 1, n_alive do
        local p = alive[ai]
        if not p.killed then
            local i, u1, u2, u3, u4, u5, u6 = p.i, p.u1, p.u2, p.u3, p.u4, p.u5, p.u6
            emission_batch=math_floor((i-1)/burst_n)
            local age, age_u, eff_age = p.age, p.age_u, p.eff_age
            local px, py, pz, vx, vy, vz = p.px, p.py, p.pz, p.vx, p.vy, p.vz
            if pipe.shared then
                local f=pipe.shared
                local release=f.g_source==0 and f.g_motion*.01 or 1
                local theta=eff_age*release*f.g_vortex*DEG2RAD
                local cs,sn=math_cos(theta),math_sin(theta)
                local dx,dy=px,py
                if release~=1 then
                    dx=(p.ox or 0)*(1-release)+px*release
                    dy=(p.oy or 0)*(1-release)+py*release
                end
                px,py=f.g_x+cs*dx-sn*dy,f.g_y+sn*dx+cs*dy
                pz=pz+(u3-.5)*f.g_depth
                if (f.g_attract_on==1 or f.g_attract_on==true) and not am then
                    local decay=math.exp(-f.g_attract*eff_age*release)
                    px,py=f.g_tx+(px-f.g_tx)*decay,f.g_ty+(py-f.g_ty)*decay
                end
            end
            local hist, hn = p.hist, p.hn
            local bounced, b_px, b_py, b_pz, b_age = p.bounced, p.b_px, p.b_py, p.b_pz, p.b_age
            local split_px, split_py, split_pz, split_t = p.split_px, p.split_py, p.split_pz, p.split_t

            if motion then px,py,pz=movement(motion,p,px,py,pz,eff_age) end
            if am and am.funnel > 1e-4 then
                local hf = smoothstep01(age_u) * am.funnel
                local tx_a, ty_a, tz_a = am.x, am.y, am.z
                if am.wps and #am.wps > 1 then
                    local wp = am.wps[((i - 1) % #am.wps) + 1]
                    tx_a, ty_a, tz_a = wp[1], wp[2], wp[3]
                end
                px, py, pz = px + (tx_a - px) * hf, py + (ty_a - py) * hf, pz + (tz_a - pz) * hf
            end
            if spm then
                if spm.mode == 2 then
                    local th = u1 * TWO_PI + spm.ospd_rad * age
                    local oy = math_sin(th) * spm.orad
                    px = px + math_cos(th) * spm.orad
                    py = py + oy * math_cos(spm.tilt_rad)
                    pz = pz + oy * math_sin(spm.tilt_rad)
                elseif spm.mode == 3 then
                    local th, ph_s = u1 * TWO_PI + spm.ospd_rad * age, u2 * math_pi + spm.ospd_rad * 0.45 * age
                    local rr = spm.orad * (0.65 + 0.35 * u3)
                    px = px + math_sin(ph_s) * math_cos(th) * rr
                    py = py + math_cos(ph_s) * rr
                    pz = pz + math_sin(ph_s) * math_sin(th) * rr
                elseif spm.mode == 4 then
                    px = px + math_sin(age * spm.freq * TWO_PI + u1 * TWO_PI) * spm.amp
                    py = py - math_abs(math_sin(age * spm.freq * math_pi + u2 * math_pi)) * spm.amp * 0.85
                end
            end

            local c_u = age_u
            if C.sc_curve == 1 then c_u = 1.0 - (1.0 - age_u) * (1.0 - age_u)
            elseif C.sc_curve == 2 then c_u = math_sin(age_u * math_pi)
            elseif C.sc_curve == 3 then c_u = sat01(age_u + 0.18 * math_sin(age_u * TWO_PI * 2.0)) end
            local sc0,sc1=C.sc0,C.sc1
            local a0,a1=1,1-C.fade_out
            if motion and (motion.scalevary or motion.alphavary) then
                local id=motion.scattertime and motion.scattertime[5]==1 and emission_batch*burst_n+1 or i
                if motion.scalevary then
                    sc0,sc1=vary_endpoints(motion.scalevary,sc0*100,sc1*100,id,119)
                    sc0,sc1=math_max(0,sc0)*.01,math_max(0,sc1)*.01
                end
                if motion.alphavary then
                    a0,a1=vary_endpoints(motion.alphavary,a0*100,a1*100,id,121)
                    a0,a1=sat01(a0*.01),sat01(a1*.01)
                end
            end
            local sc = C.base_sc * (sc0 + (sc1 - sc0) * c_u) * p.sc_jit
            local fin = (C.fade_in > 1e-4) and smoothstep01(age_u / C.fade_in) or 1.0
            local alpha = sat01(fin * (a0 + (a1-a0) * age_u * age_u) * C.g_alpha * C.end_fade * p.alp_jit * (p.anchor_alpha or 1))

            if pipe.fade_tail and pipe.fade_tail>0 then
                alpha=alpha*smoothstep01((1-age_u)/pipe.fade_tail)
            end
            if pipe.age_profile then
                local profile = pipe.age_profile
                sc = sc * profile.sample(profile.size, age_u)
                alpha = alpha * profile.sample(profile.alpha, age_u)
            end
            -- All 18 sub-animations (@標準_particle_anime + 格子マスク; split-quads for 14/16/17/18 in renderer)
            local sub_rx, sub_ry, sub_rz = 0.0, 0.0, 0.0
            local sa_m = C.sub_anim
            if sa_m > 0 then
                local en_dur = math_max(0.12, math_min(p.p_life * 0.65, 2.2 / math_max(C.sub_freq, 0.5)))
                local en = smoothstep01(age / en_dur)
                local inv_en = 1.0 - en
                if sa_m == 1 then
                    px = px + math_sin(t_now * C.sub_freq * 9.0 + i * 3.7) * C.sub_amp * 0.25
                    py = py + math_cos(t_now * C.sub_freq * 8.3 + i * 5.1) * C.sub_amp * 0.25
                elseif sa_m == 2 then
                    alpha = alpha * (0.45 + 0.55 * math_sin(t_now * C.sub_freq * TWO_PI + u1 * TWO_PI))
                elseif sa_m == 3 then
                    local bnc = math_abs(math_sin(t_now * C.sub_freq * math_pi + u2 * math_pi))
                    py, sc = py - bnc * C.sub_amp * 0.55, sc * (0.85 + 0.3 * bnc)
                elseif sa_m == 4 then
                    sub_rz = math_sin(t_now * C.sub_freq * TWO_PI + u3 * TWO_PI) * (C.sub_amp * 0.6 * DEG2RAD)
                elseif sa_m == 5 then
                    local edge = i % 4
                    local dist_e = (edge < 2 and C.scr_w or C.scr_h) * 0.58 + C.sub_amp * 2.5
                    local sgn_e = ((edge % 2) == 0) and -1.0 or 1.0
                    if edge < 2 then px = px + sgn_e * dist_e * inv_en * inv_en
                    else py = py + sgn_e * dist_e * inv_en * inv_en end
                elseif sa_m == 6 then
                    local r_ang = u1 * TWO_PI
                    local r_dist = (180.0 + C.sub_amp * 3.5) * inv_en * inv_en
                    px = px + math_cos(r_ang) * r_dist
                    py = py + math_sin(r_ang) * r_dist
                    pz = pz + (u2 - 0.5) * r_dist * 0.9
                elseif sa_m == 7 then
                    local over = math_sin(en * math_pi) * (0.2 + C.sub_amp * 0.006)
                    sc = sc * math_max(0.01, en + over)
                    alpha = alpha * sat01(en * 2.2)
                elseif sa_m == 8 then
                    py = py - (180.0 + C.sub_amp * 3.5) * inv_en * inv_en
                    sub_rz = (u1 - 0.5) * 0.8 * inv_en
                elseif sa_m == 9 then
                    local bp = math_abs(math_sin(inv_en * math_pi * 2.5)) * inv_en
                    py = py - bp * (140.0 + C.sub_amp * 2.5)
                    sc = sc * (0.85 + 0.25 * (1.0 - bp))
                elseif sa_m == 10 then
                    local spread_e = 0.15 + 0.85 * en
                    px, py, pz = px * spread_e, py * spread_e, pz * spread_e
                    sc = sc * math_max(0.05, en * (1.0 + C.sub_amp * 0.004 * inv_en))
                elseif sa_m == 11 then
                    sub_rx = -(math_pi * 0.5 + C.sub_amp * 0.4 * DEG2RAD) * inv_en * inv_en
                    alpha = alpha * sat01(en * 2.0)
                elseif sa_m == 12 then
                    pz = pz + (260.0 + C.sub_amp * 4.0) * inv_en * inv_en
                    sub_ry = (u2 - 0.5) * math_pi * inv_en
                    sc = sc * (0.35 + 0.65 * en)
                    alpha = alpha * en
                elseif sa_m == 13 then
                    local r_dir = u4 * TWO_PI
                    local osc = math_sin(age * C.sub_freq * math_pi + u1 * TWO_PI) * (C.sub_amp * 1.4)
                    px = px + math_cos(r_dir) * osc
                    py = py + math_sin(r_dir) * osc
                elseif sa_m == 15 then
                    if en < 0.999 then
                        local flk = (math_sin(age * C.sub_freq * 9.5 + u1 * 17.0) >= -0.15) and 1.0 or 0.12
                        alpha = alpha * (en * 0.35 + flk * (1.0 - en * 0.35))
                    end
                end
            end

            local sync=motion and motion.scattertime
            local rot_id=sync and sync[9]==1 and emission_batch*burst_n+1 or i
            local launch_id=sync and sync[5]==1 and emission_batch*burst_n+1 or i
            if rot_id~=launch_id then
                local st=pcg_new(sd+rot_id*7919,rot_id*101+17)
                u1,u2,u3,u4,u5,u6=pcg_f(st),pcg_f(st),pcg_f(st),pcg_f(st),pcg_f(st),pcg_f(st)
                pcg_f(st) pcg_f(st) pcg_f(st)
                p.rot_jit=1+(pcg_f(st)-.5)*2*jit.rot
            end
            if motion and motion.vary then
                local d=motion.vary
                sub_rx=sub_rx+(d[6] or 0)*motion_rand(rot_id,11)*age*DEG2RAD
                sub_ry=sub_ry+(d[7] or 0)*motion_rand(rot_id,12)*age*DEG2RAD
                sub_rz=sub_rz+(d[8] or 0)*motion_rand(rot_id,13)*age*DEG2RAD
                local first=(d[9] or 0)*motion_rand(i,14)
                local last=d[11] and d[11]*motion_rand(i,81) or first
                sc=sc*math_max(0,1+(first+(last-first)*c_u)*0.01)
                first=(d[10] or 0)*motion_rand(i,15)
                last=d[12] and d[12]*motion_rand(i,82) or first
                alpha=sat01(alpha*(1+(first+(last-first)*age_u)*0.01))
            end
            if tune then
                sub_rx=sub_rx+width(C.o_sx/DEG2RAD,8)*motion_rand(rot_id,101)*age*DEG2RAD
                sub_ry=sub_ry+width(C.o_sy/DEG2RAD,9)*motion_rand(rot_id,102)*age*DEG2RAD
                sub_rz=sub_rz+width(C.o_sz/DEG2RAD,10)*motion_rand(rot_id,103)*age*DEG2RAD
            end
            local sway_a = (C.o_sway_amp > 1e-5 and C.o_sway_spd > 1e-5)
                and (math_sin(eff_age * C.o_sway_spd * TWO_PI + u2 * TWO_PI) * C.o_sway_amp) or 0.0
            local acc_a = 0.5 * C.o_acc * eff_age * eff_age * p.rot_jit
            local rx, ry, rz = sub_rx, sub_ry, C.o_base + sub_rz + sway_a
            if C.o_mode == 0 then
                local rfac = (1.0 - C.o_rand + C.o_rand * 2.0) * p.rot_jit
                rx = rx + (u1 - 0.5) * TWO_PI * C.o_rand + ((u4 - 0.5) * rfac) * C.o_sx * eff_age + (u4 - 0.5) * acc_a + sway_a * 0.45
                ry = ry + (u2 - 0.5) * TWO_PI * C.o_rand + ((u5 - 0.5) * rfac) * C.o_sy * eff_age + (u5 - 0.5) * acc_a
                rz = rz + (u3 - 0.5) * TWO_PI * C.o_rand + ((u6 - 0.5) * rfac) * C.o_sz * eff_age + (u6 - 0.5) * acc_a
            elseif C.o_mode == 2 and (math_abs(vx) + math_abs(vy) > 1e-4) then
                rz = math_atan2(vy, vx) + math_pi * 0.5 + C.o_base + sub_rz + sway_a + acc_a
            elseif C.o_mode == 3 then
                rz = C.o_base + sub_rz + sway_a + acc_a
            end
            if pipe.age_profile then
                rz = rz + p.p_life * pipe.age_profile.sample(pipe.age_profile.roll, age_u)
            end
            local qw, qx, qy, qz = quat_from_euler_b(rx, ry, rz)
            -- Rotation-only synchronisation must not change child positions.
            u1,u2,u3,u4,u5,u6=p.u1,p.u2,p.u3,p.u4,p.u5,p.u6
            local metric = (C.col_mode == 3) and sat01(math_sqrt(vx * vx + vy * vy + vz * vz) / math_max(spd * 1.5, 100.0)) or age_u
            scatter_at=p.dispersed and p.scatter_at or nil
            if not scatter_at and motion and motion.scatter and motion.scatter[8]~=1 and p.scatter_at and p.scatter_at<p.p_life then
                scatter_at=p.scatter_at
            end
            if motion and motion.fxlink then
                metric=linked_progress(stage_mode(motion.fxlink,1),age_u,p.p_life,scatter_at)
            end
            if motion and motion.tinttime then
                local tint_id=stage_mode(motion.fxsync,1)==1 and emission_batch+1 or i
                local t=stage_mode(motion.fxlink,1)==0 and age or metric*p.p_life
                metric=tint_progress(motion.tinttime,tint_id,t*1000)
            end
            if C.on_bounce then
                metric = bounced and sat01(0.65 + 0.35 * age_u) or (metric * 0.25)
            end
            local b_idx = (C.n_buckets > 1) and math_max(1, math_min(C.n_buckets, math_floor(metric * (C.n_buckets - 0.001)) + 1)) or 1
            if C.on_bounce and C.col_mode == 0 and C.fx_type == 0 and C.n_buckets > 1 then
                b_idx = bounced and C.n_buckets or 1
            end

            local did_split = false
            local sp_ox, sp_oy, sp_oz, sp_rem = 0.0, 0.0, 0.0, 0.0
            if spm and spm.mode == 0 and age_u >= spm.at_u then
                did_split, sp_ox, sp_oy, sp_oz, sp_rem = true, split_px, split_py, split_pz, math_max(0.0, age - split_t)
            elseif spm and spm.mode == 1 and bounced then
                did_split, sp_ox, sp_oy, sp_oz, sp_rem = true, b_px, b_py, b_pz, math_max(0.0, age - b_age)
            end

            if did_split then
                local scnt = spm.cnt or 5
                local c_rem_u = sat01(sp_rem / math_max(p.p_life * (1.0 - spm.at_u), 0.1))
                local c_a = sat01(alpha * (1.0 - 0.75 * c_rem_u * c_rem_u))
                local c_sc = sc * (spm.child_sc or 0.55) * (1.0 - 0.35 * c_rem_u)
                local dmp = 1.0 / (1.0 + C.drag * sp_rem)
                for k = 1, scnt do
                    local ny_k = 1.0 - (2.0 * (k - 1) + 1.0) / scnt
                    local rr_k = math_sqrt(math_max(0.0, 1.0 - ny_k * ny_k))
                    local th_k = GOLDEN_ANG * k + u1 * TWO_PI
                    local k_spd = spm.spd * (0.7 + 0.6 * ((k * 37 % 11) / 10.0))
                    add_item(
                        sp_ox + rr_k * math_cos(th_k) * k_spd * sp_rem * dmp + 0.5 * C.wind_x * sp_rem * sp_rem,
                        sp_oy + ny_k * k_spd * sp_rem * dmp + 0.5 * (C.grav_y + C.wind_y) * sp_rem * sp_rem,
                        sp_oz + rr_k * math_sin(th_k) * k_spd * sp_rem * dmp + 0.5 * C.wind_z * sp_rem * sp_rem,
                        c_sc, c_a, qw, qx, qy, qz, b_idx, i * 31 + k, sat01(age_u + 0.15), rz, age, rx, ry, rz, vx, vy, vz,
                        math_max(1e-6,p.p_life-age+sp_rem),sp_rem)
                end
            end

            if (not did_split) or (spm and spm.keep_parent) then
                if hist and hn >= 2 and sc > 1e-3 and alpha > 1e-3 then
                    local t_g = (tm and tm.trail_grav) or 0.0
                    local t_st = (tm and tm.trail_style) or 0
                    if t_st == 1 then
                        for k = 1, hn do
                            local frac = (hn > 1) and ((k - 1) / (hn - 1)) or 1.0
                            local ta = alpha * (1.0 - tm.trail_fade * (1.0 - frac)) * 0.78
                            local dt_b = (hn - k) * p.sub_dt
                            local drp = 0.5 * t_g * dt_b * dt_b
                            local r_d = tm.trail_w * 0.55 * (0.35 + 0.65 * frac)*(hist[k][4] or 1)
                            ta=ta*(hist[k][5] or 1)
                            local hx_k, hy_k, hz_k = hist[k][1], hist[k][2] + drp, hist[k][3]
                            local pr_c, pg_c, pb_c = tm.lr * ta, tm.lg * ta, tm.lb * ta
                            line_verts[lvn + 1] = { hx_k - r_d, hy_k - r_d, hz_k, pr_c, pg_c, pb_c, ta }
                            line_verts[lvn + 2] = { hx_k + r_d, hy_k - r_d, hz_k, pr_c, pg_c, pb_c, ta }
                            line_verts[lvn + 3] = { hx_k + r_d, hy_k + r_d, hz_k, pr_c, pg_c, pb_c, ta }
                            line_verts[lvn + 4] = { hx_k - r_d, hy_k + r_d, hz_k, pr_c, pg_c, pb_c, ta }
                            lvn = lvn + 4
                        end
                    else
                        for k = 1, hn - 1 do
                            local frac = k / (hn - 1)
                            local ta = alpha * (1.0 - tm.trail_fade * (1.0 - frac)) * 0.72
                            local tw_seg = tm.trail_w * 0.5 * (0.25 + 0.75 * frac)*(hist[k][4] or 1)
                            ta=ta*(hist[k][5] or 1)
                            local dt0, dt1 = (hn - k) * p.sub_dt, (hn - k - 1) * p.sub_dt
                            lvn = push_line_quad(line_verts, lvn,
                                hist[k][1], hist[k][2] + 0.5 * t_g * dt0 * dt0, hist[k][3],
                                hist[k + 1][1], hist[k + 1][2] + 0.5 * t_g * dt1 * dt1, hist[k + 1][3],
                                tw_seg, tm.lr, tm.lg, tm.lb, ta)
                        end
                    end
                end
                add_item(px, py, pz, sc, alpha, qw, qx, qy, qz, b_idx, i, age_u, rz, age, rx, ry, rz, vx, vy, vz, p.p_life)
            end

            if satm and sc > 1e-3 and alpha > 1e-3 and pcnt<65536 then
                local sn = satm.cnt or 4
                local rings = (satm.mode == 2) and math_max(1, satm.rings or 2) or 1
                local vary=motion and motion.vary
                if motion and motion.ringvary then
                    local d=motion.ringvary
                    sn=math_max(0,math_min(24,math_floor(sn+.5+variation_width(sn,d[1])*motion_rand(launch_id,123))))
                    if satm.mode==2 then
                        rings=math_max(0,math_min(8,math_floor(rings+.5+variation_width(rings,d[2] or d[1])*motion_rand(launch_id,124))))
                    end
                end
                if vary and vary[13] then
                    sn=math_max(0,math_min(24,math_floor(sn+.5+vary[13]*motion_rand(i,83))))
                    if satm.mode==2 and vary[14] then
                        rings=math_max(0,math_min(8,math_floor(rings+.5+vary[14]*motion_rand(i,84))))
                    end
                end
                local tilt_c, tilt_s = math_cos(satm.tilt_rad or 0.0), math_sin(satm.tilt_rad or 0.0)
                for rg = 1, rings do
                    local r_frac = (rings > 1) and ((rg - 1) / (rings - 1)) or 0.0
                    local r_cur = satm.r_in + (satm.r_out - satm.r_in) * r_frac
                    local w_cur = satm.omega * (1.0 - 0.35 * r_frac)
                    for k = 1, sn do
                        local th = ((k - 1) / sn) * TWO_PI + w_cur * age + u1 * TWO_PI + rg * 1.1
                        local ox, oy, oz = 0.0, 0.0, 0.0
                        if satm.mode == 0 then
                            ox, oy = math_cos(th) * r_cur, math_sin(th) * r_cur
                        elseif satm.mode == 1 then
                            local ph_o = ((k - 1) / sn) * math_pi + u2 * math_pi
                            ox, oy, oz = math_cos(th) * r_cur, math_sin(th) * r_cur * math_cos(ph_o), math_sin(th) * r_cur * math_sin(ph_o)
                        elseif satm.mode == 2 then
                            local cy_r = math_sin(th) * r_cur
                            ox, oy, oz = math_cos(th) * r_cur, cy_r * tilt_c, cy_r * tilt_s
                        else
                            ox, oy, oz = math_cos(th) * r_cur, math_sin(age * 2.5 + k) * r_cur * 0.65, math_sin(th) * r_cur
                        end
                        local sx_p, sy_p, sz_p = px + ox, py + oy, pz + oz
                        local sat_a = sat01(alpha * satm.alpha_ratio)
                        add_item(sx_p, sy_p, sz_p, sc * satm.sc_ratio, sat_a, qw, qx, qy, qz, b_idx, i * 97 + rg * 17 + k, age_u, rz, age, rx, ry, rz, vx, vy, vz, p.p_life)
                        if satm.tether and sat_a > 0.02 then
                            lvn = push_line_quad(line_verts, lvn, px, py, pz, sx_p, sy_p, sz_p,
                                math_max(0.5, satm.tether_w * 0.5), satm.tr, satm.tg, satm.tb, sat_a * 0.55)
                        end
                    end
                end
            end
        end
    end
    return plist, pcnt, line_verts, lvn
end

local function draw_links_mesh(plist, pcnt, line_verts, lvn)
    local mesh_verts, mvn = {}, 0
    local tm = C.tm
    local stamp=C.plan and C.plan.motion and C.plan.motion.stamp
    local cfg=C.plan and C.plan.motion and C.plan.motion.mesh
    local fill=C.mesh_on or cfg~=nil
    if not (stamp or C.link_on or fill) or pcnt<2 then return line_verts,lvn end
    tm=tm or {link_dist=110,link_max=3,link_w=2,mr=.39,mg=.4,mb=.95}
    if stamp then C.stamps={segments={},length=0,style=stamp} end
    local reach=stamp and safe_clamp(stamp[7],1,8192,tm.link_dist) or tm.link_dist
    local planar=stamp and stamp[4]~=1
    local zrange=planar and 0 or 1
    local r2_max=reach*reach
    local limit=math_max(tm.link_max,fill and 4 or 1,stamp and stamp[4]==1 and 8 or 1)
    local lw=tm.link_w*.5
    -- Reserve a few fading candidates. An almost invisible new neighbour
    -- must not immediately evict a fully visible edge from the same slot.
    local cap=limit+math_min(limit,6)
    local graph=tm.graph
    local feather=graph and graph.net_feather or .45
    local clearance=graph and graph.net_guard>0 and B and B.particle_graph_clearance
    local function support(d2)
        local u=sat01((1-math_sqrt(d2)/reach)/feather)
        return u*u*(3-2*u)
    end
    -- Reverse insertion keeps each cell in emission order. Merge just the
    -- first 'cap' matches, independent of which cell a point occupies.
    local cells,following,skip,nbrs={},{},{},{}
    for i=pcnt,1,-1 do
        local a=plist[i]
        local batch=(cfg and cfg[1]==1) and a.batch or 0
        local grid=cells[batch]
        if not grid then grid={} cells[batch]=grid end
        local x,y,z=math_floor(a.x/reach),math_floor(a.y/reach),planar and 0 or math_floor(a.z/reach)
        local near={}
        nbrs[i]=near
        for cx=x-1,x+1 do
            local column=grid[cx]
            if column then
                for cy=y-1,y+1 do
                    local row=column[cy]
                    if row then
                        for cz=z-zrange,z+zrange do
                            local j=row[cz]
                            while j and (not near[cap] or j<near[cap]) do
                                local b=plist[j]
                                local dx,dy,dz=a.x-b.x,a.y-b.y,planar and 0 or a.z-b.z
                                local d2=dx*dx+dy*dy+dz*dz
                                if d2>1e-4 and d2<=r2_max then
                                    local k=math_min(#near+1,cap)
                                    while k>1 and near[k-1]>j do near[k]=near[k-1] k=k-1 end
                                    near[k]=j
                                    j=following[j]
                                else
                                    j=skip[j]
                                end
                            end
                        end
                    end
                end
            end
        end
        local budget=limit
        for k,j in ipairs(near) do
            local b=plist[j]
            local dx,dy,dz=a.x-b.x,a.y-b.y,planar and 0 or a.z-b.z
            local weight=math_min(budget,support(dx*dx+dy*dy+dz*dz))
            near[-j]=weight
            budget=budget-weight
            if budget<=0 then
                for r=#near,k+1,-1 do near[r]=nil end
                break
            end
        end
        local column=grid[x]
        if not column then column={} grid[x]=column end
        local row=column[y]
        if not row then row={} column[y]=row end
        local j=row[z]
        if j then
            local b=plist[j]
            following[i]=j
            if a.x==b.x and a.y==b.y and (planar or a.z==b.z) then skip[i]=skip[j] else skip[i]=j end
        end
        row[z]=i
    end
    if fill then
        local max_a, m_alp = math_max(tm.mesh_area or 14000.0, 10.0), tm.mesh_alpha or 0.32
        if stamp then m_alp=safe_clamp(stamp[5],0,100,100)*.01 end
        for i = 1, pcnt do
            local ni = nbrs[i]
            local nn = #ni
            if nn >= 2 then
                local pa = plist[i]
                for a_i = 1, nn - 1 do
                    local pb = plist[ni[a_i]]
                    for b_i = a_i + 1, nn do
                        local pc = plist[ni[b_i]]
                        local dx, dy, dz = pb.x - pc.x, pb.y - pc.y, pb.z - pc.z
                        local bc2=dx*dx+dy*dy+(planar and 0 or dz*dz)
                        if bc2<r2_max then
                            local ex1, ey1, ez1 = pb.x - pa.x, pb.y - pa.y, pb.z - pa.z
                            local ex2, ey2, ez2 = pc.x - pa.x, pc.y - pa.y, pc.z - pa.z
                            local cx_t = ey1 * ez2 - ez1 * ey2
                            local cy_t = ez1 * ex2 - ex1 * ez2
                            local cz_t = ex1 * ey2 - ey1 * ex2
                            local area = planar and .5*math_abs(cz_t) or 0.5 * math_sqrt(cx_t * cx_t + cy_t * cy_t + cz_t * cz_t)
                            if area > 1.0 and (cfg or area <= max_a) then
                                local fade=cfg and cfg[2] or max_a
                                local factor=fade==0 and 1 or (fade>0 and sat01(1-area/fade) or sat01(-area/fade))
                                local alpha=cfg and cfg[4]==0 and 1 or math_min(pa.a,pb.a,pc.a)
                                local life=(pa.age_u+pb.age_u+pc.age_u)/3
                                local visibility=math_min(ni[-ni[a_i]],ni[-ni[b_i]],support(bc2))
                                if clearance then visibility=visibility*clearance(graph,pa,pb,pc) end
                                local af = visibility * factor * alpha * (m_alp + (cfg and cfg[3] and (sat01(cfg[3]*0.01)-m_alp)*life or 0))
                                if af > 0.0001 then
                                    local r,g,b=tm.mr,tm.mg,tm.mb
                                    if stamp then r,g,b=hex_rgb01(math_floor(safe_clamp(stamp[6],0,16777215,0xff0000))) end
                                    if cfg and #cfg>4 then
                                        local idx=(pa.id*17+pb.id*11+pc.id*23)%(#cfg-4)
                                        r,g,b=hex_rgb01(math_floor(math_abs(cfg[5+idx])))
                                    end
                                    mvn = push_tri_col(mesh_verts, mvn, pa.x, pa.y, pa.z, pb.x, pb.y, pb.z, pc.x, pc.y, pc.z, r, g, b, af)
                                    if mvn>=12288 then
                                        obj.drawpoly(mesh_verts,3,1)
                                        mesh_verts,mvn={},0
                                    end
                                end
                            end
                        end
                    end
                end
            end
        end
    end
    if mvn>0 then obj.drawpoly(mesh_verts,3,1) end
    if stamp or C.link_on then
        for i=1,pcnt do
            local a=plist[i]
            for _,j in ipairs(nbrs[i]) do
                local b=plist[j]
                local dx,dy,dz=a.x-b.x,a.y-b.y,a.z-b.z
                local d2=dx*dx+dy*dy+(planar and 0 or dz*dz)
                local f=nbrs[i][-j]
                if clearance then f=f*clearance(graph,a,b) end
                if stamp then
                    local length=math_sqrt(d2)
                    local edges=C.stamps
                    edges.length=edges.length+length
                    local opacity=(cfg and cfg[4]==0) and 1 or math_min(a.a,b.a)
                    edges.segments[#edges.segments+1]={a.x,a.y,a.z,-dx,-dy,-dz,length,opacity*f}
                elseif C.link_on then
                    local opacity=(cfg and cfg[4]==0) and 1 or math_min(a.a,b.a)
                    lvn = push_line_quad(line_verts, lvn, a.x, a.y, a.z, b.x, b.y, b.z, lw, tm.lr, tm.lg, tm.lb, opacity * f * (tm.link_alpha or 0.75))
                    if lvn==12288 then
                        obj.drawpoly(line_verts,4,1)
                        line_verts,lvn={},0
                    end
                end
            end
        end
    end
    return line_verts,lvn
end

-- The five bundled custom sources are procedural. Render in the object
-- buffer: clearing the host tempbuffer here would discard earlier particles.
local function figure_name(n)
    return ({"円","四角形","三角形","五角形","六角形","星形"})[1+math_floor(safe_clamp(n,0,5,0))]
end
local function builtin_source(o,ctx,particle)
    local k=C.source_id
    if k==6 or k==7 then
        local size=math_floor(safe_clamp(ctx.track1~=0 and ctx.track1 or 24,1,1024,24))
        local i=(ctx.id-1+math_floor(ctx.time*ctx.track2))%2+1
        if k==6 then
            o.load("figure",figure_name(ctx.figures[i]),ctx.colors[i],size,
                math_max(0,ctx.values[i] or 0))
        else
            o.setfont("",size,ctx.checks[1] and 1 or 0,ctx.colors[i])
            local counter=ctx.checks[2] and ctx.frame or ctx.index
            o.load("text",tostring(math_floor(counter+(ctx.values[1] or 0))))
        end
        return
    end
    local defaults=({
        {200,100,10,0}, {150,260,320,20,85,3,12,4,2},
        {100,30,14,10,14,5,1}, {100,4,1}, {50,12,12,0,1,120,100,100,160,0,0}
    })[k]
    local function arg(i)
        return ctx["track"..i]~=0 and ctx["track"..i] or defaults[i]
    end
    local t1,t2,t3=arg(1),arg(2),arg(3)
    if k==1 and particle and #C.effects==0 and raw_type(o.rand)=="function" then
        -- Positional source 1: submit the spikes directly so the existing
        -- particle target remains intact. Effects need the texture path.
        local p=particle
        local seed=math_floor(B.rand01(C.sd,p.id,53)*2147483647)
        local seq=math_max(0,p.id-1)
        local key=10*math_floor(seq/C.burst_n)+55*(seq%C.burst_n)+seed
        local radius=math_max(0,t1)*.5
        local count=math_min(16384,math_floor(math_max(0,t3))+o.rand(0,math_floor(safe_clamp(ctx.values[1],0,16384,0)),key,0))
        local start=o.rand(0,359,key,1)*DEG2RAD
        local r,g,b=hex_rgb01(ctx.colors[1])
        local verts={}
        local function vertex(x,y)
            local xx,yy,zz=quat_rot(p.qw,p.qx,p.qy,p.qz,x*p.sc,y*p.sc,0)
            verts[#verts+1]={p.x+xx,p.y+yy,p.z+zz,r,g,b,p.a}
        end
        local duration=math_max(0,t2)
        for i=1,count do
            local j=ctx.checks[1] and 1 or i
            local height=o.rand(math_ceil(radius*.5),math_ceil(radius*.8),key,j*2+5)
            local pulse=o.rand(math_ceil(radius*.1),math_ceil(radius*.2),key,j*3+1)
            local rate=o.rand(math_ceil(duration*.1),math_ceil(duration*.2),key,j*7+4)
            local offset=o.rand(0,359,key,j*11+7)*DEG2RAD
            local length=height+pulse*math_sin(offset+rate*ctx.age)
            local angle=start+TWO_PI/count*i
            local c,s=math_cos(angle),math_sin(angle)
            vertex(length*c,length*s)
            vertex(-radius*.15*s,radius*.15*c)
            vertex(radius*.15*s,-radius*.15*c)
            if #verts>=12288 then B.render.drawpoly(o,verts,3,1); verts={} end
        end
        o.load("figure","円",ctx.colors[1],radius*.6)
        if #verts>0 then B.render.drawpoly(o,verts,3,1) end
        return
    end
    local size=k==2 and math_max(t1,t2,t3) or k==5 and ((ctx.values[6]~=0 and ctx.values[6]) or defaults[9]) or t1
    size=math_floor(safe_clamp(size,4,512,100))
    local r,g,b=hex_rgb01(ctx.colors[1])
    local inputs={k,ctx.age,ctx.duration,B.rand01(C.sd,ctx.id,67),r,g,b,size,t1,t2,t3,ctx.time}
    for j=1,8 do
        local val=ctx.values[j]
        if val==0 and not ctx.explicit["arg"..j] then val=nil end
        inputs[12+j]=safe_clamp(val,-1e4,1e4,defaults[j+3] or 0)
    end
    inputs[21],inputs[22],inputs[23],inputs[24]=ctx.checks[1] and 1 or 0,ctx.checks[2] and 1 or 0,ctx.figures[1],0
    o.load("figure","四角形",0xffffff,size)
    _abpx(o,"ps_pout_source" .. _sh_sfx,"object","object",inputs,"copy","clamp")
end

local function render_particles(plist, pcnt)
    local function draw_run(vertices,alpha)
        -- The bound object already dispatches once and preserves the host fallback.
        obj.drawpoly(vertices,4,alpha)
    end
    if pcnt <= 0 then return end
    local source = B and B.particle_sources and B.particle_sources[math_floor(safe_clamp(C.source_id,0,999,0))]
    local effect = B and B.particle_effects and B.particle_effects[math_floor(safe_clamp(po_effect_id,0,999,0))]
    if effect then table.insert(C.effects,1,effect) end
    if not source and C.source_id and C.source_id>=1 and C.source_id<=7 then
        source=builtin_source
    end
    if source or #C.effects>0 then
        local original = "cache:aul2_custom_" .. tostring(pid)
        obj.copybuffer(original,"object")
        local args = {po_arg1,po_arg2,po_arg3}
        local fields = {"ox","oy","oz","rx","ry","rz","cx","cy","cz",
                        "zoom","aspect","sx","sy","sz","alpha"}
        local saved = {}
        for _,k in ipairs(fields) do saved[k] = obj[k] end
        local options = {"blend","billboard","culling","drawtarget"}
        local saved_opts = {}
        for _,k in ipairs(options) do saved_opts[k] = obj.getoption(k) end
        local function restore()
            for _,k in ipairs(fields) do
                if saved[k] ~= nil and obj[k] ~= saved[k] then obj[k] = saved[k] end
            end
            for _,k in ipairs(options) do
                if saved_opts[k] ~= nil and obj.getoption(k) ~= saved_opts[k] then
                    obj.setoption(k,saved_opts[k])
                end
            end
        end
        local rad_to_deg = 180 / math_pi
        local motion=C.plan and C.plan.motion
        local shared,leader={},{}
        if motion and motion.fxsync then
            -- Z sorting changes with the camera. Choose the same emitting
            -- member as the random source even when drawing in reverse.
            for j=1,pcnt do
                local p=plist[j]
                local group=p.batch+1
                if not leader[group] or p.id<leader[group].id then leader[group]=p end
            end
        end
        -- The legacy source panel sampled its three controls on the frame
        -- grid. Cache only requested samples, never an entire movie.
        local positional=motion and motion.positional and motion.positional[1]==1
        local samples={}
        local ranges=C.plan and C.plan.ranges
        local function params(ctx,j)
            local v={}
            if ranges then
                for k,r in ipairs(ranges) do
                    if r[1]==j then
                        local x=r[3]+(r[4]-r[3])*B.rand01(C.sd,ctx.id,100+k)
                        if r.component then
                            local list=raw_type(v[r[2]])=="table" and v[r[2]] or {}
                            list[r.component]=x
                            v[r[2]]=list
                        else v[r[2]]=x end
                    end
                end
            end
            ctx.slot,ctx.params=j,v
        end
        local active_particle, active_copies = nil, 0
        local function draw_copy(dx,dy,dz,scale,alpha,rx,ry,rz)
            if active_copies>=16 or not active_particle then return false end
            active_copies=active_copies+1
            obj.draw(active_particle.x+safe_clamp(dx,-1e6,1e6,0),
                active_particle.y+safe_clamp(dy,-1e6,1e6,0),active_particle.z+safe_clamp(dz,-1e6,1e6,0),
                active_particle.sc*safe_clamp(scale,0,100,1),active_particle.a*safe_clamp(alpha,0,1,1),
                active_particle.rx*rad_to_deg+safe_clamp(rx,-1e6,1e6,0),
                active_particle.ry*rad_to_deg+safe_clamp(ry,-1e6,1e6,0),
                active_particle.rz*rad_to_deg+safe_clamp(rz,-1e6,1e6,0))
            return true
        end
        for i=1,pcnt do
            local particle = plist[i]
            local t = (C.relative and C.relative~=0) and particle.age or C.t_now
            local values = {}
            if raw_type(po_args)=="table" then
                for k,v in pairs(po_args) do values[k]=v end
            end
            local ctx = {time=t,frame=math_floor(t*(pipe.fps or 30)+0.5),age=particle.age_u,
                id=particle.id,particle_id=particle.id,batch=particle.batch,
                values=values,colors={po_col1,po_col2},random={},
                checks={false,false}, figures={0,0}, explicit=particle.inputs or {},
                duration=particle.duration or C.life, fps=pipe.fps or 30,
                index=particle.id-1, x=particle.x, y=particle.y, z=particle.z}
            local sampleTime=t
            if positional then
                local last=safe_clamp(obj.totalframe,0,10000000,0)
                local frame=C.relative==1 and ctx.age*last or t*ctx.fps
                sampleTime=math_floor(math_max(0,math_min(last,frame))+.5)*(1/ctx.fps)
            end
            local row=samples[sampleTime]
            if not row then
                row={}
                for k=1,3 do
                    local ok,value=pcall(obj.getvalue,"track.po_arg"..k,sampleTime)
                    row[k]=safe_clamp(ok and value or args[k],-9999,9999,0)
                end
                if positional or C.relative==0 then samples[sampleTime]=row end
            end
            ctx.track1,ctx.track2,ctx.track3=row[1],row[2],row[3]
            if raw_type(po_ranges)=="table" then
                for k=1,16 do
                    local range=po_ranges[k]
                    if raw_type(range)=="table" and #range==2 then
                        local lo,hi=safe_clamp(range[1],-1e6,1e6,0),safe_clamp(range[2],-1e6,1e6,0)
                        local u=B.rand01(C.sd,particle.id,k)
                        ctx.random[k]=lo+(hi-lo)*u
                    end
                end
            end
            -- Expose callback arguments without exceeding Script2's control limit.
            local e=particle.inputs
            if e then
                for k=1,3 do
                    local v=e["src"..k]
                    if v then ctx["track"..k]=safe_clamp(v,-9999,9999,0) end
                end
                for k=1,8 do
                    local v=e["arg"..k]
                    if v then values[k]=v end
                end
                for k=1,2 do
                    ctx.figures[k]=math_floor(safe_clamp(e["figure"..k],0,255,0))
                    local v=e["color"..k]
                    if v then ctx.colors[k]=math_floor(safe_clamp(v,0,16777215,0)) end
                    ctx.checks[k]=(e["flag"..k] or 0)~=0
                end
                for k=1,16 do
                    local v=e["random"..k]
                    if v then ctx.random[k]=v end
                end
            end
            -- Argument order is track 1..3, eight values, two colors, two figures and two flags.
            if motion and motion.uses then
                local mask=motion.uses
                for k=1,3 do if mask[k]==0 then ctx["track"..k]=0 end end
                for k=1,8 do if mask[k+3]==0 then values[k]=0 end end
                for k=1,2 do
                    if mask[k+11]==0 then ctx.colors[k]=0xffffff end
                    if mask[k+13]==0 then ctx.figures[k]=0 end
                    if mask[k+15]==0 then ctx.checks[k]=false end
                end
            end
            active_particle, active_copies = particle, 0
            ctx.draw=draw_copy
            obj.copybuffer("object",original)
            if particle.aspect then obj.aspect=particle.aspect end
            local ok=true
            if source and source~=builtin_source and motion and motion.positional and motion.positional[1]==1 then
                -- Original parameter order, passed only to a callback supplied by the running project.
                local seq=math_max(0,particle.id-1)
                local args={ctx.track1,ctx.track2,ctx.track3}
                for k=1,8 do args[3+k]=ctx.values[k] or 0 end
                for k=1,2 do
                    args[11+k]=ctx.colors[k]
                    args[13+k]=figure_name(ctx.figures[k])
                    args[15+k]=ctx.checks[k] and 1 or 0
                end
                local mask=motion.uses
                local n=0
                for k=1,17 do
                    if not mask or mask[k]==1 then n=n+1; args[n]=args[k] end
                end
                ok=pcall(source,particle.age,C.t_now-particle.age,ctx.duration,math_floor(seq/C.burst_n),
                    seq%C.burst_n,math_floor(B.rand01(C.sd,particle.id,53)*2147483647),unpack(args,1,n))
            elseif source==builtin_source and positional then
                ok=pcall(source,obj,ctx,particle)
            elseif source then
                ok=pcall(source,obj,ctx)
            end
            for j=1,#C.effects do
                if not ok then break end
                if motion and (motion.fxsync or motion.fxlink) then
                    local mode=stage_mode(motion.fxlink,j)
                    local group=particle.batch+1
                    local original_id,original_random=ctx.id,ctx.random
                    local old_u,old_t,old_f=ctx.age,ctx.time,ctx.frame
                    if mode~=0 then
                        ctx.age=linked_progress(mode,old_u,ctx.duration,particle.scatter_at)
                        ctx.time=ctx.age*ctx.duration
                        ctx.frame=math_floor(ctx.time*ctx.fps+.5)
                    end
                    if stage_mode(motion.fxsync,j)==1 then
                        ctx.random={}
                        if not shared[group] then
                            local sample={}
                            local first=leader[group]
                            for k=1,16 do
                                local val=first.inputs and first.inputs["random"..k]
                                local bounds=raw_type(po_ranges)=="table" and po_ranges[k]
                                if val~=nil then sample[k]=val
                                elseif raw_type(bounds)=="table" and #bounds==2 then
                                    local lo=safe_clamp(bounds[1],-1e6,1e6,0)
                                    local hi=safe_clamp(bounds[2],-1e6,1e6,0)
                                    sample[k]=lo+(hi-lo)*B.rand01(C.sd,first.id,k)
                                end
                            end
                            shared[group]=sample
                        end
                        for k=1,16 do ctx.random[k]=shared[group][k] end
                        ctx.id=group
                    end
                    params(ctx,j)
                    ok=pcall(C.effects[j],obj,ctx)
                    ctx.age,ctx.time,ctx.frame=old_u,old_t,old_f
                    ctx.id,ctx.random=original_id,original_random
                else
                    params(ctx,j)
                    ok = pcall(C.effects[j],obj,ctx)
                end
            end
            if not ok then
                obj.copybuffer("object",original)
                restore()
            elseif saved_opts.drawtarget and obj.getoption("drawtarget") ~= saved_opts.drawtarget then
                obj.setoption("drawtarget",saved_opts.drawtarget)
            end
            if not ok or not ctx.replace then
                obj.draw(particle.x,particle.y,particle.z,particle.sc,particle.a,
                    particle.rx*rad_to_deg,particle.ry*rad_to_deg,particle.rz*rad_to_deg)
            end
            if ok then restore() end
        end
        obj.copybuffer("object",original)
        return
    end
    local srcm = C.srcm
    local src_mode = srcm and srcm.type or -1
    local cut_sh = (srcm and srcm.cut_shape) or 0

    -- External backface image cache (ls_bimg)
    local back_img_cache = nil
    if C.two_sided and C.back_img ~= "" then
        if require("aul2box").load_material(obj, C.back_img) then
            back_img_cache = "cache:aul2_po_bimg_" .. tostring(pid)
            obj.copybuffer(back_img_cache, "object")
        end
    end

    -- Camera-facing billboard basis (ro_mode == 1)
    local is_bb = (C.o_mode == 1)
    local bb_rx, bb_ry, bb_rz = 1.0, 0.0, 0.0
    local bb_dx, bb_dy, bb_dz = 0.0, 1.0, 0.0
    if is_bb then
        if raw_type(obj.getoption) == "function" then
            local ok_c, cam = pcall(obj.getoption, "camera_param")
            if ok_c and raw_type(cam) == "table" then
                local fx = safe_clamp(cam.tx, -1e7, 1e7, 0.0) - safe_clamp(cam.x, -1e7, 1e7, 0.0)
                local fy = safe_clamp(cam.ty, -1e7, 1e7, 0.0) - safe_clamp(cam.y, -1e7, 1e7, 0.0)
                local fz = safe_clamp(cam.tz, -1e7, 1e7, 0.0) - safe_clamp(cam.z, -1e7, 1e7, -1024.0)
                local fl = math_sqrt(fx * fx + fy * fy + fz * fz)
                if fl > 1e-4 then
                    fx, fy, fz = fx / fl, fy / fl, fz / fl
                    local ux = safe_clamp(cam.ux, -1e4, 1e4, 0.0)
                    local uy = safe_clamp(cam.uy, -1e4, 1e4, -1.0)
                    local uz = safe_clamp(cam.uz, -1e4, 1e4, 0.0)
                    local ul = math_sqrt(ux * ux + uy * uy + uz * uz)
                    if ul <= 1e-4 then ux, uy, uz = 0.0, -1.0, 0.0 else ux, uy, uz = ux / ul, uy / ul, uz / ul end
                    local rx_b = fy * uz - fz * uy
                    local ry_b = fz * ux - fx * uz
                    local rz_b = fx * uy - fy * ux
                    local rl = math_sqrt(rx_b * rx_b + ry_b * ry_b + rz_b * rz_b)
                    if rl > 1e-4 then
                        rx_b, ry_b, rz_b = rx_b / rl, ry_b / rl, rz_b / rl
                        local dx_b = fy * rz_b - fz * ry_b
                        local dy_b = fz * rx_b - fx * rz_b
                        local dz_b = fx * ry_b - fy * rx_b
                        local dl = math_sqrt(dx_b * dx_b + dy_b * dy_b + dz_b * dz_b)
                        if dl > 1e-4 then
                            bb_rx, bb_ry, bb_rz = rx_b, ry_b, rz_b
                            bb_dx, bb_dy, bb_dz = dx_b / dl, dy_b / dl, dz_b / dl
                        end
                    end
                end
            end
        end
        local orx = safe_clamp(obj.rx, -1e5, 1e5, 0.0) * DEG2RAD
        local ory = safe_clamp(obj.ry, -1e5, 1e5, 0.0) * DEG2RAD
        local orz = safe_clamp(obj.rz, -1e5, 1e5, 0.0) * DEG2RAD
        if math_abs(orx) + math_abs(ory) + math_abs(orz) > 1e-4 then
            local oqw, oqx, oqy, oqz = quat_from_euler_b(orx, ory, orz)
            bb_rx, bb_ry, bb_rz = quat_rot(oqw, -oqx, -oqy, -oqz, bb_rx, bb_ry, bb_rz)
            bb_dx, bb_dy, bb_dz = quat_rot(oqw, -oqx, -oqy, -oqz, bb_dx, bb_dy, bb_dz)
        end
    end

    local function eval_quad_basis(p)
        if is_bb then
            local cr, sr = math_cos(p.roll or 0.0), math_sin(p.roll or 0.0)
            return bb_rx * cr + bb_dx * sr, bb_ry * cr + bb_dy * sr, bb_rz * cr + bb_dz * sr,
                  -bb_rx * sr + bb_dx * cr, -bb_ry * sr + bb_dy * cr, -bb_rz * sr + bb_dz * cr, false
        end
        local rx, ry, rz = quat_rot(p.qw, p.qx, p.qy, p.qz, 1.0, 0.0, 0.0)
        local dx, dy, dz = quat_rot(p.qw, p.qx, p.qy, p.qz, 0.0, 1.0, 0.0)
        local nz = rx * dy - ry * dx
        return rx, ry, rz, dx, dy, dz, (C.two_sided and nz < 0.0)
    end

    local function push_sub_quad(rv, rn, px, py, pz, rx, ry, rz, dx, dy, dz, lx0, lx1, ly0, ly1, su0, su1, sv0, sv1)
        rv[rn + 1] = { px + rx * lx0 + dx * ly0, py + ry * lx0 + dy * ly0, pz + rz * lx0 + dz * ly0, su0, sv0 }
        rv[rn + 2] = { px + rx * lx1 + dx * ly0, py + ry * lx1 + dy * ly0, pz + rz * lx1 + dz * ly0, su1, sv0 }
        rv[rn + 3] = { px + rx * lx1 + dx * ly1, py + ry * lx1 + dy * ly1, pz + rz * lx1 + dz * ly1, su1, sv1 }
        rv[rn + 4] = { px + rx * lx0 + dx * ly1, py + ry * lx0 + dy * ly1, pz + rz * lx0 + dz * ly1, su0, sv1 }
        return rn + 4
    end

    local function push_particle_quads(rv, rn, p, sw, sh, rx, ry, rz, dx, dy, dz, u0, u1, v0, v1, is_back)
        if p.aspect then
            sw=sw*(1-math_max(0,p.aspect))
            sh=sh*(1+math_min(0,p.aspect))
        end
        local uL = (is_back and C.back_flip) and u1 or u0
        local uR = (is_back and C.back_flip) and u0 or u1
        local sm = C.sub_anim
        if sm == 14 then
            -- 砕け散る: 2x2 flying fragments
            local sp = smoothstep01(((p.age_u or 0.0) - 0.25) / 0.75)
            local dist_f = sp * (sw + sh) * (0.45 + C.sub_amp * 0.015)
            local fsc = math_max(0.15, 1.0 - 0.55 * sp)
            local du_h, dv_h = (uR - uL) * 0.5, (v1 - v0) * 0.5
            local hw_q, hh_q = sw * 0.5 * fsc, sh * 0.5 * fsc
            for gy = 0, 1 do
                for gx = 0, 1 do
                    local sx_s = (gx == 0) and -1.0 or 1.0
                    local sy_s = (gy == 0) and -1.0 or 1.0
                    local cx_l = sx_s * (sw * 0.5 + dist_f * (0.7 + ((p.id + gx * 3 + gy * 7) % 5) * 0.14))
                    local cy_l = sy_s * (sh * 0.5 + dist_f * (0.7 + ((p.id + gx * 5 + gy * 11) % 5) * 0.14)) + sp * sp * C.sub_amp * 0.45
                    rn = push_sub_quad(rv, rn, p.x, p.y, p.z, rx, ry, rz, dx, dy, dz,
                        cx_l - hw_q, cx_l + hw_q, cy_l - hh_q, cy_l + hh_q,
                        uL + gx * du_h, uL + (gx + 1) * du_h, v0 + gy * dv_h, v0 + (gy + 1) * dv_h)
                end
            end
            return rn
        elseif sm == 16 then
            -- リール回転: seamless vertical UV scroll
            local spd_r = C.sub_freq * 0.45 * (0.4 + C.sub_amp * 0.015)
            local vs = ((p.age or 0.0) * spd_r + ((p.id * 37) % 100) * 0.01) % 1.0
            local split_y = -sh + 2.0 * sh * (1.0 - vs)
            local vm = v0 + (v1 - v0) * vs
            if vs < 0.995 then
                rn = push_sub_quad(rv, rn, p.x, p.y, p.z, rx, ry, rz, dx, dy, dz, -sw, sw, -sh, split_y, uL, uR, vm, v1)
            end
            if vs > 0.005 then
                rn = push_sub_quad(rv, rn, p.x, p.y, p.z, rx, ry, rz, dx, dy, dz, -sw, sw, split_y, sh, uL, uR, v0, vm)
            end
            return rn
        elseif sm == 17 then
            -- 万華鏡: 4-way mirrored kaleidoscope quadrants
            local pulse = 1.0 + math_sin((p.age or 0.0) * C.sub_freq * TWO_PI + p.id) * (C.sub_amp * 0.003)
            local qx, qy = sw * pulse, sh * pulse
            rn = push_sub_quad(rv, rn, p.x, p.y, p.z, rx, ry, rz, dx, dy, dz, -qx, 0.0, -qy, 0.0, uL, uR, v0, v1)
            rn = push_sub_quad(rv, rn, p.x, p.y, p.z, rx, ry, rz, dx, dy, dz,  0.0, qx, -qy, 0.0, uR, uL, v0, v1)
            rn = push_sub_quad(rv, rn, p.x, p.y, p.z, rx, ry, rz, dx, dy, dz, -qx, 0.0,  0.0, qy, uL, uR, v1, v0)
            rn = push_sub_quad(rv, rn, p.x, p.y, p.z, rx, ry, rz, dx, dy, dz,  0.0, qx,  0.0, qy, uR, uL, v1, v0)
            return rn
        elseif sm == 18 then
            -- 格子マスク: per-particle NxN grid mask dissolve/reveal
            local gn = (pcnt > 320) and 2 or 3
            local cw_g, ch_g = (2.0 * sw) / gn, (2.0 * sh) / gn
            local du_g2, dv_g2 = (uR - uL) / gn, (v1 - v0) / gn
            local env_g = (1.0 - math_abs((p.age_u or 0.5) * 2.0 - 1.0)) * (1.1 + C.sub_amp * 0.01)
            for gy = 0, gn - 1 do
                for gx = 0, gn - 1 do
                    local ct = ((p.id * 73 + gy * 19 + gx * 31) % 97) / 97.0
                    local vis = smoothstep01((env_g - ct * 0.65) / 0.35)
                    if vis > 0.04 then
                        local cx_g = -sw + (gx + 0.5) * cw_g
                        local cy_g = -sh + (gy + 0.5) * ch_g
                        local hw_c, hh_c = cw_g * 0.5 * vis, ch_g * 0.5 * vis
                        rn = push_sub_quad(rv, rn, p.x, p.y, p.z, rx, ry, rz, dx, dy, dz,
                            cx_g - hw_c, cx_g + hw_c, cy_g - hh_c, cy_g + hh_c,
                            uL + gx * du_g2, uL + (gx + 1) * du_g2, v0 + gy * dv_g2, v0 + (gy + 1) * dv_g2)
                    end
                end
            end
            return rn
        end
        return push_sub_quad(rv, rn, p.x, p.y, p.z, rx, ry, rz, dx, dy, dz, -sw, sw, -sh, sh, uL, uR, v0, v1)
    end

    local function eval_bucket_tint(b)
        local bu = (C.n_buckets > 1) and ((b - 1) / (C.n_buckets - 1)) or 0.0
        local fx_m, fx_v = 0.0, 0.0
        if C.fx_type == 1 then fx_m, fx_v = 1.0, C.fx_amt * bu
        elseif C.fx_type == 2 then fx_m, fx_v = 2.0, C.fx_amt * bu
        elseif C.fx_type == 3 then fx_m, fx_v = 1.0, C.fx_amt * (1.0 - bu)
        elseif C.fx_type == 4 then fx_m, fx_v = 2.0, C.fx_amt * (1.0 - bu) end

        if C.col_mode == 1 or C.col_mode == 3 then
            local tr, tg, tb = oklab_mix_rgb(C.c0r, C.c0g, C.c0b, C.c1r, C.c1g, C.c1b, bu)
            return tr, tg, tb, C.col_mix, fx_m, fx_v
        elseif C.col_mode == 2 then
            local tr, tg, tb = spectrum_rgb(bu)
            return tr, tg, tb, C.col_mix, fx_m, fx_v
        elseif C.col_mode == 4 and C.bus_pal and #C.bus_pal > 0 then
            local pe = C.bus_pal[math_max(1, math_min(#C.bus_pal, math_floor(bu * (#C.bus_pal - 0.001)) + 1))]
            return pe.r or 1.0, pe.g or 1.0, pe.b or 1.0, C.col_mix, fx_m, fx_v
        elseif C.col_mode == 5 and C.col_list and #C.col_list > 0 then
            local tr, tg, tb = sample_col_list(C.col_list, bu)
            return tr, tg, tb, C.col_mix, fx_m, fx_v
        elseif C.on_bounce and b == C.n_buckets and C.n_buckets > 1 then
            return C.c1r, C.c1g, C.c1b, math_max(C.col_mix, 0.75), fx_m, fx_v
        end
        return 1.0, 1.0, 1.0, 0.0, fx_m, fx_v
    end

    -- Mode 3: Platonic Solids / Flapping Petals-Butterflies / Thick Extruded Sprite
    if src_mode == 3 then
        local solid_t = srcm.solid or 1
        if solid_t == 5 then
            -- 押出立体: 5-slice alpha-aware 3D extruded sprite
            local body_buf = pipe.src_cache
            if has_ps then
                body_buf = "cache:aul2_po_ext_" .. tostring(pid)
                obj.copybuffer("object", pipe.src_cache)
                pcall(_abpx, obj, "ps_pout_tint" .. _sh_sfx, "object", pipe.src_cache, {
                    srcm.fr or 0.35, srcm.fg or 0.78, srcm.fb or 0.98, 0.35, 0.0, 0.58, 0.0, 0.0, C.w, C.h, 0.0, 0.0
                }, "copy", "clamp")
                obj.copybuffer(body_buf, "object")
            end
            local body_v, bvn = {}, 0
            local cap_v, cvn = {}, 0
            local thick_base = math_max(6.0, math_min(C.hw, C.hh) * 0.28)
            for i = 1, pcnt do
                local p = plist[i]
                local sw, sh = C.hw * p.sc, C.hh * p.sc
                local rx, ry, rz, dx, dy, dz, is_back = eval_quad_basis(p)
                local nx, ny, nz = quat_rot(p.qw, p.qx, p.qy, p.qz, 0.0, 0.0, 1.0)
                local sgn_z = (nz >= 0.0) and -1.0 or 1.0
                local dz_step = thick_base * p.sc * 0.5
                for sl = -2, 1 do
                    local off = sl * dz_step * sgn_z
                    local p_sl = { x = p.x + nx * off, y = p.y + ny * off, z = p.z + nz * off, id = p.id, age = p.age, age_u = p.age_u }
                    bvn = push_particle_quads(body_v, bvn, p_sl, sw, sh, rx, ry, rz, dx, dy, dz, 0.0, 1.0, 0.0, 1.0, is_back)
                end
                local off_f = 2.0 * dz_step * sgn_z
                local p_cap = { x = p.x + nx * off_f, y = p.y + ny * off_f, z = p.z + nz * off_f, id = p.id, age = p.age, age_u = p.age_u }
                cvn = push_particle_quads(cap_v, cvn, p_cap, sw, sh, rx, ry, rz, dx, dy, dz, 0.0, 1.0, 0.0, 1.0, is_back)
            end
            if bvn >= 4 then
                obj.copybuffer("object", body_buf)
                obj.drawpoly(body_v, 4, C.g_alpha * 0.92)
            end
            if cvn >= 4 then
                obj.copybuffer("object", pipe.src_cache)
                obj.drawpoly(cap_v, 4, C.g_alpha)
            end
            return
        elseif solid_t == 4 then
            -- 花弁蝶: 3D curved flapping wing/petal meshes
            local rad_base = math_max(C.hw, C.hh) * 0.78
            local lx, ly, lz = -0.42, -0.58, -0.70
            local wing_verts, wvn = {}, 0
            for i = 1, pcnt do
                local p = plist[i]
                local sr = rad_base * p.sc
                local cr, cg, cb = srcm.fr or 0.96, srcm.fg or 0.56, srcm.fb or 0.78
                if C.col_mode == 1 or C.col_mode == 3 then
                    cr, cg, cb = oklab_mix_rgb(C.c0r, C.c0g, C.c0b, C.c1r, C.c1g, C.c1b, p.age_u or 0.5)
                elseif C.col_mode == 2 then
                    cr, cg, cb = spectrum_rgb(p.age_u or 0.0)
                elseif C.col_mode == 4 and C.bus_pal and #C.bus_pal > 0 then
                    local pe = C.bus_pal[math_max(1, math_min(#C.bus_pal, math_floor((p.age_u or 0.0) * (#C.bus_pal - 0.001)) + 1))]
                    cr, cg, cb = pe.r or cr, pe.g or cg, pe.b or cb
                elseif C.col_mode == 5 and C.col_list and #C.col_list > 0 then
                    cr, cg, cb = sample_col_list(C.col_list, p.age_u or 0.0)
                end
                local flap = math_sin(C.t_now * (5.5 + (p.id % 5) * 0.85) + p.id * 1.618) * 0.92
                local cf, sf = math_cos(flap), math_sin(flap)
                local b0x, b0y, b0z = quat_rot(p.qw, p.qx, p.qy, p.qz, 0.0, -sr * 0.72, 0.0)
                local b1x, b1y, b1z = quat_rot(p.qw, p.qx, p.qy, p.qz, 0.0,  sr * 0.65, 0.0)
                local bx0, by0, bz0 = p.x + b0x, p.y + b0y, p.z + b0z
                local bx1, by1, bz1 = p.x + b1x, p.y + b1y, p.z + b1z
                for side = -1, 1, 2 do
                    local w1x, w1y, w1z = quat_rot(p.qw, p.qx, p.qy, p.qz, side * sr * 1.15 * cf, -sr * 0.42, sr * 1.15 * sf)
                    local w2x, w2y, w2z = quat_rot(p.qw, p.qx, p.qy, p.qz, side * sr * 0.88 * cf,  sr * 0.48, sr * 0.72 * sf - sr * 0.14)
                    local px1, py1, pz1 = p.x + w1x, p.y + w1y, p.z + w1z
                    local px2, py2, pz2 = p.x + w2x, p.y + w2y, p.z + w2z
                    local ux, uy, uz = px1 - bx0, py1 - by0, pz1 - bz0
                    local vx_f, vy_f, vz_f = px2 - bx0, py2 - by0, pz2 - bz0
                    local nx, ny, nz = uy * vz_f - uz * vy_f, uz * vx_f - ux * vz_f, ux * vy_f - uy * vx_f
                    local nl = math_sqrt(nx * nx + ny * ny + nz * nz) + 1e-6
                    local sh1 = 0.35 + 0.75 * math_abs((nx * lx + ny * ly + nz * lz) / nl)
                    local sh2 = sat01(sh1 * 0.86)
                    wvn = push_tri_col(wing_verts, wvn, bx0, by0, bz0, px1, py1, pz1, px2, py2, pz2,
                        sat01(cr * sh1), sat01(cg * sh1), sat01(cb * sh1), p.a)
                    wvn = push_tri_col(wing_verts, wvn, bx0, by0, bz0, px2, py2, pz2, bx1, by1, bz1,
                        sat01(cr * sh2), sat01(cg * sh2), sat01(cb * sh2), p.a)
                end
            end
            if wvn >= 3 then obj.drawpoly(wing_verts, 3, 1.0) end
            return
        end

        local pdef = PLATONIC_DATA[solid_t] or PLATONIC_DATA[1]
        local pvs, pfs = pdef.v, pdef.f
        local rad_base = math_max(C.hw, C.hh) * 0.65
        local lx, ly, lz = -0.45, -0.58, -0.68
        local solid_verts, svn = {}, 0
        for i = 1, pcnt do
            local p = plist[i]
            local sr = rad_base * p.sc
            local cr, cg, cb = srcm.fr or 0.35, srcm.fg or 0.78, srcm.fb or 0.98
            if C.col_mode == 1 or C.col_mode == 3 then
                cr, cg, cb = oklab_mix_rgb(C.c0r, C.c0g, C.c0b, C.c1r, C.c1g, C.c1b, p.age_u or 0.5)
            elseif C.col_mode == 2 then
                cr, cg, cb = spectrum_rgb(p.age_u or 0.0)
            elseif C.col_mode == 4 and C.bus_pal and #C.bus_pal > 0 then
                local pe = C.bus_pal[math_max(1, math_min(#C.bus_pal, math_floor((p.age_u or 0.0) * (#C.bus_pal - 0.001)) + 1))]
                cr, cg, cb = pe.r or cr, pe.g or cg, pe.b or cb
            elseif C.col_mode == 5 and C.col_list and #C.col_list > 0 then
                cr, cg, cb = sample_col_list(C.col_list, p.age_u or 0.0)
            end
            local tvx, tvy, tvz = {}, {}, {}
            for vi = 1, #pvs do
                local vv = pvs[vi]
                local rx, ry, rz = quat_rot(p.qw, p.qx, p.qy, p.qz, vv[1] * sr, vv[2] * sr, vv[3] * sr)
                tvx[vi], tvy[vi], tvz[vi] = p.x + rx, p.y + ry, p.z + rz
            end
            for fi = 1, #pfs do
                local ff = pfs[fi]
                local i1, i2, i3 = ff[1], ff[2], ff[3]
                local ax, ay, az = tvx[i1], tvy[i1], tvz[i1]
                local bx, by, bz = tvx[i2], tvy[i2], tvz[i2]
                local cx_f, cy_f, cz_f = tvx[i3], tvy[i3], tvz[i3]
                local ux, uy, uz = bx - ax, by - ay, bz - az
                local vx_f, vy_f, vz_f = cx_f - ax, cy_f - ay, cz_f - az
                local nx, ny, nz = uy * vz_f - uz * vy_f, uz * vx_f - ux * vz_f, ux * vy_f - uy * vx_f
                local nl = math_sqrt(nx * nx + ny * ny + nz * nz) + 1e-6
                local shade = 0.25 + 0.85 * math_max(0.0, math_abs((nx * lx + ny * ly + nz * lz) / nl))
                svn = push_tri_col(solid_verts, svn, ax, ay, az, bx, by, bz, cx_f, cy_f, cz_f,
                    sat01(cr * shade), sat01(cg * shade), sat01(cb * shade), p.a)
            end
        end
        if svn >= 3 then obj.drawpoly(solid_verts, 3, 1.0) end
        return
    end

    -- Mode 5: Movie Material (16-bucket quantized movie cache + GPU chroma/color-key)
    if src_mode == 5 then
        local N_VBUCK = 16
        local p_tp = {}
        local t_min, t_max = 1e30, -1e30
        local vpos = srcm.vpos or 0.0
        local vspd = srcm.vspd or 1.0
        local vrp  = srcm.vrand_pos or 0.0
        local vrs  = srcm.vrand_spd or 0.0
        local vsync = srcm.vsync or false
        for i = 1, pcnt do
            local p = plist[i]
            local h1 = ((p.id * 1103515245 + C.sd * 12345) % 65536) / 65536.0
            local h2 = ((p.id * 214013 + C.sd * 2531011) % 65536) / 65536.0
            local sp_i = vspd * (1.0 + (h1 - 0.5) * 2.0 * vrs)
            local tp_i = math_max(0.0, (vsync and C.t_now or (p.age or 0.0)) * sp_i + vpos + h2 * vrp)
            p_tp[i] = tp_i
            if tp_i < t_min then t_min = tp_i end
            if tp_i > t_max then t_max = tp_i end
        end
        local span_v = math_max(t_max - t_min, 1e-4)
        local p_vb = {}
        local vb_used = {}
        local vb_ts = {}
        for i = 1, pcnt do
            local bi = (t_max - t_min < 1e-3) and 1 or math_max(1, math_min(N_VBUCK, math_floor(((p_tp[i] - t_min) / span_v) * (N_VBUCK - 0.001)) + 1))
            p_vb[i] = bi
            vb_used[bi] = true
            vb_ts[bi] = t_min + ((bi - 0.5) / N_VBUCK) * span_v
        end
        local vb_cache, vb_hw, vb_hh = {}, {}, {}
        local vpath = srcm.vid_path or ""
        local vkey_m = srcm.vkey or 0
        for b = 1, N_VBUCK do
            if vb_used[b] then
                local loaded = false
                if vpath ~= "" then
                    local ok_m, res_m = pcall(obj.load, "movie", vpath, math_max(0.0, vb_ts[b] or 0.0))
                    if ok_m and res_m ~= false then loaded = true end
                end
                local cname = "cache:aul2_pm_vid_" .. tostring(b)
                if loaded then
                    obj.copybuffer(cname, "object")
                else
                    obj.copybuffer(cname, pipe.src_cache)
                end
                if vkey_m > 0 and has_ps then
                    _abpx(obj,"ps_pout_vkey" .. _sh_sfx, cname, cname, {
                        vkey_m, srcm.vkr or 0.0, srcm.vkg or 1.0, srcm.vkb or 0.0, srcm.vktol or 0.28, 0.0, 0.0, 0.0
                    }, "copy", "clamp")
                end
                local vw_o, vh_o = obj.getpixel()
                vb_hw[b] = (raw_type(vw_o) == "number" and vw_o >= 1) and (vw_o * 0.5) or C.hw
                vb_hh[b] = (raw_type(vh_o) == "number" and vh_o >= 1) and (vh_o * 0.5) or C.hh
                vb_cache[b] = cname
            end
        end

        local cur_tkey, cur_qa, cur_a = -1, -1, 1.0
        local run_v, rn = {}, 0
        local function bind_vid_tex(vb_i, is_back, b_idx)
            local tkey = vb_i * 100 + (is_back and 50 or 0) + b_idx
            if tkey == cur_tkey then return end
            cur_tkey = tkey
            local base_buf = (is_back and back_img_cache) or vb_cache[vb_i] or pipe.src_cache
            local tr, tg, tb, mix_use, fx_m, fx_v = eval_bucket_tint(b_idx)
            local tw_v, th_v = (vb_hw[vb_i] or C.hw) * 2.0, (vb_hh[vb_i] or C.hh) * 2.0
            if is_back and not back_img_cache and has_ps then
                local mr, mg, mb = C.bkr, C.bkg, C.bkb
                if mix_use > 1e-3 then mr, mg, mb = oklab_mix_rgb(C.bkr, C.bkg, C.bkb, tr, tg, tb, 0.45) end
                _abpx(obj,"ps_pout_tint" .. _sh_sfx, "object", base_buf, {
                    mr, mg, mb, 0.85, 0.0, 1.0, fx_m, fx_v, tw_v, th_v, 0.0, 0.0
                }, "copy", "clamp")
            elseif (mix_use > 1e-3 or fx_v > 1e-4) and has_ps then
                _abpx(obj,"ps_pout_tint" .. _sh_sfx, "object", base_buf, {
                    tr, tg, tb, mix_use, 0.0, 1.0, fx_m, fx_v, tw_v, th_v, 0.0, 0.0
                }, "copy", "clamp")
            else
                obj.copybuffer("object", base_buf)
            end
        end

        local cur_vb, cur_bk, cur_b = -1, false, -1
        for i = 1, pcnt do
            local p = plist[i]
            local vb_i = p_vb[i]
            local sw, sh = (vb_hw[vb_i] or C.hw) * p.sc, (vb_hh[vb_i] or C.hh) * p.sc
            local rx, ry, rz, dx, dy, dz, is_back = eval_quad_basis(p)
            local qa = math_max(1, math_min(255, math_floor(p.a * 255.0 + 0.5)))
            local tkey = vb_i * 100 + (is_back and 50 or 0) + p.b
            if (tkey ~= cur_tkey or qa ~= cur_qa) and rn >= 4 then
                bind_vid_tex(cur_vb, cur_bk, cur_b)
                draw_run(run_v, cur_a)
                run_v, rn = {}, 0
            end
            if rn == 0 then
                cur_vb, cur_bk, cur_b = vb_i, is_back, p.b
                cur_qa = qa
                cur_a = qa / 255.0
                bind_vid_tex(vb_i, is_back, p.b)
            end
            rn = push_particle_quads(run_v, rn, p, sw, sh, rx, ry, rz, dx, dy, dz, 0.0, 1.0, 0.0, 1.0, is_back)
        end
        if rn >= 4 then draw_run(run_v, cur_a) end
        return
    end

    if (src_mode == 0 and srcm.chars and #srcm.chars > 0) or (src_mode == 1 and srcm.files and #srcm.files > 0) then
        -- Unified Z-sorted, per-particle alpha, color/fx tint, shaped cutout & two-sided pipeline
        local items = (src_mode == 0) and srcm.chars or srcm.files
        local n_sp = math_min(#items, srcm.numbered and 500 or 64)
        local resident = {}
        local p_sids = {}
        for i = 1, pcnt do
            local p = plist[i]
            local sid = ((p.id - 1) % n_sp) + 1
            if srcm.numbered and pipe.legacy_sequence and raw_type(obj.rand)=="function" then
                -- V1 selects by the zero-based birth index, independent of
                -- the depth sort and the first visible particle after seeking.
                sid = obj.rand(1,n_sp,0,p.id-1)
            elseif srcm.pick == 1 then
                sid = ((math_floor(p.id * 2654435761) % n_sp) + n_sp) % n_sp + 1
            elseif srcm.pick == 2 then
                sid = math_max(1, math_min(n_sp, math_floor((p.age_u or 0.0) * (n_sp - 0.001)) + 1))
            end
            p_sids[i] = sid
        end
        local sp_hw, sp_hh, sp_cache = {}, {}, {}
        -- A numbered sequence can contain 500 large images. Load on the
        -- first draw of each run and only recycle a slot after flushing.
        local function load_sprite(s)
            local slot=srcm.numbered and (s-1)%16+1 or s
            if resident[slot]~=s then
                resident[slot]=s
                local loaded = false
                if src_mode == 0 then
                    if raw_type(obj.setfont) == "function" then
                        pcall(obj.setfont, srcm.font or "Meiryo", srcm.fsz or 64, 0, srcm.fcol or 0xffffff, 0x000000)
                    end
                    if pcall(obj.load, "text", items[s]) then loaded = true end
                else
                    local ok_i, res_i = pcall(obj.load, "image", items[s])
                    if ok_i and res_i ~= false then loaded = true end
                end
                local cname = "cache:aul2_pm_sp_" .. tostring(slot)
                if loaded then
                    obj.copybuffer(cname, "object")
                else
                    obj.copybuffer(cname, pipe.src_cache)
                end
                if src_mode == 1 and cut_sh > 0 and has_ps then
                    _abpx(obj,"ps_pout_cutout" .. _sh_sfx, cname, cname, { cut_sh, 1.0, 1.0, 0.035 }, "copy", "clamp")
                end
                local sw_o, sh_o = obj.getpixel()
                sp_hw[s] = (raw_type(sw_o) == "number" and sw_o >= 1) and (sw_o * 0.5) or C.hw
                sp_hh[s] = (raw_type(sh_o) == "number" and sh_o >= 1) and (sh_o * 0.5) or C.hh
                sp_cache[s] = cname
            end
        end

        local cur_tex_key = -1
        local cur_qa = -1
        local cur_a = 1.0
        local run_v, rn = {}, 0

        local function bind_sp_tex(sid, is_back, b_idx)
            local tkey = sid * 100 + (is_back and 50 or 0) + b_idx
            if tkey == cur_tex_key then return end
            cur_tex_key = tkey
            load_sprite(sid)
            local base_buf = (is_back and back_img_cache) or sp_cache[sid] or pipe.src_cache
            local tr, tg, tb, mix_use, fx_m, fx_v = eval_bucket_tint(b_idx)
            local tw_s, th_s = (sp_hw[sid] or C.hw) * 2.0, (sp_hh[sid] or C.hh) * 2.0
            if is_back and not back_img_cache and has_ps then
                local mr, mg, mb = C.bkr, C.bkg, C.bkb
                if mix_use > 1e-3 then mr, mg, mb = oklab_mix_rgb(C.bkr, C.bkg, C.bkb, tr, tg, tb, 0.45) end
                _abpx(obj,"ps_pout_tint" .. _sh_sfx, "object", base_buf, {
                    mr, mg, mb, 0.85, 0.0, 1.0, fx_m, fx_v, tw_s, th_s, 0.0, 0.0
                }, "copy", "clamp")
            elseif (mix_use > 1e-3 or fx_v > 1e-4) and has_ps then
                _abpx(obj,"ps_pout_tint" .. _sh_sfx, "object", base_buf, {
                    tr, tg, tb, mix_use, 0.0, 1.0, fx_m, fx_v, tw_s, th_s, 0.0, 0.0
                }, "copy", "clamp")
            else
                obj.copybuffer("object", base_buf)
            end
        end

        local cur_sid, cur_bk, cur_b = -1, false, -1
        for i = 1, pcnt do
            local p = plist[i]
            local sid = p_sids[i]
            local rx, ry, rz, dx, dy, dz, is_back = eval_quad_basis(p)
            local qa = math_max(1, math_min(255, math_floor(p.a * 255.0 + 0.5)))
            local tkey = sid * 100 + (is_back and 50 or 0) + p.b
            if (tkey ~= cur_tex_key or qa ~= cur_qa) and rn >= 4 then
                bind_sp_tex(cur_sid, cur_bk, cur_b)
                draw_run(run_v, cur_a)
                run_v, rn = {}, 0
            end
            if rn == 0 then
                cur_sid, cur_bk, cur_b = sid, is_back, p.b
                cur_qa = qa
                cur_a = qa / 255.0
                bind_sp_tex(sid, is_back, p.b)
            end
            local sw, sh = (sp_hw[sid] or C.hw) * p.sc, (sp_hh[sid] or C.hh) * p.sc
            rn = push_particle_quads(run_v, rn, p, sw, sh, rx, ry, rz, dx, dy, dz, 0.0, 1.0, 0.0, 1.0, is_back)
        end
        if rn >= 4 then
            draw_run(run_v, cur_a)
        end
        return
    end

    -- Default / Grid-Cut / Glass-Droplet: pre-bake used bucket textures, then draw in exact Z-sorted order
    local g_cols = (src_mode == 2) and math_max(1, srcm.cols or 4) or 1
    local g_rows = (src_mode == 2) and math_max(1, srcm.rows or 4) or 1
    local du_g, dv_g = 1.0 / g_cols, 1.0 / g_rows
    local inv_gx = (src_mode == 2) and (1.0 / g_cols) or 1.0
    local inv_gy = (src_mode == 2) and (1.0 / g_rows) or 1.0

    local src_base = pipe.src_cache
    if src_mode == 2 and cut_sh > 0 and has_ps then
        src_base = "cache:aul2_po_cut_" .. tostring(pid)
        obj.copybuffer("object", pipe.src_cache)
        pcall(_abpx, obj, "ps_pout_cutout" .. _sh_sfx, "object", pipe.src_cache, {
            cut_sh, g_cols, g_rows, 0.04
        }, "copy", "clamp")
        obj.copybuffer(src_base, "object")
    end

    local baked_tex = {}
    local function bake_to_cache(cname, sbuf, shader_name, cb)
        obj.copybuffer("object", sbuf)
        pcall(_abpx, obj, shader_name, "object", sbuf, cb, "copy", "clamp")
        obj.copybuffer(cname, "object")
        return cname
    end
    local function get_bucket_tex(is_back, b)
        local key = (is_back and 100 or 0) + b
        local cname = baked_tex[key]
        if cname then return cname end
        local tr, tg, tb, mix_use, fx_m, fx_v = eval_bucket_tint(b)
        if is_back then
            local bsrc = back_img_cache or src_base
            if not back_img_cache and has_ps then
                cname = "cache:aul2_po_b_" .. tostring(b)
                local mr, mg, mb = C.bkr, C.bkg, C.bkb
                if mix_use > 1e-3 then mr, mg, mb = oklab_mix_rgb(C.bkr, C.bkg, C.bkb, tr, tg, tb, 0.45) end
                bake_to_cache(cname, bsrc, "ps_pout_tint" .. _sh_sfx, {
                    mr, mg, mb, 0.85, 0.0, 1.0, fx_m, fx_v, C.w, C.h, 0.0, 0.0
                })
            elseif fx_v > 1e-4 and has_ps then
                cname = "cache:aul2_po_b_" .. tostring(b)
                bake_to_cache(cname, bsrc, "ps_pout_tint" .. _sh_sfx, {
                    tr, tg, tb, 0.0, 0.0, 1.0, fx_m, fx_v, C.w, C.h, 0.0, 0.0
                })
            else
                cname = bsrc
            end
        else
            if src_mode == 4 and has_ps then
                cname = "cache:aul2_po_f_" .. tostring(b)
                local gr = (mix_use > 1e-3) and tr or (srcm.fr or 0.72)
                local gg = (mix_use > 1e-3) and tg or (srcm.fg or 0.90)
                local gb = (mix_use > 1e-3) and tb or (srcm.fb or 1.00)
                bake_to_cache(cname, src_base, "ps_pout_glass" .. _sh_sfx, {
                    srcm.ior or 0.65, srcm.spec or 1.4, srcm.rim or 1.1,
                    gr, gg, gb, math_max(mix_use, 0.35), 0.0
                })
            elseif (mix_use > 1e-3 or fx_v > 1e-4) and has_ps then
                cname = "cache:aul2_po_f_" .. tostring(b)
                bake_to_cache(cname, src_base, "ps_pout_tint" .. _sh_sfx, {
                    tr, tg, tb, mix_use, 0.0, 1.0, fx_m, fx_v, C.w, C.h, 0.0, 0.0
                })
            else
                cname = src_base
            end
        end
        baked_tex[key] = cname
        return cname
    end

    -- Pre-bake used color buckets before drawing so "object" is never clobbered mid-run
    for i = 1, pcnt do
        local p = plist[i]
        local _, _, _, _, _, _, is_back = eval_quad_basis(p)
        get_bucket_tex(is_back, p.b)
    end

    local cur_buf = nil
    local cur_qa = -1
    local cur_a = 1.0
    local run_v, rn = {}, 0
    for i = 1, pcnt do
        local p = plist[i]
        local sw, sh = C.hw * p.sc * inv_gx, C.hh * p.sc * inv_gy
        local rx, ry, rz, dx, dy, dz, is_back = eval_quad_basis(p)
        local tex_buf = get_bucket_tex(is_back, p.b)
        local qa = math_max(1, math_min(255, math_floor(p.a * 255.0 + 0.5)))
        if (tex_buf ~= cur_buf or qa ~= cur_qa) and rn >= 4 then
            draw_run(run_v, cur_a)
            run_v, rn = {}, 0
        end
        if tex_buf ~= cur_buf then
            obj.copybuffer("object", tex_buf)
            cur_buf = tex_buf
        end
        cur_qa = qa
        cur_a = qa / 255.0
        local u0, u1, v0, v1 = 0.0, 1.0, 0.0, 1.0
        if src_mode == 2 then
            local tid = (p.id - 1) % (g_cols * g_rows)
            local gx, gy = tid % g_cols, math_floor(tid / g_cols)
            u0, u1, v0, v1 = gx * du_g, (gx + 1) * du_g, gy * dv_g, (gy + 1) * dv_g
        end
        rn = push_particle_quads(run_v, rn, p, sw, sh, rx, ry, rz, dx, dy, dz, u0, u1, v0, v1, is_back)
    end
    if rn >= 4 then
        draw_run(run_v, cur_a)
    end
end

local plist, pcnt, line_verts, lvn = sim_particles()
if pipe.shared and pipe.shared._pair and B and B.resolve_particle_pairs then
    B.resolve_particle_pairs(plist,pcnt,pipe.shared._pair)
end
local tw = C.pad_px <= 0 and math_min(8192, math_max(C.w, math_floor(C.scr_w))) or math_min(8192, math_max(C.w, math_floor(C.w + C.pad_px * 2)))
local th = C.pad_px <= 0 and math_min(8192, math_max(C.h, math_floor(C.scr_h))) or math_min(8192, math_max(C.h, math_floor(C.h + C.pad_px * 2)))
if C.out_tgt == 0 then
    obj.setoption("drawtarget", "tempbuffer", tw, th)
    obj.clearbuffer("tempbuffer", tw, th)
    if pipe.shared and (pipe.shared.g_over==1 or pipe.shared.g_over==true) then
        obj.copybuffer("object",pipe.src_cache)
        obj.setoption("blend","none")
        obj.draw(0,0,0,1,1)
    end
end

local blend_names = { [0] = "none", [1] = "add", [2] = "screen", [3] = "mul" }
obj.setoption("blend", blend_names[C.blend_m] or "none")

line_verts,lvn=draw_links_mesh(plist,pcnt,line_verts,lvn)
if C.stamps and #C.stamps.segments>0 then
    local edges=C.stamps
    local style=edges.style
    local saved="cache:aul2_link_figure_"..tostring(pid)
    if obj.copybuffer(saved,"object")~=false then
        local gap=safe_clamp(style[2],.25,1024,1)
        local nseg=#edges.segments
        local visible=style[9]==1 and nseg or math_min(16384,nseg)
        if style[9]~=1 then gap=math_max(gap,edges.length/math_max(1,32768-2*visible)) end
        local opacity=safe_clamp(style[5],0,100,100)*.01
        local color=math_floor(safe_clamp(style[6],0,16777215,0xff0000))
        local size=math_floor(safe_clamp(style[3],1,1024,10))
        local width=safe_clamp(style[8],0,1024,0)
        if obj.load("figure",figure_name(style[1]),color,size,width)~=false then
            for i=1,visible do
                local edge=edges.segments[math_floor((i-1)*nseg/visible)+1]
                local n=math_max(1,math_ceil(edge[7]/gap))
                for k=0,n do
                    local u=k/n
                    obj.draw(edge[1]+edge[4]*u,edge[2]+edge[5]*u,edge[3]+edge[6]*u,1,opacity*edge[8])
                end
            end
        end
        obj.copybuffer("object",saved)
    end
end
if lvn<=12288 then
    if lvn>=4 then obj.drawpoly(line_verts,4,1) end
else
    -- Existing trail/tether geometry may already span several submissions.
    for first=1,lvn,12288 do
        local part={}
        for i=first,math_min(lvn,first+12287) do part[i-first+1]=line_verts[i] end
        obj.drawpoly(part,4,1)
    end
end

if C.do_sort and pcnt > 1 then
    tbl_sort(plist, C.rev_order and sort_asc_z or sort_desc_z)
elseif C.rev_order and pcnt > 1 then
    for i = 1, math_floor(pcnt * 0.5) do
        local j = pcnt - i + 1
        plist[i], plist[j] = plist[j], plist[i]
    end
end

if pipe.shared and (pipe.shared.g_points==0 or pipe.shared.g_points==false) then
    -- Lines and faces were generated from final, post-animation positions.
elseif C.out_tgt == 1 and pcnt == 0 and lvn < 4 then
    obj.alpha = 0.0
else
    render_particles(plist, pcnt)
end

obj.setoption("blend", "none")
if C.rate and obj.getinfo and not obj.getinfo("saving") and obj.setfont then
    local saved="cache:aul2_rate_"..tostring(pid)
    if obj.copybuffer(saved,"object")~=false then
        pcall(function()
            obj.setfont("",18,3,0xffffff,0)
            obj.load("text",string.format("dt %.3fx",C.rate))
            obj.draw(0,0)
        end)
        obj.copybuffer("object",saved)
    end
end
if C.out_tgt == 0 then
    obj.copybuffer("object", "tempbuffer")
    obj.setoption("drawtarget", "framebuffer")
end
bus[pid] = nil

end

function M.run_deferred_stack(obj, B, fp)
    if fp.join_at == 1 or fp.join_at == true then
        M.mod_attract(obj, {
            at_str=fp.at_str, at_x=fp.at_x, at_y=fp.at_y, at_z=fp.at_z, at_rad=fp.at_rad,
            at_funnel=fp.at_funnel, at_tour=fp.at_tour, at_wpn=fp.at_wpn, at_wps=fp.at_wps,
            at_kill=fp.at_kill, at_stop=fp.at_stop, at_cap=28.0
        })
    end
    if fp.join_wf == 1 or fp.join_wf == true then
        M.mod_wind_force(obj, {
            wf_gy=fp.wf_gy, wf_wx=fp.wf_wx, wf_wy=fp.wf_wy, wf_wz=fp.wf_wz, wf_curl=fp.wf_curl,
            wf_freq=0.008, wf_swirl=0.0, wf_drag=0.28, wf_fluid_slot=0.0, wf_fluid_gain=100.0
        })
    end
    if fp.join_co == 1 or fp.join_co == true then
        M.mod_collide(obj, {
            co_flr=1, co_fy=fp.co_fy, co_wall=0, co_wx=520.0, co_sph=0, co_sr=140.0, co_spht=0,
            co_box6=0, co_by=520.0, co_bz=520.0, co_rest=fp.co_rest, co_fric=0.2, co_irr=0.0,
            co_layer_slot=0.0, co_guide=0
        })
    end
    if fp.join_ep == 1 or fp.join_ep == true then
        M.mod_emit_path(obj, {
            ep_polar=0, ep_shape=fp.ep_shape, ep_path_slot=1.0, ep_rad=fp.ep_rad, ep_cols=8.0,
            ep_rows=6.0, ep_zgrid=1.0, ep_ox=0.0, ep_oy=0.0, ep_dir=-90.0, ep_spr=90.0,
            ep_zdir=0.0, ep_zspr=45.0, ep_dual_cone=0, ep_vmult=100.0, ep_from_alpha=fp.ep_from_alpha,
            ep_mask_slot=0.0, ep_hollow=0.0, ep_wpn=0.0, ep_wps={-240,0,0,-80,-120,0,80,120,0,240,0,0}
        })
    end
    if fp.join_ls == 1 or fp.join_ls == true then
        M.mod_life_side(obj, {
            ls_sc0=100.0, ls_sc1=fp.ls_sc1, ls_curve=fp.ls_curve, ls_fin=12.0, ls_fout=85.0,
            ls_two=fp.ls_two, ls_bcol=fp.ls_bcol, ls_bimg_use=0, ls_bimg="", ls_bimg_layer=1.0,
            ls_bflip=1, ls_rev_ord=0, ls_rev_time=0
        })
    end
    if fp.join_ro == 1 or fp.join_ro == true then
        M.mod_rotate(obj, {
            ro_mode=fp.ro_mode, ro_sx=fp.ro_sx, ro_sy=fp.ro_sy, ro_sz=fp.ro_sz, ro_rand=80.0,
            ro_ang=0.0, ro_sway_spd=0.0, ro_sway_amp=0.0, ro_acc=0.0
        })
    end
    if fp.join_ca == 1 or fp.join_ca == true then
        M.mod_color_audio(obj, B, {
            ca_mode=fp.ca_mode, ca_c0=fp.ca_c0, ca_c1=fp.ca_c1, ca_cols=fp.ca_cols, ca_mix=75.0,
            ca_ch=1.0, ca_on_bounce=0, ca_fx_type=0, ca_fx_amt=45.0, ca_aud=fp.ca_aud,
            ca_band=fp.ca_band, ca_asc=60.0, ca_abrst=45.0, ca_afreq=0.0, ca_mod_slot=0.0, ca_mod_amt=100.0
        })
    end
    if fp.join_tl == 1 or fp.join_tl == true then
        M.mod_trail_link(obj, {
            tl_tr=fp.tl_tr, tl_style=0, tl_tn=fp.tl_tn, tl_tw=4.0, tl_tf=85.0, tl_tgrav=0.0,
            tl_lk=0, tl_ld=110.0, tl_lm=3.0, tl_lw=1.8, tl_col=0x38bdf8, tl_mesh=0,
            tl_marea=14000.0, tl_malp=32.0, tl_mcol=0x6366f1
        })
    end
    if fp.join_ps == 1 or fp.join_ps == true then
        M.mod_split(obj, {
            ps_mode=fp.ps_mode, ps_cnt=fp.ps_cnt, ps_spd=220.0, ps_sc=55.0, ps_keep=0, ps_at=45.0,
            ps_orad=fp.ps_orad, ps_ospd=180.0, ps_tilt=22.0, ps_amp=45.0, ps_freq=3.5
        })
    end
    if fp.join_pm == 1 or fp.join_pm == true then
        M.mod_material(obj, B, {
            pm_type=fp.pm_type, pm_pick=0, pm_fcol=0x38bdf8, pm_cut_shape=0, pm_text=fp.pm_text,
            pm_byline=0, pm_font="Meiryo", pm_fsz=64.0, pm_dir=fp.pm_dir, pm_cols=fp.pm_cols,
            pm_rows=fp.pm_rows, pm_solid=fp.pm_solid, pm_ior=65.0, pm_spec=140.0, pm_rim=110.0,
            pm_vid=fp.pm_vid, pm_vpos=0.0, pm_vspd=1.0, pm_vrand_pos=0.0, pm_vrand_spd=0.0,
            pm_vsync=0, pm_vkey=0, pm_vkcol=0x00ff00, pm_vktol=28.0
        })
    end
    if fp.join_sat == 1 or fp.join_sat == true then
        M.mod_satellite(obj, {
            sat_mode=fp.sat_mode, sat_cnt=fp.sat_cnt, sat_rings=2.0, sat_rin=48.0, sat_rout=110.0,
            sat_spd=fp.sat_spd, sat_tilt=28.0, sat_sc=38.0, sat_alp=82.0, sat_teth=0,
            sat_tw=1.2, sat_tcol=0x93c5fd
        })
    end
    if fp.join_pt == 1 or fp.join_pt == true then
        M.mod_time_field(obj, {
            pt_mode=fp.pt_mode, pt_target=fp.pt_target, pt_scale=fp.pt_scale, pt_off=0.0,
            pt_amp=75.0, pt_freq=fp.pt_freq, pt_phase=0.0, pt_dur=fp.pt_dur, pt_pow=2.2,
            pt_edir=2, pt_duty=45.0
        })
    end
    return M.run_output(obj, B, {
        _shader_suffix="@粒子出力@Aul2Box_Particle",
        po_sub=fp.po_sub, po_samp=fp.po_samp, po_sfreq=fp.po_sfreq, po_extra=fp.po_extra,
        po_custom_mode=0, po_anim=fp.po_anim, po_stack=fp.po_stack, po_hook_id=0.0,
        po_sort=1, po_custom_id=0.0, po_effect_id=0.0, po_arg1=0.0, po_arg2=0.0, po_arg3=0.0,
        po_relative=1, po_args={0,0,0,0,0,0,0,0}, po_ranges={}, po_col1=0xffffff, po_col2=0xffffff,
        po_blend=0, po_tgt=0, po_pad=fp.po_pad, po_alpha=100.0, po_scale=100.0
    })
end

return M

-- Aul2Box Lazy Submodule: audio_rt (Media Files, Frame Audio Clock & Spectrum Rendering)
return function(B, H)
    local raw_type     = _G.type
    local math_abs     = math.abs
    local math_asin    = math.asin
    local math_atan2   = math.atan2
    local math_ceil    = math.ceil
    local math_cos     = math.cos
    local math_exp     = math.exp
    local math_floor   = math.floor
    local math_log     = math.log
    local math_max     = math.max
    local math_min     = math.min
    local math_pi      = math.pi
    local math_sin     = math.sin
    local math_sqrt    = math.sqrt
    local math_tan     = math.tan
    local select       = select
    local pairs        = pairs
    local ipairs       = ipairs
    local pcall        = pcall
    local tonumber     = tonumber
    local tostring     = tostring
    local TWO_PI       = 2.0 * math.pi
    local DEG2RAD      = math.pi / 180.0
    local RAD2DEG      = 180.0 / math.pi
    local jit          = H.jit
    local ffi          = H.ffi
    local tnew         = H.tnew
    local HAS_JIT      = H.HAS_JIT
    local HAS_FFI      = H.HAS_FFI
    local HAS_BIT      = H.HAS_BIT
    local clamp        = H.clamp
    local saturate     = H.saturate
    local is_finite    = H.is_finite
    local safe_num     = H.safe_num
    local band         = H.band
    local bor          = H.bor
    local bxor         = H.bxor
    local lshift       = H.lshift
    local rshift       = H.rshift
    local tobit        = H.tobit
    local shift        = H.shift
    local bxor32       = H.bxor32
    local rshift32     = H.rshift32
    local umul32       = H.umul32
    local motion_batch = H.motion_batch
    local safe_clamp   = H.safe_clamp


-- AviUtl2 can render the same frame repeatedly after files have changed.
-- Share a directory scan only within a single render, never retain empty results.
do
    local previous
    function B.media_files(o, nat, path, ext)
        if not nat or raw_type(nat.dir_list) ~= "function" then return {} end
        local batch = o.getinfo and o.getinfo("rendering_id")
        if batch and batch ~= 0 and previous and previous.batch == batch and
            previous.dir == path and previous.ext == ext and previous.scene == o.scene_id then
            return previous.files
        end
        local ok, files = pcall(nat.dir_list, path, ext)
        previous = nil
        if not ok or raw_type(files) ~= "table" or #files == 0 then return {} end
        previous = {batch=batch, dir=path, ext=ext, scene=o.scene_id, files=files}
        return files
    end
end

function B.render.spectrum(host, shader, pulse, mode, glow, w, h)
    local mod=B.render.module(host,"gfx")
    if mod and raw_type(mod.prepare_spectrum)=="function" and raw_type(host.effect)=="function" then
        local start=B.render.begin(host)
        local ok,token=pcall(mod.prepare_spectrum,pulse,mode,glow)
        if ok and B.render.submit(host,"gfx",mod,token,start,true) then return end
    end
    if raw_type(host.pixelshader)=="function" then
        B.render.pixel(host,shader,"object","object",{1.05,pulse,0.0,0.0},"copy","clamp")
    end
    if glow>0.01 then
        B.gpu_dispatch("kawase_bloom",{w=w,h=h,levels=4,radius=1.4,threshold=0.22,intensity=glow})
    end
end

function B.ring_spectrum(obj, cfg)
    local G = B
    local source = type(cfg.vis_file) == "string" and cfg.vis_file ~= "" and cfg.vis_file or "audiobuffer"
    local function block(kind, limit)
        return G.read_audio_block(obj.getaudio, kind, limit, source)
    end

    local math_abs, math_cos, math_exp, math_floor, math_log, math_max, math_min, math_pi, math_sin, math_sqrt = math.abs, math.cos, math.exp, math.floor, math.log, math.max, math.min, math.pi, math.sin, math.sqrt
    local TWO_PI, DEG2RAD = 2.0 * math_pi, math_pi / 180.0

    local function safe_clamp(v, lo, hi, def)
        if type(v) ~= "number" or v ~= v or v == math.huge or v == -math.huge then return def end
        if v < lo then return lo elseif v > hi then return hi end
        return v
    end

    local mode = math_floor(safe_clamp(cfg.ring_mode, 0, 2, 0))
    local w = math_floor(safe_clamp(cfg.canvas_w, 128, 8192, 1280))
    local h = math_floor(safe_clamp(cfg.canvas_h, 128, 8192, 720))
    local gain = safe_clamp(cfg.vis_gain, 0.1, 10.0, 1.8)
    local decay = safe_clamp(cfg.vis_decay, 0.05, 0.98, 0.78)
    local bpulse = safe_clamp(cfg.vis_beat_pulse, 0.0, 100.0, 18.0)
    local gint = safe_clamp(cfg.vis_glow_int, 0.0, 3.0, 1.0)
    local frame = math_floor(safe_clamp(obj.frame, 0, 10000000, 0))
    local fps = safe_clamp(obj.framerate, 1, 1000, 60)
    local dt = 1.0 / fps
    local t = safe_clamp(obj.time, 0, 1e6, 0.0)

    local pal_stops = {}
    if type(cfg.vis_cols) == "table" and #cfg.vis_cols > 0 then
        for i = 1, #cfg.vis_cols do local it = cfg.vis_cols[i]; pal_stops[i] = { pos = (it and it.pos) or ((i-1)/math_max(#cfg.vis_cols-1, 1)), col = (it and it.col) or 0x38bdf8 } end
        table.sort(pal_stops, function(a, b) return a.pos < b.pos end)
    else pal_stops = { { pos = 0, col = 0x38bdf8 }, { pos = 0.5, col = 0xa855f7 }, { pos = 1, col = 0xf43f5e } } end
    local function eval_palette(u)
        u = G.saturate(u)
        local n = #pal_stops
        if n == 1 or u <= pal_stops[1].pos then return G.hex_to_rgb(pal_stops[1].col) end
        if u >= pal_stops[n].pos then return G.hex_to_rgb(pal_stops[n].col) end
        for i = 1, n - 1 do
            local a, b = pal_stops[i], pal_stops[i+1]
            if u >= a.pos and u <= b.pos then
                local f = (b.pos > a.pos + 1e-6) and ((u - a.pos)/(b.pos - a.pos)) or 0.0
                local r1,g1,b1 = G.hex_to_rgb(a.col); local r2,g2,b2 = G.hex_to_rgb(b.col)
                return G.lerp_oklab(r1,g1,b1, r2,g2,b2, f)
            end
        end
        return G.hex_to_rgb(pal_stops[n].col)
    end

    local ok_s, n_spec, rate_s, spec_buf = block("spectrum", 1024)
    local ok_p, n_pcm, rate_p, pcm_buf   = G.read_audio_block(obj.getaudio, "pcm", 2048, source, true)
    local has_pcm  = ok_p and type(pcm_buf) == "table" and (n_pcm or 0) >= 64
    local has_spec = ok_s and type(spec_buf) == "table" and (n_spec or 0) >= 16
    local sr = (ok_p and rate_p and rate_p > 0) and rate_p or ((ok_s and rate_s and rate_s > 0) and rate_s or 48000)

    _G._AU2_VIS_RING = _G._AU2_VIS_RING or {}
    _G._AU2_VIS_RING_SEQ = (_G._AU2_VIS_RING_SEQ or 0) + 1
    local sr_sig = math_floor(sr + 0.5)
    local vkey = source .. ":" .. tostring(obj.id or (tostring(obj.scene_id or 0) .. ":" .. tostring(obj.layer or 0) .. ":" .. tostring(obj.index or 0) .. ":" .. tostring(obj.effect_id or 1))) .. ":" .. tostring(sr_sig)
    local nat = G.native()
    local vst = _G._AU2_VIS_RING[vkey]
    local first, duration = obj.frame_s or 0, obj.totalframe or 0
    if not vst or first ~= vst.first or duration ~= vst.duration or frame < vst.last_frame or
       frame > vst.last_frame + 1 or frame == 0 then
        -- A discontinuity must not inherit the previous clip's onset state.
        if vst and vst.mir_h and nat and type(nat.destroy) == "function" then
            pcall(nat.destroy, vst.mir_h)
        end
        local n_live, oldest_k, oldest_seq = 0, nil, math.huge
        for k, v in pairs(_G._AU2_VIS_RING) do
            if k ~= vkey then
                n_live = n_live + 1
                local s = (type(v) == "table" and v.seq) or 0
                if s < oldest_seq then oldest_seq = s; oldest_k = k end
            end
        end
        if n_live >= 32 and oldest_k then
            local ev = _G._AU2_VIS_RING[oldest_k]
            if type(ev) == "table" and ev.mir_h and nat and type(nat.destroy) == "function" then pcall(nat.destroy, ev.mir_h) end
            _G._AU2_VIS_RING[oldest_k] = nil
        end
        vst = {
            last_frame = -1,
            mir_h = nil, mir_gc = nil, mir_sr = 0,
            smooth84 = {}, peak84 = {}, peak_vel = {}, prev_log = {}, flux_env = 0.0,
            seq = _G._AU2_VIS_RING_SEQ
        }
        for i = 1, 84 do vst.smooth84[i], vst.peak84[i], vst.peak_vel[i], vst.prev_log[i] = 0, 0, 0, 0 end
        vst.first, vst.duration = first, duration
        _G._AU2_VIS_RING[vkey] = vst
    else
        vst.seq = _G._AU2_VIS_RING_SEQ
    end

    local raw84, used_native = {}, false
    if has_pcm and (n_pcm or 0) >= 256 and nat and type(nat.audio_mir_create) == "function" and type(nat.audio_cqt) == "function" then
        local valid_h = (vst.mir_h ~= nil) and (type(nat.is_valid) ~= "function" or nat.is_valid(vst.mir_h))
        if not valid_h or vst.mir_sr ~= sr_sig then
            if vst.mir_h and type(nat.destroy) == "function" then pcall(nat.destroy, vst.mir_h) end
            local ok_c, hnd = pcall(nat.audio_mir_create, sr)
            if ok_c and hnd then
                vst.mir_h = hnd
                vst.mir_sr = sr_sig
                vst.mir_gc = (type(nat.wrap_handle) == "function") and select(2, pcall(nat.wrap_handle, hnd)) or nil
                if not vst.mir_gc and type(nat.destroy) == "function" then
                    local ok_f, ffi = pcall(require, "ffi")
                    if ok_f and ffi and type(hnd) == "cdata" then
                        pcall(ffi.gc, hnd, function(x) pcall(nat.destroy, x) end)
                    elseif type(newproxy) == "function" then
                        local px = newproxy(true)
                        local mt = getmetatable(px)
                        local h_ref, d_fn = hnd, nat.destroy
                        mt.__gc = function() pcall(d_fn, h_ref) end
                        vst.mir_gc = px
                    end
                end
            else
                vst.mir_h, vst.mir_gc, vst.mir_sr = nil, nil, 0
            end
        end
        if vst.mir_h then
            local ok_q, b84 = pcall(nat.audio_cqt, vst.mir_h, pcm_buf, sr)
            if ok_q and type(b84) == "table" and #b84 >= 84 then raw84 = b84; used_native = true end
        end
    end
    if not used_native then
        local ns, nyq, f_min = has_spec and #spec_buf or 0, sr * 0.5, 32.70319566
        for k = 0, 83 do
            local fk, mag = f_min * (2.0 ^ (k / 12.0)), 0.0
            if has_spec and ns > 0 then
                local fbin = (fk / nyq) * ns
                local i0 = math_max(1, math_min(ns, math_floor(fbin) + 1))
                local i1 = math_min(ns, i0 + 1)
                local fr = fbin - math_floor(fbin)
                mag = ((spec_buf[i0] or 0.0)*(1-fr) + (spec_buf[i1] or 0.0)*fr) * 0.0025
            else
                local ph = t * 2.4
                mag = 0.26*math_max(0, math_sin(ph + k*0.22))*math_exp(-math_abs((k%12)-4)*0.35) + 0.18*math_max(0, math_cos(ph*1.5 - k*0.12))
            end
            raw84[k + 1] = mag
        end
    end

    G.spectrum_begin_frame(vst, frame)
    local flux, chroma12 = 0.0, {}
    for c = 1, 12 do chroma12[c] = 0.0 end
    for i = 1, 84 do
        local v = G.clamp(math_log(1.0 + math_max(0.0, raw84[i] or 0.0) * gain * 5.0) / math_log(6.0), 0.0, 1.5)
        if v > (vst.prev_log[i] or 0.0) then flux = flux + (v - (vst.prev_log[i] or 0.0)) end
        vst.prev_log[i] = v
        do
            local cur = vst.smooth84[i] or 0.0
            local sm = (v > cur) and (cur*0.35 + v*0.65) or (cur*decay + v*(1-decay))
            vst.smooth84[i] = sm
            if sm >= (vst.peak84[i] or 0.0) then vst.peak84[i], vst.peak_vel[i] = sm, 0.0
            else vst.peak_vel[i] = (vst.peak_vel[i] or 0.0) + dt*1.45; vst.peak84[i] = math_max(sm, (vst.peak84[i] or 0.0) - vst.peak_vel[i]*dt) end
        end
        local pc = ((i - 1) % 12) + 1
        chroma12[pc] = chroma12[pc] + (vst.smooth84[i] or v) * (1.0 / 7.0)
    end
    do
        vst.flux_env = math_max(math_min(1.5, flux / 16.0), vst.flux_env * math_exp(-dt * 7.5))
        vst.last_frame = frame
    end

    local pulse = G.clamp(vst.flux_env, 0.0, 1.5)
    local pulse_sc = 1.0 + pulse * (bpulse * 0.01)
    local function sample_bin(arr, idx1, total_n)
        local pos = ((idx1 - 1) / math_max(total_n - 1, 1)) * 83.0 + 1.0
        local i0 = math_max(1, math_min(84, math_floor(pos)))
        local i1 = math_min(84, i0 + 1)
        local fr = pos - i0
        return (arr[i0] or 0.0)*(1-fr) + (arr[i1] or 0.0)*fr
    end

    obj.setoption("drawtarget", "tempbuffer", w, h)
    obj.clearbuffer("tempbuffer", w, h)
    local batch = G.render.color_batch()
    local add_quad = batch.quad
    local base_r = safe_clamp(cfg.m1_radius, 20, 900, 170) * pulse_sc
    local bar_h  = safe_clamp(cfg.m1_bar_h, 20, 600, 170)
    local gap_f  = 1.0 - safe_clamp(cfg.m1_gap, 0, 80, 22) * 0.01

    if mode == 0 then
        local nb = math_floor(safe_clamp(cfg.m1_bars, 12, 168, 84))
        local da = TWO_PI / nb
        local rot0 = (cfg.motion_time or t) * safe_clamp(cfg.m1_rot_spd, -180, 180, 12) * DEG2RAD - math_pi * 0.5
        for i = 1, nb do
            local u = (i - 1) / math_max(nb - 1, 1)
            local u_m = (cfg.vis_mirror ~= 0) and (1.0 - math_abs(u*2 - 1)) or u
            local v, pk = sample_bin(vst.smooth84, math_floor(u_m*(nb-1))+1, nb), sample_bin(vst.peak84, math_floor(u_m*(nb-1))+1, nb)
            local a0, a1 = rot0 + (i-1)*da, rot0 + (i-1)*da + da*gap_f
            local c0, s0, c1, s1 = math_cos(a0), math_sin(a0), math_cos(a1), math_sin(a1)
            local r_out = base_r + math_max(4.0, v * bar_h * pulse_sc)
            local cr, cg, cb = eval_palette(u_m)
            local boost = 1.0 + pulse * 0.5
            add_quad(c0*base_r, s0*base_r, 0, c1*base_r, s1*base_r, 0, c1*r_out, s1*r_out, 0, c0*r_out, s0*r_out, 0, cr*boost, cg*boost, cb*boost, 0.95)
            if cfg.vis_mirror ~= 0 then
                local r_neg = math_max(12.0, base_r - v * bar_h * 0.35)
                add_quad(c0*r_neg, s0*r_neg, 0, c1*r_neg, s1*r_neg, 0, c1*base_r, s1*base_r, 0, c0*base_r, s0*base_r, 0, cr*0.6, cg*0.6, cb*0.6, 0.6)
            end
            if cfg.vis_peaks ~= 0 then
                local r_pk = base_r + math_max(v*bar_h*pulse_sc + 5, pk*bar_h*pulse_sc + 5)
                add_quad(c0*r_pk, s0*r_pk, 0, c1*r_pk, s1*r_pk, 0, c1*(r_pk+5), s1*(r_pk+5), 0, c0*(r_pk+5), s0*(r_pk+5), 0, 1, 1, 1, 0.95)
            end
        end
    elseif mode == 1 then
        local da = TWO_PI / 12.0
        for c = 1, 12 do
            local a0 = (c - 1) * da - math_pi * 0.5
            local a1 = a0 + da * math_max(0.35, gap_f)
            local cr, cg, cb = eval_palette((c - 1) / 11.0)
            if cfg.m2_octaves ~= 0 then
                local ring_step = (bar_h * pulse_sc) / 7.0
                for oct = 0, 6 do
                    local bv = vst.smooth84[oct * 12 + c] or 0.0
                    local ri = base_r + oct * ring_step + 2.0
                    local ro = ri + math_max(3.0, (ring_step - 4.0) * G.clamp(0.25 + bv * 0.95, 0.2, 1.15))
                    local av = G.clamp(0.22 + bv * 0.85, 0.18, 0.96)
                    for ss = 0, 3 do
                        local sa0, sa1 = G.lerp(a0, a1, ss/4), G.lerp(a0, a1, (ss+1)/4)
                        add_quad(math_cos(sa0)*ri, math_sin(sa0)*ri, 0, math_cos(sa1)*ri, math_sin(sa1)*ri, 0,
                                 math_cos(sa1)*ro, math_sin(sa1)*ro, 0, math_cos(sa0)*ro, math_sin(sa0)*ro, 0,
                                 cr*(0.9+bv*0.9), cg*(0.9+bv*0.9), cb*(0.9+bv*0.9), av)
                    end
                end
            else
                local ro = base_r + math_max(12.0, (chroma12[c] or 0.0) * bar_h * pulse_sc)
                for ss = 0, 3 do
                    local sa0, sa1 = G.lerp(a0, a1, ss/4), G.lerp(a0, a1, (ss+1)/4)
                    add_quad(math_cos(sa0)*base_r, math_sin(sa0)*base_r, 0, math_cos(sa1)*base_r, math_sin(sa1)*base_r, 0,
                             math_cos(sa1)*ro, math_sin(sa1)*ro, 0, math_cos(sa0)*ro, math_sin(sa0)*ro, 0,
                             cr*(1+pulse*0.5), cg*(1+pulse*0.5), cb*(1+pulse*0.5), 0.95)
                end
            end
        end
    else
        local lats = math_floor(safe_clamp(cfg.m3_lats, 6, 36, 14))
        local lons = math_floor(safe_clamp(cfg.m3_lons, 8, 48, 24))
        local q_cam = G.Quat.from_euler(-safe_clamp(cfg.m3_pitch, -80, 80, 22)*DEG2RAD, (cfg.motion_time or t) * safe_clamp(cfg.m3_spin, -180, 180, 24)*DEG2RAD, 0.0)
        local focal = math_max(w, h) * 1.18
        local cam_z = focal * 1.12
        local function proj3(x, y, z)
            local rx, ry, rz = q_cam:rotate_vec(x, y, z)
            local p = focal / math_max(cam_z + rz, 120.0)
            return rx * p, ry * p, rz
        end
        local sx_g, sy_g, sz_g, sv_g = {}, {}, {}, {}
        local stride = lons + 1
        for il = 0, lats do
            local v_lat = il / lats
            local phi = v_lat * math_pi
            local sp, cp = math_sin(phi), math_cos(phi)
            local u_lat = (cfg.vis_mirror ~= 0) and (1.0 - math_abs(v_lat * 2.0 - 1.0)) or v_lat
            for io = 0, lons do
                local io_w = io % lons
                local u_lon = io_w / lons
                local th = u_lon * TWO_PI
                local u_bin = G.saturate(u_lat * 0.65 + (1.0 - math_abs(u_lon * 2.0 - 1.0)) * 0.35)
                local amp = sample_bin(vst.smooth84, math_floor(u_bin * 63) + 1, 64)
                local rr = base_r + amp * bar_h * 0.72 * pulse_sc
                local idx_s = il * stride + io + 1
                sx_g[idx_s], sy_g[idx_s], sz_g[idx_s] = proj3(rr * sp * math_cos(th), rr * cp, rr * sp * math_sin(th))
                sv_g[idx_s] = amp
            end
        end
        local lw_s = math_max(1.2, h * 0.0024)
        local function add_seg(ax, ay, bx, by, r, g, b, a, hw)
            local dx, dy = bx - ax, by - ay
            local dl = math_sqrt(dx * dx + dy * dy)
            if dl > 1e-4 then
                local nx, ny = (-dy / dl) * hw, (dx / dl) * hw
                add_quad(ax - nx, ay - ny, 0, ax + nx, ay + ny, 0, bx + nx, by + ny, 0, bx - nx, by - ny, 0, r, g, b, a)
            end
        end
        for il = 0, lats - 1 do
            local u_col = (il + 0.5) / lats
            local cr, cg, cb = eval_palette(u_col)
            for io = 0, lons - 1 do
                local i00 = il * stride + io + 1
                local i10 = i00 + 1
                local i01 = (il + 1) * stride + io + 1
                local i11 = i01 + 1
                local zavg = 0.25 * (sz_g[i00] + sz_g[i10] + sz_g[i11] + sz_g[i01])
                local depth_f = G.clamp(1.0 - (zavg / math_max(base_r * 2.4, 80.0)) * 0.42, 0.25, 1.0)
                local amp_c = 0.25 * (sv_g[i00] + sv_g[i10] + sv_g[i11] + sv_g[i01])
                local fa = G.clamp((0.14 + amp_c * 0.36) * depth_f, 0.05, 0.55)
                add_quad(sx_g[i00], sy_g[i00], 0, sx_g[i10], sy_g[i10], 0, sx_g[i11], sy_g[i11], 0, sx_g[i01], sy_g[i01], 0, cr, cg, cb, fa)
                local la = G.clamp((0.45 + amp_c * 0.55) * depth_f, 0.12, 0.95)
                local boost = 1.05 + amp_c * 0.8 + pulse * 0.35
                add_seg(sx_g[i00], sy_g[i00], sx_g[i10], sy_g[i10], cr * boost, cg * boost, cb * boost, la, lw_s)
                if il > 0 then add_seg(sx_g[i00], sy_g[i00], sx_g[i01], sy_g[i01], cr * boost, cg * boost, cb * boost, la * 0.8, lw_s * 0.85) end
                if cfg.vis_peaks ~= 0 and amp_c > 0.28 then
                    local dr = math_max(2.0, lw_s * (1.2 + amp_c * 1.8))
                    local px, py = sx_g[i00], sy_g[i00]
                    add_quad(px - dr, py - dr, 0, px + dr, py - dr, 0, px + dr, py + dr, 0, px - dr, py + dr, 0, 1.0, 1.0, 1.0, la)
                end
            end
        end
    end

    batch.draw(obj,true)
    obj.copybuffer("object", "tempbuffer")
    obj.setoption("drawtarget", "framebuffer")
    G.render.spectrum(obj, cfg.shader or "ps_vis_hdr_ring", pulse, 0, cfg.vis_hdr_glow ~= 0 and gint or 0, w, h)
end

do
    -- Only cache a layer lookup for this scene render. Clip cuts, seeks and
    -- changes to playback position must be reflected on the next render.
    local last_render, last_scene, last_frame, last_ref, last_orig, snapshots
    local legacy, legacy_count = {}, 0
    local function info(o, k)
        if type(o.getinfo) ~= "function" then return end
        local ok, v = pcall(o.getinfo,k)
        if ok then return v end
    end
    local function value(o, layer, effect, key, t, sec)
        local ok,v
        if layer then
            if t ~= nil then ok,v=pcall(o.getvalue,layer,effect,key,t,sec or 0)
            else ok,v=pcall(o.getvalue,layer,effect,key) end
        else
            if t ~= nil then ok,v=pcall(o.getvalue,effect,key,t,sec or 0)
            else ok,v=pcall(o.getvalue,effect,key) end
        end
        if ok then return v end
        return nil
    end
    local function layer_prop(o, layer, prop)
        if layer then
            local ok, v = pcall(o.getvalue, "layer" .. tostring(layer) .. "." .. prop)
            if ok and is_finite(v) then return v end
            -- Try the source's frame_s before falling back to the caller's
            -- time. A filter object can have a different time origin.
            if layer == o.layer and prop~="time" then
                local sv = o[prop]
                if is_finite(sv) then return sv end
            end
            return nil
        end
        local sv = o[prop]
        if is_finite(sv) then return sv end
        local ok, v = pcall(o.getvalue, prop)
        if ok and is_finite(v) then return v end
        return nil
    end
    local function analyze(native,path,track)
        local key = track.."\n"..path
        if legacy[key] ~= nil then return legacy[key] end
        local ok,r,beats,onsets = pcall(native.analyze_wav_beats,path,60,track,1)
        if not ok or (type(r)~="table" and type(r)~="userdata") then return nil end
        local bpm, phase, duration = r.bpm, r.phase_sec, r.duration_sec
        local supported = r.support
        if supported == nil then
            -- Earlier AudioKit releases return a beat list rather than a summary.
            local peaks=onsets or r.onset_frames
            local ticks=beats or r.beat_frames
            if track~=0 or r.ok==false or type(peaks)~="table" or #peaks<3
                or type(ticks)~="table" or #ticks<4 then bpm=0 end
        end
        local result
        -- AudioKit supports 40..280 BPM. Phase is relative to a beat, not a second.
        if type(bpm)=="number" and bpm>=40 and bpm<=280 and type(phase)=="number"
            and phase>=0 and phase<60/bpm and type(duration)=="number" and duration>0
            and (supported==nil or supported>=.2) then
            result={bpm=bpm,phase=phase,duration=duration}
        elseif type(native.media_audio_at)=="function" and safe_num(duration)>0 then
            result={duration=duration}
        end
        if supported==nil then
            if legacy_count>=16 then legacy,legacy_count={},0 end
            legacy[key],legacy_count=result or false,legacy_count+1
        end
        return result
    end

    -- Per-render cache. An editor refresh can change the clip under a stationary playhead.
    local function context(o)
        local fps=math.max(1,safe_num(o.framerate,60))
        local frame=safe_num(o.frame_s,0)+safe_num(o.frame,safe_num(o.time,0)*fps)
        local rid=info(o,"rendering_id")
        local ref=info(o,"reference_frame")==true
        local orig=info(o,"originframe")
        if rid==nil or rid~=last_render or last_scene~=o.scene_id or last_frame~=frame
           or last_ref~=ref or last_orig~=orig then
            last_render,last_scene,last_frame,last_ref,last_orig=rid,o.scene_id,frame,ref,orig
            snapshots={layers={},samples={}}
        end
        if not snapshots.blocks or snapshots.reader~=o.getaudio then
            snapshots.reader,snapshots.blocks,snapshots.mix,snapshots.pitch_hz=o.getaudio,{},{},nil
        end
        return snapshots,frame/fps
    end

    -- Cache only the scene mix, never audio read from a caller-selected file.
    function B.frame_audio_block(o,kind,limit,normalize)
        local c=context(o)
        local key=kind..":"..limit
        local block=c.blocks[key]
        if not block then
            block={B.read_audio_block(o.getaudio,kind,limit)}
            c.blocks[key]=block
        end
        if not normalize or not block[1] or kind~="pcm" then
            return block[1],block[2],block[3],block[4]
        end
        if not block.pcm then
            local function cached() return block[2],block[3],block[4] end
            local _,_,_,pcm,rms,peak=B.read_audio_block(cached,kind,limit,nil,true)
            block.pcm,block.rms,block.peak=pcm,rms,peak
            if limit==2048 then c.mix[1]=rms end
        end
        return true,block[2],block[3],block.pcm,block.rms,block.peak
    end

    -- A range or a fixed position is an offset, not a running playhead. A
    -- keyframed position, on the other hand, is already evaluated by the host.
    -- Resolve from the source clip on this render, even when the caller is a
    -- short overlay on a different layer. Never infer motion from prior renders.
    local function media_clock(o,index,effect,s,raw)
        local pos,finish,mode=tonumber(raw)
        if not pos and type(raw)=="string" then
            local a,b,m=raw:match("^%s*([^,]+),%s*([^,]*),?%s*([^,]*)")
            if b=="移動無し" then m=b end
            pos,finish,mode=tonumber(a),tonumber(b),m and m:match("^(.-)%s*$")
        end
        if not is_finite(pos) or math.abs(pos)>1e7 then return false end
        s.pos=pos
        local fps=math.max(1,safe_num(o.framerate,60))
        s.fps=fps
        local clip_t=layer_prop(o,index,"time")
        local first=layer_prop(o,index,"frame_s")
        if not is_finite(clip_t) and first and is_finite(o.frame) then
            clip_t=(safe_num(o.frame_s,0)+safe_num(o.frame,0)-first)/fps
        end
        if not is_finite(clip_t) and (not index or index==o.layer) then
            clip_t=safe_num(o.time,safe_num(o.frame,0)/fps)
        end
        if not is_finite(clip_t) then
            -- A numeric position without a source clock may already be an
            -- evaluated value. Do not add elapsed time from an unrelated layer.
            return mode==nil
        end
        local function at(t,section)
            local n=tonumber(value(o,index,effect,"再生位置",t,section))
            if is_finite(n) and math.abs(n)<=1e7 then return n end
        end
        local animated=mode and mode~="" and mode~="再生範囲" and mode~="移動無し"
        if not mode then
            -- Numeric trackbars don't expose their mode. Probe the source
            -- curve at fixed times, including ahead of a held first frame.
            -- section -1 alone can't distinguish a range from a keyframe.
            local function differs(t)
                local x=at(t,0)
                return x and math.abs(x-pos)>1e-6
            end
            animated=differs(0)
            if not animated then
                finish=at(0,-1)
                local last=layer_prop(o,index,"frame_e")
                local span=first and last and last>first and (last-first)/fps or s.duration
                local timed=at(clip_t,0)
                if timed and math.abs(timed-pos)>1e-6 then
                    -- Some hosts return the start for an untimed query only.
                    s.pos,animated=timed,true
                end
                animated=animated or differs(span*0.5) or differs(math.max(0,span-1/fps))
                    or differs(math.max(0,clip_t-1/fps))
            end
        end
        if animated then
            if mode then
                s.pos=at(clip_t,0)
                if not s.pos then return false end
            end
            -- A delayed sample must also follow the curve, not a linear
            -- extrapolation by the current playback rate.
            s.curve=function(delta) return at(clip_t+delta,0) end
        elseif s.speed~=0 then
            if is_finite(finish) and math.abs(finish-pos)>1e-6 and mode~="移動無し" then
                local lo,hi=math.max(0,math.min(pos,finish)),math.min(s.duration,math.max(pos,finish))
                if hi>lo then
                    if finish<pos then s.speed=-math.abs(s.speed) end
                    s.lo,s.hi=lo,hi
                    pos=s.speed<0 and hi or lo
                end
            elseif s.speed<0 and pos==0 then
                pos=s.duration
                s.hi=pos
            end
            s.pos=pos+clip_t*s.speed
        end
        return true
    end

    -- Share the same trimmed loop, reverse boundary and signed time offset
    -- between phase queries and the actual AudioKit sample.
    local function media_position(s,delta)
        local pos
        if s.curve and math.abs(delta)>1e-7 then pos=s.curve(delta) end
        pos=pos or s.pos+delta*s.speed
        if s.loop then
            local lo,hi=s.lo or 0,s.hi or s.duration
            if s.hi and s.speed<0 then
                pos=hi-((hi-pos)%(hi-lo))
            else
                pos=lo+((pos-lo)%(hi-lo))
            end
        end
        if pos==s.duration and s.speed<0 then pos=math.max(0,pos-1e-4) end
        return pos
    end

    local function media_rate(s,delta)
        if not s.curve then return s.speed end
        local eps=1/math.max(1,s.fps or 60)
        local p0=s.curve(delta)
        if not is_finite(p0) then return s.speed end
        local pf=s.curve(delta+eps)
        local pb=s.curve(delta-eps)
        if is_finite(pf) and is_finite(pb) then
            local r=0.5*((pf-p0)/eps+(p0-pb)/eps)
            return math.abs(r)>1e-6 and r or 0
        elseif is_finite(pf) then
            local r=(pf-p0)/eps
            return math.abs(r)>1e-6 and r or 0
        elseif is_finite(pb) then
            local r=(p0-pb)/eps
            return math.abs(r)>1e-6 and r or 0
        end
        return s.speed
    end

    local function sample(c,s,delta)
        local pos=media_position(s,delta)
        if pos<0 or pos>=s.duration then return end
        local rate=media_rate(s,delta)
        local key=s.key..":"..tostring(s.layer)..":"..pos..":"..rate
        if c.samples[key]==nil then
            local ok,m=pcall(s.native.media_audio_at,s.path,pos,s.track,rate)
            if ok and type(m)=="table" and (m.ok==1 or m.ok==true) then
                m.layer,m.position_sec,m.speed_ratio=s.layer,pos,rate
                c.samples[key]=m
            else
                c.samples[key]=false
            end
        end
        return c.samples[key] or nil
    end

    local function find(o,layer,c)
        local native=B.render.module(o,"audio")
        if not native or type(native.analyze_wav_beats)~="function" then return end
        local fallback
        local function scan(index,effect)
            local path=value(o,index,effect,"ファイル")
            if type(path)~="string" or path=="" or path:find("%z") then return end
            local raw_pos=value(o,index,effect,"再生位置")
            if raw_pos==nil then return end
            local track=math.max(0,math.floor(safe_num(tonumber(value(o,index,effect,"トラック")),1))-1)
            local key=track.."\n"..path
            if c[key]==nil then c[key]=analyze(native,path,track) or false end
            local r=c[key]
            if not r then return end
            local speed=tonumber(value(o,index,effect,"再生速度"))
            if not speed or speed~=speed or math.abs(speed)>10000 then speed=100 end
            local speed_ratio=speed/100
            local loop=value(o,index,effect,"ループ再生")
            loop=loop==true or tonumber(loop)==1
            local s={key=key,native=native,layer=index or o.layer,path=path,track=track,
                     speed=speed_ratio,loop=loop,duration=r.duration,bpm=r.bpm,phase=r.phase}
            if not media_clock(o,index,effect,s,raw_pos) then return end
            local pos=media_position(s,0)
            if pos<-0.05 or pos>r.duration+0.5 then return end
            if not loop then s.pos=clamp(pos,0,math.max(0,r.duration-1e-4)) end
            if r.bpm then return s end
            -- Unmetered clips can still expose transients and frequency bands.
            fallback=fallback or s
        end
        if layer>0 then return scan(layer,"音声ファイル") or scan(layer,"動画ファイル") or fallback end
        local limit=math.min(10000,math.max(1,tonumber(info(o,"layer_max")) or 16))
        for _,effect in ipairs({"音声ファイル","動画ファイル"}) do
            for i=1,limit do
                local found=scan(i,effect)
                if found then return found end
            end
            local found=scan(nil,effect)
            if found then return found end
        end
        return fallback
    end

    local function resolve(o,source,layer,scene_t)
        if not o or (source~=nil and source~=0 and source~=2) or type(o.getvalue)~="function" then return end
        local index=source==2 and math.floor(clamp(safe_num(layer,1),1,10000)) or 0
        local c,time=context(o)
        if c.layers[index]==nil then c.layers[index]=find(o,index,c) or false end
        return c.layers[index],c,scene_t and (scene_t-time) or 0
    end
    local function tempo(s,delta)
        if not s or not s.bpm then return end
        local pos=media_position(s,delta)
        local rate=media_rate(s,delta)
        return (pos-s.phase)*s.bpm/60, math.abs(s.bpm*rate), s.layer, s.bpm
    end
    function B.media_tempo(o,source,layer,scene_t)
        local s,_,delta=resolve(o,source,layer,scene_t)
        return tempo(s,delta)
    end

    local notes={"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"}
    local function pitch(o,c)
        if c.pitch_hz==nil then
            c.pitch_hz=0
            local a=B.render.module(o,"audio")
            if a and type(a.frame_band_rms)=="function" then
                local valid,n,sr,pcm=B.frame_audio_block(o,"pcm",2048)
                if valid then
                    local ok,rms,peak,buf,hz=pcall(a.frame_band_rms,pcm,sr or 48000,1,n,2)
                    if ok and type(buf)=="table" and #buf==n then
                        c.pitch_hz,c.mix[1]=safe_num(hz),safe_num(rms)
                        local block=c.blocks["pcm:2048"]
                        if block then block.pcm,block.rms,block.peak=buf,rms,peak end
                    end
                end
            end
        end
        return c.pitch_hz
    end

    -- Returned snapshots are shared and should be treated as read-only.
    -- Pitch is sampled on demand from the live mix, never from an offset frame.
    function B.media_audio(o,source,layer,scene_t,with_pitch)
        local s,c,delta=resolve(o,source,layer,scene_t)
        if not s or type(s.native.media_audio_at)~="function" then return end
        local m=sample(c,s,delta)
        if not m then return end
        if not m.loudness_dbfs then
            m.beat_position,m.effective_bpm=tempo(s,delta)
            local beat=m.beat_position
            if beat then
                local raw_idx=m.beat_index
                local in_bar=safe_num(m.beat_in_bar,0)
                local downbeat_off=0
                if raw_idx~=nil and in_bar>=1 then
                    downbeat_off=(math.floor(raw_idx)-(math.floor(in_bar)-1))%4
                end
                local shifted=beat-downbeat_off
                m.bar_phase=(shifted%4)/4
                m.bar_index=math.floor(shifted/4)
            end
            local root=safe_num(m.key_root,-1)
            if notes[root+1] then m.scale=notes[root+1]..(m.key_minor==1 and " minor" or " major") end
            m.loudness_dbfs=20*math.log(math.max(1e-6,safe_num(m.rms)))/math.log(10)
        end
        if with_pitch and math.abs(delta)<1e-7 and not m.pitch_hz then
            m.pitch_hz=pitch(o,c)
            if m.pitch_hz>0 then
                m.midi=69+12*math.log(m.pitch_hz/440)/math.log(2)
                local note=math.floor(m.midi+.5)
                m.note=notes[note%12+1]..(math.floor(note/12)-1)
            end
        end
        return m
    end

    local fields={"rms","bass","mid","treble","beat","kick","snare","hat","onset","downbeat","bar_phase"}
    local function mix_level(o,band,c)
        if c.mix[band]==nil then
            local ok,n,sr,pcm=B.frame_audio_block(o,"pcm",2048)
            local a=B.render.module(o,"audio")
            if ok and a and type(a.frame_band_rms)=="function" then
                local valid,rms=pcall(a.frame_band_rms,pcm,sr or 48000,band,n)
                if valid and is_finite(rms) then c.mix[band]=rms end
            end
            if c.mix[band]==nil then c.mix[band]=false end
        end
        return c.mix[band]
    end
    local function level(o,band,source,layer,scene_t)
        local c,time=context(o)
        -- Preserve existing live RMS behaviour, including post-mix silence.
        if (band<=4 or band==13) and source~=2 and not scene_t then
            local rms=mix_level(o,band==13 and 1 or band,c)
            if rms then
                if band==13 then return 1+math.log(math.max(1e-6,rms))/(3*math.log(10)) end
                return 3*rms
            end
        end
        if band==12 then
            if scene_t and math.abs(scene_t-time)>1e-7 then return 0 end
            local hz=pitch(o,c)
            return hz>0 and (69+12*math.log(hz/440)/math.log(2))/127 or 0
        end
        local m=B.media_audio(o,source,layer,scene_t)
        if m then
            if band==13 then return 1+m.loudness_dbfs/60 end
            if is_finite(m[fields[band]]) then return m[fields[band]] end
        end
        if band==5 or band==10 or band==11 then
            local beat=B.media_tempo(o,source,layer,scene_t)
            local meter=4
            if not beat and source==1 and type(o.getinfo)=="function" then
                local ok,bpm,bpb,offset=pcall(o.getinfo,"bpm")
                if ok and safe_num(bpm)>0 then
                    beat=((scene_t or time)-safe_num(offset))*bpm/60
                    meter=math.max(1,safe_num(bpb,4))
                end
            end
            if beat then
                if band==11 then return (beat/meter)%1 end
                return 1-(beat%(band==10 and meter or 1))*4
            end
        end
        return 0
    end
    function B.frame_audio_level(o,band,source,layer,scene_t)
        band=math.floor(safe_num(band))
        if not o or band<1 or band>13 then return 0 end
        local start=B.render.begin(o)
        local result=level(o,band,source,layer,scene_t)
        if start then B.render.measure(o,"audio",start) end
        return clamp(safe_num(result),0,1)
    end
end

function B.orb_shell_spectrum(obj, cfg)
    local G = B
    obj = G.bind and G.bind(obj) or obj
    local n = math_max(2, math_min(40, math_floor(cfg.m3_lats or 10)))
    local m = math_max(2, math_min(48, math_floor(cfg.m3_lons or 10)))
    local source = raw_type(cfg.vis_file) == "string" and cfg.vis_file ~= "" and cfg.vis_file or "audiobuffer"
    local _, _, _, data = G.read_audio_block(obj.getaudio, "spectrum", n + 1, source)
    local window = math_max(1, math_min(60, math_floor(cfg.m3_avg or 3)))
    -- Use available frames during warmup. Replay replaces the same frame, seeking resets the window.
    if window > 1 then
        local key = G.bus.render_key(obj, table.concat({ tostring(obj.id or obj.layer or 0), obj.effect_id or 0,
            obj.index or 0, obj.frame_s or 0, obj.totalframe or 0, n, window, source }, ":"))
        local frame = obj.frame or 0
        local cache = _G._AU2_ORB_SPECTRUM or { serial = 0, slots = {} }
        _G._AU2_ORB_SPECTRUM = cache
        local s = cache.slots[key]
        if not s then
            local total, oldest, stamp = 0, nil, math.huge
            for k, v in pairs(cache.slots) do
                total = total + 1
                if v.stamp < stamp then oldest, stamp = k, v.stamp end
            end
            if total >= 32 then cache.slots[oldest] = nil end
            s = { last = frame - 1, history = {} }
            cache.slots[key] = s
        end
        cache.serial = cache.serial + 1
        if frame < s.last or frame > s.last + 1 then s.history = {} end
        local copy = {}
        for i = 1, n + 1 do copy[i] = data and data[i] or 0 end
        G.spectrum_push(s.history, copy, window, s.last == frame)
        s.last, s.stamp = frame, cache.serial
        data = {}
        for i = 1, n + 1 do
            local sum = 0
            for j = 1, #s.history do sum = sum + s.history[j][i] end
            data[i] = sum / #s.history
        end
    end
    local points = {}
    local cam = obj.getoption and obj.getoption("camera_param")
    if raw_type(cam) ~= "table" then cam = {} end
    local cx, cy, cz = cam.x or 0, cam.y or 0, cam.z or -1024
    local dist = math_sqrt(((cam.tx or 0) - cx) ^ 2 + ((cam.ty or 0) - cy) ^ 2 + ((cam.tz or 0) - cz) ^ 2)
    local ox, oy, oz = obj.x or 0, obj.y or 0, obj.z or 0
    local rx, ry, rz = obj.rx or 0, obj.ry or 0, obj.rz or 0
    local sx, sy, sz = math_sin(math.rad(rx)), math_sin(math.rad(ry)), math_sin(math.rad(rz))
    local ax, ay, az = math_cos(math.rad(rx)), math_cos(math.rad(ry)), math_cos(math.rad(rz))
    local function rotate(x, y, z)
        x, y = x * az - y * sz, x * sz + y * az
        x, z = x * ay + z * sy, z * ay - x * sy
        return x, y * ax - z * sx, y * sx + z * ax
    end
    local function random100(i, j, negative)
        if raw_type(obj.rand) == "function" then
            local ok, v = pcall(obj.rand, 0, negative and -100 or 100, i, j)
            if ok and raw_type(v) == "number" and math_abs(v) <= 100 then return v end
        end
        local noise = math_sin(i * 32.43 + j * 14.17) * 43758.545
        return (noise - math_floor(noise)) * (negative and -100 or 100)
    end
    local pitch = math.rad(cfg.m3_pitch or 0)
    local co, si = math_cos(pitch), math_sin(pitch)
    local spin = math.rad((cfg.motion_time or 0) * (cfg.m3_spin or 0))
    local variation = (cfg.m3_random or 0) * 0.01
    -- One tint per latitude for dots. Face tints also depend on camera fade.
    local automatic = cfg.m3_auto == 1 and raw_type(HSV) == "function"
    local dots = (cfg.m3_point or 0) > 0
    if dots then
        if not automatic then obj.load("figure", "円", cfg.m3_col or 0xffffff, cfg.m3_point) end
        obj.setoption("billboard", 3)
    end
    for i = 0, n do
        local row = {}
        points[i] = row
        local theta = math_pi * i / n + math.rad(cfg.m3_shift or 0)
        local st, ct = math_sin(theta), math_cos(theta)
        local level = data and data[i + 1] or 0
        local gain = 1 + level * (cfg.vis_gain or 1) * 0.0001
        if automatic and dots and i > 1 and i < n then
            obj.load("figure", "円", HSV(200 + level / 25, 30 + level / 23, 100), cfg.m3_point)
        end
        local phase = spin + (variation ~= 0 and random100(i, 142) * variation * 0.001 or 0)
        local delta = variation < 0 and random100(i, i, true) * variation or 0
        for j = 0, m - 1 do
            local phi = TWO_PI * j / m + phase
            if variation > 0 then delta = random100(i, i + j) * variation end
            local r = ((cfg.m1_radius or 100) + delta) * gain
            local x, y, z = r * st * math_cos(phi), r * ct, r * st * math_sin(phi)
            y, z = y * co - z * si, y * si + z * co
            local mx, my, mz = rotate(x + ox, y + oy, z + oz)
            local distance = math_sqrt((mx - cx) ^ 2 + (my - cy) ^ 2 + (mz - cz) ^ 2)
            local d = (2 * distance - dist - 1024) / 1024
            local alpha = 1 - math_abs(d) * (cfg.m3_cam or 100) * 0.01
            if i > 1 and i < n and dots then
                local px, py, pz = rotate(x, y, z)
                obj.draw(px, py, pz, 1, math_max(0, alpha), -rx, -ry, -rz)
            end
            local k = 1 + d * (cfg.m3_size or 0) * 0.01
            row[j] = { x * k, y * k, z * k, alpha }
        end
    end
    if dots then obj.setoption("billboard", 0) end
    if (cfg.m3_face or 100) > 0 then
        local color = cfg.m3_col or 0xffffff
        local red, green, blue = math_floor(color / 65536) % 256 / 255, math_floor(color / 256) % 256 / 255, color % 256 / 255
        obj.load("figure", "四角形", 0xffffff, 1)
        local batch = {}
        local function triangle(a, b, c, fade)
            local opacity = math_max(0, math_min(1, 1 - fade)) * (cfg.m3_face or 100) * 0.01
            local k = #batch
            batch[k + 1] = { a[1], a[2], a[3], red, green, blue, opacity }
            batch[k + 2] = { b[1], b[2], b[3], red, green, blue, opacity }
            batch[k + 3] = { c[1], c[2], c[3], red, green, blue, opacity }
        end
        for i = 0, n do
            local row, nextrow = points[i], points[(i + 1) % (n + 1)]
            local level = data and data[i + 1] or 0
            for j = 0, m - 1 do
                local k = (j + 1) % m
                local a, b, c, d = row[k], nextrow[k], nextrow[j], row[j]
                if automatic then
                    local tint = HSV(d[4] * 36 + 200 + level / 45, 30 + level / 23, 100)
                    red, green, blue = math_floor(tint / 65536) % 256 / 255, math_floor(tint / 256) % 256 / 255, tint % 256 / 255
                end
                triangle(a, b, c, a[4] * b[4])
                triangle(a, c, d, c[4] * d[4])
            end
            if #batch >= 3000 then obj.drawpoly(batch, 3, 1); batch = {} end
        end
        if #batch > 0 then obj.drawpoly(batch, 3, 1) end
    end
end

end

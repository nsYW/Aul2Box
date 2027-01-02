-- Aul2Box Shared Audio & Spectrum Visualizer Runtime
-- Loaded lazily via B.lib("audio_vis") from @Aul2Box_Spectrum.obj2 and @Aul2Box_Audio.anm2.

local M = {}

local math_abs   = math.abs
local math_cos   = math.cos
local math_exp   = math.exp
local math_floor = math.floor
local math_huge  = math.huge
local math_log   = math.log
local math_max   = math.max
local math_min   = math.min
local math_pi    = math.pi
local math_sin   = math.sin
local math_sqrt  = math.sqrt
local table_sort = table.sort
local _unpack    = unpack or table.unpack

local TWO_PI  = 2.0 * math_pi
local DEG2RAD = math_pi / 180.0

local function safe_clamp(v, lo, hi, def)
    if type(v) ~= "number" or v ~= v or v == math_huge or v == -math_huge then return def end
    if v < lo then return lo elseif v > hi then return hi end
    return v
end

local function cl(v, hi)
    return math_max(0.0, math_min(hi, v))
end

local function cr_interp(y0, y1, y2, y3, f)
    local f2 = f * f
    local f3 = f2 * f
    return 0.5 * ((2.0 * y1) + (-y0 + y2) * f + (2.0 * y0 - 5.0 * y1 + 4.0 * y2 - y3) * f2 + (-y0 + 3.0 * y1 - 3.0 * y2 + y3) * f3)
end

local function hann_env(u)
    local wv = 0.5 * (1.0 - math_cos(TWO_PI * u))
    return (wv > 0.0) and (wv ^ 0.55) or 0.0
end

local function make_palette(G, cols)
    local pal_stops = {}
    if type(cols) == "table" and #cols > 0 then
        for i = 1, #cols do
            local it = cols[i]
            pal_stops[i] = { pos = (it and it.pos) or ((i - 1) / math_max(#cols - 1, 1)), col = (it and it.col) or 0x38bdf8 }
        end
        table_sort(pal_stops, function(a, b) return a.pos < b.pos end)
    else
        pal_stops = { { pos = 0, col = 0x38bdf8 }, { pos = 0.5, col = 0xa855f7 }, { pos = 1, col = 0xf43f5e } }
    end
    return function(u)
        u = G.saturate(u)
        local n = #pal_stops
        if n == 1 or u <= pal_stops[1].pos then return G.hex_to_rgb(pal_stops[1].col) end
        if u >= pal_stops[n].pos then return G.hex_to_rgb(pal_stops[n].col) end
        for i = 1, n - 1 do
            local a, b = pal_stops[i], pal_stops[i + 1]
            if u >= a.pos and u <= b.pos then
                local f = (b.pos > a.pos + 1e-6) and ((u - a.pos) / (b.pos - a.pos)) or 0.0
                local r1, g1, b1 = G.hex_to_rgb(a.col)
                local r2, g2, b2 = G.hex_to_rgb(b.col)
                return G.lerp_oklab(r1, g1, b1, r2, g2, b2, f)
            end
        end
        return G.hex_to_rgb(pal_stops[n].col)
    end
end

local function evict_lru(cache, keep_key, max_n, nat)
    local n_live, oldest_k, oldest_seq = 0, nil, math_huge
    for k, v in pairs(cache) do
        if k ~= keep_key then
            n_live = n_live + 1
            local s = (type(v) == "table" and v.seq) or 0
            if s < oldest_seq then oldest_seq = s; oldest_k = k end
        end
    end
    if n_live >= max_n and oldest_k then
        if nat and type(nat.destroy) == "function" then
            local ev = cache[oldest_k]
            if type(ev) == "table" and ev.mir_h then pcall(nat.destroy, ev.mir_h) end
        end
        cache[oldest_k] = nil
    end
end

local function ensure_mir_handle(nat, st, sr, sr_sig, fallback_gc)
    local valid_h = (st.mir_h ~= nil) and (st.mir_sr == sr_sig) and (type(nat.is_valid) ~= "function" or nat.is_valid(st.mir_h))
    if not valid_h then
        if st.mir_h and type(nat.destroy) == "function" then pcall(nat.destroy, st.mir_h) end
        st.mir_h, st.mir_gc, st.mir_sr = nil, nil, 0
        local ok_c, hnd = pcall(nat.audio_mir_create, sr)
        if ok_c and hnd then
            st.mir_h = hnd
            st.mir_sr = sr_sig
            if type(nat.wrap_handle) == "function" then
                local ok_w, ud = pcall(nat.wrap_handle, hnd)
                if ok_w then st.mir_gc = ud end
            end
            if fallback_gc and not st.mir_gc and type(nat.destroy) == "function" then
                local ok_f, ffi = pcall(require, "ffi")
                if ok_f and ffi and type(hnd) == "cdata" then
                    pcall(ffi.gc, hnd, function(x) pcall(nat.destroy, x) end)
                elseif type(newproxy) == "function" then
                    local px = newproxy(true)
                    local mt = getmetatable(px)
                    local h_ref, d_fn = hnd, nat.destroy
                    mt.__gc = function() pcall(d_fn, h_ref) end
                    st.mir_gc = px
                end
            end
        end
    end
    return st.mir_h
end

local function eval_bpm_pulse(obj, G, bpm_source, bpm_layer, scene_t, slope, scale, nat_analyze)
    local pulse = 0.0
    if G and G.media_tempo then
        local beat = G.media_tempo(obj, bpm_source, bpm_layer, scene_t)
        if beat then return math_max(0.0, 1.0 - (beat % 1.0) * slope) * scale end
    end
    if type(obj.getinfo) == "function" then
        local ok_bl, bl = pcall(obj.getinfo, "bpm_list")
        if ok_bl and type(bl) == "table" and #bl > 0 then
            local cur_b = bl[1]
            for bi = 1, #bl do
                local item = bl[bi]
                if type(item) == "table" and type(item.start) == "number" and item.start <= scene_t + 1e-6 then
                    cur_b = item
                end
            end
            if type(cur_b) == "table" and type(cur_b.tempo) == "number" and cur_b.tempo > 0 then
                local off = (type(cur_b.offset) == "number") and cur_b.offset or (cur_b.start or 0.0)
                local bpos = (scene_t - off) * (cur_b.tempo / 60.0)
                local bph = bpos - math_floor(bpos)
                pulse = math_max(0.0, 1.0 - bph * slope) * scale
            end
        else
            local ok_b, tempo, _, boff = pcall(obj.getinfo, "bpm")
            if ok_b and type(tempo) == "number" and tempo > 0 then
                local bpos = (scene_t - (type(boff) == "number" and boff or 0.0)) * (tempo / 60.0)
                local bph = bpos - math_floor(bpos)
                pulse = math_max(0.0, 1.0 - bph * slope) * scale
            end
        end
    end
    if pulse <= 0.0 and nat_analyze and type(nat_analyze.beat_phase) == "number" then
        pulse = math_max(0.0, 1.0 - (nat_analyze.beat_phase % 1.0) * slope) * scale
    end
    return pulse
end

local function acquire_audio_mir_frame(obj, G, nat, st, dt, is_ref, need_chroma)
    local function block(kind, limit)
        if G and G.frame_audio_block then return G.frame_audio_block(obj, kind, limit) end
        return pcall(obj.getaudio, nil, "audiobuffer", kind, limit)
    end
    local ok_p, n_pcm, rate_p, pcm_buf, rms, peak
    if G and G.frame_mir then
        ok_p, n_pcm, rate_p, pcm_buf, rms, peak = G.frame_audio_block(obj, "pcm", 2048, true)
    else
        ok_p, n_pcm, rate_p, pcm_buf = block("pcm", 2048)
    end
    local ok_s, n_spec, rate_s, spec_buf = block("spectrum", 1024)
    local has_pcm  = ok_p and type(pcm_buf) == "table" and (n_pcm or 0) > 0
    local has_spec = ok_s and type(spec_buf) == "table" and (n_spec or 0) >= 16
    local sr = (ok_p and rate_p and rate_p > 0) and rate_p or ((ok_s and rate_s and rate_s > 0) and rate_s or 48000)
    local sr_sig = math_floor(sr + 0.5)
    local cur_spec = has_spec and spec_buf or nil

    local bins84, chroma12, nat_res, used_native = {}, need_chroma and {} or nil, nil, false
    if need_chroma then
        for c = 1, 12 do chroma12[c] = 0.0 end
    end
    if has_pcm and (n_pcm or 0) >= 256 and nat and type(nat.audio_mir_create) == "function" and type(nat.audio_cqt) == "function" then
        local hnd = ensure_mir_handle(nat, st, sr, sr_sig, false)
        if hnd then
            local b84, ch12
            if G and G.frame_mir then
                b84, ch12, nat_res = G.frame_mir(nat, hnd, pcm_buf, sr, dt, is_ref)
            else
                local ok, b, c = pcall(nat.audio_cqt, hnd, pcm_buf, sr)
                if ok then b84, ch12 = b, c end
            end
            if type(b84) == "table" and #b84 >= 84 then
                bins84, used_native = b84, true
                if need_chroma and type(ch12) == "table" and #ch12 >= 12 then chroma12 = ch12 end
            end
        end
    end
    if has_pcm and not rms then
        local sum = 0
        peak = 0
        for i = 1, n_pcm do
            local v = (pcm_buf[i] or 0) / 32768
            sum, peak = sum + v * v, math_max(peak, math_abs(v))
        end
        rms = math_sqrt(sum / n_pcm)
    end
    local pcm_rms, pcm_peak = rms or 0, peak or 0

    if not used_native then
        local nyq, f_min, ns = sr * 0.5, 32.70319566, has_spec and #spec_buf or 0
        for k = 0, 83 do
            local mag = 0.0
            if has_spec and ns > 0 then
                local fbin = ((f_min * (2.0 ^ (k / 12.0))) / nyq) * ns
                local i0 = math_max(1, math_min(ns, math_floor(fbin) + 1))
                local i1 = math_min(ns, i0 + 1)
                local fr = fbin - math_floor(fbin)
                mag = ((spec_buf[i0] or 0.0) * (1.0 - fr) + (spec_buf[i1] or 0.0) * fr) * 0.0025
            elseif has_pcm then
                mag = pcm_rms * 1.4
            end
            bins84[k + 1] = mag
            if need_chroma then
                local pc = (k % 12) + 1
                chroma12[pc] = chroma12[pc] + mag * (1.0 / 7.0)
            end
        end
    elseif need_chroma then
        for c = 1, 12 do chroma12[c] = (chroma12[c] or 0.0) * (1.0 / 7.0) end
    end
    return bins84, chroma12, nat_res, pcm_rms, pcm_peak, used_native, cur_spec, sr
end

local function compute_band_flux(bins84, st, eff_seek, update_cur, nat_res)
    local b_lo, b_mid, b_hi, flux_all = 0.0, 0.0, 0.0, 0.0
    local cur_bins = update_cur and {} or nil
    for i = 1, 84 do
        local bi = math_max(0.0, bins84[i] or 0.0)
        if i <= 24 then b_lo = b_lo + bi elseif i <= 60 then b_mid = b_mid + bi else b_hi = b_hi + bi end
        local lv = math_log(1.0 + bi * 12.0)
        if not eff_seek then
            local pv = st.prev_bins[i] or lv
            if lv > pv then flux_all = flux_all + (lv - pv) end
        end
        if cur_bins then cur_bins[i] = lv end
    end
    if cur_bins then st.cur_bins = cur_bins end
    local onset_all = flux_all / 18.0
    if not eff_seek and nat_res and (nat_res.onset or 0.0) > 0.5 then onset_all = math_max(onset_all, 1.0) end
    return b_lo, b_mid, b_hi, onset_all
end

local function fill_cqt_fallback(raw84, has_spec, spec_buf, has_pcm, pcm_buf, sr, t, goertzel)
    local ns, nyq, f_min = has_spec and #spec_buf or 0, sr * 0.5, 32.70319566
    local np_len = (goertzel and has_pcm) and #pcm_buf or 0
    for k = 0, 83 do
        local fk, mag = f_min * (2.0 ^ (k / 12.0)), 0.0
        if goertzel and np_len >= 256 and fk < 260.0 then
            local win = math_min(np_len, math_max(128, math_floor(sr / fk * 6.0)))
            local coeff = 2.0 * math_cos(TWO_PI * fk / sr)
            local inv_wm1 = 1.0 / math_max(win - 1, 1)
            local s1, s2 = 0.0, 0.0
            for j = 1, win do
                local hann = 0.5 - 0.5 * math_cos(TWO_PI * (j - 1) * inv_wm1)
                local s0 = (pcm_buf[j] or 0.0) * hann + coeff * s1 - s2
                s2 = s1; s1 = s0
            end
            mag = math_sqrt(math_max(0.0, s1 * s1 + s2 * s2 - coeff * s1 * s2)) / math_max(win * 0.25, 1.0)
        elseif has_spec and ns > 0 then
            local fbin = (fk / nyq) * ns
            local i0 = math_max(1, math_min(ns, math_floor(fbin) + 1))
            local i1 = math_min(ns, i0 + 1)
            local fr = fbin - math_floor(fbin)
            mag = ((spec_buf[i0] or 0.0) * (1 - fr) + (spec_buf[i1] or 0.0) * fr) * 0.0025
        elseif goertzel then
            local ph = t * 2.4
            mag = 0.26 * math_max(0, math_sin(ph + k * 0.22)) * math_exp(-math_abs((k % 12) - 4) * 0.35) + 0.18 * math_max(0, math_cos(ph * 1.5 - k * 0.12))
        else
            local ph = t * 2.5
            mag = 0.28 * math_max(0, math_sin(ph + k * 0.20)) * math_exp(-math_abs((k % 12) - 4) * 0.32) + 0.19 * math_max(0, math_cos(ph * 1.4 - k * 0.14))
        end
        raw84[k + 1] = mag
    end
end

-- ============================================================================
-- 1. Triple Audio Ring (音声ビジュアライザー bar_mode == 10)
-- ============================================================================
function M.run_triple_ring(obj, G, P)
    obj = G.bind(obj)
    local time = P.motion_time or obj.time or 0
    local function value(t, i, default, lo, hi)
        local v = type(t) == "table" and tonumber(t[i]) or default
        if v ~= v then return default end
        return math_min(hi, math_max(lo, v))
    end
    local size = math_max(0, math_floor(P.tr_size or 300))
    local scale = size / 300
    local n = math_max(2, math_min(400, math_floor(P.tr_n or 120)))
    local amplitude = (P.tr_len or 30) * size / 100
    local upper, lower = math_max(1, math_floor(P.tr_max or 30000)), math_floor(P.tr_min or 0)
    local source = type(P.vis_file) == "string" and P.vis_file ~= "" and P.vis_file or "audiobuffer"
    local ok, count, _, pcm = G.read_audio_block(obj.getaudio, "pcm", 5000, source)
    if not ok then count, pcm = 1, { 0 } end
    -- Split one PCM window in three. Reversal precedes per-ring seam blending.
    local lengths = {}
    for i = 0, 3 * n - 1 do
        local sample = pcm[math_floor(1 + i * (count - 1) / (3 * n - 1))]
        lengths[P.tr_rev == 1 and 3 * n - i or i + 1] = math_min(upper, math_max(lower, math_abs(sample))) * amplitude / upper
    end
    local seam = math_min(n, math_floor(P.tr_seam or 2))
    if seam > 0 then
        for start = 1, 3 * n, n do
            local avg = 0.5 * (lengths[start] + lengths[start + n - 1])
            lengths[start] = avg
            for j = 1, seam - 1 do
                local a, b = start + j, start + n - j
                lengths[a] = (lengths[a] * j + avg * (seam - j)) / seam
                lengths[b] = (lengths[b] * j + avg * (seam - j)) / seam
            end
        end
    end
    local diameter = {}
    for i, d in ipairs({ 4, 3, 4, 4, 1 }) do
        diameter[i] = math_max(1, value(P.tr_points, i, d, 0, 1024) * scale)
    end
    local phase = {}
    for i, speed in ipairs({ 2, 2.8, 0 }) do
        phase[i] = -time * value(P.tr_rates, i, speed, -10000, 10000) / 180
    end
    local span = size + amplitude + diameter[4]
    if P.tr_bg == 1 then span = math_max(span, 678 * scale) end
    span = math_min(8190, 2 * math_floor(span / 2) + 10)
    local w, h = span + (obj.screen_w or 0) % 2, span + (obj.screen_h or 0) % 2
    obj.setoption("drawtarget", "tempbuffer", w, h)
    obj.clearbuffer("tempbuffer", w, h)
    local fade = (P.tr_fade or 35) * 0.01
    if P.tr_bg == 1 then
        obj.load("figure", "四角形", 0x00001e, 1)
        obj.drawpoly({ { -w / 2, -h / 2, 0, 0, 0 }, { w / 2, -h / 2, 0, 1, 0 }, { w / 2, h / 2, 0, 1, 1 }, { -w / 2, h / 2, 0, 0, 1 } }, 4, 1)
        if size > 0 then
            obj.load("figure", "円", 0x508787, size * 1.2)
            G.render.effect(obj, "ぼかし", "範囲", size * 0.4)
            obj.draw()
            obj.load("figure", "円", 0x4a6074, 36 * scale)
            for k = 1, 5 do
                local radius = scale * (150 + 36 * k)
                local step = (k + 3) / (12 * k + 50)
                local total = TWO_PI / step
                local offset = (time + (P.tr_offset or 1000)) * math_exp((0.205 * (k - 1)) ^ 3) / 35
                for i = 0, math_floor(total) do
                    local angle = i * step - offset
                    obj.draw(radius * math_cos(angle), radius * math_sin(angle), 0, (k + 4) / 18 * (total - i) / total, 0.5)
                end
            end
        end
        if fade > 0 then obj.copybuffer("cache:aul2_tr_bg", "tempbuffer") end
    end
    local function dots(k, tint, radius, rotation, default)
        local total = math_floor(value(P.tr_counts, k, default, 0, 4096))
        obj.load("figure", "円", tint, 2 * diameter[k])
        for i = 0, total - 1 do
            local angle = math_pi * (i * 2 / total + rotation)
            obj.draw(radius * math_cos(angle), radius * math_sin(angle), 0, 0.5)
        end
    end
    dots(1, P.tr_c1, size * 0.25, phase[1], 100)
    dots(2, P.tr_c1, size * 0.475, phase[1], 230)
    dots(3, P.tr_c2, size * 0.5, phase[2], 180)
    -- Batch the bars by tint rather than resizing each individual stamp.
    for band, tint in ipairs({ P.tr_w1, P.tr_w2, P.tr_w3 }) do
        local radius = size * (band + 4) / 16
        local vertices = {}
        obj.load("figure", "円", tint, 2 * diameter[4])
        for i = 0, n - 1 do
            local angle = math_pi * ((i + (band - 1) / 3) * 2 / n + phase[3])
            local x, y = math_cos(angle), math_sin(angle)
            local half = 0.5 * lengths[(band - 1) * n + 1 + i]
            local a, b = radius - half, radius + half
            obj.draw(a * x, a * y, 0, 0.5)
            obj.draw(b * x, b * y, 0, 0.5)
            if half > 0 then
                local dx, dy = diameter[5] * 0.5 * y, diameter[5] * 0.5 * x
                local p = #vertices
                vertices[p + 1] = { b * x + dx, b * y - dy, 0, 0, 0 }
                vertices[p + 2] = { b * x - dx, b * y + dy, 0, 1, 0 }
                vertices[p + 3] = { a * x - dx, a * y + dy, 0, 1, 1 }
                vertices[p + 4] = { a * x + dx, a * y - dy, 0, 0, 1 }
            end
        end
        if #vertices > 0 then
            obj.load("figure", "四角形", tint, 1)
            obj.drawpoly(vertices, 4, 1)
        end
    end
    if P.tr_bg == 1 and fade > 0 then
        obj.copybuffer("object", "cache:aul2_tr_bg")
        obj.draw(0, 0, 0, 1, fade)
    end
    obj.copybuffer("object", "tempbuffer")
    obj.setoption("drawtarget", "framebuffer")
end

-- ============================================================================
-- 2. Bar / 3D / MIR Spectrum (棒スペクトル & 音声ビジュアライザー family_mode==0)
-- ============================================================================
function M.run_bar(obj, G, P, shader_name)
    if not G then error("Aul2Box_Spectrum: aul2box.lua が見つかりません") end
    local bar_mode = P.bar_mode
    local motion_time = P.motion_time or obj.time
    if bar_mode == 9 and P.m3_shell == 1 then
        return G.orb_shell_spectrum(obj, {
            motion_time = motion_time, vis_file = P.vis_file, vis_gain = P.vis_gain, m1_radius = P.m1_radius,
            m3_lats = P.m3_lats, m3_lons = P.m3_lons, m3_avg = P.m3_avg, m3_pitch = P.m3_pitch, m3_spin = P.m3_spin,
            m3_random = P.m3_random, m3_auto = P.m3_auto, m3_point = P.m3_point, m3_col = P.m3_col,
            m3_shift = P.m3_shift, m3_cam = P.m3_cam, m3_size = P.m3_size, m3_face = P.m3_face,
        })
    end
    if bar_mode >= 7 then
        return G.ring_spectrum(obj, {
            motion_time = motion_time,
            ring_mode = bar_mode - 7, canvas_w = P.canvas_w, canvas_h = P.canvas_h, vis_file = P.vis_file,
            vis_gain = P.vis_gain, vis_decay = P.vis_decay, vis_cols = P.vis_cols, vis_mirror = P.vis_mirror,
            vis_peaks = P.vis_peaks, vis_beat_pulse = P.vis_beat_pulse, vis_hdr_glow = P.vis_hdr_glow, vis_glow_int = P.vis_glow_int,
            m1_radius = P.m1_radius, m1_bar_h = P.m1_bar_h, m1_gap = P.m1_gap, m1_bars = P.m1_bars,
            m1_rot_spd = P.m1_rot_spd, m2_octaves = P.m2_octaves, m3_lats = P.m3_lats, m3_lons = P.m3_lons,
            m3_pitch = P.m3_pitch, m3_spin = P.m3_spin, shader = "ps_vis_hdr_ring@円スペクトル@Aul2Box_Spectrum",
        })
    end
    local source = type(P.vis_file) == "string" and P.vis_file ~= "" and P.vis_file or "audiobuffer"
    local mode = math_floor(safe_clamp(bar_mode, 0, 6, 0))
    local w = math_floor(safe_clamp(P.canvas_w, 128, 8192, 1280))
    local h = math_floor(safe_clamp(P.canvas_h, 128, 8192, 720))
    local gain = safe_clamp(P.vis_gain, 0.1, 10.0, 1.8)
    local decay = safe_clamp(P.vis_decay, 0.05, 0.98, 0.78)
    local bpulse = safe_clamp(P.vis_beat_pulse, 0.0, 100.0, 18.0)
    local gint = safe_clamp(P.vis_glow_int, 0.0, 3.0, 1.0)
    local mir_lay = math_floor(safe_clamp(P.mir_layout, 0, 2, 0))
    local show_chr = (P.mir_chroma ~= 0 and P.mir_chroma ~= false)
    local comp_exp = safe_clamp(P.mir_compress, 0.2, 4.0, 1.2)
    local oe_fmin = safe_clamp(P.mir_smooth, 0.2, 20.0, 2.5)
    local onset_s = safe_clamp(P.mir_onset, 0.0, 4.0, 1.3)
    local s_cols = math_floor(safe_clamp(P.spec_cols, 16, 96, 64))
    local s_dir = math_floor(safe_clamp(P.spec_dir, 0, 1, 0))
    local frame = math_floor(safe_clamp(obj.frame, 0, 10000000, 0))
    local fps = safe_clamp(obj.framerate, 1, 1000, 60)
    local dt = 1.0 / fps
    local t = safe_clamp(obj.time, 0, 1e6, 0.0)

    local eval_palette = make_palette(G, P.vis_cols)

    local ok_s, n_spec, rate_s, spec_buf = G.read_audio_block(obj.getaudio, "spectrum", 1024, source)
    local ok_p, n_pcm, rate_p, pcm_buf   = G.read_audio_block(obj.getaudio, "pcm", 2048, source, true)
    local has_pcm  = ok_p and type(pcm_buf) == "table" and (n_pcm or 0) >= 64
    local has_spec = ok_s and type(spec_buf) == "table" and (n_spec or 0) >= 16
    local sr = (ok_p and rate_p and rate_p > 0) and rate_p or ((ok_s and rate_s and rate_s > 0) and rate_s or 48000)

    _G._AU2_VIS_BAR = _G._AU2_VIS_BAR or {}
    _G._AU2_VIS_BAR_SEQ = (_G._AU2_VIS_BAR_SEQ or 0) + 1
    local sr_sig = math_floor(sr + 0.5)
    local vkey = source .. ":" .. tostring(obj.id or (tostring(obj.scene_id or 0) .. ":" .. tostring(obj.layer or 0) .. ":" .. tostring(obj.index or 0) .. ":" .. tostring(obj.effect_id or 1))) .. ":" .. tostring(sr_sig)
    local nat = G.native()
    local vst = _G._AU2_VIS_BAR[vkey]
    local first, duration = obj.frame_s or 0, obj.totalframe or 0
    if not vst or first ~= vst.first or duration ~= vst.duration or frame < vst.last_frame or
       frame > vst.last_frame + 1 or frame == 0 then
        -- A discontinuity must not inherit the previous clip's onset state.
        if vst and vst.mir_h and nat and type(nat.destroy) == "function" then
            pcall(nat.destroy, vst.mir_h)
        end
        evict_lru(_G._AU2_VIS_BAR, vkey, 32, nat)
        vst = {
            last_frame = -1, mir_h = nil, mir_gc = nil, mir_sr = 0,
            smooth84 = {}, oe84 = {}, peak84 = {}, peak_vel = {}, peak_wait = {}, prev_log = {},
            flux_env = 0.0, history = {}, seq = _G._AU2_VIS_BAR_SEQ
        }
        for i = 1, 84 do
            vst.smooth84[i], vst.peak84[i], vst.peak_vel[i], vst.peak_wait[i], vst.prev_log[i] = 0.0, 0.0, 0.0, 0, 0.0
            vst.oe84[i] = G.one_euro_new(oe_fmin, 0.08, 1.0, 0.0)
        end
        vst.first, vst.duration = first, duration
        _G._AU2_VIS_BAR[vkey] = vst
    else
        vst.seq = _G._AU2_VIS_BAR_SEQ
        if type(vst.peak_wait) ~= "table" then vst.peak_wait = {} end
    end

    local raw84, chroma12, used_native, nat_analyze = {}, {}, false, nil
    for c = 1, 12 do chroma12[c] = 0.0 end
    if has_pcm and (n_pcm or 0) >= 256 and nat and type(nat.audio_mir_create) == "function" and type(nat.audio_cqt) == "function" then
        local hnd = ensure_mir_handle(nat, vst, sr, sr_sig, true)
        if hnd then
            local ok_q, b84, ch12 = pcall(nat.audio_cqt, hnd, pcm_buf, sr)
            if ok_q and type(b84) == "table" and #b84 >= 84 then
                raw84 = b84
                if type(ch12) == "table" and #ch12 >= 12 then
                    for c = 1, 12 do chroma12[c] = safe_clamp(ch12[c], 0.0, 4.0, 0.0) end
                end
                used_native = true
            end
            if type(nat.audio_analyze) == "function" then
                if frame ~= vst.last_frame then
                    local ok_a, res = pcall(nat.audio_analyze, hnd, pcm_buf, sr, dt)
                    vst.analysis = ok_a and type(res) == "table" and res or nil
                end
                nat_analyze = vst.analysis
            end
        end
    end
    if not used_native then
        fill_cqt_fallback(raw84, has_spec, spec_buf, has_pcm, pcm_buf, sr, t, true)
    end

    G.spectrum_begin_frame(vst, frame)
    local is_mir = (mode >= 4)
    local pk_wait_f = math_floor(safe_clamp(P.vis_pk_wait, 0, 60, 12))
    local pk_grav_v = safe_clamp(P.vis_pk_grav, 0.1, 10.0, 1.45)
    local flux = 0.0
    local inv_log6 = 1.0 / math_log(6.0)
    local inv_log7 = 1.0 / math_log(7.0)
    for i = 1, 84 do
        local v
        if is_mir then
            local r = math_log(1.0 + math_max(0.0, raw84[i] or 0.0) * gain * 6.0) * inv_log7
            v = math_min(1.5, (math_max(0.0, r)) ^ comp_exp)
        else
            v = G.clamp(math_log(1.0 + math_max(0.0, raw84[i] or 0.0) * gain * 5.0) * inv_log6, 0.0, 1.5)
        end
        if v > (vst.prev_log[i] or 0.0) then flux = flux + (v - (vst.prev_log[i] or 0.0)) end
        vst.prev_log[i] = v
        local sm
        if is_mir then
            local oe = vst.oe84[i]
            if not oe then oe = G.one_euro_new(oe_fmin, 0.08, 1.0, 0.0); vst.oe84[i] = oe end
            oe.f_min = oe_fmin
            sm = math_max(0.0, G.one_euro_step(oe, v, dt))
        else
            local cur = vst.smooth84[i] or 0.0
            sm = (v > cur) and (cur * 0.35 + v * 0.65) or (cur * decay + v * (1 - decay))
        end
        vst.smooth84[i] = sm
        if sm >= (vst.peak84[i] or 0.0) then
            vst.peak84[i], vst.peak_vel[i], vst.peak_wait[i] = sm, 0.0, pk_wait_f
        elseif (vst.peak_wait[i] or 0) > 0 then
            vst.peak_wait[i] = vst.peak_wait[i] - 1
        else
            vst.peak_vel[i] = (vst.peak_vel[i] or 0.0) + dt * pk_grav_v
            vst.peak84[i] = math_max(sm, (vst.peak84[i] or 0.0) - vst.peak_vel[i] * dt)
        end
        local pc = ((i - 1) % 12) + 1
        chroma12[pc] = chroma12[pc] + (vst.smooth84[i] or v) * (1.0 / 7.0)
    end
    do
        local onset_v = is_mir and math_min(1.5, (flux / 18.0) * onset_s) or math_min(1.5, flux / 16.0)
        if nat_analyze and (nat_analyze.onset or 0.0) > 0.5 then
            onset_v = math_max(onset_v, is_mir and (0.85 * onset_s) or 0.9)
        end
        vst.flux_env = math_max(onset_v, vst.flux_env * math_exp(-dt * 7.5))
        local snap = {}
        for i = 1, 84 do snap[i] = vst.smooth84[i] or 0.0 end
        G.spectrum_push(vst.history, snap, 96, frame == vst.last_frame)
        vst.last_frame = frame
    end

    local beat_pulse = 0.0
    if is_mir then
        local scene_t = ((type(obj.frame_s) == "number") and ((obj.frame_s + frame) * dt)) or t
        beat_pulse = eval_bpm_pulse(obj, G, P.bpm_source, P.bpm_layer, scene_t, 3.0, 0.35, nat_analyze)
    end
    local pulse = G.clamp(vst.flux_env + beat_pulse, 0.0, 1.5)
    local pulse_sc = 1.0 + pulse * (bpulse * 0.01)
    local function sample_bin(arr, idx1, total_n)
        local pos = ((idx1 - 1) / math_max(total_n - 1, 1)) * 83.0 + 1.0
        local i0 = math_max(1, math_min(84, math_floor(pos)))
        local i1 = math_min(84, i0 + 1)
        local fr = pos - i0
        return (arr[i0] or 0.0) * (1 - fr) + (arr[i1] or 0.0) * fr
    end

    local _sfx_bar = G.shared_fx()
    local batch = _sfx_bar.render_spectrum_bars(obj, G, {
        safe_clamp = safe_clamp, w = w, h = h, mode = mode,
        vst = vst, pulse = pulse, pulse_sc = pulse_sc,
        eval_palette = eval_palette, sample_bin = sample_bin, chroma12 = chroma12,
        m0_bars = P.m0_bars, m0_span_w = P.m0_span_w, m0_gap = P.m0_gap, m0_max_h = P.m0_max_h,
        m0_led_segs = P.m0_led_segs, m0_led_gap = P.m0_led_gap,
        vis_mirror = P.vis_mirror, vis_peaks = P.vis_peaks, vis_pk_only = P.vis_pk_only,
        m4_cols = P.m4_cols, m4_rows = P.m4_rows, m4_height = P.m4_height, m4_pitch = P.m4_pitch, m4_yaw = P.m4_yaw,
        mir_lay = mir_lay, show_chr = show_chr, s_cols = s_cols, s_dir = s_dir,
    })

    batch.draw(obj, true)
    obj.copybuffer("object", "tempbuffer")
    obj.setoption("drawtarget", "framebuffer")
    G.render.spectrum(obj, shader_name, pulse, 0, (P.vis_hdr_glow and P.vis_hdr_glow ~= 0) and gint or 0, w, h)
end

-- ============================================================================
-- 3. Oscilloscope Waveform (波形オシロ & 音声ビジュアライザー family_mode==1)
-- ============================================================================
function M.run_oscillo(obj, G, P, shader_name)
    if not G then error("Aul2Box_Spectrum: aul2box.lua が見つかりません") end
    local source = type(P.vis_file) == "string" and P.vis_file ~= "" and P.vis_file or "audiobuffer"
    local mode = math_floor(safe_clamp(P.osc_mode, 0, 1, 0))
    local w = math_floor(safe_clamp(P.canvas_w, 128, 8192, 1280))
    local h = math_floor(safe_clamp(P.canvas_h, 128, 8192, 720))
    local gain = safe_clamp(P.vis_gain, 0.1, 10.0, 1.8)
    local gint = safe_clamp(P.vis_glow_int, 0.0, 3.0, 1.0)
    local osc_n = math_floor(safe_clamp(P.m5_pts, 32, 512, 240))
    local amp_o = safe_clamp(P.m5_amp, 10.0, 600.0, 150.0)
    local thick_o = safe_clamp(P.m5_thick, 1.0, 60.0, 4.5)
    local th_sub = safe_clamp(P.os_th_sub, 0.0, 100.0, 0.0) * 0.01
    local sharp_p = safe_clamp(P.os_sharp, 1.0, 6.0, 1.0)
    local frame = math_floor(safe_clamp(obj.frame, 0, 10000000, 0))
    local t = safe_clamp(P.motion_time or obj.time, 0, 1e6, 0.0)

    local function shape_wave_v(v)
        local av = math_abs(v)
        if av <= th_sub then return 0.0 end
        local nv = (av - th_sub) / math_max(1.0 - th_sub, 0.05)
        if sharp_p > 1.001 then nv = nv ^ sharp_p end
        return (v >= 0.0) and nv or -nv
    end

    local eval_palette = make_palette(G, P.vis_cols)

    local ok_p, n_pcm, _, pcm_buf = G.read_audio_block(obj.getaudio, "pcm", 2048, source)
    local has_pcm = ok_p and type(pcm_buf) == "table" and (n_pcm or 0) >= 64

    _G._AU2_VIS_OSC = _G._AU2_VIS_OSC or {}
    _G._AU2_VIS_OSC_SEQ = (_G._AU2_VIS_OSC_SEQ or 0) + 1
    local vkey = source .. ":" .. tostring(obj.id or (tostring(obj.scene_id or 0) .. ":" .. tostring(obj.layer or 0) .. ":" .. tostring(obj.index or 0) .. ":" .. tostring(obj.effect_id or 1)))
    local vst = _G._AU2_VIS_OSC[vkey]
    local first, duration = obj.frame_s or 0, obj.totalframe or 0
    if not vst or first ~= vst.first or duration ~= vst.duration or frame < vst.last_frame or
       frame > vst.last_frame + 1 or frame == 0 then
        evict_lru(_G._AU2_VIS_OSC, vkey, 32, nil)
        vst = { last_frame = -1, wave_history = {}, seq = _G._AU2_VIS_OSC_SEQ }
        vst.first, vst.duration = first, duration
        _G._AU2_VIS_OSC[vkey] = vst
    else
        vst.seq = _G._AU2_VIS_OSC_SEQ
    end

    do
        local lp_passes = math_floor(safe_clamp(P.os_lp, 0, 10, 4) + 0.5)
        local damp_ema = safe_clamp(P.os_smooth, 0, 95, 65) * 0.01
        local raw_target = {}
        local np = has_pcm and #pcm_buf or 0
        if has_pcm and np >= 64 then
            local win_len = math_min(np - 4, math_max(osc_n * 2, 512))
            if win_len < 32 then win_len = math_min(np - 1, 32) end
            local trig_f = 1.0
            if P.m5_trigger ~= 0 and np > win_len + 8 then
                -- Low-pass pre-filtered Schmitt trigger prevents high-frequency cymbal false-triggers
                local max_i = np - win_len - 2
                local mid_i = math_max(2, math_floor(max_i * 0.5))
                local peak = 0.0
                local lp_p = {}
                local acc_lp = (pcm_buf[1] or 0.0) / 32768.0
                for i = 1, np do
                    local v = (pcm_buf[i] or 0.0) / 32768.0
                    acc_lp = acc_lp * 0.78 + v * 0.22
                    lp_p[i] = acc_lp
                    local a = math_abs(acc_lp)
                    if a > peak then peak = a end
                end
                local h_lo = -math_max(0.010, peak * 0.065)
                local h_hi =  math_max(0.010, peak * 0.065)
                local armed = false
                local best_f, best_dist = nil, math_huge
                for i = 2, max_i do
                    local s0 = lp_p[i - 1]
                    local s1 = lp_p[i]
                    if s0 <= h_lo then armed = true end
                    if armed and s0 <= 0.0 and s1 > 0.0 then
                        local ok_rise = (s1 >= h_hi)
                        if not ok_rise then
                            for k = i + 1, math_min(i + 8, np) do
                                if lp_p[k] >= h_hi then ok_rise = true; break end
                            end
                        end
                        if ok_rise then
                            local frac = -s0 / math_max(s1 - s0, 1e-6)
                            local cand = (i - 1) + frac
                            local dist = math_abs(cand - mid_i)
                            if dist < best_dist then best_dist = dist; best_f = cand end
                            armed = false
                        end
                    end
                end
                if best_f then
                    trig_f = best_f
                else
                    local fb_dist = math_huge
                    for i = 2, max_i do
                        local s0 = lp_p[i - 1]
                        local s1 = lp_p[i]
                        if s0 <= 0.0 and s1 > 0.0 then
                            local cand = (i - 1) - s0 / math_max(s1 - s0, 1e-6)
                            local dist = math_abs(cand - mid_i)
                            if dist < fb_dist then fb_dist = dist; trig_f = cand end
                        end
                    end
                end
            end
            local span_s = math_min(np - 2 - trig_f, win_len)
            if span_s < 16 then span_s = math_max(1, np - 2); trig_f = 1.0 end
            local step_s = span_s / math_max(osc_n - 1, 1)
            local half_k = math_max(0, math_min(6, math_floor(step_s * 0.65)))
            local raw_s = {}
            for i = 1, osc_n do
                local pf = trig_f + (i - 1) * step_s
                if half_k >= 1 then
                    local c_idx = math_max(1, math_min(np, math_floor(pf + 0.5)))
                    local wsum, acc = 0.0, 0.0
                    for k = -half_k, half_k do
                        local idx = math_max(1, math_min(np, c_idx + k))
                        local wt = (half_k + 1) - math_abs(k)
                        acc = acc + ((pcm_buf[idx] or 0.0) / 32768.0) * wt
                        wsum = wsum + wt
                    end
                    raw_s[i] = acc / math_max(wsum, 1.0)
                else
                    local p1 = math_max(1, math_min(np, math_floor(pf)))
                    local p0 = math_max(1, p1 - 1)
                    local p2 = math_min(np, p1 + 1)
                    local p3 = math_min(np, p1 + 2)
                    local fr = pf - p1
                    raw_s[i] = cr_interp(
                        (pcm_buf[p0] or 0.0) / 32768.0,
                        (pcm_buf[p1] or 0.0) / 32768.0,
                        (pcm_buf[p2] or 0.0) / 32768.0,
                        (pcm_buf[p3] or 0.0) / 32768.0, fr)
                end
            end
            -- Multi-pass spatial Gaussian [0.25, 0.5, 0.25] low-pass smoothing
            for _ = 1, lp_passes do
                local tmp = {}
                for i = 1, osc_n do
                    local s0 = raw_s[math_max(1, i - 1)]
                    local s1 = raw_s[i]
                    local s2 = raw_s[math_min(osc_n, i + 1)]
                    tmp[i] = 0.25 * s0 + 0.50 * s1 + 0.25 * s2
                end
                raw_s = tmp
            end
            local gain_scale = (mode == 0) and 0.92 or 1.25
            for i = 1, osc_n do
                local sv = shape_wave_v(raw_s[i] * gain * gain_scale)
                raw_target[i] = G.clamp(sv / (1.0 + math_abs(sv) * 0.42), -1.5, 1.5)
            end
        else
            local ph0 = (P.m5_trigger ~= 0) and 0.0 or (t * 4.5)
            for i = 1, osc_n do
                local u = (i - 1) / math_max(osc_n - 1, 1)
                local sv = math_sin(u * TWO_PI * 3 + ph0) * 0.45 + math_sin(u * TWO_PI * 7 - t * 2.2) * 0.18 + math_sin(u * TWO_PI * 13 + t * 5.0) * 0.08
                local v = shape_wave_v(sv * gain * ((mode == 0) and 0.72 or 0.85))
                raw_target[i] = G.clamp(v / (1.0 + math_abs(v) * 0.35), -1.5, 1.5)
            end
        end

        -- Frame-to-frame temporal EMA damping bound to vst lifecycle (mirrored in _G._AUL2_OSC_SMOOTH)
        _G._AUL2_OSC_SMOOTH = _G._AUL2_OSC_SMOOTH or {}
        _G._AUL2_OSC_SMOOTH_SEQ = (_G._AUL2_OSC_SMOOTH_SEQ or 0) + 1
        local sm_key = tostring(obj.scene_id or 0) .. ":" .. tostring(obj.layer or 0) .. ":" .. tostring(obj.index or 0) .. ":" .. tostring(obj.effect_id or 1) .. ":" .. source
        local sm_st = vst.ema_st
        local is_jump = (not sm_st) or (first ~= sm_st.first) or (duration ~= sm_st.duration) or (frame == 0)
            or (math_abs(frame - (sm_st.last_frame or -999)) > 2) or (type(sm_st.cur) ~= "table") or (#sm_st.cur ~= osc_n)
        if is_jump then
            evict_lru(_G._AUL2_OSC_SMOOTH, sm_key, 32, nil)
            sm_st = { last_frame = frame, first = first, duration = duration, prev = nil, cur = raw_target, seq = _G._AUL2_OSC_SMOOTH_SEQ }
            vst.ema_st = sm_st
            _G._AUL2_OSC_SMOOTH[sm_key] = sm_st
        else
            sm_st.seq = _G._AUL2_OSC_SMOOTH_SEQ
            _G._AUL2_OSC_SMOOTH[sm_key] = sm_st
        end

        local w_snap = {}
        local base_wave = nil
        if not is_jump then
            if frame == sm_st.last_frame then
                base_wave = sm_st.prev
            else
                sm_st.prev = sm_st.cur
                base_wave = sm_st.cur
            end
        end
        if type(base_wave) == "table" and #base_wave == osc_n and damp_ema > 0.001 then
            local inv_d = 1.0 - damp_ema
            for i = 1, osc_n do
                w_snap[i] = (base_wave[i] or 0.0) * damp_ema + raw_target[i] * inv_d
            end
        else
            for i = 1, osc_n do w_snap[i] = raw_target[i] end
        end
        sm_st.cur = w_snap
        sm_st.last_frame = frame

        G.spectrum_push(vst.wave_history, w_snap, 36, frame == vst.last_frame)
        vst.last_frame = frame
    end

    obj.setoption("drawtarget", "tempbuffer", w, h)
    obj.clearbuffer("tempbuffer", w, h)
    local batch = G.render.color_batch()
    local add_quad = batch.quad

    -- Subpixel Catmull-Rom smooth polyline stroke with mitered joins and phosphor halo+core
    local function draw_smooth_wave(xs, ys, n_pts, th_base, alpha_base, pal_off, boost_v, is_primary, mirror_y_ref)
        if n_pts < 2 then return end
        local sub = (n_pts <= 180) and 3 or 2
        local sx, sy, su = {}, {}, {}
        local sn = 0
        for i = 1, n_pts - 1 do
            local i0 = math_max(1, i - 1)
            local i1 = i
            local i2 = i + 1
            local i3 = math_min(n_pts, i + 2)
            local x1, x2 = xs[i1], xs[i2]
            local y0, y1, y2, y3 = ys[i0], ys[i1], ys[i2], ys[i3]
            local u1, u2 = (i1 - 1) / (n_pts - 1), (i2 - 1) / (n_pts - 1)
            local steps = (i == n_pts - 1) and sub or (sub - 1)
            for s = 0, steps do
                local f = s / sub
                sn = sn + 1
                sx[sn] = x1 + (x2 - x1) * f
                sy[sn] = cr_interp(y0, y1, y2, y3, f)
                su[sn] = u1 + (u2 - u1) * f
            end
        end
        local function emit_ribbon(y_sign, y_bias, half_w, r_mul, a_mul, white_core)
            local pnx, pny, plx, ply = nil, nil, nil, nil
            for i = 1, sn do
                local cx = sx[i]
                local cy = y_sign * sy[i] + y_bias
                local dx, dy
                if i == 1 then
                    dx, dy = sx[2] - cx, (y_sign * sy[2] + y_bias) - cy
                elseif i == sn then
                    dx, dy = cx - sx[sn - 1], cy - (y_sign * sy[sn - 1] + y_bias)
                else
                    dx, dy = sx[i + 1] - sx[i - 1], (y_sign * sy[i + 1] + y_bias) - (y_sign * sy[i - 1] + y_bias)
                end
                local dl = math_sqrt(dx * dx + dy * dy)
                local nx, ny = 0.0, half_w
                if dl > 1e-4 then nx, ny = (-dy / dl) * half_w, (dx / dl) * half_w end
                if plx ~= nil then
                    local cr, cg, cb
                    if white_core then
                        cr, cg, cb = 1.0, 0.99, 1.0
                    else
                        cr, cg, cb = eval_palette((su[i] * 0.78 + pal_off) % 1.0)
                        cr, cg, cb = cr * r_mul, cg * r_mul, cb * r_mul
                    end
                    local ea = alpha_base * a_mul * (0.25 + 0.75 * hann_env(su[i]))
                    add_quad(plx - pnx, ply - pny, 0, plx + pnx, ply + pny, 0, cx + nx, cy + ny, 0, cx - nx, cy - ny, 0, cr, cg, cb, ea)
                end
                plx, ply, pnx, pny = cx, cy, nx, ny
            end
        end
        -- Pass 1: Soft outer phosphor glow skirt
        emit_ribbon(1.0, 0.0, th_base * 1.35, boost_v * 0.85, is_primary and 0.28 or 0.16, false)
        -- Pass 2: Main luminous phosphor trace
        emit_ribbon(1.0, 0.0, th_base * 0.50, boost_v, 1.0, false)
        -- Pass 3: White-hot CRT beam core
        if is_primary then
            emit_ribbon(1.0, 0.0, math_max(0.65, th_base * 0.19), 1.0, 0.88, true)
        end
        if mirror_y_ref ~= nil then
            emit_ribbon(-1.0, 2.0 * mirror_y_ref, th_base * 0.95, boost_v * 0.42, 0.18, false)
            emit_ribbon(-1.0, 2.0 * mirror_y_ref, th_base * 0.48, boost_v * 0.52, 0.46, false)
        end
    end

    if mode == 0 then
        local n_trails = math_floor(safe_clamp(P.m5_trails, 1, 32, 14))
        local sc_y, sc_x = safe_clamp(P.m5_scroll_y, -120.0, 120.0, 18.0), safe_clamp(P.m5_scroll_x, -120.0, 120.0, -8.0)
        local span_w, span_h = w * 0.90, h * 0.82
        if P.m5_grid ~= 0 then
            local g_r, g_g, g_b = eval_palette(0.15)
            for k = 0, 10 do
                local gx, lw, ga = -span_w * 0.5 + (k / 10) * span_w, (k == 5) and 2.0 or 1.0, (k == 5) and 0.24 or 0.10
                add_quad(gx - lw * 0.5, -span_h * 0.5, 0, gx + lw * 0.5, -span_h * 0.5, 0, gx + lw * 0.5, span_h * 0.5, 0, gx - lw * 0.5, span_h * 0.5, 0, g_r, g_g, g_b, ga)
            end
            for k = 0, 8 do
                local gy, lw, ga = -span_h * 0.5 + (k / 8) * span_h, (k == 4) and 2.0 or 1.0, (k == 4) and 0.24 or 0.10
                add_quad(-span_w * 0.5, gy - lw * 0.5, 0, span_w * 0.5, gy - lw * 0.5, 0, span_w * 0.5, gy + lw * 0.5, 0, -span_w * 0.5, gy + lw * 0.5, 0, g_r, g_g, g_b, ga)
            end
        end
        local avail = math_max(1, math_min(n_trails, #vst.wave_history))
        for tr = avail, 1, -1 do
            local snap = vst.wave_history[tr]
            if type(snap) == "table" and #snap >= 2 then
                local age = tr - 1
                local age_u = (n_trails > 1) and (age / (n_trails - 1)) or 0.0
                local decay_a = math_exp(-age * 0.20) * ((tr == 1) and 0.96 or 0.72)
                local th_tr = math_max(1.1, thick_o * (1.0 - age_u * 0.48))
                local off_x, off_y, sn_raw = age * sc_x, age * sc_y, #snap
                local dn = math_min(sn_raw, 120)
                local vals = {}
                if dn < sn_raw then
                    local step = (sn_raw - 1) / math_max(dn - 1, 1)
                    for i = 1, dn do
                        local pos = 1.0 + (i - 1) * step
                        local i0 = math_max(1, math_min(sn_raw, math_floor(pos)))
                        local i1 = math_min(sn_raw, i0 + 1)
                        local fr = pos - i0
                        vals[i] = (snap[i0] or 0.0) * (1.0 - fr) + (snap[i1] or 0.0) * fr
                    end
                else
                    for i = 1, dn do vals[i] = snap[i] or 0.0 end
                end
                local extra_lp = (tr == 1) and 1 or 2
                for _ = 1, extra_lp do
                    local tmp = {}
                    for i = 1, dn do
                        tmp[i] = 0.25 * vals[math_max(1, i - 1)] + 0.50 * vals[i] + 0.25 * vals[math_min(dn, i + 1)]
                    end
                    vals = tmp
                end
                local amp_hist = amp_o * 0.76 * (1.0 - age_u * 0.22)
                local xs, ys = {}, {}
                for i = 1, dn do
                    local u = (i - 1) / math_max(dn - 1, 1)
                    xs[i] = (u - 0.5) * span_w + off_x
                    ys[i] = vals[i] * amp_hist * hann_env(u) + off_y
                end
                local boost = (tr == 1) and 1.32 or (0.84 * (1.0 - age_u * 0.32))
                draw_smooth_wave(xs, ys, dn, th_tr, decay_a, age_u * 0.25, boost, tr == 1, (P.vis_mirror ~= 0 and tr <= 2) and off_y or nil)
            end
        end
    else
        local layers = math_floor(safe_clamp(P.m3_layers, 1, 4, 2))
        local span_w = w * 0.92
        local snap = vst.wave_history[1] or {}
        local prev_snap = vst.wave_history[2]
        local sn = #snap
        -- Subtle phosphor afterglow ghost from previous frame
        if type(prev_snap) == "table" and #prev_snap >= 2 then
            local pxs, pys = {}, {}
            local psn = #prev_snap
            for i = 1, psn do
                local u = (i - 1) / (psn - 1)
                pxs[i] = (u - 0.5) * span_w
                pys[i] = (prev_snap[i] or 0.0) * amp_o * hann_env(u)
            end
            draw_smooth_wave(pxs, pys, psn, thick_o * 1.15, 0.26, 0.08, 0.85, false, (P.vis_mirror ~= 0) and 0.0 or nil)
        end
        for lay = layers, 1, -1 do
            local lay_u = (lay - 1) / math_max(layers, 1)
            local amp_l, thick_l, alpha_l = amp_o * (1 - lay_u * 0.26), math_max(1.5, thick_o * (1 - lay_u * 0.22)), 0.94 - lay_u * 0.22
            local xs, ys = {}, {}
            for i = 1, osc_n do
                local u = (i - 1) / math_max(osc_n - 1, 1)
                local env_w = hann_env(u)
                local sv = (sn >= i and snap[i] or math_sin(u * TWO_PI * (2 + lay) + t * (3.2 + lay * 0.7)) * 0.45)
                if lay > 1 then sv = sv * 0.82 + math_sin(u * TWO_PI * (lay * 2.5) + t * 3.6) * 0.16 end
                xs[i] = (u - 0.5) * span_w
                ys[i] = sv * amp_l * env_w
            end
            draw_smooth_wave(xs, ys, osc_n, thick_l, alpha_l, lay_u * 0.22, 1.18, lay == 1, (P.vis_mirror ~= 0) and 0.0 or nil)
        end
    end

    batch.draw(obj, true)
    obj.copybuffer("object", "tempbuffer")
    obj.setoption("drawtarget", "framebuffer")
    G.render.spectrum(obj, shader_name, 0.25, 0, (P.vis_hdr_glow and P.vis_hdr_glow ~= 0) and gint or 0, w, h)
end

-- ============================================================================
-- 4. 3D Stereo Waveform (3D立体波形 & 音声ビジュアライザー family_mode==2)
-- ============================================================================
function M.run_wave3d(obj, G, P, shader_name)
    if not G then error("Aul2Box_Spectrum: aul2box.lua が見つかりません") end
    local source = type(P.vis_file) == "string" and P.vis_file ~= "" and P.vis_file or "audiobuffer"
    local motion_time = P.motion_time or obj.time

    if P.v3_mode == 8 then
        obj = G.bind and G.bind(obj) or obj
        -- V1 latitude rings. Use the original row index in every seed, even
        -- when a partial sphere hides some rows. Seeking needs no retained state.
        local radius = safe_clamp(P.v3_lat_rad, 0, 1000, 100)
        local rows = math_floor(safe_clamp(P.v3_lat_rows, 1, 72, 5)) + 1
        local first = math_floor(rows * (1 - safe_clamp(P.v3_vis_pct, 0, 100, 100) / 100)) + 1
        local phase = safe_clamp(P.v3_lat_phase, -1000, 1000, 0)
        local aspect = safe_clamp(P.v3_yratio, 10, 300, 100) * 0.01
        local jitter = math_floor(safe_clamp(P.v3_lat_jitter, 0, 1000, 0))
        local frames = math_floor(safe_clamp(P.v3_lat_frames, 1, 100, 50))
        local smooth = math_floor(safe_clamp(P.v3_lat_smooth, 0, 10, 3))
        local gain = safe_clamp(P.v3_lat_audio, 0, 100, 0)
        local jgain = safe_clamp(P.v3_lat_ja, 0, 100, 0)
        if gain > 0 or jgain > 0 then
            local ok, _, _, buf = G.read_audio_block(obj.getaudio, "spectrum", 1, source)
            local level = ok and (buf[1] or 0) / 5000 or 0
            if gain > 0 then
                local lo, hi = safe_clamp(P.v3_lat_min, 0, 2000, 50), safe_clamp(P.v3_lat_max, 0, 2000, 500)
                radius = safe_clamp(radius * level * gain, math_min(lo, hi), math_max(lo, hi), radius)
            end
            if jgain > 0 then jgain = jgain * level else jgain = 1 end
        else
            jgain = 1
        end
        local density = safe_clamp(P.v3_lat_density, 0, 100, 5) / 100
        local frame = (not P.ease_mode or P.ease_mode == 0) and obj.frame
            or math_floor(safe_clamp(motion_time, 0, 1e7, 0) * safe_clamp(obj.framerate, 1, 1000, 30) + 0.5)
        local rings, total = {}, 0
        if first < rows then
            for i = first, rows do
                local latitude = math_pi / rows * i - math_pi * 0.5 + phase
                while latitude > math_pi * 0.5 do latitude = latitude - math_pi end
                while latitude < -math_pi * 0.5 do latitude = latitude + math_pi end
                local r = radius * math_cos(latitude)
                local count = math_floor(TWO_PI * r * density)
                rings[i] = { r = r, height = radius * math_sin(latitude) * aspect, count = count }
                total = total + count
            end
        end
        if total == 0 then obj.alpha = 0 return end
        local function offset(seed, axis)
            local sum = 0
            for f = 1, frames do sum = sum + obj.rand(-jitter, jitter, seed + frame + f, axis) end
            return sum / frames * jgain
        end
        if jitter > 0 then
            -- The original seed is unchanged at (i-10,j+1). Reuse raw offsets before
            -- smoothing, keeping a flat numeric array per axis instead of a table per dot.
            for i = first, rows do
                local row, other = rings[i], rings[i - 10]
                local x, y, z = {}, {}, {}
                row.x, row.y, row.z = x, y, z
                for j = 1, row.count do
                    if other and j < other.count then
                        x[j], y[j], z[j] = other.x[j + 1], other.y[j + 1], other.z[j + 1]
                    else
                        local k = i * 100 + j * 1000 + 1
                        x[j], y[j], z[j] = offset(k, 1), offset(k * 2, 2), offset(k * 3, 3)
                    end
                end
            end
            for _ = 1, smooth do
                for i = first, rows do
                    local row = rings[i]
                    for j = 1, row.count do
                        local dx, dy, dz, n = 0, 0, 0, 0
                        for k = i - 1, i + 1 do
                            local neighbor = rings[k]
                            if neighbor then
                                for l = j - 1, j + 1 do
                                    local index = l < 1 and row.count - 1 or (l > row.count and 2 or l)
                                    if row.count == 1 then index = l end
                                    if index > 0 and index <= neighbor.count then
                                        dx, dy, dz, n = dx + neighbor.x[index], dy + neighbor.y[index], dz + neighbor.z[index], n + 1
                                    end
                                end
                            end
                        end
                        row.x[j], row.y[j], row.z[j] = dx / n, dy / n, dz / n
                    end
                end
            end
        end
        local rx, ry, rz = obj.rx or 0, obj.ry or 0, obj.rz or 0
        local sx, cx = math_sin(rx * DEG2RAD), math_cos(rx * DEG2RAD)
        local sz, cz = math_sin(rz * DEG2RAD), math_cos(rz * DEG2RAD)
        local aa = math_floor(safe_clamp(P.v3_lat_aa, 1, 8, 2))
        obj.setoption("billboard", 3)
        obj.load("figure", P.v3_lat_fig or "円", P.v3_lat_color or 0xffffff,
                 safe_clamp(P.v3_ptsz, 1, 32, 5) * aa, safe_clamp(P.v3_lat_line, 0, 4000, 4000))
        obj.rx, obj.ry, obj.rz = 0, 0, 0
        -- Flat stamps share a single source and pose. A camera billboard
        -- rotates each sprite around its own centre, so preserve individual draws.
        local xyz, face
        if G.render and G.render.instances and obj.getoption and obj.getoption("camera_mode") == 0
            and (obj.w or 0) > 0 and (obj.h or 0) > 0 then
            local x, y = obj.w / (2 * aa), obj.h / (2 * aa)
            face = { { -x, -y, 0, 0, 0 }, { x, -y, 0, 1, 0 }, { x, y, 0, 1, 1 }, { -x, y, 0, 0, 1 } }
            xyz = {}
        end
        local function flush()
            if not xyz or #xyz == 0 then return end
            if not G.render.instances(obj, face, xyz, 1) then
                for i = 1, #xyz, 3 do obj.draw(xyz[i], xyz[i + 1], xyz[i + 2], 1 / aa) end
            end
            xyz = {}
        end
        for i = first, rows do
            local row = rings[i]
            for j = 1, row.count do
                local yaw = TWO_PI / row.count * j + ry * DEG2RAD
                local x, y, z = row.r * math_cos(yaw), row.height, row.r * math_sin(yaw)
                if row.x then x, y, z = x + row.x[j], y + row.y[j], z + row.z[j] end
                x, y = x * cz - y * sz, y * cz + x * sz
                y, z = y * cx - z * sx, z * cx + y * sx
                if xyz then
                    local k = #xyz
                    xyz[k + 1], xyz[k + 2], xyz[k + 3] = x, y, z
                    if k + 3 == 12288 then flush() end
                else
                    obj.draw(x, y, z, 1 / aa)
                end
            end
        end
        flush()
        obj.rx, obj.ry, obj.rz = rx, ry, rz
        return
    end

    local mode  = math_floor(safe_clamp(P.v3_mode, 0, 7, 0))
    local w     = math_floor(safe_clamp(P.v3_w, 128, 8192, 1280))
    local h     = math_floor(safe_clamp(P.v3_h, 128, 8192, 720))
    local gain  = safe_clamp(P.v3_gain, 0.1, 10.0, 2.0)
    local decay = safe_clamp(P.v3_decay, 0.05, 0.98, 0.76)
    local res   = math_floor(safe_clamp(P.v3_res, 8, 72, 28))
    local span  = safe_clamp(P.v3_span, 80.0, 1400.0, 640.0)
    local amp_v = safe_clamp(P.v3_amp, 20.0, 600.0, 190.0)
    local twist = safe_clamp(P.v3_twist, -720.0, 720.0, 45.0) * DEG2RAD
    local gap_f = 1.0 - safe_clamp(P.v3_gap, 0.0, 80.0, 22.0) * 0.01
    local lw_v  = safe_clamp(P.v3_lw, 0.8, 16.0, 2.4)
    local pitch = safe_clamp(P.v3_pitch, -85.0, 85.0, 26.0) * DEG2RAD
    local yaw   = safe_clamp(P.v3_yaw, -360.0, 360.0, 24.0) * DEG2RAD
    local spin  = safe_clamp(P.v3_spin, -180.0, 180.0, 16.0) * DEG2RAD
    local gint  = safe_clamp(P.v3_gint, 0.0, 3.0, 1.0)
    local frame = math_floor(safe_clamp(obj.frame, 0, 10000000, 0))
    local fps   = safe_clamp(obj.framerate, 1, 1000, 60)
    local dt    = 1.0 / fps
    local t     = safe_clamp(motion_time, 0, 1e6, 0.0)

    local eval_palette = make_palette(G, P.v3_cols)

    local ok_s, n_spec, rate_s, spec_buf = G.read_audio_block(obj.getaudio, "spectrum", 1024, source)
    local ok_p, n_pcm, rate_p, pcm_buf   = G.read_audio_block(obj.getaudio, "pcm", 2048, source, true)
    local has_pcm  = ok_p and type(pcm_buf) == "table" and (n_pcm or 0) >= 64
    local has_spec = ok_s and type(spec_buf) == "table" and (n_spec or 0) >= 16
    local sr = (ok_p and rate_p and rate_p > 0) and rate_p or ((ok_s and rate_s and rate_s > 0) and rate_s or 48000)

    _G._AU2_VIS_3D = _G._AU2_VIS_3D or {}
    _G._AU2_VIS_3D_SEQ = (_G._AU2_VIS_3D_SEQ or 0) + 1
    local sr_sig = math_floor(sr + 0.5)
    local vkey = source .. ":" .. tostring(obj.id or (tostring(obj.scene_id or 0) .. ":" .. tostring(obj.layer or 0) .. ":" .. tostring(obj.index or 0) .. ":" .. tostring(obj.effect_id or 1))) .. ":" .. tostring(sr_sig)
    local nat = G.native()
    local vst = _G._AU2_VIS_3D[vkey]
    local first, duration = obj.frame_s or 0, obj.totalframe or 0
    if not vst or first ~= vst.first or duration ~= vst.duration or frame < vst.last_frame or
       frame > vst.last_frame + 1 or frame == 0 then
        -- A discontinuity must not inherit the previous clip's onset state.
        if vst and vst.mir_h and nat and type(nat.destroy) == "function" then
            pcall(nat.destroy, vst.mir_h)
        end
        evict_lru(_G._AU2_VIS_3D, vkey, 32, nat)
        vst = {
            last_frame = -1,
            mir_h = nil, mir_gc = nil, mir_sr = 0,
            smooth84 = {}, prev_log = {}, flux_env = 0.0, history = {},
            seq = _G._AU2_VIS_3D_SEQ
        }
        for i = 1, 84 do vst.smooth84[i], vst.prev_log[i] = 0.0, 0.0 end
        vst.first, vst.duration = first, duration
        _G._AU2_VIS_3D[vkey] = vst
    else
        vst.seq = _G._AU2_VIS_3D_SEQ
    end

    local raw84, used_native = {}, false
    if has_pcm and (n_pcm or 0) >= 256 and nat and type(nat.audio_mir_create) == "function" and type(nat.audio_cqt) == "function" then
        local hnd = ensure_mir_handle(nat, vst, sr, sr_sig, true)
        if hnd then
            local ok_q, b84 = pcall(nat.audio_cqt, hnd, pcm_buf, sr)
            if ok_q and type(b84) == "table" and #b84 >= 84 then raw84 = b84; used_native = true end
        end
    end
    if not used_native then
        fill_cqt_fallback(raw84, has_spec, spec_buf, false, nil, sr, t, false)
    end

    G.spectrum_begin_frame(vst, frame)
    local flux = 0.0
    local inv_log6 = 1.0 / math_log(6.0)
    for i = 1, 84 do
        local v = G.clamp(math_log(1.0 + math_max(0.0, raw84[i] or 0.0) * gain * 5.0) * inv_log6, 0.0, 1.5)
        if v > (vst.prev_log[i] or 0.0) then flux = flux + (v - (vst.prev_log[i] or 0.0)) end
        vst.prev_log[i] = v
        local cur = vst.smooth84[i] or 0.0
        vst.smooth84[i] = (v > cur) and (cur * 0.35 + v * 0.65) or (cur * decay + v * (1 - decay))
    end
    do
        vst.flux_env = math_max(math_min(1.5, flux / 16.0), vst.flux_env * math_exp(-dt * 7.5))
        local snap = {}
        for i = 1, 84 do snap[i] = vst.smooth84[i] or 0.0 end
        G.spectrum_push(vst.history, snap, 36, frame == vst.last_frame)
        vst.last_frame = frame
    end

    local pulse = G.clamp(vst.flux_env, 0.0, 1.5)
    local function sample_bin(arr, u01)
        local pos = G.saturate(u01) * 83.0 + 1.0
        local i0 = math_max(1, math_min(84, math_floor(pos)))
        local i1 = math_min(84, i0 + 1)
        local fr = pos - i0
        return (arr[i0] or 0.0) * (1 - fr) + (arr[i1] or 0.0) * fr
    end

    local q_cam = G.Quat.from_euler(-pitch, yaw + t * spin, 0.0)
    local focal = math_max(w, h) * 1.15
    local cam_z = focal * 1.15
    local function proj3(x, y, z)
        local rx, ry, rz = q_cam:rotate_vec(x, y, z)
        local p = focal / math_max(cam_z + rz, 100.0)
        return rx * p, ry * p, rz
    end

    obj.setoption("drawtarget", "tempbuffer", w, h)
    obj.clearbuffer("tempbuffer", w, h)
    local batch = G.render.color_batch()
    local add_quad = batch.flat_quad
    local function add_seg(ax, ay, bx, by, r, g, b, a, hw)
        local dx, dy = bx - ax, by - ay
        local dl = math_sqrt(dx * dx + dy * dy)
        if dl > 1e-4 then
            local nx, ny = (-dy / dl) * hw, (dx / dl) * hw
            add_quad(ax - nx, ay - ny, ax + nx, ay + ny, bx + nx, by + ny, bx - nx, by - ny, r, g, b, a)
        end
    end
    local function draw_wire_box(cx, cy, cz, hx, hy, hz, r, g, b, a, hw)
        local p = {}
        local offs = { { -1, -1, -1 }, { 1, -1, -1 }, { 1, 1, -1 }, { -1, 1, -1 }, { -1, -1, 1 }, { 1, -1, 1 }, { 1, 1, 1 }, { -1, 1, 1 } }
        for k = 1, 8 do
            local o = offs[k]
            local sx, sy = proj3(cx + o[1] * hx, cy + o[2] * hy, cz + o[3] * hz)
            p[k] = { sx, sy }
        end
        local edges = { { 1, 2 }, { 2, 3 }, { 3, 4 }, { 4, 1 }, { 5, 6 }, { 6, 7 }, { 7, 8 }, { 8, 5 }, { 1, 5 }, { 2, 6 }, { 3, 7 }, { 4, 8 } }
        for e = 1, 12 do
            local a0, b0 = p[edges[e][1]], p[edges[e][2]]
            add_seg(a0[1], a0[2], b0[1], b0[2], r, g, b, a, hw)
        end
    end

    local v3_mirror = P.v3_mirror
    if mode == 0 then
        local step_x = span / res
        local bw = step_x * gap_f * 0.45
        local bd = bw
        for i = 1, res do
            local u = (i - 1) / math_max(res - 1, 1)
            local u_m = (v3_mirror ~= 0) and (1.0 - math_abs(u * 2.0 - 1.0)) or u
            local bh = math_max(8.0, sample_bin(vst.smooth84, u_m) * amp_v)
            local vx = -span * 0.5 + (i - 0.5) * step_x
            local ang = (u - 0.5) * twist
            local ca, sa = math_cos(ang), math_sin(ang)
            local cr, cg, cb = eval_palette(u_m)
            local y0 = -bh
            local y1 = (v3_mirror ~= 0) and (bh * 0.7) or 0.0
            local function pt(dx, dy, dz) return proj3(vx + dx, dy * ca - dz * sa, dy * sa + dz * ca) end
            local f0x, f0y = pt(-bw, y0, -bd); local f1x, f1y = pt(bw, y0, -bd); local f2x, f2y = pt(bw, y1, -bd); local f3x, f3y = pt(-bw, y1, -bd)
            local b0x, b0y = pt(-bw, y0,  bd); local b1x, b1y = pt(bw, y0,  bd); local b2x, b2y = pt(bw, y1,  bd)
            add_quad(f0x, f0y, f1x, f1y, f2x, f2y, f3x, f3y, cr * 0.95, cg * 0.95, cb * 0.95, 0.90)
            add_quad(b0x, b0y, b1x, b1y, f1x, f1y, f0x, f0y, cr * 1.35, cg * 1.35, cb * 1.35, 0.95)
            add_quad(f1x, f1y, b1x, b1y, b2x, b2y, f2x, f2y, cr * 0.65, cg * 0.65, cb * 0.65, 0.85)
        end
    elseif mode == 1 then
        local step_x = span / res
        local pw = step_x * gap_f * 0.48
        for i = 1, res do
            local u = (i - 1) / math_max(res - 1, 1)
            local u_m = (v3_mirror ~= 0) and (1.0 - math_abs(u * 2.0 - 1.0)) or u
            local lv = sample_bin(vst.smooth84, u_m)
            local ph = math_max(12.0, lv * amp_v * 1.15)
            local vx = -span * 0.5 + (i - 0.5) * step_x
            local vz = math_sin(u * TWO_PI + t * 1.6) * (span * 0.14)
            local ang = (u - 0.5) * twist + lv * 0.7
            local ca, sa = math_cos(ang), math_sin(ang)
            local cr, cg, cb = eval_palette(u_m)
            local boost = 0.85 + lv * 0.85
            local x0, y0 = proj3(vx - pw, -ph * ca, vz - ph * sa)
            local x1, y1 = proj3(vx + pw, -ph * ca, vz - ph * sa)
            local x2, y2 = proj3(vx + pw,  ph * ca, vz + ph * sa)
            local x3, y3 = proj3(vx - pw,  ph * ca, vz + ph * sa)
            add_quad(x0, y0, x1, y1, x2, y2, x3, y3, cr * boost, cg * boost, cb * boost, 0.86)
            add_seg(x0, y0, x1, y1, 1.0, 1.0, 1.0, 0.85, lw_v * 0.45)
        end
    elseif mode == 2 then
        local n_cols = math_min(res, 24)
        local step_x = span / n_cols
        local cs = step_x * gap_f * 0.42
        local hw = lw_v * 0.45
        for i = 1, n_cols do
            local u = (i - 1) / math_max(n_cols - 1, 1)
            local u_m = (v3_mirror ~= 0) and (1.0 - math_abs(u * 2.0 - 1.0)) or u
            local lv = sample_bin(vst.smooth84, u_m)
            local stacks = math_max(1, math_min(8, math_floor(lv * 7.5 + 1.0)))
            local vx = -span * 0.5 + (i - 0.5) * step_x
            local cr, cg, cb = eval_palette(u_m)
            for s = 0, stacks - 1 do
                local cy = (amp_v * 0.45) - (s + 0.5) * (cs * 2.2)
                local cz = math_sin((u + s * 0.08) * twist) * cs * 1.4
                local a = G.clamp(0.45 + (s / 8.0) * 0.55, 0.35, 0.96)
                draw_wire_box(vx, cy, cz, cs, cs, cs, cr * (0.85 + s * 0.12), cg * (0.85 + s * 0.12), cb * (0.85 + s * 0.12), a, hw)
            end
        end
    elseif mode == 3 then
        local rings = math_min(res, 24)
        local segs = 32
        local base_r = span * 0.28
        local hw = lw_v * 0.5
        for r = rings, 1, -1 do
            local hist = vst.history[r] or vst.smooth84
            local ru = (r - 1) / math_max(rings - 1, 1)
            local vz = (ru - 0.5) * (span * 1.15)
            local df = 1.0 - ru * 0.72
            local cr, cg, cb = eval_palette(ru)
            local px0, py0, px_f, py_f = nil, nil, nil, nil
            for s = 0, segs do
                local su = (s % segs) / segs
                local u_m = (v3_mirror ~= 0) and (1.0 - math_abs(su * 2.0 - 1.0)) or su
                local amp = sample_bin(hist, u_m) * amp_v * 0.65
                local ang = su * TWO_PI + ru * twist
                local rr = base_r + amp
                local sx, sy = proj3(math_cos(ang) * rr, math_sin(ang) * rr, vz)
                if px0 ~= nil then
                    add_seg(px0, py0, sx, sy, cr * (0.9 + df * 0.4), cg * (0.9 + df * 0.4), cb * (0.9 + df * 0.4), G.clamp(df * 0.95, 0.14, 0.96), hw)
                else
                    px_f, py_f = sx, sy
                end
                px0, py0 = sx, sy
            end
            if px0 and px_f then add_seg(px0, py0, px_f, py_f, cr, cg, cb, G.clamp(df * 0.95, 0.14, 0.96), hw) end
        end
    elseif mode == 4 then
        local rings = math_min(res, 22)
        local segs = 40
        local max_r = span * 0.55
        local hw = lw_v * 0.5
        for r = rings, 1, -1 do
            local ru = r / rings
            local u_m = (v3_mirror ~= 0) and (1.0 - math_abs(ru * 2.0 - 1.0)) or ru
            local hist = vst.history[math_min(r, #vst.history)] or vst.smooth84
            local rr = ru * max_r
            local cr, cg, cb = eval_palette(u_m)
            local px0, py0 = nil, nil
            for s = 0, segs do
                local su = (s % segs) / segs
                local ang = su * TWO_PI + ru * twist
                local lv = sample_bin(hist, (v3_mirror ~= 0) and (1.0 - math_abs(su * 2.0 - 1.0)) or su)
                local vy = -lv * amp_v * (0.45 + 0.55 * (1.0 - ru * 0.5))
                local sx, sy = proj3(math_cos(ang) * rr, vy, math_sin(ang) * rr)
                if px0 ~= nil then
                    add_seg(px0, py0, sx, sy, cr * (0.85 + lv * 0.6), cg * (0.85 + lv * 0.6), cb * (0.85 + lv * 0.6), 0.90, hw)
                end
                px0, py0 = sx, sy
            end
        end
    elseif mode == 5 then
        local lats = math_max(6, math_min(20, math_floor(res * 0.55)))
        local lons = math_max(12, math_min(36, res))
        local base_r = span * 0.30
        local hw = lw_v * 0.45
        local sx_g, sy_g, sv_g = {}, {}, {}
        local stride = lons + 1
        for il = 0, lats do
            local vl = il / lats
            local phi = vl * math_pi
            local sp, cp = math_sin(phi), math_cos(phi)
            for io = 0, lons do
                local uo = (io % lons) / lons
                local th = uo * TWO_PI + vl * twist
                local ub = G.saturate(vl * 0.6 + (1.0 - math_abs(uo * 2.0 - 1.0)) * 0.4)
                local lv = sample_bin(vst.smooth84, ub)
                local rr = base_r + lv * amp_v * 0.72
                local idx = il * stride + io + 1
                sx_g[idx], sy_g[idx] = proj3(rr * sp * math_cos(th), rr * cp, rr * sp * math_sin(th))
                sv_g[idx] = lv
            end
        end
        for il = 0, lats - 1 do
            local cr, cg, cb = eval_palette((il + 0.5) / lats)
            for io = 0, lons - 1 do
                local i00 = il * stride + io + 1
                local i10 = i00 + 1
                local i01 = (il + 1) * stride + io + 1
                local lv = 0.5 * (sv_g[i00] + sv_g[i10])
                local boost = 0.95 + lv * 0.75
                add_seg(sx_g[i00], sy_g[i00], sx_g[i10], sy_g[i10], cr * boost, cg * boost, cb * boost, 0.88, hw)
                if il > 0 then add_seg(sx_g[i00], sy_g[i00], sx_g[i01], sy_g[i01], cr * boost, cg * boost, cb * boost, 0.62, hw * 0.8) end
            end
        end
    elseif mode == 6 then
        local zrows = math_floor(safe_clamp(P.v3_zrows, 4, 36, 16))
        local xcols = math_max(6, math_min(64, res))
        local sm_pass = math_floor(safe_clamp(P.v3_smooth, 0, 6, 1))
        local n_amp = safe_clamp(P.v3_noise, 0.0, 300.0, 35.0)
        local show_dots = (P.v3_dots ~= 0)
        local show_lx = (P.v3_lat_x ~= 0)
        local show_lz = (P.v3_lat_z ~= 0)
        local show_drop = (P.v3_drop ~= 0)
        local grid_d = span * 0.92
        local hw = lw_v * 0.45

        local hg, hg2 = {}, {}
        for r = 1, zrows do
            local ru = (r - 1) / math_max(zrows - 1, 1)
            local hist = vst.history[math_min(r, math_max(1, #vst.history))] or vst.smooth84
            for c = 1, xcols do
                local u = (c - 1) / math_max(xcols - 1, 1)
                local u_m = (v3_mirror ~= 0) and (1.0 - math_abs(u * 2.0 - 1.0)) or u
                local aud_h = sample_bin(hist, u_m) * amp_v
                local n_val = 0.0
                if n_amp > 0.01 then
                    local nx = u * 3.8 + t * 0.55
                    local nz = ru * 3.2 - t * 0.42
                    if type(G.simplex2) == "function" then
                        n_val = (G.simplex2(nx, nz) * 0.70 + G.simplex2(nx * 2.1 + 7.3, nz * 2.1 - 3.1) * 0.30) * n_amp
                    else
                        n_val = (math_sin(nx * 2.4 + nz * 1.6) * 0.55 + math_cos(nz * 3.1 - nx * 1.9 + t * 1.4) * 0.45) * n_amp
                    end
                end
                local twist_w = math_sin((u - 0.5) * twist + ru * 2.2) * (amp_v * 0.12)
                hg[(r - 1) * xcols + c] = aud_h + n_val + twist_w
            end
        end
        for _ = 1, sm_pass do
            for r = 1, zrows do
                local r0 = math_max(1, r - 1)
                local r1 = math_min(zrows, r + 1)
                for c = 1, xcols do
                    local c0 = math_max(1, c - 1)
                    local c1 = math_min(xcols, c + 1)
                    local idx = (r - 1) * xcols + c
                    hg2[idx] = (hg[idx] * 4.0 + hg[(r0 - 1) * xcols + c] + hg[(r1 - 1) * xcols + c] + hg[(r - 1) * xcols + c0] + hg[(r - 1) * xcols + c1]) * 0.125
                end
            end
            hg, hg2 = hg2, hg
        end

        local px_g, py_g, pz_g, fx_g, fy_g, sc_g = {}, {}, {}, {}, {}, {}
        for r = 1, zrows do
            local ru = (r - 1) / math_max(zrows - 1, 1)
            local vz = (ru - 0.5) * grid_d
            for c = 1, xcols do
                local u = (c - 1) / math_max(xcols - 1, 1)
                local vx = (u - 0.5) * span
                local idx = (r - 1) * xcols + c
                local sx, sy, rz = proj3(vx, -hg[idx], vz)
                px_g[idx], py_g[idx], pz_g[idx] = sx, sy, rz
                sc_g[idx] = focal / math_max(cam_z + rz, 100.0)
                if show_drop then
                    fx_g[idx], fy_g[idx] = proj3(vx, 0.0, vz)
                end
            end
        end

        for r = zrows, 1, -1 do
            local ru = (r - 1) / math_max(zrows - 1, 1)
            local df = 1.0 - ru * 0.62
            local la = G.clamp(0.88 * df, 0.14, 0.94)
            for c = 1, xcols do
                local u = (c - 1) / math_max(xcols - 1, 1)
                local u_m = (v3_mirror ~= 0) and (1.0 - math_abs(u * 2.0 - 1.0)) or u
                local idx = (r - 1) * xcols + c
                local hn = G.saturate((hg[idx] + n_amp) / math_max(amp_v + n_amp, 1.0))
                local cr, cg, cb = eval_palette(G.saturate(u_m * 0.68 + hn * 0.32))
                local boost = 0.80 + hn * 0.75 + pulse * 0.25
                if show_drop then
                    add_seg(px_g[idx], py_g[idx], fx_g[idx], fy_g[idx], cr * 0.72, cg * 0.72, cb * 0.72, la * 0.45, math_max(0.6, hw * 0.65))
                end
                if show_lx and c < xcols then
                    local i_r = idx + 1
                    add_seg(px_g[idx], py_g[idx], px_g[i_r], py_g[i_r], cr * boost, cg * boost, cb * boost, la, hw)
                end
                if show_lz and r < zrows then
                    local i_d = idx + xcols
                    add_seg(px_g[idx], py_g[idx], px_g[i_d], py_g[i_d], cr * boost * 0.85, cg * boost * 0.85, cb * boost * 0.85, la * 0.80, hw * 0.85)
                end
                if show_dots then
                    local dr = math_max(1.4, (lw_v * 1.15 + hn * 2.6) * sc_g[idx])
                    local sx, sy = px_g[idx], py_g[idx]
                    local da = G.clamp(la * 1.08, 0.20, 0.98)
                    add_quad(sx, sy - dr, sx + dr, sy, sx, sy + dr, sx - dr, sy, cr * (boost + 0.25), cg * (boost + 0.25), cb * (boost + 0.25), da)
                end
            end
        end
    else
        local yph = (safe_clamp(P.v3_yphase, -360.0, 360.0, 0.0) + t * safe_clamp(P.v3_yspd, -180.0, 180.0, 30.0)) / 360.0
        local yrat = safe_clamp(P.v3_yratio, 10.0, 300.0, 100.0) * 0.01
        local vis_f = safe_clamp(P.v3_vis_pct, 5.0, 100.0, 100.0) * 0.01
        local ptsz = safe_clamp(P.v3_ptsz, 1.0, 32.0, 5.0)
        local lats = math_max(6, math_min(36, math_floor(res * 0.75)))
        local base_r = span * 0.34
        local dots = {}
        for il = 0, lats - 1 do
            local vl = ((il + 0.5) / lats + yph) % 1.0
            if vl < 0.0 then vl = vl + 1.0 end
            if vl <= vis_f then
                local phi = vl * math_pi
                local sp, cp = math_sin(phi), math_cos(phi)
                local n_ring = math_max(4, math_floor(res * 1.45 * math_max(0.16, sp) + 0.5))
                for io = 0, n_ring - 1 do
                    local uo = io / n_ring
                    local th = uo * TWO_PI + vl * twist
                    local ub = G.saturate(vl * 0.62 + (1.0 - math_abs(uo * 2.0 - 1.0)) * 0.38)
                    local lv = sample_bin(vst.smooth84, ub)
                    local rr = base_r + lv * amp_v * 0.72
                    local sx, sy, rz = proj3(rr * sp * math_cos(th), rr * cp * yrat, rr * sp * math_sin(th))
                    local p_sc = focal / math_max(cam_z + rz, 100.0)
                    dots[#dots + 1] = { sx = sx, sy = sy, rz = rz, sc = p_sc, lv = lv, u = vl }
                end
            end
        end
        table_sort(dots, function(a, b) return a.rz > b.rz end)
        for di = 1, #dots do
            local d = dots[di]
            local cr, cg, cb = eval_palette(d.u)
            local df = G.clamp(1.0 - (d.rz / math_max(base_r * 2.5, 100.0)) * 0.45, 0.22, 1.0)
            local dr = math_max(1.2, ptsz * (0.65 + d.lv * 0.95) * d.sc)
            local boost = (0.90 + d.lv * 0.95 + pulse * 0.30) * (0.65 + 0.45 * df)
            local da = G.clamp(0.92 * df, 0.16, 0.98)
            local sx, sy = d.sx, d.sy
            local dr7 = dr * 0.7071
            add_quad(sx, sy - dr, sx + dr7, sy - dr7, sx + dr, sy, sx + dr7, sy + dr7, cr * boost, cg * boost, cb * boost, da)
            add_quad(sx, sy - dr, sx + dr7, sy + dr7, sx, sy + dr, sx - dr7, sy + dr7, cr * boost, cg * boost, cb * boost, da)
            add_quad(sx, sy - dr, sx - dr7, sy + dr7, sx - dr, sy, sx - dr7, sy - dr7, cr * boost, cg * boost, cb * boost, da)
        end
    end

    batch.draw(obj, true)
    obj.copybuffer("object", "tempbuffer")
    obj.setoption("drawtarget", "framebuffer")
    G.render.spectrum(obj, shader_name, pulse, 1, (P.v3_glow and P.v3_glow ~= 0) and gint or 0, w, h)
end

-- ============================================================================
-- 5. Audio Reactive FX (音リアクト & 音声パネル family_mode==0)
-- ============================================================================
function M.run_audio_react(obj, G, P, shader_name)
    if not G then error("Aul2Box_Audio: aul2box.lua が見つかりません") end
    obj = G.bind and G.bind(obj) or obj
    local _abpx = G.render and G.render.pixel or function(o, ...) return o.pixelshader(...) end

    local bmode = math_floor(safe_clamp(P.band_mode, 0, 4, 0))
    if bmode == 4 and (P.at_mode or 0) > 0 then
        if (obj.time or 0) < 0 then return end
        local n = math_floor(safe_clamp(P.at_bands, 1, 256, 32))
        local ok, count, _, buf = G.read_audio_block(obj.getaudio, "spectrum", n)
        local raw = ok and buf[math_floor(safe_clamp(P.at_band, 1, count, 1))] or 0
        local lo, hi = P.at_min or -10000, P.at_max or 10000
        local value = safe_clamp(raw * (P.at_mul or 1) + (P.at_add or 0), math_min(lo, hi), math_max(lo, hi), 0)
        if P.at_mode >= 2 then
            local key = ({ "ox", "oy", "oz", "rx", "ry", "rz", "zoom", "alpha", "cx", "cy", "cz", "sx", "sy", "sz", "aspect" })[(P.at_obj or 0) + 1]
            if key and type(obj[key]) == "number" then obj[key] = obj[key] + value end
        end
        if P.at_mode ~= 2 and P.at_fx and P.at_fx ~= "" and P.at_key and P.at_key ~= "" then
            local args = { P.at_key, value }
            if P.at_k1 and P.at_k1 ~= "" then args[#args + 1] = P.at_k1; args[#args + 1] = P.at_v1 or 0 end
            if P.at_k2 and P.at_k2 ~= "" then args[#args + 1] = P.at_k2; args[#args + 1] = P.at_v2 or 0 end
            obj.effect(P.at_fx, _unpack(args))
        end
        return
    end

    local cnote  = safe_clamp(P.cqt_note, 0, 83, 24)
    local cspan  = safe_clamp(P.cqt_span, 1, 24, 6)
    local cpc    = math_floor(safe_clamp(P.chroma_pc, 0, 12, 0))
    local bdec   = safe_clamp(P.beat_decay, 1.0, 20.0, 7.5)
    local eband  = math_floor(safe_clamp(P.env_band, 0, 3, 0))
    local sv     = safe_clamp(P.sens, 0.1, 10.0, 2.2)
    local thv    = safe_clamp(P.thresh, 0.0, 1.0, 0.08)
    local df     = safe_clamp(P.dyn_f, 0.5, 20.0, 4.5)
    local dz     = safe_clamp(P.dyn_z, 0.1, 2.0, 0.62)
    local dr     = safe_clamp(P.dyn_r, -2.0, 3.0, 0.8)
    local d_sc   = safe_clamp(P.drv_scale, -100.0, 300.0, 28.0)
    local d_sx   = safe_clamp(P.drv_sx, -100.0, 300.0, 0.0)
    local d_sy   = safe_clamp(P.drv_sy, -100.0, 300.0, 0.0)
    local d_ox   = safe_clamp(P.drv_ox, -500.0, 500.0, 0.0)
    local d_oy   = safe_clamp(P.drv_oy, -500.0, 500.0, -24.0)
    local d_oz   = safe_clamp(P.drv_oz, -500.0, 500.0, 0.0)
    local d_rz   = safe_clamp(P.drv_rz, -180.0, 180.0, 0.0)
    local d_al   = safe_clamp(P.drv_alpha, -100.0, 100.0, 0.0)
    local d_bl   = safe_clamp(P.drv_dblur, 0.0, 200.0, 0.0)
    local d_bang = safe_clamp(P.drv_dang, -360.0, 360.0, 0.0) * DEG2RAD
    local d_gl   = safe_clamp(P.drv_glow, 0.0, 4.0, 0.85)
    local d_ca   = safe_clamp(P.drv_ca, 0.0, 4.0, 0.6)

    local frame = math_floor(safe_clamp(obj.frame, 0, 10000000, 0))
    local fps = math_max(safe_clamp(obj.framerate, 1.0, 1000.0, 60.0), 1.0)
    local dt = 1.0 / fps
    local is_ref = (type(obj.getinfo) == "function") and (obj.getinfo("reference_frame") == true) or false

    local nat = G.native()
    _G._AU2_AUDIO_REACT = _G._AU2_AUDIO_REACT or {}
    _G._AU2_AUDIO_REACT_SEQ = (_G._AU2_AUDIO_REACT_SEQ or 0) + 1
    local key = tostring(obj.scene_id or 0) .. ":" .. tostring(obj.layer or 0) .. ":" .. tostring(obj.index or 0) .. ":" .. tostring(obj.effect_id or 1)
    local st = _G._AU2_AUDIO_REACT[key]
    if not st then
        evict_lru(_G._AU2_AUDIO_REACT, key, 32, nat)
        st = {
            last_frame = -1, last_sig = nil, was_seek = true,
            mir_h = nil, mir_gc = nil, mir_sr = 0,
            dyn = G.dynamics2_new(df, dz, dr, 0.0), prev_dyn = nil,
            prev_bins = {}, cur_bins = {}, prev_onset_env = 0.0, onset_env = 0.0, last_val = 0.0,
            f_bins84 = nil, f_chroma12 = nil, f_nat_res = nil, f_pcm_rms = 0.0, f_used_native = false,
            seq = _G._AU2_AUDIO_REACT_SEQ
        }
        _G._AU2_AUDIO_REACT[key] = st
    else
        st.seq = _G._AU2_AUDIO_REACT_SEQ
    end
    -- A trimmed clip can reuse the same effect ID and local frame number.
    local first, duration = obj.frame_s or 0, obj.totalframe or 0
    local new_range = first ~= st.first or duration ~= st.duration
    local frame_changed = new_range or (frame ~= st.last_frame)
    if not is_ref and new_range then st.first, st.duration = first, duration end
    local param_sig = string.format("%d:%.3f:%.3f:%d:%.3f:%d:%d:%.4f:%.4f:%d:%.3f:%.3f:%.3f",
        bmode, cnote, cspan, cpc, bdec, (P.beat_bpm_sync ~= 0) and 1 or 0, eband, sv, thv, (P.use_log ~= 0) and 1 or 0, df, dz, dr)
    param_sig = param_sig .. ":" .. tostring(P.bpm_source) .. ":" .. tostring(P.bpm_layer)
    if bmode == 4 then param_sig = param_sig .. ":" .. tostring(P.audio_signal) .. ":" .. tostring(obj.getinfo("rendering_id")) end
    local param_changed = (param_sig ~= st.last_sig)
    local is_seek = frame_changed and (not is_ref) and (new_range or frame ~= st.last_frame + 1 or frame == 0)

    local energy = st.last_val
    if frame_changed or param_changed or not st.f_bins84 then
        local eff_seek
        if frame_changed then
            eff_seek = is_seek
            if not is_ref then
                if is_seek then
                    -- The native analyser also owns an onset/envelope history.
                    if st.mir_h and nat and type(nat.destroy) == "function" then
                        pcall(nat.destroy, st.mir_h)
                    end
                    st.mir_h, st.mir_gc, st.mir_sr = nil, nil, 0
                    st.prev_bins = {}
                    st.prev_onset_env = 0.0
                    st.onset_env = 0.0
                    st.prev_dyn = nil
                    st.was_seek = true
                else
                    st.prev_bins = st.cur_bins or {}
                    st.prev_onset_env = st.onset_env or 0.0
                    local d0 = st.dyn
                    st.prev_dyn = d0 and { f = d0.f, zeta = d0.zeta, r = d0.r, w = d0.w, xp = d0.xp, y = d0.y, yd = d0.yd } or nil
                    st.was_seek = false
                end
                st.last_frame = frame
            end
        else
            eff_seek = (st.was_seek == true)
        end

        local bins84, chroma12, nat_res, pcm_rms, used_native
        if bmode == 4 then
            -- Direct event queries bypass MIR creation, CQT and spectral flux.
            bins84, pcm_rms, used_native = {}, 0, false
            if frame_changed and not is_ref then st.f_bins84 = nil end
        elseif frame_changed or not st.f_bins84 then
            bins84, chroma12, nat_res, pcm_rms, _, used_native = acquire_audio_mir_frame(obj, G, nat, st, dt, is_ref, true)
            if not is_ref then
                st.f_bins84 = bins84
                st.f_chroma12 = chroma12
                st.f_nat_res = nat_res
                st.f_pcm_rms = pcm_rms
                st.f_used_native = used_native
            end
        else
            bins84 = st.f_bins84
            chroma12 = st.f_chroma12 or {}
            nat_res = st.f_nat_res
            pcm_rms = st.f_pcm_rms or 0.0
            used_native = st.f_used_native == true
        end

        local b_lo, b_mid, b_hi, onset_all = compute_band_flux(bins84, st, eff_seek, frame_changed and not is_ref, nat_res)
        if bmode == 2 and P.beat_bpm_sync ~= 0 then
            local scene_t = ((type(obj.frame_s) == "number") and ((obj.frame_s + frame) * dt)) or safe_clamp(obj.time, 0.0, 1e6, frame * dt)
            local bp = eval_bpm_pulse(obj, G, P.bpm_source, P.bpm_layer, scene_t, 4.0, 1.0, nil)
            if bp > 0.0 then
                onset_all = math_max(onset_all, bp * 0.65)
            end
        end
        local base_onset = st.prev_onset_env or 0.0
        local next_onset = eff_seek and onset_all or math_max(onset_all, base_onset * math_exp(-dt * math_max(bdec, 0.5)))
        if not is_ref then st.onset_env = next_onset end

        local scale_k = used_native and 5.0 or 1.8
        local raw_val = 0.0
        if bmode == 0 then
            local ctr, hw = math_max(1, math_min(84, math_floor(cnote) + 1)), math_max(0, math_floor(cspan * 0.5))
            local lo, hi, acc = math_max(1, ctr - hw), math_min(84, ctr + hw), 0.0
            for i = lo, hi do acc = acc + (bins84[i] or 0.0) end
            raw_val = (acc / math_max(hi - lo + 1, 1)) * (used_native and 5.5 or 1.8)
        elseif bmode == 1 then
            if cpc >= 12 then
                for c = 1, 12 do raw_val = math_max(raw_val, chroma12[c] or 0.0) end
            else
                raw_val = chroma12[math_max(1, math_min(12, cpc + 1))] or 0.0
            end
            raw_val = raw_val * (used_native and 5.5 or 1.8)
        elseif bmode == 2 then
            raw_val = next_onset
        elseif bmode == 4 then
            raw_val = G.frame_audio_level(obj, P.audio_signal)
        else
            if eband == 0 then raw_val = (b_lo / 24.0) * scale_k
            elseif eband == 1 then raw_val = (b_mid / 36.0) * scale_k
            elseif eband == 2 then raw_val = (b_hi / 24.0) * scale_k
            else raw_val = (nat_res and nat_res.env) and (nat_res.env * 3.5) or (pcm_rms * 3.2) end
        end

        raw_val = (P.use_log ~= 0) and (math_log(1.0 + math_max(0.0, raw_val) * sv * 3.0) / math_log(4.0)) or (math_max(0.0, raw_val) * sv)
        raw_val = math_max(0.0, raw_val - thv)
        if eff_seek or not st.prev_dyn then
            if not is_ref then st.dyn = G.dynamics2_new(df, dz, dr, raw_val) end
            energy = raw_val
        elseif is_ref then
            energy = raw_val
        else
            local pd = st.prev_dyn
            local cur_dyn = { f = math_max(df, 0.2), zeta = math_max(dz, 0.05), r = dr, w = TWO_PI * math_max(df, 0.2), xp = pd.xp, y = pd.y, yd = pd.yd }
            energy = math_max(0.0, G.dynamics2_step(cur_dyn, raw_val, dt))
            st.dyn = cur_dyn
        end
        if not is_ref then
            st.last_val = energy
            st.last_sig = param_sig
        end
    end

    energy = G.clamp(energy, 0.0, 3.0)
    local sc_mul = math_max(0.01, 1.0 + energy * (d_sc * 0.01))
    local sx_mul = math_max(0.01, 1.0 + energy * (d_sx * 0.01))
    local sy_mul = math_max(0.01, 1.0 + energy * (d_sy * 0.01))
    obj.sx = (obj.sx or 1.0) * sc_mul * sx_mul
    obj.sy = (obj.sy or 1.0) * sc_mul * sy_mul
    obj.ox = safe_clamp(obj.ox, -1e6, 1e6, 0.0) + energy * d_ox
    obj.oy = safe_clamp(obj.oy, -1e6, 1e6, 0.0) + energy * d_oy
    obj.oz = safe_clamp(obj.oz, -1e6, 1e6, 0.0) + energy * d_oz
    obj.rz = (obj.rz or 0.0) + energy * d_rz
    if d_al ~= 0.0 then obj.alpha = G.saturate((obj.alpha or 1.0) + energy * (d_al * 0.01)) end

    local w, h = safe_clamp(obj.w, 0, 16384, 0), safe_clamp(obj.h, 0, 16384, 0)
    if w > 0 and h > 0 and energy > 0.002 and (d_gl > 0.005 or d_ca > 0.005 or d_bl > 0.05) and type(obj.pixelshader) == "function" then
        local is_filter = (type(obj.getinfo) == "function") and (obj.getinfo("filter") == true) or false
        if not is_filter and (d_bl > 0.05 or d_gl > 0.005) then
            local bl_pad = (d_bl > 0.05) and (d_bl * energy) or 0.0
            local gl_pad = (d_gl > 0.005) and ((4.0 + 14.0 * math_min(1.0, energy)) * d_gl) or 0.0
            local pad = math_floor(math_min(400.0, math_max(bl_pad, gl_pad)) + 0.5)
            if pad > 0 then
                local exp_fn = P.expand_object or (G.render and G.render.expand_object)
                if exp_fn then
                    exp_fn(obj, pad, pad)
                else
                    obj.effect("領域拡張", "上", pad, "下", pad, "左", pad, "右", pad)
                end
                w, h = safe_clamp(obj.w, 0, 16384, w), safe_clamp(obj.h, 0, 16384, h)
            end
        end
        local tR, tG, tB = G.hex_to_rgb(math_floor(safe_clamp(P.drv_tint, 0, 16777215, 0x38bdf8)))
        local _ablast = G.render and G.render.final_pixel or _abpx
        _ablast(obj, shader_name, "object", "object", {
            w, h, energy, d_gl, d_ca, tR, tG, tB, d_bl, math_cos(d_bang), math_sin(d_bang), 0.0
        }, "copy", "clamp")
    end
end

-- ============================================================================
-- 6. Audio Bus Publisher (音声バス & 音声パネル family_mode==2 / filter)
-- ============================================================================
function M.run_audio_bus(obj, G, P)
    if P.pub_on == 0 then return end

    local ch = math_floor(safe_clamp(P.bus_ch, 1, 16, 1))
    local sv = safe_clamp(P.sens, 0.1, 10.0, 2.0)
    local bdec = safe_clamp(P.beat_decay, 1.0, 20.0, 7.5)
    local fmin_hz = safe_clamp(P.bus_fmin, 20.0, 20000.0, 80.0)
    local fmax_hz = safe_clamp(P.bus_fmax, 20.0, 20000.0, 400.0)
    if fmax_hz < fmin_hz then fmin_hz, fmax_hz = fmax_hz, fmin_hz end
    local foff = math_floor(safe_clamp(P.bus_foff, -30, 30, 0) + 0.5)
    local frame = math_floor(safe_clamp(obj.frame, 0, 10000000, 0))
    local fps = math_max(safe_clamp(obj.framerate, 1.0, 1000.0, 60.0), 1.0)
    local dt = 1.0 / fps
    local is_ref = (type(obj.getinfo) == "function") and (obj.getinfo("reference_frame") == true) or false
    local rid = (type(obj.getinfo) == "function") and obj.getinfo("rendering_id") or nil

    local nat = G and G.native and G.native() or nil
    _G._AU2_AUDIO_BUS_ST = _G._AU2_AUDIO_BUS_ST or {}
    _G._AU2_AUDIO_BUS_SEQ = (_G._AU2_AUDIO_BUS_SEQ or 0) + 1
    local key = tostring(obj.scene_id or 0) .. ":" .. tostring(ch) .. ":" .. tostring(obj.effect_id or 1)
    local st = _G._AU2_AUDIO_BUS_ST[key]
    if not st then
        evict_lru(_G._AU2_AUDIO_BUS_ST, key, 32, nat)
        st = {
            last_frame = -1, last_sig = nil, was_seek = true,
            mir_h = nil, mir_gc = nil, mir_sr = 0,
            prev_bins = {}, cur_bins = {}, prev_onset_env = 0.0, onset_env = 0.0, bus_data = nil,
            f_bins84 = nil, f_nat_res = nil, f_pcm_rms = 0.0, f_pcm_peak = 0.0, f_used_native = false,
            f_spec = nil, f_sr = 48000, hist_ring = {}, seq = _G._AU2_AUDIO_BUS_SEQ
        }
        _G._AU2_AUDIO_BUS_ST[key] = st
    else
        st.seq = _G._AU2_AUDIO_BUS_SEQ
        if type(st.hist_ring) ~= "table" then st.hist_ring = {} end
    end
    -- A trimmed clip can reuse the same effect ID and local frame number.
    local first, duration = obj.frame_s or 0, obj.totalframe or 0
    local new_range = first ~= st.first or duration ~= st.duration
    local frame_changed = new_range or (frame ~= st.last_frame)
    local render_changed = (rid == nil or rid ~= st.last_rid or is_ref ~= st.last_ref)
    if not is_ref and new_range then st.first, st.duration = first, duration end
    local param_sig = string.format("%.4f:%.3f:%.1f:%.1f:%d:%d", sv, bdec, fmin_hz, fmax_hz, foff, (P.beat_bpm_sync ~= 0) and 1 or 0)
    param_sig = param_sig .. ":" .. tostring(P.bpm_source) .. ":" .. tostring(P.bpm_layer)
    local param_changed = (param_sig ~= st.last_sig)
    local is_seek = frame_changed and (not is_ref) and (new_range or frame ~= st.last_frame + 1 or frame == 0)

    local out_bus_data = st.bus_data
    if frame_changed or render_changed or param_changed or not st.f_bins84 then
        local eff_seek
        if frame_changed then
            eff_seek = is_seek
            if not is_ref then
                if is_seek then
                    -- The native analyser also owns an onset/envelope history.
                    if st.mir_h and nat and type(nat.destroy) == "function" then
                        pcall(nat.destroy, st.mir_h)
                    end
                    st.mir_h, st.mir_gc, st.mir_sr = nil, nil, 0
                    st.hist_ring = {}
                    st.prev_bins = {}
                    st.prev_onset_env = 0.0
                    st.onset_env = 0.0
                    st.was_seek = true
                else
                    st.prev_bins = st.cur_bins or {}
                    st.prev_onset_env = st.onset_env or 0.0
                    st.was_seek = false
                end
                st.last_frame = frame
            end
        else
            eff_seek = (st.was_seek == true)
        end

        local bins84, nat_res, pcm_rms, pcm_peak, used_native, cur_spec, cur_sr
        if frame_changed or render_changed or not st.f_bins84 then
            bins84, _, nat_res, pcm_rms, pcm_peak, used_native, cur_spec, cur_sr = acquire_audio_mir_frame(obj, G, nat, st, dt, is_ref, false)
            if not is_ref then
                st.f_bins84 = bins84
                st.f_nat_res = nat_res
                st.f_pcm_rms = pcm_rms
                st.f_pcm_peak = pcm_peak
                st.f_used_native = used_native
                st.f_spec = cur_spec
                st.f_sr = cur_sr
            end
        else
            bins84 = st.f_bins84
            nat_res = st.f_nat_res
            pcm_rms = st.f_pcm_rms or 0.0
            pcm_peak = st.f_pcm_peak or 0.0
            used_native = st.f_used_native == true
            cur_spec = st.f_spec
            cur_sr = st.f_sr or 48000
        end

        local b_lo, b_mid, b_hi, onset_all = compute_band_flux(bins84, st, eff_seek, frame_changed and not is_ref, nat_res)
        local bpm_pulse = 0.0
        if P.beat_bpm_sync ~= 0 then
            local scene_t = ((type(obj.frame_s) == "number") and ((obj.frame_s + frame) * dt)) or safe_clamp(obj.time, 0.0, 1e6, frame * dt)
            bpm_pulse = eval_bpm_pulse(obj, G, P.bpm_source, P.bpm_layer, scene_t, 4.0, 1.0, nil)
            if bpm_pulse > 0.0 then
                onset_all = math_max(onset_all, bpm_pulse * 0.65)
            end
        end
        local next_onset = eff_seek and onset_all or math_max(onset_all, (st.prev_onset_env or 0.0) * math_exp(-dt * math_max(bdec, 0.5)))
        if not is_ref then st.onset_env = next_onset end

        local sk = used_native and 5.0 or 1.8
        local m_bass, m_mid, m_treble = (b_lo / 24.0) * sk, (b_mid / 36.0) * sk, (b_hi / 24.0) * sk
        local m_rms = (nat_res and nat_res.env) and (nat_res.env * 3.5) or (pcm_rms * 3.2)
        local m_peak = math_max(pcm_peak, m_rms)

        -- Compute 64-band log-spaced spectrum64 (20Hz..nyquist) and custom_band [fmin_hz..fmax_hz]
        local nyq = math_max(cur_sr * 0.5, 4000.0)
        local spec64 = {}
        local f_lo_s, f_hi_s = 20.0, math_min(20000.0, nyq)
        local log_ratio = math_log(f_hi_s / f_lo_s)
        local ns_raw = (type(cur_spec) == "table") and #cur_spec or 0
        local cqt_f0 = 32.70319566
        local inv_log2 = 1.0 / math_log(2.0)
        for b = 1, 64 do
            local fb = f_lo_s * math_exp(((b - 1) / 63.0) * log_ratio)
            local mag = 0.0
            if ns_raw > 0 then
                local fbin = (fb / nyq) * ns_raw
                local i0 = math_max(1, math_min(ns_raw, math_floor(fbin) + 1))
                local i1 = math_min(ns_raw, i0 + 1)
                local fr = fbin - math_floor(fbin)
                mag = ((cur_spec[i0] or 0.0) * (1.0 - fr) + (cur_spec[i1] or 0.0) * fr) * 0.0025 * 1.8
            else
                local cqt_k = math_log(math_max(fb, cqt_f0) / cqt_f0) * inv_log2 * 12.0 + 1.0
                local k0 = math_max(1, math_min(84, math_floor(cqt_k)))
                local k1 = math_min(84, k0 + 1)
                local fr = math_max(0.0, math_min(1.0, cqt_k - k0))
                mag = ((bins84[k0] or 0.0) * (1.0 - fr) + (bins84[k1] or 0.0) * fr) * sk
            end
            spec64[b] = cl(mag * sv, 4.0)
        end

        local custom_sum, custom_cnt = 0.0, 0
        if ns_raw > 0 then
            local b0 = math_max(1, math_min(ns_raw, math_floor((fmin_hz / nyq) * ns_raw) + 1))
            local b1 = math_max(b0, math_min(ns_raw, math_floor((fmax_hz / nyq) * ns_raw) + 1))
            for i = b0, b1 do
                custom_sum = custom_sum + math_max(0.0, (cur_spec[i] or 0.0) * 0.0025)
                custom_cnt = custom_cnt + 1
            end
            custom_sum = (custom_cnt > 0) and ((custom_sum / custom_cnt) * 1.8) or 0.0
        else
            local k0 = math_max(1, math_min(84, math_floor(math_log(math_max(fmin_hz, cqt_f0) / cqt_f0) * inv_log2 * 12.0) + 1))
            local k1 = math_max(k0, math_min(84, math_floor(math_log(math_max(fmax_hz, cqt_f0) / cqt_f0) * inv_log2 * 12.0) + 1))
            for i = k0, k1 do
                custom_sum = custom_sum + math_max(0.0, bins84[i] or 0.0)
                custom_cnt = custom_cnt + 1
            end
            custom_sum = (custom_cnt > 0) and ((custom_sum / custom_cnt) * sk) or 0.0
        end

        local cur_snap = {
            rms         = cl(m_rms * sv, 4.0),
            peak        = cl(m_peak * sv, 4.0),
            bass        = cl(m_bass * sv, 4.0),
            mid         = cl(m_mid * sv, 4.0),
            treble      = cl(m_treble * sv, 4.0),
            beat        = cl(next_onset * sv, 4.0),
            bpm_pulse   = cl(bpm_pulse, 1.0),
            energy      = cl(m_rms * sv, 3.0),
            custom_band = cl(custom_sum * sv, 4.0),
            spectrum64  = spec64,
            fmin        = fmin_hz,
            fmax        = fmax_hz,
            foff        = foff,
            frame       = frame
        }
        if not is_ref then
            st.hist_ring[frame] = cur_snap
            if frame >= 96 then st.hist_ring[frame - 96] = nil end
            st.last_sig = param_sig
        end

        if foff == 0 then
            out_bus_data = cur_snap
        else
            local target_f = math_max(0, frame + foff)
            local hist_hit = st.hist_ring[target_f]
            if type(hist_hit) == "table" then
                out_bus_data = hist_hit
            elseif foff < 0 then
                local best_f, best_s = -1, cur_snap
                for hf, hs in pairs(st.hist_ring) do
                    if hf <= target_f and hf > best_f then best_f, best_s = hf, hs end
                end
                out_bus_data = best_s
            else
                local look_bpm = bpm_pulse
                if P.beat_bpm_sync ~= 0 then
                    local scene_t = ((type(obj.frame_s) == "number") and ((obj.frame_s + target_f) * dt)) or (safe_clamp(obj.time, 0.0, 1e6, frame * dt) + foff * dt)
                    look_bpm = eval_bpm_pulse(obj, G, P.bpm_source, P.bpm_layer, scene_t, 4.0, 1.0, nil)
                end
                out_bus_data = {
                    rms = cur_snap.rms, peak = cur_snap.peak, bass = cur_snap.bass,
                    mid = cur_snap.mid, treble = cur_snap.treble,
                    beat = cl(math_max(cur_snap.beat, look_bpm * 0.65 * sv), 4.0),
                    bpm_pulse = cl(look_bpm, 1.0), energy = cur_snap.energy,
                    custom_band = cur_snap.custom_band, spectrum64 = cur_snap.spectrum64,
                    fmin = fmin_hz, fmax = fmax_hz, foff = foff, frame = target_f,
                    pcm_frame = frame, pcm_approximate = true
                }
            end
        end
        if not is_ref then st.bus_data = out_bus_data end
        st.last_rid = rid
        st.last_ref = is_ref
    end

    _G._AUL2_BUS = _G._AUL2_BUS or {}
    _G._AUL2_BUS.audio = _G._AUL2_BUS.audio or {}
    _G._AUL2_BUS.audio[ch] = out_bus_data or { rms = 0, peak = 0, bass = 0, mid = 0, treble = 0, beat = 0, bpm_pulse = 0, energy = 0, custom_band = 0, spectrum64 = {}, fmin = fmin_hz, fmax = fmax_hz, foff = foff, frame = frame }
    -- Keep the publication time separate from the selected history frame.
    -- A delayed sample is still valid for the current scene frame.
    local published = _G._AUL2_BUS.audio[ch]
    local sample_time = (safe_clamp(obj.frame_s, 0, 1e8, 0) + (published.frame or frame)) * dt
    local music = G and G.media_audio and G.media_audio(obj, P.bpm_source, P.bpm_layer, sample_time, true)
    for _, k in ipairs({ "kick", "snare", "hat", "onset", "downbeat", "bar_phase", "bar_index", "beat_index", "beat_in_bar",
                         "pitch_hz", "midi", "note", "scale", "key_root", "key_minor", "key_confidence", "loudness_dbfs" }) do
        published[k] = music and music[k] or nil
    end
    if published.pcm_approximate and music and type(music.rms) == "number" then
        published.rms    = cl(music.rms * sv, 4.0)
        published.energy = cl(music.rms * sv, 3.0)
        if type(music.bass) == "number" then published.bass = cl(music.bass * sv, 4.0) end
        if type(music.mid) == "number" then published.mid = cl(music.mid * sv, 4.0) end
        if type(music.treble) == "number" then published.treble = cl(music.treble * sv, 4.0) end
        published.pcm_frame = published.frame
        published.pcm_approximate = false
    end
    published.scene_id = obj.scene_id
    published.rendering_id = rid
    published.reference_frame = is_ref
    published.beat_position, published.bpm, published.bpm_layer, published.source_bpm = nil, nil, nil, nil
    if P.beat_bpm_sync ~= 0 and G and G.media_tempo then
        published.beat_position, published.bpm, published.bpm_layer, published.source_bpm =
            G.media_tempo(obj, P.bpm_source, P.bpm_layer, sample_time)
    end
    published.published_frame = type(obj.frame_s) == "number" and (obj.frame_s + frame) or nil
end

-- ============================================================================
-- 7. Image Waveform (画像波形 & 音声パネル family_mode==1)
-- ============================================================================
function M.run_img_wave(obj, G, P)
    obj = G and G.bind and G.bind(obj) or obj
    local w = math_floor(safe_clamp(obj.w, 0, 16384, 0))
    local h = math_floor(safe_clamp(obj.h, 0, 16384, 0))
    if w <= 1 or h <= 1 then return end

    local mode  = math_floor(safe_clamp(P.iw_mode, 0, 2, 0))
    local dir   = math_floor(safe_clamp(P.iw_dir, 0, 3, 0))
    local wdiv  = math_floor(safe_clamp(P.iw_wdiv, 2, 64, 20))
    local hdiv  = math_floor(safe_clamp(P.iw_hdiv, 1, 48, 12))
    local gain  = safe_clamp(P.iw_gain, 0.1, 10.0, 2.2)
    local decay = safe_clamp(P.iw_decay, 0.05, 0.98, 0.72)
    local gx    = safe_clamp(P.iw_gapx, 0.0, 80.0, 14.0) * 0.01
    local gy    = safe_clamp(P.iw_gapy, 0.0, 80.0, 14.0) * 0.01
    local depth = safe_clamp(P.iw_depth, 10.0, 1200.0, 140.0)
    local pitch = safe_clamp(P.iw_pitch, -85.0, 85.0, 20.0) * DEG2RAD
    local yaw   = safe_clamp(P.iw_yaw, -360.0, 360.0, 24.0) * DEG2RAD
    local spin  = safe_clamp(P.iw_spin, -180.0, 180.0, 18.0) * DEG2RAD
    local frame = math_floor(safe_clamp(obj.frame, 0, 10000000, 0))
    local t     = safe_clamp(P.motion_time or obj.time, 0.0, 1e6, 0.0)

    local n_bins = (mode == 0 and dir >= 2) and hdiv or wdiv
    if n_bins < 2 then n_bins = 2 end

    local ok_s, n_spec, _, spec_buf = pcall(obj.getaudio, nil, "audiobuffer", "spectrum", math_max(64, n_bins * 4))
    local ns = ok_s and type(spec_buf) == "table" and type(n_spec) == "number" and n_spec > 0
        and math_min(#spec_buf, math_floor(n_spec), math_max(64, n_bins * 4)) or 0
    local has_spec = ns >= 4

    local is_ref = (type(obj.getinfo) == "function") and (obj.getinfo("reference_frame") == true) or false
    _G._AU2_IMG_WAVE = _G._AU2_IMG_WAVE or {}
    _G._AU2_IMG_WAVE_SEQ = (_G._AU2_IMG_WAVE_SEQ or 0) + 1
    local key = tostring(obj.scene_id or 0) .. ":" .. tostring(obj.layer or 0) .. ":" .. tostring(obj.index or 0) .. ":" .. tostring(obj.effect_id or 1)
    local st = _G._AU2_IMG_WAVE[key]
    if not st or st.n ~= n_bins then
        if not st then evict_lru(_G._AU2_IMG_WAVE, key, 32, nil) end
        st = { last_frame = -1, last_sig = nil, was_seek = true, n = n_bins, levels = {}, prev_levels = {}, seq = _G._AU2_IMG_WAVE_SEQ }
        for i = 1, n_bins do st.levels[i] = 0.0; st.prev_levels[i] = 0.0 end
        _G._AU2_IMG_WAVE[key] = st
    else
        st.seq = _G._AU2_IMG_WAVE_SEQ
    end
    local first, duration = obj.frame_s or 0, obj.totalframe or 0
    local new_range = first ~= st.first or duration ~= st.duration
    if not is_ref then st.first, st.duration = first, duration end
    local frame_changed = new_range or frame ~= st.last_frame
    local param_sig = string.format("%.4f:%.4f:%d", gain, decay, (P.iw_mirror ~= 0) and 1 or 0)
    local param_changed = (param_sig ~= st.last_sig)
    local is_seek = frame_changed and (not is_ref) and (new_range or frame ~= st.last_frame + 1 or frame == 0)

    local levels_use = st.levels
    if frame_changed or param_changed then
        local eff_seek
        if frame_changed then
            eff_seek = is_seek
            if not is_ref then
                if is_seek then
                    for i = 1, n_bins do st.prev_levels[i] = 0.0 end
                    st.was_seek = true
                else
                    for i = 1, n_bins do st.prev_levels[i] = st.levels[i] or 0.0 end
                    st.was_seek = false
                end
                st.last_frame = frame
            end
        else
            eff_seek = (st.was_seek == true)
        end
        if not has_spec then ns = 0 end
        if is_ref then levels_use = {} end
        local inv_log6 = 1.0 / math_log(6.0)
        for i = 1, n_bins do
            local u = (i - 1) / math_max(n_bins - 1, 1)
            local u_m = (P.iw_mirror ~= 0) and (1.0 - math_abs(u * 2.0 - 1.0)) or u
            local raw = 0.0
            if has_spec and ns > 0 then
                local fpos = (u_m * u_m * 0.72 + u_m * 0.28) * (ns - 1) + 1.0
                local i0 = math_max(1, math_min(ns, math_floor(fpos)))
                local i1 = math_min(ns, i0 + 1)
                local fr = fpos - i0
                raw = ((spec_buf[i0] or 0.0) * (1.0 - fr) + (spec_buf[i1] or 0.0) * fr) * 0.0028
            else
                raw = 0.35 + 0.32 * math_sin(t * 3.8 + u_m * 7.2) + 0.18 * math_cos(t * 6.1 - u_m * 11.5)
            end
            local lv = math_log(1.0 + math_max(0.0, raw) * gain * 5.0) * inv_log6
            if lv < 0.0 then lv = 0.0 elseif lv > 1.0 then lv = 1.0 end
            if eff_seek or is_ref then
                levels_use[i] = lv
            else
                local cur = st.prev_levels[i] or 0.0
                levels_use[i] = (lv > cur) and (cur * 0.3 + lv * 0.7) or (cur * decay + lv * (1.0 - decay))
            end
        end
        if not is_ref then st.last_sig = param_sig end
    end

    local hw, hh = w * 0.5, h * 0.5
    local out_w, out_h = w, h
    if mode >= 1 then
        local pad = math_floor(math_min(math_max(w, h) * 0.55, 640))
        out_w = math_min(4096, w + pad)
        out_h = math_min(4096, h + pad)
    end
    obj.setoption("drawtarget", "tempbuffer", out_w, out_h)
    obj.clearbuffer("tempbuffer", out_w, out_h)

    if mode == 0 then
        local lit_q, dim_q, ln, dn = {}, {}, 0, 0
        local cw, ch = w / wdiv, h / hdiv
        local pw, ph = cw * (1.0 - gx) * 0.5, ch * (1.0 - gy) * 0.5
        if pw < 0.5 then pw = 0.5 end
        if ph < 0.5 then ph = 0.5 end
        for ix = 0, wdiv - 1 do
            local cx = -hw + (ix + 0.5) * cw
            local u0, u1 = (ix + gx * 0.5) * cw, (ix + 1.0 - gx * 0.5) * cw
            for iy = 0, hdiv - 1 do
                local cy = -hh + (iy + 0.5) * ch
                local v0, v1 = (iy + gy * 0.5) * ch, (iy + 1.0 - gy * 0.5) * ch
                local lit
                if dir == 0 then
                    local lv = levels_use[ix + 1] or 0.0
                    lit = ((hdiv - 1 - iy) + 0.5) / hdiv <= lv
                elseif dir == 1 then
                    local lv = levels_use[ix + 1] or 0.0
                    lit = (iy + 0.5) / hdiv <= lv
                elseif dir == 2 then
                    local lv = levels_use[iy + 1] or 0.0
                    lit = ((wdiv - 1 - ix) + 0.5) / wdiv <= lv
                else
                    local lv = levels_use[iy + 1] or 0.0
                    lit = (ix + 0.5) / wdiv <= lv
                end
                local q = { cx - pw, cy - ph, 0, cx + pw, cy - ph, 0, cx + pw, cy + ph, 0, cx - pw, cy + ph, 0, u0, v0, u1, v0, u1, v1, u0, v1 }
                if lit then
                    ln = ln + 1; lit_q[ln] = q
                elseif P.iw_dim ~= 0 then
                    dn = dn + 1; dim_q[dn] = q
                end
            end
        end
        if dn > 0 then obj.drawpoly(dim_q, 0.16) end
        if ln > 0 then obj.drawpoly(lit_q, 1.0) end
    else
        local ay = yaw + t * spin
        local cp, sp = math_cos(pitch), math_sin(pitch)
        local cy_a, sy_a = math_cos(ay), math_sin(ay)
        local focal = math_max(out_w, out_h) * 1.35
        local cam_z = focal * 1.15
        local function proj3(x, y, z)
            local x1 = x * cy_a - z * sy_a
            local z1 = x * sy_a + z * cy_a
            local y2 = y * cp - z1 * sp
            local z2 = y * sp + z1 * cp
            local d = math_max(cam_z + z2, 90.0)
            local sc = focal / d
            return x1 * sc, y2 * sc, z2
        end

        local faces, fn = {}, 0
        local function push_face(ax, ay0, az, bx, by0, bz, cx, cy0, cz, dx, dy0, dz, u0, v0, u1, v1, u2, v2, u3, v3, alpha)
            local px0, py0, pz0 = proj3(ax, ay0, az)
            local px1, py1, pz1 = proj3(bx, by0, bz)
            local px2, py2, pz2 = proj3(cx, cy0, cz)
            local px3, py3, pz3 = proj3(dx, dy0, dz)
            fn = fn + 1
            faces[fn] = {
                z = 0.25 * (pz0 + pz1 + pz2 + pz3),
                a = alpha,
                q = { px0, py0, 0, px1, py1, 0, px2, py2, 0, px3, py3, 0, u0, v0, u1, v1, u2, v2, u3, v3 }
            }
        end

        if mode == 1 then
            local cw = w / wdiv
            local pw = cw * (1.0 - gx) * 0.5
            if pw < 0.5 then pw = 0.5 end
            local hz = depth * 0.5
            for ix = 0, wdiv - 1 do
                local lv = math_max(0.03, levels_use[ix + 1] or 0.0)
                local cx = -hw + (ix + 0.5) * cw
                local x0, x1 = cx - pw, cx + pw
                local y1 = hh
                local y0 = hh - h * lv
                local u0, u1 = (ix + gx * 0.5) * cw, (ix + 1.0 - gx * 0.5) * cw
                local v0, v1 = h * (1.0 - lv), h
                push_face(x0, y0, -hz, x1, y0, -hz, x1, y1, -hz, x0, y1, -hz, u0, v0, u1, v0, u1, v1, u0, v1, 1.0)
                push_face(x1, y0,  hz, x0, y0,  hz, x0, y1,  hz, x1, y1,  hz, u1, v0, u0, v0, u0, v1, u1, v1, 0.72)
                push_face(x0, y0,  hz, x0, y0, -hz, x0, y1, -hz, x0, y1,  hz, u0, v0, u0, v0, u0, v1, u0, v1, 0.80)
                push_face(x1, y0, -hz, x1, y0,  hz, x1, y1,  hz, x1, y1, -hz, u1, v0, u1, v0, u1, v1, u1, v1, 0.80)
                push_face(x0, y0,  hz, x1, y0,  hz, x1, y0, -hz, x0, y0, -hz, u0, v0, u1, v0, u1, v0, u0, v0, 0.92)
            end
        else
            local rad = math_max(24.0, (w / TWO_PI) * (depth / 140.0))
            local da = TWO_PI / wdiv
            local ch = h / hdiv
            local gap_a = da * gx * 0.5
            local gap_y = ch * gy * 0.5
            for ix = 0, wdiv - 1 do
                local lv = levels_use[ix + 1] or 0.0
                local a0 = ix * da + gap_a
                local a1 = (ix + 1) * da - gap_a
                local ca0, sa0 = math_cos(a0), math_sin(a0)
                local ca1, sa1 = math_cos(a1), math_sin(a1)
                local u0, u1 = (ix + gx * 0.5) * (w / wdiv), (ix + 1.0 - gx * 0.5) * (w / wdiv)
                for iy = 0, hdiv - 1 do
                    local lit = ((hdiv - 1 - iy) + 0.5) / hdiv <= lv
                    if lit or P.iw_dim ~= 0 then
                        local y0 = -hh + iy * ch + gap_y
                        local y1 = -hh + (iy + 1) * ch - gap_y
                        local v0 = iy * ch + gap_y
                        local v1 = (iy + 1) * ch - gap_y
                        local rr = rad * (lit and (1.0 + lv * 0.14) or 1.0)
                        push_face(ca0 * rr, y0, sa0 * rr, ca1 * rr, y0, sa1 * rr, ca1 * rr, y1, sa1 * rr, ca0 * rr, y1, sa0 * rr,
                                  u0, v0, u1, v0, u1, v1, u0, v1, lit and 1.0 or 0.16)
                    end
                end
            end
        end

        table_sort(faces, function(a, b) return a.z > b.z end)
        local batch_q, bn, cur_a = {}, 0, nil
        for i = 1, fn do
            local f = faces[i]
            if cur_a ~= nil and math_abs(f.a - cur_a) > 0.01 and bn > 0 then
                obj.drawpoly(batch_q, cur_a)
                batch_q, bn = {}, 0
            end
            cur_a = f.a
            bn = bn + 1; batch_q[bn] = f.q
        end
        if bn > 0 then obj.drawpoly(batch_q, cur_a or 1.0) end
    end

    obj.setoption("blend", "none")
    obj.copybuffer("object", "tempbuffer")
    obj.setoption("drawtarget", "framebuffer")
end

return M

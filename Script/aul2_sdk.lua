-- Aul2Box Public Third-Party Lua SDK Facade
-- Preserves exported namespaces, function names, argument positions, and return
-- contracts while hiding internal runtime details.
--
-- Zero Lock-In Guarantee:
--   Scripts can `local aul2 = require("aul2_sdk")` (or pcall it) and call
--   `aul2.fx.*`, `aul2.batch.*`, `aul2.scene.*`, `aul2.audio.*`, `aul2.math.*`,
--   and `aul2.mem.*`. When Aul2Box binaries are absent, every entry degrades
--   gracefully to vanilla AviUtl2 `obj.*` or deterministic pure-Lua math.

local raw_type = type
local pcall = pcall
local tostring = tostring
local tonumber = tonumber
local setmetatable = setmetatable
local math_abs = math.abs
local math_cos = math.cos
local math_floor = math.floor
local math_max = math.max
local math_min = math.min
local math_sin = math.sin
local math_sqrt = math.sqrt
local str_format = string.format

local ok_tnew, tnew = pcall(require, "table.new")
if not ok_tnew then tnew = nil end
local ok_tclear, tclear = pcall(require, "table.clear")
if not ok_tclear then tclear = nil end

local _runtime_checked = false
local _runtime = nil

local function get_runtime()
    if not _runtime_checked then
        _runtime_checked = true
        local ok, mod = pcall(require, "aul2box")
        if ok and raw_type(mod) == "table" then
            _runtime = mod
        end
    end
    return _runtime
end

local function is_finite(x)
    return raw_type(x) == "number" and x == x and x > -1e308 and x < 1e308
end

local function clamp_safe(x, lo, hi)
    if not is_finite(x) then return lo end
    if not (x >= lo) then return lo end
    if not (x <= hi) then return hi end
    return x
end

local function lerp_safe(a, b, t)
    if not is_finite(a) then a = 0.0 end
    if not is_finite(b) then b = 0.0 end
    if not is_finite(t) then t = 0.0 end
    return a + (b - a) * t
end

local function smoothstep_safe(e0, e1, x)
    if not is_finite(e0) or not is_finite(e1) or not is_finite(x) then return 0.0 end
    local d = e1 - e0
    if math_abs(d) < 1e-12 then return (x >= e1) and 1.0 or 0.0 end
    local t = clamp_safe((x - e0) / d, 0.0, 1.0)
    return t * t * (3.0 - 2.0 * t)
end

local function host_obj(o)
    if o ~= nil then return o end
    return _G.obj
end

local function try_module(o, name)
    if not o or raw_type(o.module) ~= "function" then return nil end
    local ok, mod = pcall(o.module, name)
    if ok and (raw_type(mod) == "table" or raw_type(mod) == "userdata") then
        return mod
    end
    return nil
end

local function norm3(x, y, z)
    local n = math_sqrt(x * x + y * y + z * z)
    if n > 1e-10 then
        local inv = 1.0 / n
        return x * inv, y * inv, z * inv, n
    end
    return nil
end

local function fallback_rand01(seed, id, frame)
    local s = math_floor(clamp_safe(seed or 0, -1e9, 1e9))
    local i = math_floor(clamp_safe(id or 0, -1e9, 1e9))
    local f = math_floor(clamp_safe(frame or 0, -1e9, 1e9))
    local h = math_sin(s * 12.9898 + i * 78.233 + f * 37.719) * 43758.5453123
    return h - math_floor(h)
end

local function fallback_bezier_lut(x1, y1, x2, y2, n)
    x1 = clamp_safe(x1, 0.0, 1.0)
    x2 = clamp_safe(x2, 0.0, 1.0)
    y1 = clamp_safe(y1, -3.0, 4.0)
    y2 = clamp_safe(y2, -3.0, 4.0)
    n = math_floor(clamp_safe(n or 64, 1, 4096))
    local cx = 3.0 * x1
    local bx = 3.0 * (x2 - x1) - cx
    local ax = 1.0 - cx - bx
    local cy = 3.0 * y1
    local by = 3.0 * (y2 - y1) - cy
    local ay = 1.0 - cy - by
    local out = tnew and tnew(n, 0) or {}
    for idx = 1, n - 1 do
        local t = idx / n
        local lo, hi, u = 0.0, 1.0, t
        for j = 1, 56 do
            local err = ((ax * u + bx) * u + cx) * u - t
            if math_abs(err) < 1e-14 or (j > 8 and hi - lo < 1e-14) then break end
            if err < 0.0 then lo = u else hi = u end
            if j <= 8 then
                local du = (3.0 * ax * u + 2.0 * bx) * u + cx
                if math_abs(du) > 1e-8 then
                    local un = u - err / du
                    u = (un > lo and un < hi) and un or (0.5 * (lo + hi))
                else
                    u = 0.5 * (lo + hi)
                end
            else
                u = 0.5 * (lo + hi)
            end
        end
        out[idx] = ((ay * u + by) * u + cy) * u
    end
    out[n] = 1.0
    return out
end

local sdk = {
    api_version = 1,
    version = "1.0.0",
}

function sdk.runtime()
    return get_runtime()
end

function sdk.available()
    return get_runtime() ~= nil
end

function sdk.has(capability, o)
    local B = get_runtime()
    if capability == "math" or capability == "mem" or capability == "batch" or capability == "scene" then
        return true
    end
    if capability == "fx" or capability == "audio" then
        return B ~= nil
    end
    if capability == "core" then
        return B ~= nil and raw_type(B.core) == "function" and B.core() ~= nil
    end
    if capability == "perfopt" then
        return B ~= nil and raw_type(B.opt) == "table" and raw_type(B.opt.native) == "function" and B.opt.native() ~= nil
    end
    if capability == "gfxcore" then
        return B ~= nil and raw_type(B.gpu_native) == "function" and B.gpu_native() ~= nil
    end
    if capability == "mesh3d" then
        return try_module(host_obj(o), "Mesh3D") ~= nil
    end
    return false
end

-- ============================================================================
-- 1. sdk.fx — High-Value GPU Filters with Seamless Vanilla Fallback
-- ============================================================================
local fx = {}

local function try_perfopt(o, op, params)
    local B = get_runtime()
    if not B or raw_type(B.opt) ~= "table" or raw_type(B.opt.gpu_fast) ~= "function" then
        return false, nil
    end
    local prev_obj = _G.obj
    local swapped = (o ~= nil and o ~= prev_obj)
    if swapped then _G.obj = o end
    local ok, ran, tag, extra = pcall(B.opt.gpu_fast, op, params)
    if swapped then _G.obj = prev_obj end
    if ok and ran and tag == "perfopt_native" then
        return true, extra
    end
    return false, nil
end

function fx.blur(o, radius, opts)
    o = host_obj(o)
    opts = raw_type(opts) == "table" and opts or {}
    local r = clamp_safe(radius or opts.radius or 0, 0, 2000)
    if r <= 0 then return false end
    if opts.force == true or r >= 16 then
        local used = try_perfopt(o, "blur", {
            radius = r,
            radius_x = opts.radius_x,
            radius_y = opts.radius_y,
            aspect = opts.aspect,
            fix_size = opts.fix_size,
        })
        if used then return true end
    end
    if o and raw_type(o.effect) == "function" then
        local aspect_pct = clamp_safe((opts.aspect or 0) * 100.0, -100, 100)
        local fixed = (opts.fix_size == true or opts.fix_size == 1) and 1 or 0
        o.effect("ぼかし", "範囲", r, "縦横比", aspect_pct, "サイズ固定", fixed)
    end
    return false
end

function fx.glow(o, opts)
    o = host_obj(o)
    opts = raw_type(opts) == "table" and opts or {}
    local used = try_perfopt(o, "glow", opts)
    if used then return true end
    if o and raw_type(o.effect) == "function" then
        local strength = clamp_safe((opts.intensity or 1.0) * 50.0, 0, 500)
        local diffuse = clamp_safe((opts.radius or 16.0) * 4.0, 0, 2000)
        local thresh = clamp_safe((opts.threshold or 0.75) * 100.0, 0, 100)
        o.effect("発光", "強さ", strength, "拡散", diffuse, "しきい値", thresh)
    end
    return false
end

function fx.outline(o, opts)
    o = host_obj(o)
    opts = raw_type(opts) == "table" and opts or {}
    local used = try_perfopt(o, "outline", opts)
    if used then return true end
    if o and raw_type(o.effect) == "function" then
        local w = clamp_safe(opts.width or opts.radius or 4, 0, 500)
        local col = math_floor(clamp_safe(opts.color or 0xffffff, 0, 0xffffff))
        o.effect("縁取り", "サイズ", w, "ぼかし", 0, "縁色の設定", col)
    end
    return false
end

function fx.chromakey(o, opts)
    o = host_obj(o)
    opts = raw_type(opts) == "table" and opts or {}
    local used = try_perfopt(o, "chromakey", opts)
    if used then return true end
    if o and raw_type(o.effect) == "function" then
        local col = math_floor(clamp_safe(opts.key_color or 0x00ff00, 0, 0xffffff))
        local tol = clamp_safe((opts.tolerance or 0.18) * 255.0, 0, 255)
        o.effect("クロマキー", "色相範囲", tol, "彩度範囲", tol, "色の設定", col)
    end
    return false
end

function fx.noise(o, opts)
    o = host_obj(o)
    opts = raw_type(opts) == "table" and opts or {}
    local used = try_perfopt(o, "noise", opts)
    if used then return true end
    if o and raw_type(o.effect) == "function" then
        local strength = clamp_safe((opts.strength or 0.15) * 100.0, 0, 100)
        o.effect("ノイズ", "強さ", strength)
    end
    return false
end

function fx.resize(o, opts)
    o = host_obj(o)
    opts = raw_type(opts) == "table" and opts or {}
    local used = try_perfopt(o, "resize", opts)
    return used
end

function fx.stats(o, alpha_threshold)
    o = host_obj(o)
    local used, res = try_perfopt(o, "stats", { alpha_threshold = alpha_threshold or 0.01 })
    if used then return res end
    return nil
end

sdk.fx = fx

-- ============================================================================
-- 2. sdk.batch — Zero-GC Quad Batching with Automatic GPU / Host Dispatch
-- ============================================================================
local batch = {}
local QuadBatch = {}
QuadBatch.__index = QuadBatch

function batch.quads(o, capacity)
    local cap = math_floor(clamp_safe(capacity or 64, 4, 65536))
    return setmetatable({
        _obj = o,
        _verts = tnew and tnew(cap * 4, 0) or {},
        _n = 0,
    }, QuadBatch)
end

function QuadBatch:clear()
    if tclear then
        tclear(self._verts)
    else
        local v = self._verts
        for i = self._n * 4, 1, -1 do v[i] = nil end
    end
    self._n = 0
    return self
end

function QuadBatch:count()
    return self._n
end

function QuadBatch:add(x0, y0, z0, x1, y1, z1, x2, y2, z2, x3, y3, z3, u0, v0, u1, v1, u2, v2, u3, v3)
    local o = host_obj(self._obj)
    local w = (o and is_finite(o.w)) and o.w or 1
    local h = (o and is_finite(o.h)) and o.h or 1
    u0, v0 = u0 or 0, v0 or 0
    u1, v1 = u1 or w, v1 or 0
    u2, v2 = u2 or w, v2 or h
    u3, v3 = u3 or 0, v3 or h
    local base = self._n * 4
    local dst = self._verts
    dst[base + 1] = { x0, y0, z0, u0, v0 }
    dst[base + 2] = { x1, y1, z1, u1, v1 }
    dst[base + 3] = { x2, y2, z2, u2, v2 }
    dst[base + 4] = { x3, y3, z3, u3, v3 }
    self._n = self._n + 1
    return self
end

function QuadBatch:add_rect(cx, cy, cz, rw, rh, rot_deg, u0, v0, u1, v1)
    local hw, hh = (rw or 0) * 0.5, (rh or 0) * 0.5
    local rad = (rot_deg or 0) * 0.017453292519943295
    local c, s = math_cos(rad), math_sin(rad)
    local rx, ry = hw * c, hw * s
    local ux, uy = -hh * s, hh * c
    local z = cz or 0
    return self:add(
        cx - rx - ux, cy - ry - uy, z,
        cx + rx - ux, cy + ry - uy, z,
        cx + rx + ux, cy + ry + uy, z,
        cx - rx + ux, cy - ry + uy, z,
        u0, v0, u1, v0, u1, v1, u0, v1
    )
end

function QuadBatch:flush(alpha)
    local count = self._n
    if count <= 0 then return false end
    local o = host_obj(self._obj)
    if not o then return false end
    local a = clamp_safe(alpha == nil and 1.0 or alpha, 0.0, 1.0)
    local B = get_runtime()
    local used_native = false
    if B and raw_type(B.render) == "table" and raw_type(B.render.drawpoly) == "function" then
        local ok, res = pcall(B.render.drawpoly, o, self._verts, 4, a)
        if ok and res ~= false then
            used_native = true
        end
    end
    if not used_native and raw_type(o.drawpoly) == "function" then
        o.drawpoly(self._verts, 4, a)
    end
    self:clear()
    return used_native
end

sdk.batch = batch

-- ============================================================================
-- 3. sdk.scene — Unified 3D Camera (incl. Edit-View Sync), Lights & Projection
-- ============================================================================
local scene = {}

function scene.camera(o)
    o = host_obj(o)
    if not o or raw_type(o.getoption) ~= "function" then return nil end
    local ok_m, mode = pcall(o.getoption, "camera_mode")
    mode = (ok_m and raw_type(mode) == "number") and mode or 0
    if mode == 2 then
        local mesh = try_module(o, "Mesh3D")
        if mesh and raw_type(mesh.get_depth_camera) == "function" then
            local info = o.getinfo
            local origin = o.originframe or ((o.frame_s or 0) + (o.frame or 0))
            local rid = (raw_type(info) == "function" and info("rendering_id")) or 0
            local ref = (raw_type(info) == "function" and info("reference_frame") == true) and 1 or 0
            local ok_c, ec = pcall(mesh.get_depth_camera, o.scene_id or 0, origin, rid, ref)
            if ok_c and raw_type(ec) == "table" and ec.editing == 1 and is_finite(ec.d) and ec.d > 0 then
                ec.mode = 2
                return ec
            end
        end
    end
    local ok_p, cam = pcall(o.getoption, "camera_param")
    if not ok_p or raw_type(cam) ~= "table" then return nil end
    return {
        x = cam.x or 0, y = cam.y or 0, z = cam.z or -1024,
        tx = cam.tx or 0, ty = cam.ty or 0, tz = cam.tz or 0,
        ux = cam.ux or 0, uy = cam.uy or -1, uz = cam.uz or 0,
        rz = cam.rz or 0, d = cam.d or 1024,
        editing = 0, mode = mode,
    }
end

function scene.light(o, slot)
    o = host_obj(o)
    local idx = math_floor(clamp_safe(slot or 1, 1, 8))
    local g = _G.global
    local raw = raw_type(g) == "table" and g["Aul2Box_flare_" .. tostring(idx)] or nil
    if raw_type(raw) ~= "string" or #raw > 640 then return nil end
    if o then
        local info = o.getinfo
        local origin = o.originframe or ((o.frame_s or 0) + (o.frame or 0))
        local rid = (raw_type(info) == "function" and info("rendering_id")) or 0
        local ref = (raw_type(info) == "function" and info("reference_frame") == true) and 1 or 0
        local prefix = str_format("%d:%d:%d:%d|", o.scene_id or 0, origin, rid, ref)
        if raw:sub(1, #prefix) ~= prefix then return nil end
        raw = raw:sub(#prefix + 1)
    else
        local sep = raw:find("|", 1, true)
        if not sep then return nil end
        raw = raw:sub(sep + 1)
    end
    local a = {}
    for s in raw:gmatch("[^,]+") do
        local v = tonumber(s)
        if not is_finite(v) or math_abs(v) >= 1e8 then return nil end
        a[#a + 1] = v
    end
    if #a ~= 15 then return nil end
    return {
        kind = a[1], x = a[2], y = a[3], z = a[4],
        dx = a[5], dy = a[6], dz = a[7],
        r = a[8], g = a[9], b = a[10],
        power = a[11], outer = a[12] * 0.5,
        inner = a[12] * 0.5 * (1.0 - a[13]),
        rays = a[14], rainbow = (a[15] == 1),
    }
end

function scene.project(o, wx, wy, wz, cam)
    cam = cam or scene.camera(o)
    if not cam or not is_finite(cam.d) or cam.d <= 0 then return nil end
    local fx, fy, fz = norm3(cam.tx - cam.x, cam.ty - cam.y, cam.tz - cam.z)
    if not fx then return nil end
    local vx, vy, vz, dist = norm3(wx - cam.x, wy - cam.y, wz - cam.z)
    if not vx then return nil end
    local cos_a = vx * fx + vy * fy + vz * fz
    if cos_a <= 1e-5 then return nil end
    local ux, uy, uz = cam.ux or 0, cam.uy or -1, cam.uz or 0
    local rx, ry, rz = norm3(fy * uz - fz * uy, fz * ux - fx * uz, fx * uy - fy * ux)
    if not rx then rx, ry, rz = 1, 0, 0 end
    local bx, by, bz = fy * rz - fz * ry, fz * rx - fx * rz, fx * ry - fy * rx
    local dx = (vx * rx + vy * ry + vz * rz) * cam.d / cos_a
    local dy = (vx * bx + vy * by + vz * bz) * cam.d / cos_a
    local ang = (cam.rz or 0) * 0.017453292519943295
    local co, si = math_cos(ang), math_sin(ang)
    return dx * co - dy * si, dx * si + dy * co, (dist * cos_a) / 256.0
end

sdk.scene = scene

-- ============================================================================
-- 4. sdk.audio — Shared Audio Level / Beat / BPM Bus
-- ============================================================================
local audio = {}

function audio.level(o, band, source, layer)
    o = host_obj(o)
    local B = get_runtime()
    if B and raw_type(B.frame_audio_level) == "function" then
        local ok, val = pcall(B.frame_audio_level, o, band or 1, source or 0, layer)
        if ok and is_finite(val) then return val end
    end
    return 0.0
end

function audio.bpm(o, source, layer)
    o = host_obj(o)
    local B = get_runtime()
    if B and raw_type(B.media_tempo) == "function" then
        -- media_tempo returns the playhead in beats, then the effective BPM.
        local ok, _, bpm = pcall(B.media_tempo, o, source or 0, layer)
        if ok and is_finite(bpm) and bpm > 0 then return bpm end
    end
    return nil
end

sdk.audio = audio

-- ============================================================================
-- 5. sdk.math — Native AVX2-Backed Math & Easing with Deterministic Fallback
-- ============================================================================
local m = {
    clamp = clamp_safe,
    lerp = lerp_safe,
    smoothstep = smoothstep_safe,
}

function m.rand01(seed, id, frame)
    local B = get_runtime()
    if B and raw_type(B.rand01) == "function" then
        local ok, v = pcall(B.rand01, seed or 0, id or 0, frame or 0)
        if ok and is_finite(v) then return v end
    end
    return fallback_rand01(seed, id, frame)
end

function m.ease(id, t)
    local tt = clamp_safe(t or 0.0, 0.0, 1.0)
    local B = get_runtime()
    if B and raw_type(B.ease) == "function" then
        local ok, v = pcall(B.ease, id or 1, tt, 0.0, 1.0, 1.0)
        if ok and is_finite(v) then return v end
    end
    return tt * tt * (3.0 - 2.0 * tt)
end

function m.bezier_lut(x1, y1, x2, y2, n)
    local B = get_runtime()
    if B and raw_type(B.core) == "function" then
        local core = B.core()
        if core and raw_type(core.vm_bezier_lut) == "function" then
            local ok, res = pcall(core.vm_bezier_lut, x1, y1, x2, y2, n)
            if ok and raw_type(res) == "table" and #res == n then
                return res
            end
        end
    end
    return fallback_bezier_lut(x1, y1, x2, y2, n)
end

function m.fbm3(x, y, z, octaves, lacunarity, gain)
    local B = get_runtime()
    if B and raw_type(B.fbm3) == "function" then
        local ok, v = pcall(B.fbm3, x, y, z, octaves or 4, lacunarity or 2.0, gain or 0.5)
        if ok and is_finite(v) then return v end
    end
    local sum, amp, freq, norm_a = 0.0, 1.0, 1.0, 0.0
    local oct = math_floor(clamp_safe(octaves or 4, 1, 8))
    local lac = clamp_safe(lacunarity or 2.0, 1.0, 4.0)
    local g = clamp_safe(gain or 0.5, 0.01, 0.99)
    for i = 1, oct do
        sum = sum + amp * math_sin((x * freq) * 1.7 + (y * freq) * 2.3 + (z * freq) * 3.1 + i)
        norm_a = norm_a + amp
        freq = freq * lac
        amp = amp * g
    end
    return norm_a > 0 and (sum / norm_a) or 0.0
end

function m.quat(w, x, y, z)
    local B = get_runtime()
    if B and raw_type(B.quat) == "function" then
        local ok, q = pcall(B.quat, w or 1, x or 0, y or 0, z or 0)
        if ok and q then return q end
    end
    return { w = w or 1, x = x or 0, y = y or 0, z = z or 0 }
end

sdk.math = m

-- ============================================================================
-- 6. sdk.mem — Zero-Copy Same-Frame Buffer Sharing & Ping-Pong
-- ============================================================================
local mem = {}

local function slot_name(slot)
    local s = tostring(slot or "0"):gsub("[^%w_%-]", "_")
    return "cache:aul2_sdk_" .. s
end

function mem.slot(slot)
    return slot_name(slot)
end

function mem.publish(o, slot, src)
    o = host_obj(o)
    if not o or raw_type(o.copybuffer) ~= "function" then return false end
    local dst = slot_name(slot)
    local ok, res = pcall(o.copybuffer, dst, src or "object")
    return ok and res ~= false
end

function mem.read(o, slot, dst)
    o = host_obj(o)
    if not o or raw_type(o.copybuffer) ~= "function" then return false end
    local src = slot_name(slot)
    local ok, res = pcall(o.copybuffer, dst or "object", src)
    return ok and res ~= false
end

function mem.pingpong(buf_a, buf_b)
    local B = get_runtime()
    if B and raw_type(B.opt) == "table" and raw_type(B.opt.PingPong) == "function" then
        return B.opt.PingPong(buf_a, buf_b)
    end
    local a, b = buf_a or "cache:aul2_sdk_pp0", buf_b or "cache:aul2_sdk_pp1"
    local pp = { current = "object", _init_a = false, _init_b = false, _tpl = "object" }
    function pp:begin(src)
        self.current = src or "object"
        self._tpl = self.current
        self._init_a = (self.current == a)
        self._init_b = (self.current == b)
        return self
    end
    function pp:pixelshader(name, constants, blend, sampler)
        local o = host_obj(nil)
        local dst = (self.current ~= a) and a or b
        if dst == a and not self._init_a then o.copybuffer(a, self._tpl); self._init_a = true
        elseif dst == b and not self._init_b then o.copybuffer(b, self._tpl); self._init_b = true end
        o.pixelshader(name, dst, self.current, constants or {}, blend or "copy", sampler or "clamp")
        self.current = dst
        return dst
    end
    function pp:finish(target)
        local o = host_obj(nil)
        local dst = target or "object"
        if self.current ~= dst then o.copybuffer(dst, self.current); self.current = dst end
        return dst
    end
    return pp
end

sdk.mem = mem

-- ============================================================================
-- 6. sdk.engine — Unified Shared Engine Facades (PathBus / Field93 / Cloner /
--    MaskBus / VectorShape / WarpCore / FieldFluidBus / TrackBus / TimeDelay /
--    ModulatorBus / Scene3DBus)
-- ============================================================================
local engine_specs = {
    path        = { "aul2_path_cloner", "PathBus" },
    field93     = { "aul2_path_cloner", "Field93" },
    cloner      = { "aul2_path_cloner", "Cloner" },
    mask        = { "aul2_mask_vector", "MaskBus" },
    vector      = { "aul2_mask_vector", "VectorShape" },
    warp_core   = { "aul2_warp_field",  "WarpCore" },
    fluid_field = { "aul2_warp_field",  "FieldFluidBus" },
    track       = { "aul2_warp_field",  "TrackBus" },
    time_delay  = { "aul2_time_delay",  "TimeDelayCore" },
    mod         = { "aul2_time_delay",  "ModulatorBus" },
    scene3d     = { "aul2_time_delay",  "Scene3DBus" },
}
local function resolve_engine(name)
    local B = get_runtime()
    if B and raw_type(B.engine) == "table" then
        local e = B.engine[name]
        if raw_type(e) == "table" then return e end
    end
    local spec = engine_specs[name]
    if not spec then return nil end
    local ok, mod = pcall(require, spec[1])
    if ok and raw_type(mod) == "table" and raw_type(mod[spec[2]]) == "table" then
        return mod[spec[2]]
    end
    return nil
end
sdk.engine = setmetatable({}, {
    __index = function(_, k) return resolve_engine(k) end
})

return sdk

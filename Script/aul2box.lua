-- aul2box.lua (AviUtl2 / LuaJIT 2.1 x64 + Lua 5.1 fallback, UTF-8 without BOM)

local B = {}
B._VERSION = "1.0.0-au2"
B._NAME    = "aul2box"
B._TARGET  = "AviUtl2"

local raw_type       = _G.type
local math_abs       = math.abs
local math_acos      = math.acos
local math_asin      = math.asin
local math_atan2     = math.atan2
local math_ceil      = math.ceil
local math_cos       = math.cos
local math_cosh      = math.cosh
local math_exp       = math.exp
local math_floor     = math.floor
local math_huge      = math.huge
local math_log       = math.log
local math_max       = math.max
local math_min       = math.min
local math_pi        = math.pi
local math_sin       = math.sin
local math_sqrt      = math.sqrt
local math_tan       = math.tan
local str_byte       = string.byte
local str_format     = string.format
local tbl_concat     = table.concat
local tbl_sort       = table.sort
local select         = select
local pairs          = pairs
local ipairs         = ipairs
local pcall          = pcall
local tonumber       = tonumber
local tostring       = tostring
local setmt          = setmetatable
local collectgarbage = collectgarbage
local _unpack        = unpack or table.unpack

local PI           = math_pi
local TWO_PI       = 2.0 * math_pi
local HALF_PI      = 0.5 * math_pi
local INV_PI       = 1.0 / math_pi
local DEG2RAD      = math_pi / 180.0
local RAD2DEG      = 180.0 / math_pi
local INV_255      = 1.0 / 255.0
local INV_3        = 1.0 / 3.0
local INV_24       = 1.0 / 2.4
local LN2          = math_log(2.0)
local INV_LN2      = 1.0 / LN2
local PHI          = (1.0 + math_sqrt(5.0)) * 0.5
local GOLDEN_ANGLE = TWO_PI / (PHI * PHI)

B.raw_type = raw_type

local has_require = (raw_type(require) == "function")
local function safe_require(name)
    if not has_require then return nil end
    local ok, mod = pcall(require, name)
    if ok and mod ~= nil then return mod end
    return nil
end

local jit    = raw_type(_G.jit)=="table" and _G.jit or safe_require("jit")
local ffi    = safe_require("ffi")
local bit    = safe_require("bit")
local tnew   = safe_require("table.new")
local tclear = safe_require("table.clear")

if raw_type(tnew) ~= "function" then tnew = nil end
if raw_type(tclear) ~= "function" then tclear = nil end

local HAS_JIT = (raw_type(jit) == "table")
local HAS_FFI = (raw_type(ffi) == "table" and raw_type(ffi.new) == "function")
local HAS_BIT = (raw_type(bit) == "table" and raw_type(bit.band) == "function")

B._HAS_JIT           = HAS_JIT
B._HAS_FFI           = HAS_FFI
B._HAS_BIT           = HAS_BIT
B._HAS_TABLE_NEW     = (tnew ~= nil)
B._HAS_TABLE_CLEAR   = (tclear ~= nil)

-- ============================================================================
-- 1. NaN-Safe Scalar Math & Bitwise Primitives

local function min_safe(a, b, c, ...)
    if c == nil then
        if b == nil then return a end
        if b < a then return b end
        if a == a then return a end
        return b
    end
    local m = a
    if b < m or m ~= m then m = b end
    if c < m or m ~= m then m = c end
    local n = select("#", ...)
    for i = 1, n do
        local v = select(i, ...)
        if v < m or m ~= m then m = v end
    end
    return m
end

local function max_safe(a, b, c, ...)
    if c == nil then
        if b == nil then return a end
        if b > a then return b end
        if a == a then return a end
        return b
    end
    local m = a
    if b > m or m ~= m then m = b end
    if c > m or m ~= m then m = c end
    local n = select("#", ...)
    for i = 1, n do
        local v = select(i, ...)
        if v > m or m ~= m then m = v end
    end
    return m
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

local function is_finite(x)
    return raw_type(x) == "number" and (x == x) and (x ~= math_huge) and (x ~= -math_huge)
end

local function safe_num(x, default)
    if raw_type(x) == "number" and (x == x) and (x ~= math_huge) and (x ~= -math_huge) then
        return x
    end
    return default or 0.0
end

local function safe_clamp(v, lo, hi, def)
    if raw_type(v) == "boolean" then v = v and 1 or 0 end
    if raw_type(v) ~= "number" or not (v >= -1e300 and v <= 1e300) then return def end
    return clamp(v, lo, hi)
end

local function fast_div(a, b, default)
    if b == 0.0 or b ~= b then return default or 0.0 end
    local r = a / b
    if (r == r) and (r ~= math_huge) and (r ~= -math_huge) then return r end
    return default or 0.0
end

local function in_bounds(x, y, w, h)
    return (x >= 0 and x < w and y >= 0 and y < h)
end

local function in_bounds1(x, y, w, h)
    return (x >= 1 and x <= w and y >= 1 and y <= h)
end

local function lerp(a, b, t)
    if not (t == t) then return a end
    return a + (b - a) * t
end

local function smoothstep(edge0, edge1, x)
    local t
    if edge1 == nil then
        t = saturate(edge0)
    else
        if edge0 == edge1 then
            if not (x == x) then return 0.0 end
            return (x < edge0) and 0.0 or 1.0
        end
        t = saturate((x - edge0) / (edge1 - edge0))
    end
    return t * t * (3.0 - 2.0 * t)
end

local function smootherstep(edge0, edge1, x)
    local t
    if edge1 == nil then
        t = saturate(edge0)
    else
        if edge0 == edge1 then
            if not (x == x) then return 0.0 end
            return (x < edge0) and 0.0 or 1.0
        end
        t = saturate((x - edge0) / (edge1 - edge0))
    end
    return t * t * t * (t * (t * 6.0 - 15.0) + 10.0)
end

local function cbrt(x)
    if not (x == x) then return 0.0 end
    if x >= 0.0 then return x ^ INV_3 end
    return -((-x) ^ INV_3)
end

local function fma_horner(x, ...)
    local n = select("#", ...)
    if n == 0 then return 0.0 end
    local a = ...
    if raw_type(a) == "table" then
        local tn = #a
        if tn == 0 then return 0.0 end
        local acc = a[1]
        for i = 2, tn do
            acc = acc * x + a[i]
        end
        return acc
    end
    if n == 1 then return a end
    if n == 2 then local _, b = ...; return a * x + b end
    if n == 3 then local _, b, c = ...; return (a * x + b) * x + c end
    if n == 4 then local _, b, c, d = ...; return ((a * x + b) * x + c) * x + d end
    if n == 5 then local _, b, c, d, e = ...; return (((a * x + b) * x + c) * x + d) * x + e end
    local acc = a
    for i = 2, n do
        acc = acc * x + select(i, ...)
    end
    return acc
end

B.min          = min_safe
B.max          = max_safe
B.min_safe     = min_safe
B.max_safe     = max_safe
B.clamp        = clamp
B.clamp_safe   = clamp
B.saturate     = saturate
B.saturate_safe= saturate
B.is_finite    = is_finite
B.safe_num     = safe_num
B.fast_div     = fast_div
B.in_bounds    = in_bounds
B.in_bounds1   = in_bounds1
B.lerp         = lerp
B.smoothstep   = smoothstep
B.smootherstep = smootherstep
B.cbrt         = cbrt
B.fma_horner   = fma_horner

local U32_MOD = 4294967296.0
local I32_MAX = 2147483648.0

local function to_u32(x)
    if not (x == x) then return 0 end
    x = math_floor(x) % U32_MOD
    if x < 0 then x = x + U32_MOD end
    return x
end

local function to_i32(x)
    local u = to_u32(x)
    if u >= I32_MAX then return u - U32_MOD end
    return u
end

local band, bor, bxor, bnot, lshift, rshift, arshift, tobit, shift
local bxor32, band32, bor32, rshift32, lshift32, mul32_lohi, umul32, umulhi32

do
    if HAS_BIT then
        band    = bit.band
        bor     = bit.bor
        bxor    = bit.bxor
        bnot    = bit.bnot
        lshift  = bit.lshift
        rshift  = bit.rshift
        arshift = bit.arshift
        tobit   = bit.tobit
        shift   = function(a, n)
            if n >= 0 then return lshift(a, n) else return arshift(a, -n) end
        end
        local function u32_from_i32(v)
            if v < 0 then return v + U32_MOD end
            return v
        end
        bxor32   = function(a, b) return u32_from_i32(bxor(a, b)) end
        band32   = function(a, b) return u32_from_i32(band(a, b)) end
        bor32    = function(a, b) return u32_from_i32(bor(a, b)) end
        rshift32 = function(a, n) return u32_from_i32(rshift(a, n)) end
        lshift32 = function(a, n) return u32_from_i32(lshift(a, n)) end
    else
        tobit = to_i32
        bxor32 = function(a, b)
            a = to_u32(a); b = to_u32(b)
            local r, p = 0, 1
            while a > 0 or b > 0 do
                local ra = a % 2; local rb = b % 2
                if ra ~= rb then r = r + p end
                a = (a - ra) * 0.5; b = (b - rb) * 0.5; p = p * 2
            end
            return r
        end
        band32 = function(a, b)
            a = to_u32(a); b = to_u32(b)
            local r, p = 0, 1
            while a > 0 and b > 0 do
                local ra = a % 2; local rb = b % 2
                if ra == 1 and rb == 1 then r = r + p end
                a = (a - ra) * 0.5; b = (b - rb) * 0.5; p = p * 2
            end
            return r
        end
        bor32 = function(a, b)
            a = to_u32(a); b = to_u32(b)
            local r, p = 0, 1
            while a > 0 or b > 0 do
                local ra = a % 2; local rb = b % 2
                if ra == 1 or rb == 1 then r = r + p end
                a = (a - ra) * 0.5; b = (b - rb) * 0.5; p = p * 2
            end
            return r
        end
        rshift32 = function(a, n)
            n = math_floor(n) % 32
            if n == 0 then return to_u32(a) end
            return math_floor(to_u32(a) / (2 ^ n))
        end
        lshift32 = function(a, n)
            n = math_floor(n) % 32
            if n == 0 then return to_u32(a) end
            return (to_u32(a) * (2 ^ n)) % U32_MOD
        end
        band = function(a, b, ...)
            local res = to_i32(band32(a, b))
            for i = 1, select("#", ...) do res = to_i32(band32(res, select(i, ...))) end
            return res
        end
        bor = function(a, b, ...)
            local res = to_i32(bor32(a, b))
            for i = 1, select("#", ...) do res = to_i32(bor32(res, select(i, ...))) end
            return res
        end
        bxor = function(a, b, ...)
            local res = to_i32(bxor32(a, b))
            for i = 1, select("#", ...) do res = to_i32(bxor32(res, select(i, ...))) end
            return res
        end
        bnot = function(a) return to_i32((U32_MOD - 1.0) - to_u32(a)) end
        lshift = function(a, n) return to_i32(lshift32(a, n)) end
        rshift = function(a, n) return to_i32(rshift32(a, n)) end
        arshift = function(a, n)
            n = math_floor(n) % 32
            local s = to_i32(a)
            if n == 0 then return s end
            return math_floor(s / (2 ^ n))
        end
        shift = function(a, n)
            if n >= 0 then return lshift(a, n) else return arshift(a, -n) end
        end
    end

    mul32_lohi = function(a, b)
        a = to_u32(a); b = to_u32(b)
        local a_lo = a % 65536
        local a_hi = (a - a_lo) / 65536
        local b_lo = b % 65536
        local b_hi = (b - b_lo) / 65536
        local p0 = a_lo * b_lo
        local p1 = a_lo * b_hi + a_hi * b_lo
        local p2 = a_hi * b_hi
        local p1_lo = p1 % 65536
        local p1_hi = (p1 - p1_lo) / 65536
        local lo = p0 + p1_lo * 65536
        local carry = math_floor(lo / U32_MOD)
        lo = lo - carry * U32_MOD
        local hi = (p2 + p1_hi + carry) % U32_MOD
        return lo, hi
    end
    umul32   = function(a, b) local lo = mul32_lohi(a, b); return lo end
    umulhi32 = function(a, b) local _, hi = mul32_lohi(a, b); return hi end
end

B.band    = band
B.bor     = bor
B.bxor    = bxor
B.bnot    = bnot
B.lshift  = lshift
B.rshift  = rshift
B.arshift = arshift
B.tobit   = tobit
B.shift   = shift

-- ============================================================================
-- 2. Lazy Native Bridges (aul2box_core.mod2 & GfxCore_GPU.aux2)

local resolve_bridge, provider_getters
do
    local CAPS_SPEC = {
        { key = "core",       mod = "aul2box_core" },
        { key = "gfx",        mod = "GfxCore_GPU" },
        { key = "perfopt",    mod = "PerfOpt" },
        { key = "audio",      mod = "AudioKit", alt = "AudioKit_Bridge" },
        { key = "mesh3d",     mod = "Mesh3D" },
        { key = "smartfx",    mod = "SmartFX" },
        { key = "particlefx", mod = "ParticleFX" },
        { key = "compkit",    mod = "CompKit" },
        { key = "colorio",    mod = "ColorIO" },
        { key = "textvec",    mod = "TextVec" },
    }

    local KEY_TO_SPEC = {}
    for i = 1, #CAPS_SPEC do
        local sp = CAPS_SPEC[i]
        KEY_TO_SPEC[sp.key] = sp
        KEY_TO_SPEC[sp.mod] = sp
        if sp.alt then KEY_TO_SPEC[sp.alt] = sp end
    end

    local _caps_probed = false
    local _caps_mod_fn = nil
    -- Raw host names and resolved suite names differ when a plugin has
    -- aliases. Only the fixed names in KEY_TO_SPEC enter the second cache.
    local _plugin_cache, _resolved = {}, {}
    local field_provider, field_supported, grid_supported, field_motion, field_effector, field_lifetime, field_pairs, look_provider, look_supported
    local _caps_map = {
        core = false, gfx = false, perfopt = false, audio = false, mesh3d = false,
        smartfx = false, particlefx = false, compkit = false, colorio = false, textvec = false,
    }

    local function current_obj_module()
        local owner = obj
        if raw_type(owner) == "table" then
            local loader = owner.module
            if raw_type(loader) == "function" then return loader end
        end
        return nil
    end

    local function clear_plugin_cache()
        field_provider, field_supported, grid_supported, field_motion, field_effector, field_lifetime, field_pairs = nil, nil, nil, nil, nil, nil, nil
        look_provider, look_supported = nil, nil
        if tclear then
            tclear(_plugin_cache)
            tclear(_resolved)
        else
            for k in pairs(_plugin_cache) do _plugin_cache[k] = nil end
            for k in pairs(_resolved) do _resolved[k] = nil end
        end
    end

    local function sync_mod_fn(mod_fn)
        if mod_fn ~= _caps_mod_fn then
            _caps_mod_fn = mod_fn
            _caps_probed = false
            clear_plugin_cache()
        end
    end

    -- The host can replace obj.module when it reloads an effect. Cache misses
    -- only for that loader, and never probe other plugins as a side effect.
    local function lookup(loader, name)
        if not loader then return nil end
        -- A module initializer can itself resolve a different host.
        -- Do not read or populate its cache with the outer loader's result.
        if loader ~= _caps_mod_fn then sync_mod_fn(loader) end
        local cached = _plugin_cache[name]
        if cached == nil then
            local ok, mod = pcall(loader, name)
            cached = ok and mod or false
            if loader == _caps_mod_fn then _plugin_cache[name] = cached end
        end
        return cached or nil
    end

    local function resolve(name, host)
        local loader = host and host.module or current_obj_module()
        if loader == _caps_mod_fn then
            if not loader then return nil end
            local cached = _resolved[name]
            if cached ~= nil then return cached or nil end
        else
            if raw_type(loader) ~= "function" then return nil end
            sync_mod_fn(loader)
        end
        local spec = KEY_TO_SPEC[name]
        if not spec then return lookup(loader, name) end
        local mod
        if name == spec.alt then
            mod = lookup(loader, name)
        else
            mod = lookup(loader, spec.mod)
            if not mod and spec.alt then mod = lookup(loader, spec.alt) end
        end
        if loader == _caps_mod_fn then _resolved[name] = mod or false end
        return mod
    end

    local render = {}
    B.render = render
    local targets = {
        gfx="GfxCore::Dispatch", perfopt="PerfOpt::Dispatch", colorio="ColorIO::Dispatch",
        textvec="TextVec::Dispatch", smartfx="SmartFX::Dispatch", compkit="CompKit::Dispatch",
        mesh3d="Mesh3D::Dispatch", particlefx="ParticleFX::Dispatch"
    }
    function render.module(host, key)
        if key == "audio" then
            return resolve("AudioKit_Bridge", host) or resolve("audio", host)
        end
        return resolve(key, host)
    end

    -- get_capabilities also gathers live GPU metrics. Only cache the stable
    -- feature flag, not the queue size, memory use or currently available depth.
    function render.field(host, require_grid, require_motion, require_effector, require_lifetime, require_pairs)
        local mod = resolve("particlefx", host)
        if not mod then return nil end
        if field_provider ~= mod then
            local ok, caps = pcall(mod.get_capabilities)
            if not ok or raw_type(caps) ~= "table" then return nil end
            field_provider, field_supported = mod, caps.has_particle_field == 1
            grid_supported = caps.has_getcolor_grid == 1
            field_motion = caps.has_field_animation == 1
            field_effector = caps.has_spatial_effector == 1
            field_lifetime = caps.has_lifetime_spin == 1
            field_pairs = caps.has_particle_pair_forces == 1
        end
        return field_supported and (not require_grid or grid_supported)
            and (not require_motion or field_motion) and (not require_effector or field_effector)
            and (not require_lifetime or field_lifetime) and (not require_pairs or field_pairs) and mod or nil
    end

    local labels = {gfx="Lua::GfxCore",colorio="Lua::ColorIO",textvec="Lua::TextVec",
        smartfx="Lua::SmartFX",mesh3d="Lua::Mesh3D",compkit="Lua::CompKit",
        particlefx="Lua::ParticleFX",audio="Lua::AudioKit",perfopt="Lua::PerfOpt"}

    function render.begin(host)
        local meter = resolve("perfopt",host)
        if meter and meter.qpc_us and meter.record_metric then
            local ok,t = pcall(meter.qpc_us,1)
            if ok and raw_type(t)=="number" and t>0 then return t end
        end
    end
    function render.measure(host,key,start)
        if not start then return end
        local meter = resolve("perfopt",host)
        if not meter then return end
        local ok,t = pcall(meter.qpc_us,1)
        if ok and raw_type(t)=="number" and t>=start then
            pcall(meter.record_metric,labels[key],t-start,0,0,0)
        end
    end

    function render.submit(host, key, mod, token, start, final)
        local target = targets[key]
        if not target or not mod or not host or raw_type(host.effect) ~= "function"
            or raw_type(token) ~= "number" or not (token > 0 and token <= 2147483647) then return false end
        -- Include marshaling and queue preparation, exclude synchronous host rendering.
        if start then render.measure(host,key,start) end
        -- Some hosts round track values to float. Every GPU bridge accepts the
        -- exact decimal token alongside the numeric value.
        local text
        local owner=final and host.effect_id
        if raw_type(owner)=="number" and owner>0 and owner<=9007199254740991 and owner%1==0 and token%1==0 then
            text=str_format("%.0f@%.0f",token,owner)
        else
            text=tostring(token)
        end
        local ok = pcall(host.effect, target, "token", token, "token_str", text)
        return B.check_dispatch(mod, token, ok)
    end

    -- Direct Script2 calls are the default. Only known expensive signatures
    -- should resolve GfxCore or allocate a dispatch token.
    local MIN_NATIVE_RADIUS = 16
    local function effect_args(name,...)
        local n = select("#",...)
        local k,v,l,w = ...
        if name == "ぼかし" or name == "境界ぼかし" then
            if n < 2 or n > 8 or n % 2 ~= 0 then return end
            local radius,aspect,fixed,glow
            for i=1,n,2 do
                local key,value = select(i,...)
                if raw_type(value) ~= "number" then return end
                if key == "範囲" and not radius and value >= 0 and value <= 2000 then radius = value
                elseif key == "縦横比" and not aspect and value >= -100 and value <= 100 then aspect = value
                elseif key == "サイズ固定" and not fixed and (value == 0 or value == 1) then fixed = value
                elseif key == "光の強さ" and not glow and value == 0 then glow = value
                else return end
            end
            if name == "境界ぼかし" then
                if radius and not fixed and not glow then return 9,radius,aspect or 0 end
            elseif radius then return fixed == 1 and 6 or 5,radius,aspect or 0 end
        elseif name == "レンズブラー" and n == 2 and k == "範囲" then
            if raw_type(v) == "number" and v >= 0 and v <= 2000 then return 22,v,0 end
        elseif name == "発光" and (n == 4 or n == 6 or n == 8) then
            local strength,spread,threshold,fixed
            for i=1,n,2 do
                local key,value = select(i,...)
                if raw_type(value) ~= "number" then return end
                if key == "強さ" and not strength and value >= 0 and value <= 500 then strength = value
                elseif key == "拡散" and not spread and value >= 0 and value <= 800 then spread = value
                elseif key == "しきい値" and not threshold and value >= 0 and value <= 100 then threshold = value
                elseif key == "サイズ固定" and not fixed and (value == 0 or value == 1) then fixed = value
                else return end
            end
            if strength and spread then return 33,strength,spread,threshold or 80,fixed or 0 end
        elseif name == "方向ブラー" and n == 4 then
            if k == "角度" then k,v,l,w = l,w,k,v end
            if k == "範囲" and l == "角度" and raw_type(v) == "number" and v >= 0 and v <= 2000
                and raw_type(w) == "number" and w >= -360 and w <= 360 then return 17,v,w end
        elseif name == "放射ブラー" and (n == 2 or n == 6) then
            local radius,x,y
            for i=1,n,2 do
                local key,value = select(i,...)
                if key == "範囲" and not radius and raw_type(value) == "number"
                    and value >= 0 and value <= 2000 then radius = value
                elseif key == "X" and not x and raw_type(value) == "number" and
                       value >= -2000 and value <= 2000 and value % 1 == 0 then x = value
                elseif key == "Y" and not y and raw_type(value) == "number" and
                       value >= -2000 and value <= 2000 and value % 1 == 0 then y = value
                else return end
            end
            if radius and x and y and (x ~= 0 or y ~= 0) then
                if radius >= 40 then return 21,radius,x,y end
                return
            end
            if radius then return 21,radius,0 end
        elseif name == "単色化" and n>=2 and n<=6 and n%2==0 then
            local color,keep,amount
            for i=1,n,2 do
                local key,value=select(i,...)
                if raw_type(value)~="number" then return end
                if (key=="色" or key=="color") and not color and value>=0 and value<=0xffffff and value%1==0 then color=value
                elseif key=="輝度を保持する" and not keep and (value==1 or value==0) then keep=value
                elseif key=="強さ" and not amount and value>=0 and value<=100 then amount=value
                else return end
            end
            if color then return 2,color,keep or 1,amount end
        end
    end
    local function try_effect(host,name,...)
        local kind,a,b,c,d = effect_args(name,...)
        if not kind or kind==2 then return false end
        if kind==33 then
            if a==0 or b==0 then return false end
        elseif a<MIN_NATIVE_RADIUS then return false end
        if raw_type(host.effect)~="function" or raw_type(host.module)~="function" then return false end
        local cx,cy,w,h
        if kind==21 and c then
            cx,cy,w,h = host.cx,host.cy,host.w,host.h
            if raw_type(cx)~="number" or raw_type(cy)~="number" or
               raw_type(w)~="number" or raw_type(h)~="number" or
               not (w>0 and h>0 and w*h>=960*540) then return false end
        end
        local gfx = resolve("gfx",host)
        if not gfx or raw_type(gfx.prepare_builtin)~="function" or raw_type(gfx.dispatch_status)~="function" then return false end
        local ok,token
        if d then ok,token = pcall(gfx.prepare_builtin,kind,a,b,c,d)
        elseif c then ok,token = pcall(gfx.prepare_builtin,kind,a,b,c)
        else ok,token = pcall(gfx.prepare_builtin,kind,a,b) end
        if not ok or not render.submit(host,"gfx",gfx,token) then return false end
        if kind == 21 and c then
            -- The host shifts the pivot by half the difference
            -- between opposite margins, including odd extents.
            local s = math.floor(math.min(a,80)*100+.5)
            local div = 10000-s
            local left = math.floor((math.max(0,w+2*b)*s+div)/(2*div))
            local top = math.floor((math.max(0,h+2*c)*s+div)/(2*div))
            if b ~= 0 then host.cx = cx + left + (w-host.w)*.5 end
            if c ~= 0 then host.cy = cy + top + (h-host.h)*.5 end
        end
        return true
    end

    -- The V1 slot and outline scripts use "color" for the tint. V2
    -- expects 色. Only normalize the validated tint signature, so other
    -- filters (including Gradient) keep their exact argument list.
    local function effect_fallback(host,name,...)
        if name=="単色化" and effect_args(name,...)==2 then
            for i=1,select("#",...),2 do
                if select(i,...)=="color" then
                    local args={...}
                    args[i]="色"
                    return host.effect(name,_unpack(args))
                end
            end
        end
        return host.effect(name,...)
    end

    function render.effect(host,name,...)
        host = B.unbind(host)
        if try_effect(host,name,...) then return true end
        return effect_fallback(host,name,...)
    end

    -- Only camera-linked objects need native depth-aware presentation.
    local function request_present(host)
        local camera=host.getoption and host.getoption("camera_mode")
        if not camera or camera==0 then return false end
        local id = host.effect_id
        if raw_type(id) ~= "number" or not (id > 0 and id <= 9007199254740991 and id % 1 == 0)
            or raw_type(host.effect) ~= "function" or raw_type(host.module) ~= "function"
            or (host.index and host.index ~= 0) or (host.num and host.num ~= 1)
            or (host.effect_layer and host.layer and host.effect_layer ~= host.layer) then return false end
        if host.getinfo then
            local filter = host.getinfo("filter")
            if filter == true or filter == 1 then return false end
        end
        if host.getoption then
            local drawn, multi = host.getoption("draw_state"), host.getoption("multi_object")
            if drawn == true or drawn == 1 or multi == true or multi == 1
                or host.getoption("drawtarget") ~= "framebuffer" then return false end
        end
        local gfx = resolve("gfx",host)
        if not gfx or raw_type(gfx.dispatch_status) ~= "function" then return false end
        -- Older dispatchers ignore this non-numeric command. No queued
        -- token, readback or replacement draw on rejection.
        return host.effect(targets.gfx, "token_str", "present@" .. str_format("%.0f",id)) ~= false
    end
    function render.present(host)
        local ok, requested = pcall(request_present,host)
        return ok and requested
    end

    -- Script2 resources belong to this invocation. Never retain a host table
    -- or attempt a second pass after a confirmed native write.
    local samplers={clip=1, clamp=2, loop=3, mirror=4, dot=5}
    -- prepare_shader synchronously copies the arrays. Cache only descriptors,
    -- never textures or caller tables. The cap also bounds animated cache names.
    local empty_sources,empty_constants={},{}
    local single_sources={object={"object"},tempbuffer={"tempbuffer"},
                          framebuffer={"framebuffer"},random={"random"}}
    local source_count=0
    local function wrap_source(s)
        local a=single_sources[s]
        if a then return a end
        a={s}
        if source_count<64 and #s<=192 then
            source_count=source_count+1
            single_sources[s]=a
        end
        return a
    end
    local function shader(host,name,target,source,constants,mode,x,y,z,...)
        if not mode or raw_type(host.effect)~="function" then return false end
        local gfx=resolve("gfx",host)
        local prepare=gfx and gfx.prepare_shader
        if raw_type(prepare)~="function" or
           raw_type(gfx.dispatch_status)~="function" then return false end
        if not source then source=empty_sources elseif raw_type(source)=="string" then source=wrap_source(source) end
        if raw_type(target)~="string" or raw_type(source)~="table" then return false end
        local ok,token=pcall(prepare,name,target,source,constants or empty_constants,mode,x,y,z,...)
        -- Pre-owner modules only accept eight arguments. Negotiate that
        -- fallback before submitting, never resubmit after a dispatch.
        if (not ok or raw_type(token)~="number" or token<=0) and select("#",...)==1 then
            ok,token=pcall(prepare,name,target,source,constants or empty_constants,mode,x,y,z)
        end
        if not ok or raw_type(token)~="number" or token<=0 then return false end
        return render.submit(host,"gfx",gfx,token)
    end

    -- Opt-in for procedurally generated media. Never reinterpret the
    -- host's random state in arbitrary scripts that call obj.effect().
    function render.procedural(host,name,...)
        host = B.unbind(host)
        local t = host.time
        if raw_type(t) == "number" and t >= 0 and t <= 1e6 and raw_type(host.module) == "function" then
            local opts = {}
            for i=1,select("#",...),2 do
                local k,v=select(i,...)
                if raw_type(k)~="string" or raw_type(v)~="number" or not (v>=-1e6 and v<=1e6)
                    or opts[k]~=nil then return host.effect(name,...) end
                opts[k]=v
            end
            if name=="ノイズ" and opts["周期X"] and opts["周期Y"] then
                local params={opts["周期X"],opts["周期Y"],opts["速度X"] or 0,opts["速度Y"] or 0,
                    opts["変化速度"] or 0,t,(opts["しきい値"] or 0)*.01,(opts["強さ"] or 100)*.01,
                    opts.type or 0,opts.mode or 0}
                if shader(host,"aul2_motion_field","object","object",params,0,0,0,0) then return true end
            elseif name=="ラスター" and opts["ランダム振幅"]==1 and opts["横幅"] and opts["高さ"] and opts["周期"] then
                local gfx=resolve("gfx",host)
                if gfx and raw_type(gfx.prepare_builtin)=="function" and raw_type(gfx.dispatch_status)=="function" then
                    local ok,token=pcall(gfx.prepare_builtin,opts["縦ラスター"]==1 and 38 or 37,
                        math.min(1000,math.max(0,opts["横幅"])),math.min(400,math.max(1,opts["高さ"])),opts["周期"],t)
                    if ok and render.submit(host,"gfx",gfx,token) then return true end
                end
            end
        end
        return host.effect(name,...)
    end

    function render.is_filter(host)
        host=B.unbind(host)
        local fixed=raw_type(host)=="table" and rawget(host,"filter")
        if fixed==true or fixed==1 then return true end
        if raw_type(host.getinfo)=="function" then
            local ok,value=pcall(host.getinfo,"filter")
            if ok then return value==true or value==1 end
        end
        return false
    end

    -- Compute margins independently of the backing store. A filter object has
    -- a scene-sized render target. Never resize it, even on the tempbuffer path.
    function render.margins(host, requested_x, requested_y)
        host = B.unbind(host)
        local w,h = tonumber(host.w),tonumber(host.h)
        if not (w and h and w>0 and h>0) then return 0,0 end
        local x,y = tonumber(requested_x) or 0,tonumber(requested_y) or 0
        if not (x>0 or y>0) then return 0,0 end
        local limit_x,limit_y=8192,8192
        if render.is_filter(host) then return 0,0 end
        if raw_type(host.getinfo)=="function" then
            local valid,mw,mh=pcall(host.getinfo,"image_max")
            if valid then
                mw,mh=tonumber(mw),tonumber(mh)
                if mw and mw>0 then limit_x=math_min(mw,16384) end
                if mh and mh>0 then limit_y=math_min(mh,16384) end
            end
        end
        local function cap(need,available)
            if not (need>0 and need<math_huge and available>=2) then return 0 end
            return math_min(math_ceil(need), math_floor(available*.5))
        end
        return cap(x,limit_x-w),cap(y,limit_y-h)
    end

    -- Match gauss_sep_1d. Standard deviations combine in quadrature,
    -- but the sampling footprints of successive passes add.
    function render.gaussian_margin(sigma,passes)
        local s=sigma/math_sqrt(passes)
        return s>=.15 and passes*math_min(48,math_ceil(2.5*s)) or 0
    end

    -- Pixel kernels need transparent neighbours before the first pass.
    -- Report what the host actually allocated, not the requested amount.
    function render.expand_object(host, requested_x, requested_y)
        host = B.unbind(host)
        if raw_type(host.effect)~="function" then return 0,0 end
        local px,py=render.margins(host,requested_x,requested_y)
        if px==0 and py==0 then return 0,0 end
        local w,h=host.w,host.h
        local ok=pcall(host.effect,"領域拡張","上",py,"下",py,"左",px,"右",px)
        if not ok then return 0,0 end
        return math_max(0,((tonumber(host.w) or w)-w)*.5),math_max(0,((tonumber(host.h) or h)-h)*.5)
    end

    -- Inverse warps must keep the input and all auxiliary maps at their
    -- original resolution. Only the output grows. Shaders consume a final
    -- float4 with the actual offset and the reciprocal input dimensions.
    function render.canvas_pixel(host,name,source,constants,sampler,x,y,intermediate)
        host=B.unbind(host)
        local px,py=render.margins(host,x,y)
        local w,h=tonumber(host.w),tonumber(host.h)
        if not (w and h and w>0 and h>0) then return false end
        local dst="object"
        if (px>0 or py>0) and raw_type(host.clearbuffer)=="function" and raw_type(host.copybuffer)=="function" then
            local cache="cache:aul2_warp_canvas"
            local ok,done=pcall(host.clearbuffer,cache,w+2*px,h+2*py)
            if ok and done~=false then dst=cache end
        end
        if dst=="object" then px,py=0,0 end
        local n=#constants
        -- Callers may reuse the same base constants across passes and frames.
        local cb={}
        for i=1,n do cb[i]=constants[i] end
        cb[n+1],cb[n+2],cb[n+3],cb[n+4]=px,py,1/w,1/h
        if dst~="object" then
            local ok,done=pcall(render.pixel,host,name,dst,source,cb,"copy",sampler)
            if ok and done~=false then
                local copied,result=pcall(host.copybuffer,"object",dst)
                if copied and result~=false then return true end
            end
            -- A host may reject a large temporary render target. The input
            -- is still intact, so the same effect can run at original size.
            cb[n+1],cb[n+2]=0,0
        end
        local run=intermediate and render.pixel or render.final_pixel
        return run(host,name,"object",source,cb,"copy",sampler)
    end

    function render.pixel(host,...)
        host = B.unbind(host)
        local name,target,source,constants,blend,sampler=...
        if (not blend or blend=="copy") and shader(host,name,target,source,constants,
                sampler and samplers[sampler] or (not sampler and 0),0,0,0) then return true end
        return host.pixelshader(...)
    end

    -- Explicit last write only. The native side rechecks the effect ID,
    -- output type and all following effects before it touches the framebuffer.
    function render.final_pixel(host,...)
        local name,target,source,constants,blend,sampler=...
        local id=host.effect_id
        if target=="object" and raw_type(id)=="number" and id>0 and (not blend or blend=="copy") then
            if shader(host,name,target,source,constants,
                sampler and samplers[sampler] or (not sampler and 0),0,0,0,id) then return true end
            return host.pixelshader(...)
        end
        return render.pixel(host,...)
    end

    -- The input is immutable until the final pass commits. Older modules
    -- reject the extra arguments before touching any destination.
    function render.iterate(host,name,dst,src,values,sampler,slot,steps)
        return shader(host,name,dst,src,values,samplers[sampler],0,0,0,slot,steps)
    end

    -- In-place, single-input filters only. Each pass reads the previous result.
    -- Older bridges can decline the whole batch before a per-pass fallback.
    function render.feedback(host,name,values,sampler,slot,count,factor,final)
        if count < 2 or count > 32 or count % 1 ~= 0 then return false end
        local steps, value = {}, values[slot]
        for i = 1, count do
            steps[i] = value
            value = value * factor
        end
        local owner = final and host.effect_id
        if raw_type(owner)=="number" and owner>0 then
            return shader(host,name,"object","object",values,samplers[sampler],0,0,0,slot,steps,owner)
        end
        return render.iterate(host,name,"object","object",values,sampler,slot,steps)
    end

    local jumps={}
    function render.jump(host,name,dst,src,w,h,step,extra)
        if step<1 or step>16384 or step%1~=0 then return false end
        local key=extra and -step or step
        local sequence=jumps[key]
        if not sequence then
            sequence={}
            while step>=1 do
                sequence[#sequence+1]=step
                step=math_floor(step*.5)
            end
            if extra then sequence[#sequence+1]=1 end
            if #sequence<2 then return false end
            if math_abs(key)==2^(#sequence-(extra and 2 or 1)) then jumps[key]=sequence end
        end
        return render.iterate(host,name,dst,src,{w,h,sequence[1],0},"dot",3,sequence)
    end

    -- This call may terminate standard drawing. Never tag intermediate
    -- histograms, multiple outputs or resources other than the object.
    function render.final_compute(host,...)
        local name,target,source,constants,x,y,z,sampler=...
        if raw_type(target)=="table" and #target==1 then target=target[1] end
        local id=host.effect_id
        if target=="object" and raw_type(id)=="number" and id>0 then
            if shader(host,name,target,source,constants,sampler and samplers[sampler] or
                (not sampler and 0),x or 1,y or 1,z or 1,id) then return true end
            return host.computeshader(...)
        end
        return render.compute(host,...)
    end

    function render.compute(host,...)
        host = B.unbind(host)
        local name,target,source,constants,x,y,z,sampler=...
        if raw_type(target)=="table" and #target==1 then target=target[1] end
        if shader(host,name,target,source,constants,
                sampler and samplers[sampler] or (not sampler and 0),x or 1,y or 1,z or 1) then return true end
        return host.computeshader(...)
    end

    function render.quads(o, mode, data, w, h, nx, ny, size, translated)
        local mod = resolve("gfx", o)
        if not mod or raw_type(mod.prepare_quads) ~= "function" or raw_type(o.effect) ~= "function" then return false end
        local start = render.begin(o)
        -- The SDK matrix combines all group translations. In a nested
        -- control only the outermost X/Y is applied after perspective.
        local ok,token
        local screen=(mode>=14 and mode<=18) or (mode>=24 and mode<=29) or (mode>=35 and mode<=39)
        local layer=screen and o.getoption and o.getoption("group_info",1)
        if translated then mode=mode+80 end
        if raw_type(layer)=="number" and layer>0 then
            if not o.getvalue then return false end
            local depth=1
            while depth<=65535 do
                local parent=o.getoption("group_info",depth+1)
                if not parent or parent==0 then break end
                if raw_type(parent)~="number" or not (parent>0 and parent<layer) then return false end
                layer,depth=parent,depth+1
            end
            if depth>65535 then return false end
            local x=o.getvalue(layer,"グループ制御","X")
            local y=o.getvalue(layer,"グループ制御","Y")
            if raw_type(x)~="number" or raw_type(y)~="number" then return false end
            ok,token=pcall(mod.prepare_quads,mode+40,data,w,h,nx or 0,ny or 0,size or 0,depth,x,y)
        else
            ok,token=pcall(mod.prepare_quads,mode,data,w,h,nx or 0,ny or 0,size or 0)
        end
        if not ok then return false end
        if token == -1 then
            if mode ~= 1 and mode < 9 then o.alpha = 0 end
            return true
        end
        if not render.submit(o, "gfx", mod, token, start) then return false end
        if mode ~= 1 and mode < 9 then o.alpha = 0 end
        return true
    end

    -- Keep option state on the original object even when a batch helper
    -- receives the local proxy. A missing/unknown mode belongs to the host.
    local originals = setmt({}, {__mode="k"})
    local sprite_blends={none=0,add=1,sub=2,mul=3,screen=4,overlay=5,
        light=6,dark=7,brightness=8,chroma=9,shadow=10,light_dark=11,diff=12,rgba_add=13,
        alpha_add=14,alpha_max=15,alpha_sub=16,alpha_add2=17}
    -- Script2 exposes getters for the blend and face controls. Remember
    -- sampler/force only when selected through this local binding.
    local samplers_set=setmt({}, {__mode="k"})
    local forced=setmt({}, {__mode="k"})
    local sample_ids={clip=1,clamp=2,loop=3,mirror=4,dot=5}
    local function bound_option(host,key,...)
        if key=="sampler" then samplers_set[host]=(...)
        elseif key=="blend" then forced[host]=select(2,...)=="force" or nil end
        return host.setoption(key,...)
    end
    local function draw_options(o,frame)
        local blend=sprite_blends[o.getoption("blend")]
        if not blend or (frame and blend>12) then return end
        local cull,board=o.getoption("culling"),o.getoption("billboard")
        if cull and cull~=0 and cull~=1 then return end
        -- The host ignores back-face culling on a temporary buffer.
        if board and board~=0 and board~=1 and board~=2 and board~=3 then return end
        local facing=frame and board and board~=0 and (o.getoption("camera_mode") or 0)~=0 and board or 0
        local sampler=samplers_set[o]
        if sampler and not sample_ids[sampler] then return end
        return blend+(sampler and sample_ids[sampler]*32 or 0)+(frame and cull==1 and 256 or 0)
            +(frame and forced[o] and 512 or 0)+facing*2048
    end
    local function frame_target(o,target)
        if not o.getoption or not o.setoption or (target or o.getoption("drawtarget"))~="framebuffer" then return false end
        -- Read SDK attributes only once within a draw. The next draw may have different state.
        local index,num=o.index,o.num
        if (index and index~=0) or (num and num~=1) then return false end
        local effect_layer,layer=o.effect_layer,o.layer
        if effect_layer and layer and effect_layer~=layer then return false end
        local options=draw_options(o,true)
        if not options then return false end
        local multi=o.getoption("multi_object")
        if multi==true or multi==1 then return false end
        local owner=o.effect_id
        if raw_type(owner)~="number" or not (owner>0 and owner<=9007199254740991 and owner%1==0) then return false end
        local gfx=resolve("gfx",o)
        return gfx and raw_type(gfx.dispatch_status)=="function" and owner,options
    end
    local function polygon_target(o)
        if not o.getoption then return false end
        local target=o.getoption("drawtarget")
        if target=="tempbuffer" then
            local options=draw_options(o,false)
            return options~=nil,options
        end
        if target=="framebuffer" then return frame_target(o,target) end
        return false
    end
    local function draw_mode(mode,options)
        return options>=32 and mode+21 or options>0 and mode+10 or mode
    end
    local function submit_polygon(o,mode,packed,w,h,target,options,translated)
        if target==true then
            if options==0 then return render.quads(o,mode,packed,w,h) end
            return render.quads(o,draw_mode(mode,options),packed,w,h,0,0,options)
        end
        if (o.getoption("camera_mode") or 0)~=0 and o.getoption("draw_state")==true then
            options=options+1024
        end
        if not render.quads(o,draw_mode(mode+6,options),packed,w,h,0,target,options,translated) then return false end
        o.setoption("draw_state",true)
        return true
    end
    -- Send a simulated XYZ lattice directly. On rejection, keep the Lua
    -- triangulation for partial grids, camera views and older plugins.
    function render.grid_xyz(o,xyz,nx,ny,offset_y)
        if raw_type(xyz)~="table" or raw_type(nx)~="number" or raw_type(ny)~="number"
            or nx<2 or ny<2 or nx>64 or ny>64 or nx%1~=0 or ny%1~=0 or #xyz~=nx*ny*3 then return false end
        o=originals[o] or o
        if samplers_set[o] then return false end
        local ok,owner,blend=pcall(frame_target,o)
        if not ok or not owner or blend~=0 then return false end
        if not render.quads(o,29,xyz,o.w,o.h,nx,owner,offset_y or 0) then return false end
        o.setoption("draw_state",true)
        return true
    end
    -- Repeated particle sprites, tiles and marks need only a single
    -- complete face plus the translation of every instance. Check every
    -- coordinate and attribute, including the final vertex. No tolerance
    -- or frame-to-frame assumption is used for the compact stream.
    local function translated_faces(vertices,n,arity,fields,alpha,offsets)
        local colored=fields==7
        local stride=colored and 7 or 6
        local base=vertices[1]
        local header=arity*stride
        local data=tnew and tnew(header+n/arity*3,0) or {}
        for j=1,arity do
            local v=vertices[j]
            if raw_type(v)~="table" or #v~=fields then return end
            local k=(j-1)*stride
            for c=1,fields do
                local x=v[c]
                if raw_type(x)~="number" then return end
                if colored and c>3 and not (x>=0 and x<=1) then return end
                data[k+c]=not offsets and c<=3 and x-base[c] or x
            end
            data[k+stride]=colored and v[7]*alpha or alpha
        end
        local k=header
        if offsets then
            for i=1,#offsets do
                local x=offsets[i]
                if raw_type(x)~="number" or not (x>=-1e6 and x<=1e6) then return end
                data[k+i]=x
            end
            return data
        end
        -- The hot color-triangle layout uses a single loop. Compare
        -- the original alpha in every row even when global opacity is zero.
        if arity==3 and colored then
            local u,v,w=vertices[1],vertices[2],vertices[3]
            local bx,by,bz,cx,cy,cz=data[8],data[9],data[10],data[15],data[16],data[17]
            for i=1,n,3 do
                local a,b,c=vertices[i],vertices[i+1],vertices[i+2]
                if raw_type(a)~="table" or raw_type(b)~="table" or raw_type(c)~="table"
                    or #a~=7 or #b~=7 or #c~=7 then return end
                local x,y,z=a[1],a[2],a[3]
                if raw_type(x)~="number" or raw_type(y)~="number" or raw_type(z)~="number"
                    or b[1]~=x+bx or b[2]~=y+by or b[3]~=z+bz
                    or c[1]~=x+cx or c[2]~=y+cy or c[3]~=z+cz
                    or a[4]~=u[4] or a[5]~=u[5] or a[6]~=u[6] or a[7]~=u[7]
                    or b[4]~=v[4] or b[5]~=v[5] or b[6]~=v[6] or b[7]~=v[7]
                    or c[4]~=w[4] or c[5]~=w[5] or c[6]~=w[6] or c[7]~=w[7] then return end
                data[k+1],data[k+2],data[k+3]=x,y,z
                k=k+3
            end
            return data
        end
        -- Textured quads share UVs as well as relative positions. Keep
        -- the per-sprite check in a single loop like the color triangles.
        if arity==4 and not colored then
            local u,v,w,h=vertices[1],vertices[2],vertices[3],vertices[4]
            local bx,by,bz,cx,cy,cz=data[7],data[8],data[9],data[13],data[14],data[15]
            local dx,dy,dz=data[19],data[20],data[21]
            for i=1,n,4 do
                local a,b,c,d=vertices[i],vertices[i+1],vertices[i+2],vertices[i+3]
                if raw_type(a)~="table" or raw_type(b)~="table" or raw_type(c)~="table" or raw_type(d)~="table"
                    or #a~=5 or #b~=5 or #c~=5 or #d~=5 then return end
                local x,y,z=a[1],a[2],a[3]
                if raw_type(x)~="number" or raw_type(y)~="number" or raw_type(z)~="number"
                    or b[1]~=x+bx or b[2]~=y+by or b[3]~=z+bz
                    or c[1]~=x+cx or c[2]~=y+cy or c[3]~=z+cz
                    or d[1]~=x+dx or d[2]~=y+dy or d[3]~=z+dz
                    or a[4]~=u[4] or a[5]~=u[5] or b[4]~=v[4] or b[5]~=v[5]
                    or c[4]~=w[4] or c[5]~=w[5] or d[4]~=h[4] or d[5]~=h[5] then return end
                data[k+1],data[k+2],data[k+3]=x,y,z
                k=k+3
            end
            return data
        end
        for i=1,n,arity do
            local a=vertices[i]
            if raw_type(a)~="table" then return end
            local x,y,z=a[1],a[2],a[3]
            if raw_type(x)~="number" or raw_type(y)~="number" or raw_type(z)~="number" then return end
            local h=0
            for j=1,arity do
                local v=vertices[i+j-1]
                if raw_type(v)~="table" or #v~=fields or v[1]~=x+data[h+1] or v[2]~=y+data[h+2]
                    or v[3]~=z+data[h+3] or v[4]~=data[h+4] or v[5]~=data[h+5] then return end
                if colored and (v[6]~=data[h+6] or v[7]~=vertices[j][7]) then return end
                h=h+stride
            end
            data[k+1],data[k+2],data[k+3]=x,y,z
            k=k+3
        end
        return data
    end
    -- A shared local-space triangle or quad plus a flat XYZ translation
    -- stream. Rejection leaves drawing to the caller, like render.sprites.
    function render.instances(o,face,offsets,alpha)
        if raw_type(face)~="table" or raw_type(offsets)~="table" or raw_type(face[1])~="table" then return false end
        local arity,fields,count=#face,#face[1],#offsets
        if (arity~=3 and arity~=4) or (fields~=5 and fields~=7)
            or count<6 or count%3~=0 or count>(arity==3 and 65535 or 12288) then return false end
        if alpha==nil then alpha=1 end
        if raw_type(alpha)~="number" or not (alpha>=0 and alpha<=1) then return false end
        o=originals[o] or o
        local ok,owner,options=pcall(frame_target,o)
        if not ok or not owner then return false end
        local data=translated_faces(face,count/3*arity,arity,fields,alpha,offsets)
        if not data then return false end
        local mode=fields==7 and (arity==4 and 10 or 11) or (arity==4 and 9 or 12)
        return submit_polygon(o,mode,data,o.w,o.h,owner,options,true)
    end
    function render.sprites(o,vertices,alpha,arity,order)
        o = originals[o] or o
        arity = arity or 4
        if (arity ~= 3 and arity ~= 4) or raw_type(vertices) ~= "table" then return false end
        local n = #vertices
        if (n == arity and order~="camera") or n < arity or n > (arity==3 and 65535 or 16384) or n % arity ~= 0 or raw_type(vertices[1]) ~= "table" then return false end
        local fields = #vertices[1]
        if fields ~= 5 and fields ~= 7 and fields ~= 8 and fields ~= 10 then return false end
        local ok,allowed,blend = pcall(polygon_target,o)
        if not ok or not allowed then return false end
        if allowed==true then
            local gfx=resolve("gfx",o)
            if not gfx or raw_type(gfx.dispatch_status)~="function" then return false end
        end
        if order=="camera" then
            if allowed==true or o.getoption("camera_mode")==0 then return false end
            blend=blend+8192
        elseif order~=nil and order~="stable" then return false end
        local by_face = raw_type(alpha) == "table"
        if not by_face and (raw_type(alpha)~="number" or not (alpha>=0 and alpha<=1)) then return false end
        local colored = fields == 7 or fields == 10
        local mode = colored and (arity == 4 and 10 or 11) or (arity == 4 and 9 or 12)
        local stride = colored and 7 or 6
        if n>=(arity==4 and fields==5 and 256 or 384) and fields<=7 and not by_face and allowed~=true then
            local compact=translated_faces(vertices,n,arity,fields,alpha)
            if compact and submit_polygon(o,mode,compact,o.w,o.h,allowed,blend,true) then return true end
        end
        -- Avoid growing and rehashing a half-million-element vertex array.
        local packed = tnew and tnew(n*stride,0) or {}
        local a,k=alpha,0
        for i = 1,n do
            local v = vertices[i]
            if raw_type(v) ~= "table" or #v ~= fields then return false end
            -- Flat Script2 has no directional lighting. Validate the normal
            -- even though it cannot affect a non-camera projection.
            if fields>7 then
                for j=fields-2,fields do
                    local x=v[j]
                    if raw_type(x)~="number" or not (x>=-1e6 and x<=1e6) then return false end
                end
            end
            if by_face and (i-1)%arity==0 then
                a=alpha[math_floor((i-1)/arity)+1]
                if raw_type(a)~="number" or not (a>=0 and a<=1) then return false end
            end
            packed[k+1],packed[k+2],packed[k+3]=v[1],v[2],v[3]
            if colored then
                -- Keep a single inner loop for LuaJIT. The vertex shader
                -- premultiplies this straight RGB before interpolation.
                local r,g,b,va=v[4],v[5],v[6],v[7]
                if raw_type(va)~="number" or raw_type(r)~="number" or raw_type(g)~="number"
                    or raw_type(b)~="number" or not (va>=0 and va<=1 and r>=0 and r<=1
                    and g>=0 and g<=1 and b>=0 and b<=1) then return false end
                packed[k+4],packed[k+5],packed[k+6],packed[k+7]=r,g,b,va*a
            else
                packed[k+4],packed[k+5],packed[k+6]=v[4],v[5],a
            end
            k=k+stride
        end
        return submit_polygon(o,mode,packed,o.w,o.h,allowed,blend)
    end

    function render.drawpoly(o,vertices,arity,alpha,order)
        o = B.unbind(o)
        if not render.sprites(o,vertices,alpha,arity,order) then return o.drawpoly(vertices,arity,alpha) end
    end

    -- Local Script2 facade.
    -- Binding is local to the caller. No host callbacks, globals or
    -- metatables are replaced. Never retain a project in the proxy cache.
    local proxies = setmt({}, {__mode="kv"})
    function B.unbind(host)
        return originals[host] or host
    end

    -- Batched legacy rows use pixel UVs. Single draws stay with Script2.
    local function try_pixel_quads(o,rows,alpha)
        local count=#rows
        if count<2 or count>4096 or raw_type(alpha)~="number" or not (alpha>=0 and alpha<=1) then return false end
        local ok,allowed,blend=pcall(polygon_target,o)
        if not ok or not allowed then return false end
        local w,h=o.w,o.h
        if raw_type(w)~="number" or raw_type(h)~="number" or not (w>0 and h>0) then return false end
        local gfx=resolve("gfx",o)
        if not gfx or raw_type(gfx.dispatch_status)~="function" then return false end
        local packed={}
        local fields=#rows[1]
        local colored=fields==28 or fields==40
        local stride=colored and 7 or 6
        for i=1,count do
            local row=rows[i]
            if raw_type(row)~="table" or #row~=fields then return false end
            if fields>28 then
                for j=fields-11,fields do
                    local x=row[j]
                    if raw_type(x)~="number" or not (x>=-1e6 and x<=1e6) then return false end
                end
            end
            for j=0,3 do
                local k,t=((i-1)*4+j)*stride,j*3
                packed[k+1],packed[k+2],packed[k+3]=row[t+1],row[t+2],row[t+3]
                if colored then
                    local c=13+j*4
                    for q=c,c+3 do
                        local a=row[q]
                        if raw_type(a)~="number" or not (a>=0 and a<=1) then return false end
                    end
                    packed[k+4],packed[k+5],packed[k+6],packed[k+7]=row[c],row[c+1],row[c+2],row[c+3]*alpha
                else
                    local u,v=row[13+j*2],row[14+j*2]
                    if raw_type(u)~="number" or raw_type(v)~="number" or not (u>=0 and u<=w and v>=0 and v<=h) then return false end
                    packed[k+4],packed[k+5],packed[k+6]=u/w,v/h,alpha
                end
            end
        end
        return submit_polygon(o,colored and 10 or 9,packed,w,h,allowed,blend)
    end
    local function bound_poly(host,...)
        local n=select("#",...)
        local vertices,arity,alpha=...
        if raw_type(vertices)=="table" and n<=3 then
            local width=raw_type(vertices[1])=="table" and #vertices[1]
            if n<=2 and (width==20 or width==28 or width==32 or width==40) then
                if try_pixel_quads(host,vertices,n==1 and 1 or arity) then return end
            elseif n==1 or arity==3 or arity==4 then
                if render.sprites(host,vertices,n<3 and 1 or alpha,n==1 and 4 or arity) then return end
            end
        end
        return host.drawpoly(...)
    end
    -- Pixel/compute passes are opt-in via render.*. No forwarding closure
    -- for single draws, built-ins, or the host's standalone shader calls.
    local routes={drawpoly=bound_poly,setoption=bound_option}
    function B.bind(host)
        if raw_type(host)~="table" and raw_type(host)~="userdata" then return host end
        if originals[host] then return host end
        local proxy=proxies[host]
        if proxy then return proxy end
        local methods={}
        proxy=setmt({},{
            __index=function(_,key)
                local method=methods[key]
                if method then return method end
                local route=routes[key]
                local value=host[key]
                if not route or raw_type(value)~="function" then return value end
                method=function(...) return route(host,...) end
                methods[key]=method
                return method
            end,
            __newindex=host,
            __metatable=false
        })
        originals[proxy],proxies[host]=host,proxy
        return proxy
    end

    -- Track only the clock. Frame images are never retained by Lua across renders.
    local mosh_clock, mosh_keys = {}, 0
    local function mosh_copy(o,dst,src)
        local ok,done=pcall(o.copybuffer,dst,src)
        return ok and done~=false
    end

    local function mosh_send(o,sc,req)
        if not sc or raw_type(sc.prepare_retime_mosh)~="function" then return false end
        local start=render.begin(o)
        local ok,tok=pcall(sc.prepare_retime_mosh,B.native_params(req))
        if not ok or raw_type(tok)~="number" or tok<=0 then return false end
        local called,done=pcall(render.submit,o,"compkit",sc,tok,start)
        return called and done
    end

    -- A seek has no predecessor in CompKit. Use the media's playback track,
    -- not the composition clock, so cuts and speed changes keep their timing.
    local function mosh_predecessor(o,frame,w,h,cache)
        if frame<=0 or not o.load or not o.getvalue then return false end
        local file=o.getvalue("動画ファイル","ファイル")
        if raw_type(file)~="string" or file=="" then return false end
        local fps=tonumber(o.framerate) or 0
        if fps<=0 then return false end
        local t=math_max(0,(tonumber(o.time) or frame/fps)-1/fps)
        local pos=tonumber(o.getvalue("動画ファイル","再生位置",t,0))
        if not pos or not (pos>=0 and pos<1e8) then return false end
        local loaded=o.load("movie",file,pos)
        if not loaded or o.w~=w or o.h~=h then return false end
        return mosh_copy(o,cache,"object")
    end

    function render.datamosh(o,req,shader)
        local gain,refresh=req.advect_scale,req.refresh_rate
        local bypass=req.reset_mosh==true or req.reset_mosh==1 or gain<=0 or refresh>=1
        local frame=math_max(0,math_floor(tonumber(o.frame) or (o.time or 0)*(o.framerate or 30)+.5))
        local key=req.instance_id or 0
        local w,h=o.w,o.h
        req.frame_plus_one,req.mosh_duration=frame+1,tonumber(o.totalframe) or 0
        local swap=req.mode==1 and req.motion_profile==75
        local clean,prev,out="cache:aul2_mosh_source","cache:aul2_mosh_prev","cache:aul2_mosh_render"
        if not mosh_copy(o,clean,"object") then return false end
        local function restore() return mosh_copy(o,"object",clean) end
        if swap and (req.donor_layer or 0)>0 then
            local ok,found=pcall(B.external_map,o,req.donor_layer,"cache:aul2_mosh_donor")
            if not ok or not found then
                req.donor_layer=-1
                restore()
            end
        end
        local sc=render.module(o,"compkit")
        local last=mosh_clock[key]
        local gap=not last or last.mode~=req.mode or last.w~=w or last.h~=h or last.swap~=swap or
                  (frame~=last.frame and frame~=last.frame+1)
        local seeded=false
        if not bypass and not swap and gap and frame>0 and o.getvalue and o.load then
            local ok,ready=pcall(mosh_predecessor,o,frame,w,h,prev)
            if ok and ready then
                seeded=true
                -- Prime only the private canvas. Never apply the full effect twice.
                if sc then
                    local seed={mode=req.mode,frame_plus_one=frame,instance_id=key,
                                motion_profile=req.motion_profile,reset_mosh=1,advect_scale=gain}
                    mosh_send(o,sc,seed)
                end
            end
            if not restore() then return false end
        end
        if bypass then req.reset_mosh=1 end
        local submitted=mosh_send(o,sc,req)
        if not submitted or o.w~=w or o.h~=h then
            submitted=false
            if not restore() then return false end
        end
        if not last then
            if mosh_keys>=128 then mosh_clock,mosh_keys={},0 end
            mosh_keys=mosh_keys+1
        end
        if submitted then
            mosh_clock[key]={frame=frame,mode=req.mode,w=w,h=h,swap=swap}
        else mosh_clock[key]=nil end
        if bypass then restore(); return submitted end
        if raw_type(o.pixelshader)~="function" then return submitted end
        -- Keep both input textures distinct from the destination. A failed
        -- shader or missing prediction must never replace the host with black.
        local predictor=submitted and "object" or (seeded and prev or clean)
        if not mosh_copy(o,out,clean) then return submitted end
        local method=req.mode
        if method==1 and not submitted then method=3 end
        local ok,done=pcall(B.render.pixel,o,shader,out,{predictor,clean},{
            w,h,frame%65536,method,gain,refresh,req.block_size,req.motion_thresh,
            req.motion_profile or 0,req.pan_x or 0,req.pan_y or 0,req.angle or 0,
            req.zoom or 0,req.center_x or 0,req.center_y or 0,req.mosh_mix or 1
        },"copy","clamp")
        if not ok or done==false or not mosh_copy(o,"object",out) then
            B.last_dispatch_error={module="CompKit",status="mosh_shader",detail=done}
            if not submitted then restore() end
            return submitted
        end
        return true
    end

    function render.look(host, path, strength, preset)
        if preset == 0 and (raw_type(path) ~= "string" or path == "") then return false end
        local mod = resolve("colorio", host)
        if not mod or not mod.prepare_aces_grade or not host.effect then return false end
        if look_provider ~= mod then
            local ok, caps = pcall(mod.get_capabilities)
            if not ok or raw_type(caps) ~= "table" then return false end
            look_provider, look_supported = mod, caps.has_direct_look == 1
        end
        if not look_supported then return false end
        local start = render.begin(host)
        local ok, token = pcall(mod.prepare_aces_grade, preset == 0 and path or "", strength, preset)
        return ok and render.submit(host, "colorio", mod, token, start)
    end

    function B.core() return resolve("core") end
    B.native = B.core
    function B.gpu_native() return resolve("gfx") end
    function B.audio_native()
        return render.module(obj, "audio")
    end

    function B.reset_core_probe()
        _caps_probed = false
        _caps_mod_fn = nil
        clear_plugin_cache()
    end

    function B.caps(refresh)
        if refresh == true then B.reset_core_probe() end
        sync_mod_fn(current_obj_module())
        if not _caps_probed then
            for i = 1, #CAPS_SPEC do
                local key = CAPS_SPEC[i].key
                _caps_map[key] = resolve(key) ~= nil
            end
            _caps_probed = true
        end
        return _caps_map
    end

    function B.has_plugin(name)
        return raw_type(name) == "string" and name ~= "" and resolve(name) ~= nil
    end

    -- Bind the provider once per action without capturing a module or an
    -- object's lifetime. Public overrides and audio alias priority stay live.
    provider_getters = {
        core = function() return B.core() end,
        gfx = function() return B.gpu_native() end,
        audio = function() return B.audio_native() end,
    }
    for i = 1, #CAPS_SPEC do
        local key = CAPS_SPEC[i].key
        if not provider_getters[key] then
            provider_getters[key] = function() return resolve(key) end
        end
    end
    resolve_bridge = function(key)
        local spec = KEY_TO_SPEC[key]
        if not spec then return nil end
        return provider_getters[spec.key]()
    end
end

-- Respect the returned count even when a host reuses a larger buffer.
-- Never edit host-owned samples or feed stale tail data into native MIR.
function B.read_audio_block(reader, kind, limit, source, normalize_pcm)
    local ok, n, rate, buf = pcall(reader, nil, source or "audiobuffer", kind, limit)
    if not ok or raw_type(buf) ~= "table" or raw_type(n) ~= "number" or
       not (n >= 1 and n < math.huge) then return false, 0 end
    n = math_min(math_floor(n), #buf, limit)
    if n == 0 then return false, 0 end
    if raw_type(rate) ~= "number" or not (rate > 0 and rate < math.huge) then rate = nil end
    if normalize_pcm and kind == "pcm" then
        local audio = n<=8192 and B.audio_native()
        if audio and raw_type(audio.frame_band_rms)=="function" then
            local done,rms,peak,pcm = pcall(audio.frame_band_rms,buf,rate or 48000,1,n,1)
            if done and raw_type(pcm)=="table" and #pcm==n then return true,n,rate,pcm,rms,peak end
        end
        local pcm, power, peak = {}, 0, 0
        for i = 1,n do
            local x = buf[i]
            local v = raw_type(x)=="number" and math_abs(x)<math_huge and x/32768 or 0
            pcm[i],power,peak = v,power+v*v,math_max(peak,math_abs(v))
        end
        return true,n,rate,pcm,math_sqrt(power/n),peak
    end
    local copy = n ~= #buf and {} or nil
    for i = 1, n do
        local x = buf[i]
        if raw_type(x) ~= "number" or x ~= x or math_abs(x) == math.huge then
            if not copy then
                copy = {}
                for j = 1, i-1 do copy[j] = buf[j] end
            end
            x = 0
        end
        if copy then copy[i] = x end
    end
    return true, n, rate, copy or buf
end

-- The native analyzer already computes CQT. Reference frames must not advance beat tracking.
function B.frame_mir(nat, handle, pcm, rate, dt, reference)
    local metrics
    if not reference and raw_type(nat.audio_analyze)=="function" then
        local ok,res,bins,chroma = pcall(nat.audio_analyze,handle,pcm,rate,dt,true)
        if ok and raw_type(res)=="table" then
            metrics = res
            if raw_type(bins)=="table" and #bins>=84 then return bins,chroma,res end
        end
    end
    local ok,bins,chroma = pcall(nat.audio_cqt,handle,pcm,rate)
    if ok then return bins,chroma,metrics end
    return nil,nil,metrics
end

function B.unit_pcm(buf, count)
    local out = {}
    for i = 1, count do out[i] = buf[i] / 32768.0 end
    return out
end

do
    -- Channel order matches ParticleFX read_history. Pack only animated tracks.
    local rad = math_pi / 180
    local channels = {
        {"p_speed", 1},
        {"p_accel", 1},
        {"p_dir", rad},
        {"p_spread", rad},
        {"p_life", 1},
        {"p_stagger", 1, "stagger"},
        {"p_burst", 1},
        {"g_radius", 1},
        {"g_x", 1},
        {"g_y", 1},
        {"g_depth", 1},
        {"g_wind", 1},
        {"g_grav", 1},
        {"g_drag", 1},
        {"g_vortex", rad},
        {"g_rad", 1},
        {"g_bounce", .01},
        {"g_friction", .01},
        {"g_turb", 1, "turbulence"},
        {"g_freq", 1, "turbulence"},
        {"g_attract", 1, "attract"},
        {"g_tx", 1, "attract"},
        {"g_ty", 1, "attract"},
        {"g_motion", .01, "sample"},
        {"g_sx", .01, "sample"},
        {"g_sy", .01, "sample"},
        {"g_threshold", .01, "sample"},
        {"g_lumaz", 1, "sample"},
        {"g_rate", 1, "rate"},
        {"pj_spd", .01},
        {"pj_life", .01},
        {"pj_alp", .01},
        {"pj_grav", .01},
        {"pj_wind", .01},
        {"g_alpha", .01},
        {"g_in", .01},
        {"g_out", .01},
    }
    local function get(fn, ...)
        local ok, result = pcall(fn,...)
        if ok then return result end
        return nil
    end

    function B.field_history(o, req, mode, fps, prewarm, freeze0, freeze1, now, turbulence, attract)
        if mode == 3 or req.collision_steps <= 0 or raw_type(o.getvalue) ~= "function" then return end
        local tick = math_floor(req.time * fps + .0001)
        if tick < 1 then return end
        local work = req.count * req.collision_steps
        local overlap = math_max(2,math_min(48,math_floor(12582912/work)))
        local phase = tick % (4*overlap)
        local sampled = req.source == 0
        local rows = sampled and math_max(1,math_min(11,math_floor(4194304/work)-1))
            or phase + (phase < overlap and 4*overlap or 0)
        rows = math_min(rows,tick)
        if rows < 1 then return end

        local enabled = {turbulence=turbulence==1,attract=attract==1,sample=sampled,
                         rate=req.rate>0,stagger=req.rate==0}
        local times, packed, path, track = {}, {rows}, "", 0
        local offset = (o.time or now) - now
        for k=1,rows do
            local t = (tick-k)/fps - prewarm
            if freeze1 > freeze0 + .0001 and t > freeze0 then t = t + freeze1-freeze0 end
            times[k] = math_max(0,t+offset)
        end
        if sampled and mode ~= 2 then
            local file = get(o.getvalue,"動画ファイル","ファイル")
            if raw_type(file) == "string" and #file > 0 then
                path = file
                track = math_max(0,(tonumber(get(o.getvalue,"動画ファイル","トラック")) or 1)-1)
                local loop = get(o.getvalue,"動画ファイル","ループ再生")
                req.history_loop = (loop==true or tonumber(loop)==1) and 1 or 0
                req.history_raw = mode==1 and 1 or 0
                packed[2] = 0
                for k=1,rows do
                    packed[k+2] = tonumber(get(o.getvalue,"動画ファイル","再生位置",times[k],0)) or -1
                end
            end
        end
        local sections = raw_type(o.getoption)=="function" and tonumber(get(o.getoption,"section_num")) or 1
        local function animated(name)
            if not o.getoption or get(o.getoption,"track_mode",name)~=0 then return true end
            if sections<=1 then return false end
            if sections>=rows then return true end
            local key = "track."..name
            local first = get(o.getvalue,key,0,0)
            for j=1,sections-1 do
                if get(o.getvalue,key,0,j)~=first then return true end
            end
            return false
        end
        for id=1,#channels do
            local c = channels[id]
            if (not c[3] or enabled[c[3]]) and animated(c[1]) then
                local key, pos = "track."..c[1], #packed+1
                packed[pos] = id
                local previous
                for k=1,rows do
                    local t = times[k]
                    local value = k>1 and t==times[k-1] and previous or tonumber(get(o.getvalue,key,t,0))
                    if not value or value~=value or math_abs(value)>1e8 then
                        for j=pos,pos+k-1 do packed[j]=nil end
                        break
                    end
                    packed[pos+k], previous = value*c[2], value
                end
            end
        end
        if #packed>1 then return packed,path,track end
    end
end

function B.soundregister(path, layer, frame, length)
    local am = B.audio_native()
    if am and raw_type(am.soundregister) == "function" then
        local ok, res = pcall(am.soundregister, path, layer, frame, length)
        if ok then return res end
    end
    return nil
end

function B.has_core()         return B.core() ~= nil end
function B.has_native()       return B.core() ~= nil end
function B.has_gpu_native()   return B.gpu_native() ~= nil end
function B.has_audio_native() return B.audio_native() ~= nil end
function B.has_shader()
    return raw_type(obj) == "table" and raw_type(obj.pixelshader) == "function"
end

-- ============================================================================
-- 3. Vec3, Quaternions, Dual Quaternions, Dual Numbers (AD)

local vec3_normalize, vec3_cross

do
    local function vec3_add(ax, ay, az, bx, by, bz) return ax + bx, ay + by, az + bz end
    local function vec3_sub(ax, ay, az, bx, by, bz) return ax - bx, ay - by, az - bz end
    local function vec3_scale(ax, ay, az, s) return ax * s, ay * s, az * s end
    local function vec3_dot(ax, ay, az, bx, by, bz) return ax * bx + ay * by + az * bz end
    vec3_cross = function(ax, ay, az, bx, by, bz)
        return ay * bz - az * by, az * bx - ax * bz, ax * by - ay * bx
    end
    local function vec3_len_sq(ax, ay, az) return ax * ax + ay * ay + az * az end
    local function vec3_len(ax, ay, az)
        local l2 = ax * ax + ay * ay + az * az
        return (l2 > 0.0) and math_sqrt(l2) or 0.0
    end
    vec3_normalize = function(ax, ay, az)
        local l2 = ax * ax + ay * ay + az * az
        if not (l2 > 1e-30) then return 0.0, 0.0, 0.0 end
        local inv = 1.0 / math_sqrt(l2)
        return ax * inv, ay * inv, az * inv
    end
    local function vec3_lerp(ax, ay, az, bx, by, bz, t)
        return ax + (bx - ax) * t, ay + (by - ay) * t, az + (bz - az) * t
    end
    local function vec3_reflect(ix, iy, iz, nx, ny, nz)
        local d2 = 2.0 * (ix * nx + iy * ny + iz * nz)
        return ix - d2 * nx, iy - d2 * ny, iz - d2 * nz
    end

    B.vec3_add       = vec3_add
    B.vec3_sub       = vec3_sub
    B.vec3_scale     = vec3_scale
    B.vec3_dot       = vec3_dot
    B.vec3_cross     = vec3_cross
    B.vec3_len_sq    = vec3_len_sq
    B.vec3_len       = vec3_len
    B.vec3_normalize = vec3_normalize
    B.vec3_lerp      = vec3_lerp
    B.vec3_reflect   = vec3_reflect

    local function quat_identity() return 1.0, 0.0, 0.0, 0.0 end
    local function quat_normalize(w, x, y, z)
        local n2 = w * w + x * x + y * y + z * z
        if not (n2 > 1e-30) then return 1.0, 0.0, 0.0, 0.0 end
        local inv = 1.0 / math_sqrt(n2)
        return w * inv, x * inv, y * inv, z * inv
    end
    local function quat_conj(w, x, y, z) return w, -x, -y, -z end
    local function quat_mul(w1, x1, y1, z1, w2, x2, y2, z2)
        return
            w1 * w2 - x1 * x2 - y1 * y2 - z1 * z2,
            w1 * x2 + x1 * w2 + y1 * z2 - z1 * y2,
            w1 * y2 - x1 * z2 + y1 * w2 + z1 * x2,
            w1 * z2 + x1 * y2 - y1 * x2 + z1 * w2
    end
    local function quat_from_euler_zyx(rx, ry, rz)
        local hx, hy, hz = rx * 0.5, ry * 0.5, rz * 0.5
        local cx, sx = math_cos(hx), math_sin(hx)
        local cy, sy = math_cos(hy), math_sin(hy)
        local cz, sz = math_cos(hz), math_sin(hz)
        return
            cx * cy * cz - sx * sy * sz,
            cx * sy * sz + sx * cy * cz,
            cx * sy * cz - sx * cy * sz,
            cx * cy * sz + sx * sy * cz
    end
    local function quat_from_euler_zyx_deg(rx_deg, ry_deg, rz_deg)
        return quat_from_euler_zyx(rx_deg * DEG2RAD, ry_deg * DEG2RAD, rz_deg * DEG2RAD)
    end
    local function quat_to_euler_zyx(w, x, y, z)
        local n2 = w * w + x * x + y * y + z * z
        if n2 > 1e-30 and math_abs(n2 - 1.0) > 1e-12 then
            local inv = 1.0 / math_sqrt(n2)
            w, x, y, z = w * inv, x * inv, y * inv, z * inv
        end
        local r13 = 2.0 * (x * z + w * y)
        if r13 >= 1.0 - 1e-7 then
            local r21 = 2.0 * (x * y + w * z)
            local r22 = 1.0 - 2.0 * (x * x + z * z)
            return math_atan2(r21, r22), HALF_PI, 0.0
        elseif r13 <= -1.0 + 1e-7 then
            local r21 = 2.0 * (x * y + w * z)
            local r22 = 1.0 - 2.0 * (x * x + z * z)
            return math_atan2(-r21, r22), -HALF_PI, 0.0
        end
        local ry = math_asin(clamp(r13, -1.0, 1.0))
        local r12 = 2.0 * (x * y - w * z)
        local r11 = 1.0 - 2.0 * (y * y + z * z)
        local r23 = 2.0 * (y * z - w * x)
        local r33 = 1.0 - 2.0 * (x * x + y * y)
        return math_atan2(-r23, r33), ry, math_atan2(-r12, r11)
    end
    local function quat_to_euler_zyx_deg(w, x, y, z)
        local rx, ry, rz = quat_to_euler_zyx(w, x, y, z)
        return rx * RAD2DEG, ry * RAD2DEG, rz * RAD2DEG
    end
    local function quat_from_axis_angle(ax, ay, az, rad)
        local l2 = ax * ax + ay * ay + az * az
        if not (l2 > 1e-30) then return 1.0, 0.0, 0.0, 0.0 end
        local inv = 1.0 / math_sqrt(l2)
        local h = rad * 0.5
        local s = math_sin(h) * inv
        return math_cos(h), ax * s, ay * s, az * s
    end
    local function quat_rotate(w, qx, qy, qz, vx, vy, vz)
        local tx = 2.0 * (qy * vz - qz * vy)
        local ty = 2.0 * (qz * vx - qx * vz)
        local tz = 2.0 * (qx * vy - qy * vx)
        return
            vx + w * tx + (qy * tz - qz * ty),
            vy + w * ty + (qz * tx - qx * tz),
            vz + w * tz + (qx * ty - qy * tx)
    end
    local function quat_slerp(w1, x1, y1, z1, w2, x2, y2, z2, t)
        local dot = w1 * w2 + x1 * x2 + y1 * y2 + z1 * z2
        if dot < 0.0 then
            w2, x2, y2, z2 = -w2, -x2, -y2, -z2
            dot = -dot
        end
        if dot > 0.9995 then
            return quat_normalize(w1 + (w2 - w1) * t, x1 + (x2 - x1) * t, y1 + (y2 - y1) * t, z1 + (z2 - z1) * t)
        end
        local theta0 = math_acos(clamp(dot, -1.0, 1.0))
        local sin_theta0 = math_sin(theta0)
        if sin_theta0 <= 1e-12 then return w1, x1, y1, z1 end
        local theta = theta0 * t
        local s0 = math_sin(theta0 - theta) / sin_theta0
        local s1 = math_sin(theta) / sin_theta0
        return s0 * w1 + s1 * w2, s0 * x1 + s1 * x2, s0 * y1 + s1 * y2, s0 * z1 + s1 * z2
    end
    local function quat_shortest_arc(ax, ay, az, bx, by, bz)
        ax, ay, az = vec3_normalize(ax, ay, az)
        bx, by, bz = vec3_normalize(bx, by, bz)
        local d = ax * bx + ay * by + az * bz
        if d < -0.999999 then
            local ox, oy, oz
            if math_abs(ax) < 0.9 then
                ox, oy, oz = vec3_cross(ax, ay, az, 1.0, 0.0, 0.0)
            else
                ox, oy, oz = vec3_cross(ax, ay, az, 0.0, 1.0, 0.0)
            end
            ox, oy, oz = vec3_normalize(ox, oy, oz)
            return 0.0, ox, oy, oz
        end
        local cx, cy, cz = vec3_cross(ax, ay, az, bx, by, bz)
        return quat_normalize(1.0 + d, cx, cy, cz)
    end
    local function rodrigues_rotate(vx, vy, vz, nx, ny, nz, rad)
        local l2 = nx * nx + ny * ny + nz * nz
        if not (l2 > 1e-30) then return vx, vy, vz end
        local inv = 1.0 / math_sqrt(l2)
        nx, ny, nz = nx * inv, ny * inv, nz * inv
        local c, s = math_cos(rad), math_sin(rad)
        local omc_dot = (1.0 - c) * (nx * vx + ny * vy + nz * vz)
        return
            vx * c + (ny * vz - nz * vy) * s + nx * omc_dot,
            vy * c + (nz * vx - nx * vz) * s + ny * omc_dot,
            vz * c + (nx * vy - ny * vx) * s + nz * omc_dot
    end

    B.quat_identity          = quat_identity
    B.quat_normalize         = quat_normalize
    B.quat_conj              = quat_conj
    B.quat_mul               = quat_mul
    B.quat_from_euler_zyx    = quat_from_euler_zyx
    B.quat_from_euler_zyx_rad= quat_from_euler_zyx
    B.quat_from_euler_zyx_deg= quat_from_euler_zyx_deg
    B.quat_to_euler_zyx      = quat_to_euler_zyx
    B.quat_to_euler_zyx_rad  = quat_to_euler_zyx
    B.quat_to_euler_zyx_deg  = quat_to_euler_zyx_deg
    B.quat_from_axis_angle   = quat_from_axis_angle
    B.quat_rotate            = quat_rotate
    B.quat_slerp             = quat_slerp
    B.quat_shortest_arc      = quat_shortest_arc
    B.rodrigues_rotate       = rodrigues_rotate

    -- Object-oriented Quat, DualQuat, Dual AD wrappers
    local Quat = {}
    Quat.__index = Quat
    function B.quat(w, x, y, z)
        return setmt({ w = w or 1.0, x = x or 0.0, y = y or 0.0, z = z or 0.0 }, Quat)
    end
    function Quat.from_axis_angle(ax, ay, az, rad)
        local w, x, y, z = quat_from_axis_angle(ax, ay, az, rad)
        return B.quat(w, x, y, z)
    end
    function Quat.from_euler(rx, ry, rz)
        local cx, sx = math_cos(rx * 0.5), math_sin(rx * 0.5)
        local cy, sy = math_cos(ry * 0.5), math_sin(ry * 0.5)
        local cz, sz = math_cos(rz * 0.5), math_sin(rz * 0.5)
        return B.quat(
            cx * cy * cz + sx * sy * sz,
            sx * cy * cz - cx * sy * sz,
            cx * sy * cz + sx * cy * sz,
            cx * cy * sz - sx * sy * cz
        )
    end
    function Quat:norm()
        return math_sqrt(self.w * self.w + self.x * self.x + self.y * self.y + self.z * self.z)
    end
    function Quat:normalize()
        local w, x, y, z = quat_normalize(self.w, self.x, self.y, self.z)
        return B.quat(w, x, y, z)
    end
    function Quat:conj() return B.quat(self.w, -self.x, -self.y, -self.z) end
    function Quat.__mul(a, b)
        if raw_type(b) == "number" then
            return B.quat(a.w * b, a.x * b, a.y * b, a.z * b)
        end
        local w, x, y, z = quat_mul(a.w, a.x, a.y, a.z, b.w, b.x, b.y, b.z)
        return B.quat(w, x, y, z)
    end
    function Quat:rotate_vec(vx, vy, vz)
        return quat_rotate(self.w, self.x, self.y, self.z, vx, vy, vz)
    end
    function Quat.slerp(a, b, t)
        local w, x, y, z = quat_slerp(a.w, a.x, a.y, a.z, b.w, b.x, b.y, b.z, t)
        return B.quat(w, x, y, z)
    end
    function Quat:log()
        local vlen = math_sqrt(self.x * self.x + self.y * self.y + self.z * self.z)
        if vlen < 1e-12 then return B.quat(0.0, 0.0, 0.0, 0.0) end
        local th = math_atan2(vlen, self.w) / vlen
        return B.quat(0.0, self.x * th, self.y * th, self.z * th)
    end
    function Quat:exp()
        local vlen = math_sqrt(self.x * self.x + self.y * self.y + self.z * self.z)
        if vlen < 1e-12 then return B.quat(1.0, 0.0, 0.0, 0.0) end
        local s = math_sin(vlen) / vlen
        return B.quat(math_cos(vlen), self.x * s, self.y * s, self.z * s)
    end
    B.Quat = Quat

    local DualQuat = {}
    DualQuat.__index = DualQuat
    function B.dual_quat(qr, qd)
        return setmt({ r = qr or B.quat(1, 0, 0, 0), d = qd or B.quat(0, 0, 0, 0) }, DualQuat)
    end
    function DualQuat.from_rt(qr, tx, ty, tz)
        qr = qr:normalize()
        local qd = B.quat(
            -0.5 * (tx * qr.x + ty * qr.y + tz * qr.z),
             0.5 * (tx * qr.w + ty * qr.z - tz * qr.y),
             0.5 * (-tx * qr.z + ty * qr.w + tz * qr.x),
             0.5 * (tx * qr.y - ty * qr.x + tz * qr.w)
        )
        return B.dual_quat(qr, qd)
    end
    function DualQuat:normalize()
        local r, d = self.r, self.d
        local n = r:norm()
        if not (n > 1e-12) then return B.dual_quat(B.quat(1, 0, 0, 0), B.quat(0, 0, 0, 0)) end
        local inv = 1.0 / n
        local rn = B.quat(r.w * inv, r.x * inv, r.y * inv, r.z * inv)
        local dn = B.quat(d.w * inv, d.x * inv, d.y * inv, d.z * inv)
        local dot_rd = rn.w * dn.w + rn.x * dn.x + rn.y * dn.y + rn.z * dn.z
        dn.w = dn.w - rn.w * dot_rd
        dn.x = dn.x - rn.x * dot_rd
        dn.y = dn.y - rn.y * dot_rd
        dn.z = dn.z - rn.z * dot_rd
        return B.dual_quat(rn, dn)
    end
    function DualQuat:translation()
        local r, d = self.r, self.d
        return
            2.0 * (-d.w * r.x + d.x * r.w - d.y * r.z + d.z * r.y),
            2.0 * (-d.w * r.y + d.x * r.z + d.y * r.w - d.z * r.x),
            2.0 * (-d.w * r.z - d.x * r.y + d.y * r.x + d.z * r.w)
    end
    function DualQuat:transform_point(px, py, pz)
        local rx, ry, rz = self.r:rotate_vec(px, py, pz)
        local tx, ty, tz = self:translation()
        return rx + tx, ry + ty, rz + tz
    end
    function DualQuat.blend(dqs, weights)
        local rw, rx, ry, rz, dw, dx, dy, dz = 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0
        local ref = dqs[1].r
        for i = 1, #dqs do
            local dq = dqs[i]
            local w = weights[i] or 0.0
            local r, d = dq.r, dq.d
            if (r.w * ref.w + r.x * ref.x + r.y * ref.y + r.z * ref.z) < 0.0 then w = -w end
            rw = rw + r.w * w; rx = rx + r.x * w; ry = ry + r.y * w; rz = rz + r.z * w
            dw = dw + d.w * w; dx = dx + d.x * w; dy = dy + d.y * w; dz = dz + d.z * w
        end
        return B.dual_quat(B.quat(rw, rx, ry, rz), B.quat(dw, dx, dy, dz)):normalize()
    end
    function DualQuat.sclerp(a, b, t, legacy)
        if legacy ~= true and legacy ~= 1 then
            local function motor(q)
                local r, d = q.r, q.d
                return B.pga.normalize(B.pga.new(r.w, -r.x, -r.y, -r.z, -d.x, -d.y, -d.z, -d.w))
            end
            local m = B.pga.sclerp(motor(a), motor(b), t)
            return B.dual_quat(B.quat(m.s, -m.e23, -m.e31, -m.e12), B.quat(-m.e0123, -m.e01, -m.e02, -m.e03))
        end
        local r = Quat.slerp(a.r, b.r, t)
        local ax, ay, az = a:translation()
        local bx, by, bz = b:translation()
        return DualQuat.from_rt(r, lerp(ax, bx, t), lerp(ay, by, t), lerp(az, bz, t))
    end
    B.DualQuat = DualQuat

    local Dual = {}
    Dual.__index = Dual
    local function to_dual(x)
        if raw_type(x) == "table" and x._is_dual then return x.v, x.d end
        return x, 0.0
    end
    function B.dual(v, d)
        return setmt({ v = v or 0.0, d = d or 0.0, _is_dual = true }, Dual)
    end
    function Dual.__add(a, b) local av, ad = to_dual(a); local bv, bd = to_dual(b); return B.dual(av + bv, ad + bd) end
    function Dual.__sub(a, b) local av, ad = to_dual(a); local bv, bd = to_dual(b); return B.dual(av - bv, ad - bd) end
    function Dual.__unm(a) return B.dual(-a.v, -a.d) end
    function Dual.__mul(a, b) local av, ad = to_dual(a); local bv, bd = to_dual(b); return B.dual(av * bv, ad * bv + av * bd) end
    function Dual.__div(a, b)
        local av, ad = to_dual(a); local bv, bd = to_dual(b)
        return B.dual(av / bv, (ad * bv - av * bd) / (bv * bv))
    end
    function Dual.__pow(a, b)
        local av, ad = to_dual(a); local bv, bd = to_dual(b)
        local p = av ^ bv
        local d = (bd == 0.0) and (bv * (av ^ (bv - 1.0)) * ad)
                              or (p * (bd * math_log(max_safe(av, 1e-12)) + bv * ad / max_safe(av, 1e-12)))
        return B.dual(p, d)
    end
    function Dual.sin(a) return B.dual(math_sin(a.v), a.d * math_cos(a.v)) end
    function Dual.cos(a) return B.dual(math_cos(a.v), -a.d * math_sin(a.v)) end
    function Dual.tan(a) local c = math_cos(a.v); return B.dual(math_tan(a.v), a.d / (c * c)) end
    function Dual.exp(a) local e = math_exp(a.v); return B.dual(e, a.d * e) end
    function Dual.log(a) return B.dual(math_log(a.v), a.d / a.v) end
    function Dual.sqrt(a) local s = math_sqrt(max_safe(a.v, 0.0)); return B.dual(s, a.d / max_safe(2.0 * s, 1e-12)) end
    function Dual.abs(a) return B.dual(math_abs(a.v), (a.v >= 0.0) and a.d or -a.d) end
    function Dual.smoothstep(a)
        local t = saturate(a.v)
        if a.v <= 0.0 or a.v >= 1.0 then return B.dual(t, 0.0) end
        return B.dual(t * t * (3.0 - 2.0 * t), 6.0 * t * (1.0 - t) * a.d)
    end
    B.Dual = Dual
end

-- ============================================================================
-- 5. Color Spaces, Perceptual Metrics & Tone Mapping (Single Canonical Source)

do
    local function srgb_ch_to_lin(c)
        if not (c > 0.0) then return 0.0 end
        if c <= 0.04045 then return c / 12.92 end
        return ((c + 0.055) / 1.055) ^ 2.4
    end

    local function lin_ch_to_srgb(c)
        if not (c > 0.0) then return 0.0 end
        if c <= 0.0031308 then return c * 12.92 end
        return 1.055 * (c ^ INV_24) - 0.055
    end

    -- Supports both 1-arg scalar (c) and 3-arg triple (r, g, b)
    function B.srgb_to_linear(r, g, b)
        if g == nil then return srgb_ch_to_lin(r) end
        return srgb_ch_to_lin(r), srgb_ch_to_lin(g), srgb_ch_to_lin(b)
    end

    function B.linear_to_srgb(r, g, b)
        if g == nil then return lin_ch_to_srgb(r) end
        return lin_ch_to_srgb(r), lin_ch_to_srgb(g), lin_ch_to_srgb(b)
    end

    local function linear_rgb_to_oklab(lr, lg, lb)
        local l_ = cbrt(0.4122214708 * lr + 0.5363325363 * lg + 0.0514459929 * lb)
        local m_ = cbrt(0.2119034982 * lr + 0.6806995451 * lg + 0.1073969566 * lb)
        local s_ = cbrt(0.0883024619 * lr + 0.2817188376 * lg + 0.6299787005 * lb)
        return
            0.2104542553 * l_ + 0.7936177850 * m_ - 0.0040720468 * s_,
            1.9779984951 * l_ - 2.4285922050 * m_ + 0.4505937099 * s_,
            0.0259040371 * l_ + 0.7827717662 * m_ - 0.8086757660 * s_
    end
    B.linear_rgb_to_oklab = linear_rgb_to_oklab

    local function oklab_to_linear_rgb(L, a, b)
        local l_ = L + 0.3963377774 * a + 0.2158037573 * b
        local m_ = L - 0.1055613458 * a - 0.0638541728 * b
        local s_ = L - 0.0894841775 * a - 1.2914855480 * b
        local l, m, s = l_ * l_ * l_, m_ * m_ * m_, s_ * s_ * s_
        return
             4.0767416621 * l - 3.3077115913 * m + 0.2309699292 * s,
            -1.2684380046 * l + 2.6097574011 * m - 0.3413193965 * s,
            -0.0041960863 * l - 0.7034186147 * m + 1.7076147010 * s
    end
    B.oklab_to_linear_rgb = oklab_to_linear_rgb

    local function rgb_to_oklab(r, g, b)
        return linear_rgb_to_oklab(srgb_ch_to_lin(r), srgb_ch_to_lin(g), srgb_ch_to_lin(b))
    end
    B.rgb_to_oklab = rgb_to_oklab

    local function oklab_to_rgb(L, a, b)
        local lr, lg, lb = oklab_to_linear_rgb(L, a, b)
        return saturate(lin_ch_to_srgb(lr)), saturate(lin_ch_to_srgb(lg)), saturate(lin_ch_to_srgb(lb))
    end
    B.oklab_to_rgb = oklab_to_rgb

    function B.rgb_to_oklch(r, g, b)
        local L, a, bk = rgb_to_oklab(r, g, b)
        local C = math_sqrt(a * a + bk * bk)
        local h = math_atan2(bk, a)
        if h < 0.0 then h = h + TWO_PI end
        return L, C, h
    end

    function B.oklch_to_rgb(L, C, h)
        return oklab_to_rgb(L, C * math_cos(h), C * math_sin(h))
    end

    local function oklab_lerp(r1, g1, b1, r2, g2, b2, t)
        local L1, a1, bk1 = rgb_to_oklab(r1, g1, b1)
        local L2, a2, bk2 = rgb_to_oklab(r2, g2, b2)
        return oklab_to_rgb(L1 + (L2 - L1) * t, a1 + (a2 - a1) * t, bk1 + (bk2 - bk1) * t)
    end
    B.oklab_lerp = oklab_lerp
    B.lerp_oklab = oklab_lerp

    function B.oklab_delta_e(r1, g1, b1, r2, g2, b2)
        local L1, a1, bk1 = rgb_to_oklab(r1, g1, b1)
        local L2, a2, bk2 = rgb_to_oklab(r2, g2, b2)
        local dL, da, db = L1 - L2, a1 - a2, bk1 - bk2
        return math_sqrt(dL * dL + da * da + db * db)
    end

    local JZ_B, JZ_G = 1.15, 0.66
    local JZ_C1, JZ_C2, JZ_C3 = 3424.0 / 4096.0, 2413.0 / 128.0, 2392.0 / 128.0
    local JZ_N, JZ_P = 2610.0 / 16384.0, 1.7 * 2523.0 / 32.0
    local JZ_D, JZ_D0 = -0.56, 1.6295499532821566e-11

    local function jz_pq_fwd(u)
        local un = max_safe(u / 10000.0, 0.0) ^ JZ_N
        return ((JZ_C1 + JZ_C2 * un) / (1.0 + JZ_C3 * un)) ^ JZ_P
    end
    local function jz_pq_inv(u)
        local up = max_safe(u, 0.0) ^ (1.0 / JZ_P)
        local num = max_safe(JZ_C1 - up, -1e9)
        local den = JZ_C3 * up - JZ_C2
        if den == 0.0 then return 0.0 end
        local r = num / den
        if r <= 0.0 then return 0.0 end
        return 10000.0 * (r ^ (1.0 / JZ_N))
    end

    function B.rgb_to_jzazbz(r, g, b, ref_nits)
        local nits = ref_nits or 203.0
        local rl, gl, bl = srgb_ch_to_lin(r) * nits, srgb_ch_to_lin(g) * nits, srgb_ch_to_lin(b) * nits
        local X = 0.41239080 * rl + 0.35758434 * gl + 0.18048079 * bl
        local Y = 0.21263901 * rl + 0.71516868 * gl + 0.07219232 * bl
        local Z = 0.01933082 * rl + 0.11919478 * gl + 0.95053215 * bl
        local Xp = JZ_B * X - (JZ_B - 1.0) * Z
        local Yp = JZ_G * Y - (JZ_G - 1.0) * X
        local Lp = jz_pq_fwd( 0.41478972 * Xp + 0.57999900 * Yp + 0.01464800 * Z)
        local Mp = jz_pq_fwd(-0.20151000 * Xp + 1.12064900 * Yp + 0.05310080 * Z)
        local Sp = jz_pq_fwd(-0.01660080 * Xp + 0.26480000 * Yp + 0.66847990 * Z)
        local Iz = 0.5 * (Lp + Mp)
        local az = 3.524000 * Lp - 4.066708 * Mp + 0.542708 * Sp
        local bz = 0.199076 * Lp + 1.096799 * Mp - 1.295875 * Sp
        local Jz = ((1.0 + JZ_D) * Iz) / (1.0 + JZ_D * Iz) - JZ_D0
        return Jz, az, bz
    end

    function B.jzazbz_to_rgb(Jz, az, bz, ref_nits)
        local nits = ref_nits or 203.0
        local Jzd = Jz + JZ_D0
        local Iz = Jzd / (1.0 + JZ_D - JZ_D * Jzd)
        local Lp = Iz + 0.1386050432715393 * az + 0.0580473161561189 * bz
        local Mp = Iz - 0.1386050432715393 * az - 0.0580473161561189 * bz
        local Sp = Iz - 0.0960192420263190 * az - 0.8118918960560390 * bz
        local L, M, S = jz_pq_inv(Lp), jz_pq_inv(Mp), jz_pq_inv(Sp)
        local Xp =  1.9242264357876067 * L - 1.0047923125953657 * M + 0.0376514040306180 * S
        local Yp =  0.3503167620949991 * L + 0.7264811939316552 * M - 0.0653844229480850 * S
        local Z  = -0.0909828109828475 * L - 0.3127282905230739 * M + 1.5227665613052603 * S
        local X = (Xp + (JZ_B - 1.0) * Z) / JZ_B
        local Y = (Yp + (JZ_G - 1.0) * X) / JZ_G
        local rl = ( 3.240969956886719 * X - 1.5373831848246124 * Y - 0.4986107617124822 * Z) / nits
        local gl = (-0.9692436579718211 * X + 1.8759675106107703 * Y + 0.04155505340627138 * Z) / nits
        local bl = ( 0.05563007807401523 * X - 0.20397695869364033 * Y + 1.0569715179397963 * Z) / nits
        return saturate(lin_ch_to_srgb(rl)), saturate(lin_ch_to_srgb(gl)), saturate(lin_ch_to_srgb(bl))
    end

    local function hue_deg_helper(bb, aa)
        if bb == 0.0 and aa == 0.0 then return 0.0 end
        local h = math_atan2(bb, aa) * RAD2DEG
        return (h < 0.0) and (h + 360.0) or h
    end

    function B.ciede2000(L1, a1, b1, L2, a2, b2)
        local C1 = math_sqrt(a1 * a1 + b1 * b1)
        local C2 = math_sqrt(a2 * a2 + b2 * b2)
        local Cbar = 0.5 * (C1 + C2)
        local Cbar7 = Cbar ^ 7
        local Gf = 0.5 * (1.0 - math_sqrt(Cbar7 / (Cbar7 + 25.0 ^ 7)))
        local ap1, ap2 = (1.0 + Gf) * a1, (1.0 + Gf) * a2
        local Cp1, Cp2 = math_sqrt(ap1 * ap1 + b1 * b1), math_sqrt(ap2 * ap2 + b2 * b2)
        local hp1, hp2 = hue_deg_helper(b1, ap1), hue_deg_helper(b2, ap2)
        local dLp, dCp = L2 - L1, Cp2 - Cp1
        local dhp = 0.0
        if Cp1 * Cp2 > 0.0 then
            local dh = hp2 - hp1
            if math_abs(dh) <= 180.0 then dhp = dh
            elseif dh > 180.0 then dhp = dh - 360.0
            else dhp = dh + 360.0 end
        end
        local dHp = 2.0 * math_sqrt(Cp1 * Cp2) * math_sin(0.5 * dhp * DEG2RAD)
        local Lbp = 0.5 * (L1 + L2)
        local Cbp = 0.5 * (Cp1 + Cp2)
        local Hbp = hp1 + hp2
        if Cp1 * Cp2 > 0.0 then
            if math_abs(hp1 - hp2) <= 180.0 then Hbp = 0.5 * (hp1 + hp2)
            elseif (hp1 + hp2) < 360.0 then Hbp = 0.5 * (hp1 + hp2 + 360.0)
            else Hbp = 0.5 * (hp1 + hp2 - 360.0) end
        end
        local T = 1.0 - 0.17 * math_cos((Hbp - 30.0) * DEG2RAD)
                      + 0.24 * math_cos((2.0 * Hbp) * DEG2RAD)
                      + 0.32 * math_cos((3.0 * Hbp + 6.0) * DEG2RAD)
                      - 0.20 * math_cos((4.0 * Hbp - 63.0) * DEG2RAD)
        local dth = 30.0 * math_exp(-(((Hbp - 275.0) / 25.0) ^ 2))
        local Cbp7 = Cbp ^ 7
        local RC = 2.0 * math_sqrt(Cbp7 / (Cbp7 + 25.0 ^ 7))
        local L50 = (Lbp - 50.0) ^ 2
        local SL = 1.0 + (0.015 * L50) / math_sqrt(20.0 + L50)
        local SC = 1.0 + 0.045 * Cbp
        local SH = 1.0 + 0.015 * Cbp * T
        local RT = -math_sin(2.0 * dth * DEG2RAD) * RC
        local tL, tC, tH = dLp / SL, dCp / SC, dHp / SH
        return math_sqrt(max_safe(0.0, tL * tL + tC * tC + tH * tH + RT * tC * tH))
    end

    function B.blackbody_rgb(kelvin)
        if not (kelvin > 0.0) then return 0.0, 0.0, 0.0 end
        local fade, k = 1.0, kelvin
        if k < 1000.0 then
            local f = k * 0.001
            fade = f * f; k = 1000.0
        elseif k > 40000.0 then
            k = 40000.0
        end
        local t = k * 0.01
        local r, g, b
        if t <= 66.0 then
            r = 255.0
            g = 99.4708025861 * math_log(t) - 161.1195681661
            b = (t <= 19.0) and 0.0 or (138.5177312231 * math_log(t - 10.0) - 305.0447927307)
        else
            r = 329.698727446 * ((t - 60.0) ^ -0.1332047592)
            g = 288.1221695283 * ((t - 60.0) ^ -0.0755148492)
            b = 255.0
        end
        return saturate(r * INV_255) * fade, saturate(g * INV_255) * fade, saturate(b * INV_255) * fade
    end

    function B.ggx_brdf(nx, ny, nz, vx, vy, vz, lx, ly, lz, rough, metallic, f0r, f0g, f0b)
        nx, ny, nz = vec3_normalize(nx, ny, nz)
        vx, vy, vz = vec3_normalize(vx, vy, vz)
        lx, ly, lz = vec3_normalize(lx, ly, lz)
        local ndotl = nx * lx + ny * ly + nz * lz
        if not (ndotl > 0.0) then return 0.0, 0.0, 0.0 end
        local ndotv = max_safe(nx * vx + ny * vy + nz * vz, 1e-5)
        local hx, hy, hz = vec3_normalize(vx + lx, vy + ly, vz + lz)
        local ndoth = saturate(nx * hx + ny * hy + nz * hz)
        local vdoth = saturate(vx * hx + vy * hy + vz * hz)
        local r = clamp(rough, 0.04, 1.0)
        local a = r * r; local a2 = a * a
        local d_denom = ndoth * ndoth * (a2 - 1.0) + 1.0
        local D = a2 / (PI * d_denom * d_denom)
        local lambda_v = ndotl * math_sqrt(ndotv * ndotv * (1.0 - a2) + a2)
        local lambda_l = ndotv * math_sqrt(ndotl * ndotl * (1.0 - a2) + a2)
        local V = 0.5 / max_safe(lambda_v + lambda_l, 1e-6)
        local m = saturate(metallic)
        local base_r = f0r or 1.0
        local base_g = f0g or base_r
        local base_b = f0b or base_r
        local sr = 0.04 + (base_r - 0.04) * m
        local sg = 0.04 + (base_g - 0.04) * m
        local sb = 0.04 + (base_b - 0.04) * m
        local omv = 1.0 - vdoth; local omv2 = omv * omv; local f5 = omv2 * omv2 * omv
        local fr = sr + (1.0 - sr) * f5
        local fg = sg + (1.0 - sg) * f5
        local fb = sb + (1.0 - sb) * f5
        local dv = D * V
        local fd90 = 0.5 + 2.0 * vdoth * vdoth * r
        local oml = 1.0 - ndotl; local oml2 = oml * oml
        local fl = 1.0 + (fd90 - 1.0) * (oml2 * oml2 * oml)
        local omnv = 1.0 - ndotv; local omnv2 = omnv * omnv
        local fv = 1.0 + (fd90 - 1.0) * (omnv2 * omnv2 * omnv)
        local diff_k = (1.0 - m) * fl * fv * INV_PI
        return
            (base_r * diff_k * (1.0 - fr) + dv * fr) * ndotl,
            (base_g * diff_k * (1.0 - fg) + dv * fg) * ndotl,
            (base_b * diff_k * (1.0 - fb) + dv * fb) * ndotl
    end

    local function aces_channel(x)
        if not (x > 0.0) then return 0.0 end
        return saturate((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14))
    end
    function B.aces_filmic(r, g, b) return aces_channel(r), aces_channel(g), aces_channel(b) end

    local function agx_sig(c)
        local x = (clamp(math_log(max_safe(c, 1e-10)) * INV_LN2, -12.473931188, 4.026068812) + 12.473931188) / 16.5
        local x2 = x * x; local x4 = x2 * x2
        return 15.5 * x4 * x2 - 40.14 * x4 * x + 31.96 * x4 - 6.868 * x2 * x + 0.4298 * x2 + 0.1191 * x - 0.00232
    end
    function B.tonemap_agx(r, g, b, punchy)
        r, g, b = max_safe(r, 0.0), max_safe(g, 0.0), max_safe(b, 0.0)
        local vr = agx_sig(0.8566271533 * r + 0.0951212405 * g + 0.0482516061 * b)
        local vg = agx_sig(0.1373189729 * r + 0.7612419906 * g + 0.1014390365 * b)
        local vb = agx_sig(0.1118982130 * r + 0.0767994186 * g + 0.8113023684 * b)
        if punchy and punchy > 0.0 then
            local lum = 0.2126 * vr + 0.7152 * vg + 0.0722 * vb
            local p = saturate(punchy)
            vr = lerp(vr, lum + (max_safe(vr, 0.0) ^ 1.35 - lum) * 1.4, p)
            vg = lerp(vg, lum + (max_safe(vg, 0.0) ^ 1.35 - lum) * 1.4, p)
            vb = lerp(vb, lum + (max_safe(vb, 0.0) ^ 1.35 - lum) * 1.4, p)
        end
        return
            saturate( 1.1968790051 * vr - 0.0980208811 * vg - 0.0990297441 * vb),
            saturate(-0.0528968518 * vr + 1.1519031299 * vg - 0.0989611768 * vb),
            saturate(-0.0529716355 * vr - 0.0980434501 * vg + 1.1510736726 * vb)
    end

    -- Official Khronos PBR Neutral (May 2024): linear HDR -> linear [0, 1]
    function B.tonemap_pbr_neutral(r, g, b)
        r, g, b = max_safe(r, 0.0), max_safe(g, 0.0), max_safe(b, 0.0)
        local x = min_safe(r, g, b)
        local offset = (x < 0.08) and (x - 6.25 * x * x) or 0.04
        r, g, b = r - offset, g - offset, b - offset
        local peak = max_safe(r, g, b)
        if peak < 0.76 then return saturate(r), saturate(g), saturate(b) end
        local d = 0.24
        local new_peak = 1.0 - (d * d) / (peak + d - 0.76)
        local scale = new_peak / max_safe(peak, 1e-12)
        r, g, b = r * scale, g * scale, b * scale
        local gt = 1.0 - 1.0 / (0.15 * (peak - new_peak) + 1.0)
        return saturate(lerp(r, new_peak, gt)), saturate(lerp(g, new_peak, gt)), saturate(lerp(b, new_peak, gt))
    end

    function B.hex_to_rgb(col)
        if raw_type(col) == "table" then
            return safe_num(col[1], 1.0), safe_num(col[2], 1.0), safe_num(col[3], 1.0)
        end
        local c = tonumber(col)
        if not c or c ~= c then c = 0xffffff end
        local r = math_floor(c / 65536) % 256
        local g = math_floor(c / 256) % 256
        local b = c % 256
        return r * INV_255, g * INV_255, b * INV_255
    end

    function B.rgb_to_hex(r, g, b)
        local ri = math_floor(saturate(r) * 255.0 + 0.5)
        local gi = math_floor(saturate(g) * 255.0 + 0.5)
        local bi = math_floor(saturate(b) * 255.0 + 0.5)
        return ri * 65536 + gi * 256 + bi
    end

    function B.rgb_from_int(col)
        local c = math_floor(safe_num(col, 0)) % 16777216
        if c < 0 then c = c + 16777216 end
        local r = math_floor(c / 65536)
        local rem = c - r * 65536
        local g = math_floor(rem / 256)
        return r, g, rem - g * 256
    end

    function B.rgb_to_int(r, g, b)
        local ri = math_floor(clamp(r, 0.0, 255.0) + 0.5)
        local gi = math_floor(clamp(g, 0.0, 255.0) + 0.5)
        local bi = math_floor(clamp(b, 0.0, 255.0) + 0.5)
        return ri * 65536 + gi * 256 + bi
    end
end

-- ============================================================================
-- 7. Spring-Damper, Cubic Bézier and Motion Presets (00–50)

local motion_batch
do
    local spring = {}

    -- Exact closed-form 2x2 matrix-exponential transition for y + k1*y' + k2*y'' = x + k3*x'
    function spring.step(y, v, target, dt, freq, zeta, r, target_vel)
        y = safe_num(y, 0.0); v = safe_num(v, 0.0)
        target = safe_num(target, 0.0)
        dt = safe_num(dt, 0.0)
        if dt <= 0.0 then return y, v end
        local f = max_safe(safe_num(freq, 2.0), 1e-4)
        local z = max_safe(safe_num(zeta, 0.65), 0.0)
        local rv = safe_num(r, 0.0)
        local xd = safe_num(target_vel, 0.0)
        local w = TWO_PI * f
        local x0 = target - xd * dt
        local ramp_off = ((rv - 2.0) * z / w) * xd
        local e0 = y - (x0 + ramp_off)
        local ed0 = v - xd
        local et, edt
        if math_abs(z - 1.0) < 1e-5 then
            local E = math_exp(-w * dt)
            local c1 = e0
            local c2 = ed0 + w * e0
            et  = E * (c1 + c2 * dt)
            edt = E * (c2 - w * (c1 + c2 * dt))
        elseif z < 1.0 then
            local wd = w * math_sqrt(max_safe(1.0 - z * z, 1e-12))
            local zw = z * w
            local E  = math_exp(-zw * dt)
            local C  = math_cos(wd * dt)
            local S  = math_sin(wd * dt)
            local c1 = e0
            local c2 = (ed0 + zw * e0) / wd
            et  = E * (c1 * C + c2 * S)
            edt = E * ((wd * c2 - zw * c1) * C - (wd * c1 + zw * c2) * S)
        else
            local gam = w * math_sqrt(max_safe(z * z - 1.0, 1e-12))
            local zw = z * w
            local r1 = -zw + gam
            local r2 = -zw - gam
            local E1 = math_exp(r1 * dt)
            local E2 = math_exp(r2 * dt)
            local c1 = (ed0 - r2 * e0) / (r1 - r2)
            local c2 = e0 - c1
            et  = c1 * E1 + c2 * E2
            edt = c1 * r1 * E1 + c2 * r2 * E2
        end
        return target + ramp_off + et, xd + edt
    end

    -- Exact closed-form unit-step response on u in [0,1] with optional C1 u^3 end closure (zero snap at u=1)
    local function spring_unit_raw(u, omega, zeta, r)
        local z = max_safe(safe_num(zeta, 0.65), 0.0)
        local w = max_safe(safe_num(omega, TWO_PI * 2.0), 1e-4)
        local rv = safe_num(r, 0.0)
        local zw = z * w
        if math_abs(z - 1.0) < 1e-5 then
            local e = math_exp(-w * u)
            return 1.0 - e * (1.0 + (1.0 - rv) * w * u)
        elseif z < 1.0 then
            local sq = math_sqrt(max_safe(1.0 - z * z, 1e-12))
            local wd = w * sq
            local e  = math_exp(-zw * u)
            return 1.0 - e * (math_cos(wd * u) + (z * (1.0 - rv) / sq) * math_sin(wd * u))
        else
            local g = w * math_sqrt(max_safe(z * z - 1.0, 1e-12))
            local p1, p2 = -zw + g, -zw - g
            local rz = rv * zw
            return 1.0 - ((p2 + rz) * math_exp(p1 * u) - (p1 + rz) * math_exp(p2 * u)) / (p2 - p1)
        end
    end

    function spring.unit_step(u, freq, zeta, r, smooth_end)
        u = safe_num(u, 0.0)
        if u <= 0.0 then return 0.0 end
        if u >= 1.0 then return 1.0 end
        local w = TWO_PI * max_safe(safe_num(freq, 2.0), 1e-4)
        local y = spring_unit_raw(u, w, zeta, r)
        if smooth_end ~= false then
            local y1 = spring_unit_raw(1.0, w, zeta, r)
            y = y + (u * u * u) * (1.0 - y1)
        end
        return y
    end


    -- Streaming second-order dynamics (exact matrix-exp transition)
    function B.dynamics2_new(f, zeta, r, x0)
        f    = max_safe(safe_num(f, 2.0), 0.01)
        zeta = max_safe(safe_num(zeta, 0.65), 0.0)
        r    = safe_num(r, 0.0)
        x0   = safe_num(x0, 0.0)
        return { f = f, zeta = zeta, r = r, w = TWO_PI * f, xp = x0, y = x0, yd = 0.0 }
    end

    function B.dynamics2_step(st, x, dt, xd)
        dt = safe_num(dt, 0.0)
        if dt <= 1e-9 then return st.y, st.yd end
        x = safe_num(x, st.xp)
        if xd == nil then xd = (x - st.xp) / dt end
        st.xp = x
        st.y, st.yd = spring.step(st.y, st.yd, x, dt, st.f, st.zeta, st.r, xd)
        return st.y, st.yd
    end
    spring.pole_zero_step = B.dynamics2_step

    function B.spring_eval(t, x0, v0, target, omega, zeta)
        local freq = max_safe(safe_num(omega, 12.0), 1e-4) / TWO_PI
        return spring.step(x0, v0, target, t, freq, zeta, 0.0, 0.0)
    end

    -- Exact safeguarded Horner Newton-Raphson + Bisection Cubic-Bezier solver returning (val, dy_dt)
    local function cubic_bezier_solve_x(t, x1, x2)
        t = safe_num(t, 0.0)
        if t <= 0.0 then return 0.0 end
        if t >= 1.0 then return 1.0 end
        x1 = clamp(safe_num(x1, 0.25), 0.0, 1.0)
        x2 = clamp(safe_num(x2, 0.75), 0.0, 1.0)
        local cx = 3.0 * x1
        local bx = 3.0 * (x2 - x1) - cx
        local ax = 1.0 - cx - bx
        local lo, hi, u = 0.0, 1.0, t
        for _ = 1, 8 do
            local err = ((ax * u + bx) * u + cx) * u - t
            if math_abs(err) < 1e-14 then return u end
            if err < 0.0 then lo = u else hi = u end
            local du = (3.0 * ax * u + 2.0 * bx) * u + cx
            if math_abs(du) > 1e-8 then
                local un = u - err / du
                u = (un > lo and un < hi) and un or (0.5 * (lo + hi))
            else
                u = 0.5 * (lo + hi)
            end
        end
        for _ = 1, 48 do
            local err = ((ax * u + bx) * u + cx) * u - t
            if math_abs(err) < 1e-14 or (hi - lo) < 1e-14 then return u end
            if err < 0.0 then lo = u else hi = u end
            u = 0.5 * (lo + hi)
        end
        return u
    end
    B.cubic_bezier_solve_x = cubic_bezier_solve_x

    function spring.bezier_eval_vel(t, x1, y1, x2, y2)
        t = safe_num(t, 0.0)
        x1 = clamp(safe_num(x1, 0.25), 0.0, 1.0)
        x2 = clamp(safe_num(x2, 0.75), 0.0, 1.0)
        y1 = safe_num(y1, 0.1)
        y2 = safe_num(y2, 1.0)
        local cx = 3.0 * x1; local bx = 3.0 * (x2 - x1) - cx; local ax = 1.0 - cx - bx
        local cy = 3.0 * y1; local by = 3.0 * (y2 - y1) - cy; local ay = 1.0 - cy - by
        if t <= 0.0 then
            local slope = 0.0
            if math_abs(cx) > 1e-12 then
                slope = cy / cx
            elseif math_abs(cy) <= 1e-12 then
                if math_abs(bx) > 1e-12 then
                    slope = by / bx
                elseif math_abs(by) <= 1e-12 and math_abs(ax) > 1e-12 then
                    slope = ay / ax
                end
            end
            return 0.0, slope
        end
        if t >= 1.0 then
            local dx1 = 3.0 * ax + 2.0 * bx + cx
            local dy1 = 3.0 * ay + 2.0 * by + cy
            local slope = 0.0
            if math_abs(dx1) > 1e-12 then
                slope = dy1 / dx1
            elseif math_abs(dy1) <= 1e-12 then
                local ddx1 = 6.0 * ax + 2.0 * bx
                local ddy1 = 6.0 * ay + 2.0 * by
                if math_abs(ddx1) > 1e-12 then
                    slope = ddy1 / ddx1
                elseif math_abs(ddy1) <= 1e-12 and math_abs(ax) > 1e-12 then
                    slope = ay / ax
                end
            end
            return 1.0, slope
        end
        local u  = cubic_bezier_solve_x(t, x1, x2)
        local y  = ((ay * u + by) * u + cy) * u
        local dy = (3.0 * ay * u + 2.0 * by) * u + cy
        local dx = (3.0 * ax * u + 2.0 * bx) * u + cx
        return y, dy / max_safe(dx, 1e-12)
    end
    B.cubic_bezier = spring.bezier_eval_vel

    function B.cubic_bezier_ease(t, x1, y1, x2, y2)
        local y = spring.bezier_eval_vel(t, x1, y1, x2, y2)
        return y
    end


    -- Converts AE Keyframe Velocity (in_inf, in_spd, out_inf, out_spd) to normalized (x1,y1,x2,y2)
    function spring.ae_influence_to_bezier(in_inf, in_spd, out_inf, out_spd, dur, dv)
        local i0 = clamp(safe_num(out_inf, 0.33), 0.01, 1.0)
        local i1 = clamp(safe_num(in_inf,  0.33), 0.01, 1.0)
        local s0 = safe_num(out_spd, 0.0)
        local s1 = safe_num(in_spd,  0.0)
        local dt = max_safe(safe_num(dur, 1.0), 1e-6)
        local span = safe_num(dv, 1.0)
        if math_abs(span) < 1e-12 then span = 1.0 end
        local x1 = i0
        local y1 = (i0 * s0 * dt) / span
        local x2 = 1.0 - i1
        local y2 = 1.0 - (i1 * s1 * dt) / span
        return x1, y1, x2, y2
    end
    B.spring = spring

    -- Single Canonical 60+ Analytical Easing Suite (Horner + exp(LN2_10*x), zero math.pow, NaN-safe)
    local LN2_10  = 10.0 * LN2
    local INV_275 = 1.0 / 2.75
    local E = {}

    local function e_linear(t, b, c, d) if d == 0 then return b + c end; return c * (t / d) + b end
    local function e_inQuad(t, b, c, d) if d == 0 then return b + c end; t = t / d; return c * t * t + b end
    local function e_outQuad(t, b, c, d) if d == 0 then return b + c end; t = t / d; return -c * t * (t - 2.0) + b end
    local function e_inOutQuad(t, b, c, d)
        if d == 0 then return b + c end; t = (t / d) * 2.0
        if t < 1.0 then return c * 0.5 * t * t + b end
        return -c * 0.5 * ((t - 1.0) * (t - 3.0) - 1.0) + b
    end
    local function e_outInQuad(t, b, c, d)
        if t < d * 0.5 then return e_outQuad(t * 2.0, b, c * 0.5, d) end
        return e_inQuad(t * 2.0 - d, b + c * 0.5, c * 0.5, d)
    end
    local function e_inCubic(t, b, c, d) if d == 0 then return b + c end; t = t / d; return c * t * t * t + b end
    local function e_outCubic(t, b, c, d) if d == 0 then return b + c end; t = t / d - 1.0; return c * (t * t * t + 1.0) + b end
    local function e_inOutCubic(t, b, c, d)
        if d == 0 then return b + c end; t = (t / d) * 2.0
        if t < 1.0 then return c * 0.5 * t * t * t + b end
        t = t - 2.0; return c * 0.5 * (t * t * t + 2.0) + b
    end
    local function e_outInCubic(t, b, c, d)
        if t < d * 0.5 then return e_outCubic(t * 2.0, b, c * 0.5, d) end
        return e_inCubic(t * 2.0 - d, b + c * 0.5, c * 0.5, d)
    end
    local function e_inQuart(t, b, c, d) if d == 0 then return b + c end; t = t / d; local t2 = t * t; return c * t2 * t2 + b end
    local function e_outQuart(t, b, c, d) if d == 0 then return b + c end; t = t / d - 1.0; local t2 = t * t; return -c * (t2 * t2 - 1.0) + b end
    local function e_inOutQuart(t, b, c, d)
        if d == 0 then return b + c end; t = (t / d) * 2.0
        if t < 1.0 then local t2 = t * t; return c * 0.5 * t2 * t2 + b end
        t = t - 2.0; local t2 = t * t; return -c * 0.5 * (t2 * t2 - 2.0) + b
    end
    local function e_outInQuart(t, b, c, d)
        if t < d * 0.5 then return e_outQuart(t * 2.0, b, c * 0.5, d) end
        return e_inQuart(t * 2.0 - d, b + c * 0.5, c * 0.5, d)
    end
    local function e_inQuint(t, b, c, d) if d == 0 then return b + c end; t = t / d; local t2 = t * t; return c * t2 * t2 * t + b end
    local function e_outQuint(t, b, c, d) if d == 0 then return b + c end; t = t / d - 1.0; local t2 = t * t; return c * (t2 * t2 * t + 1.0) + b end
    local function e_inOutQuint(t, b, c, d)
        if d == 0 then return b + c end; t = (t / d) * 2.0
        if t < 1.0 then local t2 = t * t; return c * 0.5 * t2 * t2 * t + b end
        t = t - 2.0; local t2 = t * t; return c * 0.5 * (t2 * t2 * t + 2.0) + b
    end
    local function e_outInQuint(t, b, c, d)
        if t < d * 0.5 then return e_outQuint(t * 2.0, b, c * 0.5, d) end
        return e_inQuint(t * 2.0 - d, b + c * 0.5, c * 0.5, d)
    end
    local function e_inSine(t, b, c, d) if d == 0 then return b + c end; return -c * math_cos((t / d) * HALF_PI) + c + b end
    local function e_outSine(t, b, c, d) if d == 0 then return b + c end; return c * math_sin((t / d) * HALF_PI) + b end
    local function e_inOutSine(t, b, c, d) if d == 0 then return b + c end; return -c * 0.5 * (math_cos(PI * (t / d)) - 1.0) + b end
    local function e_outInSine(t, b, c, d)
        if t < d * 0.5 then return e_outSine(t * 2.0, b, c * 0.5, d) end
        return e_inSine(t * 2.0 - d, b + c * 0.5, c * 0.5, d)
    end
    local function e_inExpo(t, b, c, d)
        if t == 0 then return b end; if d == 0 then return b + c end
        return c * math_exp(LN2_10 * (t / d - 1.0)) + b - c * 0.001
    end
    local function e_outExpo(t, b, c, d)
        if t == d or d == 0 then return b + c end
        return c * 1.001 * (-math_exp(-LN2_10 * (t / d)) + 1.0) + b
    end
    local function e_inOutExpo(t, b, c, d)
        if t == 0 then return b end; if t == d or d == 0 then return b + c end
        t = (t / d) * 2.0
        if t < 1.0 then return c * 0.5 * math_exp(LN2_10 * (t - 1.0)) + b - c * 0.0005 end
        return c * 0.5 * 1.0005 * (-math_exp(-LN2_10 * (t - 1.0)) + 2.0) + b
    end
    local function e_outInExpo(t, b, c, d)
        if t < d * 0.5 then return e_outExpo(t * 2.0, b, c * 0.5, d) end
        return e_inExpo(t * 2.0 - d, b + c * 0.5, c * 0.5, d)
    end
    local function e_inCirc(t, b, c, d)
        if d == 0 then return b + c end; t = t / d
        return -c * (math_sqrt(max_safe(1.0 - t * t, 0.0)) - 1.0) + b
    end
    local function e_outCirc(t, b, c, d)
        if d == 0 then return b + c end; t = t / d - 1.0
        return c * math_sqrt(max_safe(1.0 - t * t, 0.0)) + b
    end
    local function e_inOutCirc(t, b, c, d)
        if d == 0 then return b + c end; t = (t / d) * 2.0
        if t < 1.0 then return -c * 0.5 * (math_sqrt(max_safe(1.0 - t * t, 0.0)) - 1.0) + b end
        t = t - 2.0; return c * 0.5 * (math_sqrt(max_safe(1.0 - t * t, 0.0)) + 1.0) + b
    end
    local function e_outInCirc(t, b, c, d)
        if t < d * 0.5 then return e_outCirc(t * 2.0, b, c * 0.5, d) end
        return e_inCirc(t * 2.0 - d, b + c * 0.5, c * 0.5, d)
    end
    local function e_inElastic(t, b, c, d, a, p)
        if t == 0 then return b end; if d == 0 then return b + c end
        t = t / d; if t == 1.0 then return b + c end
        if not p or p == 0 then p = d * 0.3 end
        local s
        if not a or a < math_abs(c) then a = c; s = p * 0.25
        else s = (p / TWO_PI) * math_asin(clamp(c / a, -1.0, 1.0)) end
        t = t - 1.0
        return -(a * math_exp(LN2_10 * t) * math_sin((t * d - s) * TWO_PI / p)) + b
    end
    local function e_outElastic(t, b, c, d, a, p)
        if t == 0 then return b end; if d == 0 then return b + c end
        t = t / d; if t == 1.0 then return b + c end
        if not p or p == 0 then p = d * 0.3 end
        local s
        if not a or a < math_abs(c) then a = c; s = p * 0.25
        else s = (p / TWO_PI) * math_asin(clamp(c / a, -1.0, 1.0)) end
        return a * math_exp(-LN2_10 * t) * math_sin((t * d - s) * TWO_PI / p) + c + b
    end
    local function e_inOutElastic(t, b, c, d, a, p)
        if t == 0 then return b end; if d == 0 then return b + c end
        t = (t / d) * 2.0; if t == 2.0 then return b + c end
        if not p or p == 0 then p = d * 0.45 end
        local s
        if not a or a < math_abs(c) then a = c; s = p * 0.25
        else s = (p / TWO_PI) * math_asin(clamp(c / a, -1.0, 1.0)) end
        if t < 1.0 then
            t = t - 1.0; return -0.5 * (a * math_exp(LN2_10 * t) * math_sin((t * d - s) * TWO_PI / p)) + b
        end
        t = t - 1.0; return a * math_exp(-LN2_10 * t) * math_sin((t * d - s) * TWO_PI / p) * 0.5 + c + b
    end
    local function e_outInElastic(t, b, c, d, a, p)
        if t < d * 0.5 then return e_outElastic(t * 2.0, b, c * 0.5, d, a, p) end
        return e_inElastic(t * 2.0 - d, b + c * 0.5, c * 0.5, d, a, p)
    end
    local function e_inBack(t, b, c, d, s)
        if d == 0 then return b + c end; s = s or 1.70158; t = t / d
        return c * t * t * ((s + 1.0) * t - s) + b
    end
    local function e_outBack(t, b, c, d, s)
        if d == 0 then return b + c end; s = s or 1.70158; t = t / d - 1.0
        return c * (t * t * ((s + 1.0) * t + s) + 1.0) + b
    end
    local function e_inOutBack(t, b, c, d, s)
        if d == 0 then return b + c end; s = (s or 1.70158) * 1.525; t = (t / d) * 2.0
        if t < 1.0 then return c * 0.5 * (t * t * ((s + 1.0) * t - s)) + b end
        t = t - 2.0; return c * 0.5 * (t * t * ((s + 1.0) * t + s) + 2.0) + b
    end
    local function e_outInBack(t, b, c, d, s)
        if t < d * 0.5 then return e_outBack(t * 2.0, b, c * 0.5, d, s) end
        return e_inBack(t * 2.0 - d, b + c * 0.5, c * 0.5, d, s)
    end
    local function e_outBounce(t, b, c, d)
        if d == 0 then return b + c end; t = t / d
        if t < INV_275 then return c * (7.5625 * t * t) + b
        elseif t < 2.0 * INV_275 then t = t - 1.5 * INV_275; return c * (7.5625 * t * t + 0.75) + b
        elseif t < 2.5 * INV_275 then t = t - 2.25 * INV_275; return c * (7.5625 * t * t + 0.9375) + b
        else t = t - 2.625 * INV_275; return c * (7.5625 * t * t + 0.984375) + b end
    end
    local function e_inBounce(t, b, c, d) return c - e_outBounce(d - t, 0.0, c, d) + b end
    local function e_inOutBounce(t, b, c, d)
        if t < d * 0.5 then return e_inBounce(t * 2.0, 0.0, c, d) * 0.5 + b end
        return e_outBounce(t * 2.0 - d, 0.0, c, d) * 0.5 + c * 0.5 + b
    end
    local function e_outInBounce(t, b, c, d)
        if t < d * 0.5 then return e_outBounce(t * 2.0, b, c * 0.5, d) end
        return e_inBounce(t * 2.0 - d, b + c * 0.5, c * 0.5, d)
    end
    local function e_secondOrder(t, b, c, d, f, z, r)
        if d == 0 or t >= d then return b + c end; if t <= 0 then return b end
        return b + c * spring.unit_step(t / d, f or 2.0, z, r, true)
    end
    local function e_outSpring(t, b, c, d, zeta, omega)
        if d == 0 or t >= d then return b + c end; if t <= 0 then return b end
        local freq = (omega and omega > 0.0) and (omega / TWO_PI) or (12.0 / TWO_PI)
        return b + c * spring.unit_step(t / d, freq, zeta or 0.6, 0.0, true)
    end
    local function e_inSpring(t, b, c, d, zeta, omega) return b + c - e_outSpring(d - t, 0.0, c, d, zeta, omega) end
    local function e_inOutSpring(t, b, c, d, zeta, omega)
        if t < d * 0.5 then return e_inSpring(t * 2.0, b, c * 0.5, d, zeta, omega) end
        return e_outSpring(t * 2.0 - d, b + c * 0.5, c * 0.5, d, zeta, omega)
    end
    local function e_critSpring(t, b, c, d, omega) return e_outSpring(t, b, c, d, 1.0, omega or 10.0) end

    E.linear=e_linear; E.inQuad=e_inQuad; E.outQuad=e_outQuad; E.inOutQuad=e_inOutQuad; E.outInQuad=e_outInQuad
    E.inCubic=e_inCubic; E.outCubic=e_outCubic; E.inOutCubic=e_inOutCubic; E.outInCubic=e_outInCubic
    E.inQuart=e_inQuart; E.outQuart=e_outQuart; E.inOutQuart=e_inOutQuart; E.outInQuart=e_outInQuart
    E.inQuint=e_inQuint; E.outQuint=e_outQuint; E.inOutQuint=e_inOutQuint; E.outInQuint=e_outInQuint
    E.inSine=e_inSine; E.outSine=e_outSine; E.inOutSine=e_inOutSine; E.outInSine=e_outInSine
    E.inExpo=e_inExpo; E.outExpo=e_outExpo; E.inOutExpo=e_inOutExpo; E.outInExpo=e_outInExpo
    E.inCirc=e_inCirc; E.outCirc=e_outCirc; E.inOutCirc=e_inOutCirc; E.outInCirc=e_outInCirc
    E.inElastic=e_inElastic; E.outElastic=e_outElastic; E.inOutElastic=e_inOutElastic; E.outInElastic=e_outInElastic
    E.inBack=e_inBack; E.outBack=e_outBack; E.inOutBack=e_inOutBack; E.outInBack=e_outInBack
    E.inBounce=e_inBounce; E.outBounce=e_outBounce; E.inOutBounce=e_inOutBounce; E.outInBounce=e_outInBounce
    E.spring=e_outSpring; E.outSpring=e_outSpring; E.inSpring=e_inSpring; E.inOutSpring=e_inOutSpring
    E.critSpring=e_critSpring; E.secondOrder=e_secondOrder; E.poleZero=e_secondOrder

    local ft_detarame = {
        e_linear,
        e_inQuad, e_outQuad, e_inOutQuad, e_outInQuad,
        e_inCubic, e_outCubic, e_inOutCubic, e_outInCubic,
        e_inQuart, e_outQuart, e_inOutQuart, e_outInQuart,
        e_inQuint, e_outQuint, e_inOutQuint, e_outInQuint,
        e_inSine, e_outSine, e_inOutSine, e_outInSine,
        e_inExpo, e_outExpo, e_inOutExpo, e_outInExpo,
        e_inCirc, e_outCirc, e_inOutCirc, e_outInCirc,
        e_inElastic, e_outElastic, e_inOutElastic, e_outInElastic,
        e_inBack, e_outBack, e_inOutBack, e_outInBack,
        e_inBounce, e_outBounce, e_inOutBounce, e_outInBounce,
    }
    local ft_original = {
        e_linear,
        e_inSine, e_outSine, e_inOutSine, e_outInSine,
        e_inQuad, e_outQuad, e_inOutQuad, e_outInQuad,
        e_inCubic, e_outCubic, e_inOutCubic, e_outInCubic,
        e_inQuart, e_outQuart, e_inOutQuart, e_outInQuart,
        e_inQuint, e_outQuint, e_inOutQuint, e_outInQuint,
        e_inExpo, e_outExpo, e_inOutExpo, e_outInExpo,
        e_inCirc, e_outCirc, e_inOutCirc, e_outInCirc,
        e_inElastic, e_outElastic, e_inOutElastic, e_outInElastic,
        e_inBack, e_outBack, e_inOutBack, e_outInBack,
        e_inBounce, e_outBounce, e_inOutBounce, e_outInBounce,
    }
    for i = 1, #ft_detarame do E[i] = ft_detarame[i] end

    B.easing      = E
    B.ft_detarame = ft_detarame
    B.ft_original = ft_original

    function B.ease(id, t, b, c, d, s, a, p, table_mode)
        b = b or 0.0; c = c or 1.0; d = d or 1.0
        if raw_type(id) == "string" then
            local fn = E[id] or e_linear
            if id == "inElastic" or id == "outElastic" or id == "inOutElastic" or id == "outInElastic" then
                return fn(t, b, c, d, a, p)
            end
            return fn(t, b, c, d, s)
        end
        local idx = math_floor(safe_num(id, 1))
        local tbl = (table_mode == "original") and ft_original or ft_detarame
        local fn = tbl[idx] or e_linear
        if idx >= 30 and idx <= 33 then return fn(t, b, c, d, a, p) end
        return fn(t, b, c, d, s)
    end

    local function motion_slot_id(slot)
        return math_floor(clamp(safe_num(slot, 1), 1, 16) + 0.5)
    end

    function B.publish_ease(obj, slot, x1, y1, x2, y2)
        local bus, sid = B.bus.raw(), motion_slot_id(slot)
        bus.bezier = bus.bezier or {}
        bus.bezier_slots = bus.bezier_slots or {}
        x1, x2 = saturate(safe_num(x1, 0.25)), saturate(safe_num(x2, 0.25))
        y1, y2 = clamp(safe_num(y1, 0.1), -3, 4), clamp(safe_num(y2, 1), -3, 4)
        local rec = bus.bezier[sid]
        if not rec or rec.x1 ~= x1 or rec.x2 ~= x2 or rec.y1 ~= y1 or rec.y2 ~= y2 then
            -- Preserve the legacy 257-point slot layout for existing readers.
            rec = {x1=x1, y1=y1, x2=x2, y2=y2, n=256, segs=1, lut={}}
            -- A warmed host trace wins for this small table. Cross the VM
            -- boundary only when the host runs this calculation interpreted.
            local traced = jit and jit.status and jit.status()
            local core = not traced and obj and B.render.module(obj,"core")
            local batch = core and core.vm_bezier_lut
            local ok,lut
            if type(batch) == "function" then ok,lut = pcall(batch,x1,y1,x2,y2,rec.n) end
            if ok and type(lut) == "table" and #lut == rec.n and lut[rec.n] == 1 then
                rec.lut, lut[0] = lut, 0
            else
                for i = 0, rec.n do
                    rec.lut[i] = B.cubic_bezier_ease(i / rec.n, x1, y1, x2, y2)
                end
            end
        end
        B.bus.stamp_render(rec, obj)
        bus.bezier[sid], bus.bezier_slots[sid] = rec, rec
        return rec
    end

    local function motion_slot_current(rec, obj)
        if not rec.matches or not obj then return true end
        if obj.originframe ~= nil or obj.frame ~= nil then return rec:matches(obj) end
        -- Track scripts only expose object timing through getpoint().
        if obj.getpoint then
            local start, fps, time = obj.getpoint("frame_s"), obj.getpoint("framerate"), obj.getpoint("time")
            if is_finite(start) and is_finite(fps) and fps > 0 and is_finite(time) then
                return rec.frame == start + math_floor(time * fps + 0.5)
            end
        end
        return true
    end

    local function motion_slot_record(slot, obj)
        local bus = _G._AUL2_BUS
        if not bus then return nil end
        local sid = motion_slot_id(slot)
        local rec = (bus.bezier and bus.bezier[sid]) or (bus.bezier_slots and bus.bezier_slots[sid])
        if raw_type(rec) ~= "table" or not motion_slot_current(rec, obj) then return nil end
        return rec
    end

    -- The legacy track uses its own cubic controls when the slot is absent.
    function B.motion_slot(t, slot, obj)
        local rec = motion_slot_record(slot, obj)
        if not rec then return nil end
        if rec.preset ~= nil then return B.motion_ease(obj, t, 1, rec.preset) end
        if rec.x1 then return B.cubic_bezier_ease(t, rec.x1, rec.y1, rec.x2, rec.y2) end
        if raw_type(rec.lut) ~= "table" then return nil end
        local n = safe_num(rec.n, 0)
        if n < 2 or n ~= math_floor(n) then return nil end
        local p = saturate(safe_num(t, 0.0)) * n
        local i = math_min(math_floor(p), n - 1)
        local a, b = rec.lut[i], rec.lut[i + 1]
        if not is_finite(a) or not is_finite(b) then return nil end
        return a + (b - a) * (p - i)
    end

    local function motion_preset(id, t)
        id = math_floor(clamp(safe_num(id, 1), 0, 50) + 0.5)
        if id == 0 then return 0.0 end
        if id <= 41 then return B.ease(id, t) end
        if id == 42 then return t * t * (3.0 - 2.0 * t) end
        if id == 43 then return t * t * t * (10.0 + t * (6.0 * t - 15.0)) end
        if id == 44 then return e_inSpring(t, 0.0, 1.0, 1.0) end
        if id == 45 then return e_outSpring(t, 0.0, 1.0, 1.0) end
        if id == 46 then return e_inOutSpring(t, 0.0, 1.0, 1.0) end
        if id == 47 then
            if t < 0.5 then return e_outSpring(t * 2.0, 0.0, 0.5, 1.0) end
            return e_inSpring(t * 2.0 - 1.0, 0.5, 0.5, 1.0)
        end
        if id == 48 then return e_critSpring(t, 0.0, 1.0, 1.0) end
        if id == 49 then return B.cubic_bezier_ease(t, 0.42, 0.0, 1.0, 1.0) end
        return B.cubic_bezier_ease(t, 0.0, 0.0, 0.58, 1.0)
    end


    -- Clamp the input only. Back, elastic and custom handles may overshoot.
    function B.motion_ease(obj, t, mode, id, slot, x1, y1, x2, y2)
        t = safe_num(t, 0.0)
        if not mode or mode == 0 then return t end
        if t <= 0.0 then return 0.0 end
        if t >= 1.0 then return 1.0 end
        if mode == 1 then return motion_preset(id, t) end
        if mode == 2 then return B.motion_slot(t, slot, obj) or t end
        if mode == 3 then
            return safe_num(B.cubic_bezier_ease(t, x1, y1, safe_num(x2, 0.25), y2), t)
        end
        return t
    end

    -- Expose only retained keys to the curve, including its neighbouring spline handles.
    function B.track_points(obj, first, last, stride, extraA, extraB, extraC)
        local get = obj.getpoint
        local n = math_floor(safe_num(get("num"), 0))
        if n <= 2 then return get end
        local function key(x, fallback)
            return math_floor(safe_num(tonumber(x), fallback or 0) + .5)
        end
        first, last, stride = key(first,1), key(last), math_max(1,key(stride,1))
        if first < 1 then first, last = n, n
        elseif last < 1 then last = first
        elseif last < first then first, last = last, first end
        last = math_min(last, n - 2)
        local removed = last < first and 0 or 1 + math_floor((last - first) / stride)
        local function in_range(i)
            return i < first and 0 or math_min(removed, 1 + math_floor((i-first)/stride))
        end
        -- Sort only the three exceptions, in the space left after range removal.
        local exceptions
        local function exclude(i)
            i=key(i)
            if i < 1 or i > n-2 or in_range(i) ~= in_range(i-1) then return end
            i=i-in_range(i)
            if not exceptions then exceptions={i}; return end
            for j=1,#exceptions do
                if exceptions[j]==i then return end
                if exceptions[j]>i then table.insert(exceptions,j,i); return end
            end
            exceptions[#exceptions+1]=i
        end
        exclude(extraA); exclude(extraB); exclude(extraC)
        if removed==0 and not exceptions then return get end
        local count = n - removed - (exceptions and #exceptions or 0)
        local function original(i)
            if exceptions then
                for j=1,#exceptions do
                    if i < exceptions[j] then break end
                    i=i+1
                end
            end
            if i < first or removed==0 then return i end
            if stride == 1 then return i + removed end
            return i + math_min(removed, 1 + math_floor((i - first) / (stride - 1)))
        end
        local function position(value, timed)
            if not is_finite(value) then return value end
            if value <= 0 then return 0 end
            if value >= n - 1 then return count - 1 end
            local seg = math_floor(value)
            local skipped = in_range(seg)
            if exceptions then
                local compact=seg-skipped
                for j=1,#exceptions do
                    if compact < exceptions[j] then break end
                    skipped=skipped+1
                end
            end
            local left = seg - skipped
            local a, b = original(left), original(left + 1)
            if b == a + 1 then return value - skipped end
            local t0, t1 = get("time", a), get("time", b)
            local now = timed and get("timecontrol", "time") or get("time")
            if is_finite(t0) and is_finite(t1) and is_finite(now) and t1 > t0 then
                return left + saturate((now - t0) / (t1 - t0))
            end
            return left + (value - a) / (b - a)
        end
        return function(key, ...)
            if raw_type(key) == "number" then return get(original(key), ...) end
            if key == "num" then return count end
            if key == "index" then return position(get(key, ...), false) end
            local arg = ...
            if key == "timecontrol" and arg == "index" then return position(get(key, ...), true) end
            if key == "time" and raw_type(arg) == "number" then return get(key, original(arg)) end
            return get(key, ...)
        end
    end

    -- Parse arbitrary 1-based midpoint skip specs: "1,3,5-8,12" or stepped "1-9:2"
    function B.parse_midpoint_mask(spec)
        local mask = {}
        if raw_type(spec) == "table" then
            for k, v in pairs(spec) do
                local ki = math_floor(safe_num(tonumber(k), 0) + 0.5)
                if ki >= 1 and ki <= 256 and v then mask[ki] = true end
            end
            return mask
        end
        if raw_type(spec) ~= "string" or spec == "" then return mask end
        for tok in spec:gmatch("[^,%s;]+") do
            local a, b, st = tok:match("^(%d+)%-(%d+):(%d+)$")
            if not a then a, b = tok:match("^(%d+)%-(%d+)$") end
            if a and b then
                local ia, ib = tonumber(a), tonumber(b)
                local step = math_max(1, math_floor(safe_num(tonumber(st), 1) + 0.5))
                if ia and ib then
                    if ia > ib then ia, ib = ib, ia end
                    ia = math_max(1, math_floor(ia + 0.5))
                    ib = math_min(256, math_floor(ib + 0.5))
                    for k = ia, ib, step do mask[k] = true end
                end
            else
                local v = tonumber(tok)
                if v and v >= 1 and v <= 256 then
                    mask[math_floor(v + 0.5)] = true
                end
            end
        end
        return mask
    end

    -- Parse per-segment easing overrides: "12,39,31" (1-based sequential) or "1:39,3:31"
    function B.parse_segment_eases(spec)
        if raw_type(spec) == "table" then return spec end
        if raw_type(spec) ~= "string" or spec == "" then return nil end
        local out, seq, any = {}, 0, false
        for tok in spec:gmatch("[^,%s;]+") do
            local si, ei = tok:match("^(%d+):(%d+)$")
            if si and ei then
                local s_idx = math_floor(safe_num(tonumber(si), 0) + 0.5)
                local e_id  = math_floor(safe_num(tonumber(ei), -1) + 0.5)
                if s_idx >= 1 and s_idx <= 256 and e_id >= 0 and e_id <= 50 then
                    out[s_idx] = e_id
                    any = true
                end
            else
                seq = seq + 1
                local e_id = math_floor(safe_num(tonumber(tok), -1) + 0.5)
                if e_id >= 0 and e_id <= 50 then
                    out[seq] = e_id
                    any = true
                end
            end
        end
        return any and out or nil
    end

    -- Read reusable midpoint rule slot (1..16) published by @中点無視設定
    function B.read_midpoint_rule(obj, slot_id)
        local bus = _G._AUL2_BUS
        if raw_type(bus) ~= "table" then return nil end
        local slot = math_max(1, math_min(16, math_floor(safe_num(tonumber(slot_id), 1) + 0.5)))
        local rkey = B.bus and B.bus.render_key
        local im = bus.ignore_mid
        local cfg = im and im[rkey and rkey(obj, slot) or slot] or nil
        if raw_type(cfg) ~= "table" and raw_type(bus.ignore_mid_layer) == "table" and raw_type(obj) == "table" and obj.layer then
            cfg = bus.ignore_mid_layer[rkey and rkey(obj, obj.layer) or obj.layer]
        end
        return raw_type(cfg) == "table" and cfg or nil
    end

    -- Expose arbitrary retained keyframe indices via boolean mask or CSV spec (endpoints 0 and n-1 always kept)
    function B.track_points_mask(obj, mask_or_spec, ignore_all)
        local get = obj.getpoint
        local n = math_floor(safe_num(get("num"), 0))
        if n <= 2 then return get end
        local mask = (not ignore_all) and B.parse_midpoint_mask(mask_or_spec) or nil
        local retained = { 0 }
        if not ignore_all then
            for k = 1, n - 2 do
                if not (mask and mask[k]) then
                    retained[#retained + 1] = k
                end
            end
        end
        retained[#retained + 1] = n - 1
        local count = #retained
        if count == n then return get end
        local function position(value, timed)
            if not is_finite(value) then return value end
            if value <= 0 then return 0 end
            if value >= n - 1 then return count - 1 end
            local seg = math_floor(value)
            local left = 0
            for idx = 1, count - 1 do
                if retained[idx] <= seg then
                    left = idx - 1
                else
                    break
                end
            end
            local a, b = retained[left + 1], retained[left + 2]
            if b == a + 1 then return left + (value - seg) end
            local t0, t1 = get("time", a), get("time", b)
            local now = timed and get("timecontrol", "time") or get("time")
            if is_finite(t0) and is_finite(t1) and is_finite(now) and t1 > t0 then
                return left + saturate((now - t0) / (t1 - t0))
            end
            return left + (value - a) / (b - a)
        end
        return function(key, ...)
            if raw_type(key) == "number" then
                local idx = math_max(0, math_min(count - 1, math_floor(key + 0.5)))
                return get(retained[idx + 1], ...)
            end
            if key == "num" then return count end
            if key == "index" then return position(get(key, ...), false) end
            local arg = ...
            if key == "timecontrol" and arg == "index" then return position(get(key, ...), true) end
            if key == "time" and raw_type(arg) == "number" then
                local idx = math_max(0, math_min(count - 1, math_floor(arg + 0.5)))
                return get(key, retained[idx + 1])
            end
            return get(key, ...)
        end
    end

    -- The camera may cross its target repeatedly. Keep the A/B cut on its first pass.
    function B.whip_motion(raw, phase, preset, response, strength, tail, slot, obj, squared_slide)
        raw = saturate(safe_num(raw, 0))
        if raw == 0 or raw == 1 then return raw, 0, raw end
        local time = raw
        local gain = clamp(safe_num(strength, 8), 0, 30) * 0.01
        local duration = clamp(safe_num(tail, 40), 10, 50) * 0.01
        if gain > 0 and (response == 1 or response == 2) then
            -- Once the camera lands only B is visible. Offset never reopens the cut.
            local landing = 1 - duration
            if raw >= landing then
                local u = saturate((raw - landing) / duration)
                local kick, speed
                if response == 1 then
                    local x, rate = u * 1.5, 1.5
                    if x > 1 then x, rate, gain = (x - 1) * 2, 3, gain * 0.25 end
                    kick = -4 * gain * x * (1 - x)
                    speed = 4 * gain * rate * (2*x - 1)
                else
                    local angle = 1.5 * TWO_PI * u
                    local envelope = 1.34 * gain * math_exp(-1.6 * u)
                    local fade, wave = 1 - u*u, math_sin(angle)
                    kick = envelope * fade * fade * wave
                    speed = envelope * fade * (fade * (1.5 * TWO_PI * math_cos(angle) - 1.6 * wave) - 4*u*wave)
                end
                -- Taper both displacement and shutter velocity at contact and rest.
                -- The second bounce still has a sharp impact at u = 2/3.
                local x = math_min(u, 1-u) * 8
                if x < 1 then
                    local a = x * (2 - x)
                    speed = speed * a + kick * (u < 0.5 and 16 or -16) * (1 - x)
                    kick = kick * a
                end
                return 1, kick, 1, speed / duration
            end
            time = raw / landing
        end
        local approachRate
        if raw_type(phase) == "function" then
            phase, approachRate = phase(time)
        elseif time ~= raw then
            -- Older callers pass an already sampled phase. Close its remaining gap continuously.
            phase = safe_num(phase, raw)
            phase = phase + (1 - phase) * (time - raw) / (1 - raw)
        end
        raw = time
        phase = clamp(safe_num(phase, raw), -0.5, 1.5)
        local cut = saturate(phase)
        local rec = slot and motion_slot_record(slot, obj)
        local id = safe_num(rec and rec.preset or preset, -1)
        if id == 25 then
            -- Legacy Expo Out-In has a small discontinuity at the midpoint.
            cut = raw < 0.5 and math_min(cut, 0.5) or math_max(cut, 0.5)
        elseif (id >= 30 and id <= 41) or (id >= 44 and id <= 47) then
            local variant = id >= 44 and id - 44 or (id - 30) % 4
            if variant == 3 then
                -- Out-in curves oscillate across the cut itself.
                cut = raw * raw * (3 - 2 * raw)
            else
                -- First contact of Elastic is one quarter-period. For Back and
                -- Spring the clamp already covers the first maximum.
                local span = 1
                if id <= 32 then span = (variant == 2 and 0.45 or 0.3) * 0.25
                elseif id >= 44 then span = 0.25
                elseif id >= 38 then span = INV_275 end
                local start = variant == 0 and 1 - span or variant == 2 and 0.5 * (1 - span) or 0
                local finish = variant == 1 and span or variant == 2 and 0.5 * (1 + span) or 1
                if raw < start then cut = 0 elseif raw > finish then cut = 1 end
            end
        end
        if response == 3 and gain > 0 then
            -- Integrate a smoothstep velocity ramp, reflected about the cut.
            -- Keep a small nonzero boundary speed even for very short tails.
            -- The two old parabolas started fastest and then braked mid-pan.
            local z = math_min(raw, 1 - raw)
            local x = math_min(1, z / duration)
            local floorSpeed = 0.20
            local ramp = 1 - floorSpeed
            local norm = 1 - ramp * duration
            local glide = (z - ramp * duration * x * (1 - x*x*(1 - 0.5*x))) / norm
            if raw > 0.5 then glide = 1 - glide end
            local scale = 1 - 2 * gain
            local offset = (phase - cut) * scale
            cut = cut * scale + 2 * gain * glide
            local rate
            if raw_type(approachRate) == "number" then
                local glideRate = (floorSpeed + ramp * x*x*(3 - 2*x)) / norm
                rate = scale * approachRate + 2 * gain * glideRate
            end
            if squared_slide then
                -- The quick warp shader normally squares its local travel, which
                -- would cancel the carry at both ends. Blend in linear travel.
                local q = 2 * math_min(cut, 1 - cut)
                offset = offset + (cut < 0.5 and 1 or -1) * q * (1 - q) * math_min(1, gain * 12.5)
            end
            return cut, offset, time, nil, rate
        end
        return cut, phase - cut, time
    end

    -- The VM receives numbers only. Resolve shared curves in the host, and
    -- leave user callbacks and sampled/multi-segment LUTs in their own state.
    motion_batch = function(obj,nx,ny,order,seed,u,span,mode,id,slot,x1,y1,x2,y2)
        if not obj or nx*ny < 128 then return end
        local resolved
        if mode==2 then
            local rec=motion_slot_record(slot,obj)
            if not rec then return end
            if rec.preset~=nil then mode,id=1,rec.preset
            elseif rec.x1 and rec.x2 and rec.y1 and rec.y2 then
                mode,x1,y1,x2,y2=3,rec.x1,rec.y1,rec.x2,rec.y2
            else return end
            resolved=function(t)
                return B.motion_ease(obj,t,mode,id,nil,x1,y1,x2,y2)
            end
        end
        if mode~=1 and mode~=3 then return end
        -- Direct numeric traces beat the SDK array round trip. Shared slots
        -- still benefit: a single scene/frame lookup replaces one per sample.
        if jit and jit.status and jit.status() then return nil,resolved end
        local core=B.render.module(obj,"core")
        local run=core and core.vm_motion_batch
        if raw_type(run)~="function" then return nil,resolved end
        local ok,data=pcall(run,nx,ny,order,seed,u,span,mode,id or 1,
            x1 or .25,y1 or .1,x2 or .25,y2 or 1)
        if ok and raw_type(data)=="table" and #data==nx*ny and
            is_finite(data[1]) and is_finite(data[nx*ny]) then return data end
        return nil,resolved
    end

    -- One-based uniform samples, including t=1. The caller owns the array.
    function B.motion_samples(obj,n,mode,id,slot,x1,y1,x2,y2)
        if not is_finite(n) or n<1 or n>4096 or math_floor(n)~=n then return end
        local values,resolved=motion_batch(obj,n,1,-1,0,0,1,mode,id,slot,x1,y1,x2,y2)
        if values and values[n]==1 then return values end
        values={}
        for i=1,n do
            values[i]=resolved and resolved(i/n) or B.motion_ease(obj,i/n,mode,id,slot,x1,y1,x2,y2)
        end
        return values
    end

    function B.publish_preset(obj, slot, id)
        local bus, sid = B.bus.raw(), motion_slot_id(slot)
        bus.bezier = bus.bezier or {}
        bus.bezier_slots = bus.bezier_slots or {}
        id = math_floor(clamp(safe_num(id, 12), 0, 50) + 0.5)
        local rec = bus.bezier[sid]
        if not rec or rec.preset ~= id then
            rec = {preset=id, n=256, segs=1, lut=B.motion_samples(obj,256,1,id), low=0, high=1}
            rec.lut[0]=0
            for i=1,rec.n do
                local y = rec.lut[i]
                rec.low, rec.high = math_min(rec.low, y), math_max(rec.high, y)
            end
        end
        B.bus.stamp_render(rec, obj)
        bus.bezier[sid], bus.bezier_slots[sid] = rec, rec
        return rec
    end

    function B.motion_time(obj, mode, id, slot, x1, y1, x2, y2)
        local now = safe_num(obj and obj.time, 0.0)
        if not mode or mode == 0 then return now end
        local duration = safe_num(obj and obj.totaltime, 0.0)
        if duration <= 0.0 then return now end
        local t = now / duration
        local e = B.motion_ease(obj, t, mode, id, slot, x1, y1, x2, y2)
        if e == t then return now end
        return e * duration
    end

    -- Entry offsets decay from 1 to 0. A negative duration reverses the
    -- interval, so its offset already runs in the direction of playback.
    function B.motion_remaining(obj, t, duration, mode, id, slot, x1, y1, x2, y2)
        if not mode or mode == 0 or t <= 0 or t >= 1 then return t end
        if duration < 0 then return B.motion_ease(obj, t, mode, id, slot, x1, y1, x2, y2) end
        return 1.0 - B.motion_ease(obj, 1.0 - t, mode, id, slot, x1, y1, x2, y2)
    end
end

-- ============================================================================
-- 8. Hashing, Counter-Based PRNGs (Philox4x32 / PCG32 / IGN / R2) & Noise

do
    local function imul32(a, b)
        if HAS_BIT then
            local alo = band(a, 0xFFFF); local ahi = rshift(a, 16)
            local blo = band(b, 0xFFFF); local bhi = rshift(b, 16)
            return tobit(alo * blo + lshift(tobit(ahi * blo + alo * bhi), 16))
        end
        return to_i32(umul32(a, b))
    end

    local function fmix32_i32(h)
        h = bxor(h, rshift(h, 16))
        h = imul32(h, -2048144789)
        h = bxor(h, rshift(h, 13))
        h = imul32(h, -1028477387)
        h = bxor(h, rshift(h, 16))
        return h
    end

    local function hash_u32(x)
        local h = fmix32_i32(tobit(math_floor(safe_num(x, 0))))
        if h < 0 then return h + 4294967296 end
        return h
    end
    local function hash2(x, y, seed)
        local h = tobit(math_floor(safe_num(seed, 0)))
        h = bxor(h, fmix32_i32(tobit(math_floor(safe_num(x, 0)))))
        h = imul32(h, -1640531535)
        h = bxor(h, fmix32_i32(tobit(math_floor(safe_num(y, 0)))))
        h = fmix32_i32(h)
        if h < 0 then return h + 4294967296 end
        return h
    end
    local function hash3(x, y, z, seed)
        local h = tobit(math_floor(safe_num(seed, 0)))
        h = bxor(h, fmix32_i32(tobit(math_floor(safe_num(x, 0)))))
        h = imul32(h, -1640531535)
        h = bxor(h, fmix32_i32(tobit(math_floor(safe_num(y, 0)))))
        h = imul32(h, 668265263)
        h = bxor(h, fmix32_i32(tobit(math_floor(safe_num(z, 0)))))
        h = fmix32_i32(h)
        if h < 0 then return h + 4294967296 end
        return h
    end
    local function fast_hash2(ix, iy)
        local h = tobit(imul32(tobit(ix), 374761393) + imul32(tobit(iy), 668265263))
        h = bxor(h, rshift(h, 16))
        h = imul32(h, 1274126177)
        return rshift32(h, 16)
    end
    local function fast_hash3(ix, iy, iz)
        local h = tobit(imul32(tobit(ix), 374761393) + imul32(tobit(iy), 668265263) + imul32(tobit(iz), 2147483647))
        h = bxor(h, rshift(h, 16))
        h = imul32(h, 1274126177)
        return rshift32(h, 16)
    end

    B.hash_u32 = hash_u32
    B.hash2    = hash2
    B.hash3    = hash3

    local INV_2P32 = 1.0 / 4294967296.0
    function B.rand01(seed, id, frame)
        return hash3(seed or 0, id or 0, frame or 0, 461845907) * INV_2P32
    end

    local PHILOX_M0, PHILOX_M1 = 0xD2511F53, 0xCD9E8D57
    local PHILOX_W0, PHILOX_W1 = 0x9E3779B9, 0xBB67AE85

    -- A traced uint64 multiply yields both halves without rounding via a
    -- double. Check signed inputs and 64-bit shifts before using this path.
    local native_product
    if HAS_FFI and HAS_BIT and HAS_JIT and raw_type(jit.status) == "function" then
        local ok, product = pcall(function()
            if not jit.status() then return end
            local U32, U64 = ffi.typeof("uint32_t"), ffi.typeof("uint64_t")
            local function multiply(a, b)
                local result = U64(a) * U32(b)
                return tobit(result), tobit(rshift(result, 32))
            end
            local lo, hi = multiply(0xffffffff, -1)
            if lo == 1 and hi == -2 then return multiply end
        end)
        if ok then native_product = product end
    end

    function B.philox4x32(c0, c1, c2, c3, k0, k1)
        c0, c1 = to_u32(c0 or 0), to_u32(c1 or 0)
        c2, c3 = to_u32(c2 or 0), to_u32(c3 or 0)
        k0, k1 = to_u32(k0 or 0x12345678), to_u32(k1 or 0x9abcdef0)
        if native_product and c0 == c0 and c2 == c2 and k0 == k0 and k1 == k1 then
            -- Keep the bit library's signed words throughout all ten rounds.
            -- Only convert back to unsigned when returning the four samples.
            for _ = 1, 10 do
                local lo0, hi0 = native_product(PHILOX_M0, c0)
                local lo1, hi1 = native_product(PHILOX_M1, c2)
                c0, c1 = bxor(hi1, c1, k0), lo1
                c2, c3 = bxor(hi0, c3, k1), lo0
                k0, k1 = tobit(k0 + PHILOX_W0), tobit(k1 + PHILOX_W1)
            end
            return (c0 % U32_MOD) * INV_2P32, (c1 % U32_MOD) * INV_2P32,
                   (c2 % U32_MOD) * INV_2P32, (c3 % U32_MOD) * INV_2P32
        end
        for _ = 1, 10 do
            local lo0, hi0 = mul32_lohi(PHILOX_M0, c0)
            local lo1, hi1 = mul32_lohi(PHILOX_M1, c2)
            c0 = bxor32(bxor32(hi1, c1), k0); c1 = lo1
            c2 = bxor32(bxor32(hi0, c3), k1); c3 = lo0
            k0 = (k0 + PHILOX_W0) % U32_MOD
            k1 = (k1 + PHILOX_W1) % U32_MOD
        end
        return c0 * INV_2P32, c1 * INV_2P32, c2 * INV_2P32, c3 * INV_2P32
    end

    function B.pcg32_new(seed, seq)
        return { s = to_u32(seed or 42), inc = bor32(lshift32(to_u32(seq or 1), 1), 1) }
    end
    function B.pcg32_next(st)
        local old = st.s
        st.s = (umul32(old, 747796405) + st.inc) % U32_MOD
        local word = umul32(bxor32(rshift32(old, (rshift32(old, 28) + 4) % 32), old), 277803737)
        return bxor32(rshift32(word, 22), word)
    end
    function B.pcg32_float(st) return B.pcg32_next(st) * INV_2P32 end

    -- Decoder contract shared by deferred particle output and the standalone
    -- sprite fallback. Slot i keeps its original id even after neighbouring deaths.
    function B.particle_window(emitter,forces,jitter,cm,dyn,am,pm)
        local core=B.core()
        local run=core and core.vm_particle_integrate
        if raw_type(run)~="function" then return end
        local j={jitter.spd,jitter.life,jitter.grav,jitter.wind}
        local ok,out,collider
        if cm then
            local box=cm.box6_on
            collider={
                cm.floor_on and 1 or 0,cm.floor_y,(cm.wall_on or box) and cm.wall_x or 0,
                box and (cm.box_y or 520) or 0,box and (cm.box_z or 520) or 0,
                cm.sph_on and cm.sph_r or 0,cm.sph_type or 0,cm.rest,cm.fric,cm.irreg or 0,
                dyn and dyn.x or 0,dyn and dyn.y or 0,dyn and dyn.z or 0,dyn and dyn.r or 0
            }
        end
        if am or pm then
            local function pack_waypoints(values,points)
                if points and #points>1 then
                    for i=1,#points do
                        local k,v=#values,points[i]
                        values[k+1],values[k+2],values[k+3]=v[1],v[2],v[3]
                    end
                end
                return values
            end
            local target=am and pack_waypoints({
                am.str,am.radius,am.x,am.y,am.z,am.cap_rad or 28,am.tour or 0,
                am.kill_arr and 1 or 0,am.stop_arr and 1 or 0
            },am.wps) or {}
            if pm then
                local path=pack_waypoints({
                    pm.shape,pm.radius,pm.cols,pm.rows,pm.zgrid or 1,pm.ox,pm.oy,
                    pm.hollow or 0,pm.polar and 1 or 0,pm.dual_cone and 1 or 0,
                    pm.zdir_rad or 0,pm.zspr_rad or emitter[12]*.5
                },pm.wps)
                ok,out=pcall(run,emitter,forces,j,collider or {},target,path)
            else
                ok,out=pcall(run,emitter,forces,j,collider or {},target)
            end
        elseif collider then
            ok,out=pcall(run,emitter,forces,j,collider)
        else
            ok,out=pcall(run,emitter,forces,j)
        end
        if ok and raw_type(out)=="table" and #out==(cm and 22 or 18)*emitter[2] then return out end
    end

    function B.ign(x, y, frame)
        local f = (math_floor(safe_num(frame, 0)) % 64) * 5.588238
        local v = (0.06711056 * (safe_num(x, 0) + f) + 0.00583715 * (safe_num(y, 0) + f)) % 1.0
        return (52.9829189 * v) % 1.0
    end

    function B.r2_seq(n)
        n = safe_num(n, 0)
        return (0.5 + n * 0.7548776662466927) % 1.0, (0.5 + n * 0.5698402909980532) % 1.0
    end

    -- Gradient Simplex 2D/3D + OpenSimplex2S 2D/3D + Curl + FBM + Ridged + Domain Warp + Worley
    local G2X, G2Y = {}, {}
    for i = 0, 15 do
        local ang = (i + 0.5) * (TWO_PI / 16.0)
        G2X[i] = math_cos(ang); G2Y[i] = math_sin(ang)
    end
    local INV_SQRT2, INV_SQRT3 = 1.0 / math_sqrt(2.0), 1.0 / math_sqrt(3.0)
    local G3X = { [0]=INV_SQRT2,-INV_SQRT2,INV_SQRT2,-INV_SQRT2, INV_SQRT2,-INV_SQRT2,INV_SQRT2,-INV_SQRT2, 0,0,0,0, INV_SQRT3,-INV_SQRT3,-INV_SQRT3,INV_SQRT3 }
    local G3Y = { [0]=INV_SQRT2,INV_SQRT2,-INV_SQRT2,-INV_SQRT2, 0,0,0,0, INV_SQRT2,-INV_SQRT2,INV_SQRT2,-INV_SQRT2, INV_SQRT3,INV_SQRT3,-INV_SQRT3,-INV_SQRT3 }
    local G3Z = { [0]=0,0,0,0, INV_SQRT2,INV_SQRT2,-INV_SQRT2,-INV_SQRT2, INV_SQRT2,INV_SQRT2,-INV_SQRT2,-INV_SQRT2, INV_SQRT3,-INV_SQRT3,INV_SQRT3,-INV_SQRT3 }

    local F2 = 0.5 * (math_sqrt(3.0) - 1.0)
    local G2 = (3.0 - math_sqrt(3.0)) / 6.0
    local S2_SCALE = 99.0

    local function simplex2_grad(x, y)
        local s = (x + y) * F2
        local i, j = math_floor(x + s), math_floor(y + s)
        local t = (i + j) * G2
        local x0, y0 = x - (i - t), y - (j - t)
        local i1, j1 = (x0 > y0) and 1 or 0, (x0 > y0) and 0 or 1
        local x1, y1 = x0 - i1 + G2, y0 - j1 + G2
        local x2, y2 = x0 - 1.0 + 2.0 * G2, y0 - 1.0 + 2.0 * G2
        local val, dx, dy = 0.0, 0.0, 0.0
        local t0 = 0.5 - x0 * x0 - y0 * y0
        if t0 > 0.0 then
            local g = fast_hash2(i, j) % 16; local gx, gy = G2X[g], G2Y[g]
            local dot = gx * x0 + gy * y0; local t2 = t0 * t0; local t4 = t2 * t2; local m = -8.0 * t2 * t0 * dot
            val = val + t4 * dot; dx = dx + m * x0 + t4 * gx; dy = dy + m * y0 + t4 * gy
        end
        local t1 = 0.5 - x1 * x1 - y1 * y1
        if t1 > 0.0 then
            local g = fast_hash2(i + i1, j + j1) % 16; local gx, gy = G2X[g], G2Y[g]
            local dot = gx * x1 + gy * y1; local t2 = t1 * t1; local t4 = t2 * t2; local m = -8.0 * t2 * t1 * dot
            val = val + t4 * dot; dx = dx + m * x1 + t4 * gx; dy = dy + m * y1 + t4 * gy
        end
        local t2_r = 0.5 - x2 * x2 - y2 * y2
        if t2_r > 0.0 then
            local g = fast_hash2(i + 1, j + 1) % 16; local gx, gy = G2X[g], G2Y[g]
            local dot = gx * x2 + gy * y2; local t2 = t2_r * t2_r; local t4 = t2 * t2; local m = -8.0 * t2 * t2_r * dot
            val = val + t4 * dot; dx = dx + m * x2 + t4 * gx; dy = dy + m * y2 + t4 * gy
        end
        return val * S2_SCALE, dx * S2_SCALE, dy * S2_SCALE
    end
    B.simplex2_grad = simplex2_grad
    local function simplex2(x, y) local v = simplex2_grad(x, y); return v end
    B.simplex2 = simplex2

    local F3, G3, S3_SCALE = 1.0 / 3.0, 1.0 / 6.0, 105.0
    local function simplex3_grad(x, y, z)
        local s = (x + y + z) * F3
        local i, j, k = math_floor(x + s), math_floor(y + s), math_floor(z + s)
        local t = (i + j + k) * G3
        local x0, y0, z0 = x - (i - t), y - (j - t), z - (k - t)
        local i1, j1, k1, i2, j2, k2
        if x0 >= y0 then
            if y0 >= z0 then i1,j1,k1,i2,j2,k2 = 1,0,0, 1,1,0
            elseif x0 >= z0 then i1,j1,k1,i2,j2,k2 = 1,0,0, 1,0,1
            else i1,j1,k1,i2,j2,k2 = 0,0,1, 1,0,1 end
        else
            if y0 < z0 then i1,j1,k1,i2,j2,k2 = 0,0,1, 0,1,1
            elseif x0 < z0 then i1,j1,k1,i2,j2,k2 = 0,1,0, 0,1,1
            else i1,j1,k1,i2,j2,k2 = 0,1,0, 1,1,0 end
        end
        local x1,y1,z1 = x0-i1+G3, y0-j1+G3, z0-k1+G3
        local x2,y2,z2 = x0-i2+2.0*G3, y0-j2+2.0*G3, z0-k2+2.0*G3
        local x3,y3,z3 = x0-1.0+3.0*G3, y0-1.0+3.0*G3, z0-1.0+3.0*G3
        local val, dx, dy, dz = 0.0, 0.0, 0.0, 0.0
        local t0 = 0.5 - x0*x0 - y0*y0 - z0*z0
        if t0 > 0.0 then
            local g = fast_hash3(i,j,k)%16; local gx,gy,gz = G3X[g],G3Y[g],G3Z[g]
            local dot = gx*x0+gy*y0+gz*z0; local t2=t0*t0; local t4=t2*t2; local m=-8.0*t2*t0*dot
            val=val+t4*dot; dx=dx+m*x0+t4*gx; dy=dy+m*y0+t4*gy; dz=dz+m*z0+t4*gz
        end
        local t1 = 0.5 - x1*x1 - y1*y1 - z1*z1
        if t1 > 0.0 then
            local g = fast_hash3(i+i1,j+j1,k+k1)%16; local gx,gy,gz = G3X[g],G3Y[g],G3Z[g]
            local dot = gx*x1+gy*y1+gz*z1; local t2=t1*t1; local t4=t2*t2; local m=-8.0*t2*t1*dot
            val=val+t4*dot; dx=dx+m*x1+t4*gx; dy=dy+m*y1+t4*gy; dz=dz+m*z1+t4*gz
        end
        local t2_r = 0.5 - x2*x2 - y2*y2 - z2*z2
        if t2_r > 0.0 then
            local g = fast_hash3(i+i2,j+j2,k+k2)%16; local gx,gy,gz = G3X[g],G3Y[g],G3Z[g]
            local dot = gx*x2+gy*y2+gz*z2; local t2=t2_r*t2_r; local t4=t2*t2; local m=-8.0*t2*t2_r*dot
            val=val+t4*dot; dx=dx+m*x2+t4*gx; dy=dy+m*y2+t4*gy; dz=dz+m*z2+t4*gz
        end
        local t3 = 0.5 - x3*x3 - y3*y3 - z3*z3
        if t3 > 0.0 then
            local g = fast_hash3(i+1,j+1,k+1)%16; local gx,gy,gz = G3X[g],G3Y[g],G3Z[g]
            local dot = gx*x3+gy*y3+gz*z3; local t2=t3*t3; local t4=t2*t2; local m=-8.0*t2*t3*dot
            val=val+t4*dot; dx=dx+m*x3+t4*gx; dy=dy+m*y3+t4*gy; dz=dz+m*z3+t4*gz
        end
        return val * S3_SCALE, dx * S3_SCALE, dy * S3_SCALE, dz * S3_SCALE
    end
    B.simplex3_grad = simplex3_grad
    local function simplex3(x, y, z) local v = simplex3_grad(x, y, z); return v end
    B.simplex3 = simplex3

    function B.curl2(x, y) local _, dx, dy = simplex2_grad(x, y); return dy, -dx end
    function B.curl3(x, y, z)
        local _, _, dx_dy, dx_dz = simplex3_grad(x, y, z)
        local _, dy_dx, _, dy_dz = simplex3_grad(x + 31.416, y - 47.853, z + 12.793)
        local _, dz_dx, dz_dy, _ = simplex3_grad(x - 233.145, y + 113.408, z - 185.31)
        return dz_dy - dy_dz, dx_dz - dz_dx, dy_dx - dx_dy
    end

    local function fbm2(x, y, octaves, lacunarity, gain)
        local oct, lac, g = octaves or 4, lacunarity or 2.0, gain or 0.5
        local sum, amp, norm, freq = 0.0, 1.0, 0.0, 1.0
        for _ = 1, oct do
            sum = sum + amp * simplex2(x * freq, y * freq)
            norm = norm + amp; freq = freq * lac; amp = amp * g
        end
        return (norm > 0.0) and (sum / norm) or 0.0
    end
    B.fbm2 = fbm2

    function B.fbm3(x, y, z, octaves, lacunarity, gain)
        local oct, lac, g = octaves or 4, lacunarity or 2.0, gain or 0.5
        local sum, amp, norm, freq = 0.0, 1.0, 0.0, 1.0
        for _ = 1, oct do
            sum = sum + amp * simplex3(x * freq, y * freq, z * freq)
            norm = norm + amp; freq = freq * lac; amp = amp * g
        end
        return (norm > 0.0) and (sum / norm) or 0.0
    end

    function B.ridged2(x, y, octaves, lacunarity, gain)
        local oct, lac, g = octaves or 4, lacunarity or 2.0, gain or 0.5
        local sum, amp, norm, freq, weight = 0.0, 1.0, 0.0, 1.0, 1.0
        for _ = 1, oct do
            local n = 1.0 - math_abs(simplex2(x * freq, y * freq))
            local sig = n * n * weight
            weight = clamp(sig * 2.0, 0.0, 1.0)
            sum = sum + sig * amp; norm = norm + amp; freq = freq * lac; amp = amp * g
        end
        return (norm > 0.0) and (sum / norm) or 0.0
    end

    function B.ridged3(x, y, z, octaves, lacunarity, gain)
        local oct, lac, g = octaves or 4, lacunarity or 2.0, gain or 0.5
        local sum, amp, norm, freq, weight = 0.0, 1.0, 0.0, 1.0, 1.0
        for _ = 1, oct do
            local n = 1.0 - math_abs(simplex3(x * freq, y * freq, z * freq))
            local sig = n * n * weight
            weight = clamp(sig * 2.0, 0.0, 1.0)
            sum = sum + sig * amp; norm = norm + amp; freq = freq * lac; amp = amp * g
        end
        return (norm > 0.0) and (sum / norm) or 0.0
    end

    function B.domain_warp2(x, y, strength, octaves, lacunarity, gain)
        local st = strength or 1.0
        local qx = fbm2(x, y, octaves, lacunarity, gain)
        local qy = fbm2(x + 5.2, y + 1.3, octaves, lacunarity, gain)
        return fbm2(x + st * qx, y + st * qy, octaves, lacunarity, gain)
    end

    function B.worley2(x, y, jitter)
        local jit = (jitter == nil) and 1.0 or jitter
        local ix, iy = math_floor(x), math_floor(y)
        local fx, fy = x - ix, y - iy
        local d1, d2 = 1e30, 1e30
        for dy = -1, 1 do
            local cy = iy + dy
            for dx = -1, 1 do
                local cx = ix + dx
                local ox = dx + 0.5 + jit * ((fast_hash2(cx, cy) / 65536.0) - 0.5)
                local oy = dy + 0.5 + jit * ((fast_hash2(cx + 17, cy - 31) / 65536.0) - 0.5)
                local rx, ry = ox - fx, oy - fy
                local d = rx * rx + ry * ry
                if d < d1 then d2 = d1; d1 = d elseif d < d2 then d2 = d end
            end
        end
        return math_sqrt(d1), math_sqrt(d2)
    end

    local function hash_cell2(ix, iy, sd)
        local h = umul32(bxor32(umul32(to_u32(ix), 0x27d4eb2d), umul32(to_u32(iy), 0x165667b1)), 0x85ebca6b)
        h = umul32(bxor32(h, to_u32(sd or 0)), 0xc2b2ae35)
        return bxor32(h, rshift32(h, 16))
    end
    local function hash_cell3(ix, iy, iz, sd)
        local h = bxor32(umul32(to_u32(ix), 0x27d4eb2d), umul32(to_u32(iy), 0x165667b1))
        h = bxor32(h, umul32(to_u32(iz), 0x9e3779b9))
        h = umul32(bxor32(h, to_u32(sd or 0)), 0x85ebca6b)
        return bxor32(h, rshift32(h, 16))
    end

    function B.simplex2s_2d(x, y, seed)
        local nat = B.core()
        if nat and raw_type(nat.simplex2s_2d) == "function" then
            return nat.simplex2s_2d(x, y, seed or 0)
        end
        local SKEW, UNSKEW, R2 = 0.366025403784439, 0.211324865405187, 0.666666666666667
        local s = (x + y) * SKEW
        local i0x, i0y = math_floor(x + s), math_floor(y + s)
        local fx, fy = (x + s) - i0x, (y + s) - i0y
        local un = (i0x + i0y) * UNSKEW
        local d0x, d0y = x - (i0x - un), y - (i0y - un)
        local o1x, o1y = (fx > fy) and 1 or 0, (fx > fy) and 0 or 1
        local o3x, o3y = 1 - o1x, 1 - o1y
        local sd = seed or 0
        local val, drvX, drvY = 0.0, 0.0, 0.0
        for k = 1, 4 do
            local ox = (k == 1 and 0) or (k == 2 and o1x) or (k == 3 and 1) or o3x
            local oy = (k == 1 and 0) or (k == 2 and o1y) or (k == 3 and 1) or o3y
            local dkx = d0x - ox + (ox + oy) * UNSKEW
            local dky = d0y - oy + (ox + oy) * UNSKEW
            local a = R2 - (dkx * dkx + dky * dky)
            if a > 0.0 then
                local ang = (hash_cell2(i0x + ox, i0y + oy, sd) % 65536) * (TWO_PI / 65536.0)
                local gx, gy = math_cos(ang), math_sin(ang)
                local gd = gx * dkx + gy * dky
                local a2 = a * a; local a3 = a2 * a
                val  = val  + (a2 * a2) * gd
                drvX = drvX + a3 * (a * gx - 8.0 * gd * dkx)
                drvY = drvY + a3 * (a * gy - 8.0 * gd * dky)
            end
        end
        local NORM = 18.24196194486065
        return val * NORM, drvX * NORM, drvY * NORM
    end

    local GRAD3_TBL = {
        { 1, 1, 0}, {-1, 1, 0}, { 1,-1, 0}, {-1,-1, 0},
        { 1, 0, 1}, {-1, 0, 1}, { 1, 0,-1}, {-1, 0,-1},
        { 0, 1, 1}, { 0,-1, 1}, { 0, 1,-1}, { 0,-1,-1},
        { 1, 1, 0}, {-1, 1, 0}, { 0,-1, 1}, { 0,-1,-1}
    }
    function B.simplex2s_3d(x, y, z, seed)
        local nat = B.core()
        if nat and raw_type(nat.simplex2s_3d) == "function" then
            return nat.simplex2s_3d(x, y, z, seed or 0)
        end
        local r3 = (x + y + z) * (2.0 / 3.0)
        local rx, ry, rz = r3 - x, r3 - y, r3 - z
        local sd = seed or 0
        local val, gxS, gyS, gzS = 0.0, 0.0, 0.0, 0.0
        for lattice = 0, 1 do
            local off = lattice * 0.5
            local px, py, pz = rx + off, ry + off, rz + off
            local ix, iy, iz = math_floor(px), math_floor(py), math_floor(pz)
            local fx, fy, fz = px - ix, py - iy, pz - iz
            local lsd = sd + lattice * 7919
            for dz = 0, 1 do
                for dy = 0, 1 do
                    for dx = 0, 1 do
                        local ddx, ddy, ddz = fx - dx, fy - dy, fz - dz
                        local a = 0.75 - (ddx * ddx + ddy * ddy + ddz * ddz)
                        if a > 0.0 then
                            local g = GRAD3_TBL[(hash_cell3(ix + dx, iy + dy, iz + dz, lsd) % 16) + 1]
                            local gd = g[1] * ddx + g[2] * ddy + g[3] * ddz
                            local a2 = a * a; local a3 = a2 * a
                            val = val + (a2 * a2) * gd
                            gxS = gxS + a3 * (a * g[1] - 8.0 * gd * ddx)
                            gyS = gyS + a3 * (a * g[2] - 8.0 * gd * ddy)
                            gzS = gzS + a3 * (a * g[3] - 8.0 * gd * ddz)
                        end
                    end
                end
            end
        end
        local ds = (gxS + gyS + gzS) * (2.0 / 3.0)
        local NORM = 2.8
        return val * NORM, (ds - gxS) * NORM, (ds - gyS) * NORM, (ds - gzS) * NORM
    end

    function B.curl_2d(x, y, seed)
        local _, dx, dy = B.simplex2s_2d(x, y, seed or 0)
        return dy, -dx
    end
    function B.curl_3d(x, y, z, seed)
        local sd = seed or 0
        local _, _, py1, pz1 = B.simplex2s_3d(x, y, z, sd)
        local _, px2, _, pz2 = B.simplex2s_3d(x + 31.41, y + 17.29, z + 53.17, sd + 101)
        local _, px3, py3, _ = B.simplex2s_3d(x - 47.13, y + 83.07, z - 19.63, sd + 211)
        return py3 - pz2, pz1 - px3, px2 - py1
    end
end

-- ============================================================================
-- 9. Geometry, Spatial Hash, Earcut, Topology & Number Theory (lazy: aul2_lib.core_ext)

-- ============================================================================
-- 10. Frontier Native Core Wrappers (lazy: aul2_lib.core_ext)

-- Core Native Dispatch Receipt & Explicit-Zero Parameter Tagging
do
    -- A successful Lua call alone does not establish native submission.
    -- Old modules have no receipt API. Keep their original behavior.
    function B.check_dispatch(mod, token, ok)
        local query = mod.dispatch_status
        if raw_type(query) ~= "function" then return ok == true end
        local queried, status = pcall(query, token)
        if queried and status == 1 then return true end
        B.last_dispatch_error = {token=token, status=queried and status or -1}
        if status == 3 then error("Native render failed after submission began", 2) end
        return false
    end

    -- Mark only explicit zeros. The SDK cannot distinguish absent numeric keys.
    local zero_keys = {}
    function B.native_params(req)
        local n = 0
        for key, value in pairs(req) do
            if value == 0 and raw_type(key) == "string" then
                n = n + 1
                zero_keys[n] = key
            end
        end
        for i = 1, n do
            req["has_" .. zero_keys[i]] = 1
            zero_keys[i] = nil
        end
        return req
    end
end

-- ============================================================================
-- 12. Zero-GC Performance, Profiling & PerfOpt.aux2 Bridge (lazy: aul2_lib.opt)

-- ============================================================================
-- 13. Cross-Layer Communication Bus (B.bus)

do
    local bus = {}
    local MAX_BUS_SLOTS = 64
    local MAX_LUMA_SLOTS = 16
    local MAX_PARTICLE_ENTRIES = 256
    local _pp_last_frame = nil

    local function clamp_int(v, lo, hi)
        local n = math_floor(safe_num(v, lo))
        if n < lo then return lo end
        if n > hi then return hi end
        return n
    end

    local function norm_key(slot, max_int)
        if raw_type(slot) == "string" and #slot > 0 then return slot end
        return clamp_int(slot, 1, max_int)
    end

    local function ensure_bus()
        local g = _G._AUL2_BUS
        if raw_type(g) ~= "table" then
            g = {}
            _G._AUL2_BUS = g
        end
        return g
    end

    local function ensure_sub(name)
        local g = ensure_bus()
        local sub = g[name]
        if raw_type(sub) ~= "table" then
            sub = {}
            g[name] = sub
        end
        return sub
    end

    local function peek_sub(name)
        local g = _G._AUL2_BUS
        if raw_type(g) ~= "table" then return nil end
        local sub = g[name]
        if raw_type(sub) ~= "table" then return nil end
        return sub
    end

    local function bounded_set(name, key, val, max_entries)
        if val == nil then
            local sub = peek_sub(name)
            if sub then sub[key] = nil end
            return nil
        end
        local sub = ensure_sub(name)
        if sub[key] == nil then
            local n = 0
            for _ in pairs(sub) do n = n + 1 end
            if n >= max_entries then
                local cur_frame = (raw_type(val) == "table" and is_finite(val.frame)) and val.frame or nil
                if cur_frame ~= nil then
                    for k, v in pairs(sub) do
                        if raw_type(v) ~= "table" or v.frame ~= cur_frame then
                            sub[k] = nil
                            n = n - 1
                            if n < max_entries then break end
                        end
                    end
                end
                if n >= max_entries then
                    for k in pairs(sub) do
                        sub[k] = nil
                        n = n - 1
                        if n < max_entries then break end
                    end
                end
            end
        end
        sub[key] = val
        return val
    end

    -- Object-local frame numbers cannot identify a render shared by two layers.
    -- Do not capture the producing obj in a stored record.
    local function render_frame(o)
        return math_floor(safe_num(o.originframe, safe_num(o.frame_s,0) + safe_num(o.frame,0)))
    end

    local function matches_render(record, o)
        return record.scene == (o.scene_id or 0) and record.frame == render_frame(o)
            and record.batch == (o.getinfo and o.getinfo("rendering_id") or 0)
            and record.reference == (o.getinfo and o.getinfo("reference_frame") == true or false)
    end

    -- History keys stay relative to their producer. Readers can start on a different frame.
    function bus.motion_history(prev, o)
        local scene, source = o.scene_id or 0, o.id or o.layer or 0
        local start = safe_num(o.frame_s, render_frame(o) - safe_num(o.frame, 0))
        if raw_type(prev) == "table" and prev.scene == scene and prev.source == source and prev.start == start then
            return prev
        end
        return {scene=scene, source=source, start=start, history={}, order={}, head=1, tail=1}
    end

    function bus.history_frame(rec, o, fallback)
        if not rec or rec.start == nil then return fallback end
        if rec.scene ~= (o.scene_id or 0) then return nil end
        return render_frame(o) - rec.start
    end

    function bus.stamp_render(record, o)
        record.scene, record.frame = o.scene_id or 0, render_frame(o)
        record.batch = o.getinfo and o.getinfo("rendering_id") or 0
        record.reference = o.getinfo and o.getinfo("reference_frame") == true or false
        record.matches = matches_render
        return record
    end

    -- Numeric keys remain valid for main-scene scripts and existing bus clients.
    function bus.render_key(o, slot)
        local scene = o.scene_id or 0
        if o.getinfo and o.getinfo("reference_frame") == true then
            return "ref_" .. tostring(scene) .. "_" .. tostring(slot)
        end
        if scene == 0 then return slot end
        return tostring(scene) .. "_" .. tostring(slot)
    end

    -- Object scripts and effects can have different Lua states. Material
    -- consumers need falloff as well as position, and clearing a material
    -- light must not clear the optical flare or Mesh3D version of the lamp.
    local function light_pass(o)
        local info = o.getinfo
        return table.concat({o.scene_id or 0, render_frame(o),
            info and info("rendering_id") or 0,
            info and info("reference_frame")==true and 1 or 0}, ":") .. "|"
    end

    -- Camera and object effects may run in separate Lua VMs. Match the
    -- scene, evaluation, time and reference pass before applying a lens.
    function bus.publish_view(o,g,slot,c,poses)
        if not g or not slot or slot<1 or not c then return end
        local key="Aul2Box_view_"..bus.render_key(o,slot)
        local tag=light_pass(o)
        g[key] = tag..
            table.concat({c.x,c.y,c.z,c.tx,c.ty,c.tz,c.rz or 0,c.d or 0},",")
        -- Keep the eight-number payload used by Mesh3D unchanged.
        if not poses then
            if g[key.."_exposure"] then g[key.."_exposure"]="" end
            return
        end
        local out={}
        for i,p in ipairs(poses) do
            out[i]=table.concat({p.dt,p.x,p.y,p.z,p.tx,p.ty,p.tz,p.ux,p.uy,p.uz,p.rz,p.d},",")
        end
        g[key.."_exposure"]=tag..table.concat(out,";")
    end
    function bus.read_exposure(o,g,slot)
        if not g or not slot or slot<1 then return end
        local s=g["Aul2Box_view_"..bus.render_key(o,slot).."_exposure"]
        local tag=light_pass(o)
        if raw_type(s)~="string" or #s>2048 or s:sub(1,#tag)~=tag then return end
        local result={}
        for row in s:sub(#tag+1):gmatch("[^;]+") do
            local v={}
            for word in row:gmatch("[^,]+") do
                local x=tonumber(word)
                if not x or not (x>=-1e8 and x<=1e8) then return end
                v[#v+1]=x
            end
            if #v~=12 or v[12]<=0 or math.abs(v[1])>1 or
                (#result>0 and v[1]<result[#result].dt) then return end
            result[#result+1]={dt=v[1],x=v[2],y=v[3],z=v[4],tx=v[5],ty=v[6],tz=v[7],
                ux=v[8],uy=v[9],uz=v[10],rz=v[11],d=v[12]}
        end
        if #result==5 and result[3].dt==0 then return result end
    end
    function bus.read_view(o,g,slot)
        if not g or not slot or slot<1 then return end
        local data=g["Aul2Box_view_"..bus.render_key(o,slot)]
        local tag=light_pass(o)
        if raw_type(data)~="string" or #data>512 or data:sub(1,#tag)~=tag then return end
        local v={}
        for part in data:sub(#tag+1):gmatch("[^,]+") do
            local n=tonumber(part)
            if not n or not (n>=-1e8 and n<=1e8) then return end
            v[#v+1]=n
        end
        if #v==8 and v[8]>0 then return v end
    end

    function bus.publish_material_light(o, g, slot, lamp)
        if not g then return end
        local key = "Aul2Box_material_" .. bus.render_key(o,slot)
        local prefix = light_pass(o)
        if not lamp then g[key]=prefix return end
        local data = prefix .. table.concat({lamp.kind,lamp.x,lamp.y,lamp.z,
            lamp.dx,lamp.dy,lamp.dz,lamp.r,lamp.g,lamp.b,lamp.intensity,
            lamp.radius,lamp.falloff,lamp.cone_deg,lamp.softness}, ",")
        lamp.material_packet = data
        g[key] = data
    end

    function bus.material_reader(o, g)
        if not g then return end
        local prefix = light_pass(o)
        return function(slot, lamp)
            local raw = g["Aul2Box_material_" .. bus.render_key(o,slot)]
            if raw_type(raw) ~= "string" or #raw > 640 or raw:sub(1,#prefix) ~= prefix then
                -- Legacy publishers only wrote the in-state slot.
                if lamp and not lamp.material_packet then return lamp end
                return nil
            end
            if raw == prefix then return nil end
            if lamp and lamp.material_packet == raw then return lamp end
            local a = {}
            for token in raw:sub(#prefix+1):gmatch("[^,]+") do
                local v = tonumber(token)
                if not v or not (v > -1e8 and v < 1e8) or #a == 15 then return nil end
                a[#a+1] = v
            end
            if #a ~= 15 then return nil end
            return {kind=a[1],x=a[2],y=a[3],z=a[4],dx=a[5],dy=a[6],dz=a[7],
                r=a[8],g=a[9],b=a[10],intensity=a[11],radius=a[12],falloff=a[13],
                cone_deg=a[14],softness=a[15],material_packet=raw}
        end
    end

    function bus.read_render(kind, o, slot, hold)
        local sub = peek_sub(kind)
        if not sub then return nil end
        local record = sub[bus.render_key(o, slot)]
        if raw_type(record) ~= "table" then return nil end
        if matches_render(record, o) then return record end
        if (hold == true or hold == 1) and (kind == "field" or kind == "proj2d")
            and record.scene == (o.scene_id or 0)
            and record.reference == (o.getinfo and o.getinfo("reference_frame") == true or false)
            and raw_type(record.frame) == "number" and record.frame < render_frame(o) then
            return record
        end
    end

    -- One producer per slot. Copy only numbers and the immutable contact
    -- snapshot. Re-evaluation of the same frame must also clear a missed hit.
    function bus.publish_motion(o, slot, record)
        if not slot or slot<1 or slot>16 then return end
        return bounded_set("motion_link",bus.render_key(o,slot),
            record and bus.stamp_render(record,o) or nil,128)
    end
    function bus.motion(o,slot)
        if not slot or slot<1 or slot>16 then return end
        return bus.read_render("motion_link",o,slot)
    end
    function bus.contact(o,slot)
        local r=bus.motion(o,slot)
        if r and r.hit and r.age and r.age>=0 then return r.hit,r.age end
    end
    function bus.contact_local(o,hit)
        local x=hit.x-(o.x or 0)-(o.ox or 0)
        local y=hit.y-(o.y or 0)-(o.oy or 0)
        local angle=math.rad(o.rz or 0)
        local c,s=math.cos(angle),math.sin(angle)
        local sx,sy=(o.sx or 1)*(o.zoom or 1),(o.sy or 1)*(o.zoom or 1)
        if math.abs(sx)<1e-6 or math.abs(sy)<1e-6 then return 0,0 end
        return (c*x+s*y)/sx+(o.cx or 0),(c*y-s*x)/sy+(o.cy or 0)
    end

    -- TA, fragments, split animation and particle emitters share this reader.
    -- The render-scoped record wins. Never treat a camera/target with the same
    -- slot number as an effect field. Unstamped legacy fields are main-only.
    function bus.effect_field(o, slot)
        if not o or not slot or slot < 1 or slot > 8 then return nil end
        local rec = bus.read_render("field", o, slot)
        if rec then return rec end
        local function read(pool)
            if raw_type(pool) ~= "table" then return nil end
            local v = pool[slot] or pool[tostring(slot)]
            if raw_type(v) == "table" and (v.frame ~= nil or v.batch ~= nil or v.reference ~= nil) then
                if matches_render(v, o) then return v end
            elseif (raw_type(v) == "table" or raw_type(v) == "function")
                and (o.scene_id or 0) == 0 and not (o.getinfo and o.getinfo("reference_frame") == true) then
                return v
            end
        end
        return read(_G._AUL2_TA_FIELDS) or read(peek_sub("ta_fields")) or read(peek_sub("field"))
            or read(peek_sub("fields93")) or read(peek_sub("field93"))
    end

    -- lx/ly/lz are offsets from the object's world origin. Native independent
    -- pieces already carry their own offset. TA callbacks include strength.
    function bus.field_weight(o, rec, lx, ly, lz, i, n)
        if not rec or not o then return nil end
        local r = raw_type(rec)=="table" and rec or nil
        local x,y,z = safe_num(lx,safe_num(o.ox)),safe_num(ly,safe_num(o.oy)),safe_num(lz,safe_num(o.oz))
        if not r or not (r.local_space==true or r.local_space==1) then
            x,y,z=x+safe_num(o.x),y+safe_num(o.y),z+safe_num(o.z)
            if raw_type(o)=="table" and rawget(o,"_aul2_field_x") then
                x,y,z=x+o._aul2_field_x,y+o._aul2_field_y,z+o._aul2_field_z
            end
        end
        local fn = r and (r.eval or r.sample) or rec
        if raw_type(fn)=="function" then
            local ok,w,nx,ny,nz
            if r and (r.eval_takes_obj==true or r.eval_takes_obj==1 or (r.eval and r.eval_takes_obj==nil)) then
                ok,w,nx,ny,nz=pcall(fn,o,x,y,z,i,n)
            else
                ok,w,nx,ny,nz=pcall(fn,x,y,z,safe_num(o.time),i,n)
            end
            if ok and is_finite(w) then return w,nx,ny,nz end
            return nil
        end
        if not r then return nil end
        local rad=safe_num(r.radius or r.rad or r.r)
        if rad<=0 then return nil end
        x,y,z=x-safe_num(r.ax or r.cx or r.x),y-safe_num(r.ay or r.cy or r.y),z-safe_num(r.az or r.cz or r.z)
        local d=math_sqrt(x*x+y*y+z*z)
        local u=saturate((rad-d)/math_max(.001,safe_num(r.fade or r.falloff,rad)))
        local w=u*u*(3-2*u)
        if r.invert==true or r.invert==1 or r.inv==true or r.inv==1 then w=1-w end
        local inv=d>1e-6 and 1/d or 0
        return w*safe_num(r.strength or r.str,1),x*inv,y*inv,z*inv
    end

    function bus.field_delay(o, rec, cfg, u, lx, ly, lz, i, n)
        local mix=saturate(safe_num(cfg.field_mix,1))
        if not rec or mix==0 then return u end
        local w=bus.field_weight(o,rec,lx,ly,lz,i,n)
        if not w then return u end
        w=saturate(math_abs(w))
        if cfg.field_invert==1 or cfg.field_invert==true then w=1-w end
        if cfg.field_mode==1 or cfg.field_mode=="multiply" then w=u*w end
        return u+(w-u)*mix
    end

    function bus.render_buffer(o, slot, luma)
        local record = bus.read_render(luma and "luma_masks" or "buffers", o, slot)
        if record and (not luma or record.valid) and raw_type(record.name) == "string" and record.name ~= "" then
            return record
        end
    end

    -- A named texture can outlive its producer's Lua VM. Only resolve its
    -- canonical cache name when LayerBus stamped this exact scene and pass.
    function bus.shared_texture(o, g, slot)
        if not slot or slot < 1 or slot > 300 then return nil end
        local index = math_floor(slot)
        local key = bus.render_key(o, index)
        local tag = g and g["Aul2Box_shared_" .. key]
        if tag ~= nil then
            if tag == render_frame(o) .. ":" .. (o.getinfo and o.getinfo("rendering_id") or 0) then
                return "cache:aul2_bus_" .. key
            end
            return nil
        end
        local rec = bus.render_buffer(o, index)
        return rec and rec.name
    end

    function bus.raw()
        return ensure_bus()
    end

    function bus.set_color(ch, data)
        return bounded_set("colors", norm_key(ch, MAX_BUS_SLOTS), data, MAX_BUS_SLOTS)
    end

    function bus.get_color(ch)
        local sub = peek_sub("colors")
        if not sub then return nil end
        return sub[norm_key(ch, MAX_BUS_SLOTS)]
    end

    function bus.set_target(slot, x, y, z, frame)
        local key = norm_key(slot, MAX_BUS_SLOTS)
        if x == nil and y == nil and z == nil and frame == nil then
            local sub = peek_sub("cam_targets")
            if sub then sub[key] = nil end
            return nil
        end
        if raw_type(x) == "table" then
            return bounded_set("cam_targets", key, x, MAX_BUS_SLOTS)
        end
        local sub = ensure_sub("cam_targets")
        local fr = (frame ~= nil) and math_floor(safe_num(frame, 0))
            or ((raw_type(obj) == "table" and math_floor(safe_num(obj.frame, 0))) or 0)
        local entry = sub[key]
        if raw_type(entry) == "table" then
            entry.x = safe_num(x, 0.0)
            entry.y = safe_num(y, 0.0)
            entry.z = safe_num(z, 0.0)
            entry.frame = fr
            return entry
        end
        return bounded_set("cam_targets", key, {
            x = safe_num(x, 0.0),
            y = safe_num(y, 0.0),
            z = safe_num(z, 0.0),
            frame = fr,
        }, MAX_BUS_SLOTS)
    end

    function bus.get_target(slot)
        local sub = peek_sub("cam_targets")
        if not sub then return nil end
        return sub[norm_key(slot, MAX_BUS_SLOTS)]
    end

    function bus.set_audio(ch, data)
        return bounded_set("audio", norm_key(ch, MAX_BUS_SLOTS), data, MAX_BUS_SLOTS)
    end

    function bus.get_audio(ch)
        local sub = peek_sub("audio")
        if not sub then return nil end
        return sub[norm_key(ch, MAX_BUS_SLOTS)]
    end

    function bus.set_buffer(slot, meta)
        return bounded_set("buffers", norm_key(slot, MAX_BUS_SLOTS), meta, MAX_BUS_SLOTS)
    end

    function bus.get_buffer(slot)
        local sub = peek_sub("buffers")
        if not sub then return nil end
        return sub[norm_key(slot, MAX_BUS_SLOTS)]
    end

    function bus.luma_cache_name(slot)
        return "cache:aul2_luma_" .. tostring(clamp_int(slot, 1, MAX_LUMA_SLOTS))
    end

    function bus.set_luma(slot, meta)
        return bounded_set("luma_masks", clamp_int(slot, 1, MAX_LUMA_SLOTS), meta, MAX_LUMA_SLOTS)
    end

    function bus.get_luma(slot)
        local sub = peek_sub("luma_masks")
        if not sub then return nil end
        return sub[clamp_int(slot, 1, MAX_LUMA_SLOTS)]
    end

    function bus.set_bone(slot, data)
        return bounded_set("bones", norm_key(slot, MAX_BUS_SLOTS), data, MAX_BUS_SLOTS)
    end

    function bus.get_bone(slot)
        local sub = peek_sub("bones")
        if not sub then return nil end
        return sub[norm_key(slot, MAX_BUS_SLOTS)]
    end

    function bus.set_group(slot, data)
        return bounded_set("groups", norm_key(slot, MAX_BUS_SLOTS), data, MAX_BUS_SLOTS)
    end

    function bus.get_group(slot)
        local sub = peek_sub("groups")
        if not sub then return nil end
        return sub[norm_key(slot, MAX_BUS_SLOTS)]
    end

    function bus.particle_pipe(obj_id, frame, reset)
        local sub = ensure_sub("particle_pipe")
        local key
        if raw_type(obj_id) == "string" and #obj_id > 0 then
            key = obj_id
        elseif is_finite(obj_id) then
            key = obj_id
        else
            key = (raw_type(obj) == "table" and obj.layer) or 1
        end
        local cur_frame = math_floor(safe_num(frame, (raw_type(obj) == "table" and obj.frame) or 0))
        local st = sub[key]
        if st == nil or cur_frame ~= _pp_last_frame then
            _pp_last_frame = cur_frame
            local n = 0
            for _ in pairs(sub) do n = n + 1 end
            local projected = (st == nil) and (n + 1) or n
            if projected > MAX_PARTICLE_ENTRIES then
                for k, v in pairs(sub) do
                    if k ~= key and (raw_type(v) ~= "table" or v.frame ~= cur_frame) then
                        sub[k] = nil
                        n = n - 1
                    end
                end
                projected = (st == nil) and (n + 1) or n
                if projected > MAX_PARTICLE_ENTRIES then
                    for k in pairs(sub) do
                        if k ~= key then
                            sub[k] = nil
                            n = n - 1
                            projected = (st == nil) and (n + 1) or n
                            if projected <= MAX_PARTICLE_ENTRIES then break end
                        end
                    end
                end
            end
        end
        local do_reset = (reset == true) or (raw_type(reset) == "number" and reset ~= 0)
        if raw_type(st) ~= "table" then
            st = { id = key, frame = cur_frame, particles = {}, count = 0 }
            sub[key] = st
        elseif do_reset then
            local parts = (raw_type(st.particles) == "table") and st.particles or {}
            if tclear then
                tclear(parts)
                tclear(st)
            else
                for k in pairs(parts) do parts[k] = nil end
                for k in pairs(st) do st[k] = nil end
            end
            st.id = key
            st.frame = cur_frame
            st.particles = parts
            st.count = 0
        else
            st.frame = cur_frame
        end
        return st
    end

    B.bus = bus
end

-- ============================================================================
-- 14. Native module calls and dispatch receipts

local function native_call(key, method, ...)
    local mod = resolve_bridge(key)
    if not mod then return nil, "module unavailable: " .. tostring(key) end
    local fn = mod[method]
    if raw_type(fn) ~= "function" then
        return nil, "operation unavailable: " .. key .. "." .. method
    end
    return fn(...)
end

local admin = {}
function admin.capabilities(key, ...) return native_call(key, "get_capabilities", ...) end
function admin.status(key, token) return native_call(key, "dispatch_status", token) end
function admin.clear(key, ...) return native_call(key, "clear_cache", ...) end
function admin.check(key, token, submitted)
    local mod = resolve_bridge(key)
    if not mod then return nil, "module unavailable: " .. tostring(key) end
    return B.check_dispatch(mod, token, submitted)
end

-- ============================================================================
-- 15. Oklch Perceptual Color Harmony & WCAG 2.1 Contrast (lazy: aul2_lib.core_ext)

-- ============================================================================
-- 16. LuaJIT 2.1 UTF-8 Safe CJK String Toolkit (lazy: aul2_lib.core_ext)

-- ============================================================================
-- 17. Timeline & Stagger Helpers (B.time)

do
    local tm = {}

    function tm.progress(frame, total, in_f, out_f)
        if not is_finite(frame) or not is_finite(total) then return 0.0 end
        local f = frame
        local tot = total
        local s = safe_num(in_f, 0.0)
        local e = (out_f ~= nil) and safe_num(out_f, tot) or tot
        if out_f ~= nil and e < 0.0 then e = tot + e end
        local span = e - s
        if not (span > 0.0) then
            if e <= 0.0 then return 0.0 end
            return (f >= e) and 1.0 or 0.0
        end
        return saturate((f - s) / span)
    end

    function tm.stagger(t, idx, num, overlap)
        local tt = saturate(safe_num(t, 0.0))
        local n = math_floor(safe_num(num, 1))
        if n <= 1 then return tt end
        local i = clamp(math_floor(safe_num(idx, 0)), 0, n - 1)
        local ov = saturate(safe_num(overlap, 0.5))
        if ov >= 1.0 - 1e-9 then return tt end
        local step_k = 1.0 - ov
        local dur = 1.0 / (1.0 + (n - 1) * step_k)
        local start_t = i * dur * step_k
        return saturate((tt - start_t) / dur)
    end

    function tm.loop(t, period)
        local tt = safe_num(t, 0.0)
        local p = safe_num(period, 1.0)
        if not (p > 0.0) then return 0.0 end
        local r = tt % p
        if not (r >= 0.0 and r < p) then return 0.0 end
        return r
    end

    function tm.pingpong(t, period)
        local tt = safe_num(t, 0.0)
        local p = safe_num(period, 1.0)
        if not (p > 0.0) then return 0.0 end
        local cycle = 2.0 * p
        local m = tt % cycle
        if not (m >= 0.0 and m < cycle) then m = 0.0 end
        if m <= p then return m end
        return cycle - m
    end

    function tm.posterize(t, steps)
        local tt = safe_num(t, 0.0)
        local s = safe_num(steps, 1.0)
        if not (s > 0.0) then return tt end
        return math_floor(tt * s) / s
    end

    B.time = tm
end

function B.capture_framebuffer(o,w,h)
    o = B.bind(o)
    o.copybuffer("object", "framebuffer")
    local sw, sh = o.getpixel()
    if sw == w and sh == h then return end
    if not sw or not sh or sw < 1 or sh < 1 then
        o.clearbuffer("object", w, h)
        return
    end
    local x, y = w * 0.5, h * 0.5
    o.setoption("drawtarget", "tempbuffer", w, h)
    o.clearbuffer("tempbuffer", w, h)
    o.drawpoly({{-x,-y,0,0,0},{x,-y,0,1,0},{x,y,0,1,1},{-x,y,0,0,1}}, 4, 1)
    o.copybuffer("object", "tempbuffer")
    o.setoption("drawtarget", "framebuffer")
end

-- obj.load replaces the object. Keep the original image intact on every
-- path, and never return a cache key left over from a failed load.
-- A number selects the current raw layer. Excluding effects keeps references acyclic.
local loading_layer = false
function B.load_material(o, source)
    if not o.load then return false end
    local ok, loaded
    if type(source) == "number" then
        if loading_layer or not (source >= 1 and source <= 10000) then return false end
        local layer = math.floor(source)
        if layer == o.layer or layer == o.effect_layer then return false end
        loading_layer = true
        ok, loaded = pcall(o.load, "layer", layer, false)
        loading_layer = false
    elseif type(source) == "string" and source ~= "" then
        ok, loaded = pcall(o.load, "image", source)
    end
    return ok and loaded and (o.w or 0) > 0 and (o.h or 0) > 0 or false
end

function B.external_map(o, source, map)
    if not o.copybuffer or not o.load or not source or source == "" then return nil end
    local save = "cache:__aul2_map_original"
    map = map or "cache:__aul2_map_file"
    if not o.copybuffer(save, "object") then return nil end
    local loaded = B.load_material(o, source)
    local mw, mh = o.w, o.h
    local ok, copied = false, false
    if loaded then ok, copied = pcall(o.copybuffer, map, "object") end
    assert(o.copybuffer("object", save), "Cannot restore image after loading material")
    if ok and copied then return map, mw, mh end
end

-- Keep the source selector codes identical across effects. Code 0 loads old project fields.
function B.resolve_map(o, mode, slot, file, layer, cache, old_layer)
    if not mode or mode == 0 then
        if slot and slot > 0 then
            local old = B.bus.render_buffer(o, slot)
            if old then return old.name end
        end
        if old_layer == 1 or old_layer == true then mode = 4
        elseif file and file ~= "" then mode = 3
        elseif slot and slot > 0 then return nil
        else return "object" end
    end
    if mode == 1 then return "object" end
    if mode == 2 then
        local record = slot and slot > 0 and B.bus.render_buffer(o, slot)
        return record and record.name or nil
    end
    if mode == 3 then return B.external_map(o, file, cache) end
    if mode == 4 then return B.external_map(o, layer, cache) end
end

-- ============================================================================
-- 26. Public Lua interfaces. Keep the routes and completion index in sync with Tools/lua_api.py.
do
    local api, common = {}, {}
    B.api, B.common = api, common
    local common_names = [[
        clamp saturate lerp rand01
        motion_time motion_ease ease centripetal_catmull_rom
        hex_to_rgb rgb_to_hex oklab_lerp rgb_to_oklab
        earcut clip_polygon_halfplane quat_from_euler_zyx_deg quat_rotate
        external_map dual_kawase_bloom gpu_dispatch capture_framebuffer
        read_audio_block ring_spectrum dynamics2_new dynamics2_step
    ]]
    local _lazy_common = {}
    for name in common_names:gmatch("%S+") do
        local fn = rawget(B, name)
        if fn ~= nil then
            common[name] = fn
        else
            _lazy_common[#_lazy_common + 1] = name
        end
    end
    B._lazy_common_init = function(install_stub)
        for i = 1, #_lazy_common do
            local name = _lazy_common[i]
            local stub = install_stub(name)
            common[name] = stub
        end
    end
    B._lazy_common_sync = function()
        for i = 1, #_lazy_common do
            local name = _lazy_common[i]
            local real = rawget(B, name)
            if real ~= nil then common[name] = real end
        end
    end

    local input = {}
    local function cache_key(name)
        if raw_type(name) ~= "string" or name == "" then return nil end
        local key = name:sub(1, 6) == "cache:" and name or "cache:" .. name
        if key == "cache:" or key == "cache:__aul2_map_original" then return nil end
        return key
    end
    local function material(source, dest, host)
        host = host or obj
        if not host then return nil, "object unavailable" end
        local key = cache_key(dest)
        if not key then return nil, "invalid cache name" end
        return B.external_map(host, source, key)
    end
    function input.image(path, dest, host)
        if raw_type(path) ~= "string" or path == "" then return nil, "invalid image path" end
        return material(path, dest or "__aul2_source_image", host)
    end
    function input.layer(layer, dest, host)
        if not is_finite(layer) or layer ~= math_floor(layer) or layer < 1 or layer > 10000 then
            return nil, "invalid layer number"
        end
        return material(layer, dest or "__aul2_source_layer", host)
    end
    function input.cache(name, dest, host)
        host = host or obj
        local src, key = cache_key(name), cache_key(dest or "__aul2_source_cache")
        if not src or not key or src == key then return nil, "invalid cache pair" end
        if host and host.copybuffer and host.copybuffer(key, src) then return key end
        return nil, "cache unavailable"
    end

    local fx = {}
    local function dimensions(o)
        if not o or raw_type(o.pixelshader) ~= "function" then return nil end
        local w, h = o.w, o.h
        if is_finite(w) and is_finite(h) and w > 0 and h > 0 then return w, h end
    end
    local function linear(value)
        return (value == true or value == 1) and 1 or 0
    end
    function fx.gaussian(p)
        p = p or {}
        local o = p.obj or obj
        local w,h = dimensions(o)
        if not w or not o.copybuffer then return nil, "image buffer unavailable" end
        local r = safe_num(p.radius, 12)
        local x = clamp(safe_num(p.radius_x, r), 0, 400)
        local y = clamp(safe_num(p.radius_y, r), 0, 400)
        if x == 0 and y == 0 then return true end
        local n = math_floor(clamp(safe_num(p.passes, 2), 1, 3))
        -- Variances add under convolution. Convert linear light only at the ends.
        local sx, sy = x / math_sqrt(n), y / math_sqrt(n)
        if linear(p.fix_size)==0 then
            B.render.expand_object(o,B.render.gaussian_margin(x,n),B.render.gaussian_margin(y,n))
            w,h=o.w,o.h
        end
        local tmp, shader = "cache:__aul2_api_gauss", "gauss_sep_1d@レンズボケ@Aul2Box_Blur"
        if not o.copybuffer(tmp, "object") then return nil, "scratch buffer unavailable" end
        local lin = linear(p.linear)
        for i = 1, n do
            if B.render.pixel(o,shader, tmp, "object", {1/w, 0, sx, i == 1 and lin or 0}, "copy", "clamp") == false then return false end
            if B.render.pixel(o,shader, "object", tmp, {0, 1/h, sy, i == n and 2*lin or 0}, "copy", "clamp") == false then return false end
        end
        return true
    end
    function fx.motion(p)
        p = p or {}
        local o = p.obj or obj
        local w,h = dimensions(o)
        if not w then return nil, "image buffer unavailable" end
        local length = clamp(safe_num(p.length, 48), 0, 4096)
        if length == 0 then return true end
        local angle = (safe_num(p.angle, 0) % 360) * DEG2RAD
        if linear(p.fix_size)==0 then
            local span=length*(.5+.5*math_abs(clamp(safe_num(p.bias,0),-1,1)))
            B.render.expand_object(o,math_abs(math_cos(angle))*span-1e-6,math_abs(math_sin(angle))*span-1e-6)
            w,h=o.w,o.h
        end
        return B.render.pixel(o,"motion_blur_hdr@動感ブラー@Aul2Box_Blur", "object", "object", {
            w,h,2,length,math_cos(angle),math_sin(angle),saturate(safe_num(p.protect, 0.2)),
            math_floor(clamp(safe_num(p.samples, 24), 4, 64)), linear(p.linear),
            safe_num(o.frame, 0),clamp(safe_num(p.bias, 0), -1, 1),0
        }, "copy", "clamp") ~= false
    end
    function fx.vortex(p)
        p = p or {}
        local o = p.obj or obj
        local w,h = dimensions(o)
        if not w then return nil, "image buffer unavailable" end
        local angle = clamp(safe_num(p.strength, 180), -1440, 1440)
        local radius = clamp(safe_num(p.radius, 55), 0, 200)
        if angle == 0 or radius == 0 then return true end
        local x,y,r=math_abs(safe_num(p.x,0)),math_abs(safe_num(p.y,0)),radius*.005*h
        local px,py=0,0
        if linear(p.fix_size)==0 and x<w*.5+r and y<h*.5+r then
            px,py=math_max(0,x+r-w*.5),math_max(0,y+r-h*.5)
        end
        return B.render.canvas_pixel(o,"organic_warps_hdr@光学波紋@Aul2Box_Lens", {"object","object"}, {
            w,h,7,0,radius*0.01,4,0,0,0.5+safe_num(p.x,0)/w,0.5+safe_num(p.y,0)/h,
            1,0,0,0,0,0,0,0,1,1,angle*DEG2RAD,clamp(safe_num(p.falloff,2),0.2,6),0,0
        }, (px>0 or py>0) and "clip" or "clamp",px,py,true) ~= false
    end

    local function handler(provider, name)
        if provider == "lua" then return B[name] end
        if provider == "admin" then return admin[name] end
        if provider == "input" then return input[name] end
        if provider == "fx" then return fx[name] end
        if provider == "shader" then
            return function(options)
                if not B.has_shader() then return nil, "shader unavailable" end
                local p = options or {}
                return B[name](p.target or "object", p.src or "object", p)
            end
        end
        return {provider=provider, method=name, fetch=provider_getters[provider]}
    end

    -- Build only the groups actually used. Forward varargs directly to the
    -- live method, preserving nil holes and multiple returns across the ABI.
    local function group(label, spec)
        local actions
        api[label] = function(action, ...)
            if not actions then
                local map = {}
                for provider, row in spec:gmatch("(%w+) ([^\n]+)") do
                    for pair in row:gmatch("%S+") do
                        local key, method = pair:match("^([%w_]+)=([%w_]+)$")
                        map[key or pair] = handler(provider, method or pair)
                    end
                end
                actions, spec = map, nil
            end
            local call = actions[action]
            if not call then error("unknown " .. label .. " action: " .. tostring(action), 2) end
            if raw_type(call) == "function" then return call(...) end
            local mod = call.fetch()
            if not mod then return nil, "module unavailable: " .. call.provider end
            local fn = mod[call.method]
            if raw_type(fn) ~= "function" then
                return nil, "operation unavailable: " .. call.provider .. "." .. call.method
            end
            return fn(...)
        end
    end

    group("module", [[
        lua has=has_plugin list=caps
        admin capabilities status clear check
    ]])
    group("source", [[
        input image layer cache
        lua framebuffer=capture_framebuffer
        core open=load_image_wic save=save_png directory=dir_list
    ]])
    group("blur", [[
        fx gaussian motion
        shader bokeh=bokeh_catseye shake=inertial_shake_blur
        perfopt prepare=prepare_fast_blur
    ]])
    group("warp", [[
        fx vortex
        shader lens=conformal_lens mobius=conformal_mobius_droste poincare=conformal_poincare_tile
        shader turbulence=curl_turbulence_warp
        core ewa=ewa_warp_rgba mls=mls_warp_rgba
        lua page_curl=page_curl displace=pom_displace
    ]])
    group("composite", [[
        lua laplacian=laplacian_blend pigment=mixbox_blend_gpu poisson=poisson_blend
        core poisson_pixels=poisson_blend_2d
        compkit prepare_laplacian=prepare_laplacian_blend prepare_roto=prepare_bezier_roto prepare_key=prepare_ibk_key
        compkit prepare_denoise=prepare_svgf prepare_depth=prepare_z_defocus prepare_flares=prepare_optical_flares
    ]])
    group("color", [[
        lua from_hex=hex_to_rgb to_hex=rgb_to_hex mix=oklab_lerp delta=ciede2000 kelvin=blackbody_rgb lab=rgb_to_oklab
        lua lch=rgb_to_oklch
        core srgb_to_linear linear_to_srgb rgb_to_oklab oklab_to_rgb rgb_to_oklch oklch_to_rgb rgb_to_jzazbz jzazbz_to_rgb
        core ciede2000 transfer=color_transfer_wasserstein
    ]])
    group("noise", [[
        shader texture=noise_gen
        lua simplex2=simplex2s_2d simplex3=simplex2s_3d curl2 curl3 fbm=fbm3 ridged2 ridged3 worley=worley2
        core blue_noise_2d curl_noise_2d curl_noise_3d curl_noise_3d_batch gabor_noise perlin_worley phasor_noise
        core simplex2s_2d simplex2s_2d_batch simplex2s_3d simplex2s_3d_batch simplex2s_4d turb_jordan turb_swiss
        core worley_smin
    ]])
    group("motion", [[
        lua ease=motion_ease preset=ease bezier=cubic_bezier_ease time=motion_time remaining=motion_remaining
        lua publish=publish_ease slot=motion_slot delay=individual_delay
        core cubic_bezier bezier_lut=vm_bezier_lut batch=vm_motion_batch
    ]])
    group("particle", [[
        lua register=register_particle plexus=plexus_graph
        gfx animation=particle_animation
        core links=proximity_links flight=vm_particle_flight boids_batch=vm_boids_step integrate=vm_particle_integrate create=particle_create emit=particle_emit field=particle_add_field clear_fields=particle_clear_fields
        core collider=particle_set_sdf_collider step=particle_step_frame boids=particle_boids_step sph=particle_sph_step
        core ribbons=particle_build_ribbons sort=particle_sort_depth stats=particle_get_stats hash=particle_state_hash
        core render=particle_render_rgba
        particlefx prepare=prepare_particles prepare_clouds prepare_fire_smoke
    ]])
    group("physics", [[
        core create=phys2d_create body=phys2d_add_body plane=phys2d_add_plane joint=phys2d_add_joint step=phys2d_step
        core bodies=phys2d_get_bodies raycast=phys2d_raycast destroy=phys2d_destroy
    ]])
    group("scene", [[
        core create=pbr_scene_create light=pbr_add_light mesh=pbr_add_mesh primitive=pbr_add_primitive
        core camera=pbr_set_camera render=pbr_render
        lua camera_view=mesh_camera draw=draw_mesh_pbr host_view=host_mesh_view
    ]])
    group("material", [[
        core set=pbr_set_material bake=pbr_bake_sh_from_env ibl=pbr_set_ibl_sh
        lua brdf=ggx_brdf
    ]])
    group("audio", [[
        lua read=read_audio_block normalize=unit_pcm ring=ring_spectrum
        lua level=frame_audio_level media=media_audio tempo=media_tempo block=frame_audio_block
        core analyze=audio_analyze fft=audio_fft cqt=audio_cqt create=audio_mir_create
        audio beats=analyze_wav_beats sample=media_audio_at band=frame_band_rms bus=live_bus lufs=measure_lufs register=soundregister
    ]])
    group("light", [[
        shader bloom=dual_kawase_bloom jimenez=jimenez_bloom halation=film_halation bevel=sdf_bevel_neon
        shader plasma=saber_plasma_sdf shadow=shadow_area_cone glint=sapphire_glint normal=auto_normal relight=relight_25d
        shader rays=god_rays caustics dispersion=spectral_dispersion radiance=radiance_cascades_2d
        lua ssr=ssr_2d ao=gtao_25d
    ]])
    group("filter", [[
        shader sharpen=cas_sharpen vhs=ntsc_vhs_yiq kuwahara=anisotropic_kuwahara
        core classic=classic_filter guided=guided_filter_2d inpaint=inpaint_2d sort=pixel_sort resize=lanczos3_resize_rgba
        core resize_into seam=seam_carve_2d
    ]])
    group("tone", [[
        core aces=tonemap_aces agx=tonemap_agx neutral=tonemap_pbr_neutral batch=tonemap_rgba_batch
        shader texture=agx_tonemap
        colorio prepare=prepare_aces_grade
        colorio open_grade=open_grade_window close_grade=close_grade_window toggle_grade=toggle_grade_window
        colorio grade_visible=is_grade_window_visible grade_slot=get_grade_slot grade_version=get_grade_version
        colorio grade_lut=get_grade_lut_rgba grade_wheels=set_grade_wheels reset_grade=reset_grade_slot export_grade=export_grade_cube
    ]])
    group("palette", [[
        core cluster=kmeans_oklab quantize=palette_quantize dither=dither_ostromoukhov
        shader blue=dither_bluenoise stbn=dither_stbn
    ]])
    group("lut", [[
        core create=lut3d_create_identity load=lut3d_load_cube eval=lut3d_eval export=lut3d_export_strip
        core fill=lut3d_fill_strip apply=lut3d_apply_rgba
        lua parse=parse_cube_lut make=make_procedural_lut upload=upload_lut3d_cache render=apply_lut3d
        gfx prepare=prepare_lut3d set=set_lut3d
    ]])
    group("scope", [[
        colorio stats=get_last_scope_stats preferences=get_project_prefs exr_layers=list_exr_layers prepare=prepare_scopes
        colorio exr_select=set_exr_aov_layer
    ]])
    group("analysis", [[
        core edges=canny_edges_2d components=ccl_label distance=edt_exact features=detect_features_2d skeleton=skeleton_2d
        core persistence=persistence_filter_2d
    ]])
    group("flow", [[
        core compute=flow_dis_compute sample=flow_sample stats=flow_stats warp=flow_warp_rgba
        compkit prepare_retime=prepare_retime_mosh prepare_blur=prepare_rsmb prepare_uv=prepare_smartvector_uv
    ]])
    group("tracking", [[
        core homography=homography_dlt ransac=ransac_homography_2d align=kabsch_align phase=phase_corr_2d
        compkit prepare=prepare_planar_track prepare_stabilizer
        lua project=homography_apply
    ]])
    group("transform", [[
        core dual_quat=dual_quat_sclerp pga=pga_sclerp batch=pga_batch_transform slerp=quat_slerp squad=quat_squad
        lua quat euler=quat_from_euler_zyx_deg rotate=quat_rotate
    ]])
    group("curve", [[
        lua catmull=centripetal_catmull_rom bezier=bezier3_eval derivative=bezier3_deriv length=arc_length_integrate
        lua table=arc_length_table sample=arc_length_eval hobby=hobby_curve
        core create=spline_create distance=spline_eval_arclen nurbs_arclen=vm_nurbs_arclen
    ]])
    group("polygon", [[
        lua triangulate=earcut clip=clip_polygon_halfplane moments=polygon_moments
        core geom_earcut earcut_triangulate cdt=cdt_triangulate_2d boolean=poly2d_boolean voronoi=poly2d_clipped_voronoi
        core hull=poly2d_convex_hull offset=poly2d_offset simplify=poly2d_simplify_rdp inset=poly2d_straight_skeleton_inset
        core orient2d incircle winding_2d winding_3d
    ]])
    group("shape", [[
        core morph=morph_2d hilbert=morph_hilbert_match match=shape_morph_match_2d contour=geom_marching_squares
        core svg=svg_path_parse stroke=stroke_expand_2d
        lua split=split_geometry tiles=draw_split_tiles objects=split_objects
        textvec prepare=prepare_shape prepare_svg=prepare_svg_lottie info=get_file_info
    ]])
    group("text", [[
        core msdf=font_msdf_generate outline=font_outline glyph=glyph_extract
        textvec prepare=prepare_mtsdf_text render_strokes=render_stroke_units split_strokes=split_text_strokes
        lua animate=text_anim glitch=text_glitch beat=text_beat
    ]])
    group("mesh", [[
        core load=pbr_load_obj skin=pbr_skin_dq extrude=extrude_3d bevel=geom_extrude_bevel subdivide=geom_subdivide_loop
        core geodesic=geodesic_heat_2d frames=rmf_bishop_frames
        mesh3d view=capture_view info=get_mesh_info preload=preload_mesh prepare_geometry prepare_render
        mesh3d depth_camera=get_depth_camera scene_light=get_scene_light publish_light=publish_scene_light render_light_3d
    ]])
    group("spatial", [[
        core build=bvh_build raycast=bvh_raycast morton=morton3d_encode hilbert=hilbert3d_encode sample=sdf_sample
        lua distance=sdf_iq2d_prim combine=sdf_iq2d_csg
    ]])
    group("deform", [[
        core create=arap_create solve=arap_solve points=mls_deform_points puppet=puppet_deform
    ]])
    group("ik", [[
        core solve=fabrik_solve limited=ik2d_fabrik_limited two_bone=ik2d_two_bone
    ]])
    group("animation", [[
        core load=vmd_load camera=vmd_get_camera free=vmd_free
        lua entrance=classic_entry grid=grid_entry split=split_entry
    ]])
    group("layout", [[
        core pack=layout_circle_pack graph=layout_graph_fr relax=layout_lloyd_voronoi wfc=wfc_2d
    ]])
    group("path", [[
        core find=path2d_astar crowd=crowd2d_orca_step match=ot_sinkhorn
    ]])
    group("sample", [[
        core sphere=geom_fibonacci_sphere disk=geom_poisson_disk ign r2=r2_seq
    ]])
    group("random", [[
        core pcg=prng_pcg32 philox=prng_philox
        lua uniform=rand01 create=pcg32_new next=pcg32_next float=pcg32_float
    ]])
    group("signal", [[
        core fft=fft2d_forward inverse=fft2d_inverse create=kalman_create update=kalman_update smooth=savgol_filter
        core one_euro_create one_euro_step
    ]])
    group("dynamics", [[
        core create=dynamics2_create step=dynamics2_step
        lua spring=spring_eval new=dynamics2_new advance=dynamics2_step
    ]])
    group("math", [[
        core dual=dual_num_eval eigen=eigen_sym3x3 svd2=svd2x2 svd3=svd3x3 primes=prime_sieve
        lua clamp saturate lerp
    ]])
    group("fluid", [[
        core create=fluid_create inject=fluid_inject obstacle=fluid_set_obstacle step=fluid_step_frame
        core export=fluid_export_rgba stats=fluid_get_stats helmholtz=helmholtz_decompose_2d vortex=vortex_biot_savart
        gfx frame=fluid_frame prepare=prepare_fluid_step
        lua gpu=fluid_gpu_step reaction=gray_scott_step
    ]])
    group("mpm", [[
        core create=mpm_create image=mpm_add_image rect=mpm_add_rect clear=mpm_clear info=mpm_info render=mpm_render
        core step=mpm_step
        particlefx prepare=prepare_mpm_2d
    ]])
    group("xpbd", [[
        core create=xpbd_create cloth=xpbd_add_cloth rigid=xpbd_add_rigid soft=xpbd_add_softbody
        core fracture=xpbd_fracture_voronoi vertices=xpbd_get_cloth_verts body=xpbd_get_rigid poly=xpbd_get_rigid_poly hash=xpbd_state_hash
        core step=xpbd_step_frame
    ]])
    group("gpu", [[
        lua dispatch=gpu_dispatch params=native_params
        gfx prepare_agx_spectral prepare_jfa_sdf prepare_kawase_bloom prepare_kuwahara prepare_radiance_cascades
        gfx prepare_spectrum prepare_chain prepare_quads prepare_shader prepare_builtin
        gfx history_has prepare_history_fetch prepare_history_push prepare_param_cache_fetch prepare_param_cache_store
        gfx lens_preset clear_vram=clear_vram_cache
    ]])
    group("smart", [[
        smartfx inspect=inspect_model prepare_anime4k prepare_denoise prepare_depth_relight prepare_frame_interp
        smartfx prepare_inpaint prepare_matting
    ]])
    group("fast", [[
        perfopt prepare_anime4k prepare_cas prepare_glow=prepare_fast_glow prepare_outline=prepare_fast_outline
        perfopt prepare_noise_grain prepare_oklab_key
    ]])
    group("metrics", [[
        perfopt histogram=get_last_histogram stats=get_last_stats read=get_metrics prepare=prepare_stats purge=purge_caches
        perfopt time=qpc_us alert=record_alert record=record_metric
    ]])
    group("resource", [[
        core destroy is_valid wrap=wrap_handle count=handle_count info stats purge=purge_cache sse2=set_force_sse2
        core budget=set_ram_budget
    ]])
    group("clipboard", [[
        core get=clipboard_get set=clipboard_set
    ]])

    local shortcuts = "blur warp composite color noise motion particle physics scene material audio source"
    for name in shortcuts:gmatch("%S+") do B[name] = api[name] end
end

-- Unified Interconnected Engine Components (lazy-loaded, zero global leaks)
do
    local engine_cache = {}
    local function load_engine_field(mod_name, field_name)
        local key = mod_name .. "." .. field_name
        local cached = engine_cache[key]
        if cached ~= nil then return cached or nil end
        local ok, mod = pcall(require, mod_name)
        if ok and type(mod) == "table" and type(mod[field_name]) == "table" then
            engine_cache[key] = mod[field_name]
            return mod[field_name]
        end
        engine_cache[key] = false
        return nil
    end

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

    local engine_proxy = setmetatable({}, {
        __index = function(_, k)
            local spec = engine_specs[k]
            if spec then return load_engine_field(spec[1], spec[2]) end
            return nil
        end
    })
    B.engine = engine_proxy

    for k, spec in pairs(engine_specs) do
        if rawget(B, k) == nil then
            local mname, fname = spec[1], spec[2]
            B[k] = setmetatable({}, {
                __index = function(_, fn)
                    local tbl = load_engine_field(mname, fname)
                    return tbl and tbl[fn] or nil
                end
            })
        end
    end
end

-- ============================================================================
-- 27. Transparent On-Demand Lazy Submodule Loader (Script/aul2_lib/*.lua)
do
    local _LAZY_MAP = {
        -- aul2_lib.curves3d
        pga = "curves3d",
        rmf_double_reflection = "curves3d", bishop_frame = "curves3d", rmf_frames = "curves3d",
        nurbs = "curves3d", clothoid = "curves3d", taubin_smooth = "curves3d", conformal = "curves3d",
        centripetal_catmull_rom = "curves3d", catmull_rom_eval = "curves3d",
        bezier3_eval = "curves3d", bezier3_deriv = "curves3d",
        bezier3_arc_length = "curves3d", bezier3_invert_arc_length = "curves3d",
        arc_length_integrate = "curves3d", arc_length_table = "curves3d", arc_length_eval = "curves3d",
        one_euro_new = "curves3d", one_euro_step = "curves3d",
        spectrum_begin_frame = "curves3d", spectrum_push = "curves3d",
        fabrik_solve = "curves3d", build_spline_evaluator = "curves3d",

        -- aul2_lib.shader_pipe
        gpu_chain = "shader_pipe", gpu_pipeline = "shader_pipe", gpu_dispatch = "shader_pipe",
        jfa_sdf = "shader_pipe", radiance_cascades_2d = "shader_pipe",
        dual_kawase_bloom = "shader_pipe", jimenez_bloom = "shader_pipe",
        cas_sharpen = "shader_pipe", film_halation = "shader_pipe",
        bokeh_catseye = "shader_pipe", dither_stbn = "shader_pipe",
        laplacian_blend = "shader_pipe", sdf_bevel_neon = "shader_pipe",
        conformal_mobius_droste = "shader_pipe", conformal_poincare_tile = "shader_pipe",
        saber_plasma_sdf = "shader_pipe", shadow_area_cone = "shader_pipe",
        sapphire_glint = "shader_pipe", inertial_shake_blur = "shader_pipe",
        ntsc_vhs_yiq = "shader_pipe", anisotropic_kuwahara = "shader_pipe",
        auto_normal = "shader_pipe", relight_25d = "shader_pipe",
        god_rays = "shader_pipe", caustics = "shader_pipe",
        ssr_2d = "shader_pipe", gtao_25d = "shader_pipe",
        spectral_dispersion = "shader_pipe", agx_tonemap = "shader_pipe",
        noise_gen = "shader_pipe", curl_turbulence_warp = "shader_pipe",
        dither_bluenoise = "shader_pipe", mls_deform = "shader_pipe",
        conformal_lens = "shader_pipe", pom_displace = "shader_pipe",
        page_curl = "shader_pipe", flow_advect = "shader_pipe",
        parse_cube_lut = "shader_pipe", make_procedural_lut = "shader_pipe",
        upload_lut3d_cache = "shader_pipe", apply_lut3d = "shader_pipe",
        fluid_gpu_prepare = "shader_pipe", fluid_gpu_step = "shader_pipe", gray_scott_step = "shader_pipe",
        raymarch_3d = "shader_pipe",

        -- aul2_lib.geom2d
        poly = "geom2d", vec2 = "geom2d", mat2d = "geom2d", mat3 = "geom2d",
        aabb2 = "geom2d", obb2 = "geom2d", rect = "geom2d",
        bezier2 = "geom2d", hobby_curve = "geom2d", sdf = "geom2d",
        mixbox = "geom2d", oklch_gamut_clip = "geom2d", blend2d = "geom2d",
        layout2d = "geom2d", geom2d_extra = "geom2d",
        svg_path_parse = "geom2d", stroke_expand_2d = "geom2d",
        fft2d_forward = "geom2d", fft2d_inverse = "geom2d", phase_corr_2d = "geom2d",
        guided_filter_2d = "geom2d", canny_edges_2d = "geom2d",
        detect_features_2d = "geom2d", ransac_homography_2d = "geom2d",
        inpaint_2d = "geom2d", skeleton_2d = "geom2d", seam_carve_2d = "geom2d",
        ik2d_two_bone = "geom2d", ik2d_fabrik_limited = "geom2d",
        path2d_astar = "geom2d", crowd2d_orca_step = "geom2d",
        blue_noise_2d = "geom2d", blue_noise_mask_2d = "geom2d", wfc_2d = "geom2d", phys2d = "geom2d",
        sdf_iq2d_prim = "geom2d", sdf_iq2d_csg = "geom2d",
        mixbox_blend_gpu = "geom2d", guided_filter_gpu = "geom2d",
        page_curl_lit = "geom2d",

        -- aul2_lib.particle_rt
        particle_sources = "particle_rt", particle_effects = "particle_rt", resolve_particle_pairs = "particle_rt",
        register_particle = "particle_rt", plexus_graph = "particle_rt", getcolor = "particle_rt",
        particle_graph_clearance = "particle_rt", particle_integrate_pass2 = "particle_rt",

        -- aul2_lib.text_anim
        draw_split_tiles = "text_anim", ga_member = "text_anim", ga_motion = "text_anim",
        legacy_rank = "text_anim", ta_track = "text_anim",
        text_anim = "text_anim", grid_entry = "text_anim",
        split_entry = "text_anim", classic_entry = "text_anim",
        split_geometry = "text_anim", split_objects = "text_anim",
        split_delay_disabled = "text_anim", piece_order = "text_anim",
        individual_delay = "text_anim", text_beat = "text_anim", text_glitch = "text_anim",

        -- aul2_lib.mesh_shapes
        focus_plane = "mesh_shapes", mesh_camera = "mesh_shapes",
        mesh_template = "mesh_shapes", draw_mesh_pbr = "mesh_shapes",
        host_mesh_view = "mesh_shapes", fluid_source = "mesh_shapes",
        sdf_mesh = "mesh_shapes", paint_motion = "mesh_shapes",
        circular_layout = "mesh_shapes", kinetic_shapes = "mesh_shapes",
        sequential_shapes = "mesh_shapes",

        -- aul2_lib.audio_rt
        media_files = "audio_rt", ring_spectrum = "audio_rt",
        frame_audio_block = "audio_rt", media_tempo = "audio_rt",
        media_audio = "audio_rt", frame_audio_level = "audio_rt",
        orb_shell_spectrum = "audio_rt",

        -- aul2_lib.opt
        opt = "opt",
        _HAS_STRING_BUFFER = "opt", _HAS_JIT_UTIL = "opt", _HAS_JIT_PROFILE = "opt",

        -- aul2_lib.core_ext
        fibonacci_sphere = "core_ext", homography_apply = "core_ext", solve_homography_dlt = "core_ext",
        SpatialHashGrid = "core_ext", morton3d = "core_ext",
        clip_polygon_halfplane = "core_ext", polygon_moments = "core_ext", earcut = "core_ext",
        is_prime = "core_ext", prime_nth = "core_ext", prime_count = "core_ext", primes_upto = "core_ext",
        mpm = "core_ext", geodesic_heat = "core_ext", helmholtz_decompose = "core_ext",
        poisson_blend = "core_ext", winding_2d = "core_ext", orient2d = "core_ext",
        incircle = "core_ext", persistence_filter = "core_ext",
        harmony = "core_ext", utf8 = "core_ext",
    }

    local _RENDER_LAZY = {
        color_batch = "particle_rt",
        emitter_route = "particle_rt",
        flat_particles = "particle_rt",
        spectrum = "audio_rt",
    }

    local _BUS_LAZY = {
        parallax = "bus_fx",
        follow_layout = "bus_fx",
        virtual_group = "bus_fx",
        layout_slot = "bus_fx",
    }

    local _MOD_KEYS = {}
    for k, m in pairs(_LAZY_MAP) do
        local list = _MOD_KEYS[m]
        if not list then list = {}; _MOD_KEYS[m] = list end
        list[#list + 1] = k
    end

    local _H = {
        min_safe = min_safe, max_safe = max_safe, clamp = clamp, saturate = saturate,
        is_finite = is_finite, safe_num = safe_num, fast_div = fast_div, lerp = lerp,
        in_bounds = in_bounds, in_bounds1 = in_bounds1, smoothstep = smoothstep,
        cbrt = cbrt, vec3_normalize = vec3_normalize, vec3_cross = vec3_cross,
        band = band, bor = bor, bxor = bxor, bnot = bnot, lshift = lshift, rshift = rshift, arshift = arshift,
        tobit = tobit, shift = shift, bxor32 = bxor32, rshift32 = rshift32, umul32 = umul32,
        motion_batch = motion_batch, safe_clamp = safe_clamp,
        jit = jit, ffi = ffi, tnew = tnew, tclear = tclear, safe_require = safe_require,
        HAS_JIT = HAS_JIT, HAS_FFI = HAS_FFI, HAS_BIT = HAS_BIT,
    }

    local _loaded_mods = {}
    local _lazy_stubs = {}
    local _sync_common = B._lazy_common_sync
    local _init_common = B._lazy_common_init
    B._lazy_common_sync = nil
    B._lazy_common_init = nil

    local function _try_loadfile(path)
        if raw_type(loadfile) ~= "function" then return nil end
        local chunk = loadfile(path)
        if raw_type(chunk) == "function" then
            local ok, res = pcall(chunk)
            if ok and raw_type(res) == "function" then return res end
        end
        return nil
    end

    local function _resolve_submod(mod)
        local req_name = "aul2_lib." .. mod
        local pkg = _G.package
        if raw_type(pkg) == "table" and raw_type(pkg.loaded) == "table" then
            local cached = pkg.loaded[req_name]
            if raw_type(cached) == "function" then return cached end
        end
        if has_require then
            local ok, res = pcall(require, req_name)
            if ok and raw_type(res) == "function" then return res end
        end
        local loader
        local g_obj = _G.obj
        if raw_type(g_obj) == "table" and raw_type(g_obj.getinfo) == "function" then
            local ok_sp, sp = pcall(g_obj.getinfo, "script_path")
            if ok_sp and raw_type(sp) == "string" and sp ~= "" then
                sp = sp:gsub("[/\\]+$", "")
                loader = _try_loadfile(sp .. "/aul2_lib/" .. mod .. ".lua")
                if not loader then
                    local par = sp:gsub("[/\\][^/\\]+$", "")
                    if par ~= "" and par ~= sp then
                        loader = _try_loadfile(par .. "/aul2_lib/" .. mod .. ".lua")
                    end
                end
            end
        end
        if not loader then
            loader = _try_loadfile("Script/aul2_lib/" .. mod .. ".lua")
                  or _try_loadfile("aul2_lib/" .. mod .. ".lua")
                  or _try_loadfile("../Script/aul2_lib/" .. mod .. ".lua")
        end
        if loader and raw_type(pkg) == "table" and raw_type(pkg.loaded) == "table" then
            pkg.loaded[req_name] = loader
        end
        return loader
    end

    local function _load_submod(mod)
        if _loaded_mods[mod] then return true end
        local loader = _resolve_submod(mod)
        if raw_type(loader) ~= "function" then return false end
        _loaded_mods[mod] = true
        -- Preserve any pre-existing test/user monkey-patches on B, B.render, or B.bus
        local saved_b, saved_r, saved_bus
        local keys = _MOD_KEYS[mod]
        if keys then
            for i = 1, #keys do
                local k = keys[i]
                local cur = rawget(B, k)
                if cur ~= nil then
                    if cur == _lazy_stubs[k] then
                        rawset(B, k, nil)
                    else
                        if not saved_b then saved_b = {} end
                        saved_b[k] = cur
                    end
                end
            end
        end
        if raw_type(B.render) == "table" then
            for rk, rmod in pairs(_RENDER_LAZY) do
                if rmod == mod then
                    local cur = rawget(B.render, rk)
                    if cur ~= nil then
                        if not saved_r then saved_r = {} end
                        saved_r[rk] = cur
                    end
                end
            end
        end
        if raw_type(B.bus) == "table" then
            for bk, bmod in pairs(_BUS_LAZY) do
                if bmod == mod then
                    local cur = rawget(B.bus, bk)
                    if cur ~= nil then
                        if not saved_bus then saved_bus = {} end
                        saved_bus[bk] = cur
                    end
                end
            end
        end
        -- Guard recursive imports during initialization. An exception must not
        -- publish partially bound functions or make the next lookup a no-op.
        local ok, failure = pcall(loader, B, _H)
        if not ok then
            _loaded_mods[mod] = nil
            if keys then
                for i = 1, #keys do
                    local k = keys[i]
                    rawset(B, k, _lazy_stubs[k])
                end
            end
            if raw_type(B.render) == "table" then
                for rk, rmod in pairs(_RENDER_LAZY) do
                    if rmod == mod then rawset(B.render, rk, nil) end
                end
            end
            if raw_type(B.bus) == "table" then
                for bk, bmod in pairs(_BUS_LAZY) do
                    if bmod == mod then rawset(B.bus, bk, nil) end
                end
            end
        end
        if saved_b then
            for k, v in pairs(saved_b) do rawset(B, k, v) end
        end
        if saved_r then
            for rk, v in pairs(saved_r) do rawset(B.render, rk, v) end
        end
        if saved_bus then
            for bk, v in pairs(saved_bus) do rawset(B.bus, bk, v) end
        end
        if _sync_common then _sync_common() end
        if not ok then error(failure, 0) end
        return true
    end

    if _init_common then
        _init_common(function(name)
            local stub
            stub = function(...)
                local mod = _LAZY_MAP[name]
                if mod then _load_submod(mod) end
                local real = rawget(B, name)
                if raw_type(real) ~= "function" or real == stub then
                    error("aul2box: failed to lazy-load " .. name, 2)
                end
                return real(...)
            end
            _lazy_stubs[name] = stub
            rawset(B, name, stub)
            return stub
        end)
    end

    setmt(B, {
        __index = function(t, k)
            local mod = _LAZY_MAP[k]
            if mod and _load_submod(mod) then
                return rawget(t, k)
            end
            return nil
        end
    })

    if raw_type(B.render) == "table" then
        setmt(B.render, {
            __index = function(t, k)
                local mod = _RENDER_LAZY[k]
                if mod and _load_submod(mod) then
                    return rawget(t, k)
                end
                return nil
            end
        })
    end

    if raw_type(B.bus) == "table" then
        setmt(B.bus, {
            __index = function(t, k)
                local mod = _BUS_LAZY[k]
                if mod and _load_submod(mod) then
                    return rawget(t, k)
                end
                return nil
            end
        })
    end
    function B.lib(name)
        if raw_type(name) ~= "string" or name == "" then return nil end
        local req_name = "aul2_lib." .. name
        local pkg = _G.package
        if raw_type(pkg) == "table" and raw_type(pkg.loaded) == "table" then
            local cached = pkg.loaded[req_name]
            if raw_type(cached) == "table" then return cached end
        end
        if has_require then
            local ok, res = pcall(require, req_name)
            if ok and raw_type(res) == "table" then return res end
        end
        local rel = "/aul2_lib/" .. name .. ".lua"
        local function try_tbl(path)
            if raw_type(loadfile) ~= "function" then return nil end
            local ch = loadfile(path)
            if raw_type(ch) == "function" then
                local ok, res = pcall(ch)
                if ok and raw_type(res) == "table" then return res end
            end
            return nil
        end
        local mod
        local g_obj = _G.obj
        if raw_type(g_obj) == "table" and raw_type(g_obj.getinfo) == "function" then
            local ok_sp, sp = pcall(g_obj.getinfo, "script_path")
            if ok_sp and raw_type(sp) == "string" and sp ~= "" then
                sp = sp:gsub("[/\\]+$", "")
                mod = try_tbl(sp .. rel)
                if not mod then
                    local par = sp:gsub("[/\\][^/\\]+$", "")
                    if par ~= "" and par ~= sp then
                        mod = try_tbl(par .. rel)
                    end
                end
            end
        end
        if not mod then
            mod = try_tbl("Script" .. rel)
               or try_tbl("aul2_lib/" .. name .. ".lua")
               or try_tbl("../Script" .. rel)
        end
        if mod and raw_type(pkg) == "table" and raw_type(pkg.loaded) == "table" then
            pkg.loaded[req_name] = mod
        end
        return mod
    end

    function B.shared_fx()
        return B.lib("shared_fx")
    end
end

return B

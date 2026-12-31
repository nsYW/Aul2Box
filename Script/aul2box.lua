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

local jit         = raw_type(_G.jit)=="table" and _G.jit or safe_require("jit")
local jit_opt     = raw_type(jit)=="table" and jit.opt or safe_require("jit.opt")
local jit_util    = safe_require("jit.util")
local jit_profile = safe_require("jit.profile")
local ffi         = safe_require("ffi")
local bit         = safe_require("bit")
local tnew        = safe_require("table.new")
local tclear      = safe_require("table.clear")
local strbuf      = safe_require("string.buffer")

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
B._HAS_STRING_BUFFER = (strbuf ~= nil)
B._HAS_JIT_UTIL      = (jit_util ~= nil)
B._HAS_JIT_PROFILE   = (jit_profile ~= nil)

local CT_F32_ARR = HAS_FFI and ffi.typeof("float[?]")    or nil
local CT_F64_ARR = HAS_FFI and ffi.typeof("double[?]")   or nil
local CT_I32_ARR = HAS_FFI and ffi.typeof("int32_t[?]")  or nil
local CT_U32_ARR = HAS_FFI and ffi.typeof("uint32_t[?]") or nil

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
    local field_provider, field_supported, grid_supported, look_provider, look_supported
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
        field_provider, field_supported, grid_supported = nil, nil, nil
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
    function render.field(host, require_grid)
        local mod = resolve("particlefx", host)
        if not mod then return nil end
        if field_provider ~= mod then
            local ok, caps = pcall(mod.get_capabilities)
            if not ok or raw_type(caps) ~= "table" then return nil end
            field_provider, field_supported = mod, caps.has_particle_field == 1
            grid_supported = caps.has_getcolor_grid == 1
        end
        return field_supported and (not require_grid or grid_supported) and mod or nil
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
-- 4. 3D Projective Geometric Algebra R_{3,0,1} Motor (B.pga)

do
    local pga = {}
    local Motor = {}
    Motor.__index = Motor

    local function motor_new(s, e23, e31, e12, e01, e02, e03, e0123)
        return setmt({
            s     = s     or 1.0,
            e23   = e23   or 0.0,
            e31   = e31   or 0.0,
            e12   = e12   or 0.0,
            e01   = e01   or 0.0,
            e02   = e02   or 0.0,
            e03   = e03   or 0.0,
            e0123 = e0123 or 0.0,
        }, Motor)
    end
    pga.new = motor_new
    pga.Motor = Motor

    function pga.identity()
        return motor_new(1.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0)
    end

    local function motor_mul(m1, m2)
        local s1, a1, a2, a3, b1, b2, b3, p1 = m1.s, m1.e23, m1.e31, m1.e12, m1.e01, m1.e02, m1.e03, m1.e0123
        local s2, c1, c2, c3, d1, d2, d3, p2 = m2.s, m2.e23, m2.e31, m2.e12, m2.e01, m2.e02, m2.e03, m2.e0123
        local s3 = s1 * s2 - (a1 * c1 + a2 * c2 + a3 * c3)
        local r1 = s1 * c1 + s2 * a1 - (a2 * c3 - a3 * c2)
        local r2 = s1 * c2 + s2 * a2 - (a3 * c1 - a1 * c3)
        local r3 = s1 * c3 + s2 * a3 - (a1 * c2 - a2 * c1)
        local q1 = s1 * d1 + s2 * b1 - p1 * c1 - p2 * a1 - (a2 * d3 - a3 * d2) - (b2 * c3 - b3 * c2)
        local q2 = s1 * d2 + s2 * b2 - p1 * c2 - p2 * a2 - (a3 * d1 - a1 * d3) - (b3 * c1 - b1 * c3)
        local q3 = s1 * d3 + s2 * b3 - p1 * c3 - p2 * a3 - (a1 * d2 - a2 * d1) - (b1 * c2 - b2 * c1)
        local p3 = s1 * p2 + s2 * p1 + (a1 * d1 + a2 * d2 + a3 * d3) + (b1 * c1 + b2 * c2 + b3 * c3)
        return motor_new(s3, r1, r2, r3, q1, q2, q3, p3)
    end
    pga.mul = motor_mul
    Motor.__mul = motor_mul

    local function motor_rev(m)
        return motor_new(m.s, -m.e23, -m.e31, -m.e12, -m.e01, -m.e02, -m.e03, m.e0123)
    end
    pga.rev = motor_rev
    Motor.rev = motor_rev

    local function motor_dual(m)
        return motor_new(m.e0123, m.e01, m.e02, m.e03, m.e23, m.e31, m.e12, m.s)
    end
    pga.dual = motor_dual
    Motor.dual = motor_dual

    -- Exact Study normalization: projects M onto M * ~M = 1
    local function motor_norm(m)
        local s, a1, a2, a3, b1, b2, b3, p = m.s, m.e23, m.e31, m.e12, m.e01, m.e02, m.e03, m.e0123
        local alpha = s * s + a1 * a1 + a2 * a2 + a3 * a3
        if not (alpha > 1e-24) then
            return motor_new(1.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0)
        end
        local inv_sqrt = 1.0 / math_sqrt(alpha)
        local beta = s * p - (a1 * b1 + a2 * b2 + a3 * b3)
        local r4 = -beta * inv_sqrt / alpha
        return motor_new(
            inv_sqrt * s,
            inv_sqrt * a1,
            inv_sqrt * a2,
            inv_sqrt * a3,
            inv_sqrt * b1 - r4 * a1,
            inv_sqrt * b2 - r4 * a2,
            inv_sqrt * b3 - r4 * a3,
            inv_sqrt * p + r4 * s
        )
    end
    pga.norm = motor_norm
    pga.normalize = motor_norm
    Motor.norm = motor_norm
    Motor.normalize = motor_norm

    -- From translation (tx,ty,tz) + Hamilton quaternion (qw,qx,qy,qz) [applied R then T]
    -- Also accepts (tx,ty,tz, qx,qy,qz,qw) or (tx,ty,tz, rx_deg,ry_deg,rz_deg) when 6 args given
    function pga.from_trs(tx, ty, tz, a, b, c, d)
        tx = safe_num(tx, 0.0); ty = safe_num(ty, 0.0); tz = safe_num(tz, 0.0)
        local qw, qx, qy, qz
        if d ~= nil then
            -- 7 args: tx, ty, tz, qx, qy, qz, qw
            qx, qy, qz, qw = safe_num(a, 0.0), safe_num(b, 0.0), safe_num(c, 0.0), safe_num(d, 1.0)
        elseif a ~= nil then
            -- 6 args: tx, ty, tz, rx_deg, ry_deg, rz_deg (Euler ZYX degrees)
            qw, qx, qy, qz = B.quat_from_euler_zyx_deg(safe_num(a, 0.0), safe_num(b, 0.0), safe_num(c, 0.0))
        else
            qw, qx, qy, qz = 1.0, 0.0, 0.0, 0.0
        end
        qw, qx, qy, qz = B.quat_normalize(qw, qx, qy, qz)
        local s = qw
        local a1, a2, a3 = -qx, -qy, -qz
        local b1 = -0.5 * (s * tx + (a2 * tz - a3 * ty))
        local b2 = -0.5 * (s * ty + (a3 * tx - a1 * tz))
        local b3 = -0.5 * (s * tz + (a1 * ty - a2 * tx))
        local p  = -0.5 * (a1 * tx + a2 * ty + a3 * tz)
        return motor_new(s, a1, a2, a3, b1, b2, b3, p)
    end

    function pga.from_axis_angle_trans(ax, ay, az, rad, tx, ty, tz)
        local qw, qx, qy, qz = B.quat_from_axis_angle(safe_num(ax, 0.0), safe_num(ay, 1.0), safe_num(az, 0.0), safe_num(rad, 0.0))
        return pga.from_trs(tx or 0.0, ty or 0.0, tz or 0.0, qx, qy, qz, qw)
    end

    function pga.to_quat_trans(m)
        local s, a1, a2, a3, b1, b2, b3, p = m.s, m.e23, m.e31, m.e12, m.e01, m.e02, m.e03, m.e0123
        local tx = 2.0 * (-s * b1 - p * a1 + (a2 * b3 - a3 * b2))
        local ty = 2.0 * (-s * b2 - p * a2 + (a3 * b1 - a1 * b3))
        local tz = 2.0 * (-s * b3 - p * a3 + (a1 * b2 - a2 * b1))
        return s, -a1, -a2, -a3, tx, ty, tz
    end
    Motor.to_quat_trans = pga.to_quat_trans

    -- Returns 16-element row-major 4x4 column-vector rigid matrix {r00,r01,r02,tx, ...}
    function pga.to_mat4(m)
        local s, a1, a2, a3, b1, b2, b3, p = m.s, m.e23, m.e31, m.e12, m.e01, m.e02, m.e03, m.e0123
        local x, y, z = -a1, -a2, -a3
        local tx = 2.0 * (-s * b1 - p * a1 + (a2 * b3 - a3 * b2))
        local ty = 2.0 * (-s * b2 - p * a2 + (a3 * b1 - a1 * b3))
        local tz = 2.0 * (-s * b3 - p * a3 + (a1 * b2 - a2 * b1))
        return {
            1.0 - 2.0 * (y * y + z * z), 2.0 * (x * y - s * z),       2.0 * (x * z + s * y),       tx,
            2.0 * (x * y + s * z),       1.0 - 2.0 * (x * x + z * z), 2.0 * (y * z - s * x),       ty,
            2.0 * (x * z - s * y),       2.0 * (y * z + s * x),       1.0 - 2.0 * (x * x + y * y), tz,
            0.0,                         0.0,                         0.0,                         1.0,
        }
    end
    Motor.to_mat4 = pga.to_mat4

    -- 18-FLOP fused sandwich product X' = M X ~M for 3D point
    function pga.transform_point(m, px, py, pz)
        local s, a1, a2, a3, b1, b2, b3, p = m.s, m.e23, m.e31, m.e12, m.e01, m.e02, m.e03, m.e0123
        local ux = (a2 * pz - a3 * py) - s * px + b1
        local uy = (a3 * px - a1 * pz) - s * py + b2
        local uz = (a1 * py - a2 * px) - s * pz + b3
        return
            px + 2.0 * ((a2 * uz - a3 * uy) - s * b1 - p * a1),
            py + 2.0 * ((a3 * ux - a1 * uz) - s * b2 - p * a2),
            pz + 2.0 * ((a1 * uy - a2 * ux) - s * b3 - p * a3)
    end
    Motor.transform_point = pga.transform_point

    function pga.transform_dir(m, vx, vy, vz)
        local s, a1, a2, a3 = m.s, m.e23, m.e31, m.e12
        local ux = (a2 * vz - a3 * vy) - s * vx
        local uy = (a3 * vx - a1 * vz) - s * vy
        local uz = (a1 * vy - a2 * vx) - s * vz
        return
            vx + 2.0 * (a2 * uz - a3 * uy),
            vy + 2.0 * (a3 * ux - a1 * uz),
            vz + 2.0 * (a1 * uy - a2 * ux)
    end
    Motor.transform_dir = pga.transform_dir

    -- Closed-form singularity-free exp(B) -> Motor (accepts 6 scalars or bivector table)
    local function motor_exp(w1, w2, w3, v1, v2, v3)
        if raw_type(w1) == "table" then
            local b = w1
            w1 = b.e23 or b[1] or 0.0
            w2 = b.e31 or b[2] or 0.0
            w3 = b.e12 or b[3] or 0.0
            v1 = b.e01 or b[4] or 0.0
            v2 = b.e02 or b[5] or 0.0
            v3 = b.e03 or b[6] or 0.0
        else
            w1 = safe_num(w1, 0.0); w2 = safe_num(w2, 0.0); w3 = safe_num(w3, 0.0)
            v1 = safe_num(v1, 0.0); v2 = safe_num(v2, 0.0); v3 = safe_num(v3, 0.0)
        end
        local phi2 = w1 * w1 + w2 * w2 + w3 * w3
        local phi  = math_sqrt(phi2)
        local gam  = w1 * v1 + w2 * v2 + w3 * v3
        local sc, eta, cphi
        if phi < 1e-3 then
            local phi4 = phi2 * phi2
            cphi = 1.0 - 0.5 * phi2 + phi4 * (1.0 / 24.0)
            sc   = 1.0 - phi2 * (1.0 / 6.0) + phi4 * (1.0 / 120.0)
            eta  = (1.0 / 3.0) - phi2 * (1.0 / 30.0) + phi4 * (1.0 / 840.0)
        else
            local sphi = math_sin(phi)
            cphi = math_cos(phi)
            sc   = sphi / phi
            eta  = (sphi - phi * cphi) / (phi2 * phi)
        end
        local ge = gam * eta
        return motor_new(
            cphi,
            sc * w1,
            sc * w2,
            sc * w3,
            sc * v1 - ge * w1,
            sc * v2 - ge * w2,
            sc * v3 - ge * w3,
            gam * sc
        )
    end
    pga.exp = motor_exp

    -- Closed-form singularity-free log(M) -> {e23,e31,e12,e01,e02,e03} (zero 0/0 at theta->0 and pi)
    local function motor_log(m)
        local s, a1, a2, a3, b1, b2, b3, p = m.s, m.e23, m.e31, m.e12, m.e01, m.e02, m.e03, m.e0123
        if s < 0.0 then
            s, a1, a2, a3, b1, b2, b3, p = -s, -a1, -a2, -a3, -b1, -b2, -b3, -p
        end
        local a2_sq = a1 * a1 + a2 * a2 + a3 * a3
        local a     = math_sqrt(a2_sq)
        local phi   = math_atan2(a, s)
        local invsinc, zeta
        if phi < 1e-3 then
            local phi2 = phi * phi
            local phi4 = phi2 * phi2
            invsinc = 1.0 + phi2 * (1.0 / 6.0) + phi4 * (7.0 / 360.0)
            zeta    = (1.0 / 3.0) + phi2 * (2.0 / 15.0) + phi4 * (2.0 / 63.0)
        else
            invsinc = phi / a
            zeta    = (1.0 - s * invsinc) / a2_sq
        end
        local pz = p * zeta
        local w1, w2, w3 = invsinc * a1, invsinc * a2, invsinc * a3
        local v1 = invsinc * b1 + pz * a1
        local v2 = invsinc * b2 + pz * a2
        local v3 = invsinc * b3 + pz * a3
        return {
            e23 = w1, e31 = w2, e12 = w3,
            e01 = v1, e02 = v2, e03 = v3,
            w1, w2, w3, v1, v2, v3,
        }
    end
    pga.log = motor_log
    Motor.log = motor_log

    -- Bi-invariant Screw Linear Interpolation (ScLERP)
    local function motor_sclerp(m0, m1, t)
        t = safe_num(t, 0.0)
        local dot = m0.s * m1.s + m0.e23 * m1.e23 + m0.e31 * m1.e31 + m0.e12 * m1.e12
        local tgt = m1
        if dot < 0.0 then
            tgt = motor_new(-m1.s, -m1.e23, -m1.e31, -m1.e12, -m1.e01, -m1.e02, -m1.e03, -m1.e0123)
        end
        local rel = motor_mul(motor_rev(m0), tgt)
        local b   = motor_log(rel)
        local inc = motor_exp(b.e23 * t, b.e31 * t, b.e12 * t, b.e01 * t, b.e02 * t, b.e03 * t)
        return motor_norm(motor_mul(m0, inc))
    end
    pga.sclerp = motor_sclerp

    function pga.karcher_mean(motors, weights)
        local n = #(motors or {})
        if n == 0 then return pga.identity() end
        if n == 1 then return motor_norm(motors[1]) end
        local ref = motors[1]
        local s, a1, a2, a3, b1, b2, b3, p = 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0
        local wsum = 0.0
        for i = 1, n do
            local m = motors[i]
            local w = (weights and weights[i]) or (1.0 / n)
            wsum = wsum + math_abs(w)
            local d = ref.s * m.s + ref.e23 * m.e23 + ref.e31 * m.e31 + ref.e12 * m.e12
            if d < 0.0 then w = -w end
            s  = s  + m.s     * w
            a1 = a1 + m.e23   * w; a2 = a2 + m.e31 * w; a3 = a3 + m.e12 * w
            b1 = b1 + m.e01   * w; b2 = b2 + m.e02 * w; b3 = b3 + m.e03 * w
            p  = p  + m.e0123 * w
        end
        if wsum <= 1e-12 then return pga.identity() end
        local cur = motor_norm(motor_new(s, a1, a2, a3, b1, b2, b3, p))
        for _ = 1, 2 do
            local sw1, sw2, sw3, sv1, sv2, sv3 = 0.0, 0.0, 0.0, 0.0, 0.0, 0.0
            local crev = motor_rev(cur)
            for i = 1, n do
                local w = ((weights and weights[i]) or (1.0 / n)) / wsum
                local b = motor_log(motor_mul(crev, motors[i]))
                sw1 = sw1 + b.e23 * w; sw2 = sw2 + b.e31 * w; sw3 = sw3 + b.e12 * w
                sv1 = sv1 + b.e01 * w; sv2 = sv2 + b.e02 * w; sv3 = sv3 + b.e03 * w
            end
            cur = motor_norm(motor_mul(cur, motor_exp(sw1, sw2, sw3, sv1, sv2, sv3)))
        end
        return cur
    end

    function pga.to_array(m)
        return { m.s, m.e23, m.e31, m.e12, m.e01, m.e02, m.e03, m.e0123 }
    end
    function pga.from_array(a)
        return motor_new(a[1], a[2], a[3], a[4], a[5], a[6], a[7], a[8])
    end

    B.pga = pga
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
-- 6. Curves, Bishop RMF, Rational NURBS (GL5), Clothoids & Conformal / SDF

local GL5_X1, GL5_X2, GL5_X3, GL5_X4, GL5_X5 = -0.9061798459386640, -0.5384693101056831, 0.0, 0.5384693101056831, 0.9061798459386640
local GL5_W1, GL5_W2, GL5_W3, GL5_W4, GL5_W5 =  0.2369268850561891,  0.4786286704993665, 0.5688888888888889, 0.4786286704993665, 0.2369268850561891

do
    -- Single-step Wang et al. (2008) Double-Reflection RMF
    local function rmf_double_reflection(x0, y0, z0, t0x, t0y, t0z, r0x, r0y, r0z, x1, y1, z1, t1x, t1y, t1z)
        t0x, t0y, t0z = vec3_normalize(t0x, t0y, t0z)
        t1x, t1y, t1z = vec3_normalize(t1x, t1y, t1z)
        r0x, r0y, r0z = vec3_normalize(r0x, r0y, r0z)
        local v1x, v1y, v1z = x1 - x0, y1 - y0, z1 - z0
        local c1 = v1x * v1x + v1y * v1y + v1z * v1z
        local rLx, rLy, rLz, tLx, tLy, tLz
        if c1 > 1e-24 then
            local inv_c1 = 2.0 / c1
            local k1r = inv_c1 * (v1x * r0x + v1y * r0y + v1z * r0z)
            rLx, rLy, rLz = r0x - k1r * v1x, r0y - k1r * v1y, r0z - k1r * v1z
            local k1t = inv_c1 * (v1x * t0x + v1y * t0y + v1z * t0z)
            tLx, tLy, tLz = t0x - k1t * v1x, t0y - k1t * v1y, t0z - k1t * v1z
        else
            rLx, rLy, rLz = r0x, r0y, r0z
            tLx, tLy, tLz = t0x, t0y, t0z
        end
        local v2x, v2y, v2z = t1x - tLx, t1y - tLy, t1z - tLz
        local c2 = v2x * v2x + v2y * v2y + v2z * v2z
        local r1x, r1y, r1z
        if c2 > 1e-24 then
            local k2 = (2.0 / c2) * (v2x * rLx + v2y * rLy + v2z * rLz)
            r1x, r1y, r1z = rLx - k2 * v2x, rLy - k2 * v2y, rLz - k2 * v2z
        else
            r1x, r1y, r1z = rLx, rLy, rLz
        end
        local d = r1x * t1x + r1y * t1y + r1z * t1z
        r1x, r1y, r1z = vec3_normalize(r1x - d * t1x, r1y - d * t1y, r1z - d * t1z)
        local s1x, s1y, s1z = vec3_cross(t1x, t1y, t1z, r1x, r1y, r1z)
        return r1x, r1y, r1z, s1x, s1y, s1z
    end
    B.rmf_double_reflection = rmf_double_reflection

    -- Exact O(h^4) Wang Double-Reflection Bishop RMF + closed-loop holonomy twist closure
    local function bishop_frame(pts, closed, init_up)
        local n = #(pts or {})
        if n < 2 then return {} end
        local is_closed = (closed == true)
        local T = {}
        local cum_s = {}
        cum_s[1] = 0.0
        for i = 1, n do
            local p0, p1
            if is_closed then
                p0 = pts[(i == 1) and n or (i - 1)]
                p1 = pts[(i == n) and 1 or (i + 1)]
            else
                p0 = pts[(i == 1) and 1 or (i - 1)]
                p1 = pts[(i == n) and n or (i + 1)]
            end
            local tx, ty, tz = vec3_normalize(
                (p1[1] or 0.0) - (p0[1] or 0.0),
                (p1[2] or 0.0) - (p0[2] or 0.0),
                (p1[3] or 0.0) - (p0[3] or 0.0)
            )
            if tx == 0.0 and ty == 0.0 and tz == 0.0 then
                tx, ty, tz = (i > 1 and T[i - 1][1] or 1.0), (i > 1 and T[i - 1][2] or 0.0), (i > 1 and T[i - 1][3] or 0.0)
            end
            T[i] = { tx, ty, tz }
            if i > 1 then
                local a, b = pts[i - 1], pts[i]
                local dx = (b[1] or 0.0) - (a[1] or 0.0)
                local dy = (b[2] or 0.0) - (a[2] or 0.0)
                local dz = (b[3] or 0.0) - (a[3] or 0.0)
                cum_s[i] = cum_s[i - 1] + math_sqrt(dx * dx + dy * dy + dz * dz)
            end
        end

        local t0 = T[1]
        local ux, uy, uz
        if raw_type(init_up) == "table" then
            ux, uy, uz = safe_num(init_up[1], 0.0), safe_num(init_up[2], 1.0), safe_num(init_up[3], 0.0)
            if math_abs(t0[1] * ux + t0[2] * uy + t0[3] * uz) > 0.95 then
                ux, uy, uz = (math_abs(t0[1]) < 0.9) and 1.0 or 0.0, (math_abs(t0[1]) < 0.9) and 0.0 or 1.0, 0.0
            end
        else
            if math_abs(t0[1]) < 0.9 then ux, uy, uz = 1.0, 0.0, 0.0 else ux, uy, uz = 0.0, 1.0, 0.0 end
        end
        local d0 = ux * t0[1] + uy * t0[2] + uz * t0[3]
        local r0x, r0y, r0z = vec3_normalize(ux - d0 * t0[1], uy - d0 * t0[2], uz - d0 * t0[3])
        local s0x, s0y, s0z = vec3_cross(t0[1], t0[2], t0[3], r0x, r0y, r0z)

        local frames = {}
        frames[1] = { t = t0, r = { r0x, r0y, r0z }, s = { s0x, s0y, s0z } }

        for i = 1, n - 1 do
            local xi, xj = pts[i], pts[i + 1]
            local ti, tj = T[i], T[i + 1]
            local ri = frames[i].r
            local rx, ry, rz, sx, sy, sz = rmf_double_reflection(
                xi[1] or 0.0, xi[2] or 0.0, xi[3] or 0.0,
                ti[1], ti[2], ti[3],
                ri[1], ri[2], ri[3],
                xj[1] or 0.0, xj[2] or 0.0, xj[3] or 0.0,
                tj[1], tj[2], tj[3]
            )
            frames[i + 1] = { t = tj, r = { rx, ry, rz }, s = { sx, sy, sz } }
        end

        if is_closed then
            local xn, x1 = pts[n], pts[1]
            local tn, t1 = T[n], T[1]
            local rn = frames[n].r
            local r_end_x, r_end_y, r_end_z = rmf_double_reflection(
                xn[1] or 0.0, xn[2] or 0.0, xn[3] or 0.0,
                tn[1], tn[2], tn[3],
                rn[1], rn[2], rn[3],
                x1[1] or 0.0, x1[2] or 0.0, x1[3] or 0.0,
                t1[1], t1[2], t1[3]
            )
            local cos_err = r_end_x * r0x + r_end_y * r0y + r_end_z * r0z
            local sin_err = r_end_x * s0x + r_end_y * s0y + r_end_z * s0z
            local th_err  = math_atan2(sin_err, cos_err)
            local dx = (x1[1] or 0.0) - (xn[1] or 0.0)
            local dy = (x1[2] or 0.0) - (xn[2] or 0.0)
            local dz = (x1[3] or 0.0) - (xn[3] or 0.0)
            local total_len = cum_s[n] + math_sqrt(dx * dx + dy * dy + dz * dz)
            if total_len > 1e-12 and math_abs(th_err) > 1e-12 then
                local inv_L = 1.0 / total_len
                for i = 2, n do
                    local ang = -(cum_s[i] * inv_L) * th_err
                    local ca, sa = math_cos(ang), math_sin(ang)
                    local f = frames[i]
                    local fr, fs, ft = f.r, f.s, f.t
                    local nrx = ca * fr[1] + sa * fs[1]
                    local nry = ca * fr[2] + sa * fs[2]
                    local nrz = ca * fr[3] + sa * fs[3]
                    local d = nrx * ft[1] + nry * ft[2] + nrz * ft[3]
                    nrx, nry, nrz = vec3_normalize(nrx - d * ft[1], nry - d * ft[2], nrz - d * ft[3])
                    local nsx, nsy, nsz = vec3_cross(ft[1], ft[2], ft[3], nrx, nry, nrz)
                    f.r = { nrx, nry, nrz }
                    f.s = { nsx, nsy, nsz }
                end
            end
        end
        return frames
    end
    B.bishop_frame = bishop_frame
    B.rmf_frames = function(pts, init_up) return bishop_frame(pts, false, init_up) end

    -- Rational Bezier / NURBS + 5-Point Gauss-Legendre Arc-Length Parameterization (B.nurbs)
    local nurbs = {}
    local NurbsMT = {}
    NurbsMT.__index = NurbsMT

    local function nurbs_find_span(n_ctrl, p, u, U)
        -- 1-based Lua knot vector U[1 .. n_ctrl + p + 1]; valid span k in [p+1 .. n_ctrl]
        if u >= U[n_ctrl + 1] then return n_ctrl end
        if u <= U[p + 1] then return p + 1 end
        local lo, hi = p + 1, n_ctrl + 1
        local mid = math_floor(0.5 * (lo + hi))
        while u < U[mid] or u >= U[mid + 1] do
            if u < U[mid] then hi = mid else lo = mid end
            mid = math_floor(0.5 * (lo + hi))
            if hi - lo <= 1 then return lo end
        end
        return mid
    end

    -- Cox-de Boor basis N[0..p] and derivatives d0, d1, d2 (Piegl & Tiller A2.3)
    local _ndu = {}; local _a0 = {}; local _a1 = {}; local _left = {}; local _right = {}
    local _d0 = {}; local _d1 = {}; local _d2 = {}

    local function nurbs_basis_ders(k, u, p, U, max_d)
        local pp1 = p + 1
        _ndu[0] = 1.0
        for j = 1, p do
            _left[j]  = u - U[k + 1 - j]
            _right[j] = U[k + j] - u
            local saved = 0.0
            for r = 0, j - 1 do
                -- Lower triangle: knot differences
                _ndu[j * pp1 + r] = _right[r + 1] + _left[j - r]
                local denom = _ndu[j * pp1 + r]
                local temp = (math_abs(denom) > 1e-15) and (_ndu[r * pp1 + (j - 1)] / denom) or 0.0
                -- Upper triangle: basis functions
                _ndu[r * pp1 + j] = saved + _right[r + 1] * temp
                saved = _left[j - r] * temp
            end
            _ndu[j * pp1 + j] = saved
        end
        for j = 0, p do
            _d0[j] = _ndu[j * pp1 + p]
            _d1[j] = 0.0
            _d2[j] = 0.0
        end
        if max_d <= 0 then return _d0, _d1, _d2 end
        for r = 0, p do
            local s1, s2 = 0, 1
            _a0[0] = 1.0
            for kk = 1, max_d do
                local d = 0.0
                local rk = r - kk
                local pk = p - kk
                local a_cur = (s1 == 0) and _a0 or _a1
                local a_nxt = (s2 == 0) and _a0 or _a1
                if r >= kk then
                    local den = _ndu[(pk + 1) * pp1 + rk]
                    a_nxt[0] = (math_abs(den) > 1e-15) and (a_cur[0] / den) or 0.0
                    d = a_nxt[0] * _ndu[rk * pp1 + pk]
                end
                local j1 = (rk >= -1) and 1 or (-rk)
                local j2 = (r - 1 <= pk) and (kk - 1) or (p - r)
                for j = j1, j2 do
                    local den = _ndu[(pk + 1) * pp1 + (rk + j)]
                    a_nxt[j] = (math_abs(den) > 1e-15) and ((a_cur[j] - a_cur[j - 1]) / den) or 0.0
                    d = d + a_nxt[j] * _ndu[(rk + j) * pp1 + pk]
                end
                if r <= pk then
                    local den = _ndu[(pk + 1) * pp1 + r]
                    a_nxt[kk] = (math_abs(den) > 1e-15) and (-a_cur[kk - 1] / den) or 0.0
                    d = d + a_nxt[kk] * _ndu[r * pp1 + pk]
                end
                if kk == 1 then _d1[r] = d else _d2[r] = d end
                s1, s2 = s2, s1
            end
        end
        local fac = p
        for j = 0, p do _d1[j] = _d1[j] * fac end
        if max_d >= 2 then
            local fac2 = p * (p - 1)
            for j = 0, p do _d2[j] = _d2[j] * fac2 end
        end
        return _d0, _d1, _d2
    end

    function nurbs.new(pts, weights, knots, degree)
        local n = #(pts or {})
        if n < 2 then return nil end
        local p = math_floor(clamp(safe_num(degree, math_min(3, n - 1)), 1, n - 1))
        local w = {}
        for i = 1, n do
            local wi = weights and safe_num(weights[i], 1.0) or 1.0
            if wi < 1e-6 then wi = 1e-6 end
            w[i] = wi
        end
        local U = {}
        local m = n + p + 1
        if raw_type(knots) == "table" and #knots == m then
            for i = 1, m do U[i] = safe_num(knots[i], 0.0) end
        else
            -- Clamped uniform knot vector in [0, 1]
            local interior = n - p - 1
            for i = 1, p + 1 do U[i] = 0.0 end
            for j = 1, interior do U[p + 1 + j] = j / (interior + 1) end
            for i = m - p, m do U[i] = 1.0 end
        end
        local clean_pts = {}
        for i = 1, n do
            local pt = pts[i]
            clean_pts[i] = { safe_num(pt[1], 0.0), safe_num(pt[2], 0.0), safe_num(pt[3], 0.0) }
        end
        return setmt({
            pts    = clean_pts,
            w      = w,
            knots  = U,
            degree = p,
            n      = n,
            u_min  = U[p + 1],
            u_max  = U[n + 1],
        }, NurbsMT)
    end

    local function nurbs_eval_internal(c, u, max_d)
        u = clamp(safe_num(u, c.u_min), c.u_min, c.u_max)
        local p = c.degree
        local k = nurbs_find_span(c.n, p, u, c.knots)
        local d0, d1, d2 = nurbs_basis_ders(k, u, p, c.knots, max_d)
        local pts, w = c.pts, c.w
        local ax0, ay0, az0, aw0 = 0.0, 0.0, 0.0, 0.0
        local ax1, ay1, az1, aw1 = 0.0, 0.0, 0.0, 0.0
        local ax2, ay2, az2, aw2 = 0.0, 0.0, 0.0, 0.0
        local base = k - p
        for j = 0, p do
            local idx = base + j
            local pt = pts[idx]
            local wj = w[idx]
            local b0 = d0[j] * wj
            ax0 = ax0 + b0 * pt[1]; ay0 = ay0 + b0 * pt[2]; az0 = az0 + b0 * pt[3]; aw0 = aw0 + b0
            if max_d >= 1 then
                local b1 = d1[j] * wj
                ax1 = ax1 + b1 * pt[1]; ay1 = ay1 + b1 * pt[2]; az1 = az1 + b1 * pt[3]; aw1 = aw1 + b1
            end
            if max_d >= 2 then
                local b2 = d2[j] * wj
                ax2 = ax2 + b2 * pt[1]; ay2 = ay2 + b2 * pt[2]; az2 = az2 + b2 * pt[3]; aw2 = aw2 + b2
            end
        end
        local inv_w = (aw0 > 1e-15) and (1.0 / aw0) or 0.0
        local px, py, pz = ax0 * inv_w, ay0 * inv_w, az0 * inv_w
        if max_d == 0 then return px, py, pz end
        local dx = (ax1 - aw1 * px) * inv_w
        local dy = (ay1 - aw1 * py) * inv_w
        local dz = (az1 - aw1 * pz) * inv_w
        if max_d == 1 then return px, py, pz, dx, dy, dz end
        local ddx = (ax2 - 2.0 * aw1 * dx - aw2 * px) * inv_w
        local ddy = (ay2 - 2.0 * aw1 * dy - aw2 * py) * inv_w
        local ddz = (az2 - 2.0 * aw1 * dz - aw2 * pz) * inv_w
        local sp2 = dx * dx + dy * dy + dz * dz
        local crx, cry, crz = vec3_cross(dx, dy, dz, ddx, ddy, ddz)
        local kappa = (sp2 > 1e-18) and (math_sqrt(crx * crx + cry * cry + crz * crz) / (sp2 * math_sqrt(sp2))) or 0.0
        return px, py, pz, dx, dy, dz, ddx, ddy, ddz, kappa
    end

    function nurbs.eval(c, u)   return nurbs_eval_internal(c, u, 0) end
    function nurbs.deriv1(c, u) return nurbs_eval_internal(c, u, 1) end
    function nurbs.deriv2(c, u) return nurbs_eval_internal(c, u, 2) end
    NurbsMT.eval   = nurbs.eval
    NurbsMT.deriv1 = nurbs.deriv1
    NurbsMT.deriv2 = nurbs.deriv2

    local function nurbs_speed(c, u)
        local _, _, _, dx, dy, dz = nurbs_eval_internal(c, u, 1)
        return math_sqrt(dx * dx + dy * dy + dz * dz)
    end

    local function nurbs_gl5_seg(c, a, b)
        local mid = 0.5 * (a + b)
        local h   = 0.5 * (b - a)
        if not (h > 0.0) then return 0.0 end
        return h * (
            GL5_W1 * nurbs_speed(c, mid + h * GL5_X1) +
            GL5_W2 * nurbs_speed(c, mid + h * GL5_X2) +
            GL5_W3 * nurbs_speed(c, mid + h * GL5_X3) +
            GL5_W4 * nurbs_speed(c, mid + h * GL5_X4) +
            GL5_W5 * nurbs_speed(c, mid + h * GL5_X5)
        )
    end

    local ArcLutMT = {}
    ArcLutMT.__index = ArcLutMT

    function nurbs.arc_to_u(lut, s)
        local Ltot = lut.total
        if not (Ltot > 1e-15) then return lut.u[0] end
        s = safe_num(s, 0.0)
        if s <= 0.0 then return lut.u[0] end
        if s >= Ltot then return lut.u[lut.M] end
        local lo_i, hi_i = 0, lut.M
        while lo_i + 1 < hi_i do
            local mid = math_floor(0.5 * (lo_i + hi_i))
            if lut.S[mid] < s then lo_i = mid else hi_i = mid end
        end
        local u_lo = lut.u[lo_i]
        local u_hi = lut.u[hi_i]
        local s_lo = lut.S[lo_i]
        local s_hi = lut.S[hi_i]
        local frac = (s_hi > s_lo) and ((s - s_lo) / (s_hi - s_lo)) or 0.0
        local u = u_lo + frac * (u_hi - u_lo)
        local c = lut.curve
        local tol = 1e-8 * Ltot
        local bracket_lo, bracket_hi = u_lo, u_hi
        for _ = 1, 10 do
            local f = s_lo + nurbs_gl5_seg(c, u_lo, u) - s
            if math_abs(f) <= tol then return u end
            if f < 0.0 then bracket_lo = u else bracket_hi = u end
            local df = nurbs_speed(c, u)
            if df > 1e-9 then
                local un = u - f / df
                if un > bracket_lo and un < bracket_hi then
                    u = un
                else
                    u = 0.5 * (bracket_lo + bracket_hi)
                end
            else
                u = 0.5 * (bracket_lo + bracket_hi)
            end
        end
        return u
    end
    ArcLutMT.invert   = nurbs.arc_to_u
    ArcLutMT.arc_to_u = nurbs.arc_to_u

    -- A spline object is reconstructed every frame. Compare its numeric data,
    -- not table identity, and keep cached samples private from editable LUTs.
    local arc_cache
    local function uniform_arc_samples(c, M)
        local n,p = c.n,c.degree
        if M < 32 or n < 2 or n > 17 or p < 1 or p > 5 or p >= n
            or c.u_min ~= 0 or c.u_max ~= 1 then return nil end
        for i = 1,p+1 do
            if c.knots[i] ~= 0 or c.knots[n+i] ~= 1 then return nil end
        end
        for i = 1,n-p-1 do
            if c.knots[p+1+i] ~= i/(n-p) then return nil end
        end
        local hit = arc_cache and arc_cache.M == M and arc_cache.p == p and arc_cache.n == n
        if hit then
            local saved = arc_cache.data
            for i = 1,n do
                local k, pt = (i-1)*4, c.pts[i]
                if saved[k+1] ~= pt[1] or saved[k+2] ~= pt[2] or saved[k+3] ~= pt[3]
                    or saved[k+4] ~= c.w[i] then hit = false; break end
            end
            if hit then return arc_cache.S end
        end
        local core = B.core()
        local batch = core and core.vm_nurbs_arclen
        if raw_type(batch) ~= "function" then return nil end
        local data = {}
        for i = 1,n do
            local k, pt = (i-1)*4, c.pts[i]
            data[k+1],data[k+2],data[k+3],data[k+4] = pt[1],pt[2],pt[3],c.w[i]
        end
        local ok, samples = pcall(batch, data, p, M)
        if not ok or raw_type(samples) ~= "table" or #samples ~= M then return nil end
        local last = 0
        for i = 1,M do
            local s = samples[i]
            if not is_finite(s) or s < last then return nil end
            last = s
        end
        arc_cache = {M=M, p=p, n=n, data=data, S=samples}
        return samples
    end

    function nurbs.build_arclen(c, segments)
        local M = math_floor(clamp(safe_num(segments, 32), 4, 512))
        local u_arr = {}
        local S_arr = {}
        local u0, span = c.u_min, c.u_max - c.u_min
        u_arr[0] = u0
        S_arr[0] = 0.0
        local samples = uniform_arc_samples(c, M)
        if samples then
            for j = 1,M do u_arr[j], S_arr[j] = j/M, samples[j] end
            return setmt({ curve=c, M=M, u=u_arr, S=S_arr, total=S_arr[M] }, ArcLutMT)
        end
        local acc = 0.0
        for j = 1, M do
            local ua = u0 + span * ((j - 1) / M)
            local ub = u0 + span * (j / M)
            acc = acc + nurbs_gl5_seg(c, ua, ub)
            u_arr[j] = ub
            S_arr[j] = acc
        end
        return setmt({ curve = c, M = M, u = u_arr, S = S_arr, total = acc }, ArcLutMT)
    end
    NurbsMT.build_arclen = nurbs.build_arclen
    B.nurbs = nurbs

    -- Euler Spirals / Clothoids: Mielenz/Boersma Fresnel (< 1e-9) + Bertolazzi-Frego G1 Hermite
    local clothoid = {}
    local FRESNEL_F = {
        0.318309844, 9.34626e-8, -0.09676631, 0.000606222,
        0.325539361, 0.325206461, -7.450551455, 32.20380908,
        -78.8035274, 118.5343352, -102.4339798, 39.06207702
    }
    local FRESNEL_G = {
        0.0, 0.101321519, -4.07292e-5, -0.152068115,
        -0.046292605, 1.622793598, -5.199186089, 7.477942354,
        -0.695291507, -15.10996796, 22.28401942, -10.89968491
    }

    local function fresnel_cs(x)
        x = safe_num(x, 0.0)
        local sgn = 1.0
        if x < 0.0 then x = -x; sgn = -1.0 end
        local C, S
        if x <= 1.6 then
            local x2 = x * x
            local x4 = x2 * x2
            local pi2 = PI * PI
            local c_term = x
            local s_term = (PI / 6.0) * x * x2
            C = c_term
            S = s_term
            for n = 0, 10 do
                c_term = c_term * (-pi2 * (4 * n + 1) * x4) / (4.0 * (2 * n + 1) * (2 * n + 2) * (4 * n + 5))
                s_term = s_term * (-pi2 * (4 * n + 3) * x4) / (4.0 * (2 * n + 2) * (2 * n + 3) * (4 * n + 7))
                C = C + c_term
                S = S + s_term
            end
        else
            local inv_x = 1.0 / x
            local inv_x2 = inv_x * inv_x
            local f = FRESNEL_F[12]
            local g = FRESNEL_G[12]
            for i = 11, 1, -1 do
                f = f * inv_x2 + FRESNEL_F[i]
                g = g * inv_x2 + FRESNEL_G[i]
            end
            f = f * inv_x
            g = g * inv_x
            local th = HALF_PI * x * x
            local st, ct = math_sin(th), math_cos(th)
            C = 0.5 + f * st - g * ct
            S = 0.5 - f * ct - g * st
        end
        return sgn * C, sgn * S
    end
    clothoid.fresnel_cs = fresnel_cs

    local function wrap_pi(a)
        a = (a + PI) % TWO_PI
        if a < 0.0 then a = a + TWO_PI end
        return a - PI
    end

    -- Generalized Fresnel moments X0..X2, Y0..Y2 = integral_0^1 t^k {cos,sin}(a/2 t^2 + b t + c) dt
    local function eval_xy_gl5_2panel(a, b, c)
        local x0, x1, x2, y0, y1, y2 = 0.0, 0.0, 0.0, 0.0, 0.0, 0.0
        local half_a = 0.5 * a
        for panel = 0, 1 do
            local mid = 0.25 + 0.5 * panel
            local h   = 0.25
            for k = 1, 5 do
                local gx = (k == 1) and GL5_X1 or (k == 2 and GL5_X2 or (k == 3 and GL5_X3 or (k == 4 and GL5_X4 or GL5_X5)))
                local gw = (k == 1) and GL5_W1 or (k == 2 and GL5_W2 or (k == 3 and GL5_W3 or (k == 4 and GL5_W4 or GL5_W5)))
                local t  = mid + h * gx
                local w  = h * gw
                local ph = (half_a * t + b) * t + c
                local wc = w * math_cos(ph)
                local ws = w * math_sin(ph)
                x0 = x0 + wc;       y0 = y0 + ws
                x1 = x1 + wc * t;   y1 = y1 + ws * t
                x2 = x2 + wc * t*t; y2 = y2 + ws * t*t
            end
        end
        return x0, x1, x2, y0, y1, y2
    end

    local function eval_xy_moments(a, b, c)
        if math_abs(a) < 0.15 then
            return eval_xy_gl5_2panel(a, b, c)
        end
        local sa = (a >= 0.0) and 1.0 or -1.0
        local aa = math_abs(a)
        local z  = math_sqrt(aa * INV_PI)
        local ell = sa * b / math_sqrt(PI * aa)
        local psi = c - (b * b) / (2.0 * a)
        local c0, s0 = fresnel_cs(ell)
        local c1, s1 = fresnel_cs(z + ell)
        local dC, dS = c1 - c0, s1 - s0
        local cp, sp = math_cos(psi), math_sin(psi)
        local inv_z = 1.0 / z
        local X0 = inv_z * (dC * cp - sa * dS * sp)
        local Y0 = inv_z * (sa * dS * cp + dC * sp)
        local ph0 = c
        local ph1 = 0.5 * a + b + c
        local inv_a = 1.0 / a
        local X1 = (math_sin(ph1) - math_sin(ph0) - b * X0) * inv_a
        local Y1 = (math_cos(ph0) - math_cos(ph1) - b * Y0) * inv_a
        local X2 = (math_sin(ph1) - Y0 - b * X1) * inv_a
        local Y2 = (X0 - math_cos(ph1) - b * Y1) * inv_a
        return X0, X1, X2, Y0, Y1, Y2
    end

    function clothoid.fit_g1(x0, y0, th0, x1, y1, th1)
        x0, y0, th0 = safe_num(x0, 0.0), safe_num(y0, 0.0), safe_num(th0, 0.0)
        x1, y1, th1 = safe_num(x1, 0.0), safe_num(y1, 0.0), safe_num(th1, 0.0)
        local dx, dy = x1 - x0, y1 - y0
        local r = math_sqrt(dx * dx + dy * dy)
        if r < 1e-9 then
            return { x0 = x0, y0 = y0, th0 = th0, k0 = 0.0, dk = 0.0, L = 0.0 }
        end
        local phi  = math_atan2(dy, dx)
        local phi0 = wrap_pi(th0 - phi)
        local phi1 = wrap_pi(th1 - phi)
        local delta = phi1 - phi0
        local X = phi0 * INV_PI
        local Y = phi1 * INV_PI
        local xy = X * Y
        local A = (phi0 + phi1) * (
            2.989696028701907
            + xy * (0.716228953608281 - 0.458969738821509 * xy)
            + (-0.502821153340377 + 0.261062141752652 * xy) * (X * X + Y * Y)
        )
        for _ = 1, 12 do
            local _, X1, X2, Y0 = eval_xy_moments(2.0 * A, delta - A, phi0)
            if math_abs(Y0) < 1e-11 then break end
            local dG = X2 - X1
            if math_abs(dG) < 1e-12 then break end
            local step = clamp(Y0 / dG, -2.0, 2.0)
            A = A - step
        end
        local h = eval_xy_moments(2.0 * A, delta - A, phi0)
        if not (h > 1e-9) then h = 1e-9 end
        local L  = r / h
        local k0 = (delta - A) / L
        local dk = (2.0 * A) / (L * L)
        return { x0 = x0, y0 = y0, th0 = th0, k0 = k0, dk = dk, L = L }
    end

    function clothoid.eval(seg, s)
        s = safe_num(s, 0.0)
        local X0, _, _, Y0 = eval_xy_moments(seg.dk * s * s, seg.k0 * s, seg.th0)
        local x  = seg.x0 + s * X0
        local y  = seg.y0 + s * Y0
        local th = seg.th0 + (seg.k0 + 0.5 * seg.dk * s) * s
        local k  = seg.k0 + seg.dk * s
        return x, y, th, k
    end
    B.clothoid = clothoid

    -- Shrink-Free Taubin lambda|mu Contour Smoothing (2D or 3D polyline)
    function B.taubin_smooth(pts, closed, iters, lambda, mu)
        local n = #(pts or {})
        if n < 3 then return pts end
        local it = math_floor(clamp(safe_num(iters, 6), 1, 128))
        local lam = safe_num(lambda, 0.50)
        local muv = safe_num(mu, -0.526315789)
        local out = {}
        local tmp = {}
        for i = 1, n do
            local p = pts[i]
            out[i] = { safe_num(p[1], 0.0), safe_num(p[2], 0.0), safe_num(p[3], 0.0) }
            tmp[i] = { 0.0, 0.0, 0.0 }
        end
        local function pass(src, dst, k)
            for i = 1, n do
                if (not closed) and (i == 1 or i == n) then
                    dst[i][1], dst[i][2], dst[i][3] = src[i][1], src[i][2], src[i][3]
                else
                    local a = src[(i == 1) and n or (i - 1)]
                    local b = src[i]
                    local c = src[(i == n) and 1 or (i + 1)]
                    local lx = 0.5 * (a[1] + c[1]) - b[1]
                    local ly = 0.5 * (a[2] + c[2]) - b[2]
                    local lz = 0.5 * (a[3] + c[3]) - b[3]
                    dst[i][1] = b[1] + k * lx
                    dst[i][2] = b[2] + k * ly
                    dst[i][3] = b[3] + k * lz
                end
            end
        end
        for _ = 1, it do
            pass(out, tmp, lam)
            pass(tmp, out, muv)
        end
        return out
    end

    -- Conformal Mobius 3-Point Builder & Analytic SDF CPU Helpers
    local conformal = {}
    local function cmul(ar, ai, br, bi) return ar * br - ai * bi, ar * bi + ai * br end
    local function csub(ar, ai, br, bi) return ar - br, ai - bi end
    local function cdiv(ar, ai, br, bi)
        local d = br * br + bi * bi
        if d < 1e-18 then return 0.0, 0.0 end
        return (ar * br + ai * bi) / d, (ai * br - ar * bi) / d
    end
    local function csqrt(xr, xi)
        local r = math_sqrt(xr * xr + xi * xi)
        if r < 1e-18 then return 1.0, 0.0 end
        local re = math_sqrt(max_safe(0.5 * (r + xr), 0.0))
        local im = math_sqrt(max_safe(0.5 * (r - xr), 0.0))
        return re, (xi < 0.0) and -im or im
    end

    -- Builds normalized Mobius coefficients (a,b,c,d) mapping (z1,z2,z3) -> (w1,w2,w3)
    function conformal.mobius_from_3pts(z1, z2, z3, w1, w2, w3)
        local function to_01inf(p1, p2, p3)
            local dr, di = csub(p2[1], p2[2], p3[1], p3[2])
            local nr, ni = csub(p2[1], p2[2], p1[1], p1[2])
            local ar, ai = dr, di
            local br, bi = cmul(-p1[1], -p1[2], dr, di)
            local cr, ci = nr, ni
            local er, ei = cmul(-p3[1], -p3[2], nr, ni)
            return ar, ai, br, bi, cr, ci, er, ei
        end
        local a1r, a1i, b1r, b1i, c1r, c1i, d1r, d1i = to_01inf(z1, z2, z3)
        local a2r, a2i, b2r, b2i, c2r, c2i, d2r, d2i = to_01inf(w1, w2, w3)
        -- Compose inv(M2) * M1 where inv(M2) = [d2, -b2; -c2, a2]
        local p1r, p1i = cmul(d2r, d2i, a1r, a1i); local p2r, p2i = cmul(-b2r, -b2i, c1r, c1i)
        local ar, ai = p1r + p2r, p1i + p2i
        local q1r, q1i = cmul(d2r, d2i, b1r, b1i); local q2r, q2i = cmul(-b2r, -b2i, d1r, d1i)
        local br, bi = q1r + q2r, q1i + q2i
        local r1r, r1i = cmul(-c2r, -c2i, a1r, a1i); local r2r, r2i = cmul(a2r, a2i, c1r, c1i)
        local cr, ci = r1r + r2r, r1i + r2i
        local s1r, s1i = cmul(-c2r, -c2i, b1r, b1i); local s2r, s2i = cmul(a2r, a2i, d1r, d1i)
        local dr, di = s1r + s2r, s1i + s2i
        local ad_r, ad_i = cmul(ar, ai, dr, di)
        local bc_r, bc_i = cmul(br, bi, cr, ci)
        local sr, si = csqrt(ad_r - bc_r, ad_i - bc_i)
        ar, ai = cdiv(ar, ai, sr, si); br, bi = cdiv(br, bi, sr, si)
        cr, ci = cdiv(cr, ci, sr, si); dr, di = cdiv(dr, di, sr, si)
        return { ar, ai }, { br, bi }, { cr, ci }, { dr, di }
    end
    B.conformal = conformal

    local sdf = {}
    function sdf.smin_cubic(a, b, k)
        if not (k > 1e-7) then
            return (a < b) and a or b, (a < b) and 1.0 or 0.0
        end
        local h = max_safe(k - math_abs(a - b), 0.0) / k
        local d = min_safe(a, b) - (k / 6.0) * h * h * h
        local wa = (a < b) and (1.0 - 0.5 * h * h) or (0.5 * h * h)
        return d, wa
    end
    function sdf.bezier(px, py, ax, ay, bx, by, cx, cy)
        local abx, aby = bx - ax, by - ay
        local bbx, bby = ax - 2.0 * bx + cx, ay - 2.0 * by + cy
        local acx, acy = cx - ax, cy - ay
        local bb2 = bbx * bbx + bby * bby
        local ref2 = max_safe(abx * abx + aby * aby, acx * acx + acy * acy, 1e-12)
        if bb2 <= 1e-7 * ref2 then
            local len2 = max_safe(acx * acx + acy * acy, 1e-12)
            local t = clamp(((px - ax) * acx + (py - ay) * acy) / len2, 0.0, 1.0)
            local qx, qy = ax + acx * t - px, ay + acy * t - py
            local d = math_sqrt(qx * qx + qy * qy)
            return d, (d > 1e-6) and (-qx / d) or 0.0, (d > 1e-6) and (-qy / d) or 1.0
        end
        local dx, dy = ax - px, ay - py
        local kk = 1.0 / bb2
        local kx = kk * (abx * bbx + aby * bby)
        local ky = kk * (2.0 * (abx * abx + aby * aby) + (dx * bbx + dy * bby)) / 3.0
        local kz = kk * (dx * abx + dy * aby)
        local p = ky - kx * kx
        local q = kx * (2.0 * kx * kx - 3.0 * ky) + kz
        local h = q * q + 4.0 * p * p * p
        local c2x, c2y = 2.0 * abx, 2.0 * aby
        local qx, qy
        if h >= 0.0 then
            local sh = math_sqrt(h)
            local x1, x2 = 0.5 * (sh - q), 0.5 * (-sh - q)
            local t = clamp(cbrt(x1) + cbrt(x2) - kx, 0.0, 1.0)
            qx, qy = dx + (c2x + bbx * t) * t, dy + (c2y + bby * t) * t
        else
            local z = math_sqrt(-p)
            local v = math_acos(clamp(q / (2.0 * p * z), -1.0, 1.0)) * INV_3
            local m, n = math_cos(v), 1.7320508075688772 * math_sin(v)
            local t1 = clamp(( 2.0 * m) * z - kx, 0.0, 1.0)
            local t2 = clamp((-n - m) * z - kx, 0.0, 1.0)
            local t3 = clamp(( n - m) * z - kx, 0.0, 1.0)
            local q1x, q1y = dx + (c2x + bbx * t1) * t1, dy + (c2y + bby * t1) * t1
            local q2x, q2y = dx + (c2x + bbx * t2) * t2, dy + (c2y + bby * t2) * t2
            local q3x, q3y = dx + (c2x + bbx * t3) * t3, dy + (c2y + bby * t3) * t3
            local d1, d2, d3 = q1x*q1x + q1y*q1y, q2x*q2x + q2y*q2y, q3x*q3x + q3y*q3y
            if d1 <= d2 and d1 <= d3 then qx, qy = q1x, q1y
            elseif d2 <= d3 then qx, qy = q2x, q2y
            else qx, qy = q3x, q3y end
        end
        local d = math_sqrt(qx * qx + qy * qy)
        return d, (d > 1e-6) and (-qx / d) or 0.0, (d > 1e-6) and (-qy / d) or 1.0
    end
    B.sdf = sdf

    -- Centripetal Catmull-Rom (scalar 3D + table wrapper), Cubic Bezier 3D & GL5 arc-length
    local function centripetal_catmull_rom(t, p0x, p0y, p0z, p1x, p1y, p1z, p2x, p2y, p2z, p3x, p3y, p3z, alpha)
        local half_a = 0.5 * (alpha == nil and 0.5 or alpha)
        local dx01, dy01, dz01 = p1x - p0x, p1y - p0y, p1z - p0z
        local dx12, dy12, dz12 = p2x - p1x, p2y - p1y, p2z - p1z
        local dx23, dy23, dz23 = p3x - p2x, p3y - p2y, p3z - p2z
        local d01 = dx01 * dx01 + dy01 * dy01 + dz01 * dz01
        local d12 = dx12 * dx12 + dy12 * dy12 + dz12 * dz12
        local d23 = dx23 * dx23 + dy23 * dy23 + dz23 * dz23
        local dt01 = (d01 > 1e-24) and (d01 ^ half_a) or 1e-6
        local dt12 = (d12 > 1e-24) and (d12 ^ half_a) or 1e-6
        local dt23 = (d23 > 1e-24) and (d23 ^ half_a) or 1e-6
        local t0, t1, t2, t3 = 0.0, dt01, dt01 + dt12, dt01 + dt12 + dt23
        local u = t1 + t * dt12
        local w01, w10 = (t1 - u) / dt01, (u - t0) / dt01
        local a1x, a1y, a1z = w01 * p0x + w10 * p1x, w01 * p0y + w10 * p1y, w01 * p0z + w10 * p1z
        local w12, w21 = (t2 - u) / dt12, (u - t1) / dt12
        local a2x, a2y, a2z = w12 * p1x + w21 * p2x, w12 * p1y + w21 * p2y, w12 * p1z + w21 * p2z
        local w23, w32 = (t3 - u) / dt23, (u - t2) / dt23
        local a3x, a3y, a3z = w23 * p2x + w32 * p3x, w23 * p2y + w32 * p3y, w23 * p2z + w32 * p3z
        local inv_t20 = 1.0 / (t2 - t0)
        local b1x = ((t2 - u) * a1x + (u - t0) * a2x) * inv_t20
        local b1y = ((t2 - u) * a1y + (u - t0) * a2y) * inv_t20
        local b1z = ((t2 - u) * a1z + (u - t0) * a2z) * inv_t20
        local inv_t31 = 1.0 / (t3 - t1)
        local b2x = ((t3 - u) * a2x + (u - t1) * a3x) * inv_t31
        local b2y = ((t3 - u) * a2y + (u - t1) * a3y) * inv_t31
        local b2z = ((t3 - u) * a2z + (u - t1) * a3z) * inv_t31
        return w12 * b1x + w21 * b2x, w12 * b1y + w21 * b2y, w12 * b1z + w21 * b2z
    end
    B.centripetal_catmull_rom = centripetal_catmull_rom

    function B.catmull_rom_eval(p0, p1, p2, p3, u, alpha)
        return centripetal_catmull_rom(u,
            p0[1] or 0.0, p0[2] or 0.0, p0[3] or 0.0,
            p1[1] or 0.0, p1[2] or 0.0, p1[3] or 0.0,
            p2[1] or 0.0, p2[2] or 0.0, p2[3] or 0.0,
            p3[1] or 0.0, p3[2] or 0.0, p3[3] or 0.0, alpha)
    end

    function B.bezier3_eval(u, p0, p1, p2, p3)
        local om = 1.0 - u; local om2 = om * om; local u2 = u * u
        return om2 * om * p0 + 3.0 * om2 * u * p1 + 3.0 * om * u2 * p2 + u2 * u * p3
    end
    function B.bezier3_deriv(u, p0, p1, p2, p3)
        local om = 1.0 - u
        return 3.0 * (om * om * (p1 - p0) + 2.0 * om * u * (p2 - p1) + u * u * (p3 - p2))
    end

    local function bezier3_speed(u, x0, y0, z0, x1, y1, z1, x2, y2, z2, x3, y3, z3)
        local om = 1.0 - u
        local k0, k1, k2 = 3.0 * om * om, 6.0 * om * u, 3.0 * u * u
        local dx = k0 * (x1 - x0) + k1 * (x2 - x1) + k2 * (x3 - x2)
        local dy = k0 * (y1 - y0) + k1 * (y2 - y1) + k2 * (y3 - y2)
        local dz = k0 * (z1 - z0) + k1 * (z2 - z1) + k2 * (z3 - z2)
        return math_sqrt(dx * dx + dy * dy + dz * dz)
    end
    local function bezier3_gl5_panel(a, b, x0, y0, z0, x1, y1, z1, x2, y2, z2, x3, y3, z3)
        local mid, h = 0.5 * (a + b), 0.5 * (b - a)
        return h * (
            GL5_W1 * bezier3_speed(mid + h * GL5_X1, x0, y0, z0, x1, y1, z1, x2, y2, z2, x3, y3, z3) +
            GL5_W2 * bezier3_speed(mid + h * GL5_X2, x0, y0, z0, x1, y1, z1, x2, y2, z2, x3, y3, z3) +
            GL5_W3 * bezier3_speed(mid + h * GL5_X3, x0, y0, z0, x1, y1, z1, x2, y2, z2, x3, y3, z3) +
            GL5_W4 * bezier3_speed(mid + h * GL5_X4, x0, y0, z0, x1, y1, z1, x2, y2, z2, x3, y3, z3) +
            GL5_W5 * bezier3_speed(mid + h * GL5_X5, x0, y0, z0, x1, y1, z1, x2, y2, z2, x3, y3, z3)
        )
    end
    local function bezier3_arc_length(u, x0, y0, z0, x1, y1, z1, x2, y2, z2, x3, y3, z3)
        if not (u > 0.0) then return 0.0 end
        local half = 0.5 * u
        return bezier3_gl5_panel(0.0, half, x0, y0, z0, x1, y1, z1, x2, y2, z2, x3, y3, z3)
             + bezier3_gl5_panel(half, u,   x0, y0, z0, x1, y1, z1, x2, y2, z2, x3, y3, z3)
    end
    B.bezier3_arc_length = bezier3_arc_length

    function B.bezier3_invert_arc_length(s, x0, y0, z0, x1, y1, z1, x2, y2, z2, x3, y3, z3, total_len)
        if not (s > 0.0) then return 0.0 end
        local Ltot = total_len or bezier3_arc_length(1.0, x0, y0, z0, x1, y1, z1, x2, y2, z2, x3, y3, z3)
        if not (Ltot > 1e-24) then return 0.0 end
        if s >= Ltot then return 1.0 end
        local lo, hi, u = 0.0, 1.0, s / Ltot
        local tol = 1e-11 * Ltot
        for _ = 1, 10 do
            local err = bezier3_arc_length(u, x0, y0, z0, x1, y1, z1, x2, y2, z2, x3, y3, z3) - s
            if math_abs(err) <= tol then return u end
            if err < 0.0 then lo = u else hi = u end
            local spd = bezier3_speed(u, x0, y0, z0, x1, y1, z1, x2, y2, z2, x3, y3, z3)
            if spd > 1e-9 then
                local un = u - err / spd
                u = (un > lo and un < hi) and un or (0.5 * (lo + hi))
            else
                u = 0.5 * (lo + hi)
            end
        end
        return u
    end

    local GL7_X = { -0.9491079123427585, -0.7415311855993945, -0.4058451513773972, 0.0,
                     0.4058451513773972,  0.7415311855993945,  0.9491079123427585 }
    local GL7_W = {  0.1294849661688697,  0.2797053914892766,  0.3818300505051189, 0.4179591836734694,
                     0.3818300505051189,  0.2797053914892766,  0.1294849661688697 }
    function B.arc_length_integrate(speed_fn, u0, u1)
        local half, mid, sum = 0.5 * (u1 - u0), 0.5 * (u0 + u1), 0.0
        for i = 1, 7 do sum = sum + GL7_W[i] * speed_fn(mid + half * GL7_X[i]) end
        return sum * half
    end
    function B.arc_length_table(curve_fn, segments)
        segments = segments or 32
        local eps = 1e-4
        local function speed(u)
            local u0, u1 = max_safe(0.0, u - eps), min_safe(1.0, u + eps)
            local x0, y0, z0 = curve_fn(u0)
            local x1, y1, z1 = curve_fn(u1)
            local inv = 1.0 / max_safe(u1 - u0, 1e-9)
            local dx, dy, dz = (x1 - x0) * inv, (y1 - y0) * inv, ((z1 or 0.0) - (z0 or 0.0)) * inv
            return math_sqrt(dx * dx + dy * dy + dz * dz)
        end
        local cum = { [0] = 0.0 }
        local total = 0.0
        for i = 1, segments do
            total = total + B.arc_length_integrate(speed, (i - 1) / segments, i / segments)
            cum[i] = total
        end
        return { cum = cum, total = max_safe(total, 1e-9), segments = segments, curve_fn = curve_fn }
    end
    function B.arc_length_eval(tbl, s_norm)
        local target = saturate(s_norm) * tbl.total
        local lo, hi = 0, tbl.segments
        while lo + 1 < hi do
            local mid = math_floor((lo + hi) * 0.5)
            if tbl.cum[mid] < target then lo = mid else hi = mid end
        end
        local frac = (target - tbl.cum[lo]) / max_safe(tbl.cum[hi] - tbl.cum[lo], 1e-9)
        return tbl.curve_fn((lo + frac) / tbl.segments)
    end

    function B.one_euro_new(f_min, beta, d_cutoff, x0)
        return { f_min = f_min or 1.0, beta = beta or 0.05, d_cut = d_cutoff or 1.0, x_hat = x0, dx_hat = 0.0 }
    end
    local function oe_alpha(cutoff, dt)
        local tau = 1.0 / (TWO_PI * max_safe(cutoff, 1e-4))
        return 1.0 / (1.0 + tau / max_safe(dt, 1e-6))
    end
    function B.one_euro_step(st, x, dt)
        if st.x_hat == nil then st.x_hat = x; st.dx_hat = 0.0; return x end
        local dx = (x - st.x_hat) / max_safe(dt, 1e-6)
        local ad = oe_alpha(st.d_cut, dt)
        st.dx_hat = ad * dx + (1.0 - ad) * st.dx_hat
        local ax = oe_alpha(st.f_min + st.beta * math_abs(st.dx_hat), dt)
        st.x_hat = ax * x + (1.0 - ax) * st.x_hat
        return st.x_hat
    end

    -- A paused preview can render a frame repeatedly. Always filter from
    -- the previous frame, without advancing peak decay or the One Euro state.
    local spectrum_fields = {"smooth84", "prev_log", "peak84", "peak_vel", "peak_wait"}
    function B.spectrum_begin_frame(st, frame)
        local prev = st.before_frame
        local replay = frame == st.last_frame and prev ~= nil
        if not prev then
            prev = {x = {}, dx = {}}
            st.before_frame = prev
        end
        local src, dst = st, prev
        if replay then src, dst = prev, st end
        dst.flux_env = src.flux_env
        for k = 1, #spectrum_fields do
            local key = spectrum_fields[k]
            local a = src[key]
            if a then
                local b = dst[key] or {}
                dst[key] = b
                for i = 1, 84 do b[i] = a[i] end
            end
        end
        if st.oe84 then
            for i = 1, 84 do
                local oe = st.oe84[i]
                if replay then oe.x_hat, oe.dx_hat = prev.x[i], prev.dx[i]
                else prev.x[i], prev.dx[i] = oe.x_hat, oe.dx_hat end
            end
        end
    end

    function B.spectrum_push(history, snapshot, limit, replay)
        if replay then
            history[1] = snapshot
        else
            table.insert(history, 1, snapshot)
            if #history > limit then table.remove(history) end
        end
    end

    function B.fabrik_solve(joints, target, iters, tol, pole)
        local n = #(joints or {})
        if n < 2 then return joints end
        iters = iters or 8; tol = tol or 1e-3
        local tx = (target and target[1]) or 0.0
        local ty = (target and target[2]) or 0.0
        local tz = (target and target[3]) or 0.0
        if pole == nil then
            local nat = B.core()
            if nat and raw_type(nat.fabrik_solve) == "function" then
                local flat = {}
                for i = 1, n do
                    local j = joints[i]
                    local b = (i - 1) * 3
                    flat[b + 1] = safe_num(j[1], 0.0)
                    flat[b + 2] = safe_num(j[2], 0.0)
                    flat[b + 3] = safe_num(j[3], 0.0)
                end
                local ok, res = pcall(nat.fabrik_solve, flat, safe_num(tx, 0.0), safe_num(ty, 0.0), safe_num(tz, 0.0), iters, tol)
                if ok and raw_type(res) == "table" and #res >= n * 3 then
                    local out = {}
                    for i = 1, n do
                        local b = (i - 1) * 3
                        out[i] = { res[b + 1], res[b + 2], res[b + 3] }
                    end
                    return out
                end
            end
        end
        local pts, lens, total_len = {}, {}, 0.0
        for i = 1, n do
            local j = joints[i]
            pts[i] = { j[1] or 0.0, j[2] or 0.0, j[3] or 0.0 }
        end
        for i = 1, n - 1 do
            local dx, dy, dz = pts[i+1][1]-pts[i][1], pts[i+1][2]-pts[i][2], pts[i+1][3]-pts[i][3]
            local l = math_sqrt(dx*dx + dy*dy + dz*dz)
            lens[i] = l; total_len = total_len + l
        end
        local root = { pts[1][1], pts[1][2], pts[1][3] }
        local rdx, rdy, rdz = tx - root[1], ty - root[2], tz - root[3]
        local rdist = math_sqrt(rdx*rdx + rdy*rdy + rdz*rdz)
        if rdist >= total_len then
            local inv = (rdist > 1e-9) and (1.0 / rdist) or 0.0
            for i = 1, n - 1 do
                if inv > 0.0 then
                    pts[i+1][1] = pts[i][1] + rdx * inv * lens[i]
                    pts[i+1][2] = pts[i][2] + rdy * inv * lens[i]
                    pts[i+1][3] = pts[i][3] + rdz * inv * lens[i]
                else
                    pts[i+1][1] = pts[i][1] + lens[i]
                    pts[i+1][2] = pts[i][2]
                    pts[i+1][3] = pts[i][3]
                end
            end
            return pts
        end
        local pole_iters = (iters > 1) and math_max(1, math_floor(iters * 0.5)) or 1
        for iter = 1, iters do
            if iter > pole_iters or not pole then
                local ex, ey, ez = pts[n][1] - tx, pts[n][2] - ty, pts[n][3] - tz
                if (ex*ex + ey*ey + ez*ez) <= tol * tol then break end
            end
            if pole and n >= 3 and iter <= pole_iters then
                local pw = 0.12 * (1.0 - (iter - 1) / (pole_iters + 1.0))
                local px, py, pz = pole[1] or 0.0, pole[2] or 0.0, pole[3] or 0.0
                for i = 2, n - 1 do
                    pts[i][1] = lerp(pts[i][1], px, pw)
                    pts[i][2] = lerp(pts[i][2], py, pw)
                    pts[i][3] = lerp(pts[i][3], pz, pw)
                end
            end
            pts[n][1], pts[n][2], pts[n][3] = tx, ty, tz
            for i = n - 1, 1, -1 do
                local dx, dy, dz = pts[i][1]-pts[i+1][1], pts[i][2]-pts[i+1][2], pts[i][3]-pts[i+1][3]
                local d = math_sqrt(dx*dx + dy*dy + dz*dz)
                if d > 1e-12 then
                    local lam = lens[i] / d
                    pts[i][1], pts[i][2], pts[i][3] = pts[i+1][1]+dx*lam, pts[i+1][2]+dy*lam, pts[i+1][3]+dz*lam
                else
                    pts[i][1], pts[i][2], pts[i][3] = pts[i+1][1]+lens[i], pts[i+1][2], pts[i+1][3]
                end
            end
            pts[1][1], pts[1][2], pts[1][3] = root[1], root[2], root[3]
            for i = 1, n - 1 do
                local dx, dy, dz = pts[i+1][1]-pts[i][1], pts[i+1][2]-pts[i][2], pts[i+1][3]-pts[i][3]
                local d = math_sqrt(dx*dx + dy*dy + dz*dz)
                if d > 1e-12 then
                    local lam = lens[i] / d
                    pts[i+1][1], pts[i+1][2], pts[i+1][3] = pts[i][1]+dx*lam, pts[i][2]+dy*lam, pts[i][3]+dz*lam
                else
                    pts[i+1][1], pts[i+1][2], pts[i+1][3] = pts[i][1]+lens[i], pts[i][2], pts[i][3]
                end
            end
        end
        return pts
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
            local slope = (cx > 1e-12) and (cy / cx) or 0.0
            return 0.0, slope
        end
        if t >= 1.0 then
            local dx1 = 3.0 * ax + 2.0 * bx + cx
            local dy1 = 3.0 * ay + 2.0 * by + cy
            return 1.0, (dx1 > 1e-12) and (dy1 / dx1) or 0.0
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

    -- The camera may cross its target repeatedly. Keep the A/B cut on its first pass.
    function B.whip_motion(raw, phase, preset, response, strength, tail, slot, obj)
        raw = saturate(safe_num(raw, 0))
        if raw == 0 or raw == 1 then return raw, 0, raw end
        local time = raw
        if response == 1 or response == 2 then
            local gain = clamp(safe_num(strength, 8), 0, 30) * 0.01
            if gain > 0 then
                -- Finish the approach before the rebound. During recoil only B is visible.
                local duration = clamp(safe_num(tail, 40), 10, 50) * 0.01
                local landing = 1 - duration
                if raw >= landing then
                    local u = saturate((raw - landing) / duration)
                    if response == 1 then
                        local x = u * 1.5
                        if x > 1 then x = (x - 1) * 2; gain = gain * 0.25 end
                        local speed = 6 * gain * (u > 2/3 and 2 or 1) * (2*x - 1) / duration
                        return 1, -gain * 4 * x * (1 - x), 1, speed
                    end
                    -- The tail has zero displacement and velocity at its endpoint.
                    local angle = 1.5 * TWO_PI * u
                    local envelope = 1.34 * gain * math_exp(-1.6 * u)
                    local fade, wave = 1 - u*u, math_sin(angle)
                    local speed = envelope * fade * (fade * (1.5 * TWO_PI * math_cos(angle) - 1.6 * wave) - 4*u*wave)
                    return 1, envelope * fade * fade * wave, 1, speed / duration
                end
                time = raw / landing
            end
        end
        if raw_type(phase) == "function" then
            phase = phase(time)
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
-- 9. Geometry, Spatial Hash, Earcut, Topology & Number Theory

do
    function B.fibonacci_sphere(i, n, radius)
        local rad = radius or 1.0
        if not (n and n > 0) then return 0.0, 0.0, 0.0, 0.0, 1.0, 0.0 end
        local ny = 1.0 - (2.0 * i + 1.0) / n
        local r = math_sqrt(max_safe(0.0, 1.0 - ny * ny))
        local theta = GOLDEN_ANGLE * i
        local nx, nz = math_cos(theta) * r, math_sin(theta) * r
        return nx * rad, ny * rad, nz * rad, nx, ny, nz
    end

    local function mat3_mul(A, B_)
        return {
            A[1]*B_[1]+A[2]*B_[4]+A[3]*B_[7], A[1]*B_[2]+A[2]*B_[5]+A[3]*B_[8], A[1]*B_[3]+A[2]*B_[6]+A[3]*B_[9],
            A[4]*B_[1]+A[5]*B_[4]+A[6]*B_[7], A[4]*B_[2]+A[5]*B_[5]+A[6]*B_[8], A[4]*B_[3]+A[5]*B_[6]+A[6]*B_[9],
            A[7]*B_[1]+A[8]*B_[4]+A[9]*B_[7], A[7]*B_[2]+A[8]*B_[5]+A[9]*B_[8], A[7]*B_[3]+A[8]*B_[6]+A[9]*B_[9],
        }
    end
    local function mat3_inv(H)
        local a,b,c, d,e,f, g,h,i = H[1],H[2],H[3], H[4],H[5],H[6], H[7],H[8],H[9]
        local c11,c12,c13 = e*i-f*h, -(d*i-f*g), d*h-e*g
        local c21,c22,c23 = -(b*i-c*h), a*i-c*g, -(a*h-b*g)
        local c31,c32,c33 = b*f-c*e, -(a*f-c*d), a*e-b*d
        local det = a*c11 + b*c12 + c*c13
        if math_abs(det) < 1e-18 then return nil end
        local inv = 1.0 / det
        return { c11*inv,c21*inv,c31*inv, c12*inv,c22*inv,c32*inv, c13*inv,c23*inv,c33*inv }
    end

    function B.homography_apply(H, x, y)
        local w = H[7] * x + H[8] * y + H[9]
        if math_abs(w) < 1e-18 then return 0.0, 0.0 end
        local inv = 1.0 / w
        return (H[1] * x + H[2] * y + H[3]) * inv, (H[4] * x + H[5] * y + H[6]) * inv
    end

    function B.solve_homography_dlt(s1x,s1y,s2x,s2y,s3x,s3y,s4x,s4y, d1x,d1y,d2x,d2y,d3x,d3y,d4x,d4y)
        local sx, sy = {s1x,s2x,s3x,s4x}, {s1y,s2y,s3y,s4y}
        local dx, dy = {d1x,d2x,d3x,d4x}, {d1y,d2y,d3y,d4y}
        local smx, smy = (s1x+s2x+s3x+s4x)*0.25, (s1y+s2y+s3y+s4y)*0.25
        local dmx, dmy = (d1x+d2x+d3x+d4x)*0.25, (d1y+d2y+d3y+d4y)*0.25
        local sdist, ddist = 0.0, 0.0
        for k = 1, 4 do
            sdist = sdist + math_sqrt((sx[k]-smx)^2 + (sy[k]-smy)^2)
            ddist = ddist + math_sqrt((dx[k]-dmx)^2 + (dy[k]-dmy)^2)
        end
        if sdist < 1e-15 or ddist < 1e-15 then return nil, nil end
        local ss, ds = (4.0 * math_sqrt(2.0)) / sdist, (4.0 * math_sqrt(2.0)) / ddist
        local M8 = {}
        for k = 1, 4 do
            local x, y = (sx[k]-smx)*ss, (sy[k]-smy)*ss
            local u, v = (dx[k]-dmx)*ds, (dy[k]-dmy)*ds
            M8[2*k-1] = { x,y,1, 0,0,0, -u*x,-u*y, u }
            M8[2*k]   = { 0,0,0, x,y,1, -v*x,-v*y, v }
        end
        for col = 1, 8 do
            local piv, maxv = col, math_abs(M8[col][col])
            for row = col + 1, 8 do
                local v = math_abs(M8[row][col])
                if v > maxv then maxv = v; piv = row end
            end
            if maxv < 1e-14 then return nil, nil end
            if piv ~= col then M8[col], M8[piv] = M8[piv], M8[col] end
            local prow = M8[col]; local inv_p = 1.0 / prow[col]
            for j = col, 9 do prow[j] = prow[j] * inv_p end
            for row = 1, 8 do
                if row ~= col then
                    local r = M8[row]; local f = r[col]
                    if f ~= 0.0 then
                        for j = col, 9 do r[j] = r[j] - f * prow[j] end
                    end
                end
            end
        end
        local Hn = { M8[1][9],M8[2][9],M8[3][9], M8[4][9],M8[5][9],M8[6][9], M8[7][9],M8[8][9],1.0 }
        local Ts = { ss,0,-ss*smx, 0,ss,-ss*smy, 0,0,1 }
        local Td_inv = { 1/ds,0,dmx, 0,1/ds,dmy, 0,0,1 }
        local H = mat3_mul(Td_inv, mat3_mul(Hn, Ts))
        if math_abs(H[9]) > 1e-12 then
            local inv9 = 1.0 / H[9]
            for k = 1, 9 do H[k] = H[k] * inv9 end
        end
        return H, mat3_inv(H)
    end

    local SpatialHashGrid = {}
    SpatialHashGrid.__index = SpatialHashGrid
    function SpatialHashGrid.new(cell_size, is_3d)
        local cs = (cell_size and cell_size > 1e-9) and cell_size or 64.0
        return setmt({
            cell_size = cs, inv_cell = 1.0 / cs, is_3d = is_3d and true or false,
            buckets = {}, counts = {}, active_keys = {}, num_active = 0,
        }, SpatialHashGrid)
    end
    local function shg_key2(cx, cy) return (cx + 33554432) * 67108864 + (cy + 33554432) end
    local function shg_key3(cx, cy, cz) return ((cx + 65536) * 131072 + (cy + 65536)) * 131072 + (cz + 65536) end
    function SpatialHashGrid:clear()
        local counts, active = self.counts, self.active_keys
        for i = 1, self.num_active do counts[active[i]] = 0 end
        self.num_active = 0
    end
    function SpatialHashGrid:insert(id, x, y, z)
        local inv = self.inv_cell
        local key = self.is_3d and shg_key3(math_floor(x*inv), math_floor(y*inv), math_floor((z or 0.0)*inv))
                                or shg_key2(math_floor(x*inv), math_floor(y*inv))
        local cnt = self.counts[key]
        if not cnt or cnt == 0 then
            local na = self.num_active + 1; self.num_active = na; self.active_keys[na] = key; cnt = 0
        end
        local b = self.buckets[key]
        if not b then b = {}; self.buckets[key] = b end
        cnt = cnt + 1; b[cnt] = id; self.counts[key] = cnt
    end
    function SpatialHashGrid:query_radius(x, y, radius, out_or_cb, z)
        local inv = self.inv_cell
        local is_cb = (raw_type(out_or_cb) == "function")
        local out = (not is_cb) and (out_or_cb or {}) or nil
        local out_n = 0
        local buckets, counts = self.buckets, self.counts
        local x0, x1 = math_floor((x - radius) * inv), math_floor((x + radius) * inv)
        local y0, y1 = math_floor((y - radius) * inv), math_floor((y + radius) * inv)
        if self.is_3d then
            local zc = z or 0.0
            local z0, z1 = math_floor((zc - radius) * inv), math_floor((zc + radius) * inv)
            for cz = z0, z1 do
                for cy = y0, y1 do
                    for cx = x0, x1 do
                        local key = shg_key3(cx, cy, cz); local cnt = counts[key]
                        if cnt and cnt > 0 then
                            local b = buckets[key]
                            if is_cb then for i = 1, cnt do out_or_cb(b[i]) end
                            else for i = 1, cnt do out_n = out_n + 1; out[out_n] = b[i] end end
                        end
                    end
                end
            end
        else
            for cy = y0, y1 do
                for cx = x0, x1 do
                    local key = shg_key2(cx, cy); local cnt = counts[key]
                    if cnt and cnt > 0 then
                        local b = buckets[key]
                        if is_cb then for i = 1, cnt do out_or_cb(b[i]) end
                        else for i = 1, cnt do out_n = out_n + 1; out[out_n] = b[i] end end
                    end
                end
            end
        end
        if not is_cb then
            for i = out_n + 1, #out do out[i] = nil end
            return out, out_n
        end
    end
    B.SpatialHashGrid = SpatialHashGrid

    local function part1by2(n)
        n = band(n, 0x3FF)
        n = band(bor(n, lshift(n, 16)), 0x030000FF)
        n = band(bor(n, lshift(n, 8)),  0x0300F00F)
        n = band(bor(n, lshift(n, 4)),  0x030C30C3)
        n = band(bor(n, lshift(n, 2)),  0x09249249)
        return n
    end
    function B.morton3d(x, y, z)
        local ix = clamp(math_floor(safe_num(x, 0)), 0, 1023)
        local iy = clamp(math_floor(safe_num(y, 0)), 0, 1023)
        local iz = clamp(math_floor(safe_num(z, 0)), 0, 1023)
        return bor(part1by2(ix), lshift(part1by2(iy), 1), lshift(part1by2(iz), 2))
    end

    function B.clip_polygon_halfplane(poly, ax, ay, bx, by)
        if not poly or #poly == 0 then return {} end
        local is_pairs = (raw_type(poly[1]) == "table")
        local ex, ey = bx - ax, by - ay
        local out, out_n = {}, 0
        if is_pairs then
            local n = #poly
            local px, py = poly[n][1], poly[n][2]
            local dp = ex * (py - ay) - ey * (px - ax)
            for i = 1, n do
                local qx, qy = poly[i][1], poly[i][2]
                local dq = ex * (qy - ay) - ey * (qx - ax)
                if dq >= 0.0 then
                    if dp < 0.0 then
                        local t = dp / (dp - dq)
                        out_n = out_n + 1; out[out_n] = { px + (qx - px) * t, py + (qy - py) * t }
                    end
                    out_n = out_n + 1; out[out_n] = { qx, qy }
                elseif dp >= 0.0 then
                    local t = dp / (dp - dq)
                    out_n = out_n + 1; out[out_n] = { px + (qx - px) * t, py + (qy - py) * t }
                end
                px, py, dp = qx, qy, dq
            end
        else
            local n = math_floor(#poly * 0.5)
            if n == 0 then return {} end
            local px, py = poly[2*n-1], poly[2*n]
            local dp = ex * (py - ay) - ey * (px - ax)
            for i = 1, n do
                local qx, qy = poly[2*i-1], poly[2*i]
                local dq = ex * (qy - ay) - ey * (qx - ax)
                if dq >= 0.0 then
                    if dp < 0.0 then
                        local t = dp / (dp - dq)
                        out_n = out_n + 2; out[out_n-1] = px + (qx - px) * t; out[out_n] = py + (qy - py) * t
                    end
                    out_n = out_n + 2; out[out_n-1] = qx; out[out_n] = qy
                elseif dp >= 0.0 then
                    local t = dp / (dp - dq)
                    out_n = out_n + 2; out[out_n-1] = px + (qx - px) * t; out[out_n] = py + (qy - py) * t
                end
                px, py, dp = qx, qy, dq
            end
        end
        return out
    end

    function B.polygon_moments(poly)
        if not poly or #poly == 0 then return 0.0, 0.0, 0.0, 0.0, 0.0 end
        local is_pairs = (raw_type(poly[1]) == "table")
        local n = is_pairs and #poly or math_floor(#poly * 0.5)
        if n < 3 then return 0.0, 0.0, 0.0, 0.0, 0.0 end
        local a2, cx6, cy6, i12 = 0.0, 0.0, 0.0, 0.0
        local x0 = is_pairs and poly[n][1] or poly[2*n-1]
        local y0 = is_pairs and poly[n][2] or poly[2*n]
        for i = 1, n do
            local x1 = is_pairs and poly[i][1] or poly[2*i-1]
            local y1 = is_pairs and poly[i][2] or poly[2*i]
            local cr = x0 * y1 - x1 * y0
            a2 = a2 + cr
            cx6 = cx6 + (x0 + x1) * cr; cy6 = cy6 + (y0 + y1) * cr
            i12 = i12 + cr * (x0*x0 + x0*x1 + x1*x1 + y0*y0 + y0*y1 + y1*y1)
            x0, y0 = x1, y1
        end
        local signed_area = a2 * 0.5
        local area = math_abs(signed_area)
        if area < 1e-18 then return 0.0, 0.0, 0.0, 0.0, 0.0 end
        local inv6a = 1.0 / (3.0 * a2)
        local cx, cy = cx6 * inv6a, cy6 * inv6a
        return area, cx, cy, max_safe(0.0, math_abs(i12 / 12.0) - area * (cx * cx + cy * cy)), signed_area
    end

    -- Mapbox Earcut 2D triangulation (supports concave polygons & holes; delegates to native core if available)
    local function ec_signed_area(data, start_i, end_i, dim)
        local sum, j = 0.0, end_i - dim
        for i = start_i, end_i - dim, dim do sum = sum + (data[j] - data[i]) * (data[i+1] + data[j+1]); j = i end
        return sum
    end
    local function ec_area(p, q, r) return (q.y - p.y) * (r.x - q.x) - (q.x - p.x) * (r.y - q.y) end
    local function ec_eq(p1, p2) return p1.x == p2.x and p1.y == p2.y end
    local function ec_in_tri(ax,ay,bx,by,cx,cy,px,py)
        return (cx-px)*(ay-py)>=(ax-px)*(cy-py) and (ax-px)*(by-py)>=(bx-px)*(ay-py) and (bx-px)*(cy-py)>=(cx-px)*(by-py)
    end
    local function ec_on_seg(p,q,r)
        return q.x<=max_safe(p.x,r.x) and q.x>=min_safe(p.x,r.x) and q.y<=max_safe(p.y,r.y) and q.y>=min_safe(p.y,r.y)
    end
    local function ec_sgn(v) return v > 0 and 1 or (v < 0 and -1 or 0) end
    local function ec_isect(p1,q1,p2,q2)
        local o1,o2,o3,o4 = ec_sgn(ec_area(p1,q1,p2)), ec_sgn(ec_area(p1,q1,q2)), ec_sgn(ec_area(p2,q2,p1)), ec_sgn(ec_area(p2,q2,q1))
        if o1~=o2 and o3~=o4 then return true end
        if o1==0 and ec_on_seg(p1,p2,q1) then return true end
        if o2==0 and ec_on_seg(p1,q2,q1) then return true end
        if o3==0 and ec_on_seg(p2,p1,q2) then return true end
        if o4==0 and ec_on_seg(p2,q1,q2) then return true end
        return false
    end
    local function ec_loc_in(a,b)
        if ec_area(a.prev,a,a.next) < 0.0 then return ec_area(a,b,a.next)>=0.0 and ec_area(a,a.prev,b)>=0.0 end
        return ec_area(a,b,a.prev)<0.0 or ec_area(a,a.next,b)<0.0
    end
    local function ec_mid_in(a,b)
        local p, inside = a, false
        local px, py = (a.x+b.x)*0.5, (a.y+b.y)*0.5
        repeat
            if ((p.y>py)~=(p.next.y>py)) and p.next.y~=p.y and (px<(p.next.x-p.x)*(py-p.y)/(p.next.y-p.y)+p.x) then
                inside = not inside
            end
            p = p.next
        until p == a
        return inside
    end
    local function ec_isect_poly(a,b)
        local p = a
        repeat
            if p.i~=a.i and p.next.i~=a.i and p.i~=b.i and p.next.i~=b.i and ec_isect(p,p.next,a,b) then return true end
            p = p.next
        until p == a
        return false
    end
    local function ec_valid_diag(a,b)
        return a.next.i~=b.i and a.prev.i~=b.i and not ec_isect_poly(a,b)
            and ((ec_loc_in(a,b) and ec_loc_in(b,a) and ec_mid_in(a,b) and (ec_area(a.prev,a,b.prev)~=0.0 or ec_area(a,b.prev,b)~=0.0))
                 or (ec_eq(a,b) and ec_area(a.prev,a,a.next)>0.0 and ec_area(b.prev,b,b.next)>0.0))
    end
    local function ec_ins(i,x,y,last)
        local p = { i=i, x=x, y=y, prev=nil, next=nil }
        if not last then p.prev=p; p.next=p
        else p.next=last.next; p.prev=last; last.next.prev=p; last.next=p end
        return p
    end
    local function ec_rem(p) p.next.prev = p.prev; p.prev.next = p.next end
    local function ec_list(data,s,e,dim,cw)
        local last = nil
        local want = (ec_signed_area(data,s,e,dim) > 0.0)
        if cw == want then
            for i = s, e - dim, dim do last = ec_ins(math_floor((i-1)/dim)+1, data[i], data[i+1], last) end
        else
            for i = e - dim, s, -dim do last = ec_ins(math_floor((i-1)/dim)+1, data[i], data[i+1], last) end
        end
        if last and ec_eq(last, last.next) then ec_rem(last); last = last.next end
        return last
    end
    local function ec_filter(start, finish)
        if not start then return start end
        if not finish then finish = start end
        local p, again = start, false
        repeat
            again = false
            if ec_eq(p, p.next) or ec_area(p.prev, p, p.next) == 0.0 then
                ec_rem(p); p = p.prev; finish = p
                if p == p.next then break end
                again = true
            else p = p.next end
        until (not again) and (p == finish)
        return finish
    end
    local function ec_split_poly(a,b)
        local a2 = { i=a.i, x=a.x, y=a.y }; local b2 = { i=b.i, x=b.x, y=b.y }
        local an, bp = a.next, b.prev
        a.next=b; b.prev=a; a2.next=an; an.prev=a2; b2.next=a2; a2.prev=b2; bp.next=b2; b2.prev=bp
        return b2
    end
    local function ec_is_ear(ear)
        local a,b,c = ear.prev, ear, ear.next
        if ec_area(a,b,c) >= 0.0 then return false end
        local ax,bx,cx, ay,by,cy = a.x,b.x,c.x, a.y,b.y,c.y
        local x0,y0,x1,y1 = min_safe(ax,bx,cx), min_safe(ay,by,cy), max_safe(ax,bx,cx), max_safe(ay,by,cy)
        local p = c.next
        while p ~= a do
            if p.x>=x0 and p.x<=x1 and p.y>=y0 and p.y<=y1 and ec_in_tri(ax,ay,bx,by,cx,cy,p.x,p.y) and ec_area(p.prev,p,p.next)>=0.0 then
                return false
            end
            p = p.next
        end
        return true
    end
    local function ec_hole_bridge(hole, outer)
        local p, hx, hy, qx, m = outer, hole.x, hole.y, -math_huge, nil
        repeat
            if hy<=p.y and hy>=p.next.y and p.next.y~=p.y then
                local x = p.x + (hy-p.y)*(p.next.x-p.x)/(p.next.y-p.y)
                if x<=hx and x>qx then qx=x; m=(p.x<p.next.x) and p or p.next; if x==hx then return m end end
            end
            p = p.next
        until p == outer
        if not m then return nil end
        local stop, mx, my, tan_min = m, m.x, m.y, math_huge
        p = m
        repeat
            if hx>=p.x and p.x>=mx and hx~=p.x and ec_in_tri(hy<my and hx or qx,hy,mx,my,hy<my and qx or hx,hy,p.x,p.y) then
                local tan = math_abs(hy-p.y)/(hx-p.x)
                if ec_loc_in(p,hole) and (tan<tan_min or (tan==tan_min and p.x>m.x)) then m=p; tan_min=tan end
            end
            p = p.next
        until p == stop
        return m
    end
    local function ec_leftmost(start)
        local p, lm = start, start
        repeat if p.x<lm.x or (p.x==lm.x and p.y<lm.y) then lm=p end; p=p.next until p==start
        return lm
    end
    local function ec_cmp_x(a, b) return a.x < b.x end
    local ec_linked
    local function ec_cure(start, tris)
        local p = start
        repeat
            local a,b = p.prev, p.next.next
            if not ec_eq(a,b) and ec_isect(a,p,p.next,b) and ec_loc_in(a,b) and ec_loc_in(b,a) then
                tris[#tris+1]=a.i; tris[#tris+1]=p.i; tris[#tris+1]=b.i
                ec_rem(p); ec_rem(p.next); p=b; start=b
            end
            p = p.next
        until p == start
        return ec_filter(p)
    end
    local function ec_split_run(start, tris, depth)
        if depth > 32 then return end
        local a = start
        repeat
            local b = a.next.next
            while b ~= a.prev do
                if a.i~=b.i and ec_valid_diag(a,b) then
                    local c = ec_split_poly(a,b)
                    ec_linked(ec_filter(a,a.next), tris, 0, depth + 1)
                    ec_linked(ec_filter(c,c.next), tris, 0, depth + 1)
                    return
                end
                b = b.next
            end
            a = a.next
        until a == start
    end
    ec_linked = function(ear, tris, pass, depth)
        if not ear then return end
        local stop = ear
        while ear.prev ~= ear.next do
            local prev, nxt = ear.prev, ear.next
            if ec_is_ear(ear) then
                tris[#tris+1]=prev.i; tris[#tris+1]=ear.i; tris[#tris+1]=nxt.i
                ec_rem(ear); ear = nxt.next; stop = nxt.next
            else
                ear = nxt
                if ear == stop then
                    if pass == 0 then ec_linked(ec_filter(ear), tris, 1, depth)
                    elseif pass == 1 then ec_linked(ec_cure(ec_filter(ear), tris), tris, 2, depth)
                    elseif pass == 2 then ec_split_run(ear, tris, depth) end
                    break
                end
            end
        end
    end
    -- The jigsaw effect rotates its pieces after triangulation. Reuse only
    -- exact, untransformed outlines. A hash collision is just a cache miss.
    local ec_cache={}
    local function ec_native(coords,n)
        local core=B.core()
        local cut=core and core.geom_earcut
        if raw_type(cut)~="function" then return end
        local slot
        if n<=256 and is_finite(coords[1]) and is_finite(coords[2]) then
            slot=math_floor(64*((coords[1]*.618033989+coords[2]*.414213562+n*.37)%1))
            local saved=ec_cache[slot]
            if saved and #saved.xy==2*n then
                local k=1
                while k<=2*n and saved.xy[k]==coords[k] do k=k+1 end
                if k>2*n then
                    local result={}
                    for i=1,#saved.indices do result[i]=saved.indices[i] end
                    return result
                end
            end
        end
        -- Lua filters collinear vertices before cutting, the native engine
        -- filters them during recovery. Preserve the original ordering there.
        local area=0
        for i=1,2*n,2 do
            local x,y=coords[i],coords[i+1]
            if not is_finite(x) or not is_finite(y) or math_abs(x)>1e9 or math_abs(y)>1e9 then return end
        end
        local prev=2*n-1
        for i=1,2*n,2 do
            local next_i=i==2*n-1 and 1 or i+2
            local x,y=coords[i],coords[i+1]
            local dx,dy=coords[prev]-x,coords[prev+1]-y
            if dx*(coords[next_i+1]-y)==dy*(coords[next_i]-x) then return end
            area=area+dx*(y+coords[prev+1])
            prev=i
        end
        if area==0 then return end
        local ok,raw=pcall(cut,coords)
        if not ok or raw_type(raw)~="table" or #raw~=3*(n-2) then return end
        local indices={}
        for i=1,#raw do
            local k=raw[i]
            if not is_finite(k) or k<0 or k>=n or k~=math_floor(k) then return end
            indices[i]=k+1
        end
        local covered=0
        for i=1,#indices,3 do
            local a,b,c=2*indices[i],2*indices[i+1],2*indices[i+2]
            local abx,aby=coords[b-1]-coords[a-1],coords[b]-coords[a]
            local delta=abx*(coords[c]-coords[a])-aby*(coords[c-1]-coords[a-1])
            if delta<=0 then return end
            covered=covered+delta
        end
        if math_abs(covered-math_abs(area))>1e-8*covered then return end
        if slot then
            local xy,copy={},{}
            for i=1,2*n do xy[i]=coords[i] end
            for i=1,#indices do copy[i]=indices[i] end
            ec_cache[slot]={xy=xy,indices=copy}
        end
        return indices
    end
    function B.earcut(coords, hole_indices, dim)
        dim = dim or 2
        local has_holes = hole_indices and #hole_indices > 0
        if not has_holes and dim==2 and raw_type(coords)=="table" and
           #coords>=256 and #coords<=200000 and #coords%2==0 then
            local result=ec_native(coords,#coords/2)
            if result then return result end
        end
        local outer_len = has_holes and ((hole_indices[1]-1)*dim+1) or (#coords+1)
        local outer = ec_list(coords, 1, outer_len, dim, true)
        local tris = {}
        if not outer or outer.next == outer.prev then return tris end
        if has_holes then
            local queue = {}
            local nh, dlen = #hole_indices, #coords
            for i = 1, nh do
                local si = (hole_indices[i]-1)*dim + 1
                local ei = (i < nh) and ((hole_indices[i+1]-1)*dim + 1) or (dlen + 1)
                local lst = ec_list(coords, si, ei, dim, false)
                if lst then queue[#queue+1] = ec_leftmost(lst) end
            end
            tbl_sort(queue, ec_cmp_x)
            for i = 1, #queue do
                local br = ec_hole_bridge(queue[i], outer)
                if br then
                    local brev = ec_split_poly(br, queue[i])
                    ec_filter(brev, brev.next)
                    outer = ec_filter(br, br.next)
                end
            end
        end
        ec_linked(ec_filter(outer), tris, 0, 0)
        return tris
    end

    -- Number theory: deterministic Miller-Rabin + Wheel-30 sieve
    local function mulmod(a, b, m)
        if m <= 67108864 then return (a * b) % m end
        local res = 0; a = a % m
        while b > 0 do
            if b % 2 == 1 then res = res + a; if res >= m then res = res - m end end
            b = math_floor(b * 0.5); a = a + a; if a >= m then a = a - m end
        end
        return res
    end
    local function powmod(base, exp, m)
        local res = 1; base = base % m
        while exp > 0 do
            if exp % 2 == 1 then res = mulmod(res, base, m) end
            exp = math_floor(exp * 0.5)
            if exp > 0 then base = mulmod(base, base, m) end
        end
        return res
    end
    local MR32 = { 2, 7, 61 }
    local MR64 = { 2, 325, 9375, 28178, 450775, 9780504, 1795265022 }
    function B.is_prime(n)
        if not is_finite(n) or n ~= math_floor(n) or n < 2 then return false end
        if n==2 or n==3 or n==5 then return true end
        if n%2==0 or n%3==0 or n%5==0 then return false end
        if n < 49 then return true end
        if n%7==0 or n%11==0 or n%13==0 or n%17==0 or n%19==0 or n%23==0 or n%29==0 then
            return n==7 or n==11 or n==13 or n==17 or n==19 or n==23 or n==29
        end
        local d, s = n - 1, 0
        while d % 2 == 0 do d = d * 0.5; s = s + 1 end
        local bases = (n < 4759123141) and MR32 or MR64
        for i = 1, #bases do
            local a = bases[i] % n
            if a ~= 0 then
                local x = powmod(a, d, n)
                if x ~= 1 and x ~= n - 1 then
                    local comp = true
                    for _ = 1, s - 1 do
                        x = mulmod(x, x, n)
                        if x == n - 1 then comp = false; break end
                    end
                    if comp then return false end
                end
            end
        end
        return true
    end

    local W30_RES  = { 1, 7, 11, 13, 17, 19, 23, 29 }
    local W30_INV  = { [1]=1, [7]=2, [11]=3, [13]=4, [17]=5, [19]=6, [23]=7, [29]=8 }
    local W30_MASK = { 1, 2, 4, 8, 16, 32, 64, 128 }
    local cached_primes, cached_limit = { 2, 3, 5 }, 5
    local function ensure_sieve(limit)
        limit = math_floor(limit)
        if limit <= cached_limit then return end
        if limit < cached_limit * 2 then limit = max_safe(limit, cached_limit * 2) end
        local max_block = math_floor(limit / 30)
        local comp = {}
        for b = 0, max_block do comp[b] = 0 end
        comp[0] = 1
        local sq = math_floor(math_sqrt(limit))
        local p_max_block = math_floor(sq / 30)
        for b = 0, p_max_block do
            local base = b * 30; local cb = comp[b]
            for r = 1, 8 do
                if band(cb, W30_MASK[r]) == 0 then
                    local p = base + W30_RES[r]
                    if p <= sq then
                        local qb, qr = b, r
                        while true do
                            local m = p * (qb * 30 + W30_RES[qr])
                            if m > limit then break end
                            local mb = math_floor(m / 30)
                            comp[mb] = bor(comp[mb], W30_MASK[W30_INV[m - mb * 30]])
                            qr = qr + 1; if qr > 8 then qr = 1; qb = qb + 1 end
                        end
                    end
                    cb = comp[b]
                end
            end
        end
        local primes, pn = { 2, 3, 5 }, 3
        for b = 0, max_block do
            local base = b * 30; local cb = comp[b]
            for r = 1, 8 do
                local v = base + W30_RES[r]
                if v > limit then break end
                if band(cb, W30_MASK[r]) == 0 then pn = pn + 1; primes[pn] = v end
            end
        end
        cached_primes, cached_limit = primes, limit
    end
    function B.prime_nth(k)
        k = math_floor(safe_num(k, 0))
        if k < 1 then return nil end
        if k <= #cached_primes then return cached_primes[k] end
        local lim = (k < 6) and 15 or (math_ceil(k * (math_log(k) + math_log(math_log(k)))) + 32)
        while #cached_primes < k do ensure_sieve(lim); lim = math_floor(lim * 1.25) + 64 end
        return cached_primes[k]
    end
    function B.prime_count(limit)
        limit = math_floor(safe_num(limit, 0))
        if limit < 2 then return 0 end
        ensure_sieve(limit)
        local lo, hi, ans = 1, #cached_primes, 0
        while lo <= hi do
            local mid = math_floor((lo + hi) * 0.5)
            if cached_primes[mid] <= limit then ans = mid; lo = mid + 1 else hi = mid - 1 end
        end
        return ans
    end
    function B.primes_upto(limit)
        local cnt = B.prime_count(limit)
        local out = {}
        for i = 1, cnt do out[i] = cached_primes[i] end
        return out
    end
end

-- ============================================================================
-- 10. Frontier Native Core Wrappers (MLS-MPM, Heat Geodesic, Helmholtz, Poisson, Topology)

do
    local mpm = {}
    mpm.MAT_LIQUID = 0
    mpm.MAT_JELLY  = 1
    mpm.MAT_SNOW   = 2
    mpm.MAT_SAND   = 3

    function mpm.available()
        local c = B.core()
        return c ~= nil and raw_type(c.mpm_create) == "function"
    end
    function mpm.create(grid_res, max_particles)
        local c = B.core()
        if not (c and raw_type(c.mpm_create) == "function") then return nil end
        local g = math_floor(clamp(safe_num(grid_res, 96), 16, 256))
        local mp = math_floor(clamp(safe_num(max_particles, 32768), 64, 200000))
        local ok, h = pcall(c.mpm_create, g, mp)
        return ok and h or nil
    end
    function mpm.clear(h)
        local c = B.core()
        if not (c and h and raw_type(c.mpm_clear) == "function") then return false end
        local ok, res = pcall(c.mpm_clear, h)
        return ok and (res == true) or false
    end
    function mpm.add_rect(h, x0, y0, x1, y1, mat, r, g, b, vx, vy, spacing)
        local c = B.core()
        if not (c and h and raw_type(c.mpm_add_rect) == "function") then return 0 end
        local rv, gv, bv = safe_num(r, 0.25), safe_num(g, 0.75), safe_num(b, 1.0)
        local cr, cg, cb
        if rv <= 1.0 and gv <= 1.0 and bv <= 1.0 then
            cr = math_floor(saturate(rv) * 255.0 + 0.5)
            cg = math_floor(saturate(gv) * 255.0 + 0.5)
            cb = math_floor(saturate(bv) * 255.0 + 0.5)
        else
            cr = math_floor(clamp(rv, 0.0, 255.0) + 0.5)
            cg = math_floor(clamp(gv, 0.0, 255.0) + 0.5)
            cb = math_floor(clamp(bv, 0.0, 255.0) + 0.5)
        end
        local ok, res = pcall(c.mpm_add_rect, h,
            safe_num(x0, 0.2), safe_num(y0, 0.2), safe_num(x1, 0.5), safe_num(y1, 0.5),
            math_floor(clamp(safe_num(mat, 0), 0, 3)),
            cr, cg, cb,
            safe_num(vx, 0.0), safe_num(vy, 0.0),
            clamp(safe_num(spacing, 0.008), 0.002, 0.1))
        return (ok and raw_type(res) == "number") and res or 0
    end
    function mpm.add_image(h, data, w, h_img, mat, stride, vx, vy)
        local c = B.core()
        if not (c and h and data and raw_type(c.mpm_add_image) == "function") then return 0 end
        local wi, hi = math_floor(safe_num(w, 0)), math_floor(safe_num(h_img, 0))
        if wi <= 0 or hi <= 0 then return 0 end
        local ok, res = pcall(c.mpm_add_image, h, data, wi, hi,
            math_floor(clamp(safe_num(mat, 0), 0, 3)),
            math_floor(clamp(safe_num(stride, 2), 1, 32)),
            safe_num(vx, 0.0), safe_num(vy, 0.0))
        return (ok and raw_type(res) == "number") and res or 0
    end
    function mpm.step(h, target_frame, substeps, gx, gy, young, nu, theta_c, theta_s, friction_deg)
        local c = B.core()
        if not (c and h and raw_type(c.mpm_step) == "function") then return false end
        local ok, res = pcall(c.mpm_step, h,
            math_floor(clamp(safe_num(target_frame, 0), 0, 600000)),
            math_floor(clamp(safe_num(substeps, 10), 1, 32)),
            safe_num(gx, 0.0), safe_num(gy, 9.8),
            clamp(safe_num(young, 14000.0), 10.0, 2e6),
            clamp(safe_num(nu, 0.22), 0.01, 0.48),
            clamp(safe_num(theta_c, 0.025), 0.001, 0.5),
            clamp(safe_num(theta_s, 0.0075), 0.001, 0.5),
            clamp(safe_num(friction_deg, 35.0), 5.0, 75.0))
        if ok and res ~= nil and res ~= false then return res end
        return false
    end
    function mpm.render(h, dst, w, h_img, radius)
        local c = B.core()
        if not (c and h and dst and raw_type(c.mpm_render) == "function") then return false end
        local wi, hi = math_floor(safe_num(w, 0)), math_floor(safe_num(h_img, 0))
        if wi <= 0 or hi <= 0 then return false end
        local ok, res = pcall(c.mpm_render, h, dst, wi, hi,
            clamp(safe_num(radius, 2.5), 0.5, 32.0))
        return ok and (res == true) or false
    end
    function mpm.info(h)
        local c = B.core()
        if not (c and h and raw_type(c.mpm_info) == "function") then return nil end
        local ok, res = pcall(c.mpm_info, h)
        return ok and res or nil
    end
    function mpm.destroy(h)
        local c = B.core()
        if not (c and h and raw_type(c.destroy) == "function") then return false end
        local ok, res = pcall(c.destroy, h)
        return ok and (res == true) or false
    end
    B.mpm = mpm

    function B.geodesic_heat(mask_data, seed_x, seed_y, w, h, out_data)
        local c = B.core()
        local wi, hi = math_floor(safe_num(w, 0)), math_floor(safe_num(h, 0))
        if wi <= 0 or hi <= 0 or not mask_data or not out_data then return false end
        if c and raw_type(c.geodesic_heat_2d) == "function" then
            local ok, res = pcall(c.geodesic_heat_2d, mask_data, safe_num(seed_x, 0), safe_num(seed_y, 0),
                wi, hi, out_data)
            if ok and res ~= nil and res ~= false then return res end
            return false
        end
        return false
    end

    function B.helmholtz_decompose(vx_tbl, vy_tbl, w, h)
        local c = B.core()
        local wi, hi = math_floor(safe_num(w, 0)), math_floor(safe_num(h, 0))
        if wi <= 0 or hi <= 0 or raw_type(vx_tbl) ~= "table" or raw_type(vy_tbl) ~= "table" then return nil end
        if #vx_tbl < wi * hi or #vy_tbl < wi * hi then return nil end
        if c and raw_type(c.helmholtz_decompose_2d) == "function" then
            local ok, res = pcall(c.helmholtz_decompose_2d, vx_tbl, vy_tbl, wi, hi)
            return ok and res or nil
        end
        return nil
    end

    function B.poisson_blend(src_data, dst_data, mask_data, w, h, screen_alpha)
        local c = B.core()
        local wi, hi = math_floor(safe_num(w, 0)), math_floor(safe_num(h, 0))
        if wi <= 0 or hi <= 0 or not src_data or not dst_data or not mask_data then return false end
        if c and raw_type(c.poisson_blend_2d) == "function" then
            local ok, res = pcall(c.poisson_blend_2d, src_data, dst_data, mask_data,
                wi, hi, clamp(safe_num(screen_alpha, 0.01), 0.0, 100.0))
            return ok and (res == true) or false
        end
        return false
    end

    -- Jacobson 2013 Generalized Winding Number (delegates to native core when available)
    function B.winding_2d(px, py, poly_xy)
        px, py = safe_num(px, 0.0), safe_num(py, 0.0)
        if not poly_xy then return 0.0 end
        local is_pairs = (raw_type(poly_xy[1]) == "table")
        local c = B.core()
        if c and raw_type(c.winding_2d) == "function" then
            local flat = poly_xy
            if is_pairs then
                flat = {}
                for i = 1, #poly_xy do
                    flat[2 * i - 1] = safe_num(poly_xy[i][1], 0.0)
                    flat[2 * i]     = safe_num(poly_xy[i][2], 0.0)
                end
            end
            local ok, w = pcall(c.winding_2d, px, py, flat)
            if ok and raw_type(w) == "number" then return w end
        end
        local n = is_pairs and #poly_xy or math_floor(#poly_xy * 0.5)
        if n < 2 then return 0.0 end
        local sum = 0.0
        for i = 1, n do
            local j = (i < n) and (i + 1) or 1
            local ax = is_pairs and poly_xy[i][1] or poly_xy[2*i-1]
            local ay = is_pairs and poly_xy[i][2] or poly_xy[2*i]
            local bx = is_pairs and poly_xy[j][1] or poly_xy[2*j-1]
            local by = is_pairs and poly_xy[j][2] or poly_xy[2*j]
            local ux, uy = ax - px, ay - py
            local vx, vy = bx - px, by - py
            local u2, v2 = ux*ux + uy*uy, vx*vx + vy*vy
            local cr = ux*vy - uy*vx
            local dt = ux*vx + uy*vy
            if u2 < 1e-12 or v2 < 1e-12 or (math_abs(cr) < 1e-12 and dt <= 0.0) then
                return 0.5
            end
            sum = sum + math_atan2(cr, dt)
        end
        return sum / TWO_PI
    end

    -- Robust 2D orientation & incircle (delegates to Shewchuk FMA native core when available)
    function B.orient2d(ax, ay, bx, by, cx, cy)
        ax, ay = safe_num(ax, 0.0), safe_num(ay, 0.0)
        bx, by = safe_num(bx, 0.0), safe_num(by, 0.0)
        cx, cy = safe_num(cx, 0.0), safe_num(cy, 0.0)
        local c = B.core()
        if c and raw_type(c.orient2d) == "function" then
            return c.orient2d(ax, ay, bx, by, cx, cy)
        end
        return (ax - cx) * (by - cy) - (ay - cy) * (bx - cx)
    end

    function B.incircle(ax, ay, bx, by, cx, cy, dx, dy)
        ax, ay = safe_num(ax, 0.0), safe_num(ay, 0.0)
        bx, by = safe_num(bx, 0.0), safe_num(by, 0.0)
        cx, cy = safe_num(cx, 0.0), safe_num(cy, 0.0)
        dx, dy = safe_num(dx, 0.0), safe_num(dy, 0.0)
        local c = B.core()
        if c and raw_type(c.incircle) == "function" then
            return c.incircle(ax, ay, bx, by, cx, cy, dx, dy)
        end
        local adx, ady = ax - dx, ay - dy
        local bdx, bdy = bx - dx, by - dy
        local cdx, cdy = cx - dx, cy - dy
        local al = adx * adx + ady * ady
        local bl = bdx * bdx + bdy * bdy
        local cl = cdx * cdx + cdy * cdy
        return al * (bdx * cdy - cdx * bdy) + bl * (cdx * ady - adx * cdy) + cl * (adx * bdy - bdx * ady)
    end

    function B.persistence_filter(data, w, h, min_persistence)
        local c = B.core()
        local wi, hi = math_floor(safe_num(w, 0)), math_floor(safe_num(h, 0))
        if wi <= 0 or hi <= 0 or not data then return false end
        if c and raw_type(c.persistence_filter_2d) == "function" then
            local ok, res = pcall(c.persistence_filter_2d, data, wi, hi,
                clamp(safe_num(min_persistence, 0.08), 0.0, 1.0))
            if ok and raw_type(res) == "table" then return res end
            return ok and (res == true) or false
        end
        return false
    end
end

-- ============================================================================
-- 11. GPU Shader Dispatch & @Aul2Box_Shader High-Level Pipelines

do
    local function get_wh(opts)
        local w = (opts and opts.w) or (raw_type(obj) == "table" and obj.w) or 1920
        local h = (opts and opts.h) or (raw_type(obj) == "table" and obj.h) or 1080
        return max_safe(1, math_floor(safe_num(w, 1920))), max_safe(1, math_floor(safe_num(h, 1080)))
    end

    -- Only synthesize samples for discontinuities. Sequential renders carry
    -- their own source and do not allocate a timeline table.
    local function use_multigrid(params)
        return params.multigrid == true and params.paired == true and params.use_obstacle == false
    end

    local function fluid_history(gn, params, id, boost)
        if raw_type(params.source_at) ~= "function" then return nil end
        local f = obj.frame or 0
        if f <= 0 or raw_type(gn.fluid_frame) ~= "function" then return nil end
        -- Size changes, GPU cache evictions and mode switches invalidate the
        -- native simulation even if the previous Lua dispatch succeeded.
        local w, h = obj.getpixel()
        local last = params.reset and -1 or gn.fluid_frame(id, w, h, params.paired == true, use_multigrid(params))
        if f == last or (last and f == last + 1) then return nil end
        if f > 1000000 then error("fluid replay exceeds the module's input range") end
        local samples = {}
        for i = 0, f - 1 do
            local u, v, x, y, r, g, b = params.source_at(i)
            r, g, b = B.hex_to_rgb(B.rgb_to_hex(r, g, b))
            local n = 7 * i
            samples[n+1], samples[n+2], samples[n+3], samples[n+4] = u, v, x, y
            samples[n+5], samples[n+6], samples[n+7] = r * boost, g * boost, b * boost
        end
        return samples
    end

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

    -- Earlier modules silently ignore trailing sky and bloom parameters.
    -- Check before enqueueing either pass. Cache only the stable capability.
    local film_provider, film_supported
    local function supports_film_chain(gn)
        if film_provider ~= gn then
            local ok, caps = pcall(gn.get_capabilities)
            if not ok or raw_type(caps) ~= "table" then return false end
            film_provider, film_supported = gn, caps.has_cinematic_chain == 1
        end
        return film_supported
    end

    local function prepare_pass(gn,op,params)
        local tok = nil
        if (op == "jfa_sdf" or op == "JfaSdf") and raw_type(gn.prepare_jfa_sdf) == "function" then
            local gR, gG, gB = B.hex_to_rgb(params.glow_color or 0x44ccff)
            tok = gn.prepare_jfa_sdf(
                params.alpha_thresh or 0.5, params.max_dist or 64.0, params.output_mode or 0,
                params.glow_intensity or 1.5, params.outline_width or 2.0, gR, gG, gB)
        elseif op == "radiance_gi" and supports_film_chain(gn) then
            local r, g, b = B.hex_to_rgb(params.sky_color or 0x0a101c)
            tok = gn.prepare_radiance_cascades(
                math_floor((params.cascades or 6) + 0.5), params.interval or 2.5, params.gi_intensity or 1.25,
                params.emission_boost or 2, params.absorption or 1, r, g, b,
                params.threshold or 0.2, params.sky_strength or 0.15)
        elseif op == "cinematic_post" and supports_film_chain(gn) then
            local r, g, b = B.hex_to_rgb(params.halation_tint or 0xff5c08)
            tok = gn.prepare_agx_spectral(
                math_floor((params.lut_slot or 0) + 0.5), params.lut_strength or 0, params.exposure or 0,
                params.tonemap or 2, params.dispersion or 0.008, params.vignette or 0.15, params.grain or 0.02,
                params.contrast or 1, params.saturation or 1, params.halation or 0.15, 0.55,
                params.halation_threshold or 0.85, params.halation_radius or 1.2, r, g, b,
                params.film_stock or 1, params.gate_weave or 0.04, params.bloom or 0.65,
                params.bloom_threshold or 0.85, params.bloom_radius or 1)
        elseif (op == "radiance_cascades" or op == "RadianceCascades") and raw_type(gn.prepare_radiance_cascades) == "function" then
            local aR, aG, aB = B.hex_to_rgb(params.ambient_color or 0x080c14)
            local aS = params.ambient_strength or 0.08
            tok = gn.prepare_radiance_cascades(
                params.num_cascades or 5, params.base_interval or 2.5, params.gi_strength or 1.25,
                params.emissive_boost or 2.0, params.absorption or 1.0,
                aR * aS, aG * aS, aB * aS, params.emissive_thresh or 0.2)
        elseif (op == "kawase_bloom" or op == "KawaseBloom") and raw_type(gn.prepare_kawase_bloom) == "function" then
            local tR, tG, tB = B.hex_to_rgb(params.tint or 0xffffff)
            tok = gn.prepare_kawase_bloom(
                params.threshold or 0.8, params.soft_knee or 0.5, params.intensity or 0.85,
                params.radius or 1.0, params.levels or 5, params.scatter or 0.72, tR, tG, tB)
        elseif (op == "kuwahara" or op == "Kuwahara") and raw_type(gn.prepare_kuwahara) == "function" then
            tok = gn.prepare_kuwahara(params.radius or 5, params.sharpness or 8.0,
                params.eccentricity or 1.0, params.alpha_aniso or 1.0)
        elseif (op == "fluid_step" or op == "FluidStep") and raw_type(gn.prepare_fluid_step) == "function" then
            local dR, dG, dB = B.hex_to_rgb(params.dye_color or 0xff5522)
            local boost = params.dye_boost or 2.0
            tok = gn.prepare_fluid_step(
                params.sim_id or (obj.effect_id or 1), params.dt or 0.016,
                params.viscosity or 0.0005, params.vorticity or 18.0,
                params.dye_dissipation or 0.992, params.pressure_iters or 20,
                params.splat_u or 0.5, params.splat_v or 0.5,
                params.splat_fx or 0.0, params.splat_fy or -120.0,
                params.splat_radius or 0.05, dR * boost, dG * boost, dB * boost,
                params.blend or 1.0, params.reset and true or false, params.use_obstacle ~= false,
                params.paired == true, fluid_history(gn, params, params.sim_id or obj.effect_id or 1, boost),
                use_multigrid(params))
        elseif (op == "agx_tonemap" or op == "AgxLut3dSpectral") and raw_type(gn.prepare_agx_spectral) == "function" then
            tok = gn.prepare_agx_spectral(
                params.lut_slot or 0, params.lut_strength or 0.0, params.exposure_ev or 0.0,
                params.enable_agx or 2, params.dispersion or 0.0,
                params.vignette or 0.0, params.grain or 0.0,
                params.contrast or 1.0, params.ok_chroma or 1.0)
        elseif op == "lut3d" and raw_type(gn.prepare_lut3d) == "function" then
            tok = gn.prepare_lut3d(
                params.lut_slot or 0, params.strength or 1.0, params.exposure_ev or 0.0,
                params.enable_agx or 1, params.dispersion or 0.0,
                params.vignette or 0.0, params.grain or 0.0,
                params.contrast or 1.0, params.ok_chroma or 1.0)
        end
        return tok
    end

    -- Explicit ordered passes on the same object. No implicit deferral past
    -- arbitrary host effects or calls that may read the current pixels.
    function B.gpu_chain(passes)
        if raw_type(passes)~="table" or #passes<2 or #passes>16 then return false end
        local gn = B.gpu_native()
        if not gn or not gn.prepare_chain or not obj or not obj.effect then return false end
        local start,tokens = B.render.begin(obj),{}
        for i=1,#passes do
            local node = passes[i]
            if raw_type(node)~="table" or raw_type(node[2])~="table" then return false end
            local op,params = node[1],node[2]
            if (params.src or "object")~="object" or (params.target or "object")~="object"
                or op=="fluid_step" or op=="FluidStep" then return false end
            local ok,token=pcall(prepare_pass,gn,op,params)
            if not ok or raw_type(token)~="number" or token<=0 then return false end
            tokens[i]=token
        end
        local ok,token=pcall(gn.prepare_chain,tokens)
        return ok and B.render.submit(obj,"gfx",gn,token,start)
    end

    -- Adjacent color passes can share one host submission. A change to
    -- dimensions, source or a shader-only operation is a hard flush boundary.
    function B.gpu_pipeline()
        local passes={}
        local function flush()
            local n=#passes
            if n==0 then return end
            local ok,done
            if n>1 then ok,done=pcall(B.gpu_chain,passes) end
            for i=1,n do
                local p=passes[i]
                if not (ok and done) then pcall(B.gpu_dispatch,p[1],p[2]) end
                passes[i]=nil
            end
        end
        local function push(op,params)
            local prev=passes[#passes]
            if prev and (prev[2].w~=params.w or prev[2].h~=params.h) then flush() end
            passes[#passes+1]={op,params}
        end
        return push,flush
    end

    function B.gpu_dispatch(op, params)
        params = params or {}
        local target = params.target or "object"
        local src    = params.src or target
        local gn     = B.gpu_native()
        if gn and target == "object" and src == "object"
           and raw_type(obj) == "table" and raw_type(obj.effect) == "function" then
            local start = B.render.begin(obj)
            local tok = prepare_pass(gn,op,params)
            if tok and tok > 0 then
                if B.render.submit(obj, "gfx", gn, tok, start) then
                    return true, "native_gpu"
                end
            end
        end
        if params.native_only then return false, "native_unavailable" end
        if op == "jfa_sdf" or op == "JfaSdf" then return B.jfa_sdf(target, src, params), "hlsl"
        elseif op == "radiance_cascades" or op == "RadianceCascades" then return B.radiance_cascades_2d(target, src, params), "hlsl"
        elseif op == "kawase_bloom" or op == "KawaseBloom" then return B.dual_kawase_bloom(target, src, params), "hlsl"
        elseif op == "kuwahara" or op == "Kuwahara" then return B.anisotropic_kuwahara(target, src, params), "hlsl"
        elseif op == "agx_tonemap" or op == "AgxLut3dSpectral" then return B.agx_tonemap(target, src, params), "hlsl"
        elseif op == "fluid_step" or op == "FluidStep" then return B.fluid_gpu_step(params), "hlsl"
        end
        return false, "unsupported_op"
    end

    function B.jfa_sdf(target, src, opts)
        opts = opts or {}; target = target or "cache:aul2_sdf"; src = src or "object"
        local w, h = get_wh(opts)
        local alpha_thresh = opts.alpha_thresh or 0.5
        local mode = opts.mode or 0
        local ping = opts.ping or "cache:aul2_jfa_a"
        local pong = opts.pong or "cache:aul2_jfa_b"
        obj.copybuffer(ping, src); obj.copybuffer(pong, src)
        B.render.pixel(obj,"jfa_seed@SDF_JFA@Aul2Box_Shader", ping, src, { w, h, alpha_thresh, 0.0 }, "copy", "dot")
        local max_dim = max_safe(w, h)
        local step_px = 1
        while step_px * 2 < max_dim do step_px = step_px * 2 end
        local max_step = opts.max_dist and min_safe(step_px, max_safe(1, math_floor(opts.max_dist))) or step_px
        local s = 1; while s < max_step do s = s * 2 end; step_px = s
        local cur_src, cur_dst = ping, pong
        if B.render.jump(obj,"jfa_step@SDF_JFA@Aul2Box_Shader",pong,ping,w,h,step_px,opts.extra_pass ~= false) then
            cur_src = pong
        else
            while step_px >= 1 do
                B.render.pixel(obj,"jfa_step@SDF_JFA@Aul2Box_Shader", cur_dst, cur_src, { w, h, step_px, 0.0 }, "copy", "dot")
                cur_src, cur_dst = cur_dst, cur_src
                step_px = math_floor(step_px * 0.5)
            end
            if opts.extra_pass ~= false then
                B.render.pixel(obj,"jfa_step@SDF_JFA@Aul2Box_Shader", cur_dst, cur_src, { w, h, 1, 0.0 }, "copy", "dot")
                cur_src = cur_dst
            end
        end
        local outR, outG, outB    = B.hex_to_rgb(opts.outline_color or 0xffffff)
        local glowR, glowG, glowB = B.hex_to_rgb(opts.glow_color or 0x44ccff)
        if target ~= "object" and target ~= "tempbuffer" and target ~= "framebuffer" then obj.copybuffer(target, src) end
        B.render.pixel(obj,"jfa_sdf@SDF_JFA@Aul2Box_Shader", target, { cur_src, src }, {
            w, h, mode, opts.outline_width or 2.0, opts.glow_radius or 24.0, opts.glow_intensity or 1.5,
            opts.bevel_radius or 16.0, opts.contour_freq or 0.0,
            outR, outG, outB, glowR, glowG, glowB, opts.outer_only and 1.0 or 0.0, 0.0
        }, "copy", "clamp")
        return true
    end

    function B.radiance_cascades_2d(target, src, opts)
        opts = opts or {}; target = target or "object"; src = src or "object"
        local w, h = get_wh(opts)
        local orig_c, rad_c, sdf_c = "cache:aul2_rc_orig", "cache:aul2_rc_rad", "cache:aul2_rc_sdf"
        local ping, pong = "cache:aul2_rc_ping", "cache:aul2_rc_pong"
        obj.copybuffer(orig_c, src); obj.copybuffer(rad_c, src); obj.copybuffer(ping, src); obj.copybuffer(pong, src)
        local use_sdf = (opts.use_sdf ~= false)
        if use_sdf then
            B.jfa_sdf(sdf_c, orig_c, { w = w, h = h, alpha_thresh = opts.occluder_thresh or 0.2, mode = 0, extra_pass = false })
        else
            obj.copybuffer(sdf_c, orig_c)
        end
        local tR, tG, tB = B.hex_to_rgb(opts.tint or 0xffffff)
        B.render.pixel(obj,"rc_prepare@RadianceCascades@Aul2Box_Shader", rad_c, orig_c, {
            opts.emissive_thresh or 0.12, opts.emissive_boost or 2.5, opts.occluder_thresh or 0.2,
            opts.saturation or 1.15, tR, tG, tB, (opts.srgb_input ~= false) and 1.0 or 0.0
        }, "copy", "clamp")
        local num_casc = clamp(math_floor(opts.num_cascades or 5), 2, 6)
        local base_sp  = opts.base_spacing or 2.0
        local base_int = opts.base_interval or (base_sp * 2.0)
        local skyR, skyG, skyB = B.hex_to_rgb(opts.sky_color or 0x050812)
        local sky_str  = opts.sky_strength or 0.08
        local upper_buf, cur_dst = pong, ping
        for ci = num_casc - 1, 0, -1 do
            B.render.pixel(obj,"rc_cascade@RadianceCascades@Aul2Box_Shader", cur_dst, { rad_c, sdf_c, upper_buf }, {
                w, h, ci, num_casc, base_sp, base_int, opts.max_steps or 24,
                use_sdf and 1.0 or 0.0, skyR * sky_str, skyG * sky_str, skyB * sky_str, opts.ray_bias or 0.5
            }, "copy", "clamp")
            upper_buf, cur_dst = cur_dst, upper_buf
        end
        local ambR, ambG, ambB = B.hex_to_rgb(opts.ambient_color or 0x080c14)
        local amb_str = opts.ambient_strength or 0.04
        B.render.pixel(obj,"rc_resolve@RadianceCascades@Aul2Box_Shader", target, { upper_buf, orig_c }, {
            w, h, base_sp, opts.gi_strength or 1.35, opts.exposure or 1.0, opts.composite_mode or 0,
            (opts.use_agx ~= false) and 1.0 or 0.0, (opts.srgb_output ~= false) and 1.0 or 0.0,
            ambR * amb_str, ambG * amb_str, ambB * amb_str, 0.0
        }, "copy", "clamp")
        return true
    end

    function B.dual_kawase_bloom(target, src, opts)
        opts = opts or {}; target = target or "object"; src = src or "object"
        local w, h = get_wh(opts)
        local levels = clamp(math_floor(opts.levels or 5), 1, 6)
        local radius = opts.radius or 1.5
        local tR, tG, tB = B.hex_to_rgb(opts.tint or 0xffffff)
        local orig_c = "cache:aul2_bl_orig"
        obj.copybuffer(orig_c, src)
        local mips, prev = {}, orig_c
        for i = 1, levels do
            local cname = "cache:aul2_bl_m" .. tostring(i)
            mips[i] = cname; obj.copybuffer(cname, prev)
            B.render.pixel(obj,"kawase_down@CinematicPost@Aul2Box_Shader", cname, prev, {
                1.0 / w, 1.0 / h, radius * (2 ^ (i - 1)), (i == 1) and 1.0 or 0.0,
                opts.threshold or 0.75, opts.soft_knee or 0.5, opts.clamp_max or 32.0, 0.0
            }, "copy", "clamp")
            prev = cname
        end
        local scatter = clamp(opts.scatter or 0.72, 0.1, 1.2)
        for i = levels, 2, -1 do
            local hi, tmp = mips[i - 1], "cache:aul2_bl_tmp"
            obj.copybuffer(tmp, hi)
            B.render.pixel(obj,"kawase_up@CinematicPost@Aul2Box_Shader", hi, { mips[i], tmp }, {
                1.0 / w, 1.0 / h, radius * (2 ^ (i - 1)), scatter, 0.0, 1.0, 1.0, 1.0, 1.0, 0.0, 0.0, 0.0
            }, "copy", "clamp")
        end
        B.render.pixel(obj,"kawase_up@CinematicPost@Aul2Box_Shader", target, { mips[1], orig_c }, {
            1.0 / w, 1.0 / h, radius, opts.intensity or 0.85, 1.0, opts.orig_gain or 1.0, tR, tG, tB, 0.0, 0.0, 0.0
        }, "copy", "clamp")
        return true
    end

    -- Jimenez 2014 13-Tap Partial Karis Anti-Flicker Bloom + 9-Tap Tent Upsample
    function B.jimenez_bloom(target, src, opts)
        opts = opts or {}; target = target or "object"; src = src or "object"
        local w, h = get_wh(opts)
        local levels = clamp(math_floor(opts.levels or 5), 1, 6)
        local radius = clamp(safe_num(opts.radius, 1.25), 0.25, 16.0)
        local tR, tG, tB = B.hex_to_rgb(opts.tint or 0xffffff)
        local orig_c = "cache:aul2_jb_orig"
        obj.copybuffer(orig_c, src)
        local mips, prev = {}, orig_c
        for i = 1, levels do
            local cname = "cache:aul2_jb_m" .. tostring(i)
            mips[i] = cname; obj.copybuffer(cname, prev)
            local step_scale = radius * (2 ^ (i - 1))
            B.render.pixel(obj,"bloom_karis_down@FrontierVFX@Aul2Box_Shader", cname, prev, {
                step_scale / w, step_scale / h, (i == 1) and 1.0 or 0.0,
                opts.threshold or 0.8, opts.soft_knee or 0.5, opts.clamp_max or 32.0, 0.0, 0.0
            }, "copy", "clamp")
            prev = cname
        end
        local scatter = clamp(safe_num(opts.scatter, 0.72), 0.05, 1.5)
        for i = levels, 2, -1 do
            local hi, tmp = mips[i - 1], "cache:aul2_jb_tmp"
            obj.copybuffer(tmp, hi)
            local step_scale = radius * (2 ^ (i - 1))
            B.render.pixel(obj,"bloom_tent_up@FrontierVFX@Aul2Box_Shader", hi, { mips[i], tmp }, {
                step_scale / w, step_scale / h, scatter, 0.0, 1.0, 1.0, 1.0, 1.0
            }, "copy", "clamp")
        end
        local write = opts.final_write == true and B.render.final_pixel or B.render.pixel
        write(obj,"bloom_tent_up@FrontierVFX@Aul2Box_Shader", target, { mips[1], orig_c }, {
            radius / w, radius / h, opts.intensity or 0.9, 1.0, opts.orig_gain or 1.0, tR, tG, tB
        }, "copy", "clamp")
        return true
    end

    function B.cas_sharpen(target, src, opts)
        opts = opts or {}; target = target or "object"; src = src or "object"
        local w, h = get_wh(opts)
        local write = opts.final_write == true and B.render.final_pixel or B.render.pixel
        write(obj,"cas_sharpen@FrontierVFX@Aul2Box_Shader", target, src, {
            w, h, saturate(safe_num(opts.sharpness, 0.75)), (opts.hdr_mode ~= false) and 1.0 or 0.0
        }, "copy", "clamp")
        return true
    end

    function B.film_halation(target, src, opts)
        opts = opts or {}; target = target or "object"; src = src or "object"
        local w, h = get_wh(opts)
        local orig_c, m1, m2 = "cache:aul2_hal_orig", "cache:aul2_hal_m1", "cache:aul2_hal_m2"
        obj.copybuffer(orig_c, src); obj.copybuffer(m1, src); obj.copybuffer(m2, src)
        local r1 = clamp(safe_num(opts.inner_radius, 3.0), 0.5, 32.0)
        local r2 = clamp(safe_num(opts.outer_radius, 14.0), 1.0, 64.0)
        B.render.pixel(obj,"bloom_karis_down@FrontierVFX@Aul2Box_Shader", m1, orig_c, {
            r1 / w, r1 / h, 1.0, opts.threshold or 0.72, opts.soft_knee or 0.45, 32.0, 0.0, 0.0
        }, "copy", "clamp")
        B.render.pixel(obj,"bloom_karis_down@FrontierVFX@Aul2Box_Shader", m2, m1, {
            r2 / w, r2 / h, 0.0, 0.0, 0.1, 32.0, 0.0, 0.0
        }, "copy", "clamp")
        B.render.pixel(obj,"film_halation@FrontierVFX@Aul2Box_Shader", target, { orig_c, m1, m2 }, {
            w, h, safe_num(opts.intensity, 0.65), safe_num(opts.tail_mix, 0.55),
            safe_num(opts.red_weight, 1.0), safe_num(opts.green_weight, 0.34),
            safe_num(opts.blue_weight, 0.03), (opts.srgb_io ~= false) and 1.0 or 0.0
        }, "copy", "clamp")
        return true
    end

    function B.bokeh_catseye(target, src, opts)
        opts = opts or {}; target = target or "object"; src = src or "object"
        local w, h = get_wh(opts)
        B.render.pixel(obj,"bokeh_catseye@FrontierVFX@Aul2Box_Shader", target, src, {
            w, h, clamp(safe_num(opts.radius, 18.0), 0.5, 96.0),
            clamp(safe_num(opts.catseye, 0.65), 0.0, 2.0),
            clamp(safe_num(opts.barrel_ratio, 1.05), 0.5, 2.0),
            safe_num(opts.highlight_boost, 1.5),
            safe_num(opts.loca_shift, 0.08),
            opts.frame or (raw_type(obj) == "table" and obj.frame or 0)
        }, "copy", "clamp")
        return true
    end

    function B.dither_stbn(target, src, opts)
        opts = opts or {}; target = target or "object"; src = src or "object"
        local w, h = get_wh(opts)
        B.render.pixel(obj,"dither_stbn@FrontierVFX@Aul2Box_Shader", target, src, {
            w, h, clamp(safe_num(opts.bits, 8.0), 2.0, 12.0),
            safe_num(opts.strength, 1.0),
            opts.frame or (raw_type(obj) == "table" and obj.frame or 0),
            opts.mode or 0, 0.0, 0.0
        }, "copy", "dot")
        return true
    end

    -- Burt-Adelson 4-level Laplacian Multi-Band Pyramid Blend
    function B.laplacian_blend(target, src_a, src_b, opts)
        opts = opts or {}; target = target or "object"; src_a = src_a or "object"; src_b = src_b or "framebuffer"
        local w, h = get_wh(opts)
        local ga, gb = { "cache:aul2_lp_a0", "cache:aul2_lp_a1", "cache:aul2_lp_a2", "cache:aul2_lp_a3" },
                       { "cache:aul2_lp_b0", "cache:aul2_lp_b1", "cache:aul2_lp_b2", "cache:aul2_lp_b3" }
        local tmp = "cache:aul2_lp_tmp"
        obj.copybuffer(ga[1], src_a); obj.copybuffer(gb[1], src_b); obj.copybuffer(tmp, src_a)
        for k = 2, 4 do
            local step_sc = 2 ^ (k - 2)
            obj.copybuffer(ga[k], ga[k - 1]); obj.copybuffer(gb[k], gb[k - 1])
            B.render.pixel(obj,"laplacian_reduce@FrontierVFX@Aul2Box_Shader", tmp, ga[k - 1], { step_sc / w, 0.0, 0.0, 0.0 }, "copy", "clamp")
            B.render.pixel(obj,"laplacian_reduce@FrontierVFX@Aul2Box_Shader", ga[k], tmp, { 0.0, step_sc / h, 0.0, 0.0 }, "copy", "clamp")
            B.render.pixel(obj,"laplacian_reduce@FrontierVFX@Aul2Box_Shader", tmp, gb[k - 1], { step_sc / w, 0.0, 0.0, 0.0 }, "copy", "clamp")
            B.render.pixel(obj,"laplacian_reduce@FrontierVFX@Aul2Box_Shader", gb[k], tmp, { 0.0, step_sc / h, 0.0, 0.0 }, "copy", "clamp")
        end
        local acc = "cache:aul2_lp_acc"
        obj.copybuffer(acc, ga[4])
        local split = clamp(safe_num(opts.progress, 0.5), 0.0, 1.0)
        local feather = clamp(safe_num(opts.feather, 0.15), 0.005, 1.0)
        local ang = safe_num(opts.angle_deg, 0.0) * DEG2RAD
        local mask_mode = opts.mask_mode or 0
        -- Base coarse level blend (k = 4)
        B.render.pixel(obj,"laplacian_expand_blend@FrontierVFX@Aul2Box_Shader", acc, { ga[4], gb[4], ga[4], gb[4], ga[4] }, {
            w, h, split, feather, math_cos(ang), math_sin(ang), mask_mode, 1.0
        }, "copy", "clamp")
        -- Reconstruct fine detail bands k = 3 -> 1
        for k = 3, 1, -1 do
            local dst = (k == 1) and target or tmp
            B.render.pixel(obj,"laplacian_expand_blend@FrontierVFX@Aul2Box_Shader", dst, { ga[k], gb[k], ga[k + 1], gb[k + 1], acc }, {
                w, h, split, feather * (0.5 ^ (4 - k)), math_cos(ang), math_sin(ang), mask_mode, 0.0
            }, "copy", "clamp")
            if k > 1 then obj.copybuffer(acc, tmp) end
        end
        return true
    end

    function B.sdf_bevel_neon(target, src, opts)
        opts = opts or {}; target = target or "object"; src = src or "object"
        local w, h = get_wh(opts)
        local sdf_c = opts.sdf_cache or "cache:aul2_sbn_sdf"
        if not opts.sdf_cache then
            B.jfa_sdf(sdf_c, src, { w = w, h = h, alpha_thresh = opts.alpha_thresh or 0.5, mode = 0, extra_pass = true })
        end
        local cR, cG, cB = B.hex_to_rgb(opts.neon_color or 0x38bdf8)
        local lR, lG, lB = B.hex_to_rgb(opts.light_color or 0xfff4e0)
        B.render.pixel(obj,"sdf_bevel_neon@FrontierGeom@Aul2Box_Shader", target, { src, sdf_c }, {
            w, h,
            clamp(safe_num(opts.bevel_width, 14.0), 0.5, 128.0),
            clamp(safe_num(opts.bevel_slope, 1.2), 0.0, 8.0),
            opts.profile or 2,
            clamp(safe_num(opts.neon_width, 3.0), 0.0, 64.0),
            safe_num(opts.neon_offset, 2.0),
            safe_num(opts.neon_intensity, 1.8),
            safe_num(opts.light_azim_deg, 40.0) * DEG2RAD,
            safe_num(opts.light_elev_deg, 42.0) * DEG2RAD,
            cR, cG, cB, lR, lG, lB,
            safe_num(opts.spec_power, 32.0), 0.0, 0.0, 0.0
        }, "copy", "clamp")
        return true
    end

    function B.conformal_mobius_droste(target, src, opts)
        opts = opts or {}; target = target or "object"; src = src or "object"
        local w, h = get_wh(opts)
        B.render.pixel(obj,"conformal_mobius_droste@FrontierGeom@Aul2Box_Shader", target, src, {
            w, h, opts.mode or 0,
            safe_num(opts.r1, 0.22), safe_num(opts.r2, 0.88),
            safe_num(opts.branches, 1.0), safe_num(opts.twists, 1.0),
            safe_num(opts.zoom, 1.0), safe_num(opts.rot_deg, 0.0) * DEG2RAD,
            safe_num(opts.shift_x, 0.0), safe_num(opts.shift_y, 0.0),
            safe_num(opts.time, 0.0)
        }, "copy", "loop")
        return true
    end

    function B.conformal_poincare_tile(target, src, opts)
        opts = opts or {}; target = target or "object"; src = src or "object"
        local w, h = get_wh(opts)
        B.render.pixel(obj,"conformal_poincare_tile@FrontierGeom@Aul2Box_Shader", target, src, {
            w, h,
            clamp(math_floor(safe_num(opts.p, 7)), 3, 12),
            clamp(math_floor(safe_num(opts.q, 3)), 3, 12),
            safe_num(opts.zoom, 1.0), safe_num(opts.rot_deg, 0.0) * DEG2RAD,
            safe_num(opts.pan_x, 0.0), safe_num(opts.pan_y, 0.0),
            safe_num(opts.edge_width, 0.015), safe_num(opts.parity_tint, 0.12),
            0.0, 0.0
        }, "copy", "clamp")
        return true
    end

    function B.saber_plasma_sdf(target, src, opts)
        opts = opts or {}; target = target or "object"; src = src or "object"
        local w, h = get_wh(opts)
        local sdf_c = opts.sdf_cache or "cache:aul2_saber_sdf"
        if not opts.sdf_cache then
            B.jfa_sdf(sdf_c, src, { w = w, h = h, alpha_thresh = opts.alpha_thresh or 0.4, mode = 0, extra_pass = false })
        end
        local cR, cG, cB = B.hex_to_rgb(opts.core_color or 0xe0f8ff)
        local gR, gG, gB = B.hex_to_rgb(opts.glow_color or 0x2288ff)
        B.render.pixel(obj,"saber_plasma_sdf@FrontierVFX@Aul2Box_Shader", target, { src, sdf_c }, {
            w, h, safe_num(opts.time, 0.0),
            clamp(safe_num(opts.core_width, 3.5), 0.5, 48.0),
            clamp(safe_num(opts.glow_spread, 28.0), 1.0, 200.0),
            safe_num(opts.intensity, 2.2),
            safe_num(opts.flicker_amp, 0.35),
            safe_num(opts.noise_scale, 0.035),
            safe_num(opts.noise_amp, 10.0),
            opts.composite_mode or 0,
            cR, cG, cB, gR, gG, gB
        }, "copy", "clamp")
        return true
    end

    function B.shadow_area_cone(target, src, opts)
        opts = opts or {}; target = target or "object"; src = src or "object"
        local w, h = get_wh(opts)
        local sR, sG, sB = B.hex_to_rgb(opts.color or 0x050812)
        B.render.pixel(obj,"shadow_area_cone@FrontierVFX@Aul2Box_Shader", target, src, {
            w, h,
            safe_num(opts.angle_deg, 45.0) * DEG2RAD,
            clamp(safe_num(opts.length, 90.0), 1.0, 600.0),
            clamp(safe_num(opts.softness, 0.35), 0.01, 2.0),
            clamp(safe_num(opts.opacity, 0.85), 0.0, 1.0),
            clamp(safe_num(opts.falloff, 1.2), 0.1, 4.0),
            opts.shadow_only and 1.0 or 0.0,
            sR, sG, sB, opts.frame or (raw_type(obj) == "table" and obj.frame or 0)
        }, "copy", "clip")
        return true
    end

    function B.sapphire_glint(target, src, opts)
        opts = opts or {}; target = target or "object"; src = src or "object"
        local w, h = get_wh(opts)
        local tR, tG, tB = B.hex_to_rgb(opts.tint or 0xffffff)
        B.render.pixel(obj,"sapphire_glint@FrontierVFX@Aul2Box_Shader", target, src, {
            w, h,
            clamp(safe_num(opts.threshold, 0.78), 0.0, 4.0),
            clamp(safe_num(opts.intensity, 1.4), 0.0, 8.0),
            clamp(safe_num(opts.ray_len, 72.0), 2.0, 320.0),
            clamp(math_floor(safe_num(opts.rays, 6)), 2, 12),
            safe_num(opts.angle_deg, 15.0) * DEG2RAD,
            clamp(safe_num(opts.chroma, 0.45), 0.0, 2.0),
            tR, tG, tB, 0.0
        }, "copy", "clamp")
        return true
    end

    function B.inertial_shake_blur(target, src, opts)
        opts = opts or {}; target = target or "object"; src = src or "object"
        local w, h = get_wh(opts)
        B.render.pixel(obj,"inertial_shake_blur@FrontierVFX@Aul2Box_Shader", target, src, {
            w, h,
            safe_num(opts.dx, 0.0), safe_num(opts.dy, 0.0),
            safe_num(opts.rot_rad, 0.0), max_safe(safe_num(opts.zoom, 1.0), 0.1),
            safe_num(opts.vel_x, 0.0), safe_num(opts.vel_y, 0.0),
            safe_num(opts.vel_rot, 0.0),
            clamp(safe_num(opts.shutter, 0.5), 0.0, 2.0),
            opts.wrap_mode or 1,
            opts.frame or (raw_type(obj) == "table" and obj.frame or 0)
        }, "copy", "clamp")
        return true
    end

    function B.ntsc_vhs_yiq(target, src, opts)
        opts = opts or {}; target = target or "object"; src = src or "object"
        local w, h = get_wh(opts)
        B.render.pixel(obj,"ntsc_vhs_yiq@FrontierVFX@Aul2Box_Shader", target, src, {
            w, h, safe_num(opts.time, 0.0),
            clamp(safe_num(opts.chroma_blur, 3.0), 0.0, 24.0),
            clamp(safe_num(opts.crosstalk, 0.45), 0.0, 2.0),
            clamp(safe_num(opts.head_switch, 0.55), 0.0, 2.0),
            clamp(safe_num(opts.tracking_noise, 0.35), 0.0, 2.0),
            clamp(safe_num(opts.scanlines, 0.3), 0.0, 1.0),
            clamp(safe_num(opts.roll_amount, 0.0), -1.0, 1.0),
            clamp(safe_num(opts.roll_dir, 0.0), 0.0, 2.0),
            clamp(safe_num(opts.roll_speed, 0.55), 0.05, 4.0),
            clamp(safe_num(opts.roll_width, 0.14), 0.02, 0.60)
        }, "copy", "clamp")
        return true
    end

    function B.anisotropic_kuwahara(target, src, opts)
        opts = opts or {}; target = target or "object"; src = src or "object"
        local w, h = get_wh(opts)
        local src_c, ten_c = "cache:aul2_kw_src", "cache:aul2_kw_ten"
        obj.copybuffer(src_c, src); obj.copybuffer(ten_c, src)
        B.render.pixel(obj,"kuwahara_tensor@CinematicPost@Aul2Box_Shader", ten_c, src_c, { w, h, opts.sigma_rho or 2.0, 0.0 }, "copy", "clamp")
        B.render.pixel(obj,"kuwahara_aniso@CinematicPost@Aul2Box_Shader", target, { src_c, ten_c }, {
            w, h, opts.radius or 5.0, opts.sharpness or 8.0, opts.eccentricity or 1.0, opts.q_power or 8.0, 0.0, 0.0
        }, "copy", "clamp")
        return true
    end

    function B.auto_normal(target, src, opts)
        opts = opts or {}; target = target or "cache:aul2_norm"; src = src or "object"
        local w, h = get_wh(opts)
        local sdf_c = opts.sdf_cache or "cache:aul2_norm_sdf"
        local use_sdf = (opts.use_sdf == true)
        if use_sdf and not opts.sdf_cache then
            B.jfa_sdf(sdf_c, src, { w = w, h = h, mode = 0, extra_pass = false })
        elseif not use_sdf then
            obj.copybuffer(sdf_c, src)
        end
        if target ~= "object" and target ~= "tempbuffer" then obj.copybuffer(target, src) end
        B.render.pixel(obj,"auto_normal@LightingPBR@Aul2Box_Shader", target, { src, sdf_c }, {
            w, h, opts.normal_strength or 3.5, opts.bevel_width or 14.0, opts.bevel_height or 0.65,
            use_sdf and 1.0 or 0.0, opts.height_mode or 0, opts.radius or 1
        }, "copy", "clamp")
        return target
    end

    function B.relight_25d(target, src, opts)
        opts = opts or {}; target = target or "object"; src = src or "object"
        local w, h = get_wh(opts)
        local src_c, norm_c = "cache:aul2_pbr_src", opts.normal_cache or "cache:aul2_pbr_norm"
        obj.copybuffer(src_c, src)
        if not opts.normal_cache then B.auto_normal(norm_c, src_c, opts) end
        local lR, lG, lB = B.hex_to_rgb(opts.light_color or 0xfff4e6)
        local sR, sG, sB = B.hex_to_rgb(opts.sky_color or 0x6ea4e8)
        local gR, gG, gB = B.hex_to_rgb(opts.ground_color or 0x241f1c)
        B.render.pixel(obj,"relight_pbr@LightingPBR@Aul2Box_Shader", target, { src_c, norm_c }, {
            w, h, opts.light_x or 0.4, opts.light_y or -0.4, opts.light_z or 1.2,
            lR, lG, lB, opts.light_intensity or 2.8, opts.light_type or 0,
            opts.metallic or 0.25, opts.roughness or 0.28, opts.anisotropy or 0.0, (opts.aniso_angle_deg or 0.0) * DEG2RAD,
            opts.clearcoat or 0.0, opts.clearcoat_rough or 0.12, opts.sheen or 0.0, opts.sheen_rough or 0.45,
            opts.irid_weight or 0.0, opts.irid_thickness_nm or 420.0, opts.irid_ior or 1.38,
            opts.env_strength or 0.35, sR, sG, sB, gR, gG, gB,
            opts.rim_strength or 0.3, opts.exposure or 1.0,
            (opts.use_agx ~= false) and 1.0 or 0.0, (opts.srgb_io ~= false) and 1.0 or 0.0
        }, "copy", "clamp")
        return norm_c
    end

    function B.god_rays(target, src, opts)
        opts = opts or {}; target = target or "object"; src = src or "object"
        local w, h = get_wh(opts)
        local tR, tG, tB = B.hex_to_rgb(opts.tint or 0xffe8c4)
        B.render.pixel(obj,"god_rays@LightingPBR@Aul2Box_Shader", target, src, {
            w, h, opts.light_u or 0.5, opts.light_v or 0.25, opts.density or 0.85, opts.weight or 0.08,
            opts.decay or 0.96, opts.exposure or 1.1, opts.samples or 32, opts.hg_g or 0.55,
            tR, tG, tB, opts.thresh or 0.15, opts.blend_mode or 0,
            opts.frame_seed or (raw_type(obj) == "table" and obj.frame or 0)
        }, "copy", "clip")
        return true
    end

    function B.caustics(target, src, opts)
        opts = opts or {}; target = target or "object"; src = src or "object"
        local w, h = get_wh(opts)
        local cR, cG, cB = B.hex_to_rgb(opts.color or 0x88e8ff)
        B.render.pixel(obj,"caustics@LightingPBR@Aul2Box_Shader", target, src, {
            w, h, opts.time or (raw_type(obj) == "table" and obj.time or 0.0),
            opts.scale or 1.5, opts.depth or 1.2, opts.intensity or 0.9, opts.dispersion or 0.15,
            opts.speed or 1.0, opts.octaves or 3, opts.blend_mode or 0, cR, cG, cB, 0.0
        }, "copy", "clamp")
        return true
    end

    function B.ssr_2d(target, src, normal_cache, opts)
        opts = opts or {}; target = target or "object"; src = src or "object"
        local w, h = get_wh(opts)
        local nc = normal_cache or B.auto_normal("cache:aul2_ssr_n", src, opts)
        local write = opts.final_write == true and B.render.final_pixel or B.render.pixel
        write(obj,"ssr_2d@LightingPBR@Aul2Box_Shader", target, { src, nc }, {
            w, h, opts.max_dist or 140.0, opts.steps or 24, opts.thickness or 0.18, opts.roughness or 0.15,
            opts.fresnel_f0 or 0.08, opts.strength or 0.75, opts.height_scale or 1.0,
            opts.plane_mode and 1.0 or 0.0, opts.plane_y or 0.65, 0.0
        }, "copy", "clamp")
        return true
    end

    function B.gtao_25d(target, src, normal_cache, opts)
        opts = opts or {}; target = target or "object"; src = src or "object"
        local w, h = get_wh(opts)
        local nc = normal_cache or B.auto_normal("cache:aul2_ao_n", src, opts)
        B.render.pixel(obj,"gtao_25d@LightingPBR@Aul2Box_Shader", target, { src, nc }, {
            w, h, opts.radius or 24.0, opts.slices or 4, opts.steps or 6, opts.height_scale or 1.0,
            opts.power or 1.3, opts.multi_bounce or 0.5, opts.output_mode or 0,
            opts.frame_seed or (raw_type(obj) == "table" and obj.frame or 0), 0.0, 0.0
        }, "copy", "clamp")
        return true
    end

    function B.spectral_dispersion(target, src, opts)
        opts = opts or {}; target = target or "object"; src = src or "object"
        local w, h = get_wh(opts)
        B.render.pixel(obj,"spectral_ca@CinematicPost@Aul2Box_Shader", target, src, {
            w, h, opts.strength or 1.0, opts.center_u or 0.5, opts.center_v or 0.5,
            opts.radial_pow or 1.4, opts.tangential or 0.0, opts.falloff or 1.0
        }, "copy", "clamp")
        return true
    end

    function B.agx_tonemap(target, src, opts)
        opts = opts or {}; target = target or "object"; src = src or "object"
        local mode = opts.mode or 0
        if raw_type(mode) == "string" then
            if mode == "agx" then mode = 0
            elseif mode == "pbr_neutral" then mode = 1
            elseif mode == "aces" then mode = 2
            elseif mode == "reinhard" then mode = 3
            else mode = 4 end
        end
        B.render.pixel(obj,"tonemap_color@CinematicPost@Aul2Box_Shader", target, src, {
            mode, opts.exposure_ev or 0.0, opts.punchy or 0.35,
            opts.out_linear and 1.0 or 0.0, (opts.srgb_input ~= false) and 1.0 or 0.0,
            opts.ok_lightness or 0.0, opts.ok_chroma or 1.0, (opts.ok_hue_deg or 0.0) * DEG2RAD,
            opts.temp or 0.0, opts.tint or 0.0, opts.contrast or 1.0, opts.vignette or 0.0
        }, "copy", "clamp")
        return true
    end

    function B.noise_gen(target, src, opts)
        opts = opts or {}; target = target or "object"; src = src or "object"
        local w, h = get_wh(opts)
        local kind = opts.kind or "simplex2s"
        local c1R, c1G, c1B = B.hex_to_rgb(opts.col1 or 0x0b1020)
        local c2R, c2G, c2B = B.hex_to_rgb(opts.col2 or 0x60d8ff)
        if kind == "perlin_worley" or kind == "voronoi" then
            B.render.pixel(obj,"perlin_worley@NoiseTurbulence@Aul2Box_Shader", target, src, {
                w, h, opts.scale or 1.5, opts.time or 0.0, opts.seed or 1, opts.mode or 0, opts.octaves or 3,
                opts.jitter or 0.9, opts.smooth_k or 0.2, opts.edge_width or 0.06, opts.blend or 1.0, 0.0,
                c1R, c1G, c1B, c2R, c2G, c2B
            }, "copy", "clamp")
        elseif kind == "gabor" or kind == "phasor" then
            B.render.pixel(obj,"gabor_phasor@NoiseTurbulence@Aul2Box_Shader", target, src, {
                w, h, opts.scale or 1.5, opts.freq or 2.0, (opts.angle_deg or 30.0) * DEG2RAD,
                opts.bandwidth or 1.2, opts.time or 0.0, opts.seed or 1,
                (kind == "phasor") and 1.0 or (opts.mode or 0), opts.profile or 0, opts.contrast or 1.2, opts.blend or 1.0,
                c1R, c1G, c1B, c2R, c2G, c2B, 0.0, 0.0
            }, "copy", "clamp")
        else
            B.render.pixel(obj,"simplex2s_fbm@NoiseTurbulence@Aul2Box_Shader", target, src, {
                w, h, opts.scale or 1.5, opts.time or 0.0, opts.seed or 1, opts.octaves or 5,
                opts.lacunarity or 2.05, opts.gain or 0.5, opts.warp or 0.4, opts.mode or 0,
                opts.blend or 1.0, opts.contrast or 1.15, c1R, c1G, c1B, c2R, c2G, c2B, 0.0, 0.0
            }, "copy", "clamp")
        end
        return true
    end

    function B.curl_turbulence_warp(target, src, opts)
        opts = opts or {}; target = target or "object"; src = src or "object"
        local w, h = get_wh(opts)
        local sdf_c = opts.sdf_cache or "cache:aul2_curl_sdf"
        local use_sdf = (opts.use_sdf == true)
        if use_sdf and not opts.sdf_cache then
            B.jfa_sdf(sdf_c, src, { w = w, h = h, mode = 0, extra_pass = false })
        elseif not use_sdf then
            obj.copybuffer(sdf_c, src)
        end
        B.render.pixel(obj,"curl_warp@NoiseTurbulence@Aul2Box_Shader", target, { src, sdf_c }, {
            w, h, opts.scale or 1.5, opts.time or 0.0, opts.seed or 1, opts.strength_px or 28.0,
            opts.octaves or 3, opts.warp_levels or 2, use_sdf and 1.0 or 0.0, opts.sdf_ramp_px or 32.0,
            opts.advect_steps or 3, opts.output_mode or 0
        }, "copy", opts.sampler or "clamp")
        return true
    end

    function B.dither_bluenoise(target, src, opts)
        opts = opts or {}; target = target or "object"; src = src or "object"
        local w, h = get_wh(opts)
        local write = opts.final_write == true and B.render.final_pixel or B.render.pixel
        write(obj,"dither_bluenoise@NoiseTurbulence@Aul2Box_Shader", target, src, {
            w, h, opts.bits or 8.0, opts.mode or 0, opts.strength or 1.0,
            opts.frame or (raw_type(obj) == "table" and obj.frame or 0), opts.monochrome and 1.0 or 0.0, 0.0
        }, "copy", "dot")
        return true
    end

    function B.mls_deform(target, src, p_pts, q_pts, opts)
        opts = opts or {}; target = target or "object"; src = src or "object"
        local w, h = get_wh(opts)
        local n = min_safe(8, min_safe(#(p_pts or {}), #(q_pts or {})))
        local cb = { w, h, n, opts.mode or 0, opts.alpha or 1.0, (opts.bicubic ~= false) and 1.0 or 0.0, 0.0, 0.0 }
        for i = 1, 8 do local pt = p_pts[i]; cb[#cb+1] = pt and pt[1] or 0.5; cb[#cb+1] = pt and pt[2] or 0.5 end
        for i = 1, 8 do local qt = q_pts[i]; cb[#cb+1] = qt and qt[1] or 0.5; cb[#cb+1] = qt and qt[2] or 0.5 end
        B.render.pixel(obj,"mls_rigid@DeformWarp@Aul2Box_Shader", target, src, cb, "copy", opts.sampler or "clip")
        return true
    end

    function B.conformal_lens(target, src, opts)
        opts = opts or {}; target = target or "object"; src = src or "object"
        local w, h = get_wh(opts)
        B.render.pixel(obj,"conformal_lens@DeformWarp@Aul2Box_Shader", target, src, {
            w, h, opts.mode or 0, opts.p0 or 0.0, opts.p1 or 0.0, opts.p2 or 0.0,
            opts.p3 or 0.0, opts.p4 or 0.0, opts.p5 or 0.0, opts.center_u or 0.5, opts.center_v or 0.5,
            opts.zoom or 1.0, opts.filter_mode or 1, 0.0, 0.0, 0.0
        }, "copy", opts.sampler or "clip")
        return true
    end

    function B.pom_displace(target, src, height_src, opts)
        opts = opts or {}; target = target or "object"; src = src or "object"
        local w, h = get_wh(opts)
        B.render.pixel(obj,"pom_displace@DeformWarp@Aul2Box_Shader", target, { src, height_src or src }, {
            w, h, opts.view_x or 0.25, opts.view_y or -0.2, opts.height_scale or 0.05, opts.steps or 20,
            opts.shadows and 1.0 or 0.0, opts.light_x or 0.5, opts.light_y or -0.5, opts.light_z or 1.0,
            opts.shadow_strength or 0.7, (opts.use_luma ~= false) and 1.0 or 0.0
        }, "copy", "clamp")
        return true
    end

    function B.page_curl(target, front_src, back_src, opts)
        opts = opts or {}; target = target or "object"; front_src = front_src or "object"
        local w, h = get_wh(opts)
        B.render.pixel(obj,"page_curl@DeformWarp@Aul2Box_Shader", target, { front_src, back_src or front_src }, {
            w, h, opts.progress or 0.35, (opts.angle_deg or 30.0) * DEG2RAD, opts.radius_px or 90.0,
            opts.back_tint or 0.45, opts.shadow or 0.65, opts.spec or 0.45, back_src and 1.0 or 0.0, 0.0, 0.0, 0.0
        }, "copy", "clip")
        return true
    end

    function B.flow_advect(target, src, flow_src, opts)
        opts = opts or {}; target = target or "object"; src = src or "object"
        local w, h = get_wh(opts)
        B.render.pixel(obj,"flow_advect@DeformWarp@Aul2Box_Shader", target, { src, flow_src or src }, {
            w, h, opts.mode or 1, opts.strength or 45.0, opts.steps or 6, opts.center_u or 0.5, opts.center_v or 0.5,
            opts.brush_radius or 0.32, (opts.brush_angle_deg or 90.0) * DEG2RAD, opts.shutter_blur or 1.0,
            flow_src and 1.0 or 0.0, opts.frame_seed or (raw_type(obj) == "table" and obj.frame or 0)
        }, "copy", opts.sampler or "clamp")
        return true
    end

    local _lut_cache_mem = {}
    function B.parse_cube_lut(filepath)
        if raw_type(filepath) ~= "string" or filepath == "" then return nil, "empty path" end
        if _lut_cache_mem[filepath] then return _lut_cache_mem[filepath] end
        if not (io and raw_type(io.open) == "function") then return nil, "io_unavailable" end
        local f, err = io.open(filepath, "rb")
        if not f then return nil, err end
        local size, dmin, dmax, data, idx = 0, {0,0,0}, {1,1,1}, {}, 0
        for line in f:lines() do
            local s = line:match("^%s*(.-)%s*$")
            if s ~= "" and s:sub(1, 1) ~= "#" then
                local n = s:match("^LUT_3D_SIZE%s+(%d+)")
                if n then size = tonumber(n) or 0
                elseif s:sub(1, 10) == "DOMAIN_MIN" then
                    local a, b, c = s:match("DOMAIN_MIN%s+([%-%d%.eE]+)%s+([%-%d%.eE]+)%s+([%-%d%.eE]+)")
                    if a then dmin = { tonumber(a), tonumber(b), tonumber(c) } end
                elseif s:sub(1, 10) == "DOMAIN_MAX" then
                    local a, b, c = s:match("DOMAIN_MAX%s+([%-%d%.eE]+)%s+([%-%d%.eE]+)%s+([%-%d%.eE]+)")
                    if a then dmax = { tonumber(a), tonumber(b), tonumber(c) } end
                else
                    local r, g, b = s:match("^([%-%d%.eE]+)%s+([%-%d%.eE]+)%s+([%-%d%.eE]+)")
                    if r then
                        idx = idx + 1; data[idx] = saturate(tonumber(r) or 0.0)
                        idx = idx + 1; data[idx] = saturate(tonumber(g) or 0.0)
                        idx = idx + 1; data[idx] = saturate(tonumber(b) or 0.0)
                    end
                end
            end
        end
        f:close()
        if not (size >= 2 and size <= 65 and idx >= size * size * size * 3) then return nil, "invalid .cube size" end
        local lut = { size = size, dmin = dmin, dmax = dmax, data = data }
        _lut_cache_mem[filepath] = lut
        return lut
    end

    function B.make_procedural_lut(size, preset)
        size = clamp(math_floor(size or 17), 4, 33)
        local key = "_proc_" .. tostring(size) .. "_" .. tostring(preset or 0)
        if _lut_cache_mem[key] then return _lut_cache_mem[key] end
        local data, idx, inv = {}, 0, 1.0 / (size - 1)
        for bi = 0, size - 1 do
            local b = bi * inv
            for gi = 0, size - 1 do
                local g = gi * inv
                for ri = 0, size - 1 do
                    local r = ri * inv
                    local ro, go, bo = r, g, b
                    if preset == 1 then
                        local lum = 0.2126 * r + 0.7152 * g + 0.0722 * b
                        local sh, hi = (1.0 - lum) ^ 2, lum * lum
                        ro = saturate(r * (1.0 + 0.18 * hi - 0.12 * sh))
                        go = saturate(g * (1.0 + 0.04 * sh + 0.03 * hi))
                        bo = saturate(b * (1.0 + 0.22 * sh - 0.14 * hi))
                    elseif preset == 2 then
                        ro = saturate(lerp(r, r*r*(3-2*r), 0.45) * 1.05 + 0.015)
                        go = saturate(lerp(g, g*g*(3-2*g), 0.40) * 0.99 + 0.008)
                        bo = saturate(lerp(b, b*b*(3-2*b), 0.50) * 0.92 + 0.025)
                    elseif preset == 3 then
                        local L, a, bb = B.rgb_to_oklab(r, g, b)
                        ro, go, bo = B.oklab_to_rgb(L, a * 1.35 + 0.025, bb * 1.25 - 0.03)
                    end
                    idx = idx + 1; data[idx] = saturate(ro)
                    idx = idx + 1; data[idx] = saturate(go)
                    idx = idx + 1; data[idx] = saturate(bo)
                end
            end
        end
        local lut = { size = size, data = data }
        _lut_cache_mem[key] = lut
        return lut
    end

    function B.upload_lut3d_cache(lut, cache_name)
        if not lut or not lut.size or not lut.data then return false end
        cache_name = cache_name or "cache:aul2_lut3d"
        local N = lut.size
        obj.clearbuffer("tempbuffer", N * N, N)
        local pdata, pw, ph = obj.getpixeldata("tempbuffer", "rgba")
        if pdata and HAS_FFI then
            _G._AUL2_PIX_PIN = pdata
            local ptr = ffi.cast("uint8_t*", pdata)
            local d, k = lut.data, 1
            for bi = 0, N - 1 do
                for gi = 0, N - 1 do
                    local row = gi * pw
                    for ri = 0, N - 1 do
                        local off = (row + ri + bi * N) * 4
                        ptr[off]     = math_floor(saturate(d[k])     * 255.0 + 0.5)
                        ptr[off + 1] = math_floor(saturate(d[k + 1]) * 255.0 + 0.5)
                        ptr[off + 2] = math_floor(saturate(d[k + 2]) * 255.0 + 0.5)
                        ptr[off + 3] = 255
                        k = k + 3
                    end
                end
            end
            obj.putpixeldata("tempbuffer", pdata, pw, ph, "rgba")
            _G._AUL2_PIX_PIN = nil
        else
            local nat = B.core()
            if nat and raw_type(nat.lut3d_fill_strip) == "function" and pdata then
                nat.lut3d_fill_strip(pdata, pw, ph, N, lut.data)
                obj.putpixeldata("tempbuffer", pdata, pw, ph, "rgba")
            end
        end
        obj.copybuffer(cache_name, "tempbuffer")
        return true, N
    end

    function B.apply_lut3d(target, src, lut_cache, opts)
        opts = opts or {}; target = target or "object"; src = src or "object"; lut_cache = lut_cache or "cache:aul2_lut3d"
        B.render.pixel(obj,"lut3d_tetra@CinematicPost@Aul2Box_Shader", target, { src, lut_cache }, {
            opts.lut_size or 17, opts.strength or 1.0, opts.layout_mode or 0, 0.0
        }, "copy", "dot")
        return true
    end

    local _fluid_step_dims = {}

    function B.fluid_gpu_step(opts)
        opts = opts or {}
        local w, h = get_wh(opts)
        local vel_a, vel_b = opts.vel_a or "cache:aul2_fl_va", opts.vel_b or "cache:aul2_fl_vb"
        local dye_a, dye_b = opts.dye_a or "cache:aul2_fl_da", opts.dye_b or "cache:aul2_fl_db"
        local div_c, pr_a, pr_b, obs = opts.div or "cache:aul2_fl_div", opts.pr_a or "cache:aul2_fl_pa", opts.pr_b or "cache:aul2_fl_pb", opts.obs or "cache:aul2_fl_obs"
        local dim_key = vel_a .. ":" .. tostring(w) .. "x" .. tostring(h)
        if opts.reset or _fluid_step_dims[vel_a] ~= dim_key then
            _fluid_step_dims[vel_a] = dim_key
            obj.clearbuffer(vel_a, w, h)
            obj.clearbuffer(vel_b, w, h)
            obj.clearbuffer(dye_a, w, h)
            obj.clearbuffer(dye_b, w, h)
            obj.clearbuffer(div_c, w, h)
            obj.clearbuffer(pr_a, w, h)
            obj.clearbuffer(pr_b, w, h)
        end
        local dt = opts.dt or 1.0
        local use_mc = (opts.maccormack ~= false) and 1.0 or 0.0
        local use_ob = opts.use_obstacle and 1.0 or 0.0
        local sp_act = opts.splat_active and 1.0 or 0.0
        local dR, dG, dB = B.hex_to_rgb(opts.dye_color or 0xff5522)
        local boost = opts.dye_boost or 1.8
        B.render.pixel(obj,"fluid_advect@FluidReaction@Aul2Box_Shader", vel_b, { vel_a, vel_a, obs }, {
            w, h, dt, opts.vel_dissipation or 0.99, use_mc, use_ob,
            opts.splat_u or 0.5, opts.splat_v or 0.5, opts.splat_radius or 0.06,
            opts.splat_fx or 0.0, opts.splat_fy or -40.0, 0.0, 1.0, sp_act, 1.0, 0.0
        }, "copy", "clamp")
        if (opts.vorticity or 12.0) > 0.01 then
            B.render.pixel(obj,"fluid_vorticity@FluidReaction@Aul2Box_Shader", vel_a, vel_b, { w, h, dt, opts.vorticity or 12.0 }, "copy", "clamp")
            vel_a, vel_b = vel_b, vel_a
        end
        B.render.pixel(obj,"fluid_divergence@FluidReaction@Aul2Box_Shader", div_c, { vel_b, obs }, { w, h, use_ob, 0.0 }, "copy", "clamp")
        local iters = clamp(math_floor(opts.pressure_iters or 12), 2, 40)
        local ps, pd = pr_a, pr_b
        for _ = 1, iters do
            B.render.pixel(obj,"fluid_jacobi@FluidReaction@Aul2Box_Shader", pd, { ps, div_c, obs }, { w, h, opts.omega or 1.25, use_ob }, "copy", "clamp")
            ps, pd = pd, ps
        end
        B.render.pixel(obj,"fluid_project@FluidReaction@Aul2Box_Shader", vel_a, { vel_b, ps, obs }, { w, h, use_ob, 0.0 }, "copy", "clamp")
        B.render.pixel(obj,"fluid_advect@FluidReaction@Aul2Box_Shader", dye_b, { vel_a, dye_a, obs }, {
            w, h, dt, opts.dye_dissipation or 0.992, use_mc, use_ob,
            opts.splat_u or 0.5, opts.splat_v or 0.5, opts.splat_radius or 0.06,
            dR * boost, dG * boost, dB * boost, 1.0, sp_act, 0.0, 0.0
        }, "copy", "clamp")
        obj.copybuffer(dye_a, dye_b)
        if opts.target then
            obj.copybuffer(opts.target, dye_a)
        end
        return true
    end

    function B.gray_scott_step(target, state_a, state_b, mask, opts)
        opts = opts or {}
        local w, h = get_wh(opts)
        local steps = clamp(math_floor(opts.steps or 4), 1, 24)
        local c1R, c1G, c1B = B.hex_to_rgb(opts.col1 or 0x0b1528)
        local c2R, c2G, c2B = B.hex_to_rgb(opts.col2 or 0x55f0d8)
        local sa, sb = state_a, state_b
        for i = 1, steps do
            B.render.pixel(obj,"gray_scott@FluidReaction@Aul2Box_Shader", sb, { sa, mask or sa }, {
                w, h, opts.dt or 1.0, opts.feed or 0.0545, opts.kill or 0.062, opts.du or 1.0, opts.dv or 0.5,
                opts.seed_u or 0.5, opts.seed_v or 0.5, opts.seed_r or 0.08,
                (i == 1 and opts.seed_active) and 1.0 or 0.0, mask and 1.0 or 0.0, 0.0,
                c1R, c1G, c1B, c2R, c2G, c2B, 0.0
            }, "copy", "loop")
            sa, sb = sb, sa
        end
        if target then
            B.render.pixel(obj,"gray_scott@FluidReaction@Aul2Box_Shader", target, { sa, mask or sa }, {
                w, h, 1.0, opts.feed or 0.0545, opts.kill or 0.062, 1.0, 0.5,
                0.5, 0.5, 0.08, 0.0, mask and 1.0 or 0.0, 1.0, c1R, c1G, c1B, c2R, c2G, c2B, 0.0
            }, "copy", "loop")
        end
        return sa
    end

    function B.raymarch_3d(target, opts)
        opts = opts or {}; target = target or "object"
        local w, h = get_wh(opts)
        local bR, bG, bB = B.hex_to_rgb(opts.base_color or 0xd8e0ee)
        local aR, aG, aB = B.hex_to_rgb(opts.accent_color or 0x33ccff)
        B.render.pixel(obj,"raymarch_csg@SDF_Raymarch3D@Aul2Box_Shader", target, nil, {
            w, h, opts.time or (raw_type(obj) == "table" and obj.time or 0.0), opts.preset or 0,
            opts.cam_x or 0.0, opts.cam_y or 0.6, opts.cam_z or 4.2,
            opts.tgt_x or 0.0, opts.tgt_y or 0.0, opts.tgt_z or 0.0,
            opts.fov or 45.0, opts.blend_k or 0.45, opts.twist or 0.0, opts.repeat_span or 2.8,
            opts.metallic or 0.85, opts.roughness or 0.18, opts.irid_weight or 0.7, opts.irid_thick_nm or 460.0,
            opts.glass_ior or 1.48, opts.glow or 0.45,
            (opts.light_azim_deg or 40.0) * DEG2RAD, (opts.light_elev_deg or 38.0) * DEG2RAD,
            opts.exposure or 1.15, (opts.use_agx ~= false) and 1.0 or 0.0, opts.transparent_bg and 1.0 or 0.0,
            bR, bG, bB, aR, aG, aB, 0.0
        }, "copy", "clamp")
        return true
    end
end

-- ============================================================================
-- 12. Zero-GC Performance, Profiling & PerfOpt.aux2 Bridge (B.opt)

do
    local opt = {}
    opt._VERSION          = B._VERSION
    opt._NAME             = "aul2box.opt"
    opt._HAS_JIT          = HAS_JIT
    opt._HAS_FFI          = HAS_FFI
    opt._HAS_BIT          = HAS_BIT
    opt._HAS_TABLE_NEW    = B._HAS_TABLE_NEW
    opt._HAS_TABLE_CLEAR  = B._HAS_TABLE_CLEAR
    opt._HAS_STRING_BUFFER= B._HAS_STRING_BUFFER
    opt._HAS_JIT_UTIL     = B._HAS_JIT_UTIL
    opt._HAS_JIT_PROFILE  = B._HAS_JIT_PROFILE

    function opt.native() return B.render.module(obj, "perfopt") end
    function opt.reset_native_probe() B.reset_core_probe() end
    function opt.has_native() return opt.native() ~= nil end

    function opt.is_saving()
        if raw_type(obj) == "table" and raw_type(obj.getinfo) == "function" then
            local ok, v = pcall(obj.getinfo, "saving")
            if ok and v then return true end
        end
        return false
    end

    local function get_rendering_id()
        if raw_type(obj) == "table" and raw_type(obj.getinfo) == "function" then
            local ok, rid = pcall(obj.getinfo, "rendering_id")
            if ok and rid ~= nil then return rid end
        end
        return nil
    end

    local function get_host_cache_gen()
        local nat = opt.native()
        if nat and raw_type(nat.get_metrics) == "function" then
            local ok, m = pcall(nat.get_metrics)
            if ok and raw_type(m) == "table" and m.cache_gen ~= nil then return m.cache_gen end
        end
        return 0
    end
    opt.cache_gen = get_host_cache_gen

    function opt.vram_info()
        local nat = opt.native()
        if nat and raw_type(nat.get_metrics) == "function" then
            local ok, m = pcall(nat.get_metrics)
            if ok and raw_type(m) == "table" then
                local pool_kb = m.pool_kb or 0
                local ram_mb  = m.ram_mb or 0
                return {
                    available = true, vram_used_mb = m.vram_used_mb or 0, vram_budget_mb = m.vram_budget_mb or 0,
                    pool_mb = pool_kb / 1024.0, pool_kb = pool_kb, ram_ws_mb = ram_mb, ram_mb = ram_mb,
                    ram_private_mb = ram_mb, pressure = m.pressure_level or 0, evictions = m.evictions or 0, cache_gen = m.cache_gen or 0,
                }
            end
        end
        return { available = false, vram_used_mb = 0, vram_budget_mb = 0, pool_mb = 0, ram_ws_mb = 0, ram_private_mb = 0, pressure = 0 }
    end

    -- LuaJIT options belong to the VM, including any other scripts using it.
    -- Changing hotloop resets hot counters. Preserve tuning across a module
    -- reload within the same VM, including an explicitly selected profile.
    local _active_jit_profile = "host"
    local registry = raw_type(rawget)=="function" and raw_type(rawset)=="function" and
                     raw_type(package)=="table" and raw_type(package.loaded)=="table" and package.loaded
    local vm_key = "aul2box.runtime.jit.v2"
    local vm = registry and rawget(registry,vm_key)
    if registry and (raw_type(vm)~="table" or vm.engine~=jit or vm.optimizer~=jit_opt) then
        vm={engine=jit,optimizer=jit_opt,profile="host"}
        rawset(registry,vm_key,vm)
    end
    local JIT_PROFILES = {
        -- Machine code pages are allocated on demand. Leave recording and
        -- unrolling thresholds intact for short, host-call-heavy scripts.
        render     = { "maxtrace=8192", "maxrecord=10000", "maxirconst=1024", "maxsnap=1024",
                       "hotloop=16", "hotexit=8", "loopunroll=24", "maxmcode=16384" },
        balanced   = { "maxtrace=4000", "maxrecord=8000",  "hotloop=16", "loopunroll=24", "maxmcode=4096" },
        throughput = { "maxtrace=6000", "maxrecord=12000", "hotloop=12", "loopunroll=32", "maxmcode=8192" },
        loop_heavy = { "maxtrace=4000", "maxrecord=16000", "hotloop=8",  "loopunroll=40", "maxmcode=8192" },
        default    = { "maxtrace=1000", "maxrecord=4000", "maxirconst=500", "maxsnap=500",
                       "hotloop=56", "hotexit=10", "loopunroll=15", "maxmcode=2048" },
    }
    function opt.jit_tune(profile)
        if not HAS_JIT or not jit_opt or raw_type(jit_opt.start) ~= "function" then return false, "jit_opt_unavailable" end
        local flags, pname
        if raw_type(profile) == "table" then flags = profile; pname = "custom"
        else
            pname = profile or "balanced"; flags = JIT_PROFILES[pname]
            if not flags then return false, "unknown_profile:" .. tostring(pname) end
        end
        local ok, err = pcall(jit_opt.start, _unpack(flags))
        if ok then
            _active_jit_profile = pname
            if vm then vm.profile=pname end
            return true,pname
        end
        return false, tostring(err)
    end
    -- Loading a Script2 section must leave the host VM and other scripts alone.
    if vm and vm.profile then _active_jit_profile=vm.profile end

    function opt.info(compact)
        local jit_on, jit_flags_str = false, ""
        if HAS_JIT and raw_type(jit.status) == "function" then
            local st
            if compact then
                jit_on = jit.status() == true
            else
                st = { jit.status() }
                jit_on = st[1] == true
            end
            if st and #st > 1 then
                local parts = {}
                for i = 2, #st do parts[i - 1] = tostring(st[i]) end
                jit_flags_str = tbl_concat(parts, ",")
            end
        end
        local has_obj = (raw_type(obj) == "table")
        return {
            name = opt._NAME, version = opt._VERSION,
            vm = HAS_JIT and (jit.version or "LuaJIT 2.1") or (_VERSION or "Lua 5.1"),
            is_luajit = HAS_JIT, jit_on = jit_on, jit_flags = jit_flags_str,
            jit_profile = vm and vm.profile or _active_jit_profile,
            has_ffi = HAS_FFI, has_bit = HAS_BIT, has_table_new = (tnew ~= nil), has_table_clear = (tclear ~= nil),
            has_string_buffer = (strbuf ~= nil), has_jit_util = (jit_util ~= nil), has_jit_profile = (jit_profile ~= nil),
            has_native = (opt.native() ~= nil), has_core = (B.core() ~= nil),
            has_shader = has_obj and (raw_type(obj.pixelshader) == "function"),
            has_computeshader = has_obj and (raw_type(obj.computeshader) == "function"),
        }
    end

    -- Zero-GC table/buffer helpers + string.buffer factory
    local function table_new(narr, nrec)
        if tnew then return tnew(narr or 0, nrec or 0) end
        return {}
    end
    local function table_clear(t)
        if tclear then tclear(t); return t end
        for k in pairs(t) do t[k] = nil end
        return t
    end
    opt.table_new   = table_new
    opt.table_clear = table_clear
    function opt.strbuf_new(cap)
        if strbuf and raw_type(strbuf.new) == "function" then return strbuf.new(cap or 4096) end
        return nil
    end

    local function alloc_typed(ctype, cap)
        if HAS_FFI and ctype then return ctype(cap) end
        return table_new(cap, 1)
    end
    local function next_pow2(n) local c = 16; while c < n do c = c * 2 end; return c end

    -- math_fast alias table + 1D LUT cache
    local _lut_cache = {}
    local LUT1D_MT = {}
    LUT1D_MT.__index = LUT1D_MT
    function LUT1D_MT:sample(x)
        local t = (x - self.x_min) * self.inv_span
        if not (t >= 0.0) then return self.data[0] end
        local last = self.last
        if t >= last then return self.data[last] end
        local i0 = math_floor(t)
        local d = self.data
        local v0 = d[i0]
        return v0 + (d[i0 + 1] - v0) * (t - i0)
    end

    local _orig_math_min, _orig_math_max, _nan_guard_installed = math.min, math.max, false
    local math_fast = {
        min = min_safe, max = max_safe, min_safe = min_safe, max_safe = max_safe,
        clamp = clamp, clamp_safe = clamp, saturate = saturate, saturate_safe = saturate,
        is_finite = is_finite, safe_num = safe_num, fast_div = fast_div,
        in_bounds = in_bounds, in_bounds1 = in_bounds1, lerp = lerp, smoothstep = smoothstep,
        band = band, bor = bor, bxor = bxor, bnot = bnot, lshift = lshift, rshift = rshift, arshift = arshift, tobit = tobit, shift = shift,
        lut1d = function(name, n, fn, x_min, x_max)
            if name and _lut_cache[name] then return _lut_cache[name] end
            n = max_safe(2, math_floor(n or 256))
            x_min, x_max = x_min or 0.0, x_max or 1.0
            local span = x_max - x_min; if span == 0.0 then span = 1.0 end
            local data = alloc_typed(CT_F32_ARR, n)
            local inv_n = 1.0 / (n - 1)
            for i = 0, n - 1 do data[i] = fn(x_min + span * (i * inv_n)) end
            local lut = setmt({ data = data, n = n, last = n - 1, x_min = x_min, x_max = x_max, inv_span = (n - 1) / span, is_ffi = HAS_FFI }, LUT1D_MT)
            if name then _lut_cache[name] = lut end
            return lut
        end,
        install_nan_safe_math = function()
            if not _nan_guard_installed then
                _orig_math_min, _orig_math_max = math.min, math.max
                math.min, math.max = min_safe, max_safe
                _nan_guard_installed = true
            end
            return true
        end,
        uninstall_nan_safe_math = function()
            if _nan_guard_installed then
                math.min, math.max = _orig_math_min, _orig_math_max
                _nan_guard_installed = false
            end
            return true
        end,
    }
    opt.math_fast = math_fast
    opt.min = min_safe; opt.max = max_safe; opt.clamp = clamp; opt.saturate = saturate; opt.in_bounds = in_bounds
    opt.band = band; opt.bor = bor; opt.bxor = bxor; opt.bnot = bnot
    opt.lshift = lshift; opt.rshift = rshift; opt.arshift = arshift; opt.tobit = tobit; opt.shift = shift
    opt.hex_to_rgb = B.hex_to_rgb

    -- FrameArena
    local FrameArena = {}
    FrameArena.__index = FrameArena
    opt.FrameArena = FrameArena
    function FrameArena.new(opts)
        opts = opts or {}
        local init_t = opts.init_tables or 0
        local t_pool = table_new(max_safe(16, init_t), 0)
        for i = 1, init_t do t_pool[i] = table_new(opts.init_narr or 16, opts.init_nrec or 8) end
        return setmt({
            _t_pool = t_pool, _t_count = init_t, _t_cursor = 0, _t_peak = 0,
            _f32_pool = table_new(8, 0), _f32_caps = table_new(8, 0), _f32_cursor = 0,
            _f64_pool = table_new(8, 0), _f64_caps = table_new(8, 0), _f64_cursor = 0,
            _i32_pool = table_new(8, 0), _i32_caps = table_new(8, 0), _i32_cursor = 0,
            _u32_pool = table_new(8, 0), _u32_caps = table_new(8, 0), _u32_cursor = 0,
            _last_rid = nil, is_ffi = HAS_FFI,
        }, FrameArena)
    end
    function FrameArena:reset()
        self._t_cursor = 0; self._f32_cursor = 0; self._f64_cursor = 0; self._i32_cursor = 0; self._u32_cursor = 0
        return self
    end
    function FrameArena:begin_frame()
        local rid = get_rendering_id()
        if rid == nil or rid ~= self._last_rid then self._last_rid = rid; self:reset() end
        return self
    end
    function FrameArena:table(narr, nrec)
        local idx = self._t_cursor + 1; self._t_cursor = idx
        if idx > self._t_peak then self._t_peak = idx end
        local t = self._t_pool[idx]
        if t ~= nil then table_clear(t); return t end
        t = table_new(narr or 16, nrec or 8); self._t_pool[idx] = t
        if idx > self._t_count then self._t_count = idx end
        return t
    end
    local function acquire_typed_buf(pool, caps, cursor_val, ctype, count)
        count = max_safe(1, math_floor(count or 16))
        local buf, cap = pool[cursor_val], caps[cursor_val] or 0
        if buf == nil or cap < count then
            local new_cap = next_pow2(count)
            buf = alloc_typed(ctype, new_cap); pool[cursor_val] = buf; caps[cursor_val] = new_cap
        end
        return buf
    end
    function FrameArena:f32(count) self._f32_cursor = self._f32_cursor + 1; return acquire_typed_buf(self._f32_pool, self._f32_caps, self._f32_cursor, CT_F32_ARR, count) end
    function FrameArena:f64(count) self._f64_cursor = self._f64_cursor + 1; return acquire_typed_buf(self._f64_pool, self._f64_caps, self._f64_cursor, CT_F64_ARR, count) end
    function FrameArena:i32(count) self._i32_cursor = self._i32_cursor + 1; return acquire_typed_buf(self._i32_pool, self._i32_caps, self._i32_cursor, CT_I32_ARR, count) end
    function FrameArena:u32(count) self._u32_cursor = self._u32_cursor + 1; return acquire_typed_buf(self._u32_pool, self._u32_caps, self._u32_cursor, CT_U32_ARR, count) end
    function FrameArena:stats()
        return { tables_pooled = self._t_count, tables_used = self._t_cursor, tables_peak = self._t_peak,
                 f32_pooled = #self._f32_pool, f64_pooled = #self._f64_pool, i32_pooled = #self._i32_pool, u32_pooled = #self._u32_pool, is_ffi = HAS_FFI }
    end
    opt.arena = { new = FrameArena.new }

    -- Named Pool
    local _nf32, _nf64, _ni32, _nu32, _ntbl = {}, {}, {}, {}, {}
    local function get_named_typed(store, ctype, tag, count)
        count = max_safe(1, math_floor(count or 16))
        local e = store[tag]
        if e and e.cap >= count then return e.buf, e.cap end
        local cap = next_pow2(count); local buf = alloc_typed(ctype, cap)
        store[tag] = { buf = buf, cap = cap }
        return buf, cap
    end
    opt.pool = {
        f32 = function(tag, count) return get_named_typed(_nf32, CT_F32_ARR, tag, count) end,
        f64 = function(tag, count) return get_named_typed(_nf64, CT_F64_ARR, tag, count) end,
        i32 = function(tag, count) return get_named_typed(_ni32, CT_I32_ARR, tag, count) end,
        u32 = function(tag, count) return get_named_typed(_nu32, CT_U32_ARR, tag, count) end,
        table = function(tag, narr, nrec)
            local t = _ntbl[tag]
            if t then table_clear(t); return t end
            t = table_new(narr or 16, nrec or 8); _ntbl[tag] = t; return t
        end,
        clear_all = function() table_clear(_nf32); table_clear(_nf64); table_clear(_ni32); table_clear(_nu32); table_clear(_ntbl) end,
    }
    opt.Pool = opt.pool

    -- SoAVec3
    local SoAVec3 = {}
    SoAVec3.__index = SoAVec3
    function opt.soa_vec3(capacity, dtype)
        local cap = max_safe(16, math_floor(capacity or 256))
        local use_f64 = (dtype == "f64" or dtype == "double")
        local ctype = use_f64 and CT_F64_ARR or CT_F32_ARR
        return setmt({
            x = alloc_typed(ctype, cap), y = alloc_typed(ctype, cap), z = alloc_typed(ctype, cap),
            capacity = cap, count = 0, _ctype = ctype, _elem_sz = use_f64 and 8 or 4, is_ffi = HAS_FFI,
        }, SoAVec3)
    end
    opt.SoAVec3 = { new = opt.soa_vec3 }
    function SoAVec3:reset() self.count = 0; return self end
    function SoAVec3:reserve(new_cap)
        if new_cap <= self.capacity then return self end
        local cap = self.capacity; while cap < new_cap do cap = cap * 2 end
        local nx, ny, nz = alloc_typed(self._ctype, cap), alloc_typed(self._ctype, cap), alloc_typed(self._ctype, cap)
        local n = self.count
        if n > 0 then
            if HAS_FFI then
                local bytes = n * self._elem_sz
                ffi.copy(nx, self.x, bytes); ffi.copy(ny, self.y, bytes); ffi.copy(nz, self.z, bytes)
            else
                local ox, oy, oz = self.x, self.y, self.z
                for i = 0, n - 1 do nx[i] = ox[i]; ny[i] = oy[i]; nz[i] = oz[i] end
            end
        end
        self.x, self.y, self.z, self.capacity = nx, ny, nz, cap
        return self
    end
    function SoAVec3:push(px, py, pz)
        local i = self.count; if i >= self.capacity then self:reserve(i + 1) end
        self.x[i] = px; self.y[i] = py; self.z[i] = pz; self.count = i + 1; return i
    end
    function SoAVec3:get(i) return self.x[i], self.y[i], self.z[i] end
    function SoAVec3:set(i, px, py, pz) self.x[i] = px; self.y[i] = py; self.z[i] = pz end
    function SoAVec3:swap_remove(i)
        local last = self.count - 1
        if not (i >= 0 and i <= last) then return false end
        i = math_floor(i)
        if i ~= last then self.x[i] = self.x[last]; self.y[i] = self.y[last]; self.z[i] = self.z[last] end
        self.count = last; return true
    end
    function SoAVec3:fill(px, py, pz, n)
        n = n or self.capacity; if n > self.capacity then self:reserve(n) end
        local xs, ys, zs = self.x, self.y, self.z
        for i = 0, n - 1 do xs[i] = px; ys[i] = py; zs[i] = pz end
        self.count = n; return self
    end

    -- Zero-GC PolyBatch (batched obj.drawpoly)
    local PolyBatch = {}
    PolyBatch.__index = PolyBatch
    local function alloc_poly_soa(cap)
        return {
            x0=alloc_typed(CT_F64_ARR,cap), y0=alloc_typed(CT_F64_ARR,cap), z0=alloc_typed(CT_F64_ARR,cap),
            x1=alloc_typed(CT_F64_ARR,cap), y1=alloc_typed(CT_F64_ARR,cap), z1=alloc_typed(CT_F64_ARR,cap),
            x2=alloc_typed(CT_F64_ARR,cap), y2=alloc_typed(CT_F64_ARR,cap), z2=alloc_typed(CT_F64_ARR,cap),
            x3=alloc_typed(CT_F64_ARR,cap), y3=alloc_typed(CT_F64_ARR,cap), z3=alloc_typed(CT_F64_ARR,cap),
            u0=alloc_typed(CT_F32_ARR,cap), v0=alloc_typed(CT_F32_ARR,cap),
            u1=alloc_typed(CT_F32_ARR,cap), v1=alloc_typed(CT_F32_ARR,cap),
            u2=alloc_typed(CT_F32_ARR,cap), v2=alloc_typed(CT_F32_ARR,cap),
            u3=alloc_typed(CT_F32_ARR,cap), v3=alloc_typed(CT_F32_ARR,cap),
            order=alloc_typed(CT_I32_ARR,cap), depth=alloc_typed(CT_F64_ARR,cap),
        }
    end
    function opt.poly_batch(max_quads, opts)
        opts = opts or {}
        local cap = max_safe(16, math_floor(max_quads or 1024))
        local chunk_q = min_safe(cap, max_safe(16, math_floor(opts.chunk_quads or 2048)))
        local pv_n = chunk_q * 6
        local pool_verts = table_new(pv_n, 0)
        for k = 1, pv_n do local vt = table_new(5, 0); vt[1]=0; vt[2]=0; vt[3]=0; vt[4]=0; vt[5]=0; pool_verts[k] = vt end
        return setmt({
            _cap = cap, _chunk_quads = chunk_q, _soa = alloc_poly_soa(cap),
            _pool_verts = pool_verts, _submit_verts = table_new(pv_n, 0), _prev_submitted = 0,
            _sort_stack_lo = alloc_typed(CT_I32_ARR, 64), _sort_stack_hi = alloc_typed(CT_I32_ARR, 64),
            count = 0, culled = 0, draw_calls = 0, _sorted = false,
            _tex_w = 1.0, _tex_h = 1.0, _inv_w = 1.0, _inv_h = 1.0,
            _uv_mode = opts.uv_mode or "auto", _backface_cull = (opts.backface_cull == true),
            _frustum_hw = opts.frustum_hw or 0.0, _frustum_hh = opts.frustum_hh or 0.0,
        }, PolyBatch)
    end
    function PolyBatch:_grow(min_cap)
        local new_cap = self._cap; while new_cap < min_cap do new_cap = new_cap * 2 end
        local old, ns, n = self._soa, alloc_poly_soa(new_cap), self.count
        if n > 0 then
            if HAS_FFI then
                local b64, b32 = n * 8, n * 4
                ffi.copy(ns.x0,old.x0,b64); ffi.copy(ns.y0,old.y0,b64); ffi.copy(ns.z0,old.z0,b64)
                ffi.copy(ns.x1,old.x1,b64); ffi.copy(ns.y1,old.y1,b64); ffi.copy(ns.z1,old.z1,b64)
                ffi.copy(ns.x2,old.x2,b64); ffi.copy(ns.y2,old.y2,b64); ffi.copy(ns.z2,old.z2,b64)
                ffi.copy(ns.x3,old.x3,b64); ffi.copy(ns.y3,old.y3,b64); ffi.copy(ns.z3,old.z3,b64)
                ffi.copy(ns.u0,old.u0,b32); ffi.copy(ns.v0,old.v0,b32); ffi.copy(ns.u1,old.u1,b32); ffi.copy(ns.v1,old.v1,b32)
                ffi.copy(ns.u2,old.u2,b32); ffi.copy(ns.v2,old.v2,b32); ffi.copy(ns.u3,old.u3,b32); ffi.copy(ns.v3,old.v3,b32)
            else
                for i = 0, n - 1 do
                    ns.x0[i]=old.x0[i]; ns.y0[i]=old.y0[i]; ns.z0[i]=old.z0[i]
                    ns.x1[i]=old.x1[i]; ns.y1[i]=old.y1[i]; ns.z1[i]=old.z1[i]
                    ns.x2[i]=old.x2[i]; ns.y2[i]=old.y2[i]; ns.z2[i]=old.z2[i]
                    ns.x3[i]=old.x3[i]; ns.y3[i]=old.y3[i]; ns.z3[i]=old.z3[i]
                    ns.u0[i]=old.u0[i]; ns.v0[i]=old.v0[i]; ns.u1[i]=old.u1[i]; ns.v1[i]=old.v1[i]
                    ns.u2[i]=old.u2[i]; ns.v2[i]=old.v2[i]; ns.u3[i]=old.u3[i]; ns.v3[i]=old.v3[i]
                end
            end
        end
        self._soa, self._cap = ns, new_cap
    end
    function PolyBatch:begin(w, h, opts)
        local tw = w or (raw_type(obj) == "table" and obj.w) or 1.0
        local th = h or (raw_type(obj) == "table" and obj.h) or 1.0
        if not (tw > 0.0) then tw = 1.0 end; if not (th > 0.0) then th = 1.0 end
        self._tex_w, self._tex_h, self._inv_w, self._inv_h = tw, th, 1.0 / tw, 1.0 / th
        self.count, self.culled, self._sorted = 0, 0, false
        if opts then
            if opts.uv_mode ~= nil then self._uv_mode = opts.uv_mode end
            if opts.backface_cull ~= nil then self._backface_cull = (opts.backface_cull == true) end
            if opts.frustum_w ~= nil then self._frustum_hw = (opts.frustum_w > 0) and (opts.frustum_w * 0.5) or 0.0 end
            if opts.frustum_h ~= nil then self._frustum_hh = (opts.frustum_h > 0) and (opts.frustum_h * 0.5) or 0.0 end
        end
        return self
    end
    function PolyBatch:quad(x0,y0,z0, x1,y1,z1, x2,y2,z2, x3,y3,z3, u0,v0, u1,v1, u2,v2, u3,v3)
        if self._backface_cull then
            if not (((x1-x0)*(y2-y0) - (y1-y0)*(x2-x0)) > 0.0) then self.culled = self.culled + 1; return false end
        end
        local fhw, fhh = self._frustum_hw, self._frustum_hh
        if fhw > 0.0 and fhh > 0.0 then
            local minx = min_safe(x0,x1,x2,x3); local maxx = max_safe(x0,x1,x2,x3)
            local miny = min_safe(y0,y1,y2,y3); local maxy = max_safe(y0,y1,y2,y3)
            if not (maxx >= -fhw and minx <= fhw and maxy >= -fhh and miny <= fhh) then self.culled = self.culled + 1; return false end
        end
        if u0 == nil then
            u0,v0,u1,v1,u2,v2,u3,v3 = 0.0,0.0, 1.0,0.0, 1.0,1.0, 0.0,1.0
        else
            local mode = self._uv_mode
            if mode == "pixel" or (mode == "auto" and (self._tex_w > 1.0 or self._tex_h > 1.0)
               and (math_abs(u0)>1.0001 or math_abs(u1)>1.0001 or math_abs(u2)>1.0001 or math_abs(u3)>1.0001
                    or math_abs(v0)>1.0001 or math_abs(v1)>1.0001 or math_abs(v2)>1.0001 or math_abs(v3)>1.0001)) then
                local iw, ih = self._inv_w, self._inv_h
                u0,v0,u1,v1,u2,v2,u3,v3 = u0*iw,v0*ih, u1*iw,v1*ih, u2*iw,v2*ih, u3*iw,v3*ih
            end
        end
        local idx = self.count; if idx >= self._cap then self:_grow(idx + 1) end
        local s = self._soa
        s.x0[idx]=x0; s.y0[idx]=y0; s.z0[idx]=z0; s.x1[idx]=x1; s.y1[idx]=y1; s.z1[idx]=z1
        s.x2[idx]=x2; s.y2[idx]=y2; s.z2[idx]=z2; s.x3[idx]=x3; s.y3[idx]=y3; s.z3[idx]=z3
        s.u0[idx]=u0; s.v0[idx]=v0; s.u1[idx]=u1; s.v1[idx]=v1; s.u2[idx]=u2; s.v2[idx]=v2; s.u3[idx]=u3; s.v3[idx]=v3
        self.count = idx + 1; self._sorted = false
        return true
    end
    function PolyBatch:sprite(cx, cy, cz, hw, hh, rot_rad, u0, v0, u1, v1)
        local x0,y0,x1,y1,x2,y2,x3,y3
        if not rot_rad or rot_rad == 0.0 then
            x0,y0,x1,y1,x2,y2,x3,y3 = cx-hw,cy-hh, cx+hw,cy-hh, cx+hw,cy+hh, cx-hw,cy+hh
        else
            local c, s = math_cos(rot_rad), math_sin(rot_rad)
            local hwc, hws, hhc, hhs = hw*c, hw*s, hh*c, hh*s
            x0,y0 = cx-hwc+hhs, cy-hws-hhc; x1,y1 = cx+hwc+hhs, cy+hws-hhc
            x2,y2 = cx+hwc-hhs, cy+hws+hhc; x3,y3 = cx-hwc-hhs, cy-hws+hhc
        end
        local z = cz or 0.0
        if u0 == nil then return self:quad(x0,y0,z, x1,y1,z, x2,y2,z, x3,y3,z) end
        local uu1, vv1 = u1 or 1.0, v1 or 1.0
        return self:quad(x0,y0,z, x1,y1,z, x2,y2,z, x3,y3,z, u0,v0, uu1,v0, uu1,vv1, u0,vv1)
    end
    function PolyBatch:sort_back_to_front(cam_x, cam_y, cam_z)
        local n, s = self.count, self._soa
        local order, depth = s.order, s.depth
        if n <= 1 then if n == 1 then order[0] = 0 end; self._sorted = true; return self end
        local x0,y0,z0, x2,y2,z2 = s.x0,s.y0,s.z0, s.x2,s.y2,s.z2
        if cam_x ~= nil then
            local cy, cz = cam_y or 0.0, cam_z or 0.0
            for i = 0, n - 1 do
                order[i] = i
                local dx, dy, dz = 0.5*(x0[i]+x2[i])-cam_x, 0.5*(y0[i]+y2[i])-cy, 0.5*(z0[i]+z2[i])-cz
                depth[i] = dx*dx + dy*dy + dz*dz
            end
        else
            for i = 0, n - 1 do order[i] = i; depth[i] = 0.5*(z0[i]+z2[i]) end
        end
        local slo, shi, top = self._sort_stack_lo, self._sort_stack_hi, 0
        slo[0], shi[0] = 0, n - 1
        while top >= 0 do
            local lo, hi = slo[top], shi[top]; top = top - 1
            while hi - lo > 16 do
                local mid = math_floor((lo + hi) * 0.5)
                local a, b, c = depth[order[lo]], depth[order[mid]], depth[order[hi]]
                local pivot = (a >= b) and ((b >= c) and b or ((a >= c) and c or a)) or ((a >= c) and a or ((b >= c) and c or b))
                local i, j = lo - 1, hi + 1
                while true do
                    repeat i = i + 1 until depth[order[i]] <= pivot
                    repeat j = j - 1 until depth[order[j]] >= pivot
                    if i >= j then break end
                    order[i], order[j] = order[j], order[i]
                end
                if (j - lo) > (hi - (j + 1)) then top = top + 1; slo[top] = lo; shi[top] = j; lo = j + 1
                else top = top + 1; slo[top] = j + 1; shi[top] = hi; hi = j end
            end
            for i = lo + 1, hi do
                local idx = order[i]; local key = depth[idx]; local j = i - 1
                while j >= lo and depth[order[j]] < key do order[j + 1] = order[j]; j = j - 1 end
                order[j + 1] = idx
            end
        end
        self._sorted = true; return self
    end
    function PolyBatch:flush(alpha)
        local n = self.count
        if n <= 0 then return 0 end
        if (raw_type(obj) ~= "table" and raw_type(obj) ~= "userdata") or raw_type(obj.drawpoly) ~= "function" then
            self.count = 0; return 0
        end
        local s = self._soa
        local x0,y0,z0,x1,y1,z1,x2,y2,z2,x3,y3,z3 = s.x0,s.y0,s.z0,s.x1,s.y1,s.z1,s.x2,s.y2,s.z2,s.x3,s.y3,s.z3
        local u0,v0,u1,v1,u2,v2,u3,v3 = s.u0,s.v0,s.u1,s.v1,s.u2,s.v2,s.u3,s.v3
        local order, sorted = s.order, self._sorted
        local pool, submit, chunk_q, prev_sub = self._pool_verts, self._submit_verts, self._chunk_quads, self._prev_submitted
        local submitted_q, calls, start_q = 0, 0, 0
        while start_q < n do
            local end_q = min_safe(start_q + chunk_q, n)
            local k = 0
            for qi = start_q, end_q - 1 do
                local idx = sorted and order[qi] or qi
                local px0,py0,pz0,pu0,pv0 = x0[idx],y0[idx],z0[idx],u0[idx],v0[idx]
                local px1,py1,pz1,pu1,pv1 = x1[idx],y1[idx],z1[idx],u1[idx],v1[idx]
                local px2,py2,pz2,pu2,pv2 = x2[idx],y2[idx],z2[idx],u2[idx],v2[idx]
                local px3,py3,pz3,pu3,pv3 = x3[idx],y3[idx],z3[idx],u3[idx],v3[idx]
                k=k+1; local vt=pool[k]; vt[1]=px0;vt[2]=py0;vt[3]=pz0;vt[4]=pu0;vt[5]=pv0; submit[k]=vt
                k=k+1; vt=pool[k];       vt[1]=px1;vt[2]=py1;vt[3]=pz1;vt[4]=pu1;vt[5]=pv1; submit[k]=vt
                k=k+1; vt=pool[k];       vt[1]=px2;vt[2]=py2;vt[3]=pz2;vt[4]=pu2;vt[5]=pv2; submit[k]=vt
                k=k+1; vt=pool[k];       vt[1]=px0;vt[2]=py0;vt[3]=pz0;vt[4]=pu0;vt[5]=pv0; submit[k]=vt
                k=k+1; vt=pool[k];       vt[1]=px2;vt[2]=py2;vt[3]=pz2;vt[4]=pu2;vt[5]=pv2; submit[k]=vt
                k=k+1; vt=pool[k];       vt[1]=px3;vt[2]=py3;vt[3]=pz3;vt[4]=pu3;vt[5]=pv3; submit[k]=vt
            end
            for j = k + 1, prev_sub do submit[j] = nil end
            prev_sub = k
            if end_q-start_q==1 then B.unbind(obj).drawpoly(submit,3,alpha or 1)
            else B.render.drawpoly(obj,submit,3,alpha or 1) end
            submitted_q = submitted_q + (end_q - start_q); calls = calls + 1; start_q = end_q
        end
        self._prev_submitted = prev_sub; self.draw_calls = self.draw_calls + calls; self.count = 0; self._sorted = false
        return submitted_q, calls
    end

    -- LRU Memoization & Frame Cache
    local _memo_ns, _memo_gen = {}, 0
    local function mul32_fnv(h)
        local lo, hi = band(h, 0xffff), band(rshift(h, 16), 0xffff)
        return tobit(lo * 16777619 + lshift(tobit(hi * 16777619), 16))
    end
    local function hash_step(h, x)
        local t = raw_type(x)
        if t == "number" then
            local v = tobit(math_floor(safe_num(x, 0) * 1024.0 + 0.5))
            h = mul32_fnv(bxor(h, band(v, 0xff)))
            h = mul32_fnv(bxor(h, band(rshift(v, 8), 0xff)))
            h = mul32_fnv(bxor(h, band(rshift(v, 16), 0xff)))
            h = mul32_fnv(bxor(h, band(rshift(v, 24), 0xff)))
        elseif t == "string" then
            for i = 1, #x do h = mul32_fnv(bxor(h, str_byte(x, i))) end
        elseif t == "boolean" then
            h = mul32_fnv(bxor(h, x and 1 or 0))
        else
            h = mul32_fnv(bxor(h, 0x5a))
        end
        return h
    end
    function opt.memo_hash(...)
        local h = tobit(2166136261)
        for i = 1, select("#", ...) do h = hash_step(h, select(i, ...)) end
        return h
    end
    local function lru_detach(ns, node)
        local prev, nxt = node.prev, node.nxt
        if prev then prev.nxt = nxt else ns.head = nxt end
        if nxt then nxt.prev = prev else ns.tail = prev end
        node.prev, node.nxt = nil, nil
    end
    local function lru_push_front(ns, node)
        node.prev, node.nxt = nil, ns.head
        if ns.head then ns.head.prev = node else ns.tail = node end
        ns.head = node
    end
    function opt.memo(key, sig, compute_fn, max_entries)
        local gen = get_host_cache_gen()
        if gen ~= _memo_gen then _memo_gen = gen; table_clear(_memo_ns) end
        local ns = _memo_ns[key]
        local cap = max_safe(1, math_floor(max_entries or 64))
        if not ns then
            ns = { map = table_new(0, cap), head = nil, tail = nil, count = 0, max_cap = cap, hits = 0, misses = 0, evictions = 0 }
            _memo_ns[key] = ns
        else ns.max_cap = cap end
        local node = ns.map[sig]
        if node ~= nil then
            ns.hits = ns.hits + 1
            if ns.head ~= node then lru_detach(ns, node); lru_push_front(ns, node) end
            return node.val, true
        end
        ns.misses = ns.misses + 1
        local val = compute_fn()
        local reuse = nil
        while ns.count >= ns.max_cap and ns.tail ~= nil do
            local old = ns.tail; lru_detach(ns, old); ns.map[old.sig] = nil
            ns.count = ns.count - 1; ns.evictions = ns.evictions + 1; reuse = old
        end
        if reuse then reuse.sig, reuse.val = sig, val; node = reuse
        else node = { sig = sig, val = val, prev = nil, nxt = nil } end
        ns.map[sig] = node; lru_push_front(ns, node); ns.count = ns.count + 1
        return val, false
    end
    opt.lru = opt.memo
    function opt.memo_stats(key)
        if key ~= nil then
            local ns = _memo_ns[key]
            if not ns then return { count = 0, hits = 0, misses = 0, evictions = 0 } end
            return { count = ns.count, max_cap = ns.max_cap, hits = ns.hits, misses = ns.misses, evictions = ns.evictions }
        end
        local out = {}
        for k, ns in pairs(_memo_ns) do
            out[k] = { count = ns.count, max_cap = ns.max_cap, hits = ns.hits, misses = ns.misses, evictions = ns.evictions }
        end
        return out
    end
    function opt.memo_invalidate(key)
        if key == nil then table_clear(_memo_ns) else _memo_ns[key] = nil end
    end

    local _fc_rid, _fc_store, _fc_sigs = nil, table_new(0, 32), table_new(0, 32)
    local function fc_sync()
        local rid = get_rendering_id()
        if rid ~= nil and rid ~= _fc_rid then _fc_rid = rid; table_clear(_fc_store); table_clear(_fc_sigs) end
    end
    opt.frame_cache = {
        get = function(key, sig) fc_sync(); if sig == nil or _fc_sigs[key] == sig then return _fc_store[key] end; return nil end,
        set = function(key, sig, value) fc_sync(); _fc_sigs[key] = sig; _fc_store[key] = value; return value end,
        get_or_compute = function(key, sig, fn)
            fc_sync()
            if _fc_sigs[key] == sig and _fc_store[key] ~= nil then return _fc_store[key], true end
            local v = fn(); _fc_sigs[key] = sig; _fc_store[key] = v; return v, false
        end,
        clear = function() table_clear(_fc_store); table_clear(_fc_sigs) end,
    }

    -- Shader Pack, PingPong & PerfOpt.aux2 GPU Fast Bridge
    local shader_pack, _cb_pool = {}, {}
    local function get_cb(n)
        n = max_safe(1, math_floor(n or 4))
        local t = _cb_pool[n]
        if not t then t = table_new(n, 0); for i = 1, n do t[i] = 0.0 end; _cb_pool[n] = t end
        return t
    end
    shader_pack.cb = get_cb; opt.cb = get_cb
    function shader_pack.pack4(a,b,c,d) local t=get_cb(4); t[1]=a or 0;t[2]=b or 0;t[3]=c or 0;t[4]=d or 0; return t end
    function shader_pack.pack8(a,b,c,d,e,f,g,h) local t=get_cb(8); t[1]=a or 0;t[2]=b or 0;t[3]=c or 0;t[4]=d or 0; t[5]=e or 0;t[6]=f or 0;t[7]=g or 0;t[8]=h or 0; return t end
    function shader_pack.pack12(a1,a2,a3,a4,a5,a6,a7,a8,a9,a10,a11,a12)
        local t=get_cb(12); t[1]=a1 or 0;t[2]=a2 or 0;t[3]=a3 or 0;t[4]=a4 or 0;t[5]=a5 or 0;t[6]=a6 or 0
        t[7]=a7 or 0;t[8]=a8 or 0;t[9]=a9 or 0;t[10]=a10 or 0;t[11]=a11 or 0;t[12]=a12 or 0; return t
    end
    function shader_pack.pack16(a1,a2,a3,a4,a5,a6,a7,a8,a9,a10,a11,a12,a13,a14,a15,a16)
        local t=get_cb(16); t[1]=a1 or 0;t[2]=a2 or 0;t[3]=a3 or 0;t[4]=a4 or 0;t[5]=a5 or 0;t[6]=a6 or 0;t[7]=a7 or 0;t[8]=a8 or 0
        t[9]=a9 or 0;t[10]=a10 or 0;t[11]=a11 or 0;t[12]=a12 or 0;t[13]=a13 or 0;t[14]=a14 or 0;t[15]=a15 or 0;t[16]=a16 or 0; return t
    end

    local PingPong = {}
    PingPong.__index = PingPong
    function shader_pack.pingpong(buf_a, buf_b)
        return setmt({ buf_a = buf_a or "cache:aul2_pp0", buf_b = buf_b or "cache:aul2_pp1", current = "object",
            _init_a = false, _init_b = false, _src_template = "object", _res_pair = table_new(4, 0), passes = 0, copies = 0 }, PingPong)
    end
    function PingPong:begin(src_buf)
        local src = src_buf or "object"
        self.current, self._src_template = src, src
        self._init_a, self._init_b = (src == self.buf_a), (src == self.buf_b)
        self.passes, self.copies = 0, 0
        return self
    end
    function PingPong:next_dst() return (self.current ~= self.buf_a) and self.buf_a or self.buf_b end
    function PingPong:_ensure_sized(dst)
        if dst == self.buf_a and not self._init_a then obj.copybuffer(dst, self._src_template); self._init_a = true; self.copies = self.copies + 1
        elseif dst == self.buf_b and not self._init_b then obj.copybuffer(dst, self._src_template); self._init_b = true; self.copies = self.copies + 1 end
    end
    function PingPong:_build_resources(extra)
        if extra == nil then return self.current end
        local r = self._res_pair; r[1] = self.current
        if raw_type(extra) == "string" then r[2] = extra; r[3] = nil; r[4] = nil
        else local n = #extra; for i = 1, n do r[i + 1] = extra[i] end; for j = n + 2, 4 do r[j] = nil end end
        return r
    end
    function PingPong:pixelshader(shader_name, constants, blend, sampler, extra)
        local dst = self:next_dst(); self:_ensure_sized(dst)
        B.render.pixel(obj,shader_name, dst, self:_build_resources(extra), constants, blend or "copy", sampler or "clamp")
        self.current = dst; self.passes = self.passes + 1; return dst
    end
    function PingPong:finish_into(shader_name, final_target, constants, blend, sampler, extra)
        local target = final_target or "object"
        B.render.pixel(obj,shader_name, target, self:_build_resources(extra), constants, blend or "copy", sampler or "clamp")
        self.current = target; self.passes = self.passes + 1; return target
    end
    function PingPong:finish(final_target)
        local target = final_target or "object"
        if self.current ~= target then obj.copybuffer(target, self.current); self.current = target; self.copies = self.copies + 1 end
        return target
    end
    opt.shader_pack = shader_pack
    opt.PingPong = shader_pack.pingpong

    local noise_provider, fractal_supported
    function opt.gpu_fast(op, params)
        params = params or {}
        local nat = opt.native()
        local has_effect = (raw_type(obj) == "table" and raw_type(obj.effect) == "function")
        if nat and has_effect then
            local tok = nil
            if (op == "blur" or op == "fast_blur") then
                local fn = nat.prepare_fast_blur
                if raw_type(fn) == "function" then
                    local rx = max_safe(safe_num(params.radius_x or params.radius, 8.0), 0.0)
                    local ry = max_safe(safe_num(params.radius_y, rx), 0.0)
                    local radius = (rx >= ry) and rx or ry
                    local aspect = (params.aspect ~= nil) and clamp(params.aspect, -1.0, 1.0)
                                   or ((radius > 1e-6) and ((rx >= ry) and (1.0 - ry / radius) or (rx / radius - 1.0)) or 0.0)
                    local quality = clamp(math_floor(safe_num(params.quality or params.mode, 0)), 0, 2)
                    local keep_alpha = (params.keep_alpha == nil) and true or (params.keep_alpha ~= false and params.keep_alpha ~= 0)
                    tok = fn(radius, aspect, quality, keep_alpha, params.legacy_radius == true or params.legacy_radius == 1)
                end
            elseif (op == "glow" or op == "fast_glow") then
                local fn = nat.prepare_fast_glow
                if raw_type(fn) == "function" then
                    local r, g, b = B.hex_to_rgb(params.color or params.tint or 0xffffff)
                    tok = fn(safe_num(params.threshold, 0.75), safe_num(params.soft_knee, 0.5),
                        safe_num(params.intensity, 1.0), safe_num(params.radius, 16.0),
                        clamp(math_floor(safe_num(params.blend_mode or params.mode, 0)), 0, 2),
                        r, g, b, clamp(safe_num(params.anamorphic, 0.0), -1.0, 1.0),
                        params.legacy_radius == true or params.legacy_radius == 1)
                end
            elseif (op == "outline" or op == "fast_outline" or op == "shadow") then
                local fn = nat.prepare_fast_outline
                if raw_type(fn) == "function" then
                    local is_sh = (op == "shadow" or params.mode == 1)
                    local ol_r, ol_g, ol_b = B.hex_to_rgb(params.color or 0xffffff)
                    local sh_r, sh_g, sh_b = B.hex_to_rgb(params.shadow_color or (is_sh and params.color or 0x000000))
                    tok = fn(is_sh and 0.0 or safe_num(params.width or params.radius, 4.0), ol_r, ol_g, ol_b,
                        is_sh and 0.0 or saturate(safe_num(params.alpha or params.intensity, 1.0)),
                        safe_num(params.shadow_off_x or params.offset_x, is_sh and 6.0 or 0.0),
                        safe_num(params.shadow_off_y or params.offset_y, is_sh and 6.0 or 0.0),
                        safe_num(params.shadow_blur or (is_sh and (params.blur or params.softness) or 0.0), 0.0),
                        sh_r, sh_g, sh_b, saturate(safe_num(params.shadow_alpha, is_sh and safe_num(params.alpha or params.intensity, 0.75) or 0.0)),
                        clamp(safe_num(params.alpha_thresh, 0.5), 0.005, 0.995))
                end
            elseif op == "cas" and raw_type(nat.prepare_cas) == "function" then
                tok = nat.prepare_cas(saturate(safe_num(params.sharpness, .85)),
                    params.hdr_mode ~= false and params.hdr_mode ~= 0,
                    clamp(safe_num(params.scale, 1), .1, 4))
            elseif (op == "resize" or op == "upscale" or op == "anime4k") then
                local fn = nat.prepare_anime4k
                if raw_type(fn) == "function" then
                    tok = fn(clamp(safe_num(params.scale, 1.0), 0.1, 4.0),
                        clamp(math_floor(safe_num(params.filter_mode or params.filter, 0)), 0, 2),
                        clamp(safe_num(params.a4k_strength or params.sharpen, 0.0), 0.0, 2.0),
                        clamp(safe_num(params.line_thin, 0.0), 0.0, 1.0),
                        clamp(safe_num(params.anti_ring, 0.5), 0.0, 1.0))
                end
            elseif (op == "chromakey" or op == "fast_chromakey" or op == "oklab_key") then
                local fn = nat.prepare_oklab_key
                if raw_type(fn) == "function" then
                    local r, g, b = B.hex_to_rgb(params.key_color or 0x00ff00)
                    tok = fn(r, g, b, clamp(safe_num(params.tolerance or params.threshold, 0.18), 0.005, 1.0),
                        clamp(safe_num(params.softness, 0.12), 0.001, 0.5), saturate(safe_num(params.despill, 0.75)),
                        clamp(safe_num(params.feather, 0.0), 0.0, 8.0), clamp(safe_num(params.choke, 0.0), -4.0, 4.0),
                        (params.view_matte == true or params.view_matte == 1))
                end
            elseif (op == "noise" or op == "grain" or op == "noise_grain") then
                local fn = nat.prepare_noise_grain
                if raw_type(fn) == "function" then
                    local mode = clamp(math_floor(safe_num(params.mode, 0)), 0, 4)
                    local scale = clamp(safe_num(params.scale, 32.0), 1.0, 512.0)
                    local seed = math_floor(safe_num(params.seed, 0))
                    if mode == 4 then
                        -- Older binaries clamp the mode to Worley. Let the caller
                        -- choose a fallback instead of silently returning that image.
                        if noise_provider ~= nat then
                            local ok, caps = pcall(nat.get_capabilities)
                            if not ok or raw_type(caps) ~= "table" then return false, "native_unavailable" end
                            noise_provider, fractal_supported = nat, caps.has_fractal_noise == 1
                        end
                        if not fractal_supported then return false, "native_unavailable" end
                        tok = fn(mode, saturate(safe_num(params.strength, 1)), scale,
                            math_floor(safe_num(params.octaves, 4)), safe_num(params.speed, 1), 0, seed,
                            math_floor(safe_num(params.kind, 0)), math_floor(safe_num(params.output, 0)),
                            safe_num(params.roughness, 0.5), safe_num(params.evolution, 0),
                            math_floor(safe_num(params.loop_frames, 0)), safe_num(params.stretch, 1),
                            safe_num(params.offset_x, 0), safe_num(params.offset_y, 0),
                            safe_num(params.contrast, 1), safe_num(params.threshold, 0.5),
                            safe_num(params.softness, 0), params.invert == true or params.invert == 1)
                    else
                        tok = fn(mode, clamp(safe_num(params.strength, 0.15), 0.0, 4.0), scale,
                            clamp(math_floor(safe_num(params.octaves, 3)), 1, 6), clamp(safe_num(params.speed, 0.0), 0.0, 20.0),
                            saturate(safe_num(params.chroma, 0.0)), seed)
                    end
                end
            elseif (op == "stats" or op == "luma_stats" or op == "histogram" or op == "bbox") then
                local fn = nat.prepare_stats
                if raw_type(fn) == "function" then tok = fn(saturate(safe_num(params.alpha_threshold or params.threshold, 0.01))) end
            end
            if tok and tok > 0 then
                if B.render.submit(obj, "perfopt", nat, tok) then
                    if (op == "stats" or op == "luma_stats" or op == "histogram" or op == "bbox") and raw_type(nat.get_last_stats) == "function" then
                        local ok_s, res = pcall(nat.get_last_stats)
                        if ok_s then return true, "perfopt_native", res end
                    end
                    return true, "perfopt_native"
                end
            end
        end
        return false, "native_unavailable"
    end
    shader_pack.gpu_fast = opt.gpu_fast

    -- Profiler, Trace-Abort X-Ray & Readback Audit
    local _custom_clock_us = nil
    function opt.set_clock(fn_us) _custom_clock_us = fn_us end
    local function now_us()
        if _custom_clock_us then return _custom_clock_us() end
        local nat = opt.native()
        if nat and raw_type(nat.qpc_us) == "function" then
            local ok, us = pcall(nat.qpc_us); if ok and raw_type(us) == "number" then return us end
        end
        if raw_type(obj) == "table" and raw_type(obj.getinfo) == "function" then
            local ok, sec = pcall(obj.getinfo, "clock"); if ok and raw_type(sec) == "number" then return sec * 1e6 end
            local ok2, ms = pcall(obj.getinfo, "script_time"); if ok2 and raw_type(ms) == "number" then return ms * 1e3 end
        end
        return 0.0
    end
    opt.now_us = now_us

    local PROF_WINDOW, PROF_ALPHA = 60, 2.0 / 61.0
    local _prof_records, _prof_scratch = {}, table_new(PROF_WINDOW, 0)
    local function get_prof_rec(tag)
        local rec = _prof_records[tag]
        if not rec then
            rec = { tag = tag, active = false, start_us = 0.0, start_gc_kb = 0.0, calls = 0, last_us = 0.0, ema_us = 0.0,
                    min_us = math_huge, max_us = 0.0, p95_us = 0.0, last_gc_kb = 0.0, ema_gc_kb = 0.0, max_gc_kb = 0.0,
                    ring = table_new(PROF_WINDOW, 0), ring_pos = 0, ring_count = 0 }
            _prof_records[tag] = rec
        end
        return rec
    end
    local function compute_p95(ring, count)
        if count <= 0 then return 0.0 end
        for i = 1, count do _prof_scratch[i] = ring[i] end
        for i = 2, count do
            local v, j = _prof_scratch[i], i - 1
            while j >= 1 and _prof_scratch[j] > v do _prof_scratch[j + 1] = _prof_scratch[j]; j = j - 1 end
            _prof_scratch[j + 1] = v
        end
        return _prof_scratch[clamp(math_floor(count * 0.95 + 0.5), 1, count)]
    end
    function opt.profile_begin(tag)
        local rec = get_prof_rec(tag or "default")
        rec.start_gc_kb = collectgarbage("count"); rec.start_us = now_us(); rec.active = true
        return rec.start_us
    end
    function opt.profile_end(tag)
        local rec = _prof_records[tag or "default"]
        if not rec or not rec.active then return 0.0, 0.0 end
        local dt_us = now_us() - rec.start_us; if not (dt_us >= 0.0) then dt_us = 0.0 end
        local gc_delta = collectgarbage("count") - rec.start_gc_kb
        rec.active = false; rec.calls = rec.calls + 1; rec.last_us = dt_us; rec.last_gc_kb = gc_delta
        if rec.calls == 1 then
            rec.ema_us, rec.min_us, rec.max_us, rec.ema_gc_kb, rec.max_gc_kb = dt_us, dt_us, dt_us, gc_delta, gc_delta
        else
            rec.ema_us = rec.ema_us + PROF_ALPHA * (dt_us - rec.ema_us)
            if dt_us < rec.min_us then rec.min_us = dt_us end
            if dt_us > rec.max_us then rec.max_us = dt_us end
            rec.ema_gc_kb = rec.ema_gc_kb + PROF_ALPHA * (gc_delta - rec.ema_gc_kb)
            if gc_delta > rec.max_gc_kb then rec.max_gc_kb = gc_delta end
        end
        local pos = (rec.ring_pos % PROF_WINDOW) + 1
        rec.ring_pos = pos; rec.ring[pos] = dt_us
        if rec.ring_count < PROF_WINDOW then rec.ring_count = rec.ring_count + 1 end
        rec.p95_us = compute_p95(rec.ring, rec.ring_count)
        local nat = opt.native()
        if nat and raw_type(nat.record_metric) == "function" then pcall(nat.record_metric, rec.tag, dt_us, gc_delta) end
        return dt_us, gc_delta
    end
    function opt.profile(tag, fn, ...)
        opt.profile_begin(tag)
        local ok, r1, r2, r3, r4 = pcall(fn, ...)
        opt.profile_end(tag)
        if not ok then error(r1, 2) end
        return r1, r2, r3, r4
    end
    local function cmp_ema_desc(a, b) return a.ema_us > b.ema_us end
    function opt.profile_report(tag)
        if tag ~= nil then
            local r = _prof_records[tag]
            if not r then return nil end
            return { tag = r.tag, calls = r.calls, last_us = r.last_us, last_ms = r.last_us*1e-3, ema_us = r.ema_us, ema_ms = r.ema_us*1e-3,
                     p95_us = r.p95_us, p95_ms = r.p95_us*1e-3, min_us = (r.min_us == math_huge) and 0.0 or r.min_us,
                     max_us = r.max_us, max_ms = r.max_us*1e-3, last_gc_kb = r.last_gc_kb, ema_gc_kb = r.ema_gc_kb, max_gc_kb = r.max_gc_kb }
        end
        local list, idx = {}, 0
        for _, r in pairs(_prof_records) do
            idx = idx + 1
            list[idx] = { tag = r.tag, calls = r.calls, last_us = r.last_us, last_ms = r.last_us*1e-3, ema_us = r.ema_us, ema_ms = r.ema_us*1e-3,
                          p95_us = r.p95_us, p95_ms = r.p95_us*1e-3, min_us = (r.min_us == math_huge) and 0.0 or r.min_us,
                          max_us = r.max_us, max_ms = r.max_us*1e-3, last_gc_kb = r.last_gc_kb, ema_gc_kb = r.ema_gc_kb, max_gc_kb = r.max_gc_kb }
        end
        tbl_sort(list, cmp_ema_desc)
        return { gc_kb = collectgarbage("count"), entries = list }
    end
    function opt.profile_reset(tag)
        if tag ~= nil then _prof_records[tag] = nil else table_clear(_prof_records) end
    end

    local BC_NAMES = { [48]="BC_UCLO", [49]="BC_TNEW", [50]="BC_TDUP", [51]="BC_FNEW", [52]="BC_GGET", [53]="BC_GSET", [61]="BC_TSETM", [67]="BC_ITERC", [69]="BC_VARG" }
    local TRERR_NAMES = { [0]="error/hook", [1]="trace short", [2]="maxrecord", [3]="maxsnap", [4]="blacklisted", [5]="retry", [6]="NYI feature", [7]="NYI bytecode", [8]="NYI fastfunc", [11]="NYI C func", [14]="guard fail", [17]="STORENN", [18]="type instability", [20]="mcode limit", [21]="loop unroll" }
    local function fmt_abort(ec, ex)
        if raw_type(ec) == "string" then return ex ~= nil and (ec .. " (" .. tostring(ex) .. ")") or ec end
        if ec == 7 then return "NYI bytecode " .. (BC_NAMES[ex] or tostring(ex)) end
        return (TRERR_NAMES[ec] or ("trace abort " .. tostring(ec))) .. (ex ~= nil and (" [" .. tostring(ex) .. "]") or "")
    end

    local _tr_act, _tr_ab, _tr_st, _tr_ok, _tr_fl = false, 0, 0, 0, 0
    local _tr_map, _tr_list, _tr_top = {}, {}, {}
    local _tr_counts_only = false
    local HUD_EVENTS = 6

    -- LuaJIT can use the entire source (including embedded shaders) as the chunk name.
    local function trace_label(src, id)
        local first = src:sub(1, 1)
        if first == "@" or first == "=" or (#src <= 256 and not src:find("[%c;()]")) then
            local tail = src:sub(-256)
            local sep = tail:reverse():find("[/\\]")
            local name = sep and tail:sub(#tail - sep + 2) or tail:gsub("^[@=]", "")
            if #name > 0 and #name <= 48 and not name:find("%c") then return name end
        end
        local hint = src:sub(1, 512):match("%-%-information:([%w_.%-]+)")
        return (hint or "chunk"):sub(1, 24) .. "#" .. id
    end

    local function cmp_tr_ev(a, b)
        if a.kind ~= b.kind then return a.kind == "abort" end
        if a.count ~= b.count then return a.count > b.count end
        return a.order < b.order
    end
    -- Counts only increase. A changed record can move up, never down.
    local function update_trace_top(rec)
        local i = 1
        while i <= HUD_EVENTS and _tr_top[i] and cmp_tr_ev(_tr_top[i], rec) do i = i + 1 end
        if i > HUD_EVENTS or _tr_top[i] == rec then return end
        local moved = rec
        for j = i, HUD_EVENTS do
            local old = _tr_top[j]
            _tr_top[j] = moved
            if not old or old == rec then break end
            moved = old
        end
    end
    local function trace_cb(what, tr, func, pc, otr, oex)
        if what == "stop" then _tr_ok = _tr_ok + 1; return
        elseif what == "flush" then _tr_fl = _tr_fl + 1; return end
        local is_ab = (what == "abort"); local is_st = (what == "start" and oex == -1)
        if not is_ab and not is_st then return end
        if is_ab then _tr_ab = _tr_ab+1 else _tr_st = _tr_st+1 end
        -- The standard HUD only displays counts. Resolve source locations and
        -- cross the native alert bridge only for the detailed trace view.
        if _tr_counts_only then return end
        local src, line = "<unknown>", 0
        if func and jit_util and raw_type(jit_util.funcinfo) == "function" then
            local ok, fi = pcall(jit_util.funcinfo, func, pc)
            if ok and raw_type(fi) == "table" then src = fi.source or "<unknown>"; line = fi.currentline or fi.linedefined or 0 end
        end
        local kind, code
        if is_ab then kind = "abort"; code = otr
        else kind = "stitch"; code = -1 end
        local group = _tr_map[src]
        if not group then
            group = { label = trace_label(src, #_tr_list + 1) }
            _tr_map[src] = group
        end
        local key = kind .. "|" .. tostring(line) .. "|" .. tostring(code)
        local rec = group[key]
        if rec then rec.count = rec.count + 1
        else
            local reason = is_ab and fmt_abort(otr, oex) or "C-call / NYI stitch"
            rec = { kind = kind, source = src, label = group.label, line = line, code = code,
                    extra = oex, reason = reason, count = 1, order = #_tr_list + 1 }
            group[key] = rec; _tr_list[rec.order] = rec
        end
        update_trace_top(rec)
        local nat = opt.native()
        if nat and raw_type(nat.record_alert) == "function" then
            rec.alert = rec.alert or str_format("JIT %s %s:%s %s", kind, rec.label, tostring(line), rec.reason)
            pcall(nat.record_alert, is_ab and 2 or 1, rec.alert)
        end
    end
    function opt.trace_audit_start(reset_stats, counts_only)
        if not HAS_JIT or raw_type(jit.attach) ~= "function" then return false, "luajit_unavailable" end
        if opt.is_saving() then return false, "suppressed_while_saving" end
        _tr_counts_only = counts_only == true
        if reset_stats ~= false then
            _tr_ab, _tr_st, _tr_ok, _tr_fl = 0, 0, 0, 0
            table_clear(_tr_map); table_clear(_tr_list); table_clear(_tr_top)
        end
        if not _tr_act then
            local ok, err = pcall(jit.attach, trace_cb, "trace")
            if not ok then return false, tostring(err) end
            _tr_act = true
        end
        return true, "attached"
    end
    function opt.trace_audit_stop()
        if _tr_act and HAS_JIT and raw_type(jit.attach) == "function" then pcall(jit.attach, trace_cb) end
        _tr_act = false; return true
    end
    function opt.trace_audit_report(limit)
        local events = {}
        local list = _tr_top
        limit = math_max(0, math_floor(safe_num(limit, #_tr_list)))
        if limit > HUD_EVENTS then
            list = {}
            for i = 1, #_tr_list do list[i] = _tr_list[i] end
            tbl_sort(list, cmp_tr_ev)
        end
        for i = 1, math_min(limit, #list) do
            local r = list[i]
            events[i] = { kind = r.kind, source = r.source, label = r.label, line = r.line, code = r.code, extra = r.extra, reason = r.reason, count = r.count }
        end
        return { available = HAS_JIT and (jit_util ~= nil), active = _tr_act, compiled_traces = _tr_ok,
                 abort_count = _tr_ab, stitch_count = _tr_st, flush_count = _tr_fl, events = events }
    end
    opt.trace_audit = { start = opt.trace_audit_start, stop = opt.trace_audit_stop, report = opt.trace_audit_report }

    local _rb_act, _rb_orig = false, {}
    local _rb_st = { getpixeldata_calls=0, putpixeldata_calls=0, getpixel_calls=0, putpixel_calls=0, copypixel_calls=0, total_stall_us=0.0 }
    function opt.readback_audit_reset()
        _rb_st.getpixeldata_calls=0; _rb_st.putpixeldata_calls=0; _rb_st.getpixel_calls=0; _rb_st.putpixel_calls=0; _rb_st.copypixel_calls=0; _rb_st.total_stall_us=0.0
    end
    function opt.readback_audit_start()
        if _rb_act or raw_type(obj) ~= "table" or opt.is_saving() then return _rb_act end
        local function wrap(name, ck)
            local orig = obj[name]
            if raw_type(orig) ~= "function" then return end
            _rb_orig[name] = orig
            obj[name] = function(...)
                local t0 = now_us(); local r1, r2, r3, r4 = orig(...); local dt = now_us() - t0
                if dt > 0.0 then _rb_st.total_stall_us = _rb_st.total_stall_us + dt end
                _rb_st[ck] = _rb_st[ck] + 1
                return r1, r2, r3, r4
            end
        end
        wrap("getpixeldata", "getpixeldata_calls"); wrap("putpixeldata", "putpixeldata_calls")
        wrap("getpixel", "getpixel_calls"); wrap("putpixel", "putpixel_calls"); wrap("copypixel", "copypixel_calls")
        _rb_act = true; return true
    end
    function opt.readback_audit_stop()
        if not _rb_act or raw_type(obj) ~= "table" then return true end
        for name, orig in pairs(_rb_orig) do obj[name] = orig end
        table_clear(_rb_orig); _rb_act = false; return true
    end
    function opt.readback_audit_report()
        return {
            active = _rb_act, getpixeldata_calls = _rb_st.getpixeldata_calls, putpixeldata_calls = _rb_st.putpixeldata_calls,
            getpixel_calls = _rb_st.getpixel_calls, putpixel_calls = _rb_st.putpixel_calls, copypixel_calls = _rb_st.copypixel_calls,
            total_readbacks = _rb_st.getpixeldata_calls + _rb_st.putpixeldata_calls,
            total_perpixel_cs = _rb_st.putpixel_calls + _rb_st.copypixel_calls,
            total_stall_us = _rb_st.total_stall_us, total_stall_ms = _rb_st.total_stall_us * 1e-3,
        }
    end

    B.opt = opt
end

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

    function bus.render_buffer(o, slot, luma)
        local record = bus.read_render(luma and "luma_masks" or "buffers", o, slot)
        if record and (not luma or record.valid) and raw_type(record.name) == "string" and record.name ~= "" then
            return record
        end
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

do
local function safe_clamp(v, lo, hi, def)
    if raw_type(v) == "boolean" then v = v and 1 or 0 end
    if raw_type(v) ~= "number" or not (v >= -1e300 and v <= 1e300) then return def end
    return clamp(v, lo, hi)
end

function B.bus.parallax(obj, px_depth, px_rand_on, px_dmin, px_seed, px_str, px_cx, px_cy, px_auto,
        px_cam_basis, px_camd, px_fog)

    local function vec3_norm(x, y, z, dx, dy, dz)
        local l2 = x * x + y * y + z * z
        if not (l2 > 1e-24) then return dx or 0.0, dy or 0.0, dz or 1.0 end
        local inv = 1.0 / math_sqrt(l2)
        return x * inv, y * inv, z * inv
    end

    local depth  = safe_clamp(px_depth, -2000.0, 4000.0, 400.0)
    local rand_on = (safe_clamp(px_rand_on, 0, 1, 0) >= 0.5)
    local dmin   = safe_clamp(px_dmin, -2000.0, 4000.0, 0.0)
    local pseed  = math_floor(safe_clamp(px_seed, 0, 99999, 1))
    local str    = safe_clamp(px_str, 0.0, 300.0, 100.0) * 0.01
    local vcam_x = safe_clamp(px_cx, -4000.0, 4000.0, 0.0)
    local vcam_y = safe_clamp(px_cy, -4000.0, 4000.0, 0.0)
    local autosc = (safe_clamp(px_auto, 0, 1, 0) >= 0.5)
    local use_cb = (safe_clamp(px_cam_basis, 0, 1, 1) >= 0.5)
    local ref_d  = safe_clamp(px_camd, 200.0, 4000.0, 1024.0)
    local fog_d  = safe_clamp(px_fog, 0.0, 6000.0, 0.0)

    if rand_on then
        local idx = math_floor(safe_clamp(obj.index, 0, 100000, 0))
        local h = math_sin((idx + 1) * 127.1 + pseed * 311.7 + (obj.layer or 0) * 53.3) * 43758.5453123
        local u = h - math_floor(h)
        depth = dmin + (depth - dmin) * u
    end

    local cam_mode, cam = 0, nil
    if raw_type(obj.getoption) == "function" then
        local ok_cm, cm = pcall(obj.getoption, "camera_mode")
        if ok_cm and raw_type(cm) == "number" then cam_mode = cm end
        if cam_mode > 0 then
            local ok_cp, cp = pcall(obj.getoption, "camera_param")
            if ok_cp and raw_type(cp) == "table" then cam = cp end
        end
    end

    local d_eff = (cam and safe_clamp(tonumber(cam.d), 100.0, 8000.0, ref_d)) or ref_d
    local eff_z = depth * str
    local scale_comp = math_max(0.05, (d_eff + eff_z) / math_max(d_eff, 100.0))

    if cam_mode > 0 then
        if use_cb and cam then
            local ex = safe_clamp(cam.x, -1e7, 1e7, 0.0)
            local ey = safe_clamp(cam.y, -1e7, 1e7, 0.0)
            local ez = safe_clamp(cam.z, -1e7, 1e7, -1024.0)
            local tx = safe_clamp(cam.tx, -1e7, 1e7, 0.0)
            local ty = safe_clamp(cam.ty, -1e7, 1e7, 0.0)
            local tz = safe_clamp(cam.tz, -1e7, 1e7, 0.0)
            local fx, fy, fz = vec3_norm(tx - ex, ty - ey, tz - ez, 0.0, 0.0, 1.0)
            local wx = safe_clamp(obj.x, -1e5, 1e5, 0.0) + safe_clamp(obj.ox, -1e5, 1e5, 0.0)
            local wy = safe_clamp(obj.y, -1e5, 1e5, 0.0) + safe_clamp(obj.oy, -1e5, 1e5, 0.0)
            local wz = safe_clamp(obj.z, -1e5, 1e5, 0.0) + safe_clamp(obj.oz, -1e5, 1e5, 0.0)
            local vx, vy, vz = wx - ex, wy - ey, wz - ez
            local cur_depth = math_max(10.0, vx * fx + vy * fy + vz * fz)
            local new_depth = math_max(10.0, cur_depth + eff_z)
            local ratio = new_depth / cur_depth
            local nwx = ex + vx * ratio
            local nwy = ey + vy * ratio
            local nwz = ez + vz * ratio
            obj.ox = safe_clamp(obj.ox, -1e5, 1e5, 0.0) + (nwx - wx)
            obj.oy = safe_clamp(obj.oy, -1e5, 1e5, 0.0) + (nwy - wy)
            obj.oz = safe_clamp(obj.oz, -1e5, 1e5, 0.0) + (nwz - wz)
            if autosc then obj.zoom = safe_clamp(obj.zoom, 0.001, 100.0, 1.0) * math_max(0.05, ratio) end
        else
            obj.oz = safe_clamp(obj.oz, -1e5, 1e5, 0.0) + eff_z
            if autosc then obj.zoom = safe_clamp(obj.zoom, 0.001, 100.0, 1.0) * scale_comp end
        end
    else
        local pf = 1.0 - (d_eff / math_max(120.0, d_eff + eff_z))
        obj.ox = safe_clamp(obj.ox, -1e5, 1e5, 0.0) - vcam_x * pf
        obj.oy = safe_clamp(obj.oy, -1e5, 1e5, 0.0) - vcam_y * pf
        if not autosc then obj.zoom = safe_clamp(obj.zoom, 0.001, 100.0, 1.0) / scale_comp end
    end

    if fog_d > 1.0 and eff_z > 0.0 then
        obj.alpha = saturate(safe_clamp(obj.alpha, 0.0, 1.0, 1.0) * saturate(1.0 - eff_z / fog_d))
    end
end

function B.bus.follow_layout(obj, bf_mode, bf_tslot, bf_row, bf_col, bf_seq, bf_fit, bf_pad, bf_tip_lyr, bf_frot,
        bf_rot_off, bf_tip_hide, bf_ox, bf_oy, bf_aff)

    local mode     = math_floor(safe_clamp(bf_mode, 0, 1, 0) + 0.5)
    local tslot    = math_floor(safe_clamp(bf_tslot, 1, 16, 1) + 0.5)
    local row_i    = math_floor(safe_clamp(bf_row, 1, 100, 1) + 0.5)
    local col_i    = math_floor(safe_clamp(bf_col, 1, 100, 1) + 0.5)
    local seq_m    = math_floor(safe_clamp(bf_seq, 0, 2, 0) + 0.5)
    local fit_m    = math_floor(safe_clamp(bf_fit, 0, 3, 0) + 0.5)
    local pad_px   = safe_clamp(bf_pad, 0.0, 200.0, 8.0)
    local tip_lyr  = math_floor(safe_clamp(bf_tip_lyr, 0, 100, 0) + 0.5)
    local frot     = (safe_clamp(bf_frot, 0, 1, 1) >= 0.5)
    local rot_off  = safe_clamp(bf_rot_off, -360.0, 360.0, 0.0)
    local tip_hide = (safe_clamp(bf_tip_hide, 0, 1, 0) >= 0.5)
    local add_ox   = safe_clamp(bf_ox, -2000.0, 2000.0, 0.0)
    local add_oy   = safe_clamp(bf_oy, -2000.0, 2000.0, 0.0)
    local aff      = safe_clamp(bf_aff, 0.0, 100.0, 100.0) * 0.01

    local cur_x  = safe_clamp(obj.x, -1e6, 1e6, 0.0)
    local cur_y  = safe_clamp(obj.y, -1e6, 1e6, 0.0)
    local cur_ox = safe_clamp(obj.ox, -1e6, 1e6, 0.0)
    local cur_oy = safe_clamp(obj.oy, -1e6, 1e6, 0.0)
    local frame  = math_floor(safe_clamp(obj.frame, 0, 10000000, 0) + 0.5)

    if mode == 0 then
        local tbl = B.bus.read_render("table_cells", obj, tslot)
        if raw_type(tbl) ~= "table" then return end
        local rows = math_max(1, math_floor(safe_clamp(tbl.rows, 1, 100, 1) + 0.5))
        local cols = math_max(1, math_floor(safe_clamp(tbl.cols, 1, 100, 1) + 0.5))
        local r0 = math_min(rows, math_max(1, row_i))
        local c0 = math_min(cols, math_max(1, col_i))
        local idx = math_floor(safe_clamp(obj.index, 0, 100000, 0))
        local r, c = r0, c0
        if seq_m == 1 then
            local lin = (r0 - 1) * cols + (c0 - 1) + idx
            r = (math_floor(lin / cols) % rows) + 1
            c = (lin % cols) + 1
        elseif seq_m == 2 then
            local lin = (c0 - 1) * rows + (r0 - 1) + idx
            c = (math_floor(lin / rows) % cols) + 1
            r = (lin % rows) + 1
        end
        local cell = (raw_type(tbl[r]) == "table") and tbl[r][c] or nil
        if raw_type(cell) ~= "table" then return end
        local tx = safe_clamp(cell.cx, -1e6, 1e6, 0.0) + add_ox
        local ty = safe_clamp(cell.cy, -1e6, 1e6, 0.0) + add_oy
        obj.ox = cur_ox + (tx - (cur_x + cur_ox)) * aff
        obj.oy = cur_oy + (ty - (cur_y + cur_oy)) * aff
        if fit_m > 0 then
            local ow, oh = obj.w, obj.h
            if not ow or not oh then ow, oh = obj.getpixel() end
            if raw_type(ow) == "number" and raw_type(oh) == "number" and ow >= 1 and oh >= 1 then
                local cw = safe_clamp(cell.w, 1.0, 16384.0, ow)
                local ch = safe_clamp(cell.h, 1.0, 16384.0, oh)
                local aw = math_max(1.0, cw - pad_px * 2.0)
                local ah = math_max(1.0, ch - pad_px * 2.0)
                local sxf = aw / ow
                local syf = ah / oh
                local sc = 1.0
                if fit_m == 1 then
                    sc = math_min(sxf, syf)
                elseif fit_m == 2 then
                    sc = math_max(sxf, syf)
                else
                    sc = math_min(1.0, math_min(sxf, syf))
                end
                local cur_zm = safe_clamp(obj.zoom, 0.001, 100.0, 1.0)
                obj.zoom = math_max(0.001, cur_zm * (1.0 + (sc - 1.0) * aff))
            end
        end
    else
        local sbus = _G._AUL2_BUS and _G._AUL2_BUS.stroke_tip
        local tip = nil
        if raw_type(sbus) == "table" then
            if tip_lyr > 0 then
                tip = sbus[tip_lyr]
            else
                tip = sbus.latest or sbus[1]
            end
        end
        if raw_type(tip) ~= "table" or (tip.scene_id and tip.scene_id ~= (obj.scene_id or 0)) then
            if tip_hide then obj.alpha = 0.0 end
            return
        end
        if tip_hide and ((tip.matches and not tip:matches(obj)) or (not tip.matches and tip.frame ~= frame)) then
            obj.alpha = 0.0
            return
        end
        local tx = safe_clamp(tip.x, -1e6, 1e6, 0.0) + add_ox
        local ty = safe_clamp(tip.y, -1e6, 1e6, 0.0) + add_oy
        obj.ox = cur_ox + (tx - (cur_x + cur_ox)) * aff
        obj.oy = cur_oy + (ty - (cur_y + cur_oy)) * aff
        if frot then
            local tdeg = safe_clamp(tip.deg, -1e5, 1e5, 0.0) + rot_off
            obj.rz = safe_clamp(obj.rz, -1e5, 1e5, 0.0) + tdeg * aff
        end
    end
end

function B.bus.virtual_group(obj, pg_role, pg_slot, pg_hide_parent, pg_obj_idx, pg_delay, pg_mult, pg_pos, pg_rot,
        pg_zoom, pg_alpha, pg_child_layout, pg_cl_cnt, pg_cl_rad, pg_cl_seed, ring)
    obj = B.bind(obj)
    local DEG2RAD    = math.pi / 180.0

    local function h01_pg(i, salt, sd)
        local x = math_sin(i * 127.1 + salt * 311.7 + sd * 74.7) * 43758.5453123
        return x - math_floor(x)
    end

    local function quat_from_euler_deg(rx, ry, rz)
        if B and raw_type(B.quat_from_euler_zyx_deg) == "function" then return B.quat_from_euler_zyx_deg(rx, ry, rz) end
        local hx, hy, hz = rx * DEG2RAD * 0.5, ry * DEG2RAD * 0.5, rz * DEG2RAD * 0.5
        local cx, sx = math_cos(hx), math_sin(hx)
        local cy, sy = math_cos(hy), math_sin(hy)
        local cz, sz = math_cos(hz), math_sin(hz)
        return cx * cy * cz - sx * sy * sz, cx * sy * sz + sx * cy * cz,
               cx * sy * cz - sx * cy * sz, cx * cy * sz + sx * sy * cz
    end

    local function quat_rot(qw, qx, qy, qz, vx, vy, vz)
        local tx = 2.0 * (qy * vz - qz * vy)
        local ty = 2.0 * (qz * vx - qx * vz)
        local tz = 2.0 * (qx * vy - qy * vx)
        return vx + qw * tx + (qy * tz - qz * ty),
               vy + qw * ty + (qz * tx - qx * tz),
               vz + qw * tz + (qx * ty - qy * tx)
    end

    local frame = math_floor(safe_clamp(obj.frame, 0, 10000000, 0))
    _G._AUL2_BUS = _G._AUL2_BUS or {}
    _G._AUL2_BUS.groups = _G._AUL2_BUS.groups or {}

    local role      = math_floor(safe_clamp(pg_role, 0, 1, 0))
    local slot      = B.bus.render_key(obj, math_floor(safe_clamp(pg_slot, 1, 100, 1)))
    local hide_p    = (safe_clamp(pg_hide_parent, 0, 1, 0) >= 0.5)
    local obj_idx_f = math_floor(safe_clamp(pg_obj_idx, -1, 128, -1))
    local delay     = math_floor(safe_clamp(pg_delay, 0, 120, 0))
    local mult      = safe_clamp(pg_mult, -200.0, 200.0, 100.0) * 0.01
    local u_pos     = (safe_clamp(pg_pos, 0, 1, 1) >= 0.5)
    local u_rot     = (safe_clamp(pg_rot, 0, 1, 1) >= 0.5)
    local u_zm      = (safe_clamp(pg_zoom, 0, 1, 1) >= 0.5)
    local u_alp     = (safe_clamp(pg_alpha, 0, 1, 1) >= 0.5)
    local c_lay     = math_floor(safe_clamp(pg_child_layout, 0, 2, 0))
    local cl_cnt    = math_floor(safe_clamp(pg_cl_cnt, 1, 5000, 6))
    local cl_rad    = safe_clamp(pg_cl_rad, -10000, 10000, 180)
    local cl_seed   = math_floor(safe_clamp(pg_cl_seed, -99999, 99999, 1))

    local function publish(slot,snap)
        local g = B.bus.motion_history(_G._AUL2_BUS.groups[slot],obj)
        _G._AUL2_BUS.groups[slot] = g
        if raw_type(g.head) ~= "number" then g.head = 1; g.tail = #g.order + 1 end
        g.latest = snap
        if not g.history[frame] then
            g.order[g.tail] = frame
            g.tail = g.tail + 1
            while (g.tail - g.head) > 160 do
                local ev = g.order[g.head]
                g.order[g.head] = nil
                g.head = g.head + 1
                if ev ~= nil then g.history[ev] = nil end
            end
        end
        g.history[frame] = snap
    end

    if role == 0 then
        local cur_idx = math_floor(safe_clamp(obj.index, 0, 100000, 0))
        if obj_idx_f < 0 or cur_idx == obj_idx_f then
            local snap = {
                x = safe_clamp(obj.x, -1e5, 1e5, 0.0), y = safe_clamp(obj.y, -1e5, 1e5, 0.0), z = safe_clamp(obj.z, -1e5, 1e5, 0.0),
                ox = safe_clamp(obj.ox, -1e5, 1e5, 0.0), oy = safe_clamp(obj.oy, -1e5, 1e5, 0.0), oz = safe_clamp(obj.oz, -1e5, 1e5, 0.0),
                rx = safe_clamp(obj.rx, -1e5, 1e5, 0.0), ry = safe_clamp(obj.ry, -1e5, 1e5, 0.0), rz = safe_clamp(obj.rz, -1e5, 1e5, 0.0),
                zoom = safe_clamp(obj.zoom, 0.001, 100.0, 1.0), alpha = saturate(safe_clamp(obj.alpha, 0.0, 1.0, 1.0)), frame = frame
            }
            publish(slot,snap)
        end
        if hide_p then obj.alpha = 0.0 end
        return
    end

    local g = _G._AUL2_BUS.groups[slot]
    if raw_type(g) ~= "table" or raw_type(g.latest) ~= "table" then return end
    local source_frame = B.bus.history_frame(g,obj,frame)
    if not source_frame then return end
    local p = g.history[math_max(0, source_frame - delay)] or g.latest
    local prx, pry, prz = p.rx * mult, p.ry * mult, p.rz * mult
    local pzm = math_max(0.001, 1.0 + (p.zoom - 1.0) * mult)

    local cx = safe_clamp(obj.x, -1e5, 1e5, 0.0) + safe_clamp(obj.ox, -1e5, 1e5, 0.0)
    local cy = safe_clamp(obj.y, -1e5, 1e5, 0.0) + safe_clamp(obj.oy, -1e5, 1e5, 0.0)
    local cz = safe_clamp(obj.z, -1e5, 1e5, 0.0) + safe_clamp(obj.oz, -1e5, 1e5, 0.0)

    local piv_x = u_pos and 0.0 or (p.x + p.ox)
    local piv_y = u_pos and 0.0 or (p.y + p.oy)
    local piv_z = u_pos and 0.0 or (p.z + p.oz)
    local s_fac = u_zm and pzm or 1.0
    local has_rot = u_rot and (math_abs(prx) > 1e-4 or math_abs(pry) > 1e-4 or math_abs(prz) > 1e-4)
    local qw, qx, qy, qz = 1.0, 0.0, 0.0, 0.0
    if has_rot then qw, qx, qy, qz = quat_from_euler_deg(prx, pry, prz) end

    local base_alp = u_alp and saturate(1.0 + (p.alpha - 1.0) * math_abs(mult)) or 1.0

    if c_lay == 0 then
        local rel_x = (cx - piv_x) * s_fac
        local rel_y = (cy - piv_y) * s_fac
        local rel_z = (cz - piv_z) * s_fac
        if has_rot then
            rel_x, rel_y, rel_z = quat_rot(qw, qx, qy, qz, rel_x, rel_y, rel_z)
        end
        if u_rot then
            obj.rx = safe_clamp(obj.rx, -1e5, 1e5, 0.0) + prx
            obj.ry = safe_clamp(obj.ry, -1e5, 1e5, 0.0) + pry
            obj.rz = safe_clamp(obj.rz, -1e5, 1e5, 0.0) + prz
        end
        local tx = piv_x + rel_x + (u_pos and ((p.x + p.ox) * mult) or 0.0)
        local ty = piv_y + rel_y + (u_pos and ((p.y + p.oy) * mult) or 0.0)
        local tz = piv_z + rel_z + (u_pos and ((p.z + p.oz) * mult) or 0.0)
        obj.ox = safe_clamp(obj.ox, -1e5, 1e5, 0.0) + (tx - cx)
        obj.oy = safe_clamp(obj.oy, -1e5, 1e5, 0.0) + (ty - cy)
        obj.oz = safe_clamp(obj.oz, -1e5, 1e5, 0.0) + (tz - cz)
        if u_zm then obj.zoom = safe_clamp(obj.zoom, 0.001, 100.0, 1.0) * pzm end
        if u_alp then obj.alpha = saturate(safe_clamp(obj.alpha, 0.0, 1.0, 1.0) * base_alp) end
    else
        ring = raw_type(ring)=="table" and ring or {}
        local scatter = c_lay==2 and ring.dynamic==1
        local dir = ring.reverse==1 and -1 or 1
        local arc = safe_clamp(ring.arc,0,800,100)*3.6*dir
        local phase = safe_clamp(ring.phase,-3600,3600,0)
        local shift = safe_clamp(ring.shift,-20000,20000,0)
        local first,last,stride=0,cl_cnt-1,1
        if scatter and (obj.num or 1)>1 then
            -- Distribute the requested total among independent pieces.
            stride=math_floor(safe_clamp(obj.num,1,100000,1))
            first=math_floor(safe_clamp(obj.index,0,stride-1,0))
            if first>last then obj.alpha=0; return end
        elseif ring.individual==1 then
            -- Independent pieces replace their local offsets with the new ring positions.
            cx,cy,cz=cx-(obj.ox or 0),cy-(obj.oy or 0),cz-(obj.oz or 0)
            cl_cnt=math_floor(safe_clamp(obj.num,1,100000,1))
            first=math_floor(safe_clamp(obj.index,0,cl_cnt-1,0))
            last=first
        end
        local targets={}
        if raw_type(ring.links)=="table" then
            for j=1,math_min(#ring.links-1,511),2 do
                local child=math_floor(safe_clamp(ring.links[j],0,100000,0))
                local id=ring.links[j+1]
                if child>=1 and raw_type(id)=="number" and id>=1 and id<=100 then
                    local dest=B.bus.render_key(obj,math_floor(id))
                    if dest~=slot then targets[child-1]=dest end
                end
            end
        end
        local random_copy,draw_prop,flush_props
        if scatter then
            local spatial=ring.spatial==1
            local t=safe_clamp(obj.time,-1e6,1e6,0)
            local drift=safe_clamp(ring.speed,-1000,1000,0)*t
            local spin=ring.spin
            local function rate(k)
                local value=spin
                if raw_type(spin)=="table" then value=spin[k] end
                return safe_clamp(value,-36000,36000,0)*t*.001
            end
            local sx,sy,sz=rate(1),rate(2),rate(3)
            local offset=math_abs(cl_seed)*11+(obj.index or 0)*13+1
            local function rnd(a,b,i,k)
                if obj.rand then return obj.rand(a,b,i,k) end
                return a+math_floor(h01_pg(i,k,cl_seed)*(b-a+1))
            end
            if ring.bill==1 then obj.setoption("billboard",3) end
            local prop=math_floor(safe_clamp(ring.prop,0,4,0))
            if prop>0 then
                local size=.5*s_fac*safe_clamp(ring.size,1,4000,20)
                local color=safe_clamp(ring.color,0,0xffffff,0xffffff)
                local verts={}
                local cube={1,2,3,4,8,7,6,5,2,6,7,3,5,1,4,8,1,5,6,2,8,4,3,7}
                flush_props=function()
                    if #verts>0 then obj.drawpoly(verts,(prop==1 or prop==4) and 3 or 4);verts={} end
                end
                draw_prop=function(ci,x,y,z,alpha,rx,ry,rz)
                    local i=(cl_seed<0 and -1 or 1)*(ci+1)
                    local r,g,b=math_floor(color/65536)/255,math_floor(color/256)%256/255,color%256/255
                    if ring.hue==1 then
                        local hue=(rnd(0,100,i,offset+70)-50)*.01*math.pi
                        r,g,b=math_max(0,math_sin(hue)),math_cos(hue),math_max(0,-math_sin(hue))
                    end
                    local aw,ax,ay,az=quat_from_euler_deg(rx,ry,rz)
                    local function point(u,v,w,bright)
                        local dx,dy,dz=quat_rot(aw,ax,ay,az,u*size,v*size,w*size)
                        local a=alpha*(bright or 1)
                        return {x+dx,y+dy,z+dz,r*a,g*a,b*a,alpha}
                    end
                    local function add(p) verts[#verts+1]=p end
                    if prop==1 then
                        local center,prev=point(0,0,0),point(1,0,0,.6)
                        for k=1,16 do
                            local t=k*math.pi/8
                            local nextp=point(math_cos(t),math_sin(t),0,.6)
                            add(center);add(prev);add(nextp)
                            prev=nextp
                        end
                    elseif prop==2 then
                        for k=0,3 do
                            local d=rnd(1,1000,i,offset+50+k)*.001
                            add(point((k==0 or k==3) and -d or d,k<2 and -d or d,0))
                        end
                    elseif prop==3 then
                        local p={}
                        for k=-1,1,2 do
                            p[#p+1]=point(-1,-1,k)
                            p[#p+1]=point(1,-1,k)
                            p[#p+1]=point(1,1,k)
                            p[#p+1]=point(-1,1,k)
                        end
                        for k=1,#cube do add(p[cube[k]]) end
                    else
                        local p={point(-.5,-.5,0),point(.5,-.5,0),point(.5,.5,0),point(-.5,.5,0)}
                        local north,south=point(0,0,2),point(0,0,-2)
                        for k=1,4 do
                            add(p[k%4+1]);add(p[k]);add(north)
                            add(p[k]);add(p[k%4+1]);add(south)
                        end
                    end
                    if #verts>=12288 then flush_props() end
                end
            end
            random_copy=function(ci)
                local i=(cl_seed<0 and -1 or 1)*(ci+1)
                local function sample(k) return .0001*rnd(0,10000,i,offset+k) end
                local function signed(k) return .0001*rnd(-10000,10000,i,offset+k) end
                local x,y,z=0,0,0
                -- Radial CDFs preserve uniform area/volume instead of concentrating samples at the origin.
                if ring.shape==1 then
                    local r=cl_rad*sample(1)^(spatial and (1/3) or .5)
                    local phi=math.pi*.0001*rnd(0,20000,i,offset+2)
                    if spatial then
                        local ca=1-2*sample(3)
                        local rho=r*math.sqrt(math_max(0,1-ca*ca))
                        x,y,z=r*ca,rho*math_sin(phi),rho*math_cos(phi)
                    else
                        x,y=r*math_cos(phi),r*math_sin(phi)
                    end
                elseif ring.shape==2 then
                    if spatial then
                        local h,r=sample(1)^(1/3),math.sqrt(sample(2))
                        x=cl_rad*h*r*signed(3)
                        y=cl_rad*(h-.75)*2*math.sqrt(6)/3
                        z=cl_rad*h*(3*r-2)/math.sqrt(3)
                    else
                        local h=math.sqrt(sample(1))
                        x,y=cl_rad*h*signed(2),cl_rad*(h-2/3)*math.sqrt(3)
                    end
                else
                    x,y,z=cl_rad*signed(1),cl_rad*signed(2),spatial and cl_rad*signed(3) or 0
                end
                local az=math.pi*.002*rnd(0,1000,i,offset+5)
                local dz=spatial and 1-.002*rnd(0,1000,i,offset+4) or 0
                local d=drift*math.sqrt(math_max(0,1-dz*dz))
                local function turn(axis,speed)
                    local start=ring.random_angle==1 and rnd(0,359,i,offset+5+axis) or 0
                    local sign=axis<3 and rnd(0,1,i,7+axis*2)==0 and -1 or 1
                    return start+speed*sign*rnd(0,1000,i,offset+8+axis*2)
                end
                return x+d*math_cos(az),y+d*math_sin(az),z+drift*dz,turn(1,sx),turn(2,sy),turn(3,sz)
            end
        end
        for ci = first,last,stride do
            local lx, ly, lz
            local rx,ry,rz=0,0,0
            if c_lay == 1 then
                local angle=phase+ci*arc/cl_cnt
                local ang=angle*DEG2RAD
                lx = math_cos(ang)*cl_rad
                ly = math_sin(ang)*cl_rad
                lz = ci*shift/cl_cnt
                if ring.turn==1 then rz=angle-90*dir end
                if ring.horiz==1 then
                    ly,lz=lz,ly
                    ry,rz=180-rz,0
                end
            elseif random_copy then
                lx,ly,lz,rx,ry,rz=random_copy(ci)
            else
                lx = (h01_pg(ci + 1, 11, cl_seed) * 2.0 - 1.0) * cl_rad
                ly = (h01_pg(ci + 1, 23, cl_seed) * 2.0 - 1.0) * cl_rad
                lz = (h01_pg(ci + 1, 37, cl_seed) * 2.0 - 1.0) * cl_rad
            end
            local rel_x = (cx - piv_x + lx) * s_fac
            local rel_y = (cy - piv_y + ly) * s_fac
            local rel_z = (cz - piv_z + lz) * s_fac
            if has_rot then
                rel_x, rel_y, rel_z = quat_rot(qw, qx, qy, qz, rel_x, rel_y, rel_z)
            end
            local tx = piv_x + rel_x + (u_pos and ((p.x + p.ox) * mult) or 0.0)
            local ty = piv_y + rel_y + (u_pos and ((p.y + p.oy) * mult) or 0.0)
            local tz = piv_z + rel_z + (u_pos and ((p.z + p.oz) * mult) or 0.0)
            local drx = u_rot and prx or 0.0
            local dry = u_rot and pry or 0.0
            local drz = u_rot and prz or 0.0
            drx,dry,drz=drx+rx,dry+ry,drz+rz
            if (c_lay==1 or scatter) and has_rot then
                -- The child's local orientation is applied before the parent transform.
                local rx0,ry0,rz0=obj.rx or 0,obj.ry or 0,obj.rz or 0
                local cw,cx0,cy0,cz0=quat_from_euler_deg(rx0+rx,ry0+ry,rz0+rz)
                local rx1,ry1,rz1=B.quat_to_euler_zyx_deg(B.quat_mul(qw,qx,qy,qz,cw,cx0,cy0,cz0))
                drx,dry,drz=rx1-rx0,ry1-ry0,rz1-rz0
            end
            local dest=targets[ci]
            if dest then
                publish(dest,{x=tx,y=ty,z=tz,ox=0,oy=0,oz=0,
                    rx=(obj.rx or 0)+drx,ry=(obj.ry or 0)+dry,rz=(obj.rz or 0)+drz,
                    zoom=(obj.zoom or 1)*s_fac,alpha=(obj.alpha or 1)*base_alp,frame=frame})
            end
            -- Hide only the selected copy. Its downstream children read its original alpha.
            local opacity=dest and ring.hide==1 and 0 or base_alp
            if ring.individual==1 then
                obj.ox,obj.oy,obj.oz=tx-(obj.x or 0),ty-(obj.y or 0),tz-(obj.z or 0)
                obj.rx,obj.ry,obj.rz=(obj.rx or 0)+drx,(obj.ry or 0)+dry,(obj.rz or 0)+drz
                obj.zoom,obj.alpha=(obj.zoom or 1)*s_fac,(obj.alpha or 1)*opacity
            elseif draw_prop then
                draw_prop(ci,tx-cx,ty-cy,tz-cz,opacity,drx,dry,drz)
            else
                obj.draw(tx-cx,ty-cy,tz-cz,s_fac,opacity,drx,dry,drz)
            end
        end
        if flush_props then flush_props() end
    end
end

function B.bus.layout_slot(obj, cl_mode, cl_slot, cl_inc_base, cl_append, cl_hide_src, cl_aff, cl_swap, cl_seed,
        cl_shift, cl_mx, cl_my, cl_mz, cl_irot, cl_izm, cl_ialp, cl_w_pos, cl_w_rot,
        cl_w_scl, cl_w_alp, cl_abs_pos)

    local function h01_cl(i, sd)
        local x = math_sin(i * 127.1 + sd * 311.7 + 19.3) * 43758.5453123
        return x - math_floor(x)
    end

    local mode     = math_floor(safe_clamp(cl_mode, 0, 3, 0) + 0.5)
    local slot     = math_floor(safe_clamp(cl_slot, 1, 16, 1) + 0.5)
    local inc_base = (safe_clamp(cl_inc_base, 0, 1, 0) >= 0.5)
    local app_on   = (safe_clamp(cl_append, 0, 1, 0) >= 0.5)
    local hide_src = (safe_clamp(cl_hide_src, 0, 1, 0) >= 0.5)
    local aff      = safe_clamp(cl_aff, 0.0, 100.0, 100.0) * 0.01
    local swap_m   = math_floor(safe_clamp(cl_swap, 0, 3, 0) + 0.5)
    local seed_v   = math_floor(safe_clamp(cl_seed, 0, 99999, 1) + 0.5)
    local shift_v  = math_floor(safe_clamp(cl_shift, -256, 256, 0) + 0.5)
    local mx       = safe_clamp(cl_mx, -300.0, 300.0, 100.0) * 0.01
    local my       = safe_clamp(cl_my, -300.0, 300.0, 100.0) * 0.01
    local mz       = safe_clamp(cl_mz, -300.0, 300.0, 100.0) * 0.01
    local irot     = (safe_clamp(cl_irot, 0, 1, 1) >= 0.5)
    local izm      = (safe_clamp(cl_izm, 0, 1, 1) >= 0.5)
    local ialp     = (safe_clamp(cl_ialp, 0, 1, 1) >= 0.5)
    local w_pos    = safe_clamp(cl_w_pos, 0.0, 100.0, 100.0) * 0.01
    local w_rot    = safe_clamp(cl_w_rot, 0.0, 100.0, 100.0) * 0.01
    local w_scl    = safe_clamp(cl_w_scl, 0.0, 100.0, 100.0) * 0.01
    local w_alp    = safe_clamp(cl_w_alp, 0.0, 100.0, 100.0) * 0.01
    local abs_pos  = (safe_clamp(cl_abs_pos, 0, 1, 0) >= 0.5)

    local key = B.bus.render_key(obj, slot)
    local idx   = math_floor(safe_clamp(obj.index, 0, 100000, 0))

    _G._AUL2_BUS = _G._AUL2_BUS or {}
    _G._AUL2_BUS.layout_slots = _G._AUL2_BUS.layout_slots or {}
    _G._AUL2_BUS.param_slots  = _G._AUL2_BUS.param_slots  or {}

    if mode == 0 then
        local st = _G._AUL2_BUS.layout_slots[key]
        if (idx == 0 and not app_on) or raw_type(st) ~= "table" or not st.matches or not st:matches(obj) then
            st = B.bus.stamp_render({items={}},obj)
            _G._AUL2_BUS.layout_slots[key] = st
        end
        local bx = inc_base and safe_clamp(obj.x, -1e6, 1e6, 0.0) or 0.0
        local by = inc_base and safe_clamp(obj.y, -1e6, 1e6, 0.0) or 0.0
        local bz = inc_base and safe_clamp(obj.z, -1e6, 1e6, 0.0) or 0.0
        local entry = {
            ox = safe_clamp(obj.ox, -1e6, 1e6, 0.0) + bx,
            oy = safe_clamp(obj.oy, -1e6, 1e6, 0.0) + by,
            oz = safe_clamp(obj.oz, -1e6, 1e6, 0.0) + bz,
            rx = safe_clamp(obj.rx, -1e5, 1e5, 0.0),
            ry = safe_clamp(obj.ry, -1e5, 1e5, 0.0),
            rz = safe_clamp(obj.rz, -1e5, 1e5, 0.0),
            zoom = safe_clamp(obj.zoom, 0.001, 100.0, 1.0),
            alpha = saturate(safe_clamp(obj.alpha, 0.0, 1.0, 1.0)),
            inc_base = inc_base
        }
        if app_on then
            st.items[#st.items + 1] = entry
        else
            st.items[idx + 1] = entry
        end
        if hide_src then obj.alpha = 0.0 end
        return
    elseif mode == 1 then
        local st = _G._AUL2_BUS.layout_slots[key]
        if raw_type(st) ~= "table" or raw_type(st.items) ~= "table" or (st.matches and not st:matches(obj)) then return end
        local n_it = #st.items
        if n_it < 1 then return end
        local ti = (idx % n_it) + 1
        if swap_m == 1 then
            ti = n_it - (idx % n_it)
        elseif swap_m == 2 then
            local perm = {}
            for i = 1, n_it do perm[i] = i end
            for i = n_it, 2, -1 do
                local j = math_floor(h01_cl(i, seed_v) * i) + 1
                if j > i then j = i end
                perm[i], perm[j] = perm[j], perm[i]
            end
            ti = perm[(idx % n_it) + 1]
        elseif swap_m == 3 then
            local k = (idx + shift_v) % n_it
            if k < 0 then k = k + n_it end
            ti = k + 1
        end
        local it = st.items[ti]
        if raw_type(it) ~= "table" then return end
        local cur_ox = safe_clamp(obj.ox, -1e6, 1e6, 0.0)
        local cur_oy = safe_clamp(obj.oy, -1e6, 1e6, 0.0)
        local cur_oz = safe_clamp(obj.oz, -1e6, 1e6, 0.0)
        local tx = (it.inc_base and (it.ox - safe_clamp(obj.x, -1e6, 1e6, 0.0)) or it.ox) * mx
        local ty = (it.inc_base and (it.oy - safe_clamp(obj.y, -1e6, 1e6, 0.0)) or it.oy) * my
        local tz = (it.inc_base and (it.oz - safe_clamp(obj.z, -1e6, 1e6, 0.0)) or it.oz) * mz
        obj.ox = cur_ox + (tx - cur_ox) * aff
        obj.oy = cur_oy + (ty - cur_oy) * aff
        obj.oz = cur_oz + (tz - cur_oz) * aff
        if irot then
            local crx = safe_clamp(obj.rx, -1e5, 1e5, 0.0)
            local cry = safe_clamp(obj.ry, -1e5, 1e5, 0.0)
            local crz = safe_clamp(obj.rz, -1e5, 1e5, 0.0)
            obj.rx = crx + (it.rx - crx) * aff
            obj.ry = cry + (it.ry - cry) * aff
            obj.rz = crz + (it.rz - crz) * aff
        end
        if izm then
            local czm = safe_clamp(obj.zoom, 0.001, 100.0, 1.0)
            obj.zoom = math_max(0.001, czm + (it.zoom - czm) * aff)
        end
        if ialp then
            local cal = saturate(safe_clamp(obj.alpha, 0.0, 1.0, 1.0))
            obj.alpha = saturate(cal + (it.alpha - cal) * aff)
        end
        return
    elseif mode == 2 then
        _G._AUL2_BUS.param_slots[key] = B.bus.stamp_render({
            x = safe_clamp(obj.x, -1e6, 1e6, 0.0), y = safe_clamp(obj.y, -1e6, 1e6, 0.0), z = safe_clamp(obj.z, -1e6, 1e6, 0.0),
            ox = safe_clamp(obj.ox, -1e6, 1e6, 0.0), oy = safe_clamp(obj.oy, -1e6, 1e6, 0.0), oz = safe_clamp(obj.oz, -1e6, 1e6, 0.0),
            cx = safe_clamp(obj.cx, -1e6, 1e6, 0.0), cy = safe_clamp(obj.cy, -1e6, 1e6, 0.0), cz = safe_clamp(obj.cz, -1e6, 1e6, 0.0),
            rx = safe_clamp(obj.rx, -1e5, 1e5, 0.0), ry = safe_clamp(obj.ry, -1e5, 1e5, 0.0), rz = safe_clamp(obj.rz, -1e5, 1e5, 0.0),
            sx = safe_clamp(obj.sx, 0.001, 100.0, 1.0), sy = safe_clamp(obj.sy, 0.001, 100.0, 1.0), sz = safe_clamp(obj.sz, 0.001, 100.0, 1.0),
            zoom = safe_clamp(obj.zoom, 0.001, 100.0, 1.0),
            aspect = safe_clamp(obj.aspect, -1.0, 1.0, 0.0),
            alpha = saturate(safe_clamp(obj.alpha, 0.0, 1.0, 1.0))
        }, obj)
        return
    else
        local ps = B.bus.read_render("param_slots", obj, slot)
        if raw_type(ps) ~= "table" then return end
        if w_pos > 1e-4 then
            local cox = safe_clamp(obj.ox, -1e6, 1e6, 0.0)
            local coy = safe_clamp(obj.oy, -1e6, 1e6, 0.0)
            local coz = safe_clamp(obj.oz, -1e6, 1e6, 0.0)
            if abs_pos then
                local tx = (ps.x + ps.ox) - safe_clamp(obj.x, -1e6, 1e6, 0.0)
                local ty = (ps.y + ps.oy) - safe_clamp(obj.y, -1e6, 1e6, 0.0)
                local tz = (ps.z + ps.oz) - safe_clamp(obj.z, -1e6, 1e6, 0.0)
                obj.ox = cox + (tx - cox) * w_pos
                obj.oy = coy + (ty - coy) * w_pos
                obj.oz = coz + (tz - coz) * w_pos
            else
                obj.ox = cox + (ps.ox - cox) * w_pos
                obj.oy = coy + (ps.oy - coy) * w_pos
                obj.oz = coz + (ps.oz - coz) * w_pos
            end
            obj.cx = safe_clamp(obj.cx, -1e6, 1e6, 0.0) + (ps.cx - safe_clamp(obj.cx, -1e6, 1e6, 0.0)) * w_pos
            obj.cy = safe_clamp(obj.cy, -1e6, 1e6, 0.0) + (ps.cy - safe_clamp(obj.cy, -1e6, 1e6, 0.0)) * w_pos
            obj.cz = safe_clamp(obj.cz, -1e6, 1e6, 0.0) + (ps.cz - safe_clamp(obj.cz, -1e6, 1e6, 0.0)) * w_pos
        end
        if w_rot > 1e-4 then
            local crx = safe_clamp(obj.rx, -1e5, 1e5, 0.0)
            local cry = safe_clamp(obj.ry, -1e5, 1e5, 0.0)
            local crz = safe_clamp(obj.rz, -1e5, 1e5, 0.0)
            obj.rx = crx + (ps.rx - crx) * w_rot
            obj.ry = cry + (ps.ry - cry) * w_rot
            obj.rz = crz + (ps.rz - crz) * w_rot
        end
        if w_scl > 1e-4 then
            local czm = safe_clamp(obj.zoom, 0.001, 100.0, 1.0)
            obj.zoom = math_max(0.001, czm + (ps.zoom - czm) * w_scl)
            if raw_type(obj.sx) == "number" then obj.sx = math_max(0.001, obj.sx + (ps.sx - obj.sx) * w_scl) end
            if raw_type(obj.sy) == "number" then obj.sy = math_max(0.001, obj.sy + (ps.sy - obj.sy) * w_scl) end
            if raw_type(obj.sz) == "number" then obj.sz = math_max(0.001, obj.sz + (ps.sz - obj.sz) * w_scl) end
            if raw_type(obj.aspect) == "number" then obj.aspect = safe_clamp(obj.aspect + (ps.aspect - obj.aspect) * w_scl, -1.0, 1.0, 0.0) end
        end
        if w_alp > 1e-4 then
            local cal = saturate(safe_clamp(obj.alpha, 0.0, 1.0, 1.0))
            obj.alpha = saturate(cal + (ps.alpha - cal) * w_alp)
        end
    end
end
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
-- 15. Oklch Perceptual Color Harmony & WCAG 2.1 Contrast (B.harmony)

do
    local harmony = {}
    local str_sub = string.sub

    local function parse_hex_rgb(col)
        if raw_type(col) == "string" then
            local s = col
            if str_byte(s, 1) == 35 then -- '#'
                s = str_sub(s, 2)
            end
            local n = tonumber(s, 16)
            if n ~= nil then return B.hex_to_rgb(n) end
        end
        return B.hex_to_rgb(col)
    end

    local function oklch_to_gamut_hex(L, C, h)
        L = saturate(L)
        if not (C > 1e-9) or L <= 1e-9 or L >= 1.0 - 1e-9 then
            local sr, sg, sb = B.oklab_to_rgb(L, 0.0, 0.0)
            return B.rgb_to_hex(sr, sg, sb)
        end
        local ch, sh = math_cos(h), math_sin(h)
        local lr, lg, lb = B.oklab_to_linear_rgb(L, C * ch, C * sh)
        if lr >= -1e-6 and lr <= 1.0 + 1e-6
           and lg >= -1e-6 and lg <= 1.0 + 1e-6
           and lb >= -1e-6 and lb <= 1.0 + 1e-6 then
            local sr, sg, sb = B.linear_to_srgb(saturate(lr), saturate(lg), saturate(lb))
            return B.rgb_to_hex(sr, sg, sb)
        end
        local l3 = L * L * L
        local best_r, best_g, best_b = l3, l3, l3
        local lo, hi = 0.0, C
        for _ = 1, 12 do
            local mid = 0.5 * (lo + hi)
            local r1, g1, b1 = B.oklab_to_linear_rgb(L, mid * ch, mid * sh)
            if r1 >= 0.0 and r1 <= 1.0 and g1 >= 0.0 and g1 <= 1.0 and b1 >= 0.0 and b1 <= 1.0 then
                lo = mid
                best_r, best_g, best_b = r1, g1, b1
            else
                hi = mid
            end
        end
        local sr, sg, sb = B.linear_to_srgb(saturate(best_r), saturate(best_g), saturate(best_b))
        return B.rgb_to_hex(sr, sg, sb)
    end

    local function shift_hue(L, C, h, deg)
        local nh = (h + deg * DEG2RAD) % TWO_PI
        if nh < 0.0 then nh = nh + TWO_PI end
        return oklch_to_gamut_hex(L, C, nh)
    end

    function harmony.complement(hex)
        local r, g, b = parse_hex_rgb(hex)
        local L, C, h = B.rgb_to_oklch(r, g, b)
        return shift_hue(L, C, h, 180.0)
    end

    function harmony.triad(hex)
        local r, g, b = parse_hex_rgb(hex)
        local L, C, h = B.rgb_to_oklch(r, g, b)
        return B.rgb_to_hex(r, g, b), shift_hue(L, C, h, 120.0), shift_hue(L, C, h, 240.0)
    end

    function harmony.analogous(hex, deg)
        local d = safe_num(deg, 30.0)
        local r, g, b = parse_hex_rgb(hex)
        local L, C, h = B.rgb_to_oklch(r, g, b)
        return shift_hue(L, C, h, -d), B.rgb_to_hex(r, g, b), shift_hue(L, C, h, d)
    end

    function harmony.split_complement(hex, deg)
        local d = safe_num(deg, 30.0)
        local r, g, b = parse_hex_rgb(hex)
        local L, C, h = B.rgb_to_oklch(r, g, b)
        return B.rgb_to_hex(r, g, b), shift_hue(L, C, h, 180.0 - d), shift_hue(L, C, h, 180.0 + d)
    end

    function harmony.tetrad(hex)
        local r, g, b = parse_hex_rgb(hex)
        local L, C, h = B.rgb_to_oklch(r, g, b)
        return B.rgb_to_hex(r, g, b), shift_hue(L, C, h, 90.0), shift_hue(L, C, h, 180.0), shift_hue(L, C, h, 270.0)
    end

    function harmony.relative_luminance(hex)
        local r, g, b = parse_hex_rgb(hex)
        local lr, lg, lb = B.srgb_to_linear(saturate(r), saturate(g), saturate(b))
        return 0.2126 * lr + 0.7152 * lg + 0.0722 * lb
    end

    function harmony.contrast_ratio(c1, c2)
        local l1 = harmony.relative_luminance(c1)
        local l2 = harmony.relative_luminance(c2)
        if l1 < l2 then l1, l2 = l2, l1 end
        return (l1 + 0.05) / (l2 + 0.05)
    end

    function harmony.best_text_color(bg_hex, light_hex, dark_hex)
        local lt = (light_hex ~= nil) and light_hex or 0xffffff
        local dk = (dark_hex ~= nil) and dark_hex or 0x000000
        local cr_l = harmony.contrast_ratio(bg_hex, lt)
        local cr_d = harmony.contrast_ratio(bg_hex, dk)
        if cr_l >= cr_d then
            return lt, cr_l
        end
        return dk, cr_d
    end

    B.harmony = harmony
end

-- ============================================================================
-- 16. LuaJIT 2.1 UTF-8 Safe CJK String Toolkit (B.utf8)

do
    local u8 = {}
    local str_char = string.char
    local str_sub = string.sub
    local _char_buf = {}

    local function next_byte_pos(s, pos, n)
        local b1 = str_byte(s, pos)
        if not b1 then return pos + 1 end
        if b1 < 0x80 then return pos + 1 end
        if b1 >= 0xC2 and b1 <= 0xDF and pos + 1 <= n then
            local b2 = str_byte(s, pos + 1)
            if b2 >= 0x80 and b2 <= 0xBF then return pos + 2 end
        elseif b1 >= 0xE0 and b1 <= 0xEF and pos + 2 <= n then
            local b2, b3 = str_byte(s, pos + 1, pos + 2)
            if b2 >= 0x80 and b2 <= 0xBF and b3 >= 0x80 and b3 <= 0xBF then
                local cp = (b1 - 0xE0) * 4096 + (b2 - 0x80) * 64 + (b3 - 0x80)
                if cp >= 0x800 and (cp < 0xD800 or cp > 0xDFFF) then return pos + 3 end
            end
        elseif b1 >= 0xF0 and b1 <= 0xF4 and pos + 3 <= n then
            local b2, b3, b4 = str_byte(s, pos + 1, pos + 3)
            if b2 >= 0x80 and b2 <= 0xBF and b3 >= 0x80 and b3 <= 0xBF and b4 >= 0x80 and b4 <= 0xBF then
                local cp = (b1 - 0xF0) * 262144 + (b2 - 0x80) * 4096 + (b3 - 0x80) * 64 + (b4 - 0x80)
                if cp >= 0x10000 and cp <= 0x10FFFF then return pos + 4 end
            end
        end
        return pos + 1
    end

    function u8.codepoint(s, byte_pos)
        if raw_type(s) ~= "string" then return nil, 1 end
        local n = #s
        local pos = math_floor(safe_num(byte_pos, 1))
        if pos < 0 then pos = n + pos + 1 end
        if pos < 1 or pos > n then return nil, pos end
        local b1 = str_byte(s, pos)
        if b1 < 0x80 then return b1, pos + 1 end
        if b1 >= 0xC2 and b1 <= 0xDF and pos + 1 <= n then
            local b2 = str_byte(s, pos + 1)
            if b2 >= 0x80 and b2 <= 0xBF then
                return (b1 - 0xC0) * 64 + (b2 - 0x80), pos + 2
            end
        elseif b1 >= 0xE0 and b1 <= 0xEF and pos + 2 <= n then
            local b2, b3 = str_byte(s, pos + 1, pos + 2)
            if b2 >= 0x80 and b2 <= 0xBF and b3 >= 0x80 and b3 <= 0xBF then
                local cp = (b1 - 0xE0) * 4096 + (b2 - 0x80) * 64 + (b3 - 0x80)
                if cp >= 0x800 and (cp < 0xD800 or cp > 0xDFFF) then
                    return cp, pos + 3
                end
            end
        elseif b1 >= 0xF0 and b1 <= 0xF4 and pos + 3 <= n then
            local b2, b3, b4 = str_byte(s, pos + 1, pos + 3)
            if b2 >= 0x80 and b2 <= 0xBF and b3 >= 0x80 and b3 <= 0xBF and b4 >= 0x80 and b4 <= 0xBF then
                local cp = (b1 - 0xF0) * 262144 + (b2 - 0x80) * 4096 + (b3 - 0x80) * 64 + (b4 - 0x80)
                if cp >= 0x10000 and cp <= 0x10FFFF then
                    return cp, pos + 4
                end
            end
        end
        return 0xFFFD, pos + 1
    end

    function u8.len(s)
        if raw_type(s) ~= "string" then return 0 end
        local n, pos, count = #s, 1, 0
        while pos <= n do
            pos = next_byte_pos(s, pos, n)
            count = count + 1
        end
        return count
    end

    local function encode_cp(cp)
        cp = math_floor(safe_num(cp, -1))
        if cp < 0 or cp > 0x10FFFF or (cp >= 0xD800 and cp <= 0xDFFF) then
            return ""
        end
        if cp < 0x80 then
            return str_char(cp)
        elseif cp < 0x800 then
            local b1 = 0xC0 + math_floor(cp / 64)
            local b2 = 0x80 + (cp % 64)
            return str_char(b1, b2)
        elseif cp < 0x10000 then
            local b1 = 0xE0 + math_floor(cp / 4096)
            local b2 = 0x80 + (math_floor(cp / 64) % 64)
            local b3 = 0x80 + (cp % 64)
            return str_char(b1, b2, b3)
        else
            local b1 = 0xF0 + math_floor(cp / 262144)
            local b2 = 0x80 + (math_floor(cp / 4096) % 64)
            local b3 = 0x80 + (math_floor(cp / 64) % 64)
            local b4 = 0x80 + (cp % 64)
            return str_char(b1, b2, b3, b4)
        end
    end

    function u8.char(...)
        local n = select("#", ...)
        if n == 0 then return "" end
        if n == 1 then return encode_cp((...)) end
        for i = 1, n do
            _char_buf[i] = encode_cp(select(i, ...))
        end
        return tbl_concat(_char_buf, "", 1, n)
    end

    function u8.chars(s)
        if raw_type(s) ~= "string" then return {} end
        local n, pos, k = #s, 1, 0
        local out = tnew and tnew(n, 0) or {}
        while pos <= n do
            local nxt = next_byte_pos(s, pos, n)
            k = k + 1
            out[k] = str_sub(s, pos, nxt - 1)
            pos = nxt
        end
        return out
    end

    function u8.sub(s, i, j)
        if raw_type(s) ~= "string" then return "" end
        local n = #s
        if n == 0 then return "" end
        local si = math_floor(safe_num(i, 1))
        local sj = (j == nil) and -1 or math_floor(safe_num(j, -1))
        if si < 0 or sj < 0 then
            local clen = u8.len(s)
            if si < 0 then si = clen + si + 1 end
            if sj < 0 then sj = clen + sj + 1 end
        end
        if si < 1 then si = 1 end
        if sj < si then return "" end
        local pos, ci = 1, 1
        local sb, eb = nil, nil
        while pos <= n do
            if ci == si then sb = pos end
            local nxt = next_byte_pos(s, pos, n)
            if ci == sj then
                eb = nxt - 1
                break
            end
            pos = nxt
            ci = ci + 1
        end
        if sb == nil then return "" end
        return str_sub(s, sb, eb or n)
    end

    function u8.is_cjk(cp)
        if raw_type(cp) == "string" then
            cp = u8.codepoint(cp, 1)
        end
        if not is_finite(cp) then return false end
        local c = math_floor(cp)
        return (c >= 0x4E00 and c <= 0x9FFF)
            or (c >= 0x3400 and c <= 0x4DBF)
            or (c >= 0x3040 and c <= 0x309F)
            or (c >= 0x30A0 and c <= 0x30FF)
            or (c >= 0x31F0 and c <= 0x31FF)
            or (c >= 0x3000 and c <= 0x303F)
            or (c >= 0xF900 and c <= 0xFAFF)
            or (c >= 0xFF00 and c <= 0xFFEF)
            or (c >= 0x20000 and c <= 0x323AF)
    end

    B.utf8 = u8
end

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

-- ============================================================================
-- 18. 2D Robust Polygon Geometry (B.poly)

do
    local poly = {}
    local EPS = 1e-9
    local SNAP_EPS = 1e-7

    local function read_point(pts, i, mode)
        if mode == 1 then
            local p = pts[i]
            return safe_num(p[1], 0.0), safe_num(p[2], 0.0)
        elseif mode == 2 then
            local p = pts[i]
            return safe_num(p.x, 0.0), safe_num(p.y, 0.0)
        else
            return safe_num(pts[2 * i - 1], 0.0), safe_num(pts[2 * i], 0.0)
        end
    end

    local function detect_poly_mode(pts)
        if raw_type(pts) ~= "table" then return 0, 0 end
        local n = #pts
        if n == 0 then return 0, 0 end
        local first = pts[1]
        if raw_type(first) == "table" then
            if raw_type(first[1]) == "table" then return -1, n end -- multi-polygon list
            if first[1] ~= nil then return 1, n end
            if first.x ~= nil then return 2, n end
            return 0, 0
        elseif raw_type(first) == "number" then
            return 3, math_floor(n * 0.5)
        end
        return 0, 0
    end

    local function signed_area_single(pts, mode, n)
        if n < 3 then return 0.0 end
        local x0, y0 = read_point(pts, n, mode)
        local a2 = 0.0
        for i = 1, n do
            local x1, y1 = read_point(pts, i, mode)
            a2 = a2 + (x0 * y1 - x1 * y0)
            x0, y0 = x1, y1
        end
        return a2 * 0.5
    end

    function poly.area(pts)
        local mode, n = detect_poly_mode(pts)
        if mode == 0 then return 0.0 end
        if mode == -1 then
            local total = 0.0
            for k = 1, n do
                local cm, cn = detect_poly_mode(pts[k])
                if cm > 0 then total = total + signed_area_single(pts[k], cm, cn) end
            end
            return total
        end
        return signed_area_single(pts, mode, n)
    end

    function poly.is_ccw(pts)
        return poly.area(pts) > 0.0
    end

    local function to_clean_ring(pts, force_ccw)
        local mode, n = detect_poly_mode(pts)
        if mode <= 0 or n < 3 then return {} end
        local out, m = {}, 0
        for i = 1, n do
            local x, y = read_point(pts, i, mode)
            if m == 0 or math_abs(x - out[m][1]) > EPS or math_abs(y - out[m][2]) > EPS then
                m = m + 1
                out[m] = { x, y }
            end
        end
        while m > 1 and math_abs(out[m][1] - out[1][1]) <= EPS and math_abs(out[m][2] - out[1][2]) <= EPS do
            out[m] = nil
            m = m - 1
        end
        if m < 3 then return {} end
        if force_ccw and signed_area_single(out, 1, m) < 0.0 then
            local lo, hi = 1, m
            while lo < hi do
                out[lo], out[hi] = out[hi], out[lo]
                lo = lo + 1
                hi = hi - 1
            end
        end
        return out
    end

    local function simplify_ring(ring)
        local n = #ring
        if n < 3 then return {} end
        local out = ring
        local changed = true
        while changed and #out >= 3 do
            changed = false
            local nxt, m = {}, 0
            local cn = #out
            for i = 1, cn do
                local p0 = out[(i == 1) and cn or (i - 1)]
                local p1 = out[i]
                local p2 = out[(i == cn) and 1 or (i + 1)]
                local dx1, dy1 = p1[1] - p0[1], p1[2] - p0[2]
                local dx2, dy2 = p2[1] - p1[1], p2[2] - p1[2]
                local l1 = math_sqrt(dx1 * dx1 + dy1 * dy1)
                local l2 = math_sqrt(dx2 * dx2 + dy2 * dy2)
                local drop = false
                if l1 <= EPS or l2 <= EPS then
                    drop = true
                else
                    local cr = math_abs(B.orient2d(p0[1], p0[2], p1[1], p1[2], p2[1], p2[2]))
                    if cr <= EPS * (l1 + l2) and (dx1 * dx2 + dy1 * dy2) >= -EPS * l1 * l2 then
                        drop = true
                    end
                end
                if drop then
                    changed = true
                else
                    m = m + 1
                    nxt[m] = p1
                end
            end
            out = nxt
        end
        if #out < 3 then return {} end
        return out
    end

    function poly.clip_convex(subject, clip)
        local subj = to_clean_ring(subject, false)
        local clp = to_clean_ring(clip, true)
        if #subj < 3 or #clp < 3 then return {} end
        local cur = subj
        local cn = #clp
        for i = 1, cn do
            local a = clp[i]
            local b = clp[(i < cn) and (i + 1) or 1]
            local ax, ay, bx, by = a[1], a[2], b[1], b[2]
            local nxt, m = {}, 0
            local sn = #cur
            if sn == 0 then return {} end
            local px, py = cur[sn][1], cur[sn][2]
            local dp = B.orient2d(ax, ay, bx, by, px, py)
            for j = 1, sn do
                local qx, qy = cur[j][1], cur[j][2]
                local dq = B.orient2d(ax, ay, bx, by, qx, qy)
                if dq >= -EPS then
                    if dp < -EPS then
                        local den = dp - dq
                        local t = (math_abs(den) > 1e-18) and saturate(dp / den) or 0.0
                        m = m + 1
                        nxt[m] = { px + (qx - px) * t, py + (qy - py) * t }
                    end
                    m = m + 1
                    nxt[m] = { qx, qy }
                elseif dp >= -EPS then
                    local den = dp - dq
                    local t = (math_abs(den) > 1e-18) and saturate(dp / den) or 0.0
                    m = m + 1
                    nxt[m] = { px + (qx - px) * t, py + (qy - py) * t }
                end
                px, py, dp = qx, qy, dq
            end
            cur = nxt
            if #cur < 3 then return {} end
        end
        return simplify_ring(cur)
    end

    -- Exact winding number using Shewchuk orient2d (works for arbitrary simple concave polygons)
    local function winding_number(px, py, ring)
        local wn = 0
        local n = #ring
        local ax, ay = ring[n][1], ring[n][2]
        for i = 1, n do
            local bx, by = ring[i][1], ring[i][2]
            if ay <= py then
                if by > py then
                    if B.orient2d(ax, ay, bx, by, px, py) > 0.0 then
                        wn = wn + 1
                    end
                end
            else
                if by <= py then
                    if B.orient2d(ax, ay, bx, by, px, py) < 0.0 then
                        wn = wn - 1
                    end
                end
            end
            ax, ay = bx, by
        end
        return wn
    end

    local function ring_bbox(ring)
        local minx, miny = ring[1][1], ring[1][2]
        local maxx, maxy = minx, miny
        for i = 2, #ring do
            local x, y = ring[i][1], ring[i][2]
            if x < minx then minx = x end
            if x > maxx then maxx = x end
            if y < miny then miny = y end
            if y > maxy then maxy = y end
        end
        return minx, miny, maxx, maxy
    end

    local function clone_ring(ring)
        local out = {}
        for i = 1, #ring do out[i] = { ring[i][1], ring[i][2] } end
        return out
    end

    local function cmp_area_desc(a, b)
        return signed_area_single(a, 1, #a) > signed_area_single(b, 1, #b)
    end

    function poly.boolean_op(polyA, polyB, op, fill_rule)
        local mode_op = (op == "union") and 1
            or ((op == "intersect" or op == "intersection") and 2)
            or ((op == "diff" or op == "difference" or op == "subtract") and 3)
            or ((op == "xor") and 4)
            or 0
        if mode_op == 0 then return {} end

        local nat = B.core()
        if nat and raw_type(nat.poly2d_boolean) == "function" then
            local ok, res = pcall(nat.poly2d_boolean, polyA, polyB, op, fill_rule or "nonzero")
            if ok and raw_type(res) == "table" then return res end
        end

        local A = simplify_ring(to_clean_ring(polyA, true))
        local B_ring = simplify_ring(to_clean_ring(polyB, true))
        local a_valid = (#A >= 3 and math_abs(signed_area_single(A, 1, #A)) > EPS)
        local b_valid = (#B_ring >= 3 and math_abs(signed_area_single(B_ring, 1, #B_ring)) > EPS)
        if not a_valid and not b_valid then return {} end
        if not a_valid then
            return (mode_op == 1 or mode_op == 4) and { clone_ring(B_ring) } or {}
        end
        if not b_valid then
            return (mode_op == 2) and {} or { clone_ring(A) }
        end

        local minAx, minAy, maxAx, maxAy = ring_bbox(A)
        local minBx, minBy, maxBx, maxBy = ring_bbox(B_ring)
        if maxAx < minBx - SNAP_EPS or maxBx < minAx - SNAP_EPS
           or maxAy < minBy - SNAP_EPS or maxBy < minAy - SNAP_EPS then
            if mode_op == 2 then return {} end
            if mode_op == 3 then return { clone_ring(A) } end
            return { clone_ring(A), clone_ring(B_ring) }
        end

        local nA, nB = #A, #B_ring
        local splitsA, splitsB = {}, {}
        for i = 1, nA do splitsA[i] = { 0.0, 1.0 } end
        for j = 1, nB do splitsB[j] = { 0.0, 1.0 } end

        -- Step 1: Collect all edge-edge intersections & collinear overlaps via Shewchuk orient2d
        for i = 1, nA do
            local p1 = A[i]
            local p2 = A[(i < nA) and (i + 1) or 1]
            local p1x, p1y, p2x, p2y = p1[1], p1[2], p2[1], p2[2]
            local dAx, dAy = p2x - p1x, p2y - p1y
            local lenA2 = dAx * dAx + dAy * dAy
            local minexA, maxexA = min_safe(p1x, p2x) - SNAP_EPS, max_safe(p1x, p2x) + SNAP_EPS
            local mineyA, maxeyA = min_safe(p1y, p2y) - SNAP_EPS, max_safe(p1y, p2y) + SNAP_EPS
            local tolA = EPS * (math_abs(dAx) + math_abs(dAy) + 1.0)
            local sA = splitsA[i]
            for j = 1, nB do
                local q1 = B_ring[j]
                local q2 = B_ring[(j < nB) and (j + 1) or 1]
                local q1x, q1y, q2x, q2y = q1[1], q1[2], q2[1], q2[2]
                if max_safe(q1x, q2x) >= minexA and min_safe(q1x, q2x) <= maxexA
                   and max_safe(q1y, q2y) >= mineyA and min_safe(q1y, q2y) <= maxeyA then
                    local dBx, dBy = q2x - q1x, q2y - q1y
                    local lenB2 = dBx * dBx + dBy * dBy
                    local o1 = B.orient2d(p1x, p1y, p2x, p2y, q1x, q1y)
                    local o2 = B.orient2d(p1x, p1y, p2x, p2y, q2x, q2y)
                    local o3 = B.orient2d(q1x, q1y, q2x, q2y, p1x, p1y)
                    local o4 = B.orient2d(q1x, q1y, q2x, q2y, p2x, p2y)
                    local sB = splitsB[j]
                    if math_abs(o1) <= tolA and math_abs(o2) <= tolA then
                        -- Collinear segments: split each at the other's interior endpoints
                        if lenA2 > 1e-18 then
                            local t1 = ((q1x - p1x) * dAx + (q1y - p1y) * dAy) / lenA2
                            local t2 = ((q2x - p1x) * dAx + (q2y - p1y) * dAy) / lenA2
                            if t1 > EPS and t1 < 1.0 - EPS then sA[#sA + 1] = t1 end
                            if t2 > EPS and t2 < 1.0 - EPS then sA[#sA + 1] = t2 end
                        end
                        if lenB2 > 1e-18 then
                            local u1 = ((p1x - q1x) * dBx + (p1y - q1y) * dBy) / lenB2
                            local u2 = ((p2x - q1x) * dBx + (p2y - q1y) * dBy) / lenB2
                            if u1 > EPS and u1 < 1.0 - EPS then sB[#sB + 1] = u1 end
                            if u2 > EPS and u2 < 1.0 - EPS then sB[#sB + 1] = u2 end
                        end
                    else
                        local tolB = EPS * (math_abs(dBx) + math_abs(dBy) + 1.0)
                        local straddleA = (o1 * o2 <= tolA * tolA)
                        local straddleB = (o3 * o4 <= tolB * tolB)
                        if straddleA and straddleB then
                            local denom = dAx * dBy - dAy * dBx
                            if math_abs(denom) > 1e-15 then
                                local rx, ry = q1x - p1x, q1y - p1y
                                local t = (rx * dBy - ry * dBx) / denom
                                local u = (rx * dAy - ry * dAx) / denom
                                if t >= -EPS and t <= 1.0 + EPS and u >= -EPS and u <= 1.0 + EPS then
                                    if t > EPS and t < 1.0 - EPS then sA[#sA + 1] = t end
                                    if u > EPS and u < 1.0 - EPS then sB[#sB + 1] = u end
                                end
                            end
                        end
                    end
                end
            end
        end

        -- Step 2: Canonical vertex interning & elementary sub-segment generation
        local vx, vy, vcount = {}, {}, 0
        local function intern_vertex(x, y)
            for k = 1, vcount do
                if math_abs(vx[k] - x) <= SNAP_EPS and math_abs(vy[k] - y) <= SNAP_EPS then
                    return k
                end
            end
            vcount = vcount + 1
            vx[vcount], vy[vcount] = x, y
            return vcount
        end

        local function build_subsegments(ring, splits)
            local segs, sn = {}, 0
            local rn = #ring
            for i = 1, rn do
                local p1 = ring[i]
                local p2 = ring[(i < rn) and (i + 1) or 1]
                local p1x, p1y, dx, dy = p1[1], p1[2], p2[1] - p1[1], p2[2] - p1[2]
                local ts = splits[i]
                tbl_sort(ts)
                local prev_t = ts[1]
                local prev_v = intern_vertex(p1x + dx * prev_t, p1y + dy * prev_t)
                for k = 2, #ts do
                    local cur_t = ts[k]
                    if cur_t - prev_t > EPS then
                        local cur_v = intern_vertex(p1x + dx * cur_t, p1y + dy * cur_t)
                        if cur_v ~= prev_v then
                            sn = sn + 1
                            segs[sn] = { prev_v, cur_v }
                            prev_v = cur_v
                        end
                        prev_t = cur_t
                    end
                end
            end
            return segs
        end

        local segsA = build_subsegments(A, splitsA)
        local segsB = build_subsegments(B_ring, splitsB)

        local VSTRIDE = vcount + 1
        local mapA, mapB = {}, {}
        for i = 1, #segsA do
            local e = segsA[i]
            mapA[e[1] * VSTRIDE + e[2]] = true
        end
        for i = 1, #segsB do
            local e = segsB[i]
            mapB[e[1] * VSTRIDE + e[2]] = true
        end

        -- Step 3: Classify directed sub-segments by topological coincidence + winding number
        local kept_u, kept_v, kn = {}, {}, 0
        local function add_edge(u, v)
            kn = kn + 1
            kept_u[kn] = u
            kept_v[kn] = v
        end

        for i = 1, #segsA do
            local u, v = segsA[i][1], segsA[i][2]
            local same = mapB[u * VSTRIDE + v]
            local opp  = mapB[v * VSTRIDE + u]
            if same then
                if mode_op == 1 or mode_op == 2 then add_edge(u, v) end
            elseif opp then
                if mode_op == 3 or mode_op == 4 then add_edge(u, v) end
            else
                local mx, my = 0.5 * (vx[u] + vx[v]), 0.5 * (vy[u] + vy[v])
                local inside_b = (winding_number(mx, my, B_ring) ~= 0)
                if mode_op == 1 then
                    if not inside_b then add_edge(u, v) end
                elseif mode_op == 2 then
                    if inside_b then add_edge(u, v) end
                elseif mode_op == 3 then
                    if not inside_b then add_edge(u, v) end
                else -- xor
                    if inside_b then add_edge(v, u) else add_edge(u, v) end
                end
            end
        end

        for i = 1, #segsB do
            local u, v = segsB[i][1], segsB[i][2]
            if not mapA[u * VSTRIDE + v] and not mapA[v * VSTRIDE + u] then
                local mx, my = 0.5 * (vx[u] + vx[v]), 0.5 * (vy[u] + vy[v])
                local inside_a = (winding_number(mx, my, A) ~= 0)
                if mode_op == 1 then
                    if not inside_a then add_edge(u, v) end
                elseif mode_op == 2 then
                    if inside_a then add_edge(u, v) end
                elseif mode_op == 3 then
                    if inside_a then add_edge(v, u) end -- reversed: interior of A\B lies to the left
                else -- xor
                    if inside_a then add_edge(v, u) else add_edge(u, v) end
                end
            end
        end

        if kn < 3 then return {} end

        -- Step 4: Trace closed polygons with smallest-CW-turn resolution at shared vertices
        local out_adj = {}
        local used = {}
        for i = 1, kn do
            local u = kept_u[i]
            local list = out_adj[u]
            if not list then list = {}; out_adj[u] = list end
            list[#list + 1] = i
        end

        local results, rn = {}, 0
        for start_e = 1, kn do
            if not used[start_e] then
                local loop_pts, ln = {}, 0
                local cur_e = start_e
                local start_u = kept_u[start_e]
                local guard = 0
                while cur_e ~= nil and not used[cur_e] and guard <= kn do
                    guard = guard + 1
                    used[cur_e] = true
                    local u, v = kept_u[cur_e], kept_v[cur_e]
                    ln = ln + 1
                    loop_pts[ln] = { vx[u], vy[u] }
                    if v == start_u then
                        break
                    end
                    local cands = out_adj[v]
                    if not cands then cur_e = nil; break end
                    local next_e = nil
                    local unused_count = 0
                    for k = 1, #cands do
                        if not used[cands[k]] then
                            unused_count = unused_count + 1
                            next_e = cands[k]
                        end
                    end
                    if unused_count > 1 then
                        local in_ang = math_atan2(vy[u] - vy[v], vx[u] - vx[v])
                        local best_e, best_cw = nil, math_huge
                        for k = 1, #cands do
                            local ce = cands[k]
                            if not used[ce] then
                                local w = kept_v[ce]
                                local out_ang = math_atan2(vy[w] - vy[v], vx[w] - vx[v])
                                local cw = (in_ang - out_ang) % TWO_PI
                                if cw <= 1e-12 then cw = TWO_PI end
                                if cw < best_cw then
                                    best_cw = cw
                                    best_e = ce
                                end
                            end
                        end
                        next_e = best_e
                    end
                    cur_e = next_e
                end
                if ln >= 3 then
                    local clean = simplify_ring(loop_pts)
                    if #clean >= 3 and math_abs(signed_area_single(clean, 1, #clean)) > EPS then
                        rn = rn + 1
                        results[rn] = clean
                    end
                end
            end
        end

        if rn > 1 then tbl_sort(results, cmp_area_desc) end
        return results
    end

    function poly.offset(pts, dist, miter_limit, join_type)
        local nat = B.core()
        if nat and raw_type(nat.poly2d_offset) == "function" then
            local ok, res = pcall(nat.poly2d_offset, pts, safe_num(dist, 0.0),
                safe_num(miter_limit, 2.0), join_type or "miter")
            if ok and raw_type(res) == "table" then return res end
        end
        local ring = simplify_ring(to_clean_ring(pts, false))
        local n = #ring
        if n < 3 then return {} end
        local d = safe_num(dist, 0.0)
        if math_abs(d) <= 1e-12 then return clone_ring(ring) end
        local mlim = max_safe(safe_num(miter_limit, 2.0), 1.0)
        local orig_area = signed_area_single(ring, 1, n)
        if math_abs(orig_area) <= 1e-12 then return {} end
        local s = (orig_area > 0.0) and 1.0 or -1.0 -- +1 for CCW, -1 for CW

        -- Precompute edge unit tangents and outward unit normals
        local tx, ty, nx, ny = {}, {}, {}, {}
        for i = 1, n do
            local p1 = ring[i]
            local p2 = ring[(i < n) and (i + 1) or 1]
            local dx, dy = p2[1] - p1[1], p2[2] - p1[2]
            local len = math_sqrt(dx * dx + dy * dy)
            if len > 1e-15 then
                local inv = 1.0 / len
                tx[i], ty[i] = dx * inv, dy * inv
                nx[i], ny[i] = s * dy * inv, -s * dx * inv
            else
                tx[i], ty[i], nx[i], ny[i] = 1.0, 0.0, 0.0, -s
            end
        end

        local abs_d = math_abs(d)
        local dir = (d >= 0.0) and 1.0 or -1.0
        local min_denom = 2.0 / (mlim * mlim)
        local bevel_delta = abs_d * math_sqrt(max_safe(0.0, mlim * mlim - 1.0)) * dir
        local out, m = {}, 0
        local first_idx, last_idx = {}, {}

        for i = 1, n do
            local prev = (i == 1) and n or (i - 1)
            local px, py = ring[i][1], ring[i][2]
            local n1x, n1y = nx[prev], ny[prev]
            local n2x, n2y = nx[i], ny[i]
            local cos_a = clamp(n1x * n2x + n1y * n2y, -1.0, 1.0)
            local denom = 1.0 + cos_a
            local cross_n = n1x * n2y - n1y * n2x
            local is_outer = (s * cross_n * d > 0.0)
            first_idx[i] = m + 1

            if denom >= min_denom and denom > 1e-12 then
                local k = d / denom
                m = m + 1
                out[m] = { px + (n1x + n2x) * k, py + (n1y + n2y) * k }
            elseif is_outer then
                -- Miter exceeds miter_limit on outer corner: exact bevel clamped to miter_limit * |d|
                local q1x, q1y = px + n1x * d, py + n1y * d
                local q2x, q2y = px + n2x * d, py + n2y * d
                if math_abs(bevel_delta) > EPS and denom > 1e-12 then
                    local t1x, t1y = tx[prev], ty[prev]
                    local t2x, t2y = tx[i], ty[i]
                    local c1x, c1y = q1x + t1x * bevel_delta, q1y + t1y * bevel_delta
                    local c2x, c2y = q2x - t2x * bevel_delta, q2y - t2y * bevel_delta
                    m = m + 1; out[m] = { c1x, c1y }
                    if math_abs(c1x - c2x) > EPS or math_abs(c1y - c2y) > EPS then
                        m = m + 1; out[m] = { c2x, c2y }
                    end
                else
                    m = m + 1; out[m] = { q1x, q1y }
                    if math_abs(q1x - q2x) > EPS or math_abs(q1y - q2y) > EPS then
                        m = m + 1; out[m] = { q2x, q2y }
                    end
                end
            else
                -- Inner sharp corner: clamp bisector length safely
                local bx, by = n1x + n2x, n1y + n2y
                local blen = math_sqrt(bx * bx + by * by)
                if blen > 1e-12 then
                    local scale = (d >= 0.0 and 1.0 or -1.0) * min_safe(abs_d * mlim, abs_d / max_safe(blen * 0.5, 1e-12)) / blen
                    m = m + 1
                    out[m] = { px + bx * scale, py + by * scale }
                else
                    m = m + 1
                    out[m] = { px + n1x * d, py + n1y * d }
                end
            end
            last_idx[i] = m
        end

        if d < 0.0 then
            local fwd_edges = 0
            for i = 1, n do
                local ni = (i < n) and (i + 1) or 1
                local p1, p2 = out[last_idx[i]], out[first_idx[ni]]
                if ((p2[1] - p1[1]) * tx[i] + (p2[2] - p1[2]) * ty[i]) > EPS then
                    fwd_edges = fwd_edges + 1
                end
            end
            if fwd_edges == 0 then return {} end
        end

        out = simplify_ring(out)
        if #out < 3 then return {} end
        local new_area = signed_area_single(out, 1, #out)
        if d < 0.0 and (orig_area * new_area <= 0.0 or math_abs(new_area) <= EPS) then
            return {}
        end
        return out
    end

    -- Iterative Ramer-Douglas-Peucker polyline/polygon simplification
    function poly.simplify_rdp(pts, eps, closed)
        local nat = B.core()
        if nat and raw_type(nat.poly2d_simplify_rdp) == "function" then
            local ok, res = pcall(nat.poly2d_simplify_rdp, pts, safe_num(eps, 1.0), closed and true or false)
            if ok and raw_type(res) == "table" then return res end
        end
        local mode, n = detect_poly_mode(pts)
        if mode <= 0 or n == 0 then return {} end
        local tol = max_safe(safe_num(eps, 1.0), 0.0)
        local tol2 = tol * tol
        local px, py = {}, {}
        for i = 1, n do px[i], py[i] = read_point(pts, i, mode) end
        if n <= 2 then
            local out = {}
            for i = 1, n do out[i] = { px[i], py[i] } end
            return out
        end
        if closed then
            px[n + 1], py[n + 1] = px[1], py[1]
            n = n + 1
        end
        local keep = {}
        keep[1] = true; keep[n] = true
        local st_a, st_b, sp = { 1 }, { n }, 1
        while sp > 0 do
            local ia, ib = st_a[sp], st_b[sp]
            sp = sp - 1
            if ib - ia > 1 then
                local ax, ay, bx, by = px[ia], py[ia], px[ib], py[ib]
                local dx, dy = bx - ax, by - ay
                local l2 = dx * dx + dy * dy
                local best_d2, best_i = -1.0, ia
                for i = ia + 1, ib - 1 do
                    local d2
                    if l2 > 1e-18 then
                        local t = clamp(((px[i] - ax) * dx + (py[i] - ay) * dy) / l2, 0.0, 1.0)
                        local ex, ey = px[i] - (ax + dx * t), py[i] - (ay + dy * t)
                        d2 = ex * ex + ey * ey
                    else
                        local ex, ey = px[i] - ax, py[i] - ay
                        d2 = ex * ex + ey * ey
                    end
                    if d2 > best_d2 then best_d2 = d2; best_i = i end
                end
                if best_d2 > tol2 then
                    keep[best_i] = true
                    sp = sp + 1; st_a[sp] = ia;     st_b[sp] = best_i
                    sp = sp + 1; st_a[sp] = best_i; st_b[sp] = ib
                end
            end
        end
        local out, m = {}, 0
        local last_i = closed and (n - 1) or n
        for i = 1, last_i do
            if keep[i] then m = m + 1; out[m] = { px[i], py[i] } end
        end
        return out
    end

    -- Andrew's Monotone Chain O(N log N) exact 2D Convex Hull (CCW)
    function poly.convex_hull(pts)
        local nat = B.core()
        if nat and raw_type(nat.poly2d_convex_hull) == "function" then
            local ok, res = pcall(nat.poly2d_convex_hull, pts)
            if ok and raw_type(res) == "table" then return res end
        end
        local mode, n = detect_poly_mode(pts)
        if mode <= 0 or n == 0 then return {} end
        local arr = {}
        for i = 1, n do
            local x, y = read_point(pts, i, mode)
            arr[i] = { x, y }
        end
        if n <= 2 then return arr end
        tbl_sort(arr, function(a, b)
            if a[1] ~= b[1] then return a[1] < b[1] end
            return a[2] < b[2]
        end)
        local lo, ln = {}, 0
        for i = 1, n do
            local p = arr[i]
            while ln >= 2 and B.orient2d(lo[ln-1][1], lo[ln-1][2], lo[ln][1], lo[ln][2], p[1], p[2]) <= 0.0 do
                lo[ln] = nil; ln = ln - 1
            end
            ln = ln + 1; lo[ln] = p
        end
        local hi, hn = {}, 0
        for i = n, 1, -1 do
            local p = arr[i]
            while hn >= 2 and B.orient2d(hi[hn-1][1], hi[hn-1][2], hi[hn][1], hi[hn][2], p[1], p[2]) <= 0.0 do
                hi[hn] = nil; hn = hn - 1
            end
            hn = hn + 1; hi[hn] = p
        end
        local out, m = {}, 0
        for i = 1, ln - 1 do m = m + 1; out[m] = lo[i] end
        for i = 1, hn - 1 do m = m + 1; out[m] = hi[i] end
        if m == 0 and ln >= 1 then out[1] = lo[1] end
        return out
    end

    -- Exact Half-Plane Clipped Voronoi Cells (bounded by convex polygon or rect {x,y,w,h})
    function poly.clipped_voronoi(sites, bounds_poly)
        local nat = B.core()
        if nat and raw_type(nat.poly2d_clipped_voronoi) == "function" then
            local ok, res = pcall(nat.poly2d_clipped_voronoi, sites, bounds_poly)
            if ok and raw_type(res) == "table" then return res end
        end
        local smode, sn = detect_poly_mode(sites)
        if smode <= 0 or sn == 0 then return {} end
        local sx, sy = {}, {}
        local minx, miny, maxx, maxy = math_huge, math_huge, -math_huge, -math_huge
        for i = 1, sn do
            local x, y = read_point(sites, i, smode)
            sx[i], sy[i] = x, y
            if x < minx then minx = x end; if x > maxx then maxx = x end
            if y < miny then miny = y end; if y > maxy then maxy = y end
        end
        local base_ring
        if raw_type(bounds_poly) == "table" and bounds_poly.w ~= nil and bounds_poly.h ~= nil then
            local bx, by = safe_num(bounds_poly.x, 0.0), safe_num(bounds_poly.y, 0.0)
            local bw, bh = max_safe(safe_num(bounds_poly.w, 1.0), 1e-6), max_safe(safe_num(bounds_poly.h, 1.0), 1e-6)
            base_ring = { { bx, by }, { bx + bw, by }, { bx + bw, by + bh }, { bx, by + bh } }
        elseif raw_type(bounds_poly) == "table" and #bounds_poly >= 3 then
            base_ring = to_clean_ring(bounds_poly, true)
        else
            local pad = max_safe(maxx - minx, maxy - miny, 1.0) * 0.25
            base_ring = {
                { minx - pad, miny - pad }, { maxx + pad, miny - pad },
                { maxx + pad, maxy + pad }, { minx - pad, maxy + pad }
            }
        end
        local cells = {}
        for i = 1, sn do
            local cell = clone_ring(base_ring)
            local ix, iy = sx[i], sy[i]
            for j = 1, sn do
                if i ~= j and #cell >= 3 then
                    local dx, dy = sx[j] - ix, sy[j] - iy
                    local d2 = dx * dx + dy * dy
                    if d2 > 1e-18 then
                        local mx, my = 0.5 * (ix + sx[j]), 0.5 * (iy + sy[j])
                        -- Half-plane keeping points closer to i: left of directed line (mx,my) -> (mx+dy, my-dx)
                        cell = B.clip_polygon_halfplane(cell, mx, my, mx + dy, my - dx)
                    end
                end
            end
            cells[i] = cell
        end
        return cells
    end

    -- Straight-Skeleton Inset (delegates to native core; clean inward miter/bevel fallback)
    function poly.straight_skeleton_inset(pts, dist)
        local d = math_abs(safe_num(dist, 0.0))
        local nat = B.core()
        if nat and raw_type(nat.poly2d_straight_skeleton_inset) == "function" then
            local ok, res = pcall(nat.poly2d_straight_skeleton_inset, pts, d)
            if ok and raw_type(res) == "table" then return res end
        end
        local res = poly.offset(pts, -d, 4.0)
        if #res >= 3 then return { res } end
        return {}
    end

    -- Constrained Delaunay Triangulation with Holes (delegates to native core; Earcut fallback)
    function poly.cdt_triangulate(outer, holes, constraints)
        local nat = B.core()
        if nat and raw_type(nat.poly2d_cdt_triangulate) == "function" then
            local ok, res = pcall(nat.poly2d_cdt_triangulate, outer, holes, constraints)
            if ok and raw_type(res) == "table" then return res end
        end
        local omode, on = detect_poly_mode(outer)
        if omode <= 0 or on < 3 then return {} end
        local flat, fn = {}, 0
        for i = 1, on do
            local x, y = read_point(outer, i, omode)
            fn = fn + 2; flat[fn - 1] = x; flat[fn] = y
        end
        local hole_idx = nil
        if raw_type(holes) == "table" and #holes > 0 then
            hole_idx = {}
            for k = 1, #holes do
                local hm, hn = detect_poly_mode(holes[k])
                if hm > 0 and hn >= 3 then
                    hole_idx[#hole_idx + 1] = math_floor(fn * 0.5)
                    for i = 1, hn do
                        local x, y = read_point(holes[k], i, hm)
                        fn = fn + 2; flat[fn - 1] = x; flat[fn] = y
                    end
                end
            end
        end
        return B.earcut(flat, hole_idx, 2)
    end

    -- Optimal 2D Polygon Morph Alignment (equal arc-length resample + cyclic L2 rotation alignment)
    function poly.morph_match(polyA, polyB, n_samples)
        local N = math_floor(clamp(safe_num(n_samples, 64), 3, 2048))
        local nat = B.core()
        if nat and raw_type(nat.poly2d_morph_match) == "function" then
            local ok, rA, rB = pcall(nat.poly2d_morph_match, polyA, polyB, N)
            if ok and raw_type(rA) == "table" then
                if raw_type(rB) == "table" then return rA, rB end
                if rA.a and rA.b then return rA.a, rA.b end
                return rA
            end
        end
        local function resample_ring(ring, count)
            local r = to_clean_ring(ring, true)
            local m = #r
            if m < 3 then return {} end
            local cum = { [0] = 0.0 }
            local tot = 0.0
            for i = 1, m do
                local nxt = (i < m) and (i + 1) or 1
                local dx, dy = r[nxt][1] - r[i][1], r[nxt][2] - r[i][2]
                tot = tot + math_sqrt(dx * dx + dy * dy)
                cum[i] = tot
            end
            if tot <= 1e-12 then return {} end
            local out = {}
            local seg = 1
            for k = 0, count - 1 do
                local s = (k / count) * tot
                while seg < m and cum[seg] < s do seg = seg + 1 end
                local s0, s1 = cum[seg - 1], cum[seg]
                local frac = (s1 > s0 + 1e-12) and ((s - s0) / (s1 - s0)) or 0.0
                local p0 = r[seg]
                local p1 = r[(seg < m) and (seg + 1) or 1]
                out[k + 1] = { p0[1] + (p1[1] - p0[1]) * frac, p0[2] + (p1[2] - p0[2]) * frac }
            end
            return out
        end
        local rA = resample_ring(polyA, N)
        local rB = resample_ring(polyB, N)
        if #rA ~= N or #rB ~= N then return rA, rB end
        local best_shift, best_cost = 0, math_huge
        for sh = 0, N - 1 do
            local cost = 0.0
            for i = 1, N do
                local j = ((i - 1 + sh) % N) + 1
                local dx, dy = rA[i][1] - rB[j][1], rA[i][2] - rB[j][2]
                cost = cost + dx * dx + dy * dy
            end
            if cost < best_cost then best_cost = cost; best_shift = sh end
        end
        local alignedB = {}
        for i = 1, N do
            local j = ((i - 1 + best_shift) % N) + 1
            alignedB[i] = rB[j]
        end
        return rA, alignedB
    end

    B.poly = poly
end

-- ============================================================================
-- 19. First-Class 2D Math: B.vec2, B.mat2d, B.mat3, B.aabb2, B.obb2, B.rect

do
    local rawget_fn = rawget
    local rawset_fn = rawset

    -- 19.1 B.vec2 (Supports both zero-GC scalar args AND table/object vec2)
    local vec2 = {}
    local vec2_mt = {}

    local function v2_new(x, y)
        return setmt({ safe_num(x, 0.0), safe_num(y, 0.0) }, vec2_mt)
    end
    vec2.new = v2_new

    local function v2_xy(v)
        local x = rawget_fn(v, 1)
        if x ~= nil then return x, rawget_fn(v, 2) or 0.0 end
        return v.x or 0.0, v.y or 0.0
    end

    local function v2_ret(x, y, out)
        if out ~= nil then
            rawset_fn(out, 1, x); rawset_fn(out, 2, y)
            return out
        end
        return v2_new(x, y)
    end

    function vec2.add(ax, ay, bx, by)
        if raw_type(ax) == "table" then
            local x1, y1 = v2_xy(ax)
            local x2, y2 = v2_xy(ay)
            return v2_ret(x1 + x2, y1 + y2, bx)
        end
        return ax + bx, ay + by
    end

    function vec2.sub(ax, ay, bx, by)
        if raw_type(ax) == "table" then
            local x1, y1 = v2_xy(ax)
            local x2, y2 = v2_xy(ay)
            return v2_ret(x1 - x2, y1 - y2, bx)
        end
        return ax - bx, ay - by
    end

    function vec2.mul(ax, ay, bx, by)
        if raw_type(ax) == "table" then
            local x1, y1 = v2_xy(ax)
            if raw_type(ay) == "table" then
                local x2, y2 = v2_xy(ay)
                return v2_ret(x1 * x2, y1 * y2, bx)
            end
            return v2_ret(x1 * ay, y1 * ay, bx)
        end
        if by == nil then return ax * bx, ay * bx end
        return ax * bx, ay * by
    end

    function vec2.scale(ax, ay, s)
        if raw_type(ax) == "table" then
            local x1, y1 = v2_xy(ax)
            return v2_ret(x1 * ay, y1 * ay, s)
        end
        return ax * s, ay * s
    end

    function vec2.div(ax, ay, bx, by)
        if raw_type(ax) == "table" then
            local x1, y1 = v2_xy(ax)
            if raw_type(ay) == "table" then
                local x2, y2 = v2_xy(ay)
                return v2_ret(fast_div(x1, x2, 0.0), fast_div(y1, y2, 0.0), bx)
            end
            local inv = fast_div(1.0, ay, 0.0)
            return v2_ret(x1 * inv, y1 * inv, bx)
        end
        if by == nil then
            local inv = fast_div(1.0, bx, 0.0)
            return ax * inv, ay * inv
        end
        return fast_div(ax, bx, 0.0), fast_div(ay, by, 0.0)
    end

    function vec2.dot(ax, ay, bx, by)
        if raw_type(ax) == "table" then
            local x1, y1 = v2_xy(ax); local x2, y2 = v2_xy(ay)
            return x1 * x2 + y1 * y2
        end
        return ax * bx + ay * by
    end

    function vec2.cross(ax, ay, bx, by)
        if raw_type(ax) == "table" then
            local x1, y1 = v2_xy(ax); local x2, y2 = v2_xy(ay)
            return x1 * y2 - y1 * x2
        end
        return ax * by - ay * bx
    end

    function vec2.len2(ax, ay)
        if raw_type(ax) == "table" then
            local x1, y1 = v2_xy(ax); return x1 * x1 + y1 * y1
        end
        return ax * ax + ay * ay
    end

    function vec2.len(ax, ay)
        local l2
        if raw_type(ax) == "table" then
            local x1, y1 = v2_xy(ax); l2 = x1 * x1 + y1 * y1
        else
            l2 = ax * ax + ay * ay
        end
        return (l2 > 0.0) and math_sqrt(l2) or 0.0
    end

    function vec2.norm(ax, ay)
        if raw_type(ax) == "table" then
            local x1, y1 = v2_xy(ax)
            local l2 = x1 * x1 + y1 * y1
            if not (l2 > 1e-30) then return v2_ret(0.0, 0.0, ay) end
            local inv = 1.0 / math_sqrt(l2)
            return v2_ret(x1 * inv, y1 * inv, ay)
        end
        local l2 = ax * ax + ay * ay
        if not (l2 > 1e-30) then return 0.0, 0.0 end
        local inv = 1.0 / math_sqrt(l2)
        return ax * inv, ay * inv
    end

    function vec2.perp(ax, ay)
        if raw_type(ax) == "table" then
            local x1, y1 = v2_xy(ax); return v2_ret(-y1, x1, ay)
        end
        return -ay, ax
    end

    function vec2.rot(ax, ay, rad)
        if raw_type(ax) == "table" then
            local x1, y1 = v2_xy(ax)
            local c, s = math_cos(ay), math_sin(ay)
            return v2_ret(x1 * c - y1 * s, x1 * s + y1 * c, rad)
        end
        local c, s = math_cos(rad), math_sin(rad)
        return ax * c - ay * s, ax * s + ay * c
    end

    function vec2.angle(ax, ay)
        if raw_type(ax) == "table" then
            local x1, y1 = v2_xy(ax); return math_atan2(y1, x1)
        end
        return math_atan2(ay, ax)
    end

    function vec2.angle_between(ax, ay, bx, by)
        if raw_type(ax) == "table" then
            local x1, y1 = v2_xy(ax); local x2, y2 = v2_xy(ay)
            return math_atan2(x1 * y2 - y1 * x2, x1 * x2 + y1 * y2)
        end
        return math_atan2(ax * by - ay * bx, ax * bx + ay * by)
    end

    function vec2.lerp(ax, ay, bx, by, t)
        if raw_type(ax) == "table" then
            local x1, y1 = v2_xy(ax); local x2, y2 = v2_xy(ay)
            local tt = safe_num(bx, 0.0)
            return v2_ret(x1 + (x2 - x1) * tt, y1 + (y2 - y1) * tt, by)
        end
        return ax + (bx - ax) * t, ay + (by - ay) * t
    end

    function vec2.slerp(ax, ay, bx, by, t)
        local is_tbl = (raw_type(ax) == "table")
        local x1, y1, x2, y2, tt, out
        if is_tbl then
            x1, y1 = v2_xy(ax); x2, y2 = v2_xy(ay); tt = safe_num(bx, 0.0); out = by
        else
            x1, y1, x2, y2, tt = ax, ay, bx, by, t
        end
        local l1 = math_sqrt(x1 * x1 + y1 * y1)
        local l2 = math_sqrt(x2 * x2 + y2 * y2)
        local rx, ry
        if l1 <= 1e-15 or l2 <= 1e-15 then
            rx, ry = x1 + (x2 - x1) * tt, y1 + (y2 - y1) * tt
        else
            local ux1, uy1 = x1 / l1, y1 / l1
            local ux2, uy2 = x2 / l2, y2 / l2
            local theta = math_atan2(ux1 * uy2 - uy1 * ux2, ux1 * ux2 + uy1 * uy2) * tt
            local c, s = math_cos(theta), math_sin(theta)
            local lr = l1 + (l2 - l1) * tt
            rx, ry = (ux1 * c - uy1 * s) * lr, (ux1 * s + uy1 * c) * lr
        end
        if is_tbl then return v2_ret(rx, ry, out) end
        return rx, ry
    end

    function vec2.clamp_len(ax, ay, max_len)
        if raw_type(ax) == "table" then
            local x1, y1 = v2_xy(ax)
            local ml = max_safe(safe_num(ay, 0.0), 0.0)
            local l2 = x1 * x1 + y1 * y1
            if l2 > ml * ml and l2 > 1e-30 then
                local sc = ml / math_sqrt(l2)
                return v2_ret(x1 * sc, y1 * sc, max_len)
            end
            return v2_ret(x1, y1, max_len)
        end
        local ml = max_safe(max_len, 0.0)
        local l2 = ax * ax + ay * ay
        if l2 > ml * ml and l2 > 1e-30 then
            local sc = ml / math_sqrt(l2)
            return ax * sc, ay * sc
        end
        return ax, ay
    end

    function vec2.reflect(ix, iy, nx, ny)
        if raw_type(ix) == "table" then
            local x1, y1 = v2_xy(ix); local x2, y2 = v2_xy(iy)
            local d2 = 2.0 * (x1 * x2 + y1 * y2)
            return v2_ret(x1 - d2 * x2, y1 - d2 * y2, nx)
        end
        local d2 = 2.0 * (ix * nx + iy * ny)
        return ix - d2 * nx, iy - d2 * ny
    end

    function vec2.project(ax, ay, bx, by)
        if raw_type(ax) == "table" then
            local x1, y1 = v2_xy(ax); local x2, y2 = v2_xy(ay)
            local d2 = x2 * x2 + y2 * y2
            if not (d2 > 1e-30) then return v2_ret(0.0, 0.0, bx) end
            local sc = (x1 * x2 + y1 * y2) / d2
            return v2_ret(x2 * sc, y2 * sc, bx)
        end
        local d2 = bx * bx + by * by
        if not (d2 > 1e-30) then return 0.0, 0.0 end
        local sc = (ax * bx + ay * by) / d2
        return bx * sc, by * sc
    end

    function vec2.dist2(ax, ay, bx, by)
        if raw_type(ax) == "table" then
            local x1, y1 = v2_xy(ax); local x2, y2 = v2_xy(ay)
            local dx, dy = x2 - x1, y2 - y1
            return dx * dx + dy * dy
        end
        local dx, dy = bx - ax, by - ay
        return dx * dx + dy * dy
    end

    function vec2.dist(ax, ay, bx, by)
        local d2 = vec2.dist2(ax, ay, bx, by)
        return (d2 > 0.0) and math_sqrt(d2) or 0.0
    end

    function vec2.min(ax, ay, bx, by)
        if raw_type(ax) == "table" then
            local x1, y1 = v2_xy(ax); local x2, y2 = v2_xy(ay)
            return v2_ret(min_safe(x1, x2), min_safe(y1, y2), bx)
        end
        return min_safe(ax, bx), min_safe(ay, by)
    end

    function vec2.max(ax, ay, bx, by)
        if raw_type(ax) == "table" then
            local x1, y1 = v2_xy(ax); local x2, y2 = v2_xy(ay)
            return v2_ret(max_safe(x1, x2), max_safe(y1, y2), bx)
        end
        return max_safe(ax, bx), max_safe(ay, by)
    end

    function vec2.abs(ax, ay)
        if raw_type(ax) == "table" then
            local x1, y1 = v2_xy(ax); return v2_ret(math_abs(x1), math_abs(y1), ay)
        end
        return math_abs(ax), math_abs(ay)
    end

    function vec2.floor(ax, ay)
        if raw_type(ax) == "table" then
            local x1, y1 = v2_xy(ax); return v2_ret(math_floor(x1), math_floor(y1), ay)
        end
        return math_floor(ax), math_floor(ay)
    end

    vec2_mt.__index = function(t, k)
        if k == "x" then return rawget_fn(t, 1) end
        if k == "y" then return rawget_fn(t, 2) end
        return vec2[k]
    end
    vec2_mt.__newindex = function(t, k, v)
        if k == "x" then rawset_fn(t, 1, v); return end
        if k == "y" then rawset_fn(t, 2, v); return end
        rawset_fn(t, k, v)
    end
    vec2_mt.__add = function(a, b) return vec2.add(a, b) end
    vec2_mt.__sub = function(a, b) return vec2.sub(a, b) end
    vec2_mt.__mul = function(a, b)
        if raw_type(a) == "number" then return vec2.scale(b, a) end
        return vec2.mul(a, b)
    end
    vec2_mt.__div = function(a, b) return vec2.div(a, b) end
    vec2_mt.__unm = function(a) local x1, y1 = v2_xy(a); return v2_new(-x1, -y1) end
    vec2_mt.__eq  = function(a, b) local x1, y1 = v2_xy(a); local x2, y2 = v2_xy(b); return x1 == x2 and y1 == y2 end
    vec2_mt.__tostring = function(a) local x1, y1 = v2_xy(a); return str_format("vec2(%.6g, %.6g)", x1, y1) end

    B.vec2 = vec2
end

do
    -- 19.2 B.mat2d (2x3 Affine Matrix {a,b,c,d,tx,ty} & Zero-GC Transform Stack)
    local mat2d = {}

    local function m2_set(o, a, b, c, d, tx, ty)
        if o ~= nil then
            o.a, o.b, o.c, o.d, o.tx, o.ty = a, b, c, d, tx, ty
            return o
        end
        return { a = a, b = b, c = c, d = d, tx = tx, ty = ty }
    end

    function mat2d.identity(out)
        return m2_set(out, 1.0, 0.0, 0.0, 1.0, 0.0, 0.0)
    end

    function mat2d.translate(tx, ty, out)
        return m2_set(out, 1.0, 0.0, 0.0, 1.0, safe_num(tx, 0.0), safe_num(ty, 0.0))
    end

    function mat2d.rotate(rad, out)
        local r = safe_num(rad, 0.0)
        local c, s = math_cos(r), math_sin(r)
        return m2_set(out, c, s, -s, c, 0.0, 0.0)
    end

    function mat2d.scale(sx, sy, out)
        local x = safe_num(sx, 1.0)
        local y = (sy ~= nil) and safe_num(sy, x) or x
        return m2_set(out, x, 0.0, 0.0, y, 0.0, 0.0)
    end

    function mat2d.skew(kx, ky, out)
        local tx = math_tan(clamp(safe_num(kx, 0.0), -1.55, 1.55))
        local ty = math_tan(clamp(safe_num(ky, 0.0), -1.55, 1.55))
        return m2_set(out, 1.0, ty, tx, 1.0, 0.0, 0.0)
    end

    function mat2d.mul(m1, m2, out)
        local a1, b1, c1, d1, tx1, ty1 = m1.a, m1.b, m1.c, m1.d, m1.tx, m1.ty
        local a2, b2, c2, d2, tx2, ty2 = m2.a, m2.b, m2.c, m2.d, m2.tx, m2.ty
        return m2_set(out,
            a1 * a2 + c1 * b2,
            b1 * a2 + d1 * b2,
            a1 * c2 + c1 * d2,
            b1 * c2 + d1 * d2,
            a1 * tx2 + c1 * ty2 + tx1,
            b1 * tx2 + d1 * ty2 + ty1)
    end

    function mat2d.det(m)
        return m.a * m.d - m.b * m.c
    end

    function mat2d.invert(m, out)
        local a, b, c, d, tx, ty = m.a, m.b, m.c, m.d, m.tx, m.ty
        local det = a * d - b * c
        if math_abs(det) < 1e-18 then return nil end
        local inv = 1.0 / det
        local ia, ib, ic, id = d * inv, -b * inv, -c * inv, a * inv
        return m2_set(out, ia, ib, ic, id, -(ia * tx + ic * ty), -(ib * tx + id * ty))
    end

    function mat2d.transform_pt(m, x, y)
        return m.a * x + m.c * y + m.tx, m.b * x + m.d * y + m.ty
    end

    function mat2d.transform_vec(m, x, y)
        return m.a * x + m.c * y, m.b * x + m.d * y
    end

    function mat2d.transform_poly(m, pts, out)
        if raw_type(pts) ~= "table" or #pts == 0 then return out or {} end
        local res = out or {}
        local a, b, c, d, tx, ty = m.a, m.b, m.c, m.d, m.tx, m.ty
        if raw_type(pts[1]) == "table" then
            for i = 1, #pts do
                local p = pts[i]
                local x, y = p[1] or p.x or 0.0, p[2] or p.y or 0.0
                local nx, ny = a * x + c * y + tx, b * x + d * y + ty
                if res[i] then res[i][1] = nx; res[i][2] = ny else res[i] = { nx, ny } end
            end
        else
            local n = math_floor(#pts * 0.5)
            for i = 1, n do
                local x, y = pts[2 * i - 1], pts[2 * i]
                res[2 * i - 1] = a * x + c * y + tx
                res[2 * i]     = b * x + d * y + ty
            end
        end
        return res
    end

    -- Exact QR decomposition into {tx, ty, rot, sx, sy, skew} matching compose()
    function mat2d.decompose(m)
        local a, b, c, d = m.a, m.b, m.c, m.d
        local sx = math_sqrt(a * a + b * b)
        local rot, sy, skew
        if sx > 1e-12 then
            rot = math_atan2(b, a)
            local r1x, r1y = a / sx, b / sx
            local r2x, r2y = -r1y, r1x
            sy = r2x * c + r2y * d
            local sh = r1x * c + r1y * d
            skew = (math_abs(sy) > 1e-12) and (sh / sy) or 0.0
        else
            sy = math_sqrt(c * c + d * d)
            rot = (sy > 1e-12) and math_atan2(-c, d) or 0.0
            skew = 0.0
        end
        return { tx = m.tx, ty = m.ty, rot = rot, sx = sx, sy = sy, skew = skew }
    end

    -- Compose M = T(tx,ty) * R(rot) * SkewX(skew) * S(sx,sy)
    function mat2d.compose(tx, ty, rot, sx, sy, skew, out)
        if raw_type(tx) == "table" then
            local t = tx
            out = ty
            tx, ty, rot, sx, sy, skew = t.tx, t.ty, t.rot, t.sx, t.sy, t.skew
        end
        local x = safe_num(tx, 0.0)
        local y = safe_num(ty, 0.0)
        local r = safe_num(rot, 0.0)
        local scx = (sx ~= nil) and safe_num(sx, 1.0) or 1.0
        local scy = (sy ~= nil) and safe_num(sy, scx) or scx
        local sk = safe_num(skew, 0.0)
        local cr, sr = math_cos(r), math_sin(r)
        local ksy = sk * scy
        return m2_set(out,
            cr * scx,
            sr * scx,
            cr * ksy - sr * scy,
            sr * ksy + cr * scy,
            x, y)
    end

    local Stack = {}
    Stack.__index = Stack

    function mat2d.stack()
        local slots = { { a = 1.0, b = 0.0, c = 0.0, d = 1.0, tx = 0.0, ty = 0.0 } }
        return setmt({ _slots = slots, _top = 1 }, Stack)
    end

    function Stack:depth() return self._top end
    function Stack:current() return self._slots[self._top] end
    function Stack:reset()
        self._top = 1
        m2_set(self._slots[1], 1.0, 0.0, 0.0, 1.0, 0.0, 0.0)
        return self
    end
    function Stack:push()
        local top = self._top
        local cur = self._slots[top]
        local nxt = self._slots[top + 1]
        if nxt then
            m2_set(nxt, cur.a, cur.b, cur.c, cur.d, cur.tx, cur.ty)
        else
            self._slots[top + 1] = { a = cur.a, b = cur.b, c = cur.c, d = cur.d, tx = cur.tx, ty = cur.ty }
        end
        self._top = top + 1
        return self
    end
    function Stack:pop()
        if self._top > 1 then self._top = self._top - 1 end
        return self
    end
    function Stack:concat(m)
        local cur = self._slots[self._top]
        mat2d.mul(cur, m, cur)
        return self
    end
    function Stack:translate(tx, ty)
        local cur = self._slots[self._top]
        local x, y = safe_num(tx, 0.0), safe_num(ty, 0.0)
        cur.tx = cur.a * x + cur.c * y + cur.tx
        cur.ty = cur.b * x + cur.d * y + cur.ty
        return self
    end
    function Stack:rotate(rad)
        local cur = self._slots[self._top]
        local c, s = math_cos(safe_num(rad, 0.0)), math_sin(safe_num(rad, 0.0))
        local a, b, cc, d = cur.a, cur.b, cur.c, cur.d
        cur.a = a * c + cc * s
        cur.b = b * c + d * s
        cur.c = -a * s + cc * c
        cur.d = -b * s + d * c
        return self
    end
    function Stack:scale(sx, sy)
        local cur = self._slots[self._top]
        local x = safe_num(sx, 1.0)
        local y = (sy ~= nil) and safe_num(sy, x) or x
        cur.a = cur.a * x; cur.b = cur.b * x
        cur.c = cur.c * y; cur.d = cur.d * y
        return self
    end
    function Stack:skew(kx, ky)
        local cur = self._slots[self._top]
        local tx = math_tan(clamp(safe_num(kx, 0.0), -1.55, 1.55))
        local ty = math_tan(clamp(safe_num(ky, 0.0), -1.55, 1.55))
        local a, b, c, d = cur.a, cur.b, cur.c, cur.d
        cur.a = a + c * ty; cur.b = b + d * ty
        cur.c = a * tx + c; cur.d = b * tx + d
        return self
    end
    function Stack:transform_pt(x, y)
        local cur = self._slots[self._top]
        return cur.a * x + cur.c * y + cur.tx, cur.b * x + cur.d * y + cur.ty
    end
    function Stack:transform_vec(x, y)
        local cur = self._slots[self._top]
        return cur.a * x + cur.c * y, cur.b * x + cur.d * y
    end

    B.mat2d = mat2d

    -- 19.3 B.mat3 (Public 3x3 Homography Matrix API)
    local mat3 = {}

    function mat3.identity(out)
        local o = out or {}
        o[1], o[2], o[3] = 1.0, 0.0, 0.0
        o[4], o[5], o[6] = 0.0, 1.0, 0.0
        o[7], o[8], o[9] = 0.0, 0.0, 1.0
        return o
    end

    function mat3.mul(A, B_, out)
        local a1,a2,a3, a4,a5,a6, a7,a8,a9 = A[1],A[2],A[3], A[4],A[5],A[6], A[7],A[8],A[9]
        local b1,b2,b3, b4,b5,b6, b7,b8,b9 = B_[1],B_[2],B_[3], B_[4],B_[5],B_[6], B_[7],B_[8],B_[9]
        local o = out or {}
        o[1] = a1*b1 + a2*b4 + a3*b7; o[2] = a1*b2 + a2*b5 + a3*b8; o[3] = a1*b3 + a2*b6 + a3*b9
        o[4] = a4*b1 + a5*b4 + a6*b7; o[5] = a4*b2 + a5*b5 + a6*b8; o[6] = a4*b3 + a5*b6 + a6*b9
        o[7] = a7*b1 + a8*b4 + a9*b7; o[8] = a7*b2 + a8*b5 + a9*b8; o[9] = a7*b3 + a8*b6 + a9*b9
        return o
    end

    function mat3.det(H)
        local a,b,c, d,e,f, g,h,i = H[1],H[2],H[3], H[4],H[5],H[6], H[7],H[8],H[9]
        return a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g)
    end

    function mat3.invert(H, out)
        local a,b,c, d,e,f, g,h,i = H[1],H[2],H[3], H[4],H[5],H[6], H[7],H[8],H[9]
        local c11,c12,c13 = e*i - f*h, -(d*i - f*g), d*h - e*g
        local c21,c22,c23 = -(b*i - c*h), a*i - c*g, -(a*h - b*g)
        local c31,c32,c33 = b*f - c*e, -(a*f - c*d), a*e - b*d
        local det = a * c11 + b * c12 + c * c13
        if math_abs(det) < 1e-18 then return nil end
        local inv = 1.0 / det
        local o = out or {}
        o[1], o[2], o[3] = c11 * inv, c21 * inv, c31 * inv
        o[4], o[5], o[6] = c12 * inv, c22 * inv, c32 * inv
        o[7], o[8], o[9] = c13 * inv, c23 * inv, c33 * inv
        return o
    end

    function mat3.from_mat2d(m, out)
        local o = out or {}
        o[1], o[2], o[3] = m.a, m.c, m.tx
        o[4], o[5], o[6] = m.b, m.d, m.ty
        o[7], o[8], o[9] = 0.0, 0.0, 1.0
        return o
    end

    local function read_quad4(q)
        if raw_type(q[1]) == "table" then
            return q[1][1] or q[1].x, q[1][2] or q[1].y,
                   q[2][1] or q[2].x, q[2][2] or q[2].y,
                   q[3][1] or q[3].x, q[3][2] or q[3].y,
                   q[4][1] or q[4].x, q[4][2] or q[4].y
        end
        return q[1], q[2], q[3], q[4], q[5], q[6], q[7], q[8]
    end

    function mat3.from_quad(src, dst, ...)
        if raw_type(src) == "number" then
            return B.solve_homography_dlt(src, dst, ...)
        end
        if raw_type(src) ~= "table" then return nil, nil end
        if dst == nil then
            local d1x,d1y,d2x,d2y,d3x,d3y,d4x,d4y = read_quad4(src)
            return B.solve_homography_dlt(0,0, 1,0, 1,1, 0,1, d1x,d1y,d2x,d2y,d3x,d3y,d4x,d4y)
        end
        local s1x,s1y,s2x,s2y,s3x,s3y,s4x,s4y = read_quad4(src)
        local d1x,d1y,d2x,d2y,d3x,d3y,d4x,d4y = read_quad4(dst)
        return B.solve_homography_dlt(s1x,s1y,s2x,s2y,s3x,s3y,s4x,s4y, d1x,d1y,d2x,d2y,d3x,d3y,d4x,d4y)
    end
    mat3.dlt = mat3.from_quad

    function mat3.apply_pt(H, x, y)
        return B.homography_apply(H, x, y)
    end

    B.mat3 = mat3
end

do
    -- 19.4 B.aabb2, B.obb2, B.rect
    local aabb2 = {}
    local obb2  = {}
    local rect  = {}

    local function bb_new(minx, miny, maxx, maxy, out)
        local x0, x1 = safe_num(minx, 0.0), safe_num(maxx, 0.0)
        local y0, y1 = safe_num(miny, 0.0), safe_num(maxy, 0.0)
        if x0 > x1 then x0, x1 = x1, x0 end
        if y0 > y1 then y0, y1 = y1, y0 end
        if out then out.minx, out.miny, out.maxx, out.maxy = x0, y0, x1, y1; return out end
        return { minx = x0, miny = y0, maxx = x1, maxy = y1 }
    end
    aabb2.new = bb_new

    function aabb2.from_pts(pts, out)
        if raw_type(pts) ~= "table" or #pts == 0 then return bb_new(0.0, 0.0, 0.0, 0.0, out) end
        local minx, miny, maxx, maxy = math_huge, math_huge, -math_huge, -math_huge
        if raw_type(pts[1]) == "table" then
            for i = 1, #pts do
                local p = pts[i]
                local x, y = safe_num(p[1] or p.x, 0.0), safe_num(p[2] or p.y, 0.0)
                if x < minx then minx = x end; if x > maxx then maxx = x end
                if y < miny then miny = y end; if y > maxy then maxy = y end
            end
        else
            local n = math_floor(#pts * 0.5)
            for i = 1, n do
                local x, y = safe_num(pts[2 * i - 1], 0.0), safe_num(pts[2 * i], 0.0)
                if x < minx then minx = x end; if x > maxx then maxx = x end
                if y < miny then miny = y end; if y > maxy then maxy = y end
            end
        end
        if minx > maxx then return bb_new(0.0, 0.0, 0.0, 0.0, out) end
        return bb_new(minx, miny, maxx, maxy, out)
    end

    function aabb2.union(a, b, out)
        return bb_new(min_safe(a.minx, b.minx), min_safe(a.miny, b.miny),
                      max_safe(a.maxx, b.maxx), max_safe(a.maxy, b.maxy), out)
    end

    function aabb2.overlaps(a, b)
        return a.minx <= b.maxx and a.maxx >= b.minx and a.miny <= b.maxy and a.maxy >= b.miny
    end

    function aabb2.intersect(a, b, out)
        local x0 = max_safe(a.minx, b.minx)
        local y0 = max_safe(a.miny, b.miny)
        local x1 = min_safe(a.maxx, b.maxx)
        local y1 = min_safe(a.maxy, b.maxy)
        if x0 > x1 or y0 > y1 then return nil end
        return bb_new(x0, y0, x1, y1, out)
    end

    function aabb2.contains_pt(a, x, y)
        return x >= a.minx and x <= a.maxx and y >= a.miny and y <= a.maxy
    end

    function aabb2.pad(a, px, py, out)
        local dx = safe_num(px, 0.0)
        local dy = (py ~= nil) and safe_num(py, dx) or dx
        return bb_new(a.minx - dx, a.miny - dy, a.maxx + dx, a.maxy + dy, out)
    end

    function aabb2.expand(a, x, y, out)
        if raw_type(x) == "table" then
            if x.minx ~= nil then return aabb2.union(a, x, y) end
            local px, py = x[1] or x.x or 0.0, x[2] or x.y or 0.0
            return bb_new(min_safe(a.minx, px), min_safe(a.miny, py),
                          max_safe(a.maxx, px), max_safe(a.maxy, py), y)
        end
        if y == nil then
            return aabb2.pad(a, x, x)
        end
        return bb_new(min_safe(a.minx, x), min_safe(a.miny, y),
                      max_safe(a.maxx, x), max_safe(a.maxy, y), out)
    end

    function aabb2.center(a)
        return 0.5 * (a.minx + a.maxx), 0.5 * (a.miny + a.maxy)
    end

    function aabb2.size(a)
        return a.maxx - a.minx, a.maxy - a.miny
    end

    -- Exact 4-axis Separating Axis Theorem (SAT) for Oriented Bounding Boxes
    function obb2.new(cx, cy, hx, hy, angle)
        return {
            cx = safe_num(cx, 0.0), cy = safe_num(cy, 0.0),
            hx = max_safe(safe_num(hx, 0.0), 0.0), hy = max_safe(safe_num(hy, 0.0), 0.0),
            angle = safe_num(angle, 0.0),
        }
    end

    function obb2.corners(o)
        local c, s = math_cos(o.angle), math_sin(o.angle)
        local ux, uy = c * o.hx, s * o.hx
        local vx, vy = -s * o.hy, c * o.hy
        local cx, cy = o.cx, o.cy
        return {
            { cx - ux - vx, cy - uy - vy },
            { cx + ux - vx, cy + uy - vy },
            { cx + ux + vx, cy + uy + vy },
            { cx - ux + vx, cy - uy + vy },
        }
    end

    function obb2.aabb(o, out)
        local c, s = math_abs(math_cos(o.angle)), math_abs(math_sin(o.angle))
        local ex = c * o.hx + s * o.hy
        local ey = s * o.hx + c * o.hy
        return bb_new(o.cx - ex, o.cy - ey, o.cx + ex, o.cy + ey, out)
    end

    function obb2.contains_pt(o, x, y)
        local dx, dy = x - o.cx, y - o.cy
        local c, s = math_cos(o.angle), math_sin(o.angle)
        local lx = dx * c + dy * s
        local ly = -dx * s + dy * c
        return math_abs(lx) <= o.hx and math_abs(ly) <= o.hy
    end

    function obb2.sat_overlap(a, b)
        local ca, sa = math_cos(a.angle), math_sin(a.angle)
        local cb, sb = math_cos(b.angle), math_sin(b.angle)
        local uax, uay, vax, vay = ca, sa, -sa, ca
        local ubx, uby, vbx, vby = cb, sb, -sb, cb
        local dx, dy = b.cx - a.cx, b.cy - a.cy
        local ahx, ahy, bhx, bhy = a.hx, a.hy, b.hx, b.hy
        local min_pen, mtv_x, mtv_y = math_huge, 0.0, 0.0

        for axis = 1, 4 do
            local lx, ly
            if axis == 1 then lx, ly = uax, uay
            elseif axis == 2 then lx, ly = vax, vay
            elseif axis == 3 then lx, ly = ubx, uby
            else lx, ly = vbx, vby end
            local proj = dx * lx + dy * ly
            local ra = ahx * math_abs(uax * lx + uay * ly) + ahy * math_abs(vax * lx + vay * ly)
            local rb = bhx * math_abs(ubx * lx + uby * ly) + bhy * math_abs(vbx * lx + vby * ly)
            local pen = (ra + rb) - math_abs(proj)
            if pen < 0.0 then return false, 0.0, 0.0, 0.0 end
            if pen < min_pen then
                min_pen = pen
                local sgn = (proj < 0.0) and -1.0 or 1.0
                mtv_x, mtv_y = lx * sgn * pen, ly * sgn * pen
            end
        end
        return true, mtv_x, mtv_y, min_pen
    end

    -- B.rect ({x, y, w, h} motion graphics & layout rectangle)
    local function rect_new(x, y, w, h, out)
        local rx, ry = safe_num(x, 0.0), safe_num(y, 0.0)
        local rw, rh = max_safe(safe_num(w, 0.0), 0.0), max_safe(safe_num(h, 0.0), 0.0)
        if out then out.x, out.y, out.w, out.h = rx, ry, rw, rh; return out end
        return { x = rx, y = ry, w = rw, h = rh }
    end
    rect.new = rect_new

    function rect.from_pts(pts, out)
        local bb = aabb2.from_pts(pts)
        return rect_new(bb.minx, bb.miny, bb.maxx - bb.minx, bb.maxy - bb.miny, out)
    end
    function rect.from_aabb(bb, out)
        return rect_new(bb.minx, bb.miny, bb.maxx - bb.minx, bb.maxy - bb.miny, out)
    end
    function rect.to_aabb(r, out)
        return bb_new(r.x, r.y, r.x + r.w, r.y + r.h, out)
    end
    function rect.union(a, b, out)
        local x0 = min_safe(a.x, b.x)
        local y0 = min_safe(a.y, b.y)
        local x1 = max_safe(a.x + a.w, b.x + b.w)
        local y1 = max_safe(a.y + a.h, b.y + b.h)
        return rect_new(x0, y0, x1 - x0, y1 - y0, out)
    end
    function rect.overlaps(a, b)
        return a.x <= b.x + b.w and a.x + a.w >= b.x and a.y <= b.y + b.h and a.y + a.h >= b.y
    end
    function rect.intersect(a, b, out)
        local x0 = max_safe(a.x, b.x)
        local y0 = max_safe(a.y, b.y)
        local x1 = min_safe(a.x + a.w, b.x + b.w)
        local y1 = min_safe(a.y + a.h, b.y + b.h)
        if x0 > x1 or y0 > y1 then return nil end
        return rect_new(x0, y0, x1 - x0, y1 - y0, out)
    end
    function rect.contains_pt(r, x, y)
        return x >= r.x and x <= r.x + r.w and y >= r.y and y <= r.y + r.h
    end
    function rect.pad(r, px, py, pr, pb, out)
        local l = safe_num(px, 0.0)
        local t = (py ~= nil) and safe_num(py, l) or l
        local ri = (pr ~= nil) and safe_num(pr, l) or l
        local bo = (pb ~= nil) and safe_num(pb, t) or t
        return rect_new(r.x - l, r.y - t, max_safe(0.0, r.w + l + ri), max_safe(0.0, r.h + t + bo), out)
    end
    function rect.inset(r, px, py, pr, pb, out)
        local l = safe_num(px, 0.0)
        local t = (py ~= nil) and safe_num(py, l) or l
        local ri = (pr ~= nil) and safe_num(pr, l) or l
        local bo = (pb ~= nil) and safe_num(pb, t) or t
        return rect_new(r.x + l, r.y + t, max_safe(0.0, r.w - l - ri), max_safe(0.0, r.h - t - bo), out)
    end
    function rect.expand(r, x, y, out)
        if y == nil then return rect.pad(r, x, x) end
        local x0 = min_safe(r.x, x); local y0 = min_safe(r.y, y)
        local x1 = max_safe(r.x + r.w, x); local y1 = max_safe(r.y + r.h, y)
        return rect_new(x0, y0, x1 - x0, y1 - y0, out)
    end
    function rect.center(r) return r.x + r.w * 0.5, r.y + r.h * 0.5 end
    function rect.size(r) return r.w, r.h end
    function rect.anchor(r, ax, ay) return r.x + r.w * safe_num(ax, 0.5), r.y + r.h * safe_num(ay, 0.5) end

    function rect.fit_aspect(container, src_w, src_h, mode)
        local cx = safe_num(container.x or container.minx, 0.0)
        local cy = safe_num(container.y or container.miny, 0.0)
        local cw = (container.w ~= nil) and safe_num(container.w, 0.0) or max_safe(0.0, safe_num(container.maxx, 0.0) - cx)
        local ch = (container.h ~= nil) and safe_num(container.h, 0.0) or max_safe(0.0, safe_num(container.maxy, 0.0) - cy)
        local sw, sh = max_safe(safe_num(src_w, 1.0), 1e-9), max_safe(safe_num(src_h, 1.0), 1e-9)
        if mode == "fill" then return rect_new(cx, cy, cw, ch) end
        local sx, sy = cw / sw, ch / sh
        local sc = (mode == "cover") and max_safe(sx, sy) or min_safe(sx, sy)
        local nw, nh = sw * sc, sh * sc
        return rect_new(cx + (cw - nw) * 0.5, cy + (ch - nh) * 0.5, nw, nh)
    end
    aabb2.fit_aspect = rect.fit_aspect

    B.aabb2 = aabb2
    B.obb2  = obb2
    B.rect  = rect
end

-- ============================================================================
-- 20. Complete 2D Quadratic & Cubic Bezier Toolkit + John Hobby Spline

do
    local bezier2 = {}
    local GL5_X = { -0.9061798459386640, -0.5384693101056831, 0.0, 0.5384693101056831, 0.9061798459386640 }
    local GL5_W = {  0.2369268850561891,  0.4786286704993665, 0.5688888888888889, 0.4786286704993665, 0.2369268850561891 }

    function bezier2.q_to_cubic(x0, y0, x1, y1, x2, y2)
        return x0, y0,
               x0 + (2.0 / 3.0) * (x1 - x0), y0 + (2.0 / 3.0) * (y1 - y0),
               x2 + (2.0 / 3.0) * (x1 - x2), y2 + (2.0 / 3.0) * (y1 - y2),
               x2, y2
    end

    local function eval2(t, x0, y0, x1, y1, x2, y2, x3, y3)
        local om = 1.0 - t
        if y3 == nil then
            local a, b, c = om * om, 2.0 * om * t, t * t
            return a * x0 + b * x1 + c * x2, a * y0 + b * y1 + c * y2
        end
        local om2, t2 = om * om, t * t
        local a, b, c, d = om2 * om, 3.0 * om2 * t, 3.0 * om * t2, t2 * t
        return a * x0 + b * x1 + c * x2 + d * x3, a * y0 + b * y1 + c * y2 + d * y3
    end
    bezier2.eval = eval2

    local function deriv2_1(t, x0, y0, x1, y1, x2, y2, x3, y3)
        local om = 1.0 - t
        if y3 == nil then
            return 2.0 * (om * (x1 - x0) + t * (x2 - x1)),
                   2.0 * (om * (y1 - y0) + t * (y2 - y1))
        end
        local k0, k1, k2 = 3.0 * om * om, 6.0 * om * t, 3.0 * t * t
        return k0 * (x1 - x0) + k1 * (x2 - x1) + k2 * (x3 - x2),
               k0 * (y1 - y0) + k1 * (y2 - y1) + k2 * (y3 - y2)
    end
    bezier2.deriv = deriv2_1

    local function deriv2_2(t, x0, y0, x1, y1, x2, y2, x3, y3)
        if y3 == nil then
            return 2.0 * (x0 - 2.0 * x1 + x2), 2.0 * (y0 - 2.0 * y1 + y2)
        end
        local om = 1.0 - t
        return 6.0 * (om * (x2 - 2.0 * x1 + x0) + t * (x3 - 2.0 * x2 + x1)),
               6.0 * (om * (y2 - 2.0 * y1 + y0) + t * (y3 - 2.0 * y2 + y1))
    end
    bezier2.deriv2 = deriv2_2

    function bezier2.tangent(t, x0, y0, x1, y1, x2, y2, x3, y3)
        local dx, dy = deriv2_1(t, x0, y0, x1, y1, x2, y2, x3, y3)
        local l2 = dx * dx + dy * dy
        if l2 <= 1e-24 then
            dx, dy = deriv2_2(t, x0, y0, x1, y1, x2, y2, x3, y3)
            l2 = dx * dx + dy * dy
            if l2 <= 1e-24 then
                local ex = (y3 == nil) and (x2 - x0) or (x3 - x0)
                local ey = (y3 == nil) and (y2 - y0) or (y3 - y0)
                l2 = ex * ex + ey * ey
                if l2 <= 1e-24 then return 1.0, 0.0 end
                local inv = 1.0 / math_sqrt(l2)
                return ex * inv, ey * inv
            end
        end
        local inv = 1.0 / math_sqrt(l2)
        return dx * inv, dy * inv
    end

    function bezier2.normal(t, x0, y0, x1, y1, x2, y2, x3, y3)
        local tx, ty = bezier2.tangent(t, x0, y0, x1, y1, x2, y2, x3, y3)
        return -ty, tx
    end

    function bezier2.curvature(t, x0, y0, x1, y1, x2, y2, x3, y3)
        local dx, dy = deriv2_1(t, x0, y0, x1, y1, x2, y2, x3, y3)
        local ddx, ddy = deriv2_2(t, x0, y0, x1, y1, x2, y2, x3, y3)
        local spd2 = dx * dx + dy * dy
        if spd2 <= 1e-24 then return 0.0 end
        return (dx * ddy - dy * ddx) / (spd2 * math_sqrt(spd2))
    end

    function bezier2.split(t, x0, y0, x1, y1, x2, y2, x3, y3)
        if y3 == nil then
            local q0x, q0y = x0 + (x1 - x0) * t, y0 + (y1 - y0) * t
            local q1x, q1y = x1 + (x2 - x1) * t, y1 + (y2 - y1) * t
            local mx,  my  = q0x + (q1x - q0x) * t, q0y + (q1y - q0y) * t
            return { x0, y0, q0x, q0y, mx, my }, { mx, my, q1x, q1y, x2, y2 }
        end
        local p01x, p01y = x0 + (x1 - x0) * t, y0 + (y1 - y0) * t
        local p12x, p12y = x1 + (x2 - x1) * t, y1 + (y2 - y1) * t
        local p23x, p23y = x2 + (x3 - x2) * t, y2 + (y3 - y2) * t
        local q01x, q01y = p01x + (p12x - p01x) * t, p01y + (p12y - p01y) * t
        local q12x, q12y = p12x + (p23x - p12x) * t, p12y + (p23y - p12y) * t
        local mx,   my   = q01x + (q12x - q01x) * t, q01y + (q12y - q01y) * t
        return { x0, y0, p01x, p01y, q01x, q01y, mx, my },
               { mx, my, q12x, q12y, p23x, p23y, x3, y3 }
    end

    local function push_quad_roots(a, b, c, out)
        if math_abs(a) < 1e-12 then
            if math_abs(b) > 1e-12 then
                local r = -c / b
                if r > 1e-9 and r < 1.0 - 1e-9 then out[#out + 1] = r end
            end
            return
        end
        local disc = b * b - 4.0 * a * c
        if disc < 0.0 then return end
        local sd = math_sqrt(disc)
        local inv2a = 0.5 / a
        local r1, r2 = (-b - sd) * inv2a, (-b + sd) * inv2a
        if r1 > 1e-9 and r1 < 1.0 - 1e-9 then out[#out + 1] = r1 end
        if disc > 1e-18 and r2 > 1e-9 and r2 < 1.0 - 1e-9 then out[#out + 1] = r2 end
    end

    function bezier2.extrema(x0, y0, x1, y1, x2, y2, x3, y3)
        local ts = {}
        if y3 == nil then
            local dx = x0 - 2.0 * x1 + x2
            if math_abs(dx) > 1e-12 then
                local r = (x0 - x1) / dx
                if r > 1e-9 and r < 1.0 - 1e-9 then ts[#ts + 1] = r end
            end
            local dy = y0 - 2.0 * y1 + y2
            if math_abs(dy) > 1e-12 then
                local r = (y0 - y1) / dy
                if r > 1e-9 and r < 1.0 - 1e-9 then ts[#ts + 1] = r end
            end
        else
            push_quad_roots(-x0 + 3.0 * x1 - 3.0 * x2 + x3, 2.0 * (x0 - 2.0 * x1 + x2), x1 - x0, ts)
            push_quad_roots(-y0 + 3.0 * y1 - 3.0 * y2 + y3, 2.0 * (y0 - 2.0 * y1 + y2), y1 - y0, ts)
        end
        if #ts > 1 then tbl_sort(ts) end
        return ts
    end

    function bezier2.tight_bbox(x0, y0, x1, y1, x2, y2, x3, y3)
        local ex = (y3 == nil) and x2 or x3
        local ey = (y3 == nil) and y2 or y3
        local minx, maxx = min_safe(x0, ex), max_safe(x0, ex)
        local miny, maxy = min_safe(y0, ey), max_safe(y0, ey)
        local ts = bezier2.extrema(x0, y0, x1, y1, x2, y2, x3, y3)
        for i = 1, #ts do
            local px, py = eval2(ts[i], x0, y0, x1, y1, x2, y2, x3, y3)
            if px < minx then minx = px end; if px > maxx then maxx = px end
            if py < miny then miny = py end; if py > maxy then maxy = py end
        end
        return minx, miny, maxx, maxy
    end

    local function speed_panel_gl5(a, b, x0, y0, x1, y1, x2, y2, x3, y3)
        local mid, half = 0.5 * (a + b), 0.5 * (b - a)
        local acc = 0.0
        for i = 1, 5 do
            local dx, dy = deriv2_1(mid + half * GL5_X[i], x0, y0, x1, y1, x2, y2, x3, y3)
            acc = acc + GL5_W[i] * math_sqrt(dx * dx + dy * dy)
        end
        return acc * half
    end

    function bezier2.length(x0, y0, x1, y1, x2, y2, x3, y3, t_end)
        local u = (t_end ~= nil) and clamp(safe_num(t_end, 1.0), 0.0, 1.0) or 1.0
        if u <= 0.0 then return 0.0 end
        local half = 0.5 * u
        return speed_panel_gl5(0.0, half, x0, y0, x1, y1, x2, y2, x3, y3)
             + speed_panel_gl5(half, u,   x0, y0, x1, y1, x2, y2, x3, y3)
    end

    function bezier2.arc_lut(x0, y0, x1, y1, x2, y2, x3, y3, n_segs)
        local segs = math_floor(clamp(safe_num(n_segs, 32), 4, 512))
        local cum = { [0] = 0.0 }
        local tot = 0.0
        for i = 1, segs do
            tot = tot + speed_panel_gl5((i - 1) / segs, i / segs, x0, y0, x1, y1, x2, y2, x3, y3)
            cum[i] = tot
        end
        local lut = { cum = cum, total = tot, segs = segs }
        function lut.t_at_s(s_norm)
            local target = saturate(safe_num(s_norm, 0.0)) * tot
            if tot <= 1e-12 then return 0.0 end
            local lo, hi = 0, segs
            while lo + 1 < hi do
                local mid = math_floor((lo + hi) * 0.5)
                if cum[mid] < target then lo = mid else hi = mid end
            end
            local span = cum[hi] - cum[lo]
            local frac = (span > 1e-12) and ((target - cum[lo]) / span) or 0.0
            return (lo + frac) / segs
        end
        function lut.eval_s(s_norm)
            return eval2(lut.t_at_s(s_norm), x0, y0, x1, y1, x2, y2, x3, y3)
        end
        return lut
    end

    function bezier2.closest_pt(px, py, x0, y0, x1, y1, x2, y2, x3, y3)
        if y3 == nil then
            -- Quadratic exact analytical via B.sdf.bezier + parametric refinement
            local best_t, best_d2 = 0.0, math_huge
            local abx, aby = x1 - x0, y1 - y0
            local bbx, bby = x0 - 2.0 * x1 + x2, y0 - 2.0 * y1 + y2
            local bb2 = bbx * bbx + bby * bby
            if bb2 <= 1e-12 then
                local acx, acy = x2 - x0, y2 - y0
                local l2 = acx * acx + acy * acy
                best_t = (l2 > 1e-18) and clamp(((px - x0) * acx + (py - y0) * acy) / l2, 0.0, 1.0) or 0.0
            else
                local dx, dy = x0 - px, y0 - py
                local kk = 1.0 / bb2
                local kx = kk * (abx * bbx + aby * bby)
                local ky = kk * (2.0 * (abx * abx + aby * aby) + (dx * bbx + dy * bby)) * INV_3
                local kz = kk * (dx * abx + dy * aby)
                local p = ky - kx * kx
                local q = kx * (2.0 * kx * kx - 3.0 * ky) + kz
                local h = q * q + 4.0 * p * p * p
                local cands = { 0.0, 1.0 }
                if h >= 0.0 then
                    local sh = math_sqrt(h)
                    cands[3] = clamp(cbrt(0.5 * (sh - q)) + cbrt(0.5 * (-sh - q)) - kx, 0.0, 1.0)
                else
                    local z = math_sqrt(-p)
                    local v = math_acos(clamp(q / (2.0 * p * z), -1.0, 1.0)) * INV_3
                    local m, n = math_cos(v), 1.7320508075688772 * math_sin(v)
                    cands[3] = clamp(( 2.0 * m) * z - kx, 0.0, 1.0)
                    cands[4] = clamp((-n - m) * z - kx, 0.0, 1.0)
                    cands[5] = clamp(( n - m) * z - kx, 0.0, 1.0)
                end
                for i = 1, #cands do
                    local cx, cy = eval2(cands[i], x0, y0, x1, y1, x2, y2)
                    local d2 = (cx - px) * (cx - px) + (cy - py) * (cy - py)
                    if d2 < best_d2 then best_d2 = d2; best_t = cands[i] end
                end
            end
            local cx, cy = eval2(best_t, x0, y0, x1, y1, x2, y2)
            return math_sqrt((cx - px) * (cx - px) + (cy - py) * (cy - py)), cx, cy, best_t
        end
        -- Cubic: 17-sample coarse scan + safeguarded Newton-Raphson from best 2 minima
        local N = 16
        local best1_t, best1_d2 = 0.0, math_huge
        local best2_t, best2_d2 = 1.0, math_huge
        for i = 0, N do
            local t = i / N
            local cx, cy = eval2(t, x0, y0, x1, y1, x2, y2, x3, y3)
            local d2 = (cx - px) * (cx - px) + (cy - py) * (cy - py)
            if d2 < best1_d2 then
                best2_t, best2_d2 = best1_t, best1_d2
                best1_t, best1_d2 = t, d2
            elseif d2 < best2_d2 then
                best2_t, best2_d2 = t, d2
            end
        end
        local function refine(t0)
            local t = t0
            for _ = 1, 8 do
                local cx, cy = eval2(t, x0, y0, x1, y1, x2, y2, x3, y3)
                local dx, dy = deriv2_1(t, x0, y0, x1, y1, x2, y2, x3, y3)
                local ddx, ddy = deriv2_2(t, x0, y0, x1, y1, x2, y2, x3, y3)
                local rx, ry = cx - px, cy - py
                local f  = rx * dx + ry * dy
                local df = dx * dx + dy * dy + rx * ddx + ry * ddy
                if math_abs(df) <= 1e-15 then break end
                local nt = clamp(t - f / df, 0.0, 1.0)
                if math_abs(nt - t) <= 1e-11 then t = nt; break end
                t = nt
            end
            local cx, cy = eval2(t, x0, y0, x1, y1, x2, y2, x3, y3)
            return t, cx, cy, (cx - px) * (cx - px) + (cy - py) * (cy - py)
        end
        local t1, c1x, c1y, d1 = refine(best1_t)
        local t2, c2x, c2y, d2 = refine(best2_t)
        local e0d2 = (x0 - px) * (x0 - px) + (y0 - py) * (y0 - py)
        local e1d2 = (x3 - px) * (x3 - px) + (y3 - py) * (y3 - py)
        local bt, bx, by, bd = t1, c1x, c1y, d1
        if d2 < bd then bt, bx, by, bd = t2, c2x, c2y, d2 end
        if e0d2 < bd then bt, bx, by, bd = 0.0, x0, y0, e0d2 end
        if e1d2 < bd then bt, bx, by, bd = 1.0, x3, y3, e1d2 end
        return math_sqrt(bd), bx, by, bt
    end

    local function to_cubic_tbl(c)
        if #c == 8 then return c end
        if #c == 6 then
            local a0,b0,a1,b1,a2,b2,a3,b3 = bezier2.q_to_cubic(c[1],c[2],c[3],c[4],c[5],c[6])
            return { a0,b0,a1,b1,a2,b2,a3,b3 }
        end
        if #c == 4 then
            local x0, y0, x1, y1 = c[1], c[2], c[3], c[4]
            return { x0, y0, x0 + (x1 - x0) * INV_3, y0 + (y1 - y0) * INV_3,
                     x0 + (x1 - x0) * (2.0 * INV_3), y0 + (y1 - y0) * (2.0 * INV_3), x1, y1 }
        end
        return nil
    end

    local function ctrl_bbox(c)
        return min_safe(c[1], c[3], c[5], c[7]), min_safe(c[2], c[4], c[6], c[8]),
               max_safe(c[1], c[3], c[5], c[7]), max_safe(c[2], c[4], c[6], c[8])
    end

    function bezier2.intersect(c1_in, c2_in, tol)
        local c1, c2 = to_cubic_tbl(c1_in), to_cubic_tbl(c2_in)
        if not c1 or not c2 then return {} end
        local eps = max_safe(safe_num(tol, 1e-4), 1e-7)
        local hits = {}
        local function rec(a, ta0, ta1, b, tb0, tb1, depth)
            local ax0, ay0, ax1, ay1 = ctrl_bbox(a)
            local bx0, by0, bx1, by1 = ctrl_bbox(b)
            if ax1 < bx0 - 1e-9 or bx1 < ax0 - 1e-9 or ay1 < by0 - 1e-9 or by1 < ay0 - 1e-9 then return end
            local sa = max_safe(ax1 - ax0, ay1 - ay0)
            local sb = max_safe(bx1 - bx0, by1 - by0)
            if (sa <= eps and sb <= eps) or depth >= 22 then
                local tm1, tm2 = 0.5 * (ta0 + ta1), 0.5 * (tb0 + tb1)
                local hx, hy = eval2(0.5, a[1], a[2], a[3], a[4], a[5], a[6], a[7], a[8])
                for i = 1, #hits do
                    local h = hits[i]
                    if math_abs(h.t1 - tm1) < 1e-3 and math_abs(h.t2 - tm2) < 1e-3 then return end
                end
                hits[#hits + 1] = { t1 = tm1, t2 = tm2, x = hx, y = hy }
                return
            end
            if sa >= sb then
                local al, ar = bezier2.split(0.5, a[1],a[2],a[3],a[4],a[5],a[6],a[7],a[8])
                local tm = 0.5 * (ta0 + ta1)
                rec(al, ta0, tm, b, tb0, tb1, depth + 1)
                rec(ar, tm, ta1, b, tb0, tb1, depth + 1)
            else
                local bl, br = bezier2.split(0.5, b[1],b[2],b[3],b[4],b[5],b[6],b[7],b[8])
                local tm = 0.5 * (tb0 + tb1)
                rec(a, ta0, ta1, bl, tb0, tm, depth + 1)
                rec(a, ta0, ta1, br, tm, tb1, depth + 1)
            end
        end
        rec(c1, 0.0, 1.0, c2, 0.0, 1.0, 0)
        return hits
    end

    -- Adaptive de Casteljau flatness subdivision -> polyline {{x,y}, ...}
    function bezier2.flatten(x0, y0, x1, y1, x2, y2, x3, y3, tol)
        local c0x, c0y, c1x, c1y, c2x, c2y, c3x, c3y, eps
        if y3 == nil then
            eps = max_safe(safe_num(x3, 0.25), 1e-4)
            c0x, c0y, c1x, c1y, c2x, c2y, c3x, c3y = bezier2.q_to_cubic(x0, y0, x1, y1, x2, y2)
        else
            eps = max_safe(safe_num(tol, 0.25), 1e-4)
            c0x, c0y, c1x, c1y, c2x, c2y, c3x, c3y = x0, y0, x1, y1, x2, y2, x3, y3
        end
        local thresh = 16.0 * eps * eps
        local out, m = { { c0x, c0y } }, 1
        local function sub(ax, ay, bx, by, cx, cy, dx, dy, depth)
            local ux = 3.0 * bx - 2.0 * ax - dx
            local uy = 3.0 * by - 2.0 * ay - dy
            local vx = 3.0 * cx - 2.0 * dx - ax
            local vy = 3.0 * cy - 2.0 * dy - ay
            if max_safe(ux * ux, vx * vx) + max_safe(uy * uy, vy * vy) <= thresh or depth >= 10 then
                m = m + 1; out[m] = { dx, dy }
                return
            end
            local abx, aby = 0.5 * (ax + bx), 0.5 * (ay + by)
            local bcx, bcy = 0.5 * (bx + cx), 0.5 * (by + cy)
            local cdx, cdy = 0.5 * (cx + dx), 0.5 * (cy + dy)
            local q0x, q0y = 0.5 * (abx + bcx), 0.5 * (aby + bcy)
            local q1x, q1y = 0.5 * (bcx + cdx), 0.5 * (bcy + cdy)
            local mx,  my  = 0.5 * (q0x + q1x), 0.5 * (q0y + q1y)
            sub(ax, ay, abx, aby, q0x, q0y, mx, my, depth + 1)
            sub(mx, my, q1x, q1y, cdx, cdy, dx, dy, depth + 1)
        end
        sub(c0x, c0y, c1x, c1y, c2x, c2y, c3x, c3y, 0)
        return out
    end

    -- Tiller-Hanson adaptive cubic offset approximation -> array of cubic segments
    function bezier2.offset_approx(dist, x0, y0, x1, y1, x2, y2, x3, y3, tol)
        local d = safe_num(dist, 0.0)
        local c0x, c0y, c1x, c1y, c2x, c2y, c3x, c3y, eps
        if y3 == nil then
            eps = max_safe(safe_num(x3, 0.5), 1e-3)
            c0x, c0y, c1x, c1y, c2x, c2y, c3x, c3y = bezier2.q_to_cubic(x0, y0, x1, y1, x2, y2)
        else
            eps = max_safe(safe_num(tol, 0.5), 1e-3)
            c0x, c0y, c1x, c1y, c2x, c2y, c3x, c3y = x0, y0, x1, y1, x2, y2, x3, y3
        end
        local segs = {}
        local function offset_single(ax, ay, bx, by, cx, cy, dx, dy, depth)
            local n0x, n0y = bezier2.normal(0.0, ax, ay, bx, by, cx, cy, dx, dy)
            local n1x, n1y = bezier2.normal(1.0, ax, ay, bx, by, cx, cy, dx, dy)
            local o0x, o0y = ax + n0x * d, ay + n0y * d
            local o3x, o3y = dx + n1x * d, dy + n1y * d
            local t0x, t0y = bezier2.tangent(0.0, ax, ay, bx, by, cx, cy, dx, dy)
            local t1x, t1y = bezier2.tangent(1.0, ax, ay, bx, by, cx, cy, dx, dy)
            local k0 = bezier2.curvature(0.0, ax, ay, bx, by, cx, cy, dx, dy)
            local k1 = bezier2.curvature(1.0, ax, ay, bx, by, cx, cy, dx, dy)
            local l01 = math_sqrt((bx - ax) * (bx - ax) + (by - ay) * (by - ay))
            local l23 = math_sqrt((dx - cx) * (dx - cx) + (dy - cy) * (dy - cy))
            local s0 = max_safe(1e-4, 1.0 - d * k0)
            local s1 = max_safe(1e-4, 1.0 - d * k1)
            local o1x, o1y = o0x + t0x * (l01 * s0), o0y + t0y * (l01 * s0)
            local o2x, o2y = o3x - t1x * (l23 * s1), o3y - t1y * (l23 * s1)
            local mx, my = eval2(0.5, ax, ay, bx, by, cx, cy, dx, dy)
            local nmx, nmy = bezier2.normal(0.5, ax, ay, bx, by, cx, cy, dx, dy)
            local ex, ey = eval2(0.5, o0x, o0y, o1x, o1y, o2x, o2y, o3x, o3y)
            local errx, erry = ex - (mx + nmx * d), ey - (my + nmy * d)
            if (errx * errx + erry * erry) <= eps * eps or depth >= 5 then
                segs[#segs + 1] = { o0x, o0y, o1x, o1y, o2x, o2y, o3x, o3y }
                return
            end
            local L, R = bezier2.split(0.5, ax, ay, bx, by, cx, cy, dx, dy)
            offset_single(L[1], L[2], L[3], L[4], L[5], L[6], L[7], L[8], depth + 1)
            offset_single(R[1], R[2], R[3], R[4], R[5], R[6], R[7], R[8], depth + 1)
        end
        offset_single(c0x, c0y, c1x, c1y, c2x, c2y, c3x, c3y, 0)
        return segs
    end

    B.bezier2 = bezier2

    -- John D. Hobby (1986) Aesthetic Smooth Cubic Spline (MetaPost / Illustrator)
    local HOBBY_C1 = 0.5 * (3.0 - math_sqrt(5.0))
    local HOBBY_C2 = 0.5 * (math_sqrt(5.0) - 1.0)
    local SQRT2 = math_sqrt(2.0)

    local function hobby_velocity(theta, phi)
        local st, ct = math_sin(theta), math_cos(theta)
        local sp, cp = math_sin(phi), math_cos(phi)
        local num = 2.0 + SQRT2 * (st - sp * 0.0625) * (sp - st * 0.0625) * (ct - cp)
        local den = 1.0 + HOBBY_C1 * ct + HOBBY_C2 * cp
        return num / max_safe(den, 1e-6)
    end

    local function wrap_pi(a)
        local r = (a + PI) % TWO_PI
        if r < 0.0 then r = r + TWO_PI end
        return r - PI
    end

    local function solve_tridiag(a, b, c, d, n)
        local cp, dp, x = {}, {}, {}
        local denom = (math_abs(b[1]) > 1e-15) and b[1] or 1e-15
        cp[1] = c[1] / denom
        dp[1] = d[1] / denom
        for i = 2, n do
            denom = b[i] - a[i] * cp[i - 1]
            if math_abs(denom) < 1e-15 then denom = 1e-15 end
            cp[i] = c[i] / denom
            dp[i] = (d[i] - a[i] * dp[i - 1]) / denom
        end
        x[n] = dp[n]
        for i = n - 1, 1, -1 do x[i] = dp[i] - cp[i] * x[i + 1] end
        return x
    end

    local function solve_cyclic_tridiag(a, b, c, d, n)
        if n <= 2 then return solve_tridiag(a, b, c, d, n) end
        local alpha, beta = c[n], a[1]
        local gamma = -b[1]
        if math_abs(gamma) < 1e-9 then gamma = 1.0 end
        local bb, u = {}, {}
        for i = 1, n do bb[i] = b[i]; u[i] = 0.0 end
        bb[1] = b[1] - gamma
        bb[n] = b[n] - (alpha * beta) / gamma
        u[1] = gamma; u[n] = alpha
        local y = solve_tridiag(a, bb, c, d, n)
        local z = solve_tridiag(a, bb, c, u, n)
        local fac = (y[1] + (beta / gamma) * y[n]) / max_safe(1.0 + z[1] + (beta / gamma) * z[n], 1e-15)
        local x = {}
        for i = 1, n do x[i] = y[i] - fac * z[i] end
        return x
    end

    function B.hobby_curve(pts, closed, tension)
        if raw_type(pts) ~= "table" or #pts < 2 then return {} end
        local tau = max_safe(safe_num(tension, 1.0), 0.75)
        local is_pairs = (raw_type(pts[1]) == "table")
        local raw_n = is_pairs and #pts or math_floor(#pts * 0.5)
        local px, py, n = {}, {}, 0
        for i = 1, raw_n do
            local x = is_pairs and safe_num(pts[i][1] or pts[i].x, 0.0) or safe_num(pts[2 * i - 1], 0.0)
            local y = is_pairs and safe_num(pts[i][2] or pts[i].y, 0.0) or safe_num(pts[2 * i], 0.0)
            if n == 0 or (x - px[n]) * (x - px[n]) + (y - py[n]) * (y - py[n]) > 1e-12 then
                n = n + 1; px[n] = x; py[n] = y
            end
        end
        if closed and n > 2 and (px[n] - px[1]) * (px[n] - px[1]) + (py[n] - py[1]) * (py[n] - py[1]) <= 1e-12 then
            n = n - 1
        end
        if n < 2 then return {} end
        if n == 2 then
            local x0, y0, x1, y1 = px[1], py[1], px[2], py[2]
            return { { x0, y0, x0 + (x1 - x0) * INV_3, y0 + (y1 - y0) * INV_3,
                       x0 + (x1 - x0) * (2.0 * INV_3), y0 + (y1 - y0) * (2.0 * INV_3), x1, y1 } }
        end

        local m_segs = closed and n or (n - 1)
        local D, ang = {}, {}
        for k = 1, m_segs do
            local nk = (k < n) and (k + 1) or 1
            local dx, dy = px[nk] - px[k], py[nk] - py[k]
            D[k] = max_safe(math_sqrt(dx * dx + dy * dy), 1e-9)
            ang[k] = math_atan2(dy, dx)
        end

        local psi = {}
        local w_fac = 3.0 * tau - 1.0
        local A, BB, C, RHS = {}, {}, {}, {}
        local theta

        if closed then
            for k = 1, n do
                local prev = (k == 1) and n or (k - 1)
                psi[k] = wrap_pi(ang[k] - ang[prev])
            end
            for k = 1, n do
                local prev = (k == 1) and n or (k - 1)
                local nxt  = (k == n) and 1 or (k + 1)
                local lk = 1.0 / D[prev]
                local rk = 1.0 / D[k]
                A[k]   = lk
                BB[k]  = (lk + rk) * w_fac
                C[k]   = rk
                RHS[k] = -lk * w_fac * psi[k] - rk * psi[nxt]
            end
            theta = solve_cyclic_tridiag(A, BB, C, RHS, n)
        else
            psi[1] = 0.0
            for k = 2, n - 1 do psi[k] = wrap_pi(ang[k] - ang[k - 1]) end
            psi[n] = 0.0
            -- Natural curl=1 boundary at start: theta[1] + theta[2] = -psi[2]
            A[1] = 0.0; BB[1] = 1.0; C[1] = 1.0; RHS[1] = -psi[2]
            for k = 2, n - 1 do
                local lk = 1.0 / D[k - 1]
                local rk = 1.0 / D[k]
                A[k]   = lk
                BB[k]  = (lk + rk) * w_fac
                C[k]   = rk
                RHS[k] = -lk * w_fac * psi[k] - rk * psi[k + 1]
            end
            -- Natural curl=1 boundary at end: theta[n-1] + theta[n] = 0
            A[n] = 1.0; BB[n] = 1.0; C[n] = 0.0; RHS[n] = 0.0
            theta = solve_tridiag(A, BB, C, RHS, n)
        end

        local segs = {}
        local inv3tau = 1.0 / (3.0 * tau)
        for k = 1, m_segs do
            local nk = (k < n) and (k + 1) or 1
            local th = theta[k]
            local ph = -psi[nk] - theta[nk]
            local rho = hobby_velocity(th, ph)
            local sig = hobby_velocity(ph, th)
            local r1 = D[k] * rho * inv3tau
            local r2 = D[k] * sig * inv3tau
            local a1 = ang[k] + th
            local a2 = ang[k] - ph
            segs[k] = {
                px[k], py[k],
                px[k]  + r1 * math_cos(a1), py[k]  + r1 * math_sin(a1),
                px[nk] - r2 * math_cos(a2), py[nk] - r2 * math_sin(a2),
                px[nk], py[nk],
            }
        end
        return segs
    end
end

-- ============================================================================
-- 21. Complete 24-Function IQ 2D SDF Library & CSG / Domain Operators (B.sdf)

do
    local sdf = B.sdf
    local SQRT2_HALF = 0.7071067811865476
    local SQRT3 = 1.7320508075688772
    local CHAMFER_K = 1.0 - math_sqrt(2.0)

    function sdf.circle(px, py, r)
        return math_sqrt(px * px + py * py) - r
    end

    function sdf.box(px, py, bx, by)
        local dx, dy = math_abs(px) - bx, math_abs(py) - by
        local ox, oy = max_safe(dx, 0.0), max_safe(dy, 0.0)
        return math_sqrt(ox * ox + oy * oy) + min_safe(max_safe(dx, dy), 0.0)
    end

    -- 4-corner independent radius rounded box (if r_br == nil, uniform radius r_tr)
    function sdf.rounded_box(px, py, bx, by, r_tr, r_br, r_tl, r_bl)
        local r
        if r_br == nil then
            r = r_tr or 0.0
        else
            local ra, rb
            if px > 0.0 then ra, rb = r_tr or 0.0, r_br or 0.0
            else ra, rb = r_tl or r_tr or 0.0, r_bl or r_br or 0.0 end
            r = (py > 0.0) and ra or rb
        end
        local qx, qy = math_abs(px) - bx + r, math_abs(py) - by + r
        local ox, oy = max_safe(qx, 0.0), max_safe(qy, 0.0)
        return min_safe(max_safe(qx, qy), 0.0) + math_sqrt(ox * ox + oy * oy) - r
    end

    function sdf.oriented_box(px, py, ax, ay, bx, by, th)
        local dx, dy = bx - ax, by - ay
        local l = math_sqrt(dx * dx + dy * dy)
        if l <= 1e-12 then return sdf.box(px - ax, py - ay, 0.0, th * 0.5) end
        local ux, uy = dx / l, dy / l
        local qx, qy = px - 0.5 * (ax + bx), py - 0.5 * (ay + by)
        local lx = math_abs(qx * ux + qy * uy) - 0.5 * l
        local ly = math_abs(-qx * uy + qy * ux) - 0.5 * th
        local ox, oy = max_safe(lx, 0.0), max_safe(ly, 0.0)
        return math_sqrt(ox * ox + oy * oy) + min_safe(max_safe(lx, ly), 0.0)
    end

    function sdf.chamfer_box(px, py, bx, by, chamfer)
        local qx, qy = math_abs(px) - bx, math_abs(py) - by
        if qy > qx then qx, qy = qy, qx end
        qy = qy + chamfer
        if qy < 0.0 and qy + qx * CHAMFER_K < 0.0 then return qx end
        if qx < qy then return (qx + qy) * SQRT2_HALF end
        return math_sqrt(qx * qx + qy * qy)
    end

    function sdf.segment(px, py, ax, ay, bx, by)
        local pax, pay = px - ax, py - ay
        local bax, bay = bx - ax, by - ay
        local ba2 = bax * bax + bay * bay
        local h = (ba2 > 1e-18) and clamp((pax * bax + pay * bay) / ba2, 0.0, 1.0) or 0.0
        local ex, ey = pax - bax * h, pay - bay * h
        return math_sqrt(ex * ex + ey * ey)
    end

    function sdf.capsule(px, py, ax, ay, bx, by, r)
        return sdf.segment(px, py, ax, ay, bx, by) - r
    end

    function sdf.triangle(px, py, x0, y0, x1, y1, x2, y2)
        local e0x, e0y = x1 - x0, y1 - y0
        local e1x, e1y = x2 - x1, y2 - y1
        local e2x, e2y = x0 - x2, y0 - y2
        local v0x, v0y = px - x0, py - y0
        local v1x, v1y = px - x1, py - y1
        local v2x, v2y = px - x2, py - y2
        local t0 = clamp((v0x * e0x + v0y * e0y) / max_safe(e0x * e0x + e0y * e0y, 1e-18), 0.0, 1.0)
        local t1 = clamp((v1x * e1x + v1y * e1y) / max_safe(e1x * e1x + e1y * e1y, 1e-18), 0.0, 1.0)
        local t2 = clamp((v2x * e2x + v2y * e2y) / max_safe(e2x * e2x + e2y * e2y, 1e-18), 0.0, 1.0)
        local pq0x, pq0y = v0x - e0x * t0, v0y - e0y * t0
        local pq1x, pq1y = v1x - e1x * t1, v1y - e1y * t1
        local pq2x, pq2y = v2x - e2x * t2, v2y - e2y * t2
        local s = (e0x * e2y - e0y * e2x >= 0.0) and 1.0 or -1.0
        local d0 = pq0x * pq0x + pq0y * pq0y
        local d1 = pq1x * pq1x + pq1y * pq1y
        local d2 = pq2x * pq2x + pq2y * pq2y
        local c0 = s * (v0x * e0y - v0y * e0x)
        local c1 = s * (v1x * e1y - v1y * e1x)
        local c2 = s * (v2x * e2y - v2y * e2x)
        local dmin = min_safe(d0, d1, d2)
        local cmin = min_safe(c0, c1, c2)
        return (cmin >= 0.0) and (-math_sqrt(dmin)) or math_sqrt(dmin)
    end

    function sdf.polygon(px, py, poly)
        if raw_type(poly) ~= "table" or #poly == 0 then return math_huge end
        local is_pairs = (raw_type(poly[1]) == "table")
        local n = is_pairs and #poly or math_floor(#poly * 0.5)
        if n < 3 then return math_huge end
        local x0 = is_pairs and poly[1][1] or poly[1]
        local y0 = is_pairs and poly[1][2] or poly[2]
        local d = (px - x0) * (px - x0) + (py - y0) * (py - y0)
        local s = 1.0
        local j = n
        for i = 1, n do
            local xi = is_pairs and poly[i][1] or poly[2 * i - 1]
            local yi = is_pairs and poly[i][2] or poly[2 * i]
            local xj = is_pairs and poly[j][1] or poly[2 * j - 1]
            local yj = is_pairs and poly[j][2] or poly[2 * j]
            local ex, ey = xj - xi, yj - yi
            local wx, wy = px - xi, py - yi
            local e2 = ex * ex + ey * ey
            local t = (e2 > 1e-18) and clamp((wx * ex + wy * ey) / e2, 0.0, 1.0) or 0.0
            local bx, by = wx - ex * t, wy - ey * t
            local b2 = bx * bx + by * by
            if b2 < d then d = b2 end
            local c1 = (py >= yi)
            local c2 = (py < yj)
            local c3 = (ex * wy > ey * wx)
            if (c1 and c2 and c3) or ((not c1) and (not c2) and (not c3)) then s = -s end
            j = i
        end
        return s * math_sqrt(d)
    end

    function sdf.ngon(px, py, r, n)
        local sides = max_safe(math_floor(safe_num(n, 5) + 0.5), 3)
        local an = PI / sides
        local acs_x, acs_y = math_cos(an), math_sin(an)
        local bn = (math_atan2(px, py) % (2.0 * an)) - an
        local pl = math_sqrt(px * px + py * py)
        local qx, qy = pl * math_cos(bn) - r * acs_x, pl * math_abs(math_sin(bn)) - r * acs_y
        qy = qy + clamp(-qy, 0.0, r * acs_y)
        local ql = math_sqrt(qx * qx + qy * qy)
        return (qx < 0.0) and -ql or ql
    end

    function sdf.star(px, py, r, n, m)
        local sides = max_safe(math_floor(safe_num(n, 5) + 0.5), 3)
        local sharp = clamp(safe_num(m, 2.5), 2.0, sides)
        local an = PI / sides
        local en = PI / sharp
        local acs_x, acs_y = math_cos(an), math_sin(an)
        local ecs_x, ecs_y = math_cos(en), math_sin(en)
        local bn = (math_atan2(px, py) % (2.0 * an)) - an
        local pl = math_sqrt(px * px + py * py)
        local qx = pl * math_cos(bn) - r * acs_x
        local qy = pl * math_abs(math_sin(bn)) - r * acs_y
        local k = clamp(-(qx * ecs_x + qy * ecs_y), 0.0, r * acs_y / max_safe(ecs_y, 1e-6))
        qx, qy = qx + ecs_x * k, qy + ecs_y * k
        local ql = math_sqrt(qx * qx + qy * qy)
        return (qx < 0.0) and -ql or ql
    end

    function sdf.pie(px, py, half_ang, r)
        local ax = math_abs(px)
        local cx, cy = math_sin(half_ang), math_cos(half_ang)
        local l = math_sqrt(ax * ax + py * py) - r
        local dot_c = clamp(ax * cx + py * cy, 0.0, r)
        local mx, my = ax - cx * dot_c, py - cy * dot_c
        local m = math_sqrt(mx * mx + my * my)
        local sgn = (cy * ax - cx * py >= 0.0) and 1.0 or -1.0
        return max_safe(l, m * sgn)
    end

    function sdf.arc(px, py, half_ang, ra, rb)
        local ax = math_abs(px)
        local scx, scy = math_sin(half_ang), math_cos(half_ang)
        if scy * ax > scx * py then
            local kx, ky = ax - scx * ra, py - scy * ra
            return math_sqrt(kx * kx + ky * ky) - rb
        end
        return math_abs(math_sqrt(ax * ax + py * py) - ra) - rb
    end

    -- Supports both full ring(px, py, r, half_thick) AND cut ring(px, py, half_ang, r, thick)
    function sdf.ring(px, py, a, b, c)
        if c == nil then
            return math_abs(math_sqrt(px * px + py * py) - a) - b
        end
        local half_ang, r, th = a, b, c
        local ax = math_abs(px)
        local nx, ny = math_cos(half_ang), math_sin(half_ang)
        local rx = nx * ax - ny * py
        local ry = ny * ax + nx * py
        local len_p = math_sqrt(ax * ax + py * py)
        local d1 = math_abs(len_p - r) - th * 0.5
        local qx = rx
        local qy = max_safe(0.0, math_abs(r - ry) - th * 0.5)
        local d2 = math_sqrt(qx * qx + qy * qy) * ((rx >= 0.0) and 1.0 or -1.0)
        return max_safe(d1, d2)
    end

    -- Exact IQ analytical Ellipse SDF (Cardano cubic)
    function sdf.ellipse(px, py, a, b)
        local ax, ay = math_abs(px), math_abs(py)
        local ea, eb = math_abs(a), math_abs(b)
        if math_abs(ea - eb) <= 1e-6 * max_safe(ea, eb, 1.0) then
            return math_sqrt(ax * ax + ay * ay) - 0.5 * (ea + eb)
        end
        if ax > ay then ax, ay = ay, ax; ea, eb = eb, ea end
        local l = eb * eb - ea * ea
        local m = ea * ax / l; local m2 = m * m
        local n = eb * ay / l; local n2 = n * n
        local c = (m2 + n2 - 1.0) * INV_3; local c3 = c * c * c
        local q = c3 + m2 * n2 * 2.0
        local d = c3 + m2 * n2
        local g = m + m * n2
        local co
        if d < 0.0 then
            local h = math_acos(clamp(q / c3, -1.0, 1.0)) * INV_3
            local s, t = math_cos(h), math_sin(h) * SQRT3
            local rx = math_sqrt(max_safe(-c * (s + t + 2.0) + m2, 0.0))
            local ry = math_sqrt(max_safe(-c * (s - t + 2.0) + m2, 0.0))
            co = (ry + ((l >= 0.0) and rx or -rx) + math_abs(g) / max_safe(rx * ry, 1e-12) - m) * 0.5
        else
            local h = 2.0 * m * n * math_sqrt(d)
            local s = cbrt(q + h)
            local u = cbrt(q - h)
            local rx = -s - u - c * 4.0 + 2.0 * m2
            local ry = (s - u) * SQRT3
            local rm = math_sqrt(rx * rx + ry * ry)
            co = (ry / math_sqrt(max_safe(rm - rx, 1e-12)) + 2.0 * g / max_safe(rm, 1e-12) - m) * 0.5
        end
        co = clamp(co, -1.0, 1.0)
        local rx, ry = ea * co, eb * math_sqrt(max_safe(1.0 - co * co, 0.0))
        local dist = math_sqrt((rx - ax) * (rx - ax) + (ry - ay) * (ry - ay))
        return (ay < ry) and -dist or dist
    end

    function sdf.parabola(px, py, k)
        local ax = math_abs(px)
        local ik = 1.0 / max_safe(math_abs(k), 1e-9)
        local p = ik * (py - 0.5 * ik) * INV_3
        local q = 0.25 * ik * ik * ax
        local h = q * q - p * p * p
        local r = math_sqrt(math_abs(h))
        local x
        if h > 0.0 then
            x = cbrt(q + r) - cbrt(math_abs(q - r)) * ((r - q >= 0.0) and 1.0 or -1.0)
        else
            x = 2.0 * math_cos(math_atan2(r, q) * INV_3) * math_sqrt(max_safe(p, 0.0))
        end
        local dx, dy = ax - x, py - k * x * x
        local dist = math_sqrt(dx * dx + dy * dy)
        return (ax < x) and -dist or dist
    end

    sdf.quad_bezier = sdf.bezier

    function sdf.horseshoe(px, py, half_ang, r, w_len, w_th)
        local cx, cy = math_cos(half_ang), math_sin(half_ang)
        local ax = math_abs(px)
        local l = math_sqrt(ax * ax + py * py)
        local qx = -cx * ax + cy * py
        local qy =  cy * ax + cx * py
        local rx = (qy > 0.0 or qx > 0.0) and qx or (l * ((cx >= 0.0) and -1.0 or 1.0))
        local ry = (qx > 0.0) and qy or l
        rx = rx - (w_len or 0.0)
        ry = math_abs(ry - r) - (w_th or 0.0)
        local ox, oy = max_safe(rx, 0.0), max_safe(ry, 0.0)
        return math_sqrt(ox * ox + oy * oy) + min_safe(0.0, max_safe(rx, ry))
    end

    function sdf.cross(px, py, bx, by, r)
        local ax, ay = math_abs(px), math_abs(py)
        if ay > ax then ax, ay = ay, ax end
        local qx, qy = ax - bx, ay - by
        local k = max_safe(qy, qx)
        local wx, wy
        if k > 0.0 then wx, wy = qx, qy else wx, wy = by - ax, -k end
        local ox, oy = max_safe(wx, 0.0), max_safe(wy, 0.0)
        local d = math_sqrt(ox * ox + oy * oy)
        return ((k > 0.0) and d or -d) + (r or 0.0)
    end

    function sdf.heart(px, py, scale)
        local sc = max_safe(safe_num(scale, 1.0), 1e-6)
        local x, y = math_abs(px / sc), py / sc
        local d
        if y + x > 1.0 then
            local dx, dy = x - 0.25, y - 0.75
            d = math_sqrt(dx * dx + dy * dy) - (math_sqrt(2.0) * 0.25)
        else
            local d1x, d1y = x, y - 1.0
            local m = 0.5 * max_safe(x + y, 0.0)
            local d2x, d2y = x - m, y - m
            local dist = math_sqrt(min_safe(d1x * d1x + d1y * d1y, d2x * d2x + d2y * d2y))
            d = (x - y >= 0.0) and dist or -dist
        end
        return d * sc
    end

    function sdf.egg(px, py, ra, rb)
        local k = SQRT3
        local ax, ay = math_abs(px), py
        local r = ra - rb
        if ay < 0.0 then
            return math_sqrt(ax * ax + ay * ay) - r - rb
        elseif k * (ax + r) < ay then
            local dy = ay - k * r
            return math_sqrt(ax * ax + dy * dy) - rb
        else
            local dx = ax + r
            return math_sqrt(dx * dx + ay * ay) - 2.0 * r - rb
        end
    end

    function sdf.moon(px, py, d, ra, rb)
        local ay = math_abs(py)
        local a = (ra * ra - rb * rb + d * d) / max_safe(2.0 * d, 1e-9)
        local b = math_sqrt(max_safe(ra * ra - a * a, 0.0))
        if d * (px * b - ay * a) > d * d * max_safe(b - ay, 0.0) then
            local dx, dy = px - a, ay - b
            return math_sqrt(dx * dx + dy * dy)
        end
        local d1 = math_sqrt(px * px + ay * ay) - ra
        local d2 = -(math_sqrt((px - d) * (px - d) + ay * ay) - rb)
        return max_safe(d1, d2)
    end

    -- CSG & Domain Operators
    function sdf.op_union(a, b) return min_safe(a, b) end
    function sdf.op_sub(a, b) return max_safe(a, -b) end
    function sdf.op_isect(a, b) return max_safe(a, b) end

    function sdf.op_smin(a, b, k)
        if not (k and k > 1e-7) then
            return min_safe(a, b), (a < b) and 1.0 or 0.0
        end
        local h = max_safe(k - math_abs(a - b), 0.0) / k
        local d = min_safe(a, b) - h * h * k * 0.25
        local w = (a < b) and (1.0 - 0.5 * h) or (0.5 * h)
        return d, w
    end

    function sdf.op_smax(a, b, k)
        local d, w = sdf.op_smin(-a, -b, k)
        return -d, w
    end

    function sdf.op_smin_exp(a, b, k)
        if not (k and k > 1e-7) then return min_safe(a, b) end
        local m = min_safe(a, b)
        local s = math_exp(-k * (a - m)) + math_exp(-k * (b - m))
        return m - math_log(s) / k
    end

    function sdf.op_chamfer_union(a, b, r)
        return min_safe(min_safe(a, b), (a - r + b) * SQRT2_HALF)
    end

    function sdf.op_stairs_union(a, b, r, n)
        local steps = max_safe(safe_num(n, 4.0), 1.0)
        local s = r / steps
        if s <= 1e-9 then return min_safe(a, b) end
        local u = b - r
        return min_safe(min_safe(a, b), 0.5 * (u + a + math_abs(((u - a + s) % (2.0 * s)) - s)))
    end

    function sdf.op_onion(d, th) return math_abs(d) - th end
    function sdf.op_round(d, r) return d - r end

    function sdf.op_repeat(px, py, sx, sy, lx, ly)
        local cx = (sx and sx > 1e-9) and math_floor(px / sx + 0.5) or 0.0
        local cy = (sy and sy > 1e-9) and math_floor(py / sy + 0.5) or 0.0
        if lx ~= nil then cx = clamp(cx, -lx, lx) end
        if ly ~= nil then cy = clamp(cy, -ly, ly) end
        local qx = (sx and sx > 1e-9) and (px - sx * cx) or px
        local qy = (sy and sy > 1e-9) and (py - sy * cy) or py
        return qx, qy, cx, cy
    end

    function sdf.op_repeat_polar(px, py, n)
        local sectors = max_safe(math_floor(safe_num(n, 6) + 0.5), 1)
        local span = TWO_PI / sectors
        local ang = math_atan2(py, px)
        local idx = math_floor(ang / span + 0.5)
        local a = ang - idx * span
        local r = math_sqrt(px * px + py * py)
        return r * math_cos(a), r * math_sin(a), idx
    end

    function sdf.grad2d(fn, px, py, eps)
        local e = max_safe(safe_num(eps, 1e-4), 1e-7)
        local dx = fn(px + e, py) - fn(px - e, py)
        local dy = fn(px, py + e) - fn(px, py - e)
        local l = math_sqrt(dx * dx + dy * dy)
        if l > 1e-12 then return dx / l, dy / l, fn(px, py) end
        return 0.0, 1.0, fn(px, py)
    end
end

-- ============================================================================
-- 22. Kubelka-Munk Spectral Pigment Mixing (B.mixbox), Exact Oklch Cusp Gamut
--     Mapping (B.oklch_gamut_clip), & 2D Premultiplied/W3C Blending (B.blend2d)
-- ============================================================================

do
    -- 22.1 B.mixbox (2-Constant 7-Band Kubelka-Munk RYBW Spectral Pigment Mixing)
    local mixbox = {}
    local WR = { 0.00, 0.00, 0.00, 0.01, 0.14, 0.48, 0.37 }
    local WG = { 0.00, 0.01, 0.18, 0.54, 0.25, 0.02, 0.00 }
    local WB = { 0.34, 0.56, 0.10, 0.00, 0.00, 0.00, 0.00 }
    local K_B = { 0.010, 0.005, 0.22, 0.95, 10.0, 24.0, 28.0 }
    local S_B = { 0.90,  0.98,  0.55, 0.32,  0.08, 0.05, 0.05 }
    local K_Y = { 26.0,  22.0,  0.18, 0.010, 0.004, 0.004, 0.006 }
    local S_Y = { 0.05,  0.06,  0.60, 0.95,  0.98,  0.98,  0.96 }
    local K_R = { 1.20,  14.0,  24.0, 22.0,  3.0,   0.018, 0.006 }
    local S_R = { 0.42,  0.08,  0.05, 0.06,  0.22,  0.92,  0.97 }
    local K_W = 0.001

    local function eval_km(cR, cY, cB, cW)
        local s = cR + cY + cB + cW
        if not (s > 1e-6) then s = 1.0; cR, cY, cB, cW = 0.34, 0.33, 0.33, 0.0 end
        local inv = 1.0 / s
        cR, cY, cB, cW = cR * inv, cY * inv, cB * inv, cW * inv
        local lr, lg, lb = 0.0, 0.0, 0.0
        for i = 1, 7 do
            local K = cR * K_R[i] + cY * K_Y[i] + cB * K_B[i] + cW * K_W
            local S = cR * S_R[i] + cY * S_Y[i] + cB * S_B[i] + cW
            if S < 1e-5 then S = 1e-5 end
            local ks = K / S
            local R = 1.0 + ks - math_sqrt(ks * ks + 2.0 * ks)
            lr = lr + WR[i] * R
            lg = lg + WG[i] * R
            lb = lb + WB[i] * R
        end
        return lr, lg, lb
    end

    local function rgb_to_latent(sr, sg, sb)
        local r, g, b = saturate(safe_num(sr, 0.0)), saturate(safe_num(sg, 0.0)), saturate(safe_num(sb, 0.0))
        local w_s = min_safe(r, g, b)
        local dr, dg, db = r - w_s, g - w_s, b - w_s
        local dg_adj = max_safe(0.0, dg - 0.42 * db)
        local y_rg = min_safe(dr, dg_adj * 1.15)
        local cR = max_safe(0.0, dr - y_rg)
        local rem_g = max_safe(0.0, dg_adj - min_safe(dr, dg_adj))
        local cY = y_rg + rem_g * 0.55
        local cB = db + rem_g * 0.55
        local cW = w_s * w_s * 0.65
        local tot = cR + cY + cB + cW
        if tot < 1e-5 then
            cR, cY, cB, cW = 0.34, 0.33, 0.33, 0.0
        else
            local inv = 1.0 / tot
            cR, cY, cB, cW = cR * inv, cY * inv, cB * inv, cW * inv
        end
        local lr, lg, lb = B.srgb_to_linear(r, g, b)
        local pr, pg, pb = eval_km(cR, cY, cB, cW)
        return cR, cY, cB, cW, lr - pr, lg - pg, lb - pb
    end
    mixbox.rgb_to_latent = rgb_to_latent

    function mixbox.latent_to_rgb(cR, cY, cB, cW, resR, resG, resB)
        local pr, pg, pb = eval_km(cR, cY, cB, cW)
        local sr, sg, sb = B.linear_to_srgb(saturate(pr + (resR or 0.0)),
                                            saturate(pg + (resG or 0.0)),
                                            saturate(pb + (resB or 0.0)))
        return saturate(sr), saturate(sg), saturate(sb)
    end

    function mixbox.mix(r1, g1, b1, r2, g2, b2, t)
        local tt = saturate(safe_num(t, 0.5))
        local om = 1.0 - tt
        local r1c, y1c, b1c, w1c, e1r, e1g, e1b = rgb_to_latent(r1, g1, b1)
        local r2c, y2c, b2c, w2c, e2r, e2g, e2b = rgb_to_latent(r2, g2, b2)
        return mixbox.latent_to_rgb(
            r1c * om + r2c * tt, y1c * om + y2c * tt,
            b1c * om + b2c * tt, w1c * om + w2c * tt,
            e1r * om + e2r * tt, e1g * om + e2g * tt, e1b * om + e2b * tt)
    end

    function mixbox.mix_hex(hex1, hex2, t)
        local r1, g1, b1 = B.hex_to_rgb(hex1)
        local r2, g2, b2 = B.hex_to_rgb(hex2)
        local r, g, b = mixbox.mix(r1, g1, b1, r2, g2, b2, t)
        return B.rgb_to_hex(r, g, b)
    end

    -- Multi-color Kubelka-Munk pigment mix: colors = {{r,g,b}, ...}, weights = {w1, ...}
    function mixbox.mix_n(colors, weights)
        if raw_type(colors) ~= "table" or #colors == 0 then return 0.0, 0.0, 0.0 end
        local n = #colors
        local wsum = 0.0
        local cR, cY, cB, cW, eR, eG, eB = 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0
        for i = 1, n do
            local w = (weights and weights[i] ~= nil) and max_safe(safe_num(weights[i], 0.0), 0.0) or 1.0
            if w > 0.0 then
                local col = colors[i]
                local r, g, b
                if raw_type(col) == "number" then
                    r, g, b = B.hex_to_rgb(col)
                else
                    r, g, b = col[1] or col.r or 0.0, col[2] or col.g or 0.0, col[3] or col.b or 0.0
                end
                local lr, ly, lb, lw, er, eg, eb = rgb_to_latent(r, g, b)
                cR = cR + lr * w; cY = cY + ly * w; cB = cB + lb * w; cW = cW + lw * w
                eR = eR + er * w; eG = eG + eg * w; eB = eB + eb * w
                wsum = wsum + w
            end
        end
        if wsum <= 1e-12 then return 0.0, 0.0, 0.0 end
        local inv = 1.0 / wsum
        return mixbox.latent_to_rgb(cR * inv, cY * inv, cB * inv, cW * inv, eR * inv, eG * inv, eB * inv)
    end

    B.mixbox = mixbox

    -- 22.2 Bjorn Ottosson Exact Oklch Cusp-Intersection Gamut Clipping into sRGB
    local function compute_max_saturation(a, b)
        local k0, k1, k2, k3, k4, wl, wm, ws
        if -1.88170328 * a - 0.80936493 * b > 1.0 then
            k0, k1, k2, k3, k4 =  1.19086277,  1.76576728,  0.59662641,  0.75515197,  0.56771245
            wl, wm, ws =  4.0767416621, -3.3077115913,  0.2309699292
        elseif 1.81444104 * a - 1.19445276 * b > 1.0 then
            k0, k1, k2, k3, k4 =  0.73956515, -0.45954404,  0.08285427,  0.12541070,  0.14503204
            wl, wm, ws = -1.2684380046,  2.6097574011, -0.3413193965
        else
            k0, k1, k2, k3, k4 =  1.35733652, -0.00915799, -1.15130210, -0.50559606,  0.00692167
            wl, wm, ws = -0.0041960863, -0.7034186147,  1.7076147010
        end
        local S = k0 + k1 * a + k2 * b + k3 * a * a + k4 * a * b
        local kl =  0.3963377774 * a + 0.2158037573 * b
        local km = -0.1055613458 * a - 0.0638541728 * b
        local ks = -0.0894841775 * a - 1.2914855480 * b
        -- Unrolled 2-step Halley refinement (zero inner loop for single-trace LuaJIT compilation)
        local l_ = 1.0 + S * kl; local m_ = 1.0 + S * km; local s_ = 1.0 + S * ks
        local f  = wl * (l_*l_*l_) + wm * (m_*m_*m_) + ws * (s_*s_*s_)
        local f1 = wl * (3.0*kl*l_*l_) + wm * (3.0*km*m_*m_) + ws * (3.0*ks*s_*s_)
        local f2 = wl * (6.0*kl*kl*l_) + wm * (6.0*km*km*m_) + ws * (6.0*ks*ks*s_)
        local den = f1 * f1 - 0.5 * f * f2
        if math_abs(den) > 1e-18 then S = S - f * f1 / den end
        l_ = 1.0 + S * kl; m_ = 1.0 + S * km; s_ = 1.0 + S * ks
        f  = wl * (l_*l_*l_) + wm * (m_*m_*m_) + ws * (s_*s_*s_)
        f1 = wl * (3.0*kl*l_*l_) + wm * (3.0*km*m_*m_) + ws * (3.0*ks*s_*s_)
        f2 = wl * (6.0*kl*kl*l_) + wm * (6.0*km*km*m_) + ws * (6.0*ks*ks*s_)
        den = f1 * f1 - 0.5 * f * f2
        if math_abs(den) > 1e-18 then S = S - f * f1 / den end
        return S
    end

    local function find_oklch_cusp(a, b)
        local S_cusp = compute_max_saturation(a, b)
        local r, g, bl = B.oklab_to_linear_rgb(1.0, S_cusp * a, S_cusp * b)
        local L_cusp = cbrt(1.0 / max_safe(r, g, bl, 1e-12))
        return L_cusp, L_cusp * S_cusp
    end

    local function halley_gamut_step(tv, L0, L1, C1, kl, km, ks, l_dt, m_dt, s_dt)
        local L = L0 * (1.0 - tv) + tv * L1
        local C = tv * C1
        local l_ = L + C * kl
        local m_ = L + C * km
        local s_ = L + C * ks
        local l, m, s = l_ * l_ * l_, m_ * m_ * m_, s_ * s_ * s_
        local ldt, mdt, sdt = 3.0 * l_dt * l_ * l_, 3.0 * m_dt * m_ * m_, 3.0 * s_dt * s_ * s_
        local ldt2, mdt2, sdt2 = 6.0 * l_dt * l_dt * l_, 6.0 * m_dt * m_dt * m_, 6.0 * s_dt * s_dt * s_
        local r =  4.0767416621 * l - 3.3077115913 * m + 0.2309699292 * s - 1.0
        local r1 = 4.0767416621 * ldt - 3.3077115913 * mdt + 0.2309699292 * sdt
        local r2 = 4.0767416621 * ldt2 - 3.3077115913 * mdt2 + 0.2309699292 * sdt2
        local dr = r1 * r1 - 0.5 * r * r2
        local u_r = (math_abs(dr) > 1e-18) and (r1 / dr) or 0.0
        local t_r = (u_r >= 0.0) and (-r * u_r) or 1e6
        local g = -1.2684380046 * l + 2.6097574011 * m - 0.3413193965 * s - 1.0
        local g1 = -1.2684380046 * ldt + 2.6097574011 * mdt - 0.3413193965 * sdt
        local g2 = -1.2684380046 * ldt2 + 2.6097574011 * mdt2 - 0.3413193965 * sdt2
        local dg = g1 * g1 - 0.5 * g * g2
        local u_g = (math_abs(dg) > 1e-18) and (g1 / dg) or 0.0
        local t_g = (u_g >= 0.0) and (-g * u_g) or 1e6
        local bl = -0.0041960863 * l - 0.7034186147 * m + 1.7076147010 * s - 1.0
        local b1 = -0.0041960863 * ldt - 0.7034186147 * mdt + 1.7076147010 * sdt
        local b2 = -0.0041960863 * ldt2 - 0.7034186147 * mdt2 + 1.7076147010 * sdt2
        local db = b1 * b1 - 0.5 * bl * b2
        local u_b = (math_abs(db) > 1e-18) and (b1 / db) or 0.0
        local t_b = (u_b >= 0.0) and (-bl * u_b) or 1e6
        return tv + min_safe(t_r, t_g, t_b)
    end

    local function find_gamut_intersection(a, b, L1, C1, L0, cL, cC)
        if ((L1 - L0) * cC - (cL - L0) * C1) <= 0.0 then
            local den = C1 * cL + cC * (L0 - L1)
            return (math_abs(den) > 1e-12) and (cC * L0 / den) or 0.0
        end
        local den = C1 * (cL - 1.0) + cC * (L0 - L1)
        local t = (math_abs(den) > 1e-12) and (cC * (L0 - 1.0) / den) or 0.0
        local dL, dC = L1 - L0, C1
        local kl =  0.3963377774 * a + 0.2158037573 * b
        local km = -0.1055613458 * a - 0.0638541728 * b
        local ks = -0.0894841775 * a - 1.2914855480 * b
        local l_dt = dL + dC * kl
        local m_dt = dL + dC * km
        local s_dt = dL + dC * ks
        t = halley_gamut_step(t, L0, L1, C1, kl, km, ks, l_dt, m_dt, s_dt)
        t = halley_gamut_step(t, L0, L1, C1, kl, km, ks, l_dt, m_dt, s_dt)
        return t
    end

    -- Public exact Oklch gamut mapping into sRGB (returns sr, sg, sb, L_mapped, C_mapped)
    -- mode: "preserve_L" (default), "adaptive" / "soft", "project_cusp", "project_05"
    function B.oklch_gamut_clip(L, C, h, mode)
        local Lv = saturate(safe_num(L, 0.5))
        local Cv = max_safe(safe_num(C, 0.0), 0.0)
        local hv = safe_num(h, 0.0)
        if Cv <= 1e-9 or Lv <= 1e-9 or Lv >= 1.0 - 1e-9 then
            local sr, sg, sb = B.oklab_to_rgb(Lv, 0.0, 0.0)
            return sr, sg, sb, Lv, 0.0
        end
        local a_, b_ = math_cos(hv), math_sin(hv)
        local lr, lg, lb = B.oklab_to_linear_rgb(Lv, Cv * a_, Cv * b_)
        if lr >= -1e-6 and lr <= 1.0 + 1e-6
           and lg >= -1e-6 and lg <= 1.0 + 1e-6
           and lb >= -1e-6 and lb <= 1.0 + 1e-6 then
            local sr, sg, sb = B.linear_to_srgb(saturate(lr), saturate(lg), saturate(lb))
            return saturate(sr), saturate(sg), saturate(sb), Lv, Cv
        end
        local cL, cC = find_oklch_cusp(a_, b_)
        local L0
        if mode == "project_cusp" or mode == 2 then
            L0 = cL
        elseif mode == "project_05" or mode == 1 then
            L0 = 0.5
        elseif mode == "adaptive" or mode == "soft" or mode == 3 then
            local alpha = 0.05
            local Ld = Lv - 0.5
            local e1 = 0.5 + math_abs(Ld) + alpha * Cv
            local L0_ad = 0.5 * (1.0 + ((Ld >= 0.0) and 1.0 or -1.0) * (e1 - math_sqrt(max_safe(e1 * e1 - 2.0 * math_abs(Ld), 0.0))))
            L0 = clamp(L0_ad, 0.0, 1.0)
        else
            L0 = Lv -- exact constant-lightness hard cusp clip
        end
        local t = saturate(find_gamut_intersection(a_, b_, Lv, Cv, L0, cL, cC))
        local Lo = L0 * (1.0 - t) + t * Lv
        local Co = t * Cv
        local mr, mg, mb = B.oklab_to_linear_rgb(Lo, Co * a_, Co * b_)
        local sr, sg, sb = B.linear_to_srgb(saturate(mr), saturate(mg), saturate(mb))
        return saturate(sr), saturate(sg), saturate(sb), Lo, Co
    end

    -- 22.3 B.blend2d (Exact Premultiplied Linear Porter-Duff + W3C / Oklab / Spectral)
    local blend2d = {}

    function blend2d.clear() return 0.0, 0.0, 0.0, 0.0 end
    function blend2d.src(sr, sg, sb, sa) return sr, sg, sb, sa end
    function blend2d.dst(_, _, _, _, dr, dg, db, da) return dr, dg, db, da end
    function blend2d.src_over(sr, sg, sb, sa, dr, dg, db, da)
        local om = 1.0 - sa
        return sr + dr * om, sg + dg * om, sb + db * om, sa + da * om
    end
    function blend2d.dst_over(sr, sg, sb, sa, dr, dg, db, da)
        local om = 1.0 - da
        return dr + sr * om, dg + sg * om, db + sb * om, da + sa * om
    end
    function blend2d.src_in(sr, sg, sb, sa, _, _, _, da)
        return sr * da, sg * da, sb * da, sa * da
    end
    function blend2d.dst_in(_, _, _, sa, dr, dg, db, da)
        return dr * sa, dg * sa, db * sa, da * sa
    end
    function blend2d.src_out(sr, sg, sb, sa, _, _, _, da)
        local om = 1.0 - da
        return sr * om, sg * om, sb * om, sa * om
    end
    function blend2d.dst_out(_, _, _, sa, dr, dg, db, da)
        local om = 1.0 - sa
        return dr * om, dg * om, db * om, da * om
    end
    function blend2d.src_atop(sr, sg, sb, sa, dr, dg, db, da)
        local om = 1.0 - sa
        return sr * da + dr * om, sg * da + dg * om, sb * da + db * om, da
    end
    function blend2d.dst_atop(sr, sg, sb, sa, dr, dg, db, da)
        local om = 1.0 - da
        return dr * sa + sr * om, dg * sa + sg * om, db * sa + sb * om, sa
    end
    function blend2d.xor(sr, sg, sb, sa, dr, dg, db, da)
        local omd, oms = 1.0 - da, 1.0 - sa
        return sr * omd + dr * oms, sg * omd + dg * oms, sb * omd + db * oms, sa * omd + da * oms
    end

    local PD_OPS = {
        clear = blend2d.clear, src = blend2d.src, dst = blend2d.dst,
        src_over = blend2d.src_over, dst_over = blend2d.dst_over,
        src_in = blend2d.src_in, dst_in = blend2d.dst_in,
        src_out = blend2d.src_out, dst_out = blend2d.dst_out,
        src_atop = blend2d.src_atop, dst_atop = blend2d.dst_atop, xor = blend2d.xor,
    }

    function blend2d.porter_duff(op, sr, sg, sb, sa, dr, dg, db, da)
        local fn = PD_OPS[op] or blend2d.src_over
        return fn(sr, sg, sb, sa, dr, dg, db, da)
    end

    local function ch_overlay(s, d) return (d < 0.5) and (2.0 * s * d) or (1.0 - 2.0 * (1.0 - s) * (1.0 - d)) end
    local function ch_soft_light(s, d)
        if s <= 0.5 then return d - (1.0 - 2.0 * s) * d * (1.0 - d) end
        local g = (d <= 0.25) and (((16.0 * d - 12.0) * d + 4.0) * d) or math_sqrt(max_safe(d, 0.0))
        return d + (2.0 * s - 1.0) * (g - d)
    end
    local function ch_color_dodge(s, d)
        if d <= 0.0 then return 0.0 end
        if s >= 1.0 then return 1.0 end
        return min_safe(1.0, d / max_safe(1.0 - s, 1e-6))
    end
    local function ch_color_burn(s, d)
        if d >= 1.0 then return 1.0 end
        if s <= 0.0 then return 0.0 end
        return 1.0 - min_safe(1.0, (1.0 - d) / max_safe(s, 1e-6))
    end

    function blend2d.blend_rgb(mode, sr, sg, sb, dr, dg, db)
        if mode == "multiply" then return sr * dr, sg * dg, sb * db
        elseif mode == "screen" then return sr + dr - sr * dr, sg + dg - sg * dg, sb + db - sb * db
        elseif mode == "overlay" then return ch_overlay(sr, dr), ch_overlay(sg, dg), ch_overlay(sb, db)
        elseif mode == "hard_light" then return ch_overlay(dr, sr), ch_overlay(dg, sg), ch_overlay(db, sb)
        elseif mode == "soft_light" then return ch_soft_light(sr, dr), ch_soft_light(sg, dg), ch_soft_light(sb, db)
        elseif mode == "darken" then return min_safe(sr, dr), min_safe(sg, dg), min_safe(sb, db)
        elseif mode == "lighten" then return max_safe(sr, dr), max_safe(sg, dg), max_safe(sb, db)
        elseif mode == "color_dodge" then return ch_color_dodge(sr, dr), ch_color_dodge(sg, dg), ch_color_dodge(sb, db)
        elseif mode == "color_burn" then return ch_color_burn(sr, dr), ch_color_burn(sg, dg), ch_color_burn(sb, db)
        elseif mode == "difference" then return math_abs(dr - sr), math_abs(dg - sg), math_abs(db - sb)
        elseif mode == "exclusion" then return dr + sr - 2.0 * dr * sr, dg + sg - 2.0 * dg * sg, db + sb - 2.0 * db * sb
        elseif mode == "add" or mode == "linear_dodge" then return sr + dr, sg + dg, sb + db
        elseif mode == "linear_burn" then return max_safe(0.0, sr + dr - 1.0), max_safe(0.0, sg + dg - 1.0), max_safe(0.0, sb + db - 1.0)
        elseif mode == "oklab" then return B.oklab_lerp(dr, dg, db, sr, sg, sb, 0.5)
        elseif mode == "spectral" or mode == "mixbox" then return mixbox.mix(dr, dg, db, sr, sg, sb, 0.5)
        end
        return sr, sg, sb
    end

    -- Full W3C Compositing & Blending Level 1 formula on premultiplied RGBA
    function blend2d.composite(mode, sr, sg, sb, sa, dr, dg, db, da, opacity)
        local op = (opacity ~= nil) and saturate(safe_num(opacity, 1.0)) or 1.0
        local sa_e = saturate(sa) * op
        local da_e = saturate(da)
        if sa_e <= 1e-9 then return dr, dg, db, da_e end
        local psr, psg, psb = sr * op, sg * op, sb * op
        if mode == nil or mode == "normal" or mode == "src_over" then
            return blend2d.src_over(psr, psg, psb, sa_e, dr, dg, db, da_e)
        end
        if PD_OPS[mode] then
            return PD_OPS[mode](psr, psg, psb, sa_e, dr, dg, db, da_e)
        end
        local usr, usg, usb = psr / sa_e, psg / sa_e, psb / sa_e
        local udr = (da_e > 1e-9) and (dr / da_e) or 0.0
        local udg = (da_e > 1e-9) and (dg / da_e) or 0.0
        local udb = (da_e > 1e-9) and (db / da_e) or 0.0
        local br, bg, bb
        if mode == "oklab" then
            br, bg, bb = B.oklab_lerp(udr, udg, udb, usr, usg, usb, sa_e)
            return br * (sa_e + da_e * (1.0 - sa_e)), bg * (sa_e + da_e * (1.0 - sa_e)), bb * (sa_e + da_e * (1.0 - sa_e)), sa_e + da_e * (1.0 - sa_e)
        elseif mode == "spectral" or mode == "mixbox" then
            br, bg, bb = mixbox.mix(udr, udg, udb, usr, usg, usb, sa_e)
            local oa = sa_e + da_e * (1.0 - sa_e)
            return br * oa, bg * oa, bb * oa, oa
        end
        br, bg, bb = blend2d.blend_rgb(mode, usr, usg, usb, udr, udg, udb)
        local oa = sa_e + da_e * (1.0 - sa_e)
        local r = (1.0 - da_e) * psr + (1.0 - sa_e) * dr + sa_e * da_e * br
        local g = (1.0 - da_e) * psg + (1.0 - sa_e) * dg + sa_e * da_e * bg
        local b = (1.0 - da_e) * psb + (1.0 - sa_e) * db + sa_e * da_e * bb
        return r, g, b, oa
    end

    B.blend2d = blend2d
end

-- ============================================================================
-- 23. 2D Automatic Motion-Graphics Layout Engine (B.layout2d)

do
    local layout2d = {}

    local function read_padding(p)
        if raw_type(p) == "number" then return p, p, p, p end
        if raw_type(p) == "table" then
            local t = safe_num(p.top or p.y or p[1], 0.0)
            local r = safe_num(p.right or p.x or p[2] or t, 0.0)
            local b = safe_num(p.bottom or p.y or p[3] or t, 0.0)
            local l = safe_num(p.left or p.x or p[4] or r, 0.0)
            return t, r, b, l
        end
        return 0.0, 0.0, 0.0, 0.0
    end

    -- 2D Flexbox Solver (row/col, justify, align, gap, grow/shrink, wrap)
    function layout2d.flex(container, items, opts)
        if raw_type(items) ~= "table" or #items == 0 then return {} end
        opts = opts or {}
        local dir = opts.direction or "row"
        local is_row = (dir == "row" or dir == "row_reverse")
        local is_rev = (dir == "row_reverse" or dir == "col_reverse" or dir == "column_reverse")
        local justify = opts.justify or "start"
        local align = opts.align or "start"
        local wrap = (opts.wrap == true)
        local gap = safe_num(opts.gap, 0.0)
        local gap_m = safe_num(opts.gap_main or (is_row and opts.col_gap or opts.row_gap), gap)
        local gap_c = safe_num(opts.gap_cross or (is_row and opts.row_gap or opts.col_gap), gap)
        local pt, pr, pb, pl = read_padding(opts.padding)

        local cx = safe_num(container and container.x, 0.0) + pl
        local cy = safe_num(container and container.y, 0.0) + pt
        local cw = max_safe(0.0, safe_num(container and container.w, 100.0) - pl - pr)
        local ch = max_safe(0.0, safe_num(container and container.h, 100.0) - pt - pb)
        local main_cap  = is_row and cw or ch
        local cross_cap = is_row and ch or cw

        local n = #items
        local lines = {}
        local cur_line, cur_len = {}, 0.0
        for i = 1, n do
            local it = items[i] or {}
            local mw = max_safe(0.0, safe_num(it.basis or (is_row and it.w or it.h), 0.0))
            local cw_i = max_safe(0.0, safe_num(is_row and it.h or it.w, 0.0))
            local add_gap = (#cur_line > 0) and gap_m or 0.0
            if wrap and #cur_line > 0 and (cur_len + add_gap + mw > main_cap + 1e-6) then
                lines[#lines + 1] = cur_line
                cur_line = {}
                cur_len = 0.0
                add_gap = 0.0
            end
            cur_line[#cur_line + 1] = {
                idx = i, item = it, main = mw, cross = cw_i,
                grow = max_safe(safe_num(it.grow, 0.0), 0.0),
                shrink = max_safe(safe_num(it.shrink, 1.0), 0.0),
                min_m = max_safe(safe_num(is_row and it.min_w or it.min_h, 0.0), 0.0),
                max_m = safe_num(is_row and it.max_w or it.max_h, 1e12),
                min_c = max_safe(safe_num(is_row and it.min_h or it.min_w, 0.0), 0.0),
                max_c = safe_num(is_row and it.max_h or it.max_w, 1e12),
            }
            cur_len = cur_len + add_gap + mw
        end
        if #cur_line > 0 then lines[#lines + 1] = cur_line end

        local line_cross = {}
        local total_cross = 0.0
        for li = 1, #lines do
            local ln = lines[li]
            local max_c = 0.0
            for j = 1, #ln do
                if ln[j].cross > max_c then max_c = ln[j].cross end
            end
            if #lines == 1 and (align == "stretch" or max_c == 0.0) then
                max_c = cross_cap
            end
            line_cross[li] = max_c
            total_cross = total_cross + max_c
        end
        if #lines > 1 then total_cross = total_cross + gap_c * (#lines - 1) end

        local cross_cursor = 0.0
        local cross_extra_gap = gap_c
        local ac = opts.align_content or "start"
        if #lines > 1 and cross_cap > total_cross then
            local free_c = cross_cap - total_cross
            if ac == "center" then cross_cursor = free_c * 0.5
            elseif ac == "end" then cross_cursor = free_c
            elseif ac == "space_between" then cross_extra_gap = gap_c + free_c / (#lines - 1)
            elseif ac == "stretch" then
                local add_each = free_c / #lines
                for li = 1, #lines do line_cross[li] = line_cross[li] + add_each end
            end
        elseif #lines == 1 then
            line_cross[1] = cross_cap
        end

        local out = {}
        for li = 1, #lines do
            local ln = lines[li]
            local k = #ln
            local sum_m = gap_m * max_safe(0, k - 1)
            local sum_grow, sum_shrink = 0.0, 0.0
            for j = 1, k do
                sum_m = sum_m + ln[j].main
                sum_grow = sum_grow + ln[j].grow
                sum_shrink = sum_shrink + ln[j].shrink * max_safe(ln[j].main, 1.0)
            end
            local free_m = main_cap - sum_m
            if free_m > 1e-6 and sum_grow > 1e-9 then
                for j = 1, k do
                    if ln[j].grow > 0.0 then
                        ln[j].main = clamp(ln[j].main + free_m * (ln[j].grow / sum_grow), ln[j].min_m, ln[j].max_m)
                    end
                end
            elseif free_m < -1e-6 and sum_shrink > 1e-9 then
                for j = 1, k do
                    local wf = ln[j].shrink * max_safe(ln[j].main, 1.0)
                    if wf > 0.0 then
                        ln[j].main = clamp(ln[j].main + free_m * (wf / sum_shrink), ln[j].min_m, ln[j].max_m)
                    end
                end
            end

            -- Recompute exact used main length after grow/shrink clamping
            local used_m = gap_m * max_safe(0, k - 1)
            for j = 1, k do used_m = used_m + ln[j].main end
            local rem_m = max_safe(0.0, main_cap - used_m)
            local main_pos = 0.0
            local step_gap = gap_m
            if justify == "center" then main_pos = rem_m * 0.5
            elseif justify == "end" then main_pos = rem_m
            elseif justify == "space_between" and k > 1 then step_gap = gap_m + rem_m / (k - 1)
            elseif justify == "space_around" and k > 0 then
                local slot = rem_m / k; main_pos = slot * 0.5; step_gap = gap_m + slot
            elseif justify == "space_evenly" and k > 0 then
                local slot = rem_m / (k + 1); main_pos = slot; step_gap = gap_m + slot
            end

            local lc = line_cross[li]
            for jj = 1, k do
                local e = ln[is_rev and (k - jj + 1) or jj]
                local a_self = e.item.align_self or align
                local c_sz = e.cross
                local c_off = 0.0
                if a_self == "stretch" then
                    c_sz = clamp(lc, e.min_c, e.max_c)
                elseif a_self == "center" then
                    c_off = (lc - c_sz) * 0.5
                elseif a_self == "end" then
                    c_off = lc - c_sz
                end
                local rx, ry, rw, rh
                if is_row then
                    rx, ry, rw, rh = cx + main_pos, cy + cross_cursor + c_off, e.main, c_sz
                else
                    rx, ry, rw, rh = cx + cross_cursor + c_off, cy + main_pos, c_sz, e.main
                end
                out[e.idx] = { x = rx, y = ry, w = rw, h = rh }
                main_pos = main_pos + e.main + step_gap
            end
            cross_cursor = cross_cursor + lc + cross_extra_gap
        end
        return out
    end

    -- 2D Grid Solver (fixed px + fractional "fr" tracks, spans, gaps, padding)
    local function solve_tracks(spec, count_fallback, avail, gap)
        local n, fixed, fr = 0, {}, {}
        if raw_type(spec) == "table" and #spec > 0 then
            n = #spec
            for i = 1, n do
                local v = spec[i]
                if raw_type(v) == "number" then
                    fixed[i] = max_safe(v, 0.0); fr[i] = 0.0
                elseif raw_type(v) == "string" then
                    local num = tonumber(v:match("^([%d%.]+)%s*fr$"))
                    if num then fixed[i] = 0.0; fr[i] = max_safe(num, 0.0)
                    else fixed[i] = max_safe(tonumber(v) or 0.0, 0.0); fr[i] = 0.0 end
                else
                    fixed[i] = 0.0; fr[i] = 1.0
                end
            end
        else
            n = max_safe(math_floor(safe_num(spec or count_fallback, 1)), 1)
            for i = 1, n do fixed[i] = 0.0; fr[i] = 1.0 end
        end
        local used, sum_fr = gap * max_safe(0, n - 1), 0.0
        for i = 1, n do used = used + fixed[i]; sum_fr = sum_fr + fr[i] end
        local free = max_safe(0.0, avail - used)
        local sizes, pos = {}, {}
        local cur = 0.0
        for i = 1, n do
            local sz = fixed[i] + ((sum_fr > 1e-9 and fr[i] > 0.0) and (free * fr[i] / sum_fr) or 0.0)
            pos[i] = cur; sizes[i] = sz
            cur = cur + sz + gap
        end
        return n, pos, sizes
    end

    function layout2d.grid(container, items, opts)
        if raw_type(items) ~= "table" or #items == 0 then return {} end
        opts = opts or {}
        local gap = safe_num(opts.gap, 0.0)
        local cg = safe_num(opts.col_gap, gap)
        local rg = safe_num(opts.row_gap, gap)
        local pt, pr, pb, pl = read_padding(opts.padding)
        local cx = safe_num(container and container.x, 0.0) + pl
        local cy = safe_num(container and container.y, 0.0) + pt
        local cw = max_safe(0.0, safe_num(container and container.w, 100.0) - pl - pr)
        local ch = max_safe(0.0, safe_num(container and container.h, 100.0) - pt - pb)

        local n = #items
        local ncols, col_x, col_w = solve_tracks(opts.cols, math_ceil(math_sqrt(n)), cw, cg)
        -- Auto-place items with span occupancy grid
        local occ = {}
        local placements, max_row = {}, 1
        local cur_r, cur_c = 1, 1
        for i = 1, n do
            local it = items[i] or {}
            local cs = math_floor(clamp(safe_num(it.col_span, 1), 1, ncols))
            local rs = max_safe(math_floor(safe_num(it.row_span, 1)), 1)
            local placed = false
            while not placed do
                if cur_c + cs - 1 > ncols then cur_c = 1; cur_r = cur_r + 1 end
                local ok = true
                for dr = 0, rs - 1 do
                    for dc = 0, cs - 1 do
                        if occ[(cur_r + dr) * 1024 + (cur_c + dc)] then ok = false; break end
                    end
                    if not ok then break end
                end
                if ok then
                    for dr = 0, rs - 1 do
                        for dc = 0, cs - 1 do occ[(cur_r + dr) * 1024 + (cur_c + dc)] = true end
                    end
                    placements[i] = { r = cur_r, c = cur_c, rs = rs, cs = cs, item = it }
                    if cur_r + rs - 1 > max_row then max_row = cur_r + rs - 1 end
                    cur_c = cur_c + cs
                    placed = true
                else
                    cur_c = cur_c + 1
                end
            end
        end
        local _, row_y, row_h = solve_tracks(opts.rows, max_row, ch, rg)
        local out = {}
        for i = 1, n do
            local pl_i = placements[i]
            local x0 = cx + col_x[pl_i.c]
            local y0 = cy + (row_y[pl_i.r] or 0.0)
            local w = 0.0
            for dc = 0, pl_i.cs - 1 do w = w + col_w[pl_i.c + dc] end
            w = w + cg * (pl_i.cs - 1)
            local h = 0.0
            for dr = 0, pl_i.rs - 1 do h = h + (row_h[pl_i.r + dr] or 0.0) end
            h = h + rg * (pl_i.rs - 1)
            out[i] = { x = x0, y = y0, w = w, h = h }
        end
        return out
    end

    -- 2D Anchor & Edge-Constraint Layout Solver (Figma/AE/Unity style)
    function layout2d.anchor(container, items)
        if raw_type(items) ~= "table" or #items == 0 then return {} end
        local cx = safe_num(container and container.x, 0.0)
        local cy = safe_num(container and container.y, 0.0)
        local cw = max_safe(0.0, safe_num(container and container.w, 100.0))
        local ch = max_safe(0.0, safe_num(container and container.h, 100.0))
        local out = {}
        for i = 1, #items do
            local it = items[i] or {}
            local rx, ry, rw, rh = cx, cy, cw, ch
            if it.ref and out[it.ref] then
                local rf = out[it.ref]
                rx, ry, rw, rh = rf.x, rf.y, rf.w, rf.h
            end
            local x, y, w, h
            if it.left ~= nil and it.right ~= nil then
                x = rx + safe_num(it.left, 0.0)
                w = max_safe(0.0, rw - safe_num(it.left, 0.0) - safe_num(it.right, 0.0))
            elseif it.left ~= nil then
                w = max_safe(0.0, safe_num(it.w, 0.0))
                x = rx + safe_num(it.left, 0.0)
            elseif it.right ~= nil then
                w = max_safe(0.0, safe_num(it.w, 0.0))
                x = rx + rw - safe_num(it.right, 0.0) - w
            else
                w = it.stretch_x and rw or max_safe(0.0, safe_num(it.w, 0.0))
                local ax = safe_num(it.ax, 0.5)
                local px = safe_num(it.px, ax)
                x = rx + rw * ax - w * px + safe_num(it.ox, 0.0)
            end
            if it.top ~= nil and it.bottom ~= nil then
                y = ry + safe_num(it.top, 0.0)
                h = max_safe(0.0, rh - safe_num(it.top, 0.0) - safe_num(it.bottom, 0.0))
            elseif it.top ~= nil then
                h = max_safe(0.0, safe_num(it.h, 0.0))
                y = ry + safe_num(it.top, 0.0)
            elseif it.bottom ~= nil then
                h = max_safe(0.0, safe_num(it.h, 0.0))
                y = ry + rh - safe_num(it.bottom, 0.0) - h
            else
                h = it.stretch_y and rh or max_safe(0.0, safe_num(it.h, 0.0))
                local ay = safe_num(it.ay, 0.5)
                local py = safe_num(it.py, ay)
                y = ry + rh * ay - h * py + safe_num(it.oy, 0.0)
            end
            if it.edge == "right" and it.ref and out[it.ref] then
                x = rx + rw + safe_num(it.gap, 0.0)
            elseif it.edge == "left" and it.ref and out[it.ref] then
                x = rx - w - safe_num(it.gap, 0.0)
            elseif it.edge == "bottom" and it.ref and out[it.ref] then
                y = ry + rh + safe_num(it.gap, 0.0)
            elseif it.edge == "top" and it.ref and out[it.ref] then
                y = ry - h - safe_num(it.gap, 0.0)
            end
            out[i] = { x = x, y = y, w = w, h = h }
        end
        return out
    end

    B.layout2d = layout2d
end

-- ============================================================================
-- 24. Exact 2D Visibility Polygon, Multi-Scale Truchet, Penrose P2/P3 Tiling
--     & Secondary-Motion MG Helpers (B.geom2d_extra)
-- ============================================================================

do
    local geom2d_extra = {}

    local function read_seg(s)
        if raw_type(s[1]) == "table" then
            return safe_num(s[1][1] or s[1].x, 0.0), safe_num(s[1][2] or s[1].y, 0.0),
                   safe_num(s[2][1] or s[2].x, 0.0), safe_num(s[2][2] or s[2].y, 0.0)
        end
        return safe_num(s[1], 0.0), safe_num(s[2], 0.0), safe_num(s[3], 0.0), safe_num(s[4], 0.0)
    end

    -- Exact 2D Visibility Polygon from origin (ox, oy) given obstacle segments
    -- segments: {{x1,y1, x2,y2}, ...} or {{{x1,y1},{x2,y2}}, ...}
    -- max_radius: optional bounding box half-extent around origin (ensures closed visibility hull)
    function geom2d_extra.visibility_poly(ox, oy, segments, max_radius)
        local x0, y0 = safe_num(ox, 0.0), safe_num(oy, 0.0)
        local sx1, sy1, sx2, sy2, sn = {}, {}, {}, {}, 0
        local max_d = 0.0
        if raw_type(segments) == "table" then
            for i = 1, #segments do
                local ax, ay, bx, by = read_seg(segments[i])
                if (bx - ax) * (bx - ax) + (by - ay) * (by - ay) > 1e-12 then
                    sn = sn + 1
                    sx1[sn], sy1[sn], sx2[sn], sy2[sn] = ax, ay, bx, by
                    local da = math_max(math_abs(ax - x0), math_abs(ay - y0))
                    local db = math_max(math_abs(bx - x0), math_abs(by - y0))
                    if da > max_d then max_d = da end
                    if db > max_d then max_d = db end
                end
            end
        end
        local R = (max_radius ~= nil) and max_safe(safe_num(max_radius, 1000.0), 1e-3) or max_safe(max_d * 2.0 + 100.0, 1000.0)
        local b_segs = {
            { x0 - R, y0 - R, x0 + R, y0 - R },
            { x0 + R, y0 - R, x0 + R, y0 + R },
            { x0 + R, y0 + R, x0 - R, y0 + R },
            { x0 - R, y0 + R, x0 - R, y0 - R },
        }
        for i = 1, 4 do
            sn = sn + 1
            sx1[sn], sy1[sn], sx2[sn], sy2[sn] = b_segs[i][1], b_segs[i][2], b_segs[i][3], b_segs[i][4]
        end

        -- Collect unique endpoint + segment-intersection ray angles
        local angles, an = {}, 0
        local function push_pt(px, py)
            local a = math_atan2(py - y0, px - x0)
            an = an + 1; angles[an] = a - 1e-5
            an = an + 1; angles[an] = a
            an = an + 1; angles[an] = a + 1e-5
        end
        for i = 1, sn do
            push_pt(sx1[i], sy1[i])
            push_pt(sx2[i], sy2[i])
        end
        -- Include segment-segment crossings so intersecting walls never leak light
        if sn <= 256 then
            for i = 1, sn - 1 do
                local ax, ay, bx, by = sx1[i], sy1[i], sx2[i], sy2[i]
                local dax, day = bx - ax, by - ay
                for j = i + 1, sn do
                    local cx, cy, dx, dy = sx1[j], sy1[j], sx2[j], sy2[j]
                    local dcx, dcy = dx - cx, dy - cy
                    local den = dax * dcy - day * dcx
                    if math_abs(den) > 1e-12 then
                        local rx, ry = cx - ax, cy - ay
                        local t = (rx * dcy - ry * dcx) / den
                        local u = (rx * day - ry * dax) / den
                        if t > 1e-7 and t < 1.0 - 1e-7 and u > 1e-7 and u < 1.0 - 1e-7 then
                            push_pt(ax + dax * t, ay + day * t)
                        end
                    end
                end
            end
        end

        tbl_sort(angles)
        local hits, hn = {}, 0
        local prev_ang = -1e9
        for k = 1, an do
            local ang = angles[k]
            if ang - prev_ang > 1e-7 then
                prev_ang = ang
                local rdx, rdy = math_cos(ang), math_sin(ang)
                local best_t = math_huge
                for i = 1, sn do
                    local ax, ay = sx1[i] - x0, sy1[i] - y0
                    local ex, ey = sx2[i] - sx1[i], sy2[i] - sy1[i]
                    local den = rdx * ey - rdy * ex
                    if math_abs(den) > 1e-12 then
                        local t = (ax * ey - ay * ex) / den
                        local u = (ax * rdy - ay * rdx) / den
                        if t >= 0.0 and t < best_t and u >= -1e-7 and u <= 1.0 + 1e-7 then
                            best_t = t
                        end
                    end
                end
                if best_t < math_huge then
                    local hx, hy = x0 + rdx * best_t, y0 + rdy * best_t
                    if hn == 0 or (hx - hits[hn][1]) * (hx - hits[hn][1]) + (hy - hits[hn][2]) * (hy - hits[hn][2]) > 1e-6 then
                        hn = hn + 1
                        hits[hn] = { hx, hy }
                    end
                end
            end
        end
        if hn > 2 and (hits[hn][1] - hits[1][1]) * (hits[hn][1] - hits[1][1]) + (hits[hn][2] - hits[1][2]) * (hits[hn][2] - hits[1][2]) <= 1e-6 then
            hits[hn] = nil
        end
        return hits
    end

    -- Multi-Scale Carlson Truchet Tiling (deterministic quadtree with guaranteed parity continuity)
    local function hash_u01(x, y, lvl, seed)
        local h = math_sin(x * 12.9898 + y * 78.233 + lvl * 37.719 + seed * 19.193) * 43758.5453123
        return h - math_floor(h)
    end

    function geom2d_extra.truchet_multiscale(x0, y0, size, max_depth, seed, split_prob)
        local bx, by = safe_num(x0, 0.0), safe_num(y0, 0.0)
        local sz = max_safe(safe_num(size, 256.0), 1e-3)
        local md = math_floor(clamp(safe_num(max_depth, 3), 0, 6))
        local sd = safe_num(seed, 42.0)
        local prob = clamp(safe_num(split_prob, 0.55), 0.0, 1.0)
        local tiles, tn = {}, 0
        local function rec(x, y, s, depth, ix, iy)
            local r = hash_u01(ix, iy, depth, sd)
            if depth < md and (depth == 0 or r < prob) then
                local hs = s * 0.5
                rec(x,      y,      hs, depth + 1, ix * 2,     iy * 2)
                rec(x + hs, y,      hs, depth + 1, ix * 2 + 1, iy * 2)
                rec(x,      y + hs, hs, depth + 1, ix * 2,     iy * 2 + 1)
                rec(x + hs, y + hs, hs, depth + 1, ix * 2 + 1, iy * 2 + 1)
            else
                local m_r = hash_u01(ix + 13, iy + 29, depth + 7, sd)
                local rot = math_floor(hash_u01(ix + 5, iy + 11, depth + 3, sd) * 4.0) % 4
                local motif = (m_r < 0.55) and "arcs" or ((m_r < 0.78) and "cross" or ((m_r < 0.90) and "bars" or "fslash"))
                tn = tn + 1
                tiles[tn] = {
                    x = x, y = y, size = s, level = depth,
                    motif = motif, rot = rot, parity = (depth % 2),
                }
            end
        end
        rec(bx, by, sz, 0, 0, 0)
        return tiles
    end

    -- Exact Penrose P3 (Rhombus) & P2 (Kite/Dart) Aperiodic Tiling via Robinson Triangle Deflation
    function geom2d_extra.penrose_tiling(mode, radius, subdivisions)
        local is_p2 = (mode == "P2" or mode == "p2" or mode == "kite_dart")
        local R = max_safe(safe_num(radius, 200.0), 1.0)
        local subs = math_floor(clamp(safe_num(subdivisions, 4), 0, 7))
        local inv_phi = 1.0 / PHI
        -- Build 10-triangle wheel: { kind (0=acute/thin, 1=obtuse/thick), ax,ay, bx,by, cx,cy }
        local tris = {}
        for i = 0, 9 do
            local a1 = (2 * i - 1) * PI / 10.0
            local a2 = (2 * i + 1) * PI / 10.0
            local bx, by = R * math_cos(a1), R * math_sin(a1)
            local cx, cy = R * math_cos(a2), R * math_sin(a2)
            if (i % 2) == 0 then bx, by, cx, cy = cx, cy, bx, by end
            tris[i + 1] = { 0, 0.0, 0.0, bx, by, cx, cy }
        end
        for _ = 1, subs do
            local nxt, nn = {}, 0
            for i = 1, #tris do
                local t = tris[i]
                local k, ax, ay, bx, by, cx, cy = t[1], t[2], t[3], t[4], t[5], t[6], t[7]
                if not is_p2 then
                    -- P3 Rhombus deflation
                    if k == 0 then
                        local px = ax + (bx - ax) * inv_phi
                        local py = ay + (by - ay) * inv_phi
                        nn = nn + 1; nxt[nn] = { 0, cx, cy, px, py, bx, by }
                        nn = nn + 1; nxt[nn] = { 1, px, py, cx, cy, ax, ay }
                    else
                        local qx = bx + (ax - bx) * inv_phi
                        local qy = by + (ay - by) * inv_phi
                        local rx = bx + (cx - bx) * inv_phi
                        local ry = by + (cy - by) * inv_phi
                        nn = nn + 1; nxt[nn] = { 1, rx, ry, cx, cy, ax, ay }
                        nn = nn + 1; nxt[nn] = { 1, qx, qy, rx, ry, bx, by }
                        nn = nn + 1; nxt[nn] = { 0, rx, ry, qx, qy, ax, ay }
                    end
                else
                    -- P2 Kite/Dart deflation
                    if k == 0 then
                        local qx = ax + (bx - ax) * inv_phi
                        local qy = ay + (by - ay) * inv_phi
                        local rx = bx + (cx - bx) * inv_phi
                        local ry = by + (cy - by) * inv_phi
                        nn = nn + 1; nxt[nn] = { 1, rx, ry, qx, qy, bx, by }
                        nn = nn + 1; nxt[nn] = { 0, qx, qy, ax, ay, rx, ry }
                        nn = nn + 1; nxt[nn] = { 0, cx, cy, ax, ay, rx, ry }
                    else
                        local px = cx + (ax - cx) * inv_phi
                        local py = cy + (ay - cy) * inv_phi
                        nn = nn + 1; nxt[nn] = { 1, bx, by, px, py, ax, ay }
                        nn = nn + 1; nxt[nn] = { 0, px, py, cx, cy, bx, by }
                    end
                end
            end
            tris = nxt
        end
        -- Pair half-triangles across their mirror edge (A-C for P3, B-C or A-B for P2) into 4-vertex quads
        local buckets, out, on = {}, {}, 0
        local function key_edge(x1, y1, x2, y2)
            local mx = math_floor((x1 + x2) * 500.0 + 0.5)
            local my = math_floor((y1 + y2) * 500.0 + 0.5)
            return mx * 10000003 + my
        end
        for i = 1, #tris do
            local t = tris[i]
            local k, ax, ay, bx, by, cx, cy = t[1], t[2], t[3], t[4], t[5], t[6], t[7]
            local ek = is_p2 and key_edge(ax, ay, bx, by) or key_edge(bx, by, cx, cy)
            local mate = buckets[ek]
            if mate and mate[1] == k then
                buckets[ek] = nil
                local verts
                if not is_p2 then
                    verts = { { ax, ay }, { bx, by }, { mate[2], mate[3] }, { cx, cy } }
                else
                    verts = { { ax, ay }, { cx, cy }, { bx, by }, { mate[6], mate[7] } }
                end
                local qcx = 0.25 * (verts[1][1] + verts[2][1] + verts[3][1] + verts[4][1])
                local qcy = 0.25 * (verts[1][2] + verts[2][2] + verts[3][2] + verts[4][2])
                on = on + 1
                out[on] = {
                    kind = is_p2 and ((k == 0) and "kite" or "dart") or ((k == 0) and "thin" or "thick"),
                    verts = verts, cx = qcx, cy = qcy,
                }
            else
                buckets[ek] = t
            end
        end
        -- Emit unpaired boundary half-triangles cleanly so border is complete
        for _, t in pairs(buckets) do
            local k, ax, ay, bx, by, cx, cy = t[1], t[2], t[3], t[4], t[5], t[6], t[7]
            on = on + 1
            out[on] = {
                kind = is_p2 and ((k == 0) and "kite_half" or "dart_half") or ((k == 0) and "thin_half" or "thick_half"),
                verts = { { ax, ay }, { bx, by }, { cx, cy } },
                cx = (ax + bx + cx) * INV_3, cy = (ay + by + cy) * INV_3,
            }
        end
        return out
    end

    -- Secondary-Motion MG Helpers
    -- Area-preserving Squash & Stretch: supports (speed, amt, max_s) OR (vx, vy, amt, max_s) OR ({vx,vy}, amt, max_s)
    function geom2d_extra.squash_stretch(a, b, c, d)
        local spd, ang, amt, max_s
        if raw_type(a) == "table" then
            local vx, vy = safe_num(a[1] or a.x, 0.0), safe_num(a[2] or a.y, 0.0)
            spd = math_sqrt(vx * vx + vy * vy)
            ang = math_atan2(vy, vx)
            amt = max_safe(safe_num(b, 0.01), 0.0)
            max_s = max_safe(safe_num(c, 2.0), 1.0)
            local sx = clamp(1.0 + spd * amt, 1.0 / max_s, max_s)
            return sx, 1.0 / sx, ang
        elseif c ~= nil then
            local vx, vy = safe_num(a, 0.0), safe_num(b, 0.0)
            spd = math_sqrt(vx * vx + vy * vy)
            ang = math_atan2(vy, vx)
            amt = max_safe(safe_num(c, 0.01), 0.0)
            max_s = max_safe(safe_num(d, 2.0), 1.0)
            local sx = clamp(1.0 + spd * amt, 1.0 / max_s, max_s)
            return sx, 1.0 / sx, ang
        else
            spd = math_abs(safe_num(a, 0.0))
            amt = max_safe(safe_num(b, 0.01), 0.0)
            max_s = 2.5
            local sx = clamp(1.0 + spd * amt, 1.0 / max_s, max_s)
            return sx, 1.0 / sx
        end
    end

    -- Overlapping-Action Follow-Through Solver (spring-coupled delay chain over scalar sequence or node states)
    function geom2d_extra.follow_through(vals, delay, spr, zeta, dt)
        if raw_type(vals) ~= "table" or #vals == 0 then return {} end
        local n = #vals
        local dly = max_safe(safe_num(delay, 0.05), 0.0)
        local freq = max_safe(safe_num(spr, 3.0), 0.1)
        local z = max_safe(safe_num(zeta, 0.55), 0.05)
        local step_dt = max_safe(safe_num(dt, 1.0 / 60.0), 1e-4)
        local out = {}
        local y, v = safe_num(vals[1], 0.0), 0.0
        out[1] = y
        local lag_idx = math_floor(dly / step_dt + 0.5)
        for i = 2, n do
            local src_i = clamp(i - lag_idx, 1, n)
            local target = safe_num(vals[src_i], y)
            y, v = B.spring.step(y, v, target, step_dt, freq, z, 0.0, 0.0)
            out[i] = y
        end
        return out
    end

    -- Analytical Damped-Harmonic Overshoot Ease (exact 0 at t=0, overshoots > 1, settles cleanly to 1 at t=1)
    function geom2d_extra.overshoot_ease(t, freq, decay, amp)
        local u = saturate(safe_num(t, 0.0))
        if u <= 0.0 then return 0.0 end
        if u >= 1.0 then return 1.0 end
        local f = max_safe(safe_num(freq, 2.2), 0.25)
        local d = max_safe(safe_num(decay, 4.5), 0.1)
        local a = max_safe(safe_num(amp, 1.0), 0.0)
        local base = 1.0 - (1.0 - u) * (1.0 - u) * (1.0 - u)
        local env = math_exp(-d * u) * (1.0 - u)
        local osc = math_sin(u * f * TWO_PI) * env * 0.25 * a
        return base + osc
    end

    -- AE-Expression Style Smooth Multi-Octave Wiggle (deterministic, frame-scrub safe)
    function geom2d_extra.wiggle(t, freq, amp, octaves, amp_mult, seed)
        local tm = safe_num(t, 0.0)
        local f = max_safe(safe_num(freq, 2.0), 1e-4)
        local a = safe_num(amp, 10.0)
        local oct = math_floor(clamp(safe_num(octaves, 2), 1, 8))
        local am = clamp(safe_num(amp_mult, 0.5), 0.0, 1.0)
        local sd = safe_num(seed, 0.0)
        local sum, cur_a, cur_f, norm = 0.0, 1.0, f, 0.0
        for o = 1, oct do
            local v = B.simplex2s_2d(tm * cur_f + sd * 13.37, o * 17.13 + sd * 7.11)
            sum = sum + v * cur_a
            norm = norm + cur_a
            cur_a = cur_a * am
            cur_f = cur_f * 2.0
        end
        return (norm > 1e-9) and (a * sum / norm) or 0.0
    end

    -- 2D Path-Follow with Auto-Tangent Orientation & Curvature-Driven Banking
    function geom2d_extra.path_follow_2d(pts, t, closed, bank_amt)
        if raw_type(pts) ~= "table" or #pts < 2 then return 0.0, 0.0, 0.0, 0.0 end
        local is_pairs = (raw_type(pts[1]) == "table")
        local n = is_pairs and #pts or math_floor(#pts * 0.5)
        if n < 2 then return 0.0, 0.0, 0.0, 0.0 end
        local m = closed and n or (n - 1)
        local cum, tot = { [0] = 0.0 }, 0.0
        local function gp(i)
            local idx = ((i - 1) % n) + 1
            if is_pairs then return safe_num(pts[idx][1] or pts[idx].x, 0.0), safe_num(pts[idx][2] or pts[idx].y, 0.0) end
            return safe_num(pts[2 * idx - 1], 0.0), safe_num(pts[2 * idx], 0.0)
        end
        for i = 1, m do
            local ax, ay = gp(i); local bx, by = gp(i + 1)
            tot = tot + math_sqrt((bx - ax) * (bx - ax) + (by - ay) * (by - ay))
            cum[i] = tot
        end
        if tot <= 1e-12 then local x, y = gp(1); return x, y, 0.0, 0.0 end
        local function sample_at(s_norm)
            local s = (closed and (s_norm % 1.0) or saturate(s_norm)) * tot
            local seg = 1
            while seg < m and cum[seg] < s do seg = seg + 1 end
            local s0, s1 = cum[seg - 1], cum[seg]
            local frac = (s1 > s0 + 1e-12) and ((s - s0) / (s1 - s0)) or 0.0
            local ax, ay = gp(seg); local bx, by = gp(seg + 1)
            return ax + (bx - ax) * frac, ay + (by - ay) * frac
        end
        local u = safe_num(t, 0.0)
        local x, y = sample_at(u)
        local eps = 1e-3
        local x1, y1 = sample_at(u - eps)
        local x2, y2 = sample_at(u + eps)
        local tx, ty = x2 - x1, y2 - y1
        local ang = math_atan2(ty, tx)
        local b_amt = safe_num(bank_amt, 0.35)
        local x0, y0 = sample_at(u - 2.0 * eps)
        local a_prev = math_atan2(y - y0, x - x0)
        local a_next = math_atan2(y2 - y, x2 - x)
        local da = ((a_next - a_prev + PI) % TWO_PI) - PI
        return x, y, ang, da * b_amt
    end

    B.geom2d_extra = geom2d_extra
end

-- ============================================================================
-- 25. Unified 2D Native Core Wrappers (with Graceful Fallbacks) & @SDF_IQ2D GPU

do
    -- 25.1 SVG Path d="..." Parser (M/m/L/l/H/h/V/v/C/c/S/s/Q/q/T/t/A/a/Z/z)
    local function svg_arc_to_pts(x1, y1, rx, ry, phi_deg, large_arc, sweep, x2, y2, tol, out)
        rx, ry = math_abs(rx), math_abs(ry)
        if rx < 1e-9 or ry < 1e-9 then out[#out + 1] = { x2, y2 }; return end
        local phi = phi_deg * DEG2RAD
        local cp, sp = math_cos(phi), math_sin(phi)
        local dx, dy = 0.5 * (x1 - x2), 0.5 * (y1 - y2)
        local x1p =  cp * dx + sp * dy
        local y1p = -sp * dx + cp * dy
        local lam = (x1p * x1p) / (rx * rx) + (y1p * y1p) / (ry * ry)
        if lam > 1.0 then local sl = math_sqrt(lam); rx, ry = rx * sl, ry * sl end
        local rx2, ry2 = rx * rx, ry * ry
        local x1p2, y1p2 = x1p * x1p, y1p * y1p
        local num = max_safe(0.0, rx2 * ry2 - rx2 * y1p2 - ry2 * x1p2)
        local den = max_safe(rx2 * y1p2 + ry2 * x1p2, 1e-18)
        local sq = math_sqrt(num / den) * ((large_arc == sweep) and -1.0 or 1.0)
        local cxp =  sq * (rx * y1p / ry)
        local cyp = -sq * (ry * x1p / rx)
        local cx = cp * cxp - sp * cyp + 0.5 * (x1 + x2)
        local cy = sp * cxp + cp * cyp + 0.5 * (y1 + y2)
        local ux, uy = (x1p - cxp) / rx, (y1p - cyp) / ry
        local vx, vy = (-x1p - cxp) / rx, (-y1p - cyp) / ry
        local th1 = math_atan2(uy, ux)
        local dth = math_atan2(ux * vy - uy * vx, ux * vx + uy * vy)
        if not sweep and dth > 0.0 then dth = dth - TWO_PI end
        if sweep and dth < 0.0 then dth = dth + TWO_PI end
        local steps = max_safe(math_ceil(math_abs(dth) * max_safe(rx, ry) / max_safe(tol * 8.0, 1.0)), 4)
        steps = min_safe(steps, 128)
        for i = 1, steps do
            local a = th1 + dth * (i / steps)
            local ex, ey = rx * math_cos(a), ry * math_sin(a)
            out[#out + 1] = { cp * ex - sp * ey + cx, sp * ex + cp * ey + cy }
        end
    end

    function B.svg_path_parse(d, flat_tol)
        if raw_type(d) ~= "string" or #d == 0 then return {} end
        local tol = max_safe(safe_num(flat_tol, 0.5), 1e-3)
        local nat = B.core()
        if nat and raw_type(nat.svg_path_parse) == "function" then
            local ok, res = pcall(nat.svg_path_parse, d, tol)
            if ok and raw_type(res) == "table" then return res end
        end
        local tokens, tn = {}, 0
        local pos, dlen = 1, #d
        while pos <= dlen do
            local b = str_byte(d, pos)
            if b == 32 or b == 9 or b == 10 or b == 13 or b == 44 then
                pos = pos + 1
            elseif (b >= 65 and b <= 90) or (b >= 97 and b <= 122) then
                tn = tn + 1; tokens[tn] = d:sub(pos, pos)
                pos = pos + 1
            else
                local s = pos
                if b == 43 or b == 45 then pos = pos + 1 end
                local has_dig = false
                while pos <= dlen do
                    local c = str_byte(d, pos)
                    if c >= 48 and c <= 57 then has_dig = true; pos = pos + 1 else break end
                end
                if pos <= dlen and str_byte(d, pos) == 46 then
                    pos = pos + 1
                    while pos <= dlen do
                        local c = str_byte(d, pos)
                        if c >= 48 and c <= 57 then has_dig = true; pos = pos + 1 else break end
                    end
                end
                if has_dig and pos <= dlen then
                    local ec = str_byte(d, pos)
                    if ec == 101 or ec == 69 then
                        local ep = pos + 1
                        if ep <= dlen and (str_byte(d, ep) == 43 or str_byte(d, ep) == 45) then ep = ep + 1 end
                        local edig = false
                        while ep <= dlen do
                            local c = str_byte(d, ep)
                            if c >= 48 and c <= 57 then edig = true; ep = ep + 1 else break end
                        end
                        if edig then pos = ep end
                    end
                end
                if has_dig then
                    tn = tn + 1; tokens[tn] = d:sub(s, pos - 1)
                else
                    pos = s + 1
                end
            end
        end
        local paths, cur = {}, nil
        local cx, cy, sx, sy = 0.0, 0.0, 0.0, 0.0
        local lcx, lcy, prev_cmd = 0.0, 0.0, ""
        local idx, cmd = 1, nil
        local function next_num()
            if idx > tn then return nil end
            local v = tonumber(tokens[idx])
            if v ~= nil then idx = idx + 1; return v end
            return nil
        end
        local function start_sub(x, y)
            cur = { { x, y }, closed = false }
            paths[#paths + 1] = cur
            cx, cy, sx, sy = x, y, x, y
        end
        local function append_poly(poly)
            if not cur then start_sub(cx, cy) end
            for i = 2, #poly do cur[#cur + 1] = poly[i] end
        end
        local guard = 0
        while idx <= tn and guard < 100000 do
            guard = guard + 1
            local t = tokens[idx]
            if t:match("^[MmLlHhVvCcSsQqTtAaZz]$") then
                cmd = t; idx = idx + 1
            elseif not cmd then
                break
            end
            local rel = (cmd == cmd:lower())
            local ucmd = cmd:upper()
            if ucmd == "Z" then
                if cur then cur.closed = true; cx, cy = sx, sy end
                prev_cmd = ucmd; cmd = nil
            elseif ucmd == "M" then
                local x, y = next_num(), next_num()
                if not x or not y then break end
                if rel then x, y = cx + x, cy + y end
                start_sub(x, y); lcx, lcy = cx, cy; prev_cmd = "M"
                cmd = rel and "l" or "L"
            elseif ucmd == "L" then
                local x, y = next_num(), next_num()
                if not x or not y then break end
                if rel then x, y = cx + x, cy + y end
                if not cur then start_sub(cx, cy) end
                cur[#cur + 1] = { x, y }; cx, cy = x, y; lcx, lcy = cx, cy; prev_cmd = "L"
            elseif ucmd == "H" then
                local x = next_num(); if not x then break end
                if rel then x = cx + x end
                if not cur then start_sub(cx, cy) end
                cur[#cur + 1] = { x, cy }; cx = x; lcx, lcy = cx, cy; prev_cmd = "H"
            elseif ucmd == "V" then
                local y = next_num(); if not y then break end
                if rel then y = cy + y end
                if not cur then start_sub(cx, cy) end
                cur[#cur + 1] = { cx, y }; cy = y; lcx, lcy = cx, cy; prev_cmd = "V"
            elseif ucmd == "C" then
                local x1,y1,x2,y2,x,y = next_num(),next_num(),next_num(),next_num(),next_num(),next_num()
                if not y then break end
                if rel then x1,y1,x2,y2,x,y = cx+x1,cy+y1,cx+x2,cy+y2,cx+x,cy+y end
                append_poly(B.bezier2.flatten(cx, cy, x1, y1, x2, y2, x, y, tol))
                lcx, lcy = x2, y2; cx, cy = x, y; prev_cmd = "C"
            elseif ucmd == "S" then
                local x2,y2,x,y = next_num(),next_num(),next_num(),next_num()
                if not y then break end
                if rel then x2,y2,x,y = cx+x2,cy+y2,cx+x,cy+y end
                local x1, y1 = cx, cy
                if prev_cmd == "C" or prev_cmd == "S" then x1, y1 = 2.0 * cx - lcx, 2.0 * cy - lcy end
                append_poly(B.bezier2.flatten(cx, cy, x1, y1, x2, y2, x, y, tol))
                lcx, lcy = x2, y2; cx, cy = x, y; prev_cmd = "S"
            elseif ucmd == "Q" then
                local x1,y1,x,y = next_num(),next_num(),next_num(),next_num()
                if not y then break end
                if rel then x1,y1,x,y = cx+x1,cy+y1,cx+x,cy+y end
                append_poly(B.bezier2.flatten(cx, cy, x1, y1, x, y, tol))
                lcx, lcy = x1, y1; cx, cy = x, y; prev_cmd = "Q"
            elseif ucmd == "T" then
                local x,y = next_num(),next_num()
                if not y then break end
                if rel then x,y = cx+x,cy+y end
                local x1, y1 = cx, cy
                if prev_cmd == "Q" or prev_cmd == "T" then x1, y1 = 2.0 * cx - lcx, 2.0 * cy - lcy end
                append_poly(B.bezier2.flatten(cx, cy, x1, y1, x, y, tol))
                lcx, lcy = x1, y1; cx, cy = x, y; prev_cmd = "T"
            elseif ucmd == "A" then
                local rx,ry,rot,la,sw,x,y = next_num(),next_num(),next_num(),next_num(),next_num(),next_num(),next_num()
                if not y then break end
                if rel then x, y = cx + x, cy + y end
                if not cur then start_sub(cx, cy) end
                svg_arc_to_pts(cx, cy, rx, ry, rot, la ~= 0, sw ~= 0, x, y, tol, cur)
                cx, cy = x, y; lcx, lcy = cx, cy; prev_cmd = "A"
            else
                break
            end
        end
        return paths
    end

    -- 25.2 Variable/Uniform Width 2D Stroke Expansion
    function B.stroke_expand_2d(pts, width, opts)
        opts = opts or {}
        local nat = B.core()
        if nat and raw_type(nat.stroke_expand_2d) == "function" then
            local ok, res = pcall(nat.stroke_expand_2d, pts, width, opts.cap or "butt", opts.join or "miter",
                safe_num(opts.miter_limit, 4.0), opts.closed and true or false)
            if ok and raw_type(res) == "table" then return res end
        end
        if raw_type(pts) ~= "table" or #pts < 2 then return { left = {}, right = {}, outline = {} } end
        local is_pairs = (raw_type(pts[1]) == "table")
        local n = is_pairs and #pts or math_floor(#pts * 0.5)
        if n < 2 then return { left = {}, right = {}, outline = {} } end
        local px, py = {}, {}
        for i = 1, n do
            px[i] = is_pairs and safe_num(pts[i][1] or pts[i].x, 0.0) or safe_num(pts[2 * i - 1], 0.0)
            py[i] = is_pairs and safe_num(pts[i][2] or pts[i].y, 0.0) or safe_num(pts[2 * i], 0.0)
        end
        local is_wtbl = (raw_type(width) == "table")
        local def_w = max_safe(safe_num(not is_wtbl and width or 2.0, 2.0), 1e-4)
        local mlim = max_safe(safe_num(opts.miter_limit, 4.0), 1.0)
        local left, right = {}, {}
        for i = 1, n do
            local hw = 0.5 * (is_wtbl and max_safe(safe_num(width[i], def_w), 1e-4) or def_w)
            local nx, ny = 0.0, 1.0
            if i == 1 then
                local dx, dy = px[2] - px[1], py[2] - py[1]
                local l = math_sqrt(dx * dx + dy * dy)
                if l > 1e-12 then nx, ny = -dy / l, dx / l end
            elseif i == n then
                local dx, dy = px[n] - px[n - 1], py[n] - py[n - 1]
                local l = math_sqrt(dx * dx + dy * dy)
                if l > 1e-12 then nx, ny = -dy / l, dx / l end
            else
                local d1x, d1y = px[i] - px[i - 1], py[i] - py[i - 1]
                local d2x, d2y = px[i + 1] - px[i], py[i + 1] - py[i]
                local l1, l2 = math_sqrt(d1x * d1x + d1y * d1y), math_sqrt(d2x * d2x + d2y * d2y)
                local n1x, n1y = (l1 > 1e-12) and (-d1y / l1) or 0.0, (l1 > 1e-12) and (d1x / l1) or 1.0
                local n2x, n2y = (l2 > 1e-12) and (-d2y / l2) or n1x, (l2 > 1e-12) and (d2x / l2) or n1y
                local bx, by = n1x + n2x, n1y + n2y
                local bl = math_sqrt(bx * bx + by * by)
                if bl > 1e-9 then
                    local scale = min_safe(mlim, 2.0 / max_safe(bl, 1e-6)) / bl
                    nx, ny = bx * scale, by * scale
                else
                    nx, ny = n1x, n1y
                end
            end
            left[i]  = { px[i] + nx * hw, py[i] + ny * hw }
            right[i] = { px[i] - nx * hw, py[i] - ny * hw }
        end
        local outline = {}
        for i = 1, n do outline[#outline + 1] = left[i] end
        for i = n, 1, -1 do outline[#outline + 1] = right[i] end
        return { left = left, right = right, outline = outline }
    end

    -- 25.3 2D FFT / IFFT / Phase Correlation (delegates to native core; Lua DFT fallback for small grids)
    local function dft1d_fallback(re, im, n, inv)
        local ore, oim = {}, {}
        local sgn = inv and 1.0 or -1.0
        local scale = inv and (1.0 / n) or 1.0
        local k0 = sgn * TWO_PI / n
        for k = 0, n - 1 do
            local sr, si = 0.0, 0.0
            local kk = k0 * k
            for j = 0, n - 1 do
                local a = kk * j
                local c, s = math_cos(a), math_sin(a)
                local xr, xi = re[j + 1], im[j + 1]
                sr = sr + xr * c - xi * s
                si = si + xr * s + xi * c
            end
            ore[k + 1] = sr * scale
            oim[k + 1] = si * scale
        end
        return ore, oim
    end

    local function fft2d_lua_fallback(re, im, w, h, inv)
        local tr, ti = {}, {}
        for y = 0, h - 1 do
            local rrow, irow = {}, {}
            local base = y * w
            for x = 1, w do rrow[x] = safe_num(re[base + x], 0.0); irow[x] = im and safe_num(im[base + x], 0.0) or 0.0 end
            local rr, ii = dft1d_fallback(rrow, irow, w, inv)
            for x = 1, w do tr[base + x] = rr[x]; ti[base + x] = ii[x] end
        end
        local ore, oim = {}, {}
        for x = 1, w do
            local rcol, icol = {}, {}
            for y = 0, h - 1 do rcol[y + 1] = tr[y * w + x]; icol[y + 1] = ti[y * w + x] end
            local rr, ii = dft1d_fallback(rcol, icol, h, inv)
            for y = 0, h - 1 do ore[y * w + x] = rr[y + 1]; oim[y * w + x] = ii[y + 1] end
        end
        return ore, oim
    end

    function B.fft2d_forward(re, im, w, h)
        local wi, hi = math_floor(safe_num(w, 0)), math_floor(safe_num(h, 0))
        if wi <= 0 or hi <= 0 or raw_type(re) ~= "table" then return nil, nil end
        local nat = B.core()
        if nat and raw_type(nat.fft2d_forward) == "function" then
            local ok, r1, r2 = pcall(nat.fft2d_forward, re, im or {}, wi, hi)
            if ok and r1 ~= nil then return r1, r2 end
        end
        if wi * hi > 4096 then return nil, nil end
        return fft2d_lua_fallback(re, im, wi, hi, false)
    end

    function B.fft2d_inverse(re, im, w, h)
        local wi, hi = math_floor(safe_num(w, 0)), math_floor(safe_num(h, 0))
        if wi <= 0 or hi <= 0 or raw_type(re) ~= "table" then return nil, nil end
        local nat = B.core()
        if nat and raw_type(nat.fft2d_inverse) == "function" then
            local ok, r1, r2 = pcall(nat.fft2d_inverse, re, im or {}, wi, hi)
            if ok and r1 ~= nil then return r1, r2 end
        end
        if wi * hi > 4096 then return nil, nil end
        return fft2d_lua_fallback(re, im, wi, hi, true)
    end

    function B.phase_corr_2d(imgA, imgB, w, h)
        local wi, hi = math_floor(safe_num(w, 0)), math_floor(safe_num(h, 0))
        if wi <= 0 or hi <= 0 or not imgA or not imgB then return 0.0, 0.0, 0.0 end
        local nat = B.core()
        if nat and raw_type(nat.phase_corr_2d) == "function" then
            local ok, dx, dy, resp = pcall(nat.phase_corr_2d, imgA, imgB, wi, hi)
            if ok and dx ~= nil then
                if raw_type(dx) == "table" then return dx.dx or dx[1] or 0.0, dx.dy or dx[2] or 0.0, dx.response or dx[3] or 0.0 end
                return dx, dy or 0.0, resp or 0.0
            end
        end
        if raw_type(imgA) == "table" and raw_type(imgB) == "table" and wi * hi <= 4096 then
            local ar, ai = fft2d_lua_fallback(imgA, nil, wi, hi, false)
            local br, bi = fft2d_lua_fallback(imgB, nil, wi, hi, false)
            local pr, pi = {}, {}
            for i = 1, wi * hi do
                local cr = br[i] * ar[i] + bi[i] * ai[i]
                local ci = bi[i] * ar[i] - br[i] * ai[i]
                local mag = math_sqrt(cr * cr + ci * ci)
                if mag > 1e-12 then pr[i], pi[i] = cr / mag, ci / mag else pr[i], pi[i] = 0.0, 0.0 end
            end
            local rr = fft2d_lua_fallback(pr, pi, wi, hi, true)
            local best_v, bx, by = -1e9, 0, 0
            for y = 0, hi - 1 do
                for x = 0, wi - 1 do
                    local v = rr[y * wi + x + 1]
                    if v > best_v then best_v = v; bx, by = x, y end
                end
            end
            if bx > wi * 0.5 then bx = bx - wi end
            if by > hi * 0.5 then by = by - hi end
            return bx, by, best_v
        end
        return 0.0, 0.0, 0.0
    end

    -- 25.4 2D Image Processing & CV Native Wrappers
    function B.guided_filter_2d(src, guide, w, h, radius, eps, subsample)
        local wi, hi = math_floor(safe_num(w, 0)), math_floor(safe_num(h, 0))
        if wi <= 0 or hi <= 0 or not src then return false end
        local nat = B.core()
        if nat and raw_type(nat.guided_filter_2d) == "function" then
            local ok, res = pcall(nat.guided_filter_2d, src, guide or src, wi, hi,
                math_floor(clamp(safe_num(radius, 8), 1, 128)),
                max_safe(safe_num(eps, 0.01), 1e-6),
                math_floor(clamp(safe_num(subsample, 1), 1, 8)))
            return (ok and res ~= nil and res ~= false) and res or false
        end
        return false
    end

    function B.canny_edges_2d(src, dst, w, h, low_thresh, high_thresh, sigma)
        local wi, hi = math_floor(safe_num(w, 0)), math_floor(safe_num(h, 0))
        if wi <= 0 or hi <= 0 or not src then return false end
        local nat = B.core()
        if nat and raw_type(nat.canny_edges_2d) == "function" then
            local ok, res = pcall(nat.canny_edges_2d, src, dst or src, wi, hi,
                saturate(safe_num(low_thresh, 0.1)), saturate(safe_num(high_thresh, 0.25)),
                clamp(safe_num(sigma, 1.2), 0.25, 8.0))
            return (ok and res ~= nil and res ~= false) and res or false
        end
        return false
    end

    function B.detect_features_2d(src, w, h, max_pts, quality, min_dist)
        local wi, hi = math_floor(safe_num(w, 0)), math_floor(safe_num(h, 0))
        if wi <= 0 or hi <= 0 or not src then return {} end
        local nat = B.core()
        if nat and raw_type(nat.detect_features_2d) == "function" then
            local ok, res = pcall(nat.detect_features_2d, src, wi, hi,
                math_floor(clamp(safe_num(max_pts, 256), 1, 4096)),
                clamp(safe_num(quality, 0.01), 1e-5, 0.99),
                clamp(safe_num(min_dist, 8.0), 1.0, 256.0))
            if ok and raw_type(res) == "table" then return res end
        end
        return {}
    end

    function B.ransac_homography_2d(src_pts, dst_pts, thresh, max_iters, seed)
        if raw_type(src_pts) ~= "table" or raw_type(dst_pts) ~= "table" then return nil, nil, {}, 0 end
        local th = max_safe(safe_num(thresh, 3.0), 1e-4)
        local iters = math_floor(clamp(safe_num(max_iters, 200), 1, 4000))
        local nat = B.core()
        if nat and raw_type(nat.ransac_homography_2d) == "function" then
            local ok, H, Hinv, inl, cnt = pcall(nat.ransac_homography_2d, src_pts, dst_pts, th, iters, safe_num(seed, 1337))
            if ok and raw_type(H) == "table" then return H, Hinv, inl, cnt end
        end
        local is_p = (raw_type(src_pts[1]) == "table")
        local n = is_p and min_safe(#src_pts, #dst_pts) or math_floor(min_safe(#src_pts, #dst_pts) * 0.5)
        if n < 4 then return nil, nil, {}, 0 end
        local sx, sy, dx, dy = {}, {}, {}, {}
        for i = 1, n do
            sx[i] = is_p and safe_num(src_pts[i][1] or src_pts[i].x, 0.0) or safe_num(src_pts[2 * i - 1], 0.0)
            sy[i] = is_p and safe_num(src_pts[i][2] or src_pts[i].y, 0.0) or safe_num(src_pts[2 * i], 0.0)
            dx[i] = is_p and safe_num(dst_pts[i][1] or dst_pts[i].x, 0.0) or safe_num(dst_pts[2 * i - 1], 0.0)
            dy[i] = is_p and safe_num(dst_pts[i][2] or dst_pts[i].y, 0.0) or safe_num(dst_pts[2 * i], 0.0)
        end
        if n == 4 then
            local H, Hinv = B.solve_homography_dlt(sx[1],sy[1],sx[2],sy[2],sx[3],sy[3],sx[4],sy[4],
                                                   dx[1],dy[1],dx[2],dy[2],dx[3],dy[3],dx[4],dy[4])
            return H, Hinv, { 1, 2, 3, 4 }, H and 4 or 0
        end
        local st = math_floor(safe_num(seed, 1337)) % 2147483647
        if st <= 0 then st = 1337 end
        local function rng_idx()
            st = (st * 48271) % 2147483647
            return (st % n) + 1
        end
        local best_H, best_Hinv, best_inliers, best_cnt = nil, nil, {}, 0
        local th2 = th * th
        for _ = 1, iters do
            local i1 = rng_idx()
            local i2 = rng_idx(); while i2 == i1 do i2 = rng_idx() end
            local i3 = rng_idx(); while i3 == i1 or i3 == i2 do i3 = rng_idx() end
            local i4 = rng_idx(); while i4 == i1 or i4 == i2 or i4 == i3 do i4 = rng_idx() end
            local H, Hinv = B.solve_homography_dlt(sx[i1],sy[i1],sx[i2],sy[i2],sx[i3],sy[i3],sx[i4],sy[i4],
                                                   dx[i1],dy[i1],dx[i2],dy[i2],dx[i3],dy[i3],dx[i4],dy[i4])
            if H then
                local inl, cnt = {}, 0
                for k = 1, n do
                    local px, py = B.homography_apply(H, sx[k], sy[k])
                    local ex, ey = px - dx[k], py - dy[k]
                    if ex * ex + ey * ey <= th2 then cnt = cnt + 1; inl[cnt] = k end
                end
                if cnt > best_cnt then best_cnt = cnt; best_H = H; best_Hinv = Hinv; best_inliers = inl end
                if best_cnt == n then break end
            end
        end
        return best_H, best_Hinv, best_inliers, best_cnt
    end

    function B.inpaint_2d(src, mask, dst, w, h, radius, method)
        local wi, hi = math_floor(safe_num(w, 0)), math_floor(safe_num(h, 0))
        if wi <= 0 or hi <= 0 or not src or not mask then return false end
        local nat = B.core()
        if nat and raw_type(nat.inpaint_2d) == "function" then
            local ok, res = pcall(nat.inpaint_2d, src, mask, dst or src, wi, hi,
                clamp(safe_num(radius, 5.0), 1.0, 32.0), method or "telea")
            return (ok and res ~= nil and res ~= false) and res or false
        end
        return false
    end

    function B.skeleton_2d(mask, dst, w, h, max_iters)
        local wi, hi = math_floor(safe_num(w, 0)), math_floor(safe_num(h, 0))
        if wi <= 0 or hi <= 0 or not mask then return false end
        local nat = B.core()
        if nat and raw_type(nat.skeleton_2d) == "function" then
            local ok, res = pcall(nat.skeleton_2d, mask, dst or mask, wi, hi,
                math_floor(clamp(safe_num(max_iters, 64), 1, 1024)))
            return (ok and res ~= nil and res ~= false) and res or false
        end
        return false
    end

    function B.seam_carve_2d(src, dst, w, h, new_w, new_h)
        local wi, hi = math_floor(safe_num(w, 0)), math_floor(safe_num(h, 0))
        local nw, nh = math_floor(safe_num(new_w, wi)), math_floor(safe_num(new_h, hi))
        if wi <= 0 or hi <= 0 or nw <= 0 or nh <= 0 or not src then return false end
        local nat = B.core()
        if nat and raw_type(nat.seam_carve_2d) == "function" then
            local ok, res = pcall(nat.seam_carve_2d, src, dst or src, wi, hi, nw, nh)
            return (ok and res ~= nil and res ~= false) and res or false
        end
        return false
    end

    -- 25.5 2D Analytical Two-Bone IK & Hinge-Limited FABRIK
    function B.ik2d_two_bone(rx, ry, tx, ty, l1, l2, bend_dir)
        local x0, y0 = safe_num(rx, 0.0), safe_num(ry, 0.0)
        local x2, y2 = safe_num(tx, 0.0), safe_num(ty, 0.0)
        local a, b = max_safe(safe_num(l1, 1.0), 1e-6), max_safe(safe_num(l2, 1.0), 1e-6)
        local sgn = (bend_dir ~= nil and bend_dir < 0) and -1.0 or 1.0
        local nat = B.core()
        if nat and raw_type(nat.ik2d_two_bone) == "function" then
            local ok, mx, my, ex, ey, a1, a2 = pcall(nat.ik2d_two_bone, x0, y0, x2, y2, a, b, sgn)
            if ok and mx ~= nil then
                if raw_type(mx) == "table" then return mx.mx or mx[1], mx.my or mx[2], mx.ex or mx[3], mx.ey or mx[4], mx.a1 or mx[5], mx.a2 or mx[6] end
                return mx, my, ex, ey, a1, a2
            end
        end
        local dx, dy = x2 - x0, y2 - y0
        local d = math_sqrt(dx * dx + dy * dy)
        local base_ang = (d > 1e-12) and math_atan2(dy, dx) or 0.0
        local d_clamped = clamp(d, math_abs(a - b) + 1e-7, a + b - 1e-7)
        local cos_alpha = clamp((a * a + d_clamped * d_clamped - b * b) / (2.0 * a * d_clamped), -1.0, 1.0)
        local a1 = base_ang + sgn * math_acos(cos_alpha)
        local mx, my = x0 + a * math_cos(a1), y0 + a * math_sin(a1)
        local a2 = math_atan2(y2 - my, x2 - mx)
        local ex, ey = mx + b * math_cos(a2), my + b * math_sin(a2)
        return mx, my, ex, ey, a1, a2
    end

    function B.ik2d_fabrik_limited(joints, target, limits, iters, tol)
        local n = raw_type(joints) == "table" and #joints or 0
        if n < 2 then return joints end
        local tx = safe_num(target and (target[1] or target.x), 0.0)
        local ty = safe_num(target and (target[2] or target.y), 0.0)
        local max_it = math_floor(clamp(safe_num(iters, 12), 1, 200))
        local eps = max_safe(safe_num(tol, 1e-3), 1e-9)
        local nat = B.core()
        if nat and raw_type(nat.ik2d_fabrik_limited) == "function" then
            local ok, res = pcall(nat.ik2d_fabrik_limited, joints, tx, ty, limits or {}, max_it, eps)
            if ok and raw_type(res) == "table" then return res end
        end
        local pts, lens = {}, {}
        for i = 1, n do pts[i] = { safe_num(joints[i][1] or joints[i].x, 0.0), safe_num(joints[i][2] or joints[i].y, 0.0) } end
        for i = 1, n - 1 do
            local dx, dy = pts[i + 1][1] - pts[i][1], pts[i + 1][2] - pts[i][2]
            lens[i] = max_safe(math_sqrt(dx * dx + dy * dy), 1e-9)
        end
        local rx, ry = pts[1][1], pts[1][2]
        local function wrap_ang(a)
            local r = (a + PI) % TWO_PI; if r < 0.0 then r = r + TWO_PI end; return r - PI
        end
        for _ = 1, max_it do
            local ex, ey = pts[n][1] - tx, pts[n][2] - ty
            if ex * ex + ey * ey <= eps * eps then break end
            pts[n][1], pts[n][2] = tx, ty
            for i = n - 1, 1, -1 do
                local dx, dy = pts[i][1] - pts[i + 1][1], pts[i][2] - pts[i + 1][2]
                local d = math_sqrt(dx * dx + dy * dy)
                if d > 1e-12 then
                    pts[i][1], pts[i][2] = pts[i + 1][1] + dx * (lens[i] / d), pts[i + 1][2] + dy * (lens[i] / d)
                else
                    pts[i][1], pts[i][2] = pts[i + 1][1] + lens[i], pts[i + 1][2]
                end
            end
            pts[1][1], pts[1][2] = rx, ry
            local prev_ang = nil
            for i = 1, n - 1 do
                local dx, dy = pts[i + 1][1] - pts[i][1], pts[i + 1][2] - pts[i][2]
                local ang = (dx * dx + dy * dy > 1e-24) and math_atan2(dy, dx) or (prev_ang or 0.0)
                if prev_ang ~= nil and raw_type(limits) == "table" and limits[i] then
                    local lim = limits[i]
                    local lo = safe_num(lim[1] or lim.min, -PI)
                    local hi = safe_num(lim[2] or lim.max,  PI)
                    local rel = clamp(wrap_ang(ang - prev_ang), lo, hi)
                    ang = prev_ang + rel
                end
                pts[i + 1][1] = pts[i][1] + lens[i] * math_cos(ang)
                pts[i + 1][2] = pts[i][2] + lens[i] * math_sin(ang)
                prev_ang = ang
            end
        end
        return pts
    end

    -- 25.6 2D Grid A* Pathfinding (binary heap fallback)
    function B.path2d_astar(grid, w, h, sx, sy, gx, gy, allow_diag)
        local wi, hi = math_floor(safe_num(w, 0)), math_floor(safe_num(h, 0))
        if wi <= 0 or hi <= 0 or raw_type(grid) ~= "table" then return {} end
        local x0, y0 = math_floor(safe_num(sx, 1)), math_floor(safe_num(sy, 1))
        local x1, y1 = math_floor(safe_num(gx, wi)), math_floor(safe_num(gy, hi))
        local diag = (allow_diag ~= false)
        local nat = B.core()
        if nat and raw_type(nat.path2d_astar) == "function" then
            local ok, res = pcall(nat.path2d_astar, grid, wi, hi, x0, y0, x1, y1, diag)
            if ok and raw_type(res) == "table" then return res end
        end
        if x0 < 1 or x0 > wi or y0 < 1 or y0 > hi or x1 < 1 or x1 > wi or y1 < 1 or y1 > hi then return {} end
        local function idx(x, y) return (y - 1) * wi + x end
        local function blocked(x, y)
            local v = grid[idx(x, y)]
            return v ~= nil and v ~= 0 and v ~= false
        end
        if blocked(x0, y0) or blocked(x1, y1) then return {} end
        local start_i, goal_i = idx(x0, y0), idx(x1, y1)
        if start_i == goal_i then return { { x0, y0 } } end
        local g_score, came, closed = { [start_i] = 0.0 }, {}, {}
        local heap_n, heap_f, hn = {}, {}, 0
        local function push(node, f)
            hn = hn + 1; local i = hn
            heap_n[i], heap_f[i] = node, f
            while i > 1 do
                local p = math_floor(i * 0.5)
                if heap_f[p] <= heap_f[i] then break end
                heap_n[p], heap_n[i] = heap_n[i], heap_n[p]
                heap_f[p], heap_f[i] = heap_f[i], heap_f[p]
                i = p
            end
        end
        local function pop()
            local top = heap_n[1]
            heap_n[1], heap_f[1] = heap_n[hn], heap_f[hn]
            heap_n[hn], heap_f[hn] = nil, nil; hn = hn - 1
            local i = 1
            while true do
                local l, r, sm = i * 2, i * 2 + 1, i
                if l <= hn and heap_f[l] < heap_f[sm] then sm = l end
                if r <= hn and heap_f[r] < heap_f[sm] then sm = r end
                if sm == i then break end
                heap_n[i], heap_n[sm] = heap_n[sm], heap_n[i]
                heap_f[i], heap_f[sm] = heap_f[sm], heap_f[i]
                i = sm
            end
            return top
        end
        local DIRS = diag
            and { {1,0,1},{-1,0,1},{0,1,1},{0,-1,1},{1,1,1.41421356},{-1,1,1.41421356},{1,-1,1.41421356},{-1,-1,1.41421356} }
            or  { {1,0,1},{-1,0,1},{0,1,1},{0,-1,1} }
        push(start_i, math_abs(x1 - x0) + math_abs(y1 - y0))
        while hn > 0 do
            local cur = pop()
            if cur == goal_i then
                local rev, rn = {}, 0
                local c = cur
                while c do
                    local cy = math_floor((c - 1) / wi) + 1
                    local cx = ((c - 1) % wi) + 1
                    rn = rn + 1; rev[rn] = { cx, cy }
                    c = came[c]
                end
                local out = {}
                for i = 1, rn do out[i] = rev[rn - i + 1] end
                return out
            end
            if not closed[cur] then
                closed[cur] = true
                local cy = math_floor((cur - 1) / wi) + 1
                local cx = ((cur - 1) % wi) + 1
                local cg = g_score[cur]
                for k = 1, #DIRS do
                    local nx, ny = cx + DIRS[k][1], cy + DIRS[k][2]
                    if nx >= 1 and nx <= wi and ny >= 1 and ny <= hi and not blocked(nx, ny) then
                        local ni = idx(nx, ny)
                        if not closed[ni] then
                            local ng = cg + DIRS[k][3]
                            if g_score[ni] == nil or ng < g_score[ni] then
                                g_score[ni] = ng; came[ni] = cur
                                local h_dx, h_dy = math_abs(x1 - nx), math_abs(y1 - ny)
                                local heur = diag and (max_safe(h_dx, h_dy) + 0.41421356 * min_safe(h_dx, h_dy)) or (h_dx + h_dy)
                                push(ni, ng + heur)
                            end
                        end
                    end
                end
            end
        end
        return {}
    end

    -- 25.7 2D Crowd ORCA Reciprocal Velocity Obstacles Step
    function B.crowd2d_orca_step(agents, dt, neighbor_dist, time_horizon)
        if raw_type(agents) ~= "table" or #agents == 0 then return {} end
        local step_dt = max_safe(safe_num(dt, 1.0 / 60.0), 1e-4)
        local ndist = max_safe(safe_num(neighbor_dist, 64.0), 1.0)
        local tau = max_safe(safe_num(time_horizon, 1.5), 0.05)
        local nat = B.core()
        if nat and raw_type(nat.crowd2d_orca_step) == "function" then
            local ok, res = pcall(nat.crowd2d_orca_step, agents, step_dt, ndist, tau)
            if ok and raw_type(res) == "table" then return res end
        end
        local n = #agents
        local inv_tau = 1.0 / tau
        local nd2 = ndist * ndist
        local out = {}
        for i = 1, n do
            local a = agents[i]
            local ax, ay = safe_num(a.x, 0.0), safe_num(a.y, 0.0)
            local avx, avy = safe_num(a.vx, 0.0), safe_num(a.vy, 0.0)
            local pv_x, pv_y = safe_num(a.pref_vx, avx), safe_num(a.pref_vy, avy)
            local ra = max_safe(safe_num(a.r, 10.0), 0.1)
            local vmax = max_safe(safe_num(a.max_speed, 200.0), 1e-3)
            local nvx, nvy = pv_x, pv_y
            for j = 1, n do
                if i ~= j then
                    local b = agents[j]
                    local rx, ry = safe_num(b.x, 0.0) - ax, safe_num(b.y, 0.0) - ay
                    local dist2 = rx * rx + ry * ry
                    if dist2 < nd2 then
                        local rb = max_safe(safe_num(b.r, 10.0), 0.1)
                        local comb_r = ra + rb
                        local rvx, rvy = avx - safe_num(b.vx, 0.0), avy - safe_num(b.vy, 0.0)
                        local ux, uy, nx, ny
                        if dist2 > comb_r * comb_r then
                            local wx, wy = rvx - rx * inv_tau, rvy - ry * inv_tau
                            local wlen = math_sqrt(wx * wx + wy * wy)
                            if wlen > 1e-9 then
                                local rad_t = comb_r * inv_tau
                                if wlen < rad_t then
                                    nx, ny = wx / wlen, wy / wlen
                                    ux, uy = nx * (rad_t - wlen), ny * (rad_t - wlen)
                                end
                            end
                        else
                            local dist = math_sqrt(max_safe(dist2, 1e-12))
                            nx, ny = -rx / dist, -ry / dist
                            local push = (comb_r - dist) / step_dt
                            ux, uy = nx * push, ny * push
                        end
                        if ux ~= nil then
                            -- Project candidate velocity onto ORCA half-plane (0.5 responsibility share)
                            local px, py = avx + 0.5 * ux, avy + 0.5 * uy
                            local pen = (nvx - px) * nx + (nvy - py) * ny
                            if pen < 0.0 then nvx, nvy = nvx - pen * nx, nvy - pen * ny end
                        end
                    end
                end
            end
            local spd = math_sqrt(nvx * nvx + nvy * nvy)
            if spd > vmax then local sc = vmax / spd; nvx, nvy = nvx * sc, nvy * sc end
            out[i] = { x = ax + nvx * step_dt, y = ay + nvy * step_dt, vx = nvx, vy = nvy }
        end
        return out
    end

    -- 25.8 2D Blue Noise Point Distribution (native Void-and-Cluster; Mitchell Best-Candidate fallback)
    function B.blue_noise_2d(w, h, n_pts, seed)
        local wi, hi = max_safe(safe_num(w, 1.0), 1e-3), max_safe(safe_num(h, 1.0), 1e-3)
        local N = math_floor(clamp(safe_num(n_pts, 64), 1, 4096))
        local sd = math_floor(safe_num(seed, 1337))
        local nat = B.core()
        if nat and raw_type(nat.blue_noise_2d) == "function" then
            local ok, res = pcall(nat.blue_noise_2d, wi, hi, N, sd)
            if ok and raw_type(res) == "table" then return res end
        end
        local st = (sd % 2147483647); if st <= 0 then st = 1337 end
        local function rng()
            st = (st * 48271) % 2147483647
            return st / 2147483647.0
        end
        local pts = {}
        local hw, hh = wi * 0.5, hi * 0.5
        for i = 1, N do
            local k_cands = min_safe(i * 2 + 4, 20)
            local best_x, best_y, best_d2 = rng() * wi, rng() * hi, -1.0
            for _ = 1, k_cands do
                local cx, cy = rng() * wi, rng() * hi
                local min_d2 = math_huge
                for j = 1, i - 1 do
                    local dx = math_abs(cx - pts[j][1]); if dx > hw then dx = wi - dx end
                    local dy = math_abs(cy - pts[j][2]); if dy > hh then dy = hi - dy end
                    local d2 = dx * dx + dy * dy
                    if d2 < min_d2 then min_d2 = d2 end
                end
                if min_d2 > best_d2 then best_d2 = min_d2; best_x, best_y = cx, cy end
            end
            pts[i] = { best_x, best_y }
        end
        return pts
    end

    -- 25.9 2D Wave Function Collapse Solver (Shannon-entropy min-cell + AC-3 propagation)
    -- rules: array of tiles { id, weight, adj = { n={...}, e={...}, s={...}, w={...} } }
    function B.wfc_2d(w, h, rules, seed, max_attempts)
        local wi, hi = math_floor(clamp(safe_num(w, 8), 1, 128)), math_floor(clamp(safe_num(h, 8), 1, 128))
        local sd = math_floor(safe_num(seed, 42))
        local att = math_floor(clamp(safe_num(max_attempts, 16), 1, 100))
        local nat = B.core()
        if nat and raw_type(nat.wfc_2d) == "function" then
            local ok, res = pcall(nat.wfc_2d, wi, hi, rules, sd, att)
            if ok and raw_type(res) == "table" then return res end
        end
        if raw_type(rules) ~= "table" or #rules == 0 then return nil end
        local K = #rules
        local weights = {}
        local allow = {} -- allow[dir][t][nt] = true; dirs 1=N(0,-1), 2=E(1,0), 3=S(0,1), 4=W(-1,0)
        local DIR_KEYS = { "n", "e", "s", "w" }
        local DX = { 0, 1, 0, -1 }
        local DY = { -1, 0, 1, 0 }
        for d = 1, 4 do allow[d] = {} end
        for t = 1, K do
            local r = rules[t] or {}
            weights[t] = max_safe(safe_num(r.weight, 1.0), 1e-4)
            local adj = r.adj or {}
            for d = 1, 4 do
                allow[d][t] = {}
                local lst = adj[DIR_KEYS[d]] or adj[d]
                if raw_type(lst) == "table" then
                    for _, nt in ipairs(lst) do allow[d][t][nt] = true end
                else
                    for nt = 1, K do allow[d][t][nt] = true end
                end
            end
        end
        local st = (sd % 2147483647); if st <= 0 then st = 42 end
        local function rng() st = (st * 48271) % 2147483647; return st / 2147483647.0 end
        local N = wi * hi
        for _ = 1, att do
            local dom, cnt = {}, {}
            for i = 1, N do
                dom[i] = {}
                for t = 1, K do dom[i][t] = true end
                cnt[i] = K
            end
            local ok_solve = true
            while true do
                local best_i, best_ent = nil, math_huge
                for i = 1, N do
                    local c = cnt[i]
                    if c == 0 then ok_solve = false; break end
                    if c > 1 then
                        local ent = c + rng() * 1e-3
                        if ent < best_ent then best_ent = ent; best_i = i end
                    end
                end
                if not ok_solve or not best_i then break end
                -- Weighted collapse
                local wsum = 0.0
                for t = 1, K do if dom[best_i][t] then wsum = wsum + weights[t] end end
                local pick, r = nil, rng() * wsum
                for t = 1, K do
                    if dom[best_i][t] then
                        r = r - weights[t]; pick = t
                        if r <= 0.0 then break end
                    end
                end
                for t = 1, K do dom[best_i][t] = (t == pick) end
                cnt[best_i] = 1
                -- AC-3 queue propagation
                local q, qh, qt = { best_i }, 1, 1
                while qh <= qt and ok_solve do
                    local ci = q[qh]; qh = qh + 1
                    local cy = math_floor((ci - 1) / wi) + 1
                    local cx = ((ci - 1) % wi) + 1
                    for d = 1, 4 do
                        local nx, ny = cx + DX[d], cy + DY[d]
                        if nx >= 1 and nx <= wi and ny >= 1 and ny <= hi then
                            local ni = (ny - 1) * wi + nx
                            local changed = false
                            for nt = 1, K do
                                if dom[ni][nt] then
                                    local supported = false
                                    for t = 1, K do
                                        if dom[ci][t] and allow[d][t][nt] then supported = true; break end
                                    end
                                    if not supported then
                                        dom[ni][nt] = false; cnt[ni] = cnt[ni] - 1; changed = true
                                    end
                                end
                            end
                            if cnt[ni] == 0 then ok_solve = false; break end
                            if changed then qt = qt + 1; q[qt] = ni end
                        end
                    end
                end
                if not ok_solve then break end
            end
            if ok_solve then
                local out = {}
                for i = 1, N do
                    for t = 1, K do if dom[i][t] then out[i] = t; break end end
                end
                return out
            end
        end
        return nil
    end

    -- 25.10 B.phys2d Namespace (Rigid Bodies + Joints + Raycast)
    local phys2d = {}
    function phys2d.available()
        local c = B.core()
        return c ~= nil and raw_type(c.phys2d_create) == "function"
    end
    function phys2d.create(scale)
        local c = B.core()
        if not (c and raw_type(c.phys2d_create) == "function") then return nil end
        local ok, h = pcall(c.phys2d_create, safe_num(scale, 1.0))
        return ok and h or nil
    end
    function phys2d.add_body(h, ...)
        local c = B.core()
        if not (c and h and raw_type(c.phys2d_add_body) == "function") then return nil end
        local ok, id = pcall(c.phys2d_add_body, h, ...)
        return ok and id or nil
    end
    function phys2d.add_polygon(h, ...)
        local c = B.core()
        if not (c and h and raw_type(c.phys2d_add_polygon) == "function") then return nil end
        local ok, id = pcall(c.phys2d_add_polygon, h, ...)
        return ok and id or nil
    end
    function phys2d.add_plane(h, ...)
        local c = B.core()
        if not (c and h and raw_type(c.phys2d_add_plane) == "function") then return nil end
        local ok, cnt = pcall(c.phys2d_add_plane, h, ...)
        return ok and cnt or nil
    end
    function phys2d.add_joint(h, ...)
        local c = B.core()
        if not (c and h and raw_type(c.phys2d_add_joint) == "function") then return nil end
        local ok, id = pcall(c.phys2d_add_joint, h, ...)
        return ok and id or nil
    end
    function phys2d.raycast(h, x0, y0, x1, y1)
        local c = B.core()
        if not (c and h and raw_type(c.phys2d_raycast) == "function") then return nil end
        local ok, res = pcall(c.phys2d_raycast, h, safe_num(x0, 0.0), safe_num(y0, 0.0), safe_num(x1, 0.0), safe_num(y1, 0.0))
        return ok and res or nil
    end
    function phys2d.step(h, target_frame, fps, substeps)
        local c = B.core()
        if not (c and h and raw_type(c.phys2d_step) == "function") then return false end
        local ok, res = pcall(c.phys2d_step, h, math_floor(safe_num(target_frame, 0)),
            clamp(safe_num(fps, 60.0), 1.0, 240.0), math_floor(clamp(safe_num(substeps, 4), 1, 32)))
        return (ok and res ~= nil and res ~= false) and res or false
    end
    function phys2d.get_bodies(h)
        local c = B.core()
        if not (c and h and raw_type(c.phys2d_get_bodies) == "function") then return {}, 0 end
        local ok, arr, cnt = pcall(c.phys2d_get_bodies, h)
        if ok and raw_type(arr) == "table" then return arr, cnt or 0 end
        return {}, 0
    end
    function phys2d.destroy(h)
        local c = B.core()
        if not (c and h and raw_type(c.phys2d_destroy) == "function") then return false end
        local ok, res = pcall(c.phys2d_destroy, h)
        return ok and (res == true) or false
    end
    B.phys2d = phys2d

    -- 25.11 GPU Dispatch Wrappers for @SDF_IQ2D@Aul2Box_Shader
    function B.sdf_iq2d_prim(target, opts)
        if not B.has_shader() then return false end
        opts = opts or {}; target = target or "object"
        local w = max_safe(1, math_floor(safe_num(opts.w or (raw_type(obj) == "table" and obj.w) or 1920, 1920)))
        local h = max_safe(1, math_floor(safe_num(opts.h or (raw_type(obj) == "table" and obj.h) or 1080, 1080)))
        local fR, fG, fB = B.hex_to_rgb(opts.fill_color or 0xffffff)
        local oR, oG, oB = B.hex_to_rgb(opts.outline_color or 0x22ccff)
        local gR, gG, gB = B.hex_to_rgb(opts.glow_color or 0x4488ff)
        B.render.pixel(obj,"sdf_iq2d_prim@SDF_IQ2D@Aul2Box_Shader", target, nil, {
            w, h, opts.shape_id or 0, opts.cx or 0.0, opts.cy or 0.0,
            (opts.rot_deg or 0.0) * DEG2RAD, opts.scale or 1.0,
            opts.p0 or 0.45, opts.p1 or 0.35, opts.p2 or 0.08, opts.p3 or -1.0,
            opts.extra0 or 0.08, opts.extra1 or 0.08,
            opts.round_rad or 0.0, opts.onion_thick or 0.0, opts.repeat_mode or 0,
            opts.repeat_p0 or 0.5, opts.repeat_p1 or 0.5,
            opts.outline_w or 0.0, opts.glow_rad or 0.0, opts.glow_int or 0.0,
            fR, fG, fB, opts.fill_alpha or 1.0,
            oR, oG, oB, gR, gG, gB, 0.0
        }, "copy", "clamp")
        return true
    end

    function B.sdf_iq2d_csg(target, opts)
        if not B.has_shader() then return false end
        opts = opts or {}; target = target or "object"
        local w = max_safe(1, math_floor(safe_num(opts.w or (raw_type(obj) == "table" and obj.w) or 1920, 1920)))
        local h = max_safe(1, math_floor(safe_num(opts.h or (raw_type(obj) == "table" and obj.h) or 1080, 1080)))
        local c1R, c1G, c1B = B.hex_to_rgb(opts.col1 or 0x44ccff)
        local c2R, c2G, c2B = B.hex_to_rgb(opts.col2 or 0xff5588)
        B.render.pixel(obj,"sdf_iq2d_csg@SDF_IQ2D@Aul2Box_Shader", target, nil, {
            w, h, opts.csg_op or 3, opts.smooth_k or 0.18, opts.steps or 4.0,
            opts.shape_a or 0, opts.ax or -0.25, opts.ay or 0.0, opts.asize_x or 0.35, opts.asize_y or 0.35, (opts.arot_deg or 0.0) * DEG2RAD,
            opts.shape_b or 1, opts.bx or 0.25, opts.by or 0.0, opts.bsize_x or 0.32, opts.bsize_y or 0.26, (opts.brot_deg or 0.0) * DEG2RAD,
            opts.bevel_w or 16.0, (opts.light_azim_deg or 45.0) * DEG2RAD, opts.spec_str or 0.5,
            c1R, c1G, c1B, c2R, c2G, c2B, 0.0, 0.0
        }, "copy", "clamp")
        return true
    end

    function B.mixbox_blend_gpu(target, src_a, src_b, opts)
        if not B.has_shader() then return false end
        opts = opts or {}; target = target or "object"; src_a = src_a or target
        local tR, tG, tB = B.hex_to_rgb(opts.tint_color or 0xfce300)
        local t2R, t2G, t2B = B.hex_to_rgb(opts.tint2_color or 0x002185)
        B.render.pixel(obj,"mixbox_spectral_blend@SDF_IQ2D@Aul2Box_Shader", target, { src_a, src_b or src_a }, {
            saturate(safe_num(opts.mix, 0.5)), src_b and 1.0 or 0.0, opts.grad_mode or 0.0,
            (opts.grad_angle_deg or 0.0) * DEG2RAD,
            tR, tG, tB, t2R, t2G, t2B, opts.strength or 1.0, 0.0
        }, "copy", "clamp")
        return true
    end

    function B.guided_filter_gpu(target, src, guide, opts)
        if not B.has_shader() then return false end
        opts = opts or {}; target = target or "object"; src = src or target
        local w = max_safe(1, math_floor(safe_num(opts.w or (raw_type(obj) == "table" and obj.w) or 1920, 1920)))
        local h = max_safe(1, math_floor(safe_num(opts.h or (raw_type(obj) == "table" and obj.h) or 1080, 1080)))
        B.render.pixel(obj,"guided_filter_2d_ps@SDF_IQ2D@Aul2Box_Shader", target, { src, guide or src }, {
            w, h, clamp(safe_num(opts.radius, 6.0), 1.0, 32.0), max_safe(safe_num(opts.eps, 0.015), 1e-5),
            guide and 1.0 or 0.0, saturate(safe_num(opts.strength, 1.0)), opts.luma_only and 1.0 or 0.0, 0.0
        }, "copy", "clamp")
        return true
    end

    function B.page_curl_lit(target, front, back, opts)
        if not B.has_shader() then return false end
        opts = opts or {}; target = target or "object"; front = front or target
        local w = max_safe(1, math_floor(safe_num(opts.w or (raw_type(obj) == "table" and obj.w) or 1920, 1920)))
        local h = max_safe(1, math_floor(safe_num(opts.h or (raw_type(obj) == "table" and obj.h) or 1080, 1080)))
        local bR, bG, bB = B.hex_to_rgb(opts.back_color or 0xd8dce8)
        B.render.pixel(obj,"page_curl_lit@SDF_IQ2D@Aul2Box_Shader", target, { front, back or front }, {
            w, h, saturate(safe_num(opts.progress, 0.35)), (opts.angle_deg or 35.0) * DEG2RAD,
            max_safe(safe_num(opts.radius_px, 64.0), 4.0), saturate(safe_num(opts.back_tint, 0.45)),
            saturate(safe_num(opts.shadow_str, 0.75)), clamp(safe_num(opts.spec_str, 0.65), 0.0, 4.0),
            back and 1.0 or 0.0, (opts.light_azim_deg or 40.0) * DEG2RAD,
            (opts.light_elev_deg or 45.0) * DEG2RAD, clamp(safe_num(opts.roughness, 0.28), 0.04, 1.0),
            clamp(safe_num(opts.ambient, 0.25), 0.0, 1.0), bR, bG, bB
        }, "copy", "clamp")
        return true
    end
end

-- Particle callbacks are registered by local scripts, never loaded from project text.
-- A source prepares an object texture, an effect modifies it before the particle draw.
B.particle_sources = {}
B.particle_effects = {}
function B.register_particle(kind, id, callback)
    local list = kind == "source" and B.particle_sources or kind == "effect" and B.particle_effects
    if not list or type(id) ~= "number" or id % 1 ~= 0 or id < 1 or id > 999 then return false end
    if callback ~= nil and type(callback) ~= "function" then return false end
    list[id] = callback
    return true
end

-- Tile boundaries are shared in source pixels. Each local rotation is about
-- the tile centre, so neither rotation nor scale changes its motion path.
function B.draw_split_tiles(o, w, h, count, transform, rows)
    o = B.bind(o)
    local size = math.max(1, math.ceil(math_max(w, h) / math_min(count, 64)))
    local nx, ny = math.ceil(w / size), math.ceil(h / size)
    if rows then
        nx, ny = math_min(w, count), math_min(h, rows)
    end
    local packed
    if nx*ny >= 8 and nx <= 64 and ny <= 64 and raw_type(o.effect) == "function" then
        local gfx = B.render.module(o,"gfx")
        if gfx and raw_type(gfx.prepare_quads) == "function" then
            packed = {}
            local n = 0
            for j = 0, ny-1 do
                for i = 0, nx-1 do
                    local x,y,z,k,rx,ry,rz,a,aspect = transform(i,j,nx,ny)
                    packed[n+1], packed[n+2], packed[n+3], packed[n+4] = x,y,z,k
                    packed[n+5], packed[n+6], packed[n+7] = rx,ry,rz
                    packed[n+8], packed[n+9] = a,aspect or 0
                    n = n+9
                end
            end
            if B.render.quads(o,0,packed,w,h,nx,ny,rows and 0 or size) then return end
            -- A rejected native draw must not evaluate a stateful transform twice.
            transform = function(i,j)
                local offset = (j*nx+i)*9
                return (table.unpack or unpack)(packed,offset+1,offset+9)
            end
        end
    end
    local batch, drawn = {}, false
    local function flush()
        if #batch == 0 then return end
        o.drawpoly(batch, 4, 1.0)
        batch, drawn = {}, true
    end
    for j = 0, ny - 1 do
        local t, b = j * size, math_min(h, (j + 1) * size)
        if rows then t, b = math_floor(j*h/ny), math_floor((j+1)*h/ny) end
        local v0, v1 = t / h, b / h
        local l = 0
        for i = 0, nx - 1 do
            local r = rows and math_floor((i+1)*w/nx) or math_min(w, (i+1)*size)
            local dx, dy, dz, zoom, rx, ry, rz, alpha, aspect = transform(i, j, nx, ny)
            if alpha > 1e-5 and zoom > 1e-5 then
                local cx, cy = (l + r - w) * 0.5 + dx, (t + b - h) * 0.5 + dy
                local a, b2, c = rx * DEG2RAD, ry * DEG2RAD, rz * DEG2RAD
                local sx, sy, sz = math_sin(a), math_sin(b2), math_sin(c)
                local ax, ay, az = math_cos(a), math_cos(b2), math_cos(c)
                local hw, hh = (r - l) * 0.5 * zoom, (b - t) * 0.5 * zoom
                if aspect and aspect ~= 0 then
                    if aspect > 0 then hw = hw * (1 - aspect) else hh = hh * (1 + aspect) end
                end
                local xx, xy, xz = hw * ay * az, hw * ay * sz, -hw * sy
                local yx, yy, yz = hh * (sx * sy * az - ax * sz), hh * (sx * sy * sz + ax * az), hh * sx * ay
                local u0, u1 = l / w, r / w
                if alpha < 1.0 then flush() end
                local n = #batch
                batch[n+1] = {cx-xx-yx, cy-xy-yy, dz-xz-yz, u0,v0}
                batch[n+2] = {cx+xx-yx, cy+xy-yy, dz+xz-yz, u1,v0}
                batch[n+3] = {cx+xx+yx, cy+xy+yy, dz+xz+yz, u1,v1}
                batch[n+4] = {cx-xx+yx, cy-xy+yy, dz-xz+yz, u0,v1}
                if alpha < 1.0 then
                    o.drawpoly(batch, 4, alpha)
                    batch, drawn = {}, true
                elseif #batch >= 1024 then flush() end
            end
            l = r
        end
    end
    flush()
    if not drawn then o.alpha = 0.0 end
end

-- GA timing is indexed by the affected layer. A control may itself be
-- inside another group, so prefer the layer that owns this effect.
local ga_plan
function B.ga_member(o, mode, first, count)
    local layer = o.layer or 1
    local idx, n = o.index or 0, math.max(1, o.num or 1)
    if mode == 2 then
        local i = layer - math.floor(first or 1)
        if i < 0 or (count and i >= count) then return idx,n,false end
        return i,math.max(1,math.floor(count or i+1)),true
    end
    local parent = o.effect_layer
    if type(parent) ~= "number" or parent < 1 or parent >= layer then
        parent = o.getoption and o.getoption("group_info",0)
    end
    if type(parent) ~= "number" or parent < 1 or parent >= layer then return idx,n,false end
    local width = tonumber((o.getvalue(parent,"グループ制御","対象レイヤー数"))) or 0
    local last = width > 0 and parent+math.floor(width)
        or math.max(layer,tonumber((o.getinfo("layer_max"))) or layer)
    if last < layer then return idx,n,false end
    -- Reuse the occupied slots for all children in this render. An empty
    -- track must neither advance timing nor reserve copies that never draw.
    if not ga_plan or ga_plan.parent~=parent or ga_plan.last~=last or
            not ga_plan:matches(o) or not ga_plan[layer] then
        local map=B.bus.stamp_render({parent=parent,last=last,total=0},o)
        for k=parent+1,last do
            if k == layer or o.getvalue("layer"..k) == true then
                map[k]=map.total
                map.total=map.total+1
            end
        end
        ga_plan=map
    end
    return ga_plan[layer],ga_plan.total,true
end

-- GA uses the same formulas for the public group panel and legacy single effects.
function B.ga_motion(host, mode, track0, track1, track2, track3, flag, opts)
    local obj = B.bind(host)
    local check = flag == 1 or flag == true
    local ga_basis = opts.basis or 0
    local ga_i, ga_n, grouped = obj.index or 0, obj.num or 1, false
    if ga_basis > 0 then
        ga_i,ga_n,grouped = B.ga_member(obj,ga_basis,opts.first,mode==7 and opts.count or nil)
    end
    local motion_time = obj.time
    local custom = opts.easing and opts.easing ~= 0
    if custom and (mode < 2 or mode > 5) then
        motion_time = B.motion_time(obj,opts.easing,opts.id,opts.slot,opts.x1,opts.y1,opts.x2,opts.y2)
    end
    local function remaining(t,dur)
        if not custom then return t end
        return B.motion_remaining(obj,t,dur,opts.easing,opts.id,opts.slot,opts.x1,opts.y1,opts.x2,opts.y2)
    end
    if mode == 0 then  -- 振り子
        obj.rz = obj.rz + math.sin((motion_time * track0 + ga_i * track2 * 0.02) * math.pi) * track1
    elseif mode == 1 then  -- 弾む
        local fps = obj.framerate
        local period = math.floor((10.0 / track0) * fps) / fps
        if period <= 1e-9 then return end
        local frac = (motion_time / period + ga_i * track3 * 0.01) % 1
        local u = (frac - 0.5) * 2.0
        local h = (1.0 - u * u) * track1
        local r = track2 * (math.pi / 180.0)
        obj.ox = obj.ox + math.sin(r) * h
        obj.oy = obj.oy - math.cos(r) * h
    elseif mode == 2 then  -- 画面外から登場
        local math_sin = math.sin
        local math_cos = math.cos
        local DEG2RAD = math.pi / 180.0
        local dur = track0
        local t
        if dur == 0 then
            return
        elseif dur < 0 then
            t = (dur - obj.time + obj.totaltime) / dur
        else
            t = (dur - obj.time) / dur
        end
        if t > 0 then
            t = remaining(t,dur)
            local r = track1
            if check then
                r = (r + obj.rand(0, 360, ga_i, 0)) % 360
            end
            local n = track2
            if n ~= n or n == math.huge or n == -math.huge or n < 1 then n = 1 elseif n > 64 then n = 64 end
            n = math.floor(n)
            local sw, sh = obj.screen_w, obj.screen_h
            local diag = math.sqrt(sw * sw + sh * sh)
            local dist = t * diag
            local blur = diag / (math.abs(dur) * 75.0)
            if blur > 100.0 then blur = 100.0 end
            if n < 2 then
                local rad = r * DEG2RAD
                obj.ox = obj.ox + math_sin(rad) * dist
                obj.oy = obj.oy - math_cos(rad) * dist
                if blur >= 1.0 then
                    B.render.effect(obj,"方向ブラー", "角度", r, "範囲", blur)
                end
            else
                obj.effect()
                local ox, oy, oz = obj.ox, obj.oy, obj.oz
                local use_blur = (blur >= 1.0)
                if use_blur then
                    obj.copybuffer("tempbuffer", "object")
                end
                local step_ang = 360.0 / n
                for i = 1, n do
                    if use_blur then obj.load("tempbuffer") end
                    local rad = r * DEG2RAD
                    obj.ox = ox + math_sin(rad) * dist
                    obj.oy = oy - math_cos(rad) * dist
                    obj.oz = oz
                    if use_blur then
                        B.render.effect(obj,"方向ブラー", "角度", r, "範囲", blur)
                    end
                    obj.draw()
                    if check then
                        r = (r + obj.rand(0, 360, ga_i, i)) % 360
                    else
                        r = (r + step_ang) % 360
                    end
                end
            end
        end
    elseif mode == 3 then  -- ランダム方向から登場
        local math_sin = math.sin
        local math_cos = math.cos
        local DEG2RAD = math.pi / 180.0
        local dur = track0
        local t
        if dur == 0 then
            return
        elseif dur < 0 then
            t = (dur - obj.time + obj.totaltime) / dur
        else
            t = (dur - obj.time) / dur
        end
        if t > 0 then
            t = remaining(t,dur)
            if not custom and check then t = t * t end
            local idx = ga_i
            local r = t
            if obj.rand(0, 1, idx, 0) == 0 then r = -r end
            obj.rx = obj.rx + obj.rand(90, 360, idx, 0) * r * track1
            if obj.rand(0, 1, idx, 1) == 0 then r = -r end
            obj.ry = obj.ry + obj.rand(90, 360, idx, 1) * r * track1
            if obj.rand(0, 1, idx, 2) == 0 then r = -r end
            obj.rz = obj.rz + obj.rand(90, 360, obj.index, 2) * r * track1 * 2.0
            local ang = obj.rand(0, 360, idx, 0)
            local sw, sh = obj.screen_w, obj.screen_h
            local l = math.sqrt(sw * sw + sh * sh) * t
            obj.ox = obj.ox + math_sin(ang) * l
            obj.oy = obj.oy - math_cos(ang) * l
            obj.zoom = obj.zoom * (1.0 + t)
            local lit = math.abs(math_cos((obj.rx - 45.0) * DEG2RAD) * math_cos((obj.ry + 45.0) * DEG2RAD))
            -- Group membership changes the random seed, not the light gain.
            local tr2 = track2
            local bright
            if lit > 0.5 then
                bright = 100.0 + (lit - 0.5) * tr2
                local lit2 = lit * lit
                if lit2 > 0.9 then
                    bright = bright + (lit2 - 0.9) * 10.0 * tr2
                end
            else
                bright = 100.0 - (0.5 - lit) * tr2
            end
            obj.effect("色調補正", "明るさ", bright)
        end
    elseif mode == 4 then  -- ランダム間隔で落ちながら登場
        local dur = track0
        local t, v
        if dur == 0 then
            return
        elseif dur < 0 then
            t = (dur - obj.time + obj.totaltime - obj.rand(0, 100, ga_i, 0) * track1 * 0.01) / dur
            v = track2
        else
            t = (dur - obj.time + obj.rand(0, 100, ga_i, 0) * track1 * 0.01) / dur
            v = -track2
        end
        local overwrite = opts.classic == 1 or opts.classic == true
        if t >= 1.0 and not overwrite then
            obj.alpha = 0
            return
        end
        if t > 0 then
            t = remaining(t,dur)
            if not custom and check then t = t * t end
            obj.alpha = (overwrite and 1.0 or obj.alpha) * math.cos((custom and math.max(0, math.min(1, t)) or t) * (math.pi * 0.5))
            obj.oy = obj.oy + v * t
        end
    elseif mode == 5 then  -- 何処からともなく登場
        local dur = track0
        local t
        if dur == 0 then
            return
        elseif dur < 0 then
            t = (dur - obj.time + obj.totaltime) / dur
        else
            t = (dur - obj.time) / dur
        end
        if t > 0 then
            t = remaining(t,dur)
            local amount = custom and math.max(0, math.min(1, t)) or 1
            local idx = ga_i
            local hx = obj.w * track2 * 0.5
            local hy = obj.h * track2 * 0.5
            obj.ox = obj.ox + obj.rand(-hx, hx, idx + 100) * amount
            obj.oy = obj.oy + obj.rand(-hy, hy, idx + 200) * amount
            local target = obj.rand(0, 100, idx + 300) * 0.01
            obj.alpha = custom and (obj.alpha + (target - obj.alpha) * amount) or target
            local asp = (0.5 + obj.rand(0, 40, idx + 500) * 0.01) * amount
            local t1_safe = (track1 == track1 and track1 ~= math.huge and track1 ~= -math.huge) and track1 or 1.0
            if t1_safe < 0 then t1_safe = 0 end
            if obj.rand(0, 1, idx + 400) == 0 then
                obj.aspect = -asp
                B.render.effect(obj,"ぼかし", "縦横比", 90, "範囲", math.min(2000, t1_safe * amount * obj.w))
            else
                obj.aspect = asp
                B.render.effect(obj,"ぼかし", "縦横比", -90, "範囲", math.min(2000, t1_safe * amount * obj.h))
            end
            obj.effect("色調補正", "明るさ", 100 + (obj.rand(100, 200, idx + 600) - 100) * amount)
        end
    elseif mode == 6 then  -- 反復移動
        local l = math.sin((motion_time * track0 + ga_i * track3 * 0.2) * (math.pi * 0.1)) * track1
        local r = track2 * (math.pi / 180.0)
        obj.ox = obj.ox + math.sin(r) * l
        obj.oy = obj.oy - math.cos(r) * l
    elseif mode == 7 then  -- ランダム配置
        obj.effect()
        local num = track0
        if num ~= num or num == math.huge or num == -math.huge or num < 0 then num = 0 elseif num > 4096 then num = 4096 end
        num = math.floor(num)
        local l = track1 * 0.5
        local r = track2
        local a = track3
        local start, step
        if grouped or obj.getoption("multi_object") then
            start = (grouped and ga_i or obj.index or 0) + 1
            step = grouped and ga_n or math.max(1, math.floor(tonumber(obj.num) or 1))
            if start > num then
                obj.setoption("draw_state", true)
                return
            end
            obj.ox, obj.oy, obj.oz = 0, 0, 0
        else
            if num <= 0 then
                obj.alpha = 0
                obj.setoption("focus_mode", "fixed_size")
                return
            end
            start = 1
            step = 1
        end
        if opts.face == 1 or opts.face == true then
            obj.setoption("billboard", 3)
        end
        local seed = (obj.id or obj.layer or 1) * 173 + 67
        local use_hash = not grouped and B.rand01 ~= nil
        local rand01 = use_hash and B.rand01 or nil
        local tr_scale = motion_time * r * 36.0
        local function rsigned(i, ch)
            if use_hash then return rand01(seed, i, ch) * 2.0 - 1.0 end
            return obj.rand(-10000, 10000, i, ch) * 0.0001
        end
        local function r01(i, ch)
            if grouped then
                local high = ch < 40 and 360 or 3600
                return obj.rand(0, high, i, ch) / high
            end
            if use_hash then return rand01(seed, i, ch) end
            return obj.rand(0, 10000, i, ch) * 0.0001
        end
        if check then
            for i = start, num, step do
                local x = rsigned(i, 10) * l
                local y = rsigned(i, 11) * l
                local z = rsigned(i, 12) * l
                if a > 0 then
                    x = x + rsigned(i, 20) * a
                    y = y + rsigned(i, 21) * a
                    z = z + rsigned(i, 22) * a
                end
                local rx, ry, rz
                if opts.rotate == 1 or opts.rotate == true then
                    rx = r01(i, 30) * 360.0
                    ry = r01(i, 31) * 360.0
                    rz = r01(i, 32) * 360.0
                else
                    rx, ry, rz = 0, 0, 0
                end
                if r > 0 then
                    rx = rx + r01(i, 40) * tr_scale
                    ry = ry + r01(i, 41) * tr_scale
                    rz = rz + r01(i, 42) * tr_scale
                end
                obj.draw(x, y, z, 1, 1, rx, ry, rz)
            end
        else
            for i = start, num, step do
                local x = rsigned(i, 10) * l
                local y = rsigned(i, 11) * l
                if a > 0 then
                    x = x + rsigned(i, 20) * a
                    y = y + rsigned(i, 21) * a
                end
                local rz = (opts.rotate == 1 or opts.rotate == true) and (r01(i, 32) * 360.0) or 0.0
                if r > 0 then
                    rz = rz + r01(i, 42) * tr_scale
                end
                obj.draw(x, y, 0, 1, 1, 0, 0, rz)
            end
        end
        obj.setoption("focus_mode", "fixed_size")
    end
end

do
    -- The classic scripts index a Fisher-Yates permutation generated by
    -- LuaJIT math.random. Advance its four Tausworthe words privately so
    -- seeking, or shuffling one object, never reseeds the rest of the VM.
    local function classic_shuffle(n,seed)
        local hi,lo,order={},{},{}
        local d=seed
        for i=1,4 do
            d=d*math.pi+2.718281828459045
            local m,e=math.frexp(math.abs(d))
            m=m*9007199254740992
            hi[i]=tobit(math_floor(m/4294967296)+(e+1021)*1048576+(d<0 and 2147483648 or 0))
            lo[i]=tobit(m%4294967296)
        end
        local function advance(i,k,q,s)
            local h,l=hi[i],lo[i]
            local a=bxor(h,bor(lshift(h,q),rshift(l,32-q)))
            local shift=k-s
            local x,y=0,0
            if shift>=32 then
                y=rshift(a,shift-32)
            else
                local b=bxor(l,lshift(l,q))
                x,y=rshift(a,shift),bor(lshift(a,32-shift),rshift(b,shift))
            end
            l=band(l,lshift(-1,64-k))
            hi[i]=bxor(x,bor(lshift(h,s),rshift(l,32-s)))
            lo[i]=bxor(y,lshift(l,s))
        end
        local function next_sample()
            advance(1,63,31,18)
            advance(2,58,19,28)
            advance(3,55,24,7)
            advance(4,47,21,8)
            local h=bxor(bxor(hi[1],hi[2]),bxor(hi[3],hi[4]))
            local l=bxor(bxor(lo[1],lo[2]),bxor(lo[3],lo[4]))
            return (band(h,1048575)*4294967296+l%4294967296)/4503599627370496
        end
        for i=1,10 do next_sample() end
        for i=1,n do order[i]=i-1 end
        for i=n,2,-1 do
            local j=1+math_floor(i*next_sample())
            order[i],order[j]=order[j],order[i]
        end
        return order
    end
    local recent={}
    function B.legacy_rank(n,seed,index)
        n=math_floor(clamp(safe_num(n,1),1,4096))
        seed=math_floor(clamp(safe_num(seed,0),-1e9,1e9))
        local slot=n%8
        local p=recent[slot]
        if not p or p.seed~=seed or p.n~=n then
            p=classic_shuffle(n,seed)
            p.seed,p.n=seed,n
            recent[slot]=p
        end
        return p[index+1] or index
    end
end

-- 93 TA-Track. Both paths publish the coordinates for dependent scripts.
-- The private shuffle must not reseed another script's math.random stream.
do
    local function rank(order, i, n, seed)
        if order == 1 then return n-1-i end
        if order == 2 then return math.abs(n-1-2*i) end
        if order == 3 then return n-math.abs(n-1-2*i) end
        if order ~= 4 then return i end
        return B.legacy_rank(n,seed,i)
    end

    local function sequence(u,delay,k,n)
        if u<0 then u,k=-u,n-1-k end
        return saturate(u*(1+delay*(n-1))-delay*k)
    end

    local function curve(o,c,u,id,smooth)
        if c.ease then return c.ease(u) end
        if id>0 then return B.ease(id,u,0,1,1,nil,nil,nil,"original") end
        if id<0 then return B.motion_slot(u,-id,o) or u*u*(3-2*u) end
        return smooth and u*u*(3-2*u) or u
    end

    local function arrange(o,c,i,n,k)
        local p, gap = c.position*.01,c.spacing
        local function phase(start)
            local u=sequence(saturate(p-start),c.delay*.01,k,n)
            return curve(o,c,u,c.curve,true)
        end
        local function mix(a,b,t) return a+(b-a)*t end
        local x,y,z=o.ox,o.oy,o.oz
        local rx,ry,rz=o.rx,o.ry,o.rz
        if p<2 then
            local cols=c.cols>0 and c.cols or math.floor(math.sqrt(n))
            local t=phase(0)
            x=mix(x,(i%cols-(cols-1)*.5)*gap,t)
            y=mix(y,(math.floor(i/cols)-(c.cols>0 and n/cols or cols-1)*.5)*gap,t)
        end
        if p>1 then
            local theta=2*math.pi/n*i*c.rings
            local radius=c.radius+gap*math.floor(i*c.rings/n)
            local tangent=(360/n*i*c.rings+90+rz)%360
            local yy=math.sin(theta)*radius
            local t=phase(1)
            x,y=mix(x,math.cos(theta)*radius,t),mix(y,yy,t)
            if c.turn==1 then o.rz=mix(rz,tangent,t) end
            if p>2 then
                t=phase(2)
                y,z=mix(y,0,t),mix(z,yy,t)
                if c.turn==1 then o.ry=mix(ry,-tangent,t) end
                o.rz=mix(o.rz,rz,t)
            end
        end
        if c.rotate==1 then
            local function spin(a,b,angle)
                local r=math.rad(angle)
                return a*math.cos(r)-b*math.sin(r),a*math.sin(r)+b*math.cos(r)
            end
            x,y=spin(x,y,rz)
            z,x=spin(z,x,ry)
            y,z=spin(y,z,rx)
        end
        o.ox,o.oy,o.oz=x,y,z
    end

    local tracks={}
    local function blur_velocity(o,amount,i,mix)
        local key=B.bus.render_key(o,tostring(o.layer).."_"..tostring(o.effect_id))
        local tr=tracks[key]
        if not tr or tr.n~=o.num or tr.id~=o.id then
            tr={n=o.num,id=o.id}
            tracks[key]=tr
        end
        local x,y=o.x+o.ox,o.y+o.oy
        local prev=tr[i]
        -- V1 measures displacement since the last evaluated sample, even
        -- across a forward seek. Rewind resets it and a redisplay reuses it.
        local rewind=prev and prev.time>o.time and prev
        if not prev or prev.time~=o.time or o.time==o.totaltime then
            local speed,angle=0,0
            if prev and o.time>=prev.time then
                local dx,dy=x-prev.x,y-prev.y
                speed=math.log(1+math.sqrt(dx*dx+dy*dy)/10,10)
                if speed>0 then angle=math.deg(math.atan2(dy,dx))+90 end
            end
            prev={x=x,y=y,time=o.time,speed=speed,angle=angle}
            tr[i]=prev
        end
        -- On the seek itself TA returns the old velocity, then uses the
        -- reset sample for any repaint of that frame and the next step.
        prev=rewind or prev
        if prev.speed>0 then
            -- Shift width and blend strength are independent in TA-Normal.
            local src="cache:aul2_ta_velocity"
            local blend=mix and prev.speed<1 and o.copybuffer(src,"object")~=false
            o.effect("色ずれ","type",4,"ずれ幅",amount*.75,"角度",prev.angle)
            if blend then
                B.render.pixel(o,mix,"object",{src,"object"},{prev.speed,0,0,0},"copy","clamp")
            end
            B.render.effect(o,"方向ブラー","範囲",amount*prev.speed,"角度",prev.angle)
        end
    end

    local function value(v,j,default)
        if type(v)=="table" then return safe_num(v[j],default) end
        if j==1 then return safe_num(v,default) end
        return default
    end

    local function animate(o,c,i,n,k)
        local p,delay=c.prog*.01,c.delay*.01
        local a,b=math.min(p,0),math.max(p,0)
        local automatic=c.auto==1 and p~=0
        if automatic then
            local dur=math.abs(c.prog*.1)
            a=saturate(o.time/dur)*(p<0 and -1 or 1)
            b=saturate((o.time-o.totaltime+dur)/dur)
        end
        local u=sequence(a,delay,k,n)
        if automatic then u=1-curve(o,c,u,c.curve,true)
        elseif c.curve~=0 or c.ease then u=1-curve(o,c,1-u,c.curve,false) end
        local v=0
        if b>0 then
            local last=rank(c.last,i,n,c.outseed)
            v=1-curve(o,c,sequence(b-1,delay,last,n),c.outcurve,false)
        end
        local amount=1-(1-u)*(1-v)
        local function combine(left,right,j,delta)
            local x=value(left,j,0)
            local d=u*x+v*value(right,j,x)
            if delta and c.scatter~=0 then
                d=d+o.rand(-100,100,c.seed+delta,i+1)*c.scatter*.02*amount
            end
            return d
        end
        o.ox=o.ox+combine(c.from,c.to,1,1)
        o.oy=o.oy+combine(c.from,c.to,2,10)
        o.oz=o.oz+combine(c.from,c.to,3,100)
        o.rx=o.rx+combine(c.spin,c.endspin,1)
        o.ry=o.ry+combine(c.spin,c.endspin,2)
        o.rz=o.rz+combine(c.spin,c.endspin,3)
        local zoom=value(c.scale,1,0)
        o.zoom=o.zoom+.01*(zoom*amount*u+value(c.scale,2,zoom)*v)
        if c.fade==1 then o.alpha=o.alpha*(1-math.abs(amount)) end
        if c.blur>0 and amount>0 then B.render.effect(o,"ぼかし","範囲",c.blur*amount)
        elseif c.blur<0 then blur_velocity(o,-c.blur,i,c.velocity_mix) end
        _G.TA_N=amount
    end

    function B.ta_track(o,c)
        local i,n=o.index or 0,math.max(1,o.num or 1)
        local k=rank(c.order,i,n,c.seed)
        if c.layout then arrange(o,c,i,n,k) else animate(o,c,i,n,k) end
        local pos=_G.POS
        if i==0 or type(pos)~="table" or type(pos.v)~="table" then
            pos={v={}}
            _G.POS=pos
        end
        local j=math.min(i+1,#pos.v+1)
        local x,y,z=o.x+o.ox,o.y+o.oy,o.z+o.oz
        pos.v[j]={x,y,z}
        pos[3*j-2],pos[3*j-1],pos[3*j]=x,y,z
    end
end

-- One pass computes the target glyphs and accumulated transforms in source
-- order. Reuse it across the character callbacks, never across renders.
local last_glyph_plan
local function draw_classic_glyphs(o,c,i,n,tick,remaining)
    o=B.bind(o)
    local plan=last_glyph_plan
    if i==0 or not plan or plan.id~=o.id or plan.layer~=o.layer or plan.effect~=o.effect_id
            or plan.n~=n or plan.tick~=tick or not plan:matches(o) then
        plan=B.bus.stamp_render({id=o.id,layer=o.layer,effect=o.effect_id,n=n,tick=tick},o)
        last_glyph_plan=plan
        local y,zoom,alpha=0,0,1
        for j=0,n-1 do
            local u=remaining(j)
            local source=j
            if u>0 then
                if u>1 then alpha=0 end
                local weight=math.min(1,u)^2
                if c.tx_rn_fade==1 then alpha=alpha*(1-weight) end
                y=y+c.tx_rn_dy*weight
                zoom=zoom+weight*(c.tx_rn_sc-100)*.01
                source=(tick+3*j)%n
            end
            if alpha>0 then
                local list=plan[source] or {}
                list[#list+1]={j*c.tx_spacing,y,zoom,alpha}
                plan[source]=list
            end
        end
    end
    local targets=plan[i]
    if not targets then o.alpha=0; return end
    o.effect()
    local y,zoom,alpha=o.oy,o.zoom,o.alpha
    o.ox=0
    for _,v in ipairs(targets) do
        o.oy,o.zoom,o.alpha=y+v[2],zoom+v[3],alpha*v[4]
        o.draw(v[1],0,0,1,1)
    end
end

function B.text_anim(obj, cfg)
    obj = B.bind(obj)


    local G = B
    if not G then error("Aul2Box_Text: aul2box.lua が見つかりません") end
    local EASE = G.easing

    local math_abs   = math.abs
    local math_atan2 = math.atan2
    local math_cos   = math.cos
    local math_exp   = math.exp
    local math_floor = math.floor
    local math_max   = math.max
    local math_min   = math.min
    local math_pi    = math.pi
    local math_sin   = math.sin
    local math_sqrt  = math.sqrt
    local TWO_PI     = 2.0 * math_pi
    local DEG2RAD    = math_pi / 180.0
    local RAD2DEG    = 180.0 / math_pi

    local function safe_clamp(x, lo, hi, def)
        if type(x) ~= "number" or not (x >= -1e300 and x <= 1e300) then return def end
        if not (x >= lo) then return lo end
        if not (x <= hi) then return hi end
        return x
    end

    local function sat01(x)
        if not (x >= 0.0) then return 0.0 end
        if not (x <= 1.0) then return 1.0 end
        return x
    end

    local function safe_rgb(col, def_hex)
        local c = math_floor(safe_clamp(col, 0, 16777215, def_hex or 0x38bdf8))
        return G.hex_to_rgb(c)
    end

    local function eval_pole_zero(u, f_hz, z_damp, r_resp)
        if u <= 0.0 then return 0.0 end
        local w0 = TWO_PI * math_max(f_hz, 0.05)
        local z  = math_max(z_damp, 0.01)
        local rv = r_resp or 0.0
        local zw = z * w0
        if math_abs(z - 1.0) < 1e-5 then
            local e = math_exp(-w0 * u)
            return 1.0 - e * (1.0 + (1.0 - rv) * w0 * u)
        elseif z < 1.0 then
            local sq = math_sqrt(1.0 - z * z)
            local wd = w0 * sq
            local e  = math_exp(-zw * u)
            local k  = (z * (1.0 - rv)) / sq
            return 1.0 - e * (math_cos(wd * u) + k * math_sin(wd * u))
        else
            local g = w0 * math_sqrt(z * z - 1.0)
            local p1 = -zw + g
            local p2 = -zw - g
            local rz = rv * zw
            local inv_dp = 1.0 / (p2 - p1)
            return 1.0 - ((p2 + rz) * math_exp(p1 * u) - (p1 + rz) * math_exp(p2 * u)) * inv_dp
        end
    end

    local function poyoyon_eval(iv, frc)
        local n = frc * 2.0 + 1.0
        if n <= 1.0 then
            return iv * iv
        elseif iv > 1.0 - 1.0 / n then
            return 1.0 - (1.0 - iv) * n
        else
            local q = iv * n / (n - 1.0)
            return math_sin((q - 1.0) * (n - 1.0) * math_pi) * q * 0.4 / (1.0 + (1.0 - q) * 3.0)
        end
    end

    local function get_order_rank(ci, total_n, ord, seed_v)
        if total_n <= 1 then return 0 end
        if ord == 1 then
            return (total_n - 1) - ci
        elseif ord == 2 then
            local mid = (total_n - 1) * 0.5
            return math_abs(ci - mid) * 2.0
        elseif ord == 3 then
            local perm = {}
            for k = 0, total_n - 1 do perm[k + 1] = k end
            for k = total_n - 1, 1, -1 do
                local r = G.philox4x32(k + 1, seed_v, 53, 97, 13, 29)
                local j = math_floor(r * (k + 1))
                if j > k then j = k end
                perm[k + 1], perm[j + 1] = perm[j + 1], perm[k + 1]
            end
            return perm[ci + 1] or ci
        elseif ord == 4 then
            local mid = (total_n - 1) * 0.5
            return (mid - math_abs(ci - mid)) * 2.0
        elseif ord == 5 then
            local u0 = G.philox4x32(ci + 1, seed_v, 19, 37, 5, 11)
            return u0 * (total_n - 1)
        end
        return ci
    end

    local function run_cat_0()
        local idx = math_max(0, math_floor(safe_clamp(obj.index, 0, 100000, 0)))
        local raw_num = safe_clamp(obj.num, 0, 100000, 1)
        local num = (raw_num <= 0) and 1 or math_floor(raw_num)
        local t = safe_clamp(obj.time, 0.0, 1e6, 0.0)
        local totalt = math_max(safe_clamp(obj.totaltime, 0.01, 1e6, 1.0), 0.01)
        local sd = math_floor(safe_clamp(cfg.ta_seed, 1, 99999, 100))

        obj.ox = safe_clamp(obj.ox, -1e6, 1e6, 0.0)
        obj.oy = safe_clamp(obj.oy, -1e6, 1e6, 0.0)
        obj.oz = safe_clamp(obj.oz, -1e6, 1e6, 0.0)

        local p_id = math_floor(safe_clamp(cfg.preset, 0, 26, 0))
        local prog = safe_clamp(cfg.progress, 0.0, 100.0, 100.0)
        local cdel = safe_clamp(cfg.char_delay, 0.0, 2.0, 0.04)
        local cord = math_floor(safe_clamp(cfg.char_order, 0, 5, 0))
        local adur = safe_clamp(cfg.auto_dur, 0.05, 10.0, 0.85)
        local start_del = safe_clamp(cfg.m0_start, 0.0, 30.0, 0.0)
        local sync_fin = (safe_clamp(cfg.m0_sync, 0, 1, 0) >= 0.5)
        local odur = safe_clamp(cfg.out_dur, 0.0, 10.0, 0.0)
        local oflip = (safe_clamp(cfg.out_flip, 0, 1, 1) >= 0.5)
        local swait = safe_clamp(cfg.spin_wait, 0.0, 10.0, 0.0)
        local svel  = safe_clamp(cfg.spin_vel, -1440.0, 1440.0, 360.0)
        local sdist = safe_clamp(cfg.spin_dist, 0.0, 2000.0, 0.0)
        local sang  = safe_clamp(cfg.spin_ang, -360.0, 360.0, 0.0)
        local sang_rnd = (safe_clamp(cfg.spin_ang_rnd, 0, 1, 0) >= 0.5)
        local sconst = (safe_clamp(cfg.spin_const, 0, 1, 0) >= 0.5)
        local sx_on = (safe_clamp(cfg.spin_x, 0, 1, 0) >= 0.5) and 1.0 or 0.0
        local sy_on = (safe_clamp(cfg.spin_y, 0, 1, 0) >= 0.5) and 1.0 or 0.0
        local sz_on = (safe_clamp(cfg.spin_z, 0, 1, 1) >= 0.5) and 1.0 or 0.0
        local amp  = safe_clamp(cfg.p6_amp, 0.0, 1000.0, 140.0)
        local spd  = safe_clamp(cfg.p6_speed, 0.1, 10.0, 1.0)
        local pad  = safe_clamp(cfg.p6_pad, 0.0, 200.0, 16.0)
        local bg_a = safe_clamp(cfg.p6_alpha_bg, 0.0, 100.0, 85.0) * 0.01
        local rev  = (safe_clamp(cfg.p6_reverse, 0, 1, 0) >= 0.5)
        local use_tp = (safe_clamp(cfg.use_time_prog, 0, 1, 1) >= 0.5)
        local df   = safe_clamp(cfg.dyn_f, 0.2, 12.0, 2.4)
        local dz   = safe_clamp(cfg.dyn_z, 0.05, 2.5, 0.55)
        local dr   = safe_clamp(cfg.dyn_r, -3.0, 3.0, 0.4)
        local c1r, c1g, c1b = safe_rgb(cfg.p6_col1, 0xfacc15)
        local c2r, c2g, c2b = safe_rgb(cfg.p6_col2, 0xec4899)
        local ow = safe_clamp(obj.w, 0.0, 16384.0, 0.0)
        local oh = safe_clamp(obj.h, 0.0, 16384.0, 0.0)
        local has_ps = (type(obj.pixelshader) == "function" and ow > 0 and oh > 0)

        local rank = get_order_rank(idx, num, cord, sd)
        local max_rank = math_max(num - 1, 0)
        local delay_t = rank * cdel
        local t_eff = math_max(0.0, t - start_del)

        local local_t, local_u
        if use_tp then
            local dur = math_max(adur / spd, 0.05)
            if sync_fin and max_rank > 0 then
                local end_t = dur + max_rank * cdel
                local c_dur = math_max(0.05, end_t - delay_t)
                local_t = t_eff * spd - delay_t
                local_u = G.saturate(local_t / c_dur)
            else
                local_t = t_eff * spd - delay_t
                local_u = G.saturate(local_t / dur)
            end
        else
            local p01 = G.saturate(prog * 0.01)
            local total_span = 1.0 + max_rank * cdel
            if sync_fin and max_rank > 0 then
                local c_span = math_max(0.05, total_span - delay_t)
                local_t = (p01 * total_span - delay_t) / c_span
                local_u = G.saturate(local_t)
            else
                local_t = p01 * total_span - delay_t
                local_u = G.saturate(local_t)
            end
        end

        local u = local_u
        local lt = local_t
        local io_sgn = 1.0
        local is_exit_phase = false
        if rev then
            if use_tp then
                local rem = (totalt - t) * spd - delay_t
                local dur = math_max(adur / spd, 0.05)
                local c_dur = (sync_fin and max_rank > 0) and math_max(0.05, dur + max_rank * cdel - delay_t) or dur
                u = G.saturate(rem / c_dur)
                lt = rem
                is_exit_phase = true
            else
                u = 1.0 - u
                is_exit_phase = true
            end
        elseif odur > 0.005 and use_tp then
            local dur_o = math_max(odur / spd, 0.05)
            local c_duro = (sync_fin and max_rank > 0) and math_max(0.05, dur_o + max_rank * cdel - delay_t) or dur_o
            local rem_o = (totalt - t) * spd - delay_t
            local u_out = G.saturate(rem_o / c_duro)
            if u_out < u then
                u = u_out
                lt = rem_o
                is_exit_phase = true
                if oflip then io_sgn = -1.0 end
            end
        end

        local u_global = use_tp
            and G.saturate((t_eff * spd) / math_max(adur + max_rank * cdel, 0.05))
            or G.saturate(prog * 0.01)
        if rev then u_global = 1.0 - u_global end
        if cfg.ease then
            if p_id == 5 or p_id == 8 or p_id == 26 or ((p_id == 13 or p_id == 14) and num == 1) then
                u_global = sat01(cfg.ease(u_global))
            elseif (p_id >= 9 and p_id <= 11) or p_id == 23 then
                t = cfg.ease(t / totalt) * totalt
                t_eff = math_max(0.0, t - start_del)
                if not use_tp then prog = cfg.ease(prog * 0.01) * 100.0 end
            elseif p_id ~= 15 and p_id ~= 24 and not (p_id == 20 and sconst and use_tp) then
                u = cfg.ease(u)
                if p_id ~= 25 then u = sat01(u) end
            end
        end

        local u_norm = (num > 1) and (idx / (num - 1)) or 0.5
        local r0, r1, r2, r3 = G.philox4x32(idx + 1, sd, p_id + 13, 41, 7, 19)

        if p_id == 25 then
            local ez = math_floor(safe_clamp(cfg.m0_ease, 0, 41, 0))
            local e_val
            if cfg.ease then
                e_val = u
            elseif ez == 0 then
                if u <= 0.0 then
                    e_val = 0.0
                elseif u >= 1.0 and (rev or not use_tp) then
                    e_val = 1.0
                else
                    local sim_u = (use_tp and not rev) and math_max(0.0, lt / math_max(adur / spd, 0.05)) or u
                    e_val = eval_pole_zero(sim_u, df, dz, dr)
                end
            elseif EASE and type(EASE[ez]) == "function" then
                e_val = EASE[ez](u, 0.0, 1.0, 1.0)
            else
                e_val = u * u * (3.0 - 2.0 * u)
            end
            local inv = 1.0 - e_val
            local alt_on = (safe_clamp(cfg.m0_alt_xy, 0, 1, 0) >= 0.5)
            local alt_s = (alt_on and ((idx % 2) == 1)) and -1.0 or 1.0
            local use_out = is_exit_phase and (safe_clamp(cfg.m0_out_sep, 0, 1, 0) >= 0.5)
            local tx_i = use_out and safe_clamp(cfg.m0_oox, -2000.0, 2000.0, 0.0) or (safe_clamp(cfg.m0_ox, -2000.0, 2000.0, 0.0) * io_sgn)
            local ty_i = use_out and safe_clamp(cfg.m0_ooy, -2000.0, 2000.0, -64.0) or (safe_clamp(cfg.m0_oy, -2000.0, 2000.0, 64.0) * io_sgn)
            local tz_i = use_out and safe_clamp(cfg.m0_ooz, -2000.0, 2000.0, 0.0) or (safe_clamp(cfg.m0_oz, -2000.0, 2000.0, 0.0) * io_sgn)
            local rx_i = use_out and safe_clamp(cfg.m0_orx, -720.0, 720.0, 0.0) or (safe_clamp(cfg.m0_rx, -720.0, 720.0, 0.0) * io_sgn)
            local ry_i = use_out and safe_clamp(cfg.m0_ory, -720.0, 720.0, 0.0) or (safe_clamp(cfg.m0_ry, -720.0, 720.0, 0.0) * io_sgn)
            local rz_i = use_out and safe_clamp(cfg.m0_orz, -720.0, 720.0, 24.0) or (safe_clamp(cfg.m0_rz, -720.0, 720.0, -24.0) * io_sgn)
            local sc_i = use_out and safe_clamp(cfg.m0_oscale, 0.0, 400.0, 55.0) or safe_clamp(cfg.m0_scale, 0.0, 400.0, 55.0)
            obj.ox = obj.ox + tx_i * inv * alt_s
            obj.oy = obj.oy + ty_i * inv * alt_s
            obj.oz = obj.oz + tz_i * inv
            local sc = math_max(G.lerp(sc_i * 0.01, 1.0, e_val), 0.0)
            obj.sx = (obj.sx or 1.0) * sc
            obj.sy = (obj.sy or 1.0) * sc
            obj.rx = (obj.rx or 0.0) + rx_i * inv
            obj.ry = (obj.ry or 0.0) + ry_i * inv
            obj.rz = (obj.rz or 0.0) + rz_i * inv * alt_s
            if safe_clamp(cfg.m0_fade, 0, 1, 1) >= 0.5 then
                obj.alpha = (obj.alpha or 1.0) * G.saturate(e_val)
            end
            return
        elseif p_id == 26 then
            local cur_sh = math_floor(safe_clamp(cfg.m1_cursor, 0, 3, 0))
            local blink = safe_clamp(cfg.m1_blink, 0.0, 12.0, 2.5)
            local pop_v = safe_clamp(cfg.m1_pop, 100.0, 250.0, 128.0)
            local exact_pos = u_global * num
            local revealed_cnt = math_floor(exact_pos)
            local active_idx = math_min(num - 1, revealed_cnt)
            if idx > revealed_cnt then
                obj.alpha = 0.0
                return
            end
            local char_age = math_max(0.0, exact_pos - idx)
            local pop_e = eval_pole_zero(math_min(char_age * 0.45, 2.0), df * 1.3, dz, dr)
            local pop_sc = G.lerp(pop_v * 0.01, 1.0, G.clamp(pop_e, 0.0, 1.35))
            if idx == revealed_cnt and u_global < 1.0 then
                obj.alpha = (obj.alpha or 1.0) * G.smoothstep(0.0, 0.25, exact_pos - revealed_cnt)
            end
            obj.sx = (obj.sx or 1.0) * math_max(pop_sc, 0.01)
            obj.sy = (obj.sy or 1.0) * math_max(pop_sc, 0.01)
            if cur_sh ~= 3 and idx == active_idx and ow > 0 and oh > 0 then
                local blink_on = (blink <= 0.01) or (math_sin(t * blink * TWO_PI) >= 0.0)
                if blink_on then
                    local cw, ch = math_max(ow, 12), math_max(oh, 16)
                    obj.effect()
                    obj.draw()
                    local x0, y0, x1, y1
                    if cur_sh == 0 then
                        x0 = cw * 0.55; x1 = cw * 0.55 + math_max(ch * 0.48, 12)
                        y0 = ch * 0.34; y1 = ch * 0.48
                    elseif cur_sh == 1 then
                        x0 = cw * 0.56; x1 = cw * 0.56 + math_max(ch * 0.1, 3.5)
                        y0 = -ch * 0.46; y1 = ch * 0.46
                    else
                        x0 = cw * 0.55; x1 = cw * 0.55 + math_max(ch * 0.52, 14)
                        y0 = -ch * 0.44; y1 = ch * 0.44
                    end
                    local cr, cg, cb = c1r * 0.95, c1g * 0.95, c1b * 0.95
                    obj.drawpoly({
                        { x0, y0, 0, cr, cg, cb, 0.95 }, { x1, y0, 0, cr, cg, cb, 0.95 }, { x1, y1, 0, cr, cg, cb, 0.95 },
                        { x0, y0, 0, cr, cg, cb, 0.95 }, { x1, y1, 0, cr, cg, cb, 0.95 }, { x0, y1, 0, cr, cg, cb, 0.95 },
                    }, 3)
                end
            end
            return
        end

        if p_id == 0 then
            local e = eval_pole_zero(u, df * 1.15 * spd, math_min(dz, 0.42), 0.75)
            local squash = 1.0 + math_sin(u * math_pi * 2.5) * (1.0 - u) * 0.28
            local sc = math_max(0.0, e)
            obj.sx = (obj.sx or 1.0) * sc * squash
            obj.sy = (obj.sy or 1.0) * sc / math_max(squash, 0.35)
            obj.oy = obj.oy + (1.0 - e) * amp * 0.35
            obj.alpha = (obj.alpha or 1.0) * G.smoothstep(0.0, 0.18, u)
        elseif p_id == 1 then
            local e = cfg.ease and u or 1.0 - (1.0 - u) * (1.0 - u) * (1.0 - u)
            local dist = math_max(amp * 0.5, oh * 0.8 + 12.0)
            obj.oy = obj.oy + (1.0 - e) * dist * 0.35
            if has_ps then
                B.render.pixel(obj,"ps_ta_preset_fx@TA定番演出@Aul2Box_Text", "object", "object", {
                    ow, oh, 0.0, e, 1.0, c1r, c1g, c1b, c2r, c2g, c2b, 0.04
                }, "copy", "clamp")
            else
                obj.alpha = (obj.alpha or 1.0) * e
            end
        elseif p_id == 2 then
            local b_val
            if u < 0.52 then
                local p = u / 0.52; b_val = p * p
            elseif u < 0.78 then
                local p = (u - 0.52) / 0.26; b_val = 1.0 - 0.24 * math_sin(p * math_pi)
            elseif u < 0.92 then
                local p = (u - 0.78) / 0.14; b_val = 1.0 - 0.08 * math_sin(p * math_pi)
            else
                local p = (u - 0.92) / 0.08; b_val = 1.0 - 0.02 * math_sin(p * math_pi)
            end
            obj.oy = obj.oy - (1.0 - b_val) * amp * 1.6
            obj.alpha = (obj.alpha or 1.0) * G.smoothstep(0.0, 0.15, u)
        elseif p_id == 3 then
            local e = cfg.ease and u or G.smootherstep(0.0, 1.0, u)
            local inv = 1.0 - e
            local ang = r0 * TWO_PI
            local dist = amp * (0.55 + 0.95 * r1)
            obj.ox = obj.ox + math_cos(ang) * dist * inv
            obj.oy = obj.oy + math_sin(ang) * dist * inv
            obj.oz = obj.oz + (r2 - 0.5) * amp * 1.6 * inv
            obj.rz = (obj.rz or 0.0) + (r3 - 0.5) * 360.0 * inv
            local sc = G.lerp(0.25 + 0.75 * r1, 1.0, e)
            obj.sx = (obj.sx or 1.0) * sc
            obj.sy = (obj.sy or 1.0) * sc
            obj.alpha = (obj.alpha or 1.0) * G.smoothstep(0.0, 0.3, u)
        elseif p_id == 4 then
            local e = cfg.ease and u or 1.0 - (1.0 - u) * (1.0 - u) * (1.0 - u)
            local inv = 1.0 - e
            local ang = inv * TWO_PI * 1.5 + u_norm * TWO_PI + r0 * 0.5
            local rad = amp * 1.25 * inv
            obj.ox = obj.ox + math_cos(ang) * rad
            obj.oy = obj.oy + math_sin(ang) * rad
            obj.rz = (obj.rz or 0.0) + inv * 360.0
            local sc = math_max(0.01, G.lerp(0.15, 1.0, e))
            obj.sx = (obj.sx or 1.0) * sc
            obj.sy = (obj.sy or 1.0) * sc
            obj.alpha = (obj.alpha or 1.0) * G.smoothstep(0.0, 0.25, u)
        elseif p_id == 5 then
            local exact_pos = u_global * num
            local rev_cnt = math_floor(exact_pos)
            if num > 1 and idx > rev_cnt then
                obj.alpha = 0.0
                return
            end
            if num <= 1 and has_ps then
                B.render.pixel(obj,"ps_ta_preset_fx@TA定番演出@Aul2Box_Text", "object", "object", {
                    ow, oh, 0.0, u_global, 0.0, c1r, c1g, c1b, c2r, c2g, c2b, 0.005
                }, "copy", "clamp")
            end
            if (math_sin(t * 2.8 * spd * TWO_PI) >= 0.0) and ((num == 1) or (idx == math_min(num - 1, rev_cnt))) and ow > 0 and oh > 0 then
                obj.effect()
                obj.draw()
                local cx0 = (num == 1) and ((u_global - 0.5) * ow + 4.0) or (ow * 0.54)
                local cx1 = cx0 + math_max(oh * 0.14, 4.0)
                local cy0, cy1 = -oh * 0.45, oh * 0.45
                local cr, cg, cb = c1r * 0.95, c1g * 0.95, c1b * 0.95
                obj.drawpoly({
                    { cx0, cy0, 0, cr, cg, cb, 0.95 }, { cx1, cy0, 0, cr, cg, cb, 0.95 }, { cx1, cy1, 0, cr, cg, cb, 0.95 },
                    { cx0, cy0, 0, cr, cg, cb, 0.95 }, { cx1, cy1, 0, cr, cg, cb, 0.95 }, { cx0, cy1, 0, cr, cg, cb, 0.95 },
                }, 3)
            end
        elseif p_id == 6 then
            if u <= 1e-4 then obj.alpha = 0.0; return end
            if u < 0.999 and has_ps then
                local cyc = math_floor(u * 10.0 * spd)
                local amt = (1.0 - G.smoothstep(0.65, 1.0, u)) * 0.95
                B.render.pixel(obj,"ps_ta_preset_glitch@TA定番演出@Aul2Box_Text", "object", "object", {
                    ow, oh, amt, cyc, 1.0, 2.0, sd + idx * 17, 0.0
                }, "copy", "clip")
                if u < 0.85 and ow > 0 and oh > 0 then
                    obj.effect(); obj.draw()
                    local ux0, ux1, uy0, uy1 = -ow * 0.5, ow * 0.5, oh * 0.44, oh * 0.52
                    local ur, ug, ub = c1r * 0.9, c1g * 0.9, c1b * 0.9
                    obj.drawpoly({
                        { ux0, uy0, 0, ur, ug, ub, 0.9 }, { ux1, uy0, 0, ur, ug, ub, 0.9 }, { ux1, uy1, 0, ur, ug, ub, 0.9 },
                        { ux0, uy0, 0, ur, ug, ub, 0.9 }, { ux1, uy1, 0, ur, ug, ub, 0.9 }, { ux0, uy1, 0, ur, ug, ub, 0.9 },
                    }, 3)
                end
            end
        elseif p_id == 7 then
            if u <= 1e-4 then obj.alpha = 0.0; return end
            if u < 0.999 and has_ps then
                local cyc = math_floor(u * 18.0 * spd)
                local amt = 1.0 - G.smoothstep(0.45, 1.0, u)
                B.render.pixel(obj,"ps_ta_preset_glitch@TA定番演出@Aul2Box_Text", "object", "object", {
                    ow, oh, amt, cyc, 2.0, 5.5, sd + idx * 53, 0.0
                }, "copy", "clip")
            end
        elseif p_id == 8 then
            local e = cfg.ease and u_global or G.smootherstep(0.0, 1.0, u_global)
            local pair_dir = (num == 1 or (idx % 2) == 0) and 1.0 or -1.0
            local swap_w = math_max(amp * 0.45, ow * 0.85)
            local arc = math_sin(e * math_pi) * (rev and -1.0 or 1.0)
            obj.ox = obj.ox + pair_dir * swap_w * arc
            obj.oy = obj.oy - pair_dir * swap_w * 0.45 * arc
            obj.rz = (obj.rz or 0.0) + pair_dir * 18.0 * arc
        elseif p_id == 9 then
            local ph = u_norm * TWO_PI * 1.5 + t * 3.0 * spd
            local env = use_tp and 1.0 or G.saturate(prog * 0.01)
            obj.oy = obj.oy + math_sin(ph) * amp * 0.35 * env
            obj.rz = (obj.rz or 0.0) + math_cos(ph) * 14.0 * env
        elseif p_id == 10 then
            local env = use_tp and 1.0 or G.saturate(prog * 0.01)
            local rad = math_max(amp * 1.6, 80.0)
            local ang = (u_norm - 0.5) * math_pi * 0.95 - math_pi * 0.5 + math_sin(t * spd) * 0.08
            obj.ox = obj.ox + (math_cos(ang) * rad - obj.ox) * env
            obj.oy = obj.oy + ((math_sin(ang) + 1.0) * rad - obj.oy) * env
            obj.rz = (obj.rz or 0.0) + ((ang + math_pi * 0.5) * RAD2DEG) * env
        elseif p_id == 11 then
            local env = use_tp and 1.0 or G.saturate(prog * 0.01)
            local vel3 = safe_clamp(cfg.p11_vel, 0.0, 1000.0, 0.0)
            local stp_s = safe_clamp(cfg.p11_step, 0.0, 5.0, 0.0)
            local z3_r = safe_clamp(cfg.p11_zamp, 0.0, 100.0, 0.0) * 0.01
            local alp_r = safe_clamp(cfg.p11_alp, 0.0, 100.0, 0.0) * 0.01
            local tick_id = (stp_s > 0.005) and math_floor(t_eff / stp_s) or 0
            local t_vel = (stp_s > 0.005) and (tick_id * stp_s) or t_eff
            local q0, q1, q2, q3 = G.philox4x32(idx + 1, sd + tick_id * 131, 91, 17, 23, 5)
            local q4, q5, q6, q7 = G.philox4x32(idx + 1, sd + tick_id * 197, 37, 61, 43, 11)
            obj.ox = obj.ox + ((q0 - 0.5) * amp * 1.4 + (q4 - 0.5) * vel3 * t_vel) * env
            obj.oy = obj.oy + ((q1 - 0.5) * amp * 1.1 + (q5 - 0.5) * vel3 * t_vel) * env
            obj.oz = obj.oz + ((q6 - 0.5) * amp * 2.2 * z3_r + (q7 - 0.5) * vel3 * t_vel * z3_r) * env
            obj.rx = (obj.rx or 0.0) + (q4 - 0.5) * 180.0 * z3_r * env
            obj.ry = (obj.ry or 0.0) + (q5 - 0.5) * 180.0 * z3_r * env
            obj.rz = (obj.rz or 0.0) + (q2 - 0.5) * 56.0 * env
            local sc = math_max(0.25, 1.0 + (q3 - 0.5) * 0.75 * env)
            obj.sx = (obj.sx or 1.0) * sc
            obj.sy = (obj.sy or 1.0) * sc
            if alp_r > 1e-4 then
                obj.alpha = (obj.alpha or 1.0) * G.saturate(1.0 - q7 * alp_r * env)
            end
        elseif p_id == 12 then
            local e = eval_pole_zero(u, df * 1.2, 0.55, 0.4)
            obj.rz = (obj.rz or 0.0) + (r0 - 0.5) * 24.0
            local sc = math_max(0.05, G.lerp(0.6, 0.85 + 0.35 * r1, e))
            obj.sx = (obj.sx or 1.0) * sc
            obj.sy = (obj.sy or 1.0) * sc
            obj.oy = obj.oy + (r2 - 0.5) * math_min(amp * 0.16, 22.0)
            if has_ps then
                local ep = math_floor(math_max(4, math_min(100, pad)))
                obj.effect("領域拡張", "左", ep, "上", ep, "右", ep, "下", ep)
                ow, oh = obj.w or ow, obj.h or oh
                local br, bg, bb = G.lerp_oklab(c1r, c1g, c1b, c2r, c2g, c2b, r3)
                B.render.pixel(obj,"ps_ta_preset_fx@TA定番演出@Aul2Box_Text", "object", "object", {
                    ow, oh, 4.0, e, 1.0, br, bg, bb, 0.08, 0.08, 0.1, bg_a
                }, "copy", "clamp")
            end
        elseif p_id == 13 then
            local wipe_u = (num > 1) and u or u_global
            if has_ps then
                local ep = math_floor(math_max(2, math_min(60, pad * 0.6)))
                obj.effect("領域拡張", "左", ep, "上", ep, "右", ep, "下", ep)
                ow, oh = obj.w or ow, obj.h or oh
                B.render.pixel(obj,"ps_ta_preset_fx@TA定番演出@Aul2Box_Text", "object", "object", {
                    ow, oh, 2.0, wipe_u, 0.0, c1r, c1g, c1b, c2r, c2g, c2b, bg_a
                }, "copy", "clamp")
            end
        elseif p_id == 14 then
            local sweep_u = (num > 1) and u or u_global
            if has_ps then
                B.render.pixel(obj,"ps_ta_preset_fx@TA定番演出@Aul2Box_Text", "object", "object", {
                    ow, oh, 1.0, sweep_u, 0.0, c1r, c1g, c1b, c2r, c2g, c2b, 0.06
                }, "copy", "clamp")
            end
        elseif p_id == 15 then
            local scroll_u = use_tp and (t / totalt) or (prog * 0.01)
            if cfg.ease then scroll_u = cfg.ease(scroll_u) end
            if rev then scroll_u = 1.0 - scroll_u end
            local span_h = math_max(amp * 5.0, (obj.screen_h or 1080) + oh + 120.0)
            obj.oy = obj.oy + (0.5 - scroll_u) * span_h * spd
        elseif p_id == 16 then
            local e = eval_pole_zero(u, df, dz, dr)
            if has_ps then
                local ep = math_floor(math_max(4, math_min(160, pad)))
                obj.effect("領域拡張", "左", ep, "上", ep, "右", ep, "下", ep)
                ow, oh = obj.w or ow, obj.h or oh
                B.render.pixel(obj,"ps_ta_preset_fx@TA定番演出@Aul2Box_Text", "object", "object", {
                    ow, oh, 4.0, G.saturate(e), 0.0, c1r, c1g, c1b, c2r, c2g, c2b, bg_a
                }, "copy", "clamp")
            end
        elseif p_id == 17 then
            local e = eval_pole_zero(u, df * 1.05 * spd, dz, dr)
            local inv = 1.0 - e
            obj.ry = (obj.ry or 0.0) + 180.0 * inv
            obj.rx = (obj.rx or 0.0) + 35.0 * inv
            obj.alpha = (obj.alpha or 1.0) * G.smoothstep(0.0, 0.25, u)
        elseif p_id == 18 then
            local sim_u = (not cfg.ease and use_tp and not rev) and math_max(0.0, lt / math_max(adur / spd, 0.05)) or u
            local e = eval_pole_zero(sim_u, df * 1.45 * spd, math_min(dz, 0.28), 0.9)
            local inv = 1.0 - e
            obj.oy = obj.oy + amp * 0.95 * inv
            obj.rz = (obj.rz or 0.0) - 32.0 * inv
            local sc = math_max(0.01, G.lerp(0.35, 1.0, e))
            obj.sx = (obj.sx or 1.0) * sc
            obj.sy = (obj.sy or 1.0) * sc
            obj.alpha = (obj.alpha or 1.0) * G.smoothstep(0.0, 0.14, u)
        elseif p_id == 19 then
            local e = cfg.ease and u or 1.0 - (1.0 - u) * (1.0 - u) * (1.0 - u)
            local inv = 1.0 - e
            local sc = math_max(0.05, G.lerp(1.0 + amp * 0.008, 1.0, e))
            obj.sx = (obj.sx or 1.0) * sc
            obj.sy = (obj.sy or 1.0) * sc
            obj.alpha = (obj.alpha or 1.0) * e
            if has_ps and inv > 0.01 then
                B.render.pixel(obj,"ps_ta_preset_fx@TA定番演出@Aul2Box_Text", "object", "object", {
                    ow, oh, 3.0, inv, 0.0, c1r, c1g, c1b, c2r, c2g, c2b, math_min(1.0, amp / 200.0)
                }, "copy", "clamp")
            end
        elseif p_id == 20 then
            local fly_ang = (sang_rnd and (r0 * 360.0) or sang) * DEG2RAD
            local fly_cx, fly_cy = math_cos(fly_ang) * sdist, math_sin(fly_ang) * sdist
            local signed_rv = (math_abs(svel) > 1e-3) and (svel * spd) or math_max(45.0, amp * 2.4 * spd)
            if sconst and use_tp then
                local ta = math_max(0.05, math_abs(360.0 / math_max(math_abs(signed_rv), 1.0)))
                local ts = t_eff - swait
                local i_spin
                if is_exit_phase then
                    local rem_s = (totalt - t) - swait
                    i_spin = (ta - rem_s + rank * cdel) / ta
                else
                    i_spin = (ta - ts + rank * cdel) / ta
                end
                if cfg.ease and i_spin > 0.0 and i_spin < 1.0 then i_spin = 1.0 - cfg.ease(1.0 - i_spin) end
                if i_spin > 0.0 then
                    if i_spin > 1.0 then
                        obj.alpha = (obj.alpha or 1.0) * G.saturate(1.0 - (i_spin - 1.0) * 2.5)
                    end
                    obj.ox = obj.ox + fly_cx * i_spin * io_sgn
                    obj.oy = obj.oy + fly_cy * i_spin * io_sgn
                    obj.rx = (obj.rx or 0.0) + signed_rv * i_spin * sx_on * io_sgn
                    obj.ry = (obj.ry or 0.0) + signed_rv * i_spin * sy_on * io_sgn
                    obj.rz = (obj.rz or 0.0) + signed_rv * i_spin * sz_on * io_sgn
                end
            else
                local e = cfg.ease and u or 1.0 - (1.0 - u) ^ 4
                local inv = 1.0 - e
                local spin_sgn = (signed_rv < 0.0) and -1.0 or 1.0
                local spin_deg = math_max(180.0, math_abs(signed_rv) * 1.5) * spin_sgn
                obj.ox = obj.ox + fly_cx * inv * io_sgn
                obj.oy = obj.oy + fly_cy * inv * io_sgn
                obj.rx = (obj.rx or 0.0) + spin_deg * inv * sx_on * io_sgn
                obj.ry = (obj.ry or 0.0) + spin_deg * inv * sy_on * io_sgn
                obj.rz = (obj.rz or 0.0) + spin_deg * inv * sz_on * io_sgn
                local sc = math_max(0.01, G.lerp(0.2, 1.0, e))
                obj.sx = (obj.sx or 1.0) * sc
                obj.sy = (obj.sy or 1.0) * sc
                obj.alpha = (obj.alpha or 1.0) * G.smoothstep(0.0, 0.2, u)
            end
        elseif p_id == 21 then
            local pw21 = safe_clamp(cfg.p21_pow, 0.5, 6.0, 3.0)
            local e = cfg.ease and u or 1.0 - ((1.0 - u) ^ pw21)
            local piv21 = safe_clamp(cfg.p21_piv, -100.0, 100.0, 0.0) * 0.01
            local rel_pos = ((u_norm - 0.5) * 2.0) - piv21
            local delta_k = rel_pos * amp * 1.8 * (1.0 - e)
            if safe_clamp(cfg.p21_vert, 0, 1, 0) >= 0.5 then
                obj.oy = obj.oy + delta_k
            else
                obj.ox = obj.ox + delta_k
            end
            if safe_clamp(cfg.p21_fade, 0, 1, 1) >= 0.5 then
                obj.alpha = (obj.alpha or 1.0) * e
            end
        elseif p_id == 22 then
            local damp = math_exp(-t * 0.45)
            local swing = math_sin(t * 2.6 * spd + r0 * TWO_PI) * (0.25 + 0.75 * damp) * 22.0
            local drop = (1.0 - eval_pole_zero(u, df * 0.9, 0.48, 0.5)) * amp * 1.4
            obj.oy = obj.oy - drop
            obj.rz = (obj.rz or 0.0) + swing
            obj.alpha = (obj.alpha or 1.0) * G.smoothstep(0.0, 0.15, u)
        elseif p_id == 23 then
            local env = use_tp and 1.0 or G.saturate(prog * 0.01)
            local ph = u_norm * TWO_PI * 1.25 + t * 2.2 * spd
            local oz_v = math_sin(ph) * amp * 1.1 * env
            obj.oz = obj.oz + oz_v
            obj.oy = obj.oy + math_cos(ph * 0.8) * amp * 0.35 * env
            obj.ry = (obj.ry or 0.0) + math_cos(ph) * 32.0 * env
            obj.alpha = (obj.alpha or 1.0) * G.clamp(1.0 - math_max(0.0, oz_v) / math_max(amp * 2.2, 120.0), 0.25, 1.0)
        else
            local su = use_tp and (t / totalt) or (prog * 0.01)
            if cfg.ease then su = cfg.ease(su) end
            if rev then su = 1.0 - su end
            local span_w = math_max(amp * 6.0, (obj.screen_w or 1920) + ow + 160.0)
            local row_dir = (num == 1 or (idx % 2) == 0) and 1.0 or -1.0
            obj.ox = obj.ox + (0.5 - su) * span_w * spd * row_dir
        end
    end

    local function hash01_ext(i, salt, sd)
        if G and type(G.philox4x32) == "function" then
            return (G.philox4x32(i + 1, sd, salt + 17, 41, 7, 19))
        end
        local v = math_sin(i * 127.1 + salt * 311.7 + sd * 74.7) * 43758.5453123
        return v - math_floor(v)
    end

    local function calc_rank6(ci, n, ord, sd)
        if n <= 1 then return 0.0 end
        if ord == 1 then return (n - 1) - ci
        elseif ord == 2 then
            local perm = {}
            for k = 0, n - 1 do perm[k + 1] = k end
            for k = n - 1, 1, -1 do
                local j = math_floor(hash01_ext(k, 31, sd) * (k + 1))
                if j > k then j = k end
                perm[k + 1], perm[j + 1] = perm[j + 1], perm[k + 1]
            end
            return perm[ci + 1] or ci
        elseif ord == 3 then
            return hash01_ext(ci, 59, sd) * (n - 1)
        elseif ord == 4 then
            return math_abs((n - 1) * 0.5 - ci)
        elseif ord == 5 then
            local mid = (n - 1) * 0.5
            return mid - math_abs(mid - ci)
        end
        return ci
    end

    local function run_cat_1()
        local mode = math_floor(safe_clamp(cfg.tx_mode, 0, 9, 0))
        local dur_v = safe_clamp(cfg.tx_dur, -5.0, 5.0, 0.55)
        if math_abs(dur_v) < 0.01 then dur_v = (dur_v < 0.0) and -0.01 or 0.01 end
        local step_v = safe_clamp(cfg.tx_step, 0.0, 5.0, 0.08)
        local ord_v = math_floor(safe_clamp(cfg.tx_ord, 0, 5, 0))
        local sync_on = (safe_clamp(cfg.tx_sync, 0, 1, 0) >= 0.5)
        local sd = math_floor(safe_clamp(cfg.tx_seed, 1, 99999, 101))

        local idx = math_max(0, math_floor(safe_clamp(obj.index, 0, 100000, 0)))
        local raw_num = safe_clamp(obj.num, 0, 100000, 1)
        local num = (raw_num <= 0) and 1 or math_floor(raw_num)
        local t = safe_clamp(obj.time, 0.0, 1e6, 0.0)
        local totalt = math_max(safe_clamp(obj.totaltime, 0.01, 1e6, 1.0), 0.01)
        local fps = safe_clamp(obj.framerate, 1.0, 240.0, 60.0)
        local cur_frame = math_floor(safe_clamp(obj.frame, 0, 1e7, 0))
        if cfg.ease and mode == 2 then cur_frame = math_floor(sat01(cfg.ease(t / totalt)) * totalt * fps + 0.5) end
        local ow = safe_clamp(obj.w, 0.0, 16384.0, 0.0)
        local oh = safe_clamp(obj.h, 0.0, 16384.0, 0.0)
        local has_ps = (type(obj.pixelshader) == "function" and ow > 0 and oh > 0)

        obj.ox = safe_clamp(obj.ox, -1e6, 1e6, 0.0)
        obj.oy = safe_clamp(obj.oy, -1e6, 1e6, 0.0)
        obj.oz = safe_clamp(obj.oz, -1e6, 1e6, 0.0)

        local classic = mode==2 and cfg.tx_classic==1
        if classic and cfg.tx_dur==0 then return end
        if classic then dur_v=cfg.tx_dur end
        local function schedule(k)
            -- Match the original division at the inclusive first frame.
            if classic and ord_v==2 then return obj.rand(0,100*(num-1),-k-1,0)/100 end
            return calc_rank6(k,num,ord_v,sd)
        end
        local rank = schedule(idx)
        local tb = sync_on and (step_v / math_max(num, 1)) or step_v

        local function ease_remaining(iv)
            if not cfg.ease or iv <= 0 or iv >= 1 then return iv end
            return 1.0 - sat01(cfg.ease(1.0 - iv))
        end

        local function calc_rem(rk)
            local t_a = sync_on and (dur_v * (1.0 - rk / math_max(num, 1))) or dur_v
            if not classic and math_abs(t_a) < 0.005 then t_a = (t_a < 0.0) and -0.005 or 0.005 end
            if t_a < 0.0 then
                local span = classic and cfg.tx_real_glyph==0 and num-1 or num
                return ease_remaining((t_a - span * tb - t + totalt + rk * tb) / t_a)
            else
                return ease_remaining((t_a - t + rk * tb) / t_a)
            end
        end

        if mode == 0 then
            -- Split-slice entry
            local iv = calc_rem(rank)
            if iv > 0.0 then
                if iv >= 1.0 then obj.alpha = 0.0; return end
                local d2 = (cfg.ease and iv or iv * iv) * safe_clamp(cfg.tx_sp_dist, 0.0, 2000.0, 480.0)
                local bpx = iv * safe_clamp(cfg.tx_sp_blur, 0.0, 120.0, 36.0)
                local is_h = (safe_clamp(cfg.tx_sp_h, 0, 1, 0) >= 0.5)
                if has_ps and bpx > 0.4 then
                    local ep = math_floor(math_min(160, math_max(4, bpx * 1.1)))
                    if is_h then
                        obj.effect("領域拡張", "左", ep, "右", ep)
                    else
                        obj.effect("領域拡張", "上", ep, "下", ep)
                    end
                    ow, oh = obj.w or ow, obj.h or oh
                    B.render.pixel(obj,"ps_ta_ext_dirblur@TA定番演出@Aul2Box_Text", "object", "object", {
                        ow, oh, bpx, is_h and 0.0 or (math_pi * 0.5), 0.0, 0.0, 0.0, 0.0
                    }, "copy", "clip")
                end
                local a_c = sat01(1.0 - iv * 0.65)
                obj.effect()
                if is_h then
                    obj.draw( d2, 0.0, 0.0, 1.0, a_c)
                    obj.draw(-d2, 0.0, 0.0, 1.0, a_c)
                else
                    obj.draw(0.0,  d2, 0.0, 1.0, a_c)
                    obj.draw(0.0, -d2, 0.0, 1.0, a_c)
                end
            end
            return
        elseif mode == 1 then
            -- Yin-Yang orbit convergence
            local mid = (num - 1) * 0.5
            local rk_yy = (ord_v == 0) and (mid - math_abs(mid - idx)) or rank
            local iv = calc_rem(rk_yy)
            if iv > 0.0 then
                if iv >= 1.0 then obj.alpha = 0.0; return end
                local pw = safe_clamp(cfg.tx_yy_pow, 0.5, 5.0, 2.0)
                local p = cfg.ease and iv or iv ^ pw
                local ang = safe_clamp(cfg.tx_yy_rot, -1440.0, 1440.0, 360.0) * p * DEG2RAD
                local ca, sa = math_cos(ang), math_sin(ang)
                local ox0, oy0 = obj.ox, obj.oy
                local rx = ox0 * (1.0 - p)
                local ry = oy0 * (1.0 - p)
                obj.ox = rx * ca - ry * sa
                obj.oy = rx * sa + ry * ca
                if safe_clamp(cfg.tx_yy_self, 0, 1, 1) >= 0.5 then
                    obj.rz = (obj.rz or 0.0) + ang * RAD2DEG
                end
                obj.alpha = (obj.alpha or 1.0) * sat01(1.0 - p)
            end
            return
        elseif mode == 2 then
            -- Real-glyph scramble via obj.load("text", ...) OR frame cache bus
            local iv = calc_rem(rank)
            local step_f = math_max(1, math_floor(safe_clamp(cfg.tx_rn_f, 1, 30, 3)))
            local real_g = (safe_clamp(cfg.tx_real_glyph, 0, 1, 0) >= 0.5)
            if classic and not real_g then
                return draw_classic_glyphs(obj,cfg,idx,num,math_floor(cur_frame/step_f),
                    function(k) return calc_rem(schedule(k)) end)
            end
            local key = tostring(obj.layer or 0) .. "_" .. tostring(obj.effect_id or 1)
            _G._AUL2_BUS = _G._AUL2_BUS or {}
            _G._AUL2_BUS.ta_glyphs = _G._AUL2_BUS.ta_glyphs or {}
            local slot = _G._AUL2_BUS.ta_glyphs[key]
            if not slot or slot.num ~= num then
                slot = { num = num, ready = {} }
                _G._AUL2_BUS.ta_glyphs[key] = slot
            end
            local my_cache = "cache:aul2_ta_rn_" .. key .. "_" .. tostring(idx)
            if not real_g and ow > 0 and oh > 0 then
                pcall(obj.copybuffer, my_cache, "object")
                slot.ready[idx] = true
            end
            if iv > 0.0 then
                if iv > 1.0 or (iv == 1.0 and not classic) then obj.alpha = 0.0; return end
                if real_g then
                    local pool_s = (type(cfg.tx_rn_chars) == "string" and cfg.tx_rn_chars ~= "") and cfg.tx_rn_chars or "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789"
                    local chars_p = {}
                    local ci_p, plen = 1, #pool_s
                    while ci_p <= plen do
                        local b = pool_s:byte(ci_p)
                        local stp = (b >= 0xF0) and 4 or ((b >= 0xE0) and 3 or ((b >= 0xC0) and 2 or 1))
                        chars_p[#chars_p + 1] = pool_s:sub(ci_p, ci_p + stp - 1)
                        ci_p = ci_p + stp
                    end
                    if #chars_p > 0 then
                        local tick_r = math_floor(cur_frame / step_f)
                        local pi = (math_floor(hash01_ext(idx + tick_r * 13, 67, sd) * #chars_p) % #chars_p) + 1
                        local f_rn = (type(cfg.tx_rn_font) == "string" and cfg.tx_rn_font ~= "") and cfg.tx_rn_font or "Meiryo"
                        local c_rn = math_floor(safe_clamp(tonumber(cfg.tx_rn_col), 0, 16777215, 0xffffff))
                        local sz_rn = math_max(16, math_min(512, math_floor(math_max(ow, oh, 48))))
                        if type(obj.setfont) == "function" then
                            pcall(obj.setfont, f_rn, sz_rn, 0, c_rn, 0x000000)
                        end
                        pcall(obj.load, "text", chars_p[pi])
                    end
                elseif num > 1 then
                    local pick = (math_floor(cur_frame / step_f) + idx * 3 + sd) % num
                    if slot.ready[pick] then
                        pcall(obj.copybuffer, "object", "cache:aul2_ta_rn_" .. key .. "_" .. tostring(pick))
                    end
                end
                local dy = safe_clamp(cfg.tx_rn_dy, -1000.0, 1000.0, 32.0)
                local sc0 = safe_clamp(cfg.tx_rn_sc, 0.0, 800.0, 100.0) * 0.01
                local sc = sc0 + (1.0 - sc0) * (1.0 - iv)
                obj.oy = obj.oy + dy * iv * iv
                if classic then
                    obj.zoom = obj.zoom + (sc0-1)*iv*iv
                else
                    obj.sx = (obj.sx or 1.0) * math_max(0.01, sc)
                    obj.sy = (obj.sy or 1.0) * math_max(0.01, sc)
                end
                if safe_clamp(cfg.tx_rn_fade, 0, 1, 1) >= 0.5 then
                    obj.alpha = (obj.alpha or 1.0) * sat01(1.0 - iv * iv)
                end
            end
            return
        elseif mode == 3 then
            -- Bouncy squash-stretch (poyoyon)
            local iv = calc_rem(rank)
            if iv > 0.0 then
                if iv >= 1.0 then obj.alpha = 0.0; return end
                local frc = safe_clamp(cfg.tx_py_frc, 0.0, 8.0, 2.2)
                local amp = safe_clamp(cfg.tx_py_amp, 0.0, 200.0, 100.0) * 0.01
                local pol = math_floor(safe_clamp(cfg.tx_py_pol, 0, 4, 0))
                local bv = poyoyon_eval(iv, frc)
                local px, py = 1.0, 1.0
                if pol == 1 then px, py = 0.0, 1.0
                elseif pol == 2 then px, py = 1.0, 0.0
                elseif pol == 3 then px, py = -1.0, 1.0
                elseif pol == 4 then px, py = 1.0, -1.0 end
                obj.sx = (obj.sx or 1.0) * math_max(0.01, 1.0 - bv * px * amp)
                obj.sy = (obj.sy or 1.0) * math_max(0.01, 1.0 - bv * py * amp)
            end
            return
        elseif mode == 4 then
            -- Stand-up 3D hinge
            local iv = calc_rem(rank)
            if iv > 0.0 then
                if iv >= 1.0 then obj.alpha = 0.0; return end
                local frc = safe_clamp(cfg.tx_su_frc, 0.0, 8.0, 2.0)
                local base_ang = safe_clamp(cfg.tx_su_ang, -180.0, 180.0, 90.0)
                local bv = poyoyon_eval(iv, frc)
                local rad = bv * base_ang * DEG2RAD
                obj.rx = (obj.rx or 0.0) - bv * base_ang
                obj.oy = obj.oy + oh * (1.0 - math_cos(rad)) * 0.5
                obj.oz = obj.oz + oh * math_sin(rad) * 0.5
            end
            return
        elseif mode == 5 then
            -- Bead-chain follow
            local dir_deg = safe_clamp(cfg.tx_bd_dir, -360.0, 360.0, 0.0)
            local spread = safe_clamp(cfg.tx_bd_ang, 0.0, 360.0, 48.0)
            local sp_r = safe_clamp(cfg.tx_bd_sp, 10.0, 300.0, 95.0) * 0.01
            local min_sc = safe_clamp(cfg.tx_bd_min, 20.0, 100.0, 65.0) * 0.01
            local do_rot = (safe_clamp(cfg.tx_bd_rot, 0, 1, 1) >= 0.5)
            local base_step = math_max(ow, oh, 24.0) * sp_r
            local cx, cy = 0.0, 0.0
            local prev_sc = min_sc + (1.0 - min_sc) * hash01_ext(0, 71, sd)
            local my_ang = dir_deg
            local my_sc = prev_sc
            for j = 1, idx do
                local j_sc = min_sc + (1.0 - min_sc) * hash01_ext(j, 71, sd)
                local a_j = dir_deg + (hash01_ext(j, 73, sd) - 0.5) * spread
                local rad = a_j * DEG2RAD
                local dl = base_step * 0.5 * (prev_sc + j_sc)
                cx = cx + math_cos(rad) * dl
                cy = cy + math_sin(rad) * dl
                prev_sc = j_sc
                my_sc = j_sc
                my_ang = a_j
            end
            obj.ox = cx
            obj.oy = cy
            obj.sx = (obj.sx or 1.0) * my_sc
            obj.sy = (obj.sy or 1.0) * my_sc
            if do_rot then
                obj.rz = (obj.rz or 0.0) + my_ang
            end
            return
        elseif mode == 6 then
            -- Trail ribbon along layer's own keyframed XY path
            local use_tm = (safe_clamp(cfg.tx_tr_tm, 0, 1, 1) >= 0.5)
            local pos_r = use_tm and (t / totalt) or (safe_clamp(cfg.tx_tr_pos, 0.0, 100.0, 50.0) * 0.01)
            if cfg.ease then pos_r = sat01(cfg.ease(pos_r)) end
            local tr_sp = safe_clamp(cfg.tx_tr_sp, 0.0, 5.0, 0.12)
            local hide_ends = (safe_clamp(cfg.tx_tr_hid, 0, 1, 1) >= 0.5)
            local ts = pos_r * (totalt + math_max(num - 1, 0) * tr_sp) - idx * tr_sp
            if ts < 0.0 or ts > totalt then
                if hide_ends then obj.alpha = 0.0; return end
                ts = safe_clamp(ts, 0.0, totalt, 0.0)
            end
            local dt = 1.0 / fps
            local bx = safe_clamp(obj.getvalue("x"), -1e6, 1e6, 0.0)
            local by = safe_clamp(obj.getvalue("y"), -1e6, 1e6, 0.0)
            local x0 = safe_clamp(obj.getvalue("x", ts), -1e6, 1e6, bx)
            local y0 = safe_clamp(obj.getvalue("y", ts), -1e6, 1e6, by)
            local x1 = safe_clamp(obj.getvalue("x", math_min(totalt, ts + dt)), -1e6, 1e6, x0)
            local y1 = safe_clamp(obj.getvalue("y", math_min(totalt, ts + dt)), -1e6, 1e6, y0)
            obj.ox = x0 - bx
            obj.oy = y0 - by
            local dx, dy = x1 - x0, y1 - y0
            if math_abs(dx) + math_abs(dy) > 1e-4 then
                obj.rz = (obj.rz or 0.0) + math_atan2(dy, dx) * RAD2DEG
            end
            return
        elseif mode == 7 then
            -- Custom index-order entry
            local seq_s = (type(cfg.tx_cu_seq) == "string") and cfg.tx_cu_seq or ""
            local order_list = {}
            if seq_s:find(",") then
                for tok in seq_s:gmatch("[^,%s]+") do
                    local v = tonumber(tok)
                    if v then order_list[#order_list + 1] = math_floor(v) end
                end
            else
                local clean = seq_s:gsub("%s+", "")
                for p = 1, #clean, 2 do
                    local v = tonumber(clean:sub(p, p + 1))
                    if v then order_list[#order_list + 1] = math_floor(v) end
                end
            end
            local rk_cu = idx
            for pos_k = 1, #order_list do
                if order_list[pos_k] == idx then
                    rk_cu = pos_k - 1
                    break
                end
            end
            local iv = calc_rem(rk_cu)
            if iv > 0.0 then
                if iv >= 1.0 then obj.alpha = 0.0; return end
                local pw = safe_clamp(cfg.tx_cu_pw, 0.5, 5.0, 2.0)
                local p = cfg.ease and iv or iv ^ pw
                obj.ox = obj.ox + safe_clamp(cfg.tx_cu_dx, -2000.0, 2000.0, 0.0) * p
                obj.oy = obj.oy + safe_clamp(cfg.tx_cu_dy, -2000.0, 2000.0, 80.0) * p
                obj.oz = obj.oz + safe_clamp(cfg.tx_cu_dz, -2000.0, 2000.0, 0.0) * p
                obj.rx = (obj.rx or 0.0) + safe_clamp(cfg.tx_cu_rx, -720.0, 720.0, 0.0) * p
                obj.ry = (obj.ry or 0.0) + safe_clamp(cfg.tx_cu_ry, -720.0, 720.0, 0.0) * p
                obj.rz = (obj.rz or 0.0) + safe_clamp(cfg.tx_cu_rz, -720.0, 720.0, -30.0) * p
                local sc0 = safe_clamp(cfg.tx_cu_sc, 0.0, 400.0, 60.0) * 0.01
                local sc = math_max(0.01, sc0 + (1.0 - sc0) * (1.0 - p))
                obj.sx = (obj.sx or 1.0) * sc
                obj.sy = (obj.sy or 1.0) * sc
                if safe_clamp(cfg.tx_cu_fade, 0, 1, 1) >= 0.5 then
                    obj.alpha = (obj.alpha or 1.0) * sat01(1.0 - p)
                end
            end
            return
        elseif mode == 8 then
            -- Line-by-line slicer
            if ow <= 0 or oh <= 0 then return end
            local lsub = math_floor(safe_clamp(cfg.tx_ln_sub, 0, 2, 0))
            if cfg.ease and lsub ~= 0 then t = cfg.ease(t / totalt) * totalt end
            local lcnt = math_max(1, math_floor(safe_clamp(cfg.tx_ln_cnt, 1, 128, 3)))
            local amp = safe_clamp(cfg.tx_ln_amp, 0.0, 1500.0, 180.0)
            local spd = safe_clamp(cfg.tx_ln_spd, 0.1, 10.0, 1.0)
            local sdir_m = math_floor(safe_clamp(cfg.tx_ln_sdir, 0, 2, 0))
            local zamp = safe_clamp(cfg.tx_ln_z, 0.0, 1200.0, 120.0)
            local hw, hh = ow * 0.5, oh * 0.5
            local strip_h = oh / lcnt
            local drawn_q = 0
            obj.effect()
            for li = 0, lcnt - 1 do
                local y0 = -hh + li * strip_h
                local y1 = y0 + strip_h
                local v0, v1 = li / lcnt, (li + 1) / lcnt
                local dx, dy, dz, a_l, sc_l = 0.0, 0.0, 0.0, 1.0, 1.0
                if lsub == 0 then
                    local rk_l = calc_rank6(li, lcnt, ord_v, sd)
                    local tb_l = sync_on and (step_v / math_max(lcnt, 1)) or step_v
                    local t_a = sync_on and (dur_v * (1.0 - rk_l / math_max(lcnt, 1))) or dur_v
                    if math_abs(t_a) < 0.005 then t_a = (t_a < 0.0) and -0.005 or 0.005 end
                    local iv = (t_a < 0.0) and ((t_a - lcnt * tb_l - t + totalt + rk_l * tb_l) / t_a) or ((t_a - t + rk_l * tb_l) / t_a)
                    if iv >= 1.0 then
                        a_l = 0.0
                    elseif iv > 0.0 then
                        local p = cfg.ease and ease_remaining(iv) or iv * iv
                        dy = amp * p
                        dz = zamp * p
                        a_l = sat01(1.0 - p)
                    end
                elseif lsub == 1 then
                    local h0, h1, h2 = hash01_ext(li, 11, sd), hash01_ext(li, 13, sd), hash01_ext(li, 17, sd)
                    dx = (h0 - 0.5) * amp * 2.0 + (h1 - 0.5) * 40.0 * spd * t
                    dy = (h1 - 0.5) * amp * 0.8
                    dz = (h2 - 0.5) * zamp * 2.0
                    sc_l = 0.65 + 0.55 * h0
                else
                    local h0, h1 = hash01_ext(li, 23, sd), hash01_ext(li, 29, sd)
                    local dir_s
                    if sdir_m == 1 then dir_s = 1.0
                    elseif sdir_m == 2 then dir_s = -1.0
                    else dir_s = ((li % 2) == 0) and 1.0 or -1.0 end
                    local span_w = math_max(ow + (obj.screen_w or 1920) * 0.5, amp * 4.0)
                    local u_s = ((t * spd * (0.45 + 0.55 * h0)) % 1.0) - 0.5
                    dx = u_s * span_w * dir_s
                    dz = (h1 - 0.5) * zamp
                end
                if a_l > 1e-3 then
                    local cy = (y0 + y1) * 0.5
                    local hsh = strip_h * 0.5 * sc_l
                    local hsw = hw * sc_l
                    obj.drawpoly({
                        { dx - hsw, cy + dy - hsh, dz, 0.0, v0 },
                        { dx + hsw, cy + dy - hsh, dz, 1.0, v0 },
                        { dx + hsw, cy + dy + hsh, dz, 1.0, v1 },
                        { dx - hsw, cy + dy + hsh, dz, 0.0, v1 },
                    }, 4, a_l)
                    drawn_q = drawn_q + 1
                end
            end
            if drawn_q == 0 then obj.alpha = 0.0 end
            return
        else
            -- Mode 9: 1-axis / arbitrary-angle directional blur entry
            local iv = calc_rem(rank)
            if iv > 0.0 then
                if iv >= 1.0 then obj.alpha = 0.0; return end
                local p = cfg.ease and iv or iv * iv
                local is_v = (safe_clamp(cfg.tx_ax_v, 0, 1, 0) >= 0.5)
                local bpx = p * safe_clamp(cfg.tx_ax_blur, 0.0, 180.0, 54.0)
                local str = 1.0 + p * (safe_clamp(cfg.tx_ax_str, 1.0, 6.0, 2.8) - 1.0)
                local fly = p * safe_clamp(cfg.tx_ax_fly, -2000.0, 2000.0, 0.0)
                local ax_ang = safe_clamp(cfg.tx_ax_ang, -360.0, 360.0, 0.0)
                local use_ang = (math_abs(ax_ang) > 1e-3)
                local rad_ax = use_ang and (ax_ang * DEG2RAD) or (is_v and (math_pi * 0.5) or 0.0)
                if use_ang then
                    local ca, sa = math_cos(rad_ax), math_sin(rad_ax)
                    obj.ox = obj.ox + ca * fly
                    obj.oy = obj.oy + sa * fly
                    local sx_f = 1.0 + (str - 1.0) * math_abs(ca)
                    local sy_f = 1.0 + (str - 1.0) * math_abs(sa)
                    obj.sx = (obj.sx or 1.0) * sx_f
                    obj.sy = (obj.sy or 1.0) * sy_f
                elseif is_v then
                    obj.sy = (obj.sy or 1.0) * str
                    obj.sx = (obj.sx or 1.0) / math_max(0.35, 1.0 + p * 0.65)
                    obj.oy = obj.oy + fly
                else
                    obj.sx = (obj.sx or 1.0) * str
                    obj.sy = (obj.sy or 1.0) / math_max(0.35, 1.0 + p * 0.65)
                    obj.ox = obj.ox + fly
                end
                if safe_clamp(cfg.tx_ax_fade, 0, 1, 1) >= 0.5 then
                    obj.alpha = (obj.alpha or 1.0) * sat01(1.0 - p)
                end
                if has_ps and bpx > 0.4 then
                    local ep = math_floor(math_min(160, math_max(4, bpx * 1.1)))
                    if use_ang then
                        local ex = math_floor(math_max(4, ep * math_abs(math_cos(rad_ax))))
                        local ey = math_floor(math_max(4, ep * math_abs(math_sin(rad_ax))))
                        obj.effect("領域拡張", "左", ex, "右", ex, "上", ey, "下", ey)
                    elseif is_v then
                        obj.effect("領域拡張", "上", ep, "下", ep)
                    else
                        obj.effect("領域拡張", "左", ep, "右", ep)
                    end
                    ow, oh = obj.w or ow, obj.h or oh
                    B.render.pixel(obj,"ps_ta_ext_dirblur@TA定番演出@Aul2Box_Text", "object", "object", {
                        ow, oh, bpx, rad_ax, 0.0, 0.0, 0.0, 0.0
                    }, "copy", "clip")
                end
            end
        end
    end

    local function hash01_fl(i, salt, sd)
        if G and type(G.philox4x32) == "function" then
            return (G.philox4x32(i + 1, sd, salt + 19, 43, 11, 23))
        end
        local v = math_sin(i * 127.1 + salt * 311.7 + sd * 74.7) * 43758.5453123
        return v - math_floor(v)
    end

    local function run_cat_2()
        local mode = math_floor(safe_clamp(cfg.fl_mode, 0, 5, 0))
        local prog = sat01(safe_clamp(cfg.fl_prog, 0.0, 100.0, 100.0) * 0.01)
        local del_w = sat01(safe_clamp(cfg.fl_del, 0.0, 100.0, 0.0) * 0.01)
        local ord_v = math_floor(safe_clamp(cfg.fl_ord, 0, 5, 0))
        local kx = safe_clamp(cfg.fl_kx, -400.0, 400.0, 100.0) * 0.01
        local ky = safe_clamp(cfg.fl_ky, -400.0, 400.0, 100.0) * 0.01
        local i0 = math_floor(safe_clamp(cfg.fl_i0, 0, 500, 0))
        local cnt_w = math_max(1, math_floor(safe_clamp(cfg.fl_cnt, 1, 500, 16)))
        local is_add = (safe_clamp(cfg.fl_add, 0, 1, 1) >= 0.5)
        local sd = math_floor(safe_clamp(cfg.fl_seed, 1, 99999, 505))

        local idx = math_max(0, math_floor(safe_clamp(obj.index, 0, 100000, 0)))
        local raw_num = safe_clamp(obj.num, 0, 100000, 1)
        local num = (raw_num <= 0) and 1 or math_floor(raw_num)
        local ow = safe_clamp(obj.w, 0.0, 16384.0, 0.0)
        local oh = safe_clamp(obj.h, 0.0, 16384.0, 0.0)

        obj.ox = safe_clamp(obj.ox, -1e6, 1e6, 0.0)
        obj.oy = safe_clamp(obj.oy, -1e6, 1e6, 0.0)
        obj.oz = safe_clamp(obj.oz, -1e6, 1e6, 0.0)

        local rank = idx
        if num > 1 then
            if ord_v == 1 then rank = (num - 1) - idx
            elseif ord_v == 2 then rank = math_abs((num - 1) * 0.5 - idx) * 2.0
            elseif ord_v == 3 then rank = hash01_fl(idx, 5, sd) * (num - 1)
            elseif ord_v == 4 then local m = (num - 1) * 0.5; rank = (m - math_abs(m - idx)) * 2.0
            elseif ord_v == 5 then rank = hash01_fl(idx, 9, sd) * (num - 1) end
        end
        local rn = (num > 1) and (rank / (num - 1)) or 0.0
        local span = math_max(0.05, 1.0 - del_w * 0.85)
        local u_loc = sat01((prog - rn * (1.0 - span)) / span)
        local e_loc = cfg.ease and cfg.ease(u_loc) or u_loc * u_loc * (3.0 - 2.0 * u_loc)

        if mode == 0 then
            -- Per-char draggable anchors + kerning (up to 32 anchors + zoom-linked compensation)
            local anc_n = math_min(32, math_max(1, math_min(num, cnt_w)))
            if idx == 0 and type(obj.setanchor) == "function" then
                pcall(function() obj.setanchor("fl_pts", anc_n, "small", "color", 0xfacc15) end)
            end
            local zcomp = (safe_clamp(cfg.fl_zcomp, 0, 1, 0) >= 0.5)
            local z_fac = 1.0
            if zcomp then
                local zv = (type(obj.getvalue) == "function") and safe_clamp(obj.getvalue("zoom"), 1.0, 5000.0, 100.0) or 100.0
                local sx_c = safe_clamp(obj.sx, 0.01, 100.0, 1.0)
                z_fac = math_max(0.05, (zv * 0.01) * sx_c)
            end
            obj.ox = obj.ox * kx * z_fac
            obj.oy = obj.oy * ky * z_fac
            local rel = idx - i0
            if rel >= 0 and rel < anc_n and type(cfg.fl_pts) == "table" then
                local ax = safe_clamp(tonumber(cfg.fl_pts[rel * 2 + 1]), -4000, 4000, obj.ox)
                local ay = safe_clamp(tonumber(cfg.fl_pts[rel * 2 + 2]), -4000, 4000, obj.oy)
                obj.ox = obj.ox + (ax - obj.ox) * e_loc
                obj.oy = obj.oy + (ay - obj.oy) * e_loc
            end
        elseif mode == 1 then
            -- Arithmetic index stepper
            local step_i = idx * e_loc
            local dx = safe_clamp(cfg.fl_dx, -500.0, 500.0, 0.0) * step_i
            local dy = safe_clamp(cfg.fl_dy, -500.0, 500.0, 0.0) * step_i
            local dz = safe_clamp(cfg.fl_dz, -500.0, 500.0, 0.0) * step_i
            local rx = safe_clamp(cfg.fl_rx, -360.0, 360.0, 0.0) * step_i
            local ry = safe_clamp(cfg.fl_ry, -360.0, 360.0, 0.0) * step_i
            local rz = safe_clamp(cfg.fl_rz, -360.0, 360.0, 0.0) * step_i
            local dzm = safe_clamp(cfg.fl_dzm, -100.0, 200.0, 0.0) * 0.01 * step_i
            local dal = safe_clamp(cfg.fl_dal, -100.0, 100.0, 0.0) * 0.01 * step_i
            if is_add then
                obj.ox = obj.ox + dx
                obj.oy = obj.oy + dy
                obj.oz = obj.oz + dz
                obj.rx = (obj.rx or 0.0) + rx
                obj.ry = (obj.ry or 0.0) + ry
                obj.rz = (obj.rz or 0.0) + rz
                obj.sx = (obj.sx or 1.0) * math_max(0.01, 1.0 + dzm)
                obj.sy = (obj.sy or 1.0) * math_max(0.01, 1.0 + dzm)
                obj.alpha = (obj.alpha or 1.0) * sat01(1.0 + dal)
            else
                obj.ox, obj.oy, obj.oz = dx, dy, dz
                obj.rx, obj.ry, obj.rz = rx, ry, rz
                local sc = math_max(0.01, 1.0 + dzm)
                obj.sx, obj.sy = sc, sc
                obj.alpha = sat01(1.0 + dal)
            end
        elseif mode == 2 then
            -- 4-corner / random pivot anchor with position compensation
            local piv = math_floor(safe_clamp(cfg.fl_piv, 0, 5, 0))
            local cid
            if piv == 0 then cid = math_floor(hash01_fl(idx, 23, sd) * 4.0) % 4
            elseif piv == 1 then cid = idx % 4
            else cid = piv - 2 end
            local sx_p = ((cid == 0) or (cid == 2)) and -0.5 or 0.5
            local sy_p = ((cid == 0) or (cid == 1)) and -0.5 or 0.5
            local pcx, pcy = ow * sx_p * e_loc, oh * sy_p * e_loc
            obj.cx = (obj.cx or 0.0) + pcx
            obj.cy = (obj.cy or 0.0) + pcy
            obj.ox = obj.ox + pcx
            obj.oy = obj.oy + pcy
        elseif mode == 3 then
            -- Delayed scalar bus publication
            local slot_id = math_floor(safe_clamp(cfg.fl_slot, 1, 8, 1))
            local va = safe_clamp(cfg.fl_va, -1000.0, 1000.0, 0.0) * e_loc
            local vb = safe_clamp(cfg.fl_vb, -1000.0, 1000.0, 0.0) * e_loc
            local vc = safe_clamp(cfg.fl_vc, -1000.0, 1000.0, 0.0) * e_loc
            _G._AUL2_BUS = _G._AUL2_BUS or {}
            _G._AUL2_BUS.dt = _G._AUL2_BUS.dt or {}
            local f_now = math_floor(safe_clamp(obj.frame, 0, 1e7, 0))
            local st = _G._AUL2_BUS.dt[slot_id]
            if not st or st.frame ~= f_now then
                st = { frame = f_now }
                _G._AUL2_BUS.dt[slot_id] = st
            end
            st[idx] = { a = va, b = vb, c = vc, u = e_loc }
        elseif mode == 4 then
            -- Rigid-group 3D pivot scale/rotation + per-char independent scale/rotation
            local gsc = safe_clamp(cfg.fl_gsc, 5.0, 500.0, 100.0) * 0.01
            local isc = safe_clamp(cfg.fl_isc, 5.0, 500.0, 100.0) * 0.01
            local irz = safe_clamp(cfg.fl_irz, -720.0, 720.0, 0.0)
            local rx_d = safe_clamp(cfg.fl_rx, -360.0, 360.0, 0.0) * e_loc
            local ry_d = safe_clamp(cfg.fl_ry, -360.0, 360.0, 0.0) * e_loc
            local rz_d = safe_clamp(cfg.fl_rz, -360.0, 360.0, 0.0) * e_loc
            local x, y, z = obj.ox * gsc, obj.oy * gsc, obj.oz * gsc
            local cz, sz = math_cos(rz_d * DEG2RAD), math_sin(rz_d * DEG2RAD)
            x, y = x * cz - y * sz, x * sz + y * cz
            local cx, sx = math_cos(rx_d * DEG2RAD), math_sin(rx_d * DEG2RAD)
            y, z = y * cx - z * sx, y * sx + z * cx
            local cy, sy = math_cos(ry_d * DEG2RAD), math_sin(ry_d * DEG2RAD)
            x, z = x * cy + z * sy, -x * sy + z * cy
            obj.ox, obj.oy, obj.oz = x, y, z
            obj.rx = (obj.rx or 0.0) + rx_d
            obj.ry = (obj.ry or 0.0) + ry_d
            obj.rz = (obj.rz or 0.0) + rz_d + irz * e_loc
            local tot_sc = math_max(0.01, gsc * (1.0 + (isc - 1.0) * e_loc))
            obj.sx = (obj.sx or 1.0) * tot_sc
            obj.sy = (obj.sy or 1.0) * tot_sc
        else
            -- Circular / Arc placement
            local rad = safe_clamp(cfg.fl_rad, 10.0, 2000.0, 220.0)
            local span_deg = safe_clamp(cfg.fl_span, -720.0, 720.0, 360.0)
            local ang0_deg = safe_clamp(cfg.fl_ang0, -360.0, 360.0, -90.0)
            local do_tan = (safe_clamp(cfg.fl_tan, 0, 1, 1) >= 0.5)
            local frac = (math_abs(math_abs(span_deg) - 360.0) < 1e-3)
                and (idx / math_max(num, 1))
                or ((num > 1) and (idx / (num - 1)) or 0.5)
            local ang_deg = ang0_deg + frac * span_deg
            local ang_rad = ang_deg * DEG2RAD
            local tx = math_cos(ang_rad) * rad
            local ty = math_sin(ang_rad) * rad
            obj.ox = obj.ox + (tx - obj.ox) * e_loc
            obj.oy = obj.oy + (ty - obj.oy) * e_loc
            if do_tan then
                obj.rz = (obj.rz or 0.0) + (ang_deg + 90.0) * e_loc
            end
        end
    end

    local cat = math_floor(safe_clamp(cfg.ta_cat, 0, 2, 0))
    if cat == 0 then
        run_cat_0()
    elseif cat == 1 then
        run_cat_1()
    else
        run_cat_2()
    end
end

local function grid_random(k,seed)
    local a = math_sin(k*127.1+seed*74.7)*43758.5453123
    return a-math_floor(a)
end
local function grid_phase(nx,ny,order,seed,u,span)
    local low, high
    if order == 2 or order == 3 then
        low = math.sqrt((nx+1)%2+(ny+1)%2)
        high = math.sqrt((nx-1)^2+(ny-1)^2)
    end
    return function(i,j)
        local rank = 0
        if nx*ny > 1 then
            if order == 0 or order == 1 then
                rank = (i+j)/(nx+ny-2)
                if order == 1 then rank = 1-rank end
            elseif order == 2 or order == 3 then
                if high > low then
                    rank = (math.sqrt((2*i-nx+1)^2+(2*j-ny+1)^2)-low)/(high-low)
                    if order == 3 then rank = 1-rank end
                end
            elseif order == 4 then rank = grid_random(i+j*nx+1, seed)
            elseif order == 5 then rank = i/math.max(1,nx-1)
            else rank = j/math.max(1,ny-1) end
        end
        return math.max(0,math.min(1,(u-span*rank)/(1-span)))
    end
end

function B.grid_entry(o, cfg)
    local w, h = o.w, o.h
    if w < 1 or h < 1 then return end
    local u = cfg.progress * 0.01
    if cfg.auto and cfg.auto ~= 0 then
        local t = math.max(0, o.time or 0)
        local remaining = math.max(0, (o.totaltime or 1) - t)
        if cfg.dir == 1 then t = remaining
        elseif cfg.dir == 2 then t = math.min(t, remaining) end
        u = t / math.max(0.01, cfg.duration)
    elseif cfg.dir == 1 then u = 1-u
    elseif cfg.dir == 2 then u = 1-math.abs(2*u-1) end
    if u >= 1 then return end
    local order, span = cfg.order, math_min(.9999, math_max(0, cfg.span * .01))
    local spread = cfg.spread
    local nx,ny = math_min(w,cfg.cols),math_min(h,cfg.rows)
    local key=cfg.ease_parameters
    -- Diagonals need at most 127 distinct timings. Keep that compact path.
    local data,resolved
    if key and order>=2 and cfg.ease then
        data,resolved=motion_batch(o,nx,ny,order,cfg.seed,u,span,
            key[1],key[2],key[3],key[4],key[5],key[6],key[7])
    end
    local ease=resolved or cfg.ease
    local phase=not data and grid_phase(nx,ny,order,cfg.seed,u,span)
    local function offset(i,j)
        if data then return 1-data[1+j*nx+i] end
        local p=phase(i,j)
        return ease and (1-ease(p)) or (1-p)^2
    end
    if nx*ny>=8 and nx<=64 and ny<=64 and raw_type(o.effect)=="function" then
        local timing = not cfg.ease and 0 or (order<=1 and 1 or 2)
        local values = {u,span,order,cfg.seed,spread,cfg.angle,cfg.cone,cfg.x,cfg.y,cfg.z,
            cfg.scale*.01,cfg.aspect*.01,cfg.rx,cfg.ry,cfg.rz,cfg.transparency*.01,timing}
        if timing==1 then
            for d=0,nx+ny-2 do values[18+d]=offset(d,0,nx,ny) end
        elseif timing==2 then
            for j=0,ny-1 do
                for i=0,nx-1 do values[18+j*nx+i]=offset(i,j,nx,ny) end
            end
        end
        if B.render.quads(o,7,values,w,h,nx,ny) then return end
        if timing~=0 then
            offset=function(i,j) return values[18+(timing==1 and i+j or j*nx+i)] end
        end
    end
    B.draw_split_tiles(o, w, h, cfg.cols, function(i, j, nx, ny)
        local r=offset(i,j,nx,ny)
        local dx,dy = cfg.x,cfg.y
        if spread > 0 then
            local angle = (cfg.angle+(grid_random(i+j*nx+1,cfg.seed+173)-.5)*cfg.cone)*DEG2RAD
            dx,dy = dx+spread*math_sin(angle),dy-spread*math_cos(angle)
        end
        return dx*r,dy*r,cfg.z*r,math.max(0,1+(cfg.scale*.01-1)*r),
            cfg.rx*r,cfg.ry*r,cfg.rz*r,math.max(0,math.min(1,1-cfg.transparency*.01*r)),
            math.max(-1,math.min(1,cfg.aspect*.01*r))
    end, cfg.rows)
end

function B.split_entry(obj, cfg)
    obj = B.bind(obj)
    local raw_type   = _G.type
    local math_abs   = math.abs
    local math_atan2 = math.atan2
    local math_cos   = math.cos
    local math_floor = math.floor
    local math_max   = math.max
    local math_min   = math.min
    local math_sin   = math.sin
    local math_sqrt  = math.sqrt
    local DEG2RAD    = math.pi / 180.0

    local function safe_num(v, lo, hi, def)
        if raw_type(v) ~= "number" or not (v >= -1e300 and v <= 1e300) then return def end
        if not (v >= lo) then return lo end
        if not (v <= hi) then return hi end
        return v
    end



    local function h01_sp(a, b, sd)
        local h = ((a % 32749) * 1597 + (b % 32749) * 3571 + (sd % 32749) * 7919) % 32749
        h = (h * h + h * 251 + 17) % 32749
        return h / 32749.0
    end

    local w, h = obj.w, obj.h
    if raw_type(w) ~= "number" or raw_type(h) ~= "number" or not (w >= 1 and h >= 1) then return end

    local mode  = math_floor(safe_num(cfg.sp_mode, 0, 4, 0))
    local dur   = safe_num(cfg.sp_dur, -5.0, 5.0, 0.8)
    local step  = safe_num(cfg.sp_step, 0.0, 5.0, 0.08)
    local n     = math_floor(safe_num(cfg.sp_div, 1, 200, 8))
    local ord   = math_floor(safe_num(cfg.sp_ord, 0, 4, 0))
    local vdir  = (safe_num(cfg.sp_vdir, 0, 1, 0) >= 0.5)
    local vcut  = (safe_num(cfg.sp_vcut, 0, 1, 0) >= 0.5)
    local alt   = (safe_num(cfg.sp_alt, 0, 1, 0) >= 0.5)
    local pwr   = safe_num(cfg.sp_pow, 1.0, 5.0, 2.0)
    local dist_r = safe_num(cfg.sp_dist, 0.0, 400.0, 100.0) * 0.01
    local rot_d = safe_num(cfg.sp_rot, -720.0, 720.0, 180.0)
    local ang_d = safe_num(cfg.sp_ang, -360.0, 360.0, 0.0)
    local scat  = safe_num(cfg.sp_scat, 0.0, 360.0, 60.0)
    local z_off = safe_num(cfg.sp_z, -2000.0, 2000.0, 0.0)
    local asp_w = safe_num(cfg.sp_asp, -100.0, 100.0, 0.0) * 0.01
    local fade  = (safe_num(cfg.sp_fade, 0, 1, 1) >= 0.5)
    local sd    = math_floor(safe_num(cfg.sp_seed, 0, 99999, 1))

    local cur_t = safe_num(obj.time, 0.0, 1e6, 0.0)
    local tot_t = math_max(1e-4, safe_num(obj.totaltime, 1e-4, 1e6, 1.0))
    local frm   = math_floor(safe_num(obj.frame, 0, 1e7, 0))
    local tot_f = math_floor(safe_num(obj.totalframe, 1, 1e7, 60))
    local fps   = safe_num(obj.framerate, 1.0, 240.0, 60.0)

    -- Mode 3: Strobe entry & exit
    if mode == 3 then
        local cad = math_max(1, math_min(30, n))
        local in_f = math_floor(math_abs(dur) * fps + 0.5)
        local out_f = math_floor(step * fps + 0.5)
        local hide = false
        if in_f > 0 and frm <= in_f then
            if alt then
                hide = (h01_sp(math_floor(frm / cad), 19, sd) > (frm / math_max(1, in_f)))
            else
                hide = (math_floor(frm / cad) % 2 == 1)
            end
        end
        if out_f > 0 and (tot_f - frm) <= out_f then
            if alt then
                hide = hide or (h01_sp(math_floor(frm / cad), 29, sd) > ((tot_f - frm) / math_max(1, out_f)))
            else
                hide = hide or (math_floor(frm / cad) % 2 == 0)
            end
        end
        if hide then obj.alpha = 0.0 end
        return
    end

    if math_abs(dur) <= 1e-5 then return end

    local sw = safe_num(obj.screen_w, 64, 16384, w)
    local sh = safe_num(obj.screen_h, 64, 16384, h)
    local hw, hh = w * 0.5, h * 0.5
    local is_exit = (dur < 0.0)
    local abs_dur = math_abs(dur)

    local function order_u(i, total)
        if total <= 1 then return 0.0 end
        local lin = i / (total - 1)
        if ord == 1 then return 1.0 - lin
        elseif ord == 2 then return math_abs(lin - 0.5) * 2.0
        elseif ord == 3 then return 1.0 - math_abs(lin - 0.5) * 2.0
        elseif ord == 4 then return h01_sp(i + 1, 17, sd)
        end
        return lin
    end

    local function eval_r(delay_s, max_delay)
        local r
        if is_exit then
            r = (cur_t - (tot_t - abs_dur - max_delay + delay_s)) / abs_dur
        else
            r = (abs_dur + delay_s - cur_t) / abs_dur
        end
        if r <= 0.0 then return 0.0 end
        if r >= 1.0 then return 1.0 end
        return r ^ pwr
    end

    if mode == 4 then
        local tiles = math_floor(safe_num(cfg.sp_tiles, 1, 64, 8))
        local rows
        if safe_num(cfg.sp_grid, 0, 1, 0) ~= 0 then
            tiles = math_min(w, math_floor(safe_num(cfg.sp_cols, 1, 64, 8) + 0.5))
            rows = math_min(h, math_floor(safe_num(cfg.sp_rows, 1, 64, 5) + 0.5))
        end
        local max_d = step * (math_max(tiles, rows or 1) - 1)
        if (not is_exit and cur_t >= abs_dur + max_d) or (is_exit and cur_t <= tot_t - abs_dur - max_d) then return end
        local dx = safe_num(cfg.sp_dx, -400, 400, 0) * sw * 0.01
        local dy = safe_num(cfg.sp_dy, -400, 400, -100) * sh * 0.01
        local zoom = safe_num(cfg.sp_zoom, 0, 400, 100) * 0.01
        local rx = safe_num(cfg.sp_rx, -720, 720, 0)
        local ry = safe_num(cfg.sp_ry, -720, 720, 0)
        local rz = safe_num(cfg.sp_rz, -720, 720, 0)

        B.draw_split_tiles(obj, w, h, tiles, function(i, j, nx, ny)
            local u = order_u(i+j, nx+ny-1)
            if ord == 4 then u = h01_sp(j*nx+i+1, 53, sd)
            elseif ord == 2 or ord == 3 then
                local x, y = 2*i-nx+1, 2*j-ny+1
                local radius = math_sqrt(x*x+y*y)
                local rmin = math_sqrt((nx+1)%2 + (ny+1)%2)
                local rmax = math_sqrt((nx-1)^2 + (ny-1)^2)
                u = (radius-rmin) / math_max(1e-6, rmax-rmin)
                if ord == 3 and rmax > rmin then u = 1.0-u end
            end
            local r = eval_r(u * max_d, max_d)
            return dx*r, dy*r, z_off*r, 1+(zoom-1)*r, rx*r, ry*r, rz*r, fade and (1-r) or 1
        end, rows)
    elseif mode == 0 then
        -- Slice split entry/exit
        local max_d = step * math_max(0, n - 1)
        local verts, vn = {}, 0
        local drawn = false
        for i = 0, n - 1 do
            local u_ord = order_u(i, n)
            local r = eval_r(u_ord * max_d, max_d)
            local al = fade and (1.0 - r) or 1.0
            if al > 1e-4 then
                local sgn = (alt and (i % 2 == 1)) and -1.0 or 1.0
                local ox = (not vdir) and (sw * dist_r * r * sgn) or 0.0
                local oy = vdir and (sh * dist_r * r * sgn) or 0.0
                local oz = z_off * r
                local x0, y0, x1, y1, u0, v0, u1, v1
                if vcut then
                    u0, u1 = i / n, (i + 1) / n
                    v0, v1 = 0.0, 1.0
                    x0, x1 = -hw + u0 * w + ox, -hw + u1 * w + ox
                    y0, y1 = -hh + oy, hh + oy
                else
                    u0, u1 = 0.0, 1.0
                    v0, v1 = i / n, (i + 1) / n
                    x0, x1 = -hw + ox, hw + ox
                    y0, y1 = -hh + v0 * h + oy, -hh + v1 * h + oy
                end
                if fade then
                    obj.drawpoly({
                        { x0, y0, oz, u0, v0 }, { x1, y0, oz, u1, v0 },
                        { x1, y1, oz, u1, v1 }, { x0, y1, oz, u0, v1 }
                    }, 4, al)
                    drawn = true
                else
                    verts[vn + 1] = { x0, y0, oz, u0, v0 }
                    verts[vn + 2] = { x1, y0, oz, u1, v0 }
                    verts[vn + 3] = { x1, y1, oz, u1, v1 }
                    verts[vn + 4] = { x0, y1, oz, u0, v1 }
                    vn = vn + 4
                end
            end
        end
        if vn >= 4 then B.render.drawpoly(obj,verts, 4, 1.0); drawn = true end
        if not drawn then obj.alpha = 0.0 end
    elseif mode == 1 then
        -- 3D per-strip pivot rotation entry/exit
        local max_d = step * math_max(0, n - 1)
        local verts, vn = {}, 0
        local drawn = false
        for i = 0, n - 1 do
            local u_ord = order_u(i, n)
            local r = eval_r(u_ord * max_d, max_d)
            local al = fade and (1.0 - r) or 1.0
            if al > 1e-4 then
                local sgn = (alt and (i % 2 == 1)) and -1.0 or 1.0
                local rad = rot_d * r * sgn * DEG2RAD
                local ca, sa = math_cos(rad), math_sin(rad)
                local oz = z_off * r
                local q0, q1, q2, q3
                if vcut then
                    local u0, u1 = i / n, (i + 1) / n
                    local x0, x1 = -hw + u0 * w, -hw + u1 * w
                    local xc = (x0 + x1) * 0.5
                    local lx0, lx1 = x0 - xc, x1 - xc
                    local rx0, rz0 = lx0 * ca, lx0 * sa
                    local rx1, rz1 = lx1 * ca, lx1 * sa
                    q0 = { xc + rx0, -hh, oz + rz0, u0, 0.0 }
                    q1 = { xc + rx1, -hh, oz + rz1, u1, 0.0 }
                    q2 = { xc + rx1,  hh, oz + rz1, u1, 1.0 }
                    q3 = { xc + rx0,  hh, oz + rz0, u0, 1.0 }
                else
                    local v0, v1 = i / n, (i + 1) / n
                    local y0, y1 = -hh + v0 * h, -hh + v1 * h
                    local yc = (y0 + y1) * 0.5
                    local ly0, ly1 = y0 - yc, y1 - yc
                    local ry0, rz0 = ly0 * ca, -ly0 * sa
                    local ry1, rz1 = ly1 * ca, -ly1 * sa
                    q0 = { -hw, yc + ry0, oz + rz0, 0.0, v0 }
                    q1 = {  hw, yc + ry0, oz + rz0, 1.0, v0 }
                    q2 = {  hw, yc + ry1, oz + rz1, 1.0, v1 }
                    q3 = { -hw, yc + ry1, oz + rz1, 0.0, v1 }
                end
                if fade then
                    obj.drawpoly({ q0, q1, q2, q3 }, 4, al)
                    drawn = true
                else
                    verts[vn + 1] = q0; verts[vn + 2] = q1; verts[vn + 3] = q2; verts[vn + 4] = q3
                    vn = vn + 4
                end
            end
        end
        if vn >= 4 then B.render.drawpoly(obj,verts, 4, 1.0); drawn = true end
        if not drawn then obj.alpha = 0.0 end
    else
        -- N x N 2D tile grid scatter/vortex entry/exit with per-tile aspect warp
        local gn = math_max(1, math_min(32, n))
        local cw, ch = w / gn, h / gn
        local diag = math_sqrt(sw * sw + sh * sh) * dist_r
        local max_d = (step > 1e-4) and (step * math_min(gn, 16)) or (abs_dur * 0.65)
        local verts, vn = {}, 0
        local drawn = false
        for gy = 0, gn - 1 do
            local v0, v1 = gy / gn, (gy + 1) / gn
            local ty0, ty1 = -hh + v0 * h, -hh + v1 * h
            local yc = (ty0 + ty1) * 0.5
            for gx = 0, gn - 1 do
                local u0, u1 = gx / gn, (gx + 1) / gn
                local tx0, tx1 = -hw + u0 * w, -hw + u1 * w
                local xc = (tx0 + tx1) * 0.5
                local tid = gy * gn + gx
                local du
                if ord == 0 then du = (gx + gy) / math_max(1, (gn - 1) * 2)
                elseif ord == 1 then du = 1.0 - (gx + gy) / math_max(1, (gn - 1) * 2)
                elseif ord == 2 then
                    local nx = (gn > 1) and (gx / (gn - 1) - 0.5) or 0.0
                    local ny = (gn > 1) and (gy / (gn - 1) - 0.5) or 0.0
                    du = math_min(1.0, math_sqrt(nx * nx + ny * ny) * 1.42)
                elseif ord == 3 then
                    local nx = (gn > 1) and (gx / (gn - 1) - 0.5) or 0.0
                    local ny = (gn > 1) and (gy / (gn - 1) - 0.5) or 0.0
                    du = 1.0 - math_min(1.0, math_sqrt(nx * nx + ny * ny) * 1.42)
                else
                    du = h01_sp(tid + 1, 53, sd)
                end
                local r = eval_r(du * max_d, max_d)
                local al = fade and (1.0 - r) or 1.0
                if al > 1e-4 then
                    local bun = (h01_sp(tid + 1, 61, sd) - 0.5) * scat
                    local a_rad = (ang_d + bun) * DEG2RAD
                    local ox = math_sin(a_rad) * diag * r
                    local oy = -math_cos(a_rad) * diag * r
                    local oz = z_off * r
                    local rz_rad = rot_d * r * DEG2RAD
                    local ca, sa = math_cos(rz_rad), math_sin(rz_rad)
                    local sx_t = math_max(0.05, 1.0 + asp_w * r)
                    local sy_t = math_max(0.05, 1.0 - asp_w * r)
                    local hcw, hch = cw * 0.5 * sx_t, ch * 0.5 * sy_t
                    local cx, cy = xc + ox, yc + oy
                    local p0 = { cx + (-hcw * ca + hch * sa), cy + (-hcw * sa - hch * ca), oz, u0, v0 }
                    local p1 = { cx + ( hcw * ca + hch * sa), cy + ( hcw * sa - hch * ca), oz, u1, v0 }
                    local p2 = { cx + ( hcw * ca - hch * sa), cy + ( hcw * sa + hch * ca), oz, u1, v1 }
                    local p3 = { cx + (-hcw * ca - hch * sa), cy + (-hcw * sa + hch * ca), oz, u0, v1 }
                    if fade then
                        obj.drawpoly({ p0, p1, p2, p3 }, 4, al)
                        drawn = true
                    else
                        verts[vn + 1] = p0; verts[vn + 2] = p1; verts[vn + 3] = p2; verts[vn + 4] = p3
                        vn = vn + 4
                    end
                end
            end
        end
        if vn >= 4 then B.render.drawpoly(obj,verts, 4, 1.0); drawn = true end
        if not drawn then obj.alpha = 0.0 end
    end
end

function B.classic_entry(obj, cfg)
    obj = B.bind(obj)
    local raw_type   = _G.type
    local math_abs   = math.abs
    local math_atan2 = math.atan2
    local math_cos   = math.cos
    local math_exp   = math.exp
    local math_floor = math.floor
    local math_max   = math.max
    local math_min   = math.min
    local math_pi    = math.pi
    local math_sin   = math.sin
    local math_sqrt  = math.sqrt
    local DEG2RAD    = math_pi / 180.0
    local TWO_PI     = math_pi * 2.0




    local function safe_clamp(v, lo, hi, def)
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
    local function smoothstep01(x) local t = sat01(x); return t * t * (3.0 - 2.0 * t) end
    local function hex_rgb01(col)
        local c = math_floor(safe_clamp(tonumber(col), 0, 16777215, 0))
        return (math_floor(c / 65536) % 256) / 255.0, (math_floor(c / 256) % 256) / 255.0, (c % 256) / 255.0
    end
    local function hash01(i, salt, sd)
        if B and raw_type(B.philox4x32) == "function" then return (B.philox4x32(i, salt, sd, 17, 101, 202)) end
        local x = math_sin(i * 127.1 + salt * 311.7 + sd * 74.7) * 43758.5453123
        return x - math_floor(x)
    end
    local function spring_step01(u, freq, zeta, r)
        if B and B.spring and raw_type(B.spring.unit_step) == "function" then return B.spring.unit_step(u, freq, zeta, r, true) end
        local t = sat01(u)
        if t <= 0.0 then return 0.0 end
        if t >= 1.0 then return 1.0 end
        local w = TWO_PI * math_max(freq, 0.2)
        local z = math_max(zeta, 0.05)
        if z < 0.99 then
            local sq = math_sqrt(1.0 - z * z)
            return 1.0 - math_exp(-z * w * t) * (math_cos(w * sq * t) + (z / sq) * math_sin(w * sq * t))
        end
        return 1.0 - math_exp(-w * t) * (1.0 + w * t)
    end

    local w, h = obj.w, obj.h
    if raw_type(w) ~= "number" or raw_type(h) ~= "number" or not (w >= 1 and w <= 8192 and h >= 1 and h <= 8192) then return end

    local cur_t = safe_clamp(obj.time, 0.0, 1e6, 0.0)
    local tot_t = safe_clamp(obj.totaltime, 0.0, 1e6, 1.0)
    local dur   = safe_clamp(cfg.km_dur, 0.05, 10.0, 0.75)
    local dir_m = math_floor(safe_clamp(cfg.km_dir, 0, 2, 0) + 0.5)
    local prog
    if cfg.km_auto ~= 0 then
        local p_in = sat01(cur_t / dur)
        local p_out = (tot_t > 1e-4) and sat01((tot_t - cur_t) / dur) or 1.0
        prog = (dir_m == 0) and p_in or ((dir_m == 1) and p_out or math_min(p_in, p_out))
    else
        local p = safe_clamp(cfg.km_prog, 0.0, 100.0, 45.0) * 0.01
        prog = (dir_m == 1) and (1.0 - p) or ((dir_m == 2) and (1.0 - math_abs(p * 2.0 - 1.0)) or p)
    end

    local pr      = math_floor(safe_clamp(cfg.km_type, 0, 6, 0) + 0.5)
    if cfg.ease and pr < 5 and pr ~= 3 then
        prog = cfg.ease(prog)
        if pr == 0 then prog = sat01(prog) end
        if pr == 4 and tot_t > 0 then cur_t = cfg.ease(cur_t / tot_t) * tot_t end
    end
    local amp     = safe_clamp(cfg.km_amp, 0.0, 400.0, 100.0) * 0.01
    local freq    = safe_clamp(cfg.km_freq, 1.0, 64.0, 8.0)
    local damp    = safe_clamp(cfg.km_damp, 0.05, 2.5, 0.38)
    local ang_deg = safe_clamp(cfg.km_ang, -360.0, 360.0, 0.0)
    local ang_rad = ang_deg * DEG2RAD
    local axis_m  = math_floor(safe_clamp(cfg.km_axis, 0, 3, 0) + 0.5)
    local cr, cg, cb = hex_rgb01(cfg.km_col)
    local glow_v  = safe_clamp(cfg.km_glow, 0.0, 5.0, 1.4)
    local seed_v  = math_floor(safe_clamp(cfg.km_seed, 1, 9999, 101) + 0.5)
    local hw, hh  = w * 0.5, h * 0.5
    local has_ps  = (raw_type(obj.pixelshader) == "function")

    if pr == 5 then
        -- Periodic Looping Transform with Dwell/Wait (loop + wait + double-wait)
        local lp_t   = safe_clamp(cfg.km_lp_t, 0.05, 20.0, 1.0)
        local lp_w   = math_min(safe_clamp(cfg.km_lp_w, 0.0, 20.0, 0.2), lp_t - 1e-4)
        local lp_st  = safe_clamp(cfg.km_lp_st, 0.0, 60.0, 0.0)
        local lp_w2  = (cfg.km_lp_w2 ~= 0)
        local active = math_max(lp_t - lp_w, 1e-4)
        local t_rel  = math_max(cur_t - lp_st, 0.0)
        local r = 0.0
        if not lp_w2 then
            local t0 = t_rel % lp_t
            if t0 <= active and t0 > 0.0 then
                r = cfg.ease and cfg.ease(1.0 - math_abs(2.0 * t0 / active - 1.0)) or math_sin(math_pi * (t0 / active))
            end
        else
            local t1 = t_rel % (2.0 * lp_t)
            local t0 = t_rel % lp_t
            if t1 <= active then
                r = cfg.ease and cfg.ease(t0 / active) or math_sin(math_pi * 0.5 * (t0 / active))
            elseif t1 <= lp_t then
                r = 1.0
            elseif t1 <= (2.0 * lp_t - lp_w) then
                r = 1.0 - (cfg.ease and cfg.ease(t0 / active) or math_sin(math_pi * 0.5 * (t0 / active)))
            else
                r = 0.0
            end
        end
        obj.ox = safe_clamp(obj.ox, -1e5, 1e5, 0.0) + safe_clamp(cfg.km_lp_x, -2000.0, 2000.0, 0.0) * r
        obj.oy = safe_clamp(obj.oy, -1e5, 1e5, 0.0) + safe_clamp(cfg.km_lp_y, -2000.0, 2000.0, 0.0) * r
        obj.oz = safe_clamp(obj.oz, -1e5, 1e5, 0.0) + safe_clamp(cfg.km_lp_z, -2000.0, 2000.0, 0.0) * r
        obj.rx = safe_clamp(obj.rx, -1e5, 1e5, 0.0) + safe_clamp(cfg.km_lp_rx, -720.0, 720.0, 0.0) * r
        obj.ry = safe_clamp(obj.ry, -1e5, 1e5, 0.0) + safe_clamp(cfg.km_lp_ry, -720.0, 720.0, 0.0) * r
        obj.rz = safe_clamp(obj.rz, -1e5, 1e5, 0.0) + safe_clamp(cfg.km_lp_rz, -720.0, 720.0, 0.0) * r
        local zm_mul = math_max(0.01, 1.0 + safe_clamp(cfg.km_lp_zm, -100.0, 800.0, 50.0) * 0.01 * r)
        obj.zoom = safe_clamp(obj.zoom, 0.01, 100.0, 1.0) * zm_mul
        obj.aspect = safe_clamp(safe_clamp(obj.aspect, -0.99, 0.99, 0.0) + safe_clamp(cfg.km_lp_asp, -100.0, 100.0, 0.0) * 0.01 * r, -0.99, 0.99, 0.0)
        return
    elseif pr == 6 then
        -- Deterministic +/-Frame Intro/Outro Fade coupled with Dir-Blur / Zoom+Radial / Mosaic / Monocolor
        local fx_m  = math_floor(safe_clamp(cfg.km_fd_fx, 0, 3, 0) + 0.5)
        local fr_v  = math_floor(safe_clamp(cfg.km_fd_fr, -500, 500, 15) + 0.5)
        local pct   = safe_clamp(cfg.km_fd_pct, 1.0, 100.0, 100.0) * 0.01
        local str_v = safe_clamp(cfg.km_fd_str, 0.0, 1000.0, 80.0)
        local f_ang = safe_clamp(cfg.km_fd_ang, -360.0, 360.0, 0.0) * DEG2RAD
        local f_zm  = safe_clamp(cfg.km_fd_zm, -100.0, 1000.0, 250.0) * 0.01
        local fcr, fcg, fcb = hex_rgb01(cfg.km_fd_col)
        local cur_f = safe_clamp(obj.frame, 0.0, 1e7, 0.0)
        local tot_f = math_max(1.0, safe_clamp(obj.totalframe, 1.0, 1e7, 60.0))
        local t_fd, t_eff = 0.0, 0.0
        local abs_f = math_abs(fr_v)
        if fr_v > 0 and cur_f < abs_f then
            local rem = abs_f - cur_f
            t_fd  = sat01(rem / abs_f)
            t_eff = sat01(rem / math_max(abs_f * pct, 1e-4))
        elseif fr_v < 0 then
            local tail = tot_f - cur_f
            if tail < abs_f then
                local rem = abs_f - tail
                t_fd  = sat01(rem / abs_f)
                t_eff = sat01(rem / math_max(abs_f * pct, 1e-4))
            end
        end
        if cfg.ease then
            t_fd = sat01(cfg.ease(t_fd))
            t_eff = sat01(cfg.ease(t_eff))
        end
        if t_fd > 1e-5 then
            obj.alpha = safe_clamp(obj.alpha, 0.0, 1.0, 1.0) * (1.0 - t_fd)
            if fx_m == 1 then
                obj.zoom = math_max(0.01, safe_clamp(obj.zoom, 0.01, 100.0, 1.0) + f_zm * t_fd)
            end
            if has_ps and t_eff > 1e-5 and str_v > 1e-4 then
                B.render.pixel(obj,"ps_mot_fade_fx@定番登場@Aul2Box_Motion", "object", "object", {
                    w, h, fx_m, str_v * t_eff, f_ang, fcr, fcg, fcb
                }, "copy", "clamp")
            end
        end
        return
    end

    if pr == 0 then
        if has_ps then
            B.render.pixel(obj,"ps_mot_crt_tv@定番登場@Aul2Box_Motion", "object", "object", { w, h, prog, glow_v, cr, cg, cb, math_min(amp, 1.0) }, "copy", "clamp")
        else
            local sx = math_max(smoothstep01(prog / 0.42), 0.01)
            local sy = math_max(smoothstep01((prog - 0.36) / 0.60), 0.01)
            obj.drawpoly({ { -hw * sx, -hh * sy, 0, 0, 0 }, { hw * sx, -hh * sy, 0, 1, 0 }, { hw * sx, hh * sy, 0, 1, 1 }, { -hw * sx, hh * sy, 0, 0, 1 } }, 4, sat01(prog * 2.5))
        end
    elseif pr == 1 then
        local sp_f = math_max(0.8, freq * 0.35)
        local s_main = spring_step01(prog, sp_f, damp, 0.35)
        local s_sq = spring_step01(prog, sp_f * 1.15, math_max(damp * 0.72, 0.08), -0.45)
        local st = 1.0 + (s_sq - s_main) * 0.55 * amp
        local sx, sy = math_max(0.01, s_main * st), math_max(0.01, s_main / math_max(st, 0.25))
        if axis_m == 1 then sx, sy = sy, sx
        elseif axis_m == 2 then
            local blend = 0.5 - 0.5 * math_cos(TWO_PI * sp_f * prog)
            sx, sy = sx + (sy-sx)*blend, sy + (sx-sy)*blend
        elseif axis_m == 3 then sy = sx end
        local sl = (1.0 - s_main) * (math_min(w, h) * 0.35 * amp)
        local ox, oy = math_cos(ang_rad) * sl, math_sin(ang_rad) * sl
        obj.drawpoly({ { ox - hw * sx, oy - hh * sy, 0, 0, 0 }, { ox + hw * sx, oy - hh * sy, 0, 1, 0 }, { ox + hw * sx, oy + hh * sy, 0, 1, 1 }, { ox - hw * sx, oy + hh * sy, 0, 0, 1 } }, 4, sat01(prog * 4.0))
    elseif pr == 2 then
        local e = cfg.ease and prog or smoothstep01(prog)
        local env = math_sin(e * math_pi)
        local st, cp = 1.0 + env * 1.45 * amp, 1.0 / math_max(1.0 + env * 0.45 * amp, 0.2)
        local sx, sy = e * st, e * cp
        if axis_m == 1 then sx, sy = e * cp, e * st
        elseif axis_m == 2 then
            sx, sy = sx + (sy-sx)*e, sy + (sx-sy)*e
        elseif axis_m == 3 then sy = sx end
        local sh = (1.0 - e) * (w * 0.65 * amp)
        local ox, oy = -math_cos(ang_rad) * sh, -math_sin(ang_rad) * sh
        obj.drawpoly({ { ox - hw * sx, oy - hh * sy, 0, 0, 0 }, { ox + hw * sx, oy - hh * sy, 0, 1, 0 }, { ox + hw * sx, oy + hh * sy, 0, 1, 1 }, { ox - hw * sx, oy + hh * sy, 0, 0, 1 } }, 4, sat01(prog * 3.0))
    elseif pr == 3 then
        local n = math_max(2, math_min(64, math_floor(freq + 0.5)))
        local horiz = (axis_m == 0 or axis_m == 2)
        local verts, vn = {}, 0
        local slide_dist = (horiz and w or h) * 0.85 * amp
        if cfg.km_cut == 1 or cfg.km_cut == 2 then
            if prog >= 1.0 then return end
            local rows
            if cfg.km_cut == 2 then
                n = math_floor(freq + 0.5)
                rows = math_floor(safe_clamp(cfg.km_rows, 1, 64, 5) + 0.5)
            end
            local dx = safe_clamp(cfg.km_tile_x, -4000, 4000, 0)
            local dy = safe_clamp(cfg.km_tile_y, -4000, 4000, 0)
            local dz = safe_clamp(cfg.km_tile_z, -4000, 4000, 0)
            local zoom = safe_clamp(cfg.km_tile_zoom, 0, 400, 100) * 0.01
            local aspect = safe_clamp(cfg.km_tile_asp, -100, 100, 0) * 0.01
            local rx = safe_clamp(cfg.km_tile_rx, -720, 720, 0)
            local ry = safe_clamp(cfg.km_tile_ry, -720, 720, 0)
            local rot = safe_clamp(cfg.km_tile_rot, -720, 720, 0)
            B.draw_split_tiles(obj, w, h, n, function(i, j, nx, ny)
                local delay = hash01(j * nx + i, 81, seed_v) * 0.45
                if axis_m == 3 then
                    local x, y = (i + 0.5) / nx - 0.5, (j + 0.5) / ny - 0.5
                    delay = math_sqrt(x*x + y*y) * 0.64
                end
                local p = sat01((prog - delay) / (1.0 - delay))
                local r = cfg.ease and (1.0 - cfg.ease(p)) or (1.0 - p) ^ 3
                local sign = (axis_m == 2 and (i+j) % 2 == 1) and -1.0 or 1.0
                local d = slide_dist * r * sign
                return (horiz and d or 0) + dx*r, (horiz and 0 or d) + dy*r, dz*r,
                    1 + (zoom-1)*r, rx*r, ry*r, rot*r, 1-r, aspect*r
            end, rows)
            return
        end
        for i = 0, n - 1 do
            local u_idx = (n > 1) and (i / (n - 1)) or 0.0
            local delay = (axis_m == 3) and (math_abs(u_idx - 0.5) * 0.9) or (u_idx * 0.45)
            local lp = sat01((prog - delay) / math_max(1.0 - delay, 0.15))
            local e = cfg.ease and cfg.ease(lp) or 1.0 - (1.0 - lp) * (1.0 - lp) * (1.0 - lp)
            local off = (1.0 - e) * slide_dist * ((axis_m == 2 and (i % 2 == 1)) and -1.0 or 1.0)
            if lp > 1e-4 then
                if horiz then
                    local v0, v1 = i / n, (i + 1) / n
                    local y0, y1 = -hh + v0 * h, -hh + v1 * h
                    verts[vn + 1] = { -hw + off, y0, 0, 0, v0 }; verts[vn + 2] = { hw + off, y0, 0, 1, v0 }
                    verts[vn + 3] = { hw + off, y1, 0, 1, v1 }; verts[vn + 4] = { -hw + off, y1, 0, 0, v1 }
                else
                    local u0, u1 = i / n, (i + 1) / n
                    local x0, x1 = -hw + u0 * w, -hw + u1 * w
                    verts[vn + 1] = { x0, -hh + off, 0, u0, 0 }; verts[vn + 2] = { x1, -hh + off, 0, u1, 0 }
                    verts[vn + 3] = { x1, hh + off, 0, u1, 1 }; verts[vn + 4] = { x0, hh + off, 0, u0, 1 }
                end
                vn = vn + 4
            end
        end
        if vn >= 4 then B.render.drawpoly(obj,verts, 4, 1.0) else obj.alpha = 0.0; return end
    else
        local step_fps = math_max(1.0, math_min(60.0, freq))
        local step_idx = math_floor(cur_t * step_fps + 0.0001) + math_floor(safe_clamp(obj.index, 0, 10000, 0)) * 31
        obj.ox = safe_clamp(obj.ox, -1e5, 1e5, 0.0) + (hash01(step_idx, 1, seed_v) * 2.0 - 1.0) * 26.0 * amp * prog
        obj.oy = safe_clamp(obj.oy, -1e5, 1e5, 0.0) + (hash01(step_idx, 2, seed_v) * 2.0 - 1.0) * 26.0 * amp * prog
        obj.rz = safe_clamp(obj.rz, -1e5, 1e5, 0.0) + (hash01(step_idx, 3, seed_v) * 2.0 - 1.0) * 14.0 * amp * prog + ang_deg * (1.0 - prog)
        obj.zoom = safe_clamp(obj.zoom, 0.01, 100.0, 1.0) * math_max(0.05, 1.0 + (hash01(step_idx, 4, seed_v) * 2.0 - 1.0) * 0.14 * amp * prog)
    end
end

-- Source-space pieces are cached independently of the timeline. Opposite
-- sides of a jigsaw boundary share the same samples in reverse order.
do
    local tabs = {
        {.39,0},{.425,.03},{.40,.09},{.405,.14},{.44,.18},{.5,.195},
        {.56,.18},{.595,.14},{.60,.09},{.575,.03},{.61,0}
    }
    local last_key, last_pieces
    -- Tile in lattice space. Inset before clipping so the canvas edge remains flush.
    local function tessellate(w,h,nx,ny,pattern,tilt,gap,brick,piece)
        local cs,sn = math.cos(tilt),math.sin(tilt)
        local hw,hh = w*.5,h*.5
        local rw,rh = math.abs(hw*cs)+math.abs(hh*sn), math.abs(hw*sn)+math.abs(hh*cs)
        local dx,dy = 2*rw/nx,2*rh/ny
        local function tile(x,y,outline,inradius)
            local k=1-gap/(2*inradius)
            if k<=0 then return end
            local cell={}
            for i,p in ipairs(outline) do
                local u,v=x+p[1]*k,y+p[2]*k
                cell[i]={hw+cs*u-sn*v,hh+sn*u+cs*v}
            end
            cell=B.clip_polygon_halfplane(cell,0,0,w,0)
            cell=B.clip_polygon_halfplane(cell,w,0,w,h)
            cell=B.clip_polygon_halfplane(cell,w,h,0,h)
            cell=B.clip_polygon_halfplane(cell,0,h,0,0)
            local clean={}
            for i,p in ipairs(cell) do
                local q=cell[i%#cell+1]
                if (p[1]-q[1])^2+(p[2]-q[2])^2>1e-12 then
                    clean[#clean+1]={clamp(p[1],0,w),clamp(p[2],0,h)}
                end
            end
            if #clean>=3 then piece(clean) end
        end
        local a,b=dx*.5,dy*.5
        if pattern==0 then
            local r=dx*dy/(dx+2*math.sqrt(a*a+dy*dy))
            local down={{-a,-r},{a,-r},{0,dy-r}}
            local up={{0,r-dy},{a,r},{-a,r}}
            for j=0,ny-1 do
                local y=j*dy-rh
                for i=-1,nx do
                    local x=(i+(j%2)*.5)*dx-rw
                    tile(x+a,y+r,down,r)
                    tile(x,y+dy-r,up,r)
                end
            end
        elseif pattern==1 then
            local t=dy/3
            local hex={{0,-2*t},{a,-t},{a,t},{0,2*t},{-a,t},{-a,-t}}
            local r=2*t*a/math.sqrt(a*a+t*t)
            for j=-1,ny do
                for i=-1,nx do tile((i+.5+(j%2)*.5)*dx-rw,(j+.5)*dy-rh,hex,r) end
            end
        elseif pattern==2 then
            local diamond={{0,-b},{a,0},{0,b},{-a,0}}
            local r=a*b/math.sqrt(a*a+b*b)
            for j=0,2*ny do
                for i=0,nx do tile((i+(j%2)*.5)*dx-rw,j*b-rh,diamond,r) end
            end
        else
            local x,y=a-gap*.5,b-gap*.5
            if x<=0 or y<=0 then return end
            local rect={{-x,-y},{x,-y},{x,y},{-x,y}}
            for j=0,ny-1 do
                for i=-1,nx do tile((i+.5+(j%2)*brick)*dx-rw,(j+.5)*dy-rh,rect,math.huge) end
            end
        end
    end

    function B.split_geometry(w,h,kind,nx,ny,seed,options)
        local opt = options or {}
        local diagonal = kind==3 and opt.diagonal or 0
        local pack = (kind==3 or (kind>=7 and kind<=12)) and (opt.pack or 0) or 0
        local scale = kind>=7 and (opt.size or 100)*.01 or 1
        local radial = kind==10 or kind==11
        local sides = radial and math.floor((opt.sides or 5)+.5) or 5
        local angle = radial and math.rad(opt.angle or 0) or 0
        local inner = kind==10 and (opt.inner or 45)*.01 or .45
        local corner = kind==12 and (opt.corner or 28)*.01 or .28
        nx,ny = math.min(nx,w),math.min(ny,h)
        if kind == 1 then ny = 1 elseif kind == 2 then nx = 1 end
        local pattern,tilt,gap,brick=opt.pattern or 0, math.rad(opt.tilt or 0),opt.gap or 0,(opt.brick or 50)*.01
        local key = table.concat({w,h,kind,nx,ny,seed,diagonal,pack,scale,sides,angle,inner,corner,pattern,tilt,gap,brick},":")
        if key == last_key then return last_pieces end
        local pieces = {}
        local function clip_to_canvas(poly)
            local cell = B.clip_polygon_halfplane(poly,0,0,w,0)
            cell = B.clip_polygon_halfplane(cell,w,0,w,h)
            cell = B.clip_polygon_halfplane(cell,w,h,0,h)
            cell = B.clip_polygon_halfplane(cell,0,h,0,0)
            local clean = {}
            for i,p in ipairs(cell) do
                local q = cell[i%#cell+1]
                if (p[1]-q[1])^2+(p[2]-q[2])^2>1e-8 then
                    clean[#clean+1] = {clamp(p[1],0,w),clamp(p[2],0,h)}
                end
            end
            return clean
        end
        local function piece(points)
            local x0,y0,x1,y1 = w,h,0,0
            local xy = {}
            for k,p in ipairs(points) do
                x0,y0 = math.min(x0,p[1]),math.min(y0,p[2])
                x1,y1 = math.max(x1,p[1]),math.max(y1,p[2])
                xy[2*k-1],xy[2*k] = p[1],p[2]
            end
            x0,y0 = math.floor(x0),math.floor(y0)
            x1,y1 = math.ceil(x1),math.ceil(y1)
            if x0>=x1 or y0>=y1 then return end
            local cx,cy = (x0+x1)*.5,(y0+y1)*.5
            local verts = {}
            for i,k in ipairs(B.earcut(xy)) do
                local x,y = points[k][1],points[k][2]
                verts[i] = {x-cx,y-cy,0,x/w,y/h}
            end
            if #verts>0 then
                local dx,dy = 0,0
                if kind==3 then
                    -- Triangles share crops or get clipped at canvas edges; compute exact area-weighted centroid.
                    local area2, sx, sy = 0, 0, 0
                    for i=1,#verts,3 do
                        local a,b,c = verts[i],verts[i+1],verts[i+2]
                        local ta = math.abs((b[1]-a[1])*(c[2]-a[2])-(c[1]-a[1])*(b[2]-a[2]))
                        area2 = area2 + ta
                        sx = sx + ta*(a[1]+b[1]+c[1])/3
                        sy = sy + ta*(a[2]+b[2]+c[2])/3
                    end
                    if area2 > 1e-8 then
                        dx, dy = sx/area2, sy/area2
                    else
                        dx = (verts[1][1]+verts[2][1]+verts[3][1])/3
                        dy = (verts[1][2]+verts[2][2]+verts[3][2])/3
                    end
                end
                pieces[#pieces+1] = {x=cx-w*.5,y=cy-h*.5,dx=dx,dy=dy,w=x1-x0,h=y1-y0,verts=verts}
            end
        end
        local function outline_points(cx,cy,rx,ry)
            local r = math.min(rx,ry)
            local pts = {}
            if kind==12 then
                local cr = r*corner
                local steps = math.max(2,math.min(64,math.ceil(math.pi*.25*math.sqrt(2*cr))))
                for k=0,3 do
                    local x = (k==0 or k==3) and rx-cr or cr-rx
                    local y = k<2 and ry-cr or cr-ry
                    for j=0,steps do
                        local t = (k+j/steps)*math.pi*.5
                        pts[#pts+1] = {cx+x+cr*math.cos(t),cy+y+cr*math.sin(t)}
                    end
                end
            else
                if kind~=8 and kind~=9 then rx,ry=r,r end
                local n = sides
                if kind==7 or kind==8 then
                    -- Bound the chord error to about a quarter pixel at normal sizes.
                    n = 4*math.max(4,math.min(64,math.ceil(math.pi*.25*math.sqrt(2*math.max(rx,ry)))))
                elseif kind==9 then n=4
                elseif kind==10 then n=2*sides end
                for j=0,n-1 do
                    local t = j*2*math.pi/n+angle
                    local q = kind==10 and j%2==1 and inner or 1
                    pts[#pts+1] = {cx+rx*q*math.sin(t),cy-ry*q*math.cos(t)}
                end
            end
            return pts
        end
        -- Radial outlines are star-shaped, so one triangle fan is enough when unclipped.
        local function cutout_center(cx,cy,cell_w,cell_h,clip_edges)
            local rx,ry = cell_w*.5*scale,cell_h*.5*scale
            local r = math.min(rx,ry)
            local ex,ey = (kind==8 or kind==9 or kind==12) and rx or r, (kind==8 or kind==9 or kind==12) and ry or r
            if clip_edges and (cx-ex<0 or cx+ex>w or cy-ey<0 or cy+ey>h) then
                local clean = clip_to_canvas(outline_points(cx,cy,rx,ry))
                if #clean>=3 then piece(clean) end
                return
            end
            local bx0,by0 = math.floor(cx-cell_w*.5),math.floor(cy-cell_h*.5)
            local bx1,by1 = math.ceil(cx+cell_w*.5),math.ceil(cy+cell_h*.5)
            if clip_edges then
                bx0,by0 = math.max(0,math.floor(cx-ex)),math.max(0,math.floor(cy-ey))
                bx1,by1 = math.min(w,math.ceil(cx+ex)),math.min(h,math.ceil(cy+ey))
            end
            local pw,ph = math.max(1,bx1-bx0),math.max(1,by1-by0)
            local pcx,pcy = (bx0+bx1)*.5,(by0+by1)*.5
            local verts = {}
            local center = {cx-pcx,cy-pcy,0,cx/w,cy/h}
            local first,last
            local function point(x,y)
                local v = {cx+x-pcx,cy+y-pcy,0,(cx+x)/w,(cy+y)/h}
                if last then
                    local n = #verts
                    verts[n+1],verts[n+2],verts[n+3] = center,last,v
                else
                    first = v
                end
                last = v
            end
            if kind==12 then
                local cr = r*corner
                local steps = math.max(2,math.min(64,math.ceil(math.pi*.25*math.sqrt(2*cr))))
                for k=0,3 do
                    local x = (k==0 or k==3) and rx-cr or cr-rx
                    local y = k<2 and ry-cr or cr-ry
                    for j=0,steps do
                        local t = (k+j/steps)*math.pi*.5
                        point(x+cr*math.cos(t),y+cr*math.sin(t))
                    end
                end
            else
                if kind~=8 and kind~=9 then rx,ry=r,r end
                local n = sides
                if kind==7 or kind==8 then
                    -- Bound the chord error to about a quarter pixel at normal sizes.
                    n = 4*math.max(4,math.min(64,math.ceil(math.pi*.25*math.sqrt(2*math.max(rx,ry)))))
                elseif kind==9 then n=4
                elseif kind==10 then n=2*sides end
                for j=0,n-1 do
                    local t = j*2*math.pi/n+angle
                    local q = kind==10 and j%2==1 and inner or 1
                    point(rx*q*math.sin(t),-ry*q*math.cos(t))
                end
            end
            local n = #verts
            verts[n+1],verts[n+2],verts[n+3] = center,last,first
            pieces[#pieces+1] = {x=pcx-w*.5,y=pcy-h*.5,dx=cx-pcx,dy=cy-pcy,w=pw,h=ph,verts=verts}
        end
        local function cutout(x0,y0,x1,y1)
            cutout_center((x0+x1)*.5,(y0+y1)*.5,x1-x0,y1-y0,scale>1.0)
        end
        local function rand(i,j)
            local v = math.sin(i*127.1+j*311.7+seed*74.7)*43758.5453123
            return v-math.floor(v)
        end
        if kind==13 then
            tessellate(w,h,nx,ny,pattern,tilt,gap,brick,piece)
        elseif kind==3 and pack==1 then
            -- Halftone-style equilateral interlocking triangular tessellation (true 60-degree pitch, zero gaps).
            local side = w / nx
            local row_h = side * 0.8660254037844386
            local rows = math.max(1, math.ceil(h / row_h))
            local y_off = (h - rows * row_h) * 0.5
            for j = 0, rows - 1 do
                local y0 = y_off + j * row_h
                local y1 = y0 + row_h
                local shift = (j % 2 == 1) and (-0.5 * side) or 0.0
                for i = -1, nx do
                    local x = i * side + shift
                    local up = clip_to_canvas({{x + 0.5 * side, y0}, {x + side, y1}, {x, y1}})
                    if #up >= 3 then piece(up) end
                    local dn = clip_to_canvas({{x + 0.5 * side, y0}, {x + 1.5 * side, y0}, {x + side, y1}})
                    if #dn >= 3 then piece(dn) end
                end
            end
        elseif kind>=7 and kind<=12 and pack==1 then
            -- Halftone-style hexagonal close-packing (staggered 60-degree lattice, uniform tangent spacing).
            local cell_w = w / nx
            local cell_h = (kind == 8) and (h / ny) or cell_w
            local row_step = cell_h * 0.8660254037844386
            local ex = cell_w * 0.5 * scale
            local ey = cell_h * 0.5 * scale
            local half_rows = math.ceil((h * 0.5 + ey) / row_step)
            local x_origin = (nx % 2 == 0) and 0.5 or 0.0
            for j = -half_rows, half_rows do
                local cy = h * 0.5 + j * row_step
                if cy + ey > 0.5 and cy - ey < h - 0.5 then
                    local row_shift = (j % 2 ~= 0) and 0.5 or 0.0
                    local i_min = math.floor((-w * 0.5 - ex) / cell_w - x_origin - row_shift)
                    local i_max = math.ceil((w * 0.5 + ex) / cell_w - x_origin - row_shift)
                    for i = i_min, i_max do
                        local cx = w * 0.5 + (i + x_origin + row_shift) * cell_w
                        if cx + ex > 0.5 and cx - ex < w - 0.5 then
                            cutout_center(cx, cy, cell_w, cell_h, true)
                        end
                    end
                end
            end
        elseif kind==5 or kind==6 then
            local sites = {}
            for j=0,ny-1 do
                for i=0,nx-1 do
                    local x,y = i+.5,j+.5
                    if kind==5 then
                        x,y = i+.1+.8*rand(i,j),j+.1+.8*rand(i+999,j)
                    else
                        x = x + ((j%2)-.5)*.5
                    end
                    sites[#sites+1] = {x*w/nx,y*h/ny}
                end
            end
            for i,a in ipairs(sites) do
                local cell = {{0,0},{w,0},{w,h},{0,h}}
                for j,b in ipairs(sites) do
                    if i~=j then
                        local mx,my = (a[1]+b[1])*.5,(a[2]+b[2])*.5
                        cell = B.clip_polygon_halfplane(cell,mx,my,mx+a[2]-b[2],my+b[1]-a[1])
                    end
                end
                piece(cell)
            end
        else
            local span = math.min(math.floor(w/nx),math.floor(h/ny))
            for j=0,ny-1 do
                for i=0,nx-1 do
                    local x0,x1 = math.floor(i*w/nx),math.floor((i+1)*w/nx)
                    local y0,y1 = math.floor(j*h/ny),math.floor((j+1)*h/ny)
                    local a,b,c,d = {x0,y0},{x1,y0},{x1,y1},{x0,y1}
                    if kind>=7 then
                        cutout(x0,y0,x1,y1)
                    elseif kind==3 then
                        if diagonal==1 or (diagonal==0 and (i+j)%2==0) then piece({a,b,c}); piece({a,c,d})
                        else piece({a,b,d}); piece({b,c,d}) end
                    elseif kind==4 then
                        local pts = {}
                        local function edge(p,q,reverse,inner,sign)
                            pts[#pts+1] = reverse and q or p
                            if not inner then return end
                            for k=1,#tabs do
                                local tab = tabs[reverse and (#tabs+1-k) or k]
                                local delta = span*tab[2]*(sign<.5 and -1 or 1)
                                pts[#pts+1] = {
                                    p[1]+(q[1]-p[1])*tab[1]+(p[1]==q[1] and delta or 0),
                                    p[2]+(q[2]-p[2])*tab[1]+(p[2]==q[2] and delta or 0)
                                }
                            end
                        end
                        edge(a,b,false,j>0,rand(i,j))
                        edge(b,c,false,i+1<nx,rand(i+1000,j))
                        edge(d,c,true,j+1<ny,rand(i,j+1))
                        edge(a,d,true,i>0,rand(i+999,j))
                        piece(pts)
                    else
                        piece({a,b,c,d})
                    end
                end
            end
        end
        last_key,last_pieces = key,pieces
        return pieces
    end

    -- Sample once before multiobject changes the source. Geometry is cached
    -- independently of time and must not acquire per-frame transforms.
    local function card_dance(o,pieces,w,h,d)
        if not d or not d.mode or d.mode==0 or d.amount==0 then return end
        local mode,source=d.mode,d.mode==3 and d.layer or d.file
        local mapped=mode==3 or mode==4
        local save="cache:aul2_card_"..tostring(o.effect_id or 0)
        if mapped then
            if not source or source=="" or (mode==3 and (source==o.layer or source==o.effect_layer)) then return end
            if not o.copybuffer(save,"object") then return end
            if not B.load_material(o,source) then o.copybuffer("object",save) return end
        end
        local time=tonumber(o.time) or 0
        local band={}
        if mode==6 then
            for i=1,3 do band[i]=B.frame_audio_level(o,i+1,0) end
        elseif mode==7 then
            band[1]=B.frame_audio_level(o,5,0)
            if band[1]==0 and not B.media_tempo(o,0) then band[1]=B.frame_audio_level(o,5,1) end
        end
        local function transforms()
            local out={}
            local mw,mh=o.w,o.h
            if (mapped or mode==2) and o.pixeloption then o.pixeloption("get","object") end
            for i,p in ipairs(pieces) do
                local u=clamp(.5+(p.x+p.dx)/w,0,1)
                local v=clamp(.5+(p.y+p.dy)/h,0,1)
                local rank=(i-1)/math.max(1,#pieces-1)
                if d.delay<0 then rank=1-rank end
                local t=time-rank*math.abs(d.delay)
                local amount=d.amount*.01
                if t<0 then amount=0
                elseif d.ramp>0 then
                    local r=math.min(1,t/d.ramp)
                    amount=amount*(d.ease==0 and r or B.motion_ease(o,r,1,d.ease))
                end
                local x,y,z,m
                if mode==1 then
                    m=math.sin(2*math.pi*(d.speed*t-d.freq*(u+.5*v))+math.rad(d.phase))
                elseif mode==5 then
                    m=clamp(2*B.fbm3(d.freq*u,d.freq*v,d.speed*t,4),-1,1)
                elseif mode==6 then
                    local k=math.min(2,math.floor(3*u))
                    m=band[k+1]
                elseif mode==7 then m=band[1]
                else
                    local c,a=o.getpixel(math.min(mw-1,math.floor(u*mw)),math.min(mh-1,math.floor(v*mh)),"col")
                    if type(c)~="number" then return end
                    local s=(a or 1)/255
                    local r,g,b=math.floor(c/65536)%256*s,math.floor(c/256)%256*s,c%256*s
                    m=.2126*r+.7152*g+.0722*b
                    if d.rgb==1 or d.rgb==true then x,y,z=r,g,b end
                end
                x,y,z=(x or m)*amount,(y or m)*amount,(z or m)*amount
                local mag=math.abs(m*amount)*.01
                out[i]={x=x*d.x,y=y*d.y,z=z*d.z,rx=x*d.rx,ry=y*d.ry,rz=z*d.rz,
                        scale=math.max(0,1+d.zoom*mag),alpha=clamp(1-d.fade*mag,0,1)}
            end
            return out
        end
        local ok,rows=pcall(transforms)
        if mapped then assert(o.copybuffer("object",save),"Cannot restore card source") end
        if ok then return rows end
    end

    local function card_vertices(p,r,spacing)
        local sx,cx=math.sin(math.rad(r.rx)),math.cos(math.rad(r.rx))
        local sy,cy=math.sin(math.rad(r.ry)),math.cos(math.rad(r.ry))
        local sz,cz=math.sin(math.rad(r.rz)),math.cos(math.rad(r.rz))
        local ox,oy=(p.x+p.dx)*spacing+r.x,(p.y+p.dy)*spacing+r.y
        local verts={}
        for i,v in ipairs(p.verts) do
            local x,y=(v[1]-p.dx)*r.scale,(v[2]-p.dy)*r.scale
            local z=y*sx
            y=y*cx
            x,z=x*cy+z*sy,z*cy-x*sy
            verts[i]={ox+x*cz-y*sz,oy+x*sz+y*cz,r.z+z,v[4],v[5]}
        end
        return verts
    end

    function B.split_objects(o,kind,nx,ny,seed,spacing,options)
        o = B.bind(o)
        if o.w<1 or o.h<1 then return end
        local w,h = o.w,o.h
        local filter = o.getinfo("filter")
        local tw,th = w,h
        if not filter then
            -- Align the source pixel centers before cutting independent objects.
            local max_w,max_h = o.getinfo("image_max")
            if w<max_w then tw=w+(w-o.screen_w)%2 end
            if h<max_h then th=h+(h-o.screen_h)%2 end
        end
        local pieces = B.split_geometry(tw,th,kind,math.min(w,nx),math.min(h,ny),seed,options)
        if #pieces==0 then
            if kind==13 then o.alpha=0 end
            return
        end
        local dance=card_dance(o,pieces,tw,th,options and options.dance)
        if not dance and #pieces==1 and kind<7 then return end
        local quality=options and options.aa or 0
        local factor=kind>=3 and (quality==2 and 4 or quality==1 and 2 or 1) or 1
        local solid=(kind<7 and spacing==1) or (kind==13 and (options.gap or 0)==0)
        if solid and not dance then factor=1 end
        local maxw,maxh=o.getinfo("image_max")
        local function render(verts,width,height)
            local n=factor
            while n>1 and (width*n>(maxw or 8192) or height*n>(maxh or 8192)) do n=n*.5 end
            if n>1 then
                local scaled={}
                for i,v in ipairs(verts) do scaled[i]={v[1]*n,v[2]*n,0,v[4],v[5]} end
                verts=scaled
            end
            o.setoption("drawtarget","tempbuffer",width*n,height*n)
            o.drawpoly(verts,3,1)
            o.copybuffer("object","tempbuffer")
            while n>1 do
                n=n*.5
                local a,b=width*n*.5,height*n*.5
                o.setoption("drawtarget","tempbuffer",width*n,height*n)
                o.drawpoly({{-a,-b,0,0,0},{a,-b,0,1,0},{a,b,0,1,1},{-a,b,0,0,1}},4,1)
                o.copybuffer("object","tempbuffer")
            end
            o.setoption("drawtarget","framebuffer")
        end
        if filter then
            -- Filter objects must keep their input dimensions and have no child objects.
            if dance then
                local order={}
                for i=1,#pieces do order[i]=i end
                table.sort(order,function(i,j)
                    if dance[i].z==dance[j].z then return i<j end
                    return dance[i].z>dance[j].z
                end)
                o.setoption("drawtarget","tempbuffer",w,h)
                o.clearbuffer("tempbuffer",w,h)
                for _,i in ipairs(order) do
                    local r=dance[i]
                    if r.alpha>0 and r.scale>0 then o.drawpoly(card_vertices(pieces[i],r,spacing),3,r.alpha) end
                end
                o.copybuffer("object","tempbuffer")
                o.setoption("drawtarget","framebuffer")
                return
            end
            if solid then return end
            local batch = {}
            for _,p in ipairs(pieces) do
                local x = p.x*spacing+p.dx*(spacing-1)
                local y = p.y*spacing+p.dy*(spacing-1)
                for _,v in ipairs(p.verts) do
                    batch[#batch+1] = {v[1]+x,v[2]+y,0,v[4],v[5]}
                end
            end
            render(batch,w,h)
            return
        end
        local ox,oy,cx,cy = o.ox,o.oy,o.cx or 0,o.cy or 0
        local src = "cache:aul2_pieces_"..tostring(o.effect_id or 0)
        if w~=tw or h~=th then
            o.setoption("drawtarget","tempbuffer",tw,th)
            o.draw()
            o.copybuffer(src,"tempbuffer")
            o.setoption("drawtarget","framebuffer")
        else
            o.copybuffer(src,"object")
        end
        local oz,rx,ry,rz,zoom,alpha
        if dance then oz,rx,ry,rz,zoom,alpha=o.oz or 0,o.rx or 0,o.ry or 0,o.rz or 0,o.zoom or 1,o.alpha or 1 end
        local function render_piece(p)
            o.copybuffer("object",src)
            render(p.verts,p.w,p.h)
            o.ox,o.oy = ox+(p.x+p.dx)*spacing,oy+(p.y+p.dy)*spacing
            o.cx,o.cy = cx+p.dx,cy+p.dy
            if dance then
                local r=dance[#pieces==1 and 1 or o.index+1]
                o.ox,o.oy,o.oz=o.ox+r.x,o.oy+r.y,oz+r.z
                o.rx,o.ry,o.rz=rx+r.rx,ry+r.ry,rz+r.rz
                o.zoom,o.alpha=zoom*r.scale,alpha*r.alpha
            end
        end
        if #pieces==1 then
            render_piece(pieces[1])
            if dance then return end
        else
            -- The next effect runs once per child. Preserve centroids, never image buffers.
            local points={}
            for i,p in ipairs(pieces) do points[i]={p.x,p.y,p.w,p.h,p.dx,p.dy} end
            B.bus.raw().split_pieces = B.bus.stamp_render({
                id=o.id, layer=o.layer, num=#pieces, points=points,
                kind=kind, spacing=spacing, ox=ox, oy=oy,
                isolate=options and options.isolate==1,
            },o)
            o.multiobject(#pieces,function() render_piece(pieces[o.index+1]) end)
        end
        o.ox,o.oy,o.cx,o.cy = ox,oy,cx,cy
        if dance then o.oz,o.rx,o.ry,o.rz,o.zoom,o.alpha=oz,rx,ry,rz,zoom,alpha end
    end
end

-- Graph edges are stored once, from the smaller index to the larger.
-- Emit only closed triangles, never an all-pairs fan across a gap.
function B.plexus_graph(opacity)
    if opacity <= 0 then return nil end
    local adj, nodes = {}, {}
    local graph = {}
    function graph.link(i,j,strength)
        if i==j or strength<=0 then return end
        if i>j then i,j=j,i end
        if not adj[i] then adj[i]={}; nodes[#nodes+1]=i end
        adj[i][j]=strength
    end
    function graph.triangles(emit)
        local count = 0
        for _,i in ipairs(nodes) do
            local row=adj[i]
            for j,ab in pairs(row) do
                if adj[j] then
                    for k,bc in pairs(adj[j]) do
                        local ac=row[k]
                        if ac then
                            count=count+1
                            emit(i,j,k,opacity*math.min(ab,ac,bc))
                            if count>=21844 then return end
                        end
                    end
                end
            end
        end
    end
    function graph.draw(o,point)
        o = B.bind(o)
        local tris, cache = {}, {}
        local function vertex(i)
            if not cache[i] then cache[i]={point(i)} end
            return cache[i]
        end
        local function append(p,al)
            local a=al*(p[7] or 1)
            tris[#tris+1]={p[1],p[2],p[3],p[4]*a,p[5]*a,p[6]*a,a}
        end
        graph.triangles(function(i,j,k,alpha)
            local a,b,c=vertex(i),vertex(j),vertex(k)
            local area=(b[1]-a[1])*(c[2]-a[2])-(c[1]-a[1])*(b[2]-a[2])
            if math.abs(area)>1e-5 then
                append(a,alpha); append(b,alpha); append(c,alpha)
            end
        end)
        if #tris>0 then o.drawpoly(tris,3,1) end
        return #tris/3
    end
    return graph
end

-- Adjacent GetColor passes share one sample grid. Only the final pass draws.
do
    local gc = {}
    B.getcolor = gc
    local function val(v,lo,hi,default)
        if not is_finite(v) then return default end
        return clamp(v,lo,hi)
    end
    local function enabled(v) return v==true or v==1 end
    local function fade(d,start,range)
        if d<=start then return 1 end
        if range<=0 then return 0 end
        return saturate(1-(d-start)/range)
    end
    local function distance(a,b)
        local x,y,z=a.wx-b.wx,a.wy-b.wy,a.wz-b.wz
        return math_sqrt(x*x+y*y+z*z)
    end
    local function vertex(a,k,alpha,r,g,b)
        return {a.x,a.y,a.z,saturate(a.r*k+r)*alpha,saturate(a.g*k+g)*alpha,saturate(a.b*k+b)*alpha,alpha}
    end
    local function batch(o,n)
        o = B.bind(o)
        local v,opacity={},1
        local function flush()
            if #v>0 then o.drawpoly(v,n,opacity); v={} end
        end
        local function push(a,b,c,d,alpha)
            alpha=alpha or 1
            if #v>=12288 or alpha~=opacity then flush() end
            opacity=alpha
            local i=#v
            v[i+1],v[i+2],v[i+3],v[i+4]=a,b,c,d
        end
        return push,flush
    end

    local function unit(x,y,z)
        local d=math_sqrt(x*x+y*y+z*z)
        if d<1e-8 then return 0,0,0 end
        return x/d,y/d,z/d
    end

    local function environment(grid,nx,ny,opt)
        local rough=val(opt.rough,0,100,24)*.01
        local angle=val(opt.angle,-360,360,0)*math_pi/180
        local ca,sa=math_cos(angle),math_sin(angle)
        if opt.source==1 then
            -- Equirectangular lookup in the sampled source. Average a wider cone for rough surfaces.
            local function tap(u,v)
                local i=math_floor((u%1)*(nx-1)+.5)
                local j=math_floor(saturate(v)*(ny-1)+.5)
                local q=grid[1+i+j*nx]
                if not q then return 0,0,0 end
                return q.r*q.a,q.g*q.a,q.b*q.a
            end
            return function(x,y,z)
                local u=.5+angle/(2*math_pi)+math_atan2(x,-z)/(2*math_pi)
                local v=.5+math_asin(clamp(y,-1,1))/math_pi
                local r,g,b=tap(u,v)
                if rough<=0 then return r,g,b end
                local d=rough*.22
                for i=0,7 do
                    local t=i*math_pi*.25
                    local rr,gg,bb=tap(u+d*math_cos(t),v+2*d*math_sin(t))
                    r,g,b=r+rr,g+gg,b+bb
                end
                return r/9,g/9,b/9
            end
        end
        return function(x,y,z)
            x,z=x*ca+z*sa,z*ca-x*sa
            local width=.07+.25*rough
            local strip=math_exp(-((x+.42*y+.17)/width)^2)*math_max(0,-z)
            local rim=math_exp(-((y-.22*x-.14)/width)^2)*math_max(0,-z)
            local sky=.12+.23*(1-y)
            local k=1/(1+2*rough)
            return sky*.46+k*(strip+.46*rim),sky*.73+k*(.88*strip+.6*rim),sky+k*(.7*strip+rim)
        end
    end

    local function surface(a,b,c,opt,env)
        local x,y,z=b.wx-a.wx,b.wy-a.wy,b.wz-a.wz
        local u,v,w=c.wx-a.wx,c.wy-a.wy,c.wz-a.wz
        local X,Y,Z=unit(y*w-z*v,z*u-x*w,x*v-y*u)
        local vx,vy,vz=unit(-(a.wx+b.wx+c.wx),-(a.wy+b.wy+c.wy),-3450-a.wz-b.wz-c.wz)
        local nv=X*vx+Y*vy+Z*vz
        if nv<0 then X,Y,Z,nv=-X,-Y,-Z,-nv end
        local r,g,b=0,0,0
        local diffuse=1
        if enabled(opt.reflect) then
            local amb=val(opt.ambient,0,100,20)*.01
            local diff=val(opt.diffuse,0,200,70)*.01
            local spec=val(opt.specular,0,200,80)*.01
            local shine=val(opt.shine,1,1000,200)*.1
            diffuse=amb
            local function light(lx,ly,lz,cr,cg,cb,gain)
                local ndl=math_max(0,X*lx+Y*ly+Z*lz)
                if ndl<=0 then return end
                local hx,hy,hz=unit(vx+lx,vy+ly,vz+lz)
                local gloss=spec*gain*saturate(X*hx+Y*hy+Z*hz)^shine
                diffuse=diffuse+diff*gain*ndl
                r,g,b=r+cr*gloss,g+cg*gloss,b+cb*gloss
            end
            if opt.lights and #opt.lights>0 then
                for _,l in ipairs(opt.lights) do light(l.lx,l.ly,l.lz,l.r,l.g,l.b,l.inten) end
            else
                light(-.36,-.48,-.8,1,1,1,1)
            end
        end
        if env then
            local er,eg,eb=env(2*nv*X-vx,2*nv*Y-vy,2*nv*Z-vz)
            local f=val(opt.amount,0,100,45)*.01*(.72+.28*(1-saturate(nv))^5)
            diffuse=diffuse*(1-f)
            r,g,b=r+er*f,g+eg*f,b+eb*f
        end
        return diffuse,r,g,b
    end

    local function polygons(o,grid,nx,ny,opt,scale,shared)
        scale=enabled(opt.fit) and scale or 1
        local strength=val(opt.opacity,0,100,100)*.01
        if strength==0 then return end
        local start=val(opt.dist,0,7200,200)*scale
        local range=val(opt.fade,0,3600,100)*scale
        local random=val(opt.random,0,100,0)*.01
        local seed=math_floor(val(opt.seed,0,99999,1))
        local texture=enabled(opt.texture)
        local reflect=enabled(opt.reflect)
        local env=enabled(opt.env) and environment(grid,nx,ny,opt) or nil
        local network=opt.topology==1
        local tri=network or enabled(opt.tri)
        local push,flush=batch(o,tri and 3 or 4)
        local highlights,gloss,finish
        if texture and (reflect or env) then
            highlights={}
            gloss,finish=batch(o,tri and 3 or 4)
        end
        local function uv(a) return {a.x,a.y,a.z,a.u,a.v} end
        local function face(a,b,c,d,f,id)
            local alpha=f*strength
            if random>0 then alpha=alpha*(1-random*B.rand01(seed,id,0)) end
            if alpha<=0 then return end
            local k,r,g,blue=1,0,0,0
            if reflect or env then k,r,g,blue=surface(a,b,c,opt,env) end
            if texture then
                push(uv(a),uv(b),uv(c),d and uv(d),saturate(alpha*k))
                if highlights and r+g+blue>0 then
                    highlights[#highlights+1]={a,b,c,d,alpha,r,g,blue}
                end
            else
                alpha=alpha*a.a*b.a*c.a*(d and d.a or 1)
                if alpha>0 then
                    push(vertex(a,k,alpha,r,g,blue),vertex(b,k,alpha,r,g,blue),
                         vertex(c,k,alpha,r,g,blue),d and vertex(d,k,alpha,r,g,blue))
                end
            end
        end
        if network then
            local graph=B.plexus_graph(1)
            local radius=val(opt.radius,1,3600,220)*scale
            local limit=math_floor(val(opt.limit,2,16,6))
            gc.nearby(grid,nx*ny,radius,limit,nil,function(_,_,weight,i,j)
                graph.link(i,j,weight)
                if shared then
                    local n=#shared
                    shared[n+1],shared[n+2],shared[n+3]=i,j,weight
                end
            end)
            graph.triangles(function(i,j,k,weight)
                local a,b,c=grid[i],grid[j],grid[k]
                local area=(b.x-a.x)*(c.y-a.y)-(b.y-a.y)*(c.x-a.x)
                if math_abs(area)>1e-5 then
                    if area<0 then b,c=c,b end
                    face(a,b,c,nil,weight,((i*4226+j)*4226+k)%2147483647)
                end
            end)
        else
            for y=0,ny-2 do
                for x=1,nx-1 do
                    local i=y*nx+x
                    local a,b,c,d=grid[i],grid[i+1],grid[i+nx+1],grid[i+nx]
                    if a and b and c and d then
                        local longest=math_max(distance(a,b),distance(b,c),distance(c,d),distance(d,a))
                        local f=fade(longest,start,range)
                        if not tri then
                            face(a,b,c,d,f,2*i)
                        elseif y%2==0 then
                            face(a,b,d,nil,f,2*i)
                            face(b,c,d,nil,f,2*i+1)
                        else
                            face(a,b,c,nil,f,2*i)
                            face(a,c,d,nil,f,2*i+1)
                        end
                    end
                end
            end
        end
        flush()
        if highlights and #highlights>0 then
            local previous=o.getoption("blend")
            o.setoption("blend","add")
            for _,h in ipairs(highlights) do
                local function lit(v)
                    if v then return vertex(v,0,h[5]*v.a,h[6],h[7],h[8]) end
                end
                gloss(lit(h[1]),lit(h[2]),lit(h[3]),lit(h[4]))
            end
            finish()
            o.setoption("blend",previous or "none")
        end
    end

    -- Pack visible points once. Graph callbacks keep the original sparse
    -- indices and receive links in the same order as the Lua search below.
    local function nearby_batch(grid,count,radius,limit,draw)
        if count < 32 or count > 16384 or count*limit > 262144 then return false end
        local core = B.core()
        local links = core and core.proximity_links
        if raw_type(links) ~= "function" then return false end
        local xyz,ids,n = {},{},0
        for i=1,count do
            local a=grid[i]
            if a and a.a>0 then
                local k=n*3
                xyz[k+1],xyz[k+2],xyz[k+3]=a.wx,a.wy,a.wz
                n=n+1
                ids[n]=i
            end
        end
        if n<2 then return true end
        local ok,edges=pcall(links,xyz,radius,limit)
        if not ok or raw_type(edges)~="table" or #edges%3~=0 or #edges>3*n*limit then return false end
        -- Check before submitting anything so a rejected batch cannot draw twice.
        for k=1,#edges,3 do
            if not ids[edges[k]] or not ids[edges[k+1]] or not is_finite(edges[k+2]) then return false end
        end
        for k=1,#edges,3 do
            local i,j=ids[edges[k]],ids[edges[k+1]]
            draw(grid[i],grid[j],edges[k+2],i,j)
        end
        return true
    end

    -- A cell is one search radius wide, so only 27 cells can contain neighbors.
    local function nearby(grid,count,radius,limit,skip,draw)
        if not skip and nearby_batch(grid,count,radius,limit,draw) then return end
        local cells,ids,distances={},{},{}
        local function key(x,y,z) return x..":"..y..":"..z end
        local function cell(p)
            return math_floor(p.wx/radius),math_floor(p.wy/radius),math_floor(p.wz/radius)
        end
        for i=1,count do
            local a=grid[i]
            if a and a.a>0 then
                local k=key(cell(a))
                local bucket=cells[k] or {}
                bucket[#bucket+1]=i
                cells[k]=bucket
            end
        end
        local radius2=radius*radius
        local seen={}
        for i=1,count do
            local a=grid[i]
            if a and a.a>0 then
                local x,y,z=cell(a)
                local n=0
                for dz=-1,1 do
                    for dy=-1,1 do
                        for dx=-1,1 do
                            local bucket=cells[key(x+dx,y+dy,z+dz)]
                            if bucket then
                                for t=1,#bucket do
                                    local j=bucket[t]
                                    if j~=i and not (skip and skip[a] and skip[a][grid[j]]) then
                                        local b=grid[j]
                                        local d=(a.wx-b.wx)^2+(a.wy-b.wy)^2+(a.wz-b.wz)^2
                                        if d>1e-8 and d<radius2 then
                                            local p=n+1
                                            while p>1 and (d<distances[p-1] or (d==distances[p-1] and j<ids[p-1])) do
                                                if p<=limit then ids[p],distances[p]=ids[p-1],distances[p-1] end
                                                p=p-1
                                            end
                                            if p<=limit then
                                                n=math_min(limit,n+1)
                                                ids[p],distances[p]=j,d
                                            end
                                        end
                                    end
                                end
                            end
                        end
                    end
                end
                for j=1,n do
                    local b=ids[j]
                    local pair=math_min(i,b)*(count+1)+math_max(i,b)
                    if not seen[pair] then
                        seen[pair]=true
                        draw(a,grid[b],1-math_sqrt(distances[j])/radius,i,b)
                    end
                end
            end
        end
    end

    gc.nearby = nearby

    local function lines(o,grid,nx,ny,opt,scale,shared)
        scale=enabled(opt.fit) and scale or 1
        local half=val(opt.width,0,40,1)*.5
        local start=val(opt.dist,1,3600,100)*scale
        local range=val(opt.fade,0,3600,1)*scale
        local opacity=val(opt.opacity,0,150,100)*.01
        local progress=val(opt.progress,0,100,100)*.01
        local mode=math_floor(val(opt.mode,0,4,0))
        local colors=enabled(opt.gradient)
        if half==0 or opacity==0 or progress==0 then return end
        local push,flush=batch(o,4)
        local used=mode==4 and {} or nil
        local function edge(a,b,t,source,weight)
            if not a or not b or a.a<=0 or b.a<=0 or t<=0 then return false end
            local length=distance(a,b)
            local width=half*(weight and 1 or fade(length,start,range))
            if width<=0 or length<1e-5 then return false end
            local dx,dy=b.x-a.x,b.y-a.y
            local s=math_sqrt(dx*dx+dy*dy)
            if s<1e-6 then return false end
            local px,py=-dy*width/s,dx*width/s
            local wa,wb=a.psc,a.psc+(b.psc-a.psc)*t
            local x,y,z=a.x+dx*t,a.y+dy*t,a.z+(b.z-a.z)*t
            if used and not weight then
                used[a],used[b]=used[a] or {},used[b] or {}
                used[a][b],used[b][a]=true,true
            end
            local c0=source or a
            local c1=colors and b or c0
            local ao=weight and opacity*weight or (mode==0 and math_min(opacity,1) or opacity)
            local aa=saturate(ao*(colors and a.a or a.a*b.a))
            local ab=colors and saturate(ao*(a.a+(b.a-a.a)*t)) or aa
            local r0,g0,b0=c0.r*aa,c0.g*aa,c0.b*aa
            local r1,g1,b1=(c0.r+(c1.r-c0.r)*t)*ab,(c0.g+(c1.g-c0.g)*t)*ab,(c0.b+(c1.b-c0.b)*t)*ab
            push({a.x-px*wa,a.y-py*wa,a.z,r0,g0,b0,aa},{x-px*wb,y-py*wb,z,r1,g1,b1,ab},
                 {x+px*wb,y+py*wb,z,r1,g1,b1,ab},{a.x+px*wa,a.y+py*wa,a.z,r0,g0,b0,aa})
            return true
        end
        if mode==0 or mode==4 then
            for y=0,ny-2 do
                for x=1,nx-1 do
                    local i=y*nx+x
                    local a,b,c,d=grid[i],grid[i+1],grid[i+nx+1],grid[i+nx]
                    if y%2==0 then
                        edge(a,b,progress)
                        edge(b,c,progress)
                        if colors then edge(d,b,progress) else edge(b,d,progress) end
                    else
                        edge(b,a,progress,not colors and a or nil)
                        edge(c,b,progress,not colors and b or nil)
                        edge(a,c,progress)
                    end
                    if x==1 then edge(a,d,progress) end
                    if y==ny-2 then edge(d,c,progress) end
                end
            end
        elseif mode<3 then
            local order={}
            for x=1,nx do
                for y=0,ny-1 do
                    local v=grid[y*nx+x]
                    if v and v.a>0 then order[#order+1]=v end
                end
            end
            local seed=math_floor(val(opt.shuffle,0,99999,0))
            if seed>0 then
                for i=#order,2,-1 do
                    local j=1+math_floor(B.rand01(seed,i,0)*i)
                    order[i],order[j]=order[j],order[i]
                end
            end
            local limit=math_floor(val(opt.limit,1,32,4))
            local stop=progress*#order
            for i=1,math_ceil(stop) do
                if mode==1 then
                    edge(order[i],order[i%#order+1],math_min(1,stop-i+1))
                else
                    local links=0
                    for j=i+1,math_ceil(stop) do
                        if edge(order[i],order[j],math_min(1,stop-j+1)) then
                            links=links+1
                            if links>=limit then break end
                        end
                    end
                end
            end
        end
        if mode>=3 then
            local limit=math_floor(val(opt.limit,1,32,4))
            local radius=val(opt.radius,1,14400,220)*scale
            local gain=val(opt.network,0,100,55)*.01
            if gain>0 then
                if shared then
                    for i=1,#shared,3 do
                        edge(grid[shared[i]],grid[shared[i+1]],progress,nil,gain*shared[i+2])
                    end
                else
                    nearby(grid,nx*ny,radius,limit,used,function(a,b,f) edge(a,b,progress,nil,gain*f) end)
                end
            end
        end
        flush()
    end

    function gc.overlay(o,grid,nx,ny,layers,scale)
        local poly,line=layers.poly,layers.line
        local shared
        if line and poly and line.mode==3 and poly.topology==1 and val(poly.opacity,0,100,100)>0
            and enabled(line.fit)==enabled(poly.fit)
            and val(poly.radius,1,3600,220)==val(line.radius,1,14400,220)
            and val(poly.limit,2,16,6)==val(line.limit,1,32,4) then
            shared={}
        end
        if poly then polygons(o,grid,nx,ny,poly,scale or 1,shared) end
        if line then lines(o,grid,nx,ny,line,scale or 1,shared) end
    end

    local function dots(o,grid,count,opt)
        local size=val(opt.size,0,100,10)*.5
        local opacity=val(opt.point_opacity,0,100,100)*.01
        if size<=0 or opacity<=0 or opt.points==false or opt.points==0 then return end
        local square=opt.figure==1
        local push,flush=batch(o,square and 4 or 3)
        local sides=12
        local cos,sin={},{}
        if not square then
            for i=0,sides do
                local t=i*2*math_pi/sides
                cos[i],sin[i]=math_cos(t),math_sin(t)
            end
        end
        for i=1,count do
            local v=grid[i]
            if v and v.a>0 then
                local radius=size*v.psc
                local alpha=v.a*opacity
                local r,g,b=v.r*alpha,v.g*alpha,v.b*alpha
                local function point(x,y) return {v.x+x*radius,v.y+y*radius,v.z,r,g,b,alpha} end
                if square then
                    push(point(-1,-1),point(1,-1),point(1,1),point(-1,1))
                else
                    local center,prev=point(0,0),point(1,0)
                    for j=1,sides do
                        local nextv=point(cos[j],sin[j])
                        push(center,prev,nextv)
                        prev=nextv
                    end
                end
            end
        end
        flush()
    end

    -- Exact zero-state response to cos(wt) and sin(wt) for
    -- d'' + 2*zeta*k*d' + k^2*d = k^2*field. Evaluate once per frequency,
    -- without replaying earlier frames or sharing velocity between objects.
    local function drive(t,freq,zeta)
        local k=2*math_pi*freq
        local h0=B.spring.step(1,0,0,t,freq,zeta)
        local h1=B.spring.step(0,1,0,t,freq,zeta)
        return 1-h0,function(w)
            local a,b=k*k-w*w,2*zeta*k*w
            local norm=k*k/(a*a+b*b)
            local x,y=math_cos(w*t)-h0,math_sin(w*t)-w*h1
            return (a*x+b*y)*norm,(a*y-b*x)*norm
        end
    end

    local function particle_field(opt,w,h)
        if not opt then return end
        local mode=math_floor(val(opt.mode,0,4,0))
        local t=val(opt.time,0,1e6,0)*val(opt.speed,0,5,1)
        local strength=val(opt.strength,0,300,100)*.01
        if mode==0 or t==0 or strength==0 then return end
        local cx,cy=val(opt.x,-8192,8192,0),val(opt.y,-8192,8192,0)
        local size=.5*math_sqrt(w*w+h*h)
        local radius=val(opt.radius,0,8192,0)
        if radius==0 then radius=1.4*size end
        size=math_min(size,radius)
        local depth=val(opt.depth,0,200,60)*.01
        local step,harmonic=drive(t,val(opt.spring,.1,5,1.2),val(opt.damping,5,150,65)*.01)
        local force
        if mode==1 then
            local a,b=harmonic(2.4)
            local c,d=harmonic(1.05)
            local sign=enabled(opt.reverse) and -1 or 1
            force=function(x,y,z,r)
                local u=a+(c-a)*r-step
                local v=(b+(d-b)*r)*sign
                return x*u-y*v,y*u+x*v,.45*(x*v+y*u)
            end
        elseif mode==2 then
            local a,b=harmonic(1.7)
            local c,d=harmonic(2.51)
            local e,f=harmonic(3.97)
            local seed=math_floor(val(opt.seed,0,99999,1))
            local p,q,s=6.28*B.rand01(seed,1,7),6.28*B.rand01(seed,2,7),6.28*B.rand01(seed,3,7)
            local function wave(cosine,sine,phase)
                return sine*math_cos(phase)+cosine*math_sin(phase)
            end
            -- Each wave pushes perpendicular to its spatial wave vector.
            force=function(x,y,z)
                local u=wave(a,b,p+(5*y+3*z)/size)
                local v=wave(c,d,q+(7*x-2*z)/size)
                local m=wave(e,f,s+11*(x+y)/size)
                return size*(.14*u+.06*m),size*(.12*v-.06*m),size*.2*m
            end
        elseif mode==3 then
            local a,b=harmonic(3.3)
            force=function(x,y,z)
                local pull=.48*(a-step)
                return x*pull,y*pull,z*pull+.26*size*b
            end
        else
            local a,b=harmonic(4.2)
            force=function(x,y,z,r)
                local phase=12*r
                local crest=step-a*math_cos(phase)-b*math_sin(phase)
                local push=.16*size*crest/math_max(radius*r,.08*size)
                return x*push,y*push,.18*size*crest
            end
        end
        return function(X,Y,Z)
            local x,y=X-cx,Y-cy
            local r=math_sqrt(x*x+y*y+Z*Z)/radius
            if r>=1 then return X,Y,Z end
            local d=1-r*r
            local gain=strength*d*d*(3-2*d)
            local dx,dy,dz=force(x,y,Z,r)
            dz=dz*gain*depth
            -- Keep the added depth clear of the projection pole on large images.
            return X+gain*dx,Y+gain*dy,Z+dz/math_sqrt(1+(dz/480)^2)
        end
    end

    local function project(move,x,y,z,u,v,r,g,b,a)
        if move then x,y,z=move(x,y,z) end
        local ps=1150/math_max(120,1150+z)
        return {x=x*ps,y=y*ps,z=0,wx=x,wy=y,wz=z,psc=ps,u=u,v=v,r=r,g=g,b=b,a=a}
    end

    -- Closed-form paths are independent of preview order. The force field
    -- displaces the travelling position, never the original sample anchor.
    local function flight_path(opt,w,h)
        local seed=math_floor(val(opt.seed,0,99999,2026))
        local travel=val(opt.time,0,1e6,0)*val(opt.speed,0,2400,180)
        local depth=val(opt.depth,0,1000,220)
        local path=val(opt.flight,0,2,0)
        local function advance(x,d,span)
            if span<=0 then return 0 end
            if d==0 then return x end
            local u=.5+(x+d)/span
            if path~=0 then return (u%1-.5)*span end
            return (.5-math_abs(u%2-1))*span
        end
        return function(i,x,y,z)
            local a,b,c=B.philox4x32(i,seed,6,9,101,202)
            local vx,vy,vz=unit(a-.5,b-.5,c-.5)
            if path==2 and depth>0 then
                vx,vy,vz=vx*.18,vy*.18,-(.65+.7*c)
            end
            return advance(x,travel*vx,w),advance(y,travel*vy,h),advance(z,travel*vz,depth)
        end
    end

    -- One private-VM batch for the absolute positions. Pixel reads, palette
    -- selection, forces and drawing remain in the object's own context.
    local flight_random=B.philox4x32
    local flight_mix=B.oklab_lerp
    local flight_colors={}
    local function flight_batch(opt,w,h,count,cols,sx,sy,dynamic_color)
        if count<64 or B.philox4x32~=flight_random then return end
        -- Traced 64-bit multiplies are cheaper than crossing the VM for
        -- a single velocity stream or a live palette with no reusable ramp.
        if (cols>0 or dynamic_color) and HAS_FFI and HAS_BIT and HAS_JIT and
           raw_type(jit.status)=="function" and jit.status() then return end
        local core=B.core()
        local run=core and core.vm_particle_flight
        if raw_type(run)~="function" then return end
        local seed=math_floor(val(opt.seed,0,99999,2026))
        local travel=val(opt.time,0,1e6,0)*val(opt.speed,0,2400,180)
        local ok,values=pcall(run,count,seed,w,h,val(opt.depth,0,1000,220),
            travel,val(opt.flight,0,2,0),cols,sx,sy)
        if not ok or raw_type(values)~="table" or #values~=count*(cols==0 and 6 or 3) then return end
        for i=1,#values do if not is_finite(values[i]) then return end end
        return values
    end

    local function free_particles(o,opt,w,h,move)
        local count=math_floor(val(opt.count,3,2000,180))
        local seed=math_floor(val(opt.seed,0,99999,2026))
        local depth=val(opt.depth,0,1000,220)
        local first,last=opt.first or 0x38bdf8,opt.last or 0xf472b6
        local palette
        if enabled(opt.bus) then
            local entry=B.bus.get_color(math_floor(val(opt.slot,1,16,1)))
            if raw_type(entry)=="table" and (not entry.matches or entry:matches(o)) then
                palette=entry.palette or entry.colors
            end
            if raw_type(palette)~="table" or #palette==0 then palette=nil end
        end
        local dynamic_color=palette or B.oklab_lerp~=flight_mix
        local packed=flight_batch(opt,w,h,count,0,1,1,dynamic_color)
        local fly=not packed and flight_path(opt,w,h)
        local r1,g1,b1=B.hex_to_rgb(first)
        local r2,g2,b2=B.hex_to_rgb(last)
        -- Hue is fixed by seed and particle index. Cache one bounded color
        -- ramp only for constant endpoints, never a live palette or callback.
        local colors
        if packed and not dynamic_color then
            local c=flight_colors
            if c.seed~=seed or c.r1~=r1 or c.g1~=g1 or c.b1~=b1 or c.r2~=r2 or c.g2~=g2 or c.b2~=b2 then
                flight_colors={seed=seed,r1=r1,g1=g1,b1=b1,r2=r2,g2=g2,b2=b2}
            end
            colors=flight_colors
        end
        local grid={}
        for i=1,count do
            local X,Y,Z,x,y,hue
            if packed then
                local k=(i-1)*6
                X,Y,Z=packed[k+1],packed[k+2],packed[k+3]
                x,y,hue=packed[k+4],packed[k+5],packed[k+6]
            else
                local z
                x,y,z,hue=B.philox4x32(i,seed,5,9,101,202)
                X,Y,Z=fly(i,(x-.5)*w*.88,(y-.5)*h*.88,(z-.5)*depth)
            end
            local tint=palette and palette[1+math_floor(hue*#palette)]
            local r,g,b
            local rgb=colors and colors[i]
            if rgb then
                r,g,b=rgb[1],rgb[2],rgb[3]
            elseif raw_type(tint)=="table" and is_finite(tint.r) and is_finite(tint.g) and is_finite(tint.b) then
                r,g,b=tint.r,tint.g,tint.b
            else
                r,g,b=B.oklab_lerp(r1,g1,b1,r2,g2,b2,hue)
                if colors then colors[i]={r,g,b} end
            end
            grid[i]=project(move,X,Y,Z,x,y,saturate(r),saturate(g),saturate(b),1)
        end
        return grid,count,1
    end

    function gc.grid_shape(sh_id, u, v, id0, total_n, px_loc, py_loc, lum, z_sc, base_r)
        local dz = (lum - 0.5) * z_sc
        if sh_id == 1 then
            local r = base_r * (0.08 + 0.92 * v)
            local th = u * TWO_PI
            return math_cos(th) * r, math_sin(th) * r, dz * 0.5
        elseif sh_id == 2 then
            local th = (u - 0.5) * TWO_PI
            local rr = base_r * 0.72 + dz * 0.35
            return math_sin(th) * rr, (v - 0.5) * base_r * 1.8, math_cos(th) * rr
        elseif sh_id == 3 then
            local th = (u - 0.5) * TWO_PI
            local ph = (v - 0.5) * math_pi
            local cp = math_cos(ph)
            local rr = base_r * 0.82 + dz * 0.35
            return math_sin(th) * cp * rr, math_sin(ph) * rr, math_cos(th) * cp * rr
        elseif sh_id == 4 then
            local th = u * TWO_PI
            local ph = v * TWO_PI
            local R, rt = base_r * 0.65, base_r * 0.26 + dz * 0.25
            local rr = R + rt * math_cos(ph)
            return rr * math_cos(th), rr * math_sin(th), rt * math_sin(ph)
        elseif sh_id == 5 then
            local side = math_max(2, math_ceil(total_n ^ (1.0 / 3.0)))
            local s2 = side * side
            local iz = math_floor(id0 / s2)
            local rem = id0 - iz * s2
            local iy = math_floor(rem / side)
            local ix = rem - iy * side
            local span = base_r * 1.35
            local inv = 1.0 / math_max(side - 1, 1)
            return (ix * inv - 0.5) * span, (iy * inv - 0.5) * span, (iz * inv - 0.5) * span + dz * 0.25
        end
        return px_loc, py_loc, dz
    end

    local function height_map(opt,w,h,nx,ny)
        if not opt then return end
        local start,finish=val(opt.from,0,5,0),val(opt.to,0,5,3)
        local progress=val(opt.progress,0,100,0)*.01
        local depth=val(opt.height,-600,600,140)
        local twist=val(opt.twist,-360,360,0)*math_pi/180
        local qw,qx,qy,qz=B.quat_from_euler_zyx_deg(val(opt.rx,-180,180,24),
            val(opt.ry,-180,180,-18),val(opt.rz,-180,180,0))
        local radius=.5*math_max(w,h)
        return function(u,v,i,col)
            local lum=(.2126*math_floor(col/65536)+.7152*(math_floor(col/256)%256)+.0722*(col%256))/255
            local x,y,z=gc.grid_shape(start,u,v,i,nx*ny,(u-.5)*w,(v-.5)*h,lum,depth,radius)
            if progress>0 then
                local a,b,c=gc.grid_shape(finish,u,v,i,nx*ny,(u-.5)*w,(v-.5)*h,lum,depth,radius)
                x,y,z=x+(a-x)*progress,y+(b-y)*progress,z+(c-z)*progress
            end
            if twist~=0 then
                local angle=y*twist/h
                local c,s=math_cos(angle),math_sin(angle)
                x,z=x*c-z*s,x*s+z*c
            end
            return B.quat_rotate(qw,qx,qy,qz,x,y,z)
        end
    end

    local function sample_grid(o,opt,w,h,move,mesh,flight)
        local nx=1+math_floor(val(opt.cols,1,64,10))
        local ny=1+math_floor(val(opt.rows,1,64,10))
        local sx=val(opt.sx,1,9000,85)*.01
        local sy=val(opt.sy,-1,9000,100)*.01
        if sy<0 then sy=sx end
        local form=val(opt.form,0,400,0)*.01
        local height=height_map(mesh,w,h,nx,ny)
        local packed=flight and not height and form==0 and flight_batch(flight,w,h,nx*ny,nx,sx,sy)
        local fly=flight and not packed and flight_path(flight,w,h)
        local grid={}
        for y=0,ny-1 do
            local v=y/(ny-1)
            for x=0,nx-1 do
                local u=x/(nx-1)
                local col,alpha=o.getpixel(math_floor(u*(w-1)),math_floor(v*(h-1)),"col")
                local a=val(alpha,0,1,1)
                if enabled(opt.binary) then a=a>=.5 and 1 or 0 end
                col=val(col,0,0xffffff,0)
                local X,Y,Z=(u-.5)*w*sx,(v-.5)*h*sy,0
                if packed then
                    local k=(y*nx+x)*3
                    X,Y,Z=packed[k+1],packed[k+2],packed[k+3]
                elseif height then
                    X,Y,Z=height(u,v,y*nx+x,col)
                    X,Y=X*sx,Y*sy
                elseif form>0 then
                    local phi,beta=2*math_pi*u,math_pi*v
                    local c,s=math_cos(phi),math_sin(phi)
                    local rw,rh=w*sx*.5,h*sy*.5
                    local function morph(t,x1,y1,z1)
                        t=saturate(t)
                        X,Y,Z=X+(x1-X)*t,Y+(y1-Y)*t,Z+(z1-Z)*t
                    end
                    morph(form,-s*rw,Y,c*rw)
                    local rad=math_sin(beta)*rw
                    morph(form-1,-s*rad,-math_cos(beta)*rh,c*rad)
                    rad=rw+.25*rh*math_cos(2*beta)
                    morph(form-2,-s*rad,.25*rh*math_sin(2*beta),c*rad)
                    morph(form-3,-s*rad,c*rad,.25*rh*math_sin(2*beta))
                end
                if fly then X,Y,Z=fly(y*nx+x+1,X,Y,Z) end
                grid[y*nx+x+1]=project(move,X,Y,Z,u,v,math_floor(col/65536)/255,
                    math_floor(col/256)%256/255,col%256/255,a)
            end
        end
        return grid,nx,ny
    end

    local function regular_grid(o,layers,opt,w,h,px,py,scale)
        if layers.free or layers.flight or layers.mesh or layers.field or val(opt.form,0,400,0)>0 then return false end
        local main,line,poly=layers.main,layers.line,layers.poly
        if line and val(line.mode,0,4,0)~=0 then return false end
        if poly and (poly.topology==1 or enabled(poly.texture) or enabled(poly.reflect) or enabled(poly.env)
            or val(poly.random,0,100,0)>0) then return false end
        local mod=B.render.field(o,true)
        if not mod then return false end
        local cols,rows=math_floor(val(opt.cols,1,64,10)),math_floor(val(opt.rows,1,64,10))
        local sx,sy=val(opt.sx,1,9000,85)*.01,val(opt.sy,-1,9000,100)*.01
        if sy<0 then sy=sx end
        local dx,dy=w*sx/cols,h*sy/rows
        local req={field_engine=2,cols=cols,rows=rows,pad_x=px,pad_y=py,
            scale_x=sx,scale_y=sy,binary_alpha=enabled(opt.binary) and 1 or 0,
            grid_flags=(line and enabled(line.gradient) and 2 or 0)
                +(main and main.figure==1 and 4 or 0)+(poly and enabled(poly.tri) and 8 or 0)}
        if main and main.points~=0 and main.points~=false then
            req.size=val(main.size,0,100,10)
            req.opacity=val(main.point_opacity,0,100,100)*.01
        end
        if line then
            local fit=enabled(line.fit) and scale or 1
            local start,range=val(line.dist,1,3600,100)*fit,val(line.fade,0,3600,1)*fit
            local width=val(line.width,0,40,1)
            req.progress=val(line.progress,0,100,100)*.01
            req.edge_opacity=val(line.opacity,0,100,100)*.01
            req.edge_width=width*fade(dx,start,range)
            req.edge_height=width*fade(dy,start,range)
            req.edge_diagonal=width*fade(math_sqrt(dx*dx+dy*dy),start,range)
        end
        if poly then
            local fit=enabled(poly.fit) and scale or 1
            local start,range=val(poly.dist,0,7200,200)*fit,val(poly.fade,0,3600,100)*fit
            req.face_opacity=val(poly.opacity,0,100,100)*.01*fade(math_max(dx,dy),start,range)
        end
        local prepared,token=pcall(mod.prepare_particles,req)
        if not prepared then return false end
        local ok,drawn=pcall(B.render.submit,o,"particlefx",mod,token)
        return ok and drawn
    end

    local function render(o,layers)
        local opt=layers.main or layers.line or layers.poly
        local w,h=o.w,o.h
        if not w or not h then w,h=o.getpixel() end
        if not opt or not w or not h or w<1 or h<1 then return end
        local mw,mh=o.getinfo("image_max")
        local pad=math_floor(val(opt.pad,0,800,8))
        local px=math_max(0,math_min(pad,math_floor(((mw or w)-w)*.5)))
        local py=math_max(0,math_min(pad,math_floor(((mh or h)-h)*.5)))
        local scale=math_max(1,w/1280,h/720)
        if regular_grid(o,layers,opt,w,h,px,py,scale) then return end
        local move=particle_field(layers.field,w,h)
        local grid,nx,ny
        local free=layers.free or layers.flight
        if layers.free then
            grid,nx,ny=free_particles(o,free,w,h,move)
        else
            grid,nx,ny=sample_grid(o,opt,w,h,move,layers.mesh,layers.flight)
        end
        if free then
            local line,poly=layers.line,layers.poly
            if line then
                line.mode,line.limit,line.radius,line.fit,line.network=3,free.limit,free.radius,0,100
            end
            if poly then
                poly.topology,poly.limit,poly.radius,poly.fit=1,free.limit,free.radius,0
                poly.texture,poly.source=0,0
            end
        end
        local tw,th=w+2*px,h+2*py
        o.setoption("drawtarget","tempbuffer",tw,th)
        o.clearbuffer("tempbuffer",tw,th)
        gc.overlay(o,grid,nx,ny,layers,scale)
        if layers.main then dots(o,grid,nx*ny,layers.main) end
        o.copybuffer("object","tempbuffer")
        o.setoption("drawtarget","framebuffer")
    end

    local names={DrawLine="line",DrawPolygon="poly",["Draw(Mein)"]="main",["画素3D展開"]="pixel"}
    local function neighbor(o,offset)
        if not o.getoption then return end
        local name=o.getoption("script_name",offset,true)
        if raw_type(name)~="string" then return end
        local title,pack=name:match("^([^@]+)@(.*)$")
        if pack and pack~="Aul2Box_PixelCloud" then return end
        return names[title or name]
    end
    local pending
    function gc.collect(o,role,options)
        local record=pending
        pending=nil
        local layers={}
        if record and record.next==role and record.id==o.id and record.index==o.index
            and record.layer==o.layer and record:matches(o) and neighbor(o,-1)==record.last then
            layers=record.layers
        end
        if role=="pixel" then return layers end
        layers[role]=options
        local following=neighbor(o,1)
        if following=="pixel" then
            local effect="画素3D展開@Aul2Box_PixelCloud"
            local mode=o.getvalue(effect,"展開形式")
            local preset=o.getvalue(effect,"方式")
            if not (preset==4 or preset=="GetColor" or ((preset==0 or preset=="ボクセル展開") and (mode==4 or mode=="図形ドット"))) then
                following=nil
            end
        end
        if following and following~=role then
            pending=B.bus.stamp_render({id=o.id,index=o.index,layer=o.layer,last=role,next=following,layers=layers},o)
        else
            render(o,layers)
        end
    end
    function gc.draw(o,layers)
        render(o,layers)
    end
end

-- Signed distance in camera space. Project the normal into local coordinates once per object.
function B.focus_plane(o,lock,offset,near_start,near_fade,far_start,far_fade)
    local function num(v,d) return type(v)=="number" and v>=-1e7 and v<=1e7 and v or d end
    local c={}
    if type(o.getoption)=="function" then
        local ok,cam=pcall(o.getoption,"camera_param")
        if ok and type(cam)=="table" then c=cam end
    end
    local x,y,z=num(c.x,0),num(c.y,0),num(c.z,-1024)
    local nx,ny,nz=num(c.tx,0)-x,num(c.ty,0)-y,num(c.tz,0)-z
    local len=math.sqrt(nx*nx+ny*ny+nz*nz)
    if len>1e-6 then nx,ny,nz=nx/len,ny/len,nz/len else nx,ny,nz,len=0,0,1,1024 end
    local d=(num(o.x,0)+num(o.ox,0)-x)*nx+(num(o.y,0)+num(o.oy,0)-y)*ny+
            (num(o.z,0)+num(o.oz,0)-z)*nz-((lock==true or lock==1) and len or 1024)-num(offset,0)
    local w,rx,ry,rz=B.quat_from_euler_zyx_deg(num(o.rx,0),num(o.ry,0),num(o.rz,0))
    nx,ny,nz=B.quat_rotate(w,-rx,-ry,-rz,nx,ny,nz)
    nx,ny,nz=nx*num(o.sx,1),ny*num(o.sy,1),nz*num(o.sz,1)
    d=d-nx*num(o.cx,0)-ny*num(o.cy,0)-nz*num(o.cz,0)
    local nstart,nfade=num(near_start,100),math.max(.1,num(near_fade,300))
    local fstart,ffade=num(far_start,100),math.max(.1,num(far_fade,300))
    return function(px,py,pz)
        local depth=d+nx*(px or 0)+ny*(py or 0)+nz*(pz or 0)
        local t=depth<0 and (-depth-nstart)/nfade or (depth-fstart)/ffade
        return depth,math.max(0,math.min(1,t))
    end
end

-- Host camera modes 1 (render) and 2 (editor) both consume world vertices.
-- The editor camera can differ from the keyframed camera. Pass the actual
-- view and projection distance from this draw, including the edit view.
function B.mesh_camera(o,req)
    if not req.sync_camera or not req.host_mesh or type(o.getoption)~="function" then return false end
    local ok,mode=pcall(o.getoption,"camera_mode")
    if not ok or (mode~=1 and mode~=2) then return false end
    local got,c=pcall(o.getoption,"camera_param")
    if not got or type(c)~="table" or not (c.x and c.y and c.z and c.tx and c.ty and c.tz) then return false end
    req.camera_in_pixels=true
    req.cam_x,req.cam_y,req.cam_z=c.x,c.y,c.z
    req.target_x,req.target_y,req.target_z=c.tx,c.ty,c.tz
    req.cam_roll,req.focal_px=c.rz or 0,c.d or 0
    req.script_camera,req.use_explicit_cam=true,true
    return true
end

-- Reuse immutable object-space topology across frames. Callers receive a
-- private position array for posing/rotation and read-only indices/groups.
-- Never enter this cache with file, animated SDF, or skinned geometry.
do
    local entries, total, max_values = {}, 0, 1024 * 1024
    local function positions(src)
        local copy = tnew and tnew(#src, 0) or {}
        for i=1,#src do copy[i]=src[i] end
        return copy
    end
    local function equal_args(a,b)
        local n=a.n or #a
        if n~=(b.n or #b) then return false end
        for i=1,n do if a[i]~=b[i] then return false end end
        return true
    end
    function B.mesh_template(key, make, core, level)
        local subdivide = level>0 and core and core.geom_subdivide_loop
        for i=1,#entries do
            local e=entries[i]
            if e.level==level and e.fn==subdivide and equal_args(e.key,key) then
                if i>1 then table.remove(entries,i); table.insert(entries,1,e) end
                return positions(e.v),e.idx,e.grp
            end
        end
        local v,idx,grp=make()
        if not v or not idx then return v,idx,grp end
        if level>0 then
            if raw_type(subdivide)~="function" then return v,idx,grp end
            local ok,sv,si=pcall(subdivide,v,idx,level)
            if not ok or raw_type(sv)~="table" or raw_type(si)~="table" or #sv<9 or #si<3 then
                return v,idx,grp
            end
            v,idx,grp=sv,si,nil
        end
        local size=#v+#idx+(grp and #grp or 0)
        if size>max_values then return v,idx,grp end
        while #entries>=8 or total+size>max_values do
            total=total-table.remove(entries).size
        end
        table.insert(entries,1,{key=key,level=level,fn=subdivide,v=positions(v),idx=idx,grp=grp,size=size})
        total=total+size
        return v,idx,grp
    end
end

function B.draw_mesh_pbr(o,verts,idx,req,groups)
    if type(o.module)~="function" or type(o.effect)~="function" then return false end
    req.host_mesh=req.host_mesh~=false
    req.sync_camera=req.host_mesh
    if req.host_mesh then
        if not B.mesh_camera(o,req) then return false end
    else
        -- Image output uses the script's frontal camera. Model transforms
        -- can be supplied as a quaternion and XYZ scale for the vertex shader.
        req.use_explicit_cam=true
        req.cam_x,req.cam_y,req.cam_z=0,0,req.cam_dist or 4.2
        req.target_x,req.target_y,req.target_z=0,0,0
    end
    local mod=B.render.module(o,"mesh3d")
    if not mod or type(mod.prepare_geometry)~="function" then return false end
    local ok,token=pcall(mod.prepare_geometry,B.native_params(req),verts,idx,groups or {})
    if not ok or type(token)~="number" or token<=0 then return false end
    o.clearbuffer("object",req.width,req.height)
    return B.render.submit(o,"mesh3d",mod,token,nil,req.host_mesh)
end

function B.host_mesh_view(o,mode)
    local function option(name)
        if type(o.getoption)~="function" then return end
        local ok,value=pcall(o.getoption,name)
        if ok then return value end
    end
    local active=option("camera_mode")
    local direct=mode==1 or mode==true or (mode~=2 and (active==1 or active==2))
    local c=direct and option("camera_param")
    local eye={x=0,y=0,z=-1024,dx=0,dy=0,dz=1}
    if type(c)=="table" and type(c.x)=="number" and type(c.y)=="number" and type(c.z)=="number" then
        eye.x,eye.y,eye.z=c.x,c.y,c.z
        eye.dx,eye.dy,eye.dz=(c.tx or 0)-c.x,(c.ty or 0)-c.y,(c.tz or 0)-c.z
    end
    function eye:direction(x,y,z,scale,dist)
        if direct then return self.x/scale-x,-self.y/scale-y,-self.z/scale-z end
        return -x,-y,dist-z
    end
    function eye:order(x,y,z,legacy)
        if direct then return -(x*self.dx+y*self.dy+z*self.dz) end
        return legacy
    end
    return direct,eye
end

-- Sample a small copy so tracking a 4K source never reads the full frame back to Lua.
function B.fluid_source(o, framebuffer, luma)
    o = B.bind(o)
    local ffi=require("ffi")
    local w,h=96,54
    if framebuffer then o.copybuffer("object","framebuffer") end
    o.setoption("drawtarget","tempbuffer",w,h)
    o.clearbuffer("tempbuffer",w,h)
    local ok,err=pcall(o.drawpoly,{{-48,-27,0,0,0},{48,-27,0,1,0},{48,27,0,1,1},{-48,27,0,0,1}},4,1)
    o.setoption("drawtarget","framebuffer")
    if not ok then error(err) end
    local buf,pw,ph=o.getpixeldata("tempbuffer","rgba")
    if not buf or not pw or not ph or pw<1 or ph<1 then return end
    local outer=_G._AUL2_PIX_PIN
    _G._AUL2_PIX_PIN=buf
    local p=ffi.cast("const uint8_t*",buf)
    local mass,x,y,r,g,b=0,0,0,0,0,0
    for j=0,ph-1 do
        for i=0,pw-1 do
            local k=(j*pw+i)*4
            local a=p[k+3]/255
            if a>0 then
                local red,green,blue=p[k]/255,p[k+1]/255,p[k+2]/255
                if luma then a=a*(0.2126*red+0.7152*green+0.0722*blue) end
                mass=mass+a
                x,y=x+(i+0.5)*a,y+(j+0.5)*a
                r,g,b=r+red*a,g+green*a,b+blue*a
            end
        end
    end
    _G._AUL2_PIX_PIN=outer
    if mass<=1e-6 then return end
    return {x/(mass*pw),y/(mass*ph),r/mass,g/mass,b/mass}
end

-- Surface nets for the four raymarch_csg fields. One vertex per intersected
-- cell, with a quad across each sign-changing lattice edge.
function B.sdf_mesh(preset,t,k,twist,rep)
    local sin,cos,sqrt,abs,min,max=math.sin,math.cos,math.sqrt,math.abs,math.min,math.max
    local function mix(a,b,r)
        local u=max(0,1-abs(a-b)/r)
        return min(a,b)-u*u*u*r/6
    end
    local function length(x,y,z) return sqrt(x*x+y*y+z*z) end
    local function rotate(x,y,a)
        local c,s=cos(a),sin(a)
        return c*x-s*y,s*x+c*y
    end
    local function torus(x,y,z,r,w) return length(sqrt(x*x+z*z)-r,y,0)-w end
    local function tile(v) return (v-rep*max(-3,min(3,math.floor(v/rep+0.5))))*2.6 end
    local function field(x,y,z)
        x,z=rotate(x,z,twist*y)
        if preset==0 then
            local a,c=rotate(x,z,t*.55)
            local b
            a,b=rotate(a,y,t*.35)
            local ring=torus(a,b,c,1.05,.28)
            a,b,c=abs(a)-.42,abs(b)-.42,abs(c)-.42
            local box=length(max(0,a),max(0,b),max(0,c))+min(max(a,b,c),0)-.12
            local p=length(x-1.1*sin(t*1.1),y-.65*cos(t*.9),z-.85*cos(t*1.3))-.42
            local q=length(x+cos(t*.8),y-.7*sin(t*1.2),z-.9*sin(t*.7))-.38
            return mix(mix(ring,box,k),mix(p,q,k),k)
        elseif preset==1 then
            x,z=rotate(x,z,t*.45)
            local core=length(x,y-.2*sin(t*1.6),z)-.34
            y,z=rotate(y,z,t*.3)
            local r=length(x,y,z)
            local crystal=mix((abs(x)+abs(y)+abs(z)-1.35)*.57735027,r-.92,k*.6)
            return min(core,-mix(-crystal,r-.52,.12))
        elseif preset==2 then
            local a,b,c=tile(x),tile(y),tile(z+t*.8)
            local g=abs(sin(a)*cos(b)+sin(b)*cos(c)+sin(c)*cos(a))/2.6-.11
            return min(torus(x,z,y,1.45,.14),-mix(-g,1.65-length(x,y,z),.08))
        end
        x,z=rotate(x,z,t*.4)
        return mix(mix(length(x,max(0,abs(y)-1.1),z)-.34,
            length(max(0,abs(x)-1.1),y,z)-.28,k),torus(x,z,y,1.05,.18),k)
    end
    local n=preset==2 and 32 or 26
    local row,plane,step=n+1,(n+1)^2,4/n
    local d,ids,v,idx={},{},{},{}
    for z=0,n do for y=0,n do for x=0,n do
        d[1+x+row*y+plane*z]=field(x*step-2,y*step-2,z*step-2)
    end end end
    local dir={1,row,plane}
    local edges={}
    for a=1,3 do
        for j=0,1 do for l=0,1 do
            local b,c=a%3+1,(a+1)%3+1
            local e={0,0,0}
            e[b],e[c]=j,l
            edges[#edges+1]={j*dir[b]+l*dir[c],dir[a],e[1],e[2],e[3],a}
        end end
    end
    local function quad(i,a,b)
        local u,w,h,q=ids[i],ids[i-a],ids[i-a-b],ids[i-b]
        if not (u and w and h and q) then return end
        if d[i]>=0 then w,q=q,w end
        local j=#idx
        idx[j+1],idx[j+2],idx[j+3],idx[j+4],idx[j+5],idx[j+6]=u,w,h,u,h,q
    end
    for z=0,n-1 do for y=0,n-1 do for x=0,n-1 do
        local i=1+x+y*row+z*plane
        local a,b,c,count=0,0,0,0
        for j=1,12 do
            local e=edges[j]
            local l,r=d[i+e[1]],d[i+e[1]+e[2]]
            if (l<0)~=(r<0) then
                local f=l/(l-r)
                count=count+1
                a,b,c=a+e[3],b+e[4],c+e[5]
                if j<=4 then a=a+f elseif j<=8 then b=b+f else c=c+f end
            end
        end
        if count>0 then
            local q=#v
            ids[i]=q/3
            v[q+1],v[q+2],v[q+3]=(x+a/count)*step-2,(y+b/count)*step-2,(z+c/count)*step-2
            if y*z>0 and (d[i]<0)~=(d[i+1]<0) then quad(i,row,plane) end
            if z*x>0 and (d[i]<0)~=(d[i+row]<0) then quad(i,plane,1) end
            if x*y>0 and (d[i]<0)~=(d[i+plane]<0) then quad(i,1,row) end
        end
    end end end
    return v,idx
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

function B.paint_motion(obj,
    cb_preset, cb_prog, cb_size, cb_dens, cb_ang, cb_soft, cb_glow,
    cb_c1, cb_c2, cb_ox, cb_oy, cb_keep, cb_seed, cb_wave2,
    cb_wave2_col, cb_body_a, ease_mode, ease_id, ease_slot, ease_x1, ease_y1,
    ease_x2, ease_y2)
    obj = B.bind(obj)
    local raw_type   = _G.type
    local math_abs   = math.abs
    local math_atan2 = math.atan2
    local math_cos   = math.cos
    local math_floor = math.floor
    local math_max   = math.max
    local math_min   = math.min
    local math_sin   = math.sin
    local math_sqrt  = math.sqrt
    local DEG2RAD    = math.pi / 180.0

    local function safe_clamp(v, lo, hi, def)
        if raw_type(v) ~= "number" or not (v >= -1e300 and v <= 1e300) then return def end
        if not (v >= lo) then return lo end
        if not (v <= hi) then return hi end
        return v
    end
    local function hex_rgb01(col)
        local c = math_floor(safe_clamp(tonumber(col), 0, 16777215, 0))
        return (math_floor(c / 65536) % 256) / 255.0, (math_floor(c / 256) % 256) / 255.0, (c % 256) / 255.0
    end
    local function hash01(i, salt, sd)
        if B and raw_type(B.philox4x32) == "function" then return (B.philox4x32(i, salt, sd, 17, 101, 202)) end
        local x = math_sin(i * 127.1 + salt * 311.7 + sd * 74.7) * 43758.5453123
        return x - math_floor(x)
    end
    local function clip_halfplane(poly, ax, ay, bx, by)
        if B and raw_type(B.clip_polygon_halfplane) == "function" then return B.clip_polygon_halfplane(poly, ax, ay, bx, by) end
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

    local w, h = obj.getpixel()
    if raw_type(w) ~= "number" or raw_type(h) ~= "number" or not (w >= 1 and w <= 8192 and h >= 1 and h <= 8192) then return end

    local pr      = math_floor(safe_clamp(cb_preset, 0, 4, 0) + 0.5)
    local prog    = safe_clamp(cb_prog, 0.0, 100.0, 45.0) * 0.01
    local sz      = safe_clamp(cb_size, 1.0, 200.0, 14.0)
    local dens    = safe_clamp(cb_dens, 1.0, 64.0, 12.0)
    local ang_rad = safe_clamp(cb_ang, -360.0, 360.0, 45.0) * DEG2RAD
    local soft_v  = safe_clamp(cb_soft, 0.0, 100.0, 24.0)
    local glow_v  = safe_clamp(cb_glow, 0.0, 6.0, 1.6)
    local c1r, c1g, c1b = hex_rgb01(cb_c1)
    local c2r, c2g, c2b = hex_rgb01(cb_c2)
    local ox, oy  = safe_clamp(cb_ox, -400.0, 400.0, 18.0), safe_clamp(cb_oy, -400.0, 400.0, 18.0)
    local keep_fg = (cb_keep ~= 0) and 1.0 or 0.0
    local seed_v  = math_floor(safe_clamp(cb_seed, 1, 9999, 101) + 0.5)
    local w2_on   = (cb_wave2 ~= 0)
    local w2r, w2g, w2b = hex_rgb01(cb_wave2_col)
    local body_a  = safe_clamp(cb_body_a, 0.0, 100.0, 0.0) * 0.01
    local cur_t   = safe_clamp(obj.time, 0.0, 1e6, 0.0)
    if ease_mode ~= 0 and B and B.motion_ease then
        prog = safe_clamp(B.motion_ease(obj, prog, ease_mode, ease_id, ease_slot, ease_x1, ease_y1, ease_x2, ease_y2), 0, 1, prog)
        cur_t = B.motion_time(obj, ease_mode, ease_id, ease_slot, ease_x1, ease_y1, ease_x2, ease_y2)
    end
    local has_ps  = (raw_type(obj.pixelshader) == "function")

    if pr == 0 then
        -- Alpha-silhouette scanline zig-zag stroke reveal + live tip bus export
        local drew_zz = false
        local ok_ffi, ffi = pcall(require, "ffi")
        if ok_ffi and ffi and raw_type(obj.getpixeldata) == "function" then
            local data, pw, ph = obj.getpixeldata("object", "rgba")
            if data and pw and ph and pw >= 2 and ph >= 2 then
                _G._AUL2_PIX_PIN = data
                local px_u8 = ffi.cast("const uint8_t*", data)
                local ca, sa = math_cos(ang_rad), math_sin(ang_rad)
                local hw, hh = w * 0.5, h * 0.5
                local bands = math_max(4, math_min(64, math_floor(dens + 0.5)))
                local extent_x = math_abs(hw * ca) + math_abs(hh * sa)
                local extent_y = math_abs(hw * sa) + math_abs(hh * ca)
                local pts, pn = {}, 0
                local n_samp = 64
                for bi = 0, bands - 1 do
                    local v_rot = -extent_y + (bi + 0.5) * (2.0 * extent_y / bands)
                    local min_u, max_u = nil, nil
                    for si = 0, n_samp do
                        local u_rot = -extent_x + (si / n_samp) * (2.0 * extent_x)
                        local lx = u_rot * ca - v_rot * sa
                        local ly = u_rot * sa + v_rot * ca
                        local ix = math_floor(lx + hw)
                        local iy = math_floor(ly + hh)
                        if ix >= 0 and ix < pw and iy >= 0 and iy < ph then
                            if px_u8[(iy * pw + ix) * 4 + 3] > 24 then
                                if not min_u then min_u = u_rot end
                                max_u = u_rot
                            end
                        end
                    end
                    if min_u and max_u then
                        local dir_rev = (bi % 2 == 1)
                        local u_a = dir_rev and max_u or min_u
                        local u_b = dir_rev and min_u or max_u
                        local wob = (hash01(bi, 17, seed_v) - 0.5) * (soft_v * 0.35)
                        local ax, ay = u_a * ca - (v_rot + wob) * sa, u_a * sa + (v_rot + wob) * ca
                        local bx, by = u_b * ca - (v_rot - wob) * sa, u_b * sa + (v_rot - wob) * ca
                        pn = pn + 1; pts[pn] = { ax, ay }
                        pn = pn + 1; pts[pn] = { bx, by }
                    end
                end
                _G._AUL2_PIX_PIN = nil
                if pn >= 2 then
                    local cum = { [1] = 0.0 }
                    local tot_l = 0.0
                    for i = 2, pn do
                        local ddx, ddy = pts[i][1] - pts[i - 1][1], pts[i][2] - pts[i - 1][2]
                        tot_l = tot_l + math_sqrt(ddx * ddx + ddy * ddy)
                        cum[i] = tot_l
                    end
                    local target_l = tot_l * prog
                    local tip_x, tip_y, tip_deg = pts[1][1], pts[1][2], 0.0
                    local half_bw = math_max(2.0, sz * 0.65)
                    local verts, vn = {}, 0
                    local invW, invH = 1.0 / w, 1.0 / h
                    local CAP_N = 8
                    local cap_c, cap_s = {}, {}
                    local cap_step = (2.0 * math.pi) / CAP_N
                    for k = 0, CAP_N do
                        local a = k * cap_step
                        cap_c[k], cap_s[k] = math_cos(a), math_sin(a)
                    end
                    local function mk_v(px, py, r, g, b)
                        if keep_fg > 0.5 then
                            return { px, py, 0.0, math_max(0.0, math_min(1.0, (px + hw) * invW)), math_max(0.0, math_min(1.0, (py + hh) * invH)) }
                        end
                        return { px, py, 0.0, r, g, b, 1.0 }
                    end
                    local function emit_disc(cx, cy, r, g, b)
                        local vc = mk_v(cx, cy, r, g, b)
                        local px0, py0 = cx + half_bw * cap_c[0], cy + half_bw * cap_s[0]
                        local v0 = mk_v(px0, py0, r, g, b)
                        for k = 1, CAP_N do
                            local px1, py1 = cx + half_bw * cap_c[k], cy + half_bw * cap_s[k]
                            local v1 = mk_v(px1, py1, r, g, b)
                            verts[vn + 1], verts[vn + 2], verts[vn + 3] = vc, v0, v1
                            vn = vn + 3
                            v0 = v1
                        end
                    end
                    local started = false
                    for i = 2, pn do
                        local l0, l1 = cum[i - 1], cum[i]
                        if l0 <= target_l then
                            local seg_f = (l1 > l0 + 1e-4) and math_min(1.0, (target_l - l0) / (l1 - l0)) or 1.0
                            local ax, ay = pts[i - 1][1], pts[i - 1][2]
                            local bx = ax + (pts[i][1] - ax) * seg_f
                            local by = ay + (pts[i][2] - ay) * seg_f
                            local ddx, ddy = bx - ax, by - ay
                            local sl = math_sqrt(ddx * ddx + ddy * ddy)
                            if sl > 1e-4 then
                                tip_x, tip_y = bx, by
                                tip_deg = math_atan2(ddy, ddx) * (180.0 / math.pi)
                                local nx, ny = -ddy * (half_bw / sl), ddx * (half_bw / sl)
                                local u0 = (i - 1) / pn
                                local u1 = ((i - 1) + seg_f) / pn
                                local r0 = c1r + (c2r - c1r) * u0
                                local g0 = c1g + (c2g - c1g) * u0
                                local b0 = c1b + (c2b - c1b) * u0
                                local r1 = c1r + (c2r - c1r) * u1
                                local g1 = c1g + (c2g - c1g) * u1
                                local b1 = c1b + (c2b - c1b) * u1
                                if not started then
                                    emit_disc(ax, ay, r0, g0, b0)
                                    started = true
                                end
                                local v0 = mk_v(ax - nx, ay - ny, r0, g0, b0)
                                local v1 = mk_v(bx - nx, by - ny, r1, g1, b1)
                                local v2 = mk_v(bx + nx, by + ny, r1, g1, b1)
                                local v3 = mk_v(ax + nx, ay + ny, r0, g0, b0)
                                verts[vn + 1], verts[vn + 2], verts[vn + 3] = v0, v1, v2
                                verts[vn + 4], verts[vn + 5], verts[vn + 6] = v0, v2, v3
                                vn = vn + 6
                                emit_disc(bx, by, r1, g1, b1)
                            end
                        end
                    end
                    _G._AUL2_BUS = _G._AUL2_BUS or {}
                    local st_bus = _G._AUL2_BUS.stroke_tip
                    if raw_type(st_bus) ~= "table" then
                        st_bus = {}
                        _G._AUL2_BUS.stroke_tip = st_bus
                    end
                    local st_cnt = 0
                    for _ in pairs(st_bus) do st_cnt = st_cnt + 1; if st_cnt > 64 then break end end
                    if st_cnt > 64 then
                        st_bus = {}
                        _G._AUL2_BUS.stroke_tip = st_bus
                    end
                    local lay_i = math_floor(safe_clamp(obj.layer, 0, 10000, 0))
                    local eid_i = math_floor(safe_clamp(obj.effect_id, 0, 2147483647, 0))
                    local scn_i = math_floor(safe_clamp(obj.scene_id, 0, 10000, 0))
                    local tip_entry = {
                        x = safe_clamp(obj.x, -1e5, 1e5, 0.0) + tip_x,
                        y = safe_clamp(obj.y, -1e5, 1e5, 0.0) + tip_y,
                        deg = tip_deg,
                        frame = math_floor(safe_clamp(obj.frame, 0, 1e7, 0)),
                        layer = lay_i,
                        effect_id = eid_i,
                        scene_id = scn_i
                    }
                    local tip_key = "s" .. tostring(scn_i) .. "_l" .. tostring(lay_i) .. "_e" .. tostring(eid_i)
                    B.bus.stamp_render(tip_entry,obj)
                    st_bus[tip_key] = tip_entry
                    if lay_i > 0 then st_bus[lay_i] = tip_entry end
                    st_bus.latest = tip_entry
                    if vn >= 3 then
                        obj.drawpoly(verts, 3, 1.0)
                        drew_zz = true
                    elseif prog <= 1e-4 then
                        obj.alpha = 0.0
                        drew_zz = true
                    end
                end
            end
        end
        if not drew_zz and has_ps then
            B.render.pixel(obj,"ps_mot_craftfill@塗りと焦げ@Aul2Box_Motion", "object", "object", { w, h, 0.0, prog, dens, sz, ang_rad, soft_v * 0.01, cur_t, keep_fg, c1r, c1g, c1b, c2r, c2g, c2b, -1.0, 0.0, 0.0, 0.0 }, "copy", "clamp")
        end
    elseif pr == 1 then
        if has_ps then
            local gap_max = math_max(sz * 3.5, math_sqrt(ox * ox + oy * oy) + 48.0)
            B.render.pixel(obj,"ps_mot_split_tear@塗りと焦げ@Aul2Box_Motion", "object", "object", {
                w, h, prog, ang_rad, gap_max, soft_v * 0.01, dens, ox, oy, seed_v, c1r, c1g, c1b, glow_v, 0.0, 0.0
            }, "copy", "clamp")
        end
    elseif pr == 2 and has_ps then
        B.render.pixel(obj,"ps_mot_craftfill@塗りと焦げ@Aul2Box_Motion", "object", "object", { w, h, 1.0, prog, dens, sz, ang_rad, soft_v * 0.01, cur_t, keep_fg, c1r, c1g, c1b, c2r, c2g, c2b, w2_on and w2r or -1.0, w2g, w2b, body_a }, "copy", "clamp")
    elseif pr == 3 and has_ps then
        local aura_sc = math_max(sz * 2.5, 16.0)
        local is_flt = (raw_type(obj.getinfo) == "function") and (obj.getinfo("filter") == true) or false
        if (not is_flt) and raw_type(obj.effect) == "function" then
            local pad = math_min(160, math_floor(aura_sc * (0.55 + prog * 0.65) + 8.0))
            local px = math_min(pad, math_max(0, math_floor((8192 - w) * 0.5)))
            local py = math_min(pad, math_max(0, math_floor((8192 - h) * 0.5)))
            if px > 0 or py > 0 then
                obj.effect("領域拡張", "左", px, "右", px, "上", py, "下", py)
                local nw, nh = obj.getpixel()
                if raw_type(nw) == "number" and raw_type(nh) == "number" and nw > 0 and nh > 0 then w, h = nw, nh end
            end
        end
        B.render.pixel(obj,"ps_mot_auraburn@塗りと焦げ@Aul2Box_Motion", "object", "object", { w, h, 0.0, prog, aura_sc, glow_v, cur_t, seed_v, c1r, c1g, c1b, c2r, c2g, c2b, keep_fg, 0.0 }, "copy", "clamp")
    elseif has_ps then
        B.render.pixel(obj,"ps_mot_auraburn@塗りと焦げ@Aul2Box_Motion", "object", "object", { w, h, 1.0, prog, math_max(sz * 3.5, 24.0), glow_v, cur_t, seed_v, c1r, c1g, c1b, c2r, c2g, c2b, keep_fg, 0.0 }, "copy", "clamp")
    end
end

-- One batch per Lua state. Nested draws cannot borrow the active batch.
do
    local idle
    local function create_batch()
        local rows, out = {}, {}
        local n, used = 0, 0
        local batch = {}
        local function vertex(x,y,z,r,g,b,a)
            used = used+1
            local v = rows[used]
            if not v then
                v = {x,y,z,r,g,b,a}
                if used<=16384 then rows[used]=v end
            else
                v[1],v[2],v[3],v[4],v[5],v[6],v[7] = x,y,z,r,g,b,a
            end
            return v
        end
        function batch.triangle(x0,y0,x1,y1,x2,y2,r,g,b,a)
            r,g,b=r*a,g*a,b*a
            out[n+1]=vertex(x0,y0,0,r,g,b,a)
            out[n+2]=vertex(x1,y1,0,r,g,b,a)
            out[n+3]=vertex(x2,y2,0,r,g,b,a)
            n=n+3
        end
        function batch.quad(x0,y0,z0,x1,y1,z1,x2,y2,z2,x3,y3,z3,r,g,b,a)
            r,g,b=r*a,g*a,b*a
            local v0=vertex(x0,y0,z0,r,g,b,a)
            local v2=vertex(x2,y2,z2,r,g,b,a)
            out[n+1],out[n+2],out[n+3]=v0,vertex(x1,y1,z1,r,g,b,a),v2
            out[n+4],out[n+5],out[n+6]=v0,v2,vertex(x3,y3,z3,r,g,b,a)
            n=n+6
        end
        function batch.flat_quad(x0,y0,x1,y1,x2,y2,x3,y3,r,g,b,a)
            batch.quad(x0,y0,0,x1,y1,0,x2,y2,0,x3,y3,0,r,g,b,a)
        end
        local ring={}
        for i=0,15 do
            ring[i*2]=math_cos(math_pi*i/8)
            ring[i*2+1]=math_sin(math_pi*i/8)
        end
        function batch.disc(p)
            -- Share both rings between adjacent triangles, with one pixel
            -- of premultiplied coverage at the edge.
            local a=p.a*math_min(1,2*p.d)
            local r,g,b=p.r*a,p.g*a,p.b*a
            local lo,hi=math_max(.01,p.d-.5),p.d+.5
            local center=vertex(p.x,p.y,0,r,g,b,a)
            local first,outer,prev,edge
            local step=p.d<=5 and 4 or 2
            for j=0,32,step do
                local v,t=first,outer
                if j<32 then
                    local x,y=ring[j],ring[j+1]
                    v=vertex(p.x+x*lo,p.y+y*lo,0,r,g,b,a)
                    t=vertex(p.x+x*hi,p.y+y*hi,0,0,0,0,0)
                end
                if prev then
                    out[n+1],out[n+2],out[n+3]=center,prev,v
                    out[n+4],out[n+5],out[n+6]=prev,edge,t
                    out[n+7],out[n+8],out[n+9]=prev,t,v
                    n=n+9
                else first,outer=v,t end
                prev,edge=v,t
            end
        end
        function batch.flush(host)
            if n==0 then return end
            for i=n+1,#out do out[i]=nil end
            local drawn=B.render.drawpoly(host,out,3,1.0)
            n,used=0,0
            return drawn~=false
        end
        function batch.pending() return n end
        function batch.draw(host,add)
            if n>0 then
                for i=n+1,#out do out[i]=nil end
                if add then host.setoption("blend","add") end
                B.render.drawpoly(host,out,3,1.0)
                if add then host.setoption("blend","none") end
            end
            if n>24576 then out={} end
            n,used=0,0
            idle=batch
        end
        return batch
    end

    function B.render.color_batch()
        local batch = idle or create_batch()
        idle=nil
        return batch
    end

    -- Match the field_cs slot hash and birth clock. For small planar point
    -- emitters the host can draw the complete geometry in one vertex batch.
    local function mix32(n)
        n=umul32(bxor32(n,rshift32(n,16)),0x7feb352d)
        n=umul32(bxor32(n,rshift32(n,15)),0x846ca68b)
        return bxor32(n,rshift32(n,16))
    end
    local function rnd(n) return rshift32(mix32(n),8)/16777216 end
    local function smooth(x)
        x=math_min(1,math_max(0,x))
        return x*x*(3-2*x)
    end
    local function keyColor(rgb,size)
        local r,g,b=B.srgb_to_linear(B.hex_to_rgb(rgb))
        return {r,g,b,size}
    end
    local function flatPoint(f,id,seed,first,mid,last)
        local key=mix32(bxor32(id,seed))
        local life=f.life_sec*math_max(.05,1-f.jitter_life*rnd(key+4))
        local batch=math_floor(id/f.batch)*f.batch
        local age
        if f.rate>0 then
            local cycle=f.count/f.rate
            age=f.time-batch/f.rate
            if age<0 then return end
            age=age%cycle
            life=math_min(life,cycle)
        else
            age=f.time-f.stagger*batch/f.count
        end
        if age<0 or age>=life then return end
        local u=age/life
        local alpha=f.opacity*(1-f.jitter_alpha*rnd(key+5))
        if f.fade_in>0 then alpha=alpha*smooth(u/f.fade_in) end
        if f.fade_out>0 then alpha=alpha*(1-smooth((u-1+f.fade_out)/f.fade_out)) end
        if alpha<=0 then return end
        if f.life_curve>=2 then
            if u<.5 then last=mid; u=u*2 else first=mid; u=u*2-1 end
        end
        if f.life_curve%2==1 then u=smooth(u) end
        local a=f.direction+f.spread*(rnd(key+3)-.5)
        local v=f.speed*(1+f.jitter_speed*(2*rnd(key+6)-1))
        local dt=age*f.drag
        local h=dt<.01 and age*(1-dt*(.5-dt/6)) or (1-math_exp(-dt))/f.drag
        local g=dt<.01 and age*age*(.5-dt*(1/6-dt/24)) or (age-h)/f.drag
        local travel=v*h+f.accel*g
        local x=math_cos(a)*travel+f.wind*(1+f.jitter_wind*(2*rnd(key)-1))*g
        local y=math_sin(a)*travel+f.gravity*(1+f.jitter_gravity*(2*rnd(key+1)-1))*g
        if f.turbulence>0 then
            local qx,qy=.035*f.seed,-.021*f.seed
            x=x+f.turbulence*(math_sin(qx+1.8*f.frequency*age)-math_sin(qx))
            y=y+f.turbulence*(math_sin(qy-1.4*f.frequency*age)-math_sin(qy))
        end
        local s,c=math_sin(f.vortex*age),math_cos(f.vortex*age)
        local decay=math_exp(-f.attraction*age)
        x,y=f.target_x+(f.origin_x+c*x-s*y-f.target_x)*decay,
            f.target_y+(f.origin_y+s*x+c*y-f.target_y)*decay
        local d=.5*f.size*((1-u)*first[4]+u*last[4])*(1+f.jitter_size*(2*rnd(key+7)-1))
        return {x=x,y=y,d=d,a=alpha,
            r=f.hdr_intensity*((1-u)*first[1]+u*last[1]),
            g=f.hdr_intensity*((1-u)*first[2]+u*last[2]),
            b=f.hdr_intensity*((1-u)*first[3]+u*last[3])}
    end

    local function distance(a,b)
        local dx,dy=b.x-a.x,b.y-a.y
        return math_sqrt(dx*dx+dy*dy)
    end
    local function network(batch,cells,nx,ny,f)
        local function connect(a,b,c)
            if not b then return end
            local len=distance(a,b)
            if len<.01 then return end
            if c then len=math_max(len,distance(a,c),distance(b,c)) end
            if len>=f.reach then return end
            local fade=1-smooth((len/f.reach-.6)*2.5)
            if c then
                local area=(b.x-a.x)*(c.y-a.y)-(b.y-a.y)*(c.x-a.x)
                if math_abs(area)<.1 then return end
                if area<0 then b,c=c,b end
                local al=f.face_opacity*fade*math_min(a.a,b.a,c.a)
                local spec=f.specular*.12
                batch.triangle(a.x,a.y,b.x,b.y,c.x,c.y,(a.r+b.r+c.r)/3+spec,
                    (a.g+b.g+c.g)/3+spec,(a.b+b.b+c.b)/3+spec,al)
            elseif f.edge_opacity>0 then
                local w=.5*f.edge_width/len
                local x,y=(a.y-b.y)*w,(b.x-a.x)*w
                batch.flat_quad(a.x-x,a.y-y,b.x-x,b.y-y,b.x+x,b.y+y,a.x+x,a.y+y,
                    (a.r+b.r)*.5,(a.g+b.g)*.5,(a.b+b.b)*.5,f.edge_opacity*fade*math_min(a.a,b.a))
            end
        end
        for pass=1,2 do
            if (pass==1 and f.face_opacity>0) or (pass==2 and f.edge_opacity>0) then
                for k=0,nx*ny-1 do
                    local a=cells[k]
                    if a then
                        local b=k%nx~=nx-1 and cells[k+1]
                        local c=cells[k+nx]
                        local d=k%nx~=nx-1 and cells[k+nx+1]
                        if pass==1 then
                            if d and b then connect(a,b,d) end
                            if d and c then connect(a,d,c) end
                        else
                            connect(a,b); connect(a,c); connect(a,d)
                        end
                    end
                end
            end
        end
    end

    -- A dispatch receipt only confirms execution. For an ordinary opaque-dot
    -- emitter check a few predicted centres once, using the host's pixel cache.
    -- Keep high-count, off-screen and intentionally invisible fields GPU-only.
    local emitter_routes,route_count={},0
    function B.render.emitter_route(o,f,w,h)
        if not o.getpixel or not o.pixeloption or not o.copybuffer or f.clear_bg~=1 or
            f.count>2048 or f.rate<=0 or f.points~=1 or f.source~=1 or f.sprite~=0 or
            f.opacity<.1 or f.depth~=0 or f.lens_blur~=0 or f.occlusion~=0 or
            f.reflection~=0 or f.collision_steps~=0 then return end
        local last=emitter_routes[f.sim_id]
        if last and last.w==w and last.h==h and last.seed==f.seed and last.count==f.count then
            return last
        end
        local first,mid,final=keyColor(f.col_a,1),keyColor(f.col_mid,f.middle_size),keyColor(f.col_b,f.end_size)
        local seed=mix32(f.seed)
        local samples={}
        for id=0,f.count-1,math_max(1,math_floor(f.count/48)) do
            local p=flatPoint(f,id,seed,first,mid,final)
            if p and p.d>=1.5 and p.a>.08 and math_max(p.r,p.g,p.b)*p.a>.01
               and math_abs(p.x)<w*.5-1 and math_abs(p.y)<h*.5-1 then
                samples[#samples+1]={math_floor(p.x+w*.5),math_floor(p.y+h*.5)}
                if #samples>=8 then break end
            end
        end
        if #samples<3 then return end
        local clean="cache:aul2_emitter_input"
        if o.copybuffer(clean,"object")==false then return end
        local function visible()
            o.pixeloption("get","object")
            for _,xy in ipairs(samples) do
                local r,g,b,a=o.getpixel(xy[1],xy[2],"rgb")
                if not a or (a>0 and (r>0 or g>0 or b>0)) then return true end
            end
            return false
        end
        local route={w=w,h=h,seed=f.seed,count=f.count}
        local function accept(path)
            local ok,drawn=pcall(visible)
            if ok and not drawn then
                o.copybuffer("object",clean)
                B.last_dispatch_error={module="ParticleFX",status="empty_"..path}
                return false
            end
            if route_count>=64 then emitter_routes,route_count={},0 end
            if not emitter_routes[f.sim_id] then route_count=route_count+1 end
            route.use_host=path=="batch"
            emitter_routes[f.sim_id]=route
            return true
        end
        return route,accept
    end

    function B.render.flat_particles(o,f,w,h)
        o = B.bind(o)
        if f.count>2048 or f.source~=1 or f.sprite~=0 or f.depth~=0 or f.lens_blur~=0 or
           f.occlusion~=0 or f.collision_steps~=0 or f.reflection~=0 or
           not (o.drawpoly and o.setoption and o.copybuffer) then return false end
        local first,mid,last=keyColor(f.col_a,1),keyColor(f.col_mid,f.middle_size),keyColor(f.col_b,f.end_size)
        local nx=f.cells
        local ny=f.rows>0 and f.rows or math_min(128,math_max(2,math_floor(nx*h/w+.5)))
        local seed=mix32(f.seed)
        local points,cells={},{}
        local graph=f.edge_opacity>0 or f.face_opacity>0
        for id=0,f.count-1 do
            local p=flatPoint(f,id,seed,first,mid,last)
            if p then
                if f.points~=0 and p.d>0 and math_abs(p.x)<w*.5+p.d and math_abs(p.y)<h*.5+p.d then
                    points[#points+1]=p
                end
                if graph then
                    local x,y=(p.x/w+.5)*nx,(p.y/h+.5)*ny
                    if x>=0 and x<nx and y>=0 and y<ny then
                        local k=math_floor(y)*nx+math_floor(x)
                        x,y=x%1-.5,y%1-.5
                        p.rank=math_floor(8188*(x*x+y*y)+.5)
                        if not cells[k] or cells[k].rank>p.rank then cells[k]=p end
                    end
                end
            end
        end
        local batch=B.render.color_batch()
        if graph then network(batch,cells,nx,ny,f) end
        if #points==0 and batch.pending()==0 then return false end
        local target=o.getoption and o.getoption("drawtarget") or "framebuffer"
        if target=="tempbuffer" then return false end
        local blend=o.getoption and o.getoption("blend") or "none"
        local cull=o.getoption and o.getoption("culling")
        local state=o.getoption and o.getoption("draw_state")
        local ok,done=pcall(function()
            if o.setoption("drawtarget","tempbuffer",w,h)==false then return false end
            if type(cull)=="number" then o.setoption("culling",0) end
            o.setoption("blend","none")
            if f.clear_bg==0 and o.draw()==false then return false end
            if f.blend_mode==0 then o.setoption("blend","rgba_add") end
            for _,p in ipairs(points) do
                if batch.pending()>=12000 and not batch.flush(o) then return false end
                batch.disc(p)
            end
            if not batch.flush(o) then return false end
            return o.copybuffer("object","tempbuffer")~=false
        end)
        o.setoption("blend",blend)
        if type(cull)=="number" then o.setoption("culling",cull) end
        o.setoption("drawtarget",target)
        if type(state)=="boolean" then o.setoption("draw_state",state) end
        if not ok then B.last_dispatch_error={module="ParticleFX",status="host_geometry",detail=done} end
        if ok and done then batch.draw(o,false) end -- return the drained batch to the pool
        return ok and done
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

function B.circular_layout(obj, cfg)
    obj = B.bind(obj)
    local raw_type   = _G.type
    local math_cos   = math.cos
    local math_floor = math.floor
    local math_max   = math.max
    local math_min   = math.min
    local math_pi    = math.pi
    local math_sin   = math.sin
    local math_tan   = math.tan
    local DEG2RAD    = math_pi / 180.0

    local function safe_clamp(v, lo, hi, def)
        if raw_type(v) ~= "number" or not (v >= -1e300 and v <= 1e300) then return def end
        if not (v >= lo) then return lo end
        if not (v <= hi) then return hi end
        return v
    end

    local mode   = math_floor(safe_clamp(cfg.co_mode, 0, 3, 0) + 0.5)
    local axis   = math_floor(safe_clamp(cfg.co_axis, 0, 2, 1) + 0.5)
    local face   = math_floor(safe_clamp(cfg.co_face, 0, 3, 1) + 0.5)
    local rad    = safe_clamp(cfg.co_rad, -4000.0, 4000.0, 260.0)
    local ang_d  = safe_clamp(cfg.co_ang, -3600.0, 3600.0, 0.0) + safe_clamp(cfg.co_spd, -720.0, 720.0, 0.0) * safe_clamp(obj.time, 0.0, 1e6, 0.0)
    local pitch  = safe_clamp(cfg.co_pitch, -2000.0, 2000.0, 0.0)
    local sides  = math_floor(safe_clamp(cfg.co_sides, 3, 72, 12) + 0.5)
    local rings  = math_floor(safe_clamp(cfg.co_rings, 1, 48, 8) + 0.5)
    local arc_d  = safe_clamp(cfg.co_arc, 10.0, 360.0, 360.0)
    local bend_f = safe_clamp(cfg.co_bend, 0.0, 500.0, 100.0) * 0.01
    local twist  = safe_clamp(cfg.co_twist, -720.0, 720.0, 0.0)
    local gap    = safe_clamp(cfg.co_gap, -200.0, 200.0, 0.0)
    local inward = (cfg.co_inward ~= 0)

    if mode == 0 then
        local idx = math_floor(safe_clamp(obj.index, 0, 100000, 0))
        local num = math_max(1, math_floor(safe_clamp(obj.num, 1, 100000, 1)))
        local step_a = (num > 1) and (arc_d * (idx / num)) or 0.0
        local total_a = ang_d + step_a
        local ar = total_a * DEG2RAD
        local ca, sa = math_cos(ar), math_sin(ar)
        local ax_off = pitch * (total_a / 360.0)
        local dx, dy, dz = 0.0, 0.0, 0.0
        local drx, dry, drz = 0.0, 0.0, 0.0

        if axis == 0 then
            -- Orbit in YZ plane around X axis
            dx, dy, dz = ax_off, -rad * sa, -rad * ca
            if face == 1 then drx = total_a
            elseif face == 2 then drx = total_a + 180.0
            elseif face == 3 then drx = total_a + 90.0 end
        elseif axis == 1 then
            -- Orbit in XZ plane around Y axis
            dx, dy, dz = rad * sa, ax_off, -rad * ca
            if face == 1 then dry = -total_a
            elseif face == 2 then dry = -total_a + 180.0
            elseif face == 3 then dry = -total_a + 90.0 end
        else
            -- Orbit in XY plane around Z axis
            dx, dy, dz = rad * sa, -rad * ca, ax_off
            if face == 1 then drz = total_a
            elseif face == 2 then drz = total_a + 180.0
            elseif face == 3 then drz = total_a + 90.0 end
        end

        obj.ox = safe_clamp(obj.ox, -1e5, 1e5, 0.0) + dx
        obj.oy = safe_clamp(obj.oy, -1e5, 1e5, 0.0) + dy
        obj.oz = safe_clamp(obj.oz, -1e5, 1e5, 0.0) + dz
        obj.rx = safe_clamp(obj.rx, -1e5, 1e5, 0.0) + drx
        obj.ry = safe_clamp(obj.ry, -1e5, 1e5, 0.0) + dry
        obj.rz = safe_clamp(obj.rz, -1e5, 1e5, 0.0) + drz
        return
    end

    local w, h = obj.getpixel()
    if raw_type(w) ~= "number" or raw_type(h) ~= "number" or not (w >= 1 and w <= 8192 and h >= 1 and h <= 8192) then return end

    if B.render.quads(obj,8,{axis=axis,rad=rad,angle=ang_d,sides=sides,rings=rings,
        arc=arc_d,bend=bend_f,twist=twist,gap=gap,inward=inward and 1 or 0},w,h,mode) then return end

    local function orient_axis(vx, vy, vz)
        if axis == 0 then return vy, -vx, vz
        elseif axis == 2 then return vx, vz, -vy end
        return vx, vy, vz
    end

    local verts, vn = {}, 0
    local function push_q(x0, y0, z0, u0, v0, x1, y1, z1, u1, v1, x2, y2, z2, u2, v2, x3, y3, z3, u3, v3)
        local ax0, ay0, az0 = orient_axis(x0, y0, z0)
        local ax1, ay1, az1 = orient_axis(x1, y1, z1)
        local ax2, ay2, az2 = orient_axis(x2, y2, z2)
        local ax3, ay3, az3 = orient_axis(x3, y3, z3)
        if inward then
            verts[vn + 1] = { ax3, ay3, az3, 1.0 - u3, v3 }
            verts[vn + 2] = { ax2, ay2, az2, 1.0 - u2, v2 }
            verts[vn + 3] = { ax1, ay1, az1, 1.0 - u1, v1 }
            verts[vn + 4] = { ax0, ay0, az0, 1.0 - u0, v0 }
        else
            verts[vn + 1] = { ax0, ay0, az0, u0, v0 }
            verts[vn + 2] = { ax1, ay1, az1, u1, v1 }
            verts[vn + 3] = { ax2, ay2, az2, u2, v2 }
            verts[vn + 4] = { ax3, ay3, az3, u3, v3 }
        end
        vn = vn + 4
    end

    if mode == 1 then
        -- Polygonal prism UV mapping (flat panel segments)
        local seg_w = w / sides
        local seg_h = h / rings
        local half_sw, half_sh = seg_w * 0.5, seg_h * 0.5
        local tan_p = math_tan(math_pi / sides)
        local r_base = (tan_p > 1e-4) and (half_sw / tan_p) or (w / 6.2831853)
        local r_eff = math_max(4.0, r_base + (rad - 260.0))
        local total_h = h + (rings - 1) * gap
        local du, dv = 1.0 / sides, 1.0 / rings
        for ri = 0, rings - 1 do
            local cy = -total_h * 0.5 + half_sh + ri * (seg_h + gap)
            local y0, y1 = cy - half_sh, cy + half_sh
            local tw_r = twist * ((ri / math_max(1, rings - 1)) - 0.5)
            local v0, v1 = ri * dv, (ri + 1) * dv
            for si = 0, sides - 1 do
                local a = (ang_d + tw_r + (si + 0.5) * (arc_d / sides)) * DEG2RAD
                local sA, cA = math_sin(a), math_cos(a)
                local cx, cz = r_eff * sA, -r_eff * cA
                local tx, tz = half_sw * cA, half_sw * sA
                local u0, u1 = si * du, (si + 1) * du
                push_q(cx - tx, y0, cz - tz, u0, v0, cx + tx, y0, cz + tz, u1, v0,
                       cx + tx, y1, cz + tz, u1, v1, cx - tx, y1, cz - tz, u0, v1)
            end
        end
    elseif mode == 2 then
        -- Smooth curved cylinder UV mapping with continuous flat->cylinder bend (0..500%)
        local R = math_max(8.0, rad)
        local hh = h * 0.5
        local arc_r = arc_d * DEG2RAD
        local ca_g, sa_g = math_cos(ang_d * DEG2RAD), math_sin(ang_d * DEG2RAD)
        local function cyl_pt(u, y_v, tw)
            local lx, lz
            if bend_f <= 1e-4 then
                lx = (u - 0.5) * (R * arc_r) + tw * R
                lz = -R
            else
                local rb = math_max(4.0, R / bend_f)
                local a = (u - 0.5) * (arc_r * bend_f) + tw
                lx = rb * math_sin(a)
                lz = -rb * math_cos(a) + (rb - R)
            end
            return lx * ca_g - lz * sa_g, y_v, lx * sa_g + lz * ca_g
        end
        for ri = 0, rings - 1 do
            local v0, v1 = ri / rings, (ri + 1) / rings
            local y0, y1 = -hh + v0 * h, -hh + v1 * h
            local tw0 = (v0 - 0.5) * twist * DEG2RAD
            local tw1 = (v1 - 0.5) * twist * DEG2RAD
            for si = 0, sides - 1 do
                local u0, u1 = si / sides, (si + 1) / sides
                local x00, y00, z00 = cyl_pt(u0, y0, tw0)
                local x10, y10, z10 = cyl_pt(u1, y0, tw0)
                local x11, y11, z11 = cyl_pt(u1, y1, tw1)
                local x01, y01, z01 = cyl_pt(u0, y1, tw1)
                push_q(x00, y00, z00, u0, v0, x10, y10, z10, u1, v0,
                       x11, y11, z11, u1, v1, x01, y01, z01, u0, v1)
            end
        end
    else
        -- Smooth spherical patch UV mapping with continuous flat->sphere bend (0..500%)
        local R = math_max(8.0, rad)
        local lon_r = arc_d * DEG2RAD
        local lat_r = math_min(math_pi, math_max(0.1, (arc_d / 360.0) * math_pi))
        local ca_g, sa_g = math_cos(ang_d * DEG2RAD), math_sin(ang_d * DEG2RAD)
        local function sph_pt(u, v)
            local lx, ly, lz
            if bend_f <= 1e-4 then
                lx = (u - 0.5) * (R * lon_r)
                ly = (v - 0.5) * (R * lat_r)
                lz = -R
            else
                local rb = math_max(4.0, R / bend_f)
                local th = (u - 0.5) * (lon_r * bend_f)
                local ph = math_max(-math_pi * 0.5, math_min(math_pi * 0.5, (v - 0.5) * (lat_r * bend_f)))
                local cp, sp = math_cos(ph), math_sin(ph)
                lx = rb * cp * math_sin(th)
                ly = rb * sp
                lz = -rb * cp * math_cos(th) + (rb - R)
            end
            return lx * ca_g - lz * sa_g, ly, lx * sa_g + lz * ca_g
        end
        for ri = 0, rings - 1 do
            local v0, v1 = ri / rings, (ri + 1) / rings
            for si = 0, sides - 1 do
                local u0, u1 = si / sides, (si + 1) / sides
                local x00, y00, z00 = sph_pt(u0, v0)
                local x10, y10, z10 = sph_pt(u1, v0)
                local x11, y11, z11 = sph_pt(u1, v1)
                local x01, y01, z01 = sph_pt(u0, v1)
                push_q(x00, y00, z00, u0, v0, x10, y10, z10, u1, v0,
                       x11, y11, z11, u1, v1, x01, y01, z01, u0, v1)
            end
        end
    end
    if vn >= 4 then obj.drawpoly(verts, 4, 1.0) end
end

function B.kinetic_shapes(obj, cfg)
    local raw_type   = _G.type
    local math_abs   = math.abs
    local math_cos   = math.cos
    local math_floor = math.floor
    local math_max   = math.max
    local math_min   = math.min
    local math_pi    = math.pi
    local math_sin   = math.sin
    local math_sqrt  = math.sqrt
    local table_sort = table.sort
    local TWO_PI     = 2.0 * math_pi
    local DEG2RAD    = math_pi / 180.0

    local function safe_clamp(v, lo, hi, def)
        if raw_type(v) ~= "number" or not (v >= -1e300 and v <= 1e300) then return def end
        if not (v >= lo) then return lo end
        if not (v <= hi) then return hi end
        return v
    end
    local function hex_rgb01(col)
        local c = math_floor(safe_clamp(tonumber(col), 0, 16777215, 0))
        return (math_floor(c / 65536) % 256) / 255.0, (math_floor(c / 256) % 256) / 255.0, (c % 256) / 255.0
    end

    local w     = math_floor(safe_clamp(cfg.kn_w, 64, 4096, 1280) + 0.5)
    local h     = math_floor(safe_clamp(cfg.kn_h, 64, 4096, 720) + 0.5)
    local mode  = math_floor(safe_clamp(cfg.kn_mode, 0, 3, 0) + 0.5)
    local sz    = safe_clamp(cfg.kn_sz, 12, 600, 90)
    local N     = math_floor(safe_clamp(cfg.kn_sides, 3, 16, 5) + 0.5)
    local thick = safe_clamp(cfg.kn_thick, 8, 400, 72)
    local spd   = safe_clamp(cfg.kn_spd, -500, 500, 140)
    local slope = safe_clamp(cfg.kn_slope, -60, 60, 0) * DEG2RAD
    local grav  = safe_clamp(cfg.kn_grav, 100, 4000, 1400)
    local rest  = safe_clamp(cfg.kn_rest, 10, 98, 82) * 0.01
    local trail = math_floor(safe_clamp(cfg.kn_trail, 0, 48, 16) + 0.5)
    local lw_f  = safe_clamp(cfg.kn_lw, 0, 100, 0) * 0.01
    local sd    = math_floor(safe_clamp(cfg.kn_seed, 1, 9999, 2026) + 0.5)
    local sd_u1 = (math_sin(sd * 127.1 + 31.7) * 43758.5453123) % 1.0
    local sd_u2 = (math_sin(sd * 311.7 + 73.3) * 43758.5453123) % 1.0
    local t     = safe_clamp(cfg.motion_time or obj.time, 0, 1e6, 0)
    local c1r, c1g, c1b = hex_rgb01(cfg.kn_c1)
    local c2r, c2g, c2b = hex_rgb01(cfg.kn_c2)

    obj.setoption("drawtarget", "tempbuffer", w, h)
    obj.clearbuffer("tempbuffer", w, h)
    local batch = B.render.color_batch()
    local push_tri = batch.triangle
    local function push_seg(x0, y0, x1, y1, hw, r, g, b, a)
        local dx, dy = x1 - x0, y1 - y0
        local l = math_sqrt(dx*dx + dy*dy)
        if l < 1e-4 then return end
        local nx, ny = (-dy/l)*hw, (dx/l)*hw
        push_tri(x0+nx, y0+ny, x1+nx, y1+ny, x1-nx, y1-ny, r, g, b, a)
        push_tri(x0+nx, y0+ny, x1-nx, y1-ny, x0-nx, y0-ny, r, g, b, a)
    end

    local function rolling_center_and_angle(R, sides, step_pos)
        local half_sec = math_pi / sides
        local edge_l = 2.0 * R * math_sin(half_sec)
        local apothem = R * math_cos(half_sec)
        local step_i = math_floor(step_pos)
        local frac_s = step_pos - step_i
        local piv_x = (step_i + 0.5) * edge_l
        local rot_step = frac_s * (TWO_PI / sides)
        local cx_rel = -edge_l * 0.5
        local cy_rel = -apothem
        local ca, sa = math_cos(rot_step), math_sin(rot_step)
        local cx = piv_x + cx_rel * ca - cy_rel * sa
        local cy = cx_rel * sa + cy_rel * ca
        local total_rot = step_pos * (TWO_PI / sides)
        return cx, cy, total_rot, edge_l
    end

    if mode == 0 or mode == 1 then
        local R = sz
        local half_sec = math_pi / N
        local edge_l = 2.0 * R * math_sin(half_sec)
        local span_w = w * 0.84
        local dist = (spd * t + sd_u1 * edge_l * 4.0) % math_max(span_w, edge_l)
        local step_pos = (dist - span_w * 0.5) / math_max(edge_l, 1.0)
        local cx0, cy0, total_rot = rolling_center_and_angle(R, N, step_pos)
        local ground_y = h * 0.24
        local cs, ss = math_cos(slope), math_sin(slope)
        local function to_world(lx, ly)
            return lx * cs - ly * ss, ground_y + lx * ss + ly * cs
        end
        local gx0, gy0 = to_world(-w * 0.52, 0)
        local gx1, gy1 = to_world( w * 0.52, 0)
        push_seg(gx0, gy0, gx1, gy1, 2.0, c2r, c2g, c2b, 0.55)

        local base_ang = math_pi * 0.5 + half_sec
        if mode == 0 then
            local pts = {}
            for k = 0, N - 1 do
                local a = base_ang + total_rot + (k / N) * TWO_PI
                local wx, wy = to_world(cx0 + math_cos(a) * R, cy0 + math_sin(a) * R)
                pts[k + 1] = { wx, wy }
            end
            local wcx, wcy = to_world(cx0, cy0)
            if lw_f < 0.02 then
                for k = 1, N do
                    local p0, p1 = pts[k], pts[(k % N) + 1]
                    local sh = 0.78 + 0.25 * (k / N)
                    push_tri(wcx, wcy, p0[1], p0[2], p1[1], p1[2], c1r*sh, c1g*sh, c1b*sh, 0.96)
                end
            else
                local hw = math_max(2.0, R * lw_f * 0.25)
                for k = 1, N do
                    local p0, p1 = pts[k], pts[(k % N) + 1]
                    push_seg(p0[1], p0[2], p1[1], p1[2], hw, c1r, c1g, c1b, 0.98)
                end
            end
            push_seg(wcx, wcy, pts[1][1], pts[1][2], 2.5, c2r, c2g, c2b, 0.95)
        else
            local focal = math_max(w, h) * 1.15
            local cam_z = focal * 1.1
            local pitch, yaw = 0.32, 0.36
            local cp, sp = math_cos(pitch), math_sin(pitch)
            local cy_a, sy_a = math_cos(yaw), math_sin(yaw)
            local function proj3(x, y, z)
                local x1 = x * cy_a - z * sy_a
                local z1 = x * sy_a + z * cy_a
                local y2 = y * cp - z1 * sp
                local z2 = y * sp + z1 * cp
                local sc = focal / math_max(cam_z + z2, 120.0)
                return x1 * sc, y2 * sc, z2
            end
            local hz = thick * 0.5
            local f_pts, b_pts = {}, {}
            for k = 0, N - 1 do
                local a = base_ang + total_rot + (k / N) * TWO_PI
                local wx, wy = to_world(cx0 + math_cos(a) * R, cy0 + math_sin(a) * R)
                f_pts[k + 1] = { proj3(wx, wy, -hz) }
                b_pts[k + 1] = { proj3(wx, wy,  hz) }
            end
            local wcx, wcy = to_world(cx0, cy0)
            local fcx, fcy, fcz = proj3(wcx, wcy, -hz)
            local bcx, bcy, bcz = proj3(wcx, wcy,  hz)
            local faces = {}
            for k = 1, N do
                local kn = (k % N) + 1
                local f0, f1, b0, b1 = f_pts[k], f_pts[kn], b_pts[k], b_pts[kn]
                local sh_side = 0.55 + 0.42 * math_abs(math_cos((k / N) * TWO_PI + total_rot))
                faces[#faces+1] = { z = 0.25*(f0[3]+f1[3]+b1[3]+b0[3]), q = { f0[1],f0[2], f1[1],f1[2], b1[1],b1[2], b0[1],b0[2] }, r=c2r*sh_side, g=c2g*sh_side, b=c2b*sh_side }
                faces[#faces+1] = { z = (fcz+f0[3]+f1[3])/3.0, tri = { fcx,fcy, f0[1],f0[2], f1[1],f1[2] }, r=c1r*1.05, g=c1g*1.05, b=c1b*1.05 }
                faces[#faces+1] = { z = (bcz+b0[3]+b1[3])/3.0, tri = { bcx,bcy, b1[1],b1[2], b0[1],b0[2] }, r=c1r*0.65, g=c1g*0.65, b=c1b*0.65 }
            end
            table_sort(faces, function(a, b) return a.z > b.z end)
            for i = 1, #faces do
                local fc = faces[i]
                if fc.tri then
                    local tr = fc.tri
                    push_tri(tr[1], tr[2], tr[3], tr[4], tr[5], tr[6], fc.r, fc.g, fc.b, 0.96)
                else
                    local q = fc.q
                    push_tri(q[1],q[2], q[3],q[4], q[5],q[6], fc.r, fc.g, fc.b, 0.96)
                    push_tri(q[1],q[2], q[5],q[6], q[7],q[8], fc.r, fc.g, fc.b, 0.96)
                end
            end
        end
    elseif mode == 2 then
        local bw, bh = w * 0.40, h * 0.36
        local R = math_min(sz * 0.5, math_min(bw, bh) * 0.45)
        local sub_dt = 1.0 / 120.0
        local steps = math_min(math_floor(t / sub_dt + 0.5), 4800)
        local px, py = -bw * (0.45 + 0.35 * sd_u1), -bh * (0.35 + 0.40 * sd_u2)
        local vx, vy = spd * (2.0 + 0.8 * sd_u1), -120.0 - 160.0 * sd_u2
        local sq_x, sq_y = 1.0, 1.0
        local hist = {}
        for st = 1, steps do
            vy = vy + grav * sub_dt
            px = px + vx * sub_dt
            py = py + vy * sub_dt
            sq_x = sq_x + (1.0 - sq_x) * 0.14
            sq_y = sq_y + (1.0 - sq_y) * 0.14
            if py + R > bh then
                py = bh - R
                if math_abs(vy) > 45.0 then
                    local imp = math_min(0.42, math_abs(vy) / 2200.0)
                    sq_x, sq_y = 1.0 + imp, 1.0 / (1.0 + imp)
                    vy = -vy * rest
                    vx = vx * 0.97
                else
                    vy = 0.0
                end
            elseif py - R < -bh then
                py = -bh + R; vy = -vy * rest
            end
            if px + R > bw then
                px = bw - R; vx = -vx * rest; sq_x, sq_y = 0.78, 1.28
            elseif px - R < -bw then
                px = -bw + R; vx = -vx * rest; sq_x, sq_y = 0.78, 1.28
            end
            if trail > 0 and st > steps - trail * 4 and (st % 4 == 0) then
                hist[#hist + 1] = { px, py }
            end
        end
        push_seg(-bw, bh, bw, bh, 2.0, c2r, c2g, c2b, 0.5)
        for hi = 1, #hist do
            local u = hi / math_max(#hist, 1)
            local tr = R * (0.25 + 0.55 * u)
            local al = u * u * 0.45
            for s = 0, 11 do
                local a0, a1 = (s/12)*TWO_PI, ((s+1)/12)*TWO_PI
                push_tri(hist[hi][1], hist[hi][2], hist[hi][1]+math_cos(a0)*tr, hist[hi][2]+math_sin(a0)*tr, hist[hi][1]+math_cos(a1)*tr, hist[hi][2]+math_sin(a1)*tr, c2r, c2g, c2b, al)
            end
        end
        local rx, ry = R * sq_x, R * sq_y
        for s = 0, 27 do
            local a0, a1 = (s/28)*TWO_PI, ((s+1)/28)*TWO_PI
            local sh = 0.72 + 0.32 * math_cos(a0 + 0.8)
            push_tri(px, py, px + math_cos(a0)*rx, py + math_sin(a0)*ry, px + math_cos(a1)*rx, py + math_sin(a1)*ry, c1r*sh, c1g*sh, c1b*sh, 0.98)
        end
    else
        local segs = 48
        local body_len = math_max(120.0, sz * 4.2)
        local base_h = math_max(12.0, thick * 0.55)
        local phase = t * (spd * 0.045) + sd_u1 * TWO_PI
        local crawl_x = ((spd * 0.45 * t + sd_u2 * w + w * 0.5) % w) - w * 0.5
        local prev_tx, prev_ty, prev_bx, prev_by = nil, nil, nil, nil
        for i = 0, segs do
            local u = i / segs
            local pinch = 1.0 + 0.14 * math_sin(phase - u * TWO_PI * 1.5)
            local lx = crawl_x + (u - 0.5) * body_len * pinch
            local taper = math_sin(u * math_pi)
            local wave = math_max(0.0, math_sin(u * TWO_PI * 1.5 - phase)) * base_h * 0.85 * taper
            local hh = base_h * (0.20 + 0.85 * taper)
            local top_y = -wave - hh
            local bot_y = -wave * 0.55 + hh * 0.25
            if prev_tx ~= nil then
                local cr = c1r + (c2r - c1r) * u
                local cg = c1g + (c2g - c1g) * u
                local cb = c1b + (c2b - c1b) * u
                push_tri(prev_tx, prev_ty, lx, top_y, lx, bot_y, cr, cg, cb, 0.96)
                push_tri(prev_tx, prev_ty, lx, bot_y, prev_bx, prev_by, cr*0.82, cg*0.82, cb*0.82, 0.96)
            end
            prev_tx, prev_ty, prev_bx, prev_by = lx, top_y, lx, bot_y
        end
    end

    batch.draw(obj,false)
    obj.copybuffer("object", "tempbuffer")
    obj.setoption("drawtarget", "framebuffer")
end

function B.sequential_shapes(obj, cfg)
    local raw_type   = _G.type
    local math_abs   = math.abs
    local math_cos   = math.cos
    local math_floor = math.floor
    local math_max   = math.max
    local math_min   = math.min
    local math_pi    = math.pi
    local math_sin   = math.sin
    local math_sqrt  = math.sqrt
    local TWO_PI     = 2.0 * math_pi
    local DEG2RAD    = math_pi / 180.0

    local function safe_clamp(v, lo, hi, def)
        if raw_type(v) ~= "number" or not (v >= -1e300 and v <= 1e300) then return def end
        if not (v >= lo) then return lo end
        if not (v <= hi) then return hi end
        return v
    end
    local function hex_rgb01(col)
        local c = math_floor(safe_clamp(tonumber(col), 0, 16777215, 0))
        return (math_floor(c / 65536) % 256) / 255.0, (math_floor(c / 256) % 256) / 255.0, (c % 256) / 255.0
    end
    local function hash01(k, sd)
        local s = math_sin(k * 127.1 + sd * 311.7) * 43758.5453123
        return s - math_floor(s)
    end
    local function ease_out_back(u)
        if u <= 0.0 then return 0.0 elseif u >= 1.0 then return 1.0 end
        local x = u - 1.0
        return 1.0 + 2.4 * x * x * x + 1.4 * x * x
    end

    local w     = math_floor(safe_clamp(cfg.sq_w, 64, 4096, 1280) + 0.5)
    local h     = math_floor(safe_clamp(cfg.sq_h, 64, 4096, 720) + 0.5)
    local mode  = math_floor(safe_clamp(cfg.sq_mode, 0, 3, 0) + 0.5)
    local order = math_floor(safe_clamp(cfg.sq_order, 0, 3, 0) + 0.5)
    local prog  = safe_clamp(cfg.sq_prog, 0, 100, 85) * 0.01
    local rows  = math_floor(safe_clamp(cfg.sq_rows, 1, 16, 4) + 0.5)
    local cols  = math_floor(safe_clamp(cfg.sq_cols, 1, 32, 8) + 0.5)
    local bw    = safe_clamp(cfg.sq_bw, 8, 400, 56)
    local bh    = safe_clamp(cfg.sq_bh, 8, 400, 56)
    local gap   = safe_clamp(cfg.sq_gap, 0, 200, 18)
    local ang   = safe_clamp(cfg.sq_ang, -360, 360, 0) * DEG2RAD
    local delay = safe_clamp(cfg.sq_delay, 0, 90, 45) * 0.01
    local lw_f  = safe_clamp(cfg.sq_lw, 0, 100, 0) * 0.01
    local sd    = math_floor(safe_clamp(cfg.sq_seed, 1, 9999, 2026) + 0.5)
    local t     = safe_clamp(cfg.motion_time or obj.time, 0, 1e6, 0)
    local c1r, c1g, c1b = hex_rgb01(cfg.sq_c1)
    local c2r, c2g, c2b = hex_rgb01(cfg.sq_c2)

    local function item_prog(idx, total)
        local u = (total > 1) and ((idx - 1) / (total - 1)) or 0.0
        if order == 1 then u = 1.0 - u
        elseif order == 2 then u = math_abs(u * 2.0 - 1.0)
        elseif order == 3 then u = hash01(idx, sd) end
        local win = math_max(0.08, 1.0 - delay)
        local p = (prog - u * delay) / win
        if p < 0.0 then p = 0.0 elseif p > 1.0 then p = 1.0 end
        return p
    end

    obj.setoption("drawtarget", "tempbuffer", w, h)
    obj.clearbuffer("tempbuffer", w, h)
    local batch = B.render.color_batch()
    local push_tri = batch.triangle
    local function push_poly(cx, cy, rx, ry, sides, rot0, hollow_f, r, g, b, a)
        if rx <= 0.3 or ry <= 0.3 or a <= 0.01 then return end
        if hollow_f < 0.02 then
            for s = 0, sides - 1 do
                local a0, a1 = rot0 + (s/sides)*TWO_PI, rot0 + ((s+1)/sides)*TWO_PI
                push_tri(cx, cy, cx+math_cos(a0)*rx, cy+math_sin(a0)*ry, cx+math_cos(a1)*rx, cy+math_sin(a1)*ry, r, g, b, a)
            end
        else
            local ri_f = math_max(0.05, 1.0 - hollow_f)
            for s = 0, sides - 1 do
                local a0, a1 = rot0 + (s/sides)*TWO_PI, rot0 + ((s+1)/sides)*TWO_PI
                local c0, s0, c1, s1 = math_cos(a0), math_sin(a0), math_cos(a1), math_sin(a1)
                local x0, y0 = cx + c0*rx, cy + s0*ry
                local x1, y1 = cx + c1*rx, cy + s1*ry
                local ix0, iy0 = cx + c0*rx*ri_f, cy + s0*ry*ri_f
                local ix1, iy1 = cx + c1*rx*ri_f, cy + s1*ry*ri_f
                push_tri(ix0, iy0, x0, y0, x1, y1, r, g, b, a)
                push_tri(ix0, iy0, x1, y1, ix1, iy1, r, g, b, a)
            end
        end
    end

    if mode == 0 then
        local total = rows * cols
        local step_x, step_y = bw + gap, bh + gap
        local x0 = -(cols - 1) * step_x * 0.5
        local y0 = -(rows - 1) * step_y * 0.5
        local idx = 0
        for r = 0, rows - 1 do
            for c = 0, cols - 1 do
                idx = idx + 1
                local p = item_prog(idx, total)
                if p > 1e-4 then
                    local sc = math_max(0.0, (cfg.custom_ease and p or ease_out_back(p)))
                    local u = (total > 1) and ((idx - 1) / (total - 1)) or 0.0
                    local cr, cg, cb = c1r + (c2r - c1r) * u, c1g + (c2g - c1g) * u, c1b + (c2b - c1b) * u
                    push_poly(x0 + c * step_x, y0 + r * step_y, bw * 0.5 * sc, bh * 0.5 * sc, 4, ang + math_pi * 0.25, lw_f, cr, cg, cb, math_min(1.0, p * 2.2))
                end
            end
        end
    elseif mode == 1 then
        local n_bars = cols
        local step_x = bw + gap
        local start_x = -(n_bars - 1) * step_x * 0.5
        local ca, sa = math_cos(ang), math_sin(ang)
        local function rot(x, y) return x * ca - y * sa, x * sa + y * ca end
        local bar_h_full = bh * math_max(2.0, rows)
        for i = 1, n_bars do
            local p = item_prog(i, n_bars)
            if p > 1e-4 then
                local ep = cfg.custom_ease and p or 1.0 - (1.0 - p) * (1.0 - p) * (1.0 - p)
                local u = (n_bars > 1) and ((i - 1) / (n_bars - 1)) or 0.0
                local cr, cg, cb = c1r + (c2r - c1r) * u, c1g + (c2g - c1g) * u, c1b + (c2b - c1b) * u
                local cx = start_x + (i - 1) * step_x
                local hw = bw * 0.5
                local y_bot = bar_h_full * 0.5
                local y_top = y_bot - bar_h_full * ep
                local ax, ay = rot(cx - hw, y_top); local bx, by = rot(cx + hw, y_top)
                local cxp, cyp = rot(cx + hw, y_bot); local dx, dy = rot(cx - hw, y_bot)
                push_tri(ax, ay, bx, by, cxp, cyp, cr, cg, cb, 0.96)
                push_tri(ax, ay, cxp, cyp, dx, dy, cr, cg, cb, 0.96)
            end
        end
    elseif mode == 2 then
        local blades = math_max(3, cols)
        local inner_r = math_max(12.0, gap * 1.4)
        local outer_r = inner_r + bh * 2.6
        local rot_all = ang + t * 1.35
        for i = 1, blades do
            local p = item_prog(i, blades)
            if p > 1e-4 then
                local ep = (cfg.custom_ease and p or ease_out_back(p))
                local u = (i - 1) / blades
                local cr, cg, cb = c1r + (c2r - c1r) * u, c1g + (c2g - c1g) * u, c1b + (c2b - c1b) * u
                local a0 = rot_all + u * TWO_PI
                local span_a = (TWO_PI / blades) * 0.52 * math_min(1.0, ep)
                local r_o = inner_r + (outer_r - inner_r) * math_min(1.15, ep)
                local twist_a = 0.28 + (bw * 0.004)
                local p0x, p0y = math_cos(a0) * inner_r, math_sin(a0) * inner_r
                local p1x, p1y = math_cos(a0 + span_a) * inner_r, math_sin(a0 + span_a) * inner_r
                local p2x, p2y = math_cos(a0 + span_a + twist_a) * r_o, math_sin(a0 + span_a + twist_a) * r_o
                local p3x, p3y = math_cos(a0 + twist_a * 0.45) * r_o, math_sin(a0 + twist_a * 0.45) * r_o
                push_tri(p0x, p0y, p1x, p1y, p2x, p2y, cr, cg, cb, 0.95)
                push_tri(p0x, p0y, p2x, p2y, p3x, p3y, cr * 0.85, cg * 0.85, cb * 0.85, 0.95)
            end
        end
    else
        local rings = math_max(1, math_min(7, rows))
        local hex_r = math_max(10.0, bw * 0.6)
        local pitch = hex_r * 1.7320508 + gap
        local cells = {}
        for q = -rings, rings do
            for r = -rings, rings do
                local s = -q - r
                local dist = math_max(math_abs(q), math_max(math_abs(r), math_abs(s)))
                if dist <= rings then
                    cells[#cells + 1] = {
                        px = pitch * (q + r * 0.5),
                        py = pitch * (r * 0.8660254),
                        ring = dist
                    }
                end
            end
        end
        local total = #cells
        for i = 1, total do
            local c = cells[i]
            local p = item_prog(i, total)
            if p > 1e-4 then
                local sc = math_max(0.0, (cfg.custom_ease and p or ease_out_back(p)))
                local u = c.ring / math_max(rings, 1)
                local cr, cg, cb = c1r + (c2r - c1r) * u, c1g + (c2g - c1g) * u, c1b + (c2b - c1b) * u
                push_poly(c.px, c.py, hex_r * sc, hex_r * sc, 6, ang + math_pi / 6.0, lw_f, cr, cg, cb, math_min(1.0, p * 2.0))
            end
        end
    end

    batch.draw(obj,false)
    obj.copybuffer("object", "tempbuffer")
    obj.setoption("drawtarget", "framebuffer")
end

local function split_context(o)
    local info = B.bus.raw().split_pieces
    if info and info.id == o.id and info.layer == o.layer and info.num == o.num
        and info:matches(o) then return info end
end

function B.split_delay_disabled(o)
    local info = split_context(o)
    return info and info.isolate
end

do
    local shuffle
    local function shuffled(i,n,seed)
        if not shuffle or n~=shuffle.n or seed~=shuffle.seed then
            local r = {n=n,seed=seed}
            local state = (seed+1)*48271 % 2147483647
            for k=1,n do
                state = (state*48271) % 2147483647
                local j = math.floor(state*k/2147483647)+1
                r[k],r[j] = r[j],k-1
                if k==j then r[k]=k-1 end
            end
            shuffle = r
        end
        return (shuffle[i+1] or 0)/(n-1)
    end

    local function coordinate(ord,x,y)
        if ord==6 then return x elseif ord==7 then return y
        elseif ord==8 then return math.abs(x) elseif ord==9 then return math.abs(y)
        elseif ord==10 then return math.sqrt(x*x+y*y)
        elseif ord==11 then return x+y end
        return 0
    end

    function B.piece_order(o,ord,i,n,seed)
        if n<=1 then return 0 end
        if ord==12 then return shuffled(i,n,seed) end
        if ord==13 then return 0 end
        local info=split_context(o)
        if info and info.points[i+1] then
            local ranks=info[ord]
            if not ranks then
                ranks={}
                local lo,hi=math.huge,-math.huge
                for j,p in ipairs(info.points) do
                    local v=coordinate(ord,p[1],p[2])
                    ranks[j]=v
                    lo,hi=math.min(lo,v),math.max(hi,v)
                end
                for j,v in ipairs(ranks) do ranks[j]=(v-lo)/math.max(1e-6,hi-lo) end
                info[ord]=ranks
            end
            return ranks[i+1]
        end
        local x=((o.ox or 0)-(o.cx or 0))/math.max(1,(o.screen_w or 1)*.5)
        local y=((o.oy or 0)-(o.cy or 0))/math.max(1,(o.screen_h or 1)*.5)
        local v=coordinate(ord,x,y)
        if ord==6 or ord==7 then v=.5+.5*v elseif ord==11 then v=.5+.25*v end
        return math.max(0,math.min(1,v))
    end
end

function B.individual_delay(obj, cfg)
    if B.split_delay_disabled(obj) then return end
    local raw_type   = _G.type
    local math_abs   = math.abs
    local math_cos   = math.cos
    local math_exp   = math.exp
    local math_floor = math.floor
    local math_max   = math.max
    local math_min   = math.min
    local math_sin   = math.sin
    local math_sqrt  = math.sqrt
    local math_pi    = math.pi
    local DEG2RAD    = math.pi / 180.0

    local function safe_clamp(v, lo, hi, def)
        if raw_type(v) ~= "number" or not (v >= -1e300 and v <= 1e300) then return def end
        if not (v >= lo) then return lo end
        if not (v <= hi) then return hi end
        return v
    end

    local function quat_from_euler_deg(rx, ry, rz)
        local hx, hy, hz = rx * DEG2RAD * 0.5, ry * DEG2RAD * 0.5, rz * DEG2RAD * 0.5
        local cx, sx = math_cos(hx), math_sin(hx)
        local cy, sy = math_cos(hy), math_sin(hy)
        local cz, sz = math_cos(hz), math_sin(hz)
        return cx * cy * cz - sx * sy * sz, cx * sy * sz + sx * cy * cz,
               cx * sy * cz - sx * cy * sz, cx * cy * sz + sx * sy * cz
    end

    local function quat_rot(qw, qx, qy, qz, vx, vy, vz)
        local tx = 2.0 * (qy * vz - qz * vy)
        local ty = 2.0 * (qz * vx - qx * vz)
        local tz = 2.0 * (qx * vy - qy * vx)
        return vx + qw * tx + (qy * tz - qz * ty),
               vy + qw * ty + (qz * tx - qx * tz),
               vz + qw * tz + (qx * ty - qy * tx)
    end

    local function sample_kin_frame(kin, f_q)
        if raw_type(kin) ~= "table" or raw_type(kin.history) ~= "table" then return nil end
        local hist = kin.history
        local f0 = math_floor(f_q)
        local f1 = f0 + 1
        local frac = f_q - f0
        local s0, s1 = hist[f0], hist[f1]
        if s0 and s1 then
            return {
                x = s0.x + (s1.x - s0.x) * frac, y = s0.y + (s1.y - s0.y) * frac, z = s0.z + (s1.z - s0.z) * frac,
                rx = s0.rx + (s1.rx - s0.rx) * frac, ry = s0.ry + (s1.ry - s0.ry) * frac, rz = s0.rz + (s1.rz - s0.rz) * frac,
                zoom = s0.zoom + (s1.zoom - s0.zoom) * frac, alpha = s0.alpha + (s1.alpha - s0.alpha) * frac
            }
        end
        if s0 then return s0 end
        if s1 then return s1 end
        local best_s, best_d = nil, math.huge
        for fk, sv in pairs(hist) do
            local d = math_abs(fk - f_q)
            if d < best_d then best_d = d; best_s = sv end
        end
        return best_s or kin.latest
    end

    local function safe_gv(name, t_sec, fallback)
        if raw_type(obj.getvalue) == "function" then
            local ok, v = pcall(obj.getvalue, name, t_sec)
            if ok and raw_type(v) == "number" and v >= -1e300 and v <= 1e300 then return v end
        end
        return fallback
    end

    local function h01(i, salt, sd)
        local x = math_sin(i * 127.1 + salt * 311.7 + sd * 74.7) * 43758.5453123
        return x - math_floor(x)
    end

    local idx = math_floor(safe_clamp(obj.index, 0, 100000, 0))
    local num = math_max(1, math_floor(safe_clamp(obj.num, 1, 100000, 1)))
    local total_t = math_max(1e-4, safe_clamp(obj.totaltime, 1e-4, 1e6, 1.0))
    local fps = safe_clamp(obj.framerate, 1.0, 240.0, 60.0)
    local t_now = safe_clamp(obj.time, 0.0, total_t, safe_clamp(obj.frame, 0, 1e7, 0) / fps)

    local d_ms   = safe_clamp(cfg.dm_delay, -500.0, 500.0, 60.0)
    local ord    = math_floor(safe_clamp(cfg.dm_order, 0, 13, 0))
    local rev    = (safe_clamp(cfg.dm_rev, 0, 1, 0) >= 0.5)
    local comp   = (safe_clamp(cfg.dm_comp, 0, 1, 1) >= 0.5)
    local r_ms   = safe_clamp(cfg.dm_rand, 0.0, 200.0, 0.0)
    local wob_ms = safe_clamp(cfg.dm_wob, 0.0, 200.0, 0.0)
    local wper   = math_max(0.05, safe_clamp(cfg.dm_wper, 0.1, 10.0, 1.2))
    local msc    = safe_clamp(cfg.dm_mscale, 0.0, 300.0, 100.0) * 0.01
    local rsc    = safe_clamp(cfg.dm_rscale, 0.0, 300.0, 100.0) * 0.01
    local spr    = safe_clamp(cfg.dm_spr, 0.0, 100.0, 0.0) * 0.01
    local p_slot = math_floor(safe_clamp(cfg.dm_parent_slot, 0, 16, 0))
    local grprot = (safe_clamp(cfg.dm_grprot, 0, 1, 0) >= 0.5)
    local sd     = math_floor(safe_clamp(cfg.dm_seed, 0, 99999, 1))

    local u_ord = 0.0
    if num > 1 then
        local lin = idx / (num - 1)
        if ord == 0 then
            u_ord = lin
        elseif ord == 1 then
            u_ord = 1.0 - lin
        elseif ord == 2 then
            u_ord = math_abs(lin - 0.5) * 2.0
        elseif ord == 3 then
            u_ord = 1.0 - math_abs(lin - 0.5) * 2.0
        elseif ord == 4 then
            u_ord = h01(idx + 1, 17, sd)
        elseif ord >= 6 then
            u_ord = B.piece_order(obj,ord,idx,num,sd)
        else
            u_ord = (idx % 2 == 0) and (lin * 0.5) or (0.5 + lin * 0.5)
        end
        if rev then u_ord = 1.0 - u_ord end
    end

    local span_n   = math_max(0, num - 1)
    if cfg.dm_span == 1 then
        d_ms = safe_clamp(cfg.dm_total,-10,10,.6)*1000/math_max(1,span_n)
    end
    local step_sec = (d_ms * 0.001)
    local rand_sec = (r_ms * 0.001) * h01(idx + 1, 31, sd)
    local wob_sec  = (wob_ms * 0.001) * math_sin((t_now / wper) * 2.0 * math_pi + h01(idx + 1, 47, sd) * 2.0 * math_pi)
    local max_span = math_abs(step_sec) * span_n + (r_ms * 0.001)
    local offset_s = step_sec * span_n * u_ord + ((step_sec >= 0.0) and rand_sec or -rand_sec)

    if cfg.dm_span == 1 and comp and max_span + 1/fps >= total_t then
        local limit = math_max(0,total_t-1/fps)
        offset_s = offset_s * limit / math_max(1e-6,max_span)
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
    t_eval = math_max(0.0, math_min(total_t, t_eval))

    if cfg.ease then t_eval = total_t * math_max(0,math_min(1,cfg.ease(t_eval/total_t))) end
    if cfg.dm_preview == 1 then
        obj.alpha = (obj.alpha or 1) * (1 - .85*u_ord)
        return
    end

    local cur_x  = safe_gv("x",     t_now, safe_clamp(obj.x, -1e5, 1e5, 0.0))
    local cur_y  = safe_gv("y",     t_now, safe_clamp(obj.y, -1e5, 1e5, 0.0))
    local cur_z  = safe_gv("z",     t_now, safe_clamp(obj.z, -1e5, 1e5, 0.0))
    local cur_rx = safe_gv("rx",    t_now, safe_clamp(obj.rx, -1e5, 1e5, 0.0))
    local cur_ry = safe_gv("ry",    t_now, safe_clamp(obj.ry, -1e5, 1e5, 0.0))
    local cur_rz = safe_gv("rz",    t_now, safe_clamp(obj.rz, -1e5, 1e5, 0.0))
    local has_s3 = (raw_type(obj.sx) == "number")
    local cur_sx = math_max(1e-4, safe_gv("sx", t_now, safe_clamp(obj.sx, 1e-4, 100.0, 1.0)))
    local cur_sy = math_max(1e-4, safe_gv("sy", t_now, safe_clamp(obj.sy, 1e-4, 100.0, 1.0)))
    local cur_sz = math_max(1e-4, safe_gv("sz", t_now, safe_clamp(obj.sz, 1e-4, 100.0, 1.0)))
    local cur_zm = math_max(1.0,  safe_gv("zoom", t_now, safe_clamp(obj.zoom, 0.01, 100.0, 1.0) * 100.0))
    local cur_al = math_max(1e-4, safe_gv("alpha", t_now, safe_clamp(obj.alpha, 0.0, 1.0, 1.0)))

    local ev_x  = safe_gv("x",     t_eval, cur_x)
    local ev_y  = safe_gv("y",     t_eval, cur_y)
    local ev_z  = safe_gv("z",     t_eval, cur_z)
    local ev_rx = safe_gv("rx",    t_eval, cur_rx)
    local ev_ry = safe_gv("ry",    t_eval, cur_ry)
    local ev_rz = safe_gv("rz",    t_eval, cur_rz)
    local ev_sx = math_max(0.0, safe_gv("sx",    t_eval, cur_sx))
    local ev_sy = math_max(0.0, safe_gv("sy",    t_eval, cur_sy))
    local ev_sz = math_max(0.0, safe_gv("sz",    t_eval, cur_sz))
    local ev_zm = math_max(0.0, safe_gv("zoom",  t_eval, cur_zm))
    local ev_al = math_max(0.0, math_min(1.0, safe_gv("alpha", t_eval, cur_al)))

    if p_slot > 0 and _G._AUL2_BUS then
        local p_fps = fps
        local kin = _G._AUL2_BUS.kinematics and _G._AUL2_BUS.kinematics[p_slot]
        local grp = _G._AUL2_BUS.groups and _G._AUL2_BUS.groups[p_slot]
        local src_bus = nil
        if raw_type(kin) == "table" and raw_type(kin.history) == "table" then
            src_bus = kin
            p_fps = safe_clamp(kin.fps, 1.0, 240.0, fps)
        elseif raw_type(grp) == "table" and raw_type(grp.history) == "table" then
            src_bus = grp
        end
        if src_bus then
            local cur_f = B.bus.history_frame(src_bus, obj, safe_clamp(obj.frame, 0.0, 1e7, t_now * p_fps))
            local lag_f = (t_eval - t_now) * p_fps
            local p_now = cur_f and sample_kin_frame(src_bus, cur_f)
            local p_ev  = cur_f and sample_kin_frame(src_bus, cur_f + lag_f)
            if p_now and p_ev then
                local pnx = (p_now.x or 0.0) + (p_now.ox or 0.0)
                local pny = (p_now.y or 0.0) + (p_now.oy or 0.0)
                local pnz = (p_now.z or 0.0) + (p_now.oz or 0.0)
                local pex = (p_ev.x or 0.0) + (p_ev.ox or 0.0)
                local pey = (p_ev.y or 0.0) + (p_ev.oy or 0.0)
                local pez = (p_ev.z or 0.0) + (p_ev.oz or 0.0)
                ev_x  = cur_x  + (pex - pnx)
                ev_y  = cur_y  + (pey - pny)
                ev_z  = cur_z  + (pez - pnz)
                ev_rx = cur_rx + ((p_ev.rx or 0.0) - (p_now.rx or 0.0))
                ev_ry = cur_ry + ((p_ev.ry or 0.0) - (p_now.ry or 0.0))
                ev_rz = cur_rz + ((p_ev.rz or 0.0) - (p_now.rz or 0.0))
                if (p_now.zoom or 1.0) > 1e-4 then
                    ev_zm = cur_zm * ((p_ev.zoom or 1.0) / (p_now.zoom or 1.0))
                end
                if (p_now.alpha or 1.0) > 1e-4 then
                    ev_al = cur_al * math_max(0.0, math_min(1.0, (p_ev.alpha or 1.0) / (p_now.alpha or 1.0)))
                end
            end
        end
    end

    -- Scrub-safe causal 2nd-order underdamped spring convolution (zero rest drift, works at any keyframe time)
    if spr > 1e-4 then
        local zeta = 0.78 - 0.62 * spr
        local w0 = 14.0
        local wd = w0 * math_sqrt(math_max(1e-4, 1.0 - zeta * zeta))
        local ntaps, span_s = 16, 0.75
        local taus, ws, wsum = {}, {}, 0.0
        for k = 1, ntaps do
            local tau = ((k - 0.5) / ntaps) * span_s
            local wk = math_exp(-zeta * w0 * tau) * math_sin(wd * tau)
            taus[k] = tau; ws[k] = wk; wsum = wsum + wk
        end
        if math_abs(wsum) > 1e-6 then
            local inv_w = 1.0 / wsum
            local sx_a, sy_a, sz_a, srx_a, sry_a, srz_a = 0.0, 0.0, 0.0, 0.0, 0.0, 0.0
            for k = 1, ntaps do
                local wk = ws[k] * inv_w
                local tk = math_max(0.0, math_min(total_t, t_eval - taus[k]))
                sx_a  = sx_a  + wk * safe_gv("x",  tk, cur_x)
                sy_a  = sy_a  + wk * safe_gv("y",  tk, cur_y)
                sz_a  = sz_a  + wk * safe_gv("z",  tk, cur_z)
                srx_a = srx_a + wk * safe_gv("rx", tk, cur_rx)
                sry_a = sry_a + wk * safe_gv("ry", tk, cur_ry)
                srz_a = srz_a + wk * safe_gv("rz", tk, cur_rz)
            end
            local mix_s = math_min(1.0, spr * 2.5)
            ev_x  = ev_x  + (sx_a  - ev_x)  * mix_s
            ev_y  = ev_y  + (sy_a  - ev_y)  * mix_s
            ev_z  = ev_z  + (sz_a  - ev_z)  * mix_s
            ev_rx = ev_rx + (srx_a - ev_rx) * mix_s
            ev_ry = ev_ry + (sry_a - ev_ry) * mix_s
            ev_rz = ev_rz + (srz_a - ev_rz) * mix_s
        end
    end

    local d_rx = (ev_rx - cur_rx) * rsc
    local d_ry = (ev_ry - cur_ry) * rsc
    local d_rz = (ev_rz - cur_rz) * rsc
    if grprot and (math_abs(d_rx) > 1e-4 or math_abs(d_ry) > 1e-4 or math_abs(d_rz) > 1e-4) then
        local ox0 = safe_clamp(obj.ox, -1e5, 1e5, 0.0)
        local oy0 = safe_clamp(obj.oy, -1e5, 1e5, 0.0)
        local oz0 = safe_clamp(obj.oz, -1e5, 1e5, 0.0)
        local qw, qx, qy, qz = quat_from_euler_deg(d_rx, d_ry, d_rz)
        local rx0, ry0, rz0 = quat_rot(qw, qx, qy, qz, ox0, oy0, oz0)
        obj.ox = rx0
        obj.oy = ry0
        obj.oz = rz0
    end

    obj.ox = (obj.ox or 0.0) + (ev_x  - cur_x)  * msc
    obj.oy = (obj.oy or 0.0) + (ev_y  - cur_y)  * msc
    obj.oz = (obj.oz or 0.0) + (ev_z  - cur_z)  * msc
    obj.rx = (obj.rx or 0.0) + d_rx
    obj.ry = (obj.ry or 0.0) + d_ry
    obj.rz = (obj.rz or 0.0) + d_rz
    if has_s3 then
        obj.sx = (obj.sx or 1.0) * (ev_sx / cur_sx)
        obj.sy = (obj.sy or 1.0) * (ev_sy / cur_sy)
        obj.sz = (obj.sz or 1.0) * (ev_sz / cur_sz)
    end
    if not has_s3 or cfg.dm_span == nil then
        obj.zoom = (obj.zoom or 1.0) * (ev_zm / cur_zm)
    end
    local alpha = (obj.alpha or 1.0) * (ev_al / cur_al)
    if cfg.dm_span == nil then alpha = math_min(obj.alpha or 1,alpha) end
    obj.alpha = math_max(0,math_min(1,alpha))
end

do
    -- Only cache a layer lookup for this scene render. Clip cuts, seeks and
    -- changes to playback position must be reflected on the next render.
    local last_render, last_scene, last_frame, snapshots
    local legacy, legacy_count = {}, 0
    local function info(o, k)
        if type(o.getinfo) ~= "function" then return end
        local ok, v = pcall(o.getinfo,k)
        if ok then return v end
    end
    local function value(o, layer, effect, key)
        local ok,v
        if layer then ok,v=pcall(o.getvalue,layer,effect,key)
        else ok,v=pcall(o.getvalue,effect,key) end
        if ok then return v end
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
        if type(bpm)=="number" and bpm>=60 and bpm<=200 and type(phase)=="number"
            and phase>=0 and phase<1.01 and type(duration)=="number" and duration>0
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
        local frame=safe_num(o.frame_s,0)+safe_num(o.frame,0)
        local rid=info(o,"rendering_id")
        if rid==nil or rid~=last_render or last_scene~=o.scene_id or last_frame~=frame then
            last_render,last_scene,last_frame=rid,o.scene_id,frame
            snapshots={layers={},samples={}}
        end
        if not snapshots.blocks or snapshots.reader~=o.getaudio then
            snapshots.reader,snapshots.blocks,snapshots.mix,snapshots.pitch_hz=o.getaudio,{},{},nil
        end
        return snapshots,frame/math.max(1,safe_num(o.framerate,60))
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

    local function sample(c,s,delta)
        local pos=s.pos+delta*s.speed
        if s.loop then pos=pos%s.duration end
        if pos<0 or pos>=s.duration then return end
        local key=s.key..":"..pos..":"..s.speed
        if c.samples[key]==nil then
            local ok,m=pcall(s.native.media_audio_at,s.path,pos,s.track,s.speed)
            if ok and type(m)=="table" and (m.ok==1 or m.ok==true) then
                m.layer,m.position_sec,m.speed_ratio=s.layer,pos,s.speed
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
            local pos=tonumber(value(o,index,effect,"再生位置"))
            if not pos or pos~=pos or math.abs(pos)>1e7 then return end
            local track=math.max(0,math.floor(safe_num(tonumber(value(o,index,effect,"トラック")),1))-1)
            local key=track.."\n"..path
            if c[key]==nil then c[key]=analyze(native,path,track) or false end
            local r=c[key]
            if not r then return end
            local speed=tonumber(value(o,index,effect,"再生速度"))
            if not speed or speed~=speed or math.abs(speed)>10000 then speed=100 end
            local loop=value(o,index,effect,"ループ再生")
            loop=loop==true or tonumber(loop)==1
            if loop then pos=pos%r.duration end
            if pos<0 or pos>=r.duration then return end
            local s={key=key,native=native,layer=index or o.layer,path=path,track=track,
                     pos=pos,speed=speed/100,loop=loop,duration=r.duration,bpm=r.bpm,phase=r.phase}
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
        local pos=s.pos+delta*s.speed
        if s.loop then pos=pos%s.duration end
        return (pos-s.phase)*s.bpm/60, math.abs(s.bpm*s.speed), s.layer, s.bpm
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
                local index=safe_num(m.beat_index,math.floor(beat))
                local in_bar=safe_num(m.beat_in_bar)
                m.bar_phase=((in_bar>0 and in_bar-1 or index%4)+beat%1)/4
                m.bar_index=math.floor(index/4)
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

function B.text_beat(obj, cfg)
    local G = B
    local function block(kind, limit)
        if G and G.read_audio_block then return G.read_audio_block(obj.getaudio, kind, limit) end
        return pcall(obj.getaudio, nil, "audiobuffer", kind, limit)
    end

    local math_exp   = math.exp
    local math_floor = math.floor
    local math_max   = math.max
    local math_min   = math.min
    local math_sqrt  = math.sqrt
    local TWO_PI     = 2.0 * math.pi

    local function safe_clamp(x, lo, hi, def)
        if type(x) ~= "number" or x ~= x or x == math.huge or x == -math.huge then return def end
        if x < lo then return lo elseif x > hi then return hi end
        return x
    end

    local function eval_bpm_grid(scene_t)
        local p = B.media_tempo(obj,cfg.bpm_source,cfg.bpm_layer,scene_t)
        if p then return p,p%1,(p*.25)%1 end
        local blist = nil
        if obj and type(obj.getinfo) == "function" then
            local ok_b, bl = pcall(obj.getinfo, "bpm_list")
            if ok_b and type(bl) == "table" and #bl > 0 then blist = bl end
        end
        if not blist then
            local fb_bpm = 120.0
            if obj and type(obj.getinfo) == "function" then
                local ok_s, bv = pcall(obj.getinfo, "bpm")
                if ok_s and type(bv) == "number" and bv >= 1.0 and bv <= 1000.0 then fb_bpm = bv end
            end
            local acc = scene_t * (fb_bpm / 60.0)
            local bp = acc - math_floor(acc)
            local bu = acc * 0.25
            return acc, bp, bu - math_floor(bu)
        end
        local acc_beats = 0.0
        local cur_bpb = 4.0
        for bi = 1, #blist do
            local seg = blist[bi]
            if type(seg) == "table" then
                local seg_t0 = safe_clamp(seg.start, -1e6, 1e6, 0.0) + safe_clamp(seg.offset, -1e6, 1e6, 0.0)
                local seg_bpm = safe_clamp(seg.tempo, 1.0, 1000.0, 120.0)
                local seg_bpb = safe_clamp(seg.beat, 1.0, 32.0, 4.0)
                local next_t0 = 1e12
                if bi < #blist and type(blist[bi + 1]) == "table" then
                    local nxt = blist[bi + 1]
                    next_t0 = safe_clamp(nxt.start, -1e6, 1e6, next_t0) + safe_clamp(nxt.offset, -1e6, 1e6, 0.0)
                end
                if scene_t < seg_t0 then
                    if bi == 1 then
                        acc_beats = (scene_t - seg_t0) * (seg_bpm / 60.0)
                        cur_bpb = seg_bpb
                    end
                    break
                elseif scene_t < next_t0 then
                    acc_beats = acc_beats + (scene_t - seg_t0) * (seg_bpm / 60.0)
                    cur_bpb = seg_bpb
                    break
                else
                    acc_beats = acc_beats + math_max(0.0, next_t0 - seg_t0) * (seg_bpm / 60.0)
                    cur_bpb = seg_bpb
                end
            end
        end
        local beat_phase = acc_beats - math_floor(acc_beats)
        local bar_u = acc_beats / math_max(cur_bpb, 1.0)
        local bar_phase = bar_u - math_floor(bar_u)
        return acc_beats, beat_phase, bar_phase
    end

    local band = math_floor(safe_clamp(cfg.m5_band, 0, 5, 0))
    local amp = safe_clamp(cfg.m5_amp, 0.0, 500.0, 72.0)
    local thresh = safe_clamp(cfg.m5_thresh, 0.0, 1.0, 0.1)
    local sc_r = safe_clamp(cfg.m5_scale_r, 0.0, 200.0, 32.0)
    local fstr = safe_clamp(cfg.m5_flash_str, 0.0, 3.0, 1.2)
    local df = safe_clamp(cfg.dyn_f, 0.2, 12.0, 2.4)
    local dz = safe_clamp(cfg.dyn_z, 0.05, 2.5, 0.55)
    local dr = safe_clamp(cfg.dyn_r, -3.0, 3.0, 0.4)

    local idx = math_max(0, math_floor(safe_clamp(obj.index, 0, 100000, 0)))
    local raw_num = safe_clamp(obj.num, 0, 100000, 1)
    local num = (raw_num <= 0) and 1 or math_floor(raw_num)
    local fps = math_max(safe_clamp(obj.framerate, 1.0, 1000.0, 60.0), 1.0)
    local dt = 1.0 / fps
    local cur_frame = math_floor(safe_clamp(obj.frame, 0, 1e7, 0))
    local t_now = safe_clamp(obj.time, 0.0, 1e6, 0.0)
    local scene_t = (safe_clamp(obj.frame_s, 0.0, 1e8, 0.0) / fps) + t_now
    local is_ref_frame = (type(obj.getinfo) == "function") and (pcall(function() return obj.getinfo("reference_frame") end) and obj.getinfo("reference_frame") == true) or false

    local bpm_beats, bpm_phase, bar_phase = eval_bpm_grid(scene_t)

    _G._AUL2_BUS = _G._AUL2_BUS or {}
    _G._AUL2_BUS.ta_audio = _G._AUL2_BUS.ta_audio or {}
    _G._AUL2_BUS.ta_audio_seq = (_G._AUL2_BUS.ta_audio_seq or 0) + 1
    local akey = tostring(obj.scene_id or 0) .. ":" .. tostring(obj.id or 0) .. ":" .. tostring(obj.layer or 0) .. ":" .. tostring(obj.effect_id or 1)
    local ast = _G._AUL2_BUS.ta_audio[akey]

    local function release_mir_handle(st, nat_mod)
        if not st then return end
        if st.mir_box then st.mir_box.h = nil; st.mir_box = nil end
        if st.mir_h and nat_mod and type(nat_mod.destroy) == "function" then
            pcall(nat_mod.destroy, st.mir_h)
        end
        st.mir_h, st.mir_gc, st.mir_sr = nil, nil, 0
    end

    local first, duration = obj.frame_s or 0, obj.totalframe or 0
    local trimmed = ast and (first ~= ast.first or duration ~= ast.duration)
    if not ast or ((trimmed or ast.frame ~= cur_frame) and not is_ref_frame) then
        local nat = G.native()
        if not ast then
            local n_live, oldest_k, oldest_seq = 0, nil, math.huge
            for k, v in pairs(_G._AUL2_BUS.ta_audio) do
                if k ~= akey then
                    n_live = n_live + 1
                    local s = (type(v) == "table" and v.seq) or 0
                    if s < oldest_seq then oldest_seq = s; oldest_k = k end
                end
            end
            if n_live >= 32 and oldest_k then
                release_mir_handle(_G._AUL2_BUS.ta_audio[oldest_k], nat)
                _G._AUL2_BUS.ta_audio[oldest_k] = nil
            end
            ast = { frame = -1, bins84 = {}, sub = 0.0, kick = 0.0, mid = 0.0, high = 0.0, dyn = G.dynamics2_new(df, dz, dr, 0.0), mir_h = nil, mir_gc = nil, mir_box = nil, mir_sr = 0, has_audio = false, seq = _G._AUL2_BUS.ta_audio_seq }
            _G._AUL2_BUS.ta_audio[akey] = ast
        else
            ast.seq = _G._AUL2_BUS.ta_audio_seq
        end
        ast.first, ast.duration = first, duration
        if trimmed or cur_frame ~= ast.frame + 1 or cur_frame == 0 then
            release_mir_handle(ast, nat)
            ast.bins84, ast.sub, ast.kick, ast.mid, ast.high = {}, 0, 0, 0, 0
            ast.dyn = G.dynamics2_new(df, dz, dr, 0.0)
        end
        ast.frame = cur_frame

        local ok_p, n_pcm, rate_p, pcm_buf, level = G.frame_audio_block(obj,"pcm",2048,true)
        local ok_s, n_spec, rate_s, spec_buf = block("spectrum", 512)
        local sr = (ok_p and rate_p and rate_p > 0) and rate_p or ((ok_s and rate_s and rate_s > 0) and rate_s or 48000)
        local sr_sig = math_floor(sr + 0.5)

        local used_nat = false
        if nat and ok_p and type(pcm_buf) == "table" and (n_pcm or 0) >= 256
           and type(nat.audio_mir_create) == "function" and type(nat.audio_cqt) == "function" then
            local valid_h = (ast.mir_h ~= nil) and (type(nat.is_valid) ~= "function" or nat.is_valid(ast.mir_h))
            if not valid_h or ast.mir_sr ~= sr_sig then
                release_mir_handle(ast, nat)
                local ok_c, hnd = pcall(nat.audio_mir_create, sr)
                if ok_c and hnd then
                    ast.mir_h = hnd
                    ast.mir_sr = sr_sig
                    if type(nat.wrap_handle) == "function" then
                        local ok_w, wgc = pcall(nat.wrap_handle, hnd)
                        if ok_w then ast.mir_gc = wgc end
                    end
                    if not ast.mir_gc and type(nat.destroy) == "function" then
                        local ok_f, ffi = pcall(require, "ffi")
                        if ok_f and ffi and type(hnd) == "cdata" then
                            pcall(ffi.gc, hnd, function(x) pcall(nat.destroy, x) end)
                        elseif type(newproxy) == "function" then
                            local box = { h = hnd }
                            local px = newproxy(true)
                            local mt = getmetatable(px)
                            local d_fn = nat.destroy
                            mt.__gc = function()
                                if box.h ~= nil then local hh = box.h; box.h = nil; pcall(d_fn, hh) end
                            end
                            ast.mir_box = box
                            ast.mir_gc = px
                        end
                    end
                end
            end
            if ast.mir_h then
                local b84, _, res = G.frame_mir(nat,ast.mir_h,pcm_buf,sr,dt,false)
                if type(b84) == "table" and #b84 >= 84 then
                    ast.bins84,used_nat = b84,true
                end
                if res then
                    ast.sub  = (res.sub or 0.0) * 6.0
                    ast.kick = math_max((res.kick or 0.0) * 6.0, (res.onset or 0.0) * 0.95)
                    ast.mid  = (res.mid or 0.0) * 8.0
                    ast.high = (res.rms or 0.0) * 3.0
                end
            end
        end

        if not used_nat then
            local s_sum, k_sum, m_sum, h_sum = 0.0, 0.0, 0.0, 0.0
            if ok_s and type(spec_buf) == "table" and (n_spec or 0) >= 16 then
                local ns = #spec_buf
                for i = 1, 84 do
                    local bi = math_max(1, math_min(ns, math_floor((i / 84.0) * (i / 84.0) * ns) + 1))
                    ast.bins84[i] = (spec_buf[bi] or 0.0) * 0.0025
                end
                for i = 1, 12 do s_sum = s_sum + (ast.bins84[i] or 0.0) end
                for i = 13, 32 do k_sum = k_sum + (ast.bins84[i] or 0.0) end
                for i = 33, 64 do m_sum = m_sum + (ast.bins84[i] or 0.0) end
                for i = 65, 84 do h_sum = h_sum + (ast.bins84[i] or 0.0) end
                ast.sub  = s_sum / 12.0
                ast.kick = k_sum / 20.0
                ast.mid  = m_sum / 32.0
                ast.high = h_sum / 20.0
            elseif ok_p and type(pcm_buf) == "table" and (n_pcm or 0) > 0 then
                local rms = (level or 0) * 2.5
                ast.sub, ast.kick, ast.mid, ast.high = rms, rms, rms, rms
                for i = 1, 84 do ast.bins84[i] = rms end
            else
                ast.sub, ast.kick, ast.mid, ast.high = 0.0, 0.0, 0.0, 0.0
                for i = 1, 84 do ast.bins84[i] = 0.0 end
            end
        end

        local audio_peak = math_max(math_max(ast.sub or 0.0, ast.kick or 0.0), math_max(ast.mid or 0.0, ast.high or 0.0))
        ast.has_audio = (audio_peak > 1e-3)

        local raw_e = ast.sub
        if band == 1 then raw_e = ast.kick
        elseif band == 2 then raw_e = ast.mid
        elseif band == 3 then raw_e = ast.high
        elseif band == 4 then
            local pk = 0.0
            for i = 1, 84 do pk = math_max(pk, ast.bins84[i] or 0.0) end
            raw_e = pk
        end
        if (band == 5 or not ast.has_audio) and bpm_beats ~= nil then
            -- Native AviUtl2 multi-tempo bpm_list rhythmic impulse drive
            if band == 0 then
                raw_e = math_exp(-bar_phase * 7.0)
            elseif band == 1 then
                raw_e = math_exp(-bpm_phase * 9.0)
            elseif band == 2 then
                local hb = (bpm_beats * 2.0) - math_floor(bpm_beats * 2.0)
                raw_e = math_exp(-hb * 8.0) * 0.85
            elseif band == 3 then
                local qb = (bpm_beats * 4.0) - math_floor(bpm_beats * 4.0)
                raw_e = math_exp(-qb * 9.0) * 0.72
            else
                raw_e = math_exp(-bpm_phase * 8.0)
            end
        end
        raw_e = math_max(0.0, raw_e - thresh)
        ast.dyn.w = TWO_PI * math_max(df, 0.2)
        ast.dyn.zeta = math_max(dz, 0.05)
        ast.dyn.k3 = (dr * ast.dyn.zeta) / ast.dyn.w
        ast.smooth_e = math_max(0.0, G.dynamics2_step(ast.dyn, raw_e, dt))
    end

    local char_e = ast.smooth_e or 0.0
    if band == 4 then
        if ast.has_audio then
            local bin_i = math_max(1, math_min(84, math_floor((idx / math_max(num, 1)) * 83.0) + 1))
            local b_val = math_max(0.0, (ast.bins84[bin_i] or 0.0) * 5.0 - thresh)
            char_e = 0.45 * char_e + 0.55 * b_val
        elseif bpm_beats ~= nil then
            local stg = (bpm_beats - (idx / math_max(num, 1)))
            local sp = stg - math_floor(stg)
            local b_val = math_max(0.0, math_exp(-sp * 7.5) - thresh)
            char_e = 0.35 * char_e + 0.65 * b_val
        end
    end
    char_e = G.clamp(char_e, 0.0, 2.5)

    obj.oy = safe_clamp(obj.oy, -1e6, 1e6, 0.0) - char_e * amp
    local sc_b = 1.0 + char_e * (sc_r * 0.01)
    obj.sx = (obj.sx or 1.0) * sc_b
    obj.sy = (obj.sy or 1.0) * sc_b

    if fstr > 0.01 and char_e > 0.01 then
        local fr, fg, fb = G.hex_to_rgb(math_floor(safe_clamp(cfg.m5_flash_col, 0, 16777215, 0x38bdf8)))
        local ow, oh = safe_clamp(obj.w, 0.0, 16384.0, 0.0), safe_clamp(obj.h, 0.0, 16384.0, 0.0)
        if ow > 0 and oh > 0 and type(obj.pixelshader) == "function" then
            B.render.pixel(obj,cfg.shader or "ps_text_beat_flash", "object", "object", {
                fr, fg, fb, char_e * fstr
            }, "copy", "clamp")
        end
    end
end

function B.text_glitch(obj, cfg)
    obj = B.bind(obj)
    local G = B

    local math_abs   = math.abs
    local math_floor = math.floor
    local math_max   = math.max

    local function safe_clamp(x, lo, hi, def)
        if type(x) ~= "number" or x ~= x or x == math.huge or x == -math.huge then return def end
        if x < lo then return lo elseif x > hi then return hi end
        return x
    end

    local idx = math_max(0, math_floor(safe_clamp(obj.index, 0, 100000, 0)))
    local raw_num = safe_clamp(obj.num, 0, 100000, 1)
    local num = (raw_num <= 0) and 1 or math_floor(raw_num)
    local t = safe_clamp(obj.time, 0.0, 1e6, 0.0)
    local sd = math_floor(safe_clamp(cfg.ta_seed, 1, 99999, 100))
    local mode = math_floor(safe_clamp(cfg.gl_mode, 0, 2, 0))
    local cset = math_floor(safe_clamp(cfg.charset, 0, 4, 0))
    local prog = safe_clamp(cfg.progress, 0.0, 100.0, 100.0)
    local adur = safe_clamp(cfg.auto_dur, 0.1, 10.0, 0.85)
    local cdel = safe_clamp(cfg.char_delay, 0.0, 2.0, 0.04)
    local cord = math_floor(safe_clamp(cfg.char_order, 0, 3, 0))
    local cyc_n = safe_clamp(cfg.cycles, 1.0, 40.0, 12.0)
    local ww = math_max(safe_clamp(cfg.wave_w, 5.0, 100.0, 32.0) * 0.01, 0.05)
    local rgbs = safe_clamp(cfg.rgb_split, 0.0, 30.0, 4.5)
    local jitt = safe_clamp(cfg.jitter, 0.0, 60.0, 8.0)

    local rank = idx
    if num > 1 then
        if cord == 1 then rank = (num - 1) - idx
        elseif cord == 2 then rank = math_abs(idx - (num - 1) * 0.5) * 2.0
        elseif cord == 3 then rank = G.philox4x32(idx + 1, sd, 19, 37, 5, 11) * (num - 1) end
    end

    local u_char
    if cfg.use_time_prog ~= 0 then
        u_char = (t - rank * cdel) / math_max(adur, 0.1)
    else
        local p01 = G.saturate(prog * 0.01)
        local c_pos = rank / math_max(num, 1)
        u_char = (p01 * (1.0 + ww) - c_pos) / ww
    end

    if cfg.ease then u_char = cfg.ease(u_char) end
    if u_char <= 0.0 then
        obj.alpha = 0.0
        return
    end

    if u_char < 1.0 then
        local ow, oh = safe_clamp(obj.w, 0.0, 16384.0, 0.0), safe_clamp(obj.h, 0.0, 16384.0, 0.0)
        local scramble_amt = (mode == 1) and (1.0 - G.smoothstep(0.32, 1.0, u_char)) or (1.0 - G.smoothstep(0.55, 1.0, u_char))
        local eff_cyc = (mode == 1) and (cyc_n * 1.4) or cyc_n
        local cyc_id = math_floor(u_char * math_max(eff_cyc, 1.0))
        local eff_rgb = (mode == 1) and (rgbs * 1.45) or rgbs
        if ow > 0 and oh > 0 and type(obj.pixelshader) == "function" then
            B.render.pixel(obj,cfg.shader or "ps_text_glitch_shuffle", "object", "object", {
                ow, oh, scramble_amt, cyc_id, cset, eff_rgb, sd + idx * 31, 0.0
            }, "copy", "clip")
        end
        local u0, u1 = G.philox4x32(idx + 1, cyc_id, sd, 7, 13, 29)
        obj.ox = safe_clamp(obj.ox, -1e6, 1e6, 0.0) + (u0 - 0.5) * jitt * scramble_amt
        obj.oy = safe_clamp(obj.oy, -1e6, 1e6, 0.0) + (u1 - 0.5) * jitt * 0.75 * scramble_amt
        if mode == 2 and u_char < 0.85 and ow > 0 and oh > 0 then
            local lr, lg, lb = G.hex_to_rgb(math_floor(safe_clamp(cfg.line_col, 0, 16777215, 0x38bdf8)))
            local pr, pg, pb = lr * 0.9, lg * 0.9, lb * 0.9
            if cfg.animation then B.text_anim(obj, cfg.animation) end
            obj.effect()
            obj.draw()
            local ux0, ux1, uy0, uy1 = -ow * 0.5, ow * 0.5, oh * 0.44, oh * 0.52
            obj.drawpoly({
                { ux0, uy0, 0, pr, pg, pb, 0.9 }, { ux1, uy0, 0, pr, pg, pb, 0.9 }, { ux1, uy1, 0, pr, pg, pb, 0.9 },
                { ux0, uy0, 0, pr, pg, pb, 0.9 }, { ux1, uy1, 0, pr, pg, pb, 0.9 }, { ux0, uy1, 0, pr, pg, pb, 0.9 },
            }, 3)
            return true
        end
    end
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
    for name in common_names:gmatch("%S+") do common[name] = B[name] end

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
        return B.render.pixel(o,"organic_warps_hdr@光学波紋@Aul2Box_Lens", "object", {"object","object"}, {
            w,h,7,0,radius*0.01,4,0,0,0.5+safe_num(p.x,0)/w,0.5+safe_num(p.y,0)/h,
            1,0,0,0,0,0,0,0,1,1,angle*DEG2RAD,clamp(safe_num(p.falloff,2),0.2,6),0,0
        }, "copy", "clamp") ~= false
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
        textvec prepare=prepare_mtsdf_text
        lua animate=text_anim glitch=text_glitch beat=text_beat
    ]])
    group("mesh", [[
        core load=pbr_load_obj skin=pbr_skin_dq extrude=extrude_3d bevel=geom_extrude_bevel subdivide=geom_subdivide_loop
        core geodesic=geodesic_heat_2d frames=rmf_bishop_frames
        mesh3d view=capture_view info=get_mesh_info preload=preload_mesh prepare_geometry prepare_render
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
        core fracture=xpbd_fracture_voronoi vertices=xpbd_get_cloth_verts body=xpbd_get_rigid hash=xpbd_state_hash
        core step=xpbd_step_frame
    ]])
    group("gpu", [[
        lua dispatch=gpu_dispatch params=native_params
        gfx prepare_agx_spectral prepare_jfa_sdf prepare_kawase_bloom prepare_kuwahara prepare_radiance_cascades
        gfx prepare_spectrum prepare_chain prepare_quads prepare_shader prepare_builtin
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
        if B[k] == nil then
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

return B

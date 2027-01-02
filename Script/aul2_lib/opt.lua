-- Aul2Box Lazy Submodule: opt (Zero-GC Performance, Profiling & PerfOpt.aux2 Bridge)
return function(B, H)
    local raw_type       = _G.type
    local math_abs       = math.abs
    local math_cos       = math.cos
    local math_floor     = math.floor
    local math_huge      = math.huge
    local math_max       = math.max
    local math_min       = math.min
    local math_sin       = math.sin
    local str_byte       = string.byte
    local str_format     = string.format
    local tbl_concat     = table.concat
    local tbl_sort       = table.sort
    local select         = select
    local pairs          = pairs
    local pcall          = pcall
    local tonumber       = tonumber
    local tostring       = tostring
    local setmt          = setmetatable
    local collectgarbage = collectgarbage
    local _unpack        = unpack or table.unpack

    local min_safe     = H.min_safe
    local max_safe     = H.max_safe
    local clamp        = H.clamp
    local saturate     = H.saturate
    local is_finite    = H.is_finite
    local safe_num     = H.safe_num
    local fast_div     = H.fast_div
    local in_bounds    = H.in_bounds
    local in_bounds1   = H.in_bounds1
    local lerp         = H.lerp
    local smoothstep   = H.smoothstep
    local band         = H.band
    local bor          = H.bor
    local bxor         = H.bxor
    local bnot         = H.bnot
    local lshift       = H.lshift
    local rshift       = H.rshift
    local arshift      = H.arshift
    local tobit        = H.tobit
    local shift        = H.shift
    local jit          = H.jit
    local ffi          = H.ffi
    local tnew         = H.tnew
    local tclear       = H.tclear
    local safe_require = H.safe_require
    local HAS_JIT      = H.HAS_JIT
    local HAS_FFI      = H.HAS_FFI
    local HAS_BIT      = H.HAS_BIT

    local jit_opt     = raw_type(jit) == "table" and jit.opt or safe_require("jit.opt")
    local jit_util    = safe_require("jit.util")
    local jit_profile = safe_require("jit.profile")
    local strbuf      = safe_require("string.buffer")

    B._HAS_STRING_BUFFER = (strbuf ~= nil)
    B._HAS_JIT_UTIL      = (jit_util ~= nil)
    B._HAS_JIT_PROFILE   = (jit_profile ~= nil)

    local CT_F32_ARR = HAS_FFI and ffi.typeof("float[?]")    or nil
    local CT_F64_ARR = HAS_FFI and ffi.typeof("double[?]")   or nil
    local CT_I32_ARR = HAS_FFI and ffi.typeof("int32_t[?]")  or nil
    local CT_U32_ARR = HAS_FFI and ffi.typeof("uint32_t[?]") or nil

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

    function opt.native(host) return B.render.module(host or obj, "perfopt") end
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
end

-- Aul2Box Lazy Submodule: shader_pipe (@Aul2Box_Shader High-Level GPU Pipelines)
return function(B, H)
    local raw_type   = _G.type
    local math_cos   = math.cos
    local math_floor = math.floor
    local math_sin   = math.sin
    local pcall      = pcall
    local tonumber   = tonumber
    local tostring   = tostring
    local DEG2RAD    = math.pi / 180.0
    local ffi        = H.ffi
    local HAS_FFI    = H.HAS_FFI
    local min_safe   = H.min_safe
    local max_safe   = H.max_safe
    local clamp      = H.clamp
    local saturate   = H.saturate
    local safe_num   = H.safe_num
    local lerp       = H.lerp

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
        return B.render.pixel(obj,"jfa_sdf@SDF_JFA@Aul2Box_Shader", target, { cur_src, src }, {
            w, h, mode, opts.outline_width or 2.0, opts.glow_radius or 24.0, opts.glow_intensity or 1.5,
            opts.bevel_radius or 16.0, opts.contour_freq or 0.0,
            outR, outG, outB, glowR, glowG, glowB, opts.outer_only and 1.0 or 0.0, 0.0
        }, "copy", "clamp") ~= false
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
        return B.render.pixel(obj,"rc_resolve@RadianceCascades@Aul2Box_Shader", target, { upper_buf, orig_c }, {
            w, h, base_sp, opts.gi_strength or 1.35, opts.exposure or 1.0, opts.composite_mode or 0,
            (opts.use_agx ~= false) and 1.0 or 0.0, (opts.srgb_output ~= false) and 1.0 or 0.0,
            ambR * amb_str, ambG * amb_str, ambB * amb_str, opts.pad_x or 0,
            opts.pad_y or 0, 0, 0, 0
        }, "copy", "clamp") ~= false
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
        return B.render.pixel(obj,"kawase_up@CinematicPost@Aul2Box_Shader", target, { mips[1], orig_c }, {
            1.0 / w, 1.0 / h, radius, opts.intensity or 0.85, 1.0, opts.orig_gain or 1.0, tR, tG, tB, 0.0, 0.0, 0.0
        }, "copy", "clamp") ~= false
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
        return write(obj,"bloom_tent_up@FrontierVFX@Aul2Box_Shader", target, { mips[1], orig_c }, {
            radius / w, radius / h, opts.intensity or 0.9, 1.0, opts.orig_gain or 1.0, tR, tG, tB
        }, "copy", "clamp") ~= false
    end

    function B.cas_sharpen(target, src, opts)
        opts = opts or {}; target = target or "object"; src = src or "object"
        local w, h = get_wh(opts)
        local write = opts.final_write == true and B.render.final_pixel or B.render.pixel
        return write(obj,"cas_sharpen@FrontierVFX@Aul2Box_Shader", target, src, {
            w, h, saturate(safe_num(opts.sharpness, 0.75)), (opts.hdr_mode ~= false) and 1.0 or 0.0
        }, "copy", "clamp") ~= false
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
        return B.render.pixel(obj,"film_halation@FrontierVFX@Aul2Box_Shader", target, { orig_c, m1, m2 }, {
            w, h, safe_num(opts.intensity, 0.65), safe_num(opts.tail_mix, 0.55),
            safe_num(opts.red_weight, 1.0), safe_num(opts.green_weight, 0.34),
            safe_num(opts.blue_weight, 0.03), (opts.srgb_io ~= false) and 1.0 or 0.0
        }, "copy", "clamp") ~= false
    end

    function B.bokeh_catseye(target, src, opts)
        opts = opts or {}; target = target or "object"; src = src or "object"
        local w, h = get_wh(opts)
        return B.render.pixel(obj,"bokeh_catseye@FrontierVFX@Aul2Box_Shader", target, src, {
            w, h, clamp(safe_num(opts.radius, 18.0), 0.5, 96.0),
            clamp(safe_num(opts.catseye, 0.65), 0.0, 2.0),
            clamp(safe_num(opts.barrel_ratio, 1.05), 0.5, 2.0),
            safe_num(opts.highlight_boost, 1.5),
            safe_num(opts.loca_shift, 0.08),
            opts.frame or (raw_type(obj) == "table" and obj.frame or 0)
        }, "copy", "clamp") ~= false
    end

    function B.dither_stbn(target, src, opts)
        opts = opts or {}; target = target or "object"; src = src or "object"
        local w, h = get_wh(opts)
        return B.render.pixel(obj,"dither_stbn@FrontierVFX@Aul2Box_Shader", target, src, {
            w, h, clamp(safe_num(opts.bits, 8.0), 2.0, 12.0),
            safe_num(opts.strength, 1.0),
            opts.frame or (raw_type(obj) == "table" and obj.frame or 0),
            opts.mode or 0, 0.0, 0.0
        }, "copy", "dot") ~= false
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
        local ok_px = true
        for k = 3, 1, -1 do
            local dst = (k == 1) and target or tmp
            if B.render.pixel(obj,"laplacian_expand_blend@FrontierVFX@Aul2Box_Shader", dst, { ga[k], gb[k], ga[k + 1], gb[k + 1], acc }, {
                w, h, split, feather * (0.5 ^ (4 - k)), math_cos(ang), math_sin(ang), mask_mode, 0.0
            }, "copy", "clamp") == false then ok_px = false end
            if k > 1 then obj.copybuffer(acc, tmp) end
        end
        return ok_px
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
        return B.render.pixel(obj,"sdf_bevel_neon@FrontierGeom@Aul2Box_Shader", target, { src, sdf_c }, {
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
        }, "copy", "clamp") ~= false
    end

    function B.conformal_mobius_droste(target, src, opts)
        opts = opts or {}; target = target or "object"; src = src or "object"
        local w, h = get_wh(opts)
        return B.render.pixel(obj,"conformal_mobius_droste@FrontierGeom@Aul2Box_Shader", target, src, {
            w, h, opts.mode or 0,
            safe_num(opts.r1, 0.22), safe_num(opts.r2, 0.88),
            safe_num(opts.branches, 1.0), safe_num(opts.twists, 1.0),
            safe_num(opts.zoom, 1.0), safe_num(opts.rot_deg, 0.0) * DEG2RAD,
            safe_num(opts.shift_x, 0.0), safe_num(opts.shift_y, 0.0),
            safe_num(opts.time, 0.0)
        }, "copy", "loop") ~= false
    end

    function B.conformal_poincare_tile(target, src, opts)
        opts = opts or {}; target = target or "object"; src = src or "object"
        local w, h = get_wh(opts)
        return B.render.pixel(obj,"conformal_poincare_tile@FrontierGeom@Aul2Box_Shader", target, src, {
            w, h,
            clamp(math_floor(safe_num(opts.p, 7)), 3, 12),
            clamp(math_floor(safe_num(opts.q, 3)), 3, 12),
            safe_num(opts.zoom, 1.0), safe_num(opts.rot_deg, 0.0) * DEG2RAD,
            safe_num(opts.pan_x, 0.0), safe_num(opts.pan_y, 0.0),
            safe_num(opts.edge_width, 0.015), safe_num(opts.parity_tint, 0.12),
            0.0, 0.0
        }, "copy", "clamp") ~= false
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
        return B.render.pixel(obj,"saber_plasma_sdf@FrontierVFX@Aul2Box_Shader", target, { src, sdf_c }, {
            w, h, safe_num(opts.time, 0.0),
            clamp(safe_num(opts.core_width, 3.5), 0.5, 48.0),
            clamp(safe_num(opts.glow_spread, 28.0), 1.0, 200.0),
            safe_num(opts.intensity, 2.2),
            safe_num(opts.flicker_amp, 0.35),
            safe_num(opts.noise_scale, 0.035),
            safe_num(opts.noise_amp, 10.0),
            opts.composite_mode or 0,
            cR, cG, cB, gR, gG, gB
        }, "copy", "clamp") ~= false
    end

    function B.shadow_area_cone(target, src, opts)
        opts = opts or {}; target = target or "object"; src = src or "object"
        local w, h = get_wh(opts)
        local sR, sG, sB = B.hex_to_rgb(opts.color or 0x050812)
        return B.render.pixel(obj,"shadow_area_cone@FrontierVFX@Aul2Box_Shader", target, src, {
            w, h,
            safe_num(opts.angle_deg, 45.0) * DEG2RAD,
            clamp(safe_num(opts.length, 90.0), 1.0, 600.0),
            clamp(safe_num(opts.softness, 0.35), 0.01, 2.0),
            clamp(safe_num(opts.opacity, 0.85), 0.0, 1.0),
            clamp(safe_num(opts.falloff, 1.2), 0.1, 4.0),
            opts.shadow_only and 1.0 or 0.0,
            sR, sG, sB, opts.frame or (raw_type(obj) == "table" and obj.frame or 0)
        }, "copy", "clip") ~= false
    end

    function B.sapphire_glint(target, src, opts)
        opts = opts or {}; target = target or "object"; src = src or "object"
        local w, h = get_wh(opts)
        local tR, tG, tB = B.hex_to_rgb(opts.tint or 0xffffff)
        return B.render.pixel(obj,"sapphire_glint@FrontierVFX@Aul2Box_Shader", target, src, {
            w, h,
            clamp(safe_num(opts.threshold, 0.78), 0.0, 4.0),
            clamp(safe_num(opts.intensity, 1.4), 0.0, 8.0),
            clamp(safe_num(opts.ray_len, 72.0), 2.0, 320.0),
            clamp(math_floor(safe_num(opts.rays, 6)), 2, 12),
            safe_num(opts.angle_deg, 15.0) * DEG2RAD,
            clamp(safe_num(opts.chroma, 0.45), 0.0, 2.0),
            tR, tG, tB, 0.0
        }, "copy", "clamp") ~= false
    end

    function B.inertial_shake_blur(target, src, opts)
        opts = opts or {}; target = target or "object"; src = src or "object"
        local w, h = get_wh(opts)
        return B.render.pixel(obj,"inertial_shake_blur@FrontierVFX@Aul2Box_Shader", target, src, {
            w, h,
            safe_num(opts.dx, 0.0), safe_num(opts.dy, 0.0),
            safe_num(opts.rot_rad, 0.0), max_safe(safe_num(opts.zoom, 1.0), 0.1),
            safe_num(opts.vel_x, 0.0), safe_num(opts.vel_y, 0.0),
            safe_num(opts.vel_rot, 0.0),
            clamp(safe_num(opts.shutter, 0.5), 0.0, 2.0),
            opts.wrap_mode or 1,
            opts.frame or (raw_type(obj) == "table" and obj.frame or 0)
        }, "copy", "clamp") ~= false
    end

    function B.ntsc_vhs_yiq(target, src, opts)
        opts = opts or {}; target = target or "object"; src = src or "object"
        local w, h = get_wh(opts)
        return B.render.pixel(obj,"ntsc_vhs_yiq@FrontierVFX@Aul2Box_Shader", target, src, {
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
        }, "copy", "clamp") ~= false
    end

    function B.anisotropic_kuwahara(target, src, opts)
        opts = opts or {}; target = target or "object"; src = src or "object"
        local w, h = get_wh(opts)
        local src_c, ten_c = "cache:aul2_kw_src", "cache:aul2_kw_ten"
        obj.copybuffer(src_c, src); obj.copybuffer(ten_c, src)
        if B.render.pixel(obj,"kuwahara_tensor@CinematicPost@Aul2Box_Shader", ten_c, src_c, { w, h, opts.sigma_rho or 2.0, 0.0 }, "copy", "clamp") == false then return false end
        return B.render.pixel(obj,"kuwahara_aniso@CinematicPost@Aul2Box_Shader", target, { src_c, ten_c }, {
            w, h, opts.radius or 5.0, opts.sharpness or 8.0, opts.eccentricity or 1.0, opts.q_power or 8.0, 0.0, 0.0
        }, "copy", "clamp") ~= false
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
        return B.render.pixel(obj,"god_rays@LightingPBR@Aul2Box_Shader", target, src, {
            w, h, opts.light_u or 0.5, opts.light_v or 0.25, opts.density or 0.85, opts.weight or 0.08,
            opts.decay or 0.96, opts.exposure or 1.1, opts.samples or 32, opts.hg_g or 0.55,
            tR, tG, tB, opts.thresh or 0.15, opts.blend_mode or 0,
            opts.frame_seed or (raw_type(obj) == "table" and obj.frame or 0)
        }, "copy", "clip") ~= false
    end

    function B.caustics(target, src, opts)
        opts = opts or {}; target = target or "object"; src = src or "object"
        local w, h = get_wh(opts)
        local cR, cG, cB = B.hex_to_rgb(opts.color or 0x88e8ff)
        return B.render.pixel(obj,"caustics@LightingPBR@Aul2Box_Shader", target, src, {
            w, h, opts.time or (raw_type(obj) == "table" and obj.time or 0.0),
            opts.scale or 1.5, opts.depth or 1.2, opts.intensity or 0.9, opts.dispersion or 0.15,
            opts.speed or 1.0, opts.octaves or 3, opts.blend_mode or 0, cR, cG, cB, 0.0
        }, "copy", "clamp") ~= false
    end

    function B.ssr_2d(target, src, normal_cache, opts)
        opts = opts or {}; target = target or "object"; src = src or "object"
        local w, h = get_wh(opts)
        local nc = normal_cache or B.auto_normal("cache:aul2_ssr_n", src, opts)
        local write = opts.final_write == true and B.render.final_pixel or B.render.pixel
        return write(obj,"ssr_2d@LightingPBR@Aul2Box_Shader", target, { src, nc }, {
            w, h, opts.max_dist or 140.0, opts.steps or 24, opts.thickness or 0.18, opts.roughness or 0.15,
            opts.fresnel_f0 or 0.08, opts.strength or 0.75, opts.height_scale or 1.0,
            opts.plane_mode and 1.0 or 0.0, opts.plane_y or 0.65, 0.0
        }, "copy", "clamp") ~= false
    end

    function B.gtao_25d(target, src, normal_cache, opts)
        opts = opts or {}; target = target or "object"; src = src or "object"
        local w, h = get_wh(opts)
        local nc = normal_cache or B.auto_normal("cache:aul2_ao_n", src, opts)
        return B.render.pixel(obj,"gtao_25d@LightingPBR@Aul2Box_Shader", target, { src, nc }, {
            w, h, opts.radius or 24.0, opts.slices or 4, opts.steps or 6, opts.height_scale or 1.0,
            opts.power or 1.3, opts.multi_bounce or 0.5, opts.output_mode or 0,
            opts.frame_seed or (raw_type(obj) == "table" and obj.frame or 0), 0.0, 0.0
        }, "copy", "clamp") ~= false
    end

    function B.spectral_dispersion(target, src, opts)
        opts = opts or {}; target = target or "object"; src = src or "object"
        local w, h = get_wh(opts)
        local name="spectral_ca@CinematicPost@Aul2Box_Shader"
        local cx,cy=opts.center_u or .5,opts.center_v or .5
        local power,tan=opts.radial_pow or 1.4,opts.tangential or 0
        local strength,falloff=opts.strength or 1,opts.falloff or 1
        local c={w,h,strength,cx,cy,power,tan,falloff}
        if opts.expand and target=="object" and src=="object" and falloff>0 and strength~=0 then
            local dx,dy=math.max(math.abs(cx),math.abs(1-cx)),math.max(math.abs(cy),math.abs(1-cy))
            local dist=(dx*dx+dy*dy)^(.5*math.max(power,.5))*math.abs(strength)*.02*.72*math.sqrt(1+.25*tan*tan)
            return B.render.canvas_pixel(obj,name,src,c,"clip",w*dist,h*dist,true) ~= false
        end
        c[9],c[10],c[11],c[12]=0,0,0,0
        return B.render.pixel(obj,name,target,src,c,"copy","clamp") ~= false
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
        return B.render.pixel(obj,"tonemap_color@CinematicPost@Aul2Box_Shader", target, src, {
            mode, opts.exposure_ev or 0.0, opts.punchy or 0.35,
            opts.out_linear and 1.0 or 0.0, (opts.srgb_input ~= false) and 1.0 or 0.0,
            opts.ok_lightness or 0.0, opts.ok_chroma or 1.0, (opts.ok_hue_deg or 0.0) * DEG2RAD,
            opts.temp or 0.0, opts.tint or 0.0, opts.contrast or 1.0, opts.vignette or 0.0
        }, "copy", "clamp") ~= false
    end

    function B.noise_gen(target, src, opts)
        opts = opts or {}; target = target or "object"; src = src or "object"
        local w, h = get_wh(opts)
        local kind = opts.kind or "simplex2s"
        local c1R, c1G, c1B = B.hex_to_rgb(opts.col1 or 0x0b1020)
        local c2R, c2G, c2B = B.hex_to_rgb(opts.col2 or 0x60d8ff)
        local res
        if kind == "perlin_worley" or kind == "voronoi" then
            res = B.render.pixel(obj,"perlin_worley@NoiseTurbulence@Aul2Box_Shader", target, src, {
                w, h, opts.scale or 1.5, opts.time or 0.0, opts.seed or 1, opts.mode or 0, opts.octaves or 3,
                opts.jitter or 0.9, opts.smooth_k or 0.2, opts.edge_width or 0.06, opts.blend or 1.0, 0.0,
                c1R, c1G, c1B, c2R, c2G, c2B
            }, "copy", "clamp")
        elseif kind == "gabor" or kind == "phasor" then
            res = B.render.pixel(obj,"gabor_phasor@NoiseTurbulence@Aul2Box_Shader", target, src, {
                w, h, opts.scale or 1.5, opts.freq or 2.0, (opts.angle_deg or 30.0) * DEG2RAD,
                opts.bandwidth or 1.2, opts.time or 0.0, opts.seed or 1,
                (kind == "phasor") and 1.0 or (opts.mode or 0), opts.profile or 0, opts.contrast or 1.2, opts.blend or 1.0,
                c1R, c1G, c1B, c2R, c2G, c2B, 0.0, 0.0
            }, "copy", "clamp")
        else
            res = B.render.pixel(obj,"simplex2s_fbm@NoiseTurbulence@Aul2Box_Shader", target, src, {
                w, h, opts.scale or 1.5, opts.time or 0.0, opts.seed or 1, opts.octaves or 5,
                opts.lacunarity or 2.05, opts.gain or 0.5, opts.warp or 0.4, opts.mode or 0,
                opts.blend or 1.0, opts.contrast or 1.15, c1R, c1G, c1B, c2R, c2G, c2B, 0.0, 0.0
            }, "copy", "clamp")
        end
        return res ~= false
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
        return B.render.pixel(obj,"curl_warp@NoiseTurbulence@Aul2Box_Shader", target, { src, sdf_c }, {
            w, h, opts.scale or 1.5, opts.time or 0.0, opts.seed or 1, opts.strength_px or 28.0,
            opts.octaves or 3, opts.warp_levels or 2, use_sdf and 1.0 or 0.0, opts.sdf_ramp_px or 32.0,
            opts.advect_steps or 3, opts.output_mode or 0
        }, "copy", opts.sampler or "clamp") ~= false
    end

    function B.dither_bluenoise(target, src, opts)
        opts = opts or {}; target = target or "object"; src = src or "object"
        local w, h = get_wh(opts)
        local write = opts.final_write == true and B.render.final_pixel or B.render.pixel
        return write(obj,"dither_bluenoise@NoiseTurbulence@Aul2Box_Shader", target, src, {
            w, h, opts.bits or 8.0, opts.mode or 0, opts.strength or 1.0,
            opts.frame or (raw_type(obj) == "table" and obj.frame or 0), opts.monochrome and 1.0 or 0.0, 0.0
        }, "copy", "dot") ~= false
    end

    function B.mls_deform(target, src, p_pts, q_pts, opts)
        opts = opts or {}; target = target or "object"; src = src or "object"
        local w, h = get_wh(opts)
        local p_tbl = raw_type(p_pts) == "table" and p_pts or {}
        local q_tbl = raw_type(q_pts) == "table" and q_pts or {}
        local n = min_safe(8, min_safe(#p_tbl, #q_tbl))
        local cb = { w, h, n, opts.mode or 0, opts.alpha or 1.0, (opts.bicubic ~= false) and 1.0 or 0.0, 0.0, 0.0 }
        for i = 1, 8 do local pt = p_tbl[i]; cb[#cb+1] = pt and pt[1] or 0.5; cb[#cb+1] = pt and pt[2] or 0.5 end
        for i = 1, 8 do local qt = q_tbl[i]; cb[#cb+1] = qt and qt[1] or 0.5; cb[#cb+1] = qt and qt[2] or 0.5 end
        return B.render.pixel(obj,"mls_rigid@DeformWarp@Aul2Box_Shader", target, src, cb, "copy", opts.sampler or "clip") ~= false
    end

    function B.conformal_lens(target, src, opts)
        opts = opts or {}; target = target or "object"; src = src or "object"
        local w, h = get_wh(opts)
        return B.render.pixel(obj,"conformal_lens@DeformWarp@Aul2Box_Shader", target, src, {
            w, h, opts.mode or 0, opts.p0 or 0.0, opts.p1 or 0.0, opts.p2 or 0.0,
            opts.p3 or 0.0, opts.p4 or 0.0, opts.p5 or 0.0, opts.center_u or 0.5, opts.center_v or 0.5,
            opts.zoom or 1.0, opts.filter_mode or 1, 0.0, 0.0, 0.0
        }, "copy", opts.sampler or "clip") ~= false
    end

    function B.pom_displace(target, src, height_src, opts)
        opts = opts or {}; target = target or "object"; src = src or "object"
        local w, h = get_wh(opts)
        return B.render.pixel(obj,"pom_displace@DeformWarp@Aul2Box_Shader", target, { src, height_src or src }, {
            w, h, opts.view_x or 0.25, opts.view_y or -0.2, opts.height_scale or 0.05, opts.steps or 20,
            opts.shadows and 1.0 or 0.0, opts.light_x or 0.5, opts.light_y or -0.5, opts.light_z or 1.0,
            opts.shadow_strength or 0.7, (opts.use_luma ~= false) and 1.0 or 0.0
        }, "copy", "clamp") ~= false
    end

    function B.page_curl(target, front_src, back_src, opts)
        opts = opts or {}; target = target or "object"; front_src = front_src or "object"
        local w, h = get_wh(opts)
        return B.render.pixel(obj,"page_curl@DeformWarp@Aul2Box_Shader", target, { front_src, back_src or front_src }, {
            w, h, opts.progress or 0.35, (opts.angle_deg or 30.0) * DEG2RAD, opts.radius_px or 90.0,
            opts.back_tint or 0.45, opts.shadow or 0.65, opts.spec or 0.45, back_src and 1.0 or 0.0, 0.0, 0.0, 0.0
        }, "copy", "clip") ~= false
    end

    function B.flow_advect(target, src, flow_src, opts)
        opts = opts or {}; target = target or "object"; src = src or "object"
        local w, h = get_wh(opts)
        return B.render.pixel(obj,"flow_advect@DeformWarp@Aul2Box_Shader", target, { src, flow_src or src }, {
            w, h, opts.mode or 1, opts.strength or 45.0, opts.steps or 6, opts.center_u or 0.5, opts.center_v or 0.5,
            opts.brush_radius or 0.32, (opts.brush_angle_deg or 90.0) * DEG2RAD, opts.shutter_blur or 1.0,
            flow_src and 1.0 or 0.0, opts.frame_seed or (raw_type(obj) == "table" and obj.frame or 0)
        }, "copy", opts.sampler or "clamp") ~= false
    end

    local _lut_cache_mem = {}
    function B.parse_cube_lut(filepath)
        if raw_type(filepath) ~= "string" or filepath == "" then return nil, "empty path" end
        if not (io and raw_type(io.open) == "function") then return nil, "io_unavailable" end
        local f, err = io.open(filepath, "rb")
        if not f then
            _lut_cache_mem[filepath] = nil
            return nil, err
        end
        local raw = f:read("*a")
        f:close()
        if raw_type(raw) ~= "string" or raw == "" then
            _lut_cache_mem[filepath] = nil
            return nil, "empty .cube file"
        end
        local cached = _lut_cache_mem[filepath]
        if cached and cached._raw == raw then return cached end
        local size, dmin, dmax, data, idx = 0, {0,0,0}, {1,1,1}, {}, 0
        for line in (raw .. "\n"):gmatch("([^\r\n]*)\r?\n") do
            local s = line:match("^%s*(.-)%s*$")
            if s ~= "" and s:sub(1, 1) ~= "#" then
                local n = s:match("^LUT_3D_SIZE%s+(%d+)")
                if n then size = tonumber(n) or 0
                elseif s:sub(1, 10) == "DOMAIN_MIN" then
                    local a, b, c = s:match("DOMAIN_MIN%s+([%+%-%d%.eE]+)%s+([%+%-%d%.eE]+)%s+([%+%-%d%.eE]+)")
                    local na, nb, nc = tonumber(a), tonumber(b), tonumber(c)
                    if na and nb and nc then dmin = { na, nb, nc } end
                elseif s:sub(1, 10) == "DOMAIN_MAX" then
                    local a, b, c = s:match("DOMAIN_MAX%s+([%+%-%d%.eE]+)%s+([%+%-%d%.eE]+)%s+([%+%-%d%.eE]+)")
                    local na, nb, nc = tonumber(a), tonumber(b), tonumber(c)
                    if na and nb and nc then dmax = { na, nb, nc } end
                else
                    local r, g, b = s:match("^([%+%-%d%.eE]+)%s+([%+%-%d%.eE]+)%s+([%+%-%d%.eE]+)")
                    if r then
                        local nr, ng, nb = tonumber(r), tonumber(g), tonumber(b)
                        if nr and ng and nb then
                            idx = idx + 1; data[idx] = saturate(nr)
                            idx = idx + 1; data[idx] = saturate(ng)
                            idx = idx + 1; data[idx] = saturate(nb)
                        end
                    end
                end
            end
        end
        if not (size >= 2 and size <= 65 and idx >= size * size * size * 3) then return nil, "invalid .cube size" end
        local lut = { size = size, dmin = dmin, dmax = dmax, data = data, _raw = raw }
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
        return B.render.pixel(obj,"lut3d_tetra@CinematicPost@Aul2Box_Shader", target, { src, lut_cache }, {
            opts.lut_size or 17, opts.strength or 1.0, opts.layout_mode or 0, 0.0
        }, "copy", "dot") ~= false
    end

    local _fluid_step_dims = {}

    function B.fluid_gpu_prepare(opts)
        opts = opts or {}
        local w, h = get_wh(opts)
        local vel_a, vel_b = opts.vel_a or "cache:aul2_fl_va", opts.vel_b or "cache:aul2_fl_vb"
        local dye_a, dye_b = opts.dye_a or "cache:aul2_fl_da", opts.dye_b or "cache:aul2_fl_db"
        local div_c, pr_a, pr_b = opts.div or "cache:aul2_fl_div", opts.pr_a or "cache:aul2_fl_pa", opts.pr_b or "cache:aul2_fl_pb"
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
            return true
        end
        return false
    end

    function B.fluid_gpu_step(opts)
        opts = opts or {}
        local w, h = get_wh(opts)
        local vel_a, vel_b = opts.vel_a or "cache:aul2_fl_va", opts.vel_b or "cache:aul2_fl_vb"
        local dye_a, dye_b = opts.dye_a or "cache:aul2_fl_da", opts.dye_b or "cache:aul2_fl_db"
        local div_c, pr_a, pr_b, obs = opts.div or "cache:aul2_fl_div", opts.pr_a or "cache:aul2_fl_pa", opts.pr_b or "cache:aul2_fl_pb", opts.obs or "cache:aul2_fl_obs"
        B.fluid_gpu_prepare({
            w = w, h = h, reset = opts.reset,
            vel_a = vel_a, vel_b = vel_b, dye_a = dye_a, dye_b = dye_b,
            div = div_c, pr_a = pr_a, pr_b = pr_b,
        })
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
            obj.copybuffer(vel_b, vel_a)
        end
        B.render.pixel(obj,"fluid_divergence@FluidReaction@Aul2Box_Shader", div_c, { vel_b, obs }, { w, h, use_ob, 0.0 }, "copy", "clamp")
        local iters = clamp(math_floor(opts.pressure_iters or 12), 2, 40)
        local ps, pd = pr_a, pr_b
        for _ = 1, iters do
            B.render.pixel(obj,"fluid_jacobi@FluidReaction@Aul2Box_Shader", pd, { ps, div_c, obs }, { w, h, opts.omega or 1.25, use_ob }, "copy", "clamp")
            ps, pd = pd, ps
        end
        if B.render.pixel(obj,"fluid_project@FluidReaction@Aul2Box_Shader", vel_a, { vel_b, ps, obs }, { w, h, use_ob, 0.0 }, "copy", "clamp") == false then return false end
        if B.render.pixel(obj,"fluid_advect@FluidReaction@Aul2Box_Shader", dye_b, { vel_a, dye_a, obs }, {
            w, h, dt, opts.dye_dissipation or 0.992, use_mc, use_ob,
            opts.splat_u or 0.5, opts.splat_v or 0.5, opts.splat_radius or 0.06,
            dR * boost, dG * boost, dB * boost, 1.0, sp_act, 0.0, 0.0
        }, "copy", "clamp") == false then return false end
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
        return B.render.pixel(obj,"raymarch_csg@SDF_Raymarch3D@Aul2Box_Shader", target, nil, {
            w, h, opts.time or (raw_type(obj) == "table" and obj.time or 0.0), opts.preset or 0,
            opts.cam_x or 0.0, opts.cam_y or 0.6, opts.cam_z or 4.2,
            opts.tgt_x or 0.0, opts.tgt_y or 0.0, opts.tgt_z or 0.0,
            opts.fov or 45.0, opts.blend_k or 0.45, opts.twist or 0.0, opts.repeat_span or 2.8,
            opts.metallic or 0.85, opts.roughness or 0.18, opts.irid_weight or 0.7, opts.irid_thick_nm or 460.0,
            opts.glass_ior or 1.48, opts.glow or 0.45,
            (opts.light_azim_deg or 40.0) * DEG2RAD, (opts.light_elev_deg or 38.0) * DEG2RAD,
            opts.exposure or 1.15, (opts.use_agx ~= false) and 1.0 or 0.0, opts.transparent_bg and 1.0 or 0.0,
            bR, bG, bB, aR, aG, aB, 0.0
        }, "copy", "clamp") ~= false
    end
end

end

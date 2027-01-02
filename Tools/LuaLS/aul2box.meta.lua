---@meta aul2box
-- Complete VS Code LuaLS Type Definitions for Aul2Box v1.0.0
-- Covers the public Lua API, all 221 native exports of
-- `Script/aul2box_core.mod2`, and all 9 `.aux2` script module bridges.

-- ============================================================================
-- 1. Core Value Classes & Helper Types
-- ============================================================================

---3D unit/general quaternion wrapper (`B.quat(w, x, y, z)`).
---@class Aul2BoxQuat
---@field w number Scalar component
---@field x number I component
---@field y number J component
---@field z number K component
---@operator mul(Aul2BoxQuat|number): Aul2BoxQuat
local Aul2BoxQuat = {}

---@param ax number Axis X
---@param ay number Axis Y
---@param az number Axis Z
---@param rad number Angle in radians
---@return Aul2BoxQuat
function Aul2BoxQuat.from_axis_angle(ax, ay, az, rad) end

---@param rx number Euler X (radians)
---@param ry number Euler Y (radians)
---@param rz number Euler Z (radians)
---@return Aul2BoxQuat
function Aul2BoxQuat.from_euler(rx, ry, rz) end

---@return number
function Aul2BoxQuat:norm() end

---@return Aul2BoxQuat
function Aul2BoxQuat:normalize() end

---@return Aul2BoxQuat
function Aul2BoxQuat:conj() end

---@param vx number
---@param vy number
---@param vz number
---@return number rx, number ry, number rz
function Aul2BoxQuat:rotate_vec(vx, vy, vz) end

---@param a Aul2BoxQuat
---@param b Aul2BoxQuat
---@param t number Interpolation factor in [0, 1]
---@return Aul2BoxQuat
function Aul2BoxQuat.slerp(a, b, t) end

---@return Aul2BoxQuat
function Aul2BoxQuat:log() end

---@return Aul2BoxQuat
function Aul2BoxQuat:exp() end

---Rigid-transform Dual Quaternion (`B.dual_quat(qr, qd)`).
---@class Aul2BoxDualQuat
---@field r Aul2BoxQuat Real (rotation) quaternion
---@field d Aul2BoxQuat Dual (translation) quaternion
local Aul2BoxDualQuat = {}

---@param qr Aul2BoxQuat
---@param tx number
---@param ty number
---@param tz number
---@return Aul2BoxDualQuat
function Aul2BoxDualQuat.from_rt(qr, tx, ty, tz) end

---@return Aul2BoxDualQuat
function Aul2BoxDualQuat:normalize() end

---@return number tx, number ty, number tz
function Aul2BoxDualQuat:translation() end

---@param px number
---@param py number
---@param pz number
---@return number x, number y, number z
function Aul2BoxDualQuat:transform_point(px, py, pz) end

---@param dqs Aul2BoxDualQuat[]
---@param weights number[]
---@return Aul2BoxDualQuat
function Aul2BoxDualQuat.blend(dqs, weights) end

---@param a Aul2BoxDualQuat
---@param b Aul2BoxDualQuat
---@param t number
---@return Aul2BoxDualQuat
function Aul2BoxDualQuat.sclerp(a, b, t) end

---Forward-mode Dual Number for exact automatic differentiation (`B.dual(v, d)`).
---@class Aul2BoxDual
---@field v number Primal value
---@field d number First derivative
---@field _is_dual boolean
---@operator add(Aul2BoxDual|number): Aul2BoxDual
---@operator sub(Aul2BoxDual|number): Aul2BoxDual
---@operator unm: Aul2BoxDual
---@operator mul(Aul2BoxDual|number): Aul2BoxDual
---@operator div(Aul2BoxDual|number): Aul2BoxDual
---@operator pow(Aul2BoxDual|number): Aul2BoxDual
local Aul2BoxDual = {}

---@param a Aul2BoxDual
---@return Aul2BoxDual
function Aul2BoxDual.sin(a) end
---@param a Aul2BoxDual
---@return Aul2BoxDual
function Aul2BoxDual.cos(a) end
---@param a Aul2BoxDual
---@return Aul2BoxDual
function Aul2BoxDual.tan(a) end
---@param a Aul2BoxDual
---@return Aul2BoxDual
function Aul2BoxDual.exp(a) end
---@param a Aul2BoxDual
---@return Aul2BoxDual
function Aul2BoxDual.log(a) end
---@param a Aul2BoxDual
---@return Aul2BoxDual
function Aul2BoxDual.sqrt(a) end
---@param a Aul2BoxDual
---@return Aul2BoxDual
function Aul2BoxDual.abs(a) end
---@param a Aul2BoxDual
---@return Aul2BoxDual
function Aul2BoxDual.smoothstep(a) end

---3D Projective Geometric Algebra `R_{3,0,1}` even-subalgebra Motor.
---@class Aul2BoxMotor
---@field s number Scalar (`1`)
---@field e23 number Rotation bivector `e23`
---@field e31 number Rotation bivector `e31`
---@field e12 number Rotation bivector `e12`
---@field e01 number Translation bivector `e01`
---@field e02 number Translation bivector `e02`
---@field e03 number Translation bivector `e03`
---@field e0123 number Pseudoscalar `e0123`
---@operator mul(Aul2BoxMotor): Aul2BoxMotor

---2D point input accepted by `B.vec2`, `B.poly`, `B.aabb2`, `B.rect`, and `B.hobby_curve`.
---@class Aul2BoxVec2
---@field [1] number X coordinate
---@field [2] number Y coordinate
---@field x? number Optional named X coordinate
---@field y? number Optional named Y coordinate
---@operator add(Aul2BoxVec2): Aul2BoxVec2
---@operator sub(Aul2BoxVec2): Aul2BoxVec2
---@operator unm: Aul2BoxVec2
---@operator mul(Aul2BoxVec2|number): Aul2BoxVec2
---@operator div(Aul2BoxVec2|number): Aul2BoxVec2

---6-element 2D affine matrix `[a, b, c, d, tx, ty]` (`x' = a*x + c*y + tx`, `y' = b*x + d*y + ty`).
---@class Aul2BoxMat2D
---@field [1] number a (m11)
---@field [2] number b (m21)
---@field [3] number c (m12)
---@field [4] number d (m22)
---@field [5] number tx
---@field [6] number ty

---Zero-GC push/pop 2D affine matrix stack (`B.mat2d.stack()`).
---@class Aul2BoxMat2DStack
local Aul2BoxMat2DStack = {}
---@return integer
function Aul2BoxMat2DStack:depth() end
---@return Aul2BoxMat2D
function Aul2BoxMat2DStack:current() end
---@return Aul2BoxMat2DStack
function Aul2BoxMat2DStack:reset() end
---@return Aul2BoxMat2DStack
function Aul2BoxMat2DStack:push() end
---@return Aul2BoxMat2DStack
function Aul2BoxMat2DStack:pop() end
---@param m Aul2BoxMat2D
---@return Aul2BoxMat2DStack
function Aul2BoxMat2DStack:concat(m) end
---@param tx number
---@param ty number
---@return Aul2BoxMat2DStack
function Aul2BoxMat2DStack:translate(tx, ty) end
---@param rad number
---@return Aul2BoxMat2DStack
function Aul2BoxMat2DStack:rotate(rad) end
---@param sx number
---@param sy? number
---@return Aul2BoxMat2DStack
function Aul2BoxMat2DStack:scale(sx, sy) end
---@param kx number
---@param ky? number
---@return Aul2BoxMat2DStack
function Aul2BoxMat2DStack:skew(kx, ky) end
---@param x number
---@param y number
---@return number tx, number ty
function Aul2BoxMat2DStack:transform_pt(x, y) end
---@param x number
---@param y number
---@return number vx, number vy
function Aul2BoxMat2DStack:transform_vec(x, y) end

---Row-major 9-element 3x3 homography / projective matrix `[h11..h33]`.
---@alias Aul2BoxMat3 number[]

---Axis-aligned 2D bounding box (`B.aabb2`).
---@class Aul2BoxAABB2
---@field minx number
---@field miny number
---@field maxx number
---@field maxy number

---Oriented 2D bounding box (`B.obb2`).
---@class Aul2BoxOBB2
---@field cx number Center X
---@field cy number Center Y
---@field hx number Half-width along local X axis
---@field hy number Half-height along local Y axis
---@field angle number Rotation angle in radians

---2D rectangle (`B.rect`).
---@class Aul2BoxRect
---@field x number Left X
---@field y number Top Y
---@field w number Width
---@field h number Height

---Arc-length LUT returned by `B.bezier2.arc_lut(...)`.
---@class Aul2BoxBezierArcLUT
---@field total_length number Total curve length
---@field t_at_s fun(s_norm: number): number Maps normalized arc length [0..1] to curve parameter t
---@field eval_s fun(s_norm: number): number, number Evaluates `(x, y)` at normalized arc length [0..1]

---Cubic Bezier segment table `{x0, y0, x1, y1, x2, y2, x3, y3}` returned by `B.hobby_curve`.
---@class Aul2BoxCubicSeg
---@field x0 number
---@field y0 number
---@field x1 number
---@field y1 number
---@field x2 number
---@field y2 number
---@field x3 number
---@field y3 number

---Rational NURBS curve descriptor (`B.nurbs.new(...)`).
---@class Aul2BoxNurbsCurve
---@field pts number[][]
---@field weights number[]
---@field knots number[]
---@field degree integer
---@field n integer

---Arc-length table returned by `B.nurbs.build_arclen` / `B.arc_length_table`.
---@class Aul2BoxArcLenLUT
---@field total number
---@field s number[]
---@field u number[]

---G1 clothoid segment returned by `B.clothoid.fit_g1(...)`.
---@class Aul2BoxClothoidSeg
---@field x0 number
---@field y0 number
---@field th0 number
---@field kappa0 number
---@field dkappa number
---@field L number

---2D/3D spatial hash grid (`B.SpatialHashGrid.new(...)`).
---@class Aul2BoxSpatialHashGrid
local Aul2BoxSpatialHashGrid = {}
---@param cell_size number
---@param is_3d? boolean
---@return Aul2BoxSpatialHashGrid
function Aul2BoxSpatialHashGrid.new(cell_size, is_3d) end
function Aul2BoxSpatialHashGrid:clear() end
---@param id any
---@param x number
---@param y number
---@param z? number
function Aul2BoxSpatialHashGrid:insert(id, x, y, z) end
---@param x number
---@param y number
---@param radius number
---@param out_or_cb? any[]|fun(id: any, dist_sq: number)
---@param z? number
---@return any[]
function Aul2BoxSpatialHashGrid:query_radius(x, y, radius, out_or_cb, z) end

---Second-order dynamics state (`B.dynamics2_new`).
---@class Aul2BoxDynamics2State
---@field xp number
---@field y number
---@field yd number
---@field k1 number
---@field k2 number
---@field k3 number

---One-Euro low-pass filter state (`B.one_euro_new`).
---@class Aul2BoxOneEuroState
---@field f_min number
---@field beta number
---@field d_cutoff number
---@field x number
---@field dx number
---@field init boolean

---PCG32 PRNG state (`B.pcg32_new`).
---@class Aul2BoxPCG32State
---@field lo number
---@field hi number
---@field inc_lo number
---@field inc_hi number

---Native plugin capability map returned by `B.caps()`.
---@class Aul2BoxCaps
---@field core boolean `aul2box_core.mod2` loaded
---@field gfx boolean `GfxCore.aux2` (`GfxCore_GPU`) loaded
---@field perfopt boolean `PerfOpt.aux2` loaded
---@field audio boolean `AudioKit.aux2` (`AudioKit_Bridge`) loaded
---@field mesh3d boolean `Mesh3D.aux2` loaded
---@field smartfx boolean `SmartFX.aux2` loaded
---@field particlefx boolean `ParticleFX.aux2` loaded
---@field compkit boolean `CompKit.aux2` loaded
---@field colorio boolean `ColorIO.aux2` loaded
---@field textvec boolean `TextVec.aux2` loaded

---Layout flex item input for `B.layout2d.flex`.
---@class Aul2BoxFlexItem
---@field w? number Base width
---@field h? number Base height
---@field grow? number Flex grow factor
---@field shrink? number Flex shrink factor
---@field basis? number Flex basis along main axis
---@field min_w? number
---@field max_w? number
---@field min_h? number
---@field max_h? number
---@field align_self? "auto"|"start"|"center"|"end"|"stretch"
---@field margin? number|number[]

---Layout flex container options for `B.layout2d.flex`.
---@class Aul2BoxFlexOpts
---@field direction? "row"|"column"|"row_reverse"|"column_reverse"
---@field justify? "start"|"center"|"end"|"space_between"|"space_around"|"space_evenly"
---@field align? "start"|"center"|"end"|"stretch"
---@field wrap? boolean
---@field gap? number
---@field gap_main? number
---@field gap_cross? number
---@field col_gap? number
---@field row_gap? number
---@field padding? number|number[]

---Layout grid item input for `B.layout2d.grid`.
---@class Aul2BoxGridItem
---@field col_span? integer
---@field row_span? integer

---Layout grid options for `B.layout2d.grid`.
---@class Aul2BoxGridOpts
---@field cols? integer|(number|string)[] Column count or track specs (`"1fr"`, `"200px"`, `"25%"`, `"auto"`)
---@field rows? integer|(number|string)[] Row count or track specs
---@field gap? number
---@field col_gap? number
---@field row_gap? number
---@field padding? number|number[]

---Anchor constraint item for `B.layout2d.anchor`.
---@class Aul2BoxAnchorItem
---@field ref? integer Reference previously solved item index (1-based)
---@field left? number
---@field right? number
---@field top? number
---@field bottom? number
---@field cx? number Horizontal offset from reference center
---@field cy? number Vertical offset from reference center
---@field w? number
---@field h? number
---@field anchor_x? number Normalized anchor X in [0..1]
---@field anchor_y? number Normalized anchor Y in [0..1]

---Zero-GC per-frame arena allocator (`B.opt.arena.new()`).
---@class Aul2BoxFrameArena
local Aul2BoxFrameArena = {}
---@param opts? table
---@return Aul2BoxFrameArena
function Aul2BoxFrameArena.new(opts) end
---@return Aul2BoxFrameArena
function Aul2BoxFrameArena:reset() end
---@return Aul2BoxFrameArena
function Aul2BoxFrameArena:begin_frame() end
---@param narr? integer
---@param nrec? integer
---@return table
function Aul2BoxFrameArena:table(narr, nrec) end
---@param count integer
---@return table|userdata
function Aul2BoxFrameArena:f32(count) end
---@param count integer
---@return table|userdata
function Aul2BoxFrameArena:f64(count) end
---@param count integer
---@return table|userdata
function Aul2BoxFrameArena:i32(count) end
---@param count integer
---@return table|userdata
function Aul2BoxFrameArena:u32(count) end
---@return table
function Aul2BoxFrameArena:stats() end

---Structure-of-Arrays Vec3 container (`B.opt.soa_vec3`).
---@class Aul2BoxSoAVec3
---@field x table|userdata
---@field y table|userdata
---@field z table|userdata
---@field count integer
---@field capacity integer
local Aul2BoxSoAVec3 = {}
---@return Aul2BoxSoAVec3
function Aul2BoxSoAVec3:reset() end
---@param new_cap integer
---@return Aul2BoxSoAVec3
function Aul2BoxSoAVec3:reserve(new_cap) end
---@param px number
---@param py number
---@param pz number
---@return integer index
function Aul2BoxSoAVec3:push(px, py, pz) end
---@param i integer
---@return number x, number y, number z
function Aul2BoxSoAVec3:get(i) end
---@param i integer
---@param px number
---@param py number
---@param pz number
function Aul2BoxSoAVec3:set(i, px, py, pz) end
---@param i integer
function Aul2BoxSoAVec3:swap_remove(i) end
---@param px number
---@param py number
---@param pz number
---@param n integer
function Aul2BoxSoAVec3:fill(px, py, pz, n) end

---Zero-GC `obj.drawpoly` batcher (`B.opt.poly_batch`).
---@class Aul2BoxPolyBatch
local Aul2BoxPolyBatch = {}
---@param w? number
---@param h? number
---@param opts? table
---@return Aul2BoxPolyBatch
function Aul2BoxPolyBatch:begin(w, h, opts) end
---@param x0 number
---@param y0 number
---@param z0 number
---@param x1 number
---@param y1 number
---@param z1 number
---@param x2 number
---@param y2 number
---@param z2 number
---@param x3 number
---@param y3 number
---@param z3 number
---@param u0? number
---@param v0? number
---@param u1? number
---@param v1? number
---@param u2? number
---@param v2? number
---@param u3? number
---@param v3? number
function Aul2BoxPolyBatch:quad(x0, y0, z0, x1, y1, z1, x2, y2, z2, x3, y3, z3, u0, v0, u1, v1, u2, v2, u3, v3) end
---@param cx number
---@param cy number
---@param cz number
---@param hw number
---@param hh number
---@param rot_rad? number
---@param u0? number
---@param v0? number
---@param u1? number
---@param v1? number
function Aul2BoxPolyBatch:sprite(cx, cy, cz, hw, hh, rot_rad, u0, v0, u1, v1) end
---@param cam_x number
---@param cam_y number
---@param cam_z number
function Aul2BoxPolyBatch:sort_back_to_front(cam_x, cam_y, cam_z) end
---@param alpha? number
function Aul2BoxPolyBatch:flush(alpha) end

---Multi-pass cache ping-pong shader helper (`B.opt.PingPong`).
---@class Aul2BoxPingPong
---@field buf_a string
---@field buf_b string
---@field current string
local Aul2BoxPingPong = {}
---@param src_buf? string
---@return Aul2BoxPingPong
function Aul2BoxPingPong:begin(src_buf) end
---@return string
function Aul2BoxPingPong:next_dst() end
---@param shader_name string
---@param constants? number[]
---@param blend? AviUtl2ShaderBlend
---@param sampler? AviUtl2Sampler
---@param extra? string|string[]
---@return Aul2BoxPingPong
function Aul2BoxPingPong:pixelshader(shader_name, constants, blend, sampler, extra) end
---@param shader_name string
---@param final_target string
---@param constants? number[]
---@param blend? AviUtl2ShaderBlend
---@param sampler? AviUtl2Sampler
---@param extra? string|string[]
---@return Aul2BoxPingPong
function Aul2BoxPingPong:finish_into(shader_name, final_target, constants, blend, sampler, extra) end
---@param final_target? string
function Aul2BoxPingPong:finish(final_target) end

---1D piecewise-linear lookup table (`B.opt.math_fast.lut1d`).
---@class Aul2BoxLUT1D
local Aul2BoxLUT1D = {}
---@param x number
---@return number
function Aul2BoxLUT1D:sample(x) end

---3D `.cube` LUT table parsed by `B.parse_cube_lut` / `B.make_procedural_lut`.
---@class Aul2BoxLUT3D
---@field size integer Cube side length (e.g. 17 or 33)
---@field title? string
---@field data number[] Flat RGB float array (`size^3 * 3`)

---Standard easing function signature `f(t, b, c, d, ...)`.
---@alias Aul2BoxEaseFn fun(t: number, b?: number, c?: number, d?: number, s?: number, a?: number, p?: number): number

---Named & numeric easing table (`B.easing`).
---@class Aul2BoxEasingTable
---@field [integer] Aul2BoxEaseFn
---@field linear Aul2BoxEaseFn
---@field inQuad Aul2BoxEaseFn
---@field outQuad Aul2BoxEaseFn
---@field inOutQuad Aul2BoxEaseFn
---@field outInQuad Aul2BoxEaseFn
---@field inCubic Aul2BoxEaseFn
---@field outCubic Aul2BoxEaseFn
---@field inOutCubic Aul2BoxEaseFn
---@field outInCubic Aul2BoxEaseFn
---@field inQuart Aul2BoxEaseFn
---@field outQuart Aul2BoxEaseFn
---@field inOutQuart Aul2BoxEaseFn
---@field outInQuart Aul2BoxEaseFn
---@field inQuint Aul2BoxEaseFn
---@field outQuint Aul2BoxEaseFn
---@field inOutQuint Aul2BoxEaseFn
---@field outInQuint Aul2BoxEaseFn
---@field inSine Aul2BoxEaseFn
---@field outSine Aul2BoxEaseFn
---@field inOutSine Aul2BoxEaseFn
---@field outInSine Aul2BoxEaseFn
---@field inExpo Aul2BoxEaseFn
---@field outExpo Aul2BoxEaseFn
---@field inOutExpo Aul2BoxEaseFn
---@field outInExpo Aul2BoxEaseFn
---@field inCirc Aul2BoxEaseFn
---@field outCirc Aul2BoxEaseFn
---@field inOutCirc Aul2BoxEaseFn
---@field outInCirc Aul2BoxEaseFn
---@field inElastic Aul2BoxEaseFn
---@field outElastic Aul2BoxEaseFn
---@field inOutElastic Aul2BoxEaseFn
---@field outInElastic Aul2BoxEaseFn
---@field inBack Aul2BoxEaseFn
---@field outBack Aul2BoxEaseFn
---@field inOutBack Aul2BoxEaseFn
---@field outInBack Aul2BoxEaseFn
---@field inBounce Aul2BoxEaseFn
---@field outBounce Aul2BoxEaseFn
---@field inOutBounce Aul2BoxEaseFn
---@field outInBounce Aul2BoxEaseFn
---@field spring Aul2BoxEaseFn
---@field outSpring Aul2BoxEaseFn
---@field inSpring Aul2BoxEaseFn
---@field inOutSpring Aul2BoxEaseFn
---@field critSpring Aul2BoxEaseFn
---@field secondOrder Aul2BoxEaseFn
---@field poleZero Aul2BoxEaseFn

-- ============================================================================
-- 2. Native `.aux2` Script Module Interfaces (9 Plugins)
-- ============================================================================

---`obj.module("GfxCore_GPU")` / `B.gpu_native()` — GPU dispatch exports.
---@class GfxCoreGPUModule
local GfxCoreGPUModule = {}
---@param pulse number
---@param mode integer
---@param glow number
---@return integer token
function GfxCoreGPUModule.prepare_spectrum(pulse, mode, glow) end
---@param tokens integer[]
---@return integer token
function GfxCoreGPUModule.prepare_chain(tokens) end
---@return integer token
function GfxCoreGPUModule.prepare_quads(mode, data, w, h, nx, ny, size) end
---@param ... any
---@return integer token
function GfxCoreGPUModule.prepare_radiance_cascades(...) end
---@param ... any
---@return integer token
function GfxCoreGPUModule.prepare_fluid_step(...) end
---@param ... any
---@return integer token
function GfxCoreGPUModule.prepare_kawase_bloom(...) end
---@param ... any
---@return integer token
function GfxCoreGPUModule.prepare_kuwahara(...) end
---@param ... any
---@return integer token
function GfxCoreGPUModule.prepare_jfa_sdf(...) end
---@param ... any
---@return integer token
function GfxCoreGPUModule.prepare_lut3d(...) end
---@param ... any
---@return integer token
function GfxCoreGPUModule.prepare_agx_spectral(...) end
---@param slot integer
---@param size integer
---@param rgb_data number[]
---@return boolean
function GfxCoreGPUModule.set_lut3d(slot, size, rgb_data) end
---@return boolean
function GfxCoreGPUModule.clear_vram_cache() end
---@return table<string, integer>
function GfxCoreGPUModule.get_capabilities() end

---`obj.module("PerfOpt")` / `B.opt.native()` — 17 GPU fast filter & telemetry exports.
---@class PerfOptModule
local PerfOptModule = {}
---@return number microseconds
function PerfOptModule.qpc_us() end
---@param tag string
---@param elapsed_us number
---@param gc_kb? number
---@param draws? integer
---@param readbacks? integer
---@return boolean
function PerfOptModule.record_metric(tag, elapsed_us, gc_kb, draws, readbacks) end
---@param severity integer
---@param msg string
---@return boolean
function PerfOptModule.record_alert(severity, msg) end
---@return table
function PerfOptModule.get_metrics() end
---@param ... any
---@return integer token
function PerfOptModule.prepare_fast_blur(...) end
---@param ... any
---@return integer token
function PerfOptModule.prepare_fast_glow(...) end
---@param ... any
---@return integer token
function PerfOptModule.prepare_fast_outline(...) end
---@param ... any
---@return integer token
function PerfOptModule.prepare_anime4k(...) end
---@param ... any
---@return integer token
function PerfOptModule.prepare_cas(...) end
---@param ... any
---@return integer token
function PerfOptModule.prepare_oklab_key(...) end
---@param ... any
---@return integer token
function PerfOptModule.prepare_noise_grain(...) end
---@param ... any
---@return integer token
function PerfOptModule.prepare_stats(...) end
---@return table stats, integer[] histogram
function PerfOptModule.get_last_stats() end
---@return integer[]
function PerfOptModule.get_last_histogram() end
---@return boolean
function PerfOptModule.purge_caches() end
---@return table<string, integer>
function PerfOptModule.get_capabilities() end

---`obj.module("AudioKit_Bridge")` / `B.audio_native()` — Audio DSP & MIR exports.
---@class AudioKitModule
local AudioKitModule = {}
---@param path string
---@param layer? integer
---@param frame? integer
---@param length? integer
---@return boolean|integer
function AudioKitModule.soundregister(path, layer, frame, length) end
---@param wav_path string
---@param fps? number Frame rate for beat and onset indices, default 60
---@param track? integer Zero-based audio stream
---@param summary? integer 1 for tempo metadata only
---@return table|userdata analysis
function AudioKitModule.analyze_wav_beats(wav_path, fps, track, summary) end
---@param path string
---@param position_sec number Absolute media time
---@param track? integer Zero-based audio stream
---@param speed_ratio? number 1 for normal playback
---@return table sample Check sample.ok == 1
function AudioKitModule.media_audio_at(path, position_sec, track, speed_ratio) end
---@param pcm number[] Signed 16-bit samples
---@param rate integer
---@param band integer 1 full, 2 bass, 3 mids, 4 treble
---@param count? integer
---@param mode? integer For band 1, 1 also returns PCM and peak, 2 also estimates pitch
---@return number rms, number? peak, number[]? normalized, number? pitch_hz
function AudioKitModule.frame_band_rms(pcm, rate, band, count, mode) end
---@param pcm number[] Left or mono samples
---@param sample_rate integer
---@param right? number[]
---@return number lufs
function AudioKitModule.measure_lufs(pcm, sample_rate, right) end
---@param ... any
---@return table
function AudioKitModule.live_bus(...) end
---@return table<string, integer>
function AudioKitModule.get_capabilities() end

---`obj.module("Mesh3D")` — 8 hardware 4xMSAA PBR exports.
---@class Mesh3DModule
local Mesh3DModule = {}
---@param ... any
---@return integer token
function Mesh3DModule.prepare_render(...) end
---@param request table
---@param vertices_xyz number[]
---@param triangles integer[] Zero-based triangle indices
---@param groups? integer[] One material index per triangle
---@return integer token
function Mesh3DModule.prepare_geometry(request, vertices_xyz, triangles, groups) end
---@param path string
---@return boolean
function Mesh3DModule.preload_mesh(path) end
---@param path string
---@return table
function Mesh3DModule.get_mesh_info(path) end
---@return boolean
function Mesh3DModule.clear_cache() end
---@return table<string, integer>
function Mesh3DModule.get_capabilities() end

---`obj.module("SmartFX")` — 10 GPU neural / guided-filter exports.
---@class SmartFXModule
local SmartFXModule = {}
---@param ... any
---@return integer token
function SmartFXModule.prepare_anime4k(...) end
---@param ... any
---@return integer token
function SmartFXModule.prepare_depth_relight(...) end
---@param ... any
---@return integer token
function SmartFXModule.prepare_matting(...) end
---@param ... any
---@return integer token
function SmartFXModule.prepare_denoise(...) end
---@param ... any
---@return integer token
function SmartFXModule.prepare_frame_interp(...) end
---@param ... any
---@return integer token
function SmartFXModule.prepare_inpaint(...) end
---@param model_path string
---@return table
function SmartFXModule.inspect_model(model_path) end
---@return table<string, integer>
function SmartFXModule.get_capabilities() end
---@return boolean
function SmartFXModule.clear_cache() end

---`obj.module("ParticleFX")` — 7 GPU 1M-particle, MPM & volumetric exports.
---@class ParticleFXModule
local ParticleFXModule = {}
---@param ... any
---@return integer token
function ParticleFXModule.prepare_particles(...) end
---@param ... any
---@return integer token
function ParticleFXModule.prepare_clouds(...) end
---@param ... any
---@return integer token
function ParticleFXModule.prepare_fire_smoke(...) end
---@param ... any
---@return integer token
function ParticleFXModule.prepare_mpm_2d(...) end
---@return boolean
function ParticleFXModule.clear_cache() end
---@return table<string, integer>
function ParticleFXModule.get_capabilities() end

---`obj.module("CompKit")` — 14 optical flow, keying, roto & VFX exports.
---@class CompKitModule
local CompKitModule = {}
---@param ... any
---@return integer token
function CompKitModule.prepare_rsmb(...) end
---@param ... any
---@return integer token
function CompKitModule.prepare_retime_mosh(...) end
---@param ... any
---@return integer token
function CompKitModule.prepare_svgf(...) end
---@param ... any
---@return integer token
function CompKitModule.prepare_ibk_key(...) end
---@param ... any
---@return integer token
function CompKitModule.prepare_bezier_roto(...) end
---@param ... any
---@return integer token
function CompKitModule.prepare_planar_track(...) end
---@param ... any
---@return integer token
function CompKitModule.prepare_optical_flares(...) end
---@param ... any
---@return integer token
function CompKitModule.prepare_z_defocus(...) end
---@param ... any
---@return integer token
function CompKitModule.prepare_stabilizer(...) end
---@param ... any
---@return integer token
function CompKitModule.prepare_smartvector_uv(...) end
---@param ... any
---@return integer token
function CompKitModule.prepare_laplacian_blend(...) end
---@return integer freed_kb
function CompKitModule.clear_cache() end
---@return table<string, integer>
function CompKitModule.get_capabilities() end

---`obj.module("ColorIO")` — 9 ACES 2.0, GPU Scopes & EXR AOV exports.
---@class ColorIOModule
local ColorIOModule = {}
---@param ... any
---@return integer token
function ColorIOModule.prepare_aces_grade(...) end
---@param ... any
---@return integer token
function ColorIOModule.prepare_scopes(...) end
---@return table<string, integer>
function ColorIOModule.get_capabilities() end
---@return boolean
function ColorIOModule.clear_cache() end
---@return table<string, number>
function ColorIOModule.get_last_scope_stats() end
---@return table
function ColorIOModule.get_project_prefs() end
---@param layer_name string
---@return boolean
function ColorIOModule.set_exr_aov_layer(layer_name) end
---@param exr_path string
---@return string[]
function ColorIOModule.list_exr_layers(exr_path) end

---`obj.module("TextVec")` — 7 SVG/Lottie/MTSDF typography exports.
---@class TextVecModule
local TextVecModule = {}
---@param ... any
---@return integer token
function TextVecModule.prepare_svg_lottie(...) end
---@param ... any
---@return integer token
function TextVecModule.prepare_mtsdf_text(...) end
---@param ... any
---@return integer token
function TextVecModule.prepare_shape(...) end
---@param path string
---@return table
function TextVecModule.get_file_info(path) end
---@return boolean
function TextVecModule.clear_cache() end
---@return table<string, integer>
function TextVecModule.get_capabilities() end

-- ============================================================================
-- 3. `Aul2BoxCore` (`aul2box_core.mod2`) — Native exports (additional methods below)
-- ============================================================================

---Native x64 C++20/AVX2+SSE2 Script Module (`obj.module("aul2box_core")` / `B.core()`).
---Core module with 221 registered functions.
---@class Aul2BoxCore
local Aul2BoxCore = {}

-- Group A: Runtime, Safety, Handles & Diagnostics (9 exports)
---@return table<string, number> info `{version, host_ver, avx2_hw, fma3_hw, avx512_hw, avx2_active, threads, ram_used, ram_budget, live_handles}`
function Aul2BoxCore.info() end
---@return table<string, number> stats Alias for `info()`
function Aul2BoxCore.stats() end
---@param force boolean Force SSE2 baseline fallback when `true`
---@return boolean avx2_active
function Aul2BoxCore.set_force_sse2(force) end
---@param mb number RAM budget in MiB (clamped to `[64, 2048]`)
---@return boolean ok
function Aul2BoxCore.set_ram_budget(mb) end
---@param kind? integer Optional handle kind filter (`0` = purge all)
---@return number freed_count
function Aul2BoxCore.purge_cache(kind) end
---@param handle number Opaque 53-bit native handle
---@return boolean destroyed
function Aul2BoxCore.destroy(handle) end
---@param handle number Opaque 53-bit native handle
---@return boolean valid
function Aul2BoxCore.is_valid(handle) end
---@return integer count Current live native handle count
function Aul2BoxCore.handle_count() end
---@param handle number Opaque handle to wrap with automatic `__gc` finalizer
---@return userdata|number wrapped
function Aul2BoxCore.wrap_handle(handle) end

-- Group B: PBR, Geometry & BVH (19 exports)
---@param width integer
---@param height integer
---@param bg_r? number
---@param bg_g? number
---@param bg_b? number
---@param bg_a? number
---@return number scene_handle
function Aul2BoxCore.pbr_scene_create(width, height, bg_r, bg_g, bg_b, bg_a) end
---@param scene number
---@param eye_x number
---@param eye_y number
---@param eye_z number
---@param tgt_x number
---@param tgt_y number
---@param tgt_z number
---@param fov_deg? number
---@param near_z? number
---@param far_z? number
---@return boolean
function Aul2BoxCore.pbr_set_camera(scene, eye_x, eye_y, eye_z, tgt_x, tgt_y, tgt_z, fov_deg, near_z, far_z) end
---@param scene number
---@param kind integer `0=directional, 1=point, 2=spot`
---@param px number
---@param py number
---@param pz number
---@param cr number
---@param cg number
---@param cb number
---@param range? number
---@param cast_shadow? boolean
---@param dx? number
---@param dy? number
---@param dz? number
---@return integer light_index
function Aul2BoxCore.pbr_add_light(scene, kind, px, py, pz, cr, cg, cb, range, cast_shadow, dx, dy, dz) end
---@param scene number
---@param sh27 number[] 27-coefficient L2 Spherical Harmonics RGB array
---@return boolean
function Aul2BoxCore.pbr_set_ibl_sh(scene, sh27) end
---@param env_rgba userdata Equirectangular RGBA pixel buffer
---@param w integer
---@param h integer
---@return number[] sh27
function Aul2BoxCore.pbr_bake_sh_from_env(env_rgba, w, h) end
---@param scene number
---@param kind "sphere"|"box"|"torus"|"plane"|"cylinder"|string
---@param p1? number
---@param p2? number
---@param seg_u? integer
---@param seg_v? integer
---@param tx? number
---@param ty? number
---@param tz? number
---@return integer mesh_index
function Aul2BoxCore.pbr_add_primitive(scene, kind, p1, p2, seg_u, seg_v, tx, ty, tz) end
---@param scene number
---@param verts number[] Flat vertex positions/attributes
---@param indices integer[] Triangle index list
---@return integer mesh_index
function Aul2BoxCore.pbr_add_mesh(scene, verts, indices) end
---@param scene number
---@param source string File path or inline OBJ text
---@param is_text? boolean Set true for inline text
---@return integer mesh_index
function Aul2BoxCore.pbr_load_obj(scene, source, is_text) end
---@param scene number
---@param mesh_idx integer
---@param r number
---@param g number
---@param b number
---@param metallic? number
---@param roughness? number
---@param anisotropy? number
---@param clearcoat? number
---@param emissive_r? number
---@param emissive_g? number
---@param emissive_b? number
---@return boolean
function Aul2BoxCore.pbr_set_material(scene, mesh_idx, r, g, b, metallic, roughness, anisotropy, clearcoat, emissive_r, emissive_g, emissive_b) end
---@param verts number[] Rest vertices (flat xyz)
---@param bone_ids integer[] 4 bone indices per vertex
---@param bone_weights number[] 4 weights per vertex
---@param dual_quats number[] Flat dual quaternions (8 doubles per bone)
---@return number[] skinned_verts
function Aul2BoxCore.pbr_skin_dq(verts, bone_ids, bone_weights, dual_quats) end
---@param scene number
---@param out_rgba userdata Destination RGBA pixel buffer
---@param w? integer
---@param h? integer
---@param tonemap? integer `0=AgX, 1=PBRNeutral, 2=ACES, 3=None`
---@param exposure_ev? number
---@param ssao_str? number
---@param shadow_soft? number
---@return boolean
function Aul2BoxCore.pbr_render(scene, out_rgba, w, h, tonemap, exposure_ev, ssao_str, shadow_soft) end
---@param flat_xy number[] Flat `[x0, y0, x1, y1, ...]` polygon coordinates
---@return integer[] tri_indices
function Aul2BoxCore.geom_earcut(flat_xy) end
---@param flat_xy number[]
---@param depth? number
---@param bevel? number
---@return number[] verts, integer[] indices
function Aul2BoxCore.geom_extrude_bevel(flat_xy, depth, bevel) end
---@param verts number[]
---@param indices integer[]
---@param iterations? integer
---@return number[] out_verts, integer[] out_indices
function Aul2BoxCore.geom_subdivide_loop(verts, indices, iterations) end
---@param field number[] Scalar 2D grid
---@param w integer
---@param h integer
---@param iso? number
---@return number[] segments Flat `[x0,y0,x1,y1,...]`
function Aul2BoxCore.geom_marching_squares(field, w, h, iso) end
---@param width number
---@param height number
---@param min_dist number
---@param seed? integer
---@param max_pts? integer
---@return number[] flat_xy
function Aul2BoxCore.geom_poisson_disk(width, height, min_dist, seed, max_pts) end
---@param count integer
---@return number[] flat_xyz
function Aul2BoxCore.geom_fibonacci_sphere(count) end
---@param verts number[] Flat xyz vertex array
---@param indices integer[] Triangle index array
---@return number bvh_handle
function Aul2BoxCore.bvh_build(verts, indices) end
---@param bvh number
---@param ox number
---@param oy number
---@param oz number
---@param dx number
---@param dy number
---@param dz number
---@param max_t? number
---@return boolean hit, number t, integer tri_idx, number u, number v, number nx, number ny, number nz
function Aul2BoxCore.bvh_raycast(bvh, ox, oy, oz, dx, dy, dz, max_t) end

-- Group C: Particles, Fluid & XPBD (28 exports)
---@param capacity? integer
---@param seed? integer
---@return number particle_handle
function Aul2BoxCore.particle_create(capacity, seed) end
---@param h number
---@param count integer
---@param shape? "sphere"|"box"|"ring"|"cone"|string
---@param cx? number
---@param cy? number
---@param cz? number
---@param radius? number
---@param speed? number
---@param life? number
---@return integer emitted
function Aul2BoxCore.particle_emit(h, count, shape, cx, cy, cz, radius, speed, life) end
---@param h number
---@param kind "curl"|"gravity"|"vortex"|"attractor"|"drag"|string
---@param p1? number
---@param p2? number
---@param p3? number
---@param p4? number
---@param p5? number
---@return integer field_count
function Aul2BoxCore.particle_add_field(h, kind, p1, p2, p3, p4, p5) end
---@param h number
---@return boolean
function Aul2BoxCore.particle_clear_fields(h) end
---@param h number
---@param edt_handle number
---@param restitution? number
---@param friction? number
---@return boolean
function Aul2BoxCore.particle_set_sdf_collider(h, edt_handle, restitution, friction) end
---@param h number
---@param target_frame integer
---@param fps? number
---@param substeps? integer
---@return integer current_frame
function Aul2BoxCore.particle_step_frame(h, target_frame, fps, substeps) end
---@param h number
---@param r_sep? number
---@param r_align? number
---@param dt? number
---@return boolean
function Aul2BoxCore.particle_boids_step(h, r_sep, r_align, dt) end
---@param h number
---@param smoothing_r? number
---@param rest_density? number
---@param stiffness? number
---@param dt? number
---@return boolean
function Aul2BoxCore.particle_sph_step(h, smoothing_r, rest_density, stiffness, dt) end
---@param h number
---@param cam_x number
---@param cam_y number
---@param cam_z number
---@param fwd_x number
---@param fwd_y number
---@param fwd_z number
---@param back_to_front? boolean
---@return integer alive_count
function Aul2BoxCore.particle_sort_depth(h, cam_x, cam_y, cam_z, fwd_x, fwd_y, fwd_z, back_to_front) end
---@param h number
---@param max_trails? integer
---@param width? number
---@return number[] ribbon_verts
function Aul2BoxCore.particle_build_ribbons(h, max_trails, width) end
---@param h number
---@return table<string, number> stats
function Aul2BoxCore.particle_get_stats(h) end
---@param h number
---@return string hex_hash
function Aul2BoxCore.particle_state_hash(h) end
---@param h number
---@param out_rgba userdata
---@param w integer
---@param h_img integer
---@param cam_x? number
---@param cam_y? number
---@param cam_z? number
---@param tgt_x? number
---@param tgt_y? number
---@param tgt_z? number
---@param fov_deg? number
---@param sprite_scale? number
---@param blend_mode? integer
---@return boolean
function Aul2BoxCore.particle_render_rgba(h, out_rgba, w, h_img, cam_x, cam_y, cam_z, tgt_x, tgt_y, tgt_z, fov_deg, sprite_scale, blend_mode) end
---@param gw? integer
---@param gh? integer
---@param visc? number
---@param vort_conf? number
---@param decay? number
---@return number fluid_handle
function Aul2BoxCore.fluid_create(gw, gh, visc, vort_conf, decay) end
---@param h number
---@param x number
---@param y number
---@param vx number
---@param vy number
---@param r? number
---@param g? number
---@param b? number
---@param radius? number
---@return boolean
function Aul2BoxCore.fluid_inject(h, x, y, vx, vy, r, g, b, radius) end
---@param h number
---@param cx number
---@param cy number
---@param radius number
---@return boolean
function Aul2BoxCore.fluid_set_obstacle(h, cx, cy, radius) end
---@param h number
---@param target_frame integer
---@param fps? number
---@return integer current_frame
function Aul2BoxCore.fluid_step_frame(h, target_frame, fps) end
---@param h number
---@param out_rgba userdata
---@param w? integer
---@param h_img? integer
---@param view_mode? integer
---@return boolean
function Aul2BoxCore.fluid_export_rgba(h, out_rgba, w, h_img, view_mode) end
---@param h number
---@return table<string, number> stats, string hash
function Aul2BoxCore.fluid_get_stats(h) end
---@param gx? number
---@param gy? number
---@param gz? number
---@param floor_y? number
---@param enable_floor? boolean
---@return number xpbd_handle
function Aul2BoxCore.xpbd_create(gx, gy, gz, floor_y, enable_floor) end
---@param h number
---@param px number
---@param py number
---@param pz number
---@param vx? number
---@param vy? number
---@param vz? number
---@param mass? number
---@param radius? number
---@param restitution? number
---@return integer rigid_index
function Aul2BoxCore.xpbd_add_rigid(h, px, py, pz, vx, vy, vz, mass, radius, restitution) end
---@param h number
---@param nx integer
---@param ny integer
---@param width number
---@param height number
---@param stretch_compliance? number
---@param bend_compliance? number
---@return integer base_vertex, integer count
function Aul2BoxCore.xpbd_add_cloth(h, nx, ny, width, height, stretch_compliance, bend_compliance) end
---@param h number
---@param verts_xy number[] Flat XY pairs
---@param tris_idx integer[] Zero-based triangles
---@param compliance? number
---@return integer base_vertex
function Aul2BoxCore.xpbd_add_softbody(h, verts_xy, tris_idx, compliance) end
---@param h number
---@param width number
---@param height number
---@param num_shards integer
---@param impact_x? number
---@param impact_y? number
---@param impulse? number
---@param seed? integer
---@return integer spawned
function Aul2BoxCore.xpbd_fracture_voronoi(h, width, height, num_shards, impact_x, impact_y, impulse, seed) end
---@param h number
---@param target_frame integer
---@param fps? number
---@param substeps? integer
---@return integer current_frame
function Aul2BoxCore.xpbd_step_frame(h, target_frame, fps, substeps) end
---@param h number
---@param rigid_idx integer
---@return number[] state10 `[px,py,pz,qx,qy,qz,qw,vx,vy,vz]`
function Aul2BoxCore.xpbd_get_rigid(h, rigid_idx) end
---@param h number
---@return number[] flat_xyz
function Aul2BoxCore.xpbd_get_cloth_verts(h) end
---@param h number
---@return string hex_hash
function Aul2BoxCore.xpbd_state_hash(h) end

-- Group D: Color, LUT3D, OptFlow, Deform, EDT & Dither (33 exports)
---@param r number
---@param g number
---@param b number
---@return number lr, number lg, number lb
function Aul2BoxCore.srgb_to_linear(r, g, b) end
---@param r number
---@param g number
---@param b number
---@return number sr, number sg, number sb
function Aul2BoxCore.linear_to_srgb(r, g, b) end
---@param r number
---@param g number
---@param b number
---@return number L, number a, number b_ok
function Aul2BoxCore.rgb_to_oklab(r, g, b) end
---@param L number
---@param a number
---@param b_ok number
---@return number r, number g, number b
function Aul2BoxCore.oklab_to_rgb(L, a, b_ok) end
---@param r number
---@param g number
---@param b number
---@return number L, number C, number h
function Aul2BoxCore.rgb_to_oklch(r, g, b) end
---@param L number
---@param C number
---@param h number
---@return number r, number g, number b
function Aul2BoxCore.oklch_to_rgb(L, C, h) end
---@param r number
---@param g number
---@param b number
---@param ref_nits? number
---@return number Jz, number az, number bz
function Aul2BoxCore.rgb_to_jzazbz(r, g, b, ref_nits) end
---@param Jz number
---@param az number
---@param bz number
---@param ref_nits? number
---@return number r, number g, number b
function Aul2BoxCore.jzazbz_to_rgb(Jz, az, bz, ref_nits) end
---@param L1 number
---@param a1 number
---@param b1 number
---@param L2 number
---@param a2 number
---@param b2 number
---@return number delta_e
function Aul2BoxCore.ciede2000(L1, a1, b1, L2, a2, b2) end
---@param r number
---@param g number
---@param b number
---@param exposure_ev? number
---@param punchy? boolean
---@return number tr, number tg, number tb
function Aul2BoxCore.tonemap_agx(r, g, b, exposure_ev, punchy) end
---@param r number
---@param g number
---@param b number
---@return number tr, number tg, number tb
function Aul2BoxCore.tonemap_pbr_neutral(r, g, b) end
---@param r number
---@param g number
---@param b number
---@return number tr, number tg, number tb
function Aul2BoxCore.tonemap_aces(r, g, b) end
---@param rgba userdata
---@param w integer
---@param h integer
---@param exposure_ev? number
---@param punchy? number
---@return boolean
function Aul2BoxCore.tonemap_rgba_batch(rgba, w, h, exposure_ev, punchy) end
---@param source string File path or inline .cube text
---@param is_text? boolean Set true for inline text
---@return number lut_handle
function Aul2BoxCore.lut3d_load_cube(source, is_text) end
---@param size? integer Cube dimension (default 33)
---@return number lut_handle
function Aul2BoxCore.lut3d_create_identity(size) end
---@param h number
---@param r number
---@param g number
---@param b number
---@return number or_, number og, number ob
function Aul2BoxCore.lut3d_eval(h, r, g, b) end
---@param h number
---@param rgba userdata
---@param w integer
---@param h_img integer
---@param strength? number
---@return boolean
function Aul2BoxCore.lut3d_apply_rgba(h, rgba, w, h_img, strength) end
---@param h number
---@param dst_rgba userdata
---@param w? integer
---@param h_img? integer
---@return boolean
function Aul2BoxCore.lut3d_export_strip(h, dst_rgba, w, h_img) end
---@param dst_rgba userdata
---@param w integer At least size squared
---@param h integer At least size
---@param size integer LUT dimension from 2 to 65
---@param rgb_data number[]
---@return boolean
function Aul2BoxCore.lut3d_fill_strip(dst_rgba, w, h, size, rgb_data) end
---@param src_rgba userdata
---@param sw integer
---@param sh integer
---@param ref_rgba userdata
---@param rw integer
---@param rh integer
---@param iters? integer
---@return number lut_handle
function Aul2BoxCore.color_transfer_wasserstein(src_rgba, sw, sh, ref_rgba, rw, rh, iters) end
---@param img_a userdata
---@param img_b userdata
---@param w integer
---@param h integer
---@param patch_size? integer
---@return number flow_handle
function Aul2BoxCore.flow_dis_compute(img_a, img_b, w, h, patch_size) end
---@param flow_h number
---@param x number
---@param y number
---@return number vx, number vy
function Aul2BoxCore.flow_sample(flow_h, x, y) end
---@param flow_h number
---@return number mean_u, number mean_v
function Aul2BoxCore.flow_stats(flow_h) end
---@param flow_h number
---@param src_rgba userdata
---@param dst_rgba userdata
---@param w? integer
---@param h? integer
---@param scale? number
---@return boolean
function Aul2BoxCore.flow_warp_rgba(flow_h, src_rgba, dst_rgba, w, h, scale) end
---@param pts number[] Flat `[x0,y0,...]`
---@param p_handles number[] Rest control points
---@param q_handles number[] Target control points
---@param mode? integer `0=rigid, 1=similarity, 2=affine`
---@param alpha? number
---@return number[] deformed_pts
function Aul2BoxCore.mls_deform_points(pts, p_handles, q_handles, mode, alpha) end
---@param src_rgba userdata
---@param dst_rgba userdata
---@param w integer
---@param h integer
---@param p_handles number[]
---@param q_handles number[]
---@param mode? integer
---@param alpha? number
---@return boolean
function Aul2BoxCore.mls_warp_rgba(src_rgba, dst_rgba, w, h, p_handles, q_handles, mode, alpha) end
---@param verts number[] Flat 2D mesh vertices
---@param tris integer[] Triangle indices
---@param pin_indices integer[] Pinned vertex indices
---@return number arap_handle
function Aul2BoxCore.arap_create(verts, tris, pin_indices) end
---@param arap_h number
---@param pin_targets number[] Flat target XY coords for pinned vertices
---@param iters? integer
---@return number[] solved_verts
function Aul2BoxCore.arap_solve(arap_h, pin_targets, iters) end
---@param src_rgba userdata
---@param dst_rgba userdata
---@param sw integer
---@param sh integer
---@param dw integer
---@param dh integer
---@param H9 number[] 3x3 homography
---@return boolean
function Aul2BoxCore.ewa_warp_rgba(src_rgba, dst_rgba, sw, sh, dw, dh, H9) end
---@param src_rgba userdata
---@param dst_rgba userdata
---@param sw integer
---@param sh integer
---@param dw integer
---@param dh integer
---@return boolean
function Aul2BoxCore.lanczos3_resize_rgba(src_rgba, dst_rgba, sw, sh, dw, dh) end
---@param rgba userdata
---@param w integer
---@param h integer
---@param alpha_thresh? integer
---@return number edt_handle
function Aul2BoxCore.edt_exact(rgba, w, h, alpha_thresh) end
---@param edt_h number
---@param x number
---@param y number
---@return number signed_dist, number grad_x, number grad_y
function Aul2BoxCore.sdf_sample(edt_h, x, y) end
---@param rgba userdata
---@param w integer
---@param h integer
---@param levels? integer
---@return boolean
function Aul2BoxCore.dither_ostromoukhov(rgba, w, h, levels) end

-- Group E-I: Noise, Motion, Math, MIR, Typo & Layout (52 exports)
---@param x number
---@param y number
---@param seed? integer
---@return number val, number dx, number dy
function Aul2BoxCore.simplex2s_2d(x, y, seed) end
---@param x number
---@param y number
---@param z number
---@param seed? integer
---@return number val, number dx, number dy, number dz
function Aul2BoxCore.simplex2s_3d(x, y, z, seed) end
---@param x number
---@param y number
---@param z number
---@param w number
---@param seed? integer
---@return number val, number dx, number dy, number dz, number dw
function Aul2BoxCore.simplex2s_4d(x, y, z, w, seed) end
---@param xs number[]
---@param ys number[]
---@param seed? integer
---@return number[] vals, number[] dxs, number[] dys
function Aul2BoxCore.simplex2s_2d_batch(xs, ys, seed) end
---@param xs number[]
---@param ys number[]
---@param zs number[]
---@param seed? integer
---@return number[] vals, number[] dxs, number[] dys, number[] dzs
function Aul2BoxCore.simplex2s_3d_batch(xs, ys, zs, seed) end
---@param x number
---@param y number
---@param seed? integer
---@param edt_handle? number
---@param blend_dist? number
---@return number vx, number vy
function Aul2BoxCore.curl_noise_2d(x, y, seed, edt_handle, blend_dist) end
---@param x number
---@param y number
---@param z number
---@param seed? integer
---@param freq? number
---@return number vx, number vy, number vz
function Aul2BoxCore.curl_noise_3d(x, y, z, seed, freq) end
---@param xs number[]
---@param ys number[]
---@param zs number[]
---@param seed? integer
---@param freq? number
---@param amp? number
---@return number[] vxs, number[] vys, number[] vzs
function Aul2BoxCore.curl_noise_3d_batch(xs, ys, zs, seed, freq, amp) end
---@param x number
---@param y number
---@param seed? integer
---@return number value
function Aul2BoxCore.perlin_worley(x, y, seed) end
---@param x number
---@param y number
---@param smooth_k? number
---@param seed? integer
---@return number smin_f1, number edge_dist, number cell_id
function Aul2BoxCore.worley_smin(x, y, smooth_k, seed) end
---@param x number
---@param y number
---@param freq? number
---@param angle? number
---@param bandwidth? number
---@param seed? integer
---@return number value
function Aul2BoxCore.gabor_noise(x, y, freq, angle, bandwidth, seed) end
---@param x number
---@param y number
---@param freq? number
---@param angle? number
---@param bandwidth? number
---@param seed? integer
---@return number sin_phase, number phase
function Aul2BoxCore.phasor_noise(x, y, freq, angle, bandwidth, seed) end
---@param x number
---@param y number
---@param octaves? integer
---@param lacunarity? number
---@param gain? number
---@param warp? number
---@param seed? integer
---@return number val, number dx, number dy
function Aul2BoxCore.turb_swiss(x, y, octaves, lacunarity, gain, warp, seed) end
---@param x number
---@param y number
---@param octaves? integer
---@param lacunarity? number
---@param gain? number
---@param warp? number
---@param seed? integer
---@return number val, number dx, number dy
function Aul2BoxCore.turb_jordan(x, y, octaves, lacunarity, gain, warp, seed) end
---@param px number
---@param py number
---@param pz number
---@param filaments number[] Groups of ax, ay, az, bx, by, bz, circulation, core radius
---@return number vx, number vy, number vz
function Aul2BoxCore.vortex_biot_savart(px, py, pz, filaments) end
---@param c0 integer
---@param c1 integer
---@param c2 integer
---@param c3 integer
---@param k0 integer
---@param k1 integer
---@return number[] u4
function Aul2BoxCore.prng_philox(c0, c1, c2, c3, k0, k1) end
---@param seed integer
---@return number u01
function Aul2BoxCore.prng_pcg32(seed) end
---@param x number
---@param y number
---@return number ign_val
function Aul2BoxCore.ign(x, y) end
---@param n number
---@return number u, number v
function Aul2BoxCore.r2_seq(n) end
---@param t number
---@param x1 number
---@param y1 number
---@param x2 number
---@param y2 number
---@return number y, number dydt
function Aul2BoxCore.cubic_bezier(t, x1, y1, x2, y2) end
---@param flat_xyz number[]
---@param closed? integer
---@param t0x? number
---@param t0y? number
---@param t0z? number
---@return number spline_handle, number total_length
function Aul2BoxCore.spline_create(flat_xyz, closed, t0x, t0y, t0z) end
---@param spline_h number
---@param s_norm number
---@return number px, number py, number pz, number tx, number ty, number tz
function Aul2BoxCore.spline_eval_arclen(spline_h, s_norm) end
---@param flat_xyz number[]
---@param up_x? number
---@param up_y? number
---@param up_z? number
---@return number[] frames Flat `[T, N, B]` per point
function Aul2BoxCore.rmf_bishop_frames(flat_xyz, up_x, up_y, up_z) end
---@param f number
---@param zeta number
---@param r? number
---@param x0? number
---@return number dyn_handle
function Aul2BoxCore.dynamics2_create(f, zeta, r, x0) end
---@param dyn_h number
---@param x number
---@param dt? number
---@return number y, number yd
function Aul2BoxCore.dynamics2_step(dyn_h, x, dt) end
---@param f_min? number
---@param beta? number
---@param d_cutoff? number
---@return number oe_handle
function Aul2BoxCore.one_euro_create(f_min, beta, d_cutoff) end
---@param oe_h number
---@param x number
---@param dt? number
---@return number filtered
function Aul2BoxCore.one_euro_step(oe_h, x, dt) end
---@param joints_xyz number[]
---@param tx number
---@param ty number
---@param tz number
---@param iters? integer
---@param tol? number
---@return number[] solved_xyz
function Aul2BoxCore.fabrik_solve(joints_xyz, tx, ty, tz, iters, tol) end
---@param a_pts number[]
---@param b_pts number[]
---@param eps? number
---@param iters? integer
---@return number[] transport_plan
function Aul2BoxCore.ot_sinkhorn(a_pts, b_pts, eps, iters) end
---@param a_xyz number[] Flat XYZ triples
---@param b_xyz number[] Same point count as a_xyz
---@return integer[] permutation
function Aul2BoxCore.morph_hilbert_match(a_xyz, b_xyz) end
---@param x integer 0..1023
---@param y integer 0..1023
---@param z integer 0..1023
---@return number morton_code
function Aul2BoxCore.morton3d_encode(x, y, z) end
---@param x integer 0..1023
---@param y integer 0..1023
---@param z integer 0..1023
---@return number hilbert_code
function Aul2BoxCore.hilbert3d_encode(x, y, z) end
---@param x1 number
---@param y1 number
---@param z1 number
---@param w1 number
---@param x2 number
---@param y2 number
---@param z2 number
---@param w2 number
---@param t number
---@return number x, number y, number z, number w
function Aul2BoxCore.quat_slerp(x1, y1, z1, w1, x2, y2, z2, w2, t) end
---@param q16 number[] 4 quaternions `[x,y,z,w]*4`
---@param t number
---@return number x, number y, number z, number w
function Aul2BoxCore.quat_squad(q16, t) end
---@param dq1 number[] 8-float dual quaternion
---@param dq2 number[] 8-float dual quaternion
---@param t number
---@return number[] dq_out
function Aul2BoxCore.dual_quat_sclerp(dq1, dq2, t) end
---@param op "sin"|"cos"|"tan"|"exp"|"log"|"sqrt"|"mul"|"div"|"pow"|string
---@param a number
---@param da number
---@param b? number
---@param db? number
---@return number val, number deriv
function Aul2BoxCore.dual_num_eval(op, a, da, b, db) end
---@param m9 number[] Row-major 3x3 matrix
---@return number[] U9, number[] S3, number[] V9
function Aul2BoxCore.svd3x3(m9) end
---@param m9 number[] Symmetric 3x3 matrix
---@return number[] evals3, number[] evecs9
function Aul2BoxCore.eigen_sym3x3(m9) end
---@param src_xy number[]
---@param dst_xy number[]
---@return number[] H9
function Aul2BoxCore.homography_dlt(src_xy, dst_xy) end
---@param src_xyz number[]
---@param dst_xyz number[]
---@param allow_scale? boolean
---@return number[] R9, number[] t3, number scale
function Aul2BoxCore.kabsch_align(src_xyz, dst_xyz, allow_scale) end
---@param q? number Process noise
---@param r? number Measurement noise
---@return number kalman_handle
function Aul2BoxCore.kalman_create(q, r) end
---@param kh number
---@param z number
---@param dt? number
---@return number x, number v
function Aul2BoxCore.kalman_update(kh, z, dt) end
---@param signal number[]
---@param window? integer Odd window size (3..51)
---@param poly_order? integer
---@param deriv_order? integer
---@return number[] filtered
function Aul2BoxCore.savgol_filter(signal, window, poly_order, deriv_order) end
---@param pcm number[]
---@param window_type? integer `0=Hann, 1=Hamming, 2=Blackman`
---@return number[] mag, number[] phase
function Aul2BoxCore.audio_fft(pcm, window_type) end
---@param sample_rate? number
---@return number mir_handle
function Aul2BoxCore.audio_mir_create(sample_rate) end
---@param mir_h number
---@param pcm number[]
---@param sample_rate? number
---@return number[] cqt_bins, number[] chroma12
function Aul2BoxCore.audio_cqt(mir_h, pcm, sample_rate) end
---@param mir_h number
---@param pcm number[]
---@param sample_rate? number
---@param dt? number
---@return table<string, number> features
function Aul2BoxCore.audio_analyze(mir_h, pcm, sample_rate, dt) end
---@param font_name string
---@param codepoint integer
---@param size? number
---@param flatness? number
---@return number[] pts_xy, integer[] tris, integer contour_count
function Aul2BoxCore.font_outline(font_name, codepoint, size, flatness) end
---@param font_name string
---@param codepoint integer
---@param out_rgba userdata
---@param w? integer
---@param h? integer
---@param px_range? number
---@return boolean
function Aul2BoxCore.font_msdf_generate(font_name, codepoint, out_rgba, w, h, px_range) end
---@param w number
---@param h number
---@param count integer
---@param r_min number
---@param r_max number
---@param seed? integer
---@return number[] circles Flat `[x,y,r,...]`
function Aul2BoxCore.layout_circle_pack(w, h, count, r_min, r_max, seed) end
---@param seeds_xy number[]
---@param w number
---@param h number
---@param iters? integer
---@return number[] relaxed_xy
function Aul2BoxCore.layout_lloyd_voronoi(seeds_xy, w, h, iters) end
---@param nodes_xy number[]
---@param edges integer[]
---@param w number
---@param h number
---@param iters? integer
---@return number[] layout_xy
function Aul2BoxCore.layout_graph_fr(nodes_xy, edges, w, h, iters) end

-- Group J: Consolidated Best-of-Breed (24 exports)
---@param char_or_cp string|integer
---@param font_name? string
---@param size? integer
---@param bold? boolean
---@param italic? boolean
---@param flatness? number
---@return table glyph_contours
function Aul2BoxCore.glyph_extract(char_or_cp, font_name, size, bold, italic, flatness) end
---@param flat_xy number[]
---@param hole_indices? integer[]
---@return integer[] tri_indices
function Aul2BoxCore.earcut_triangulate(flat_xy, hole_indices) end
---@param scale? number Pixels per simulation unit
---@return number phys_handle
function Aul2BoxCore.phys2d_create(scale) end
---@param h number
---@param body_id? integer
---@param body_type? integer `0=static, 1=dynamic, 2=kinematic`
---@param shape? integer `1=circle, 2=box, 3=capsule, 4=polygon`
---@param x? number
---@param y? number
---@param w_or_r? number
---@param h_or_len? number
---@param angle_deg? number
---@param vx? number
---@param vy? number
---@param omega_deg? number
---@param ... any
---@return integer body_id
function Aul2BoxCore.phys2d_add_body(h, body_id, body_type, shape, x, y, w_or_r, h_or_len, angle_deg, vx, vy, omega_deg, ...) end
---@param h number
---@param nx_or_side number|string
---@param ny_or_pos number
---@param dist_or_restit? number
---@param restitution? number
---@param friction? number
---@return integer plane_count
function Aul2BoxCore.phys2d_add_plane(h, nx_or_side, ny_or_pos, dist_or_restit, restitution, friction) end
---@param h number
---@param target_frame integer
---@param fps? number
---@param substeps? integer
---@return integer current_frame
function Aul2BoxCore.phys2d_step(h, target_frame, fps, substeps) end
---@param h number
---@return number[] body_states, integer body_count
function Aul2BoxCore.phys2d_get_bodies(h) end
---@param h number
---@return boolean
function Aul2BoxCore.phys2d_destroy(h) end
---@param rgba userdata
---@param w integer
---@param h integer
---@param key_mode? integer `0..7`
---@param angle_deg? number
---@param low_thresh? number
---@param high_thresh? number
---@param reverse? boolean
---@return boolean
function Aul2BoxCore.pixel_sort(rgba, w, h, key_mode, angle_deg, low_thresh, high_thresh, reverse) end
---@param src_rgba userdata
---@param sw integer
---@param sh integer
---@param dst_rgba userdata
---@param dw integer
---@param dh integer
---@param filter? integer `0..4`
---@return boolean
function Aul2BoxCore.resize_into(src_rgba, sw, sh, dst_rgba, dw, dh, filter) end
---@param rgba userdata
---@param w integer
---@param h integer
---@param rx integer
---@param ry? integer
---@param op? integer `0..6` (erode, dilate, open, close, gradient, tophat, blackhat)
---@param shape? integer `0=rect, 1=ellipse, 2=cross`
---@return boolean
function Aul2BoxCore.morph_2d(rgba, w, h, rx, ry, op, shape) end
---@param rgba userdata
---@param w integer
---@param h integer
---@param src_pins number[]
---@param dst_pins number[]
---@param grid_step? integer
---@param mode? integer
---@param alpha? number
---@return boolean
function Aul2BoxCore.puppet_deform(rgba, w, h, src_pins, dst_pins, grid_step, mode, alpha) end
---@param rgba userdata
---@param w integer
---@param h integer
---@param thickness? number
---@param alpha_thresh? number
---@param mode? integer
---@param zoom_percent? number
---@param epsilon? number
---@param crease_degrees? number
---@param cam_x? number
---@param cam_y? number
---@param cam_z? number
---@return userdata|integer mesh_or_quad_count, number[]? vertices, number[]? uvs, number[]? normals, integer[]? order
function Aul2BoxCore.extrude_3d(rgba, w, h, thickness, alpha_thresh, mode, zoom_percent, epsilon, crease_degrees, cam_x, cam_y, cam_z) end
---@param vmd_path string
---@return number vmd_handle, integer keyframe_count
function Aul2BoxCore.vmd_load(vmd_path) end
---@param vmd_h number
---@param time_sec number
---@param fps? number
---@return table<string, number> camera
function Aul2BoxCore.vmd_get_camera(vmd_h, time_sec, fps) end
---@param vmd_h number
---@return boolean
function Aul2BoxCore.vmd_free(vmd_h) end
---@param dir_path string
---@param extension? string Extension with or without leading dot, empty for all files
---@return string[] entries
function Aul2BoxCore.dir_list(dir_path, extension) end
---@param rgba userdata
---@param w integer
---@param h integer
---@param png_path string
---@return boolean
function Aul2BoxCore.save_png(rgba, w, h, png_path) end
---@param image_path string
---@param dst_rgba? userdata
---@param dst_w? integer
---@param dst_h? integer
---@return boolean ok, integer w, integer h
function Aul2BoxCore.load_image_wic(image_path, dst_rgba, dst_w, dst_h) end
---@param limit integer
---@return integer[] primes
function Aul2BoxCore.prime_sieve(limit) end
---@return string utf8_text
function Aul2BoxCore.clipboard_get() end
---@param text string
---@return boolean
function Aul2BoxCore.clipboard_set(text) end
---@param rgba userdata
---@param w integer
---@param h integer
---@param alpha_thresh? integer
---@param connectivity? 4|8
---@return table ccl_result
function Aul2BoxCore.ccl_label(rgba, w, h, alpha_thresh, connectivity) end
---@param rgba userdata
---@param w integer
---@param h integer
---@param k? integer
---@param iters? integer
---@param quantize_inplace? boolean
---@return integer[] rgb, integer[] counts
function Aul2BoxCore.kmeans_oklab(rgba, w, h, k, iters, quantize_inplace) end

-- Group K: Frontier 2D MLS-MPM Continuum Physics (8 exports)
---@param grid_res? integer `16..256`
---@param max_particles? integer
---@return number mpm_handle
function Aul2BoxCore.mpm_create(grid_res, max_particles) end
---@param h number
---@return boolean
function Aul2BoxCore.mpm_clear(h) end
---@param h number
---@param x0 number
---@param y0 number
---@param x1 number
---@param y1 number
---@param mat? integer `0=liquid, 1=jelly, 2=snow, 3=sand`
---@param r? number
---@param g? number
---@param b? number
---@param vx? number
---@param vy? number
---@param spacing? number
---@param norm_rgb? boolean
---@return integer added
function Aul2BoxCore.mpm_add_rect(h, x0, y0, x1, y1, mat, r, g, b, vx, vy, spacing, norm_rgb) end
---@param h number
---@param rgba userdata
---@param w integer
---@param h_img integer
---@param mat? integer
---@param stride? integer
---@param vx? number
---@param vy? number
---@return integer added
function Aul2BoxCore.mpm_add_image(h, rgba, w, h_img, mat, stride, vx, vy) end
---@param h number
---@param target_frame integer
---@param substeps? integer
---@param gx? number
---@param gy? number
---@param young? number
---@param nu? number
---@param theta_c? number
---@param theta_s? number
---@param friction_deg? number
---@return integer current_frame
function Aul2BoxCore.mpm_step(h, target_frame, substeps, gx, gy, young, nu, theta_c, theta_s, friction_deg) end
---@param h number
---@param dst_rgba userdata
---@param w integer
---@param h_img integer
---@param radius? number
---@return boolean
function Aul2BoxCore.mpm_render(h, dst_rgba, w, h_img, radius) end
---@param h number
---@return table<string, number> info
function Aul2BoxCore.mpm_info(h) end
---@param a00 number
---@param a01 number
---@param a10 number
---@param a11 number
---@return number[] usv10 `[u00,u01,u10,u11, s0,s1, v00,v01,v10,v11]`
function Aul2BoxCore.svd2x2(a00, a01, a10, a11) end

-- Group L: Frontier 3D PGA, Shewchuk FMA, Topology & PDEs (10 exports)
---@param m1 number[] 8-element PGA motor
---@param m2 number[] 8-element PGA motor
---@param t number
---@return number[] motor8
function Aul2BoxCore.pga_sclerp(m1, m2, t) end
---@param motor8 number[] 8-element PGA motor
---@param flat_xyz number[] Flat 3D points
---@return number[] transformed_xyz
function Aul2BoxCore.pga_batch_transform(motor8, flat_xyz) end
---@param ax number
---@param ay number
---@param bx number
---@param by number
---@param cx number
---@param cy number
---@return number exact_orient
function Aul2BoxCore.orient2d(ax, ay, bx, by, cx, cy) end
---@param ax number
---@param ay number
---@param bx number
---@param by number
---@param cx number
---@param cy number
---@param dx number
---@param dy number
---@return number exact_incircle
function Aul2BoxCore.incircle(ax, ay, bx, by, cx, cy, dx, dy) end
---@param px number
---@param py number
---@param flat_xy number[]
---@param closed? boolean
---@return number winding_number
function Aul2BoxCore.winding_2d(px, py, flat_xy, closed) end
---@param px number
---@param py number
---@param pz number
---@param flat_xyz number[]
---@param indices integer[]
---@return number generalized_winding_number
function Aul2BoxCore.winding_3d(px, py, pz, flat_xyz, indices) end
---@param rgba userdata
---@param w integer
---@param h integer
---@param min_persistence? number
---@return table<string, integer> peak_counts
function Aul2BoxCore.persistence_filter_2d(rgba, w, h, min_persistence) end
---@param mask_rgba userdata
---@param seed_x integer
---@param seed_y integer
---@param w integer
---@param h integer
---@param output userdata
---@param raw_float? boolean Write float distances instead of RGBA
---@return number max_distance
function Aul2BoxCore.geodesic_heat_2d(mask_rgba, seed_x, seed_y, w, h, output, raw_float) end
---@param vx number[]
---@param vy number[]
---@param w integer
---@param h integer
---@return userdata|number[] div_free_x, number[]? div_free_y, number[]? curl_free_x, number[]? curl_free_y
function Aul2BoxCore.helmholtz_decompose_2d(vx, vy, w, h) end
---@param src_rgba userdata
---@param dst_rgba userdata
---@param mask_rgba userdata
---@param w integer
---@param h integer
---@param screen_alpha? number
---@return boolean
function Aul2BoxCore.poisson_blend_2d(src_rgba, dst_rgba, mask_rgba, w, h, screen_alpha) end

-- Group M: Frontier 2D Vector, Polygons & Curves (10 exports)
---@param poly_a number[]
---@param poly_b number[]
---@param op integer `0=union, 1=intersect, 2=diff, 3=xor`
---@param fill_rule? integer
---@return number[] flat_xy
function Aul2BoxCore.poly2d_boolean(poly_a, poly_b, op, fill_rule) end
---@param poly number[]
---@param dist number
---@param join_type? string|integer `"miter"|"round"|"bevel"` or `0..2`
---@param miter_limit? number
---@param arc_tol? number
---@return number[] flat_xy
function Aul2BoxCore.poly2d_offset(poly, dist, join_type, miter_limit, arc_tol) end
---@param flat_xy number[]
---@param eps number
---@param closed? boolean
---@return number[] simplified_xy
function Aul2BoxCore.poly2d_simplify_rdp(flat_xy, eps, closed) end
---@param flat_xy number[]
---@return number[] hull_xy
function Aul2BoxCore.poly2d_convex_hull(flat_xy) end
---@param sites_xy number[]
---@param bounds_xy number[]
---@param lloyd_iters? integer
---@return table voronoi_cells
function Aul2BoxCore.poly2d_clipped_voronoi(sites_xy, bounds_xy, lloyd_iters) end
---@param flat_xy number[]
---@param dist number
---@return number[] inset_xy
function Aul2BoxCore.poly2d_straight_skeleton_inset(flat_xy, dist) end
---@param d_str string SVG path `d` attribute string
---@param flat_tol? number
---@return userdata|table subpaths
function Aul2BoxCore.svg_path_parse(d_str, flat_tol) end
---@param pts_xy number[]
---@param width number|number[]
---@param closed? boolean
---@param cap? integer `0=butt, 1=round, 2=square`
---@param join? integer `0=miter, 1=round, 2=bevel`
---@param miter_limit? number
---@return userdata|number[] contours, integer[]? contour_sizes
function Aul2BoxCore.stroke_expand_2d(pts_xy, width, closed, cap, join, miter_limit) end
---@param poly_a number[]
---@param poly_b number[]
---@param n_samples? integer
---@return userdata|number[] matched_a, number[]? matched_b, integer? shift, number? cost
function Aul2BoxCore.shape_morph_match_2d(poly_a, poly_b, n_samples) end
---@param outer_xy number[]
---@param holes? table
---@param constraints? number[]
---@return integer[] tri_indices, number[] out_verts
function Aul2BoxCore.cdt_triangulate_2d(outer_xy, holes, constraints) end

-- Group N: Frontier 2D Image Processing & Computer Vision (10 exports)
---@param re userdata|number[]
---@param im userdata|number[]
---@param w integer
---@param h integer
---@return number[]|boolean out_re, number[]? out_im
function Aul2BoxCore.fft2d_forward(re, im, w, h) end
---@param re userdata|number[]
---@param im userdata|number[]
---@param w integer
---@param h integer
---@return number[]|boolean out_re, number[]? out_im
function Aul2BoxCore.fft2d_inverse(re, im, w, h) end
---@param img_a userdata|number[]
---@param img_b userdata|number[]
---@param w integer
---@param h integer
---@return table<string, number> correlation `{dx, dy, peak}`
function Aul2BoxCore.phase_corr_2d(img_a, img_b, w, h) end
---@param src_rgba userdata
---@param guide_rgba userdata
---@param w integer
---@param h integer
---@param radius? integer
---@param eps? number
---@param dst_rgba? userdata
---@return boolean
function Aul2BoxCore.guided_filter_2d(src_rgba, guide_rgba, w, h, radius, eps, dst_rgba) end
---@param src_rgba userdata
---@param w integer
---@param h integer
---@param low_thresh? number
---@param high_thresh? number
---@param dst_rgba? userdata
---@return integer edge_count
function Aul2BoxCore.canny_edges_2d(src_rgba, w, h, low_thresh, high_thresh, dst_rgba) end
---@param src_rgba userdata
---@param w integer
---@param h integer
---@param max_pts? integer
---@param quality? number
---@param min_dist? number
---@return userdata|number[] features, integer? count
function Aul2BoxCore.detect_features_2d(src_rgba, w, h, max_pts, quality, min_dist) end
---@param src_xy number[]
---@param dst_xy number[]
---@param thresh? number
---@param max_iters? integer
---@param affine_only? boolean
---@return userdata|number[] result, integer? inliers, boolean? ok
function Aul2BoxCore.ransac_homography_2d(src_xy, dst_xy, thresh, max_iters, affine_only) end
---@param rgba userdata
---@param mask_rgba userdata
---@param w integer
---@param h integer
---@param radius? integer
---@return boolean ok, integer filled_pixels
function Aul2BoxCore.inpaint_2d(rgba, mask_rgba, w, h, radius) end
---@param rgba userdata
---@param w integer
---@param h integer
---@param thresh? number
---@param output? userdata|boolean Destination buffer or true for in-place output
---@return userdata|integer[] skeleton, number[]? flat_branches, integer[]? branch_sizes
function Aul2BoxCore.skeleton_2d(rgba, w, h, thresh, output) end
---@param src_rgba userdata
---@param w integer
---@param h integer
---@param new_w integer
---@param new_h integer
---@param dst_rgba? userdata
---@return boolean ok, integer out_w, integer out_h
function Aul2BoxCore.seam_carve_2d(src_rgba, w, h, new_w, new_h, dst_rgba) end

-- Group O: Frontier 2D Physics, IK, Pathfinding & Generative (8 exports)
---@param h number Phys2D world handle
---@param body_a integer
---@param body_b integer
---@param kind string|integer `"distance"|"revolute"|"spring"|"prismatic"|"weld"` or `0..4`
---@param ax number
---@param ay number
---@param bx number
---@param by number
---@param stiffness? number
---@param damping? number
---@return integer joint_id
function Aul2BoxCore.phys2d_add_joint(h, body_a, body_b, kind, ax, ay, bx, by, stiffness, damping) end
---@param h number Phys2D world handle
---@param ox number
---@param oy number
---@param dx number
---@param dy number
---@param max_dist? number
---@return userdata|boolean hit, number? t, number? hx, number? hy, number? nx, number? ny, integer? body_id
function Aul2BoxCore.phys2d_raycast(h, ox, oy, dx, dy, max_dist) end
---@param rx number
---@param ry number
---@param tx number
---@param ty number
---@param l1 number
---@param l2 number
---@param bend_dir? number
---@return table<string, number> ik `{mx, my, ex, ey, a1, a2}`
function Aul2BoxCore.ik2d_two_bone(rx, ry, tx, ty, l1, l2, bend_dir) end
---@param joints_xy number[]
---@param tx number
---@param ty number
---@param min_angles number[]
---@param max_angles number[]
---@param iters? integer
---@return number[] solved_xy
function Aul2BoxCore.ik2d_fabrik_limited(joints_xy, tx, ty, min_angles, max_angles, iters) end
---@param grid integer[] Flat `w * h` passability grid (`0 = open`, `>0 = blocked`)
---@param w integer
---@param h integer
---@param sx integer
---@param sy integer
---@param gx integer
---@param gy integer
---@param allow_diag? boolean
---@return number[] path_xy
function Aul2BoxCore.path2d_astar(grid, w, h, sx, sy, gx, gy, allow_diag) end
---@param agents_flat number[] Flat `[x, y, vx, vy, pref_vx, pref_vy, ...]`
---@param dt? number
---@param radius? number
---@param neighbor_dist? number
---@param time_horizon? number
---@return number[] new_velocities_xy
function Aul2BoxCore.crowd2d_orca_step(agents_flat, dt, radius, neighbor_dist, time_horizon) end
---@param size? integer Tile size (`4..128`)
---@param seed? integer
---@return number[] tile_values
function Aul2BoxCore.blue_noise_2d(size, seed) end
---@param w integer
---@param h integer
---@param ruleset? string|integer `"pipes"|"circuits"|"dungeon"|"terrain"|"mosaic"` or `0..4`
---@param seed? integer
---@return integer[] tile_ids
function Aul2BoxCore.wfc_2d(w, h, ruleset, seed) end

-- ============================================================================
-- 4. Submodules of `B = require("aul2box")`
-- ============================================================================

---3D Projective Geometric Algebra `R_{3,0,1}` Motors (`B.pga`).
---@class Aul2BoxPGA
---@field Motor table
local Aul2BoxPGA = {}
---@param s? number
---@param e23? number
---@param e31? number
---@param e12? number
---@param e01? number
---@param e02? number
---@param e03? number
---@param e0123? number
---@return Aul2BoxMotor
function Aul2BoxPGA.new(s, e23, e31, e12, e01, e02, e03, e0123) end
---@return Aul2BoxMotor
function Aul2BoxPGA.identity() end
---@param a Aul2BoxMotor
---@param b Aul2BoxMotor
---@return Aul2BoxMotor
function Aul2BoxPGA.mul(a, b) end
---@param m Aul2BoxMotor
---@return Aul2BoxMotor
function Aul2BoxPGA.rev(m) end
---@param m Aul2BoxMotor
---@return Aul2BoxMotor
function Aul2BoxPGA.dual(m) end
---@param m Aul2BoxMotor
---@return Aul2BoxMotor
function Aul2BoxPGA.norm(m) end
---@param m Aul2BoxMotor
---@return Aul2BoxMotor
function Aul2BoxPGA.normalize(m) end
---@param tx number
---@param ty number
---@param tz number
---@param a? number|Aul2BoxQuat
---@param b? number
---@param c? number
---@param d? number
---@return Aul2BoxMotor
function Aul2BoxPGA.from_trs(tx, ty, tz, a, b, c, d) end
---@param ax number
---@param ay number
---@param az number
---@param rad number
---@param tx? number
---@param ty? number
---@param tz? number
---@return Aul2BoxMotor
function Aul2BoxPGA.from_axis_angle_trans(ax, ay, az, rad, tx, ty, tz) end
---@param m Aul2BoxMotor
---@return number w, number x, number y, number z, number tx, number ty, number tz
function Aul2BoxPGA.to_quat_trans(m) end
---@param m Aul2BoxMotor
---@return number[] mat16
function Aul2BoxPGA.to_mat4(m) end
---@param m Aul2BoxMotor
---@param px number
---@param py number
---@param pz number
---@return number x, number y, number z
function Aul2BoxPGA.transform_point(m, px, py, pz) end
---@param m Aul2BoxMotor
---@param vx number
---@param vy number
---@param vz number
---@return number dx, number dy, number dz
function Aul2BoxPGA.transform_dir(m, vx, vy, vz) end
---@param b Aul2BoxMotor
---@return Aul2BoxMotor
function Aul2BoxPGA.exp(b) end
---@param m Aul2BoxMotor
---@return Aul2BoxMotor
function Aul2BoxPGA.log(m) end
---@param a Aul2BoxMotor
---@param b Aul2BoxMotor
---@param t number
---@return Aul2BoxMotor
function Aul2BoxPGA.sclerp(a, b, t) end
---@param motors Aul2BoxMotor[]
---@param weights? number[]
---@return Aul2BoxMotor
function Aul2BoxPGA.karcher_mean(motors, weights) end
---@param m Aul2BoxMotor
---@return number[] arr8
function Aul2BoxPGA.to_array(m) end
---@param a number[]
---@return Aul2BoxMotor
function Aul2BoxPGA.from_array(a) end

---Rational NURBS evaluation & arc-length parameterization (`B.nurbs`).
---@class Aul2BoxNurbs
local Aul2BoxNurbs = {}
---@param pts number[][]
---@param weights? number[]
---@param knots? number[]
---@param degree? integer
---@return Aul2BoxNurbsCurve
function Aul2BoxNurbs.new(pts, weights, knots, degree) end
---@param c Aul2BoxNurbsCurve
---@param u number
---@return number x, number y, number z
function Aul2BoxNurbs.eval(c, u) end
---@param c Aul2BoxNurbsCurve
---@param u number
---@return number dx, number dy, number dz
function Aul2BoxNurbs.deriv1(c, u) end
---@param c Aul2BoxNurbsCurve
---@param u number
---@return number d2x, number d2y, number d2z
function Aul2BoxNurbs.deriv2(c, u) end
---@param lut Aul2BoxArcLenLUT
---@param s number
---@return number u
function Aul2BoxNurbs.arc_to_u(lut, s) end
---@param c Aul2BoxNurbsCurve
---@param segments? integer
---@return Aul2BoxArcLenLUT
function Aul2BoxNurbs.build_arclen(c, segments) end

---Bertolazzi-Frego G1 Euler spiral / Clothoid curves (`B.clothoid`).
---@class Aul2BoxClothoid
local Aul2BoxClothoid = {}
---@param x number
---@return number C, number S
function Aul2BoxClothoid.fresnel_cs(x) end
---@param x0 number
---@param y0 number
---@param th0 number
---@param x1 number
---@param y1 number
---@param th1 number
---@return Aul2BoxClothoidSeg
function Aul2BoxClothoid.fit_g1(x0, y0, th0, x1, y1, th1) end
---@param seg Aul2BoxClothoidSeg
---@param s number
---@return number x, number y, number theta, number kappa
function Aul2BoxClothoid.eval(seg, s) end

---Conformal Mobius transformation helpers (`B.conformal`).
---@class Aul2BoxConformal
local Aul2BoxConformal = {}
---@param z1 number[]
---@param z2 number[]
---@param z3 number[]
---@param w1 number[]
---@param w2 number[]
---@param w3 number[]
---@return number[] a, number[] b, number[] c, number[] d
function Aul2BoxConformal.mobius_from_3pts(z1, z2, z3, w1, w2, w3) end

---Analytical spring-damper & cubic-Bezier motion dynamics (`B.spring`).
---@class Aul2BoxSpring
local Aul2BoxSpring = {}
---@param y number Current position
---@param v number Current velocity
---@param target number Target position
---@param dt number Time step (seconds)
---@param freq? number Natural frequency (Hz)
---@param zeta? number Damping ratio (`<1` underdamped, `1` critical, `>1` overdamped)
---@param r? number Anticipation/response parameter
---@param target_vel? number Target velocity
---@return number next_y, number next_v
function Aul2BoxSpring.step(y, v, target, dt, freq, zeta, r, target_vel) end
---@param u number Normalized time in `[0, 1]`
---@param freq? number
---@param zeta? number
---@param r? number
---@param smooth_end? boolean
---@return number
function Aul2BoxSpring.unit_step(u, freq, zeta, r, smooth_end) end
---@param st Aul2BoxDynamics2State
---@param x number
---@param dt number
---@param xd? number
---@return number y, number yd
function Aul2BoxSpring.pole_zero_step(st, x, dt, xd) end
---@param t number
---@param x1 number
---@param y1 number
---@param x2 number
---@param y2 number
---@return number y, number velocity
function Aul2BoxSpring.bezier_eval_vel(t, x1, y1, x2, y2) end
---@param in_inf number
---@param in_spd number
---@param out_inf number
---@param out_spd number
---@param dur number
---@param dv number
---@return number x1, number y1, number x2, number y2
function Aul2BoxSpring.ae_influence_to_bezier(in_inf, in_spd, out_inf, out_spd, dur, dv) end

---2D MLS-MPM Continuum Physics (`B.mpm`).
---@class Aul2BoxMPM
---@field MAT_LIQUID 0
---@field MAT_JELLY 1
---@field MAT_SNOW 2
---@field MAT_SAND 3
local Aul2BoxMPM = {}
---@return boolean
function Aul2BoxMPM.available() end
---@param grid_res? integer
---@param max_particles? integer
---@return number? handle
function Aul2BoxMPM.create(grid_res, max_particles) end
---@param h number
---@return boolean
function Aul2BoxMPM.clear(h) end
---@param h number
---@param x0 number
---@param y0 number
---@param x1 number
---@param y1 number
---@param mat? integer
---@param r? number
---@param g? number
---@param b? number
---@param vx? number
---@param vy? number
---@param spacing? number
---@return integer added
function Aul2BoxMPM.add_rect(h, x0, y0, x1, y1, mat, r, g, b, vx, vy, spacing) end
---@param h number
---@param data userdata
---@param w integer
---@param h_img integer
---@param mat? integer
---@param stride? integer
---@param vx? number
---@param vy? number
---@return integer added
function Aul2BoxMPM.add_image(h, data, w, h_img, mat, stride, vx, vy) end
---@param h number
---@param target_frame integer
---@param substeps? integer
---@param gx? number
---@param gy? number
---@param young? number
---@param nu? number
---@param theta_c? number
---@param theta_s? number
---@param friction_deg? number
---@return integer frame
function Aul2BoxMPM.step(h, target_frame, substeps, gx, gy, young, nu, theta_c, theta_s, friction_deg) end
---@param h number
---@param dst userdata
---@param w integer
---@param h_img integer
---@param radius? number
---@return boolean
function Aul2BoxMPM.render(h, dst, w, h_img, radius) end
---@param h number
---@return table<string, number>?
function Aul2BoxMPM.info(h) end
---@param h number
---@return boolean
function Aul2BoxMPM.destroy(h) end

---2D Rigid-Body Physics Engine Wrapper (`B.phys2d`).
---@class Aul2BoxPhys2D
local Aul2BoxPhys2D = {}
---@return boolean
function Aul2BoxPhys2D.available() end
---@param scale? number
---@return number? handle
function Aul2BoxPhys2D.create(scale) end
---@param h number
---@param ... any
---@return integer? body_id
function Aul2BoxPhys2D.add_body(h, ...) end
---@param h number
---@param ... any
---@return integer? body_id
function Aul2BoxPhys2D.add_polygon(h, ...) end
---@param h number
---@param ... any
---@return integer? plane_count
function Aul2BoxPhys2D.add_plane(h, ...) end
---@param h number
---@param ... any
---@return integer? joint_id
function Aul2BoxPhys2D.add_joint(h, ...) end
---@param h number
---@param x0 number
---@param y0 number
---@param x1 number
---@param y1 number
---@return table? hit_info
function Aul2BoxPhys2D.raycast(h, x0, y0, x1, y1) end
---@param h number
---@param target_frame integer
---@param fps? number
---@param substeps? number
---@return integer? current_frame
function Aul2BoxPhys2D.step(h, target_frame, fps, substeps) end
---@param h number
---@return number[]? states, integer? count
function Aul2BoxPhys2D.get_bodies(h) end
---@param h number
---@return boolean
function Aul2BoxPhys2D.destroy(h) end

---Cross-Layer Communication Bus (`B.bus`).
---@class Aul2BoxBus
local Aul2BoxBus = {}
---@return table
function Aul2BoxBus.raw() end
---@param ch integer|string
---@param data table
function Aul2BoxBus.set_color(ch, data) end
---@param ch integer|string
---@return table?
function Aul2BoxBus.get_color(ch) end
---@param slot integer|string
---@param x number
---@param y number
---@param z? number
---@param frame? integer
function Aul2BoxBus.set_target(slot, x, y, z, frame) end
---@param slot integer|string
---@return table?
function Aul2BoxBus.get_target(slot) end
---@param ch integer|string
---@param data table
function Aul2BoxBus.set_audio(ch, data) end
---@param ch integer|string
---@return table?
function Aul2BoxBus.get_audio(ch) end
---@param slot integer|string
---@param meta table
function Aul2BoxBus.set_buffer(slot, meta) end
---@param slot integer|string
---@return table?
function Aul2BoxBus.get_buffer(slot) end
---@param slot integer
---@return string cache_name `"cache:aul2_luma_<slot>"`
function Aul2BoxBus.luma_cache_name(slot) end
---@param slot integer
---@param meta table
function Aul2BoxBus.set_luma(slot, meta) end
---@param slot integer
---@return table?
function Aul2BoxBus.get_luma(slot) end
---@param slot integer|string
---@param data table
function Aul2BoxBus.set_bone(slot, data) end
---@param slot integer|string
---@return table?
function Aul2BoxBus.get_bone(slot) end
---@param slot integer|string
---@param data table
function Aul2BoxBus.set_group(slot, data) end
---@param slot integer|string
---@return table?
function Aul2BoxBus.get_group(slot) end
---@param obj_id integer
---@param frame integer
---@param reset? boolean
---@return table pipe
function Aul2BoxBus.particle_pipe(obj_id, frame, reset) end

---Oklch Perceptual Color Harmony & WCAG 2.1 Contrast (`B.harmony`).
---@class Aul2BoxHarmony
local Aul2BoxHarmony = {}
---@param hex integer
---@return integer complement_hex
function Aul2BoxHarmony.complement(hex) end
---@param hex integer
---@return integer c1, integer c2, integer c3
function Aul2BoxHarmony.triad(hex) end
---@param hex integer
---@param deg? number
---@return integer c1, integer c2, integer c3
function Aul2BoxHarmony.analogous(hex, deg) end
---@param hex integer
---@param deg? number
---@return integer c1, integer c2, integer c3
function Aul2BoxHarmony.split_complement(hex, deg) end
---@param hex integer
---@return integer c1, integer c2, integer c3, integer c4
function Aul2BoxHarmony.tetrad(hex) end
---@param hex integer
---@return number rel_luma
function Aul2BoxHarmony.relative_luminance(hex) end
---@param c1 integer
---@param c2 integer
---@return number ratio WCAG 2.1 contrast ratio in `[1, 21]`
function Aul2BoxHarmony.contrast_ratio(c1, c2) end
---@param bg_hex integer
---@param light_hex? integer
---@param dark_hex? integer
---@return integer best_hex, number ratio
function Aul2BoxHarmony.best_text_color(bg_hex, light_hex, dark_hex) end

---LuaJIT 2.1 UTF-8 Safe CJK String Toolkit (`B.utf8`).
---@class Aul2BoxUTF8
local Aul2BoxUTF8 = {}
---@param s string
---@param byte_pos? integer
---@return integer? cp, integer? next_pos
function Aul2BoxUTF8.codepoint(s, byte_pos) end
---@param s string
---@return integer char_count
function Aul2BoxUTF8.len(s) end
---@param ... integer Unicode codepoints
---@return string
function Aul2BoxUTF8.char(...) end
---@param s string
---@return string[] characters
function Aul2BoxUTF8.chars(s) end
---@param s string
---@param i integer 1-based start character index (negative counts from end)
---@param j? integer 1-based end character index
---@return string
function Aul2BoxUTF8.sub(s, i, j) end
---@param cp integer Unicode codepoint
---@return boolean
function Aul2BoxUTF8.is_cjk(cp) end

---Timeline & Stagger Helpers (`B.time`).
---@class Aul2BoxTime
local Aul2BoxTime = {}
---@param frame number
---@param total number
---@param in_f? number
---@param out_f? number
---@return number p_in, number p_out, number p_total
function Aul2BoxTime.progress(frame, total, in_f, out_f) end
---@param t number
---@param idx integer 0-based element index
---@param num integer Total elements
---@param overlap? number Overlap fraction in `[0, 1)`
---@return number local_t
function Aul2BoxTime.stagger(t, idx, num, overlap) end
---@param t number
---@param period number
---@return number
function Aul2BoxTime.loop(t, period) end
---@param t number
---@param period number
---@return number
function Aul2BoxTime.pingpong(t, period) end
---@param t number
---@param steps integer
---@return number
function Aul2BoxTime.posterize(t, steps) end

---2D Robust Polygon Geometry (`B.poly`).
---@class Aul2BoxPoly
local Aul2BoxPoly = {}
---@param pts number[]|Aul2BoxVec2[]
---@return number signed_area
function Aul2BoxPoly.area(pts) end
---@param pts number[]|Aul2BoxVec2[]
---@return boolean
function Aul2BoxPoly.is_ccw(pts) end
---@param subject number[]|Aul2BoxVec2[]
---@param clip number[]|Aul2BoxVec2[]
---@return number[][] clipped_poly
function Aul2BoxPoly.clip_convex(subject, clip) end
---@param polyA number[]|Aul2BoxVec2[]
---@param polyB number[]|Aul2BoxVec2[]
---@param op "union"|"intersect"|"diff"|"xor"|0|1|2|3
---@param fill_rule? integer
---@return number[][][] result_polys
function Aul2BoxPoly.boolean_op(polyA, polyB, op, fill_rule) end
---@param pts number[]|Aul2BoxVec2[]
---@param dist number
---@param miter_limit? number
---@param join_type? "miter"|"round"|"bevel"|0|1|2
---@return number[][] offset_poly
function Aul2BoxPoly.offset(pts, dist, miter_limit, join_type) end
---@param pts number[]|Aul2BoxVec2[]
---@param eps number
---@param closed? boolean
---@return number[][] simplified
function Aul2BoxPoly.simplify_rdp(pts, eps, closed) end
---@param pts number[]|Aul2BoxVec2[]
---@return number[][] hull
function Aul2BoxPoly.convex_hull(pts) end
---@param sites number[]|Aul2BoxVec2[]
---@param bounds_poly number[]|Aul2BoxVec2[]
---@return number[][][] cells
function Aul2BoxPoly.clipped_voronoi(sites, bounds_poly) end
---@param pts number[]|Aul2BoxVec2[]
---@param dist number
---@return number[][] inset_poly
function Aul2BoxPoly.straight_skeleton_inset(pts, dist) end
---@param outer number[]|Aul2BoxVec2[]
---@param holes? table
---@param constraints? number[]
---@return integer[] tri_indices, number[] verts
function Aul2BoxPoly.cdt_triangulate(outer, holes, constraints) end
---@param polyA number[]|Aul2BoxVec2[]
---@param polyB number[]|Aul2BoxVec2[]
---@param n_samples? integer
---@return number[][] matched_a, number[][] matched_b, integer shift, number cost
function Aul2BoxPoly.morph_match(polyA, polyB, n_samples) end

---First-Class 2D Vector Math (`B.vec2`) — supports both zero-GC scalar args AND table vectors.
---@class Aul2BoxVec2Mod
local Aul2BoxVec2Mod = {}
---@param x? number
---@param y? number
---@return Aul2BoxVec2
function Aul2BoxVec2Mod.new(x, y) end
---@overload fun(a: Aul2BoxVec2, b: Aul2BoxVec2, out?: Aul2BoxVec2): Aul2BoxVec2
---@param ax number
---@param ay number
---@param bx number
---@param by number
---@return number x, number y
function Aul2BoxVec2Mod.add(ax, ay, bx, by) end
---@overload fun(a: Aul2BoxVec2, b: Aul2BoxVec2, out?: Aul2BoxVec2): Aul2BoxVec2
---@param ax number
---@param ay number
---@param bx number
---@param by number
---@return number x, number y
function Aul2BoxVec2Mod.sub(ax, ay, bx, by) end
---@overload fun(a: Aul2BoxVec2, b: Aul2BoxVec2|number, out?: Aul2BoxVec2): Aul2BoxVec2
---@param ax number
---@param ay number
---@param bx number
---@param by? number
---@return number x, number y
function Aul2BoxVec2Mod.mul(ax, ay, bx, by) end
---@overload fun(a: Aul2BoxVec2, s: number, out?: Aul2BoxVec2): Aul2BoxVec2
---@param ax number
---@param ay number
---@param s number
---@return number x, number y
function Aul2BoxVec2Mod.scale(ax, ay, s) end
---@overload fun(a: Aul2BoxVec2, b: Aul2BoxVec2|number, out?: Aul2BoxVec2): Aul2BoxVec2
---@param ax number
---@param ay number
---@param bx number
---@param by? number
---@return number x, number y
function Aul2BoxVec2Mod.div(ax, ay, bx, by) end
---@overload fun(a: Aul2BoxVec2, b: Aul2BoxVec2): number
---@param ax number
---@param ay number
---@param bx number
---@param by number
---@return number
function Aul2BoxVec2Mod.dot(ax, ay, bx, by) end
---@overload fun(a: Aul2BoxVec2, b: Aul2BoxVec2): number
---@param ax number
---@param ay number
---@param bx number
---@param by number
---@return number
function Aul2BoxVec2Mod.cross(ax, ay, bx, by) end
---@overload fun(a: Aul2BoxVec2): number
---@param ax number
---@param ay number
---@return number
function Aul2BoxVec2Mod.len2(ax, ay) end
---@overload fun(a: Aul2BoxVec2): number
---@param ax number
---@param ay number
---@return number
function Aul2BoxVec2Mod.len(ax, ay) end
---@overload fun(a: Aul2BoxVec2, out?: Aul2BoxVec2): Aul2BoxVec2
---@param ax number
---@param ay number
---@return number nx, number ny
function Aul2BoxVec2Mod.norm(ax, ay) end
---@overload fun(a: Aul2BoxVec2, out?: Aul2BoxVec2): Aul2BoxVec2
---@param ax number
---@param ay number
---@return number px, number py
function Aul2BoxVec2Mod.perp(ax, ay) end
---@overload fun(a: Aul2BoxVec2, rad: number, out?: Aul2BoxVec2): Aul2BoxVec2
---@param ax number
---@param ay number
---@param rad number
---@return number rx, number ry
function Aul2BoxVec2Mod.rot(ax, ay, rad) end
---@overload fun(a: Aul2BoxVec2): number
---@param ax number
---@param ay number
---@return number rad
function Aul2BoxVec2Mod.angle(ax, ay) end
---@overload fun(a: Aul2BoxVec2, b: Aul2BoxVec2): number
---@param ax number
---@param ay number
---@param bx number
---@param by number
---@return number rad
function Aul2BoxVec2Mod.angle_between(ax, ay, bx, by) end
---@overload fun(a: Aul2BoxVec2, b: Aul2BoxVec2, t: number, out?: Aul2BoxVec2): Aul2BoxVec2
---@param ax number
---@param ay number
---@param bx number
---@param by number
---@param t number
---@return number x, number y
function Aul2BoxVec2Mod.lerp(ax, ay, bx, by, t) end
---@overload fun(a: Aul2BoxVec2, b: Aul2BoxVec2, t: number, out?: Aul2BoxVec2): Aul2BoxVec2
---@param ax number
---@param ay number
---@param bx number
---@param by number
---@param t number
---@return number x, number y
function Aul2BoxVec2Mod.slerp(ax, ay, bx, by, t) end
---@overload fun(a: Aul2BoxVec2, max_len: number, out?: Aul2BoxVec2): Aul2BoxVec2
---@param ax number
---@param ay number
---@param max_len number
---@return number x, number y
function Aul2BoxVec2Mod.clamp_len(ax, ay, max_len) end
---@overload fun(i: Aul2BoxVec2, n: Aul2BoxVec2, out?: Aul2BoxVec2): Aul2BoxVec2
---@param ix number
---@param iy number
---@param nx number
---@param ny number
---@return number rx, number ry
function Aul2BoxVec2Mod.reflect(ix, iy, nx, ny) end
---@overload fun(a: Aul2BoxVec2, b: Aul2BoxVec2, out?: Aul2BoxVec2): Aul2BoxVec2
---@param ax number
---@param ay number
---@param bx number
---@param by number
---@return number px, number py
function Aul2BoxVec2Mod.project(ax, ay, bx, by) end
---@overload fun(a: Aul2BoxVec2, b: Aul2BoxVec2): number
---@param ax number
---@param ay number
---@param bx number
---@param by number
---@return number
function Aul2BoxVec2Mod.dist2(ax, ay, bx, by) end
---@overload fun(a: Aul2BoxVec2, b: Aul2BoxVec2): number
---@param ax number
---@param ay number
---@param bx number
---@param by number
---@return number
function Aul2BoxVec2Mod.dist(ax, ay, bx, by) end
---@overload fun(a: Aul2BoxVec2, b: Aul2BoxVec2, out?: Aul2BoxVec2): Aul2BoxVec2
---@param ax number
---@param ay number
---@param bx number
---@param by number
---@return number x, number y
function Aul2BoxVec2Mod.min(ax, ay, bx, by) end
---@overload fun(a: Aul2BoxVec2, b: Aul2BoxVec2, out?: Aul2BoxVec2): Aul2BoxVec2
---@param ax number
---@param ay number
---@param bx number
---@param by number
---@return number x, number y
function Aul2BoxVec2Mod.max(ax, ay, bx, by) end
---@overload fun(a: Aul2BoxVec2, out?: Aul2BoxVec2): Aul2BoxVec2
---@param ax number
---@param ay number
---@return number x, number y
function Aul2BoxVec2Mod.abs(ax, ay) end
---@overload fun(a: Aul2BoxVec2, out?: Aul2BoxVec2): Aul2BoxVec2
---@param ax number
---@param ay number
---@return number x, number y
function Aul2BoxVec2Mod.floor(ax, ay) end

---2D Affine 2x3 Matrix & Transform Stack (`B.mat2d`).
---@class Aul2BoxMat2DMod
local Aul2BoxMat2DMod = {}
---@param out? Aul2BoxMat2D
---@return Aul2BoxMat2D
function Aul2BoxMat2DMod.identity(out) end
---@param tx number
---@param ty number
---@param out? Aul2BoxMat2D
---@return Aul2BoxMat2D
function Aul2BoxMat2DMod.translate(tx, ty, out) end
---@param rad number
---@param out? Aul2BoxMat2D
---@return Aul2BoxMat2D
function Aul2BoxMat2DMod.rotate(rad, out) end
---@param sx number
---@param sy? number
---@param out? Aul2BoxMat2D
---@return Aul2BoxMat2D
function Aul2BoxMat2DMod.scale(sx, sy, out) end
---@param kx number
---@param ky? number
---@param out? Aul2BoxMat2D
---@return Aul2BoxMat2D
function Aul2BoxMat2DMod.skew(kx, ky, out) end
---@param m1 Aul2BoxMat2D
---@param m2 Aul2BoxMat2D
---@param out? Aul2BoxMat2D
---@return Aul2BoxMat2D
function Aul2BoxMat2DMod.mul(m1, m2, out) end
---@param m Aul2BoxMat2D
---@return number
function Aul2BoxMat2DMod.det(m) end
---@param m Aul2BoxMat2D
---@param out? Aul2BoxMat2D
---@return Aul2BoxMat2D?
function Aul2BoxMat2DMod.invert(m, out) end
---@param m Aul2BoxMat2D
---@param x number
---@param y number
---@return number tx, number ty
function Aul2BoxMat2DMod.transform_pt(m, x, y) end
---@param m Aul2BoxMat2D
---@param x number
---@param y number
---@return number vx, number vy
function Aul2BoxMat2DMod.transform_vec(m, x, y) end
---@param m Aul2BoxMat2D
---@param pts number[]|Aul2BoxVec2[]
---@param out? table
---@return table
function Aul2BoxMat2DMod.transform_poly(m, pts, out) end
---@param m Aul2BoxMat2D
---@return number tx, number ty, number rot, number sx, number sy, number skew
function Aul2BoxMat2DMod.decompose(m) end
---@param tx number
---@param ty number
---@param rot number
---@param sx number
---@param sy number
---@param skew? number
---@param out? Aul2BoxMat2D
---@return Aul2BoxMat2D
function Aul2BoxMat2DMod.compose(tx, ty, rot, sx, sy, skew, out) end
---@return Aul2BoxMat2DStack
function Aul2BoxMat2DMod.stack() end

---3x3 Projective / Homography Matrix (`B.mat3`).
---@class Aul2BoxMat3Mod
local Aul2BoxMat3Mod = {}
---@param out? Aul2BoxMat3
---@return Aul2BoxMat3
function Aul2BoxMat3Mod.identity(out) end
---@param A Aul2BoxMat3
---@param B_ Aul2BoxMat3
---@param out? Aul2BoxMat3
---@return Aul2BoxMat3
function Aul2BoxMat3Mod.mul(A, B_, out) end
---@param H Aul2BoxMat3
---@return number
function Aul2BoxMat3Mod.det(H) end
---@param H Aul2BoxMat3
---@param out? Aul2BoxMat3
---@return Aul2BoxMat3?
function Aul2BoxMat3Mod.invert(H, out) end
---@param m Aul2BoxMat2D
---@param out? Aul2BoxMat3
---@return Aul2BoxMat3
function Aul2BoxMat3Mod.from_mat2d(m, out) end
---@param src number[]|Aul2BoxVec2[]
---@param dst number[]|Aul2BoxVec2[]
---@param ... any
---@return Aul2BoxMat3?
function Aul2BoxMat3Mod.from_quad(src, dst, ...) end
---@param src number[]|Aul2BoxVec2[]
---@param dst number[]|Aul2BoxVec2[]
---@param ... any
---@return Aul2BoxMat3?
function Aul2BoxMat3Mod.dlt(src, dst, ...) end
---@param H Aul2BoxMat3
---@param x number
---@param y number
---@return number px, number py, number pw
function Aul2BoxMat3Mod.apply_pt(H, x, y) end

---2D Axis-Aligned Bounding Box (`B.aabb2`).
---@class Aul2BoxAABB2Mod
local Aul2BoxAABB2Mod = {}
---@param minx number
---@param miny number
---@param maxx number
---@param maxy number
---@param out? Aul2BoxAABB2
---@return Aul2BoxAABB2
function Aul2BoxAABB2Mod.new(minx, miny, maxx, maxy, out) end
---@param pts number[]|Aul2BoxVec2[]
---@param out? Aul2BoxAABB2
---@return Aul2BoxAABB2
function Aul2BoxAABB2Mod.from_pts(pts, out) end
---@param a Aul2BoxAABB2
---@param b Aul2BoxAABB2
---@param out? Aul2BoxAABB2
---@return Aul2BoxAABB2
function Aul2BoxAABB2Mod.union(a, b, out) end
---@param a Aul2BoxAABB2
---@param b Aul2BoxAABB2
---@return boolean
function Aul2BoxAABB2Mod.overlaps(a, b) end
---@param a Aul2BoxAABB2
---@param b Aul2BoxAABB2
---@param out? Aul2BoxAABB2
---@return Aul2BoxAABB2?
function Aul2BoxAABB2Mod.intersect(a, b, out) end
---@param a Aul2BoxAABB2
---@param x number
---@param y number
---@return boolean
function Aul2BoxAABB2Mod.contains_pt(a, x, y) end
---@param a Aul2BoxAABB2
---@param px number
---@param py? number
---@param out? Aul2BoxAABB2
---@return Aul2BoxAABB2
function Aul2BoxAABB2Mod.pad(a, px, py, out) end
---@param a Aul2BoxAABB2
---@param x number
---@param y number
---@param out? Aul2BoxAABB2
---@return Aul2BoxAABB2
function Aul2BoxAABB2Mod.expand(a, x, y, out) end
---@param a Aul2BoxAABB2
---@return number cx, number cy
function Aul2BoxAABB2Mod.center(a) end
---@param a Aul2BoxAABB2
---@return number w, number h
function Aul2BoxAABB2Mod.size(a) end
---@param container Aul2BoxRect
---@param src_w number
---@param src_h number
---@param mode? "contain"|"cover"|"fill"
---@return Aul2BoxRect
function Aul2BoxAABB2Mod.fit_aspect(container, src_w, src_h, mode) end

---2D Oriented Bounding Box with exact 4-axis SAT (`B.obb2`).
---@class Aul2BoxOBB2Mod
local Aul2BoxOBB2Mod = {}
---@param cx number
---@param cy number
---@param hx number
---@param hy number
---@param angle? number Radians
---@return Aul2BoxOBB2
function Aul2BoxOBB2Mod.new(cx, cy, hx, hy, angle) end
---@param o Aul2BoxOBB2
---@return number[][] corners4
function Aul2BoxOBB2Mod.corners(o) end
---@param o Aul2BoxOBB2
---@param out? Aul2BoxAABB2
---@return Aul2BoxAABB2
function Aul2BoxOBB2Mod.aabb(o, out) end
---@param o Aul2BoxOBB2
---@param x number
---@param y number
---@return boolean
function Aul2BoxOBB2Mod.contains_pt(o, x, y) end
---@param a Aul2BoxOBB2
---@param b Aul2BoxOBB2
---@return boolean overlap, number mtv_x, number mtv_y, number depth
function Aul2BoxOBB2Mod.sat_overlap(a, b) end

---2D Rectangle Utilities (`B.rect`).
---@class Aul2BoxRectMod
local Aul2BoxRectMod = {}
---@param x number
---@param y number
---@param w number
---@param h number
---@param out? Aul2BoxRect
---@return Aul2BoxRect
function Aul2BoxRectMod.new(x, y, w, h, out) end
---@param pts number[]|Aul2BoxVec2[]
---@param out? Aul2BoxRect
---@return Aul2BoxRect
function Aul2BoxRectMod.from_pts(pts, out) end
---@param bb Aul2BoxAABB2
---@param out? Aul2BoxRect
---@return Aul2BoxRect
function Aul2BoxRectMod.from_aabb(bb, out) end
---@param r Aul2BoxRect
---@param out? Aul2BoxAABB2
---@return Aul2BoxAABB2
function Aul2BoxRectMod.to_aabb(r, out) end
---@param a Aul2BoxRect
---@param b Aul2BoxRect
---@param out? Aul2BoxRect
---@return Aul2BoxRect
function Aul2BoxRectMod.union(a, b, out) end
---@param a Aul2BoxRect
---@param b Aul2BoxRect
---@return boolean
function Aul2BoxRectMod.overlaps(a, b) end
---@param a Aul2BoxRect
---@param b Aul2BoxRect
---@param out? Aul2BoxRect
---@return Aul2BoxRect?
function Aul2BoxRectMod.intersect(a, b, out) end
---@param r Aul2BoxRect
---@param x number
---@param y number
---@return boolean
function Aul2BoxRectMod.contains_pt(r, x, y) end
---@param r Aul2BoxRect
---@param px number
---@param py? number
---@param pr? number
---@param pb? number
---@param out? Aul2BoxRect
---@return Aul2BoxRect
function Aul2BoxRectMod.pad(r, px, py, pr, pb, out) end
---@param r Aul2BoxRect
---@param px number
---@param py? number
---@param pr? number
---@param pb? number
---@param out? Aul2BoxRect
---@return Aul2BoxRect
function Aul2BoxRectMod.inset(r, px, py, pr, pb, out) end
---@param r Aul2BoxRect
---@param x number
---@param y number
---@param out? Aul2BoxRect
---@return Aul2BoxRect
function Aul2BoxRectMod.expand(r, x, y, out) end
---@param r Aul2BoxRect
---@return number cx, number cy
function Aul2BoxRectMod.center(r) end
---@param r Aul2BoxRect
---@return number w, number h
function Aul2BoxRectMod.size(r) end
---@param r Aul2BoxRect
---@param ax? number
---@param ay? number
---@return number x, number y
function Aul2BoxRectMod.anchor(r, ax, ay) end
---@param container Aul2BoxRect
---@param src_w number
---@param src_h number
---@param mode? "contain"|"cover"|"fill"
---@return Aul2BoxRect
function Aul2BoxRectMod.fit_aspect(container, src_w, src_h, mode) end

---Complete 2D Quadratic & Cubic Bezier Toolkit (`B.bezier2`).
---@class Aul2BoxBezier2
local Aul2BoxBezier2 = {}
---@param x0 number
---@param y0 number
---@param x1 number
---@param y1 number
---@param x2 number
---@param y2 number
---@return number cx0, number cy0, number cx1, number cy1, number cx2, number cy2, number cx3, number cy3
function Aul2BoxBezier2.q_to_cubic(x0, y0, x1, y1, x2, y2) end
---@param t number
---@param x0 number
---@param y0 number
---@param x1 number
---@param y1 number
---@param x2 number
---@param y2 number
---@param x3? number
---@param y3? number
---@return number x, number y
function Aul2BoxBezier2.eval(t, x0, y0, x1, y1, x2, y2, x3, y3) end
---@param t number
---@param x0 number
---@param y0 number
---@param x1 number
---@param y1 number
---@param x2 number
---@param y2 number
---@param x3? number
---@param y3? number
---@return number dx, number dy
function Aul2BoxBezier2.deriv(t, x0, y0, x1, y1, x2, y2, x3, y3) end
---@param t number
---@param x0 number
---@param y0 number
---@param x1 number
---@param y1 number
---@param x2 number
---@param y2 number
---@param x3? number
---@param y3? number
---@return number d2x, number d2y
function Aul2BoxBezier2.deriv2(t, x0, y0, x1, y1, x2, y2, x3, y3) end
---@param t number
---@param x0 number
---@param y0 number
---@param x1 number
---@param y1 number
---@param x2 number
---@param y2 number
---@param x3? number
---@param y3? number
---@return number tx, number ty
function Aul2BoxBezier2.tangent(t, x0, y0, x1, y1, x2, y2, x3, y3) end
---@param t number
---@param x0 number
---@param y0 number
---@param x1 number
---@param y1 number
---@param x2 number
---@param y2 number
---@param x3? number
---@param y3? number
---@return number nx, number ny
function Aul2BoxBezier2.normal(t, x0, y0, x1, y1, x2, y2, x3, y3) end
---@param t number
---@param x0 number
---@param y0 number
---@param x1 number
---@param y1 number
---@param x2 number
---@param y2 number
---@param x3? number
---@param y3? number
---@return number kappa
function Aul2BoxBezier2.curvature(t, x0, y0, x1, y1, x2, y2, x3, y3) end
---@param t number
---@param x0 number
---@param y0 number
---@param x1 number
---@param y1 number
---@param x2 number
---@param y2 number
---@param x3? number
---@param y3? number
---@return number[] left, number[] right
function Aul2BoxBezier2.split(t, x0, y0, x1, y1, x2, y2, x3, y3) end
---@param x0 number
---@param y0 number
---@param x1 number
---@param y1 number
---@param x2 number
---@param y2 number
---@param x3? number
---@param y3? number
---@return number[] t_values
function Aul2BoxBezier2.extrema(x0, y0, x1, y1, x2, y2, x3, y3) end
---@param x0 number
---@param y0 number
---@param x1 number
---@param y1 number
---@param x2 number
---@param y2 number
---@param x3? number
---@param y3? number
---@return Aul2BoxAABB2
function Aul2BoxBezier2.tight_bbox(x0, y0, x1, y1, x2, y2, x3, y3) end
---@param x0 number
---@param y0 number
---@param x1 number
---@param y1 number
---@param x2 number
---@param y2 number
---@param x3? number
---@param y3? number
---@param t_end? number
---@return number arc_length
function Aul2BoxBezier2.length(x0, y0, x1, y1, x2, y2, x3, y3, t_end) end
---@param x0 number
---@param y0 number
---@param x1 number
---@param y1 number
---@param x2 number
---@param y2 number
---@param x3? number
---@param y3? number
---@param n_segs? integer
---@return Aul2BoxBezierArcLUT
function Aul2BoxBezier2.arc_lut(x0, y0, x1, y1, x2, y2, x3, y3, n_segs) end
---@param px number
---@param py number
---@param x0 number
---@param y0 number
---@param x1 number
---@param y1 number
---@param x2 number
---@param y2 number
---@param x3? number
---@param y3? number
---@return number dist, number t, number cx, number cy
function Aul2BoxBezier2.closest_pt(px, py, x0, y0, x1, y1, x2, y2, x3, y3) end
---@param c1_in number[]
---@param c2_in number[]
---@param tol? number
---@return table[] hits `{t1, t2, x, y}`
function Aul2BoxBezier2.intersect(c1_in, c2_in, tol) end
---@param x0 number
---@param y0 number
---@param x1 number
---@param y1 number
---@param x2 number
---@param y2 number
---@param x3? number
---@param y3? number
---@param tol? number
---@return number[][] polyline
function Aul2BoxBezier2.flatten(x0, y0, x1, y1, x2, y2, x3, y3, tol) end
---@param dist number
---@param x0 number
---@param y0 number
---@param x1 number
---@param y1 number
---@param x2 number
---@param y2 number
---@param x3? number
---@param y3? number
---@param tol? number
---@return number[][] offset_poly
function Aul2BoxBezier2.offset_approx(dist, x0, y0, x1, y1, x2, y2, x3, y3, tol) end

---Complete 24+ IQ 2D SDF Library & CSG / Domain Operators (`B.sdf`).
---@class Aul2BoxSDF
local Aul2BoxSDF = {}
---@param a number
---@param b number
---@param k number
---@return number d, number h
function Aul2BoxSDF.smin_cubic(a, b, k) end
---@param px number
---@param py number
---@param ax number
---@param ay number
---@param bx number
---@param by number
---@param cx number
---@param cy number
---@return number dist, number t
function Aul2BoxSDF.bezier(px, py, ax, ay, bx, by, cx, cy) end
---@param px number
---@param py number
---@param ax number
---@param ay number
---@param bx number
---@param by number
---@param cx number
---@param cy number
---@return number dist, number t
function Aul2BoxSDF.quad_bezier(px, py, ax, ay, bx, by, cx, cy) end
---@param px number
---@param py number
---@param r number
---@return number
function Aul2BoxSDF.circle(px, py, r) end
---@param px number
---@param py number
---@param bx number
---@param by number
---@return number
function Aul2BoxSDF.box(px, py, bx, by) end
---@param px number
---@param py number
---@param bx number
---@param by number
---@param r_tr number
---@param r_br? number
---@param r_tl? number
---@param r_bl? number
---@return number
function Aul2BoxSDF.rounded_box(px, py, bx, by, r_tr, r_br, r_tl, r_bl) end
---@param px number
---@param py number
---@param ax number
---@param ay number
---@param bx number
---@param by number
---@param th number
---@return number
function Aul2BoxSDF.oriented_box(px, py, ax, ay, bx, by, th) end
---@param px number
---@param py number
---@param bx number
---@param by number
---@param chamfer number
---@return number
function Aul2BoxSDF.chamfer_box(px, py, bx, by, chamfer) end
---@param px number
---@param py number
---@param ax number
---@param ay number
---@param bx number
---@param by number
---@return number
function Aul2BoxSDF.segment(px, py, ax, ay, bx, by) end
---@param px number
---@param py number
---@param ax number
---@param ay number
---@param bx number
---@param by number
---@param r number
---@return number
function Aul2BoxSDF.capsule(px, py, ax, ay, bx, by, r) end
---@param px number
---@param py number
---@param x0 number
---@param y0 number
---@param x1 number
---@param y1 number
---@param x2 number
---@param y2 number
---@return number
function Aul2BoxSDF.triangle(px, py, x0, y0, x1, y1, x2, y2) end
---@param px number
---@param py number
---@param poly number[]|Aul2BoxVec2[]
---@return number
function Aul2BoxSDF.polygon(px, py, poly) end
---@param px number
---@param py number
---@param r number
---@param n integer
---@return number
function Aul2BoxSDF.ngon(px, py, r, n) end
---@param px number
---@param py number
---@param r number
---@param n integer
---@param m number Inner angle factor
---@return number
function Aul2BoxSDF.star(px, py, r, n, m) end
---@param px number
---@param py number
---@param half_ang number
---@param r number
---@return number
function Aul2BoxSDF.pie(px, py, half_ang, r) end
---@param px number
---@param py number
---@param half_ang number
---@param ra number
---@param rb number
---@return number
function Aul2BoxSDF.arc(px, py, half_ang, ra, rb) end
---@param px number
---@param py number
---@param a number
---@param b number
---@param c number
---@return number
function Aul2BoxSDF.ring(px, py, a, b, c) end
---@param px number
---@param py number
---@param a number
---@param b number
---@return number
function Aul2BoxSDF.ellipse(px, py, a, b) end
---@param px number
---@param py number
---@param k number
---@return number
function Aul2BoxSDF.parabola(px, py, k) end
---@param px number
---@param py number
---@param half_ang number
---@param r number
---@param w_len number
---@param w_th number
---@return number
function Aul2BoxSDF.horseshoe(px, py, half_ang, r, w_len, w_th) end
---@param px number
---@param py number
---@param bx number
---@param by number
---@param r? number
---@return number
function Aul2BoxSDF.cross(px, py, bx, by, r) end
---@param px number
---@param py number
---@param scale? number
---@return number
function Aul2BoxSDF.heart(px, py, scale) end
---@param px number
---@param py number
---@param ra number
---@param rb number
---@return number
function Aul2BoxSDF.egg(px, py, ra, rb) end
---@param px number
---@param py number
---@param d number
---@param ra number
---@param rb number
---@return number
function Aul2BoxSDF.moon(px, py, d, ra, rb) end
---@param a number
---@param b number
---@return number
function Aul2BoxSDF.op_union(a, b) end
---@param a number
---@param b number
---@return number
function Aul2BoxSDF.op_sub(a, b) end
---@param a number
---@param b number
---@return number
function Aul2BoxSDF.op_isect(a, b) end
---@param a number
---@param b number
---@param k number
---@return number d, number h
function Aul2BoxSDF.op_smin(a, b, k) end
---@param a number
---@param b number
---@param k number
---@return number
function Aul2BoxSDF.op_smax(a, b, k) end
---@param a number
---@param b number
---@param k number
---@return number
function Aul2BoxSDF.op_smin_exp(a, b, k) end
---@param a number
---@param b number
---@param r number
---@return number
function Aul2BoxSDF.op_chamfer_union(a, b, r) end
---@param a number
---@param b number
---@param r number
---@param n integer
---@return number
function Aul2BoxSDF.op_stairs_union(a, b, r, n) end
---@param d number
---@param th number
---@return number
function Aul2BoxSDF.op_onion(d, th) end
---@param d number
---@param r number
---@return number
function Aul2BoxSDF.op_round(d, r) end
---@param px number
---@param py number
---@param sx number
---@param sy number
---@param lx? number
---@param ly? number
---@return number rx, number ry
function Aul2BoxSDF.op_repeat(px, py, sx, sy, lx, ly) end
---@param px number
---@param py number
---@param n integer
---@return number rx, number ry, integer sector
function Aul2BoxSDF.op_repeat_polar(px, py, n) end
---@param fn fun(x: number, y: number): number
---@param px number
---@param py number
---@param eps? number
---@return number gx, number gy
function Aul2BoxSDF.grad2d(fn, px, py, eps) end

---Kubelka-Munk Spectral Pigment Mixing (`B.mixbox`).
---@class Aul2BoxMixbox
local Aul2BoxMixbox = {}
---@param r number
---@param g number
---@param b number
---@return number cR, number cY, number cB, number cW, number resR, number resG, number resB
function Aul2BoxMixbox.rgb_to_latent(r, g, b) end
---@param cR number
---@param cY number
---@param cB number
---@param cW number
---@param resR number
---@param resG number
---@param resB number
---@return number r, number g, number b
function Aul2BoxMixbox.latent_to_rgb(cR, cY, cB, cW, resR, resG, resB) end
---@param r1 number
---@param g1 number
---@param b1 number
---@param r2 number
---@param g2 number
---@param b2 number
---@param t number
---@return number r, number g, number b
function Aul2BoxMixbox.mix(r1, g1, b1, r2, g2, b2, t) end
---@param hex1 integer
---@param hex2 integer
---@param t number
---@return integer hex
function Aul2BoxMixbox.mix_hex(hex1, hex2, t) end
---@param colors (integer|number[])[]
---@param weights number[]
---@return number r, number g, number b
function Aul2BoxMixbox.mix_n(colors, weights) end

---Porter-Duff 12 Operators & W3C 16 Blend Modes (`B.blend2d`).
---@class Aul2BoxBlend2D
local Aul2BoxBlend2D = {}
---@return number, number, number, number
function Aul2BoxBlend2D.clear() end
---@param sr number
---@param sg number
---@param sb number
---@param sa number
---@return number, number, number, number
function Aul2BoxBlend2D.src(sr, sg, sb, sa) end
---@param sr number
---@param sg number
---@param sb number
---@param sa number
---@param dr number
---@param dg number
---@param db number
---@param da number
---@return number, number, number, number
function Aul2BoxBlend2D.dst(sr, sg, sb, sa, dr, dg, db, da) end
---@param sr number
---@param sg number
---@param sb number
---@param sa number
---@param dr number
---@param dg number
---@param db number
---@param da number
---@return number, number, number, number
function Aul2BoxBlend2D.src_over(sr, sg, sb, sa, dr, dg, db, da) end
---@param sr number
---@param sg number
---@param sb number
---@param sa number
---@param dr number
---@param dg number
---@param db number
---@param da number
---@return number, number, number, number
function Aul2BoxBlend2D.dst_over(sr, sg, sb, sa, dr, dg, db, da) end
---@param sr number
---@param sg number
---@param sb number
---@param sa number
---@param dr number
---@param dg number
---@param db number
---@param da number
---@return number, number, number, number
function Aul2BoxBlend2D.src_in(sr, sg, sb, sa, dr, dg, db, da) end
---@param sr number
---@param sg number
---@param sb number
---@param sa number
---@param dr number
---@param dg number
---@param db number
---@param da number
---@return number, number, number, number
function Aul2BoxBlend2D.dst_in(sr, sg, sb, sa, dr, dg, db, da) end
---@param sr number
---@param sg number
---@param sb number
---@param sa number
---@param dr number
---@param dg number
---@param db number
---@param da number
---@return number, number, number, number
function Aul2BoxBlend2D.src_out(sr, sg, sb, sa, dr, dg, db, da) end
---@param sr number
---@param sg number
---@param sb number
---@param sa number
---@param dr number
---@param dg number
---@param db number
---@param da number
---@return number, number, number, number
function Aul2BoxBlend2D.dst_out(sr, sg, sb, sa, dr, dg, db, da) end
---@param sr number
---@param sg number
---@param sb number
---@param sa number
---@param dr number
---@param dg number
---@param db number
---@param da number
---@return number, number, number, number
function Aul2BoxBlend2D.src_atop(sr, sg, sb, sa, dr, dg, db, da) end
---@param sr number
---@param sg number
---@param sb number
---@param sa number
---@param dr number
---@param dg number
---@param db number
---@param da number
---@return number, number, number, number
function Aul2BoxBlend2D.dst_atop(sr, sg, sb, sa, dr, dg, db, da) end
---@param sr number
---@param sg number
---@param sb number
---@param sa number
---@param dr number
---@param dg number
---@param db number
---@param da number
---@return number, number, number, number
function Aul2BoxBlend2D.xor(sr, sg, sb, sa, dr, dg, db, da) end
---@param op "clear"|"src"|"dst"|"src_over"|"dst_over"|"src_in"|"dst_in"|"src_out"|"dst_out"|"src_atop"|"dst_atop"|"xor"
---@param sr number
---@param sg number
---@param sb number
---@param sa number
---@param dr number
---@param dg number
---@param db number
---@param da number
---@return number, number, number, number
function Aul2BoxBlend2D.porter_duff(op, sr, sg, sb, sa, dr, dg, db, da) end
---@param mode "normal"|"multiply"|"screen"|"overlay"|"darken"|"lighten"|"color_dodge"|"color_burn"|"hard_light"|"soft_light"|"difference"|"exclusion"|"hue"|"saturation"|"color"|"luminosity"
---@param sr number
---@param sg number
---@param sb number
---@param dr number
---@param dg number
---@param db number
---@return number r, number g, number b
function Aul2BoxBlend2D.blend_rgb(mode, sr, sg, sb, dr, dg, db) end
---@param mode string
---@param sr number
---@param sg number
---@param sb number
---@param sa number
---@param dr number
---@param dg number
---@param db number
---@param da number
---@param opacity? number
---@return number r, number g, number b, number a
function Aul2BoxBlend2D.composite(mode, sr, sg, sb, sa, dr, dg, db, da, opacity) end

---2D Automatic Motion-Graphics Layout Engine (`B.layout2d`).
---@class Aul2BoxLayout2D
local Aul2BoxLayout2D = {}
---@param container Aul2BoxRect
---@param items Aul2BoxFlexItem[]
---@param opts? Aul2BoxFlexOpts
---@return Aul2BoxRect[]
function Aul2BoxLayout2D.flex(container, items, opts) end
---@param container Aul2BoxRect
---@param items Aul2BoxGridItem[]
---@param opts? Aul2BoxGridOpts
---@return Aul2BoxRect[]
function Aul2BoxLayout2D.grid(container, items, opts) end
---@param container Aul2BoxRect
---@param items Aul2BoxAnchorItem[]
---@return Aul2BoxRect[]
function Aul2BoxLayout2D.anchor(container, items) end

---2D Visibility Polygon, Multi-Scale Truchet, Penrose P2/P3 & Motion Helpers (`B.geom2d_extra`).
---@class Aul2BoxGeom2DExtra
local Aul2BoxGeom2DExtra = {}
---@param ox number
---@param oy number
---@param segments number[][] Array of `{x0, y0, x1, y1}` occluder segments
---@param max_radius? number
---@return number[][] vis_polygon
function Aul2BoxGeom2DExtra.visibility_poly(ox, oy, segments, max_radius) end
---@param x0 number
---@param y0 number
---@param size number
---@param max_depth? integer
---@param seed? integer
---@param split_prob? number
---@return table[] tiles
function Aul2BoxGeom2DExtra.truchet_multiscale(x0, y0, size, max_depth, seed, split_prob) end
---@param mode? "P2"|"P3"
---@param radius? number
---@param subdivisions? integer
---@return table[] triangles
function Aul2BoxGeom2DExtra.penrose_tiling(mode, radius, subdivisions) end
---@param a number
---@param b number
---@param c? number
---@param d? number
---@return number sx, number sy, number angle
function Aul2BoxGeom2DExtra.squash_stretch(a, b, c, d) end
---@param vals number[]
---@param delay number
---@param spr? number
---@param zeta? number
---@param dt? number
---@return number[]
function Aul2BoxGeom2DExtra.follow_through(vals, delay, spr, zeta, dt) end
---@param t number
---@param freq? number
---@param decay? number
---@param amp? number
---@return number
function Aul2BoxGeom2DExtra.overshoot_ease(t, freq, decay, amp) end
---@param t number
---@param freq? number
---@param amp? number
---@param octaves? integer
---@param amp_mult? number
---@param seed? integer
---@return number dx, number dy
function Aul2BoxGeom2DExtra.wiggle(t, freq, amp, octaves, amp_mult, seed) end
---@param pts number[][]
---@param t number
---@param closed? boolean
---@param bank_amt? number
---@return number x, number y, number angle_rad, number bank_rad
function Aul2BoxGeom2DExtra.path_follow_2d(pts, t, closed, bank_amt) end

---Zero-GC Performance, Memory Pools, Shader Pack & Profiling Toolkit (`B.opt`).
---@class Aul2BoxOpt
---@field _VERSION string
---@field _NAME string
---@field _HAS_JIT boolean
---@field _HAS_FFI boolean
---@field _HAS_BIT boolean
---@field _HAS_TABLE_NEW boolean
---@field _HAS_TABLE_CLEAR boolean
---@field _HAS_STRING_BUFFER boolean
---@field _HAS_JIT_UTIL boolean
---@field _HAS_JIT_PROFILE boolean
---@field FrameArena Aul2BoxFrameArena
---@field arena { new: fun(opts?: table): Aul2BoxFrameArena }
---@field pool { acquire: fun(narr?: integer, nrec?: integer): table, release: fun(t: table), clear: fun(), stats: fun(): table }
---@field Pool { acquire: fun(narr?: integer, nrec?: integer): table, release: fun(t: table), clear: fun(), stats: fun(): table }
---@field SoAVec3 { new: fun(capacity: integer, dtype?: "f32"|"f64"): Aul2BoxSoAVec3 }
---@field frame_cache { get: fun(key: string): any, set: fun(key: string, val: any), invalidate: fun(key?: string) }
---@field math_fast { lut1d: fun(fn: fun(x: number): number, x0: number, x1: number, n?: integer): Aul2BoxLUT1D, sin: fun(x: number): number, cos: fun(x: number): number }
---@field shader_pack { cb: fun(n: integer): number[], pack4: fun(a?: number, b?: number, c?: number, d?: number): number[], pack8: fun(...: number): number[], pack12: fun(...: number): number[], pack16: fun(...: number): number[], pingpong: fun(buf_a?: string, buf_b?: string): Aul2BoxPingPong }
---@field PingPong fun(buf_a?: string, buf_b?: string): Aul2BoxPingPong
---@field cb fun(n: integer): number[]
---@field trace_audit { start: fun(reset_stats?: boolean): boolean, stop: fun(): boolean, report: fun(limit?: integer): table }
---@field min fun(a: number, ...: number): number
---@field max fun(a: number, ...: number): number
---@field clamp fun(x: number, lo: number, hi: number): number
---@field saturate fun(x: number): number
---@field in_bounds fun(x: number, y: number, w: number, h: number): boolean
---@field band fun(a: integer, b: integer, ...: integer): integer
---@field bor fun(a: integer, b: integer, ...: integer): integer
---@field bxor fun(a: integer, b: integer, ...: integer): integer
---@field bnot fun(a: integer): integer
---@field lshift fun(a: integer, n: integer): integer
---@field rshift fun(a: integer, n: integer): integer
---@field arshift fun(a: integer, n: integer): integer
---@field tobit fun(x: number): integer
---@field shift fun(a: integer, n: integer): integer
---@field hex_to_rgb fun(col: integer): number, number, number
---@field lru fun(key: string, sig: any, compute_fn: fun(): any, max_entries?: integer): any
local Aul2BoxOpt = {}
---@return PerfOptModule?
function Aul2BoxOpt.native() end
function Aul2BoxOpt.reset_native_probe() end
---@return boolean
function Aul2BoxOpt.has_native() end
---@return boolean
function Aul2BoxOpt.is_saving() end
---@return integer
function Aul2BoxOpt.cache_gen() end
---@return table
function Aul2BoxOpt.vram_info() end
---@param profile? "default"|"aggressive"|"conservative"
---@return boolean
function Aul2BoxOpt.jit_tune(profile) end
---@return table
function Aul2BoxOpt.info() end
---@param narr integer
---@param nrec integer
---@return table
function Aul2BoxOpt.table_new(narr, nrec) end
---@param t table
function Aul2BoxOpt.table_clear(t) end
---@param cap? integer
---@return userdata|table
function Aul2BoxOpt.strbuf_new(cap) end
---@param capacity integer
---@param dtype? "f32"|"f64"
---@return Aul2BoxSoAVec3
function Aul2BoxOpt.soa_vec3(capacity, dtype) end
---@param max_quads? integer
---@param opts? table
---@return Aul2BoxPolyBatch
function Aul2BoxOpt.poly_batch(max_quads, opts) end
---@param ... any
---@return string
function Aul2BoxOpt.memo_hash(...) end
---@param key string
---@param sig any
---@param compute_fn fun(): any
---@param max_entries? integer
---@return any
function Aul2BoxOpt.memo(key, sig, compute_fn, max_entries) end
---@param key? string
---@return table
function Aul2BoxOpt.memo_stats(key) end
---@param key? string
function Aul2BoxOpt.memo_invalidate(key) end
---@param op string
---@param params? table
---@return boolean
function Aul2BoxOpt.gpu_fast(op, params) end
---@param fn_us fun(): number
function Aul2BoxOpt.set_clock(fn_us) end
---@return number microseconds
function Aul2BoxOpt.now_us() end
---@param tag string
function Aul2BoxOpt.profile_begin(tag) end
---@param tag string
---@return number elapsed_us
function Aul2BoxOpt.profile_end(tag) end
---@param tag string
---@param fn fun(...: any): ...
---@param ... any
---@return any ...
function Aul2BoxOpt.profile(tag, fn, ...) end
---@param tag? string
---@return table
function Aul2BoxOpt.profile_report(tag) end
---@param tag? string
function Aul2BoxOpt.profile_reset(tag) end
---@param reset_stats? boolean
---@return boolean
function Aul2BoxOpt.trace_audit_start(reset_stats) end
---@return boolean
function Aul2BoxOpt.trace_audit_stop() end
---@param limit? integer Maximum events, 0 for counters only. Defaults to all.
---@return table
function Aul2BoxOpt.trace_audit_report(limit) end
function Aul2BoxOpt.readback_audit_reset() end
function Aul2BoxOpt.readback_audit_start() end
function Aul2BoxOpt.readback_audit_stop() end
---@return table
function Aul2BoxOpt.readback_audit_report() end

-- ============================================================================
-- 5. Unified `aul2box` Module (`local B = require("aul2box")`)
-- ============================================================================

---@class Aul2Box
---@field _VERSION string
---@field _NAME string
---@field _TARGET string
---@field raw_type fun(v: any): type
---@field _HAS_JIT boolean
---@field _HAS_FFI boolean
---@field _HAS_BIT boolean
---@field _HAS_TABLE_NEW boolean
---@field _HAS_TABLE_CLEAR boolean
---@field _HAS_STRING_BUFFER boolean
---@field _HAS_JIT_UTIL boolean
---@field _HAS_JIT_PROFILE boolean
---@field Quat Aul2BoxQuat
---@field DualQuat Aul2BoxDualQuat
---@field Dual Aul2BoxDual
---@field pga Aul2BoxPGA
---@field nurbs Aul2BoxNurbs
---@field clothoid Aul2BoxClothoid
---@field conformal Aul2BoxConformal
---@field sdf Aul2BoxSDF
---@field spring Aul2BoxSpring
---@field easing Aul2BoxEasingTable
---@field ft_detarame Aul2BoxEaseFn[]
---@field ft_original Aul2BoxEaseFn[]
---@field SpatialHashGrid Aul2BoxSpatialHashGrid
---@field mpm Aul2BoxMPM
---@field opt Aul2BoxOpt
---@field bus Aul2BoxBus
---@field harmony Aul2BoxHarmony
---@field utf8 Aul2BoxUTF8
---@field time Aul2BoxTime
---@field poly Aul2BoxPoly
---@field vec2 Aul2BoxVec2Mod
---@field mat2d Aul2BoxMat2DMod
---@field mat3 Aul2BoxMat3Mod
---@field aabb2 Aul2BoxAABB2Mod
---@field obb2 Aul2BoxOBB2Mod
---@field rect Aul2BoxRectMod
---@field bezier2 Aul2BoxBezier2
---@field mixbox Aul2BoxMixbox
---@field blend2d Aul2BoxBlend2D
---@field layout2d Aul2BoxLayout2D
---@field geom2d_extra Aul2BoxGeom2DExtra
---@field phys2d Aul2BoxPhys2D
local B = {}

-- Section 1: NaN-Safe Scalar Math & Bitwise Primitives
---@param a number
---@param ... number
---@return number
function B.min(a, ...) end
---@param a number
---@param ... number
---@return number
function B.max(a, ...) end
---@param a number
---@param ... number
---@return number
function B.min_safe(a, ...) end
---@param a number
---@param ... number
---@return number
function B.max_safe(a, ...) end
---@param x number
---@param lo number
---@param hi number
---@return number
function B.clamp(x, lo, hi) end
---@param x number
---@param lo number
---@param hi number
---@return number
function B.clamp_safe(x, lo, hi) end
---@param x number
---@return number
function B.saturate(x) end
---@param x number
---@return number
function B.saturate_safe(x) end
---@param x any
---@return boolean
function B.is_finite(x) end
---@param x any
---@param default? number
---@return number
function B.safe_num(x, default) end
---@param a number
---@param b number
---@param default? number
---@return number
function B.fast_div(a, b, default) end
---@param x number
---@param y number
---@param w number
---@param h number
---@return boolean
function B.in_bounds(x, y, w, h) end
---@param x number
---@param y number
---@param w number
---@param h number
---@return boolean
function B.in_bounds1(x, y, w, h) end
---@param a number
---@param b number
---@param t number
---@return number
function B.lerp(a, b, t) end
---@overload fun(x: number): number
---@param edge0 number
---@param edge1 number
---@param x number
---@return number
function B.smoothstep(edge0, edge1, x) end
---@overload fun(x: number): number
---@param edge0 number
---@param edge1 number
---@param x number
---@return number
function B.smootherstep(edge0, edge1, x) end
---@param x number
---@return number
function B.cbrt(x) end
---@param x number
---@param ... number|number[]
---@return number
function B.fma_horner(x, ...) end
---@param a integer
---@param b integer
---@param ... integer
---@return integer
function B.band(a, b, ...) end
---@param a integer
---@param b integer
---@param ... integer
---@return integer
function B.bor(a, b, ...) end
---@param a integer
---@param b integer
---@param ... integer
---@return integer
function B.bxor(a, b, ...) end
---@param a integer
---@return integer
function B.bnot(a) end
---@param a integer
---@param n integer
---@return integer
function B.lshift(a, n) end
---@param a integer
---@param n integer
---@return integer
function B.rshift(a, n) end
---@param a integer
---@param n integer
---@return integer
function B.arshift(a, n) end
---@param x number
---@return integer
function B.tobit(x) end
---@param a integer
---@param n integer
---@return integer
function B.shift(a, n) end

-- Section 2: Lazy Native Bridges & Capability Probe
---@return Aul2BoxCore?
function B.core() end
---@return Aul2BoxCore?
function B.native() end
function B.reset_core_probe() end
---@return GfxCoreGPUModule?
function B.gpu_native() end
---@return AudioKitModule?
function B.audio_native() end
---@param path string
---@param layer? integer
---@param frame? integer
---@param length? integer
---@return any
function B.soundregister(path, layer, frame, length) end
---@return boolean
function B.has_core() end
---@return boolean
function B.has_native() end
---@return boolean
function B.has_gpu_native() end
---@return boolean
function B.has_audio_native() end
---@return boolean
function B.has_shader() end
---@param refresh? boolean
---@return Aul2BoxCaps
function B.caps(refresh) end
---@param name string Short key (`"core"`, `"gfx"`, `"mesh3d"`, etc.) or exact module name
---@return boolean
function B.has_plugin(name) end

-- Section 3: Vec3, Quaternions, Dual Quaternions, Dual AD
---@param ax number
---@param ay number
---@param az number
---@param bx number
---@param by number
---@param bz number
---@return number x, number y, number z
function B.vec3_add(ax, ay, az, bx, by, bz) end
---@param ax number
---@param ay number
---@param az number
---@param bx number
---@param by number
---@param bz number
---@return number x, number y, number z
function B.vec3_sub(ax, ay, az, bx, by, bz) end
---@param ax number
---@param ay number
---@param az number
---@param s number
---@return number x, number y, number z
function B.vec3_scale(ax, ay, az, s) end
---@param ax number
---@param ay number
---@param az number
---@param bx number
---@param by number
---@param bz number
---@return number
function B.vec3_dot(ax, ay, az, bx, by, bz) end
---@param ax number
---@param ay number
---@param az number
---@param bx number
---@param by number
---@param bz number
---@return number x, number y, number z
function B.vec3_cross(ax, ay, az, bx, by, bz) end
---@param ax number
---@param ay number
---@param az number
---@return number
function B.vec3_len_sq(ax, ay, az) end
---@param ax number
---@param ay number
---@param az number
---@return number
function B.vec3_len(ax, ay, az) end
---@param ax number
---@param ay number
---@param az number
---@return number x, number y, number z
function B.vec3_normalize(ax, ay, az) end
---@param ax number
---@param ay number
---@param az number
---@param bx number
---@param by number
---@param bz number
---@param t number
---@return number x, number y, number z
function B.vec3_lerp(ax, ay, az, bx, by, bz, t) end
---@param ix number
---@param iy number
---@param iz number
---@param nx number
---@param ny number
---@param nz number
---@return number rx, number ry, number rz
function B.vec3_reflect(ix, iy, iz, nx, ny, nz) end
---@return number w, number x, number y, number z
function B.quat_identity() end
---@param w number
---@param x number
---@param y number
---@param z number
---@return number w, number x, number y, number z
function B.quat_normalize(w, x, y, z) end
---@param w number
---@param x number
---@param y number
---@param z number
---@return number w, number x, number y, number z
function B.quat_conj(w, x, y, z) end
---@param w1 number
---@param x1 number
---@param y1 number
---@param z1 number
---@param w2 number
---@param x2 number
---@param y2 number
---@param z2 number
---@return number w, number x, number y, number z
function B.quat_mul(w1, x1, y1, z1, w2, x2, y2, z2) end
---@param rx number
---@param ry number
---@param rz number
---@return number w, number x, number y, number z
function B.quat_from_euler_zyx(rx, ry, rz) end
---@param rx number
---@param ry number
---@param rz number
---@return number w, number x, number y, number z
function B.quat_from_euler_zyx_rad(rx, ry, rz) end
---@param rx_deg number
---@param ry_deg number
---@param rz_deg number
---@return number w, number x, number y, number z
function B.quat_from_euler_zyx_deg(rx_deg, ry_deg, rz_deg) end
---@param w number
---@param x number
---@param y number
---@param z number
---@return number rx, number ry, number rz
function B.quat_to_euler_zyx(w, x, y, z) end
---@param w number
---@param x number
---@param y number
---@param z number
---@return number rx, number ry, number rz
function B.quat_to_euler_zyx_rad(w, x, y, z) end
---@param w number
---@param x number
---@param y number
---@param z number
---@return number rx_deg, number ry_deg, number rz_deg
function B.quat_to_euler_zyx_deg(w, x, y, z) end
---@param ax number
---@param ay number
---@param az number
---@param rad number
---@return number w, number x, number y, number z
function B.quat_from_axis_angle(ax, ay, az, rad) end
---@param w number
---@param qx number
---@param qy number
---@param qz number
---@param vx number
---@param vy number
---@param vz number
---@return number rx, number ry, number rz
function B.quat_rotate(w, qx, qy, qz, vx, vy, vz) end
---@param w1 number
---@param x1 number
---@param y1 number
---@param z1 number
---@param w2 number
---@param x2 number
---@param y2 number
---@param z2 number
---@param t number
---@return number w, number x, number y, number z
function B.quat_slerp(w1, x1, y1, z1, w2, x2, y2, z2, t) end
---@param ax number
---@param ay number
---@param az number
---@param bx number
---@param by number
---@param bz number
---@return number w, number x, number y, number z
function B.quat_shortest_arc(ax, ay, az, bx, by, bz) end
---@param vx number
---@param vy number
---@param vz number
---@param nx number
---@param ny number
---@param nz number
---@param rad number
---@return number rx, number ry, number rz
function B.rodrigues_rotate(vx, vy, vz, nx, ny, nz, rad) end
---@param w? number
---@param x? number
---@param y? number
---@param z? number
---@return Aul2BoxQuat
function B.quat(w, x, y, z) end
---@param qr? Aul2BoxQuat
---@param qd? Aul2BoxQuat
---@return Aul2BoxDualQuat
function B.dual_quat(qr, qd) end
---@param v? number
---@param d? number
---@return Aul2BoxDual
function B.dual(v, d) end

-- Section 5: Color Spaces, Perceptual Metrics & Tone Mapping
---@param r number
---@param g number
---@param b number
---@return number lr, number lg, number lb
function B.srgb_to_linear(r, g, b) end
---@param r number
---@param g number
---@param b number
---@return number sr, number sg, number sb
function B.linear_to_srgb(r, g, b) end
---@param r number
---@param g number
---@param b number
---@return number L, number a, number b_ok
function B.linear_rgb_to_oklab(r, g, b) end
---@param L number
---@param a number
---@param b_ok number
---@return number r, number g, number b
function B.oklab_to_linear_rgb(L, a, b_ok) end
---@param r number
---@param g number
---@param b number
---@return number L, number a, number b_ok
function B.rgb_to_oklab(r, g, b) end
---@param L number
---@param a number
---@param b_ok number
---@return number r, number g, number b
function B.oklab_to_rgb(L, a, b_ok) end
---@param r number
---@param g number
---@param b number
---@return number L, number C, number h
function B.rgb_to_oklch(r, g, b) end
---@param L number
---@param C number
---@param h number
---@return number r, number g, number b
function B.oklch_to_rgb(L, C, h) end
---@param L number
---@param C number
---@param h number
---@param mode? "chroma"|"project"|"soft"
---@return number r, number g, number b, number clipped_L, number clipped_C
function B.oklch_gamut_clip(L, C, h, mode) end
---@param r1 number
---@param g1 number
---@param b1 number
---@param r2 number
---@param g2 number
---@param b2 number
---@param t number
---@return number r, number g, number b
function B.oklab_lerp(r1, g1, b1, r2, g2, b2, t) end
---@param r1 number
---@param g1 number
---@param b1 number
---@param r2 number
---@param g2 number
---@param b2 number
---@param t number
---@return number r, number g, number b
function B.lerp_oklab(r1, g1, b1, r2, g2, b2, t) end
---@param r1 number
---@param g1 number
---@param b1 number
---@param r2 number
---@param g2 number
---@param b2 number
---@return number delta_e
function B.oklab_delta_e(r1, g1, b1, r2, g2, b2) end
---@param r number
---@param g number
---@param b number
---@param ref_nits? number
---@return number Jz, number az, number bz
function B.rgb_to_jzazbz(r, g, b, ref_nits) end
---@param Jz number
---@param az number
---@param bz number
---@param ref_nits? number
---@return number r, number g, number b
function B.jzazbz_to_rgb(Jz, az, bz, ref_nits) end
---@param L1 number
---@param a1 number
---@param b1 number
---@param L2 number
---@param a2 number
---@param b2 number
---@return number delta_e
function B.ciede2000(L1, a1, b1, L2, a2, b2) end
---@param kelvin number
---@return number r, number g, number b
function B.blackbody_rgb(kelvin) end
---@param nx number
---@param ny number
---@param nz number
---@param vx number
---@param vy number
---@param vz number
---@param lx number
---@param ly number
---@param lz number
---@param rough number
---@param metallic number
---@param f0r number
---@param f0g number
---@param f0b number
---@return number r, number g, number b
function B.ggx_brdf(nx, ny, nz, vx, vy, vz, lx, ly, lz, rough, metallic, f0r, f0g, f0b) end
---@param r number
---@param g number
---@param b number
---@return number tr, number tg, number tb
function B.aces_filmic(r, g, b) end
---@param r number
---@param g number
---@param b number
---@param punchy? boolean
---@return number tr, number tg, number tb
function B.tonemap_agx(r, g, b, punchy) end
---@param r number
---@param g number
---@param b number
---@return number tr, number tg, number tb
function B.tonemap_pbr_neutral(r, g, b) end
---@param col integer Packed 24-bit RGB `0xRRGGBB`
---@return number r, number g, number b Normalized in `[0, 1]`
function B.hex_to_rgb(col) end
---@param r number Normalized `[0, 1]`
---@param g number Normalized `[0, 1]`
---@param b number Normalized `[0, 1]`
---@return integer hex
function B.rgb_to_hex(r, g, b) end
---@param col integer
---@return integer r, integer g, integer b 0..255
function B.rgb_from_int(col) end
---@param r number 0..255
---@param g number 0..255
---@param b number 0..255
---@return integer hex
function B.rgb_to_int(r, g, b) end

-- Section 6 & 20: Curves, Frames, Splines, Hobby Curve, One-Euro & FABRIK
---@param pts number[][]
---@param init_up? number[]
---@return table[] frames
function B.rmf_double_reflection(pts, init_up) end
---@param pts number[][]
---@param closed? boolean
---@param init_up? number[]
---@return table[] frames
function B.bishop_frame(pts, closed, init_up) end
---@param pts number[][]
---@param init_up? number[]
---@return table[] frames
function B.rmf_frames(pts, init_up) end
---@param pts number[][]
---@param closed? boolean
---@param iters? integer
---@param lambda? number
---@param mu? number
---@return number[][]
function B.taubin_smooth(pts, closed, iters, lambda, mu) end
---@param p0 number[]
---@param p1 number[]
---@param p2 number[]
---@param p3 number[]
---@param u number
---@param alpha? number
---@return number x, number y, number z
function B.centripetal_catmull_rom(p0, p1, p2, p3, u, alpha) end
---@param p0 number[]
---@param p1 number[]
---@param p2 number[]
---@param p3 number[]
---@param u number
---@param alpha? number
---@return number x, number y, number z
function B.catmull_rom_eval(p0, p1, p2, p3, u, alpha) end
---@param u number
---@param p0 number
---@param p1 number
---@param p2 number
---@param p3 number
---@return number
function B.bezier3_eval(u, p0, p1, p2, p3) end
---@param u number
---@param p0 number
---@param p1 number
---@param p2 number
---@param p3 number
---@return number
function B.bezier3_deriv(u, p0, p1, p2, p3) end
---@param x0 number
---@param y0 number
---@param z0 number
---@param x1 number
---@param y1 number
---@param z1 number
---@param x2 number
---@param y2 number
---@param z2 number
---@param x3 number
---@param y3 number
---@param z3 number
---@param u_end? number
---@return number
function B.bezier3_arc_length(x0, y0, z0, x1, y1, z1, x2, y2, z2, x3, y3, z3, u_end) end
---@param s number
---@param x0 number
---@param y0 number
---@param z0 number
---@param x1 number
---@param y1 number
---@param z1 number
---@param x2 number
---@param y2 number
---@param z2 number
---@param x3 number
---@param y3 number
---@param z3 number
---@param total_len? number
---@return number u
function B.bezier3_invert_arc_length(s, x0, y0, z0, x1, y1, z1, x2, y2, z2, x3, y3, z3, total_len) end
---@param speed_fn fun(u: number): number
---@param u0 number
---@param u1 number
---@return number
function B.arc_length_integrate(speed_fn, u0, u1) end
---@param curve_fn fun(u: number): number, number, number?
---@param segments? integer
---@return Aul2BoxArcLenLUT
function B.arc_length_table(curve_fn, segments) end
---@param tbl Aul2BoxArcLenLUT
---@param s_norm number
---@return number u
function B.arc_length_eval(tbl, s_norm) end
---@param pts number[]|Aul2BoxVec2[] Control points to interpolate with smooth G2 Hobby spline
---@param closed? boolean Closed loop (default false)
---@param tension? number Curve tension (default 1.0)
---@return Aul2BoxCubicSeg[] segments
function B.hobby_curve(pts, closed, tension) end
---@param f_min? number
---@param beta? number
---@param d_cutoff? number
---@param x0? number
---@return Aul2BoxOneEuroState
function B.one_euro_new(f_min, beta, d_cutoff, x0) end
---@param st Aul2BoxOneEuroState
---@param x number
---@param dt number
---@return number
function B.one_euro_step(st, x, dt) end
---@param joints number[][]
---@param target number[]
---@param iters? integer
---@param tol? number
---@param pole? number[]
---@return number[][]
function B.fabrik_solve(joints, target, iters, tol, pole) end

-- Section 7: Springs & Easings
---@param f? number
---@param zeta? number
---@param r? number
---@param x0? number
---@return Aul2BoxDynamics2State
function B.dynamics2_new(f, zeta, r, x0) end
---@param st Aul2BoxDynamics2State
---@param x number
---@param dt number
---@param xd? number
---@return number y, number yd
function B.dynamics2_step(st, x, dt, xd) end
---@param t number
---@param x0 number
---@param v0 number
---@param target number
---@param omega number
---@param zeta number
---@return number x, number v
function B.spring_eval(t, x0, v0, target, omega, zeta) end
---@param t number
---@param x1 number
---@param x2 number
---@return number u
function B.cubic_bezier_solve_x(t, x1, x2) end
---@param t number
---@param x1 number
---@param y1 number
---@param x2 number
---@param y2 number
---@return number y, number velocity
function B.cubic_bezier(t, x1, y1, x2, y2) end
---@param t number
---@param x1 number
---@param y1 number
---@param x2 number
---@param y2 number
---@return number
function B.cubic_bezier_ease(t, x1, y1, x2, y2) end
---@param id string|integer Easing name or 1-based index
---@param t number Current time
---@param b? number Start value (default 0)
---@param c? number Change in value (default 1)
---@param d? number Duration (default 1)
---@param s? number Overshoot / spring parameter
---@param a? number Elastic amplitude
---@param p? number Elastic period
---@param table_mode? "detarame"|"original"
---@return number
function B.ease(id, t, b, c, d, s, a, p, table_mode) end

---@param raw number
---@param phase number|fun(time: number): number Sample the approach before the rebound.
---@param preset? integer|false
---@param response? integer 0 = off, 1 = bounce, 2 = elastic, 3 = glide
---@param strength? number
---@param tail? number
---@param slot? integer|false
---@param obj? table
---@param squared_slide? boolean Compensate for the quick warp shader's quadratic travel.
---@return number cut, number camera_offset, number approach_time, number? recoil_speed, number? glide_rate
function B.whip_motion(raw, phase, preset, response, strength, tail, slot, obj, squared_slide) end

-- Section 8: Hashing, Counter-Based PRNGs & Noise
---@param x integer
---@return number u32
function B.hash_u32(x) end
---@param x integer
---@param y integer
---@return number u32
function B.hash2(x, y) end
---@param x integer
---@param y integer
---@param z integer
---@return number u32
function B.hash3(x, y, z) end
---@param seed integer
---@param id? integer
---@param frame? integer
---@return number u01
function B.rand01(seed, id, frame) end
---@param c0 integer
---@param c1 integer
---@param c2 integer
---@param c3 integer
---@param k0 integer
---@param k1 integer
---@return number r0, number r1, number r2, number r3
function B.philox4x32(c0, c1, c2, c3, k0, k1) end
---@param seed? integer
---@param seq? integer
---@return Aul2BoxPCG32State
function B.pcg32_new(seed, seq) end
---@param st Aul2BoxPCG32State
---@return number u32
function B.pcg32_next(st) end
---@param st Aul2BoxPCG32State
---@return number u01
function B.pcg32_float(st) end
---@param x number
---@param y number
---@param frame? integer
---@return number u01
function B.ign(x, y, frame) end
---@param n integer
---@return number u, number v
function B.r2_seq(n) end
---@param x number
---@param y number
---@return number val, number dx, number dy
function B.simplex2_grad(x, y) end
---@param x number
---@param y number
---@return number
function B.simplex2(x, y) end
---@param x number
---@param y number
---@param z number
---@return number val, number dx, number dy, number dz
function B.simplex3_grad(x, y, z) end
---@param x number
---@param y number
---@param z number
---@return number
function B.simplex3(x, y, z) end
---@param x number
---@param y number
---@return number vx, number vy
function B.curl2(x, y) end
---@param x number
---@param y number
---@param z number
---@return number vx, number vy, number vz
function B.curl3(x, y, z) end
---@param x number
---@param y number
---@param octaves? integer
---@param lacunarity? number
---@param gain? number
---@return number
function B.fbm2(x, y, octaves, lacunarity, gain) end
---@param x number
---@param y number
---@param z number
---@param octaves? integer
---@param lacunarity? number
---@param gain? number
---@return number
function B.fbm3(x, y, z, octaves, lacunarity, gain) end
---@param x number
---@param y number
---@param octaves? integer
---@param lacunarity? number
---@param gain? number
---@return number
function B.ridged2(x, y, octaves, lacunarity, gain) end
---@param x number
---@param y number
---@param z number
---@param octaves? integer
---@param lacunarity? number
---@param gain? number
---@return number
function B.ridged3(x, y, z, octaves, lacunarity, gain) end
---@param x number
---@param y number
---@param strength? number
---@param octaves? integer
---@param lacunarity? number
---@param gain? number
---@return number wx, number wy
function B.domain_warp2(x, y, strength, octaves, lacunarity, gain) end
---@param x number
---@param y number
---@param jitter? number
---@return number f1, number f2, number cell_id
function B.worley2(x, y, jitter) end
---@param x number
---@param y number
---@param seed? integer
---@return number val, number dx, number dy
function B.simplex2s_2d(x, y, seed) end
---@param x number
---@param y number
---@param z number
---@param seed? integer
---@return number val, number dx, number dy, number dz
function B.simplex2s_3d(x, y, z, seed) end
---@param x number
---@param y number
---@param seed? integer
---@return number vx, number vy
function B.curl_2d(x, y, seed) end
---@param x number
---@param y number
---@param z number
---@param seed? integer
---@return number vx, number vy, number vz
function B.curl_3d(x, y, z, seed) end

-- Section 9 & 10: Geometry, Topology, PDE & Number Theory
---@param i integer
---@param n integer
---@param radius? number
---@return number x, number y, number z
function B.fibonacci_sphere(i, n, radius) end
---@param H Aul2BoxMat3
---@param x number
---@param y number
---@return number px, number py
function B.homography_apply(H, x, y) end
---@param s1x number
---@param s1y number
---@param s2x number
---@param s2y number
---@param s3x number
---@param s3y number
---@param s4x number
---@param s4y number
---@param d1x number
---@param d1y number
---@param d2x number
---@param d2y number
---@param d3x number
---@param d3y number
---@param d4x number
---@param d4y number
---@return Aul2BoxMat3?
function B.solve_homography_dlt(s1x, s1y, s2x, s2y, s3x, s3y, s4x, s4y, d1x, d1y, d2x, d2y, d3x, d3y, d4x, d4y) end
---@param x integer
---@param y integer
---@param z integer
---@return integer
function B.morton3d(x, y, z) end
---@param poly number[][]
---@param ax number
---@param ay number
---@param bx number
---@param by number
---@return number[][]
function B.clip_polygon_halfplane(poly, ax, ay, bx, by) end
---@param poly number[][]
---@return number area, number cx, number cy
function B.polygon_moments(poly) end
---@param coords number[]
---@param hole_indices? integer[]
---@param dim? integer
---@return integer[] tri_indices
function B.earcut(coords, hole_indices, dim) end
---@param n integer
---@return boolean
function B.is_prime(n) end
---@param k integer
---@return integer
function B.prime_nth(k) end
---@param limit integer
---@return integer
function B.prime_count(limit) end
---@param limit integer
---@return integer[]
function B.primes_upto(limit) end
---@param mask_data userdata
---@param seed_x integer
---@param seed_y integer
---@param w integer
---@param h integer
---@param out_data userdata
---@return boolean
function B.geodesic_heat(mask_data, seed_x, seed_y, w, h, out_data) end
---@param vx_tbl number[]
---@param vy_tbl number[]
---@param w integer
---@param h integer
---@return any ...
function B.helmholtz_decompose(vx_tbl, vy_tbl, w, h) end
---@param src_data userdata
---@param dst_data userdata
---@param mask_data userdata
---@param w integer
---@param h integer
---@param screen_alpha? number
---@return boolean
function B.poisson_blend(src_data, dst_data, mask_data, w, h, screen_alpha) end
---@param px number
---@param py number
---@param poly_xy number[]
---@return number
function B.winding_2d(px, py, poly_xy) end
---@param ax number
---@param ay number
---@param bx number
---@param by number
---@param cx number
---@param cy number
---@return number
function B.orient2d(ax, ay, bx, by, cx, cy) end
---@param ax number
---@param ay number
---@param bx number
---@param by number
---@param cx number
---@param cy number
---@param dx number
---@param dy number
---@return number
function B.incircle(ax, ay, bx, by, cx, cy, dx, dy) end
---@param data userdata
---@param w integer
---@param h integer
---@param min_persistence? number
---@return boolean
function B.persistence_filter(data, w, h, min_persistence) end

-- Section 11 & 25: GPU Shader Dispatch & High-Level Pipelines
---@param op string
---@param params? table
---@return boolean
function B.gpu_dispatch(op, params) end
---@param target AviUtl2BufferTarget
---@param src AviUtl2BufferTarget
---@param opts? table
---@return boolean
function B.jfa_sdf(target, src, opts) end
---@param target AviUtl2BufferTarget
---@param src AviUtl2BufferTarget
---@param opts? table
---@return boolean
function B.radiance_cascades_2d(target, src, opts) end
---@param target AviUtl2BufferTarget
---@param src AviUtl2BufferTarget
---@param opts? table
---@return boolean
function B.dual_kawase_bloom(target, src, opts) end
---@param target AviUtl2BufferTarget
---@param src AviUtl2BufferTarget
---@param opts? table
---@return boolean
function B.jimenez_bloom(target, src, opts) end
---@param target AviUtl2BufferTarget
---@param src AviUtl2BufferTarget
---@param opts? table
---@return boolean
function B.cas_sharpen(target, src, opts) end
---@param target AviUtl2BufferTarget
---@param src AviUtl2BufferTarget
---@param opts? table
---@return boolean
function B.film_halation(target, src, opts) end
---@param target AviUtl2BufferTarget
---@param src AviUtl2BufferTarget
---@param opts? table
---@return boolean
function B.bokeh_catseye(target, src, opts) end
---@param target AviUtl2BufferTarget
---@param src AviUtl2BufferTarget
---@param opts? table
---@return boolean
function B.dither_stbn(target, src, opts) end
---@param target AviUtl2BufferTarget
---@param src_a AviUtl2BufferTarget
---@param src_b AviUtl2BufferTarget
---@param opts? table
---@return boolean
function B.laplacian_blend(target, src_a, src_b, opts) end
---@param target AviUtl2BufferTarget
---@param src AviUtl2BufferTarget
---@param opts? table
---@return boolean
function B.sdf_bevel_neon(target, src, opts) end
---@param target AviUtl2BufferTarget
---@param src AviUtl2BufferTarget
---@param opts? table
---@return boolean
function B.conformal_mobius_droste(target, src, opts) end
---@param target AviUtl2BufferTarget
---@param src AviUtl2BufferTarget
---@param opts? table
---@return boolean
function B.conformal_poincare_tile(target, src, opts) end
---@param target AviUtl2BufferTarget
---@param src AviUtl2BufferTarget
---@param opts? table
---@return boolean
function B.saber_plasma_sdf(target, src, opts) end
---@param target AviUtl2BufferTarget
---@param src AviUtl2BufferTarget
---@param opts? table
---@return boolean
function B.shadow_area_cone(target, src, opts) end
---@param target AviUtl2BufferTarget
---@param src AviUtl2BufferTarget
---@param opts? table
---@return boolean
function B.sapphire_glint(target, src, opts) end
---@param target AviUtl2BufferTarget
---@param src AviUtl2BufferTarget
---@param opts? table
---@return boolean
function B.inertial_shake_blur(target, src, opts) end
---@param target AviUtl2BufferTarget
---@param src AviUtl2BufferTarget
---@param opts? table
---@return boolean
function B.ntsc_vhs_yiq(target, src, opts) end
---@param target AviUtl2BufferTarget
---@param src AviUtl2BufferTarget
---@param opts? table
---@return boolean
function B.anisotropic_kuwahara(target, src, opts) end
---@param target AviUtl2BufferTarget
---@param src AviUtl2BufferTarget
---@param opts? table
---@return boolean
function B.auto_normal(target, src, opts) end
---@param target AviUtl2BufferTarget
---@param src AviUtl2BufferTarget
---@param opts? table
---@return boolean
function B.relight_25d(target, src, opts) end
---@param target AviUtl2BufferTarget
---@param src AviUtl2BufferTarget
---@param opts? table
---@return boolean
function B.god_rays(target, src, opts) end
---@param target AviUtl2BufferTarget
---@param src AviUtl2BufferTarget
---@param opts? table
---@return boolean
function B.caustics(target, src, opts) end
---@param target AviUtl2BufferTarget
---@param src AviUtl2BufferTarget
---@param normal_cache AviUtl2BufferTarget
---@param opts? table
---@return boolean
function B.ssr_2d(target, src, normal_cache, opts) end
---@param target AviUtl2BufferTarget
---@param src AviUtl2BufferTarget
---@param normal_cache AviUtl2BufferTarget
---@param opts? table
---@return boolean
function B.gtao_25d(target, src, normal_cache, opts) end
---@param target AviUtl2BufferTarget
---@param src AviUtl2BufferTarget
---@param opts? table
---@return boolean
function B.spectral_dispersion(target, src, opts) end
---@param target AviUtl2BufferTarget
---@param src AviUtl2BufferTarget
---@param opts? table
---@return boolean
function B.agx_tonemap(target, src, opts) end
---@param target AviUtl2BufferTarget
---@param src AviUtl2BufferTarget
---@param opts? table
---@return boolean
function B.noise_gen(target, src, opts) end
---@param target AviUtl2BufferTarget
---@param src AviUtl2BufferTarget
---@param opts? table
---@return boolean
function B.curl_turbulence_warp(target, src, opts) end
---@param target AviUtl2BufferTarget
---@param src AviUtl2BufferTarget
---@param opts? table
---@return boolean
function B.dither_bluenoise(target, src, opts) end
---@param target AviUtl2BufferTarget
---@param src AviUtl2BufferTarget
---@param p_pts number[]
---@param q_pts number[]
---@param opts? table
---@return boolean
function B.mls_deform(target, src, p_pts, q_pts, opts) end
---@param target AviUtl2BufferTarget
---@param src AviUtl2BufferTarget
---@param opts? table
---@return boolean
function B.conformal_lens(target, src, opts) end
---@param target AviUtl2BufferTarget
---@param src AviUtl2BufferTarget
---@param height_src AviUtl2BufferTarget
---@param opts? table
---@return boolean
function B.pom_displace(target, src, height_src, opts) end
---@param target AviUtl2BufferTarget
---@param front_src AviUtl2BufferTarget
---@param back_src AviUtl2BufferTarget
---@param opts? table
---@return boolean
function B.page_curl(target, front_src, back_src, opts) end
---@param target AviUtl2BufferTarget
---@param src AviUtl2BufferTarget
---@param flow_src AviUtl2BufferTarget
---@param opts? table
---@return boolean
function B.flow_advect(target, src, flow_src, opts) end
---@param filepath string
---@return Aul2BoxLUT3D?
function B.parse_cube_lut(filepath) end
---@param size? integer
---@param preset? string
---@return Aul2BoxLUT3D
function B.make_procedural_lut(size, preset) end
---@param lut Aul2BoxLUT3D
---@param cache_name? string
---@return string cache_name
function B.upload_lut3d_cache(lut, cache_name) end
---@param target AviUtl2BufferTarget
---@param src AviUtl2BufferTarget
---@param lut_cache string
---@param opts? table
---@return boolean
function B.apply_lut3d(target, src, lut_cache, opts) end
---@param opts? table
---@return boolean
function B.fluid_gpu_step(opts) end
---@param target AviUtl2BufferTarget
---@param state_a AviUtl2BufferTarget
---@param state_b AviUtl2BufferTarget
---@param mask? AviUtl2BufferTarget
---@param opts? table
---@return boolean
function B.gray_scott_step(target, state_a, state_b, mask, opts) end
---@param target AviUtl2BufferTarget
---@param opts? table
---@return boolean
function B.raymarch_3d(target, opts) end
---@param target AviUtl2BufferTarget
---@param opts? table
---@return boolean
function B.sdf_iq2d_prim(target, opts) end
---@param target AviUtl2BufferTarget
---@param opts? table
---@return boolean
function B.sdf_iq2d_csg(target, opts) end
---@param target AviUtl2BufferTarget
---@param src_a AviUtl2BufferTarget
---@param src_b AviUtl2BufferTarget
---@param opts? table
---@return boolean
function B.mixbox_blend_gpu(target, src_a, src_b, opts) end
---@param target AviUtl2BufferTarget
---@param src AviUtl2BufferTarget
---@param guide AviUtl2BufferTarget
---@param opts? table
---@return boolean
function B.guided_filter_gpu(target, src, guide, opts) end
---@param target AviUtl2BufferTarget
---@param front AviUtl2BufferTarget
---@param back AviUtl2BufferTarget
---@param opts? table
---@return boolean
function B.page_curl_lit(target, front, back, opts) end

-- Section 25: Unified 2D Native Core Wrappers (with Graceful Fallbacks)
---@param d string SVG path `d` attribute string
---@param flat_tol? number
---@return table[] subpaths
function B.svg_path_parse(d, flat_tol) end
---@param pts number[]|Aul2BoxVec2[]
---@param width number|number[]
---@param opts? table
---@return number[] verts, integer[] tris
function B.stroke_expand_2d(pts, width, opts) end
---@param re number[]|userdata
---@param im number[]|userdata
---@param w integer
---@param h integer
---@return any ...
function B.fft2d_forward(re, im, w, h) end
---@param re number[]|userdata
---@param im number[]|userdata
---@param w integer
---@param h integer
---@return any ...
function B.fft2d_inverse(re, im, w, h) end
---@param imgA userdata|number[]
---@param imgB userdata|number[]
---@param w integer
---@param h integer
---@return number dx, number dy, number peak
function B.phase_corr_2d(imgA, imgB, w, h) end
---@param src userdata
---@param guide userdata
---@param w integer
---@param h integer
---@param radius? integer
---@param eps? number
---@param subsample? integer
---@return boolean
function B.guided_filter_2d(src, guide, w, h, radius, eps, subsample) end
---@param src userdata
---@param dst userdata
---@param w integer
---@param h integer
---@param low_thresh? number
---@param high_thresh? number
---@param sigma? number
---@return integer edge_count
function B.canny_edges_2d(src, dst, w, h, low_thresh, high_thresh, sigma) end
---@param src userdata
---@param w integer
---@param h integer
---@param max_pts? integer
---@param quality? number
---@param min_dist? number
---@return table[] features
function B.detect_features_2d(src, w, h, max_pts, quality, min_dist) end
---@param src_pts number[]|Aul2BoxVec2[]
---@param dst_pts number[]|Aul2BoxVec2[]
---@param thresh? number
---@param max_iters? integer
---@param seed? integer
---@return Aul2BoxMat3? H, integer inliers
function B.ransac_homography_2d(src_pts, dst_pts, thresh, max_iters, seed) end
---@param src userdata
---@param mask userdata
---@param dst userdata
---@param w integer
---@param h integer
---@param radius? integer
---@param method? string|integer
---@return boolean
function B.inpaint_2d(src, mask, dst, w, h, radius, method) end
---@param mask userdata
---@param dst userdata
---@param w integer
---@param h integer
---@param max_iters? integer
---@return integer remaining_pixels
function B.skeleton_2d(mask, dst, w, h, max_iters) end
---@param src userdata
---@param dst userdata
---@param w integer
---@param h integer
---@param new_w integer
---@param new_h integer
---@return boolean ok, integer out_w, integer out_h
function B.seam_carve_2d(src, dst, w, h, new_w, new_h) end
---@param rx number
---@param ry number
---@param tx number
---@param ty number
---@param l1 number
---@param l2 number
---@param bend_dir? number
---@return number mx, number my, number ex, number ey, number a1, number a2
function B.ik2d_two_bone(rx, ry, tx, ty, l1, l2, bend_dir) end
---@param joints number[][]
---@param target number[]
---@param limits? table
---@param iters? integer
---@param tol? number
---@return number[][]
function B.ik2d_fabrik_limited(joints, target, limits, iters, tol) end
---@param grid integer[]
---@param w integer
---@param h integer
---@param sx integer
---@param sy integer
---@param gx integer
---@param gy integer
---@param allow_diag? boolean
---@return number[][] path
function B.path2d_astar(grid, w, h, sx, sy, gx, gy, allow_diag) end
---@param agents table[]
---@param dt? number
---@param neighbor_dist? number
---@param time_horizon? number
---@return table[] updated_agents
function B.crowd2d_orca_step(agents, dt, neighbor_dist, time_horizon) end
---@param w number
---@param h number
---@param n_pts? integer
---@param seed? integer
---@return number[][] pts
function B.blue_noise_2d(w, h, n_pts, seed) end
---@param w integer
---@param h integer
---@param rules? string|table
---@param seed? integer
---@param max_attempts? integer
---@return integer[] grid
function B.wfc_2d(w, h, rules, seed, max_attempts) end

---Signals 1–4 full, bass, mid, treble. 5–9 beat, kick, snare, hi-hat, onset.
---10–13 downbeat, bar phase, pitch, loudness. 0 disables the link.
---@param o table
---@param band integer
---@param source? integer 0 automatic, 1 project BPM, 2 selected layer
---@param layer? integer
---@param scene_t? number
---@return number level Normalized to 0..1
function B.frame_audio_level(o, band, source, layer, scene_t) end

---Read-only AudioKit snapshot. Optional pitch and note use the current scene mix.
---@param o table
---@param source? integer
---@param layer? integer
---@param scene_t? number
---@param with_pitch? boolean
---@return table? snapshot
function B.media_audio(o, source, layer, scene_t, with_pitch) end

---@return number? beat, number? effective_bpm, integer? audio_layer, number? source_bpm
function B.media_tempo(o, source, layer, scene_t) end

---Scene mix shared by effects in the same render.
function B.frame_audio_block(o, kind, limit, normalize) end

-- Generated by Tools/lua_api.py. Edit the public declarations in Script/aul2box.lua.
function ColorIOModule.close_grade_window() end
function ColorIOModule.dispatch_status(token) end
function ColorIOModule.export_grade_cube(slot, path, ...) end
function ColorIOModule.get_grade_lut_rgba(slot, ...) end
function ColorIOModule.get_grade_slot(slot) end
function ColorIOModule.get_grade_version(slot) end
function ColorIOModule.is_grade_window_visible() end
function ColorIOModule.open_grade_window(...) end
function ColorIOModule.reset_grade_slot(slot) end
function ColorIOModule.set_grade_wheels(slot, ...) end
function ColorIOModule.toggle_grade_window(...) end
function CompKitModule.dispatch_status(token) end
function Aul2BoxCore.classic_filter(data, w, h, op, ...) end
function Aul2BoxCore.palette_quantize(data, w, h, count, ...) end
function Aul2BoxCore.proximity_links(xyz, radius, limit) end
function Aul2BoxCore.vm_bezier_lut(x1, y1, x2, y2, n) end
function Aul2BoxCore.vm_boids_step(px, py, pz, vx, vy, vz, steps, dt, radius, separation, alignment, cohesion, speed, hw, hh, hd) end
function Aul2BoxCore.vm_motion_batch(cols, rows, order, seed, progress, delay, mode, id, x1, y1, x2, y2) end
function Aul2BoxCore.vm_nurbs_arclen(xyzw, degree, segments) end
function Aul2BoxCore.vm_particle_flight(count, seed, width, height, depth, travel, path, columns, sx, sy) end
---@param emitter number[]
---@param forces number[]
---@param jitter number[]
---@param collider? number[]
---@param attractor? number[]
---@param path? number[]
---@return number[]|false
function Aul2BoxCore.vm_particle_integrate(emitter, forces, jitter, collider, attractor, path) end
function Aul2BoxCore.xpbd_get_rigid_poly(handle, id) end
function GfxCoreGPUModule.dispatch_status(token) end
function GfxCoreGPUModule.fluid_frame(id, width, height, paired, multigrid) end
function GfxCoreGPUModule.history_has(key, frame, ...) end
---@param path string Absolute local .ofp or .aulf path
---@return number[] # Success flag followed by visible rows of 32 floats
function GfxCoreGPUModule.lens_preset(path) end
---@param path string Absolute local path to an animation file
---@return string # Numerical transforms or an empty string on rejection
function GfxCoreGPUModule.particle_animation(path) end
function GfxCoreGPUModule.prepare_builtin(kind, a, b, ...) end
function GfxCoreGPUModule.prepare_history_fetch(key, frame) end
function GfxCoreGPUModule.prepare_history_push(key, frame, ...) end
function GfxCoreGPUModule.prepare_param_cache_fetch(shader_hash, input_hash, ...) end
function GfxCoreGPUModule.prepare_param_cache_store(shader_hash, input_hash, ...) end
function GfxCoreGPUModule.prepare_shader(name, target, sources, constants, sampler, x, y, z) end
function Mesh3DModule.capture_view(view) end
function Mesh3DModule.dispatch_status(token) end
function Mesh3DModule.get_depth_camera(scene_id, origin_frame, rendering_id, reference) end
function Mesh3DModule.get_scene_light(layer, scene_id, origin_frame, rendering_id, reference) end
function Mesh3DModule.publish_scene_light(slot, ...) end
function Mesh3DModule.render_light_3d(dst, w, h, ...) end
function ParticleFXModule.dispatch_status(token) end
function PerfOptModule.dispatch_status(token) end
function SmartFXModule.dispatch_status(token) end
function TextVecModule.dispatch_status(token) end
function TextVecModule.render_stroke_units(dst, w, h, ...) end
function TextVecModule.split_text_strokes(text, ...) end
function B.bind(host) end
function B.capture_framebuffer(o,w,h) end
function B.external_map(o, source, map) end
function B.load_material(o, source) end
function B.motion_ease(obj, t, mode, id, slot, x1, y1, x2, y2) end
function B.motion_remaining(obj, t, duration, mode, id, slot, x1, y1, x2, y2) end
function B.motion_slot(t, slot, obj) end
function B.motion_time(obj, mode, id, slot, x1, y1, x2, y2) end
function B.publish_ease(obj, slot, x1, y1, x2, y2) end
function B.read_audio_block(reader, kind, limit, source, normalize_pcm) end
function B.ring_spectrum(obj, cfg) end
function B.unbind(host) end

---@class Aul2BoxCommon
B.common = {}
B.common.clamp = B.clamp
B.common.saturate = B.saturate
B.common.lerp = B.lerp
B.common.rand01 = B.rand01
B.common.motion_time = B.motion_time
B.common.motion_ease = B.motion_ease
B.common.ease = B.ease
B.common.centripetal_catmull_rom = B.centripetal_catmull_rom
B.common.hex_to_rgb = B.hex_to_rgb
B.common.rgb_to_hex = B.rgb_to_hex
B.common.oklab_lerp = B.oklab_lerp
B.common.rgb_to_oklab = B.rgb_to_oklab
B.common.earcut = B.earcut
B.common.clip_polygon_halfplane = B.clip_polygon_halfplane
B.common.quat_from_euler_zyx_deg = B.quat_from_euler_zyx_deg
B.common.quat_rotate = B.quat_rotate
B.common.external_map = B.external_map
B.common.dual_kawase_bloom = B.dual_kawase_bloom
B.common.gpu_dispatch = B.gpu_dispatch
B.common.capture_framebuffer = B.capture_framebuffer
B.common.read_audio_block = B.read_audio_block
B.common.ring_spectrum = B.ring_spectrum
B.common.dynamics2_new = B.dynamics2_new
B.common.dynamics2_step = B.dynamics2_step

---@class Aul2BoxGaussianOptions
---@field radius? number Standard deviation in pixels, default 12
---@field radius_x? number
---@field radius_y? number
---@field passes? integer 1 to 3, default 2
---@field linear? boolean
---@field obj? table

---@class Aul2BoxMotionOptions
---@field angle? number Degrees
---@field length? number Pixels
---@field samples? integer 4 to 64
---@field protect? number 0 to 1
---@field bias? number -1 to 1
---@field linear? boolean
---@field obj? table

---@class Aul2BoxVortexOptions
---@field strength? number Degrees, default 180
---@field radius? number Percentage of half the image height
---@field x? number Pixel offset from center
---@field y? number Pixel offset from center
---@field falloff? number 0.2 to 6
---@field obj? table

---@class Aul2BoxAPI
B.api = {}

---@overload fun(action: "has", name: any): any
---@overload fun(action: "list", refresh: any): any
---@overload fun(action: "capabilities", module: string): any
---@overload fun(action: "status", module: string, token: integer): any
---@overload fun(action: "clear", module: string): any
---@overload fun(action: "check", module: string, token: integer, submitted: boolean): any
---@param action "has"|"list"|"capabilities"|"status"|"clear"|"check"
function B.api.module(action, ...) end

---@overload fun(action: "image", path: string, dest?: string, host?: table): string|nil, number|string|nil, number|nil
---@overload fun(action: "layer", layer: integer, dest?: string, host?: table): string|nil, number|string|nil, number|nil
---@overload fun(action: "cache", name: string, dest?: string, host?: table): string|nil, number|string|nil, number|nil
---@overload fun(action: "framebuffer", o: any, w: any, h: any): any
---@overload fun(action: "open", image_path: string, dst_rgba?: userdata, dst_w?: integer, dst_h?: integer): any
---@overload fun(action: "save", rgba: userdata, w: integer, h: integer, png_path: string): any
---@overload fun(action: "directory", dir_path: string, extension?: string): any
---@param action "image"|"layer"|"cache"|"framebuffer"|"open"|"save"|"directory"
function B.api.source(action, ...) end

---@overload fun(action: "gaussian", options?: Aul2BoxGaussianOptions): boolean|nil, string|nil
---@overload fun(action: "motion", options?: Aul2BoxMotionOptions): boolean|nil, string|nil
---@overload fun(action: "bokeh", options?: table): any
---@overload fun(action: "shake", options?: table): any
---@overload fun(action: "prepare", ...: any): any
---@param action "gaussian"|"motion"|"bokeh"|"shake"|"prepare"
function B.api.blur(action, ...) end

---@overload fun(action: "vortex", options?: Aul2BoxVortexOptions): boolean|nil, string|nil
---@overload fun(action: "lens", options?: table): any
---@overload fun(action: "mobius", options?: table): any
---@overload fun(action: "poincare", options?: table): any
---@overload fun(action: "turbulence", options?: table): any
---@overload fun(action: "ewa", src_rgba: userdata, dst_rgba: userdata, sw: integer, sh: integer, dw: integer, dh: integer, H9: number[]): any
---@overload fun(action: "mls", src_rgba: userdata, dst_rgba: userdata, w: integer, h: integer, p_handles: number[], q_handles: number[], mode?: integer, alpha?: number): any
---@overload fun(action: "page_curl", target: any, front_src: any, back_src: any, opts: any): any
---@overload fun(action: "displace", target: any, src: any, height_src: any, opts: any): any
---@param action "vortex"|"lens"|"mobius"|"poincare"|"turbulence"|"ewa"|"mls"|"page_curl"|"displace"
function B.api.warp(action, ...) end

---@overload fun(action: "laplacian", target: any, src_a: any, src_b: any, opts: any): any
---@overload fun(action: "pigment", target: any, src_a: any, src_b: any, opts: any): any
---@overload fun(action: "poisson", src_data: any, dst_data: any, mask_data: any, w: any, h: any, screen_alpha: any): any
---@overload fun(action: "poisson_pixels", src_rgba: userdata, dst_rgba: userdata, mask_rgba: userdata, w: integer, h: integer, screen_alpha?: number): any
---@overload fun(action: "prepare_laplacian", ...: any): any
---@overload fun(action: "prepare_roto", ...: any): any
---@overload fun(action: "prepare_key", ...: any): any
---@overload fun(action: "prepare_denoise", ...: any): any
---@overload fun(action: "prepare_depth", ...: any): any
---@overload fun(action: "prepare_flares", ...: any): any
---@param action "laplacian"|"pigment"|"poisson"|"poisson_pixels"|"prepare_laplacian"|"prepare_roto"|"prepare_key"|"prepare_denoise"|"prepare_depth"|"prepare_flares"
function B.api.composite(action, ...) end

---@overload fun(action: "from_hex", col: any): any
---@overload fun(action: "to_hex", r: any, g: any, b: any): any
---@overload fun(action: "mix", r1: any, g1: any, b1: any, r2: any, g2: any, b2: any, t: any): any
---@overload fun(action: "delta", L1: any, a1: any, b1: any, L2: any, a2: any, b2: any): any
---@overload fun(action: "kelvin", kelvin: any): any
---@overload fun(action: "lab", r: any, g: any, b: any): any
---@overload fun(action: "lch", r: any, g: any, b: any): any
---@overload fun(action: "srgb_to_linear", r: number, g: number, b: number): any
---@overload fun(action: "linear_to_srgb", r: number, g: number, b: number): any
---@overload fun(action: "rgb_to_oklab", r: number, g: number, b: number): any
---@overload fun(action: "oklab_to_rgb", L: number, a: number, b_ok: number): any
---@overload fun(action: "rgb_to_oklch", r: number, g: number, b: number): any
---@overload fun(action: "oklch_to_rgb", L: number, C: number, h: number): any
---@overload fun(action: "rgb_to_jzazbz", r: number, g: number, b: number, ref_nits?: number): any
---@overload fun(action: "jzazbz_to_rgb", Jz: number, az: number, bz: number, ref_nits?: number): any
---@overload fun(action: "ciede2000", L1: number, a1: number, b1: number, L2: number, a2: number, b2: number): any
---@overload fun(action: "transfer", src_rgba: userdata, sw: integer, sh: integer, ref_rgba: userdata, rw: integer, rh: integer, iters?: integer): any
---@param action "from_hex"|"to_hex"|"mix"|"delta"|"kelvin"|"lab"|"lch"|"srgb_to_linear"|"linear_to_srgb"|"rgb_to_oklab"|"oklab_to_rgb"|"rgb_to_oklch"|"oklch_to_rgb"|"rgb_to_jzazbz"|"jzazbz_to_rgb"|"ciede2000"|"transfer"
function B.api.color(action, ...) end

---@overload fun(action: "texture", options?: table): any
---@overload fun(action: "simplex2", x: any, y: any, seed: any): any
---@overload fun(action: "simplex3", x: any, y: any, z: any, seed: any): any
---@overload fun(action: "curl2", x: any, y: any): any
---@overload fun(action: "curl3", x: any, y: any, z: any): any
---@overload fun(action: "fbm", x: any, y: any, z: any, octaves: any, lacunarity: any, gain: any): any
---@overload fun(action: "ridged2", x: any, y: any, octaves: any, lacunarity: any, gain: any): any
---@overload fun(action: "ridged3", x: any, y: any, z: any, octaves: any, lacunarity: any, gain: any): any
---@overload fun(action: "worley", x: any, y: any, jitter: any): any
---@overload fun(action: "blue_noise_2d", size?: integer, seed?: integer): any
---@overload fun(action: "curl_noise_2d", x: number, y: number, seed?: integer, edt_handle?: number, blend_dist?: number): any
---@overload fun(action: "curl_noise_3d", x: number, y: number, z: number, seed?: integer, freq?: number): any
---@overload fun(action: "curl_noise_3d_batch", xs: number[], ys: number[], zs: number[], seed?: integer, freq?: number, amp?: number): any
---@overload fun(action: "gabor_noise", x: number, y: number, freq?: number, angle?: number, bandwidth?: number, seed?: integer): any
---@overload fun(action: "perlin_worley", x: number, y: number, seed?: integer): any
---@overload fun(action: "phasor_noise", x: number, y: number, freq?: number, angle?: number, bandwidth?: number, seed?: integer): any
---@overload fun(action: "simplex2s_2d", x: number, y: number, seed?: integer): any
---@overload fun(action: "simplex2s_2d_batch", xs: number[], ys: number[], seed?: integer): any
---@overload fun(action: "simplex2s_3d", x: number, y: number, z: number, seed?: integer): any
---@overload fun(action: "simplex2s_3d_batch", xs: number[], ys: number[], zs: number[], seed?: integer): any
---@overload fun(action: "simplex2s_4d", x: number, y: number, z: number, w: number, seed?: integer): any
---@overload fun(action: "turb_jordan", x: number, y: number, octaves?: integer, lacunarity?: number, gain?: number, warp?: number, seed?: integer): any
---@overload fun(action: "turb_swiss", x: number, y: number, octaves?: integer, lacunarity?: number, gain?: number, warp?: number, seed?: integer): any
---@overload fun(action: "worley_smin", x: number, y: number, smooth_k?: number, seed?: integer): any
---@param action "texture"|"simplex2"|"simplex3"|"curl2"|"curl3"|"fbm"|"ridged2"|"ridged3"|"worley"|"blue_noise_2d"|"curl_noise_2d"|"curl_noise_3d"|"curl_noise_3d_batch"|"gabor_noise"|"perlin_worley"|"phasor_noise"|"simplex2s_2d"|"simplex2s_2d_batch"|"simplex2s_3d"|"simplex2s_3d_batch"|"simplex2s_4d"|"turb_jordan"|"turb_swiss"|"worley_smin"
function B.api.noise(action, ...) end

---@overload fun(action: "ease", obj: any, t: any, mode: any, id: any, slot: any, x1: any, y1: any, x2: any, y2: any): any
---@overload fun(action: "preset", id: any, t: any, b: any, c: any, d: any, s: any, a: any, p: any, table_mode: any): any
---@overload fun(action: "bezier", t: any, x1: any, y1: any, x2: any, y2: any): any
---@overload fun(action: "time", obj: any, mode: any, id: any, slot: any, x1: any, y1: any, x2: any, y2: any): any
---@overload fun(action: "remaining", obj: any, t: any, duration: any, mode: any, id: any, slot: any, x1: any, y1: any, x2: any, y2: any): any
---@overload fun(action: "publish", obj: any, slot: any, x1: any, y1: any, x2: any, y2: any): any
---@overload fun(action: "slot", t: any, slot: any, obj: any): any
---@overload fun(action: "delay", obj: any, cfg: any): any
---@overload fun(action: "cubic_bezier", t: number, x1: number, y1: number, x2: number, y2: number): any
---@overload fun(action: "bezier_lut", x1: any, y1: any, x2: any, y2: any, n: any): any
---@overload fun(action: "batch", cols: any, rows: any, order: any, seed: any, progress: any, delay: any, mode: any, id: any, x1: any, y1: any, x2: any, y2: any): any
---@param action "ease"|"preset"|"bezier"|"time"|"remaining"|"publish"|"slot"|"delay"|"cubic_bezier"|"bezier_lut"|"batch"
function B.api.motion(action, ...) end

---@overload fun(action: "register", kind: any, id: any, callback: any): any
---@overload fun(action: "plexus", opacity: any): any
---@overload fun(action: "animation", path: string): string|nil
---@overload fun(action: "links", xyz: any, radius: any, limit: any): any
---@overload fun(action: "flight", count: any, seed: any, width: any, height: any, depth: any, travel: any, path: any, columns: any, sx: any, sy: any): any
---@overload fun(action: "boids_batch", px: any, py: any, pz: any, vx: any, vy: any, vz: any, steps: any, dt: any, radius: any, separation: any, alignment: any, cohesion: any, speed: any, hw: any, hh: any, hd: any): any
---@overload fun(action: "integrate", emitter: number[], forces: number[], jitter: number[], collider?: number[], attractor?: number[], path?: number[]): number[]|false
---@overload fun(action: "create", capacity?: integer, seed?: integer): any
---@overload fun(action: "emit", h: number, count: integer, shape?: "sphere"|"box"|"ring"|"cone"|string, cx?: number, cy?: number, cz?: number, radius?: number, speed?: number, life?: number): any
---@overload fun(action: "field", h: number, kind: "curl"|"gravity"|"vortex"|"attractor"|"drag"|string, p1?: number, p2?: number, p3?: number, p4?: number, p5?: number): any
---@overload fun(action: "clear_fields", h: number): any
---@overload fun(action: "collider", h: number, edt_handle: number, restitution?: number, friction?: number): any
---@overload fun(action: "step", h: number, target_frame: integer, fps?: number, substeps?: integer): any
---@overload fun(action: "boids", h: number, r_sep?: number, r_align?: number, dt?: number): any
---@overload fun(action: "sph", h: number, smoothing_r?: number, rest_density?: number, stiffness?: number, dt?: number): any
---@overload fun(action: "ribbons", h: number, max_trails?: integer, width?: number): any
---@overload fun(action: "sort", h: number, cam_x: number, cam_y: number, cam_z: number, fwd_x: number, fwd_y: number, fwd_z: number, back_to_front?: boolean): any
---@overload fun(action: "stats", h: number): any
---@overload fun(action: "hash", h: number): any
---@overload fun(action: "render", h: number, out_rgba: userdata, w: integer, h_img: integer, cam_x?: number, cam_y?: number, cam_z?: number, tgt_x?: number, tgt_y?: number, tgt_z?: number, fov_deg?: number, sprite_scale?: number, blend_mode?: integer): any
---@overload fun(action: "prepare", ...: any): any
---@overload fun(action: "prepare_clouds", ...: any): any
---@overload fun(action: "prepare_fire_smoke", ...: any): any
---@param action "register"|"plexus"|"animation"|"links"|"flight"|"boids_batch"|"integrate"|"create"|"emit"|"field"|"clear_fields"|"collider"|"step"|"boids"|"sph"|"ribbons"|"sort"|"stats"|"hash"|"render"|"prepare"|"prepare_clouds"|"prepare_fire_smoke"
function B.api.particle(action, ...) end

---@overload fun(action: "create", scale?: number): any
---@overload fun(action: "body", h: number, body_id?: integer, body_type?: integer, shape?: integer, x?: number, y?: number, w_or_r?: number, h_or_len?: number, angle_deg?: number, vx?: number, vy?: number, omega_deg?: number, ...: any): any
---@overload fun(action: "plane", h: number, nx_or_side: number|string, ny_or_pos: number, dist_or_restit?: number, restitution?: number, friction?: number): any
---@overload fun(action: "joint", h: number, body_a: integer, body_b: integer, kind: string|integer, ax: number, ay: number, bx: number, by: number, stiffness?: number, damping?: number): any
---@overload fun(action: "step", h: number, target_frame: integer, fps?: number, substeps?: integer): any
---@overload fun(action: "bodies", h: number): any
---@overload fun(action: "raycast", h: number, ox: number, oy: number, dx: number, dy: number, max_dist?: number): any
---@overload fun(action: "destroy", h: number): any
---@param action "create"|"body"|"plane"|"joint"|"step"|"bodies"|"raycast"|"destroy"
function B.api.physics(action, ...) end

---@overload fun(action: "create", width: integer, height: integer, bg_r?: number, bg_g?: number, bg_b?: number, bg_a?: number): any
---@overload fun(action: "light", scene: number, kind: integer, px: number, py: number, pz: number, cr: number, cg: number, cb: number, range?: number, cast_shadow?: boolean, dx?: number, dy?: number, dz?: number): any
---@overload fun(action: "mesh", scene: number, verts: number[], indices: integer[]): any
---@overload fun(action: "primitive", scene: number, kind: "sphere"|"box"|"torus"|"plane"|"cylinder"|string, p1?: number, p2?: number, seg_u?: integer, seg_v?: integer, tx?: number, ty?: number, tz?: number): any
---@overload fun(action: "camera", scene: number, eye_x: number, eye_y: number, eye_z: number, tgt_x: number, tgt_y: number, tgt_z: number, fov_deg?: number, near_z?: number, far_z?: number): any
---@overload fun(action: "render", scene: number, out_rgba: userdata, w?: integer, h?: integer, tonemap?: integer, exposure_ev?: number, ssao_str?: number, shadow_soft?: number): any
---@overload fun(action: "camera_view", o: any, req: any): any
---@overload fun(action: "draw", o: any, verts: any, idx: any, req: any, groups: any): any
---@overload fun(action: "host_view", o: any, mode: any): any
---@param action "create"|"light"|"mesh"|"primitive"|"camera"|"render"|"camera_view"|"draw"|"host_view"
function B.api.scene(action, ...) end

---@overload fun(action: "set", scene: number, mesh_idx: integer, r: number, g: number, b: number, metallic?: number, roughness?: number, anisotropy?: number, clearcoat?: number, emissive_r?: number, emissive_g?: number, emissive_b?: number): any
---@overload fun(action: "bake", env_rgba: userdata, w: integer, h: integer): any
---@overload fun(action: "ibl", scene: number, sh27: number[]): any
---@overload fun(action: "brdf", nx: any, ny: any, nz: any, vx: any, vy: any, vz: any, lx: any, ly: any, lz: any, rough: any, metallic: any, f0r: any, f0g: any, f0b: any): any
---@param action "set"|"bake"|"ibl"|"brdf"
function B.api.material(action, ...) end

---@overload fun(action: "read", reader: any, kind: any, limit: any, source: any, normalize_pcm: any): any
---@overload fun(action: "normalize", buf: any, count: any): any
---@overload fun(action: "ring", obj: any, cfg: any): any
---@overload fun(action: "level", o: any, band: any, source: any, layer: any, scene_t: any): any
---@overload fun(action: "media", o: any, source: any, layer: any, scene_t: any, with_pitch: any): any
---@overload fun(action: "tempo", o: any, source: any, layer: any, scene_t: any): any
---@overload fun(action: "block", o: any, kind: any, limit: any, normalize: any): any
---@overload fun(action: "analyze", mir_h: number, pcm: number[], sample_rate?: number, dt?: number): any
---@overload fun(action: "fft", pcm: number[], window_type?: integer): any
---@overload fun(action: "cqt", mir_h: number, pcm: number[], sample_rate?: number): any
---@overload fun(action: "create", sample_rate?: number): any
---@overload fun(action: "beats", wav_path: string, fps?: number, track?: integer, summary?: integer): any
---@overload fun(action: "sample", path: string, position_sec: number, track?: integer, speed_ratio?: number): any
---@overload fun(action: "band", pcm: number[], rate: integer, band: integer, count?: integer, mode?: integer): any
---@overload fun(action: "bus", ...: any): any
---@overload fun(action: "lufs", pcm: number[], sample_rate: integer, right?: number[]): any
---@overload fun(action: "register", path: string, layer?: integer, frame?: integer, length?: integer): any
---@param action "read"|"normalize"|"ring"|"level"|"media"|"tempo"|"block"|"analyze"|"fft"|"cqt"|"create"|"beats"|"sample"|"band"|"bus"|"lufs"|"register"
function B.api.audio(action, ...) end

---@overload fun(action: "bloom", options?: table): any
---@overload fun(action: "jimenez", options?: table): any
---@overload fun(action: "halation", options?: table): any
---@overload fun(action: "bevel", options?: table): any
---@overload fun(action: "plasma", options?: table): any
---@overload fun(action: "shadow", options?: table): any
---@overload fun(action: "glint", options?: table): any
---@overload fun(action: "normal", options?: table): any
---@overload fun(action: "relight", options?: table): any
---@overload fun(action: "rays", options?: table): any
---@overload fun(action: "caustics", options?: table): any
---@overload fun(action: "dispersion", options?: table): any
---@overload fun(action: "radiance", options?: table): any
---@overload fun(action: "ssr", target: any, src: any, normal_cache: any, opts: any): any
---@overload fun(action: "ao", target: any, src: any, normal_cache: any, opts: any): any
---@param action "bloom"|"jimenez"|"halation"|"bevel"|"plasma"|"shadow"|"glint"|"normal"|"relight"|"rays"|"caustics"|"dispersion"|"radiance"|"ssr"|"ao"
function B.api.light(action, ...) end

---@overload fun(action: "sharpen", options?: table): any
---@overload fun(action: "vhs", options?: table): any
---@overload fun(action: "kuwahara", options?: table): any
---@overload fun(action: "classic", data: any, w: any, h: any, op: any, ...: any): any
---@overload fun(action: "guided", src_rgba: userdata, guide_rgba: userdata, w: integer, h: integer, radius?: integer, eps?: number, dst_rgba?: userdata): any
---@overload fun(action: "inpaint", rgba: userdata, mask_rgba: userdata, w: integer, h: integer, radius?: integer): any
---@overload fun(action: "sort", rgba: userdata, w: integer, h: integer, key_mode?: integer, angle_deg?: number, low_thresh?: number, high_thresh?: number, reverse?: boolean): any
---@overload fun(action: "resize", src_rgba: userdata, dst_rgba: userdata, sw: integer, sh: integer, dw: integer, dh: integer): any
---@overload fun(action: "resize_into", src_rgba: userdata, sw: integer, sh: integer, dst_rgba: userdata, dw: integer, dh: integer, filter?: integer): any
---@overload fun(action: "seam", src_rgba: userdata, w: integer, h: integer, new_w: integer, new_h: integer, dst_rgba?: userdata): any
---@param action "sharpen"|"vhs"|"kuwahara"|"classic"|"guided"|"inpaint"|"sort"|"resize"|"resize_into"|"seam"
function B.api.filter(action, ...) end

---@overload fun(action: "aces", r: number, g: number, b: number): any
---@overload fun(action: "agx", r: number, g: number, b: number, exposure_ev?: number, punchy?: boolean): any
---@overload fun(action: "neutral", r: number, g: number, b: number): any
---@overload fun(action: "batch", rgba: userdata, w: integer, h: integer, exposure_ev?: number, punchy?: number): any
---@overload fun(action: "texture", options?: table): any
---@overload fun(action: "prepare", ...: any): any
---@overload fun(action: "open_grade", ...: any): any
---@overload fun(action: "close_grade"): any
---@overload fun(action: "toggle_grade", ...: any): any
---@overload fun(action: "grade_visible"): any
---@overload fun(action: "grade_slot", slot: any): any
---@overload fun(action: "grade_version", slot: any): any
---@overload fun(action: "grade_lut", slot: any, ...: any): any
---@overload fun(action: "grade_wheels", slot: any, ...: any): any
---@overload fun(action: "reset_grade", slot: any): any
---@overload fun(action: "export_grade", slot: any, path: any, ...: any): any
---@param action "aces"|"agx"|"neutral"|"batch"|"texture"|"prepare"|"open_grade"|"close_grade"|"toggle_grade"|"grade_visible"|"grade_slot"|"grade_version"|"grade_lut"|"grade_wheels"|"reset_grade"|"export_grade"
function B.api.tone(action, ...) end

---@overload fun(action: "cluster", rgba: userdata, w: integer, h: integer, k?: integer, iters?: integer, quantize_inplace?: boolean): any
---@overload fun(action: "quantize", data: any, w: any, h: any, count: any, ...: any): any
---@overload fun(action: "dither", rgba: userdata, w: integer, h: integer, levels?: integer): any
---@overload fun(action: "blue", options?: table): any
---@overload fun(action: "stbn", options?: table): any
---@param action "cluster"|"quantize"|"dither"|"blue"|"stbn"
function B.api.palette(action, ...) end

---@overload fun(action: "create", size?: integer): any
---@overload fun(action: "load", source: string, is_text?: boolean): any
---@overload fun(action: "eval", h: number, r: number, g: number, b: number): any
---@overload fun(action: "export", h: number, dst_rgba: userdata, w?: integer, h_img?: integer): any
---@overload fun(action: "fill", dst_rgba: userdata, w: integer, h: integer, size: integer, rgb_data: number[]): any
---@overload fun(action: "apply", h: number, rgba: userdata, w: integer, h_img: integer, strength?: number): any
---@overload fun(action: "parse", filepath: any): any
---@overload fun(action: "make", size: any, preset: any): any
---@overload fun(action: "upload", lut: any, cache_name: any): any
---@overload fun(action: "render", target: any, src: any, lut_cache: any, opts: any): any
---@overload fun(action: "prepare", ...: any): any
---@overload fun(action: "set", slot: integer, size: integer, rgb_data: number[]): any
---@param action "create"|"load"|"eval"|"export"|"fill"|"apply"|"parse"|"make"|"upload"|"render"|"prepare"|"set"
function B.api.lut(action, ...) end

---@overload fun(action: "stats"): any
---@overload fun(action: "preferences"): any
---@overload fun(action: "exr_layers", exr_path: string): any
---@overload fun(action: "prepare", ...: any): any
---@overload fun(action: "exr_select", layer_name: string): any
---@param action "stats"|"preferences"|"exr_layers"|"prepare"|"exr_select"
function B.api.scope(action, ...) end

---@overload fun(action: "edges", src_rgba: userdata, w: integer, h: integer, low_thresh?: number, high_thresh?: number, dst_rgba?: userdata): any
---@overload fun(action: "components", rgba: userdata, w: integer, h: integer, alpha_thresh?: integer, connectivity?: 4|8): any
---@overload fun(action: "distance", rgba: userdata, w: integer, h: integer, alpha_thresh?: integer): any
---@overload fun(action: "features", src_rgba: userdata, w: integer, h: integer, max_pts?: integer, quality?: number, min_dist?: number): any
---@overload fun(action: "skeleton", rgba: userdata, w: integer, h: integer, thresh?: number, output?: userdata|boolean): any
---@overload fun(action: "persistence", rgba: userdata, w: integer, h: integer, min_persistence?: number): any
---@param action "edges"|"components"|"distance"|"features"|"skeleton"|"persistence"
function B.api.analysis(action, ...) end

---@overload fun(action: "compute", img_a: userdata, img_b: userdata, w: integer, h: integer, patch_size?: integer): any
---@overload fun(action: "sample", flow_h: number, x: number, y: number): any
---@overload fun(action: "stats", flow_h: number): any
---@overload fun(action: "warp", flow_h: number, src_rgba: userdata, dst_rgba: userdata, w?: integer, h?: integer, scale?: number): any
---@overload fun(action: "prepare_retime", ...: any): any
---@overload fun(action: "prepare_blur", ...: any): any
---@overload fun(action: "prepare_uv", ...: any): any
---@param action "compute"|"sample"|"stats"|"warp"|"prepare_retime"|"prepare_blur"|"prepare_uv"
function B.api.flow(action, ...) end

---@overload fun(action: "homography", src_xy: number[], dst_xy: number[]): any
---@overload fun(action: "ransac", src_xy: number[], dst_xy: number[], thresh?: number, max_iters?: integer, affine_only?: boolean): any
---@overload fun(action: "align", src_xyz: number[], dst_xyz: number[], allow_scale?: boolean): any
---@overload fun(action: "phase", img_a: userdata|number[], img_b: userdata|number[], w: integer, h: integer): any
---@overload fun(action: "prepare", ...: any): any
---@overload fun(action: "prepare_stabilizer", ...: any): any
---@overload fun(action: "project", H: any, x: any, y: any): any
---@param action "homography"|"ransac"|"align"|"phase"|"prepare"|"prepare_stabilizer"|"project"
function B.api.tracking(action, ...) end

---@overload fun(action: "dual_quat", dq1: number[], dq2: number[], t: number): any
---@overload fun(action: "pga", m1: number[], m2: number[], t: number): any
---@overload fun(action: "batch", motor8: number[], flat_xyz: number[]): any
---@overload fun(action: "slerp", x1: number, y1: number, z1: number, w1: number, x2: number, y2: number, z2: number, w2: number, t: number): any
---@overload fun(action: "squad", q16: number[], t: number): any
---@overload fun(action: "quat", w: any, x: any, y: any, z: any): any
---@overload fun(action: "euler", rx_deg: any, ry_deg: any, rz_deg: any): any
---@overload fun(action: "rotate", w: any, qx: any, qy: any, qz: any, vx: any, vy: any, vz: any): any
---@param action "dual_quat"|"pga"|"batch"|"slerp"|"squad"|"quat"|"euler"|"rotate"
function B.api.transform(action, ...) end

---@overload fun(action: "catmull", p0: any, p1: any, p2: any, p3: any, u: any, alpha: any): any
---@overload fun(action: "bezier", u: any, p0: any, p1: any, p2: any, p3: any): any
---@overload fun(action: "derivative", u: any, p0: any, p1: any, p2: any, p3: any): any
---@overload fun(action: "length", speed_fn: any, u0: any, u1: any): any
---@overload fun(action: "table", curve_fn: any, segments: any): any
---@overload fun(action: "sample", tbl: any, s_norm: any): any
---@overload fun(action: "hobby", pts: any, closed: any, tension: any): any
---@overload fun(action: "create", flat_xyz: number[], closed?: integer, t0x?: number, t0y?: number, t0z?: number): any
---@overload fun(action: "distance", spline_h: number, s_norm: number): any
---@overload fun(action: "nurbs_arclen", xyzw: any, degree: any, segments: any): any
---@param action "catmull"|"bezier"|"derivative"|"length"|"table"|"sample"|"hobby"|"create"|"distance"|"nurbs_arclen"
function B.api.curve(action, ...) end

---@overload fun(action: "triangulate", coords: any, hole_indices: any, dim: any): any
---@overload fun(action: "clip", poly: any, ax: any, ay: any, bx: any, by: any): any
---@overload fun(action: "moments", poly: any): any
---@overload fun(action: "geom_earcut", flat_xy: number[]): any
---@overload fun(action: "earcut_triangulate", flat_xy: number[], hole_indices?: integer[]): any
---@overload fun(action: "cdt", outer_xy: number[], holes?: table, constraints?: number[]): any
---@overload fun(action: "boolean", poly_a: number[], poly_b: number[], op: integer, fill_rule?: integer): any
---@overload fun(action: "voronoi", sites_xy: number[], bounds_xy: number[], lloyd_iters?: integer): any
---@overload fun(action: "hull", flat_xy: number[]): any
---@overload fun(action: "offset", poly: number[], dist: number, join_type?: string|integer, miter_limit?: number, arc_tol?: number): any
---@overload fun(action: "simplify", flat_xy: number[], eps: number, closed?: boolean): any
---@overload fun(action: "inset", flat_xy: number[], dist: number): any
---@overload fun(action: "orient2d", ax: number, ay: number, bx: number, by: number, cx: number, cy: number): any
---@overload fun(action: "incircle", ax: number, ay: number, bx: number, by: number, cx: number, cy: number, dx: number, dy: number): any
---@overload fun(action: "winding_2d", px: number, py: number, flat_xy: number[], closed?: boolean): any
---@overload fun(action: "winding_3d", px: number, py: number, pz: number, flat_xyz: number[], indices: integer[]): any
---@param action "triangulate"|"clip"|"moments"|"geom_earcut"|"earcut_triangulate"|"cdt"|"boolean"|"voronoi"|"hull"|"offset"|"simplify"|"inset"|"orient2d"|"incircle"|"winding_2d"|"winding_3d"
function B.api.polygon(action, ...) end

---@overload fun(action: "morph", rgba: userdata, w: integer, h: integer, rx: integer, ry?: integer, op?: integer, shape?: integer): any
---@overload fun(action: "hilbert", a_xyz: number[], b_xyz: number[]): any
---@overload fun(action: "match", poly_a: number[], poly_b: number[], n_samples?: integer): any
---@overload fun(action: "contour", field: number[], w: integer, h: integer, iso?: number): any
---@overload fun(action: "svg", d_str: string, flat_tol?: number): any
---@overload fun(action: "stroke", pts_xy: number[], width: number|number[], closed?: boolean, cap?: integer, join?: integer, miter_limit?: number): any
---@overload fun(action: "split", w: any, h: any, kind: any, nx: any, ny: any, seed: any, options: any): any
---@overload fun(action: "tiles", o: any, w: any, h: any, count: any, transform: any, rows: any): any
---@overload fun(action: "objects", o: any, kind: any, nx: any, ny: any, seed: any, spacing: any, options: any): any
---@overload fun(action: "prepare", ...: any): any
---@overload fun(action: "prepare_svg", ...: any): any
---@overload fun(action: "info", path: string): any
---@param action "morph"|"hilbert"|"match"|"contour"|"svg"|"stroke"|"split"|"tiles"|"objects"|"prepare"|"prepare_svg"|"info"
function B.api.shape(action, ...) end

---@overload fun(action: "msdf", font_name: string, codepoint: integer, out_rgba: userdata, w?: integer, h?: integer, px_range?: number): any
---@overload fun(action: "outline", font_name: string, codepoint: integer, size?: number, flatness?: number): any
---@overload fun(action: "glyph", char_or_cp: string|integer, font_name?: string, size?: integer, bold?: boolean, italic?: boolean, flatness?: number): any
---@overload fun(action: "prepare", ...: any): any
---@overload fun(action: "render_strokes", dst: any, w: any, h: any, ...: any): any
---@overload fun(action: "split_strokes", text: any, ...: any): any
---@overload fun(action: "animate", obj: any, cfg: any): any
---@overload fun(action: "glitch", obj: any, cfg: any): any
---@overload fun(action: "beat", obj: any, cfg: any): any
---@param action "msdf"|"outline"|"glyph"|"prepare"|"render_strokes"|"split_strokes"|"animate"|"glitch"|"beat"
function B.api.text(action, ...) end

---@overload fun(action: "load", scene: number, source: string, is_text?: boolean): any
---@overload fun(action: "skin", verts: number[], bone_ids: integer[], bone_weights: number[], dual_quats: number[]): any
---@overload fun(action: "extrude", rgba: userdata, w: integer, h: integer, thickness?: number, alpha_thresh?: number, mode?: integer, zoom_percent?: number, epsilon?: number, crease_degrees?: number, cam_x?: number, cam_y?: number, cam_z?: number): any
---@overload fun(action: "bevel", flat_xy: number[], depth?: number, bevel?: number): any
---@overload fun(action: "subdivide", verts: number[], indices: integer[], iterations?: integer): any
---@overload fun(action: "geodesic", mask_rgba: userdata, seed_x: integer, seed_y: integer, w: integer, h: integer, output: userdata, raw_float?: boolean): any
---@overload fun(action: "frames", flat_xyz: number[], up_x?: number, up_y?: number, up_z?: number): any
---@overload fun(action: "view", view: any): any
---@overload fun(action: "info", path: string): any
---@overload fun(action: "preload", path: string): any
---@overload fun(action: "prepare_geometry", request: table, vertices_xyz: number[], triangles: integer[], groups?: integer[]): any
---@overload fun(action: "prepare_render", ...: any): any
---@overload fun(action: "depth_camera", scene_id: any, origin_frame: any, rendering_id: any, reference: any): any
---@overload fun(action: "scene_light", layer: any, scene_id: any, origin_frame: any, rendering_id: any, reference: any): any
---@overload fun(action: "publish_light", slot: any, ...: any): any
---@overload fun(action: "render_light_3d", dst: any, w: any, h: any, ...: any): any
---@param action "load"|"skin"|"extrude"|"bevel"|"subdivide"|"geodesic"|"frames"|"view"|"info"|"preload"|"prepare_geometry"|"prepare_render"|"depth_camera"|"scene_light"|"publish_light"|"render_light_3d"
function B.api.mesh(action, ...) end

---@overload fun(action: "build", verts: number[], indices: integer[]): any
---@overload fun(action: "raycast", bvh: number, ox: number, oy: number, oz: number, dx: number, dy: number, dz: number, max_t?: number): any
---@overload fun(action: "morton", x: integer, y: integer, z: integer): any
---@overload fun(action: "hilbert", x: integer, y: integer, z: integer): any
---@overload fun(action: "sample", edt_h: number, x: number, y: number): any
---@overload fun(action: "distance", target: any, opts: any): any
---@overload fun(action: "combine", target: any, opts: any): any
---@param action "build"|"raycast"|"morton"|"hilbert"|"sample"|"distance"|"combine"
function B.api.spatial(action, ...) end

---@overload fun(action: "create", verts: number[], tris: integer[], pin_indices: integer[]): any
---@overload fun(action: "solve", arap_h: number, pin_targets: number[], iters?: integer): any
---@overload fun(action: "points", pts: number[], p_handles: number[], q_handles: number[], mode?: integer, alpha?: number): any
---@overload fun(action: "puppet", rgba: userdata, w: integer, h: integer, src_pins: number[], dst_pins: number[], grid_step?: integer, mode?: integer, alpha?: number): any
---@param action "create"|"solve"|"points"|"puppet"
function B.api.deform(action, ...) end

---@overload fun(action: "solve", joints_xyz: number[], tx: number, ty: number, tz: number, iters?: integer, tol?: number): any
---@overload fun(action: "limited", joints_xy: number[], tx: number, ty: number, min_angles: number[], max_angles: number[], iters?: integer): any
---@overload fun(action: "two_bone", rx: number, ry: number, tx: number, ty: number, l1: number, l2: number, bend_dir?: number): any
---@param action "solve"|"limited"|"two_bone"
function B.api.ik(action, ...) end

---@overload fun(action: "load", vmd_path: string): any
---@overload fun(action: "camera", vmd_h: number, time_sec: number, fps?: number): any
---@overload fun(action: "free", vmd_h: number): any
---@overload fun(action: "entrance", obj: any, cfg: any): any
---@overload fun(action: "grid", o: any, cfg: any): any
---@overload fun(action: "split", obj: any, cfg: any): any
---@param action "load"|"camera"|"free"|"entrance"|"grid"|"split"
function B.api.animation(action, ...) end

---@overload fun(action: "pack", w: number, h: number, count: integer, r_min: number, r_max: number, seed?: integer): any
---@overload fun(action: "graph", nodes_xy: number[], edges: integer[], w: number, h: number, iters?: integer): any
---@overload fun(action: "relax", seeds_xy: number[], w: number, h: number, iters?: integer): any
---@overload fun(action: "wfc", w: integer, h: integer, ruleset?: string|integer, seed?: integer): any
---@param action "pack"|"graph"|"relax"|"wfc"
function B.api.layout(action, ...) end

---@overload fun(action: "find", grid: integer[], w: integer, h: integer, sx: integer, sy: integer, gx: integer, gy: integer, allow_diag?: boolean): any
---@overload fun(action: "crowd", agents_flat: number[], dt?: number, radius?: number, neighbor_dist?: number, time_horizon?: number): any
---@overload fun(action: "match", a_pts: number[], b_pts: number[], eps?: number, iters?: integer): any
---@param action "find"|"crowd"|"match"
function B.api.path(action, ...) end

---@overload fun(action: "sphere", count: integer): any
---@overload fun(action: "disk", width: number, height: number, min_dist: number, seed?: integer, max_pts?: integer): any
---@overload fun(action: "ign", x: number, y: number): any
---@overload fun(action: "r2", n: number): any
---@param action "sphere"|"disk"|"ign"|"r2"
function B.api.sample(action, ...) end

---@overload fun(action: "pcg", seed: integer): any
---@overload fun(action: "philox", c0: integer, c1: integer, c2: integer, c3: integer, k0: integer, k1: integer): any
---@overload fun(action: "uniform", seed: any, id: any, frame: any): any
---@overload fun(action: "create", seed: any, seq: any): any
---@overload fun(action: "next", st: any): any
---@overload fun(action: "float", st: any): any
---@param action "pcg"|"philox"|"uniform"|"create"|"next"|"float"
function B.api.random(action, ...) end

---@overload fun(action: "fft", re: userdata|number[], im: userdata|number[], w: integer, h: integer): any
---@overload fun(action: "inverse", re: userdata|number[], im: userdata|number[], w: integer, h: integer): any
---@overload fun(action: "create", q?: number, r?: number): any
---@overload fun(action: "update", kh: number, z: number, dt?: number): any
---@overload fun(action: "smooth", signal: number[], window?: integer, poly_order?: integer, deriv_order?: integer): any
---@overload fun(action: "one_euro_create", f_min?: number, beta?: number, d_cutoff?: number): any
---@overload fun(action: "one_euro_step", oe_h: number, x: number, dt?: number): any
---@param action "fft"|"inverse"|"create"|"update"|"smooth"|"one_euro_create"|"one_euro_step"
function B.api.signal(action, ...) end

---@overload fun(action: "create", f: number, zeta: number, r?: number, x0?: number): any
---@overload fun(action: "step", dyn_h: number, x: number, dt?: number): any
---@overload fun(action: "spring", t: any, x0: any, v0: any, target: any, omega: any, zeta: any): any
---@overload fun(action: "new", f: any, zeta: any, r: any, x0: any): any
---@overload fun(action: "advance", st: any, x: any, dt: any, xd: any): any
---@param action "create"|"step"|"spring"|"new"|"advance"
function B.api.dynamics(action, ...) end

---@overload fun(action: "dual", op: "sin"|"cos"|"tan"|"exp"|"log"|"sqrt"|"mul"|"div"|"pow"|string, a: number, da: number, b?: number, db?: number): any
---@overload fun(action: "eigen", m9: number[]): any
---@overload fun(action: "svd2", a00: number, a01: number, a10: number, a11: number): any
---@overload fun(action: "svd3", m9: number[]): any
---@overload fun(action: "primes", limit: integer): any
---@overload fun(action: "clamp", x: any, lo: any, hi: any): any
---@overload fun(action: "saturate", x: any): any
---@overload fun(action: "lerp", a: any, b: any, t: any): any
---@param action "dual"|"eigen"|"svd2"|"svd3"|"primes"|"clamp"|"saturate"|"lerp"
function B.api.math(action, ...) end

---@overload fun(action: "create", gw?: integer, gh?: integer, visc?: number, vort_conf?: number, decay?: number): any
---@overload fun(action: "inject", h: number, x: number, y: number, vx: number, vy: number, r?: number, g?: number, b?: number, radius?: number): any
---@overload fun(action: "obstacle", h: number, cx: number, cy: number, radius: number): any
---@overload fun(action: "step", h: number, target_frame: integer, fps?: number): any
---@overload fun(action: "export", h: number, out_rgba: userdata, w?: integer, h_img?: integer, view_mode?: integer): any
---@overload fun(action: "stats", h: number): any
---@overload fun(action: "helmholtz", vx: number[], vy: number[], w: integer, h: integer): any
---@overload fun(action: "vortex", px: number, py: number, pz: number, filaments: number[]): any
---@overload fun(action: "frame", id: any, width: any, height: any, paired: any, multigrid: any): any
---@overload fun(action: "prepare", ...: any): any
---@overload fun(action: "gpu", opts: any): any
---@overload fun(action: "reaction", target: any, state_a: any, state_b: any, mask: any, opts: any): any
---@param action "create"|"inject"|"obstacle"|"step"|"export"|"stats"|"helmholtz"|"vortex"|"frame"|"prepare"|"gpu"|"reaction"
function B.api.fluid(action, ...) end

---@overload fun(action: "create", grid_res?: integer, max_particles?: integer): any
---@overload fun(action: "image", h: number, rgba: userdata, w: integer, h_img: integer, mat?: integer, stride?: integer, vx?: number, vy?: number): any
---@overload fun(action: "rect", h: number, x0: number, y0: number, x1: number, y1: number, mat?: integer, r?: number, g?: number, b?: number, vx?: number, vy?: number, spacing?: number, norm_rgb?: boolean): any
---@overload fun(action: "clear", h: number): any
---@overload fun(action: "info", h: number): any
---@overload fun(action: "render", h: number, dst_rgba: userdata, w: integer, h_img: integer, radius?: number): any
---@overload fun(action: "step", h: number, target_frame: integer, substeps?: integer, gx?: number, gy?: number, young?: number, nu?: number, theta_c?: number, theta_s?: number, friction_deg?: number): any
---@overload fun(action: "prepare", ...: any): any
---@param action "create"|"image"|"rect"|"clear"|"info"|"render"|"step"|"prepare"
function B.api.mpm(action, ...) end

---@overload fun(action: "create", gx?: number, gy?: number, gz?: number, floor_y?: number, enable_floor?: boolean): any
---@overload fun(action: "cloth", h: number, nx: integer, ny: integer, width: number, height: number, stretch_compliance?: number, bend_compliance?: number): any
---@overload fun(action: "rigid", h: number, px: number, py: number, pz: number, vx?: number, vy?: number, vz?: number, mass?: number, radius?: number, restitution?: number): any
---@overload fun(action: "soft", h: number, verts_xy: number[], tris_idx: integer[], compliance?: number): any
---@overload fun(action: "fracture", h: number, width: number, height: number, num_shards: integer, impact_x?: number, impact_y?: number, impulse?: number, seed?: integer): any
---@overload fun(action: "vertices", h: number): any
---@overload fun(action: "body", h: number, rigid_idx: integer): any
---@overload fun(action: "poly", handle: any, id: any): any
---@overload fun(action: "hash", h: number): any
---@overload fun(action: "step", h: number, target_frame: integer, fps?: number, substeps?: integer): any
---@param action "create"|"cloth"|"rigid"|"soft"|"fracture"|"vertices"|"body"|"poly"|"hash"|"step"
function B.api.xpbd(action, ...) end

---@overload fun(action: "dispatch", op: any, params: any): any
---@overload fun(action: "params", req: any): any
---@overload fun(action: "prepare_agx_spectral", ...: any): any
---@overload fun(action: "prepare_jfa_sdf", ...: any): any
---@overload fun(action: "prepare_kawase_bloom", ...: any): any
---@overload fun(action: "prepare_kuwahara", ...: any): any
---@overload fun(action: "prepare_radiance_cascades", ...: any): any
---@overload fun(action: "prepare_spectrum", pulse: number, mode: integer, glow: number): any
---@overload fun(action: "prepare_chain", tokens: integer[]): any
---@overload fun(action: "prepare_quads", mode: any, data: any, w: any, h: any, nx: any, ny: any, size: any): any
---@overload fun(action: "prepare_shader", name: any, target: any, sources: any, constants: any, sampler: any, x: any, y: any, z: any): any
---@overload fun(action: "prepare_builtin", kind: any, a: any, b: any, ...: any): any
---@overload fun(action: "history_has", key: any, frame: any, ...: any): any
---@overload fun(action: "prepare_history_fetch", key: any, frame: any): any
---@overload fun(action: "prepare_history_push", key: any, frame: any, ...: any): any
---@overload fun(action: "prepare_param_cache_fetch", shader_hash: any, input_hash: any, ...: any): any
---@overload fun(action: "prepare_param_cache_store", shader_hash: any, input_hash: any, ...: any): any
---@overload fun(action: "lens_preset", path: string): number[]|nil
---@overload fun(action: "clear_vram"): any
---@param action "dispatch"|"params"|"prepare_agx_spectral"|"prepare_jfa_sdf"|"prepare_kawase_bloom"|"prepare_kuwahara"|"prepare_radiance_cascades"|"prepare_spectrum"|"prepare_chain"|"prepare_quads"|"prepare_shader"|"prepare_builtin"|"history_has"|"prepare_history_fetch"|"prepare_history_push"|"prepare_param_cache_fetch"|"prepare_param_cache_store"|"lens_preset"|"clear_vram"
function B.api.gpu(action, ...) end

---@overload fun(action: "inspect", model_path: string): any
---@overload fun(action: "prepare_anime4k", ...: any): any
---@overload fun(action: "prepare_denoise", ...: any): any
---@overload fun(action: "prepare_depth_relight", ...: any): any
---@overload fun(action: "prepare_frame_interp", ...: any): any
---@overload fun(action: "prepare_inpaint", ...: any): any
---@overload fun(action: "prepare_matting", ...: any): any
---@param action "inspect"|"prepare_anime4k"|"prepare_denoise"|"prepare_depth_relight"|"prepare_frame_interp"|"prepare_inpaint"|"prepare_matting"
function B.api.smart(action, ...) end

---@overload fun(action: "prepare_anime4k", ...: any): any
---@overload fun(action: "prepare_cas", ...: any): any
---@overload fun(action: "prepare_glow", ...: any): any
---@overload fun(action: "prepare_outline", ...: any): any
---@overload fun(action: "prepare_noise_grain", ...: any): any
---@overload fun(action: "prepare_oklab_key", ...: any): any
---@param action "prepare_anime4k"|"prepare_cas"|"prepare_glow"|"prepare_outline"|"prepare_noise_grain"|"prepare_oklab_key"
function B.api.fast(action, ...) end

---@overload fun(action: "histogram"): any
---@overload fun(action: "stats"): any
---@overload fun(action: "read"): any
---@overload fun(action: "prepare", ...: any): any
---@overload fun(action: "purge"): any
---@overload fun(action: "time"): any
---@overload fun(action: "alert", severity: integer, msg: string): any
---@overload fun(action: "record", tag: string, elapsed_us: number, gc_kb?: number, draws?: integer, readbacks?: integer): any
---@param action "histogram"|"stats"|"read"|"prepare"|"purge"|"time"|"alert"|"record"
function B.api.metrics(action, ...) end

---@overload fun(action: "destroy", handle: number): any
---@overload fun(action: "is_valid", handle: number): any
---@overload fun(action: "wrap", handle: number): any
---@overload fun(action: "count"): any
---@overload fun(action: "info"): any
---@overload fun(action: "stats"): any
---@overload fun(action: "purge", kind?: integer): any
---@overload fun(action: "sse2", force: boolean): any
---@overload fun(action: "budget", mb: number): any
---@param action "destroy"|"is_valid"|"wrap"|"count"|"info"|"stats"|"purge"|"sse2"|"budget"
function B.api.resource(action, ...) end

---@overload fun(action: "get"): any
---@overload fun(action: "set", text: string): any
---@param action "get"|"set"
function B.api.clipboard(action, ...) end

B.blur = B.api.blur
B.warp = B.api.warp
B.composite = B.api.composite
B.color = B.api.color
B.noise = B.api.noise
B.motion = B.api.motion
B.particle = B.api.particle
B.physics = B.api.physics
B.scene = B.api.scene
B.material = B.api.material
B.audio = B.api.audio
B.source = B.api.source

return B

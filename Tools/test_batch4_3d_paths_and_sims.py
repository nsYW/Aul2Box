"""Standalone non-RIPPLE verification tests for Batch 4 (P03, P04, G01, G02, S02)."""
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "Tools"))
import verify_all as v

LUA_TEST = r"""
package.path = repo .. "/Script/?.lua;" .. repo .. "/Script/?/init.lua;" .. package.path
local PC = require("aul2_path_cloner")
local PathBus = PC.PathBus
local Cloner = PC.Cloner
local geom = require("aul2_geometry_support")

local function make_obj(frame, scene, rid, ref)
    local o = __aul2_make_obj(frame, 60, frame / 60.0, 2.0, false)
    o.scene_id = scene or 0
    o.frame = frame
    o.frame_s = 0
    o.originframe = frame
    o.framerate = 60
    o.totalframe = 120
    o.time = frame / 60.0
    o.totaltime = 2.0
    o.x, o.y, o.z = 0, 0, 0
    o.ox, o.oy, o.oz = 0, 0, 0
    o.rx, o.ry, o.rz = 0, 0, 0
    o.w, o.h = 320, 180
    o.alpha = 1
    o.zoom = 1
    o.getinfo = function(k)
        if k == "rendering_id" then return rid or 1 end
        if k == "reference_frame" then return ref == true end
        if k == "saving" then return false end
        return nil
    end
    return o
end

local function finite(v)
    return type(v) == "number" and v == v and math.abs(v) < 1e300
end

local function near(a, b, eps, msg)
    assert(finite(a) and finite(b) and math.abs(a - b) <= (eps or 1e-3),
           (msg or "near") .. ": got " .. tostring(a) .. " expected " .. tostring(b))
end

-- ============================================================================
-- 1. P03: Non-coplanar 4-point 3D path, closed loop, time vs arclen, slots 1/9/32
-- ============================================================================
_G._AUL2_BUS = {}
local o = make_obj(10, 0, 50, false)
_G.obj = o

-- Non-uniformly spaced 4-point non-coplanar 3D path
local pts4 = {
    { 0, 0, 0 },
    { 20, 10, 5 },     -- short segment
    { 220, 120, 180 }, -- long segment
    { 400, -40, 320 },
}
PathBus.publish(o, 9, pts4, { curve_type = "catmull", closed = false, samples = 64 })
PathBus.publish(o, 32, pts4, { curve_type = "catmull", closed = true, samples = 64 })

-- Verify pre_sampled time-mode vs arclen-mode difference on non-uniform samples
local raw_nonunif = {
    { 0, 0, 0 }, { 10, 0, 0 }, { 20, 0, 0 }, { 320, 0, 0 }
}
local e_nu = PathBus.build(raw_nonunif, { pre_sampled = true, closed = false, obj = o })
local ax_arc = PathBus.sample(e_nu, 0.5, { mode = "arclen" })
local ax_time = PathBus.sample(e_nu, 0.5, { mode = "time" })
near(ax_arc, 160.0, 2.0, "P03 arclen midpoint")
assert(ax_time < 40.0, "P03 time-mode midpoint must follow native midpoint index, got " .. tostring(ax_time))

-- Verify Cloner reading slots 1..8 (legacy), slot 9, and slot 32
PathBus.publish(o, 1, pts4, { curve_type = "catmull", closed = false, samples = 64 })
local items1 = Cloner.compute_transforms(o, { layout = 5, count = 3, path_slot = 1 })
local items9 = Cloner.compute_transforms(o, { layout = 5, count = 3, path_slot = 9 })
local items32 = Cloner.compute_transforms(o, { layout = 5, count = 3, path_slot = 32 })
assert(#items1 == 3 and #items9 == 3 and #items32 == 3)
near(items1[3].z, items9[3].z, 1e-3, "P03 slot 1 vs slot 9 cloner Z match")
assert(math.abs(items9[3].z - 320.0) < 2.0, "P03 slot 9 endpoint Z expected ~320, got " .. tostring(items9[3].z))
-- Closed loop on slot 32 returns near start at u=1
local sx0, sy0, sz0 = PathBus.sample(PathBus.current(o, 32), 0.0)
local sx1, sy1, sz1 = PathBus.sample(PathBus.current(o, 32), 1.0)
near(sx0, sx1, 1e-2, "P03 closed loop X seam")
near(sy0, sy1, 1e-2, "P03 closed loop Y seam")
near(sz0, sz1, 1e-2, "P03 closed loop Z seam")

-- Verify catmull vs bezier vs linear produce distinct midpoints
local e_cr = PathBus.build(pts4, { curve_type = "catmull", samples = 48, obj = o })
local e_bz = PathBus.build(pts4, { curve_type = "bezier", samples = 48, obj = o })
local e_ln = PathBus.build(pts4, { curve_type = "linear", samples = 48, obj = o })
local _, y_cr = PathBus.sample(e_cr, 0.45)
local _, y_bz = PathBus.sample(e_bz, 0.45)
local _, y_ln = PathBus.sample(e_ln, 0.45)
assert(math.abs(y_cr - y_bz) > 1.0 or math.abs(y_cr - y_ln) > 1.0,
       "P03 catmull/bezier/linear must produce distinct curves")

-- ============================================================================
-- 2. P04: 3D Bishop-frame pose sampler (pure-Z, near-vertical, reverse, +-180, closed loop)
-- ============================================================================
-- 2a. Pure-Z path
local p_purez = PathBus.build({ { 0, 0, 0 }, { 0, 0, 200 }, { 0, 0, 400 } }, { curve_type = "linear", samples = 16, obj = o })
local pz_mid = PathBus.sample_pose(p_purez, 0.5)
assert(finite(pz_mid.rx) and finite(pz_mid.ry) and finite(pz_mid.rz), "P04 pure-Z pose must be finite")
near(pz_mid.tz, 1.0, 1e-4, "P04 pure-Z tangent Z")
near(pz_mid.ry, -90.0, 1e-2, "P04 pure-Z pitch")

-- 2b. Near-vertical path
local p_vert = PathBus.build({ { 0, 0, 0 }, { 0.5, 200, 0 }, { 1.0, 400, 0 } }, { curve_type = "linear", samples = 16, obj = o })
local pv_a = PathBus.sample_pose(p_vert, 0.25)
local pv_b = PathBus.sample_pose(p_vert, 0.75)
assert(finite(pv_a.rx) and finite(pv_b.rx), "P04 near-vertical finite")
assert(math.abs(pv_a.rz - pv_b.rz) < 1.0, "P04 near-vertical no flip")

-- 2c. Reverse travel flips tangent smoothly without NaN or N flip
local pf = PathBus.sample_pose(PathBus.current(o, 9), 0.5, { reverse = false })
local pr = PathBus.sample_pose(PathBus.current(o, 9), 0.5, { reverse = true })
near(pf.tx, -pr.tx, 1e-4, "P04 reverse tx")
near(pf.ty, -pr.ty, 1e-4, "P04 reverse ty")
near(pf.tz, -pr.tz, 1e-4, "P04 reverse tz")
near(pf.nx, pr.nx, 1e-4, "P04 reverse normal continuity")

-- 2d. Bank angle rotates (N, B) around T by exact bank_deg
local pb0 = PathBus.sample_pose(PathBus.current(o, 9), 0.5, { bank_deg = 0 })
local pb90 = PathBus.sample_pose(PathBus.current(o, 9), 0.5, { bank_deg = 90 })
near(pb0.nx * pb90.nx + pb0.ny * pb90.ny + pb0.nz * pb90.nz, 0.0, 1e-3, "P04 90deg bank orthogonality")

-- 2e. Closed loop continuity across +-180 deg wraparound
local loop_pts = {}
for k = 0, 7 do
    local a = k * math.pi * 0.25
    loop_pts[k + 1] = { math.cos(a) * 200, math.sin(a) * 200, math.sin(a * 2) * 80 }
end
local p_loop = PathBus.build(loop_pts, { closed = true, curve_type = "catmull", samples = 96, obj = o })
local prev_pose = PathBus.sample_pose(p_loop, 0.0)
for step = 1, 96 do
    local u = step / 96.0
    local cur = PathBus.sample_pose(p_loop, u)
    assert(finite(cur.rx) and finite(cur.ry) and finite(cur.rz), "P04 loop finite")
    local tdot = prev_pose.tx * cur.tx + prev_pose.ty * cur.ty + prev_pose.tz * cur.tz
    assert(tdot > 0.9, "P04 loop tangent continuity at step " .. step .. " dot=" .. tostring(tdot))
    prev_pose = cur
end

-- 2f. Camera @空間曲線カメラ direct PathBus body (slot 9) + target (slot 32) zero-lag vs spring
local function run_section(code, env_extra, obj_cur)
    local env = setmetatable({ obj = obj_cur, global = {} }, { __index = _G })
    for k, val in pairs(env_extra or {}) do env[k] = val end
    _G.obj = obj_cur
    local fn = assert(loadstring(code))
    setfenv(fn, env)
    return fn()
end

local cam_out_zero
do
    local oc = make_obj(60, 0, 50, false)
    PathBus.publish(oc, 9, pts4, { curve_type = "catmull", closed = false, samples = 64 })
    PathBus.publish(oc, 32, pts4, { curve_type = "catmull", closed = true, samples = 64 })
    local cam = { x = 0, y = 0, z = -1024, tx = 0, ty = 0, tz = 0, ux = 0, uy = -1, uz = 0, rz = 0, d = 1024 }
    oc.getoption = function(k) if k == "camera_param" then return cam end end
    oc.setoption = function(k, v) if k == "camera_param" then cam = v end end
    oc.getvalue = function(k) return 0 end
    run_section(cam_code, {
        sc_view_slot = 0, sc_exposure = 0, sc_path_mode = 0, sc_tension = 0, sc_smooth = 0, sc_smooth_tgt = 0,
        sc_clock = 0, sc_slot = 1, sc_look = 0, sc_sep_on = 0, sc_ex_id = 0, sc_ey_id = 0, sc_ez_id = 0, sc_et_id = 0,
        sc_dx_t = 0, sc_dy_t = 0, sc_dz_t = 0, sc_orient = 0, sc_bank = 0,
        sc_rig_yaw = 0, sc_rig_pit = 0, sc_rig_roll = 0, sc_rig_dolly = 0, sc_rig_fov = 0,
        sc_body_path = 9, sc_tgt_path = 32, sc_pbus_auto = 1, sc_pbus_u = 0, sc_pbus_world = 0, sc_pbus_spring = 0,
    }, oc)
    local bp = PathBus.sample_pose(PathBus.current(oc, 9), 0.5)
    local tp = PathBus.sample_pose(PathBus.current(oc, 32), 0.5)
    near(cam.x, bp.x, 1e-2, "P04 camera body X zero-lag")
    near(cam.z, bp.z, 1e-2, "P04 camera body Z zero-lag")
    near(cam.tx, tp.x, 1e-2, "P04 camera target X zero-lag")
    near(cam.tz, tp.z, 1e-2, "P04 camera target Z zero-lag")
    cam_out_zero = cam.z
end

-- Spring follow lags behind zero-lag at mid-path
do
    local oc = make_obj(60, 0, 50, false)
    local cam = { x = 0, y = 0, z = -1024, tx = 0, ty = 0, tz = 0, ux = 0, uy = -1, uz = 0, rz = 0, d = 1024 }
    oc.getoption = function(k) if k == "camera_param" then return cam end end
    oc.setoption = function(k, v) if k == "camera_param" then cam = v end end
    oc.getvalue = function(k) return 0 end
    run_section(cam_code, {
        sc_view_slot = 0, sc_exposure = 0, sc_path_mode = 0, sc_tension = 0, sc_smooth = 0, sc_smooth_tgt = 0,
        sc_clock = 0, sc_slot = 1, sc_look = 0, sc_sep_on = 0, sc_ex_id = 0, sc_ey_id = 0, sc_ez_id = 0, sc_et_id = 0,
        sc_dx_t = 0, sc_dy_t = 0, sc_dz_t = 0, sc_orient = 0, sc_bank = 0,
        sc_rig_yaw = 0, sc_rig_pit = 0, sc_rig_roll = 0, sc_rig_dolly = 0, sc_rig_fov = 0,
        sc_body_path = 9, sc_tgt_path = 32, sc_pbus_auto = 1, sc_pbus_u = 0, sc_pbus_world = 0, sc_pbus_spring = 4.0,
    }, oc)
    assert(cam.z < cam_out_zero - 5.0, "P04 spring lag must trail behind zero-lag camera: " .. tostring(cam.z) .. " vs " .. tostring(cam_out_zero))
end

-- ============================================================================
-- 3. G01: Open-path trim 0/50/100%, contour morph slot collision diagnostic
-- ============================================================================
do
    local ob0 = make_obj(10, 0, 50, false)
    run_section(bezier_contour_code, {
        count = 4, closed = 0, tangent = 2, gain = 100, steps = 8, edit = 0,
        knots = { -100, 0, 0, 0, 100, 0, 200, 0 }, outs = {}, ins = {},
        ink = 0xffffff, fill = 0, width = 4, edge = 0xffffff, slot = 12,
        trim_start = 0, trim_end = 0, only = 1, pad = 0,
    }, ob0)
    assert(ob0.alpha == 0, "G01 trim 0% must hide")

    local ob50 = make_obj(10, 0, 50, false)
    run_section(bezier_contour_code, {
        count = 4, closed = 0, tangent = 2, gain = 100, steps = 8, edit = 0,
        knots = { -100, 0, 0, 0, 100, 0, 200, 0 }, outs = {}, ins = {},
        ink = 0xffffff, fill = 0, width = 4, edge = 0xffffff, slot = 12,
        trim_start = 0, trim_end = 50, only = 1, pad = 0,
    }, ob50)
    local p50 = PathBus.current(ob50, 12)
    assert(p50 and p50.total_len > 140 and p50.total_len < 160, "G01 trim 50% length expected ~150, got " .. tostring(p50 and p50.total_len))

    local ob100 = make_obj(10, 0, 50, false)
    run_section(bezier_contour_code, {
        count = 4, closed = 0, tangent = 2, gain = 100, steps = 8, edit = 0,
        knots = { -100, 0, 0, 0, 100, 0, 200, 0 }, outs = {}, ins = {},
        ink = 0xffffff, fill = 0, width = 4, edge = 0xffffff, slot = 12,
        trim_start = 0, trim_end = 100, only = 1, pad = 0,
    }, ob100)
    local p100 = PathBus.current(ob100, 12)
    assert(p100 and p100.total_len > 290 and p100.total_len < 310, "G01 trim 100% length expected ~300, got " .. tostring(p100 and p100.total_len))

    -- Slot collision diagnostic on @輪郭モーフ (result == source)
    local om = make_obj(10, 0, 50, false)
    run_section(morph_contour_code, {
        mode = 0, source = 12, target = 12, result = 12, progress = 50, shift = 0,
        points = 32, elastic = 0, axis = 0, ink = 0xffffff, fill = 100, width = 0, edge = 0xffffff, padding = 0, rounds = 0,
    }, om)
    assert(om.alpha == 0 and _G._AUL2_BUS.contour_diag and _G._AUL2_BUS.contour_diag[12] ~= nil,
           "G01 invalid/colliding contour morph must record diagnostic")
end

-- ============================================================================
-- 4. P1 Regressions: spring curve, horizontal camera & dual-rail banking,
--    polyline "linear", multi-segment Bezier handles & TrackingLine npts>4,
--    closed-loop RMF & seam kappa, @ベジェ移動 mode 4 + 3D tangent, package.path
-- ============================================================================
-- 4a. Fix 1: sc_pbus_spring at spr=0.1/1.0/2.0/4.0 reaches 0->0 and 1->1 monotonically with smooth lag
do
    local line_pts = { { 0, 0, 0 }, { 0, 0, 400 } }
    local function eval_cam_u(u_frac, spr_val)
        local oc = make_obj(math.floor(u_frac * 120 + 0.5), 0, 61, false)
        oc.time = u_frac * 2.0
        oc.totaltime = 2.0
        PathBus.publish(oc, 14, line_pts, { curve_type = "polyline", samples = 32 })
        local cam = { x = 0, y = 0, z = -1024, tx = 0, ty = 0, tz = 1000, ux = 0, uy = -1, uz = 0, rz = 0, d = 1024 }
        oc.getoption = function(k) if k == "camera_param" then return cam end end
        oc.setoption = function(k, v) if k == "camera_param" then cam = v end end
        oc.getvalue = function() return 0 end
        run_section(cam_code, {
            sc_view_slot = 0, sc_exposure = 0, sc_path_mode = 0, sc_tension = 0, sc_smooth = 0, sc_smooth_tgt = 0,
            sc_clock = 0, sc_slot = 1, sc_look = 0, sc_sep_on = 0, sc_ex_id = 0, sc_ey_id = 0, sc_ez_id = 0, sc_et_id = 0,
            sc_dx_t = 0, sc_dy_t = 0, sc_dz_t = 0, sc_orient = 0, sc_bank = 0,
            sc_rig_yaw = 0, sc_rig_pit = 0, sc_rig_roll = 0, sc_rig_dolly = 0, sc_rig_fov = 0,
            sc_body_path = 14, sc_tgt_path = 0, sc_pbus_auto = 1, sc_pbus_u = 0, sc_pbus_world = 0, sc_pbus_spring = spr_val,
        }, oc)
        return cam.z
    end
    local mid_prev = 1e9
    for _, spr in ipairs({ 0.0, 0.1, 1.0, 2.0, 4.0 }) do
        local z0 = eval_cam_u(0.0, spr)
        local z1 = eval_cam_u(1.0, spr)
        near(z0, 0.0, 1e-3, "P1 spring start spr=" .. spr)
        near(z1, 400.0, 1e-2, "P1 spring full travel spr=" .. spr)
        local prev = -1.0
        for step = 0, 10 do
            local zv = eval_cam_u(step / 10.0, spr)
            assert(zv >= prev - 1e-5, "P1 spring monotonic spr=" .. spr)
            prev = zv
        end
        local zm = eval_cam_u(0.5, spr)
        assert(zm < mid_prev, "P1 higher spring must trail more at mid-path: spr=" .. spr .. " zm=" .. zm)
        mid_prev = zm
    end
    local z_mid_01 = eval_cam_u(0.5, 0.1)
    assert(z_mid_01 > 180.0 and z_mid_01 < 200.0, "P1 spr=0.1 should give subtle lag near 200, got " .. z_mid_01)
end

-- 4b. Fix 2: Horizontal XY/XZ curves have zero 90-deg roll; degenerate fwd guarded; dual-rail banking works
do
    local function eval_cam_path(pts_b, pts_t, orient_v, bank_v, u_frac)
        local oc = make_obj(30, 0, 62, false)
        oc.time = (u_frac or 0.5) * 2.0
        oc.totaltime = 2.0
        PathBus.publish(oc, 15, pts_b, { curve_type = "catmull", samples = 48 })
        local tp_s = 0
        if pts_t then
            tp_s = 16
            PathBus.publish(oc, 16, pts_t, { curve_type = "catmull", samples = 48 })
        end
        local cam = { x = 0, y = 0, z = -1024, tx = 0, ty = 0, tz = 0, ux = 0, uy = -1, uz = 0, rz = 0, d = 1024 }
        oc.getoption = function(k) if k == "camera_param" then return cam end end
        oc.setoption = function(k, v) if k == "camera_param" then cam = v end end
        oc.getvalue = function() return 0 end
        run_section(cam_code, {
            sc_view_slot = 0, sc_exposure = 0, sc_path_mode = 0, sc_tension = 0, sc_smooth = 0, sc_smooth_tgt = 0,
            sc_clock = 0, sc_slot = 1, sc_look = 0, sc_sep_on = 0, sc_ex_id = 0, sc_ey_id = 0, sc_ez_id = 0, sc_et_id = 0,
            sc_dx_t = 0, sc_dy_t = 0, sc_dz_t = 0, sc_orient = orient_v, sc_bank = bank_v,
            sc_rig_yaw = 0, sc_rig_pit = 0, sc_rig_roll = 0, sc_rig_dolly = 0, sc_rig_fov = 0,
            sc_body_path = 15, sc_tgt_path = tp_s, sc_pbus_auto = 1, sc_pbus_u = 0, sc_pbus_world = 0, sc_pbus_spring = 0,
        }, oc)
        return cam
    end
    -- Horizontal XZ arc: must keep horizon level (uy ~ -1, NOT rolled 90 deg!)
    local xz_arc = { { -200, 0, 0 }, { -100, 0, 120 }, { 100, 0, 120 }, { 200, 0, 0 } }
    local xz_tgt = { { -200, 0, 200 }, { -100, 0, 320 }, { 100, 0, 320 }, { 200, 0, 200 } }
    local c_xz0 = eval_cam_path(xz_arc, nil, 100, 0, 0.5)
    assert(c_xz0.uy < -0.99, "P1 XZ horizontal curve must not roll 90 deg sideways, uy=" .. tostring(c_xz0.uy))
    -- Horizontal XY curve: must keep horizon level too
    local xy_line = { { -200, 0, 0 }, { 0, 0, 0 }, { 200, 0, 0 } }
    local c_xy0 = eval_cam_path(xy_line, nil, 100, 0, 0.5)
    assert(c_xy0.uy < -0.99, "P1 XY horizontal curve must not roll 90 deg sideways, uy=" .. tostring(c_xy0.uy))
    -- Degenerate body == target must remain finite with non-zero forward
    local c_deg = eval_cam_path(xz_arc, xz_arc, 0, 0, 0.5)
    local fl = math.sqrt((c_deg.tx - c_deg.x)^2 + (c_deg.ty - c_deg.y)^2 + (c_deg.tz - c_deg.z)^2)
    assert(fl > 10.0 and finite(c_deg.ux) and finite(c_deg.uy) and finite(c_deg.uz), "P1 degenerate forward guard failed")
    -- Curvature banking works in BOTH single-rail and dual-rail modes
    local c_sr_pos = eval_cam_path(xz_arc, nil, 100, 50, 0.5)
    local c_sr_neg = eval_cam_path(xz_arc, nil, 100, -50, 0.5)
    local c_dr_pos = eval_cam_path(xz_arc, xz_tgt, 0, 50, 0.5)
    local c_dr_neg = eval_cam_path(xz_arc, xz_tgt, 0, -50, 0.5)
    assert(math.abs(c_sr_pos.uy) < 0.995 and (c_sr_pos.uz * c_sr_neg.uz < 0 or c_sr_pos.ux * c_sr_neg.ux < 0),
           "P1 single-rail banking must tilt camera around forward")
    assert(math.abs(c_dr_pos.uy) < 0.995 and (c_dr_pos.ux * c_dr_neg.ux < 0 or c_dr_pos.uz * c_dr_neg.uz < 0),
           "P1 dual-rail banking must tilt camera around forward")
    local fx_dr, fy_dr, fz_dr = c_dr_pos.tx - c_dr_pos.x, c_dr_pos.ty - c_dr_pos.y, c_dr_pos.tz - c_dr_pos.z
    local fl_dr = math.sqrt(fx_dr^2 + fy_dr^2 + fz_dr^2)
    near((fx_dr * c_dr_pos.ux + fy_dr * c_dr_pos.uy + fz_dr * c_dr_pos.uz) / fl_dr, 0.0, 1e-4, "P1 dual-rail up ortho fwd")
end

-- 4c. Fix 8: "linear" alias maps to exact straight polyline (zero Catmull-Rom overshoot)
do
    local corner = { { 0, 0, 0 }, { 100, 0, 0 }, { 100, 100, 0 } }
    local e_lin = PathBus.build(corner, { curve_type = "linear", samples = 65, obj = o })
    local e_ply = PathBus.build(corner, { curve_type = "polyline", samples = 65, obj = o })
    local xl, yl = PathBus.sample(e_lin, 0.25)
    local xp, yp = PathBus.sample(e_ply, 0.25)
    near(xl, 50.0, 0.5, "P1 linear midpoint X")
    near(yl, 0.0, 0.1, "P1 linear must have zero Catmull-Rom Y overshoot")
    near(xl, xp, 1e-3, "P1 linear == polyline X")
    near(yl, yp, 1e-3, "P1 linear == polyline Y")
end

-- 4d. Fix 9: Multi-segment 3D cubic Bezier handles (curves3d + PathBus) & TrackingLine npts > 4
do
    local B = require("aul2box")
    local knots = { { 0, 0, 0 }, { 100, 0, 50 }, { 200, 50, 100 } }
    local h_out = { { 0, 120, 0 }, { 40, -60, 20 }, { 0, 0, 0 } }
    local h_in  = { { 0, 0, 0 }, { 0, 120, 0 }, { -40, 0, -20 } }
    local pb_h = PathBus.build(knots, { curve_type = "bezier_handles", handles_in = h_in, handles_out = h_out, samples = 64, obj = o })
    local _, ym_h = PathBus.sample(pb_h, 0.25)
    assert(ym_h > 40.0, "P1 PathBus bezier_handles must respect explicit outgoing/incoming handles, ym=" .. tostring(ym_h))
    local ev_c3d = B.build_spline_evaluator({
        ctype = "bezier_handles", n_ctrl = 3,
        cx = { 0, 100, 200 }, cy = { 0, 0, 50 }, cz = { 0, 50, 100 },
        handles_in = h_in, handles_out = h_out, is_loop = false,
    })
    local _, yc0 = ev_c3d(0.25)
    assert(yc0 > 60.0, "P1 curves3d bezier_handles must bulge along handle Y, yc0=" .. tostring(yc0))
    local xk1, yk1, zk1 = ev_c3d(0.5)
    near(xk1, 100.0, 1e-3, "P1 bezier_handles passes through knot 2 X")
    near(zk1, 50.0, 1e-3, "P1 bezier_handles passes through knot 2 Z")

    -- TrackingLine mode=2 (3次ベジェ) with 6 points interpolates interior control points cleanly
    local srt = require("aul2_lib.spline_rt")
    local ot = make_obj(10, 0, 63, false)
    local tl_p = {
        tl_mode=2, tl_draw=0, tl_closed=0, tl_npts=6, tl_extra=0, tl_append={}, tl_more={}, tl_3d=0,
        tl_prog=100, tl_len=100, tl_precision=0, tl_steps=60, tl_slot=11, tl_legacy_center=0,
        tl_pts={ 0,0, 100,200, 200,-200, 300,200, 400,-200, 500,0 },
        tl_w0=8, tl_wm=8, tl_w1=8, tl_col1=0xffffff, tl_col2=0xffffff, tl_afade=0, tl_guide_on=0,
    }
    srt.run_tracking(ot, tl_p, {}, nil, nil)
    local tl_e = PathBus.current(ot, 11)
    assert(tl_e and #tl_e.pts >= 10)
    -- Piecewise cubic Bezier must reach near Y=+200 and Y=-200 peaks (degree-5 global Bezier would stay within +-60!)
    local max_y, min_y = -1e9, 1e9
    for _, pt in ipairs(tl_e.pts) do
        if pt.y > max_y then max_y = pt.y end
        if pt.y < min_y then min_y = pt.y end
    end
    assert(max_y > 180.0 and min_y < -180.0, "P1 TrackingLine npts=6 cubic must pass through knots, range=" .. min_y .. ".." .. max_y)
end

-- 4e. Fix 11: Closed-loop RMF duplicate closing vertex & PathBus seam curvature kappa
do
    local B = require("aul2box")
    local R = 200.0
    local circ_xy, circ_xz = {}, {}
    local N = 64
    for i = 0, N do
        local a = (i / N) * 2.0 * math.pi
        circ_xy[i + 1] = { R * math.cos(a), R * math.sin(a), 0.0 }
        circ_xz[i + 1] = { R * math.cos(a), 0.0, R * math.sin(a) }
    end
    local f_xy = B.bishop_frame(circ_xy, true, { 0, 0, 1 })
    assert(#f_xy == N + 1)
    near(f_xy[1].t[1], f_xy[N + 1].t[1], 1e-5, "P1 RMF closed seam tx")
    near(f_xy[1].t[2], f_xy[N + 1].t[2], 1e-5, "P1 RMF closed seam ty")
    near(f_xy[1].r[3], f_xy[N + 1].r[3], 1e-5, "P1 RMF closed seam rz")
    -- PathBus closed circle curvature kappa must equal 1/R at seam (i=1, i=n) AND interior (i=2) — NOT halved!
    local pb_xy = PathBus.build(circ_xy, { pre_sampled = true, closed = true, is3d = false, obj = o })
    local pb_xz = PathBus.build(circ_xz, { pre_sampled = true, closed = true, is3d = true, obj = o })
    local exp_k = 1.0 / R
    near(math.abs(pb_xy.pts[1].kappa), exp_k, 1e-4, "P1 XY seam kappa[1]")
    near(math.abs(pb_xy.pts[#pb_xy.pts].kappa), exp_k, 1e-4, "P1 XY seam kappa[n]")
    near(pb_xy.pts[1].kappa, pb_xy.pts[2].kappa, 1e-4, "P1 XY kappa[1] == kappa[2]")
    near(math.abs(pb_xz.pts[1].kappa), exp_k, 1e-4, "P1 XZ seam kappa[1]")
    near(math.abs(pb_xz.pts[#pb_xz.pts].kappa), exp_k, 1e-4, "P1 XZ seam kappa[n]")
    near(pb_xz.pts[1].kappa, pb_xz.pts[2].kappa, 1e-4, "P1 XZ kappa[1] == kappa[2]")
end

-- 4f. Fix 10 & Fix 12: @ベジェ移動 mode 4 untouched default guard + 3D bz_tan + package.path non-mutation
do
    local obz = make_obj(30, 0, 64, false)
    obz.time, obz.totaltime = 1.0, 2.0
    obz.x, obz.y, obz.z = 300, 0, 0
    obz.getoption = function(k) if k == "section_num" then return 1 end end
    obz.getvalue = function(k, t)
        if k == "x" then return t * 300.0 end
        if k == "y" then return 0.0 end
        if k == "z" then return t * 200.0 end
        return 0
    end
    local anchor_ox_seen = nil
    obz.setanchor = function(name, n) anchor_ox_seen = obz.ox end
    local old_path = package.path
    run_section(bezier_move_code, {
        bz_mode = 4, bz_prog = 0, bz_auto = 1, bz_arc = 1, bz_tan = 1, bz_affect = 100, bz_npts = 4,
        bz_pts = { -300, 80, 0, -120, -160, 0, 120, -160, 0, 300, 80, 0 },
        bz_z1 = 0, bz_z2 = 0, bz_z3 = 0, bz_span = 60, bz_stagger = 0, bz_ord = 0, bz_guide = 0, bz_gcol = 0x38bdf8,
        ease_mode = 0, ease_pick = 12, ease_id = 12, ease_slot = 1, ease_x1 = 0.25, ease_y1 = 0.1, ease_x2 = 0.25, ease_y2 = 1.0,
    }, obz)
    -- Untouched mode==1 default (-300, 80) must NOT push X negatively at symmetric midpoint t=1 (kf_lin_x=300)
    near(obz.ox, 0.0, 1.0, "P1 bezier mode 4 untouched default must stay symmetric in X")
    assert(obz.oy < -50.0, "P1 bezier mode 4 symmetric arc should arch upward in Y, oy=" .. tostring(obz.oy))
    assert(math.abs(obz.ry) > 10.0, "P1 bezier 3D bz_tan must orient ry on Z-moving path, ry=" .. tostring(obz.ry))
    assert(anchor_ox_seen ~= nil, "P1 bezier mode 4 setanchor should be called")
    assert(package.path == old_path, "P1 package.path must not be mutated")
end

print("ALL BATCH 4 STANDALONE P03/P04/G01 TESTS PASSED!")
"""

def preload_lua_modules(script_dir: Path) -> str:
    chunks = []
    for base in (script_dir, script_dir / "[Aul2Box_Pack]"):
        if base.is_dir():
            for p in sorted(base.glob("*.lua")):
                mod = p.stem
                src = p.read_text("utf-8-sig")
                chunks.append(f"package.preload[{mod!r}] = assert(loadstring([====[{src}]====], {mod!r}))")
    lib_dir = script_dir / "aul2_lib"
    if lib_dir.is_dir():
        for p in sorted(lib_dir.glob("*.lua")):
            mod = "aul2_lib." + p.stem
            src = p.read_text("utf-8-sig")
            chunks.append(f"package.preload[{mod!r}] = assert(loadstring([====[{src}]====], {mod!r}))")
    return "\n".join(chunks)


def main():
    dll = v.find_luajit_dll(None)
    vm = v.LuaJITVM(dll)
    try:
        cam_body = dict(v.split_bundle((ROOT / "Script/[Aul2Box_Pack]/@Aul2Box_Camera.cam2").read_text("utf-8-sig"), "@Aul2Box_Camera"))["空間曲線カメラ"]
        contour_secs = dict(v.split_bundle((ROOT / "Script/[Aul2Box_Pack]/@Aul2Box_Contour.anm2").read_text("utf-8-sig"), "@Aul2Box_Contour"))
        layout_secs = dict(v.split_bundle((ROOT / "Script/[Aul2Box_Pack]/@Aul2Box_Layout3D.anm2").read_text("utf-8-sig"), "@Aul2Box_Layout3D"))
        setup = "\n".join([
            v._build_mock_host_lua(ROOT / "Script"),
            preload_lua_modules(ROOT / "Script"),
            f"repo = {str(ROOT).replace(chr(92), '/')!r}",
            f"cam_code = [====[{v._bind_host_controls(cam_body)}]====]",
            f"bezier_contour_code = [====[{v._bind_host_controls(contour_secs['ベジェ輪郭'])}]====]",
            f"morph_contour_code = [====[{v._bind_host_controls(contour_secs['輪郭モーフ'])}]====]",
            f"bezier_move_code = [====[{v._bind_host_controls(layout_secs['ベジェ移動'])}]====]",
            LUA_TEST,
        ])
        ok, err = vm.run(setup, "batch4_p03_p04_g01")
        if not ok:
            raise RuntimeError(err)
        print("PASS: Batch 4 standalone P03/P04/G01 suite")
    finally:
        vm.close()

if __name__ == "__main__":
    main()

"""Batch 1 P0 regression tests for A01, P01, and P02.
- A01: @面粒子モーフ finite clamping under NaN, +/-Inf, negative, zero, extreme inputs (in timed subprocess) + valid boundary faces 1/128 and amount 1/60000.
- P01: Unified PathBus.sample_slot + full @粒子本体 and @粒子出力 emission flows (3D path, 2D vector, slot 32, endpoints 0/0.5/1, arc-length, legacy points/flat/eval, untouched @面粒子モーフ target branch).
- P02: Strict current-pass isolation in Cloner, Lens, Motion, Light readers (dual-scene, disabled publisher, rendering_id mismatch, reference frame, scrub & reverse, explicit cfg.path preserved).
"""
from __future__ import annotations

import math
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "Tools"))
import verify_all as v


def _run_luajit_timed(lua_code: str, timeout_s: float = 15.0) -> str:
    """Run a LuaJIT snippet in an isolated subprocess with hard timeout (A01 requirement)."""
    runner = (
        f"import sys; sys.path.insert(0, {str(ROOT / 'Tools')!r}); "
        "import verify_all as v; "
        "code = sys.stdin.read(); "
        "dll = v.find_luajit_dll(None); assert dll, 'LuaJIT DLL not found'; "
        "vm = v.LuaJITVM(dll)\n"
        "try:\n"
        "    ok, res = vm.run(code, 'p0_test')\n"
        "    if not ok:\n"
        "        print('FAIL:', res, file=sys.stderr); sys.exit(1)\n"
        "    print(res)\n"
        "finally:\n"
        "    vm.close()\n"
    )
    proc = subprocess.run(
        [sys.executable, "-B", "-c", runner],
        input=lua_code,
        cwd=str(ROOT),
        capture_output=True,
        text=True,
        timeout=timeout_s,
    )
    if proc.returncode != 0:
        raise AssertionError(f"Subprocess failed (rc={proc.returncode}):\n{proc.stderr}\n{proc.stdout}")
    return proc.stdout.strip()


def _preload_prelude() -> str:
    script_dir = ROOT / "Script"
    chunks = [v._build_mock_host_lua(script_dir)]
    preload_list = [
        ("aul2box", "aul2box.lua"),
        ("aul2_path_cloner", "aul2_path_cloner.lua"),
        ("aul2_mask_vector", "aul2_mask_vector.lua"),
        ("aul2_warp_field", "aul2_warp_field.lua"),
        ("aul2_time_delay", "aul2_time_delay.lua"),
        ("aul2_geometry_support", "[Aul2Box_Pack]/aul2_geometry_support.lua"),
        ("aul2_sdk", "aul2_sdk.lua"),
    ]
    for lp in sorted((script_dir / "aul2_lib").glob("*.lua")):
        preload_list.append((f"aul2_lib.{lp.stem}", f"aul2_lib/{lp.name}"))
    for mod_key, fname in preload_list:
        mp = script_dir / fname
        if mp.is_file():
            src = mp.read_text(encoding="utf-8")
            eq = "=" * 5
            chunks.append(f"package.preload['{mod_key}'] = assert(loadstring([{eq}[\n{src}\n]{eq}], '@{fname}'))")
    return "\n".join(chunks)


def test_a01_face_particle_morph_finite_bounds():
    pack = ROOT / "Script" / "[Aul2Box_Pack]"
    part_txt = (pack / "@Aul2Box_Particle.anm2").read_text(encoding="utf-8-sig")
    sect = dict(v.split_bundle(part_txt, "@Aul2Box_Particle"))["面粒子モーフ"]
    host_body = v._bind_host_controls(sect)
    default_prelude, _ = v._parse_header_bindings(sect, 0)
    eq = "=" * 6
    lua = _preload_prelude() + f"""
local fn_src = [{eq}[\n{host_body}\n]{eq}]
local def_src = [{eq}[\n{default_prelude}\n]{eq}]

local function run_morph(overrides)
    local env = setmetatable({{ obj = __aul2_make_obj(15, 60, 0.5, 2.0, false) }}, {{ __index = _G }})
    env.obj.screen_w, env.obj.screen_h = 1920, 1080
    local drawn_tris = 0
    env.obj.drawpoly = function(pts)
        if type(pts) == "table" then drawn_tris = drawn_tris + #pts end
    end
    _G.obj = env.obj
    local pf = assert(loadstring(def_src, "def"))
    setfenv(pf, env)
    pf()
    for k, val in pairs(overrides) do env[k] = val end
    local fn = assert(loadstring(fn_src, "morph"))
    setfenv(fn, env)
    if debug and debug.sethook then
        debug.sethook(function() debug.sethook(); error("BUDGET_EXCEEDED") end, "", 4000000)
    end
    local ok, err = pcall(fn)
    if debug and debug.sethook then debug.sethook() end
    assert(ok, "morph runtime failed: " .. tostring(err))
    return env.obj.alpha, drawn_tris
end

-- Adversarial NaN / +Inf / -Inf / 0 / negative / extreme fuzz cases
for _, case in ipairs({{
    {{ faces = 0/0, amount = 0/0, first = 0/0, diam = 3 }},
    {{ faces = 1/0, amount = 1/0, first = 1/0, free = 1/0 }},
    {{ faces = -1/0, amount = -1/0, first = -1/0, diam = -5 }},
    {{ faces = 0, amount = 0, first = 0, free = 100 }},
    {{ faces = -999, amount = -100, first = -50, radius = 0/0, spin = 1/0 }},
    {{ faces = 1e9, amount = 1e9, first = 1e9, free = 100, diam = 3 }},
    {{ faces = 1, amount = 1, first = 1, free = 100, diam = 3 }},
    {{ faces = 128, amount = 60000, first = 1, free = 100, diam = 3 }},
}}) do
    local a, dt = run_morph(case)
    assert(a == a and math.abs(a) < math.huge, "non-finite alpha")
end
-- Zero diam must hide deterministically
local a0, dt0 = run_morph({{ faces = 4, amount = 50, free = 100, diam = 0 }})
assert(a0 == 0 and dt0 == 0, "diam=0 should set alpha=0 and draw 0")
return "A01_OK"
"""
    res = _run_luajit_timed(lua, timeout_s=15.0)
    assert res == "A01_OK", res
    print("A01 finite clamping + timed subprocess: OK")


def test_p01_p02_pathbus_and_isolation():
    pack = ROOT / "Script" / "[Aul2Box_Pack]"
    spline_sect = dict(v.split_bundle((pack / "@Aul2Box_Spline.obj2").read_text("utf-8-sig"), "@Aul2Box_Spline"))["パスと曲線"]
    part_bundles = dict(v.split_bundle((pack / "@Aul2Box_Particle.anm2").read_text("utf-8-sig"), "@Aul2Box_Particle"))
    lens_sect = dict(v.split_bundle((pack / "@Aul2Box_Lens.anm2").read_text("utf-8-sig"), "@Aul2Box_Lens"))["伸縮と変形"]
    light_sect = dict(v.split_bundle((pack / "@Aul2Box_Light.anm2").read_text("utf-8-sig"), "@Aul2Box_Light"))["光学フレア"]

    eq = "=" * 6
    spline_def, _ = v._parse_header_bindings(spline_sect, 0)
    spline_body = v._bind_host_controls(spline_sect)
    pbody_def, _ = v._parse_header_bindings(part_bundles["粒子本体"], 0)
    pbody_body = v._bind_host_controls(part_bundles["粒子本体"])
    epath_def, _ = v._parse_header_bindings(part_bundles["発生パス"], 0)
    epath_body = v._bind_host_controls(part_bundles["発生パス"])
    pout_def, _ = v._parse_header_bindings(part_bundles["粒子出力"], 0)
    pout_body = v._bind_host_controls(part_bundles["粒子出力"])
    lens_def, _ = v._parse_header_bindings(lens_sect, 0)
    lens_body = v._bind_host_controls(lens_sect)
    motion_bundles = dict(v.split_bundle((pack / "@Aul2Box_Motion.anm2").read_text("utf-8-sig"), "@Aul2Box_Motion"))
    track_apply_sect = motion_bundles["Trackingライン適用"]
    tapply_def, _ = v._parse_header_bindings(track_apply_sect, 0)
    tapply_body = v._bind_host_controls(track_apply_sect)

    lua = _preload_prelude() + f"""
local pc = require("aul2_path_cloner")
local PB = pc.PathBus
local CL = pc.Cloner
local VS = require("aul2_mask_vector").VectorShape

local function make_actor(frame, scene, rid, is_ref)
    local o = __aul2_make_obj(frame, 120, frame / 60.0, 2.0, false)
    o.scene_id = scene or 0
    o.frame_s = 0
    o.originframe = frame
    o.x, o.y, o.z, o.ox, o.oy, o.oz = 0, 0, 0, 0, 0, 0
    local base_info = o.getinfo
    o.getinfo = function(k)
        if k == "rendering_id" then return rid or 0 end
        if k == "reference_frame" then return is_ref == true end
        return base_info(k)
    end
    return o
end

local function near(a, b, tol, msg)
    assert(type(a) == "number" and math.abs(a - b) <= (tol or 0.15),
        (msg or "near") .. " got=" .. tostring(a) .. " exp=" .. tostring(b))
end

local function run_sect(def_s, body_s, o, overrides)
    local env = setmetatable({{ obj = o }}, {{ __index = _G }})
    _G.obj = o
    local pf = assert(loadstring(def_s, "def")); setfenv(pf, env); pf()
    for k, val in pairs(overrides or {{}}) do env[k] = val end
    local fn = assert(loadstring(body_s, "body")); setfenv(fn, env); fn()
    return env
end

-- 1) Publish 3D spline to slot 1, slot 5 AND slot 32 on frame 6
local pts3d = {{0,0,0, 20,80,120, 70,80,240, 160,0,300}}
local pub6 = make_actor(6, 0, 10, false)
for _, sl in ipairs({{1, 5, 32}}) do
    run_sect([{eq}[\n{spline_def}\n]{eq}], [{eq}[\n{spline_body}\n]{eq}], pub6,
        {{family_mode=0, pb_pub_slot=sl, pts=pts3d, pt_count=4, curve_type=1, anchor_3d=1, closed_loop=0, trim_end=100}})
end

-- Verify P01 public API: endpoints 0/0.5/1, slot 32, arc-length monotonicity
local x0, y0, z0 = PB.sample_slot(pub6, 5, 0.0)
local xm, ym, zm, txm, tym, tzm = PB.sample_slot(pub6, 5, 0.5)
local x1, y1, z1 = PB.sample_slot(pub6, 5, 1.0)
near(x0, 0, 0.05, "u=0 x"); near(z0, 0, 0.05, "u=0 z")
near(xm, 51.04, 0.25, "u=0.5 x"); near(ym, 59.93, 0.25, "u=0.5 y"); near(zm, 166.99, 0.25, "u=0.5 z")
near(x1, 160, 0.05, "u=1 x"); near(z1, 300, 0.05, "u=1 z")
near(txm*txm + tym*tym + tzm*tzm, 1.0, 0.01, "unit tangent")
local x32, y32, z32 = PB.sample_slot(pub6, 32, 0.5)
near(x32, xm, 1e-4, "slot 32 x"); near(z32, zm, 1e-4, "slot 32 z")

-- Verify 2D VectorShape -> PathBus slot 6
VS.publish_to_pathbus(pub6, 6, {{{{0,0}},{{10,0}},{{10,20}},{{0,20}}}}, true)
local vx, vy = PB.sample_slot(pub6, 6, 0.5)
near(vx, 10, 0.05, "2D rect x"); near(vy, 20, 0.05, "2D rect y")

-- Verify legacy untagged formats (points, flat, eval) still work through single adapter
_G._AUL2_BUS.paths[21] = {{ points = {{{{0,0,0}}, {{100,200,300}}}} }}
local lx, ly, lz = PB.sample_slot(pub6, 21, 0.5)
near(lx, 50, 0.05, "legacy points x"); near(ly, 100, 0.05, "legacy points y"); near(lz, 150, 0.05, "legacy points z")
_G._AUL2_BUS.paths[22] = {{ flat = {{0,0,0, 40,80,120}}, stride = 3 }}
local fx, fy, fz = PB.sample_slot(pub6, 22, 0.5)
near(fx, 20, 0.05, "legacy flat x"); near(fz, 60, 0.05, "legacy flat z")
_G._AUL2_BUS.paths[23] = {{ eval = function(u) return u*10, u*20, u*30, 1, 0, 0 end }}
local ex, ey, ez = PB.sample_slot(pub6, 23, 0.5)
near(ex, 5, 0.05, "legacy eval x"); near(ez, 15, 0.05, "legacy eval z")

local function hook_draws(o, out)
    o.draw = function(x, y, z)
        if type(x) == "number" then out[#out+1] = {{x, y or 0, z or 0}} end
    end
    o.drawpoly = function(a, b, c, ...)
        if type(a) == "table" then
            for _, v in ipairs(a) do
                if type(v) == "table" and type(v[3]) == "number" then out[#out+1] = {{v[1] or 0, v[2] or 0, v[3]}} end
            end
        elseif type(a) == "number" and type(c) == "number" then
            out[#out+1] = {{a, b or 0, c}}
        end
    end
end

-- Verify full @粒子本体 (inline join_ep -> slot 1) and deferred @粒子本体 -> @発生パス -> @粒子出力 (slot 32) emission chains
-- Both must sample 3D PathBus coordinates (Z up to 300) rather than falling back to a flat circle (Z ~ 0)
do
    local o = make_actor(6, 0, 10, false)
    local drawn_pts = {{}}
    hook_draws(o, drawn_pts)
    run_sect([{eq}[\n{pbody_def}\n]{eq}], [{eq}[\n{pbody_body}\n]{eq}], o, {{
        p_defer = 2, p_pattern = 1, p_count = 16, p_speed = 0, p_stagger = 0, p_accel = 0,
        join_ep = 1, ep_shape = 6, ep_rad = 100,
    }})
    local max_z = 0
    for _, pt in ipairs(drawn_pts) do
        if math.abs(pt[3]) > max_z then max_z = math.abs(pt[3]) end
    end
    assert(#drawn_pts > 0 and max_z > 80, "粒子本体 did not emit along 3D PathBus (max_z=" .. tostring(max_z) .. ", n=" .. #drawn_pts .. ")")
end

do
    local o = make_actor(6, 0, 10, false)
    local drawn_pts = {{}}
    hook_draws(o, drawn_pts)
    run_sect([{eq}[\n{pbody_def}\n]{eq}], [{eq}[\n{pbody_body}\n]{eq}], o, {{
        p_defer = 1, p_pattern = 1, p_count = 16, p_speed = 0, p_stagger = 0, p_accel = 0,
    }})
    run_sect([{eq}[\n{epath_def}\n]{eq}], [{eq}[\n{epath_body}\n]{eq}], o, {{
        ep_polar = 0, ep_shape = 6, ep_path_slot = 32, ep_ox = 0, ep_oy = 0, ep_rad = 100,
    }})
    run_sect([{eq}[\n{pout_def}\n]{eq}], [{eq}[\n{pout_body}\n]{eq}], o, {{}})
    local max_z = 0
    for _, pt in ipairs(drawn_pts) do
        if math.abs(pt[3]) > max_z then max_z = math.abs(pt[3]) end
    end
    assert(#drawn_pts > 0 and max_z > 80, "粒子出力 did not emit along 3D PathBus slot 32 (max_z=" .. tostring(max_z) .. ", n=" .. #drawn_pts .. ")")
end

-- Verify P02 on Lens (@伸縮と変形 sd_mode=5, env_shape=5): frame 6 draws polygon warp, frame 7, wrong rid & ref reject stale path
do
    local polys6, polys7, polys_rid, polys_ref = 0, 0, 0, 0
    local o6 = make_actor(6, 0, 10, false); o6.drawpoly = function() polys6 = polys6 + 1 end
    run_sect([{eq}[\n{lens_def}\n]{eq}], [{eq}[\n{lens_body}\n]{eq}], o6, {{ sd_mode = 5, env_shape = 5, env_path = 5 }})
    local o7 = make_actor(7, 0, 10, false); o7.drawpoly = function() polys7 = polys7 + 1 end
    run_sect([{eq}[\n{lens_def}\n]{eq}], [{eq}[\n{lens_body}\n]{eq}], o7, {{ sd_mode = 5, env_shape = 5, env_path = 5 }})
    local orid = make_actor(6, 0, 11, false); orid.drawpoly = function() polys_rid = polys_rid + 1 end
    run_sect([{eq}[\n{lens_def}\n]{eq}], [{eq}[\n{lens_body}\n]{eq}], orid, {{ sd_mode = 5, env_shape = 5, env_path = 5 }})
    local oref = make_actor(6, 0, 10, true); oref.drawpoly = function() polys_ref = polys_ref + 1 end
    run_sect([{eq}[\n{lens_def}\n]{eq}], [{eq}[\n{lens_body}\n]{eq}], oref, {{ sd_mode = 5, env_shape = 5, env_path = 5 }})
    assert(polys6 > 0 and polys7 == 0 and polys_rid == 0 and polys_ref == 0,
        string.format("Lens P02 failed: f6=%d f7=%d rid=%d ref=%d", polys6, polys7, polys_rid, polys_ref))
end

-- Verify P02 on Motion (@Trackingライン適用 mode=1): frame 6 moves to path tip, frame 7 & wrong rid do NOT move
do
    local o6 = make_actor(6, 0, 10, false)
    run_sect([{eq}[\n{tapply_def}\n]{eq}], [{eq}[\n{tapply_body}\n]{eq}], o6, {{ tla_mode = 1, tla_slot = 5, tla_pos = 50, tla_rel = 0 }})
    local o7 = make_actor(7, 0, 10, false)
    run_sect([{eq}[\n{tapply_def}\n]{eq}], [{eq}[\n{tapply_body}\n]{eq}], o7, {{ tla_mode = 1, tla_slot = 5, tla_pos = 50, tla_rel = 0 }})
    local orid = make_actor(6, 0, 11, false)
    run_sect([{eq}[\n{tapply_def}\n]{eq}], [{eq}[\n{tapply_body}\n]{eq}], orid, {{ tla_mode = 1, tla_slot = 5, tla_pos = 50, tla_rel = 0 }})
    assert(math.abs(o6.oz) > 50 and o7.oz == 0 and orid.oz == 0,
        string.format("Motion TrackApply P02 failed: f6=%.2f f7=%.2f rid=%.2f", o6.oz, o7.oz, orid.oz))
end

-- Verify P02 strict current-pass isolation in Cloner and PathBus.current
-- (a) Frame 6 matches (scene=0, rid=10, ref=false)
local c6 = CL.compute_transforms(make_actor(6, 0, 10, false), {{layout=5, count=3, path_slot=5, center=false}})
near(c6[2].z, 166.99, 0.25, "frame 6 mid clone Z")
near(c6[3].z, 300.0, 0.25, "frame 6 end clone Z")

-- (b) Frame 7 without publisher -> MUST NOT inherit frame 6 Z! (falls back to flat line Z=0)
local c7 = CL.compute_transforms(make_actor(7, 0, 10, false), {{layout=5, count=3, path_slot=5, center=false}})
assert(PB.current(make_actor(7, 0, 10, false), 5) == nil, "frame 7 must reject stale path")
near(c7[2].z, 0.0, 1e-4, "frame 7 must not inherit Z")
near(c7[3].z, 0.0, 1e-4, "frame 7 end must not inherit Z")

-- (c) Different scene_id on frame 6 -> MUST reject
local c_sc = CL.compute_transforms(make_actor(6, 1, 10, false), {{layout=5, count=3, path_slot=5, center=false}})
near(c_sc[2].z, 0.0, 1e-4, "different scene must reject")

-- (d) Different rendering_id on frame 6 -> MUST reject
local c_rid = CL.compute_transforms(make_actor(6, 0, 11, false), {{layout=5, count=3, path_slot=5, center=false}})
near(c_rid[2].z, 0.0, 1e-4, "different rendering_id must reject")

-- (e) Reference frame on frame 6 -> MUST reject
local c_ref = CL.compute_transforms(make_actor(6, 0, 10, true), {{layout=5, count=3, path_slot=5, center=false}})
near(c_ref[2].z, 0.0, 1e-4, "reference_frame must reject")

-- (f) Scrub backward to frame 5 -> MUST reject; explicit cfg.path still works!
local c_rev = CL.compute_transforms(make_actor(5, 0, 10, false), {{layout=5, count=3, path_slot=5, center=false}})
near(c_rev[2].z, 0.0, 1e-4, "reverse scrub must reject stale")
local explicit_path = PB.build({{{{0,0,0}},{{0,0,400}}}}, {{is3d=true}})
local c_exp = CL.compute_transforms(make_actor(7, 1, 99, true), {{layout=5, count=3, path=explicit_path, center=false}})
near(c_exp[2].z, 200.0, 0.5, "explicit cfg.path preserved")

-- (g) Particle sample_slot on stale frame 7 / wrong scene / wrong rid / reference -> returns nil!
assert(PB.sample_slot(make_actor(7, 0, 10, false), 5, 0.5) == nil, "stale frame particle sample_slot must be nil")
assert(PB.sample_slot(make_actor(6, 1, 10, false), 5, 0.5) == nil, "wrong scene particle sample_slot must be nil")
assert(PB.sample_slot(make_actor(6, 0, 11, false), 5, 0.5) == nil, "wrong rid particle sample_slot must be nil")
assert(PB.sample_slot(make_actor(6, 0, 10, true), 5, 0.5) == nil, "reference frame particle sample_slot must be nil")

-- P1 Fix 4: Cross-scene & reference-frame PathBus partitioning + cross-VM global transport
do
    local g_vm = {{}}
    local sc0 = make_actor(20, 0, 42, false)
    local sc1 = make_actor(20, 1, 42, false)
    local sc0_ref = make_actor(20, 0, 42, true)
    PB.publish(sc0, 3, {{{{0,0,0}}, {{100,0,0}}}}, {{curve_type="polyline", global=g_vm}})
    PB.publish(sc1, 3, {{{{0,0,0}}, {{0,200,0}}}}, {{curve_type="polyline", global=g_vm}})
    PB.publish(sc0_ref, 3, {{{{0,0,0}}, {{0,0,300}}}}, {{curve_type="polyline", global=g_vm}})
    -- Scene 1 & reference_frame must NOT overwrite Scene 0 main pass!
    local e0 = PB.current(sc0, 3)
    local e1 = PB.current(sc1, 3)
    local er = PB.current(sc0_ref, 3)
    assert(e0 and e1 and er)
    local x0, y0, z0 = PB.sample(e0, 1.0)
    local x1, y1, z1 = PB.sample(e1, 1.0)
    local xr, yr, zr = PB.sample(er, 1.0)
    near(x0, 100, 0.1, "sc0 x"); near(y0, 0, 0.1, "sc0 y")
    near(y1, 200, 0.1, "sc1 y"); near(x1, 0, 0.1, "sc1 x")
    near(zr, 300, 0.1, "ref z"); near(xr, 0, 0.1, "ref x")

    -- Simulate separate Lua VM (.cam2 vs .obj2): clear _G._AUL2_BUS, read via global
    _G._AUL2_BUS = nil
    local vm0 = PB.current(sc0, 3, g_vm)
    local vm1 = PB.current(sc1, 3, g_vm)
    local vmr = PB.current(sc0_ref, 3, g_vm)
    assert(vm0 and vm1 and vmr, "cross-VM global PathBus lookup failed")
    local gx0 = PB.sample(vm0, 1.0)
    local _, gy1 = PB.sample(vm1, 1.0)
    local _, _, gzr = PB.sample(vmr, 1.0)
    near(gx0, 100, 0.2, "vm sc0 x"); near(gy1, 200, 0.2, "vm sc1 y"); near(gzr, 300, 0.2, "vm ref z")
    assert(PB.current(make_actor(21, 0, 42, false), 3, g_vm) == nil, "vm stale frame rejected")
    assert(PB.current(make_actor(20, 0, 43, false), 3, g_vm) == nil, "vm wrong rid rejected")
end

-- P1 Fix 12: @移動軌跡線 Scene 1 cam_targets_by_scene, reference_frame isolation & backward seek
do
    local srt = require("aul2_lib.spline_rt")
    _G._AUL2_BUS = {{ cam_targets_by_scene = {{}} }}
    _G._AU2_TRAIL_HIST = {{}}
    local function step_trail(fr, scene, is_ref, tx_val)
        local o = make_actor(fr, scene, 77, is_ref)
        o.layer, o.effect_id, o.id = 4, 1, 4
        local sk = is_ref and ("ref_"..scene) or scene
        _G._AUL2_BUS.cam_targets_by_scene[sk] = _G._AUL2_BUS.cam_targets_by_scene[sk] or {{}}
        _G._AUL2_BUS.cam_targets_by_scene[sk][2] = {{
            x=tx_val, y=0, z=0, scene_id=scene, reference=is_ref, frame_abs=fr, batch=77
        }}
        srt.run_trail(o, {{src_mode=1, bus_slot=2, trail_len=16, head_w=10, tail_w=2, taper_pow=1, halo_amt=0, halo_sc=2, orb_rad=100, orb_spd=1, jitter_amp=0, trail_cols="{{0xffffff}}", head_dot=0}})
        local key = (is_ref and "ref:" or "") .. tostring(scene) .. ":4:1:4:0"
        return _G._AU2_TRAIL_HIST[key]
    end
    step_trail(1, 1, false, 10)
    step_trail(2, 1, false, 20)
    local st3 = step_trail(3, 1, false, 30)
    assert(st3 and #st3.pts == 3 and math.abs(st3.pts[1][1] - 30) < 1e-4, "Scene 1 trail must read cam_targets_by_scene")
    -- Reference frame pass must not corrupt main pass history
    step_trail(3, 1, true, 999)
    assert(#st3.pts == 3 and math.abs(st3.pts[1][1] - 30) < 1e-4, "ref pass must not mutate main trail")
    -- Short backward seek to frame 2 trims frame 3 while keeping frames 2 & 1
    local st2 = step_trail(2, 1, false, 20)
    assert(st2 and #st2.pts == 2 and math.abs(st2.pts[1][1] - 20) < 1e-4 and math.abs(st2.pts[2][1] - 10) < 1e-4,
        "backward seek should preserve older trail history, got n="..tostring(st2 and #st2.pts))
end

return "P01_P02_OK"
"""
    res = _run_luajit_timed(lua, timeout_s=15.0)
    assert res == "P01_P02_OK", res
    print("P01 & P02 PathBus unification + strict pass isolation: OK")


if __name__ == "__main__":
    test_a01_face_particle_morph_finite_bounds()
    test_p01_p02_pathbus_and_isolation()
    print("ALL BATCH 1 P0 TESTS PASSED!")

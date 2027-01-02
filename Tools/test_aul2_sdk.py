"""Verify the third-party Lua SDK facade and all Examples/SDK_Samples in both installed and absent modes."""
from pathlib import Path
import verify_all as v

ROOT = Path(__file__).resolve().parents[1]
SCRIPTS = ROOT / "Script"
SDK_SAMPLES_DIR = ROOT / "Examples" / "SDK_Samples"

EXPECTED_SAMPLES = [
    "01_SDK_FastBlurGlow.anm2",
    "02_SDK_BatchRingCards.anm2",
    "03_SDK_3DLightProject.anm2",
    "04_SDK_AudioReactiveMask.anm2",
]


def run_case(lua_body: str, label: str) -> None:
    vm = v.LuaJITVM(v.find_luajit_dll(None))
    try:
        ok, msg = vm.run(lua_body, label)
        if not ok:
            raise RuntimeError(f"{label} failed: {msg}")
        print(msg)
    finally:
        vm.close()


def _test_sdk_samples(mock_host: str, sdk_src: str, core_src: str) -> None:
    for fname in EXPECTED_SAMPLES:
        spath = SDK_SAMPLES_DIR / fname
        if not spath.is_file():
            raise FileNotFoundError(f"Missing SDK sample script: {spath}")
        raw = spath.read_bytes()
        if raw.startswith(b"\xef\xbb\xbf"):
            raise AssertionError(f"{fname} must be UTF-8 without BOM")
        if b"\r\n" in raw:
            raise AssertionError(f"{fname} must use LF line endings")
        sample_src = raw.decode("utf-8")

        for sdk_present in (True, False):
            mode_tag = "sdk_present" if sdk_present else "sdk_absent"
            # Test default (0), boundary (1), and NaN/Inf fuzz (2) control values
            for fuzz_mode in (0, 1, 2):
                inits, _ = v._parse_header_bindings(sample_src, fuzz_mode)
                bound_body = v._bind_host_controls(sample_src)

                preload_lines = [mock_host]
                if sdk_present:
                    preload_lines.append(f'package.preload["aul2box"] = assert(loadstring([====[{core_src}]====]))')
                    preload_lines.append(f'package.preload["aul2_sdk"] = assert(loadstring([====[{sdk_src}]====]))')
                else:
                    preload_lines.append('package.preload["aul2box"] = function() error("not installed") end')
                    preload_lines.append('package.preload["aul2_sdk"] = function() error("not installed") end')

                harness = r"""
local _effects, _polys, _copies, _gpu_ops = {}, 0, {}, {}
obj = __aul2_make_obj(12, 120, 0.4, 2.0, false)
obj.w, obj.h = 320, 180
obj.scene_id, obj.frame, obj.frame_s = 0, 12, 0
obj.effect = function(name, ...)
    _effects[#_effects + 1] = name
    if name=="領域拡張" then
        local p={...}
        obj.w,obj.h=obj.w+p[6]+p[8],obj.h+p[2]+p[4]
    end
end
obj.drawpoly = function(verts, stride, alpha)
    assert(type(verts) == "table" and stride == 4 and #verts >= 4)
    _polys = _polys + 1
end
obj.copybuffer = function(dst, src)
    _copies[#_copies + 1] = { dst = dst, src = src }
    return true
end
obj.getinfo = function(k)
    if k == "rendering_id" then return 7 end
    if k == "bpm" then return 128 end
    if k == "script_path" then return "" end
    return false
end
obj.getoption = function(k)
    if k == "camera_mode" then return 2 end
    if k == "camera_param" then
        return { x = 0, y = 0, z = -1024, tx = 0, ty = 0, tz = 0, ux = 0, uy = -1, uz = 0, rz = 0, d = 1024 }
    end
    return 0
end
obj.module = function(name)
    if name == "Mesh3D" then
        return {
            get_depth_camera = function(sid, of, rid, ref)
                return { x = 0, y = 0, z = -1024, tx = 0, ty = 0, tz = 0, ux = 0, uy = -1, uz = 0, rz = 0, d = 1024, editing = 1 }
            end
        }
    end
    return nil
end
global = { Aul2Box_flare_1 = "0:12:7:0|0,100,-50,200,0,1,0,1,0.9,0.8,1.5,60,0,0,0" }
"""
                if sdk_present:
                    harness += r"""
local B = require("aul2box")
B.opt.native = function(host) assert(host==obj); return {} end
B.opt.gpu_fast = function(op, params)
    _gpu_ops[#_gpu_ops + 1] = op
    return true, "perfopt_native"
end
B.frame_audio_level = function(o, band) return 0.65 end
B.media_tempo = function(o) return 0, 128 end
"""

                # Verify sample behavior on default controls (fuzz_mode == 0)
                checks = ""
                if fuzz_mode == 0:
                    if fname == "01_SDK_FastBlurGlow.anm2":
                        if sdk_present:
                            checks = 'assert(#_gpu_ops == 2 and _gpu_ops[1] == "blur" and _gpu_ops[2] == "glow", "expected PerfOpt blur+glow")'
                        else:
                            checks = 'assert(#_effects == 2 and _effects[1] == "ぼかし" and _effects[2] == "発光", "expected vanilla blur+glow fallback")'
                    elif fname == "02_SDK_BatchRingCards.anm2":
                        checks = 'assert(_polys >= 1, "expected batched drawpoly submission")'
                    elif fname == "03_SDK_3DLightProject.anm2":
                        if sdk_present:
                            # Light slot 1 is at (100, -50, 200) -> projects to non-zero ox, oy
                            checks = 'assert(math.abs(obj.ox) > 1 and math.abs(obj.oy) > 1 and obj.alpha > 0, "expected projected light position")'
                        else:
                            # Fallback manual XYZ is (0, -120, 200) -> projects to non-zero oy
                            checks = 'assert(math.abs(obj.oy) > 1 and obj.alpha > 0, "expected fallback 3D projection")'
                    elif fname == "04_SDK_AudioReactiveMask.anm2":
                        # Also exercise role=1 (read & audio-react) right after role=0 (publish)
                        checks = """
assert(#_copies == 1 and _copies[1].dst == "cache:aul2_sdk_audio_mask_1", "expected publish copybuffer")
role = 1
assert(loadstring([====[""" + bound_body + """]====]))()
assert(#_copies == 2 and _copies[2].src == "cache:aul2_sdk_audio_mask_1", "expected read copybuffer")
assert(obj.zoom > 1.0, "expected audio/BPM zoom modulation")
"""

                lua_code = "\n".join([
                    *preload_lines,
                    harness,
                    inits,
                    "local _chunk = assert(loadstring([====[\n" + bound_body + "\n]====], '=" + fname + "'))",
                    "_chunk()",
                    checks,
                    f'return "{fname} [{mode_tag}, fuzz={fuzz_mode}] passed"',
                ])
                run_case(lua_code, f"{fname}:{mode_tag}:fuzz{fuzz_mode}")


def main() -> None:
    sdk_src = (SCRIPTS / "aul2_sdk.lua").read_text(encoding="utf-8-sig")
    core_src = (SCRIPTS / "aul2box.lua").read_text(encoding="utf-8-sig")
    mock_host = v._build_mock_host_lua(SCRIPTS)

    # 1. Standalone fallback mode (aul2box NOT installed)
    standalone = "\n".join([
        mock_host,
        'package.preload["aul2box"] = function() error("not installed") end',
        f'package.preload["aul2_sdk"] = assert(loadstring([====[{sdk_src}]====]))',
        r"""
local aul2 = require("aul2_sdk")
assert(aul2.api_version == 1 and aul2.version == "1.0.0")
assert(aul2.available() == false)
assert(aul2.has("math") == true and aul2.has("batch") == true and aul2.has("perfopt") == false)

local effects, polys = {}, 0
local o = __aul2_make_obj(5, 60, 0.2, 1.0, false)
o.w, o.h = 320, 180
o.effect = function(name, ...) effects[#effects + 1] = {name, ...} end
o.drawpoly = function(verts, stride, alpha)
    assert(stride == 4 and #verts == 8 and alpha == 0.75)
    polys = polys + 1
end

assert(aul2.fx.blur(o, 48) == false and #effects == 1 and effects[1][1] == "ぼかし")
assert(aul2.fx.glow(o, {intensity = 1.2, radius = 20}) == false and effects[2][1] == "発光")
assert(aul2.fx.outline(o, {width = 6, color = 0x112233}) == false and effects[3][1] == "縁取り")
assert(aul2.fx.chromakey(o, {key_color = 0x00ff00}) == false and effects[4][1] == "クロマキー")
assert(aul2.fx.noise(o, {strength = 0.2}) == false and effects[5][1] == "ノイズ")
assert(aul2.fx.stats(o) == nil)

local q = aul2.batch.quads(o, 8)
q:add_rect(0, 0, 0, 40, 20, 0):add_rect(50, 10, 0, 20, 20, 45)
assert(q:count() == 2)
assert(q:flush(0.75) == false and polys == 1 and q:count() == 0)

assert(aul2.math.clamp(0/0, 2, 10) == 2)
assert(aul2.math.clamp(15, 2, 10) == 10)
assert(math.abs(aul2.math.lerp(10, 20, 0.25) - 12.5) < 1e-12)
assert(math.abs(aul2.math.smoothstep(0, 1, 0.5) - 0.5) < 1e-12)
local lut = aul2.math.bezier_lut(0.25, 0.1, 0.25, 1.0, 16)
assert(#lut == 16 and lut[16] == 1.0 and lut[8] > 0.5)
assert(aul2.math.rand01(1, 2, 3) == aul2.math.rand01(1, 2, 3))
assert(aul2.audio.level(o, 5) == 0.0 and aul2.audio.bpm(o) == nil)
assert(aul2.mem.slot("demo 1") == "cache:aul2_sdk_demo_1")
assert(aul2.mem.publish(o, "demo") == true and aul2.mem.read(o, "demo") == true)
return "aul2_sdk standalone fallback mode passed"
""",
    ])
    run_case(standalone, "aul2_sdk_standalone")

    # 2. Installed Aul2Box mode (with edit-view camera sync & native dispatch hooks)
    installed = "\n".join([
        mock_host,
        f'package.preload["aul2box"] = assert(loadstring([====[{core_src}]====]))',
        f'package.preload["aul2_sdk"] = assert(loadstring([====[{sdk_src}]====]))',
        r"""
local aul2 = require("aul2_sdk")
local B = require("aul2box")
assert(aul2.available() == true and aul2.runtime() == B)
assert(aul2.has("fx") == true and aul2.has("audio") == true)

-- Verify edit-view camera_mode == 2 sync via Mesh3D.get_depth_camera
local o = __aul2_make_obj(3, 60, 0.1, 1.0, false)
B.media_tempo = function(_, src, layer) return layer or 0, src == 2 and 220 or 128 end
assert(aul2.audio.bpm(o) == 128 and aul2.audio.bpm(o, 2, 17) == 220)
B.media_tempo = function() return 17.5, 0/0 end
assert(aul2.audio.bpm(o) == nil)
o.scene_id, o.frame, o.frame_s = 0, 3, 0
o.getinfo = function(k) return k == "rendering_id" and 42 or false end
o.getoption = function(k)
    if k == "camera_mode" then return 2 end
    if k == "camera_param" then return {x=0,y=0,z=-1000,tx=0,ty=0,tz=0,d=1000} end
end
o.module = function(name)
    if name == "Mesh3D" then
        return {get_depth_camera = function(sid, of, rid, ref)
            assert(sid == 0 and of == 3 and rid == 42 and ref == 0)
            return {x=1000,y=0,z=0,tx=0,ty=0,tz=0,ux=0,uy=-1,uz=0,rz=0,d=1000,editing=1}
        end}
    end
end
assert(aul2.has("mesh3d", o) == true)
local cam = aul2.scene.camera(o)
assert(cam and cam.editing == 1 and cam.mode == 2 and cam.x == 1000)

global = {Aul2Box_flare_1 = "0:3:42:0|0,0,0,200,0,1,0,1,0.5,0.25,2,60,0,0,0"}
local light = aul2.scene.light(o, 1)
assert(light and light.z == 200 and light.power == 2)
local sx, sy, depth_m = aul2.scene.project(o, light.x, light.y, light.z, cam)
assert(math.abs(sx - 200) < 1e-6 and math.abs(sy) < 1e-6 and math.abs(depth_m - 1000/256) < 1e-6)

-- Verify native PerfOpt delegation hook
local seen_op = nil
local before_w,before_h=o.w,o.h
-- The SDK checks that the caller's host can expand the object before dispatch.
B.opt.native=function(host) assert(host==o); return {} end
o.effect=function(name,...)
    if name=="領域拡張" then
        local p={...}
        o.w,o.h=o.w+p[6]+p[8],o.h+p[2]+p[4]
    end
end
B.opt.gpu_fast = function(op, params)
    seen_op = op
    if op == "stats" then return true, "perfopt_native", {mean = 0.5} end
    return true, "perfopt_native"
end
assert(aul2.fx.blur(o, 32) == true and seen_op == "blur")
assert(o.w==before_w+128 and o.h==before_h+128)
assert(aul2.fx.blur(o, 4) == false) -- below 16px threshold skips native overhead
assert(aul2.fx.blur(o, 4, {force = true}) == true)
local padded_w,padded_h=o.w,o.h
o.copybuffer=function(dst,src)
    if dst=="object" and src=="cache:__aul2_sdk_prepad" then o.w,o.h=padded_w,padded_h end
end
local old_fast=B.opt.gpu_fast
B.opt.gpu_fast=function() return false end
assert(not aul2.fx.blur(o, 28))
assert(o.w==padded_w and o.h==padded_h, "failed dispatch must restore the input")
B.opt.gpu_fast=old_fast
local st = aul2.fx.stats(o, 0.05)
assert(st and st.mean == 0.5)

return "aul2_sdk installed mode passed"
""",
    ])
    run_case(installed, "aul2_sdk_installed")

    # 3. aul2.wrap(obj[, opts]) SDK Fusion tests (both standalone fallback & installed accelerated modes)
    wrap_standalone = "\n".join([
        mock_host,
        'package.preload["aul2box"] = function() error("not installed") end',
        f'package.preload["aul2_sdk"] = assert(loadstring([====[{sdk_src}]====]))',
        r"""
local aul2 = require("aul2_sdk")
local effects, polys, copies, shaders = {}, 0, {}, {}
local raw_o = __aul2_make_obj(5, 60, 0.2, 1.0, false)
raw_o.w, raw_o.h = 320, 180
raw_o.ox, raw_o.oy = 1, 2
raw_o.effect = function(name, ...) effects[#effects + 1] = { name, ... } end
raw_o.drawpoly = function(verts, stride, alpha)
    assert(stride == 4 and #verts == 4 and alpha == 0.5)
    polys = polys + 1
end
raw_o.copybuffer = function(dst, src)
    copies[#copies + 1] = { dst = dst, src = src }
    return true
end
raw_o.pixelshader = function(name, dst, src)
    shaders[#shaders + 1] = { name = name, dst = dst, src = src }
    return true
end
raw_o.getoption = function(k)
    if k == "camera_mode" then return 1 end
    if k == "camera_param" then
        return { x = 0, y = 0, z = -1024, tx = 0, ty = 0, tz = 0, ux = 0, uy = -1, uz = 0, rz = 0, d = 1024 }
    end
    return 0
end

-- Property read/write transparency & unwrap
local w = aul2.wrap(raw_o)
assert(aul2.unwrap(w) == raw_o)
assert(aul2.unwrap(aul2.wrap(w)) == raw_o)
assert(w.w == 320 and w.h == 180 and w.ox == 1 and w.oy == 2)
w.ox = 42
w.oy = -15
assert(raw_o.ox == 42 and raw_o.oy == -15 and w.ox == 42 and w.oy == -15)
w.ox = 99
assert(raw_o.ox == 99 and w.ox == 99)

-- Direct vanilla method passthrough
w.effect("単色化", "色", 0xff0000)
assert(#effects == 1 and effects[1][1] == "単色化")

-- Bound SDK convenience methods (standalone fallback)
assert(w:blur(32) == false and effects[2][1] == "ぼかし")
assert(w:glow({ intensity = 1.0, radius = 12 }) == false and effects[3][1] == "発光")
assert(w:outline({ width = 4, color = 0x112233 }) == false and effects[4][1] == "縁取り")
assert(w:chromakey({ key_color = 0x00ff00 }) == false and effects[5][1] == "クロマキー")
assert(w:noise({ strength = 0.2 }) == false and effects[6][1] == "ノイズ")
assert(w:resize({ scale = 2.0 }) == false)
assert(w:stats(0.05) == nil)
assert(w:audio_level(2) == 0.0 and w:bpm() == nil)
assert(w:publish("wrap_s") == true and copies[#copies].dst == "cache:aul2_sdk_wrap_s")
assert(w:read("wrap_s") == true and copies[#copies].src == "cache:aul2_sdk_wrap_s")

local pp = w:pingpong("cache:wa", "cache:wb")
pp:begin("object")
pp:pixelshader("ps_demo", { 1 })
pp:finish("object")
assert(#shaders == 1 and shaders[1].name == "ps_demo")

local q = w:quads(4)
q:add_rect(0, 0, 0, 20, 10, 0)
assert(q:flush(0.5) == false and polys == 1)

local cam = w:camera()
assert(cam and cam.d == 1024 and cam.mode == 1)
local sx, sy, dm = w:project(100, -50, 0, cam)
assert(math.abs(sx - 100) < 1e-6 and math.abs(sy + 50) < 1e-6 and dm > 0)

-- Passing wrapped proxy back into functional aul2.fx.* API unwraps cleanly
assert(aul2.fx.blur(w, 24) == false and effects[#effects][1] == "ぼかし")

-- Accelerate=true in standalone mode cleanly falls back to vanilla effect() with exact original args
local wa = aul2.wrap(raw_o, { accelerate = true })
local before_n = #effects
wa.effect("ぼかし", "範囲", 40, "サイズ固定", 1)
assert(#effects == before_n + 1 and effects[#effects][1] == "ぼかし" and effects[#effects][3] == 40)
return "aul2.wrap standalone fallback passed"
""",
    ])
    run_case(wrap_standalone, "aul2_wrap_standalone")

    wrap_accel = "\n".join([
        mock_host,
        f'package.preload["aul2box"] = assert(loadstring([====[{core_src}]====]))',
        f'package.preload["aul2_sdk"] = assert(loadstring([====[{sdk_src}]====]))',
        r"""
local aul2 = require("aul2_sdk")
local B = require("aul2box")

local raw_o = __aul2_make_obj(4, 60, 0.1, 1.0, false)
raw_o.w, raw_o.h = 320, 180
raw_o.scene_id, raw_o.frame, raw_o.frame_s = 0, 4, 0
local vanilla_calls, gpu_ops = {}, {}
raw_o.effect = function(name, ...)
    if name == "領域拡張" then
        local p = { ... }
        raw_o.w, raw_o.h = raw_o.w + p[6] + p[8], raw_o.h + p[2] + p[4]
        return
    end
    vanilla_calls[#vanilla_calls + 1] = { name, ... }
end
raw_o.copybuffer = function() return true end
raw_o.getinfo = function(k) return k == "rendering_id" and 99 or false end
raw_o.getoption = function(k)
    if k == "camera_mode" then return 2 end
    if k == "camera_param" then return { x = 0, y = 0, z = -1000, tx = 0, ty = 0, tz = 0, d = 1000 } end
    return 0
end
raw_o.module = function(name)
    if name == "Mesh3D" then
        return {
            get_depth_camera = function(sid, of, rid, ref)
                assert(sid == 0 and of == 4 and rid == 99 and ref == 0)
                return { x = 500, y = 0, z = -800, tx = 0, ty = 0, tz = 0, ux = 0, uy = -1, uz = 0, rz = 0, d = 1000, editing = 1 }
            end
        }
    end
end
global = { Aul2Box_flare_1 = "0:4:99:0|0,0,0,100,0,1,0,1,0.5,0.25,2,60,0,0,0" }

B.opt.native = function(host) assert(host == raw_o); return {} end
B.opt.gpu_fast = function(op, params)
    gpu_ops[#gpu_ops + 1] = { op = op, params = params }
    if op == "stats" then return true, "perfopt_native", { mean = 0.42 } end
    return true, "perfopt_native"
end
B.frame_audio_level = function(o, band) assert(o == raw_o); return 0.75 end
B.media_tempo = function(o) assert(o == raw_o); return 0, 140 end

local w = aul2.wrap(raw_o, { accelerate = true })

-- Transparent acceleration of compatible vanilla effects
w.effect("ぼかし", "範囲", 32, "サイズ固定", 1)
w.effect("発光", "強さ", 100, "拡散", 64, "しきい値", 80, "サイズ固定", 1)
w.effect("縁取り", "サイズ", 5, "ぼかし", 0, "縁色の設定", 0x224466)
w.effect("クロマキー", "色相範囲", 30, "彩度範囲", 30, "色の設定", 0x00ff00)
w.effect("ノイズ", "強さ", 25)
assert(#gpu_ops == 5)
assert(gpu_ops[1].op == "blur" and gpu_ops[1].params.radius == 32)
assert(gpu_ops[2].op == "glow" and gpu_ops[2].params.radius == 16)
assert(gpu_ops[3].op == "outline" and gpu_ops[3].params.width == 5)
assert(gpu_ops[4].op == "chromakey" and gpu_ops[4].params.key_color == 0x00ff00)
assert(gpu_ops[5].op == "noise" and math.abs(gpu_ops[5].params.strength - 0.25) < 1e-9)
assert(#vanilla_calls == 0)

-- Incompatible options & other effects pass straight through to vanilla raw_o.effect
w.effect("ぼかし", "範囲", 8, "サイズ固定", 1) -- below 16px threshold
w.effect("縁取り", "サイズ", 5, "ぼかし", 10) -- non-zero blur
w.effect("ノイズ", "強さ", 25, "速度X", 50) -- extra option
w.effect("単色化", "色", 0xffffff) -- unrelated effect
assert(#vanilla_calls == 4 and #gpu_ops == 5)
assert(vanilla_calls[1][1] == "ぼかし" and vanilla_calls[2][1] == "縁取り")
assert(vanilla_calls[3][1] == "ノイズ" and vanilla_calls[4][1] == "単色化")

-- Transparent camera_param enrichment when camera_mode == 2
local cp = w.getoption("camera_param")
assert(cp and cp.editing == 1 and cp.x == 500 and cp.mode == 2)
assert(w.getoption("camera_mode") == 2)

-- Bound methods on accelerated proxy
assert(w:audio_level(1) == 0.75 and w:bpm() == 140)
local lt = w:light(1)
assert(lt and lt.z == 100 and lt.power == 2)
local st = w:stats(0.02)
assert(st and st.mean == 0.42)
return "aul2.wrap accelerated mode passed"
""",
    ])
    run_case(wrap_accel, "aul2_wrap_accel")

    # 4. Runnable third-party SDK sample scripts (both SDK-present & SDK-absent fallback + NaN/Inf fuzz)
    _test_sdk_samples(mock_host, sdk_src, core_src)


if __name__ == "__main__":
    main()

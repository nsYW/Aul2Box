"""LuaJIT + FXC regression tests for @陰関数曲面, @法線反射 (studio mode), and @二画面レンズ合成."""
from pathlib import Path
import re
import perfopt_cli
import verify_all as v

ROOT = Path(__file__).resolve().parents[1]
SCRIPT = ROOT / "Script"


def main():
    proj = SCRIPT / "[Aul2Box_Pack]" / "@Aul2Box_Projection.anm2"
    sections = dict(v.split_bundle(proj.read_text(encoding="utf8"), proj.stem))
    for name in ("法線反射", "陰関数曲面", "二画面レンズ合成"):
        assert name in sections, f"missing section {name}"

    # 0) Static Script2 contract audit
    for name in ("法線反射", "陰関数曲面", "二画面レンズ合成"):
        errs = []
        v._audit_script2_static_contracts(str(proj), name, sections[name], errs)
        assert not errs, f"Static contract errors for {name}: {errs}"

    # 1) Compile HLSL shaders via FXC if available
    fxc = perfopt_cli.find_fxc()
    if fxc:
        for name in ("法線反射", "陰関数曲面"):
            for sh_name, sh_code in re.findall(r"--\[\[pixelshader@([^:\]]+):(.*?)\]\]", sections[name], re.S):
                res = perfopt_cli.compile_hlsl_fxc(fxc, (str(proj), 1, "pixelshader", sh_name, sh_code))
                assert res.compiled, f"FXC failed for {name}/{sh_name}: {res.error_msg}"

    # 2) Verify all 4 language packs cover new keys
    for loc in ("Default", "简体中文", "English", "한국어"):
        txt = (ROOT / "Language" / f"{loc}.Aul2Box_Pack.aul2").read_text(encoding="utf8")
        for key in ("陰関数曲面@Aul2Box_Projection=", "二画面レンズ合成@Aul2Box_Projection=",
                    "[陰関数曲面@Aul2Box_Projection]", "[二画面レンズ合成@Aul2Box_Projection]",
                    "スタジオ照明=", "棚灯="):
            assert key in txt, f"{loc} missing {key}"

    # 3) Run LuaJIT functional checks (families, outmodes, studio mode 0/1, dual-slot fallback, extremes)
    parts = [v._build_mock_host_lua(SCRIPT)]
    parts.append(f'package.preload.aul2box=assert(loadstring([====[{(SCRIPT / "aul2box.lua").read_text(encoding="utf8")}]====]))')
    parts.append(f'package.preload.aul2_geometry_support=assert(loadstring([====[{(SCRIPT / "[Aul2Box_Pack]" / "aul2_geometry_support.lua").read_text(encoding="utf8")}]====]))')
    for var, sec in (("surf", "陰関数曲面"), ("refl", "法線反射"), ("dual", "二画面レンズ合成")):
        init, _ = v._parse_header_bindings(sections[sec], 0)
        parts.append(f'local {var}_def=assert(loadstring([====[{init}]====]))')
        parts.append(f'local {var}_run=assert(loadstring([====[{v._bind_host_controls(sections[sec])}]====],"{sec}"))')

    parts.append(r"""
local B = require("aul2box")
local function run_sec(def, fn, overrides, extra_obj)
    local o = __aul2_make_obj(12, 120, 0.2, 2.0, false)
    o.w, o.h = 1920, 1080
    local calls = {}
    o.pixelshader = function(name, dst, src, cb, blend, edge)
        for i = 1, #cb do assert(cb[i] == cb[i] and math.abs(cb[i]) < math.huge, "non-finite cb["..i.."]") end
        calls[#calls+1] = {name=name, dst=dst, src=src, cb=cb, blend=blend, edge=edge}
    end
    if extra_obj then for k, val in pairs(extra_obj) do o[k] = val end end
    local env = setmetatable({obj=o, global={}}, {__index=_G})
    setfenv(def, env)()
    for k, val in pairs(overrides or {}) do env[k] = val end
    setfenv(fn, env)()
    return calls, o
end

-- Test all 5 implicit families & 3 outmodes + NaN/extreme guards
for fam = 0, 4 do
    for om = 0, 2 do
        local c = run_sec(surf_def, surf_run, {family=fam, outmode=om, cw=640, ch=480, tubeStep=-0.015, inner=0.35})
        assert(#c == 1 and c[1].name == "abxSurfaceNormals" and #c[1].cb == 24)
        assert(c[1].cb[3] == fam and c[1].cb[4] == om)
    end
end
local c_nan = run_sec(surf_def, surf_run, {radius=0/0, steps=9999, angle=-50, cw=0/0})
assert(#c_nan == 1 and c_nan[1].cb[1] == 1080 and c_nan[1].cb[19] == 160)

-- Test Normal Reflection mode 0 (pearl) vs mode 1 (high-contrast studio)
local r0 = run_sec(refl_def, refl_run, {studio=0})
assert(#r0 == 1 and r0[1].cb[4] == 0)
local r1 = run_sec(refl_def, refl_run, {studio=1, envslot=0})
assert(#r1 == 1 and r1[1].cb[4] == 1)

-- Test Dual-slot Lens Slide with real slots, swapped slots, and boundary fallback (slotB missing at p=0)
local old_shared = B.bus.shared_texture
B.bus.shared_texture = function(_, _, slot)
    if slot == 25 then return "cache:aul2_buf_25" end
    if slot == 26 then return "cache:aul2_buf_26" end
    return nil
end
local d1 = run_sec(dual_def, dual_run, {slotA=25, slotB=26, progress=35, lens=4, stretchDir=1, axis=30})
assert(#d1 == 1 and d1[1].name == "scn_lens_slide@レンズスライド@Aul2Box_Transition" and #d1[1].cb == 28)
assert(d1[1].src[1] == "cache:aul2_buf_25" and d1[1].src[2] == "cache:aul2_buf_26")
assert(math.abs(d1[1].cb[26] - math.cos(math.rad(30))) < 1e-5)

-- Boundary fallback: slotB missing at progress=0 -> falls back to slotA instead of skipping draw
local d2 = run_sec(dual_def, dual_run, {slotA=25, slotB=99, progress=0})
assert(#d2 == 1 and d2[1].src[1] == "cache:aul2_buf_25" and d2[1].src[2] == "cache:aul2_buf_25")

-- Boundary fallback: slotA missing at progress=100 -> falls back to slotB
local d3 = run_sec(dual_def, dual_run, {slotA=99, slotB=26, progress=100})
assert(#d3 == 1 and d3[1].src[1] == "cache:aul2_buf_26" and d3[1].src[2] == "cache:aul2_buf_26")

-- Mid-transition with missing slot -> safely no-ops
local d4 = run_sec(dual_def, dual_run, {slotA=25, slotB=99, progress=50})
assert(#d4 == 0)

B.bus.shared_texture = old_shared
return "Implicit surfaces, studio lighting & dual-slot lens slide: OK"
""")

    vm = v.LuaJITVM(v.find_luajit_dll(None))
    try:
        ok, msg = vm.run("\n".join(parts), "implicit_lens_slide")
        if not ok:
            raise RuntimeError(msg)
        print(msg)
    finally:
        vm.close()


if __name__ == "__main__":
    main()

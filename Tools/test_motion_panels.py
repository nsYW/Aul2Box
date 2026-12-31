"""Compare motion, drawing and shader calls in the real LuaJIT scripts across easing modes."""

from pathlib import Path
import re

import verify_all as v
from test_entrance import check_visibility


SCRIPT = Path(__file__).resolve().parents[1] / "Script"
PACK = SCRIPT / "[Aul2Box_Pack]"
BUNDLES = ("Motion.anm2", "Text.anm2", "Transition.scn2", "Camera.cam2", "Layout3D.anm2", "Text3D.obj2")

# Static / non-time-driven effects whose redundant internal easing panels were removed
SLIMMED_STATIC = {
    "Light.anm2": ("3D光源", "体積光線"),
    "LayerBus.anm2": ("共有バッファ",),
    "Utility.anm2": ("スロット切替", "間引と素数"),
    "Text.anm2": ("切抜枠文字", "TA空間場"),
}

# Curated genuinely time-driven animated effects that MUST retain 動きの緩急
KEPT_TIMED = {
    "Motion.anm2": ("カード折紙", "周回と軌道", "弾幕と追向", "枠と輪郭"),
    "GFX.obj2": ("分岐稲妻", "動的図形", "時計と図表", "紙飛行機", "魔法陣HUD"),
    "Model3D.obj2": ("3Dトンネル", "立体モデル"),
    "Light.anm2": ("光刃",),
    "Text.anm2": ("文字アニメーション",),
}


def verify_curated_easing_contracts():
    for bundle, names in SLIMMED_STATIC.items():
        path = PACK / ("@Aul2Box_" + bundle)
        sections = dict(v.split_bundle(path.read_text(encoding="utf-8"), path.stem))
        for name in names:
            assert name in sections, f"missing slimmed section {bundle}:{name}"
            body = sections[name]
            assert "--group@grp_easing:" not in body and "動きの緩急" not in body, (
                f"slimmed static effect still exposes 動きの緩急: {bundle}:{name}"
            )
            assert "--select@ease_mode:" not in body and "--hide@ease_" not in body, (
                f"slimmed static effect has dangling easing directives: {bundle}:{name}"
            )
    for bundle, names in KEPT_TIMED.items():
        path = PACK / ("@Aul2Box_" + bundle)
        sections = dict(v.split_bundle(path.read_text(encoding="utf-8"), path.stem))
        for name in names:
            assert name in sections, f"missing timed section {bundle}:{name}"
            body = sections[name]
            assert "--group@grp_easing:" in body and "動きの緩急" in body, (
                f"kept time-driven effect lost 動きの緩急: {bundle}:{name}"
            )


def program():
    verify_curated_easing_contracts()
    yield v._build_mock_host_lua(SCRIPT)
    lib = (SCRIPT / "aul2box.lua").read_text(encoding="utf-8")
    yield f'package.preload.aul2box=assert(loadstring([====[{lib}]====]))'
    yield "local panels = {}"
    discovered = 0
    for bundle in BUNDLES:
        path = PACK / ("@Aul2Box_" + bundle)
        for name, body in v.split_bundle(path.read_text(encoding="utf-8"), path.stem):
            if "--group@grp_easing:" not in body or "--select@family_mode:" in body:
                continue
            discovered += 1
            visible = check_visibility(body[body.index("--group@grp_easing:"):])
            state = {"tm_mode": 1, "act_mode": 3}
            for mode, expected in enumerate([set(), {"ease_id"}, {"ease_slot"}, {"ease_x1", "ease_x2", "ease_y1", "ease_y2"}, {"ease_pick"}]):
                keys = visible(ease_mode=mode, **state)
                assert {k for k in keys if k.startswith("ease_")} == expected | {"ease_mode"}, name
            keys = re.findall(r"(?m)^--(?:track|select|check|value|string|file|folder|color|data|font|figure|text)@(\w+):", body)
            yield f'assert(loadstring([====[local {",".join(keys)}\n{body}]====],"{name} locals"))'
            init, _ = v._parse_header_bindings(body, 0)
            yield f'panels["{name}"]={{assert(loadstring([====[{init}]====])),assert(loadstring([====[{body}]====],"{name}"))}}'
    assert discovered == 36, f"expected 36 active motion panels across BUNDLES, got {discovered}"
    yield r"""
local B = require("aul2box")
local overrides = {
    ["入場と分割"]={km_type=3,km_prog=37}, ["複製配列"]={rp_prog=37},
    ["枠と輪郭"]={ol_prog=37}, ["動的グリッド"]={dg_anim=37}, ["パズル組替"]={pz_prog=37},
    ["Trackingライン適用"]={tla_start=37}, ["文字統合"]={tm_mode=2},
    ["文字アニメーション"]={preset=1}, ["自動追従"]={act_mode=3,tr_target=1.35},
    ["3D配列"]={anim_prog=37}, ["3D螺旋軌道"]={anim_prog=37}, ["3D貼付立体"]={anim_prog=37},
    ["連番配列"]={sq_layout=2,sq_face=1}, ["パス文字"]={path_off=37},
    ["自在文字配置"]={ft_vx=150,ft_vrz=65}, ["打鍵変換"]={kt_prog=37}
}
local function run(name, frame, mode, opts)
    local obj = __aul2_make_obj(frame,90,frame/30,3,false)
    local env = setmetatable({obj=obj}, {__index=_G})
    local panel = assert(panels[name],name)
    _G.obj = obj
    setfenv(panel[1],env)()
    for k,v in pairs(opts or overrides[name] or {}) do env[k]=v end
    env.ease_mode, env.ease_id, env.ease_pick = mode, mode == 4 and 9 or 2, 2
    _G._AUL2_BUS = {cam_targets={{x=10},{x=220},{x=480},{x=580}}}
    if mode == 2 then B.publish_ease(obj,1,.25,.1,.25,1) end
    local trace = {}
    local function record(v)
        if type(v)=="table" then
            for _,x in ipairs(v) do record(x) end
        elseif type(v)=="number" then
            assert(math.abs(v)<math.huge, name)
            trace[#trace+1]=string.format("%.9g",v)
        elseif type(v)=="string" then trace[#trace+1]=v end
    end
    local function capture(...)
        for i=1,select("#",...) do record((select(i,...))) end
    end
    local function transform()
        capture(obj.ox,obj.oy,obj.oz,obj.rx,obj.ry,obj.rz,obj.alpha,obj.zoom,obj.aspect,obj.sx,obj.sy)
    end
    obj.draw = function(...) capture(...); transform() end
    obj.setoption = function(k,c)
        if k=="camera_param" then capture(c.x,c.y,c.z,c.tx,c.ty,c.tz,c.rz,c.d) end
    end
    obj.drawpoly, obj.pixelshader = capture, capture
    local load,gv = obj.load,obj.getvalue
    obj.load = function(...) capture(...); return load(...) end
    obj.getvalue = function(k,t,...)
        if k=="scenechange" then return .32 end
        if k=="x" then return (t or obj.time)*200 end
        return gv(k,t,...)
    end
    setfenv(panel[2],env)()
    transform()
    assert(obj.time == frame/30 and obj.frame == frame, name.." changed host time")
    return table.concat(trace,"|")
end
local count,missing = 0, {}
for name in pairs(panels) do
    count = count+1
    local changed = false
    for _,frame in ipairs({5,11}) do
        local base = run(name,frame,0)
        assert(run(name,frame,4) == run(name,frame,1),name.." named curve mismatch")
        if run(name,frame,1) ~= base then changed = true end
        assert(run(name,frame,2) == run(name,frame,3),name.." slot mismatch")
    end
    if not changed then missing[#missing+1] = name end
end
assert(#missing == 0, "unchanged: "..table.concat(missing,","))
assert(count == 36, "panel coverage changed: "..count)
return count.." motion panels passed preset output, handle and slot equivalence, visibility and clock tests"
"""


def main():
    vm = v.LuaJITVM(v.find_luajit_dll(None))
    try:
        ok, msg = vm.run("\n".join(program()), "motion_panels")
        if not ok:
            raise RuntimeError(msg)
        print(msg)
    finally:
        vm.close()


if __name__ == "__main__":
    main()

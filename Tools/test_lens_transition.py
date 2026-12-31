"""Verify the actual Scene Change bundle, including source routing and lens preset constants."""

from pathlib import Path
import re

import perfopt_cli
import verify_all as v
from test_entrance import check_visibility


SCRIPT = Path(__file__).resolve().parents[1] / "Script"
BUNDLE = SCRIPT / "[Aul2Box_Pack]" / "@Aul2Box_Transition.scn2"


def program(body, panel):
    init, _ = v._parse_header_bindings(body, 0)
    lib = (SCRIPT / "aul2box.lua").read_text(encoding="utf-8")
    yield v._build_mock_host_lua(SCRIPT)
    yield f'package.preload.aul2box = assert(loadstring([====[{lib}]====]))'
    yield f'local init = assert(loadstring([====[{init}]====]))'
    yield f'local transition = assert(loadstring([====[{body}]====]))'
    yield f'local panelInit = assert(loadstring([====[{v._parse_header_bindings(panel, 0)[0]}]====]))'
    yield f'local panel = assert(loadstring([====[{panel}]====]))'
    yield r"""
local function render(index, t, opts, family)
    local obj = __aul2_make_obj(19,90,19/30,3,false)
    obj.w, obj.h = 1920,1080
    obj.module = function() return nil end  -- inspect Script2 fallback constants
    local env = setmetatable({obj=obj}, {__index=_G})
    setfenv(family and panelInit or init,env)()
    env.family_mode,env.p5_sub_mode=family,1
    env.ls_style = index
    for k,x in pairs(opts or {}) do env[k] = x end
    local calls, draws, images, args, loaded = 0, 0, {}
    obj.getvalue = function(key) assert(key == "scenechange"); return t end
    obj.copybuffer = function(dst,source) images[dst] = source end
    obj.load = function(source) loaded = source end
    obj.draw = function() draws = draws + 1 end
    obj.pixelshader = function(name, dst, src, constants, blend, edge)
        local entry = family==5 and "scn_whip_warp" or "scn_lens_slide"
        assert(name:match("^[^@]+")==entry and dst == "object" and blend == "copy" and edge == "clamp")
        assert(#src==2 and (images[src[1]] or src[1])=="object"
            and (images[src[2]] or src[2])=="framebuffer")
        assert(#constants == (family==5 and 12 or 28))
        for _,x in ipairs(constants) do assert(x == x and math.abs(x)<math.huge) end
        args, calls = constants, calls + 1
    end
    setfenv(family and panel or transition,env)()
    assert(draws == 1)
    if t == 0 or t == 1 then
        assert(not next(images) and calls == 0 and loaded == (t == 1 and "framebuffer" or nil))
    else
        assert(calls == 1 and not loaded)
    end
    return args
end

local seen = {}
for i = 0,22 do
    render(i,0)
    render(i,1)
    local a,b,c = render(i,0.25),render(i,0.5),render(i,0.75)
    local signature = table.concat(b,",")
    assert(not seen[signature],"duplicate style "..i)
    seen[signature] = true
    assert(a[3] < b[3] and b[3] == 0.5 and b[3] < c[3] and math.abs(a[3]+c[3]-1)<1e-10)
    assert(a[21] < b[21] and c[21] < b[21])
    local zero = render(i,0.5,{ls_strength=0})
    assert(zero[16] == 1)
    for _,j in ipairs({7,8,11,13,14,15,18,23,24}) do assert(zero[j] == 0) end
    local manual = render(i,0.25,{ease_mode=3,ease_x1=1/3,ease_y1=0,ease_x2=2/3,ease_y2=0})
    assert(math.abs(manual[3]-0.25^3)<1e-6)
    render(i,0.35,{ls_strength=200,ls_spin=720,ls_zoom=-4,ls_tile=8,ls_distort=-200,
        ls_twist=-720,ls_trail=250,ls_rgb=-128,ls_dist=-300,ls_samples=32,ls_x=-50,ls_y=50})
end
assert(render(0,.5)[7] < 0 and render(1,.5)[7] > 0)
assert(render(2,.5)[8] < 0 and render(3,.5)[8] > 0)
assert(render(7,.5)[14] > 0 and render(8,.5)[14] < 0)
assert(render(9,.5)[13] > 0 and render(10,.5)[13] < 0)
assert(render(12,.5)[15] > 0 and render(13,.5)[15] < 0)
assert(render(15,.5)[16] > 1 and render(16,.5)[16] > 1)
assert(render(17,.5)[23] > 0 and render(17,.5,{ls_trail=0})[21] == 0)
for _,family in ipairs({false,6}) do
    local function optical(u, opts) return render(4,u,opts,family) end
    local radial=optical(.5,{ls_lens=4,ls_fov=120})
    assert(radial[17]==4 and math.abs(radial[18]-math.sqrt(3))<1e-6)
    assert(radial[26]==0 and radial[27]==0 and radial[28]==1)
    assert(optical(.5,{ls_lens=4,ls_fov=0})[18]==0)
    assert(optical(.5,{ls_lens=4,ls_distort=-200})[18]==0)
    assert(optical(.5,{ls_lens=4,ls_fit=100})[28]>1)
    assert(optical(.25,{ls_lens=4,ls_clock=0})[18]>optical(.25,{ls_lens=4,ls_clock=1})[18])
    assert(optical(.25,{ls_lens=4,ls_span=40})[18]==0)
    assert(optical(.25,{ls_lens=4,ls_clock=2})[18]==optical(.5,{ls_lens=4,ls_clock=2})[18])
    assert(optical(.5,{ls_lens=4,ls_axis=2})[26]==1 and optical(.5,{ls_lens=4,ls_axis=3})[27]==1)
    assert(optical(.5,{ls_lens=3})[17]==3)
    for idx=18,22 do assert(render(idx,.5,{},family)[17]==4) end
end
assert(render(4,.5,{ls_lens=2})[17] == 2)
assert(render(0,.5,{ls_lens=2})[18] > 0)
assert(render(14,.5,{ls_distort=50})[19] > render(14,.5)[19])
assert(render(4,.5,{ls_samples=0})[21] == 0)
assert(render(4,.5,{ls_edge=1})[12] == 1)
assert(render(4,.5,{ls_samples=16})[22] == 16)
local B=require("aul2box")
for id=0,50 do
    local previous=0
    for i=0,2048 do
        local u=i/2048
        local phase=B.motion_ease(nil,u,1,id)
        local cut,kick=B.whip_motion(u,phase,id)
        assert(cut>=previous and cut<=1, "cut reversed on preset "..id)
        assert(math.abs(cut+kick-phase)<1e-8, "camera phase clipped on preset "..id)
        previous=cut
    end
end
for _,family in ipairs({5,6}) do
    local pos=family==5 and 11 or 25
    local function snap(style,u,response,amp,tail)
        return render(style,u,{whp_type=style%4,ls_response=response,whp_response=response,
            ls_kick=amp,whp_kick=amp,ls_tail=tail,whp_tail=tail},family)
    end
    for style=0,(family==5 and 3 or 22) do
        local prev=0
        for i=1,19 do
            local u=i/20
            local cur=snap(style,u,3,10,35)
            assert(cur[3] > prev and cur[3] < 1)
            if i==10 then assert(math.abs(cur[3]-.5)<1e-7) end
            prev=cur[3]
        end
        -- Retain a little carry at the join and put the speed peak at the cut.
        local lead=snap(style,.02,3,10,35)[3]
        local tail=snap(style,.98,3,10,35)[3]
        local middle=(snap(style,.51,3,10,35)[3]-snap(style,.49,3,10,35)[3])/.02
        assert(lead>0 and math.abs(lead+tail-1)<1e-7)
        assert(middle>1 and middle>3*lead/.02)
        assert(snap(style,.35,3,0,35)[3]==snap(style,.35,0)[3])
        for response=1,2 do
            snap(style,0,response)
            snap(style,1,response)
            local first=snap(style,.66,response)
            assert(first[3]==1 and snap(style,.6,response)[3]==1)
            assert(first[pos]*(response==1 and -1 or 1) > 0)
            local disabled = snap(style,.66,response,0)
            assert(disabled[pos]==0 and disabled[3]==snap(style,.66,0)[3])
            assert(snap(style,.66,response,8,20)[pos]==0)
            assert(math.abs(snap(style,.66,response,16)[pos]-2*first[pos])<1e-9)
            assert(snap(style,.75,response)[pos]<0)
            assert(math.abs(snap(style,.999999,response)[pos])<1e-5)
        end
    end
    if family == 6 then
        for style=0,3 do
            local function pan(u)
                local c=snap(style,u,1,8,40)
                local travel=c[style<2 and 7 or 8]
                return math.abs((1-c[3]-c[25])*travel)
            end
            assert(pan(.55)>pan(.60) and pan(.60)<1e-8)
            assert(math.abs(pan(.6+.4/3)-.08)<1e-8)
            assert(pan(.6+.8/3)<1e-8 and math.abs(pan(.6+1/3)-.02)<1e-8)
        end
        local radial=snap(18,.73,1)
        assert(radial[14]~=0 and radial[25]~=0)
    end
    local a=render(4,.14,{ease_mode=4,ease_pick=31},family)
    local b=render(4,.54,{ease_mode=1,ease_id=39},family)
    assert(a[3]==1 and a[pos]>.3 and b[3]==1 and b[pos]<-.2)
    local over=render(4,.8,{ease_mode=3,ease_x1=1/3,ease_x2=2/3,ease_y1=1,ease_y2=1.5},family)
    assert(over[3]==1 and over[pos]>0)
end
return "23 lens and 4 whip presets, 51 numbered easing options, bounce/elastic envelopes and clean endpoints passed"
"""


def main():
    entries = dict(v.split_bundle(BUNDLE.read_text(encoding="utf-8"), BUNDLE.stem))
    body, panel = entries["レンズスライド"], entries["複合トランジション"]
    visible = check_visibility(panel[panel.index("--group@grp_page5:"):])
    for family, prefix in ((5, "whp_"), (6, "ls_")):
        for mode in (0, 1, 2, 3):
            keys = visible(family_mode=family, p5_sub_mode=1, **{prefix+"response": mode})
            assert prefix+"response" in keys
            for suffix in ("kick", "tail"):
                assert ((prefix+suffix) in keys) == (mode > 0)
    assert "whp_response" not in visible(family_mode=5, p5_sub_mode=0)
    for mode, fields in enumerate(({"ang", "dir"}, {"zoom", "rad"}, {"size"}, {"tint", "pct", "col"},
                                   {"wipe", "edge"}, {"soft", "inv"}, {"axis", "blur", "parts"})):
        shown = visible(family_mode=7, tr_fd_fx=mode)
        assert {k[6:] for k in shown if k.startswith("tr_fd_")} == fields | {"fx"}
        assert not any(k.startswith("tr_fd_") for k in visible(family_mode=6, tr_fd_fx=mode))
    vm = v.LuaJITVM(v.find_luajit_dll(None))
    try:
        ok, msg = vm.run("\n".join(program(body, panel)), "lens_transition")
        if not ok:
            raise RuntimeError(msg)
        print(msg)
    finally:
        vm.close()
    fxc = perfopt_cli.find_fxc()
    if fxc:
        for name, section in (("scn_lens_slide", body), ("scn_classic_slide", panel),
                              ("scn_luma_dissolve", entries["網点ディザ切"])):
            shader = re.search(r"--\[\[pixelshader@" + name + r":(.*?)\]\]", section, re.S)[1]
            result = perfopt_cli.compile_hlsl_fxc(fxc, (str(BUNDLE), 1, "pixelshader", name, shader))
            if not result.compiled:
                raise RuntimeError(result.error_msg)
            print(name, "compiled with FXC")
    else:
        print("FXC unavailable, shader compilation skipped")


if __name__ == "__main__":
    main()

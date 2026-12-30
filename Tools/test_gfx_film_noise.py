"""Run the lighting/film panel and the noise wrapper in AviUtl2's LuaJIT."""

from pathlib import Path

import verify_all as v


ROOT = Path(__file__).resolve().parents[1]
SCRIPT = ROOT / "Script"


def verify_translations():
    for plugin, panel in (("GfxCore", "GfxCore_Render"), ("PerfOpt", "PerfOpt Fast Noise & Grain")):
        expected = {}
        for locale in ("English", "Default", "简体中文", "한국어"):
            file = ROOT / "Language" / f"{locale}.{plugin}.aul2"
            text = file.read_text(encoding="utf-8")
            for section in (panel, "Tips." + panel):
                body = text.split("[" + section + "]\n", 1)[1].split("\n[", 1)[0]
                keys = []
                for line in body.splitlines():
                    if not line or line.startswith(";"):
                        continue
                    key, sep, value = line.partition("=")
                    assert sep and key and value.strip() and key not in keys, (file, line)
                    keys.append(key)
                assert expected.setdefault(section, set(keys)) == set(keys), (file, section)
                if section == "PerfOpt Fast Noise & Grain":
                    assert {"Fractal Noise", "Curl Flow", "Threshold Mask", "Loop Frames"} <= set(keys)


def program():
    lib = (SCRIPT / "aul2box.lua").read_text(encoding="utf-8")
    body = (SCRIPT / "[GfxCore]" / "GfxCore_Render.anm2").read_text(encoding="utf-8")
    yield f'package.preload.aul2box=assert(loadstring([====[{lib}]====],"@aul2box.lua"))'
    yield v._parse_header_bindings(body, 0)[0]
    yield f'local panel=assert(loadstring([====[{v._bind_host_controls(body)}]====],"@GfxCore_Render.anm2"))'
    yield r"""
local B = require("aul2box")
local gi, film = "GfxCore HDR Radiance GI", "GfxCore HDR Cinematic Post"
local events, prepared, probes = {}, {}, 0
local function same_args(got, expected)
    assert(#got == #expected, "wrong argument count")
    for i,v in ipairs(expected) do
        assert(v==got[i] or (type(v)=="number" and math.abs(got[i]-v)<1e-12), "argument "..i)
    end
end
local function host(support,status,combine)
    local bridge = {
        get_capabilities=function()
            probes = probes + 1
            return {has_cinematic_chain=support,has_fractal_noise=support}
        end,
        prepare_radiance_cascades=function(...) prepared.gi={...}; return 81 end,
        prepare_agx_spectral=function(...) prepared.film={...}; return 82 end,
        prepare_chain=function(ids) prepared.ids=ids; return combine or 83 end,
        prepare_noise_grain=function(...) prepared.noise={...}; return 84 end,
        dispatch_status=function() return status end
    }
    obj = {
        module=function(key)
            if key=="GfxCore_GPU" or key=="PerfOpt" then return bridge end
        end,
        effect=function(name,_,token)
            events[#events+1]=name
            if name=="GfxCore::Dispatch" or name=="PerfOpt::Dispatch" then prepared.token=token end
        end
    }
    events, prepared = {}, {}
end

host(1,1)
pipeline=2
g_rc_sky_color=0x01ff00; g_rc_sky_strength=0; g_rc_cascades=4.7
g_post_hal_tint=0xff007f; g_post_bloom_int=0; g_post_lut_slot=3.5; g_post_film_stock=0
panel()
same_args(events,{"GfxCore::Dispatch"})
same_args(prepared.ids,{81,82})
same_args(prepared.gi,{5,2.5,1.25,2,1,1/255,1,0,0.2,0})
same_args(prepared.film,{4,0,0,2,0.008,0.15,0.02,1,1,0.15,0.55,0.85,1.2,1,0,127/255,0,0.04,0,0.85,1})
panel()
assert(probes==1 and prepared.token==83)
host(nil,1)
panel()
same_args(events,{gi,film})
assert(not prepared.gi and not prepared.film)
assert(not B.opt.gpu_fast("noise",{mode=4}) and not prepared.noise)
host(1,1,0)
panel()
same_args(events,{gi,film})
host(1,0)
panel()
same_args(events,{"GfxCore::Dispatch",gi,film})
host(1,3)
panel()
same_args(events,{"GfxCore::Dispatch",gi,film})
host(1,1)
pipeline=0; panel()
same_args(events,{gi})
events={}; pipeline=1; panel()
same_args(events,{film})
assert(not prepared.gi and not prepared.film)

host(1,1)
assert(B.opt.gpu_fast("noise",{mode=4}))
same_args(prepared.noise,{4,1,32,4,1,0,0,0,0,0.5,0,0,1,0,0,1,0.5,0,false})
assert(B.opt.gpu_fast("noise",{mode=4,kind=8,output=3,strength=0.7,scale=48,octaves=6,
    speed=0,seed=15,roughness=0.9,evolution=-30,loop_frames=122,stretch=2,offset_x=5,offset_y=-11,
    contrast=3,threshold=0.2,softness=0.1,invert=true}))
same_args(prepared.noise,{4,0.7,48,6,0,0,15,8,3,0.9,-30,122,2,5,-11,3,0.2,0.1,true})
assert(B.opt.gpu_fast("noise",{mode=1}))
same_args(prepared.noise,{1,0.15,32,3,0,0,0})
same_args(events,{"PerfOpt::Dispatch","PerfOpt::Dispatch","PerfOpt::Dispatch"})
return "Lighting/film chain, fallback, legacy and fractal noise arguments passed"
"""


if __name__ == "__main__":
    verify_translations()
    vm = v.LuaJITVM(v.find_luajit_dll(None))
    try:
        ok, message = vm.run("\n".join(program()), "gfx_film_noise")
        assert ok, message
        print(message)
    finally:
        vm.close()

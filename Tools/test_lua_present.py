"""Check tokenless presentation only on camera-linked Script2 image paths."""
from pathlib import Path

import verify_all as v


SCRIPT = Path(__file__).resolve().parents[1] / "Script"

RUNNER = """
local function host(route)
    local o = __aul2_make_obj(19, 60, 19/30, 2.0, false)
    _G.obj = o
    local get=o.getoption
    o.getoption=function(k,...) if k=="camera_mode" then return 1 end return get(k,...) end
    local calls, bad, branch = 0, nil, nil
    local function write(op)
        if calls > 0 then bad="write after present: "..op end
    end
    local gpu = {
        dispatch_status=function() return 1 end,
        prepare_kawase_bloom=function() return 50 end,
        prepare_radiance_cascades=function() return 51 end,
        prepare_chain=function(tokens)
            assert(#tokens==2 and tokens[1]==50 and tokens[2]==51)
            return 52
        end,
        prepare_shader=function(name,target,src,constants,sampler,x,y,z,owner,steps,batch_owner)
            write(name)
            if (owner and not steps) or batch_owner then bad="conflicting native final" end
            return 57
        end
    }
    o.module=function(name)
        if name=="GfxCore_GPU" then return gpu end
        if name=="aul2box_core" then
            -- Record only the CPU-output contract, not image quality.
            return {poisson_blend_2d=function(src,dst,mask,w,h)
                return src~=nil and dst~=nil and mask~=nil and w>0 and h>0
            end,classic_filter=function(data,w,h)
                return data~=nil and w>0 and h>0
            end}
        end
    end
    o.effect=function(name,key,cmd,...)
        write("effect")
        if key=="token" and cmd==52 then branch="chain" end
        if key=="token_str" then
            if name~="GfxCore::Dispatch" or select("#",...)~=0
                or cmd~="present@"..string.format("%.0f",o.effect_id) then bad="invalid dispatch" end
            calls=calls+1
        end
    end
    for _,key in ipairs({"draw","drawpoly","load","clearbuffer","copybuffer",
                         "pixelshader","computeshader","putpixeldata"}) do
        local before=o[key]
        o[key]=function(...)
            if key=="draw" or key=="drawpoly" then bad="explicit draw" end
            write(key)
            if key=="putpixeldata" then branch="cpu" end
            return before(...)
        end
    end
    return o,function(expected)
        assert(not bad,bad)
        if route then assert(branch==route,"missing "..route.." branch") end
        assert(calls==expected,"expected "..expected.." present, got "..calls)
    end
end

local o,check=host()
local present=require("aul2box").render.present
for _,n in ipairs({-9,0,0.25,0/0,math.huge,9007199254740992,"1","1@2",true}) do
    o.effect_id=n
    assert(not present(o))
end
o.effect_id=nil
assert(not present(o) and not present(nil))
o.effect_id=9007199254740991
for _,k in ipairs({"effect_layer","index","num"}) do
    local old=o[k]
    o[k]=2
    assert(not present(o))
    o[k]=old
end
for _,key in ipairs({"filter","draw_state","multi_object","drawtarget"}) do
    local fn=key=="filter" and "getinfo" or "getoption"
    local old=o[fn]
    o[fn]=function(k)
        if k==key then return key=="drawtarget" and "tempbuffer" or true end
        return old(k)
    end
    assert(not present(o))
    o[fn]=old
end
local get=o.getoption
o.getoption=function(k) if k=="camera_mode" then return 0 end return get(k) end
assert(not present(o))
o.getoption=get
local provider=o.module
o.module=function() return nil end
assert(not present(o))
o.module=provider
check(0)
assert(present(o))
check(1)
local failures=0
o.effect=function() failures=failures+1; error("unsupported") end
assert(not present(o) and failures==1)
o.effect=function() failures=failures+1; return false end
assert(not present(o) and failures==2)
check(1)

function check_present(code,init,opts,expected,route)
    local o,check=host(route)
    local env=setmetatable({obj=o},{__index=_G})
    setfenv(assert(loadstring(init)),env)()
    for key,value in pairs(opts) do env[key]=value end
    setfenv(assert(loadstring(code)),env)()
    check(expected)
end
"""


def main():
    dll = v.find_luajit_dll(None)
    if not dll:
        raise FileNotFoundError("AviUtl2 LuaJIT DLL required")
    vm = v.LuaJITVM(dll)
    try:
        lib = (SCRIPT / "aul2box.lua").read_text(encoding="utf8")
        init = v._build_mock_host_lua(SCRIPT)
        init += f"\npackage.preload.aul2box=assert(loadstring([====[{lib}]====]))\n"
        ok, msg = vm.run(init + RUNNER, "present guards")
        assert ok, msg
        sections = variants = 0
        for path in sorted((*SCRIPT.rglob("*.anm2"), *SCRIPT.rglob("*.obj2"))):
            for name, body in v.split_bundle(path.read_text(encoding="utf-8-sig"), path.stem):
                if "render.present(obj)" not in body:
                    continue
                prelude, _ = v._parse_header_bindings(body, 0)
                src = v._bind_host_controls(body)
                cases = ["{},1"]
                if "B.laplacian_blend" in body:
                    cases += ['{mb_mode=1,mb_src=0},1,"cpu"', "{mb_src=2},0"]
                if "G.radiance_cascades_2d" in body:
                    cases += ["{gi_kind=1},1",
                              '{gi_kind=0,rc_use_aux2=1,rc_pre_bloom=1,rc_use_sdf=1,rc_agx=1,'
                              'rc_spacing=2,rc_steps=24,rc_occ_th=.2,rc_sat=1.15,rc_tint=0xffffff,'
                              'rc_sky_col=0x081020,rc_sky_str=.08,rc_comp=0,rc_exposure=1},1,"chain"']
                if "G.caustics" in body:
                    cases += ["{ray_kind=1},1"]
                for opts in cases:
                    label = f"{path.name}/{name} {opts}"
                    call = f"check_present([====[{src}]====], [====[{prelude}]====], {opts})"
                    ok, msg = vm.run(call, label)
                    assert ok, (label, msg)
                    variants += 1
                sections += 1
        assert sections >= 9, sections
        print(f"Tokenless presentation: {sections} sections, {variants} variants, guard and rejection checks passed")
    finally:
        vm.close()


if __name__ == "__main__":
    main()

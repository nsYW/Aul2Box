"""Run real Script2 effect branches against a recording GfxCore Script2 bridge."""
import re
from pathlib import Path

import verify_all as v


SCRIPT = Path(__file__).resolve().parents[1] / "Script"

RUNNER = """
local function test(fn, init, option, value, old_bridge, missing)
    local o = __aul2_make_obj(19, 60, 19/30, 2.0, false)
    local env = setmetatable({obj=o}, {__index=_G})
    _G.obj = o
    local sent, pending, bad, passes = false, false, nil, 0
    local final_name,host_done
    if missing then
        -- A per-section loader view. Do not alter package.loaded or the real helpers.
        local legacy
        if missing~="aul2box" then
            local current=require("aul2box")
            assert(type(current[missing])=="function")
            legacy=setmetatable({}, {__index=function(_,k)
                if k~=missing then return current[k] end
            end})
        end
        env.package={loaded={aul2box=legacy},path=package.path}
        env.require=function(k)
            if k~="aul2box" then return require(k) end
            if not legacy then error("module 'aul2box' not found") end
            return legacy
        end
    end
    local function write(op)
        if sent or host_done then bad = "write after final shader: " .. op end
    end
    local gpu = {
        prepare_shader=function(name,target,src,constants,sampler,x,y,z,owner,steps,batch_owner)
            write(name)
            if steps and old_bridge then return 0 end
            passes=passes+1
            if steps then
                if name=="ep_bilateral_gpu" then
                    assert(#steps==5 and owner==1)
                    for _,v in ipairs(steps) do assert(v==constants[1]) end
                elseif name=="scomp_fallback_ps" then
                    assert(owner==8 and #steps==3 and steps[1]==1 and steps[2]==2 and steps[3]==4)
                elseif name=="smartfx_fb_anime4k" then
                    assert(#steps==2 and owner==1 and steps[1]==steps[2])
                end
                owner=batch_owner
            end
            if owner then
                if target~="object" or owner~=o.effect_id then bad="invalid owner or target" end
                final_name=name:match("^[^@]+")
                pending=true
            end
            return 57
        end,
        dispatch_status=function() return 1 end
    }
    o.module=function(name) if name=="GfxCore_GPU" then return gpu end end
    o.effect=function(name,...)
        write("effect")
        if name=="領域拡張" then
            local args={...}
            local l,r,t,b=0,0,0,0
            for i=1,#args-1,2 do
                if args[i]=="左" then l=tonumber(args[i+1]) or 0
                elseif args[i]=="右" then r=tonumber(args[i+1]) or 0
                elseif args[i]=="上" then t=tonumber(args[i+1]) or 0
                elseif args[i]=="下" then b=tonumber(args[i+1]) or 0 end
            end
            o.w=(o.w or 0)+l+r
            o.h=(o.h or 0)+t+b
        elseif pending and name=="GfxCore::Dispatch" then
            sent,pending=true,false
        end
    end
    for _,key in ipairs({"draw","drawpoly","load","clearbuffer","copybuffer",
                         "pixelshader","computeshader","putpixeldata"}) do
        local before=o[key]
        o[key]=function(...)
            write(key)
            if key=="pixelshader" and missing=="aul2box" then
                local name,target=...
                assert(target=="object" and name==value)
                host_done=true
            end
            return before(...)
        end
    end
    setfenv(init,env)()
    local expected_name
    if type(option)=="table" then
        for key,v in pairs(option) do env[key]=v end
        expected_name=value
        o.effect_id=9100
        if option.band_mode then
            -- A 48 kHz PCM block with energy in a single frequency bin.
            o.getaudio=function(_,_,kind,limit)
                local samples={}
                for i=1,limit do
                    if kind=="pcm" then
                        samples[i]=math.floor(12288*math.sin(2*math.pi*(i-1)/64))
                    else
                        samples[i]=i==33 and 0.375 or 0
                    end
                end
                return limit,48000,samples
            end
        elseif option.sp_ghost then
            -- Warm the hold cache first; never synthesize a cache record.
            o.frame,o.time=18,18/30
            setfenv(fn,env)()
            assert(not sent and not pending)
            o.frame,o.time=19,19/30
        elseif option._seed_contour_paths then
            local vs = require("aul2_mask_vector").VectorShape
            vs.publish_to_pathbus(o, 1, {{-40,-40},{40,-40},{40,40},{-40,40}}, true)
            vs.publish_to_pathbus(o, 2, {{-30,0},{0,-30},{30,0},{0,30}}, true)
        end
    elseif option then env[option]=value end
    if env.ep_iters then env.ep_iters=5 end
    if env.svgf_passes then env.svgf_passes=3 end
    if env.a4k_passes then env.a4k_passes=2 end
    setfenv(fn,env)()
    if env.ep_iters and (env.ep_mode==0 or env.ep_mode==1) then
        local expected=env.ep_mode==1 and 10 or (old_bridge and 5 or 1)
        if env.mix_orig>0 then expected=expected+1 end
        assert(sent and passes==expected, "missing final iteration: "..passes)
    end
    if (env.svgf_passes and env.comp_mode==2) or (env.a4k_passes and env.ai_mode==0) then
        local expected=old_bridge and (env.svgf_passes or env.a4k_passes) or 1
        assert(sent and passes==expected, "invalid fallback pass count")
    end
    assert(not bad and not pending, bad or "missing dispatch")
    if missing=="aul2box" then
        assert(host_done and not sent and passes==0, "expected only the Script2 fallback")
    elseif expected_name then
        assert(sent and final_name==expected_name, "expected terminal shader "..expected_name)
    end
    if not old_bridge and (env.svgf_passes or env.a4k_passes or env.ep_iters) then
        local legacy=test(fn,init,option,value,true)
        assert(legacy==(sent and 1 or 0), "batch and fallback have different final targets")
    end
    return sent and 1 or 0, host_done and 1 or 0
end
function check_effect(code,prelude,variants,legacy)
    local fn, init = assert(loadstring(code)), assert(loadstring(prelude))
    local sent = test(fn,init)
    for _, option in ipairs(variants) do
        sent = sent + test(fn,init,unpack(option))
    end
    local native,host=0,0
    if legacy then
        native,host=test(fn,init,legacy[3],legacy[2],false,legacy[1])
        assert(native+host==1)
    end
    return string.format("%d,%d,%d",sent,native,host)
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
        for mod_key, rel_p in (
            ("aul2_geometry_support", "[Aul2Box_Pack]/aul2_geometry_support.lua"),
            ("aul2_path_cloner", "aul2_path_cloner.lua"),
            ("aul2_mask_vector", "aul2_mask_vector.lua"),
        ):
            mp = SCRIPT / rel_p
            if mp.is_file():
                msrc = mp.read_text(encoding="utf8")
                init += f"package.preload['{mod_key}']=assert(loadstring([====[{msrc}]====]))\n"
        ok, message = vm.run(init + RUNNER, "bridge setup")
        assert ok, message
        sections = variants = final = reached = 0
        compat_native = compat_host = compat_only = 0
        legacy_cases = {
            "halation_local_ps": '{"film_halation","halation_local_ps",{}}',
            "multiband_fallback_ps": '{"laplacian_blend","multiband_fallback_ps",{mb_mode=0,mb_src=0}}',
            "ps_rc2d_fallback": '{"aul2box","ps_rc2d_fallback",{gi_kind=0}}',
        }
        unreached = []
        for path in sorted((*SCRIPT.rglob("*.anm2"), *SCRIPT.rglob("*.obj2"))):
            for name, body in v.split_bundle(path.read_text(encoding="utf-8-sig"), path.stem):
                if "render.final_pixel" not in body and "final_compute" not in body:
                    continue
                options = []
                for key, items in re.findall(r"(?m)^--select@(\w+):(.+)$", body):
                    for value in re.findall(r"=(-?\d+)\s*(?:,|$)", items.split(",", 1)[-1]):
                        options.append(f'{{"{key}",{value}}}')
                if "--track@mix_orig:" in body:
                    options.append('{"mix_orig",25}')
                # Explicit controls for branches that need more than a single selector.
                if "--track@drv_glow:" in body:
                    options.append('{{band_mode=3,env_band=3,drv_glow=1,drv_ca=.5},"ps_audio_reactive_fx"}')
                if "--check@fd_bg_on:" in body:
                    options.append('{{fd_bg_on=1,fd_accum=1},"ps_lb_frame_diff_acc"}')
                if "--track@pp_count:" in body:
                    options.append('{{pp_count=2,pp_show=0,pp_auto=0,pp_inverse=1,pp_layout=1,'
                                   'pp_src={-16,0,16,0},pp_dst={-16,0,20,8}},"mls_puppet12_hdr"}')
                if "--track@sp_ghost:" in body:
                    options.append('{{sp_step=4,sp_sub=0,sp_ghost=40},"ps_utl_strobe"}')
                if name == "複合輪郭" and "--track@base:" in body:
                    options.append('{{_seed_contour_paths=1,base=1,second=2,op2=1,paint=1},"abxBool"}')
                if name == "風揺れ布" and "--select@wc_mode:" in body:
                    options.append('{{wc_mode=4,fw_edge=1},"ps_wind_fbm_displace"}')
                if "--check@vm_alpha:" in body:
                    source = SCRIPT.parent / "Docs" / "assets" / "showcase_scopes_audio.png"
                    assert source.is_file()
                    options.append('{{vm_src=1,vm_alpha=1,vm_file="' + v._lua_escape(source.as_posix()) +
                                   '"},"ps_utl_vm_alpha"}')
                prelude, _ = v._parse_header_bindings(body, 0)
                src = v._bind_host_controls(body)
                label = f"{path.name}/{name}"
                legacy = next((case for shader, case in legacy_cases.items()
                               if f'_ablast(obj,"{shader}"' in body), "nil")
                call = (f"return check_effect([====[{src}]====], [====[{prelude}]====],"
                        f"{{{','.join(options)}}},{legacy})")
                ok, message = vm.run(call, label)
                assert ok, (label, message)
                sections += 1
                variants += len(options) + 1
                normal, native, host = map(int, message.split(","))
                final += normal
                reached += normal > 0
                compat_native += native
                compat_host += host
                compat_only += not normal and bool(native or host)
                if not normal and not (native or host):
                    unreached.append(label)
        assert reached > 0 and final >= reached
        assert (compat_native, compat_host) == (2, 1)
        assert reached + compat_only == sections, f"Unreached sections: {unreached}"
        print(f"Final shader routing: {reached}/{sections} sections exercised, {variants} variants, {final} terminal dispatches")
        print(f"Compatibility: {compat_native} native terminal, {compat_host} Script2 only, "
              f"{compat_only} extra sections covered")
    finally:
        vm.close()


if __name__ == "__main__":
    main()

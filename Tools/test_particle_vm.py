"""Compare the real Particle scripts against their original host Lua paths."""
import argparse
import ctypes as c
from pathlib import Path
from statistics import median
from time import perf_counter

import verify_all as v
from test_boids_vm import attach
from test_lua_vm import Core
from test_luajit_runtime import LIBRARY, check


SCRIPT = LIBRARY.parent / "[Aul2Box_Pack]" / "@Aul2Box_Particle.anm2"
NAME = "vm_particle_integrate"


def install(vm):
    sections = dict(v.split_bundle(SCRIPT.read_text(encoding="utf8"), SCRIPT.stem))
    for chunk in sections.values():
        check(vm, f"assert(loadstring([====[{chunk}]====]))")
    # Keep actual setup, dispatch, modifier bus, filtering and final particle records.
    # Stop just before the first object drawing call in each section.
    source = sections["粒子本体"]
    source = source[:source.index("    local overlay = g_over")] + """
        return plist,pcnt
    end
    return draw_billboards()
    """ + source[source.index("-- END particle parameter frame"):]
    output = sections["粒子出力"]
    output = output[:output.index("local function draw_links_mesh")] + "return sim_particles()"
    check(vm, f"""
        package.preload.aul2box=assert(loadstring([====[{LIBRARY.read_text(encoding='utf8')}]====]))
        body=assert(loadstring([====[{source}]====],'body'))
        attraction=assert(loadstring([====[{sections["集結と引力"]}]====],'attractor'))
        source_path=assert(loadstring([====[{sections["発生パス"]}]====],'path'))
        bounce=assert(loadstring([====[{sections["衝突バウンド"]}]====],'collision'))
        split=assert(loadstring([====[{sections["粒子分裂"]}]====],'split'))
        final=assert(loadstring([====[{output}]====],'final'))
    """)
    check(vm, """
        local B=require('aul2box')
        local mod={}
        B.core=function() return mod end
        obj={w=1280,h=720,screen_w=1280,screen_h=720,framerate=60,id=1,index=3,
             layer=1,num=4,totaltime=30,copybuffer=function() end}
        function config(defer,n,time,shape,burst,pattern,extra)
            mod.curl_noise_3d_batch=nil
            p_defer,p_count,p_pattern,p_prewarm=defer,n,pattern,0
            p_burst,p_shape,p_seed,p_life,p_stagger=burst,shape,233725,3,1.5
            p_speed,p_accel,p_dir,p_spread=260,extra and -145 or 0,-180,240
            pj_rot,pj_sc,pj_alp=extra and 50 or 0,extra and 35 or 0,extra and 60 or 0
            pj_life,pj_grav,pj_wind=extra and 80 or 0,extra and 40 or 0,extra and 70 or 0
            g_points,g_source,g_radius,g_size,g_rate,g_total,g_count=1,shape+1,160,6,n,n,65536
            g_sx,g_sy,g_mid_size,g_gain,g_end,g_vortex,g_turb,g_attract,g_rot=100,100,100,1,100,0,0,0,0
            g_steps,g_blur,g_yaw,g_lumasize=1,0,0,0
            obj.frame,obj.time=math.floor(time*60),time
            with_target,with_path,sample_points=nil,nil,nil
            color,with_cm,ps_mode,obj.pixelshader,debug_kind=nil,nil,nil,nil,nil
            forces=extra and {grav_y=-10,wind_x=21,wind_y=35,wind_z=60,drag=.81,swirl=-2} or nil
        end
        function target(tour,arrival)
            with_target=true
            at_tour,at_wpn,at_rad,at_cap,at_funnel=tour,6,480,46,72
            at_kill,at_stop=arrival%2,math.floor(arrival/2)%2
            at_x,at_y,at_z=75,-20,45
            at_str=arrival==4 and 0 or (arrival==5 and -220 or 320)
            at_wps={10,0,0,220,-80,0,-220,80,0,0,180,0,180,140,0,-180,-140,0}
        end
        function path(shape)
            with_path=true
            ep_shape,ep_rad,ep_ox,ep_oy=shape,115,15,8
            ep_cols,ep_rows,ep_zgrid,ep_hollow=9,7,4,61
            ep_dual_cone,ep_dir,ep_spr,ep_zdir,ep_zspr=1,63,125,35,70
            ep_polar,ep_wpn,ep_wps=shape==6 and 1 or 0,shape==7 and 16 or 0,{}
            for i=1,48 do ep_wps[i]=(i*137)%300-150 end
            -- Include a zero-length segment.
            for i=4,6 do ep_wps[i]=ep_wps[i-3] end
        end
        function collision(kind,split_mode)
            debug_kind=kind
            with_cm=true
            co_sph,co_spht,co_sr=kind>=0 and 1 or 0,kind,120
            co_wall,co_flr,co_fy,co_wx=kind==-2 and 1 or 0,kind==-1 and 1 or 0,112,220
            co_box6,co_by,co_bz=kind==-3 and 1 or 0,182,171
            co_rest,co_fric,co_irr=.68,.22,55
            co_layer_slot=kind==-4 and 1 or 0
            if kind==4 then
                co_wall,co_flr,co_box6,co_sph,co_layer_slot=1,1,1,1,1
                co_spht=0
            end
            ps_mode=split_mode
            color={on_bounce=true}
            obj.pixelshader=function() error('unexpected shader') end
        end
        local calls,curl_calls
        function curl(amp,freq)
            forces=forces or {}
            forces.curl_str,forces.curl_freq=amp or 95,freq or .008
            mod.curl_noise_3d_batch=function(...)
                local x,y,z=curl_batch(...)
                curl_calls=curl_calls+1
                assert(#x==#y and #x==#z)
                return x,y,z
            end
        end
        local function route(branch)
            calls,curl_calls=0,0
            if branch=='fast' then
                mod.vm_particle_integrate=function(...)
                    calls=calls+1
                    local ret=integrate(...)
                    assert(type(ret)=='table', 'kernel rejected valid inputs')
                    return ret
                end
            elseif branch=='scalar' then
                mod.vm_particle_integrate=nil
            else
                mod.vm_particle_integrate=function(...)
                    calls=calls+1
                    if branch=='error' then error('busy') end
                    return branch
                end
            end
        end
        local function frame()
            local parts,count=body()
            if p_defer==1 then
                local pipe=_AUL2_BUS.particle_pipe[1]
                pipe.forces=forces
                pipe.color=color
                if with_target then attraction() end
                if with_path then
                    source_path()
                    if sample_points then
                        pipe.path.from_alpha=true
                        pipe.path.alpha_pts={{1,2},{4,5}}
                    end
                end
                if with_cm then
                    _AUL2_BUS.targets={{x=15,y=-31,z=41,r=115}}
                    bounce()
                    if ps_mode then split() end
                end
                return final()
            end
            return parts,count
        end
        function compare(branch,expected)
            route('scalar')
            local ref,n=frame()
            if mod.curl_noise_3d_batch then assert(curl_calls>0,'no SIMD reference') end
            route(branch)
            local got,m=frame()
            if branch=='fast' and expected==1 then assert(curl_calls==0,'unexpected Script2 curl call') end
            assert(calls==expected,'dispatch '..calls..' expected '..expected..' shape '..tostring(ep_shape)..' count '..tostring(p_count))
            assert(n==m,'alive '..n..' vs '..m)
            local fields=0
            for i=1,n do
                for k,v in pairs(ref[i]) do
                    if v~=got[i][k] then
                        error(string.format('cm=%s shape=%s split=%s slot=%d %s: %.17g vs %.17g',
                            tostring(debug_kind),tostring(p_shape),tostring(ps_mode),i,k,v,got[i][k]))
                    end
                    fields=fields+1
                end
            end
            return fields
        end
        function bench(branch,loops)
            route(branch)
            local alive
            for i=1,loops do
                local _,n=frame()
                alive=n
            end
            assert(alive>0)
            assert(calls==(branch=='fast' and loops or 0))
            return alive
        end
    """)


def compare(vm, config, branch="'fast'", expected=1):
    try:
        return int(check(vm, f"config({config});return compare({branch},{expected})"))
    except Exception as err:
        raise AssertionError((config, branch, expected)) from err


def bench(vm, defer, n, kind=None, modifiers=""):
    check(vm, f"config({defer},{n},2,1,1,1,false)")
    if kind is not None:
        check(vm, f"collision({kind})")
    if modifiers:
        check(vm, modifiers)
    samples = {"scalar": [], "fast": []}
    loops = max(5, 6000 // n)
    for _ in range(7):
        for branch in samples:
            start = perf_counter()
            assert int(check(vm, f"return bench('{branch}',{loops})")) == n
            samples[branch].append((perf_counter() - start) * 1000 / loops)
    a, b = (median(times) for times in samples.values())
    print(f"defer={defer} cm={kind} {modifiers} {n:4} particles: scalar {a:.3f} ms, C++ {b:.3f} ms, {a/b:.2f}x")


def validate_inputs(core):
    controls = [1, 96, 31415, 1, 1, 0, 3, 0, 0, 160, -1.5, 2, 260, 1280, 720, 0]
    forces = [0, 240, 0, 0, 0, .25, 0]
    jitter = [.45, 0, 0, 0]
    args = [controls, forces, jitter]
    assert core.call(args[:-1], NAME) is False
    for i, row in enumerate(args):
        for invalid in (row[:-1], row+[0], 1, [float('inf')]*len(row), [float('nan')]*len(row)):
            params = args.copy()
            params[i] = invalid
            assert core.call(params, NAME) is False
    for i, j, bad in ((0, 0, 0), (0, 1, 0), (0, 1, 3001), (0, 2, -1), (0, 3, 25),
                      (0, 3, 2.5), (0, 8, 6), (0, 15, 3001), (1, 0, 1e7), (2, 1, 1.1)):
        params = [r.copy() for r in args]
        params[i][j] = bad
        assert core.call(params, NAME) is False, (i, j)
    # Scratch buffers must not retain live coordinates across a seek.
    live = core.call(args, NAME)
    assert len(live) == 96*18 and live[::18] == [1]*96
    controls[4] = 5
    assert core.call(args, NAME) == ([-1]+[0]*17)*96
    controls[4] = 1
    assert core.call(args, NAME) == live

    collider = [1, 120, 200, 180, 160, 100, 1, .65, .3, .45, 0, 0, 0, 40]
    packed = core.call(args + [collider], NAME)
    assert len(packed) == 96 * 22 and any(t >= 0 for t in packed[21::22])
    controls[4] = 5
    assert core.call(args + [collider], NAME) == ([-1] + [0]*20 + [-1])*96
    controls[4] = 1
    assert core.call(args, NAME) == live
    assert core.call(args + [collider], NAME) == packed
    for index, bad in ((0, 2), (1, 2001), (2, 0), (3, 0), (4, 39), (5, 801), (6, 1.25),
                       (7, -1), (8, 1.1), (9, -1), (10, float('nan')), (12, 1e8), (13, 11)):
        invalid = collider.copy()
        invalid[index] = bad
        assert core.call(args + [invalid], NAME) is False, index
    assert core.call(args + [collider[:-1]], NAME) is False
    target = [320, 480, 45, 0, -8, 30, 1, 0, 0] + [100, 120, 10] * 6
    path = [2, 180, 8, 6, 3, 2, -2, .4, 0, 1, .25, 1.5] + [150, 0, 0] * 16
    # Empty placeholders skip intermediates without changing the return stride.
    assert len(core.call(args + [[], target], NAME)) == 96 * 18
    assert len(core.call(args + [[], [], path], NAME)) == 96 * 18
    assert len(core.call(args + [collider, target, path], NAME)) == 96 * 22
    for suffix in ([[]], [[], []], [[], [], []], [[], target, path, []],
                   [[], target[:-1]], [[], target + [0]*3], [[], [], path[:15]],
                   [[], [], path[:-1]], [[], [], path + [0]*3]):
        assert core.call(args + suffix, NAME) is False
    for table, cases in [(target, [(0, 1601), (1, 19), (5, 301), (6, .5), (8, -1), (26, 4001)]),
                         (path, [(0, 6), (1, 0), (2, 1), (4, 17), (5, 2001), (7, 1), (8, -1),
                                 (9, 2), (10, 2), (11, 4), (59, float('nan'))])]:
        for index, value in cases:
            bad = table.copy()
            bad[index] = value
            params = [[], bad] if table is target else [[], [], bad]
            assert core.call(args + params, NAME) is False, index
    controls[15] = 96
    assert core.call(args + [collider], NAME) is False
    assert core.call(args + [[], target], NAME) is False
    assert core.call(args + [[], [], path], NAME) is False
    assert core.call([controls, forces+[95, .008], jitter], NAME) is False
    controls[15] = 0
    assert core.call([controls, forces+[.1, .008], jitter], NAME) == live
    for pair in ([95], [95, .008, 0], [-1, .01], [1201, .01], [0, .00049],
                 [95, .10001], [float("nan"), .01], [1, float("inf")]):
        assert core.call([controls, forces+pair, jitter], NAME) is False
    field = [controls, forces+[95, .008], jitter]
    curled = core.call(field, NAME)
    assert len(curled) == len(live) and curled != live
    controls[4] = 8
    assert core.call(field, NAME) == ([-1]+[0]*17)*96
    controls[4] = 1
    assert core.call(field, NAME) == curled
    controls[2] = 2147483648
    assert core.call(field, NAME) is False


def run(vm, core, bridge, timed):
    attach(vm, core, bridge, NAME, b"integrate")
    vm.boids_host.setup_curl.argtypes = [c.c_void_p]
    assert vm.boids_host.setup_curl(core.functions["curl_noise_3d_batch"])
    vm.lib.lua_pushcclosure(vm.L, vm.boids_host.invoke_curl, 0)
    vm.lib.lua_setfield(vm.L, -10002, b"curl_batch")
    install(vm)
    validate_inputs(core)
    total = 0
    # Default continuous emission, including 48/s and one second of prewarm.
    total += int(check(vm, """
        config(1,48,0,0,1,0,false)
        p_dir,p_spread,p_prewarm=-90,120,1
        return compare('fast',1)
    """))
    total += int(check(vm, """
        config(1,48,1,0,1,0,false)
        forces={curl_str=22,curl_freq=.01}
        return compare('fast',0)
    """))
    # Audio-driven high rates can move absolute particle ids beyond 32 bits.
    total += int(check(vm, """
        config(1,3000,1000000,2,24,0,true)
        color={audio_on=true,audio_lvl=1,audio_freq=1}
        return compare('fast',1)
    """))
    for defer in (1, 0):
        for shape in range(6):
            for n in (1, 31, 32, 48, 64, 600, 601, 1500, 1501, 3000):
                total += compare(vm, f"{defer},{n},1,{shape},1,1,false", expected=int(n >= 32))
            for pattern, t in ((0, 8.9), (0, 0.27), (1, 2.3), (0, 100000.5)):
                total += compare(vm, f"{defer},480,{t},{shape},7,{pattern},true")
        for branch in ("'error'", "false", "{}"):
            total += compare(vm, f"{defer},480,4,3,9,0,true", branch)
    for kind in range(-4, 5):
        for shape in (0, 1, 3, 5):
            for mode in ("nil", 1, 2, 3, 4):
                total += int(check(vm, f"""
                    config(1,256,2.34,{shape},7,0,true)
                    collision({kind},{mode})
                    return compare('fast',1)
                """))
    for mode in (0, 5):
        total += int(check(vm, f"config(1,64,1,1,1,1,false); collision(4,{mode}); return compare('fast',0)"))
    for kind in (-4, -3, -2, -1, 0, 1, 2, 3, 4):
        total += int(check(vm, f"config(1,3000,2,1,1,1,false); collision({kind}); return compare('fast',1)"))
    for shape in range(8):
        for n in (32, 600, 601, 1500, 1501, 3000):
            total += int(check(vm, f"config(1,{n},2,0,1,1,false); path({shape}); return compare('fast',1)"))
        for tour in range(4):
            for arrival in range(6):
                total += int(check(vm, f"""
                    config(1,203,4.78,3,5,0,true)
                    target({tour},{arrival})
                    path({shape})
                    collision(4,1)
                    return compare('fast',1)
                """))
    for tour in range(4):
        for arrival in range(6):
            total += int(check(vm, f"""
                config(1,3000,2,1,1,1,false)
                target({tour},{arrival})
                return compare('fast',1)
            """))
    total += int(check(vm, "config(1,600,2,1,1,1,false); path(0); sample_points=true; return compare('fast',0)"))
    # A real PathBus sample needs the script path even though the hidden
    # selector with polar or explicit waypoints above is VM-compatible.
    total += int(check(vm, "config(1,600,2,1,1,1,false); path(6); ep_polar=0; return compare('fast',0)"))
    # Cover every AVX2 tail and changes in active lanes from age, stops and kills.
    for n in (*range(32, 40), 599, 600, 601, 1499, 1500, 1501, 2999, 3000):
        for mods in ("curl()", "curl() collision(-1)", "curl(1200,.1) path(7)", "curl(5,.0005) target(2,0)",
                     "curl() target(1,1) collision(4,1)", "curl() path(5) target(3,2) collision(-4)"):
            total += int(check(vm, f"config(1,{n},2,1,1,1,false); {mods}; return compare('fast',1)"))
    for mode in ("'fast'", "'error'", "false", "{}"):
        total += int(check(vm, f"""
            config(1,513,8.56,2,4,0,true)
            path(7) target(1,2) collision(4,1) curl(710,.06)
            return compare({mode},1)
        """))
    print(f"Native particle batches: {total} exact scalar field comparisons", flush=True)
    if timed:
        for defer in (1, 0):
            for n in (32, 48, 64, 480, 1500, 3000):
                bench(vm, defer, n)
        for kind in (-1, -3, 1, -4, 4):
            bench(vm, 1, 3000, kind)
        for mods in ("path(0)", "path(5)", "path(7)", "target(0,0)", "target(1,0)", "target(3,0)"):
            bench(vm, 1, 3000, None, mods)
        bench(vm, 1, 3000, 4, "path(7) target(1,0)")
        for count in (32, 48, 480, 1500, 3000):
            bench(vm, 1, count, None, "curl()")
        bench(vm, 1, 3000, 4, "path(7) target(1,0) curl()")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--core", required=True, type=Path)
    parser.add_argument("--bridge", required=True, type=Path, help="Test-only boids_host.dll")
    parser.add_argument("--bench", action="store_true")
    opts = parser.parse_args()
    dll = v.find_luajit_dll(None)
    if not dll:
        raise SystemExit("Set LUAJIT_DLL to the local LuaJIT library.")
    module, runtime = Core(opts.core), v.LuaJITVM(dll)
    try:
        run(runtime, module, opts.bridge, opts.bench)
    finally:
        runtime.close()
        module.close()

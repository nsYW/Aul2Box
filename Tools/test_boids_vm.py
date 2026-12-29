"""Exercise the Sim script's scalar and private-VM Boids branches with identical inputs."""
import argparse
import ctypes as c
import math
from pathlib import Path
from random import Random
from statistics import median
from time import perf_counter

import verify_all as v
from test_lua_vm import Core
from test_luajit_runtime import LIBRARY, check


SIM = LIBRARY.parent / "[Aul2Box_Pack]" / "@Aul2Box_Sim.obj2"
NAME = "vm_boids_step"


def install(vm):
    source = SIM.read_text(encoding="utf8")
    for _, chunk in v.split_bundle(source, SIM.stem):
        check(vm, f"assert(loadstring([====[{chunk}]====]))")
    a = source.index("local catchup = math_floor(safe_clamp(frame - st.frame, 0, 90, 0))")
    b = source.index("\ngrid:clear()\nlocal px, py, pz, cu", a)
    check(vm, f"""
        package.preload.aul2box=assert(loadstring([====[{LIBRARY.read_text(encoding='utf8')}]====]))
        local G=require("aul2box")
        local function safe_clamp(v,lo,hi) return math.max(lo,math.min(hi,v)) end
        local math_floor,math_max,math_sqrt=math.floor,math.max,math.sqrt
        local fake={{}}
        G.core=function() return fake end
        function tick(st,frame,dt,rad,sep_v,ali_v,coh_v,spd_v,hw,hh,hd)
            local n_nodes,rad2=#st.px,rad*rad
            local grid=G.SpatialHashGrid.new(rad,true)
            {source[a:b]}
        end
        function simulate(branch,loops)
            local calls=0
            if branch=='bridge' then
                fake.vm_boids_step=function(...)
                    local out=boids_bridge(...)
                    if out then calls=calls+1 end
                    return out
                end
            elseif branch~=nil then
                fake.vm_boids_step=function(...)
                    calls=calls+1
                    assert(select('#',...)==16)
                    if branch=='error' then error('busy') end
                    return branch
                end
            else fake.vm_boids_step=nil end
            local a=input
            local st={{px=a[1],py=a[2],pz=a[3],vx=a[4],vy=a[5],vz=a[6],frame=0}}
            for i=1,loops do
                tick(st,st.frame+a[7],unpack(a,8,16))
            end
            assert(st.frame==a[7]*loops)
            return calls
        end
        function export()
            local values={{}}
            for axis=1,6 do
                for _,x in ipairs(input[axis]) do
                    values[#values+1]=string.format("%.17g",x)
                end
            end
            return table.concat(values,",")
        end
    """)


def scenario(n, steps, radius=130, speed=90, fps=60, seed=2026):
    rng = Random(seed)
    planes = [[rng.uniform(-extent, extent) for _ in range(n)]
              for extent in (600, 333, 180, 85, 85, 85)]
    if n >= 5:
        for axis in planes[:3]:
            axis[:5] = [-radius, radius, 0., 0., .001]
    return (*planes, steps, 1 / fps, radius, 1.6, 1.2, .9, speed, 589., 331., 180.)


def lua_literal(value):
    if isinstance(value, list):
        return "{" + ",".join(map(repr, value)) + "}"
    return repr(value)


def load(vm, args):
    check(vm, "input={" + ",".join(map(lua_literal, args)) + "}")


def compare(vm, core, args, routed):
    load(vm, args)
    check(vm, "simulate(nil,1)")
    old = list(map(float, check(vm, "return export()").split(",")))
    new = core.call(args, NAME)
    if new != old:
        assert isinstance(new, list) and len(new) == len(old), (args[6:], type(new))
        i = next(i for i, ab in enumerate(zip(old, new)) if ab[0] != ab[1])
        raise AssertionError((len(args[0]), args[6:], i, old[i], new[i]))
    for branch in (lua_literal(new), "false", "{}", "'error'"):
        load(vm, args)
        calls = int(check(vm, f"return simulate({branch},1)"))
        assert calls == int(routed), (calls, len(args[0]), args[6:])
        assert list(map(float, check(vm, "return export()").split(","))) == old
    return len(old)


def bench(vm, args):
    n, steps = len(args[0]), args[6]
    loops = max(1, min(32, 2500 // (n * steps)))
    native, scalar = [], []
    for _ in range(9):
        load(vm, args)
        start = perf_counter()
        check(vm, f"simulate(nil,{loops})")
        scalar.append((perf_counter() - start) * 1e6 / loops)
        expected = check(vm, "return export()")
        load(vm, args)
        start = perf_counter()
        assert int(check(vm, f"return simulate('bridge',{loops})")) == loops
        native.append((perf_counter() - start) * 1e6 / loops)
        assert check(vm, "return export()") == expected
    before, after = median(scalar[2:]), median(native[2:])
    print(f"n={n} steps={steps} radius={args[8]} scalar {before:.2f} us "
          f"module with Lua C API callbacks {after:.2f} us ({before/after:.2f}x)", flush=True)


def reject_bad_inputs(core):
    args = scenario(20, 3)
    for index, bad in [(0, []), (1, [1]), (2, [1] * 2001), (3, [math.nan] * 20),
                       (5, [math.inf] * 20), (6, 1.5), (6, 91), (6, 0), (7, .0001),
                       (8, 2001), (9, -1), (11, math.nan), (13, 4097)]:
        value = list(args)
        value[index] = bad
        assert core.call(value, NAME) is False, index
    assert core.call(args[:-1], NAME) is False


def attach(vm, core, path, name=NAME, alias=b"boids_bridge"):
    # A C++ Script2 stand-in handles the numbers in the calling LuaJIT state.
    # Timing Python callbacks here would charge six interpreter crossings per agent.
    bridge = c.CDLL(str(path.resolve(strict=True)))
    bridge.setup.argtypes = [c.c_void_p]
    assert bridge.setup(core.functions[name])
    vm.lib.lua_pushcclosure.argtypes = (c.c_void_p, c.c_void_p, c.c_int)
    vm.lib.lua_setfield.argtypes = (c.c_void_p, c.c_int, c.c_char_p)
    vm.lib.lua_pushcclosure(vm.L, bridge.invoke, 0)
    vm.lib.lua_setfield(vm.L, -10002, alias)
    vm.boids_host = bridge


def run(vm, core, bridge):
    install(vm)
    reject_bad_inputs(core)
    total = 0
    for n, steps, r, route in [(1, 1, 10, False), (20, 90, 10, False), (127, 3, 600, False),
                               (128, 1, 300, True), (180, 8, 130, True), (320, 1, 2000, True),
                               (512, 5, 300, True), (2000, 1, 10, False), (2000, 1, 130, True),
                               (2000, 2, 2000, True), (180, 90, 130, True)]:
        total += compare(vm, core, scenario(n, steps, r), route)
    total += compare(vm, core, scenario(180, 4, speed=0, fps=1), True)
    total += compare(vm, core, scenario(180, 7, speed=400, fps=1000), True)
    print(f"Boids {total} exact scalar comparisons, including routing and busy/error fallback", flush=True)
    if bridge:
        attach(vm, core, bridge)
        for n in (180, 500, 2000):
            for steps, radius in [(1, 130), (4, 130), (1, 2000)]:
                bench(vm, scenario(n, steps, radius))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--core", required=True, type=Path)
    parser.add_argument("--bench", type=Path, help="Pass the test-only boids_host.dll for timing")
    opts = parser.parse_args()
    dll = v.find_luajit_dll(None)
    if not dll:
        raise SystemExit("Set LUAJIT_DLL to the local LuaJIT library.")
    module, runtime = Core(opts.core), v.LuaJITVM(dll)
    try:
        run(runtime, module, opts.bench)
    finally:
        runtime.close()
        module.close()

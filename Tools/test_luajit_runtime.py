"""Exercise the bundled Lua libraries in isolated VMs without starting the editor."""
from pathlib import Path
from statistics import median
from time import perf_counter

import verify_all as v


LIBRARY = Path(__file__).resolve().parents[1] / "Script" / "aul2box.lua"


def check(vm, source):
    ok, message = vm.run(source, "runtime")
    if not ok:
        raise RuntimeError(message)
    return message


def isolated(dll, program):
    vm = v.LuaJITVM(dll)
    try:
        text = LIBRARY.read_text(encoding="utf8")
        check(vm, f'package.preload.aul2box=assert(loadstring([====[{text}]====]))')
        return check(vm, program)
    finally:
        vm.close()


RELOAD = """
local start, calls = jit.opt.start, 0
jit.opt.start = function(...)
    calls = calls + 1
    return start(...)
end
jit.off()
local first = require("aul2box")
assert(calls==0 and not jit.status() and first.opt.info().jit_profile=="host")
jit.on()
package.loaded.aul2box = nil
local second = require("aul2box")
assert(calls==0 and second.opt.info().jit_profile=="host")
package.loaded.aul2box = nil
local third = require("aul2box")
assert(calls==0 and third.opt.info().jit_profile=="host")
assert(second.opt.jit_tune("render"))
assert(third.opt.jit_tune("balanced"))
assert(second.opt.info().jit_profile=="balanced")
package.loaded.aul2box = nil
assert(require("aul2box").opt.info().jit_profile=="balanced" and calls==2)
return "disabled JIT, reload and manual profile passed"
"""


TRACE_PRESSURE = """
local util = require("jit.util")
assert(require("aul2box").opt.jit_tune("render"))
-- These independent chunks do not load or call the suite.
local chunks = {}
local function run()
    for i=1,4608 do
        local fn=assert(loadstring("local x=0 for i=1,40 do x=x+i end return x","@draw_"..i))
        chunks[i]=fn
        assert(fn()==820)
    end
    local count=0
    for i=1,8192 do
        if not util.traceinfo(i) then break end
        count=i
    end
    assert(count>4096, "trace cache reset under load: "..count)
    return tostring(count).." live traces after 4608 hot loops"
end
jit.off(run)
return run()
"""


BRIDGE = """
local r=require("aul2box").render
local mod={dispatch_status=function() return 1 end}
local host={module=function(name) if name=="GfxCore_GPU" then return mod end end,
            effect=function() end}
local function read(src,params)
    assert(src[1]=="object" or src[1]=="tempbuffer" or src[1]==nil)
    assert(not params[1])
end
jit.off(read)
function mod.prepare_shader(name,dst,src,params)
    read(src,params)
    return 123
end
local function bench(n,fn)
    collectgarbage("collect")
    collectgarbage("stop")
    local base=collectgarbage("count")
    for i=1,n do
        local s=i%3==1 and "object" or (i%3==2 and "tempbuffer" or nil)
        assert(fn(host,"jfa_seed","object",s))
    end
    local delta=collectgarbage("count")-base
    collectgarbage("restart")
    return delta
end
function batch(n)
    local a=bench(n,r.pixel)
    local b=bench(n,r.compute)
    return tostring(a+b)
end
function check_sources()
    local last, expected, params, expected_params
    function mod.prepare_shader(name,dst,src,values)
        assert(src[1]==expected and values==expected_params)
        last=src
        return 123
    end
    expected_params={42}
    local function draw(s)
        expected=type(s)=="table" and s[1] or s
        assert(r.pixel(host,"seed","object",s,expected_params))
        return last
    end
    local src={"object","framebuffer"}
    assert(draw(src)==src)
    local first=draw("cache:stable")
    assert(first==draw("cache:stable"))
    for i=1,2000 do draw("cache:animated"..i) end
    assert(first[1]=="cache:stable" and draw("cache:stable")==first)
    assert(draw("cache:uncached")~=draw("cache:uncached"))
    host.pixelshader=function(_,_,s) assert(s=="object") end
    mod.prepare_shader=function() error("simulate rejected submission") end
    r.pixel(host,"seed","object","object")
    return "array ownership, bounded names and host fallback passed"
end
return batch(1000)
"""


ROUTES = """
local B = require("aul2box")
local function reply(index) return index end
if jit then jit.off(reply) end -- Keep a real call boundary in the timing loop.
local modules = {
    aul2box_core={particle_emit=reply}, ParticleFX={prepare_particles=reply},
    GfxCore_GPU={prepare_kawase_bloom=reply}, AudioKit={frame_band_rms=reply},
    PerfOpt={record_metric=reply}
}
local probes = {}
obj = {module=function(name)
    probes[name]=(probes[name] or 0)+1
    return modules[name]
end}
function route_batch(n)
    local sum=0
    for i=1,n do
        sum=sum+B.particle("emit",i,nil,0,false,nil)
        sum=sum+B.particle("prepare",i,nil,0,false,nil)
        sum=sum+B.api.gpu("prepare_kawase_bloom",i,0,false)
        sum=sum+B.audio("band",i,false)
        sum=sum+B.api.metrics("record",i,nil,false)
    end
    assert(sum==5*n*(n+1)*.5)
    for _,count in pairs(probes) do assert(count==1) end
    return sum
end
function check_routes()
    local old=modules.ParticleFX
    old.prepare_particles=function(...) return select("#",...),... end
    local n,a,b,c,d,e=B.particle("prepare",1,nil,0,false,nil)
    assert(n==5 and a==1 and b==nil and c==0 and d==false and e==nil)
    old.prepare_particles=nil
    local none,why=B.particle("prepare",42)
    assert(none==nil and why=="operation unavailable: particlefx.prepare_particles")
    local bridge={frame_band_rms=function() return 42 end}
    modules.AudioKit_Bridge=bridge
    assert(B.audio("band",13)==13) -- initial alias miss remains cached
    B.reset_core_probe()
    assert(B.audio("band",13)==42 and B.render.module(obj,"AudioKit")==modules.AudioKit)
    assert(B.render.module(obj,"AudioKit_Bridge")==bridge)
    local core=B.core
    B.core=function() return {particle_emit=function() return 7 end} end
    assert(B.particle("emit",1)==7)
    B.core=core
    local second={module=function() return modules.ParticleFX end}
    obj.module=function(key)
        assert(B.render.module(second,"gfx")==modules.ParticleFX)
        return modules.GfxCore_GPU
    end
    assert(B.gpu_native()==modules.GfxCore_GPU)
    assert(B.render.module(second,"gfx")==modules.ParticleFX)
    obj.module=nil
    assert(not B.gpu_native() and not B.particle("emit",1))
    return "dynamic providers, reentrant lookup, alias reset and exact varargs passed"
end
return route_batch(128)
"""


def time_routes(dll):
    vm = v.LuaJITVM(dll)
    try:
        text = LIBRARY.read_text(encoding="utf8")
        check(vm, f'package.preload.aul2box=assert(loadstring([====[{text}]====]))')
        check(vm, ROUTES)
        times = []
        for _ in range(7):
            start = perf_counter()
            check(vm, "return route_batch(50000)")
            times.append(1000 * (perf_counter() - start))
        print(f"{dll.name}: 250000 mock API calls, median {median(times):.2f} ms")
        print(check(vm, "return check_routes()"))
    finally:
        vm.close()


def sample_checks():
    """Exact integer oracle for the four sample channels, including carry boundaries."""
    mask = (1 << 32) - 1
    rows = []
    for i in [0, -1, 1 << 31, mask, 1 << 32, *range(1, 257)]:
        args = (i, -i, 3*i + 1, i % 7, i*458769, i*177)
        a, b, c, d, key0, key1 = [x & mask for x in args]
        for _ in range(10):
            hi0, lo0 = divmod(a * 0xD2511F53, 1 << 32)
            hi1, lo1 = divmod(c * 0xCD9E8D57, 1 << 32)
            a, b, c, d = hi1 ^ b ^ key0, lo1, hi0 ^ d ^ key1, lo0
            key0 = (key0 + 0x9E3779B9) & mask
            key1 = (key1 + 0xBB67AE85) & mask
        rows.append("{" + ",".join(map(str, (*args, a, b, c, d))) + "}")
    return """
local draw = require("aul2box").philox4x32
local cases = {""" + ",".join(rows) + """}
for _,v in ipairs(cases) do
    local a,b,c,d = draw(v[1],v[2],v[3],v[4],v[5],v[6])
    assert(a*2^32==v[7] and b*2^32==v[8] and c*2^32==v[9] and d*2^32==v[10])
end
return #cases.." exact four-channel samples"
"""


def main():
    dll = v.find_luajit_dll(None)
    if not dll:
        raise FileNotFoundError("AviUtl2 LuaJIT DLL required")
    print(isolated(dll, RELOAD))
    print(isolated(dll, TRACE_PRESSURE))
    time_routes(dll)
    samples = sample_checks()
    print("LuaJIT:", isolated(dll, samples))
    print("JIT disabled:", isolated(dll, "jit.off()\n" + samples))
    print("Without FFI:", isolated(dll, """
package.loaded.ffi=nil
package.preload.ffi=function() error("FFI disabled") end
assert(not require("aul2box")._HAS_FFI)
""" + samples))
    lua = dll.with_name("lua.dll")
    if lua.is_file():
        time_routes(lua)
        print("Lua 5.1:", isolated(lua, samples))
        print(isolated(lua, """
local info=require("aul2box").opt.info()
assert(not info.is_luajit and info.jit_profile=="host")
return "Lua 5.1 fallback passed"
"""))
    vm = v.LuaJITVM(dll)
    try:
        text = LIBRARY.read_text(encoding="utf8")
        check(vm, f'package.preload.aul2box=assert(loadstring([====[{text}]====]))')
        check(vm, BRIDGE)
        times, sizes = [], []
        for _ in range(5):
            start = perf_counter()
            sizes.append(float(check(vm, "return batch(100000)")))
            times.append(1000 * (perf_counter() - start))
        print(f"200000 mock submissions, median {median(times):.2f} ms, {median(sizes):.1f} KiB")
        assert median(sizes) < 256, "unexpected per-command table allocation"
        print(check(vm, "return check_sources()"))
    finally:
        vm.close()


if __name__ == "__main__":
    main()

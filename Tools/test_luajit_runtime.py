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
assert(calls==1 and second.opt.info().jit_profile=="render")
package.loaded.aul2box = nil
local third = require("aul2box")
assert(calls==1 and third.opt.info().jit_profile=="render")
assert(third.opt.jit_tune("balanced"))
assert(second.opt.info().jit_profile=="balanced")
package.loaded.aul2box = nil
assert(require("aul2box").opt.info().jit_profile=="balanced" and calls==2)
return "disabled JIT, reload and manual profile passed"
"""


TRACE_PRESSURE = """
local util = require("jit.util")
assert(require("aul2box").opt.info().jit_profile=="render")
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


def main():
    dll = v.find_luajit_dll(None)
    if not dll:
        raise FileNotFoundError("AviUtl2 LuaJIT DLL required")
    print(isolated(dll, RELOAD))
    print(isolated(dll, TRACE_PRESSURE))
    lua = dll.with_name("lua.dll")
    if lua.is_file():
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

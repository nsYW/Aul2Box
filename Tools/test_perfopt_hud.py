"""Run the PerfOpt HUD with AviUtl2 LuaJIT, including inline chunk names and trace storms."""

from pathlib import Path

import verify_all as v


SCRIPT = Path(__file__).resolve().parents[1] / "Script"


def program():
    body = (SCRIPT / "[PerfOpt]" / "PerfOpt_ProfilerHUD.anm2").read_text(encoding="utf-8")
    lib = (SCRIPT / "aul2box.lua").read_text(encoding="utf-8")
    yield v._parse_header_bindings(body, 0)[0]
    yield f'package.preload.aul2box=assert(loadstring([====[{lib}]====],"@aul2box.lua"))'
    yield f'local hud=assert(loadstring([====[{body}]====]))'
    yield r"""
local opt = require("aul2box").opt
local jit, util = require("jit"), require("jit.util")
local function nop() end
local text, saving, metrics, alerts = nil, false, 0, {}
local native = {
    record_alert=function(_,s) alerts[#alerts+1]=s end,
    get_metrics=function() metrics=metrics+1; return {} end
}
obj = {
    w=1280, h=720, getinfo=function(q) return q=="saving" and saving end,
    module=function() return native end, getpixeldata=nop,
    setfont=nop, setoption=nop, clearbuffer=nop, draw=nop, pixelshader=nop, copybuffer=nop,
    load=function(k,s) if k=="text" then text=s end; return 480,240 end
}
assert(#util.funcinfo(hud,1).source>16000)
assert(opt.trace_audit_start(true))
hud_mode=1
for i=1,100 do hud() end
opt.trace_audit_stop()

-- Use real funcinfo but deterministic events, independent of the VM's hot loop thresholds.
local trace
jit.attach=function(cb,event) trace=event and cb end
assert(opt.trace_audit_start(true))
local sources={hud,assert(loadstring("return 1", "@C:\\scripts\\テスト.lua")),
               assert(loadstring("return 1", "@/dir/another.lua"))}
for i=1,70 do
    sources[#sources+1]=assert(loadstring("return 1","-- chunk "..i.."\n"..string.rep("x",2048).."/shader"))
end
for i=1,1600 do
    local fn=sources[(i*i+17*i)%#sources+1]
    if i%3==0 then trace("start",i,fn,1,0,-1) else trace("abort",i,fn,1,8) end
    if i%41==0 then
        local all,top=opt.trace_audit_report(),opt.trace_audit_report(6)
        assert(all.abort_count+all.stitch_count==i and #top.events==6)
        for j,r in ipairs(top.events) do
            local ref=all.events[j]
            assert(ref.source==r.source and ref.kind==r.kind and ref.count==r.count)
        end
        top.events[1].count=-1
        assert(opt.trace_audit_report(1).events[1].count>0)
    end
end
assert(#opt.trace_audit_report(0).events==0)
assert(opt.trace_audit_start(true) and #opt.trace_audit_report().events==0)
for _,fn in ipairs(sources) do trace("abort",1,fn,1,8) end
hud()
assert(text:find("テスト.lua",1,true) and text:find("another.lua",1,true))
assert(not text:find("shader") and #text<900 and select(2,text:gsub("\n",""))==8)
assert(metrics==0 and #alerts>=#sources)
for _,s in ipairs(alerts) do assert(#s<=240 and not s:find("%c")) end
hud_mode=0
hud()
assert(metrics==1)
hud_mode=1
obj.getpixeldata()
assert(opt.readback_audit_report().total_readbacks==1)
text=nil; saving=true
hud()
assert(not text and not trace and obj.getpixeldata==nop)
assert(not opt.trace_audit_report().active and not opt.readback_audit_report().active)
return "PerfOpt HUD passed: inline shader source, UTF-8 paths, ranked events, counters and export cleanup"
"""


if __name__ == "__main__":
    vm = v.LuaJITVM(v.find_luajit_dll(None))
    try:
        ok, message = vm.run("\n".join(program()), "perfopt_hud")
        if not ok:
            raise RuntimeError(message)
        print(message)
    finally:
        vm.close()

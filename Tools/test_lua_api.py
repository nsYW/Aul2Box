"""Run public Lua API calls in LuaJIT without loading external plugins or changing the clipboard."""
import re

import lua_api
import verify_all as v


def program():
    common, shortcuts, groups, exports = lua_api.catalog()
    source = lua_api.LIBRARY.read_text(encoding="utf-8")
    modules = dict(re.findall(r'{ key = "(\w+)",\s+mod = "(\w+)"', source))
    yield f'package.preload.aul2box=assert(loadstring([====[{source}]====]))'
    yield 'local B = require("aul2box"); local routes = {}'
    for name in common:
        yield f'assert(type(B.{name})=="function" and B.common.{name}==B.{name})'
    for name in shortcuts:
        yield f'assert(B.{name}==B.api.{name})'
    for name, actions in groups.items():
        for action, (provider, method) in actions.items():
            if provider in ("fx", "shader", "input", "admin", "lua"):
                if provider in ("shader", "lua"):
                    yield f'assert(type(B.{method})=="function", "{method}")'
                continue
            yield f'routes[#routes+1]={{"{name}", "{action}", "{modules[provider]}", "{method}"}}'
    for provider, method in exports:
        if method in lua_api.SPECIAL:
            action = lua_api.SPECIAL[method]
            yield f'routes[#routes+1]={{"module", "{action}", "{modules[provider]}", "{method}", "{provider}"}}'
    yield f"""
local function count(t)
    local n=0
    for _ in pairs(t) do n=n+1 end
    return n
end
assert(count(B.common)=={len(common)} and count(B.api)=={len(groups)} and #routes=={len(exports)})
""" + r"""
assert(B.common.clamp(10,0,2)==2)
assert(B.motion("preset",1,0.25,0,1,1)==0.25)
assert(B.api.curve("bezier",0.5,0,0,1,1)==0.5)
local r,g,b=B.color("from_hex",0x1f7fff)
assert(B.color("to_hex",r,g,b)==0x1f7fff)
assert(B.api.math("lerp",2,4,.5)==3)
assert(not pcall(B.api.blur,"nonexistent",{}))
assert(not B.has_core())
local none,err=B.api.particle("create",10)
assert(none==nil and err:find("core"))
assert(not B.source("layer",0))
assert(not B.blur("gaussian",{radius=20}))

-- Every native call must reach the original module and pass nil, zero, false
-- and opaque handles through unchanged. The two Anime4K paths stay distinct.
local modules,probes={},{}
for _,route in ipairs(routes) do
    local mod,key=route[3],route[4]
    modules[mod]=modules[mod] or {}
    modules[mod][key]=function(...)
        return mod,key,select("#",...),...
    end
end
local function loader(mod)
    probes[mod]=(probes[mod] or 0)+1
    if mod=="AudioKit_Bridge" then error("missing alias") end
    return modules[mod]
end
obj={module=loader,w=640,h=360,frame=8,layer=1}
assert(B.core()==modules.aul2box_core and B.native==B.core)
assert(count(probes)==1,"eager module probe")
local handle={}
for _,route in ipairs(routes) do
    local family,action,mod,method,provider=unpack(route)
    local fn=B.api[family]
    if provider then
        local dst,called,n,token=fn(action,provider,37)
        assert(dst==mod and called==method and n==1 and token==37,method)
    else
        local dst,called,n,a,b,c,d,e=fn(action,handle,nil,0,false,nil)
        assert(dst==mod and called==method and n==5, family.."."..action)
        assert(a==handle and b==nil and c==0 and d==false and e==nil)
    end
end
for name,n in pairs(probes) do assert(n==1,name) end
assert(B.api.module("has","gfx") and B.api.module("list").audio)
local old=B.core()
local stub={info=function() return 42 end}
obj.module=function(key) if key=="aul2box_core" then return stub end end
assert(B.core()~=old and B.api.resource("info")==42)
assert(not B.has_gpu_native() and not B.caps().gfx)
local result,reason=B.api.resource("is_valid",1)
assert(result==nil and reason:find("is_valid"))
obj.module=loader
B.reset_core_probe()
assert(B.core()==old and probes.aul2box_core==2)
modules.GfxCore_GPU.dispatch_status=function(tok) return tok end
assert(B.api.module("check","gfx",1,true))
assert(not B.api.module("check","gfx",2,true))
assert(not pcall(B.api.module,"check","gfx",3,true))
assert(not B.api.module("clear","gfx")) -- do not substitute clear_vram_cache

local loads,calls={},{}
obj.load=function(kind,id,effects)
    loads[#loads+1]={kind,id,effects}
    obj.w,obj.h=16,32
    return id~="missing.png"
end
obj.copybuffer=function(dst,src)
    if dst=="object" then obj.w,obj.h=640,360 end
    return src~="cache:missing"
end
assert(not B.source("layer",1) and not B.source("layer",2.5) and #loads==0)
local cache,w,h=B.source("layer",3,"map")
assert(cache=="cache:map" and w==16 and h==32 and obj.w==640 and obj.h==360)
assert(loads[1][1]=="layer" and loads[1][2]==3 and loads[1][3]==false)
assert(B.source("image","a.png","cache:file")=="cache:file" and loads[2][1]=="image")
assert(not B.source("image","missing.png","map") and obj.w==640 and obj.h==360)
assert(B.source("cache","map","copy")=="cache:copy" and not B.source("cache","missing","copy"))
obj.pixelshader=function(name,target,src,params)
    calls[#calls+1]={name,target,src,params}
    return true
end
assert(B.blur("gaussian",{radius=20,linear=true}) and #calls==4)
assert(calls[1][4][4]==1 and calls[2][4][4]==0 and calls[3][4][4]==0 and calls[4][4][4]==2)
assert(math.abs(calls[1][4][3]^2*2-400)<1e-10 and calls[4][2]=="object")
assert(B.blur("motion",{angle=45,length=50}))
local motion=calls[5][4]
assert(motion[3]==2 and motion[4]==50 and math.abs(motion[5]-motion[6])<1e-10)
assert(B.warp("vortex",{strength=80}))
local warp=calls[6][4]
assert(warp[3]==7 and math.abs(warp[21]-math.rad(80))<1e-10)
assert(B.blur("gaussian",{radius=0}) and B.blur("motion",{length=0}) and B.warp("vortex",{strength=0}))
assert(#calls==6)
B.noise("texture",{target="tempbuffer",scale=4})
assert(calls[7][2]=="tempbuffer")
return "24 common, 48 groups, " .. #routes .. " native routes, bridge reload, image and shader checks passed"
"""


if __name__ == "__main__":
    lua_api.check()
    vm = v.LuaJITVM(v.find_luajit_dll(None))
    try:
        ok, result = vm.run("\n".join(program()), "lua_api")
        if not ok:
            raise RuntimeError(result)
        print(result)
    finally:
        vm.close()

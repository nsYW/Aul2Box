"""Run the actual curve-envelope section against a recording drawpoly target."""
from pathlib import Path
import argparse

import verify_all as v

ROOT = Path(__file__).resolve().parents[1]


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--luajit", type=Path)
    dll = v.find_luajit_dll(parser.parse_args().luajit)
    if not dll:
        raise SystemExit("Pass the path to luaJIT.dll via --luajit")
    body = (ROOT / "Script" / "[Aul2Box_Pack]" / "@Aul2Box_Lens.anm2").read_text("utf8")
    body = body.split("\n@伸縮と変形\n")[1].split("\n@")[0]
    paths = (ROOT / "Script" / "aul2_path_cloner.lua").read_text("utf8")
    vm = v.LuaJITVM(dll)
    try:
        ok, msg = vm.run(
            "package.preload.aul2_path_cloner=assert(loadstring([====[" + paths + "]====]))\n"
            "local render=assert(loadstring([====[" + v._bind_host_controls(body) + "]====]))\n"
            + EXERCISE, "envelope"
        )
        if not ok:
            raise RuntimeError(msg)
        print(msg)
    finally:
        vm.close()


EXERCISE = r"""
local path = require("aul2_path_cloner").PathBus
local result,handleCount,padW,padH,masked,tests,curveCalls=nil,0,0,0,false,0,0
local function eq(a,b) assert(math.abs(a-b)<1e-5,tostring(a).." vs "..tostring(b)) end
package.loaded.aul2box={motion_ease=function(o,p,m,id,s)
    assert(s==2 and m==2)
    curveCalls=curveCalls+1
    return p*p
end}
package.loaded.aul2_mask_vector={MaskBus={
    get=function() return {} end,
    apply_effect_mask=function() masked=true end
}}
obj={w=720,h=180,time=0,frame=10,scene_id=1,
    setanchor=function(key,n,mode,_,_,a)
        assert(n==4 and mode=="line" and #a==8)
        handleCount=handleCount+1
    end,
    setoption=function(k,v,w,h) if v=="tempbuffer" then padW,padH=w,h end end,
    clearbuffer=function() end,copybuffer=function() end,
    drawpoly=function(verts,n)
        assert(result==nil and n==4 and #verts<=4096 and #verts>0)
        result=verts
    end}
sd_mode=5
env_time=3
env_delay=0
env_arc=1
env_handles=1
local function draw(shape,p)
    result,handleCount=nil,0
    tests=tests+1
    env_progress,env_shape=p,shape
    render()
    if not result then return end
    for _,v in ipairs(result) do
        assert(v[1]==v[1] and v[2]==v[2] and v[4]>=0 and v[4]<=1 and v[5]>=0 and v[5]<=1)
    end
    local prev=0
    for i=1,#result,8 do
        local a,b=result[i],result[i+1]
        assert(a[4]>=prev and b[4]>=a[4])
        if i>1 then assert(a==result[i-7]) end
        eq(a[5],0)
        prev=b[4]
    end
    eq(prev,1)
    return result[1],result[8*24+1],result[#result-1]
end
path.publish(obj,1,{{-420,0,0},{0,-125,0},{420,0,0}}, {curve_type="catmull"})
for i=0,5 do
    local first,middle,last=draw(i,0)
    eq(first[1],-360);eq(first[2],-90);eq(last[1],360);eq(last[2],90)
    assert(handleCount==(i==4 and 2 or 0))
    for _,t in ipairs({20,50,80,100}) do assert(draw(i,t)) end
end
obj.frame=11
assert(not draw(5,100))
obj.frame=10
local _,bend=draw(5,100)
assert(bend[2]<-180)
env_top={-410,-160,-140,-90,140,-90,400,-140}
local first=draw(4,100)
eq(first[1],-410);eq(first[2],-160)
obj.saving=true
draw(4,10);assert(handleCount==0)
obj.saving=false
env_delay=65
first=draw(4,50);assert(first[1]<-390)
env_delay=-65
first=draw(4,50);eq(first[1],-360)
env_delay=0
env_time=0
env_secs=1
obj.time=.38
local _,a=draw(0,0)
obj.time=1.62
local _,b=draw(0,0)
eq(a[2],b[2])
obj.time=.38
local _,c=draw(0,0)
eq(a[2],c[2])
env_time=1;obj.time=3
local _,full=draw(0,0)
assert(full[2]<-145)
env_time=2
local _,flat=draw(0,0);eq(flat[2],-90)
env_time=3;env_curve=2
local _,quarter=draw(0,50)
eq(quarter[2],flat[2]+.25*(full[2]-flat[2]));assert(curveCalls>0)
env_curve=0;em_slot=1
draw(4,100);assert(masked and padW>=820 and padH>=320)
draw(4,0);assert(padW==720 and padH==180)
return tests.." envelope checks passed"
"""


if __name__ == "__main__":
    main()

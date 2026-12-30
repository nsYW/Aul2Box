"""Exercise the point cloud paths and optionally compare the original GCv2 math."""
import argparse
from pathlib import Path

import verify_all as v

ROOT = Path(__file__).resolve().parents[1]


def program(original):
    yield v._build_mock_host_lua(ROOT / "Script")
    lib = (ROOT / "Script/aul2box.lua").read_text(encoding="utf8")
    yield f'package.preload.aul2box=assert(loadstring([====[{lib}]====]))'
    path = ROOT / "Script/[Aul2Box_Pack]/@Aul2Box_PixelCloud.anm2"
    src = dict(v.split_bundle(path.read_text(encoding="utf8"), path.stem))["3D点群"]
    init = v._parse_header_bindings(src, 0)[0]
    code = v._bind_host_controls(src.split("local grid, active, an")[0])
    yield f'local init=assert(loadstring([====[{init}]====]))'
    yield f'local run=assert(loadstring([====[{code}\nreturn transform,drive,lag_sample\nend\nreturn render()]====]))'
    yield """
local function make(p)
    local o=__aul2_make_obj(90,300,3,10,false)
    o.getpixel=function() return 97,97 end
    o.getpixeldata=nil
    o.index,o.num=1,3
    o.rand=function(_,_,seed,k) return ((seed or 0)*17+(k or 1)*23)%101 end
    local env=setmetatable({obj=o},{__index=_G})
    setfenv(init,env)()
    env.gv_rx,env.gv_ry,env.gv_rz=0,0,0
    for k,v in pairs(p) do env["gv_"..k]=v end
    local fn,drive,lag=setfenv(run,env)()
    return fn,drive,lag,o
end
local count=0
local function check(a,b)
    assert(math.abs(a-b)<1e-8,tostring(a).." != "..tostring(b))
    count=count+1
end
local t,drive=make({pos_x=20,pos_map_x=5,pos_y=-30,pos_map_y=6,pos_z=5,pos_map_z=4,
                     sca_x=50,sca_y=25,sca_z=-100,sca_map_x=5,sca_map_y=6})
local x,y,z=t(4,1,2,.25,.5,1,0,0,.7,1,2,3)
check(x,1.125+5)
check(y,2.25-15)
check(z,3.5)
local f=make({field_count=1,push_rad=10,push_str=100,field_tint=100,field_color=255,field_alpha=50,field_zoom=100})
local x,y,z,r,g,b,a,zoom=f(0,0,0,0,0,1,0,0,1,3,4,0)
check(x,6) check(y,8) check(b,.5) check(r,.5) check(a,.75) check(zoom,1.5)
local f=make({recolor=1,shift_h=50,shift_a=-10})
local _,_,_,r,g,b,a=f(0,0,0,0,0,1,0,0,1,3,4,0)
check(r,0) check(a,.9) assert(g>0 and b>0)
"""
    if original:
        from legacy_compat import decode, sections
        raw = decode(original).replace("\r", "")
        field = dict(sections(original, raw))["GCv2[Field]"].split("local Field = function")[1].split("GetColorOption")[0]
        delay = dict(sections(original, raw))["GCv2[Delay]"]
        mapping = raw.split("local function Fm(i)")[1].split("-- 座標の生成")[0]
        yield f"""
local function orig(channel,mode,m,freq,ph,am)
    local sin,cos,PI=math.sin,math.cos,math.pi
    local frec,phase,amp,loop,O=freq,ph,am,1/freq,{{shift={{loop=1/freq}}}}
    local function Fm(i){mapping}
    return Mapselect(m,channel,mode)
end
local function lag_ref(obj)
    local getcolortools,GetColorOption={{}},{{}}
    {delay}
    return GetColorOption.delay
end
local Field = function{field}
"""
        yield """
for q=-8,8 do
    local m={}
    for j=1,9 do m[j]=q/4 end
    for j=0,9 do
        for mode=0,3 do check(drive(j,mode,m,2,.75,1.5),orig(j,mode,m,2,.75,1.5)) end
    end
end
for mode=0,1 do
    for _,str in ipairs({-150,0,50,100,200}) do
        local f=make({field_count=1,field_pts={10,10,10},outer=mode,push_rad=10,push_str=str})
        for _,p in ipairs({{10,10,10},{10,20,10},{4,7,11},{-20,45,30}}) do
            local ref=Field(p,{10,10,10},10,str*.01,mode)
            local out={f(0,0,0,0,0,1,0,0,1,unpack(p))}
            for i=1,3 do check(out[i],ref[i]) end
        end
    end
end
for inv=0,1 do
    for ch=0,4 do
        for dir=0,5 do
            local _,_,lag,o=make({lag=.75,lag_r=.25,lag_map=ch,lag_dir=dir,lag_inv=inv})
            o.track0,o.track1,o.track2,o.track3,o.check0=75,ch,dir,25,inv==1
            o.getvalue=function(k,t) return t end
            local ref=lag_ref(o)
            for i=0,4 do
                local m={.1,.6,.9,1}
                local pos=ref.func({o.x,o.y,o.z},4,4,i,3,16+i,m,1,0)
                check(lag(i,3,15+i,m,false),pos[1])
                ref.funcr({0,0,0},4,4,i,3,16+i,m,1,0)
                check(lag(i,3,15+i,m,true),o.rx)
            end
        end
    end
end
"""
    yield 'return tostring(count).." point parameters checked"'


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--original", type=Path, help="Path to the V1 @GetColor-V2R.anm")
    vm = v.LuaJITVM(v.find_luajit_dll(None))
    try:
        ok, result = vm.run("\n".join(program(parser.parse_args().original)), "pointcloud")
        if not ok:
            raise RuntimeError(result)
        print(result)
    finally:
        vm.close()

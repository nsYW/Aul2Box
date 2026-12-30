"""Compare classic entrance transforms, filter arguments and curve handles in LuaJIT."""
import csv
from pathlib import Path

from check_legacy_workflows import SCRIPT, ROUTES, controls, literal
from legacy_compat import decode, sections
from test_classic_routes import run
from verify_all import LuaJITVM, find_luajit_dll, split_bundle

CASES = r"""
local rows={
    {559,{1,37,200,163},{z=51,rx=4,ry=-23,rz=74,as=15},
         {ad_dir=37,ad_dist=200,ad_scale=163,ad_z=51,ad_rx=4,ad_ry=-23,ad_rz=74,ad_ratio=15}},
    {560,{4,7,2,0},{up2=3,dw2=12,lf2=24,rt2=19},
         {ad_t=4,ad_b=7,ad_l=2,ad_r=0,ad_td=3,ad_bd=12,ad_ld=24,ad_rd=19}},
    {560,{4,7,2,0},{up2=-13,dw2=-12,lf2=-24,rt2=-19},
         {ad_t=4,ad_b=7,ad_l=2,ad_r=0,ad_td=-13,ad_bd=-12,ad_ld=-24,ad_rd=-19}},
    {561,{11,26,-20,182},{x2=-45,y2=11,r2=98,w2=23,bk=4},
         {ad_x=11,ad_y=26,ad_ang=-20,ad_width=182,ad_xd=-45,ad_yd=11,ad_angd=98,ad_widthd=23,ad_soft=4}},
    {562,{52,32,11,4},{x=4,y=5,r2=18,s2=91,as2=-12,bk2=10,ht=1,ty=2},
         {ad_x=4,ad_y=5,ad_ang=52,ad_size=32,ad_as=11,ad_soft=4,ad_angd=18,ad_sized=91,ad_asd=-12,ad_softd=10,ad_inv=1}},
    {565,{3,45,12,80},{ty=2},{ad_shift=3,ad_shiftd=45,ad_ang=12,ad_angd=80,ad_channel=2}},
    {566,{1,247,-56,31},{fig="円",col=123,l2=-10},
         {ad_diam=247,ad_diamd=-56,ad_stroke=31,ad_stroked=-10,ad_color=123}},
    {567,{1,215,171,24},{c2=-111,s2=41,h2=20,col=123},
         {ad_angle=215,ad_angled=-111,ad_diam=171,ad_diamd=41,ad_stroke=24,ad_stroked=20,ad_color=123}}
}
local peak,n=0,0
local function equal(a,b)
    if type(a)=="number" then
        local error=math.abs(a-b)
        assert(error<1e-9,tostring(a).." vs "..tostring(b))
        peak=math.max(peak,error)
    else assert(a==b,tostring(a).." vs "..tostring(b)) end
end
local function run_case(body,args,row,secs,power,kind,age)
    local calls={}
    local function add(...)
        for _,x in ipairs({...}) do calls[#calls+1]=x end
    end
    local obj={time=age,totaltime=2,ox=5,oy=-7,oz=3,zoom=.82,aspect=.14,rx=9,ry=5,rz=1,alpha=1,load=add,effect=add}
    for i,v in ipairs(row[2]) do obj["track"..(i-1)]=v end
    if row[1]==559 or row[1]>=566 then obj.track0=secs end
    local env={obj=obj,ta=secs,beki=power,mode=kind,
               package={loaded={aul2box={render={effect=function(o,...) add(...) end}}}}}
    setmetatable(env,{__index={math=math,type=type,tonumber=tonumber,ipairs=ipairs}})
    if args then setfenv(args,env)() end
    env.ad_time,env.ad_power,env.ad_ease=secs,power,kind
    for k,v in pairs(row[args and 4 or 3]) do env[k]=v end
    setfenv(body,env)()
    add(obj.ox,obj.oy,obj.oz,obj.rx,obj.ry,obj.rz,obj.zoom,obj.aspect)
    return calls
end
for _,row in ipairs(rows) do
    for _,s in ipairs({-1,0,1}) do
        for k=0,2 do for p=1,5 do for i=0,8 do
            local a=run_case(old[row[1]],nil,row,s,p,k,i*.25)
            local b=run_case(modern,args[row[1]],row,s,p,k,i*.25)
            assert(#a==#b,row[1])
            for j,v in ipairs(a) do equal(v,b[j]) end
            n=n+1
        end end end
    end
end
for controls=1,16 do
    for i=0,controls+1 do
        local o={frame=i,totalframe=controls+1,ox=0,oy=0,oz=0,rx=0,ry=0,rz=0,zoom=1,alpha=1}
        local e=setmetatable({obj=o,package={loaded={aul2box={}}}},{__index=_G})
        setfenv(args[568],e)()
        e.ad_n,e.ad_canvas=controls,0
        for k=1,controls do e.ad_pts[k*2]=150*math.cos(k) end
        setfenv(modern,e)()
        equal(o.ox,i==0 and 0 or i==controls+1 and 100 or 50*(1-math.cos(i)))
        local original=o.ox
        local shown,draws=0,0
        o.ox,e.ad_preview=0,1
        o.getinfo=function() return false end
        o.draw=function() equal(original,o.ox) draws=draws+1 end
        o.drawpoly=function(vertices,kind,alpha)
            assert(kind==4 and alpha==1 and #vertices==4*(12+e.ad_sub*(controls+1)))
            shown=shown+1
        end
        setfenv(modern,e)()
        equal(o.ox,0)
        o.getinfo=function() return true end
        setfenv(modern,e)()
        equal(o.ox,original)
        assert(shown==1 and draws==1)
    end
end
return string.format("%d ADC reference pairs and 168 handle samples, max error %.9g",n,peak)
"""


def check(vm):
    path = SCRIPT / "[Aul2Box_Pack]/@Aul2Box_Motion.anm2"
    body = dict(split_bundle(path.read_text("utf8"), path.stem))["入場と分割"]
    code = ["local old,args={},{}", f"local modern=assert(loadstring({literal(body)}))"]
    with ROUTES.open(encoding="utf8") as f:
        for row in csv.DictReader(f):
            i = int(row["id"])
            if i not in (559, 560, 561, 562, 565, 566, 567, 568):
                continue
            p = SCRIPT.parents[1] / row["legacy_file"]
            if not p.is_file():
                print("ADC comparison requires the original AviUtl1 animation scripts")
                return
            old = dict(sections(p, decode(p)))[row["legacy_section"]]
            code.append(f"old[{i}]=assert(loadstring({literal(old)}))")
            init = controls(body, False, row["controls"])
            code.append(f"args[{i}]=assert(loadstring({literal(init)}))")
    print(run(vm, "\n".join(code) + CASES, "ADC reference"))


if __name__ == "__main__":
    vm = LuaJITVM(find_luajit_dll(None))
    try:
        check(vm)
    finally:
        vm.close()

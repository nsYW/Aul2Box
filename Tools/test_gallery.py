"""Run the saved rail and midpoint studies in the host-compatible Lua interpreter."""
import math
import re

import generate_gallery as g
import verify_all as v


def run(vm, body, context=""):
    library = (g.ROOT / "Script/aul2box.lua").read_text("utf-8-sig")
    code = "package.preload.aul2box=function()\n"+library+"\nend\nrequire('aul2box')\n"+context+"\n"+body
    ok, result = vm.run(code)
    assert ok, result
    return [float(x) for x in result.split(",")]


def table(seq):
    return "{"+",".join(map(str,seq))+"}"


def test_timing(vm):
    text = (g.OUT/"16_Midpoints.aup2").read_text("utf8")
    rows = re.findall(r"^X=(.*?),([^,\n]+)@Aul2Box_Ease,0\|(.+)$",text,re.M)
    assert len(rows)==9
    assert "effect.name=ベジェ曲線エディタ@Aul2Box_Spline\n軌道番号=1\n" in text
    for (_,key,params),skip in zip(rows[6:],(2,0,3)):
        assert (key,params)==("スマート補間",f"4,101,{skip},0,0.001")
    # The first six rows compare standalone rules. The others read the live graph.
    rows = rows[:6]
    frames = list(map(int,re.search(r"frame=(0,21,.*)",text)[1].split(",")))
    for row,(values,key,params) in enumerate(rows):
        points = list(map(int,values.split(",")))
        ctx = "local times,values,params="+table(frames)+",{"+values+"},{"+params+"}"
        results = run(vm, """
local f
obj={framerate=30,totaltime=6}
function obj.getpoint(k,i)
    if k=="param" then return unpack(params) end
    if k=="num" then return #times end
    if k=="timecontrol" then k,i=i,nil end
    if k=="time" then return (i and times[i+1] or f)/30 end
    if k=="index" then
        for j=2,#times do
            if f<=times[j] then return j-2+(f-times[j-1])/(times[j]-times[j-1]) end
        end
    end
    if type(k)=="number" then return values[k+1] end
end
local function sample()
"""+g.SCRIPTS[key][2]+"""
end
local results={}
for frame=0,179 do
    f=frame
    obj.time,obj.frame=f/30,f
    results[#results+1]=sample()
end
return table.concat(results,",")
""",ctx)
        retained = [range(7),[0,6],[0,2,4,6],[0,1,3,5,6],range(7),[0,2,5,6]][row]
        for j in retained:
            assert abs(results[frames[j]]-points[j])<1e-4,(row,j,results[frames[j]],points[j])
        for a,b in zip(retained,retained[1:]):
            for f in range(frames[a],frames[b]):
                if row==4:
                    assert min(points[a],points[b])-1e-5<=results[f]<=max(points[a],points[b])+1e-5
                    continue
                t=(f-frames[a])/(frames[b]-frames[a])
                u=math.floor(t*12+0.5)/12 if row==5 else t*t*(3-2*t)
                # Values exactly at half a quantizer step may round either way in seconds.
                if row==5 and abs(t*12 % 1-.5)<1e-8:
                    continue
                assert abs(results[f]-(points[a]+u*(points[b]-points[a])))<1e-4,(row,f,results[f],u)
    print("PASS midpoint tracks: 6 x 180 frames")


def test_camera(vm):
    scripts = {}
    for path in (g.ROOT/"Script").rglob("*.???2"):
        if path.suffix==".mod2":
            continue
        for label,body in v.split_bundle(path.read_text("utf-8-sig"),path.stem):
            scripts[label+path.stem if path.stem.startswith("@") else label]=body
    channels = ["x","y","z","tx","ty","tz"]
    ctx = "local rail={"+",".join(k+"="+table(vals) for k,vals in zip(channels,g.RAIL.values()))+"}"
    sequences=[]
    for name,body,params,frame,_,_ in v._example_keyframes(g.ROOT,scripts):
        if frame or not name.startswith("10_Cameras/") or "/空間曲線カメラ@" not in name:
            continue
        if "sc_rig_yaw = -8" in params:
            continue
        values=run(vm, """
local times={0,18,45,71,89}
local cam,out
obj={framerate=30,totaltime=3,screen_h=720}
local bad_calls=0
function obj.getpoint() bad_calls=bad_calls+1; error("not movement script") end
function obj.getvalue(k,t,section)
    if k=="time" then return times[section==-1 and #times or section+1]/30 end
    if k=="カメラ制御" then
        k,t=({["目標X"]="tx",["目標Y"]="ty",["目標Z"]="tz"})[t],section
    elseif k=="tx" or k=="ty" or k=="tz" then return end
    local vals=rail[k]
    if not vals then return end
    local j=2
    while j<#times and t*30>times[j] do j=j+1 end
    local a=(t*30-times[j-1])/(times[j]-times[j-1])
    return vals[j-1]*(1-a)+vals[j]*a
end
function obj.getoption(k) if k=="section_num" then return #times-1 elseif k=="camera_param" then return cam end end
function obj.setoption(k,v) if k=="camera_param" then out=v end end
"""+params+"\nlocal function evaluate()\n"+body+"""
end
local trace={}
for frame=0,89 do
    obj.time,obj.frame=frame/30,frame
    cam={ux=0,uy=-1,uz=0,rz=0,d=960}
    out=nil
    for k in pairs(rail) do cam[k]=obj.getvalue(k,obj.time) end
    evaluate()
    assert(bad_calls==0, "cam2 must not call the trackbar-only API")
    out=out or cam
    for _,k in ipairs({"x","y","z","tx","ty","tz","rz","d"}) do trace[#trace+1]=out[k] end
end
return table.concat(trace,",")
""",ctx)
        assert len(values)==720 and all(map(math.isfinite,values))
        sequences.append(values)
    assert len(sequences)==6,len(sequences)
    for i,path in enumerate(sequences):
        for other in sequences[:i]:
            assert max(abs(x-y) for x,y in zip(path,other))>1
        if i<5:
            for offset in (0,89*8):
                assert max(abs(path[offset+j]-sequences[0][offset+j]) for j in range(6))<1e-4
    assert abs(sequences[5][6]-7)<1e-4
    print("PASS camera rail: 6 x 90 frames, distinct tracks and matching endpoints before rig")


if __name__=="__main__":
    vm=g.LuaJITVM(g.find_luajit_dll(None))
    try:
        test_timing(vm)
        test_camera(vm)
    finally:
        vm.close()

"""Compare legacy MP paths and layouts, then check mesh and material output in LuaJIT."""
import csv
from pathlib import Path

from check_legacy_workflows import SCRIPT, controls, literal
from legacy_compat import decode, sections
from test_classic_routes import run
from verify_all import LuaJITVM, _build_mock_host_lua, find_luajit_dll, split_bundle


def check_mp(vm):
    path = SCRIPT / "[Aul2Box_Pack]" / "@Aul2Box_Layout3D.anm2"
    body = dict(split_bundle(path.read_text("utf-8"), path.stem))["ベジェ移動"]
    code = ["local current=" + literal(controls(body, False, "bz_mode=5") + "\n") + ".." + literal(body)]
    legacy = {}
    with (Path(__file__).parent / "legacy_routes.csv").open(encoding="utf-8-sig") as routes:
        for row in csv.DictReader(routes):
            i = int(row["id"])
            if 799 <= i <= 812:
                p = SCRIPT.parents[1] / row["legacy_file"]
                if not p.exists():
                    print("Skipped MP comparison because the original scripts are absent")
                    return
                legacy[i] = dict(sections(p, decode(p)))[row["legacy_section"]]
    code.append("local scripts={}")
    for i, src in legacy.items():
        code.append(f"scripts[{i}]=" + literal(src))
    print(run(vm, "\n".join(code) + TESTS, "MP differential"))


TESTS = r"""
local errorMax,cases=0,0
local knots={{0,0,0,0},{100,-30,18,24},{90,43,-61,-52},{131,-67,12,27}}
for _,target in ipairs({801,804,807,810,811,812}) do
    local v1=(target==804 or target==810)
    local input=target==811 and 2 or target==812 and 3 or target==810 and 4 or target>804 and 1 or 0
    for _,style in ipairs({0,1,2,3,4,5}) do
        if not v1 or style<3 or style==5 then
            for axis=0,v1 and 0 or 2 do
                for rel=0,1 do
                    local o=__aul2_make_obj(12,60,.4,2,false)
                    local got,expected={},{}
                    o.w,o.h,o.frame,o.totalframe=37,91,12,60
                    o.getoption=function(k) if k=="section_num" then return 3 end end
                    local ix={["track.mp_x"]=0,["track.mp_y"]=1,["track.mp_z"]=2,["track.mp_angle"]=3}
                    o.getvalue=function(k,time,i)
                        local j=ix[k] or k
                        if type(j)~="number" then return nil end
                        return knots[i==-1 and 4 or i+1][j+1]
                    end
                    o.drawpoly=function(...)
                        local t={...}
                        for k=1,4 do
                            local j=(k-1)*3+1
                            expected[#expected+1]={t[j],t[j+1],t[j+2],t[11+k*2]/o.w,t[12+k*2]/o.h}
                        end
                    end
                    local function stamp() expected[#expected+1]={o.ox,o.oy,o.oz} end
                    o.draw=stamp
                    local env={obj=o,math=math,BN=7,CHA=style==5 and 1 or style,TY=1-rel,TOPA=style==5 and 1 or 0,APP=0,SEC=axis,STW=0}
                    for i,p in ipairs(knots) do
                        o.track0,o.track1,o.track2,o.track3=unpack(p)
                        if i==4 or ((input<2 or input==4) and (not v1 or i~=1)) then
                            local script=(i==4) and target or (i==(v1 and 2 or 1) and target-2 or target-1)
                            setfenv(assert(loadstring(scripts[script])),env)()
                        end
                    end
                    o.draw=function() got[#got+1]={o.ox,o.oy,o.oz} end
                    o.drawpoly=function(v,arity) assert(arity==4); got=v end
                    local options=setmetatable({obj=o},{__index=_G})
                    local xyz,tw={},{}
                    for _,p in ipairs(knots) do
                        for j=1,3 do xyz[#xyz+1]=p[j] end
                        tw[#tw+1]=p[4]
                    end
                    local init,part=current:match("^(.-)\n(%-%-information:.*)$")
                    setfenv(assert(loadstring(init)),options)()
                    options.mp_input,options.mp_axis,options.mp_relative,options.mp_draw,options.mp_steps=input,axis,rel,style,7
                    options.mp_xyz,options.mp_rtp,options.mp_tw=xyz,xyz,tw
                    setfenv(assert(loadstring(part)),options)()
                    assert(#got==#expected,target.." length "..#got.." ~= "..#expected)
                    for i,p in ipairs(expected) do
                        for j,x in ipairs(p) do
                            local err=math.abs(x-got[i][j])
                            assert(err<1e-8,table.concat({target,style,axis,rel,i,j,x,got[i][j]}," "))
                            errorMax=math.max(errorMax,err)
                        end
                    end
                    cases=cases+1
                end
            end
        end
    end
end
return string.format("%d MP variants, max XYZ/UV error %.10g",cases,errorMax)
"""


def check_scene(vm):
    code = ["local effects={}"]
    for key, file, section in (
        ("ring", "Layout3D.anm2", "連番配列"),
        ("shape", "GFX.obj2", "造形図形"),
        ("dynamic", "GFX.obj2", "動的図形"),
        ("hud", "GFX.obj2", "魔法陣HUD"),
        ("mp", "Layout3D.anm2", "ベジェ移動"),
        ("drive", "LayerBus.anm2", "レイヤ連動駆動"),
    ):
        path = SCRIPT / "[Aul2Box_Pack]" / ("@Aul2Box_" + file)
        body = dict(split_bundle(path.read_text("utf-8"), path.stem))[section]
        code.append("effects." + key + "={" + literal(controls(body, False, "")) + "," + literal(body) + "}")
    print(run(vm, "\n".join(code) + SCENE, "Scene geometry"))


SCENE = r"""
local function apply(key,params,layer,saving)
    local o=__aul2_make_obj(12,60,.4,2,false)
    o.layer,o.index,o.x,o.y,o.z,o.num=layer,2,10,12,20,4
    local verts=0
    o.draws,o.fx,o.poly={},{},{}
    o.draw=function(...) o.draws[#o.draws+1]={...} end
    o.effect=function(...) o.fx[#o.fx+1]={...} end
    local info=o.getinfo
    o.getinfo=function(k)
        if k=="saving" then return saving end
        return info(k)
    end
    o.drawpoly=function(v,arity)
        if #v[1]==5 then
            o.textured=(o.textured or 0)+#v
            return
        end
        assert((arity==4 or arity==3) and #v%arity==0)
        o.poly[#o.poly+1]=v
        for _,p in ipairs(v) do
            assert(#p==7 and p[7]>=0 and p[7]<=1)
            for _,n in ipairs(p) do assert(math.abs(n)<1e6) end
        end
        verts=verts+#v
    end
    o.getvalue=function(k)
        return ({["layer1.x"]=11,["layer1.y"]=22,["layer1.z"]=33,["layer1.zoom"]=50})[k]
    end
    local env=setmetatable({obj=o},{__index=_G})
    setfenv(assert(loadstring(effects[key][1])),env)()
    for k,v in pairs(params) do env[k]=v end
    setfenv(assert(loadstring(effects[key][2])),env)()
    return o,verts
end
local function check(o,x,y,z)
    for k,n in pairs({ox=x,oy=y,oz=z}) do
        assert(math.abs(o[k]-n)<1e-6,k.." actual "..tostring(o[k]).." expected "..n)
    end
end
for mode=6,7 do
    apply("ring",{sq_layout=mode,sq_cnt=4,sq_scale=100,sq_rad=100},2)
    local child=apply("ring",{sq_layout=8},3)
    check(child,110,12,20)
    if mode==6 then assert(child.rz==90) end
    local nextChild=apply("ring",{sq_layout=8},4)
    check(nextChild,10,mode==6 and 112 or 12,mode==7 and 120 or 20)
end
local ch=apply("ring",{sq_layout=5,sq_char=1,sq_haxis=2,sq_hdang=45,sq_hpitch=10,sq_scale=100,sq_rad=100},2)
check(ch,100,0,20)
assert(ch.rz==90)
apply("drive",{kd_mode=4,pg_role=0,pg_slot=1},2)
local relay={kd_mode=4,pg_role=1,pg_child_layout=1,pg_cl_cnt=4,pg_cl_rad=100,pg_turn=1,
    pg_links={2,3,4,5},pg_disa=1}
local take=apply("drive",relay,3)
assert(#take.draws==4)
for i=1,4 do assert(take.draws[i][5]==i%2) end
local groups=_G._AUL2_BUS.groups
local g=groups[3].latest
assert(g.alpha==1 and math.abs(g.x-20)<1e-8 and math.abs(g.y-124)<1e-8)
assert(groups[5].latest.alpha==1 and take.draws[1][8]==-90)
relay.pg_ind,relay.pg_links,relay.pg_shift,relay.pg_horiz=1,{3,100},20,1
local one=apply("drive",relay,4)
assert(one.alpha==0 and #one.draws==0 and groups[100].latest.alpha==1)
check(one,-90,22,20)
local copy=apply("drive",{kd_mode=3,kd_mimic=1,kd_layer=1,kd_mix_x=-100},2)
check(copy,-11,22,33)
assert(copy.zoom==.5)
for mode,n in ipairs({24,96,160,64,48,120}) do
    local o,count=apply("shape",{sg_mode=mode+5,sg_n=6},2)
    assert(count==n,"mode "..(mode+5).." got "..count)
    if mode+5==10 then assert(o.textured==8,"two circular end caps") end
end
for mode=16,17 do
    local obj,count=apply("dynamic",{dg_mode=mode,fly_angle=47},2)
    if mode==16 then
        assert(obj.fx[1][1]=="ぼかし" and obj.fx[1][2]=="範囲" and obj.fx[1][3]==4)
    else assert(#obj.fx==0) end
    assert(count>=40)
end
for _,guide in ipairs({1,2}) do
    for _,saving in ipairs({false,true}) do
        for _,input in ipairs({0,1,4}) do
            local o,n=apply("mp",{bz_mode=5,mp_input=input,mp_focus=1,mp_guide=guide},2,saving)
            if saving and guide==1 then assert(n==0) else
                assert(#o.poly==2)
                assert(#o.poly[1]==36 and #o.poly[2]==720)
                local plain,focus=o.poly[2][1],o.poly[2][181]
                assert(plain[4]==1 and plain[6]==0 and focus[4]==0 and focus[6]==1)
            end
        end
    end
end
local params={kd_mode=1,kd_layer=1,kd_dst=11,kd_scale=200,kd_off=3,kd_max=19,kd_link=1,
    kd_fx="Test effect",kd_target="Strength",kd_key1="Width",kd_v1=8,kd_key2="Yaw",kd_v2=-45}
local fx=apply("drive",params,2)
assert(fx.ox==19 and #fx.fx==1 and table.concat(fx.fx[1],"|")=="Test effect|Strength|19|Width|8|Yaw|-45")
params.kd_key1,params.kd_key2="Strength"," "
local simple=apply("drive",params,2)
assert(#simple.fx[1]==3)
for mode=2,5 do
    for _,d in ipairs({-2,0,1}) do
        local o,n=apply("hud",{mh_sub=mode,mh_dur=d,mh_rad=200,mh_adj=100},2)
        if mode<4 then assert(#o.draws==(mode==2 and 10 or 6)) else
            assert(n==(mode==4 and 48 or 40))
            local a,b=o.poly[1][1],o.poly[1][2]
            local len=math.sqrt((b[1]-a[1])^2+(b[2]-a[2])^2)
            local phase=d<0 and .2 or d>0 and .6 or 0
            local original=mode==4 and math.sqrt(3)*180 or math.cos(math.pi*.1)*360
            assert(math.abs(len-original*(1-phase^2))<1e-8)
        end
    end
end
return "Layer rings, helix, drive, path guides, blur and clipped stars passed"
"""


def check_pmd(vm):
    """Exercise both the authoring section and its generated entry, without a disk model."""
    path = SCRIPT / "[Aul2Box_Pack]" / "@Aul2Box_Model3D.obj2"
    sections3d = dict(split_bundle(path.read_text("utf-8"), path.stem))
    for key in ("3Dモデル", "立体モデル"):
        body = sections3d[key]
        assert "_rt.run_model(" in body, f"Missing model3d_rt dispatch in {key}"
        init = literal(controls(body, False, "fmt_mode=1"))
        print(run(vm, "local init,src=" + init + "," + literal(body) + PMD, "PMD " + key))


PMD = r"""
local B = require("aul2box")
local rt = assert(B.lib("model3d_rt"))
local orig_load = rt.load_pmd_mesh
local orig_io = _G.io
local zero=string.char(0)
local function u16(n) return string.char(n,0) end
local function u32(n) return u16(n)..u16(0) end
local function mat(n) return zero:rep(46)..u32(n)..zero:rep(20) end
local mesh="Pmd"..zero:rep(280)..u32(4)..zero:rep(4*38)..u32(6)..u16(0)..u16(1)..u16(2)
    ..u16(0)..u16(2)..u16(3)..u32(2)..mat(3)
local ok_all, err_all = pcall(function()
    for _,c in ipairs({
        {{},3,"012023"}, {{1},3,"023"}, {{2},3,"012"}, {{1,2},3,""}, {{5},3,"012023"},
        {{1},2,"012023"}, {{2},6,"012023"}
    }) do
        local seen
        local function open(path)
            assert(path=="sample.pmd")
            return {read=function() return mesh..mat(c[2])..u16(0) end,close=function() end}
        end
        _G.io = {open=open}
        rt.load_pmd_mesh = function(...)
            local v, ids, skin = orig_load(...)
            if ids then seen = table.concat(ids) end
            return nil, nil, nil
        end
        local e=setmetatable({obj=__aul2_make_obj(12,60,.4,2,false),io=_G.io},{__index=_G})
        setfenv(assert(loadstring(init)),e)()
        e.model_file,e.pmd_skip="sample.pmd",c[1]
        setfenv(assert(loadstring(src)),e)()
        assert(seen==c[3],tostring(seen).." expected "..c[3])
    end
end)
rt.load_pmd_mesh = orig_load
_G.io = orig_io
assert(ok_all, err_all)
return "PMD material ranges passed"
"""


def check_old_layout(vm):
    wanted = {435, 469, 470, 471, 472, 1179, 1180}
    path = SCRIPT / "[Aul2Box_Pack]" / "@Aul2Box_Layout3D.anm2"
    body = dict(split_bundle(path.read_text("utf-8"), path.stem))["連番配列"]
    code = ["local legacy={}", "local init,src=" + literal(controls(body, False, "")) + "," + literal(body)]
    with (Path(__file__).parent / "legacy_routes.csv").open(encoding="utf-8-sig") as routes:
        for row in csv.DictReader(routes):
            i = int(row["id"])
            if i not in wanted:
                continue
            p = SCRIPT.parents[1] / row["legacy_file"]
            if not p.exists():
                print("Skipping V1 layout comparison because the original scripts are absent")
                return
            script = dict(sections(p, decode(p)))[row["legacy_section"]]
            code.append(f"legacy[{i}]=" + literal(script))
            wanted.remove(i)
    assert not wanted
    print(run(vm, "\n".join(code) + LAYOUT, "V1 layout comparison"))


LAYOUT = r"""
local count,maxerr=0,0
local maxima={circle=0,ring=0,helix=0}
local function check(a,b,kind)
    assert(#a==#b)
    for i,v in ipairs(a) do
        local err=math.abs(v-b[i])
        assert(err<1e-8,table.concat({count,i,v,b[i]}," "))
        maxerr=math.max(maxerr,err)
        kind=kind or "ring"
        maxima[kind]=math.max(maxima[kind],err)
    end
    count=count+1
end
local function pair(layer)
    local function make()
        local o=__aul2_make_obj(12,60,.4,2,false)
        o.x,o.y,o.z,o.layer,o.index=21,-12,33,layer,layer
        o.draws={}
        o.draw=function(...) o.draws[#o.draws+1]={...} end
        return o
    end
    return make(),make()
end
local function vector(o)
    return {o.ox,o.oy,o.oz,o.rx,o.ry,o.rz,o.zoom,o.alpha}
end
local function apply(o,param)
    local env=setmetatable({obj=o},{__index=_G})
    setfenv(assert(loadstring(init)),env)()
    for k,v in pairs(param) do env[k]=v end
    setfenv(assert(loadstring(src)),env)()
end
for outward=0,1 do
    if _G._AUL2_BUS then _G._AUL2_BUS.layer_ring={} end
    for _,dur in ipairs({.4,-1.1}) do
        local a,b=pair(3)
        a.track0,a.track1,a.track2,a.track3,a.check0=10,217,dur,.1,outward==1
        setfenv(assert(loadstring(legacy[435])),{obj=a,math=math})()
        apply(b,{sq_layout=4,sq_cnt=10,sq_rad=217,sq_dur=dur,sq_gap=.1,sq_scale=100,sq_out=outward})
        assert(#a.draws==10 and #b.draws==10)
        for i,row in ipairs(a.draws) do check(row,b.draws[i],"circle") end
    end
    for _,id in ipairs({469,471}) do
        local env={math=math}
        local r=id==471 and -5127 or 1540
        for l=2,8 do
            local a,b=pair(l)
            a.track0,a.track1,a.track2,a.track3,a.check0=7,r,480,-47,outward==1
            env.obj=a
            setfenv(assert(loadstring(legacy[l==2 and id or id+1])),env)()
            apply(b,{sq_layout=l==2 and (id==469 and 6 or 7) or 8,sq_cnt=7,
                     sq_phase=-47,sq_rad=r,sq_scale=480,sq_out=outward})
            check(vector(a),vector(b))
        end
    end
    for _,id in ipairs({469,471}) do
        for _,scale in ipairs({0,37.5,800}) do
            local parents={}
            for _,l in ipairs({2,6}) do
                local a,b=pair(l)
                a.x,b.x=31*l,31*l
                a.ry,b.ry=-5,-5
                local r=id==471 and -19995 or 1999
                a.track0,a.track1,a.track2,a.track3,a.check0=13,r,scale,-714.25,outward==1
                parents[l]={obj=a,math=math}
                setfenv(assert(loadstring(legacy[id])),parents[l])()
                apply(b,{sq_layout=id==469 and 6 or 7,sq_cnt=13,sq_phase=-714.25,sq_rad=r,
                         sq_scale=scale,sq_out=outward,sq_ring_id=l==2 and 3 or 9})
                check(vector(a),vector(b))
            end
            -- The first child precedes the second parent in timeline order,
            -- even when the second parent has already been evaluated.
            for _,row in ipairs({{3,0,2},{13,0,6},{200,3,2},{531,9,6}}) do
                local a,b=pair(row[1])
                local env=parents[row[3]]
                env.obj=a
                setfenv(assert(loadstring(legacy[id+1])),env)()
                apply(b,{sq_layout=8,sq_ring_id=row[2]})
                check(vector(a),vector(b))
            end
        end
    end
end
for _,key in ipairs({"originframe","scene_id"}) do
    local a,b=pair(14)
    b[key]=999
    apply(b,{sq_layout=8,sq_ring_id=0})
    check(vector(a),vector(b))
end
for axis=0,2 do
    for dir=0,2 do
        for sync=0,1 do
            for _,i in ipairs({0,1,2,3,145,9999}) do
                local a,b=pair(i)
                local step=i==145 and 0 or (i>3 and -73.5 or 73)
                local change=i>3 and -96.5 or 23
                a.rx,b.rx,a.ry,b.ry,a.rz,b.rz=-33,-33,47,47,9,9
                local env={math=math,obj=a,zoom=-8,alpha=-5}
                a.track0,a.track1,a.track2,a.track3=axis,dir,6250,change
                setfenv(assert(loadstring(legacy[1179])),env)()
                a.track0,a.track1,a.track2,a.check0=step,123,-65,sync==1
                setfenv(assert(loadstring(legacy[1180])),env)()
                apply(b,{sq_layout=5,sq_haxis=axis,sq_char=dir==2 and 2 or 1,sq_face=dir==0 and 0 or 1,
                         sq_rad=6250,sq_scale=100,sq_hdrad=change,sq_hdang=step,sq_hpitch=123,sq_hrot=-65,
                         sq_hsync=sync,sq_dzoom=-8,sq_dalpha=-5})
                check(vector(a),vector(b),"helix")
            end
        end
    end
end
assert(count==250 and maxima.ring==0 and maxima.helix==0,"layer ring or helix drifted")
return string.format("%d circle and helix comparisons, max error %.10g (circle %.10g, layer ring %.10g, helix %.10g)",
                     count,maxerr,maxima.circle,maxima.ring,maxima.helix)
"""


def check_parent_ring(vm):
    with (Path(__file__).parent / "legacy_routes.csv").open(encoding="utf-8-sig") as routes:
        row = next(r for r in csv.DictReader(routes) if r["id"] == "276")
    path = SCRIPT.parents[1] / row["legacy_file"]
    lib = path.parent / "rikky_parent_control.lua"
    if not path.exists() or not lib.exists():
        print("Skipped parent ring comparison because original scripts are absent")
        return
    old = dict(sections(path, decode(path)))[row["legacy_section"]].replace("\r", "")
    code = "local old,lib=" + literal(old) + "," + literal(decode(lib).replace("\r", ""))
    print(run(vm, code + PARENT_RING, "Parent ring differential"))


PARENT_RING = r"""
local B=require("aul2box")
local maxerr,n=0,0
local function compare(a,b)
    local d=math.abs(a-b)
    assert(d<1e-6,"Expected "..b.." got "..a)
    maxerr=math.max(maxerr,d)
end
for _,rot in ipairs({{0,0,0},{23,17,37},{32,-10,42}}) do
    for horiz=0,1 do
        for reverse=0,1 do
            for ind=0,1 do
                local function obj()
                    local o=__aul2_make_obj(12,60,.4,2,false)
                    o.num,o.index,o.layer,o.x,o.y,o.z=8,2,3,17,-4,12
                    o.ox,o.oy,o.oz,o.rx,o.ry,o.rz=5,7,-12,9,-2,33
                    o.getvalue=function(k) return k=="zoom" and 100 or k=="alpha" and 1 or o[k] end
                    o.getoption=function(k) if k=="multi_object" then return ind==1 end end
                    o.draw=function() end
                    return o
                end
                local parent=obj()
                parent.layer,parent.rx,parent.ry,parent.rz=1,unpack(rot)
                parent.zoom,parent.alpha=1.4,.7
                parent.ox,parent.oy,parent.oz=0,0,0
                local o=obj()
                o.track0,o.track1,o.track2,o.track3,o.check0=1,135,80,-33,horiz==1
                local env=setmetatable({obj=o,rikky_module=false,require=function()end,num=8,shift=100,dir=reverse,
                    no_rot=0,p_num={2,3},index={1,3},disa=1,disp=0,chk=0},{__index=_G})
                setfenv(assert(loadstring(lib)),env)()
                local ref=env.r_parent_info
                ref[1]=parent
                setfenv(assert(loadstring(old)),env)()
                local new=obj()
                B.bus.virtual_group(parent,0,1)
                B.bus.virtual_group(new,1,1,0,-1,0,100,1,1,1,1,1,8,80,1,
                    {arc=135,phase=-33,shift=100,reverse=reverse,turn=1,horiz=horiz,
                        individual=ind,links={1,2,3,3},hide=1})
                for j=ind+2,3 do
                    local a,b=_G._AUL2_BUS.groups[j].latest,ref[j]
                    for _,k in ipairs({"x","y","z","alpha","zoom"}) do compare(a[k],b[k]) end
                    local aw,ax,ay,az=B.quat_from_euler_zyx_deg(a.rx,a.ry,a.rz)
                    local bw,bx,by,bz=B.quat_from_euler_zyx_deg(b.rx,b.ry,b.rz)
                    compare(math.abs(aw*bw+ax*bx+ay*by+az*bz),1)
                    n=n+1
                end
            end
        end
    end
end
return string.format("Parent relay: %d variants, max position/opacity/rotation error %.10g",n,maxerr)
"""


def check_scene_and_handles(vm):
    scripts = ["local old,new={},{}"]
    with (Path(__file__).parent / "legacy_routes.csv").open(encoding="utf-8-sig") as routes:
        for row in csv.DictReader(routes):
            key = int(row["id"])
            if key not in (65, 216):
                continue
            path = SCRIPT.parents[1] / row["legacy_file"]
            if not path.exists():
                print("Skipped scene and handles comparison because the original scripts are absent")
                return
            old = dict(sections(path, decode(path)))[row["legacy_section"]].replace("\r", "")
            p = SCRIPT / row["current_file"]
            body = dict(split_bundle(p.read_text("utf-8"), p.stem))[row["current_section"]]
            scripts.append(f"old[{key}]=" + literal(old))
            scripts.append(f"new[{key}]={{" + literal(controls(body, False, "")) + "," + literal(body) + "}")
    print(run(vm, "\n".join(scripts) + EXTRA, "Scene capture and crop handles"))


EXTRA = r"""
local function run(key,legacy,o,settings)
    local e=setmetatable({obj=o},{__index=_G})
    if not legacy then setfenv(assert(loadstring(new[key][1])),e)() end
    for k,v in pairs(settings) do e[k]=v end
    setfenv(assert(loadstring(legacy and old[key] or new[key][2])),e)()
end
local function transition(legacy,num)
    local o=__aul2_make_obj(12,60,.4,2,false)
    local log,mem={}, {framebuffer="original",object="input"}
    local map={tmp="tempbuffer",frm="framebuffer",obj="object"}
    o.track0=num
    o.copybuffer=function(d,s) mem[map[d] or d]=mem[map[s] or s]; return true end
    o.load=function(k) mem.object=mem[k] end
    o.draw=function(x,y,z,s,a) log[#log+1]=a==0 and "hide" or mem.object end
    o.effect=function() mem.object="effect("..mem.object..")" end
    run(216,legacy,o,{bf_op=11,bf_slot=num,bf_scene=num})
    local cache=legacy and (num==1 and "cache:SCRY" or "cache:SCRY2") or _G._AUL2_BUS.buffers[num].name
    assert(mem[cache])
    return table.concat(log,",").."/"..mem[cache]
end
for num=1,2 do
    local a,b=transition(true,num),transition(false,num)
    assert(a==b,a.." / "..b)
end
local function bounds(legacy,mode,x,y,u,v,link)
    local o=__aul2_make_obj(12,60,.4,2,false)
    local b={0,0,0,0}
    local ap={x,y,u,v}
    local count
    o.track0,o.track1,o.track2,o.track3,o.check0=4,-5,-12,8,true
    o.setanchor=function(k,n) count=n end
    o.effect=function(name,kt,t,kb,bottom,kl,l,kr,r)
        if name then
            local dir=name=="領域拡張" and -1 or 1
            for i,q in ipairs({t,bottom,l,r}) do b[i]=b[i]+dir*math.max(q,0) end
        end
    end
    o.pixelshader=function(name,dest,src,cb)
        assert(name=="ps_utl_cropflip" and cb[9]==1)
        for i,j in ipairs({5,6,3,4}) do b[i]=b[i]+cb[j] end
        return true
    end
    run(65,legacy,o,{AP=ap,ANK=1,ANKtype=mode,U=2,D=3,L=4,R=5,UD=link,LR=link,
        xy_anchor=mode+1,xy_pad_pts=ap,xy_ct=-4,xy_cb=5,xy_cl=12,xy_cr=-8,xy_pad_edge=1,
        xy_pair_x=link,xy_pair_y=link,xy_pad_bias={2,3,4,5}})
    assert(count==(mode==2 and 2 or 1))
    return table.concat(b,",")
end
for mode=0,2 do
    for link=0,1 do
        for _,p in ipairs({{-7,9,3,-11},{6,8,13,9},{-5,-4,-20,3}}) do
            local a=bounds(true,mode,p[1],p[2],p[3],p[4],link)
            local b=bounds(false,mode,p[1],p[2],p[3],p[4],link)
            assert(a==b,a.." / "..b)
        end
    end
end
return "Original scene capture chain matched both modes. 18 crop handle and linked padding cases passed."
"""


def check_outline(vm):
    with (Path(__file__).parent / "legacy_routes.csv").open(encoding="utf-8-sig") as routes:
        row = next(r for r in csv.DictReader(routes) if r["id"] == "853")
    p = SCRIPT.parents[1] / row["legacy_file"]
    if not p.exists():
        print("Skipped outline comparison because the original script is absent")
        return
    old = dict(sections(p, decode(p)))[row["legacy_section"]].replace("\r", "")
    p = SCRIPT / "[Aul2Box_Pack]" / "@Aul2Box_Motion.anm2"
    body = dict(split_bundle(p.read_text("utf-8"), p.stem))["枠と輪郭"]
    init = controls(body, False, "ol_type=2;ol_pixel=1")
    code = "local old,init,src=" + ",".join(map(literal, (old, init, body)))
    print(run(vm, code + OUTLINE, "Outline differential"))


OUTLINE = r"""
local buf={}
local count=0
for _,form in ipairs({0,1}) do
    for y=0,11 do
        for x=0,15 do
            local inside=x>=3 and x<=12 and y>=2 and y<=9 and (form==0 or x+y>7)
            buf[(y*16+x)*4+3]=inside and 255 or 128
        end
    end
    for _,prog in ipairs({0,25,65,99,100}) do
        for rev=0,1 do
            for _,shift in ipairs({0,20,75}) do
                local o=__aul2_make_obj(12,60,.4,2,false)
                local got,expected={},{}
                o.w,o.h=16,12
                o.track0,o.track1,o.track2,o.track3=prog,4,shift,128
                o.getpixel=function(x,y)
                    if x==nil then return 16,12 end
                    return 0,0,0,buf[(y*16+x)*4+3]
                end
                o.getpixeldata=function() return buf,16,12 end
                o.load=function() end
                o.draw=function(x,y) expected[#expected+1]={x,y} end
                local orig=setmetatable({obj=o,rin=1,col=0xffffff,rev=rev,Rover=0,reC=1,Scsp=1},{__index=_G})
                setfenv(assert(loadstring(old)),orig)()
                local new=setmetatable({obj=o},{__index=_G})
                setfenv(assert(loadstring(init)),new)()
                new.ol_prog,new.ol_size,new.ol_first,new.ol_rev,new.ol_only,new.ol_thr=prog,4,shift,rev,1,128
                o.drawpoly=function(poly,arity)
                    assert(arity==4)
                    for i=1,#poly,4 do
                        got[#got+1]={(poly[i][1]+poly[i+2][1])/2,(poly[i][2]+poly[i+2][2])/2}
                    end
                end
                setfenv(assert(loadstring(src)),new)()
                assert(#expected==#got,table.concat({form,prog,rev,shift,#expected,#got},":"))
                for i,q in ipairs(expected) do
                    assert(q[1]==got[i][1] and q[2]==got[i][2])
                    count=count+1
                end
                got,new.ol_thr={},255
                setfenv(assert(loadstring(src)),new)()
                assert(#got==0)
            end
        end
    end
end
return string.format("Outline: 60 variants, %d exact positions, 60 empty masks",count)
"""


if __name__ == "__main__":
    vm = LuaJITVM(find_luajit_dll(None))
    try:
        run(vm, _build_mock_host_lua(SCRIPT) + "\nreturn 'ok'", "mock")
        module = literal((SCRIPT / "aul2box.lua").read_text(encoding="utf8"))
        run(vm, f"package.preload.aul2box=assert(loadstring({module}))\nreturn 'ok'", "module")
        check_mp(vm)
        check_scene(vm)
        check_outline(vm)
        check_scene_and_handles(vm)
        check_parent_ring(vm)
        check_old_layout(vm)
        check_pmd(vm)
    finally:
        vm.close()

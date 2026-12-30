"""Differential tests for the 16 TA, layer and GA routes.

The local V1 scripts supply the formulas. The old module's groups query is
isolated to a fixed index/count fixture. The V2 side reads actual group fields
from the mock host. No legacy binary is loaded.
"""
import csv

from check_legacy_workflows import ROUTES, SCRIPT, controls, literal
from legacy_compat import decode, sections
from test_classic_routes import run
from test_entrance import check_visibility
from verify_all import LuaJITVM, _bind_host_controls, _build_mock_host_lua, find_luajit_dll, split_bundle


def references():
    wanted = {35, 36, 108, *range(208, 216), 542, *range(651, 655)}
    lua = ['local refs,modern,init,compat={},{},{},{}']
    # Keep the standalone curve library but omit its optional on-disk editor.
    formulas = decode(SCRIPT.parents[1] / "[rikky]" / "easing.lua").split("----from here----", 1)[0]
    lua.append('local curves=setfenv(assert(loadstring(' + literal(formulas + "\nreturn Crowd")
               + ')),{math=math})()')
    seen = set()
    with ROUTES.open(encoding='utf-8-sig') as routes:
        for row in csv.DictReader(routes):
            rid = int(row["id"])
            if rid not in wanted:
                continue
            assert rid not in seen and row["relation"] != "sequence", rid
            seen.add(rid)
            old_path = SCRIPT.parents[1] / row["legacy_file"]
            if not old_path.exists():
                raise FileNotFoundError(f"Missing original at {old_path}")
            original = dict(sections(old_path, decode(old_path)))[row["legacy_section"]]
            if rid == 211 and "1 index," in original:
                # The raw distribution omits punctuation. Compare against the
                # project's previously corrected V1 copy, without editing V1.
                fixed = SCRIPT.parents[1] / "_Aul2Box_AviUtl1" / row["legacy_file"]
                original = dict(sections(fixed, decode(fixed)))[row["legacy_section"]]
                print("GA #211 uses the syntax-corrected V1 working copy")
            current = SCRIPT / row["current_file"]
            body = dict(split_bundle(decode(current), current.stem))[row["current_section"]]
            if 208 <= rid <= 215:
                assert current.name == "@Aul2Box_Motion.anm2" and "--hidemenu" not in body
                assert row["controls"] == f"km_type=15;ga_mode={rid-208}"
                visible = check_visibility(body)
                for mode in range(15):
                    assert not any(k.startswith("ga_") for k in visible(km_type=mode))
                for basis in range(3):
                    fields = visible(km_type=15, ga_mode=rid-208, ga_basis=basis)
                    assert {"ga_mode", "ga_basis"} <= fields
                    assert ("ga_layer" in fields) == (basis == 2)
                    assert ("ga_count" in fields) == (rid == 215 and basis == 2)
                    assert all(k.startswith(("ga_", "ease_")) or k == "km_type" for k in fields), fields
                legacy = SCRIPT / "[ExEdit_Plus]" / "@ExEdit_Plus.anm2"
                old_panel = dict(split_bundle(decode(legacy), legacy.stem))[row["legacy_section"]]
                assert "--hidemenu" in old_panel
                lua.append(f'compat[{rid}]=assert(loadstring({literal(_bind_host_controls(old_panel))}))')
            for category, source in (("refs", original), ("modern", _bind_host_controls(body)),
                                     ("init", controls(body, False, row["controls"]))):
                lua.append(f'{category}[{rid}]=assert(loadstring({literal(source)},"{category} #{rid}"))')
    assert seen == wanted
    return "\n".join(lua)


CASES = r"""
local B=require("aul2box")
local current,peak,cases,checks=nil,0,0,0
local function check(a,b,label)
    checks=checks+1
    local diff=type(a)=="number" and type(b)=="number" and math.abs(a-b) or 0
    peak=math.max(peak,diff)
    assert(a==b or (type(a)=="number" and type(b)=="number" and diff<1e-8),
        tostring(current).." "..tostring(label)..": "..tostring(a).." vs "..tostring(b))
end
local function pair(a,b,keys)
    for k in keys:gmatch("%w+") do check(a[k],b[k],k) end
    cases=cases+1
end
local function channels(a,b)
    check(#a,#b,"draw/effect event length")
    for i,v in ipairs(a) do check(v,b[i],i) end
end
local function make(frame,i,n)
    local o=__aul2_make_obj(frame,120,frame/30,4,false)
    o.layer,o.effect_layer=4+i,3
    o.index,o.num=i,n
    o.ox,o.oy,o.oz=33.1,-22.2,1
    o.x,o.y,o.z=24,95,-13
    o.rx,o.ry,o.rz=-17.8,9.3,173.4
    o.zoom,o.alpha,o.aspect=.8,.72,-.21
    o.w,o.h=100,80
    o.module=nil
    o.getoption=function(key)
        if key=="group_info" then return 3 end
        if key=="multi_object" then return n>1 end
    end
    o.getvalue=function(key,effect,item)
        if key==3 and effect=="グループ制御" and item=="対象レイヤー数" then return n end
        if type(key)~="string" then return end
        if key=="rx" or key=="ry" or key=="rz" then return 5 end
        local field=key:match("^layer1%.(%a+)$")
        if field then return ({x=23,y=-7,z=44,rx=80,ry=90,rz=181,alpha=.55,zoom=131})[field] end
        local k=tonumber((key:match("^layer(%d+)$")))
        if k then return 4<=k and k<4+n end
    end
    o.rand=function(lo,hi,a,b)
        local u=math.sin(a*13.371+(b or frame)*9.13)*12456.761
        return math.floor(lo+(hi-lo+1)*(u-math.floor(u)))
    end
    o.calls={}
    local function record(...)
        for _,v in ipairs({...}) do o.calls[#o.calls+1]=v end
    end
    o.draw=function(...)
        record(o.ox,o.oy,o.oz,...)
    end
    o.effect=record
    o.load=function(mode,text) if mode=="text" then o.replaced=text end end
    return o
end
local function apply(src,o,opts,id,prev)
    current=id
    local e=prev or setmetatable({},{__index=_G})
    e.obj=o
    if src==modern or src==compat then
        setfenv(init[id],e)()
    else
        e.rand=o.rand
        e.rikky_module={getinfo=function(k)
            assert(k=="groups")
            return o.layer-4,5,1
        end}
        e.require=function(k)
            if k=="easing" then return curves end
            assert(k=="rikky_module")
            return e.rikky_module
        end
    end
    for k,v in pairs(opts) do
        if k:match("^track%d") or k=="check0" then o[k]=v else e[k]=v end
    end
    setfenv(src[id],e)()
    return e
end
local keys="ox oy oz rx ry rz zoom alpha aspect"
for _,f in ipairs{0,4,13,30,90,106,116,120} do
    for i=0,4 do
        for _,sgn in ipairs{-1,1} do
            local tests={
                {208,2.25,65,43}, {209,23,182,319,37},
                {210,sgn*.9,-114,i%3+1,0,i%2==0}, {211,sgn*1.5,1.8,47,0,i%2==0},
                {212,sgn*.65,.35,151,0,i%2==1}, {213,sgn*.73,1.4,1.9},
                {214,16,88,183,72}, {215,18,477,2.2,61,sgn>0}
            }
            for _,r in ipairs(tests) do
                local left,right=make(f,i,5),make(f,i,5)
                left.index,right.index=0,0
                local args={track0=r[2],track1=r[3],track2=r[4],track3=r[5],check0=r[6],
                    ang=i%2,bb=1,ga_basis=f==4 and 2 or 1,ga_layer=4,ga_count=5}
                apply(refs,left,args,r[1])
                local p={ga_rotate=i%2,ga_face=1}
                if f==4 then p.ga_basis,p.ga_layer,p.ga_count=2,4,5 end
                local tracks={
                    [208]={"speed","swing","phase"}, [209]={"rate","height","dir","phase"},
                    [210]={"duration","angle","copies"}, [211]={"spin_time","spin","light"},
                    [212]={"duration","delay","fall"}, [213]={"blur_time","blur","spread"},
                    [214]={"rate","dist","dir","phase"}, [215]={"total","range","turn","scatter"}
                }
                for j,key in ipairs(tracks[r[1]]) do p["ga_"..key]=r[j+1] end
                local flag=({[210]="random",[211]="ease",[212]="ease",[215]="depth"})[r[1]]
                if flag then p["ga_"..flag]=r[6] and 1 or 0 end
                local selected=apply(modern,right,p,r[1])
                check(selected.ga_basis,args.ga_basis,"default group basis")
                local old=make(f,i,5)
                old.index=0
                args.classic_alpha=1
                apply(compat,old,args,r[1])
                for k in keys:gmatch("%w+") do check(old[k],right[k],"legacy "..k) end
                channels(old.calls,right.calls)
                pair(left,right,keys)
                channels(left.calls,right.calls)
            end

            local left,right=make(f,i,5),make(f,i,5)
            apply(refs,left,{track0=1,track1=-63,track2=15,track3=9,check0=sgn>0,
                             gva=0,alp=i%2,zom=1},108)
            apply(modern,right,{dl_src=1,dl_pos=-63,dl_rot=15,dl_layer=9,dl_abs=sgn>0 and 1 or 0,
                                dl_alpha=i%2,dl_zoom=1},108)
            pair(left,right,keys)
        end
    end
end

-- Group copy distribution when a track is empty, including an open-ended group.
for _,width in ipairs{0,4} do
    for i,layer in ipairs{4,6,7} do
        local o=make(15,0,1)
        o.layer=layer
        o.getvalue=function(k)
            if k==3 then return width end
            return k=="layer4" or k=="layer6" or k=="layer7"
        end
        local index,n,ok=B.ga_member(o,1,1,2)
        assert(ok and index==i-1 and n==3)
        local timing=B.ga_member(o,1,1)
        check(index,timing,"sparse group rank")
    end
end
do
    local o=make(0,0,1)
    _G.GVA={parentnest={{17,19,21},{11,13,15}}}
    apply(modern,o,{dl_gva=1,dl_name="parent",dl_indices={2}},108)
    check(o.ox,11,"GVA X")
    check(o.oy,13,"GVA Y")
    check(o.oz,15,"GVA Z")
    _G.GVA=nil
end

for _,f in ipairs{0,4,22,65,102,119} do
    for _,p in ipairs{-100,-51,-3,0,5,65,100} do
        for _,auto in ipairs{false,true} do
            if p~=0 or not auto then
                for i=0,6 do
                    local a,b=make(f,i,7),make(f,i,7)
                    local x,y={-12,151,42},{11,-42,77}
                    local r,s={35,80,145},{1,7,10}
                    local z={25,-13}
                    local e=apply(refs,a,{track0=p,track1=13,track2=0,track3=41,check0=auto,
                        ease={0,0},ord={i%4,(i+2)%4},sd={9,27},pos=x,poso=y,rot=r,roto=s,
                        fd=1,zm=z,bl=0,i_index=i,POS={v={}}},35)
                    apply(modern,b,{tt_prog=p,tt_delay=13,tt_rand=41,tt_auto=auto and 1 or 0,
                        tt_order=i%4,tt_last=(i+2)%4,tt_seed=9,tt_outseed=27,tt_from=x,
                        tt_to=y,tt_spin=r,tt_endspin=s,tt_fade=1,tt_scale=z},35)
                    pair(a,b,keys)
                    check(e.TA_N,TA_N,"TA_N")
                    channels(e.POS.v[i+1],POS.v[i+1])
                end
            end
        end
    end
end
for _,p in ipairs{0,42,100,133,196,200,255,300} do
    for _,cols in ipairs{0,3,6} do
        for _,rotate in ipairs{0,1} do
            for i=0,10 do
                local a,b=make(15,i,11),make(15,i,11)
                local e=apply(refs,a,{track0=p,track1=16,track2=53,track3=231,ease=0,
                    nline=cols,cnum=3,at=1,rot=rotate,order=i%4,seed=0,i_index=i,POS={v={}}},36)
                apply(modern,b,{tt_layout=p,tt_delay=16,tt_spacing=53,tt_radius=231,
                    tt_cols=cols,tt_rings=3,tt_turn=1,tt_rotate=rotate,tt_order=i%4},36)
                pair(a,b,keys)
                channels(e.POS.v[i+1],POS.v[i+1])
            end
        end
    end
end
for id=1,41 do
    for _,pos in ipairs{7,34,58,87,135,199,233} do
        local a,b=make(17,1,5),make(17,1,5)
        local opts={track0=pos,track1=0,track2=68,track3=200,ease=id,
                    nline=3,cnum=2,at=1,rot=0,order=0,seed=0,i_index=0,POS={v={}}}
        apply(refs,a,opts,36)
        apply(modern,b,{tt_layout=pos,tt_delay=0,tt_spacing=68,tt_radius=200,
                        tt_cols=3,tt_rings=2,tt_turn=1,tt_ease=id},36)
        pair(a,b,keys)
    end
end
for _,duration in ipairs{-.8,.8} do
    for _,n in ipairs{1,3,7} do
        for f=0,120,3 do
            for i=0,n-1 do
                local a,b=make(f,i,n),make(f,i,n)
                a.layer,b.layer=4,4
                for _,o in ipairs{a,b} do
                    o.effect=function() end
                    o.draw=function(x,y,z,zoom,opacity)
                        if o.alpha*opacity>0 then
                            for _,v in ipairs{x+o.ox,y+o.oy,z+o.oz,zoom*o.zoom,opacity*o.alpha} do
                                o.calls[#o.calls+1]=v
                            end
                        end
                    end
                end
                apply(refs,a,{track0=duration,track1=.12,track2=44,track3=160,k=4,y=17,f=1},542)
                apply(modern,b,{tx_dur=duration,tx_step=.12,tx_spacing=44,tx_rn_sc=160,
                    tx_rn_f=4,tx_rn_dy=17,tx_rn_fade=1},542)
                channels(a.calls,b.calls)
                cases=cases+1
                for _,id in ipairs{651,653} do
                    local original,replacement=make(f,i,n),make(f,i,n)
                    local e=apply(refs,original,{track0=duration*1000,track1=120,track2=155,
                                                 track3=-230,check0=true},id)
                    apply(refs,replacement,{},id+1,e)
                    local new=make(f,i,n)
                    apply(modern,new,{tx_dur=duration,tx_step=.12,tx_rn_dy=-230,tx_rn_sc=155},id)
                    if original.alpha>0 then
                        assert(not new.replaced)
                        pair(original,new,keys)
                    elseif replacement.alpha>0 then
                        assert(new.replaced and new.replaced~="")
                        pair(replacement,new,keys)
                    else
                        check(0,new.alpha,"hidden")
                        cases=cases+1
                    end
                end
            end
        end
    end
end
return string.format("%d reference pairs, %d assertions, max error %.9g",cases,checks,peak)
"""


def main():
    vm = LuaJITVM(find_luajit_dll(None))
    try:
        core = (SCRIPT / "aul2box.lua").read_text("utf8")
        bootstrap = _build_mock_host_lua(SCRIPT) + "\npackage.preload.aul2box=assert(loadstring(" + literal(core) + "))\n"
        print(run(vm, bootstrap + references() + CASES, "TA and GA reference tests"))
    finally:
        vm.close()


if __name__ == "__main__":
    main()

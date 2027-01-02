"""Audit the 86 V1 motion entries plus #988, the fourth Fade+alpha scene change."""
import csv

from audit_classic_routes import preset
from check_legacy_workflows import ROUTES, SCRIPT, controls, literal
from legacy_compat import decode, sections
from test_classic_routes import run
from verify_all import LuaJITVM, _bind_host_controls, _build_mock_host_lua, find_luajit_dll, split_bundle


def source_pairs():
    report = SCRIPT.parent / "Docs/zh-CN/LEGACY_MOTION_PARITY.csv"
    with report.open(encoding="utf-8-sig") as fp:
        rows = list(csv.DictReader(fp))
    ids = {int(row["id"]) for row in rows}
    assert len(rows) == len(ids) == 86
    ids.add(988)
    pairs = {}
    with ROUTES.open(encoding="utf-8-sig") as fp:
        for r in csv.DictReader(fp):
            i = int(r["id"])
            if i not in ids:
                continue
            old = SCRIPT.parents[1] / r["legacy_file"]
            if not old.exists():
                old = SCRIPT.parents[1] / "_Aul2Box_AviUtl1" / r["legacy_file"]
            original = dict(sections(old, decode(old)))[r["legacy_section"]]
            if i==211 and "1 index," in original:
                patched = SCRIPT.parents[1] / "_Aul2Box_AviUtl1" / r["legacy_file"]
                corrected = dict(sections(patched, decode(patched)))[r["legacy_section"]]
                assert corrected == original.replace("1 index,", "1, index,").replace("index, 1 == 0","index, 1) == 0").replace("index, 2 == 0","index, 2) == 0")
                original = corrected
            modern = SCRIPT / r["current_file"]
            actual = dict(split_bundle(decode(modern), modern.stem))[r["current_section"]]
            assert original.strip() and actual.strip(), i
            preset(actual, r["controls"])
            if i == 599:
                assert {"param1=16", "param3=20"} <= set(r["controls"].split(";"))
            if 986 <= i <= 989 and modern.suffix != ".scn2":
                # A local animation is available too, but V1 reads scenechange.
                continue
            if i==509 and modern.suffix==".obj2":
                continue
            pairs.setdefault(i, (original, actual, controls(actual, False, r["controls"])))
    assert set(pairs) == ids
    lua = ["local old,new,init={},{},{}"]
    # Test every valid CP932 unit without loading the external hkmod binary.
    units, decoded = [], []
    for a in range(0x80, 0x100):
        for suffix in [b""] + [bytes([b]) for b in range(0x40, 0xfd)]:
            unit = bytes([a]) + suffix
            try:
                char = unit.decode("cp932")
            except UnicodeDecodeError:
                continue
            if len(char) == 1:
                units.append(unit.hex())
                decoded.append(char)
    lua.append("old.cp932_hex=" + literal("".join(units)))
    lua.append("old.cp932_decoded=" + literal("".join(decoded)))
    # The old easing object uses two local pure-Lua modules. Load those
    # only for the fixture and never consult the user's installed modules.
    uf = SCRIPT.parents[1] / "[Undofish]"
    if not uf.exists():
        uf = SCRIPT.parents[1] / "_Aul2Box_AviUtl1" / "[Undofish]"
    for module in ("easing", "easing_aviutl2020"):
        source = decode(uf / (module + ".lua"))
        lua.append(f'old.{module}=assert(loadstring({literal(source)},"{module}"))')
    # Companion entry points supply the actual shared data, including the
    # graph panel's defaults, repeated options and stale-row cleanup.
    def companion(alias, path, title=None):
        if not path.exists():
            path = SCRIPT.parents[1] / "_Aul2Box_AviUtl1" / path.relative_to(SCRIPT.parents[1])
        source = decode(path)
        if title:
            source = dict(sections(path, source))[title]
        lua.append(f'old.{alias}=assert(loadstring({literal(source)},"{alias}"))')
    companion("uf_panel", uf / "uf_easing.obj")
    companion("uf_option", uf / "@uf_easing.anm", "option")
    spline = SCRIPT / "[Aul2Box_Pack]/@Aul2Box_Spline.obj2"
    editor = dict(split_bundle(decode(spline), spline.stem))["ベジェ曲線エディタ"]
    lua.append(f'new.axis_editor=assert(loadstring({literal(_bind_host_controls(editor))},"axis editor"))')
    lua.append(f'init.axis_editor=assert(loadstring({literal(controls(editor,False,"cg_view=1;cg_axes_on=1"))},"axis defaults"))')
    companion("scene_after", SCRIPT.parents[1] / "[rikky]/@シーチェン.anm", "変化後")
    linefill = SCRIPT.parents[1] / "[ティム]/@ジグザグ塗りT.anm"
    companion("zig_settings", linefill, "ジグザグ塗りT(設定)")
    companion("zig_map", linefill, "ジグザグ塗りT(ﾃﾞｨｽﾌﾟﾚｲｽﾒﾝﾄﾏｯﾌﾟ)")
    companion("zig_paint", linefill, "ジグザグ塗りT(表示)")
    _, stroke, stroke_config = pairs[786]
    assert "cb_map_on=1" in stroke_config, "missing #786 stroke-only displacement route"
    lua.append(f'init.zig_map=assert(loadstring({literal(controls(pairs[786][0],False,""))},"V1 #786 defaults"))')
    lua.append(f'new.stroke=assert(loadstring({literal(_bind_host_controls(stroke))},"new #786 stroke"))')
    lua.append(f'init.stroke=assert(loadstring({literal(stroke_config)},"init #786 stroke"))')
    classic = SCRIPT / "[Aul2Box_Pack]/@Aul2Box_Classic.obj2"
    fade = dict(split_bundle(decode(classic), classic.stem))["旧図形"]
    lua.append(f'new.fade=assert(loadstring({literal(_bind_host_controls(fade))},"new #509 object"))')
    lua.append(f'init.fade=assert(loadstring({literal(controls(fade,False,"cg_kind=5"))},"init #509 object"))')
    for i, (before, after, config) in pairs.items():
        if 986 <= i <= 989 or i in (35, 211, 1083, 296, 297, 417, 1135, 38, 45, 51, 62, 63, 64, 70, 72, 80, 81, 82, 93, 148, 149, 230, 233, 235, 288, 310, 318, 319, 421, 780, 781, 783, 1100, 892, 544, 468, 485, 486, 509, 548, 549, 567, 568, 569, 570, 599, 605, 606, 624, 632, 651, 652, 653, 654, 788, 796, 797, 868):
            for tag, code in (("old", before), ("new", _bind_host_controls(after)), ("init", config)):
                lua.append(f'{tag}[{i}]=assert(loadstring({literal(code)},"{tag} #{i}"))')
        else:
            lua.append(f'assert(loadstring({literal(_bind_host_controls(after))},"V2 #{i}"))')
    return "\n".join(lua)


TESTS = r"""
local count,peak=0,0
local function check(x,y,k)
    local d=math.abs(x-y)
    assert(d<1e-8,k.." "..x.." vs "..y)
    peak=math.max(peak,d)
    count=count+1
end
local sourceEase=setfenv(old.easing,setmetatable({},{__index=_G}))()
local function apply(set,i,f,opt)
    local o=__aul2_make_obj(f,120,f/30,4,false)
    if i==509 or i=="fade" then
        o.framerate=30
        -- Frame indices 0..120 cover 121 samples. V1 reports the final
        -- sample time while V2 returns the entire duration.
        o.totalframe=set==old and 120 or 121
        o.totaltime=o.totalframe/30
    end
    o.index,o.num,o.cx,o.cy,o.ox,o.oy,o.oz=1,3,4,6,35,-4,20
    o.rx,o.ry,o.rz,o.zoom,o.alpha,o.aspect=11,-37,19,1.2,.88,.14
    o.w,o.h,o.screen_w,o.screen_h=80,60,640,360
    o.getpixel=function()return o.w,o.h end
    o.getvalue=function(key)
        if key=="scenechange" then return f/120 end
        return 125
    end
    o.interpolation=function(t,...)
        local v,r={...},{}
        local n=#v/4
        for k=1,n do
            local a,b,c,d=v[k],v[n+k],v[2*n+k],v[3*n+k]
            r[k]=b+.5*t*(c-a+t*(2*a-5*b+4*c-d+t*(3*(b-c)+d-a)))
        end
        return unpack(r)
    end
    o.rand=function(a,b,i,j)
        local v=math.sin((i or 0)*17+(j or f)*3.137)*1337
        return math.floor(a+(b-a+1)*(v-math.floor(v)))
    end
    o.calls={}
    o.tris={}
    o.quads={}
    if i==1135 or i==297 then o.load=function(kind,v) o.loaded=v end end
    o.clips,o.draws,o.polys,o.params,o.triAlpha={},{},{},{},{}
    o.shifts,o.tints={},{}
    o.effect=function(...)
        o.last_effect={...}
        if o.last_effect[1]=="斜めクリッピング" then o.clips[#o.clips+1]=o.last_effect end
        if o.last_effect[1]=="色ずれ" then o.shifts[#o.shifts+1]=o.last_effect end
        if o.last_effect[1]=="単色化" then o.tints[#o.tints+1]=o.last_effect end
    end
    if i==81 and set==old then o.check0=true end
    o.drawpoly=function(v,arity,a,...)
        if type(v)=="number" then
            local args={v,arity,a,...}
            o.polys[#o.polys+1]=args
            for k=0,3 do
                o.quads[#o.quads+1]={args[k*3+1],args[k*3+2],args[k*3+3],args[13+k*2]/o.w,args[14+k*2]/o.h}
            end
            return
        elseif arity==4 then
            for _,p in ipairs(v) do o.quads[#o.quads+1]=p end
            return
        end
        if arity~=3 then return end
        assert(a>0 and a<=1)
        for _,p in ipairs(v) do
            o.tris[#o.tris+1]=p
            o.triAlpha[#o.tris]=a
            o.params[#o.tris]=o.constants
        end
    end
    o.draw=function(...)
        o.draws[#o.draws+1]={...}
        for _,x in ipairs({...}) do o.calls[#o.calls+1]=x end
    end
    o.pixelshader=function(name,dst,src,values) o.shader,o.constants=name,values end
    local env=setmetatable({obj=o,rand=o.rand,i_index=0,pp={},pp2={},POS={v={}}},{__index=_G})
    if i==51 and set==old then
        env.package={loaded={easing=sourceEase}}
        env.require=function() error("no external modules in fixture") end
    end
    if set==new then setfenv(init[i],env)() end
    for k,v in pairs(opt) do
        if k:match("^track%d") or k=="check0" then o[k]=v else env[k]=v end
    end
    if opt.fixture then opt.fixture(o,env) end
    setfenv(set[i],env)()
    if i==38 and set==old then
        check(env.i_index,o.index+1,"source counter")
        local p=assert(env.POS.v[env.i_index])
        check(p[1],o.x+o.ox,"source POS X")
        check(p[2],o.y+o.oy,"source POS Y")
        check(p[3],o.z+o.oz,"source POS Z")
    end
    if i==80 then o.mse=env.MSE end
    if i==38 and set==new then
        local xyz=assert(_G.POS.v[o.index+1])
        check(_G.i_index,o.index+1,"anchor counter")
        check(xyz[1],o.x+o.ox,"anchor X")
        check(xyz[2],o.y+o.oy,"anchor Y")
        check(xyz[3],o.z+o.oz,"anchor Z")
    end
    if i==548 then
        env.pos(1,-5,7)
        env.pos(1,10,-30,2,1.4,.82,.65,4,16,-19)
        env.pos(0,100,200)
    end
    if i==549 then env.pos2(1,1,10,-30,2,1.4,.82,.65,4,16,-19) end
    return o
end
local function publish_axis(layer,p,enabled)
    return apply(new,"axis_editor",15,{
        cg_axes_on=enabled==false and 0 or 1,cg_ids=p.et_list,cg_joins=p.cp_list,
        cg_bounces=p.bn_list,cg_gains=p.br_list,cg_union=p.un_list,cg_first=p.UNION_FIRST,
        fixture=function(o) o.layer=layer;o.scene_id=7 end
    })
end
-- The V1 graph object and its repeated options are the producer of #417's
-- data table. Use their real scripts rather than constructing another table.
do
    local env=setmetatable({UNION_FIRST=0},{__index=_G})
    local modules={}
    env.require=function(name) return assert(modules[name],name) end
    modules.easing=setfenv(old.easing,env)()
    modules.easing_aviutl2020=setfenv(old.easing_aviutl2020,env)()
    local o={layer=3,framerate=30,track0=0,track1=0,track2=25,track3=3,check0=false,load=function() end}
    env.obj=o
    setfenv(old.uf_panel,env)()
    local function row(index,total,id,axes)
        o.track0,o.track1,o.track2,o.track3=id,0,3,20
        o.getoption=function(key,d)
            assert(key=="script_name")
            return index+d>=1 and index+d<=total and "option@uf_easing" or ""
        end
        env.et_list,env.cp_list,env.bn_list,env.br_list,env.un_list=axes,{},{},{},{}
        setfenv(old.uf_option,env)()
    end
    row(1,3,12,{})
    row(2,3,2,{39,11,-9})
    row(3,3,7,{})
    local param=env.g_uf_easing[3].param
    assert(#param.et_list==3 and param.et_list[1][3]==12 and param.et_list[2][3]==-9)
    row(2,2,2,{39,11,-9})
    for _,k in ipairs({"et_list","cp_list","bn_list","br_list","un_list"}) do
        assert(#param[k]==2,"#417 stale "..k)
    end
    local axis,seg,t
    local function point(k,n)
        if k=="num" then return 3 end
        if k=="link" then return axis,3 end
        if k=="index" or (k=="timecontrol" and n=="index") then return seg+t end
        if k=="time" and n then return n end
        if k=="time" or k=="timecontrol" then return seg+t end
        if type(k)=="number" then return ({10,100,-20})[k+1] end
    end
    o.getpoint=function(k,n) if k=="param" then return 3 end return point(k,n) end
    local v=setmetatable({obj={scene_id=7,originframe=15,getpoint=function(k,n)
        if k=="param" then return 15,3 end
        return point(k,n)
    end}},{__index=_G})
    local bus=require("aul2box").bus
    local previous=(bus.raw().bezier or {})[1]
    publish_axis(3,{et_list={12,2,7}})
    publish_axis(3,{et_list={12,{39,11,-9}},br_list={20,20}})
    assert((bus.raw().bezier or {})[1]==previous)
    assert(#bus.read_render("uf_axes",v.obj,3).param.et_list==2)
    for a=0,2 do for s=0,1 do for j=1,9 do
        axis,seg,t=a,s,j*.1
        check(setfenv(old[417],env)(),setfenv(new[417],v)(),"#417 generated table")
    end end end
    local expected=setfenv(old[417],env)()
    local original_global=global
    global={}
    publish_axis(3,{et_list={12,{39,11,-9}},br_list={20,20}})
    local local_records=bus.raw().uf_axes
    bus.raw().uf_axes=nil
    for a=0,2 do for s=0,1 do for j=1,9 do
        axis,seg,t=a,s,j*.1
        check(setfenv(old[417],env)(),setfenv(new[417],v)(),"#417 cross-environment table")
    end end end
    v.obj.originframe=14
    check(setfenv(new[417],v)(),0,"#417 shared data stale")
    v.obj.originframe=15
    local name="Aul2Box_axes_"..bus.render_key(v.obj,3)
    global[name]=global[name].."6,1,1,0;"
    check(setfenv(new[417],v)(),0,"#417 invalid cell")
    bus.raw().uf_axes=local_records
    global=original_global
    v.obj.scene_id=8
    check(setfenv(new[417],v)(),0,"#417 different scene")
    v.obj.scene_id,v.obj.originframe=7,16
    check(setfenv(new[417],v)(),0,"#417 stale frame")
    v.obj.originframe=nil
    v.obj.frame_s,v.obj.frame=11,4
    check(setfenv(new[417],v)(),expected,"#417 local frame")
    v.obj.frame_s,v.obj.frame=nil,nil
    local gp=v.obj.getpoint
    v.obj.getpoint=function(k,n)
        if k=="frame_s" then return 11 end
        if k=="framerate" then return 30 end
        if k=="time" and n==nil then return 4/30 end
        return gp(k,n)
    end
    check(setfenv(new[417],v)(),expected,"#417 track-only frame")
    v.obj.scene_id=nil
    check(setfenv(new[417],v)(),0,"#417 unknown scene")
    v.obj.scene_id,v.obj.originframe,v.obj.getpoint=7,15,gp
    v.obj.getinfo=function(k) if k=="rendering_id" then return 10 end end
    check(setfenv(new[417],v)(),0,"#417 stale rendering ID")
    v.obj.getinfo=function(k) return k=="reference_frame" end
    check(setfenv(new[417],v)(),0,"#417 reference frame")
    v.obj.getinfo=nil
    local stale=bus.read_render("uf_axes",v.obj,3)
    publish_axis(3,{},false)
    publish_axis(4,param)
    env.g_uf_easing,v.g_uf_easing={},{[3]=stale}
    check(setfenv(old[417],env)(),0,"#417 V1 missing layer")
    check(setfenv(new[417],v)(),0,"#417 V2 missing layer")
    -- Ignore malformed and executable fields. Never retain linked values
    -- by reference or access data via an untrusted metatable.
    local function forbidden() error("untrusted axis callback") end
    local ids=setmetatable({{4,forbidden,0/0},"12",math.huge},{__index=forbidden})
    publish_axis(3,{et_list=ids})
    ids[1][1]=18
    local snapshot=bus.read_render("uf_axes",v.obj,3).param.et_list
    assert(snapshot[1][1]==4 and not snapshot[1][2] and not snapshot[1][3])
    assert(not snapshot[2][1] and not snapshot[3][1])
end
-- V1 #235 uses two distinct shared images plus the processed foreground.
do
    local slots={frm="after"}
    local function copy(dst,src) slots[dst]=slots[src];return slots[src]~=nil end
    local function load(name) assert(name=="tempbuffer");copy("obj","tmp") end
    local o={load=load,copybuffer=copy,draw=function() end,effect=function() slots.obj="effect(after)" end}
    for i=1,2 do
        o.track0=i
        setfenv(old.scene_after,setmetatable({obj=o},{__index=_G}))()
    end
    assert(slots["cache:SCRY"]=="effect(after)" and slots["cache:SCRY2"]=="after")
    slots.frm="before"
    local drawn={}
    apply(old,235,30,{change=1,lay=1,fixture=function(s)
        s.load,s.copybuffer=load,copy
        s.draw=function() drawn[#drawn+1]=slots.obj end
        s.effect=function() slots.obj="effect("..slots.obj..")" end
    end})
    assert(table.concat(drawn,"/")=="after/effect(after)/effect(before)")
    for _,key in ipairs({"SCRY2","cache:SCRY2","SCRY","nonexistent"}) do
        local b=apply(new,235,30,{lp_mat=4,lp_cache=key,fixture=function(s)
            s.copybuffer=copy
            s.pixelshader=function(_,dst,src,cb)
                assert(dst=="object" and src[1]=="object" and src[2]=="framebuffer")
                s.bg,s.available=src[3],cb[8]
            end
        end})
        local exists=key~="nonexistent"
        assert(b.available==(exists and 1 or 0))
        if exists then assert(slots[b.bg]==(key=="SCRY" and "effect(after)" or "after"))
        else assert(b.bg=="framebuffer") end
    end
    local bus=require("aul2box").bus
    local bank=bus.raw()
    local original=bank.buffers
    for _,case in ipairs({"ok","current","scene","frame","batch","reference","missing","failed"}) do
        bank.buffers={}
        local names={"cache:SCRY","cache:SCRY2","cache:front"}
        slots["cache:front"],slots.object="effect(before)","input"
        local calls=0
        local b=apply(new,235,30,{lp_mat=5,lp_base=2,lp_post=1,lp_front=case=="current" and 0 or 3,fixture=function(s)
            for j,name in ipairs(names) do
                local rec=bus.stamp_render({name=name},s)
                if j==1 then
                    if case=="frame" or case=="scene" or case=="batch" then rec[case]=-200 end
                    if case=="reference" then rec.reference=not rec.reference end
                    if case=="missing" then rec=nil end
                end
                bank.buffers[bus.render_key(s,j)]=rec
            end
            s.copybuffer=copy
            s.draw=function() s.drawn=slots.object end
            s.pixelshader=function(id,dst,src,cb)
                if id:match("^scn_lap_mix") then
                    assert(src[1]=="object" and src[2]=="framebuffer" and cb[8]==0)
                    s.regular=true
                    return true
                end
                assert(id=="ps_lb_buf_blend@共有バッファ@Aul2Box_LayerBus" and cb[1]==0 and cb[2]==1)
                calls=calls+1
                if case=="failed" then return false end
                slots[dst]=assert(slots[src[1]]).."/"..assert(slots[src[2]])
                return true
            end
        end})
        if case=="ok" or case=="current" then
            local expected=case=="ok" and table.concat(drawn,"/") or "after/effect(after)/input"
            assert(calls==2 and b.drawn==expected and not b.regular,case)
        else
            assert(calls==(case=="failed" and 1 or 0) and b.regular and b.drawn=="input",case)
        end
    end
    bank.buffers=original
    for mode,kind in ipairs({"image","movie","layer"}) do
        local file="fixture-"..kind
        local expected=mode==3 and 19 or file
        local seek
        if mode<=2 then
            drawn={}
            apply(old,235,30,{change=1,lay=0,MOVIE=mode-1,path=file,t=2.125,fixture=function(s)
                s.copybuffer=copy
                s.load=function(name,path,start)
                    if name=="tempbuffer" then return load(name) end
                    assert(name==kind and path==file)
                    slots.obj,seek=kind,start
                end
                s.draw=function() drawn[#drawn+1]=slots.obj end
                s.effect=function() slots.obj="effect("..slots.obj..")" end
            end})
            assert(table.concat(drawn,"/")==kind.."/effect(after)/effect(before)")
            if mode==2 then check(seek,3.125,"#235 V1 movie seek") end
        end
        for _,ok in ipairs({true,false}) do
            slots.object="before"
            local b=apply(new,235,30,{lp_mat=mode,lp_path=file,lp_start=2.125,lp_layer=19,fixture=function(s)
                s.copybuffer=copy
                s.load=function(name,path,start)
                    s.kind,s.path,s.seek=name,path,start
                    slots.object=kind
                    return ok
                end
                s.pixelshader=function(_,dst,src,cb)
                    assert(slots[src[1]]=="before" and src[2]=="framebuffer")
                    s.bg,s.available=src[3],cb[8]
                end
            end})
            assert(b.kind==kind and b.path==expected)
            if mode==2 then check(b.seek,seek,"#235 movie seek") end
            assert(b.available==(ok and 1 or 0))
            if ok then assert(slots[b.bg]==kind) else assert(b.bg=="framebuffer") end
        end
    end
end
-- #786 is an option consumed by #787. Supply a fixed segment instead of
-- loading the old native path finder. Exercise the actual V1 option and
-- consumer, checking buffer identity before and after the displacement.
do
    local function zig(mode,calc,resize,dx,dy)
        local o={track0=0,track1=73,track2=41,track3=6}
        local env=setmetatable({obj=o,BL=5,DX=dx,DY=dy,Md=mode,col=0xffffff,
            RX=0,RY=0,Sd=0,Cf=0,T=127,CV=1,EZ=0,
            require=function(name) assert(name=="T_LineFill_Module") end,
            T_LineFill_Module={LineFill=function() return 80,60,2,{0,0,12,0} end}
        },{__index=_G})
        setfenv(old.zig_settings,env)()
        o.track0,o.track1,o.track2,o.track3,o.check0=17.4,-31,27,calc,resize
        setfenv(old.zig_map,env)()
        o.track0,o.track1,o.track2,o.track3,o.check0=100,20,10,0,true
        local w,h=100+2*math.abs(dx),80+2*math.abs(dy)
        local src,blend,inverted,direct,layer="obj",0,false,false
        local targets,draws,effects={},{},{}
        o.getpixel=function() return 80,60 end
        o.getpixeldata=function() return nil,80,60 end
        o.drawpoly=function() end
        o.load=function(kind,id,raw)
            src=kind
            if kind=="layer" then assert(raw);layer=id end
        end
        o.copybuffer=function(dst,from)
            if dst=="obj" then src=from end
            if dst=="tmp" and from=="obj" and src=="layer" then direct=true end
        end
        o.setoption=function(key,value,x,y)
            if key=="blend" then blend=value end
            if key=="drawtarget" then
                assert(value=="tempbuffer")
                targets[#targets+1]={x,y}
            end
        end
        o.draw=function(x,y,z,s,a) draws[#draws+1]={src,a,blend,inverted} end
        o.effect=function(op,...)
            local t,args={op=op,src=src},{...}
            for j=1,#args,2 do t[args[j]]=args[j+1] end
            effects[#effects+1]=t
            if op=="反転" and t["透明度反転"]==1 then inverted=true end
        end
        setfenv(old.zig_paint,env)()
        assert(not env.T_LineFill and layer==17 and direct~=resize)
        assert(#targets==(resize and 3 or 2) and targets[1][1]==100 and targets[1][2]==80)
        if resize then assert(targets[2][1]==w and targets[2][2]==h and draws[1][1]=="layer") end
        assert(targets[#targets][1]==w+6 and targets[#targets][2]==h+6)
        local pad,map,blur=unpack(effects)
        assert(pad.op=="領域拡張" and pad.src=="cache:LT_LIN")
        assert(pad["左"]==math.abs(dx) and pad["右"]==math.abs(dx))
        assert(pad["上"]==math.abs(dy) and pad["下"]==math.abs(dy))
        assert(map.op=="ディスプレイスメントマップ" and map.src=="cache:LT_LIN")
        assert(map.param0==-31 and map.param1==27 and map.calc==calc and map["ぼかし"]==5)
        assert(map.name=="*tempbuffer" and map["元のサイズに合わせる"]==1)
        assert(blur.op=="ぼかし" and blur["範囲"]==6)
        local a,b=draws[#draws-1],draws[#draws]
        local base,line=a,b
        if mode%2==1 then base,line=b,a end
        assert(base[1]=="cache:LT_ORG" and base[2]==.73 and line[1]=="cache:LT_LIN" and line[2]==.41)
        assert(b[3]==(mode>=2 and "alpha_sub" or 0) and b[4]==(mode>=4) and blend==0)
        return layer,map,w,h,a,b
    end
    -- Use a real RGBA input and the V2 tracer. Record the temporary images
    -- symbolically, keeping their identity across shader and blend calls.
    local ffi=require("ffi")
    local rgba=ffi.new("uint8_t[?]",80*60*4)
    ffi.fill(rgba,80*60*4,255)
    local function fixture(o)
        o.layer,o.effect_layer=9,9
        local slots={object={80,60,"cache:LT_ORG"}}
        local opt={blend="add",drawtarget="framebuffer"}
        o.opts,o.composite=opt,{}
        o.getpixeldata=function() return rgba,80,60 end
        o.getoption=function(k) return opt[k] end
        o.setoption=function(k,v) opt[k]=v end
        o.copybuffer=function(dst,src)
            slots[dst]=assert(slots[src],src)
            if dst=="object" then o.w,o.h=unpack(slots[src]) end
            return true
        end
        o.clearbuffer=function(dst,w,h)
            slots[dst]={w,h,"clear"}
        end
        o.load=function(kind,id)
            assert(kind=="layer")
            o.layer_used,o.w,o.h=id,25,30
            slots.object={o.w,o.h,"map"}
            return true
        end
        o.drawpoly=function(verts,arity)
            assert(arity==4 and opt.drawtarget=="tempbuffer")
            slots.tempbuffer[3]=#verts>4 and "stroke" or "mask"
        end
        o.pixelshader=function(name,dst,src,cb)
            assert(name=="uv_displace_hdr@光学波紋@Aul2Box_Lens")
            assert(slots[src[1]][3]=="stroke" and slots[src[2]][3]=="map")
            assert(cb[1]==o.w and cb[2]==o.h and cb[19]==25 and cb[20]==30)
            slots[dst]={o.w,o.h,"cache:LT_LIN"}
            o.cb=cb
        end
        o.effect=function(name,key,amt)
            assert(slots.object[3]=="cache:LT_LIN" and name=="ぼかし" and key=="範囲")
            o.blur=amt
        end
        o.draw=function(x,y,z,s,a)
            local t=slots.tempbuffer
            if t[3]=="mask" then
                assert(opt.blend=="alpha_sub")
                t[3],t[4]=slots.object[3],true
            else
                local d=o.composite
                d[#d+1]={slots.object[3],a,opt.blend=="none" and 0 or opt.blend,slots.object[4]==true}
            end
        end
    end
    local defaults={obj={}}
    setfenv(init.zig_map,defaults)()
    setfenv(old.zig_map,setmetatable(defaults,{__index=_G}))()
    local a,b=defaults.T_LineFill,apply(new,"stroke",30,{fixture=fixture})
    assert(a.Ly==b.layer_used and a.C==b.cb[7] and a.BL==b.cb[8])
    check(b.cb[4],a.X,"#786 default X")
    check(b.cb[5],a.Y,"#786 default Y")
    for calc=0,2 do
        for mode=0,5 do
            for _,resize in ipairs({false,true}) do
                for _,pad in ipairs({{0,0},{-13,7}}) do
                    local dx,dy=unpack(pad)
                    local layer,map,w,h,first,last=zig(mode,calc,resize,dx,dy)
                    local b=apply(new,"stroke",30,{cb_map_calc=calc,cb_map_x=-31,cb_map_y=27,
                        cb_map_layer=17,cb_map_center=resize and 1 or 0,cb_pad_x=dx,cb_pad_y=dy,
                        cb_mix=mode,cb_base_alpha=73,cb_line_alpha=41,cb_line_blur=6,fixture=fixture})
                    assert(b.layer_used==layer and b.cb and b.cb[3]==2)
                    check(b.cb[4],map.param0,"#786 displacement X")
                    check(b.cb[5],map.param1,"#786 displacement Y")
                    check(b.cb[7],map.calc,"#786 displacement method")
                    check(b.cb[8],map["ぼかし"],"#786 map blur")
                    check(b.cb[1],w,"#786 pad width")
                    check(b.cb[2],h,"#786 pad height")
                    assert(b.cb[18]==(resize and 1 or 0) and b.blur==6)
                    assert(b.w==w+6 and b.h==h+6 and #b.composite==2)
                    for j,v in ipairs({first,last}) do
                        local r=b.composite[j]
                        assert(r[1]==v[1] and r[3]==v[3] and r[4]==v[4])
                        check(r[2],v[2],"#786 opacity")
                    end
                    assert(b.opts.blend=="add" and b.opts.drawtarget=="framebuffer")
                end
            end
        end
    end
end
local function compare(i,f,prev,cur)
    local a,b=apply(old,i,f,prev),apply(new,i,f,cur)
    for k in ("ox oy oz cx cy rx ry rz alpha zoom aspect"):gmatch("%w+") do check(a[k],b[k],i.." "..k) end
    assert(#a.calls==#b.calls,i)
    for j,x in ipairs(a.calls) do check(x,b.calls[j],i.." draw") end
end
for _,f in ipairs({0,3,10,15,19,68,110,119}) do
    compare(38,f,{track0=f*.8,track1=20,track2=0,track3=100,choose=0,ind={},pos={0,0,70,0,140,0},fixture=function(_,env) env.i_index=1 end},{fl_prog=f*.8,fl_del=20})
    compare(93,f,{track0=100,track1=0,track2=100,track3=0,AA=0},{})
    compare(468,f,{track0=5,track1=100,track2=100,track3=100},{})
    compare(509,f,{track0=.5,track1=.5,color=0xffffff},{})
    compare(548,f,{},{})
    for _,duration in ipairs({.3,-.3}) do
        compare(549,f,{track0=duration,track1=.3,track2=2},{pos2_timing={duration,.3,2}})
    end
    compare(605,f,{track0=200,track1=100,track2=3,track3=100,sbn=7.7,zsh=0,rz=10,rrz=0,rs=0,ralp=0},{})
    compare(606,f,{track0=200,track1=100,track2=3,sbn=7.7,rs=0,ralp=0},{})
    compare(624,f,{track0=5,track1=10,track2=0,track3=1},{})
    compare(624,f,{track0=5,track1=10,track2=30,track3=1},{or_int=.3})
    local pos={0,0,30,40,20,-10,0,0,90,21,20,20}
    compare(632,f,{track0=200,track1=100,pos=pos,itk=0},{fl_pts=pos})
end
for _,f in ipairs({0,6,75,119}) do
    for _,n in ipairs({1,5,12,256}) do
        local a=apply(old,544,f,{track0=n,track1=79,track2=600,track3=170,wx=80,wy=110,wz=150,kz=1,s_min=10})
        local b=apply(new,544,f,{tx_ln_cnt=n,tx_ln_amp=79,tx_ln_spd=6,tx_ln_z=150,tx_ln_axes={80,110,170,1,10}})
        assert(#a.quads==n*4 and #b.quads==n*4)
        for j,v in ipairs(a.quads) do for k=1,5 do check(v[k],b.quads[j][k],"line scatter") end end
    end
end
for i=0,120 do
    for axis=0,3 do
        for link=0,2 do
            local code=-16254050-axis*100000000
            local function run(session)
                local function point(key,kind)
                    if key=="param" then
                        if session==old then return code end
                        return 4,0,0,0,0,0,code
                    end
                    if key=="num" then return 2 end
                    if key=="link" then return link,3 end
                    if key=="default" then return 871 end
                    if key=="index" or (key=="timecontrol" and kind=="index") then return i/121 end
                    if type(key)=="number" then return 5+30*key end
                end
                return setfenv(session[892],setmetatable({obj={getpoint=point}},{__index=_G}))()
            end
            check(run(old),run(new),"Bezier T axis")
        end
    end
end
local light=apply(new,297,0,{pz_mode=3,pz_source=0,pz_light_shape="星形",pz_light_stagger=1,pz_light_size=10})
assert(light.loaded=="星形" and #light.quads>8)
local meshTests,lightTests,lightCases=0,0,0
do
    -- Run the legacy mesh builder with an in-memory image slot in place
    -- of rikky_module. Compare projected positions and normalized UVs.
    local ffi=require("ffi")
    local w,h,d=80,60,20
    local pixels=ffi.new("uint8_t[?]",w*h*4)
    for k=0,w*h-1 do
        pixels[k*4],pixels[k*4+1],pixels[k*4+2],pixels[k*4+3]=k%251,174,k%177,255-k%179
    end
    local function image(cmd,slot,x,y)
        if cmd=="i" then return pixels,w,h end
        if cmd=="u" then
            local k=(y*w+x)*4
            return RGB(pixels[k],pixels[k+1],pixels[k+2]),pixels[k+3]/255
        end
    end
    local function single(variant,div,scale,invert,slot,square)
        local o=__aul2_make_obj(12,120,.4,4,false)
        o.w,o.h,o.screen_w,o.screen_h=w,h,640,360
        o.x,o.y,o.track0,o.track1=0,0,scale,1
        local ax,ay=slot and 6 or 0,slot and -5 or 0
        o.getpixel=function(x,y)
            if not x then return w,h end
            if x<0 or y<0 or x>=w or y>=h then return 0,0,0,0 end
            local k=4*(math.floor(y)*w+math.floor(x))
            return pixels[k],pixels[k+1],pixels[k+2],pixels[k+3]/255
        end
        o.getpixeldata=function(src)
            assert(src==(slot and "cache:mesh" or "object"),"single mesh source")
            return pixels,w,h
        end
        o.pixeloption=function() end
        local targetW,targetH
        local set=o.setoption
        o.setoption=function(key,buf,width,height,...)
            if (key=="dst" and buf=="tmp") or (key=="drawtarget" and buf=="tempbuffer") then
                targetW,targetH=width,height
            end
            return set(key,buf,width,height,...)
        end
        o.load=function(kind) assert(variant==old and kind=="tempbuffer") end
        local list={}
        o.drawpoly=function(v,b,c,...)
            if type(v)=="table" then
                for _,pt in ipairs(v) do list[#list+1]=pt end
            else
                local row={v,b,c,...}
                for k=0,3 do list[#list+1]={row[3*k+1],row[3*k+2],0,row[13+k*2]/w,row[14+k*2]/h} end
            end
        end
        local env=setmetatable({obj=o},{__index=_G})
        if variant==old then
            env.require=function(name)assert(name=="rikky_module")end
            env.rikky_module={image=image}
            env.CHUNI_POS={{x=ax,y=ay}}
            env.bu,env.che,env.han=div,invert,5
        else
            setfenv(init[296],env)()
            env.pz_mode,env.pz_source,env.pz_mesh,env.pz_light_zoom,env.pz_invert=4,1,div,scale,invert
            if square~=nil then env.pz_square=square end
            if slot then
                local bus=require("aul2box").bus
                local cache=bus.raw()
                cache.buffers=cache.buffers or {}
                cache.buffers[bus.render_key(o,3)]=bus.stamp_render({name="cache:mesh",x=ax,y=ay},o)
                env.pz_source,env.pz_slot=2,3
            end
        end
        setfenv(variant[296],env)()
        return list,targetW,targetH
    end
    local base=count
    for _,div in ipairs({5,10,17,50}) do
        for _,zoom in ipairs({1,1.5,3}) do
            for invert=0,1 do
                local a,ow,oh=single(old,div,zoom,invert,invert==1)
                local b,nw,nh=single(new,div,zoom,invert,invert==1)
                assert(ow==w*zoom and oh==ow and nw==ow and nh==oh,"#296 square canvas")
                assert(#a==div*div*4 and #a==#b,"#296 topology")
                for k,v in ipairs(a) do
                    for j=1,5 do check(v[j],b[k][j],"#296 mesh "..div.." "..k.."/"..j) end
                end
            end
        end
    end
    meshTests=count-base
    local _,wide,short=single(new,5,1.5,0,false,0)
    assert(wide==w*1.5 and short==h*1.5,"#296 source aspect")
    -- #296: Verify 4K x 3x (11520 > 8192) uses D3D11 16384 limit + graceful 8192 fallback on rejection.
    for _,limit in ipairs({16384,8192}) do
        for _,sq in ipairs({1,0}) do
            local o=__aul2_make_obj(2,60,2/30,2,false)
            o.w,o.h,o.screen_w,o.screen_h=3840,2160,3840,2160
            o.getpixel=function() return 3840,2160 end
            local tw,th
            local setopt=o.setoption
            o.setoption=function(k,v,ww,hh)
                if k=="drawtarget" and v=="tempbuffer" then
                    if ww>limit or hh>limit then return false end
                    tw,th=ww,hh
                end
                return setopt(k,v,ww,hh)
            end
            o.getpixeldata=function() return pixels,w,h end
            local env=setmetatable({obj=o},{__index=_G})
            setfenv(init[296],env)()
            env.pz_mode,env.pz_source,env.pz_mesh,env.pz_light_zoom,env.pz_square=4,1,5,3,sq
            setfenv(new[296],env)()
            if limit==16384 then
                assert(tw==11520 and th==(sq==1 and 11520 or 6480),"#296 4K x3 canvas")
            else
                assert(tw==8192 and th==(sq==1 and 8192 or 6480),"#296 8192 fallback")
            end
        end
    end
    local function lights(variant,frame,div,stagger,angle,invert,test,dense)
        local length=math.max(120,frame+1)
        local o=__aul2_make_obj(frame,length,frame/30,length/30,false)
        o.w,o.h,o.screen_w,o.screen_h=w,h,78,48
        if dense then o.screen_w,o.screen_h=dense[1],dense[2] end
        o.x,o.y,o.framerate=0,0,30
        local use_slot=frame==58
        local ax,ay=use_slot and -8 or 0,use_slot and 15 or 0
        local get=o.getoption
        o.getoption=function(key,...)
            if frame==7 or frame==8193 or frame==8194 then
                if key=="section_num" then return 1 end
                if key=="track_mode" then
                    if frame==8193 and (...)=="pz_light_speed" then return 1 end
                    if frame==8194 and (...)=="pz_ang" then return 1 end
                    return 0
                end
            end
            if frame>8194 and key=="section_num" then return 3 end
            return get(key,...)
        end
        o.track0,o.track1,o.track2,o.track3,o.check0=1.5,1,31,angle,stagger
        local speedQueries,angleQueries=0,0
        o.getvalue=function(track,t)
            if frame==7 and variant==new then error("Static grid must not fetch historical tracks") end
            local k=math.floor(t*30+.5)
            if track==2 or track=="track.pz_light_speed" then
                speedQueries=speedQueries+1
                if frame>8192 then
                    if frame==8194 then return o.track2 end
                    return (k==1 or k==4097 or k==8193) and -947 or 3
                end
                return frame>60 and (o.track2+40*math.cos(t*3)) or o.track2
            end
            if track==3 or track=="track.pz_ang" then
                angleQueries=angleQueries+1
                if frame>8192 then return frame==8193 and angle or angle+20*math.sin(t*.02) end
                return frame>60 and (angle-70*t) or angle
            end
        end
        o.getpixeldata=function(src) assert(src==(use_slot and "cache:anchored" or "object"));return pixels,w,h end
        o.getpixel=function()return w,h end
        local list={}
        local function record(x,y,u,v)
            if dense then
                dense.n=dense.n+1
                if dense.n%113~=1 then return end
            end
            list[#list+1]={x,y,0,u,v}
        end
        o.drawpoly=function(v,b,c,...)
            if type(v)=="table" then
                assert(#v<=16384,"#297 vertex staging limit")
                for _,pt in ipairs(v) do record(pt[1],pt[2],pt[4],pt[5]) end
            else
                local row={v,b,c,...}
                for k=0,3 do record(row[3*k+1],row[3*k+2],row[13+k*2]/d,row[14+k*2]/d) end
            end
        end
        local env=setmetatable({obj=o},{__index=_G})
        if variant==old then
            env.require=function(name)assert(name=="rikky_module")end
            env.rikky_module={image=image}
            env.CHUNI_POS={{x=ax,y=ay}}
            env.test=test
            env.bu,env.size,env.wari,env.han,env.c,env.f,env.che=div,d,50,7,0xffff00,"円",invert
        else
            setfenv(init[297],env)()
            env.pz_nx,env.pz_ny,env.pz_light_size=div,div,d
            env.pz_invert=invert
            env.pz_light_test=test
            env.pz_light_exact=dense and 1 or 0
            env.pz_light_stagger,env.pz_light_speed,env.pz_ang=stagger and 1 or 0,31,angle
            if use_slot then
                local bus=require("aul2box").bus
                local cache=bus.raw()
                cache.buffers=cache.buffers or {}
                cache.buffers[bus.render_key(o,4)]=bus.stamp_render({name="cache:anchored",x=ax,y=ay},o)
                env.pz_source,env.pz_slot=2,4
            end
        end
        setfenv(variant[297],env)()
        if frame>8192 and variant==new then
            assert(speedQueries==(frame==8194 and 0 or frame),"#297 speed history")
            assert(angleQueries==(frame==8193 and 0 or frame),"#297 angle history")
        end
        return list
    end
    for _,div in ipairs({5,10,17,50}) do
        local frames=div==5 and {0,7,58,72,8193,16431,8194,8193} or div==50 and {7} or {0,7,58,72}
        for _,frame in ipairs(frames) do
            local invert=div>=17 and 1 or 0
            local test=(frame==8194 or frame==16431) and 1 or 0
            local a,b=lights(old,frame,div,frame>0,36,invert,test),lights(new,frame,div,frame>0,36,invert,test)
            assert(#a>0 and #a==#b,"light mesh count "..#a.." vs "..#b)
            if test==1 then assert(#a==6*4*div*div,"#297 test array") end
            lightTests,lightCases=lightTests+#a,lightCases+1
            for k,v in ipairs(a) do
                for j=1,5 do check(v[j],b[k][j],"light "..div.."@"..frame.." "..k.."/"..j) end
            end
        end
    end
    -- Exercise the former 96-lamp and 262144-cell cutoffs separately.
    -- Both sides count every vertex but retain just one in 113 for comparison.
    for _,dims in ipairs({{3010,31,5},{270,300,50}}) do
        local dense={dims[1],dims[2],n=0}
        local a=lights(old,7,dims[3],true,36,0,0,dense)
        local total=dense.n
        dense.n=0
        local b=lights(new,7,dims[3],true,36,0,0,dense)
        assert(dense.n==total and #a==#b,"#297 dense "..dense.n.."/"..total)
        for i,p in ipairs(a) do for j,v in ipairs(p) do check(v,b[i][j],"#297 dense") end end
    end
end
local text=apply(new,1135,0,{gl_mode=3,gl_hex=1,gl_code_text="82 A0 82 A2 93 FA 96 7B 3C 3F"})
assert(text.loaded=="あい日本＜?",text.loaded)
do
    local converted=apply(new,1135,0,{gl_mode=3,gl_hex=1,gl_code_text=old.cp932_hex})
    assert(converted.loaded==old.cp932_decoded,"CP932 display table")
    local bytes=old.cp932_hex:gsub("%x%x",function(v) return string.char(tonumber(v,16)) end)
    assert(_G.Mojibake(bytes)==old.cp932_decoded and _G.Mojibake("<a>\r\n")=="<a>\r\n")
    local module={ShiftJISToUTF8=_G.Mojibake}
    local env={obj={},hkmod=module,require=function(m) assert(m=="hkmod") end}
    setfenv(old[1135],env)()
    assert(env.Mojibake==module.ShiftJISToUTF8,"#1135 export name")
    local original=_G.Mojibake
    local existing=function() return "other" end
    _G.Mojibake=existing
    apply(new,1135,0,{gl_mode=3})
    assert(_G.Mojibake==existing)
    _G.Mojibake=original
end
for axis=0,1 do
    local function point(key,n)
        if key=="param" then return 15,1 end
        if key=="num" then return 3 end
        if key=="link" then return axis,2 end
        if key=="index" or key=="timecontrol" then return .5 end
        if key=="time" then return n or .5 end
        if type(key)=="number" then return ({0,20,80})[key+1] end
    end
    local param={et_list={{1,1},{1,1}},un_list={{0,0},{1,0}}}
    publish_axis(1,param)
    local env=setmetatable({obj={getpoint=point,scene_id=7,originframe=15}},{__index=_G})
    check(setfenv(new[417],env)(),axis==0 and 20 or 10,"axis union")
end
do
    local times,values={0,.3,.94,1.15,2.7},{1,-20,80,72,200}
    local env=setmetatable({},{__index=_G})
    local modules={}
    env.require=function(name) return assert(modules[name],name) end
    modules.easing=setfenv(old.easing,env)()
    modules.easing_aviutl2020=setfenv(old.easing_aviutl2020,env)()
    local axis,seg,t
    local function point(key,n)
        if key=="num" then return #values end
        if key=="link" then return axis,2 end
        if key=="index" or (key=="timecontrol" and n=="index") then return seg-1+t end
        if key=="time" and n then return times[n+1] end
        if key=="time" or key=="timecontrol" then return times[seg]+t*(times[seg+1]-times[seg]) end
        if type(key)=="number" then return values[key+1] end
    end
    env.obj={getpoint=function(k,n) if k=="param" then return 1 end return point(k,n) end}
    local cur=setmetatable({obj={getpoint=function(k,n)
        if k=="param" then return 15,1 end
        return point(k,n)
    end}},{__index=_G})
    local function compare_axis(id,union)
        local param={param_list={},v_list={},fps=30,UNION_FIRST=union,
            et_list={{id,-id},{-id,id},{id,39},{12,41}},
            cp_list={{0,0},{0,-32},{0,20},{-17,0}},
            bn_list={{1,0},{2,5},{3,4},{4,5}},
            br_list={{-32,104},{-50,280},{13,-91},{200,20}},
            un_list={{0,0},{0,0},{0,0},{0,0}}}
        if union~=nil then param.un_list[3][1],param.un_list[2][2]=1,1 end
        env.g_uf_easing={{param=param,name_list={}}}
        publish_axis(1,param)
        cur.obj.scene_id,cur.obj.originframe=7,15
        for a=0,1 do
            axis=a
            for s=1,4 do
                seg=s
                for _,u in ipairs({0,.15,.43,.5,.81,.97}) do
                    t=u
                    local x,y=setfenv(old[417],env)(),setfenv(new[417],cur)()
                    check(x,y,("axis %d id %d seg %d t %.2f union %s"):format(a,id,s,u,tostring(union)))
                end
            end
        end
    end
    for id=1,41 do compare_axis(id) end
    for _,id in ipairs({2,12,39,40,41,2015,1204037}) do
        compare_axis(id,0)
        compare_axis(id,1)
    end
end
local phrases=apply(new,45,1,{word_list=1,word_publish=1,word_extra="left, right"})
assert(_G.Line_Text and _G.Line_Text.n>=2,"words")
do
    local function words(set,s,extra)
        local names,images={},{}
        local function setup(o,e)
            local function save(name)
                names[#names+1]=name
                images[name]=o.glyph
            end
            e.rikky_module={image=function(op,name) assert(op=="w");save(name) end}
            o.setfont=function(_,size,style) assert(style==0 and size==16) end
            o.load=function(kind,txt)
                if kind=="text" then o.glyph=txt; o.w,o.h=#txt*14+1,16 end
            end
            o.copybuffer=function(dst)
                if dst:match("^cache:TXT") then save(dst:sub(7)) end
                return true
            end
            o.env=e
        end
        local o=apply(set,45,2,{track0=16,st=s,st2=extra,f="Meiryo",c=0x888888,fixture=setup,
            content=s,word_extra=extra,word_list=1,word_publish=2,font_size=16})
        assert(#o.draws==0)
        local out=set==old and o.env.Line_Text or _G.Line_Text
        assert(out.n==#names)
        for j=1,out.n do
            assert(names[j]=="TXT"..(j-1) and images[names[j]]==out[j])
        end
        return out
    end
    for _,v in ipairs({{" a , ,b, c  ",""},{",",""},{"a,","b, ,c,"},{"空,白","1,2"},
        {"","tail"},{string.rep("a,",25),"last"}}) do
        local a,b=words(old,unpack(v)),words(new,unpack(v))
        assert(a.n==b.n and a.min==b.min and a.max==b.max)
        for j=1,a.n do assert(a[j]==b[j],"phrase "..j) end
    end
    local many=words(new,string.rep("a,",128),"last")
    assert(many.n==130 and many[129]=="" and many[130]=="last")
end
for id=0,5 do
    local prev=apply(old,81,0,{track0=45,track1=100,track2=4,track3=0,rmm=0,offsetrange=1000,ang2=0,Chroma={12,id},AMcol=100,col=0xff1212,seed=777,randslices=0,LoadTemp=0,fade=0,ROT=0}).last_effect
    local now=apply(new,81,0,{km_type=3,sp_oblique=1,sp_layout=0,sp_cols=4,sp_alt=1,sp_rgb=12,sp_pair=id,sp_cut=45,km_prog=0}).constants
    assert(prev[1]=="色ずれ")
    check(prev[9],now[12],"channel pair")
    check(prev[3],now[6]*math.abs(now[15]),"distance")
    check(prev[7],math.abs(now[15])*100,"strength")
    check(math.sin(math.rad(prev[5])),now[3],"shift x")
    check(-math.cos(math.rad(prev[5])),now[4],"shift y")
end
for _,n in ipairs({1,17,64,65,100}) do
    local rows=apply(new,81,1,{sp_layout=0,sp_cols=n,sp_soft=5,sp_tint=40,sp_rgb=12})
    check(rows.constants[5],5,"strip feather")
    check(rows.constants[6],12,"strip shift")
    check(rows.constants[7],.4,"strip tint")
    assert(#rows.constants==416,"slice")
    for i=2,n do check(rows.constants[13+4*(i-1)],rows.constants[14+4*(i-2)],"strip seam") end
end
for _,angle in ipairs({0,35,90,-72}) do
    for mode=8,9 do
        local roll=apply(new,230,48,{cub_type=mode,cub_curve=80,cub_angle=angle})
        assert(#roll.tris>0,"roll")
        for _,v in ipairs(roll.tris) do
            assert(v[3]<=1e-9 and v[4]>=-1e-8 and v[5]>=-1e-8 and v[4]<=1+1e-8 and v[5]<=1+1e-8)
        end
    end
    local c=apply(new,780,48,{chv_angle=angle,chv_width=5,chv_tip=21,chv_height=45})
    check(c.constants[4],5,"width")
    check(c.constants[5],math.cos(math.rad(angle)),"angle")
    check(c.constants[7],.21,"tip width")
    check(c.constants[8],45,"height")
end
for _,id in ipairs({233,310}) do
    for _,f in ipairs({5,31,56,93,112}) do
        local polka=apply(new,id,f,{dot_count=20,dot_drift=100,dot_seed=1,dot_mat=0})
        local u=polka.constants
        assert(#u==1300 and u[4]>=0,"polka "..#u)
        check(u[3],f/120,"polka progress")
        local slide=(100+polka.rand(0,45,200,1))*5*math.max(0,(f/120-.2)/.8)
        check(u[13],math.cos(math.rad(45))*slide,"slide X")
        check(u[14],-math.sin(math.rad(45))*slide,"slide Y")
    end
end
for _,f in ipairs({1,30,54}) do
    local intro=apply(new,421,f,{bl_dur=2,bl_time=1,bl_strips=0})
    local outro=apply(new,421,120-f,{bl_dur=-2,bl_time=1,bl_strips=0})
    check(intro.constants[6],f/60,"blinds in")
    check(outro.constants[6],f/60,"blinds out")
end
do
    local function fixture(o,e)
        e.rikky_module={file=function() end,type=type}
        o.pixeloption=function() end
        o.copybuffer=function() return true end
        o.load=function(kind,name) if kind=="figure" then o.loaded=name end end
        o.drawpoly=function(v,n)
            if o.loaded=="四角形" then o.back=v end
        end
    end
    for _,center in ipairs({1,25,100,141,200}) do for _,width in ipairs({0,1,100,200}) do
        local a=apply(old,288,0,{track0=center,track1=width,check0=true,cc=0x654321,c2=0x109ade,gg=0,fixture=fixture})
        local b=apply(new,288,0,{or_tw=720,or_gradient=1,or_bcol=0x654321,or_bcol2=0x109ade,or_bmid=center,
            or_bwidth=width,or_trim0=13,or_trim1=76,fixture=fixture})
        local x,y=a.last_effect,b.last_effect
        assert(x[1]==y[1] and x[7]==-90 and x[8]=="中心X" and y[6]=="中心Y")
        check(x[3],y[3],"#288 start color")
        check(x[5],y[5],"#288 end color")
        check(x[9],y[7],"#288 gradient center")
        check(x[11],y[9],"#288 gradient width")
        assert(b.back and #b.back>=4)
        for j=1,#b.back,4 do
            local v=b.back
            check(v[j][5],v[j+3][5],"#288 leading edge")
            check(v[j+1][5],v[j+2][5],"#288 trailing edge")
            assert(v[j][5]>=.13 and v[j+1][5]<=.760001 and v[j][5]<v[j+1][5])
        end
    end end
end
for i=0,13 do
    local c=apply(new,62,2,{tc_bld=i,tc_idx0=0,tc_cnt=500})
    check(c.constants[5],i,"color blend")
end
for _,id in ipairs({318,319}) do
    local c=apply(new,id,8,{ul_pad={2,6,11,17}})
    for j,k in ipairs({11,2,17,6}) do check(c.last_effect[1+2*j],k,"underline margin") end
end
for _,kind in ipairs({0,1,2,3,4,-1,-2}) do
    for _,radius in ipairs({30,150}) do
        local pos={6,4,10,90,30,60}
        compare(82,5,{track0=radius,track1=66,track2=15,track3=23,check0=false,pos=pos,
                seed=9,md=1,offset=7,col=0xff0000,col_am=0,fld=kind,fd=1,view=0},
            {tf_line=kind<0 and 5-kind or kind+1,tf_pts=pos,tf_dy=0,tf_cstr=0,tf_rad=radius,
             tf_str=66,tf_rand=15,tf_seed=9,tf_zm=23,tf_off=7,tf_al=-100})
        local function guide(o,e)
            o.index,o.num=2,3
            o.getinfo=function() return false end
            o.putpixel=function() end
            o.getoption=function(k)
                if k=="camera_param" then return {x=7,y=-8,z=-900} end
                if k=="billboard" then return 0 end
            end
            o.setoption=function(k,v) if k=="billboard" then o.bill=v end end
            o.load=function() end
            o.drawpoly=function(v,...)
                if type(v)=="number" then o.guide={v,...} else
                    o.guide={}
                    for _,p in ipairs(v) do
                        for j=1,3 do table.insert(o.guide,p[j]) end
                    end
                    o.guide[21]=v[1][7]
                end
            end
            e.EffectorValue={}
            o.legacy=e.EffectorValue
        end
        local a=apply(old,82,5,{track0=radius,track1=66,track2=15,track3=23,check0=false,pos=pos,
            seed=9,md=1,offset=7,col=0xff0000,col_am=0,fld=kind,fd=1,view=1,fixture=guide})
        local b=apply(new,82,5,{tf_line=kind<0 and 5-kind or kind+1,tf_pts=pos,tf_dy=0,tf_cstr=0,tf_rad=radius,
            tf_str=66,tf_rand=15,tf_seed=9,tf_zm=23,tf_off=7,tf_al=-100,tf_view=1,ef_preview=0,fixture=guide})
        -- Isolate the V1 line guide. The independent field overlay adds a third sprite.
        check(a.legacy.Line,_G.EffectorValue.Line,"#82 line weight")
        assert(#a.calls==16 and #b.calls==16 and b.bill==0 and b.alpha==0)
        for k,v in ipairs(a.calls) do check(v,b.calls[k],"#82 endpoint") end
        for j=1,12 do check(a.guide[j],b.guide[j],"#82 line") end
        check(a.guide[21],b.guide[21],"#82 line alpha")
    end
end
for _,angle in ipairs({0,45,89.99,90,180,-126.8,360}) do
    for _,n in ipairs({1,2,12,18,64}) do
        for _,width in ipairs({0,90,100}) do
            local s=apply(new,51,0,{km_type=3,sp_oblique=1,sp_layout=0,sp_cut=angle,sp_cols=n,sp_width=width,sp_fade=0,sp_move=0})
            local area=0
            for i=1,#s.tris,3 do
                local a,b,c=s.tris[i],s.tris[i+1],s.tris[i+2]
                area=area+((b[4]-a[4])*(c[5]-a[5])-(b[5]-a[5])*(c[4]-a[4]))*.5
                for _,p in ipairs({a,b,c}) do
                    check(p[1],(p[4]-.5)*80,"slice x")
                    check(p[2],(p[5]-.5)*60,"slice y")
                end
            end
            check(area,1,"slice coverage")
        end
    end
end
-- MultiSlicer_P renders a padded square. Recover the original face limits
-- from its UVs, then check the actual clipped vertices and per-face alpha.
local start51=count
do
    local function pitch(angle,p,n,width,fade,delay,shuffle,range,curve)
        local prev=apply(old,51,0,{track0=angle,track1=p,track2=width,track3=360,
            check0=true,fd=1,fdw=fade,nm=n,rndmm=range,delay=delay,shuffle=shuffle,
            seed=91,ease=curve,bias=18,d_angle=-31,ps=1})
        local now=apply(new,51,0,{km_type=3,sp_oblique=1,sp_layout=1,sp_canvas=0,km_prog=100-math.abs(p),
            sp_step=range,sp_widthfade=fade,sp_cut=angle,sp_cover=width,sp_cols=n,sp_fade=1,
            sp_alpha=100,sp_move=1,km_tile_y=0,sp_dist=p<0 and -360 or 360,
            sp_seed=91,sp_span=delay,sp_ord=({[0]=0,[1]=4,[2]=4,[3]=2})[shuffle],sp_bias=18,
            sp_unique=shuffle==1 and 1 or 0,
            sp_ang=-31,ease_mode=curve==0 and 1 or 0,ease_id=1,sp_soft=1})
        local nx,ny=math.cos(math.rad(angle)),math.sin(math.rad(angle))
        local half=math.sqrt(2)*50
        local expected={}
        for i,q in ipairs(prev.polys) do
            local l=(q[13]-half)*nx+(q[14]-half)*ny
            local r=(q[15]-half)*nx+(q[16]-half)*ny
            expected[i]={l,r,q[1]-q[13]+half,q[2]-q[14]+half,q[21]}
            if now.constants then
                local k=12+4*(i-1)
                check(now.constants[k+1]-now.constants[k+4],l,"#51 lower cut")
                check(now.constants[k+2]+now.constants[k+4],r,"#51 upper cut")
            end
        end
        assert(#now.tris>0,"#51 visible")
        check(now.constants[8],#prev.polys,"#51 stop at diagonal")
        for j=1,#now.tris,3 do
            local center=0
            for k=j,j+2 do
                local v=now.tris[k]
                center=center+((v[4]-.5)*80*nx+(v[5]-.5)*60*ny)/3
            end
            local band
            for _,q in ipairs(expected) do
                if q[1]-1e-9<=center and center<=q[2]+1e-9 then band=q break end
            end
            assert(band,"#51 triangle outside source strip")
            for k=j,j+2 do
                local v=now.tris[k]
                check(v[1]-(v[4]-.5)*80,band[3],"#51 travel X")
                check(v[2]-(v[5]-.5)*60,band[4],"#51 travel Y")
                check(now.triAlpha[k],band[5],"#51 alpha")
            end
        end
    end
    for _,a in ipairs({0,45,89.99,90,172,-126.8,360}) do
        for _,p in ipairs({-32,17,47}) do
            for _,n in ipairs({2,12,64}) do
                pitch(a,p,n,100,0,0,0,{10,200},12)
                pitch(a,p,n,72,1,3,1,{12,48},0)
                pitch(a,p,n,72,1,3,2,{12,48},0)
                pitch(a,p,n,81,0,2,3,{180,225},12)
            end
        end
    end
end
do
    -- MultiSlicer_P supplies an over-unity alpha for direct rendering.
    -- On V2 it is folded into premultiplied pixels before vertex opacity.
    for _,preset in ipairs({1,2}) do for _,distance in ipairs({0,11,900}) do
        for _,p in ipairs({8,46,94}) do
            local function capture(o)
                o.getoption=function(key) if key=="drawtarget" then return "framebuffer" end end
                o.setoption=function(key,v,x,y)
                    if (key=="dst" or key=="drawtarget") and x then o.cw,o.ch=x,y end
                    if key=="blend" and v=="alpha_add2" then o.add=true end
                end
                o.clearbuffer=function() end
            end
            local a=apply(old,51,0,{track0=32,track1=p,track2=100,track3=distance,
                check0=preset==2,fd=1,fdw=0,nm=3,rndmm={100,100},delay=0,shuffle=0,
                seed=91,ease=0,bias=0,d_angle=0,ps=1,fixture=capture})
            local b=apply(new,51,0,{sp_canvas=preset,sp_cols=3,sp_cut=32,sp_step={100,100},
                sp_fade=1,sp_alpha=100,sp_dist=distance,km_prog=100-p,sp_soft=1,
                ease_mode=1,ease_id=1,fixture=capture})
            assert(#b.triAlpha>0)
            for _,alpha in ipairs(b.triAlpha) do check(a.polys[1][21],alpha*b.constants[416],"#51 gain") end
            if preset==2 then
                assert(a.add and b.add)
                check(a.cw,b.cw,"#51 canvas width")
                check(a.ch,b.ch,"#51 canvas height")
            end
        end
    end end
end
local start80=count
do
    local function clips(angle,random,alt,origin,ref,expansion,id,depth,look,canvas,cols)
        canvas,cols=canvas or 0,cols or 9
        local function fit(o)
            o.x,o.y=22,-11
            o.getoption=function(k) if k=="drawtarget" then return "framebuffer" end end
            o.setoption=function(k,v,w,h)
                if k=="drawtarget" and w then o.cw,o.ch=w,h end
                if k=="blend" and v=="alpha_add" then o.add=true end
            end
            o.clearbuffer=function() end
        end
        depth=depth or 27
        local color=look and {0xffffff,0x000000,0xff2100,0x00c1d2} or 0xff1212
        local option=apply(old,80,0,{track0=3,track1=-6,track2=depth,check0=not origin,
            randX=1,randY=1,offset=ref==0 and 100 or tostring(ref),blur=2,Temp=canvas==3 and 1 or 0,fixture=fit})
        local prev=apply(old,81,0,{track0=angle,track1=57,track2=cols,track3=expansion,
            check0=alt,rmm=-30,offsetrange=640,ang2=look==-1 and "center" or look and tostring(look) or 0,
            Chroma={12,id},AMcol=100,col=color,
            seed=777,randslices=random,LoadTemp=canvas==2 and 1 or 0,fixture=fit,fade=1,ROT=0,MSE=assert(option.mse)})
        local now=apply(new,81,0,{km_type=3,sp_oblique=1,sp_layout=2,km_prog=43,
            sp_cut=angle,sp_cover=100+expansion,sp_cols=cols,sp_fade=1,sp_canvas=canvas,fixture=fit,sp_alpha=100,
            sp_move=1,km_tile_x=3,km_tile_y=-6,km_tile_z=depth,sp_origin=origin and 1 or 0,
            sp_rand_x=1,sp_rand_y=1,sp_rand_z=1,sp_dist=640,sp_alt=alt and 1 or 0,
            sp_width=90*random,sp_seed=777,sp_span=0,sp_bias=-30,sp_ref=ref,sp_soft=2,
            sp_rgb=12,sp_pair=id,sp_tint=100,sp_look=look or 0,sp_palette=look and color or {}})
        if canvas>0 then
            assert(prev.add and now.add and prev.cw==now.cw and prev.ch==now.ch)
            for _,k in ipairs({"ox","oy","zoom","rz"}) do check(prev[k],now[k],"#80 full transform "..k) end
        end
        angle=prev.clips[1][5]
        local nx,ny=-math.sin(math.rad(angle)),math.cos(math.rad(angle))
        local bound=math.abs(nx)*40+math.abs(ny)*30
        local bands={}
        for i,clip in ipairs(prev.clips) do
            local center=clip[7]*nx+clip[9]*ny
            if center+clip[3]/2>-bound and center-clip[3]/2<bound then
                bands[#bands+1]={center-clip[3]/2,center+clip[3]/2,prev.draws[i],clip[11],prev.shifts[i],prev.tints[i]}
            end
        end
        assert(#bands>0 and #now.tris>0,"#80/81 visible")
        for j=1,#now.tris,3 do
            local params=assert(now.params[j])
            check(params[12],id,"#81 pair")
            check(params[413],ny,"#81 chroma X")
            check(params[414],-nx,"#81 chroma Y")
            check(params[415],1,"#81 clipping order")
            local center=0
            for k=j,j+2 do
                local v=now.tris[k]
                center=center+((v[4]-.5)*80*nx+(v[5]-.5)*60*ny)/3
            end
            local group=13
            while group+4<13+params[8]*4 and center>params[group+1] do group=group+4 end
            local strip
            for _,entry in ipairs(bands) do
                if math.abs(entry[1]-params[group])<1e-8 and math.abs(entry[2]-params[group+1])<1e-8 then
                    strip=entry
                    entry.seen=true
                    break
                end
            end
            assert(strip,"#80/81 clip does not match source")
            check(params[5],strip[4],"#80 blur")
            local amount=math.abs(params[group+2])
            check(params[6]*amount,strip[5][3],"#81 shift width")
            check(100*amount,strip[5][7],"#81 shift strength")
            check(100*amount*params[7],strip[6][3],"#81 tint strength")
            check(params[group+3],strip[6][7],"#81 palette")
            for k=j,j+2 do
                local v=now.tris[k]
                local draw=strip[3]
                local a=math.rad(draw[8])
                local x,y=(v[4]-.5)*80*draw[4],(v[5]-.5)*60*draw[4]
                check(v[1]-x*math.cos(a)+y*math.sin(a),draw[1],"#81 travel X")
                check(v[2]-x*math.sin(a)-y*math.cos(a),draw[2],"#81 travel Y")
                check(v[3],strip[3][3],"#80 Z jitter")
                check(now.triAlpha[k]*(canvas>0 and 1 or .88),strip[3][5],"#80 reference fade")
            end
        end
        for _,entry in ipairs(bands) do assert(entry.seen,"#81 skipped strip") end
    end
    for _,canvas in ipairs({2,3}) do for _,cols in ipairs({9,65,100}) do
        for _,angle in ipairs({0,37,145}) do for _,random in ipairs({0,1}) do
            clips(angle,random,true,true,0,14,4,27,nil,canvas,cols)
        end end
    end end
    for _,angle in ipairs({0,45,-27.8,90,145}) do
        for _,random in ipairs({0,1}) do
            clips(angle,random,true,false,0,14,4,0)
            clips(angle,random,true,true,-3,32,4,0,-1)
            clips(angle,random,false,true,3,-8,4,0,3)
            for id=0,5 do
                clips(angle,random,false,false,0,0,id)
                clips(angle,random,true,true,-3,25,id)
                clips(angle,random,false,true,3,-12,id)
            end
        end
    end
end
local stop81=count
-- The first V1 section publishes a layer record, and the second reads it.
-- Run both in the same environment, keeping each test's layer data local.
local cycleCases,cardCases=0,0
do
    local function cycle(index,n,delta,radius,width,mix,fade,color,turn,option)
        local reference
        local center=360/n*index-95+delta
        local function fixture(o)
            o.index,o.num,o.layer=index,n,7
        end
        local function publish(o,env)
            fixture(o)
            if option then
                local opts=setmetatable({obj=o,isColm=1,colmCol=0xcc333f,adrz=78,isOpp=1,CA={}},{__index=_G})
                o.track0,o.track1,o.track2,o.track3=mix,37,-1,19
                setfenv(old[149],opts)()
                env.CA=assert(opts.CA)
                reference=opts.CA.layer7
            end
            o.track0,o.track1,o.track2,o.track3=radius,width,-95,center
        end
        local orig=apply(old,148,6,{fixture=publish,isUseoption=option and 1 or 0,
            isColm=color,colmCol=0xf4deb0,aff=mix,isAlp=fade,alpr=73,isBlur=1,blur=8,dis=100,isrotate=turn})
        local saved=_G.CA
        _G.CA={layer3="other"}
        local v2=apply(new,option and 149 or 148,6,{fixture=fixture,or_mode=6,or_classic=1,or_rad=radius,or_publish=option and 1 or 0,
            or_offset=-95,or_center=center,or_width=width,or_mix=mix,or_col_on=color,or_alpha=fade,
            or_inw=turn,or_fade=option and 37 or 73,or_turn=option and 78 or 0,or_dim_on=option and 1 or 0,
            or_bias=option and -1 or 100,or_soft=option and 19 or 8,or_opposite=option and 1 or 0})
        assert(_G.CA.layer3=="other")
        if option then
            for k,v in pairs(reference) do assert(_G.CA.layer7[k]==v,"#149 CA field "..k) end
        else assert(not _G.CA.layer7) end
        _G.CA=saved
        for _,k in ipairs({"ox","oy","alpha","rz"}) do check(orig[k],v2[k],"#148/149 "..k) end
        local focus,dim=0,0
        for _,effect in ipairs(orig.tints) do
            if effect[3]==0xf4deb0 then focus=effect[7] else dim=effect[7] end
        end
        local p=v2.constants or {0,0,0,0,0,0,0,0,0,0}
        if v2.alpha>0 then
            check(focus,p[4]*100,"#148 focus")
            check(dim,p[8]*100,"#149 idle")
            check(orig.last_effect[3],p[10]*v2.h*4,"#148/149 blur input")
        end
        cycleCases=cycleCases+1
    end
    for _,i in ipairs({0,1,5,10}) do
        for _,delta in ipairs({0,.01,29.99,-30,30,180,350,-360,720}) do
            for _,mix in ipairs({0,45,100}) do
                cycle(i,11,delta,500,30,mix,1,1,1,false)
                cycle(i,11,delta,2500,30,mix,1,1,1,true)
                cycle(i,11,delta,70,0,mix,0,0,0,true)
                cycle(i,11,delta,500,1090,mix,0,1,1,false)
            end
        end
    end
    local modern=apply(new,148,3,{or_classic=0,or_center=-240,or_width=30,or_mix=100,or_fade=100})
    check(modern.alpha,.88,"modern wrap")
    modern=apply(new,148,3,{or_classic=0,or_center=-60,or_width=30,or_opposite=1,or_fade=100})
    check(modern.alpha,.88,"modern opposite peak")
end
local stop149=count
do
    local function cards(n,f,bw,bh,mirror,spin,minimum)
        local function fixture(o)
            o.culling=0
            o.getoption=function(name) if name=="culling" then return o.culling end end
            o.setoption=function(name,value) if name=="culling" then o.culling=value end end
            o.getvalue=function(name)
                if name=="rz" then return 37.25 end
                return 0
            end
            o.load=function(kind,path)
                assert((path or kind)=="back.png")
                o.w,o.h=bw,bh
                return true
            end
            o.copybuffer=function(to,from)
                if to=="object" then o.w,o.h=80,60 end
                return true
            end
        end
        local function publish(o,env)
            fixture(o)
            o.track0,o.track1,o.track2,o.track3=n,160,117,245
            env.wx,env.wy,env.wz,env.kx,env.ky,env.kz,env.s_min=64,120,90,spin,1,1-spin,100-minimum
            setfenv(old[485],env)()
            o.track0=mirror
        end
        local orig=apply(old,486,f,{fixture=publish,file="back.png"})
        local a=apply(new,485,f,{fixture=fixture,or_card_phase=1,or_cnt=n,or_span=160,
            or_spd=117,or_rng=245,or_range_x=64,or_range_y=120,or_range_z=90,
            or_spin_x=spin,or_spin_y=1,or_spin_z=1-spin,or_scmin=minimum})
        assert(#a.calls==0 and a.alpha==.88,"A must not render or hide cards")
        local read=apply(old,486,f,{fixture=function(o) fixture(o); o.track0=mirror end,file="back.png"})
        local split=apply(new,486,f,{fixture=fixture,or_card_phase=2,or_mirror=mirror,or_flip_src="back.png"})
        assert(#orig.calls==#split.calls and #read.calls==#split.calls)
        for j,v in ipairs(orig.calls) do
            check(v,read.calls[j],"#485 old B "..j)
            check(v,split.calls[j],"#486 new B "..j)
        end
        for _,key in ipairs({"n","v","r","w","wx","wy","wz","kx","ky","kz","s_min"}) do _G[key]=nil end
        local stale=apply(new,486,f+1,{fixture=fixture,or_card_phase=2})
        assert(#stale.calls==0 and stale.alpha==.88)
        local v2=apply(new,486,f,{fixture=fixture,or_mode=7,or_classic=1,or_cnt=n,or_mirror=mirror,
            or_card_phase=0,or_flip_src="back.png",or_span=160,or_spd=117,or_rng=245,or_range_x=64,or_range_y=120,
            or_range_z=90,or_spin_x=spin,or_spin_y=1,or_spin_z=1-spin,or_scmin=minimum})
        assert(#orig.calls==#v2.calls and #orig.draws==n*2,"#485/486 face count")
        for j,v in ipairs(orig.calls) do check(v,v2.calls[j],"#485/486 draw "..j) end
        check(v2.culling,0,"#486 restore culling")
        check(v2.w,80,"#486 restore width")
        check(v2.h,60,"#486 restore height")
        if n>0 then check(v2.constants and v2.constants[11] or 0,mirror,"#486 mirror") end
        cardCases=cardCases+1
    end
    for _,f in ipairs({0,8,37,98,119}) do
        for _,n in ipairs({0,1,5,64,111}) do
            cards(n,f,80,60,0,1,100)
            cards(n,f,173,24,1,0,30)
            cards(n,f,33,191,1,1,0)
        end
    end
    cards(1000,119,181,96,0,1,1)
end
local stop486=count
local sectorCases=0
do
    local function sector(set,f,secs,step,mode,power,angle,da)
        local out={}
        local function effect(...)
            for _,x in ipairs({...}) do out[#out+1]=x end
        end
        local o={time=f/30,totaltime=4,track0=secs,track1=angle,track2=100,track3=20,
            load=effect,effect=effect,rz=0}
        local e=setmetatable({obj=o,mode=mode,beki=power,c2=da,s2=step,h2=11,col=123,
            package={loaded={aul2box={render={effect=function(_,...) effect(...) end}}}}},{__index=_G})
        if set==new then
            setfenv(init[567],e)()
            e.ad_time,e.ad_ease,e.ad_power,e.ad_angle,e.ad_angled=secs,mode,power,angle,da
            e.ad_diam,e.ad_diamd,e.ad_stroke,e.ad_stroked,e.ad_color=100,step,20,11,123
        end
        setfenv(set[567],e)()
        out[#out+1]=o.rz
        return out
    end
    -- 31/30 s at duration 1.4 with diameter 100+84*t distinguishes
    -- equivalent real-number formulas that round to 120 vs 122 pixels.
    for _,args in ipairs({{1.4,84,320,155},{-.1,6,15,-180},{-.3,18,255,45},{-.5,30,360,0}}) do
        for mode=0,2 do for power=1,5 do for f=0,120 do
            local function run(set) return sector(set,f,args[1],args[2],mode,power,args[3],args[4]) end
            local a,b=run(old),run(new)
            assert(#a==12 and #a==#b)
            for j,x in ipairs(a) do
                if type(x)=="number" then check(x,b[j],"#567 sector "..j)
                else assert(x==b[j]) end
            end
            sectorCases=sectorCases+1
        end end end
    end
    -- The extra V2 fractional powers require a nonnegative base even
    -- when cancellation at the exit endpoint yields t slightly above 1.
    for _,mode in ipairs({1,2}) do
        local last=sector(new,120,-.2,20,mode,1.5,120,60)
        assert(last[4]==120 and last[12]==-180)
    end
end
local stop567=count
local adcCases=0
do
    local keys={[568]={"xx","yy","zz"},[569]={"rx","ry","rz"},[570]={"ss","aa","as"}}
    local function editor(set,id,f,n,limit,mask,show,scale)
        local o=__aul2_make_obj(f,120,f/30,4,false)
        o.ox,o.oy,o.oz,o.rx,o.ry,o.rz,o.zoom,o.alpha,o.aspect=4,-8,10,20,-8,21,1.3,.73,.07
        local e=setmetatable({obj=o},{__index=_G})
        if set==new then setfenv(init[id],e)() end
        local a,b={85,33,-20},{125,68,30}
        if scale and id==570 then a,b={10,98,89},{695,2,-85} end
        local pts,live={},{}
        for j=1,n do pts[j*2-1],pts[j*2]=0,190*math.cos(j*1.56) end
        for j,k in ipairs(keys[id]) do
            local use=math.floor(mask/2^(j-1))%2
            -- A disabled channel reads the current (nonlinear) host value.
            live[j]=a[j]+(b[j]-a[j])*(f/120)^2
            e[k],e["ad_enable"..j]=use,use
            if set==new and f%2==1 then e["ad_enable"..j]=use==1 end
            e["ad_v"..j.."a"],e["ad_v"..j.."b"]=use==1 and a[j] or live[j],b[j]
        end
        o.track3,e.pos,e.gn,e.hojo,e.bufsize=n,pts,limit,show,100
        e.gwsize,e.ghsize,e.line,e.BN,e.col=400,300,1+2*(mask%4),3,0xffff00
        e.ad_n,e.ad_pts,e.ad_clamp,e.ad_preview=n,pts,limit,show
        e.ad_w,e.ad_h,e.ad_line,e.ad_sub=e.gwsize,e.ghsize,e.line,e.BN
        if scale then
            e.bufsize,e.ad_canvas,e.ad_color_line=scale,scale,e.col
            e.line,e.ad_line=e.line+.8,e.line+.8
        else
            e.ad_canvas=0
        end
        o.getvalue=function(k,_,edge)
            if edge==0 then return a[k+1] elseif edge==-1 then return b[k+1] end
            return live[k+1]
        end
        o.getinfo=function() return false end
        local function noop() end
        o.load,o.setanchor,o.setoption=noop,noop,noop
        if scale then
            local out={}
            local function add(...) for _,v in ipairs({...}) do out[#out+1]=v end end
            local state={blend="add",drawtarget="framebuffer"}
            o.screen_w,o.screen_h=640,360
            o.setoption=function(k,v,cw,ch)
                state[k]=v
                if v=="tempbuffer" then add(cw,ch) end
            end
            o.getoption=function(k) return state[k] end
            o.load=function(kind,shape,col,r)
                if kind=="figure" then add(shape=="円" and 1 or 0,col,r)
                else assert(kind=="tempbuffer"); o.loaded=true end
            end
            o.clearbuffer=function(_,w,h) assert(w==640*scale/100 and h==360*scale/100) end
            o.copybuffer=function(dst,src) assert(dst=="object" and src=="tempbuffer"); o.loaded=true end
            o.draw=function(...) add(o.aspect,...) end
            o.drawpoly=function(v,...)
                if set==old then
                    local q={v,...}
                    for j=1,12 do add(q[j]) end
                    add(q[21] or 1)
                else
                    local order,opacity=...
                    assert(order==4 and #v%4==0)
                    for j,p in ipairs(v) do
                        add(p[1],p[2],p[3])
                        if j%4==0 then add(opacity) end
                    end
                end
            end
            setfenv(set[id],e)()
            assert(o.loaded)
            if set==new then
                assert(state.drawtarget=="framebuffer" and state.blend=="add" and o.aspect==.07)
            end
            return out
        end
        local out,marker
        local segments,steps={},(n+1)*e.BN
        local function capture(...)
            if set==old then
                local v={...}
                if id==568 then return v end
                if id==569 then return {v[6],v[7],v[8]} end
                return {v[4],v[5],o.aspect}
            end
            if id==568 then return {o.ox-4,o.oy+8,o.oz-10} end
            if id==569 then return {o.rx-20,o.ry+8,o.rz-21} end
            return {o.zoom/1.3,o.alpha/.73,o.aspect}
        end
        o.draw=function(...) out=capture(...) end
        o.drawpoly=function(v,...)
            if set==old then
                marker={v,...}
                if #segments<=steps then segments[#segments+1]=marker end
            else
                -- V2 draws ten extra grid lines, then the diagonal,
                -- curve and playhead in one vertex batch.
                for j=1,steps+1 do
                    local first=(j==steps+1 and 10 or 10+j)*4
                    local xy={}
                    for k=first+1,first+4 do
                        for idx=1,3 do xy[#xy+1]=v[k][idx] end
                    end
                    segments[j]=xy
                end
                marker={}
                for j=#v-3,#v do
                    for k=1,3 do marker[#marker+1]=v[j][k] end
                end
            end
        end
        setfenv(set[id],e)()
        if not out then assert(set==new and show==0) out=capture() end
        if show==1 then
            assert(marker and #marker==12)
            assert(#segments==steps+1)
            for _,quad in ipairs(segments) do
                for idx=1,12 do out[#out+1]=quad[idx] end
            end
            for _,v in ipairs(marker) do out[#out+1]=v end
        else assert(not marker) end
        return out
    end
    for id=568,570 do for _,n in ipairs({1,4,16}) do for limit=0,1 do for mask=0,7 do
        for _,f in ipairs({0,1,7,22,37,59,60,81,119,120}) do
            local show=(n==4 or mask==0 or mask==7) and 1 or 0
            local a=editor(old,id,f,n,limit,mask,show)
            local b=editor(new,id,f,n,limit,mask,show)
            for j,x in ipairs(a) do check(x,b[j],"#"..id.." ADC "..j) end
            local scale=({50,100,133})[1+mask%3]
            a=editor(old,id,f,n,limit,mask,show,scale)
            b=editor(new,id,f,n,limit,mask,show,scale)
            assert(#a==#b,"ADC canvas command count")
            for j,x in ipairs(a) do check(x,b[j],"#"..id.." canvas "..j) end
            adcCases=adcCases+1
        end
    end end end end
end
local stop570=count
local colorCases={}
do
    -- Match V1 named blend modes to the V2 selector. Compare inputs to
    -- the compositing stage, without using the V2 shader as a V1 oracle.
    local blend={0,1,6,2,3,4,7,8,9,10,11,12,13,5}
    local colors={0xff1c5c,0xff546e,0xd48b77,0xbab382,0xd6cc8b}
    local positions={}
    for i,col in ipairs(colors) do positions[i]={col=col,pos=1-i/#colors} end
    local function args(...)
        local v,out={...},{}
        for j=1,#v,2 do out[v[j]]=v[j+1] end
        return out
    end
    local function compare_color(id,a,b)
        colorCases[id]=(colorCases[id] or 0)+1
        assert((a.dye~=nil)==(b.constants~=nil),"#"..id.." selected character "..a.index)
        if a.dye then
            local r,g,bl=RGB(a.dye.color)
            local expected={r/255,g/255,bl/255,a.dye["強さ"]/100,blend[(a.dye.blend or 13)+1]}
            for k,x in ipairs(expected) do check(x,b.constants[k],"#"..id.." color "..k) end
        end
    end
    local function glyph(i)
        return function(o)
            o.index,o.num,o.layer=i,31,7
            o.getoption=function() return false end
            o.effect=function(name,...)
                assert(name=="グラデーション" or name=="単色化",name)
                o.dye=args(...)
            end
        end
    end
    for _,id in ipairs({62,70}) do
        for _,selection in ipairs({" 3, 12 ",{1,4,6,7},5,"10,2","-1, 4"}) do
            -- #70 documents numeric N but calls pairs(N). Its explicit
            -- equivalent list avoids that original script error.
            local ids=id==70 and selection==5 and {1,2,3,4,5} or selection
            for b=0,13 do for _,shift in ipairs({-2,0,2}) do
                for _,i in ipairs({0,1,3,4,5,6,11,12,13,14}) do
                    local a=apply(old,id,2,{track0=81,track1=b,track2=shift,int=-4,
                        col1=colors[2],id=ids,enable=1,fixture=glyph(i)})
                    local v=apply(new,id,2,{tc_str=77,tc_bld=blend[b+1],tc_idx0=shift,
                        tc_indices=selection,tc_cols={colors[2]},fixture=glyph(i)})
                    compare_color(id,a,v)
                end
            end end
        end
    end
    for _,repeat_n in ipairs({-7,0,1,3}) do for _,phase in ipairs({0,1,2.5,20,33,87,999}) do
        for _,i in ipairs({0,1,7,29,30}) do for channel=0,13 do
            local bylayer=channel%2==1
            local distance=channel%3==0
            local a=apply(old,63,3,{track0=phase,track1=repeat_n,track2=67,track3=channel,
                check0=bylayer,col1=colors,Shift2=distance and "6" or 0,fixture=glyph(i)})
            local v=apply(new,63,3,{tc_str=67,tc_bld=blend[channel+1],tc_repeat=repeat_n,
                tc_layer=bylayer and 1 or 0,tc_off=phase,tc_distance=distance and 6 or 0,
                tc_cols=bylayer and positions or colors,fixture=glyph(i)})
            compare_color(63,a,v)
        end end
    end end
    local function framebuffer(index,location,fail)
        return function(o,env)
            glyph(index)(o)
            env.m_col={}
            o.getinfo=function() return false end
            o.x,o.y,o.cz=location,-location,2
            o.getvalue=function() return 125 end
            o.getpixeldata=function() error("unexpected framebuffer download") end
            local x,y,s,blur,mosaic=0,0,0,0,0
            local function restore() o.w,o.h=80,60 end
            o.copybuffer=function(dst,src)
                if src=="framebuffer" then
                    if fail=="capture" then return false end
                    o.w,o.h=o.screen_w,o.screen_h
                elseif dst=="obj" or dst=="object" then restore() end
                return true
            end
            o.load=function(name,l,t,w,h)
                if name=="tempbuffer" then restore() return end
                assert(name=="framebuffer" and w==h)
                x,y,s=math.floor(l),math.floor(t),w
                o.w,o.h=w,h
            end
            local dye=o.effect
            o.effect=function(name,...)
                local p=args(...)
                if name=="クリッピング" then
                    x,y=p["左"],p["上"]
                    o.w,o.h=o.w-x-p["右"],o.h-y-p["下"]
                    s=o.w
                    o.cx,o.cy,o.cz=11,12,13
                    o.ox,o.oy,o.oz=20,30,40
                    if fail=="crop" then error("simulated crop failure") end
                elseif name=="ぼかし" then
                    assert(p["サイズ固定"]==1)
                    blur=math.max(0,p["範囲"])
                elseif name=="モザイク" then mosaic=math.max(0,p["サイズ"])
                else dye(name,...) end
            end
            o.getpixel=function(px,py)
                if fail=="read" then error("simulated sample failure") end
                assert(o.w==o.h and o.w==s)
                o.sample={x,y,s,px,py,blur,mosaic}
                -- Deterministic injected centre colour, not a blur kernel.
                return RGB((x+px+index)%256,(y+py)%256,(blur+3*mosaic)%256)
            end
        end
    end
    for _,id in ipairs({64,72}) do
        for _,radius in ipairs({-30,-3,0,1,6,39,50}) do
            for _,location in ipairs({-999,0,100.5,999}) do for channel=0,13 do
                local fixture=framebuffer(channel,location)
                local a=apply(old,id,7,{track0=85,track1=channel,track2=radius,fixture=fixture})
                local v=apply(new,id,7,{tc_str=85,tc_bld=blend[channel+1],tc_rad=radius,fixture=fixture})
                for k,x in ipairs(a.sample) do check(x,v.sample[k],"#"..id.." sample "..k) end
                for k in ("ox oy oz cx cy cz rx ry rz alpha zoom w h"):gmatch("%w+") do
                    check(a[k],v[k],"#"..id.." restore "..k)
                end
                compare_color(id,a,v)
            end end
        end
        for _,fail in ipairs({"capture","crop","read"}) do
            local v=apply(new,id,7,{tc_rad=7,fixture=framebuffer(2,100,fail)})
            assert(not v.constants and v.w==80 and v.h==60)
            assert(v.cx==4 and v.cy==6 and v.cz==2 and v.ox==35 and v.oy==-4 and v.oz==20)
        end
    end
end
local stopColor=count
local pairCases,settleCases=0,0
do
    for _,id in ipairs({651,653}) do for _,ms in ipairs({-1201,3,703}) do
        for _,fade in ipairs({false,true}) do for i=0,6 do
            for _,f in ipairs({0,1,4,9,15,30,55,75,89,100,110,118,120}) do
                local shared
                local function base(o)
                    o.index,o.num=i,7
                    o.load=function(kind,v) assert(kind=="text") o.glyph=v end
                end
                local a=apply(old,id,f,{track0=ms,track1=135,track2=173,track3=-224,check0=fade,
                    fixture=function(o,e) base(o) shared=e end})
                local b=apply(old,id+1,f,{fixture=function(o,e)
                    base(o)
                    for _,k in ipairs({"ta","tb","s","y","fade","word","num"}) do e[k]=shared[k] end
                end})
                local v=apply(new,id,f,{tx_classic=1,tx_dur=ms/1000,tx_step=.135,tx_rn_sc=173,
                    tx_real_glyph=1,tx_rn_dy=-224,tx_rn_fade=fade and 1 or 0,fixture=base})
                local first=apply(new,id,f,{tx_dur=ms/1000,tx_step=.135,tx_rn_sc=173,
                    tx_rn_dy=-224,tx_real_glyph=2,tx_rn_fade=fade and 1 or 0,fixture=base})
                for _,k in ipairs({"ta","tb","s","y","fade","num","i"}) do
                    check(shared[k],_G[k],"#"..id.." publish "..k)
                end
                assert(table.concat(_G.word)==table.concat(shared.word))
                local read=apply(old,id+1,f,{fixture=base})
                local second=apply(new,id+1,f,{tx_real_glyph=3,fixture=base})
                for _,k in ipairs({"zoom","alpha","oy"}) do
                    check(a[k],first[k],"A source "..k)
                    check(b[k],read[k],"old B "..k)
                    check(b[k],second[k],"new B "..k)
                end
                assert(not first.glyph and not second.glyph,"split uses the supplied glyphs")
                for _,k in ipairs({"ta","tb","s","y","fade","num","i","word"}) do _G[k]=nil end
                local ref=a.alpha>0 and a or b
                check(v.alpha,ref.alpha,"glyph opacity #"..id)
                if v.glyph then
                    assert(table.concat(shared.word):find(v.glyph,1,true) and #v.glyph==1,"V1 replacement pool")
                end
                if ref.alpha>0 then
                    assert((v.glyph~=nil)==(ref==b),"glyph phase #"..id)
                    check(v.zoom,ref.zoom,"glyph scale")
                    check(v.oy,ref.oy,"glyph height")
                end
                pairCases=pairCases+1
            end
        end end
    end end
    local stale=apply(new,652,1,{tx_real_glyph=3})
    assert(stale.alpha==.88 and stale.oy==-4 and stale.zoom==1.2,"ignore stale A")
    local custom=apply(new,651,17,{tx_real_glyph=1,tx_classic=1,tx_rn_chars="猫",fixture=function(o)
        o.load=function(_,v) o.glyph=v end
    end})
    assert(custom.glyph=="猫","custom replacement pool")
    -- Multiplication by .01 instead of division by 100 pushes the
    -- replacement's first sample above 1 and hides it without fading.
    local function edge(o,e)
        o.time=(35/100)*.01
        o.rand=function() return 35 end
        e.rand=o.rand
        o.load=function(_,v) o.glyph=v end
    end
    local a=apply(old,653,0,{track0=1,track1=10,track2=120,track3=-200,check0=false,fixture=edge})
    local b=apply(old,654,0,{ta=.001,tb=.01,s=120,y=-200,fade=0,fixture=edge})
    local v=apply(new,653,0,{tx_real_glyph=1,tx_classic=1,tx_dur=.001,tx_step=.01,tx_rn_sc=120,tx_rn_fade=0,fixture=edge})
    assert(a.alpha==0 and b.alpha>0 and v.glyph and v.alpha==b.alpha,"#653/654 exact start")
end
local stopPairs=count
do
    for _,n in ipairs({2,3,7,26}) do for i=0,n-1 do
        for _,ms in ipairs({1,997,1800}) do for _,jitter in ipairs({0,31,80}) do
            local elapsed=ms*.001
            local u=(i-1)/(n-1)
            for _,t in ipairs({0,.07,.28,.42,.55,.78,1,1.4,(1-u)/4,(2-u)/4,(2+u)/4,(1+u)/2}) do
                local function init_char(o)
                    o.index,o.num,o.time=i,n,math.max(0,t*elapsed)
                end
                local a=apply(old,868,4,{track0=ms,track1=654,track2=jitter,track3=331,
                    cx=-45,seed=117,fixture=init_char})
                local v=apply(new,868,4,{nz_ms=ms,nz_mag=654,nz_jitter=jitter,nz_shift=331,
                    nz_center=-45,nz_seed=117,ta_cat=4,fixture=init_char})
                local classic=apply(new,868,4,{nz_ms=ms,nz_mag=654,nz_jitter=jitter,nz_shift=331,
                    nz_center=-45,nz_seed=117,ta_cat=6,fixture=init_char})
                check(classic.alpha,a.alpha,"#868 source opacity")
                check(v.zoom,a.zoom,"#868 zoom")
                check(v.ox,a.ox,"#868 x")
                -- Keep any upstream opacity when applying the entrance.
                check(v.alpha,a.alpha*.88,"#868 opacity")
                settleCases=settleCases+1
            end
        end end
    end end
    for f=0,32 do
        local v=apply(new,868,f,{ta_cat=4,fixture=function(o) o.index,o.num=0,1 end})
        assert(v.alpha>=0 and v.alpha<=.88 and math.abs(v.ox)<1e6 and math.abs(v.zoom)<1e6)
    end
end
local stopSettle=count
local orbitCases={[605]=0,[606]=0,[624]=0}
do
    -- Record the actual host protocol as well as the results. A stub with
    -- a default frame argument would otherwise conceal the #624 mismatch.
    local function instrument(o,e)
        local fps=e.testFps or 30
        o.framerate,o.time=fps,o.frame/fps
        local rand,interp=o.rand,o.interpolation
        o.sequence={}
        local function record(tag,...)
            o.sequence[#o.sequence+1]={tag,...}
        end
        o.rand=function(...) record("rand",...); return rand(...) end
        e.rand=o.rand
        o.interpolation=function(...) record("interp",...);return interp(...) end
    end
    local function orbit(id,f,prev,cur,fps)
        prev.fixture,cur.fixture=instrument,instrument
        prev.testFps,cur.testFps=fps,fps
        local a,b=apply(old,id,f,prev),apply(new,id,f,cur)
        assert(#a.sequence==#b.sequence,"#"..id.." calls")
        for j,r in ipairs(a.sequence) do
            local s=b.sequence[j]
            assert(#r==#s and r[1]==s[1],"#"..id.." arity")
            for k=2,#r do check(r[k],s[k],"#"..id.." "..r[1].." argument "..k) end
        end
        if id==624 then
            for _,k in ipairs({"ox","oy","rz"}) do check(a[k],b[k],"#624 "..k) end
        else
            assert(#a.calls==#b.calls and #a.calls==24)
            for j,v in ipairs(a.calls) do check(v,b.calls[j],"#"..id.." draw "..j) end
        end
        orbitCases[id]=orbitCases[id]+1
    end
    for _,f in ipairs({0,1,3,21,30,33,87,119}) do
        for _,ticks in ipairs({0,1,7,29,30,50,100}) do
            for _,seed in ipairs({1,15,100}) do
                orbit(624,f,{track0=97,track1=151,track2=ticks,track3=seed},
                    {or_rad=97,or_rng=151,or_seed=seed,or_int=ticks*.01})
            end
            if ticks>0 then
                for _,delay in ipairs({-1.5,0,7.7}) do
                    for _,scope in ipairs({0,27,100}) do
                        orbit(605,f,{track0=217,track1=ticks,track2=3,track3=scope,sbn=delay,
                            zsh=125,rz=123,rrz=62,rs=65,ralp=29},
                            {or_rad=217,or_int=ticks*.01,or_delay=delay,or_zamp=125,or_roll=123,
                            or_rng=62,or_scmin=35,or_opmin=71,or_scope=scope})
                    end
                    for _,fps in ipairs({24000/1001,30,60000/1001,240}) do
                        orbit(606,f,{track0=217,track1=ticks,track2=3,sbn=delay,rs=65,ralp=29},
                            {or_rad=217,or_int=ticks*.01,or_delay=delay,or_scmin=35,or_opmin=71},fps)
                    end
                end
            end
        end
    end
end
local stopOrbit=count
do
    local rank=require("aul2box").legacy_rank
    for _,n in ipairs({1,2,3,16,17,63,128,257,1024}) do
        for _,seed in ipairs({-99,-1,0,1,17,505,9999}) do
            local p={}
            for j=1,n do p[j]=j-1 end
            math.randomseed(seed)
            for j=n,2,-1 do local k=math.random(j); p[k],p[j]=p[j],p[k] end
            local nextNumber=math.random()
            math.randomseed(seed)
            for j=n,2,-1 do math.random(j) end
            for j=1,n do assert(rank(n,seed,j-1)==p[j]) end
            assert(math.random()==nextNumber,"private shuffle changed global stream")
        end
    end
    local anchors,sizes=0,0
    for _,n in ipairs({3,8,16}) do
        local pts={}
        for j=1,n do
            pts[2*j-1],pts[2*j]=j*20.1-31,40-j*33
            pts[2*n+2*j-1],pts[2*n+2*j]=(j-2)*120,j%3*100
        end
        for i=0,n-1 do
            local function fixture(o,env)
                o.index,o.num,env.i_index=i,n,i
                o.getoption=function() return "framebuffer" end
                o.setoption=function(k,v,w,h)
                    if v=="tempbuffer" then o.tw,o.th=w,h end
                    o.target=v
                end
                o.load=function(k) o.loaded=k end
            end
            for _,seed in ipairs({-33,0,505}) do
                for ord=0,4 do
                    for _,offset in ipairs({0,-2,5}) do
                        local order=offset==0 and {} or {3,0,1,7}
                        compare(38,27,{track0=37,track1=18,track2=ord,track3=135,sd=seed,ad=offset,
                            ind={unpack(order)},choose=offset==0 and 0 or 1,pos=pts,fixture=fixture},
                            {fl_prog=37,fl_del=18,fl_ord=({[0]=0,1,2,4,3})[ord],fl_seed=seed,
                             fl_order=order,fl_i0=offset,fl_pts=pts,fl_scale_pair={135,200},fixture=fixture})
                        anchors=anchors+1
                    end
                end
            end
            if n<=8 then
                for _,ss in ipairs({50,100,135}) do
                    for itk=0,1 do
                        local a=apply(old,632,27,{track0=240,track1=ss,pos=pts,itk=itk,fixture=fixture})
                        local b=apply(new,632,27,{fl_layout=2+itk,fl_scale_pair={ss,240},fl_pts=pts,fixture=fixture})
                        for _,k in ipairs({"ox","oy","zoom"}) do check(a[k],b[k],"#632 "..k) end
                        if itk==1 then
                            check(a.tw,b.tw,"#632 canvas width")
                            check(a.th,b.th,"#632 canvas height")
                            assert(a.loaded=="tempbuffer" and b.loaded==a.loaded and b.target=="framebuffer")
                            assert(#a.calls==4 and #b.calls==4)
                            for j,x in ipairs(a.calls) do check(x,b.calls[j],"#632 draw") end
                        end
                        sizes=sizes+1
                    end
                end
            end
        end
    end
    assert(anchors==1215 and sizes==66)
end
local sceneCases={[781]=0,[783]=0,[1100]=0,[93]=0}
do
    local effects={[781]="scn_classic_slide",[783]="scn_luma_dissolve@網点ディザ切@Aul2Box_Transition",
        [1100]="aul2_builtin_color@SDF_IQ2D@Aul2Box_Shader"}
    local function scene(id,t,length,prev,cur)
        local function fixture(o)
            o.w,o.h=641,359
            o.screen_w,o.screen_h=641,359
            o.totalframe=length
            o.getvalue=function(k) assert(k=="scenechange");return t end
            o.copybuffer=function() return true end
            o.setoption=function() end
            o.load=function() end
            o.drawpoly=function(...)
                local p={...}
                if #p==20 then o.polys[#o.polys+1]=p end
            end
            o.effect=function(name,...)
                if name=="方向ブラー" then o.blur={...} end
                if name=="反転" then o.invert=true end
                if name=="斜めクリッピング" then o.clips[#o.clips+1]={...} end
                o.last_effect={name,...}
            end
        end
        prev.fixture,cur.fixture=fixture,fixture
        local a,b=apply(old,id,7,prev),apply(new,id,7,cur)
        sceneCases[id]=sceneCases[id]+1
        assert(#b.draws==1 and b.constants and b.shader==effects[id],"#"..id.." scene draw")
        return a,b.constants
    end
    for _,t in ipairs({0,1}) do
        local o=apply(new,781,7,{fixture=function(o)
            o.getvalue=function()return t end
            o.load=function(k)o.loaded=k end
        end})
        assert(#o.draws==1 and not o.shader and o.loaded==(t==1 and "framebuffer" or nil),"#781 endpoints")
    end
    for _,frames in ipairs({1,2,3,4,17,60,101}) do
        for frame=0,frames do
            local t=(frame+1)/(frames+2)
            for axis=0,1 do
                for _,parts in ipairs({1,5,20,37,256}) do
                    local blur=frame==0 and 0 or (parts==256 and 5000 or 51)
                    if blur<=128 and parts<=256 then
                        local a,c=scene(781,t,frames,{track0=blur,track1=axis,SC=parts},
                            {tr_fd_axis=axis,tr_fd_blur=blur,tr_fd_parts=parts})
                        local extent=axis==0 and a.w or a.h
                        assert(#a.polys==parts and #c%4==0)
                        check(c[1],extent,"#781 extent")
                        check(c[2],axis,"#781 axis")
                        check(c[3],a.blur[2],"#781 blur")
                        check(c[4],parts,"#781 segments")
                        check(c[5],frame==0 and 1 or 0,"#781 first")
                        check(c[6],frame==frames and 1 or 0,"#781 last")
                        assert(c[5]+c[6]==#a.clips)
                        for j,p in ipairs(a.polys) do
                            check(c[8+j],p[13+axis]/extent,"#781 start UV")
                            check(c[9+j],p[17+axis]/extent,"#781 end UV")
                        end
                    else
                        -- Multi-pass host directional blur + batched strips for >64px radius or >256 segments.
                        local function mp_fixture(o)
                            o.w,o.h=641,359
                            o.screen_w,o.screen_h=641,359
                            o.totalframe=frames
                            o.getvalue=function(k) assert(k=="scenechange");return t end
                            o.copybuffer=function() return true end
                            o.setoption=function() return true end
                            o.clearbuffer=function() return true end
                            o.load=function() end
                            o.strips={}
                            o.drawpoly=function(...)
                                local p={...}
                                if type(p[1])=="table" then
                                    for i=1,#p[1],4 do
                                        o.strips[#o.strips+1]={p[1][i],p[1][i+1],p[1][i+2],p[1][i+3]}
                                    end
                                elseif #p==20 then
                                    o.polys[#o.polys+1]=p
                                end
                            end
                            o.effect=function(name,...)
                                if name=="方向ブラー" then o.blur={...} end
                                if name=="斜めクリッピング" then o.clips[#o.clips+1]={...} end
                            end
                        end
                        local a=apply(old,781,7,{track0=blur,track1=axis,SC=parts,fixture=mp_fixture})
                        local b=apply(new,781,7,{tr_fd_axis=axis,tr_fd_blur=blur,tr_fd_parts=parts,fixture=mp_fixture})
                        sceneCases[781]=sceneCases[781]+1
                        local extent=axis==0 and a.w or a.h
                        assert(not b.shader and b.blur and #b.strips==parts and #a.polys==parts,"#781 multipass strips")
                        check(b.blur[2],a.blur[2],"#781 multipass blur range")
                        check(b.blur[4],a.blur[4],"#781 multipass blur angle")
                        assert(#b.clips==#a.clips,"#781 multipass edge clips")
                        for j,p in ipairs(a.polys) do
                            local q=b.strips[j]
                            check(q[1][4+axis],p[13+axis]/extent,"#781 multipass start UV")
                            check(q[3][4+axis],p[17+axis]/extent,"#781 multipass end UV")
                        end
                    end
                end
            end
        end
    end
    -- #781: Also verify >256 segments (400 strips) directly against V1.
    for axis=0,1 do
        for _,blur in ipairs({51,5000}) do
            local function mp400(o)
                o.w,o.h=641,359
                o.screen_w,o.screen_h=641,359
                o.totalframe=17
                o.getvalue=function() return 9/19 end
                o.copybuffer=function() return true end
                o.setoption=function() return true end
                o.clearbuffer=function() return true end
                o.load=function() end
                o.strips={}
                o.drawpoly=function(...)
                    local p={...}
                    if type(p[1])=="table" then
                        for i=1,#p[1],4 do o.strips[#o.strips+1]={p[1][i],p[1][i+1],p[1][i+2],p[1][i+3]} end
                    elseif #p==20 then o.polys[#o.polys+1]=p end
                end
                o.effect=function(name,...) if name=="方向ブラー" then o.blur={...} end end
            end
            local a=apply(old,781,7,{track0=blur,track1=axis,SC=400,fixture=mp400})
            local b=apply(new,781,7,{tr_fd_axis=axis,tr_fd_blur=blur,tr_fd_parts=400,fixture=mp400})
            sceneCases[781]=sceneCases[781]+1
            local extent=axis==0 and a.w or a.h
            assert(#a.polys==400 and #b.strips==400 and b.blur[2]==a.blur[2],"#781 400 strips")
            for j,p in ipairs(a.polys) do
                check(b.strips[j][1][4+axis],p[13+axis]/extent,"#781 400 start UV")
                check(b.strips[j][3][4+axis],p[17+axis]/extent,"#781 400 end UV")
            end
        end
    end
    for frame=0,120 do
        local t=frame/120
        for _,soft in ipairs({0,.1,10,53.5,100}) do
            for invert=0,1 do
                local a,c=scene(783,t,120,{track0=soft,check0=invert==1},{tr_fd_soft=soft,tr_fd_inv=invert})
                assert(a.last_effect[1]=="ルミナンスキー" and c[3]==3)
                check(c[1],a.last_effect[3],"#783 threshold")
                check(c[2],a.last_effect[5],"#783 soft width")
                check(c[5],a.invert and 1 or 0,"#783 inversion")
            end
        end
        for _,theta in ipairs({-360,-117.3,0,45,90,180,240,360}) do
            for _,width in ipairs({0,100,1000}) do
                local a,c=scene(1100,t,120,{track0=theta,track1=width},{tr_fd_wipe=theta,tr_fd_edge=width})
                local p=a.clips[1]
                check(c[1],math.sin(math.rad(p[6])),"#1100 normal X")
                check(c[2],-math.cos(math.rad(p[6])),"#1100 normal Y")
                check(c[3],-p[2]*c[1]-p[4]*c[2],"#1100 plane")
                check(c[4]-4,p[8],"#1100 feather")
            end
        end
    end
    for idx=0,11 do
        local function fit(o) o.index,o.num=idx,12 end
        for _,seed in ipairs({-2000,0,177}) do
            for _,power in ipairs({-200,0,73,100,200}) do
                local function anchor(start,offset,mode)
                    compare(93,0,{track0=power,track1=seed,track2=132,track3=start,AA=offset,fixture=fit},
                        {fl_piv=mode,fl_corner=start,fl_seed=seed,fl_pivot_pair={power,132},fixture=fit})
                    sceneCases[93]=sceneCases[93]+1
                end
                anchor(0,0,0)
                for start=1,4 do
                    anchor(start,idx,1)
                    anchor(start,0,({5,3,4,2})[start])
                end
            end
        end
    end
end
local fadeCases=0
do
    local function fade(id,clock,p0,p1)
        -- Every call has the same object-local time. Only scenechange moves.
        local function fixture(o)
            o.getvalue=function(key) assert(key=="scenechange");return clock end
        end
        local prev={track0=p0,track1=p1,color=0x3b8dc7,fixture=fixture}
        local cur={fixture=fixture}
        if id==986 then cur.tr_fd_ang,cur.tr_fd_dir=p0,p1
        elseif id==987 then cur.tr_fd_zoom,cur.tr_fd_rad=p0,p1
        elseif id==988 then cur.tr_fd_size=p0
        else cur.tr_fd_tint,cur.tr_fd_pct,cur.tr_fd_col=p0,p1,prev.color end
        local a,b=apply(old,id,41,prev),apply(new,id,41,cur)
        assert(#a.calls==5 and #b.calls==5,"#"..id.." fade draw")
        for k,v in ipairs(a.calls) do check(v,b.calls[k],"#"..id.." draw "..k) end
        local left,right=a.last_effect,b.last_effect
        -- Normalize V2 spelling and no-ops. V1 saturates at 100 (legacy/tint.py).
        if id==987 then left[1]="放射ブラー" end
        if id==989 then left[3],left[4]=math.min(100,left[3]),"色" end
        local strength=id==986 and left[5] or left[3]
        if strength==0 or (id==988 and strength<1) then
            assert(not right,"#"..id.." identity effect")
        else
            assert(right and #left==#right,"#"..id.." effect")
            for k,v in ipairs(left) do
                if type(v)=="number" then check(v,right[k],"#"..id.." parameter "..k)
                else assert(v==right[k],"#"..id.." "..v.." vs "..tostring(right[k])) end
            end
        end
        fadeCases=fadeCases+1
    end
    for k=0,120 do
        local t=k/120
        for _,a in ipairs({{0,0},{0,100},{47.5,293},{360,1000}}) do fade(986,t,unpack(a)) end
        for _,a in ipairs({{0,0},{500,0},{319,43},{10000,100}}) do fade(987,t,unpack(a)) end
        for _,n in ipairs({0,1,20,500}) do fade(988,t,n,0) end
        for _,a in ipairs({{0,1},{100,100},{23,48},{100,1}}) do fade(989,t,unpack(a)) end
    end
end
local randomCases=0
do
    -- Feed the same stream to both functions without seeding the process.
    local function threshold(set,limit,roll,idx)
        local calls=0
        local r=setmetatable({random=function(n)
            assert(n==100 and calls<2)
            calls=calls+1
            return calls==1 and roll or 101-roll
        end},{__index=math})
        local function point(k)
            if k=="index" then return idx end
            if k=="num" then return 4 end
            if k=="param" then
                if set==old then return limit end
                return 16,12,limit
            end
            return ({[0]=20,350,-59,80})[k]
        end
        local env=setmetatable({obj={getpoint=point},math=r},{__index=_G})
        return setfenv(set[599],env)(),calls
    end
    for _,limit in ipairs({0,1,20,50,100}) do
        for roll=1,100 do
            for _,idx in ipairs({0,.8,1.2,2.99}) do
                local a,ra=threshold(old,limit,roll,idx)
                local b,rb=threshold(new,limit,roll,idx)
                check(a,b,"#599 threshold")
                assert(ra==rb and ra==(roll>=limit and 1 or 2),"#599 stream")
                randomCases=randomCases+1
            end
        end
    end
end
local opt={km_type=3,sp_oblique=1,sp_layout=0,sp_cut=0,sp_width=0,sp_cols=2,km_prog=0,sp_fade=0,sp_alt=1,sp_dist=20,km_tile_y=0}
local slices=apply(new,81,0,opt)
check(slices.tris[1][2],-50,"alternate slice 1")
check(slices.tris[7][2],-10,"alternate slice 2")
opt.sp_ref=-3
local reversed=apply(new,80,0,opt)
local d=math.sqrt((125-reversed.x-reversed.ox)^2+(125-reversed.y-reversed.oy)^2)/360
check(reversed.tris[1][2],-30-20*math.max(0,1-d),"slice layer")
opt.sp_ref=0
opt.sp_rand_z,opt.km_tile_z=1,400
slices=apply(new,80,0,opt)
assert(slices.tris[1][3]~=slices.tris[7][3])
opt.sp_fade,opt.km_prog,opt.sp_span=1,50,0
assert(#apply(new,80,0,opt).tris==12)
local b=apply(new,796,0,{cb_points={100,0,0,-8,-100,0},cb_repeat=2,cb_slope=30,cb_data_only=0})
local c=apply(new,797,0,{cb_values="0 8 0",cb_repeat=2,cb_slope=30,cb_data_only=0})
do
    local function profile(id,n,ramp,repeats,offset,smooth)
        local points,lines={},{}
        for j=1,n do
            points[2*j-1],points[2*j]=(j*3)%5,(j*7)%11
            lines[j]=string.format("%09.4f",j%37-.25)
        end
        local source
        local function original(o,e)
            source=e
            local i=0
            e.io={input=function(path) return path end,read=function() i=i+1; return lines[i] end}
        end
        local function current(o,e)
            local bytes="\239\187\191"..table.concat(lines,"\r\n")
            local pos=1
            e.io={open=function()
                return {read=function(_,limit)
                    if pos>#bytes then return nil end
                    local result=bytes:sub(pos,pos+limit-1)
                    pos=pos+#result
                    return result
                end,close=function() o.closed=true end}
            end}
        end
        apply(old,id,0,{track0=offset,track1=repeats,track2=ramp,track3=n,check0=smooth,
            T_POS=id==796 and {unpack(points)} or {},file="mock.txt",fixture=original})
        local result=apply(new,id,0,{cb_base=offset,cb_points=points,cb_repeat=repeats,
            cb_path="mock.txt",cb_n=n,cb_slope=ramp,cb_smooth=smooth and 1 or 0,cb_prog=83,cb_data_only=1,fixture=current})
        assert(id==796 or result.closed)
        assert(result.constants==nil and _G.T_line_data_fl==source.T_line_data_fl)
        assert(#_G.T_line_data==n*repeats)
        for j,v in ipairs(source.T_line_data) do check(v,_G.T_line_data[j],"#"..id.." shape "..j) end
    end
    for _,id in ipairs({796,797}) do
        for _,n in ipairs({2,5,16}) do for _,r in ipairs({1,5,50}) do
            for _,s in ipairs({-100,-30,0,87,100}) do
                profile(id,n,s,r,15,s>0)
            end
        end end
    end
    profile(797,6144,38,1,37,true)
    for _,mode in ipairs({"missing","denied","read-error"}) do
        local fallback=apply(new,797,0,{cb_data_only=1,cb_path="mock.txt",cb_values="2,4;2",cb_base=30,
            fixture=function(o,e)
                if mode=="missing" then e.io=false return end
                e.io={open=function()
                    if mode=="denied" then return nil end
                    return {read=function() error("input error") end,close=function() o.closed=true end}
                end}
            end})
        assert((mode~="read-error" or fallback.closed) and #_G.T_line_data==3)
        assert(_G.T_line_data[1]==.3 and _G.T_line_data[2]==1 and not fallback.constants)
    end
end
assert(#b.constants==272)
for i=1,272 do check(b.constants[i],c.constants[i],"profile "..i) end
check(b.constants[17],.3,"base")
check(b.constants[21],1,"peak")
_G._AUL2_BUS={stroke_tip={latest={scene_id=0,frame=3,x=70,y=90}}}
local a=apply(new,788,3,{})
check(a.ox,35+70-a.x,"tip")
a=apply(new,788,4,{})
check(a.ox,35,"stale tip")
do
    for _,dur in ipairs({-1.5,0,1.5}) do for _,ease in ipairs({false,true}) do
        for i=0,4 do for _,f in ipairs({0,10,29,45,106,120}) do
            local function glyph(o,e)
                o.index,o.num=i,5
                if not e.ga_mode then
                    e.require=function() end
                    e.rikky_module={getinfo=function() return o.index,o.num,1 end}
                end
            end
            local a=apply(old,211,f,{track0=dur,track1=3,track2=73,check0=ease,fixture=glyph})
            local b=apply(new,211,f,{ga_basis=0,ga_spin_time=dur,ga_spin=3,ga_light=73,ga_ease=ease and 1 or 0,fixture=glyph})
            for k in ("rx ry rz ox oy zoom"):gmatch("%w+") do check(a[k],b[k],"#211 "..k) end
            if a.last_effect then check(a.last_effect[3],b.last_effect[3],"#211 light") end
        end end
    end end
    for _,auto in ipairs({true,false}) do for _,blur in ipairs({-10,0,12}) do
        local speeds={}
        for _,f in ipairs({0,1,2,2,10,29,45,16,17,105,119,120,120}) do
            for i=0,2 do
                local function glyph(o,e)
                    e.SPD=speeds
                    o.index,o.num,o.layer,o.id=i,3,41,auto and 191 or 192
                    o.x,o.y=2*f,-f
                    o.copybuffer=function() return true end
                    o.effect=function(name,...)
                        local args={...}
                        local out={}
                        for j=1,#args,2 do out[args[j]]=args[j+1] end
                        o[name]=out
                    end
                end
                local a=apply(old,35,f,{track0=-20,track1=10,track2=0,track3=0,check0=auto,fixture=glyph,
                    ease={0,0},pos={0,-100,0},poso={0,100,0},rot={},roto={},fd=1,zm=0,bl=blur,ord={0,0},sd={0,0}})
                local b=apply(new,35,f,{tt_prog=-20,tt_delay=10,tt_auto=auto and 1 or 0,tt_fade=1,tt_blur=blur,fixture=glyph})
                for k in ("ox oy oz zoom alpha"):gmatch("%w+") do check(a[k],b[k],"#35 "..k) end
                if a["ぼかし"] then check(a["ぼかし"]["範囲"],b["ぼかし"]["範囲"],"#35 radius") end
                if a["色ずれ"] then
                    local speed=a["色ずれ"]["強さ"]*.01
                    if speed>0 then
                        assert(b["方向ブラー"],"#35 f="..f.." i="..i.." speed="..speed.." shader="..tostring(b.shader))
                        check(a["方向ブラー"]["範囲"],b["方向ブラー"]["範囲"],"#35 directional blur")
                        check(a["色ずれ"]["角度"],b["色ずれ"]["角度"],"#35 angle")
                        check(a["色ずれ"]["ずれ幅"],b["色ずれ"]["ずれ幅"],"#35 shift")
                        check(math.min(speed,1),b.shader=="ps_ta_velocity_mix" and b.constants[1] or 1,"#35 strength")
                    else assert(not b["色ずれ"]) end
                end
            end
        end
    end end
end
do
    local function canvas(index,saving)
        return function(o)
            o.index=index or 1
            o.options={drawtarget="framebuffer",blend="add",gui=not saving}
            o.getinfo=function(k) return k=="saving" and saving or false end
            o.getoption=function(k) return o.options[k] end
            o.setoption=function(k,v,w,h)
                o.options[k]=v
                if w then o.cw,o.ch=w,h end
            end
            o.setfont=function(...) o.font={...} end
            o.load=function(kind,name,c,sz)
                if kind=="figure" then o.figure,o.color,o.size=name,c,sz
                elseif kind=="text" then o.label=name
                elseif kind:find("合成モード") then o.label=kind end
            end
            o.copybuffer=function() return true end
            o.clearbuffer=function() end
            o.fx={}
            o.effect=function(name,k,v) o.fx[name]=v end
            o.drawpoly=function(v,n,...)
                assert(o.options.blend=="alpha_sub")
                if type(v)=="number" then
                    local p={v,n,...}
                    for j=1,12,3 do o.quads[#o.quads+1]={p[j],p[j+1],p[j+2]} end
                else
                    assert(n==4)
                    for _,p in ipairs(v) do o.quads[#o.quads+1]=p end
                end
            end
        end
    end
    local function restored(o)
        assert(o.options.drawtarget=="framebuffer" and o.options.blend=="add","draw state leak")
    end
    for _,x in ipairs({0,.5,2,3.1,10}) do for _,y in ipairs({0,.5,1.3,3,10}) do
        for f=0,120 do
            local a=apply(old,509,f,{track0=x,track1=y,color=0x7f84a3,fixture=canvas()})
            local b=apply(new,"fade",f,{cg_in=x,cg_out=y,cg_main=0x7f84a3,fixture=canvas()})
            local c=apply(new,509,f,{km_fd_in=x,km_fd_out=y,km_fd_col=0x7f84a3,fixture=canvas()})
            assert(a.figure==b.figure and a.color==b.color and a.size==b.size)
            check(a.alpha,b.alpha,"#509 fade object")
            check(a.alpha,c.alpha,"#509 fade animation")
        end
    end end
    for _,angle in ipairs({-360,-79,0,60,123,360}) do for _,pitch in ipairs({10,30,79,800}) do
        for _,dur in ipairs({-2,0,2}) do for _,f in ipairs({0,1,23,55,60,91,119,120}) do
            local a=apply(old,421,f,{track0=43,track1=pitch,track2=angle,track3=dur,check0=dur~=0,fixture=canvas()})
            local b=apply(new,421,f,{bl_open=43,bl_pitch=pitch,bl_angle=angle,bl_time=dur~=0 and 1 or 0,
                bl_strips=1,bl_dur=dur,fixture=canvas()})
            restored(b)
            if #b.quads==0 then
                -- V1 also submits zero-area strips once fully open.
                for j=1,#a.quads,4 do
                    local p,q,r=a.quads[j],a.quads[j+1],a.quads[j+2]
                    check((q[1]-p[1])*(r[2]-p[2])-(r[1]-p[1])*(q[2]-p[2]),0,"#421 degenerate")
                end
            else
                assert(#a.quads==#b.quads)
                for j,p in ipairs(a.quads) do
                    for k=1,3 do check(p[k],b.quads[j][k],"#421 strip") end
                end
            end
        end end
    end end
    for j,mode in ipairs({0,1,6,2,3,4,7,8,9,10,11,12,13,5}) do
        for _,saving in ipairs({false,true}) do for index=0,2 do
            local opt=canvas(index,saving)
            local a=apply(old,70,2,{track0=85,track1=j-1,track2=0,col1=0xd48b3d,enable=0,check0=true,fixture=opt})
            local b=apply(new,70,2,{tc_bld=mode,tc_info=1,tc_cols={0xd48b3d},fixture=opt})
            restored(b)
            assert(a.label==b.label and a.cw==b.cw and a.ch==b.ch and a.color==b.color)
            if index==2 and not saving then
                assert(a.label and #a.draws==3 and #b.draws==4 and a.font[1]==b.font[1])
                for k,v in ipairs(a.calls) do check(v,b.calls[k],"#70 info") end
            else assert(#b.draws==0) end
        end end
    end
    for _,rz in ipairs({-181,-45,0,61,190}) do for _,zoom in ipairs({.12,1,2.31}) do
        for _,value in ipairs({0,5,70,100}) do
            local function glass(o)
                canvas()(o)
                o.rz,o.zoom,o.x,o.y=rz,zoom,-28,73
            end
            local a=apply(old,1083,2,{track0=value,track1=value,track2=value,fixture=glass})
            local b=apply(new,1083,2,{gs_text_mix=value,gs_text_edge=value,gs_size=value,gs_text_canvas=1,fixture=glass})
            restored(b)
            assert(a.cw==b.cw and a.ch==b.ch and #a.draws==4 and #b.draws==4)
            for k,v in ipairs(a.calls) do check(v,b.calls[k],"#1083 glass transform") end
            for _,name in ipairs({"境界ぼかし","ぼかし"}) do check(a.fx[name],b.fx[name],"#1083 radius") end
        end
    end end
end
return string.format("86 original sections plus #988 read, %d scalar comparisons (#51 %d, #80/81 %d, #148/149 %d in %d cases, #485/486 %d in %d cases, #567 %d in %d cases, #568-570 %d in %d cases, #296 %d, TA color %d in #62 %d #63 %d #64 %d #70 %d #72 %d cases, #651-654 %d in %d cases, #868 %d in %d cases, #297 %d vertices in %d cases, orbit %d in #605 %d #606 %d #624 %d cases, #599 %d cases, #986-989 %d cases, #93 %d #781 %d #783 %d #1100 %d cases), peak %.9g",
    count,start80-start51,stop81-start80,stop149-stop81,cycleCases,stop486-stop149,cardCases,stop567-stop486,sectorCases,stop570-stop567,adcCases,meshTests,
    stopColor-stop570,colorCases[62],colorCases[63],colorCases[64],colorCases[70],colorCases[72],
    stopPairs-stopColor,pairCases,stopSettle-stopPairs,settleCases,
    lightTests,lightCases,stopOrbit-stopSettle,orbitCases[605],orbitCases[606],orbitCases[624],randomCases,fadeCases,
    sceneCases[93],sceneCases[781],sceneCases[783],sceneCases[1100],peak)
"""


def main():
    vm = LuaJITVM(find_luajit_dll(None))
    try:
        core = (SCRIPT / "aul2box.lua").read_text("utf8")
        bootstrap = _build_mock_host_lua(SCRIPT) + "\npackage.preload.aul2box=assert(loadstring(" + literal(core) + "))\n"
        print(run(vm, bootstrap + source_pairs() + TESTS, "Motion parity"))
    finally:
        vm.close()


if __name__ == "__main__":
    main()

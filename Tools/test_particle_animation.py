"""Run both generated and legacy animation paths in AviUtl2 LuaJIT, without opening the editor."""
import argparse
import json
from pathlib import Path

import group_particles as groups
import verify_all as v
from test_entrance import check_visibility


def program(original):
    sections = groups.fields(groups.PACK.read_text(encoding="utf8"))
    assert groups.panel(sections)[0] == sections[groups.BODY]
    body, output = sections[groups.BODY], sections[groups.OUT]
    visible = check_visibility(body)
    for mode in range(3):
        for control in ("po_extra", "po_anim", "po_stack"):
            assert (control in visible(p_defer=mode)) == (mode != 1)
    for language in ("Default", "简体中文", "English", "한국어"):
        pack = (groups.ROOT / "Language" / f"{language}.Aul2Box_Pack.aul2").read_text(encoding="utf8")
        for label in ("重ねる動き", "追加アニメファイル", "粒子ごとの式"):
            for name in (groups.BODY, groups.OUT):
                for prefix in ("", "Tips."):
                    assert groups.translations(pack, prefix + name + groups.STEM)[label]
                    if label=="重ねる動き" and prefix:
                        msg=groups.translations(pack,prefix+name+groups.STEM)[label]
                        for directive in ("gravity","frequency","scatterplane","scattertime","tinttime","positional","fxsync","scalevary","alphavary","ringvary","front 1","refine 1","range 2","scatterplane r"):
                            assert directive in msg,(language,name,directive)
    yield v._build_mock_host_lua(groups.ROOT / "Script")
    lib = (groups.ROOT / "Script/aul2box.lua").read_text(encoding="utf8")
    yield f'package.preload.aul2box=assert(loadstring([====[{lib}]====]))'
    for mod_path in sorted((groups.ROOT / "Script/aul2_lib").glob("*.lua")):
        msrc = mod_path.read_text(encoding="utf-8-sig")
        eq = "===="
        while "]" + eq + "]" in msrc:
            eq += "="
        yield f'package.preload["aul2_lib.{mod_path.stem}"]=function(...) return assert(loadstring([{eq}[\n{msrc}\n]{eq}], "@{mod_path.name}"))(...) end'
    for name, code in (("body", body), ("output", output)):
        init = v._parse_header_bindings(code, 0)[0]
        yield f'local {name}_init = assert(loadstring([====[{init}]====]))'
        yield f'local {name} = assert(loadstring([====[{v._bind_host_controls(code)}]====]))'
    if original:
        from legacy_compat import decode, sections as legacy_sections
        src = original.parent / "@particle_ri_ver3.anm"
        if src.is_file():
            data = dict(legacy_sections(src, decode(src)))
            spike = original.parent / "particle_userobj" / "particle_userobj1.txt"
            if spike.is_file():
                yield f'local originalSpike=assert(loadstring([====[{decode(spike)}]====]))'

            for name, section in (("originalMotion","挙動"),("originalScatter","挙動2"),("originalTint","フィルター(単色化専用)"),("originalMesh","メッシュ"),("originalGrid","方向と格子"),("originalVariation","個別微調整"),("originalSource","ﾕｰｻﾞｰｶｽﾀﾑｵﾌﾞｼﾞｪｸﾄ"),("originalRanges","他作ｱﾆﾒｰｼｮﾝ効果ｵﾌﾟｼｮﾝ")):
                yield f'local {name}=assert(loadstring([====[{data[section]}]====]))'
    yield r"""
local B=require("aul2box")
B.core=function() return nil end
local msg={}
debug_print=function(s) msg[#msg+1]=s end
local function close(a,b) assert(math.abs(a-b)<1e-8,tostring(a).." vs "..tostring(b)) end
local function run(t,params,legacy)
    local o=__aul2_make_obj(math.floor(30*t+.5),300,t,10,false)
    if params.fps then o.framerate=params.fps end
    if params.seeded then o.rand=params.seeded end
    o.w,o.h,o.screen_w,o.screen_h=128,128,1280,720
    local env=setmetatable({obj=o},{__index=_G})
    setfenv(body_init,env)()
    if legacy then setfenv(output_init,env)() end
    env.p_defer,env.p_count,env.p_pattern,env.p_prewarm=legacy and 1 or 2,8,0,0
    env.join_at,env.p_speed,env.p_life=0,0,3
    for k,v in pairs(params) do env[k]=v end
    local options={blend="none",billboard=0,culling=0,drawtarget="framebuffer"}
    if params.dispatch then
        o.effect_id,o.index,o.num=991,0,1
        o.effect=function(name,_,id,_,s)
            assert(name=="GfxCore::Dispatch" and id==71 and s=="71")
            params.dispatch.calls=params.dispatch.calls+1
        end
    end
    o.module=function(name)
        if name=="GfxCore_GPU" and params.dispatch then return params.dispatch end
        if name=="GfxCore_GPU" and params.imported then
            return {particle_animation=function(path)
                if params.files then return params.files[path] end
                assert(path==params.po_anim)
                return params.imported
            end}
        end
    end
    if params.source_tracks then
        local gv=o.getvalue
        o.getvalue=function(key,t,...)
            local k=type(key)=="string" and key:match("^track%.po_arg(%d)$")
            if k then
                params.reads=params.reads+1
                return params.source_tracks(tonumber(k),t)
            end
            return gv(key,t,...)
        end
    end
    if params.track_input then
        local gv,info,load=o.getvalue,o.getinfo,o.load
        o.getvalue=function(k,t,...)
            if k=="track.pt_dur" then return t*2 end
            return gv(k,t,...)
        end
        o.getinfo=function(k,...)
            if k=="saving" then return params.saving end
            return info(k,...)
        end
        o.setfont=function() end
        o.load=function(k,n,...)
            if k=="text" then params.rate=n return true end
            return load(k,n,...)
        end
    end
    if params.mask then
        local loading=false
        local getpixel,load,copy=o.getpixel,o.load,o.copybuffer
        o.getpixel=function(x,y,...)
            if not loading then return getpixel(x,y,...) end
            if not x then return 128,128 end
            if params.mask==2 then
                params.reads=params.reads+1
                return 0,x%2==0 and 1 or 0
            end
            return 0,x<64 and 1 or 0
        end
        o.load=function(k,n,...)
            if k=="layer" and n==4 then loading=true return true end
            return load(k,n,...)
        end
        o.copybuffer=function(d,s,...)
            if loading and d=="object" then loading=false params.restored=true end
            return copy(d,s,...)
        end
    end
    local draw_shader=o.pixelshader
    if params.numbered then
        local load,copy=o.load,o.copybuffer
        o.load=function(kind,path,...)
            if kind=="image" then
                params.numbered[path]=true
                return true
            end
            return load(kind,path,...)
        end
        o.copybuffer=function(dst,src,...)
            local slot=dst:match("^cache:aul2_pm_sp_(%d+)$")
            if slot then assert(tonumber(slot)<=16) end
            return copy(dst,src,...)
        end
    end
    o.pixelshader=function(name,dst,src,constants,...)
        if name:match("^ps_pout_source") then
            assert(#constants==24 and constants[1]==params.po_extra-15)
            params.calls=params.calls+1
        end
        return draw_shader(name,dst,src,constants,...)
    end
    o.getoption=function(k) return options[k] end
    o.setoption=function(k,v) options[k]=v end
    local items,draws,vertices={},0,{}
    o.drawpoly=function(v,stride,alpha)
        if params.observePoly then return params.observePoly(v,stride,alpha) end
        if params.trailsOnly and #v[1]~=7 then return end
        for _,pt in ipairs(v) do
            for _,f in ipairs(pt) do vertices[#vertices+1]=string.format("%.12g",f) end
        end
    end
    o.draw=function(...)
        draws=draws+1
        if params.observe then params.observe(o,...) end
    end
    if params.records then
        o.setfont=function() end
        o.load=function(kind,name,...)
            params.records[#params.records+1]={kind,name,...}
            return true
        end
    end
    _G._AUL2_BUS=_G._AUL2_BUS or {}
    _AUL2_BUS.particle_hooks={
        [1]=function(p,c)
            p.x=p.x+9
            p.rz=p.rz+.1
        end,
        [2]=function(p) p.x=-500 error("broken") end,
        [3]=function(p,c) if params.positioner then params.positioner(p) end items[p.id]=p end
    }
    setfenv(body,env)()
    if legacy then setfenv(output,env)() end
    assert(options.drawtarget=="framebuffer" and options.blend=="none" and o.alpha==1)
    assert(_AUL2_BUS.particle_pipe[o.id]==nil)
    return items,draws,table.concat(vertices,",")
end
local function with_hook(s) return {po_stack=(s or "").."\nhook 3"} end
for _,width in ipairs({1,4,8}) do
    local p={join_pm=1,pm_type=6,pm_text="500 "..width,pm_vid="images/part_"..string.rep("0",width)..".png",
        p_count=600,p_life=3,numbered={}}
    run(1,p)
    local size=0
    for name in pairs(p.numbered) do
        local i=assert(tonumber(name:match("part_(%d+)%.png$")))
        assert(name==string.format("images/part_%0"..width.."d.png",i) and i>=1 and i<=500)
        size=size+1
    end
    assert(size==500,"numbered particle sources: "..size)
end
for _,legacy in ipairs({false,true}) do
    local base=run(.875,with_hook(),legacy)
    local function stamps(gap)
        local p={po_extra=24,p_speed=100,p_burst=3,records={}}
        if gap then p.po_stack="stamp 1 "..gap.." 6 1 80 255 500 1" end
        local _,count=run(.875,p,legacy)
        local found=false
        for _,v in ipairs(p.records) do
            if v[1]=="figure" and v[2]==(gap and "四角形" or "円") then found=true end
        end
        assert(found and count>0 and count<=32768)
        return count
    end
    stamps()
    assert(stamps(2)>stamps(11))
    if originalMesh then
        local function mesh(spatial,spacing,reach,count,step)
            local env={obj={track0=100,check0=spatial==1},mcol=255,mdis=spacing,mwide=7}
            setfenv(originalMesh,env)()
            local m=env.pmeshset
            local cfg=with_hook(("stamp 1 %g %g %d %d %d %d 1 1"):format(m[4],m[5],m[1] and 1 or 0,m[6],m[2],reach))
            cfg.p_count=count
            cfg.positioner=function(p) p.x,p.y,p.z=step*(p.id-1),0,300*(p.id-1) end
            local hits=0
            cfg.observe=function(o,x,y,z)
                assert(x>=0 and x<=step*(count-1) and math.abs(x/step*300-z)<1e-7,"stamp extrapolated")
                hits=hits+1
            end
            run(.875,cfg,legacy)
            return hits
        end
        assert(mesh(0,10,50,2,30)==4)
        assert(mesh(1,10,50,2,30)==0)
        assert(mesh(1,10,500,2,30)==32)
        assert(mesh(0,.25,8192,3,3000)==48003)
        -- The original wrapper configures the unavailable native mesh stage.
        -- Compare against a brute-force emission-order oracle for the CPU grid.
        for _,spatial in ipairs({false,true}) do
            local p=with_hook("stamp 1 200 5 "..(spatial and 1 or 0).." 100 255 70 1 1")
            p.p_count,p.p_pattern,p.p_stagger=370,1,0
            p.positioner=function(v)
                local i=(v.id%13==0) and v.id-1 or v.id
                v.x,v.y,v.z=i*41%401-199,i*97%337-193,i*11%103-50
            end
            local drawn={}
            p.observe=function(_,x,y,z) drawn[#drawn+1]={x,y,z} end
            p.observePoly=function() end
            local items=run(.875,p,legacy)
            local n=0
            for i,a in ipairs(items) do
                local links=0
                for j=i+1,#items do
                    local b=items[j]
                    local d=(a.x-b.x)^2+(a.y-b.y)^2+(spatial and (a.z-b.z)^2 or 0)
                    if d>1e-4 and d<=70^2 then
                        for _,v in ipairs({a,b}) do
                            n=n+1
                            close(drawn[n][1],v.x) close(drawn[n][2],v.y) close(drawn[n][3],v.z)
                        end
                        links=links+1
                        if links==(spatial and 8 or 3) then break end
                    end
                end
            end
            assert(#items==370 and n>400 and n==#drawn,"spatial neighbours")
        end
        local env={obj={track0=100,check0=false},mcol=255,mdis=200,mwide=7,msync=1,stom=1,mfade=0,mtime=100,malpha=0}
        setfenv(originalMesh,env)()
        local m=env.pmeshset
        local cfg=with_hook(("stamp 1 %g %g %d %g %d 100 1 1; mesh %d %g %g %d"):format(
            m[4],m[5],m[1] and 1 or 0,m[6],m[2],m[7],m[9],m[10],m[12]))
        cfg.p_count,cfg.p_pattern,cfg.p_burst,cfg.p_stagger=3000,1,5,0
        cfg.positioner=function(p)
            local angle=(p.id%5)*math.pi*.4
            p.x,p.y=math.cos(angle)*15,math.sin(angle)*15
            p.z=math.floor((p.id-1)/5)*1000+(p.id%5)*180
        end
        local triangles,batches,lines=0,0,0
        cfg.observe=function() lines=lines+1 end
        cfg.observePoly=function(v,stride)
            if stride~=3 then return end
            assert(#v<=12288 and #v%3==0)
            batches=batches+1
            for i=1,#v,3 do
                for j=i,i+2 do
                    assert(math.floor(v[j][3]/1000)==math.floor(triangles/10),"mixed emission batches")
                    close(v[j][4],0) close(v[j][5],0) close(v[j][6],1) close(v[j][7],1)
                end
                triangles=triangles+1
            end
        end
        run(.875,cfg,legacy)
        assert(triangles==6000 and batches==2 and lines==12000,("mesh %d/%d/%d"):format(triangles,batches,lines))
        print(("Rikky mesh: 600 batches of 5 particles, %d faces / %d calls, %d stamp endpoints"):format(triangles,batches,lines))

    end
    for mode=25,28 do
        local spin=0
        local cfg={po_extra=mode,records={},observe=function(o) spin=spin+math.abs(o.rz) end}
        local _,count=run(.875,cfg,legacy)
        assert(count==#base*(mode==28 and 2 or 1),"preset "..mode..": "..count)
        if mode==25 then assert(cfg.records[#cfg.records][1]=="figure") end
        if mode==26 then assert(cfg.records[#cfg.records][1]=="text") end
        if mode==27 then assert(spin>0) end
    end
    local seen_rows=0
    assert(B.register_particle("source",31,function(o,c)
        assert(c.track1==15 and c.track2==0 and c.track3==90)
        assert(c.values[1]==0 and c.values[2]==5 and c.colors[1]==0xffffff)
        assert(c.figures[1]==3 and c.figures[2]==0 and c.checks[1]==false and c.checks[2])
        seen_rows=seen_rows+1
    end))
    assert(B.register_particle("effect",31,function(o,c)
        assert(c.params[3]==7 and c.slot==1)
        c.draw(-10,4)
        c.draw(10,4)
        c.replace=true
    end))
    assert(B.register_particle("effect",32,function(o,c)
        assert(c.params[3]==-2 and c.slot==2)
        seen_rows=seen_rows+1
    end))
    local _,copies=run(.875,{po_stack=[[
source 31; effect 31; effect 32; range 1 3 7 7; range 2 3 -2 -2
src1=15; src2=22; src3=90; arg1=7; arg2=5; color1=50; figure1=3; figure2=2; flag1=1; flag2=1
uses 1 0 1 0 1 1 1 1 1 1 1 0 1 1 0 0 1
]]},legacy)
    assert(copies==#base*2 and seen_rows==copies,"callback slots/argument masks")
    B.register_particle("source",31,nil)
    B.register_particle("effect",31,nil)
    B.register_particle("effect",32,nil)
    local packed=0
    assert(B.register_particle("source",32,function(t,t0,life,pi,pj,seed,...)
        close(t+t0,.875)
        assert(life==3 and pi>=0 and pj>=0 and pj<2 and seed>=0)
        local v={...}
        assert(#v==4 and v[1]==37 and v[2]==12 and v[3]=="三角形" and v[4]==1)
        packed=packed+1
    end))
    local _,converted=run(.875,{p_burst=2,po_stack=[[
source 32; positional 1; src2=37; arg3=12; figure1=2; flag2=1
uses 0 1 0 0 0 1 0 0 0 0 0 0 0 1 0 0 1
]]},legacy)
    assert(packed==converted and packed>0,"positional argument order")
    B.register_particle("source",32,nil)
    if originalSource and originalRanges then
        local function tracks(index,time) return 10*index+time*time end
        local ref={obj={framerate=30000/1001,totalframe=300,getvalue=tracks,check0=true,track0=38},
            bju=25,bv=-40,r1={1,6,2,-11,-11},r3={1,3,13,13},r16={2,2,1,9,9},oncode={1,1,1}}
        setfenv(originalVariation,ref)()
        setfenv(originalSource,ref)()
        setfenv(originalRanges,ref)()
        local opts={}
        for _,i in ipairs({2,4,17}) do opts[#opts+1]="range "..table.concat(ref.anmopset[i]," ") end
        local values=with_hook(table.concat(opts,"\n").."\nappend 1 b.anm")
        values.po_anim="a.anm"
        values.imported=true
        values.files={["a.anm"]=[[--dialog:A,local a={25,17};B,local b=0;C,local c=0;D,local d=0;E,local e=0;F,local f={4,5};
obj.ox=f[2]+c
obj.oz=f[1] ]],["b.anm"]=[[--dialog:A,local a=7;B,local b={18,22};
obj.oy=b[1]
]]}
        local actual=run(.875,values,legacy)
        assert(#actual==#base and #actual>0)
        for k,v in pairs(actual) do
            close(v.x,base[k].x-11+13)
            close(v.y,base[k].y+9)
            close(v.z,base[k].z+4)
        end
        local received=0
        B.register_particle("effect",38,function(o,c)
            assert(c.params[6][2]==-11 and c.params[4]==-1e-6)
            if legacy then close(c.random[1],4); close(c.random[16],22) end
            received=received+1
        end)
        local mixed={po_stack="effect 38"}
        if legacy then
            mixed.po_ranges={{4,4},{1,4,-1e-6,-1e-6},[15]=ref.anmopset[2],[16]={22,22}}
        else
            mixed.po_stack=mixed.po_stack.."\n"..opts[1].."\nrange 1 4 -1e-6 -1e-6"
        end
        local _,calls=run(.875,mixed,legacy)
        assert(calls==received and received>0,"legacy callback range")
        B.register_particle("effect",38,nil)
        local seen=0
        for _,relative in ipairs({0,1}) do
            local config={reads=0,fps=ref.obj.framerate,source_tracks=tracks,po_stack="source 38; positional 1; relative "..relative}
            config.po_stack=config.po_stack.."; tune "..ref.pkobetsuset[2].." "..ref.pkobetsuset[3]
            local hits,different=0,false
            B.register_particle("source",38,function(t,t0,life,pi,pj,seed,x,y,z)
                assert(life>=2.25 and life<=3.75)
                if life~=3 then different=true end
                local f=math.floor((relative==1 and t/life*300 or .875*config.fps)+.5)
                assert(x==ref.userobj_track1[f] and y==ref.userobj_track2[f] and z==ref.userobj_track3[f])
                hits=hits+1
            end)
            local _,draws=run(.875,config,legacy)
            B.register_particle("source",38,nil)
            assert(different and hits>1 and hits==draws,"original track samples "..hits.." / "..draws)
            if relative==0 then assert(config.reads==3) end
            seen=seen+hits*3
        end
        print("Rikky source samples: "..seen..", nested ranges in two stages ("..tostring(legacy)..")")
    end
    if originalMotion and originalScatter and originalVariation and originalTint then
        -- Execute the V1 parameter exporters and use their tuples as inputs.
        -- The integration oracle is based on manuals 01/03/09/13. It does
        -- not depend on the 32-bit particle_set3 native module.
        local env={obj={track0=50,track1=20,track2=10,track3=4,check0=true},
            apart=101,yuras=180,yurah={36,-20,0,0},yurab={0,25}}
        setfenv(originalMotion,env)()
        local a=env.pactset
        assert(a[6] and a[5]==101)
        local function invoke(cmd,time,opts)
            opts=opts or {}
            opts.po_stack="gravity 0 0 0; "..cmd.."; hook 3"
            opts.p_stagger=0
            opts.p_pattern=opts.p_pattern or 1
            opts.p_spread=0
            opts.p_dir=0
            opts.pj_spd=0
            return run(time,opts,legacy)
        end
        local raw=invoke("sway 0 0 0 0",.5)
        local function wave(speed,width)
            return invoke(("sway %s %s %s %s %s %s %s"):format(
                a[8][1],a[8][2],a[8][3],a[7],a[8][4],speed,width),.5)
        end
        local a1,a2=wave(unpack(a[9])),wave(0,-9)
        local a3,a4=wave(50,0),wave(-90,0)
        for i,v in ipairs(a1) do
            close(v.x,a2[i].x)
            close(v.z,raw[i].z)
            close(a3[i].x,a4[i].x)
            assert(math.abs(v.x-raw[i].x-36)<=9 and math.abs(v.y-raw[i].y+20)<=5)
        end
        assert(#a1==8)
        env={obj={track0=20,track1=0,track2=0},gridx=10,gridy=45,gridz=60,polar=1,griinf=0}
        setfenv(originalGrid,env)()
        local g=env.pzgridset
        local pts=invoke(("launchz %g %g %g; grid %g %g %g %d"):format(g[1],g[2],g[3],g[5],g[6],g[7],g[4]),1,{p_speed=100})
        for i,v in ipairs(pts) do
            close(v.x,100*math.sin(math.pi/3))
            close(v.y,0)
            close(v.z,50)
        end
        env={obj={track0=319,track1=0,track2=0,track3=0,check0=true},
            syncrot=1,btime={0,0},clear={0,0},bslink=1,bstime=173,bsk=0,eqdeg=1,buvel=200}
        setfenv(originalScatter,env)()
        local d=env.pbehaset
        local spec=("scatter %g %g %g %g %g %g; scattertime %d %d %g %g %d %d %d %g %d"):format(
            d[1]*1000,d[2],d[3],d[6]*1000,d[9],d[13],d[17],d[18],d[8][1],d[8][2],d[4] and 1 or 0,
            d[16][1],d[16][2],d[19],d[5])
        for _,t in ipairs({.318,.319,.320,.44,.492,.493,.875,1.344}) do
            local p=invoke(spec,t,{p_speed=100,p_burst=4})
            assert(#p==8)
            for _,v in ipairs(p) do
                close(v.x,100*math.min(.319,t)+200*math.max(0,math.min(.173,t-.319)))
                close(v.vx,t<.319 and 100 or (t<.492 and 200 or 0))
            end
        end
        env={obj={track0=250,track1=0,track2=0,track3=0,check0=true},buvel="25%",buac="25%",plat="90"}
        setfenv(originalScatter,env)()
        local scatter=env.pbehaset
        local function varied(speed,accel,t)
            return invoke("scatter 250 0 0 0 0 "..speed.." "..accel,t,{p_speed=90,p_accel=40})
        end
        local v1=varied(scatter[13],scatter[14],.5)
        local v2=varied("-25%","-10%",.5)
        local v3=varied("-","-",.5)
        for i,v in ipairs(v1) do
            close(v.vx,v2[i].vx)
            close(v.x,v2[i].x)
            close(v3[i].vx,110)
            assert(v.vx>=82.5 and v.vx<=137.5 and v.vx~=v3[i].vx)
        end
        assert(#v1==8)
        local disabled=invoke("scatter 0 90 60 0 1 320",.875,{p_speed=100})
        close(disabled[1].x,87.5)
        local plane=invoke("scatter 250 180 0 0 1 100; scatterplane 0 90",.5,{p_speed=100,p_burst=3})
        close(plane[1].x,25) close(plane[1].z,-25)
        close(plane[2].x,50) close(plane[2].z,0)
        close(plane[3].x,25) close(plane[3].z,25)
        local scalar=invoke("scatter 250 180 0 0 1 100; scatterplane "..scatter[11],.5,{p_speed=100,p_burst=3})
        local random=invoke("scatter 250 180 0 0 1 100; scatterplane r",.5,{p_speed=100,p_burst=3})
        local flags=invoke("scatter 250 180 0 0 1 100; scatterplane 0 0 1 1",.5,{p_speed=100,p_burst=3})
        for i,v in ipairs(plane) do
            close(v.z,scalar[i].z)
            close(random[i].x,flags[i].x)
            close(random[i].z,flags[i].z)
        end
        local function batch(j)
            return invoke("scatter 400 0 0 0 0 200; scattertime 1 130 "..j.." 0 1 0 0 0 1",1,
                {p_speed=100,p_burst=4})
        end
        local q,r=batch(25),batch(-100)
        for i,v in ipairs(q) do
            close(v.x,r[i].x)
            close(v.x,q[math.floor((i-1)/4)*4+1].x)
            assert(v.x>=56 and v.x<=76)
        end
        env={obj={track0=1,track1=1,track2=1,track3=1,check0=false},bfr=25,bfc={0,0,0,0},
            stime=200,ttime=300,sttime=150,latime=800}
        setfenv(originalVariation,env)()
        setfenv(originalTint,env)()
        local c,variation=env.pcolset,env.pkobetsuset
        env={bal={10,20},bzo={10,20},bfa={25,50}}
        setfenv(originalVariation,env)()
        local tuple=env.pkobetsuset
        local va=invoke("scalevary "..table.concat(tuple[7]," ").."; alphavary "..table.concat(tuple[6]," "),1.5)
        local vb=invoke("scalevary -10 -5; alphavary -10 -3",1.5)
        local shared=invoke("scalevary 10",1.5)
        local sharedStart=invoke("scalevary 10",.5)
        local same=invoke("scalevary 10 10",1.5)
        local baseline=invoke("scalevary 0",1.5)
        for i,v in ipairs(va) do
            close(v.sc,vb[i].sc)
            close(v.a,vb[i].a)
            close(shared[i].sc/baseline[i].sc,sharedStart[i].sc/raw[i].sc)
            assert(math.abs(shared[i].sc-same[i].sc)>1e-8)
        end
        assert(#va==8)
        if not legacy then
            local function rings(args)
                local n=0
                invoke("ringvary "..args,1.5,{join_sat=1,sat_mode=2,sat_cnt=8,positioner=function(p)n=n+1 end})
                return n
            end
            assert(rings(table.concat(tuple[10]," "))==rings("-2 -1") and rings("-2 -1")>8)
        end
        local function pulse(t,width)
            return invoke("frequency 20 "..width,t,{p_pattern=0,p_burst=3,p_count=200,p_life=4})
        end
        local clock=pulse(1.125,0)
        assert(#clock==9)
        for i,v in ipairs(clock) do close(v.age,1.125-math.floor((i-1)/3)*.5) end
        local first=pulse(2.875,variation[1])
        local late=pulse(621.3,-5)
        local again=pulse(2.875,-5)
        assert(#first==#again and #first>9)
        for i,v in ipairs(first) do
            close(v.age,again[i].age)
            if i>3 then
                local period=first[i-3].age-v.age
                assert(period>=10/25 and period<=10/15)
            end
        end
        local count=0
        for i,v in pairs(late) do assert(i>3000 and v.age>=0 and v.age<=4) count=count+1 end
        assert(count>12)
        if not legacy then
            local command=("tinttime %g %g %g %g %s"):format(c[7],c[8],c[9],c[10],table.concat(variation[11]," "))
            for _,pair in ipairs({{.1,1},{.35,3},{.5,6},{.6,6},{.8,3},{1,3}}) do
                local row=invoke(command,pair[1],{join_ca=1,ca_mode=1})
                assert(row[1].b==pair[2],"tint bucket "..row[1].b)
            end
        end
        print("Rikky: original motion/grid/timing controls, 64 split-step positions and speeds, "..count.." late particles")
    end
    if originalSpike then
        local checked=0
        for _,sync in ipairs({0,1}) do
            for _,t in ipairs({.25,.875,1.75}) do
                local function random(a,b,seed,index)
                    return a+(seed*13+index*17)%(b-a+1)
                end
                local cfg=with_hook("source 1; positional 1; src1=180; src2=85; src3=11; arg1=4; color1=65280; flag1="..sync)
                cfg.seeded,cfg.p_count,cfg.p_pattern,cfg.p_stagger=random,1,1,0
                local seed
                cfg.seeded=function(a,b,k,j) seed=k return random(a,b,k,j) end
                local actual
                cfg.positioner=function(p) p.a=.375 end
                cfg.observePoly=function(v,n,a) assert(n==3 and a==1) actual=v end
                cfg.records={}
                local items=run(t,cfg,legacy)
                local p=items[1]
                assert(actual and seed,"missing positional spikes")
                local o={rand=random,load=function() end,draw=function() end,setoption=function() end}
                local total=0
                o.drawpoly=function(...)
                    local xyz={...}
                    for i=4,12,3 do
                        local x,y=xyz[i]*p.sc,xyz[i+1]*p.sc
                        local tx,ty,tz=-2*p.qz*y,2*p.qz*x,2*(p.qx*y-p.qy*x)
                        total=total+1
                        local v=actual[total]
                        close(v[1],p.x+x+p.qw*tx+p.qy*tz-p.qz*ty)
                        close(v[2],p.y+y+p.qw*ty+p.qz*tx-p.qx*tz)
                        close(v[3],p.z+p.qw*tz+p.qx*ty-p.qy*tx)
                        close(v[4],0) close(v[5],1) close(v[6],0) close(v[7],.375)
                    end
                end
                local env=setmetatable({obj=o},{__index=_G})
                setfenv(originalSpike,env)()
                env.particle_obj(t,0,3,0,0,seed,180,85,11,4,65280,sync)
                assert(#actual==total and total>=33)
                local disk=cfg.records[#cfg.records]
                assert(disk[2]=="円" and disk[3]==65280 and disk[4]==54)
                for _,status in ipairs({1,2}) do
                    local packed,returned
                    cfg.dispatch={calls=0,
                        prepare_quads=function(...)
                            if (...)~=11 then return nil end -- center disk uses the ordinary draw path
                            packed={...}
                            return 71
                        end,
                        dispatch_status=function(id) assert(id==71) return status end}
                    cfg.observePoly=function(v,n,a)
                        assert(n==3 and a==1 and not returned)
                        returned=v
                    end
                    run(t,cfg,legacy)
                    assert(packed and cfg.dispatch.calls==1,"no dispatch "..tostring(packed).." "..cfg.dispatch.calls.." "..tostring(returned))
                    local mode,data,w,h,nx,owner,flags=unpack(packed)
                    assert(mode==11 and w==128 and h==128 and nx==0 and owner==0 and flags==0,table.concat({mode,w,h,nx,owner,flags},","))
                    assert(#data==7*total and (status==1)==(not returned))
                    for i,v in ipairs(actual) do
                        for j,x in ipairs(v) do
                            close(data[(i-1)*7+j],x)
                            if returned then close(returned[i][j],x) end
                        end
                    end
                end
                checked=checked+total
            end
        end
        print("Original source 1: "..checked.." transformed vertices")
    end
    do
        local reference={}
        for turn,direction in ipairs({-1,1,0,0}) do
            local received,seen,last=0,{},math.huge
            assert(B.register_particle("effect",41,function(o,c)
                assert(c.particle_id==c.index+1 and c.batch==math.floor(c.index/4))
                assert(not seen[c.particle_id] and c.particle_id*direction<=last,"depth or duplicate")
                if direction==0 then assert(c.particle_id==(turn==4 and 24-received or received+1),"unstable ties") end
                seen[c.particle_id],last=true,c.particle_id*direction
                assert(c.random[1]==4*c.batch and c.id==c.batch+1,"unstable random source")
                local actual={c.params[4][2],c.params[5],c.random[1],c.random[16] or 0}
                if reference[c.id] then
                    for i,v in ipairs(actual) do close(v,reference[c.id][i]) end
                else reference[c.id]=actual end
                received=received+1
            end))
            local cfg=with_hook("effect 41; fxsync 1; random1=index; range 1 4 2 -50 50; range 1 5 5 45")
            if turn==4 then cfg.po_stack=cfg.po_stack.."; front 1" end
            cfg.positioner=function(p) p.z=p.id*direction end
            cfg.p_count,cfg.p_burst,cfg.p_pattern,cfg.p_stagger=24,4,1,0
            if legacy then cfg.po_ranges={[16]={-25,17}} end
            run(.875,cfg,legacy)
            assert(received==24 and #reference==6,"random callback "..received)
            B.register_particle("effect",41,nil)
        end
    end
    local function traced(refine)
        local p=with_hook("refine "..refine.."; obj.ox=40; obj.oy=80; obj.zoom=.7")
        p.join_tl,p.join_co,p.tl_tr,p.co_fy,p.p_speed=1,1,1,10,18
        local _,_,v=run(.875,p,legacy)
        return v
    end
    if not legacy then
        assert(traced(1)~=traced(0),"trail sample transforms")
        local function staged(skip,x,y)
            local p=with_hook("refine 1; "..skip.."\nappend 1 second.anm")
            p.po_anim,p.imported="first.anm",true
            p.files={["first.anm"]="obj.ox="..x,["second.anm"]="obj.oy="..y}
            p.join_tl,p.tl_tr,p.p_speed,p.trailsOnly=1,1,18,true
            local items,_,v=run(.875,p,legacy)
            return v,items
        end
        local A,shown=staged("range 2",40,80)
        local B,full=staged("",40,80)
        local reference=staged("",40,0)
        assert(A~=B and A==reference)
        for k,v in pairs(shown) do close(v.y,full[k].y) end
    end
    -- Out-of-order calls must not change interval choices or drift endpoints.
    for mode=5,15 do
        local p=with_hook()
        p.po_extra,p.p_speed=mode,120
        if mode==12 then
            p.p_burst,p.join_tl,p.tl_tr,p.g_line_on,p.g_face_on=4,1,0,1,1
        end
        local _,_,a=run(.875,p,legacy)
        run(.65,p,legacy)
        local _,_,b=run(.875,p,legacy)
        assert(a==b and #a>10,mode)
    end
    local function compare(s,i)
        local a=run(.875,with_hook(s),legacy)
        return a[i].x-base[i].x,a[i].y-base[i].y,a[i].z-base[i].z
    end
    local low=compare("emitspread 100 20 5 4 0",1)
    local high=compare("emitspread 100 20 5 4 0",5)
    close(compare("emitspread 100 20 5 4 0",2),low*.75+high*.25)
    close(compare("emitspread 100 20 5 4 101",2),low*.84375+high*.15625)
    local x,y,z=compare("sway 25 -10 7 180",2)
    close(x,25*math.sin(math.pi*base[2].age))
    close(y,-10*math.sin(math.pi*base[2].age))
    close(z,7*math.sin(math.pi*base[2].age))
    local cfg=with_hook("launchz 90 0 0")
    cfg.p_speed=120
    local pts=run(.875,cfg,legacy)
    for i,v in pairs(pts) do
        close(v.x,base[i].x)
        close(v.y,base[i].y)
        assert(v.z>base[i].z)
    end
    assert(select(3,compare("launchz 0 0 -200",1))<0)
    local a=run(.875,with_hook("grid 10 20 45"),legacy)
    for _,p in pairs(a) do close(p.x%10,0) close(p.y%20,0) close(p.z%45,0) end
    local a=run(.875,with_hook("active 0 0.5 2 4"),legacy)
    -- Activity freezes movement, but opacity and lifetime keep advancing.
    close(a[1].age,.875)
    close(a[1].a,base[1].a)
    local at_half=run(.5,with_hook(),legacy)
    close(a[1].x,at_half[1].x)
    close(a[1].y,at_half[1].y)
    local q=run(.875,with_hook("active 0 .5;activity 1 0 0"),legacy)
    close(q[2].y,at_half[1].y)
    local q=run(.875,with_hook("active 0 .5;activity 0 1 0"),legacy)
    close(q[1].y,base[1].y)
    for inv=0,1 do
        local cfg=with_hook("maskgrid 4 16 16 "..inv)
        cfg.mask=true
        local pts=run(.875,cfg,legacy)
        assert(#pts>0 and cfg.restored)
        for _,v in pairs(pts) do
            if inv==1 then assert(v.x>=0) else assert(v.x<0) end
        end
    end
    if originalGrid then
        local env={obj={track0=0,track1=0,track2=0},gridx=1,gridy=1,gridz=0,
            gridrev=1,polar=0,dua=0,griinf=0}
        setfenv(originalGrid,env)()
        local g=env.pzgridset
        local cfg=with_hook(("maskgrid 4 %d %d %d 50 1"):format(g[5],g[6],g[8]))
        cfg.mask,cfg.reads=2,0
        local function check(t)
            local pts=run(t,cfg,legacy)
            local hits=0
            for id,v in pairs(pts) do
                close(v.x,1+2*((id-1)%64)-64)
                hits=hits+1
            end
            return hits
        end
        local n=check(.875)
        assert(n>0 and cfg.reads<32 and cfg.restored)
        cfg.reads=0
        local late=check(1025.875)
        assert(late>0 and cfg.reads==32768,"wrapped exact mask "..late.." / "..cfg.reads)
        print("Rikky mask 8192 retained, early/late samples "..n.." / "..late)
    end
    local a=run(.875,with_hook("emit 0 .2 .5 .7"),legacy)
    assert(a[1] and not a[4] and a[5] and not a[7])
    local a=run(.875,with_hook("scatter 300 35 50 0 1 350"),legacy)
    assert(math.abs(a[1].x-base[1].x)+math.abs(a[1].z-base[1].z)>1)
    local a=run(.875,with_hook("jump 0 60 0 100 60 50"),legacy)
    assert(a[1].y>base[1].y)
    if not legacy then
        local q=with_hook()
        q.join_pt,q.pt_mode,q.pt_dur,q.track_input=1,5,1.75,true
        local changed=run(.875,q)
        close(changed[1].age,1.75)
        assert(q.rate=="dt 2.000x",tostring(q.rate))
        q.rate,q.saving=nil,true
        run(.875,q)
        assert(q.rate==nil)
    end
    local a=run(.875,with_hook("vary 0 0 0 0 0 0 0 0 0 0 50 55"),legacy)
    assert(a[1].sc~=base[1].sc and a[1].a~=base[1].a)
    local before,after,shared=0,0,{}
    assert(B.register_particle("effect",8,function(o,c)
        if c.age==0 then before=before+1 else after=after+1 end
        local key=c.id
        if shared[key] then close(shared[key],c.random[1]) end
        shared[key]=c.random[1]
    end))
    local done=0
    assert(B.register_particle("effect",9,function(o,c)
        if c.age==1 then done=done+1 end
    end))
    local q=with_hook("effect 8; effect 9; fxsync 1 0; fxlink 1 2; random1=index; scatter 550 60 15; scattertime 1 200")
    q.p_burst=2
    local items=run(.875,q,legacy)
    assert(before>0 and after>0 and done==after and before+after==#items)
    assert(shared[1] and shared[2] and not shared[#items])
    B.register_particle("effect",8,nil)
    B.register_particle("effect",9,nil)
    local opts=with_hook("obj.ox=7+time*100\nobj.rz=180*obj.time\nobj.alpha=1-u\nhook 1\nhook 2")
    local moved=run(.875,opts,legacy)
    assert(#moved>2)
    for i,p in pairs(moved) do
        close(p.x,base[i].x+16+p.age*100)
        close(p.rz,base[i].rz+.1+math.pi*p.age)
        close(p.a,base[i].a*(1-p.age_u))
    end
    assert(moved[1].age~=moved[2].age)
    local seen={}
    assert(B.register_particle("effect",5,function(o,c)
        o.alpha=.6
        seen[c.id]=c.time
    end))
    local count=0
    assert(B.register_particle("effect",6,function(o,c)
        if seen[c.id]==c.time and c.duration==3 and o.alpha==.6 then count=count+1 end
    end))
    local _,draws=run(.875,{po_stack="effect 5\neffect 6"},legacy)
    assert(count==draws and count==#moved)
    B.register_particle("effect",5,nil)
    B.register_particle("effect",6,nil)
    -- The merged body must expose the same callback inputs as legacy output.
    local hits=0
    assert(B.register_particle("source",7,function(o,c)
        close(c.time,.875)
        close(c.track1,c.age*3)
        assert(c.track2==7 and c.track3==9 and c.values[8]==16)
        assert(c.figures[1]==1 and c.figures[2]==2)
        assert(c.checks[1] and not c.checks[2] and c.colors[2]==123)
        assert(c.random[16]>=3 and c.random[16]<=10)
        hits=hits+1
    end))
    local _,n=run(.875,{po_stack=[[
source 7; relative 0
src1=time; src2=7; src3=9; arg8=16
color2=123; flag1=1; flag2=0; figure1=1; figure2=2
random16=rand(3,10,1)
]]},legacy)
    assert(hits==n and n>0, hits.." vs "..n)
    B.register_particle("source",7,nil)
    local function jitter(t)
        local p=with_hook("jitter 0 -4 9; jitter 15 -3 -3; objtrack0=20")
        p.po_anim="vary.txt"
        p.imported="--track0:offset,0,100,42\nobj.ox=objtrack0; obj.oy=objtrack15"
        return run(t,p,legacy)
    end
    local first=jitter(.875)
    jitter(.25)
    local again=jitter(.875)
    assert(#first==#base and #again==#base)
    for k,v in pairs(first) do
        assert(v.x-base[k].x>=16 and v.x-base[k].x<=29)
        close(v.y,base[k].y-3)
        close(v.x,again[k].x)
    end
    assert(first[1].x~=first[2].x)
    for mode=16,20 do
        local cfg={po_extra=mode,calls=0}
        local _,draws=run(.875,cfg,legacy)
        assert(cfg.calls>0 and cfg.calls==draws,mode)
    end
    local q=with_hook("range 1 1 10 20; range 1 2 -5 -5; range 2 1 100 200")
    q.po_anim="range.txt"
    q.imported="--track0:offset,0,100,42\n--track1:offsetY,-100,0,-10\nobj.ox=objtrack0;obj.oy=objtrack1"
    local varied=run(.875,q,legacy)
    for k,v in pairs(varied) do
        assert(v.x-base[k].x>=10 and v.x-base[k].x<=20)
        close(v.y,base[k].y-5)
    end
    local stack=with_hook("range 1 1 6 6; range 2 2 -4 -4\nappend 2 other file.anm2\nappend 2")
    stack.po_anim="one.anm"
    stack.imported=true
    stack.files={
        ["one.anm"]="@a\n--dialog:Pair,local a={1,2};\nobj.ox=a[1]\n@b\n--track0:dx,0,20,3\nobj.ox=obj.ox+objtrack0",
        ["other file.anm2"]="@first\nobj.ox=0\n@second\n--value@a:Pair,{2,9}\nobj.ox=obj.ox*a[1]; obj.oy=a[2]"
    }
    for k,v in pairs(run(.875,stack,legacy)) do
        close(v.x,base[k].x+15)
        close(v.y,base[k].y-4)
    end
    local many=with_hook(("append 1\n"):rep(15))
    many.po_anim="one.anm"
    many.imported="obj.ox=obj.ox+1"
    for k,v in pairs(run(.875,many,legacy)) do close(v.x,base[k].x+16) end
end
local function pose(opts,t) return select(3,run(t or .875,opts)) end
local plain=pose({})
assert(#plain>20)
for _,legacy in ipairs({false,true}) do
    local function grid(opts)
        opts.p_speed=120
        return select(3,run(.875,opts,legacy))
    end
    local dual=grid({po_extra=23})
    assert(dual==grid({po_stack="dual 0 60 20 45\ngrid 12 20 15 1"}))
    assert(dual~=grid({po_extra=5}) and dual~=grid({po_extra=14}))
end
for mode=1,4 do
    local other=pose({po_extra=mode})
    assert(other~=plain)
    for sub=1,18 do
        local combined=pose({po_sub=sub,po_extra=mode})
        assert(#combined>20 and combined~=pose({po_sub=sub}),sub)
    end
end
local args={po_extra=2,po_anim="Examples/Particle-Orbit.txt"}
local seek=pose(args,2.75)
assert(seek~=pose({po_extra=2},2.75),msg[#msg])
for i=0,82 do pose(args,i/30) end
assert(seek==pose(args,2.75))
assert(#msg==0,msg[1])
do
    local file=assert(io.open(args.po_anim,"rb"))
    local src=file:read("*a")
    file:close()
    local saved=io
    io=nil -- Script Control exposes no standard file API.
    for _,legacy in ipairs({false,true}) do
        local path="F:/test/粒子アニメ이션.txt"
        local _,_,external=run(2.75,{po_anim=path,imported=src,po_extra=2},legacy)
        local _,_,inline=run(2.75,{po_stack=src,po_extra=2},legacy)
        assert(external==inline and #msg==0,msg[1])
    end
    io=saved
    assert(seek==pose({po_extra=2,po_anim=args.po_anim,imported=""},2.75))
end
local function imported(src,opts)
    local saved=io.open
    io.open=function() return {read=function() return src end,close=function() end} end
    opts.po_anim=opts.po_anim or "virtual.txt"
    local items,_,verts=run(.875,opts)
    io.open=saved
    return items,verts
end
local base=run(.875,with_hook())
local tracks=imported([=[
@unused
obj.oz=250
@move
--track0:Shift,0,100,20
--track@angle:Angle,-360,360,90
obj.ox = obj.ox + obj.track0
obj.rz = obj.rz + angle
]=],with_hook("section 2"))
for i,p in pairs(tracks) do
    close(p.x,base[i].x+20)
    close(p.z,base[i].z)
    close(p.rz,base[i].rz+math.pi/2)
end
assert(#tracks==#base and #msg==0,msg[1])
for _,bad in ipairs({"obj.oy=8\nobj.draw()", "obj.oy=8\nobj.zoom=0/0", "os.execute('no')",
    "obj.ox=8; io.open('no')", "effect 5", "obj.ox="..string.rep("(",1000).."7",
    "obj.ox="..string.rep("1+",500).."1", "obj.rz="..string.rep("9",33000)}) do
    local _,result=imported(bad,{})
    assert(result==plain,"bad file changed output")
end
-- Identical parser diagnostics are coalesced.
assert(#msg>=4)
local split=with_hook("obj.ox=100*time")
split.join_ps,split.ps_mode,split.ps_cnt=1,0,4
local items=run(2.375,split)
local children=0
for id,p in pairs(items) do
    if id>=32 then
        children=children+1
        assert(p.age<p.duration and p.age>=0)
        close(p.age_u,p.age/p.duration)
    end
end
assert(children>0)
"""
    if original:
        for filename, params, check in (
            ("振り子@標準.txt", "objtrack0=2;objtrack1=30;objtrack2=0",
             "close(p.rz,base[i].rz+math.rad(30)*math.sin(2*p.age*math.pi))"),
            ("反復移動@標準.txt", "objtrack0=20;objtrack1=100;objtrack2=0;objtrack3=0",
             "close(p.y,base[i].y-100*math.sin(2*p.age*math.pi))"),
            ("弾む@標準.txt", "objtrack0=20;objtrack1=150;objtrack2=0;objtrack3=0",
             "close(p.y,base[i].y-150*(1-(2*((p.age/.5)%1)-1)^2))"),
            ("拡大縮小して登場@標準.txt", "objtrack0=.3;objtrack1=300;objcheck0=1",
             "close(p.sc,base[i].sc*(1+2*math.max(0,(.3-p.age)/.3)^2))"),
            ("広がって登場@標準.txt", "objtrack0=.3;objcheck0=0",
             "close(p.aspect or 0,math.max(0,(.3-p.age)/.3)^2)"),
            ("弾んで登場@標準.txt", "objtrack0=2;objtrack1=200;objtrack2=4",
             "close(p.x,base[i].x+math.sqrt(1280^2+720^2)*(2-p.age)/2)"),
            ("起き上がって登場@標準.txt", "objtrack0=.6;objtrack1=0",
             "close(p.rx,base[i].rx-math.pi/2*math.max(0,(.6-p.age)/.6)^2)"),
        ):
            text = (original / filename).read_text(encoding="cp932")
            yield f"""
do
    local data={json.dumps(text,ensure_ascii=False)}
    local items=imported(data,with_hook("{params}"))
    assert(#items==#base,msg[#msg])
    for i,p in pairs(items) do {check} end
    local auto=with_hook()
    auto.po_anim="folder/{filename}"
    items=imported(data,auto)
    assert(#items==#base,msg[#msg])
    if auto.po_anim~="folder/起き上がって登場@標準.txt" then
        for i,p in pairs(items) do {check} end
    end
end
"""
        for filename, fallback in {
            "震える@標準":1, "画面外から登場@標準":5, "ランダム方向から登場@標準":6,
            "何処からともなく登場@標準":12, "砕け散る@標準":14, "リール回転@標準":16,
            "万華鏡@標準":17, "格子マスク":18, "ランダム間隔で落ちながら登場@標準":0,
            "点滅@標準":0, "点滅して登場@標準":0
        }.items():
            text = (original / (filename+".txt")).read_text(encoding="cp932")
            yield f"""
do
    local args={{po_anim="folder/{filename}.txt",imported={json.dumps(text,ensure_ascii=False)}}}
    local changed=false
    for _,t in ipairs({{.125,.333,.875,1.25}}) do
        local actual=pose(args,t)
        if {fallback}~=0 then assert(actual==pose({{po_sub={fallback}}},t),"{filename}") end
        changed=changed or actual~=pose({{}},t)
    end
    assert(changed,"{filename} produced no effect")
end
"""
    yield 'return "Particle animation checks passed"'



if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--original", type=Path, help="Optional Rikky particle_animation directory")
    args = parser.parse_args()
    vm = v.LuaJITVM(v.find_luajit_dll(None))
    try:
        ok, result = vm.run("\n".join(program(args.original)), "particle_animation")
        if not ok:
            raise RuntimeError(result)
        print(result, "including ten original formula wrappers and eight built-in substitutions" if args.original else "")
    finally:
        vm.close()

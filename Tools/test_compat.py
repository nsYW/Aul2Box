"""Offline LuaJIT checks for legacy options. No editor instance is started."""
from pathlib import Path

import verify_all as v

SCRIPT = Path(__file__).resolve().parents[1] / "Script"
PACK = SCRIPT / "[Aul2Box_Pack]"
CASES = {
    "bus": ("Audio.anm2", "音声バス"),
    "audio": ("Ease.tra2", "間引と音連動"),
    "ease": ("Ease.tra2", "解析補間"),
    "spring": ("Ease.tra2", "物理バネ"),
    "bezier": ("Ease.tra2", "ベジェ速度"),
    "particle": ("Particle.anm2", "粒子本体"),
    "output": ("Particle.anm2", "粒子出力"),
    "world": ("PhysicsWorld.obj2", "2D物理場"),
    "body": ("Physics2D.anm2", "2D剛体"),
    "table_grid": ("GFX.obj2", "テーブル罫線"),
    "coords": ("Classic.anm2", "相対座標共有"),
    "cloud": ("@ExEdit_Plus.obj2", "雲"),
    "reel": ("@ExEdit_Plus.scn2", "リール回転(シーン)"),
    "wipe": ("@ExEdit_Plus.scn2", "図形で隠す"),
    "radial": ("@ExEdit_Plus.scn2", "図形で隠す(放射)"),
    "scatter": ("@ExEdit_Plus.obj2", "ランダム小物配置(カメラ制御)"),
    "deform": ("@ExEdit_Plus.anm2", "簡易変形(カメラ制御)"),
    "alpha": ("@ExEdit_Plus.anm2", "ランダム間隔で落ちながら登場"),
    "morph": ("Lens.anm2", "画像モーフ"),
    "warp": ("Lens.anm2", "等角変形"),
    "parallax": ("LayerBus.anm2", "視差配置"),
    "orbit": ("Motion.anm2", "周回と軌道"),
    "reveal": ("Motion.anm2", "定番登場"),
    "split": ("Motion.anm2", "分割登場"),
    "scroll": ("Motion.anm2", "巻物と渦3D"),
    "burst": ("Motion.anm2", "弾幕と追向"),
    "text_fx": ("Text.anm2", "TA定番演出"),
    "variable": ("Utility.anm2", "可変動画"),
    "brush": ("Mask.anm2", "筆跡マスク"),
    "toon": ("Stylize.anm2", "質感トゥーン"),
    "bars": ("Spectrum.obj2", "棒スペクトル"),
    "ring": ("Spectrum.obj2", "円スペクトル"),
    "wave": ("Spectrum.obj2", "波形オシロ"),
    "space": ("Spectrum.obj2", "3D立体波形"),
    "palette": ("Classic.anm2", "減色パレット"),
    "info": ("Classic.obj2", "カメラ材質情報"),
    "camera": ("Camera.cam2", "平行カメラ"),
    "material": ("Light.anm2", "3D材質光"),
    "classic_filter": ("Classic.anm2", "旧画像処理"),
    "polygon": ("@ExEdit_Plus.obj2", "多角形"),
    "quant": ("Color.anm2", "減色と形態"),
}


def program():
    yield v._build_mock_host_lua(SCRIPT)
    lib = (SCRIPT / "aul2box.lua").read_text(encoding="utf-8")
    yield 'package.preload["aul2box"]=assert(loadstring([====[' + lib + ']====]))'
    yield "local routines={}"
    for key, (file, effect) in CASES.items():
        path = SCRIPT / "[ExEdit_Plus]" / file if file.startswith("@") else PACK / ("@Aul2Box_"+file)
        body = dict(v.split_bundle(path.read_text(encoding="utf-8"), path.stem))[effect]
        init, _ = v._parse_header_bindings(body, 0)
        yield f'routines.{key}={{assert(loadstring([====[{init}]====])),assert(loadstring([====[{body}]====]))}}'
    yield r"""
local function run(key,o,options)
    local env = setmetatable({obj=o},{__index=_G})
    _G.obj=o
    local pair=routines[key]
    setfenv(pair[1],env)()
    for k,v in pairs(options or {}) do
        if k:match("^track%d+$") or k:match("^check%d+$") then o[k]=v else env[k]=v end
    end
    return setfenv(pair[2],env)()
end
local function sample()
    local o=__aul2_make_obj(9,120,9/60,2,false)
    o.framerate=60
    return o
end
do
    local function mesh(key,settings)
        local o,verts=sample(),{}
        o.w,o.h,o.screen_w,o.screen_h=320,180,320,180
        o.getpixel=function() return o.w,o.h end
        o.drawpoly=function(v,n)
            assert(n==4 and #v%4==0)
            for _,pt in ipairs(v) do verts[#verts+1]=pt end
        end
        run(key,o,settings)
        return verts
    end
    local function block(settings)
        settings.sp_mode,settings.sp_step,settings.sp_tiles=4,0,8
        return mesh("split",settings)
    end
    local plain=block({sp_dy=0})
    local move=block({})
    local spin=block({sp_dy=0,sp_rz=90})
    local scale=block({sp_dy=0,sp_zoom=0})
    assert(#plain==8*5*4 and #move==#plain)
    assert(plain[2][1]-plain[1][1]==40 and plain[4][2]-plain[1][2]==40)
    assert(move[1][2]<plain[1][2] and move[1][2]==move[2][2])
    assert(spin[1][2]~=spin[2][2] and math.abs(spin[1][1]+spin[3][1]+280)<1e-6)
    assert(scale[2][1]-scale[1][1]<40 and scale[2][2]==scale[1][2])
    assert(plain[#plain-1][4]==1 and plain[#plain-1][5]==1)
    local classic=mesh("reveal",{km_type=3,km_cut=1,km_prog=80})
    assert(#classic==#plain and #mesh("reveal",{km_type=3,km_prog=80})==8*4)
    for _,ang in ipairs({0,45,90,180,270}) do
        local o,allocated,points=sample(),{object=true},0
        o.copybuffer=function(dst,src) assert(allocated[src]); allocated[dst]=true end
        o.pixelshader=function(_,dst,src)
            assert(allocated[dst] and allocated[src],"unsized roll buffer")
        end
        o.drawpoly=function(verts) points=points+#verts end
        run("scroll",o,{sv_ang=ang,sv_bsrc=2,sv_rad=8,sv_prog=75})
        assert(points>0 and allocated["cache:aul2_sv_front"])
    end
    for mode=0,1 do
        local function first(options)
            local o,count,scale,radius=sample(),0
            o.frame,o.time,o.screen_w,o.screen_h=0,0,1280,720
            o.getpixel=function() return 1280,720 end
            o.draw=function(x,y,_,s) count=count+1; scale=s; radius=math.sqrt(x*x+y*y) end
            options.dm_mode=mode
            run("burst",o,options)
            assert(count==32)
            return scale,radius
        end
        local zoom,r=first({})
        assert(zoom>0 and zoom<1 and r>0)
        zoom,r=first({dm_radius=0,dm_size=100})
        assert(zoom==1 and r==0)
    end
    local o=sample()
    o.getvalue=function(k,t) return k=="z" and 50*t or 0 end
    run("burst",o,{dm_mode=3,dm_pitch=1})
    assert(math.abs(o.rx+90)<1e-6)
end
do
    for _,case in ipairs({
        {"bars","_AU2_VIS_BAR","vis_gain",0},
        {"bars","_AU2_VIS_BAR","vis_gain",4},
        {"ring","_AU2_VIS_RING","vis_gain"},
        {"wave","_AU2_VIS_OSC","vis_gain"},
        {"space","_AU2_VIS_3D","v3_gain"},
    }) do
        local key,cache,control,mode=unpack(case)
        local function render(frame,gain,trigger)
            local o=sample()
            o.frame,o.time=frame,frame/60
            o.getaudio=function() return 0 end
            run(key,o,{[control]=gain,bar_mode=mode,m5_trigger=trigger})
            local _,st=next(_G[cache])
            local hist=st.wave_history or st.history
            if hist then assert(#hist==frame-8,"duplicate history: "..key) end
            local values=st.smooth84 or hist[1]
            return table.concat(values,",").."|"..tostring(st.flux_env)
        end
        _G[cache]=nil
        render(9,1,1)
        local ref=render(10,1,1)
        assert(ref~=render(10,4,1),"paused gain: "..key)
        if key=="wave" then assert(ref~=render(10,1,0),"paused trigger") end
        assert(ref==render(10,1,1),"paused replay: "..key)
        local follow=render(11,1,1)
        _G[cache]=nil
        render(9,1,1)
        render(10,1,1)
        assert(follow==render(11,1,1),"paused history: "..key)
    end
end
do
    local function dispatch(options)
        local o, constants, edge = sample()
        o.w,o.h=320,180
        o.pixelshader=function(name,target,src,c,blend,sampler)
            assert(name=="conformal_local_ps" and not constants)
            assert(target=="object" and src=="object" and blend=="copy" and #c==16)
            constants,edge=c,sampler
        end
        run("warp",o,options)
        return constants,edge
    end
    assert(not dispatch({mob_ratio=0}))
    local m,edge=dispatch({mob_re_b=.2,mob_im_c=-.7,mob_ratio=25,center_x=32})
    assert(edge=="clip" and m[3]==0 and m[4]==.6 and m[8]==.2 and m[11]==-.7 and m[12]==.25 and m[13]==1)
    for _,branches in ipairs({-3,0,1,6}) do
        local c,wrap=dispatch({cf_mode=1,droste_strand=branches,cf_edge=1})
        local d=dispatch({cf_mode=1,droste_strand=branches,analytic_aa=0})
        assert(c[3]==1 and c[7]==branches and c[13]==1 and d[13]==0 and wrap=="loop" and c[14]==1)
        for i=1,12 do assert(c[i]==d[i]) end
    end
    local function state(key,options)
        local o=sample()
        o.index,o.num=2,7
        run(key,o,options)
        return o
    end
    assert(state("parallax",{px_depth=400}).zoom~=state("parallax",{px_depth=0}).zoom)
    assert(state("parallax",{px_depth=400,px_auto=1}).zoom==1)
    assert(state("text_fx",{preset=20,auto_dur=.5}).rz~=state("text_fx",{preset=20,auto_dur=2}).rz)
    local forward=state("text_fx",{preset=8})
    assert(forward.ox~=0 and math.abs(forward.ox+state("text_fx",{preset=8,p6_reverse=1}).ox)<1e-7)
    for _,add in ipairs({0,1}) do
        assert(state("text_fx",{ta_cat=2,fl_mode=1,fl_add=add,fl_dx=12}).ox==24)
    end
    local function rotations(range)
        local o,total=sample(),0
        o.draw=function(_,_,_,_,_,_,_,rz) total=total+math.abs(rz) end
        run("orbit",o,{or_mode=2,or_rng=range})
        return total
    end
    assert(rotations(0)==0 and rotations(180)>0)
    local function stroke(guide,progress)
        local o,c=sample()
        o.pixelshader=function(_,_,_,args) c=table.concat(args,",") end
        run("brush",o,{bs_guide=guide,bs_prog=progress})
        return assert(c)
    end
    assert(stroke(1,50)==stroke(0,50) and stroke(1,50)~=stroke(1,90))
    local function playback(speed,curve)
        local o,last=sample()
        o.frame,o.time=1801,1801/60
        o.getvalue=function(k,t) if k=="track.vm_speed" then return curve(t or o.time) end end
        o.load=function(_,_,t) last=t;return 600 end
        run("variable",o,{vm_file="fixture.avi",vm_speed=speed})
        return last
    end
    assert(math.abs(playback(50,function() return 0 end)-1801/120)<1e-6)
    local finish=1801/60
    assert(math.abs(playback(100,function(t) return t/finish*100 end)-finish/2)<1e-6)
    local function ink(color)
        local o,trace=sample(),{}
        o.setfont=function(_,_,_,rgb) trace[#trace+1]=rgb end
        run("toon",o,{tt_mode=3,tt_ink=color})
        return table.concat(trace,";")
    end
    assert(ink(0xff0000)~=ink(0x00ff00))
end
do
    local lib=require("aul2box")
    local buf={10,20,30,40}
    local full,n,sr,view=lib.read_audio_block(function()return 2,48000,buf end,"pcm",2048)
    assert(full and n==2 and sr==48000 and #view==2 and #buf==4 and view[2]==20)
    local _,count,rate,clean=lib.read_audio_block(function()return 64,0/0,{12,0/0,math.huge}end,"pcm",2048)
    assert(count==3 and rate==nil and clean[1]==12 and clean[2]==0 and clean[3]==0)
    assert(not lib.read_audio_block(function()return 0,48000,buf end,"pcm",2048))
    assert(not lib.read_audio_block(function()error("end")end,"spectrum",1024))
    local clip=sample()
    clip.scene_id,clip.effect_id,clip.frame_s,clip.totalframe=421,332,0,4
    local reads=0
    clip.getaudio=function(_,_,kind)
        reads=reads+1
        if kind=="pcm" then return 1,48000,{4096,32767} end
        return 0,48000,{}
    end
    local function publish(f,offset)
        clip.frame=f
        run("bus",clip,{bus_ch=15,sens=1,bus_foff=offset,beat_bpm_sync=0,pub_on=1})
        return _G._AUL2_BUS.audio[15]
    end
    assert(math.abs(publish(0,0).rms-0.4)<1e-6)
    assert(publish(0,0).rms>0 and reads==2)
    local delay=publish(1,-1)
    assert(delay.rms>0 and delay.frame==0 and delay.published_frame==1 and delay.scene_id==421)
    clip.getaudio=function()return 0,48000,{32767}end
    clip.totalframe=1
    assert(publish(1,-1).rms==0)
    assert(publish(0,1).rms==0)
    _G._AUL2_BUS.audio[15]=nil
end
local o=sample()
local p, u
o.getpoint=function(k)
    if k=="num" then return 2 end
    if k=="index" or k=="timecontrol" then return u end
    if k=="param" then return unpack(p) end
    if k=="link" then return 0,1 end
    if k==0 then return 11 elseif k==1 then return 36 end
    return false
end
for frame=0,119 do
    u=frame/120
    for _,n in ipairs({1,2,5,8,10,20,100,4096,5000}) do
        p={0,n,0,0,1,0,0,0,1,0}
        assert(math.abs(run("audio",o)-(11+25*math.floor(u*n)/n))<1e-8)
    end
    p={9,0,1,0,0,1,0,0}
    assert(run("ease",o)==11)
    p={2,1,0,0,2}
    local t=4*math.pi*u
    assert(math.abs(run("spring",o)-(36-25*math.exp(-t)*(1+t)))<1e-8)
end
local native_require=require
local function without_bit(id)
    if id=="bit" then error("BitOp unavailable") end
    return native_require(id)
end
for frame=0,119 do
    u=frame/120
    p={11,12,100,0.8,0,1,0,0}
    local expected=run("ease",o)
    require=without_bit
    local actual=run("ease",o)
    require=native_require
    assert(expected==actual)
end
do
    local track=sample()
    track.getpoint=o.getpoint
    track.scene_id,track.frame_s,track.frame,track.totalframe=992,8,0,2
    local count=0
    track.getaudio=function(_,_,kind)
        count=count+1
        return 1,48000,{0,32767,math.huge}
    end
    p={1,1,0,0,15,0,0,0,1,0}
    assert(run("audio",track)==11 and count==1)
    p[6]=2
    assert(run("audio",track)==11 and count==2)
    local bus=_G._AUL2_BUS.audio
    bus[15]={rms=0.5,spectrum64={0.75},published_frame=8,scene_id=992}
    p[6]=0
    assert(run("audio",track)==23.5 and count==2)
    p[1]=2
    assert(run("audio",track)==29.75)
    track.scene_id=993
    assert(run("audio",track)==11)
    track.scene_id,track.frame=992,1
    assert(run("audio",track)==11)
    p[1],p[8]=1,0.5
    assert(run("audio",track)==17.25)
    track.totalframe=1
    assert(run("audio",track)==11)
    track.frame_s,track.frame=10,0
    assert(run("audio",track)==11)
    bus[15]={rms=0.25}
    assert(run("audio",track)==17.25)
    bus[15]=nil
end
AUDIOBUF={0.2,0.5,mean=0.35}
p={2,0,0,0,1}
assert(run("audio",o)==19.75)
p[2]=9
assert(run("audio",o)==23.5)
Bezier_flow={Interpolation=function()return 42 end}
p={3}
assert(run("bezier",o)==42)
o=sample()
o.layer=4
o.getvalue=function(k) return ({["layer1.zoom"]=200,x=28,["layer1.x"]=8,rz=11,["layer1.rz"]=6})[k] or 0 end
run("coords",o)
assert(DPX[4]==10 and DPRZ[4]==5)
o=sample()
o.alpha=0.85
o.rand=function() return 0 end
run("alpha",o,{classic_alpha=1})
assert(math.abs(o.alpha-math.cos(0.7^2*math.pi*0.5))<1e-8)
for _,legacy in ipairs({0,1}) do
    o=sample()
    local polys,shaders,noise=0,0,0
    o.drawpoly=function() polys=polys+1 end
    o.pixelshader=function() shaders=shaders+1 end
    o.effect=function(k) if k=="ノイズ" then noise=noise+1 end end
    local fx=0
    local deform=sample()
    deform.effect=function() fx=fx+1 end
    deform.drawpoly=function(vertices,mode)
        assert(mode==3 and #vertices==16*16*6)
        assert(vertices[1][1]==-100 and vertices[1][2]==-100)
    end
    run("deform",deform,{classic_corners=1,classic_filter_order=legacy})
    assert(fx==1-legacy)
    run("cloud",o,{classic_cloud=legacy})
    if legacy==1 then assert(polys==3 and noise==3 and shaders==0)
    else assert(polys==1 and noise==0 and shaders==1) end
    o=sample()
    local draws,colors=0,0
    o.ox=7
    o.draw=function(...)
        assert(select("#",...)==(legacy==1 and 3 or 8))
        draws=draws+1
    end
    o.effect=function(k) if k=="単色化" then colors=colors+1 end end
    run("scatter",o,{classic_scatter=legacy,rc=true,track0=3})
    assert(draws==4 and colors==4 and o.ox==(legacy==1 and 7 or 0))
end
-- Dialog fields can contain fractional values even for a count.
local function test_wipes()
    local h=sample()
    local draws,copies,positions=0,0,{}
    local time=0.5
    h.getvalue=function(k) if k=="scenechange" then return time end end
    h.copybuffer=function() copies=copies+1 end
    h.draw=function(x,y)
        if x then
            assert(x==x and y==y)
            draws=draws+1
            positions[draws]=math.sqrt(x*x+y*y)
        end
    end
    run("wipe",h,{num=7.5,classic_tint=1})
    assert(draws==8 and copies==0)
    local diag=math.sqrt(h.screen_w^2+h.screen_h^2)
    for _,span in ipairs({0.01,0.75,2,19.17,37}) do
        h.totaltime=span
        for _,n in ipairs({1,7,100}) do
            for _,rate in ipairs({0,70,100,470}) do
                for _,u0 in ipairs({0,0.01,0.25,0.4999,0.5,0.9,1}) do
                    draws,copies,time=0,0,u0
                    run("radial",h,{num=n,speed=rate,classic_tint=1})
                    local len=math.max(1,n*span)
                    local s=math.max(1,rate*span*0.01)
                    local count,inv=0,1/len
                    for i=0,len do
                        local t=u0*(s+1)-(1-i*inv)*s
                        if t>0 and t<1 then
                            count=count+1
                            assert(math.abs(positions[count]-t*diag)<1e-7)
                        end
                    end
                    assert(draws==count and copies==0)
                end
            end
        end
    end
    h.totaltime=2
    draws,copies,time=0,0,0.5
    run("radial",h,{num=10,speed=100,classic_tint=0})
    assert(draws>0 and copies==draws,"cache once and skip the redundant first restore")
    for _,classic in ipairs({0,1}) do
        for _,u0 in ipairs({0,0.48,0.7,1}) do
            local calls,blur=0,0
            time=u0
            h.draw=function() calls=calls+1 end
            h.effect=function(name,...)
                assert(name=="ぼかし")
                assert(select("#",...)==(classic==1 and 4 or 6))
                blur=blur+1
            end
            run("reel",h,{classic_reel=classic,track0=3})
            assert(calls==(classic==1 and 2 or 3) and blur==1)
        end
    end
end
test_wipes()
o=sample()
run("table_grid",o,{tb_cols=100,tb_rows=100,tb_merge="1,34,1,37"})
local cells=_AUL2_BUS.table_cells.latest
assert(#cells==100 and #cells[100]==100 and cells[1][34].w>cells[1][38].w*3)
local num=0
o.pixelshader=function(name,tgt,src,cb)
    if name=="ps_bidir_mls_morph" then num=cb[3]; assert(#cb==152) end
end
run("morph",o,{im_mode=0,im_n=32,im_lock4=1})
assert(num==36)
o=sample()
run("world",o,{world_id=3,ap_acc=1,ap_ax=5,ap_ay=7,ap_den=1,ap_density=2,
    ap_friction=1,ap_f=0.75,ap_bounce=1,ap_b=0.25,px_scale=100,wall_fric=0.2})
run("body",o,{p2_world_id=3,p2_auto=0,p2_cw=100,p2_ch=200,p2_shape=0})
local world=_AUL2_BUS.phys2d[3]
local _,spec=next(world.specs)
assert(spec and spec.gx==5 and spec.gy==7 and spec.friction==0.75 and spec.restitution==0.25)
assert(math.abs(spec.mass-4)<1e-8 and world.cfg.wall_fric==0.2)
local B=require("aul2box")
local seen,modified=0,0
assert(B.register_particle("source",3,function(_,ctx)
    assert(ctx.time>=0 and ctx.id and ctx.colors[1] and ctx.values[1]==7)
    seen=seen+1
end))
assert(B.register_particle("effect",4,function(_,ctx)
    assert(ctx.random[1]>=3 and ctx.random[1]<=9)
    modified=modified+1
end))
o=sample()
run("particle",o,{p_count=8,p_stagger=0})
run("output",o,{po_custom_id=3,po_effect_id=4,po_args={7},po_ranges={{3,9}}})
assert(seen>0 and modified==seen,"missing particle callbacks")
assert(B.register_particle("source",3,nil))
assert(B.register_particle("effect",4,nil))
assert(not B.register_particle("source",0,function() end))
assert(not B.register_particle("effect",1.5,function() end))
-- Angles in the simulation are radians. AviUtl2 draw() consumes degrees.
local function particle_callbacks()
    local h=sample()
    local drawn,hooks,called=0,0,0
    local opts={blend="none",drawtarget="framebuffer",culling=0,billboard=0}
    local old_get=h.getoption
    h.getoption=function(key) return opts[key] or old_get(key) end
    h.setoption=function(key,v) opts[key]=v end
    h.alpha,h.ox,h.rz=0.8,7,11
    local bad=false
    h.draw=function(x,y,z,sc,a,rx,ry,rz)
        assert(type(x)=="number" and x==x and sc>0 and a>0)
        assert(opts.drawtarget=="tempbuffer" and opts.blend=="none")
        if not bad then
            assert(math.abs(rx-90)<1e-8 and math.abs(ry+45)<1e-8 and math.abs(rz-180)<1e-8,
                "particle rotations must be in degrees")
            assert(h.alpha==0.7 and h.ox==9)
        else
            assert(h.alpha==0.8 and h.ox==7)
        end
        drawn=drawn+1
    end
    _AUL2_BUS.particle_hooks={[11]=function(p)
        hooks=hooks+1
        if bad then p.x=nil; p.rz="invalid"; error("broken hook") end
        p.rx,p.ry,p.rz=math.pi/2,-math.pi/4,math.pi
    end}
    assert(B.register_particle("effect",8,function(host,ctx)
        if host.alpha~=0.8 or host.ox~=7 or ctx.values[1]~=99 then error("leaked state") end
        ctx.values[1]=0
        host.alpha,host.ox=0.7,9
        called=called+1
        if bad then host.setoption("blend","add"); error("broken effect") end
    end))
    for pass=1,2 do
        bad=pass==2
        drawn,hooks,called=0,0,0
        local args={99}
        run("particle",h,{p_count=8,p_stagger=0})
        run("output",h,{po_effect_id=8,po_hook_id=11,po_args=args})
        assert(drawn==8 and hooks==8 and called==8 and args[1]==99)
        assert(h.ox==7 and h.alpha==0.8 and opts.drawtarget=="framebuffer")
    end
    _AUL2_BUS.particle_hooks=nil
    assert(B.register_particle("effect",8,nil))
end
particle_callbacks()
local gpu,writeback=0,0
o=sample()
o.pixelshader=function() gpu=gpu+1 end
o.putpixeldata=function() writeback=writeback+1 end
B.core=function()return {
    kmeans_oklab=function(_,_,_,_,_,apply) assert(apply);return {1,2,3} end,
    palette_quantize=function()error("simulated module failure") end
} end
run("quant",o,{quant_algo=2})
assert(writeback==1 and gpu==0)
run("quant",o,{quant_algo=1})
assert(writeback==1 and gpu==1)
do
    local seen,put=0,0
    local h=sample()
    h.putpixeldata=function() put=put+1 end
    for op=0,9 do
        B.core=function()return {
            classic_filter=function(data,w,h,k,a,b,c,d,e,f,legacy)
                assert(data and w==64 and h==64 and k==(op==9 and 10 or op))
                if op<=3 then assert(legacy==true) end
                if op==4 then assert(a==2 and b and c==40 and d==170) end
                if op==5 then assert(a==6 and b==11 and c==1) end
                if op==8 then assert(a==7 and b==1 and c==1 and d==16) end
                seen=seen+1
                return true
            end
        } end
        run("classic_filter",h,{cv_kind=op,cv_legacy=1,cv_blur=2,cv_lo=40,cv_hi=170,cv_rgb=true,
            cv_sum=1,cv_bw=6,cv_bh=11,cv_window=7,cv_gaussian=true,cv_inverse=1,cv_cut=16})
    end
    assert(seen==10 and put==10)
    local reduced=false
    B.core=function()return {
        classic_filter=function(_,_,_,op,k,lo,hi)
            assert(op==9 and k==32 and lo==15 and hi==200)
            reduced=true
            return true
        end
    } end
    run("quant",h,{quant_algo=2,km_classic=1,quant_levels=48,km_low=15,km_high=200})
    assert(reduced and put==11)
    local seq={}
    B.core=function() return {classic_filter=function(_,_,_,op,k,lo,hi,offset)
        assert(op==9 and k==5)
        seq[#seq+1]=offset
        return true
    end} end
    for _,f in ipairs({0,1,57,1,0}) do
        h.frame=f
        run("quant",h,{quant_algo=2,km_classic=1,quant_levels=5,km_replay=true,km_start=7})
    end
    run("quant",h,{quant_algo=2,km_classic=1,quant_levels=5,km_start=137})
    assert(table.concat(seq,",")=="7,32,1432,32,7,137")
    local called,draws=0,0
    h.drawpoly=function() draws=draws+1 end
    h.pixelshader=function(key,to,src,cb)
        assert(key=="ps_polygon_coverage" and to=="tempbuffer" and #cb==40 and cb[4]==-4 and cb[37]==called)
        called=called+1
        return true
    end
    run("polygon",h,{edge_aa=1,fill=true,track1=4,track2=75})
    assert(called==1 and draws==0)
    run("polygon",h,{edge_fine=true,fill=true,track1=4,track2=75})
    assert(called==2 and draws==0)
    h.alpha=0.5
    h.getvalue=function(k) if k=="alpha" then return 0.5 end end
    run("polygon",h,{edge_scan=1,fill=true,track1=4,track2=75})
    assert(math.abs(h.alpha-128/255)<1e-8)
    assert(called==3 and draws==0)
    h.alpha=0.5
    h.pixelshader=function() error("unsupported") end
    local modes={}
    h.setoption=function(k,v) if k=="blend" then modes[#modes+1]=v end end
    run("polygon",h,{edge_aa=1,fill=true,track1=4,track2=75})
    assert(h.alpha==0.5 and draws>0 and table.concat(modes,",")=="alpha_add,alpha_max,none")
    modes,draws={},0
    h.drawpoly=function(...) assert(select("#",...)==12);draws=draws+1 end
    run("polygon",h,{edge_fine=1,edge_over=1,fill=true,track1=4,track2=75})
    assert(draws==10 and table.concat(modes,",")=="alpha_add,none,none")
end
-- Two object-local clocks on the same scene frame, plus unrelated renders.
local function layer(start,scene,batch,reference)
    local h=sample()
    local info=h.getinfo
    h.originframe,h.frame_s,h.frame,h.scene_id=70,start,70-start,scene
    h.getinfo=function(k)
        if k=="rendering_id" then return batch end
        if k=="reference_frame" then return reference end
        return info(k)
    end
    return h
end
local writer=layer(10,3,12,false)
writer.layer=6
writer.getpixel=function() return 0x112233,1 end
run("palette",writer,{pal_count=1})
run("material",writer)
run("camera",writer)
local function check_reader(h,valid)
    local palette,messages=0,{}
    h.getoption=function() return nil end
    h.load=function(what,txt)
        if what=="text" then messages[#messages+1]=txt end
    end
    h.pixelshader=function() error("No generic shader fallback for missing palettes") end
    B.core=function() return {palette_quantize=function(_,_,_,_,_,_,colors)
        assert(#colors==1 and colors[1]==0x112233)
        palette=palette+1
        return {1,2,3}
    end} end
    run("quant",h,{quant_algo=4})
    assert(palette==(valid and 1 or 0),"wrong palette for this render")
    run("info",h,{ci_mode=0,ci_layer=6,ci_simple=1})
    run("info",h,{ci_mode=1,ci_layer=6,ci_simple=1})
    assert(#messages==(valid and 2 or 0),"wrong material or camera for this render")
    if valid then
        assert(messages[1]:match("^Layer 6") and messages[2]:match("Diffuse"))
        run("quant",h,{quant_algo=4})
        assert(palette==1,"sampled palette must be consumed only once")
    end
end
check_reader(layer(10,4,12,false),false)
check_reader(layer(10,3,13,false),false)
check_reader(layer(10,3,12,true),false)
local stale=layer(10,3,12,false)
stale.originframe=71
check_reader(stale,false)
check_reader(layer(40,3,12,false),true)
writer.originframe=nil
run("palette",writer,{pal_count=1})
run("material",writer)
run("camera",writer)
local reader=layer(40,3,12,false)
reader.originframe=nil
check_reader(reader,true)
return "Classic checks passed, particle callbacks="..seen
"""


if __name__ == "__main__":
    vm = v.LuaJITVM(v.find_luajit_dll(None))
    try:
        ok, message = vm.run("\n".join(program()), "compat")
        if not ok:
            raise RuntimeError(message)
        print(message)
    finally:
        vm.close()

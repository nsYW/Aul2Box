"""Offline LuaJIT checks for legacy options. No editor instance is started."""
from pathlib import Path

import verify_all as v

SCRIPT = Path(__file__).resolve().parents[1] / "Script"
PACK = SCRIPT / "[Aul2Box_Pack]"
CASES = {
    "burn": ("Fracture.anm2","燃焼と溶解"),
    "buffer": ("LayerBus.anm2","共有バッファ"),
    "kinematics": ("LayerBus.anm2","レイヤ連動駆動"),
    "virtualGroup": ("LayerBus.anm2","疑似グループ"),
    "cloth": ("Lens.anm2","風揺れ布"),
    "digital": ("Stylize.anm2","信号グリッチ"),
    "puppet": ("Lens.anm2","パペット"),
    "comp": ("CompKit_ProFX.anm2","CompKit_ProFX"),
    "mpm_live": ("Sim.obj2","連続体MPM"),
    "model": ("Model3D.obj2", "3Dモデル"),
    "primitive": ("Model3D.obj2", "基本3D立体"),
    "gpu_particles": ("ParticleFX_GPU.obj2", "ParticleFX_GPU"),
    "bus": ("Audio.anm2", "音声バス"),
    "tempo_react": ("Audio.anm2", "音リアクト"),
    "tempo_text": ("Text.anm2", "文字アニメーション"),
    "tempo_bars": ("Spectrum.obj2", "音声ビジュアライザー"),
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
    "pieces": ("Motion.anm2", "形状分割"),
    "stretch": ("Stylize.anm2", "引き延ばし"),
    "tunnel": ("Model3D.obj2", "3Dトンネル"),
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
    "gc_line": ("PixelCloud.anm2", "DrawLine"),
    "gc_poly": ("PixelCloud.anm2", "DrawPolygon"),
    "gc_main": ("PixelCloud.anm2", "Draw(Mein)"),
    "gc_pixel": ("PixelCloud.anm2", "画素3D展開"),
    "gc_palette": ("PixelCloud.anm2", "色取得"),
    "dot_morph": ("PixelCloud.anm2", "点群変形"),
    "gc_legacy_mesh": ("PixelCloud.anm2", "3D点群"),
    "sq_media": ("Layout3D.anm2", "連番配列"),
    "mix_dither": ("Color.anm2", "ディザ二値"),
    "mix_frame": ("GFX.obj2", "装飾枠線"),
    "mix_clock": ("GFX.obj2", "時計と図表"),
    "mix_shape": ("GFX.obj2", "造形図形"),
    "mix_ui": ("GFX.obj2", "編集画面UI"),
    "mix_drawing": ("GFX.obj2", "動的図形"),
    "mix_shatter": ("Fracture.anm2", "破片と崩壊"),
    "mix_model": ("Model3D.obj2", "立体モデル"),
    "mix_mask": ("Mask.anm2", "マスクと切り抜き"),
    "mix_path": ("Spline.obj2", "パスと曲線"),
    "mix_card": ("Motion.anm2", "カード折紙"),
    "mix_border": ("Motion.anm2", "枠と輪郭"),
    "mix_vector": ("TextVec_Motion.obj2", "TextVec_Motion"),
    "mix_ink": ("GFX.obj2", "インク飛沫"),
    "mix_array": ("Motion.anm2", "複製配列"),
    "mix_ribbon": ("Spline.obj2", "3Dリボン"),
    "mix_slot": ("Utility.anm2", "スロット切替"),
    "random_filter": ("Stylize.anm2", "ランダムフィルタ"),
    "energy": ("Light.anm2", "光刃"),
    "material": ("Light.anm2", "3D材質光"),
    "classic_filter": ("Classic.anm2", "旧画像処理"),
    "polygon": ("@ExEdit_Plus.obj2", "多角形"),
    "quant": ("Color.anm2", "減色と形態"),
}


def program():
    for suffix, count in (("anm2", 4), ("obj2", 3)):
        path = PACK / ("@Aul2Box_Classic." + suffix)
        sections = v.split_bundle(path.read_text(encoding="utf-8"), path.stem)
        assert len(sections) == count
        for name, body in sections:
            assert "--hidemenu" in body.splitlines(), f"{name} is visible in the add menu"
    yield v._build_mock_host_lua(SCRIPT)
    lib = (SCRIPT / "aul2box.lua").read_text(encoding="utf-8")
    yield 'package.preload["aul2box"]=assert(loadstring([====[' + lib + ']====]))'
    yield "local routines={}"
    for key, (file, effect) in CASES.items():
        path = SCRIPT / "[ExEdit_Plus]" / file if file.startswith("@") else PACK / ("@Aul2Box_"+file)
        if key == "gpu_particles":
            path = SCRIPT / "[ParticleFX]" / file
        if key == "mix_vector":
            path = SCRIPT / "[TextVec]" / file
        if key == "comp":
            path = SCRIPT / "[CompKit]" / file
        body = dict(v.split_bundle(path.read_text(encoding="utf-8"), path.stem))[effect]
        init, _ = v._parse_header_bindings(body, 0)
        if key in {"mix_dither", "mix_slot"}:
            controls = {line.partition("=")[0].strip() for line in init.splitlines()}
            unused = controls & {"ease_mode", "ease_id", "timing_scope"}
            assert not unused, f"{effect} declares unused easing controls {unused}"
        yield f'routines.{key}={{assert(loadstring([====[{init}]====])),assert(loadstring([====[{v._bind_host_controls(body)}]====]))}}'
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
    local B=require("aul2box")
    local original=B.render.module
    local calls,rid,queries=0,8100,0
    B.render.module=function(host,key)
        if key~="audio" then return original(host,key) end
        return {analyze_wav_beats=function(path,fps,track,summary)
            calls=calls+1
            assert(fps==60 and summary==1)
            if path=="quiet.wav" then return {bpm=0,phase_sec=0,duration_sec=0,support=0} end
            assert(track==(path=="main.wav" and 1 or 0))
            return {bpm=path=="main.wav" and 150 or 90,phase_sec=.2,duration_sec=10,support=.9}
        end}
    end
    local media={
        [1]={"動画ファイル","clip.mp4",.6,100,1},
        [2]={"音声ファイル","main.wav",1.4,80,2},
        [4]={"音声ファイル","other.wav",2.2,-200,1},
    }
    local function timeline()
        local o=sample()
        local getinfo=o.getinfo
        o.id,o.scene_id,o.layer,o.frame_s=47,37,5,81
        o.getinfo=function(k)
            if k=="rendering_id" then return rid end
            if k=="layer_max" then return 6 end
            if k=="bpm" then return 100,4,0 end
            if k=="bpm_list" then return {{start=0,offset=0,tempo=100,beat=4}} end
            return getinfo(k)
        end
        o.getvalue=function(layer,effect,item)
            queries=queries+1
            local r=media[layer]
            if not r or r[1]~=effect then return nil end
            if item=="ファイル" then return r[2] end
            if item=="再生位置" then return r[3] end
            if item=="再生速度" then return r[4] end
            if item=="トラック" then return r[5] end
            if item=="ループ再生" then return 0 end
        end
        return o
    end
    local o=timeline()
    local pos,bpm,layer,src=B.media_tempo(o,0,1,1.5)
    assert(math.abs(pos-3)<1e-6 and bpm==120 and layer==2 and src==150)
    local count=queries
    assert(math.abs(B.media_tempo(o,0,1,1.75)-3.5)<1e-6 and calls==1 and queries==count)
    assert(not B.media_tempo(o,1) and queries==count)
    pos,bpm,layer=B.media_tempo(o,2,4,1.75)
    assert(math.abs(pos-2.25)<1e-6 and bpm==180 and layer==4)
    assert(not B.media_tempo(o,2,3))
    run("bus",o,{beat_bpm_sync=1,bus_ch=13,pub_on=1})
    local published=_G._AUL2_BUS.audio[13]
    assert(published.bpm==120 and published.source_bpm==150 and published.bpm_layer==2)
    assert(math.abs(published.beat_position-3)<1e-6 and published.bpm_pulse>.99)
    local check=B.media_tempo
    local routed=0
    B.media_tempo=function(...) routed=routed+1 return check(...) end
    for _,case in ipairs({
        {"burst",{dm_mode=2}},{"tempo_react",{band_mode=2}},
        {"tempo_text",{beat_on=1,m5_band=5}},{"tempo_bars",{family_mode=0,bar_mode=4}}
    }) do
        local before=routed
        run(case[1],timeline(),case[2])
        assert(routed>before,"BPM source skipped by "..case[1])
    end
    B.media_tempo=check
    assert(calls==2,"each consumer decoded the same audio")
    local before=calls
    rid=rid+1
    run("burst",timeline(),{dm_mode=2,dm_bpm=95})
    run("bus",timeline(),{bpm_source=1,bus_ch=13,pub_on=1})
    assert(calls==before and not _G._AUL2_BUS.audio[13].bpm,"manual BPM overwritten")
    media[2][2]="quiet.wav"
    assert(select(3,B.media_tempo(o,0))==4)
    media[4]=nil
    rid=rid+1
    assert(select(3,B.media_tempo(o,0))==1)
    media[1]=nil
    rid=rid+1
    assert(not B.media_tempo(o,0))
    B.render.module=original
end
do
    local function specimen(frame,start,layer)
        local o=sample()
        o.id,o.layer,o.effect_layer=layer,layer,layer
        o.frame,o.frame_s,o.originframe=frame,start,frame+start
        o.x,o.ox,o.y,o.oy=0,0,0,0
        return o
    end
    for i=15,16 do
        local a=specimen(i,20,4)
        a.x=i==15 and 83 or 125
        run("kinematics",a,{kd_mode=0})
        run("virtualGroup",a,{pg_role=0})
    end
    local dest=specimen(3,33,9)
    run("kinematics",dest,{kd_mode=1,kd_src=0,kd_dst=0,kd_add=0})
    assert(dest.ox==125,"offset motion "..dest.ox)
    dest=specimen(3,33,9)
    run("virtualGroup",dest,{pg_role=1,pg_delay=1})
    assert(dest.ox==83,"delayed group "..dest.ox)
    local shifted=specimen(3,33,9)
    shifted.scene_id=45
    run("kinematics",shifted,{kd_mode=1,kd_src=0,kd_dst=0,kd_add=0})
    assert(shifted.ox==0)
    for mode=0,13 do
        local o=specimen(3,33,10)
        local b,passes,quads,files={object="input"},0,0,0
        o.load=function(kind,s,fx)
            if kind=="layer" then assert(s~=10 and fx==false)
            elseif kind=="image" then files=files+1 end
            b.object=s
            return s~="missing"
        end
        o.copybuffer=function(d,s) b[d]=b[s];return true end
        o.drawpoly=function(v,n,a) if n==4 and a==1 then quads=quads+1 end end
        o.pixelshader=function(name,dst,src,args)
            if dst=="object" then assert(args[1]==mode-1);passes=passes+1 end
        end
        run("buffer",o,{bf_op=8,bf_direct=mode%12,bf_src1=mode==13 and 1 or 0,
            bf_layer1=mode==12 and 10 or 2,bf_src2=1,bf_file1="missing",bf_file2="tile.png",
            bf_src3=0,bf_layer3=5,bf_border=0})
        if mode==0 then assert(b.object==2)
        elseif mode<8 then assert(passes==1)
        elseif mode<12 then assert(quads>=2 and files==(mode>=10 and 1 or 0),"layout "..mode.." quads "..quads)
        else assert(b.object=="input" and passes==0) end
    end
end
do
    local function cloth(t,pin,opts)
        local o=sample()
        o.w,o.h,o.time=640,360,t
        local out,shade
        o.drawpoly=function(v,n,a)
            assert(n==3 and #v==6*20*14)
            if #v[1]==7 then shade=v else out=v end
        end
        o.pixelshader=function(n) assert(n=="cloth_folds") end
        opts=opts or {}
        opts.wc_mode,opts.fl_pin=3,pin
        run("cloth",o,opts)
        assert(out and (opts.fl_shade==0 or shade))
        local sum=0
        for _,v in ipairs(out) do
            local u,w=v[4],v[5]
            if (u==0 and (pin==1 or pin==5 or pin==7)) or (u==1 and (pin==2 or pin==5 or pin==7))
              or (w==0 and (pin==3 or pin==6 or pin==7)) or (w==1 and (pin==4 or pin==6 or pin==7)) then
                assert(v[1]==(u-.5)*640 and v[2]==(w-.5)*360 and v[3]==0,"unpinned edge")
            end
            assert(math.abs(v[6]^2+v[7]^2+v[8]^2-1)<1e-6)
            sum=sum+v[1]*.37+v[2]*.71+v[3]
        end
        return sum
    end
    for pin=0,7 do
        local a=cloth(.27,pin)
        assert(a~=cloth(1.2,pin) and a==cloth(.27,pin))
    end
    local k=cloth(.27,1)
    for _,param in ipairs({"fl_tension","fl_fold","fl_sag","fl_gust"}) do assert(cloth(.27,1,{[param]=0})~=k) end
    assert(cloth(.25,1,{fl_spd=0,fl_shade=0})==cloth(.5,1,{fl_spd=0,fl_shade=0}))
end
do
    for _,mode in ipairs({0,3}) do
        for kind=0,4 do
            local o=sample()
            local out,loaded
            o.layer,o.effect_layer=10,10
            o.load=function(k,s,fx)
                loaded=s
                assert((k=="layer" and fx==false) or k=="image")
                return true
            end
            o.copybuffer=function() return true end
            o.pixelshader=function(n,d,s,a)
                assert(n=="fbm_burn_blackbody" and d=="object")
                assert(s[2]==(kind>=3 and "cache:aul2_burn_mask" or "object"))
                out=a
            end
            run("burn",o,{bm_mode=mode,bm_prog=38,bn_path=math.min(3,kind),film_path=math.min(3,kind),
                film_source=kind==4 and 1 or 0,bn_source=kind==4 and 1 or 0,
                film_file="film.png",bn_file="heat.png",film_layer=2,bn_layer=4,film_channel=1,bn_channel=0})
            assert(out and out[10]==math.min(3,kind) and out[11]==mode/3 and out[21]==mode/3)
            if kind==3 then assert(loaded==(mode==3 and "film.png" or "heat.png"))
            elseif kind==4 then assert(loaded==(mode==3 and 2 or 4))
            else assert(not loaded) end
        end
    end
end
do
    for _,dm in ipairs({5,6}) do
        local o=sample()
        local token
        o.module=function(name) assert(name=="CompKit"); return {prepare_retime_mosh=function(p)
            assert(p.mode==dm-4 and p.refresh_rate==0 and p.has_refresh_rate==1 and p.instance_id>0)
            return 710
        end} end
        o.effect=function(name,k,v) assert(name=="CompKit::Dispatch" and k=="token");token=v end
        local passes=0
        local buffers={object="source"}
        o.getvalue=function() return nil end
        o.copybuffer=function(dst,src)
            assert(buffers[src],src)
            buffers[dst]=buffers[src]
            return true
        end
        o.pixelshader=function(name,dst,src,args)
            assert(name=="aul2_mosh_damage@デジタル崩壊@Aul2Box_Stylize")
            assert(dst~=src[1] and dst~=src[2] and src[1]=="object" and src[2]=="cache:aul2_mosh_source")
            assert(args[4]==dm-4 and args[5]>0 and args[6]==0)
            buffers[dst]="resolved"
            passes=passes+1
        end
        run("digital",o,{family_mode=0,dg_mode=dm,mosh_refresh=0})
        assert(token==710 and passes==1 and buffers.object=="resolved")
        for _,bypass in ipairs({{mosh_gain=0},{mosh_refresh=100},{mosh_reset=1}}) do
            o.module=function() return nil end
            buffers.object="source"
            bypass.family_mode=0
            bypass.dg_mode=dm
            run("digital",o,bypass)
            assert(passes==1 and buffers.object=="source")
        end
        -- Without CompKit, a seek can still bind a distinct predecessor.
        o.getvalue=function(effect,item,t)
            if item=="ファイル" then return "clip.avi" end
            if item=="再生位置" then return 1+t*.75 end
        end
        local loaded
        o.load=function(kind,file,t)
            loaded=t
            buffers.object="previous"
            return 3
        end
        o.pixelshader=function(_,dst,src,args)
            if buffers[src[1]]=="previous" and buffers[src[2]]=="source" and
               args[4]==(dm==5 and 3 or 2) then passes=passes+1 end
            buffers[dst]="bad"
            return false
        end
        run("digital",o,{family_mode=0,dg_mode=dm,mosh_refresh=0})
        assert(loaded and math.abs(loaded-1.1)<1e-6 and passes==2 and buffers.object=="source")
    end
end
do
    local B=require("aul2box")
    local o=sample()
    local buffers={object="original"}
    o.copybuffer=function(to,from) buffers[to]=buffers[from]; return true end
    o.load=function(kind,path)
        assert(kind=="image")
        buffers.object=path
        if path=="broken" then error("decoder error") end
        return path~="missing"
    end
    local map=B.external_map(o,"contrast.png")
    assert(buffers[map]=="contrast.png" and buffers.object=="original")
    for _,bad in ipairs({"missing","broken",""}) do
        assert(not B.external_map(o,bad) and buffers.object=="original")
    end
    local function history(id,index,frame,mode)
        local o=sample()
        o.id,o.effect_id,o.index,o.frame=17,id,index,frame
        local key
        local function prepare(t) key=t.instance_id; return 1 end
        o.module=function() return {prepare_rsmb=prepare,prepare_svgf=prepare} end
        o.effect=function(name) assert(name=="CompKit::Dispatch") end
        run("comp",o,{comp_mode=mode})
        assert(key and key>0 and key<=2147483647)
        return key
    end
    local first=history(135,0,0,0)
    assert(first==history(135,0,1,0) and first~=history(136,0,1,0))
    assert(first~=history(135,1,1,0) and first~=history(135,0,1,2))
    local function bounds(auto,dx,limit,lock)
        local o=sample()
        o.w,o.h=120,120
        local getinfo=o.getinfo
        o.getinfo=function(k)
            if k=="image_max" then return limit,limit end
            if k=="filter" then return false end
            return getinfo(k)
        end
        o.effect=function(name,_,l,_,r,_,t,_,b)
            if name=="領域拡張" then
                assert(l==r and t==b)
                o.w,o.h=o.w+l+r,o.h+t+b
            end
        end
        run("puppet",o,{pp_layout=1,pp_auto=auto,pp_pad=auto==1 and 0 or 31,
            pp_lock_edge=lock,pp_show=0,pp_src={-40,-40,40,-40,40,40,-40,40},
            pp_dst={dx-40,-40,dx+40,-40,dx+40,40,dx-40,40}})
        return o.w,o.h
    end
    local function drag(x,y,limit,fail,model)
        local o=sample()
        o.w,o.h,o.cx,o.cy,o.zoom=1280,720,17,-23,.18
        local tw,th,verts,draws,copies,cull,target=0,0,nil,0,0,1,"framebuffer"
        o.getinfo=function(k)
            if k=="image_max" then return limit,limit end
            if k=="filter" then return false end
        end
        o.getoption=function(k) if k=="drawtarget" then return target else return cull end end
        o.setoption=function(k,a,b,c)
            if k=="drawtarget" then
                target=a
                if a=="tempbuffer" then tw,th=b,c end
            elseif k=="culling" then cull=a end
        end
        o.drawpoly=function(v,n,a)
            assert(target=="tempbuffer" and cull==0 and n==3 and a==1)
            verts=v; draws=draws+1
            if fail=="draw" and draws==1 then error("target unavailable") end
        end
        o.copybuffer=function()
            copies=copies+1
            if fail=="copy" and copies==1 then return false end
            return true
        end
        local dst={-435.2,-244.8,435.2,-244.8,x,y,-435.2,244.8}
        run("puppet",o,{pp_auto=1,pp_layout=0,pp_prec=16,pp_model=model,pp_count=4,
            pp_stiff=100,pp_show=0,pp_dst=dst})
        assert(verts and #verts>6000 and #verts%3==0 and cull==1 and target=="framebuffer")
        assert(tw<=limit and th<=limit and draws==(fail and 2 or 1))
        local found={}
        for _,p in ipairs(verts) do
            assert(math.abs(p[1])<=tw*.5+.001 and math.abs(p[2])<=th*.5+.001)
            for j,uv in ipairs({{.16,.16},{.84,.16},{.84,.84},{.16,.84}}) do
                if math.abs(p[4]-uv[1])+math.abs(p[5]-uv[2])<1e-7 then
                    assert(math.abs((p[1]-o.cx)*o.zoom-(dst[2*j-1]-17)*.18)<1e-6)
                    assert(math.abs((p[2]-o.cy)*o.zoom-(dst[2*j]+23)*.18)<1e-6)
                    found[j]=true
                end
            end
        end
        assert(#found==4)
        return tw,th
    end
    local dw,dh=drag(2593,1563,16384,false,0)
    assert(dw<=4096 and dh<=2400)
    for model=0,2 do
        drag(-3900,-2700,2048,"draw",model); drag(8192,8192,4096,"copy",model)
    end
    print("Puppet 18% long drag",dw,dh)
    local w,h=bounds(1,620,4096,0)
    assert(w>=1360 and h==120 and bounds(1,620,1024,0)==1024)
    assert(bounds(1,0,4096,0)==120 and bounds(1,200,4096,1)==120 and bounds(0,200,4096,0)==182)
end
do
    local B=require("aul2box")
    for _,mode in ipairs({1,2}) do
        for _,case in ipairs({{"model",{fmt_mode=5}}, {"model",{fmt_mode=0}}, {"model",{fmt_mode=1}}, {"model",{fmt_mode=3}}, {"model",{fmt_mode=4}}, {"model",{fmt_mode=2}},
                               {"primitive",{prim_kind=1}}, {"primitive",{prim_kind=7}},
                               {"primitive",{prim_kind=8,sdf_preset=2}},
                               {"tunnel",{tn_shape=1}}}) do
            local o=sample()
            local prev=o.getoption
            o.getoption=function(k)
                if k=="camera_mode" then return mode end
                if k=="camera_param" then return {x=700,y=50,z=-600,tx=0,ty=0,tz=0} end
                return prev(k)
            end
            local n,depth=0,0
            local origin,nx,ny,nz
            o.drawpoly=function(vertices,stride)
                assert(stride==3 and #vertices%3==0)
                n=n+#vertices
                -- A tilted image also spans multiple Z values. Measure distance
                -- from the first nondegenerate triangle instead.
                if not origin then
                    for i=1,#vertices,3 do
                        local a,b,c=vertices[i],vertices[i+1],vertices[i+2]
                        local x,y,z=b[1]-a[1],b[2]-a[2],b[3]-a[3]
                        local u,v,w=c[1]-a[1],c[2]-a[2],c[3]-a[3]
                        local p,q,r=y*w-z*v,z*u-x*w,x*v-y*u
                        local len=math.sqrt(p*p+q*q+r*r)
                        if len>1e-6 then
                            origin,nx,ny,nz=a,p/len,q/len,r/len
                            break
                        end
                    end
                end
                if origin then
                    for _,v in ipairs(vertices) do
                        depth=math.max(depth,math.abs(nx*(v[1]-origin[1])+ny*(v[2]-origin[2])+nz*(v[3]-origin[3])))
                    end
                end
            end
            o.putpixeldata=function() error("mesh was flattened") end
            run(case[1],o,case[2])
            assert(n>=12 and depth>1,case[1].." planar geometry "..n)
            assert(not B.host_mesh_view(o,2))
        end
    end
end
do
    local B=require("aul2box")
    for preset=0,3 do
        local v,idx=B.sdf_mesh(preset,0.35,0.45,0.2,2.8)
        assert(#idx>300 and #idx%3==0)
        for _,j in ipairs(idx) do assert(j>=0 and j*3+3<=#v) end
    end
    local ffi=require("ffi")
    local o=sample()
    local px=ffi.new("uint8_t[16]", {255,0,0,255, 0,0,0,0, 0,0,0,0, 0,0,255,255})
    o.getpixeldata=function(k) assert(k=="tempbuffer");return px,2,2 end
    local a=B.fluid_source(o,false,false)
    local l=B.fluid_source(o,true,true)
    assert(a[1]==.5 and a[2]==.5 and a[3]==.5 and a[5]==.5)
    assert(l[1]<a[1] and l[3]>l[5])
    ffi.fill(px,16,0)
    assert(not B.fluid_source(o,false,false))
end
do
    local o=sample()
    local function enqueue(...)
        local args={...}
        assert(args[4]==3 and args[22]==0.8)
        return 77
    end
    local called=false
    o.module=function(name)
        if name=="ParticleFX" then return {prepare_mpm_2d=enqueue} end
    end
    o.effect=function(name,_,token) called=name=="ParticleFX::Dispatch" and token==77 end
    run("mpm_live",o,{phy_kind=0,mpm_live=80})
    assert(called)
end
do
    local function shade(overrides)
        local o, args=sample()
        o.pixelshader=function(name,dst,src,values)
            assert(name:match("raymarch_csg"))
            args=values
        end
        run("primitive",o,overrides)
        return args
    end
    local options={prim_kind=8,wireframe=1,prim_cam3d=2,mat_metallic=.64,mat_rough=.18,
        tonemap=2,exposure=-1,bg_trans=1,sdf_mat_metallic=.12,sdf_mat_rough=.5,
        sdf_tonemap=3,sdf_exposure=1,sdf_bg_trans=0}
    local prev=shade(options)
    assert(prev[15]==.64 and prev[16]==.18 and prev[23]==.5 and prev[24]==0 and prev[25]==1)
    options.sdf_override=1
    local own=shade(options)
    assert(own[15]==.12 and own[16]==.5 and own[23]==2 and own[24]==3 and own[25]==0)
end
do
    local function emitter(source, sw, sh)
        local o, calls = sample(), {}
        local function record(x) calls[#calls+1]=x end
        o.getpixel=function() return sw,sh end
        o.copybuffer=function(dst,src) assert(dst=="object"); record(src) end
        o.clearbuffer=function(dst) record("clear "..dst) end
        o.setoption=function(_,v) record("target "..v) end
        o.drawpoly=function(q,n) assert(n==4 and #q==4 and q[3][1]==640 and q[3][2]==360); record("resize") end
        o.module=function() return {prepare_particles=function(_,_,k)
            assert(k==source); record("emit"); return 1
        end} end
        o.effect=function() record("dispatch") end
        run("gpu_particles",o,{vol_mode=0,pt_emitter=source,canvas_w=1280,canvas_h=720})
        return table.concat(calls,"/")
    end
    assert(emitter(2,1280,720)=="clear object/emit/dispatch")
    assert(emitter(4,1280,720)=="framebuffer/emit/dispatch")
    assert(emitter(4,640,480)=="framebuffer/target tempbuffer/clear tempbuffer/resize/tempbuffer/target framebuffer/emit/dispatch")
end
do
    local names={gc_line="DrawLine",gc_poly="DrawPolygon",gc_main="Draw(Mein)",gc_pixel="画素3D展開"}
    local function render(stack,params,w,h,t)
        local o=sample()
        if t then o.time,o.frame=t,math.floor(t*60+.5) end
        o.w,o.h=w or 1280,h or 720
        local stage,calls,reads,blend=1,{},0,"none"
        local info=o.getinfo
        o.getinfo=function(k)
            if k=="image_max" then return 8192,8192 end
            return info(k)
        end
        o.getpixel=function(x,y)
            if not x then return o.w,o.h end
            assert(x>=0 and x<o.w and y>=0 and y<o.h,"sample beyond source")
            reads=reads+1
            return (x%256)*65536+(y%256)*256+128,1
        end
        o.getoption=function(k,offset)
            if k=="script_name" then
                local n=names[stack[stage+offset]]
                return n and n.."@Aul2Box_PixelCloud" or ""
            end
            if k=="blend" then return blend end
        end
        o.getvalue=function(_,k) return k=="方式" and "GetColor" or "ボクセル面" end
        o.setoption=function(k,v) if k=="blend" then blend=v end end
        o.drawpoly=function(v,n,alpha)
            assert(stage==#stack and #v%n==0)
            for i=1,#v do
                for _,x in ipairs(v[i]) do assert(x==x and math.abs(x)<1e9) end
                if #v[i]==7 then
                    for j=4,6 do assert(v[i][j]>=0 and v[i][j]<=v[i][7]+1e-6) end
                end
            end
            calls[#calls+1]={v=v,n=n,alpha=alpha,blend=blend}
        end
        for i,k in ipairs(stack) do
            stage=i
            run(k,o,params)
        end
        assert(blend=="none")
        return calls,reads
    end
    local function lineSet(call)
        assert(call.n==4)
        local edges={}
        for i=1,#call.v,4 do
            local a,b,c,d=unpack(call.v,i,i+3)
            local x=string.format("%.4f/%.4f",(a[1]+d[1])*.5,(a[2]+d[2])*.5)
            local y=string.format("%.4f/%.4f",(b[1]+c[1])*.5,(b[2]+c[2])*.5)
            local k=x<y and x..":"..y or y..":"..x
            assert(not edges[k],"duplicated link "..k)
            edges[k]=true
        end
        return edges
    end
    for mask=0,7 do
        local p,l,f=mask%2,math.floor(mask/2)%2,math.floor(mask/4)
        local groups,reads=render({"gc_pixel"},{p3_preset=4,gc_points=p,gc_lines=l,gc_faces=f,gc_m_opacity=25})
        assert(#groups==p+l+f and reads==121,"GetColor group mask "..mask)
        if p==1 then assert(groups[#groups].v[1][7]==.25) end
    end
    local a,reads=render({"gc_pixel"},{p3_preset=4})
    assert(#a==2 and reads==121 and #a[1].v==110*4 and #a[2].v==121*36)
    assert(#render({"gc_pixel"},{p3_preset=4},1920,1080)[1].v==110*4)
    assert(#render({"gc_line"},{},3840,2160)[1].v==110*4)
    assert(#render({"gc_poly"},{},3840,2160)[1].v==600)
    assert(#render({"gc_line"},{gc_fit=0},3840,2160)==0)
    assert(#render({"gc_poly"},{gc_p_fit=0},3840,2160)==0)
    local b,count=render({"gc_line","gc_main"})
    assert(#b==2 and #b[1].v==110*4 and count==121)
    local reverse=render({"gc_main","gc_line"})
    assert(#reverse==2 and #reverse[1].v==#b[1].v and #reverse[2].v==#b[2].v)
    local c=render({"gc_poly","gc_line","gc_main"})
    assert(#c==3 and #c[1].v==600 and #c[2].v==440 and #c[3].v==4356)
    local d=render({"gc_line","gc_poly","gc_pixel"},{p3_preset=4,gc_l_mode=4,gc_p_tri=0})
    assert(#d[1].v==400 and #d[2].v>440 and #d[3].v==4356)
    local extra=lineSet(d[2])
    for k in pairs(lineSet(a[1])) do assert(extra[k]) end
    local mixed=render({"gc_pixel"},{p3_preset=4,gc_l_mode=4,gc_m_size=0})
    assert(#mixed==1 and #mixed[1].v==#d[2].v)
    for i,v in ipairs(mixed[1].v) do
        for j,x in ipairs(v) do assert(x==d[2].v[i][j],"faces changed existing edges") end
    end
    local gc=require("aul2box").getcolor
    local obj=sample()
    local offset=1
    obj.getoption=function(k,i)
        if k=="script_name" and i==offset then return i==1 and "画素3D展開" or "DrawLine" end
    end
    obj.getvalue=function() return "GetColor" end
    obj.id=40
    gc.collect(obj,"line",{width=10})
    obj.id=41
    offset=-1
    assert(gc.collect(obj,"pixel").line==nil)
    local settings={p3_preset=0,p3_mode=2,p3_nodes=0,p3_noise=0,p3_disp=0,p3_step=10}
    assert(#render({"gc_pixel"},settings,256,144)==2)
    settings.p3_surface=0
    local wire=render({"gc_pixel"},settings,256,144)
    settings.p3_surface=1
    settings.p3_fill=55
    local filled=render({"gc_pixel"},settings,256,144)
    assert(#wire==1 and #filled==2 and #wire[1].v==#filled[2].v and #wire[1].v>340*4)
    for i,v in ipairs(wire[1].v) do
        for j,x in ipairs(v) do assert(x==filled[2].v[i][j],"Plexus faces changed lines") end
    end
    settings.p3_edges=0
    assert(#render({"gc_pixel"},settings,256,144)==1)
    local only=render({"gc_line"},{gc_l_progress=50})
    assert(math.abs(only[1].v[2][2]-only[1].v[1][2])==36)
    assert(#render({"gc_line"},{gc_l_progress=0})==0)
    assert(#render({"gc_poly"},{gc_p_dist=1,gc_p_fade=0})==0)
    local environment=render({"gc_poly"},{gc_p_env=1,gc_p_angle=30})
    local lit=render({"gc_poly"},{gc_p_reflect=1})
    assert(environment[1].v[1][1]==c[1].v[1][1] and environment[1].v[1][4]~=c[1].v[1][4])
    assert(lit[1].v[1][4]~=c[1].v[1][4])
    local tex=render({"gc_poly"},{gc_p_env=1,gc_p_texture=1,gc_p_source=1})
    assert(#tex[1].v[1]==5 and tex[#tex].blend=="add")
    local dense=render({"gc_pixel"},{p3_preset=4,gc_m_cols=24,gc_m_rows=20,gc_l_mode=3,gc_l_radius=62,gc_m_size=0})
    local right=false
    for _,v in ipairs(dense[1].v) do if v[1]>500 and v[2]>300 then right=true end end
    assert(right,"spatial links stopped before the last row")
    assert(#render({"gc_pixel"},{p3_preset=0,p3_mode=4},64,64)==1)
    assert(#render({"gc_pixel"},{p3_preset=0,p3_mode=4,gc_dlines=1,gc_dot_dist=280,p3_fill=60,
        gc_p_dist=500,p3_noise=0,p3_disp=0},64,64)==3)
    local function compare(a,b)
        if #a~=#b then return false end
        for i,call in ipairs(a) do
            local other=b[i]
            if call.n~=other.n or #call.v~=#other.v or call.alpha~=other.alpha then return false end
            for j,pt in ipairs(call.v) do
                for k,x in ipairs(pt) do if math.abs(x-other.v[j][k])>1e-7 then return false end end
            end
        end
        return true
    end
    local function draw(p,t)
        local q={p3_preset=4}
        if p then for k,v in pairs(p) do q[k]=v end end
        return render({"gc_pixel"},q,1280,720,t)
    end
    local function timed(scope)
        return draw({gc_field=1,gc_l_progress=50,gc_l_dist=3600,ease_mode=1,ease_id=2,timing_scope=scope},1)
    end
    local function raw(t,p)
        return draw({gc_field=1,gc_l_progress=p,gc_l_dist=3600},t)
    end
    assert(compare(timed(0),raw(.5,25)) and compare(timed(nil),timed(0)))
    assert(compare(timed(1),raw(.5,50)) and compare(timed(2),raw(1,25)))
    assert(not compare(timed(0),timed(1)) and not compare(timed(0),timed(2)))
    local all={gc_faces=1,gc_l_dist=3600,gc_p_dist=3600,gc_m_sx=53}
    local original=draw(all,0)
    assert(compare(original,draw(all,7.2)) and #original==3)
    for mode=1,4 do
        all.gc_field=mode
        assert(compare(original,draw(all,0)))
        local mid=draw(all,.53)
        local later=draw(all,1.23)
        assert(#mid==3 and #later==3)
        for i=1,3 do
            assert(not compare({mid[i]},{later[i]}),"static layer "..i.." for field "..mode)
        end
        for i,v in ipairs(mid[3].v) do
            for k=4,7 do assert(v[k]==original[3].v[i][k],"moved source color") end
        end
        assert(compare(mid,draw(all,.53)),"seek changed field")
        all.gc_f_strength=0
        assert(compare(original,draw(all,.53)))
        all.gc_f_strength,all.gc_f_speed=nil,0
        assert(compare(original,draw(all,1.23)))
        all.gc_f_speed=nil
        for _,damp in ipairs({5,100,150}) do
            draw({gc_field=mode,gc_f_damping=damp,gc_f_strength=300,gc_f_spring=.1,gc_f_depth=200},9999)
        end
    end
    local f={gc_source=1,gc_faces=1,gc_free_count=120,gc_free_radius=420}
    local start,reads=draw(f,0)
    assert(reads==0 and #start==3 and #start[3].v==120*36)
    lineSet(start[2])
    assert(not compare(start,draw(f,1)) and compare(start,draw(f,0)))
    f.gc_free_speed=0
    assert(compare(start,draw(f,1)))
    f.gc_field=2
    local moving=draw(f,1)
    assert(not compare(start,moving))
    f.gc_p_reflect,f.gc_p_env=1,1
    local lit=draw(f,1)
    assert(not compare({moving[1]},{lit[1]}) and compare({moving[3]},{lit[3]}))
    for src=0,2 do
        for mask=0,7 do
            local p,l,f=mask%2,math.floor(mask/2)%2,math.floor(mask/4)
            local calls,n=draw({gc_source=src,gc_field=1,gc_points=p,gc_lines=l,gc_faces=f,
                gc_p_topology=1,gc_l_mode=3,gc_p_limit=5,gc_l_limit=5,gc_p_radius=360,gc_l_radius=360},.4)
            assert(#calls==p+l+f and n==(src==1 and 0 or 121),"particle masks "..src.."/"..mask)
        end
    end
    local m={gc_source=2,gc_mesh_height=0,gc_mesh_rx=0,gc_mesh_ry=0,gc_mesh_rz=0}
    assert(compare(draw(m,0),draw({},0)))
    m.gc_mesh_height=155
    local raised=draw(m,0)
    assert(not compare(raised,draw({},0)))
    for s=1,5 do
        m.gc_mesh_b,m.gc_mesh_mix=s,100
        assert(not compare(raised,draw(m,0)))
    end
    local sender=sample()
    sender.getpixeldata=nil
    sender.getpixel=function(x) if x==nil then return 100,60 end return 0xff0000,1 end
    run("gc_palette",sender,{gc_role=0,gc_ch=12})
    local palette={gc_source=1,gc_free_bus=1,gc_free_slot=12,gc_lines=0}
    local red=draw(palette,.15)[1].v[1]
    assert(red[4]==1 and red[5]==0 and red[6]==0,"particles should inherit palette")
    local rec=require("aul2box").bus.get_color(12)
    rec.frame=rec.frame+1
    assert(draw(palette,.15)[1].v[1][6]>0,"stale palette")
    local function morph_frame(play,frame,progress,curve)
        local o=sample()
        o.frame,o.totalframe,o.getpixeldata=frame,100,nil
        o.getpixel=function(x) if x==nil then return 240,144 end return 0x00ff00,1 end
        local calls={}
        o.drawpoly=function(v,n) calls[#calls+1]={v=v,n=n} end
        run("dot_morph",o,{md_play=play,md_prog=progress,md_shape=2,md_count=64,
            ease_mode=curve or 0,ease_id=2,md_delay=curve and 50 or 0,md_order=0})
        assert(#calls==1 and #calls[1].v>0)
        return calls
    end
    local from,to=morph_frame(0,0,0),morph_frame(0,99,100)
    assert(not compare(from,to) and compare(from,morph_frame(1,0)) and compare(to,morph_frame(1,99)))
    assert(compare(from,morph_frame(2,99)) and compare(to,morph_frame(2,49)))
    assert(compare(morph_frame(0,14),morph_frame(0,85,50)))
    local ease=require("aul2box").motion_ease
    local phases={}
    require("aul2box").motion_ease=function(o,t,...)
        phases[#phases+1]=t
        return ease(o,t,...)
    end
    morph_frame(1,33,nil,1)
    require("aul2box").motion_ease=ease
    assert(#phases>=2 and math.abs(phases[1]-2/3)<1e-6 and phases[#phases]==0,"ease after stagger")
    local full=sample()
    full.w,full.h=800,500
    full.getpixeldata=nil
    full.getpixel=function(x) if x==nil then return full.w,full.h end return 0xffffff,1 end
    local bottom=false
    full.drawpoly=function(v)
        for _,pt in ipairs(v) do if pt[2]>80 and pt[7]<.8 then bottom=true end end
    end
    run("gc_legacy_mesh",full,{gv_style=3,gv_step=18,gv_zsc=0,gv_noise=0,gv_rx=0,gv_ry=0,gv_fog=0})
    assert(bottom,"the lower part of the legacy mesh has no links")
end
do
    local B=require("aul2box")
    local core=B.core
    B.core=function() return nil end
    local function sequence(mode,file,offset,fail,layout)
        local o,draws,loads=sample(),{},{}
        local current,cached,copies,queries="effect",nil,0,0
        o.getpixel=function() return 320,180 end
        o.getvalue=function(name,item,t)
            queries=queries+1
            assert(name=="動画ファイル" and mode==3)
            if item=="ファイル" then return fail=="missing" and "" or "clip.mp4" end
            assert(item=="再生位置" and t==o.time)
            return 1.75
        end
        o.copybuffer=function(dst,src)
            copies=copies+1
            if dst=="object" then current=cached else cached=current end
        end
        o.load=function(kind,path,t)
            if kind=="movie.info" then
                assert(path==(mode==3 and "clip.mp4" or "ext.mp4"))
                if fail=="info" then return 0,0,0 end
                return 120,60,1
            end
            loads[#loads+1]=t or path
            if fail=="read" and #loads==2 then
                current="failed"
                if kind=="movie" then return 0 end
                return false
            end
            current=t or path
            if kind=="movie" then return 2 end
            return true
        end
        o.draw=function() draws[#draws+1]=current end
        run("sq_media",o,{sq_src=mode,sq_file=file,sq_layout=layout or 0,sq_cnt=3,sq_nx=3,sq_ny=1,
            sq_nz=1,sq_ph=offset or .25,sq_randph=0,sq_seqn=3})
        assert(#draws==3 and current=="effect","source must survive external loading")
        if mode~=3 then assert(queries==0) end
        if mode==3 and not fail then assert(queries==2) end
        return draws,loads,copies
    end
    for layout=0,5 do
        local draws,loads,copies=sequence(0,"unused.mp4",0,nil,layout)
        assert(table.concat(draws,",")=="effect,effect,effect" and #loads==0 and copies==0)
    end
    for mode=1,3 do
        local draws,loads,copies=sequence(mode,"",0,mode==3 and "missing" or nil)
        assert(#loads==0 and copies==0 and draws[1]=="effect")
    end
    local projected,loads=sequence(3,"unused.mp4")
    table.sort(projected)
    assert(projected[1]==0 and projected[2]==.25 and projected[3]==1.75)
    local held,once=sequence(3,"",0)
    assert(#once==1 and held[3]==1.75)
    local a=sequence(1,"ext.mp4",.25,"read")
    assert(a[2]=="effect")
    local b=sequence(2,"img_0005.png",1/60,"read")
    assert(b[2]=="effect")
    local c=sequence(2,"img_0005.png",1/60)
    table.sort(c)
    assert(table.concat(c,",")=="img_0005.png,img_0006.png,img_0007.png")
    assert(sequence(1,"ext.mp4",.25,"info")[3]=="effect")
    B.core=core
end
do
    local B=require("aul2box")
    local time,ease=B.motion_time,B.motion_ease
    local clocks,curves
    B.motion_time=function(o) clocks=clocks+1 return o.time end
    B.motion_ease=function(o,u) curves=curves+1 return u end
    local function check(name,p,scope,clock,progress)
        clocks,curves=0,0
        local o=sample()
        p.ease_mode,p.ease_id,p.timing_scope=1,2,scope
        p.p1_ease_mode,p.p2_timing_scope=1,scope
        run(name,o,p)
        assert((clocks>0)==clock and (curves>0)==progress,
            name.." scope "..scope.." clocks "..clocks.." curves "..curves)
        assert(o.time==9/60 and o.frame==9 and o.totaltime==2)
    end
    for scope=0,2 do
        for _,entry in ipairs({
            {"mix_frame",{fr_sub=3}},{"mix_clock",{wg_sub=5}},
            {"mix_shape",{sg_mode=5}},{"mix_ui",{ed_mode=0}},{"mix_drawing",{dg_mode=1}},
            {"mix_drawing",{dg_mode=14}},{"mix_shatter",{family_mode=0,gl_mode=3}},
            {"mix_model",{family_mode=0,render_style=4}},{"mix_mask",{family_mode=1,gm_type=6}},
            {"mix_path",{family_mode=0}},{"mix_path",{family_mode=2}},
            {"mix_card",{cf_type=3}},{"mix_border",{ol_type=2,ol_tr_mode=1}},{"mix_vector",{vec_mode=0}},
            {"mix_array",{rp_mode=5}},{"mix_ribbon",{rb_strands=2}}
        }) do check(entry[1],entry[2],scope,scope~=2,scope~=1) end
        check("mix_ink",{ik_auto=1},scope,true,false)
        check("mix_ink",{ik_auto=0},scope,false,true)
        check("morph",{im_mode=0},scope,false,true)
        check("morph",{im_mode=2,jg_man=1},scope,false,true)
        check("morph",{im_mode=2,jg_man=0},scope,true,false)
        check("mix_vector",{vec_mode=1},scope,false,true)
        -- Neither section owns timing_scope. Values leaked from other effects
        -- must not warp the host clock, wipe track or slot's own curves.
        for _,algo in ipairs({0,2,11}) do check("mix_dither",{dith_algo=algo},scope,false,false) end
        for mode=0,3 do check("mix_slot",{sl_mode=mode},scope,false,false) end
        check("mix_clock",{wg_sub=0},scope,true,false)
        check("mix_clock",{wg_sub=2},scope,false,true)
        check("mix_frame",{fr_sub=0},scope,true,false)
        check("mix_card",{cf_type=0},scope,false,true)
        check("mix_border",{ol_type=0},scope,false,true)
    end
    B.motion_time,B.motion_ease=time,ease
end
do
    local function uniforms(name,p,shader)
        local o=sample()
        local params
        o.pixelshader=function(id,dst,src,args)
            if id==shader and dst=="object" then params=args end
        end
        run(name,o,p)
        return assert(params,name.." did not submit "..shader)
    end
    local d=uniforms("mix_dither",{dith_algo=0,dith_wipe=37,dith_nz_spd=2},"dither_binarize_gpu")
    assert(d[9]==9 and math.abs(d[11]-.37)<1e-6 and math.abs(d[21]-2*9/60)<1e-6,
        "dither must use host frame, wipe track and host time")
    -- One spin with both control points at zero gives progress cubed.
    local reel=uniforms("mix_slot",{sl_mode=0,sl_prog=50,sl_spins=1,sl_bz1=0,sl_bz2=0},"ps_utl_slot_fx")
    assert(reel[3]==0 and math.abs(reel[5]-.125)<1e-6,"slot manual Bezier")
    -- At 0.15 s we are 37.5% through the fade, smoothstep(.375) = .31640625.
    local fade=uniforms("mix_slot",{sl_mode=1,sl_dur=.2,sl_fade=.08},"ps_utl_slot_fx")
    assert(fade[3]==1 and math.abs(fade[5]-.31640625)<1e-6,"slot automatic crossfade")
end
do
    local filters={
        {"ぼかし","範囲","縦横比"},{"方向ブラー","範囲","角度"},
        {"放射ブラー","範囲","X","Y"},{"レンズブラー","範囲"},
        {"境界ぼかし","範囲","縦横比"},{"モザイク","サイズ"},
        {"色ずれ","ずれ幅","角度"},{"発光","強さ","拡散","しきい値"},
        {"ラスター","横幅","高さ","周期"},{"波紋","高さ","幅","速度"},
        {"凸エッジ","幅","角度","高さ"}
    }
    local o=sample()
    local args
    o.rand=function() return 100 end
    o.effect=function(...) args={...} end
    for i,expected in ipairs(filters) do
        args=nil
        run("random_filter",o,{rf_preset=5,rf_filter=i,rf_fname="",rf_scale_v=0,rf_fx2_angle=-55})
        assert(args and #args==2*#expected-1 and args[1]==expected[1],"filter "..i)
        for j=2,#expected do
            assert(args[2*j-2]==expected[j] and type(args[2*j-1])=="number")
        end
        if i==2 then assert(args[5]==-55) end
    end
    run("random_filter",o,{rf_preset=5,rf_fname=" custom ",rf_p1="",rf_p2=" X ",rf_v2=12,rf_p3="Z",rf_v3=9})
    assert(table.concat(args,"/")=="custom/X/12/Z/9")
    args=nil
    run("random_filter",o,{rf_preset=5,rf_filter=2,rf_th1=100})
    assert(not args)
end
do
    local function energy(opts,filter,time)
        local o,passes=sample(),{}
        o.w,o.h,o.time=641,319,time or .75
        o.setanchor=function() end
        o.getinfo=function(k)
            if k=="filter" then return filter end
            assert(k=="image_max")
            return 1300,600
        end
        o.clearbuffer=function(_,w,h)
            assert(w<=1300 and h<=600 and w%2==1 and h%2==1)
        end
        o.copybuffer=function(dst,src) assert(dst=="object" and src=="cache:aul2_energy_out") end
        o.pixelshader=function(name,dst,src,args)
            passes[#passes+1]={name,args}
            if name=="energy_shade" then
                assert(#args==108)
                assert((type(src)=="table")==(#passes>1))
            end
        end
        run("energy",o,opts)
        assert(passes[#passes][1]=="energy_shade")
        return passes[#passes][2],passes
    end
    local lookups={}
    for id=0,50 do
        local f=energy({en_style=8,en_look=id,en_expand=0})
        assert(f[40]==10 and f[6]==8 and f[9]>0)
        local key=table.concat(f,",")
        assert(not lookups[key],"identical energy profiles")
        lookups[key]=true
    end
    local arc,passes=energy({en_style=7,en_bolts=5,en_gap=19,en_shape=5})
    assert(arc[52]==5 and arc[56]==19 and arc[40]==2 and passes[1][2][5]==5)
    local a,b=energy({en_shape=1,en_style=3,en_start=10,en_end=70,en_reverse=1,en_sweep=2})
    assert(a[1]>641 and a[2]==599 and a[8]==.75 and b[1][1]=="energy_edges")
    assert(a[40]==10 and a[65]==20 and a[66]==2 and a[77]==0)
    assert(a[81]==101 and a[82]==3 and a[93]==1)
    local preset,manual=energy({en_style=3,en_noise=0}),energy({en_style=3,en_noise=10})
    for i=1,96 do assert(preset[i]==manual[i],"fire control mismatch "..i) end
    local independent=energy({en_style=0,en_noise=10,en_cw_wind=0,en_cw_rate=3.5,en_cw_amount=11,
        en_cw_lock=0,en_cw_type=3,en_gw_type=1,en_gw_invert=1,en_gw_rate=0,en_gw_wind=-3,en_gw_amount=0})
    assert(independent[65]==11 and independent[66]==3 and independent[67]==0 and independent[69]==3.5)
    assert(independent[76]==0 and independent[81]==0 and independent[82]==1 and independent[83]==-3)
    assert(independent[85]==0 and independent[91]==1)
    local seed=b[1][2]
    assert(#seed==9 and math.abs(seed[7]-.3)<1e-6 and seed[8]==.9 and seed[9]==2)
    assert(b[#b-1][1]=="energy_spread" and b[#b-1][2][3]==1)
    local c,d=energy({en_shape=2,en_start=70,en_end=10},true)
    assert(c[1]==641 and c[2]==319 and #d==1)
    local e,f=energy({en_shape=4,en_n=4,en_path={0,0,3,0,3,0,3,4},en_expand=0,
        en_style=2,en_speed=-2,en_phase=.25,en_fork=130})
    assert(e[1]==641 and e[2]==319 and #f==1 and e[29]==3 and e[8]==-1.25)
    assert(e[36]==1.3 and math.abs(e[39]-3/7)<1e-6 and e[43]==1)
    for mode=0,9 do
        local v=energy({en_shape=0,en_style=1,en_noise=mode,en_detail=35,en_direction=90})
        assert(v[40]==math.max(1,mode) and (v[13]>0)==(mode>1))
        assert(math.abs(v[44]-.35)<1e-6 and math.abs(v[48]-math.pi/2)<1e-6)
    end
    local custom=energy({en_noise=2,en_manual=1,en_manual_warp=31,en_manual_fork=160,
        en_manual_size=58,en_manual_detail=25,en_warp=81,en_fork=100})
    assert(custom[13]==31 and custom[14]==58 and custom[36]==1.6 and custom[44]==.25)
    local inherited=energy({en_noise=2,en_manual=0,en_manual_fork=160,en_fork=110})
    assert(inherited[36]==1.1)
    local freeze={en_shape=0,en_style=2,en_speed=0,en_phase=.25,en_fork=0}
    local g,h=energy(freeze,false,1),energy(freeze,false,10)
    assert(g[8]==.25 and h[8]==g[8] and h[36]==0)
    local i,j=energy({en_shape=1,en_glow=0,en_core=0})
    assert(#j==1 and i[10]==0 and i[12]==0)
end
do
    local lib=require("aul2box")
    local function area(x,y,z)
        return (y[1]-x[1])*(z[2]-x[2])-(z[1]-x[1])*(y[2]-x[2])
    end
    for shape,count in ipairs({24,6,4,48,24,24,24}) do
        local pieces=lib.split_geometry(961,541,shape-1,6,4,123)
        assert(#pieces==count)
        local total=0
        for _,p in ipairs(pieces) do
            for i=1,#p.verts,3 do
                total=total+math.abs(area(p.verts[i],p.verts[i+1],p.verts[i+2]))/2
            end
            for _,v in ipairs(p.verts) do
                assert(math.abs(v[1]+p.x+480.5-961*v[4])<1e-6)
                assert(math.abs(v[2]+p.y+270.5-541*v[5])<1e-6)
            end
        end
        assert(math.abs(total-961*541)<1e-5,"piece coverage "..shape)
    end
    local function coverage(part)
        local sum=0
        for i=1,#part.verts,3 do
            local a,b,c=unpack(part.verts,i,i+2)
            sum=sum+math.abs(area(a,b,c))*.5
        end
        return sum
    end
    for shape=7,12 do
        local tiles=lib.split_geometry(961,541,shape,6,4,3)
        assert(#tiles==24)
        for _,p in ipairs(tiles) do
            local covered=coverage(p)
            assert(covered>0 and covered<p.w*p.h)
            for _,v in ipairs(p.verts) do
                assert(math.abs(v[1]+p.x+480.5-961*v[4])<1e-6)
                assert(math.abs(v[2]+p.y+270.5-541*v[5])<1e-6)
            end
        end
    end
    local function single(shape,opts)
        return lib.split_geometry(300,180,shape,1,1,1,opts)[1]
    end
    local circle=single(7)
    for i=2,#circle.verts,3 do
        local v=circle.verts[i]
        assert(math.abs(v[1]^2+v[2]^2-90^2)<1e-5)
    end
    assert(math.abs(coverage(circle)/(math.pi*90^2)-1)<.005)
    assert(math.abs(coverage(single(8))/(math.pi*150*90)-1)<.005)
    assert(coverage(single(9))==27000 and coverage(single(9,{size=50}))==6750)
    assert(#single(10,{sides=7}).verts==42 and #single(11,{sides=7}).verts==21)
    assert(coverage(single(10,{inner=70}))>coverage(single(10,{inner=30})))
    assert(coverage(single(12,{corner=90}))<coverage(single(12,{corner=10})))
    assert(math.abs(single(11,{angle=90}).verts[2][1]-90)<1e-5)
    local function checkPiece(shape,spacing,diagonal,filter)
        local tile,centers=sample(),{}
        tile.w,tile.h,tile.ox,tile.oy=300,180,80,20
        tile.index,tile.num=2,6
        tile.getinfo=function(k)
            if k=="filter" then return filter end
            if k=="image_max" then return 8192,8192 end
        end
        local draws,resolves=0,0
        tile.drawpoly=function(v,k)
            if k==4 then
                assert(#v==4 and v[1][4]==0 and v[3][4]==1)
                resolves=resolves+1
            else
                assert(k==3 and #v>=3)
                draws=draws+1
            end
        end
        tile.multiobject=function(n,fn)
            assert(not filter and n==2)
            tile.num=n
            for i=0,n-1 do
                tile.index=i
                fn()
                centers[i+1]={tile.ox-tile.cx,tile.oy-tile.cy}
            end
            tile.index,tile.num=2,6
        end
        run("pieces",tile,{pc_shape=shape,pc_x=1,pc_y=1,pc_dist=spacing,pc_diag=diagonal})
        assert(tile.ox==80 and tile.oy==20 and tile.cx==0 and tile.cy==0)
        assert(tile.index==2 and tile.num==6)
        assert(draws==((shape==3 and not filter) and 2 or 1))
        assert(resolves==(spacing==100 and shape==3 and 0 or draws))
        return centers
    end
    for _,d in ipairs({0,1,2}) do
        local close=checkPiece(3,100,d,false)
        local open=checkPiece(3,150,d,false)
        for i=1,2 do
            assert(close[i][1]==80 and close[i][2]==20)
            assert(open[i][1]==80+(d==2 and -1 or 1)*(i==1 and 25 or -25))
            assert(open[i][2]==20+(i==1 and -15 or 15))
        end
    end
    checkPiece(3,150,0,true)
    for shape=7,12 do
        checkPiece(shape,100,0,false)
        checkPiece(shape,100,0,true)
    end
    local o,n=sample(),0
    o.w,o.h,o.ox,o.oy=960,540,10,-5
    o.multiobject=function(count,fn)
        for i=0,count-1 do o.index=i; fn() end
    end
    o.drawpoly=function(v,k) assert(#v%3==0 and k==3); n=n+1 end
    run("pieces",o,{pc_shape=4,pc_aa=0})
    assert(n==24 and o.ox==10 and o.oy==-5)
    for _,width in ipairs({422,423}) do
        local tile,aligned=sample(),0
        tile.w,tile.h,tile.screen_w,tile.screen_h=width,width,960,540
        tile.multiobject=function(count) assert(count==24) end
        tile.draw=function() aligned=aligned+1 end
        tile.setoption=function(key,dst,w,h)
            if dst=="tempbuffer" then assert(w==424 and h==424) end
        end
        run("pieces",tile,{pc_shape=4})
        assert(aligned==width%2)
    end
    for pattern=0,3 do
        for _,angle in ipairs({0,17,90}) do
            local function tess(gap)
                local area=0
                for _,p in ipairs(lib.split_geometry(641,359,13,6,4,1,{pattern=pattern,tilt=angle,gap=gap})) do
                    area=area+coverage(p)
                end
                return area
            end
            local full=tess(0)
            assert(math.abs(full-641*359)<0.01,"incomplete tessellation "..pattern.." "..angle.." "..full)
            assert(tess(3)<full and tess(3)>full*.65)
        end
    end
    local graph=lib.plexus_graph(.5)
    local function point(i) return i%2,math.floor(i/2),0,1,1,1,1 end
    graph.link(1,2,.75); graph.link(2,3,1)
    assert(graph.draw(o,point)==0)
    graph.link(3,1,1)
    o.drawpoly=function(v,k) assert(#v==3 and k==3 and v[1][7]==.375) end
    assert(graph.draw(o,point)==1)
    for _,opt in ipairs({{0,1,374,175,-67,20},{1,1,374,175,67,-20},{2,1,376,175,0,0},
                           {0,0,240,135,0,0},{0,1,240,135,0,0,true}}) do
        local s=sample()
        s.w,s.h,s.cx,s.cy=240,135,7,-4
        local w,h=s.w,s.h
        s.getinfo=function(k)
            if k=="filter" then return opt[7] or false end
            if k=="image_max" then return 4096,4096 end
        end
        s.clearbuffer=function(_,x,y) w,h=x,y end
        s.pixelshader=function(name,_,src,c)
            assert(name=="ps_pixel_stretch" and src=="object" and c[1]==240 and c[2]==135)
        end
        run("stretch",s,{st_mode=1,st_amt=52,st_pos=10,st_ang=-16,st_side=opt[1],st_expand=opt[2]})
        assert(w==opt[3] and h==opt[4] and s.cx==7+opt[5] and s.cy==-4+opt[6],w.."x"..h)
    end
    for _,t in ipairs({0,.01,.81,.8334,1.64}) do
        local s,covered=sample(),{}
        s.time=t
        s.drawpoly=function(verts,kind)
            assert(kind==3)
            for i=1,#verts,3 do
                local a,b,c=verts[i],verts[i+1],verts[i+2]
                for k,p in ipairs({{-479,-269},{479,-269},{479,269},{-479,269}}) do
                    if not covered[k] then
                        local u,v,w=area(a,b,p),area(b,c,p),area(c,a,p)
                        covered[k]=(math.min(u,v,w)>=0 or math.max(u,v,w)<=0)
                    end
                end
            end
        end
        run("tunnel",s,{tn_w=960,tn_h=540,tn_rad=120,tn_fov=110,tn_segz=4,tn_emit=0})
        for i=1,4 do assert(covered[i],"near wall missing at "..t) end
    end
    for _,phase in ipairs({.001,.5,.999,1.001,1.999,2.001}) do
        for _,direct in ipairs({1,2}) do
            local s,lo,hi=sample(),1e6,-1e6
            s.time=phase
            s.getoption=function(k) if k=="camera_param" then return {x=0,y=0,z=-1024} end end
            s.drawpoly=function(verts,kind)
                assert(kind==3)
                for _,p in ipairs(verts) do
                    if direct==1 then lo=math.min(lo,p[3])
                    else
                        assert(math.abs(p[1])<500 and math.abs(p[2])<290)
                        hi=math.max(hi,math.abs(p[1]),math.abs(p[2]))
                    end
                end
            end
            run("tunnel",s,{tn_w=960,tn_h=540,tn_rad=120,tn_fov=110,tn_segz=4,tn_fspd=1,
                tn_emit=0,tn_cam3d=direct,tn_draw=1,tn_wamp=0,tn_jit=0})
            assert(direct==1 and lo<=-1024 or direct==2 and hi>=269,phase.." "..lo.." "..hi)
        end
    end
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
    for _,div in ipairs({2,35,64,144,160}) do
        for _,gpu in ipairs({true,false}) do
            local o=sample()
            local count,area,tip,passes,uvMoved=0,0,0,0,false
            o.getpixel=function() return 1280,720 end
            o.pixelshader=gpu and function(name,_,_,cb)
                assert(name=="ps_mot_sv_shade" and cb[3]==2 and math.abs(cb[11]-.0833)<1e-7)
                passes=passes+1
            end or nil
            o.drawpoly=function(v,n)
                assert(n==3 and #v%3==0 and #v<=16380)
                count=count+#v
                for j=1,#v,3 do
                    local a,b,c=v[j],v[j+1],v[j+2]
                    local det=(b[1]-a[1])*(c[2]-a[2])-(c[1]-a[1])*(b[2]-a[2])
                    assert(det>0,"inverted vortex triangle")
                    area=area+det*.5
                end
                for _,q in ipairs(v) do
                    tip=math.max(tip,q[3])
                    assert(q[4]>=-1e-6 and q[4]<=1.000001 and q[5]>=-1e-6 and q[5]<=1.000001)
                    if math.abs((q[4]-.5)*1280-q[1])>.001 then uvMoved=true end
                end
            end
            run("scroll",o,{sv_mode=2,sv_prog=55,sv_tw=70,sv_rad=120,sv_corr=40,sv_div=div,sv_shd=0})
            assert(passes==(gpu and 1 or 0) and count==div*div*6 and math.abs(tip-594)<1e-6)
            assert(math.abs(area-1280*720)<1e-4 and (div==2 or uvMoved~=gpu))
        end
    end
    for mode=0,1 do
        local function first(options)
            local o,count,scale,radius=sample(),0
            o.frame,o.time,o.screen_w,o.screen_h=0,0,1280,720
            o.getpixel=function() return 1280,720 end
            o.draw=function(x,y,_,s) count=count+1; scale=s; radius=math.sqrt(x*x+y*y) end
            options.dm_mode,options.dm_loop=mode,0
            run("burst",o,options)
            assert(count==32)
            return scale,radius
        end
        local zoom,r=first({})
        assert(zoom>0 and zoom<1 and r>0)
        zoom,r=first({dm_radius=0,dm_size=100})
        assert(zoom==1 and r==0)
    end
    for _,time in ipairs({0,1.5,8.75,100}) do
        local o,count,radii=sample(),0,{}
        o.time,o.screen_w,o.screen_h=time,960,540
        o.draw=function(x,y,z,s,a)
            local r=math.sqrt(x*x+y*y)
            assert(r<=270 and a>0 and a<=1)
            count=count+1
            if count%32==1 then radii[#radii+1]=r end
        end
        run("burst",o,{dm_mode=1})
        assert(count==96 and radii[1]~=radii[2] and radii[2]~=radii[3])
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
    local pcm={-32768,16384,32767}
    local unit=lib.unit_pcm(pcm,2)
    assert(#unit==2 and unit[1]==-1 and unit[2]==0.5 and pcm[2]==16384)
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
    if name=="ps_bidir_mls_morph" then
        num=cb[3]
        assert(#cb==156)
        for i=153,156 do assert(type(cb[i])=="number" and cb[i]==cb[i]) end
    end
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
do
    local function parts(id, shape, nx, ny, opts)
        local o=sample()
        o.id,o.layer,o.effect_id,o.w,o.h=id,3,41,240,120
        local positions={}
        o.multiobject=function(n,render)
            o.num=n
            for i=n-1,0,-1 do
                o.index,o.rz=i,0
                render()
                run("body",o,opts)
                positions[i+1]={o.ox,o.oy,o.rz}
            end
        end
        run("pieces",o,{pc_shape=shape,pc_x=nx,pc_y=ny,pc_aa=0,pc_dist=100})
        return positions
    end
    local function count(w)
        local n=0
        for k,s in pairs(w.specs) do
            assert(k==s.id and w.last_states[k])
            n=n+1
        end
        return n
    end
    run("world",sample(),{world_id=7,grav_y=0,slope_n=0,debug_mode=0})
    local shared=_AUL2_BUS.phys2d[7]
    local runs,step=0,shared.step_fn
    shared.step_fn=function(...) runs=runs+1; return step(...) end
    local base=parts(100,0,2,1,{p2_world_id=7})
    assert(runs==1 and count(shared)==2 and base[1][1]==-60 and base[2][1]==60)
    local burst=parts(100,0,2,1,{p2_world_id=7,p2_radial=120,p2_twist=120})
    assert(runs==2 and burst[1][1]<-60 and burst[2][1]>60 and burst[1][3]~=burst[2][3])
    local other=sample()
    other.id,other.layer,other.effect_id=200,3,41
    run("body",other,{p2_world_id=7,p2_btype=1,p2_auto=0,p2_cw=20,p2_ch=20})
    assert(count(shared)==3,"another object replaced a piece on the same layer")
    local impact=parts(100,0,2,1,{p2_world_id=7,p2_radial=-180})
    assert(impact[1][1]<=-69 and impact[2][1]>=69,"missing contact with static obstacle")
    local triangles=parts(100,3,2,1,{p2_world_id=7})
    assert(count(shared)==5 and triangles[1][1]~=triangles[2][1])
    parts(100,0,2,1,{p2_world_id=7})
    assert(count(shared)==3,"obsolete pieces retained")
    -- Verify that the first draw submits the full batch to the existing native ABI.
    local saved,submitted,steps=B.core,{},0
    local nat={phys2d_create=function() return 101 end,phys2d_add_plane=function() end,
        phys2d_destroy=function() end,
        phys2d_add_body=function(h,id,kind,shape,x,y,sx,sy,rz)
            assert(h==101 and kind==1 and sx>0 and sy>0)
            for _,v in ipairs({id,x,y,rz,0,0,0}) do submitted[#submitted+1]=v end
        end,
        phys2d_step=function() steps=steps+1 end,
        phys2d_get_bodies=function() return submitted,#submitted/7 end}
    B.core=function() return nat end
    local grid=parts(300,0,20,20,{p2_world_id=8})
    B.core=saved
    assert(#grid==400 and steps==1 and #submitted==2800 and count(_AUL2_BUS.phys2d[8])==400)
end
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
run("particle",o,{p_defer=1,p_pattern=1,p_count=8,p_stagger=0})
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
        run("particle",h,{p_defer=1,p_pattern=1,p_count=8,p_stagger=0})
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

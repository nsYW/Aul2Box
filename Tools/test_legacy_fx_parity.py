"""Compare selected raw V1 geometry with V2 LuaJIT output and audit each FX entry.

No code runs from the V1 tree except the explicitly listed trusted fixtures.
No decoding, pixel shader execution, or host UI is required for this test.
"""
import csv
from pathlib import Path

from check_legacy_workflows import ROUTES, SCRIPT, controls, literal
from legacy_compat import decode, sections
from test_classic_routes import run
from verify_all import LuaJITVM, _bind_host_controls, _build_mock_host_lua, find_luajit_dll, split_bundle

RECORD = SCRIPT.parent / "Docs/zh-CN/LEGACY_FX_PARITY.csv"


def check_routes(vm):
    with RECORD.open(encoding="utf-8-sig") as src:
        rows = list(csv.DictReader(src))
    ids = {r["id"] for r in rows}
    assert len(rows) == len(ids) == 106
    assert all(r["remaining"] and r["actual"] and r["legacy"] and r["change"] for r in rows)
    tested, found, old, new = 0, set(), {}, {}
    with ROUTES.open(encoding="utf-8-sig") as src:
        for r in csv.DictReader(src):
            i = r["id"]
            if i not in ids:
                continue
            p = SCRIPT.parents[1] / r["legacy_file"]
            if p.is_file():
                if p not in old:
                    old[p] = dict(sections(p, decode(p)))
                original = old[p][r["legacy_section"]]
                assert original.strip()
                assert r["legacy_section"] in next(row["legacy"] for row in rows if row["id"] == i)
            found.add(i)
            path = SCRIPT / r["current_file"]
            if path not in new:
                new[path] = dict(split_bundle(path.read_text("utf8"), path.stem))
            body = new[path][r["current_section"]]
            compiled = literal(_bind_host_controls(body))
            for alt in (False, True):
                init = controls(body, alt, r["controls"])
                case = ("obj=__aul2_make_obj(12,60,.4,2,false)\n"
                        "obj.screen_w,obj.screen_h=320,180\n"
                        "local e=setmetatable({obj=obj},{__index=_G})\n"
                        f"setfenv(assert(loadstring({literal(init)})),e)()\n"
                        f"setfenv(assert(loadstring({compiled})),e)()\n"
                        "for k,v in pairs(obj) do if type(v)=='number' then "
                        "assert(v==v and math.abs(v)<math.huge,k) end end\nreturn 'ok'")
                run(vm, case, f"FX {i}, alternate={alt}")
                tested += 1
    assert ids == found
    print(f"Checked {len(ids)} FX IDs in {len(old)} local V1 files, {tested} V2 mock runs")


def main():
    vm = LuaJITVM(find_luajit_dll(None))
    try:
        core = (SCRIPT / "aul2box.lua").read_text("utf8")
        run(vm, _build_mock_host_lua(SCRIPT) + "\npackage.preload.aul2box=assert(loadstring("
            + literal(core) + "))\nreturn 'ok'", "bootstrap")
        check_routes(vm)
        chunks = []
        for name, stem, title in [
            ("lens", "Lens.anm2", "光学波紋"),
            ("morph", "Lens.anm2", "画像モーフ"),
            ("audio", "Audio.anm2", "音声パネル"),
            ("shell", "Spectrum.obj2", "音声ビジュアライザー"),
            ("blur", "Blur.anm2", "動感ブラー"),
            ("spline", "Spline.obj2", "パスと曲線"),
            ("trackline", "Spline.obj2", "Trackingライン"),
            ("fracture", "Fracture.anm2", "燃焼と溶解"),
            ("mask", "Mask.anm2", "マスクと切り抜き"),
            ("analytic", "Mask.anm2", "解析ワイプ"),
            ("special_clip", "Mask.anm2", "特殊クリップ"),
            ("adjust", "Utility.anm2", "XY微調整"),
            ("slot", "Utility.anm2", "スロット切替"),
            ("style", "Stylize.anm2", "ランダムフィルタ"),
            ("dlt", "Lens.anm2", "四点透視"),
            ("flare", "Light.anm2", "光学フレア"),
            ("tube", "Spline.obj2", "3Dリボン"),
            ("collapse", "Fracture.anm2", "破片と崩壊"),
            ("light", "Light.anm2", "3D光源"),
            ("material", "Light.anm2", "3D材質光"),
            ("grid", "GFX.obj2", "テーブル罫線"),
            ("stars", "GFX.obj2", "動的図形"),
            ("sigil", "GFX.obj2", "魔法陣HUD"),
            ("noise", "GFX.obj2", "光学と質感"),
            ("shape", "GFX.obj2", "造形図形"),
        ]:
            path = SCRIPT / "[Aul2Box_Pack]" / ("@Aul2Box_" + stem)
            body = dict(split_bundle(path.read_text("utf8"), path.stem))[title]
            chunks.append(f"local {name}={literal(_bind_host_controls(body))}")
        with ROUTES.open(encoding="utf-8-sig") as src:
            for row in csv.DictReader(src):
                if row["id"] not in {"14", "130", "169", "48", "101", "102", "110", "112", "113", "126", "188", "354", "356", "791", "793", "794",
                                    "287", "289", "521", "586", "643", "644", "645", "646", "647", "648", "649", "650",
                                    "189", "294", "618", "659", "816", "914", "959", "963", "970",
                                    "842", "843", "846", "847", "848", "849", "850", "875", "890", "925", "1016", "1018", "1019", "1096", "1138", "1147"}:
                    continue
                path = SCRIPT.parents[1] / row["legacy_file"]
                if path.is_file():
                    if row["id"] == "959" and row["current_section"] != "光学フレア":
                        continue
                    if row["id"] == "963":
                        # Only the original four-point lookup and camera coordinate
                        # calculation are needed by the flare. Omit all media I/O.
                        source = decode(path).replace("\r", "")
                        setup = source.index("if(num2==2)then")
                        points = source[setup:source.index("--------------------描画", setup)]
                        center = source.index("local T=PL/100--i=0")
                        end = source.index("Track_x,Track_y,Track_z=o_x*ZOOM,o_y*ZOOM,0", center)
                        code = points + "\n" + source[center:source.index("\n", end)]
                        chunks.append(f"local old963={literal(code)}")
                        continue
                    old = dict(sections(path, decode(path)))[row["legacy_section"]]
                    chunks.append(f"local old{row['id']}={literal(old)}")
                    if row["id"] == "14":
                        shader = path.with_name("flat_shader.lua")
                        vec = path.with_name("Vec3.lua")
                        if vec.is_file() and shader.is_file():
                            # Scope this fixture to the pure V1 light writer.
                            lines = decode(shader).replace("\r", "").splitlines()
                            scale = next(x for x in decode(vec).splitlines() if x.startswith("Vec3.scale"))
                            clamp = [x for x in lines if x.startswith(("local function Clamp(", "local function Clamp_vec3("))]
                            start = next(i for i, x in enumerate(lines) if x.startswith("function Createlight("))
                            end = lines.index("end", start) + 1
                            code = "\n".join(["local Vec3={}", scale, "local V=Vec3", *clamp, *lines[start:end]])
                            chunks.append(f"local old14_creator={literal(code)}")
                    if row["id"] == "289":
                        # Only the frame-count conversion is needed. Do not load
                        # the V1 renderer or any of its external modules.
                        source = decode(path).replace("\r", "")
                        start = source.index("u0=math.floor(obj.framerate*LINE_R_S_T*.01)")
                        formula = source[start:source.index("LINE_R_S_T=nil", start)]
                        chunks.append(f"local old_precision={literal(formula)}")
        print(run(vm, "\n".join(chunks) + "\n" + CASES, "legacy FX numerical comparisons"))
    finally:
        vm.close()


CASES = r"""
local ffi=require("ffi")
local B=require("aul2box")
local cb,shader
B.bind=function(o) return o end
B.render.final_pixel=function(o,name,target,src,constants) cb=constants;shader=name end
local function exec(code,env)
    env.obj=obj
    setfenv(assert(loadstring(code)),setmetatable(env,{__index=_G}))()
end
local checks=0
local function close(x,y)
    assert(math.abs(x-y)<1e-5, checks.." check "..tostring(x).." vs "..tostring(y))
    checks=checks+1
end
local function setup()
    obj=__aul2_make_obj(30,60,1,2,false)
    obj.w,obj.h=40,20
    obj.load=function() return true end
    obj.getpixel=function(x,y,mode)
        if not x then return 40,20 end
        if mode=="yc" then return 4096,0,0,4096 end
        return 0xffffff,1
    end
    obj.getvalue=function(k,t)
        if k=="zoom" then return 100 end
        return obj[k] or 0
    end
    obj.getinfo=function() return false end
end
local function geometry(code,options)
    setup()
    local v={}
    obj.drawpoly=function(batch,n,alpha)
        for _,p in ipairs(batch) do v[#v+1]=p end
    end
    exec(code,options)
    return v
end
local function fall(angle,spin)
    return geometry(collapse,{family_mode=4,cf_order=4,cf_size=10,cf_noise=0,cf_z=100,
        cf_delay=1000,cf_axis=angle,cf_rx={0,0},cf_ry={0,0},cf_rz={spin,spin}})
end
local g=fall(0,0)
assert(#g==32)
close(g[1][3],0);close(g[17][3],-100);close(g[17][2],240)
local rot=fall(180,90)
close(rot[1][3],0);close(rot[17][3],-100);close(rot[17][1],10)
if old354 then
    -- Recompose each original local quad and its draw transform. Ignore the
    -- transparent dummy draw, which only warms the old host's tempbuffer.
    local function compare_fall(mode,axis,tm,rev,freeze,seed)
        setup()
        local function configure()
            obj.w,obj.h,obj.time,obj.totaltime=97,64,tm,3
            obj.track0,obj.track1,obj.track2,obj.track3=21,axis,-38,137
            obj.check0=rev
        end
        configure()
        local old,new={},{}
        local quad,texw,texh
        obj.setoption=function(k,v,w,h)
            if k=="dst" and v=="tmp" and not texw then texw,texh=w,h end
        end
        obj.load=function() obj.w,obj.h=texw,texh end
        obj.copybuffer=function() end
        obj.drawpoly=function(...) quad={...} end
        obj.draw=function(tx,ty,tz,zoom,opacity,rx,ry,rz)
            if tx==nil or opacity==0 then return end
            rx,ry,rz=math.rad(rx or 0),math.rad(ry or 0),math.rad(rz or 0)
            for k=0,3 do
                local x,y=quad[3*k+1],quad[3*k+2]
                local a=x*math.cos(rz)-y*math.sin(rz)
                local b=x*math.sin(rz)+y*math.cos(rz)
                local z=-a*math.sin(ry)
                old[#old+1]={tx+a*math.cos(ry),ty+b*math.cos(rx)-z*math.sin(rx),
                    tz+b*math.sin(rx)+z*math.cos(rx),quad[13+k*2]/texw,quad[14+k*2]/texh}
            end
        end
        exec(old354,{acc=27,z=90,para=41,bure=29,x_ran={-13,37},y_ran={-17,21},z_ran={-7,16},
                     pat=mode,freeze=freeze,ran=seed})
        setup()
        configure()
        obj.drawpoly=function(batch,n)
            assert(n==4 and #batch<=4096)
            for _,v in ipairs(batch) do new[#new+1]=v end
        end
        exec(collapse,{family_mode=4,cf_size=21,cf_axis=axis,cf_dir=-38,cf_delay=137,cf_order=mode,
                       cf_gravity=135,cf_scatter=41,cf_noise=29,cf_z=90,cf_rx={-26,74},cf_ry={-34,42},
                       cf_rz={-14,32},cf_freeze=(freeze[1] or 0)/1000,cf_resume=(freeze[2] or 0)/1000,
                       cf_reverse=rev and 1 or 0,cf_seed=seed})
        close(#old,#new)
        for i,p in ipairs(old) do for j=1,5 do close(p[j],new[i][j]) end end
    end
    for m=0,5 do
        for _,angle in ipairs({0,33,90,123,180,253,270,315,360,-90,-143,-270,-330}) do
            compare_fall(m,angle,2.8,false,{},0)
            compare_fall(m,angle,.42,true,{270,1020},8)
            compare_fall(m,angle,1.6,false,{550},138)
        end
    end
end
local pipe=geometry(tube,{orb_type=3,shape_mode=1,tube_sides=6,divisions=16,ft_radius=35,ft_span=4})
assert(#pipe==576)
close(pipe[1][1],35);close(pipe[1][3],0);close(pipe[3][3],4)
local wavepipe=geometry(tube,{orb_type=3,shape_mode=1,tube_sides=6,divisions=16,
    ft_radius=35,ft_span=4,ft_axes="x",ft_wave=15,ft_speed=1,ft_subaxes="z",ft_sub=20,ft_subspeed=2})
close(wavepipe[1][1],35+15*math.sin(1));close(wavepipe[1][3],20*math.sin(2))
local ring=geometry(tube,{orb_type=5,shape_mode=1,tube_sides=6,divisions=16,
    ft_radius=35,ft_span=400,ft_noise=75,ft_fog=100,ft_begin=0,ft_fog_width=10,ft_tint=0xff0000})
for i=0,5 do for j=1,3 do close(ring[1+i*96][j],ring[92+i*96][j]) end end
assert(ring[1][1]~=235)
if old112 and old113 then
    local function cast_tube(legacy,kind,rate,both,scheme,direct,depth)
        setup()
        obj.x,obj.y,obj.z=17,-31,103
        obj.rx,obj.ry,obj.rz=33,18,21
        obj.track0,obj.track1,obj.track2,obj.track3=97,-12,31,24
        obj.check0=kind~=4
        obj.getoption=function(k)
            if k=="camera_param" then return {x=14,y=33,z=-1056,tx=26,ty=86,tz=-30} end
        end
        obj.rand=function(lo,hi,key,t) return math.floor(lo+(hi-lo)*((key*29+t*13)%101)*.01) end
        obj.interpolation=function(u,...)
            local i,j=2,3
            if select('#',...)==12 then i,j=5,9 end
            local x,y=select(i,...),select(j,...)
            return x+(y-x)*u
        end
        local palette={0x2dbb94,0x961520,0xdcd226}
        local tint=0x44b228
        local depth_params=depth and {123,3,33,2,41,1,0x43ead0,0x894322} or nil
        local interval=direct or (rate>0 and 100/rate or 0)
        local start=depth=="offset" and -113 or 15
        local signed_fog=(depth=="external" or depth=="local") and -73 or 73
        local function rgb(c,g,b)
            if g then return {c,g,b} end
            if type(c)=="table" then return unpack(c) end
            return math.floor(c/65536),math.floor(c/256)%256,c%256
        end
        local geom,dots={},{}
        obj.draw=function(...) dots[#dots+1]={...} end
        if legacy then
            local cr,cg,cb
            local function set_color(a,b,c) cr,cg,cb=rgb(c) end
            obj.load,obj.putpixel=set_color,set_color
            obj.effect=function(name,k1,v1,k2,col,k3,strength)
                local r,g,b=rgb(col)
                local t=strength*.01
                cr,cg,cb=cr+(r-cr)*t,cg+(g-cg)*t,cb+(b-cb)*t
            end
            obj.drawpoly=function(...)
                local t={...}
                for i=1,9,3 do
                    geom[#geom+1]={t[i],t[i+1],t[i+2],cr/255,cg/255,cb/255,t[21]}
                end
            end
            if kind==3 then
                exec(old112,{rand=obj.rand,Pnum={6,17},color=palette,seed=42,fade=1,fog=1,fogcolor=tint,
                    fade_dist=930,fade_spd=350,alpharand=54,both=both,time=interval,
                    wave={37,1.5,direct and -122.3 or 92},point=5})
            else
                exec(old113,{rand=obj.rand,RGB=rgb,dn={6,16},c_l=palette,p_t=scheme,f_g=signed_fog,
                    f_t={start,140},f_l=tint,w_e={11,3,1,"rRXx"},s_e={26,2,4,"yz"},
                    rdss={42,interval},o_t=51,DepthParam=depth_params})
            end
        else
            obj.drawpoly=function(batch,k) assert(k==3);for _,p in ipairs(batch) do geom[#geom+1]=p end end
            exec(tube,{orb_type=kind,shape_mode=1,divisions=16,tube_sides=6,ft_span=-12,ft_radius=97,
                ft_noise=31,twist_deg=24,ft_seed=42,ft_rate=rate,ft_pattern=1,ft_scheme=scheme,
                ft_opacity_noise=54,ft_center=both,ft_dot=5,ft_offset=51,ft_fog_width=140,
                ft_fog=kind==3 and 100 or signed_fog,ft_tint=tint,ft_begin=kind==3 and 930 or start,
                ft_dof=depth=="local" and depth_params or {},DepthParam=depth=="external" and depth_params or nil,
                ft_direct=direct and 1 or 0,ft_interval=direct,ft_wave_step=kind==3 and direct and 1 or 0,ft_stride=-122.3,
                ft_alpha=kind==3 and 1 or 0,ft_decay=350,ft_wave=kind==3 and 37 or 11,
                ft_speed=kind==3 and 1.5 or 1,ft_axes=kind==3 and "r" or "rRXx",
                ft_freq=kind==3 and 16*.92/(2*math.pi) or 3,ft_sub=kind==3 and 0 or 26,
                ft_subfreq=2,ft_subspeed=4,ft_subaxes="yz",
                ribbon_cols={{col=palette[1]},{col=palette[2]},{col=palette[3]}}})
        end
        return geom,dots
    end
    for _,args in ipairs({{3,0,0,0},{3,0,1,0},{3,1,0,0},{3,2,1,0},
                          {4,1,0,0},{4,1,0,1.4},{4,1,0,2.75},{5,2,0,3.5},{5,2,0,4},
                          {3,1,0,0,0},{3,2,1,0,313.47},{4,1,0,2.4,21.53,"offset"},
                          {4,1,0,1.5,78.9,"external"},{5,2,0,3.75,80.3,"local"}}) do
        local before,p=cast_tube(true,unpack(args))
        local after,q=cast_tube(false,unpack(args))
        -- V1 SimpleTube also emits a zero-area strip: t[n] and t[1] are the same column.
        assert(#after==576 and #before==(args[1]==3 and 672 or 576))
        if #before>#after then
            for i=577,672,6 do for j=1,3 do
                close(before[i][j],before[i+1][j]);close(before[i+4][j],before[i+5][j])
            end end
        end
        assert(#p==#q and #q==(args[1]==3 and 102 or 0))
        for i,v in ipairs(after) do for j=1,7 do close(v[j],before[i][j]) end end
        for i,v in ipairs(q) do for j=1,8 do close(v[j],p[i][j]) end end
    end
end
local media=geometry(spline,{family_mode=2,tl_draw=3,tl_mode=1,tl_pts={-50,0,50,0},tl_npts=2,
    tl_width=100,tl_height=20,tl_widths={100,25,50},tl_depths={3,11},tl_tie="test.png"})
close(media[1][3],3);close(media[#media-1][3],11)
close(math.abs(media[1][2]/media[#media-1][2]),2)
setup()
obj.layer=3
exec(light,{l3_action=0,l3_legacy=1,l3_rad=100,l3_fall=1200,l3_int=100,l3_col=0xffffff})
close(_G.LightObject[3][1].falloff_dist,1300)
exec(light,{l3_action=1,l3_legacy=1})
assert(#_G.LightObject[3]==0)
_G.TDO={1}
exec(light,{l3_action=2,l3_legacy=1})
assert(_G.TDO==nil)
if old14 and old14_creator then
    -- Use the V1 table writer itself, including its vector scaling helper.
    local function compare(old,new)
        assert(#old==#new)
        for i,p in ipairs(old) do
            for _,key in ipairs({"rgb","pos"}) do
                for j=1,3 do close(p[key][j],new[i][key][j]) end
            end
            for _,key in ipairs({"intensity","radius","falloff_dist","outer_angle","inner_angle"}) do
                close(p[key],new[i][key])
            end
        end
    end
    setup()
    local env={LightObject={},RGB=function(c) return math.floor(c/65536)%256,math.floor(c/256)%256,c%256 end}
    exec(old14_creator,env)
    for _,count in ipairs({1,3,23}) do
        for _,cfg in ipairs({{0,0,0,0},{100,100,1200,0xffffff},{300,5000,8000,0x921fcd},{117,4321,1,0x4372ac}}) do
            obj.layer,obj.num=5,count
            local old,new=env.LightObject[5],_G.LightObject[5]
            for i=1,count do
                obj.index=i-1
                obj.track0,obj.track1,obj.track2,obj.check0=cfg[1],cfg[2],cfg[3],false
                obj.x,obj.y,obj.z,obj.ox,obj.oy,obj.oz=13*i,-5*i,i*.3,-31,3.25,9
                env.col=cfg[4]
                exec(old14,env)
                exec(light,{l3_action=0,l3_kind=0,l3_legacy=1,l3_vis=0,l3_int=cfg[1],
                            l3_rad=cfg[2],l3_fall=cfg[3],l3_col=cfg[4]})
                if i<count then assert(old==env.LightObject[5] and new==_G.LightObject[5]) end
            end
            compare(env.LightObject[5],_G.LightObject[5])
            close(_G._AUL2_BUS.lights3d.slots[1].falloff,cfg[3])
            close(_G._AUL2_BUS.lights3d.slots[1].radius,cfg[2])
        end
        obj.check0=true
        exec(old14,env)
        exec(light,{l3_action=1,l3_legacy=1})
        compare(env.LightObject[5],_G.LightObject[5])
    end
    -- Crossing a frame, deleting a layer or clearing the bus must invalidate
    -- any incomplete split. Neither branch may publish a partial light.
    for _,op in ipairs({0,1,2}) do
        obj.layer,obj.index,obj.num=5,0,2
        exec(light,{l3_action=0,l3_legacy=1,l3_vis=0})
        if op==0 then
            obj.frame=obj.frame+1
            obj.originframe=1001
        else
            exec(light,{l3_action=op,l3_legacy=1})
        end
        obj.index=1
        exec(light,{l3_action=0,l3_legacy=1,l3_vis=0})
        assert(not _G.LightObject[5] or #_G.LightObject[5]==0)
    end
end
if old130 then
    local function reset(old,hide,mute)
        setup()
        local fontsize,text
        obj.setfont=function(_,px) fontsize=px end
        obj.load=function(kind,s) text=s or kind end
        obj.track0,obj.check0=hide,mute==1
        if old then
            local env={TDO={1}}
            exec(old130,env)
            assert(env.TDO==nil)
        else
            _G.TDO={1}
            exec(light,{l3_action=2,l3_hide_src=hide,l3_legacy=1,l3_message=1-mute})
            assert(_G.TDO==nil and next(_G.LightObject)==nil and next(_G._AUL2_BUS.lights3d.slots)==nil)
        end
        return obj.alpha,fontsize or 0,text~=nil
    end
    for hide=0,1 do for mute=0,1 do
        local a,b,c=reset(true,hide,mute)
        local d,e,f=reset(false,hide,mute)
        close(a,d);close(b,e);assert(c==f)
    end end
end
if old169 then
    local original=B.render.effect
    local function panel(old,rec,layer,font,size,lite,tint)
        setup()
        obj.layer=5
        obj.w,obj.h=1920,1080
        local list,effects,kind,col,width={},{}
        obj.setfont=function(_,px,style,c) close(px,font);close(style,0);close(c,tint) end
        obj.copybuffer=function(a,b)
            assert(a=="object" and b=="framebuffer")
            kind="framebuffer"
        end
        obj.load=function(k,s,c,v)
            col,width=c,v
            if k=="figure" then kind=s elseif k=="framebuffer" then kind=k else kind="text" end
        end
        obj.draw=function(x,y,z,zoom,alpha)
            list[#list+1]={kind,x or 0,y or 0,col or 0,width or 0,alpha or 1}
        end
        obj.effect=function(name,...) effects[#effects+1]={name,...} end
        B.render.effect=function(o,...) obj.effect(...) end
        local st={["layer"..layer]=rec}
        if old then
            obj.track0,obj.track1,obj.track2,obj.track3=font,size,layer,lite
            obj.check0=true
            exec(old169,{ST=st,color=tint,RGB=function(r,g,b)
                return math.floor(r)*65536+math.floor(g)*256+math.floor(b)
            end})
        else
            _G.ST=st
            exec(material,{m3_mode=1,m3_info=1,m3_layer=layer,m3_font=font,m3_chip=size,
                           m3_lite=lite,m3_tint=tint})
            _G.ST=nil
        end
        return list,effects
    end
    for _,layer in ipairs({1,100}) do
        for _,pair in ipairs({{18,100},{85,12},{300,1000}}) do
            for lite=0,1 do for _,dist in ipairs({145,900}) do
                local rec={x=-116,y=92,size=145,distance=dist,data={
                    light1={R=14.25,G=88.72,B=246},ambient={R=20,G=12,B=87},
                    emissive={R=245,G=4,B=224},specular={R=4,G=55,B=129}}}
                local a,c=panel(true,rec,layer,pair[1],pair[2],lite,0x395b21)
                local b,d=panel(false,rec,layer,pair[1],pair[2],lite,0x395b21)
                assert(#a==#b and #c==#d and #d==3*(1-lite))
                for i,v in ipairs(a) do
                    assert(v[1]==b[i][1])
                    if v[1]~="framebuffer" then for j=2,6 do close(v[j],b[i][j]) end end
                end
                if lite==0 then
                    assert(c[1][1]=="マスク" and d[1][1]=="クリッピング")
                    local rect=d[1]
                    local function edge(v,n) return math.floor(math.max(0,math.min(n,v))+.5) end
                    local r,x,y=c[1][5]/2,c[1][7],c[1][9]
                    close(rect[3],edge(960+x-r,1920))
                    close(rect[5],1920-edge(960+x+r,1920))
                    close(rect[7],edge(540+y-r,1080))
                    close(rect[9],1080-edge(540+y+r,1080))
                    close(b[1][2],(rect[3]-rect[5])/2);close(b[1][3],(rect[7]-rect[9])/2)
                    for i=2,3 do
                        assert(c[i][1]==d[i][1])
                        for j=3,#c[i],2 do close(c[i][j],d[i][j]) end
                    end
                end
            end end
        end
    end
    B.render.effect=original
    -- A missing V1 ST table may resolve a V2 layer from this frame. If the
    -- scene changes, label the fallback instead of reusing stale colors.
    setup()
    obj.layer,obj.scene_id=2,4
    obj.x,obj.y,obj.ox,obj.oy=-100,40,0,0
    exec(material,{m3_source=1,m3_flcol=0x3a4457,m3_amb=50})
    obj.layer=3
    local chips={}
    obj.load=function(k,_,c) if k=="figure" then chips[#chips+1]=c end end
    local opts={m3_info=1,m3_layer=2,m3_lite=1,m3_chip=32,m3_font=0}
    exec(material,opts)
    close(chips[1],0x3a4457);close(chips[2],0x7f7f7f)
    obj.scene_id=5
    local unavailable
    obj.load=function(k,t) if k=="text" then unavailable=t end end
    opts.m3_font=18
    exec(material,opts)
    assert(unavailable and unavailable:find("#2 : N/A",1,true))
end
setup()
local disks={}
B.render.pixel=function(o,name,target,src,params)
    if name:find("slice_ring_hdr",1,true) then disks[#disks+1]=params[11] end
end
obj.multiobject=function(n,proc)
    for i=0,n-1 do obj.index=i;proc() end
end
exec(mask,{family_mode=2,wipe_type=5,wipe_count=4,ring_parts=1,ring_vary=0})
assert(#disks==4)
close(disks[1],10);close(disks[4],0)
exec(grid,{tb_erase_n=0,tb_extra_erasers={{-100,-100,100,100},{-100,100,100,-100}}})
local buffer=ffi.new("uint8_t[?]",40*20*4)
ffi.fill(buffer,40*20*4,255)
local function uv(opts)
    setup()
    obj.getpixeldata=function() return buffer,40,20 end
    obj.copybuffer=function() return true end
    local calls=0
    obj.effect=function() calls=calls+1;obj.ox=1337 end
    obj.ox=25
    local verts={}
    obj.drawpoly=function(list,n,alpha)
        for _,p in ipairs(list) do verts[#verts+1]=p end
    end
    opts.ow_mode,opts.uv_map_src=9,3
    _G._AUL2_PIX_PIN="previous"
    exec(lens,opts)
    close(calls,opts.uv_mesh_follow or 0);close(obj.ox,25)
    assert(_G._AUL2_PIX_PIN=="previous")
    return verts
end
for _,shift in ipairs{0,1} do
    for _,mod in ipairs{0,1} do
        local mesh=uv{uv_sub=3,uv_nx=3,uv_ny=2,uv_mesh_x=5,uv_mesh_y=-2,
            uv_mesh_z=11,uv_mesh_scale=120,uv_mesh_shift=shift,uv_mesh_mod=mod}
        assert(#mesh==36)
        if old110 then
            setup()
            obj.track0,obj.track1,obj.track2,obj.track3=120,5,-2,11
            local raw={}
            obj.drawpoly=function(...)
                local t={...}
                for a=0,2 do raw[#raw+1]={t[a*3+1],t[a*3+2],t[a*3+3],t[13+2*a]/40,t[14+2*a]/20} end
            end
            exec(old110,{DD=shift,am_scale=mod,dv=3,dvh=2,alp=100,drawpoint=0,map=0,
                low=0,delay=0,l_delay=0})
            assert(#raw==#mesh)
            for i,p in ipairs(mesh) do for j=1,5 do close(p[j],raw[i][j]) end end
        end
    end
end
assert(#uv{uv_sub=3,uv_nx=1,uv_ny=1,uv_mesh_follow=1}==6)
local flat=uv{uv_sub=3,uv_nx=1,uv_ny=1,uv_mesh_tex=1}
for _,p in ipairs(flat) do close(p[4],.5);close(p[5],.5) end
local painted=uv{uv_sub=3,uv_nx=1,uv_ny=1,uv_mesh_tex=2,uv_mesh_dots=3}
assert(#painted==22 and #painted[1]==7 and painted[1][7]==1)
if old110 then
    local function mesh_dots(legacy,solid,opacity)
        setup()
        obj.index,obj.num=0,1
        obj.rx,obj.ry,obj.rz=-35,12,73
        obj.ox,obj.oy,obj.oz=23,-13,72
        obj.track0,obj.track1,obj.track2,obj.track3=121,4,-3,12
        obj.effect=function() end
        obj.copybuffer=function() return true end
        obj.getpixeldata=function() return buffer,40,20 end
        obj.drawpoly=function() end
        local dots,color,size={}
        obj.load=function(k,shape,c,s)
            if k=="figure" and shape=="円" then color,size=c,s end
        end
        obj.draw=function(x,y,z,scale,a,rx,ry,rz)
            dots[#dots+1]={x,y,z,scale,a,rx,ry,rz,color,size}
        end
        if legacy then
            exec(old110,{DD=0,am_scale=1,dv=3,dvh=2,alp=opacity,drawpoint=1,pointcolor=solid,
                size=7,map=0,low=0,delay=0,l_delay=0})
        else
            exec(lens,{ow_mode=9,uv_map_src=3,uv_sub=3,uv_nx=3,uv_ny=2,uv_mesh_x=4,uv_mesh_y=-3,
                uv_mesh_z=12,uv_mesh_scale=121,uv_mesh_mod=1,uv_mesh_dots=7,uv_mesh_round=1,
                uv_mesh_solid=solid and 1 or 0,uv_mesh_tint=solid,uv_mesh_opacity=opacity})
        end
        return dots
    end
    for _,opacity in ipairs{0,75} do for _,solid in ipairs{false,0,0x832df2} do
        local before=mesh_dots(true,solid,opacity)
        local after=mesh_dots(false,solid,opacity)
        assert(#before==12 and #after==12)
        for i,row in ipairs(before) do
            for k=1,10 do close(row[k],after[i][k]) end
        end
    end end
end
if old110 then
    -- Independent YC and RGB streams expose incorrect RGB-derived depth,
    -- rounded opacity, delayed Z and corner-vs-centre colour sampling.
    local image=ffi.new("uint8_t[?]",40*20*4)
    local function rgb(x,y) return x*5*65536+y*9*256+(x+y)*3 end
    for y=0,19 do for x=0,39 do
        local k=(40*y+x)*4
        image[k],image[k+1],image[k+2],image[k+3]=x*5,y*9,(x+y)*3,81
    end end
    local function cells(legacy,shift,lag,delay,mapped)
        setup()
        obj.index,obj.num=0,1
        obj.x,obj.y,obj.z=3,-5,8
        obj.rx,obj.ry,obj.rz,obj.ox,obj.oy,obj.oz=0,0,0,0,0,0
        obj.track0,obj.track1,obj.track2,obj.track3=123,3,-5,9
        local faces,dots={},{}
        local tile,colour,alpha
        local saved=B.external_map
        B.external_map=function() return "cache:colormap",40,20 end
        local current=mapped and "source" or "map"
        obj.copybuffer=function(dst,src)
            if dst=="object" then current=src=="cache:colormap" and "map" or "source" end
            return true
        end
        obj.getpixeldata=function() return image,40,20 end
        obj.getvalue=function(k,t)
            if k=="zoom" then return 100 end
            if not t then return nil end
            return (obj[k] or 0)+t*(k=="x" and 8 or k=="y" and -5 or 19)
        end
        obj.getpixel=function(x,y,kind)
            if not x then return 40,20 end
            if kind=="yc" then
                assert(legacy or current=="map")
                return 900+math.floor(x)*30+math.floor(y),0,0,512+math.floor(x)*7+math.floor(y)*11
            end
            return tile or rgb(math.floor(x),math.floor(y))
        end
        obj.load=function(_,fig,c)
            if fig=="四角形" then tile=c
            elseif fig=="円" then colour=c end
        end
        obj.putpixel=function(_,_,c,a) tile,alpha=c,a end
        obj.effect=function() end
        obj.draw=function(x,y,z,s,a) dots[#dots+1]={x,y,z,a,colour} end
        obj.drawpoly=function(...)
            if legacy then
                local v={...}
                for i=1,9,3 do
                    faces[#faces+1]={v[i],v[i+1],v[i+2],math.floor(tile/65536)*alpha/255,
                        math.floor(tile/256)%256*alpha/255,tile%256*alpha/255,alpha}
                end
            else
                assert(not mapped or current=="source")
                for _,p in ipairs((...)) do faces[#faces+1]=p end
            end
        end
        if legacy then
            exec(old110,{DD=shift,am_scale=1,dv=3,dvh=3,alp=85,drawpoint=1,
                size=6,map=0,low=2,delay=delay*100,l_delay=lag})
        else
            exec(lens,{ow_mode=9,uv_map_src=mapped and 4 or 3,uv_sub=3,uv_nx=3,uv_ny=3,
                uv_mesh_x=3,uv_mesh_y=-5,uv_mesh_z=9,uv_mesh_scale=123,uv_mesh_mod=1,
                uv_mesh_shift=shift,uv_mesh_dots=6,uv_mesh_round=1,uv_mesh_tex=2,
                uv_mesh_opacity=85,uv_mesh_delay=delay,uv_mesh_lag=lag})
        end
        B.external_map=saved
        return faces,dots
    end
    for shift=0,1 do for lag=0,1 do for _,d in ipairs({-.7,.3,1.8}) do
        local f,p=cells(true,shift,lag,d,false)
        for _,mapped in ipairs({false,true}) do
            local g,q=cells(false,shift,lag,d,mapped)
            assert(#f==54 and #g==54 and #p==16 and #q==16)
            for i,v in ipairs(f) do for j=1,7 do close(v[j],g[i][j]) end end
            for i,v in ipairs(p) do for j=1,5 do close(v[j],q[i][j]) end end
        end
    end end end
    -- #110: Framebuffer YC query and exact AviUtl1 BT.601 fixed-point rgb2yc fallback.
    do
        setup()
        local fb=ffi.new("uint8_t[?]",40*20*4)
        local rgb_samples={{0,0,0},{255,0,0},{0,255,0},{0,0,255},{123,77,209},{255,255,255}}
        for y=0,19 do for x=0,39 do
            local c=rgb_samples[(x+y)%#rgb_samples+1]
            local k=(40*y+x)*4
            fb[k],fb[k+1],fb[k+2],fb[k+3]=c[1],c[2],c[3],255
        end end
        -- Case 1: framebuffer map with host YC support reads YC and restores object.
        obj.w,obj.h,obj.screen_w,obj.screen_h=40,20,40,20
        obj.x,obj.y,obj.ox,obj.oy,obj.cx,obj.cy=0,0,0,0,0,0
        local cur="object"
        obj.copybuffer=function(dst,src)
            if dst=="object" then cur=src end
            return true
        end
        obj.getpixeldata=function(src) return fb,40,20 end
        local yc_reads=0
        obj.getpixel=function(x,y,kind)
            if not x then return 40,20 end
            if kind=="yc" then
                assert(cur=="framebuffer","framebuffer YC must read copied framebuffer")
                yc_reads=yc_reads+1
                return 2048,0,0,4096
            end
            return 0xffffff,1
        end
        local fb_tris={}
        obj.drawpoly=function(t) for _,v in ipairs(t) do fb_tris[#fb_tris+1]=v end end
        exec(lens,{ow_mode=9,uv_map_src=2,uv_sub=3,uv_nx=2,uv_ny=2,uv_mesh_z=10,uv_mesh_scale=100})
        assert(yc_reads==9 and cur~="framebuffer" and #fb_tris==24)
        for _,v in ipairs(fb_tris) do close(v[3],50) end
        -- Case 2: No host YC -> exact AviUtl1 BT.601 fixed-point rgb2yc formula.
        setup()
        obj.w,obj.h=40,20
        obj.getpixeldata=function() return fb,40,20 end
        obj.getpixel=nil
        local noyc={}
        obj.drawpoly=function(t) for _,v in ipairs(t) do noyc[#noyc+1]=v end end
        exec(lens,{ow_mode=9,uv_map_src=3,uv_sub=3,uv_nx=2,uv_ny=2,uv_mesh_z=10,uv_mesh_scale=100})
        assert(#noyc==24)
        local function expected_z(ix,iy)
            local px_x=math.min(39,math.floor(ix/3*40))
            local px_y=math.min(19,math.floor(iy/3*20))
            local c=rgb_samples[(px_x+px_y)%#rgb_samples+1]
            local y12=math.floor((4918*c[1]+354)/1024)+math.floor((9655*c[2]+585)/1024)+math.floor((1875*c[3]+523)/1024)
            return (y12/4096)*100
        end
        close(noyc[1][3],expected_z(0,0))
        close(noyc[2][3],expected_z(1,0))
        close(noyc[3][3],expected_z(1,1))
        close(noyc[6][3],expected_z(0,1))
    end
end
local wave=uv{uv_sub=4,uv_wave_x=10,uv_wave_y=20,uv_wave_mid=1,uv_wave_amp=200}
assert(#wave==64)
for _,p in ipairs(wave) do close(p[3],-100) end
ffi.fill(buffer,40*20*4,0)
local bare=uv{uv_sub=4,uv_wave_x=1,uv_wave_y=1,uv_wave_mid=1,uv_wave_amp=200}
assert(#bare==4);close(bare[1][3],100)
if old1016 then
    local function gridwave(legacy,fx,fy,zoom,passes,mid)
        setup()
        obj.zoom=zoom
        obj.getvalue=function(name) return name=="zoom" and zoom*100 or 0 end
        obj.track0,obj.track1,obj.track2,obj.track3=273,47,fx,fy
        obj.getpixeldata=function() return buffer,40,20 end
        obj.getpixel=function(x,y)
            if not x then return 40,20 end
            local index=math.floor(x)+40*math.floor(y)
            return 0,buffer[index*4+3]/255
        end
        obj.getaudio=function(t)
            if t then t[1]=2111 end
            return 1,44100,{2111}
        end
        local vertices={}
        if legacy then
            obj.effect=function() end
            obj.draw=function(x,y,z) vertices[#vertices+1]={x/zoom,y/zoom,z/zoom} end
            exec(old1016,{dia1="四角形",dia2=0xffffff,dia3=4000,dia4=passes,K_AUD=1.5,checkMAN=mid,diaS=2})
        else
            obj.drawpoly=function(batch,n)
                assert(n==4)
                for i=1,#batch,4 do
                    local a,c=batch[i],batch[i+2]
                    vertices[#vertices+1]={(a[1]+c[1])*.5,(a[2]+c[2])*.5,a[3]}
                end
            end
            exec(lens,{ow_mode=9,uv_map_src=3,uv_sub=4,uv_wave_x=fx,uv_wave_y=fy,uv_wave_amp=273,
                uv_wave_size=47,uv_wave_smooth=passes,uv_wave_mid=mid,uv_wave_audio=1.5})
        end
        return vertices
    end
    for i=0,799 do buffer[i*4+3]=(i*73+165)%256 end
    for _,cfg in ipairs({{10,20,1},{31,76,1.5},{15,27,.75},{79,37,1}}) do
        for _,passes in ipairs({0,1,3}) do for mid=0,1 do
            local a=gridwave(true,cfg[1],cfg[2],cfg[3],passes,mid)
            local b=gridwave(false,cfg[1],cfg[2],cfg[3],passes,mid)
            assert(#a==#b and #a>0)
            for i,v in ipairs(a) do for k=1,3 do close(v[k],b[i][k]) end end
        end end
    end
    ffi.fill(buffer,40*20*4,0)
end
do
    setup()
    obj.w,obj.h,obj.zoom=320,220,1
    local cells=0
    local full=ffi.new("uint8_t[?]",320*220*4)
    ffi.fill(full,320*220*4,255)
    obj.getpixeldata=function() return full,320,220 end
    obj.drawpoly=function(batch,n)
        assert(n==4 and #batch<=4096)
        cells=cells+#batch/4
        close(batch[1][3],-231)
    end
    exec(lens,{ow_mode=9,uv_map_src=3,uv_sub=4,uv_wave_x=100,uv_wave_y=100,uv_wave_amp=231,
        uv_wave_smooth=1,uv_wave_mid=0,uv_wave_audio=0})
    assert(cells==320*220)
    -- #1016: Verify grids above the old 1,048,576 cap retain full native density (1280x900 = 1,152,000).
    setup()
    obj.w,obj.h,obj.zoom=1280,900,1
    local hd_cells=0
    local hd_buf=ffi.new("uint8_t[?]",1280*900*4)
    ffi.fill(hd_buf,1280*900*4,255)
    obj.getpixeldata=function() return hd_buf,1280,900 end
    obj.drawpoly=function(batch,n)
        assert(n==4 and #batch<=4096)
        hd_cells=hd_cells+#batch/4
    end
    exec(lens,{ow_mode=9,uv_map_src=3,uv_sub=4,uv_wave_x=100,uv_wave_y=100,uv_wave_amp=100,
        uv_wave_smooth=0,uv_wave_mid=0,uv_wave_audio=0})
    assert(hd_cells==1280*900,"#1016 >1M full density: "..hd_cells)
end
if old1018 and old1019 then
    local function sphere_points(code,radius,latitudes,density,phase,vis,jitter,linked,instanced)
        setup()
        obj.rx,obj.ry,obj.rz=19,-17,25
        obj.frame=116
        obj.time=3.1
        obj.track0,obj.track1,obj.track2,obj.track3=radius,vis,phase,jitter
        local calls=0
        obj.rand=function(lo,hi,k,i)
            calls=calls+1
            return lo+(k*37+i*157)%(hi-lo+1)
        end
        obj.getaudio=function(t)
            if t then t[1]=2222 end
            return 1,44100,{2222}
        end
        obj.getoption=function() return instanced and 0 or 1 end
        obj.effect=function() end
        local points={}
        obj.draw=function(x,y,z,s)
            points[#points+1]={x,y,z,s}
        end
        local frames=jitter>0 and 7 or 1
        local previous=B.render.instances
        if instanced then
            B.render.instances=function(o,quad,xyz,alpha)
                assert(#xyz<=4096*3 and #quad==4 and alpha==1)
                for i=1,#xyz,3 do points[#points+1]={xyz[i],xyz[i+1],xyz[i+2],.5} end
                return true
            end
        end
        if code==shell then
            exec(shell,{family_mode=2,v3_mode=8,v3_ptsz=7,v3_yratio=172,v3_lat_rad=radius,
                v3_lat_rows=latitudes,v3_lat_density=density,v3_vis_pct=vis,v3_lat_phase=phase,
                v3_lat_frames=frames,v3_lat_jitter=jitter,v3_lat_audio=linked,v3_lat_ja=linked,
                v3_lat_smooth=2,v3_lat_max=1040,v3_lat_min=20})
        else
            exec(code,{dia1="円",dia2=0xffffff,dia3=4000,dia_size=7,dia_retu=latitudes,
                dia_density=density,dia_asp=172,K_AUD=linked,upper=1040,lower=20,K_AUD2=linked,
                dia_framenum=frames,H_num=2,diaS=2})
        end
        B.render.instances=previous
        return points,calls
    end
    for _,cfg in ipairs({{101,18,12,-1.4,87,33,1.7},{310,18,10,3.123,100,45,0},
                           {600,19,45,.17,100,0,0,true},{2,4,8,1.43,60,14,0}}) do
        local out,calls=sphere_points(shell,unpack(cfg))
        if cfg[1]==600 then assert(#out>16384) end
        for _,code in ipairs({old1018,old1019}) do
            local old,rawcalls=sphere_points(code,unpack(cfg))
            assert(#out==#old)
            if cfg[1]==310 then assert(calls<rawcalls) end
            for i,p in ipairs(old) do for k=1,4 do close(out[i][k],p[k]) end end
        end
    end
end

local function path(back,head,jitter)
    setup()
    obj.rand=function(a,b,i,k) return (i%3-1)*b end
    local shots={}
    obj.draw=function(...) shots[#shots+1]={...} end
    exec(spline,{family_mode=2,tl_mode=1,tl_draw=4,tl_npts=2,tl_pts={-50,0,50,0},
        tl_back=back,tl_head=head,tl_samples=11,tl_jitter=jitter,tl_source="sample.png"})
    return shots
end
local a=path(0,0,0)
local b=path(1,0,0)
assert(#a==11 and #b==11 and #path(0,1,0)==1)
setup()
obj.frame_s=8
obj.scene_id=7
exec(spline,{family_mode=2,tl_mode=1,tl_draw=4,tl_npts=2,tl_pts={-50,2,50,2},
    tl_prog=25, tl_slot=2, tl_source="sample.png"})
local function track(x,y)
    exec(flare,{fl_preset=0,of_submode=7,of_path=2,of_sx=1,of_sy=5})
    assert(shader=="ps_optical_lens_flare")
    close((cb[4]-.5)*cb[1],x);close((cb[5]-.5)*cb[2],y)
end
track(-25,2)
obj.scene_id=8
track(1,5)
obj.scene_id=7
obj.frame_s,obj.frame=9,obj.frame-1
track(-25,2)
obj.frame_s=10
track(1,5)
if old1147 then
    setup()
    obj.getoption=function() return "framebuffer" end
    local drawn,target=0
    obj.draw=function() drawn=drawn+1 end
    obj.setoption=function(k,v,w,h)
        if k=="drawtarget" then target=v end
    end
    for _,corners in ipairs{{-20,-10,20,-10,20,10,-20,10},{0,0,12,5,12,9,0,4}} do
        local raw
        obj.drawpoly=function(...) raw={...} end
        obj.track0=150
        exec(old1147,{pos=corners})
        local output
        obj.drawpoly=function(list,arity) assert(arity==4);output=list end
        exec(dlt,{dlt_inv=1,dlt_legacy=1,dlt_zoom=150,dlt_pts=corners,dlt_keep=1})
        assert(target=="framebuffer")
        for i=0,3 do
            local v=output[i+1]
            for j=1,3 do close(v[j],raw[i*3+j]) end
            close(v[4]*obj.w,raw[13+i*2]);close(v[5]*obj.h,raw[14+i*2])
        end
    end
    assert(drawn==2)
    for i,corners in ipairs{{-100,-100,100,-100,100,100,-100,100},{2,4,27,15,47,43,-1,32}} do
        local raw,output,saved,temp
        obj.drawpoly=function(...) raw={...} end
        exec(old1147,{pos=corners})
        target,temp="tempbuffer","parent"
        obj.getoption=function() return target end
        obj.copybuffer=function(dst,src)
            if src=="tempbuffer" and dst:find("cache:") then saved=temp end
            if dst=="tempbuffer" and src:find("cache:") then temp=saved end
        end
        obj.drawpoly=function(batch) temp="child"; output=batch end
        exec(dlt,{dlt_inv=1,dlt_legacy=1,dlt_zoom=150,dlt_pts=i==1 and {} or corners})
        assert(target=="tempbuffer" and temp=="parent")
        for k=0,3 do
            local v=output[k+1]
            for j=1,3 do close(v[j],raw[k*3+j]) end
            close(v[4]*obj.w,raw[13+k*2]);close(v[5]*obj.h,raw[14+k*2])
        end
        obj.drawpoly=function() temp="child";error("failed draw") end
        exec(dlt,{dlt_inv=1,dlt_legacy=1,dlt_zoom=150,dlt_pts={}})
        assert(target=="tempbuffer" and temp=="parent")
    end
end
for i,p in ipairs(a) do close(p[1],(i-6)*10);close(p[1],b[12-i][1]) end
local r,s=path(0,0,100),path(1,0,100)
for i,p in ipairs(r) do for j=1,8 do close(p[j],s[12-i][j]) end end
assert(r[2][1]~=a[2][1] and r[2][8]~=a[2][8])
if old794 then
    setup()
    obj.track0,obj.track1,obj.track2,obj.track3=100,0,11,0
    obj.getoption=function(_,i) return i and "end" or "stroke" end
    obj.interpolation=function(t,a,b,c) return b+(c-b)*t end
    local v={}
    obj.draw=function(...) v[#v+1]={...} end
    exec(old794,{T_strokeTM_ancB={-50,0,50,0},T_strokeTM_N=2,CirObt=0,richk=2,apchk=0,
        vecchk=0,topOnly=0,Gosa=200,dScr=0,smN=20})
    assert(#v==#a)
    for i,p in ipairs(v) do for j=1,8 do close(p[j],a[i][j]) end end
end
if old791 and old793 and old794 then
    local function stroke(legacy,mode,closed,reverse,head,high,low,count)
        setup()
        obj.cx,obj.cy=0,0
        obj.getoption=function() return "stroke" end
        obj.rand=function(lo,hi,k,i) return math.floor(lo+(hi-lo)*((k*17+i)%101)/100) end
        obj.interpolation=function(t,a,b,c,d) return b+(c-b)*t*t end
        local pts,extra={-67,-28,-29,63,36,-55},{86,18,125,45}
        local size,rotation,alpha={32,138,140,157},{-40,90,51},{33,5,18}
        local shots={}
        obj.draw=function(...) shots[#shots+1]={...} end
        if legacy then
            local env={anc=pts,GosaA=35,seed=71,zoomt=size,rott=rotation,alpt=alpha,CirObt=closed,
                richk=mode,apchk=reverse,vecchk=1,topOnly=head,Gosa=200,dScr=0,smN=20}
            obj.track0=3
            exec(old791,env)
            obj.track0,env.anc=2,extra
            exec(old791,env)
            obj.track0,obj.track1,obj.track2,obj.track3=74,126,65,72
            exec(old793,env)
            obj.track0,obj.track1,obj.track2,obj.track3=high,low,count or 17,67
            exec(old794,env)
            env.T_stroke_f()
            for _,p in ipairs(shots) do p[1],p[2]=p[1]-obj.cx,p[2]-obj.cy end
        else
            exec(spline,{family_mode=2,tl_draw=4,tl_mode=({7,8,1})[mode+1],tl_npts=3,tl_pts=pts,
                tl_extra=2,tl_append=extra,tl_closed=closed,tl_steps=20,tl_back=reverse,tl_head=head,
                tl_samples=count or 17,tl_prog=high,tl_len=high-low,tl_align=1,tl_jitter=67,tl_seed=71,
                tl_drift_x=74,tl_drift_y=126,tl_drift_s=65,tl_drift_r=72,tl_drift_a=35,
                tl_s_curve=size,tl_r_curve=rotation,tl_a_curve=alpha})
        end
        return shots
    end
    for closed=0,1 do
        local a=stroke(true,1,closed,1,0,100,0,5000)
        local b=stroke(false,1,closed,1,0,100,0,5000)
        assert(#a==#b and #b==5000-closed)
        for i,p in ipairs(a) do for j=1,8 do close(p[j],b[i][j]) end end
    end
    for mode=0,2 do for closed=0,1 do for reverse=0,1 do
        for _,range in ipairs({{0,100,0},{0,82,19},{1,82,19},{1,0,0}}) do
            local a=stroke(true,mode,closed,reverse,unpack(range))
            local b=stroke(false,mode,closed,reverse,unpack(range))
            assert(#a==#b and #a>0)
            for i,p in ipairs(a) do for j=1,8 do close(p[j],b[i][j]) end end
        end
    end end end
end
for j=1,3 do
    setup()
    local first,last,n
    obj.drawpoly=function(list,arity)
        assert(arity==4)
        n=(n or 0)+#list
        first=first or list[1][4]
        last=list[#list-1][4]
        for _,v in ipairs(list) do assert(v[4]>=-1e-6 and v[4]<=1.000001) end
    end
    exec(spline,{family_mode=2,tl_mode=1,tl_draw=3,tl_npts=2,tl_pts={-70,0,70,0},tl_width=35,
        tl_tie="strip.png",tl_left=5,tl_right=9,tl_repeat=j})
    close(first,0);close(last,1);assert(n>16)
end
setup()
do
    local prev_px = B.render.pixel
    B.render.pixel = function(o, name, target, src, constants) cb = constants; shader = name; return true end
    exec(fracture,{bm_mode=1,bm_prog=100,ml_local=1,ml_cx=12,ml_cy=-8,ml_ang=145,ml_pad=0})
    assert(shader=="fbm_melt_advect" and #cb==20)
    close(cb[10],12);close(cb[11],-8);close(cb[12],196.25);close(cb[13],400)
    for i=17,20 do assert(type(cb[i])=="number" and cb[i]==cb[i]) end
    exec(fracture,{bm_mode=1,bm_prog=100,ml_pad=0})
    assert(cb[16]==0)
    B.render.pixel = prev_px
end
setup()
exec(mask,{family_mode=2,wipe_type=5,wipe_progress=25,wipe_count=5,ring_vary=0,ring_alt=1})
assert(shader:find("slice_ring_hdr",1,true) and #cb==88)
close(cb[11],10);close(cb[15],7.5);close(cb[10],-1);close(cb[14],1)
if old48 then
    for _,vary in ipairs({0,1}) do
        for _,extra in ipairs({-50,0,144}) do
            for order=0,4 do
              for _,input in ipairs({{63,931,720,12},{-48,0,720,9},{-33,99999,720,100},
                                      {37,2018,23,11},{50,301,4,0}}) do
                local progress,seed,h,delay=unpack(input)
                setup()
                obj.w,obj.h=1280,h
                obj.getpixel=function() return obj.w,obj.h end
                obj.track0,obj.track1,obj.track2,obj.track3,obj.check0=progress,57,extra,7,false
                local draws,diam={},nil
                obj.effect=function(name,k,v) if name=="マスク" then diam=v end end
                obj.draw=function(x,y,z,s,a,rx,ry,rz) draws[#draws+1]={diam,math.rad(rz)} end
                local rng={}
                obj.rand=function(lo,hi,sd,i)
                    assert(sd==seed and i>=0 and i<7)
                    rng[#rng+1]={lo,hi,sd,i}
                    return math.floor(lo+(hi-lo)*((seed+i*9)%31)*.01)
                end
                exec(old48,{delay=delay,seed=seed,order=order,s_rand=vary,rotmax=270,is_fx=1,pos={0,0},ease=0})
                local expected=rng
                rng={}
                math.randomseed(4721)
                local untouched=math.random()
                math.randomseed(4721)
                exec(mask,{family_mode=2,wipe_type=5,wipe_progress=progress,wipe_count=7,ring_size=extra,
                    ring_seed=seed,ring_order=order,ring_random=57,ring_vary=vary,ring_rot=270,wipe_stagger=delay})
                assert(math.random()==untouched)
                assert(#rng==#expected)
                for i,t in ipairs(expected) do
                    for j=1,4 do close(rng[i][j],t[j]) end
                end
                close(cb[6],#draws)
                for i,d in ipairs(draws) do
                    local k=9+(i-1)*4
                    close(cb[k+2],d[1]/2)
                    close(cb[k],math.cos(d[2]))
                    close(cb[k+1],math.sin(d[2]))
                end
              end
            end
        end
    end
    -- The first mask is centered and the second is translated. Rotate the
    -- two together about the object origin, with a different opacity for
    -- flattened output. Capture both packed and multiobject paths.
    local save=B.render.pixel
    for _,entry in ipairs({mask,analytic}) do for fx=0,1 do
        for _,angle in ipairs({-63,0,100}) do
            setup()
            obj.w,obj.h=931,623
            obj.getpixel=function() return obj.w,obj.h end
            obj.track0,obj.track1,obj.track2,obj.track3,obj.check0=angle,0,53,6,true
            obj.rand=function() return 3 end
            local lower,diam,x,y
            local parts,actual={},{}
            obj.effect=function(name,k,d,inv,i,mode,m,xx,dx,yy,dy)
                if name=="マスク" then
                    if xx then diam,x,y=d,dx,dy else lower=d end
                end
            end
            obj.draw=function(_,_,_,_,alpha,_,_,rz)
                parts[#parts+1]={diam*.5,x+obj.w*.5,y+obj.h*.5,math.rad(rz),alpha}
            end
            exec(old48,{delay=17,order=1,seed=193,s_rand=0,rotmax=225,is_fx=fx,pos={-36,49},ease=0})
            obj.multiobject=function(n,fn)
                for i=0,n-1 do obj.index=i;fn() end
            end
            B.render.pixel=function(_,name,dst,src,data) actual[#actual+1]=data end
            exec(entry,{family_mode=2,wipe_type=5,wipe_progress=angle,wipe_count=6,
                ring_size=53,ring_seed=193,ring_alt=1,ring_order=1,ring_random=0,ring_vary=0,
                ring_rot=225,wipe_stagger=17,ring_parts=fx,wipe_cx=-36,wipe_cy=49})
            if fx==1 then close(#actual,#parts) else close(cb[6],#parts) end
            for i,row in ipairs(parts) do
                local data=fx==1 and actual[i] or cb
                local j=fx==1 and 9 or 9+4*(i-1)
                close(data[12],lower*.5)
                close(data[j+2],row[1]);close(data[3],row[2]);close(data[4],row[3])
                close(data[j],math.cos(row[4]));close(data[j+1],math.sin(row[4]))
                close(math.max(1,data[16]),row[5])
            end
        end
    end end
    B.render.pixel=save
    -- #48: Verify pure-Lua TW223 shuffle fallback (no ffi/bit) matches LuaJIT bit-for-bit.
    local real_req=require
    for _,seed in ipairs({0,1,931,2018,99999}) do
        setup()
        obj.w,obj.h=1280,720
        obj.getpixel=function() return obj.w,obj.h end
        obj.rand=function(lo,hi,sd,i) return math.floor(lo+(hi-lo)*((sd+i*9)%31)*.01) end
        exec(mask,{family_mode=2,wipe_type=5,wipe_progress=42,wipe_count=15,ring_size=0,
            ring_seed=seed,ring_order=4,ring_random=35,ring_vary=0,ring_rot=270,wipe_stagger=14})
        local ref_cb={unpack(cb)}
        setup()
        obj.w,obj.h=1280,720
        obj.getpixel=function() return obj.w,obj.h end
        obj.rand=function(lo,hi,sd,i) return math.floor(lo+(hi-lo)*((sd+i*9)%31)*.01) end
        require=function(name)
            if name=="ffi" or name=="bit" then error("disabled "..name) end
            return real_req(name)
        end
        local ok_p,err_p=pcall(exec,mask,{family_mode=2,wipe_type=5,wipe_progress=42,wipe_count=15,ring_size=0,
            ring_seed=seed,ring_order=4,ring_random=35,ring_vary=0,ring_rot=270,wipe_stagger=14})
        require=real_req
        assert(ok_p,err_p)
        for j=1,#ref_cb do close(cb[j],ref_cb[j]) end
    end
    setup()
end
obj.getinfo=function(key) return key=="filter" end
exec(mask,{family_mode=2,wipe_type=6,wipe_progress=100,wipe_count=5,ring_width=200,wipe_angle=45})
close(cb[7],100);close(cb[13],0);close(cb[14],-1)
if old189 then
    local save=B.render.pixel
    local function bands(entry,shape,side,n,angle)
        setup()
        local shapes,draws={},{}
        obj.w,obj.h=side==1 and 361 or 196,side==1 and 196 or 361
        obj.ox,obj.oy,obj.oz=41,-7.5,0
        obj.rz=angle
        obj.track0,obj.track1,obj.track2=n,75,shape
        local width,height
        obj.setoption=function(kind,key,w,h)
            if kind=="dst" then width,height=w,h end
        end
        obj.effect=function(name,k,t,_,size,_,flip)
            assert(name=="マスク" and k=="type")
            shapes[#shapes+1]={t,size,flip}
        end
        obj.draw=function(...) draws[#draws+1]={...} end
        exec(old189,{})
        close(#draws,n)
        close(#shapes,n*2)
        local tag
        obj.clearbuffer=function(name,w,h)
            close(w,width);close(h,height)
            tag=name
        end
        obj.copybuffer=function(dst,src) assert(dst=="object" and src==tag);return true end
        local args
        B.render.pixel=function(o,name,dst,src,params)
            assert(name:find("slice_ring_hdr",1,true) and dst==tag and src=="object")
            args=params
            return true
        end
        local sides=shape==1 and 0 or shape+1
        exec(entry,{family_mode=2,wipe_type=6,wipe_progress=100,wipe_count=n,ring_width=75,ring_shape=sides,wipe_angle=0})
        close(args[6],#draws);close(args[8],sides)
        close(args[19],width);close(args[20],height)
        for i,row in ipairs(draws) do
            close(args[12],row[1]);close(args[16],row[2])
            local k=9+4*((i-1)%2)
            close(args[k],math.cos(math.rad(row[8])))
            close(args[k+1],math.sin(math.rad(row[8])))
            for offset=0,1 do
                local s=shapes[2*i-1+offset]
                close(args[7]*2*(i-1+offset),s[2]);close(1-offset,s[3])
            end
        end
    end
    for _,entry in ipairs({mask,analytic}) do for shape=1,7 do
        bands(entry,shape,1,5,-41)
        bands(entry,shape,2,100,63)
    end end
    B.render.pixel=save
    setup()
end
exec(mask,{family_mode=2,wipe_type=4,wipe_progress=50,wipe_luma_dir=50,wipe_angle=240,wipe_feather=2.4})
assert(shader:find("analytic_wipe_hdr",1,true))
close(cb[5],math.rad(240));close(cb[7],.024);close(cb[12],.5)
exec(mask,{family_mode=2,wipe_type=4,wipe_progress=50,wipe_angle=240})
close(cb[12],0)
if old101 and old102 then
    for _,v in ipairs{-7.5,0,25} do
        setup()
        obj.track0,obj.track1,obj.track2=20,-9,5
        obj.x,obj.y,obj.z=v,-v,v*3
        obj.rx,obj.ry,obj.rz=v,-v,v*3
        exec(old101,{snap=10,Link=0})
        exec(old102,{snap=15,Link=0,X=0,Y=0,Z=0,txt=0})
        local before=obj
        setup()
        obj.x,obj.y,obj.z=v,-v,v*3
        obj.rx,obj.ry,obj.rz=v,-v,v*3
        exec(adjust,{xy_dx=20,xy_dy=-9,xy_dz=5,xy_snap_x=10,xy_snap_y=10,xy_snap_z=10,
            xy_rx=20,xy_ry=-9,xy_rz=5,xy_snap_r=15,xy_lock=0,xy_sx=100,xy_sy=100})
        for _,k in ipairs{"ox","oy","oz","rx","ry","rz"} do close(obj[k],before[k]) end
    end
end
setup()
obj.getaudio=function() return 3,48000,{20,100,15} end
local args
obj.effect=function(...) args={...} end
obj.oy=25
exec(audio,{family_mode=0,band_mode=4,at_mode=3,at_band=2,at_bands=3,at_obj=1,
    at_mul=2,at_add=-5,at_max=190,at_fx="demo",at_key="a",at_k1="b",at_k2="c",at_v1=3,at_v2=4})
close(obj.oy,215)
assert(table.concat(args,",")=="demo,a,190,b,3,c,4")
local nd,nf=0,0
obj.draw=function(x,y,z,s,alpha) assert(alpha>=0 and alpha<=1);nd=nd+1 end
obj.drawpoly=function(batch,n) assert(n==3); nf=nf+#batch/n end
exec(shell,{family_mode=0,bar_mode=9,m3_lats=10,m3_lons=10,m3_point=10,
    m3_shell=1,m3_face=100,m3_random=25,m3_cam=20,m3_size=20})
close(nd,80);close(nf,220)
if old126 then
    local previous=obj
    local function run_orb(legacy,variation,frame,source,history)
        setup()
        obj.id,obj.layer,obj.index,obj.frame=701,8,0,frame
        obj.rx,obj.ry,obj.rz=34,-49,17
        obj.x,obj.y,obj.z=28,-6,25
        obj.track0,obj.track1,obj.track2,obj.track3=8,11,102,19
        obj.getoption=function(k) if k=="camera_param" then
            return {x=-103,y=234,z=-989,tx=72,ty=8,tz=65} end end
        obj.getaudio=function(buf,file,kind,n)
            assert(n==9 and kind=="spectrum")
            if buf then for i=1,n do buf[i]=source[i] end end
            return n,48000,source
        end
        obj.rand=function(lo,hi,s,i) return math.floor(lo+(hi-lo)*((s*31+i*76)%101)*.01) end
        local output={}
        -- Use a common HSV oracle, testing its inputs and the packed colors.
        local fixed,tint,h,s,v=0x731502
        if variation~=0 then fixed=nil end
        local function hsv(hue,sat,val)
            h,s,v=hue,sat,val
            return (math.floor(hue*3)%256)*65536+(math.floor(sat*4)%256)*256+val
        end
        obj.load=function(_,shape,color) tint=color end
        obj.draw=function(x,y,z,scale,a,rx,ry,rz)
            output[#output+1]={x,y,z,math.max(0,a),rx,ry,rz,tint,h,s,v}
        end
        if legacy then
            obj.drawpoly=function(...)
                local t={...}
                for i=1,9,3 do output[#output+1]={t[i],t[i+1],t[i+2],t[21],tint} end
            end
            exec(old126,{rand=obj.rand,ave=#history+1,GA_buf={[8]=history},am_audio=23,
                rand_am=variation,p_size=26,cam_am=73,point_size=8,col=fixed,HSV=hsv})
        else
            obj.drawpoly=function(batch,n)
                assert(n==3)
                for _,p in ipairs(batch) do
                    local col=(65536*p[4]+256*p[5]+p[6])*255
                    output[#output+1]={p[1],p[2],p[3],p[7],col}
                end
            end
            local saved_hsv=_G.HSV
            _G.HSV=hsv
            local ok,err=pcall(exec,shell,{family_mode=0,bar_mode=9,m3_shell=1,m3_lats=8,m3_lons=11,m3_avg=3,
                m3_auto=fixed and 0 or 1,m3_col=fixed,HSV=hsv,
                m3_shift=19,m3_random=variation,m3_cam=73,m3_point=8,m3_size=26,m1_radius=102,vis_gain=2.3})
            _G.HSV=saved_hsv
            assert(ok,err)
        end
        return output
    end
    local a,b,c,d={},{},{},{}
    for i=1,9 do a[i],b[i],c[i],d[i]=i*7,i*32,i*111,i*19 end
    for _,variation in ipairs({-41,0,55}) do
        for _,f in ipairs({{0,a,{}},{1,b,{a}},{2,c,{a,b}},{2,d,{a,b}},{7,b,{}},{4,c,{}}}) do
            local ref=run_orb(true,variation,unpack(f))
            local out=run_orb(false,variation,unpack(f))
            assert(#ref==#out and #out==66+198*3)
            for i,t in ipairs(ref) do for j,value in ipairs(t) do close(out[i][j],value) end end
        end
    end
    obj=previous
end
obj.getinfo=function(k) return k=="filter" end
exec(blur,{mb_preset=5,mb_preview=1,mb_bands=3,mb_band=2,mb_gate=150,mb_height=100,strength=10})
assert(shader=="ps_band_meter" and #cb==56,tostring(shader))
close(cb[2],1);close(cb[3],15);close(cb[6],10)
shader=nil
obj.getinfo=function(k) return k=="filter" or k=="saving" end
exec(blur,{mb_preset=5,mb_preview=1,mb_bands=3,mb_band=2,mb_gate=150,mb_height=100,strength=10})
assert(shader~="ps_band_meter")
if old586 then
    local previous=B.render.pixel
    for _,cfg in ipairs{{5,2,1200,1500,99},{50,50,5000,5000,137},{1,50,1350,2,200},{7,3,0,2687,350}} do
        local n,band,gate,volume,scale=unpack(cfg)
        local bins={}
        for i=1,n do bins[i]=i*317 end
        bins[math.min(n,band)]=volume
        local function meter(legacy,filter)
            setup()
            obj.screen_w,obj.screen_h,obj.w,obj.h=1280,720,1280,720
            obj.getinfo=function(k) return k=="filter" and filter end
            obj.getaudio=function(buf,_,_,limit)
                assert(n==limit)
                if buf then for i=1,n do buf[i]=bins[i] end end
                return n,48000,bins
            end
            local polys,tint,text,velocity,offset={},nil,nil,0,0
            obj.load=function(kind,name,c) if kind=="text" then text=name else tint=c end end
            obj.draw=function() end
            obj.setfont=function() end
            if legacy then
                obj.track0,obj.track1,obj.track2,obj.track3=gate,band,109,27
                obj.effect=function(name,_,v)
                    if name=="色ずれ" then offset=v elseif name=="方向ブラー" then velocity=v end
                end
                obj.drawpoly=function(...)
                    local p={...}
                    polys[#polys+1]={tint,obj.alpha,p[1],p[2],p[7],p[8]}
                end
                exec(old586,{div=n,iro=123,iro_ty=1,hojo=1,hh=scale})
            else
                B.render.pixel=function(_,name,_,_,params)
                    if name=="ps_auto_vel_blur_path" then
                        velocity=math.sqrt(params[3]^2+params[4]^2)
                        offset=params[8]
                    end
                end
                obj.drawpoly=function(p,arity,a)
                    assert(arity==4)
                    polys[#polys+1]={tint,a,p[1][1],p[1][2],p[3][1],p[3][2]}
                end
                exec(blur,{mb_preset=5,mb_preview=1,mb_bands=n,mb_band=band,mb_gate=gate,
                    mb_height=scale,strength=109,blur_angle=27,ab_chroma=123,ab_ctype=1})
            end
            return polys,text,velocity,offset
        end
        local old,label,v,shift=meter(true,false)
        local new,text,v2,shift2=meter(false,false)
        close(v,v2);close(shift,shift2)
        assert(#new==n+2 and #old==#new)
        for i,row in ipairs(old) do for j,val in ipairs(row) do close(val,new[i][j]) end end
        local oldband,oldvolume=label:match("%[(%d+)%].-=(%d+)")
        local newband,newvolume=text:match("%[(%d+)%]=(%d+)")
        close(tonumber(newband),tonumber(oldband));close(tonumber(newvolume),tonumber(oldvolume))
        meter(false,true)
        assert(shader=="ps_band_meter" and #cb==56)
        close(cb[2]+1,tonumber(oldband));close(cb[55],tonumber(oldvolume));close(cb[56],4)
        close(cb[3],gate*scale*.001)
        for k=1,n do close(cb[k+4],bins[k]*scale*.001) end
    end
    B.render.pixel=previous
end
setup()
obj.copybuffer=function() return true end
exec(mask,{family_mode=3,sp_mode=7,qd_shape=4,qd_fig="星型",qd_line=10})
assert(shader:find("ps_quad_figure",1,true) and #cb==12,shader)
if old618 then
    local function custom_grid(legacy,entry,mode,div,t)
        setup()
        local p={-12,-10,18,-15,17,11,-17,6}
        local q={-8,-3,6,-4,-6,4,-13,12}
        local pts={unpack(p)}
        for _,x in ipairs(q) do pts[#pts+1]=x end
        obj.track0,obj.track1,obj.track2=t,100,4000
        obj.cx,obj.cy=0,0
        obj.getoption=function(k) if k=="track_mode" then return 1 else return "framebuffer" end end
        obj.setanchor=function() end
        obj.getpixel=function() return 100,100 end
        obj.copybuffer=function() return true end
        obj.effect=function() end
        obj.load=function(k,shape,col,size,width)
            if k=="figure" then assert(shape=="円" and size==100 and width==4000) end
        end
        local result={}
        if legacy then
            obj.drawpoly=function(...)
                local args={...}
                for i=0,mode<2 and 2 or 3 do
                    result[#result+1]={args[3*i+1],args[3*i+2],args[13+2*i]/100,args[14+2*i]/100}
                end
            end
            exec(old618,{sx=0,sy=0,han=0,name="円",pos=pts,mode=mode,div=div,AND=require("bit").band})
        else
            local scale=mode%2==1 and 2 or 1
            obj.drawpoly=function(batch,k)
                assert(k==(mode<2 and 3 or 4) and #batch<=3072)
                for _,v in ipairs(batch) do result[#result+1]={v[1]/scale,v[2]/scale,v[4],v[5]} end
            end
            exec(entry,{family_mode=3,sp_mode=7,qd_shape=4,qd_fig="円",qd_line=0,qd_geom=mode,
                qd_size=100,qd_div=div,qd_morph_on=1,qd_pts=p,qd_pts2=q,qd_prog=t})
            close(cb[1],1);close(cb[5],1);close(cb[9],1)
        end
        return result
    end
    for mode=0,3 do for _,cfg in ipairs({{1,0},{8,48},{50,100}}) do
        local expected=custom_grid(true,nil,mode,unpack(cfg))
        for _,entry in ipairs({mask,special_clip}) do
            local actual=custom_grid(false,entry,mode,unpack(cfg))
            assert(#expected==#actual and #actual>0)
            for i,row in ipairs(expected) do for k=1,4 do close(row[k],actual[i][k]) end end
        end
    end end
    -- #618: Verify 2x supersampling above 4096px up to 8192px + graceful tempbuffer rejection fallback.
    for _,limit in ipairs({16384,8192,6000}) do
        for _,entry in ipairs({mask,special_clip}) do
            setup()
            obj.w,obj.h=6000,3000
            obj.getpixel=function() return 6000,3000 end
            obj.copybuffer=function() return true end
            local opened_w,opened_h
            obj.setoption=function(k,v,tw,th)
                if k=="drawtarget" and v=="tempbuffer" then
                    if tw>limit or th>limit then return false end
                    opened_w,opened_h=tw,th
                end
                return true
            end
            obj.drawpoly=function() return true end
            exec(entry,{family_mode=3,sp_mode=7,qd_shape=4,qd_fig="円",qd_geom=1,qd_div=4,qd_size=100})
            if limit==16384 then assert(opened_w==12000 and opened_h==6000,"#618 2x at 6000px")
            elseif limit==8192 then assert(opened_w==8192 and opened_h==4096,"#618 fractional fallback")
            else assert(opened_w==6000 and opened_h==3000,"#618 1x fallback") end
        end
    end
end
local function append(send,n)
    exec(mask,{family_mode=0,hm_preset=2,pr_op=0,pr_send=send,pr_n=n})
end
append(1,9)
append(1,10)
append(0,8)
assert(shader:find("ps_poly_region_fx",1,true) and #cb==220,shader)
close(cb[4],27)
append(0,7)
close(cb[4],7)
append(1,15)
obj.frame,obj.originframe=obj.frame+1,obj.originframe+1
append(0,8)
close(cb[4],8)
-- #831: Accumulate >96 vertices (120 vertices across 8 segments) into op=6 cookie-cutter.
do
    setup()
    obj.w,obj.h=400,400
    local total_n=120
    local tri_verts,quad_verts=0,0
    obj.drawpoly=function(v,arity)
        assert(#v%arity==0 and #v<=3072)
        for _,pt in ipairs(v) do
            for _,x in ipairs(pt) do assert(x==x and math.abs(x)<1e9) end
        end
        if arity==3 then tri_verts=tri_verts+#v elseif arity==4 then quad_verts=quad_verts+#v end
    end
    for seg=0,7 do
        local seg_pts={}
        for k=1,15 do
            local idx=seg*15+k-1
            local a=idx*(2*math.pi/total_n)
            seg_pts[#seg_pts+1]=math.cos(a)*120
            seg_pts[#seg_pts+1]=math.sin(a)*120
        end
        exec(mask,{family_mode=0,hm_preset=2,pr_op=6,pr_send=seg<7 and 1 or 0,
            pr_n=15,pr_pts=seg_pts,pr_thick=20,pr_erase=1})
    end
    assert(tri_verts==(total_n-2)*3*2,"#831 120-gon front+back tris: "..tri_verts)
    assert(quad_verts==total_n*4,"#831 120-gon side quads: "..quad_verts)
end
if old188 then
    -- Exercise the two original bodies with the same enumeration and
    -- deterministic host RNG. Check both seed inputs at wrap boundaries.
    local files={"1.jpg","2.jpg","3.jpg","4.jpg","5.jpg"}
    local function directory() return files end
    local core,media=B.core,B.media_files
    B.core=function() return {dir_list=directory} end
    B.media_files=directory
    for _,hold in ipairs({1,2,7}) do
        for order=0,2 do
            for _,frame in ipairs({0,1,4,5,6,9,10,11,29,34,35,42,70,71,300,0}) do
                setup()
                obj.frame=frame
                obj.track0,obj.track2,obj.track3,obj.check0=0,hold,order==0 and 0 or 1,false
                local file,args
                obj.rand=function(a,b,x,y)
                    args={a,b,x,y}
                    return a+(x*7+y*3)%(b-a+1)
                end
                obj.load=function(kind,path) assert(kind=="image");file=path end
                obj.setfont=function() end
                exec(old188,{path="media",ext="jpg",isLoopRand=order==2 and 1 or 0,
                    rikky_module={dir=directory,fold=function() end},
                    require=function(n) assert(n=="rikky_module") end,debug_print=function() end})
                local prev,seed=file,args
                file,args=nil,nil
                exec(slot,{sl_mode=3,sl_dir="media",sl_suffix="jpg",sl_order=order,
                    sl_seed=101,sl_hold=hold,sl_show=0})
                assert(file==prev and file~=nil,frame)
                if order>0 then for i=1,4 do close(args[i],seed[i]) end end
            end
        end
    end
    B.core,B.media_files=core,media
end
if old294 then
    local effect,media,core=B.render.effect,B.media_files,B.core
    local files={"A.mp4","B.mp4"}
    B.media_files=function() return files end
    B.core=function() return {dir_list=B.media_files} end
    local legacy,actual,rows={},{},{}
    for file=1,2 do
        setup()
        local e={moviepath=files,movieposi={{0,0},{0,0}},display_se=0,display=true,disn=10}
        if file==1 then e.moviepath={files[1]} end
        obj.load=function() return 5 end
        obj.draw=function() end
        obj.effect=function(...) legacy[#legacy+1]=table.concat({...},",") end
        for index=1,10 do
            obj.getoption=function(_,k)
                if k<=-index then return "A動画選択@ランダム動画再生" end
                return "B個別フィルター@ランダム動画再生"
            end
            e.fname="F"..file
            local parts={file,e.fname}
            for k=1,4 do
                local v=k==3 and -index or file*100+10*index+k
                e["ename"..k],e["evalue"..k]="K"..k,v
                parts[2*k+1],parts[2*k+2]="K"..k,v
            end
            rows[#rows+1]=table.concat(parts,",")
            exec(old294,e)
        end
    end
    setup()
    obj.load=function() return 5 end
    obj.copybuffer=function() return true end
    obj.effect=function(...) if select("#",...)>0 then actual[#actual+1]=table.concat({...},",") end end
    -- Invalid/nonselected rows do not consume a global chain quota.
    exec(slot,{sl_mode=1,sl_ext=2,sl_dir="media",sl_item=0,sl_dur=2,
        sl_chain=string.rep("3,blur,3;",2000)..table.concat(rows,";")})
    assert(#actual==20 and #legacy==20)
    for i,row in ipairs(legacy) do assert(row==actual[i],i) end
    for _,failure in ipairs({"false","throw"}) do
        local writes={}
        obj.copybuffer=function(name)
            writes[name]=(writes[name] or 0)+1
            return true
        end
        obj.effect=function(name)
            if name=="F1" then
                if failure=="throw" then error("fixture") end
                return false
            end
        end
        exec(slot,{sl_mode=1,sl_ext=2,sl_dir="media",sl_item=0,sl_dur=2,sl_chain=table.concat(rows,";")})
        close(writes["cache:aul2_slot_a"],1)
        close(writes["cache:aul2_slot_b"],2)
    end
    B.render.effect,B.media_files,B.core=effect,media,core
end
if old914 then
    local saved=B.render.effect
    local function bubbles(old,post,time,speed,drift,depth,shape,count)
        setup()
        obj.screen_w,obj.screen_h,obj.time=1280,720,time
        obj.track0,obj.track1,obj.track2,obj.track3=count,speed,drift,shape
        local random,draws,chain={},{},{}
        obj.rand=function(a,b,k,t)
            random[#random+1]={a,b,k,t}
            return a+(127*k+31*t)%(b-a+1)
        end
        obj.draw=function(...) draws[#draws+1]={...} end
        obj.load=function(kind,name,col,size)
            assert(kind=="figure" and name=="円" and col==0x385cf8 and size==113)
            obj.w,obj.h=size,size
        end
        local callbacks=0
        obj.effect=function(name,key,v)
            if not name then
                callbacks=callbacks+1
                obj.w,obj.h=obj.w+20,obj.h+18
                return
            end
            if name=="極座標変換" then obj.w,obj.h=246,234 end
            if name=="斜めクリッピング" then
                key,v=key or "中心Y",v or 0
            end
            chain[#chain+1]={name,key,v}
        end
        B.render.effect=function(_,...) return obj.effect(...) end
        if old then
            local load=obj.load
            obj.load=function(kind,...) if kind~="tempbuffer" then return load(kind,...) end end
            exec(old914,{size=113,col=0x385cf8,fw=1.3,f_speed=-3,depth=depth,af=post,er=1})
        else
            exec(stars,{dg_mode=17,dg_multi=0,dg_w=1280,dg_h=720,dg_c1=0x385cf8,
                fly_d=113,fly_n=count,fly_speed=speed,fly_dir=drift,fly_shape=shape,
                fly_depth=depth,fly_seed=1,fly_swing=1.3,fly_freq=-3,fly_post=post})
        end
        close(callbacks,1-post)
        return random,draws,chain
    end
    for post=0,1 do for _,t in ipairs({0,1.7,24.25}) do
        for _,cfg in ipairs({{-8,0,15,50,23},{-50,-7.5,0,0,19},{50,10,24,100,7},{0,0,0,80,0}}) do
            local rand,pts,fx=bubbles(true,post,t,unpack(cfg))
            local actual,draws,chain=bubbles(false,post,t,unpack(cfg))
            close(#pts,#draws);close(#rand,#actual);close(#fx,5);close(#chain,#fx)
            for i,v in ipairs(pts) do for j=1,4 do close(v[j],draws[i][j]) end end
            for i,v in ipairs(rand) do for j=1,4 do close(v[j],actual[i][j]) end end
            for i,v in ipairs(fx) do
                assert(v[1]==chain[i][1] and v[2]==chain[i][2])
                if v[3] then close(v[3],chain[i][3]) end
            end
        end
    end end
    for _,fail in ipairs({"false","exception"}) do
        setup()
        local vertices=0
        obj.drawpoly=function(v) vertices=vertices+#v end
        obj.effect=function(name)
            if name=="極座標変換" then
                if fail=="exception" then error("fixture") end
                return false
            end
        end
        exec(stars,{dg_mode=17,dg_multi=0,dg_w=1280,dg_h=720,dg_c1=0x385cf8,
            fly_d=100,fly_n=31,fly_speed=3,fly_dir=0,fly_shape=20,fly_depth=15,
            fly_seed=1,fly_swing=0,fly_freq=4})
        assert(vertices>0)
    end
    B.render.effect=saved
end
if old356 then
    local function trails(legacy,linked,degrees,variation)
        setup()
        local randoms,figures,verts={}, {}, {}
        obj.track0,obj.track1,obj.track2,obj.track3=degrees,505,13,81
        obj.check0=linked==1
        obj.rand=function(lo,hi,k,t)
            local v=lo+(k*127+t*41)%(hi-lo+1)
            randoms[#randoms+1]={lo,hi,k,t,v}
            return v
        end
        if legacy then
            obj.screen_w,obj.screen_h=1280,720
            obj.effect=function() end
            obj.load=function(what,name,col,size,width)
                if what=="figure" and width then figures[#figures+1]={size/2,width} end
            end
            local angle
            obj.draw=function(...)
                if select("#",...)==8 then
                    local rz=select(8,...)
                    if angle then
                        local f=figures[#figures]
                        f[3]=math.rad(rz+angle)
                        f[4]=math.min(1,(select(5,...)))
                        angle=nil
                    else angle=rz end
                end
            end
            exec(old356,{ik=3,ok=5,col=0x83fffe,hilo={120,50},al=variation,boke=2})
        else
            obj.drawpoly=function(batch,n)
                assert(n==4)
                for _,v in ipairs(batch) do verts[#verts+1]=v end
            end
            exec(stars,{dg_mode=16,dg_multi=1,dg_w=1280,dg_h=720,dg_c1=0x83fffe,dg_c2=0x83fffe,
                fly_angle=degrees,fly_link=linked,fly_rad=505,fly_width=13,fly_alpha=variation*100,
                fly_out=5,fly_in=3,fly_seed=81,fly_blur=4})
        end
        return randoms,figures,verts
    end
    local function arc_n(r,a) return math.max(1,math.min(256,math.ceil(math.sqrt(r)*a*1.25)))*4 end
    for linked=0,1 do for variation=0,1 do for _,degrees in ipairs({-170,0,39,360}) do
        local r,fig=trails(true,linked,degrees,variation)
        local q,_,v=trails(false,linked,degrees,variation)
        assert(#fig==8 and #r==#q)
        for i,call in ipairs(r) do for j=1,5 do close(q[i][j],call[j]) end end
        local k=1
        local span=math.rad(math.abs(degrees))
        for _,f in ipairs(fig) do
            local radius,width,mid,alpha=unpack(f)
            close(v[k][7],alpha)
            if span>0 then
                close(v[k][1],radius*math.cos(mid-span*.5))
                close(v[k][2],radius*math.sin(mid-span*.5))
                close(math.sqrt(v[k+1][1]^2+v[k+1][2]^2),math.max(0,radius-width))
                k=k+arc_n(radius,span)
            end
            if span<2*math.pi then
                local cap=width*.55
                for side=0,(span==0 and 0 or 1) do
                    local a=mid+span*(side-.5)
                    close(v[k+1][1],(radius-cap)*math.cos(a))
                    close(v[k+1][2],(radius-cap)*math.sin(a))
                    k=k+arc_n(cap,2*math.pi)
                end
            end
        end
        assert(k==#v+1)
    end end end
end
if old356 then
    local saved=B.render.effect
    local function layered(legacy,deg,variation,link)
        setup()
        local calls={}
        obj.track0,obj.track1,obj.track2,obj.track3=deg,505,13,81
        obj.check0=link==1
        obj.screen_w,obj.screen_h=1280,720
        obj.rand=function(a,b,i,t)
            if b==120 then return 120 end
            return a+(127*i+41*t)%(b-a+1)
        end
        obj.copybuffer=function() return true end
        obj.draw=function(...) calls[#calls+1]={"draw",...} end
        obj.load=function(k,...)
            if k=="figure" then calls[#calls+1]={k,...} end
            return true
        end
        obj.effect=function(...) calls[#calls+1]={"fx",...} end
        B.render.effect=function(_,...) return obj.effect(...) end
        if legacy then
            exec(old356,{ik=3,ok=5,col=0x83fffe,hilo={120,50},al=variation,boke=2})
        else
            exec(stars,{dg_mode=16,dg_multi=0,dg_w=1280,dg_h=720,dg_c1=0x83fffe,
                fly_angle=deg,fly_link=link,fly_rad=505,fly_width=13,fly_alpha=variation*100,
                fly_out=5,fly_in=3,fly_seed=81,fly_blur=4})
        end
        return calls
    end
    for _,deg in ipairs({-170,0,39,360}) do for variation=0,1 do for link=0,1 do
        local a,b=layered(true,deg,variation,link),layered(false,deg,variation,link)
        assert(#a==#b and #a>60)
        for i,row in ipairs(a) do
            close(#row,#b[i])
            for k,v in ipairs(row) do
                if type(v)=="number" then close(v,b[i][k]) else assert(v==b[i][k],v) end
            end
        end
    end end end
    B.render.effect=saved
end
if old1138 then
    local function mosaic(code,n,size)
        setup()
        obj.track0,obj.track1=n,size
        local opts={drawtarget="framebuffer",blend="none",draw_state=false}
        local calls,current={},nil
        obj.getoption=function(key) return opts[key] end
        obj.setoption=function(key,v) opts[key]=v end
        obj.copybuffer=function(dst,src)
            if dst=="object" or dst=="obj" then current=nil end
        end
        obj.clearbuffer=function() end
        obj.effect=function(name,key,v)
            assert(not current and name=="モザイク" and key=="サイズ")
            current=math.max(1,v)
        end
        obj.draw=function(x,y,z,s,a)
            assert(opts.drawtarget=="tempbuffer" and (opts.blend=="add" or opts.blend==1))
            calls[#calls+1]={current,a}
            opts.draw_state=true
        end
        exec(code,{rf_preset=7,rf_octaves=n,rf_block=size})
        if code==style then
            assert(opts.drawtarget=="framebuffer" and opts.blend=="none" and not opts.draw_state)
        end
        assert(#calls==n)
        return calls
    end
    for n=1,10 do
        for _,size in ipairs({1,3,32,87,1000}) do
            local a,b=mosaic(old1138,n,size),mosaic(style,n,size)
            for i=1,n do close(a[i][1],b[i][1]); close(a[i][2],b[i][2]) end
        end
    end
end
do
    -- Normalize the original pixel-space drawpoly calls and V2's packed UV batches.
    local function capture(w,h,saving)
        setup()
        obj.w,obj.h,obj.cx,obj.cy=w,h,3,-2
        local vertices,markers,opts={},{},{drawtarget="framebuffer",blend="none",antialias=0}
        local mark,first
        obj.getpixel=function() return w,h end
        obj.getoption=function(k,next)
            if k=="script_name" then return next and opts.next or "warp" end
            return opts[k]
        end
        obj.setoption=function(k,v) opts[k]=v end
        obj.getinfo=function(k) return k=="saving" and saving end
        obj.load=function(k,shape,color,size,stroke)
            if k=="figure" then mark={shape,color,size,stroke or 0}
            elseif k=="text" then mark={"text",tonumber(shape)}
            elseif k=="tempbuffer" then obj.cx,obj.cy=0,0 end
        end
        obj.setfont=function(f,size,style,color) markers[#markers+1]={"font",size,style,color} end
        obj.draw=function(x,y)
            mark[#mark+1]=x or obj.ox
            mark[#mark+1]=y or obj.oy
            markers[#markers+1]=mark
        end
        obj.drawpoly=function(...)
            local a={...}
            if not first then
                first={opts.drawtarget,opts.blend,opts.antialias}
                opts.first=first
            end
            if type(a[1])=="table" then
                assert(a[2]==4)
                for _,p in ipairs(a[1]) do vertices[#vertices+1]=p end
            else
                for i=0,3 do
                    local j,k=i*3+1,i*2+13
                    -- Solid-color arrow quads do not depend on UVs.
                    vertices[#vertices+1]={a[j],a[j+1],a[j+2],a[k]/w,a[k+1]/h}
                end
            end
        end
        return {v=vertices,m=markers,o=opts}
    end
    local function compare(a,b,mesh)
        close(#a.v,#b.v)
        assert(#a.v>=mesh)
        for i,p in ipairs(a.v) do
            for j=1,i<=mesh and 5 or 3 do close(p[j],b.v[i][j]) end
        end
        close(#a.m,#b.m)
        for i,p in ipairs(a.m) do
            assert(p[1]==b.m[i][1])
            close(#p,#b.m[i])
            for j=2,#p do close(p[j],b.m[i][j]) end
        end
        assert(b.o.drawtarget=="framebuffer" and b.o.blend=="none" and b.o.antialias==0)
        for i=1,3 do assert(a.o.first[i]==b.o.first[i]) end
    end
    if old875 then
        for _,q in ipairs({{41,23,50,0,20,0},{165,79,23,99.5,100,-9},{165,79,23,100,75,97},
                           {204,131,20,738.25,0,0},{461,239,10,10000,33,35}}) do
            local w,h,size,phase,random,seed=unpack(q)
            local function draw(code)
                local a=capture(w,h)
                obj.rand=function(lo,hi,x,y)
                    local t=(x*977+y*239+19)%601
                    return math.floor(lo+(hi-lo)*t/600)
                end
                obj.track0,obj.track1=size,phase
                exec(code,{Rpat=random,seed1=seed,ow_mode=10,tw_mode=9,tw_grid_size=size,
                    tw_grid_phase=phase,tw_grid_random=random,tw_grid_seed=seed})
                return a
            end
            compare(draw(old875),draw(lens),4*math.max(2,math.floor(w/size))*math.max(2,math.floor(h/size)))
        end
    end
    if old842 and old843 and old925 then
        local paths={{0,0,3,-4,17,4,1},{-8,5,-2,3,42,21,0},{2,-7,5,1,23,13,1}}
        for i=4,34 do paths[i]={i*.3-10,i*.25-5,i%5+1,i%4+1,6+i,1+i%3,i%2} end
        for _,version in ipairs({1,2}) do
            for _,spec in ipairs({{3,1,0,1,false},{3,8,1,1,false},{3,5,1,1,true},
                                  {34,7,0,0,false},{3,35,0,0,false}}) do
                local count,m,lock,guide,saving=unpack(spec)
                local old=capture(40,20,saving)
                local env={M=m,BS=lock,PSA=guide,sz=7,lw=2,kcol=24,mcol=56,acol=95,dcol=40,fcol=99}
                local v={im_mode=3,im_n=math.min(count,32),im_prog=100,im_src={},im_dst={},im_extra={},
                         im_pin_relative={},im_pin_rad={},im_pin_shield={},im_relative=1,im_div=m,
                         im_pivot=version-1,im_clip=version-1,im_boundary=lock,im_path=version*guide,
                         im_path_size=7,im_path_width=2,im_origin_col=24,im_move_col=56,im_rad_col=95,
                         im_shield_col=40,im_label_col=99,im_guide=0}
                obj.check0=version==2
                for i=1,count do
                    local p=paths[i]
                    obj.track0,obj.track1,obj.track2,obj.track3,env.ATp,env.DFp,env.POS=unpack(p)
                    old.o.next=i<count and "warp" or "end"
                    exec(version==1 and old842 or old925,env)
                    if i>32 then v.im_extra[#v.im_extra+1]=p
                    else
                        v.im_src[2*i-1],v.im_src[2*i]=p[1],p[2]
                        v.im_dst[2*i-1],v.im_dst[2*i]=p[3],p[4]
                        v.im_pin_rad[i],v.im_pin_shield[i],v.im_pin_relative[i]=p[5],p[6],p[7]
                    end
                end
                if version==1 then obj.track0,obj.track1=m,lock;exec(old843,env) end
                local new=capture(40,20,saving)
                exec(morph,v)
                assert(obj.cx==3 and obj.cy==-2)
                compare(old,new,m*m*4)
            end
        end
        local zero=capture(40,20,false)
        exec(morph,{im_mode=3,im_n=1,im_div=2,im_path=1,im_prog=0,im_shield=0,
                    im_origin_col=1,im_move_col=2,im_rad_col=3,im_label_col=4})
        close(#zero.v,16)
        for _,p in ipairs(zero.v) do close(p[1],40*p[4]-20);close(p[2],20*p[5]-10) end
    end
end
if old816 then
    local saved=B.resolve_map
    B.resolve_map=function() return "cache:other" end
    local function trace(w,h,n,phase,shift,blend,serpentine)
        local function mask(target)
            local buf=ffi.new("uint8_t[?]",w*h*4)
            for y=0,h-1 do for x=0,w-1 do
                local ink
                if serpentine then
                    ink=y%2==0 or x==(y%4==1 and w-1 or 0)
                elseif target then
                    ink=(x-14)^2+(y-13)^2<11^2
                else
                    ink=x>=2 and x<=32 and y>=1 and y<=25 and (y<10 or x<12 or x>19)
                end
                buf[4*(y*w+x)+3]=ink and 129 or 128
            end end
            return buf
        end
        local a=mask(false)
        local b=serpentine and a or mask(true)
        local input,points,quads=a,{},{}
        setup()
        obj.w,obj.h=w,h
        obj.track0,obj.track1,obj.track2,obj.track3=blend,8,n,phase
        obj.load=function(kind) if kind=="layer" then input=b end end
        obj.getoption=function() end
        obj.getpixel=function(x,y)
            if not x then return w,h end
            return 0,0,0,input[4*(y*w+x)+3]
        end
        obj.draw=function(x,y,z,s,alpha,rx,ry,rz)
            local angle=math.rad(rz)
            points[#points+1]={x,y,4*math.cos(angle),4*math.sin(angle)}
        end
        exec(old816,{Out_morph_T={SF=shift,Deg=13,T=128},inum=1,GE=1,IE=0,td=1,fig="円",col=99})
        setup()
        obj.w,obj.h=w,h
        obj.getpixeldata=function(name) return name=="object" and a or b,w,h end
        obj.drawpoly=function(v,k)
            assert(k==4)
            for i=1,#v,4 do
                quads[#quads+1]={(v[i][1]+v[i+2][1])/2,(v[i][2]+v[i+2][2])/2,
                    (v[i+1][1]-v[i][1])/2,(v[i+1][2]-v[i][2])/2}
            end
        end
        exec(morph,{im_mode=4,im_file_use=1,im_prog=blend,io_count=n,io_phase=phase,
            io_offset=shift,io_cut=128,io_tangent=1,io_roll=13,io_diam=8,io_thick=0})
        assert(#points>0 and #points==#quads)
        for i,p in ipairs(points) do for j=1,4 do close(p[j],quads[i][j]) end end
        return #points
    end
    for _,phase in ipairs({-250,0,41}) do for _,shift in ipairs({-125,0,35}) do
        trace(36,28,27,phase,shift,34,false)
        trace(36,28,500,phase,shift,0,false)
    end end
    -- A one-pixel winding stroke exceeds the former 262144-step cutoff.
    close(trace(1025,261,1200,3.7,-58,82,true),1200)
    B.resolve_map=saved
end
if old846 and old847 and old848 and old849 and old850 then
    -- Type 2 (pin classification) + zero or more eraser paths + display.
    -- The original display uses a centered texture. Compare in object space.
    local function check_grid(pos,sx,sy,lw,paths,slash)
        setup()
        obj.setanchor=function() end
        obj.copybuffer=function() end
        obj.draw=function() end
        local env={pos=pos,SvC=1}
        if #pos>0 then
            obj.track0,obj.track1,obj.track2=#pos/2,sx,sy
            exec(old847,env)
        else
            obj.track0,obj.track1,obj.track2,obj.track3=100,4,4,0
            exec(old846,env)
        end
        local args={tb_diag=#pos>0 and 1 or 0,tb_pins=#pos/2,tb_pos=pos,tb_snapx=sx,tb_snapy=sy,tb_lw=lw,
                    tb_tw=400,tb_th=400,tb_cols=4,tb_rows=4,tb_hdr_r=100,tb_hdr_c=100,
                    tb_hfill=0,tb_bgtr=1,tb_erase_n=0,tb_extra_erasers={}}
        if slash then
            env.posSL={-150,-150,150,50}
            env.Scl=0x112233
            obj.track0,obj.track1,obj.track2,obj.track3=2,slash[2],slash[3],slash[1]
            exec(old848,env)
            local tail=table.concat(slash,",")..",0x112233"
            args.tb_slash="1,1,"..tail..";3,4,"..tail
        end
        for i,p in ipairs(paths) do
            env.posDL=p
            obj.track0=#p/2
            exec(old849,env)
            if i==1 then args.tb_erase_n,args.tb_erase=#p/2,p
            else args.tb_extra_erasers[i-1]=p end
        end
        local old,new={},{}
        obj.drawpoly=function(...) old[#old+1]={...} end
        obj.track0,obj.track1,obj.track2,obj.track3=lw,100,100,0
        obj.check0=false
        exec(old850,env)
        local crd=env.RuledlineTcrd
        setup()
        obj.drawpoly=function(v,n)
            assert(n==3 and #v%6==0)
            for i=1,#v,6 do new[#new+1]={v[i],v[i+1],v[i+2],v[i+5]} end
        end
        exec(grid,args)
        close(#old,#new)
        if slash then
            close(new[1][1][4],17/255)
            close(new[1][1][5],34/255)
            close(new[1][1][6],51/255)
        end
        for i,q in ipairs(old) do
            for j=1,4 do
                close(q[3*j-2]+crd.CX,new[i][j][1])
                close(q[3*j-1]+crd.CY,new[i][j][2])
            end
        end
        local cells=_AUL2_BUS.table_cells.latest
        close(cells.cols,#crd.X-1)
        close(cells.rows,#crd.Y-1)
        for r=1,cells.rows do
            for c=1,cells.cols do
                local p=cells[r][c]
                close(p.lx,(crd.X[c]+crd.X[c+1])*.5+crd.CX)
                close(p.ly,(crd.Y[r]+crd.Y[r+1])*.5+crd.CY)
                close(p.w,crd.X[c+1]-crd.X[c])
                close(p.h,crd.Y[r+1]-crd.Y[r])
            end
        end
    end
    for _,pos in ipairs({{-30,-80,80,-80,-140,74,-130,0},
                        {-120,95,106,-108,105,-105,62,-45,-88,60,-87,63,0,0,41,55},
                        {-100,-100,100,100,-50,45,60,-56},{-32,-90,-32,50,-32,50},{15,15}}) do
        for _,paths in ipairs({{},{{-70,-60,70,-60}},{{-300,10,0,10,0,300}},
                               {{80,60,-105,-100},{0,-100,0,200}},
                               {{-300,-300,300,300}},{{0,0,0,0},{0,0,80,0,80,-60,-15,-60}}}) do
            check_grid(pos,30,30,6,paths)
            check_grid(pos,20,11,3,paths)
        end
    end
    for _,paths in ipairs({{{-160,-160,130,80}},{{-400,25,0,25,0,240}},
                            {{100,100,-100,-100},{-400,20,400,20}},
                            {{-250,-250,250,250}},{{0,0,0,0},{0,0,170,0,170,-160,-15,-160}}}) do
        check_grid({},1,1,6,paths)
    end
    local many={}
    for i=1,129 do many[i]={-150,-150,-50,-150} end
    many[130]={-150,-150,-150,160}
    check_grid({},1,1,6,many)
    for d=0,2 do
        for _,len in ipairs({33,100,182}) do
            check_grid({},1,1,6,{{-160,-160,130,80}},{d,7,len})
        end
    end
end
if old521 then
    local function cylinder(size,depth,rim,sides)
        local function draw(code)
            setup()
            local out={}
            obj.track0,obj.track1,obj.track2,obj.track3=size,depth,rim,sides
            obj.effect=function() end
            obj.load=function(k,shape,color,d,thick)
                obj.w,obj.h=d,d
                if shape=="円" then out.cap={color,d,thick} end
            end
            obj.drawpoly=function(...)
                local a={...}
                if type(a[1])=="table" then
                    assert(a[2]==4)
                    for _,p in ipairs(a[1]) do out[#out+1]=p end
                elseif obj.w>0 then
                    -- A solid disk has a zero-area inner wall in V1.
                    for j=1,12,3 do out[#out+1]={a[j],a[j+1],a[j+2]} end
                end
            end
            exec(code,{color=0x9abcef,sg_c1=0x9abcef,sg_mode=10,sg_n=sides,sg_sz=size,
                       sg_rim=rim,sg_depth=depth})
            return out
        end
        local a,b=draw(old521),draw(shape)
        for j=1,3 do close(a.cap[j],b.cap[j]) end
        close(#a,#b)
        for i,p in ipairs(a) do for j=1,3 do close(p[j],b[i][j]) end end
    end
    for _,n in ipairs({3,7,50,100}) do
        for _,rim in ipairs({0,1,20,4000}) do
            cylinder(75,23,rim,n);cylinder(100,500,rim,n)
        end
    end
end
if old643 and old644 and old645 and old646 and old647 and old648 and old649 and old650 then
    local function glyphs(sub,style,ratio,time,duration,count)
        local old,new={},{}
        local speed=sub%2==0 and -64 or 80
        local text=("ABCDEFGHIJKLMNOPQRSTUVWXYZ"):sub(1,count)
        local origin=({[2]=old643,[3]=old647,[4]=old648,[5]=old649})[sub]
        local layer=({[0]=old650,old644,old645,old646})[style]
        local env={color=0x123456}
        setup()
        obj.effect=function() end
        obj.draw=function() end
        obj.time,obj.totaltime=time,5
        obj.track0,obj.track1,obj.track2,obj.track3=400,speed,sub==2 and duration or 99,sub==2 and 0 or duration
        exec(origin,env)
        for i=1,count do
            obj.index,obj.num=i-1,count
            obj.track0,obj.track1=ratio,100
            obj.alpha,obj.zoom=1,1
            exec(layer,env)
            if obj.alpha>1e-9 then old[i]={obj.ox,obj.oy,obj.zoom,obj.alpha,obj.rz} end
        end
        setup()
        obj.time,obj.totaltime=time,5
        local glyph
        obj.load=function(k,s) if k=="text" then glyph=string.byte(s)-64 end end
        obj.draw=function(x,y,z,scale,alpha,rx,ry,rz)
            if glyph and alpha>1e-9 then new[glyph]={x,y,scale,alpha,rz} end
        end
        exec(sigil,{mh_w=680,mh_h=640,mh_sub=sub,mh_ton=1,mh_txt=text,mh_style=style,mh_rad=200,
                    mh_adj=99,mh_dps=speed,mh_trad=ratio,mh_c1=env.color,mh_dur=duration,mh_blur=0})
        for i=1,count do
            assert((old[i]==nil)==(new[i]==nil),sub.." / "..style.." / "..i)
            if old[i] then for j=1,5 do close(old[i][j],new[i][j]) end end
        end
    end
    for _,ratio in ipairs({0,71,100,150}) do
        for _,duration in ipairs({1.5,-1.5}) do
            for _,time in ipairs({.6,1.17,1.82,2.9,4.14}) do
                glyphs(2,1,ratio,time,duration,4)
                glyphs(2,2,ratio,time,duration,20)
                glyphs(2,3,ratio,time,duration,18)
            end
            for sub=3,5 do glyphs(sub,0,ratio,1.7,duration,13) end
        end
    end
end
if old287 and old289 then
    for _,entry in ipairs({trackline,spline}) do
        for _,fps in ipairs({23.976,30,59.94}) do
            for _,precision in ipairs({25,100,275,500}) do
                setup()
                obj.framerate,obj.totalframe=fps,183
                obj.track0,obj.track2,obj.track3=precision,0,100
                local env={}
                exec(old289,env)
                exec(old_precision,env)
                local expected=obj.totalframe
                obj.totalframe=183
                local n=0
                obj.drawpoly=function(batch) n=n+#batch/4 end
                exec(entry,{family_mode=2,tl_draw=0,tl_mode=1,tl_npts=2,tl_pts={-50,20,110,5},
                            tl_precision=precision,tl_steps=12,tl_prog=100,tl_len=100})
                close(n,expected)
            end
        end
        for _,cfg in ipairs({{65536,100},{15400,500},{52501,275}}) do
            setup()
            obj.framerate,obj.totalframe=30,cfg[1]
            obj.track0,obj.track2,obj.track3=cfg[2],0,100
            local env={}
            exec(old289,env)
            exec(old_precision,env)
            local expected=obj.totalframe
            obj.totalframe=cfg[1]
            local n,last=0,nil
            obj.drawpoly=function(v,arity)
                assert(arity==4 and #v<=4096)
                if n==expected then last=nil end
                if last then close(last[1],v[1][1]);close(last[2],v[1][2]) end
                last=v[#v]
                n=n+#v/4
            end
            exec(entry,{family_mode=2,tl_draw=0,tl_mode=1,tl_npts=2,tl_pts={-50,20,110,5},
                tl_precision=cfg[2],tl_steps=12,tl_prog=100,tl_len=100,tl_guide_on=1,tl_slot=3})
            close(n,2*expected)
            local bus=_G._AUL2_BUS.trackline[3]
            close(bus.count,expected+1)
            assert(#bus.pts<=65537)
            for _,i in ipairs({1,65536,expected+1,2,65537}) do
                local pt=bus.at and bus.at(i) or bus.pts[i]
                close(pt.x,-50+160*(i-1)/expected)
                close(pt.y,20-15*(i-1)/expected)
                close(pt.tx,160/math.sqrt(160^2+15^2))
            end
            assert(obj.alpha>0)
        end
        setup()
        obj.framerate,obj.totalframe=30,77000
        local n,last=0,nil
        obj.drawpoly=function(v)
            assert(#v<=4096)
            if last then close(last,v[1][1]) end
            last=v[#v-1][1]
            n=n+#v/4
        end
        exec(entry,{family_mode=2,tl_draw=3,tl_mode=1,tl_npts=2,tl_pts={0,0,700,0},
            tl_precision=100,tl_tie="strip.png",tl_width=100,tl_repeat=1,tl_left=10,tl_right=20,
            tl_prog=100,tl_len=100})
        close(last,700)
        assert(n>=77000)
        local oldcore,oldlist=B.core,B.media_files
        local files={"1.png","2.png","3.png","4.png"}
        B.core=function() return {} end
        B.media_files=function() return files end
        for _,order in ipairs({{3,1},{2,3,2,4,1},{0,9,1,3}}) do
            local env={ex=order,LINE_R_P={n=4,imagew={},imageh={},imagewh={},imagehh={},path={unpack(files)}}}
            exec(old287,env)
            local orig=env.LINE_R_P
            setup()
            local used={}
            local name
            obj.load=function(k,file)
                assert(k=="image","failed pattern should leave a gap")
                name=file
                if file=="2.png" then return false end
                if file=="4.png" then error("missing source") end
                return true
            end
            obj.drawpoly=function(batch)
                assert(name~="2.png" and name~="4.png")
                for i=1,#batch,4 do
                    local x=(batch[i][1]+batch[i+1][1])*.5
                    used[math.floor(x/20)+1]=name
                end
            end
            exec(entry,{family_mode=2,tl_mode=1,tl_draw=3,tl_dir="fixture",tl_order=order,tl_npts=2,
                        tl_pts={0,0,orig.n*20,0},tl_steps=40,tl_width=20})
            for i=1,orig.n do
                local id=orig.path[i]
                if id=="2.png" or id=="4.png" then assert(used[i]==nil)
                else assert(used[i]==id,tostring(used[i]).." vs "..id) end
            end
        end
        B.core,B.media_files=oldcore,oldlist
    end
end
if old791 then
    local env={}
    setup()
    obj.getoption=function() return "stroke" end
    local pts,more={},{ }
    for block=1,8 do
        local row={}
        for i=1,12 do
            local x=(block-1)*12+i
            row[#row+1]=x
            row[#row+1]=x*.5
        end
        env.anc,obj.track0=row,12
        exec(old791,env)
    end
    close(env.T_strokeTM_N,96)
    for i,value in ipairs(env.T_strokeTM_ancB) do
        if i<=4 then pts[i]=value else more[i-4]=value end
    end
    for _,entry in ipairs({trackline,spline}) do
        local path=geometry(entry,{family_mode=2,tl_mode=1,tl_npts=2,tl_pts=pts,tl_more=more,tl_steps=95})
        close(#path,95*4)
        for i=1,95 do
            local a,b=path[4*i-1],path[4*i]
            close((a[1]+b[1])*.5,env.T_strokeTM_ancB[2*i+1])
            close((a[2]+b[2])*.5,env.T_strokeTM_ancB[2*i+2])
        end
    end
end
if old890 then
    local original_effect=B.render.effect
    local function rings(code,n,rev,border,background,samples)
        setup()
        obj.screen_w,obj.screen_h,obj.time=1281,720,3.125
        obj.track0,obj.track1,obj.track2,obj.track3,obj.check0=362,n,57.5,27000,rev
        local pcm,out={},{}
        for i=1,samples do pcm[i]=((i*42+103)*913)%65536-32768 end
        obj.getaudio=function(_,name,kind,limit)
            assert(name=="audiobuffer" and kind=="pcm" and limit==5000)
            return #pcm,48000,pcm
        end
        local shape,color,width,height
        local function push(...) out[#out+1]={...} end
        obj.load=function(_,name,tint,size)
            shape,color,width,height=name,tint,size,size
        end
        obj.setoption=function(_,target,w,h)
            if target=="tempbuffer" and w then push(w,h) end
        end
        obj.effect=function(name,_,v,_,w,_,h)
            if name=="ぼかし" then push(v) else
                assert(name=="リサイズ")
                width,height=w,h
                if color==0x1e then push(w,h) end
            end
        end
        B.render.effect=function(_,...) obj.effect(...) end
        obj.copybuffer=function(dest,src)
            if src=="cache:wave" or src=="cache:aul2_tr_bg" then shape="bg" end
        end
        obj.draw=function(x,y,_,scale,alpha,_,_,angle)
            if shape=="bg" then push(alpha)
            elseif shape=="円" then push(color,x or 0,y or 0,width*(scale or 1),alpha or 1)
            elseif height>0 then
                local c,s=math.cos(math.rad(angle)),math.sin(math.rad(angle))
                for _,corner in ipairs({{-1,-1},{1,-1},{1,1},{-1,1}}) do
                    local dx,dy=width*corner[1]/2,height*corner[2]/2
                    push(color,x+c*dx-s*dy,y+s*dx+c*dy)
                end
            end
        end
        obj.drawpoly=function(batch,nverts,alpha)
            assert(nverts==4 and alpha==1 and shape=="四角形")
            if color~=0x1e then
                for _,v in ipairs(batch) do push(color,v[1],v[2]) end
            end
        end
        local sizes,counts,rates={6,3,2,5,2.5},{35,78,53},{-5,3,12}
        if code==old890 then
            exec(code,{_1=0x820abc,_2=0x442dea,_3=0x23fd75,_4=0xdf6384,_5=0x11ec17,
                _6=3200,_7=border,_8=sizes,_9=counts,_10=rates,_11=background,_12=53,_13=-25})
        else
            exec(code,{family_mode=0,bar_mode=10,tr_n=n,tr_rev=rev and 1 or 0,tr_size=362,
                tr_len=57.5,tr_max=27000,tr_min=3200,tr_seam=border,tr_w1=0x820abc,tr_w2=0x442dea,
                tr_w3=0x23fd75,tr_c1=0xdf6384,tr_c2=0x11ec17,tr_points=sizes,tr_counts=counts,
                tr_rates=rates,tr_bg=background,tr_fade=53,tr_offset=-25})
        end
        return out
    end
    for _,cfg in ipairs({{2,false,2,0,1},{35,true,0,1,117},{120,false,2,0,5000},{400,true,9,1,5000}}) do
        local original,current=rings(old890,unpack(cfg)),rings(shell,unpack(cfg))
        assert(#current==#original and #current>150)
        for i,row in ipairs(original) do
            assert(#row==#current[i])
            for j,v in ipairs(row) do close(v,current[i][j]) end
        end
    end
    local silence=rings(shell,12,false,99,0,0)
    assert(#silence>150)
    B.render.effect=original_effect
end
if old1096 then
    local previous=B.render.pixel
    for _,c in ipairs{{100,100,0,0,false,0},{317,240,3,12,false,2.124},{4,63,10,120,false,1.25},
                     {103,87,7,12,true,2.125},{1,19,1,50,true,6.99}} do
        setup()
        local w,h,phase,seed,spread
        obj.track0,obj.track1,obj.track2,obj.track3,obj.check0,obj.time=unpack(c)
        obj.load=function(_,_,_,size) w,h=size,size end
        obj.getpixel=function() return w,h end
        obj.effect=function(name,...)
            local t={...}
            if name=="ノイズ" then phase,seed=t[6]*obj.time,t[8]
            elseif name=="色ずれ" then spread=t[2]
            else
                assert(name=="クリッピング")
                w,h=w-t[2]-t[4],h-t[6]-t[8]
            end
        end
        exec(old1096,{})
        obj.clearbuffer=function(_,x,y) close(x,w);close(y,h) end
        local emitted=false
        B.render.pixel=function(_,name,_,_,params)
            assert(name=="ps_gfx_rgb_noise")
            emitted=true
            close(params[1],phase);close(params[2],spread);close(params[4],seed)
        end
        exec(noise,{op_mode=6,op_w=c[1],op_h=c[2],op_drift=c[3],op_rate=c[4],op_square=c[5] and 1 or 0,
            op_spread=50,op_seed=0})
        assert(emitted)
    end
    B.render.pixel=previous
end
if old963 and old959 then
    local pts={-37,22,-30,11,12,-40,55,41}
    local function sample(t,ax,ay,bx,by,cx,cy,dx,dy)
        -- Same four-point oracle for both generations; asymmetric coefficients
        -- catch accidental substitution of a different pair of end tangents.
        local function pair(a,b,c,d)
            return b+t*(c-b)+t*(1-t)*(.23*(b-a)-.41*(d-c))
        end
        return pair(ax,bx,cx,dx),pair(ay,by,cy,dy)
    end
    for _,curve in ipairs{{0,0,0},{1,1,0},{6,2,0},{5,0,1},{1,1,1}} do
        for _,progress in ipairs{0,9,25,50,89,100} do
            setup()
            obj.zoom=1.34
            obj.interpolation=sample
            local env={num2=4,pos=pts,E={},POS={},checkC=curve[2],checkR=curve[3],PL=progress,ZOOM=obj.zoom}
            exec(old963,env)
            obj.track0,obj.track1,obj.track2,obj.track3=300,80,35,800
            obj.rand=function() return 85 end
            local n=0
            obj.drawpoly=function(...)
                local poly={...}
                close((poly[1]+poly[7])*.5,env.Track_x)
                close((poly[2]+poly[8])*.5,env.Track_y)
                n=n+1
            end
            env.h_num,env.h_len,env.speed,env.blink,env.f_col=2,.1,.2,.1,0x9999ff
            exec(old959,env)
            assert(n==12)
            setup()
            obj.zoom=1.34
            obj.scene_id=7
            obj.interpolation=sample
            exec(spline,{family_mode=2,tl_mode=curve[1],tl_closed=curve[3],tl_draw=0,tl_npts=4,
                tl_pts=pts,tl_slot=2,tl_prog=progress,tl_legacy_center=1})
            local entry=_G._AUL2_BUS.trackline[2]
            close(entry.x,env.Track_x);close(entry.y,env.Track_y)
            track(env.Track_x,env.Track_y)
        end
    end
end
if old959 then
    local fx,field=B.render.effect,B.render.procedural
    local function flare_test(legacy,n,opacity,rnd,density,span,reject)
        setup()
        local dims,quads,calls={},{},{}
        obj.scene_id,obj.frame_s=18,12
        _G._AUL2_BUS.trackline={[5]={x=12,y=-21,scene=18,timeline=obj.frame_s+obj.frame}}
        obj.track0,obj.track1,obj.track2,obj.track3=375,72,density,span
        obj.rand=function(lo,hi) assert(lo==0 and hi==100); return rnd end
        obj.getvalue=function(key) return key=="zoom" and 175 or opacity end
        obj.getoption=function() return "none" end
        obj.draw=function() assert(obj.w==40 and obj.h==20) end
        obj.drawpoly=function(...) quads[#quads+1]={...} end
        obj.copybuffer=function(dst,src)
            if dst=="object" then obj.w,obj.h=unpack(dims[src])
            else dims[dst]={obj.w,obj.h} end
            return true
        end
        obj.load=function(kind,shape,color,size)
            calls[#calls+1]={kind,shape,color,size}
            obj.w,obj.h=size,size
        end
        obj.effect=function(name,...)
            if name=="領域拡張" then return end
            calls[#calls+1]={name,...}
            obj.w,obj.h=obj.w+2,obj.h+3
            if reject and name=="極座標変換" then return false end
        end
        B.render.effect=function(_,...) return obj.effect(...) end
        B.render.procedural=B.render.effect
        if legacy then
            exec(old959,{Track_x=12,Track_y=-21,Track_z=0,h_num=n,h_len=.25,speed=.3,
                blink=.8,c_alp=.45,f_col=0x2266cc})
        else
            shader=nil
            exec(flare,{fl_preset=0,of_submode=12,of_path=5,oft_size=375,oft_len=72,oft_density=density,
                oft_span=span,oft_count=n,oft_height=.25,oft_speed=.3,oft_blink=.8,
                oft_alpha=.45,oft_color=0x2266cc})
            close(obj.w,40);close(obj.h,20)
            if reject then assert(#quads==0 and shader=="ps_optical_lens_flare")
            else assert(#quads>0 and not shader) end
        end
        return quads,calls
    end
    local function compare(a,b)
        close(#a,#b)
        for i,v in ipairs(a) do
            close(#v,#b[i])
            for j,k in ipairs(v) do
                if type(k)=="number" then close(k,b[i][j]) else assert(k==b[i][j]) end
            end
        end
    end
    for _,n in ipairs({1,3,8}) do for _,o in ipairs({.41,1}) do
        for _,cfg in ipairs({{17,0,0},{99,65,800},{23,15,0},{10,0,250}}) do
            local q,f=flare_test(true,n,o,unpack(cfg))
            local r,g=flare_test(false,n,o,unpack(cfg))
            compare(q,r);compare(f,g)
        end
    end end
    flare_test(false,2,1,70,35,800,true)
    -- #959: Verify filter objects render layered track_flare via tempbuffer (and fall back cleanly if rejected).
    for _,reject_tb in ipairs({false,true}) do
        setup()
        local dims,quads,copied_back={},{},false
        local target="framebuffer"
        obj.scene_id,obj.frame_s=18,12
        _G._AUL2_BUS.trackline={[5]={x=12,y=-21,scene=18,timeline=obj.frame_s+obj.frame}}
        obj.getinfo=function(k) return k=="filter" end
        obj.rand=function() return 50 end
        obj.getvalue=function(key) return key=="zoom" and 100 or 1 end
        obj.getoption=function(k) return k=="drawtarget" and target or "none" end
        obj.setoption=function(k,v)
            if k=="drawtarget" then
                if reject_tb and v=="tempbuffer" then return false end
                target=v
            end
        end
        obj.drawpoly=function(...)
            assert(target=="tempbuffer","filter flare must draw into tempbuffer")
            quads[#quads+1]={...}
        end
        obj.copybuffer=function(dst,src)
            if dst=="object" and src=="tempbuffer" then copied_back=true; obj.w,obj.h=40,20; return true end
            if dst=="object" then obj.w,obj.h=unpack(dims[src])
            else dims[dst]={obj.w,obj.h} end
            return true
        end
        obj.load=function(_,_,_,size) obj.w,obj.h=size,size end
        obj.effect=function() end
        B.render.effect=function(_,...) return obj.effect(...) end
        B.render.procedural=B.render.effect
        shader=nil
        exec(flare,{fl_preset=0,of_submode=12,of_path=5,oft_size=300,oft_len=80,oft_density=35,
            oft_span=600,oft_count=2,oft_height=.2,oft_speed=.2,oft_blink=.2,
            oft_alpha=.5,oft_color=0x9999ff})
        assert(target=="framebuffer")
        if reject_tb then
            assert(#quads==0 and not copied_back and shader=="ps_optical_lens_flare")
        else
            assert(#quads==12 and copied_back and not shader)
        end
    end
    B.render.effect,B.render.procedural=fx,field
end
if old101 then
    local function coords(legacy,link,locked)
        setup()
        obj.x,obj.y,obj.z=-33.25,17.5,-1
        obj.ox,obj.oy,obj.oz=8,-11,2
        obj.track0,obj.track1,obj.track2,obj.check0=9,-11,12,locked
        local values={["layer13.x"]=19,["layer13.y"]=-27,["layer13.z"]=33}
        obj.getvalue=function(k) return values[k] or 0 end
        if legacy then
            exec(old101,{Link=link,mp={-20,250,0},snap={3,7,12},X=7,Y=8,Z=-15})
        else
            exec(adjust,{xy_drag_lock=locked,xy_parent_mode=1,xy_parent=link,xy_mx=-20,xy_my=250,xy_mz=0,
                xy_sx=100,xy_sy=100,xy_dx=9,xy_dy=-11,xy_dz=12,xy_snap_x=3,xy_snap_y=7,
                xy_snap_z=12,xy_extra_pos={7,8,-15}})
        end
        return {obj.ox,obj.oy,obj.oz}
    end
    for _,link in ipairs{-13,0,13} do for _,lock in ipairs{true,false} do
        local a,b=coords(true,link,lock),coords(false,link,lock)
        for k=1,3 do close(a[k],b[k]) end
    end end
end
if old659 then
    for _,size in ipairs{0,1,127,2000} do
        setup()
        obj.track0,obj.track1,obj.track2,obj.track3=size,81.2,0,255
        local src,dst
        obj.load=function(...) src={...} end
        exec(old659,{name="円"})
        obj.load=function(...) dst={...} end
        exec(adjust,{xy_fig_on=1,xy_fig="円",xy_fig_size=size,xy_fig_r=81.2,xy_fig_g=0,xy_fig_b=255})
        assert(src[1]==dst[1] and src[2]==dst[2])
        for i=3,5 do close(tonumber(src[i]),dst[i]) end
    end
    setup()
    obj.load=function() return false end
    exec(adjust,{xy_fig_on=1,xy_fig="円",xy_fig_size=0,xy_fig_r=0,xy_fig_g=0,xy_fig_b=0})
    close(obj.alpha,0)
end
if old970 then
    local previous=B.render.effect
    local function drive(legacy,index,property,time)
        setup()
        local args
        obj.time=time
        obj.track0,obj.track1,obj.track2,obj.track3=15,-12345,17,-12
        local key=index<=3 and "o"..property or property
        obj[key]=3
        obj.getaudio=function(t)
            if t then t[1],t[2]=2,71 end
            return 2,48000,{2,71}
        end
        if legacy then
            obj.effect=function(...) args={...} end
            exec(old970,{bs=2,bn=2,checkO=1,refpar=string.upper(property),checkE=1,eff="test",tarE="X",
                par="Y",par2="Z",min=index%2==0 and -67 or -300,max=500})
        else
            obj.effect=function(...) if select("#",...)>0 then args={...} end end
            exec(audio,{family_mode=0,band_mode=4,at_mode=3,at_bands=2,at_band=2,at_obj=index-1,at_add=15,
                at_mul=-1.2345,at_fx="test",at_key="X",at_k1="Y",at_k2="Z",at_v1=17,at_v2=-12,
                at_min=index%2==0 and -67 or -300,at_max=500})
        end
        return obj[key],args
    end
    for idx,key in ipairs{"x","y","z","rx","ry","rz","zoom","alpha","cx","cy","cz","sx","sy","sz","aspect"} do
        for _,time in ipairs{-.01,0,1.5} do
            local a,b=drive(true,idx,key,time)
            local c,d=drive(false,idx,key,time)
            close(a,c)
            if time<0 then assert(not b and not d)
            else assert(table.concat(b,",")==table.concat(d,",")) end
        end
    end
    B.render.effect=previous
end
return tostring(checks).." numerical checks passed"
"""

if __name__ == "__main__":
    main()

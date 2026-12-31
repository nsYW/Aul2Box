"""Compare classic effect numeric outputs without launching AviUtl or loading V1 DLLs."""
from check_legacy_workflows import SCRIPT, controls, literal
from verify_all import LuaJITVM, _build_mock_host_lua, find_luajit_dll, split_bundle

SCRIPTS = {
    "warp": ("Lens.anm2", "画像モーフ"), "fit": ("Utility.anm2", "画面フィット"),
    "xy": ("Utility.anm2", "XY微調整"), "cam": ("Camera.cam2", "自動追従"),
    "text": ("Text.anm2", "文字アニメーション"), "light": ("Light.anm2", "3D光源"),
    "gaussian": ("Blur.anm2", "レンズボケ"), "radial": ("Blur.anm2", "動感ブラー"),
    "mirror": ("Utility.anm2", "4対3端埋め"),
    "gradient": ("Color.anm2", "グラデ地図"),
    "scene": ("Transition.scn2", "複合トランジション"),
    "raster": ("Stylize.anm2", "ランダムフィルタ"),
    "ow": ("Lens.anm2", "光学波紋"),
}

CASES = r"""
local B=require('aul2box')
local function close(a,b)
    assert(math.abs(a-b)<1e-9, tostring(a)..' vs '..tostring(b))
end
local function new(t)
    local o=__aul2_make_obj(12,60,t or .4,2,false)
    o.w,o.h,o.zoom,o.ox,o.alpha=160,120,1.25,40,1
    return o
end
local function apply(name,o,options)
    local env=setmetatable({obj=o},{__index=_G})
    setfenv(assert(loadstring(effects[name][1])),env)()
    for k,v in pairs(options or {}) do env[k]=v end
    setfenv(assert(loadstring(effects[name][2],name)),env)()
end
local count=0
for _,i in ipairs({-1000,-100,0,100,315.5}) do
    local o=new()
    apply('xy',o,{xy_zoom=i})
    close(o.zoom,1.25*i/100)
end
local figure={}
local o=new()
o.load=function(...) figure={...} end
apply('xy',o,{xy_fig_on=1,xy_fig='circle',xy_fig_r=118,xy_fig_g=27,xy_fig_b=213,xy_fig_size=121})
assert(figure[1]=='figure' and figure[2]=='circle' and figure[3]==0x761bd5 and figure[4]==121)
_G._AUL2_BUS=nil
apply('light',new(),{l3_action=0,l3_slot=3})
apply('light',new(),{l3_action=0,l3_slot=7})
local lamps=_G._AUL2_BUS.lights3d
assert(lamps.slots[3] and lamps.slots[7])
apply('light',new(),{l3_action=1,l3_slot=3})
assert(not lamps.slots[3] and lamps.slots[7])
apply('light',new(),{l3_action=2})
assert(not next(lamps.slots))
for mode=1,3 do
    local o=new()
    local cam={x=5,y=10,z=-40,tx=-4,ty=7,tz=9,rz=-7}
    o.getoption=function(k) if k=='camera_param' then return cam end end
    o.setoption=function(k,c) if k=='camera_param' then cam=c end end
    apply('cam',o,{act_mode=4,cam_delta=mode,cph_off_x=5,cph_off_y=-3,cph_off_z=40,cam_roll=34})

    close(cam.rz,27)
    close(cam.x,mode==2 and 5 or 10)
    close(cam.y,mode==2 and 10 or 7)
    close(cam.z,mode==2 and -40 or 0)
    close(cam.tx,mode==1 and -4 or 1)
    close(cam.ty,mode==1 and 7 or 4)
    close(cam.tz,mode==1 and 9 or 49)
end
for mode=7,8 do
    local o=new()
    local x,y,geometry
    o.getoption=function() return 'framebuffer' end
    o.setoption=function(k,t,w,h) if k=='drawtarget' and w then x,y=w,h end end
    o.draw=function(...) geometry={...} end
    o.drawpoly=function(t) geometry=t end
    apply('fit',o,{ft_mode=mode,ft_w=315,ft_h=65,ft_px=-60,ft_py=20,ft_zoom=113,ft_angle=-17.5})
    close(x,mode==7 and 317 or 315)
    close(y,mode==7 and 67 or 65)
    if mode==7 then
        close(geometry[1][1],-157.5)
        close(geometry[3][2],32.5)
        close(o.cx,-94.5)
        close(o.cy,6.5)
    else
        close(geometry[4],1.13)
        close(geometry[8],-17.5)
    end
end
for _,m in ipairs({1,8,35}) do
    for lock=0,1 do
        local o=new()
        local coords={}
        o.drawpoly=function(q,n) assert(n==4);for _,p in ipairs(q) do coords[#coords+1]=p end end
        apply('warp',o,{im_mode=3,im_n=2,im_src={-20,0,10,15},im_dst={-10,10,40,20},
                        im_pin_rad={146,219},im_pin_shield={90,77},im_div=m,im_boundary=lock,im_prog=100,im_guide=0,im_radius=200,im_shield=200})
        assert(#coords==4*m*m)
        local function influence(r)
            if r>=1 then return 0 end
            return (2*r+1)*(r-1)^2
        end
        for _,p in ipairs(coords) do
            local u,v=p[4],p[5]
            if lock==1 and (u==0 or v==0 or u==1 or v==1) then
                close(p[1],160*u-80)
                close(p[2],120*v-60)
            end
            if u==.375 and v==.5 then close(p[1],-10); close(p[2],10) end
            if u==.5 and v==.5 and lock==0 then
                local d=math.sqrt(325)
                local a=influence(20/146)*(1-influence(d/77))
                local b=influence(d/219)*(1-influence(20/90))
                close(p[1],10*a+30*b)
                close(p[2],10*a+5*b)
            end
        end

        count=count+#coords
    end
end
for _,n in ipairs({1,8}) do
    for i=0,n-1 do
        for frame=0,32 do
            local o=new(frame/32)
            o.num,o.index=n,i
            o.rand=function(a,b,i,s) return (s+i)% (b-a+1) + a end
            apply('text',o,{ta_cat=4})
            assert(o.zoom==o.zoom and o.alpha==o.alpha)
            if n==8 and frame==6 and i==7 then
                close(o.alpha,1)
                -- #868 uses id=index-1 for both its start and its seed.
                local id,N=i-1,n-1
                local phase=frame/32*4-(N-id)/N
                local jitter=(id-30)/100
                close(o.zoom,1.25*(1+3.5*(1-phase-jitter)))
            end
            if frame==32 then close(o.zoom,1.25);close(o.ox,40);close(o.alpha,1) end
        end
    end
end
local shader,cb
B.render.final_pixel=function(o,name,dst,src,c) shader,cb=name,c end
local nested=new()
nested.getoption=function(k) if k=="drawtarget" then return "tempbuffer" end end
apply('raster',nested,{rf_preset=7,rf_octaves=6,rf_block=87})
assert(shader=='ps_octave_mosaic' and cb[3]==6 and cb[4]==87)
apply('ow',new(),{ow_mode=12,ow_r_axis=45,ow_r_amp=22,ow_r_len=130,ow_r_period=-2})
assert(shader=='ps_angled_raster' and cb[5]==22 and cb[6]==130)
close(cb[3],math.sqrt(.5))
close(cb[4],-math.sqrt(.5))
apply('mirror',new(),{pb_fill=4,pb_mid=-9,pb_deg=-30,pb_mx=0,pb_fade=60})
assert(shader=='ps_soft_mirror' and cb[3]==-9 and cb[5]==60 and cb[6]==0)
close(cb[4],-math.pi/6)
for _,kind in ipairs({'gaussian','radial'}) do
    for _,duration in ipairs({-1,1}) do
        for curve=0,2 do
            for frame=0,40 do
                local t=frame*.05
                local o=new(t)
                o.totaltime=2
                apply(kind,o,{strength=100,mb_preset=1,mb_style=0,lb_preset=0,bk_kernel=1,gauss_quality=0,
                              gauss_rx=5,gauss_ry=5,blur_angle=5,adc_time=duration,adc_delta=40,adc_shape=curve,
                              adc_power=3,adc_fix=1,mix_orig=0})
                local p=math.max(0, duration<0 and t-1 or 1-t)
                local q=curve==0 and p^3 or curve==1 and 1-(1-p)^3 or p<.5 and 4*p^3 or 1-4*(1-p)^3
                local result
                if kind=='gaussian' then
                    assert(shader=='gauss_sep_1d',tostring(shader))
                    result=cb[3]
                else
                    assert(shader=='motion_blur_hdr',tostring(shader))
                    result=cb[4]*100
                end
                close(result,5+40*q)
            end
        end
    end
end
local saved=B.resolve_map
local ffi=require("ffi")
local w,h=64,48
local function shape(inside)
    local a=ffi.new('uint8_t[?]',w*h*4)
    for i=0,w*h-1 do
        local x,y=i%w,math.floor(i/w)
        a[i*4+3]=inside(x,y) and 255 or 0
    end
    return a
end
local rect=shape(function(x,y) return x>=4 and x<=60 and y>=5 and y<40 end)
local disk=shape(function(x,y) return (x-21)^2+(y-25)^2<290 end)
local empty=shape(function() return false end)
local single=shape(function(x,y) return x==4 and y==7 end)
local function trace(prim,sec,params)
    local o=new()
    local out={}
    o.w,o.h=w,h
    o.getpixeldata=function(name) return name=="object" and prim or sec,w,h end
    B.resolve_map=function() return "cache:target" end
    o.drawpoly=function(verts,n)
       assert(n==4)
       for i=1,#verts,4 do
          out[#out+1]={(verts[i][1]+verts[i+2][1])/2,(verts[i][2]+verts[i+2][2])/2}
       end
    end
    params.im_mode,params.im_file_use=4,1
    apply('warp',o,params)
    return out
end
assert(#trace(empty,disk,{})==0)
assert(#trace(rect,empty,{})==0)
assert(#trace(single,disk,{})==1)

local points=trace(rect,disk,{im_prog=100,io_count=24,io_thick=5,io_tangent=1})
assert(#points==48)
close(points[25][1],4-w/2)
close(points[25][2],5-h/2)
B.resolve_map=saved
local function radial(frame,amp,amount)
    local o=new()
    local v
    o.frame=frame
    o.drawpoly=function(q,n) assert(n==3);v=q end
    o.getaudio=function(_,source,kind,n)
        assert(kind=='spectrum')
        local data={}
        for i=1,n do data[i]=i==1 and amp or 0 end
        return n,48000,data
    end
    apply('warp',o,{im_mode=5,ap_fixed=1,ap_n=amount or 8,ap_audio=100,ap_avg=2})
    assert(#v==3*(amount or 8))
    return v[1][1]
end
close(radial(30,1000),160)
close(radial(31,0),120)
close(radial(31,0),120)
close(radial(34,0),80)
close(radial(35,250,1024),100)
local function chart(saving,operation)
    local o=new()
    o.w,o.h=640,360
    local anchors=0
    o.getinfo=function(k) if k=="saving" then return saving end end
    o.setanchor=function(name,n)
        if name=="gr2_nodes" then anchors=n end
    end
    apply('gradient',o,{g_mode=1,gr2_preview=1,gr2_drag=1,gr2_chart_w=500,
                        gr2_nodes={-200,-32,25,0,210,32},gr2_palette=1,
                        gr2_colors={{col=0xff0000,pos=0},{col=0x00ff00,pos=.5},{col=0x0000ff,pos=1}},
                        gbus_op=operation,gbus_id=200})
    assert(shader=='spatial_grad_oklab' and cb[52]==1)
    assert(cb[20]==0 and cb[24]==.55 and cb[28]==1)
    assert(cb[53]==1 and cb[54]==.5 and cb[55]==0)
    if saving then assert(anchors==0 and cb[49]==0)
    else assert(anchors==3 and cb[49]==500) end
end
chart(false,1)
chart(1,1)
chart(true,2)
local sources
B.render.pixel=function(o,name,dst,src,c)
    shader,cb,sources=name,c,src
    return true
end
for _,mode in ipairs({0,5}) do
    for kind=0,3 do
        local o=new(.4)
        o.getvalue=function(k) if k=="scenechange" then return .5 end end
        local vals={family_mode=mode,lp_shape=2,p5_sub_mode=3}
        local key=mode==0 and 'lp_' or 'dot_'
        vals[key..'mat']=kind
        vals[key..'path']='test'
        vals[key..'start']=1.5
        vals[key..'layer']=22
        local loaded
        o.copybuffer=function() return true end
        o.load=function(a,b,c) loaded={a,b,c};return true end
        apply('scene',o,vals)
        assert(shader:match("^[^@]+")==(mode==0 and "scn_lap_mix" or "scn_polka_iris"),tostring(shader))
        if kind==0 then
            assert(not loaded and cb[#cb]==0)
        else
            assert(cb[#cb]==1 and sources[3]=='cache:__aul2_scene_bg')
            if kind==1 then assert(loaded[1]=='image' and loaded[2]=='test') end
            if kind==2 then assert(loaded[1]=='movie' and loaded[2]=='test');close(loaded[3],1.9) end
            if kind==3 then assert(loaded[1]=='layer' and loaded[2]==22) end
        end
    end
end
return 'Gradient preview, contour sampling, audio polygon, transition media, camera offsets, lights, signed zoom, custom canvas, shape, entrance, mosaic, mirror, raster, blur curves and '..count..' warp vertices passed'
"""


def main():
    vm = LuaJITVM(find_luajit_dll(None))
    try:
        core = (SCRIPT / "aul2box.lua").read_text("utf8")
        init = _build_mock_host_lua(SCRIPT) + "\npackage.preload.aul2box=assert(loadstring(" + literal(core) + "))\nreturn 'ok'"
        ok, err = vm.run(init, "bootstrap")
        if not ok:
            raise RuntimeError(err)
        script = ["local effects={}"]
        for key, (file, title) in SCRIPTS.items():
            path = SCRIPT / "[Aul2Box_Pack]" / ("@Aul2Box_" + file)
            body = dict(split_bundle(path.read_text("utf8"), path.stem))[title]
            script.append(f"effects.{key}={{{literal(controls(body,False,''))},{literal(body)}}}")
        ok, status = vm.run("\n".join(script) + "\n" + CASES, "classic effects")
        if not ok:
            raise RuntimeError(status)
        print(status)
    finally:
        vm.close()


if __name__ == "__main__":
    main()


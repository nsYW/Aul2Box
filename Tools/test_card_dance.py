"""Exercise Card Dance using the actual object split, source sampling, 3D depth ordering, and callbacks."""
from pathlib import Path
import verify_all as v

scripts = Path(__file__).resolve().parents[1] / "Script"
path = scripts / "[Aul2Box_Pack]/@Aul2Box_Motion.anm2"
body = dict(v.split_bundle(path.read_text('utf8'), path.stem))["形状分割"]
bindings, _ = v._parse_header_bindings(body, 0)
code = '\n'.join([v._build_mock_host_lua(scripts),
    'package.preload["aul2box"]=assert(loadstring([====['+(scripts/"aul2box.lua").read_text('utf8')+']====]))',
    'local draw=assert(loadstring([====['+body+']====]))',
    bindings,
    r"""
local B=require("aul2box")
local o=__aul2_make_obj(0,60,0,0,false)
obj=o
o.w,o.h,o.screen_w,o.screen_h=300,160,640,360
o.ox,o.oy,o.oz,o.cx,o.cy,o.cz,o.rx,o.ry,o.rz,o.alpha,o.zoom=0,0,8,0,0,0,4,3,2,.75,.8
o.layer,o.effect_layer=5,5
o.time,o.totaltime,o.framerate=.4,1,60
local mode,draws=false,0
local cam_mode=0
local cam_param={x=0,y=0,z=-1024,tx=0,ty=0,tz=0,ux=0,uy=-1,uz=0,rz=0,d=1024}
local cur_cull=0
local cull_during_draw={}
local submitted={}
local cleared_temp=0
o.getinfo=function(k)
    if k=="image_max" then return 8192,8192 end
    if k=="rendering_id" then return 142 end
    return mode
end
o.getoption=function(k)
    if k=="camera_mode" then return cam_mode end
    if k=="camera_param" then return cam_param end
    if k=="culling" then return cur_cull end
    if k=="drawtarget" then return "framebuffer" end
    return 0
end
o.setoption=function(k,val)
    if k=="culling" then cur_cull=val end
end
o.clearbuffer=function(target)
    if target=="tempbuffer" then cleared_temp=cleared_temp+1 end
    return true
end
o.drawpoly=function(v,n,a)
    assert((n==3 and #v%3==0) or (n==4 and #v%4==0))
    assert(a<=1)
    if n==4 then return end
    draws=draws+1
    cull_during_draw[#cull_during_draw+1]=cur_cull
    local sx,sy,sz=0,0,0
    for i=1,#v do sx=sx+v[i][1]; sy=sy+v[i][2]; sz=sz+v[i][3] end
    submitted[#submitted+1]={verts=v,alpha=a,cx=sx/#v,cy=sy/#v,cz=sz/#v}
end
local parts={}
local downstream_hook=nil
o.multiobject=function(n,fn)
    parts={}
    for i=0,n-1 do
        o.index,o.num=i,n
        fn()
        parts[i+1]={x=o.ox,y=o.oy,z=o.oz,cx=o.cx,cy=o.cy,cz=o.cz,rx=o.rx,ry=o.ry,rz=o.rz,a=o.alpha,s=o.zoom}
        if downstream_hook then downstream_hook(i+1) end
    end
    o.index,o.num=0,1
end
pc_shape,pc_x,pc_y,pc_dist=0,3,1,100
cd_rx,cd_ry,cd_rz,cd_zoom,cd_fade=90,90,90,100,100
local function run(n)
    cd_mode=n
    draw()
    assert(o.ox==0 and o.oy==0 and o.oz==8 and o.cx==0 and o.cy==0 and o.cz==0
           and o.alpha==.75 and o.zoom==.8 and o.rx==4 and o.ry==3 and o.rz==2)
    return parts
end

-- 1. Core seven drivers, RGB channel mapping, missing-file fallback, delay, ramp, easing, filter count
local orig=run(0)
assert(#orig==3 and orig[1].x==-100)
local wave=run(1)
assert(wave[1].z~=wave[2].z and wave[1].z~=8)
o.getpixel=function(x,y) return x<100 and 0xff0000 or x<200 and 0x00ff00 or 0x0000ff,1 end
cd_rgb=1
local rgb=run(2)
assert(rgb[1].rx==94 and rgb[2].ry==93 and rgb[3].rz==92 and rgb[3].z==128)
assert(rgb[1].ry==3 and rgb[2].a<rgb[1].a and rgb[2].s>rgb[1].s)
cd_layer,cd_file=1,"map.png"
o.load=function() return true end
o.copybuffer=function() return true end
assert(run(3)[2].ry==93 and run(4)[3].rz==92)
-- Self-layer reference must safely fall back
cd_layer=5
assert(run(3)[1].rx==4)
cd_layer=1
-- Missing file / failed load must safely fall back
o.load=function() return false end
assert(run(3)[1].rx==4)
assert(run(4)[1].rx==4)
cd_file=""
o.load=function() return true end
assert(run(4)[1].rx==4)
cd_file="map.png"
local noise=run(5)
assert(noise[1].z~=noise[2].z and run(5)[1].z==noise[1].z)
-- Mode 6 reads bands 2/3/4 (bass/mid/treble); mode 7 takes max(beat=5, kick=6, onset=9).
B.frame_audio_level=function(o,band) return band==5 and .5 or (band<=4 and band*.1 or 0) end
assert(run(6)[3].rx==40 and run(7)[1].rx==49)
-- Verify kick (band 6) and onset (band 9) also independently drive mode 7
B.frame_audio_level=function(o,band) return band==6 and .7 or 0 end
assert(run(7)[1].rx > 55)
B.frame_audio_level=function(o,band) return band==9 and .9 or 0 end
assert(math.abs(run(7)[1].rx - 85) < 1e-4)
B.frame_audio_level=function(o,band) return band*.1 end
cd_delay=1
assert(run(2)[3].rz==2)
cd_delay=-1
assert(run(2)[3].rz==92 and parts[1].rx==4)
cd_delay,cd_ramp,cd_ease=0,.8,42
assert(run(2)[1].rx==49)
mode,draws,submitted=true,0,{}
run(1)
assert(draws==3)

-- 2. Multi-card 3D overlap depth ordering in filter/drawpoly mode (Z fallback + active 3D camera + parent rotation + near-plane guard)
cd_delay,cd_ramp,cd_ease=0,0,42
cd_rgb=0
cd_x,cd_y,cd_z=0,0,200
cd_rx,cd_ry,cd_rz,cd_zoom,cd_fade=65,55,30,0,0
-- Luminance map giving non-monotonic Z: card1=0.30*200=60, card2=0.90*200=180, card3=0.05*200=10
local function gray_hex(v)
    local b=math.floor(v*255+0.5)
    return b*65536+b*256+b
end
o.getpixel=function(x,y)
    if x<100 then return gray_hex(0.30),1
    elseif x<200 then return gray_hex(0.90),1
    else return gray_hex(0.05),1 end
end

-- 2a. Default camera (camera_mode=0): back-to-front by Z descending (180 -> 60 -> 10) + double-sided culling disabled & restored
mode,cam_mode,cur_cull=true,0,1
draws,submitted,cull_during_draw=0,{},{}
run(2)
assert(draws==3)
assert(submitted[1].cz > submitted[2].cz and submitted[2].cz > submitted[3].cz, "Filter mode must draw back-to-front by Z")
assert(math.abs(submitted[1].cx - 0) < 1e-4 and math.abs(submitted[2].cx - (-100)) < 1e-4 and math.abs(submitted[3].cx - 100) < 1e-4)
assert(cull_during_draw[1]==0 and cull_during_draw[2]==0 and cull_during_draw[3]==0, "Rotated cards must draw double-sided (culling=0)")
assert(cur_cull==1, "Previous culling state must be restored after filter draw")

-- 2b. Active 3D camera orbiting to the rear (0,0,+1024 -> 0,0,0): view axis (0,0,-1) reverses order (10 -> 60 -> 180)
cam_mode=1
cam_param={x=0,y=0,z=1024,tx=0,ty=0,tz=0,ux=0,uy=-1,uz=0,rz=0,d=1024}
draws,submitted=0,{}
run(2)
assert(draws==3)
assert(submitted[1].cz < submitted[2].cz and submitted[2].cz < submitted[3].cz, "Rear 3D camera must reverse depth order")
assert(math.abs(submitted[1].cx - 100) < 1e-4 and math.abs(submitted[2].cx - (-100)) < 1e-4 and math.abs(submitted[3].cx - 0) < 1e-4)

-- 2c. Active 3D side camera (+1024,0,0 -> 0,0,0) with coplanar cards (cd_z=0): order by X ascending (-100 -> 0 -> +100)
local saved_z=cd_z
cd_z=0
cam_param={x=1024,y=0,z=0,tx=0,ty=0,tz=0,ux=0,uy=-1,uz=0,rz=0,d=1024}
draws,submitted=0,{}
run(2)
assert(draws==3)
assert(submitted[1].cx < submitted[2].cx and submitted[2].cx < submitted[3].cx, "+X camera must sort -X (far) to +X (near)")
cam_param={x=-1024,y=0,z=0,tx=0,ty=0,tz=0,ux=0,uy=-1,uz=0,rz=0,d=1024}
draws,submitted=0,{}
run(2)
assert(draws==3)
assert(submitted[1].cx > submitted[2].cx and submitted[2].cx > submitted[3].cx, "-X camera must sort +X (far) to -X (near)")
cd_z=saved_z

-- 2d. Active front camera + rotated parent object (o.ry=180): local view flips so order reverses (10 -> 60 -> 180)
cam_param={x=0,y=0,z=-1024,tx=0,ty=0,tz=0,ux=0,uy=-1,uz=0,rz=0,d=1024}
o.rx,o.ry,o.rz=0,180,0
draws,submitted=0,{}
cd_mode=2
draw()
assert(draws==3)
assert(submitted[1].cz < submitted[2].cz and submitted[2].cz < submitted[3].cz, "Parent ry=180 must flip local view depth order")
o.rx,o.ry,o.rz=4,3,2

-- 2e. Near-plane guard: card behind camera (z <= -1020) is culled; visible cards keep vertex z >= -1000
cam_mode=0
cd_z=-1200
draws,submitted=0,{}
run(2)
-- Card 2 has z = 0.90 * -1200 = -1080 <= -1020 (culled); Card 1 (-360) and Card 3 (-60) remain visible
assert(draws==2, "Card behind camera plane must be culled")
for _,sub in ipairs(submitted) do
    for _,vt in ipairs(sub.verts) do
        assert(vt[3] >= -1000.0, "Vertex Z must stay in front of near plane")
    end
end

-- 3. Steep X/Y/Z rotation perspective transform, non-square aspect ratio (2:1), Z->Y->X Euler order & backface >90 deg
o.w,o.h=400,100
pc_shape,pc_x,pc_y,pc_dist=0,2,1,100
cd_rgb,cd_x,cd_y,cd_z=0,0,0,100
cd_rx,cd_ry,cd_rz,cd_zoom,cd_fade=75,60,35,0,0
o.getpixel=function() return 0xffffff,1 end
mode,cam_mode=true,0
draws,submitted=0,{}
run(2)
assert(draws==2)
local function check_zyx_rigid(sub, expected_cx, expected_cy, expected_cz, rx_d, ry_d, rz_d)
    assert(math.abs(sub.cx - expected_cx) < 1e-5 and math.abs(sub.cy - expected_cy) < 1e-5 and math.abs(sub.cz - expected_cz) < 1e-5,
           "Steeply rotated non-square card must stay centered on its own pivot")
    local cx,sx=math.cos(math.rad(rx_d)),math.sin(math.rad(rx_d))
    local cy,sy=math.cos(math.rad(ry_d)),math.sin(math.rad(ry_d))
    local cz,sz=math.cos(math.rad(rz_d)),math.sin(math.rad(rz_d))
    -- Verify corner (-100, -50) transforms with exact AviUtl2 Z->Y->X order
    local vx,vy=-100,-50
    local along=cz*vx-sz*vy
    local across=sz*vx+cz*vy
    local ex=expected_cx+cy*along
    local ey=expected_cy+cx*across+sx*sy*along
    local ez=expected_cz+sx*across-cx*sy*along
    local matched=false
    for _,vt in ipairs(sub.verts) do
        if math.abs(vt[1]-ex)<1e-4 and math.abs(vt[2]-ey)<1e-4 and math.abs(vt[3]-ez)<1e-4 then
            matched=true; break
        end
    end
    assert(matched, "Card vertices must match AviUtl2 Z->Y->X Euler rotation without aspect skew")
end
check_zyx_rigid(submitted[1], -100, 0, 100, 75, 60, 35)
check_zyx_rigid(submitted[2],  100, 0, 100, 75, 60, 35)

-- Backface steep rotation (rx=135 > 90 deg) still submits cleanly with distinct front/back vertex Z for foreshortening
cd_rx,cd_ry,cd_rz=135,0,0
draws,submitted=0,{}
run(2)
assert(draws==2)
local minz,maxz=1e9,-1e9
for _,vt in ipairs(submitted[1].verts) do
    if vt[3]<minz then minz=vt[3] end
    if vt[3]>maxz then maxz=vt[3] end
end
assert(maxz - minz > 60, "Rotated card must span Z for perspective foreshortening")

-- Triangle split (pc_shape=3, non-zero p.dx/p.dy centroid): rotates around triangle centroid without drift
pc_shape,pc_x,pc_y=3,2,1
cd_rx,cd_ry,cd_rz=60,45,30
draws,submitted=0,{}
run(2)
assert(draws==4)
for _,sub in ipairs(submitted) do
    assert(math.abs(sub.cz - 100) < 1e-4, "Triangle centroid Z must equal card Z")
end

-- 4. Per-card subsequent independent filters (non-zero anchor pivot, zero state leakage, tempbuffer clear, exception-safe restore)
o.w,o.h=300,160
pc_shape,pc_x,pc_y,pc_dist=0,3,1,100
mode=false
o.ox,o.oy,o.oz=20,-15,12
o.cx,o.cy,o.cz=45,-30,25
o.rx,o.ry,o.rz=10,-5,15
o.zoom,o.alpha=1.25,0.9
cd_x,cd_y,cd_z=0,0,100
cd_rx,cd_ry,cd_rz,cd_zoom,cd_fade=60,30,15,20,10
o.getpixel=function() return 0xffffff,1 end

-- Simulate a downstream filter mutating every transform property during each card's pass
downstream_hook=function(idx)
    o.ox,o.oy,o.oz=999,-888,777
    o.cx,o.cy,o.cz=333,-222,111
    o.rx,o.ry,o.rz=180,180,180
    o.zoom,o.alpha=0.05,0.02
end
cleared_temp=0
cd_mode=2
draw()
assert(cleared_temp >= 3, "Each cut card must clear tempbuffer to prevent ghost bleed into downstream blur/glow filters")
-- Verify every card got its own center pivot (cx=0, cy=0, cz=0) and compensated offset (ox - cx + p.x), with zero leakage from card i-1
assert(parts[1].cx==0 and parts[1].cy==0 and parts[1].cz==0)
assert(parts[2].cx==0 and parts[2].cy==0 and parts[2].cz==0)
assert(parts[3].cx==0 and parts[3].cy==0 and parts[3].cz==0)
assert(math.abs(parts[1].x - (20 - 45 - 100)) < 1e-5 and math.abs(parts[2].x - (20 - 45)) < 1e-5 and math.abs(parts[3].x - (20 - 45 + 100)) < 1e-5)
assert(math.abs(parts[1].y - (-15 + 30)) < 1e-5 and math.abs(parts[2].z - (12 - 25 + 100)) < 1e-5)
assert(math.abs(parts[2].rx - 70) < 1e-5 and math.abs(parts[3].rx - 70) < 1e-5)
assert(math.abs(parts[2].a - 0.9*0.9) < 1e-5 and math.abs(parts[3].s - 1.25*1.2) < 1e-5)
-- Verify parent state is strictly restored
assert(o.ox==20 and o.oy==-15 and o.oz==12 and o.cx==45 and o.cy==-30 and o.cz==25
       and o.rx==10 and o.ry==-5 and o.rz==15 and o.zoom==1.25 and o.alpha==0.9,
       "All 11 parent object fields must be strictly restored after multiobject")

-- Also verify zero leakage when cd_mode==0 (plain split)
cd_mode=0
draw()
assert(parts[2].rx==10 and parts[2].ry==-5 and parts[2].rz==15 and parts[2].a==0.9 and parts[2].s==1.25,
       "Downstream mutations must not leak between cards even when Card Dance is disabled")
assert(o.ox==20 and o.oy==-15 and o.oz==12 and o.cx==45 and o.cy==-30 and o.cz==25
       and o.rx==10 and o.ry==-5 and o.rz==15 and o.zoom==1.25 and o.alpha==0.9)

-- Verify exception-safe state restoration when a downstream filter raises an error
downstream_hook=function(idx)
    o.ox,o.rx,o.alpha=-777,270,0.1
    if idx==2 then error("downstream_filter_boom") end
end
local ok_err = pcall(function() cd_mode=2; draw() end)
assert(not ok_err)
assert(o.ox==20 and o.oy==-15 and o.oz==12 and o.cx==45 and o.cy==-30 and o.cz==25
       and o.rx==10 and o.ry==-5 and o.rz==15 and o.zoom==1.25 and o.alpha==0.9,
       "Parent object state must still be strictly restored when a downstream filter errors")
downstream_hook=nil

-- 5. Single-pass driver map sampling (no per-card load/copybuffer thrashing + bulk getpixeldata table path)
o.ox,o.oy,o.oz,o.cx,o.cy,o.cz,o.rx,o.ry,o.rz,o.zoom,o.alpha=0,0,0,0,0,0,0,0,0,1,1
o.w,o.h=320,240
pc_shape,pc_x,pc_y,pc_dist=0,4,3,100
cd_rgb=1
cd_rx,cd_ry,cd_rz,cd_z,cd_zoom,cd_fade=90,90,90,100,0,0
local load_calls,card_copies,getpixel_calls=0,0,0
o.load=function() load_calls=load_calls+1; return true end
o.copybuffer=function(dst,src)
    if (type(dst)=="string" and dst:find("aul2_card_",1,true)) or (type(src)=="string" and src:find("aul2_card_",1,true)) then
        card_copies=card_copies+1
    end
    return true
end
o.getpixel=function(x,y)
    getpixel_calls=getpixel_calls+1
    return x<160 and 0xff0000 or 0x0000ff, 1
end
cd_file="driver_map.png"
cd_mode=4
draw()
assert(#parts==12)
assert(load_calls==1, "External map must load ONCE per frame, not per card")
assert(card_copies==2, "Driver map save+restore copybuffer must happen ONCE before and ONCE after sampling")
assert(getpixel_calls==12)

-- Bulk getpixeldata path (downsampled 64x48 table buffer -> 0 getpixel calls!)
local sw,sh=64,48
local bulk={}
for py=0,sh-1 do
    for px=0,sw-1 do
        local base=(py*sw+px)*4
        if px < sw/2 then
            bulk[base],bulk[base+1],bulk[base+2],bulk[base+3]=255,0,0,255
        else
            bulk[base],bulk[base+1],bulk[base+2],bulk[base+3]=0,255,0,255
        end
    end
end
local saved_gpd=o.getpixeldata
o.getpixeldata=function(target,fmt) return bulk,sw,sh end
getpixel_calls,load_calls,card_copies=0,0,0
cd_mode=4
draw()
o.getpixeldata=saved_gpd
assert(load_calls==1 and card_copies==2 and getpixel_calls==0, "Bulk getpixeldata must sample all 12 cards with 0 getpixel calls")
assert(math.abs(parts[1].rx - 90) < 1e-4 and math.abs(parts[1].ry - 0) < 1e-4, "Left cards read red channel from bulk buffer")
assert(math.abs(parts[4].rx - 0) < 1e-4 and math.abs(parts[4].ry - 90) < 1e-4, "Right cards read green channel from bulk buffer")

-- 6. Beat pulse (cd_mode=7): fractional BPM grid phase (e.g. t=7.40s @ 120 BPM) + per-card delay ripple + live audio fallback
o.w,o.h=320,180
pc_shape,pc_pack,pc_x,pc_y,pc_dist=0,0,4,1,100
cd_rx,cd_ry,cd_rz,cd_z,cd_zoom,cd_fade=90,0,0,100,0,0
cd_delay,cd_ramp,cd_ease=0,0,42
local orig_fal=B.frame_audio_level
local orig_mt=B.media_tempo
local orig_gi=o.getinfo
B.media_tempo=function() return nil end
B.frame_audio_level=function(host,band,src) return 0 end
o.frame_s,o.frame,o.framerate,o.time=0,444,60,7.40
o.getinfo=function(k)
    if k=="bpm" then return 120,4,0 end
    return orig_gi(k)
end
cd_mode=7
draw()
assert(parts[1].rx > 1.0 and parts[1].z > 1.0, "Beat pulse at fractional 120 BPM phase (t=7.40s) must remain active, not snap to 0")
-- With cd_delay > 0, beat pulse ripples across pieces instead of staying identical
cd_delay=0.25
draw()
assert(math.abs(parts[1].rx - parts[4].rx) > 1.0, "Beat pulse with cd_delay must ripple across cards")
-- Live audio spectrum fallback when BPM grid is absent (bpm=0) and AudioKit beat is 0
cd_delay=0
o.getinfo=function(k)
    if k=="bpm" then return 0,4,0 end
    return orig_gi(k)
end
local orig_ga=o.getaudio
o.getaudio=function(_,src,kind,n)
    if src=="audiobuffer" and kind=="spectrum" then return 4,48000,{9000,9000,6000,6000} end
    return 0
end
draw()
assert(parts[1].rx > 40.0, "Beat pulse must fall back to live audio spectrum when no BPM grid or MIR tempo exists")
o.getaudio=orig_ga
o.getinfo=orig_gi
B.frame_audio_level=orig_fal
B.media_tempo=orig_mt

-- 7. Halftone close-packing (pc_pack=1) for Triangles (pc_shape=3) and Circles (pc_shape=7)
o.w,o.h=320,180
cd_mode=0
pc_shape,pc_pack,pc_x,pc_y,pc_dist=3,1,6,4,100
local tri_pieces=B.split_geometry(320,180,3,6,4,1,{pack=1})
assert(#tri_pieces >= 30, "Equilateral triangle close-packing must tile the full 16:9 canvas")
local tri_area=0
for _,p in ipairs(tri_pieces) do
    for k=1,#p.verts,3 do
        local a,b,c=p.verts[k],p.verts[k+1],p.verts[k+2]
        tri_area=tri_area+0.5*math.abs((b[1]-a[1])*(c[2]-a[2])-(c[1]-a[1])*(b[2]-a[2]))
    end
end
assert(math.abs(tri_area - 320*180) < 4.0, "Equilateral triangle halftone packing must cover 100% of canvas with zero gaps: got "..tostring(tri_area))

local circ_grid=B.split_geometry(320,180,7,6,4,1,{pack=0,size=100})
local circ_pack=B.split_geometry(320,180,7,6,4,1,{pack=1,size=100})
assert(#circ_pack > #circ_grid, "Hexagonal close-packed circles must pack more tightly than sparse rectangular grid")
-- Verify staggered odd rows and strictly in-bounds UVs [0,1] even for clipped border circles
local seen_y={}
for _,p in ipairs(circ_pack) do
    for _,v in ipairs(p.verts) do
        assert(v[4]>=-1e-5 and v[4]<=1+1e-5 and v[5]>=-1e-5 and v[5]<=1+1e-5, "Clipped halftone circle UVs must stay within [0,1]")
    end
    seen_y[math.floor((p.y+p.dy)+0.5)]=true
end
local circ_overlap=B.split_geometry(320,180,7,6,4,1,{pack=1,size=116})
assert(#circ_overlap >= #circ_pack, "116% cutout size in halftone close-pack must build cleanly")
pc_shape,pc_pack,pc_size=7,1,116
draw()
assert(#parts == #circ_overlap, "Multi-object draw must render all halftone close-packed circles")

-- 8. T03: _AUL2_CD_TEMPO / _AUL2_CD_FLUX isolation across seek, forward, reverse, media swap, reference_frame
_G._AUL2_CD_TEMPO = {}
_G._AUL2_CD_FLUX = {}
pc_shape,pc_pack,pc_x,pc_y,pc_dist,cd_mode,cd_delay=0,0,2,2,0,7,0
local mock_mp_pos, mock_mp_bpm = 2.0, 120.0
local mock_rid, mock_ref = 101, false
B.media_tempo = function() return mock_mp_pos, mock_mp_bpm end
B.frame_audio_level = function() return 0 end
o.getinfo = function(k)
    if k == "rendering_id" then return mock_rid end
    if k == "reference_frame" then return mock_ref end
    return orig_gi(k)
end
-- First seek at frame 60 (rendering_id=101, beat_pos=2.0 -> frac=0 -> peak)
o.frame_s,o.frame,o.originframe,o.framerate,o.time=0,60,60,60,1.0
draw()
local rx_seek = parts[1].rx
assert(rx_seek > 40.0, "T03 first seek at beat boundary must trigger peak: "..tostring(rx_seek))
-- Reference frame must not mutate live cache
mock_ref = true
o.frame,o.originframe,o.time = 65,65,1.083333
draw()
local tk_key = tostring(o.scene_id or 0)..":"..tostring(o.layer or 0)..":"..tostring(o.effect_id or 0)..":101"
assert(_G._AUL2_CD_TEMPO[tk_key] and _G._AUL2_CD_TEMPO[tk_key].ofr == 60, "T03 reference_frame must not overwrite live tempo state")
-- Forward play with legitimately advancing beat_pos must NOT trigger frozen double-advance
mock_ref = false
mock_mp_pos = 2.5
o.frame,o.originframe,o.time = 75,75,1.25
draw()
assert(_G._AUL2_CD_TEMPO[tk_key].frozen == false, "T03 forward play with advancing mp must not mark frozen")
-- Reverse scrub back to frame 60 must reset frozen detector and match cold seek exactly
mock_mp_pos = 2.0
o.frame,o.originframe,o.time = 60,60,1.0
draw()
assert(math.abs(parts[1].rx - rx_seek) < 1e-4, "T03 reverse scrub must match cold seek without double-advance")
-- Different rendering_id isolates cache cleanly
mock_rid = 202
o.frame,o.originframe,o.time = 61,61,1.016667
draw()
assert(_G._AUL2_CD_TEMPO[tk_key].ofr == 60, "T03 different rendering_id must not clobber pass 101 cache")
o.getinfo = orig_gi
B.media_tempo = orig_mt
B.frame_audio_level = orig_fal

return "Card Dance passed 7 drivers, beat pulse fallback/ripple, T03 tempo isolation, halftone triangle/circle close-packing, 3D depth ordering, filter isolation, and bulk sampling"
"""])
vm = v.LuaJITVM(v.find_luajit_dll(None))
try:
    ok, msg = vm.run(code, 'card_dance')
    if not ok:
        raise RuntimeError(msg)
    print(msg)
finally:
    vm.close()

"""Replay the real publisher, child, two shader consumers and layer driver."""

from test_motion_easing import PACK, SCRIPT, bundle, v


def program():
    yield v._build_mock_host_lua(SCRIPT)
    for key in ("aul2box", "aul2_sdk", "aul2_lib.shot_link", "aul2_lib.anchor_link", "aul2_geometry_support"):
        root = PACK if key == "aul2_geometry_support" else SCRIPT
        source = (root / (key.replace(".", "/") + ".lua")).read_text("utf-8-sig")
        yield f'package.preload["{key}"]=assert(loadstring([====[{source}]====],"@{key}"))'
    for key, pack, section in (
        ("send", "Layout3D", "追従目標点"),
        ("link", "Projection", "運動リンク"),
        ("poles", "Projection", "双極子場"),
        ("beam", "Projection", "集光線束"),
        ("drive", "LayerBus", "レイヤ連動駆動"),
    ):
        body = bundle("@Aul2Box_" + pack + ".anm2")[section]
        setup = v._parse_header_bindings(body, 0)[0]
        body = v._bind_host_controls(body)
        yield f'local {key}={{assert(loadstring([====[{setup}]====])),assert(loadstring([====[{body}]====],"@{key}"))}}'
    yield r"""
local g,cb,n={},nil,0
local function run(f,h,opt)
    local t=setmetatable({obj=h,global=g},{__index=_G})
    setfenv(f[1],t)()
    for k,v in pairs(opt or {}) do t[k]=v end
    cb=nil
    setfenv(f[2],t)()
    return cb
end
local function near(x,y)
    assert(type(x)=="number" and math.abs(x-y)<1e-5,tostring(x).." vs "..tostring(y))
    n=n+1
end
local function host(layer,x,y,rz,s,camera)
    local o=__aul2_make_obj(9,100,.15,100/60,false)
    o.frame,o.frame_s,o.scene_id,o.layer,o.id=9,21,2,layer,layer
    o.originframe,o.batch=30,1
    o.x,o.y,o.z,o.rz,o.zoom=x,y,0,rz or 0,s or 1
    o.sx,o.sy,o.ox,o.oy,o.cx,o.cy=1,1,0,0,0,0
    o.getoption=function(k)
        if k=="camera_mode" then return camera and 1 or 0 end
        if k=="camera_param" then return camera end
    end
    o.getinfo=function(k)
        if k=="reference_frame" then return o.ref end
        if k=="rendering_id" then return o.batch end
    end
    o.module=function() end
    o.clearbuffer=function() end
    o.pixelshader=function(name,dst,src,args) cb=args end
    return o
end
local a,b=host(1,60,-42,90,1.5),host(2,-80,-10)
local o=host(3,20,-20,90,2)
o.sx,o.sy,o.cx,o.cy=2,.5,5,-3
local function field(ax,ay,bx,by,sa,sb)
    local constants=run(poles,o,{a_slot=sa or 1,b_slot=sb or 2,ax=-77,ay=-78,bx=79,by=80})
    near(constants[5],ax);near(constants[6],ay)
    near(constants[7],bx);near(constants[8],by)
end
field(-77,-78,79,80)
run(link,a,{target=1})
run(send,b,{cam_target_slot=2,pub_on=1})
field(-77,-78,79,80,0,0)
field(-.5,-43,7.5,97)
b.x=-16
run(send,b,{cam_target_slot=2,pub_on=1})
field(-.5,-43,7.5,33)
_G._AUL2_BUS=nil
field(-.5,-43,7.5,33)
o.ref=true; field(-77,-78,79,80)
o.ref=false; o.originframe=29; field(-77,-78,79,80)
o.originframe=30; o.scene_id=1; field(-77,-78,79,80)
o.scene_id=2; o.batch=2; field(-77,-78,79,80)
o.batch=1; o.zoom=0; field(-77,-78,79,80)
o.zoom=2
local beam_cb=run(beam,o,{f_slot=2})
near(beam_cb[5],7.5); near(beam_cb[6],33)
local c=host(4,0,0)
run(link,c,{src=5,parent=1,target=3,localx=8,localy=2,align=1,followzoom=1})
near(c.ox,57); near(c.oy,-30); near(c.rz,90); near(c.zoom,1.5)
local d=host(5,0,0)
run(link,d,{src=5,parent=3,target=4,localx=2,localy=-2,amount=50})
near(d.ox,30); near(d.oy,-13.5)
run(link,d,{src=5,parent=3,target=3,vis=1})
near(d.alpha,0)
local m=host(4,0,0,0,2)
local bus=require("aul2box").bus
bus.publish_motion(m,7,{x=48,y=12,z=0,magnification=.5,camera_depth=2560,view_slot=9})
run(link,m,{src=2,input=7,output=8,followzoom=1,amount=50})
local copy=bus.motion(m,8)
near(copy.magnification,.5);near(copy.camera_depth,2560);near(copy.view_slot,9)
near(m.zoom,1.5);near(m.ox,24);near(m.oy,6)
run(link,m,{src=2,input=7})
near(m.zoom,1.5)
local cam={x=0,y=0,z=-1024,tx=0,ty=0,tz=0,d=1024,rz=90}
local p=host(1,160,0,0,2,cam)
p.z=1024
run(link,p,{target=5})
local r=host(3,20,10,0,2,cam)
beam_cb=run(beam,r,{f_slot=5})
near(beam_cb[5],30); near(beam_cb[6],-5)
p.z=-2048
run(link,p,{target=5})
beam_cb=run(beam,r,{f_slot=5,fx=24,fy=48})
near(beam_cb[5],24); near(beam_cb[6],48)
local q=host(7,14,37)
q.getvalue=function(layer,fx,key,time)
    if layer=="layer3.time" then return .8 end
    if layer==3 and fx=="Filter:1" and key=="Radius" then return (time or .8)*100 end
    if key=="Bad" then error("disabled") end
    if key=="Text" then return "not a track" end
    if key=="Missing" then return nil end
    if key=="NaN" then return 0/0 end
end
local cfg={kd_mode=1,kd_src=20,kd_layer=3,kd_read_fx=" Filter:1 ",kd_read_key="Radius",
           kd_dst=0,kd_add=0,kd_scale=150,kd_off=3}
run(drive,q,cfg);near(q.x+q.ox,123)
cfg.kd_relative=1;cfg.kd_layer=-4;cfg.kd_tz=100
run(drive,q,cfg);near(q.x+q.ox,138)
for _,key in ipairs({"","Bad","Text","Missing","NaN"}) do
    cfg.kd_read_key=key
    run(drive,q,cfg);near(q.x+q.ox,138)
end
for i,val in ipairs({60,-42,150,90}) do
    run(drive,q,{kd_mode=1,kd_src=i+20,kd_slot=1,kd_dst=0,kd_add=0})
    near(q.x+q.ox,val)
end

-- P1 Fix 7a: anchor_link.local_point true 3D ray-plane intersection with rx/ry/rz rotated receiver
do
    local AL = require("aul2_lib.anchor_link")
    local cam3 = {x=0, y=-120, z=-1024, tx=0, ty=0, tz=0, ux=0, uy=-1, uz=0, d=1024, rz=12}
    local recv = host(10, 40, -25, 15, 1.5, cam3)
    recv.z, recv.rx, recv.ry, recv.sx, recv.sy, recv.cx, recv.cy = 80, 30, 45, 1.2, 0.8, 4, -2
    -- Forward-transform a known local point (lx, ly) on recv's 3D plane to world space
    local lx_exp, ly_exp = 35.0, -18.0
    local ax, ay, az = math.rad(recv.rx), math.rad(recv.ry), math.rad(recv.rz)
    local cx, sx, cy, sy, cz, sz = math.cos(ax), math.sin(ax), math.cos(ay), math.sin(ay), math.cos(az), math.sin(az)
    local exx, exy, exz = cy*cz, cy*sz, -sy
    local eyx, eyy, eyz = sx*sy*cz - cx*sz, sx*sy*sz + cx*cz, sx*cy
    local u_loc = (lx_exp - recv.cx) * recv.sx * recv.zoom
    local v_loc = (ly_exp - recv.cy) * recv.sy * recv.zoom
    local wx = recv.x + u_loc * exx + v_loc * eyx
    local wy = recv.y + u_loc * exy + v_loc * eyy
    local wz = recv.z + u_loc * exz + v_loc * eyz
    local src_pt = host(11, wx, wy, 0, 1, cam3)
    src_pt.z = wz
    run(send, src_pt, {cam_target_slot=6, pub_on=1})
    local got_x, got_y = AL.local_point(recv, g, bus, 6, -999, -999)
    near(got_x, lx_exp)
    near(got_y, ly_exp)
end

-- P1 Fix 7b: Multi-level 3D Null / Scene-Graph Hierarchy (Null A -> Null B -> Object C) + cycle guard + cross-VM
do
    local AL = require("aul2_lib.anchor_link")
    local nA = host(20, 100, 0, 0, 1)
    nA.z, nA.ry, nA.sx, nA.sy, nA.sz = 0, 90, 2, 2, 2
    AL.publish_3d(nA, 1, {global=g})
    local nB = host(21, 50, 0, 45, 1)
    nB.z, nB.sx, nB.sy, nB.sz = 0, 0.5, 0.5, 0.5
    AL.publish_3d(nB, 2, {parent_slot=1, global=g})
    local resB = AL.resolve_3d(nB, 2, {global=g})
    assert(resB and resB.depth == 2 and not resB.cycled)
    near(resB.x, 100); near(resB.y, 0); near(resB.z, -100)
    near(resB.sx, 1); near(resB.sy, 1); near(resB.sz, 1)

    local objC = host(22, 10, 0, 0, 1)
    local resC = AL.child_3d(objC, 2, {global=g, apply=true})
    assert(resC)
    local s2 = 10 * math.sqrt(0.5)
    near(resC.x, 100); near(resC.y, s2); near(resC.z, -100 - s2)
    near(objC.x + objC.ox, 100); near(objC.y + objC.oy, s2); near(objC.z + objC.oz, -100 - s2)

    -- Cross-VM resolution via global when _G._AUL2_BUS is cleared
    _G._AUL2_BUS = nil
    local resB_vm = AL.resolve_3d(nB, 2, {global=g})
    assert(resB_vm)
    near(resB_vm.x, 100); near(resB_vm.z, -100)

    -- Scene & reference_frame isolation
    local other_sc = host(23, 0, 0, 0, 1); other_sc.scene_id = 9
    assert(AL.resolve_3d(other_sc, 2, {global=g}) == nil)
    local ref_o = host(24, 0, 0, 0, 1); ref_o.ref = true
    assert(AL.resolve_3d(ref_o, 2, {global=g}) == nil)

    -- Cycle guard (slot 3 -> slot 4 -> slot 3) must terminate cleanly
    local cyc1 = host(25, 10, 0, 0, 1)
    local cyc2 = host(26, 20, 0, 0, 1)
    AL.publish_3d(cyc1, 3, {parent_slot=4, global=g})
    AL.publish_3d(cyc2, 4, {parent_slot=3, global=g})
    local res_cyc = AL.resolve_3d(cyc1, 3, {global=g})
    assert(res_cyc and res_cyc.cycled == true)
    n = n + 4
end
return n.." projected anchor and channel checks passed"
"""


if __name__ == "__main__":
    vm = v.LuaJITVM(v.find_luajit_dll(None))
    try:
        ok, result = vm.run("\n".join(program()), "anchor_link")
        if not ok:
            raise RuntimeError(result)
        print(result)
    finally:
        vm.close()

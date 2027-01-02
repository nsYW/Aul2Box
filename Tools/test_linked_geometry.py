"""Regression checks for timeline-linked geometry. Runs without the editor."""
from test_physics_units import PACK, SCRIPT, v


def source():
    yield v._build_mock_host_lua(SCRIPT)
    for name, folder in (("aul2box", SCRIPT), ("aul2_pivot", PACK),
                         ("aul2_sdk", SCRIPT), ("aul2_geometry_support", PACK)):
        text = (folder / (name + ".lua")).read_text("utf-8-sig")
        yield f'package.preload["{name}"]=assert(loadstring([====[{text}]====],"@{name}"))'
    text = (PACK / "@Aul2Box_Particle.anm2").read_text("utf-8-sig")
    morph = dict(v.split_bundle(text, "@Aul2Box_Particle"))["面粒子モーフ"]
    yield f'local morph=assert(loadstring([====[{morph}]====],"@surface"))'
    text = (PACK / "@Aul2Box_Contour.anm2").read_text("utf-8-sig")
    patch = dict(v.split_bundle(text, "@Aul2Box_Contour"))["頂点パッチ"]
    yield f'local patch=assert(loadstring([====[{patch}]====],"@triangle"))'
    yield r"""
local phys=require("aul2_pivot")
local x={[0]=-320,0,83,166,249,332,415}
local function pose(i,t)
 return phys.pose(x,200,36,64,1080,2700,.38,.17,.23,t,i)
end
local impact={}
for fr=0,120 do
 for i=1,#x do
  local px,py,az=pose(i,fr/60)
  local theta=math.rad(az+90)
  local c,s=math.cos(theta),math.sin(theta)
  assert(math.abs(px+.5*(36*c-200*s)-x[i]-18)<1e-6,"sliding base")
  assert(math.abs(py+.5*(200*c+36*s))<1e-6,"floating base")
  if az>-89 and not impact[i] then impact[i]=fr end
 end
end
for k=2,#x do assert(impact[k] and impact[k]>impact[k-1],"out of order") end
local _,_,angle=pose(5,1.8)
pose(2,.25)
assert(select(3,pose(5,1.8))==angle,"rewind changed contact")
for i=4,#x do x[i]=x[i]+220 end
assert(select(3,pose(5,1.8))==-90,"gap didn't stop propagation")
x[2]=10
assert(not pose(2,.4),"overlapping input must be rejected")
local bus=require("aul2box").bus
local g={}
local id=8
local function owner(origin,scene,ref)
 return {originframe=origin,scene_id=scene,getinfo=function(k)
   if k=="rendering_id" then return id end
   if k=="reference_frame" then return ref end
 end}
end
local o=owner(88,5,false)
bus.publish_view(o,g,2,{x=85,y=-2,z=-355,tx=11,ty=12,tz=13,rz=8,d=700})
local view=bus.read_view(o,g,2)
assert(view[1]==85 and view[3]==-355 and view[8]==700)
assert(not bus.read_view(owner(89,5,false),g,2))
assert(not bus.read_view(owner(88,5,true),g,2))
assert(not bus.read_view(owner(88,6,false),g,2))
assert(not bus.read_view(o,g,1))
id=9
assert(not bus.read_view(o,g,2))
local function noop() end
local function run(x,age,focus,linked)
 local points={}
 local host={screen_w=1280,screen_h=720,setoption=noop,clearbuffer=noop,copybuffer=noop}
 if linked then
  host.getinfo=o.getinfo
  host.scene_id=o.scene_id
  host.originframe=o.originframe
 end
 function host.drawpoly(vertices,arity)
  assert(arity==4 and #vertices%4==0)
  for i=1,#vertices,4 do
   points[#points+1]=(vertices[i][1]+vertices[i+2][1])*.5
  end
 end
 function host.getvalue(k,fx,prop)
  if k==2 then return ({AX=x,AY=0,BX=80,BY=-25,CX=30,CY=20,["剥離進行%"]=age})[prop] end
  if k=="x" or k=="y" or k=="layer2.x" or k=="layer2.y" then return 0 end
 end
 local env=setmetatable({obj=host,global=g,projected_face=linked,first=2,faces=1,amount=257,seed=23,free=0,diam=3,
  cold=0x0000ff,warm=0xff0000,radius=155,incline=60,spin=5,roll=4,spread=0,
  depth=20,target=0,gather=focus,gain=120,turn=10,fill=20,dx=0,dy=0},{__index=_G})
 setfenv(morph,env)()
 return points
end
assert(#run(0,0,0)==0)
local a,b=run(0,38,0),run(35,38,0)
assert(#a==#b and #a>5 and #a<257 and a[1]~=b[1])
a,b=run(0,200,0),run(55,200,0)
local c=run(55,200,100)
assert(#a==257 and #b==257 and #c==257 and a[1]~=c[1])
for i=1,#a do assert(a[i]==b[i],"fully released ID changed") end
local geom=require("aul2_geometry_support")
local function near(x,y)
 assert(math.abs(x-y)<1e-7,tostring(x).." vs "..tostring(y))
end
o.layer=2
o.x,o.y,o.ox,o.oy=30,50,5,7
local props={cx=5,cy=3,rz=90,sx=2}
local group={X=4,Y=-20,["拡大率"]=50}
o.getvalue=function(k,fx,item)
 if k==1 and fx=="グループ制御" then return group[item] end
 return props[k]
end
local cam
o.getoption=function(k,i)
 if k=="group_info" then return i==0 and 1 or 0 end
 if k=="camera_mode" then return cam and 1 or 0 end
 if k=="camera_param" then return cam end
end
local drawn
package.loaded.aul2_mask_vector={VectorShape={render_gpu=function(h,ps) drawn=ps end}}
local env={obj=o,global=g,ax=5,ay=3,bx=15,by=3,cx=5,cy=13,nodes=3,
 share_face=true,cutback=50,width=1,opacity=100,pad=0,slot=0}
setfenv(patch,setmetatable(env,{__index=_G}))()
near(drawn[2].x,10) -- rendered edge is clipped
local rec=assert(geom.read_face(o,g,2,0,0,0))
near(rec[1],.5)
near(rec[2],21.5);near(rec[3],8.5)
near(rec[4],21.5);near(rec[5],18.5) -- uncut edge
near(rec[6],16.5);near(rec[7],8.5)
local shifted=assert(geom.read_face(o,g,2,2,-5,75))
near(shifted[1],.75);near(shifted[2],19.5);near(shifted[3],13.5)
local points=run(0,0,0,true)
assert(#points>0)
o.ox=o.ox+30
patch()
local moved=run(0,0,0,true)
assert(#moved==#points and moved[1]>points[1])
assert(not geom.read_face(owner(99,5,false),g,2,0,0,0))
assert(not geom.read_face(owner(88,5,true),g,2,0,0,0))
assert(not geom.read_face(owner(88,6,false),g,2,0,0,0))
id=id+1
assert(not geom.read_face(o,g,2,0,0,0))
cam={x=0,y=0,z=-256,tx=0,ty=0,tz=0,d=256}
group={};props={rx=60}
o.x,o.ox,o.y,o.oy=0,0,0,0
env.ax,env.ay,env.bx,env.by,env.cx,env.cy=0,0,50,0,0,100
patch()
bus.raw().projected_face=nil -- another script VM
rec=assert(geom.read_face(o,g,2,0,0,0))
near(rec[2],0);near(rec[4],50)
near(rec[8],1);near(rec[9],1);near(rec[10],1+50*math.sqrt(3)/256)
near(rec[7],50/rec[10])
local projected=run(0,0,0,true)
-- Perspective-correct barycentrics should match direct, per-point SDK projection.
local function rand(n)
 local k=(n*48271+23*167+1009)%2147483647
 return ((k*k%16777213)*48271%16777213)/16777213
end
local function ease(t) t=math.min(1,math.max(0,t)) return t*t*(3-2*t) end
local j=0
for i=0,256 do
 local u,v=math.sqrt(rand(i*7)),rand(i*7+1)
 if u>.5 then
  j=j+1
  local loose=ease((u-.5)/(.91-.28*rand(i*7+2)))
  local expected=require("aul2_sdk").scene.project(o,50*u*(1-v),50*u*v,50*math.sqrt(3)*u*v,cam)
  near(projected[j],expected*(1-loose)+a[i+1]*loose)
 end
end
assert(j==#projected)
o.z=-1024
patch()
assert(geom.read_face(o,g,2,0,0,0).hidden)
assert(#run(0,50,0,true)==0)
env.cutback=200
patch()
assert(#run(0,0,0,true)==257)
return "pivot chain, camera pass isolation, dynamic face projection and particle IDs passed"
"""


if __name__ == "__main__":
    vm = v.LuaJITVM(v.find_luajit_dll(None))
    try:
        ok, result = vm.run("\n".join(source()))
        if not ok:
            raise RuntimeError(result)
        print(result)
    finally:
        vm.close()

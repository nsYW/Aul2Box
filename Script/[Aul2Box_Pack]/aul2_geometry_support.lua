-- Resolve sibling Aul2Box libraries only while loading the requested module.
local M={}
function M.load(obj,name)
 if package.loaded[name] then return package.loaded[name] end
 local old=package.path
 local dir=(obj.getinfo("script_path") or ""):gsub("[/\\]+$","")
 if dir~="" then package.path=old..";"..dir.."\\..\\?.lua" end
 local ok,lib=pcall(require,name)
 package.path=old
 if not ok then error(lib) end
 return lib
end

-- Also support versions of the core released before render.expand_object.
function M.expand(obj,render,x,y)
 if render.expand_object then return render.expand_object(obj,x,y) end
 if type(obj.effect)~="function" or obj.getinfo("filter") then return end
 local mw,mh=obj.getinfo("image_max")
 x=math.min(math.ceil(x),math.max(0,math.floor(((tonumber(mw) or 8192)-obj.w)/2)))
 y=math.min(math.ceil(y),math.max(0,math.floor(((tonumber(mh) or 8192)-obj.h)/2)))
 if x+y>0 then obj.effect("領域拡張","上",y,"下",y,"左",x,"右",x) end
end
-- Cache geometry only. Never retain an object, a PathBus record or GPU pixels.
-- A curve may change in-place and a seek may revisit the same frame.
local matches={}
local function equal(a,b)
 if #a~=#b then return false end
 for i=1,#a do
  if a[i][1]~=b[i][1] or a[i][2]~=b[i][2] then return false end
 end
 return true
end
function M.align(poly,a,b,n)
 for i,rec in ipairs(matches) do
  if rec.n==n and equal(rec.a,a) and equal(rec.b,b) then
   if i>1 then table.remove(matches,i) table.insert(matches,1,rec) end
   return rec.left,rec.right
  end
 end
 local left,right=poly.morph_match(a,b,n)
 if left and right and #left==n and #right==n and #a+#b<=1024 then
  -- a and b are private coordinate snapshots built by the morph effect.
  table.insert(matches,1,{a=a,b=b,n=n,left=left,right=right})
  matches[9]=nil
 end
 return left,right
end
function M.cubic(keys,steps,closed,gain)
 local q={}
 local n=#keys
 for i=1,closed and n or n-1 do
  local a,b=keys[i],keys[i%n+1]
  for j=0,steps-1 do
   local t=j/steps
   local s=1-t
   local w=t*t*(3-2*t)
   local h,k=3*t*s*s*gain,3*s*t*t*gain
   q[#q+1]={x=a[1]*(1-w)+b[1]*w+h*a[3]+k*b[5],
            y=a[2]*(1-w)+b[2]*w+h*a[4]+k*b[6],z=0}
  end
 end
 if not closed then q[#q+1]={x=keys[n][1],y=keys[n][2],z=0} end
 return q
end
function M.pad(o,pts,width)
 local x,y=0,0
 for _,p in ipairs(pts) do x=math.max(x,math.abs(p.x)) y=math.max(y,math.abs(p.y)) end
 x=math.max(0,math.ceil(x+width*.5+2-o.w*.5))
 y=math.max(0,math.ceil(y+width*.5+2-o.h*.5))
 if x+y>0 then M.expand(o,M.load(o,"aul2box").render,x,y) end
end
-- A billboard maps normalized source UV to the camera plane by an affine
-- transform. Its holdout uses the inverse of the *other* billboard's matrix.
function M.view(o,x,y,depth,k,roll)
 local t=math.rad((o.rz or 0)+(roll or 0))
 local c,s=math.cos(t),math.sin(t)
 local sx,sy=k*(o.zoom or 1)*(o.sx or 1),k*(o.zoom or 1)*(o.sy or 1)
 local u,v=(.5*o.w+(o.cx or 0))*sx,(.5*o.h+(o.cy or 0))*sy
 return {x=x-c*u+s*v,y=y-s*u-c*v,a=c*o.w*sx,b=-s*o.h*sy,
         c=s*o.w*sx,d=c*o.h*sy,depth=depth,alpha=o.alpha or 1}
end
function M.relative(q,m)
 if not m then return {1,0,0,0,1,0} end
 local det=m.a*m.d-m.b*m.c
 if math.abs(det)<1e-9 then return {0,0,-1,0,0,-1} end
 local x,y=q.x-m.x,q.y-m.y
 return {(m.d*q.a-m.b*q.c)/det,(m.d*q.b-m.b*q.d)/det,(m.d*x-m.b*y)/det,
         (m.a*q.c-m.c*q.a)/det,(m.a*q.d-m.c*q.b)/det,(m.a*y-m.c*x)/det}
end

-- A patch must be sampled *before* cutback. A particle stores its barycentric
-- position on that uncut face and leaves it as soon as the edge passes it.
-- Keep the projection divisor as well as screen XY: interpolating XY alone
-- makes particles slide across a tilted surface during a camera move.
local function map_vertices(B,pts,x,y,z,rx,ry,rz,sx,sy,sz,cx,cy,cz)
 local a,b,c,d=B.quat_from_euler_zyx_deg(rx,ry,rz)
 for _,p in ipairs(pts) do
  local u,v,w=B.quat_rotate(a,b,c,d,(p.x-cx)*sx,(p.y-cy)*sy,((p.z or 0)-cz)*sz)
  p.x,p.y,p.z=u+x,v+y,w+z
 end
end

-- The native output transform and script offsets are separate in Script2.
-- Keep the group order reported by the host, from the innermost outwards.
local function to_world(B,o,pts)
 local gv=o.getvalue
 map_vertices(B,pts,(o.x or gv("x") or 0)+(o.ox or 0),
  (o.y or gv("y") or 0)+(o.oy or 0),(o.z or gv("z") or 0)+(o.oz or 0),
  (gv("rx") or 0)+(o.rx or 0),(gv("ry") or 0)+(o.ry or 0),(gv("rz") or 0)+(o.rz or 0),
  (gv("sx") or 1)*(o.sx or 1),(gv("sy") or 1)*(o.sy or 1),(gv("sz") or 1)*(o.sz or 1),
  (gv("cx") or 0)+(o.cx or 0),(gv("cy") or 0)+(o.cy or 0),(gv("cz") or 0)+(o.cz or 0))
 if not o.getoption or o.getoption("enable_group")==false then return end
 local last=o.layer or 10000
 for i=0,63 do
  local layer=o.getoption("group_info",i)
  if type(layer)~="number" or layer<1 then break end
  if layer<last then
   local function param(name,alt) return gv(layer,"グループ制御",name) or alt or 0 end
   local k=param("拡大率",100)*.01
   local aspect=math.min(1,math.max(-1,param("縦横比")*.01))
   map_vertices(B,pts,param("X"),param("Y"),param("Z"),
    param("X軸回転"),param("Y軸回転"),param("Z軸回転"),
    k*(1-math.max(aspect,0)),k*(1+math.min(aspect,0)),k,
    param("中心X"),param("中心Y"),param("中心Z"))
   last=layer
  elseif not (i==1 and layer==last) then break end
 end
end

local function face_key(bus,o,layer)
 return "Aul2Box_face_"..bus.render_key(o,layer)
end
local function face_tag(v)
 return table.concat({v.scene,v.frame,v.batch,v.reference and 1 or 0},":").."|"
end

function M.publish_face(o,g,pts,cut)
 local B=M.load(o,"aul2box")
 local bus=B.bus
 local v=bus.stamp_render({cut},o)
 local copy={}
 for i,p in ipairs(pts) do copy[i]={x=p.x,y=p.y,z=p.z} end
 to_world(B,o,copy)
 local sdk=M.load(o,"aul2_sdk").scene
 local cam=sdk.camera(o)
 for i,p in ipairs(copy) do
  local x,y,d=p.x,p.y,1
  if cam and cam.mode~=0 then x,y,d=sdk.project(o,x,y,p.z,cam) end
  -- A face intersecting the camera plane has no finite projected triangle.
  -- Mark that face unavailable rather than releasing it from the wrong XY.
  if not d or not (math.abs(x)<1e8 and math.abs(y)<1e8 and d>0 and d<1e8) then
   v[2]=false
   break
  end
  v[2*i],v[2*i+1],v[7+i]=x,y,d
 end
 local raw=bus.raw()
 raw.projected_face=raw.projected_face or {}
 raw.projected_face[bus.render_key(o,o.layer)]=v
 -- Some host versions split effect scripts across VMs. Only sixteen-ish
 -- scalar values cross states, never a vertex buffer or an object reference.
 if g then g[face_key(bus,o,o.layer)]=face_tag(v)..(v[2] and table.concat(v,",") or tostring(cut)) end
end

function M.read_face(o,g,layer,cx,cy,free)
 local bus=M.load(o,"aul2box").bus
 local v=bus.read_render("projected_face",o,layer)
 if not v and g then
  local encoded=g[face_key(bus,o,layer)]
  local tag=face_tag(bus.stamp_render({},o))
  if type(encoded)~="string" or #encoded>512 or encoded:sub(1,#tag)~=tag then return end
  v={}
  for s in encoded:sub(#tag+1):gmatch("[^,]+") do
   local n=tonumber(s)
   if not n or not (math.abs(n)<1e8) or #v>=10 then return end
   v[#v+1]=n
  end
 end
 if not v or not v[1] then return end
 local t=math.max(free,v[1])*.01
 if not v[2] then return {t,hidden=true} end
 if #v~=10 or v[8]<=0 or v[9]<=0 or v[10]<=0 then return end
 return {t,v[2]-cx,v[3]-cy,v[4]-cx,v[5]-cy,v[6]-cx,v[7]-cy,v[8],v[9],v[10]}
end
return M

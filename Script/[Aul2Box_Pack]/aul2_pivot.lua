-- Rolling disk, then a row of identical rectangles with a fixed lower leading corner.
-- Distances are pixels, times are seconds, mass relative to a single rectangle.
-- A bounded cache of *numerical* state only. Rewinding or a changed layout restarts
-- the solve, so the caller doesn't depend on visitation order or a warm-up frame.
local M,cache={},{}
local sin,cos,max,min,abs=math.sin,math.cos,math.max,math.min,math.abs
local halfpi=math.pi/2
local function advance(st,x,h,w,r,gravity,mass,rest,drag,dt,steps)
 local n=#x
 local q,v=st.q,st.v
 local c,s,rows,inv={},{},{},{[0]=1/(1.5*mass)}
 for i=1,n do inv[i]=3/(h*h+w*w) end
 local count
 local function contact(i,j,a,b,g,e)
  count=count+1
  local z=rows[count] or {}
  rows[count]=z
  z[1],z[2],z[3],z[4]=i,j,a,b
  z[5]=1/(inv[i]*a*a+inv[j]*b*b)
  local rate=a*v[i]+b*v[j]
  local bias=-g/dt*(g<0 and .5 or 1)
  if g<=.00014*h and rate<-.2*h then bias=max(bias,-e*rate) end
  z[6],z[7]=bias,0
 end
 for tick=st.tick+1,steps do
  count=0
  for i=1,n do
   c[i],s[i]=cos(q[i]),sin(q[i])
   v[i]=v[i]+dt*(gravity*.5*(h*s[i]-w*c[i])*inv[i]-drag*v[i])
   if q[i]<.05 then contact(i,0,1,0,q[i],.025) end
   if q[i]>1.5 then contact(i,0,-1,0,halfpi-q[i],.089) end
  end
  if st.hit then v[0]=v[0]*max(0,1-dt*3) end
  local dx=x[1]+.5*w-q[0]
  if q[1]<.95 then
   local gap=dx*c[1]+r*s[1]-w-r
   if gap<=.00014*h then st.hit=true end
   contact(0,1,-c[1],r*c[1]-dx*s[1],gap,rest*.8)
  end
  for i=1,n-1 do
   local j=i+1
   local pitch=x[j]-x[i]
   local sd,cd=s[i]*c[j]-s[j]*c[i],c[i]*c[j]+s[i]*s[j]
   local g,a,b
   if sd>=0 then
    g,a,b=pitch*c[j]-w-h*sd,-h*cd,h*cd-pitch*s[j]
   else
    g,a,b=pitch*c[i]-w*cd,-pitch*s[i]+w*sd,-w*sd
   end
   if g<.082*h then contact(i,j,a,b,g,rest) end
  end
  for iteration=1,22 do
   local change=0
   for k=1,count do
    local z=rows[k]
    local i,j,a,b=z[1],z[2],z[3],z[4]
    local dl=max(-z[7],(z[6]-a*v[i]-b*v[j])*z[5])
    z[7]=z[7]+dl
    v[i],v[j]=v[i]+inv[i]*a*dl,v[j]+inv[j]*b*dl
    change=max(change,abs(dl))
   end
   if change<1e-7 then break end
  end
  q[0]=q[0]+dt*v[0]
  for i=1,n do q[i]=max(0,min(halfpi,q[i]+dt*v[i])) end
 end
 st.tick=steps
end
function M.pose(x,h,w,r,speed,gravity,mass,rest,drag,t,body)
 if #x<1 or not x[body] or x[0]+r>x[1]-w*.5+.001 then return end
 for k=2,#x do if x[k]-x[k-1]<w then return end end
 local key=table.concat({h,w,r,speed,gravity,mass,rest,drag,x[0],table.concat(x,",")},":")
 local steps=math.floor(max(0,min(t,30))*960+.5)
 local state
 for i,z in ipairs(cache) do
  if z.key==key then
   table.remove(cache,i)
   if z.tick<=steps then state=z end
   break
  end
 end
 if not state then
  state={q={[0]=x[0]},v={[0]=speed},tick=0,key=key}
  for j=1,#x do state.q[j],state.v[j]=0,0 end
 end
 table.insert(cache,1,state)
 cache[5]=nil
 if state.tick<steps then advance(state,x,h,w,r,gravity,mass,rest,drag,1/960,steps) end
 if body==0 then return state.q[0],-r,0 end
 local angle=state.q[body]
 local c,s=cos(angle),sin(angle)
 return x[body]+.5*(w*(1-c)+h*s),-.5*(h*c+w*s),math.deg(angle)-90
end
return M

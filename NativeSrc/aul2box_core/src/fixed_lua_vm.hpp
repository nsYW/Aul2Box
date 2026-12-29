#pragma once

#include "aul2box_common.hpp"
#include "motion_vm.hpp"
#include <bit>
#include <cstring>
#include <iterator>
#include <span>

namespace sgfx::fixed_vm {

// Module identities, source and input contracts are compiled into the plugin.
// No string, pointer, path or Lua object can cross this interface from a script.
enum class Kernel : int { bezier_lut = 1, nurbs_arclen = 2, particle_flight = 3, motion = 4, boids = 5, emitter = 6 };

// Same Horner order, Newton guard and bisection tolerances as cubic_bezier_solve_x.
// The result table never leaves the private state. Reuse it across calls, copying
// only the requested prefix. Neither math nor any other library is required.
inline constexpr char bezier_lut[] = R"LUA(
local function solve(t, ax, bx, cx)
    local lo, hi, u = 0.0, 1.0, t
    for _ = 1, 8 do
        local err = ((ax*u + bx)*u + cx)*u - t
        if err > -1e-14 and err < 1e-14 then return u end
        if err < 0 then lo = u else hi = u end
        local du = (3.0*ax*u + 2.0*bx)*u + cx
        if du > 1e-8 or du < -1e-8 then
            local un = u - err/du
            u = (un > lo and un < hi) and un or (0.5*(lo + hi))
        else
            u = 0.5*(lo + hi)
        end
    end
    for _ = 1, 48 do
        local err = ((ax*u + bx)*u + cx)*u - t
        if (err > -1e-14 and err < 1e-14) or hi-lo < 1e-14 then return u end
        if err < 0 then lo = u else hi = u end
        u = 0.5*(lo + hi)
    end
    return u
end
local out = {}
return function(x1, y1, x2, y2, n)
    local cx = 3.0*x1
    local bx = 3.0*(x2-x1) - cx
    local ax = 1.0 - cx - bx
    local cy = 3.0*y1
    local by = 3.0*(y2-y1) - cy
    local ay = 1.0 - cy - by
    for i = 1, n-1 do
        local u = solve(i/n, ax, bx, cx)
        out[i] = ((ay*u + by)*u + cy)*u
    end
    out[n] = 1.0
    return out
end
)LUA";

// Clamped uniform NURBS. Each Gauss point is visited in increasing order, so
// span location needs just one cursor. Differentiate the last de Boor row in
// place: only first derivatives enter speed. Keep multiplication order identical
// to nurbs_basis_ders and nurbs_eval_internal, including the rational quotient.
inline constexpr char nurbs_arclen[] = R"LUA(
local sqrt = math.sqrt
local U,B,D,L,R,S = {},{},{},{},{},{}
local X = {-0.9061798459386640,-0.5384693101056831,0,0.5384693101056831,0.9061798459386640}
local W = {0.2369268850561891,0.4786286704993665,0.5688888888888889,0.4786286704993665,0.2369268850561891}
local function speed(u,k,p,P)
    B[0] = 1.0
    for j=1,p do
        L[j], R[j] = u-U[k+1-j], U[k+j]-u
        local saved, prev = 0.0, 0.0
        for r=0,j-1 do
            local denom = R[r+1]+L[j-r]
            local b = B[r]
            local v = b/denom
            if j==p then
                local pos = (1.0/denom)*b
                D[r], prev = (prev-pos)*p, pos
            end
            B[r],saved = saved+R[r+1]*v, L[j-r]*v
        end
        B[j] = saved
        if j==p then D[p]=prev*p end
    end
    local x,y,z,w,dx,dy,dz,dw = 0,0,0,0,0,0,0,0
    local idx = (k-p-1)*4
    for j=0,p do
        local px,py,pz,pw = P[idx+1],P[idx+2],P[idx+3],P[idx+4]
        local b,d = B[j]*pw,D[j]*pw
        x,y,z,w = x+b*px,y+b*py,z+b*pz,w+b
        dx,dy,dz,dw = dx+d*px,dy+d*py,dz+d*pz,dw+d
        idx = idx+4
    end
    local inv = 1.0/w
    dx,dy,dz = (dx-dw*(x*inv))*inv,(dy-dw*(y*inv))*inv,(dz-dw*(z*inv))*inv
    return sqrt(dx*dx+dy*dy+dz*dz)
end
return function(n,p,M,...)
    local P = {...}
    for i=1,p+1 do U[i],U[n+i]=0.0,1.0 end
    for i=1,n-p-1 do U[p+1+i]=i/(n-p) end
    local k,acc = p+1,0.0
    for i=1,M do
        local a,b = (i-1)/M,i/M
        local mid,h = 0.5*(a+b),0.5*(b-a)
        local sum = 0.0
        for j=1,5 do
            local u = mid+h*X[j]
            while k<n and u>=U[k+1] do k=k+1 end
            sum = sum+W[j]*speed(u,k,p,P)
        end
        acc = acc+h*sum
        S[i] = acc
    end
    return S
end
)LUA";

// The seed determines the initial samples and world-space directions, never
// the time or canvas. Retain a bounded set of streams for interleaved objects.
// Each invocation still computes the requested frame from its absolute clock.
inline constexpr char particle_flight[] = R"LUA(
local samples = ...
local sqrt,abs,floor=math.sqrt,math.abs,math.floor
local slots,replace,out={},1,{}
local function initial(seed,n)
    local stream
    for i=1,4 do
        local s=slots[i]
        if s and s.seed==seed then stream=s; break end
    end
    if not stream then
        stream={seed=seed,count=0}
        slots[replace]=stream
        replace=replace%4+1
    end
    for i=stream.count+1,n do
        local x,y,z,hue,a,b,c=samples(i,seed)
        local vx,vy,vz=a-.5,b-.5,c-.5
        local len=sqrt(vx*vx+vy*vy+vz*vz)
        if len<1e-8 then vx,vy,vz=0,0,0 else vx,vy,vz=vx/len,vy/len,vz/len end
        local j=(i-1)*8
        stream[j+1],stream[j+2],stream[j+3],stream[j+4]=x,y,z,hue
        stream[j+5],stream[j+6],stream[j+7],stream[j+8]=vx,vy,vz,-(.65+.7*c)
    end
    if n>stream.count then stream.count=n end
    return stream
end
local function advance(x,d,span,path)
    if span<=0 then return 0 end
    if d==0 then return x end
    local u=.5+(x+d)/span
    if path~=0 then return (u%1-.5)*span end
    return (.5-abs(u%2-1))*span
end
return function(n,seed,w,h,depth,travel,path,cols,sx,sy)
    local stream=initial(seed,n)
    local rows=cols>0 and n/cols or 0
    local stride=cols>0 and 3 or 6
    for i=0,n-1 do
        local j,k=i*8,i*stride
        local x,y,z
        if cols>0 then
            x=(i%cols/(cols-1)-.5)*w*sx
            y=(floor(i/cols)/(rows-1)-.5)*h*sy
            z=0
        else
            local u,v=stream[j+1],stream[j+2]
            x,y,z=(u-.5)*w*.88,(v-.5)*h*.88,(stream[j+3]-.5)*depth
            out[k+4],out[k+5],out[k+6]=u,v,stream[j+4]
        end
        local vx,vy,vz=stream[j+5],stream[j+6],stream[j+7]
        if path==2 and depth>0 then vx,vy,vz=vx*.18,vy*.18,stream[j+8] end
        out[k+1]=advance(x,travel*vx,w,path)
        out[k+2]=advance(y,travel*vy,h,path)
        out[k+3]=advance(z,travel*vz,depth,path)
    end
    return out
end
)LUA";

// Synchronous Boids integration. The six arrays are packed as X,Y,Z,VX,VY,VZ
// planes. Inserting in reverse makes each linked list iterate in ascending id
// order, just like SpatialHashGrid. Stop after the same 16 valid neighbours.
inline constexpr char boids_step[] = R"LUA(
local load_planes = ...
local floor,sqrt,max = math.floor,math.sqrt,math.max
local p,head,link,keys,ax,ay,az = {},{},{},{},{},{},{}
local function key(x,y,z)
    return ((x+65536)*131072+(y+65536))*131072+(z+65536)
end
local function forces(i,n,x,y,z,r,inv,r2,s2,sep,ali,coh)
    local sx,sy,sz,ux,uy,uz,cx,cy,cz,nb=0,0,0,0,0,0,0,0,0,0
    local x0,x1=floor((x-r)*inv),floor((x+r)*inv)
    local y0,y1=floor((y-r)*inv),floor((y+r)*inv)
    for zz=floor((z-r)*inv),floor((z+r)*inv) do
        for yy=y0,y1 do
            for xx=x0,x1 do
                local j=head[key(xx,yy,zz)]
                while j do
                    if j~=i then
                        local dx,dy,dz=x-p[j],y-p[n+j],z-p[2*n+j]
                        local d2=dx*dx+dy*dy+dz*dz
                        if d2<r2 and d2>1e-4 then
                            if d2<s2 then
                                local f=1/d2
                                sx,sy,sz=sx+dx*f,sy+dy*f,sz+dz*f
                            end
                            ux,uy,uz=ux+p[3*n+j],uy+p[4*n+j],uz+p[5*n+j]
                            cx,cy,cz=cx+p[j],cy+p[n+j],cz+p[2*n+j]
                            nb=nb+1
                            if nb==16 then break end
                        end
                    end
                    j=link[j]
                end
                if nb==16 then break end
            end
            if nb==16 then break end
        end
        if nb==16 then break end
    end
    if nb==0 then return 0,0,0 end
    local f=1/nb
    return sx*sep*80+(ux*f-p[3*n+i])*ali*1.5+(cx*f-x)*coh*0.9,
           sy*sep*80+(uy*f-p[4*n+i])*ali*1.5+(cy*f-y)*coh*0.9,
           sz*sep*80+(uz*f-p[5*n+i])*ali*1.5+(cz*f-z)*coh*0.9
end
return function(n,steps,dt,r,sep,ali,coh,speed,hw,hh,hd)
    load_planes(p)
    local inv,r2,s2=1/r,r*r,(r*0.42)*(r*0.42)
    local hi,lo=max(speed*1.4,25),max(speed*0.35,8)
    for step=1,steps do
        local used=0
        for i=n,1,-1 do
            local k=key(floor(p[i]*inv),floor(p[n+i]*inv),floor(p[2*n+i]*inv))
            if not head[k] then used=used+1 keys[used]=k end
            link[i],head[k]=head[k],i
        end
        for i=1,n do
            local x,y,z=p[i],p[n+i],p[2*n+i]
            local fx,fy,fz=forces(i,n,x,y,z,r,inv,r2,s2,sep,ali,coh)
            if x>hw then fx=fx-(x-hw)*4 elseif x< -hw then fx=fx-(x+hw)*4 end
            if y>hh then fy=fy-(y-hh)*4 elseif y< -hh then fy=fy-(y+hh)*4 end
            if z>hd then fz=fz-(z-hd)*4 elseif z< -hd then fz=fz-(z+hd)*4 end
            ax[i],ay[i],az[i]=fx,fy,fz
        end
        for j=1,used do head[keys[j]]=nil end
        for i=1,n do
            local vx,vy,vz=p[3*n+i]+ax[i]*dt,p[4*n+i]+ay[i]*dt,p[5*n+i]+az[i]*dt
            local sp=sqrt(vx*vx+vy*vy+vz*vz)
            if sp>hi then local f=hi/sp vx,vy,vz=vx*f,vy*f,vz*f
            elseif sp<lo and sp>1e-5 then local f=lo/sp vx,vy,vz=vx*f,vy*f,vz*f end
            p[3*n+i],p[4*n+i],p[5*n+i]=vx,vy,vz
            p[i],p[n+i],p[2*n+i]=p[i]+vx*dt,p[n+i]+vy*dt,p[2*n+i]+vz*dt
        end
    end
    return p
end
)LUA";

// Seeded emitter for deferred particle output and the standalone fallback.
// Input is the bounded birth window, not the entire project history. One
// fixed record per candidate keeps indices stable across gaps and seeks.
inline constexpr char particle_step[] = R"LUA(
local samples,curl=...
local sqrt,sin,cos,ceil,min,max,abs=math.sqrt,math.sin,math.cos,math.ceil,math.min,math.max,math.abs
local pi,tau,golden=math.pi,math.pi*2,2.39996322972865332
-- Optional source paths and attractors have separate waypoint lists. Decode
-- each once per batch. No host table or callback is shared with these closures.
local function source(p,i,n,dir,u1,u2,u3)
    local shape,r,cols,rows,layers=p[1],p[2],p[3],p[4],p[5]
    local h=p[8]
    local fill=r*(h+(1-h)*sqrt(u2))
    local x,y,z,tx,ty,tz=0,0,0
    local index=(i-1)%n
    local u=index/max(1,n-1)
    if #p>=18 then
        local count=(#p-12)/3
        local s=u*(count-1)
        local segment=min(count-1,math.floor(s)+1)
        local f=s-(segment-1)
        local k=12+3*(segment-1)
        local ax,ay,az=p[k+1],p[k+2],p[k+3]
        local dx,dy,dz=p[k+4]-ax,p[k+5]-ay,p[k+6]-az
        local len=sqrt(dx*dx+dy*dy+dz*dz)+1e-5
        tx,ty,tz=dx/len,dy/len,dz/len
        x=ax+dx*f+(u1-.5)*r*.25
        y=ay+dy*f+(u2-.5)*r*.25
        z=az+dz*f+(u3-.5)*r*.25
    elseif p[9]==1 then
        local th,ph=u1*tau,(u3-.5)*pi
        x,y,z=cos(th)*cos(ph)*fill,sin(th)*cos(ph)*fill,sin(ph)*fill
    elseif shape==0 then
        local plane=cols*rows
        local j=(i-1)%plane
        x=((j%cols+.5)/cols-.5)*r*2
        y=((math.floor(j/cols)%rows+.5)/rows-.5)*r*2
        if layers>1 then z=((math.floor((i-1)/plane)%layers+.5)/layers-.5)*r*2 end
        if h>1e-4 then
            local d=sqrt(x*x+y*y)
            if d>1e-4 then
                local scale=(h*r+(1-h)*d)/d
                x,y=x*scale,y*scale
            else x=h*r end
        end
    elseif shape==1 then
        local ny=1-(2*index+1)/n
        local rr,th=sqrt(max(0,1-ny*ny)),golden*(i-1)
        x,y,z=rr*cos(th)*fill,ny*fill,rr*sin(th)*fill
    elseif shape==2 then
        local th=(index/n)*tau
        x,y,z=cos(th)*fill,sin(th)*fill,(u3-.5)*r*.2
    elseif shape==3 then
        local v=(u-.5)*2
        if h>1e-4 then v=(v>=0 and 1 or -1)*(h+(1-h)*abs(v)) end
        x,y=cos(dir+pi*.5)*(v*r),sin(dir+pi*.5)*(v*r)
    elseif shape==4 then
        local th=u*tau*3
        x,y,z=cos(th)*r*(h+(1-h)*u),sin(th)*r*(h+(1-h)*u),(u-.5)*r*.8
    else
        local th=(index/n)*tau
        local scale=h>1e-4 and max(.05,1-h*(1-u2)) or 1
        x=16*(sin(th)^3)*(r/17)*scale
        y=-(13*cos(th)-5*cos(2*th)-2*cos(3*th)-cos(4*th))*(r/17)*scale
    end
    return x+p[6],y+p[7],z,tx,ty,tz
end
local function target(a,n,i,age,life,x,y,z)
    local k=2
    if n>1 then
        if a[7]==1 then
            local best=1e30
            for j=9,9+3*(n-1),3 do
                local dx,dy,dz=a[j+1]-x,a[j+2]-y,a[j+3]-z
                local d=dx*dx+dy*dy+dz*dz
                if d<best then best,k=d,j end
            end
        elseif a[7]==2 then
            k=9+3*((i-1)%n)
        elseif a[7]==3 then
            k=9+3*min(n-1,math.floor(min(1,age/life)*n))
        end
    end
    return a[k+1]-x,a[k+2]-y,a[k+3]-z
end
local function inactive(out,k,stride)
    out[k+1]=-1
    for j=2,stride do out[k+j]=0 end
    if stride==22 then out[k+22]=-1 end
end
local out,xyz,live,stepCount,stepDt={},{},{},{},{}
return function(first,n,seed,burst,time,rate,life,stagger,shape,radius,dir,spread,speed,w,h,standalone,
                accel,gravity,wx,wy,wz,drag,swirl,js,jl,jg,jw,
                floorOn,floorY,width,height,depth,sr,kind,rest,fric,irr,cx,cy,cz,cr,na,np,amplitude,frequency,...)
    if floorOn==-1 then floorOn=nil end
    local attract,nw,path
    if na and (na>0 or np>0) then
        local extra={...}
        if na>0 and (abs(extra[1])>.1 or extra[8]==1 or extra[9]==1) then
            attract,nw=extra,(na-9)/3
        end
        if np>0 then
            path={}
            for i=1,np do path[i]=extra[na+i] end
        end
    end
    local stride=floorOn and 22 or 18
    local hx,hy,hz=(width or 0)*.5,(height or 0)*.5,(depth or 0)*.5
    local damp=1-(fric or 0)*.45
    local immediate=standalone>0
    local span=immediate and standalone or n
    local cap=immediate and (n>600 and 8 or 16) or (n>1500 and 6 or (n>600 and 10 or 24))
    local stepsPerSecond=immediate and 14 or 16
    local curlOn=amplitude and amplitude>.1
    local function advance(i,k,step0,steps,dt,lifespan,u1,u2,u3,j1,j2,x,y,z,vx,vy,vz,noise)
        local gm,wm=1+(j1-.5)*2*jg,1+(j2-.5)*2*jw
        local fx,fy,fz=wx*wm,gravity*gm+wy*wm,wz*wm
        if immediate then fx=(j2-.5)*2*jw*120 end
        local jx,jy,jz
        if floorOn then jx,jy,jz=(u1-.5)*irr,(u2-.5)*irr,(u3-.5)*irr end
        local stopped,killed=false,false
        for s=step0,steps do
            local ax,ay,az=fx-drag*vx,fy-drag*vy,fz-drag*vz
            if accel~=0 then
                local vl=sqrt(vx*vx+vy*vy+vz*vz)
                if vl>1e-4 then
                    local f=accel/vl
                    ax,ay,az=ax+vx*f,ay+vy*f,az+vz*f
                end
            end
            if noise then
                ax=ax+xyz[noise+1]*amplitude
                ay=ay+xyz[noise+2]*amplitude
                az=az+xyz[noise+3]*amplitude
            end
            if abs(swirl)>.1 then
                local inv=1/sqrt(x*x+y*y+400)
                ax,ay=ax-y*inv*swirl,ay+x*inv*swirl
            end
            if attract then
                local dx,dy,dz=target(attract,nw,i,s*dt,lifespan,x,y,z)
                local raw=dx*dx+dy*dy+dz*dz
                if raw<=attract[6]*attract[6] then
                    if attract[8]==1 then killed=true; break end
                    if attract[9]==1 then stopped=true; vx,vy,vz=0,0,0 end
                end
                if not stopped and abs(attract[1])>.1 then
                    local d2=raw+1600
                    local d=sqrt(d2)
                    if d<=attract[2]*3 then
                        local f=attract[1]*160*(1-d/(attract[2]*3))/d2
                        ax,ay,az=ax+(dx/d)*f*120,ay+(dy/d)*f*120,az+(dz/d)*f*120
                    end
                end
            end
            if not stopped then
                vx,vy,vz=vx+ax*dt,vy+ay*dt,vz+az*dt
                x,y,z=x+vx*dt,y+vy*dt,z+vz*dt
            end
            if floorOn then
                -- Resolve in the same order as Particle Output. Moving a
                -- penetrated point out of a surface alone is not a bounce.
                local hit=false
                if floorOn>0 and y>floorY then
                    y=floorY
                    if vy>0 then
                        vy=-vy*rest
                        vx,vz=vx*damp+jx*abs(vy),vz*damp+jy*abs(vy)
                        hit=true
                    end
                end
                if hx>0 and (x < -hx or x>hx) then
                    x=x<0 and -hx or hx
                    if (x<0 and vx<0) or (x>0 and vx>0) then
                        vx=-vx*rest
                        vy,vz=vy*damp+jx*abs(vx),vz*damp+jy*abs(vx)
                        hit=true
                    end
                end
                if hy>0 and (y < -hy or y>hy) then
                    y=y<0 and -hy or hy
                    if (y<0 and vy<0) or (y>0 and vy>0) then
                        vy=-vy*rest
                        vx,vz=vx*damp+jx*abs(vy),vz*damp+jy*abs(vy)
                        hit=true
                    end
                end
                if hz>0 and (z < -hz or z>hz) then
                    z=z<0 and -hz or hz
                    if (z<0 and vz<0) or (z>0 and vz>0) then
                        vz=-vz*rest
                        vx,vy=vx*damp+jx*abs(vz),vy*damp+jy*abs(vz)
                        hit=true
                    end
                end
                if sr>0 and (kind<2 or (kind==2 and y<=0) or (kind==3 and y>=0)) then
                    local d2=x*x+y*y+z*z
                    local inside=kind==1
                    if d2>1e-4 and ((inside and d2>sr*sr) or (not inside and d2<sr*sr)) then
                        local d=sqrt(d2)
                        if inside then d=-d end
                        local nx,ny,nz=x/d,y/d,z/d
                        local r=inside and -sr or sr
                        x,y,z=nx*r,ny*r,nz*r
                        local vn=vx*nx+vy*ny+vz*nz
                        if vn<0 then
                            local impulse=-(1+rest)*vn
                            local rx,ry,rz=jx*impulse,jy*impulse,jz*impulse
                            local dot=rx*nx+ry*ny+rz*nz
                            vx=(vx-vn*nx)*damp+(vn+impulse)*nx+(rx-dot*nx)
                            vy=(vy-vn*ny)*damp+(vn+impulse)*ny+(ry-dot*ny)
                            vz=(vz-vn*nz)*damp+(vn+impulse)*nz+(rz-dot*nz)
                            hit=true
                        end
                    end
                end
                if cr>0 then
                    local dx,dy,dz=x-cx,y-cy,z-cz
                    local d2=dx*dx+dy*dy+dz*dz
                    if d2>1e-4 and d2<cr*cr then
                        local d=sqrt(d2)
                        local nx,ny,nz=dx/d,dy/d,dz/d
                        x,y,z=cx+nx*cr,cy+ny*cr,cz+nz*cr
                        local vn=vx*nx+vy*ny+vz*nz
                        if vn<0 then
                            local impulse=-(1+rest)*vn
                            vx=(vx-vn*nx)*damp+(vn+impulse)*nx
                            vy=(vy-vn*ny)*damp+(vn+impulse)*ny
                            vz=(vz-vn*nz)*damp+(vn+impulse)*nz
                            hit=true
                        end
                    end
                end
                if hit and out[k+22]<0 then
                    out[k+19],out[k+20],out[k+21],out[k+22]=x,y,z,s*dt
                end
            end
            if stopped then break end
        end
        if noise and (killed or stopped) then stepCount[i-first]=0 end
        if killed then
            inactive(out,k,stride)
        else
            out[k+13],out[k+14],out[k+15]=x,y,z
            out[k+16],out[k+17],out[k+18]=vx,vy,vz
        end
    end
    for slot=0,n-1 do
        local i,k=first+slot,slot*stride
        local group=math.floor((i-1)/burst)
        local u0,u1,u2,u3,u4,u5,u6,j0,j1,j2,j3=samples(seed,i,group,burst)
        local born=rate>0 and group*burst/rate or u0*stagger
        local lifespan=max(.05,life*(1+(j0-.5)*2*jl))
        local age=time-born
        if age<0 or age>lifespan then
            if curlOn then stepCount[slot]=0 end
            inactive(out,k,stride)
        else
            local x,y,z=0,0,0
            local tx,ty,tz
            if path then
                x,y,z,tx,ty,tz=source(path,i,n,dir,u1,u2,u3)
            elseif shape==1 then
                x,y,z=(u1-.5)*2*radius,(u2-.5)*2*radius,(u3-.5)*2*radius
            elseif shape==2 then
                local ny=1-(2*((i-1)%span)+1)/span
                local rr=sqrt(max(0,1-ny*ny))
                local th=golden*(i-1)+u1*.25
                local ru=radius*(.45+.55*u2)
                x,y,z=rr*cos(th)*ru,ny*ru,rr*sin(th)*ru
            elseif shape==3 then
                local th,ru=u1*tau,radius*(.85+.3*u2)
                x,y,z=cos(th)*ru,sin(th)*ru,(u3-.5)*radius*.2
            elseif shape==4 then
                local len=(u1-.5)*2*radius
                x,y,z=cos(dir+pi*.5)*len,sin(dir+pi*.5)*len,(u2-.5)*radius*.15
            elseif shape==5 then
                x,y,z=(u1-.5)*w,(u2-.5)*h,(u3-.5)*radius
            end
            local angle,elev=dir+(u4-.5)*spread,(u5-.5)*(spread*.5)
            if path then
                elev=path[11]+(u5-.5)*path[12]
                if path[10]==1 and i%2==0 then angle,elev=angle+pi,-elev end
            end
            local mag=speed*max(0,1+(u6-.5)*2*js)
            local ce=cos(elev)
            local vx,vy,vz=cos(angle)*ce*mag,sin(angle)*ce*mag,sin(elev)*mag
            if tx then
                vx,vy,vz=vx*.4+tx*mag*.6,vy*.4+ty*mag*.6,vz*.4+tz*mag*.6
            end
            local steps=max(1,min(cap,ceil(age*stepsPerSecond)))
            local dt=age/steps
            out[k+1],out[k+2]=age,lifespan
            out[k+3],out[k+4],out[k+5]=u1,u2,u3
            out[k+6],out[k+7],out[k+8]=u4,u5,u6
            out[k+9],out[k+10],out[k+11],out[k+12]=j0,j1,j2,j3
            if floorOn then out[k+19],out[k+20],out[k+21],out[k+22]=0,0,0,-1 end
            if curlOn then
                stepCount[slot],stepDt[slot]=steps,dt
                out[k+13],out[k+14],out[k+15]=x,y,z
                out[k+16],out[k+17],out[k+18]=vx,vy,vz
            else
                advance(i,k,1,steps,dt,lifespan,u1,u2,u3,j1,j2,x,y,z,vx,vy,vz)
            end
        end
    end
    if curlOn then
        local zOff=time*24
        for s=1,cap do
            local count=0
            for slot=0,n-1 do
                if s<=stepCount[slot] then
                    local k,t=slot*stride,count*3
                    xyz[t+1],xyz[t+2],xyz[t+3]=out[k+13],out[k+14],out[k+15]+zOff
                    count=count+1
                    live[count]=slot
                end
            end
            if count==0 then break end
            if not curl(xyz,count,seed,frequency) then return nil end
            for j=1,count do
                local slot=live[j]
                local k=slot*stride
                advance(first+slot,k,s,s,stepDt[slot],out[k+2],out[k+3],out[k+4],out[k+5],
                        out[k+10],out[k+11],out[k+13],out[k+14],out[k+15],
                        out[k+16],out[k+17],out[k+18],(j-1)*3)
            end
        end
    end
    return out
end
)LUA";

struct Module {
    Kernel id;
    const char* name;
    const char* program;
    size_t size;
};
inline constexpr Module modules[] = {
    {Kernel::bezier_lut, "@aul2box/bezier_lut", bezier_lut, sizeof(bezier_lut) - 1},
    {Kernel::nurbs_arclen, "@aul2box/nurbs_arclen", nurbs_arclen, sizeof(nurbs_arclen) - 1},
    {Kernel::particle_flight, "@aul2box/particle_flight", particle_flight, sizeof(particle_flight) - 1},
    {Kernel::motion, "@aul2box/motion", motion_batch, sizeof(motion_batch) - 1},
    {Kernel::boids, "@aul2box/boids", boids_step, sizeof(boids_step) - 1},
    {Kernel::emitter, "@aul2box/emitter", particle_step, sizeof(particle_step) - 1}
};

// LuaJIT 2.x exports the Lua 5.1 C API. Only reference an already loaded
// runtime, without changing the host state's stack, JIT mode or package paths.
struct lua_State;
struct Api {
    using CFunction = int (*)(lua_State*);
    lua_State* (*luaL_newstate)();
    void (*lua_close)(lua_State*);
    int (*luaL_loadbuffer)(lua_State*, const char*, size_t, const char*);
    int (*lua_pcall)(lua_State*, int, int, int);
    CFunction luaopen_jit;
    CFunction luaopen_math;
    int (*lua_checkstack)(lua_State*, int);
    void (*lua_pushcclosure)(lua_State*, CFunction, int);
    void (*lua_pushnil)(lua_State*);
    void (*lua_setfield)(lua_State*, int, const char*);
    void (*lua_pushvalue)(lua_State*, int);
    void (*lua_replace)(lua_State*, int);
    void (*lua_pushnumber)(lua_State*, double);
    int (*lua_type)(lua_State*, int);
    void (*lua_rawgeti)(lua_State*, int, int);
    void (*lua_rawseti)(lua_State*, int, int);
    double (*lua_tonumber)(lua_State*, int);
    void (*lua_settop)(lua_State*, int);

    bool bind(HMODULE handle) noexcept {
        if (!GetProcAddress(handle, "luaJIT_setmode")) return false;
#define AUL2BOX_VM_IMPORT(fn) \
        fn = std::bit_cast<decltype(fn)>(GetProcAddress(handle, #fn)); if (!fn) return false
        AUL2BOX_VM_IMPORT(luaL_newstate);
        AUL2BOX_VM_IMPORT(lua_close);
        AUL2BOX_VM_IMPORT(luaL_loadbuffer);
        AUL2BOX_VM_IMPORT(lua_pcall);
        AUL2BOX_VM_IMPORT(luaopen_jit);
        AUL2BOX_VM_IMPORT(luaopen_math);
        AUL2BOX_VM_IMPORT(lua_checkstack);
        AUL2BOX_VM_IMPORT(lua_pushcclosure);
        AUL2BOX_VM_IMPORT(lua_pushnil);
        AUL2BOX_VM_IMPORT(lua_setfield);
        AUL2BOX_VM_IMPORT(lua_pushvalue);
        AUL2BOX_VM_IMPORT(lua_replace);
        AUL2BOX_VM_IMPORT(lua_pushnumber);
        AUL2BOX_VM_IMPORT(lua_type);
        AUL2BOX_VM_IMPORT(lua_rawgeti);
        AUL2BOX_VM_IMPORT(lua_rawseti);
        AUL2BOX_VM_IMPORT(lua_tonumber);
        AUL2BOX_VM_IMPORT(lua_settop);
#undef AUL2BOX_VM_IMPORT
        return true;
    }
};

inline std::atomic<bool> running{false};
inline std::atomic<uint64_t> states{0}, batches{0}, samples{0}, fallbacks{0};

struct Worker {
    std::mutex gate;
    HMODULE runtime{};
    Api api{};
    lua_State* state{};
    static constexpr int base = static_cast<int>(std::size(modules));
    static constexpr int number_type = 3, table_type = 5, function_type = 6;

    // Pure lookup tables only. Exact keys include the seed, every control,
    // every knot weight and the sampling resolution. Never retain a host
    // pointer, a particle state, or an unvalidated Lua return value.
    struct Lookup {
        Kernel kernel{};
        std::array<double,71> key{};
        size_t used{};
        std::vector<double> values;
    };
    std::array<Lookup,6> tables{};
    size_t next_table{};

    // This private closure is only passed to the flight chunk. It shares no
    // state or userdata with the invoking Script2 state and cannot call it.
    inline static thread_local Worker* active{};
    static int flight_samples(lua_State* vm) {
        if (!active || active->state!=vm) return 0;
        const auto& lua=active->api;
        const auto id=static_cast<uint32_t>(lua.lua_tonumber(vm,1));
        const auto seed=static_cast<uint32_t>(lua.lua_tonumber(vm,2));
        uint32_t words[4]{};
        for (uint32_t channel=5;channel<=6;++channel) {
            philox4x32_10(id,seed,channel,9,101,202,words);
            const int count=channel==5 ? 4 : 3;
            for (int i=0;i<count;++i) lua.lua_pushnumber(vm,words[i]*(1.0/4294967296.0));
        }
        return 7;
    }

    // B.pcg32_new/float uses PCG RXS-M-XS with a 32-bit state. The
    // particle stream consumes its first word only for ungrouped births.
    static int particle_samples(lua_State* vm) {
        if (!active || active->state!=vm) return 0;
        const auto& lua=active->api;
        const auto word=[&](int idx) {
            return static_cast<uint32_t>(static_cast<uint64_t>(lua.lua_tonumber(vm,idx)));
        };
        const uint32_t seed=word(1), id=word(2), group=word(3), burst=word(4);
        uint32_t state=seed+id*7919u;
        const uint32_t inc=((id*101u+17u)<<1)|1u;
        for (int j=0;j<11;++j) {
            const bool shared=j==0 && burst>1;
            const uint32_t old=shared ? seed+group*4093u : state;
            if (!shared) state=old*747796405u+inc;
            const uint32_t x=((old>>((old>>28)+4))^old)*277803737u;
            lua.lua_pushnumber(vm,(x^(x>>22))*(1.0/4294967296.0));
        }
        return 11;
    }

    // Positions remain in the private state. Pass exactly the live, moving
    // lanes at each substep to the same AVX2/SSE2 kernel as the Script2 API.
    // In particular the AVX2 scalar tail must not be rounded up to eight.
    static constexpr int curl_max=3000;
    std::array<std::array<float,curl_max>,6> curl_planes{};
    static int particle_curl(lua_State* vm) {
        if (!active || active->state!=vm) return 0;
        const auto& lua=active->api;
        const int n=static_cast<int>(lua.lua_tonumber(vm,2));
        const auto seed=static_cast<uint32_t>(lua.lua_tonumber(vm,3));
        const auto freq=static_cast<float>(lua.lua_tonumber(vm,4));
        if (n<=0 || n>curl_max) return 0;
        auto& planes=active->curl_planes;
        for (int i=0;i<n;++i) {
            for (int axis=0;axis<3;++axis) {
                lua.lua_rawgeti(vm,1,3*i+axis+1);
                const double v=lua.lua_tonumber(vm,-1);
                lua.lua_settop(vm,-2);
                if (!std::isfinite(v) || std::abs(v)>1e12) return 0;
                planes[axis][i]=static_cast<float>(v);
            }
        }
        active_simd().curl_noise_3d_batch(planes[0].data(),planes[1].data(),planes[2].data(),
            n,seed,freq,1.0f,planes[3].data(),planes[4].data(),planes[5].data());
        for (int i=0;i<n;++i) {
            for (int axis=0;axis<3;++axis) {
                lua.lua_pushnumber(vm,planes[axis+3][i]);
                lua.lua_rawseti(vm,1,3*i+axis+1);
            }
        }
        lua.lua_pushnumber(vm,1);
        return 1;
    }

    // 2,000 agents carry 12,000 numbers, more than lua_checkstack permits.
    // Copy into a private scratch table under pcall, never exposing a host object.
    static constexpr int boid_controls=11;
    std::span<const double> planes{};
    static int load_planes(lua_State* vm) {
        if (!active || active->state!=vm) return 0;
        const auto& lua=active->api;
        int i=0;
        for (double value : active->planes) {
            lua.lua_pushnumber(vm,value);
            lua.lua_rawseti(vm,1,++i);
        }
        return 0;
    }

    // Called under gate, never from a static destructor or DllMain.
    void release() noexcept {
        for (auto& entry:tables) entry=Lookup{};
        next_table=0;
        if (state) {
            api.lua_close(state);
            states.fetch_sub(1, std::memory_order_relaxed);
            state = nullptr;
        }
        if (runtime) {
            FreeLibrary(runtime); // balance our GetModuleHandleEx reference only
            runtime = nullptr;
            api = {};
        }
    }

    bool prepare() {
        if (state) return true;
        if (!GetModuleHandleExW(0, L"luaJIT.dll", &runtime)) return false;
        if (!api.bind(runtime) || !(state = api.luaL_newstate())) {
            release();
            return false;
        }
        states.fetch_add(1, std::memory_order_relaxed);
        // The JIT library initializes the compiler in a fresh LuaJIT state.
        // Hide its control table. Never open base, IO, package, FFI or debug.
        for (auto init : {api.luaopen_jit, api.luaopen_math}) {
            api.lua_pushcclosure(state, init, 0);
            if (api.lua_pcall(state, 0, 0, 0) != 0) {
                release();
                return false;
            }
        }
        constexpr int globals_index = -10002; // LUA_GLOBALSINDEX in Lua 5.1
        api.lua_pushnil(state);
        api.lua_setfield(state, globals_index, "jit");
        // Only requested chunks are compiled. Each worker retains its own
        // closures and scratch buffers independently of call order.
        if (!api.lua_checkstack(state,base)) {
            release();
            return false;
        }
        api.lua_settop(state,base);
        return true;
    }

    bool ensure(Kernel id) {
        const int slot=static_cast<int>(id);
        if (slot < 1 || slot > base) return false;
        if (api.lua_type(state,slot)==function_type) return true;
        const auto& module=modules[slot-1];
        if (module.id!=id ||
            api.luaL_loadbuffer(state,module.program,module.size,module.name)!=0) {
            release();
            return false;
        }
        const auto loader=id==Kernel::particle_flight ? flight_samples :
                          id==Kernel::emitter ? particle_samples :
                          id==Kernel::boids ? load_planes : nullptr;
        if (loader) api.lua_pushcclosure(state,loader,0);
        if (id==Kernel::emitter) api.lua_pushcclosure(state,particle_curl,0);
        const int loaders=id==Kernel::emitter ? 2 : loader ? 1 : 0;
        if (api.lua_pcall(state,loaders,1,0)!=0 ||
            api.lua_type(state,-1)!=function_type) {
            release();
            return false;
        }
        api.lua_replace(state,slot);
        return true;
    }

    bool evaluate(Kernel id, std::span<const double> args, std::vector<double>& out) {
        const int count = id==Kernel::boids ? boid_controls : static_cast<int>(args.size());
        if (!prepare() || !api.lua_checkstack(state, count + 2) || !ensure(id)) return false;
        const bool pure=id==Kernel::bezier_lut || id==Kernel::nurbs_arclen ||
                        (id==Kernel::motion && args[2]==-1);
        // The approved kernels have different lengths today. Keep the
        // kernel in the key as well, so future shapes cannot alias.
        if (pure && args.size()<=tables.front().key.size()) {
            for (const auto& entry:tables) {
                if (entry.kernel==id && entry.used==args.size() && entry.values.size()==out.size() &&
                    !std::memcmp(args.data(),entry.key.data(),args.size_bytes())) {
                    std::copy(entry.values.begin(),entry.values.end(),out.begin());
                    return true;
                }
            }
        }
        api.lua_pushvalue(state, static_cast<int>(id));
        for (double value : args.first(count)) api.lua_pushnumber(state, value);
        planes=args.subspan(count);
        Worker* previous=active;
        active=this;
        const int status=api.lua_pcall(state,count,1,0);
        active=previous;
        planes={};
        if (status != 0 ||
            api.lua_type(state, base + 1) != table_type) {
            release();
            return false;
        }
        for (size_t i = 0; i < out.size(); ++i) {
            api.lua_rawgeti(state, base + 1, static_cast<int>(i + 1));
            if (api.lua_type(state, -1) != number_type ||
                !std::isfinite(out[i] = api.lua_tonumber(state, -1))) {
                release();
                return false;
            }
            api.lua_settop(state, base + 1);
        }
        api.lua_settop(state, base);
        if (pure && args.size()<=tables.front().key.size() && out.size()<=4096) {
            auto& entry=tables[next_table++%tables.size()];
            entry.used=0;
            entry.values=out;
            entry.kernel=id;
            std::copy(args.begin(),args.end(),entry.key.begin());
            entry.used=args.size();
        }
        return true;
    }
};

inline std::array<Worker, 4> workers{};

inline void start() noexcept {
    batches.store(0);
    samples.store(0);
    fallbacks.store(0);
    running.store(true, std::memory_order_release);
}

inline void stop() {
    running.store(false, std::memory_order_release);
    for (Worker& worker : workers) {
        std::lock_guard lock(worker.gate);
        worker.release();
    }
}

inline bool run(Kernel id, std::span<const double> args, std::vector<double>& out) {
    for (Worker& worker : workers) {
        std::unique_lock lock(worker.gate, std::try_to_lock);
        if (!lock) continue;
        if (!running.load(std::memory_order_acquire) || !worker.evaluate(id, args, out)) return false;
        batches.fetch_add(1, std::memory_order_relaxed);
        samples.fetch_add(out.size(), std::memory_order_relaxed);
        return true;
    }
    return false; // busy, let caller compute locally without waiting
}

inline bool bezier(SCRIPT_MODULE_PARAM* p, std::vector<double>& out) {
    if (!p->get_param_num || !p->get_param_double || p->get_param_num() != 5) return false;
    std::array<double, 5> args{};
    for (int i = 0; i < 5; ++i) {
        if (host_has_param_type(p) && p->get_param_type(i) != PARAM_TYPE::NUMBER) return false;
        args[i] = p->get_param_double(i);
        if (!std::isfinite(args[i])) return false;
    }
    for (int i : {0, 2}) {
        if (args[i] < 0 || args[i] > 1 || args[i+1] < -3 || args[i+1] > 4) return false;
    }
    if (args[4] < 1 || args[4] > 4096 || std::floor(args[4]) != args[4]) return false;
    out.resize(static_cast<size_t>(args[4]));
    return run(Kernel::bezier_lut, args, out) && out.back() == 1.0;
}

inline bool arclen(SCRIPT_MODULE_PARAM* p, std::vector<double>& out) {
    if (!p->get_param_num || !p->get_param_double || p->get_param_num() != 3 ||
        !p->get_param_array_num || !p->get_param_array_double) return false;
    if (host_has_param_type(p) &&
        (p->get_param_type(0) != PARAM_TYPE::TABLE ||
         p->get_param_type(1) != PARAM_TYPE::NUMBER ||
         p->get_param_type(2) != PARAM_TYPE::NUMBER)) return false;
    constexpr int max_coords = 17 * 4;
    const int size = p->get_param_array_num(0);
    if (size < 8 || size > max_coords || size % 4 != 0) return false;
    const double n = size / 4;
    const double degree = p->get_param_double(1), segments = p->get_param_double(2);
    if (!std::isfinite(degree) || degree < 1 || degree > 5 || degree >= n ||
        std::floor(degree) != degree || !std::isfinite(segments) || segments < 4 ||
        segments > 512 || std::floor(segments) != segments) return false;
    std::array<double, 3 + max_coords> args{n, degree, segments};
    for (int i = 0; i < size; ++i) {
        const double value = p->get_param_array_double(0, i);
        if (!std::isfinite(value) || std::abs(value) > 1e12 || (i % 4 == 3 && value < 1e-6))
            return false;
        args[3 + i] = value;
    }
    out.resize(static_cast<size_t>(segments));
    return run(Kernel::nurbs_arclen, std::span(args).first(3 + size), out);
}

inline bool flight(SCRIPT_MODULE_PARAM* p, std::vector<double>& out) {
    if (!p->get_param_num || !p->get_param_double || p->get_param_num()!=10) return false;
    std::array<double,10> args{};
    for (int i=0;i<10;++i) {
        if (host_has_param_type(p) && p->get_param_type(i)!=PARAM_TYPE::NUMBER) return false;
        args[i]=p->get_param_double(i);
        if (!std::isfinite(args[i])) return false;
    }
    const auto& [count,seed,w,h,depth,travel,path,cols,sx,sy]=args;
    if (count<1 || count>4225 || seed<0 || seed>99999 ||
        w<1 || w>16384 || h<1 || h>16384 || depth<0 || depth>1000 ||
        (depth>0 && depth<1e-6) || travel<0 || travel>2.4e9 ||
        path<0 || path>2 || cols<0 || cols>65 || sx<0 || sx>90 || sy<0 || sy>90)
        return false;
    for (double v : {count,seed,path,cols}) if (std::floor(v)!=v) return false;
    const int n=static_cast<int>(count), nx=static_cast<int>(cols);
    if (nx ? (nx<2 || n%nx || n/nx<2 || n/nx>65) : n>2000) return false;
    out.resize(static_cast<size_t>(n)*(nx ? 3 : 6));
    return run(Kernel::particle_flight,args,out);
}

inline bool particle_integrate(SCRIPT_MODULE_PARAM* p, std::vector<double>& out) {
    const int n=p->get_param_num ? p->get_param_num() : 0;
    if (n<3 || n>6 || !p->get_param_array_num || !p->get_param_array_double) return false;
    // The first three arrays are mandatory. Later arrays can be skipped with {}
    // if the following modifier is present. All sizes are checked before copying.
    constexpr int sizes[]={16,7,4,14};
    constexpr int header=16+7+4+14+2+2;
    std::array<double,header+9+6*3+12+16*3> args{};
    int at=0;
    bool collision=false,curl=false;
    for (int i=0;i<n;++i) {
        if (host_has_param_type(p) && p->get_param_type(i)!=PARAM_TYPE::TABLE) return false;
        const int size=p->get_param_array_num(i);
        if (i==3 && size==0 && n>4) {
            // Reserve the fixed collider prefix, but do not return hit records.
            args[at]=-1;
            at+=14;
            continue;
        }
        if (i<4) {
            if (i==1 && size==9) curl=true;
            else if (size!=sizes[i]) return false;
            if (i==3) collision=true;
        } else if (i==4) {
            if (!(size==0 && n==6) && (size<9 || size>27 || size%3!=0)) return false;
            args[41]=size;
            at=header;
        } else {
            if (size<12 || size>60 || size==15 || size%3!=0) return false;
            args[42]=size;
        }
        for (int j=0;j<size;++j) {
            const double v=p->get_param_array_double(i,j);
            if (!std::isfinite(v)) return false;
            if (i==1 && j>=7) args[43+j-7]=v;
            else args[at++]=v;
        }
    }
    if (curl) {
        if (args[15]!=0 || args[43]<0 || args[43]>1200 || args[44]<.0005 || args[44]>.1 ||
            args[2]>2147483647) return false;
        if (!collision) args[27]=-1;
        if (at<header) at=header;
    }
    for (int i : {0,1,2,3,8,15}) if (args[i]!=std::floor(args[i])) return false;
    // Absolute ids are allowed beyond 2^32. Keep every seed multiplication
    // in the exactly representable integer range used by the scalar stream.
    if (args[0]<1 || args[0]>1e11 || args[1]<1 || args[1]>3000 ||
        args[2]<0 || args[2]>4294967295.0 || args[3]<1 || args[3]>24 ||
        args[4]<0 || args[4]>1e7 || args[5]<0 || args[5]>1e5 ||
        args[6]<.05 || args[6]>30 || args[7]<0 || args[7]>20 ||
        args[8]<0 || args[8]>5 || args[9]<0 || args[9]>4096 ||
        std::abs(args[10])>7 || args[11]<0 || args[11]>1000 ||
        args[12]<0 || args[12]>1e6 || args[13]<1 || args[13]>16384 ||
        args[14]<1 || args[14]>16384 || args[15]<0 || args[15]>3000) return false;
    for (int i=16;i<23;++i) if (std::abs(args[i])>1e6) return false;
    for (int i=23;i<27;++i) if (args[i]<0 || args[i]>1) return false;
    if (collision) {
        // Optional collision settings are only valid for deferred emitters.
        if (args[15]!=0 || (args[27]!=0 && args[27]!=1) || std::abs(args[28])>2000 ||
            args[33]!=std::floor(args[33]) || args[33]<0 || args[33]>3) return false;
        for (int i=29;i<=31;++i) if (args[i]!=0 && (args[i]<40 || args[i]>2400)) return false;
        if ((args[30]==0)!=(args[31]==0) || (args[30]>0 && args[29]==0)) return false;
        if (args[32]!=0 && (args[32]<20 || args[32]>800)) return false;
        for (int i=34;i<=36;++i) if (args[i]<0 || args[i]>1) return false;
        for (int i=37;i<=39;++i) if (std::abs(args[i])>1e7) return false;
        if (args[40]!=0 && (args[40]<12 || args[40]>2000)) return false;
    }
    if (n>=5) {
        if (args[15]!=0) return false;
        const int na=static_cast<int>(args[41]), np=static_cast<int>(args[42]);
        const auto integer=[](double v,int lo,int hi){ return v>=lo && v<=hi && v==std::floor(v); };
        if (na) {
            const double* a=args.data()+header;
            if (std::abs(a[0])>1600 || a[1]<20 || a[1]>2400 || a[5]<4 || a[5]>300 ||
                !integer(a[6],0,3) || !integer(a[7],0,1) || !integer(a[8],0,1)) return false;
            for (int i=2;i<=4;++i) if (std::abs(a[i])>4000) return false;
            for (int i=9;i<na;++i) if (std::abs(a[i])>4000) return false;
        }
        if (np) {
            const double* path=args.data()+header+na;
            if (!integer(path[0],0,5) || path[1]<10 || path[1]>1600 ||
                !integer(path[2],2,32) || !integer(path[3],2,32) || !integer(path[4],1,16) ||
                std::abs(path[5])>2000 || std::abs(path[6])>2000 || path[7]<0 || path[7]>.951 ||
                !integer(path[8],0,1) || !integer(path[9],0,1) ||
                std::abs(path[10])>1.571 || path[11]<0 || path[11]>3.142) return false;
            for (int i=12;i<np;++i) if (std::abs(path[i])>4000) return false;
        }
    }
    out.resize((collision ? 22 : 18)*static_cast<size_t>(args[1]));
    return run(Kernel::emitter,std::span<const double>(args).first(at),out);
}

inline bool boids(SCRIPT_MODULE_PARAM* p, std::vector<double>& out) {
    if (!p->get_param_num || p->get_param_num()!=16 || !p->get_param_double ||
        !p->get_param_array_num || !p->get_param_array_double) return false;
    if (host_has_param_type(p)) {
        for (int i=0;i<16;++i)
            if (p->get_param_type(i)!=(i<6 ? PARAM_TYPE::TABLE : PARAM_TYPE::NUMBER)) return false;
    }
    const int n=p->get_param_array_num(0);
    if (n<1 || n>2000) return false;
    for (int i=1;i<6;++i) if (p->get_param_array_num(i)!=n) return false;
    constexpr double lo[]={1,.001,10,0,0,0,0,1,1,1};
    constexpr double hi[]={90,1,2000,5,5,5,400,4096,4096,2048};
    std::vector<double> args(Worker::boid_controls+6*n);
    args[0]=n;
    for (int i=0;i<10;++i) {
        const double v=p->get_param_double(i+6);
        if (!std::isfinite(v) || v<lo[i] || v>hi[i] || (i==0 && v!=std::floor(v))) return false;
        args[i+1]=v;
    }
    for (int i=0;i<6;++i) for (int j=0;j<n;++j) {
        const double v=p->get_param_array_double(i,j);
        if (!std::isfinite(v) || std::abs(v)>500000) return false;
        args[Worker::boid_controls+i*n+j]=v;
    }
    out.resize(6*n);
    return run(Kernel::boids,args,out);
}

inline bool motion(SCRIPT_MODULE_PARAM* p, std::vector<double>& out) {
    if (!p->get_param_num || !p->get_param_double || p->get_param_num()!=12) return false;
    std::array<double,12> args{};
    for (int i=0;i<12;++i) {
        if (host_has_param_type(p) && p->get_param_type(i)!=PARAM_TYPE::NUMBER) return false;
        args[i]=p->get_param_double(i);
        if (!std::isfinite(args[i])) return false;
    }
    const auto& [nx,ny,order,seed,u,delay,mode,id,x1,y1,x2,y2]=args;
    for (double v : {nx,ny,order,seed,id}) if (std::floor(v)!=v) return false;
    if (nx<1 || ny<1 || nx>4096 || ny>4096 || nx*ny>4096 ||
        order < -1 || order>6 || std::abs(seed)>1e6 || std::abs(u)>1e6 ||
        (order==-1 ? (ny!=1 || std::abs(delay)>1e6) : (delay<0 || delay>=1)) ||
        (mode!=1 && mode!=3) || id<0 || id>50 ||
        x1<0 || x1>1 || x2<0 || x2>1 || y1 < -3 || y1>4 || y2 < -3 || y2>4)
        return false;
    out.resize(static_cast<size_t>(nx*ny));
    return run(Kernel::motion,args,out);
}

} // namespace sgfx::fixed_vm

namespace sgfx {
template<auto compute>
inline void submit_fixed_lut(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    if (!p || !p->push_result_boolean) return;
    std::vector<double> out;
    if (p->push_result_array_double && compute(p, out)) {
        p->push_result_array_double(out.data(), static_cast<int>(out.size()));
    } else {
        fixed_vm::fallbacks.fetch_add(1, std::memory_order_relaxed);
        p->push_result_boolean(false);
    }
    AU2_ABI_END(p)
}
inline void mod_vm_bezier_lut(SCRIPT_MODULE_PARAM* p) { submit_fixed_lut<fixed_vm::bezier>(p); }
inline void mod_vm_nurbs_arclen(SCRIPT_MODULE_PARAM* p) { submit_fixed_lut<fixed_vm::arclen>(p); }
inline void mod_vm_particle_flight(SCRIPT_MODULE_PARAM* p) { submit_fixed_lut<fixed_vm::flight>(p); }
inline void mod_vm_particle_integrate(SCRIPT_MODULE_PARAM* p) { submit_fixed_lut<fixed_vm::particle_integrate>(p); }
inline void mod_vm_boids_step(SCRIPT_MODULE_PARAM* p) { submit_fixed_lut<fixed_vm::boids>(p); }
inline void mod_vm_motion_batch(SCRIPT_MODULE_PARAM* p) { submit_fixed_lut<fixed_vm::motion>(p); }
} // namespace sgfx

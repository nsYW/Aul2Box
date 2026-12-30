-- Frozen Script2 reference for the parity test only.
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

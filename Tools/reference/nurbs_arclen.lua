-- Frozen Script2 reference for the parity test only.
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

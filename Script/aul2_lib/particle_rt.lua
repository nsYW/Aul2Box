-- Aul2Box Lazy Submodule: particle_rt (Particles, GetColor & Particle Batch Rendering)
return function(B, H)
    local raw_type     = _G.type
    local math_abs     = math.abs
    local math_asin    = math.asin
    local math_atan2   = math.atan2
    local math_ceil    = math.ceil
    local math_cos     = math.cos
    local math_exp     = math.exp
    local math_floor   = math.floor
    local math_log     = math.log
    local math_max     = math.max
    local math_min     = math.min
    local math_pi      = math.pi
    local math_sin     = math.sin
    local math_sqrt    = math.sqrt
    local math_tan     = math.tan
    local select       = select
    local pairs        = pairs
    local ipairs       = ipairs
    local pcall        = pcall
    local tonumber     = tonumber
    local tostring     = tostring
    local TWO_PI       = 2.0 * math.pi
    local DEG2RAD      = math.pi / 180.0
    local RAD2DEG      = 180.0 / math.pi
    local jit          = H.jit
    local ffi          = H.ffi
    local tnew         = H.tnew
    local HAS_JIT      = H.HAS_JIT
    local HAS_FFI      = H.HAS_FFI
    local HAS_BIT      = H.HAS_BIT
    local clamp        = H.clamp
    local saturate     = H.saturate
    local is_finite    = H.is_finite
    local safe_num     = H.safe_num
    local band         = H.band
    local bor          = H.bor
    local bxor         = H.bxor
    local lshift       = H.lshift
    local rshift       = H.rshift
    local tobit        = H.tobit
    local shift        = H.shift
    local bxor32       = H.bxor32
    local rshift32     = H.rshift32
    local umul32       = H.umul32
    local motion_batch = H.motion_batch
    local safe_clamp   = H.safe_clamp


-- Particle callbacks are registered by local scripts, never loaded from project text.
-- A source prepares an object texture, an effect modifies it before the particle draw.
B.particle_sources = {}
B.particle_effects = {}
function B.register_particle(kind, id, callback)
    local list = kind == "source" and B.particle_sources or kind == "effect" and B.particle_effects
    if not list or type(id) ~= "number" or id % 1 ~= 0 or id < 1 or id > 999 then return false end
    if callback ~= nil and type(callback) ~= "function" then return false end
    list[id] = callback
    return true
end

-- Graph edges are stored once, from the smaller index to the larger.
-- Emit only closed triangles, never an all-pairs fan across a gap.
function B.plexus_graph(opacity)
    if opacity <= 0 then return nil end
    local adj, nodes = {}, {}
    local graph = {}
    function graph.link(i,j,strength)
        if i==j or strength<=0 then return end
        if i>j then i,j=j,i end
        if not adj[i] then adj[i]={}; nodes[#nodes+1]=i end
        adj[i][j]=strength
    end
    function graph.triangles(emit)
        local count = 0
        for _,i in ipairs(nodes) do
            local row=adj[i]
            for j,ab in pairs(row) do
                if adj[j] then
                    for k,bc in pairs(adj[j]) do
                        local ac=row[k]
                        if ac then
                            count=count+1
                            emit(i,j,k,opacity*math.min(ab,ac,bc))
                            if count>=21844 then return end
                        end
                    end
                end
            end
        end
    end
    function graph.draw(o,point)
        o = B.bind(o)
        local tris, cache = {}, {}
        local function vertex(i)
            if not cache[i] then cache[i]={point(i)} end
            return cache[i]
        end
        local function append(p,al)
            local a=al*(p[7] or 1)
            tris[#tris+1]={p[1],p[2],p[3],p[4]*a,p[5]*a,p[6]*a,a}
        end
        graph.triangles(function(i,j,k,alpha)
            local a,b,c=vertex(i),vertex(j),vertex(k)
            local area=(b[1]-a[1])*(c[2]-a[2])-(c[1]-a[1])*(b[2]-a[2])
            if math.abs(area)>1e-5 then
                append(a,alpha); append(b,alpha); append(c,alpha)
            end
        end)
        if #tris>0 then o.drawpoly(tris,3,1) end
        return #tris/3
    end
    return graph
end

-- Adjacent GetColor passes share one sample grid. Only the final pass draws.
do
    local gc = {}
    B.getcolor = gc
    local function val(v,lo,hi,default)
        if not is_finite(v) then return default end
        return clamp(v,lo,hi)
    end
    local function enabled(v) return v==true or v==1 end
    local function fade(d,start,range)
        if d<=start then return 1 end
        if range<=0 then return 0 end
        return saturate(1-(d-start)/range)
    end
    local function distance(a,b)
        local x,y,z=a.wx-b.wx,a.wy-b.wy,a.wz-b.wz
        return math_sqrt(x*x+y*y+z*z)
    end
    local function vertex(a,k,alpha,r,g,b)
        return {a.x,a.y,a.z,saturate(a.r*k+r)*alpha,saturate(a.g*k+g)*alpha,saturate(a.b*k+b)*alpha,alpha}
    end
    local function batch(o,n)
        o = B.bind(o)
        local v,opacity={},1
        local function flush()
            if #v>0 then o.drawpoly(v,n,opacity); v={} end
        end
        local function push(a,b,c,d,alpha)
            alpha=alpha or 1
            if #v>=12288 or alpha~=opacity then flush() end
            opacity=alpha
            local i=#v
            v[i+1],v[i+2],v[i+3],v[i+4]=a,b,c,d
        end
        return push,flush
    end

    local function unit(x,y,z)
        local d=math_sqrt(x*x+y*y+z*z)
        if d<1e-8 then return 0,0,0 end
        return x/d,y/d,z/d
    end

    local function environment(grid,nx,ny,opt)
        local rough=val(opt.rough,0,100,24)*.01
        local angle=val(opt.angle,-360,360,0)*math_pi/180
        local ca,sa=math_cos(angle),math_sin(angle)
        if opt.source==1 then
            -- Equirectangular lookup in the sampled source. Average a wider cone for rough surfaces.
            local function tap(u,v)
                local i=math_floor((u%1)*(nx-1)+.5)
                local j=math_floor(saturate(v)*(ny-1)+.5)
                local q=grid[1+i+j*nx]
                if not q then return 0,0,0 end
                return q.r*q.a,q.g*q.a,q.b*q.a
            end
            return function(x,y,z)
                local u=.5+angle/(2*math_pi)+math_atan2(x,-z)/(2*math_pi)
                local v=.5+math_asin(clamp(y,-1,1))/math_pi
                local r,g,b=tap(u,v)
                if rough<=0 then return r,g,b end
                local d=rough*.22
                for i=0,7 do
                    local t=i*math_pi*.25
                    local rr,gg,bb=tap(u+d*math_cos(t),v+2*d*math_sin(t))
                    r,g,b=r+rr,g+gg,b+bb
                end
                return r/9,g/9,b/9
            end
        end
        return function(x,y,z)
            x,z=x*ca+z*sa,z*ca-x*sa
            local width=.07+.25*rough
            local strip=math_exp(-((x+.42*y+.17)/width)^2)*math_max(0,-z)
            local rim=math_exp(-((y-.22*x-.14)/width)^2)*math_max(0,-z)
            local sky=.12+.23*(1-y)
            local k=1/(1+2*rough)
            return sky*.46+k*(strip+.46*rim),sky*.73+k*(.88*strip+.6*rim),sky+k*(.7*strip+rim)
        end
    end

    local function surface(a,b,c,opt,env)
        local x,y,z=b.wx-a.wx,b.wy-a.wy,b.wz-a.wz
        local u,v,w=c.wx-a.wx,c.wy-a.wy,c.wz-a.wz
        local X,Y,Z=unit(y*w-z*v,z*u-x*w,x*v-y*u)
        local vx,vy,vz=unit(-(a.wx+b.wx+c.wx),-(a.wy+b.wy+c.wy),-3450-a.wz-b.wz-c.wz)
        local nv=X*vx+Y*vy+Z*vz
        if nv<0 then X,Y,Z,nv=-X,-Y,-Z,-nv end
        local r,g,b=0,0,0
        local diffuse=1
        if enabled(opt.reflect) then
            local amb=val(opt.ambient,0,100,20)*.01
            local diff=val(opt.diffuse,0,200,70)*.01
            local spec=val(opt.specular,0,200,80)*.01
            local shine=val(opt.shine,1,1000,200)*.1
            diffuse=amb
            local function light(lx,ly,lz,cr,cg,cb,gain)
                local ndl=math_max(0,X*lx+Y*ly+Z*lz)
                if ndl<=0 then return end
                local hx,hy,hz=unit(vx+lx,vy+ly,vz+lz)
                local gloss=spec*gain*saturate(X*hx+Y*hy+Z*hz)^shine
                diffuse=diffuse+diff*gain*ndl
                r,g,b=r+cr*gloss,g+cg*gloss,b+cb*gloss
            end
            if opt.lights and #opt.lights>0 then
                for _,l in ipairs(opt.lights) do light(l.lx,l.ly,l.lz,l.r,l.g,l.b,l.inten) end
            else
                light(-.36,-.48,-.8,1,1,1,1)
            end
        end
        if env then
            local er,eg,eb=env(2*nv*X-vx,2*nv*Y-vy,2*nv*Z-vz)
            local f=val(opt.amount,0,100,45)*.01*(.72+.28*(1-saturate(nv))^5)
            diffuse=diffuse*(1-f)
            r,g,b=r+er*f,g+eg*f,b+eb*f
        end
        return diffuse,r,g,b
    end

    local function polygons(o,grid,nx,ny,opt,scale,shared)
        scale=enabled(opt.fit) and scale or 1
        local strength=val(opt.opacity,0,100,100)*.01
        if strength==0 then return end
        local start=val(opt.dist,0,7200,200)*scale
        local range=val(opt.fade,0,3600,100)*scale
        local random=val(opt.random,0,100,0)*.01
        local seed=math_floor(val(opt.seed,0,99999,1))
        local texture=enabled(opt.texture)
        local reflect=enabled(opt.reflect)
        local env=enabled(opt.env) and environment(grid,nx,ny,opt) or nil
        local network=opt.topology==1
        local tri=network or enabled(opt.tri)
        local push,flush=batch(o,tri and 3 or 4)
        local highlights,gloss,finish
        if texture and (reflect or env) then
            highlights={}
            gloss,finish=batch(o,tri and 3 or 4)
        end
        local function uv(a) return {a.x,a.y,a.z,a.u,a.v} end
        local function face(a,b,c,d,f,id)
            local alpha=f*strength
            if random>0 then alpha=alpha*(1-random*B.rand01(seed,id,0)) end
            if alpha<=0 then return end
            local k,r,g,blue=1,0,0,0
            if reflect or env then k,r,g,blue=surface(a,b,c,opt,env) end
            if texture then
                push(uv(a),uv(b),uv(c),d and uv(d),saturate(alpha*k))
                if highlights and r+g+blue>0 then
                    highlights[#highlights+1]={a,b,c,d,alpha,r,g,blue}
                end
            else
                alpha=alpha*a.a*b.a*c.a*(d and d.a or 1)
                if alpha>0 then
                    push(vertex(a,k,alpha,r,g,blue),vertex(b,k,alpha,r,g,blue),
                         vertex(c,k,alpha,r,g,blue),d and vertex(d,k,alpha,r,g,blue))
                end
            end
        end
        if network then
            local graph=B.plexus_graph(1)
            local radius=val(opt.radius,1,3600,220)*scale
            local limit=math_floor(val(opt.limit,2,16,6))
            gc.nearby(grid,nx*ny,radius,limit,nil,function(_,_,weight,i,j)
                graph.link(i,j,weight)
                if shared then
                    local n=#shared
                    shared[n+1],shared[n+2],shared[n+3]=i,j,weight
                end
            end)
            graph.triangles(function(i,j,k,weight)
                local a,b,c=grid[i],grid[j],grid[k]
                local area=(b.x-a.x)*(c.y-a.y)-(b.y-a.y)*(c.x-a.x)
                if math_abs(area)>1e-5 then
                    if area<0 then b,c=c,b end
                    face(a,b,c,nil,weight,((i*4226+j)*4226+k)%2147483647)
                end
            end)
        else
            for y=0,ny-2 do
                for x=1,nx-1 do
                    local i=y*nx+x
                    local a,b,c,d=grid[i],grid[i+1],grid[i+nx+1],grid[i+nx]
                    if a and b and c and d then
                        local longest=math_max(distance(a,b),distance(b,c),distance(c,d),distance(d,a))
                        local f=fade(longest,start,range)
                        if not tri then
                            face(a,b,c,d,f,2*i)
                        elseif y%2==0 then
                            face(a,b,d,nil,f,2*i)
                            face(b,c,d,nil,f,2*i+1)
                        else
                            face(a,b,c,nil,f,2*i)
                            face(a,c,d,nil,f,2*i+1)
                        end
                    end
                end
            end
        end
        flush()
        if highlights and #highlights>0 then
            local previous=o.getoption("blend")
            o.setoption("blend","add")
            for _,h in ipairs(highlights) do
                local function lit(v)
                    if v then return vertex(v,0,h[5]*v.a,h[6],h[7],h[8]) end
                end
                gloss(lit(h[1]),lit(h[2]),lit(h[3]),lit(h[4]))
            end
            finish()
            o.setoption("blend",previous or "none")
        end
    end

    -- Pack visible points once. Graph callbacks keep the original sparse
    -- indices and receive links in the same order as the Lua search below.
    local function nearby_batch(grid,count,radius,limit,draw)
        if count < 32 or count > 16384 or count*limit > 262144 then return false end
        local core = B.core()
        local links = core and core.proximity_links
        if raw_type(links) ~= "function" then return false end
        local xyz,ids,n = {},{},0
        for i=1,count do
            local a=grid[i]
            if a and a.a>0 then
                local k=n*3
                xyz[k+1],xyz[k+2],xyz[k+3]=a.wx,a.wy,a.wz
                n=n+1
                ids[n]=i
            end
        end
        if n<2 then return true end
        local ok,edges=pcall(links,xyz,radius,limit)
        if not ok or raw_type(edges)~="table" or #edges%3~=0 or #edges>3*n*limit then return false end
        -- Check before submitting anything so a rejected batch cannot draw twice.
        for k=1,#edges,3 do
            if not ids[edges[k]] or not ids[edges[k+1]] or not is_finite(edges[k+2]) then return false end
        end
        for k=1,#edges,3 do
            local i,j=ids[edges[k]],ids[edges[k+1]]
            draw(grid[i],grid[j],edges[k+2],i,j)
        end
        return true
    end

    -- A cell is one search radius wide, so only 27 cells can contain neighbors.
    local function nearby(grid,count,radius,limit,skip,draw)
        if not skip and nearby_batch(grid,count,radius,limit,draw) then return end
        local cells,ids,distances={},{},{}
        local function key(x,y,z) return x..":"..y..":"..z end
        local function cell(p)
            return math_floor(p.wx/radius),math_floor(p.wy/radius),math_floor(p.wz/radius)
        end
        for i=1,count do
            local a=grid[i]
            if a and a.a>0 then
                local k=key(cell(a))
                local bucket=cells[k] or {}
                bucket[#bucket+1]=i
                cells[k]=bucket
            end
        end
        local radius2=radius*radius
        local seen={}
        for i=1,count do
            local a=grid[i]
            if a and a.a>0 then
                local x,y,z=cell(a)
                local n=0
                for dz=-1,1 do
                    for dy=-1,1 do
                        for dx=-1,1 do
                            local bucket=cells[key(x+dx,y+dy,z+dz)]
                            if bucket then
                                for t=1,#bucket do
                                    local j=bucket[t]
                                    if j~=i and not (skip and skip[a] and skip[a][grid[j]]) then
                                        local b=grid[j]
                                        local d=(a.wx-b.wx)^2+(a.wy-b.wy)^2+(a.wz-b.wz)^2
                                        if d>1e-8 and d<radius2 then
                                            local p=n+1
                                            while p>1 and (d<distances[p-1] or (d==distances[p-1] and j<ids[p-1])) do
                                                if p<=limit then ids[p],distances[p]=ids[p-1],distances[p-1] end
                                                p=p-1
                                            end
                                            if p<=limit then
                                                n=math_min(limit,n+1)
                                                ids[p],distances[p]=j,d
                                            end
                                        end
                                    end
                                end
                            end
                        end
                    end
                end
                for j=1,n do
                    local b=ids[j]
                    local pair=math_min(i,b)*(count+1)+math_max(i,b)
                    if not seen[pair] then
                        seen[pair]=true
                        draw(a,grid[b],1-math_sqrt(distances[j])/radius,i,b)
                    end
                end
            end
        end
    end

    gc.nearby = nearby

    local function lines(o,grid,nx,ny,opt,scale,shared)
        scale=enabled(opt.fit) and scale or 1
        local half=val(opt.width,0,40,1)*.5
        local start=val(opt.dist,1,3600,100)*scale
        local range=val(opt.fade,0,3600,1)*scale
        local opacity=val(opt.opacity,0,150,100)*.01
        local progress=val(opt.progress,0,100,100)*.01
        local mode=math_floor(val(opt.mode,0,4,0))
        local colors=enabled(opt.gradient)
        if half==0 or opacity==0 or progress==0 then return end
        local push,flush=batch(o,4)
        local used=mode==4 and {} or nil
        local function edge(a,b,t,source,weight)
            if not a or not b or a.a<=0 or b.a<=0 or t<=0 then return false end
            local length=distance(a,b)
            local width=half*(weight and 1 or fade(length,start,range))
            if width<=0 or length<1e-5 then return false end
            local dx,dy=b.x-a.x,b.y-a.y
            local s=math_sqrt(dx*dx+dy*dy)
            if s<1e-6 then return false end
            local px,py=-dy*width/s,dx*width/s
            local wa,wb=a.psc,a.psc+(b.psc-a.psc)*t
            local x,y,z=a.x+dx*t,a.y+dy*t,a.z+(b.z-a.z)*t
            if used and not weight then
                used[a],used[b]=used[a] or {},used[b] or {}
                used[a][b],used[b][a]=true,true
            end
            local c0=source or a
            local c1=colors and b or c0
            local ao=weight and opacity*weight or (mode==0 and math_min(opacity,1) or opacity)
            local aa=saturate(ao*(colors and a.a or a.a*b.a))
            local ab=colors and saturate(ao*(a.a+(b.a-a.a)*t)) or aa
            local r0,g0,b0=c0.r*aa,c0.g*aa,c0.b*aa
            local r1,g1,b1=(c0.r+(c1.r-c0.r)*t)*ab,(c0.g+(c1.g-c0.g)*t)*ab,(c0.b+(c1.b-c0.b)*t)*ab
            push({a.x-px*wa,a.y-py*wa,a.z,r0,g0,b0,aa},{x-px*wb,y-py*wb,z,r1,g1,b1,ab},
                 {x+px*wb,y+py*wb,z,r1,g1,b1,ab},{a.x+px*wa,a.y+py*wa,a.z,r0,g0,b0,aa})
            return true
        end
        if mode==0 or mode==4 then
            for y=0,ny-2 do
                for x=1,nx-1 do
                    local i=y*nx+x
                    local a,b,c,d=grid[i],grid[i+1],grid[i+nx+1],grid[i+nx]
                    if y%2==0 then
                        edge(a,b,progress)
                        edge(b,c,progress)
                        if colors then edge(d,b,progress) else edge(b,d,progress) end
                    else
                        edge(b,a,progress,not colors and a or nil)
                        edge(c,b,progress,not colors and b or nil)
                        edge(a,c,progress)
                    end
                    if x==1 then edge(a,d,progress) end
                    if y==ny-2 then edge(d,c,progress) end
                end
            end
        elseif mode<3 then
            local order={}
            for x=1,nx do
                for y=0,ny-1 do
                    local v=grid[y*nx+x]
                    if v and v.a>0 then order[#order+1]=v end
                end
            end
            local seed=math_floor(val(opt.shuffle,0,99999,0))
            if seed>0 then
                for i=#order,2,-1 do
                    local j=1+math_floor(B.rand01(seed,i,0)*i)
                    order[i],order[j]=order[j],order[i]
                end
            end
            local limit=math_floor(val(opt.limit,1,32,4))
            local stop=progress*#order
            for i=1,math_ceil(stop) do
                if mode==1 then
                    edge(order[i],order[i%#order+1],math_min(1,stop-i+1))
                else
                    local links=0
                    for j=i+1,math_ceil(stop) do
                        if edge(order[i],order[j],math_min(1,stop-j+1)) then
                            links=links+1
                            if links>=limit then break end
                        end
                    end
                end
            end
        end
        if mode>=3 then
            local limit=math_floor(val(opt.limit,1,32,4))
            local radius=val(opt.radius,1,14400,220)*scale
            local gain=val(opt.network,0,100,55)*.01
            if gain>0 then
                if shared then
                    for i=1,#shared,3 do
                        edge(grid[shared[i]],grid[shared[i+1]],progress,nil,gain*shared[i+2])
                    end
                else
                    nearby(grid,nx*ny,radius,limit,used,function(a,b,f) edge(a,b,progress,nil,gain*f) end)
                end
            end
        end
        flush()
    end

    function gc.overlay(o,grid,nx,ny,layers,scale)
        local poly,line=layers.poly,layers.line
        local shared
        if line and poly and line.mode==3 and poly.topology==1 and val(poly.opacity,0,100,100)>0
            and enabled(line.fit)==enabled(poly.fit)
            and val(poly.radius,1,3600,220)==val(line.radius,1,14400,220)
            and val(poly.limit,2,16,6)==val(line.limit,1,32,4) then
            shared={}
        end
        if poly then polygons(o,grid,nx,ny,poly,scale or 1,shared) end
        if line then lines(o,grid,nx,ny,line,scale or 1,shared) end
    end

    local function dots(o,grid,count,opt)
        local size=val(opt.size,0,100,10)*.5
        local opacity=val(opt.point_opacity,0,100,100)*.01
        if size<=0 or opacity<=0 or opt.points==false or opt.points==0 then return end
        local square=opt.figure==1
        local push,flush=batch(o,square and 4 or 3)
        local sides=12
        local cos,sin={},{}
        if not square then
            for i=0,sides do
                local t=i*2*math_pi/sides
                cos[i],sin[i]=math_cos(t),math_sin(t)
            end
        end
        for i=1,count do
            local v=grid[i]
            if v and v.a>0 then
                local radius=size*v.psc
                local alpha=v.a*opacity
                local r,g,b=v.r*alpha,v.g*alpha,v.b*alpha
                local function point(x,y) return {v.x+x*radius,v.y+y*radius,v.z,r,g,b,alpha} end
                if square then
                    push(point(-1,-1),point(1,-1),point(1,1),point(-1,1))
                else
                    local center,prev=point(0,0),point(1,0)
                    for j=1,sides do
                        local nextv=point(cos[j],sin[j])
                        push(center,prev,nextv)
                        prev=nextv
                    end
                end
            end
        end
        flush()
    end

    -- Exact zero-state response to cos(wt) and sin(wt) for
    -- d'' + 2*zeta*k*d' + k^2*d = k^2*field. Evaluate once per frequency,
    -- without replaying earlier frames or sharing velocity between objects.
    local function drive(t,freq,zeta)
        local k=2*math_pi*freq
        local h0=B.spring.step(1,0,0,t,freq,zeta)
        local h1=B.spring.step(0,1,0,t,freq,zeta)
        return 1-h0,function(w)
            local a,b=k*k-w*w,2*zeta*k*w
            local norm=k*k/(a*a+b*b)
            local x,y=math_cos(w*t)-h0,math_sin(w*t)-w*h1
            return (a*x+b*y)*norm,(a*y-b*x)*norm
        end
    end

    local function particle_field(opt,w,h)
        if not opt then return end
        local mode=math_floor(val(opt.mode,0,4,0))
        local t=val(opt.time,0,1e6,0)*val(opt.speed,0,5,1)
        local strength=val(opt.strength,0,300,100)*.01
        if mode==0 or t==0 or strength==0 then return end
        local cx,cy=val(opt.x,-8192,8192,0),val(opt.y,-8192,8192,0)
        local size=.5*math_sqrt(w*w+h*h)
        local radius=val(opt.radius,0,8192,0)
        if radius==0 then radius=1.4*size end
        size=math_min(size,radius)
        local depth=val(opt.depth,0,200,60)*.01
        local step,harmonic=drive(t,val(opt.spring,.1,5,1.2),val(opt.damping,5,150,65)*.01)
        local force
        if mode==1 then
            local a,b=harmonic(2.4)
            local c,d=harmonic(1.05)
            local sign=enabled(opt.reverse) and -1 or 1
            force=function(x,y,z,r)
                local u=a+(c-a)*r-step
                local v=(b+(d-b)*r)*sign
                return x*u-y*v,y*u+x*v,.45*(x*v+y*u)
            end
        elseif mode==2 then
            local a,b=harmonic(1.7)
            local c,d=harmonic(2.51)
            local e,f=harmonic(3.97)
            local seed=math_floor(val(opt.seed,0,99999,1))
            local p,q,s=6.28*B.rand01(seed,1,7),6.28*B.rand01(seed,2,7),6.28*B.rand01(seed,3,7)
            local function wave(cosine,sine,phase)
                return sine*math_cos(phase)+cosine*math_sin(phase)
            end
            -- Each wave pushes perpendicular to its spatial wave vector.
            force=function(x,y,z)
                local u=wave(a,b,p+(5*y+3*z)/size)
                local v=wave(c,d,q+(7*x-2*z)/size)
                local m=wave(e,f,s+11*(x+y)/size)
                return size*(.14*u+.06*m),size*(.12*v-.06*m),size*.2*m
            end
        elseif mode==3 then
            local a,b=harmonic(3.3)
            force=function(x,y,z)
                local pull=.48*(a-step)
                return x*pull,y*pull,z*pull+.26*size*b
            end
        else
            local a,b=harmonic(4.2)
            force=function(x,y,z,r)
                local phase=12*r
                local crest=step-a*math_cos(phase)-b*math_sin(phase)
                local push=.16*size*crest/math_max(radius*r,.08*size)
                return x*push,y*push,.18*size*crest
            end
        end
        return function(X,Y,Z)
            local x,y=X-cx,Y-cy
            local r=math_sqrt(x*x+y*y+Z*Z)/radius
            if r>=1 then return X,Y,Z end
            local d=1-r*r
            local gain=strength*d*d*(3-2*d)
            local dx,dy,dz=force(x,y,Z,r)
            dz=dz*gain*depth
            -- Keep the added depth clear of the projection pole on large images.
            return X+gain*dx,Y+gain*dy,Z+dz/math_sqrt(1+(dz/480)^2)
        end
    end

    local function project(move,x,y,z,u,v,r,g,b,a)
        if move then x,y,z=move(x,y,z) end
        local ps=1150/math_max(120,1150+z)
        return {x=x*ps,y=y*ps,z=0,wx=x,wy=y,wz=z,psc=ps,u=u,v=v,r=r,g=g,b=b,a=a}
    end

    -- Closed-form paths are independent of preview order. The force field
    -- displaces the travelling position, never the original sample anchor.
    local function flight_path(opt,w,h)
        local seed=math_floor(val(opt.seed,0,99999,2026))
        local travel=val(opt.time,0,1e6,0)*val(opt.speed,0,2400,180)
        local depth=val(opt.depth,0,1000,220)
        local path=val(opt.flight,0,2,0)
        local function advance(x,d,span)
            if span<=0 then return 0 end
            if d==0 then return x end
            local u=.5+(x+d)/span
            if path~=0 then return (u%1-.5)*span end
            return (.5-math_abs(u%2-1))*span
        end
        return function(i,x,y,z)
            local a,b,c=B.philox4x32(i,seed,6,9,101,202)
            local vx,vy,vz=unit(a-.5,b-.5,c-.5)
            if path==2 and depth>0 then
                vx,vy,vz=vx*.18,vy*.18,-(.65+.7*c)
            end
            return advance(x,travel*vx,w),advance(y,travel*vy,h),advance(z,travel*vz,depth)
        end
    end

    -- One private-VM batch for the absolute positions. Pixel reads, palette
    -- selection, forces and drawing remain in the object's own context.
    local flight_random=B.philox4x32
    local flight_mix=B.oklab_lerp
    local flight_colors={}
    local function flight_batch(opt,w,h,count,cols,sx,sy,dynamic_color)
        if count<64 or B.philox4x32~=flight_random then return end
        -- Traced 64-bit multiplies are cheaper than crossing the VM for
        -- a single velocity stream or a live palette with no reusable ramp.
        if (cols>0 or dynamic_color) and HAS_FFI and HAS_BIT and HAS_JIT and
           raw_type(jit.status)=="function" and jit.status() then return end
        local core=B.core()
        local run=core and core.vm_particle_flight
        if raw_type(run)~="function" then return end
        local seed=math_floor(val(opt.seed,0,99999,2026))
        local travel=val(opt.time,0,1e6,0)*val(opt.speed,0,2400,180)
        local ok,values=pcall(run,count,seed,w,h,val(opt.depth,0,1000,220),
            travel,val(opt.flight,0,2,0),cols,sx,sy)
        if not ok or raw_type(values)~="table" or #values~=count*(cols==0 and 6 or 3) then return end
        for i=1,#values do if not is_finite(values[i]) then return end end
        return values
    end

    local function free_particles(o,opt,w,h,move)
        local count=math_floor(val(opt.count,3,2000,180))
        local seed=math_floor(val(opt.seed,0,99999,2026))
        local depth=val(opt.depth,0,1000,220)
        local first,last=opt.first or 0x38bdf8,opt.last or 0xf472b6
        local palette
        if enabled(opt.bus) then
            local entry=B.bus.get_color(math_floor(val(opt.slot,1,16,1)))
            if raw_type(entry)=="table" and (not entry.matches or entry:matches(o)) then
                palette=entry.palette or entry.colors
            end
            if raw_type(palette)~="table" or #palette==0 then palette=nil end
        end
        local dynamic_color=palette or B.oklab_lerp~=flight_mix
        local packed=flight_batch(opt,w,h,count,0,1,1,dynamic_color)
        local fly=not packed and flight_path(opt,w,h)
        local r1,g1,b1=B.hex_to_rgb(first)
        local r2,g2,b2=B.hex_to_rgb(last)
        -- Hue is fixed by seed and particle index. Cache one bounded color
        -- ramp only for constant endpoints, never a live palette or callback.
        local colors
        if packed and not dynamic_color then
            local c=flight_colors
            if c.seed~=seed or c.r1~=r1 or c.g1~=g1 or c.b1~=b1 or c.r2~=r2 or c.g2~=g2 or c.b2~=b2 then
                flight_colors={seed=seed,r1=r1,g1=g1,b1=b1,r2=r2,g2=g2,b2=b2}
            end
            colors=flight_colors
        end
        local grid={}
        for i=1,count do
            local X,Y,Z,x,y,hue
            if packed then
                local k=(i-1)*6
                X,Y,Z=packed[k+1],packed[k+2],packed[k+3]
                x,y,hue=packed[k+4],packed[k+5],packed[k+6]
            else
                local z
                x,y,z,hue=B.philox4x32(i,seed,5,9,101,202)
                X,Y,Z=fly(i,(x-.5)*w*.88,(y-.5)*h*.88,(z-.5)*depth)
            end
            local tint=palette and palette[1+math_floor(hue*#palette)]
            local r,g,b
            local rgb=colors and colors[i]
            if rgb then
                r,g,b=rgb[1],rgb[2],rgb[3]
            elseif raw_type(tint)=="table" and is_finite(tint.r) and is_finite(tint.g) and is_finite(tint.b) then
                r,g,b=tint.r,tint.g,tint.b
            else
                r,g,b=B.oklab_lerp(r1,g1,b1,r2,g2,b2,hue)
                if colors then colors[i]={r,g,b} end
            end
            grid[i]=project(move,X,Y,Z,x,y,saturate(r),saturate(g),saturate(b),1)
        end
        return grid,count,1
    end

    function gc.grid_shape(sh_id, u, v, id0, total_n, px_loc, py_loc, lum, z_sc, base_r)
        local dz = (lum - 0.5) * z_sc
        if sh_id == 1 then
            local r = base_r * (0.08 + 0.92 * v)
            local th = u * TWO_PI
            return math_cos(th) * r, math_sin(th) * r, dz * 0.5
        elseif sh_id == 2 then
            local th = (u - 0.5) * TWO_PI
            local rr = base_r * 0.72 + dz * 0.35
            return math_sin(th) * rr, (v - 0.5) * base_r * 1.8, math_cos(th) * rr
        elseif sh_id == 3 then
            local th = (u - 0.5) * TWO_PI
            local ph = (v - 0.5) * math_pi
            local cp = math_cos(ph)
            local rr = base_r * 0.82 + dz * 0.35
            return math_sin(th) * cp * rr, math_sin(ph) * rr, math_cos(th) * cp * rr
        elseif sh_id == 4 then
            local th = u * TWO_PI
            local ph = v * TWO_PI
            local R, rt = base_r * 0.65, base_r * 0.26 + dz * 0.25
            local rr = R + rt * math_cos(ph)
            return rr * math_cos(th), rr * math_sin(th), rt * math_sin(ph)
        elseif sh_id == 5 then
            local side = math_max(2, math_ceil(total_n ^ (1.0 / 3.0)))
            local s2 = side * side
            local iz = math_floor(id0 / s2)
            local rem = id0 - iz * s2
            local iy = math_floor(rem / side)
            local ix = rem - iy * side
            local span = base_r * 1.35
            local inv = 1.0 / math_max(side - 1, 1)
            return (ix * inv - 0.5) * span, (iy * inv - 0.5) * span, (iz * inv - 0.5) * span + dz * 0.25
        end
        return px_loc, py_loc, dz
    end

    local function height_map(opt,w,h,nx,ny)
        if not opt then return end
        local start,finish=val(opt.from,0,5,0),val(opt.to,0,5,3)
        local progress=val(opt.progress,0,100,0)*.01
        local depth=val(opt.height,-600,600,140)
        local twist=val(opt.twist,-360,360,0)*math_pi/180
        local qw,qx,qy,qz=B.quat_from_euler_zyx_deg(val(opt.rx,-180,180,24),
            val(opt.ry,-180,180,-18),val(opt.rz,-180,180,0))
        local radius=.5*math_max(w,h)
        return function(u,v,i,col)
            local lum=(.2126*math_floor(col/65536)+.7152*(math_floor(col/256)%256)+.0722*(col%256))/255
            local x,y,z=gc.grid_shape(start,u,v,i,nx*ny,(u-.5)*w,(v-.5)*h,lum,depth,radius)
            if progress>0 then
                local a,b,c=gc.grid_shape(finish,u,v,i,nx*ny,(u-.5)*w,(v-.5)*h,lum,depth,radius)
                x,y,z=x+(a-x)*progress,y+(b-y)*progress,z+(c-z)*progress
            end
            if twist~=0 then
                local angle=y*twist/h
                local c,s=math_cos(angle),math_sin(angle)
                x,z=x*c-z*s,x*s+z*c
            end
            return B.quat_rotate(qw,qx,qy,qz,x,y,z)
        end
    end

    local function sample_grid(o,opt,w,h,move,mesh,flight)
        local nx=1+math_floor(val(opt.cols,1,64,10))
        local ny=1+math_floor(val(opt.rows,1,64,10))
        local sx=val(opt.sx,1,9000,85)*.01
        local sy=val(opt.sy,-1,9000,100)*.01
        if sy<0 then sy=sx end
        local form=val(opt.form,0,400,0)*.01
        local height=height_map(mesh,w,h,nx,ny)
        local packed=flight and not height and form==0 and flight_batch(flight,w,h,nx*ny,nx,sx,sy)
        local fly=flight and not packed and flight_path(flight,w,h)
        local grid={}
        for y=0,ny-1 do
            local v=y/(ny-1)
            for x=0,nx-1 do
                local u=x/(nx-1)
                local col,alpha=o.getpixel(math_floor(u*(w-1)),math_floor(v*(h-1)),"col")
                local a=val(alpha,0,1,1)
                if enabled(opt.binary) then a=a>=.5 and 1 or 0 end
                col=val(col,0,0xffffff,0)
                local X,Y,Z=(u-.5)*w*sx,(v-.5)*h*sy,0
                if packed then
                    local k=(y*nx+x)*3
                    X,Y,Z=packed[k+1],packed[k+2],packed[k+3]
                elseif height then
                    X,Y,Z=height(u,v,y*nx+x,col)
                    X,Y=X*sx,Y*sy
                elseif form>0 then
                    local phi,beta=2*math_pi*u,math_pi*v
                    local c,s=math_cos(phi),math_sin(phi)
                    local rw,rh=w*sx*.5,h*sy*.5
                    local function morph(t,x1,y1,z1)
                        t=saturate(t)
                        X,Y,Z=X+(x1-X)*t,Y+(y1-Y)*t,Z+(z1-Z)*t
                    end
                    morph(form,-s*rw,Y,c*rw)
                    local rad=math_sin(beta)*rw
                    morph(form-1,-s*rad,-math_cos(beta)*rh,c*rad)
                    rad=rw+.25*rh*math_cos(2*beta)
                    morph(form-2,-s*rad,.25*rh*math_sin(2*beta),c*rad)
                    morph(form-3,-s*rad,c*rad,.25*rh*math_sin(2*beta))
                end
                if fly then X,Y,Z=fly(y*nx+x+1,X,Y,Z) end
                grid[y*nx+x+1]=project(move,X,Y,Z,u,v,math_floor(col/65536)/255,
                    math_floor(col/256)%256/255,col%256/255,a)
            end
        end
        return grid,nx,ny
    end

    local function regular_grid(o,layers,opt,w,h,px,py,scale)
        if layers.free or layers.flight or layers.mesh or layers.field or val(opt.form,0,400,0)>0 then return false end
        local main,line,poly=layers.main,layers.line,layers.poly
        if line and val(line.mode,0,4,0)~=0 then return false end
        if poly and (poly.topology==1 or enabled(poly.texture) or enabled(poly.reflect) or enabled(poly.env)
            or val(poly.random,0,100,0)>0) then return false end
        local mod=B.render.field(o,true)
        if not mod then return false end
        local cols,rows=math_floor(val(opt.cols,1,64,10)),math_floor(val(opt.rows,1,64,10))
        local sx,sy=val(opt.sx,1,9000,85)*.01,val(opt.sy,-1,9000,100)*.01
        if sy<0 then sy=sx end
        local dx,dy=w*sx/cols,h*sy/rows
        local req={field_engine=2,cols=cols,rows=rows,pad_x=px,pad_y=py,
            scale_x=sx,scale_y=sy,binary_alpha=enabled(opt.binary) and 1 or 0,
            grid_flags=(line and enabled(line.gradient) and 2 or 0)
                +(main and main.figure==1 and 4 or 0)+(poly and enabled(poly.tri) and 8 or 0)}
        if main and main.points~=0 and main.points~=false then
            req.size=val(main.size,0,100,10)
            req.opacity=val(main.point_opacity,0,100,100)*.01
        end
        if line then
            local fit=enabled(line.fit) and scale or 1
            local start,range=val(line.dist,1,3600,100)*fit,val(line.fade,0,3600,1)*fit
            local width=val(line.width,0,40,1)
            req.progress=val(line.progress,0,100,100)*.01
            req.edge_opacity=val(line.opacity,0,100,100)*.01
            req.edge_width=width*fade(dx,start,range)
            req.edge_height=width*fade(dy,start,range)
            req.edge_diagonal=width*fade(math_sqrt(dx*dx+dy*dy),start,range)
        end
        if poly then
            local fit=enabled(poly.fit) and scale or 1
            local start,range=val(poly.dist,0,7200,200)*fit,val(poly.fade,0,3600,100)*fit
            req.face_opacity=val(poly.opacity,0,100,100)*.01*fade(math_max(dx,dy),start,range)
        end
        local prepared,token=pcall(mod.prepare_particles,req)
        if not prepared then return false end
        local ok,drawn=pcall(B.render.submit,o,"particlefx",mod,token)
        return ok and drawn
    end

    local function render(o,layers)
        local opt=layers.main or layers.line or layers.poly
        local w,h=o.w,o.h
        if not w or not h then w,h=o.getpixel() end
        if not opt or not w or not h or w<1 or h<1 then return end
        local mw,mh=o.getinfo("image_max")
        local pad=math_floor(val(opt.pad,0,800,8))
        local px=math_max(0,math_min(pad,math_floor(((mw or w)-w)*.5)))
        local py=math_max(0,math_min(pad,math_floor(((mh or h)-h)*.5)))
        local scale=math_max(1,w/1280,h/720)
        if regular_grid(o,layers,opt,w,h,px,py,scale) then return end
        local move=particle_field(layers.field,w,h)
        local grid,nx,ny
        local free=layers.free or layers.flight
        if layers.free then
            grid,nx,ny=free_particles(o,free,w,h,move)
        else
            grid,nx,ny=sample_grid(o,opt,w,h,move,layers.mesh,layers.flight)
        end
        if free then
            local line,poly=layers.line,layers.poly
            if line then
                line.mode,line.limit,line.radius,line.fit,line.network=3,free.limit,free.radius,0,100
            end
            if poly then
                poly.topology,poly.limit,poly.radius,poly.fit=1,free.limit,free.radius,0
                poly.texture,poly.source=0,0
            end
        end
        local tw,th=w+2*px,h+2*py
        o.setoption("drawtarget","tempbuffer",tw,th)
        o.clearbuffer("tempbuffer",tw,th)
        gc.overlay(o,grid,nx,ny,layers,scale)
        if layers.main then dots(o,grid,nx*ny,layers.main) end
        o.copybuffer("object","tempbuffer")
        o.setoption("drawtarget","framebuffer")
    end

    local names={DrawLine="line",DrawPolygon="poly",["Draw(Mein)"]="main",["画素3D展開"]="pixel"}
    local function neighbor(o,offset)
        if not o.getoption then return end
        local name=o.getoption("script_name",offset,true)
        if raw_type(name)~="string" then return end
        local title,pack=name:match("^([^@]+)@(.*)$")
        if pack and pack~="Aul2Box_PixelCloud" then return end
        return names[title or name]
    end
    local pending
    function gc.collect(o,role,options)
        local record=pending
        pending=nil
        local layers={}
        if record and record.next==role and record.id==o.id and record.index==o.index
            and record.layer==o.layer and record:matches(o) and neighbor(o,-1)==record.last then
            layers=record.layers
        end
        if role=="pixel" then return layers end
        layers[role]=options
        local following=neighbor(o,1)
        if following=="pixel" then
            local effect="画素3D展開@Aul2Box_PixelCloud"
            local mode=o.getvalue(effect,"展開形式")
            local preset=o.getvalue(effect,"方式")
            if not (preset==4 or preset=="GetColor" or ((preset==0 or preset=="ボクセル展開") and (mode==4 or mode=="図形ドット"))) then
                following=nil
            end
        end
        if following and following~=role then
            pending=B.bus.stamp_render({id=o.id,index=o.index,layer=o.layer,last=role,next=following,layers=layers},o)
        else
            render(o,layers)
        end
    end
    function gc.draw(o,layers)
        render(o,layers)
    end
end

-- Custom child animations and missing/older ParticleFX builds use a
-- short, deterministic local solve. Replay the last 240 ms from each
-- analytic endpoint rather than retaining stale state across a seek.
function B.resolve_particle_pairs(list,n,f)
    if n<2 or not f or not f.pair_mode then return end
    local contact=f.pair_mode>=5
    local mode=contact and f.pair_mode-3 or f.pair_mode
    local r=f.collision_radius*f.pair_range
    local diameter=f.collision_radius*2
    local steps=math_min(n>4096 and 1 or 4,math_max(1,f.collision_steps))
    local dt=.24/steps
    local decay=math_exp(-((f.drag or 0)+(f.attraction or 0))*dt)
    local x,y,z,vx,vy,vz={},{},{},{},{},{}
    local nx,ny,nz={},{},{}
    local function key(a,b,c)
        return ((a%131072)*131072+b%131072)*131072+c%131072
    end
    local volume=false
    for i=1,n do
        local p=list[i]
        vx[i],vy[i],vz[i]=p.vx or 0,p.vy or 0,p.vz or 0
        local t=math_min(.24,math_max(0,p.age or 0))
        x[i],y[i],z[i]=p.x-vx[i]*t,p.y-vy[i]*t,p.z-vz[i]*t
        volume=volume or z[i]~=0 or vz[i]~=0
    end
    local dzmax=volume and 1 or 0
    local cap=n>4096 and 4 or volume and 12 or 24
    for step=steps-1,0,-1 do
        local grid={}
        for i=1,n do
            if (list[i].age or 0)>step*dt then
                local k=key(math_floor(x[i]/r),math_floor(y[i]/r),math_floor(z[i]/r))
                local bucket=grid[k]
                if not bucket then bucket={}; grid[k]=bucket end
                bucket[#bucket+1]=i
            end
        end
        for i=1,n do
            local p=list[i]
            local t=math_min(dt,(p.age or 0)-step*dt)
            if t>0 then
                local cx,cy,cz=math_floor(x[i]/r),math_floor(y[i]/r),math_floor(z[i]/r)
                local ax,ay,az,weight=0,0,0,0
                local sx,sy,sz,overlap=0,0,0,0
                local ix,iy,iz,closing=0,0,0,0
                for a=cx-1,cx+1 do for b=cy-1,cy+1 do for c=cz-dzmax,cz+dzmax do
                    local bucket=grid[key(a,b,c)]
                    if bucket then
                        local take=math_min(cap,#bucket)
                        local samples=#bucket/take
                        for k=0,take-1 do
                            local j=bucket[1+(math_floor(k*samples)+i*97)%#bucket]
                            if i~=j then
                                local dx,dy,dz=x[i]-x[j],y[i]-y[j],z[i]-z[j]
                                local d2=dx*dx+dy*dy+dz*dz
                                if d2<r*r then
                                    local d=math_sqrt(d2)
                                    if d<1e-5 then
                                        local angle=i*2.399963
                                        local other=j*2.399963
                                        dx,dy,dz=math_cos(angle)-math_cos(other),math_sin(angle)-math_sin(other),0
                                        local length=math_max(1e-5,math_sqrt(dx*dx+dy*dy))
                                        dx,dy=dx/length,dy/length
                                    else dx,dy,dz=dx/d,dy/d,dz/d end
                                    local q=d/r
                                    local w=(1-q)*(1-q)
                                    local force=(mode==2 and -f.pair_pull or f.pair_push)*w
                                    if mode==4 then
                                        local push=math_max(0,1-q/.3)
                                        local pull=math_max(0,1-math_abs(q-.65)/.35)
                                        force,w=f.pair_push*push-f.pair_pull*pull,push+pull
                                    elseif mode==2 and d<1e-5 then force=0 end
                                    force=force*samples
                                    ax,ay,az=ax+dx*force,ay+dy*force,az+dz*force
                                    weight=weight+w*samples
                                    if contact and d<diameter then
                                        local shift=.5*(diameter-d)
                                        sx,sy,sz=sx+dx*shift,sy+dy*shift,sz+dz*shift
                                        overlap=overlap+1
                                        local ux,uy,uz=vx[i]-vx[j],vy[i]-vy[j],vz[i]-vz[j]
                                        local rel=ux*dx+uy*dy+uz*dz
                                        if rel<0 then
                                            local bounce=-.5*(1+f.restitution)*rel
                                            ux,uy,uz=ux-rel*dx,uy-rel*dy,uz-rel*dz
                                            local loss=math_min(.5,f.friction*bounce/math_sqrt(ux*ux+uy*uy+uz*uz+1e-10))
                                            ix,iy,iz=ix+bounce*dx-loss*ux,iy+bounce*dy-loss*uy,iz+bounce*dz-loss*uz
                                            closing=closing+1
                                        end
                                    end
                                end
                            end
                        end
                    end
                end end end
                local gain=t/math_max(1,weight)
                local damp=t==dt and decay or decay^(t/dt)
                local bounce=1/math_max(1,closing)
                nx[i]=(p.vx or 0)+(vx[i]-(p.vx or 0))*damp+gain*ax+bounce*ix
                ny[i]=(p.vy or 0)+(vy[i]-(p.vy or 0))*damp+gain*ay+bounce*iy
                nz[i]=(p.vz or 0)+(vz[i]-(p.vz or 0))*damp+gain*az+bounce*iz
                local fix=1/math_max(1,overlap)
                p.x,p.y,p.z=x[i]+t*nx[i]+fix*sx,y[i]+t*ny[i]+fix*sy,z[i]+t*nz[i]+fix*sz
            end
        end
        for i=1,n do
            local p=list[i]
            if (p.age or 0)>step*dt then
                x[i],y[i],z[i]=p.x,p.y,p.z
                vx[i],vy[i],vz[i]=nx[i],ny[i],nz[i]
            end
        end
    end
end

-- One batch per Lua state. Nested draws cannot borrow the active batch.
do
    local idle
    local function create_batch()
        local rows, out = {}, {}
        local n, used = 0, 0
        local batch = {}
        local function vertex(x,y,z,r,g,b,a)
            used = used+1
            local v = rows[used]
            if not v then
                v = {x,y,z,r,g,b,a}
                if used<=16384 then rows[used]=v end
            else
                v[1],v[2],v[3],v[4],v[5],v[6],v[7] = x,y,z,r,g,b,a
            end
            return v
        end
        function batch.triangle(x0,y0,x1,y1,x2,y2,r,g,b,a)
            r,g,b=r*a,g*a,b*a
            out[n+1]=vertex(x0,y0,0,r,g,b,a)
            out[n+2]=vertex(x1,y1,0,r,g,b,a)
            out[n+3]=vertex(x2,y2,0,r,g,b,a)
            n=n+3
        end
        function batch.quad(x0,y0,z0,x1,y1,z1,x2,y2,z2,x3,y3,z3,r,g,b,a)
            r,g,b=r*a,g*a,b*a
            local v0=vertex(x0,y0,z0,r,g,b,a)
            local v2=vertex(x2,y2,z2,r,g,b,a)
            out[n+1],out[n+2],out[n+3]=v0,vertex(x1,y1,z1,r,g,b,a),v2
            out[n+4],out[n+5],out[n+6]=v0,v2,vertex(x3,y3,z3,r,g,b,a)
            n=n+6
        end
        function batch.flat_quad(x0,y0,x1,y1,x2,y2,x3,y3,r,g,b,a)
            batch.quad(x0,y0,0,x1,y1,0,x2,y2,0,x3,y3,0,r,g,b,a)
        end
        local ring={}
        for i=0,15 do
            ring[i*2]=math_cos(math_pi*i/8)
            ring[i*2+1]=math_sin(math_pi*i/8)
        end
        function batch.disc(p)
            -- Share both rings between adjacent triangles, with one pixel
            -- of premultiplied coverage at the edge.
            local a=p.a*math_min(1,2*p.d)
            local r,g,b=p.r*a,p.g*a,p.b*a
            local lo,hi=math_max(.01,p.d-.5),p.d+.5
            local center=vertex(p.x,p.y,0,r,g,b,a)
            local first,outer,prev,edge
            local step=p.d<=5 and 4 or 2
            for j=0,32,step do
                local v,t=first,outer
                if j<32 then
                    local x,y=ring[j],ring[j+1]
                    v=vertex(p.x+x*lo,p.y+y*lo,0,r,g,b,a)
                    t=vertex(p.x+x*hi,p.y+y*hi,0,0,0,0,0)
                end
                if prev then
                    out[n+1],out[n+2],out[n+3]=center,prev,v
                    out[n+4],out[n+5],out[n+6]=prev,edge,t
                    out[n+7],out[n+8],out[n+9]=prev,t,v
                    n=n+9
                else first,outer=v,t end
                prev,edge=v,t
            end
        end
        function batch.flush(host)
            if n==0 then return end
            for i=n+1,#out do out[i]=nil end
            local drawn=B.render.drawpoly(host,out,3,1.0)
            n,used=0,0
            return drawn~=false
        end
        function batch.pending() return n end
        function batch.draw(host,add)
            if n>0 then
                for i=n+1,#out do out[i]=nil end
                if add then host.setoption("blend","add") end
                B.render.drawpoly(host,out,3,1.0)
                if add then host.setoption("blend","none") end
            end
            if n>24576 then out={} end
            n,used=0,0
            idle=batch
        end
        return batch
    end

    function B.render.color_batch()
        local batch = idle or create_batch()
        idle=nil
        return batch
    end

    -- Match the field_cs slot hash and birth clock. For small planar point
    -- emitters the host can draw the complete geometry in one vertex batch.
    local function mix32(n)
        n=umul32(bxor32(n,rshift32(n,16)),0x7feb352d)
        n=umul32(bxor32(n,rshift32(n,15)),0x846ca68b)
        return bxor32(n,rshift32(n,16))
    end
    local function rnd(n) return rshift32(mix32(n),8)/16777216 end
    local function smooth(x)
        x=math_min(1,math_max(0,x))
        return x*x*(3-2*x)
    end
    local function keyColor(rgb,size)
        local r,g,b=B.srgb_to_linear(B.hex_to_rgb(rgb))
        return {r,g,b,size}
    end
    local function flatPoint(f,id,seed,first,mid,last)
        local key=mix32(bxor32(id,seed))
        local life=f.life_sec*math_max(.05,1-f.jitter_life*rnd(key+4))
        local batch=math_floor(id/f.batch)*f.batch
        local age
        if f.rate>0 then
            local cycle=f.count/f.rate
            age=f.time-batch/f.rate
            if age<0 then return end
            age=age%cycle
            life=math_min(life,cycle)
        else
            age=f.time-f.stagger*batch/f.count
        end
        if age<0 or age>=life then return end
        local u=age/life
        local alpha=f.opacity*(1-f.jitter_alpha*rnd(key+5))
        if f.fade_in>0 then alpha=alpha*smooth(u/f.fade_in) end
        if f.fade_out>0 then alpha=alpha*(1-smooth((u-1+f.fade_out)/f.fade_out)) end
        if alpha<=0 then return end
        if f.life_curve>=2 then
            if u<.5 then last=mid; u=u*2 else first=mid; u=u*2-1 end
        end
        if f.life_curve%2==1 then u=smooth(u) end
        local a=f.direction+f.spread*(rnd(key+3)-.5)
        local v=f.speed*(1+f.jitter_speed*(2*rnd(key+6)-1))
        local dt=age*f.drag
        local h=dt<.01 and age*(1-dt*(.5-dt/6)) or (1-math_exp(-dt))/f.drag
        local g=dt<.01 and age*age*(.5-dt*(1/6-dt/24)) or (age-h)/f.drag
        local travel=v*h+f.accel*g
        local x=math_cos(a)*travel+f.wind*(1+f.jitter_wind*(2*rnd(key)-1))*g
        local y=math_sin(a)*travel+f.gravity*(1+f.jitter_gravity*(2*rnd(key+1)-1))*g
        if f.turbulence>0 then
            local qx,qy=.035*f.seed,-.021*f.seed
            x=x+f.turbulence*(math_sin(qx+1.8*f.frequency*age)-math_sin(qx))
            y=y+f.turbulence*(math_sin(qy-1.4*f.frequency*age)-math_sin(qy))
        end
        local s,c=math_sin(f.vortex*age),math_cos(f.vortex*age)
        local decay=math_exp(-f.attraction*age)
        x,y=f.target_x+(f.origin_x+c*x-s*y-f.target_x)*decay,
            f.target_y+(f.origin_y+s*x+c*y-f.target_y)*decay
        local d=.5*f.size*((1-u)*first[4]+u*last[4])*(1+f.jitter_size*(2*rnd(key+7)-1))
        return {x=x,y=y,d=d,a=alpha,
            r=f.hdr_intensity*((1-u)*first[1]+u*last[1]),
            g=f.hdr_intensity*((1-u)*first[2]+u*last[2]),
            b=f.hdr_intensity*((1-u)*first[3]+u*last[3])}
    end

    -- Same unit ellipse and primitive distance as pt_field.hlsl. Evaluate
    -- once per line/facet, not per vertex, so thin crossing edges fade too.
    local function segment_radius2(x,y,u,v)
        local dx,dy=u-x,v-y
        local t=math_max(0,math_min(1,-(x*dx+y*dy)/math_max(1e-20,dx*dx+dy*dy)))
        x,y=x+t*dx,y+t*dy
        return x*x+y*y
    end
    function B.particle_graph_clearance(f,a,b,c)
        local sx,sy=2/f.net_w,2/f.net_h
        local x,y=(a.x-f.net_x)*sx,(a.y-f.net_y)*sy
        local u,v=(b.x-f.net_x)*sx,(b.y-f.net_y)*sy
        local d=segment_radius2(x,y,u,v)
        if c then
            local p,q=(c.x-f.net_x)*sx,(c.y-f.net_y)*sy
            local ab,bc,ca=x*v-y*u,u*q-v*p,p*y-q*x
            if (ab>0 and bc>0 and ca>0) or (ab<0 and bc<0 and ca<0) then d=0
            else d=math_min(d,segment_radius2(u,v,p,q),segment_radius2(p,q,x,y)) end
        end
        return 1-f.net_guard*(1-smooth((math_sqrt(d)-.6)/.4))
    end

    local function distance(a,b)
        local dx,dy=b.x-a.x,b.y-a.y
        return math_sqrt(dx*dx+dy*dy)
    end
    local function network(batch,cells,nx,ny,f)
        local function connect(a,b,c)
            if not b then return end
            local len=distance(a,b)
            if len<.01 then return end
            if c then len=math_max(len,distance(a,c),distance(b,c)) end
            if len>=f.reach then return end
            -- Match the GPU graph even when a different point wins the cell.
            local support=math_min(a.support,b.support,c and c.support or 1)
            local fade=support*smooth((1-len/f.reach)/(f.net_feather or .45))
            if (f.net_guard or 0)>0 then fade=fade*B.particle_graph_clearance(f,a,b,c) end
            if fade<=0 then return end
            if c then
                local area=(b.x-a.x)*(c.y-a.y)-(b.y-a.y)*(c.x-a.x)
                if math_abs(area)<.1 then return end
                if area<0 then b,c=c,b end
                local al=f.face_opacity*fade*math_min(a.a,b.a,c.a)
                local spec=f.specular*.12
                batch.triangle(a.x,a.y,b.x,b.y,c.x,c.y,(a.r+b.r+c.r)/3+spec,
                    (a.g+b.g+c.g)/3+spec,(a.b+b.b+c.b)/3+spec,al)
            elseif f.edge_opacity>0 then
                local w=.5*f.edge_width/len
                local x,y=(a.y-b.y)*w,(b.x-a.x)*w
                batch.flat_quad(a.x-x,a.y-y,b.x-x,b.y-y,b.x+x,b.y+y,a.x+x,a.y+y,
                    (a.r+b.r)*.5,(a.g+b.g)*.5,(a.b+b.b)*.5,f.edge_opacity*fade*math_min(a.a,b.a))
            end
        end
        for pass=1,2 do
            if (pass==1 and f.face_opacity>0) or (pass==2 and f.edge_opacity>0) then
                for k=0,nx*ny-1 do
                    local a=cells[k]
                    if a then
                        local b=k%nx~=nx-1 and cells[k+1]
                        local c=cells[k+nx]
                        local d=k%nx~=nx-1 and cells[k+nx+1]
                        if pass==1 then
                            if d and b then connect(a,b,d) end
                            if d and c then connect(a,d,c) end
                        else
                            connect(a,b); connect(a,c); connect(a,d)
                        end
                    end
                end
            end
        end
    end

    -- A dispatch receipt only confirms execution. For an ordinary opaque-dot
    -- emitter check a few predicted centres once, using the host's pixel cache.
    -- Keep high-count, off-screen and intentionally invisible fields GPU-only.
    local emitter_routes,route_count={},0
    function B.render.emitter_route(o,f,w,h)
        if not o.getpixel or not o.pixeloption or not o.copybuffer or f.clear_bg~=1 or
            f.count>2048 or f.rate<=0 or f.points~=1 or f.source~=1 or f.sprite~=0 or
            f.opacity<.1 or f.depth~=0 or f.lens_blur~=0 or f.occlusion~=0 or
            f.reflection~=0 or f.collision_steps~=0 then return end
        local last=emitter_routes[f.sim_id]
        if last and last.w==w and last.h==h and last.seed==f.seed and last.count==f.count then
            return last
        end
        local first,mid,final=keyColor(f.col_a,1),keyColor(f.col_mid,f.middle_size),keyColor(f.col_b,f.end_size)
        local seed=mix32(f.seed)
        local samples={}
        for id=0,f.count-1,math_max(1,math_floor(f.count/48)) do
            local p=flatPoint(f,id,seed,first,mid,final)
            if p and p.d>=1.5 and p.a>.08 and math_max(p.r,p.g,p.b)*p.a>.01
               and math_abs(p.x)<w*.5-1 and math_abs(p.y)<h*.5-1 then
                samples[#samples+1]={math_floor(p.x+w*.5),math_floor(p.y+h*.5)}
                if #samples>=8 then break end
            end
        end
        if #samples<3 then return end
        local clean="cache:aul2_emitter_input"
        if o.copybuffer(clean,"object")==false then return end
        local function visible()
            o.pixeloption("get","object")
            for _,xy in ipairs(samples) do
                local r,g,b,a=o.getpixel(xy[1],xy[2],"rgb")
                if not a or (a>0 and (r>0 or g>0 or b>0)) then return true end
            end
            return false
        end
        local route={w=w,h=h,seed=f.seed,count=f.count}
        local function accept(path)
            local ok,drawn=pcall(visible)
            if ok and not drawn then
                o.copybuffer("object",clean)
                B.last_dispatch_error={module="ParticleFX",status="empty_"..path}
                return false
            end
            if route_count>=64 then emitter_routes,route_count={},0 end
            if not emitter_routes[f.sim_id] then route_count=route_count+1 end
            route.use_host=path=="batch"
            emitter_routes[f.sim_id]=route
            return true
        end
        return route,accept
    end

    function B.render.flat_particles(o,f,w,h)
        o = B.bind(o)
        if f.count>2048 or f.source~=1 or f.sprite~=0 or f.depth~=0 or f.lens_blur~=0 or
           f.occlusion~=0 or f.collision_steps~=0 or f.reflection~=0 or
           not (o.drawpoly and o.setoption and o.copybuffer) then return false end
        local first,mid,last=keyColor(f.col_a,1),keyColor(f.col_mid,f.middle_size),keyColor(f.col_b,f.end_size)
        local nx=f.cells
        local ny=f.rows>0 and f.rows or math_min(128,math_max(2,math_floor(nx*h/w+.5)))
        local seed=mix32(f.seed)
        local points,cells={},{}
        local graph=f.edge_opacity>0 or f.face_opacity>0
        for id=0,f.count-1 do
            local p=flatPoint(f,id,seed,first,mid,last)
            if p then
                if f.points~=0 and p.d>0 and math_abs(p.x)<w*.5+p.d and math_abs(p.y)<h*.5+p.d then
                    points[#points+1]=p
                end
                if graph then
                    local x,y=(p.x/w+.5)*nx,(p.y/h+.5)*ny
                    if x>=0 and x<nx and y>=0 and y<ny then
                        local k=math_floor(y)*nx+math_floor(x)
                        x,y=x%1-.5,y%1-.5
                        p.rank=math_floor(8188*(x*x+y*y)+.5)
                        p.border=1-smooth((math_max(math_abs(x),math_abs(y))-.36)/.14)
                        local best=cells[k]
                        if not best or best.rank>p.rank then
                            p.runner=best and best.rank
                            cells[k]=p
                        elseif not best.runner or p.rank<best.runner then
                            best.runner=p.rank
                        end
                    end
                end
            end
        end
        local batch=B.render.color_batch()
        if graph then
            for _,p in pairs(cells) do
                local gap=p.runner and p.runner-p.rank
                p.support=p.border*(gap and smooth(gap/math_min(96,math_max(1,.12*p.rank))) or 1)
            end
            network(batch,cells,nx,ny,f)
        end
        if #points==0 and batch.pending()==0 then return false end
        local target=o.getoption and o.getoption("drawtarget") or "framebuffer"
        if target=="tempbuffer" then return false end
        local blend=o.getoption and o.getoption("blend") or "none"
        local cull=o.getoption and o.getoption("culling")
        local state=o.getoption and o.getoption("draw_state")
        local ok,done=pcall(function()
            if o.setoption("drawtarget","tempbuffer",w,h)==false then return false end
            if type(cull)=="number" then o.setoption("culling",0) end
            o.setoption("blend","none")
            if f.clear_bg==0 and o.draw()==false then return false end
            if f.blend_mode==0 then o.setoption("blend","rgba_add") end
            for _,p in ipairs(points) do
                if batch.pending()>=12000 and not batch.flush(o) then return false end
                batch.disc(p)
            end
            if not batch.flush(o) then return false end
            return o.copybuffer("object","tempbuffer")~=false
        end)
        o.setoption("blend",blend)
        if type(cull)=="number" then o.setoption("culling",cull) end
        o.setoption("drawtarget",target)
        if type(state)=="boolean" then o.setoption("draw_state",state) end
        if not ok then B.last_dispatch_error={module="ParticleFX",status="host_geometry",detail=done} end
        if ok and done then batch.draw(o,false) end -- return the drained batch to the pool
        return ok and done
    end
end

function B.particle_integrate_pass2(ctx)
    local alive = ctx.alive
    local n_alive = ctx.n_alive
    local max_steps = ctx.max_steps
    local t_now = ctx.t_now
    local C = ctx.C
    local sd = ctx.sd
    local curl_batch_fn = ctx.curl_batch_fn
    local has_curl = ctx.has_curl
    local fast_curl3 = ctx.fast_curl3
    local sample_fluid_field = ctx.sample_fluid_field
    local motion = ctx.motion
    local scatter_times = ctx.scatter_times
    local scatter = ctx.scatter
    local movement = ctx.movement
    local refine = ctx.refine
    local sample_animation = ctx.sample_animation
    local gravity = ctx.gravity
    local launch = ctx.launch
    local accel_v = ctx.accel_v
    local am = ctx.am
    local cm = ctx.cm
    local dyn_col = ctx.dyn_col
    local push_line_quad = ctx.push_line_quad
    local line_verts = ctx.line_verts
    local lvn = ctx.lvn

    -- Pass 2: Lockstep integration with single batched AVX2 curl_noise_3d_batch per substep (zero per-particle pcall)
    local z_off = t_now * 24.0
    local bx, by, bz, bmap = {}, {}, {}, {}
    for s = 1, max_steps do
        local cvx, cvy, cvz = nil, nil, nil
        if curl_batch_fn then
            local bn = 0
            for ai = 1, n_alive do
                local p = alive[ai]
                if s <= p.steps and not p.killed and not p.stopped then
                    bn = bn + 1
                    bx[bn] = p.px; by[bn] = p.py; bz[bn] = p.pz + z_off
                    bmap[ai] = bn
                else
                    bmap[ai] = 0
                end
            end
            for k = bn + 1, #bx do bx[k] = nil; by[k] = nil; bz[k] = nil end
            if bn > 0 then
                local ok_cb, ox, oy, oz = pcall(curl_batch_fn, bx, by, bz, sd, C.curl_freq, 1.0)
                if ok_cb and raw_type(ox) == "table" and raw_type(oy) == "table" and raw_type(oz) == "table" then
                    cvx, cvy, cvz = ox, oy, oz
                else
                    curl_batch_fn = nil
                end
            end
        end

        for ai = 1, n_alive do
            local p = alive[ai]
            if s <= p.steps and not p.killed then
                local end_t = s * p.sub_dt
                local cur_t = (s - 1) * p.sub_dt
                local dispersion = motion and motion.scatter
                if dispersion and not p.scatter_at then scatter_times(motion, p) end
                local px, py, pz = p.px, p.py, p.pz
                local vx, vy, vz = p.vx, p.vy, p.vz
                -- End each integration segment on the exact timer boundary.
                -- Scatter/stop affect the remaining time, never the prefix.
                repeat
                    local prev_t = cur_t
                    cur_t = end_t
                    if dispersion then
                        if dispersion[8] ~= 1 and p.scatter_at > prev_t and p.scatter_at < cur_t then cur_t = p.scatter_at end
                        if p.stop_at > prev_t and p.stop_at < cur_t then cur_t = p.stop_at end
                    end
                    local sub_dt = dispersion and cur_t - prev_t or p.sub_dt
                    if p.stopped then break end
                    local ax = (gravity and gravity[1] or 0) + C.wind_x * p.w_mul - C.drag * vx
                    local ay = C.grav_y * p.g_mul + C.wind_y * p.w_mul - C.drag * vy
                    local az = C.wind_z * p.w_mul - C.drag * vz
                    if launch then az = az + launch[3] * p.g_mul end
                    if p.gx then ax, ay, az = ax + p.gx, ay + p.gy, az + p.gz end
                    local accel = p.accel or accel_v
                    if accel ~= 0.0 then
                        local vl = math_sqrt(vx * vx + vy * vy + vz * vz)
                        if vl > 1e-4 then
                            local inv_vl = accel / vl
                            ax = ax + vx * inv_vl
                            ay = ay + vy * inv_vl
                            az = az + vz * inv_vl
                        end
                    end
                    if has_curl then
                        local cx, cy, cz
                        local bi = cvx and bmap[ai] or 0
                        if bi > 0 then
                            cx, cy, cz = cvx[bi] or 0.0, cvy[bi] or 0.0, cvz[bi] or 0.0
                        else
                            cx, cy, cz = fast_curl3(px, py, pz + z_off, sd, C.curl_freq)
                        end
                        ax, ay, az = ax + cx * C.curl_str, ay + cy * C.curl_str, az + cz * C.curl_str
                    end
                    if math_abs(C.swirl_str) > 0.1 then
                        local inv_r = 1.0 / math_sqrt(px * px + py * py + 400.0)
                        ax = ax - py * inv_r * C.swirl_str
                        ay = ay + px * inv_r * C.swirl_str
                    end
                    if C.fluid_slot and C.fluid_slot > 0 then
                        local ffx, ffy, ffz = sample_fluid_field(C.fluid_record, C.fluid_slot, px, py, pz, cur_t, C.scr_w, C.scr_h)
                        local fg = C.fluid_gain or 1.0
                        ax, ay, az = ax + ffx * fg, ay + ffy * fg, az + ffz * fg
                    end
                    if am and (math_abs(am.str) > 0.1 or am.kill_arr or am.stop_arr) then
                        local tx_a, ty_a, tz_a = am.x, am.y, am.z
                        if am.wps and #am.wps > 1 then
                            local nw = #am.wps
                            if am.tour == 1 then
                                local bd2 = 1e30
                                for wi = 1, nw do
                                    local wp = am.wps[wi]
                                    local ddx, ddy, ddz = wp[1] - px, wp[2] - py, wp[3] - pz
                                    local dd2 = ddx * ddx + ddy * ddy + ddz * ddz
                                    if dd2 < bd2 then bd2 = dd2; tx_a, ty_a, tz_a = wp[1], wp[2], wp[3] end
                                end
                            elseif am.tour == 2 then
                                local wp = am.wps[((p.i - 1) % nw) + 1]
                                tx_a, ty_a, tz_a = wp[1], wp[2], wp[3]
                            elseif am.tour == 3 then
                                local wp = am.wps[math_min(nw, math_floor(saturate(cur_t / p.p_life) * nw) + 1)]
                                tx_a, ty_a, tz_a = wp[1], wp[2], wp[3]
                            end
                        end
                        local dx, dy, dz = tx_a - px, ty_a - py, tz_a - pz
                        local d2_raw = dx * dx + dy * dy + dz * dz
                        local cap = am.cap_rad or 28.0
                        if d2_raw <= cap * cap then
                            if am.kill_arr then p.killed = true end
                            if not p.killed and am.stop_arr then p.stopped = true; vx, vy, vz = 0.0, 0.0, 0.0 end
                        end
                        if not p.killed and not p.stopped and math_abs(am.str) > 0.1 then
                            local d2 = d2_raw + 1600.0
                            local d = math_sqrt(d2)
                            if d <= am.radius * 3.0 then
                                local f = am.str * 160.0 * saturate(1.0 - d / (am.radius * 3.0)) / d2
                                ax = ax + (dx / d) * f * 120.0
                                ay = ay + (dy / d) * f * 120.0
                                az = az + (dz / d) * f * 120.0
                            end
                        end
                    end
                    if not p.killed and not p.stopped then
                        local portion = p.sub_dt > 0 and sub_dt / p.sub_dt or 1
                        local force_dt = sub_dt + p.idle / p.steps * portion
                        vx, vy, vz = vx + ax * force_dt, vy + ay * force_dt, vz + az * force_dt
                        px, py, pz = px + vx * sub_dt, py + vy * sub_dt, pz + vz * sub_dt
                    end
                    if not p.killed and cm then
                        local overlay = refine and sample_animation(p, cur_t)
                        if overlay then px, py, pz = px + overlay.x, py + overlay.y, pz + overlay.z end
                        local hit_now = false
                        local damp_t, irr = 1.0 - cm.fric * 0.45, cm.irreg or 0.0
                        if cm.floor_on and py > cm.floor_y then
                            py = cm.floor_y
                            if vy > 0.0 then
                                vy = -vy * cm.rest
                                vx = vx * damp_t + (p.u1 - 0.5) * irr * math_abs(vy)
                                vz = vz * damp_t + (p.u2 - 0.5) * irr * math_abs(vy)
                                hit_now = true
                            end
                        end
                        if cm.wall_on or cm.box6_on then
                            local hx = cm.wall_x * 0.5
                            if px < -hx then
                                px = -hx
                                if vx < 0.0 then
                                    vx = -vx * cm.rest
                                    vy = vy * damp_t + (p.u1 - 0.5) * irr * math_abs(vx)
                                    vz = vz * damp_t + (p.u2 - 0.5) * irr * math_abs(vx)
                                    hit_now = true
                                end
                            end
                            if px > hx then
                                px = hx
                                if vx > 0.0 then
                                    vx = -vx * cm.rest
                                    vy = vy * damp_t + (p.u1 - 0.5) * irr * math_abs(vx)
                                    vz = vz * damp_t + (p.u2 - 0.5) * irr * math_abs(vx)
                                    hit_now = true
                                end
                            end
                        end
                        if cm.box6_on then
                            local hy, hz = (cm.box_y or 520.0) * 0.5, (cm.box_z or 520.0) * 0.5
                            if py < -hy then
                                py = -hy
                                if vy < 0.0 then
                                    vy = -vy * cm.rest
                                    vx = vx * damp_t + (p.u1 - 0.5) * irr * math_abs(vy)
                                    vz = vz * damp_t + (p.u2 - 0.5) * irr * math_abs(vy)
                                    hit_now = true
                                end
                            end
                            if py > hy then
                                py = hy
                                if vy > 0.0 then
                                    vy = -vy * cm.rest
                                    vx = vx * damp_t + (p.u1 - 0.5) * irr * math_abs(vy)
                                    vz = vz * damp_t + (p.u2 - 0.5) * irr * math_abs(vy)
                                    hit_now = true
                                end
                            end
                            if pz < -hz then
                                pz = -hz
                                if vz < 0.0 then
                                    vz = -vz * cm.rest
                                    vx = vx * damp_t + (p.u1 - 0.5) * irr * math_abs(vz)
                                    vy = vy * damp_t + (p.u2 - 0.5) * irr * math_abs(vz)
                                    hit_now = true
                                end
                            end
                            if pz > hz then
                                pz = hz
                                if vz > 0.0 then
                                    vz = -vz * cm.rest
                                    vx = vx * damp_t + (p.u1 - 0.5) * irr * math_abs(vz)
                                    vy = vy * damp_t + (p.u2 - 0.5) * irr * math_abs(vz)
                                    hit_now = true
                                end
                            end
                        end
                        if cm.sph_on then
                            local d2, sr, stype = px * px + py * py + pz * pz, cm.sph_r, cm.sph_type or 0
                            local hemi_ok = (stype < 2) or (stype == 2 and py <= 0.0) or (stype == 3 and py >= 0.0)
                            if stype == 1 then
                                if d2 > sr * sr and d2 > 1e-4 then
                                    local d = math_sqrt(d2)
                                    local nx, ny, nz = -px / d, -py / d, -pz / d
                                    px, py, pz = -nx * sr, -ny * sr, -nz * sr
                                    local vn_dot = vx * nx + vy * ny + vz * nz
                                    if vn_dot < 0.0 then
                                        local imp = -(1.0 + cm.rest) * vn_dot
                                        local tvx, tvy, tvz = (vx - vn_dot * nx) * damp_t, (vy - vn_dot * ny) * damp_t, (vz - vn_dot * nz) * damp_t
                                        local jx, jy, jz = (p.u1 - 0.5) * irr * imp, (p.u2 - 0.5) * irr * imp, (p.u3 - 0.5) * irr * imp
                                        local jdot = jx * nx + jy * ny + jz * nz
                                        vx = tvx + (vn_dot + imp) * nx + (jx - jdot * nx)
                                        vy = tvy + (vn_dot + imp) * ny + (jy - jdot * ny)
                                        vz = tvz + (vn_dot + imp) * nz + (jz - jdot * nz)
                                        hit_now = true
                                    end
                                end
                            elseif hemi_ok and d2 < sr * sr and d2 > 1e-4 then
                                local d = math_sqrt(d2)
                                local nx, ny, nz = px / d, py / d, pz / d
                                px, py, pz = nx * sr, ny * sr, nz * sr
                                local vn_dot = vx * nx + vy * ny + vz * nz
                                if vn_dot < 0.0 then
                                    local imp = -(1.0 + cm.rest) * vn_dot
                                    local tvx, tvy, tvz = (vx - vn_dot * nx) * damp_t, (vy - vn_dot * ny) * damp_t, (vz - vn_dot * nz) * damp_t
                                    local jx, jy, jz = (p.u1 - 0.5) * irr * imp, (p.u2 - 0.5) * irr * imp, (p.u3 - 0.5) * irr * imp
                                    local jdot = jx * nx + jy * ny + jz * nz
                                    vx = tvx + (vn_dot + imp) * nx + (jx - jdot * nx)
                                    vy = tvy + (vn_dot + imp) * ny + (jy - jdot * ny)
                                    vz = tvz + (vn_dot + imp) * nz + (jz - jdot * nz)
                                    hit_now = true
                                end
                            end
                        end
                        if dyn_col then
                            local rdx, rdy, rdz = px - dyn_col.x, py - dyn_col.y, pz - dyn_col.z
                            local d2c = rdx * rdx + rdy * rdy + rdz * rdz
                            local sr = dyn_col.r
                            if d2c < sr * sr and d2c > 1e-4 then
                                local dc = math_sqrt(d2c)
                                local nx, ny, nz = rdx / dc, rdy / dc, rdz / dc
                                px, py, pz = dyn_col.x + nx * sr, dyn_col.y + ny * sr, dyn_col.z + nz * sr
                                local vn_dot = vx * nx + vy * ny + vz * nz
                                if vn_dot < 0.0 then
                                    local imp = -(1.0 + cm.rest) * vn_dot
                                    local tvx, tvy, tvz = (vx - vn_dot * nx) * damp_t, (vy - vn_dot * ny) * damp_t, (vz - vn_dot * nz) * damp_t
                                    vx = tvx + (vn_dot + imp) * nx
                                    vy = tvy + (vn_dot + imp) * ny
                                    vz = tvz + (vn_dot + imp) * nz
                                    hit_now = true
                                end
                            end
                        end
                        if overlay then px, py, pz = px - overlay.x, py - overlay.y, pz - overlay.z end
                        if hit_now and not p.bounced then
                            p.bounced = true
                            p.b_px, p.b_py, p.b_pz, p.b_age = px, py, pz, cur_t
                        end
                    end
                    if dispersion and not p.killed and not p.stopped then
                        vx, vy, vz = scatter(dispersion, p, vx, vy, vz, cur_t)
                    end
                until cur_t >= end_t or p.killed
                p.px, p.py, p.pz, p.vx, p.vy, p.vz = px, py, pz, vx, vy, vz
                if not p.killed then
                    if p.split_t >= 0.0 and not p.split_captured and cur_t >= p.split_t then
                        p.split_captured = true
                        p.split_px, p.split_py, p.split_pz = px, py, pz
                    end
                    if p.hist and s > p.rec_start and
                        (not motion or not motion.scatter or motion.scatter[9] ~= 1 or p.dispersed) then
                        p.hn = p.hn + 1
                        if motion then p.hist[p.hn] = { movement(motion, p, px, py, pz, cur_t) }
                        else p.hist[p.hn] = { px, py, pz } end
                        if refine then
                            local q = sample_animation(p, cur_t)
                            if q then
                                local h = p.hist[p.hn]
                                h[1], h[2], h[3], h[4], h[5] = h[1] + q.x, h[2] + q.y, h[3] + q.z, q.sc, q.a
                            end
                        end
                    end
                end
            end
        end
    end

    -- Collider wireframe preview guide (co_guide)
    if cm and cm.guide_on then
        local gw = 1.5
        if cm.floor_on then
            local fx = math_max(C.scr_w * 0.45, cm.wall_x * 0.5)
            lvn = push_line_quad(line_verts, lvn, -fx, cm.floor_y, 0.0, fx, cm.floor_y, 0.0, gw, 0.22, 0.78, 0.98, 0.65)
        end
        if cm.wall_on or cm.box6_on then
            local hx = cm.wall_x * 0.5
            local hy = cm.box6_on and ((cm.box_y or 520.0) * 0.5) or (C.scr_h * 0.45)
            lvn = push_line_quad(line_verts, lvn, -hx, -hy, 0.0, -hx, hy, 0.0, gw, 0.22, 0.78, 0.98, 0.55)
            lvn = push_line_quad(line_verts, lvn,  hx, -hy, 0.0,  hx, hy, 0.0, gw, 0.22, 0.78, 0.98, 0.55)
            if cm.box6_on then
                lvn = push_line_quad(line_verts, lvn, -hx, -hy, 0.0, hx, -hy, 0.0, gw, 0.22, 0.78, 0.98, 0.55)
                lvn = push_line_quad(line_verts, lvn, -hx,  hy, 0.0, hx,  hy, 0.0, gw, 0.22, 0.78, 0.98, 0.55)
            end
        end
        if cm.sph_on then
            local sr = cm.sph_r
            local segs = 24
            for k = 0, segs - 1 do
                local a0, a1 = (k / segs) * TWO_PI, ((k + 1) / segs) * TWO_PI
                lvn = push_line_quad(line_verts, lvn, math_cos(a0) * sr, math_sin(a0) * sr, 0.0,
                    math_cos(a1) * sr, math_sin(a1) * sr, 0.0, gw, 0.98, 0.72, 0.15, 0.6)
            end
        end
        if dyn_col then
            local sr, segs = dyn_col.r, 20
            for k = 0, segs - 1 do
                local a0, a1 = (k / segs) * TWO_PI, ((k + 1) / segs) * TWO_PI
                lvn = push_line_quad(line_verts, lvn,
                    dyn_col.x + math_cos(a0) * sr, dyn_col.y + math_sin(a0) * sr, dyn_col.z,
                    dyn_col.x + math_cos(a1) * sr, dyn_col.y + math_sin(a1) * sr, dyn_col.z,
                    gw, 0.96, 0.28, 0.48, 0.7)
            end
        end
    end
    return lvn
end

end

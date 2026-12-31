-- Aul2Box Lazy Submodule: particle_rt (Particles, GetColor, Motion/Text FX, Mesh/Audio Helpers)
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

-- Tile boundaries are shared in source pixels. Each local rotation is about
-- the tile centre, so neither rotation nor scale changes its motion path.
function B.draw_split_tiles(o, w, h, count, transform, rows)
    o = B.bind(o)
    local size = math.max(1, math.ceil(math_max(w, h) / math_min(count, 64)))
    local nx, ny = math.ceil(w / size), math.ceil(h / size)
    if rows then
        nx, ny = math_min(w, count), math_min(h, rows)
    end
    local packed
    if nx*ny >= 8 and nx <= 64 and ny <= 64 and raw_type(o.effect) == "function" then
        local gfx = B.render.module(o,"gfx")
        if gfx and raw_type(gfx.prepare_quads) == "function" then
            packed = {}
            local n = 0
            for j = 0, ny-1 do
                for i = 0, nx-1 do
                    local x,y,z,k,rx,ry,rz,a,aspect = transform(i,j,nx,ny)
                    packed[n+1], packed[n+2], packed[n+3], packed[n+4] = x,y,z,k
                    packed[n+5], packed[n+6], packed[n+7] = rx,ry,rz
                    packed[n+8], packed[n+9] = a,aspect or 0
                    n = n+9
                end
            end
            if B.render.quads(o,0,packed,w,h,nx,ny,rows and 0 or size) then return end
            -- A rejected native draw must not evaluate a stateful transform twice.
            transform = function(i,j)
                local offset = (j*nx+i)*9
                return (table.unpack or unpack)(packed,offset+1,offset+9)
            end
        end
    end
    local batch, drawn = {}, false
    local function flush()
        if #batch == 0 then return end
        o.drawpoly(batch, 4, 1.0)
        batch, drawn = {}, true
    end
    for j = 0, ny - 1 do
        local t, b = j * size, math_min(h, (j + 1) * size)
        if rows then t, b = math_floor(j*h/ny), math_floor((j+1)*h/ny) end
        local v0, v1 = t / h, b / h
        local l = 0
        for i = 0, nx - 1 do
            local r = rows and math_floor((i+1)*w/nx) or math_min(w, (i+1)*size)
            local dx, dy, dz, zoom, rx, ry, rz, alpha, aspect = transform(i, j, nx, ny)
            if alpha > 1e-5 and zoom > 1e-5 then
                local cx, cy = (l + r - w) * 0.5 + dx, (t + b - h) * 0.5 + dy
                local a, b2, c = rx * DEG2RAD, ry * DEG2RAD, rz * DEG2RAD
                local sx, sy, sz = math_sin(a), math_sin(b2), math_sin(c)
                local ax, ay, az = math_cos(a), math_cos(b2), math_cos(c)
                local hw, hh = (r - l) * 0.5 * zoom, (b - t) * 0.5 * zoom
                if aspect and aspect ~= 0 then
                    if aspect > 0 then hw = hw * (1 - aspect) else hh = hh * (1 + aspect) end
                end
                local xx, xy, xz = hw * ay * az, hw * ay * sz, -hw * sy
                local yx, yy, yz = hh * (sx * sy * az - ax * sz), hh * (sx * sy * sz + ax * az), hh * sx * ay
                local u0, u1 = l / w, r / w
                if alpha < 1.0 then flush() end
                local n = #batch
                batch[n+1] = {cx-xx-yx, cy-xy-yy, dz-xz-yz, u0,v0}
                batch[n+2] = {cx+xx-yx, cy+xy-yy, dz+xz-yz, u1,v0}
                batch[n+3] = {cx+xx+yx, cy+xy+yy, dz+xz+yz, u1,v1}
                batch[n+4] = {cx-xx+yx, cy-xy+yy, dz-xz+yz, u0,v1}
                if alpha < 1.0 then
                    o.drawpoly(batch, 4, alpha)
                    batch, drawn = {}, true
                elseif #batch >= 1024 then flush() end
            end
            l = r
        end
    end
    flush()
    if not drawn then o.alpha = 0.0 end
end

-- GA timing is indexed by the affected layer. A control may itself be
-- inside another group, so prefer the layer that owns this effect.
local ga_plan
function B.ga_member(o, mode, first, count)
    local layer = o.layer or 1
    local idx, n = o.index or 0, math.max(1, o.num or 1)
    if mode == 2 then
        local i = layer - math.floor(first or 1)
        if i < 0 or (count and i >= count) then return idx,n,false end
        return i,math.max(1,math.floor(count or i+1)),true
    end
    local parent = o.effect_layer
    if type(parent) ~= "number" or parent < 1 or parent >= layer then
        parent = o.getoption and o.getoption("group_info",0)
    end
    if type(parent) ~= "number" or parent < 1 or parent >= layer then return idx,n,false end
    local width = tonumber((o.getvalue(parent,"グループ制御","対象レイヤー数"))) or 0
    local last = width > 0 and parent+math.floor(width)
        or math.max(layer,tonumber((o.getinfo("layer_max"))) or layer)
    if last < layer then return idx,n,false end
    -- Reuse the occupied slots for all children in this render. An empty
    -- track must neither advance timing nor reserve copies that never draw.
    if not ga_plan or ga_plan.parent~=parent or ga_plan.last~=last or
            not ga_plan:matches(o) or not ga_plan[layer] then
        local map=B.bus.stamp_render({parent=parent,last=last,total=0},o)
        for k=parent+1,last do
            if k == layer or o.getvalue("layer"..k) == true then
                map[k]=map.total
                map.total=map.total+1
            end
        end
        ga_plan=map
    end
    return ga_plan[layer],ga_plan.total,true
end

-- GA uses the same formulas for the public group panel and legacy single effects.
function B.ga_motion(host, mode, track0, track1, track2, track3, flag, opts)
    local obj = B.bind(host)
    local check = flag == 1 or flag == true
    local ga_basis = opts.basis or 0
    local ga_i, ga_n, grouped = obj.index or 0, obj.num or 1, false
    if ga_basis > 0 then
        ga_i,ga_n,grouped = B.ga_member(obj,ga_basis,opts.first,mode==7 and opts.count or nil)
    end
    local motion_time = obj.time
    local custom = opts.easing and opts.easing ~= 0
    if custom and (mode < 2 or mode > 5) then
        motion_time = B.motion_time(obj,opts.easing,opts.id,opts.slot,opts.x1,opts.y1,opts.x2,opts.y2)
    end
    local function remaining(t,dur)
        if not custom then return t end
        return B.motion_remaining(obj,t,dur,opts.easing,opts.id,opts.slot,opts.x1,opts.y1,opts.x2,opts.y2)
    end
    if mode == 0 then  -- 振り子
        obj.rz = obj.rz + math.sin((motion_time * track0 + ga_i * track2 * 0.02) * math.pi) * track1
    elseif mode == 1 then  -- 弾む
        local fps = obj.framerate
        local period = math.floor((10.0 / track0) * fps) / fps
        if period <= 1e-9 then return end
        local frac = (motion_time / period + ga_i * track3 * 0.01) % 1
        local u = (frac - 0.5) * 2.0
        local h = (1.0 - u * u) * track1
        local r = track2 * (math.pi / 180.0)
        obj.ox = obj.ox + math.sin(r) * h
        obj.oy = obj.oy - math.cos(r) * h
    elseif mode == 2 then  -- 画面外から登場
        local math_sin = math.sin
        local math_cos = math.cos
        local DEG2RAD = math.pi / 180.0
        local dur = track0
        local t
        if dur == 0 then
            return
        elseif dur < 0 then
            t = (dur - obj.time + obj.totaltime) / dur
        else
            t = (dur - obj.time) / dur
        end
        if t > 0 then
            t = remaining(t,dur)
            local r = track1
            if check then
                r = (r + obj.rand(0, 360, ga_i, 0)) % 360
            end
            local n = track2
            if n ~= n or n == math.huge or n == -math.huge or n < 1 then n = 1 elseif n > 64 then n = 64 end
            n = math.floor(n)
            local sw, sh = obj.screen_w, obj.screen_h
            local diag = math.sqrt(sw * sw + sh * sh)
            local dist = t * diag
            local blur = diag / (math.abs(dur) * 75.0)
            if blur > 100.0 then blur = 100.0 end
            if n < 2 then
                local rad = r * DEG2RAD
                obj.ox = obj.ox + math_sin(rad) * dist
                obj.oy = obj.oy - math_cos(rad) * dist
                if blur >= 1.0 then
                    B.render.effect(obj,"方向ブラー", "角度", r, "範囲", blur)
                end
            else
                obj.effect()
                local ox, oy, oz = obj.ox, obj.oy, obj.oz
                local use_blur = (blur >= 1.0)
                if use_blur then
                    obj.copybuffer("tempbuffer", "object")
                end
                local step_ang = 360.0 / n
                for i = 1, n do
                    if use_blur then obj.load("tempbuffer") end
                    local rad = r * DEG2RAD
                    obj.ox = ox + math_sin(rad) * dist
                    obj.oy = oy - math_cos(rad) * dist
                    obj.oz = oz
                    if use_blur then
                        B.render.effect(obj,"方向ブラー", "角度", r, "範囲", blur)
                    end
                    obj.draw()
                    if check then
                        r = (r + obj.rand(0, 360, ga_i, i)) % 360
                    else
                        r = (r + step_ang) % 360
                    end
                end
            end
        end
    elseif mode == 3 then  -- ランダム方向から登場
        local math_sin = math.sin
        local math_cos = math.cos
        local DEG2RAD = math.pi / 180.0
        local dur = track0
        local t
        if dur == 0 then
            return
        elseif dur < 0 then
            t = (dur - obj.time + obj.totaltime) / dur
        else
            t = (dur - obj.time) / dur
        end
        if t > 0 then
            t = remaining(t,dur)
            if not custom and check then t = t * t end
            local idx = ga_i
            local r = t
            if obj.rand(0, 1, idx, 0) == 0 then r = -r end
            obj.rx = obj.rx + obj.rand(90, 360, idx, 0) * r * track1
            if obj.rand(0, 1, idx, 1) == 0 then r = -r end
            obj.ry = obj.ry + obj.rand(90, 360, idx, 1) * r * track1
            if obj.rand(0, 1, idx, 2) == 0 then r = -r end
            obj.rz = obj.rz + obj.rand(90, 360, obj.index, 2) * r * track1 * 2.0
            local ang = obj.rand(0, 360, idx, 0)
            local sw, sh = obj.screen_w, obj.screen_h
            local l = math.sqrt(sw * sw + sh * sh) * t
            obj.ox = obj.ox + math_sin(ang) * l
            obj.oy = obj.oy - math_cos(ang) * l
            obj.zoom = obj.zoom * (1.0 + t)
            local lit = math.abs(math_cos((obj.rx - 45.0) * DEG2RAD) * math_cos((obj.ry + 45.0) * DEG2RAD))
            -- Group membership changes the random seed, not the light gain.
            local tr2 = track2
            local bright
            if lit > 0.5 then
                bright = 100.0 + (lit - 0.5) * tr2
                local lit2 = lit * lit
                if lit2 > 0.9 then
                    bright = bright + (lit2 - 0.9) * 10.0 * tr2
                end
            else
                bright = 100.0 - (0.5 - lit) * tr2
            end
            obj.effect("色調補正", "明るさ", bright)
        end
    elseif mode == 4 then  -- ランダム間隔で落ちながら登場
        local dur = track0
        local t, v
        if dur == 0 then
            return
        elseif dur < 0 then
            t = (dur - obj.time + obj.totaltime - obj.rand(0, 100, ga_i, 0) * track1 * 0.01) / dur
            v = track2
        else
            t = (dur - obj.time + obj.rand(0, 100, ga_i, 0) * track1 * 0.01) / dur
            v = -track2
        end
        local overwrite = opts.classic == 1 or opts.classic == true
        if t >= 1.0 and not overwrite then
            obj.alpha = 0
            return
        end
        if t > 0 then
            t = remaining(t,dur)
            if not custom and check then t = t * t end
            obj.alpha = (overwrite and 1.0 or obj.alpha) * math.cos((custom and math.max(0, math.min(1, t)) or t) * (math.pi * 0.5))
            obj.oy = obj.oy + v * t
        end
    elseif mode == 5 then  -- 何処からともなく登場
        local dur = track0
        local t
        if dur == 0 then
            return
        elseif dur < 0 then
            t = (dur - obj.time + obj.totaltime) / dur
        else
            t = (dur - obj.time) / dur
        end
        if t > 0 then
            t = remaining(t,dur)
            local amount = custom and math.max(0, math.min(1, t)) or 1
            local idx = ga_i
            local hx = obj.w * track2 * 0.5
            local hy = obj.h * track2 * 0.5
            obj.ox = obj.ox + obj.rand(-hx, hx, idx + 100) * amount
            obj.oy = obj.oy + obj.rand(-hy, hy, idx + 200) * amount
            local target = obj.rand(0, 100, idx + 300) * 0.01
            obj.alpha = custom and (obj.alpha + (target - obj.alpha) * amount) or target
            local asp = (0.5 + obj.rand(0, 40, idx + 500) * 0.01) * amount
            local t1_safe = (track1 == track1 and track1 ~= math.huge and track1 ~= -math.huge) and track1 or 1.0
            if t1_safe < 0 then t1_safe = 0 end
            if obj.rand(0, 1, idx + 400) == 0 then
                obj.aspect = -asp
                B.render.effect(obj,"ぼかし", "縦横比", 90, "範囲", math.min(2000, t1_safe * amount * obj.w))
            else
                obj.aspect = asp
                B.render.effect(obj,"ぼかし", "縦横比", -90, "範囲", math.min(2000, t1_safe * amount * obj.h))
            end
            obj.effect("色調補正", "明るさ", 100 + (obj.rand(100, 200, idx + 600) - 100) * amount)
        end
    elseif mode == 6 then  -- 反復移動
        local l = math.sin((motion_time * track0 + ga_i * track3 * 0.2) * (math.pi * 0.1)) * track1
        local r = track2 * (math.pi / 180.0)
        obj.ox = obj.ox + math.sin(r) * l
        obj.oy = obj.oy - math.cos(r) * l
    elseif mode == 7 then  -- ランダム配置
        obj.effect()
        local num = track0
        if num ~= num or num == math.huge or num == -math.huge or num < 0 then num = 0 elseif num > 4096 then num = 4096 end
        num = math.floor(num)
        local l = track1 * 0.5
        local r = track2
        local a = track3
        local start, step
        if grouped or obj.getoption("multi_object") then
            start = (grouped and ga_i or obj.index or 0) + 1
            step = grouped and ga_n or math.max(1, math.floor(tonumber(obj.num) or 1))
            if start > num then
                obj.setoption("draw_state", true)
                return
            end
            obj.ox, obj.oy, obj.oz = 0, 0, 0
        else
            if num <= 0 then
                obj.alpha = 0
                obj.setoption("focus_mode", "fixed_size")
                return
            end
            start = 1
            step = 1
        end
        if opts.face == 1 or opts.face == true then
            obj.setoption("billboard", 3)
        end
        local seed = (obj.id or obj.layer or 1) * 173 + 67
        local use_hash = not grouped and B.rand01 ~= nil
        local rand01 = use_hash and B.rand01 or nil
        local tr_scale = motion_time * r * 36.0
        local function rsigned(i, ch)
            if use_hash then return rand01(seed, i, ch) * 2.0 - 1.0 end
            return obj.rand(-10000, 10000, i, ch) * 0.0001
        end
        local function r01(i, ch)
            if grouped then
                local high = ch < 40 and 360 or 3600
                return obj.rand(0, high, i, ch) / high
            end
            if use_hash then return rand01(seed, i, ch) end
            return obj.rand(0, 10000, i, ch) * 0.0001
        end
        if check then
            for i = start, num, step do
                local x = rsigned(i, 10) * l
                local y = rsigned(i, 11) * l
                local z = rsigned(i, 12) * l
                if a > 0 then
                    x = x + rsigned(i, 20) * a
                    y = y + rsigned(i, 21) * a
                    z = z + rsigned(i, 22) * a
                end
                local rx, ry, rz
                if opts.rotate == 1 or opts.rotate == true then
                    rx = r01(i, 30) * 360.0
                    ry = r01(i, 31) * 360.0
                    rz = r01(i, 32) * 360.0
                else
                    rx, ry, rz = 0, 0, 0
                end
                if r > 0 then
                    rx = rx + r01(i, 40) * tr_scale
                    ry = ry + r01(i, 41) * tr_scale
                    rz = rz + r01(i, 42) * tr_scale
                end
                obj.draw(x, y, z, 1, 1, rx, ry, rz)
            end
        else
            for i = start, num, step do
                local x = rsigned(i, 10) * l
                local y = rsigned(i, 11) * l
                if a > 0 then
                    x = x + rsigned(i, 20) * a
                    y = y + rsigned(i, 21) * a
                end
                local rz = (opts.rotate == 1 or opts.rotate == true) and (r01(i, 32) * 360.0) or 0.0
                if r > 0 then
                    rz = rz + r01(i, 42) * tr_scale
                end
                obj.draw(x, y, 0, 1, 1, 0, 0, rz)
            end
        end
        obj.setoption("focus_mode", "fixed_size")
    end
end

do
    -- The classic scripts index a Fisher-Yates permutation generated by
    -- LuaJIT math.random. Advance its four Tausworthe words privately so
    -- seeking, or shuffling one object, never reseeds the rest of the VM.
    local function classic_shuffle(n,seed)
        local hi,lo,order={},{},{}
        local d=seed
        for i=1,4 do
            d=d*math.pi+2.718281828459045
            local m,e=math.frexp(math.abs(d))
            m=m*9007199254740992
            hi[i]=tobit(math_floor(m/4294967296)+(e+1021)*1048576+(d<0 and 2147483648 or 0))
            lo[i]=tobit(m%4294967296)
        end
        local function advance(i,k,q,s)
            local h,l=hi[i],lo[i]
            local a=bxor(h,bor(lshift(h,q),rshift(l,32-q)))
            local shift=k-s
            local x,y=0,0
            if shift>=32 then
                y=rshift(a,shift-32)
            else
                local b=bxor(l,lshift(l,q))
                x,y=rshift(a,shift),bor(lshift(a,32-shift),rshift(b,shift))
            end
            l=band(l,lshift(-1,64-k))
            hi[i]=bxor(x,bor(lshift(h,s),rshift(l,32-s)))
            lo[i]=bxor(y,lshift(l,s))
        end
        local function next_sample()
            advance(1,63,31,18)
            advance(2,58,19,28)
            advance(3,55,24,7)
            advance(4,47,21,8)
            local h=bxor(bxor(hi[1],hi[2]),bxor(hi[3],hi[4]))
            local l=bxor(bxor(lo[1],lo[2]),bxor(lo[3],lo[4]))
            return (band(h,1048575)*4294967296+l%4294967296)/4503599627370496
        end
        for i=1,10 do next_sample() end
        for i=1,n do order[i]=i-1 end
        for i=n,2,-1 do
            local j=1+math_floor(i*next_sample())
            order[i],order[j]=order[j],order[i]
        end
        return order
    end
    local recent={}
    function B.legacy_rank(n,seed,index)
        n=math_floor(clamp(safe_num(n,1),1,4096))
        seed=math_floor(clamp(safe_num(seed,0),-1e9,1e9))
        local slot=n%8
        local p=recent[slot]
        if not p or p.seed~=seed or p.n~=n then
            p=classic_shuffle(n,seed)
            p.seed,p.n=seed,n
            recent[slot]=p
        end
        return p[index+1] or index
    end
end

-- 93 TA-Track. Both paths publish the coordinates for dependent scripts.
-- The private shuffle must not reseed another script's math.random stream.
do
    local function rank(order, i, n, seed)
        if order == 1 then return n-1-i end
        if order == 2 then return math.abs(n-1-2*i) end
        if order == 3 then return n-math.abs(n-1-2*i) end
        if order ~= 4 then return i end
        return B.legacy_rank(n,seed,i)
    end

    local function sequence(u,delay,k,n)
        if u<0 then u,k=-u,n-1-k end
        return saturate(u*(1+delay*(n-1))-delay*k)
    end

    local function curve(o,c,u,id,smooth)
        if c.ease then return c.ease(u) end
        if id>0 then return B.ease(id,u,0,1,1,nil,nil,nil,"original") end
        if id<0 then return B.motion_slot(u,-id,o) or u*u*(3-2*u) end
        return smooth and u*u*(3-2*u) or u
    end

    local function arrange(o,c,i,n,k)
        local p, gap = c.position*.01,c.spacing
        local function phase(start)
            local u=sequence(saturate(p-start),c.delay*.01,k,n)
            return curve(o,c,u,c.curve,true)
        end
        local function mix(a,b,t) return a+(b-a)*t end
        local x,y,z=o.ox,o.oy,o.oz
        local rx,ry,rz=o.rx,o.ry,o.rz
        if p<2 then
            local cols=c.cols>0 and c.cols or math.floor(math.sqrt(n))
            local t=phase(0)
            x=mix(x,(i%cols-(cols-1)*.5)*gap,t)
            y=mix(y,(math.floor(i/cols)-(c.cols>0 and n/cols or cols-1)*.5)*gap,t)
        end
        if p>1 then
            local theta=2*math.pi/n*i*c.rings
            local radius=c.radius+gap*math.floor(i*c.rings/n)
            local tangent=(360/n*i*c.rings+90+rz)%360
            local yy=math.sin(theta)*radius
            local t=phase(1)
            x,y=mix(x,math.cos(theta)*radius,t),mix(y,yy,t)
            if c.turn==1 then o.rz=mix(rz,tangent,t) end
            if p>2 then
                t=phase(2)
                y,z=mix(y,0,t),mix(z,yy,t)
                if c.turn==1 then o.ry=mix(ry,-tangent,t) end
                o.rz=mix(o.rz,rz,t)
            end
        end
        if c.rotate==1 then
            local function spin(a,b,angle)
                local r=math.rad(angle)
                return a*math.cos(r)-b*math.sin(r),a*math.sin(r)+b*math.cos(r)
            end
            x,y=spin(x,y,rz)
            z,x=spin(z,x,ry)
            y,z=spin(y,z,rx)
        end
        o.ox,o.oy,o.oz=x,y,z
    end

    local tracks={}
    local function blur_velocity(o,amount,i,mix)
        local key=B.bus.render_key(o,tostring(o.layer).."_"..tostring(o.effect_id))
        local tr=tracks[key]
        if not tr or tr.n~=o.num or tr.id~=o.id then
            tr={n=o.num,id=o.id}
            tracks[key]=tr
        end
        local x,y=o.x+o.ox,o.y+o.oy
        local prev=tr[i]
        -- V1 measures displacement since the last evaluated sample, even
        -- across a forward seek. Rewind resets it and a redisplay reuses it.
        local rewind=prev and prev.time>o.time and prev
        if not prev or prev.time~=o.time or o.time==o.totaltime then
            local speed,angle=0,0
            if prev and o.time>=prev.time then
                local dx,dy=x-prev.x,y-prev.y
                speed=math.log(1+math.sqrt(dx*dx+dy*dy)/10,10)
                if speed>0 then angle=math.deg(math.atan2(dy,dx))+90 end
            end
            prev={x=x,y=y,time=o.time,speed=speed,angle=angle}
            tr[i]=prev
        end
        -- On the seek itself TA returns the old velocity, then uses the
        -- reset sample for any repaint of that frame and the next step.
        prev=rewind or prev
        if prev.speed>0 then
            -- Shift width and blend strength are independent in TA-Normal.
            local src="cache:aul2_ta_velocity"
            local blend=mix and prev.speed<1 and o.copybuffer(src,"object")~=false
            o.effect("色ずれ","type",4,"ずれ幅",amount*.75,"角度",prev.angle)
            if blend then
                B.render.pixel(o,mix,"object",{src,"object"},{prev.speed,0,0,0},"copy","clamp")
            end
            B.render.effect(o,"方向ブラー","範囲",amount*prev.speed,"角度",prev.angle)
        end
    end

    local function value(v,j,default)
        if type(v)=="table" then return safe_num(v[j],default) end
        if j==1 then return safe_num(v,default) end
        return default
    end

    local function animate(o,c,i,n,k)
        local p,delay=c.prog*.01,c.delay*.01
        local a,b=math.min(p,0),math.max(p,0)
        local automatic=c.auto==1 and p~=0
        if automatic then
            local dur=math.abs(c.prog*.1)
            a=saturate(o.time/dur)*(p<0 and -1 or 1)
            b=saturate((o.time-o.totaltime+dur)/dur)
        end
        local u=sequence(a,delay,k,n)
        if automatic then u=1-curve(o,c,u,c.curve,true)
        elseif c.curve~=0 or c.ease then u=1-curve(o,c,1-u,c.curve,false) end
        local v=0
        if b>0 then
            local last=rank(c.last,i,n,c.outseed)
            v=1-curve(o,c,sequence(b-1,delay,last,n),c.outcurve,false)
        end
        local amount=1-(1-u)*(1-v)
        local function combine(left,right,j,delta)
            local x=value(left,j,0)
            local d=u*x+v*value(right,j,x)
            if delta and c.scatter~=0 then
                d=d+o.rand(-100,100,c.seed+delta,i+1)*c.scatter*.02*amount
            end
            return d
        end
        o.ox=o.ox+combine(c.from,c.to,1,1)
        o.oy=o.oy+combine(c.from,c.to,2,10)
        o.oz=o.oz+combine(c.from,c.to,3,100)
        o.rx=o.rx+combine(c.spin,c.endspin,1)
        o.ry=o.ry+combine(c.spin,c.endspin,2)
        o.rz=o.rz+combine(c.spin,c.endspin,3)
        local zoom=value(c.scale,1,0)
        o.zoom=o.zoom+.01*(zoom*amount*u+value(c.scale,2,zoom)*v)
        if c.fade==1 then o.alpha=o.alpha*(1-math.abs(amount)) end
        if c.blur>0 and amount>0 then B.render.effect(o,"ぼかし","範囲",c.blur*amount)
        elseif c.blur<0 then blur_velocity(o,-c.blur,i,c.velocity_mix) end
        _G.TA_N=amount
    end

    function B.ta_track(o,c)
        local i,n=o.index or 0,math.max(1,o.num or 1)
        local k=rank(c.order,i,n,c.seed)
        if c.layout then arrange(o,c,i,n,k) else animate(o,c,i,n,k) end
        local pos=_G.POS
        if i==0 or type(pos)~="table" or type(pos.v)~="table" then
            pos={v={}}
            _G.POS=pos
        end
        local j=math.min(i+1,#pos.v+1)
        local x,y,z=o.x+o.ox,o.y+o.oy,o.z+o.oz
        pos.v[j]={x,y,z}
        pos[3*j-2],pos[3*j-1],pos[3*j]=x,y,z
    end
end

-- One pass computes the target glyphs and accumulated transforms in source
-- order. Reuse it across the character callbacks, never across renders.
local last_glyph_plan
local function draw_classic_glyphs(o,c,i,n,tick,remaining)
    o=B.bind(o)
    local plan=last_glyph_plan
    if i==0 or not plan or plan.id~=o.id or plan.layer~=o.layer or plan.effect~=o.effect_id
            or plan.n~=n or plan.tick~=tick or not plan:matches(o) then
        plan=B.bus.stamp_render({id=o.id,layer=o.layer,effect=o.effect_id,n=n,tick=tick},o)
        last_glyph_plan=plan
        local y,zoom,alpha=0,0,1
        for j=0,n-1 do
            local u=remaining(j)
            local source=j
            if u>0 then
                if u>1 then alpha=0 end
                local weight=math.min(1,u)^2
                if c.tx_rn_fade==1 then alpha=alpha*(1-weight) end
                y=y+c.tx_rn_dy*weight
                zoom=zoom+weight*(c.tx_rn_sc-100)*.01
                source=(tick+3*j)%n
            end
            if alpha>0 then
                local list=plan[source] or {}
                list[#list+1]={j*c.tx_spacing,y,zoom,alpha}
                plan[source]=list
            end
        end
    end
    local targets=plan[i]
    if not targets then o.alpha=0; return end
    o.effect()
    local y,zoom,alpha=o.oy,o.zoom,o.alpha
    o.ox=0
    for _,v in ipairs(targets) do
        o.oy,o.zoom,o.alpha=y+v[2],zoom+v[3],alpha*v[4]
        o.draw(v[1],0,0,1,1)
    end
end

function B.text_anim(obj, cfg)
    obj = B.bind(obj)


    local G = B
    if not G then error("Aul2Box_Text: aul2box.lua が見つかりません") end
    local EASE = G.easing

    local math_abs   = math.abs
    local math_atan2 = math.atan2
    local math_cos   = math.cos
    local math_exp   = math.exp
    local math_floor = math.floor
    local math_max   = math.max
    local math_min   = math.min
    local math_pi    = math.pi
    local math_sin   = math.sin
    local math_sqrt  = math.sqrt
    local TWO_PI     = 2.0 * math_pi
    local DEG2RAD    = math_pi / 180.0
    local RAD2DEG    = 180.0 / math_pi

    local function safe_clamp(x, lo, hi, def)
        if type(x) ~= "number" or not (x >= -1e300 and x <= 1e300) then return def end
        if not (x >= lo) then return lo end
        if not (x <= hi) then return hi end
        return x
    end

    local function sat01(x)
        if not (x >= 0.0) then return 0.0 end
        if not (x <= 1.0) then return 1.0 end
        return x
    end

    local function safe_rgb(col, def_hex)
        local c = math_floor(safe_clamp(col, 0, 16777215, def_hex or 0x38bdf8))
        return G.hex_to_rgb(c)
    end

    local function eval_pole_zero(u, f_hz, z_damp, r_resp)
        if u <= 0.0 then return 0.0 end
        local w0 = TWO_PI * math_max(f_hz, 0.05)
        local z  = math_max(z_damp, 0.01)
        local rv = r_resp or 0.0
        local zw = z * w0
        if math_abs(z - 1.0) < 1e-5 then
            local e = math_exp(-w0 * u)
            return 1.0 - e * (1.0 + (1.0 - rv) * w0 * u)
        elseif z < 1.0 then
            local sq = math_sqrt(1.0 - z * z)
            local wd = w0 * sq
            local e  = math_exp(-zw * u)
            local k  = (z * (1.0 - rv)) / sq
            return 1.0 - e * (math_cos(wd * u) + k * math_sin(wd * u))
        else
            local g = w0 * math_sqrt(z * z - 1.0)
            local p1 = -zw + g
            local p2 = -zw - g
            local rz = rv * zw
            local inv_dp = 1.0 / (p2 - p1)
            return 1.0 - ((p2 + rz) * math_exp(p1 * u) - (p1 + rz) * math_exp(p2 * u)) * inv_dp
        end
    end

    local function poyoyon_eval(iv, frc)
        local n = frc * 2.0 + 1.0
        if n <= 1.0 then
            return iv * iv
        elseif iv > 1.0 - 1.0 / n then
            return 1.0 - (1.0 - iv) * n
        else
            local q = iv * n / (n - 1.0)
            return math_sin((q - 1.0) * (n - 1.0) * math_pi) * q * 0.4 / (1.0 + (1.0 - q) * 3.0)
        end
    end

    local function get_order_rank(ci, total_n, ord, seed_v)
        if total_n <= 1 then return 0 end
        if ord == 1 then
            return (total_n - 1) - ci
        elseif ord == 2 then
            local mid = (total_n - 1) * 0.5
            return math_abs(ci - mid) * 2.0
        elseif ord == 3 then
            local perm = {}
            for k = 0, total_n - 1 do perm[k + 1] = k end
            for k = total_n - 1, 1, -1 do
                local r = G.philox4x32(k + 1, seed_v, 53, 97, 13, 29)
                local j = math_floor(r * (k + 1))
                if j > k then j = k end
                perm[k + 1], perm[j + 1] = perm[j + 1], perm[k + 1]
            end
            return perm[ci + 1] or ci
        elseif ord == 4 then
            local mid = (total_n - 1) * 0.5
            return (mid - math_abs(ci - mid)) * 2.0
        elseif ord == 5 then
            local u0 = G.philox4x32(ci + 1, seed_v, 19, 37, 5, 11)
            return u0 * (total_n - 1)
        end
        return ci
    end

    local function run_cat_0()
        local idx = math_max(0, math_floor(safe_clamp(obj.index, 0, 100000, 0)))
        local raw_num = safe_clamp(obj.num, 0, 100000, 1)
        local num = (raw_num <= 0) and 1 or math_floor(raw_num)
        local t = safe_clamp(obj.time, 0.0, 1e6, 0.0)
        local totalt = math_max(safe_clamp(obj.totaltime, 0.01, 1e6, 1.0), 0.01)
        local sd = math_floor(safe_clamp(cfg.ta_seed, 1, 99999, 100))

        obj.ox = safe_clamp(obj.ox, -1e6, 1e6, 0.0)
        obj.oy = safe_clamp(obj.oy, -1e6, 1e6, 0.0)
        obj.oz = safe_clamp(obj.oz, -1e6, 1e6, 0.0)

        local p_id = math_floor(safe_clamp(cfg.preset, 0, 26, 0))
        local prog = safe_clamp(cfg.progress, 0.0, 100.0, 100.0)
        local cdel = safe_clamp(cfg.char_delay, 0.0, 2.0, 0.04)
        local cord = math_floor(safe_clamp(cfg.char_order, 0, 5, 0))
        local adur = safe_clamp(cfg.auto_dur, 0.05, 10.0, 0.85)
        local start_del = safe_clamp(cfg.m0_start, 0.0, 30.0, 0.0)
        local sync_fin = (safe_clamp(cfg.m0_sync, 0, 1, 0) >= 0.5)
        local odur = safe_clamp(cfg.out_dur, 0.0, 10.0, 0.0)
        local oflip = (safe_clamp(cfg.out_flip, 0, 1, 1) >= 0.5)
        local swait = safe_clamp(cfg.spin_wait, 0.0, 10.0, 0.0)
        local svel  = safe_clamp(cfg.spin_vel, -1440.0, 1440.0, 360.0)
        local sdist = safe_clamp(cfg.spin_dist, 0.0, 2000.0, 0.0)
        local sang  = safe_clamp(cfg.spin_ang, -360.0, 360.0, 0.0)
        local sang_rnd = (safe_clamp(cfg.spin_ang_rnd, 0, 1, 0) >= 0.5)
        local sconst = (safe_clamp(cfg.spin_const, 0, 1, 0) >= 0.5)
        local sx_on = (safe_clamp(cfg.spin_x, 0, 1, 0) >= 0.5) and 1.0 or 0.0
        local sy_on = (safe_clamp(cfg.spin_y, 0, 1, 0) >= 0.5) and 1.0 or 0.0
        local sz_on = (safe_clamp(cfg.spin_z, 0, 1, 1) >= 0.5) and 1.0 or 0.0
        local amp  = safe_clamp(cfg.p6_amp, 0.0, 1000.0, 140.0)
        local spd  = safe_clamp(cfg.p6_speed, 0.1, 10.0, 1.0)
        local pad  = safe_clamp(cfg.p6_pad, 0.0, 200.0, 16.0)
        local bg_a = safe_clamp(cfg.p6_alpha_bg, 0.0, 100.0, 85.0) * 0.01
        local rev  = (safe_clamp(cfg.p6_reverse, 0, 1, 0) >= 0.5)
        local use_tp = (safe_clamp(cfg.use_time_prog, 0, 1, 1) >= 0.5)
        local df   = safe_clamp(cfg.dyn_f, 0.2, 12.0, 2.4)
        local dz   = safe_clamp(cfg.dyn_z, 0.05, 2.5, 0.55)
        local dr   = safe_clamp(cfg.dyn_r, -3.0, 3.0, 0.4)
        local c1r, c1g, c1b = safe_rgb(cfg.p6_col1, 0xfacc15)
        local c2r, c2g, c2b = safe_rgb(cfg.p6_col2, 0xec4899)
        local ow = safe_clamp(obj.w, 0.0, 16384.0, 0.0)
        local oh = safe_clamp(obj.h, 0.0, 16384.0, 0.0)
        local has_ps = (type(obj.pixelshader) == "function" and ow > 0 and oh > 0)

        local step_n = math_floor(safe_clamp(cfg.step_n, 1, 16, 1) + 0.5)
        local rnd_pos = safe_clamp(cfg.rnd_pos, 0.0, 2000.0, 0.0)
        local rnd_rot = safe_clamp(cfg.rnd_rot, 0.0, 720.0, 0.0)
        local rnd_scl = safe_clamp(cfg.rnd_scl, 0.0, 400.0, 0.0)
        local rnd_del = safe_clamp(cfg.rnd_del, 0.0, 2.0, 0.0)
        local has_rnd_xform = (rnd_pos > 1e-6 or rnd_rot > 1e-6 or rnd_scl > 1e-6)

        local rank_idx = idx
        if step_n >= 2 and num > 1 and not cfg._step_handled then
            local phase = idx % step_n
            local slot_p = math_floor(idx / step_n)
            local q = math_floor(num / step_n)
            local rem = num % step_n
            rank_idx = phase * q + math_min(phase, rem) + slot_p
        end
        local rank = get_order_rank(rank_idx, num, cord, sd)
        local max_rank = math_max(num - 1, 0)
        local r_del_u = (rnd_del > 1e-6) and (G.philox4x32(idx + 1, sd, 73, 137, 29, 53)) or 0.0
        local delay_t = rank * cdel + r_del_u * rnd_del
        local t_eff = math_max(0.0, t - start_del)

        local local_t, local_u
        if use_tp then
            local dur = math_max(adur / spd, 0.05)
            if sync_fin and (max_rank > 0 or rnd_del > 1e-6) then
                local end_t = dur + max_rank * cdel + rnd_del
                local c_dur = math_max(0.05, end_t - delay_t)
                local_t = t_eff * spd - delay_t
                local_u = G.saturate(local_t / c_dur)
            else
                local_t = t_eff * spd - delay_t
                local_u = G.saturate(local_t / dur)
            end
        else
            local p01 = G.saturate(prog * 0.01)
            local total_span = 1.0 + max_rank * cdel + rnd_del
            if sync_fin and (max_rank > 0 or rnd_del > 1e-6) then
                local c_span = math_max(0.05, total_span - delay_t)
                local_t = (p01 * total_span - delay_t) / c_span
                local_u = G.saturate(local_t)
            else
                local_t = p01 * total_span - delay_t
                local_u = G.saturate(local_t)
            end
        end

        local u = local_u
        local lt = local_t
        local io_sgn = 1.0
        local is_exit_phase = false
        if rev then
            if use_tp then
                local rem = (totalt - t) * spd - delay_t
                local dur = math_max(adur / spd, 0.05)
                local c_dur = (sync_fin and (max_rank > 0 or rnd_del > 1e-6)) and math_max(0.05, dur + max_rank * cdel + rnd_del - delay_t) or dur
                u = G.saturate(rem / c_dur)
                lt = rem
                is_exit_phase = true
            else
                u = 1.0 - u
                is_exit_phase = true
            end
        elseif odur > 0.005 and use_tp then
            local dur_o = math_max(odur / spd, 0.05)
            local c_duro = (sync_fin and (max_rank > 0 or rnd_del > 1e-6)) and math_max(0.05, dur_o + max_rank * cdel + rnd_del - delay_t) or dur_o
            local rem_o = (totalt - t) * spd - delay_t
            local u_out = G.saturate(rem_o / c_duro)
            if u_out < u then
                u = u_out
                lt = rem_o
                is_exit_phase = true
                if oflip then io_sgn = -1.0 end
            end
        end

        local u_global = use_tp
            and G.saturate((t_eff * spd) / math_max(adur + max_rank * cdel + rnd_del, 0.05))
            or G.saturate(prog * 0.01)
        if rev then u_global = 1.0 - u_global end
        if cfg.ease then
            if p_id == 5 or p_id == 8 or p_id == 26 or ((p_id == 13 or p_id == 14) and num == 1) then
                u_global = sat01(cfg.ease(u_global))
            elseif (p_id >= 9 and p_id <= 11) or p_id == 23 then
                t = cfg.ease(t / totalt) * totalt
                t_eff = math_max(0.0, t - start_del)
                if not use_tp then prog = cfg.ease(prog * 0.01) * 100.0 end
            elseif p_id ~= 15 and p_id ~= 24 and not (p_id == 20 and sconst and use_tp) then
                u = cfg.ease(u)
                if p_id ~= 25 then u = sat01(u) end
            end
        end

        local u_norm = (num > 1) and (idx / (num - 1)) or 0.5
        local r0, r1, r2, r3 = G.philox4x32(idx + 1, sd, p_id + 13, 41, 7, 19)

        local function apply_rnd_xform(inv_r)
            if not has_rnd_xform or math_abs(inv_r) <= 1e-9 then return end
            local rp0, rp1, rp2, rp3 = G.philox4x32(idx + 1, sd, 109, 211, 31, 67)
            local rr0, rr1, rr2 = G.philox4x32(idx + 1, sd, 149, 257, 43, 83)
            if rnd_pos > 1e-6 then
                obj.ox = obj.ox + (rp0 * 2.0 - 1.0) * rnd_pos * inv_r * io_sgn
                obj.oy = obj.oy + (rp1 * 2.0 - 1.0) * rnd_pos * inv_r * io_sgn
                obj.oz = obj.oz + (rp2 * 2.0 - 1.0) * rnd_pos * inv_r * io_sgn
            end
            if rnd_rot > 1e-6 then
                obj.rx = (obj.rx or 0.0) + (rr0 * 2.0 - 1.0) * rnd_rot * 0.35 * inv_r * io_sgn
                obj.ry = (obj.ry or 0.0) + (rr1 * 2.0 - 1.0) * rnd_rot * 0.35 * inv_r * io_sgn
                obj.rz = (obj.rz or 0.0) + (rr2 * 2.0 - 1.0) * rnd_rot * inv_r * io_sgn
            end
            if rnd_scl > 1e-6 then
                local r_sc = math_max(0.0, 1.0 + (rp3 * 2.0 - 1.0) * (rnd_scl * 0.01) * inv_r)
                obj.sx = (obj.sx or 1.0) * r_sc
                obj.sy = (obj.sy or 1.0) * r_sc
            end
        end

        if p_id == 25 then
            local ez = math_floor(safe_clamp(cfg.m0_ease, 0, 41, 0))
            local e_val
            if cfg.ease then
                e_val = u
            elseif ez == 0 then
                if u <= 0.0 then
                    e_val = 0.0
                elseif u >= 1.0 and (rev or not use_tp) then
                    e_val = 1.0
                else
                    local sim_u = (use_tp and not rev) and math_max(0.0, lt / math_max(adur / spd, 0.05)) or u
                    e_val = eval_pole_zero(sim_u, df, dz, dr)
                end
            elseif EASE and type(EASE[ez]) == "function" then
                e_val = EASE[ez](u, 0.0, 1.0, 1.0)
            else
                e_val = u * u * (3.0 - 2.0 * u)
            end
            local inv = 1.0 - e_val
            local alt_on = (safe_clamp(cfg.m0_alt_xy, 0, 1, 0) >= 0.5)
            local alt_par = (step_n >= 2) and ((idx % step_n) % 2) or (idx % 2)
            local alt_s = (alt_on and (alt_par == 1)) and -1.0 or 1.0
            local use_out = is_exit_phase and (safe_clamp(cfg.m0_out_sep, 0, 1, 0) >= 0.5)
            local tx_i = use_out and safe_clamp(cfg.m0_oox, -2000.0, 2000.0, 0.0) or (safe_clamp(cfg.m0_ox, -2000.0, 2000.0, 0.0) * io_sgn)
            local ty_i = use_out and safe_clamp(cfg.m0_ooy, -2000.0, 2000.0, -64.0) or (safe_clamp(cfg.m0_oy, -2000.0, 2000.0, 64.0) * io_sgn)
            local tz_i = use_out and safe_clamp(cfg.m0_ooz, -2000.0, 2000.0, 0.0) or (safe_clamp(cfg.m0_oz, -2000.0, 2000.0, 0.0) * io_sgn)
            local rx_i = use_out and safe_clamp(cfg.m0_orx, -720.0, 720.0, 0.0) or (safe_clamp(cfg.m0_rx, -720.0, 720.0, 0.0) * io_sgn)
            local ry_i = use_out and safe_clamp(cfg.m0_ory, -720.0, 720.0, 0.0) or (safe_clamp(cfg.m0_ry, -720.0, 720.0, 0.0) * io_sgn)
            local rz_i = use_out and safe_clamp(cfg.m0_orz, -720.0, 720.0, 24.0) or (safe_clamp(cfg.m0_rz, -720.0, 720.0, -24.0) * io_sgn)
            local sc_i = use_out and safe_clamp(cfg.m0_oscale, 0.0, 400.0, 55.0) or safe_clamp(cfg.m0_scale, 0.0, 400.0, 55.0)
            local sx_i = safe_clamp(cfg.m0_sx, 0.0, 1000.0, 100.0) * 0.01
            local sy_i = safe_clamp(cfg.m0_sy, 0.0, 1000.0, 100.0) * 0.01
            obj.ox = obj.ox + tx_i * inv * alt_s
            obj.oy = obj.oy + ty_i * inv * alt_s
            obj.oz = obj.oz + tz_i * inv
            local sc_x = math_max(G.lerp(sc_i * 0.01 * sx_i, 1.0, e_val), 0.0)
            local sc_y = math_max(G.lerp(sc_i * 0.01 * sy_i, 1.0, e_val), 0.0)
            obj.sx = (obj.sx or 1.0) * sc_x
            obj.sy = (obj.sy or 1.0) * sc_y
            obj.rx = (obj.rx or 0.0) + rx_i * inv
            obj.ry = (obj.ry or 0.0) + ry_i * inv
            obj.rz = (obj.rz or 0.0) + rz_i * inv * alt_s
            local fade_on = (safe_clamp(cfg.m0_fade, 0, 1, 1) >= 0.5)
            if type(cfg.m0_alp0) == "number" and cfg.m0_alp0 == cfg.m0_alp0 then
                local a0 = safe_clamp(cfg.m0_alp0, 0.0, 100.0, fade_on and 0.0 or 100.0) * 0.01
                obj.alpha = (obj.alpha or 1.0) * G.saturate(G.lerp(a0, 1.0, G.saturate(e_val)))
            elseif fade_on then
                obj.alpha = (obj.alpha or 1.0) * G.saturate(e_val)
            end
            apply_rnd_xform(inv)
            return
        elseif p_id == 26 then
            local cur_sh = math_floor(safe_clamp(cfg.m1_cursor, 0, 3, 0))
            local blink = safe_clamp(cfg.m1_blink, 0.0, 12.0, 2.5)
            local pop_v = safe_clamp(cfg.m1_pop, 100.0, 250.0, 128.0)
            local exact_pos = u_global * num
            local revealed_cnt = math_floor(exact_pos)
            local active_idx = math_min(num - 1, revealed_cnt)
            if idx > revealed_cnt then
                obj.alpha = 0.0
                return
            end
            local char_age = math_max(0.0, exact_pos - idx)
            local pop_e = eval_pole_zero(math_min(char_age * 0.45, 2.0), df * 1.3, dz, dr)
            local pop_sc = G.lerp(pop_v * 0.01, 1.0, G.clamp(pop_e, 0.0, 1.35))
            if idx == revealed_cnt and u_global < 1.0 then
                obj.alpha = (obj.alpha or 1.0) * G.smoothstep(0.0, 0.25, exact_pos - revealed_cnt)
            end
            obj.sx = (obj.sx or 1.0) * math_max(pop_sc, 0.01)
            obj.sy = (obj.sy or 1.0) * math_max(pop_sc, 0.01)
            apply_rnd_xform(1.0 - G.saturate(char_age))
            if cur_sh ~= 3 and idx == active_idx and ow > 0 and oh > 0 then
                local blink_on = (blink <= 0.01) or (math_sin(t * blink * TWO_PI) >= 0.0)
                if blink_on then
                    local cw, ch = math_max(ow, 12), math_max(oh, 16)
                    obj.effect()
                    obj.draw()
                    local x0, y0, x1, y1
                    if cur_sh == 0 then
                        x0 = cw * 0.55; x1 = cw * 0.55 + math_max(ch * 0.48, 12)
                        y0 = ch * 0.34; y1 = ch * 0.48
                    elseif cur_sh == 1 then
                        x0 = cw * 0.56; x1 = cw * 0.56 + math_max(ch * 0.1, 3.5)
                        y0 = -ch * 0.46; y1 = ch * 0.46
                    else
                        x0 = cw * 0.55; x1 = cw * 0.55 + math_max(ch * 0.52, 14)
                        y0 = -ch * 0.44; y1 = ch * 0.44
                    end
                    local cr, cg, cb = c1r * 0.95, c1g * 0.95, c1b * 0.95
                    obj.drawpoly({
                        { x0, y0, 0, cr, cg, cb, 0.95 }, { x1, y0, 0, cr, cg, cb, 0.95 }, { x1, y1, 0, cr, cg, cb, 0.95 },
                        { x0, y0, 0, cr, cg, cb, 0.95 }, { x1, y1, 0, cr, cg, cb, 0.95 }, { x0, y1, 0, cr, cg, cb, 0.95 },
                    }, 3)
                end
            end
            return
        end

        if p_id == 0 then
            local e = eval_pole_zero(u, df * 1.15 * spd, math_min(dz, 0.42), 0.75)
            local squash = 1.0 + math_sin(u * math_pi * 2.5) * (1.0 - u) * 0.28
            local sc = math_max(0.0, e)
            obj.sx = (obj.sx or 1.0) * sc * squash
            obj.sy = (obj.sy or 1.0) * sc / math_max(squash, 0.35)
            obj.oy = obj.oy + (1.0 - e) * amp * 0.35
            obj.alpha = (obj.alpha or 1.0) * G.smoothstep(0.0, 0.18, u)
        elseif p_id == 1 then
            local e = cfg.ease and u or 1.0 - (1.0 - u) * (1.0 - u) * (1.0 - u)
            local dist = math_max(amp * 0.5, oh * 0.8 + 12.0)
            obj.oy = obj.oy + (1.0 - e) * dist * 0.35
            if has_ps then
                B.render.pixel(obj,"ps_ta_preset_fx@TA定番演出@Aul2Box_Text", "object", "object", {
                    ow, oh, 0.0, e, 1.0, c1r, c1g, c1b, c2r, c2g, c2b, 0.04
                }, "copy", "clamp")
            else
                obj.alpha = (obj.alpha or 1.0) * e
            end
        elseif p_id == 2 then
            local b_val
            if u < 0.52 then
                local p = u / 0.52; b_val = p * p
            elseif u < 0.78 then
                local p = (u - 0.52) / 0.26; b_val = 1.0 - 0.24 * math_sin(p * math_pi)
            elseif u < 0.92 then
                local p = (u - 0.78) / 0.14; b_val = 1.0 - 0.08 * math_sin(p * math_pi)
            else
                local p = (u - 0.92) / 0.08; b_val = 1.0 - 0.02 * math_sin(p * math_pi)
            end
            obj.oy = obj.oy - (1.0 - b_val) * amp * 1.6
            obj.alpha = (obj.alpha or 1.0) * G.smoothstep(0.0, 0.15, u)
        elseif p_id == 3 then
            local e = cfg.ease and u or G.smootherstep(0.0, 1.0, u)
            local inv = 1.0 - e
            local ang = r0 * TWO_PI
            local dist = amp * (0.55 + 0.95 * r1)
            obj.ox = obj.ox + math_cos(ang) * dist * inv
            obj.oy = obj.oy + math_sin(ang) * dist * inv
            obj.oz = obj.oz + (r2 - 0.5) * amp * 1.6 * inv
            obj.rz = (obj.rz or 0.0) + (r3 - 0.5) * 360.0 * inv
            local sc = G.lerp(0.25 + 0.75 * r1, 1.0, e)
            obj.sx = (obj.sx or 1.0) * sc
            obj.sy = (obj.sy or 1.0) * sc
            obj.alpha = (obj.alpha or 1.0) * G.smoothstep(0.0, 0.3, u)
        elseif p_id == 4 then
            local e = cfg.ease and u or 1.0 - (1.0 - u) * (1.0 - u) * (1.0 - u)
            local inv = 1.0 - e
            local ang = inv * TWO_PI * 1.5 + u_norm * TWO_PI + r0 * 0.5
            local rad = amp * 1.25 * inv
            obj.ox = obj.ox + math_cos(ang) * rad
            obj.oy = obj.oy + math_sin(ang) * rad
            obj.rz = (obj.rz or 0.0) + inv * 360.0
            local sc = math_max(0.01, G.lerp(0.15, 1.0, e))
            obj.sx = (obj.sx or 1.0) * sc
            obj.sy = (obj.sy or 1.0) * sc
            obj.alpha = (obj.alpha or 1.0) * G.smoothstep(0.0, 0.25, u)
        elseif p_id == 5 then
            local exact_pos = u_global * num
            local rev_cnt = math_floor(exact_pos)
            if num > 1 and idx > rev_cnt then
                obj.alpha = 0.0
                return
            end
            if num <= 1 and has_ps then
                B.render.pixel(obj,"ps_ta_preset_fx@TA定番演出@Aul2Box_Text", "object", "object", {
                    ow, oh, 0.0, u_global, 0.0, c1r, c1g, c1b, c2r, c2g, c2b, 0.005
                }, "copy", "clamp")
            end
            if (math_sin(t * 2.8 * spd * TWO_PI) >= 0.0) and ((num == 1) or (idx == math_min(num - 1, rev_cnt))) and ow > 0 and oh > 0 then
                obj.effect()
                obj.draw()
                local cx0 = (num == 1) and ((u_global - 0.5) * ow + 4.0) or (ow * 0.54)
                local cx1 = cx0 + math_max(oh * 0.14, 4.0)
                local cy0, cy1 = -oh * 0.45, oh * 0.45
                local cr, cg, cb = c1r * 0.95, c1g * 0.95, c1b * 0.95
                obj.drawpoly({
                    { cx0, cy0, 0, cr, cg, cb, 0.95 }, { cx1, cy0, 0, cr, cg, cb, 0.95 }, { cx1, cy1, 0, cr, cg, cb, 0.95 },
                    { cx0, cy0, 0, cr, cg, cb, 0.95 }, { cx1, cy1, 0, cr, cg, cb, 0.95 }, { cx0, cy1, 0, cr, cg, cb, 0.95 },
                }, 3)
            end
        elseif p_id == 6 then
            if u <= 1e-4 then obj.alpha = 0.0; return end
            if u < 0.999 and has_ps then
                local cyc = math_floor(u * 10.0 * spd)
                local amt = (1.0 - G.smoothstep(0.65, 1.0, u)) * 0.95
                B.render.pixel(obj,"ps_ta_preset_glitch@TA定番演出@Aul2Box_Text", "object", "object", {
                    ow, oh, amt, cyc, 1.0, 2.0, sd + idx * 17, 0.0
                }, "copy", "clip")
                if u < 0.85 and ow > 0 and oh > 0 then
                    obj.effect(); obj.draw()
                    local ux0, ux1, uy0, uy1 = -ow * 0.5, ow * 0.5, oh * 0.44, oh * 0.52
                    local ur, ug, ub = c1r * 0.9, c1g * 0.9, c1b * 0.9
                    obj.drawpoly({
                        { ux0, uy0, 0, ur, ug, ub, 0.9 }, { ux1, uy0, 0, ur, ug, ub, 0.9 }, { ux1, uy1, 0, ur, ug, ub, 0.9 },
                        { ux0, uy0, 0, ur, ug, ub, 0.9 }, { ux1, uy1, 0, ur, ug, ub, 0.9 }, { ux0, uy1, 0, ur, ug, ub, 0.9 },
                    }, 3)
                end
            end
        elseif p_id == 7 then
            if u <= 1e-4 then obj.alpha = 0.0; return end
            if u < 0.999 and has_ps then
                local cyc = math_floor(u * 18.0 * spd)
                local amt = 1.0 - G.smoothstep(0.45, 1.0, u)
                B.render.pixel(obj,"ps_ta_preset_glitch@TA定番演出@Aul2Box_Text", "object", "object", {
                    ow, oh, amt, cyc, 2.0, 5.5, sd + idx * 53, 0.0
                }, "copy", "clip")
            end
        elseif p_id == 8 then
            local e = cfg.ease and u_global or G.smootherstep(0.0, 1.0, u_global)
            local pair_dir = (num == 1 or (idx % 2) == 0) and 1.0 or -1.0
            local swap_w = math_max(amp * 0.45, ow * 0.85)
            local arc = math_sin(e * math_pi) * (rev and -1.0 or 1.0)
            obj.ox = obj.ox + pair_dir * swap_w * arc
            obj.oy = obj.oy - pair_dir * swap_w * 0.45 * arc
            obj.rz = (obj.rz or 0.0) + pair_dir * 18.0 * arc
        elseif p_id == 9 then
            local ph = u_norm * TWO_PI * 1.5 + t * 3.0 * spd
            local env = use_tp and 1.0 or G.saturate(prog * 0.01)
            obj.oy = obj.oy + math_sin(ph) * amp * 0.35 * env
            obj.rz = (obj.rz or 0.0) + math_cos(ph) * 14.0 * env
        elseif p_id == 10 then
            local env = use_tp and 1.0 or G.saturate(prog * 0.01)
            local rad = math_max(amp * 1.6, 80.0)
            local ang = (u_norm - 0.5) * math_pi * 0.95 - math_pi * 0.5 + math_sin(t * spd) * 0.08
            obj.ox = obj.ox + (math_cos(ang) * rad - obj.ox) * env
            obj.oy = obj.oy + ((math_sin(ang) + 1.0) * rad - obj.oy) * env
            obj.rz = (obj.rz or 0.0) + ((ang + math_pi * 0.5) * RAD2DEG) * env
        elseif p_id == 11 then
            local env = use_tp and 1.0 or G.saturate(prog * 0.01)
            local vel3 = safe_clamp(cfg.p11_vel, 0.0, 1000.0, 0.0)
            local stp_s = safe_clamp(cfg.p11_step, 0.0, 5.0, 0.0)
            local z3_r = safe_clamp(cfg.p11_zamp, 0.0, 100.0, 0.0) * 0.01
            local alp_r = safe_clamp(cfg.p11_alp, 0.0, 100.0, 0.0) * 0.01
            local tick_id = (stp_s > 0.005) and math_floor(t_eff / stp_s) or 0
            local t_vel = (stp_s > 0.005) and (tick_id * stp_s) or t_eff
            local q0, q1, q2, q3 = G.philox4x32(idx + 1, sd + tick_id * 131, 91, 17, 23, 5)
            local q4, q5, q6, q7 = G.philox4x32(idx + 1, sd + tick_id * 197, 37, 61, 43, 11)
            obj.ox = obj.ox + ((q0 - 0.5) * amp * 1.4 + (q4 - 0.5) * vel3 * t_vel) * env
            obj.oy = obj.oy + ((q1 - 0.5) * amp * 1.1 + (q5 - 0.5) * vel3 * t_vel) * env
            obj.oz = obj.oz + ((q6 - 0.5) * amp * 2.2 * z3_r + (q7 - 0.5) * vel3 * t_vel * z3_r) * env
            obj.rx = (obj.rx or 0.0) + (q4 - 0.5) * 180.0 * z3_r * env
            obj.ry = (obj.ry or 0.0) + (q5 - 0.5) * 180.0 * z3_r * env
            obj.rz = (obj.rz or 0.0) + (q2 - 0.5) * 56.0 * env
            local sc = math_max(0.25, 1.0 + (q3 - 0.5) * 0.75 * env)
            obj.sx = (obj.sx or 1.0) * sc
            obj.sy = (obj.sy or 1.0) * sc
            if alp_r > 1e-4 then
                obj.alpha = (obj.alpha or 1.0) * G.saturate(1.0 - q7 * alp_r * env)
            end
        elseif p_id == 12 then
            local e = eval_pole_zero(u, df * 1.2, 0.55, 0.4)
            obj.rz = (obj.rz or 0.0) + (r0 - 0.5) * 24.0
            local sc = math_max(0.05, G.lerp(0.6, 0.85 + 0.35 * r1, e))
            obj.sx = (obj.sx or 1.0) * sc
            obj.sy = (obj.sy or 1.0) * sc
            obj.oy = obj.oy + (r2 - 0.5) * math_min(amp * 0.16, 22.0)
            if has_ps then
                local ep = math_floor(math_max(4, math_min(100, pad)))
                obj.effect("領域拡張", "左", ep, "上", ep, "右", ep, "下", ep)
                ow, oh = obj.w or ow, obj.h or oh
                local br, bg, bb = G.lerp_oklab(c1r, c1g, c1b, c2r, c2g, c2b, r3)
                B.render.pixel(obj,"ps_ta_preset_fx@TA定番演出@Aul2Box_Text", "object", "object", {
                    ow, oh, 4.0, e, 1.0, br, bg, bb, 0.08, 0.08, 0.1, bg_a
                }, "copy", "clamp")
            end
        elseif p_id == 13 then
            local wipe_u = (num > 1) and u or u_global
            if has_ps then
                local ep = math_floor(math_max(2, math_min(60, pad * 0.6)))
                obj.effect("領域拡張", "左", ep, "上", ep, "右", ep, "下", ep)
                ow, oh = obj.w or ow, obj.h or oh
                B.render.pixel(obj,"ps_ta_preset_fx@TA定番演出@Aul2Box_Text", "object", "object", {
                    ow, oh, 2.0, wipe_u, 0.0, c1r, c1g, c1b, c2r, c2g, c2b, bg_a
                }, "copy", "clamp")
            end
        elseif p_id == 14 then
            local sweep_u = (num > 1) and u or u_global
            if has_ps then
                B.render.pixel(obj,"ps_ta_preset_fx@TA定番演出@Aul2Box_Text", "object", "object", {
                    ow, oh, 1.0, sweep_u, 0.0, c1r, c1g, c1b, c2r, c2g, c2b, 0.06
                }, "copy", "clamp")
            end
        elseif p_id == 15 then
            local scroll_u = use_tp and (t / totalt) or (prog * 0.01)
            if cfg.ease then scroll_u = cfg.ease(scroll_u) end
            if rev then scroll_u = 1.0 - scroll_u end
            local span_h = math_max(amp * 5.0, (obj.screen_h or 1080) + oh + 120.0)
            obj.oy = obj.oy + (0.5 - scroll_u) * span_h * spd
        elseif p_id == 16 then
            local e = eval_pole_zero(u, df, dz, dr)
            if has_ps then
                local ep = math_floor(math_max(4, math_min(160, pad)))
                obj.effect("領域拡張", "左", ep, "上", ep, "右", ep, "下", ep)
                ow, oh = obj.w or ow, obj.h or oh
                B.render.pixel(obj,"ps_ta_preset_fx@TA定番演出@Aul2Box_Text", "object", "object", {
                    ow, oh, 4.0, G.saturate(e), 0.0, c1r, c1g, c1b, c2r, c2g, c2b, bg_a
                }, "copy", "clamp")
            end
        elseif p_id == 17 then
            local e = eval_pole_zero(u, df * 1.05 * spd, dz, dr)
            local inv = 1.0 - e
            obj.ry = (obj.ry or 0.0) + 180.0 * inv
            obj.rx = (obj.rx or 0.0) + 35.0 * inv
            obj.alpha = (obj.alpha or 1.0) * G.smoothstep(0.0, 0.25, u)
        elseif p_id == 18 then
            local sim_u = (not cfg.ease and use_tp and not rev) and math_max(0.0, lt / math_max(adur / spd, 0.05)) or u
            local e = eval_pole_zero(sim_u, df * 1.45 * spd, math_min(dz, 0.28), 0.9)
            local inv = 1.0 - e
            obj.oy = obj.oy + amp * 0.95 * inv
            obj.rz = (obj.rz or 0.0) - 32.0 * inv
            local sc = math_max(0.01, G.lerp(0.35, 1.0, e))
            obj.sx = (obj.sx or 1.0) * sc
            obj.sy = (obj.sy or 1.0) * sc
            obj.alpha = (obj.alpha or 1.0) * G.smoothstep(0.0, 0.14, u)
        elseif p_id == 19 then
            local e = cfg.ease and u or 1.0 - (1.0 - u) * (1.0 - u) * (1.0 - u)
            local inv = 1.0 - e
            local sc = math_max(0.05, G.lerp(1.0 + amp * 0.008, 1.0, e))
            obj.sx = (obj.sx or 1.0) * sc
            obj.sy = (obj.sy or 1.0) * sc
            obj.alpha = (obj.alpha or 1.0) * e
            if has_ps and inv > 0.01 then
                B.render.pixel(obj,"ps_ta_preset_fx@TA定番演出@Aul2Box_Text", "object", "object", {
                    ow, oh, 3.0, inv, 0.0, c1r, c1g, c1b, c2r, c2g, c2b, math_min(1.0, amp / 200.0)
                }, "copy", "clamp")
            end
        elseif p_id == 20 then
            local fly_ang = (sang_rnd and (r0 * 360.0) or sang) * DEG2RAD
            local fly_cx, fly_cy = math_cos(fly_ang) * sdist, math_sin(fly_ang) * sdist
            local signed_rv = (math_abs(svel) > 1e-3) and (svel * spd) or math_max(45.0, amp * 2.4 * spd)
            if sconst and use_tp then
                local ta = math_max(0.05, math_abs(360.0 / math_max(math_abs(signed_rv), 1.0)))
                local ts = t_eff - swait
                local i_spin
                if is_exit_phase then
                    local rem_s = (totalt - t) - swait
                    i_spin = (ta - rem_s + rank * cdel) / ta
                else
                    i_spin = (ta - ts + rank * cdel) / ta
                end
                if cfg.ease and i_spin > 0.0 and i_spin < 1.0 then i_spin = 1.0 - cfg.ease(1.0 - i_spin) end
                if i_spin > 0.0 then
                    if i_spin > 1.0 then
                        obj.alpha = (obj.alpha or 1.0) * G.saturate(1.0 - (i_spin - 1.0) * 2.5)
                    end
                    obj.ox = obj.ox + fly_cx * i_spin * io_sgn
                    obj.oy = obj.oy + fly_cy * i_spin * io_sgn
                    obj.rx = (obj.rx or 0.0) + signed_rv * i_spin * sx_on * io_sgn
                    obj.ry = (obj.ry or 0.0) + signed_rv * i_spin * sy_on * io_sgn
                    obj.rz = (obj.rz or 0.0) + signed_rv * i_spin * sz_on * io_sgn
                end
            else
                local e = cfg.ease and u or 1.0 - (1.0 - u) ^ 4
                local inv = 1.0 - e
                local spin_sgn = (signed_rv < 0.0) and -1.0 or 1.0
                local spin_deg = math_max(180.0, math_abs(signed_rv) * 1.5) * spin_sgn
                obj.ox = obj.ox + fly_cx * inv * io_sgn
                obj.oy = obj.oy + fly_cy * inv * io_sgn
                obj.rx = (obj.rx or 0.0) + spin_deg * inv * sx_on * io_sgn
                obj.ry = (obj.ry or 0.0) + spin_deg * inv * sy_on * io_sgn
                obj.rz = (obj.rz or 0.0) + spin_deg * inv * sz_on * io_sgn
                local sc = math_max(0.01, G.lerp(0.2, 1.0, e))
                obj.sx = (obj.sx or 1.0) * sc
                obj.sy = (obj.sy or 1.0) * sc
                obj.alpha = (obj.alpha or 1.0) * G.smoothstep(0.0, 0.2, u)
            end
        elseif p_id == 21 then
            local pw21 = safe_clamp(cfg.p21_pow, 0.5, 6.0, 3.0)
            local e = cfg.ease and u or 1.0 - ((1.0 - u) ^ pw21)
            local piv21 = safe_clamp(cfg.p21_piv, -100.0, 100.0, 0.0) * 0.01
            local rel_pos = ((u_norm - 0.5) * 2.0) - piv21
            local delta_k = rel_pos * amp * 1.8 * (1.0 - e)
            if safe_clamp(cfg.p21_vert, 0, 1, 0) >= 0.5 then
                obj.oy = obj.oy + delta_k
            else
                obj.ox = obj.ox + delta_k
            end
            if safe_clamp(cfg.p21_fade, 0, 1, 1) >= 0.5 then
                obj.alpha = (obj.alpha or 1.0) * e
            end
        elseif p_id == 22 then
            local damp = math_exp(-t * 0.45)
            local swing = math_sin(t * 2.6 * spd + r0 * TWO_PI) * (0.25 + 0.75 * damp) * 22.0
            local drop = (1.0 - eval_pole_zero(u, df * 0.9, 0.48, 0.5)) * amp * 1.4
            obj.oy = obj.oy - drop
            obj.rz = (obj.rz or 0.0) + swing
            obj.alpha = (obj.alpha or 1.0) * G.smoothstep(0.0, 0.15, u)
        elseif p_id == 23 then
            local env = use_tp and 1.0 or G.saturate(prog * 0.01)
            local ph = u_norm * TWO_PI * 1.25 + t * 2.2 * spd
            local oz_v = math_sin(ph) * amp * 1.1 * env
            obj.oz = obj.oz + oz_v
            obj.oy = obj.oy + math_cos(ph * 0.8) * amp * 0.35 * env
            obj.ry = (obj.ry or 0.0) + math_cos(ph) * 32.0 * env
            obj.alpha = (obj.alpha or 1.0) * G.clamp(1.0 - math_max(0.0, oz_v) / math_max(amp * 2.2, 120.0), 0.25, 1.0)
        else
            local su = use_tp and (t / totalt) or (prog * 0.01)
            if cfg.ease then su = cfg.ease(su) end
            if rev then su = 1.0 - su end
            local span_w = math_max(amp * 6.0, (obj.screen_w or 1920) + ow + 160.0)
            local row_dir = (num == 1 or (idx % 2) == 0) and 1.0 or -1.0
            obj.ox = obj.ox + (0.5 - su) * span_w * spd * row_dir
        end
        if has_rnd_xform then
            local inv_u = 1.0 - G.saturate(u)
            if p_id == 9 or p_id == 10 or p_id == 11 or p_id == 23 then
                inv_u = use_tp and 1.0 or G.saturate(prog * 0.01)
            elseif p_id == 5 then
                inv_u = 1.0 - G.saturate(u_global)
            end
            apply_rnd_xform(inv_u)
        end
    end

    local function hash01_ext(i, salt, sd)
        if G and type(G.philox4x32) == "function" then
            return (G.philox4x32(i + 1, sd, salt + 17, 41, 7, 19))
        end
        local v = math_sin(i * 127.1 + salt * 311.7 + sd * 74.7) * 43758.5453123
        return v - math_floor(v)
    end

    local function calc_rank6(ci, n, ord, sd)
        if n <= 1 then return 0.0 end
        if ord == 1 then return (n - 1) - ci
        elseif ord == 2 then
            local perm = {}
            for k = 0, n - 1 do perm[k + 1] = k end
            for k = n - 1, 1, -1 do
                local j = math_floor(hash01_ext(k, 31, sd) * (k + 1))
                if j > k then j = k end
                perm[k + 1], perm[j + 1] = perm[j + 1], perm[k + 1]
            end
            return perm[ci + 1] or ci
        elseif ord == 3 then
            return hash01_ext(ci, 59, sd) * (n - 1)
        elseif ord == 4 then
            return math_abs((n - 1) * 0.5 - ci)
        elseif ord == 5 then
            local mid = (n - 1) * 0.5
            return mid - math_abs(mid - ci)
        end
        return ci
    end

    local function run_cat_1()
        local mode = math_floor(safe_clamp(cfg.tx_mode, 0, 9, 0))
        local dur_v = safe_clamp(cfg.tx_dur, -5.0, 5.0, 0.55)
        if math_abs(dur_v) < 0.01 then dur_v = (dur_v < 0.0) and -0.01 or 0.01 end
        local step_v = safe_clamp(cfg.tx_step, 0.0, 5.0, 0.08)
        local ord_v = math_floor(safe_clamp(cfg.tx_ord, 0, 5, 0))
        local sync_on = (safe_clamp(cfg.tx_sync, 0, 1, 0) >= 0.5)
        local sd = math_floor(safe_clamp(cfg.tx_seed, 1, 99999, 101))

        local idx = math_max(0, math_floor(safe_clamp(obj.index, 0, 100000, 0)))
        local raw_num = safe_clamp(obj.num, 0, 100000, 1)
        local num = (raw_num <= 0) and 1 or math_floor(raw_num)
        local t = safe_clamp(obj.time, 0.0, 1e6, 0.0)
        local totalt = math_max(safe_clamp(obj.totaltime, 0.01, 1e6, 1.0), 0.01)
        local fps = safe_clamp(obj.framerate, 1.0, 240.0, 60.0)
        local cur_frame = math_floor(safe_clamp(obj.frame, 0, 1e7, 0))
        if cfg.ease and mode == 2 then cur_frame = math_floor(sat01(cfg.ease(t / totalt)) * totalt * fps + 0.5) end
        local ow = safe_clamp(obj.w, 0.0, 16384.0, 0.0)
        local oh = safe_clamp(obj.h, 0.0, 16384.0, 0.0)
        local has_ps = (type(obj.pixelshader) == "function" and ow > 0 and oh > 0)

        obj.ox = safe_clamp(obj.ox, -1e6, 1e6, 0.0)
        obj.oy = safe_clamp(obj.oy, -1e6, 1e6, 0.0)
        obj.oz = safe_clamp(obj.oz, -1e6, 1e6, 0.0)

        local classic = mode==2 and cfg.tx_classic==1
        if classic and cfg.tx_dur==0 then return end
        if classic then dur_v=cfg.tx_dur end
        local function schedule(k)
            -- Match the original division at the inclusive first frame.
            if classic and ord_v==2 then return obj.rand(0,100*(num-1),-k-1,0)/100 end
            return calc_rank6(k,num,ord_v,sd)
        end
        local rank = schedule(idx)
        local tb = sync_on and (step_v / math_max(num, 1)) or step_v

        local function ease_remaining(iv)
            if not cfg.ease or iv <= 0 or iv >= 1 then return iv end
            return 1.0 - sat01(cfg.ease(1.0 - iv))
        end

        local function calc_rem(rk)
            local t_a = sync_on and (dur_v * (1.0 - rk / math_max(num, 1))) or dur_v
            if not classic and math_abs(t_a) < 0.005 then t_a = (t_a < 0.0) and -0.005 or 0.005 end
            if t_a < 0.0 then
                local span = classic and cfg.tx_real_glyph==0 and num-1 or num
                return ease_remaining((t_a - span * tb - t + totalt + rk * tb) / t_a)
            else
                return ease_remaining((t_a - t + rk * tb) / t_a)
            end
        end

        if mode == 0 then
            -- Split-slice entry
            local iv = calc_rem(rank)
            if iv > 0.0 then
                if iv >= 1.0 then obj.alpha = 0.0; return end
                local d2 = (cfg.ease and iv or iv * iv) * safe_clamp(cfg.tx_sp_dist, 0.0, 2000.0, 480.0)
                local bpx = iv * safe_clamp(cfg.tx_sp_blur, 0.0, 120.0, 36.0)
                local is_h = (safe_clamp(cfg.tx_sp_h, 0, 1, 0) >= 0.5)
                if has_ps and bpx > 0.4 then
                    local ep = math_floor(math_min(160, math_max(4, bpx * 1.1)))
                    if is_h then
                        obj.effect("領域拡張", "左", ep, "右", ep)
                    else
                        obj.effect("領域拡張", "上", ep, "下", ep)
                    end
                    ow, oh = obj.w or ow, obj.h or oh
                    B.render.pixel(obj,"ps_ta_ext_dirblur@TA定番演出@Aul2Box_Text", "object", "object", {
                        ow, oh, bpx, is_h and 0.0 or (math_pi * 0.5), 0.0, 0.0, 0.0, 0.0
                    }, "copy", "clip")
                end
                local a_c = sat01(1.0 - iv * 0.65)
                obj.effect()
                if is_h then
                    obj.draw( d2, 0.0, 0.0, 1.0, a_c)
                    obj.draw(-d2, 0.0, 0.0, 1.0, a_c)
                else
                    obj.draw(0.0,  d2, 0.0, 1.0, a_c)
                    obj.draw(0.0, -d2, 0.0, 1.0, a_c)
                end
            end
            return
        elseif mode == 1 then
            -- Yin-Yang orbit convergence
            local mid = (num - 1) * 0.5
            local rk_yy = (ord_v == 0) and (mid - math_abs(mid - idx)) or rank
            local iv = calc_rem(rk_yy)
            if iv > 0.0 then
                if iv >= 1.0 then obj.alpha = 0.0; return end
                local pw = safe_clamp(cfg.tx_yy_pow, 0.5, 5.0, 2.0)
                local p = cfg.ease and iv or iv ^ pw
                local ang = safe_clamp(cfg.tx_yy_rot, -1440.0, 1440.0, 360.0) * p * DEG2RAD
                local ca, sa = math_cos(ang), math_sin(ang)
                local ox0, oy0 = obj.ox, obj.oy
                local rx = ox0 * (1.0 - p)
                local ry = oy0 * (1.0 - p)
                obj.ox = rx * ca - ry * sa
                obj.oy = rx * sa + ry * ca
                if safe_clamp(cfg.tx_yy_self, 0, 1, 1) >= 0.5 then
                    obj.rz = (obj.rz or 0.0) + ang * RAD2DEG
                end
                obj.alpha = (obj.alpha or 1.0) * sat01(1.0 - p)
            end
            return
        elseif mode == 2 then
            -- Real-glyph scramble via obj.load("text", ...) OR frame cache bus
            local iv = calc_rem(rank)
            local step_f = math_max(1, math_floor(safe_clamp(cfg.tx_rn_f, 1, 30, 3)))
            local real_g = (safe_clamp(cfg.tx_real_glyph, 0, 1, 0) >= 0.5)
            if classic and not real_g then
                return draw_classic_glyphs(obj,cfg,idx,num,math_floor(cur_frame/step_f),
                    function(k) return calc_rem(schedule(k)) end)
            end
            local key = tostring(obj.layer or 0) .. "_" .. tostring(obj.effect_id or 1)
            _G._AUL2_BUS = _G._AUL2_BUS or {}
            _G._AUL2_BUS.ta_glyphs = _G._AUL2_BUS.ta_glyphs or {}
            local slot = _G._AUL2_BUS.ta_glyphs[key]
            if not slot or slot.num ~= num then
                slot = { num = num, ready = {} }
                _G._AUL2_BUS.ta_glyphs[key] = slot
            end
            local my_cache = "cache:aul2_ta_rn_" .. key .. "_" .. tostring(idx)
            if not real_g and ow > 0 and oh > 0 then
                pcall(obj.copybuffer, my_cache, "object")
                slot.ready[idx] = true
            end
            if iv > 0.0 then
                if iv > 1.0 or (iv == 1.0 and not classic) then obj.alpha = 0.0; return end
                if real_g then
                    local pool_s = (type(cfg.tx_rn_chars) == "string" and cfg.tx_rn_chars ~= "") and cfg.tx_rn_chars or "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789"
                    local chars_p = {}
                    local ci_p, plen = 1, #pool_s
                    while ci_p <= plen do
                        local b = pool_s:byte(ci_p)
                        local stp = (b >= 0xF0) and 4 or ((b >= 0xE0) and 3 or ((b >= 0xC0) and 2 or 1))
                        chars_p[#chars_p + 1] = pool_s:sub(ci_p, ci_p + stp - 1)
                        ci_p = ci_p + stp
                    end
                    if #chars_p > 0 then
                        local tick_r = math_floor(cur_frame / step_f)
                        local pi = (math_floor(hash01_ext(idx + tick_r * 13, 67, sd) * #chars_p) % #chars_p) + 1
                        local f_rn = (type(cfg.tx_rn_font) == "string" and cfg.tx_rn_font ~= "") and cfg.tx_rn_font or "Meiryo"
                        local c_rn = math_floor(safe_clamp(tonumber(cfg.tx_rn_col), 0, 16777215, 0xffffff))
                        local sz_rn = math_max(16, math_min(512, math_floor(math_max(ow, oh, 48))))
                        if type(obj.setfont) == "function" then
                            pcall(obj.setfont, f_rn, sz_rn, 0, c_rn, 0x000000)
                        end
                        pcall(obj.load, "text", chars_p[pi])
                    end
                elseif num > 1 then
                    local pick = (math_floor(cur_frame / step_f) + idx * 3 + sd) % num
                    if slot.ready[pick] then
                        pcall(obj.copybuffer, "object", "cache:aul2_ta_rn_" .. key .. "_" .. tostring(pick))
                    end
                end
                local dy = safe_clamp(cfg.tx_rn_dy, -1000.0, 1000.0, 32.0)
                local sc0 = safe_clamp(cfg.tx_rn_sc, 0.0, 800.0, 100.0) * 0.01
                local sc = sc0 + (1.0 - sc0) * (1.0 - iv)
                obj.oy = obj.oy + dy * iv * iv
                if classic then
                    obj.zoom = obj.zoom + (sc0-1)*iv*iv
                else
                    obj.sx = (obj.sx or 1.0) * math_max(0.01, sc)
                    obj.sy = (obj.sy or 1.0) * math_max(0.01, sc)
                end
                if safe_clamp(cfg.tx_rn_fade, 0, 1, 1) >= 0.5 then
                    obj.alpha = (obj.alpha or 1.0) * sat01(1.0 - iv * iv)
                end
            end
            return
        elseif mode == 3 then
            -- Bouncy squash-stretch (poyoyon)
            local iv = calc_rem(rank)
            if iv > 0.0 then
                if iv >= 1.0 then obj.alpha = 0.0; return end
                local frc = safe_clamp(cfg.tx_py_frc, 0.0, 8.0, 2.2)
                local amp = safe_clamp(cfg.tx_py_amp, 0.0, 200.0, 100.0) * 0.01
                local pol = math_floor(safe_clamp(cfg.tx_py_pol, 0, 4, 0))
                local bv = poyoyon_eval(iv, frc)
                local px, py = 1.0, 1.0
                if pol == 1 then px, py = 0.0, 1.0
                elseif pol == 2 then px, py = 1.0, 0.0
                elseif pol == 3 then px, py = -1.0, 1.0
                elseif pol == 4 then px, py = 1.0, -1.0 end
                obj.sx = (obj.sx or 1.0) * math_max(0.01, 1.0 - bv * px * amp)
                obj.sy = (obj.sy or 1.0) * math_max(0.01, 1.0 - bv * py * amp)
            end
            return
        elseif mode == 4 then
            -- Stand-up 3D hinge
            local iv = calc_rem(rank)
            if iv > 0.0 then
                if iv >= 1.0 then obj.alpha = 0.0; return end
                local frc = safe_clamp(cfg.tx_su_frc, 0.0, 8.0, 2.0)
                local base_ang = safe_clamp(cfg.tx_su_ang, -180.0, 180.0, 90.0)
                local bv = poyoyon_eval(iv, frc)
                local rad = bv * base_ang * DEG2RAD
                obj.rx = (obj.rx or 0.0) - bv * base_ang
                obj.oy = obj.oy + oh * (1.0 - math_cos(rad)) * 0.5
                obj.oz = obj.oz + oh * math_sin(rad) * 0.5
            end
            return
        elseif mode == 5 then
            -- Bead-chain follow
            local dir_deg = safe_clamp(cfg.tx_bd_dir, -360.0, 360.0, 0.0)
            local spread = safe_clamp(cfg.tx_bd_ang, 0.0, 360.0, 48.0)
            local sp_r = safe_clamp(cfg.tx_bd_sp, 10.0, 300.0, 95.0) * 0.01
            local min_sc = safe_clamp(cfg.tx_bd_min, 20.0, 100.0, 65.0) * 0.01
            local do_rot = (safe_clamp(cfg.tx_bd_rot, 0, 1, 1) >= 0.5)
            local base_step = math_max(ow, oh, 24.0) * sp_r
            local cx, cy = 0.0, 0.0
            local prev_sc = min_sc + (1.0 - min_sc) * hash01_ext(0, 71, sd)
            local my_ang = dir_deg
            local my_sc = prev_sc
            for j = 1, idx do
                local j_sc = min_sc + (1.0 - min_sc) * hash01_ext(j, 71, sd)
                local a_j = dir_deg + (hash01_ext(j, 73, sd) - 0.5) * spread
                local rad = a_j * DEG2RAD
                local dl = base_step * 0.5 * (prev_sc + j_sc)
                cx = cx + math_cos(rad) * dl
                cy = cy + math_sin(rad) * dl
                prev_sc = j_sc
                my_sc = j_sc
                my_ang = a_j
            end
            obj.ox = cx
            obj.oy = cy
            obj.sx = (obj.sx or 1.0) * my_sc
            obj.sy = (obj.sy or 1.0) * my_sc
            if do_rot then
                obj.rz = (obj.rz or 0.0) + my_ang
            end
            return
        elseif mode == 6 then
            -- Trail ribbon along layer's own keyframed XY path
            local use_tm = (safe_clamp(cfg.tx_tr_tm, 0, 1, 1) >= 0.5)
            local pos_r = use_tm and (t / totalt) or (safe_clamp(cfg.tx_tr_pos, 0.0, 100.0, 50.0) * 0.01)
            if cfg.ease then pos_r = sat01(cfg.ease(pos_r)) end
            local tr_sp = safe_clamp(cfg.tx_tr_sp, 0.0, 5.0, 0.12)
            local hide_ends = (safe_clamp(cfg.tx_tr_hid, 0, 1, 1) >= 0.5)
            local ts = pos_r * (totalt + math_max(num - 1, 0) * tr_sp) - idx * tr_sp
            if ts < 0.0 or ts > totalt then
                if hide_ends then obj.alpha = 0.0; return end
                ts = safe_clamp(ts, 0.0, totalt, 0.0)
            end
            local dt = 1.0 / fps
            local bx = safe_clamp(obj.getvalue("x"), -1e6, 1e6, 0.0)
            local by = safe_clamp(obj.getvalue("y"), -1e6, 1e6, 0.0)
            local x0 = safe_clamp(obj.getvalue("x", ts), -1e6, 1e6, bx)
            local y0 = safe_clamp(obj.getvalue("y", ts), -1e6, 1e6, by)
            local x1 = safe_clamp(obj.getvalue("x", math_min(totalt, ts + dt)), -1e6, 1e6, x0)
            local y1 = safe_clamp(obj.getvalue("y", math_min(totalt, ts + dt)), -1e6, 1e6, y0)
            obj.ox = x0 - bx
            obj.oy = y0 - by
            local dx, dy = x1 - x0, y1 - y0
            if math_abs(dx) + math_abs(dy) > 1e-4 then
                obj.rz = (obj.rz or 0.0) + math_atan2(dy, dx) * RAD2DEG
            end
            return
        elseif mode == 7 then
            -- Custom index-order entry
            local seq_s = (type(cfg.tx_cu_seq) == "string") and cfg.tx_cu_seq or ""
            local order_list = {}
            if seq_s:find(",") then
                for tok in seq_s:gmatch("[^,%s]+") do
                    local v = tonumber(tok)
                    if v then order_list[#order_list + 1] = math_floor(v) end
                end
            else
                local clean = seq_s:gsub("%s+", "")
                for p = 1, #clean, 2 do
                    local v = tonumber(clean:sub(p, p + 1))
                    if v then order_list[#order_list + 1] = math_floor(v) end
                end
            end
            local rk_cu = idx
            for pos_k = 1, #order_list do
                if order_list[pos_k] == idx then
                    rk_cu = pos_k - 1
                    break
                end
            end
            local iv = calc_rem(rk_cu)
            if iv > 0.0 then
                if iv >= 1.0 then obj.alpha = 0.0; return end
                local pw = safe_clamp(cfg.tx_cu_pw, 0.5, 5.0, 2.0)
                local p = cfg.ease and iv or iv ^ pw
                obj.ox = obj.ox + safe_clamp(cfg.tx_cu_dx, -2000.0, 2000.0, 0.0) * p
                obj.oy = obj.oy + safe_clamp(cfg.tx_cu_dy, -2000.0, 2000.0, 80.0) * p
                obj.oz = obj.oz + safe_clamp(cfg.tx_cu_dz, -2000.0, 2000.0, 0.0) * p
                obj.rx = (obj.rx or 0.0) + safe_clamp(cfg.tx_cu_rx, -720.0, 720.0, 0.0) * p
                obj.ry = (obj.ry or 0.0) + safe_clamp(cfg.tx_cu_ry, -720.0, 720.0, 0.0) * p
                obj.rz = (obj.rz or 0.0) + safe_clamp(cfg.tx_cu_rz, -720.0, 720.0, -30.0) * p
                local sc0 = safe_clamp(cfg.tx_cu_sc, 0.0, 400.0, 60.0) * 0.01
                local sc = math_max(0.01, sc0 + (1.0 - sc0) * (1.0 - p))
                obj.sx = (obj.sx or 1.0) * sc
                obj.sy = (obj.sy or 1.0) * sc
                if safe_clamp(cfg.tx_cu_fade, 0, 1, 1) >= 0.5 then
                    obj.alpha = (obj.alpha or 1.0) * sat01(1.0 - p)
                end
            end
            return
        elseif mode == 8 then
            -- Line-by-line slicer
            if ow <= 0 or oh <= 0 then return end
            local lsub = math_floor(safe_clamp(cfg.tx_ln_sub, 0, 2, 0))
            if cfg.ease and lsub ~= 0 then t = cfg.ease(t / totalt) * totalt end
            local lcnt = math_max(1, math_floor(safe_clamp(cfg.tx_ln_cnt, 1, 128, 3)))
            local amp = safe_clamp(cfg.tx_ln_amp, 0.0, 1500.0, 180.0)
            local spd = safe_clamp(cfg.tx_ln_spd, 0.1, 10.0, 1.0)
            local sdir_m = math_floor(safe_clamp(cfg.tx_ln_sdir, 0, 2, 0))
            local zamp = safe_clamp(cfg.tx_ln_z, 0.0, 1200.0, 120.0)
            local hw, hh = ow * 0.5, oh * 0.5
            local strip_h = oh / lcnt
            local drawn_q = 0
            obj.effect()
            for li = 0, lcnt - 1 do
                local y0 = -hh + li * strip_h
                local y1 = y0 + strip_h
                local v0, v1 = li / lcnt, (li + 1) / lcnt
                local dx, dy, dz, a_l, sc_l = 0.0, 0.0, 0.0, 1.0, 1.0
                if lsub == 0 then
                    local rk_l = calc_rank6(li, lcnt, ord_v, sd)
                    local tb_l = sync_on and (step_v / math_max(lcnt, 1)) or step_v
                    local t_a = sync_on and (dur_v * (1.0 - rk_l / math_max(lcnt, 1))) or dur_v
                    if math_abs(t_a) < 0.005 then t_a = (t_a < 0.0) and -0.005 or 0.005 end
                    local iv = (t_a < 0.0) and ((t_a - lcnt * tb_l - t + totalt + rk_l * tb_l) / t_a) or ((t_a - t + rk_l * tb_l) / t_a)
                    if iv >= 1.0 then
                        a_l = 0.0
                    elseif iv > 0.0 then
                        local p = cfg.ease and ease_remaining(iv) or iv * iv
                        dy = amp * p
                        dz = zamp * p
                        a_l = sat01(1.0 - p)
                    end
                elseif lsub == 1 then
                    local h0, h1, h2 = hash01_ext(li, 11, sd), hash01_ext(li, 13, sd), hash01_ext(li, 17, sd)
                    dx = (h0 - 0.5) * amp * 2.0 + (h1 - 0.5) * 40.0 * spd * t
                    dy = (h1 - 0.5) * amp * 0.8
                    dz = (h2 - 0.5) * zamp * 2.0
                    sc_l = 0.65 + 0.55 * h0
                else
                    local h0, h1 = hash01_ext(li, 23, sd), hash01_ext(li, 29, sd)
                    local dir_s
                    if sdir_m == 1 then dir_s = 1.0
                    elseif sdir_m == 2 then dir_s = -1.0
                    else dir_s = ((li % 2) == 0) and 1.0 or -1.0 end
                    local span_w = math_max(ow + (obj.screen_w or 1920) * 0.5, amp * 4.0)
                    local u_s = ((t * spd * (0.45 + 0.55 * h0)) % 1.0) - 0.5
                    dx = u_s * span_w * dir_s
                    dz = (h1 - 0.5) * zamp
                end
                if a_l > 1e-3 then
                    local cy = (y0 + y1) * 0.5
                    local hsh = strip_h * 0.5 * sc_l
                    local hsw = hw * sc_l
                    obj.drawpoly({
                        { dx - hsw, cy + dy - hsh, dz, 0.0, v0 },
                        { dx + hsw, cy + dy - hsh, dz, 1.0, v0 },
                        { dx + hsw, cy + dy + hsh, dz, 1.0, v1 },
                        { dx - hsw, cy + dy + hsh, dz, 0.0, v1 },
                    }, 4, a_l)
                    drawn_q = drawn_q + 1
                end
            end
            if drawn_q == 0 then obj.alpha = 0.0 end
            return
        else
            -- Mode 9: 1-axis / arbitrary-angle directional blur entry
            local iv = calc_rem(rank)
            if iv > 0.0 then
                if iv >= 1.0 then obj.alpha = 0.0; return end
                local p = cfg.ease and iv or iv * iv
                local is_v = (safe_clamp(cfg.tx_ax_v, 0, 1, 0) >= 0.5)
                local bpx = p * safe_clamp(cfg.tx_ax_blur, 0.0, 180.0, 54.0)
                local str = 1.0 + p * (safe_clamp(cfg.tx_ax_str, 1.0, 6.0, 2.8) - 1.0)
                local fly = p * safe_clamp(cfg.tx_ax_fly, -2000.0, 2000.0, 0.0)
                local ax_ang = safe_clamp(cfg.tx_ax_ang, -360.0, 360.0, 0.0)
                local use_ang = (math_abs(ax_ang) > 1e-3)
                local rad_ax = use_ang and (ax_ang * DEG2RAD) or (is_v and (math_pi * 0.5) or 0.0)
                if use_ang then
                    local ca, sa = math_cos(rad_ax), math_sin(rad_ax)
                    obj.ox = obj.ox + ca * fly
                    obj.oy = obj.oy + sa * fly
                    local sx_f = 1.0 + (str - 1.0) * math_abs(ca)
                    local sy_f = 1.0 + (str - 1.0) * math_abs(sa)
                    obj.sx = (obj.sx or 1.0) * sx_f
                    obj.sy = (obj.sy or 1.0) * sy_f
                elseif is_v then
                    obj.sy = (obj.sy or 1.0) * str
                    obj.sx = (obj.sx or 1.0) / math_max(0.35, 1.0 + p * 0.65)
                    obj.oy = obj.oy + fly
                else
                    obj.sx = (obj.sx or 1.0) * str
                    obj.sy = (obj.sy or 1.0) / math_max(0.35, 1.0 + p * 0.65)
                    obj.ox = obj.ox + fly
                end
                if safe_clamp(cfg.tx_ax_fade, 0, 1, 1) >= 0.5 then
                    obj.alpha = (obj.alpha or 1.0) * sat01(1.0 - p)
                end
                if has_ps and bpx > 0.4 then
                    local ep = math_floor(math_min(160, math_max(4, bpx * 1.1)))
                    if use_ang then
                        local ex = math_floor(math_max(4, ep * math_abs(math_cos(rad_ax))))
                        local ey = math_floor(math_max(4, ep * math_abs(math_sin(rad_ax))))
                        obj.effect("領域拡張", "左", ex, "右", ex, "上", ey, "下", ey)
                    elseif is_v then
                        obj.effect("領域拡張", "上", ep, "下", ep)
                    else
                        obj.effect("領域拡張", "左", ep, "右", ep)
                    end
                    ow, oh = obj.w or ow, obj.h or oh
                    B.render.pixel(obj,"ps_ta_ext_dirblur@TA定番演出@Aul2Box_Text", "object", "object", {
                        ow, oh, bpx, rad_ax, 0.0, 0.0, 0.0, 0.0
                    }, "copy", "clip")
                end
            end
        end
    end

    local function hash01_fl(i, salt, sd)
        if G and type(G.philox4x32) == "function" then
            return (G.philox4x32(i + 1, sd, salt + 19, 43, 11, 23))
        end
        local v = math_sin(i * 127.1 + salt * 311.7 + sd * 74.7) * 43758.5453123
        return v - math_floor(v)
    end

    local function run_cat_2()
        local mode = math_floor(safe_clamp(cfg.fl_mode, 0, 5, 0))
        local prog = sat01(safe_clamp(cfg.fl_prog, 0.0, 100.0, 100.0) * 0.01)
        local del_w = sat01(safe_clamp(cfg.fl_del, 0.0, 100.0, 0.0) * 0.01)
        local ord_v = math_floor(safe_clamp(cfg.fl_ord, 0, 5, 0))
        local kx = safe_clamp(cfg.fl_kx, -400.0, 400.0, 100.0) * 0.01
        local ky = safe_clamp(cfg.fl_ky, -400.0, 400.0, 100.0) * 0.01
        local i0 = math_floor(safe_clamp(cfg.fl_i0, 0, 500, 0))
        local cnt_w = math_max(1, math_floor(safe_clamp(cfg.fl_cnt, 1, 500, 16)))
        local is_add = (safe_clamp(cfg.fl_add, 0, 1, 1) >= 0.5)
        local sd = math_floor(safe_clamp(cfg.fl_seed, 1, 99999, 505))

        local idx = math_max(0, math_floor(safe_clamp(obj.index, 0, 100000, 0)))
        local raw_num = safe_clamp(obj.num, 0, 100000, 1)
        local num = (raw_num <= 0) and 1 or math_floor(raw_num)
        local ow = safe_clamp(obj.w, 0.0, 16384.0, 0.0)
        local oh = safe_clamp(obj.h, 0.0, 16384.0, 0.0)

        obj.ox = safe_clamp(obj.ox, -1e6, 1e6, 0.0)
        obj.oy = safe_clamp(obj.oy, -1e6, 1e6, 0.0)
        obj.oz = safe_clamp(obj.oz, -1e6, 1e6, 0.0)

        local rank = idx
        if num > 1 then
            if ord_v == 1 then rank = (num - 1) - idx
            elseif ord_v == 2 then rank = math_abs((num - 1) * 0.5 - idx) * 2.0
            elseif ord_v == 3 then rank = hash01_fl(idx, 5, sd) * (num - 1)
            elseif ord_v == 4 then local m = (num - 1) * 0.5; rank = (m - math_abs(m - idx)) * 2.0
            elseif ord_v == 5 then rank = hash01_fl(idx, 9, sd) * (num - 1) end
        end
        local rn = (num > 1) and (rank / (num - 1)) or 0.0
        local span = math_max(0.05, 1.0 - del_w * 0.85)
        local u_loc = sat01((prog - rn * (1.0 - span)) / span)
        local e_loc = cfg.ease and cfg.ease(u_loc) or u_loc * u_loc * (3.0 - 2.0 * u_loc)

        if mode == 0 then
            -- Per-char draggable anchors + kerning (up to 32 anchors + zoom-linked compensation)
            local anc_n = math_min(32, math_max(1, math_min(num, cnt_w)))
            if idx == 0 and type(obj.setanchor) == "function" then
                pcall(function() obj.setanchor("fl_pts", anc_n, "small", "color", 0xfacc15) end)
            end
            local zcomp = (safe_clamp(cfg.fl_zcomp, 0, 1, 0) >= 0.5)
            local z_fac = 1.0
            if zcomp then
                local zv = (type(obj.getvalue) == "function") and safe_clamp(obj.getvalue("zoom"), 1.0, 5000.0, 100.0) or 100.0
                local sx_c = safe_clamp(obj.sx, 0.01, 100.0, 1.0)
                z_fac = math_max(0.05, (zv * 0.01) * sx_c)
            end
            obj.ox = obj.ox * kx * z_fac
            obj.oy = obj.oy * ky * z_fac
            local rel = idx - i0
            if rel >= 0 and rel < anc_n and type(cfg.fl_pts) == "table" then
                local ax = safe_clamp(tonumber(cfg.fl_pts[rel * 2 + 1]), -4000, 4000, obj.ox)
                local ay = safe_clamp(tonumber(cfg.fl_pts[rel * 2 + 2]), -4000, 4000, obj.oy)
                obj.ox = obj.ox + (ax - obj.ox) * e_loc
                obj.oy = obj.oy + (ay - obj.oy) * e_loc
            end
        elseif mode == 1 then
            -- Arithmetic index stepper
            local step_i = idx * e_loc
            local dx = safe_clamp(cfg.fl_dx, -500.0, 500.0, 0.0) * step_i
            local dy = safe_clamp(cfg.fl_dy, -500.0, 500.0, 0.0) * step_i
            local dz = safe_clamp(cfg.fl_dz, -500.0, 500.0, 0.0) * step_i
            local rx = safe_clamp(cfg.fl_rx, -360.0, 360.0, 0.0) * step_i
            local ry = safe_clamp(cfg.fl_ry, -360.0, 360.0, 0.0) * step_i
            local rz = safe_clamp(cfg.fl_rz, -360.0, 360.0, 0.0) * step_i
            local dzm = safe_clamp(cfg.fl_dzm, -100.0, 200.0, 0.0) * 0.01 * step_i
            local dal = safe_clamp(cfg.fl_dal, -100.0, 100.0, 0.0) * 0.01 * step_i
            if is_add then
                obj.ox = obj.ox + dx
                obj.oy = obj.oy + dy
                obj.oz = obj.oz + dz
                obj.rx = (obj.rx or 0.0) + rx
                obj.ry = (obj.ry or 0.0) + ry
                obj.rz = (obj.rz or 0.0) + rz
                obj.sx = (obj.sx or 1.0) * math_max(0.01, 1.0 + dzm)
                obj.sy = (obj.sy or 1.0) * math_max(0.01, 1.0 + dzm)
                obj.alpha = (obj.alpha or 1.0) * sat01(1.0 + dal)
            else
                obj.ox, obj.oy, obj.oz = dx, dy, dz
                obj.rx, obj.ry, obj.rz = rx, ry, rz
                local sc = math_max(0.01, 1.0 + dzm)
                obj.sx, obj.sy = sc, sc
                obj.alpha = sat01(1.0 + dal)
            end
        elseif mode == 2 then
            -- 4-corner / random pivot anchor with position compensation
            local piv = math_floor(safe_clamp(cfg.fl_piv, 0, 5, 0))
            local cid
            if piv == 0 then cid = math_floor(hash01_fl(idx, 23, sd) * 4.0) % 4
            elseif piv == 1 then cid = idx % 4
            else cid = piv - 2 end
            local sx_p = ((cid == 0) or (cid == 2)) and -0.5 or 0.5
            local sy_p = ((cid == 0) or (cid == 1)) and -0.5 or 0.5
            local pcx, pcy = ow * sx_p * e_loc, oh * sy_p * e_loc
            obj.cx = (obj.cx or 0.0) + pcx
            obj.cy = (obj.cy or 0.0) + pcy
            obj.ox = obj.ox + pcx
            obj.oy = obj.oy + pcy
        elseif mode == 3 then
            -- Delayed scalar bus publication
            local slot_id = math_floor(safe_clamp(cfg.fl_slot, 1, 8, 1))
            local va = safe_clamp(cfg.fl_va, -1000.0, 1000.0, 0.0) * e_loc
            local vb = safe_clamp(cfg.fl_vb, -1000.0, 1000.0, 0.0) * e_loc
            local vc = safe_clamp(cfg.fl_vc, -1000.0, 1000.0, 0.0) * e_loc
            _G._AUL2_BUS = _G._AUL2_BUS or {}
            _G._AUL2_BUS.dt = _G._AUL2_BUS.dt or {}
            local f_now = math_floor(safe_clamp(obj.frame, 0, 1e7, 0))
            local st = _G._AUL2_BUS.dt[slot_id]
            if not st or st.frame ~= f_now then
                st = { frame = f_now }
                _G._AUL2_BUS.dt[slot_id] = st
            end
            st[idx] = { a = va, b = vb, c = vc, u = e_loc }
        elseif mode == 4 then
            -- Rigid-group 3D pivot scale/rotation + per-char independent scale/rotation
            local gsc = safe_clamp(cfg.fl_gsc, 5.0, 500.0, 100.0) * 0.01
            local isc = safe_clamp(cfg.fl_isc, 5.0, 500.0, 100.0) * 0.01
            local irz = safe_clamp(cfg.fl_irz, -720.0, 720.0, 0.0)
            local rx_d = safe_clamp(cfg.fl_rx, -360.0, 360.0, 0.0) * e_loc
            local ry_d = safe_clamp(cfg.fl_ry, -360.0, 360.0, 0.0) * e_loc
            local rz_d = safe_clamp(cfg.fl_rz, -360.0, 360.0, 0.0) * e_loc
            local x, y, z = obj.ox * gsc, obj.oy * gsc, obj.oz * gsc
            local cz, sz = math_cos(rz_d * DEG2RAD), math_sin(rz_d * DEG2RAD)
            x, y = x * cz - y * sz, x * sz + y * cz
            local cx, sx = math_cos(rx_d * DEG2RAD), math_sin(rx_d * DEG2RAD)
            y, z = y * cx - z * sx, y * sx + z * cx
            local cy, sy = math_cos(ry_d * DEG2RAD), math_sin(ry_d * DEG2RAD)
            x, z = x * cy + z * sy, -x * sy + z * cy
            obj.ox, obj.oy, obj.oz = x, y, z
            obj.rx = (obj.rx or 0.0) + rx_d
            obj.ry = (obj.ry or 0.0) + ry_d
            obj.rz = (obj.rz or 0.0) + rz_d + irz * e_loc
            local tot_sc = math_max(0.01, gsc * (1.0 + (isc - 1.0) * e_loc))
            obj.sx = (obj.sx or 1.0) * tot_sc
            obj.sy = (obj.sy or 1.0) * tot_sc
        else
            -- Circular / Arc placement
            local rad = safe_clamp(cfg.fl_rad, 10.0, 2000.0, 220.0)
            local span_deg = safe_clamp(cfg.fl_span, -720.0, 720.0, 360.0)
            local ang0_deg = safe_clamp(cfg.fl_ang0, -360.0, 360.0, -90.0)
            local do_tan = (safe_clamp(cfg.fl_tan, 0, 1, 1) >= 0.5)
            local frac = (math_abs(math_abs(span_deg) - 360.0) < 1e-3)
                and (idx / math_max(num, 1))
                or ((num > 1) and (idx / (num - 1)) or 0.5)
            local ang_deg = ang0_deg + frac * span_deg
            local ang_rad = ang_deg * DEG2RAD
            local tx = math_cos(ang_rad) * rad
            local ty = math_sin(ang_rad) * rad
            obj.ox = obj.ox + (tx - obj.ox) * e_loc
            obj.oy = obj.oy + (ty - obj.oy) * e_loc
            if do_tan then
                obj.rz = (obj.rz or 0.0) + (ang_deg + 90.0) * e_loc
            end
        end
    end

    local cat = math_floor(safe_clamp(cfg.ta_cat, 0, 2, 0))
    if cat == 0 then
        run_cat_0()
    elseif cat == 1 then
        run_cat_1()
    else
        run_cat_2()
    end
end

local function grid_random(k,seed)
    local a = math_sin(k*127.1+seed*74.7)*43758.5453123
    return a-math_floor(a)
end
local function grid_phase(nx,ny,order,seed,u,span)
    local low, high
    if order == 2 or order == 3 then
        low = math.sqrt((nx+1)%2+(ny+1)%2)
        high = math.sqrt((nx-1)^2+(ny-1)^2)
    end
    return function(i,j)
        local rank = 0
        if nx*ny > 1 then
            if order == 0 or order == 1 then
                rank = (i+j)/(nx+ny-2)
                if order == 1 then rank = 1-rank end
            elseif order == 2 or order == 3 then
                if high > low then
                    rank = (math.sqrt((2*i-nx+1)^2+(2*j-ny+1)^2)-low)/(high-low)
                    if order == 3 then rank = 1-rank end
                end
            elseif order == 4 then rank = grid_random(i+j*nx+1, seed)
            elseif order == 5 then rank = i/math.max(1,nx-1)
            else rank = j/math.max(1,ny-1) end
        end
        return math.max(0,math.min(1,(u-span*rank)/(1-span)))
    end
end

function B.grid_entry(o, cfg)
    local w, h = o.w, o.h
    if w < 1 or h < 1 then return end
    local u = cfg.progress * 0.01
    if cfg.auto and cfg.auto ~= 0 then
        local t = math.max(0, o.time or 0)
        local remaining = math.max(0, (o.totaltime or 1) - t)
        if cfg.dir == 1 then t = remaining
        elseif cfg.dir == 2 then t = math.min(t, remaining) end
        u = t / math.max(0.01, cfg.duration)
    elseif cfg.dir == 1 then u = 1-u
    elseif cfg.dir == 2 then u = 1-math.abs(2*u-1) end
    if u >= 1 then return end
    local order, span = cfg.order, math_min(.9999, math_max(0, cfg.span * .01))
    local spread = cfg.spread
    local nx,ny = math_min(w,cfg.cols),math_min(h,cfg.rows)
    local key=cfg.ease_parameters
    -- Diagonals need at most 127 distinct timings. Keep that compact path.
    local data,resolved
    if key and order>=2 and cfg.ease then
        data,resolved=motion_batch(o,nx,ny,order,cfg.seed,u,span,
            key[1],key[2],key[3],key[4],key[5],key[6],key[7])
    end
    local ease=resolved or cfg.ease
    local phase=not data and grid_phase(nx,ny,order,cfg.seed,u,span)
    local function offset(i,j)
        if data then return 1-data[1+j*nx+i] end
        local p=phase(i,j)
        return ease and (1-ease(p)) or (1-p)^2
    end
    if nx*ny>=8 and nx<=64 and ny<=64 and raw_type(o.effect)=="function" then
        local timing = not cfg.ease and 0 or (order<=1 and 1 or 2)
        local values = {u,span,order,cfg.seed,spread,cfg.angle,cfg.cone,cfg.x,cfg.y,cfg.z,
            cfg.scale*.01,cfg.aspect*.01,cfg.rx,cfg.ry,cfg.rz,cfg.transparency*.01,timing}
        if timing==1 then
            for d=0,nx+ny-2 do values[18+d]=offset(d,0,nx,ny) end
        elseif timing==2 then
            for j=0,ny-1 do
                for i=0,nx-1 do values[18+j*nx+i]=offset(i,j,nx,ny) end
            end
        end
        if B.render.quads(o,7,values,w,h,nx,ny) then return end
        if timing~=0 then
            offset=function(i,j) return values[18+(timing==1 and i+j or j*nx+i)] end
        end
    end
    B.draw_split_tiles(o, w, h, cfg.cols, function(i, j, nx, ny)
        local r=offset(i,j,nx,ny)
        local dx,dy = cfg.x,cfg.y
        if spread > 0 then
            local angle = (cfg.angle+(grid_random(i+j*nx+1,cfg.seed+173)-.5)*cfg.cone)*DEG2RAD
            dx,dy = dx+spread*math_sin(angle),dy-spread*math_cos(angle)
        end
        return dx*r,dy*r,cfg.z*r,math.max(0,1+(cfg.scale*.01-1)*r),
            cfg.rx*r,cfg.ry*r,cfg.rz*r,math.max(0,math.min(1,1-cfg.transparency*.01*r)),
            math.max(-1,math.min(1,cfg.aspect*.01*r))
    end, cfg.rows)
end

function B.split_entry(obj, cfg)
    obj = B.bind(obj)
    local raw_type   = _G.type
    local math_abs   = math.abs
    local math_atan2 = math.atan2
    local math_cos   = math.cos
    local math_floor = math.floor
    local math_max   = math.max
    local math_min   = math.min
    local math_sin   = math.sin
    local math_sqrt  = math.sqrt
    local DEG2RAD    = math.pi / 180.0

    local function safe_num(v, lo, hi, def)
        if raw_type(v) ~= "number" or not (v >= -1e300 and v <= 1e300) then return def end
        if not (v >= lo) then return lo end
        if not (v <= hi) then return hi end
        return v
    end



    local function h01_sp(a, b, sd)
        local h = ((a % 32749) * 1597 + (b % 32749) * 3571 + (sd % 32749) * 7919) % 32749
        h = (h * h + h * 251 + 17) % 32749
        return h / 32749.0
    end

    local w, h = obj.w, obj.h
    if raw_type(w) ~= "number" or raw_type(h) ~= "number" or not (w >= 1 and h >= 1) then return end

    local mode  = math_floor(safe_num(cfg.sp_mode, 0, 4, 0))
    local dur   = safe_num(cfg.sp_dur, -5.0, 5.0, 0.8)
    local step  = safe_num(cfg.sp_step, 0.0, 5.0, 0.08)
    local n     = math_floor(safe_num(cfg.sp_div, 1, 200, 8))
    local ord   = math_floor(safe_num(cfg.sp_ord, 0, 4, 0))
    local vdir  = (safe_num(cfg.sp_vdir, 0, 1, 0) >= 0.5)
    local vcut  = (safe_num(cfg.sp_vcut, 0, 1, 0) >= 0.5)
    local alt   = (safe_num(cfg.sp_alt, 0, 1, 0) >= 0.5)
    local pwr   = safe_num(cfg.sp_pow, 1.0, 5.0, 2.0)
    local dist_r = safe_num(cfg.sp_dist, 0.0, 400.0, 100.0) * 0.01
    local rot_d = safe_num(cfg.sp_rot, -720.0, 720.0, 180.0)
    local ang_d = safe_num(cfg.sp_ang, -360.0, 360.0, 0.0)
    local scat  = safe_num(cfg.sp_scat, 0.0, 360.0, 60.0)
    local z_off = safe_num(cfg.sp_z, -2000.0, 2000.0, 0.0)
    local asp_w = safe_num(cfg.sp_asp, -100.0, 100.0, 0.0) * 0.01
    local fade  = (safe_num(cfg.sp_fade, 0, 1, 1) >= 0.5)
    local sd    = math_floor(safe_num(cfg.sp_seed, 0, 99999, 1))

    local cur_t = safe_num(obj.time, 0.0, 1e6, 0.0)
    local tot_t = math_max(1e-4, safe_num(obj.totaltime, 1e-4, 1e6, 1.0))
    local frm   = math_floor(safe_num(obj.frame, 0, 1e7, 0))
    local tot_f = math_floor(safe_num(obj.totalframe, 1, 1e7, 60))
    local fps   = safe_num(obj.framerate, 1.0, 240.0, 60.0)

    -- Mode 3: Strobe entry & exit
    if mode == 3 then
        local cad = math_max(1, math_min(30, n))
        local in_f = math_floor(math_abs(dur) * fps + 0.5)
        local out_f = math_floor(step * fps + 0.5)
        local hide = false
        if in_f > 0 and frm <= in_f then
            if alt then
                hide = (h01_sp(math_floor(frm / cad), 19, sd) > (frm / math_max(1, in_f)))
            else
                hide = (math_floor(frm / cad) % 2 == 1)
            end
        end
        if out_f > 0 and (tot_f - frm) <= out_f then
            if alt then
                hide = hide or (h01_sp(math_floor(frm / cad), 29, sd) > ((tot_f - frm) / math_max(1, out_f)))
            else
                hide = hide or (math_floor(frm / cad) % 2 == 0)
            end
        end
        if hide then obj.alpha = 0.0 end
        return
    end

    if math_abs(dur) <= 1e-5 then return end

    local sw = safe_num(obj.screen_w, 64, 16384, w)
    local sh = safe_num(obj.screen_h, 64, 16384, h)
    local hw, hh = w * 0.5, h * 0.5
    local is_exit = (dur < 0.0)
    local abs_dur = math_abs(dur)

    local function order_u(i, total)
        if total <= 1 then return 0.0 end
        local lin = i / (total - 1)
        if ord == 1 then return 1.0 - lin
        elseif ord == 2 then return math_abs(lin - 0.5) * 2.0
        elseif ord == 3 then return 1.0 - math_abs(lin - 0.5) * 2.0
        elseif ord == 4 then return h01_sp(i + 1, 17, sd)
        end
        return lin
    end

    local function eval_r(delay_s, max_delay)
        local r
        if is_exit then
            r = (cur_t - (tot_t - abs_dur - max_delay + delay_s)) / abs_dur
        else
            r = (abs_dur + delay_s - cur_t) / abs_dur
        end
        if r <= 0.0 then return 0.0 end
        if r >= 1.0 then return 1.0 end
        return r ^ pwr
    end

    if mode == 4 then
        local tiles = math_floor(safe_num(cfg.sp_tiles, 1, 64, 8))
        local rows
        if safe_num(cfg.sp_grid, 0, 1, 0) ~= 0 then
            tiles = math_min(w, math_floor(safe_num(cfg.sp_cols, 1, 64, 8) + 0.5))
            rows = math_min(h, math_floor(safe_num(cfg.sp_rows, 1, 64, 5) + 0.5))
        end
        local max_d = step * (math_max(tiles, rows or 1) - 1)
        if (not is_exit and cur_t >= abs_dur + max_d) or (is_exit and cur_t <= tot_t - abs_dur - max_d) then return end
        local dx = safe_num(cfg.sp_dx, -400, 400, 0) * sw * 0.01
        local dy = safe_num(cfg.sp_dy, -400, 400, -100) * sh * 0.01
        local zoom = safe_num(cfg.sp_zoom, 0, 400, 100) * 0.01
        local rx = safe_num(cfg.sp_rx, -720, 720, 0)
        local ry = safe_num(cfg.sp_ry, -720, 720, 0)
        local rz = safe_num(cfg.sp_rz, -720, 720, 0)

        B.draw_split_tiles(obj, w, h, tiles, function(i, j, nx, ny)
            local u = order_u(i+j, nx+ny-1)
            if ord == 4 then u = h01_sp(j*nx+i+1, 53, sd)
            elseif ord == 2 or ord == 3 then
                local x, y = 2*i-nx+1, 2*j-ny+1
                local radius = math_sqrt(x*x+y*y)
                local rmin = math_sqrt((nx+1)%2 + (ny+1)%2)
                local rmax = math_sqrt((nx-1)^2 + (ny-1)^2)
                u = (radius-rmin) / math_max(1e-6, rmax-rmin)
                if ord == 3 and rmax > rmin then u = 1.0-u end
            end
            local r = eval_r(u * max_d, max_d)
            return dx*r, dy*r, z_off*r, 1+(zoom-1)*r, rx*r, ry*r, rz*r, fade and (1-r) or 1
        end, rows)
    elseif mode == 0 then
        -- Slice split entry/exit
        local max_d = step * math_max(0, n - 1)
        local verts, vn = {}, 0
        local drawn = false
        for i = 0, n - 1 do
            local u_ord = order_u(i, n)
            local r = eval_r(u_ord * max_d, max_d)
            local al = fade and (1.0 - r) or 1.0
            if al > 1e-4 then
                local sgn = (alt and (i % 2 == 1)) and -1.0 or 1.0
                local ox = (not vdir) and (sw * dist_r * r * sgn) or 0.0
                local oy = vdir and (sh * dist_r * r * sgn) or 0.0
                local oz = z_off * r
                local x0, y0, x1, y1, u0, v0, u1, v1
                if vcut then
                    u0, u1 = i / n, (i + 1) / n
                    v0, v1 = 0.0, 1.0
                    x0, x1 = -hw + u0 * w + ox, -hw + u1 * w + ox
                    y0, y1 = -hh + oy, hh + oy
                else
                    u0, u1 = 0.0, 1.0
                    v0, v1 = i / n, (i + 1) / n
                    x0, x1 = -hw + ox, hw + ox
                    y0, y1 = -hh + v0 * h + oy, -hh + v1 * h + oy
                end
                if fade then
                    obj.drawpoly({
                        { x0, y0, oz, u0, v0 }, { x1, y0, oz, u1, v0 },
                        { x1, y1, oz, u1, v1 }, { x0, y1, oz, u0, v1 }
                    }, 4, al)
                    drawn = true
                else
                    verts[vn + 1] = { x0, y0, oz, u0, v0 }
                    verts[vn + 2] = { x1, y0, oz, u1, v0 }
                    verts[vn + 3] = { x1, y1, oz, u1, v1 }
                    verts[vn + 4] = { x0, y1, oz, u0, v1 }
                    vn = vn + 4
                end
            end
        end
        if vn >= 4 then B.render.drawpoly(obj,verts, 4, 1.0); drawn = true end
        if not drawn then obj.alpha = 0.0 end
    elseif mode == 1 then
        -- 3D per-strip pivot rotation entry/exit
        local max_d = step * math_max(0, n - 1)
        local verts, vn = {}, 0
        local drawn = false
        for i = 0, n - 1 do
            local u_ord = order_u(i, n)
            local r = eval_r(u_ord * max_d, max_d)
            local al = fade and (1.0 - r) or 1.0
            if al > 1e-4 then
                local sgn = (alt and (i % 2 == 1)) and -1.0 or 1.0
                local rad = rot_d * r * sgn * DEG2RAD
                local ca, sa = math_cos(rad), math_sin(rad)
                local oz = z_off * r
                local q0, q1, q2, q3
                if vcut then
                    local u0, u1 = i / n, (i + 1) / n
                    local x0, x1 = -hw + u0 * w, -hw + u1 * w
                    local xc = (x0 + x1) * 0.5
                    local lx0, lx1 = x0 - xc, x1 - xc
                    local rx0, rz0 = lx0 * ca, lx0 * sa
                    local rx1, rz1 = lx1 * ca, lx1 * sa
                    q0 = { xc + rx0, -hh, oz + rz0, u0, 0.0 }
                    q1 = { xc + rx1, -hh, oz + rz1, u1, 0.0 }
                    q2 = { xc + rx1,  hh, oz + rz1, u1, 1.0 }
                    q3 = { xc + rx0,  hh, oz + rz0, u0, 1.0 }
                else
                    local v0, v1 = i / n, (i + 1) / n
                    local y0, y1 = -hh + v0 * h, -hh + v1 * h
                    local yc = (y0 + y1) * 0.5
                    local ly0, ly1 = y0 - yc, y1 - yc
                    local ry0, rz0 = ly0 * ca, -ly0 * sa
                    local ry1, rz1 = ly1 * ca, -ly1 * sa
                    q0 = { -hw, yc + ry0, oz + rz0, 0.0, v0 }
                    q1 = {  hw, yc + ry0, oz + rz0, 1.0, v0 }
                    q2 = {  hw, yc + ry1, oz + rz1, 1.0, v1 }
                    q3 = { -hw, yc + ry1, oz + rz1, 0.0, v1 }
                end
                if fade then
                    obj.drawpoly({ q0, q1, q2, q3 }, 4, al)
                    drawn = true
                else
                    verts[vn + 1] = q0; verts[vn + 2] = q1; verts[vn + 3] = q2; verts[vn + 4] = q3
                    vn = vn + 4
                end
            end
        end
        if vn >= 4 then B.render.drawpoly(obj,verts, 4, 1.0); drawn = true end
        if not drawn then obj.alpha = 0.0 end
    else
        -- N x N 2D tile grid scatter/vortex entry/exit with per-tile aspect warp
        local gn = math_max(1, math_min(32, n))
        local cw, ch = w / gn, h / gn
        local diag = math_sqrt(sw * sw + sh * sh) * dist_r
        local max_d = (step > 1e-4) and (step * math_min(gn, 16)) or (abs_dur * 0.65)
        local verts, vn = {}, 0
        local drawn = false
        for gy = 0, gn - 1 do
            local v0, v1 = gy / gn, (gy + 1) / gn
            local ty0, ty1 = -hh + v0 * h, -hh + v1 * h
            local yc = (ty0 + ty1) * 0.5
            for gx = 0, gn - 1 do
                local u0, u1 = gx / gn, (gx + 1) / gn
                local tx0, tx1 = -hw + u0 * w, -hw + u1 * w
                local xc = (tx0 + tx1) * 0.5
                local tid = gy * gn + gx
                local du
                if ord == 0 then du = (gx + gy) / math_max(1, (gn - 1) * 2)
                elseif ord == 1 then du = 1.0 - (gx + gy) / math_max(1, (gn - 1) * 2)
                elseif ord == 2 then
                    local nx = (gn > 1) and (gx / (gn - 1) - 0.5) or 0.0
                    local ny = (gn > 1) and (gy / (gn - 1) - 0.5) or 0.0
                    du = math_min(1.0, math_sqrt(nx * nx + ny * ny) * 1.42)
                elseif ord == 3 then
                    local nx = (gn > 1) and (gx / (gn - 1) - 0.5) or 0.0
                    local ny = (gn > 1) and (gy / (gn - 1) - 0.5) or 0.0
                    du = 1.0 - math_min(1.0, math_sqrt(nx * nx + ny * ny) * 1.42)
                else
                    du = h01_sp(tid + 1, 53, sd)
                end
                local r = eval_r(du * max_d, max_d)
                local al = fade and (1.0 - r) or 1.0
                if al > 1e-4 then
                    local bun = (h01_sp(tid + 1, 61, sd) - 0.5) * scat
                    local a_rad = (ang_d + bun) * DEG2RAD
                    local ox = math_sin(a_rad) * diag * r
                    local oy = -math_cos(a_rad) * diag * r
                    local oz = z_off * r
                    local rz_rad = rot_d * r * DEG2RAD
                    local ca, sa = math_cos(rz_rad), math_sin(rz_rad)
                    local sx_t = math_max(0.05, 1.0 + asp_w * r)
                    local sy_t = math_max(0.05, 1.0 - asp_w * r)
                    local hcw, hch = cw * 0.5 * sx_t, ch * 0.5 * sy_t
                    local cx, cy = xc + ox, yc + oy
                    local p0 = { cx + (-hcw * ca + hch * sa), cy + (-hcw * sa - hch * ca), oz, u0, v0 }
                    local p1 = { cx + ( hcw * ca + hch * sa), cy + ( hcw * sa - hch * ca), oz, u1, v0 }
                    local p2 = { cx + ( hcw * ca - hch * sa), cy + ( hcw * sa + hch * ca), oz, u1, v1 }
                    local p3 = { cx + (-hcw * ca - hch * sa), cy + (-hcw * sa + hch * ca), oz, u0, v1 }
                    if fade then
                        obj.drawpoly({ p0, p1, p2, p3 }, 4, al)
                        drawn = true
                    else
                        verts[vn + 1] = p0; verts[vn + 2] = p1; verts[vn + 3] = p2; verts[vn + 4] = p3
                        vn = vn + 4
                    end
                end
            end
        end
        if vn >= 4 then B.render.drawpoly(obj,verts, 4, 1.0); drawn = true end
        if not drawn then obj.alpha = 0.0 end
    end
end

function B.classic_entry(obj, cfg)
    obj = B.bind(obj)
    local raw_type   = _G.type
    local math_abs   = math.abs
    local math_atan2 = math.atan2
    local math_cos   = math.cos
    local math_exp   = math.exp
    local math_floor = math.floor
    local math_max   = math.max
    local math_min   = math.min
    local math_pi    = math.pi
    local math_sin   = math.sin
    local math_sqrt  = math.sqrt
    local DEG2RAD    = math_pi / 180.0
    local TWO_PI     = math_pi * 2.0




    local function safe_clamp(v, lo, hi, def)
        if raw_type(v) ~= "number" or not (v >= -1e300 and v <= 1e300) then return def end
        if not (v >= lo) then return lo end
        if not (v <= hi) then return hi end
        return v
    end
    local function sat01(x)
        if not (x >= 0.0) then return 0.0 end
        if not (x <= 1.0) then return 1.0 end
        return x
    end
    local function smoothstep01(x) local t = sat01(x); return t * t * (3.0 - 2.0 * t) end
    local function hex_rgb01(col)
        local c = math_floor(safe_clamp(tonumber(col), 0, 16777215, 0))
        return (math_floor(c / 65536) % 256) / 255.0, (math_floor(c / 256) % 256) / 255.0, (c % 256) / 255.0
    end
    local function hash01(i, salt, sd)
        if B and raw_type(B.philox4x32) == "function" then return (B.philox4x32(i, salt, sd, 17, 101, 202)) end
        local x = math_sin(i * 127.1 + salt * 311.7 + sd * 74.7) * 43758.5453123
        return x - math_floor(x)
    end
    local function spring_step01(u, freq, zeta, r)
        if B and B.spring and raw_type(B.spring.unit_step) == "function" then return B.spring.unit_step(u, freq, zeta, r, true) end
        local t = sat01(u)
        if t <= 0.0 then return 0.0 end
        if t >= 1.0 then return 1.0 end
        local w = TWO_PI * math_max(freq, 0.2)
        local z = math_max(zeta, 0.05)
        if z < 0.99 then
            local sq = math_sqrt(1.0 - z * z)
            return 1.0 - math_exp(-z * w * t) * (math_cos(w * sq * t) + (z / sq) * math_sin(w * sq * t))
        end
        return 1.0 - math_exp(-w * t) * (1.0 + w * t)
    end

    local w, h = obj.w, obj.h
    if raw_type(w) ~= "number" or raw_type(h) ~= "number" or not (w >= 1 and w <= 8192 and h >= 1 and h <= 8192) then return end

    local cur_t = safe_clamp(obj.time, 0.0, 1e6, 0.0)
    local tot_t = safe_clamp(obj.totaltime, 0.0, 1e6, 1.0)
    local dur   = safe_clamp(cfg.km_dur, 0.05, 10.0, 0.75)
    local dir_m = math_floor(safe_clamp(cfg.km_dir, 0, 2, 0) + 0.5)
    local prog
    if cfg.km_auto ~= 0 then
        local p_in = sat01(cur_t / dur)
        local p_out = (tot_t > 1e-4) and sat01((tot_t - cur_t) / dur) or 1.0
        prog = (dir_m == 0) and p_in or ((dir_m == 1) and p_out or math_min(p_in, p_out))
    else
        local p = safe_clamp(cfg.km_prog, 0.0, 100.0, 45.0) * 0.01
        prog = (dir_m == 1) and (1.0 - p) or ((dir_m == 2) and (1.0 - math_abs(p * 2.0 - 1.0)) or p)
    end

    local pr      = math_floor(safe_clamp(cfg.km_type, 0, 6, 0) + 0.5)
    if cfg.ease and pr < 5 and pr ~= 3 then
        prog = cfg.ease(prog)
        if pr == 0 then prog = sat01(prog) end
        if pr == 4 and tot_t > 0 then cur_t = cfg.ease(cur_t / tot_t) * tot_t end
    end
    local amp     = safe_clamp(cfg.km_amp, 0.0, 400.0, 100.0) * 0.01
    local freq    = safe_clamp(cfg.km_freq, 1.0, 64.0, 8.0)
    local damp    = safe_clamp(cfg.km_damp, 0.05, 2.5, 0.38)
    local ang_deg = safe_clamp(cfg.km_ang, -360.0, 360.0, 0.0)
    local ang_rad = ang_deg * DEG2RAD
    local axis_m  = math_floor(safe_clamp(cfg.km_axis, 0, 3, 0) + 0.5)
    local cr, cg, cb = hex_rgb01(cfg.km_col)
    local glow_v  = safe_clamp(cfg.km_glow, 0.0, 5.0, 1.4)
    local seed_v  = math_floor(safe_clamp(cfg.km_seed, 1, 9999, 101) + 0.5)
    local hw, hh  = w * 0.5, h * 0.5
    local has_ps  = (raw_type(obj.pixelshader) == "function")

    if pr == 5 then
        -- Periodic Looping Transform with Dwell/Wait (loop + wait + double-wait)
        local lp_t   = safe_clamp(cfg.km_lp_t, 0.05, 20.0, 1.0)
        local lp_w   = math_min(safe_clamp(cfg.km_lp_w, 0.0, 20.0, 0.2), lp_t - 1e-4)
        local lp_st  = safe_clamp(cfg.km_lp_st, 0.0, 60.0, 0.0)
        local lp_w2  = (cfg.km_lp_w2 ~= 0)
        local active = math_max(lp_t - lp_w, 1e-4)
        local t_rel  = math_max(cur_t - lp_st, 0.0)
        local r = 0.0
        if not lp_w2 then
            local t0 = t_rel % lp_t
            if t0 <= active and t0 > 0.0 then
                r = cfg.ease and cfg.ease(1.0 - math_abs(2.0 * t0 / active - 1.0)) or math_sin(math_pi * (t0 / active))
            end
        else
            local t1 = t_rel % (2.0 * lp_t)
            local t0 = t_rel % lp_t
            if t1 <= active then
                r = cfg.ease and cfg.ease(t0 / active) or math_sin(math_pi * 0.5 * (t0 / active))
            elseif t1 <= lp_t then
                r = 1.0
            elseif t1 <= (2.0 * lp_t - lp_w) then
                r = 1.0 - (cfg.ease and cfg.ease(t0 / active) or math_sin(math_pi * 0.5 * (t0 / active)))
            else
                r = 0.0
            end
        end
        obj.ox = safe_clamp(obj.ox, -1e5, 1e5, 0.0) + safe_clamp(cfg.km_lp_x, -2000.0, 2000.0, 0.0) * r
        obj.oy = safe_clamp(obj.oy, -1e5, 1e5, 0.0) + safe_clamp(cfg.km_lp_y, -2000.0, 2000.0, 0.0) * r
        obj.oz = safe_clamp(obj.oz, -1e5, 1e5, 0.0) + safe_clamp(cfg.km_lp_z, -2000.0, 2000.0, 0.0) * r
        obj.rx = safe_clamp(obj.rx, -1e5, 1e5, 0.0) + safe_clamp(cfg.km_lp_rx, -720.0, 720.0, 0.0) * r
        obj.ry = safe_clamp(obj.ry, -1e5, 1e5, 0.0) + safe_clamp(cfg.km_lp_ry, -720.0, 720.0, 0.0) * r
        obj.rz = safe_clamp(obj.rz, -1e5, 1e5, 0.0) + safe_clamp(cfg.km_lp_rz, -720.0, 720.0, 0.0) * r
        local zm_mul = math_max(0.01, 1.0 + safe_clamp(cfg.km_lp_zm, -100.0, 800.0, 50.0) * 0.01 * r)
        obj.zoom = safe_clamp(obj.zoom, 0.01, 100.0, 1.0) * zm_mul
        obj.aspect = safe_clamp(safe_clamp(obj.aspect, -0.99, 0.99, 0.0) + safe_clamp(cfg.km_lp_asp, -100.0, 100.0, 0.0) * 0.01 * r, -0.99, 0.99, 0.0)
        return
    elseif pr == 6 then
        -- Deterministic +/-Frame Intro/Outro Fade coupled with Dir-Blur / Zoom+Radial / Mosaic / Monocolor
        local fx_m  = math_floor(safe_clamp(cfg.km_fd_fx, 0, 3, 0) + 0.5)
        local fr_v  = math_floor(safe_clamp(cfg.km_fd_fr, -500, 500, 15) + 0.5)
        local pct   = safe_clamp(cfg.km_fd_pct, 1.0, 100.0, 100.0) * 0.01
        local str_v = safe_clamp(cfg.km_fd_str, 0.0, 1000.0, 80.0)
        local f_ang = safe_clamp(cfg.km_fd_ang, -360.0, 360.0, 0.0) * DEG2RAD
        local f_zm  = safe_clamp(cfg.km_fd_zm, -100.0, 1000.0, 250.0) * 0.01
        local fcr, fcg, fcb = hex_rgb01(cfg.km_fd_col)
        local cur_f = safe_clamp(obj.frame, 0.0, 1e7, 0.0)
        local tot_f = math_max(1.0, safe_clamp(obj.totalframe, 1.0, 1e7, 60.0))
        local t_fd, t_eff = 0.0, 0.0
        local abs_f = math_abs(fr_v)
        if fr_v > 0 and cur_f < abs_f then
            local rem = abs_f - cur_f
            t_fd  = sat01(rem / abs_f)
            t_eff = sat01(rem / math_max(abs_f * pct, 1e-4))
        elseif fr_v < 0 then
            local tail = tot_f - cur_f
            if tail < abs_f then
                local rem = abs_f - tail
                t_fd  = sat01(rem / abs_f)
                t_eff = sat01(rem / math_max(abs_f * pct, 1e-4))
            end
        end
        if cfg.ease then
            t_fd = sat01(cfg.ease(t_fd))
            t_eff = sat01(cfg.ease(t_eff))
        end
        if t_fd > 1e-5 then
            obj.alpha = safe_clamp(obj.alpha, 0.0, 1.0, 1.0) * (1.0 - t_fd)
            if fx_m == 1 then
                obj.zoom = math_max(0.01, safe_clamp(obj.zoom, 0.01, 100.0, 1.0) + f_zm * t_fd)
            end
            if has_ps and t_eff > 1e-5 and str_v > 1e-4 then
                B.render.pixel(obj,"ps_mot_fade_fx@定番登場@Aul2Box_Motion", "object", "object", {
                    w, h, fx_m, str_v * t_eff, f_ang, fcr, fcg, fcb
                }, "copy", "clamp")
            end
        end
        return
    end

    if pr == 0 then
        if has_ps then
            B.render.pixel(obj,"ps_mot_crt_tv@定番登場@Aul2Box_Motion", "object", "object", { w, h, prog, glow_v, cr, cg, cb, math_min(amp, 1.0) }, "copy", "clamp")
        else
            local sx = math_max(smoothstep01(prog / 0.42), 0.01)
            local sy = math_max(smoothstep01((prog - 0.36) / 0.60), 0.01)
            obj.drawpoly({ { -hw * sx, -hh * sy, 0, 0, 0 }, { hw * sx, -hh * sy, 0, 1, 0 }, { hw * sx, hh * sy, 0, 1, 1 }, { -hw * sx, hh * sy, 0, 0, 1 } }, 4, sat01(prog * 2.5))
        end
    elseif pr == 1 then
        local sp_f = math_max(0.8, freq * 0.35)
        local s_main = spring_step01(prog, sp_f, damp, 0.35)
        local s_sq = spring_step01(prog, sp_f * 1.15, math_max(damp * 0.72, 0.08), -0.45)
        local st = 1.0 + (s_sq - s_main) * 0.55 * amp
        local sx, sy = math_max(0.01, s_main * st), math_max(0.01, s_main / math_max(st, 0.25))
        if axis_m == 1 then sx, sy = sy, sx
        elseif axis_m == 2 then
            local blend = 0.5 - 0.5 * math_cos(TWO_PI * sp_f * prog)
            sx, sy = sx + (sy-sx)*blend, sy + (sx-sy)*blend
        elseif axis_m == 3 then sy = sx end
        local sl = (1.0 - s_main) * (math_min(w, h) * 0.35 * amp)
        local ox, oy = math_cos(ang_rad) * sl, math_sin(ang_rad) * sl
        obj.drawpoly({ { ox - hw * sx, oy - hh * sy, 0, 0, 0 }, { ox + hw * sx, oy - hh * sy, 0, 1, 0 }, { ox + hw * sx, oy + hh * sy, 0, 1, 1 }, { ox - hw * sx, oy + hh * sy, 0, 0, 1 } }, 4, sat01(prog * 4.0))
    elseif pr == 2 then
        local e = cfg.ease and prog or smoothstep01(prog)
        local env = math_sin(e * math_pi)
        local st, cp = 1.0 + env * 1.45 * amp, 1.0 / math_max(1.0 + env * 0.45 * amp, 0.2)
        local sx, sy = e * st, e * cp
        if axis_m == 1 then sx, sy = e * cp, e * st
        elseif axis_m == 2 then
            sx, sy = sx + (sy-sx)*e, sy + (sx-sy)*e
        elseif axis_m == 3 then sy = sx end
        local sh = (1.0 - e) * (w * 0.65 * amp)
        local ox, oy = -math_cos(ang_rad) * sh, -math_sin(ang_rad) * sh
        obj.drawpoly({ { ox - hw * sx, oy - hh * sy, 0, 0, 0 }, { ox + hw * sx, oy - hh * sy, 0, 1, 0 }, { ox + hw * sx, oy + hh * sy, 0, 1, 1 }, { ox - hw * sx, oy + hh * sy, 0, 0, 1 } }, 4, sat01(prog * 3.0))
    elseif pr == 3 then
        local n = math_max(2, math_min(64, math_floor(freq + 0.5)))
        local horiz = (axis_m == 0 or axis_m == 2)
        local verts, vn = {}, 0
        local slide_dist = (horiz and w or h) * 0.85 * amp
        if cfg.km_cut == 1 or cfg.km_cut == 2 then
            if prog >= 1.0 then return end
            local rows
            if cfg.km_cut == 2 then
                n = math_floor(freq + 0.5)
                rows = math_floor(safe_clamp(cfg.km_rows, 1, 64, 5) + 0.5)
            end
            local dx = safe_clamp(cfg.km_tile_x, -4000, 4000, 0)
            local dy = safe_clamp(cfg.km_tile_y, -4000, 4000, 0)
            local dz = safe_clamp(cfg.km_tile_z, -4000, 4000, 0)
            local zoom = safe_clamp(cfg.km_tile_zoom, 0, 400, 100) * 0.01
            local aspect = safe_clamp(cfg.km_tile_asp, -100, 100, 0) * 0.01
            local rx = safe_clamp(cfg.km_tile_rx, -720, 720, 0)
            local ry = safe_clamp(cfg.km_tile_ry, -720, 720, 0)
            local rot = safe_clamp(cfg.km_tile_rot, -720, 720, 0)
            B.draw_split_tiles(obj, w, h, n, function(i, j, nx, ny)
                local delay = hash01(j * nx + i, 81, seed_v) * 0.45
                if axis_m == 3 then
                    local x, y = (i + 0.5) / nx - 0.5, (j + 0.5) / ny - 0.5
                    delay = math_sqrt(x*x + y*y) * 0.64
                end
                local p = sat01((prog - delay) / (1.0 - delay))
                local r = cfg.ease and (1.0 - cfg.ease(p)) or (1.0 - p) ^ 3
                local sign = (axis_m == 2 and (i+j) % 2 == 1) and -1.0 or 1.0
                local d = slide_dist * r * sign
                return (horiz and d or 0) + dx*r, (horiz and 0 or d) + dy*r, dz*r,
                    1 + (zoom-1)*r, rx*r, ry*r, rot*r, 1-r, aspect*r
            end, rows)
            return
        end
        for i = 0, n - 1 do
            local u_idx = (n > 1) and (i / (n - 1)) or 0.0
            local delay = (axis_m == 3) and (math_abs(u_idx - 0.5) * 0.9) or (u_idx * 0.45)
            local lp = sat01((prog - delay) / math_max(1.0 - delay, 0.15))
            local e = cfg.ease and cfg.ease(lp) or 1.0 - (1.0 - lp) * (1.0 - lp) * (1.0 - lp)
            local off = (1.0 - e) * slide_dist * ((axis_m == 2 and (i % 2 == 1)) and -1.0 or 1.0)
            if lp > 1e-4 then
                if horiz then
                    local v0, v1 = i / n, (i + 1) / n
                    local y0, y1 = -hh + v0 * h, -hh + v1 * h
                    verts[vn + 1] = { -hw + off, y0, 0, 0, v0 }; verts[vn + 2] = { hw + off, y0, 0, 1, v0 }
                    verts[vn + 3] = { hw + off, y1, 0, 1, v1 }; verts[vn + 4] = { -hw + off, y1, 0, 0, v1 }
                else
                    local u0, u1 = i / n, (i + 1) / n
                    local x0, x1 = -hw + u0 * w, -hw + u1 * w
                    verts[vn + 1] = { x0, -hh + off, 0, u0, 0 }; verts[vn + 2] = { x1, -hh + off, 0, u1, 0 }
                    verts[vn + 3] = { x1, hh + off, 0, u1, 1 }; verts[vn + 4] = { x0, hh + off, 0, u0, 1 }
                end
                vn = vn + 4
            end
        end
        if vn >= 4 then B.render.drawpoly(obj,verts, 4, 1.0) else obj.alpha = 0.0; return end
    else
        local step_fps = math_max(1.0, math_min(60.0, freq))
        local step_idx = math_floor(cur_t * step_fps + 0.0001) + math_floor(safe_clamp(obj.index, 0, 10000, 0)) * 31
        obj.ox = safe_clamp(obj.ox, -1e5, 1e5, 0.0) + (hash01(step_idx, 1, seed_v) * 2.0 - 1.0) * 26.0 * amp * prog
        obj.oy = safe_clamp(obj.oy, -1e5, 1e5, 0.0) + (hash01(step_idx, 2, seed_v) * 2.0 - 1.0) * 26.0 * amp * prog
        obj.rz = safe_clamp(obj.rz, -1e5, 1e5, 0.0) + (hash01(step_idx, 3, seed_v) * 2.0 - 1.0) * 14.0 * amp * prog + ang_deg * (1.0 - prog)
        obj.zoom = safe_clamp(obj.zoom, 0.01, 100.0, 1.0) * math_max(0.05, 1.0 + (hash01(step_idx, 4, seed_v) * 2.0 - 1.0) * 0.14 * amp * prog)
    end
end

-- Source-space pieces are cached independently of the timeline. Opposite
-- sides of a jigsaw boundary share the same samples in reverse order.
do
    local tabs = {
        {.39,0},{.425,.03},{.40,.09},{.405,.14},{.44,.18},{.5,.195},
        {.56,.18},{.595,.14},{.60,.09},{.575,.03},{.61,0}
    }
    local last_key, last_pieces
    -- Tile in lattice space. Inset before clipping so the canvas edge remains flush.
    local function tessellate(w,h,nx,ny,pattern,tilt,gap,brick,piece)
        local cs,sn = math.cos(tilt),math.sin(tilt)
        local hw,hh = w*.5,h*.5
        local rw,rh = math.abs(hw*cs)+math.abs(hh*sn), math.abs(hw*sn)+math.abs(hh*cs)
        local dx,dy = 2*rw/nx,2*rh/ny
        local function tile(x,y,outline,inradius)
            local k=1-gap/(2*inradius)
            if k<=0 then return end
            local cell={}
            for i,p in ipairs(outline) do
                local u,v=x+p[1]*k,y+p[2]*k
                cell[i]={hw+cs*u-sn*v,hh+sn*u+cs*v}
            end
            cell=B.clip_polygon_halfplane(cell,0,0,w,0)
            cell=B.clip_polygon_halfplane(cell,w,0,w,h)
            cell=B.clip_polygon_halfplane(cell,w,h,0,h)
            cell=B.clip_polygon_halfplane(cell,0,h,0,0)
            local clean={}
            for i,p in ipairs(cell) do
                local q=cell[i%#cell+1]
                if (p[1]-q[1])^2+(p[2]-q[2])^2>1e-12 then
                    clean[#clean+1]={clamp(p[1],0,w),clamp(p[2],0,h)}
                end
            end
            if #clean>=3 then piece(clean) end
        end
        local a,b=dx*.5,dy*.5
        if pattern==0 then
            local r=dx*dy/(dx+2*math.sqrt(a*a+dy*dy))
            local down={{-a,-r},{a,-r},{0,dy-r}}
            local up={{0,r-dy},{a,r},{-a,r}}
            for j=0,ny-1 do
                local y=j*dy-rh
                for i=-1,nx do
                    local x=(i+(j%2)*.5)*dx-rw
                    tile(x+a,y+r,down,r)
                    tile(x,y+dy-r,up,r)
                end
            end
        elseif pattern==1 then
            local t=dy/3
            local hex={{0,-2*t},{a,-t},{a,t},{0,2*t},{-a,t},{-a,-t}}
            local r=2*t*a/math.sqrt(a*a+t*t)
            for j=-1,ny do
                for i=-1,nx do tile((i+.5+(j%2)*.5)*dx-rw,(j+.5)*dy-rh,hex,r) end
            end
        elseif pattern==2 then
            local diamond={{0,-b},{a,0},{0,b},{-a,0}}
            local r=a*b/math.sqrt(a*a+b*b)
            for j=0,2*ny do
                for i=0,nx do tile((i+(j%2)*.5)*dx-rw,j*b-rh,diamond,r) end
            end
        else
            local x,y=a-gap*.5,b-gap*.5
            if x<=0 or y<=0 then return end
            local rect={{-x,-y},{x,-y},{x,y},{-x,y}}
            for j=0,ny-1 do
                for i=-1,nx do tile((i+.5+(j%2)*brick)*dx-rw,(j+.5)*dy-rh,rect,math.huge) end
            end
        end
    end

    function B.split_geometry(w,h,kind,nx,ny,seed,options)
        local opt = options or {}
        local diagonal = kind==3 and opt.diagonal or 0
        local pack = (kind==3 or (kind>=7 and kind<=12)) and (opt.pack or 0) or 0
        local scale = kind>=7 and (opt.size or 100)*.01 or 1
        local radial = kind==10 or kind==11
        local sides = radial and math.floor((opt.sides or 5)+.5) or 5
        local angle = radial and math.rad(opt.angle or 0) or 0
        local inner = kind==10 and (opt.inner or 45)*.01 or .45
        local corner = kind==12 and (opt.corner or 28)*.01 or .28
        nx,ny = math.min(nx,w),math.min(ny,h)
        if kind == 1 then ny = 1 elseif kind == 2 then nx = 1 end
        local pattern,tilt,gap,brick=opt.pattern or 0, math.rad(opt.tilt or 0),opt.gap or 0,(opt.brick or 50)*.01
        local key = table.concat({w,h,kind,nx,ny,seed,diagonal,pack,scale,sides,angle,inner,corner,pattern,tilt,gap,brick},":")
        if key == last_key then return last_pieces end
        local pieces = {}
        local function clip_to_canvas(poly)
            local cell = B.clip_polygon_halfplane(poly,0,0,w,0)
            cell = B.clip_polygon_halfplane(cell,w,0,w,h)
            cell = B.clip_polygon_halfplane(cell,w,h,0,h)
            cell = B.clip_polygon_halfplane(cell,0,h,0,0)
            local clean = {}
            for i,p in ipairs(cell) do
                local q = cell[i%#cell+1]
                if (p[1]-q[1])^2+(p[2]-q[2])^2>1e-8 then
                    clean[#clean+1] = {clamp(p[1],0,w),clamp(p[2],0,h)}
                end
            end
            return clean
        end
        local function piece(points)
            local x0,y0,x1,y1 = w,h,0,0
            local xy = {}
            for k,p in ipairs(points) do
                x0,y0 = math.min(x0,p[1]),math.min(y0,p[2])
                x1,y1 = math.max(x1,p[1]),math.max(y1,p[2])
                xy[2*k-1],xy[2*k] = p[1],p[2]
            end
            x0,y0 = math.floor(x0),math.floor(y0)
            x1,y1 = math.ceil(x1),math.ceil(y1)
            if x0>=x1 or y0>=y1 then return end
            local cx,cy = (x0+x1)*.5,(y0+y1)*.5
            local verts = {}
            for i,k in ipairs(B.earcut(xy)) do
                local x,y = points[k][1],points[k][2]
                verts[i] = {x-cx,y-cy,0,x/w,y/h}
            end
            if #verts>0 then
                local dx,dy = 0,0
                if kind==3 then
                    -- Triangles share crops or get clipped at canvas edges; compute exact area-weighted centroid.
                    local area2, sx, sy = 0, 0, 0
                    for i=1,#verts,3 do
                        local a,b,c = verts[i],verts[i+1],verts[i+2]
                        local ta = math.abs((b[1]-a[1])*(c[2]-a[2])-(c[1]-a[1])*(b[2]-a[2]))
                        area2 = area2 + ta
                        sx = sx + ta*(a[1]+b[1]+c[1])/3
                        sy = sy + ta*(a[2]+b[2]+c[2])/3
                    end
                    if area2 > 1e-8 then
                        dx, dy = sx/area2, sy/area2
                    else
                        dx = (verts[1][1]+verts[2][1]+verts[3][1])/3
                        dy = (verts[1][2]+verts[2][2]+verts[3][2])/3
                    end
                end
                pieces[#pieces+1] = {x=cx-w*.5,y=cy-h*.5,dx=dx,dy=dy,w=x1-x0,h=y1-y0,verts=verts}
            end
        end
        local function outline_points(cx,cy,rx,ry)
            local r = math.min(rx,ry)
            local pts = {}
            if kind==12 then
                local cr = r*corner
                local steps = math.max(2,math.min(64,math.ceil(math.pi*.25*math.sqrt(2*cr))))
                for k=0,3 do
                    local x = (k==0 or k==3) and rx-cr or cr-rx
                    local y = k<2 and ry-cr or cr-ry
                    for j=0,steps do
                        local t = (k+j/steps)*math.pi*.5
                        pts[#pts+1] = {cx+x+cr*math.cos(t),cy+y+cr*math.sin(t)}
                    end
                end
            else
                if kind~=8 and kind~=9 then rx,ry=r,r end
                local n = sides
                if kind==7 or kind==8 then
                    -- Bound the chord error to about a quarter pixel at normal sizes.
                    n = 4*math.max(4,math.min(64,math.ceil(math.pi*.25*math.sqrt(2*math.max(rx,ry)))))
                elseif kind==9 then n=4
                elseif kind==10 then n=2*sides end
                for j=0,n-1 do
                    local t = j*2*math.pi/n+angle
                    local q = kind==10 and j%2==1 and inner or 1
                    pts[#pts+1] = {cx+rx*q*math.sin(t),cy-ry*q*math.cos(t)}
                end
            end
            return pts
        end
        -- Radial outlines are star-shaped, so one triangle fan is enough when unclipped.
        local function cutout_center(cx,cy,cell_w,cell_h,clip_edges)
            local rx,ry = cell_w*.5*scale,cell_h*.5*scale
            local r = math.min(rx,ry)
            local ex,ey = (kind==8 or kind==9 or kind==12) and rx or r, (kind==8 or kind==9 or kind==12) and ry or r
            if clip_edges and (cx-ex<0 or cx+ex>w or cy-ey<0 or cy+ey>h) then
                local clean = clip_to_canvas(outline_points(cx,cy,rx,ry))
                if #clean>=3 then piece(clean) end
                return
            end
            local bx0,by0 = math.floor(cx-cell_w*.5),math.floor(cy-cell_h*.5)
            local bx1,by1 = math.ceil(cx+cell_w*.5),math.ceil(cy+cell_h*.5)
            if clip_edges then
                bx0,by0 = math.max(0,math.floor(cx-ex)),math.max(0,math.floor(cy-ey))
                bx1,by1 = math.min(w,math.ceil(cx+ex)),math.min(h,math.ceil(cy+ey))
            end
            local pw,ph = math.max(1,bx1-bx0),math.max(1,by1-by0)
            local pcx,pcy = (bx0+bx1)*.5,(by0+by1)*.5
            local verts = {}
            local center = {cx-pcx,cy-pcy,0,cx/w,cy/h}
            local first,last
            local function point(x,y)
                local v = {cx+x-pcx,cy+y-pcy,0,(cx+x)/w,(cy+y)/h}
                if last then
                    local n = #verts
                    verts[n+1],verts[n+2],verts[n+3] = center,last,v
                else
                    first = v
                end
                last = v
            end
            if kind==12 then
                local cr = r*corner
                local steps = math.max(2,math.min(64,math.ceil(math.pi*.25*math.sqrt(2*cr))))
                for k=0,3 do
                    local x = (k==0 or k==3) and rx-cr or cr-rx
                    local y = k<2 and ry-cr or cr-ry
                    for j=0,steps do
                        local t = (k+j/steps)*math.pi*.5
                        point(x+cr*math.cos(t),y+cr*math.sin(t))
                    end
                end
            else
                if kind~=8 and kind~=9 then rx,ry=r,r end
                local n = sides
                if kind==7 or kind==8 then
                    -- Bound the chord error to about a quarter pixel at normal sizes.
                    n = 4*math.max(4,math.min(64,math.ceil(math.pi*.25*math.sqrt(2*math.max(rx,ry)))))
                elseif kind==9 then n=4
                elseif kind==10 then n=2*sides end
                for j=0,n-1 do
                    local t = j*2*math.pi/n+angle
                    local q = kind==10 and j%2==1 and inner or 1
                    point(rx*q*math.sin(t),-ry*q*math.cos(t))
                end
            end
            local n = #verts
            verts[n+1],verts[n+2],verts[n+3] = center,last,first
            pieces[#pieces+1] = {x=pcx-w*.5,y=pcy-h*.5,dx=cx-pcx,dy=cy-pcy,w=pw,h=ph,verts=verts}
        end
        local function cutout(x0,y0,x1,y1)
            cutout_center((x0+x1)*.5,(y0+y1)*.5,x1-x0,y1-y0,scale>1.0)
        end
        local function rand(i,j)
            local v = math.sin(i*127.1+j*311.7+seed*74.7)*43758.5453123
            return v-math.floor(v)
        end
        if kind==13 then
            tessellate(w,h,nx,ny,pattern,tilt,gap,brick,piece)
        elseif kind==3 and pack==1 then
            -- Halftone-style equilateral interlocking triangular tessellation (true 60-degree pitch, zero gaps).
            local side = w / nx
            local row_h = side * 0.8660254037844386
            local rows = math.max(1, math.ceil(h / row_h))
            local y_off = (h - rows * row_h) * 0.5
            for j = 0, rows - 1 do
                local y0 = y_off + j * row_h
                local y1 = y0 + row_h
                local shift = (j % 2 == 1) and (-0.5 * side) or 0.0
                for i = -1, nx do
                    local x = i * side + shift
                    local up = clip_to_canvas({{x + 0.5 * side, y0}, {x + side, y1}, {x, y1}})
                    if #up >= 3 then piece(up) end
                    local dn = clip_to_canvas({{x + 0.5 * side, y0}, {x + 1.5 * side, y0}, {x + side, y1}})
                    if #dn >= 3 then piece(dn) end
                end
            end
        elseif kind>=7 and kind<=12 and pack==1 then
            -- Halftone-style hexagonal close-packing (staggered 60-degree lattice, uniform tangent spacing).
            local cell_w = w / nx
            local cell_h = (kind == 8) and (h / ny) or cell_w
            local row_step = cell_h * 0.8660254037844386
            local ex = cell_w * 0.5 * scale
            local ey = cell_h * 0.5 * scale
            local half_rows = math.ceil((h * 0.5 + ey) / row_step)
            local x_origin = (nx % 2 == 0) and 0.5 or 0.0
            for j = -half_rows, half_rows do
                local cy = h * 0.5 + j * row_step
                if cy + ey > 0.5 and cy - ey < h - 0.5 then
                    local row_shift = (j % 2 ~= 0) and 0.5 or 0.0
                    local i_min = math.floor((-w * 0.5 - ex) / cell_w - x_origin - row_shift)
                    local i_max = math.ceil((w * 0.5 + ex) / cell_w - x_origin - row_shift)
                    for i = i_min, i_max do
                        local cx = w * 0.5 + (i + x_origin + row_shift) * cell_w
                        if cx + ex > 0.5 and cx - ex < w - 0.5 then
                            cutout_center(cx, cy, cell_w, cell_h, true)
                        end
                    end
                end
            end
        elseif kind==5 or kind==6 then
            local sites = {}
            for j=0,ny-1 do
                for i=0,nx-1 do
                    local x,y = i+.5,j+.5
                    if kind==5 then
                        x,y = i+.1+.8*rand(i,j),j+.1+.8*rand(i+999,j)
                    else
                        x = x + ((j%2)-.5)*.5
                    end
                    sites[#sites+1] = {x*w/nx,y*h/ny}
                end
            end
            for i,a in ipairs(sites) do
                local cell = {{0,0},{w,0},{w,h},{0,h}}
                for j,b in ipairs(sites) do
                    if i~=j then
                        local mx,my = (a[1]+b[1])*.5,(a[2]+b[2])*.5
                        cell = B.clip_polygon_halfplane(cell,mx,my,mx+a[2]-b[2],my+b[1]-a[1])
                    end
                end
                piece(cell)
            end
        else
            local span = math.min(math.floor(w/nx),math.floor(h/ny))
            for j=0,ny-1 do
                for i=0,nx-1 do
                    local x0,x1 = math.floor(i*w/nx),math.floor((i+1)*w/nx)
                    local y0,y1 = math.floor(j*h/ny),math.floor((j+1)*h/ny)
                    local a,b,c,d = {x0,y0},{x1,y0},{x1,y1},{x0,y1}
                    if kind>=7 then
                        cutout(x0,y0,x1,y1)
                    elseif kind==3 then
                        if diagonal==1 or (diagonal==0 and (i+j)%2==0) then piece({a,b,c}); piece({a,c,d})
                        else piece({a,b,d}); piece({b,c,d}) end
                    elseif kind==4 then
                        local pts = {}
                        local function edge(p,q,reverse,inner,sign)
                            pts[#pts+1] = reverse and q or p
                            if not inner then return end
                            for k=1,#tabs do
                                local tab = tabs[reverse and (#tabs+1-k) or k]
                                local delta = span*tab[2]*(sign<.5 and -1 or 1)
                                pts[#pts+1] = {
                                    p[1]+(q[1]-p[1])*tab[1]+(p[1]==q[1] and delta or 0),
                                    p[2]+(q[2]-p[2])*tab[1]+(p[2]==q[2] and delta or 0)
                                }
                            end
                        end
                        edge(a,b,false,j>0,rand(i,j))
                        edge(b,c,false,i+1<nx,rand(i+1000,j))
                        edge(d,c,true,j+1<ny,rand(i,j+1))
                        edge(a,d,true,i>0,rand(i+999,j))
                        piece(pts)
                    else
                        piece({a,b,c,d})
                    end
                end
            end
        end
        last_key,last_pieces = key,pieces
        return pieces
    end

    -- Sample once before multiobject changes the source. Geometry is cached
    -- independently of time and must not acquire per-frame transforms.
    local function card_dance(o,pieces,w,h,d)
        if not d or not d.mode or d.mode==0 or d.amount==0 then return end
        local mode,source=d.mode,d.mode==3 and d.layer or d.file
        local mapped=mode==3 or mode==4
        local save="cache:aul2_card_"..tostring(o.effect_id or 0)
        if mapped then
            if not source or source=="" or (mode==3 and (source==o.layer or source==o.effect_layer)) then return end
            if not o.copybuffer(save,"object") then return end
            if not B.load_material(o,source) then o.copybuffer("object",save) return end
        end
        local time=tonumber(o.time) or 0
        local band={}
        if mode==6 then
            for i=1,3 do band[i]=B.frame_audio_level(o,i+1,0) end
        elseif mode==7 then
            band[1]=B.frame_audio_level(o,5,0)
            if band[1]==0 and not B.media_tempo(o,0) then band[1]=B.frame_audio_level(o,5,1) end
        end
        local function transforms()
            local out={}
            local mw,mh=o.w,o.h
            if (mapped or mode==2) and o.pixeloption then o.pixeloption("get","object") end
            for i,p in ipairs(pieces) do
                local u=clamp(.5+(p.x+p.dx)/w,0,1)
                local v=clamp(.5+(p.y+p.dy)/h,0,1)
                local rank=(i-1)/math.max(1,#pieces-1)
                if d.delay<0 then rank=1-rank end
                local t=time-rank*math.abs(d.delay)
                local amount=d.amount*.01
                if t<0 then amount=0
                elseif d.ramp>0 then
                    local r=math.min(1,t/d.ramp)
                    amount=amount*(d.ease==0 and r or B.motion_ease(o,r,1,d.ease))
                end
                local x,y,z,m
                if mode==1 then
                    m=math.sin(2*math.pi*(d.speed*t-d.freq*(u+.5*v))+math.rad(d.phase))
                elseif mode==5 then
                    m=clamp(2*B.fbm3(d.freq*u,d.freq*v,d.speed*t,4),-1,1)
                elseif mode==6 then
                    local k=math.min(2,math.floor(3*u))
                    m=band[k+1]
                elseif mode==7 then m=band[1]
                else
                    local c,a=o.getpixel(math.min(mw-1,math.floor(u*mw)),math.min(mh-1,math.floor(v*mh)),"col")
                    if type(c)~="number" then return end
                    local s=(a or 1)/255
                    local r,g,b=math.floor(c/65536)%256*s,math.floor(c/256)%256*s,c%256*s
                    m=.2126*r+.7152*g+.0722*b
                    if d.rgb==1 or d.rgb==true then x,y,z=r,g,b end
                end
                x,y,z=(x or m)*amount,(y or m)*amount,(z or m)*amount
                local mag=math.abs(m*amount)*.01
                out[i]={x=x*d.x,y=y*d.y,z=z*d.z,rx=x*d.rx,ry=y*d.ry,rz=z*d.rz,
                        scale=math.max(0,1+d.zoom*mag),alpha=clamp(1-d.fade*mag,0,1)}
            end
            return out
        end
        local ok,rows=pcall(transforms)
        if mapped then assert(o.copybuffer("object",save),"Cannot restore card source") end
        if ok then return rows end
    end

    local function card_vertices(p,r,spacing)
        local sx,cx=math.sin(math.rad(r.rx)),math.cos(math.rad(r.rx))
        local sy,cy=math.sin(math.rad(r.ry)),math.cos(math.rad(r.ry))
        local sz,cz=math.sin(math.rad(r.rz)),math.cos(math.rad(r.rz))
        local ox,oy=(p.x+p.dx)*spacing+r.x,(p.y+p.dy)*spacing+r.y
        local verts={}
        for i,v in ipairs(p.verts) do
            local x,y=(v[1]-p.dx)*r.scale,(v[2]-p.dy)*r.scale
            local z=y*sx
            y=y*cx
            x,z=x*cy+z*sy,z*cy-x*sy
            verts[i]={ox+x*cz-y*sz,oy+x*sz+y*cz,r.z+z,v[4],v[5]}
        end
        return verts
    end

    function B.split_objects(o,kind,nx,ny,seed,spacing,options)
        o = B.bind(o)
        if o.w<1 or o.h<1 then return end
        local w,h = o.w,o.h
        local filter = o.getinfo("filter")
        local tw,th = w,h
        if not filter then
            -- Align the source pixel centers before cutting independent objects.
            local max_w,max_h = o.getinfo("image_max")
            if w<max_w then tw=w+(w-o.screen_w)%2 end
            if h<max_h then th=h+(h-o.screen_h)%2 end
        end
        local pieces = B.split_geometry(tw,th,kind,math.min(w,nx),math.min(h,ny),seed,options)
        if #pieces==0 then
            if kind==13 then o.alpha=0 end
            return
        end
        local dance=card_dance(o,pieces,tw,th,options and options.dance)
        if not dance and #pieces==1 and kind<7 then return end
        local quality=options and options.aa or 0
        local factor=kind>=3 and (quality==2 and 4 or quality==1 and 2 or 1) or 1
        local solid=(kind<7 and spacing==1) or (kind==13 and (options.gap or 0)==0)
        if solid and not dance then factor=1 end
        local maxw,maxh=o.getinfo("image_max")
        local function render(verts,width,height)
            local n=factor
            while n>1 and (width*n>(maxw or 8192) or height*n>(maxh or 8192)) do n=n*.5 end
            if n>1 then
                local scaled={}
                for i,v in ipairs(verts) do scaled[i]={v[1]*n,v[2]*n,0,v[4],v[5]} end
                verts=scaled
            end
            o.setoption("drawtarget","tempbuffer",width*n,height*n)
            o.drawpoly(verts,3,1)
            o.copybuffer("object","tempbuffer")
            while n>1 do
                n=n*.5
                local a,b=width*n*.5,height*n*.5
                o.setoption("drawtarget","tempbuffer",width*n,height*n)
                o.drawpoly({{-a,-b,0,0,0},{a,-b,0,1,0},{a,b,0,1,1},{-a,b,0,0,1}},4,1)
                o.copybuffer("object","tempbuffer")
            end
            o.setoption("drawtarget","framebuffer")
        end
        if filter then
            -- Filter objects must keep their input dimensions and have no child objects.
            if dance then
                local order={}
                for i=1,#pieces do order[i]=i end
                table.sort(order,function(i,j)
                    if dance[i].z==dance[j].z then return i<j end
                    return dance[i].z>dance[j].z
                end)
                o.setoption("drawtarget","tempbuffer",w,h)
                o.clearbuffer("tempbuffer",w,h)
                for _,i in ipairs(order) do
                    local r=dance[i]
                    if r.alpha>0 and r.scale>0 then o.drawpoly(card_vertices(pieces[i],r,spacing),3,r.alpha) end
                end
                o.copybuffer("object","tempbuffer")
                o.setoption("drawtarget","framebuffer")
                return
            end
            if solid then return end
            local batch = {}
            for _,p in ipairs(pieces) do
                local x = p.x*spacing+p.dx*(spacing-1)
                local y = p.y*spacing+p.dy*(spacing-1)
                for _,v in ipairs(p.verts) do
                    batch[#batch+1] = {v[1]+x,v[2]+y,0,v[4],v[5]}
                end
            end
            render(batch,w,h)
            return
        end
        local ox,oy,cx,cy = o.ox,o.oy,o.cx or 0,o.cy or 0
        local src = "cache:aul2_pieces_"..tostring(o.effect_id or 0)
        if w~=tw or h~=th then
            o.setoption("drawtarget","tempbuffer",tw,th)
            o.draw()
            o.copybuffer(src,"tempbuffer")
            o.setoption("drawtarget","framebuffer")
        else
            o.copybuffer(src,"object")
        end
        local oz,rx,ry,rz,zoom,alpha
        if dance then oz,rx,ry,rz,zoom,alpha=o.oz or 0,o.rx or 0,o.ry or 0,o.rz or 0,o.zoom or 1,o.alpha or 1 end
        local function render_piece(p)
            o.copybuffer("object",src)
            render(p.verts,p.w,p.h)
            o.ox,o.oy = ox+(p.x+p.dx)*spacing,oy+(p.y+p.dy)*spacing
            o.cx,o.cy = cx+p.dx,cy+p.dy
            if dance then
                local r=dance[#pieces==1 and 1 or o.index+1]
                o.ox,o.oy,o.oz=o.ox+r.x,o.oy+r.y,oz+r.z
                o.rx,o.ry,o.rz=rx+r.rx,ry+r.ry,rz+r.rz
                o.zoom,o.alpha=zoom*r.scale,alpha*r.alpha
            end
        end
        if #pieces==1 then
            render_piece(pieces[1])
            if dance then return end
        else
            -- The next effect runs once per child. Preserve centroids, never image buffers.
            local points={}
            for i,p in ipairs(pieces) do points[i]={p.x,p.y,p.w,p.h,p.dx,p.dy} end
            B.bus.raw().split_pieces = B.bus.stamp_render({
                id=o.id, layer=o.layer, num=#pieces, points=points,
                kind=kind, spacing=spacing, ox=ox, oy=oy,
                isolate=options and options.isolate==1,
            },o)
            o.multiobject(#pieces,function() render_piece(pieces[o.index+1]) end)
        end
        o.ox,o.oy,o.cx,o.cy = ox,oy,cx,cy
        if dance then o.oz,o.rx,o.ry,o.rz,o.zoom,o.alpha=oz,rx,ry,rz,zoom,alpha end
    end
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

-- Signed distance in camera space. Project the normal into local coordinates once per object.
function B.focus_plane(o,lock,offset,near_start,near_fade,far_start,far_fade)
    local function num(v,d) return type(v)=="number" and v>=-1e7 and v<=1e7 and v or d end
    local c={}
    if type(o.getoption)=="function" then
        local ok,cam=pcall(o.getoption,"camera_param")
        if ok and type(cam)=="table" then c=cam end
    end
    local x,y,z=num(c.x,0),num(c.y,0),num(c.z,-1024)
    local nx,ny,nz=num(c.tx,0)-x,num(c.ty,0)-y,num(c.tz,0)-z
    local len=math.sqrt(nx*nx+ny*ny+nz*nz)
    if len>1e-6 then nx,ny,nz=nx/len,ny/len,nz/len else nx,ny,nz,len=0,0,1,1024 end
    local d=(num(o.x,0)+num(o.ox,0)-x)*nx+(num(o.y,0)+num(o.oy,0)-y)*ny+
            (num(o.z,0)+num(o.oz,0)-z)*nz-((lock==true or lock==1) and len or 1024)-num(offset,0)
    local w,rx,ry,rz=B.quat_from_euler_zyx_deg(num(o.rx,0),num(o.ry,0),num(o.rz,0))
    nx,ny,nz=B.quat_rotate(w,-rx,-ry,-rz,nx,ny,nz)
    nx,ny,nz=nx*num(o.sx,1),ny*num(o.sy,1),nz*num(o.sz,1)
    d=d-nx*num(o.cx,0)-ny*num(o.cy,0)-nz*num(o.cz,0)
    local nstart,nfade=num(near_start,100),math.max(.1,num(near_fade,300))
    local fstart,ffade=num(far_start,100),math.max(.1,num(far_fade,300))
    return function(px,py,pz)
        local depth=d+nx*(px or 0)+ny*(py or 0)+nz*(pz or 0)
        local t=depth<0 and (-depth-nstart)/nfade or (depth-fstart)/ffade
        return depth,math.max(0,math.min(1,t))
    end
end

-- Host camera modes 1 (render) and 2 (editor) both consume world vertices.
-- The editor camera can differ from the keyframed camera. Pass the actual
-- view and projection distance from this draw, including the edit view.
function B.mesh_camera(o,req)
    if not req.sync_camera or not req.host_mesh or type(o.getoption)~="function" then return false end
    local ok,mode=pcall(o.getoption,"camera_mode")
    if not ok or (mode~=1 and mode~=2) then return false end
    local got,c=pcall(o.getoption,"camera_param")
    if not got or type(c)~="table" or not (c.x and c.y and c.z and c.tx and c.ty and c.tz) then return false end
    req.camera_in_pixels=true
    req.cam_x,req.cam_y,req.cam_z=c.x,c.y,c.z
    req.target_x,req.target_y,req.target_z=c.tx,c.ty,c.tz
    req.cam_roll,req.focal_px=c.rz or 0,c.d or 0
    req.script_camera,req.use_explicit_cam=true,true
    return true
end

-- Reuse immutable object-space topology across frames. Callers receive a
-- private position array for posing/rotation and read-only indices/groups.
-- Never enter this cache with file, animated SDF, or skinned geometry.
do
    local entries, total, max_values = {}, 0, 1024 * 1024
    local function positions(src)
        local copy = tnew and tnew(#src, 0) or {}
        for i=1,#src do copy[i]=src[i] end
        return copy
    end
    local function equal_args(a,b)
        local n=a.n or #a
        if n~=(b.n or #b) then return false end
        for i=1,n do if a[i]~=b[i] then return false end end
        return true
    end
    function B.mesh_template(key, make, core, level)
        local subdivide = level>0 and core and core.geom_subdivide_loop
        for i=1,#entries do
            local e=entries[i]
            if e.level==level and e.fn==subdivide and equal_args(e.key,key) then
                if i>1 then table.remove(entries,i); table.insert(entries,1,e) end
                return positions(e.v),e.idx,e.grp
            end
        end
        local v,idx,grp=make()
        if not v or not idx then return v,idx,grp end
        if level>0 then
            if raw_type(subdivide)~="function" then return v,idx,grp end
            local ok,sv,si=pcall(subdivide,v,idx,level)
            if not ok or raw_type(sv)~="table" or raw_type(si)~="table" or #sv<9 or #si<3 then
                return v,idx,grp
            end
            v,idx,grp=sv,si,nil
        end
        local size=#v+#idx+(grp and #grp or 0)
        if size>max_values then return v,idx,grp end
        while #entries>=8 or total+size>max_values do
            total=total-table.remove(entries).size
        end
        table.insert(entries,1,{key=key,level=level,fn=subdivide,v=positions(v),idx=idx,grp=grp,size=size})
        total=total+size
        return v,idx,grp
    end
end

function B.draw_mesh_pbr(o,verts,idx,req,groups)
    if type(o.module)~="function" or type(o.effect)~="function" then return false end
    req.host_mesh=req.host_mesh~=false
    req.sync_camera=req.host_mesh
    if req.host_mesh then
        if not B.mesh_camera(o,req) then return false end
    else
        -- Image output uses the script's frontal camera. Model transforms
        -- can be supplied as a quaternion and XYZ scale for the vertex shader.
        req.use_explicit_cam=true
        req.cam_x,req.cam_y,req.cam_z=0,0,req.cam_dist or 4.2
        req.target_x,req.target_y,req.target_z=0,0,0
    end
    local mod=B.render.module(o,"mesh3d")
    if not mod or type(mod.prepare_geometry)~="function" then return false end
    local ok,token=pcall(mod.prepare_geometry,B.native_params(req),verts,idx,groups or {})
    if not ok or type(token)~="number" or token<=0 then return false end
    o.clearbuffer("object",req.width,req.height)
    return B.render.submit(o,"mesh3d",mod,token,nil,req.host_mesh)
end

function B.host_mesh_view(o,mode)
    local function option(name)
        if type(o.getoption)~="function" then return end
        local ok,value=pcall(o.getoption,name)
        if ok then return value end
    end
    local active=option("camera_mode")
    local direct=mode==1 or mode==true or (mode~=2 and (active==1 or active==2))
    local c=direct and option("camera_param")
    local eye={x=0,y=0,z=-1024,dx=0,dy=0,dz=1}
    if type(c)=="table" and type(c.x)=="number" and type(c.y)=="number" and type(c.z)=="number" then
        eye.x,eye.y,eye.z=c.x,c.y,c.z
        eye.dx,eye.dy,eye.dz=(c.tx or 0)-c.x,(c.ty or 0)-c.y,(c.tz or 0)-c.z
    end
    function eye:direction(x,y,z,scale,dist)
        if direct then return self.x/scale-x,-self.y/scale-y,-self.z/scale-z end
        return -x,-y,dist-z
    end
    function eye:order(x,y,z,legacy)
        if direct then return -(x*self.dx+y*self.dy+z*self.dz) end
        return legacy
    end
    return direct,eye
end

-- Sample a small copy so tracking a 4K source never reads the full frame back to Lua.
function B.fluid_source(o, framebuffer, luma)
    o = B.bind(o)
    local ffi=require("ffi")
    local w,h=96,54
    if framebuffer then o.copybuffer("object","framebuffer") end
    o.setoption("drawtarget","tempbuffer",w,h)
    o.clearbuffer("tempbuffer",w,h)
    local ok,err=pcall(o.drawpoly,{{-48,-27,0,0,0},{48,-27,0,1,0},{48,27,0,1,1},{-48,27,0,0,1}},4,1)
    o.setoption("drawtarget","framebuffer")
    if not ok then error(err) end
    local buf,pw,ph=o.getpixeldata("tempbuffer","rgba")
    if not buf or not pw or not ph or pw<1 or ph<1 then return end
    local outer=_G._AUL2_PIX_PIN
    _G._AUL2_PIX_PIN=buf
    local p=ffi.cast("const uint8_t*",buf)
    local mass,x,y,r,g,b=0,0,0,0,0,0
    for j=0,ph-1 do
        for i=0,pw-1 do
            local k=(j*pw+i)*4
            local a=p[k+3]/255
            if a>0 then
                local red,green,blue=p[k]/255,p[k+1]/255,p[k+2]/255
                if luma then a=a*(0.2126*red+0.7152*green+0.0722*blue) end
                mass=mass+a
                x,y=x+(i+0.5)*a,y+(j+0.5)*a
                r,g,b=r+red*a,g+green*a,b+blue*a
            end
        end
    end
    _G._AUL2_PIX_PIN=outer
    if mass<=1e-6 then return end
    return {x/(mass*pw),y/(mass*ph),r/mass,g/mass,b/mass}
end

-- Surface nets for the four raymarch_csg fields. One vertex per intersected
-- cell, with a quad across each sign-changing lattice edge.
function B.sdf_mesh(preset,t,k,twist,rep)
    local sin,cos,sqrt,abs,min,max=math.sin,math.cos,math.sqrt,math.abs,math.min,math.max
    local function mix(a,b,r)
        local u=max(0,1-abs(a-b)/r)
        return min(a,b)-u*u*u*r/6
    end
    local function length(x,y,z) return sqrt(x*x+y*y+z*z) end
    local function rotate(x,y,a)
        local c,s=cos(a),sin(a)
        return c*x-s*y,s*x+c*y
    end
    local function torus(x,y,z,r,w) return length(sqrt(x*x+z*z)-r,y,0)-w end
    local function tile(v) return (v-rep*max(-3,min(3,math.floor(v/rep+0.5))))*2.6 end
    local function field(x,y,z)
        x,z=rotate(x,z,twist*y)
        if preset==0 then
            local a,c=rotate(x,z,t*.55)
            local b
            a,b=rotate(a,y,t*.35)
            local ring=torus(a,b,c,1.05,.28)
            a,b,c=abs(a)-.42,abs(b)-.42,abs(c)-.42
            local box=length(max(0,a),max(0,b),max(0,c))+min(max(a,b,c),0)-.12
            local p=length(x-1.1*sin(t*1.1),y-.65*cos(t*.9),z-.85*cos(t*1.3))-.42
            local q=length(x+cos(t*.8),y-.7*sin(t*1.2),z-.9*sin(t*.7))-.38
            return mix(mix(ring,box,k),mix(p,q,k),k)
        elseif preset==1 then
            x,z=rotate(x,z,t*.45)
            local core=length(x,y-.2*sin(t*1.6),z)-.34
            y,z=rotate(y,z,t*.3)
            local r=length(x,y,z)
            local crystal=mix((abs(x)+abs(y)+abs(z)-1.35)*.57735027,r-.92,k*.6)
            return min(core,-mix(-crystal,r-.52,.12))
        elseif preset==2 then
            local a,b,c=tile(x),tile(y),tile(z+t*.8)
            local g=abs(sin(a)*cos(b)+sin(b)*cos(c)+sin(c)*cos(a))/2.6-.11
            return min(torus(x,z,y,1.45,.14),-mix(-g,1.65-length(x,y,z),.08))
        end
        x,z=rotate(x,z,t*.4)
        return mix(mix(length(x,max(0,abs(y)-1.1),z)-.34,
            length(max(0,abs(x)-1.1),y,z)-.28,k),torus(x,z,y,1.05,.18),k)
    end
    local n=preset==2 and 32 or 26
    local row,plane,step=n+1,(n+1)^2,4/n
    local d,ids,v,idx={},{},{},{}
    for z=0,n do for y=0,n do for x=0,n do
        d[1+x+row*y+plane*z]=field(x*step-2,y*step-2,z*step-2)
    end end end
    local dir={1,row,plane}
    local edges={}
    for a=1,3 do
        for j=0,1 do for l=0,1 do
            local b,c=a%3+1,(a+1)%3+1
            local e={0,0,0}
            e[b],e[c]=j,l
            edges[#edges+1]={j*dir[b]+l*dir[c],dir[a],e[1],e[2],e[3],a}
        end end
    end
    local function quad(i,a,b)
        local u,w,h,q=ids[i],ids[i-a],ids[i-a-b],ids[i-b]
        if not (u and w and h and q) then return end
        if d[i]>=0 then w,q=q,w end
        local j=#idx
        idx[j+1],idx[j+2],idx[j+3],idx[j+4],idx[j+5],idx[j+6]=u,w,h,u,h,q
    end
    for z=0,n-1 do for y=0,n-1 do for x=0,n-1 do
        local i=1+x+y*row+z*plane
        local a,b,c,count=0,0,0,0
        for j=1,12 do
            local e=edges[j]
            local l,r=d[i+e[1]],d[i+e[1]+e[2]]
            if (l<0)~=(r<0) then
                local f=l/(l-r)
                count=count+1
                a,b,c=a+e[3],b+e[4],c+e[5]
                if j<=4 then a=a+f elseif j<=8 then b=b+f else c=c+f end
            end
        end
        if count>0 then
            local q=#v
            ids[i]=q/3
            v[q+1],v[q+2],v[q+3]=(x+a/count)*step-2,(y+b/count)*step-2,(z+c/count)*step-2
            if y*z>0 and (d[i]<0)~=(d[i+1]<0) then quad(i,row,plane) end
            if z*x>0 and (d[i]<0)~=(d[i+row]<0) then quad(i,plane,1) end
            if x*y>0 and (d[i]<0)~=(d[i+plane]<0) then quad(i,1,row) end
        end
    end end end
    return v,idx
end


-- AviUtl2 can render the same frame repeatedly after files have changed.
-- Share a directory scan only within a single render, never retain empty results.
do
    local previous
    function B.media_files(o, nat, path, ext)
        if not nat or raw_type(nat.dir_list) ~= "function" then return {} end
        local batch = o.getinfo and o.getinfo("rendering_id")
        if batch and batch ~= 0 and previous and previous.batch == batch and
            previous.dir == path and previous.ext == ext and previous.scene == o.scene_id then
            return previous.files
        end
        local ok, files = pcall(nat.dir_list, path, ext)
        previous = nil
        if not ok or raw_type(files) ~= "table" or #files == 0 then return {} end
        previous = {batch=batch, dir=path, ext=ext, scene=o.scene_id, files=files}
        return files
    end
end

function B.paint_motion(obj,
    cb_preset, cb_prog, cb_size, cb_dens, cb_ang, cb_soft, cb_glow,
    cb_c1, cb_c2, cb_ox, cb_oy, cb_keep, cb_seed, cb_wave2,
    cb_wave2_col, cb_body_a, ease_mode, ease_id, ease_slot, ease_x1, ease_y1,
    ease_x2, ease_y2)
    obj = B.bind(obj)
    local raw_type   = _G.type
    local math_abs   = math.abs
    local math_atan2 = math.atan2
    local math_cos   = math.cos
    local math_floor = math.floor
    local math_max   = math.max
    local math_min   = math.min
    local math_sin   = math.sin
    local math_sqrt  = math.sqrt
    local DEG2RAD    = math.pi / 180.0

    local function safe_clamp(v, lo, hi, def)
        if raw_type(v) ~= "number" or not (v >= -1e300 and v <= 1e300) then return def end
        if not (v >= lo) then return lo end
        if not (v <= hi) then return hi end
        return v
    end
    local function hex_rgb01(col)
        local c = math_floor(safe_clamp(tonumber(col), 0, 16777215, 0))
        return (math_floor(c / 65536) % 256) / 255.0, (math_floor(c / 256) % 256) / 255.0, (c % 256) / 255.0
    end
    local function hash01(i, salt, sd)
        if B and raw_type(B.philox4x32) == "function" then return (B.philox4x32(i, salt, sd, 17, 101, 202)) end
        local x = math_sin(i * 127.1 + salt * 311.7 + sd * 74.7) * 43758.5453123
        return x - math_floor(x)
    end
    local function clip_halfplane(poly, ax, ay, bx, by)
        if B and raw_type(B.clip_polygon_halfplane) == "function" then return B.clip_polygon_halfplane(poly, ax, ay, bx, by) end
        local n = #poly
        if n < 3 then return {} end
        local ex, ey = bx - ax, by - ay
        local out, on = {}, 0
        local px, py = poly[n][1], poly[n][2]
        local dp = ex * (py - ay) - ey * (px - ax)
        for i = 1, n do
            local qx, qy = poly[i][1], poly[i][2]
            local dq = ex * (qy - ay) - ey * (qx - ax)
            if dq >= 0.0 then
                if dp < 0.0 then local t = dp / (dp - dq); on = on + 1; out[on] = { px + (qx - px) * t, py + (qy - py) * t } end
                on = on + 1; out[on] = { qx, qy }
            elseif dp >= 0.0 then
                local t = dp / (dp - dq); on = on + 1; out[on] = { px + (qx - px) * t, py + (qy - py) * t }
            end
            px, py, dp = qx, qy, dq
        end
        return out
    end

    local w, h = obj.getpixel()
    if raw_type(w) ~= "number" or raw_type(h) ~= "number" or not (w >= 1 and w <= 8192 and h >= 1 and h <= 8192) then return end

    local pr      = math_floor(safe_clamp(cb_preset, 0, 4, 0) + 0.5)
    local prog    = safe_clamp(cb_prog, 0.0, 100.0, 45.0) * 0.01
    local sz      = safe_clamp(cb_size, 1.0, 200.0, 14.0)
    local dens    = safe_clamp(cb_dens, 1.0, 64.0, 12.0)
    local ang_rad = safe_clamp(cb_ang, -360.0, 360.0, 45.0) * DEG2RAD
    local soft_v  = safe_clamp(cb_soft, 0.0, 100.0, 24.0)
    local glow_v  = safe_clamp(cb_glow, 0.0, 6.0, 1.6)
    local c1r, c1g, c1b = hex_rgb01(cb_c1)
    local c2r, c2g, c2b = hex_rgb01(cb_c2)
    local ox, oy  = safe_clamp(cb_ox, -400.0, 400.0, 18.0), safe_clamp(cb_oy, -400.0, 400.0, 18.0)
    local keep_fg = (cb_keep ~= 0) and 1.0 or 0.0
    local seed_v  = math_floor(safe_clamp(cb_seed, 1, 9999, 101) + 0.5)
    local w2_on   = (cb_wave2 ~= 0)
    local w2r, w2g, w2b = hex_rgb01(cb_wave2_col)
    local body_a  = safe_clamp(cb_body_a, 0.0, 100.0, 0.0) * 0.01
    local cur_t   = safe_clamp(obj.time, 0.0, 1e6, 0.0)
    if ease_mode ~= 0 and B and B.motion_ease then
        prog = safe_clamp(B.motion_ease(obj, prog, ease_mode, ease_id, ease_slot, ease_x1, ease_y1, ease_x2, ease_y2), 0, 1, prog)
        cur_t = B.motion_time(obj, ease_mode, ease_id, ease_slot, ease_x1, ease_y1, ease_x2, ease_y2)
    end
    local has_ps  = (raw_type(obj.pixelshader) == "function")

    if pr == 0 then
        -- Alpha-silhouette scanline zig-zag stroke reveal + live tip bus export
        local drew_zz = false
        local ok_ffi, ffi = pcall(require, "ffi")
        if ok_ffi and ffi and raw_type(obj.getpixeldata) == "function" then
            local data, pw, ph = obj.getpixeldata("object", "rgba")
            if data and pw and ph and pw >= 2 and ph >= 2 then
                _G._AUL2_PIX_PIN = data
                local px_u8 = ffi.cast("const uint8_t*", data)
                local ca, sa = math_cos(ang_rad), math_sin(ang_rad)
                local hw, hh = w * 0.5, h * 0.5
                local bands = math_max(4, math_min(64, math_floor(dens + 0.5)))
                local extent_x = math_abs(hw * ca) + math_abs(hh * sa)
                local extent_y = math_abs(hw * sa) + math_abs(hh * ca)
                local pts, pn = {}, 0
                local n_samp = 64
                for bi = 0, bands - 1 do
                    local v_rot = -extent_y + (bi + 0.5) * (2.0 * extent_y / bands)
                    local min_u, max_u = nil, nil
                    for si = 0, n_samp do
                        local u_rot = -extent_x + (si / n_samp) * (2.0 * extent_x)
                        local lx = u_rot * ca - v_rot * sa
                        local ly = u_rot * sa + v_rot * ca
                        local ix = math_floor(lx + hw)
                        local iy = math_floor(ly + hh)
                        if ix >= 0 and ix < pw and iy >= 0 and iy < ph then
                            if px_u8[(iy * pw + ix) * 4 + 3] > 24 then
                                if not min_u then min_u = u_rot end
                                max_u = u_rot
                            end
                        end
                    end
                    if min_u and max_u then
                        local dir_rev = (bi % 2 == 1)
                        local u_a = dir_rev and max_u or min_u
                        local u_b = dir_rev and min_u or max_u
                        local wob = (hash01(bi, 17, seed_v) - 0.5) * (soft_v * 0.35)
                        local ax, ay = u_a * ca - (v_rot + wob) * sa, u_a * sa + (v_rot + wob) * ca
                        local bx, by = u_b * ca - (v_rot - wob) * sa, u_b * sa + (v_rot - wob) * ca
                        pn = pn + 1; pts[pn] = { ax, ay }
                        pn = pn + 1; pts[pn] = { bx, by }
                    end
                end
                _G._AUL2_PIX_PIN = nil
                if pn >= 2 then
                    local cum = { [1] = 0.0 }
                    local tot_l = 0.0
                    for i = 2, pn do
                        local ddx, ddy = pts[i][1] - pts[i - 1][1], pts[i][2] - pts[i - 1][2]
                        tot_l = tot_l + math_sqrt(ddx * ddx + ddy * ddy)
                        cum[i] = tot_l
                    end
                    local target_l = tot_l * prog
                    local tip_x, tip_y, tip_deg = pts[1][1], pts[1][2], 0.0
                    local half_bw = math_max(2.0, sz * 0.65)
                    local verts, vn = {}, 0
                    local invW, invH = 1.0 / w, 1.0 / h
                    local CAP_N = 8
                    local cap_c, cap_s = {}, {}
                    local cap_step = (2.0 * math.pi) / CAP_N
                    for k = 0, CAP_N do
                        local a = k * cap_step
                        cap_c[k], cap_s[k] = math_cos(a), math_sin(a)
                    end
                    local function mk_v(px, py, r, g, b)
                        if keep_fg > 0.5 then
                            return { px, py, 0.0, math_max(0.0, math_min(1.0, (px + hw) * invW)), math_max(0.0, math_min(1.0, (py + hh) * invH)) }
                        end
                        return { px, py, 0.0, r, g, b, 1.0 }
                    end
                    local function emit_disc(cx, cy, r, g, b)
                        local vc = mk_v(cx, cy, r, g, b)
                        local px0, py0 = cx + half_bw * cap_c[0], cy + half_bw * cap_s[0]
                        local v0 = mk_v(px0, py0, r, g, b)
                        for k = 1, CAP_N do
                            local px1, py1 = cx + half_bw * cap_c[k], cy + half_bw * cap_s[k]
                            local v1 = mk_v(px1, py1, r, g, b)
                            verts[vn + 1], verts[vn + 2], verts[vn + 3] = vc, v0, v1
                            vn = vn + 3
                            v0 = v1
                        end
                    end
                    local started = false
                    for i = 2, pn do
                        local l0, l1 = cum[i - 1], cum[i]
                        if l0 <= target_l then
                            local seg_f = (l1 > l0 + 1e-4) and math_min(1.0, (target_l - l0) / (l1 - l0)) or 1.0
                            local ax, ay = pts[i - 1][1], pts[i - 1][2]
                            local bx = ax + (pts[i][1] - ax) * seg_f
                            local by = ay + (pts[i][2] - ay) * seg_f
                            local ddx, ddy = bx - ax, by - ay
                            local sl = math_sqrt(ddx * ddx + ddy * ddy)
                            if sl > 1e-4 then
                                tip_x, tip_y = bx, by
                                tip_deg = math_atan2(ddy, ddx) * (180.0 / math.pi)
                                local nx, ny = -ddy * (half_bw / sl), ddx * (half_bw / sl)
                                local u0 = (i - 1) / pn
                                local u1 = ((i - 1) + seg_f) / pn
                                local r0 = c1r + (c2r - c1r) * u0
                                local g0 = c1g + (c2g - c1g) * u0
                                local b0 = c1b + (c2b - c1b) * u0
                                local r1 = c1r + (c2r - c1r) * u1
                                local g1 = c1g + (c2g - c1g) * u1
                                local b1 = c1b + (c2b - c1b) * u1
                                if not started then
                                    emit_disc(ax, ay, r0, g0, b0)
                                    started = true
                                end
                                local v0 = mk_v(ax - nx, ay - ny, r0, g0, b0)
                                local v1 = mk_v(bx - nx, by - ny, r1, g1, b1)
                                local v2 = mk_v(bx + nx, by + ny, r1, g1, b1)
                                local v3 = mk_v(ax + nx, ay + ny, r0, g0, b0)
                                verts[vn + 1], verts[vn + 2], verts[vn + 3] = v0, v1, v2
                                verts[vn + 4], verts[vn + 5], verts[vn + 6] = v0, v2, v3
                                vn = vn + 6
                                emit_disc(bx, by, r1, g1, b1)
                            end
                        end
                    end
                    _G._AUL2_BUS = _G._AUL2_BUS or {}
                    local st_bus = _G._AUL2_BUS.stroke_tip
                    if raw_type(st_bus) ~= "table" then
                        st_bus = {}
                        _G._AUL2_BUS.stroke_tip = st_bus
                    end
                    local st_cnt = 0
                    for _ in pairs(st_bus) do st_cnt = st_cnt + 1; if st_cnt > 64 then break end end
                    if st_cnt > 64 then
                        st_bus = {}
                        _G._AUL2_BUS.stroke_tip = st_bus
                    end
                    local lay_i = math_floor(safe_clamp(obj.layer, 0, 10000, 0))
                    local eid_i = math_floor(safe_clamp(obj.effect_id, 0, 2147483647, 0))
                    local scn_i = math_floor(safe_clamp(obj.scene_id, 0, 10000, 0))
                    local tip_entry = {
                        x = safe_clamp(obj.x, -1e5, 1e5, 0.0) + tip_x,
                        y = safe_clamp(obj.y, -1e5, 1e5, 0.0) + tip_y,
                        deg = tip_deg,
                        frame = math_floor(safe_clamp(obj.frame, 0, 1e7, 0)),
                        layer = lay_i,
                        effect_id = eid_i,
                        scene_id = scn_i
                    }
                    local tip_key = "s" .. tostring(scn_i) .. "_l" .. tostring(lay_i) .. "_e" .. tostring(eid_i)
                    B.bus.stamp_render(tip_entry,obj)
                    st_bus[tip_key] = tip_entry
                    if lay_i > 0 then st_bus[lay_i] = tip_entry end
                    st_bus.latest = tip_entry
                    if vn >= 3 then
                        obj.drawpoly(verts, 3, 1.0)
                        drew_zz = true
                    elseif prog <= 1e-4 then
                        obj.alpha = 0.0
                        drew_zz = true
                    end
                end
            end
        end
        if not drew_zz and has_ps then
            B.render.pixel(obj,"ps_mot_craftfill@塗りと焦げ@Aul2Box_Motion", "object", "object", { w, h, 0.0, prog, dens, sz, ang_rad, soft_v * 0.01, cur_t, keep_fg, c1r, c1g, c1b, c2r, c2g, c2b, -1.0, 0.0, 0.0, 0.0 }, "copy", "clamp")
        end
    elseif pr == 1 then
        if has_ps then
            local gap_max = math_max(sz * 3.5, math_sqrt(ox * ox + oy * oy) + 48.0)
            B.render.pixel(obj,"ps_mot_split_tear@塗りと焦げ@Aul2Box_Motion", "object", "object", {
                w, h, prog, ang_rad, gap_max, soft_v * 0.01, dens, ox, oy, seed_v, c1r, c1g, c1b, glow_v, 0.0, 0.0
            }, "copy", "clamp")
        end
    elseif pr == 2 and has_ps then
        B.render.pixel(obj,"ps_mot_craftfill@塗りと焦げ@Aul2Box_Motion", "object", "object", { w, h, 1.0, prog, dens, sz, ang_rad, soft_v * 0.01, cur_t, keep_fg, c1r, c1g, c1b, c2r, c2g, c2b, w2_on and w2r or -1.0, w2g, w2b, body_a }, "copy", "clamp")
    elseif pr == 3 and has_ps then
        local aura_sc = math_max(sz * 2.5, 16.0)
        local is_flt = (raw_type(obj.getinfo) == "function") and (obj.getinfo("filter") == true) or false
        if (not is_flt) and raw_type(obj.effect) == "function" then
            local pad = math_min(160, math_floor(aura_sc * (0.55 + prog * 0.65) + 8.0))
            local px = math_min(pad, math_max(0, math_floor((8192 - w) * 0.5)))
            local py = math_min(pad, math_max(0, math_floor((8192 - h) * 0.5)))
            if px > 0 or py > 0 then
                obj.effect("領域拡張", "左", px, "右", px, "上", py, "下", py)
                local nw, nh = obj.getpixel()
                if raw_type(nw) == "number" and raw_type(nh) == "number" and nw > 0 and nh > 0 then w, h = nw, nh end
            end
        end
        B.render.pixel(obj,"ps_mot_auraburn@塗りと焦げ@Aul2Box_Motion", "object", "object", { w, h, 0.0, prog, aura_sc, glow_v, cur_t, seed_v, c1r, c1g, c1b, c2r, c2g, c2b, keep_fg, 0.0 }, "copy", "clamp")
    elseif has_ps then
        B.render.pixel(obj,"ps_mot_auraburn@塗りと焦げ@Aul2Box_Motion", "object", "object", { w, h, 1.0, prog, math_max(sz * 3.5, 24.0), glow_v, cur_t, seed_v, c1r, c1g, c1b, c2r, c2g, c2b, keep_fg, 0.0 }, "copy", "clamp")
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
            local fade=1-smooth((len/f.reach-.6)*2.5)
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
                        if not cells[k] or cells[k].rank>p.rank then cells[k]=p end
                    end
                end
            end
        end
        local batch=B.render.color_batch()
        if graph then network(batch,cells,nx,ny,f) end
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

    function B.render.spectrum(host, shader, pulse, mode, glow, w, h)
        local mod=B.render.module(host,"gfx")
        if mod and raw_type(mod.prepare_spectrum)=="function" and raw_type(host.effect)=="function" then
            local start=B.render.begin(host)
            local ok,token=pcall(mod.prepare_spectrum,pulse,mode,glow)
            if ok and B.render.submit(host,"gfx",mod,token,start,true) then return end
        end
        if raw_type(host.pixelshader)=="function" then
            B.render.pixel(host,shader,"object","object",{1.05,pulse,0.0,0.0},"copy","clamp")
        end
        if glow>0.01 then
            B.gpu_dispatch("kawase_bloom",{w=w,h=h,levels=4,radius=1.4,threshold=0.22,intensity=glow})
        end
    end
end

function B.ring_spectrum(obj, cfg)
    local G = B
    local source = type(cfg.vis_file) == "string" and cfg.vis_file ~= "" and cfg.vis_file or "audiobuffer"
    local function block(kind, limit)
        return G.read_audio_block(obj.getaudio, kind, limit, source)
    end

    local math_abs, math_cos, math_exp, math_floor, math_log, math_max, math_min, math_pi, math_sin, math_sqrt = math.abs, math.cos, math.exp, math.floor, math.log, math.max, math.min, math.pi, math.sin, math.sqrt
    local TWO_PI, DEG2RAD = 2.0 * math_pi, math_pi / 180.0

    local function safe_clamp(v, lo, hi, def)
        if type(v) ~= "number" or v ~= v or v == math.huge or v == -math.huge then return def end
        if v < lo then return lo elseif v > hi then return hi end
        return v
    end

    local mode = math_floor(safe_clamp(cfg.ring_mode, 0, 2, 0))
    local w = math_floor(safe_clamp(cfg.canvas_w, 128, 8192, 1280))
    local h = math_floor(safe_clamp(cfg.canvas_h, 128, 8192, 720))
    local gain = safe_clamp(cfg.vis_gain, 0.1, 10.0, 1.8)
    local decay = safe_clamp(cfg.vis_decay, 0.05, 0.98, 0.78)
    local bpulse = safe_clamp(cfg.vis_beat_pulse, 0.0, 100.0, 18.0)
    local gint = safe_clamp(cfg.vis_glow_int, 0.0, 3.0, 1.0)
    local frame = math_floor(safe_clamp(obj.frame, 0, 10000000, 0))
    local fps = safe_clamp(obj.framerate, 1, 1000, 60)
    local dt = 1.0 / fps
    local t = safe_clamp(obj.time, 0, 1e6, 0.0)

    local pal_stops = {}
    if type(cfg.vis_cols) == "table" and #cfg.vis_cols > 0 then
        for i = 1, #cfg.vis_cols do local it = cfg.vis_cols[i]; pal_stops[i] = { pos = (it and it.pos) or ((i-1)/math_max(#cfg.vis_cols-1, 1)), col = (it and it.col) or 0x38bdf8 } end
        table.sort(pal_stops, function(a, b) return a.pos < b.pos end)
    else pal_stops = { { pos = 0, col = 0x38bdf8 }, { pos = 0.5, col = 0xa855f7 }, { pos = 1, col = 0xf43f5e } } end
    local function eval_palette(u)
        u = G.saturate(u)
        local n = #pal_stops
        if n == 1 or u <= pal_stops[1].pos then return G.hex_to_rgb(pal_stops[1].col) end
        if u >= pal_stops[n].pos then return G.hex_to_rgb(pal_stops[n].col) end
        for i = 1, n - 1 do
            local a, b = pal_stops[i], pal_stops[i+1]
            if u >= a.pos and u <= b.pos then
                local f = (b.pos > a.pos + 1e-6) and ((u - a.pos)/(b.pos - a.pos)) or 0.0
                local r1,g1,b1 = G.hex_to_rgb(a.col); local r2,g2,b2 = G.hex_to_rgb(b.col)
                return G.lerp_oklab(r1,g1,b1, r2,g2,b2, f)
            end
        end
        return G.hex_to_rgb(pal_stops[n].col)
    end

    local ok_s, n_spec, rate_s, spec_buf = block("spectrum", 1024)
    local ok_p, n_pcm, rate_p, pcm_buf   = G.read_audio_block(obj.getaudio, "pcm", 2048, source, true)
    local has_pcm  = ok_p and type(pcm_buf) == "table" and (n_pcm or 0) >= 64
    local has_spec = ok_s and type(spec_buf) == "table" and (n_spec or 0) >= 16
    local sr = (ok_p and rate_p and rate_p > 0) and rate_p or ((ok_s and rate_s and rate_s > 0) and rate_s or 48000)

    _G._AU2_VIS_RING = _G._AU2_VIS_RING or {}
    _G._AU2_VIS_RING_SEQ = (_G._AU2_VIS_RING_SEQ or 0) + 1
    local sr_sig = math_floor(sr + 0.5)
    local vkey = source .. ":" .. tostring(obj.id or (tostring(obj.scene_id or 0) .. ":" .. tostring(obj.layer or 0) .. ":" .. tostring(obj.index or 0) .. ":" .. tostring(obj.effect_id or 1))) .. ":" .. tostring(sr_sig)
    local nat = G.native()
    local vst = _G._AU2_VIS_RING[vkey]
    local first, duration = obj.frame_s or 0, obj.totalframe or 0
    if not vst or first ~= vst.first or duration ~= vst.duration or frame < vst.last_frame or
       frame > vst.last_frame + 1 or frame == 0 then
        -- A discontinuity must not inherit the previous clip's onset state.
        if vst and vst.mir_h and nat and type(nat.destroy) == "function" then
            pcall(nat.destroy, vst.mir_h)
        end
        local n_live, oldest_k, oldest_seq = 0, nil, math.huge
        for k, v in pairs(_G._AU2_VIS_RING) do
            if k ~= vkey then
                n_live = n_live + 1
                local s = (type(v) == "table" and v.seq) or 0
                if s < oldest_seq then oldest_seq = s; oldest_k = k end
            end
        end
        if n_live >= 32 and oldest_k then
            local ev = _G._AU2_VIS_RING[oldest_k]
            if type(ev) == "table" and ev.mir_h and nat and type(nat.destroy) == "function" then pcall(nat.destroy, ev.mir_h) end
            _G._AU2_VIS_RING[oldest_k] = nil
        end
        vst = {
            last_frame = -1,
            mir_h = nil, mir_gc = nil, mir_sr = 0,
            smooth84 = {}, peak84 = {}, peak_vel = {}, prev_log = {}, flux_env = 0.0,
            seq = _G._AU2_VIS_RING_SEQ
        }
        for i = 1, 84 do vst.smooth84[i], vst.peak84[i], vst.peak_vel[i], vst.prev_log[i] = 0, 0, 0, 0 end
        vst.first, vst.duration = first, duration
        _G._AU2_VIS_RING[vkey] = vst
    else
        vst.seq = _G._AU2_VIS_RING_SEQ
    end

    local raw84, used_native = {}, false
    if has_pcm and (n_pcm or 0) >= 256 and nat and type(nat.audio_mir_create) == "function" and type(nat.audio_cqt) == "function" then
        local valid_h = (vst.mir_h ~= nil) and (type(nat.is_valid) ~= "function" or nat.is_valid(vst.mir_h))
        if not valid_h or vst.mir_sr ~= sr_sig then
            if vst.mir_h and type(nat.destroy) == "function" then pcall(nat.destroy, vst.mir_h) end
            local ok_c, hnd = pcall(nat.audio_mir_create, sr)
            if ok_c and hnd then
                vst.mir_h = hnd
                vst.mir_sr = sr_sig
                vst.mir_gc = (type(nat.wrap_handle) == "function") and select(2, pcall(nat.wrap_handle, hnd)) or nil
                if not vst.mir_gc and type(nat.destroy) == "function" then
                    local ok_f, ffi = pcall(require, "ffi")
                    if ok_f and ffi and type(hnd) == "cdata" then
                        pcall(ffi.gc, hnd, function(x) pcall(nat.destroy, x) end)
                    elseif type(newproxy) == "function" then
                        local px = newproxy(true)
                        local mt = getmetatable(px)
                        local h_ref, d_fn = hnd, nat.destroy
                        mt.__gc = function() pcall(d_fn, h_ref) end
                        vst.mir_gc = px
                    end
                end
            else
                vst.mir_h, vst.mir_gc, vst.mir_sr = nil, nil, 0
            end
        end
        if vst.mir_h then
            local ok_q, b84 = pcall(nat.audio_cqt, vst.mir_h, pcm_buf, sr)
            if ok_q and type(b84) == "table" and #b84 >= 84 then raw84 = b84; used_native = true end
        end
    end
    if not used_native then
        local ns, nyq, f_min = has_spec and #spec_buf or 0, sr * 0.5, 32.70319566
        for k = 0, 83 do
            local fk, mag = f_min * (2.0 ^ (k / 12.0)), 0.0
            if has_spec and ns > 0 then
                local fbin = (fk / nyq) * ns
                local i0 = math_max(1, math_min(ns, math_floor(fbin) + 1))
                local i1 = math_min(ns, i0 + 1)
                local fr = fbin - math_floor(fbin)
                mag = ((spec_buf[i0] or 0.0)*(1-fr) + (spec_buf[i1] or 0.0)*fr) * 0.0025
            else
                local ph = t * 2.4
                mag = 0.26*math_max(0, math_sin(ph + k*0.22))*math_exp(-math_abs((k%12)-4)*0.35) + 0.18*math_max(0, math_cos(ph*1.5 - k*0.12))
            end
            raw84[k + 1] = mag
        end
    end

    G.spectrum_begin_frame(vst, frame)
    local flux, chroma12 = 0.0, {}
    for c = 1, 12 do chroma12[c] = 0.0 end
    for i = 1, 84 do
        local v = G.clamp(math_log(1.0 + math_max(0.0, raw84[i] or 0.0) * gain * 5.0) / math_log(6.0), 0.0, 1.5)
        if v > (vst.prev_log[i] or 0.0) then flux = flux + (v - (vst.prev_log[i] or 0.0)) end
        vst.prev_log[i] = v
        do
            local cur = vst.smooth84[i] or 0.0
            local sm = (v > cur) and (cur*0.35 + v*0.65) or (cur*decay + v*(1-decay))
            vst.smooth84[i] = sm
            if sm >= (vst.peak84[i] or 0.0) then vst.peak84[i], vst.peak_vel[i] = sm, 0.0
            else vst.peak_vel[i] = (vst.peak_vel[i] or 0.0) + dt*1.45; vst.peak84[i] = math_max(sm, (vst.peak84[i] or 0.0) - vst.peak_vel[i]*dt) end
        end
        local pc = ((i - 1) % 12) + 1
        chroma12[pc] = chroma12[pc] + (vst.smooth84[i] or v) * (1.0 / 7.0)
    end
    do
        vst.flux_env = math_max(math_min(1.5, flux / 16.0), vst.flux_env * math_exp(-dt * 7.5))
        vst.last_frame = frame
    end

    local pulse = G.clamp(vst.flux_env, 0.0, 1.5)
    local pulse_sc = 1.0 + pulse * (bpulse * 0.01)
    local function sample_bin(arr, idx1, total_n)
        local pos = ((idx1 - 1) / math_max(total_n - 1, 1)) * 83.0 + 1.0
        local i0 = math_max(1, math_min(84, math_floor(pos)))
        local i1 = math_min(84, i0 + 1)
        local fr = pos - i0
        return (arr[i0] or 0.0)*(1-fr) + (arr[i1] or 0.0)*fr
    end

    obj.setoption("drawtarget", "tempbuffer", w, h)
    obj.clearbuffer("tempbuffer", w, h)
    local batch = G.render.color_batch()
    local add_quad = batch.quad
    local base_r = safe_clamp(cfg.m1_radius, 20, 900, 170) * pulse_sc
    local bar_h  = safe_clamp(cfg.m1_bar_h, 20, 600, 170)
    local gap_f  = 1.0 - safe_clamp(cfg.m1_gap, 0, 80, 22) * 0.01

    if mode == 0 then
        local nb = math_floor(safe_clamp(cfg.m1_bars, 12, 168, 84))
        local da = TWO_PI / nb
        local rot0 = (cfg.motion_time or t) * safe_clamp(cfg.m1_rot_spd, -180, 180, 12) * DEG2RAD - math_pi * 0.5
        for i = 1, nb do
            local u = (i - 1) / math_max(nb - 1, 1)
            local u_m = (cfg.vis_mirror ~= 0) and (1.0 - math_abs(u*2 - 1)) or u
            local v, pk = sample_bin(vst.smooth84, math_floor(u_m*(nb-1))+1, nb), sample_bin(vst.peak84, math_floor(u_m*(nb-1))+1, nb)
            local a0, a1 = rot0 + (i-1)*da, rot0 + (i-1)*da + da*gap_f
            local c0, s0, c1, s1 = math_cos(a0), math_sin(a0), math_cos(a1), math_sin(a1)
            local r_out = base_r + math_max(4.0, v * bar_h * pulse_sc)
            local cr, cg, cb = eval_palette(u_m)
            local boost = 1.0 + pulse * 0.5
            add_quad(c0*base_r, s0*base_r, 0, c1*base_r, s1*base_r, 0, c1*r_out, s1*r_out, 0, c0*r_out, s0*r_out, 0, cr*boost, cg*boost, cb*boost, 0.95)
            if cfg.vis_mirror ~= 0 then
                local r_neg = math_max(12.0, base_r - v * bar_h * 0.35)
                add_quad(c0*r_neg, s0*r_neg, 0, c1*r_neg, s1*r_neg, 0, c1*base_r, s1*base_r, 0, c0*base_r, s0*base_r, 0, cr*0.6, cg*0.6, cb*0.6, 0.6)
            end
            if cfg.vis_peaks ~= 0 then
                local r_pk = base_r + math_max(v*bar_h*pulse_sc + 5, pk*bar_h*pulse_sc + 5)
                add_quad(c0*r_pk, s0*r_pk, 0, c1*r_pk, s1*r_pk, 0, c1*(r_pk+5), s1*(r_pk+5), 0, c0*(r_pk+5), s0*(r_pk+5), 0, 1, 1, 1, 0.95)
            end
        end
    elseif mode == 1 then
        local da = TWO_PI / 12.0
        for c = 1, 12 do
            local a0 = (c - 1) * da - math_pi * 0.5
            local a1 = a0 + da * math_max(0.35, gap_f)
            local cr, cg, cb = eval_palette((c - 1) / 11.0)
            if cfg.m2_octaves ~= 0 then
                local ring_step = (bar_h * pulse_sc) / 7.0
                for oct = 0, 6 do
                    local bv = vst.smooth84[oct * 12 + c] or 0.0
                    local ri = base_r + oct * ring_step + 2.0
                    local ro = ri + math_max(3.0, (ring_step - 4.0) * G.clamp(0.25 + bv * 0.95, 0.2, 1.15))
                    local av = G.clamp(0.22 + bv * 0.85, 0.18, 0.96)
                    for ss = 0, 3 do
                        local sa0, sa1 = G.lerp(a0, a1, ss/4), G.lerp(a0, a1, (ss+1)/4)
                        add_quad(math_cos(sa0)*ri, math_sin(sa0)*ri, 0, math_cos(sa1)*ri, math_sin(sa1)*ri, 0,
                                 math_cos(sa1)*ro, math_sin(sa1)*ro, 0, math_cos(sa0)*ro, math_sin(sa0)*ro, 0,
                                 cr*(0.9+bv*0.9), cg*(0.9+bv*0.9), cb*(0.9+bv*0.9), av)
                    end
                end
            else
                local ro = base_r + math_max(12.0, (chroma12[c] or 0.0) * bar_h * pulse_sc)
                for ss = 0, 3 do
                    local sa0, sa1 = G.lerp(a0, a1, ss/4), G.lerp(a0, a1, (ss+1)/4)
                    add_quad(math_cos(sa0)*base_r, math_sin(sa0)*base_r, 0, math_cos(sa1)*base_r, math_sin(sa1)*base_r, 0,
                             math_cos(sa1)*ro, math_sin(sa1)*ro, 0, math_cos(sa0)*ro, math_sin(sa0)*ro, 0,
                             cr*(1+pulse*0.5), cg*(1+pulse*0.5), cb*(1+pulse*0.5), 0.95)
                end
            end
        end
    else
        local lats = math_floor(safe_clamp(cfg.m3_lats, 6, 36, 14))
        local lons = math_floor(safe_clamp(cfg.m3_lons, 8, 48, 24))
        local q_cam = G.Quat.from_euler(-safe_clamp(cfg.m3_pitch, -80, 80, 22)*DEG2RAD, (cfg.motion_time or t) * safe_clamp(cfg.m3_spin, -180, 180, 24)*DEG2RAD, 0.0)
        local focal = math_max(w, h) * 1.18
        local cam_z = focal * 1.12
        local function proj3(x, y, z)
            local rx, ry, rz = q_cam:rotate_vec(x, y, z)
            local p = focal / math_max(cam_z + rz, 120.0)
            return rx * p, ry * p, rz
        end
        local sx_g, sy_g, sz_g, sv_g = {}, {}, {}, {}
        local stride = lons + 1
        for il = 0, lats do
            local v_lat = il / lats
            local phi = v_lat * math_pi
            local sp, cp = math_sin(phi), math_cos(phi)
            local u_lat = (cfg.vis_mirror ~= 0) and (1.0 - math_abs(v_lat * 2.0 - 1.0)) or v_lat
            for io = 0, lons do
                local io_w = io % lons
                local u_lon = io_w / lons
                local th = u_lon * TWO_PI
                local u_bin = G.saturate(u_lat * 0.65 + (1.0 - math_abs(u_lon * 2.0 - 1.0)) * 0.35)
                local amp = sample_bin(vst.smooth84, math_floor(u_bin * 63) + 1, 64)
                local rr = base_r + amp * bar_h * 0.72 * pulse_sc
                local idx_s = il * stride + io + 1
                sx_g[idx_s], sy_g[idx_s], sz_g[idx_s] = proj3(rr * sp * math_cos(th), rr * cp, rr * sp * math_sin(th))
                sv_g[idx_s] = amp
            end
        end
        local lw_s = math_max(1.2, h * 0.0024)
        local function add_seg(ax, ay, bx, by, r, g, b, a, hw)
            local dx, dy = bx - ax, by - ay
            local dl = math_sqrt(dx * dx + dy * dy)
            if dl > 1e-4 then
                local nx, ny = (-dy / dl) * hw, (dx / dl) * hw
                add_quad(ax - nx, ay - ny, 0, ax + nx, ay + ny, 0, bx + nx, by + ny, 0, bx - nx, by - ny, 0, r, g, b, a)
            end
        end
        for il = 0, lats - 1 do
            local u_col = (il + 0.5) / lats
            local cr, cg, cb = eval_palette(u_col)
            for io = 0, lons - 1 do
                local i00 = il * stride + io + 1
                local i10 = i00 + 1
                local i01 = (il + 1) * stride + io + 1
                local i11 = i01 + 1
                local zavg = 0.25 * (sz_g[i00] + sz_g[i10] + sz_g[i11] + sz_g[i01])
                local depth_f = G.clamp(1.0 - (zavg / math_max(base_r * 2.4, 80.0)) * 0.42, 0.25, 1.0)
                local amp_c = 0.25 * (sv_g[i00] + sv_g[i10] + sv_g[i11] + sv_g[i01])
                local fa = G.clamp((0.14 + amp_c * 0.36) * depth_f, 0.05, 0.55)
                add_quad(sx_g[i00], sy_g[i00], 0, sx_g[i10], sy_g[i10], 0, sx_g[i11], sy_g[i11], 0, sx_g[i01], sy_g[i01], 0, cr, cg, cb, fa)
                local la = G.clamp((0.45 + amp_c * 0.55) * depth_f, 0.12, 0.95)
                local boost = 1.05 + amp_c * 0.8 + pulse * 0.35
                add_seg(sx_g[i00], sy_g[i00], sx_g[i10], sy_g[i10], cr * boost, cg * boost, cb * boost, la, lw_s)
                if il > 0 then add_seg(sx_g[i00], sy_g[i00], sx_g[i01], sy_g[i01], cr * boost, cg * boost, cb * boost, la * 0.8, lw_s * 0.85) end
                if cfg.vis_peaks ~= 0 and amp_c > 0.28 then
                    local dr = math_max(2.0, lw_s * (1.2 + amp_c * 1.8))
                    local px, py = sx_g[i00], sy_g[i00]
                    add_quad(px - dr, py - dr, 0, px + dr, py - dr, 0, px + dr, py + dr, 0, px - dr, py + dr, 0, 1.0, 1.0, 1.0, la)
                end
            end
        end
    end

    batch.draw(obj,true)
    obj.copybuffer("object", "tempbuffer")
    obj.setoption("drawtarget", "framebuffer")
    G.render.spectrum(obj, cfg.shader or "ps_vis_hdr_ring", pulse, 0, cfg.vis_hdr_glow ~= 0 and gint or 0, w, h)
end

function B.circular_layout(obj, cfg)
    obj = B.bind(obj)
    local raw_type   = _G.type
    local math_cos   = math.cos
    local math_floor = math.floor
    local math_max   = math.max
    local math_min   = math.min
    local math_pi    = math.pi
    local math_sin   = math.sin
    local math_tan   = math.tan
    local DEG2RAD    = math_pi / 180.0

    local function safe_clamp(v, lo, hi, def)
        if raw_type(v) ~= "number" or not (v >= -1e300 and v <= 1e300) then return def end
        if not (v >= lo) then return lo end
        if not (v <= hi) then return hi end
        return v
    end

    local mode   = math_floor(safe_clamp(cfg.co_mode, 0, 3, 0) + 0.5)
    local axis   = math_floor(safe_clamp(cfg.co_axis, 0, 2, 1) + 0.5)
    local face   = math_floor(safe_clamp(cfg.co_face, 0, 3, 1) + 0.5)
    local rad    = safe_clamp(cfg.co_rad, -4000.0, 4000.0, 260.0)
    local ang_d  = safe_clamp(cfg.co_ang, -3600.0, 3600.0, 0.0) + safe_clamp(cfg.co_spd, -720.0, 720.0, 0.0) * safe_clamp(obj.time, 0.0, 1e6, 0.0)
    local pitch  = safe_clamp(cfg.co_pitch, -2000.0, 2000.0, 0.0)
    local sides  = math_floor(safe_clamp(cfg.co_sides, 3, 72, 12) + 0.5)
    local rings  = math_floor(safe_clamp(cfg.co_rings, 1, 48, 8) + 0.5)
    local arc_d  = safe_clamp(cfg.co_arc, 10.0, 360.0, 360.0)
    local bend_f = safe_clamp(cfg.co_bend, 0.0, 500.0, 100.0) * 0.01
    local twist  = safe_clamp(cfg.co_twist, -720.0, 720.0, 0.0)
    local gap    = safe_clamp(cfg.co_gap, -200.0, 200.0, 0.0)
    local inward = (cfg.co_inward ~= 0)

    if mode == 0 then
        local idx = math_floor(safe_clamp(obj.index, 0, 100000, 0))
        local num = math_max(1, math_floor(safe_clamp(obj.num, 1, 100000, 1)))
        local step_a = (num > 1) and (arc_d * (idx / num)) or 0.0
        local total_a = ang_d + step_a
        local ar = total_a * DEG2RAD
        local ca, sa = math_cos(ar), math_sin(ar)
        local ax_off = pitch * (total_a / 360.0)
        local dx, dy, dz = 0.0, 0.0, 0.0
        local drx, dry, drz = 0.0, 0.0, 0.0

        if axis == 0 then
            -- Orbit in YZ plane around X axis
            dx, dy, dz = ax_off, -rad * sa, -rad * ca
            if face == 1 then drx = total_a
            elseif face == 2 then drx = total_a + 180.0
            elseif face == 3 then drx = total_a + 90.0 end
        elseif axis == 1 then
            -- Orbit in XZ plane around Y axis
            dx, dy, dz = rad * sa, ax_off, -rad * ca
            if face == 1 then dry = -total_a
            elseif face == 2 then dry = -total_a + 180.0
            elseif face == 3 then dry = -total_a + 90.0 end
        else
            -- Orbit in XY plane around Z axis
            dx, dy, dz = rad * sa, -rad * ca, ax_off
            if face == 1 then drz = total_a
            elseif face == 2 then drz = total_a + 180.0
            elseif face == 3 then drz = total_a + 90.0 end
        end

        obj.ox = safe_clamp(obj.ox, -1e5, 1e5, 0.0) + dx
        obj.oy = safe_clamp(obj.oy, -1e5, 1e5, 0.0) + dy
        obj.oz = safe_clamp(obj.oz, -1e5, 1e5, 0.0) + dz
        obj.rx = safe_clamp(obj.rx, -1e5, 1e5, 0.0) + drx
        obj.ry = safe_clamp(obj.ry, -1e5, 1e5, 0.0) + dry
        obj.rz = safe_clamp(obj.rz, -1e5, 1e5, 0.0) + drz
        return
    end

    local w, h = obj.getpixel()
    if raw_type(w) ~= "number" or raw_type(h) ~= "number" or not (w >= 1 and w <= 8192 and h >= 1 and h <= 8192) then return end

    if B.render.quads(obj,8,{axis=axis,rad=rad,angle=ang_d,sides=sides,rings=rings,
        arc=arc_d,bend=bend_f,twist=twist,gap=gap,inward=inward and 1 or 0},w,h,mode) then return end

    local function orient_axis(vx, vy, vz)
        if axis == 0 then return vy, -vx, vz
        elseif axis == 2 then return vx, vz, -vy end
        return vx, vy, vz
    end

    local verts, vn = {}, 0
    local function push_q(x0, y0, z0, u0, v0, x1, y1, z1, u1, v1, x2, y2, z2, u2, v2, x3, y3, z3, u3, v3)
        local ax0, ay0, az0 = orient_axis(x0, y0, z0)
        local ax1, ay1, az1 = orient_axis(x1, y1, z1)
        local ax2, ay2, az2 = orient_axis(x2, y2, z2)
        local ax3, ay3, az3 = orient_axis(x3, y3, z3)
        if inward then
            verts[vn + 1] = { ax3, ay3, az3, 1.0 - u3, v3 }
            verts[vn + 2] = { ax2, ay2, az2, 1.0 - u2, v2 }
            verts[vn + 3] = { ax1, ay1, az1, 1.0 - u1, v1 }
            verts[vn + 4] = { ax0, ay0, az0, 1.0 - u0, v0 }
        else
            verts[vn + 1] = { ax0, ay0, az0, u0, v0 }
            verts[vn + 2] = { ax1, ay1, az1, u1, v1 }
            verts[vn + 3] = { ax2, ay2, az2, u2, v2 }
            verts[vn + 4] = { ax3, ay3, az3, u3, v3 }
        end
        vn = vn + 4
    end

    if mode == 1 then
        -- Polygonal prism UV mapping (flat panel segments)
        local seg_w = w / sides
        local seg_h = h / rings
        local half_sw, half_sh = seg_w * 0.5, seg_h * 0.5
        local tan_p = math_tan(math_pi / sides)
        local r_base = (tan_p > 1e-4) and (half_sw / tan_p) or (w / 6.2831853)
        local r_eff = math_max(4.0, r_base + (rad - 260.0))
        local total_h = h + (rings - 1) * gap
        local du, dv = 1.0 / sides, 1.0 / rings
        for ri = 0, rings - 1 do
            local cy = -total_h * 0.5 + half_sh + ri * (seg_h + gap)
            local y0, y1 = cy - half_sh, cy + half_sh
            local tw_r = twist * ((ri / math_max(1, rings - 1)) - 0.5)
            local v0, v1 = ri * dv, (ri + 1) * dv
            for si = 0, sides - 1 do
                local a = (ang_d + tw_r + (si + 0.5) * (arc_d / sides)) * DEG2RAD
                local sA, cA = math_sin(a), math_cos(a)
                local cx, cz = r_eff * sA, -r_eff * cA
                local tx, tz = half_sw * cA, half_sw * sA
                local u0, u1 = si * du, (si + 1) * du
                push_q(cx - tx, y0, cz - tz, u0, v0, cx + tx, y0, cz + tz, u1, v0,
                       cx + tx, y1, cz + tz, u1, v1, cx - tx, y1, cz - tz, u0, v1)
            end
        end
    elseif mode == 2 then
        -- Smooth curved cylinder UV mapping with continuous flat->cylinder bend (0..500%)
        local R = math_max(8.0, rad)
        local hh = h * 0.5
        local arc_r = arc_d * DEG2RAD
        local ca_g, sa_g = math_cos(ang_d * DEG2RAD), math_sin(ang_d * DEG2RAD)
        local function cyl_pt(u, y_v, tw)
            local lx, lz
            if bend_f <= 1e-4 then
                lx = (u - 0.5) * (R * arc_r) + tw * R
                lz = -R
            else
                local rb = math_max(4.0, R / bend_f)
                local a = (u - 0.5) * (arc_r * bend_f) + tw
                lx = rb * math_sin(a)
                lz = -rb * math_cos(a) + (rb - R)
            end
            return lx * ca_g - lz * sa_g, y_v, lx * sa_g + lz * ca_g
        end
        for ri = 0, rings - 1 do
            local v0, v1 = ri / rings, (ri + 1) / rings
            local y0, y1 = -hh + v0 * h, -hh + v1 * h
            local tw0 = (v0 - 0.5) * twist * DEG2RAD
            local tw1 = (v1 - 0.5) * twist * DEG2RAD
            for si = 0, sides - 1 do
                local u0, u1 = si / sides, (si + 1) / sides
                local x00, y00, z00 = cyl_pt(u0, y0, tw0)
                local x10, y10, z10 = cyl_pt(u1, y0, tw0)
                local x11, y11, z11 = cyl_pt(u1, y1, tw1)
                local x01, y01, z01 = cyl_pt(u0, y1, tw1)
                push_q(x00, y00, z00, u0, v0, x10, y10, z10, u1, v0,
                       x11, y11, z11, u1, v1, x01, y01, z01, u0, v1)
            end
        end
    else
        -- Smooth spherical patch UV mapping with continuous flat->sphere bend (0..500%)
        local R = math_max(8.0, rad)
        local lon_r = arc_d * DEG2RAD
        local lat_r = math_min(math_pi, math_max(0.1, (arc_d / 360.0) * math_pi))
        local ca_g, sa_g = math_cos(ang_d * DEG2RAD), math_sin(ang_d * DEG2RAD)
        local function sph_pt(u, v)
            local lx, ly, lz
            if bend_f <= 1e-4 then
                lx = (u - 0.5) * (R * lon_r)
                ly = (v - 0.5) * (R * lat_r)
                lz = -R
            else
                local rb = math_max(4.0, R / bend_f)
                local th = (u - 0.5) * (lon_r * bend_f)
                local ph = math_max(-math_pi * 0.5, math_min(math_pi * 0.5, (v - 0.5) * (lat_r * bend_f)))
                local cp, sp = math_cos(ph), math_sin(ph)
                lx = rb * cp * math_sin(th)
                ly = rb * sp
                lz = -rb * cp * math_cos(th) + (rb - R)
            end
            return lx * ca_g - lz * sa_g, ly, lx * sa_g + lz * ca_g
        end
        for ri = 0, rings - 1 do
            local v0, v1 = ri / rings, (ri + 1) / rings
            for si = 0, sides - 1 do
                local u0, u1 = si / sides, (si + 1) / sides
                local x00, y00, z00 = sph_pt(u0, v0)
                local x10, y10, z10 = sph_pt(u1, v0)
                local x11, y11, z11 = sph_pt(u1, v1)
                local x01, y01, z01 = sph_pt(u0, v1)
                push_q(x00, y00, z00, u0, v0, x10, y10, z10, u1, v0,
                       x11, y11, z11, u1, v1, x01, y01, z01, u0, v1)
            end
        end
    end
    if vn >= 4 then obj.drawpoly(verts, 4, 1.0) end
end

function B.kinetic_shapes(obj, cfg)
    local raw_type   = _G.type
    local math_abs   = math.abs
    local math_cos   = math.cos
    local math_floor = math.floor
    local math_max   = math.max
    local math_min   = math.min
    local math_pi    = math.pi
    local math_sin   = math.sin
    local math_sqrt  = math.sqrt
    local table_sort = table.sort
    local TWO_PI     = 2.0 * math_pi
    local DEG2RAD    = math_pi / 180.0

    local function safe_clamp(v, lo, hi, def)
        if raw_type(v) ~= "number" or not (v >= -1e300 and v <= 1e300) then return def end
        if not (v >= lo) then return lo end
        if not (v <= hi) then return hi end
        return v
    end
    local function hex_rgb01(col)
        local c = math_floor(safe_clamp(tonumber(col), 0, 16777215, 0))
        return (math_floor(c / 65536) % 256) / 255.0, (math_floor(c / 256) % 256) / 255.0, (c % 256) / 255.0
    end

    local w     = math_floor(safe_clamp(cfg.kn_w, 64, 4096, 1280) + 0.5)
    local h     = math_floor(safe_clamp(cfg.kn_h, 64, 4096, 720) + 0.5)
    local mode  = math_floor(safe_clamp(cfg.kn_mode, 0, 3, 0) + 0.5)
    local sz    = safe_clamp(cfg.kn_sz, 12, 600, 90)
    local N     = math_floor(safe_clamp(cfg.kn_sides, 3, 16, 5) + 0.5)
    local thick = safe_clamp(cfg.kn_thick, 8, 400, 72)
    local spd   = safe_clamp(cfg.kn_spd, -500, 500, 140)
    local slope = safe_clamp(cfg.kn_slope, -60, 60, 0) * DEG2RAD
    local grav  = safe_clamp(cfg.kn_grav, 100, 4000, 1400)
    local rest  = safe_clamp(cfg.kn_rest, 10, 98, 82) * 0.01
    local trail = math_floor(safe_clamp(cfg.kn_trail, 0, 48, 16) + 0.5)
    local lw_f  = safe_clamp(cfg.kn_lw, 0, 100, 0) * 0.01
    local sd    = math_floor(safe_clamp(cfg.kn_seed, 1, 9999, 2026) + 0.5)
    local sd_u1 = (math_sin(sd * 127.1 + 31.7) * 43758.5453123) % 1.0
    local sd_u2 = (math_sin(sd * 311.7 + 73.3) * 43758.5453123) % 1.0
    local t     = safe_clamp(cfg.motion_time or obj.time, 0, 1e6, 0)
    local c1r, c1g, c1b = hex_rgb01(cfg.kn_c1)
    local c2r, c2g, c2b = hex_rgb01(cfg.kn_c2)

    obj.setoption("drawtarget", "tempbuffer", w, h)
    obj.clearbuffer("tempbuffer", w, h)
    local batch = B.render.color_batch()
    local push_tri = batch.triangle
    local function push_seg(x0, y0, x1, y1, hw, r, g, b, a)
        local dx, dy = x1 - x0, y1 - y0
        local l = math_sqrt(dx*dx + dy*dy)
        if l < 1e-4 then return end
        local nx, ny = (-dy/l)*hw, (dx/l)*hw
        push_tri(x0+nx, y0+ny, x1+nx, y1+ny, x1-nx, y1-ny, r, g, b, a)
        push_tri(x0+nx, y0+ny, x1-nx, y1-ny, x0-nx, y0-ny, r, g, b, a)
    end

    local function rolling_center_and_angle(R, sides, step_pos)
        local half_sec = math_pi / sides
        local edge_l = 2.0 * R * math_sin(half_sec)
        local apothem = R * math_cos(half_sec)
        local step_i = math_floor(step_pos)
        local frac_s = step_pos - step_i
        local piv_x = (step_i + 0.5) * edge_l
        local rot_step = frac_s * (TWO_PI / sides)
        local cx_rel = -edge_l * 0.5
        local cy_rel = -apothem
        local ca, sa = math_cos(rot_step), math_sin(rot_step)
        local cx = piv_x + cx_rel * ca - cy_rel * sa
        local cy = cx_rel * sa + cy_rel * ca
        local total_rot = step_pos * (TWO_PI / sides)
        return cx, cy, total_rot, edge_l
    end

    if mode == 0 or mode == 1 then
        local R = sz
        local half_sec = math_pi / N
        local edge_l = 2.0 * R * math_sin(half_sec)
        local span_w = w * 0.84
        local dist = (spd * t + sd_u1 * edge_l * 4.0) % math_max(span_w, edge_l)
        local step_pos = (dist - span_w * 0.5) / math_max(edge_l, 1.0)
        local cx0, cy0, total_rot = rolling_center_and_angle(R, N, step_pos)
        local ground_y = h * 0.24
        local cs, ss = math_cos(slope), math_sin(slope)
        local function to_world(lx, ly)
            return lx * cs - ly * ss, ground_y + lx * ss + ly * cs
        end
        local gx0, gy0 = to_world(-w * 0.52, 0)
        local gx1, gy1 = to_world( w * 0.52, 0)
        push_seg(gx0, gy0, gx1, gy1, 2.0, c2r, c2g, c2b, 0.55)

        local base_ang = math_pi * 0.5 + half_sec
        if mode == 0 then
            local pts = {}
            for k = 0, N - 1 do
                local a = base_ang + total_rot + (k / N) * TWO_PI
                local wx, wy = to_world(cx0 + math_cos(a) * R, cy0 + math_sin(a) * R)
                pts[k + 1] = { wx, wy }
            end
            local wcx, wcy = to_world(cx0, cy0)
            if lw_f < 0.02 then
                for k = 1, N do
                    local p0, p1 = pts[k], pts[(k % N) + 1]
                    local sh = 0.78 + 0.25 * (k / N)
                    push_tri(wcx, wcy, p0[1], p0[2], p1[1], p1[2], c1r*sh, c1g*sh, c1b*sh, 0.96)
                end
            else
                local hw = math_max(2.0, R * lw_f * 0.25)
                for k = 1, N do
                    local p0, p1 = pts[k], pts[(k % N) + 1]
                    push_seg(p0[1], p0[2], p1[1], p1[2], hw, c1r, c1g, c1b, 0.98)
                end
            end
            push_seg(wcx, wcy, pts[1][1], pts[1][2], 2.5, c2r, c2g, c2b, 0.95)
        else
            local focal = math_max(w, h) * 1.15
            local cam_z = focal * 1.1
            local pitch, yaw = 0.32, 0.36
            local cp, sp = math_cos(pitch), math_sin(pitch)
            local cy_a, sy_a = math_cos(yaw), math_sin(yaw)
            local function proj3(x, y, z)
                local x1 = x * cy_a - z * sy_a
                local z1 = x * sy_a + z * cy_a
                local y2 = y * cp - z1 * sp
                local z2 = y * sp + z1 * cp
                local sc = focal / math_max(cam_z + z2, 120.0)
                return x1 * sc, y2 * sc, z2
            end
            local hz = thick * 0.5
            local f_pts, b_pts = {}, {}
            for k = 0, N - 1 do
                local a = base_ang + total_rot + (k / N) * TWO_PI
                local wx, wy = to_world(cx0 + math_cos(a) * R, cy0 + math_sin(a) * R)
                f_pts[k + 1] = { proj3(wx, wy, -hz) }
                b_pts[k + 1] = { proj3(wx, wy,  hz) }
            end
            local wcx, wcy = to_world(cx0, cy0)
            local fcx, fcy, fcz = proj3(wcx, wcy, -hz)
            local bcx, bcy, bcz = proj3(wcx, wcy,  hz)
            local faces = {}
            for k = 1, N do
                local kn = (k % N) + 1
                local f0, f1, b0, b1 = f_pts[k], f_pts[kn], b_pts[k], b_pts[kn]
                local sh_side = 0.55 + 0.42 * math_abs(math_cos((k / N) * TWO_PI + total_rot))
                faces[#faces+1] = { z = 0.25*(f0[3]+f1[3]+b1[3]+b0[3]), q = { f0[1],f0[2], f1[1],f1[2], b1[1],b1[2], b0[1],b0[2] }, r=c2r*sh_side, g=c2g*sh_side, b=c2b*sh_side }
                faces[#faces+1] = { z = (fcz+f0[3]+f1[3])/3.0, tri = { fcx,fcy, f0[1],f0[2], f1[1],f1[2] }, r=c1r*1.05, g=c1g*1.05, b=c1b*1.05 }
                faces[#faces+1] = { z = (bcz+b0[3]+b1[3])/3.0, tri = { bcx,bcy, b1[1],b1[2], b0[1],b0[2] }, r=c1r*0.65, g=c1g*0.65, b=c1b*0.65 }
            end
            table_sort(faces, function(a, b) return a.z > b.z end)
            for i = 1, #faces do
                local fc = faces[i]
                if fc.tri then
                    local tr = fc.tri
                    push_tri(tr[1], tr[2], tr[3], tr[4], tr[5], tr[6], fc.r, fc.g, fc.b, 0.96)
                else
                    local q = fc.q
                    push_tri(q[1],q[2], q[3],q[4], q[5],q[6], fc.r, fc.g, fc.b, 0.96)
                    push_tri(q[1],q[2], q[5],q[6], q[7],q[8], fc.r, fc.g, fc.b, 0.96)
                end
            end
        end
    elseif mode == 2 then
        local bw, bh = w * 0.40, h * 0.36
        local R = math_min(sz * 0.5, math_min(bw, bh) * 0.45)
        local sub_dt = 1.0 / 120.0
        local steps = math_min(math_floor(t / sub_dt + 0.5), 4800)
        local px, py = -bw * (0.45 + 0.35 * sd_u1), -bh * (0.35 + 0.40 * sd_u2)
        local vx, vy = spd * (2.0 + 0.8 * sd_u1), -120.0 - 160.0 * sd_u2
        local sq_x, sq_y = 1.0, 1.0
        local hist = {}
        for st = 1, steps do
            vy = vy + grav * sub_dt
            px = px + vx * sub_dt
            py = py + vy * sub_dt
            sq_x = sq_x + (1.0 - sq_x) * 0.14
            sq_y = sq_y + (1.0 - sq_y) * 0.14
            if py + R > bh then
                py = bh - R
                if math_abs(vy) > 45.0 then
                    local imp = math_min(0.42, math_abs(vy) / 2200.0)
                    sq_x, sq_y = 1.0 + imp, 1.0 / (1.0 + imp)
                    vy = -vy * rest
                    vx = vx * 0.97
                else
                    vy = 0.0
                end
            elseif py - R < -bh then
                py = -bh + R; vy = -vy * rest
            end
            if px + R > bw then
                px = bw - R; vx = -vx * rest; sq_x, sq_y = 0.78, 1.28
            elseif px - R < -bw then
                px = -bw + R; vx = -vx * rest; sq_x, sq_y = 0.78, 1.28
            end
            if trail > 0 and st > steps - trail * 4 and (st % 4 == 0) then
                hist[#hist + 1] = { px, py }
            end
        end
        push_seg(-bw, bh, bw, bh, 2.0, c2r, c2g, c2b, 0.5)
        for hi = 1, #hist do
            local u = hi / math_max(#hist, 1)
            local tr = R * (0.25 + 0.55 * u)
            local al = u * u * 0.45
            for s = 0, 11 do
                local a0, a1 = (s/12)*TWO_PI, ((s+1)/12)*TWO_PI
                push_tri(hist[hi][1], hist[hi][2], hist[hi][1]+math_cos(a0)*tr, hist[hi][2]+math_sin(a0)*tr, hist[hi][1]+math_cos(a1)*tr, hist[hi][2]+math_sin(a1)*tr, c2r, c2g, c2b, al)
            end
        end
        local rx, ry = R * sq_x, R * sq_y
        for s = 0, 27 do
            local a0, a1 = (s/28)*TWO_PI, ((s+1)/28)*TWO_PI
            local sh = 0.72 + 0.32 * math_cos(a0 + 0.8)
            push_tri(px, py, px + math_cos(a0)*rx, py + math_sin(a0)*ry, px + math_cos(a1)*rx, py + math_sin(a1)*ry, c1r*sh, c1g*sh, c1b*sh, 0.98)
        end
    else
        local segs = 48
        local body_len = math_max(120.0, sz * 4.2)
        local base_h = math_max(12.0, thick * 0.55)
        local phase = t * (spd * 0.045) + sd_u1 * TWO_PI
        local crawl_x = ((spd * 0.45 * t + sd_u2 * w + w * 0.5) % w) - w * 0.5
        local prev_tx, prev_ty, prev_bx, prev_by = nil, nil, nil, nil
        for i = 0, segs do
            local u = i / segs
            local pinch = 1.0 + 0.14 * math_sin(phase - u * TWO_PI * 1.5)
            local lx = crawl_x + (u - 0.5) * body_len * pinch
            local taper = math_sin(u * math_pi)
            local wave = math_max(0.0, math_sin(u * TWO_PI * 1.5 - phase)) * base_h * 0.85 * taper
            local hh = base_h * (0.20 + 0.85 * taper)
            local top_y = -wave - hh
            local bot_y = -wave * 0.55 + hh * 0.25
            if prev_tx ~= nil then
                local cr = c1r + (c2r - c1r) * u
                local cg = c1g + (c2g - c1g) * u
                local cb = c1b + (c2b - c1b) * u
                push_tri(prev_tx, prev_ty, lx, top_y, lx, bot_y, cr, cg, cb, 0.96)
                push_tri(prev_tx, prev_ty, lx, bot_y, prev_bx, prev_by, cr*0.82, cg*0.82, cb*0.82, 0.96)
            end
            prev_tx, prev_ty, prev_bx, prev_by = lx, top_y, lx, bot_y
        end
    end

    batch.draw(obj,false)
    obj.copybuffer("object", "tempbuffer")
    obj.setoption("drawtarget", "framebuffer")
end

function B.sequential_shapes(obj, cfg)
    local raw_type   = _G.type
    local math_abs   = math.abs
    local math_cos   = math.cos
    local math_floor = math.floor
    local math_max   = math.max
    local math_min   = math.min
    local math_pi    = math.pi
    local math_sin   = math.sin
    local math_sqrt  = math.sqrt
    local TWO_PI     = 2.0 * math_pi
    local DEG2RAD    = math_pi / 180.0

    local function safe_clamp(v, lo, hi, def)
        if raw_type(v) ~= "number" or not (v >= -1e300 and v <= 1e300) then return def end
        if not (v >= lo) then return lo end
        if not (v <= hi) then return hi end
        return v
    end
    local function hex_rgb01(col)
        local c = math_floor(safe_clamp(tonumber(col), 0, 16777215, 0))
        return (math_floor(c / 65536) % 256) / 255.0, (math_floor(c / 256) % 256) / 255.0, (c % 256) / 255.0
    end
    local function hash01(k, sd)
        local s = math_sin(k * 127.1 + sd * 311.7) * 43758.5453123
        return s - math_floor(s)
    end
    local function ease_out_back(u)
        if u <= 0.0 then return 0.0 elseif u >= 1.0 then return 1.0 end
        local x = u - 1.0
        return 1.0 + 2.4 * x * x * x + 1.4 * x * x
    end

    local w     = math_floor(safe_clamp(cfg.sq_w, 64, 4096, 1280) + 0.5)
    local h     = math_floor(safe_clamp(cfg.sq_h, 64, 4096, 720) + 0.5)
    local mode  = math_floor(safe_clamp(cfg.sq_mode, 0, 3, 0) + 0.5)
    local order = math_floor(safe_clamp(cfg.sq_order, 0, 3, 0) + 0.5)
    local prog  = safe_clamp(cfg.sq_prog, 0, 100, 85) * 0.01
    local rows  = math_floor(safe_clamp(cfg.sq_rows, 1, 16, 4) + 0.5)
    local cols  = math_floor(safe_clamp(cfg.sq_cols, 1, 32, 8) + 0.5)
    local bw    = safe_clamp(cfg.sq_bw, 8, 400, 56)
    local bh    = safe_clamp(cfg.sq_bh, 8, 400, 56)
    local gap   = safe_clamp(cfg.sq_gap, 0, 200, 18)
    local ang   = safe_clamp(cfg.sq_ang, -360, 360, 0) * DEG2RAD
    local delay = safe_clamp(cfg.sq_delay, 0, 90, 45) * 0.01
    local lw_f  = safe_clamp(cfg.sq_lw, 0, 100, 0) * 0.01
    local sd    = math_floor(safe_clamp(cfg.sq_seed, 1, 9999, 2026) + 0.5)
    local t     = safe_clamp(cfg.motion_time or obj.time, 0, 1e6, 0)
    local c1r, c1g, c1b = hex_rgb01(cfg.sq_c1)
    local c2r, c2g, c2b = hex_rgb01(cfg.sq_c2)

    local function item_prog(idx, total)
        local u = (total > 1) and ((idx - 1) / (total - 1)) or 0.0
        if order == 1 then u = 1.0 - u
        elseif order == 2 then u = math_abs(u * 2.0 - 1.0)
        elseif order == 3 then u = hash01(idx, sd) end
        local win = math_max(0.08, 1.0 - delay)
        local p = (prog - u * delay) / win
        if p < 0.0 then p = 0.0 elseif p > 1.0 then p = 1.0 end
        return p
    end

    obj.setoption("drawtarget", "tempbuffer", w, h)
    obj.clearbuffer("tempbuffer", w, h)
    local batch = B.render.color_batch()
    local push_tri = batch.triangle
    local function push_poly(cx, cy, rx, ry, sides, rot0, hollow_f, r, g, b, a)
        if rx <= 0.3 or ry <= 0.3 or a <= 0.01 then return end
        if hollow_f < 0.02 then
            for s = 0, sides - 1 do
                local a0, a1 = rot0 + (s/sides)*TWO_PI, rot0 + ((s+1)/sides)*TWO_PI
                push_tri(cx, cy, cx+math_cos(a0)*rx, cy+math_sin(a0)*ry, cx+math_cos(a1)*rx, cy+math_sin(a1)*ry, r, g, b, a)
            end
        else
            local ri_f = math_max(0.05, 1.0 - hollow_f)
            for s = 0, sides - 1 do
                local a0, a1 = rot0 + (s/sides)*TWO_PI, rot0 + ((s+1)/sides)*TWO_PI
                local c0, s0, c1, s1 = math_cos(a0), math_sin(a0), math_cos(a1), math_sin(a1)
                local x0, y0 = cx + c0*rx, cy + s0*ry
                local x1, y1 = cx + c1*rx, cy + s1*ry
                local ix0, iy0 = cx + c0*rx*ri_f, cy + s0*ry*ri_f
                local ix1, iy1 = cx + c1*rx*ri_f, cy + s1*ry*ri_f
                push_tri(ix0, iy0, x0, y0, x1, y1, r, g, b, a)
                push_tri(ix0, iy0, x1, y1, ix1, iy1, r, g, b, a)
            end
        end
    end

    if mode == 0 then
        local total = rows * cols
        local step_x, step_y = bw + gap, bh + gap
        local x0 = -(cols - 1) * step_x * 0.5
        local y0 = -(rows - 1) * step_y * 0.5
        local idx = 0
        for r = 0, rows - 1 do
            for c = 0, cols - 1 do
                idx = idx + 1
                local p = item_prog(idx, total)
                if p > 1e-4 then
                    local sc = math_max(0.0, (cfg.custom_ease and p or ease_out_back(p)))
                    local u = (total > 1) and ((idx - 1) / (total - 1)) or 0.0
                    local cr, cg, cb = c1r + (c2r - c1r) * u, c1g + (c2g - c1g) * u, c1b + (c2b - c1b) * u
                    push_poly(x0 + c * step_x, y0 + r * step_y, bw * 0.5 * sc, bh * 0.5 * sc, 4, ang + math_pi * 0.25, lw_f, cr, cg, cb, math_min(1.0, p * 2.2))
                end
            end
        end
    elseif mode == 1 then
        local n_bars = cols
        local step_x = bw + gap
        local start_x = -(n_bars - 1) * step_x * 0.5
        local ca, sa = math_cos(ang), math_sin(ang)
        local function rot(x, y) return x * ca - y * sa, x * sa + y * ca end
        local bar_h_full = bh * math_max(2.0, rows)
        for i = 1, n_bars do
            local p = item_prog(i, n_bars)
            if p > 1e-4 then
                local ep = cfg.custom_ease and p or 1.0 - (1.0 - p) * (1.0 - p) * (1.0 - p)
                local u = (n_bars > 1) and ((i - 1) / (n_bars - 1)) or 0.0
                local cr, cg, cb = c1r + (c2r - c1r) * u, c1g + (c2g - c1g) * u, c1b + (c2b - c1b) * u
                local cx = start_x + (i - 1) * step_x
                local hw = bw * 0.5
                local y_bot = bar_h_full * 0.5
                local y_top = y_bot - bar_h_full * ep
                local ax, ay = rot(cx - hw, y_top); local bx, by = rot(cx + hw, y_top)
                local cxp, cyp = rot(cx + hw, y_bot); local dx, dy = rot(cx - hw, y_bot)
                push_tri(ax, ay, bx, by, cxp, cyp, cr, cg, cb, 0.96)
                push_tri(ax, ay, cxp, cyp, dx, dy, cr, cg, cb, 0.96)
            end
        end
    elseif mode == 2 then
        local blades = math_max(3, cols)
        local inner_r = math_max(12.0, gap * 1.4)
        local outer_r = inner_r + bh * 2.6
        local rot_all = ang + t * 1.35
        for i = 1, blades do
            local p = item_prog(i, blades)
            if p > 1e-4 then
                local ep = (cfg.custom_ease and p or ease_out_back(p))
                local u = (i - 1) / blades
                local cr, cg, cb = c1r + (c2r - c1r) * u, c1g + (c2g - c1g) * u, c1b + (c2b - c1b) * u
                local a0 = rot_all + u * TWO_PI
                local span_a = (TWO_PI / blades) * 0.52 * math_min(1.0, ep)
                local r_o = inner_r + (outer_r - inner_r) * math_min(1.15, ep)
                local twist_a = 0.28 + (bw * 0.004)
                local p0x, p0y = math_cos(a0) * inner_r, math_sin(a0) * inner_r
                local p1x, p1y = math_cos(a0 + span_a) * inner_r, math_sin(a0 + span_a) * inner_r
                local p2x, p2y = math_cos(a0 + span_a + twist_a) * r_o, math_sin(a0 + span_a + twist_a) * r_o
                local p3x, p3y = math_cos(a0 + twist_a * 0.45) * r_o, math_sin(a0 + twist_a * 0.45) * r_o
                push_tri(p0x, p0y, p1x, p1y, p2x, p2y, cr, cg, cb, 0.95)
                push_tri(p0x, p0y, p2x, p2y, p3x, p3y, cr * 0.85, cg * 0.85, cb * 0.85, 0.95)
            end
        end
    else
        local rings = math_max(1, math_min(7, rows))
        local hex_r = math_max(10.0, bw * 0.6)
        local pitch = hex_r * 1.7320508 + gap
        local cells = {}
        for q = -rings, rings do
            for r = -rings, rings do
                local s = -q - r
                local dist = math_max(math_abs(q), math_max(math_abs(r), math_abs(s)))
                if dist <= rings then
                    cells[#cells + 1] = {
                        px = pitch * (q + r * 0.5),
                        py = pitch * (r * 0.8660254),
                        ring = dist
                    }
                end
            end
        end
        local total = #cells
        for i = 1, total do
            local c = cells[i]
            local p = item_prog(i, total)
            if p > 1e-4 then
                local sc = math_max(0.0, (cfg.custom_ease and p or ease_out_back(p)))
                local u = c.ring / math_max(rings, 1)
                local cr, cg, cb = c1r + (c2r - c1r) * u, c1g + (c2g - c1g) * u, c1b + (c2b - c1b) * u
                push_poly(c.px, c.py, hex_r * sc, hex_r * sc, 6, ang + math_pi / 6.0, lw_f, cr, cg, cb, math_min(1.0, p * 2.0))
            end
        end
    end

    batch.draw(obj,false)
    obj.copybuffer("object", "tempbuffer")
    obj.setoption("drawtarget", "framebuffer")
end

local function split_context(o)
    local info = B.bus.raw().split_pieces
    if info and info.id == o.id and info.layer == o.layer and info.num == o.num
        and info:matches(o) then return info end
end

function B.split_delay_disabled(o)
    local info = split_context(o)
    return info and info.isolate
end

do
    local shuffle
    local function shuffled(i,n,seed)
        if not shuffle or n~=shuffle.n or seed~=shuffle.seed then
            local r = {n=n,seed=seed}
            local state = (seed+1)*48271 % 2147483647
            for k=1,n do
                state = (state*48271) % 2147483647
                local j = math.floor(state*k/2147483647)+1
                r[k],r[j] = r[j],k-1
                if k==j then r[k]=k-1 end
            end
            shuffle = r
        end
        return (shuffle[i+1] or 0)/(n-1)
    end

    local function coordinate(ord,x,y)
        if ord==6 then return x elseif ord==7 then return y
        elseif ord==8 then return math.abs(x) elseif ord==9 then return math.abs(y)
        elseif ord==10 then return math.sqrt(x*x+y*y)
        elseif ord==11 then return x+y end
        return 0
    end

    function B.piece_order(o,ord,i,n,seed)
        if n<=1 then return 0 end
        if ord==12 then return shuffled(i,n,seed) end
        if ord==13 then return 0 end
        local info=split_context(o)
        if info and info.points[i+1] then
            local ranks=info[ord]
            if not ranks then
                ranks={}
                local lo,hi=math.huge,-math.huge
                for j,p in ipairs(info.points) do
                    local v=coordinate(ord,p[1],p[2])
                    ranks[j]=v
                    lo,hi=math.min(lo,v),math.max(hi,v)
                end
                for j,v in ipairs(ranks) do ranks[j]=(v-lo)/math.max(1e-6,hi-lo) end
                info[ord]=ranks
            end
            return ranks[i+1]
        end
        local x=((o.ox or 0)-(o.cx or 0))/math.max(1,(o.screen_w or 1)*.5)
        local y=((o.oy or 0)-(o.cy or 0))/math.max(1,(o.screen_h or 1)*.5)
        local v=coordinate(ord,x,y)
        if ord==6 or ord==7 then v=.5+.5*v elseif ord==11 then v=.5+.25*v end
        return math.max(0,math.min(1,v))
    end
end

function B.individual_delay(obj, cfg)
    if B.split_delay_disabled(obj) then return end
    local raw_type   = _G.type
    local math_abs   = math.abs
    local math_cos   = math.cos
    local math_exp   = math.exp
    local math_floor = math.floor
    local math_max   = math.max
    local math_min   = math.min
    local math_sin   = math.sin
    local math_sqrt  = math.sqrt
    local math_pi    = math.pi
    local DEG2RAD    = math.pi / 180.0

    local function safe_clamp(v, lo, hi, def)
        if raw_type(v) ~= "number" or not (v >= -1e300 and v <= 1e300) then return def end
        if not (v >= lo) then return lo end
        if not (v <= hi) then return hi end
        return v
    end

    local function quat_from_euler_deg(rx, ry, rz)
        local hx, hy, hz = rx * DEG2RAD * 0.5, ry * DEG2RAD * 0.5, rz * DEG2RAD * 0.5
        local cx, sx = math_cos(hx), math_sin(hx)
        local cy, sy = math_cos(hy), math_sin(hy)
        local cz, sz = math_cos(hz), math_sin(hz)
        return cx * cy * cz - sx * sy * sz, cx * sy * sz + sx * cy * cz,
               cx * sy * cz - sx * cy * sz, cx * cy * sz + sx * sy * cz
    end

    local function quat_rot(qw, qx, qy, qz, vx, vy, vz)
        local tx = 2.0 * (qy * vz - qz * vy)
        local ty = 2.0 * (qz * vx - qx * vz)
        local tz = 2.0 * (qx * vy - qy * vx)
        return vx + qw * tx + (qy * tz - qz * ty),
               vy + qw * ty + (qz * tx - qx * tz),
               vz + qw * tz + (qx * ty - qy * tx)
    end

    local function sample_kin_frame(kin, f_q)
        if raw_type(kin) ~= "table" or raw_type(kin.history) ~= "table" then return nil end
        local hist = kin.history
        local f0 = math_floor(f_q)
        local f1 = f0 + 1
        local frac = f_q - f0
        local s0, s1 = hist[f0], hist[f1]
        if s0 and s1 then
            return {
                x = s0.x + (s1.x - s0.x) * frac, y = s0.y + (s1.y - s0.y) * frac, z = s0.z + (s1.z - s0.z) * frac,
                rx = s0.rx + (s1.rx - s0.rx) * frac, ry = s0.ry + (s1.ry - s0.ry) * frac, rz = s0.rz + (s1.rz - s0.rz) * frac,
                zoom = s0.zoom + (s1.zoom - s0.zoom) * frac, alpha = s0.alpha + (s1.alpha - s0.alpha) * frac
            }
        end
        if s0 then return s0 end
        if s1 then return s1 end
        local best_s, best_d = nil, math.huge
        for fk, sv in pairs(hist) do
            local d = math_abs(fk - f_q)
            if d < best_d then best_d = d; best_s = sv end
        end
        return best_s or kin.latest
    end

    local function safe_gv(name, t_sec, fallback)
        if raw_type(obj.getvalue) == "function" then
            local ok, v = pcall(obj.getvalue, name, t_sec)
            if ok and raw_type(v) == "number" and v >= -1e300 and v <= 1e300 then return v end
        end
        return fallback
    end

    local function h01(i, salt, sd)
        local x = math_sin(i * 127.1 + salt * 311.7 + sd * 74.7) * 43758.5453123
        return x - math_floor(x)
    end

    local idx = math_floor(safe_clamp(obj.index, 0, 100000, 0))
    local num = math_max(1, math_floor(safe_clamp(obj.num, 1, 100000, 1)))
    local total_t = math_max(1e-4, safe_clamp(obj.totaltime, 1e-4, 1e6, 1.0))
    local fps = safe_clamp(obj.framerate, 1.0, 240.0, 60.0)
    local t_now = safe_clamp(obj.time, 0.0, total_t, safe_clamp(obj.frame, 0, 1e7, 0) / fps)

    local d_ms   = safe_clamp(cfg.dm_delay, -500.0, 500.0, 60.0)
    local ord    = math_floor(safe_clamp(cfg.dm_order, 0, 13, 0))
    local rev    = (safe_clamp(cfg.dm_rev, 0, 1, 0) >= 0.5)
    local comp   = (safe_clamp(cfg.dm_comp, 0, 1, 1) >= 0.5)
    local r_ms   = safe_clamp(cfg.dm_rand, 0.0, 200.0, 0.0)
    local wob_ms = safe_clamp(cfg.dm_wob, 0.0, 200.0, 0.0)
    local wper   = math_max(0.05, safe_clamp(cfg.dm_wper, 0.1, 10.0, 1.2))
    local msc    = safe_clamp(cfg.dm_mscale, 0.0, 300.0, 100.0) * 0.01
    local rsc    = safe_clamp(cfg.dm_rscale, 0.0, 300.0, 100.0) * 0.01
    local spr    = safe_clamp(cfg.dm_spr, 0.0, 100.0, 0.0) * 0.01
    local p_slot = math_floor(safe_clamp(cfg.dm_parent_slot, 0, 16, 0))
    local grprot = (safe_clamp(cfg.dm_grprot, 0, 1, 0) >= 0.5)
    local sd     = math_floor(safe_clamp(cfg.dm_seed, 0, 99999, 1))

    local u_ord = 0.0
    if num > 1 then
        local lin = idx / (num - 1)
        if ord == 0 then
            u_ord = lin
        elseif ord == 1 then
            u_ord = 1.0 - lin
        elseif ord == 2 then
            u_ord = math_abs(lin - 0.5) * 2.0
        elseif ord == 3 then
            u_ord = 1.0 - math_abs(lin - 0.5) * 2.0
        elseif ord == 4 then
            u_ord = h01(idx + 1, 17, sd)
        elseif ord >= 6 then
            u_ord = B.piece_order(obj,ord,idx,num,sd)
        else
            u_ord = (idx % 2 == 0) and (lin * 0.5) or (0.5 + lin * 0.5)
        end
        if rev then u_ord = 1.0 - u_ord end
    end

    local span_n   = math_max(0, num - 1)
    if cfg.dm_span == 1 then
        d_ms = safe_clamp(cfg.dm_total,-10,10,.6)*1000/math_max(1,span_n)
    end
    local step_sec = (d_ms * 0.001)
    local rand_sec = (r_ms * 0.001) * h01(idx + 1, 31, sd)
    local wob_sec  = (wob_ms * 0.001) * math_sin((t_now / wper) * 2.0 * math_pi + h01(idx + 1, 47, sd) * 2.0 * math_pi)
    local max_span = math_abs(step_sec) * span_n + (r_ms * 0.001)
    local offset_s = step_sec * span_n * u_ord + ((step_sec >= 0.0) and rand_sec or -rand_sec)

    if cfg.dm_span == 1 and comp and max_span + 1/fps >= total_t then
        local limit = math_max(0,total_t-1/fps)
        offset_s = offset_s * limit / math_max(1e-6,max_span)
        max_span = limit
    end
    local t_eval
    if comp and max_span > 1e-5 and total_t > max_span + 1e-4 then
        local scale_t = total_t / math_max(total_t - max_span, 1e-4)
        if step_sec >= 0.0 then
            t_eval = (t_now - offset_s) * scale_t + wob_sec
        else
            t_eval = (t_now - (max_span + offset_s)) * scale_t + wob_sec
        end
    else
        t_eval = t_now - offset_s + wob_sec
    end
    t_eval = math_max(0.0, math_min(total_t, t_eval))

    if cfg.ease then t_eval = total_t * math_max(0,math_min(1,cfg.ease(t_eval/total_t))) end
    if cfg.dm_preview == 1 then
        obj.alpha = (obj.alpha or 1) * (1 - .85*u_ord)
        return
    end

    local cur_x  = safe_gv("x",     t_now, safe_clamp(obj.x, -1e5, 1e5, 0.0))
    local cur_y  = safe_gv("y",     t_now, safe_clamp(obj.y, -1e5, 1e5, 0.0))
    local cur_z  = safe_gv("z",     t_now, safe_clamp(obj.z, -1e5, 1e5, 0.0))
    local cur_rx = safe_gv("rx",    t_now, safe_clamp(obj.rx, -1e5, 1e5, 0.0))
    local cur_ry = safe_gv("ry",    t_now, safe_clamp(obj.ry, -1e5, 1e5, 0.0))
    local cur_rz = safe_gv("rz",    t_now, safe_clamp(obj.rz, -1e5, 1e5, 0.0))
    local has_s3 = (raw_type(obj.sx) == "number")
    local cur_sx = math_max(1e-4, safe_gv("sx", t_now, safe_clamp(obj.sx, 1e-4, 100.0, 1.0)))
    local cur_sy = math_max(1e-4, safe_gv("sy", t_now, safe_clamp(obj.sy, 1e-4, 100.0, 1.0)))
    local cur_sz = math_max(1e-4, safe_gv("sz", t_now, safe_clamp(obj.sz, 1e-4, 100.0, 1.0)))
    local cur_zm = math_max(1.0,  safe_gv("zoom", t_now, safe_clamp(obj.zoom, 0.01, 100.0, 1.0) * 100.0))
    local cur_al = math_max(1e-4, safe_gv("alpha", t_now, safe_clamp(obj.alpha, 0.0, 1.0, 1.0)))

    local ev_x  = safe_gv("x",     t_eval, cur_x)
    local ev_y  = safe_gv("y",     t_eval, cur_y)
    local ev_z  = safe_gv("z",     t_eval, cur_z)
    local ev_rx = safe_gv("rx",    t_eval, cur_rx)
    local ev_ry = safe_gv("ry",    t_eval, cur_ry)
    local ev_rz = safe_gv("rz",    t_eval, cur_rz)
    local ev_sx = math_max(0.0, safe_gv("sx",    t_eval, cur_sx))
    local ev_sy = math_max(0.0, safe_gv("sy",    t_eval, cur_sy))
    local ev_sz = math_max(0.0, safe_gv("sz",    t_eval, cur_sz))
    local ev_zm = math_max(0.0, safe_gv("zoom",  t_eval, cur_zm))
    local ev_al = math_max(0.0, math_min(1.0, safe_gv("alpha", t_eval, cur_al)))

    if p_slot > 0 and _G._AUL2_BUS then
        local p_fps = fps
        local kin = _G._AUL2_BUS.kinematics and _G._AUL2_BUS.kinematics[p_slot]
        local grp = _G._AUL2_BUS.groups and _G._AUL2_BUS.groups[p_slot]
        local src_bus = nil
        if raw_type(kin) == "table" and raw_type(kin.history) == "table" then
            src_bus = kin
            p_fps = safe_clamp(kin.fps, 1.0, 240.0, fps)
        elseif raw_type(grp) == "table" and raw_type(grp.history) == "table" then
            src_bus = grp
        end
        if src_bus then
            local cur_f = B.bus.history_frame(src_bus, obj, safe_clamp(obj.frame, 0.0, 1e7, t_now * p_fps))
            local lag_f = (t_eval - t_now) * p_fps
            local p_now = cur_f and sample_kin_frame(src_bus, cur_f)
            local p_ev  = cur_f and sample_kin_frame(src_bus, cur_f + lag_f)
            if p_now and p_ev then
                local pnx = (p_now.x or 0.0) + (p_now.ox or 0.0)
                local pny = (p_now.y or 0.0) + (p_now.oy or 0.0)
                local pnz = (p_now.z or 0.0) + (p_now.oz or 0.0)
                local pex = (p_ev.x or 0.0) + (p_ev.ox or 0.0)
                local pey = (p_ev.y or 0.0) + (p_ev.oy or 0.0)
                local pez = (p_ev.z or 0.0) + (p_ev.oz or 0.0)
                ev_x  = cur_x  + (pex - pnx)
                ev_y  = cur_y  + (pey - pny)
                ev_z  = cur_z  + (pez - pnz)
                ev_rx = cur_rx + ((p_ev.rx or 0.0) - (p_now.rx or 0.0))
                ev_ry = cur_ry + ((p_ev.ry or 0.0) - (p_now.ry or 0.0))
                ev_rz = cur_rz + ((p_ev.rz or 0.0) - (p_now.rz or 0.0))
                if (p_now.zoom or 1.0) > 1e-4 then
                    ev_zm = cur_zm * ((p_ev.zoom or 1.0) / (p_now.zoom or 1.0))
                end
                if (p_now.alpha or 1.0) > 1e-4 then
                    ev_al = cur_al * math_max(0.0, math_min(1.0, (p_ev.alpha or 1.0) / (p_now.alpha or 1.0)))
                end
            end
        end
    end

    -- Scrub-safe causal 2nd-order underdamped spring convolution (zero rest drift, works at any keyframe time)
    if spr > 1e-4 then
        local zeta = 0.78 - 0.62 * spr
        local w0 = 14.0
        local wd = w0 * math_sqrt(math_max(1e-4, 1.0 - zeta * zeta))
        local ntaps, span_s = 16, 0.75
        local taus, ws, wsum = {}, {}, 0.0
        for k = 1, ntaps do
            local tau = ((k - 0.5) / ntaps) * span_s
            local wk = math_exp(-zeta * w0 * tau) * math_sin(wd * tau)
            taus[k] = tau; ws[k] = wk; wsum = wsum + wk
        end
        if math_abs(wsum) > 1e-6 then
            local inv_w = 1.0 / wsum
            local sx_a, sy_a, sz_a, srx_a, sry_a, srz_a = 0.0, 0.0, 0.0, 0.0, 0.0, 0.0
            for k = 1, ntaps do
                local wk = ws[k] * inv_w
                local tk = math_max(0.0, math_min(total_t, t_eval - taus[k]))
                sx_a  = sx_a  + wk * safe_gv("x",  tk, cur_x)
                sy_a  = sy_a  + wk * safe_gv("y",  tk, cur_y)
                sz_a  = sz_a  + wk * safe_gv("z",  tk, cur_z)
                srx_a = srx_a + wk * safe_gv("rx", tk, cur_rx)
                sry_a = sry_a + wk * safe_gv("ry", tk, cur_ry)
                srz_a = srz_a + wk * safe_gv("rz", tk, cur_rz)
            end
            local mix_s = math_min(1.0, spr * 2.5)
            ev_x  = ev_x  + (sx_a  - ev_x)  * mix_s
            ev_y  = ev_y  + (sy_a  - ev_y)  * mix_s
            ev_z  = ev_z  + (sz_a  - ev_z)  * mix_s
            ev_rx = ev_rx + (srx_a - ev_rx) * mix_s
            ev_ry = ev_ry + (sry_a - ev_ry) * mix_s
            ev_rz = ev_rz + (srz_a - ev_rz) * mix_s
        end
    end

    local d_rx = (ev_rx - cur_rx) * rsc
    local d_ry = (ev_ry - cur_ry) * rsc
    local d_rz = (ev_rz - cur_rz) * rsc
    if grprot and (math_abs(d_rx) > 1e-4 or math_abs(d_ry) > 1e-4 or math_abs(d_rz) > 1e-4) then
        local ox0 = safe_clamp(obj.ox, -1e5, 1e5, 0.0)
        local oy0 = safe_clamp(obj.oy, -1e5, 1e5, 0.0)
        local oz0 = safe_clamp(obj.oz, -1e5, 1e5, 0.0)
        local qw, qx, qy, qz = quat_from_euler_deg(d_rx, d_ry, d_rz)
        local rx0, ry0, rz0 = quat_rot(qw, qx, qy, qz, ox0, oy0, oz0)
        obj.ox = rx0
        obj.oy = ry0
        obj.oz = rz0
    end

    obj.ox = (obj.ox or 0.0) + (ev_x  - cur_x)  * msc
    obj.oy = (obj.oy or 0.0) + (ev_y  - cur_y)  * msc
    obj.oz = (obj.oz or 0.0) + (ev_z  - cur_z)  * msc
    obj.rx = (obj.rx or 0.0) + d_rx
    obj.ry = (obj.ry or 0.0) + d_ry
    obj.rz = (obj.rz or 0.0) + d_rz
    if has_s3 then
        obj.sx = (obj.sx or 1.0) * (ev_sx / cur_sx)
        obj.sy = (obj.sy or 1.0) * (ev_sy / cur_sy)
        obj.sz = (obj.sz or 1.0) * (ev_sz / cur_sz)
    end
    if not has_s3 or cfg.dm_span == nil then
        obj.zoom = (obj.zoom or 1.0) * (ev_zm / cur_zm)
    end
    local alpha = (obj.alpha or 1.0) * (ev_al / cur_al)
    if cfg.dm_span == nil then alpha = math_min(obj.alpha or 1,alpha) end
    obj.alpha = math_max(0,math_min(1,alpha))
end

do
    -- Only cache a layer lookup for this scene render. Clip cuts, seeks and
    -- changes to playback position must be reflected on the next render.
    local last_render, last_scene, last_frame, snapshots
    local legacy, legacy_count = {}, 0
    local function info(o, k)
        if type(o.getinfo) ~= "function" then return end
        local ok, v = pcall(o.getinfo,k)
        if ok then return v end
    end
    local function value(o, layer, effect, key)
        local ok,v
        if layer then ok,v=pcall(o.getvalue,layer,effect,key)
        else ok,v=pcall(o.getvalue,effect,key) end
        if ok then return v end
        return nil
    end
    local function analyze(native,path,track)
        local key = track.."\n"..path
        if legacy[key] ~= nil then return legacy[key] end
        local ok,r,beats,onsets = pcall(native.analyze_wav_beats,path,60,track,1)
        if not ok or (type(r)~="table" and type(r)~="userdata") then return nil end
        local bpm, phase, duration = r.bpm, r.phase_sec, r.duration_sec
        local supported = r.support
        if supported == nil then
            -- Earlier AudioKit releases return a beat list rather than a summary.
            local peaks=onsets or r.onset_frames
            local ticks=beats or r.beat_frames
            if track~=0 or r.ok==false or type(peaks)~="table" or #peaks<3
                or type(ticks)~="table" or #ticks<4 then bpm=0 end
        end
        local result
        -- AudioKit supports 40..280 BPM. Phase is relative to a beat, not a second.
        if type(bpm)=="number" and bpm>=40 and bpm<=280 and type(phase)=="number"
            and phase>=0 and phase<60/bpm and type(duration)=="number" and duration>0
            and (supported==nil or supported>=.2) then
            result={bpm=bpm,phase=phase,duration=duration}
        elseif type(native.media_audio_at)=="function" and safe_num(duration)>0 then
            result={duration=duration}
        end
        if supported==nil then
            if legacy_count>=16 then legacy,legacy_count={},0 end
            legacy[key],legacy_count=result or false,legacy_count+1
        end
        return result
    end

    -- Per-render cache. An editor refresh can change the clip under a stationary playhead.
    local function context(o)
        local frame=safe_num(o.frame_s,0)+safe_num(o.frame,0)
        local rid=info(o,"rendering_id")
        if rid==nil or rid~=last_render or last_scene~=o.scene_id or last_frame~=frame then
            last_render,last_scene,last_frame=rid,o.scene_id,frame
            snapshots={layers={},samples={}}
        end
        if not snapshots.blocks or snapshots.reader~=o.getaudio then
            snapshots.reader,snapshots.blocks,snapshots.mix,snapshots.pitch_hz=o.getaudio,{},{},nil
        end
        return snapshots,frame/math.max(1,safe_num(o.framerate,60))
    end

    -- Cache only the scene mix, never audio read from a caller-selected file.
    function B.frame_audio_block(o,kind,limit,normalize)
        local c=context(o)
        local key=kind..":"..limit
        local block=c.blocks[key]
        if not block then
            block={B.read_audio_block(o.getaudio,kind,limit)}
            c.blocks[key]=block
        end
        if not normalize or not block[1] or kind~="pcm" then
            return block[1],block[2],block[3],block[4]
        end
        if not block.pcm then
            local function cached() return block[2],block[3],block[4] end
            local _,_,_,pcm,rms,peak=B.read_audio_block(cached,kind,limit,nil,true)
            block.pcm,block.rms,block.peak=pcm,rms,peak
            if limit==2048 then c.mix[1]=rms end
        end
        return true,block[2],block[3],block.pcm,block.rms,block.peak
    end

    local function sample(c,s,delta)
        local pos=s.pos+delta*s.speed
        if s.loop then pos=pos%s.duration end
        if pos<0 or pos>=s.duration then return end
        local key=s.key..":"..pos..":"..s.speed
        if c.samples[key]==nil then
            local ok,m=pcall(s.native.media_audio_at,s.path,pos,s.track,s.speed)
            if ok and type(m)=="table" and (m.ok==1 or m.ok==true) then
                m.layer,m.position_sec,m.speed_ratio=s.layer,pos,s.speed
                c.samples[key]=m
            else
                c.samples[key]=false
            end
        end
        return c.samples[key] or nil
    end

    local function find(o,layer,c)
        local native=B.render.module(o,"audio")
        if not native or type(native.analyze_wav_beats)~="function" then return end
        local fallback
        local function scan(index,effect)
            local path=value(o,index,effect,"ファイル")
            if type(path)~="string" or path=="" or path:find("%z") then return end
            local pos=tonumber(value(o,index,effect,"再生位置"))
            if not pos or pos~=pos or math.abs(pos)>1e7 then return end
            local track=math.max(0,math.floor(safe_num(tonumber(value(o,index,effect,"トラック")),1))-1)
            local key=track.."\n"..path
            if c[key]==nil then c[key]=analyze(native,path,track) or false end
            local r=c[key]
            if not r then return end
            local speed=tonumber(value(o,index,effect,"再生速度"))
            if not speed or speed~=speed or math.abs(speed)>10000 then speed=100 end
            local loop=value(o,index,effect,"ループ再生")
            loop=loop==true or tonumber(loop)==1
            if loop then pos=pos%r.duration end
            if pos<0 or pos>=r.duration then return end
            local s={key=key,native=native,layer=index or o.layer,path=path,track=track,
                     pos=pos,speed=speed/100,loop=loop,duration=r.duration,bpm=r.bpm,phase=r.phase}
            if r.bpm then return s end
            -- Unmetered clips can still expose transients and frequency bands.
            fallback=fallback or s
        end
        if layer>0 then return scan(layer,"音声ファイル") or scan(layer,"動画ファイル") or fallback end
        local limit=math.min(10000,math.max(1,tonumber(info(o,"layer_max")) or 16))
        for _,effect in ipairs({"音声ファイル","動画ファイル"}) do
            for i=1,limit do
                local found=scan(i,effect)
                if found then return found end
            end
            local found=scan(nil,effect)
            if found then return found end
        end
        return fallback
    end

    local function resolve(o,source,layer,scene_t)
        if not o or (source~=nil and source~=0 and source~=2) or type(o.getvalue)~="function" then return end
        local index=source==2 and math.floor(clamp(safe_num(layer,1),1,10000)) or 0
        local c,time=context(o)
        if c.layers[index]==nil then c.layers[index]=find(o,index,c) or false end
        return c.layers[index],c,scene_t and (scene_t-time) or 0
    end
    local function tempo(s,delta)
        if not s or not s.bpm then return end
        local pos=s.pos+delta*s.speed
        if s.loop then pos=pos%s.duration end
        return (pos-s.phase)*s.bpm/60, math.abs(s.bpm*s.speed), s.layer, s.bpm
    end
    function B.media_tempo(o,source,layer,scene_t)
        local s,_,delta=resolve(o,source,layer,scene_t)
        return tempo(s,delta)
    end

    local notes={"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"}
    local function pitch(o,c)
        if c.pitch_hz==nil then
            c.pitch_hz=0
            local a=B.render.module(o,"audio")
            if a and type(a.frame_band_rms)=="function" then
                local valid,n,sr,pcm=B.frame_audio_block(o,"pcm",2048)
                if valid then
                    local ok,rms,peak,buf,hz=pcall(a.frame_band_rms,pcm,sr or 48000,1,n,2)
                    if ok and type(buf)=="table" and #buf==n then
                        c.pitch_hz,c.mix[1]=safe_num(hz),safe_num(rms)
                        local block=c.blocks["pcm:2048"]
                        if block then block.pcm,block.rms,block.peak=buf,rms,peak end
                    end
                end
            end
        end
        return c.pitch_hz
    end

    -- Returned snapshots are shared and should be treated as read-only.
    -- Pitch is sampled on demand from the live mix, never from an offset frame.
    function B.media_audio(o,source,layer,scene_t,with_pitch)
        local s,c,delta=resolve(o,source,layer,scene_t)
        if not s or type(s.native.media_audio_at)~="function" then return end
        local m=sample(c,s,delta)
        if not m then return end
        if not m.loudness_dbfs then
            m.beat_position,m.effective_bpm=tempo(s,delta)
            local beat=m.beat_position
            if beat then
                local index=safe_num(m.beat_index,math.floor(beat))
                local in_bar=safe_num(m.beat_in_bar)
                m.bar_phase=((in_bar>0 and in_bar-1 or index%4)+beat%1)/4
                m.bar_index=math.floor(index/4)
            end
            local root=safe_num(m.key_root,-1)
            if notes[root+1] then m.scale=notes[root+1]..(m.key_minor==1 and " minor" or " major") end
            m.loudness_dbfs=20*math.log(math.max(1e-6,safe_num(m.rms)))/math.log(10)
        end
        if with_pitch and math.abs(delta)<1e-7 and not m.pitch_hz then
            m.pitch_hz=pitch(o,c)
            if m.pitch_hz>0 then
                m.midi=69+12*math.log(m.pitch_hz/440)/math.log(2)
                local note=math.floor(m.midi+.5)
                m.note=notes[note%12+1]..(math.floor(note/12)-1)
            end
        end
        return m
    end

    local fields={"rms","bass","mid","treble","beat","kick","snare","hat","onset","downbeat","bar_phase"}
    local function mix_level(o,band,c)
        if c.mix[band]==nil then
            local ok,n,sr,pcm=B.frame_audio_block(o,"pcm",2048)
            local a=B.render.module(o,"audio")
            if ok and a and type(a.frame_band_rms)=="function" then
                local valid,rms=pcall(a.frame_band_rms,pcm,sr or 48000,band,n)
                if valid and is_finite(rms) then c.mix[band]=rms end
            end
            if c.mix[band]==nil then c.mix[band]=false end
        end
        return c.mix[band]
    end
    local function level(o,band,source,layer,scene_t)
        local c,time=context(o)
        -- Preserve existing live RMS behaviour, including post-mix silence.
        if (band<=4 or band==13) and source~=2 and not scene_t then
            local rms=mix_level(o,band==13 and 1 or band,c)
            if rms then
                if band==13 then return 1+math.log(math.max(1e-6,rms))/(3*math.log(10)) end
                return 3*rms
            end
        end
        if band==12 then
            if scene_t and math.abs(scene_t-time)>1e-7 then return 0 end
            local hz=pitch(o,c)
            return hz>0 and (69+12*math.log(hz/440)/math.log(2))/127 or 0
        end
        local m=B.media_audio(o,source,layer,scene_t)
        if m then
            if band==13 then return 1+m.loudness_dbfs/60 end
            if is_finite(m[fields[band]]) then return m[fields[band]] end
        end
        if band==5 or band==10 or band==11 then
            local beat=B.media_tempo(o,source,layer,scene_t)
            local meter=4
            if not beat and source==1 and type(o.getinfo)=="function" then
                local ok,bpm,bpb,offset=pcall(o.getinfo,"bpm")
                if ok and safe_num(bpm)>0 then
                    beat=((scene_t or time)-safe_num(offset))*bpm/60
                    meter=math.max(1,safe_num(bpb,4))
                end
            end
            if beat then
                if band==11 then return (beat/meter)%1 end
                return 1-(beat%(band==10 and meter or 1))*4
            end
        end
        return 0
    end
    function B.frame_audio_level(o,band,source,layer,scene_t)
        band=math.floor(safe_num(band))
        if not o or band<1 or band>13 then return 0 end
        local start=B.render.begin(o)
        local result=level(o,band,source,layer,scene_t)
        if start then B.render.measure(o,"audio",start) end
        return clamp(safe_num(result),0,1)
    end
end

function B.text_beat(obj, cfg)
    local G = B
    local function block(kind, limit)
        if G and G.read_audio_block then return G.read_audio_block(obj.getaudio, kind, limit) end
        return pcall(obj.getaudio, nil, "audiobuffer", kind, limit)
    end

    local math_exp   = math.exp
    local math_floor = math.floor
    local math_max   = math.max
    local math_min   = math.min
    local math_sqrt  = math.sqrt
    local TWO_PI     = 2.0 * math.pi

    local function safe_clamp(x, lo, hi, def)
        if type(x) ~= "number" or x ~= x or x == math.huge or x == -math.huge then return def end
        if x < lo then return lo elseif x > hi then return hi end
        return x
    end

    local function eval_bpm_grid(scene_t)
        local p = B.media_tempo(obj,cfg.bpm_source,cfg.bpm_layer,scene_t)
        if p then return p,p%1,(p*.25)%1 end
        local blist = nil
        if obj and type(obj.getinfo) == "function" then
            local ok_b, bl = pcall(obj.getinfo, "bpm_list")
            if ok_b and type(bl) == "table" and #bl > 0 then blist = bl end
        end
        if not blist then
            local fb_bpm = 120.0
            if obj and type(obj.getinfo) == "function" then
                local ok_s, bv = pcall(obj.getinfo, "bpm")
                if ok_s and type(bv) == "number" and bv >= 1.0 and bv <= 1000.0 then fb_bpm = bv end
            end
            local acc = scene_t * (fb_bpm / 60.0)
            local bp = acc - math_floor(acc)
            local bu = acc * 0.25
            return acc, bp, bu - math_floor(bu)
        end
        local acc_beats = 0.0
        local cur_bpb = 4.0
        for bi = 1, #blist do
            local seg = blist[bi]
            if type(seg) == "table" then
                local seg_t0 = safe_clamp(seg.start, -1e6, 1e6, 0.0) + safe_clamp(seg.offset, -1e6, 1e6, 0.0)
                local seg_bpm = safe_clamp(seg.tempo, 1.0, 1000.0, 120.0)
                local seg_bpb = safe_clamp(seg.beat, 1.0, 32.0, 4.0)
                local next_t0 = 1e12
                if bi < #blist and type(blist[bi + 1]) == "table" then
                    local nxt = blist[bi + 1]
                    next_t0 = safe_clamp(nxt.start, -1e6, 1e6, next_t0) + safe_clamp(nxt.offset, -1e6, 1e6, 0.0)
                end
                if scene_t < seg_t0 then
                    if bi == 1 then
                        acc_beats = (scene_t - seg_t0) * (seg_bpm / 60.0)
                        cur_bpb = seg_bpb
                    end
                    break
                elseif scene_t < next_t0 then
                    acc_beats = acc_beats + (scene_t - seg_t0) * (seg_bpm / 60.0)
                    cur_bpb = seg_bpb
                    break
                else
                    acc_beats = acc_beats + math_max(0.0, next_t0 - seg_t0) * (seg_bpm / 60.0)
                    cur_bpb = seg_bpb
                end
            end
        end
        local beat_phase = acc_beats - math_floor(acc_beats)
        local bar_u = acc_beats / math_max(cur_bpb, 1.0)
        local bar_phase = bar_u - math_floor(bar_u)
        return acc_beats, beat_phase, bar_phase
    end

    local band = math_floor(safe_clamp(cfg.m5_band, 0, 5, 0))
    local amp = safe_clamp(cfg.m5_amp, 0.0, 500.0, 72.0)
    local thresh = safe_clamp(cfg.m5_thresh, 0.0, 1.0, 0.1)
    local sc_r = safe_clamp(cfg.m5_scale_r, 0.0, 200.0, 32.0)
    local fstr = safe_clamp(cfg.m5_flash_str, 0.0, 3.0, 1.2)
    local df = safe_clamp(cfg.dyn_f, 0.2, 12.0, 2.4)
    local dz = safe_clamp(cfg.dyn_z, 0.05, 2.5, 0.55)
    local dr = safe_clamp(cfg.dyn_r, -3.0, 3.0, 0.4)

    local idx = math_max(0, math_floor(safe_clamp(obj.index, 0, 100000, 0)))
    local raw_num = safe_clamp(obj.num, 0, 100000, 1)
    local num = (raw_num <= 0) and 1 or math_floor(raw_num)
    local fps = math_max(safe_clamp(obj.framerate, 1.0, 1000.0, 60.0), 1.0)
    local dt = 1.0 / fps
    local cur_frame = math_floor(safe_clamp(obj.frame, 0, 1e7, 0))
    local t_now = safe_clamp(obj.time, 0.0, 1e6, 0.0)
    local scene_t = (safe_clamp(obj.frame_s, 0.0, 1e8, 0.0) / fps) + t_now
    local is_ref_frame = (type(obj.getinfo) == "function") and (pcall(function() return obj.getinfo("reference_frame") end) and obj.getinfo("reference_frame") == true) or false

    local bpm_beats, bpm_phase, bar_phase = eval_bpm_grid(scene_t)

    _G._AUL2_BUS = _G._AUL2_BUS or {}
    _G._AUL2_BUS.ta_audio = _G._AUL2_BUS.ta_audio or {}
    _G._AUL2_BUS.ta_audio_seq = (_G._AUL2_BUS.ta_audio_seq or 0) + 1
    local akey = tostring(obj.scene_id or 0) .. ":" .. tostring(obj.id or 0) .. ":" .. tostring(obj.layer or 0) .. ":" .. tostring(obj.effect_id or 1)
    local ast = _G._AUL2_BUS.ta_audio[akey]

    local function release_mir_handle(st, nat_mod)
        if not st then return end
        if st.mir_box then st.mir_box.h = nil; st.mir_box = nil end
        if st.mir_h and nat_mod and type(nat_mod.destroy) == "function" then
            pcall(nat_mod.destroy, st.mir_h)
        end
        st.mir_h, st.mir_gc, st.mir_sr = nil, nil, 0
    end

    local first, duration = obj.frame_s or 0, obj.totalframe or 0
    local trimmed = ast and (first ~= ast.first or duration ~= ast.duration)
    if not ast or ((trimmed or ast.frame ~= cur_frame) and not is_ref_frame) then
        local nat = G.native()
        if not ast then
            local n_live, oldest_k, oldest_seq = 0, nil, math.huge
            for k, v in pairs(_G._AUL2_BUS.ta_audio) do
                if k ~= akey then
                    n_live = n_live + 1
                    local s = (type(v) == "table" and v.seq) or 0
                    if s < oldest_seq then oldest_seq = s; oldest_k = k end
                end
            end
            if n_live >= 32 and oldest_k then
                release_mir_handle(_G._AUL2_BUS.ta_audio[oldest_k], nat)
                _G._AUL2_BUS.ta_audio[oldest_k] = nil
            end
            ast = { frame = -1, bins84 = {}, sub = 0.0, kick = 0.0, mid = 0.0, high = 0.0, dyn = G.dynamics2_new(df, dz, dr, 0.0), mir_h = nil, mir_gc = nil, mir_box = nil, mir_sr = 0, has_audio = false, seq = _G._AUL2_BUS.ta_audio_seq }
            _G._AUL2_BUS.ta_audio[akey] = ast
        else
            ast.seq = _G._AUL2_BUS.ta_audio_seq
        end
        ast.first, ast.duration = first, duration
        if trimmed or cur_frame ~= ast.frame + 1 or cur_frame == 0 then
            release_mir_handle(ast, nat)
            ast.bins84, ast.sub, ast.kick, ast.mid, ast.high = {}, 0, 0, 0, 0
            ast.dyn = G.dynamics2_new(df, dz, dr, 0.0)
        end
        ast.frame = cur_frame

        local ok_p, n_pcm, rate_p, pcm_buf, level = G.frame_audio_block(obj,"pcm",2048,true)
        local ok_s, n_spec, rate_s, spec_buf = block("spectrum", 512)
        local sr = (ok_p and rate_p and rate_p > 0) and rate_p or ((ok_s and rate_s and rate_s > 0) and rate_s or 48000)
        local sr_sig = math_floor(sr + 0.5)

        local used_nat = false
        if nat and ok_p and type(pcm_buf) == "table" and (n_pcm or 0) >= 256
           and type(nat.audio_mir_create) == "function" and type(nat.audio_cqt) == "function" then
            local valid_h = (ast.mir_h ~= nil) and (type(nat.is_valid) ~= "function" or nat.is_valid(ast.mir_h))
            if not valid_h or ast.mir_sr ~= sr_sig then
                release_mir_handle(ast, nat)
                local ok_c, hnd = pcall(nat.audio_mir_create, sr)
                if ok_c and hnd then
                    ast.mir_h = hnd
                    ast.mir_sr = sr_sig
                    if type(nat.wrap_handle) == "function" then
                        local ok_w, wgc = pcall(nat.wrap_handle, hnd)
                        if ok_w then ast.mir_gc = wgc end
                    end
                    if not ast.mir_gc and type(nat.destroy) == "function" then
                        local ok_f, ffi = pcall(require, "ffi")
                        if ok_f and ffi and type(hnd) == "cdata" then
                            pcall(ffi.gc, hnd, function(x) pcall(nat.destroy, x) end)
                        elseif type(newproxy) == "function" then
                            local box = { h = hnd }
                            local px = newproxy(true)
                            local mt = getmetatable(px)
                            local d_fn = nat.destroy
                            mt.__gc = function()
                                if box.h ~= nil then local hh = box.h; box.h = nil; pcall(d_fn, hh) end
                            end
                            ast.mir_box = box
                            ast.mir_gc = px
                        end
                    end
                end
            end
            if ast.mir_h then
                local b84, _, res = G.frame_mir(nat,ast.mir_h,pcm_buf,sr,dt,false)
                if type(b84) == "table" and #b84 >= 84 then
                    ast.bins84,used_nat = b84,true
                end
                if res then
                    ast.sub  = (res.sub or 0.0) * 6.0
                    ast.kick = math_max((res.kick or 0.0) * 6.0, (res.onset or 0.0) * 0.95)
                    ast.mid  = (res.mid or 0.0) * 8.0
                    ast.high = (res.rms or 0.0) * 3.0
                end
            end
        end

        if not used_nat then
            local s_sum, k_sum, m_sum, h_sum = 0.0, 0.0, 0.0, 0.0
            if ok_s and type(spec_buf) == "table" and (n_spec or 0) >= 16 then
                local ns = #spec_buf
                for i = 1, 84 do
                    local bi = math_max(1, math_min(ns, math_floor((i / 84.0) * (i / 84.0) * ns) + 1))
                    ast.bins84[i] = (spec_buf[bi] or 0.0) * 0.0025
                end
                for i = 1, 12 do s_sum = s_sum + (ast.bins84[i] or 0.0) end
                for i = 13, 32 do k_sum = k_sum + (ast.bins84[i] or 0.0) end
                for i = 33, 64 do m_sum = m_sum + (ast.bins84[i] or 0.0) end
                for i = 65, 84 do h_sum = h_sum + (ast.bins84[i] or 0.0) end
                ast.sub  = s_sum / 12.0
                ast.kick = k_sum / 20.0
                ast.mid  = m_sum / 32.0
                ast.high = h_sum / 20.0
            elseif ok_p and type(pcm_buf) == "table" and (n_pcm or 0) > 0 then
                local rms = (level or 0) * 2.5
                ast.sub, ast.kick, ast.mid, ast.high = rms, rms, rms, rms
                for i = 1, 84 do ast.bins84[i] = rms end
            else
                ast.sub, ast.kick, ast.mid, ast.high = 0.0, 0.0, 0.0, 0.0
                for i = 1, 84 do ast.bins84[i] = 0.0 end
            end
        end

        local audio_peak = math_max(math_max(ast.sub or 0.0, ast.kick or 0.0), math_max(ast.mid or 0.0, ast.high or 0.0))
        ast.has_audio = (audio_peak > 1e-3)

        local raw_e = ast.sub
        if band == 1 then raw_e = ast.kick
        elseif band == 2 then raw_e = ast.mid
        elseif band == 3 then raw_e = ast.high
        elseif band == 4 then
            local pk = 0.0
            for i = 1, 84 do pk = math_max(pk, ast.bins84[i] or 0.0) end
            raw_e = pk
        end
        if (band == 5 or not ast.has_audio) and bpm_beats ~= nil then
            -- Native AviUtl2 multi-tempo bpm_list rhythmic impulse drive
            if band == 0 then
                raw_e = math_exp(-bar_phase * 7.0)
            elseif band == 1 then
                raw_e = math_exp(-bpm_phase * 9.0)
            elseif band == 2 then
                local hb = (bpm_beats * 2.0) - math_floor(bpm_beats * 2.0)
                raw_e = math_exp(-hb * 8.0) * 0.85
            elseif band == 3 then
                local qb = (bpm_beats * 4.0) - math_floor(bpm_beats * 4.0)
                raw_e = math_exp(-qb * 9.0) * 0.72
            else
                raw_e = math_exp(-bpm_phase * 8.0)
            end
        end
        raw_e = math_max(0.0, raw_e - thresh)
        ast.dyn.w = TWO_PI * math_max(df, 0.2)
        ast.dyn.zeta = math_max(dz, 0.05)
        ast.dyn.k3 = (dr * ast.dyn.zeta) / ast.dyn.w
        ast.smooth_e = math_max(0.0, G.dynamics2_step(ast.dyn, raw_e, dt))
    end

    local char_e = ast.smooth_e or 0.0
    if band == 4 then
        if ast.has_audio then
            local bin_i = math_max(1, math_min(84, math_floor((idx / math_max(num, 1)) * 83.0) + 1))
            local b_val = math_max(0.0, (ast.bins84[bin_i] or 0.0) * 5.0 - thresh)
            char_e = 0.45 * char_e + 0.55 * b_val
        elseif bpm_beats ~= nil then
            local stg = (bpm_beats - (idx / math_max(num, 1)))
            local sp = stg - math_floor(stg)
            local b_val = math_max(0.0, math_exp(-sp * 7.5) - thresh)
            char_e = 0.35 * char_e + 0.65 * b_val
        end
    end
    char_e = G.clamp(char_e, 0.0, 2.5)

    obj.oy = safe_clamp(obj.oy, -1e6, 1e6, 0.0) - char_e * amp
    local sc_b = 1.0 + char_e * (sc_r * 0.01)
    obj.sx = (obj.sx or 1.0) * sc_b
    obj.sy = (obj.sy or 1.0) * sc_b

    if fstr > 0.01 and char_e > 0.01 then
        local fr, fg, fb = G.hex_to_rgb(math_floor(safe_clamp(cfg.m5_flash_col, 0, 16777215, 0x38bdf8)))
        local ow, oh = safe_clamp(obj.w, 0.0, 16384.0, 0.0), safe_clamp(obj.h, 0.0, 16384.0, 0.0)
        if ow > 0 and oh > 0 and type(obj.pixelshader) == "function" then
            B.render.pixel(obj,cfg.shader or "ps_text_beat_flash", "object", "object", {
                fr, fg, fb, char_e * fstr
            }, "copy", "clamp")
        end
    end
end

function B.text_glitch(obj, cfg)
    obj = B.bind(obj)
    local G = B

    local math_abs   = math.abs
    local math_floor = math.floor
    local math_max   = math.max

    local function safe_clamp(x, lo, hi, def)
        if type(x) ~= "number" or x ~= x or x == math.huge or x == -math.huge then return def end
        if x < lo then return lo elseif x > hi then return hi end
        return x
    end

    local idx = math_max(0, math_floor(safe_clamp(obj.index, 0, 100000, 0)))
    local raw_num = safe_clamp(obj.num, 0, 100000, 1)
    local num = (raw_num <= 0) and 1 or math_floor(raw_num)
    local t = safe_clamp(obj.time, 0.0, 1e6, 0.0)
    local sd = math_floor(safe_clamp(cfg.ta_seed, 1, 99999, 100))
    local mode = math_floor(safe_clamp(cfg.gl_mode, 0, 2, 0))
    local cset = math_floor(safe_clamp(cfg.charset, 0, 4, 0))
    local prog = safe_clamp(cfg.progress, 0.0, 100.0, 100.0)
    local adur = safe_clamp(cfg.auto_dur, 0.1, 10.0, 0.85)
    local cdel = safe_clamp(cfg.char_delay, 0.0, 2.0, 0.04)
    local cord = math_floor(safe_clamp(cfg.char_order, 0, 3, 0))
    local cyc_n = safe_clamp(cfg.cycles, 1.0, 40.0, 12.0)
    local ww = math_max(safe_clamp(cfg.wave_w, 5.0, 100.0, 32.0) * 0.01, 0.05)
    local rgbs = safe_clamp(cfg.rgb_split, 0.0, 30.0, 4.5)
    local jitt = safe_clamp(cfg.jitter, 0.0, 60.0, 8.0)

    local rank = idx
    if num > 1 then
        if cord == 1 then rank = (num - 1) - idx
        elseif cord == 2 then rank = math_abs(idx - (num - 1) * 0.5) * 2.0
        elseif cord == 3 then rank = G.philox4x32(idx + 1, sd, 19, 37, 5, 11) * (num - 1) end
    end

    local u_char
    if cfg.use_time_prog ~= 0 then
        u_char = (t - rank * cdel) / math_max(adur, 0.1)
    else
        local p01 = G.saturate(prog * 0.01)
        local c_pos = rank / math_max(num, 1)
        u_char = (p01 * (1.0 + ww) - c_pos) / ww
    end

    if cfg.ease then u_char = cfg.ease(u_char) end
    if u_char <= 0.0 then
        obj.alpha = 0.0
        return
    end

    if u_char < 1.0 then
        local ow, oh = safe_clamp(obj.w, 0.0, 16384.0, 0.0), safe_clamp(obj.h, 0.0, 16384.0, 0.0)
        local scramble_amt = (mode == 1) and (1.0 - G.smoothstep(0.32, 1.0, u_char)) or (1.0 - G.smoothstep(0.55, 1.0, u_char))
        local eff_cyc = (mode == 1) and (cyc_n * 1.4) or cyc_n
        local cyc_id = math_floor(u_char * math_max(eff_cyc, 1.0))
        local eff_rgb = (mode == 1) and (rgbs * 1.45) or rgbs
        if ow > 0 and oh > 0 and type(obj.pixelshader) == "function" then
            B.render.pixel(obj,cfg.shader or "ps_text_glitch_shuffle", "object", "object", {
                ow, oh, scramble_amt, cyc_id, cset, eff_rgb, sd + idx * 31, 0.0
            }, "copy", "clip")
        end
        local u0, u1 = G.philox4x32(idx + 1, cyc_id, sd, 7, 13, 29)
        obj.ox = safe_clamp(obj.ox, -1e6, 1e6, 0.0) + (u0 - 0.5) * jitt * scramble_amt
        obj.oy = safe_clamp(obj.oy, -1e6, 1e6, 0.0) + (u1 - 0.5) * jitt * 0.75 * scramble_amt
        if mode == 2 and u_char < 0.85 and ow > 0 and oh > 0 then
            local lr, lg, lb = G.hex_to_rgb(math_floor(safe_clamp(cfg.line_col, 0, 16777215, 0x38bdf8)))
            local pr, pg, pb = lr * 0.9, lg * 0.9, lb * 0.9
            if cfg.animation then B.text_anim(obj, cfg.animation) end
            obj.effect()
            obj.draw()
            local ux0, ux1, uy0, uy1 = -ow * 0.5, ow * 0.5, oh * 0.44, oh * 0.52
            obj.drawpoly({
                { ux0, uy0, 0, pr, pg, pb, 0.9 }, { ux1, uy0, 0, pr, pg, pb, 0.9 }, { ux1, uy1, 0, pr, pg, pb, 0.9 },
                { ux0, uy0, 0, pr, pg, pb, 0.9 }, { ux1, uy1, 0, pr, pg, pb, 0.9 }, { ux0, uy1, 0, pr, pg, pb, 0.9 },
            }, 3)
            return true
        end
    end
end

end

-- Aul2Box Lazy Submodule: text_anim (Text, Glyph, Split/Grid/Classic Entry & Individual Delay)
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
                B.render.expand_object(obj,ep,ep)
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
                B.render.expand_object(obj,ep,ep)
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
                B.render.expand_object(obj,ep,ep)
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
                        B.render.expand_object(obj,ep,0)
                    else
                        B.render.expand_object(obj,0,ep)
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
                        B.render.expand_object(obj,ex,ey)
                    elseif is_v then
                        B.render.expand_object(obj,0,ep)
                    else
                        B.render.expand_object(obj,ep,0)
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

local _ind_delay_base_cache = nil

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

    local quat_rot = B.quat_rotate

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
        local field = cfg.field
        if field and B.bus and B.bus.field_delay then
            local rec = B.bus.effect_field(obj, field.field_slot)
            u_ord = B.bus.field_delay(obj,rec,field,u_ord,nil,nil,nil,idx+1,num)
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
    local waiting = t_eval < 0
    t_eval = math_max(0.0, math_min(total_t, t_eval))

    if cfg.ease then t_eval = total_t * math_max(0,math_min(1,cfg.ease(t_eval/total_t))) end
    -- Share the fully evaluated per-piece clock, including spatial order,
    -- wobble and duration compensation. Never resample another child's time.
    if _G._AUL2_BUS and B.bus and B.bus.stamp_render then
        _G._AUL2_BUS.particle_clock = B.bus.stamp_render({
            id=obj.id,layer=obj.layer,index=idx,num=num,time=t_eval,waiting=waiting
        },obj)
    end
    if cfg.dm_preview == 1 then
        obj.alpha = (obj.alpha or 1) * (1 - .85*u_ord)
        return
    end

    local has_s3 = (raw_type(obj.sx) == "number")
    local gv_fn = (raw_type(obj.getvalue) == "function") and obj.getvalue or nil
    local cur_x, cur_y, cur_z, cur_rx, cur_ry, cur_rz, cur_sx, cur_sy, cur_sz, cur_zm, cur_al
    local raw_sx, raw_sy, raw_sz, raw_zm, raw_al
    local cache_hit, base_all_ok = false, false
    local scene_k, layer_k, id_k, eff_k, frame_k, oframe_k, rid_k, ref_k
    if gv_fn and num > 1 then
        scene_k  = obj.scene_id or 0
        layer_k  = obj.layer or 0
        id_k     = obj.id or 0
        eff_k    = obj.effect_id or 0
        frame_k  = obj.frame or 0
        oframe_k = obj.originframe
        if raw_type(obj.getinfo) == "function" then
            rid_k = obj.getinfo("rendering_id") or 0
            ref_k = (obj.getinfo("reference_frame") == true)
        else
            rid_k = 0
            ref_k = false
        end
        local c = _ind_delay_base_cache
        if idx > 0 and c
            and c.gv_fn == gv_fn
            and c.scene == scene_k
            and c.layer == layer_k
            and c.id == id_k
            and c.eff == eff_k
            and c.frame == frame_k
            and c.oframe == oframe_k
            and c.rid == rid_k
            and c.ref == ref_k
            and c.t_now == t_now
            and c.total_t == total_t
            and c.num == num
            and c.has_s3 == has_s3 then
            cur_x, cur_y, cur_z = c.x, c.y, c.z
            cur_rx, cur_ry, cur_rz = c.rx, c.ry, c.rz
            cur_sx, cur_sy, cur_sz = c.sx, c.sy, c.sz
            raw_sx, raw_sy, raw_sz = c.rsx, c.rsy, c.rsz
            cur_zm, cur_al = c.zm, c.al
            raw_zm, raw_al = c.rzm, c.ral
            cache_hit, base_all_ok = true, true
        end
    end
    if not cache_hit then
        local all_ok = (gv_fn ~= nil)
        local function gv_base(name, fallback)
            if gv_fn then
                local ok, v = pcall(gv_fn, name, t_now)
                if ok and raw_type(v) == "number" and v >= -1e300 and v <= 1e300 then return v end
            end
            all_ok = false
            return fallback
        end
        cur_x  = gv_base("x",     safe_clamp(obj.x, -1e5, 1e5, 0.0))
        cur_y  = gv_base("y",     safe_clamp(obj.y, -1e5, 1e5, 0.0))
        cur_z  = gv_base("z",     safe_clamp(obj.z, -1e5, 1e5, 0.0))
        cur_rx = gv_base("rx",    safe_clamp(obj.rx, -1e5, 1e5, 0.0))
        cur_ry = gv_base("ry",    safe_clamp(obj.ry, -1e5, 1e5, 0.0))
        cur_rz = gv_base("rz",    safe_clamp(obj.rz, -1e5, 1e5, 0.0))
        if has_s3 then
            raw_sx = gv_base("sx", safe_clamp(obj.sx, 1e-4, 100.0, 1.0))
            raw_sy = gv_base("sy", safe_clamp(obj.sy, 1e-4, 100.0, 1.0))
            raw_sz = gv_base("sz", safe_clamp(obj.sz, 1e-4, 100.0, 1.0))
            cur_sx = math_max(1e-4, raw_sx)
            cur_sy = math_max(1e-4, raw_sy)
            cur_sz = math_max(1e-4, raw_sz)
        else
            raw_sx, raw_sy, raw_sz = 1.0, 1.0, 1.0
            cur_sx, cur_sy, cur_sz = 1.0, 1.0, 1.0
        end
        raw_zm = gv_base("zoom",  safe_clamp(obj.zoom, 0.01, 100.0, 1.0) * 100.0)
        raw_al = gv_base("alpha", safe_clamp(obj.alpha, 0.0, 1.0, 1.0))
        cur_zm = math_max(1.0,  raw_zm)
        cur_al = math_max(1e-4, raw_al)
        base_all_ok = all_ok
        if gv_fn and num > 1 and all_ok then
            local c = _ind_delay_base_cache
            if not c then
                c = {}
                _ind_delay_base_cache = c
            end
            c.gv_fn, c.scene, c.layer, c.id, c.eff = gv_fn, scene_k, layer_k, id_k, eff_k
            c.frame, c.oframe, c.rid, c.ref = frame_k, oframe_k, rid_k, ref_k
            c.t_now, c.total_t, c.num, c.has_s3 = t_now, total_t, num, has_s3
            c.x, c.y, c.z = cur_x, cur_y, cur_z
            c.rx, c.ry, c.rz = cur_rx, cur_ry, cur_rz
            c.sx, c.sy, c.sz = cur_sx, cur_sy, cur_sz
            c.rsx, c.rsy, c.rsz = raw_sx, raw_sy, raw_sz
            c.zm, c.al = cur_zm, cur_al
            c.rzm, c.ral = raw_zm, raw_al
        elseif idx == 0 then
            _ind_delay_base_cache = nil
        end
    end

    local ev_x, ev_y, ev_z, ev_rx, ev_ry, ev_rz, ev_sx, ev_sy, ev_sz, ev_zm, ev_al
    if base_all_ok and math_abs(t_eval - t_now) < 1e-9 then
        ev_x, ev_y, ev_z = cur_x, cur_y, cur_z
        ev_rx, ev_ry, ev_rz = cur_rx, cur_ry, cur_rz
        if has_s3 then
            ev_sx = math_max(0.0, raw_sx)
            ev_sy = math_max(0.0, raw_sy)
            ev_sz = math_max(0.0, raw_sz)
        else
            ev_sx, ev_sy, ev_sz = 1.0, 1.0, 1.0
        end
        ev_zm = math_max(0.0, raw_zm)
        ev_al = math_max(0.0, math_min(1.0, raw_al))
    else
        ev_x  = safe_gv("x",     t_eval, cur_x)
        ev_y  = safe_gv("y",     t_eval, cur_y)
        ev_z  = safe_gv("z",     t_eval, cur_z)
        ev_rx = safe_gv("rx",    t_eval, cur_rx)
        ev_ry = safe_gv("ry",    t_eval, cur_ry)
        ev_rz = safe_gv("rz",    t_eval, cur_rz)
        if has_s3 then
            ev_sx = math_max(0.0, safe_gv("sx", t_eval, cur_sx))
            ev_sy = math_max(0.0, safe_gv("sy", t_eval, cur_sy))
            ev_sz = math_max(0.0, safe_gv("sz", t_eval, cur_sz))
        else
            ev_sx, ev_sy, ev_sz = 1.0, 1.0, 1.0
        end
        ev_zm = math_max(0.0, safe_gv("zoom",  t_eval, cur_zm))
        ev_al = math_max(0.0, math_min(1.0, safe_gv("alpha", t_eval, cur_al)))
    end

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

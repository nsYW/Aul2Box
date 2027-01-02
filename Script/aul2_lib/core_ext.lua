-- Aul2Box Lazy Submodule: core_ext (Geometry/Earcut/Primes, Frontier Native Wrappers, Color Harmony & UTF-8)
return function(B, H)
    local raw_type   = _G.type
    local math_abs   = math.abs
    local math_atan2 = math.atan2
    local math_ceil  = math.ceil
    local math_cos   = math.cos
    local math_floor = math.floor
    local math_huge  = math.huge
    local math_log   = math.log
    local math_pi    = math.pi
    local math_sin   = math.sin
    local math_sqrt  = math.sqrt
    local str_byte   = string.byte
    local tbl_concat = table.concat
    local tbl_sort   = table.sort
    local select     = select
    local pcall      = pcall
    local tonumber   = tonumber
    local setmt      = setmetatable

    local TWO_PI       = 2.0 * math_pi
    local DEG2RAD      = math_pi / 180.0
    local PHI          = (1.0 + math_sqrt(5.0)) * 0.5
    local GOLDEN_ANGLE = TWO_PI / (PHI * PHI)

    local min_safe  = H.min_safe
    local max_safe  = H.max_safe
    local clamp     = H.clamp
    local saturate  = H.saturate
    local is_finite = H.is_finite
    local safe_num  = H.safe_num
    local band      = H.band
    local bor       = H.bor
    local lshift    = H.lshift
    local tnew      = H.tnew

-- ============================================================================
-- 9. Geometry, Spatial Hash, Earcut, Topology & Number Theory

do
    function B.fibonacci_sphere(i, n, radius)
        local rad = radius or 1.0
        if not (n and n > 0) then return 0.0, 0.0, 0.0, 0.0, 1.0, 0.0 end
        local ny = 1.0 - (2.0 * i + 1.0) / n
        local r = math_sqrt(max_safe(0.0, 1.0 - ny * ny))
        local theta = GOLDEN_ANGLE * i
        local nx, nz = math_cos(theta) * r, math_sin(theta) * r
        return nx * rad, ny * rad, nz * rad, nx, ny, nz
    end

    local function mat3_mul(A, B_)
        return {
            A[1]*B_[1]+A[2]*B_[4]+A[3]*B_[7], A[1]*B_[2]+A[2]*B_[5]+A[3]*B_[8], A[1]*B_[3]+A[2]*B_[6]+A[3]*B_[9],
            A[4]*B_[1]+A[5]*B_[4]+A[6]*B_[7], A[4]*B_[2]+A[5]*B_[5]+A[6]*B_[8], A[4]*B_[3]+A[5]*B_[6]+A[6]*B_[9],
            A[7]*B_[1]+A[8]*B_[4]+A[9]*B_[7], A[7]*B_[2]+A[8]*B_[5]+A[9]*B_[8], A[7]*B_[3]+A[8]*B_[6]+A[9]*B_[9],
        }
    end
    local function mat3_inv(H)
        local a,b,c, d,e,f, g,h,i = H[1],H[2],H[3], H[4],H[5],H[6], H[7],H[8],H[9]
        local c11,c12,c13 = e*i-f*h, -(d*i-f*g), d*h-e*g
        local c21,c22,c23 = -(b*i-c*h), a*i-c*g, -(a*h-b*g)
        local c31,c32,c33 = b*f-c*e, -(a*f-c*d), a*e-b*d
        local det = a*c11 + b*c12 + c*c13
        if math_abs(det) < 1e-18 then return nil end
        local inv = 1.0 / det
        return { c11*inv,c21*inv,c31*inv, c12*inv,c22*inv,c32*inv, c13*inv,c23*inv,c33*inv }
    end

    function B.homography_apply(H, x, y)
        local w = H[7] * x + H[8] * y + H[9]
        if math_abs(w) < 1e-18 then return 0.0, 0.0 end
        local inv = 1.0 / w
        return (H[1] * x + H[2] * y + H[3]) * inv, (H[4] * x + H[5] * y + H[6]) * inv
    end

    function B.solve_homography_dlt(s1x,s1y,s2x,s2y,s3x,s3y,s4x,s4y, d1x,d1y,d2x,d2y,d3x,d3y,d4x,d4y)
        local sx, sy = {s1x,s2x,s3x,s4x}, {s1y,s2y,s3y,s4y}
        local dx, dy = {d1x,d2x,d3x,d4x}, {d1y,d2y,d3y,d4y}
        local smx, smy = (s1x+s2x+s3x+s4x)*0.25, (s1y+s2y+s3y+s4y)*0.25
        local dmx, dmy = (d1x+d2x+d3x+d4x)*0.25, (d1y+d2y+d3y+d4y)*0.25
        local sdist, ddist = 0.0, 0.0
        for k = 1, 4 do
            sdist = sdist + math_sqrt((sx[k]-smx)^2 + (sy[k]-smy)^2)
            ddist = ddist + math_sqrt((dx[k]-dmx)^2 + (dy[k]-dmy)^2)
        end
        if sdist < 1e-15 or ddist < 1e-15 then return nil, nil end
        local ss, ds = (4.0 * math_sqrt(2.0)) / sdist, (4.0 * math_sqrt(2.0)) / ddist
        local M8 = {}
        for k = 1, 4 do
            local x, y = (sx[k]-smx)*ss, (sy[k]-smy)*ss
            local u, v = (dx[k]-dmx)*ds, (dy[k]-dmy)*ds
            M8[2*k-1] = { x,y,1, 0,0,0, -u*x,-u*y, u }
            M8[2*k]   = { 0,0,0, x,y,1, -v*x,-v*y, v }
        end
        for col = 1, 8 do
            local piv, maxv = col, math_abs(M8[col][col])
            for row = col + 1, 8 do
                local v = math_abs(M8[row][col])
                if v > maxv then maxv = v; piv = row end
            end
            if maxv < 1e-14 then return nil, nil end
            if piv ~= col then M8[col], M8[piv] = M8[piv], M8[col] end
            local prow = M8[col]; local inv_p = 1.0 / prow[col]
            for j = col, 9 do prow[j] = prow[j] * inv_p end
            for row = 1, 8 do
                if row ~= col then
                    local r = M8[row]; local f = r[col]
                    if f ~= 0.0 then
                        for j = col, 9 do r[j] = r[j] - f * prow[j] end
                    end
                end
            end
        end
        local Hn = { M8[1][9],M8[2][9],M8[3][9], M8[4][9],M8[5][9],M8[6][9], M8[7][9],M8[8][9],1.0 }
        local Ts = { ss,0,-ss*smx, 0,ss,-ss*smy, 0,0,1 }
        local Td_inv = { 1/ds,0,dmx, 0,1/ds,dmy, 0,0,1 }
        local H = mat3_mul(Td_inv, mat3_mul(Hn, Ts))
        if math_abs(H[9]) > 1e-12 then
            local inv9 = 1.0 / H[9]
            for k = 1, 9 do H[k] = H[k] * inv9 end
        end
        return H, mat3_inv(H)
    end

    local SpatialHashGrid = {}
    SpatialHashGrid.__index = SpatialHashGrid
    function SpatialHashGrid.new(cell_size, is_3d)
        local cs = (cell_size and cell_size > 1e-9) and cell_size or 64.0
        return setmt({
            cell_size = cs, inv_cell = 1.0 / cs, is_3d = is_3d and true or false,
            buckets = {}, counts = {}, active_keys = {}, num_active = 0,
        }, SpatialHashGrid)
    end
    local function shg_key2(cx, cy) return (cx + 33554432) * 67108864 + (cy + 33554432) end
    local function shg_key3(cx, cy, cz) return ((cx + 65536) * 131072 + (cy + 65536)) * 131072 + (cz + 65536) end
    function SpatialHashGrid:clear()
        local counts, active = self.counts, self.active_keys
        for i = 1, self.num_active do counts[active[i]] = 0 end
        self.num_active = 0
    end
    function SpatialHashGrid:insert(id, x, y, z)
        local inv = self.inv_cell
        local key = self.is_3d and shg_key3(math_floor(x*inv), math_floor(y*inv), math_floor((z or 0.0)*inv))
                                or shg_key2(math_floor(x*inv), math_floor(y*inv))
        local cnt = self.counts[key]
        if not cnt or cnt == 0 then
            local na = self.num_active + 1; self.num_active = na; self.active_keys[na] = key; cnt = 0
        end
        local b = self.buckets[key]
        if not b then b = {}; self.buckets[key] = b end
        cnt = cnt + 1; b[cnt] = id; self.counts[key] = cnt
    end
    function SpatialHashGrid:query_radius(x, y, radius, out_or_cb, z)
        local inv = self.inv_cell
        local is_cb = (raw_type(out_or_cb) == "function")
        local out = (not is_cb) and (out_or_cb or {}) or nil
        local out_n = 0
        local buckets, counts = self.buckets, self.counts
        local x0, x1 = math_floor((x - radius) * inv), math_floor((x + radius) * inv)
        local y0, y1 = math_floor((y - radius) * inv), math_floor((y + radius) * inv)
        if self.is_3d then
            local zc = z or 0.0
            local z0, z1 = math_floor((zc - radius) * inv), math_floor((zc + radius) * inv)
            for cz = z0, z1 do
                for cy = y0, y1 do
                    for cx = x0, x1 do
                        local key = shg_key3(cx, cy, cz); local cnt = counts[key]
                        if cnt and cnt > 0 then
                            local b = buckets[key]
                            if is_cb then for i = 1, cnt do out_or_cb(b[i]) end
                            else for i = 1, cnt do out_n = out_n + 1; out[out_n] = b[i] end end
                        end
                    end
                end
            end
        else
            for cy = y0, y1 do
                for cx = x0, x1 do
                    local key = shg_key2(cx, cy); local cnt = counts[key]
                    if cnt and cnt > 0 then
                        local b = buckets[key]
                        if is_cb then for i = 1, cnt do out_or_cb(b[i]) end
                        else for i = 1, cnt do out_n = out_n + 1; out[out_n] = b[i] end end
                    end
                end
            end
        end
        if not is_cb then
            for i = out_n + 1, #out do out[i] = nil end
            return out, out_n
        end
    end
    B.SpatialHashGrid = SpatialHashGrid

    local function part1by2(n)
        n = band(n, 0x3FF)
        n = band(bor(n, lshift(n, 16)), 0x030000FF)
        n = band(bor(n, lshift(n, 8)),  0x0300F00F)
        n = band(bor(n, lshift(n, 4)),  0x030C30C3)
        n = band(bor(n, lshift(n, 2)),  0x09249249)
        return n
    end
    function B.morton3d(x, y, z)
        local ix = clamp(math_floor(safe_num(x, 0)), 0, 1023)
        local iy = clamp(math_floor(safe_num(y, 0)), 0, 1023)
        local iz = clamp(math_floor(safe_num(z, 0)), 0, 1023)
        return bor(part1by2(ix), lshift(part1by2(iy), 1), lshift(part1by2(iz), 2))
    end

    function B.clip_polygon_halfplane(poly, ax, ay, bx, by)
        if not poly or #poly == 0 then return {} end
        local is_pairs = (raw_type(poly[1]) == "table")
        local ex, ey = bx - ax, by - ay
        local out, out_n = {}, 0
        if is_pairs then
            local n = #poly
            local px, py = poly[n][1], poly[n][2]
            local dp = ex * (py - ay) - ey * (px - ax)
            for i = 1, n do
                local qx, qy = poly[i][1], poly[i][2]
                local dq = ex * (qy - ay) - ey * (qx - ax)
                if dq >= 0.0 then
                    if dp < 0.0 then
                        local t = dp / (dp - dq)
                        out_n = out_n + 1; out[out_n] = { px + (qx - px) * t, py + (qy - py) * t }
                    end
                    out_n = out_n + 1; out[out_n] = { qx, qy }
                elseif dp >= 0.0 then
                    local t = dp / (dp - dq)
                    out_n = out_n + 1; out[out_n] = { px + (qx - px) * t, py + (qy - py) * t }
                end
                px, py, dp = qx, qy, dq
            end
        else
            local n = math_floor(#poly * 0.5)
            if n == 0 then return {} end
            local px, py = poly[2*n-1], poly[2*n]
            local dp = ex * (py - ay) - ey * (px - ax)
            for i = 1, n do
                local qx, qy = poly[2*i-1], poly[2*i]
                local dq = ex * (qy - ay) - ey * (qx - ax)
                if dq >= 0.0 then
                    if dp < 0.0 then
                        local t = dp / (dp - dq)
                        out_n = out_n + 2; out[out_n-1] = px + (qx - px) * t; out[out_n] = py + (qy - py) * t
                    end
                    out_n = out_n + 2; out[out_n-1] = qx; out[out_n] = qy
                elseif dp >= 0.0 then
                    local t = dp / (dp - dq)
                    out_n = out_n + 2; out[out_n-1] = px + (qx - px) * t; out[out_n] = py + (qy - py) * t
                end
                px, py, dp = qx, qy, dq
            end
        end
        return out
    end

    function B.polygon_moments(poly)
        if not poly or #poly == 0 then return 0.0, 0.0, 0.0, 0.0, 0.0 end
        local is_pairs = (raw_type(poly[1]) == "table")
        local n = is_pairs and #poly or math_floor(#poly * 0.5)
        if n < 3 then return 0.0, 0.0, 0.0, 0.0, 0.0 end
        local a2, cx6, cy6, i12 = 0.0, 0.0, 0.0, 0.0
        local x0 = is_pairs and poly[n][1] or poly[2*n-1]
        local y0 = is_pairs and poly[n][2] or poly[2*n]
        for i = 1, n do
            local x1 = is_pairs and poly[i][1] or poly[2*i-1]
            local y1 = is_pairs and poly[i][2] or poly[2*i]
            local cr = x0 * y1 - x1 * y0
            a2 = a2 + cr
            cx6 = cx6 + (x0 + x1) * cr; cy6 = cy6 + (y0 + y1) * cr
            i12 = i12 + cr * (x0*x0 + x0*x1 + x1*x1 + y0*y0 + y0*y1 + y1*y1)
            x0, y0 = x1, y1
        end
        local signed_area = a2 * 0.5
        local area = math_abs(signed_area)
        if area < 1e-18 then return 0.0, 0.0, 0.0, 0.0, 0.0 end
        local inv6a = 1.0 / (3.0 * a2)
        local cx, cy = cx6 * inv6a, cy6 * inv6a
        return area, cx, cy, max_safe(0.0, math_abs(i12 / 12.0) - area * (cx * cx + cy * cy)), signed_area
    end

    -- Mapbox Earcut 2D triangulation (supports concave polygons & holes; delegates to native core if available)
    local function ec_signed_area(data, start_i, end_i, dim)
        local sum, j = 0.0, end_i - dim
        for i = start_i, end_i - dim, dim do sum = sum + (data[j] - data[i]) * (data[i+1] + data[j+1]); j = i end
        return sum
    end
    local function ec_area(p, q, r) return (q.y - p.y) * (r.x - q.x) - (q.x - p.x) * (r.y - q.y) end
    local function ec_eq(p1, p2) return p1.x == p2.x and p1.y == p2.y end
    local function ec_in_tri(ax,ay,bx,by,cx,cy,px,py)
        return (cx-px)*(ay-py)>=(ax-px)*(cy-py) and (ax-px)*(by-py)>=(bx-px)*(ay-py) and (bx-px)*(cy-py)>=(cx-px)*(by-py)
    end
    local function ec_on_seg(p,q,r)
        return q.x<=max_safe(p.x,r.x) and q.x>=min_safe(p.x,r.x) and q.y<=max_safe(p.y,r.y) and q.y>=min_safe(p.y,r.y)
    end
    local function ec_sgn(v) return v > 0 and 1 or (v < 0 and -1 or 0) end
    local function ec_isect(p1,q1,p2,q2)
        local o1,o2,o3,o4 = ec_sgn(ec_area(p1,q1,p2)), ec_sgn(ec_area(p1,q1,q2)), ec_sgn(ec_area(p2,q2,p1)), ec_sgn(ec_area(p2,q2,q1))
        if o1~=o2 and o3~=o4 then return true end
        if o1==0 and ec_on_seg(p1,p2,q1) then return true end
        if o2==0 and ec_on_seg(p1,q2,q1) then return true end
        if o3==0 and ec_on_seg(p2,p1,q2) then return true end
        if o4==0 and ec_on_seg(p2,q1,q2) then return true end
        return false
    end
    local function ec_loc_in(a,b)
        if ec_area(a.prev,a,a.next) < 0.0 then return ec_area(a,b,a.next)>=0.0 and ec_area(a,a.prev,b)>=0.0 end
        return ec_area(a,b,a.prev)<0.0 or ec_area(a,a.next,b)<0.0
    end
    local function ec_mid_in(a,b)
        local p, inside = a, false
        local px, py = (a.x+b.x)*0.5, (a.y+b.y)*0.5
        repeat
            if ((p.y>py)~=(p.next.y>py)) and p.next.y~=p.y and (px<(p.next.x-p.x)*(py-p.y)/(p.next.y-p.y)+p.x) then
                inside = not inside
            end
            p = p.next
        until p == a
        return inside
    end
    local function ec_isect_poly(a,b)
        local p = a
        repeat
            if p.i~=a.i and p.next.i~=a.i and p.i~=b.i and p.next.i~=b.i and ec_isect(p,p.next,a,b) then return true end
            p = p.next
        until p == a
        return false
    end
    local function ec_valid_diag(a,b)
        return a.next.i~=b.i and a.prev.i~=b.i and not ec_isect_poly(a,b)
            and ((ec_loc_in(a,b) and ec_loc_in(b,a) and ec_mid_in(a,b) and (ec_area(a.prev,a,b.prev)~=0.0 or ec_area(a,b.prev,b)~=0.0))
                 or (ec_eq(a,b) and ec_area(a.prev,a,a.next)>0.0 and ec_area(b.prev,b,b.next)>0.0))
    end
    local function ec_ins(i,x,y,last)
        local p = { i=i, x=x, y=y, prev=nil, next=nil }
        if not last then p.prev=p; p.next=p
        else p.next=last.next; p.prev=last; last.next.prev=p; last.next=p end
        return p
    end
    local function ec_rem(p) p.next.prev = p.prev; p.prev.next = p.next end
    local function ec_list(data,s,e,dim,cw)
        local last = nil
        local want = (ec_signed_area(data,s,e,dim) > 0.0)
        if cw == want then
            for i = s, e - dim, dim do last = ec_ins(math_floor((i-1)/dim)+1, data[i], data[i+1], last) end
        else
            for i = e - dim, s, -dim do last = ec_ins(math_floor((i-1)/dim)+1, data[i], data[i+1], last) end
        end
        if last and ec_eq(last, last.next) then ec_rem(last); last = last.next end
        return last
    end
    local function ec_filter(start, finish)
        if not start then return start end
        if not finish then finish = start end
        local p, again = start, false
        repeat
            again = false
            if ec_eq(p, p.next) or ec_area(p.prev, p, p.next) == 0.0 then
                ec_rem(p); p = p.prev; finish = p
                if p == p.next then break end
                again = true
            else p = p.next end
        until (not again) and (p == finish)
        return finish
    end
    local function ec_split_poly(a,b)
        local a2 = { i=a.i, x=a.x, y=a.y }; local b2 = { i=b.i, x=b.x, y=b.y }
        local an, bp = a.next, b.prev
        a.next=b; b.prev=a; a2.next=an; an.prev=a2; b2.next=a2; a2.prev=b2; bp.next=b2; b2.prev=bp
        return b2
    end
    local function ec_is_ear(ear)
        local a,b,c = ear.prev, ear, ear.next
        if ec_area(a,b,c) >= 0.0 then return false end
        local ax,bx,cx, ay,by,cy = a.x,b.x,c.x, a.y,b.y,c.y
        local x0,y0,x1,y1 = min_safe(ax,bx,cx), min_safe(ay,by,cy), max_safe(ax,bx,cx), max_safe(ay,by,cy)
        local p = c.next
        while p ~= a do
            if p.x>=x0 and p.x<=x1 and p.y>=y0 and p.y<=y1 and ec_in_tri(ax,ay,bx,by,cx,cy,p.x,p.y) and ec_area(p.prev,p,p.next)>=0.0 then
                return false
            end
            p = p.next
        end
        return true
    end
    local function ec_hole_bridge(hole, outer)
        local p, hx, hy, qx, m = outer, hole.x, hole.y, -math_huge, nil
        repeat
            if hy<=p.y and hy>=p.next.y and p.next.y~=p.y then
                local x = p.x + (hy-p.y)*(p.next.x-p.x)/(p.next.y-p.y)
                if x<=hx and x>qx then qx=x; m=(p.x<p.next.x) and p or p.next; if x==hx then return m end end
            end
            p = p.next
        until p == outer
        if not m then return nil end
        local stop, mx, my, tan_min = m, m.x, m.y, math_huge
        p = m
        repeat
            if hx>=p.x and p.x>=mx and hx~=p.x and ec_in_tri(hy<my and hx or qx,hy,mx,my,hy<my and qx or hx,hy,p.x,p.y) then
                local tan = math_abs(hy-p.y)/(hx-p.x)
                if ec_loc_in(p,hole) and (tan<tan_min or (tan==tan_min and p.x>m.x)) then m=p; tan_min=tan end
            end
            p = p.next
        until p == stop
        return m
    end
    local function ec_leftmost(start)
        local p, lm = start, start
        repeat if p.x<lm.x or (p.x==lm.x and p.y<lm.y) then lm=p end; p=p.next until p==start
        return lm
    end
    local function ec_cmp_x(a, b) return a.x < b.x end
    local ec_linked
    local function ec_cure(start, tris)
        local p = start
        repeat
            local a,b = p.prev, p.next.next
            if not ec_eq(a,b) and ec_isect(a,p,p.next,b) and ec_loc_in(a,b) and ec_loc_in(b,a) then
                tris[#tris+1]=a.i; tris[#tris+1]=p.i; tris[#tris+1]=b.i
                ec_rem(p); ec_rem(p.next); p=b; start=b
            end
            p = p.next
        until p == start
        return ec_filter(p)
    end
    local function ec_split_run(start, tris, depth)
        if depth > 32 then return end
        local a = start
        repeat
            local b = a.next.next
            while b ~= a.prev do
                if a.i~=b.i and ec_valid_diag(a,b) then
                    local c = ec_split_poly(a,b)
                    ec_linked(ec_filter(a,a.next), tris, 0, depth + 1)
                    ec_linked(ec_filter(c,c.next), tris, 0, depth + 1)
                    return
                end
                b = b.next
            end
            a = a.next
        until a == start
    end
    ec_linked = function(ear, tris, pass, depth)
        if not ear then return end
        local stop = ear
        while ear.prev ~= ear.next do
            local prev, nxt = ear.prev, ear.next
            if ec_is_ear(ear) then
                tris[#tris+1]=prev.i; tris[#tris+1]=ear.i; tris[#tris+1]=nxt.i
                ec_rem(ear); ear = nxt.next; stop = nxt.next
            else
                ear = nxt
                if ear == stop then
                    if pass == 0 then ec_linked(ec_filter(ear), tris, 1, depth)
                    elseif pass == 1 then ec_linked(ec_cure(ec_filter(ear), tris), tris, 2, depth)
                    elseif pass == 2 then ec_split_run(ear, tris, depth) end
                    break
                end
            end
        end
    end
    -- The jigsaw effect rotates its pieces after triangulation. Reuse only
    -- exact, untransformed outlines. A hash collision is just a cache miss.
    local ec_cache={}
    local function ec_native(coords,n)
        local core=B.core()
        local cut=core and core.geom_earcut
        if raw_type(cut)~="function" then return end
        local slot
        if n<=256 and is_finite(coords[1]) and is_finite(coords[2]) then
            slot=math_floor(64*((coords[1]*.618033989+coords[2]*.414213562+n*.37)%1))
            local saved=ec_cache[slot]
            if saved and #saved.xy==2*n then
                local k=1
                while k<=2*n and saved.xy[k]==coords[k] do k=k+1 end
                if k>2*n then
                    local result={}
                    for i=1,#saved.indices do result[i]=saved.indices[i] end
                    return result
                end
            end
        end
        -- Lua filters collinear vertices before cutting, the native engine
        -- filters them during recovery. Preserve the original ordering there.
        local area=0
        for i=1,2*n,2 do
            local x,y=coords[i],coords[i+1]
            if not is_finite(x) or not is_finite(y) or math_abs(x)>1e9 or math_abs(y)>1e9 then return end
        end
        local prev=2*n-1
        for i=1,2*n,2 do
            local next_i=i==2*n-1 and 1 or i+2
            local x,y=coords[i],coords[i+1]
            local dx,dy=coords[prev]-x,coords[prev+1]-y
            if dx*(coords[next_i+1]-y)==dy*(coords[next_i]-x) then return end
            area=area+dx*(y+coords[prev+1])
            prev=i
        end
        if area==0 then return end
        local ok,raw=pcall(cut,coords)
        if not ok or raw_type(raw)~="table" or #raw~=3*(n-2) then return end
        local indices={}
        for i=1,#raw do
            local k=raw[i]
            if not is_finite(k) or k<0 or k>=n or k~=math_floor(k) then return end
            indices[i]=k+1
        end
        local covered=0
        for i=1,#indices,3 do
            local a,b,c=2*indices[i],2*indices[i+1],2*indices[i+2]
            local abx,aby=coords[b-1]-coords[a-1],coords[b]-coords[a]
            local delta=abx*(coords[c]-coords[a])-aby*(coords[c-1]-coords[a-1])
            if delta<=0 then return end
            covered=covered+delta
        end
        if math_abs(covered-math_abs(area))>1e-8*covered then return end
        if slot then
            local xy,copy={},{}
            for i=1,2*n do xy[i]=coords[i] end
            for i=1,#indices do copy[i]=indices[i] end
            ec_cache[slot]={xy=xy,indices=copy}
        end
        return indices
    end
    function B.earcut(coords, hole_indices, dim)
        dim = dim or 2
        local has_holes = hole_indices and #hole_indices > 0
        if not has_holes and dim==2 and raw_type(coords)=="table" and
           #coords>=256 and #coords<=200000 and #coords%2==0 then
            local result=ec_native(coords,#coords/2)
            if result then return result end
        end
        local outer_len = has_holes and ((hole_indices[1]-1)*dim+1) or (#coords+1)
        local outer = ec_list(coords, 1, outer_len, dim, true)
        local tris = {}
        if not outer or outer.next == outer.prev then return tris end
        if has_holes then
            local queue = {}
            local nh, dlen = #hole_indices, #coords
            for i = 1, nh do
                local si = (hole_indices[i]-1)*dim + 1
                local ei = (i < nh) and ((hole_indices[i+1]-1)*dim + 1) or (dlen + 1)
                local lst = ec_list(coords, si, ei, dim, false)
                if lst then queue[#queue+1] = ec_leftmost(lst) end
            end
            tbl_sort(queue, ec_cmp_x)
            for i = 1, #queue do
                local br = ec_hole_bridge(queue[i], outer)
                if br then
                    local brev = ec_split_poly(br, queue[i])
                    ec_filter(brev, brev.next)
                    outer = ec_filter(br, br.next)
                end
            end
        end
        ec_linked(ec_filter(outer), tris, 0, 0)
        return tris
    end

    -- Number theory: deterministic Miller-Rabin + Wheel-30 sieve
    local function mulmod(a, b, m)
        if m <= 67108864 then return (a * b) % m end
        local res = 0; a = a % m
        while b > 0 do
            if b % 2 == 1 then res = res + a; if res >= m then res = res - m end end
            b = math_floor(b * 0.5); a = a + a; if a >= m then a = a - m end
        end
        return res
    end
    local function powmod(base, exp, m)
        local res = 1; base = base % m
        while exp > 0 do
            if exp % 2 == 1 then res = mulmod(res, base, m) end
            exp = math_floor(exp * 0.5)
            if exp > 0 then base = mulmod(base, base, m) end
        end
        return res
    end
    local MR32 = { 2, 7, 61 }
    local MR64 = { 2, 325, 9375, 28178, 450775, 9780504, 1795265022 }
    function B.is_prime(n)
        if not is_finite(n) or n ~= math_floor(n) or n < 2 then return false end
        if n==2 or n==3 or n==5 then return true end
        if n%2==0 or n%3==0 or n%5==0 then return false end
        if n < 49 then return true end
        if n%7==0 or n%11==0 or n%13==0 or n%17==0 or n%19==0 or n%23==0 or n%29==0 then
            return n==7 or n==11 or n==13 or n==17 or n==19 or n==23 or n==29
        end
        local d, s = n - 1, 0
        while d % 2 == 0 do d = d * 0.5; s = s + 1 end
        local bases = (n < 4759123141) and MR32 or MR64
        for i = 1, #bases do
            local a = bases[i] % n
            if a ~= 0 then
                local x = powmod(a, d, n)
                if x ~= 1 and x ~= n - 1 then
                    local comp = true
                    for _ = 1, s - 1 do
                        x = mulmod(x, x, n)
                        if x == n - 1 then comp = false; break end
                    end
                    if comp then return false end
                end
            end
        end
        return true
    end

    local W30_RES  = { 1, 7, 11, 13, 17, 19, 23, 29 }
    local W30_INV  = { [1]=1, [7]=2, [11]=3, [13]=4, [17]=5, [19]=6, [23]=7, [29]=8 }
    local W30_MASK = { 1, 2, 4, 8, 16, 32, 64, 128 }
    local cached_primes, cached_limit = { 2, 3, 5 }, 5
    local function ensure_sieve(limit)
        limit = math_floor(limit)
        if limit <= cached_limit then return end
        if limit < cached_limit * 2 then limit = max_safe(limit, cached_limit * 2) end
        local max_block = math_floor(limit / 30)
        local comp = {}
        for b = 0, max_block do comp[b] = 0 end
        comp[0] = 1
        local sq = math_floor(math_sqrt(limit))
        local p_max_block = math_floor(sq / 30)
        for b = 0, p_max_block do
            local base = b * 30; local cb = comp[b]
            for r = 1, 8 do
                if band(cb, W30_MASK[r]) == 0 then
                    local p = base + W30_RES[r]
                    if p <= sq then
                        local qb, qr = b, r
                        while true do
                            local m = p * (qb * 30 + W30_RES[qr])
                            if m > limit then break end
                            local mb = math_floor(m / 30)
                            comp[mb] = bor(comp[mb], W30_MASK[W30_INV[m - mb * 30]])
                            qr = qr + 1; if qr > 8 then qr = 1; qb = qb + 1 end
                        end
                    end
                    cb = comp[b]
                end
            end
        end
        local primes, pn = { 2, 3, 5 }, 3
        for b = 0, max_block do
            local base = b * 30; local cb = comp[b]
            for r = 1, 8 do
                local v = base + W30_RES[r]
                if v > limit then break end
                if band(cb, W30_MASK[r]) == 0 then pn = pn + 1; primes[pn] = v end
            end
        end
        cached_primes, cached_limit = primes, limit
    end
    function B.prime_nth(k)
        k = math_floor(safe_num(k, 0))
        if k < 1 then return nil end
        if k <= #cached_primes then return cached_primes[k] end
        local lim = (k < 6) and 15 or (math_ceil(k * (math_log(k) + math_log(math_log(k)))) + 32)
        while #cached_primes < k do ensure_sieve(lim); lim = math_floor(lim * 1.25) + 64 end
        return cached_primes[k]
    end
    function B.prime_count(limit)
        limit = math_floor(safe_num(limit, 0))
        if limit < 2 then return 0 end
        ensure_sieve(limit)
        local lo, hi, ans = 1, #cached_primes, 0
        while lo <= hi do
            local mid = math_floor((lo + hi) * 0.5)
            if cached_primes[mid] <= limit then ans = mid; lo = mid + 1 else hi = mid - 1 end
        end
        return ans
    end
    function B.primes_upto(limit)
        local cnt = B.prime_count(limit)
        local out = {}
        for i = 1, cnt do out[i] = cached_primes[i] end
        return out
    end
end

-- ============================================================================
-- 10. Frontier Native Core Wrappers (MLS-MPM, Heat Geodesic, Helmholtz, Poisson, Topology)

do
    local mpm = {}
    mpm.MAT_LIQUID = 0
    mpm.MAT_JELLY  = 1
    mpm.MAT_SNOW   = 2
    mpm.MAT_SAND   = 3

    function mpm.available()
        local c = B.core()
        return c ~= nil and raw_type(c.mpm_create) == "function"
    end
    function mpm.create(grid_res, max_particles)
        local c = B.core()
        if not (c and raw_type(c.mpm_create) == "function") then return nil end
        local g = math_floor(clamp(safe_num(grid_res, 96), 16, 256))
        local mp = math_floor(clamp(safe_num(max_particles, 32768), 64, 200000))
        local ok, h = pcall(c.mpm_create, g, mp)
        return ok and h or nil
    end
    function mpm.clear(h)
        local c = B.core()
        if not (c and h and raw_type(c.mpm_clear) == "function") then return false end
        local ok, res = pcall(c.mpm_clear, h)
        return ok and (res == true) or false
    end
    function mpm.add_rect(h, x0, y0, x1, y1, mat, r, g, b, vx, vy, spacing)
        local c = B.core()
        if not (c and h and raw_type(c.mpm_add_rect) == "function") then return 0 end
        local rv, gv, bv = safe_num(r, 0.25), safe_num(g, 0.75), safe_num(b, 1.0)
        local cr, cg, cb
        if rv <= 1.0 and gv <= 1.0 and bv <= 1.0 then
            cr = math_floor(saturate(rv) * 255.0 + 0.5)
            cg = math_floor(saturate(gv) * 255.0 + 0.5)
            cb = math_floor(saturate(bv) * 255.0 + 0.5)
        else
            cr = math_floor(clamp(rv, 0.0, 255.0) + 0.5)
            cg = math_floor(clamp(gv, 0.0, 255.0) + 0.5)
            cb = math_floor(clamp(bv, 0.0, 255.0) + 0.5)
        end
        local ok, res = pcall(c.mpm_add_rect, h,
            safe_num(x0, 0.2), safe_num(y0, 0.2), safe_num(x1, 0.5), safe_num(y1, 0.5),
            math_floor(clamp(safe_num(mat, 0), 0, 3)),
            cr, cg, cb,
            safe_num(vx, 0.0), safe_num(vy, 0.0),
            clamp(safe_num(spacing, 0.008), 0.002, 0.1))
        return (ok and raw_type(res) == "number") and res or 0
    end
    function mpm.add_image(h, data, w, h_img, mat, stride, vx, vy)
        local c = B.core()
        if not (c and h and data and raw_type(c.mpm_add_image) == "function") then return 0 end
        local wi, hi = math_floor(safe_num(w, 0)), math_floor(safe_num(h_img, 0))
        if wi <= 0 or hi <= 0 then return 0 end
        local ok, res = pcall(c.mpm_add_image, h, data, wi, hi,
            math_floor(clamp(safe_num(mat, 0), 0, 3)),
            math_floor(clamp(safe_num(stride, 2), 1, 32)),
            safe_num(vx, 0.0), safe_num(vy, 0.0))
        return (ok and raw_type(res) == "number") and res or 0
    end
    function mpm.step(h, target_frame, substeps, gx, gy, young, nu, theta_c, theta_s, friction_deg)
        local c = B.core()
        if not (c and h and raw_type(c.mpm_step) == "function") then return false end
        local ok, res = pcall(c.mpm_step, h,
            math_floor(clamp(safe_num(target_frame, 0), 0, 600000)),
            math_floor(clamp(safe_num(substeps, 10), 1, 32)),
            safe_num(gx, 0.0), safe_num(gy, 9.8),
            clamp(safe_num(young, 14000.0), 10.0, 2e6),
            clamp(safe_num(nu, 0.22), 0.01, 0.48),
            clamp(safe_num(theta_c, 0.025), 0.001, 0.5),
            clamp(safe_num(theta_s, 0.0075), 0.001, 0.5),
            clamp(safe_num(friction_deg, 35.0), 5.0, 75.0))
        if ok and res ~= nil and res ~= false then return res end
        return false
    end
    function mpm.render(h, dst, w, h_img, radius)
        local c = B.core()
        if not (c and h and dst and raw_type(c.mpm_render) == "function") then return false end
        local wi, hi = math_floor(safe_num(w, 0)), math_floor(safe_num(h_img, 0))
        if wi <= 0 or hi <= 0 then return false end
        local ok, res = pcall(c.mpm_render, h, dst, wi, hi,
            clamp(safe_num(radius, 2.5), 0.5, 32.0))
        return ok and (res == true) or false
    end
    function mpm.info(h)
        local c = B.core()
        if not (c and h and raw_type(c.mpm_info) == "function") then return nil end
        local ok, res = pcall(c.mpm_info, h)
        return ok and res or nil
    end
    function mpm.destroy(h)
        local c = B.core()
        if not (c and h and raw_type(c.destroy) == "function") then return false end
        local ok, res = pcall(c.destroy, h)
        return ok and (res == true) or false
    end
    B.mpm = mpm

    function B.geodesic_heat(mask_data, seed_x, seed_y, w, h, out_data)
        local c = B.core()
        local wi, hi = math_floor(safe_num(w, 0)), math_floor(safe_num(h, 0))
        if wi <= 0 or hi <= 0 or not mask_data or not out_data then return false end
        if c and raw_type(c.geodesic_heat_2d) == "function" then
            local ok, res = pcall(c.geodesic_heat_2d, mask_data, safe_num(seed_x, 0), safe_num(seed_y, 0),
                wi, hi, out_data)
            if ok and res ~= nil and res ~= false then return res end
            return false
        end
        return false
    end

    function B.helmholtz_decompose(vx_tbl, vy_tbl, w, h)
        local c = B.core()
        local wi, hi = math_floor(safe_num(w, 0)), math_floor(safe_num(h, 0))
        if wi <= 0 or hi <= 0 or raw_type(vx_tbl) ~= "table" or raw_type(vy_tbl) ~= "table" then return nil end
        if #vx_tbl < wi * hi or #vy_tbl < wi * hi then return nil end
        if c and raw_type(c.helmholtz_decompose_2d) == "function" then
            local ok, res = pcall(c.helmholtz_decompose_2d, vx_tbl, vy_tbl, wi, hi)
            return ok and res or nil
        end
        return nil
    end

    function B.poisson_blend(src_data, dst_data, mask_data, w, h, screen_alpha)
        local c = B.core()
        local wi, hi = math_floor(safe_num(w, 0)), math_floor(safe_num(h, 0))
        if wi <= 0 or hi <= 0 or not src_data or not dst_data or not mask_data then return false end
        if c and raw_type(c.poisson_blend_2d) == "function" then
            local ok, res = pcall(c.poisson_blend_2d, src_data, dst_data, mask_data,
                wi, hi, clamp(safe_num(screen_alpha, 0.01), 0.0, 100.0))
            return ok and (res == true) or false
        end
        return false
    end

    -- Jacobson 2013 Generalized Winding Number (delegates to native core when available)
    function B.winding_2d(px, py, poly_xy)
        px, py = safe_num(px, 0.0), safe_num(py, 0.0)
        if not poly_xy then return 0.0 end
        local is_pairs = (raw_type(poly_xy[1]) == "table")
        local c = B.core()
        if c and raw_type(c.winding_2d) == "function" then
            local flat = poly_xy
            if is_pairs then
                flat = {}
                for i = 1, #poly_xy do
                    flat[2 * i - 1] = safe_num(poly_xy[i][1], 0.0)
                    flat[2 * i]     = safe_num(poly_xy[i][2], 0.0)
                end
            end
            local ok, w = pcall(c.winding_2d, px, py, flat)
            if ok and raw_type(w) == "number" then return w end
        end
        local n = is_pairs and #poly_xy or math_floor(#poly_xy * 0.5)
        if n < 2 then return 0.0 end
        local sum = 0.0
        for i = 1, n do
            local j = (i < n) and (i + 1) or 1
            local ax = is_pairs and poly_xy[i][1] or poly_xy[2*i-1]
            local ay = is_pairs and poly_xy[i][2] or poly_xy[2*i]
            local bx = is_pairs and poly_xy[j][1] or poly_xy[2*j-1]
            local by = is_pairs and poly_xy[j][2] or poly_xy[2*j]
            local ux, uy = ax - px, ay - py
            local vx, vy = bx - px, by - py
            local u2, v2 = ux*ux + uy*uy, vx*vx + vy*vy
            local cr = ux*vy - uy*vx
            local dt = ux*vx + uy*vy
            if u2 < 1e-12 or v2 < 1e-12 or (math_abs(cr) < 1e-12 and dt <= 0.0) then
                return 0.5
            end
            sum = sum + math_atan2(cr, dt)
        end
        return sum / TWO_PI
    end

    -- Robust 2D orientation & incircle (delegates to Shewchuk FMA native core when available)
    function B.orient2d(ax, ay, bx, by, cx, cy)
        ax, ay = safe_num(ax, 0.0), safe_num(ay, 0.0)
        bx, by = safe_num(bx, 0.0), safe_num(by, 0.0)
        cx, cy = safe_num(cx, 0.0), safe_num(cy, 0.0)
        local c = B.core()
        if c and raw_type(c.orient2d) == "function" then
            return c.orient2d(ax, ay, bx, by, cx, cy)
        end
        return (ax - cx) * (by - cy) - (ay - cy) * (bx - cx)
    end

    function B.incircle(ax, ay, bx, by, cx, cy, dx, dy)
        ax, ay = safe_num(ax, 0.0), safe_num(ay, 0.0)
        bx, by = safe_num(bx, 0.0), safe_num(by, 0.0)
        cx, cy = safe_num(cx, 0.0), safe_num(cy, 0.0)
        dx, dy = safe_num(dx, 0.0), safe_num(dy, 0.0)
        local c = B.core()
        if c and raw_type(c.incircle) == "function" then
            return c.incircle(ax, ay, bx, by, cx, cy, dx, dy)
        end
        local adx, ady = ax - dx, ay - dy
        local bdx, bdy = bx - dx, by - dy
        local cdx, cdy = cx - dx, cy - dy
        local al = adx * adx + ady * ady
        local bl = bdx * bdx + bdy * bdy
        local cl = cdx * cdx + cdy * cdy
        return al * (bdx * cdy - cdx * bdy) + bl * (cdx * ady - adx * cdy) + cl * (adx * bdy - bdx * ady)
    end

    function B.persistence_filter(data, w, h, min_persistence)
        local c = B.core()
        local wi, hi = math_floor(safe_num(w, 0)), math_floor(safe_num(h, 0))
        if wi <= 0 or hi <= 0 or not data then return false end
        if c and raw_type(c.persistence_filter_2d) == "function" then
            local ok, res = pcall(c.persistence_filter_2d, data, wi, hi,
                clamp(safe_num(min_persistence, 0.08), 0.0, 1.0))
            if ok and raw_type(res) == "table" then return res end
            return ok and (res == true) or false
        end
        return false
    end
end

-- ============================================================================
-- 15. Oklch Perceptual Color Harmony & WCAG 2.1 Contrast (B.harmony)

do
    local harmony = {}
    local str_sub = string.sub

    local function parse_hex_rgb(col)
        if raw_type(col) == "string" then
            local s = col
            if str_byte(s, 1) == 35 then -- '#'
                s = str_sub(s, 2)
            end
            local n = tonumber(s, 16)
            if n ~= nil then return B.hex_to_rgb(n) end
        end
        return B.hex_to_rgb(col)
    end

    local function oklch_to_gamut_hex(L, C, h)
        L = saturate(L)
        if not (C > 1e-9) or L <= 1e-9 or L >= 1.0 - 1e-9 then
            local sr, sg, sb = B.oklab_to_rgb(L, 0.0, 0.0)
            return B.rgb_to_hex(sr, sg, sb)
        end
        local ch, sh = math_cos(h), math_sin(h)
        local lr, lg, lb = B.oklab_to_linear_rgb(L, C * ch, C * sh)
        if lr >= -1e-6 and lr <= 1.0 + 1e-6
           and lg >= -1e-6 and lg <= 1.0 + 1e-6
           and lb >= -1e-6 and lb <= 1.0 + 1e-6 then
            local sr, sg, sb = B.linear_to_srgb(saturate(lr), saturate(lg), saturate(lb))
            return B.rgb_to_hex(sr, sg, sb)
        end
        local l3 = L * L * L
        local best_r, best_g, best_b = l3, l3, l3
        local lo, hi = 0.0, C
        for _ = 1, 12 do
            local mid = 0.5 * (lo + hi)
            local r1, g1, b1 = B.oklab_to_linear_rgb(L, mid * ch, mid * sh)
            if r1 >= 0.0 and r1 <= 1.0 and g1 >= 0.0 and g1 <= 1.0 and b1 >= 0.0 and b1 <= 1.0 then
                lo = mid
                best_r, best_g, best_b = r1, g1, b1
            else
                hi = mid
            end
        end
        local sr, sg, sb = B.linear_to_srgb(saturate(best_r), saturate(best_g), saturate(best_b))
        return B.rgb_to_hex(sr, sg, sb)
    end

    local function shift_hue(L, C, h, deg)
        local nh = (h + deg * DEG2RAD) % TWO_PI
        if nh < 0.0 then nh = nh + TWO_PI end
        return oklch_to_gamut_hex(L, C, nh)
    end

    function harmony.complement(hex)
        local r, g, b = parse_hex_rgb(hex)
        local L, C, h = B.rgb_to_oklch(r, g, b)
        return shift_hue(L, C, h, 180.0)
    end

    function harmony.triad(hex)
        local r, g, b = parse_hex_rgb(hex)
        local L, C, h = B.rgb_to_oklch(r, g, b)
        return B.rgb_to_hex(r, g, b), shift_hue(L, C, h, 120.0), shift_hue(L, C, h, 240.0)
    end

    function harmony.analogous(hex, deg)
        local d = safe_num(deg, 30.0)
        local r, g, b = parse_hex_rgb(hex)
        local L, C, h = B.rgb_to_oklch(r, g, b)
        return shift_hue(L, C, h, -d), B.rgb_to_hex(r, g, b), shift_hue(L, C, h, d)
    end

    function harmony.split_complement(hex, deg)
        local d = safe_num(deg, 30.0)
        local r, g, b = parse_hex_rgb(hex)
        local L, C, h = B.rgb_to_oklch(r, g, b)
        return B.rgb_to_hex(r, g, b), shift_hue(L, C, h, 180.0 - d), shift_hue(L, C, h, 180.0 + d)
    end

    function harmony.tetrad(hex)
        local r, g, b = parse_hex_rgb(hex)
        local L, C, h = B.rgb_to_oklch(r, g, b)
        return B.rgb_to_hex(r, g, b), shift_hue(L, C, h, 90.0), shift_hue(L, C, h, 180.0), shift_hue(L, C, h, 270.0)
    end

    function harmony.relative_luminance(hex)
        local r, g, b = parse_hex_rgb(hex)
        local lr, lg, lb = B.srgb_to_linear(saturate(r), saturate(g), saturate(b))
        return 0.2126 * lr + 0.7152 * lg + 0.0722 * lb
    end

    function harmony.contrast_ratio(c1, c2)
        local l1 = harmony.relative_luminance(c1)
        local l2 = harmony.relative_luminance(c2)
        if l1 < l2 then l1, l2 = l2, l1 end
        return (l1 + 0.05) / (l2 + 0.05)
    end

    function harmony.best_text_color(bg_hex, light_hex, dark_hex)
        local lt = (light_hex ~= nil) and light_hex or 0xffffff
        local dk = (dark_hex ~= nil) and dark_hex or 0x000000
        local cr_l = harmony.contrast_ratio(bg_hex, lt)
        local cr_d = harmony.contrast_ratio(bg_hex, dk)
        if cr_l >= cr_d then
            return lt, cr_l
        end
        return dk, cr_d
    end

    B.harmony = harmony
end

-- ============================================================================
-- 16. LuaJIT 2.1 UTF-8 Safe CJK String Toolkit (B.utf8)

do
    local u8 = {}
    local str_char = string.char
    local str_sub = string.sub
    local _char_buf = {}

    local function next_byte_pos(s, pos, n)
        local b1 = str_byte(s, pos)
        if not b1 then return pos + 1 end
        if b1 < 0x80 then return pos + 1 end
        if b1 >= 0xC2 and b1 <= 0xDF and pos + 1 <= n then
            local b2 = str_byte(s, pos + 1)
            if b2 >= 0x80 and b2 <= 0xBF then return pos + 2 end
        elseif b1 >= 0xE0 and b1 <= 0xEF and pos + 2 <= n then
            local b2, b3 = str_byte(s, pos + 1, pos + 2)
            if b2 >= 0x80 and b2 <= 0xBF and b3 >= 0x80 and b3 <= 0xBF then
                local cp = (b1 - 0xE0) * 4096 + (b2 - 0x80) * 64 + (b3 - 0x80)
                if cp >= 0x800 and (cp < 0xD800 or cp > 0xDFFF) then return pos + 3 end
            end
        elseif b1 >= 0xF0 and b1 <= 0xF4 and pos + 3 <= n then
            local b2, b3, b4 = str_byte(s, pos + 1, pos + 3)
            if b2 >= 0x80 and b2 <= 0xBF and b3 >= 0x80 and b3 <= 0xBF and b4 >= 0x80 and b4 <= 0xBF then
                local cp = (b1 - 0xF0) * 262144 + (b2 - 0x80) * 4096 + (b3 - 0x80) * 64 + (b4 - 0x80)
                if cp >= 0x10000 and cp <= 0x10FFFF then return pos + 4 end
            end
        end
        return pos + 1
    end

    function u8.codepoint(s, byte_pos)
        if raw_type(s) ~= "string" then return nil, 1 end
        local n = #s
        local pos = math_floor(safe_num(byte_pos, 1))
        if pos < 0 then pos = n + pos + 1 end
        if pos < 1 or pos > n then return nil, pos end
        local b1 = str_byte(s, pos)
        if b1 < 0x80 then return b1, pos + 1 end
        if b1 >= 0xC2 and b1 <= 0xDF and pos + 1 <= n then
            local b2 = str_byte(s, pos + 1)
            if b2 >= 0x80 and b2 <= 0xBF then
                return (b1 - 0xC0) * 64 + (b2 - 0x80), pos + 2
            end
        elseif b1 >= 0xE0 and b1 <= 0xEF and pos + 2 <= n then
            local b2, b3 = str_byte(s, pos + 1, pos + 2)
            if b2 >= 0x80 and b2 <= 0xBF and b3 >= 0x80 and b3 <= 0xBF then
                local cp = (b1 - 0xE0) * 4096 + (b2 - 0x80) * 64 + (b3 - 0x80)
                if cp >= 0x800 and (cp < 0xD800 or cp > 0xDFFF) then
                    return cp, pos + 3
                end
            end
        elseif b1 >= 0xF0 and b1 <= 0xF4 and pos + 3 <= n then
            local b2, b3, b4 = str_byte(s, pos + 1, pos + 3)
            if b2 >= 0x80 and b2 <= 0xBF and b3 >= 0x80 and b3 <= 0xBF and b4 >= 0x80 and b4 <= 0xBF then
                local cp = (b1 - 0xF0) * 262144 + (b2 - 0x80) * 4096 + (b3 - 0x80) * 64 + (b4 - 0x80)
                if cp >= 0x10000 and cp <= 0x10FFFF then
                    return cp, pos + 4
                end
            end
        end
        return 0xFFFD, pos + 1
    end

    function u8.len(s)
        if raw_type(s) ~= "string" then return 0 end
        local n, pos, count = #s, 1, 0
        while pos <= n do
            pos = next_byte_pos(s, pos, n)
            count = count + 1
        end
        return count
    end

    local function encode_cp(cp)
        cp = math_floor(safe_num(cp, -1))
        if cp < 0 or cp > 0x10FFFF or (cp >= 0xD800 and cp <= 0xDFFF) then
            return ""
        end
        if cp < 0x80 then
            return str_char(cp)
        elseif cp < 0x800 then
            local b1 = 0xC0 + math_floor(cp / 64)
            local b2 = 0x80 + (cp % 64)
            return str_char(b1, b2)
        elseif cp < 0x10000 then
            local b1 = 0xE0 + math_floor(cp / 4096)
            local b2 = 0x80 + (math_floor(cp / 64) % 64)
            local b3 = 0x80 + (cp % 64)
            return str_char(b1, b2, b3)
        else
            local b1 = 0xF0 + math_floor(cp / 262144)
            local b2 = 0x80 + (math_floor(cp / 4096) % 64)
            local b3 = 0x80 + (math_floor(cp / 64) % 64)
            local b4 = 0x80 + (cp % 64)
            return str_char(b1, b2, b3, b4)
        end
    end

    function u8.char(...)
        local n = select("#", ...)
        if n == 0 then return "" end
        if n == 1 then return encode_cp((...)) end
        for i = 1, n do
            _char_buf[i] = encode_cp(select(i, ...))
        end
        return tbl_concat(_char_buf, "", 1, n)
    end

    function u8.chars(s)
        if raw_type(s) ~= "string" then return {} end
        local n, pos, k = #s, 1, 0
        local out = tnew and tnew(n, 0) or {}
        while pos <= n do
            local nxt = next_byte_pos(s, pos, n)
            k = k + 1
            out[k] = str_sub(s, pos, nxt - 1)
            pos = nxt
        end
        return out
    end

    function u8.sub(s, i, j)
        if raw_type(s) ~= "string" then return "" end
        local n = #s
        if n == 0 then return "" end
        local si = math_floor(safe_num(i, 1))
        local sj = (j == nil) and -1 or math_floor(safe_num(j, -1))
        if si < 0 or sj < 0 then
            local clen = u8.len(s)
            if si < 0 then si = clen + si + 1 end
            if sj < 0 then sj = clen + sj + 1 end
        end
        if si < 1 then si = 1 end
        if sj < si then return "" end
        local pos, ci = 1, 1
        local sb, eb = nil, nil
        while pos <= n do
            if ci == si then sb = pos end
            local nxt = next_byte_pos(s, pos, n)
            if ci == sj then
                eb = nxt - 1
                break
            end
            pos = nxt
            ci = ci + 1
        end
        if sb == nil then return "" end
        return str_sub(s, sb, eb or n)
    end

    function u8.is_cjk(cp)
        if raw_type(cp) == "string" then
            cp = u8.codepoint(cp, 1)
        end
        if not is_finite(cp) then return false end
        local c = math_floor(cp)
        return (c >= 0x4E00 and c <= 0x9FFF)
            or (c >= 0x3400 and c <= 0x4DBF)
            or (c >= 0x3040 and c <= 0x309F)
            or (c >= 0x30A0 and c <= 0x30FF)
            or (c >= 0x31F0 and c <= 0x31FF)
            or (c >= 0x3000 and c <= 0x303F)
            or (c >= 0xF900 and c <= 0xFAFF)
            or (c >= 0xFF00 and c <= 0xFFEF)
            or (c >= 0x20000 and c <= 0x323AF)
    end

    B.utf8 = u8
end
end

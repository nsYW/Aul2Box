-- Aul2Box Lazy Submodule: geom2d (2D Polygon, Math, Bezier/Hobby, IQ 2D SDF, Mixbox, Layout2D, Native 2D)
return function(B, H)
    local raw_type   = _G.type
    local math_abs   = math.abs
    local math_acos  = math.acos
    local math_atan2 = math.atan2
    local math_ceil  = math.ceil
    local math_cos   = math.cos
    local math_exp   = math.exp
    local math_floor = math.floor
    local math_huge  = math.huge
    local math_log   = math.log
    local math_max   = math.max
    local math_sin   = math.sin
    local math_sqrt  = math.sqrt
    local math_tan   = math.tan
    local str_byte   = string.byte
    local str_format = string.format
    local tbl_sort   = table.sort
    local pairs      = pairs
    local ipairs     = ipairs
    local pcall      = pcall
    local tonumber   = tonumber
    local setmt      = setmetatable
    local PI         = math.pi
    local TWO_PI     = 2.0 * math.pi
    local DEG2RAD    = math.pi / 180.0
    local INV_3      = 1.0 / 3.0
    local PHI        = (1.0 + math.sqrt(5.0)) * 0.5
    local min_safe   = H.min_safe
    local max_safe   = H.max_safe
    local clamp      = H.clamp
    local saturate   = H.saturate
    local safe_num   = H.safe_num
    local fast_div   = H.fast_div
    local cbrt       = H.cbrt

-- ============================================================================
-- 18. 2D Robust Polygon Geometry (B.poly)

do
    local poly = {}
    local EPS = 1e-9
    local SNAP_EPS = 1e-7

    local function read_point(pts, i, mode)
        if mode == 1 then
            local p = pts[i]
            return safe_num(p[1], 0.0), safe_num(p[2], 0.0)
        elseif mode == 2 then
            local p = pts[i]
            return safe_num(p.x, 0.0), safe_num(p.y, 0.0)
        else
            return safe_num(pts[2 * i - 1], 0.0), safe_num(pts[2 * i], 0.0)
        end
    end

    local function detect_poly_mode(pts)
        if raw_type(pts) ~= "table" then return 0, 0 end
        local n = #pts
        if n == 0 then return 0, 0 end
        local first = pts[1]
        if raw_type(first) == "table" then
            if raw_type(first[1]) == "table" then return -1, n end -- multi-polygon list
            if first[1] ~= nil then return 1, n end
            if first.x ~= nil then return 2, n end
            return 0, 0
        elseif raw_type(first) == "number" then
            return 3, math_floor(n * 0.5)
        end
        return 0, 0
    end

    local function signed_area_single(pts, mode, n)
        if n < 3 then return 0.0 end
        local x0, y0 = read_point(pts, n, mode)
        local a2 = 0.0
        for i = 1, n do
            local x1, y1 = read_point(pts, i, mode)
            a2 = a2 + (x0 * y1 - x1 * y0)
            x0, y0 = x1, y1
        end
        return a2 * 0.5
    end

    function poly.area(pts)
        local mode, n = detect_poly_mode(pts)
        if mode == 0 then return 0.0 end
        if mode == -1 then
            local total = 0.0
            for k = 1, n do
                local cm, cn = detect_poly_mode(pts[k])
                if cm > 0 then total = total + signed_area_single(pts[k], cm, cn) end
            end
            return total
        end
        return signed_area_single(pts, mode, n)
    end

    function poly.is_ccw(pts)
        return poly.area(pts) > 0.0
    end

    local function to_clean_ring(pts, force_ccw)
        local mode, n = detect_poly_mode(pts)
        if mode <= 0 or n < 3 then return {} end
        local out, m = {}, 0
        for i = 1, n do
            local x, y = read_point(pts, i, mode)
            if m == 0 or math_abs(x - out[m][1]) > EPS or math_abs(y - out[m][2]) > EPS then
                m = m + 1
                out[m] = { x, y }
            end
        end
        while m > 1 and math_abs(out[m][1] - out[1][1]) <= EPS and math_abs(out[m][2] - out[1][2]) <= EPS do
            out[m] = nil
            m = m - 1
        end
        if m < 3 then return {} end
        if force_ccw and signed_area_single(out, 1, m) < 0.0 then
            local lo, hi = 1, m
            while lo < hi do
                out[lo], out[hi] = out[hi], out[lo]
                lo = lo + 1
                hi = hi - 1
            end
        end
        return out
    end

    local function simplify_ring(ring)
        local n = #ring
        if n < 3 then return {} end
        local out = ring
        local changed = true
        while changed and #out >= 3 do
            changed = false
            local nxt, m = {}, 0
            local cn = #out
            for i = 1, cn do
                local p0 = out[(i == 1) and cn or (i - 1)]
                local p1 = out[i]
                local p2 = out[(i == cn) and 1 or (i + 1)]
                local dx1, dy1 = p1[1] - p0[1], p1[2] - p0[2]
                local dx2, dy2 = p2[1] - p1[1], p2[2] - p1[2]
                local l1 = math_sqrt(dx1 * dx1 + dy1 * dy1)
                local l2 = math_sqrt(dx2 * dx2 + dy2 * dy2)
                local drop = false
                if l1 <= EPS or l2 <= EPS then
                    drop = true
                else
                    local cr = math_abs(B.orient2d(p0[1], p0[2], p1[1], p1[2], p2[1], p2[2]))
                    if cr <= EPS * (l1 + l2) and (dx1 * dx2 + dy1 * dy2) >= -EPS * l1 * l2 then
                        drop = true
                    end
                end
                if drop then
                    changed = true
                else
                    m = m + 1
                    nxt[m] = p1
                end
            end
            out = nxt
        end
        if #out < 3 then return {} end
        return out
    end

    function poly.clip_convex(subject, clip)
        local subj = to_clean_ring(subject, false)
        local clp = to_clean_ring(clip, true)
        if #subj < 3 or #clp < 3 then return {} end
        local cur = subj
        local cn = #clp
        for i = 1, cn do
            local a = clp[i]
            local b = clp[(i < cn) and (i + 1) or 1]
            local ax, ay, bx, by = a[1], a[2], b[1], b[2]
            local nxt, m = {}, 0
            local sn = #cur
            if sn == 0 then return {} end
            local px, py = cur[sn][1], cur[sn][2]
            local dp = B.orient2d(ax, ay, bx, by, px, py)
            for j = 1, sn do
                local qx, qy = cur[j][1], cur[j][2]
                local dq = B.orient2d(ax, ay, bx, by, qx, qy)
                if dq >= -EPS then
                    if dp < -EPS then
                        local den = dp - dq
                        local t = (math_abs(den) > 1e-18) and saturate(dp / den) or 0.0
                        m = m + 1
                        nxt[m] = { px + (qx - px) * t, py + (qy - py) * t }
                    end
                    m = m + 1
                    nxt[m] = { qx, qy }
                elseif dp >= -EPS then
                    local den = dp - dq
                    local t = (math_abs(den) > 1e-18) and saturate(dp / den) or 0.0
                    m = m + 1
                    nxt[m] = { px + (qx - px) * t, py + (qy - py) * t }
                end
                px, py, dp = qx, qy, dq
            end
            cur = nxt
            if #cur < 3 then return {} end
        end
        return simplify_ring(cur)
    end

    -- Exact winding number using Shewchuk orient2d (works for arbitrary simple concave polygons)
    local function winding_number(px, py, ring)
        local wn = 0
        local n = #ring
        local ax, ay = ring[n][1], ring[n][2]
        for i = 1, n do
            local bx, by = ring[i][1], ring[i][2]
            if ay <= py then
                if by > py then
                    if B.orient2d(ax, ay, bx, by, px, py) > 0.0 then
                        wn = wn + 1
                    end
                end
            else
                if by <= py then
                    if B.orient2d(ax, ay, bx, by, px, py) < 0.0 then
                        wn = wn - 1
                    end
                end
            end
            ax, ay = bx, by
        end
        return wn
    end

    local function ring_bbox(ring)
        local minx, miny = ring[1][1], ring[1][2]
        local maxx, maxy = minx, miny
        for i = 2, #ring do
            local x, y = ring[i][1], ring[i][2]
            if x < minx then minx = x end
            if x > maxx then maxx = x end
            if y < miny then miny = y end
            if y > maxy then maxy = y end
        end
        return minx, miny, maxx, maxy
    end

    local function clone_ring(ring)
        local out = {}
        for i = 1, #ring do out[i] = { ring[i][1], ring[i][2] } end
        return out
    end

    local function cmp_area_desc(a, b)
        return signed_area_single(a, 1, #a) > signed_area_single(b, 1, #b)
    end

    local function flatten_pts(pts)
        local mode, n = detect_poly_mode(pts)
        if mode <= 0 or n == 0 then return nil, 0 end
        local flat = {}
        for i = 1, n do
            local x, y = read_point(pts, i, mode)
            flat[2 * i - 1], flat[2 * i] = x, y
        end
        return flat, n
    end

    local function unflatten_pts(flat)
        if raw_type(flat) ~= "table" then return nil end
        local len = #flat
        if len < 2 or (len % 2) ~= 0 then return nil end
        local out = {}
        local m = math_floor(len * 0.5)
        for i = 1, m do
            out[i] = { flat[2 * i - 1], flat[2 * i] }
        end
        return out
    end

    local function unpack_contour_list(res, sizes)
        local rt = raw_type(res)
        if rt == "userdata" then
            local cnt = safe_num(res.count, #res)
            local rings = {}
            for i = 1, cnt do
                local c = res[i]
                local ring = unflatten_pts(c)
                if ring and #ring >= 3 then rings[#rings + 1] = ring end
            end
            return rings
        elseif rt == "table" then
            if raw_type(sizes) == "table" then
                local rings, off = {}, 0
                for k = 1, #sizes do
                    local m = math_floor(safe_num(sizes[k], 0))
                    if m >= 3 then
                        local ring = {}
                        for i = 1, m do
                            ring[i] = { res[off + 2 * i - 1], res[off + 2 * i] }
                        end
                        rings[#rings + 1] = ring
                    end
                    off = off + m * 2
                end
                return rings
            end
            return res
        end
        return nil
    end

    function poly.boolean_op(polyA, polyB, op, fill_rule)
        local mode_op = (op == "union") and 1
            or ((op == "intersect" or op == "intersection") and 2)
            or ((op == "diff" or op == "difference" or op == "subtract") and 3)
            or ((op == "xor") and 4)
            or 0
        if mode_op == 0 then return {} end

        local nat = B.core()
        if nat and raw_type(nat.poly2d_boolean) == "function" then
            local flatA = flatten_pts(polyA)
            local flatB = flatten_pts(polyB)
            if flatA and flatB then
                local op_id = mode_op - 1 -- Core: 0=union, 1=intersect, 2=diff, 3=xor
                local fr_id = 1
                if fill_rule == "evenodd" or fill_rule == 0 then fr_id = 0
                elseif fill_rule == "positive" or fill_rule == 2 then fr_id = 2
                elseif fill_rule == "negative" or fill_rule == 3 then fr_id = 3 end
                local ok, res, sizes = pcall(nat.poly2d_boolean, flatA, flatB, op_id, fr_id)
                if ok and res ~= nil then
                    local rings = unpack_contour_list(res, sizes)
                    if rings then
                        if #rings > 1 then tbl_sort(rings, cmp_area_desc) end
                        return rings
                    end
                end
            end
        end

        local A = simplify_ring(to_clean_ring(polyA, true))
        local B_ring = simplify_ring(to_clean_ring(polyB, true))
        local a_valid = (#A >= 3 and math_abs(signed_area_single(A, 1, #A)) > EPS)
        local b_valid = (#B_ring >= 3 and math_abs(signed_area_single(B_ring, 1, #B_ring)) > EPS)
        if not a_valid and not b_valid then return {} end
        if not a_valid then
            return (mode_op == 1 or mode_op == 4) and { clone_ring(B_ring) } or {}
        end
        if not b_valid then
            return (mode_op == 2) and {} or { clone_ring(A) }
        end

        local minAx, minAy, maxAx, maxAy = ring_bbox(A)
        local minBx, minBy, maxBx, maxBy = ring_bbox(B_ring)
        if maxAx < minBx - SNAP_EPS or maxBx < minAx - SNAP_EPS
           or maxAy < minBy - SNAP_EPS or maxBy < minAy - SNAP_EPS then
            if mode_op == 2 then return {} end
            if mode_op == 3 then return { clone_ring(A) } end
            return { clone_ring(A), clone_ring(B_ring) }
        end

        local nA, nB = #A, #B_ring
        local splitsA, splitsB = {}, {}
        for i = 1, nA do splitsA[i] = { 0.0, 1.0 } end
        for j = 1, nB do splitsB[j] = { 0.0, 1.0 } end

        -- Step 1: Collect all edge-edge intersections & collinear overlaps via Shewchuk orient2d
        for i = 1, nA do
            local p1 = A[i]
            local p2 = A[(i < nA) and (i + 1) or 1]
            local p1x, p1y, p2x, p2y = p1[1], p1[2], p2[1], p2[2]
            local dAx, dAy = p2x - p1x, p2y - p1y
            local lenA2 = dAx * dAx + dAy * dAy
            local minexA, maxexA = min_safe(p1x, p2x) - SNAP_EPS, max_safe(p1x, p2x) + SNAP_EPS
            local mineyA, maxeyA = min_safe(p1y, p2y) - SNAP_EPS, max_safe(p1y, p2y) + SNAP_EPS
            local tolA = EPS * (math_abs(dAx) + math_abs(dAy) + 1.0)
            local sA = splitsA[i]
            for j = 1, nB do
                local q1 = B_ring[j]
                local q2 = B_ring[(j < nB) and (j + 1) or 1]
                local q1x, q1y, q2x, q2y = q1[1], q1[2], q2[1], q2[2]
                if max_safe(q1x, q2x) >= minexA and min_safe(q1x, q2x) <= maxexA
                   and max_safe(q1y, q2y) >= mineyA and min_safe(q1y, q2y) <= maxeyA then
                    local dBx, dBy = q2x - q1x, q2y - q1y
                    local lenB2 = dBx * dBx + dBy * dBy
                    local o1 = B.orient2d(p1x, p1y, p2x, p2y, q1x, q1y)
                    local o2 = B.orient2d(p1x, p1y, p2x, p2y, q2x, q2y)
                    local o3 = B.orient2d(q1x, q1y, q2x, q2y, p1x, p1y)
                    local o4 = B.orient2d(q1x, q1y, q2x, q2y, p2x, p2y)
                    local sB = splitsB[j]
                    if math_abs(o1) <= tolA and math_abs(o2) <= tolA then
                        -- Collinear segments: split each at the other's interior endpoints
                        if lenA2 > 1e-18 then
                            local t1 = ((q1x - p1x) * dAx + (q1y - p1y) * dAy) / lenA2
                            local t2 = ((q2x - p1x) * dAx + (q2y - p1y) * dAy) / lenA2
                            if t1 > EPS and t1 < 1.0 - EPS then sA[#sA + 1] = t1 end
                            if t2 > EPS and t2 < 1.0 - EPS then sA[#sA + 1] = t2 end
                        end
                        if lenB2 > 1e-18 then
                            local u1 = ((p1x - q1x) * dBx + (p1y - q1y) * dBy) / lenB2
                            local u2 = ((p2x - q1x) * dBx + (p2y - q1y) * dBy) / lenB2
                            if u1 > EPS and u1 < 1.0 - EPS then sB[#sB + 1] = u1 end
                            if u2 > EPS and u2 < 1.0 - EPS then sB[#sB + 1] = u2 end
                        end
                    else
                        local tolB = EPS * (math_abs(dBx) + math_abs(dBy) + 1.0)
                        local straddleA = (o1 * o2 <= tolA * tolA)
                        local straddleB = (o3 * o4 <= tolB * tolB)
                        if straddleA and straddleB then
                            local denom = dAx * dBy - dAy * dBx
                            if math_abs(denom) > 1e-15 then
                                local rx, ry = q1x - p1x, q1y - p1y
                                local t = (rx * dBy - ry * dBx) / denom
                                local u = (rx * dAy - ry * dAx) / denom
                                if t >= -EPS and t <= 1.0 + EPS and u >= -EPS and u <= 1.0 + EPS then
                                    if t > EPS and t < 1.0 - EPS then sA[#sA + 1] = t end
                                    if u > EPS and u < 1.0 - EPS then sB[#sB + 1] = u end
                                end
                            end
                        end
                    end
                end
            end
        end

        -- Step 2: Canonical vertex interning & elementary sub-segment generation
        local vx, vy, vcount = {}, {}, 0
        local function intern_vertex(x, y)
            for k = 1, vcount do
                if math_abs(vx[k] - x) <= SNAP_EPS and math_abs(vy[k] - y) <= SNAP_EPS then
                    return k
                end
            end
            vcount = vcount + 1
            vx[vcount], vy[vcount] = x, y
            return vcount
        end

        local function build_subsegments(ring, splits)
            local segs, sn = {}, 0
            local rn = #ring
            for i = 1, rn do
                local p1 = ring[i]
                local p2 = ring[(i < rn) and (i + 1) or 1]
                local p1x, p1y, dx, dy = p1[1], p1[2], p2[1] - p1[1], p2[2] - p1[2]
                local ts = splits[i]
                tbl_sort(ts)
                local prev_t = ts[1]
                local prev_v = intern_vertex(p1x + dx * prev_t, p1y + dy * prev_t)
                for k = 2, #ts do
                    local cur_t = ts[k]
                    if cur_t - prev_t > EPS then
                        local cur_v = intern_vertex(p1x + dx * cur_t, p1y + dy * cur_t)
                        if cur_v ~= prev_v then
                            sn = sn + 1
                            segs[sn] = { prev_v, cur_v }
                            prev_v = cur_v
                        end
                        prev_t = cur_t
                    end
                end
            end
            return segs
        end

        local segsA = build_subsegments(A, splitsA)
        local segsB = build_subsegments(B_ring, splitsB)

        local VSTRIDE = vcount + 1
        local mapA, mapB = {}, {}
        for i = 1, #segsA do
            local e = segsA[i]
            mapA[e[1] * VSTRIDE + e[2]] = true
        end
        for i = 1, #segsB do
            local e = segsB[i]
            mapB[e[1] * VSTRIDE + e[2]] = true
        end

        -- Step 3: Classify directed sub-segments by topological coincidence + winding number
        local kept_u, kept_v, kn = {}, {}, 0
        local function add_edge(u, v)
            kn = kn + 1
            kept_u[kn] = u
            kept_v[kn] = v
        end

        for i = 1, #segsA do
            local u, v = segsA[i][1], segsA[i][2]
            local same = mapB[u * VSTRIDE + v]
            local opp  = mapB[v * VSTRIDE + u]
            if same then
                if mode_op == 1 or mode_op == 2 then add_edge(u, v) end
            elseif opp then
                if mode_op == 3 or mode_op == 4 then add_edge(u, v) end
            else
                local mx, my = 0.5 * (vx[u] + vx[v]), 0.5 * (vy[u] + vy[v])
                local inside_b = (winding_number(mx, my, B_ring) ~= 0)
                if mode_op == 1 then
                    if not inside_b then add_edge(u, v) end
                elseif mode_op == 2 then
                    if inside_b then add_edge(u, v) end
                elseif mode_op == 3 then
                    if not inside_b then add_edge(u, v) end
                else -- xor
                    if inside_b then add_edge(v, u) else add_edge(u, v) end
                end
            end
        end

        for i = 1, #segsB do
            local u, v = segsB[i][1], segsB[i][2]
            if not mapA[u * VSTRIDE + v] and not mapA[v * VSTRIDE + u] then
                local mx, my = 0.5 * (vx[u] + vx[v]), 0.5 * (vy[u] + vy[v])
                local inside_a = (winding_number(mx, my, A) ~= 0)
                if mode_op == 1 then
                    if not inside_a then add_edge(u, v) end
                elseif mode_op == 2 then
                    if inside_a then add_edge(u, v) end
                elseif mode_op == 3 then
                    if inside_a then add_edge(v, u) end -- reversed: interior of A\B lies to the left
                else -- xor
                    if inside_a then add_edge(v, u) else add_edge(u, v) end
                end
            end
        end

        if kn < 3 then return {} end

        -- Step 4: Trace closed polygons with smallest-CW-turn resolution at shared vertices
        local out_adj = {}
        local used = {}
        for i = 1, kn do
            local u = kept_u[i]
            local list = out_adj[u]
            if not list then list = {}; out_adj[u] = list end
            list[#list + 1] = i
        end

        local results, rn = {}, 0
        for start_e = 1, kn do
            if not used[start_e] then
                local loop_pts, ln = {}, 0
                local cur_e = start_e
                local start_u = kept_u[start_e]
                local guard = 0
                while cur_e ~= nil and not used[cur_e] and guard <= kn do
                    guard = guard + 1
                    used[cur_e] = true
                    local u, v = kept_u[cur_e], kept_v[cur_e]
                    ln = ln + 1
                    loop_pts[ln] = { vx[u], vy[u] }
                    if v == start_u then
                        break
                    end
                    local cands = out_adj[v]
                    if not cands then cur_e = nil; break end
                    local next_e = nil
                    local unused_count = 0
                    for k = 1, #cands do
                        if not used[cands[k]] then
                            unused_count = unused_count + 1
                            next_e = cands[k]
                        end
                    end
                    if unused_count > 1 then
                        local in_ang = math_atan2(vy[u] - vy[v], vx[u] - vx[v])
                        local best_e, best_cw = nil, math_huge
                        for k = 1, #cands do
                            local ce = cands[k]
                            if not used[ce] then
                                local w = kept_v[ce]
                                local out_ang = math_atan2(vy[w] - vy[v], vx[w] - vx[v])
                                local cw = (in_ang - out_ang) % TWO_PI
                                if cw <= 1e-12 then cw = TWO_PI end
                                if cw < best_cw then
                                    best_cw = cw
                                    best_e = ce
                                end
                            end
                        end
                        next_e = best_e
                    end
                    cur_e = next_e
                end
                if ln >= 3 then
                    local clean = simplify_ring(loop_pts)
                    if #clean >= 3 and math_abs(signed_area_single(clean, 1, #clean)) > EPS then
                        rn = rn + 1
                        results[rn] = clean
                    end
                end
            end
        end

        if rn > 1 then tbl_sort(results, cmp_area_desc) end
        return results
    end

    function poly.offset(pts, dist, miter_limit, join_type)
        local nat = B.core()
        if nat and raw_type(nat.poly2d_offset) == "function" then
            local flat = flatten_pts(pts)
            if flat and #flat >= 6 then
                local d = safe_num(dist, 0.0)
                local mlim = max_safe(safe_num(miter_limit, 2.0), 1.0)
                local jt = join_type or "miter"
                local ok, res, sizes = pcall(nat.poly2d_offset, flat, d, jt, mlim)
                if ok and res ~= nil then
                    local rings = unpack_contour_list(res, sizes)
                    if rings then
                        if #rings == 0 then return {} end
                        if #rings > 1 then tbl_sort(rings, cmp_area_desc) end
                        return rings[1]
                    end
                end
            end
        end
        local ring = simplify_ring(to_clean_ring(pts, false))
        local n = #ring
        if n < 3 then return {} end
        local d = safe_num(dist, 0.0)
        if math_abs(d) <= 1e-12 then return clone_ring(ring) end
        local mlim = max_safe(safe_num(miter_limit, 2.0), 1.0)
        local orig_area = signed_area_single(ring, 1, n)
        if math_abs(orig_area) <= 1e-12 then return {} end
        local s = (orig_area > 0.0) and 1.0 or -1.0 -- +1 for CCW, -1 for CW

        -- Precompute edge unit tangents and outward unit normals
        local tx, ty, nx, ny = {}, {}, {}, {}
        for i = 1, n do
            local p1 = ring[i]
            local p2 = ring[(i < n) and (i + 1) or 1]
            local dx, dy = p2[1] - p1[1], p2[2] - p1[2]
            local len = math_sqrt(dx * dx + dy * dy)
            if len > 1e-15 then
                local inv = 1.0 / len
                tx[i], ty[i] = dx * inv, dy * inv
                nx[i], ny[i] = s * dy * inv, -s * dx * inv
            else
                tx[i], ty[i], nx[i], ny[i] = 1.0, 0.0, 0.0, -s
            end
        end

        local abs_d = math_abs(d)
        local dir = (d >= 0.0) and 1.0 or -1.0
        local min_denom = 2.0 / (mlim * mlim)
        local bevel_delta = abs_d * math_sqrt(max_safe(0.0, mlim * mlim - 1.0)) * dir
        local out, m = {}, 0
        local first_idx, last_idx = {}, {}

        for i = 1, n do
            local prev = (i == 1) and n or (i - 1)
            local px, py = ring[i][1], ring[i][2]
            local n1x, n1y = nx[prev], ny[prev]
            local n2x, n2y = nx[i], ny[i]
            local cos_a = clamp(n1x * n2x + n1y * n2y, -1.0, 1.0)
            local denom = 1.0 + cos_a
            local cross_n = n1x * n2y - n1y * n2x
            local is_outer = (s * cross_n * d > 0.0)
            first_idx[i] = m + 1

            if denom >= min_denom and denom > 1e-12 then
                local k = d / denom
                m = m + 1
                out[m] = { px + (n1x + n2x) * k, py + (n1y + n2y) * k }
            elseif is_outer then
                -- Miter exceeds miter_limit on outer corner: exact bevel clamped to miter_limit * |d|
                local q1x, q1y = px + n1x * d, py + n1y * d
                local q2x, q2y = px + n2x * d, py + n2y * d
                if math_abs(bevel_delta) > EPS and denom > 1e-12 then
                    local t1x, t1y = tx[prev], ty[prev]
                    local t2x, t2y = tx[i], ty[i]
                    local c1x, c1y = q1x + t1x * bevel_delta, q1y + t1y * bevel_delta
                    local c2x, c2y = q2x - t2x * bevel_delta, q2y - t2y * bevel_delta
                    m = m + 1; out[m] = { c1x, c1y }
                    if math_abs(c1x - c2x) > EPS or math_abs(c1y - c2y) > EPS then
                        m = m + 1; out[m] = { c2x, c2y }
                    end
                else
                    m = m + 1; out[m] = { q1x, q1y }
                    if math_abs(q1x - q2x) > EPS or math_abs(q1y - q2y) > EPS then
                        m = m + 1; out[m] = { q2x, q2y }
                    end
                end
            else
                -- Inner sharp corner: clamp bisector length safely
                local bx, by = n1x + n2x, n1y + n2y
                local blen = math_sqrt(bx * bx + by * by)
                if blen > 1e-12 then
                    local scale = (d >= 0.0 and 1.0 or -1.0) * min_safe(abs_d * mlim, abs_d / max_safe(blen * 0.5, 1e-12)) / blen
                    m = m + 1
                    out[m] = { px + bx * scale, py + by * scale }
                else
                    m = m + 1
                    out[m] = { px + n1x * d, py + n1y * d }
                end
            end
            last_idx[i] = m
        end

        if d < 0.0 then
            local fwd_edges = 0
            for i = 1, n do
                local ni = (i < n) and (i + 1) or 1
                local p1, p2 = out[last_idx[i]], out[first_idx[ni]]
                if ((p2[1] - p1[1]) * tx[i] + (p2[2] - p1[2]) * ty[i]) > EPS then
                    fwd_edges = fwd_edges + 1
                end
            end
            if fwd_edges == 0 then return {} end
        end

        out = simplify_ring(out)
        if #out < 3 then return {} end
        local new_area = signed_area_single(out, 1, #out)
        if d < 0.0 and (orig_area * new_area <= 0.0 or math_abs(new_area) <= EPS) then
            return {}
        end
        return out
    end

    -- Iterative Ramer-Douglas-Peucker polyline/polygon simplification
    function poly.simplify_rdp(pts, eps, closed)
        local nat = B.core()
        if nat and raw_type(nat.poly2d_simplify_rdp) == "function" then
            local flat = flatten_pts(pts)
            if flat and #flat >= 2 then
                local ok, res = pcall(nat.poly2d_simplify_rdp, flat, max_safe(safe_num(eps, 1.0), 0.0), closed and true or false)
                if ok and raw_type(res) == "table" then
                    if raw_type(res[1]) == "table" then return res end
                    local pts_out = unflatten_pts(res)
                    if pts_out then return pts_out end
                end
            end
        end
        local mode, n = detect_poly_mode(pts)
        if mode <= 0 or n == 0 then return {} end
        local tol = max_safe(safe_num(eps, 1.0), 0.0)
        local tol2 = tol * tol
        local px, py = {}, {}
        for i = 1, n do px[i], py[i] = read_point(pts, i, mode) end
        if n <= 2 then
            local out = {}
            for i = 1, n do out[i] = { px[i], py[i] } end
            return out
        end
        if closed then
            px[n + 1], py[n + 1] = px[1], py[1]
            n = n + 1
        end
        local keep = {}
        keep[1] = true; keep[n] = true
        local st_a, st_b, sp = { 1 }, { n }, 1
        while sp > 0 do
            local ia, ib = st_a[sp], st_b[sp]
            sp = sp - 1
            if ib - ia > 1 then
                local ax, ay, bx, by = px[ia], py[ia], px[ib], py[ib]
                local dx, dy = bx - ax, by - ay
                local l2 = dx * dx + dy * dy
                local best_d2, best_i = -1.0, ia
                for i = ia + 1, ib - 1 do
                    local d2
                    if l2 > 1e-18 then
                        local t = clamp(((px[i] - ax) * dx + (py[i] - ay) * dy) / l2, 0.0, 1.0)
                        local ex, ey = px[i] - (ax + dx * t), py[i] - (ay + dy * t)
                        d2 = ex * ex + ey * ey
                    else
                        local ex, ey = px[i] - ax, py[i] - ay
                        d2 = ex * ex + ey * ey
                    end
                    if d2 > best_d2 then best_d2 = d2; best_i = i end
                end
                if best_d2 > tol2 then
                    keep[best_i] = true
                    sp = sp + 1; st_a[sp] = ia;     st_b[sp] = best_i
                    sp = sp + 1; st_a[sp] = best_i; st_b[sp] = ib
                end
            end
        end
        local out, m = {}, 0
        local last_i = closed and (n - 1) or n
        for i = 1, last_i do
            if keep[i] then m = m + 1; out[m] = { px[i], py[i] } end
        end
        return out
    end

    -- Andrew's Monotone Chain O(N log N) exact 2D Convex Hull (CCW)
    function poly.convex_hull(pts)
        local nat = B.core()
        if nat and raw_type(nat.poly2d_convex_hull) == "function" then
            local flat = flatten_pts(pts)
            if flat and #flat >= 2 then
                local ok, res = pcall(nat.poly2d_convex_hull, flat)
                if ok and raw_type(res) == "table" then
                    if raw_type(res[1]) == "table" then return res end
                    local pts_out = unflatten_pts(res)
                    if pts_out then return pts_out end
                end
            end
        end
        local mode, n = detect_poly_mode(pts)
        if mode <= 0 or n == 0 then return {} end
        local arr = {}
        for i = 1, n do
            local x, y = read_point(pts, i, mode)
            arr[i] = { x, y }
        end
        if n <= 2 then return arr end
        tbl_sort(arr, function(a, b)
            if a[1] ~= b[1] then return a[1] < b[1] end
            return a[2] < b[2]
        end)
        local lo, ln = {}, 0
        for i = 1, n do
            local p = arr[i]
            while ln >= 2 and B.orient2d(lo[ln-1][1], lo[ln-1][2], lo[ln][1], lo[ln][2], p[1], p[2]) <= 0.0 do
                lo[ln] = nil; ln = ln - 1
            end
            ln = ln + 1; lo[ln] = p
        end
        local hi, hn = {}, 0
        for i = n, 1, -1 do
            local p = arr[i]
            while hn >= 2 and B.orient2d(hi[hn-1][1], hi[hn-1][2], hi[hn][1], hi[hn][2], p[1], p[2]) <= 0.0 do
                hi[hn] = nil; hn = hn - 1
            end
            hn = hn + 1; hi[hn] = p
        end
        local out, m = {}, 0
        for i = 1, ln - 1 do m = m + 1; out[m] = lo[i] end
        for i = 1, hn - 1 do m = m + 1; out[m] = hi[i] end
        if m == 0 and ln >= 1 then out[1] = lo[1] end
        return out
    end

    -- Exact Half-Plane Clipped Voronoi Cells (bounded by convex polygon or rect {x,y,w,h})
    function poly.clipped_voronoi(sites, bounds_poly)
        local nat = B.core()
        if nat and raw_type(nat.poly2d_clipped_voronoi) == "function" then
            local ok, res = pcall(nat.poly2d_clipped_voronoi, sites, bounds_poly)
            if ok and raw_type(res) == "table" then return res end
        end
        local smode, sn = detect_poly_mode(sites)
        if smode <= 0 or sn == 0 then return {} end
        local sx, sy = {}, {}
        local minx, miny, maxx, maxy = math_huge, math_huge, -math_huge, -math_huge
        for i = 1, sn do
            local x, y = read_point(sites, i, smode)
            sx[i], sy[i] = x, y
            if x < minx then minx = x end; if x > maxx then maxx = x end
            if y < miny then miny = y end; if y > maxy then maxy = y end
        end
        local base_ring
        if raw_type(bounds_poly) == "table" and bounds_poly.w ~= nil and bounds_poly.h ~= nil then
            local bx, by = safe_num(bounds_poly.x, 0.0), safe_num(bounds_poly.y, 0.0)
            local bw, bh = max_safe(safe_num(bounds_poly.w, 1.0), 1e-6), max_safe(safe_num(bounds_poly.h, 1.0), 1e-6)
            base_ring = { { bx, by }, { bx + bw, by }, { bx + bw, by + bh }, { bx, by + bh } }
        elseif raw_type(bounds_poly) == "table" and #bounds_poly >= 3 then
            base_ring = to_clean_ring(bounds_poly, true)
        else
            local pad = max_safe(maxx - minx, maxy - miny, 1.0) * 0.25
            base_ring = {
                { minx - pad, miny - pad }, { maxx + pad, miny - pad },
                { maxx + pad, maxy + pad }, { minx - pad, maxy + pad }
            }
        end
        local cells = {}
        for i = 1, sn do
            local cell = clone_ring(base_ring)
            local ix, iy = sx[i], sy[i]
            for j = 1, sn do
                if i ~= j and #cell >= 3 then
                    local dx, dy = sx[j] - ix, sy[j] - iy
                    local d2 = dx * dx + dy * dy
                    if d2 > 1e-18 then
                        local mx, my = 0.5 * (ix + sx[j]), 0.5 * (iy + sy[j])
                        -- Half-plane keeping points closer to i: left of directed line (mx,my) -> (mx-dy, my+dx)
                        cell = B.clip_polygon_halfplane(cell, mx, my, mx - dy, my + dx)
                    end
                end
            end
            cells[i] = cell
        end
        return cells
    end

    -- Straight-Skeleton Inset (delegates to native core; clean inward miter/bevel fallback)
    function poly.straight_skeleton_inset(pts, dist)
        local d = math_abs(safe_num(dist, 0.0))
        local nat = B.core()
        if nat and raw_type(nat.poly2d_straight_skeleton_inset) == "function" then
            local ok, res = pcall(nat.poly2d_straight_skeleton_inset, pts, d)
            if ok and raw_type(res) == "table" then return res end
        end
        local res = poly.offset(pts, -d, 4.0)
        if #res >= 3 then return { res } end
        return {}
    end

    -- Constrained Delaunay Triangulation with Holes (delegates to native core; Earcut fallback)
    function poly.cdt_triangulate(outer, holes, constraints)
        local nat = B.core()
        if nat and raw_type(nat.poly2d_cdt_triangulate) == "function" then
            local ok, res = pcall(nat.poly2d_cdt_triangulate, outer, holes, constraints)
            if ok and raw_type(res) == "table" then return res end
        end
        local omode, on = detect_poly_mode(outer)
        if omode <= 0 or on < 3 then return {} end
        local flat, fn = {}, 0
        for i = 1, on do
            local x, y = read_point(outer, i, omode)
            fn = fn + 2; flat[fn - 1] = x; flat[fn] = y
        end
        local hole_idx = nil
        if raw_type(holes) == "table" and #holes > 0 then
            hole_idx = {}
            for k = 1, #holes do
                local hm, hn = detect_poly_mode(holes[k])
                if hm > 0 and hn >= 3 then
                    hole_idx[#hole_idx + 1] = math_floor(fn * 0.5) + 1
                    for i = 1, hn do
                        local x, y = read_point(holes[k], i, hm)
                        fn = fn + 2; flat[fn - 1] = x; flat[fn] = y
                    end
                end
            end
        end
        return B.earcut(flat, hole_idx, 2)
    end

    -- Optimal 2D Polygon Morph Alignment (equal arc-length resample + cyclic L2 rotation alignment)
    function poly.morph_match(polyA, polyB, n_samples)
        local N = math_floor(clamp(safe_num(n_samples, 64), 3, 2048))
        local nat = B.core()
        local morph_fn = nat and (nat.shape_morph_match_2d or nat.poly2d_morph_match) or nil
        if raw_type(morph_fn) == "function" then
            local flatA = flatten_pts(to_clean_ring(polyA, true))
            local flatB = flatten_pts(to_clean_ring(polyB, true))
            if flatA and flatB and #flatA >= 4 and #flatB >= 4 then
                local ok, rA, rB = pcall(morph_fn, flatA, flatB, N)
                if ok and rA ~= nil then
                    local fa, fb
                    if raw_type(rA) == "userdata" then
                        fa, fb = rA.a, rA.b
                    elseif raw_type(rA) == "table" then
                        if raw_type(rB) == "table" then
                            fa, fb = rA, rB
                        elseif rA.a and rA.b then
                            fa, fb = rA.a, rA.b
                        end
                    end
                    if raw_type(fa) == "table" and raw_type(fb) == "table" then
                        local pa = (raw_type(fa[1]) == "table") and fa or unflatten_pts(fa)
                        local pb = (raw_type(fb[1]) == "table") and fb or unflatten_pts(fb)
                        if pa and pb and #pa == N and #pb == N then return pa, pb end
                    end
                end
            end
        end
        local function resample_ring(ring, count)
            local r = to_clean_ring(ring, true)
            local m = #r
            if m < 3 then return {} end
            local cum = { [0] = 0.0 }
            local tot = 0.0
            for i = 1, m do
                local nxt = (i < m) and (i + 1) or 1
                local dx, dy = r[nxt][1] - r[i][1], r[nxt][2] - r[i][2]
                tot = tot + math_sqrt(dx * dx + dy * dy)
                cum[i] = tot
            end
            if tot <= 1e-12 then return {} end
            local out = {}
            local seg = 1
            for k = 0, count - 1 do
                local s = (k / count) * tot
                while seg < m and cum[seg] < s do seg = seg + 1 end
                local s0, s1 = cum[seg - 1], cum[seg]
                local frac = (s1 > s0 + 1e-12) and ((s - s0) / (s1 - s0)) or 0.0
                local p0 = r[seg]
                local p1 = r[(seg < m) and (seg + 1) or 1]
                out[k + 1] = { p0[1] + (p1[1] - p0[1]) * frac, p0[2] + (p1[2] - p0[2]) * frac }
            end
            return out
        end
        local rA = resample_ring(polyA, N)
        local rB = resample_ring(polyB, N)
        if #rA ~= N or #rB ~= N then return rA, rB end
        local best_shift, best_cost = 0, math_huge
        for sh = 0, N - 1 do
            local cost = 0.0
            for i = 1, N do
                local j = ((i - 1 + sh) % N) + 1
                local dx, dy = rA[i][1] - rB[j][1], rA[i][2] - rB[j][2]
                cost = cost + dx * dx + dy * dy
            end
            if cost < best_cost then best_cost = cost; best_shift = sh end
        end
        local alignedB = {}
        for i = 1, N do
            local j = ((i - 1 + best_shift) % N) + 1
            alignedB[i] = rB[j]
        end
        return rA, alignedB
    end

    B.poly = poly
end

-- ============================================================================
-- 19. First-Class 2D Math: B.vec2, B.mat2d, B.mat3, B.aabb2, B.obb2, B.rect

do
    local rawget_fn = rawget
    local rawset_fn = rawset

    -- 19.1 B.vec2 (Supports both zero-GC scalar args AND table/object vec2)
    local vec2 = {}
    local vec2_mt = {}

    local function v2_new(x, y)
        return setmt({ safe_num(x, 0.0), safe_num(y, 0.0) }, vec2_mt)
    end
    vec2.new = v2_new

    local function v2_xy(v)
        local x = rawget_fn(v, 1)
        if x ~= nil then return x, rawget_fn(v, 2) or 0.0 end
        return v.x or 0.0, v.y or 0.0
    end

    local function v2_ret(x, y, out)
        if out ~= nil then
            rawset_fn(out, 1, x); rawset_fn(out, 2, y)
            return out
        end
        return v2_new(x, y)
    end

    function vec2.add(ax, ay, bx, by)
        if raw_type(ax) == "table" then
            local x1, y1 = v2_xy(ax)
            local x2, y2 = v2_xy(ay)
            return v2_ret(x1 + x2, y1 + y2, bx)
        end
        return ax + bx, ay + by
    end

    function vec2.sub(ax, ay, bx, by)
        if raw_type(ax) == "table" then
            local x1, y1 = v2_xy(ax)
            local x2, y2 = v2_xy(ay)
            return v2_ret(x1 - x2, y1 - y2, bx)
        end
        return ax - bx, ay - by
    end

    function vec2.mul(ax, ay, bx, by)
        if raw_type(ax) == "table" then
            local x1, y1 = v2_xy(ax)
            if raw_type(ay) == "table" then
                local x2, y2 = v2_xy(ay)
                return v2_ret(x1 * x2, y1 * y2, bx)
            end
            return v2_ret(x1 * ay, y1 * ay, bx)
        end
        if by == nil then return ax * bx, ay * bx end
        return ax * bx, ay * by
    end

    function vec2.scale(ax, ay, s)
        if raw_type(ax) == "table" then
            local x1, y1 = v2_xy(ax)
            return v2_ret(x1 * ay, y1 * ay, s)
        end
        return ax * s, ay * s
    end

    function vec2.div(ax, ay, bx, by)
        if raw_type(ax) == "table" then
            local x1, y1 = v2_xy(ax)
            if raw_type(ay) == "table" then
                local x2, y2 = v2_xy(ay)
                return v2_ret(fast_div(x1, x2, 0.0), fast_div(y1, y2, 0.0), bx)
            end
            local inv = fast_div(1.0, ay, 0.0)
            return v2_ret(x1 * inv, y1 * inv, bx)
        end
        if by == nil then
            local inv = fast_div(1.0, bx, 0.0)
            return ax * inv, ay * inv
        end
        return fast_div(ax, bx, 0.0), fast_div(ay, by, 0.0)
    end

    function vec2.dot(ax, ay, bx, by)
        if raw_type(ax) == "table" then
            local x1, y1 = v2_xy(ax); local x2, y2 = v2_xy(ay)
            return x1 * x2 + y1 * y2
        end
        return ax * bx + ay * by
    end

    function vec2.cross(ax, ay, bx, by)
        if raw_type(ax) == "table" then
            local x1, y1 = v2_xy(ax); local x2, y2 = v2_xy(ay)
            return x1 * y2 - y1 * x2
        end
        return ax * by - ay * bx
    end

    function vec2.len2(ax, ay)
        if raw_type(ax) == "table" then
            local x1, y1 = v2_xy(ax); return x1 * x1 + y1 * y1
        end
        return ax * ax + ay * ay
    end

    function vec2.len(ax, ay)
        local l2
        if raw_type(ax) == "table" then
            local x1, y1 = v2_xy(ax); l2 = x1 * x1 + y1 * y1
        else
            l2 = ax * ax + ay * ay
        end
        return (l2 > 0.0) and math_sqrt(l2) or 0.0
    end

    function vec2.norm(ax, ay)
        if raw_type(ax) == "table" then
            local x1, y1 = v2_xy(ax)
            local l2 = x1 * x1 + y1 * y1
            if not (l2 > 1e-30) then return v2_ret(0.0, 0.0, ay) end
            local inv = 1.0 / math_sqrt(l2)
            return v2_ret(x1 * inv, y1 * inv, ay)
        end
        local l2 = ax * ax + ay * ay
        if not (l2 > 1e-30) then return 0.0, 0.0 end
        local inv = 1.0 / math_sqrt(l2)
        return ax * inv, ay * inv
    end

    function vec2.perp(ax, ay)
        if raw_type(ax) == "table" then
            local x1, y1 = v2_xy(ax); return v2_ret(-y1, x1, ay)
        end
        return -ay, ax
    end

    function vec2.rot(ax, ay, rad)
        if raw_type(ax) == "table" then
            local x1, y1 = v2_xy(ax)
            local c, s = math_cos(ay), math_sin(ay)
            return v2_ret(x1 * c - y1 * s, x1 * s + y1 * c, rad)
        end
        local c, s = math_cos(rad), math_sin(rad)
        return ax * c - ay * s, ax * s + ay * c
    end

    function vec2.angle(ax, ay)
        if raw_type(ax) == "table" then
            local x1, y1 = v2_xy(ax); return math_atan2(y1, x1)
        end
        return math_atan2(ay, ax)
    end

    function vec2.angle_between(ax, ay, bx, by)
        if raw_type(ax) == "table" then
            local x1, y1 = v2_xy(ax); local x2, y2 = v2_xy(ay)
            return math_atan2(x1 * y2 - y1 * x2, x1 * x2 + y1 * y2)
        end
        return math_atan2(ax * by - ay * bx, ax * bx + ay * by)
    end

    function vec2.lerp(ax, ay, bx, by, t)
        if raw_type(ax) == "table" then
            local x1, y1 = v2_xy(ax); local x2, y2 = v2_xy(ay)
            local tt = safe_num(bx, 0.0)
            return v2_ret(x1 + (x2 - x1) * tt, y1 + (y2 - y1) * tt, by)
        end
        return ax + (bx - ax) * t, ay + (by - ay) * t
    end

    function vec2.slerp(ax, ay, bx, by, t)
        local is_tbl = (raw_type(ax) == "table")
        local x1, y1, x2, y2, tt, out
        if is_tbl then
            x1, y1 = v2_xy(ax); x2, y2 = v2_xy(ay); tt = safe_num(bx, 0.0); out = by
        else
            x1, y1, x2, y2, tt = ax, ay, bx, by, t
        end
        local l1 = math_sqrt(x1 * x1 + y1 * y1)
        local l2 = math_sqrt(x2 * x2 + y2 * y2)
        local rx, ry
        if l1 <= 1e-15 or l2 <= 1e-15 then
            rx, ry = x1 + (x2 - x1) * tt, y1 + (y2 - y1) * tt
        else
            local ux1, uy1 = x1 / l1, y1 / l1
            local ux2, uy2 = x2 / l2, y2 / l2
            local theta = math_atan2(ux1 * uy2 - uy1 * ux2, ux1 * ux2 + uy1 * uy2) * tt
            local c, s = math_cos(theta), math_sin(theta)
            local lr = l1 + (l2 - l1) * tt
            rx, ry = (ux1 * c - uy1 * s) * lr, (ux1 * s + uy1 * c) * lr
        end
        if is_tbl then return v2_ret(rx, ry, out) end
        return rx, ry
    end

    function vec2.clamp_len(ax, ay, max_len)
        if raw_type(ax) == "table" then
            local x1, y1 = v2_xy(ax)
            local ml = max_safe(safe_num(ay, 0.0), 0.0)
            local l2 = x1 * x1 + y1 * y1
            if l2 > ml * ml and l2 > 1e-30 then
                local sc = ml / math_sqrt(l2)
                return v2_ret(x1 * sc, y1 * sc, max_len)
            end
            return v2_ret(x1, y1, max_len)
        end
        local ml = max_safe(max_len, 0.0)
        local l2 = ax * ax + ay * ay
        if l2 > ml * ml and l2 > 1e-30 then
            local sc = ml / math_sqrt(l2)
            return ax * sc, ay * sc
        end
        return ax, ay
    end

    function vec2.reflect(ix, iy, nx, ny)
        if raw_type(ix) == "table" then
            local x1, y1 = v2_xy(ix); local x2, y2 = v2_xy(iy)
            local d2 = 2.0 * (x1 * x2 + y1 * y2)
            return v2_ret(x1 - d2 * x2, y1 - d2 * y2, nx)
        end
        local d2 = 2.0 * (ix * nx + iy * ny)
        return ix - d2 * nx, iy - d2 * ny
    end

    function vec2.project(ax, ay, bx, by)
        if raw_type(ax) == "table" then
            local x1, y1 = v2_xy(ax); local x2, y2 = v2_xy(ay)
            local d2 = x2 * x2 + y2 * y2
            if not (d2 > 1e-30) then return v2_ret(0.0, 0.0, bx) end
            local sc = (x1 * x2 + y1 * y2) / d2
            return v2_ret(x2 * sc, y2 * sc, bx)
        end
        local d2 = bx * bx + by * by
        if not (d2 > 1e-30) then return 0.0, 0.0 end
        local sc = (ax * bx + ay * by) / d2
        return bx * sc, by * sc
    end

    function vec2.dist2(ax, ay, bx, by)
        if raw_type(ax) == "table" then
            local x1, y1 = v2_xy(ax); local x2, y2 = v2_xy(ay)
            local dx, dy = x2 - x1, y2 - y1
            return dx * dx + dy * dy
        end
        local dx, dy = bx - ax, by - ay
        return dx * dx + dy * dy
    end

    function vec2.dist(ax, ay, bx, by)
        local d2 = vec2.dist2(ax, ay, bx, by)
        return (d2 > 0.0) and math_sqrt(d2) or 0.0
    end

    function vec2.min(ax, ay, bx, by)
        if raw_type(ax) == "table" then
            local x1, y1 = v2_xy(ax); local x2, y2 = v2_xy(ay)
            return v2_ret(min_safe(x1, x2), min_safe(y1, y2), bx)
        end
        return min_safe(ax, bx), min_safe(ay, by)
    end

    function vec2.max(ax, ay, bx, by)
        if raw_type(ax) == "table" then
            local x1, y1 = v2_xy(ax); local x2, y2 = v2_xy(ay)
            return v2_ret(max_safe(x1, x2), max_safe(y1, y2), bx)
        end
        return max_safe(ax, bx), max_safe(ay, by)
    end

    function vec2.abs(ax, ay)
        if raw_type(ax) == "table" then
            local x1, y1 = v2_xy(ax); return v2_ret(math_abs(x1), math_abs(y1), ay)
        end
        return math_abs(ax), math_abs(ay)
    end

    function vec2.floor(ax, ay)
        if raw_type(ax) == "table" then
            local x1, y1 = v2_xy(ax); return v2_ret(math_floor(x1), math_floor(y1), ay)
        end
        return math_floor(ax), math_floor(ay)
    end

    vec2_mt.__index = function(t, k)
        if k == "x" then return rawget_fn(t, 1) end
        if k == "y" then return rawget_fn(t, 2) end
        return vec2[k]
    end
    vec2_mt.__newindex = function(t, k, v)
        if k == "x" then rawset_fn(t, 1, v); return end
        if k == "y" then rawset_fn(t, 2, v); return end
        rawset_fn(t, k, v)
    end
    vec2_mt.__add = function(a, b) return vec2.add(a, b) end
    vec2_mt.__sub = function(a, b) return vec2.sub(a, b) end
    vec2_mt.__mul = function(a, b)
        if raw_type(a) == "number" then return vec2.scale(b, a) end
        return vec2.mul(a, b)
    end
    vec2_mt.__div = function(a, b) return vec2.div(a, b) end
    vec2_mt.__unm = function(a) local x1, y1 = v2_xy(a); return v2_new(-x1, -y1) end
    vec2_mt.__eq  = function(a, b) local x1, y1 = v2_xy(a); local x2, y2 = v2_xy(b); return x1 == x2 and y1 == y2 end
    vec2_mt.__tostring = function(a) local x1, y1 = v2_xy(a); return str_format("vec2(%.6g, %.6g)", x1, y1) end

    B.vec2 = vec2
end

do
    -- 19.2 B.mat2d (2x3 Affine Matrix {a,b,c,d,tx,ty} & Zero-GC Transform Stack)
    local mat2d = {}

    local function m2_set(o, a, b, c, d, tx, ty)
        if o ~= nil then
            o.a, o.b, o.c, o.d, o.tx, o.ty = a, b, c, d, tx, ty
            return o
        end
        return { a = a, b = b, c = c, d = d, tx = tx, ty = ty }
    end

    function mat2d.identity(out)
        return m2_set(out, 1.0, 0.0, 0.0, 1.0, 0.0, 0.0)
    end

    function mat2d.translate(tx, ty, out)
        return m2_set(out, 1.0, 0.0, 0.0, 1.0, safe_num(tx, 0.0), safe_num(ty, 0.0))
    end

    function mat2d.rotate(rad, out)
        local r = safe_num(rad, 0.0)
        local c, s = math_cos(r), math_sin(r)
        return m2_set(out, c, s, -s, c, 0.0, 0.0)
    end

    function mat2d.scale(sx, sy, out)
        local x = safe_num(sx, 1.0)
        local y = (sy ~= nil) and safe_num(sy, x) or x
        return m2_set(out, x, 0.0, 0.0, y, 0.0, 0.0)
    end

    function mat2d.skew(kx, ky, out)
        local tx = math_tan(clamp(safe_num(kx, 0.0), -1.55, 1.55))
        local ty = math_tan(clamp(safe_num(ky, 0.0), -1.55, 1.55))
        return m2_set(out, 1.0, ty, tx, 1.0, 0.0, 0.0)
    end

    function mat2d.mul(m1, m2, out)
        local a1, b1, c1, d1, tx1, ty1 = m1.a, m1.b, m1.c, m1.d, m1.tx, m1.ty
        local a2, b2, c2, d2, tx2, ty2 = m2.a, m2.b, m2.c, m2.d, m2.tx, m2.ty
        return m2_set(out,
            a1 * a2 + c1 * b2,
            b1 * a2 + d1 * b2,
            a1 * c2 + c1 * d2,
            b1 * c2 + d1 * d2,
            a1 * tx2 + c1 * ty2 + tx1,
            b1 * tx2 + d1 * ty2 + ty1)
    end

    function mat2d.det(m)
        return m.a * m.d - m.b * m.c
    end

    function mat2d.invert(m, out)
        local a, b, c, d, tx, ty = m.a, m.b, m.c, m.d, m.tx, m.ty
        local det = a * d - b * c
        if math_abs(det) < 1e-18 then return nil end
        local inv = 1.0 / det
        local ia, ib, ic, id = d * inv, -b * inv, -c * inv, a * inv
        return m2_set(out, ia, ib, ic, id, -(ia * tx + ic * ty), -(ib * tx + id * ty))
    end

    function mat2d.transform_pt(m, x, y)
        return m.a * x + m.c * y + m.tx, m.b * x + m.d * y + m.ty
    end

    function mat2d.transform_vec(m, x, y)
        return m.a * x + m.c * y, m.b * x + m.d * y
    end

    function mat2d.transform_poly(m, pts, out)
        local res = out or {}
        if raw_type(pts) ~= "table" or #pts == 0 then
            for i = #res, 1, -1 do res[i] = nil end
            return res
        end
        local a, b, c, d, tx, ty = m.a, m.b, m.c, m.d, m.tx, m.ty
        if raw_type(pts[1]) == "table" then
            local n = #pts
            for i = 1, n do
                local p = pts[i]
                local x, y = p[1] or p.x or 0.0, p[2] or p.y or 0.0
                local nx, ny = a * x + c * y + tx, b * x + d * y + ty
                if raw_type(res[i]) == "table" then res[i][1] = nx; res[i][2] = ny else res[i] = { nx, ny } end
            end
            for i = n + 1, #res do res[i] = nil end
        else
            local n = math_floor(#pts * 0.5)
            for i = 1, n do
                local x, y = pts[2 * i - 1], pts[2 * i]
                res[2 * i - 1] = a * x + c * y + tx
                res[2 * i]     = b * x + d * y + ty
            end
            for i = 2 * n + 1, #res do res[i] = nil end
        end
        return res
    end

    -- Exact QR decomposition into {tx, ty, rot, sx, sy, skew} matching compose()
    function mat2d.decompose(m)
        local a, b, c, d = m.a, m.b, m.c, m.d
        local sx = math_sqrt(a * a + b * b)
        local rot, sy, skew
        if sx > 1e-12 then
            rot = math_atan2(b, a)
            local r1x, r1y = a / sx, b / sx
            local r2x, r2y = -r1y, r1x
            sy = r2x * c + r2y * d
            local sh = r1x * c + r1y * d
            skew = (math_abs(sy) > 1e-12) and (sh / sy) or 0.0
        else
            sy = math_sqrt(c * c + d * d)
            rot = (sy > 1e-12) and math_atan2(-c, d) or 0.0
            skew = 0.0
        end
        return { tx = m.tx, ty = m.ty, rot = rot, sx = sx, sy = sy, skew = skew }
    end

    -- Compose M = T(tx,ty) * R(rot) * SkewX(skew) * S(sx,sy)
    function mat2d.compose(tx, ty, rot, sx, sy, skew, out)
        if raw_type(tx) == "table" then
            local t = tx
            out = ty
            tx, ty, rot, sx, sy, skew = t.tx, t.ty, t.rot, t.sx, t.sy, t.skew
        end
        local x = safe_num(tx, 0.0)
        local y = safe_num(ty, 0.0)
        local r = safe_num(rot, 0.0)
        local scx = (sx ~= nil) and safe_num(sx, 1.0) or 1.0
        local scy = (sy ~= nil) and safe_num(sy, scx) or scx
        local sk = safe_num(skew, 0.0)
        local cr, sr = math_cos(r), math_sin(r)
        local ksy = sk * scy
        return m2_set(out,
            cr * scx,
            sr * scx,
            cr * ksy - sr * scy,
            sr * ksy + cr * scy,
            x, y)
    end

    local Stack = {}
    Stack.__index = Stack

    function mat2d.stack()
        local slots = { { a = 1.0, b = 0.0, c = 0.0, d = 1.0, tx = 0.0, ty = 0.0 } }
        return setmt({ _slots = slots, _top = 1 }, Stack)
    end

    function Stack:depth() return self._top end
    function Stack:current() return self._slots[self._top] end
    function Stack:reset()
        self._top = 1
        m2_set(self._slots[1], 1.0, 0.0, 0.0, 1.0, 0.0, 0.0)
        return self
    end
    function Stack:push()
        local top = self._top
        local cur = self._slots[top]
        local nxt = self._slots[top + 1]
        if nxt then
            m2_set(nxt, cur.a, cur.b, cur.c, cur.d, cur.tx, cur.ty)
        else
            self._slots[top + 1] = { a = cur.a, b = cur.b, c = cur.c, d = cur.d, tx = cur.tx, ty = cur.ty }
        end
        self._top = top + 1
        return self
    end
    function Stack:pop()
        if self._top > 1 then self._top = self._top - 1 end
        return self
    end
    function Stack:concat(m)
        local cur = self._slots[self._top]
        mat2d.mul(cur, m, cur)
        return self
    end
    function Stack:translate(tx, ty)
        local cur = self._slots[self._top]
        local x, y = safe_num(tx, 0.0), safe_num(ty, 0.0)
        cur.tx = cur.a * x + cur.c * y + cur.tx
        cur.ty = cur.b * x + cur.d * y + cur.ty
        return self
    end
    function Stack:rotate(rad)
        local cur = self._slots[self._top]
        local c, s = math_cos(safe_num(rad, 0.0)), math_sin(safe_num(rad, 0.0))
        local a, b, cc, d = cur.a, cur.b, cur.c, cur.d
        cur.a = a * c + cc * s
        cur.b = b * c + d * s
        cur.c = -a * s + cc * c
        cur.d = -b * s + d * c
        return self
    end
    function Stack:scale(sx, sy)
        local cur = self._slots[self._top]
        local x = safe_num(sx, 1.0)
        local y = (sy ~= nil) and safe_num(sy, x) or x
        cur.a = cur.a * x; cur.b = cur.b * x
        cur.c = cur.c * y; cur.d = cur.d * y
        return self
    end
    function Stack:skew(kx, ky)
        local cur = self._slots[self._top]
        local tx = math_tan(clamp(safe_num(kx, 0.0), -1.55, 1.55))
        local ty = math_tan(clamp(safe_num(ky, 0.0), -1.55, 1.55))
        local a, b, c, d = cur.a, cur.b, cur.c, cur.d
        cur.a = a + c * ty; cur.b = b + d * ty
        cur.c = a * tx + c; cur.d = b * tx + d
        return self
    end
    function Stack:transform_pt(x, y)
        local cur = self._slots[self._top]
        return cur.a * x + cur.c * y + cur.tx, cur.b * x + cur.d * y + cur.ty
    end
    function Stack:transform_vec(x, y)
        local cur = self._slots[self._top]
        return cur.a * x + cur.c * y, cur.b * x + cur.d * y
    end

    B.mat2d = mat2d

    -- 19.3 B.mat3 (Public 3x3 Homography Matrix API)
    local mat3 = {}

    function mat3.identity(out)
        local o = out or {}
        o[1], o[2], o[3] = 1.0, 0.0, 0.0
        o[4], o[5], o[6] = 0.0, 1.0, 0.0
        o[7], o[8], o[9] = 0.0, 0.0, 1.0
        return o
    end

    function mat3.mul(A, B_, out)
        local a1,a2,a3, a4,a5,a6, a7,a8,a9 = A[1],A[2],A[3], A[4],A[5],A[6], A[7],A[8],A[9]
        local b1,b2,b3, b4,b5,b6, b7,b8,b9 = B_[1],B_[2],B_[3], B_[4],B_[5],B_[6], B_[7],B_[8],B_[9]
        local o = out or {}
        o[1] = a1*b1 + a2*b4 + a3*b7; o[2] = a1*b2 + a2*b5 + a3*b8; o[3] = a1*b3 + a2*b6 + a3*b9
        o[4] = a4*b1 + a5*b4 + a6*b7; o[5] = a4*b2 + a5*b5 + a6*b8; o[6] = a4*b3 + a5*b6 + a6*b9
        o[7] = a7*b1 + a8*b4 + a9*b7; o[8] = a7*b2 + a8*b5 + a9*b8; o[9] = a7*b3 + a8*b6 + a9*b9
        return o
    end

    function mat3.det(H)
        local a,b,c, d,e,f, g,h,i = H[1],H[2],H[3], H[4],H[5],H[6], H[7],H[8],H[9]
        return a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g)
    end

    function mat3.invert(H, out)
        local a,b,c, d,e,f, g,h,i = H[1],H[2],H[3], H[4],H[5],H[6], H[7],H[8],H[9]
        local c11,c12,c13 = e*i - f*h, -(d*i - f*g), d*h - e*g
        local c21,c22,c23 = -(b*i - c*h), a*i - c*g, -(a*h - b*g)
        local c31,c32,c33 = b*f - c*e, -(a*f - c*d), a*e - b*d
        local det = a * c11 + b * c12 + c * c13
        if math_abs(det) < 1e-18 then return nil end
        local inv = 1.0 / det
        local o = out or {}
        o[1], o[2], o[3] = c11 * inv, c21 * inv, c31 * inv
        o[4], o[5], o[6] = c12 * inv, c22 * inv, c32 * inv
        o[7], o[8], o[9] = c13 * inv, c23 * inv, c33 * inv
        return o
    end

    function mat3.from_mat2d(m, out)
        local o = out or {}
        o[1], o[2], o[3] = m.a, m.c, m.tx
        o[4], o[5], o[6] = m.b, m.d, m.ty
        o[7], o[8], o[9] = 0.0, 0.0, 1.0
        return o
    end

    local function read_quad4(q)
        if raw_type(q[1]) == "table" then
            return q[1][1] or q[1].x, q[1][2] or q[1].y,
                   q[2][1] or q[2].x, q[2][2] or q[2].y,
                   q[3][1] or q[3].x, q[3][2] or q[3].y,
                   q[4][1] or q[4].x, q[4][2] or q[4].y
        end
        return q[1], q[2], q[3], q[4], q[5], q[6], q[7], q[8]
    end

    function mat3.from_quad(src, dst, ...)
        if raw_type(src) == "number" then
            return B.solve_homography_dlt(src, dst, ...)
        end
        if raw_type(src) ~= "table" then return nil, nil end
        if dst == nil then
            local d1x,d1y,d2x,d2y,d3x,d3y,d4x,d4y = read_quad4(src)
            return B.solve_homography_dlt(0,0, 1,0, 1,1, 0,1, d1x,d1y,d2x,d2y,d3x,d3y,d4x,d4y)
        end
        local s1x,s1y,s2x,s2y,s3x,s3y,s4x,s4y = read_quad4(src)
        local d1x,d1y,d2x,d2y,d3x,d3y,d4x,d4y = read_quad4(dst)
        return B.solve_homography_dlt(s1x,s1y,s2x,s2y,s3x,s3y,s4x,s4y, d1x,d1y,d2x,d2y,d3x,d3y,d4x,d4y)
    end
    mat3.dlt = mat3.from_quad

    function mat3.apply_pt(H, x, y)
        return B.homography_apply(H, x, y)
    end

    B.mat3 = mat3
end

do
    -- 19.4 B.aabb2, B.obb2, B.rect
    local aabb2 = {}
    local obb2  = {}
    local rect  = {}

    local function bb_new(minx, miny, maxx, maxy, out)
        local x0, x1 = safe_num(minx, 0.0), safe_num(maxx, 0.0)
        local y0, y1 = safe_num(miny, 0.0), safe_num(maxy, 0.0)
        if x0 > x1 then x0, x1 = x1, x0 end
        if y0 > y1 then y0, y1 = y1, y0 end
        if out then out.minx, out.miny, out.maxx, out.maxy = x0, y0, x1, y1; return out end
        return { minx = x0, miny = y0, maxx = x1, maxy = y1 }
    end
    aabb2.new = bb_new

    function aabb2.from_pts(pts, out)
        if raw_type(pts) ~= "table" or #pts == 0 then return bb_new(0.0, 0.0, 0.0, 0.0, out) end
        local minx, miny, maxx, maxy = math_huge, math_huge, -math_huge, -math_huge
        if raw_type(pts[1]) == "table" then
            for i = 1, #pts do
                local p = pts[i]
                local x, y = safe_num(p[1] or p.x, 0.0), safe_num(p[2] or p.y, 0.0)
                if x < minx then minx = x end; if x > maxx then maxx = x end
                if y < miny then miny = y end; if y > maxy then maxy = y end
            end
        else
            local n = math_floor(#pts * 0.5)
            for i = 1, n do
                local x, y = safe_num(pts[2 * i - 1], 0.0), safe_num(pts[2 * i], 0.0)
                if x < minx then minx = x end; if x > maxx then maxx = x end
                if y < miny then miny = y end; if y > maxy then maxy = y end
            end
        end
        if minx > maxx then return bb_new(0.0, 0.0, 0.0, 0.0, out) end
        return bb_new(minx, miny, maxx, maxy, out)
    end

    function aabb2.union(a, b, out)
        return bb_new(min_safe(a.minx, b.minx), min_safe(a.miny, b.miny),
                      max_safe(a.maxx, b.maxx), max_safe(a.maxy, b.maxy), out)
    end

    function aabb2.overlaps(a, b)
        return a.minx <= b.maxx and a.maxx >= b.minx and a.miny <= b.maxy and a.maxy >= b.miny
    end

    function aabb2.intersect(a, b, out)
        local x0 = max_safe(a.minx, b.minx)
        local y0 = max_safe(a.miny, b.miny)
        local x1 = min_safe(a.maxx, b.maxx)
        local y1 = min_safe(a.maxy, b.maxy)
        if x0 > x1 or y0 > y1 then return nil end
        return bb_new(x0, y0, x1, y1, out)
    end

    function aabb2.contains_pt(a, x, y)
        return x >= a.minx and x <= a.maxx and y >= a.miny and y <= a.maxy
    end

    function aabb2.pad(a, px, py, out)
        local dx = safe_num(px, 0.0)
        local dy = (py ~= nil) and safe_num(py, dx) or dx
        return bb_new(a.minx - dx, a.miny - dy, a.maxx + dx, a.maxy + dy, out)
    end

    function aabb2.expand(a, x, y, out)
        if raw_type(x) == "table" then
            if x.minx ~= nil then return aabb2.union(a, x, y) end
            local px, py = x[1] or x.x or 0.0, x[2] or x.y or 0.0
            return bb_new(min_safe(a.minx, px), min_safe(a.miny, py),
                          max_safe(a.maxx, px), max_safe(a.maxy, py), y)
        end
        if y == nil then
            return aabb2.pad(a, x, x)
        end
        return bb_new(min_safe(a.minx, x), min_safe(a.miny, y),
                      max_safe(a.maxx, x), max_safe(a.maxy, y), out)
    end

    function aabb2.center(a)
        return 0.5 * (a.minx + a.maxx), 0.5 * (a.miny + a.maxy)
    end

    function aabb2.size(a)
        return a.maxx - a.minx, a.maxy - a.miny
    end

    -- Exact 4-axis Separating Axis Theorem (SAT) for Oriented Bounding Boxes
    function obb2.new(cx, cy, hx, hy, angle)
        return {
            cx = safe_num(cx, 0.0), cy = safe_num(cy, 0.0),
            hx = max_safe(safe_num(hx, 0.0), 0.0), hy = max_safe(safe_num(hy, 0.0), 0.0),
            angle = safe_num(angle, 0.0),
        }
    end

    function obb2.corners(o)
        local c, s = math_cos(o.angle), math_sin(o.angle)
        local ux, uy = c * o.hx, s * o.hx
        local vx, vy = -s * o.hy, c * o.hy
        local cx, cy = o.cx, o.cy
        return {
            { cx - ux - vx, cy - uy - vy },
            { cx + ux - vx, cy + uy - vy },
            { cx + ux + vx, cy + uy + vy },
            { cx - ux + vx, cy - uy + vy },
        }
    end

    function obb2.aabb(o, out)
        local c, s = math_abs(math_cos(o.angle)), math_abs(math_sin(o.angle))
        local ex = c * o.hx + s * o.hy
        local ey = s * o.hx + c * o.hy
        return bb_new(o.cx - ex, o.cy - ey, o.cx + ex, o.cy + ey, out)
    end

    function obb2.contains_pt(o, x, y)
        local dx, dy = x - o.cx, y - o.cy
        local c, s = math_cos(o.angle), math_sin(o.angle)
        local lx = dx * c + dy * s
        local ly = -dx * s + dy * c
        return math_abs(lx) <= o.hx and math_abs(ly) <= o.hy
    end

    function obb2.sat_overlap(a, b)
        local ca, sa = math_cos(a.angle), math_sin(a.angle)
        local cb, sb = math_cos(b.angle), math_sin(b.angle)
        local uax, uay, vax, vay = ca, sa, -sa, ca
        local ubx, uby, vbx, vby = cb, sb, -sb, cb
        local dx, dy = b.cx - a.cx, b.cy - a.cy
        local ahx, ahy, bhx, bhy = a.hx, a.hy, b.hx, b.hy
        local min_pen, mtv_x, mtv_y = math_huge, 0.0, 0.0

        for axis = 1, 4 do
            local lx, ly
            if axis == 1 then lx, ly = uax, uay
            elseif axis == 2 then lx, ly = vax, vay
            elseif axis == 3 then lx, ly = ubx, uby
            else lx, ly = vbx, vby end
            local proj = dx * lx + dy * ly
            local ra = ahx * math_abs(uax * lx + uay * ly) + ahy * math_abs(vax * lx + vay * ly)
            local rb = bhx * math_abs(ubx * lx + uby * ly) + bhy * math_abs(vbx * lx + vby * ly)
            local pen = (ra + rb) - math_abs(proj)
            if pen < 0.0 then return false, 0.0, 0.0, 0.0 end
            if pen < min_pen then
                min_pen = pen
                local sgn = (proj < 0.0) and -1.0 or 1.0
                mtv_x, mtv_y = lx * sgn * pen, ly * sgn * pen
            end
        end
        return true, mtv_x, mtv_y, min_pen
    end

    -- B.rect ({x, y, w, h} motion graphics & layout rectangle)
    local function rect_new(x, y, w, h, out)
        local rx, ry = safe_num(x, 0.0), safe_num(y, 0.0)
        local rw, rh = max_safe(safe_num(w, 0.0), 0.0), max_safe(safe_num(h, 0.0), 0.0)
        if out then out.x, out.y, out.w, out.h = rx, ry, rw, rh; return out end
        return { x = rx, y = ry, w = rw, h = rh }
    end
    rect.new = rect_new

    function rect.from_pts(pts, out)
        local bb = aabb2.from_pts(pts)
        return rect_new(bb.minx, bb.miny, bb.maxx - bb.minx, bb.maxy - bb.miny, out)
    end
    function rect.from_aabb(bb, out)
        return rect_new(bb.minx, bb.miny, bb.maxx - bb.minx, bb.maxy - bb.miny, out)
    end
    function rect.to_aabb(r, out)
        return bb_new(r.x, r.y, r.x + r.w, r.y + r.h, out)
    end
    function rect.union(a, b, out)
        local x0 = min_safe(a.x, b.x)
        local y0 = min_safe(a.y, b.y)
        local x1 = max_safe(a.x + a.w, b.x + b.w)
        local y1 = max_safe(a.y + a.h, b.y + b.h)
        return rect_new(x0, y0, x1 - x0, y1 - y0, out)
    end
    function rect.overlaps(a, b)
        return a.x <= b.x + b.w and a.x + a.w >= b.x and a.y <= b.y + b.h and a.y + a.h >= b.y
    end
    function rect.intersect(a, b, out)
        local x0 = max_safe(a.x, b.x)
        local y0 = max_safe(a.y, b.y)
        local x1 = min_safe(a.x + a.w, b.x + b.w)
        local y1 = min_safe(a.y + a.h, b.y + b.h)
        if x0 > x1 or y0 > y1 then return nil end
        return rect_new(x0, y0, x1 - x0, y1 - y0, out)
    end
    function rect.contains_pt(r, x, y)
        return x >= r.x and x <= r.x + r.w and y >= r.y and y <= r.y + r.h
    end
    function rect.pad(r, px, py, pr, pb, out)
        local l = safe_num(px, 0.0)
        local t = (py ~= nil) and safe_num(py, l) or l
        local ri = (pr ~= nil) and safe_num(pr, l) or l
        local bo = (pb ~= nil) and safe_num(pb, t) or t
        return rect_new(r.x - l, r.y - t, max_safe(0.0, r.w + l + ri), max_safe(0.0, r.h + t + bo), out)
    end
    function rect.inset(r, px, py, pr, pb, out)
        local l = safe_num(px, 0.0)
        local t = (py ~= nil) and safe_num(py, l) or l
        local ri = (pr ~= nil) and safe_num(pr, l) or l
        local bo = (pb ~= nil) and safe_num(pb, t) or t
        return rect_new(r.x + l, r.y + t, max_safe(0.0, r.w - l - ri), max_safe(0.0, r.h - t - bo), out)
    end
    function rect.expand(r, x, y, out)
        if y == nil then return rect.pad(r, x, x) end
        local x0 = min_safe(r.x, x); local y0 = min_safe(r.y, y)
        local x1 = max_safe(r.x + r.w, x); local y1 = max_safe(r.y + r.h, y)
        return rect_new(x0, y0, x1 - x0, y1 - y0, out)
    end
    function rect.center(r) return r.x + r.w * 0.5, r.y + r.h * 0.5 end
    function rect.size(r) return r.w, r.h end
    function rect.anchor(r, ax, ay) return r.x + r.w * safe_num(ax, 0.5), r.y + r.h * safe_num(ay, 0.5) end

    function rect.fit_aspect(container, src_w, src_h, mode)
        local cx = safe_num(container.x or container.minx, 0.0)
        local cy = safe_num(container.y or container.miny, 0.0)
        local cw = (container.w ~= nil) and safe_num(container.w, 0.0) or max_safe(0.0, safe_num(container.maxx, 0.0) - cx)
        local ch = (container.h ~= nil) and safe_num(container.h, 0.0) or max_safe(0.0, safe_num(container.maxy, 0.0) - cy)
        local sw, sh = max_safe(safe_num(src_w, 1.0), 1e-9), max_safe(safe_num(src_h, 1.0), 1e-9)
        if mode == "fill" then return rect_new(cx, cy, cw, ch) end
        local sx, sy = cw / sw, ch / sh
        local sc = (mode == "cover") and max_safe(sx, sy) or min_safe(sx, sy)
        local nw, nh = sw * sc, sh * sc
        return rect_new(cx + (cw - nw) * 0.5, cy + (ch - nh) * 0.5, nw, nh)
    end
    aabb2.fit_aspect = rect.fit_aspect

    B.aabb2 = aabb2
    B.obb2  = obb2
    B.rect  = rect
end

-- ============================================================================
-- 20. Complete 2D Quadratic & Cubic Bezier Toolkit + John Hobby Spline

do
    local bezier2 = {}
    local GL5_X = { -0.9061798459386640, -0.5384693101056831, 0.0, 0.5384693101056831, 0.9061798459386640 }
    local GL5_W = {  0.2369268850561891,  0.4786286704993665, 0.5688888888888889, 0.4786286704993665, 0.2369268850561891 }

    function bezier2.q_to_cubic(x0, y0, x1, y1, x2, y2)
        return x0, y0,
               x0 + (2.0 / 3.0) * (x1 - x0), y0 + (2.0 / 3.0) * (y1 - y0),
               x2 + (2.0 / 3.0) * (x1 - x2), y2 + (2.0 / 3.0) * (y1 - y2),
               x2, y2
    end

    local function eval2(t, x0, y0, x1, y1, x2, y2, x3, y3)
        local om = 1.0 - t
        if y3 == nil then
            local a, b, c = om * om, 2.0 * om * t, t * t
            return a * x0 + b * x1 + c * x2, a * y0 + b * y1 + c * y2
        end
        local om2, t2 = om * om, t * t
        local a, b, c, d = om2 * om, 3.0 * om2 * t, 3.0 * om * t2, t2 * t
        return a * x0 + b * x1 + c * x2 + d * x3, a * y0 + b * y1 + c * y2 + d * y3
    end
    bezier2.eval = eval2

    local function deriv2_1(t, x0, y0, x1, y1, x2, y2, x3, y3)
        local om = 1.0 - t
        if y3 == nil then
            return 2.0 * (om * (x1 - x0) + t * (x2 - x1)),
                   2.0 * (om * (y1 - y0) + t * (y2 - y1))
        end
        local k0, k1, k2 = 3.0 * om * om, 6.0 * om * t, 3.0 * t * t
        return k0 * (x1 - x0) + k1 * (x2 - x1) + k2 * (x3 - x2),
               k0 * (y1 - y0) + k1 * (y2 - y1) + k2 * (y3 - y2)
    end
    bezier2.deriv = deriv2_1

    local function deriv2_2(t, x0, y0, x1, y1, x2, y2, x3, y3)
        if y3 == nil then
            return 2.0 * (x0 - 2.0 * x1 + x2), 2.0 * (y0 - 2.0 * y1 + y2)
        end
        local om = 1.0 - t
        return 6.0 * (om * (x2 - 2.0 * x1 + x0) + t * (x3 - 2.0 * x2 + x1)),
               6.0 * (om * (y2 - 2.0 * y1 + y0) + t * (y3 - 2.0 * y2 + y1))
    end
    bezier2.deriv2 = deriv2_2

    function bezier2.tangent(t, x0, y0, x1, y1, x2, y2, x3, y3)
        local dx, dy = deriv2_1(t, x0, y0, x1, y1, x2, y2, x3, y3)
        local l2 = dx * dx + dy * dy
        if l2 <= 1e-24 then
            dx, dy = deriv2_2(t, x0, y0, x1, y1, x2, y2, x3, y3)
            if t >= 0.5 then dx, dy = -dx, -dy end
            l2 = dx * dx + dy * dy
            if l2 <= 1e-24 then
                local ex = (y3 == nil) and (x2 - x0) or (x3 - x0)
                local ey = (y3 == nil) and (y2 - y0) or (y3 - y0)
                l2 = ex * ex + ey * ey
                if l2 <= 1e-24 then return 1.0, 0.0 end
                local inv = 1.0 / math_sqrt(l2)
                return ex * inv, ey * inv
            end
        end
        local inv = 1.0 / math_sqrt(l2)
        return dx * inv, dy * inv
    end

    function bezier2.normal(t, x0, y0, x1, y1, x2, y2, x3, y3)
        local tx, ty = bezier2.tangent(t, x0, y0, x1, y1, x2, y2, x3, y3)
        return -ty, tx
    end

    function bezier2.curvature(t, x0, y0, x1, y1, x2, y2, x3, y3)
        local dx, dy = deriv2_1(t, x0, y0, x1, y1, x2, y2, x3, y3)
        local ddx, ddy = deriv2_2(t, x0, y0, x1, y1, x2, y2, x3, y3)
        local spd2 = dx * dx + dy * dy
        if spd2 <= 1e-24 then return 0.0 end
        return (dx * ddy - dy * ddx) / (spd2 * math_sqrt(spd2))
    end

    function bezier2.split(t, x0, y0, x1, y1, x2, y2, x3, y3)
        if y3 == nil then
            local q0x, q0y = x0 + (x1 - x0) * t, y0 + (y1 - y0) * t
            local q1x, q1y = x1 + (x2 - x1) * t, y1 + (y2 - y1) * t
            local mx,  my  = q0x + (q1x - q0x) * t, q0y + (q1y - q0y) * t
            return { x0, y0, q0x, q0y, mx, my }, { mx, my, q1x, q1y, x2, y2 }
        end
        local p01x, p01y = x0 + (x1 - x0) * t, y0 + (y1 - y0) * t
        local p12x, p12y = x1 + (x2 - x1) * t, y1 + (y2 - y1) * t
        local p23x, p23y = x2 + (x3 - x2) * t, y2 + (y3 - y2) * t
        local q01x, q01y = p01x + (p12x - p01x) * t, p01y + (p12y - p01y) * t
        local q12x, q12y = p12x + (p23x - p12x) * t, p12y + (p23y - p12y) * t
        local mx,   my   = q01x + (q12x - q01x) * t, q01y + (q12y - q01y) * t
        return { x0, y0, p01x, p01y, q01x, q01y, mx, my },
               { mx, my, q12x, q12y, p23x, p23y, x3, y3 }
    end

    local function push_quad_roots(a, b, c, out)
        if math_abs(a) < 1e-12 then
            if math_abs(b) > 1e-12 then
                local r = -c / b
                if r > 1e-9 and r < 1.0 - 1e-9 then out[#out + 1] = r end
            end
            return
        end
        local disc = b * b - 4.0 * a * c
        if disc < 0.0 then return end
        local sd = math_sqrt(disc)
        local inv2a = 0.5 / a
        local r1, r2 = (-b - sd) * inv2a, (-b + sd) * inv2a
        if r1 > 1e-9 and r1 < 1.0 - 1e-9 then out[#out + 1] = r1 end
        if disc > 1e-18 and r2 > 1e-9 and r2 < 1.0 - 1e-9 then out[#out + 1] = r2 end
    end

    function bezier2.extrema(x0, y0, x1, y1, x2, y2, x3, y3)
        local ts = {}
        if y3 == nil then
            local dx = x0 - 2.0 * x1 + x2
            if math_abs(dx) > 1e-12 then
                local r = (x0 - x1) / dx
                if r > 1e-9 and r < 1.0 - 1e-9 then ts[#ts + 1] = r end
            end
            local dy = y0 - 2.0 * y1 + y2
            if math_abs(dy) > 1e-12 then
                local r = (y0 - y1) / dy
                if r > 1e-9 and r < 1.0 - 1e-9 then ts[#ts + 1] = r end
            end
        else
            push_quad_roots(-x0 + 3.0 * x1 - 3.0 * x2 + x3, 2.0 * (x0 - 2.0 * x1 + x2), x1 - x0, ts)
            push_quad_roots(-y0 + 3.0 * y1 - 3.0 * y2 + y3, 2.0 * (y0 - 2.0 * y1 + y2), y1 - y0, ts)
        end
        if #ts > 1 then tbl_sort(ts) end
        return ts
    end

    function bezier2.tight_bbox(x0, y0, x1, y1, x2, y2, x3, y3)
        local ex = (y3 == nil) and x2 or x3
        local ey = (y3 == nil) and y2 or y3
        local minx, maxx = min_safe(x0, ex), max_safe(x0, ex)
        local miny, maxy = min_safe(y0, ey), max_safe(y0, ey)
        local ts = bezier2.extrema(x0, y0, x1, y1, x2, y2, x3, y3)
        for i = 1, #ts do
            local px, py = eval2(ts[i], x0, y0, x1, y1, x2, y2, x3, y3)
            if px < minx then minx = px end; if px > maxx then maxx = px end
            if py < miny then miny = py end; if py > maxy then maxy = py end
        end
        return minx, miny, maxx, maxy
    end

    local function speed_panel_gl5(a, b, x0, y0, x1, y1, x2, y2, x3, y3)
        local mid, half = 0.5 * (a + b), 0.5 * (b - a)
        local acc = 0.0
        for i = 1, 5 do
            local dx, dy = deriv2_1(mid + half * GL5_X[i], x0, y0, x1, y1, x2, y2, x3, y3)
            acc = acc + GL5_W[i] * math_sqrt(dx * dx + dy * dy)
        end
        return acc * half
    end

    function bezier2.length(x0, y0, x1, y1, x2, y2, x3, y3, t_end)
        local u = (t_end ~= nil) and clamp(safe_num(t_end, 1.0), 0.0, 1.0) or 1.0
        if u <= 0.0 then return 0.0 end
        local half = 0.5 * u
        return speed_panel_gl5(0.0, half, x0, y0, x1, y1, x2, y2, x3, y3)
             + speed_panel_gl5(half, u,   x0, y0, x1, y1, x2, y2, x3, y3)
    end

    function bezier2.arc_lut(x0, y0, x1, y1, x2, y2, x3, y3, n_segs)
        local segs = math_floor(clamp(safe_num(n_segs, 32), 4, 512))
        local cum = { [0] = 0.0 }
        local tot = 0.0
        for i = 1, segs do
            tot = tot + speed_panel_gl5((i - 1) / segs, i / segs, x0, y0, x1, y1, x2, y2, x3, y3)
            cum[i] = tot
        end
        local lut = { cum = cum, total = tot, segs = segs }
        function lut.t_at_s(s_norm)
            local target = saturate(safe_num(s_norm, 0.0)) * tot
            if tot <= 1e-12 then return 0.0 end
            local lo, hi = 0, segs
            while lo + 1 < hi do
                local mid = math_floor((lo + hi) * 0.5)
                if cum[mid] < target then lo = mid else hi = mid end
            end
            local span = cum[hi] - cum[lo]
            local frac = (span > 1e-12) and ((target - cum[lo]) / span) or 0.0
            return (lo + frac) / segs
        end
        function lut.eval_s(s_norm)
            return eval2(lut.t_at_s(s_norm), x0, y0, x1, y1, x2, y2, x3, y3)
        end
        return lut
    end

    function bezier2.closest_pt(px, py, x0, y0, x1, y1, x2, y2, x3, y3)
        if y3 == nil then
            -- Quadratic exact analytical via B.sdf.bezier + parametric refinement
            local best_t, best_d2 = 0.0, math_huge
            local abx, aby = x1 - x0, y1 - y0
            local bbx, bby = x0 - 2.0 * x1 + x2, y0 - 2.0 * y1 + y2
            local bb2 = bbx * bbx + bby * bby
            if bb2 <= 1e-12 then
                local acx, acy = x2 - x0, y2 - y0
                local l2 = acx * acx + acy * acy
                best_t = (l2 > 1e-18) and clamp(((px - x0) * acx + (py - y0) * acy) / l2, 0.0, 1.0) or 0.0
            else
                local dx, dy = x0 - px, y0 - py
                local kk = 1.0 / bb2
                local kx = kk * (abx * bbx + aby * bby)
                local ky = kk * (2.0 * (abx * abx + aby * aby) + (dx * bbx + dy * bby)) * INV_3
                local kz = kk * (dx * abx + dy * aby)
                local p = ky - kx * kx
                local q = kx * (2.0 * kx * kx - 3.0 * ky) + kz
                local h = q * q + 4.0 * p * p * p
                local cands = { 0.0, 1.0 }
                if h >= 0.0 then
                    local sh = math_sqrt(h)
                    cands[3] = clamp(cbrt(0.5 * (sh - q)) + cbrt(0.5 * (-sh - q)) - kx, 0.0, 1.0)
                else
                    local z = math_sqrt(-p)
                    local v = math_acos(clamp(q / (2.0 * p * z), -1.0, 1.0)) * INV_3
                    local m, n = math_cos(v), 1.7320508075688772 * math_sin(v)
                    cands[3] = clamp(( 2.0 * m) * z - kx, 0.0, 1.0)
                    cands[4] = clamp((-n - m) * z - kx, 0.0, 1.0)
                    cands[5] = clamp(( n - m) * z - kx, 0.0, 1.0)
                end
                for i = 1, #cands do
                    local cx, cy = eval2(cands[i], x0, y0, x1, y1, x2, y2)
                    local d2 = (cx - px) * (cx - px) + (cy - py) * (cy - py)
                    if d2 < best_d2 then best_d2 = d2; best_t = cands[i] end
                end
            end
            local cx, cy = eval2(best_t, x0, y0, x1, y1, x2, y2)
            return math_sqrt((cx - px) * (cx - px) + (cy - py) * (cy - py)), cx, cy, best_t
        end
        -- Cubic: 17-sample coarse scan + safeguarded Newton-Raphson from best 2 minima
        local N = 16
        local best1_t, best1_d2 = 0.0, math_huge
        local best2_t, best2_d2 = 1.0, math_huge
        for i = 0, N do
            local t = i / N
            local cx, cy = eval2(t, x0, y0, x1, y1, x2, y2, x3, y3)
            local d2 = (cx - px) * (cx - px) + (cy - py) * (cy - py)
            if d2 < best1_d2 then
                best2_t, best2_d2 = best1_t, best1_d2
                best1_t, best1_d2 = t, d2
            elseif d2 < best2_d2 then
                best2_t, best2_d2 = t, d2
            end
        end
        local function refine(t0)
            local t = t0
            for _ = 1, 8 do
                local cx, cy = eval2(t, x0, y0, x1, y1, x2, y2, x3, y3)
                local dx, dy = deriv2_1(t, x0, y0, x1, y1, x2, y2, x3, y3)
                local ddx, ddy = deriv2_2(t, x0, y0, x1, y1, x2, y2, x3, y3)
                local rx, ry = cx - px, cy - py
                local f  = rx * dx + ry * dy
                local df = dx * dx + dy * dy + rx * ddx + ry * ddy
                if math_abs(df) <= 1e-15 then break end
                local nt = clamp(t - f / df, 0.0, 1.0)
                if math_abs(nt - t) <= 1e-11 then t = nt; break end
                t = nt
            end
            local cx, cy = eval2(t, x0, y0, x1, y1, x2, y2, x3, y3)
            return t, cx, cy, (cx - px) * (cx - px) + (cy - py) * (cy - py)
        end
        local t1, c1x, c1y, d1 = refine(best1_t)
        local t2, c2x, c2y, d2 = refine(best2_t)
        local e0d2 = (x0 - px) * (x0 - px) + (y0 - py) * (y0 - py)
        local e1d2 = (x3 - px) * (x3 - px) + (y3 - py) * (y3 - py)
        local bt, bx, by, bd = t1, c1x, c1y, d1
        if d2 < bd then bt, bx, by, bd = t2, c2x, c2y, d2 end
        if e0d2 < bd then bt, bx, by, bd = 0.0, x0, y0, e0d2 end
        if e1d2 < bd then bt, bx, by, bd = 1.0, x3, y3, e1d2 end
        return math_sqrt(bd), bx, by, bt
    end

    local function to_cubic_tbl(c)
        if #c == 8 then return c end
        if #c == 6 then
            local a0,b0,a1,b1,a2,b2,a3,b3 = bezier2.q_to_cubic(c[1],c[2],c[3],c[4],c[5],c[6])
            return { a0,b0,a1,b1,a2,b2,a3,b3 }
        end
        if #c == 4 then
            local x0, y0, x1, y1 = c[1], c[2], c[3], c[4]
            return { x0, y0, x0 + (x1 - x0) * INV_3, y0 + (y1 - y0) * INV_3,
                     x0 + (x1 - x0) * (2.0 * INV_3), y0 + (y1 - y0) * (2.0 * INV_3), x1, y1 }
        end
        return nil
    end

    local function ctrl_bbox(c)
        return min_safe(c[1], c[3], c[5], c[7]), min_safe(c[2], c[4], c[6], c[8]),
               max_safe(c[1], c[3], c[5], c[7]), max_safe(c[2], c[4], c[6], c[8])
    end

    function bezier2.intersect(c1_in, c2_in, tol)
        local c1, c2 = to_cubic_tbl(c1_in), to_cubic_tbl(c2_in)
        if not c1 or not c2 then return {} end
        local eps = max_safe(safe_num(tol, 1e-4), 1e-7)
        local hits = {}
        local function rec(a, ta0, ta1, b, tb0, tb1, depth)
            local ax0, ay0, ax1, ay1 = ctrl_bbox(a)
            local bx0, by0, bx1, by1 = ctrl_bbox(b)
            if ax1 < bx0 - 1e-9 or bx1 < ax0 - 1e-9 or ay1 < by0 - 1e-9 or by1 < ay0 - 1e-9 then return end
            local sa = max_safe(ax1 - ax0, ay1 - ay0)
            local sb = max_safe(bx1 - bx0, by1 - by0)
            if (sa <= eps and sb <= eps) or depth >= 22 then
                local tm1, tm2 = 0.5 * (ta0 + ta1), 0.5 * (tb0 + tb1)
                local hx, hy = eval2(0.5, a[1], a[2], a[3], a[4], a[5], a[6], a[7], a[8])
                for i = 1, #hits do
                    local h = hits[i]
                    if math_abs(h.t1 - tm1) < 1e-3 and math_abs(h.t2 - tm2) < 1e-3 then return end
                end
                hits[#hits + 1] = { t1 = tm1, t2 = tm2, x = hx, y = hy }
                return
            end
            if sa >= sb then
                local al, ar = bezier2.split(0.5, a[1],a[2],a[3],a[4],a[5],a[6],a[7],a[8])
                local tm = 0.5 * (ta0 + ta1)
                rec(al, ta0, tm, b, tb0, tb1, depth + 1)
                rec(ar, tm, ta1, b, tb0, tb1, depth + 1)
            else
                local bl, br = bezier2.split(0.5, b[1],b[2],b[3],b[4],b[5],b[6],b[7],b[8])
                local tm = 0.5 * (tb0 + tb1)
                rec(a, ta0, ta1, bl, tb0, tm, depth + 1)
                rec(a, ta0, ta1, br, tm, tb1, depth + 1)
            end
        end
        rec(c1, 0.0, 1.0, c2, 0.0, 1.0, 0)
        return hits
    end

    -- Adaptive de Casteljau flatness subdivision -> polyline {{x,y}, ...}
    function bezier2.flatten(x0, y0, x1, y1, x2, y2, x3, y3, tol)
        local c0x, c0y, c1x, c1y, c2x, c2y, c3x, c3y, eps
        if y3 == nil then
            eps = max_safe(safe_num(x3, 0.25), 1e-4)
            c0x, c0y, c1x, c1y, c2x, c2y, c3x, c3y = bezier2.q_to_cubic(x0, y0, x1, y1, x2, y2)
        else
            eps = max_safe(safe_num(tol, 0.25), 1e-4)
            c0x, c0y, c1x, c1y, c2x, c2y, c3x, c3y = x0, y0, x1, y1, x2, y2, x3, y3
        end
        local thresh = 16.0 * eps * eps
        local out, m = { { c0x, c0y } }, 1
        local function sub(ax, ay, bx, by, cx, cy, dx, dy, depth)
            local ux = 3.0 * bx - 2.0 * ax - dx
            local uy = 3.0 * by - 2.0 * ay - dy
            local vx = 3.0 * cx - 2.0 * dx - ax
            local vy = 3.0 * cy - 2.0 * dy - ay
            if max_safe(ux * ux, vx * vx) + max_safe(uy * uy, vy * vy) <= thresh or depth >= 10 then
                m = m + 1; out[m] = { dx, dy }
                return
            end
            local abx, aby = 0.5 * (ax + bx), 0.5 * (ay + by)
            local bcx, bcy = 0.5 * (bx + cx), 0.5 * (by + cy)
            local cdx, cdy = 0.5 * (cx + dx), 0.5 * (cy + dy)
            local q0x, q0y = 0.5 * (abx + bcx), 0.5 * (aby + bcy)
            local q1x, q1y = 0.5 * (bcx + cdx), 0.5 * (bcy + cdy)
            local mx,  my  = 0.5 * (q0x + q1x), 0.5 * (q0y + q1y)
            sub(ax, ay, abx, aby, q0x, q0y, mx, my, depth + 1)
            sub(mx, my, q1x, q1y, cdx, cdy, dx, dy, depth + 1)
        end
        sub(c0x, c0y, c1x, c1y, c2x, c2y, c3x, c3y, 0)
        return out
    end

    -- Tiller-Hanson adaptive cubic offset approximation -> array of cubic segments
    function bezier2.offset_approx(dist, x0, y0, x1, y1, x2, y2, x3, y3, tol)
        local d = safe_num(dist, 0.0)
        local c0x, c0y, c1x, c1y, c2x, c2y, c3x, c3y, eps
        if y3 == nil then
            eps = max_safe(safe_num(x3, 0.5), 1e-3)
            c0x, c0y, c1x, c1y, c2x, c2y, c3x, c3y = bezier2.q_to_cubic(x0, y0, x1, y1, x2, y2)
        else
            eps = max_safe(safe_num(tol, 0.5), 1e-3)
            c0x, c0y, c1x, c1y, c2x, c2y, c3x, c3y = x0, y0, x1, y1, x2, y2, x3, y3
        end
        local segs = {}
        local function offset_single(ax, ay, bx, by, cx, cy, dx, dy, depth)
            local n0x, n0y = bezier2.normal(0.0, ax, ay, bx, by, cx, cy, dx, dy)
            local n1x, n1y = bezier2.normal(1.0, ax, ay, bx, by, cx, cy, dx, dy)
            local o0x, o0y = ax + n0x * d, ay + n0y * d
            local o3x, o3y = dx + n1x * d, dy + n1y * d
            local t0x, t0y = bezier2.tangent(0.0, ax, ay, bx, by, cx, cy, dx, dy)
            local t1x, t1y = bezier2.tangent(1.0, ax, ay, bx, by, cx, cy, dx, dy)
            local k0 = bezier2.curvature(0.0, ax, ay, bx, by, cx, cy, dx, dy)
            local k1 = bezier2.curvature(1.0, ax, ay, bx, by, cx, cy, dx, dy)
            local l01 = math_sqrt((bx - ax) * (bx - ax) + (by - ay) * (by - ay))
            local l23 = math_sqrt((dx - cx) * (dx - cx) + (dy - cy) * (dy - cy))
            local s0 = max_safe(1e-4, 1.0 - d * k0)
            local s1 = max_safe(1e-4, 1.0 - d * k1)
            local o1x, o1y = o0x + t0x * (l01 * s0), o0y + t0y * (l01 * s0)
            local o2x, o2y = o3x - t1x * (l23 * s1), o3y - t1y * (l23 * s1)
            local mx, my = eval2(0.5, ax, ay, bx, by, cx, cy, dx, dy)
            local nmx, nmy = bezier2.normal(0.5, ax, ay, bx, by, cx, cy, dx, dy)
            local ex, ey = eval2(0.5, o0x, o0y, o1x, o1y, o2x, o2y, o3x, o3y)
            local errx, erry = ex - (mx + nmx * d), ey - (my + nmy * d)
            if (errx * errx + erry * erry) <= eps * eps or depth >= 5 then
                segs[#segs + 1] = { o0x, o0y, o1x, o1y, o2x, o2y, o3x, o3y }
                return
            end
            local L, R = bezier2.split(0.5, ax, ay, bx, by, cx, cy, dx, dy)
            offset_single(L[1], L[2], L[3], L[4], L[5], L[6], L[7], L[8], depth + 1)
            offset_single(R[1], R[2], R[3], R[4], R[5], R[6], R[7], R[8], depth + 1)
        end
        offset_single(c0x, c0y, c1x, c1y, c2x, c2y, c3x, c3y, 0)
        return segs
    end

    B.bezier2 = bezier2

    -- John D. Hobby (1986) Aesthetic Smooth Cubic Spline (MetaPost / Illustrator)
    local HOBBY_C1 = 0.5 * (3.0 - math_sqrt(5.0))
    local HOBBY_C2 = 0.5 * (math_sqrt(5.0) - 1.0)
    local SQRT2 = math_sqrt(2.0)

    local function hobby_velocity(theta, phi)
        local st, ct = math_sin(theta), math_cos(theta)
        local sp, cp = math_sin(phi), math_cos(phi)
        local num = 2.0 + SQRT2 * (st - sp * 0.0625) * (sp - st * 0.0625) * (ct - cp)
        local den = 1.0 + HOBBY_C1 * ct + HOBBY_C2 * cp
        return num / max_safe(den, 1e-6)
    end

    local function wrap_pi(a)
        local r = (a + PI) % TWO_PI
        if r < 0.0 then r = r + TWO_PI end
        return r - PI
    end

    local function solve_tridiag(a, b, c, d, n)
        local cp, dp, x = {}, {}, {}
        local denom = (math_abs(b[1]) > 1e-15) and b[1] or 1e-15
        cp[1] = c[1] / denom
        dp[1] = d[1] / denom
        for i = 2, n do
            denom = b[i] - a[i] * cp[i - 1]
            if math_abs(denom) < 1e-15 then denom = 1e-15 end
            cp[i] = c[i] / denom
            dp[i] = (d[i] - a[i] * dp[i - 1]) / denom
        end
        x[n] = dp[n]
        for i = n - 1, 1, -1 do x[i] = dp[i] - cp[i] * x[i + 1] end
        return x
    end

    local function solve_cyclic_tridiag(a, b, c, d, n)
        if n <= 2 then return solve_tridiag(a, b, c, d, n) end
        local alpha, beta = c[n], a[1]
        local gamma = -b[1]
        if math_abs(gamma) < 1e-9 then gamma = 1.0 end
        local bb, u = {}, {}
        for i = 1, n do bb[i] = b[i]; u[i] = 0.0 end
        bb[1] = b[1] - gamma
        bb[n] = b[n] - (alpha * beta) / gamma
        u[1] = gamma; u[n] = alpha
        local y = solve_tridiag(a, bb, c, d, n)
        local z = solve_tridiag(a, bb, c, u, n)
        local fac = (y[1] + (beta / gamma) * y[n]) / max_safe(1.0 + z[1] + (beta / gamma) * z[n], 1e-15)
        local x = {}
        for i = 1, n do x[i] = y[i] - fac * z[i] end
        return x
    end

    function B.hobby_curve(pts, closed, tension)
        if raw_type(pts) ~= "table" or #pts < 2 then return {} end
        local tau = max_safe(safe_num(tension, 1.0), 0.75)
        local is_pairs = (raw_type(pts[1]) == "table")
        local raw_n = is_pairs and #pts or math_floor(#pts * 0.5)
        local px, py, n = {}, {}, 0
        for i = 1, raw_n do
            local x = is_pairs and safe_num(pts[i][1] or pts[i].x, 0.0) or safe_num(pts[2 * i - 1], 0.0)
            local y = is_pairs and safe_num(pts[i][2] or pts[i].y, 0.0) or safe_num(pts[2 * i], 0.0)
            if n == 0 or (x - px[n]) * (x - px[n]) + (y - py[n]) * (y - py[n]) > 1e-12 then
                n = n + 1; px[n] = x; py[n] = y
            end
        end
        if closed and n > 2 and (px[n] - px[1]) * (px[n] - px[1]) + (py[n] - py[1]) * (py[n] - py[1]) <= 1e-12 then
            n = n - 1
        end
        if n < 2 then return {} end
        if n == 2 then
            local x0, y0, x1, y1 = px[1], py[1], px[2], py[2]
            return { { x0, y0, x0 + (x1 - x0) * INV_3, y0 + (y1 - y0) * INV_3,
                       x0 + (x1 - x0) * (2.0 * INV_3), y0 + (y1 - y0) * (2.0 * INV_3), x1, y1 } }
        end

        local m_segs = closed and n or (n - 1)
        local D, ang = {}, {}
        for k = 1, m_segs do
            local nk = (k < n) and (k + 1) or 1
            local dx, dy = px[nk] - px[k], py[nk] - py[k]
            D[k] = max_safe(math_sqrt(dx * dx + dy * dy), 1e-9)
            ang[k] = math_atan2(dy, dx)
        end

        local psi = {}
        local w_fac = 3.0 * tau - 1.0
        local A, BB, C, RHS = {}, {}, {}, {}
        local theta

        if closed then
            for k = 1, n do
                local prev = (k == 1) and n or (k - 1)
                psi[k] = wrap_pi(ang[k] - ang[prev])
            end
            for k = 1, n do
                local prev = (k == 1) and n or (k - 1)
                local nxt  = (k == n) and 1 or (k + 1)
                local lk = 1.0 / D[prev]
                local rk = 1.0 / D[k]
                A[k]   = lk
                BB[k]  = (lk + rk) * w_fac
                C[k]   = rk
                RHS[k] = -lk * w_fac * psi[k] - rk * psi[nxt]
            end
            theta = solve_cyclic_tridiag(A, BB, C, RHS, n)
        else
            psi[1] = 0.0
            for k = 2, n - 1 do psi[k] = wrap_pi(ang[k] - ang[k - 1]) end
            psi[n] = 0.0
            -- Natural curl=1 boundary at start: theta[1] + theta[2] = -psi[2]
            A[1] = 0.0; BB[1] = 1.0; C[1] = 1.0; RHS[1] = -psi[2]
            for k = 2, n - 1 do
                local lk = 1.0 / D[k - 1]
                local rk = 1.0 / D[k]
                A[k]   = lk
                BB[k]  = (lk + rk) * w_fac
                C[k]   = rk
                RHS[k] = -lk * w_fac * psi[k] - rk * psi[k + 1]
            end
            -- Natural curl=1 boundary at end: theta[n-1] + theta[n] = 0
            A[n] = 1.0; BB[n] = 1.0; C[n] = 0.0; RHS[n] = 0.0
            theta = solve_tridiag(A, BB, C, RHS, n)
        end

        local segs = {}
        local inv3tau = 1.0 / (3.0 * tau)
        for k = 1, m_segs do
            local nk = (k < n) and (k + 1) or 1
            local th = theta[k]
            local ph = -psi[nk] - theta[nk]
            local rho = hobby_velocity(th, ph)
            local sig = hobby_velocity(ph, th)
            local r1 = D[k] * rho * inv3tau
            local r2 = D[k] * sig * inv3tau
            local a1 = ang[k] + th
            local a2 = ang[k] - ph
            segs[k] = {
                px[k], py[k],
                px[k]  + r1 * math_cos(a1), py[k]  + r1 * math_sin(a1),
                px[nk] - r2 * math_cos(a2), py[nk] - r2 * math_sin(a2),
                px[nk], py[nk],
            }
        end
        return segs
    end
end


do
    local sdf = {}
    function sdf.smin_cubic(a, b, k)
        if not (k > 1e-7) then
            return (a < b) and a or b, (a < b) and 1.0 or 0.0
        end
        local h = max_safe(k - math_abs(a - b), 0.0) / k
        local d = min_safe(a, b) - (k / 6.0) * h * h * h
        local wa = (a < b) and (1.0 - 0.5 * h * h) or (0.5 * h * h)
        return d, wa
    end
    function sdf.bezier(px, py, ax, ay, bx, by, cx, cy)
        local abx, aby = bx - ax, by - ay
        local bbx, bby = ax - 2.0 * bx + cx, ay - 2.0 * by + cy
        local acx, acy = cx - ax, cy - ay
        local bb2 = bbx * bbx + bby * bby
        local ref2 = max_safe(abx * abx + aby * aby, acx * acx + acy * acy, 1e-12)
        if bb2 <= 1e-7 * ref2 then
            local len2 = max_safe(acx * acx + acy * acy, 1e-12)
            local t = clamp(((px - ax) * acx + (py - ay) * acy) / len2, 0.0, 1.0)
            local qx, qy = ax + acx * t - px, ay + acy * t - py
            local d = math_sqrt(qx * qx + qy * qy)
            return d, (d > 1e-6) and (-qx / d) or 0.0, (d > 1e-6) and (-qy / d) or 1.0
        end
        local dx, dy = ax - px, ay - py
        local kk = 1.0 / bb2
        local kx = kk * (abx * bbx + aby * bby)
        local ky = kk * (2.0 * (abx * abx + aby * aby) + (dx * bbx + dy * bby)) / 3.0
        local kz = kk * (dx * abx + dy * aby)
        local p = ky - kx * kx
        local q = kx * (2.0 * kx * kx - 3.0 * ky) + kz
        local h = q * q + 4.0 * p * p * p
        local c2x, c2y = 2.0 * abx, 2.0 * aby
        local qx, qy
        if h >= 0.0 then
            local sh = math_sqrt(h)
            local x1, x2 = 0.5 * (sh - q), 0.5 * (-sh - q)
            local t = clamp(cbrt(x1) + cbrt(x2) - kx, 0.0, 1.0)
            qx, qy = dx + (c2x + bbx * t) * t, dy + (c2y + bby * t) * t
        else
            local z = math_sqrt(-p)
            local v = math_acos(clamp(q / (2.0 * p * z), -1.0, 1.0)) * INV_3
            local m, n = math_cos(v), 1.7320508075688772 * math_sin(v)
            local t1 = clamp(( 2.0 * m) * z - kx, 0.0, 1.0)
            local t2 = clamp((-n - m) * z - kx, 0.0, 1.0)
            local t3 = clamp(( n - m) * z - kx, 0.0, 1.0)
            local q1x, q1y = dx + (c2x + bbx * t1) * t1, dy + (c2y + bby * t1) * t1
            local q2x, q2y = dx + (c2x + bbx * t2) * t2, dy + (c2y + bby * t2) * t2
            local q3x, q3y = dx + (c2x + bbx * t3) * t3, dy + (c2y + bby * t3) * t3
            local d1, d2, d3 = q1x*q1x + q1y*q1y, q2x*q2x + q2y*q2y, q3x*q3x + q3y*q3y
            if d1 <= d2 and d1 <= d3 then qx, qy = q1x, q1y
            elseif d2 <= d3 then qx, qy = q2x, q2y
            else qx, qy = q3x, q3y end
        end
        local d = math_sqrt(qx * qx + qy * qy)
        return d, (d > 1e-6) and (-qx / d) or 0.0, (d > 1e-6) and (-qy / d) or 1.0
    end
    B.sdf = sdf
end

-- ============================================================================
-- 21. Complete 24-Function IQ 2D SDF Library & CSG / Domain Operators (B.sdf)

do
    local sdf = B.sdf
    local SQRT2_HALF = 0.7071067811865476
    local SQRT3 = 1.7320508075688772
    local CHAMFER_K = 1.0 - math_sqrt(2.0)

    function sdf.circle(px, py, r)
        return math_sqrt(px * px + py * py) - r
    end

    function sdf.box(px, py, bx, by)
        local dx, dy = math_abs(px) - bx, math_abs(py) - by
        local ox, oy = max_safe(dx, 0.0), max_safe(dy, 0.0)
        return math_sqrt(ox * ox + oy * oy) + min_safe(max_safe(dx, dy), 0.0)
    end

    -- 4-corner independent radius rounded box (if r_br == nil, uniform radius r_tr)
    function sdf.rounded_box(px, py, bx, by, r_tr, r_br, r_tl, r_bl)
        local r
        if r_br == nil then
            r = r_tr or 0.0
        else
            local ra, rb
            if px > 0.0 then ra, rb = r_tr or 0.0, r_br or 0.0
            else ra, rb = r_tl or r_tr or 0.0, r_bl or r_br or 0.0 end
            r = (py > 0.0) and ra or rb
        end
        local qx, qy = math_abs(px) - bx + r, math_abs(py) - by + r
        local ox, oy = max_safe(qx, 0.0), max_safe(qy, 0.0)
        return min_safe(max_safe(qx, qy), 0.0) + math_sqrt(ox * ox + oy * oy) - r
    end

    function sdf.oriented_box(px, py, ax, ay, bx, by, th)
        local dx, dy = bx - ax, by - ay
        local l = math_sqrt(dx * dx + dy * dy)
        if l <= 1e-12 then return sdf.box(px - ax, py - ay, 0.0, th * 0.5) end
        local ux, uy = dx / l, dy / l
        local qx, qy = px - 0.5 * (ax + bx), py - 0.5 * (ay + by)
        local lx = math_abs(qx * ux + qy * uy) - 0.5 * l
        local ly = math_abs(-qx * uy + qy * ux) - 0.5 * th
        local ox, oy = max_safe(lx, 0.0), max_safe(ly, 0.0)
        return math_sqrt(ox * ox + oy * oy) + min_safe(max_safe(lx, ly), 0.0)
    end

    function sdf.chamfer_box(px, py, bx, by, chamfer)
        local qx, qy = math_abs(px) - bx, math_abs(py) - by
        if qy > qx then qx, qy = qy, qx end
        qy = qy + chamfer
        if qy < 0.0 and qy + qx * CHAMFER_K < 0.0 then return qx end
        if qx < qy then return (qx + qy) * SQRT2_HALF end
        return math_sqrt(qx * qx + qy * qy)
    end

    function sdf.segment(px, py, ax, ay, bx, by)
        local pax, pay = px - ax, py - ay
        local bax, bay = bx - ax, by - ay
        local ba2 = bax * bax + bay * bay
        local h = (ba2 > 1e-18) and clamp((pax * bax + pay * bay) / ba2, 0.0, 1.0) or 0.0
        local ex, ey = pax - bax * h, pay - bay * h
        return math_sqrt(ex * ex + ey * ey)
    end

    function sdf.capsule(px, py, ax, ay, bx, by, r)
        return sdf.segment(px, py, ax, ay, bx, by) - r
    end

    function sdf.triangle(px, py, x0, y0, x1, y1, x2, y2)
        local e0x, e0y = x1 - x0, y1 - y0
        local e1x, e1y = x2 - x1, y2 - y1
        local e2x, e2y = x0 - x2, y0 - y2
        local v0x, v0y = px - x0, py - y0
        local v1x, v1y = px - x1, py - y1
        local v2x, v2y = px - x2, py - y2
        local t0 = clamp((v0x * e0x + v0y * e0y) / max_safe(e0x * e0x + e0y * e0y, 1e-18), 0.0, 1.0)
        local t1 = clamp((v1x * e1x + v1y * e1y) / max_safe(e1x * e1x + e1y * e1y, 1e-18), 0.0, 1.0)
        local t2 = clamp((v2x * e2x + v2y * e2y) / max_safe(e2x * e2x + e2y * e2y, 1e-18), 0.0, 1.0)
        local pq0x, pq0y = v0x - e0x * t0, v0y - e0y * t0
        local pq1x, pq1y = v1x - e1x * t1, v1y - e1y * t1
        local pq2x, pq2y = v2x - e2x * t2, v2y - e2y * t2
        local s = (e0x * e2y - e0y * e2x >= 0.0) and 1.0 or -1.0
        local d0 = pq0x * pq0x + pq0y * pq0y
        local d1 = pq1x * pq1x + pq1y * pq1y
        local d2 = pq2x * pq2x + pq2y * pq2y
        local c0 = s * (v0x * e0y - v0y * e0x)
        local c1 = s * (v1x * e1y - v1y * e1x)
        local c2 = s * (v2x * e2y - v2y * e2x)
        local dmin = min_safe(d0, d1, d2)
        local cmin = min_safe(c0, c1, c2)
        return (cmin >= 0.0) and (-math_sqrt(dmin)) or math_sqrt(dmin)
    end

    function sdf.polygon(px, py, poly)
        if raw_type(poly) ~= "table" or #poly == 0 then return math_huge end
        local is_pairs = (raw_type(poly[1]) == "table")
        local n = is_pairs and #poly or math_floor(#poly * 0.5)
        if n < 3 then return math_huge end
        local x0 = is_pairs and poly[1][1] or poly[1]
        local y0 = is_pairs and poly[1][2] or poly[2]
        local d = (px - x0) * (px - x0) + (py - y0) * (py - y0)
        local s = 1.0
        local j = n
        for i = 1, n do
            local xi = is_pairs and poly[i][1] or poly[2 * i - 1]
            local yi = is_pairs and poly[i][2] or poly[2 * i]
            local xj = is_pairs and poly[j][1] or poly[2 * j - 1]
            local yj = is_pairs and poly[j][2] or poly[2 * j]
            local ex, ey = xj - xi, yj - yi
            local wx, wy = px - xi, py - yi
            local e2 = ex * ex + ey * ey
            local t = (e2 > 1e-18) and clamp((wx * ex + wy * ey) / e2, 0.0, 1.0) or 0.0
            local bx, by = wx - ex * t, wy - ey * t
            local b2 = bx * bx + by * by
            if b2 < d then d = b2 end
            local c1 = (py >= yi)
            local c2 = (py < yj)
            local c3 = (ex * wy > ey * wx)
            if (c1 and c2 and c3) or ((not c1) and (not c2) and (not c3)) then s = -s end
            j = i
        end
        return s * math_sqrt(d)
    end

    function sdf.ngon(px, py, r, n)
        local sides = max_safe(math_floor(safe_num(n, 5) + 0.5), 3)
        local an = PI / sides
        local acs_x, acs_y = math_cos(an), math_sin(an)
        local bn = (math_atan2(px, py) % (2.0 * an)) - an
        local pl = math_sqrt(px * px + py * py)
        local qx, qy = pl * math_cos(bn) - r * acs_x, pl * math_abs(math_sin(bn)) - r * acs_y
        qy = qy + clamp(-qy, 0.0, r * acs_y)
        local ql = math_sqrt(qx * qx + qy * qy)
        return (qx < 0.0) and -ql or ql
    end

    function sdf.star(px, py, r, n, m)
        local sides = max_safe(math_floor(safe_num(n, 5) + 0.5), 3)
        local sharp = clamp(safe_num(m, 2.5), 2.0, sides)
        local an = PI / sides
        local en = PI / sharp
        local acs_x, acs_y = math_cos(an), math_sin(an)
        local ecs_x, ecs_y = math_cos(en), math_sin(en)
        local bn = (math_atan2(px, py) % (2.0 * an)) - an
        local pl = math_sqrt(px * px + py * py)
        local qx = pl * math_cos(bn) - r * acs_x
        local qy = pl * math_abs(math_sin(bn)) - r * acs_y
        local k = clamp(-(qx * ecs_x + qy * ecs_y), 0.0, r * acs_y / max_safe(ecs_y, 1e-6))
        qx, qy = qx + ecs_x * k, qy + ecs_y * k
        local ql = math_sqrt(qx * qx + qy * qy)
        return (qx < 0.0) and -ql or ql
    end

    function sdf.pie(px, py, half_ang, r)
        local ax = math_abs(px)
        local cx, cy = math_sin(half_ang), math_cos(half_ang)
        local l = math_sqrt(ax * ax + py * py) - r
        local dot_c = clamp(ax * cx + py * cy, 0.0, r)
        local mx, my = ax - cx * dot_c, py - cy * dot_c
        local m = math_sqrt(mx * mx + my * my)
        local sgn = (cy * ax - cx * py >= 0.0) and 1.0 or -1.0
        return max_safe(l, m * sgn)
    end

    function sdf.arc(px, py, half_ang, ra, rb)
        local ax = math_abs(px)
        local scx, scy = math_sin(half_ang), math_cos(half_ang)
        if scy * ax > scx * py then
            local kx, ky = ax - scx * ra, py - scy * ra
            return math_sqrt(kx * kx + ky * ky) - rb
        end
        return math_abs(math_sqrt(ax * ax + py * py) - ra) - rb
    end

    -- Supports both full ring(px, py, r, half_thick) AND cut ring(px, py, half_ang, r, thick)
    function sdf.ring(px, py, a, b, c)
        if c == nil then
            return math_abs(math_sqrt(px * px + py * py) - a) - b
        end
        local half_ang, r, th = a, b, c
        local ax = math_abs(px)
        local nx, ny = math_cos(half_ang), math_sin(half_ang)
        local rx = nx * ax - ny * py
        local ry = ny * ax + nx * py
        local len_p = math_sqrt(ax * ax + py * py)
        local d1 = math_abs(len_p - r) - th * 0.5
        local qx = rx
        local qy = max_safe(0.0, math_abs(r - ry) - th * 0.5)
        local d2 = math_sqrt(qx * qx + qy * qy) * ((rx >= 0.0) and 1.0 or -1.0)
        return max_safe(d1, d2)
    end

    -- Exact IQ analytical Ellipse SDF (Cardano cubic)
    function sdf.ellipse(px, py, a, b)
        local ax, ay = math_abs(px), math_abs(py)
        local ea, eb = math_abs(a), math_abs(b)
        if math_abs(ea - eb) <= 1e-6 * max_safe(ea, eb, 1.0) then
            return math_sqrt(ax * ax + ay * ay) - 0.5 * (ea + eb)
        end
        if ax > ay then ax, ay = ay, ax; ea, eb = eb, ea end
        local l = eb * eb - ea * ea
        local m = ea * ax / l; local m2 = m * m
        local n = eb * ay / l; local n2 = n * n
        local c = (m2 + n2 - 1.0) * INV_3; local c3 = c * c * c
        local q = c3 + m2 * n2 * 2.0
        local d = c3 + m2 * n2
        local g = m + m * n2
        local co
        if d < 0.0 then
            local h = math_acos(clamp(q / c3, -1.0, 1.0)) * INV_3
            local s, t = math_cos(h), math_sin(h) * SQRT3
            local rx = math_sqrt(max_safe(-c * (s + t + 2.0) + m2, 0.0))
            local ry = math_sqrt(max_safe(-c * (s - t + 2.0) + m2, 0.0))
            co = (ry + ((l >= 0.0) and rx or -rx) + math_abs(g) / max_safe(rx * ry, 1e-12) - m) * 0.5
        else
            local h = 2.0 * m * n * math_sqrt(d)
            local s = cbrt(q + h)
            local u = cbrt(q - h)
            local rx = -s - u - c * 4.0 + 2.0 * m2
            local ry = (s - u) * SQRT3
            local rm = math_sqrt(rx * rx + ry * ry)
            co = (ry / math_sqrt(max_safe(rm - rx, 1e-12)) + 2.0 * g / max_safe(rm, 1e-12) - m) * 0.5
        end
        co = clamp(co, -1.0, 1.0)
        local rx, ry = ea * co, eb * math_sqrt(max_safe(1.0 - co * co, 0.0))
        local dist = math_sqrt((rx - ax) * (rx - ax) + (ry - ay) * (ry - ay))
        return (ay < ry) and -dist or dist
    end

    function sdf.parabola(px, py, k)
        local ax = math_abs(px)
        local ik = 1.0 / max_safe(math_abs(k), 1e-9)
        local p = ik * (py - 0.5 * ik) * INV_3
        local q = 0.25 * ik * ik * ax
        local h = q * q - p * p * p
        local r = math_sqrt(math_abs(h))
        local x
        if h > 0.0 then
            x = cbrt(q + r) - cbrt(math_abs(q - r)) * ((r - q >= 0.0) and 1.0 or -1.0)
        else
            x = 2.0 * math_cos(math_atan2(r, q) * INV_3) * math_sqrt(max_safe(p, 0.0))
        end
        local dx, dy = ax - x, py - k * x * x
        local dist = math_sqrt(dx * dx + dy * dy)
        return (ax < x) and -dist or dist
    end

    sdf.quad_bezier = sdf.bezier

    function sdf.horseshoe(px, py, half_ang, r, w_len, w_th)
        local cx, cy = math_cos(half_ang), math_sin(half_ang)
        local ax = math_abs(px)
        local l = math_sqrt(ax * ax + py * py)
        local qx = -cx * ax + cy * py
        local qy =  cy * ax + cx * py
        local rx = (qy > 0.0 or qx > 0.0) and qx or (l * ((cx >= 0.0) and -1.0 or 1.0))
        local ry = (qx > 0.0) and qy or l
        rx = rx - (w_len or 0.0)
        ry = math_abs(ry - r) - (w_th or 0.0)
        local ox, oy = max_safe(rx, 0.0), max_safe(ry, 0.0)
        return math_sqrt(ox * ox + oy * oy) + min_safe(0.0, max_safe(rx, ry))
    end

    function sdf.cross(px, py, bx, by, r)
        local ax, ay = math_abs(px), math_abs(py)
        if ay > ax then ax, ay = ay, ax end
        local qx, qy = ax - bx, ay - by
        local k = max_safe(qy, qx)
        local wx, wy
        if k > 0.0 then wx, wy = qx, qy else wx, wy = by - ax, -k end
        local ox, oy = max_safe(wx, 0.0), max_safe(wy, 0.0)
        local d = math_sqrt(ox * ox + oy * oy)
        return ((k > 0.0) and d or -d) + (r or 0.0)
    end

    function sdf.heart(px, py, scale)
        local sc = max_safe(safe_num(scale, 1.0), 1e-6)
        local x, y = math_abs(px / sc), py / sc
        local d
        if y + x > 1.0 then
            local dx, dy = x - 0.25, y - 0.75
            d = math_sqrt(dx * dx + dy * dy) - (math_sqrt(2.0) * 0.25)
        else
            local d1x, d1y = x, y - 1.0
            local m = 0.5 * max_safe(x + y, 0.0)
            local d2x, d2y = x - m, y - m
            local dist = math_sqrt(min_safe(d1x * d1x + d1y * d1y, d2x * d2x + d2y * d2y))
            d = (x - y >= 0.0) and dist or -dist
        end
        return d * sc
    end

    function sdf.egg(px, py, ra, rb)
        local k = SQRT3
        local ax, ay = math_abs(px), py
        local r = ra - rb
        if ay < 0.0 then
            return math_sqrt(ax * ax + ay * ay) - r - rb
        elseif k * (ax + r) < ay then
            local dy = ay - k * r
            return math_sqrt(ax * ax + dy * dy) - rb
        else
            local dx = ax + r
            return math_sqrt(dx * dx + ay * ay) - 2.0 * r - rb
        end
    end

    function sdf.moon(px, py, d, ra, rb)
        local ay = math_abs(py)
        local a = (ra * ra - rb * rb + d * d) / max_safe(2.0 * d, 1e-9)
        local b = math_sqrt(max_safe(ra * ra - a * a, 0.0))
        if d * (px * b - ay * a) > d * d * max_safe(b - ay, 0.0) then
            local dx, dy = px - a, ay - b
            return math_sqrt(dx * dx + dy * dy)
        end
        local d1 = math_sqrt(px * px + ay * ay) - ra
        local d2 = -(math_sqrt((px - d) * (px - d) + ay * ay) - rb)
        return max_safe(d1, d2)
    end

    -- CSG & Domain Operators
    function sdf.op_union(a, b) return min_safe(a, b) end
    function sdf.op_sub(a, b) return max_safe(a, -b) end
    function sdf.op_isect(a, b) return max_safe(a, b) end

    function sdf.op_smin(a, b, k)
        if not (k and k > 1e-7) then
            return min_safe(a, b), (a < b) and 1.0 or 0.0
        end
        local h = max_safe(k - math_abs(a - b), 0.0) / k
        local d = min_safe(a, b) - h * h * k * 0.25
        local w = (a < b) and (1.0 - 0.5 * h) or (0.5 * h)
        return d, w
    end

    function sdf.op_smax(a, b, k)
        local d, w = sdf.op_smin(-a, -b, k)
        return -d, w
    end

    function sdf.op_smin_exp(a, b, k)
        if not (k and k > 1e-7) then return min_safe(a, b) end
        local m = min_safe(a, b)
        local s = math_exp(-k * (a - m)) + math_exp(-k * (b - m))
        return m - math_log(s) / k
    end

    function sdf.op_chamfer_union(a, b, r)
        return min_safe(min_safe(a, b), (a - r + b) * SQRT2_HALF)
    end

    function sdf.op_stairs_union(a, b, r, n)
        local steps = max_safe(safe_num(n, 4.0), 1.0)
        local s = r / steps
        if s <= 1e-9 then return min_safe(a, b) end
        local u = b - r
        return min_safe(min_safe(a, b), 0.5 * (u + a + math_abs(((u - a + s) % (2.0 * s)) - s)))
    end

    function sdf.op_onion(d, th) return math_abs(d) - th end
    function sdf.op_round(d, r) return d - r end

    function sdf.op_repeat(px, py, sx, sy, lx, ly)
        local cx = (sx and sx > 1e-9) and math_floor(px / sx + 0.5) or 0.0
        local cy = (sy and sy > 1e-9) and math_floor(py / sy + 0.5) or 0.0
        if lx ~= nil then cx = clamp(cx, -lx, lx) end
        if ly ~= nil then cy = clamp(cy, -ly, ly) end
        local qx = (sx and sx > 1e-9) and (px - sx * cx) or px
        local qy = (sy and sy > 1e-9) and (py - sy * cy) or py
        return qx, qy, cx, cy
    end

    function sdf.op_repeat_polar(px, py, n)
        local sectors = max_safe(math_floor(safe_num(n, 6) + 0.5), 1)
        local span = TWO_PI / sectors
        local ang = math_atan2(py, px)
        local idx = math_floor(ang / span + 0.5)
        local a = ang - idx * span
        local r = math_sqrt(px * px + py * py)
        return r * math_cos(a), r * math_sin(a), idx
    end

    function sdf.grad2d(fn, px, py, eps)
        local e = max_safe(safe_num(eps, 1e-4), 1e-7)
        local dx = fn(px + e, py) - fn(px - e, py)
        local dy = fn(px, py + e) - fn(px, py - e)
        local l = math_sqrt(dx * dx + dy * dy)
        if l > 1e-12 then return dx / l, dy / l, fn(px, py) end
        return 0.0, 1.0, fn(px, py)
    end
end

-- ============================================================================
-- 22. Kubelka-Munk Spectral Pigment Mixing (B.mixbox), Exact Oklch Cusp Gamut
--     Mapping (B.oklch_gamut_clip), & 2D Premultiplied/W3C Blending (B.blend2d)
-- ============================================================================

do
    -- 22.1 B.mixbox (2-Constant 7-Band Kubelka-Munk RYBW Spectral Pigment Mixing)
    local mixbox = {}
    local WR = { 0.00, 0.00, 0.00, 0.01, 0.14, 0.48, 0.37 }
    local WG = { 0.00, 0.01, 0.18, 0.54, 0.25, 0.02, 0.00 }
    local WB = { 0.34, 0.56, 0.10, 0.00, 0.00, 0.00, 0.00 }
    local K_B = { 0.010, 0.005, 0.22, 0.95, 10.0, 24.0, 28.0 }
    local S_B = { 0.90,  0.98,  0.55, 0.32,  0.08, 0.05, 0.05 }
    local K_Y = { 26.0,  22.0,  0.18, 0.010, 0.004, 0.004, 0.006 }
    local S_Y = { 0.05,  0.06,  0.60, 0.95,  0.98,  0.98,  0.96 }
    local K_R = { 1.20,  14.0,  24.0, 22.0,  3.0,   0.018, 0.006 }
    local S_R = { 0.42,  0.08,  0.05, 0.06,  0.22,  0.92,  0.97 }
    local K_W = 0.001

    local function eval_km(cR, cY, cB, cW)
        local s = cR + cY + cB + cW
        if not (s > 1e-6) then s = 1.0; cR, cY, cB, cW = 0.34, 0.33, 0.33, 0.0 end
        local inv = 1.0 / s
        cR, cY, cB, cW = cR * inv, cY * inv, cB * inv, cW * inv
        local lr, lg, lb = 0.0, 0.0, 0.0
        for i = 1, 7 do
            local K = cR * K_R[i] + cY * K_Y[i] + cB * K_B[i] + cW * K_W
            local S = cR * S_R[i] + cY * S_Y[i] + cB * S_B[i] + cW
            if S < 1e-5 then S = 1e-5 end
            local ks = K / S
            local R = 1.0 + ks - math_sqrt(ks * ks + 2.0 * ks)
            lr = lr + WR[i] * R
            lg = lg + WG[i] * R
            lb = lb + WB[i] * R
        end
        return lr, lg, lb
    end

    local function rgb_to_latent(sr, sg, sb)
        local r, g, b = saturate(safe_num(sr, 0.0)), saturate(safe_num(sg, 0.0)), saturate(safe_num(sb, 0.0))
        local w_s = min_safe(r, g, b)
        local dr, dg, db = r - w_s, g - w_s, b - w_s
        local dg_adj = max_safe(0.0, dg - 0.42 * db)
        local y_rg = min_safe(dr, dg_adj * 1.15)
        local cR = max_safe(0.0, dr - y_rg)
        local rem_g = max_safe(0.0, dg_adj - min_safe(dr, dg_adj))
        local cY = y_rg + rem_g * 0.55
        local cB = db + rem_g * 0.55
        local cW = w_s * w_s * 0.65
        local tot = cR + cY + cB + cW
        if tot < 1e-5 then
            cR, cY, cB, cW = 0.34, 0.33, 0.33, 0.0
        else
            local inv = 1.0 / tot
            cR, cY, cB, cW = cR * inv, cY * inv, cB * inv, cW * inv
        end
        local lr, lg, lb = B.srgb_to_linear(r, g, b)
        local pr, pg, pb = eval_km(cR, cY, cB, cW)
        return cR, cY, cB, cW, lr - pr, lg - pg, lb - pb
    end
    mixbox.rgb_to_latent = rgb_to_latent

    function mixbox.latent_to_rgb(cR, cY, cB, cW, resR, resG, resB)
        local pr, pg, pb = eval_km(cR, cY, cB, cW)
        local sr, sg, sb = B.linear_to_srgb(saturate(pr + (resR or 0.0)),
                                            saturate(pg + (resG or 0.0)),
                                            saturate(pb + (resB or 0.0)))
        return saturate(sr), saturate(sg), saturate(sb)
    end

    function mixbox.mix(r1, g1, b1, r2, g2, b2, t)
        local tt = saturate(safe_num(t, 0.5))
        local om = 1.0 - tt
        local r1c, y1c, b1c, w1c, e1r, e1g, e1b = rgb_to_latent(r1, g1, b1)
        local r2c, y2c, b2c, w2c, e2r, e2g, e2b = rgb_to_latent(r2, g2, b2)
        return mixbox.latent_to_rgb(
            r1c * om + r2c * tt, y1c * om + y2c * tt,
            b1c * om + b2c * tt, w1c * om + w2c * tt,
            e1r * om + e2r * tt, e1g * om + e2g * tt, e1b * om + e2b * tt)
    end

    function mixbox.mix_hex(hex1, hex2, t)
        local r1, g1, b1 = B.hex_to_rgb(hex1)
        local r2, g2, b2 = B.hex_to_rgb(hex2)
        local r, g, b = mixbox.mix(r1, g1, b1, r2, g2, b2, t)
        return B.rgb_to_hex(r, g, b)
    end

    -- Multi-color Kubelka-Munk pigment mix: colors = {{r,g,b}, ...}, weights = {w1, ...}
    function mixbox.mix_n(colors, weights)
        if raw_type(colors) ~= "table" or #colors == 0 then return 0.0, 0.0, 0.0 end
        local n = #colors
        local wsum = 0.0
        local cR, cY, cB, cW, eR, eG, eB = 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0
        for i = 1, n do
            local w = (weights and weights[i] ~= nil) and max_safe(safe_num(weights[i], 0.0), 0.0) or 1.0
            if w > 0.0 then
                local col = colors[i]
                local r, g, b
                if raw_type(col) == "number" then
                    r, g, b = B.hex_to_rgb(col)
                else
                    r, g, b = col[1] or col.r or 0.0, col[2] or col.g or 0.0, col[3] or col.b or 0.0
                end
                local lr, ly, lb, lw, er, eg, eb = rgb_to_latent(r, g, b)
                cR = cR + lr * w; cY = cY + ly * w; cB = cB + lb * w; cW = cW + lw * w
                eR = eR + er * w; eG = eG + eg * w; eB = eB + eb * w
                wsum = wsum + w
            end
        end
        if wsum <= 1e-12 then return 0.0, 0.0, 0.0 end
        local inv = 1.0 / wsum
        return mixbox.latent_to_rgb(cR * inv, cY * inv, cB * inv, cW * inv, eR * inv, eG * inv, eB * inv)
    end

    B.mixbox = mixbox

    -- 22.2 Bjorn Ottosson Exact Oklch Cusp-Intersection Gamut Clipping into sRGB
    local function compute_max_saturation(a, b)
        local k0, k1, k2, k3, k4, wl, wm, ws
        if -1.88170328 * a - 0.80936493 * b > 1.0 then
            k0, k1, k2, k3, k4 =  1.19086277,  1.76576728,  0.59662641,  0.75515197,  0.56771245
            wl, wm, ws =  4.0767416621, -3.3077115913,  0.2309699292
        elseif 1.81444104 * a - 1.19445276 * b > 1.0 then
            k0, k1, k2, k3, k4 =  0.73956515, -0.45954404,  0.08285427,  0.12541070,  0.14503204
            wl, wm, ws = -1.2684380046,  2.6097574011, -0.3413193965
        else
            k0, k1, k2, k3, k4 =  1.35733652, -0.00915799, -1.15130210, -0.50559606,  0.00692167
            wl, wm, ws = -0.0041960863, -0.7034186147,  1.7076147010
        end
        local S = k0 + k1 * a + k2 * b + k3 * a * a + k4 * a * b
        local kl =  0.3963377774 * a + 0.2158037573 * b
        local km = -0.1055613458 * a - 0.0638541728 * b
        local ks = -0.0894841775 * a - 1.2914855480 * b
        -- Unrolled 2-step Halley refinement (zero inner loop for single-trace LuaJIT compilation)
        local l_ = 1.0 + S * kl; local m_ = 1.0 + S * km; local s_ = 1.0 + S * ks
        local f  = wl * (l_*l_*l_) + wm * (m_*m_*m_) + ws * (s_*s_*s_)
        local f1 = wl * (3.0*kl*l_*l_) + wm * (3.0*km*m_*m_) + ws * (3.0*ks*s_*s_)
        local f2 = wl * (6.0*kl*kl*l_) + wm * (6.0*km*km*m_) + ws * (6.0*ks*ks*s_)
        local den = f1 * f1 - 0.5 * f * f2
        if math_abs(den) > 1e-18 then S = S - f * f1 / den end
        l_ = 1.0 + S * kl; m_ = 1.0 + S * km; s_ = 1.0 + S * ks
        f  = wl * (l_*l_*l_) + wm * (m_*m_*m_) + ws * (s_*s_*s_)
        f1 = wl * (3.0*kl*l_*l_) + wm * (3.0*km*m_*m_) + ws * (3.0*ks*s_*s_)
        f2 = wl * (6.0*kl*kl*l_) + wm * (6.0*km*km*m_) + ws * (6.0*ks*ks*s_)
        den = f1 * f1 - 0.5 * f * f2
        if math_abs(den) > 1e-18 then S = S - f * f1 / den end
        return S
    end

    local function find_oklch_cusp(a, b)
        local S_cusp = compute_max_saturation(a, b)
        local r, g, bl = B.oklab_to_linear_rgb(1.0, S_cusp * a, S_cusp * b)
        local L_cusp = cbrt(1.0 / max_safe(r, g, bl, 1e-12))
        return L_cusp, L_cusp * S_cusp
    end

    local function halley_gamut_step(tv, L0, L1, C1, kl, km, ks, l_dt, m_dt, s_dt)
        local L = L0 * (1.0 - tv) + tv * L1
        local C = tv * C1
        local l_ = L + C * kl
        local m_ = L + C * km
        local s_ = L + C * ks
        local l, m, s = l_ * l_ * l_, m_ * m_ * m_, s_ * s_ * s_
        local ldt, mdt, sdt = 3.0 * l_dt * l_ * l_, 3.0 * m_dt * m_ * m_, 3.0 * s_dt * s_ * s_
        local ldt2, mdt2, sdt2 = 6.0 * l_dt * l_dt * l_, 6.0 * m_dt * m_dt * m_, 6.0 * s_dt * s_dt * s_
        local r =  4.0767416621 * l - 3.3077115913 * m + 0.2309699292 * s - 1.0
        local r1 = 4.0767416621 * ldt - 3.3077115913 * mdt + 0.2309699292 * sdt
        local r2 = 4.0767416621 * ldt2 - 3.3077115913 * mdt2 + 0.2309699292 * sdt2
        local dr = r1 * r1 - 0.5 * r * r2
        local u_r = (math_abs(dr) > 1e-18) and (r1 / dr) or 0.0
        local t_r = (u_r >= 0.0) and (-r * u_r) or 1e6
        local g = -1.2684380046 * l + 2.6097574011 * m - 0.3413193965 * s - 1.0
        local g1 = -1.2684380046 * ldt + 2.6097574011 * mdt - 0.3413193965 * sdt
        local g2 = -1.2684380046 * ldt2 + 2.6097574011 * mdt2 - 0.3413193965 * sdt2
        local dg = g1 * g1 - 0.5 * g * g2
        local u_g = (math_abs(dg) > 1e-18) and (g1 / dg) or 0.0
        local t_g = (u_g >= 0.0) and (-g * u_g) or 1e6
        local bl = -0.0041960863 * l - 0.7034186147 * m + 1.7076147010 * s - 1.0
        local b1 = -0.0041960863 * ldt - 0.7034186147 * mdt + 1.7076147010 * sdt
        local b2 = -0.0041960863 * ldt2 - 0.7034186147 * mdt2 + 1.7076147010 * sdt2
        local db = b1 * b1 - 0.5 * bl * b2
        local u_b = (math_abs(db) > 1e-18) and (b1 / db) or 0.0
        local t_b = (u_b >= 0.0) and (-bl * u_b) or 1e6
        return tv + min_safe(t_r, t_g, t_b)
    end

    local function find_gamut_intersection(a, b, L1, C1, L0, cL, cC)
        if ((L1 - L0) * cC - (cL - L0) * C1) <= 0.0 then
            local den = C1 * cL + cC * (L0 - L1)
            return (math_abs(den) > 1e-12) and (cC * L0 / den) or 0.0
        end
        local den = C1 * (cL - 1.0) + cC * (L0 - L1)
        local t = (math_abs(den) > 1e-12) and (cC * (L0 - 1.0) / den) or 0.0
        local dL, dC = L1 - L0, C1
        local kl =  0.3963377774 * a + 0.2158037573 * b
        local km = -0.1055613458 * a - 0.0638541728 * b
        local ks = -0.0894841775 * a - 1.2914855480 * b
        local l_dt = dL + dC * kl
        local m_dt = dL + dC * km
        local s_dt = dL + dC * ks
        t = halley_gamut_step(t, L0, L1, C1, kl, km, ks, l_dt, m_dt, s_dt)
        t = halley_gamut_step(t, L0, L1, C1, kl, km, ks, l_dt, m_dt, s_dt)
        return t
    end

    -- Public exact Oklch gamut mapping into sRGB (returns sr, sg, sb, L_mapped, C_mapped)
    -- mode: "preserve_L" (default), "adaptive" / "soft", "project_cusp", "project_05"
    function B.oklch_gamut_clip(L, C, h, mode)
        local Lv = saturate(safe_num(L, 0.5))
        local Cv = max_safe(safe_num(C, 0.0), 0.0)
        local hv = safe_num(h, 0.0)
        if Cv <= 1e-9 or Lv <= 1e-9 or Lv >= 1.0 - 1e-9 then
            local sr, sg, sb = B.oklab_to_rgb(Lv, 0.0, 0.0)
            return sr, sg, sb, Lv, 0.0
        end
        local a_, b_ = math_cos(hv), math_sin(hv)
        local lr, lg, lb = B.oklab_to_linear_rgb(Lv, Cv * a_, Cv * b_)
        if lr >= -1e-6 and lr <= 1.0 + 1e-6
           and lg >= -1e-6 and lg <= 1.0 + 1e-6
           and lb >= -1e-6 and lb <= 1.0 + 1e-6 then
            local sr, sg, sb = B.linear_to_srgb(saturate(lr), saturate(lg), saturate(lb))
            return saturate(sr), saturate(sg), saturate(sb), Lv, Cv
        end
        local cL, cC = find_oklch_cusp(a_, b_)
        local L0
        if mode == "project_cusp" or mode == 2 then
            L0 = cL
        elseif mode == "project_05" or mode == 1 then
            L0 = 0.5
        elseif mode == "adaptive" or mode == "soft" or mode == 3 then
            local alpha = 0.05
            local Ld = Lv - 0.5
            local e1 = 0.5 + math_abs(Ld) + alpha * Cv
            local L0_ad = 0.5 * (1.0 + ((Ld >= 0.0) and 1.0 or -1.0) * (e1 - math_sqrt(max_safe(e1 * e1 - 2.0 * math_abs(Ld), 0.0))))
            L0 = clamp(L0_ad, 0.0, 1.0)
        else
            L0 = Lv -- exact constant-lightness hard cusp clip
        end
        local t = saturate(find_gamut_intersection(a_, b_, Lv, Cv, L0, cL, cC))
        local Lo = L0 * (1.0 - t) + t * Lv
        local Co = t * Cv
        local mr, mg, mb = B.oklab_to_linear_rgb(Lo, Co * a_, Co * b_)
        local sr, sg, sb = B.linear_to_srgb(saturate(mr), saturate(mg), saturate(mb))
        return saturate(sr), saturate(sg), saturate(sb), Lo, Co
    end

    -- 22.3 B.blend2d (Exact Premultiplied Linear Porter-Duff + W3C / Oklab / Spectral)
    local blend2d = {}

    function blend2d.clear() return 0.0, 0.0, 0.0, 0.0 end
    function blend2d.src(sr, sg, sb, sa) return sr, sg, sb, sa end
    function blend2d.dst(_, _, _, _, dr, dg, db, da) return dr, dg, db, da end
    function blend2d.src_over(sr, sg, sb, sa, dr, dg, db, da)
        local om = 1.0 - sa
        return sr + dr * om, sg + dg * om, sb + db * om, sa + da * om
    end
    function blend2d.dst_over(sr, sg, sb, sa, dr, dg, db, da)
        local om = 1.0 - da
        return dr + sr * om, dg + sg * om, db + sb * om, da + sa * om
    end
    function blend2d.src_in(sr, sg, sb, sa, _, _, _, da)
        return sr * da, sg * da, sb * da, sa * da
    end
    function blend2d.dst_in(_, _, _, sa, dr, dg, db, da)
        return dr * sa, dg * sa, db * sa, da * sa
    end
    function blend2d.src_out(sr, sg, sb, sa, _, _, _, da)
        local om = 1.0 - da
        return sr * om, sg * om, sb * om, sa * om
    end
    function blend2d.dst_out(_, _, _, sa, dr, dg, db, da)
        local om = 1.0 - sa
        return dr * om, dg * om, db * om, da * om
    end
    function blend2d.src_atop(sr, sg, sb, sa, dr, dg, db, da)
        local om = 1.0 - sa
        return sr * da + dr * om, sg * da + dg * om, sb * da + db * om, da
    end
    function blend2d.dst_atop(sr, sg, sb, sa, dr, dg, db, da)
        local om = 1.0 - da
        return dr * sa + sr * om, dg * sa + sg * om, db * sa + sb * om, sa
    end
    function blend2d.xor(sr, sg, sb, sa, dr, dg, db, da)
        local omd, oms = 1.0 - da, 1.0 - sa
        return sr * omd + dr * oms, sg * omd + dg * oms, sb * omd + db * oms, sa * omd + da * oms
    end

    local PD_OPS = {
        clear = blend2d.clear, src = blend2d.src, dst = blend2d.dst,
        src_over = blend2d.src_over, dst_over = blend2d.dst_over,
        src_in = blend2d.src_in, dst_in = blend2d.dst_in,
        src_out = blend2d.src_out, dst_out = blend2d.dst_out,
        src_atop = blend2d.src_atop, dst_atop = blend2d.dst_atop, xor = blend2d.xor,
    }

    function blend2d.porter_duff(op, sr, sg, sb, sa, dr, dg, db, da)
        local fn = PD_OPS[op] or blend2d.src_over
        return fn(sr, sg, sb, sa, dr, dg, db, da)
    end

    local function ch_overlay(s, d) return (d < 0.5) and (2.0 * s * d) or (1.0 - 2.0 * (1.0 - s) * (1.0 - d)) end
    local function ch_soft_light(s, d)
        if s <= 0.5 then return d - (1.0 - 2.0 * s) * d * (1.0 - d) end
        local g = (d <= 0.25) and (((16.0 * d - 12.0) * d + 4.0) * d) or math_sqrt(max_safe(d, 0.0))
        return d + (2.0 * s - 1.0) * (g - d)
    end
    local function ch_color_dodge(s, d)
        if d <= 0.0 then return 0.0 end
        if s >= 1.0 then return 1.0 end
        return min_safe(1.0, d / max_safe(1.0 - s, 1e-6))
    end
    local function ch_color_burn(s, d)
        if d >= 1.0 then return 1.0 end
        if s <= 0.0 then return 0.0 end
        return 1.0 - min_safe(1.0, (1.0 - d) / max_safe(s, 1e-6))
    end

    function blend2d.blend_rgb(mode, sr, sg, sb, dr, dg, db)
        if mode == "multiply" then return sr * dr, sg * dg, sb * db
        elseif mode == "screen" then return sr + dr - sr * dr, sg + dg - sg * dg, sb + db - sb * db
        elseif mode == "overlay" then return ch_overlay(sr, dr), ch_overlay(sg, dg), ch_overlay(sb, db)
        elseif mode == "hard_light" then return ch_overlay(dr, sr), ch_overlay(dg, sg), ch_overlay(db, sb)
        elseif mode == "soft_light" then return ch_soft_light(sr, dr), ch_soft_light(sg, dg), ch_soft_light(sb, db)
        elseif mode == "darken" then return min_safe(sr, dr), min_safe(sg, dg), min_safe(sb, db)
        elseif mode == "lighten" then return max_safe(sr, dr), max_safe(sg, dg), max_safe(sb, db)
        elseif mode == "color_dodge" then return ch_color_dodge(sr, dr), ch_color_dodge(sg, dg), ch_color_dodge(sb, db)
        elseif mode == "color_burn" then return ch_color_burn(sr, dr), ch_color_burn(sg, dg), ch_color_burn(sb, db)
        elseif mode == "difference" then return math_abs(dr - sr), math_abs(dg - sg), math_abs(db - sb)
        elseif mode == "exclusion" then return dr + sr - 2.0 * dr * sr, dg + sg - 2.0 * dg * sg, db + sb - 2.0 * db * sb
        elseif mode == "add" or mode == "linear_dodge" then return sr + dr, sg + dg, sb + db
        elseif mode == "linear_burn" then return max_safe(0.0, sr + dr - 1.0), max_safe(0.0, sg + dg - 1.0), max_safe(0.0, sb + db - 1.0)
        elseif mode == "oklab" then return B.oklab_lerp(dr, dg, db, sr, sg, sb, 0.5)
        elseif mode == "spectral" or mode == "mixbox" then return mixbox.mix(dr, dg, db, sr, sg, sb, 0.5)
        end
        return sr, sg, sb
    end

    -- Full W3C Compositing & Blending Level 1 formula on premultiplied RGBA
    function blend2d.composite(mode, sr, sg, sb, sa, dr, dg, db, da, opacity)
        local op = (opacity ~= nil) and saturate(safe_num(opacity, 1.0)) or 1.0
        local sa_e = saturate(sa) * op
        local da_e = saturate(da)
        local psr, psg, psb = sr * op, sg * op, sb * op
        if mode == nil or mode == "normal" or mode == "src_over" then
            if sa_e <= 1e-9 then return dr, dg, db, da_e end
            return blend2d.src_over(psr, psg, psb, sa_e, dr, dg, db, da_e)
        end
        if PD_OPS[mode] then
            return PD_OPS[mode](psr, psg, psb, sa_e, dr, dg, db, da_e)
        end
        if sa_e <= 1e-9 then return dr, dg, db, da_e end
        local usr, usg, usb = psr / sa_e, psg / sa_e, psb / sa_e
        local udr = (da_e > 1e-9) and (dr / da_e) or 0.0
        local udg = (da_e > 1e-9) and (dg / da_e) or 0.0
        local udb = (da_e > 1e-9) and (db / da_e) or 0.0
        local br, bg, bb
        if mode == "oklab" then
            br, bg, bb = B.oklab_lerp(udr, udg, udb, usr, usg, usb, sa_e)
            return br * (sa_e + da_e * (1.0 - sa_e)), bg * (sa_e + da_e * (1.0 - sa_e)), bb * (sa_e + da_e * (1.0 - sa_e)), sa_e + da_e * (1.0 - sa_e)
        elseif mode == "spectral" or mode == "mixbox" then
            br, bg, bb = mixbox.mix(udr, udg, udb, usr, usg, usb, sa_e)
            local oa = sa_e + da_e * (1.0 - sa_e)
            return br * oa, bg * oa, bb * oa, oa
        end
        br, bg, bb = blend2d.blend_rgb(mode, usr, usg, usb, udr, udg, udb)
        local oa = sa_e + da_e * (1.0 - sa_e)
        local r = (1.0 - da_e) * psr + (1.0 - sa_e) * dr + sa_e * da_e * br
        local g = (1.0 - da_e) * psg + (1.0 - sa_e) * dg + sa_e * da_e * bg
        local b = (1.0 - da_e) * psb + (1.0 - sa_e) * db + sa_e * da_e * bb
        return r, g, b, oa
    end

    B.blend2d = blend2d
end

-- ============================================================================
-- 23. 2D Automatic Motion-Graphics Layout Engine (B.layout2d)

do
    local layout2d = {}

    local function read_padding(p)
        if raw_type(p) == "number" then return p, p, p, p end
        if raw_type(p) == "table" then
            local t = safe_num(p.top or p.y or p[1], 0.0)
            local r = safe_num(p.right or p.x or p[2] or t, 0.0)
            local b = safe_num(p.bottom or p.y or p[3] or t, 0.0)
            local l = safe_num(p.left or p.x or p[4] or r, 0.0)
            return t, r, b, l
        end
        return 0.0, 0.0, 0.0, 0.0
    end

    local function pick_axis(cond, a, b)
        if cond then return a else return b end
    end

    -- 2D Flexbox Solver (row/col, justify, align, gap, grow/shrink, wrap)
    function layout2d.flex(container, items, opts)
        if raw_type(items) ~= "table" or #items == 0 then return {} end
        opts = opts or {}
        local dir = opts.direction or "row"
        local is_row = (dir == "row" or dir == "row_reverse")
        local is_rev = (dir == "row_reverse" or dir == "col_reverse" or dir == "column_reverse")
        local justify = opts.justify or "start"
        local align = opts.align or "start"
        local wrap = (opts.wrap == true)
        local gap = safe_num(opts.gap, 0.0)
        local gap_m = safe_num(opts.gap_main ~= nil and opts.gap_main or pick_axis(is_row, opts.col_gap, opts.row_gap), gap)
        local gap_c = safe_num(opts.gap_cross ~= nil and opts.gap_cross or pick_axis(is_row, opts.row_gap, opts.col_gap), gap)
        local pt, pr, pb, pl = read_padding(opts.padding)

        local cx = safe_num(container and container.x, 0.0) + pl
        local cy = safe_num(container and container.y, 0.0) + pt
        local cw = max_safe(0.0, safe_num(container and container.w, 100.0) - pl - pr)
        local ch = max_safe(0.0, safe_num(container and container.h, 100.0) - pt - pb)
        local main_cap  = is_row and cw or ch
        local cross_cap = is_row and ch or cw

        local n = #items
        local lines = {}
        local cur_line, cur_len = {}, 0.0
        for i = 1, n do
            local it = items[i] or {}
            local mw = max_safe(0.0, safe_num(it.basis ~= nil and it.basis or pick_axis(is_row, it.w, it.h), 0.0))
            local cw_i = max_safe(0.0, safe_num(pick_axis(is_row, it.h, it.w), 0.0))
            local add_gap = (#cur_line > 0) and gap_m or 0.0
            if wrap and #cur_line > 0 and (cur_len + add_gap + mw > main_cap + 1e-6) then
                lines[#lines + 1] = cur_line
                cur_line = {}
                cur_len = 0.0
                add_gap = 0.0
            end
            cur_line[#cur_line + 1] = {
                idx = i, item = it, main = mw, cross = cw_i,
                grow = max_safe(safe_num(it.grow, 0.0), 0.0),
                shrink = max_safe(safe_num(it.shrink, 1.0), 0.0),
                min_m = max_safe(safe_num(pick_axis(is_row, it.min_w, it.min_h), 0.0), 0.0),
                max_m = safe_num(pick_axis(is_row, it.max_w, it.max_h), 1e12),
                min_c = max_safe(safe_num(pick_axis(is_row, it.min_h, it.min_w), 0.0), 0.0),
                max_c = safe_num(pick_axis(is_row, it.max_h, it.max_w), 1e12),
            }
            cur_len = cur_len + add_gap + mw
        end
        if #cur_line > 0 then lines[#lines + 1] = cur_line end

        local line_cross = {}
        local total_cross = 0.0
        for li = 1, #lines do
            local ln = lines[li]
            local max_c = 0.0
            for j = 1, #ln do
                if ln[j].cross > max_c then max_c = ln[j].cross end
            end
            if #lines == 1 and (align == "stretch" or max_c == 0.0) then
                max_c = cross_cap
            end
            line_cross[li] = max_c
            total_cross = total_cross + max_c
        end
        if #lines > 1 then total_cross = total_cross + gap_c * (#lines - 1) end

        local cross_cursor = 0.0
        local cross_extra_gap = gap_c
        local ac = opts.align_content or "start"
        if #lines > 1 and cross_cap > total_cross then
            local free_c = cross_cap - total_cross
            if ac == "center" then cross_cursor = free_c * 0.5
            elseif ac == "end" then cross_cursor = free_c
            elseif ac == "space_between" then cross_extra_gap = gap_c + free_c / (#lines - 1)
            elseif ac == "stretch" then
                local add_each = free_c / #lines
                for li = 1, #lines do line_cross[li] = line_cross[li] + add_each end
            end
        elseif #lines == 1 then
            line_cross[1] = cross_cap
        end

        local out = {}
        for li = 1, #lines do
            local ln = lines[li]
            local k = #ln
            local sum_m = gap_m * max_safe(0, k - 1)
            local sum_grow, sum_shrink = 0.0, 0.0
            for j = 1, k do
                sum_m = sum_m + ln[j].main
                sum_grow = sum_grow + ln[j].grow
                sum_shrink = sum_shrink + ln[j].shrink * max_safe(ln[j].main, 1.0)
            end
            local free_m = main_cap - sum_m
            if free_m > 1e-6 and sum_grow > 1e-9 then
                for j = 1, k do
                    if ln[j].grow > 0.0 then
                        ln[j].main = clamp(ln[j].main + free_m * (ln[j].grow / sum_grow), ln[j].min_m, ln[j].max_m)
                    end
                end
            elseif free_m < -1e-6 and sum_shrink > 1e-9 then
                for j = 1, k do
                    local wf = ln[j].shrink * max_safe(ln[j].main, 1.0)
                    if wf > 0.0 then
                        ln[j].main = clamp(ln[j].main + free_m * (wf / sum_shrink), ln[j].min_m, ln[j].max_m)
                    end
                end
            end

            -- Recompute exact used main length after grow/shrink clamping
            local used_m = gap_m * max_safe(0, k - 1)
            for j = 1, k do used_m = used_m + ln[j].main end
            local rem_m = max_safe(0.0, main_cap - used_m)
            local main_pos = 0.0
            local step_gap = gap_m
            if justify == "center" then main_pos = rem_m * 0.5
            elseif justify == "end" then main_pos = rem_m
            elseif justify == "space_between" and k > 1 then step_gap = gap_m + rem_m / (k - 1)
            elseif justify == "space_around" and k > 0 then
                local slot = rem_m / k; main_pos = slot * 0.5; step_gap = gap_m + slot
            elseif justify == "space_evenly" and k > 0 then
                local slot = rem_m / (k + 1); main_pos = slot; step_gap = gap_m + slot
            end

            local lc = line_cross[li]
            for jj = 1, k do
                local e = ln[is_rev and (k - jj + 1) or jj]
                local a_self = e.item.align_self or align
                local c_sz = e.cross
                local c_off = 0.0
                if a_self == "stretch" then
                    c_sz = clamp(lc, e.min_c, e.max_c)
                elseif a_self == "center" then
                    c_off = (lc - c_sz) * 0.5
                elseif a_self == "end" then
                    c_off = lc - c_sz
                end
                local rx, ry, rw, rh
                if is_row then
                    rx, ry, rw, rh = cx + main_pos, cy + cross_cursor + c_off, e.main, c_sz
                else
                    rx, ry, rw, rh = cx + cross_cursor + c_off, cy + main_pos, c_sz, e.main
                end
                out[e.idx] = { x = rx, y = ry, w = rw, h = rh }
                main_pos = main_pos + e.main + step_gap
            end
            cross_cursor = cross_cursor + lc + cross_extra_gap
        end
        return out
    end

    -- 2D Grid Solver (fixed px + fractional "fr" tracks, spans, gaps, padding)
    local function solve_tracks(spec, count_fallback, avail, gap)
        local n, fixed, fr = 0, {}, {}
        if raw_type(spec) == "table" and #spec > 0 then
            n = #spec
            for i = 1, n do
                local v = spec[i]
                if raw_type(v) == "number" then
                    fixed[i] = max_safe(v, 0.0); fr[i] = 0.0
                elseif raw_type(v) == "string" then
                    local num = tonumber(v:match("^([%d%.]+)%s*fr$"))
                    if num then fixed[i] = 0.0; fr[i] = max_safe(num, 0.0)
                    else fixed[i] = max_safe(tonumber(v) or 0.0, 0.0); fr[i] = 0.0 end
                else
                    fixed[i] = 0.0; fr[i] = 1.0
                end
            end
        else
            n = max_safe(math_floor(safe_num(spec or count_fallback, 1)), 1)
            for i = 1, n do fixed[i] = 0.0; fr[i] = 1.0 end
        end
        local used, sum_fr = gap * max_safe(0, n - 1), 0.0
        for i = 1, n do used = used + fixed[i]; sum_fr = sum_fr + fr[i] end
        local free = max_safe(0.0, avail - used)
        local sizes, pos = {}, {}
        local cur = 0.0
        for i = 1, n do
            local sz = fixed[i] + ((sum_fr > 1e-9 and fr[i] > 0.0) and (free * fr[i] / sum_fr) or 0.0)
            pos[i] = cur; sizes[i] = sz
            cur = cur + sz + gap
        end
        return n, pos, sizes
    end

    function layout2d.grid(container, items, opts)
        if raw_type(items) ~= "table" or #items == 0 then return {} end
        opts = opts or {}
        local gap = safe_num(opts.gap, 0.0)
        local cg = safe_num(opts.col_gap, gap)
        local rg = safe_num(opts.row_gap, gap)
        local pt, pr, pb, pl = read_padding(opts.padding)
        local cx = safe_num(container and container.x, 0.0) + pl
        local cy = safe_num(container and container.y, 0.0) + pt
        local cw = max_safe(0.0, safe_num(container and container.w, 100.0) - pl - pr)
        local ch = max_safe(0.0, safe_num(container and container.h, 100.0) - pt - pb)

        local n = #items
        local ncols, col_x, col_w = solve_tracks(opts.cols, math_ceil(math_sqrt(n)), cw, cg)
        -- Auto-place items with span occupancy grid
        local occ = {}
        local placements, max_row = {}, 1
        local cur_r, cur_c = 1, 1
        for i = 1, n do
            local it = items[i] or {}
            local cs = math_floor(clamp(safe_num(it.col_span, 1), 1, ncols))
            local rs = max_safe(math_floor(safe_num(it.row_span, 1)), 1)
            local placed = false
            while not placed do
                if cur_c + cs - 1 > ncols then cur_c = 1; cur_r = cur_r + 1 end
                local ok = true
                for dr = 0, rs - 1 do
                    for dc = 0, cs - 1 do
                        if occ[(cur_r + dr) * 1024 + (cur_c + dc)] then ok = false; break end
                    end
                    if not ok then break end
                end
                if ok then
                    for dr = 0, rs - 1 do
                        for dc = 0, cs - 1 do occ[(cur_r + dr) * 1024 + (cur_c + dc)] = true end
                    end
                    placements[i] = { r = cur_r, c = cur_c, rs = rs, cs = cs, item = it }
                    if cur_r + rs - 1 > max_row then max_row = cur_r + rs - 1 end
                    cur_c = cur_c + cs
                    placed = true
                else
                    cur_c = cur_c + 1
                end
            end
        end
        local _, row_y, row_h = solve_tracks(opts.rows, max_row, ch, rg)
        local out = {}
        for i = 1, n do
            local pl_i = placements[i]
            local x0 = cx + col_x[pl_i.c]
            local y0 = cy + (row_y[pl_i.r] or 0.0)
            local w = 0.0
            for dc = 0, pl_i.cs - 1 do w = w + col_w[pl_i.c + dc] end
            w = w + cg * (pl_i.cs - 1)
            local h = 0.0
            for dr = 0, pl_i.rs - 1 do h = h + (row_h[pl_i.r + dr] or 0.0) end
            h = h + rg * (pl_i.rs - 1)
            out[i] = { x = x0, y = y0, w = w, h = h }
        end
        return out
    end

    -- 2D Anchor & Edge-Constraint Layout Solver (Figma/AE/Unity style)
    function layout2d.anchor(container, items)
        if raw_type(items) ~= "table" or #items == 0 then return {} end
        local cx = safe_num(container and container.x, 0.0)
        local cy = safe_num(container and container.y, 0.0)
        local cw = max_safe(0.0, safe_num(container and container.w, 100.0))
        local ch = max_safe(0.0, safe_num(container and container.h, 100.0))
        local out = {}
        for i = 1, #items do
            local it = items[i] or {}
            local rx, ry, rw, rh = cx, cy, cw, ch
            if it.ref and out[it.ref] then
                local rf = out[it.ref]
                rx, ry, rw, rh = rf.x, rf.y, rf.w, rf.h
            end
            local x, y, w, h
            if it.left ~= nil and it.right ~= nil then
                x = rx + safe_num(it.left, 0.0)
                w = max_safe(0.0, rw - safe_num(it.left, 0.0) - safe_num(it.right, 0.0))
            elseif it.left ~= nil then
                w = max_safe(0.0, safe_num(it.w, 0.0))
                x = rx + safe_num(it.left, 0.0)
            elseif it.right ~= nil then
                w = max_safe(0.0, safe_num(it.w, 0.0))
                x = rx + rw - safe_num(it.right, 0.0) - w
            else
                w = it.stretch_x and rw or max_safe(0.0, safe_num(it.w, 0.0))
                local ax = safe_num(it.ax, 0.5)
                local px = safe_num(it.px, ax)
                x = rx + rw * ax - w * px + safe_num(it.ox, 0.0)
            end
            if it.top ~= nil and it.bottom ~= nil then
                y = ry + safe_num(it.top, 0.0)
                h = max_safe(0.0, rh - safe_num(it.top, 0.0) - safe_num(it.bottom, 0.0))
            elseif it.top ~= nil then
                h = max_safe(0.0, safe_num(it.h, 0.0))
                y = ry + safe_num(it.top, 0.0)
            elseif it.bottom ~= nil then
                h = max_safe(0.0, safe_num(it.h, 0.0))
                y = ry + rh - safe_num(it.bottom, 0.0) - h
            else
                h = it.stretch_y and rh or max_safe(0.0, safe_num(it.h, 0.0))
                local ay = safe_num(it.ay, 0.5)
                local py = safe_num(it.py, ay)
                y = ry + rh * ay - h * py + safe_num(it.oy, 0.0)
            end
            if it.edge == "right" and it.ref and out[it.ref] then
                x = rx + rw + safe_num(it.gap, 0.0)
            elseif it.edge == "left" and it.ref and out[it.ref] then
                x = rx - w - safe_num(it.gap, 0.0)
            elseif it.edge == "bottom" and it.ref and out[it.ref] then
                y = ry + rh + safe_num(it.gap, 0.0)
            elseif it.edge == "top" and it.ref and out[it.ref] then
                y = ry - h - safe_num(it.gap, 0.0)
            end
            out[i] = { x = x, y = y, w = w, h = h }
        end
        return out
    end

    B.layout2d = layout2d
end

-- ============================================================================
-- 24. Exact 2D Visibility Polygon, Multi-Scale Truchet, Penrose P2/P3 Tiling
--     & Secondary-Motion MG Helpers (B.geom2d_extra)
-- ============================================================================

do
    local geom2d_extra = {}

    local function read_seg(s)
        if raw_type(s[1]) == "table" then
            return safe_num(s[1][1] or s[1].x, 0.0), safe_num(s[1][2] or s[1].y, 0.0),
                   safe_num(s[2][1] or s[2].x, 0.0), safe_num(s[2][2] or s[2].y, 0.0)
        end
        return safe_num(s[1], 0.0), safe_num(s[2], 0.0), safe_num(s[3], 0.0), safe_num(s[4], 0.0)
    end

    -- Exact 2D Visibility Polygon from origin (ox, oy) given obstacle segments
    -- segments: {{x1,y1, x2,y2}, ...} or {{{x1,y1},{x2,y2}}, ...}
    -- max_radius: optional bounding box half-extent around origin (ensures closed visibility hull)
    function geom2d_extra.visibility_poly(ox, oy, segments, max_radius)
        local x0, y0 = safe_num(ox, 0.0), safe_num(oy, 0.0)
        local sx1, sy1, sx2, sy2, sn = {}, {}, {}, {}, 0
        local max_d = 0.0
        if raw_type(segments) == "table" then
            for i = 1, #segments do
                local ax, ay, bx, by = read_seg(segments[i])
                if (bx - ax) * (bx - ax) + (by - ay) * (by - ay) > 1e-12 then
                    sn = sn + 1
                    sx1[sn], sy1[sn], sx2[sn], sy2[sn] = ax, ay, bx, by
                    local da = math_max(math_abs(ax - x0), math_abs(ay - y0))
                    local db = math_max(math_abs(bx - x0), math_abs(by - y0))
                    if da > max_d then max_d = da end
                    if db > max_d then max_d = db end
                end
            end
        end
        local R = (max_radius ~= nil) and max_safe(safe_num(max_radius, 1000.0), 1e-3) or max_safe(max_d * 2.0 + 100.0, 1000.0)
        local b_segs = {
            { x0 - R, y0 - R, x0 + R, y0 - R },
            { x0 + R, y0 - R, x0 + R, y0 + R },
            { x0 + R, y0 + R, x0 - R, y0 + R },
            { x0 - R, y0 + R, x0 - R, y0 - R },
        }
        for i = 1, 4 do
            sn = sn + 1
            sx1[sn], sy1[sn], sx2[sn], sy2[sn] = b_segs[i][1], b_segs[i][2], b_segs[i][3], b_segs[i][4]
        end

        -- Collect unique endpoint + segment-intersection ray angles
        local angles, an = {}, 0
        local function push_pt(px, py)
            local a = math_atan2(py - y0, px - x0)
            an = an + 1; angles[an] = a - 1e-5
            an = an + 1; angles[an] = a
            an = an + 1; angles[an] = a + 1e-5
        end
        for i = 1, sn do
            push_pt(sx1[i], sy1[i])
            push_pt(sx2[i], sy2[i])
        end
        -- Include segment-segment crossings so intersecting walls never leak light
        if sn <= 256 then
            for i = 1, sn - 1 do
                local ax, ay, bx, by = sx1[i], sy1[i], sx2[i], sy2[i]
                local dax, day = bx - ax, by - ay
                for j = i + 1, sn do
                    local cx, cy, dx, dy = sx1[j], sy1[j], sx2[j], sy2[j]
                    local dcx, dcy = dx - cx, dy - cy
                    local den = dax * dcy - day * dcx
                    if math_abs(den) > 1e-12 then
                        local rx, ry = cx - ax, cy - ay
                        local t = (rx * dcy - ry * dcx) / den
                        local u = (rx * day - ry * dax) / den
                        if t > 1e-7 and t < 1.0 - 1e-7 and u > 1e-7 and u < 1.0 - 1e-7 then
                            push_pt(ax + dax * t, ay + day * t)
                        end
                    end
                end
            end
        end

        tbl_sort(angles)
        local hits, hn = {}, 0
        local prev_ang = -1e9
        for k = 1, an do
            local ang = angles[k]
            if ang - prev_ang > 1e-7 then
                prev_ang = ang
                local rdx, rdy = math_cos(ang), math_sin(ang)
                local best_t = math_huge
                for i = 1, sn do
                    local ax, ay = sx1[i] - x0, sy1[i] - y0
                    local ex, ey = sx2[i] - sx1[i], sy2[i] - sy1[i]
                    local den = rdx * ey - rdy * ex
                    if math_abs(den) > 1e-12 then
                        local t = (ax * ey - ay * ex) / den
                        local u = (ax * rdy - ay * rdx) / den
                        if t >= 0.0 and t < best_t and u >= -1e-7 and u <= 1.0 + 1e-7 then
                            best_t = t
                        end
                    end
                end
                if best_t < math_huge then
                    local hx, hy = x0 + rdx * best_t, y0 + rdy * best_t
                    if hn == 0 or (hx - hits[hn][1]) * (hx - hits[hn][1]) + (hy - hits[hn][2]) * (hy - hits[hn][2]) > 1e-6 then
                        hn = hn + 1
                        hits[hn] = { hx, hy }
                    end
                end
            end
        end
        if hn > 2 and (hits[hn][1] - hits[1][1]) * (hits[hn][1] - hits[1][1]) + (hits[hn][2] - hits[1][2]) * (hits[hn][2] - hits[1][2]) <= 1e-6 then
            hits[hn] = nil
        end
        return hits
    end

    -- Multi-Scale Carlson Truchet Tiling (deterministic quadtree with guaranteed parity continuity)
    local function hash_u01(x, y, lvl, seed)
        local h = math_sin(x * 12.9898 + y * 78.233 + lvl * 37.719 + seed * 19.193) * 43758.5453123
        return h - math_floor(h)
    end

    function geom2d_extra.truchet_multiscale(x0, y0, size, max_depth, seed, split_prob)
        local bx, by = safe_num(x0, 0.0), safe_num(y0, 0.0)
        local sz = max_safe(safe_num(size, 256.0), 1e-3)
        local md = math_floor(clamp(safe_num(max_depth, 3), 0, 6))
        local sd = safe_num(seed, 42.0)
        local prob = clamp(safe_num(split_prob, 0.55), 0.0, 1.0)
        local tiles, tn = {}, 0
        local function rec(x, y, s, depth, ix, iy)
            local r = hash_u01(ix, iy, depth, sd)
            if depth < md and (depth == 0 or r < prob) then
                local hs = s * 0.5
                rec(x,      y,      hs, depth + 1, ix * 2,     iy * 2)
                rec(x + hs, y,      hs, depth + 1, ix * 2 + 1, iy * 2)
                rec(x,      y + hs, hs, depth + 1, ix * 2,     iy * 2 + 1)
                rec(x + hs, y + hs, hs, depth + 1, ix * 2 + 1, iy * 2 + 1)
            else
                local m_r = hash_u01(ix + 13, iy + 29, depth + 7, sd)
                local rot = math_floor(hash_u01(ix + 5, iy + 11, depth + 3, sd) * 4.0) % 4
                local motif = (m_r < 0.55) and "arcs" or ((m_r < 0.78) and "cross" or ((m_r < 0.90) and "bars" or "fslash"))
                tn = tn + 1
                tiles[tn] = {
                    x = x, y = y, size = s, level = depth,
                    motif = motif, rot = rot, parity = (depth % 2),
                }
            end
        end
        rec(bx, by, sz, 0, 0, 0)
        return tiles
    end

    -- Exact Penrose P3 (Rhombus) & P2 (Kite/Dart) Aperiodic Tiling via Robinson Triangle Deflation
    function geom2d_extra.penrose_tiling(mode, radius, subdivisions)
        local is_p2 = (mode == "P2" or mode == "p2" or mode == "kite_dart")
        local R = max_safe(safe_num(radius, 200.0), 1.0)
        local subs = math_floor(clamp(safe_num(subdivisions, 4), 0, 7))
        local inv_phi = 1.0 / PHI
        -- Build 10-triangle wheel: { kind (0=acute/thin, 1=obtuse/thick), ax,ay, bx,by, cx,cy }
        local tris = {}
        for i = 0, 9 do
            local a1 = (2 * i - 1) * PI / 10.0
            local a2 = (2 * i + 1) * PI / 10.0
            local bx, by = R * math_cos(a1), R * math_sin(a1)
            local cx, cy = R * math_cos(a2), R * math_sin(a2)
            if (i % 2) == 0 then bx, by, cx, cy = cx, cy, bx, by end
            tris[i + 1] = { 0, 0.0, 0.0, bx, by, cx, cy }
        end
        for _ = 1, subs do
            local nxt, nn = {}, 0
            for i = 1, #tris do
                local t = tris[i]
                local k, ax, ay, bx, by, cx, cy = t[1], t[2], t[3], t[4], t[5], t[6], t[7]
                if not is_p2 then
                    -- P3 Rhombus deflation
                    if k == 0 then
                        local px = ax + (bx - ax) * inv_phi
                        local py = ay + (by - ay) * inv_phi
                        nn = nn + 1; nxt[nn] = { 0, cx, cy, px, py, bx, by }
                        nn = nn + 1; nxt[nn] = { 1, px, py, cx, cy, ax, ay }
                    else
                        local qx = bx + (ax - bx) * inv_phi
                        local qy = by + (ay - by) * inv_phi
                        local rx = bx + (cx - bx) * inv_phi
                        local ry = by + (cy - by) * inv_phi
                        nn = nn + 1; nxt[nn] = { 1, rx, ry, cx, cy, ax, ay }
                        nn = nn + 1; nxt[nn] = { 1, qx, qy, rx, ry, bx, by }
                        nn = nn + 1; nxt[nn] = { 0, rx, ry, qx, qy, ax, ay }
                    end
                else
                    -- P2 Kite/Dart deflation
                    if k == 0 then
                        local qx = ax + (bx - ax) * inv_phi
                        local qy = ay + (by - ay) * inv_phi
                        local rx = bx + (cx - bx) * inv_phi
                        local ry = by + (cy - by) * inv_phi
                        nn = nn + 1; nxt[nn] = { 1, rx, ry, qx, qy, bx, by }
                        nn = nn + 1; nxt[nn] = { 0, qx, qy, ax, ay, rx, ry }
                        nn = nn + 1; nxt[nn] = { 0, cx, cy, ax, ay, rx, ry }
                    else
                        local px = cx + (ax - cx) * inv_phi
                        local py = cy + (ay - cy) * inv_phi
                        nn = nn + 1; nxt[nn] = { 1, bx, by, px, py, ax, ay }
                        nn = nn + 1; nxt[nn] = { 0, px, py, cx, cy, bx, by }
                    end
                end
            end
            tris = nxt
        end
        -- Pair half-triangles across their mirror edge (A-C for P3, B-C or A-B for P2) into 4-vertex quads
        local buckets, out, on = {}, {}, 0
        local function key_edge(x1, y1, x2, y2)
            local mx = math_floor((x1 + x2) * 500.0 + 0.5)
            local my = math_floor((y1 + y2) * 500.0 + 0.5)
            return mx * 10000003 + my
        end
        for i = 1, #tris do
            local t = tris[i]
            local k, ax, ay, bx, by, cx, cy = t[1], t[2], t[3], t[4], t[5], t[6], t[7]
            local ek = is_p2 and key_edge(ax, ay, bx, by) or key_edge(bx, by, cx, cy)
            local mate = buckets[ek]
            if mate and mate[1] == k then
                buckets[ek] = nil
                local verts
                if not is_p2 then
                    verts = { { ax, ay }, { bx, by }, { mate[2], mate[3] }, { cx, cy } }
                else
                    verts = { { ax, ay }, { cx, cy }, { bx, by }, { mate[6], mate[7] } }
                end
                local qcx = 0.25 * (verts[1][1] + verts[2][1] + verts[3][1] + verts[4][1])
                local qcy = 0.25 * (verts[1][2] + verts[2][2] + verts[3][2] + verts[4][2])
                on = on + 1
                out[on] = {
                    kind = is_p2 and ((k == 0) and "kite" or "dart") or ((k == 0) and "thin" or "thick"),
                    verts = verts, cx = qcx, cy = qcy,
                }
            else
                buckets[ek] = t
            end
        end
        -- Emit unpaired boundary half-triangles cleanly so border is complete
        for _, t in pairs(buckets) do
            local k, ax, ay, bx, by, cx, cy = t[1], t[2], t[3], t[4], t[5], t[6], t[7]
            on = on + 1
            out[on] = {
                kind = is_p2 and ((k == 0) and "kite_half" or "dart_half") or ((k == 0) and "thin_half" or "thick_half"),
                verts = { { ax, ay }, { bx, by }, { cx, cy } },
                cx = (ax + bx + cx) * INV_3, cy = (ay + by + cy) * INV_3,
            }
        end
        return out
    end

    -- Secondary-Motion MG Helpers
    -- Area-preserving Squash & Stretch: supports (speed, amt, max_s) OR (vx, vy, amt, max_s) OR ({vx,vy}, amt, max_s)
    function geom2d_extra.squash_stretch(a, b, c, d)
        local spd, ang, amt, max_s
        if raw_type(a) == "table" then
            local vx, vy = safe_num(a[1] or a.x, 0.0), safe_num(a[2] or a.y, 0.0)
            spd = math_sqrt(vx * vx + vy * vy)
            ang = math_atan2(vy, vx)
            amt = max_safe(safe_num(b, 0.01), 0.0)
            max_s = max_safe(safe_num(c, 2.0), 1.0)
            local sx = clamp(1.0 + spd * amt, 1.0 / max_s, max_s)
            return sx, 1.0 / sx, ang
        elseif c ~= nil then
            local vx, vy = safe_num(a, 0.0), safe_num(b, 0.0)
            spd = math_sqrt(vx * vx + vy * vy)
            ang = math_atan2(vy, vx)
            amt = max_safe(safe_num(c, 0.01), 0.0)
            max_s = max_safe(safe_num(d, 2.0), 1.0)
            local sx = clamp(1.0 + spd * amt, 1.0 / max_s, max_s)
            return sx, 1.0 / sx, ang
        else
            spd = math_abs(safe_num(a, 0.0))
            amt = max_safe(safe_num(b, 0.01), 0.0)
            max_s = 2.5
            local sx = clamp(1.0 + spd * amt, 1.0 / max_s, max_s)
            return sx, 1.0 / sx
        end
    end

    -- Overlapping-Action Follow-Through Solver (spring-coupled delay chain over scalar sequence or node states)
    function geom2d_extra.follow_through(vals, delay, spr, zeta, dt)
        if raw_type(vals) ~= "table" or #vals == 0 then return {} end
        local n = #vals
        local dly = max_safe(safe_num(delay, 0.05), 0.0)
        local freq = max_safe(safe_num(spr, 3.0), 0.1)
        local z = max_safe(safe_num(zeta, 0.55), 0.05)
        local step_dt = max_safe(safe_num(dt, 1.0 / 60.0), 1e-4)
        local out = {}
        local y, v = safe_num(vals[1], 0.0), 0.0
        out[1] = y
        local lag_idx = math_floor(dly / step_dt + 0.5)
        for i = 2, n do
            local src_i = clamp(i - lag_idx, 1, n)
            local target = safe_num(vals[src_i], y)
            y, v = B.spring.step(y, v, target, step_dt, freq, z, 0.0, 0.0)
            out[i] = y
        end
        return out
    end

    -- Analytical Damped-Harmonic Overshoot Ease (exact 0 at t=0, overshoots > 1, settles cleanly to 1 at t=1)
    function geom2d_extra.overshoot_ease(t, freq, decay, amp)
        local u = saturate(safe_num(t, 0.0))
        if u <= 0.0 then return 0.0 end
        if u >= 1.0 then return 1.0 end
        local f = max_safe(safe_num(freq, 2.2), 0.25)
        local d = max_safe(safe_num(decay, 4.5), 0.1)
        local a = max_safe(safe_num(amp, 1.0), 0.0)
        local base = 1.0 - (1.0 - u) * (1.0 - u) * (1.0 - u)
        local env = math_exp(-d * u) * (1.0 - u)
        local osc = math_sin(u * f * TWO_PI) * env * 0.25 * a
        return base + osc
    end

    -- AE-Expression Style Smooth Multi-Octave Wiggle (deterministic, frame-scrub safe)
    function geom2d_extra.wiggle(t, freq, amp, octaves, amp_mult, seed)
        local tm = safe_num(t, 0.0)
        local f = max_safe(safe_num(freq, 2.0), 1e-4)
        local a = safe_num(amp, 10.0)
        local oct = math_floor(clamp(safe_num(octaves, 2), 1, 8))
        local am = clamp(safe_num(amp_mult, 0.5), 0.0, 1.0)
        local sd = safe_num(seed, 0.0)
        local sum, cur_a, cur_f, norm = 0.0, 1.0, f, 0.0
        for o = 1, oct do
            local v = B.simplex2s_2d(tm * cur_f + sd * 13.37, o * 17.13 + sd * 7.11)
            sum = sum + v * cur_a
            norm = norm + cur_a
            cur_a = cur_a * am
            cur_f = cur_f * 2.0
        end
        return (norm > 1e-9) and (a * sum / norm) or 0.0
    end

    -- 2D Path-Follow with Auto-Tangent Orientation & Curvature-Driven Banking
    function geom2d_extra.path_follow_2d(pts, t, closed, bank_amt)
        if raw_type(pts) ~= "table" or #pts < 2 then return 0.0, 0.0, 0.0, 0.0 end
        local is_pairs = (raw_type(pts[1]) == "table")
        local n = is_pairs and #pts or math_floor(#pts * 0.5)
        if n < 2 then return 0.0, 0.0, 0.0, 0.0 end
        local m = closed and n or (n - 1)
        local cum, tot = { [0] = 0.0 }, 0.0
        local function gp(i)
            local idx = ((i - 1) % n) + 1
            if is_pairs then return safe_num(pts[idx][1] or pts[idx].x, 0.0), safe_num(pts[idx][2] or pts[idx].y, 0.0) end
            return safe_num(pts[2 * idx - 1], 0.0), safe_num(pts[2 * idx], 0.0)
        end
        for i = 1, m do
            local ax, ay = gp(i); local bx, by = gp(i + 1)
            tot = tot + math_sqrt((bx - ax) * (bx - ax) + (by - ay) * (by - ay))
            cum[i] = tot
        end
        if tot <= 1e-12 then local x, y = gp(1); return x, y, 0.0, 0.0 end
        local function sample_at(s_norm)
            local s = (closed and (s_norm % 1.0) or saturate(s_norm)) * tot
            local seg = 1
            while seg < m and cum[seg] < s do seg = seg + 1 end
            local s0, s1 = cum[seg - 1], cum[seg]
            local frac = (s1 > s0 + 1e-12) and ((s - s0) / (s1 - s0)) or 0.0
            local ax, ay = gp(seg); local bx, by = gp(seg + 1)
            return ax + (bx - ax) * frac, ay + (by - ay) * frac
        end
        local u = safe_num(t, 0.0)
        local x, y = sample_at(u)
        local eps = 1e-3
        local x1, y1 = sample_at(u - eps)
        local x2, y2 = sample_at(u + eps)
        local tx, ty = x2 - x1, y2 - y1
        local ang = math_atan2(ty, tx)
        local b_amt = safe_num(bank_amt, 0.35)
        local x0, y0 = sample_at(u - 2.0 * eps)
        local a_prev = math_atan2(y - y0, x - x0)
        local a_next = math_atan2(y2 - y, x2 - x)
        local da = ((a_next - a_prev + PI) % TWO_PI) - PI
        return x, y, ang, da * b_amt
    end

    B.geom2d_extra = geom2d_extra
end

-- ============================================================================
-- 25. Unified 2D Native Core Wrappers (with Graceful Fallbacks) & @SDF_IQ2D GPU

do
    -- 25.1 SVG Path d="..." Parser (M/m/L/l/H/h/V/v/C/c/S/s/Q/q/T/t/A/a/Z/z)
    local function svg_arc_to_pts(x1, y1, rx, ry, phi_deg, large_arc, sweep, x2, y2, tol, out)
        rx, ry = math_abs(rx), math_abs(ry)
        if rx < 1e-9 or ry < 1e-9 then out[#out + 1] = { x2, y2 }; return end
        local phi = phi_deg * DEG2RAD
        local cp, sp = math_cos(phi), math_sin(phi)
        local dx, dy = 0.5 * (x1 - x2), 0.5 * (y1 - y2)
        local x1p =  cp * dx + sp * dy
        local y1p = -sp * dx + cp * dy
        local lam = (x1p * x1p) / (rx * rx) + (y1p * y1p) / (ry * ry)
        if lam > 1.0 then local sl = math_sqrt(lam); rx, ry = rx * sl, ry * sl end
        local rx2, ry2 = rx * rx, ry * ry
        local x1p2, y1p2 = x1p * x1p, y1p * y1p
        local num = max_safe(0.0, rx2 * ry2 - rx2 * y1p2 - ry2 * x1p2)
        local den = max_safe(rx2 * y1p2 + ry2 * x1p2, 1e-18)
        local sq = math_sqrt(num / den) * ((large_arc == sweep) and -1.0 or 1.0)
        local cxp =  sq * (rx * y1p / ry)
        local cyp = -sq * (ry * x1p / rx)
        local cx = cp * cxp - sp * cyp + 0.5 * (x1 + x2)
        local cy = sp * cxp + cp * cyp + 0.5 * (y1 + y2)
        local ux, uy = (x1p - cxp) / rx, (y1p - cyp) / ry
        local vx, vy = (-x1p - cxp) / rx, (-y1p - cyp) / ry
        local th1 = math_atan2(uy, ux)
        local dth = math_atan2(ux * vy - uy * vx, ux * vx + uy * vy)
        if not sweep and dth > 0.0 then dth = dth - TWO_PI end
        if sweep and dth < 0.0 then dth = dth + TWO_PI end
        local steps = max_safe(math_ceil(math_abs(dth) * max_safe(rx, ry) / max_safe(tol * 8.0, 1.0)), 4)
        steps = min_safe(steps, 128)
        for i = 1, steps do
            local a = th1 + dth * (i / steps)
            local ex, ey = rx * math_cos(a), ry * math_sin(a)
            out[#out + 1] = { cp * ex - sp * ey + cx, sp * ex + cp * ey + cy }
        end
    end

    function B.svg_path_parse(d, flat_tol)
        if raw_type(d) ~= "string" or #d == 0 then return {} end
        local tol = max_safe(safe_num(flat_tol, 0.5), 1e-3)
        local nat = B.core()
        if nat and raw_type(nat.svg_path_parse) == "function" then
            local ok, res = pcall(nat.svg_path_parse, d, tol)
            if ok and raw_type(res) == "table" then return res end
        end
        local tokens, tn = {}, 0
        local pos, dlen = 1, #d
        while pos <= dlen do
            local b = str_byte(d, pos)
            if b == 32 or b == 9 or b == 10 or b == 13 or b == 44 then
                pos = pos + 1
            elseif (b >= 65 and b <= 90) or (b >= 97 and b <= 122) then
                tn = tn + 1; tokens[tn] = d:sub(pos, pos)
                pos = pos + 1
            else
                local s = pos
                if b == 43 or b == 45 then pos = pos + 1 end
                local has_dig = false
                while pos <= dlen do
                    local c = str_byte(d, pos)
                    if c >= 48 and c <= 57 then has_dig = true; pos = pos + 1 else break end
                end
                if pos <= dlen and str_byte(d, pos) == 46 then
                    pos = pos + 1
                    while pos <= dlen do
                        local c = str_byte(d, pos)
                        if c >= 48 and c <= 57 then has_dig = true; pos = pos + 1 else break end
                    end
                end
                if has_dig and pos <= dlen then
                    local ec = str_byte(d, pos)
                    if ec == 101 or ec == 69 then
                        local ep = pos + 1
                        if ep <= dlen and (str_byte(d, ep) == 43 or str_byte(d, ep) == 45) then ep = ep + 1 end
                        local edig = false
                        while ep <= dlen do
                            local c = str_byte(d, ep)
                            if c >= 48 and c <= 57 then edig = true; ep = ep + 1 else break end
                        end
                        if edig then pos = ep end
                    end
                end
                if has_dig then
                    tn = tn + 1; tokens[tn] = d:sub(s, pos - 1)
                else
                    pos = s + 1
                end
            end
        end
        local paths, cur = {}, nil
        local cx, cy, sx, sy = 0.0, 0.0, 0.0, 0.0
        local lcx, lcy, prev_cmd = 0.0, 0.0, ""
        local idx, cmd = 1, nil
        local function next_num()
            if idx > tn then return nil end
            local v = tonumber(tokens[idx])
            if v ~= nil then idx = idx + 1; return v end
            return nil
        end
        local function start_sub(x, y)
            cur = { { x, y }, closed = false }
            paths[#paths + 1] = cur
            cx, cy, sx, sy = x, y, x, y
        end
        local function append_poly(poly)
            if not cur then start_sub(cx, cy) end
            for i = 2, #poly do cur[#cur + 1] = poly[i] end
        end
        local guard = 0
        while idx <= tn and guard < 100000 do
            guard = guard + 1
            local t = tokens[idx]
            if t:match("^[MmLlHhVvCcSsQqTtAaZz]$") then
                cmd = t; idx = idx + 1
            elseif not cmd then
                break
            end
            local rel = (cmd == cmd:lower())
            local ucmd = cmd:upper()
            if ucmd == "Z" then
                if cur then cur.closed = true; cx, cy = sx, sy end
                prev_cmd = ucmd; cmd = nil
            elseif ucmd == "M" then
                local x, y = next_num(), next_num()
                if not x or not y then break end
                if rel then x, y = cx + x, cy + y end
                start_sub(x, y); lcx, lcy = cx, cy; prev_cmd = "M"
                cmd = rel and "l" or "L"
            elseif ucmd == "L" then
                local x, y = next_num(), next_num()
                if not x or not y then break end
                if rel then x, y = cx + x, cy + y end
                if not cur then start_sub(cx, cy) end
                cur[#cur + 1] = { x, y }; cx, cy = x, y; lcx, lcy = cx, cy; prev_cmd = "L"
            elseif ucmd == "H" then
                local x = next_num(); if not x then break end
                if rel then x = cx + x end
                if not cur then start_sub(cx, cy) end
                cur[#cur + 1] = { x, cy }; cx = x; lcx, lcy = cx, cy; prev_cmd = "H"
            elseif ucmd == "V" then
                local y = next_num(); if not y then break end
                if rel then y = cy + y end
                if not cur then start_sub(cx, cy) end
                cur[#cur + 1] = { cx, y }; cy = y; lcx, lcy = cx, cy; prev_cmd = "V"
            elseif ucmd == "C" then
                local x1,y1,x2,y2,x,y = next_num(),next_num(),next_num(),next_num(),next_num(),next_num()
                if not y then break end
                if rel then x1,y1,x2,y2,x,y = cx+x1,cy+y1,cx+x2,cy+y2,cx+x,cy+y end
                append_poly(B.bezier2.flatten(cx, cy, x1, y1, x2, y2, x, y, tol))
                lcx, lcy = x2, y2; cx, cy = x, y; prev_cmd = "C"
            elseif ucmd == "S" then
                local x2,y2,x,y = next_num(),next_num(),next_num(),next_num()
                if not y then break end
                if rel then x2,y2,x,y = cx+x2,cy+y2,cx+x,cy+y end
                local x1, y1 = cx, cy
                if prev_cmd == "C" or prev_cmd == "S" then x1, y1 = 2.0 * cx - lcx, 2.0 * cy - lcy end
                append_poly(B.bezier2.flatten(cx, cy, x1, y1, x2, y2, x, y, tol))
                lcx, lcy = x2, y2; cx, cy = x, y; prev_cmd = "S"
            elseif ucmd == "Q" then
                local x1,y1,x,y = next_num(),next_num(),next_num(),next_num()
                if not y then break end
                if rel then x1,y1,x,y = cx+x1,cy+y1,cx+x,cy+y end
                append_poly(B.bezier2.flatten(cx, cy, x1, y1, x, y, tol))
                lcx, lcy = x1, y1; cx, cy = x, y; prev_cmd = "Q"
            elseif ucmd == "T" then
                local x,y = next_num(),next_num()
                if not y then break end
                if rel then x,y = cx+x,cy+y end
                local x1, y1 = cx, cy
                if prev_cmd == "Q" or prev_cmd == "T" then x1, y1 = 2.0 * cx - lcx, 2.0 * cy - lcy end
                append_poly(B.bezier2.flatten(cx, cy, x1, y1, x, y, tol))
                lcx, lcy = x1, y1; cx, cy = x, y; prev_cmd = "T"
            elseif ucmd == "A" then
                local rx,ry,rot,la,sw,x,y = next_num(),next_num(),next_num(),next_num(),next_num(),next_num(),next_num()
                if not y then break end
                if rel then x, y = cx + x, cy + y end
                if not cur then start_sub(cx, cy) end
                svg_arc_to_pts(cx, cy, rx, ry, rot, la ~= 0, sw ~= 0, x, y, tol, cur)
                cx, cy = x, y; lcx, lcy = cx, cy; prev_cmd = "A"
            else
                break
            end
        end
        return paths
    end

    -- 25.2 Variable/Uniform Width 2D Stroke Expansion
    function B.stroke_expand_2d(pts, width, opts)
        opts = opts or {}
        local nat = B.core()
        if nat and raw_type(nat.stroke_expand_2d) == "function" then
            local ok, res = pcall(nat.stroke_expand_2d, pts, width, opts.cap or "butt", opts.join or "miter",
                safe_num(opts.miter_limit, 4.0), opts.closed and true or false)
            if ok and raw_type(res) == "table" then return res end
        end
        if raw_type(pts) ~= "table" or #pts < 2 then return { left = {}, right = {}, outline = {} } end
        local is_pairs = (raw_type(pts[1]) == "table")
        local n = is_pairs and #pts or math_floor(#pts * 0.5)
        if n < 2 then return { left = {}, right = {}, outline = {} } end
        local px, py = {}, {}
        for i = 1, n do
            px[i] = is_pairs and safe_num(pts[i][1] or pts[i].x, 0.0) or safe_num(pts[2 * i - 1], 0.0)
            py[i] = is_pairs and safe_num(pts[i][2] or pts[i].y, 0.0) or safe_num(pts[2 * i], 0.0)
        end
        local is_wtbl = (raw_type(width) == "table")
        local def_w = max_safe(safe_num(not is_wtbl and width or 2.0, 2.0), 1e-4)
        local mlim = max_safe(safe_num(opts.miter_limit, 4.0), 1.0)
        local left, right = {}, {}
        for i = 1, n do
            local hw = 0.5 * (is_wtbl and max_safe(safe_num(width[i], def_w), 1e-4) or def_w)
            local nx, ny = 0.0, 1.0
            if i == 1 then
                local dx, dy = px[2] - px[1], py[2] - py[1]
                local l = math_sqrt(dx * dx + dy * dy)
                if l > 1e-12 then nx, ny = -dy / l, dx / l end
            elseif i == n then
                local dx, dy = px[n] - px[n - 1], py[n] - py[n - 1]
                local l = math_sqrt(dx * dx + dy * dy)
                if l > 1e-12 then nx, ny = -dy / l, dx / l end
            else
                local d1x, d1y = px[i] - px[i - 1], py[i] - py[i - 1]
                local d2x, d2y = px[i + 1] - px[i], py[i + 1] - py[i]
                local l1, l2 = math_sqrt(d1x * d1x + d1y * d1y), math_sqrt(d2x * d2x + d2y * d2y)
                local n1x, n1y = (l1 > 1e-12) and (-d1y / l1) or 0.0, (l1 > 1e-12) and (d1x / l1) or 1.0
                local n2x, n2y = (l2 > 1e-12) and (-d2y / l2) or n1x, (l2 > 1e-12) and (d2x / l2) or n1y
                local bx, by = n1x + n2x, n1y + n2y
                local bl = math_sqrt(bx * bx + by * by)
                if bl > 1e-9 then
                    local scale = min_safe(mlim, 2.0 / max_safe(bl, 1e-6)) / bl
                    nx, ny = bx * scale, by * scale
                else
                    nx, ny = n1x, n1y
                end
            end
            left[i]  = { px[i] + nx * hw, py[i] + ny * hw }
            right[i] = { px[i] - nx * hw, py[i] - ny * hw }
        end
        local outline = {}
        for i = 1, n do outline[#outline + 1] = left[i] end
        for i = n, 1, -1 do outline[#outline + 1] = right[i] end
        return { left = left, right = right, outline = outline }
    end

    -- 25.3 2D FFT / IFFT / Phase Correlation (delegates to native core; Lua DFT fallback for small grids)
    local function dft1d_fallback(re, im, n, inv)
        local ore, oim = {}, {}
        local sgn = inv and 1.0 or -1.0
        local scale = inv and (1.0 / n) or 1.0
        local k0 = sgn * TWO_PI / n
        for k = 0, n - 1 do
            local sr, si = 0.0, 0.0
            local kk = k0 * k
            for j = 0, n - 1 do
                local a = kk * j
                local c, s = math_cos(a), math_sin(a)
                local xr, xi = re[j + 1], im[j + 1]
                sr = sr + xr * c - xi * s
                si = si + xr * s + xi * c
            end
            ore[k + 1] = sr * scale
            oim[k + 1] = si * scale
        end
        return ore, oim
    end

    local function fft2d_lua_fallback(re, im, w, h, inv)
        local tr, ti = {}, {}
        for y = 0, h - 1 do
            local rrow, irow = {}, {}
            local base = y * w
            for x = 1, w do rrow[x] = safe_num(re[base + x], 0.0); irow[x] = im and safe_num(im[base + x], 0.0) or 0.0 end
            local rr, ii = dft1d_fallback(rrow, irow, w, inv)
            for x = 1, w do tr[base + x] = rr[x]; ti[base + x] = ii[x] end
        end
        local ore, oim = {}, {}
        for x = 1, w do
            local rcol, icol = {}, {}
            for y = 0, h - 1 do rcol[y + 1] = tr[y * w + x]; icol[y + 1] = ti[y * w + x] end
            local rr, ii = dft1d_fallback(rcol, icol, h, inv)
            for y = 0, h - 1 do ore[y * w + x] = rr[y + 1]; oim[y * w + x] = ii[y + 1] end
        end
        return ore, oim
    end

    function B.fft2d_forward(re, im, w, h)
        local wi, hi = math_floor(safe_num(w, 0)), math_floor(safe_num(h, 0))
        if wi <= 0 or hi <= 0 or raw_type(re) ~= "table" then return nil, nil end
        local nat = B.core()
        if nat and raw_type(nat.fft2d_forward) == "function" then
            local ok, r1, r2 = pcall(nat.fft2d_forward, re, im or {}, wi, hi)
            if ok and r1 ~= nil then return r1, r2 end
        end
        if wi * hi > 4096 then return nil, nil end
        return fft2d_lua_fallback(re, im, wi, hi, false)
    end

    function B.fft2d_inverse(re, im, w, h)
        local wi, hi = math_floor(safe_num(w, 0)), math_floor(safe_num(h, 0))
        if wi <= 0 or hi <= 0 or raw_type(re) ~= "table" then return nil, nil end
        local nat = B.core()
        if nat and raw_type(nat.fft2d_inverse) == "function" then
            local ok, r1, r2 = pcall(nat.fft2d_inverse, re, im or {}, wi, hi)
            if ok and r1 ~= nil then return r1, r2 end
        end
        if wi * hi > 4096 then return nil, nil end
        return fft2d_lua_fallback(re, im, wi, hi, true)
    end

    function B.phase_corr_2d(imgA, imgB, w, h)
        local wi, hi = math_floor(safe_num(w, 0)), math_floor(safe_num(h, 0))
        if wi <= 0 or hi <= 0 or not imgA or not imgB then return 0.0, 0.0, 0.0 end
        local nat = B.core()
        if nat and raw_type(nat.phase_corr_2d) == "function" then
            local ok, dx, dy, resp = pcall(nat.phase_corr_2d, imgA, imgB, wi, hi)
            if ok and dx ~= nil then
                if raw_type(dx) == "table" then return dx.dx or dx[1] or 0.0, dx.dy or dx[2] or 0.0, dx.response or dx[3] or 0.0 end
                return dx, dy or 0.0, resp or 0.0
            end
        end
        if raw_type(imgA) == "table" and raw_type(imgB) == "table" and wi * hi <= 4096 then
            local ar, ai = fft2d_lua_fallback(imgA, nil, wi, hi, false)
            local br, bi = fft2d_lua_fallback(imgB, nil, wi, hi, false)
            local pr, pi = {}, {}
            for i = 1, wi * hi do
                local cr = br[i] * ar[i] + bi[i] * ai[i]
                local ci = bi[i] * ar[i] - br[i] * ai[i]
                local mag = math_sqrt(cr * cr + ci * ci)
                if mag > 1e-12 then pr[i], pi[i] = cr / mag, ci / mag else pr[i], pi[i] = 0.0, 0.0 end
            end
            local rr = fft2d_lua_fallback(pr, pi, wi, hi, true)
            local best_v, bx, by = -1e9, 0, 0
            for y = 0, hi - 1 do
                for x = 0, wi - 1 do
                    local v = rr[y * wi + x + 1]
                    if v > best_v then best_v = v; bx, by = x, y end
                end
            end
            if bx > wi * 0.5 then bx = bx - wi end
            if by > hi * 0.5 then by = by - hi end
            return bx, by, best_v
        end
        return 0.0, 0.0, 0.0
    end

    -- 25.4 2D Image Processing & CV Native Wrappers
    function B.guided_filter_2d(src, guide, w, h, radius, eps, subsample)
        local wi, hi = math_floor(safe_num(w, 0)), math_floor(safe_num(h, 0))
        if wi <= 0 or hi <= 0 or not src then return false end
        local nat = B.core()
        if nat and raw_type(nat.guided_filter_2d) == "function" then
            local ok, res = pcall(nat.guided_filter_2d, src, guide or src, wi, hi,
                math_floor(clamp(safe_num(radius, 8), 1, 128)),
                max_safe(safe_num(eps, 0.01), 1e-6),
                math_floor(clamp(safe_num(subsample, 1), 1, 8)))
            return (ok and res ~= nil and res ~= false) and res or false
        end
        return false
    end

    function B.canny_edges_2d(src, dst, w, h, low_thresh, high_thresh, sigma)
        local wi, hi = math_floor(safe_num(w, 0)), math_floor(safe_num(h, 0))
        if wi <= 0 or hi <= 0 or not src then return false end
        local nat = B.core()
        if nat and raw_type(nat.canny_edges_2d) == "function" then
            local ok, res = pcall(nat.canny_edges_2d, src, dst or src, wi, hi,
                saturate(safe_num(low_thresh, 0.1)), saturate(safe_num(high_thresh, 0.25)),
                clamp(safe_num(sigma, 1.2), 0.25, 8.0))
            return (ok and res ~= nil and res ~= false) and res or false
        end
        return false
    end

    function B.detect_features_2d(src, w, h, max_pts, quality, min_dist)
        local wi, hi = math_floor(safe_num(w, 0)), math_floor(safe_num(h, 0))
        if wi <= 0 or hi <= 0 or not src then return {} end
        local nat = B.core()
        if nat and raw_type(nat.detect_features_2d) == "function" then
            local ok, res = pcall(nat.detect_features_2d, src, wi, hi,
                math_floor(clamp(safe_num(max_pts, 256), 1, 4096)),
                clamp(safe_num(quality, 0.01), 1e-5, 0.99),
                clamp(safe_num(min_dist, 8.0), 1.0, 256.0))
            if ok and raw_type(res) == "table" then return res end
        end
        return {}
    end

    function B.ransac_homography_2d(src_pts, dst_pts, thresh, max_iters, seed)
        if raw_type(src_pts) ~= "table" or raw_type(dst_pts) ~= "table" then return nil, nil, {}, 0 end
        local th = max_safe(safe_num(thresh, 3.0), 1e-4)
        local iters = math_floor(clamp(safe_num(max_iters, 200), 1, 4000))
        local nat = B.core()
        if nat and raw_type(nat.ransac_homography_2d) == "function" then
            local ok, H, Hinv, inl, cnt = pcall(nat.ransac_homography_2d, src_pts, dst_pts, th, iters, safe_num(seed, 1337))
            if ok and raw_type(H) == "table" then return H, Hinv, inl, cnt end
        end
        local is_p = (raw_type(src_pts[1]) == "table")
        local n = is_p and min_safe(#src_pts, #dst_pts) or math_floor(min_safe(#src_pts, #dst_pts) * 0.5)
        if n < 4 then return nil, nil, {}, 0 end
        local sx, sy, dx, dy = {}, {}, {}, {}
        for i = 1, n do
            sx[i] = is_p and safe_num(src_pts[i][1] or src_pts[i].x, 0.0) or safe_num(src_pts[2 * i - 1], 0.0)
            sy[i] = is_p and safe_num(src_pts[i][2] or src_pts[i].y, 0.0) or safe_num(src_pts[2 * i], 0.0)
            dx[i] = is_p and safe_num(dst_pts[i][1] or dst_pts[i].x, 0.0) or safe_num(dst_pts[2 * i - 1], 0.0)
            dy[i] = is_p and safe_num(dst_pts[i][2] or dst_pts[i].y, 0.0) or safe_num(dst_pts[2 * i], 0.0)
        end
        if n == 4 then
            local H, Hinv = B.solve_homography_dlt(sx[1],sy[1],sx[2],sy[2],sx[3],sy[3],sx[4],sy[4],
                                                   dx[1],dy[1],dx[2],dy[2],dx[3],dy[3],dx[4],dy[4])
            return H, Hinv, { 1, 2, 3, 4 }, H and 4 or 0
        end
        local st = math_floor(safe_num(seed, 1337)) % 2147483647
        if st <= 0 then st = 1337 end
        local function rng_idx()
            st = (st * 48271) % 2147483647
            return (st % n) + 1
        end
        local best_H, best_Hinv, best_inliers, best_cnt = nil, nil, {}, 0
        local th2 = th * th
        for _ = 1, iters do
            local i1 = rng_idx()
            local i2 = rng_idx(); while i2 == i1 do i2 = rng_idx() end
            local i3 = rng_idx(); while i3 == i1 or i3 == i2 do i3 = rng_idx() end
            local i4 = rng_idx(); while i4 == i1 or i4 == i2 or i4 == i3 do i4 = rng_idx() end
            local H, Hinv = B.solve_homography_dlt(sx[i1],sy[i1],sx[i2],sy[i2],sx[i3],sy[i3],sx[i4],sy[i4],
                                                   dx[i1],dy[i1],dx[i2],dy[i2],dx[i3],dy[i3],dx[i4],dy[i4])
            if H then
                local inl, cnt = {}, 0
                for k = 1, n do
                    local px, py = B.homography_apply(H, sx[k], sy[k])
                    local ex, ey = px - dx[k], py - dy[k]
                    if ex * ex + ey * ey <= th2 then cnt = cnt + 1; inl[cnt] = k end
                end
                if cnt > best_cnt then best_cnt = cnt; best_H = H; best_Hinv = Hinv; best_inliers = inl end
                if best_cnt == n then break end
            end
        end
        return best_H, best_Hinv, best_inliers, best_cnt
    end

    function B.inpaint_2d(src, mask, dst, w, h, radius, method)
        local wi, hi = math_floor(safe_num(w, 0)), math_floor(safe_num(h, 0))
        if wi <= 0 or hi <= 0 or not src or not mask then return false end
        local nat = B.core()
        if nat and raw_type(nat.inpaint_2d) == "function" then
            local ok, res = pcall(nat.inpaint_2d, src, mask, dst or src, wi, hi,
                clamp(safe_num(radius, 5.0), 1.0, 32.0), method or "telea")
            return (ok and res ~= nil and res ~= false) and res or false
        end
        return false
    end

    function B.skeleton_2d(mask, dst, w, h, max_iters)
        local wi, hi = math_floor(safe_num(w, 0)), math_floor(safe_num(h, 0))
        if wi <= 0 or hi <= 0 or not mask then return false end
        local nat = B.core()
        if nat and raw_type(nat.skeleton_2d) == "function" then
            local ok, res = pcall(nat.skeleton_2d, mask, dst or mask, wi, hi,
                math_floor(clamp(safe_num(max_iters, 64), 1, 1024)))
            return (ok and res ~= nil and res ~= false) and res or false
        end
        return false
    end

    function B.seam_carve_2d(src, dst, w, h, new_w, new_h)
        local wi, hi = math_floor(safe_num(w, 0)), math_floor(safe_num(h, 0))
        local nw, nh = math_floor(safe_num(new_w, wi)), math_floor(safe_num(new_h, hi))
        if wi <= 0 or hi <= 0 or nw <= 0 or nh <= 0 or not src then return false end
        local nat = B.core()
        if nat and raw_type(nat.seam_carve_2d) == "function" then
            local ok, res = pcall(nat.seam_carve_2d, src, dst or src, wi, hi, nw, nh)
            return (ok and res ~= nil and res ~= false) and res or false
        end
        return false
    end

    -- 25.5 2D Analytical Two-Bone IK & Hinge-Limited FABRIK
    function B.ik2d_two_bone(rx, ry, tx, ty, l1, l2, bend_dir)
        local x0, y0 = safe_num(rx, 0.0), safe_num(ry, 0.0)
        local x2, y2 = safe_num(tx, 0.0), safe_num(ty, 0.0)
        local a, b = max_safe(safe_num(l1, 1.0), 1e-6), max_safe(safe_num(l2, 1.0), 1e-6)
        local sgn = (bend_dir ~= nil and bend_dir < 0) and -1.0 or 1.0
        local nat = B.core()
        if nat and raw_type(nat.ik2d_two_bone) == "function" then
            local ok, mx, my, ex, ey, a1, a2 = pcall(nat.ik2d_two_bone, x0, y0, x2, y2, a, b, sgn)
            if ok and mx ~= nil then
                if raw_type(mx) == "table" then
                    local jx = mx.jx or mx.mx or mx[1]
                    local jy = mx.jy or mx.my or mx[2]
                    local ex_v = mx.ex or mx[3]
                    local ey_v = mx.ey or mx[4]
                    local a1_v = mx.ang1 or mx.a1 or mx[5]
                    local a2_v
                    if mx.ang2 ~= nil and a1_v ~= nil then
                        local r = ((a1_v + mx.ang2) + PI) % TWO_PI
                        if r < 0.0 then r = r + TWO_PI end
                        a2_v = r - PI
                    else
                        a2_v = mx.a2 or mx[6]
                    end
                    if jx ~= nil and jy ~= nil and ex_v ~= nil and ey_v ~= nil and a1_v ~= nil and a2_v ~= nil then
                        return jx, jy, ex_v, ey_v, a1_v, a2_v
                    end
                elseif my ~= nil and ex ~= nil and ey ~= nil and a1 ~= nil and a2 ~= nil then
                    return mx, my, ex, ey, a1, a2
                end
            end
        end
        local dx, dy = x2 - x0, y2 - y0
        local d = math_sqrt(dx * dx + dy * dy)
        local base_ang = (d > 1e-12) and math_atan2(dy, dx) or 0.0
        local d_clamped = clamp(d, math_abs(a - b) + 1e-7, a + b - 1e-7)
        local cos_alpha = clamp((a * a + d_clamped * d_clamped - b * b) / (2.0 * a * d_clamped), -1.0, 1.0)
        local a1 = base_ang + sgn * math_acos(cos_alpha)
        local mx, my = x0 + a * math_cos(a1), y0 + a * math_sin(a1)
        local a2 = math_atan2(y2 - my, x2 - mx)
        local ex, ey = mx + b * math_cos(a2), my + b * math_sin(a2)
        return mx, my, ex, ey, a1, a2
    end

    function B.ik2d_fabrik_limited(joints, target, limits, iters, tol)
        local n = raw_type(joints) == "table" and #joints or 0
        if n < 2 then return joints end
        local tx = safe_num(target and (target[1] or target.x), 0.0)
        local ty = safe_num(target and (target[2] or target.y), 0.0)
        local max_it = math_floor(clamp(safe_num(iters, 12), 1, 200))
        local eps = max_safe(safe_num(tol, 1e-3), 1e-9)
        local nat = B.core()
        if nat and raw_type(nat.ik2d_fabrik_limited) == "function" and max_it <= 128 and eps <= 1e-3 then
            local flat, min_a, max_a = {}, {}, {}
            for i = 1, n do
                flat[2 * i - 1] = safe_num(joints[i][1] or joints[i].x, 0.0)
                flat[2 * i]     = safe_num(joints[i][2] or joints[i].y, 0.0)
            end
            for i = 1, n - 1 do
                if i >= 2 and raw_type(limits) == "table" and limits[i] then
                    min_a[i] = safe_num(limits[i][1] or limits[i].min, -PI)
                    max_a[i] = safe_num(limits[i][2] or limits[i].max,  PI)
                else
                    min_a[i] = -PI
                    max_a[i] =  PI
                end
            end
            local ok, res = pcall(nat.ik2d_fabrik_limited, flat, tx, ty, min_a, max_a, max_it)
            if ok and raw_type(res) == "table" and #res == n * 2 then
                local out = {}
                for i = 1, n do out[i] = { res[2 * i - 1], res[2 * i] } end
                return out
            end
        end
        local pts, lens = {}, {}
        for i = 1, n do pts[i] = { safe_num(joints[i][1] or joints[i].x, 0.0), safe_num(joints[i][2] or joints[i].y, 0.0) } end
        for i = 1, n - 1 do
            local dx, dy = pts[i + 1][1] - pts[i][1], pts[i + 1][2] - pts[i][2]
            lens[i] = max_safe(math_sqrt(dx * dx + dy * dy), 1e-9)
        end
        local rx, ry = pts[1][1], pts[1][2]
        local function wrap_ang(a)
            local r = (a + PI) % TWO_PI; if r < 0.0 then r = r + TWO_PI end; return r - PI
        end
        for _ = 1, max_it do
            local ex, ey = pts[n][1] - tx, pts[n][2] - ty
            if ex * ex + ey * ey <= eps * eps then break end
            pts[n][1], pts[n][2] = tx, ty
            for i = n - 1, 1, -1 do
                local dx, dy = pts[i][1] - pts[i + 1][1], pts[i][2] - pts[i + 1][2]
                local d = math_sqrt(dx * dx + dy * dy)
                if d > 1e-12 then
                    pts[i][1], pts[i][2] = pts[i + 1][1] + dx * (lens[i] / d), pts[i + 1][2] + dy * (lens[i] / d)
                else
                    pts[i][1], pts[i][2] = pts[i + 1][1] + lens[i], pts[i + 1][2]
                end
            end
            pts[1][1], pts[1][2] = rx, ry
            local prev_ang = nil
            for i = 1, n - 1 do
                local dx, dy = pts[i + 1][1] - pts[i][1], pts[i + 1][2] - pts[i][2]
                local ang = (dx * dx + dy * dy > 1e-24) and math_atan2(dy, dx) or (prev_ang or 0.0)
                if prev_ang ~= nil and raw_type(limits) == "table" and limits[i] then
                    local lim = limits[i]
                    local lo = safe_num(lim[1] or lim.min, -PI)
                    local hi = safe_num(lim[2] or lim.max,  PI)
                    local rel = clamp(wrap_ang(ang - prev_ang), lo, hi)
                    ang = prev_ang + rel
                end
                pts[i + 1][1] = pts[i][1] + lens[i] * math_cos(ang)
                pts[i + 1][2] = pts[i][2] + lens[i] * math_sin(ang)
                prev_ang = ang
            end
        end
        return pts
    end

    -- 25.6 2D Grid A* Pathfinding (binary heap fallback)
    function B.path2d_astar(grid, w, h, sx, sy, gx, gy, allow_diag)
        local wi, hi = math_floor(safe_num(w, 0)), math_floor(safe_num(h, 0))
        if wi <= 0 or hi <= 0 or raw_type(grid) ~= "table" then return {} end
        local x0, y0 = math_floor(safe_num(sx, 1)), math_floor(safe_num(sy, 1))
        local x1, y1 = math_floor(safe_num(gx, wi)), math_floor(safe_num(gy, hi))
        local diag = (allow_diag ~= false)
        if x0 < 1 or x0 > wi or y0 < 1 or y0 > hi or x1 < 1 or x1 > wi or y1 < 1 or y1 > hi then return {} end
        local nat = B.core()
        if nat and raw_type(nat.path2d_astar) == "function" and wi <= 2048 and hi <= 2048 then
            local ncells = wi * hi
            local igrid = {}
            for i = 1, ncells do
                local v = grid[i]
                igrid[i] = (v ~= nil and v ~= 0 and v ~= false) and 1 or 0
            end
            local ok, res = pcall(nat.path2d_astar, igrid, wi, hi, x0 - 1, y0 - 1, x1 - 1, y1 - 1, diag)
            if ok and raw_type(res) == "table" then
                local out = {}
                local m = math_floor(#res / 2)
                for i = 1, m do
                    out[i] = { math_floor(res[2 * i - 1] + 0.5) + 1, math_floor(res[2 * i] + 0.5) + 1 }
                end
                return out
            end
        end
        local function idx(x, y) return (y - 1) * wi + x end
        local function blocked(x, y)
            local v = grid[idx(x, y)]
            return v ~= nil and v ~= 0 and v ~= false
        end
        if blocked(x0, y0) or blocked(x1, y1) then return {} end
        local start_i, goal_i = idx(x0, y0), idx(x1, y1)
        if start_i == goal_i then return { { x0, y0 } } end
        local g_score, came, closed = { [start_i] = 0.0 }, {}, {}
        local heap_n, heap_f, hn = {}, {}, 0
        local function push(node, f)
            hn = hn + 1; local i = hn
            heap_n[i], heap_f[i] = node, f
            while i > 1 do
                local p = math_floor(i * 0.5)
                if heap_f[p] <= heap_f[i] then break end
                heap_n[p], heap_n[i] = heap_n[i], heap_n[p]
                heap_f[p], heap_f[i] = heap_f[i], heap_f[p]
                i = p
            end
        end
        local function pop()
            local top = heap_n[1]
            heap_n[1], heap_f[1] = heap_n[hn], heap_f[hn]
            heap_n[hn], heap_f[hn] = nil, nil; hn = hn - 1
            local i = 1
            while true do
                local l, r, sm = i * 2, i * 2 + 1, i
                if l <= hn and heap_f[l] < heap_f[sm] then sm = l end
                if r <= hn and heap_f[r] < heap_f[sm] then sm = r end
                if sm == i then break end
                heap_n[i], heap_n[sm] = heap_n[sm], heap_n[i]
                heap_f[i], heap_f[sm] = heap_f[sm], heap_f[i]
                i = sm
            end
            return top
        end
        local DIRS = diag
            and { {1,0,1},{-1,0,1},{0,1,1},{0,-1,1},{1,1,1.41421356},{-1,1,1.41421356},{1,-1,1.41421356},{-1,-1,1.41421356} }
            or  { {1,0,1},{-1,0,1},{0,1,1},{0,-1,1} }
        push(start_i, math_abs(x1 - x0) + math_abs(y1 - y0))
        while hn > 0 do
            local cur = pop()
            if cur == goal_i then
                local rev, rn = {}, 0
                local c = cur
                while c do
                    local cy = math_floor((c - 1) / wi) + 1
                    local cx = ((c - 1) % wi) + 1
                    rn = rn + 1; rev[rn] = { cx, cy }
                    c = came[c]
                end
                local out = {}
                for i = 1, rn do out[i] = rev[rn - i + 1] end
                return out
            end
            if not closed[cur] then
                closed[cur] = true
                local cy = math_floor((cur - 1) / wi) + 1
                local cx = ((cur - 1) % wi) + 1
                local cg = g_score[cur]
                for k = 1, #DIRS do
                    local nx, ny = cx + DIRS[k][1], cy + DIRS[k][2]
                    if nx >= 1 and nx <= wi and ny >= 1 and ny <= hi and not blocked(nx, ny) then
                        local ni = idx(nx, ny)
                        if not closed[ni] then
                            local ng = cg + DIRS[k][3]
                            if g_score[ni] == nil or ng < g_score[ni] then
                                g_score[ni] = ng; came[ni] = cur
                                local h_dx, h_dy = math_abs(x1 - nx), math_abs(y1 - ny)
                                local heur = diag and (max_safe(h_dx, h_dy) + 0.41421356 * min_safe(h_dx, h_dy)) or (h_dx + h_dy)
                                push(ni, ng + heur)
                            end
                        end
                    end
                end
            end
        end
        return {}
    end

    -- 25.7 2D Crowd ORCA Reciprocal Velocity Obstacles Step
    function B.crowd2d_orca_step(agents, dt, neighbor_dist, time_horizon)
        if raw_type(agents) ~= "table" or #agents == 0 then return {} end
        local step_dt = max_safe(safe_num(dt, 1.0 / 60.0), 1e-4)
        local ndist = max_safe(safe_num(neighbor_dist, 64.0), 1.0)
        local tau = max_safe(safe_num(time_horizon, 1.5), 0.05)
        local n = #agents
        local nat = B.core()
        if nat and raw_type(nat.crowd2d_orca_step) == "function" then
            local r0 = max_safe(safe_num(agents[1].r, 10.0), 0.1)
            local v0 = max_safe(safe_num(agents[1].max_speed, 200.0), 1e-3)
            local uniform = true
            local flat = {}
            for i = 1, n do
                local a = agents[i]
                local ra = max_safe(safe_num(a.r, 10.0), 0.1)
                local va = max_safe(safe_num(a.max_speed, 200.0), 1e-3)
                if math_abs(ra - r0) > 1e-6 or math_abs(va - v0) > 1e-6 then
                    uniform = false; break
                end
                local ax, ay = safe_num(a.x, 0.0), safe_num(a.y, 0.0)
                local avx, avy = safe_num(a.vx, 0.0), safe_num(a.vy, 0.0)
                local b = (i - 1) * 6
                flat[b + 1], flat[b + 2] = ax, ay
                flat[b + 3], flat[b + 4] = avx, avy
                flat[b + 5], flat[b + 6] = safe_num(a.pref_vx, avx), safe_num(a.pref_vy, avy)
            end
            if uniform then
                local ok, res = pcall(nat.crowd2d_orca_step, flat, step_dt, r0, v0, tau)
                if ok and raw_type(res) == "table" and #res == n * 6 then
                    local out = {}
                    for i = 1, n do
                        local b = (i - 1) * 6
                        out[i] = { x = res[b + 1], y = res[b + 2], vx = res[b + 3], vy = res[b + 4] }
                    end
                    return out
                end
            end
        end
        local inv_tau = 1.0 / tau
        local nd2 = ndist * ndist
        local out = {}
        for i = 1, n do
            local a = agents[i]
            local ax, ay = safe_num(a.x, 0.0), safe_num(a.y, 0.0)
            local avx, avy = safe_num(a.vx, 0.0), safe_num(a.vy, 0.0)
            local pv_x, pv_y = safe_num(a.pref_vx, avx), safe_num(a.pref_vy, avy)
            local ra = max_safe(safe_num(a.r, 10.0), 0.1)
            local vmax = max_safe(safe_num(a.max_speed, 200.0), 1e-3)
            local nvx, nvy = pv_x, pv_y
            for j = 1, n do
                if i ~= j then
                    local b = agents[j]
                    local rx, ry = safe_num(b.x, 0.0) - ax, safe_num(b.y, 0.0) - ay
                    local dist2 = rx * rx + ry * ry
                    if dist2 < nd2 then
                        local rb = max_safe(safe_num(b.r, 10.0), 0.1)
                        local comb_r = ra + rb
                        local rvx, rvy = avx - safe_num(b.vx, 0.0), avy - safe_num(b.vy, 0.0)
                        local ux, uy, nx, ny
                        if dist2 > comb_r * comb_r then
                            local wx, wy = rvx - rx * inv_tau, rvy - ry * inv_tau
                            local wlen = math_sqrt(wx * wx + wy * wy)
                            if wlen > 1e-9 then
                                local rad_t = comb_r * inv_tau
                                if wlen < rad_t then
                                    nx, ny = wx / wlen, wy / wlen
                                    ux, uy = nx * (rad_t - wlen), ny * (rad_t - wlen)
                                end
                            end
                        else
                            local dist = math_sqrt(max_safe(dist2, 1e-12))
                            nx, ny = -rx / dist, -ry / dist
                            local push = (comb_r - dist) / step_dt
                            ux, uy = nx * push, ny * push
                        end
                        if ux ~= nil then
                            -- Project candidate velocity onto ORCA half-plane (0.5 responsibility share)
                            local px, py = avx + 0.5 * ux, avy + 0.5 * uy
                            local pen = (nvx - px) * nx + (nvy - py) * ny
                            if pen < 0.0 then nvx, nvy = nvx - pen * nx, nvy - pen * ny end
                        end
                    end
                end
            end
            local spd = math_sqrt(nvx * nvx + nvy * nvy)
            if spd > vmax then local sc = vmax / spd; nvx, nvy = nvx * sc, nvy * sc end
            out[i] = { x = ax + nvx * step_dt, y = ay + nvy * step_dt, vx = nvx, vy = nvy }
        end
        return out
    end

    -- 25.8 2D Blue Noise Threshold Mask (native Void-and-Cluster) & Point Distribution
    function B.blue_noise_mask_2d(size, seed)
        local sz = math_floor(clamp(safe_num(size, 32), 4, 128))
        local sd = math_floor(safe_num(seed, 0))
        local nat = B.core()
        if nat and raw_type(nat.blue_noise_2d) == "function" then
            local ok, res = pcall(nat.blue_noise_2d, sz, sd)
            if ok and raw_type(res) == "table" and #res == sz * sz then return res end
        end
        -- Deterministic fallback threshold mask
        local out, N = {}, sz * sz
        for i = 0, N - 1 do
            local x, y = i % sz, math_floor(i / sz)
            out[i + 1] = ((x * 52.9829189 + y * 0.06711056 + sd * 0.381966) % 1.0)
        end
        return out
    end

    function B.blue_noise_2d(w, h, n_pts, seed)
        local wi, hi = max_safe(safe_num(w, 1.0), 1e-3), max_safe(safe_num(h, 1.0), 1e-3)
        local N = math_floor(clamp(safe_num(n_pts, 64), 1, 4096))
        local sd = math_floor(safe_num(seed, 1337))
        local st = (sd % 2147483647); if st <= 0 then st = 1337 end
        local function rng()
            st = (st * 48271) % 2147483647
            return st / 2147483647.0
        end
        local pts = {}
        local hw, hh = wi * 0.5, hi * 0.5
        for i = 1, N do
            local k_cands = min_safe(i * 2 + 4, 20)
            local best_x, best_y, best_d2 = rng() * wi, rng() * hi, -1.0
            for _ = 1, k_cands do
                local cx, cy = rng() * wi, rng() * hi
                local min_d2 = math_huge
                for j = 1, i - 1 do
                    local dx = math_abs(cx - pts[j][1]); if dx > hw then dx = wi - dx end
                    local dy = math_abs(cy - pts[j][2]); if dy > hh then dy = hi - dy end
                    local d2 = dx * dx + dy * dy
                    if d2 < min_d2 then min_d2 = d2 end
                end
                if min_d2 > best_d2 then best_d2 = min_d2; best_x, best_y = cx, cy end
            end
            pts[i] = { best_x, best_y }
        end
        return pts
    end

    -- 25.9 2D Wave Function Collapse Solver (Shannon-entropy min-cell + AC-3 propagation)
    -- rules: array of tiles { id, weight, adj = { n={...}, e={...}, s={...}, w={...} } }
    function B.wfc_2d(w, h, rules, seed, max_attempts)
        local wi, hi = math_floor(clamp(safe_num(w, 8), 1, 128)), math_floor(clamp(safe_num(h, 8), 1, 128))
        local sd = math_floor(safe_num(seed, 42))
        local att = math_floor(clamp(safe_num(max_attempts, 16), 1, 100))
        local nat = B.core()
        if (raw_type(rules) == "string" or raw_type(rules) == "number") and nat and raw_type(nat.wfc_2d) == "function" then
            local ok, res = pcall(nat.wfc_2d, wi, hi, rules, sd)
            if ok and raw_type(res) == "table" then return res end
        end
        if raw_type(rules) ~= "table" or #rules == 0 then return nil end
        local K = #rules
        local weights = {}
        local allow = {} -- allow[dir][t][nt] = true; dirs 1=N(0,-1), 2=E(1,0), 3=S(0,1), 4=W(-1,0)
        local DIR_KEYS = { "n", "e", "s", "w" }
        local DX = { 0, 1, 0, -1 }
        local DY = { -1, 0, 1, 0 }
        for d = 1, 4 do allow[d] = {} end
        for t = 1, K do
            local r = rules[t] or {}
            weights[t] = max_safe(safe_num(r.weight, 1.0), 1e-4)
            local adj = r.adj or {}
            for d = 1, 4 do
                allow[d][t] = {}
                local lst = adj[DIR_KEYS[d]] or adj[d]
                if raw_type(lst) == "table" then
                    for _, nt in ipairs(lst) do allow[d][t][nt] = true end
                else
                    for nt = 1, K do allow[d][t][nt] = true end
                end
            end
        end
        local st = (sd % 2147483647); if st <= 0 then st = 42 end
        local function rng() st = (st * 48271) % 2147483647; return st / 2147483647.0 end
        local N = wi * hi
        for _ = 1, att do
            local dom, cnt = {}, {}
            for i = 1, N do
                dom[i] = {}
                for t = 1, K do dom[i][t] = true end
                cnt[i] = K
            end
            local ok_solve = true
            while true do
                local best_i, best_ent = nil, math_huge
                for i = 1, N do
                    local c = cnt[i]
                    if c == 0 then ok_solve = false; break end
                    if c > 1 then
                        local ent = c + rng() * 1e-3
                        if ent < best_ent then best_ent = ent; best_i = i end
                    end
                end
                if not ok_solve or not best_i then break end
                -- Weighted collapse
                local wsum = 0.0
                for t = 1, K do if dom[best_i][t] then wsum = wsum + weights[t] end end
                local pick, r = nil, rng() * wsum
                for t = 1, K do
                    if dom[best_i][t] then
                        r = r - weights[t]; pick = t
                        if r <= 0.0 then break end
                    end
                end
                for t = 1, K do dom[best_i][t] = (t == pick) end
                cnt[best_i] = 1
                -- AC-3 queue propagation
                local q, qh, qt = { best_i }, 1, 1
                while qh <= qt and ok_solve do
                    local ci = q[qh]; qh = qh + 1
                    local cy = math_floor((ci - 1) / wi) + 1
                    local cx = ((ci - 1) % wi) + 1
                    for d = 1, 4 do
                        local nx, ny = cx + DX[d], cy + DY[d]
                        if nx >= 1 and nx <= wi and ny >= 1 and ny <= hi then
                            local ni = (ny - 1) * wi + nx
                            local changed = false
                            for nt = 1, K do
                                if dom[ni][nt] then
                                    local supported = false
                                    for t = 1, K do
                                        if dom[ci][t] and allow[d][t][nt] then supported = true; break end
                                    end
                                    if not supported then
                                        dom[ni][nt] = false; cnt[ni] = cnt[ni] - 1; changed = true
                                    end
                                end
                            end
                            if cnt[ni] == 0 then ok_solve = false; break end
                            if changed then qt = qt + 1; q[qt] = ni end
                        end
                    end
                end
                if not ok_solve then break end
            end
            if ok_solve then
                local out = {}
                for i = 1, N do
                    for t = 1, K do if dom[i][t] then out[i] = t; break end end
                end
                return out
            end
        end
        return nil
    end

    -- 25.10 B.phys2d Namespace (Rigid Bodies + Joints + Raycast)
    local phys2d = {}
    function phys2d.available()
        local c = B.core()
        return c ~= nil and raw_type(c.phys2d_create) == "function"
    end
    function phys2d.create(scale)
        local c = B.core()
        if not (c and raw_type(c.phys2d_create) == "function") then return nil end
        local ok, h = pcall(c.phys2d_create, safe_num(scale, 1.0))
        return ok and h or nil
    end
    function phys2d.add_body(h, ...)
        local c = B.core()
        if not (c and h and raw_type(c.phys2d_add_body) == "function") then return nil end
        local ok, id = pcall(c.phys2d_add_body, h, ...)
        return ok and id or nil
    end
    function phys2d.add_polygon(h, ...)
        local c = B.core()
        if not (c and h and raw_type(c.phys2d_add_polygon) == "function") then
            return nil, "unsupported: phys2d_add_polygon"
        end
        local ok, id = pcall(c.phys2d_add_polygon, h, ...)
        return ok and id or nil
    end
    function phys2d.add_plane(h, ...)
        local c = B.core()
        if not (c and h and raw_type(c.phys2d_add_plane) == "function") then return nil end
        local ok, cnt = pcall(c.phys2d_add_plane, h, ...)
        return ok and cnt or nil
    end
    function phys2d.add_joint(h, ...)
        local c = B.core()
        if not (c and h and raw_type(c.phys2d_add_joint) == "function") then return nil end
        local ok, id = pcall(c.phys2d_add_joint, h, ...)
        return ok and id or nil
    end
    function phys2d.raycast(h, x0, y0, dx, dy, max_dist)
        local c = B.core()
        if not (c and h and raw_type(c.phys2d_raycast) == "function") then return nil end
        local ok, r1, r2, r3, r4, r5, r6, r7
        if max_dist ~= nil then
            ok, r1, r2, r3, r4, r5, r6, r7 = pcall(c.phys2d_raycast, h, safe_num(x0, 0.0), safe_num(y0, 0.0), safe_num(dx, 1.0), safe_num(dy, 0.0), safe_num(max_dist, 1e6))
        else
            ok, r1, r2, r3, r4, r5, r6, r7 = pcall(c.phys2d_raycast, h, safe_num(x0, 0.0), safe_num(y0, 0.0), safe_num(dx, 1.0), safe_num(dy, 0.0))
        end
        if not ok then return nil end
        if r2 ~= nil then return r1, r2, r3, r4, r5, r6, r7 end
        return r1
    end
    function phys2d.step(h, target_frame, fps, substeps)
        local c = B.core()
        if not (c and h and raw_type(c.phys2d_step) == "function") then return false end
        local ok, res = pcall(c.phys2d_step, h, math_floor(safe_num(target_frame, 0)),
            clamp(safe_num(fps, 60.0), 1.0, 240.0), math_floor(clamp(safe_num(substeps, 4), 1, 32)))
        return (ok and res ~= nil and res ~= false) and res or false
    end
    function phys2d.get_bodies(h)
        local c = B.core()
        if not (c and h and raw_type(c.phys2d_get_bodies) == "function") then return {}, 0 end
        local ok, arr, cnt = pcall(c.phys2d_get_bodies, h)
        if ok and raw_type(arr) == "table" then return arr, cnt or 0 end
        return {}, 0
    end
    function phys2d.destroy(h)
        local c = B.core()
        if not (c and h and raw_type(c.phys2d_destroy) == "function") then return false end
        local ok, res = pcall(c.phys2d_destroy, h)
        return ok and (res == true) or false
    end
    B.phys2d = phys2d

    -- 25.11 GPU Dispatch Wrappers for @SDF_IQ2D@Aul2Box_Shader
    function B.sdf_iq2d_prim(target, opts)
        if not B.has_shader() then return false end
        opts = opts or {}; target = target or "object"
        local w = max_safe(1, math_floor(safe_num(opts.w or (raw_type(obj) == "table" and obj.w) or 1920, 1920)))
        local h = max_safe(1, math_floor(safe_num(opts.h or (raw_type(obj) == "table" and obj.h) or 1080, 1080)))
        local fR, fG, fB = B.hex_to_rgb(opts.fill_color or 0xffffff)
        local oR, oG, oB = B.hex_to_rgb(opts.outline_color or 0x22ccff)
        local gR, gG, gB = B.hex_to_rgb(opts.glow_color or 0x4488ff)
        B.render.pixel(obj,"sdf_iq2d_prim@SDF_IQ2D@Aul2Box_Shader", target, nil, {
            w, h, opts.shape_id or 0, opts.cx or 0.0, opts.cy or 0.0,
            (opts.rot_deg or 0.0) * DEG2RAD, opts.scale or 1.0,
            opts.p0 or 0.45, opts.p1 or 0.35, opts.p2 or 0.08, opts.p3 or -1.0,
            opts.extra0 or 0.08, opts.extra1 or 0.08,
            opts.round_rad or 0.0, opts.onion_thick or 0.0, opts.repeat_mode or 0,
            opts.repeat_p0 or 0.5, opts.repeat_p1 or 0.5,
            opts.outline_w or 0.0, opts.glow_rad or 0.0, opts.glow_int or 0.0,
            fR, fG, fB, opts.fill_alpha or 1.0,
            oR, oG, oB, gR, gG, gB, 0.0
        }, "copy", "clamp")
        return true
    end

    function B.sdf_iq2d_csg(target, opts)
        if not B.has_shader() then return false end
        opts = opts or {}; target = target or "object"
        local w = max_safe(1, math_floor(safe_num(opts.w or (raw_type(obj) == "table" and obj.w) or 1920, 1920)))
        local h = max_safe(1, math_floor(safe_num(opts.h or (raw_type(obj) == "table" and obj.h) or 1080, 1080)))
        local c1R, c1G, c1B = B.hex_to_rgb(opts.col1 or 0x44ccff)
        local c2R, c2G, c2B = B.hex_to_rgb(opts.col2 or 0xff5588)
        B.render.pixel(obj,"sdf_iq2d_csg@SDF_IQ2D@Aul2Box_Shader", target, nil, {
            w, h, opts.csg_op or 3, opts.smooth_k or 0.18, opts.steps or 4.0,
            opts.shape_a or 0, opts.ax or -0.25, opts.ay or 0.0, opts.asize_x or 0.35, opts.asize_y or 0.35, (opts.arot_deg or 0.0) * DEG2RAD,
            opts.shape_b or 1, opts.bx or 0.25, opts.by or 0.0, opts.bsize_x or 0.32, opts.bsize_y or 0.26, (opts.brot_deg or 0.0) * DEG2RAD,
            opts.bevel_w or 16.0, (opts.light_azim_deg or 45.0) * DEG2RAD, opts.spec_str or 0.5,
            c1R, c1G, c1B, c2R, c2G, c2B, 0.0, 0.0
        }, "copy", "clamp")
        return true
    end

    function B.mixbox_blend_gpu(target, src_a, src_b, opts)
        if not B.has_shader() then return false end
        opts = opts or {}; target = target or "object"; src_a = src_a or target
        local tR, tG, tB = B.hex_to_rgb(opts.tint_color or 0xfce300)
        local t2R, t2G, t2B = B.hex_to_rgb(opts.tint2_color or 0x002185)
        B.render.pixel(obj,"mixbox_spectral_blend@SDF_IQ2D@Aul2Box_Shader", target, { src_a, src_b or src_a }, {
            saturate(safe_num(opts.mix, 0.5)), src_b and 1.0 or 0.0, opts.grad_mode or 0.0,
            (opts.grad_angle_deg or 0.0) * DEG2RAD,
            tR, tG, tB, t2R, t2G, t2B, opts.strength or 1.0, 0.0
        }, "copy", "clamp")
        return true
    end

    function B.guided_filter_gpu(target, src, guide, opts)
        if not B.has_shader() then return false end
        opts = opts or {}; target = target or "object"; src = src or target
        local w = max_safe(1, math_floor(safe_num(opts.w or (raw_type(obj) == "table" and obj.w) or 1920, 1920)))
        local h = max_safe(1, math_floor(safe_num(opts.h or (raw_type(obj) == "table" and obj.h) or 1080, 1080)))
        B.render.pixel(obj,"guided_filter_2d_ps@SDF_IQ2D@Aul2Box_Shader", target, { src, guide or src }, {
            w, h, clamp(safe_num(opts.radius, 6.0), 1.0, 32.0), max_safe(safe_num(opts.eps, 0.015), 1e-5),
            guide and 1.0 or 0.0, saturate(safe_num(opts.strength, 1.0)), opts.luma_only and 1.0 or 0.0, 0.0
        }, "copy", "clamp")
        return true
    end

    function B.page_curl_lit(target, front, back, opts)
        if not B.has_shader() then return false end
        opts = opts or {}; target = target or "object"; front = front or target
        local w = max_safe(1, math_floor(safe_num(opts.w or (raw_type(obj) == "table" and obj.w) or 1920, 1920)))
        local h = max_safe(1, math_floor(safe_num(opts.h or (raw_type(obj) == "table" and obj.h) or 1080, 1080)))
        local bR, bG, bB = B.hex_to_rgb(opts.back_color or 0xd8dce8)
        B.render.pixel(obj,"page_curl_lit@SDF_IQ2D@Aul2Box_Shader", target, { front, back or front }, {
            w, h, saturate(safe_num(opts.progress, 0.35)), (opts.angle_deg or 35.0) * DEG2RAD,
            max_safe(safe_num(opts.radius_px, 64.0), 4.0), saturate(safe_num(opts.back_tint, 0.45)),
            saturate(safe_num(opts.shadow_str, 0.75)), clamp(safe_num(opts.spec_str, 0.65), 0.0, 4.0),
            back and 1.0 or 0.0, (opts.light_azim_deg or 40.0) * DEG2RAD,
            (opts.light_elev_deg or 45.0) * DEG2RAD, clamp(safe_num(opts.roughness, 0.28), 0.04, 1.0),
            clamp(safe_num(opts.ambient, 0.25), 0.0, 1.0), bR, bG, bB
        }, "copy", "clamp")
        return true
    end
end
end

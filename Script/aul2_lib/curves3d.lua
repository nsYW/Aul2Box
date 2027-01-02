-- Aul2Box Lazy Submodule: curves3d (PGA3D, Bishop RMF, Rational NURBS, Clothoids, Conformal, Curves)
return function(B, H)
    local raw_type       = _G.type
    local math_abs       = math.abs
    local math_atan2     = math.atan2
    local math_cos       = math.cos
    local math_floor     = math.floor
    local math_max       = math.max
    local math_min       = math.min
    local math_sin       = math.sin
    local math_sqrt      = math.sqrt
    local pcall          = pcall
    local setmt          = setmetatable
    local PI             = math.pi
    local TWO_PI         = 2.0 * math.pi
    local HALF_PI        = 0.5 * math.pi
    local INV_PI         = 1.0 / math.pi
    local min_safe       = H.min_safe
    local max_safe       = H.max_safe
    local clamp          = H.clamp
    local saturate       = H.saturate
    local is_finite      = H.is_finite
    local safe_num       = H.safe_num
    local lerp           = H.lerp
    local vec3_normalize = H.vec3_normalize
    local vec3_cross     = H.vec3_cross

-- ============================================================================
-- 4. 3D Projective Geometric Algebra R_{3,0,1} Motor (B.pga)

do
    local pga = {}
    local Motor = {}
    Motor.__index = Motor

    local function motor_new(s, e23, e31, e12, e01, e02, e03, e0123)
        return setmt({
            s     = s     or 1.0,
            e23   = e23   or 0.0,
            e31   = e31   or 0.0,
            e12   = e12   or 0.0,
            e01   = e01   or 0.0,
            e02   = e02   or 0.0,
            e03   = e03   or 0.0,
            e0123 = e0123 or 0.0,
        }, Motor)
    end
    pga.new = motor_new
    pga.Motor = Motor

    function pga.identity()
        return motor_new(1.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0)
    end

    local function motor_mul(m1, m2)
        local s1, a1, a2, a3, b1, b2, b3, p1 = m1.s, m1.e23, m1.e31, m1.e12, m1.e01, m1.e02, m1.e03, m1.e0123
        local s2, c1, c2, c3, d1, d2, d3, p2 = m2.s, m2.e23, m2.e31, m2.e12, m2.e01, m2.e02, m2.e03, m2.e0123
        local s3 = s1 * s2 - (a1 * c1 + a2 * c2 + a3 * c3)
        local r1 = s1 * c1 + s2 * a1 - (a2 * c3 - a3 * c2)
        local r2 = s1 * c2 + s2 * a2 - (a3 * c1 - a1 * c3)
        local r3 = s1 * c3 + s2 * a3 - (a1 * c2 - a2 * c1)
        local q1 = s1 * d1 + s2 * b1 - p1 * c1 - p2 * a1 - (a2 * d3 - a3 * d2) - (b2 * c3 - b3 * c2)
        local q2 = s1 * d2 + s2 * b2 - p1 * c2 - p2 * a2 - (a3 * d1 - a1 * d3) - (b3 * c1 - b1 * c3)
        local q3 = s1 * d3 + s2 * b3 - p1 * c3 - p2 * a3 - (a1 * d2 - a2 * d1) - (b1 * c2 - b2 * c1)
        local p3 = s1 * p2 + s2 * p1 + (a1 * d1 + a2 * d2 + a3 * d3) + (b1 * c1 + b2 * c2 + b3 * c3)
        return motor_new(s3, r1, r2, r3, q1, q2, q3, p3)
    end
    pga.mul = motor_mul
    Motor.__mul = motor_mul

    local function motor_rev(m)
        return motor_new(m.s, -m.e23, -m.e31, -m.e12, -m.e01, -m.e02, -m.e03, m.e0123)
    end
    pga.rev = motor_rev
    Motor.rev = motor_rev

    local function motor_dual(m)
        return motor_new(m.e0123, m.e01, m.e02, m.e03, m.e23, m.e31, m.e12, m.s)
    end
    pga.dual = motor_dual
    Motor.dual = motor_dual

    -- Exact Study normalization: projects M onto M * ~M = 1
    local function motor_norm(m)
        local s, a1, a2, a3, b1, b2, b3, p = m.s, m.e23, m.e31, m.e12, m.e01, m.e02, m.e03, m.e0123
        local alpha = s * s + a1 * a1 + a2 * a2 + a3 * a3
        if not (alpha > 1e-24) then
            return motor_new(1.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0)
        end
        local inv_sqrt = 1.0 / math_sqrt(alpha)
        local beta = s * p - (a1 * b1 + a2 * b2 + a3 * b3)
        local r4 = -beta * inv_sqrt / alpha
        return motor_new(
            inv_sqrt * s,
            inv_sqrt * a1,
            inv_sqrt * a2,
            inv_sqrt * a3,
            inv_sqrt * b1 - r4 * a1,
            inv_sqrt * b2 - r4 * a2,
            inv_sqrt * b3 - r4 * a3,
            inv_sqrt * p + r4 * s
        )
    end
    pga.norm = motor_norm
    pga.normalize = motor_norm
    Motor.norm = motor_norm
    Motor.normalize = motor_norm

    -- From translation (tx,ty,tz) + Hamilton quaternion (qw,qx,qy,qz) [applied R then T]
    -- Also accepts (tx,ty,tz, qx,qy,qz,qw) or (tx,ty,tz, rx_deg,ry_deg,rz_deg) when 6 args given
    function pga.from_trs(tx, ty, tz, a, b, c, d)
        tx = safe_num(tx, 0.0); ty = safe_num(ty, 0.0); tz = safe_num(tz, 0.0)
        local qw, qx, qy, qz
        if d ~= nil then
            -- 7 args: tx, ty, tz, qx, qy, qz, qw
            qx, qy, qz, qw = safe_num(a, 0.0), safe_num(b, 0.0), safe_num(c, 0.0), safe_num(d, 1.0)
        elseif a ~= nil then
            -- 6 args: tx, ty, tz, rx_deg, ry_deg, rz_deg (Euler ZYX degrees)
            qw, qx, qy, qz = B.quat_from_euler_zyx_deg(safe_num(a, 0.0), safe_num(b, 0.0), safe_num(c, 0.0))
        else
            qw, qx, qy, qz = 1.0, 0.0, 0.0, 0.0
        end
        qw, qx, qy, qz = B.quat_normalize(qw, qx, qy, qz)
        local s = qw
        local a1, a2, a3 = -qx, -qy, -qz
        local b1 = -0.5 * (s * tx + (a2 * tz - a3 * ty))
        local b2 = -0.5 * (s * ty + (a3 * tx - a1 * tz))
        local b3 = -0.5 * (s * tz + (a1 * ty - a2 * tx))
        local p  = -0.5 * (a1 * tx + a2 * ty + a3 * tz)
        return motor_new(s, a1, a2, a3, b1, b2, b3, p)
    end

    function pga.from_axis_angle_trans(ax, ay, az, rad, tx, ty, tz)
        local qw, qx, qy, qz = B.quat_from_axis_angle(safe_num(ax, 0.0), safe_num(ay, 1.0), safe_num(az, 0.0), safe_num(rad, 0.0))
        return pga.from_trs(tx or 0.0, ty or 0.0, tz or 0.0, qx, qy, qz, qw)
    end

    function pga.to_quat_trans(m)
        local s, a1, a2, a3, b1, b2, b3, p = m.s, m.e23, m.e31, m.e12, m.e01, m.e02, m.e03, m.e0123
        local tx = 2.0 * (-s * b1 - p * a1 + (a2 * b3 - a3 * b2))
        local ty = 2.0 * (-s * b2 - p * a2 + (a3 * b1 - a1 * b3))
        local tz = 2.0 * (-s * b3 - p * a3 + (a1 * b2 - a2 * b1))
        return s, -a1, -a2, -a3, tx, ty, tz
    end
    Motor.to_quat_trans = pga.to_quat_trans

    -- Returns 16-element row-major 4x4 column-vector rigid matrix {r00,r01,r02,tx, ...}
    function pga.to_mat4(m)
        local s, a1, a2, a3, b1, b2, b3, p = m.s, m.e23, m.e31, m.e12, m.e01, m.e02, m.e03, m.e0123
        local x, y, z = -a1, -a2, -a3
        local tx = 2.0 * (-s * b1 - p * a1 + (a2 * b3 - a3 * b2))
        local ty = 2.0 * (-s * b2 - p * a2 + (a3 * b1 - a1 * b3))
        local tz = 2.0 * (-s * b3 - p * a3 + (a1 * b2 - a2 * b1))
        return {
            1.0 - 2.0 * (y * y + z * z), 2.0 * (x * y - s * z),       2.0 * (x * z + s * y),       tx,
            2.0 * (x * y + s * z),       1.0 - 2.0 * (x * x + z * z), 2.0 * (y * z - s * x),       ty,
            2.0 * (x * z - s * y),       2.0 * (y * z + s * x),       1.0 - 2.0 * (x * x + y * y), tz,
            0.0,                         0.0,                         0.0,                         1.0,
        }
    end
    Motor.to_mat4 = pga.to_mat4

    -- 18-FLOP fused sandwich product X' = M X ~M for 3D point
    function pga.transform_point(m, px, py, pz)
        local s, a1, a2, a3, b1, b2, b3, p = m.s, m.e23, m.e31, m.e12, m.e01, m.e02, m.e03, m.e0123
        local ux = (a2 * pz - a3 * py) - s * px + b1
        local uy = (a3 * px - a1 * pz) - s * py + b2
        local uz = (a1 * py - a2 * px) - s * pz + b3
        return
            px + 2.0 * ((a2 * uz - a3 * uy) - s * b1 - p * a1),
            py + 2.0 * ((a3 * ux - a1 * uz) - s * b2 - p * a2),
            pz + 2.0 * ((a1 * uy - a2 * ux) - s * b3 - p * a3)
    end
    Motor.transform_point = pga.transform_point

    function pga.transform_dir(m, vx, vy, vz)
        local s, a1, a2, a3 = m.s, m.e23, m.e31, m.e12
        local ux = (a2 * vz - a3 * vy) - s * vx
        local uy = (a3 * vx - a1 * vz) - s * vy
        local uz = (a1 * vy - a2 * vx) - s * vz
        return
            vx + 2.0 * (a2 * uz - a3 * uy),
            vy + 2.0 * (a3 * ux - a1 * uz),
            vz + 2.0 * (a1 * uy - a2 * ux)
    end
    Motor.transform_dir = pga.transform_dir

    -- Closed-form singularity-free exp(B) -> Motor (accepts 6 scalars or bivector table)
    local function motor_exp(w1, w2, w3, v1, v2, v3)
        if raw_type(w1) == "table" then
            local b = w1
            w1 = b.e23 or b[1] or 0.0
            w2 = b.e31 or b[2] or 0.0
            w3 = b.e12 or b[3] or 0.0
            v1 = b.e01 or b[4] or 0.0
            v2 = b.e02 or b[5] or 0.0
            v3 = b.e03 or b[6] or 0.0
        else
            w1 = safe_num(w1, 0.0); w2 = safe_num(w2, 0.0); w3 = safe_num(w3, 0.0)
            v1 = safe_num(v1, 0.0); v2 = safe_num(v2, 0.0); v3 = safe_num(v3, 0.0)
        end
        local phi2 = w1 * w1 + w2 * w2 + w3 * w3
        local phi  = math_sqrt(phi2)
        local gam  = w1 * v1 + w2 * v2 + w3 * v3
        local sc, eta, cphi
        if phi < 1e-3 then
            local phi4 = phi2 * phi2
            cphi = 1.0 - 0.5 * phi2 + phi4 * (1.0 / 24.0)
            sc   = 1.0 - phi2 * (1.0 / 6.0) + phi4 * (1.0 / 120.0)
            eta  = (1.0 / 3.0) - phi2 * (1.0 / 30.0) + phi4 * (1.0 / 840.0)
        else
            local sphi = math_sin(phi)
            cphi = math_cos(phi)
            sc   = sphi / phi
            eta  = (sphi - phi * cphi) / (phi2 * phi)
        end
        local ge = gam * eta
        return motor_new(
            cphi,
            sc * w1,
            sc * w2,
            sc * w3,
            sc * v1 - ge * w1,
            sc * v2 - ge * w2,
            sc * v3 - ge * w3,
            gam * sc
        )
    end
    pga.exp = motor_exp

    -- Closed-form singularity-free log(M) -> {e23,e31,e12,e01,e02,e03} (zero 0/0 at theta->0 and pi)
    local function motor_log(m)
        local s, a1, a2, a3, b1, b2, b3, p = m.s, m.e23, m.e31, m.e12, m.e01, m.e02, m.e03, m.e0123
        if s < 0.0 then
            s, a1, a2, a3, b1, b2, b3, p = -s, -a1, -a2, -a3, -b1, -b2, -b3, -p
        end
        local a2_sq = a1 * a1 + a2 * a2 + a3 * a3
        local a     = math_sqrt(a2_sq)
        local phi   = math_atan2(a, s)
        local invsinc, zeta
        if phi < 1e-3 then
            local phi2 = phi * phi
            local phi4 = phi2 * phi2
            invsinc = 1.0 + phi2 * (1.0 / 6.0) + phi4 * (7.0 / 360.0)
            zeta    = (1.0 / 3.0) + phi2 * (2.0 / 15.0) + phi4 * (2.0 / 63.0)
        else
            invsinc = phi / a
            zeta    = (1.0 - s * invsinc) / a2_sq
        end
        local pz = p * zeta
        local w1, w2, w3 = invsinc * a1, invsinc * a2, invsinc * a3
        local v1 = invsinc * b1 + pz * a1
        local v2 = invsinc * b2 + pz * a2
        local v3 = invsinc * b3 + pz * a3
        return {
            e23 = w1, e31 = w2, e12 = w3,
            e01 = v1, e02 = v2, e03 = v3,
            w1, w2, w3, v1, v2, v3,
        }
    end
    pga.log = motor_log
    Motor.log = motor_log

    -- Bi-invariant Screw Linear Interpolation (ScLERP)
    local function motor_sclerp(m0, m1, t)
        t = safe_num(t, 0.0)
        local dot = m0.s * m1.s + m0.e23 * m1.e23 + m0.e31 * m1.e31 + m0.e12 * m1.e12
        local tgt = m1
        if dot < 0.0 then
            tgt = motor_new(-m1.s, -m1.e23, -m1.e31, -m1.e12, -m1.e01, -m1.e02, -m1.e03, -m1.e0123)
        end
        local rel = motor_mul(motor_rev(m0), tgt)
        local b   = motor_log(rel)
        local inc = motor_exp(b.e23 * t, b.e31 * t, b.e12 * t, b.e01 * t, b.e02 * t, b.e03 * t)
        return motor_norm(motor_mul(m0, inc))
    end
    pga.sclerp = motor_sclerp

    function pga.karcher_mean(motors, weights)
        local n = #(motors or {})
        if n == 0 then return pga.identity() end
        if n == 1 then return motor_norm(motors[1]) end
        local ref = motors[1]
        local s, a1, a2, a3, b1, b2, b3, p = 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0
        local wsum = 0.0
        for i = 1, n do
            local m = motors[i]
            local w = (weights and weights[i]) or (1.0 / n)
            wsum = wsum + math_abs(w)
            local d = ref.s * m.s + ref.e23 * m.e23 + ref.e31 * m.e31 + ref.e12 * m.e12
            if d < 0.0 then w = -w end
            s  = s  + m.s     * w
            a1 = a1 + m.e23   * w; a2 = a2 + m.e31 * w; a3 = a3 + m.e12 * w
            b1 = b1 + m.e01   * w; b2 = b2 + m.e02 * w; b3 = b3 + m.e03 * w
            p  = p  + m.e0123 * w
        end
        if wsum <= 1e-12 then return pga.identity() end
        local cur = motor_norm(motor_new(s, a1, a2, a3, b1, b2, b3, p))
        for _ = 1, 2 do
            local sw1, sw2, sw3, sv1, sv2, sv3 = 0.0, 0.0, 0.0, 0.0, 0.0, 0.0
            local crev = motor_rev(cur)
            for i = 1, n do
                local w = ((weights and weights[i]) or (1.0 / n)) / wsum
                local b = motor_log(motor_mul(crev, motors[i]))
                sw1 = sw1 + b.e23 * w; sw2 = sw2 + b.e31 * w; sw3 = sw3 + b.e12 * w
                sv1 = sv1 + b.e01 * w; sv2 = sv2 + b.e02 * w; sv3 = sv3 + b.e03 * w
            end
            cur = motor_norm(motor_mul(cur, motor_exp(sw1, sw2, sw3, sv1, sv2, sv3)))
        end
        return cur
    end

    function pga.to_array(m)
        return { m.s, m.e23, m.e31, m.e12, m.e01, m.e02, m.e03, m.e0123 }
    end
    function pga.from_array(a)
        return motor_new(a[1], a[2], a[3], a[4], a[5], a[6], a[7], a[8])
    end

    B.pga = pga
end


-- ============================================================================
-- 6. Curves, Bishop RMF, Rational NURBS (GL5), Clothoids & Conformal / SDF

local GL5_X1, GL5_X2, GL5_X3, GL5_X4, GL5_X5 = -0.9061798459386640, -0.5384693101056831, 0.0, 0.5384693101056831, 0.9061798459386640
local GL5_W1, GL5_W2, GL5_W3, GL5_W4, GL5_W5 =  0.2369268850561891,  0.4786286704993665, 0.5688888888888889, 0.4786286704993665, 0.2369268850561891

do
    -- Single-step Wang et al. (2008) Double-Reflection RMF
    local function rmf_double_reflection(x0, y0, z0, t0x, t0y, t0z, r0x, r0y, r0z, x1, y1, z1, t1x, t1y, t1z)
        t0x, t0y, t0z = vec3_normalize(t0x, t0y, t0z)
        t1x, t1y, t1z = vec3_normalize(t1x, t1y, t1z)
        r0x, r0y, r0z = vec3_normalize(r0x, r0y, r0z)
        local v1x, v1y, v1z = x1 - x0, y1 - y0, z1 - z0
        local c1 = v1x * v1x + v1y * v1y + v1z * v1z
        local rLx, rLy, rLz, tLx, tLy, tLz
        if c1 > 1e-24 then
            local inv_c1 = 2.0 / c1
            local k1r = inv_c1 * (v1x * r0x + v1y * r0y + v1z * r0z)
            rLx, rLy, rLz = r0x - k1r * v1x, r0y - k1r * v1y, r0z - k1r * v1z
            local k1t = inv_c1 * (v1x * t0x + v1y * t0y + v1z * t0z)
            tLx, tLy, tLz = t0x - k1t * v1x, t0y - k1t * v1y, t0z - k1t * v1z
        else
            rLx, rLy, rLz = r0x, r0y, r0z
            tLx, tLy, tLz = t0x, t0y, t0z
        end
        local v2x, v2y, v2z = t1x - tLx, t1y - tLy, t1z - tLz
        local c2 = v2x * v2x + v2y * v2y + v2z * v2z
        local r1x, r1y, r1z
        if c2 > 1e-24 then
            local k2 = (2.0 / c2) * (v2x * rLx + v2y * rLy + v2z * rLz)
            r1x, r1y, r1z = rLx - k2 * v2x, rLy - k2 * v2y, rLz - k2 * v2z
        else
            r1x, r1y, r1z = rLx, rLy, rLz
        end
        local d = r1x * t1x + r1y * t1y + r1z * t1z
        r1x, r1y, r1z = vec3_normalize(r1x - d * t1x, r1y - d * t1y, r1z - d * t1z)
        local s1x, s1y, s1z = vec3_cross(t1x, t1y, t1z, r1x, r1y, r1z)
        return r1x, r1y, r1z, s1x, s1y, s1z
    end
    B.rmf_double_reflection = rmf_double_reflection

    -- Exact O(h^4) Wang Double-Reflection Bishop RMF + closed-loop holonomy twist closure
    local function bishop_frame(pts, closed, init_up)
        local n = #(pts or {})
        if n < 2 then return {} end
        local is_closed = (closed == true)
        -- Automatically strip duplicate closing vertex when closed so tangents & holonomy
        -- are computed over the unique ring with zero seam kink, then append frame[1].
        local dup_close = false
        local work = pts
        if is_closed and n >= 3 then
            local p1, pn = pts[1], pts[n]
            local cdx = (pn[1] or 0.0) - (p1[1] or 0.0)
            local cdy = (pn[2] or 0.0) - (p1[2] or 0.0)
            local cdz = (pn[3] or 0.0) - (p1[3] or 0.0)
            if cdx * cdx + cdy * cdy + cdz * cdz < 1e-12 then
                dup_close = true
                work = {}
                for i = 1, n - 1 do work[i] = pts[i] end
            end
        end
        local wn = #work
        if wn < 2 then return {} end
        local T = {}
        local cum_s = {}
        cum_s[1] = 0.0
        for i = 1, wn do
            local p0, p1
            if is_closed then
                p0 = work[(i == 1) and wn or (i - 1)]
                p1 = work[(i == wn) and 1 or (i + 1)]
            else
                p0 = work[(i == 1) and 1 or (i - 1)]
                p1 = work[(i == wn) and wn or (i + 1)]
            end
            local tx, ty, tz = vec3_normalize(
                (p1[1] or 0.0) - (p0[1] or 0.0),
                (p1[2] or 0.0) - (p0[2] or 0.0),
                (p1[3] or 0.0) - (p0[3] or 0.0)
            )
            if tx == 0.0 and ty == 0.0 and tz == 0.0 then
                tx, ty, tz = (i > 1 and T[i - 1][1] or 1.0), (i > 1 and T[i - 1][2] or 0.0), (i > 1 and T[i - 1][3] or 0.0)
            end
            T[i] = { tx, ty, tz }
            if i > 1 then
                local a, b = work[i - 1], work[i]
                local dx = (b[1] or 0.0) - (a[1] or 0.0)
                local dy = (b[2] or 0.0) - (a[2] or 0.0)
                local dz = (b[3] or 0.0) - (a[3] or 0.0)
                cum_s[i] = cum_s[i - 1] + math_sqrt(dx * dx + dy * dy + dz * dz)
            end
        end

        local t0 = T[1]
        local ux, uy, uz
        if raw_type(init_up) == "table" then
            ux, uy, uz = safe_num(init_up[1], 0.0), safe_num(init_up[2], 1.0), safe_num(init_up[3], 0.0)
            if math_abs(t0[1] * ux + t0[2] * uy + t0[3] * uz) > 0.95 then
                ux, uy, uz = (math_abs(t0[1]) < 0.9) and 1.0 or 0.0, (math_abs(t0[1]) < 0.9) and 0.0 or 1.0, 0.0
            end
        else
            if math_abs(t0[1]) < 0.9 then ux, uy, uz = 1.0, 0.0, 0.0 else ux, uy, uz = 0.0, 1.0, 0.0 end
        end
        local d0 = ux * t0[1] + uy * t0[2] + uz * t0[3]
        local r0x, r0y, r0z = vec3_normalize(ux - d0 * t0[1], uy - d0 * t0[2], uz - d0 * t0[3])
        local s0x, s0y, s0z = vec3_cross(t0[1], t0[2], t0[3], r0x, r0y, r0z)

        local frames = {}
        frames[1] = { t = t0, r = { r0x, r0y, r0z }, s = { s0x, s0y, s0z } }

        for i = 1, wn - 1 do
            local xi, xj = work[i], work[i + 1]
            local ti, tj = T[i], T[i + 1]
            local ri = frames[i].r
            local rx, ry, rz, sx, sy, sz = rmf_double_reflection(
                xi[1] or 0.0, xi[2] or 0.0, xi[3] or 0.0,
                ti[1], ti[2], ti[3],
                ri[1], ri[2], ri[3],
                xj[1] or 0.0, xj[2] or 0.0, xj[3] or 0.0,
                tj[1], tj[2], tj[3]
            )
            frames[i + 1] = { t = tj, r = { rx, ry, rz }, s = { sx, sy, sz } }
        end

        if is_closed then
            local xn, x1 = work[wn], work[1]
            local tn, t1 = T[wn], T[1]
            local rn = frames[wn].r
            local r_end_x, r_end_y, r_end_z = rmf_double_reflection(
                xn[1] or 0.0, xn[2] or 0.0, xn[3] or 0.0,
                tn[1], tn[2], tn[3],
                rn[1], rn[2], rn[3],
                x1[1] or 0.0, x1[2] or 0.0, x1[3] or 0.0,
                t1[1], t1[2], t1[3]
            )
            local cos_err = r_end_x * r0x + r_end_y * r0y + r_end_z * r0z
            local sin_err = r_end_x * s0x + r_end_y * s0y + r_end_z * s0z
            local th_err  = math_atan2(sin_err, cos_err)
            local dx = (x1[1] or 0.0) - (xn[1] or 0.0)
            local dy = (x1[2] or 0.0) - (xn[2] or 0.0)
            local dz = (x1[3] or 0.0) - (xn[3] or 0.0)
            local total_len = cum_s[wn] + math_sqrt(dx * dx + dy * dy + dz * dz)
            if total_len > 1e-12 and math_abs(th_err) > 1e-12 then
                local inv_L = 1.0 / total_len
                for i = 2, wn do
                    local ang = -(cum_s[i] * inv_L) * th_err
                    local ca, sa = math_cos(ang), math_sin(ang)
                    local f = frames[i]
                    local fr, fs, ft = f.r, f.s, f.t
                    local nrx = ca * fr[1] + sa * fs[1]
                    local nry = ca * fr[2] + sa * fs[2]
                    local nrz = ca * fr[3] + sa * fs[3]
                    local d = nrx * ft[1] + nry * ft[2] + nrz * ft[3]
                    nrx, nry, nrz = vec3_normalize(nrx - d * ft[1], nry - d * ft[2], nrz - d * ft[3])
                    local nsx, nsy, nsz = vec3_cross(ft[1], ft[2], ft[3], nrx, nry, nrz)
                    f.r = { nrx, nry, nrz }
                    f.s = { nsx, nsy, nsz }
                end
            end
        end
        if dup_close then
            local f1 = frames[1]
            frames[n] = {
                t = { f1.t[1], f1.t[2], f1.t[3] },
                r = { f1.r[1], f1.r[2], f1.r[3] },
                s = { f1.s[1], f1.s[2], f1.s[3] },
            }
        end
        return frames
    end
    B.bishop_frame = bishop_frame
    B.rmf_frames = function(pts, init_up) return bishop_frame(pts, false, init_up) end

    -- Rational Bezier / NURBS + 5-Point Gauss-Legendre Arc-Length Parameterization (B.nurbs)
    local nurbs = {}
    local NurbsMT = {}
    NurbsMT.__index = NurbsMT

    local function nurbs_find_span(n_ctrl, p, u, U)
        -- 1-based Lua knot vector U[1 .. n_ctrl + p + 1]; valid span k in [p+1 .. n_ctrl]
        if u >= U[n_ctrl + 1] then return n_ctrl end
        if u <= U[p + 1] then return p + 1 end
        local lo, hi = p + 1, n_ctrl + 1
        local mid = math_floor(0.5 * (lo + hi))
        while u < U[mid] or u >= U[mid + 1] do
            if u < U[mid] then hi = mid else lo = mid end
            mid = math_floor(0.5 * (lo + hi))
            if hi - lo <= 1 then return lo end
        end
        return mid
    end

    -- Cox-de Boor basis N[0..p] and derivatives d0, d1, d2 (Piegl & Tiller A2.3)
    local _ndu = {}; local _a0 = {}; local _a1 = {}; local _left = {}; local _right = {}
    local _d0 = {}; local _d1 = {}; local _d2 = {}

    local function nurbs_basis_ders(k, u, p, U, max_d)
        local pp1 = p + 1
        _ndu[0] = 1.0
        for j = 1, p do
            _left[j]  = u - U[k + 1 - j]
            _right[j] = U[k + j] - u
            local saved = 0.0
            for r = 0, j - 1 do
                -- Lower triangle: knot differences
                _ndu[j * pp1 + r] = _right[r + 1] + _left[j - r]
                local denom = _ndu[j * pp1 + r]
                local temp = (math_abs(denom) > 1e-15) and (_ndu[r * pp1 + (j - 1)] / denom) or 0.0
                -- Upper triangle: basis functions
                _ndu[r * pp1 + j] = saved + _right[r + 1] * temp
                saved = _left[j - r] * temp
            end
            _ndu[j * pp1 + j] = saved
        end
        for j = 0, p do
            _d0[j] = _ndu[j * pp1 + p]
            _d1[j] = 0.0
            _d2[j] = 0.0
        end
        if max_d <= 0 then return _d0, _d1, _d2 end
        for r = 0, p do
            local s1, s2 = 0, 1
            _a0[0] = 1.0
            for kk = 1, max_d do
                local d = 0.0
                local rk = r - kk
                local pk = p - kk
                local a_cur = (s1 == 0) and _a0 or _a1
                local a_nxt = (s2 == 0) and _a0 or _a1
                if r >= kk then
                    local den = _ndu[(pk + 1) * pp1 + rk]
                    a_nxt[0] = (math_abs(den) > 1e-15) and (a_cur[0] / den) or 0.0
                    d = a_nxt[0] * _ndu[rk * pp1 + pk]
                end
                local j1 = (rk >= -1) and 1 or (-rk)
                local j2 = (r - 1 <= pk) and (kk - 1) or (p - r)
                for j = j1, j2 do
                    local den = _ndu[(pk + 1) * pp1 + (rk + j)]
                    a_nxt[j] = (math_abs(den) > 1e-15) and ((a_cur[j] - a_cur[j - 1]) / den) or 0.0
                    d = d + a_nxt[j] * _ndu[(rk + j) * pp1 + pk]
                end
                if r <= pk then
                    local den = _ndu[(pk + 1) * pp1 + r]
                    a_nxt[kk] = (math_abs(den) > 1e-15) and (-a_cur[kk - 1] / den) or 0.0
                    d = d + a_nxt[kk] * _ndu[r * pp1 + pk]
                end
                if kk == 1 then _d1[r] = d else _d2[r] = d end
                s1, s2 = s2, s1
            end
        end
        local fac = p
        for j = 0, p do _d1[j] = _d1[j] * fac end
        if max_d >= 2 then
            local fac2 = p * (p - 1)
            for j = 0, p do _d2[j] = _d2[j] * fac2 end
        end
        return _d0, _d1, _d2
    end

    function nurbs.new(pts, weights, knots, degree)
        local n = #(pts or {})
        if n < 2 then return nil end
        local p = math_floor(clamp(safe_num(degree, math_min(3, n - 1)), 1, n - 1))
        local w = {}
        for i = 1, n do
            local wi = weights and safe_num(weights[i], 1.0) or 1.0
            if wi < 1e-6 then wi = 1e-6 end
            w[i] = wi
        end
        local U = {}
        local m = n + p + 1
        if raw_type(knots) == "table" and #knots == m then
            for i = 1, m do U[i] = safe_num(knots[i], 0.0) end
        else
            -- Clamped uniform knot vector in [0, 1]
            local interior = n - p - 1
            for i = 1, p + 1 do U[i] = 0.0 end
            for j = 1, interior do U[p + 1 + j] = j / (interior + 1) end
            for i = m - p, m do U[i] = 1.0 end
        end
        local clean_pts = {}
        for i = 1, n do
            local pt = pts[i]
            clean_pts[i] = { safe_num(pt[1], 0.0), safe_num(pt[2], 0.0), safe_num(pt[3], 0.0) }
        end
        return setmt({
            pts    = clean_pts,
            w      = w,
            knots  = U,
            degree = p,
            n      = n,
            u_min  = U[p + 1],
            u_max  = U[n + 1],
        }, NurbsMT)
    end

    local function nurbs_eval_internal(c, u, max_d)
        u = clamp(safe_num(u, c.u_min), c.u_min, c.u_max)
        local p = c.degree
        local k = nurbs_find_span(c.n, p, u, c.knots)
        local d0, d1, d2 = nurbs_basis_ders(k, u, p, c.knots, max_d)
        local pts, w = c.pts, c.w
        local ax0, ay0, az0, aw0 = 0.0, 0.0, 0.0, 0.0
        local ax1, ay1, az1, aw1 = 0.0, 0.0, 0.0, 0.0
        local ax2, ay2, az2, aw2 = 0.0, 0.0, 0.0, 0.0
        local base = k - p
        for j = 0, p do
            local idx = base + j
            local pt = pts[idx]
            local wj = w[idx]
            local b0 = d0[j] * wj
            ax0 = ax0 + b0 * pt[1]; ay0 = ay0 + b0 * pt[2]; az0 = az0 + b0 * pt[3]; aw0 = aw0 + b0
            if max_d >= 1 then
                local b1 = d1[j] * wj
                ax1 = ax1 + b1 * pt[1]; ay1 = ay1 + b1 * pt[2]; az1 = az1 + b1 * pt[3]; aw1 = aw1 + b1
            end
            if max_d >= 2 then
                local b2 = d2[j] * wj
                ax2 = ax2 + b2 * pt[1]; ay2 = ay2 + b2 * pt[2]; az2 = az2 + b2 * pt[3]; aw2 = aw2 + b2
            end
        end
        local inv_w = (aw0 > 1e-15) and (1.0 / aw0) or 0.0
        local px, py, pz = ax0 * inv_w, ay0 * inv_w, az0 * inv_w
        if max_d == 0 then return px, py, pz end
        local dx = (ax1 - aw1 * px) * inv_w
        local dy = (ay1 - aw1 * py) * inv_w
        local dz = (az1 - aw1 * pz) * inv_w
        if max_d == 1 then return px, py, pz, dx, dy, dz end
        local ddx = (ax2 - 2.0 * aw1 * dx - aw2 * px) * inv_w
        local ddy = (ay2 - 2.0 * aw1 * dy - aw2 * py) * inv_w
        local ddz = (az2 - 2.0 * aw1 * dz - aw2 * pz) * inv_w
        local sp2 = dx * dx + dy * dy + dz * dz
        local crx, cry, crz = vec3_cross(dx, dy, dz, ddx, ddy, ddz)
        local kappa = (sp2 > 1e-18) and (math_sqrt(crx * crx + cry * cry + crz * crz) / (sp2 * math_sqrt(sp2))) or 0.0
        return px, py, pz, dx, dy, dz, ddx, ddy, ddz, kappa
    end

    function nurbs.eval(c, u)   return nurbs_eval_internal(c, u, 0) end
    function nurbs.deriv1(c, u) return nurbs_eval_internal(c, u, 1) end
    function nurbs.deriv2(c, u) return nurbs_eval_internal(c, u, 2) end
    NurbsMT.eval   = nurbs.eval
    NurbsMT.deriv1 = nurbs.deriv1
    NurbsMT.deriv2 = nurbs.deriv2

    local function nurbs_speed(c, u)
        local _, _, _, dx, dy, dz = nurbs_eval_internal(c, u, 1)
        return math_sqrt(dx * dx + dy * dy + dz * dz)
    end

    local function nurbs_gl5_seg(c, a, b)
        local mid = 0.5 * (a + b)
        local h   = 0.5 * (b - a)
        if not (h > 0.0) then return 0.0 end
        return h * (
            GL5_W1 * nurbs_speed(c, mid + h * GL5_X1) +
            GL5_W2 * nurbs_speed(c, mid + h * GL5_X2) +
            GL5_W3 * nurbs_speed(c, mid + h * GL5_X3) +
            GL5_W4 * nurbs_speed(c, mid + h * GL5_X4) +
            GL5_W5 * nurbs_speed(c, mid + h * GL5_X5)
        )
    end

    local ArcLutMT = {}
    ArcLutMT.__index = ArcLutMT

    function nurbs.arc_to_u(lut, s)
        local Ltot = lut.total
        if not (Ltot > 1e-15) then return lut.u[0] end
        s = safe_num(s, 0.0)
        if s <= 0.0 then return lut.u[0] end
        if s >= Ltot then return lut.u[lut.M] end
        local lo_i, hi_i = 0, lut.M
        while lo_i + 1 < hi_i do
            local mid = math_floor(0.5 * (lo_i + hi_i))
            if lut.S[mid] < s then lo_i = mid else hi_i = mid end
        end
        local u_lo = lut.u[lo_i]
        local u_hi = lut.u[hi_i]
        local s_lo = lut.S[lo_i]
        local s_hi = lut.S[hi_i]
        local frac = (s_hi > s_lo) and ((s - s_lo) / (s_hi - s_lo)) or 0.0
        local u = u_lo + frac * (u_hi - u_lo)
        local c = lut.curve
        local tol = 1e-8 * Ltot
        local bracket_lo, bracket_hi = u_lo, u_hi
        for _ = 1, 10 do
            local f = s_lo + nurbs_gl5_seg(c, u_lo, u) - s
            if math_abs(f) <= tol then return u end
            if f < 0.0 then bracket_lo = u else bracket_hi = u end
            local df = nurbs_speed(c, u)
            if df > 1e-9 then
                local un = u - f / df
                if un > bracket_lo and un < bracket_hi then
                    u = un
                else
                    u = 0.5 * (bracket_lo + bracket_hi)
                end
            else
                u = 0.5 * (bracket_lo + bracket_hi)
            end
        end
        return u
    end
    ArcLutMT.invert   = nurbs.arc_to_u
    ArcLutMT.arc_to_u = nurbs.arc_to_u

    -- A spline object is reconstructed every frame. Compare its numeric data,
    -- not table identity, and keep cached samples private from editable LUTs.
    local arc_cache
    local function uniform_arc_samples(c, M)
        local n,p = c.n,c.degree
        if M < 32 or n < 2 or n > 17 or p < 1 or p > 5 or p >= n
            or c.u_min ~= 0 or c.u_max ~= 1 then return nil end
        for i = 1,p+1 do
            if c.knots[i] ~= 0 or c.knots[n+i] ~= 1 then return nil end
        end
        for i = 1,n-p-1 do
            if c.knots[p+1+i] ~= i/(n-p) then return nil end
        end
        local hit = arc_cache and arc_cache.M == M and arc_cache.p == p and arc_cache.n == n
        if hit then
            local saved = arc_cache.data
            for i = 1,n do
                local k, pt = (i-1)*4, c.pts[i]
                if saved[k+1] ~= pt[1] or saved[k+2] ~= pt[2] or saved[k+3] ~= pt[3]
                    or saved[k+4] ~= c.w[i] then hit = false; break end
            end
            if hit then return arc_cache.S end
        end
        local core = B.core()
        local batch = core and core.vm_nurbs_arclen
        if raw_type(batch) ~= "function" then return nil end
        local data = {}
        for i = 1,n do
            local k, pt = (i-1)*4, c.pts[i]
            data[k+1],data[k+2],data[k+3],data[k+4] = pt[1],pt[2],pt[3],c.w[i]
        end
        local ok, samples = pcall(batch, data, p, M)
        if not ok or raw_type(samples) ~= "table" or #samples ~= M then return nil end
        local last = 0
        for i = 1,M do
            local s = samples[i]
            if not is_finite(s) or s < last then return nil end
            last = s
        end
        arc_cache = {M=M, p=p, n=n, data=data, S=samples}
        return samples
    end

    function nurbs.build_arclen(c, segments)
        local M = math_floor(clamp(safe_num(segments, 32), 4, 512))
        local u_arr = {}
        local S_arr = {}
        local u0, span = c.u_min, c.u_max - c.u_min
        u_arr[0] = u0
        S_arr[0] = 0.0
        local samples = uniform_arc_samples(c, M)
        if samples then
            for j = 1,M do u_arr[j], S_arr[j] = j/M, samples[j] end
            return setmt({ curve=c, M=M, u=u_arr, S=S_arr, total=S_arr[M] }, ArcLutMT)
        end
        local acc = 0.0
        for j = 1, M do
            local ua = u0 + span * ((j - 1) / M)
            local ub = u0 + span * (j / M)
            acc = acc + nurbs_gl5_seg(c, ua, ub)
            u_arr[j] = ub
            S_arr[j] = acc
        end
        return setmt({ curve = c, M = M, u = u_arr, S = S_arr, total = acc }, ArcLutMT)
    end
    NurbsMT.build_arclen = nurbs.build_arclen
    B.nurbs = nurbs

    -- Euler Spirals / Clothoids: Mielenz/Boersma Fresnel (< 1e-9) + Bertolazzi-Frego G1 Hermite
    local clothoid = {}
    local FRESNEL_F = {
        0.318309844, 9.34626e-8, -0.09676631, 0.000606222,
        0.325539361, 0.325206461, -7.450551455, 32.20380908,
        -78.8035274, 118.5343352, -102.4339798, 39.06207702
    }
    local FRESNEL_G = {
        0.0, 0.101321519, -4.07292e-5, -0.152068115,
        -0.046292605, 1.622793598, -5.199186089, 7.477942354,
        -0.695291507, -15.10996796, 22.28401942, -10.89968491
    }

    local function fresnel_cs(x)
        x = safe_num(x, 0.0)
        local sgn = 1.0
        if x < 0.0 then x = -x; sgn = -1.0 end
        local C, S
        if x <= 1.6 then
            local x2 = x * x
            local x4 = x2 * x2
            local pi2 = PI * PI
            local c_term = x
            local s_term = (PI / 6.0) * x * x2
            C = c_term
            S = s_term
            for n = 0, 10 do
                c_term = c_term * (-pi2 * (4 * n + 1) * x4) / (4.0 * (2 * n + 1) * (2 * n + 2) * (4 * n + 5))
                s_term = s_term * (-pi2 * (4 * n + 3) * x4) / (4.0 * (2 * n + 2) * (2 * n + 3) * (4 * n + 7))
                C = C + c_term
                S = S + s_term
            end
        else
            local inv_x = 1.0 / x
            local inv_x2 = inv_x * inv_x
            local f = FRESNEL_F[12]
            local g = FRESNEL_G[12]
            for i = 11, 1, -1 do
                f = f * inv_x2 + FRESNEL_F[i]
                g = g * inv_x2 + FRESNEL_G[i]
            end
            f = f * inv_x
            g = g * inv_x
            local th = HALF_PI * x * x
            local st, ct = math_sin(th), math_cos(th)
            C = 0.5 + f * st - g * ct
            S = 0.5 - f * ct - g * st
        end
        return sgn * C, sgn * S
    end
    clothoid.fresnel_cs = fresnel_cs

    local function wrap_pi(a)
        a = (a + PI) % TWO_PI
        if a < 0.0 then a = a + TWO_PI end
        return a - PI
    end

    -- Generalized Fresnel moments X0..X2, Y0..Y2 = integral_0^1 t^k {cos,sin}(a/2 t^2 + b t + c) dt
    local function eval_xy_gl5_2panel(a, b, c)
        local x0, x1, x2, y0, y1, y2 = 0.0, 0.0, 0.0, 0.0, 0.0, 0.0
        local half_a = 0.5 * a
        for panel = 0, 1 do
            local mid = 0.25 + 0.5 * panel
            local h   = 0.25
            for k = 1, 5 do
                local gx = (k == 1) and GL5_X1 or (k == 2 and GL5_X2 or (k == 3 and GL5_X3 or (k == 4 and GL5_X4 or GL5_X5)))
                local gw = (k == 1) and GL5_W1 or (k == 2 and GL5_W2 or (k == 3 and GL5_W3 or (k == 4 and GL5_W4 or GL5_W5)))
                local t  = mid + h * gx
                local w  = h * gw
                local ph = (half_a * t + b) * t + c
                local wc = w * math_cos(ph)
                local ws = w * math_sin(ph)
                x0 = x0 + wc;       y0 = y0 + ws
                x1 = x1 + wc * t;   y1 = y1 + ws * t
                x2 = x2 + wc * t*t; y2 = y2 + ws * t*t
            end
        end
        return x0, x1, x2, y0, y1, y2
    end

    local function eval_xy_moments(a, b, c)
        if math_abs(a) < 0.15 then
            return eval_xy_gl5_2panel(a, b, c)
        end
        local sa = (a >= 0.0) and 1.0 or -1.0
        local aa = math_abs(a)
        local z  = math_sqrt(aa * INV_PI)
        local ell = sa * b / math_sqrt(PI * aa)
        local psi = c - (b * b) / (2.0 * a)
        local c0, s0 = fresnel_cs(ell)
        local c1, s1 = fresnel_cs(z + ell)
        local dC, dS = c1 - c0, s1 - s0
        local cp, sp = math_cos(psi), math_sin(psi)
        local inv_z = 1.0 / z
        local X0 = inv_z * (dC * cp - sa * dS * sp)
        local Y0 = inv_z * (sa * dS * cp + dC * sp)
        local ph0 = c
        local ph1 = 0.5 * a + b + c
        local inv_a = 1.0 / a
        local X1 = (math_sin(ph1) - math_sin(ph0) - b * X0) * inv_a
        local Y1 = (math_cos(ph0) - math_cos(ph1) - b * Y0) * inv_a
        local X2 = (math_sin(ph1) - Y0 - b * X1) * inv_a
        local Y2 = (X0 - math_cos(ph1) - b * Y1) * inv_a
        return X0, X1, X2, Y0, Y1, Y2
    end

    function clothoid.fit_g1(x0, y0, th0, x1, y1, th1)
        x0, y0, th0 = safe_num(x0, 0.0), safe_num(y0, 0.0), safe_num(th0, 0.0)
        x1, y1, th1 = safe_num(x1, 0.0), safe_num(y1, 0.0), safe_num(th1, 0.0)
        local dx, dy = x1 - x0, y1 - y0
        local r = math_sqrt(dx * dx + dy * dy)
        if r < 1e-9 then
            return { x0 = x0, y0 = y0, th0 = th0, k0 = 0.0, dk = 0.0, L = 0.0 }
        end
        local phi  = math_atan2(dy, dx)
        local phi0 = wrap_pi(th0 - phi)
        local phi1 = wrap_pi(th1 - phi)
        local delta = phi1 - phi0
        local X = phi0 * INV_PI
        local Y = phi1 * INV_PI
        local xy = X * Y
        local A = (phi0 + phi1) * (
            2.989696028701907
            + xy * (0.716228953608281 - 0.458969738821509 * xy)
            + (-0.502821153340377 + 0.261062141752652 * xy) * (X * X + Y * Y)
        )
        for _ = 1, 12 do
            local _, X1, X2, Y0 = eval_xy_moments(2.0 * A, delta - A, phi0)
            if math_abs(Y0) < 1e-11 then break end
            local dG = X2 - X1
            if math_abs(dG) < 1e-12 then break end
            local step = clamp(Y0 / dG, -2.0, 2.0)
            A = A - step
        end
        local h = eval_xy_moments(2.0 * A, delta - A, phi0)
        if not (h > 1e-9) then h = 1e-9 end
        local L  = r / h
        local k0 = (delta - A) / L
        local dk = (2.0 * A) / (L * L)
        return { x0 = x0, y0 = y0, th0 = th0, k0 = k0, dk = dk, L = L }
    end

    function clothoid.eval(seg, s)
        s = safe_num(s, 0.0)
        local X0, _, _, Y0 = eval_xy_moments(seg.dk * s * s, seg.k0 * s, seg.th0)
        local x  = seg.x0 + s * X0
        local y  = seg.y0 + s * Y0
        local th = seg.th0 + (seg.k0 + 0.5 * seg.dk * s) * s
        local k  = seg.k0 + seg.dk * s
        return x, y, th, k
    end
    B.clothoid = clothoid

    -- Shrink-Free Taubin lambda|mu Contour Smoothing (2D or 3D polyline)
    function B.taubin_smooth(pts, closed, iters, lambda, mu)
        local n = #(pts or {})
        if n < 3 then return pts end
        local it = math_floor(clamp(safe_num(iters, 6), 1, 128))
        local lam = safe_num(lambda, 0.50)
        local muv = safe_num(mu, -0.526315789)
        local out = {}
        local tmp = {}
        for i = 1, n do
            local p = pts[i]
            out[i] = { safe_num(p[1], 0.0), safe_num(p[2], 0.0), safe_num(p[3], 0.0) }
            tmp[i] = { 0.0, 0.0, 0.0 }
        end
        local function pass(src, dst, k)
            for i = 1, n do
                if (not closed) and (i == 1 or i == n) then
                    dst[i][1], dst[i][2], dst[i][3] = src[i][1], src[i][2], src[i][3]
                else
                    local a = src[(i == 1) and n or (i - 1)]
                    local b = src[i]
                    local c = src[(i == n) and 1 or (i + 1)]
                    local lx = 0.5 * (a[1] + c[1]) - b[1]
                    local ly = 0.5 * (a[2] + c[2]) - b[2]
                    local lz = 0.5 * (a[3] + c[3]) - b[3]
                    dst[i][1] = b[1] + k * lx
                    dst[i][2] = b[2] + k * ly
                    dst[i][3] = b[3] + k * lz
                end
            end
        end
        for _ = 1, it do
            pass(out, tmp, lam)
            pass(tmp, out, muv)
        end
        return out
    end

    -- Conformal Mobius 3-Point Builder & Analytic SDF CPU Helpers
    local conformal = {}
    local function cmul(ar, ai, br, bi) return ar * br - ai * bi, ar * bi + ai * br end
    local function csub(ar, ai, br, bi) return ar - br, ai - bi end
    local function cdiv(ar, ai, br, bi)
        local d = br * br + bi * bi
        if d < 1e-18 then return 0.0, 0.0 end
        return (ar * br + ai * bi) / d, (ai * br - ar * bi) / d
    end
    local function csqrt(xr, xi)
        local r = math_sqrt(xr * xr + xi * xi)
        if r < 1e-18 then return 1.0, 0.0 end
        local re = math_sqrt(max_safe(0.5 * (r + xr), 0.0))
        local im = math_sqrt(max_safe(0.5 * (r - xr), 0.0))
        return re, (xi < 0.0) and -im or im
    end

    -- Builds normalized Mobius coefficients (a,b,c,d) mapping (z1,z2,z3) -> (w1,w2,w3)
    function conformal.mobius_from_3pts(z1, z2, z3, w1, w2, w3)
        local function to_01inf(p1, p2, p3)
            local dr, di = csub(p2[1], p2[2], p3[1], p3[2])
            local nr, ni = csub(p2[1], p2[2], p1[1], p1[2])
            local ar, ai = dr, di
            local br, bi = cmul(-p1[1], -p1[2], dr, di)
            local cr, ci = nr, ni
            local er, ei = cmul(-p3[1], -p3[2], nr, ni)
            return ar, ai, br, bi, cr, ci, er, ei
        end
        local a1r, a1i, b1r, b1i, c1r, c1i, d1r, d1i = to_01inf(z1, z2, z3)
        local a2r, a2i, b2r, b2i, c2r, c2i, d2r, d2i = to_01inf(w1, w2, w3)
        -- Compose inv(M2) * M1 where inv(M2) = [d2, -b2; -c2, a2]
        local p1r, p1i = cmul(d2r, d2i, a1r, a1i); local p2r, p2i = cmul(-b2r, -b2i, c1r, c1i)
        local ar, ai = p1r + p2r, p1i + p2i
        local q1r, q1i = cmul(d2r, d2i, b1r, b1i); local q2r, q2i = cmul(-b2r, -b2i, d1r, d1i)
        local br, bi = q1r + q2r, q1i + q2i
        local r1r, r1i = cmul(-c2r, -c2i, a1r, a1i); local r2r, r2i = cmul(a2r, a2i, c1r, c1i)
        local cr, ci = r1r + r2r, r1i + r2i
        local s1r, s1i = cmul(-c2r, -c2i, b1r, b1i); local s2r, s2i = cmul(a2r, a2i, d1r, d1i)
        local dr, di = s1r + s2r, s1i + s2i
        local ad_r, ad_i = cmul(ar, ai, dr, di)
        local bc_r, bc_i = cmul(br, bi, cr, ci)
        local sr, si = csqrt(ad_r - bc_r, ad_i - bc_i)
        ar, ai = cdiv(ar, ai, sr, si); br, bi = cdiv(br, bi, sr, si)
        cr, ci = cdiv(cr, ci, sr, si); dr, di = cdiv(dr, di, sr, si)
        return { ar, ai }, { br, bi }, { cr, ci }, { dr, di }
    end
    B.conformal = conformal


    -- Centripetal Catmull-Rom (scalar 3D + table wrapper), Cubic Bezier 3D & GL5 arc-length
    local function centripetal_catmull_rom(t, p0x, p0y, p0z, p1x, p1y, p1z, p2x, p2y, p2z, p3x, p3y, p3z, alpha)
        local half_a = 0.5 * (alpha == nil and 0.5 or alpha)
        local dx01, dy01, dz01 = p1x - p0x, p1y - p0y, p1z - p0z
        local dx12, dy12, dz12 = p2x - p1x, p2y - p1y, p2z - p1z
        local dx23, dy23, dz23 = p3x - p2x, p3y - p2y, p3z - p2z
        local d01 = dx01 * dx01 + dy01 * dy01 + dz01 * dz01
        local d12 = dx12 * dx12 + dy12 * dy12 + dz12 * dz12
        local d23 = dx23 * dx23 + dy23 * dy23 + dz23 * dz23
        local dt01 = (d01 > 1e-24) and (d01 ^ half_a) or 1e-6
        local dt12 = (d12 > 1e-24) and (d12 ^ half_a) or 1e-6
        local dt23 = (d23 > 1e-24) and (d23 ^ half_a) or 1e-6
        local t0, t1, t2, t3 = 0.0, dt01, dt01 + dt12, dt01 + dt12 + dt23
        local u = t1 + t * dt12
        local w01, w10 = (t1 - u) / dt01, (u - t0) / dt01
        local a1x, a1y, a1z = w01 * p0x + w10 * p1x, w01 * p0y + w10 * p1y, w01 * p0z + w10 * p1z
        local w12, w21 = (t2 - u) / dt12, (u - t1) / dt12
        local a2x, a2y, a2z = w12 * p1x + w21 * p2x, w12 * p1y + w21 * p2y, w12 * p1z + w21 * p2z
        local w23, w32 = (t3 - u) / dt23, (u - t2) / dt23
        local a3x, a3y, a3z = w23 * p2x + w32 * p3x, w23 * p2y + w32 * p3y, w23 * p2z + w32 * p3z
        local inv_t20 = 1.0 / (t2 - t0)
        local b1x = ((t2 - u) * a1x + (u - t0) * a2x) * inv_t20
        local b1y = ((t2 - u) * a1y + (u - t0) * a2y) * inv_t20
        local b1z = ((t2 - u) * a1z + (u - t0) * a2z) * inv_t20
        local inv_t31 = 1.0 / (t3 - t1)
        local b2x = ((t3 - u) * a2x + (u - t1) * a3x) * inv_t31
        local b2y = ((t3 - u) * a2y + (u - t1) * a3y) * inv_t31
        local b2z = ((t3 - u) * a2z + (u - t1) * a3z) * inv_t31
        return w12 * b1x + w21 * b2x, w12 * b1y + w21 * b2y, w12 * b1z + w21 * b2z
    end
    B.centripetal_catmull_rom = centripetal_catmull_rom

    function B.catmull_rom_eval(p0, p1, p2, p3, u, alpha)
        return centripetal_catmull_rom(u,
            p0[1] or 0.0, p0[2] or 0.0, p0[3] or 0.0,
            p1[1] or 0.0, p1[2] or 0.0, p1[3] or 0.0,
            p2[1] or 0.0, p2[2] or 0.0, p2[3] or 0.0,
            p3[1] or 0.0, p3[2] or 0.0, p3[3] or 0.0, alpha)
    end

    function B.bezier3_eval(u, p0, p1, p2, p3)
        local om = 1.0 - u; local om2 = om * om; local u2 = u * u
        return om2 * om * p0 + 3.0 * om2 * u * p1 + 3.0 * om * u2 * p2 + u2 * u * p3
    end
    function B.bezier3_deriv(u, p0, p1, p2, p3)
        local om = 1.0 - u
        return 3.0 * (om * om * (p1 - p0) + 2.0 * om * u * (p2 - p1) + u * u * (p3 - p2))
    end

    local function bezier3_speed(u, x0, y0, z0, x1, y1, z1, x2, y2, z2, x3, y3, z3)
        local om = 1.0 - u
        local k0, k1, k2 = 3.0 * om * om, 6.0 * om * u, 3.0 * u * u
        local dx = k0 * (x1 - x0) + k1 * (x2 - x1) + k2 * (x3 - x2)
        local dy = k0 * (y1 - y0) + k1 * (y2 - y1) + k2 * (y3 - y2)
        local dz = k0 * (z1 - z0) + k1 * (z2 - z1) + k2 * (z3 - z2)
        return math_sqrt(dx * dx + dy * dy + dz * dz)
    end
    local function bezier3_gl5_panel(a, b, x0, y0, z0, x1, y1, z1, x2, y2, z2, x3, y3, z3)
        local mid, h = 0.5 * (a + b), 0.5 * (b - a)
        return h * (
            GL5_W1 * bezier3_speed(mid + h * GL5_X1, x0, y0, z0, x1, y1, z1, x2, y2, z2, x3, y3, z3) +
            GL5_W2 * bezier3_speed(mid + h * GL5_X2, x0, y0, z0, x1, y1, z1, x2, y2, z2, x3, y3, z3) +
            GL5_W3 * bezier3_speed(mid + h * GL5_X3, x0, y0, z0, x1, y1, z1, x2, y2, z2, x3, y3, z3) +
            GL5_W4 * bezier3_speed(mid + h * GL5_X4, x0, y0, z0, x1, y1, z1, x2, y2, z2, x3, y3, z3) +
            GL5_W5 * bezier3_speed(mid + h * GL5_X5, x0, y0, z0, x1, y1, z1, x2, y2, z2, x3, y3, z3)
        )
    end
    local function bezier3_add_quad_roots(cuts, a, b, c)
        if math_abs(a) <= 1e-12 then
            if math_abs(b) > 1e-12 then
                local r = -c / b
                if r > 1e-9 and r < 1.0 - 1e-9 then cuts[#cuts + 1] = r end
            end
            return
        end
        local disc = b * b - 4.0 * a * c
        if disc >= 0.0 then
            local sd = math_sqrt(disc)
            local inv2a = 0.5 / a
            local r1 = (-b - sd) * inv2a
            local r2 = (-b + sd) * inv2a
            if r1 > 1e-9 and r1 < 1.0 - 1e-9 then cuts[#cuts + 1] = r1 end
            if r2 > 1e-9 and r2 < 1.0 - 1e-9 then cuts[#cuts + 1] = r2 end
        end
    end
    local function bezier3_arc_length(u, x0, y0, z0, x1, y1, z1, x2, y2, z2, x3, y3, z3)
        if not (u > 0.0) then return 0.0 end
        if u > 1.0 then u = 1.0 end
        -- Fixed breakpoints (uniform 1/8 grid + real roots of component derivatives dx,dy,dz = 0)
        -- guarantee exact cusp splitting and strict monotonicity s(u2) >= s(u1) for u2 > u1.
        local cuts = { 0.125, 0.25, 0.375, 0.5, 0.625, 0.75, 0.875 }
        local ax = 3.0 * (x3 - 3.0 * x2 + 3.0 * x1 - x0)
        local bx = 6.0 * (x2 - 2.0 * x1 + x0)
        local cx = 3.0 * (x1 - x0)
        local ay = 3.0 * (y3 - 3.0 * y2 + 3.0 * y1 - y0)
        local by = 6.0 * (y2 - 2.0 * y1 + y0)
        local cy = 3.0 * (y1 - y0)
        local az = 3.0 * (z3 - 3.0 * z2 + 3.0 * z1 - z0)
        local bz = 6.0 * (z2 - 2.0 * z1 + z0)
        local cz = 3.0 * (z1 - z0)
        bezier3_add_quad_roots(cuts, ax, bx, cx)
        bezier3_add_quad_roots(cuts, ay, by, cy)
        bezier3_add_quad_roots(cuts, az, bz, cz)
        table.sort(cuts)
        local total, prev = 0.0, 0.0
        for i = 1, #cuts do
            local t = cuts[i]
            if t >= u then break end
            if t - prev > 1e-12 then
                total = total + bezier3_gl5_panel(prev, t, x0, y0, z0, x1, y1, z1, x2, y2, z2, x3, y3, z3)
                prev = t
            end
        end
        if u - prev > 1e-12 then
            total = total + bezier3_gl5_panel(prev, u, x0, y0, z0, x1, y1, z1, x2, y2, z2, x3, y3, z3)
        end
        return total
    end
    B.bezier3_arc_length = bezier3_arc_length

    function B.bezier3_invert_arc_length(s, x0, y0, z0, x1, y1, z1, x2, y2, z2, x3, y3, z3, total_len)
        if not (s > 0.0) then return 0.0 end
        local Ltot = total_len or bezier3_arc_length(1.0, x0, y0, z0, x1, y1, z1, x2, y2, z2, x3, y3, z3)
        if not (Ltot > 1e-24) then return 0.0 end
        if s >= Ltot then return 1.0 end
        local lo, hi, u = 0.0, 1.0, s / Ltot
        local tol = 1e-11 * Ltot
        for _ = 1, 10 do
            local err = bezier3_arc_length(u, x0, y0, z0, x1, y1, z1, x2, y2, z2, x3, y3, z3) - s
            if math_abs(err) <= tol then return u end
            if err < 0.0 then lo = u else hi = u end
            local spd = bezier3_speed(u, x0, y0, z0, x1, y1, z1, x2, y2, z2, x3, y3, z3)
            if spd > 1e-9 then
                local un = u - err / spd
                u = (un > lo and un < hi) and un or (0.5 * (lo + hi))
            else
                u = 0.5 * (lo + hi)
            end
        end
        return u
    end

    local GL7_X = { -0.9491079123427585, -0.7415311855993945, -0.4058451513773972, 0.0,
                     0.4058451513773972,  0.7415311855993945,  0.9491079123427585 }
    local GL7_W = {  0.1294849661688697,  0.2797053914892766,  0.3818300505051189, 0.4179591836734694,
                     0.3818300505051189,  0.2797053914892766,  0.1294849661688697 }
    function B.arc_length_integrate(speed_fn, u0, u1)
        local half, mid, sum = 0.5 * (u1 - u0), 0.5 * (u0 + u1), 0.0
        for i = 1, 7 do sum = sum + GL7_W[i] * speed_fn(mid + half * GL7_X[i]) end
        return sum * half
    end
    function B.arc_length_table(curve_fn, segments)
        segments = segments or 32
        local eps = 1e-4
        local function speed(u)
            local u0, u1 = max_safe(0.0, u - eps), min_safe(1.0, u + eps)
            local x0, y0, z0 = curve_fn(u0)
            local x1, y1, z1 = curve_fn(u1)
            local inv = 1.0 / max_safe(u1 - u0, 1e-9)
            local dx, dy, dz = (x1 - x0) * inv, (y1 - y0) * inv, ((z1 or 0.0) - (z0 or 0.0)) * inv
            return math_sqrt(dx * dx + dy * dy + dz * dz)
        end
        local cum = { [0] = 0.0 }
        local total = 0.0
        for i = 1, segments do
            total = total + B.arc_length_integrate(speed, (i - 1) / segments, i / segments)
            cum[i] = total
        end
        return { cum = cum, total = max_safe(total, 1e-9), segments = segments, curve_fn = curve_fn }
    end
    function B.arc_length_eval(tbl, s_norm)
        local target = saturate(s_norm) * tbl.total
        local lo, hi = 0, tbl.segments
        while lo + 1 < hi do
            local mid = math_floor((lo + hi) * 0.5)
            if tbl.cum[mid] < target then lo = mid else hi = mid end
        end
        local frac = (target - tbl.cum[lo]) / max_safe(tbl.cum[hi] - tbl.cum[lo], 1e-9)
        return tbl.curve_fn((lo + frac) / tbl.segments)
    end

    function B.one_euro_new(f_min, beta, d_cutoff, x0)
        return { f_min = f_min or 1.0, beta = beta or 0.05, d_cut = d_cutoff or 1.0, x_hat = x0, dx_hat = 0.0 }
    end
    local function oe_alpha(cutoff, dt)
        local tau = 1.0 / (TWO_PI * max_safe(cutoff, 1e-4))
        return 1.0 / (1.0 + tau / max_safe(dt, 1e-6))
    end
    function B.one_euro_step(st, x, dt)
        if st.x_hat == nil then st.x_hat = x; st.dx_hat = 0.0; return x end
        local dx = (x - st.x_hat) / max_safe(dt, 1e-6)
        local ad = oe_alpha(st.d_cut, dt)
        st.dx_hat = ad * dx + (1.0 - ad) * st.dx_hat
        local ax = oe_alpha(st.f_min + st.beta * math_abs(st.dx_hat), dt)
        st.x_hat = ax * x + (1.0 - ax) * st.x_hat
        return st.x_hat
    end

    -- A paused preview can render a frame repeatedly. Always filter from
    -- the previous frame, without advancing peak decay or the One Euro state.
    local spectrum_fields = {"smooth84", "prev_log", "peak84", "peak_vel", "peak_wait"}
    function B.spectrum_begin_frame(st, frame)
        local prev = st.before_frame
        local replay = frame == st.last_frame and prev ~= nil
        if not prev then
            prev = {x = {}, dx = {}}
            st.before_frame = prev
        end
        local src, dst = st, prev
        if replay then src, dst = prev, st end
        dst.flux_env = src.flux_env
        for k = 1, #spectrum_fields do
            local key = spectrum_fields[k]
            local a = src[key]
            if a then
                local b = dst[key] or {}
                dst[key] = b
                for i = 1, 84 do b[i] = a[i] end
            end
        end
        if st.oe84 then
            for i = 1, 84 do
                local oe = st.oe84[i]
                if replay then oe.x_hat, oe.dx_hat = prev.x[i], prev.dx[i]
                else prev.x[i], prev.dx[i] = oe.x_hat, oe.dx_hat end
            end
        end
    end

    function B.spectrum_push(history, snapshot, limit, replay)
        if replay then
            history[1] = snapshot
        else
            table.insert(history, 1, snapshot)
            if #history > limit then table.remove(history) end
        end
    end

    function B.fabrik_solve(joints, target, iters, tol, pole)
        local n = #(joints or {})
        if n < 2 then return joints end
        iters = iters or 8; tol = tol or 1e-3
        local tx = (target and target[1]) or 0.0
        local ty = (target and target[2]) or 0.0
        local tz = (target and target[3]) or 0.0
        if pole == nil then
            local nat = B.core()
            if nat and raw_type(nat.fabrik_solve) == "function" then
                local flat = {}
                for i = 1, n do
                    local j = joints[i]
                    local b = (i - 1) * 3
                    flat[b + 1] = safe_num(j[1], 0.0)
                    flat[b + 2] = safe_num(j[2], 0.0)
                    flat[b + 3] = safe_num(j[3], 0.0)
                end
                local ok, res = pcall(nat.fabrik_solve, flat, safe_num(tx, 0.0), safe_num(ty, 0.0), safe_num(tz, 0.0), iters, tol)
                if ok and raw_type(res) == "table" and #res >= n * 3 then
                    local out = {}
                    for i = 1, n do
                        local b = (i - 1) * 3
                        out[i] = { res[b + 1], res[b + 2], res[b + 3] }
                    end
                    return out
                end
            end
        end
        local pts, lens, total_len = {}, {}, 0.0
        for i = 1, n do
            local j = joints[i]
            pts[i] = { j[1] or 0.0, j[2] or 0.0, j[3] or 0.0 }
        end
        for i = 1, n - 1 do
            local dx, dy, dz = pts[i+1][1]-pts[i][1], pts[i+1][2]-pts[i][2], pts[i+1][3]-pts[i][3]
            local l = math_sqrt(dx*dx + dy*dy + dz*dz)
            lens[i] = l; total_len = total_len + l
        end
        local root = { pts[1][1], pts[1][2], pts[1][3] }
        local rdx, rdy, rdz = tx - root[1], ty - root[2], tz - root[3]
        local rdist = math_sqrt(rdx*rdx + rdy*rdy + rdz*rdz)
        if rdist >= total_len then
            local inv = (rdist > 1e-9) and (1.0 / rdist) or 0.0
            for i = 1, n - 1 do
                if inv > 0.0 then
                    pts[i+1][1] = pts[i][1] + rdx * inv * lens[i]
                    pts[i+1][2] = pts[i][2] + rdy * inv * lens[i]
                    pts[i+1][3] = pts[i][3] + rdz * inv * lens[i]
                else
                    pts[i+1][1] = pts[i][1] + lens[i]
                    pts[i+1][2] = pts[i][2]
                    pts[i+1][3] = pts[i][3]
                end
            end
            return pts
        end
        local pole_iters = (iters > 1) and math_max(1, math_floor(iters * 0.5)) or 1
        for iter = 1, iters do
            if iter > pole_iters or not pole then
                local ex, ey, ez = pts[n][1] - tx, pts[n][2] - ty, pts[n][3] - tz
                if (ex*ex + ey*ey + ez*ez) <= tol * tol then break end
            end
            if pole and n >= 3 and iter <= pole_iters then
                local pw = 0.12 * (1.0 - (iter - 1) / (pole_iters + 1.0))
                local px, py, pz = pole[1] or 0.0, pole[2] or 0.0, pole[3] or 0.0
                for i = 2, n - 1 do
                    pts[i][1] = lerp(pts[i][1], px, pw)
                    pts[i][2] = lerp(pts[i][2], py, pw)
                    pts[i][3] = lerp(pts[i][3], pz, pw)
                end
            end
            pts[n][1], pts[n][2], pts[n][3] = tx, ty, tz
            for i = n - 1, 1, -1 do
                local dx, dy, dz = pts[i][1]-pts[i+1][1], pts[i][2]-pts[i+1][2], pts[i][3]-pts[i+1][3]
                local d = math_sqrt(dx*dx + dy*dy + dz*dz)
                if d > 1e-12 then
                    local lam = lens[i] / d
                    pts[i][1], pts[i][2], pts[i][3] = pts[i+1][1]+dx*lam, pts[i+1][2]+dy*lam, pts[i+1][3]+dz*lam
                else
                    pts[i][1], pts[i][2], pts[i][3] = pts[i+1][1]+lens[i], pts[i+1][2], pts[i+1][3]
                end
            end
            pts[1][1], pts[1][2], pts[1][3] = root[1], root[2], root[3]
            for i = 1, n - 1 do
                local dx, dy, dz = pts[i+1][1]-pts[i][1], pts[i+1][2]-pts[i][2], pts[i+1][3]-pts[i][3]
                local d = math_sqrt(dx*dx + dy*dy + dz*dz)
                if d > 1e-12 then
                    local lam = lens[i] / d
                    pts[i+1][1], pts[i+1][2], pts[i+1][3] = pts[i][1]+dx*lam, pts[i][2]+dy*lam, pts[i][3]+dz*lam
                else
                    pts[i+1][1], pts[i+1][2], pts[i+1][3] = pts[i][1]+lens[i], pts[i][2], pts[i][3]
                end
            end
        end
        return pts
    end

    local function eval_ccr_seg(u, x0, y0, z0, x1, y1, z1, x2, y2, z2, x3, y3, z3)
        if raw_type(B.centripetal_catmull_rom) == "function" then
            return B.centripetal_catmull_rom(u, x0, y0, z0, x1, y1, z1, x2, y2, z2, x3, y3, z3, 0.5)
        end
        local dx12, dy12, dz12 = x2 - x1, y2 - y1, z2 - z1
        local m1x, m1y, m1z = (x2 - x0) * 0.5, (y2 - y0) * 0.5, (z2 - z0) * 0.5
        local m2x, m2y, m2z = (x3 - x1) * 0.5, (y3 - y1) * 0.5, (z3 - z1) * 0.5
        return (((m1x + m2x - 2 * dx12) * u + (3 * dx12 - 2 * m1x - m2x)) * u + m1x) * u + x1,
               (((m1y + m2y - 2 * dy12) * u + (3 * dy12 - 2 * m1y - m2y)) * u + m1y) * u + y1,
               (((m1z + m2z - 2 * dz12) * u + (3 * dz12 - 2 * m1z - m2z)) * u + m1z) * u + z1
    end

    local function eval_tcb_seg(u, x0, y0, z0, x1, y1, z1, x2, y2, z2, x3, y3, z3, T, C, Bs)
        local a1 = 0.5 * (1 - T) * (1 + Bs) * (1 + C); local b1 = 0.5 * (1 - T) * (1 - Bs) * (1 - C)
        local a2 = 0.5 * (1 - T) * (1 + Bs) * (1 - C); local b2 = 0.5 * (1 - T) * (1 - Bs) * (1 + C)
        local dx01, dy01, dz01 = x1 - x0, y1 - y0, z1 - z0
        local dx12, dy12, dz12 = x2 - x1, y2 - y1, z2 - z1
        local dx23, dy23, dz23 = x3 - x2, y3 - y2, z3 - z2
        local m1x, m1y, m1z = a1 * dx01 + b1 * dx12, a1 * dy01 + b1 * dy12, a1 * dz01 + b1 * dz12
        local m2x, m2y, m2z = a2 * dx12 + b2 * dx23, a2 * dy12 + b2 * dy23, a2 * dz12 + b2 * dz23
        return (((m1x + m2x - 2 * dx12) * u + (3 * dx12 - 2 * m1x - m2x)) * u + m1x) * u + x1,
               (((m1y + m2y - 2 * dy12) * u + (3 * dy12 - 2 * m1y - m2y)) * u + m1y) * u + y1,
               (((m1z + m2z - 2 * dz12) * u + (3 * dz12 - 2 * m1z - m2z)) * u + m1z) * u + z1
    end

    function B.build_spline_evaluator(cfg)
        local ctype = cfg.ctype
        local n_ctrl = cfg.n_ctrl
        local cx, cy, cz = cfg.cx, cfg.cy, cfg.cz
        local is_loop = cfg.is_loop
        local function safe_clamp(v, lo, hi, def)
            return clamp(safe_num(v, def), lo, hi)
        end
        local eval_curve, nurbs_arclut
        local has_handles = (raw_type(cfg.handles_in) == "table" or raw_type(cfg.handles_out) == "table")
        if ctype == "bezier_handles" or ctype == 5 or ((ctype == 1 or ctype == "bezier") and has_handles) then
            local h_in = (raw_type(cfg.handles_in) == "table") and cfg.handles_in or nil
            local h_out = (raw_type(cfg.handles_out) == "table") and cfg.handles_out or nil
            local h_abs = (cfg.handles_absolute == true)
            local segs = is_loop and n_ctrl or math_max(1, n_ctrl - 1)
            local function getp(k)
                if is_loop then local ii = ((k - 1) % n_ctrl) + 1; return cx[ii], cy[ii], cz[ii] end
                if k < 1 then k = 1 elseif k > n_ctrl then k = n_ctrl end
                return cx[k], cy[k], cz[k]
            end
            local function read_h(tbl, idx)
                if not tbl then return nil end
                local h = tbl[idx]
                if raw_type(h) ~= "table" then return nil end
                return safe_num(h.x ~= nil and h.x or h[1], 0.0),
                       safe_num(h.y ~= nil and h.y or h[2], 0.0),
                       safe_num(h.z ~= nil and h.z or h[3], 0.0)
            end
            eval_curve = function(u)
                if n_ctrl <= 1 then return cx[1] or 0.0, cy[1] or 0.0, cz[1] or 0.0 end
                local uu = math_max(0.0, math_min(1.0, safe_num(u, 0.0)))
                local s = uu * segs
                local i = math_max(0, math_min(segs - 1, math_floor(s)))
                local f = math_max(0.0, math_min(1.0, s - i))
                local k1 = i + 1
                local k2 = is_loop and ((i + 1) % n_ctrl + 1) or math_min(n_ctrl, k1 + 1)
                local p1x, p1y, p1z = cx[k1], cy[k1], cz[k1]
                local p2x, p2y, p2z = cx[k2], cy[k2], cz[k2]
                local h1x, h1y, h1z
                local ox, oy, oz = read_h(h_out, k1)
                if ox ~= nil then
                    if h_abs then h1x, h1y, h1z = ox, oy, oz
                    else h1x, h1y, h1z = p1x + ox, p1y + oy, p1z + oz end
                else
                    local p0x, p0y, p0z = getp(k1 - 1)
                    h1x, h1y, h1z = p1x + (p2x - p0x) / 6.0, p1y + (p2y - p0y) / 6.0, p1z + (p2z - p0z) / 6.0
                end
                local h2x, h2y, h2z
                local ix, iy, iz = read_h(h_in, k2)
                if ix ~= nil then
                    if h_abs then h2x, h2y, h2z = ix, iy, iz
                    else h2x, h2y, h2z = p2x + ix, p2y + iy, p2z + iz end
                else
                    local p3x, p3y, p3z = getp(k2 + 1)
                    h2x, h2y, h2z = p2x - (p3x - p1x) / 6.0, p2y - (p3y - p1y) / 6.0, p2z - (p3z - p1z) / 6.0
                end
                local om = 1.0 - f
                local om2, f2 = om * om, f * f
                local b0, b1, b2, b3 = om2 * om, 3.0 * om2 * f, 3.0 * om * f2, f2 * f
                return b0 * p1x + b1 * h1x + b2 * h2x + b3 * p2x,
                       b0 * p1y + b1 * h1y + b2 * h2y + b3 * p2y,
                       b0 * p1z + b1 * h1z + b2 * h2z + b3 * p2z
            end
        elseif ctype == 3 and B.nurbs then
            local n_pts, weights = {}, {}
            local w_mid = safe_clamp(cfg.nurbs_w_mid, 0.1, 10.0, 1.0)
            for i = 1, n_ctrl do
                n_pts[i] = { cx[i], cy[i], cz[i] }
                weights[i] = (i > 1 and i < n_ctrl) and w_mid or 1.0
            end
            if is_loop and n_ctrl >= 3 then
                n_pts[#n_pts + 1] = { cx[1], cy[1], cz[1] }
                weights[#weights + 1] = 1.0
            end
            local nurbs_obj = B.nurbs.new(n_pts, weights, nil, math_max(1, math_min(#n_pts - 1, math_floor(safe_clamp(cfg.nurbs_deg, 1, 5, 3)))))
            nurbs_arclut = nurbs_obj:build_arclen(64)
            eval_curve = function(u) return nurbs_obj:eval(u) end
        elseif ctype == 1 or ctype == 3 then
            if n_ctrl == 2 then
                if is_loop then
                    local dx, dy, dz = cx[2] - cx[1], cy[2] - cy[1], cz[2] - cz[1]
                    local dl = math_sqrt(dx * dx + dy * dy + dz * dz)
                    local px_o, py_o = (dl > 1e-4) and (-dy * 0.35) or 0.0, (dl > 1e-4) and (dx * 0.35) or 0.0
                    eval_curve = function(u)
                        if u <= 0.5 then
                            local f = u * 2.0; local om = 1 - f; local om2, f2 = om * om, f * f
                            local b0, b1, b2, b3 = om2 * om, 3 * om2 * f, 3 * om * f2, f2 * f
                            local h1x, h1y, h1z = cx[1] + dx * 0.33 + px_o, cy[1] + dy * 0.33 + py_o, cz[1] + dz * 0.33
                            local h2x, h2y, h2z = cx[1] + dx * 0.67 + px_o, cy[1] + dy * 0.67 + py_o, cz[1] + dz * 0.67
                            return b0 * cx[1] + b1 * h1x + b2 * h2x + b3 * cx[2], b0 * cy[1] + b1 * h1y + b2 * h2y + b3 * cy[2], b0 * cz[1] + b1 * h1z + b2 * h2z + b3 * cz[2]
                        else
                            local f = (u - 0.5) * 2.0; local om = 1 - f; local om2, f2 = om * om, f * f
                            local b0, b1, b2, b3 = om2 * om, 3 * om2 * f, 3 * om * f2, f2 * f
                            local h1x, h1y, h1z = cx[1] + dx * 0.67 - px_o, cy[1] + dy * 0.67 - py_o, cz[1] + dz * 0.67
                            local h2x, h2y, h2z = cx[1] + dx * 0.33 - px_o, cy[1] + dy * 0.33 - py_o, cz[1] + dz * 0.33
                            return b0 * cx[2] + b1 * h1x + b2 * h2x + b3 * cx[1], b0 * cy[2] + b1 * h1y + b2 * h2y + b3 * cy[1], b0 * cz[2] + b1 * h1z + b2 * h2z + b3 * cz[1]
                        end
                    end
                else
                    eval_curve = function(u) return cx[1] + (cx[2] - cx[1]) * u, cy[1] + (cy[2] - cy[1]) * u, cz[1] + (cz[2] - cz[1]) * u end
                end
            elseif n_ctrl == 3 then
                if is_loop then
                    local h1x, h1y, h1z = cx[3] + (cx[3] - cx[2]) * (2.0 / 3.0), cy[3] + (cy[3] - cy[2]) * (2.0 / 3.0), cz[3] + (cz[3] - cz[2]) * (2.0 / 3.0)
                    local h2x, h2y, h2z = cx[1] - (cx[2] - cx[1]) * (2.0 / 3.0), cy[1] - (cy[2] - cy[1]) * (2.0 / 3.0), cz[1] - (cz[2] - cz[1]) * (2.0 / 3.0)
                    eval_curve = function(u)
                        if u <= 0.5 then
                            local f = u * 2.0; local om = 1 - f; local b0, b1, b2 = om * om, 2 * om * f, f * f
                            return b0 * cx[1] + b1 * cx[2] + b2 * cx[3], b0 * cy[1] + b1 * cy[2] + b2 * cy[3], b0 * cz[1] + b1 * cz[2] + b2 * cz[3]
                        else
                            local f = (u - 0.5) * 2.0; local om = 1 - f; local om2, f2 = om * om, f * f
                            local b0, b1, b2, b3 = om2 * om, 3 * om2 * f, 3 * om * f2, f2 * f
                            return b0 * cx[3] + b1 * h1x + b2 * h2x + b3 * cx[1], b0 * cy[3] + b1 * h1y + b2 * h2y + b3 * cy[1], b0 * cz[3] + b1 * h1z + b2 * h2z + b3 * cz[1]
                        end
                    end
                else
                    eval_curve = function(u)
                        local om = 1 - u; local b0, b1, b2 = om * om, 2 * om * u, u * u
                        return b0 * cx[1] + b1 * cx[2] + b2 * cx[3], b0 * cy[1] + b1 * cy[2] + b2 * cy[3], b0 * cz[1] + b1 * cz[2] + b2 * cz[3]
                    end
                end
            elseif n_ctrl == 4 then
                if is_loop then
                    local h1x, h1y, h1z = 2 * cx[4] - cx[3], 2 * cy[4] - cy[3], 2 * cz[4] - cz[3]
                    local h2x, h2y, h2z = 2 * cx[1] - cx[2], 2 * cy[1] - cy[2], 2 * cz[1] - cz[2]
                    eval_curve = function(u)
                        if u <= 0.5 then
                            local f = u * 2.0; local om = 1 - f; local om2, f2 = om * om, f * f
                            local b0, b1, b2, b3 = om2 * om, 3 * om2 * f, 3 * om * f2, f2 * f
                            return b0 * cx[1] + b1 * cx[2] + b2 * cx[3] + b3 * cx[4], b0 * cy[1] + b1 * cy[2] + b2 * cy[3] + b3 * cy[4], b0 * cz[1] + b1 * cz[2] + b2 * cz[3] + b3 * cz[4]
                        else
                            local f = (u - 0.5) * 2.0; local om = 1 - f; local om2, f2 = om * om, f * f
                            local b0, b1, b2, b3 = om2 * om, 3 * om2 * f, 3 * om * f2, f2 * f
                            return b0 * cx[4] + b1 * h1x + b2 * h2x + b3 * cx[1], b0 * cy[4] + b1 * h1y + b2 * h2y + b3 * cy[1], b0 * cz[4] + b1 * h1z + b2 * h2z + b3 * cz[1]
                        end
                    end
                else
                    eval_curve = function(u)
                        local om = 1 - u; local om2, u2 = om * om, u * u
                        local b0, b1, b2, b3 = om2 * om, 3 * om2 * u, 3 * om * u2, u2 * u
                        return b0 * cx[1] + b1 * cx[2] + b2 * cx[3] + b3 * cx[4], b0 * cy[1] + b1 * cy[2] + b2 * cy[3] + b3 * cy[4], b0 * cz[1] + b1 * cz[2] + b2 * cz[3] + b3 * cz[4]
                    end
                end
            else
                local segs = is_loop and n_ctrl or (n_ctrl - 1)
                local function getp(k)
                    if is_loop then local ii = ((k - 1) % n_ctrl) + 1; return cx[ii], cy[ii], cz[ii] end
                    if k < 1 then k = 1 elseif k > n_ctrl then k = n_ctrl end
                    return cx[k], cy[k], cz[k]
                end
                eval_curve = function(u)
                    local s = u * segs; local i = math_max(0, math_min(segs - 1, math_floor(s)))
                    local f = math_max(0.0, math_min(1.0, s - i))
                    local p0x, p0y, p0z = getp(i); local p1x, p1y, p1z = getp(i + 1); local p2x, p2y, p2z = getp(i + 2); local p3x, p3y, p3z = getp(i + 3)
                    local h1x, h1y, h1z = p1x + (p2x - p0x) / 6, p1y + (p2y - p0y) / 6, p1z + (p2z - p0z) / 6
                    local h2x, h2y, h2z = p2x - (p3x - p1x) / 6, p2y - (p3y - p1y) / 6, p2z - (p3z - p1z) / 6
                    local om = 1 - f; local om2, f2 = om * om, f * f
                    local b0, b1, b2, b3 = om2 * om, 3 * om2 * f, 3 * om * f2, f2 * f
                    return b0 * p1x + b1 * h1x + b2 * h2x + b3 * p2x, b0 * p1y + b1 * h1y + b2 * h2y + b3 * p2y, b0 * p1z + b1 * h1z + b2 * h2z + b3 * p2z
                end
            end
        elseif ctype == 4 then
            local segs = is_loop and n_ctrl or (n_ctrl - 1)
            eval_curve = function(u)
                if segs < 1 then return cx[1], cy[1], cz[1] end
                local s = u * segs
                local i = math_max(0, math_min(segs - 1, math_floor(s)))
                local f = math_max(0.0, math_min(1.0, s - i))
                local i1 = i + 1
                local i2 = is_loop and ((i + 1) % n_ctrl + 1) or math_min(n_ctrl, i1 + 1)
                return cx[i1] + (cx[i2] - cx[i1]) * f, cy[i1] + (cy[i2] - cy[i1]) * f, cz[i1] + (cz[i2] - cz[i1]) * f
            end
        else
            local segs = is_loop and n_ctrl or (n_ctrl - 1)
            local T, C, Bs = safe_clamp(cfg.tcb_t, -1, 1, 0), safe_clamp(cfg.tcb_c, -1, 1, 0), safe_clamp(cfg.tcb_b, -1, 1, 0)
            local function getp(k)
                if is_loop then local ii = ((k - 1) % n_ctrl) + 1; return cx[ii], cy[ii], cz[ii] end
                if k < 1 then return 2 * cx[1] - cx[2], 2 * cy[1] - cy[2], 2 * cz[1] - cz[2]
                elseif k > n_ctrl then return 2 * cx[n_ctrl] - cx[n_ctrl - 1], 2 * cy[n_ctrl] - cy[n_ctrl - 1], 2 * cz[n_ctrl] - cz[n_ctrl - 1] end
                return cx[k], cy[k], cz[k]
            end
            eval_curve = function(u)
                local s = u * segs; local i = math_max(0, math_min(segs - 1, math_floor(s)))
                local f = math_max(0.0, math_min(1.0, s - i))
                local p0x, p0y, p0z = getp(i); local p1x, p1y, p1z = getp(i + 1); local p2x, p2y, p2z = getp(i + 2); local p3x, p3y, p3z = getp(i + 3)
                if ctype == 2 then return eval_tcb_seg(f, p0x, p0y, p0z, p1x, p1y, p1z, p2x, p2y, p2z, p3x, p3y, p3z, T, C, Bs) end
                return eval_ccr_seg(f, p0x, p0y, p0z, p1x, p1y, p1z, p2x, p2y, p2z, p3x, p3y, p3z)
            end
        end
        return eval_curve, nurbs_arclut
    end
end

end

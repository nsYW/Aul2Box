-- Frozen Script2 reference for the parity test only.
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

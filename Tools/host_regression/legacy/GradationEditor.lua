-- Test-only implementation of the four methods called by the legacy effects.
-- Use ExEdit's public getpixel/putpixel API. No dereferencing lightuserdata.
local M, gradients = {}, {}
local function clamp(x, high)
    return math.max(0, math.min(x, high))
end
local function stops(points, rgb)
    local out = {}
    for i, p in ipairs(points) do
        local v = p.value
        local values = rgb and {math.floor(v/65536)%256, math.floor(v/256)%256, v%256}
                        or {clamp(v/100, 1)}
        out[i] = {x=clamp(p.point, 100), values=values, index=i}
    end
    assert(#out > 0, "missing gradient stops")
    table.sort(out, function(a,b) return a.x < b.x or (a.x == b.x and a.index < b.index) end)
    return out
end
function M.SetGradationData(id, colors, alpha)
    gradients[id] = {stops(colors, true), stops(alpha, false)}
    M.writes = (M.writes or 0) + 1
end
local function sample(points, x, power)
    if x < points[1].x then return unpack(points[1].values) end
    for j=2,#points do
        local a,b = points[j-1], points[j]
        if x < b.x then
            local t = (x-a.x)/(b.x-a.x)
            t = t < 0.5 and 0.5*(2*t)^power or 1-0.5*(2-2*t)^power
            local out = {}
            for k,v in ipairs(a.values) do
                out[k] = v+(b.values[k]-v)*t
            end
            return unpack(out)
        end
    end
    return unpack(points[#points].values)
end
function M.Gradation(id, x, power)
    local g = gradients[id] or gradients[0]
    local r,gc,b = sample(g[1], x, power)
    return r,gc,b,sample(g[2], x, power)
end
local function pixel(id, x, power)
    local r,g,b,a = M.Gradation(id,x,power)
    return math.floor(r+0.5),math.floor(g+0.5),math.floor(b+0.5),math.floor(a*255+0.5)
end
local function setup()
    obj.pixeloption("type","rgb")
    obj.pixeloption("put","obj")
    obj.pixeloption("blend",0)
end
function M.SetGradationImage(id, data, w,h, power, x0,x1)
    setup()
    for x=0,w-1 do
        local r,g,b,a = pixel(id, x0+(x1-x0)*x/math.max(1,w-1),power)
        for y=0,h-1 do obj.putpixel(x,y,r,g,b,a) end
    end
end
function M.ColorReMap_Luminance(id, data, w,h, power, start, scale)
    setup()
    for y=0,h-1 do
        for x=0,w-1 do
            local r,g,b = obj.getpixel(x,y,"rgb")
            local luma = (0.299*r+0.587*g+0.114*b)/255
            obj.putpixel(x,y,pixel(id, (luma-start/4096)*scale*100,power))
        end
    end
end
M.SetGradationData(0,{{point=0,value=0},{point=100,value=0xffffff}},
                      {{point=0,value=100},{point=100,value=100}})
GradationEditor=M
return M

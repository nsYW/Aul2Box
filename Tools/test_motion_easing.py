"""Exercise the shared easing API, track scripts and actual Bezier slot publisher in LuaJIT."""

from pathlib import Path

import verify_all as v


SCRIPT = Path(__file__).resolve().parents[1] / "Script"
PACK = SCRIPT / "[Aul2Box_Pack]"


def bundle(name):
    path = PACK / name
    return dict(v.split_bundle(path.read_text(encoding="utf-8"), path.stem))


def program():
    curves = bundle("@Aul2Box_Ease.tra2")
    spline = bundle("@Aul2Box_Spline.obj2")
    editor = spline["ベジェ曲線エディタ"]
    init, _ = v._parse_header_bindings(editor, 0)
    yield v._build_mock_host_lua(SCRIPT)
    for name, src in (
        ("lib", (SCRIPT / "aul2box.lua").read_text(encoding="utf-8")),
        ("quick", curves["かんたん緩急"]),
        ("track", curves["解析補間"]),
        ("legacy", curves["ベジェ速度"]),
        ("publish", spline["ベジェ軌道"]),
        ("editor", editor),
        ("init", init),
    ):
        yield f'local {name} = assert(loadstring([====[{src}]====], "{name}"))'
    yield "local exedit = {}"
    for ext, count in (("anm2", 17), ("obj2", 11), ("cam2", 1)):
        path = SCRIPT / "[ExEdit_Plus]" / f"@ExEdit_Plus.{ext}"
        scripts = v.split_bundle(path.read_text(encoding="utf-8"), path.stem)
        moving = [(name, code) for name, code in scripts if "--select@ease_mode:" in code]
        assert len(moving) == count, (path, len(moving))
        for name, code in moving:
            pre, _ = v._parse_header_bindings(code, 0)
            yield f'exedit["{name}"] = {{assert(loadstring([====[{pre}]====])),assert(loadstring([====[{code}]====],"{name}"))}}'
    yield r"""
package.preload.aul2box = lib
local B = require("aul2box")
local function near(x, y, eps)
    assert(math.abs(x - y) < (eps or 1e-11), tostring(x).." vs "..tostring(y))
end
local function run(fn, t, ...)
    local params = {...}
    local function point(key, i)
        if key == "param" then return unpack(params) end
        if key == "index" then return t end
        if key == "num" then return 2 end
        if key == "time" then return (i or t) * 4 end
        if key == 0 then return 17 end
        if key == 1 then return -13 end
    end
    return setfenv(fn, setmetatable({obj={getpoint=point}}, {__index=_G}))()
end
local o = {time=0.75, totaltime=4}
assert(B.motion_time(o, 0) == o.time)
assert(B.motion_time({time=1,totaltime=0}, 1, 12) == 1)
assert(B.motion_ease(o, 1.2, 0) == 1.2)
local seen = {}
for id=0,50 do
    local signature = {}
    for k=0,32 do
        local t = k / 32
        local y = B.motion_ease(o, t, 1, id)
        assert(math.abs(y) < 3)
        if k == 0 or k == 32 then assert(y == t) end
        if id >= 1 and id <= 41 and k > 0 and k < 32 then
            near(y, B.ease(id,t))
            near(run(track, t, 0, id), 17 - 30 * y)
        end
        near(run(track, t, 12, id), 17 - 30 * y)
        near(run(quick, t, id, 0), 17 - 30 * y)
        o.time = t * o.totaltime
        near(B.motion_time(o, 1, id), y * o.totaltime)
        signature[k+1] = string.format("%.8f",y)
    end
    local key = table.concat(signature,",")
    assert(not seen[key], "duplicate preset "..id)
    seen[key] = true
end
-- Nonuniform key times, using the remapped time instead of the playhead.
do
    local times = {0,1,4,6,10}
    local vals = {0,20,80,130,200}
    local function check(scope, expected)
        local function point(k,i)
            if k=="param" then return 1,scope end
            if k=="num" then return #vals end
            if k=="timecontrol" then return i=="time" and 4 or (times[2]==4 and 1 or 2) end
            if k=="index" then return 0 end
            if k=="time" then return times[(i or 0)+1] end
            return vals[k+1]
        end
        near(setfenv(quick,setmetatable({obj={getpoint=point}},{__index=_G}))(),expected)
    end
    for mode,want in ipairs({80,80,80,86,80,80}) do check(mode-1,want) end
    vals[3]=75
    for mode,want in ipairs({75,80,75,86,75,75}) do check(mode-1,want) end
    -- The even-skip option has nothing to remove when only one interior point exists.
    times,vals={0,1,4},{0,35,70}
    check(3,70)
    times,vals={0,4,8},{0,25,70}
    check(3,25)
    check(2,35)
end
assert(B.motion_ease(o, 0.75, 1, 35) > 1)
near(B.motion_ease(o, 0.25, 1, 2), 0.0625)
near(B.motion_ease(o, 0.25, 3, 0, 0, 1/3, 0, 2/3, 0), 0.25^3)
local curve = B.motion_ease(o, 0.5, 3, 0, 1, 0.2, 2, 0.8, 2)
assert(curve > 1)
near(run(track, 0.5, 14, 1, 0.2, 2, 0.8, 2), 17 - 30 * curve)
near(run(track, 0.25, 12, 2, 0, 0, 0, 0, 1), 17 - 30 * 0.0625)

_G._AUL2_BUS = nil
near(B.motion_ease(o, 0.25, 2, 0, 7), 0.25)
near(run(legacy, 0.25, 2, 0.2, 0.2, 0.4, 0.4, 0, 7), 17 - 30 * 0.25)
local host = __aul2_make_obj(30, 120, 1, 4, false)
local function draw(slot, pts)
    setfenv(publish, setmetatable({obj=host, bg_slot=slot, bg_segs=(#pts-2)/6,
        bg_size=240, bg_pts=pts}, {__index=_G}))()
end
draw(7, {-120,120, -40,120, 40,120, 120,-120})
draw(16, {-120,120, -80,120, -40,-60, 0,-60, 40,-60, 80,-120, 120,-120})
near(B.motion_ease(o, 0.5, 2, 0, 16), 0.75)
near(B.motion_ease(o, 0.5, 2, 0, 7), 0.125)
for _,t in ipairs({0, 0.125, 0.251, 0.5, 0.999, 1}) do
    local y = B.motion_ease(o, t, 2, 0, 7)
    near(y, t^3, 1.2e-5)
    near(run(track, t, 13, 7), 17 - 30*y)
    near(run(legacy, t, 2, 0, 0, 0, 0, 0, 7), 17 - 30*y)
end
_G._AUL2_BUS.bezier = nil
near(B.motion_ease(o, 0.5, 2, 0, 7), 0.125)
_G._AUL2_BUS.bezier_slots[7].lut[128] = 0/0
near(B.motion_ease(o, 0.5, 2, 0, 7), 0.5)

local function render(params, saving, drag)
    local env = setmetatable({obj=host}, {__index=_G})
    setfenv(init, env)()
    for k,v in pairs(params) do env[k]=v end
    local draws, labels, clears, anchors = 0, 0, 0, 0
    host.getinfo = function(k) if k=="saving" then return saving end; return 0 end
    host.setanchor = function(name, n)
        assert(name=="cg_pts" and n==2)
        anchors = anchors+1
        if drag then env[name]=drag end
    end
    host.clearbuffer = function() clears=clears+1 end
    host.load = function(k, label)
        assert(k=="text" and #label>0)
        labels=labels+1
    end
    host.drawpoly = function(v, n, a)
        assert(n==3 and #v>0 and #v%3==0 and a==1)
        local ramp=false
        for _,p in ipairs(v) do
            assert(#p==7 and math.abs(p[1])<1000 and math.abs(p[2])<1000)
            for j=4,6 do assert(0<=p[j] and p[j]<=p[7] and p[7]<=1) end
            if p[7]==0 then ramp=true end
        end
        assert(ramp)
        draws = draws + 1
    end
    setfenv(editor,env)()
    local visible = env.cg_view==2 or (not saving and env.cg_view==0)
    assert(draws==(visible and 1 or 0) and draws+clears==1)
    assert((labels>0)==(visible and env.cg_values==1))
    assert((anchors==1)==(visible and not saving and env.cg_input==0))
    return _G._AUL2_BUS.bezier[env.cg_slot]
end
for id=0,50 do
    local rec = render({cg_input=2,cg_preset=id,cg_slot=11},false)
    assert(rec.preset==id and rec.low<=0 and rec.high>=1)
    for _,u in ipairs({0,0.00023,0.341,0.5,0.745,0.9999,1}) do
        near(B.motion_slot(u,11), B.motion_ease(nil,u,1,id))
    end
end
render({cg_input=2,cg_preset=35,cg_slot=11},true)
assert(render({cg_input=1,cg_slot=11},false).preset==nil)
local rec=render({},false)
near(rec.x1,0.25); near(rec.y1,0.1); near(rec.x2,0.25); near(rec.y2,1)
local curve = render({},false,{-100,-250, 90,-120})
assert(curve.y1>1 and curve.lut[128]>1 and curve~=rec)
local u=0.37615
local expected=B.cubic_bezier_ease(u,0.1875,1.75,0.78125,1.1)
local consumer=__aul2_make_obj(30,240,1,8,false)
consumer.frame_s,consumer.frame=12,18
near(B.motion_ease(consumer,u,2,0,1), expected)
near(run(track,u,13,1),17-30*expected)
near(run(legacy,u,2,0,0,0,0,0,1),17-30*expected)
for _,field in ipairs({"scene_id","originframe","is_reference"}) do
    local old=consumer[field]
    consumer[field]=field=="is_reference" and true or 999
    near(B.motion_ease(consumer,u,2,0,1),u)
    consumer[field]=old
end
local clock={getpoint=function(k) return ({time=0.5,framerate=60,frame_s=0})[k] end}
near(B.motion_ease(clock,u,2,0,1),expected)
clock.getpoint=function(k) return ({time=0.25,framerate=60,frame_s=0})[k] end
near(B.motion_ease(clock,u,2,0,1),u)
render({cg_view=2, cg_input=1, cg_values=0, cg_cursor=0, cg_y1=-3, cg_y2=4},true)
render({cg_view=1},false)
render({cg_input=1,cg_x1=0,cg_y1=0,cg_x2=1,cg_y2=1},true)
near(B.motion_ease(consumer,u,2,0,1),u)

local function simulate(name, mode, frame, reverse)
    local o=__aul2_make_obj(frame,90,frame/30,3,false)
    local env=setmetatable({obj=o}, {__index=_G})
    local pair=exedit[name]
    setfenv(pair[1],env)()
    assert(env.ease_mode==0 and env.ease_id==12)
    env.ease_mode,env.ease_id=mode,2
    if name=="ランダム配置" then o.track2=1 end
    if name=="ランダム間隔で落ちながら登場" then o.track1=0 end
    if name=="カウンター" then o.track1=60 end
    if name:find("登場") then o.track0=reverse and -1 or 1 end
    if name=="星" or name=="雪" or name=="雨" then o.track0=6 end
    local trace={}
    local function record(v)
        if type(v)=="table" then
            for _,x in ipairs(v) do record(x) end
        elseif type(v)=="number" then
            assert(math.abs(v)<math.huge, name)
            trace[#trace+1]=string.format("%.10g",v)
        elseif type(v)=="string" then trace[#trace+1]=v end
    end
    local function capture(...)
        for i=1,select("#",...) do record((select(i,...))) end
    end
    local function transform()
        capture(o.ox,o.oy,o.oz,o.rx,o.ry,o.rz,o.alpha,o.zoom,o.aspect)
    end
    o.draw=function(...) capture(...); transform() end
    o.setoption=function(k,v) if k=="camera_param" then capture(v.tx,v.ty,v.tz,v.rz) end end
    o.load,o.effect,o.drawpoly,o.pixelshader=capture,capture,capture,capture
    local read=o.getvalue
    o.getvalue=function(k,t,...)
        if k=="x" then return 160*(t or o.time) end
        return read(k,t,...)
    end
    if mode==2 then B.publish_ease(o,1,0.25,0.1,0.25,1) end
    setfenv(pair[2],env)()
    transform()
    return table.concat(trace,","),o
end
for name in pairs(exedit) do
    local changed=false
    for _,frame in ipairs({4,8,13,17,23,44,55}) do
        local base=simulate(name,0,frame)
        if base~=simulate(name,1,frame) then changed=true end
        assert(simulate(name,2,frame)==simulate(name,3,frame),name.." slot mismatch")
    end
    assert(changed,name.." ignored preset")
end
local _,entry=simulate("拡大縮小して登場",1,9)
local _,exit=simulate("拡大縮小して登場",1,69,true)
near(entry.zoom,1+2*(1-0.3^2))
near(exit.zoom,1+2*0.3^2)
return "Passed 51 presets, native tracks, editor visibility, slot isolation and 29 ExEdit motion effects"
"""


def main():
    vm = v.LuaJITVM(v.find_luajit_dll(None))
    try:
        ok, message = vm.run("\n".join(program()), "motion_easing")
        if not ok:
            raise RuntimeError(message)
        print(message)
    finally:
        vm.close()


if __name__ == "__main__":
    main()

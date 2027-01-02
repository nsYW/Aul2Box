"""In-memory regression checks for the unit -> rigid-body handoff. No editor required."""
from pathlib import Path

import verify_all as v

SCRIPT = Path(__file__).resolve().parents[1] / "Script"
PACK = SCRIPT / "[Aul2Box_Pack]"


def script():
    yield v._build_mock_host_lua(SCRIPT)
    for name, path in (("aul2box", SCRIPT), ("aul2_unit_engine", PACK)):
        src = (path / (name + ".lua")).read_text("utf-8-sig")
        yield f'package.preload["{name}"]=assert(loadstring([====[{src}]====],"@{name}"))'
    yield "local effects={}"
    for key, file, name in [
        ("body", "Physics2D.anm2", "2D剛体"),
        ("field", "PhysicsWorld.obj2", "2D物理場"),
        ("text", "Text.anm2", "文字標準アニメ"),
        ("vector", "Text3D.obj2", "文字筆画分解"),
    ]:
        path = PACK / ("@Aul2Box_" + file)
        body = dict(v.split_bundle(path.read_text("utf-8-sig"), path.stem))[name]
        setup, _ = v._parse_header_bindings(body, 0)
        yield f'effects.{key}={{assert(loadstring([====[{setup}]====])),assert(loadstring([====[{body}]====],"@{key}"))}}'
    yield r"""
local B,U=require("aul2box"),require("aul2_unit_engine")
B.core=function() return nil end
local function run(key,o,args)
    local env=setmetatable({obj=o},{__index=_G})
    setfenv(effects[key][1],env)()
    for k,v in pairs(args or {}) do env[k]=v end
    setfenv(effects[key][2],env)()
end
local function count(t)
    local n=0
    for _ in pairs(t) do n=n+1 end
    return n
end
local function near(a,b)
    assert(math.abs(a-b)<1e-5, tostring(a).." vs "..tostring(b))
end
local function sample(frame)
    local o=__aul2_make_obj(frame,120,frame/30,4,false)
    o.w,o.h,o.x,o.y,o.layer=72,32,20,12,3
    local function buf(w,h)
        local a={w=w,h=h}
        for i=1,w*h*4 do a[i]=0 end
        return a
    end
    local src=buf(o.w,o.h)
    for y=5,25 do for x=5,66 do
        if (x<=19 and (y<10 or x<10)) or (x>=50 and x<=64 and (x>=59 or y>=21)) then
            src[(y*o.w+x)*4+4]=255
        end
    end end
    local buffers={object=src}
    o.getvalue=function(k) return o[k] end
    o.getpixel=function() return o.w,o.h end
    o.getinfo=function(k) if k=="rendering_id" then return 47 end return false end
    o.getpixeldata=function(k) local b=buffers[k];return b,b.w,b.h end
    o.clearbuffer=function(k,w,h) buffers[k]=buf(w,h) end
    o.copybuffer=function(k,b)
        buffers[k]=assert(buffers[b])
        if k=="object" then o.w,o.h=buffers[k].w,buffers[k].h end
    end
    o.putpixeldata=function(k,b) buffers[k]=b end
    o.draws={}
    o.draw=function(x,y) table.insert(o.draws,{x,y}) end
    o.multiobject=function(n,fn)
        o.num=n
        for i=n-1,0,-1 do
            o.index=i
            fn()
            if o.after then o.after() end
            o.draws[i+1]={o.ox,o.oy,o.rz}
        end
    end
    return o
end
local function world(n) return _AUL2_BUS.phys2d[n] end
local function reset() _G._AUL2_BUS={phys2d={}} end
for mode=1,3 do
    reset()
    local o=sample(0)
    o.ox,o.oy,o.zoom,o.rz=7,9,2,90
    run("body",o,{p2_unit=mode,p2_shape=5})
    local specs=world(1).specs
    assert(count(specs)>=2 and count(specs)==#o.draws, "bad body count "..mode.." "..count(specs))
    for _,sp in pairs(specs) do
        local d=o.draws[sp.index+1]
        near(sp.px,20+d[1]);near(sp.py,12+d[2])
        assert(sp.hull and #sp.hull>=3)
    end
    assert(o.draws[1][2]<o.draws[#o.draws][2])
    near(o.ox,7);near(o.oy,9)
end
reset()
local a,b=sample(0),sample(0)
a.num,b.num,a.index,b.index=2,2,0,1
a.ox,b.ox=-35,42
a.sx,b.sy=0.5,1.5
run("body",a);run("body",b)
local specs=world(1).specs
near(specs[3001].px,-15);near(specs[3002].px,62)
near(specs[3001].sx,36);near(specs[3002].sy,48)
near(a.ox,-35);near(b.ox,42)
run("body",sample(0))
assert(count(specs)==1)
reset()
local o=sample(4)
local seen=0
o.after=function()
    run("body",o,{p2_radial=150,p2_twist=20})
    assert(count(world(1).specs)==o.num,"first child lacks siblings")
    seen=seen+1
end
local seg=assert(U.segment_image(o,"radical"))
assert(U.render_segmented_units(o,seg,function() end))
assert(seen==2 and o.draws[1][1]<seg.units[1].cx and o.draws[2][1]>seg.units[2].cx)
assert(not _AUL2_BUS.rigid_layout)
reset()
local nested=sample(0)
nested.num,nested.index,nested.ox=2,1,93
run("body",nested,{p2_unit=2})
assert(#nested.draws==2 and count(world(1).specs)==2)
local prev=sample(0)
prev.num,prev.index,prev.ox=2,0,-93
run("body",prev,{p2_unit=2})
assert(#prev.draws==2 and count(world(1).specs)==4)
for _,sp in pairs(world(1).specs) do
    assert((sp.parent==1)==(sp.px>20))
end
reset()
local first=sample(0)
run("body",first,{p2_unit=3,p2_world_id=5})
local fall=sample(9)
run("body",fall,{p2_unit=3,p2_world_id=5})
for i,d in ipairs(fall.draws) do assert(d[2]>first.draws[i][2]) end
local rewind=sample(0)
run("body",rewind,{p2_unit=3,p2_world_id=5})
for i,d in ipairs(rewind.draws) do near(d[1],first.draws[i][1]);near(d[2],first.draws[i][2]) end

-- Real standard text animation emits the unit-engine bridge during multiobject.
for mode=1,3 do
    reset()
    local text=sample(1)
    local called=0
    text.after=function()
        run("body",text,{p2_shape=5})
        local all=world(1).specs
        assert(count(all)==text.num,"incomplete standard text layout")
        called=called+1
    end
    run("text",text,{ta_unit=mode,ta_auto=0,ta_prog=0})
    assert(called==text.num and called>=2,"standard text "..mode.." count "..called)
end

-- When each host character is sub-split, AviUtl can only pass a composite
-- image. The next effect must recover the original masks, even for blank tiles.
reset()
for i=0,1 do
    local o=sample(0)
    o.num,o.index,o.ox=2,i,100*i-50
    run("text",o,{ta_unit=2,ta_auto=0,ta_prog=50})
    assert(_AUL2_BUS.rigid_layout and _AUL2_BUS.rigid_layout.composite)
    local before=o.draws
    o.draws={}
    run("body",o,{p2_shape=5})
    assert(not _AUL2_BUS.rigid_layout)
    assert(count(world(1).specs)==(i+1)*2 and #o.draws==2)
    for j=1,2 do
        near(o.draws[j][1],before[j][1]);near(o.draws[j][2],before[j][2])
    end
end

-- Seek, scrub and sequential playback agree even after contact and spin.
for _,managed in ipairs({false,true}) do
    local function render(f,t)
        if managed then run("field",sample(f),{world_id=1,debug_mode=0}) end
        local o=sample(f)
        run("body",o,{p2_shape=5,p2_unit=2,p2_radial=-150,p2_twist=t})
        return o.draws
    end
    local function match(a,b)
        for i,v in ipairs(a) do for j=1,3 do near(v[j],b[i][j]) end end
    end
    reset()
    local direct=render(40,60)
    reset()
    for f=0,38 do render(f,60) end
    assert(world(1).sim_time and world(1).sim_time>0)
    match(direct,render(40,60))
    render(8,60)
    match(direct,render(40,60))
    local changed=render(41,90)
    reset()
    match(changed,render(41,90))
end

-- Native results must be applied once in both standalone and managed worlds.
for _,managed in ipairs({false,true}) do
    reset()
    local o=sample(3)
    local result,steps={},0
    B.core=function() return {
        phys2d_create=function() return 88 end,
        phys2d_add_plane=function() end,
        phys2d_add_body=function(h,id,k,shape,x,y,sx,sy,rz)
            for _,v in ipairs({id,x+5,y+6,rz+7,0,0,0}) do result[#result+1]=v end
        end,
        phys2d_step=function() steps=steps+1 end,
        phys2d_get_bodies=function() return result,#result/7 end,
    } end
    if managed then run("field",sample(3),{world_id=1,debug_mode=0}) end
    run("body",o,{p2_unit=2})
    assert(steps==1 and #result==14, "native step "..steps.." results "..#result)
    near(o.draws[1][1],seg.units[1].cx+5)
    near(o.draws[1][2],seg.units[1].cy+6)
    near(o.draws[1][3],7)
    B.core=function() return nil end
end

-- Exercise the actual raster splitter on a solid cross with a single
-- connected component. No pixels may be duplicated or dropped.
reset()
local cross=sample(0)
local pixels,w,h=cross.getpixeldata("object")
local total=0
for y=0,h-1 do for x=0,w-1 do
    local ink=(x>=34 and x<38 and y>=2 and y<30) or (x>=22 and x<50 and y>=14 and y<18)
    pixels[(y*w+x)*4+4]=ink and 255 or 0
    if ink then total=total+1 end
end end
local visited=0
cross.after=function()
    local cell,w,h=cross.getpixeldata("object")
    for i=1,w*h do if cell[i*4]>0 then visited=visited+1 end end
end
run("body",cross,{p2_unit=3,p2_shape=5})
assert(count(world(1).specs)>1,"cross not split")
assert(visited==total,"lost or doubled pixels")

-- Crossing strokes share pixels in the input, but must occupy separate masks.
reset()
local ffi=require("ffi")
local render_count=0
local vector=sample(0)
local get=vector.getpixeldata
vector.getpixeldata=function(k)
    local _,w,h=get(k)
    return ffi.new("uint8_t[?]",w*h*4),w,h
end
vector.putpixeldata=function() end
vector.module=function(name)
    if name~="TextVec" then return end
    return {
        split_text_strokes=function()
            return {1,0,16,14,2,12,30,16,28,4,2,0,18,16,16,2,20,30,4,28},32,32
        end,
        render_stroke_units=function(data,w,h,txt,font,sz,wt,it,split,r,g,b,tr)
            render_count=render_count+1
            assert(tr.stride==6 and #tr==12)
            for i=0,1 do
                local x,y=(i==0 and 0 or 2)+w/2+tr[i*6+1],(i==0 and -2 or 0)+h/2+tr[i*6+2]
                local rx,ry=i==0 and 14 or 2,i==0 and 2 or 14
                for py=y-ry,y+ry-1 do for px=x-rx,x+rx-1 do
                    assert(px>=0 and px<w and py>=0 and py<h)
                    data[(py*w+px)*4+3]=255
                end end
            end
            return true
        end,
    }
end
run("vector",vector,{st_auto_t=0,st_prog=100,st_pad=0,st_split=1})
assert(_AUL2_BUS.stroke_layout and _AUL2_BUS.stroke_layout.vector,"no vector layout")
run("body",vector,{p2_shape=5})
local masks=world(1).specs
assert(render_count==2 and count(masks)==2,"vector missing "..render_count.." "..count(masks))
assert(masks[3001].hull and masks[3002].hull)
near(masks[3002].px-masks[3001].px,2)
near(masks[3002].py-masks[3001].py,2)
assert(masks[3001].sx>masks[3001].sy and masks[3002].sx<masks[3002].sy)
return "OK"
"""


if __name__ == "__main__":
    vm = v.LuaJITVM(v.find_luajit_dll(None))
    try:
        ok, result = vm.run("\n".join(script()))
        if not ok:
            raise RuntimeError(result)
        print("rigid text units:", result)
    finally:
        vm.close()

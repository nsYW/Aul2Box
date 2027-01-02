"""Trace the eight context-dependent V1 routes through their real V2 Lua sections.

Uses the same LuaJIT mock host as test_classic_routes. Layers, timeline points,
media frames and character indices are supplied explicitly. No file I/O by Lua.
"""
import csv
from collections import defaultdict

from check_legacy_workflows import ROUTES, SCRIPT, controls, literal
from test_classic_routes import run
from verify_all import LuaJITVM, _build_mock_host_lua, find_luajit_dll, split_bundle


def scripts():
    sources, routes = {}, defaultdict(list)
    with ROUTES.open(encoding="utf-8-sig") as stream:
        for row in csv.DictReader(stream):
            rid = int(row["id"])
            if rid not in {108, 169, 348, 349, 419, 529, 530, 612, 1135}:
                continue
            path = SCRIPT / row["current_file"]
            if path not in sources:
                sources[path] = dict(split_bundle(path.read_text("utf8"), path.stem))
            body = sources[path][row["current_section"]]
            init = controls(body, False, row["controls"])
            routes[rid].append("{" + literal(init) + "," + literal(body) + "}")
    # Also exercise the original two-object workflow after folding the
    # material swatches into the lighting panel.
    path = SCRIPT / "[Aul2Box_Pack]/@Aul2Box_Classic.obj2"
    body = dict(split_bundle(path.read_text("utf8"), path.stem))["カメラ材質情報"]
    init = controls(body, False, "ci_mode=1;ci_layer=1")
    routes[169].append("{" + literal(init) + "," + literal(body) + "}")
    return "local routes={" + ",".join(
        f"[{rid}]={{" + ",".join(steps) + "}" for rid, steps in routes.items()
    ) + "}"


TESTS = r"""
local B = require("aul2box")
local function near(a,b)
    assert(math.abs(a-b)<1e-7, tostring(a).." ~= "..tostring(b))
end
local function layer(id,scene,frame)
    local f=frame or 45
    local o=__aul2_make_obj(f,600,f/30,20,false)
    o.frame,o.framerate,o.originframe,o.time=f,30,f,f/30
    o.layer,o.scene_id,o.index,o.num=id,scene or 3,0,1
    o.x,o.y,o.z,o.ox,o.oy,o.oz=0,0,0,0,0,0
    o.rx,o.ry,o.rz,o.alpha,o.zoom=0,0,0,1,1
    o.getinfo=function(name)
        if name=="rendering_id" then return 21 end
        if name=="reference_frame" then return false end
        return false
    end
    return o
end
local function apply(id,step,o,override)
    local source=assert(routes[id][step])
    local env=setmetatable({obj=o},{__index=_G})
    setfenv(assert(loadstring(source[1])),env)()
    for k,v in pairs(override or {}) do env[k]=v end
    return setfenv(assert(loadstring(source[2],"V1 #"..id.." step "..step)),env)()
end

-- 108: an upstream transform drives a different layer, without inheriting
-- zoom or opacity unless requested. A stale frame must not affect the child.
do
    local parent=layer(1)
    parent.x,parent.y,parent.z,parent.ox,parent.oy,parent.oz=11,-12,40,5,-2,-1
    parent.rx,parent.ry,parent.rz,parent.zoom,parent.alpha=21,42,-3,1.5,.2
    -- The direct route does not require a prior publisher on the parent.
    local direct=layer(2)
    direct.getvalue=function(key)
        local field=key:match("^layer1%.(%a+)$")
        if field=="zoom" then return parent.zoom*100 end
        if field then return parent[field] end
        if key:match("^layer") then return end
        return 0
    end
    apply(108,1,direct)
    assert(direct.ox==11 and direct.oy==-12 and direct.oz==40)
    assert(direct.rx==21 and direct.ry==42 and direct.rz==-3)
    assert(direct.zoom==1 and direct.alpha==1)
    apply(108,1,direct,{dl_abs=0,dl_pos=-50,dl_rot=25,dl_layer=100,dl_zoom=1,dl_alpha=1})
    near(direct.ox,4.4)
    near(direct.rx,27.3)
    near(direct.zoom,1.5)
    near(direct.alpha,.2)
    apply(108,1,direct,{dl_src=9})
    near(direct.ox,4.4)

    -- Independently retain coverage for existing two-step projects.
    local send={kd_mode=5,cl_mode=2,cl_slot=1}
    local receive={kd_mode=5,cl_mode=3,cl_slot=1,cl_abs_pos=1,cl_w_scl=0,cl_w_alp=0}
    apply(108,1,parent,send)
    local child=layer(2)
    child.x,child.y,child.z=1,-10,14
    apply(108,1,child,receive)
    assert(child.ox==15 and child.oy==-4 and child.oz==25)
    assert(child.rx==21 and child.ry==42 and child.rz==-3)
    assert(child.zoom==1 and child.alpha==1)
    receive.cl_w_scl,receive.cl_w_alp=100,100
    apply(108,1,child,receive)
    near(child.zoom,1.5)
    near(child.alpha,.2)
    for _,o in ipairs({layer(2,4),layer(2,3,46)}) do
        apply(108,1,o,receive)
        assert(o.ox==0 and o.rx==0)
    end
end

-- 169: run the material publisher before the text/swatches inspector.
do
    -- The publisher writes its own layer. Inspection uses a separate reader below.
    apply(169,1,layer(1),{m3_info=0,m3_diff=73,m3_rough=39,m3_metal=45})
    apply(169,1,layer(1,4),{m3_info=0,m3_diff=12})
    local function inspect(o,settings)
        local message,figures=nil,0
        o.load=function(kind,text)
            if kind=="text" then message=text end
            if kind=="figure" then figures=figures+1 end
        end
        apply(169,2,o,settings)
        return message,figures
    end
    local msg,n=inspect(layer(2))
    assert(msg and msg:find("73.0%%") and msg:find("39.0%%") and msg:find("45.0%%"))
    assert(n==3)
    msg,n=inspect(layer(2,4),{ci_simple=1})
    assert(msg and msg:find("12.0%%") and n==0)
    assert(inspect(layer(2,3,46))==nil)
    assert(inspect(layer(2),{ci_layer=6})==nil)
end

-- 348 is a producer. Only its paired V1 #349 movement script returns a value.
do
    local times={[0]=0,1,4,9,10}
    local values={[0]=0,80,-50,90,120}
    local function sample(scene,slot)
        local o=layer(9,scene)
        o.getpoint=function(k,which)
            if k=="num" then return 5 end
            if k=="param" then return slot,0,12,0 end
            if k=="timecontrol" then return which=="index" and 1.5 or 2.5 end
            if k=="time" then return times[which] end
            return values[k]
        end
        return apply(349,1,o)
    end
    apply(348,1,layer(5,3),{im_slot=4,im_mask="2-1",im_ease=0})
    apply(348,1,layer(5,4),{im_slot=4,im_all=1,im_ease=3})
    near(sample(3,4),25)
    near(sample(4,4),7.5)
    near(sample(3,5),15)
    near(sample(8,4),15)
end

-- Mock a 30 fps movie and a ten-image sequence with tiny RGBA frames.
-- Their first channel encodes each frame's identity.
local frames={}
for f=0,119 do frames[f]=string.rep(string.char(f,119-f,0,255),4) end
local function media(id,time,options,curve)
    local o=layer(1,3,math.floor(time*30+.5))
    options=options or {}
    local name=options.vm_file or "clips/トーン.avi"
    options.vm_file=name
    local pixels,position,filename,reads
    reads=0
    o.getvalue=function(key,t)
        assert(key=="track.vm_speed")
        reads=reads+1
        return curve and curve(t or time) or options.vm_speed or 100
    end
    o.load=function(kind,file,t)
        filename=file
        if kind=="movie" then
            if t then
                position=t
                pixels=frames[math.floor(t*30+1e-6)]
            end
            return 4
        end
        assert(kind=="image")
        pixels=frames[tonumber(file:match("(%d+)%.png$"))]
    end
    apply(id,1,o,options)
    return pixels and pixels:byte(1),position,filename,reads
end
do
    local sample,t,name=media(419,1.5,{vm_start=2,vm_speed=-50})
    near(t,1.25)
    assert(sample==37 and name=="clips\\トーン.avi")
    near(select(2,media(419,1.5,{vm_start=.25,vm_speed=-50})),0)
    near(select(2,media(419,1.5,{vm_start=2,vm_speed=0})),2)
    assert(media(419,4)==119 and media(419,5)==119)
    assert(media(419,4,{vm_loop=1})==119 and media(419,4,{vm_loop=0})==0)
    assert(media(419,2,{vm_file=""})==nil)
end
do
    local frame,t=media(529,1.5,{vm_start=.125,vm_accel=50,vm_step=.25})
    near(t,2.625)
    assert(frame==78)
    near(select(2,media(529,3,{vm_accel=-50})),.5)
    near(select(2,media(529,1.5,{vm_accel=50,vm_load=0,vm_step=0})),2.0625)
end
do
    local function image(time,path,mode)
        local sample,_,name=media(530,time,{vm_file=path,vm_loop=mode or 0})
        if path=="seq/絵0001.png" then
            assert(sample and sample==tonumber(name:match("(%d+)%.png$")))
        end
        return name
    end
    assert(image(2.5,"seq/絵0001.png")=="seq\\絵0003.png")
    assert(image(11,"seq/絵0001.png")=="seq\\絵0002.png")
    assert(image(11,"seq/絵0001.png",1)=="seq\\絵0008.png")
    assert(image(11,"seq/絵0001.png",2)=="seq\\絵0010.png")
    assert(image(2,"x099999999999999999999.png")=="x100000000000000000001.png")
    assert(image(3,"still.png")=="still.png")
end
do
    local function speed(t) return t*50 end
    local sample,t,_,reads=media(612,2,{vm_start=3.5},speed)
    assert(reads==61 and sample==15)
    near(t,.5)
    near(select(2,media(612,2,{vm_start=3.5},speed)),.5)
end

-- 1135: the route uses continuous mojibake. The decode wave is a separate mode.
do
    local function glyph(i,n,opts)
        local o=layer(1)
        o.w,o.h,o.index,o.num=32,48,i,n
        local call=nil
        o.pixelshader=function(name,dst,src,cb)
            assert(name=="ps_text_glitch_shuffle")
            call=cb
        end
        apply(1135,1,o,opts)
        return call,o
    end
    local clean,still=glyph(0,1,{progress=0})
    assert(not clean and still.alpha==1)
    local broken,flash=glyph(0,1,{progress=100})
    assert(broken and broken[3]>0 and flash.alpha==1)
    -- The shader must see the post-replacement, padded object dimensions.
    local cb,o=glyph(0,1,{gl_mode=0})
    assert(cb and cb[1]==o.w and cb[2]==o.h and cb[1]>=32 and cb[2]>=48 and cb[3]>0)
    assert(o.ox~=0 or o.oy~=0)
    local _,hidden=glyph(4,5,{gl_mode=0})
    assert(hidden.alpha==0)
    local shown,done=glyph(4,5,{gl_mode=0,progress=100})
    assert(not shown and done.alpha==1)
    local middle=glyph(2,5,{gl_mode=0,progress=45})
    assert(middle and middle[7]==cb[7]+62)
end
return "V1 108,169,348+349,419,529,530,612,1135 context checks passed"
"""


def main():
    vm = LuaJITVM(find_luajit_dll(None))
    try:
        core = (SCRIPT / "aul2box.lua").read_text("utf8")
        bootstrap = _build_mock_host_lua(SCRIPT) + "\npackage.preload.aul2box=assert(loadstring(" + literal(core) + "))\n"
        print(run(vm, bootstrap + scripts() + TESTS, "context fixtures"))
    finally:
        vm.close()


if __name__ == "__main__":
    main()

"""Script-level checks for the V1 migration paths. No editor or external files."""
import csv
from collections import Counter, defaultdict

from audit_classic_routes import preset
from check_legacy_workflows import REFERENCE_ONLY, ROUTES, SCRIPT, controls, literal
from verify_all import LuaJITVM, _build_mock_host_lua, find_luajit_dll, split_bundle


def run(vm, script, label):
    ok, msg = vm.run(script, label)
    if not ok:
        raise RuntimeError(f"{label} {msg}")
    return msg


def check_parity_reports():
    """Every in-scope partial port has one review, regardless of preset count."""
    with ROUTES.open(encoding="utf8", newline="") as stream:
        expected = {r["id"] for r in csv.DictReader(stream)
                    if r["relation"] == "partial" and r["legacy_file"] not in REFERENCE_ONLY}
    reviewed = Counter()
    for family in ("FX", "MOTION", "SCENE"):
        path = SCRIPT.parent / "Docs" / "zh-CN" / f"LEGACY_{family}_PARITY.csv"
        with path.open(encoding="utf-8-sig", newline="") as stream:
            for row in csv.DictReader(stream):
                assert all(row[field].strip() for field in ("legacy", "actual", "change", "remaining")), row
                reviewed[row["id"]] += 1
    assert reviewed == Counter(expected), (reviewed - Counter(expected), Counter(expected) - reviewed)
    print(f"Partial ports reviewed exactly once: {len(reviewed)}")


def check_groups(vm):
    modern = {}
    groups = defaultdict(list)
    with ROUTES.open(encoding="utf8") as stream:
        for row in csv.DictReader(stream):
            path = SCRIPT / row["current_file"]
            if path not in modern:
                modern[path] = dict(split_bundle(path.read_text("utf8"), path.stem))
            body = modern[path][row["current_section"]]
            preset(body, row["controls"])
            if row["relation"] != "candidate":
                groups[row["id"]].append((row["relation"], body, row["controls"]))

    # Each script has private panel variables. Only the host object, modules and
    # explicitly shared buses survive between the ordered steps of a sequence.
    run(vm, """
    function reset_case(alt)
        _G._AUL2_BUS = nil
        obj=__aul2_make_obj(alt and 17 or 12,60,alt and 17/30 or .4,2,false)
        obj.screen_w,obj.screen_h=320,180
        if alt then obj.w,obj.h,obj.index,obj.num,obj.alpha=63,61,2,5,.43 end
    end
    function apply_case(init,source)
        local env=setmetatable({obj=obj},{__index=_G})
        setfenv(assert(loadstring(init,"controls")),env)()
        setfenv(assert(loadstring(source,"section")),env)()
        for k,x in pairs(obj) do
            if type(x)=="number" then assert(x==x and math.abs(x)<math.huge,k) end
        end
    end
    return 'ok'
    """, "group harness")
    cases = Counter()
    for rid, steps in groups.items():
        for alt in (False, True):
            actions = []
            for j, (kind, body, settings) in enumerate(steps):
                if j == 0 or kind != "sequence":
                    actions.append(f"reset_case({str(alt).lower()})")
                    cases[kind] += 1
                init = controls(body, alt, settings)
                actions.append(f"apply_case({literal(init)},{literal(body)})")
            run(vm, "\n".join(actions) + "\nreturn 'ok'", f"route {rid}, alternate={alt}")
    print("LuaJIT fixture runs", dict(cases))


CASES = """
local ffi=require("ffi")
local B=require("aul2box")
local function execute(body, settings)
    settings.obj=obj
    setfenv(assert(loadstring(body)),setmetatable(settings,{__index=_G}))()
end
_G._AUL2_BUS=nil
local function init(scene)
    obj=__aul2_make_obj(12,60,.4,2,false)
    obj.scene_id=scene
    obj.copybuffer=function() return true end
    obj.getinfo=function(k) return false end
end
local cb,inputs
B.render.final_pixel=function(o,name,dest,src,constants)
    assert(name=="ps_grad_row_lut")
    cb,inputs=constants,src
end
init(13)
execute(buffer,{bf_slot=2,bf_op=0})
execute(buffer,{bf_slot=3,bf_op=0})
execute(buffer,{bf_slot=2,bf_op=4})
execute(gradient,{g_mode=10,gr2_lut_src=1,gr2_lut_slot=2,gr2_axis=1,gr2_basis=2})
assert(inputs[2]=="cache:aul2_bus_13_2" and cb[9]==1 and cb[10]==2)
assert(inputs[2]==inputs[3] and cb[12]==0)
execute(gradient,{g_mode=10,gr2_lut_src=1,gr2_lut_slot=2,gr2_lut_interpolate=1,gr2_lut_slot2=3,gr2_lut_morph=25})
assert(inputs[3]=="cache:aul2_bus_13_3" and cb[12]==.25)
execute(gradient,{g_mode=10,gr2_lut_src=1,gr2_lut_slot=2,gr2_lut_interpolate=1,gr2_lut_slot2=9})
assert(inputs[2]==inputs[3] and cb[12]==0)
init(14)
execute(buffer,{bf_slot=2,bf_op=0})
init(13)
execute(buffer,{bf_slot=2,bf_op=9})
cb=nil
execute(gradient,{g_mode=10,gr2_lut_src=1,gr2_lut_slot=2})
assert(cb==nil and not B.bus.render_buffer(obj,2) and B.bus.render_buffer(obj,3))
assert(not _AUL2_BUS.ring_buffers["13_2"])
init(14)
assert(B.bus.render_buffer(obj,2))
local function palette(seed,count,frame)
    obj.frame=frame
    execute(gradient,{g_mode=10,gr2_lut_src=2,gr2_n=count,gr2_seed=seed,
                     gr2_s_min=80,gr2_s_max=40,gr2_v_min=0,gr2_v_max=50})
    assert(#cb==12+count*4 and cb[11]==count and cb[16]==0 and cb[#cb]==1)
    local last=-1
    for i=16,#cb,4 do
        assert(cb[i]>last and cb[i-2]>=.4 and cb[i-2]<=.8 and cb[i-1]<=.5)
        last=cb[i]
    end
    return table.concat(cb,",")
end
for _,n in ipairs{2,8,100} do
    local a=palette(55,n,2)
    assert(a~=palette(56,n,3) and a==palette(55,n,259))
end
local src=ffi.new("uint32_t[4]",{123,0,77,66})
local tmp=ffi.new("uint32_t[4]")
B.core=function()
    return {ccl_label=function(buf,w,h,threshold,conn)
        assert(w==4 and h==1 and threshold==1 and conn==8)
        return {num_labels=2, labels={1,0,2,2}, bboxes={0,0,0,0,2,0,3,0}, areas={1,2}}
    end}
end
obj.getpixel=function() return 4,1 end
obj.getpixeldata=function(k) return k=="object" and src or tmp,4,1 end
obj.putpixeldata=function() end
obj.ox,obj.oy,obj.rz=4,7,0
local parts={}
obj.multiobject=function(n,draw)
    assert(n==2)
    for i=0,n-1 do
        obj.index=i
        draw()
        parts[i+1]={tmp[0],obj.ox,obj.oy}
        ffi.fill(src,16,0)
    end
end
execute(fracture,{bm_mode=2,ccl_alpha_only=1,ccl_children=1,ccl_order=3,ccl_ath=1,bm_prog=0,ccl_conn=8})
assert(parts[1][1]==77 and parts[2][1]==123)
assert(parts[1][2]==5 and parts[2][2]==2.5 and parts[1][3]==7)
assert(obj.ox==4 and obj.oy==7 and obj.rz==0)
assert(_AUL2_BUS.split_pieces.num==2 and _AUL2_BUS.split_pieces.points[1][3]==2)
init(13)
local function fade(distance,mode,curve,width)
    obj.alpha,obj.x,obj.ox=.8,distance-50,50
    obj.y,obj.oy,obj.z,obj.oz=0,0,0,0
    obj.getoption=function(k)
        assert(k=="camera_param")
        return {x=0,y=0,z=0,tx=2000,ty=1000,tz=900}
    end
    execute(camera,{pub_on=0,cd_mode=mode,cd_near=200,cd_curve=curve,cd_span=width})
    return obj.alpha
end
assert(fade(200,1,0,100)==0 and fade(300,1,0,100)==.8)
assert(fade(250,1,0,100)==.4 and fade(250,1,1,100)==.8*.875)
assert(fade(250,2,2,100)==.8*.0625)
assert(fade(200,1,0,0)==0 and fade(201,1,0,0)==.8)
obj.getoption=function() return nil end
execute(camera,{pub_on=0,cd_mode=1})
assert(obj.alpha==.8)
local function letters(time,mode,life)
    init(13)
    obj.time=time
    local draws,glyph={},nil
    obj.load=function(kind,c)
        assert(kind=="text" and c:match(mode==1 and "^[a-z]$" or "^[A-Z]$"))
        glyph=c
    end
    obj.draw=function(x,y,z,scale,alpha,rx,ry,rz)
        assert(scale+alpha==1 and alpha>0 and scale>=0)
        assert(math.abs(x)<=640 and math.abs(y)<=360)
        draws[#draws+1]=table.concat({glyph,x,y,z,scale,alpha,rz},",")
    end
    execute(text,{ft_mode=mode,ft_life=life,ft_interval=.1,ft_seed=12,ease_mode=0})
    return draws
end
local a=letters(17.55,1,2)
assert(#a==20 and #letters(4,2,0)==0 and #letters(800.55,2,10)==100)
assert(table.concat(a)==table.concat(letters(17.55,1,2)))
return "Gradient stops, scoped buffers, component callbacks, camera fade and letter scatter passed"
"""


def main():
    check_parity_reports()
    vm = LuaJITVM(find_luajit_dll(None))
    try:
        core = (SCRIPT / "aul2box.lua").read_text("utf8")
        run(vm, _build_mock_host_lua(SCRIPT) + "\npackage.preload.aul2box=assert(loadstring("
            + literal(core) + "))\nreturn 'ok'", "bootstrap")
        check_groups(vm)
        code = []
        for name, stem, title in [("gradient", "Color", "グラデ地図"),
                                  ("buffer", "LayerBus", "共有バッファ"),
                                  ("fracture", "Fracture", "燃焼と溶解"),
                                  ("camera", "Layout3D", "追従目標点"),
                                  ("text", "Text3D", "自在文字配置")]:
            extension = "obj2" if name == "text" else "anm2"
            path = SCRIPT / "[Aul2Box_Pack]" / f"@Aul2Box_{stem}.{extension}"
            body = dict(split_bundle(path.read_text("utf8"), path.stem))[title]
            code.append(f"local {name}={literal(body)}")
        print(run(vm, "\n".join(code) + "\n" + CASES, "migration regressions"))
    finally:
        vm.close()


if __name__ == "__main__":
    main()

"""Run the restored script features in AviUtl2's LuaJIT with instrumented draw calls."""

from pathlib import Path
import verify_all as v

SCRIPT = Path(__file__).resolve().parents[1] / "Script"
PACK = SCRIPT / "[Aul2Box_Pack]"


def program():
    yield v._build_mock_host_lua(SCRIPT)
    lib = (SCRIPT / "aul2box.lua").read_text(encoding="utf-8")
    yield f'package.preload.aul2box = assert(loadstring([====[{lib}]====]))'
    yield "local panels = {}"
    keys = {"3D配列", "連番配列", "打鍵変換", "モザイク画", "TA空間場", "点群変形"}
    for bundle in ("Layout3D.anm2", "Text3D.obj2", "Text.anm2", "PixelCloud.anm2"):
        path = PACK / ("@Aul2Box_" + bundle)
        for name, body in v.split_bundle(path.read_text(encoding="utf-8"), path.stem):
            if name not in keys:
                continue
            init, _ = v._parse_header_bindings(body, 0)
            yield f'panels["{name}"] = {{assert(loadstring([====[{init}]====])), assert(loadstring([====[{body}]====]))}}'
    yield r"""
local B = require("aul2box")
local function render(name,opts,setup,t)
    local o=__aul2_make_obj(30,90,t or 1,3,false)
    o.w,o.h=640,360
    local env=setmetatable({obj=o},{__index=_G})
    local p=assert(panels[name])
    setfenv(p[1],env)()
    for k,x in pairs(opts or {}) do env[k]=x end
    local draws={}
    o.getpixel=function() return o.w,o.h end
    o.draw=function(...) draws[#draws+1]={...} end
    o.drawpoly=function(vertices) draws[#draws+1]=vertices end
    if setup then setup(o,env,draws) end
    setfenv(p[2],env)()
    return draws
end
local function close(a,b) return math.abs(a-b)<1e-6 end
do
    local function prism(origin,moved,horiz)
        return render("3D配列",{layout=3,pr_sides=4,pr_disp=1,pr_cuts=3,pr_horiz=horiz,
            pr_origin=origin,pr_twist=moved*19,pr_dx=moved*7,pr_drad=moved*5,pr_gap=moved*9})[1]
    end
    for h=0,1 do
        local base=prism(nil,0,h)
        for origin=0,2 do
            local v=prism(origin,1,h)
            assert(#v==12)
            for i=1,#v do
                local fixed=math.floor((i-1)/4)==origin
                assert(fixed==(close(base[i][1],v[i][1]) and close(base[i][2],v[i][2]) and close(base[i][3],v[i][3])))
                assert(close(base[i][4],v[i][4]) and close(base[i][5],v[i][5]))
            end
        end
        assert(close(prism(nil,1,h)[1][1],prism(1,1,h)[1][1]))
    end
    local grid=render("連番配列",{sq_layout=0,sq_nx=1,sq_ny=1,sq_nz=2,sq_sy=200,sq_depth_stag=100})
    assert(#grid==2 and close(grid[1][2],0) and close(grid[2][2],100))
    local opts={sq_layout=2,sq_cnt=1,sq_face=0,sq_custom=1,sq_min_scale=20,sq_scale=100,
        sq_vel_x=80,sq_vel_y=90,sq_vel_z=110,sq_spin_x=120,sq_spin_y=130,sq_spin_z=140}
    local a,b=render("連番配列",opts,nil,1)[1],render("連番配列",opts,nil,2)[1]
    assert(a[4]>=.2 and a[4]<1 and a[4]==b[4])
    for _,k in ipairs({1,2,3,6,7,8}) do assert(a[k]~=b[k]) end
    opts.sq_custom=0
    local c,d=render("連番配列",opts,nil,1)[1],render("連番配列",opts,nil,2)[1]
    for k=1,8 do assert(c[k]==d[k]) end
    assert(c[4]==1)
end
return "Legacy feature checks passed"
"""


def main():
    vm = v.LuaJITVM(v.find_luajit_dll(None))
    try:
        ok, msg = vm.run("\n".join(program()), "restored_features")
        if not ok:
            raise RuntimeError(msg)
        print(msg)
    finally:
        vm.close()


if __name__ == "__main__":
    main()

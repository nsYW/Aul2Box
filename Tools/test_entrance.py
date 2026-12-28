"""Check Motion visibility and the actual LuaJIT geometry without launching the editor."""

from pathlib import Path
import re

import verify_all as v


SCRIPT = Path(__file__).resolve().parents[1] / "Script"
MOTION = SCRIPT / "[Aul2Box_Pack]" / "@Aul2Box_Motion.anm2"


def check_visibility(body):
    conditions = {}
    for key, source, op, value in re.findall(
        r"^--hide@(\w+):(\w+)(==|~=|<|>)(\d+)$", body, re.M
    ):
        conditions.setdefault(key, set()).add((source, op, int(value)))
    for key in re.findall(r"^--hide@(\w+)$", body, re.M):
        conditions.setdefault(key, set()).add(("", "==", 0))
    assert sum(map(len, conditions.values())) == body.count("--hide@")
    group = set()
    keys = set()
    for line in body.splitlines():
        if line.startswith("--group"):
            group = conditions.get(line.partition("@")[2].partition(":")[0], set())
        elif match := re.match(r"--(?!hide@|trackgroup@)\w+@(\w+):", line):
            key = match[1]
            assert ("", "==", 0) in conditions.get(key, set()) or group <= conditions.get(key, set()), f"{key} leaks out of its group"
            keys.add(key)

    def visible(**state):
        def hidden(source, op, value):
            n = state.get(source, 0)
            return {"~=": n != value, "==": n == value, "<": n < value, ">": n > value}[op]

        return {key for key in keys if not any(hidden(*c) for c in conditions.get(key, ()))}

    return visible


def check_controls(effects):
    panels = {name: check_visibility(body) for name, body in effects.items()}
    classic = panels["定番登場"]
    for mode in range(7):
        shown = classic(km_type=mode)
        for prefix, owner in (("km_lp_", 5), ("km_fd_", 6)):
            assert any(key.startswith(prefix) for key in shown) == (mode == owner)
        assert ("km_prog" in shown) == (mode < 5)
    for fx, key in enumerate(("km_fd_ang", "km_fd_zm", None, "km_fd_col")):
        shown = classic(km_type=6, km_fd_fx=fx)
        assert shown & {"km_fd_ang", "km_fd_zm", "km_fd_col"} == ({key} if key else set())
    for cut in range(3):
        shown = classic(km_type=3, km_cut=cut)
        assert "km_freq" in shown and ("km_rows" in shown) == (cut == 2)
        assert ("km_tile_x" in shown) == (cut != 0)
    split = panels["分割登場"]
    for mode in range(5):
        for grid in (0, 1):
            shown = split(sp_mode=mode, sp_grid=grid)
            assert ("sp_tiles" in shown) == (mode == 4 and grid == 0)
            assert ("sp_cols" in shown) == ("sp_rows" in shown) == (mode == 4 and grid == 1)
    assert "cf_amp" not in panels["カード折紙"](cf_type=5)
    assert "sv_ang" not in panels["巻物と渦3D"](sv_mode=1)
    orbit = panels["周回と軌道"]
    for mode in (4, 5):
        for history in (0, 1):
            for stamp in (0, 1):
                shown = orbit(or_mode=mode, or_hist=history, or_stamp=stamp)
                assert {"or_hist", "or_stamp"} <= shown
                assert ("or_pts" in shown) == (history == 0)
                assert ("or_tw" in shown) == (stamp == 0)
                assert ("or_bsrc" in shown) == (mode == 5 and stamp == 0)


def program(effects):
    yield v._build_mock_host_lua(SCRIPT)
    lib = (SCRIPT / "aul2box.lua").read_text(encoding="utf-8")
    yield 'package.preload["aul2box"]=assert(loadstring([====[' + lib + ']====]))'
    yield "local routines={}"
    for name, body in effects.items():
        init, _ = v._parse_header_bindings(body, 0)
        yield f'routines["{name}"]={{assert(loadstring([====[{init}]====])),assert(loadstring([====[{body}]====]))}}'
    yield r"""
local function run(name, params, w, h)
    local o = __aul2_make_obj(9,120,9/60,2,false)
    o.w,o.h,o.framerate = w or 641,h or 359,60
    local env = setmetatable({obj=o},{__index=_G})
    local pair = routines[name]
    _G.obj = o
    setfenv(pair[1],env)()
    for k,v in pairs(params) do env[k]=v end
    local mesh, stamps = {}, {}
    o.draw = function(...) stamps[#stamps+1]={...} end
    o.drawpoly = function(vertices,n,alpha)
        assert((n==4 or n==3) and #vertices%n==0 and alpha>0 and alpha<=1)
        for _,v in ipairs(vertices) do mesh[#mesh+1] = v end
    end
    setfenv(pair[2],env)()
    return mesh,o,stamps
end
local function grid(mesh,w,h,nx,ny)
    assert(#mesh==4*nx*ny, "vertex count "..#mesh)
    for j=0,ny-1 do
        for i=0,nx-1 do
            local k=4*(j*nx+i)
            local a,b,c,d=mesh[k+1],mesh[k+2],mesh[k+3],mesh[k+4]
            assert(a[4]==math.floor(i*w/nx)/w and b[4]==math.floor((i+1)*w/nx)/w)
            assert(a[5]==math.floor(j*h/ny)/h and c[5]==math.floor((j+1)*h/ny)/h)
            assert(a[4]==d[4] and b[4]==c[4] and a[5]==b[5] and c[5]==d[5])
        end
    end
end
local classic,split="定番登場","分割登場"
for mode=4,5 do
    local first
    for history=0,1 do
        local cfg={or_mode=mode,or_hist=history,or_cnt=8}
        local path=run("周回と軌道",cfg)
        assert(#path>0 and path[1][1]~=first)
        first=path[1][1]
        cfg.or_stamp=1
        local mesh,_,stamps=run("周回と軌道",cfg)
        assert(#mesh==0 and #stamps==8)
    end
end
for _,angle in ipairs({0,-15,90,144}) do
    local tri=run("カード折紙",{cf_type=2,cf_ang=angle,cf_prog=53.3})
    local area=0
    for i=1,#tri,3 do
        local a,b,c=tri[i],tri[i+1],tri[i+2]
        area=area+math.abs((b[4]-a[4])*(c[5]-a[5])-(b[5]-a[5])*(c[4]-a[4]))/2
    end
    assert(math.abs(area-1)<1e-6,"missing slide strips at "..angle)
end
for mode=1,2 do
    local seen={}
    for axis=0,3 do
        local verts=run(classic,{km_type=mode,km_axis=axis,km_prog=34})
        local size=(verts[2][1]-verts[1][1]).."/"..(verts[3][2]-verts[1][2])
        assert(not seen[size],"duplicate animation axis "..axis)
        seen[size]=true
    end
end
for _,dims in ipairs({{641,359,11,7},{213,587,1,10},{3,2,64,64},{127,79,64,64}}) do
    local w,h,x,y=unpack(dims)
    local m=run(classic,{km_type=3,km_cut=2,km_freq=x,km_rows=y,km_prog=60},w,h)
    local n=run(split,{sp_mode=4,sp_grid=1,sp_cols=x,sp_rows=y,sp_step=0},w,h)
    grid(m,w,h,math.min(w,x),math.min(h,y))
    grid(n,w,h,math.min(w,x),math.min(h,y))
end
local cfg={km_type=3,km_cut=1,km_freq=16,km_prog=53.3,km_axis=3}
local auto=run(classic,cfg)
assert(#auto==16*9*4 and auto[2][4]==41/641 and auto[3][5]==41/359)
local standalone=run(split,{sp_mode=4,sp_tiles=16,sp_step=0})
assert(#standalone==#auto and standalone[2][4]==auto[2][4])
for _,cut in ipairs({1,2}) do
    cfg.km_cut=cut
    local ref=run(classic,cfg)
    for _,k in ipairs({"km_tile_x","km_tile_y","km_tile_z","km_tile_zoom",
                       "km_tile_rx","km_tile_ry","km_tile_rot","km_tile_asp"}) do
        cfg[k]=42
        local moved=run(classic,cfg)
        cfg[k]=nil
        local delta=0
        for i,v in ipairs(moved) do
            for axis=1,3 do delta=delta+math.abs(v[axis]-ref[i][axis]) end
            assert(v[4]==ref[i][4] and v[5]==ref[i][5])
        end
        assert(delta>1e-4, k.." has no effect")
    end
end
local plain,o=run(classic,{km_type=3,km_cut=1,km_prog=100})
assert(#plain==0 and o.alpha==1)
local empty,start=run(classic,{km_type=3,km_cut=2,km_prog=0})
assert(#empty==0 and start.alpha==0)
return "Motion visibility and split-entry geometry passed"
"""


def main():
    effects = dict(v.split_bundle(MOTION.read_text(encoding="utf-8"), MOTION.stem))
    check_controls(effects)
    vm = v.LuaJITVM(v.find_luajit_dll(None))
    try:
        ok, message = vm.run("\n".join(program(effects)), "entrance")
        if not ok:
            raise RuntimeError(message)
        print(message)
    finally:
        vm.close()


if __name__ == "__main__":
    main()

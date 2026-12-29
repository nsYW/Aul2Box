"""Check XPBD triangle packing against the previous per-cell Lua implementation."""
import argparse
import ctypes as c
from pathlib import Path
from statistics import median
from time import perf_counter

import verify_all as v
from test_lua_vm import Core
from test_luajit_runtime import LIBRARY, check


class XPBD(Core):
    def bind_params(self):
        super().bind_params()
        for field, fn, ret, *args in (
            ("get_param_int", lambda i: int(self.args[i]), c.c_int, c.c_int),
            ("get_param_array_int", lambda i, j: self.args[i][j], c.c_int, c.c_int, c.c_int),
            ("push_result_int", lambda x: self.results.append(x), None, c.c_int),
            ("push_result_double", lambda x: self.results.append(x), None, c.c_double),
        ):
            self.refs.append(c.CFUNCTYPE(ret, *args)(fn))
            setattr(self.params, field, c.cast(self.refs[-1], c.c_void_p))

    def simulate(self, nx, ny, mode):
        handle = self.call((25, 980, 50), "xpbd_create")
        try:
            if mode == 1:
                self.args, self.results = (handle, nx, ny, 640, 360, 1e-6, 1e-3), []
                self.functions["xpbd_add_cloth"](c.byref(self.params))
                assert self.results == [0, nx * ny], self.results
            else:
                points, tris = [], []
                for y in range(ny):
                    for x in range(nx):
                        points.extend((x * 640 / (nx - 1) - 320, y * 360 / (ny - 1) - 180))
                        if x < nx - 1 and y < ny - 1:
                            a = y * nx + x
                            tris.extend((a, a + 1, a + nx + 1, a, a + nx + 1, a + nx))
                assert self.call((handle, points, tris, 1e-4), "xpbd_add_softbody") == 0
            assert self.call((handle, 4, 60, 2), "xpbd_step_frame") == 4
            xyz = self.call((handle,), "xpbd_get_cloth_verts")
            assert len(xyz) == nx * ny * 3
            return xyz
        finally:
            self.call((handle,), "destroy")


PREVIOUS = """
    for iy = 0, ny - 2 do
        for ix = 0, nx - 2 do
            local ax, ay, az, au, av = get_v(ix,     iy)
            local bx, by, bz, bu, bv = get_v(ix + 1, iy)
            local cx, cy, cz, cu, cv = get_v(ix,     iy + 1)
            local dx, dy, dz, du, dv = get_v(ix + 1, iy + 1)
            verts[#verts + 1] = { ax, ay, az, au, av }
            verts[#verts + 1] = { bx, by, bz, bu, bv }
            verts[#verts + 1] = { dx, dy, dz, du, dv }
            verts[#verts + 1] = { ax, ay, az, au, av }
            verts[#verts + 1] = { dx, dy, dz, du, dv }
            verts[#verts + 1] = { cx, cy, cz, cu, cv }
        end
    end
"""


def install(vm):
    path = LIBRARY.parent / "[Aul2Box_Pack]" / "@Aul2Box_Physics2D.anm2"
    script = path.read_text(encoding="utf8")
    for _, chunk in v.split_bundle(script, path.stem):
        check(vm, f"assert(loadstring([====[{chunk}]====]))")
    start = script.index("    local verts = {}\n    local function get_v(ix, iy)")
    end = script.index("    if #verts >= 3", start)
    sample = script[start:script.index("\n    end\n", start) + len("\n    end")]
    check(vm, f"""
        package.preload.aul2box=assert(loadstring([====[{LIBRARY.read_text(encoding="utf8")}]====]))
        local B=require("aul2box")
        B.core=function() return nil end
        local hh,w_xp,h_xp,t_sim,wind_str,seed,math_sin=180,640,360,0.3,120,19,math.sin
        function previous(nx,ny,phys_mode,cloth_pos)
            {sample}
            {PREVIOUS}
            return verts
        end
        function current(nx,ny,phys_mode,cloth_pos)
            {script[start:end]}
            return verts
        end
        function verify(mode,pts)
            local a,b=previous(nx,ny,mode,pts),current(nx,ny,mode,pts)
            assert(#a==6*(nx-1)*(ny-1) and #a==#b)
            local seen,count={{}},0
            for i=1,#a do
                local p=b[i]
                if not seen[p] then seen[p]=true count=count+1 end
                for j=1,5 do assert(a[i][j]==p[j]) end
            end
            assert(count==nx*ny)
            return #a*5
        end
    """)


def bench(vm, nx, ny, mode):
    loops = max(4, 16000 // (nx * ny))
    samples = {"previous": [], "current": []}
    for i in range(10):
        for name in (list(samples) if i % 2 else reversed(samples)):
            check(vm, 'collectgarbage("collect")')
            start = perf_counter()
            check(vm, f"for i=1,{loops} do result={name}(nx,ny,{mode},xyz) end result=nil")
            samples[name].append((perf_counter() - start) * 1e6 / loops)
    old, new = [median(x[2:]) for x in samples.values()]
    kind = "cloth" if mode == 1 else "soft body"
    print(f"XPBD {kind} {nx}x{ny} Lua packing {old:.2f} -> {new:.2f} us ({old/new:.2f}x)")


def run(core, vm, timed):
    install(vm)
    total = 0
    for nx, ny in ((3, 3), (12, 10), (64, 3), (3, 64), (64, 64)):
        for mode in (1, 2):
            xyz = core.simulate(nx, ny, mode)
            check(vm, f"nx,ny,xyz={nx},{ny},{{{','.join(map(repr,xyz))}}}")
            for pts in ("xyz", "nil", "{1,2,3,4}"):
                total += int(check(vm, f"return verify({mode},{pts})"))
            if timed:
                bench(vm, nx, ny, mode)
    print(f"XPBD {total} exact XYZUV comparisons, complete, missing and partial buffers")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--core", type=Path, required=True)
    parser.add_argument("--bench", action="store_true")
    opts = parser.parse_args()
    dll = v.find_luajit_dll(None)
    if not dll:
        raise SystemExit("Set LUAJIT_DLL to the local LuaJIT library.")
    module, runtime = XPBD(opts.core), v.LuaJITVM(dll)
    try:
        run(module, runtime, opts.bench)
    finally:
        runtime.close()
        module.close()

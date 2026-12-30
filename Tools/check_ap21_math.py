"""Compare both AP21 eccentric orbit implementations with the original scripts."""
import argparse
from pathlib import Path

import verify_all as v
from legacy_compat import decode, sections


def run(original):
    legacy = dict(sections(original, decode(original)))
    code = """
local function orbit(obj,ap21Objects)
""" + legacy["AP21_地形オブジェクト_生成２"] + """
end
local function spin(obj,ap21Objects)
""" + legacy["AP21_地形オブジェクト_生成３"] + """
end
local count=0
"""
    for name in ("Physics2D.anm2", "PhysicsWorld.obj2"):
        path = Path(__file__).resolve().parents[1] / "Script" / "[Aul2Box_Pack]" / ("@Aul2Box_" + name)
        actual = path.read_text("utf8").split("local function eccentric_pose")[1].split("\nend\n")[0]
        code += "\nlocal function eccentric_pose" + actual + "\nend\n" + """
for theta=-135,135,45 do
    for phi=-180,180,45 do
        for _,s in ipairs({0,.25,1,2}) do
            local m={staticPosX=202,staticPosY=-33}
            local states={["7"]=m}
            orbit({layer=7,track0=theta,track1=140,track2=-40,track3=s},states)
            spin({layer=7,track0=phi,track1=-51,track2=33,track3=1.5},states)
            local x,y,z=eccentric_pose({theta-120,140,-40,s,phi+25,-51,33,1.5,60,-12.5},2)
            assert(math.abs(x+202-m.ox*100)<1e-9)
            assert(math.abs(y-33-m.oy*100)<1e-9)
            assert(math.abs(z-math.deg(m.rz))<1e-9)
            count=count+1
        end
    end
end
"""
    vm = v.LuaJITVM(v.find_luajit_dll(None))
    try:
        ok, message = vm.run(code + "return tostring(count)", "AP21_math")
        if not ok:
            raise RuntimeError(message)
        print(message, "poses compared")
    finally:
        vm.close()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("original", type=Path, help="V1 @AviPhysics2D_v1.anm path")
    run(parser.parse_args().original)

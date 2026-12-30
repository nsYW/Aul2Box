"""Check Tracking Line and the grouped Spline path against V1's media ordering."""
import argparse
from pathlib import Path

import verify_all as v
from legacy_compat import decode, sections


ROOT = Path(__file__).resolve().parents[1] / "Script"
PATH = ROOT / "[Aul2Box_Pack]" / "@Aul2Box_Spline.obj2"


def check(vm, code, original, name):
    reorder = code.split("local function reorder_media", 1)[1].split("local function paint_media()", 1)[0]
    test = "local raw_type,math_min=type,math.min\nlocal function reorder_media" + reorder + """
local cases=0
for size=1,10 do
    for _,ex in ipairs({{}, {1,2,3}, {3,1,2,3,2,1,3,3,3,2,1}, {9,3,4,-1,0,11}, {4,2,4}}) do
        local LINE_R_P={imagew={},imageh={},imagewh={},imagehh={},path={},n=size}
        for j=1,size do LINE_R_P.path[j]="item"..j end
        local output=reorder_media(LINE_R_P.path,ex)
""" + original + """
        assert(#output==LINE_R_P.n)
        for i=1,#output do assert(output[i]==LINE_R_P.path[i]) end
        cases=cases+1
    end
end
return tostring(cases)
"""
    ok, result = vm.run(test, "reorder_media")
    if not ok:
        raise RuntimeError(result)
    print(name, result, "V1 list orders compared")

    test = v._build_mock_host_lua(ROOT) + "\nlocal obj=__aul2_make_obj(30,300,1,10,false)\n_G.obj=obj\n"
    test += v._parse_header_bindings(code, 0)[0] + """
local events={}
local B={bind=function(x) return x end,core=function() return {} end}
B.media_files=function() return {"first.png","second.webm","third.png"} end
package.loaded.aul2box=B
obj.load=function(kind,path,t) events[#events+1]={kind,path,t} return true end
obj.w,obj.h=128,128
local draws=0
obj.drawpoly=function(list,n)
    assert(n==4 and #list>0)
    for _,pt in ipairs(list) do assert(#pt==5 and pt[4]>=0 and pt[4]<1.00001) end
    draws=draws+1
end
family_mode,tl_draw,tl_order,tl_ofs,tl_dir=2,3,{3,2,3,1},{.4},"folder"
"""
    test += "\nlocal run=assert(loadstring([====[" + v._bind_host_controls(code) + "]====]))\n" + """
run()
assert(draws>0 and #events>4)
assert(events[1][2]=="third.png")
assert(events[2][1]=="movie" and events[2][3]==1.4)
assert(events[3][2]=="third.png" and events[4][2]=="first.png")
return tostring(draws)
"""
    ok, result = vm.run(test, "media_test")
    if not ok:
        raise RuntimeError(result)
    print(name, result, "mock polygon draws checked")


def run(original):
    legacy = dict(sections(original, decode(original)))["パターン化(並び替え)"]
    current = dict(v.split_bundle(PATH.read_text("utf8"), PATH.stem))
    vm = v.LuaJITVM(v.find_luajit_dll(None))
    try:
        for name in ("Trackingライン", "パスと曲線"):
            check(vm, current[name], legacy, name)
    finally:
        vm.close()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("original", type=Path, help="V1 @ライン＊(R).anm path")
    run(parser.parse_args().original)

"""Run the camera section against synthetic tracked landmarks using AviUtl2's Lua DLLs."""
import ctypes as ct
from pathlib import Path
import sys


SCRIPT = (Path(__file__).resolve().parents[3] / "Script/[Aul2Box_Pack]/@Aul2Box_Camera.cam2")
SOLVE = SCRIPT.read_text(encoding="utf-8-sig").split("@基準点カメラ逆算\n", 1)[1].split("\n@", 1)[0]
TEST = r'''
local seen, markers
obj = {frame=17,layer=1,screen_w=1920,screen_h=1080}
function obj.getoption(k) assert(k=="camera_param") return {d=1040} end
function obj.setoption(k,c) assert(k=="camera_param") seen=c end
function obj.getvalue(k) return markers[k] end
local function run(mode, yaw, pitch, roll, noise, bad, count, planar)
    seen=nil
    markers={}
    local y,p,r=math.rad(yaw),math.rad(pitch),math.rad(roll)
    local cy,sy,cp,sp,cr,sr=math.cos(y),math.sin(y),math.cos(p),math.sin(p),math.cos(r),math.sin(r)
    local a={cr*cy-sr*sp*sy, -sr*cp, cr*sy+sr*sp*cy}
    local b={sr*cy+cr*sp*sy, cr*cp, sr*sy-cr*sp*cy}
    local c={-cp*sy,sp,cp*cy}
    local cx,cyy,cz=100-1300*c[1],-40-1300*c[2],60-1300*c[3]
    local function proj(row,x,y,z)
        return row[1]*(x-cx)+row[2]*(y-cyy)+row[3]*(z-cz)
    end
    local lines={}
    pnp_tol=4
    pnp_input=mode
    pnp_focal=(mode==2 and 1040 or 0)
    pnp_topleft=(mode==1 and 1 or 0)
    for i=1,count do
        local x,y,z=i*377%820-410,i*211%546-273,planar and 0 or (i*i*67)%413-205
        local d=proj(c,x,y,z)
        local u=1040*proj(a,x,y,z)/d+noise*math.sin(i*3)
        local v=1040*proj(b,x,y,z)/d+noise*math.cos(i*5)
        if i<=bad then u=u+200 v=v-120 end
        if mode==0 then
            markers["layer"..(i+1)..".x"]=u
            markers["layer"..(i+1)..".y"]=v
            lines[i]=table.concat({i+1,x,y,z}," ")
        elseif mode==1 then
            lines[i]=table.concat({x,y,z,u+960,v+540},",")
        else
            lines[i]=table.concat({17,x,y,z,u,v}," ")
        end
    end
    pnp_points=table.concat(lines,mode==2 and "\n" or ";")
    solve()
    if planar or count<6 then assert(seen==nil,"degenerate pose applied") return 0 end
    assert(seen,"missing pose for mode "..mode..", noise "..noise..", outliers "..bad)
    local err=math.sqrt((seen.x-cx)^2+(seen.y-cyy)^2+(seen.z-cz)^2)
    assert(err< (noise==0 and 0.001 or 6), "camera error "..err)
    local ae=math.sqrt((seen.ux+b[1])^2+(seen.uy+b[2])^2+(seen.uz+b[3])^2)
    assert(ae<.005 and seen.rz==0 and seen.d==1040)
    assert(math.abs((seen.tx-seen.x)/1040-c[1])<.005)
    assert(math.abs((seen.ty-seen.y)/1040-c[2])<.005)
    assert(math.abs((seen.tz-seen.z)/1040-c[3])<.005)
    if mode==2 then
        seen=nil
        obj.frame=18
        solve()
        assert(seen==nil,"unrelated frame applied")
        obj.frame=17
    end
    return err
end
local maxerr=0
for mode=0,2 do
    for _,pitch in ipairs({-90,-18,0,56,89.999,90}) do
        maxerr=math.max(maxerr,run(mode,32,pitch,173,0,0,16))
    end
    run(mode,12,2,-4,0,0,6)
    run(mode,12,2,-4,0,0,5)
    run(mode,12,2,-4,0,0,10,true)
    run(mode,12,2,-4,0,1,8)
    run(mode,12,2,-4,0,3,16)
    run(mode,12,2,-4,0.25,0,16)
    run(mode,12,2,-4,0.25,2,16)
end
print("Camera PnP passed, max exact position error",maxerr)
'''


def verify(dll: Path):
    lua = ct.CDLL(str(dll.resolve()))
    lua.luaL_newstate.restype = ct.c_void_p
    state = ct.c_void_p(lua.luaL_newstate())
    if not state:
        raise RuntimeError("Lua state unavailable")
    try:
        lua.luaL_openlibs(state)
        source = f"local function solve()\n{SOLVE}\nend\n{TEST}".encode("utf8")
        if lua.luaL_loadstring(state, source) or lua.lua_pcall(state, 0, 0, 0):
            lua.lua_tolstring.restype = ct.c_char_p
            raise AssertionError(lua.lua_tolstring(state, -1, None).decode("utf8", "replace"))
    finally:
        lua.lua_close(state)


if __name__ == "__main__":
    if len(sys.argv) < 2:
        raise SystemExit("Supply paths to lua.dll and/or luaJIT.dll")
    for path in sys.argv[1:]:
        print(Path(path).name, flush=True)
        verify(Path(path))

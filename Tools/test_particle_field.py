"""Particle panel forwarding and visibility on AviUtl2's LuaJIT runtime."""

from pathlib import Path

import verify_all as v
from test_entrance import check_visibility

SCRIPT = Path(__file__).resolve().parents[1] / "Script"
BUNDLE = SCRIPT / "[Aul2Box_Pack]" / "@Aul2Box_Particle.anm2"


def program(body):
    init, _ = v._parse_header_bindings(body, 0)
    lib = (SCRIPT / "aul2box.lua").read_text(encoding="utf-8")
    yield v._build_mock_host_lua(SCRIPT)
    yield f'package.preload.aul2box = assert(loadstring([====[{lib}]====]))'
    yield f'local init = assert(loadstring([====[{init}]====]))'
    yield f'local panel = assert(loadstring([====[{v._bind_host_controls(body)}]====]))'
    yield r"""
local function render(opts, available, t)
    local obj = __aul2_make_obj(19,90,t or 19/30,3,false)
    obj.w, obj.h, obj.effect_id = 1920,1080,101
    local env = setmetatable({obj=obj},{__index=_G})
    setfenv(init,env)()
    assert(env.p_engine == nil and env.p_pattern == 0 and env.g_count == 65536)
    for k,x in pairs(opts or {}) do env[k] = x end
    local req, dispatched, reads = nil,0,0
    obj.getpixel = function() reads=reads+1; return obj.w,obj.h end
    obj.getpixeldata,obj.copybuffer=obj.getpixel,obj.getpixel
    obj.module = function(key)
        assert(key=="ParticleFX")
        return {
            get_capabilities=function() return {has_particle_field=available or 1} end,
            prepare_particles=function(args)
                assert(not req and args.field_engine==1 and args.sim_id==-101)
                for k,x in pairs(args) do
                    assert(type(x)=="number" and x==x and math.abs(x)<math.huge,k)
                end
                req=args
                return 42
            end,
            dispatch_status=function(token) assert(token==42);return 1 end
        }
    end
    obj.effect = function(name,k,token,key,s)
        assert(name=="ParticleFX::Dispatch" and k=="token" and token==42 and
               key=="token_str" and s=="42")
        dispatched=dispatched+1
    end
    -- A small emitter must also use ParticleFX when available.
    local fallback=false
    obj.drawpoly=function() fallback=true end
    setfenv(panel,env)()
    if available==0 then assert(req==nil and dispatched==0); return end
    assert(reads==0 and not fallback)
    assert(req and dispatched==1)
    return req
end
do
    for _,t in ipairs({0,160/30,235/30,267/30}) do
        local o=__aul2_make_obj(math.floor(t*30),611,t,611/30,false)
        o.w,o.h=1280,720
        local env=setmetatable({obj=o},{__index=_G})
        setfenv(init,env)()
        local visible,committed,sourceDraws=false,false,0
        o.module=function() return nil end
        if t==267/30 then env.p_dir,env.p_spread=-180,240 end
        o.getoption=function(k) return k=="drawtarget" and "framebuffer" or "none" end
        o.setoption=function() end
        o.copybuffer=function(dst,src) committed=dst=="object" and src=="tempbuffer" end
        o.draw=function() sourceDraws=sourceDraws+1 end
        o.drawpoly=function(v,n)
            assert(n==3 and #v%3==0)
            for _,p in ipairs(v) do
                if #p==7 and p[7]>0 and p[4]+p[5]+p[6]>0 and math.abs(p[1])<640 and math.abs(p[2])<360 then visible=true end
            end
        end
        setfenv(panel,env)()
        assert(visible and committed and sourceDraws==1)
    end
end
render(nil,0)
local default=render()
assert(default.source==1 and default.release==1 and default.rate==480 and default.points==1)
assert(default.clear_bg==0 and default.blend_mode==1 and default.hdr_intensity==1)
assert(default.edge_opacity==0 and default.face_opacity==0)
local image=render({g_sprite=3})
assert(image.col_a==0xffffff and image.col_mid==0xffffff and image.col_b==0xffffff)
assert(render({g_source=0}).sample_tint==0)
local custom=render({g_blend=0,g_over=false,g_a=0x48cbff,g_b=0xff5497})
assert(custom.clear_bg==1 and custom.blend_mode==0 and custom.col_a==0x48cbff and custom.col_b==0xff5497)
local late=render({g_rate=48,p_life=3},1,235/30)
assert(late.rate==48 and late.count==144 and late.time>7)
local single=render({p_pattern=1,g_total=7})
assert(single.count==7 and single.rate==0 and single.time<1)
local screenshot=render({p_life=3,p_stagger=3,p_dir=-180,p_spread=240},1,160/30)
assert(screenshot.rate==480 and screenshot.stagger==0 and screenshot.time>6)
for src=0,7 do
    for pic=0,3 do
        for mode=0,1 do
            local r=render({g_source=src,g_sprite=pic,g_motion=0,p_pattern=1-mode,g_total=1048576,
                g_count=1048576,g_rate=1440,p_life=3,g_blend=mode,p_burst=8,g_over=true,
                g_binary=true,g_sx=125,g_sy=50,g_grid_x=10,g_net_y=19,g_lumasize=-75})
            assert(r.count==(mode==0 and 1048576 or 4320) and r.rate==mode*1440)
            assert(r.source==src and r.sprite==pic and r.blend_mode==mode)
            assert(r.clear_bg==0 and r.release==(src==0 and 0 or 1))
            assert(r.binary_alpha==1 and r.scale_x==1.25 and r.scale_y==.5)
            assert(r.sample_columns==10 and r.rows==19 and r.luma_size==-.75)
        end
    end
end
local line=render({g_points=false,g_line_on=true,g_line=100,g_face=0,g_drag=0})
assert(line.points==0 and line.edge_opacity==1 and line.face_opacity==0 and line.drag==0)
local face=render({g_points=0,g_face_on=1,g_line=0,g_face=100,g_sprite=3})
assert(face.points==0 and face.edge_opacity==0 and face.face_opacity==1 and face.sprite==0)
local disabled=render({g_face_on=0,g_line_on=false,g_turb_on=0,g_attract_on=1,g_attract=2})
assert(disabled.edge_opacity==0 and disabled.face_opacity==0 and disabled.turbulence==0)
assert(disabled.attraction==2 and default.attraction==0)
local freeze={p_frz0=1,p_frz1=2,p_prewarm=.5}
assert(render(freeze,1,1.25).time==1.5 and render(freeze,1,1.75).time==1.5)
assert(render(freeze,1,2.5).time==2)
assert(render({p_endkill=true},1,3).opacity==0)
assert(render({p_pattern=0,g_rate=1048576,g_count=888}).count==888)
assert(render({p_pattern=0,g_rate=1,p_life=.2}).count==1)
return "Particle panel passed 8 sources x 4 sprites x 2 emission modes, freeze, expiry and no readback"
"""


def main():
    body = dict(v.split_bundle(BUNDLE.read_text(encoding="utf-8"), BUNDLE.stem))["粒子本体"]
    visible = check_visibility(body)
    assert not any(k.startswith("g_") for k in visible(p_defer=1))
    burst=visible(p_defer=0, p_pattern=1)
    assert {"g_total","p_stagger"} <= burst and not {"g_rate","g_count","p_prewarm"} & burst
    for src in range(8):
        keys = visible(p_defer=0, g_source=src, g_points=1, p_pattern=0)
        assert {"g_count", "g_rate", "g_source", "g_sprite"} <= keys
        assert not {"p_count", "p_shape", "p_scale", "p_pad", "p_stagger"} & keys
        assert ("g_motion" in keys) == (src == 0)
        assert ("g_radius" in keys) == (src not in (0, 1, 6))
        assert ("g_a" in keys) == (src != 0)
    assert "g_grid_x" not in visible(p_defer=0, g_sample=2)
    assert "g_shine" not in visible(p_defer=0, g_face_on=0)
    vm = v.LuaJITVM(v.find_luajit_dll(None))
    try:
        ok, msg = vm.run("\n".join(program(body)), "particle_field")
        if not ok:
            raise RuntimeError(msg)
        print(msg)
    finally:
        vm.close()


if __name__ == "__main__":
    main()

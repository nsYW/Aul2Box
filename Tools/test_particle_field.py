"""Particle panel forwarding and visibility on AviUtl2's LuaJIT runtime."""

from pathlib import Path

import group_particles as groups
import verify_all as v
from test_entrance import check_visibility

SCRIPT = Path(__file__).resolve().parents[1] / "Script"
BUNDLE = SCRIPT / "[Aul2Box_Pack]" / "@Aul2Box_Particle.anm2"


def program(body):
    init, _ = v._parse_header_bindings(body, 0)
    lib = (SCRIPT / "aul2box.lua").read_text(encoding="utf-8")
    yield v._build_mock_host_lua(SCRIPT)
    yield f'package.preload.aul2box = assert(loadstring([====[{lib}]====]))'
    for mod_path in sorted((SCRIPT / "aul2_lib").glob("*.lua")):
        msrc = mod_path.read_text(encoding="utf-8-sig")
        eq = "===="
        while "]" + eq + "]" in msrc:
            eq += "="
        yield f'package.preload["aul2_lib.{mod_path.stem}"] = function(...) return assert(loadstring([{eq}[\n{msrc}\n]{eq}], "@{mod_path.name}"))(...) end'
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
            get_capabilities=function()
                return {has_particle_field=available or 1,has_field_animation=1,has_particle_pair_forces=1}
            end,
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
    local function check_fallback(t,dots,overlay,expired)
        local o=__aul2_make_obj(math.floor(t*30),611,t,611/30,false)
        o.w,o.h=1280,720
        local env=setmetatable({obj=o},{__index=_G})
        setfenv(init,env)()
        if dots then env.g_sprite=0 end
        if overlay then env.g_over=true end
        if expired then env.p_pattern,env.p_stagger=1,0 end
        local visible,committed,sourceDraws=false,false,0
        o.module=function() return nil end
        if t==267/30 then env.p_dir,env.p_spread=-180,240 end
        o.getoption=function(k) return k=="drawtarget" and "framebuffer" or "none" end
        o.setoption=function() end
        o.copybuffer=function(dst,src) committed=dst=="object" and src=="tempbuffer" end
        o.draw=function() sourceDraws=sourceDraws+1 end
        o.drawpoly=function(v,n)
            if not dots then
                assert(n==4 and #v%4==0)
                assert(v[1][4]==0 and v[1][5]==0 and v[3][4]==1 and v[3][5]==1)
                for _,p in ipairs(v) do
                    if math.abs(p[1])<640 and math.abs(p[2])<360 then visible=true end
                end
                return
            end
            assert(n==3 and #v%3==0)
            for _,p in ipairs(v) do
                if #p==7 and p[7]>0 and p[4]+p[5]+p[6]>0 and math.abs(p[1])<640 and math.abs(p[2])<360 then visible=true end
            end
        end
        setfenv(panel,env)()
        assert(visible==not expired and committed and sourceDraws==(overlay and 1 or 0))
    end
    for _,t in ipairs({0,160/30,235/30,267/30}) do
        check_fallback(t,false,false,false)
        check_fallback(t,true,true,false)
    end
    check_fallback(1,false,true,false)
    check_fallback(8,false,false,true)
end
render(nil,0)
local api=require("aul2box").render
local probe,inspected=api.emitter_route,0
api.emitter_route=function(...) inspected=inspected+1; return probe(...) end
assert(render({p_pattern=1,g_total=1048576}).count==1048576)
assert(render({p_pattern=1,g_total=2049}).count==2049)
assert(inspected==0)
assert(render({p_pattern=1,g_total=2048}).count==2048)
assert(inspected==1)
api.emitter_route=probe
local default=render()
assert(default.source==1 and default.release==1 and default.rate==480 and default.points==1)
assert(default.sprite==3 and default.clear_bg==1 and default.size==32)
assert(default.blend_mode==1 and default.hdr_intensity==1)
assert(default.edge_opacity==0 and default.face_opacity==0)
assert(default.collision_steps==0 and not default.pair_mode)
do
    local legacy=render({g_collide=1})
    assert(legacy.collision_steps>0 and not legacy.pair_mode)
    for mode=2,7 do
        local r=render({g_collide=mode})
        assert(r.collision_steps>0 and r.pair_mode==mode)
        assert(r.pair_range==16 and r.pair_pull==600 and r.pair_push==900)
    end
    -- A single solve step isolates the sign of the force from later oscillation.
    local B=require("aul2box")
    local function separation(mode,d,pull,push)
        local p={{x=0,y=0,z=0,age=1},{x=d,y=0,z=0,age=1}}
        B.resolve_particle_pairs(p,2,{pair_mode=mode,collision_radius=2,
            collision_steps=1,pair_range=16,pair_pull=pull or 100,pair_push=push or 100,
            friction=0,restitution=0})
        assert(math.abs(p[1].x+p[2].x-d)<1e-7,"pair center drift")
        return p[2].x-p[1].x
    end
    assert(separation(2,16)<16 and separation(3,16)>16)
    assert(separation(4,6)>6 and separation(4,16)<16)
    assert(separation(2,33)==33 and separation(3,33)==33)
    assert(separation(2,2,0,0)==2 and separation(5,2,0,0)==4)
end
assert(default.col_a==0xffffff and default.col_mid==0xffffff and default.col_b==0xffffff)
assert(render({g_over=1}).clear_bg==0)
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
local combo=render({po_sub=9,po_extra=4,g_source=3,g_line_on=1,g_face_on=1,g_rate=186})
assert(combo.child_motion==9 and combo.extra_motion==4 and combo.source==3)
assert(combo.edge_opacity>0 and combo.face_opacity>0 and combo.rate==186)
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
local function stack(opts)
    local o = __aul2_make_obj(207,611,6.9,20.36,false)
    o.w,o.h,o.screen_w,o.screen_h,o.id,o.effect_id=1280,720,1280,720,901,101
    local env = setmetatable({obj=o},{__index=_G})
    setfenv(init,env)()
    env.p_defer=2
    assert(env.join_at==0 and env.at_funnel==80 and env.at_x==200 and env.p_width==32)
    env.join_at=1
    for k,x in pairs(opts) do env[k]=x end
    local committed, n, sum, sx, sy, source = 0,0,0,0,0,0
    o.module=function() return nil end
    o.getoption=function(k) return k=="drawtarget" and "framebuffer" or "none" end
    o.setoption=function() end
    o.copybuffer=function(dst,src) if dst=="object" and src=="tempbuffer" then committed=committed+1 end end
    o.draw=function() source=source+1 end
    o.drawpoly=function(vertices,count)
        for _,v in ipairs(vertices) do
            n=n+1
            sum=sum+math.abs(v[1])+math.abs(v[2])
            sx,sy=sx+v[1],sy+v[2]
        end
    end
    setfenv(panel,env)()
    assert(committed==1 and n>0 and sum>0 and sum<1e10,table.concat({committed,n,sum},","))
    assert(_G._AUL2_BUS.particle_pipe[901]==nil)
    return sx/n,sy/n,source
end
local x,y,draws=stack({})
local plain=stack({join_at=0})
local other=stack({at_x=-200})
local wx,wy=stack({join_wf=1,wf_wx=200})
assert(draws==0 and x>plain+60 and other<plain-60)
assert(math.abs(wx-x)+math.abs(wy-y)>20)
assert(stack({})==x)
for _,k in ipairs({"wf","co","ep","ls","ro","ca","tl","ps","pm","sat","pt"}) do
    stack({["join_"..k]=1})
end
stack({join_wf=true,join_co=true,join_tl=true,join_ps=true,join_sat=true,join_pt=true})
return "Particle panel passed 12 integrated modifiers, two attraction targets, wind, collision and stacking, 8 sources x 4 sprites x 2 emission modes, freeze, expiry and no readback"
"""


def check_fade(body):
    # Evaluate the actual fallback (including candidate selection) in LuaJIT.
    if "local function draw_links_mesh(" in body:
        src = body
    else:
        assert 'B.lib("particle_engine")' in body
        src = (SCRIPT / "aul2_lib" / "particle_engine.lua").read_text(encoding="utf-8-sig")
    begin=src.index("local function draw_links_mesh(")
    cut=src.index("\nend",src.index("    return line_verts,lvn\nend",begin))
    code="""
local math_min,math_max,math_floor,math_abs,math_sqrt=math.min,math.max,math.floor,math.abs,math.sqrt
local sat01=function(x) return math.max(0,math.min(1,x)) end
local ar,al
local C={tm={link_dist=100, link_max=3, link_w=1, link_alpha=1, mesh_alpha=1},
         mesh_on=true,link_on=true,plan={motion={mesh={0,0,100,0}}}}
local obj={drawpoly=function()end}
local function push_tri_col(t,n,...) ar=select(13,...) return n+3 end
local function push_line_quad(t,n,...) al=math.max(al,select(11,...)) return n+4 end
""" + src[begin:cut+4] + """
local function p(x,y) return {x=x,y=y,z=0,a=1,age_u=0} end
local function face(d)
    ar,al=0,0
    draw_links_mesh({p(0,0),p(-.5*d,12),p(.5*d,12)},3,{},0)
    return ar
end
local function line(d)
    ar,al=0,0
    draw_links_mesh({p(0,0),p(d,0)},2,{},0)
    return al
end
for _,fn in ipairs({face,line}) do
    local prev=fn(51)
    assert(prev>.99)
    for i=55,100 do
       local val=fn(i)
       assert(val<=prev+.000001 and val>=0)
       prev=val
    end
    assert(fn(78)>.4 and fn(78)<.56 and fn(98)<.01 and fn(98)>0 and fn(100)==0 and fn(105)==0)
end
return 'line and longest-edge fade checked'
"""
    vm=v.LuaJITVM(v.find_luajit_dll(None))
    try:
        ok,msg=vm.run(code,"particle_graph_fade")
        if not ok: raise RuntimeError(msg)
        print(msg)
    finally:
        vm.close()


def main():
    body = dict(v.split_bundle(BUNDLE.read_text(encoding="utf-8"), BUNDLE.stem))["粒子本体"]
    check_fade(body)
    # Host hide directives share a name lookup between groups and controls.
    # Testing the variable IDs alone misses switches hidden by their own group.
    names = []
    for line in body.splitlines():
        match = groups.DECL.match(line)
        if match and match[1] not in ("hide", "information", "require", "label"):
            names.append(match[3].split(",")[0].split("=")[0])
    assert len(names) == len(set(names))
    for lang in ("Default", "简体中文", "English", "한국어"):
        data = (SCRIPT.parent / "Language" / f"{lang}.Aul2Box_Pack.aul2").read_text(encoding="utf8")
        labels = groups.translations(data, groups.BODY + groups.STEM)
        assert len({labels.get(key, key) for key in names}) == len(names), lang
        for name in groups.MODS:
            assert labels[groups.settings_label(name)] != labels[name]
    visible = check_visibility(body)
    switches = {"join_" + name for name in groups.MODS.values()}
    assert switches <= visible(p_defer=2)
    assert switches <= visible(p_defer=0)
    assert not switches & visible(p_defer=1)
    assert {"po_sub","po_extra","po_stack","g_line_on","g_face_on","g_rate","at_str"} <= visible(p_defer=0,join_at=1)
    for suffix in groups.MODS.values():
        group = body.split("--group@grp_join_" + suffix + ":", 1)[1].split("--group", 1)[0]
        keys = set(groups.controls(group))
        assert not keys & visible(p_defer=2), suffix
        assert keys & visible(p_defer=2, **{"join_" + suffix: 1}), suffix
    assert not any(k.startswith("g_") for k in visible(p_defer=1))
    assert not {"at_str", "wf_gy", "po_samp","p_defer"} & visible(p_defer=0)
    combo = visible(p_defer=2, join_at=1)
    assert {"p_width", "p_count", "at_str", "at_funnel", "join_wf", "po_pad"} <= combo
    assert not {"g_sprite", "p_pad", "p_scale", "wf_gy", "at_wps"} & combo
    assert "wf_gy" in visible(p_defer=2, join_wf=1)
    assert "at_wps" in visible(p_defer=2, join_at=1, at_tour=2)
    burst=visible(p_defer=0, p_pattern=1)
    assert {"g_total","p_stagger"} <= burst and not {"g_rate","g_count","p_prewarm"} & burst
    for src in range(8):
        keys = visible(p_defer=0, g_source=src, g_points=1, p_pattern=0)
        assert {"g_count", "g_rate", "g_source", "g_sprite"} <= keys
        assert not {"p_count", "p_shape", "p_scale", "p_stagger"} & keys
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

"""Check articulated wing geometry and parent-to-glyph velocity transfer in memory."""

from test_physics_units import PACK, script, v


def regression():
    # Reuse the two-component glyph and the actual unit/physics loaders.
    harness, separator, _ = "\n".join(script()).partition("for mode=1,3 do")
    assert separator, "unit test harness changed"
    yield harness
    lens = PACK / "@Aul2Box_Lens.anm2"
    body = dict(v.split_bundle(lens.read_text("utf-8-sig"), lens.stem))["伸縮と変形"]
    setup, _ = v._parse_header_bindings(body, 0)
    yield f'effects.wing={{assert(loadstring([====[{setup}]====])),assert(loadstring([====[{body}]====],"@wing"))}}'
    yield r"""
local function wing(frame,params,angle)
    local o=sample(frame)
    if angle then o.getvalue=function(k,t) if k=="track.bf_man" then return angle(t) end end end
    local mesh
    o.drawpoly=function(v,n,a)
        assert(not mesh and n==4 and a==1)
        mesh=v
    end
    params.sd_mode=2
    run("wing",o,params)
    return assert(mesh)
end
for _,n in ipairs({1,8,24}) do
    for _,frame in ipairs({0,6,18,23,12,4}) do
        local v=wing(frame,{bf_segments=n,bf_phase=61,bf_tilt=-35,bf_flex=76,bf_core=10})
        assert(#v==4+n*8)
        local width=0
        for i=1,#v,4 do
            local a,b,c=v[i],v[i+1],v[i+2]
            local dx,dy,dz=b[1]-a[1],b[2]-a[2],b[3]-a[3]
            near(dx*dx+dy*dy+dz*dz,((b[4]-a[4])*72)^2)
            width=width+b[4]-a[4]
            near(a[6]^2+a[7]^2+a[8]^2,1)
            near(dx*a[6]+dy*a[7]+dz*a[8],0)
            near((c[2]-b[2])*a[7]+(c[3]-b[3])*a[8],0)
        end
        near(width,1)
        for i=5,#v,8 do
            for k=1,5 do
                near(v[i+1][k],v[i==5 and 1 or i-8][k])
                near(v[i+4][k],v[i==5 and 2 or i-3][k])
            end
        end
    end
end
local rest=wing(6,{bf_spd=0,bf_man=0,bf_core=0,bf_tilt=0,bf_flex=0})
assert(#rest==8)
near(rest[1][1],-36);near(rest[6][1],36)
local hand=wing(30,{bf_spd=0,bf_man=60,bf_flex=100,bf_segments=2,bf_core=0,bf_tilt=0},
    function(t) return 60*t end)
near(hand[6][3],-18*math.sin(math.rad(60)))
near(hand[14][3]-hand[6][3],-18*math.sin(math.rad(45)))
local v=wing(0,{bf_flex=100,bf_segments=8,bf_tilt=0,bf_core=0})
near(v[6][3],0);assert(v[#v-2][3]>0)
local function moving(frame)
    local o=sample(frame)
    o.framerate=30
    o.getvalue=function(k,t)
        t=t or frame/30
        if k=="x" then return 20+60*t end
        if k=="y" then return 30-30*t end
        if k=="rz" then return (340+60*t)%360 end
        return o[k]
    end
    o.x,o.y,o.rz=o.getvalue("x"),o.getvalue("y"),o.getvalue("rz")
    return o
end
local opts={p2_inherit=100,p2_start_off=10,p2_gscale=0,p2_vx=7,p2_angvel=5}
reset()
local before=moving(9)
run("body",before,opts)
assert(count(world(1).specs)==0)
near(before.ox,0);near(before.rz,358)
run("body",moving(10),opts)
local sp=world(1).specs[3001]
near(sp.vx,67);near(sp.vy,-30);near(sp.angvel,65)
near(sp.px,40);near(sp.py,20)
run("body",moving(9),opts)
assert(count(world(1).specs)==0)
reset()
run("body",moving(0),{p2_inherit=50})
sp=world(1).specs[3001]
near(sp.vx,30);near(sp.vy,-15);near(sp.angvel,30)
reset()
run("body",moving(10),{p2_start_off=10})
sp=world(1).specs[3001]
near(sp.vx,0);near(sp.vy,0);near(sp.angvel,0)
for mode=1,3 do
    reset()
    opts.p2_unit=mode
    for _,f in ipairs({13,10,11,12,13}) do
        local o=moving(f)
        run("body",o,opts)
        assert(count(world(1).specs)>=2)
        for id,s in pairs(world(1).specs) do
            local omega=math.rad(60)
            near(s.vx,67-omega*(s.py-20));near(s.vy,-30+omega*(s.px-40))
            near(s.angvel,65);near(s.base_angle,0)
            local d,state=o.draws[s.index+1],world(1).last_states[id]
            near(o.x+d[1],state.x);near(o.y+d[2],state.y);near(d[3],state.angle)
        end
    end
end
for _,managed in ipairs({false,true}) do
    local function pair(q,radius)
        reset()
        if managed then run("field",sample(1),{world_id=1,debug_mode=0}) end
        local a,b=sample(1),sample(1)
        a.x,b.x,b.layer=-70,70,4
        run("body",a,{p2_charge=100,p2_mag_rad=radius,p2_gscale=0,p2_mass=1})
        run("body",b,{p2_charge=q,p2_mag_rad=radius,p2_gscale=0,p2_mass=2})
        local states=world(1).last_states
        near(states[3001].vx+2*states[4001].vx,0)
        return states[3001].vx
    end
    assert(pair(-100,300)>0 and pair(100,300)<0)
    near(pair(100,130),0);near(pair(0,300),0)
end
local function bend(charge,field)
    reset()
    local o=sample(15)
    o.framerate=30
    run("body",o,{p2_charge=charge,p2_field=field,p2_gscale=0,p2_mass=1,p2_vx=100})
    local st=world(1).last_states[3001]
    return st.vx,st.vy
end
local speed=bend(100,0)
local x,y=bend(100,180)
near(x,0);near(y,speed)
local u,w=bend(-100,180)
near(u,0);near(w,-speed)
return "OK"
"""


if __name__ == "__main__":
    vm = v.LuaJITVM(v.find_luajit_dll(None))
    try:
        ok, result = vm.run("\n".join(regression()))
        if not ok:
            raise RuntimeError(result)
        print("wing and handoff:", result)
    finally:
        vm.close()

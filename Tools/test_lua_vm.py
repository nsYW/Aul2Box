"""Compare the embedded LuaJIT kernel and optional built Script2 module to the scalar library."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import ctypes as c
import math
from pathlib import Path
import random
import re
from statistics import median
from threading import Barrier
from time import perf_counter

import verify_all as v
from test_luajit_runtime import LIBRARY, check


HEADER = LIBRARY.parents[1] / "NativeSrc/aul2box_core/src/fixed_lua_vm.hpp"


def cases():
    rng = random.Random(27461)
    for size in (1, 2, 3, 255, 256, 257, 4096, 16):
        for controls in ((0, 0, 1, 1), (0, -3, 0, 4), (1, 4, 1, -3),
                         (1, -3, 0, 4), (.25, .1, .25, 1), (.999999, 3, .000001, -2)):
            yield (*controls, size)
    for _ in range(100):
        yield (rng.random(), rng.uniform(-3, 4), rng.random(), rng.uniform(-3, 4), 256)


def reference(vm, args):
    # Only pass test-generated numeric literals. Compare without rounding before
    # the bridge, then round-trip the binary64 values using 17 significant digits.
    return list(map(float, check(vm, """
        local x1,y1,x2,y2,n = %s
        local out = kernel(x1,y1,x2,y2,n)
        local buf = {}
        for i=1,n do
            local y = scalar(i/n,x1,y1,x2,y2)
            assert(y==out[i], "kernel mismatch at " .. i)
            buf[i] = string.format("%%.17g", y)
        end
        return table.concat(buf,",")
    """ % ",".join(map(str, args))).split(",")))


def arcs():
    rng = random.Random(71380)
    for size in (4, 64, 512):
        for n in (2, 3, 4, 5, 9, 16, 17):
            for degree in range(1, min(n, 6)):
                pts = []
                for i in range(n):
                    pts.extend((rng.uniform(-500, 500), rng.uniform(-500, 500),
                                rng.uniform(-500, 500), rng.uniform(.01, 20)))
                yield pts, degree, size
    yield [0, 0, 0, 1] * 4, 3, 64
    yield [1, 0, 0, 1, 1, 1, 0, 2**-.5, 0, 1, 0, 1], 2, 64


def arc_reference(vm, args):
    packed, degree, size = args
    return list(map(float, check(vm, """
        local packed, degree, size = {%s}, %s, %s
        local pts,w={},{}
        for i=1,#packed,4 do
            pts[#pts+1]={packed[i],packed[i+1],packed[i+2]}
            w[#w+1]=packed[i+3]
        end
        local c = B.nurbs.new(pts,w,nil,degree)
        local ref = c:build_arclen(size)
        local out = arclen(#pts,degree,size,unpack(packed))
        local buf = {}
        for i=1,size do
            assert(ref.S[i]==out[i], "arc mismatch at "..i.." deg "..degree.." n "..#pts)
            buf[i] = string.format("%%.17g", ref.S[i])
        end
        return table.concat(buf,",")
    """ % (",".join(map(str, packed)), degree, size)).split(",")))


def verify_routing(vm):
    check(vm, """
        local count = 0
        local function batch(data,p,m)
            count = count+1
            local a = arclen(#data/4,p,m,unpack(data))
            local out = {}
            for i=1,m do out[i] = a[i] end
            return out
        end
        local mod = {vm_nurbs_arclen=batch}
        local pts = {{0,0,0},{0,50,1},{12,4,5},{0,0,0},{18,2,3}}
        local function curve() return B.nurbs.new(pts,nil,nil,3) end
        local ref = curve():build_arclen(64)
        B.core = function() return mod end
        local a = curve():build_arclen(64)
        assert(count==1 and a.u[0]==0 and a.S[0]==0 and a.total==ref.total)
        for i=0,64 do assert(a.u[i]==ref.u[i] and a.S[i]==ref.S[i]) end
        a.S[1] = -1
        local c = curve()
        local b = c:build_arclen(64)
        assert(count==1 and b.S[1]==ref.S[1] and b.curve==c)
        c.w[3] = 2
        local weighted = c:build_arclen(64)
        assert(count==2 and weighted.total~=ref.total)
        c.pts[1][1] = 200
        assert(c:build_arclen(64).total~=weighted.total and count==3)
        c.knots[5] = 0.3
        assert(c:build_arclen(64).total>0 and count==3)
        assert(curve():build_arclen(16).total>0 and count==3)
        mod.vm_nurbs_arclen = function() return false end
        assert(curve():build_arclen(64).total==ref.total)
        mod.vm_nurbs_arclen = function() error('unavailable') end
        assert(curve():build_arclen(64).total==ref.total)
        mod.vm_nurbs_arclen = function() return {0/0} end
        assert(curve():build_arclen(64).total==ref.total)
        B.core = function() return nil end
        local submitted = 0
        mod.vm_bezier_lut = function(...)
            submitted = submitted+1
            local raw,copy = kernel(...),{}
            for i=1,256 do copy[i]=raw[i] end
            return copy
        end
        local host = {frame=0,module=function() return mod end}
        jit.on()
        local old = B.publish_ease(host,10,.2,-.9,.35,1)
        assert(submitted==0)
        jit.off()
        local private = B.publish_ease(host,11,.2,-.9,.35,1)
        assert(submitted==1 and private.lut[0]==0 and #private.lut==256)
        for i=0,256 do assert(private.lut[i]==old.lut[i]) end
        B.publish_ease(host,11,.2,-.9,.35,1)
        assert(submitted==1)
        jit.on()
    """)
    print("Lua routing, cache isolation, edits, non-uniform knots and scalar fallback passed")


def motion_scripts(dll):
    """Run the actual entry sections with host-bound controls, including the old alias."""
    vm = v.LuaJITVM(dll)
    try:
        lib = LIBRARY.read_text(encoding="utf8")
        check(vm, v._build_mock_host_lua(LIBRARY.parent) +
              f"\npackage.preload.aul2box=assert(loadstring([====[{lib}]====])); B=require('aul2box')")
        for bundle, section in (("Motion","入場と分割"),("Motion","残像遅延"),("LayerBus","残像遅延")):
            path = LIBRARY.parent / "[Aul2Box_Pack]" / f"@Aul2Box_{bundle}.anm2"
            body = dict(v.split_bundle(path.read_text(encoding="utf8"),path.stem))[section]
            header = v._parse_header_bindings(body,0)[0]
            check(vm, """
                local init=assert(loadstring([====[%s
                    ease_mode=1;ease_id=31;km_type=3;km_auto=0;km_prog=53
                    sp_cols=16;sp_rows=16;sp_ord=4;dd_taps=200;dd_eng=1;delay_mode=0
                ]====]))
                local script=assert(loadstring([====[%s]====]))
                local function execute(enabled)
                    local host=__aul2_make_obj(117,360,3.9,12,false)
                    local env=setmetatable({obj=host},{__index=_G})
                    local calls,trace=0,{}
                    local get=host.getvalue
                    host.getvalue=function(k,t,...)
                        if type(t)=="number" then trace[#trace+1]=t end
                        return get(k,t,...)
                    end
                    local mod={vm_motion_batch=function(nx,ny,order,seed,u,span,mode,id)
                        calls=calls+1
                        if not enabled then return false end
                        local out={}
                        for i=1,nx*ny do
                            local t=i/nx
                            if order==4 then
                                local z=math.sin(i*127.1+seed*74.7)*43758.5453123
                                t=(u-span*(z-math.floor(z)))/(1-span)
                            end
                            out[i]=B.motion_ease(nil,t,mode,id)
                        end
                        return out
                    end}
                    B.render.module=function(_,k) if k=="core" then return mod end end
                    B.render.quads=function(_,kind,values) trace=values;return true end
                    jit.off()
                    setfenv(init,env)()
                    setfenv(script,env)()
                    assert(calls==1 and #trace>100, "missing production submission")
                    return trace
                end
                local a,b=execute(true),execute(false)
                assert(#a==#b)
                for i=1,#a do assert(a[i]==b[i],"script timing mismatch at "..i) end
            """ % (header, v._bind_host_controls(body)))
        print("Split animation and both delay scripts: real controls, timing and fallback passed")
    finally:
        vm.close()


def motion_cases(vm, core, timed):
    # Mirror CMake extraction so the interpreted-only suite also checks that
    # the fixed chunk needs nothing but math. The SDK test uses the real DLL.
    src = HEADER.with_name("motion_vm.hpp.in").read_text(encoding="utf8")
    src = "".join(re.findall(r'R"AUL2VM\((.*?)\)AUL2VM"', src, re.S))
    library = LIBRARY.read_text(encoding="utf8")
    for part in ("spring", "bezier", "curves", "preset", "phase"):
        begin, end = f"-- vm-begin {part}", f"-- vm-end {part}"
        assert library.count(begin) == library.count(end) == 1
        src = src.replace(f"@vm_{part}@", library[library.index(begin):library.index(end)])
    check(vm, f"motion=setfenv(assert(loadstring([====[{src}]====])),{{math=math}})()")
    check(vm, """
        -- Independent reference for the original normalized split-tile order.
        local function rank(i,j,w,h,order,seed)
            if w*h==1 then return 0 end
            if order==0 or order==1 then
                local a=(i+j)/(w+h-2)
                return order==0 and a or 1-a
            elseif order==2 or order==3 then
                local low=math.sqrt((w+1)%2+(h+1)%2)
                local high=math.sqrt((w-1)^2+(h-1)^2)
                if high<=low then return 0 end
                local d=(math.sqrt((2*i-w+1)^2+(2*j-h+1)^2)-low)/(high-low)
                return order==2 and d or 1-d
            elseif order==4 then
                local a=math.sin((i+j*w+1)*127.1+seed*74.7)*43758.5453123
                return a-math.floor(a)
            elseif order==5 then return i/math.max(1,w-1)
            else return j/math.max(1,h-1) end
        end
        function motion_ref(nx,ny,order,seed,u,span,mode,id,x1,y1,x2,y2)
            local out={}
            for j=0,ny-1 do
                for i=0,nx-1 do
                    local t
                    if order==-1 then t=u+span*((i+1)/nx)
                    else t=math.max(0,math.min(1,(u-span*rank(i,j,nx,ny,order,seed))/(1-span))) end
                    out[i+1+j*nx]=B.motion_ease(nil,t,mode,id,1,x1,y1,x2,y2)
                end
            end
            return out
        end
        function motion_values(...)
            local ref=motion_ref(...)
            local out=motion(...)
            for i=1,#ref do
                assert(ref[i]==out[i],"motion mismatch at "..i)
                ref[i]=string.format("%.17g",ref[i])
            end
            return table.concat(ref,",")
        end
    """)
    jobs = [(257,1,-1,0,0,1,1,k,.25,.1,.25,1) for k in range(51)]
    for order in range(7):
        for nx,ny,span in ((1,1,0),(2,2,.5),(1,17,.9999),(19,13,.6),(64,64,.32)):
            for mode in (1,3):
                jobs.append((nx,ny,order,2026,.43,span,mode,45,.25,-3,.75,4))
    # Non-monotonic seeks, odd/even axes, a full turn of the LUT ring
    # and a revisit after both reuse and eviction.
    for phase in (.53, .91, .02, .53):
        for order in (0, 1, 2, 3, 5, 6):
            jobs.append((28, 17, order, 73, phase, .77, 3, 1, .15, -.4, .8, 1.5))
    for k in (0, 1, 0, 2, 3, 4, 5, 6, 7, 1, 0):
        jobs.append((257, 1, -1, 1, .5, .4, 3, 1, .22, .5 + k / 64, .7, .93))
    jobs.extend(((4096,1,-1,0,1,-1,3,1,1,4,0,-3),
                 (64,64,4,1,.95,.4,1,0,0,0,1,1),
                 (16,16,4,1,.05,.4,1,0,0,0,1,1)))
    total = 0
    for args in jobs:
        values = check(vm, f"return motion_values({','.join(map(str,args))})")
        ref = list(map(float,values.split(",")))
        if core:
            assert core.call(args,"vm_motion_batch")==ref, args
        total += len(ref)
    if core:
        bad = [(0,0),(1,2),(2,7),(3,float('nan')),(4,"bad"),(5,float('inf')),
               (6,2),(7,51),(8,-1),(9,-4),(10,2),(11,5)]
        for k,v in bad:
            args=list(jobs[0])
            args[k]=v
            assert core.call(args,"vm_motion_batch") is False, (k,v)
        assert core.call(jobs[0][:-1],"vm_motion_batch") is False
        assert core.call((65,64,2,1,.5,.2,1,1,0,0,1,1),"vm_motion_batch") is False
    print(f"Motion {len(jobs)} jobs, {total} exact values across 51 presets, handles and 7 orders")
    # Exercise the public routes, including declined submissions. A hidden
    # callback or a user LUT must never be serialized into a private state.
    check(vm, """
        local old_module,old_draw=B.render.module,B.render.quads
        local submitted,drawn=0,nil
        local function run(nx,ny,...)
            submitted=submitted+1
            local src,copy=motion(nx,ny,...),{}
            for i=1,nx*ny do copy[i]=src[i] end
            return copy
        end
        local mod={vm_motion_batch=run}
        local host={frame=80,w=1280,h=720,effect=function() end}
        B.render.module=function(_,key) assert(key=="core"); return mod end
        B.render.quads=function(_,kind,values) assert(kind==7);drawn=values;return true end
        jit.off()
        assert(not B.motion_samples(host,0,1,1) and not B.motion_samples(host,4097,1,1))
        local rec=B.publish_preset(host,4,31)
        assert(rec.lut[0]==0 and rec.lut[256]==1 and rec.high>1 and submitted==1)
        assert(B.publish_preset(host,4,31)==rec and submitted==1)
        local shared=B.motion_samples(host,200,2,1,4)
        for k=200,1,-1 do assert(shared[k]==B.motion_ease(host,k/200,1,31)) end
        assert(submitted==2)
        -- Stale slots and sampled curves must still be looked up by frame.
        host.frame=81
        assert(B.motion_samples(host,200,2,1,4)[15]==15/200 and submitted==2)
        host.frame=80
        B.bus.raw().bezier[5]={lut={[0]=0,.9,1},n=2}
        assert(B.motion_samples(host,200,2,1,5)[100]==.9 and submitted==2)
        B.publish_ease(host,6,.2,-2,.75,3)
        local cfg={cols=31,rows=19,progress=53,order=4,seed=61,span=60,
            spread=0,angle=0,cone=0,x=0,y=0,z=0,scale=100,aspect=0,
            rx=0,ry=0,rz=0,transparency=0}
        local function draw(key)
            cfg.ease_parameters=key
            B.grid_entry(host,cfg)
            return drawn
        end
        for _,key in ipairs({{1,47},{3,1,1,.3,0,.7,1},{2,1,4},{2,1,6}}) do
            cfg.ease=function(t) return B.motion_ease(host,t,unpack(key)) end
            local before=submitted
            local ref=draw(nil)
            local function compare()
                local got=draw(key)
                assert(#ref==#got)
                for i=1,#ref do assert(ref[i]==got[i],"split timing at "..i) end
            end
            mod.vm_motion_batch=run
            compare()
            assert(submitted==before+1)
            for _,bad in ipairs({function() return false end,function() error("offline") end,
                                  function() return {1} end}) do
                mod.vm_motion_batch=bad
                compare()
            end
        end
        local n=submitted
        mod.vm_motion_batch=run
        cfg.order=1
        assert(#draw({2,1,6})==17+31+19-1 and submitted==n)
        jit.on()
        assert(#B.motion_samples(host,256,1,31)==256 and submitted==n)
        local matches=0
        local check_slot=rec.matches
        rec.matches=function(self,obj) matches=matches+1;return check_slot(self,obj) end
        assert(#B.motion_samples(host,256,2,1,4)==256 and submitted==n and matches==1)
        rec.matches=check_slot
        B.render.module,B.render.quads=old_module,old_draw
        -- Measure the actual split-animation consumer separately from SDK
        -- dispatch. Reuse a matching array here and time the module below.
        function split_loop(loops,opt)
            local w=64
            local sample=motion(w,w,4,61,.53,.6,1,31,.25,.1,.25,1)
            mod.vm_motion_batch=function() return sample end
            B.render.module=function() return mod end
            B.render.quads=function(_,kind,values) drawn=values;return true end
            cfg.cols,cfg.rows,cfg.order=w,w,4
            cfg.ease=function(t) return B.motion_ease(host,t,2,1,4) end
            cfg.ease_parameters=opt and {2,1,4} or nil
            local total=0
            for i=1,loops do
                B.grid_entry(host,cfg)
                total=total+drawn[17+i]
            end
            B.render.module,B.render.quads=old_module,old_draw
            return total
        end
    """)
    print("Preset cache, delay taps, shared slot lifetime, custom LUTs and split routing passed")
    if timed:
        for traced in (True,False):
            check(vm,"jit.flush(); jit.on()" if traced else "jit.flush(); jit.off()")
            for n,order,mode,idx in ((256,-1,1,45),(16,4,1,31),(64,4,1,31),(64,4,3,1)):
                args=(n,1 if order==-1 else n,order,12,.3,.51,mode,idx,.2,.1,.8,1)
                scalar,batch=[],[]
                loops = 32 if n==64 else 120
                for _ in range(6):
                    start=perf_counter()
                    check(vm,f"local x=0; for i=1,{loops} do "
                             f"x=x+motion_ref({','.join(map(str,args))})[1] end; return x")
                    scalar.append((perf_counter()-start)*1e6/loops)
                    start=perf_counter()
                    for _ in range(loops):
                        core.call(args,"vm_motion_batch")
                    batch.append((perf_counter()-start)*1e6/loops)
                print(f"Motion {n} order={order} mode={mode} JIT={traced} scalar {median(scalar[1:]):.2f} us "
                      f"vs Script2 including Python callbacks {median(batch[1:]):.2f} us")
            if traced:
                for order in (0, 2, 4, 5):
                    frames = [(64, 64, order, 12, i / 65, .51, 3, 1, .2, .1, .8, 1)
                              for i in range(1, 65)]
                    samples = []
                    for _ in range(7):
                        start = perf_counter()
                        for args in frames:
                            core.call(args, "vm_motion_batch")
                        samples.append((perf_counter() - start) * 1e6 / len(frames))
                    print(f"Moving 64x64 order={order} Script2 with callbacks {median(samples[1:]):.2f} us")
            scalar,consumer,module=[],[],[]
            loops=32
            for _ in range(6):
                totals=[]
                for routed,dest in (("false",scalar),("true",consumer)):
                    start=perf_counter()
                    totals.append(check(vm,f"return split_loop({loops},{routed})"))
                    dest.append((perf_counter()-start)*1e6/loops)
                assert totals[0]==totals[1]
                start=perf_counter()
                if not traced:
                    for _ in range(loops):
                        core.call((64,64,4,61,.53,.6,1,31,.25,.1,.25,1),"vm_motion_batch")
                module.append((perf_counter()-start)*1e6/loops if not traced else 0)
            print(f"Split 64x64 shared preset JIT={traced} scalar {median(scalar[1:]):.2f} us "
                  f"vs consumer {median(consumer[1:]):.2f} us + SDK {median(module[1:]):.2f} us")
        check(vm,"jit.flush(); jit.on()")


def flight_jobs():
    # Alternate sources, reorder frames, resize and grow a seeded stream.
    for path in range(3):
        for n, nx in ((180, 0), (121, 11), (2000, 0), (4225, 65)):
            yield n, 2026, 1280, 720, 220, 100.125, path, nx, .85, 1
    for n, nx in ((1, 0), (4, 2), (512, 0), (112, 8)):
        for seed in (99999, 0, 1, 2, 3, 2026):
            yield n, seed, 16384, 1, 0, 0 if seed == 0 else 2.4e9, 2, nx, 90, 0


def flight_reference(vm, args):
    return list(map(float, check(vm, """
        local n,seed,w,h,depth,travel,path,nx,sx,sy=%s
        local values=flight(n,seed,w,h,depth,travel,path,nx,sx,sy)
        local buf={}
        for i=1,n*(nx==0 and 6 or 3) do buf[i]=string.format("%%.17g",values[i]) end
        return table.concat(buf,",")
    """ % ",".join(map(str, args))).split(",")))


def flight_cases(vm, core, timed):
    source = re.search(r'particle_flight\[\] = R"LUA\((.*?)\)LUA";',
                       HEADER.read_text(encoding="utf8"), re.S).group(1)
    check(vm, """
        local function samples(i,seed)
            local u,v,z,hue=B.philox4x32(i,seed,5,9,101,202)
            local a,b,c=B.philox4x32(i,seed,6,9,101,202)
            return u,v,z,hue,a,b,c
        end
        flight=setfenv(assert(loadstring([====[%s]====])),{math=math})(samples)
    """ % source)
    # Exercise the production GetColor entry, stopping immediately before
    # rasterization to compare all projected vertices and sampled colors.
    check(vm, """
        local original,lookup=B.getcolor.overlay,B.core
        local noop=function() end
        local host={w=1280,h=720,getinfo=function() return 8192,8192 end,
            getpixel=function(x,y) return 65536*(x%256)+y%256,(x+y)%17/16 end,
            setoption=noop,copybuffer=noop,clearbuffer=noop}
        local seen,grid=0
        local mod={}
        B.getcolor.overlay=function(o,data) grid=data end
        local function render(layers,fn)
            mod.vm_particle_flight=fn
            B.core=function() return mod end
            B.getcolor.draw(host,layers)
            return grid
        end
        local function batch(...)
            seen=seen+1
            local n,_,_,_,_,_,_,nx=...
            local values=flight(...)
            local t={}
            for i=1,n*(nx==0 and 6 or 3) do t[i]=values[i] end
            return t
        end
        local function compare(layers,fn)
            local a=render(layers,nil)
            local b=render(layers,fn)
            assert(#a==#b)
            for i=1,#a do
                for k,v in pairs(a[i]) do
                    assert(b[i][k]==v,'flight mismatch '..i..' '..k..' '..v..' '..b[i][k])
                end
            end
        end
        local layers={main={points=0,cols=12,rows=9,sx=87,sy=92}}
        local opt={speed=137,depth=128,count=180,seed=4}
        for _,mode in ipairs({'free','flight'}) do
            layers[mode]=opt
            if mode=='flight' then
                if B._HAS_FFI and B._HAS_BIT and jit.status() then
                    compare(layers,function() seen=seen+1 end)
                end
                jit.off()
            end
            for path=0,2 do
                opt.flight=path
                for _,clock in ipairs({1.1,0,100,1.1}) do
                    opt.time=clock
                    layers.field={mode=path+1,time=clock}
                    compare(layers,batch)
                end
            end
            compare(layers,function() return false end)
            compare(layers,function() error('unavailable') end)
            compare(layers,function() return {1,2} end)
            compare(layers,function(...) local t=batch(...); t[#t]=0/0; return t end)
            layers[mode]=nil
        end
        jit.on()
        assert(seen==26)
        layers.flight=opt; layers.main.form=1; compare(layers,batch)
        layers.main.form=0; layers.mesh={}; compare(layers,batch)
        layers.flight=nil; layers.free=opt; opt.count=63; compare(layers,batch)
        assert(seen==26)
        opt.count=180; opt.first={.1,.25,.3}; compare(layers,batch)
        opt.first[1]=.9; compare(layers,batch)
        opt.seed=998; compare(layers,batch)
        local prior=B.bus.get_color
        local entry={colors={{r=.1,g=.2,b=.3}}}
        B.bus.get_color=function() return entry end
        opt.bus=1; compare(layers,batch)
        jit.off()
        compare(layers,batch)
        entry.colors[1].b=.94; compare(layers,batch)
        jit.on()
        B.bus.get_color=prior
        B.getcolor.overlay,B.core=original,lookup
    """)
    total = 0
    for count, args in enumerate(flight_jobs(), 1):
        expected = flight_reference(vm, args)
        if core:
            assert core.call(args, "vm_particle_flight") == expected, args
        total += len(expected)
    print(f"Particle flight {count} batches, {total} values, GetColor routing and scalar parity")
    if not core:
        return
    valid = next(flight_jobs())
    for index, value in enumerate((2001, -1, 0, 16385, float('nan'), -1, 1.5, 7, 91, -1)):
        bad = list(valid)
        bad[index] = value
        assert core.call(bad, "vm_particle_flight") is False
    for args in ((), valid[:-1], (12.5, *valid[1:]), ("err", *valid[1:])):
        assert core.call(args, "vm_particle_flight") is False
    if timed:
        flight_bench(vm, core)


def flight_bench(vm, core):
    # Keep the SDK callback cost visible. The Lua consumer benchmark reuses
    # an already returned table. These timings exclude drawing and AviUtl.
    check(vm, """
        function flight_loop(n,nx,loops,packed)
            local source=nx==0 and 'free' or 'flight'
            local opt={count=n,time=0,speed=180,depth=220,seed=2026,flight=0}
            local layers={main={points=0,cols=nx-1,rows=nx-1},[source]=opt}
            local noop=function() end
            local host={w=1280,h=720,getinfo=function() return 8192,8192 end,
                getpixel=function() return 0x998877,1 end,
                setoption=noop,copybuffer=noop,clearbuffer=noop}
            local old,lookup=B.getcolor.overlay,B.core
            local mod,v={},0
            local values=flight(n,2026,1280,720,220,180,0,nx,.85,1)
            local copy={}
            for i=1,n*(nx==0 and 6 or 3) do copy[i]=values[i] end
            if packed then mod.vm_particle_flight=function() return copy end end
            B.core=function() return mod end
            B.getcolor.overlay=function(o,g) v=v+g[1].wx end
            for i=1,loops do opt.time=i/loops; B.getcolor.draw(host,layers) end
            B.getcolor.overlay,B.core=old,lookup
            return v
        end
    """)
    for size, nx in ((64, 0), (180, 0), (2000, 0), (121, 11), (4225, 65)):
        loops = max(12, 26000 // size)
        scalar, consumer, module = [], [], []
        check(vm,"jit.flush(); jit.off()" if nx else "jit.flush(); jit.on()")
        for _ in range(6):
            for packed, dest in (("false", scalar), ("true", consumer)):
                t = perf_counter()
                check(vm, f"return flight_loop({size},{nx},{loops},{packed})")
                dest.append((perf_counter()-t)*1e6/loops)
            t = perf_counter()
            for i in range(loops):
                core.call((size,2026,1280,720,220,180*i/loops,0,nx,.85,1),"vm_particle_flight")
            module.append((perf_counter()-t)*1e6/loops)
        print(f"GetColor n={size}, nx={nx} host JIT={not nx} scalar {median(scalar[1:]):.2f} us, "
              f"Script2 with Python callbacks {median(module[1:]):.2f} us "
              f"+ Lua consumer {median(consumer[1:]):.2f} us")
    check(vm,"jit.flush(); jit.on()")


def benchmark(vm, core):
    """Measure the scalar loop and Script2 including Python SDK callbacks, outside AviUtl."""
    check(vm, """
        local pts = {{-3,20,5},{-1,-16,0},{10,20,0},{30,40,-20},{22,-1,2},{10,50,-8}}
        local curve = B.nurbs.new(pts,{1,.9,.4,2,3,1},nil,3)
        function scalar_bench(n,size,arc)
            local sum = 0
            for j=1,n do
                local x=j/(n+1)
                if arc then
                    curve.pts[1][1] = x
                    sum = sum+curve:build_arclen(size).total
                else
                    local lut={}
                    for i=0,size do lut[i]=B.cubic_bezier_ease(i/size,x,.1,.25,1) end
                    sum = sum+lut[1]
                end
            end
            return sum
        end
    """)
    packed = [-3,20,5,1,-1,-16,0,.9,10,20,0,.4,30,40,-20,2,22,-1,2,3,10,50,-8,1]
    for arc, size, jit in ((True,16,True),(True,64,True),(True,128,True),
                           (False,256,True),(False,256,False)):
        loops = 180
        scalar, module = [], []
        check(vm, "jit.flush(); jit.on()" if jit else "jit.flush(); jit.off()")
        for _ in range(8):
            t = perf_counter()
            expected = float(check(vm, f"return scalar_bench({loops},{size},{str(arc).lower()})"))
            scalar.append((perf_counter()-t)*1e6/loops)
            t = perf_counter()
            total = 0
            for i in range(1, loops+1):
                x = i/(loops+1)
                if arc:
                    packed[0] = x
                    total += core.call((packed,3,size), "vm_nurbs_arclen")[-1]
                else:
                    total += core.call((x,.1,.25,1,size))[0]
            module.append((perf_counter()-t)*1e6/loops)
            assert abs(total-expected)<1e-7
        print(f"{'NURBS' if arc else 'Bezier'} size={size} host JIT={jit} "
              f"scalar {median(scalar[1:]):.2f} us, Script2 with Python callbacks {median(module[1:]):.2f} us")


# SCRIPT_MODULE_PARAM follows ThirdParty/aviutl2_sdk/module2.h. Keep the layout
# explicit, including unused SDK fields. Do not pass Python objects to the kernel.
class Params(c.Structure):
    _fields_ = [(field, c.c_void_p) for field in """
        get_param_num get_param_int get_param_double get_param_string get_param_data
        get_param_table_int get_param_table_double get_param_table_string
        get_param_array_num get_param_array_int get_param_array_double get_param_array_string
        push_result_int push_result_double push_result_string push_result_data
        push_result_table_int push_result_table_double push_result_table_string
        push_result_array_int push_result_array_double push_result_array_string set_error
        get_param_boolean push_result_boolean get_param_table_boolean
        push_result_array_boolean push_result_table_boolean edit push_result_function
        deprecated_push_result_meta_table userdata push_result_meta_table get_param_meta_table
        get_param_type
    """.split()]


class Function(c.Structure):
    _fields_ = [("name", c.c_wchar_p), ("call", c.CFUNCTYPE(None, c.POINTER(Params)))]


class Table(c.Structure):
    _fields_ = [("information", c.c_wchar_p), ("functions", c.POINTER(Function))]


class Core:
    def __init__(self, path):
        self.dll = c.CDLL(str(path.resolve(strict=True)))
        self.dll.InitializePlugin.argtypes = [c.c_uint32]
        self.dll.InitializePlugin.restype = c.c_bool
        self.dll.UninitializePlugin.restype = None
        self.dll.GetScriptModuleTable.restype = c.POINTER(Table)
        entries = self.dll.GetScriptModuleTable().contents.functions
        self.functions = {}
        for entry in entries:
            if not entry.name:
                break
            self.functions[entry.name] = entry.call
        self.bind_params()
        if not self.dll.InitializePlugin(2005300):
            raise RuntimeError("InitializePlugin failed")

    def bind_params(self):
        self.params = Params()
        self.refs = []

        def bind(field, fn, result=None, *args):
            self.refs.append(c.CFUNCTYPE(result, *args)(fn))
            setattr(self.params, field, c.cast(self.refs[-1], c.c_void_p))

        bind("get_param_num", lambda: len(self.args), c.c_int)
        bind("get_param_double", lambda i: self.args[i], c.c_double, c.c_int)
        bind("get_param_array_num", lambda i: len(self.args[i]), c.c_int, c.c_int)
        bind("get_param_array_double", lambda i, j: self.args[i][j], c.c_double, c.c_int, c.c_int)
        bind("get_param_type", lambda i: 5 if isinstance(self.args[i], list)
             else 3 if isinstance(self.args[i], (float, int)) else 4,
             c.c_int, c.c_int)
        bind("set_error", lambda message: self.results.append(message), None, c.c_char_p)
        bind("push_result_boolean", lambda value: self.results.append(value), None, c.c_bool)
        bind("push_result_array_double", lambda values, n: self.results.append(values[:n]),
             None, c.POINTER(c.c_double), c.c_int)
        bind("push_result_array_int", lambda values, n: self.results.append(values[:n]),
             None, c.POINTER(c.c_int), c.c_int)
        bind("push_result_table_double",
             lambda keys, vals, n: self.results.append(dict(zip(keys[:n], vals[:n]))),
             None, c.POINTER(c.c_char_p), c.POINTER(c.c_double), c.c_int)

    def call(self, args=(), name="vm_bezier_lut"):
        self.args, self.results = args, []
        self.functions[name](c.byref(self.params))
        value, = self.results
        if isinstance(value, bytes):
            raise RuntimeError(value)
        return value

    def close(self):
        self.dll.UninitializePlugin()
        assert self.call(name="info")[b"vm_states"] == 0


def triangulation(vm, core, timed):
    # Generate production contours with the same tab builder as Fracture.
    script = (LIBRARY.parent / "[Aul2Box_Pack]" / "@Aul2Box_Fracture.anm2").read_text(encoding="utf-8")
    edges = script[script.index("local function eval_cubic"):script.index("local v_tab,")]
    check(vm, """
        function jigsaw(seg_steps,x,y,sign)
            local tab_h,math_sqrt=15,math.sqrt
            %s
            local t={}
            local n=append_smooth_jigsaw_edge(t,0,x,y,x+100,y,sign,.02,.97,.92,false)
            n=append_smooth_jigsaw_edge(t,n,x+100,y,x+100,y+100,-sign,-.015,.92,1.02,false)
            n=append_smooth_jigsaw_edge(t,n,x+100,y+100,x,y+100,sign,-.02,1.1,.98,true)
            n=append_smooth_jigsaw_edge(t,n,x,y+100,x,y,-sign,.018,1,1,true)
            for i=1,n do t[i]=string.format("%%.17g",t[i]) end
            return table.concat(t,",")
        end
    """ % edges)
    outlines = []
    for steps in (6, 8, 12):
        for sign in (1, -1):
            outlines.append(list(map(float, check(vm, f"return jigsaw({steps},130,124,{sign})").split(","))))
    rng = random.Random(441)
    for n in (128, 190, 256, 512, 1024):
        for direction in (1, -1):
            xy = []
            for i in range(n):
                r = rng.uniform(.5, 1)
                t = direction * math.tau * i / n
                xy.extend((r * math.cos(t), r * math.sin(t)))
            outlines.append(xy)
    for xy in outlines:
        n = len(xy) // 2
        indices = core.call((xy,), "geom_earcut")
        check(vm, """
            local points,indices={%s},{%s}
            local old=B.core
            B.core=function() return nil end
            local expected=B.earcut(points)
            assert(#expected==#indices)
            for i,v in ipairs(expected) do assert(v==indices[i]+1) end
            local called=0
            local mod={geom_earcut=function() called=called+1; return indices end}
            B.core=function() return mod end
            for _=1,2 do
                local tris=B.earcut(points,nil,2)
                assert(#expected==#tris)
                for i,v in ipairs(expected) do assert(v==tris[i]) end
                tris[1]=-100
            end
            local n=#points/2
            assert(called==(n<128 and 0 or n<=256 and 1 or 2))
            if n==192 then
                points[4]=points[4]+.01
                B.core=function() return nil end
                local edited=table.concat(B.earcut(points),",")
                B.core=function() return mod end
                for _,bad in ipairs({false,{1},function() error("unavailable") end,indices}) do
                    if bad==indices then indices[#indices]=n end
                    mod.geom_earcut=type(bad)=="function" and bad or function() return bad end
                    assert(table.concat(B.earcut(points),",")==edited)
                end
                mod.geom_earcut=function() called=called+1; return indices end
                points[3],points[4]=points[1],points[2]
                B.earcut(points,nil,2)
                assert(called==1)
            end
            B.core=old
        """ % (",".join(map(str, xy)), ",".join(map(str, indices))))
        if timed and n in (192, 1024):
            loops = 20 if n==192 else 3
            check(vm, """
                local xy,raw={%s},{%s}
                local mock={geom_earcut=function() return raw end}
                function triangle_bench(n,native)
                    local old=B.core
                    B.core=function() if native then return mock end end
                    for i=1,n do B.earcut(xy) end
                    B.core=old
                end
            """ % (",".join(map(str, xy)), ",".join(map(str, indices))))
            old, reused, sdk = [], [], []
            for _ in range(5):
                for native, series in (("false", old), ("true", reused)):
                    start = perf_counter()
                    check(vm, f"triangle_bench({loops},{native})")
                    series.append((perf_counter()-start)*1e6/loops)
                start = perf_counter()
                for _ in range(loops):
                    core.call((xy,), "geom_earcut")
                sdk.append((perf_counter()-start)*1e6/loops)
            print(f"Earcut n={n} Lua {median(old):.2f} us, routing including cache {median(reused):.2f} us, "
                  f"Script2 on miss with Python callbacks {median(sdk):.2f} us")
    print(f"Triangulation: {len(outlines)} jigsaw and radial contours, exact ordered indices and safe fallback")


def concurrent_calls(vm, core):
    # Per-thread SDK arguments; only the native pool is shared. Busy may return
    # false, but no caller should observe a different worker's scratch samples.
    barrier = Barrier(8, timeout=10)
    bezier = [args for args in cases() if args[-1] == 4096][:4]
    curves = [args for args in arcs() if args[-1] == 512 and args[1] >= 3][:4]
    jobs = [("vm_bezier_lut", a, reference(vm, a)) for a in bezier]
    jobs += [("vm_nurbs_arclen", a, arc_reference(vm, a)) for a in curves]
    jobs[2:4] = [("vm_particle_flight", a, flight_reference(vm, a))
                 for a in list(flight_jobs())[2:4]]

    def task(job):
        name, args, expected = job
        ctx = Core.__new__(Core)
        ctx.functions = core.functions
        ctx.bind_params()
        count = 0
        barrier.wait()
        for _ in range(8):
            result = ctx.call(args, name)
            if result is not False:
                assert result == expected
                count += 1
        return count

    before = core.call(name="info")
    with ThreadPoolExecutor(max_workers=8) as pool:
        hits = sum(pool.map(task, jobs))
    after = core.call(name="info")
    assert 1 <= after[b"vm_states"] <= 4
    assert hits and after[b"vm_batches"] - before[b"vm_batches"] == hits
    assert after[b"vm_fallbacks"] - before[b"vm_fallbacks"] == 64 - hits
    print(f"8 concurrent callers: {hits} exact batches, {64-hits} busy fallbacks")


def proximity(vm, core, timed):
    rng = random.Random(91816)
    cases = [
        ([0,0,0]*48, 1, 4),
        ([0,0,0, 1,0,0, -1,0,0, 0,0,0]*16, 2, 1),
        ([0,0,0, 1,0,0, 0,.0001,0]*16, 1, 32),
        ([v for j in range(128) for v in (j%8,j//8,0)], 3, 12),
    ]
    for n, radius in ((32,2), (65,1), (155,.5), (257,.3), (512,1.5), (1024,4)):
        cases.append(([rng.uniform(-1,1) for _ in range(n*3)], radius, 4))
    total = 0
    for args in cases:
        xyz,radius,limit = args
        n = len(xyz)//3
        edges = core.call(args, "proximity_links")
        total += len(edges)//3
        # Insert invisible slots and missing entries. Verify IDs, callback
        # order, tie breaking, weight and de-duplication against the old loop.
        check(vm, """
            local xyz,edges,radius,limit={%s},{%s},%s,%d
            local grid,count,ids={},0,{}
            for j=1,#xyz,3 do
                count=count+1
                grid[count]={a=1, wx=xyz[j], wy=xyz[j+1], wz=xyz[j+2]}
                ids[#ids+1]=count
                if count%%7==0 then grid[count+1]={a=0}; count=count+2 end
            end
            local function verify(skip)
                local index=0
                B.getcolor.nearby(grid,count,radius,limit,skip,function(a,b,f,i,j)
                    assert(a==grid[i] and b==grid[j])
                    if i~=ids[edges[index+1]] or j~=ids[edges[index+2]] or f~=edges[index+3] then
                        error(table.concat({#xyz,index,i,j,f,edges[index+1],edges[index+2],edges[index+3]},","))
                    end
                    index=index+3
                end)
                assert(index==#edges)
            end
            B.core=function() return nil end
            verify()
            local called=0
            local mod={proximity_links=function(data,r,k)
                called=called+1
                assert(#data==#xyz and r==radius and k==limit)
                for i=1,#xyz do assert(xyz[i]==data[i]) end
                return edges
            end}
            B.core=function() return mod end
            verify()
            verify({})
            assert(called==1)
            mod.proximity_links=function() return {1,2,.1,0,1,0} end
            verify()
            mod.proximity_links=function() return edges end
            function bench_links(loops,batch)
                B.core=function() if batch then return mod end end
                local sum=0
                local function add(a,b,f) sum=sum+f end
                for i=1,loops do B.getcolor.nearby(grid,count,radius,limit,nil,add) end
                return sum
            end
        """ % (",".join(map(str,xyz)), ",".join(map(str,edges)), radius, limit))
        if timed and n in (32,257,512,1024):
            loops = 2 if n>256 else 10
            scalar, batch = [], []
            for _ in range(6):
                start = perf_counter()
                a = check(vm, f"return bench_links({loops},false)")
                scalar.append((perf_counter()-start)*1e3/loops)
                start = perf_counter()
                b = check(vm, f"return bench_links({loops},true)")
                for _ in range(loops):
                    core.call(args, "proximity_links")
                batch.append((perf_counter()-start)*1e3/loops)
                assert a == b
            print(f"Links n={n} scalar {median(scalar[1:]):.3f} ms, "
                  f"Lua routing + Script2 with Python callbacks {median(batch[1:]):.3f} ms")
    for args in (([1]*8,1,1), ([1]*6,0,3), ([1]*6,5,33),
                 ([1]*6,2,1.1), ([float('nan')]*6,1,4), ([1]*49155,2,1)):
        assert core.call(args,"proximity_links") is False
    print(f"{len(cases)} graphs, {total} exact weighted links, sparse indices and exclusions passed")


def brute_force(core):
    """Independent exhaustive oracle for tree pruning on tied and degenerate axes."""
    rng = random.Random(41137)
    total = 0
    for i in range(100):
        n, limit = rng.randint(2,144), rng.randint(1,32)
        coord = rng.randint if i%2 == 0 else rng.uniform
        points = [tuple(coord(-3,3) if d <= i%3 else 0 for d in range(3)) for _ in range(n)]
        radius = rng.choice([1e-4,.5,1.,2.,4.,8.])
        packed = [c for point in points for c in point]
        got = core.call((packed,radius,limit), "proximity_links")
        expected, seen = [], set()
        for j,(x,y,z) in enumerate(points,1):
            near = []
            for k,(a,b,c) in enumerate(points,1):
                d = (x-a)*(x-a)+(y-b)*(y-b)+(z-c)*(z-c)
                if 1e-8 < d < radius*radius:
                    near.append((d,k))
            for d,k in sorted(near)[:limit]:
                if (k,j) not in seen:
                    seen.add((j,k))
                    expected.extend((j,k,1-math.sqrt(d)/radius))
        assert got == expected, (i,n,limit,radius)
        total += len(expected)//3
    print(f"100 brute-force graphs, {total} exact links")


def run(core, dll, timed=False):
    valid = (.25, .1, .25, 1, 256)
    if core:
        # In a fresh Python process the runtime is not yet loaded. The module
        # must decline the job without trying to find or load a file itself.
        assert core.call(valid) is False
        assert core.call(name="info")[b"vm_states"] == 0
    vm = v.LuaJITVM(dll)
    try:
        kernel = re.search(r'bezier_lut\[\] = R"LUA\((.*?)\)LUA";',
                           HEADER.read_text(encoding="utf8"), re.S).group(1)
        arc = re.search(r'nurbs_arclen\[\] = R"LUA\((.*?)\)LUA";',
                        HEADER.read_text(encoding="utf8"), re.S).group(1)
        library = LIBRARY.read_text(encoding="utf8")
        check(vm, f"""
            package.preload.aul2box = assert(loadstring([====[{library}]====]))
            B = require("aul2box")
            B.core = function() return nil end
            scalar = B.cubic_bezier_ease
            kernel = setfenv(assert(loadstring([====[{kernel}]====])), {{}})()
            arclen = setfenv(assert(loadstring([====[{arc}]====])), {{math=math}})()
        """)
        total = 0
        for count, args in enumerate(cases(), 1):
            expected = reference(vm, args)
            if core:
                assert core.call(args) == expected, args
            total += len(expected)
        print(f"LuaJIT {count} batches, {total} values, exact scalar parity")
        arcs_total = 0
        for arc_count, args in enumerate(arcs(), 1):
            expected = arc_reference(vm, args)
            if core:
                assert core.call(args, "vm_nurbs_arclen") == expected, args
            arcs_total += len(expected)
        print(f"NURBS {arc_count} batches, {arcs_total} values, exact scalar parity")
        verify_routing(vm)
        if core:
            invalid = [(), valid[:-1], (*valid, 0), (-.1, .1, .25, 1, 3), (1, 5, 1, 1, 4),
                       ("x", .1, .25, 1, 3), (0, float("nan"), 1, 1, 4)]
            invalid.extend((*valid[:-1], n) for n in (0, -1, 4097, 1.5, float("inf")))
            for args in invalid:
                assert core.call(args) is False, args
            pair = [0, 0, 0, 1] * 2
            bad_arcs = [(), (pair, 2, 8), (pair, 1.5, 8), (pair, 1, 513), (pair, 1, 3),
                        (pair * 9, 1, 8), (pair[:-1], 1, 8), ([0] * 8, 1, 8),
                        ([float("nan")] + pair[1:], 1, 8)]
            for args in bad_arcs:
                assert core.call(args, "vm_nurbs_arclen") is False, args
            stats = core.call(name="info")
            errors = len(invalid) + len(bad_arcs)
            assert stats[b"vm_states"] == 1 and stats[b"vm_batches"] == count + arc_count
            assert stats[b"vm_samples"] == total + arcs_total and stats[b"vm_fallbacks"] == errors + 1
            print(f"Script2 parity, reused one state, {errors} invalid inputs and missing DLL declined")
            if timed:
                benchmark(vm, core)
                check(vm, "jit.flush(); jit.on()")
        motion_cases(vm, core, timed)
        motion_scripts(dll)
        flight_cases(vm, core, timed)
        if core:
            concurrent_calls(vm, core)
            check(vm, "jit.flush(); jit.on()")
            triangulation(vm, core, timed)
            proximity(vm, core, timed)
            brute_force(core)
    finally:
        vm.close()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--core", type=Path, help="Built aul2box_core.mod2 to exercise the native bridge")
    parser.add_argument("--bench", action="store_true", help="Measure both paths with --core")
    options = parser.parse_args()
    if options.bench and not options.core:
        parser.error("--bench requires --core")
    runtime = v.find_luajit_dll(None)
    if runtime is None:
        raise SystemExit("Set AVIUTL2_DIR or LUAJIT_DLL to the local installation.")
    module = Core(options.core) if options.core else None
    try:
        run(module, runtime, options.bench)
    finally:
        if module:
            module.close()

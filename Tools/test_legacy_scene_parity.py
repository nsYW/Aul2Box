"""Scene parity audit. Run with local V1 source to compare sphere XYZ/UVs directly."""
import csv
import hashlib
from pathlib import Path

from check_legacy_workflows import ROUTES, SCRIPT, controls, literal
from legacy_compat import decode, sections
from test_classic_routes import run
from verify_all import LuaJITVM, _bind_host_controls, _build_mock_host_lua, find_luajit_dll, split_bundle


REPORT = SCRIPT.parent / "Docs/zh-CN/LEGACY_SCENE_PARITY.csv"


def review(vm):
    with REPORT.open(encoding="utf-8-sig") as stream:
        audit = list(csv.DictReader(stream))
    ids = [int(r["id"]) for r in audit]
    sources = {int(r["id"]):r["legacy"] for r in audit}
    assert len(set(ids)) == len(ids) == 92
    v1, v2, read, compiled = {}, {}, {}, {}
    seen, cases = set(), 0
    with ROUTES.open(encoding="utf-8-sig") as stream:
        for row in csv.DictReader(stream):
            rid = int(row["id"])
            if rid not in ids:
                continue
            seen.add(rid)
            path = SCRIPT.parents[1] / row["legacy_file"]
            if path.is_file():
                if path not in read:
                    read[path] = dict(sections(path, decode(path)))
                v1[rid] = read[path][row["legacy_section"]]
                assert v1[rid].strip()
                raw = v1[rid].replace("\r","").strip().encode()
                assert "["+hashlib.sha256(raw).hexdigest()[:12]+"]" in sources[rid], rid
            path = SCRIPT / row["current_file"]
            if path not in read:
                read[path] = dict(split_bundle(path.read_text("utf-8"), path.stem))
            src = read[path][row["current_section"]]
            v2.setdefault(rid, src)
            if src not in compiled:
                compiled[src] = len(compiled)+1
                run(vm, f'assert(loadstring({literal(_bind_host_controls(src))}));return "ok"', str(path))
            for alt in (False, True):
                args = controls(src, alt, row["controls"])
                run(vm, f"""
                    local o=__aul2_make_obj(12,60,.4,2,false)
                    _G.obj=o
                    local env=setmetatable({{obj=o}},{{__index=_G}})
                    setfenv(assert(loadstring({literal(args)})),env)()
                    setfenv(assert(loadstring({literal(_bind_host_controls(src))})),env)()
                    return "ok"
                """, f"entry {rid} alt={alt}")
                cases += 1
    assert set(ids)==seen
    print(f"{len(v1)} V1 sections found locally. {cases} V2 route runs. {len(compiled)} distinct panels.")
    script = ["local init,body={},{}"]
    for rid in (11, 16, 67, 78, 83, 114, 116, 145, 156, 168, 277, 455, 580, 621, 770, 799, 820, 851, 903, 1014, 1024, 1030, 1041):
        src = v2[rid]
        script.append(f"init[{rid}]={literal(controls(src,False,''))}")
        script.append(f"body[{rid}]={literal(_bind_host_controls(src))}")
    for rid, name in ((1041,"revolveSource"),(1042,"spinSource"),(116,"trackSource"),(78,"ringSource"),(275,"multiParent"),(851,"ruledGrid"),(455,"sphere"),(277,"scatter"),(820,"wireMap"),(821,"wireSource"),
                      (903,"poly26"),(83,"sampleMesh"),(84,"drawMesh"),(114,"field"),
                      (1024,"directionalSource"),(1025,"radialSource"),(621,"tileSource"),
                      (579,"sequenceInit"),(580,"sequenceDraw"),(194,"variableTrack"),(640,"mimicSource"),
                      (971,"targetSource"),(972,"parentSource"),(973,"motionSource"),(108,"directLink"),
                      (122,"captureSource"),(168,"clearClass"),(178,"clearSlot"),(181,"clearObj"),
                      (770,"saveCamera"),(771,"loadCamera")):
        if rid in v1:
            script.append(f"local {name}="+literal(v1[rid]))
    if all(i in v1 for i in range(799,813)):
        script.append("local mpSource={" + ",".join(f"[{i}]={literal(v1[i])}" for i in range(799,813)) + "}")
    gc_dir = SCRIPT.parents[1] / "[93]"
    lib = gc_dir / "getcolortools.lua"
    vec, gen = gc_dir / "Vec3.lua", gc_dir / "gen_vertex.lua"
    if vec.is_file() and gen.is_file() and 10 in v1 and 11 in v1:
        script.append("local pushLegacy={" + ",".join(literal(s) for s in
                      (decode(vec), decode(gen), v1[10], v1[11])) + "}")
        transform = v2[10].split("local grid, active, an")[0]
        script.append("local pushPoint=" + literal(_bind_host_controls(transform) + "\nreturn transform,depth_plane\nend\nreturn render()"))
    if lib.is_file() and all(i in v1 for i in (16, 17, 19, 21, 22)):
        # Compare both meshes immediately before drawing. Exercise the original
        # option sections as well as the consumer, including unused settings.
        gc = read[gc_dir / "@GetColor-V2R.anm"]["GCv2[Draw(Mein)]"]
        original = gc.split('-- 描画 ///')[0] + '\nreturn POSdraw'
        modern = v2[16].split('_pix_pin, ptr, _G._AUL2_PIX_PIN = nil, nil, nil\n\nlocal tw')[0]
        assert len(original) < len(gc) and len(modern) < len(v2[16])
        script.append("local gcLegacy={" + ",".join(literal(s) for s in
                      (decode(lib), v1[16], v1[17], v1[21], v1[22], original, v1[19])) + "}")
        script.append("local gcGrid=" + literal(_bind_host_controls(modern) + "\nreturn grid,cols,rows\nend\nreturn render()"))
    print(run(vm, "\n".join(script)+CHECKS, "scene parity"))


CHECKS = r"""
local B=require("aul2box")
local function make()
    local o=__aul2_make_obj(12,60,.4,2,false)
    o.w,o.h,o.layer,o.index,o.num=192,108,3,0,1
    o.x,o.y,o.z,o.ox,o.oy,o.oz=0,0,0,0,0,0
    o.getpixeldata=nil
    o.getpixel=function(x,y)
        if x==nil then return o.w,o.h end
        return 0xffffff,1
    end
    o.getoption=function(k)
        if k=="camera_param" then return {x=0,y=0,z=-250,tx=10,ty=20,tz=30} end
    end
    o.polys,o.draws,o.opts={},{},{}
    o.drawpoly=function(t,n)
        assert(#t%n==0)
        for _,v in ipairs(t) do
            for _,f in ipairs(v) do assert(f==f and math.abs(f)<1e10) end
        end
        o.polys[#o.polys+1]=t
    end
    o.draw=function(...) o.draws[#o.draws+1]={...} end
    o.setoption=function(k,v) o.opts[k]=v end
    o.load=function() end
    o.rand=function(a,b,seed,i) return a+((seed or 0)*13+(i or 0)*31)%(b-a+1) end
    return o
end
local function apply(id,params,o)
    o=o or make()
    _G.obj=o
    local env=setmetatable({obj=o},{__index=_G})
    setfenv(assert(loadstring(init[id])),env)()
    for k,v in pairs(params) do env[k]=v end
    setfenv(assert(loadstring(body[id])),env)()
    return o
end
if poly26 then
    local classic,submit=assert(loadstring(poly26)),B.draw_mesh_pbr
    local cuts={42,20,98}
    local checks=0
    for _,cut in ipairs(cuts) do
        for _,width in ipairs({100,25,0,80,100}) do
            local o=make()
            local h=100
            local trim=h*.58578644*cut*.01
            local edge=(h-trim)*width*.01
            o.track0,o.track1,o.track2=2*h,trim,edge
            o.getvalue=function(k) assert(k=="zoom") return 100 end
            local faces,colors,side,thick={},{},nil,nil
            o.load=function(kind,fig,color,size,frame)
                colors[#colors+1]=color
                if frame then side,thick=size,frame end
            end
            local function vertex(x,y,z) return string.format("%.6f/%.6f/%.6f",x,y,z) end
            o.drawpoly=function(...)
                local v={...}
                local face={grp=#colors}
                for i=1,#v,3 do face[vertex(v[i],v[i+1],v[i+2])]=true end
                faces[#faces+1]=face
            end
            setfenv(classic,setmetatable({obj=o,col1=0xffffff,col2=0xccffcc,col3=0xffff00,ANT=1},{__index=_G}))()
            assert(#faces==26 and side==2*(h-trim) and thick==edge)
            local submitted=false
            B.draw_mesh_pbr=function(_,v,idx,req,grp)
                submitted=true
                assert(req.albedo_hex==colors[1] and req.facet2==colors[2] and req.facet3==colors[3])
                local total={0,0,0}
                for i,g in ipairs(grp) do
                    local function point(k)
                        local b=idx[i*3-3+k]*3
                        return v[b+1]*h/.78,v[b+2]*h/.78,v[b+3]*h/.78
                    end
                    local ax,ay,az=point(1)
                    local bx,by,bz=point(2)
                    local cx,cy,cz=point(3)
                    local ux,uy,uz=bx-ax,by-ay,bz-az
                    local vx,vy,vz=cx-ax,cy-ay,cz-az
                    local nx,ny,nz=uy*vz-uz*vy,uz*vx-ux*vz,ux*vy-uy*vx
                    assert(nx*ax+ny*ay+nz*az>0,"26-face winding")
                    total[g]=total[g]+math.sqrt(nx^2+ny^2+nz^2)*.5
                    if g~=1 or width==100 then
                        local match=false
                        for _,f in ipairs(faces) do
                            if g==f.grp and f[vertex(ax,ay,az)] and f[vertex(bx,by,bz)] and f[vertex(cx,cy,cz)] then
                                f.used=true
                                match=true
                            end
                        end
                        assert(match,"26-face triangle")
                    end
                end
                for _,f in ipairs(faces) do assert(f.used or f.grp==1 and width<100) end
                assert(math.abs(total[1]-6*(side^2-(side-2*thick)^2))<1e-7,"square frame area")
                checks=checks+1
                return true
            end
            apply(903,{family_mode=1,prim_kind=9,prim_rad=1,prim_cut=cut,prim_frame=width,
                      p1_subdiv_lvl=0,mat_albedo=colors[1],prim_c2=colors[2],prim_c3=colors[3],wireframe=0})
            assert(submitted,"missing 26-face submission")
        end
    end
    B.draw_mesh_pbr=submit
    assert(checks==15)
    print('26-face frame geometry and colours: '..checks..' cases')
end
-- Compare long paths in lockstep rather than allocating both meshes. Older
-- A/B prepend the origin. V2 lists take a raw XYZ first point even in MP-B.
if mpSource then
    local function path(target,n,style,axis,rel,steps,frame,guide,failBatch,chain,auto)
        local old=target==804 or target==810
        local keys=target>=811
        local input=({[801]=0,[804]=0,[807]=1,[810]=4,[811]=2,[812]=3})[target]
        local a,b=make(),make()
        local xyz,tw,raw={},{},{}
        for i=1,n do
            local p={50+i*3,35+i*.25,30+math.sin(i/13),i%43*5-71}
            raw[i]=p
            for k=1,3 do xyz[#xyz+1]=p[k] end
            tw[i]=p[4]
        end
        local names={["track.mp_x"]=0,["track.mp_y"]=1,["track.mp_z"]=2,["track.mp_angle"]=3}
        for _,o in ipairs({a,b}) do
            o.frame,o.totalframe,o.screen_w=frame,60,1280
            o.getoption=function(k) if k=="section_num" then return n-1 end end
            o.getvalue=function(k,t,i)
                k=names[k] or k
                if type(k)=="number" then return raw[i==-1 and n or i+1][k+1] end
            end
            o.setfont=function(_,size) o.labelSize=size end
            o.load=function(kind,id,color)
                o.marker,o.color,o.label=id,color,kind=="text" and tonumber(id)
            end
            o.effect=function() end
        end
        local line,point,text={},{},{}
        a.drawpoly=function(...)
            local v={...}
            if not a.marker then coroutine.yield(v)
            elseif a.marker=="円" then
                point[#point+1]={(v[1]+v[7])/2,(v[2]+v[8])/2,(v[3]+v[9])/2,a.color}
            else
                for i=0,3 do line[#line+1]={v[3*i+1],v[3*i+2],v[3*i+3],a.color} end
            end
        end
        a.draw=function()
            if a.label then text[a.label]={a.ox,a.oy,a.oz,a.labelSize}
            else coroutine.yield({a.ox,a.oy,a.oz}) end
        end
        local opt={obj=a,math=math,BN=steps,CHA=style==5 and 1 or style,TY=1-rel,TOPA=style==5 and 1 or 0,
            APP=guide,SEC=axis,STW=49.5,foc=2,FS=.375,PCOL=0xff0000,QCOL=0x0000ff}
        local run=coroutine.create(function()
            if not keys then
                local start=setfenv(assert(loadstring(mpSource[target-2])),opt)
                local add=setfenv(assert(loadstring(mpSource[target-1])),opt)
                for i=1,n-1 do
                    a.track0,a.track1,a.track2,a.track3=unpack(raw[i])
                    if i==1 then start() else add() end
                end
                a.track0,a.track1,a.track2,a.track3=unpack(raw[n])
            end
            setfenv(assert(loadstring(mpSource[target])),opt)()
        end)
        local function next_draw()
            local ok,v=coroutine.resume(run)
            assert(ok,v)
            return v
        end
        local checked,calls,err,ln,mk,labels=0,0,0,0,0,0
        local function check(x,y)
            local e=math.abs(x-y)
            assert(e<1e-8,table.concat({target,style,axis,checked,x,y,e}," / "))
            err=math.max(err,e)
        end
        local function guide_vertex(v,p)
            for j=1,3 do check(v[j],p[j]) end
            check(v[4],p[4]==0xff0000 and 1 or 0)
            check(v[6],p[4]==0x0000ff and 1 or 0)
        end
        b.drawpoly=function(vertices,arity)
            assert(#vertices<=12288 and #vertices%arity==0)
            if #vertices[1]==7 then
                if coroutine.status(run)~="dead" then assert(not next_draw()) end
                if arity==4 then
                    for _,v in ipairs(vertices) do ln=ln+1; guide_vertex(v,line[ln]) end
                else
                    for i=1,#vertices,60 do mk=mk+1; guide_vertex(vertices[i],point[mk]) end
                end
                return
            end
            calls=calls+1
            for i=1,#vertices,4 do
                local expected=assert(next_draw())
                for k=0,3 do
                    local v=vertices[i+k]
                    for j=1,3 do check(v[j],expected[3*k+j]) end
                    check(v[4],expected[13+2*k]/a.w)
                    check(v[5],expected[14+2*k]/a.h)
                end
                checked=checked+1
            end
        end
        b.draw=function()
            local p=b.label and text[b.label] or assert(next_draw())
            check(b.ox,p[1]); check(b.oy,p[2]); check(b.oz,p[3])
            if b.label then labels=labels+1; check(b.labelSize,p[4]) else checked=checked+1 end
        end
        local handles=0
        b.setanchor=function(name,total)
            assert(name=="mp_xyz")
            if total>128 then return false end
            handles=total
        end
        local instances=B.render.instances
        if failBatch then
            local get=b.getoption
            b.getoption=function(k)
                if k=="drawtarget" then return "framebuffer" end
                return get(k)
            end
            b.ox,b.oy,b.oz,b.rx,b.ry,b.rz,b.zoom=13,14,15,0,0,0,1
            B.render.instances=function(o,face,offsets,alpha)
                calls=calls+1
                assert(o.ox==0 and o.oy==0 and o.oz==0 and alpha==1)
                assert(#face==4 and face[1][1]==-o.w/2 and face[3][2]==o.h/2)
                assert(#offsets%3==0 and #offsets<=12288)
                if calls==failBatch then return false end
                for i=1,#offsets,3 do
                    local p=assert(next_draw())
                    for j=1,3 do check(offsets[i+j-1],p[j]) end
                    checked=checked+1
                end
                return true
            end
        end
        local params={bz_mode=5,mp_input=input,mp_n=auto and 0 or n,mp_origin=(old or keys) and 1 or 0,mp_stw=49.5,
            mp_steps=steps,mp_relative=rel,mp_tw=tw,mp_xyz=xyz,mp_rtp=xyz,mp_draw=style,mp_axis=axis,
            mp_guide=guide,mp_focus=2,mp_fs=.375}
        if chain then
            local env=setmetatable({obj=b},{__index=_G})
            setfenv(assert(loadstring(init[799])),env)()
            for k,v in pairs(params) do env[k]=v end
            env.mp_xyz,env.mp_rtp,env.mp_tw={},{},{}
            local execute=setfenv(assert(loadstring(body[799])),env)
            for i=1,n do
                env.mp_input=i==1 and 5 or (i==n and (input==0 and 7 or input==1 and 8 or 9) or 6)
                env.mp_origin=i==1 and params.mp_origin or 0
                env.mp_x,env.mp_y,env.mp_z,env.mp_angle=unpack(raw[i])
                execute()
                if i<n then assert(checked==0) end
            end
            assert(not next(B.bus.read_render("mp_chains",b,0).pending))
        else
            apply(799,params,b)
        end
        if failBatch then
            B.render.instances=instances
            assert(b.ox==13 and b.oy==14 and b.oz==15)
        end
        if coroutine.status(run)~="dead" then assert(not next_draw()) end
        if input==0 and not chain then assert(handles==math.min(n,128)) end
        assert(ln==#line and mk==#point and labels==#text)
        assert(checked>0)
        return checked,calls,err,labels
    end
    for _,id in ipairs({801,804,807,810,811,812}) do
        local old=id==804 or id==810
        local cnt,maximum,numLabels=0,0,0
        for _,style in ipairs({0,1,2,3,4,5}) do
            if not old or style<3 or style==5 then
                for rel=0,1 do
                    local axis=(old or style==3 or style==4) and 0 or style%3
                    local _,_,e,lab=path(id,7,style,axis,rel,11,35,1)
                    cnt,maximum,numLabels=cnt+1,math.max(maximum,e),numLabels+lab
                    if id<811 then
                        local _,_,chainError=path(id,7,style,axis,rel,11,35,1,nil,true)
                        maximum=math.max(maximum,chainError)
                    end
                end
            end
        end
        local segments,calls,e=path(id,old and 512 or 78,0,0,1,128,60,0)
        assert(segments==(old and 65536 or 9856) and calls==math.ceil(segments/3072))
        local partial,_,partialErr=path(id,101,1,0,0,128,52,0)
        assert(partial>8192)
        local long,_,longError=path(id,1153,0,0,1,3,60,1,nil,id<811)
        assert(long==(old and 1153 or 1152)*3)
        maximum=math.max(maximum,longError)
        if id<811 then
            local full,_,fullError=path(id,4301,0,0,0,2,60,0,nil,false,true)
            assert(full==(old and 4301 or 4300)*2)
            maximum=math.max(maximum,fullError)
        end
        if not old then
            for _,reject in ipairs({0,2}) do
                local copies,batches,copyErr=path(id,78,4,0,1,128,60,0,reject)
                assert(copies==9857 and batches==(reject==0 and 3 or 2))
                maximum=math.max(maximum,copyErr)
            end
        end
        print(string.format("MP %d: %d guide cases, %d labels, %d quads / %d batches + %d partial, max %.5g",
            id,cnt,numLabels,segments,calls,partial,math.max(maximum,e,partialErr)))
    end
    local base=make()
    apply(799,{bz_mode=5,mp_input=5,mp_x=11},base)
    for _,k in ipairs({"id","layer","index","scene_id","originframe"}) do
        local other=make()
        other[k]=928
        apply(799,{bz_mode=5,mp_input=7},other)
        assert(#other.polys==0,"unexpected chain consumer: "..k)
    end
    apply(799,{bz_mode=5,mp_input=6,mp_x=52},base)
    apply(799,{bz_mode=5,mp_input=7,mp_x=82},base)
    assert(#base.polys==1)
    apply(799,{bz_mode=5,mp_input=7},base)
    assert(#base.polys==1)
    print("MP chained effects: 40 short paths, 4 chains and 2 keyframed paths at 1153 knots, 4 auto lists at 4301 points")
end
-- Inspect submissions synchronously: the renderer reuses rows after each
-- draw. Verify every grid edge and triangle in the 21-plane case.
local batchVertices,batchCalls=0,0
do
    local function object(arity,fields,inspect)
        local o=make()
        o.w,o.h=1920,1080
        o.getpixel=function(x) if x==nil then return o.w,o.h end return 0xff8000,.4 end
        local n,calls=0,0
        o.drawpoly=function(t,k)
            assert(k==arity and #t>0 and #t<=16384 and #t%k==0)
            for j=1,#t,k do
                assert(#t[j]==fields and #t[j+k-1]==fields)
                inspect(n,t,j)
                n=n+1
            end
            calls=calls+1
            batchCalls=batchCalls+1
            batchVertices=batchVertices+#t
        end
        return o,function(expected)
            assert(calls>1 and n==expected,"batch primitive count "..n.." / "..expected)
        end
    end
    local nx,ny,nz=50,28,21
    local plane=nx*ny
    local edges=plane*2-nx-ny
    local cells=(nx-1)*(ny-1)
    local function close(a,b)
        if not (math.abs(a-b)<1e-8) then
            error("projected vertex mismatch "..a.." vs "..b.." after "..batchCalls.." calls",2)
        end
    end
    local function factor(z) return 1100/(1100+100-10*z) end
    local function applyVolume(style,check)
        local o,done=object(style==4 and 3 or 4,7,check)
        apply(16,{gv_seed=0,gv_style=style,gv_step=6,gv_noise=0,gv_zsc=0,gv_zdiv=20,
            gv_zpitch=-10,gv_rx=0,gv_ry=0,gv_fog=0,gv_depth=style==2 and 1 or 0,
            gv_blur=8,gv_focus=4000,gv_dalpha=0},o)
        return done
    end
    local function checkDot(n,t,j)
        local id=math.floor(n/nz)
        local s=factor(n%nz)
        close((t[j][1]+t[j+2][1])*.5,(id%nx/(nx-1)-.5)*1920*s)
        close((t[j][2]+t[j+2][2])*.5,(math.floor(id/nx)/(ny-1)-.5)*1080*s)
        close(t[j][4],1)
        close(t[j][5],128/255)
    end
    applyVolume(0,function(n,t,j)
        if n>=edges*nz then
            checkDot(n-edges*nz,t,j)
            close(t[j][7],.4)
            return
        end
        local s=factor(math.floor(n/edges))
        local idx=n%edges
        local y=math.floor(idx/(nx*2-1))
        local pair=idx%(nx*2-1)
        local x=y==ny-1 and pair or math.floor(pair/2)
        local dx=(y==ny-1 or x<nx-1 and pair%2==0) and 1 or 0
        close((t[j][1]+t[j+3][1])*.5,(x/(nx-1)-.5)*1920*s)
        close((t[j][2]+t[j+3][2])*.5,(y/(ny-1)-.5)*1080*s)
        close((t[j+1][1]+t[j+2][1])*.5,((x+dx)/(nx-1)-.5)*1920*s)
        close((t[j+1][2]+t[j+2][2])*.5,((y+1-dx)/(ny-1)-.5)*1080*s)
        close(t[j][4],1)
        close(t[j][7],.4*.72)
    end)((edges+plane)*nz)
    -- #11: Verify depth-banded real blur path (1 quad per point + exact ぼかし radius)
    -- AND Gaussian geometric fallback when copybuffer is unavailable.
    do
        local blurs={}
        local saved_fx=B.render.effect
        B.render.effect=function(_,name,...)
            blurs[#blurs+1]={name,...}
            return true
        end
        local o,done=object(4,7,function(n,t,j)
            checkDot(n,t,j)
            close(t[j][7],.4)
        end)
        apply(16,{gv_seed=0,gv_style=2,gv_step=6,gv_noise=0,gv_zsc=0,gv_zdiv=20,
            gv_zpitch=-10,gv_rx=0,gv_ry=0,gv_fog=0,gv_depth=1,
            gv_blur=8,gv_focus=4000,gv_dalpha=0},o)
        done(plane*nz)
        assert(#blurs==1 and blurs[1][1]=="ぼかし" and blurs[1][2]=="範囲" and math.abs(blurs[1][3]-8)<1e-8 and blurs[1][4]=="サイズ固定" and blurs[1][5]==1,"#11 banded blur call")
        -- Multi-depth far -> in-focus -> near band ordering & exact radii.
        blurs={}
        local mo=make()
        mo.w,mo.h=64,64
        mo.getoption=function(k)
            if k=="camera_param" then return {x=0,y=0,z=-1024,tx=0,ty=0,tz=0} end
        end
        local band_events={}
        mo.drawpoly=function(t,k) band_events[#band_events+1]="poly:"..(#t/k) end
        B.render.effect=function(_,name,_,r)
            band_events[#band_events+1]=string.format("blur:%.2f",r)
            blurs[#blurs+1]=r
            return true
        end
        apply(16,{gv_seed=0,gv_style=2,gv_step=32,gv_noise=0,gv_zsc=0,gv_zdiv=4,
            gv_zpitch=300,gv_rx=0,gv_ry=0,gv_fog=0,gv_depth=1,
            gv_focus=0,gv_band=50,gv_fade=600,gv_blur=20,gv_dalpha=0},mo)
        -- 5 z-layers: -600, -300, 0 (sharp!), +300, +600 -> far bands first, then sharp (no blur), then near bands.
        assert(#blurs==4,"#11 far+near band count: "..#blurs)
        assert(blurs[1]>blurs[2] and blurs[3]<blurs[4],"#11 optical far->near ordering")
        B.render.effect=saved_fx
        -- Fallback when host blur effect is absent: Gaussian-weighted 4-ring PSF.
        B.render.effect=nil
        local fo,fdone=object(4,7,function(n,t,j)
            checkDot(math.floor(n/4),t,j)
            assert(t[j][7]>0 and t[j][7]<.2)
        end)
        apply(16,{gv_seed=0,gv_style=2,gv_step=6,gv_noise=0,gv_zsc=0,gv_zdiv=20,
            gv_zpitch=-10,gv_rx=0,gv_ry=0,gv_fog=0,gv_depth=1,
            gv_blur=8,gv_focus=4000,gv_dalpha=0},fo)
        B.render.effect=saved_fx
        fdone(4*plane*nz)
    end
    applyVolume(4,function(n,t,j)
        local s=factor(math.floor(n/(2*cells)))
        local idx=math.floor(n/2)%cells
        local x,y=idx%(nx-1),math.floor(idx/(nx-1))
        for k=0,2 do
            local dx=(k==1 or k==2 and n%2==0) and 1 or 0
            local dy=(k==2 or k==1 and n%2==1) and 1 or 0
            close(t[j+k][1],((x+dx)/(nx-1)-.5)*1920*s)
            close(t[j+k][2],((y+dy)/(ny-1)-.5)*1080*s)
            close(t[j+k][7],.4)
        end
    end)(2*cells*nz)
    -- A tilted cloud overlaps in camera Z. Sorting each draw separately
    -- would break compositing even if every primitive survived the split.
    local depths={}
    local c,s=math.cos(math.rad(30)),math.sin(math.rad(30))
    local function center(x,z)
        local px=x*1920/(nx-1)-960
        return 1100*(px*c+z*s)/(1100+z*c-px*s)
    end
    for z=-100,100,10 do
        for x=0,nx-2 do
            for half=1,2 do
                local wx=1920*(x+half/3)/(nx-1)-960
                local ax,bx=center(x,z),center(x+1,z)
                depths[#depths+1]={z*c-wx*s,ax,bx,half==1 and ax or bx}
            end
        end
    end
    table.sort(depths,function(a,b) return a[1]>b[1] end)
    local tilted,tiltedDone=object(3,7,function(n,t,j)
        local f=depths[math.floor(n/(ny-1))+1]
        for k=0,2 do close(t[j+k][1],f[k+2]) end
    end)
    apply(16,{gv_seed=0,gv_style=4,gv_step=6,gv_noise=0,gv_zsc=0,gv_zdiv=20,
        gv_zpitch=10,gv_rx=0,gv_ry=30,gv_fog=0},tilted)
    tiltedDone(2*cells*nz)
    -- Radius 33 reaches the four axial neighbors but not the diagonals or
    -- other layers. Count the k-NN quads separately from their dots.
    local links=(26*14+27*13)*4
    local stars,starsDone=object(4,7,function(n,t,j)
        if n<links then assert(t[j][7]>0 and t[j][7]<.4)
        else close(t[j][7],.4) end
    end)
    stars.w,stars.h=800,420
    apply(16,{gv_seed=0,gv_style=3,gv_step=30,gv_noise=0,gv_zsc=0,gv_zdiv=3,
        gv_zpitch=100,gv_lr=33,gv_knn_k=4,gv_rx=0,gv_ry=0,gv_fog=0},stars)
    starsDone(links+27*14*4)
    local o,done=object(4,5,function(n,t,j)
        close(t[j][1],(math.floor(n%10000/100)-50)*5)
        close(t[j][2],(n%100-50)*5)
        close(t[j+2][4],1)
        close(t[j+2][5],1)
    end)
    apply(820,{gv_wire=1,gv_wnx=100,gv_wny=100,gv_wfill=1},o)
    done(20000)
    for _,gap in ipairs({2,.5}) do
        local stamps,k=make(),0
        stamps.draw=function() k=k+1 end
        apply(820,{gv_wire=1,gv_wnx=100,gv_wny=100,gv_ww=600,gv_wh=600,
                   gv_wstamp=1,gv_wgap=gap},stamps)
        if gap==2 then assert(k==101*101+2*100*101*2)
        else assert(k>=101*101 and k<=65536) end
    end
end
local pushSamples,depthSamples=0,0
if pushLegacy then
    local old={}
    for i,s in ipairs(pushLegacy) do old[i]=assert(loadstring(s,"GEN-VERTEX "..i)) end
    local setup=assert(loadstring(init[16]))
    local modern=assert(loadstring(pushPoint))
    for _,rot in ipairs({{0,0,0},{10,-50,100}}) do
        for _,str in ipairs({-100,50,250}) do
            for mode=0,1 do
                local o=make()
                o.x,o.y,o.z=50,0,-40
                o.ox,o.oy,o.oz=-12,7,4
                o.cx,o.cy,o.cz=13,-34,2
                o.rx,o.ry,o.rz=unpack(rot)
                o.getvalue=function(k)
                    return ({zoom=140,["layer8.x"]=23,["layer8.y"]=19,["layer8.z"]=4,
                             ["layer9.x"]=77,["layer9.y"]=-11,["layer9.z"]=-35})[k]
                end
                o.track0,o.track1,o.track2,o.track3,o.check0=75,str,115,136,mode==1
                local env=setmetatable({obj=o,layer={8,9},p_col=0x332211,require=function() end,
                    RGB=function() return 51,34,17 end},{__index=_G})
                setfenv(old[1],env)()
                local gen=setfenv(old[2],env)()
                env.gen_vertex=gen
                gen:init(4,4,0,1)
                gen.is_rotated=true
                local v=setmetatable({obj=o},{__index=_G})
                setfenv(setup,v)()
                local cfg={rx=0,ry=0,rz=0,field_layers={8,9},field_gain=1,field_color=env.p_col,
                           field_alpha=115,field_tint=136,push_rad=75,push_str=str,outer=mode}
                for key,val in pairs(cfg) do v["gv_"..key]=val end
                local transform=setfenv(modern,v)()
                local result={}
                for i=1,17 do
                    local x,y,z=i*7-50,100-i*8,i*3-23
                    gen.vertex[i]={x,y,z,.7,.5,.9,.8}
                    result[i]={transform(i-1,i,0,0,0,.7,.5,.9,.8,x,y,z)}
                end
                setfenv(old[3],env)()
                for i,vert in ipairs(gen.vertex) do
                    for j=1,7 do
                        assert(math.abs(vert[j]-result[i][j])<1e-8,
                               string.format("Pushapart %d/%d %.10g != %.10g",i,j,vert[j],result[i][j]))
                    end
                    pushSamples=pushSamples+1
                end
            end
        end
    end
    assert(pushSamples==204)
    for _,camera in ipairs({{0,0,-1024,0,0,0},{-128,237,-370,24,128,540},{154,-74,35,154,-74,35}}) do
        for _,focus in ipairs({-750,0,320}) do
            for fade=0,1 do
                local o=make()
                o.x,o.y,o.z=96,-5,13
                o.getoption=function(k)
                    if k=="camera_param" then
                        return {x=camera[1],y=camera[2],z=camera[3],tx=camera[4],ty=camera[5],tz=camera[6]}
                    end
                end
                o.track0,o.track1,o.track2,o.track3,o.check0=focus,140,500,3,fade==1
                local env=setmetatable({obj=o,require=function() end,f_col=0x16aabb,n_col=0xfedcba,col_strg=82,
                    RGB=function(c) return math.floor(c/65536),math.floor(c/256)%256,c%256 end},{__index=_G})
                setfenv(old[1],env)()
                local gen=setfenv(old[2],env)()
                env.gen_vertex=gen
                gen:init(4,4,0,1)
                local v=setmetatable({obj=o},{__index=_G})
                setfenv(setup,v)()
                v.gv_depth,v.gv_focus,v.gv_band,v.gv_fade,v.gv_blur=1,focus,140,500,3
                v.gv_dalpha,v.gv_dtint,v.gv_dfar,v.gv_dnear=fade,82,env.f_col,env.n_col
                local _,depth=setfenv(modern,v)()
                local result={}
                for i=1,27 do
                    gen.vertex[i]={i*5-60,100-i*8,150*i-2200,.7,.5,.9,.8}
                    result[i]={depth(unpack(gen.vertex[i]))}
                end
                setfenv(old[4],env)()
                for i,p in ipairs(gen.vertex) do
                    for j=1,4 do assert(math.abs(result[i][j]-p[3+j])<1e-8,"GEN-VERTEX depth RGBA") end
                    assert(math.abs(result[i][5]-p.depth*3)<1e-8,"GEN-VERTEX depth blur")
                    depthSamples=depthSamples+1
                end
            end
        end
    end
    assert(depthSamples==486)
end
local gcSamples=0
if gcLegacy then
    local function rgb(c,g,b)
        if g then return c*65536+g*256+b end
        return math.floor(c/65536),math.floor(c/256)%256,c%256
    end
    local palette={0xff0000,0x007f00,0x00007f,0x555555,0xffff00,0x00ffff,0xff00ff,0}
    local hue={0,120,240,0,60,180,300,0}
    local function hsv(c)
        for i,k in ipairs(palette) do
            if k==c then return hue[i],(i==4 or i==8) and 0 or 100,100 end
        end
        error("unexpected sample")
    end
    local function gridObj()
        local o=make()
        o.w,o.h=101,79
        o.getpixel=function(x,y)
            if not x then return o.w,o.h end
            return palette[(x+3*y)%8+1],({0,.035,.08,.2,.4,.75,.9,1})[(2*x+y)%8+1]
        end
        o.rx,o.ry,o.rz=13,-27,71
        o.getvalue=function(k,time)
            local dt=(time or o.time)-o.time
            if k=="rx" then return 13+61*dt end
            if k=="ry" then return -27+27*dt end
            if k=="rz" then return 71-90*dt end
            if k=="x" then return dt*34 end
            if k=="y" then return dt*22 end
            if k=="z" then return dt*dt*38 end
            if k=="layer8.x" then return 65 end
            if k=="layer8.y" then return 12 end
            if k=="layer8.z" then return -7 end
            return k=="zoom" and 100 or 0
        end
        o.effect,o.copybuffer,o.setanchor=function() end,function() end,function() end
        o.getoption=function() return "" end
        return o
    end
    local src={}
    for i,s in ipairs(gcLegacy) do src[i]=assert(loadstring(s,"GCv2 source "..i)) end
    local modern=assert(loadstring(gcGrid,"GCv2 grid"))
    local setup=assert(loadstring(init[16]))
    for variant=0,9 do
        local delay=variant>=4
        local mode=variant%4
        local depth=variant==8 and 3 or variant==9 and 25 or 0
        local pitch=variant==8 and -43 or 17
        for i=variant==9 and 7 or 0,8 do
            for pre=0,1 do
                local q=gridObj()
                local a=setmetatable({obj=q,RGB=rgb,HSV=hsv,require=function() end,
                    ma=0,ms={0,0},dv={4,3,depth,pitch},al=0,rm=0,fg="",fl=1000,zoomd=150}, {__index=_G})
                setfenv(src[1],a)()
                a.getcolortools.Camparam=function() return {} end
                local function exec(k,x,y,z,t,b)
                    q.track0,q.track1,q.track2,q.track3,q.check0=x,y,z,t,b==1
                    return setfenv(src[k],a)()
                end
                a.map,a.mapd,a.rnd,a.pos={i,5,6,8},{mode,0,1,2},{.2,-1,1.6},{0,0,0}
                exec(2,77,-32,41,36,pre)
                a.GetColorOption.noise=nil
                a.map,a.mapd,a.scl,a.bias={5,i,7,4},{0,mode,2,1},{0,0,0},pre
                exec(3,40,55,60,37,1)
                a.U,a.V,a.W,a.frec,a.phase,a.amp=30,-10,0,(i%2==0 and 1.5 or 10),-.33,.7
                exec(4,22,-43,10,0,pre)
                a.f_anc,a.fixanchor,a.layer,a.rad_d={12,-3,6},1,{8},{0,15}
                a.fzoom,a.alpha,a.col_am,a.col,a.rnd=50,-25,35,0x993344,{.1,.3,-.05}
                exec(5,55,60,mode%2,1)
                if delay then exec(7,41,i%5,i%6,17,pre) end
                local ref=exec(6,1,100,100,0,0)
                local v=setmetatable({obj=gridObj()},{__index=_G})
                setfenv(setup,v)()
                local cfg={step=24,noise=0,zsc=0,seed=0,rx=13,ry=-27,rz=71,fog=0,
                    lag=delay and .41 or 0,lag_r=delay and .17 or 0,lag_map=i%5,lag_dir=i%6,lag_inv=pre,
                    pos_map_x=i,pos_map_y=5,pos_map_z=6,pos_map_r=8,
                    pos_mode_x=mode,pos_mode_z=1,pos_mode_r=2,rnd={.2,-1,1.6},zdiv=depth,zpitch=pitch,pre=pre,
                    pos_x=77,pos_y=-32,pos_z=41,pos_r=36,
                    sca_map_x=5,sca_map_y=i,sca_map_z=7,sca_map_r=4,
                    sca_mode_y=mode,sca_mode_z=2,sca_mode_r=1,bias=pre,
                    sca_x=40,sca_y=55,sca_z=60,sca_r=37,
                    shift_h=22,shift_s=-43,shift_l=10,shift_u=30,shift_v=-10,
                    freq=a.frec,phase=-.33,gain=.7,invert=pre,
                    field_count=1,field_pts=a.f_anc,field_world=1,field_layers={8},
                    field_radius={0,15},field_zoom=50,field_alpha=-25,field_tint=35,
                    field_color=0x993344,field_noise=a.rnd,push_rad=55,push_str=60,outer=mode%2}
                for key,val in pairs(cfg) do v["gv_"..key]=val end
                local grid,nx,ny=setfenv(modern,v)()
                local layers=math.min(20,depth)+1
                assert(nx==5 and ny==4 and #grid==nx*ny*layers)
                for xy=1,nx*ny do
                    local x,y=(xy-1)%nx+1,math.floor((xy-1)/nx)+1
                    for z=1,layers do
                        local old,new=ref[x][y][z],grid[(z-1)*nx*ny+xy]
                        local expected={old.pos[1],old.pos[2],old.pos[3],old.rgb.r,old.rgb.g,old.rgb.b,old.alpha,old.zoom}
                        local observed={new.wx,new.wy,new.wz,new.r,new.g,new.b,new.a,new.psc*(1100+new.wz)/1100}
                        for k,value in ipairs(expected) do
                            assert(math.abs(value-observed[k])<1e-8,
                                string.format("GC %d/%d/%d (%d,%d,%d) #%d %.12g != %.12g",variant,i,pre,x,y,z,k,value,observed[k]))
                        end
                        gcSamples=gcSamples+1
                    end
                end
            end
        end
    end
    assert(gcSamples==2880+1440+1680)
    -- Each XY plane has its own edges and triangles. No spurious joins
    -- from its bottom row to the next plane's top row.
    for _,style in ipairs({1,4}) do
        local function vertices(divs)
            local o=apply(16,{gv_seed=303,gv_style=style,gv_noise=0,gv_zsc=0,gv_rnd={1,1,1},gv_zdiv=divs,gv_zpitch=-43})
            assert(#o.polys==1 and #o.polys[1]>0)
            return #o.polys[1]
        end
        assert(vertices(3)==4*vertices(0))
    end
end
local n=0
for _,curve in ipairs({10,37,500}) do
    for _,cx in ipairs({-57,0,100}) do
        for _,flip in ipairs({0,1}) do
            local o=apply(455,{p3_preset=0,p3_mode=3,p3_sph=1,p3_curv=curve,p3_sx=cx,p3_sy=-21,p3_flip=flip})
            assert(#o.polys==1 and #o.polys[1]==28*28*4)
            if sphere then
                local legacy=make()
                legacy.effect=function() end
                legacy.track0,legacy.track1,legacy.track2,legacy.check0=curve,cx,-21,flip==1
                local index=0
                legacy.drawpoly=function(...)
                    local values={...}
                    for k=0,3 do
                        index=index+1
                        local p=o.polys[1][index]
                        for j=1,3 do assert(math.abs(p[j]-values[k*3+j])<1e-8) end
                        local u,v=values[13+k*2]/o.w,values[14+k*2]/o.h
                        assert(math.abs(p[4]-(flip==1 and 1-u or u))<1e-9)
                        assert(math.abs(p[5]-(1-v))<1e-9)
                    end
                end
                setfenv(assert(loadstring(sphere)),{obj=legacy,math=math})()
                assert(index==28*28*4)
                n=n+index
            end
        end
    end
end
local a=apply(67,{cd_mode=1,cd_near=200,cd_span=100,cd_opacity=1})
assert(math.abs(a.alpha-.5)<1e-8)
local p=apply(156,{pj_mode=2,pj_scatter=1,pj_bill=1,pj_ox=2,pj_oy=-3,pj_oz=5,pj_aff=50})
local r=p.rand(-1000,1000,333,1)/100
assert(math.abs(p.ox-(10+2*r)*.5)<1e-8 and p.opts.billboard==3)
local o=make()
apply(145,{pj_mode=0},o)
local x=apply(145,{pj_mode=1,pj_total=100}).ox
assert(math.abs(apply(145,{pj_mode=1,pj_total=50}).ox-.5*x)<1e-8)
apply(116,{kd_mode=0,kd_custom=1,kd_palette=1,kd_color_a=0xffffff,kd_suffix="test"})
assert(TR.coltest[1]==0x494949 and TR.coltest[2]==0xffffff)
apply(116,{kd_mode=0,kd_custom=1,kd_palette=1,kd_color_a=0xff0000,kd_suffix="test"})
assert(TR.coltest[1]~=TR.coltest[4] and TR.coltest[2]>0xd00000)
if clearClass and clearSlot and clearObj then
    local cache,live={},{}
    local function image(scene)
        local o=make()
        o.scene_id=scene
        o.copybuffer=function(dst,src) live[dst]=live[src] or true; return true end
        o.clearbuffer=function(dst,w,h) assert(w==1 and h==1);live[dst]=nil end
        o.load=function(kind,msg) if kind=="text" then o.message=msg end end
        return o
    end
    local a,b=make(),image(18)
    local env={obj=a,require=function()end,tostring=tostring,
        rikky_module={image=function(op,id) assert(op=="c");cache[id]=nil end},
        Aodaruma={modules={checkRikkyModule=function()return true end},images={
            clear=function(ns,key) assert(ns=="rpt");cache[key]=nil end,
            getExist=function(ns,key) return cache[key] and 1 or 0 end}}}
    local function clear(src)
        setfenv(assert(loadstring(src)),env)()
    end
    local ids={1,16,17,38,99,100,299,300}
    for _,i in ipairs(ids) do
        cache[i]=true
        apply(168,{bf_op=0,bf_slot=i},b)
        apply(168,{bf_op=0,bf_slot=i},image(19))
    end
    local addresses={{1,1},{1,100},{99,1},{100,100},{300,100}}
    for _,pair in ipairs(addresses) do
        local m,c=pair[1],pair[2]
        local k=m.."."..c
        cache[k]=true
        apply(168,{bf_op=0,bf_slot=m,bf_class=c},b)
    end
    for _,pair in ipairs(addresses) do
        local m,c=pair[1],pair[2]
        local k=m.."."..c
        local meta=assert(B.bus.render_buffer(b,"rpt_"..k))
        for action=0,1 do
            a.track0,a.track1,a.track3,a.check0=c,m,1,action==1
            clear(clearClass)
            apply(168,{bf_op=9,bf_slot=m,bf_class=c,bf_do_clear=action,bf_clear_info=1},b)
            assert(live[meta.name]==cache[k])
            assert(b.message:find(action==0 and "not cleared now" or "cleared"))
            assert(B.bus.render_buffer(b,m))
            for _,other in ipairs(addresses) do
                local probe=other[1].."."..other[2]
                assert((B.bus.render_buffer(b,"rpt_"..probe) and true or nil)==cache[probe])
            end
        end
    end
    for n,i in ipairs(ids) do
        local meta=assert(B.bus.render_buffer(b,i))
        a.track0=i
        clear(n%2==0 and clearSlot or clearObj)
        apply(168,{bf_op=9,bf_slot=i},b)
        assert(not B.bus.render_buffer(b,i) and live[meta.name]==cache[i])
        assert(B.bus.render_buffer(image(19),i))
    end
    print("Image clearing: 8 ordinary IDs, 4 original class/memory pairs + 1 extended, 2 scenes")
end
if saveCamera and loadCamera then
    local count=0
    local function compare(a,b)
        if type(a)=="table" then
            for k,v in pairs(a) do compare(v,b[k]) end
            for k in pairs(b) do assert(a[k]~=nil) end
        else assert(a==b,"camera drift"); count=count+1 end
    end
    for mask=0,7 do
        for _,scale in ipairs({0,32.5,100,5000}) do
            local a,b=make(),make()
            local function camera()
                return {x=-165.8,y=33,z=825.25,tx=-17,ty=91,tz=5,ux=.2,uy=-.33,uz=.47,rz=-981,d=900,
                    focus=18, aperture=.33, custom={6,8,9}}
            end
            local env={obj=a,mx=mask%2,my=math.floor(mask/2)%2,mz=math.floor(mask/4)}
            a.getoption,b.getoption=camera,camera
            setfenv(assert(loadstring(saveCamera)),env)()
            apply(770,{act_mode=1},b)
            compare(env.aviutl_camera_param_copy,aviutl_camera_param_copy)
            for i=1,2 do
                a.track0,b.layer=i==1 and scale or 42,3+i
                setfenv(assert(loadstring(loadCamera)),env)()
                local p={act_mode=2,cph_mx=env.mx,cph_my=env.my,cph_mz=env.mz,cph_scale=a.track0}
                apply(770,p,b)
                compare(a.opts.camera_param,b.opts.camera_param)
                apply(770,p,b)
                compare(a.opts.camera_param,b.opts.camera_param)
            end
        end
    end
    for _,key in ipairs({"originframe","scene_id"}) do
        local c=make()
        c[key]=99
        apply(770,{act_mode=2},c)
        assert(c.opts.camera_param.z==-250 and not c.opts.camera_param.custom)
    end
    local c=make()
    c.getinfo=function(key) if key=="reference_frame" then return true end end
    apply(770,{act_mode=2},c)
    assert(c.opts.camera_param.z==-250 and not c.opts.camera_param.custom)
    print("Camera copy: "..count.." exact values")
end
if variableTrack and mimicSource and targetSource and parentSource and motionSource then
    local function motionObj(frame,layer)
        local o=make()
        o.layer,o.frame,o.framerate,o.time,o.totaltime=layer,frame,30,frame/30,2
        o.originframe,o.frame_s=frame,0
        o.ox,o.oy,o.oz=frame*.0625,-frame*.125,10
        o.rx,o.ry,o.rz=42,-23,15
        o.zoom,o.alpha,o.aspect=1.2,.6,-.4
        o.getvalue=function(key,t)
            assert(key:match("^layer3%."),key)
            local k=key:match("%.(%w+)$")
            return ({x=2*t+6*t*t,y=-4*t*t*t,z=t*5-12,rx=45*t,ry=-15,rz=t+17,
                zoom=80+t*30,alpha=.75-.1*t,aspect=.5+t*.1})[k]
        end
        o.effect=function(...) o.effectArgs={...} end
        return o
    end
    local function compare(a,b,name)
        assert(type(a)=="number" and type(b)=="number" and math.abs(a-b)<1e-8,
            name..": "..tostring(a).." / "..tostring(b))
    end
    local function execute(source,o,args)
        args.obj=o
        setfenv(assert(loadstring(source)),setmetatable(args,{__index=_G}))()
    end
    local v={VT={}}
    for _,slot in ipairs({1,9,16,0,-312,100000,31.5,"name"}) do
        local a=motionObj(20,3)
        a.track0,a.track1,a.track2,a.track3=-15003,.85,72,26
        v.save=slot
        execute(variableTrack,a,v)
        local raw=slot==1 or slot==9 or slot==16
        apply(116,{kd_mode=0,kd_custom=1,kd_a=a.track0,kd_b=a.track1,kd_c=72,kd_d=26,
            kd_slot=raw and slot or 1,kd_vt_group=raw and "" or tostring(slot)},motionObj(20,3))
    end
    for _,key in ipairs({3,"layer3"}) do
        for slot,values in pairs(v.VT[key]) do
            for i=1,4 do compare(values[i],VT[key][slot][i],"VariableTrack") end
        end
    end
    assert(VT[3][1]~=VT.layer3[1])
    for _,ms in ipairs({-5000,-37,0,375,5000}) do
        local a,b=motionObj(15,4),motionObj(15,4)
        a.track0,a.track1=3,ms
        execute(mimicSource,a,{xx=-150,yy=80,zz=13,ss=185})
        apply(116,{kd_mode=3,kd_mimic=1,kd_layer=3,kd_tz=ms,kd_mix_x=-150,kd_mix_y=80,kd_mix_z=13,kd_mix_s=185},b)
        for _,key in ipairs({"ox","oy","oz","zoom"}) do compare(a[key],b[key],"mimic "..key) end
    end
    local count=0
    for _,interval in ipairs({0,.071}) do
        local env={dt=interval==0 and 1/30 or interval}
        _G.OBJ=nil
        _G._AUL2_BUS.target_motion=nil
        _G._AUL2_BUS.target_columns=nil
        for _,frame in ipairs({0,1,2,58,59,60}) do
            local a,b=motionObj(frame,3),motionObj(frame,3)
            execute(motionSource,a,env)
            apply(116,{kd_mode=0,kd_legacy=1,kd_slot=6,kd_dt=interval},b)
            -- Re-evaluating the same frame must not zero the offset derivative.
            apply(116,{kd_mode=0,kd_legacy=1,kd_slot=6,kd_dt=interval},b)
            local rec=assert(B.bus.read_render("target_motion",b,3))
            for k,list in pairs(env.OBJ) do
                compare(list[3],rec[({v="speed",a="accel"})[k] or k],"motion "..frame.." "..k)
                compare(list[3],OBJ[k][3],"published "..k)
                count=count+1
            end
            -- Overwrite the generic output slot with another producer.
            local other=motionObj(frame,4)
            other.id=234
            other.getvalue=function() return 10 end
            apply(116,{kd_mode=0,kd_legacy=1,kd_slot=6,kd_dt=interval},other)
            for sym=0,4 do
                local ms=sym%2==1 and -175 or 392
                local c,d=motionObj(frame,4),motionObj(frame,4)
                c.track0,c.track1,c.track2,c.track3=ms,3,-5,7
                execute(parentSource,c,{OBJ=env.OBJ,layP="@-1",checkZ=sym%2,checkA=1-sym%2,
                    checkM=1,men=({"yz","xz","xy"})[sym] or "",checkT=sym==4 and 1 or 0})
                apply(116,{kd_mode=3,kd_legacy=1,kd_layer=-1,kd_relative=1,kd_tz=ms,kd_sym=sym,
                    kd_mzm=sym%2,kd_malp=1-sym%2,kd_shift={3,-5,7}},d)
                for _,key in ipairs({"ox","oy","oz","rx","ry","rz","zoom","alpha","aspect"}) do
                    compare(c[key],d[key],"parent "..key)
                    count=count+1
                end
            end
            for i,key in ipairs({"x","y","z","v","a","rx","ry","rz","zoom","alpha"}) do
                local c,d=motionObj(frame,4),motionObj(frame,4)
                c.track0,c.track1,c.track2,c.track3=3,-135,18,95
                execute(targetSource,c,{OBJ=env.OBJ,layP="@-1",target=key,refpar="z",checkO=1,checkE=1,
                    eff="test",tarE="value",par="k1",par2="k2",min=-500,max=325,tz=.125,dt=env.dt})
                apply(116,{kd_mode=1,kd_legacy=1,kd_layer=-1,kd_relative=1,kd_src=i-1,kd_dst=11,kd_link=3,
                    kd_fx="test",kd_target="value",kd_key1="k1",kd_key2="k2",kd_v1=18,kd_v2=95,
                    kd_min=-500,kd_max=325,kd_off=3,kd_scale=-135,kd_tz=125,kd_dt=interval,kd_add=1},d)
                compare(c.oz,d.oz,"linked "..key)
                for j,val in ipairs(c.effectArgs) do
                    if type(val)=="number" then compare(val,d.effectArgs[j],"filter "..key)
                    else assert(val==d.effectArgs[j]) end
                end
                count=count+1
            end
        end
    end
    local stale=motionObj(10,4)
    assert(not B.bus.read_render("target_motion",stale,3))
    stale.originframe,stale.scene_id=60,1
    assert(not B.bus.read_render("target_motion",stale,3))
    local normal=apply(116,{kd_mode=1,kd_layer=3,kd_src=14,kd_dst=0,kd_add=0},stale)
    compare(2+12*stale.time,normal.ox,"modern central velocity")
    local external={ox={[3]=.75},oy={[3]=2},oz={[3]=-12},rx={[3]=2},ry={[3]=90},rz={[3]=48},
        alpha={[3]=.25},zoom={[3]=0},aspect={[3]=-.3}}
    _G.OBJ=external
    local a,b=motionObj(15,4),motionObj(15,4)
    a.track0,a.track1,a.track2,a.track3=0,1,2,3
    execute(parentSource,a,{OBJ=external,layP="@-1",checkZ=1,checkA=1,checkM=0,checkT=1})
    apply(116,{kd_mode=3,kd_legacy=1,kd_relative=1,kd_layer=-1,kd_sym=4,kd_shift={1,2,3}},b)
    for _,key in ipairs({"ox","oy","oz","rx","ry","rz","zoom","alpha","aspect"}) do
        compare(a[key],b[key],"external OBJ "..key)
    end
    _G.OBJ=nil
    print("Layer motion comparisons: "..count.." + 204 OBJ values, 9 external channels, 64 VT values, 20 mimic channels")
end
if directLink and captureSource then
    local maximum,total=0,0
    local function match(a,b)
        if type(a)=="table" then
            assert(#a==#b)
            for i,v in ipairs(a) do match(v,b[i]) end
        else
            local delta=math.abs(a-b)
            assert(delta<1e-8,tostring(a).." vs "..tostring(b))
            maximum,total=math.max(delta,maximum),total+1
        end
    end
    local function object(layer,i)
        local a=make()
        a.layer,a.index,a.num=layer,i,5
        a.ox,a.oy,a.oz=11+i,15-i,9*i
        a.x,a.y,a.z=83,52,-40
        a.cx,a.cy,a.cz=-5,19,2+layer
        a.rx,a.ry,a.rz=20+i,-47-layer,81*i
        a.aspect,a.zoom,a.alpha=-.25,1.3,.7
        a.getvalue=function(k)
            if k:find("layer") then return 2 end
            return ({x=80,y=49,z=-44,alpha=.6,zoom=165,rx=42,ry=15,rz=-10})[k]
        end
        return a
    end
    for rotate=0,1 do
        for center=0,1 do
            local prev={GVA={}}
            for layer=3,5 do
                local alias=layer==3 and "Left" or tostring(layer)
                local key=layer==5 and {"Left",4} or {}
                for i=0,4 do
                    local a,b=object(layer,i),object(layer,i)
                    a.track0,a.track1,a.check0=rotate,0,center==1
                    prev.obj,prev.key,prev.name,prev.reset=a,key,layer==3 and alias or "",0
                    setfenv(assert(loadstring(captureSource)),setmetatable(prev,{__index=_G}))()
                    apply(116,{kd_mode=7,gv_output=layer==3 and alias or "",gv_center=center,
                        gv_rotate=rotate,gv_comp=key},b)
                    assert(GVA[layer]==GVA["param"..alias])
                    match({a.ox,a.oy,a.oz},{b.ox,b.oy,b.oz})
                    for _,k in ipairs({"x","X","pos","anc","rot","alpha","zoom","aspect","wh"}) do
                        match(prev.GVA[layer][k][i+1],GVA[layer][k][i+1])
                    end
                end
                match(prev.GVA["pos"..alias],GVA["pos"..alias])
                match(prev.GVA.comp,GVA.comp)
            end
            prev.GVA.Leftnest=prev.GVA.paramLeft.pos
            for _,order in ipairs({{5,2,1},false}) do
                for i=0,4 do
                    local a,b=object(5,i),object(5,i)
                    a.track0,a.track1,a.track2,a.track3,a.check0=3,75,100,5,true
                    local env={obj=a,GVA=prev.GVA,zom=0,alp=0,gva=1,name="Left",idx=order or nil}
                    setfenv(assert(loadstring(directLink)),setmetatable(env,{__index=_G}))()
                    apply(116,{kd_mode=6,dl_gva=1,dl_name="Left",dl_indices=order or {},dl_pos=75,
                        dl_layer=5,dl_abs=1},b)
                    match({a.ox,a.oy,a.oz,a.rx,a.ry,a.rz},{b.ox,b.oy,b.oz,b.rx,b.ry,b.rz})
                end
            end
        end
    end
    for _,case in ipairs({"scene_id","originframe"}) do
        local child=object(5,0)
        child[case]=90
        apply(116,{kd_mode=6,dl_gva=1,dl_name="Left"},child)
        assert(child.ox==11)
    end
    local reset=object(3,0)
    reset.num=1
    apply(116,{kd_mode=7,gv_output="Left",gv_reset=1,gv_info=1},reset)
    assert(not GVA[3] and not GVA.posLeft and GVA.paramLeft and #reset.draws==4)
    _G.GVA=nil
    print(string.format("GVA capture and links: %d numeric values, max %.10g",total,maximum))
end
if directLink then
    local function linkObject()
        local o=make()
        o.ox,o.oy,o.oz,o.rx,o.ry,o.rz,o.alpha,o.zoom=4,6,9,15,-12,23,.75,1.3
        o.getvalue=function(k)
            return ({x=14,y=-81,z=62,rx=20,ry=53,rz=-72,alpha=.8,zoom=115})[k:gsub("^layer1%.","")]
        end
        return o
    end
    for i=0,23 do
        local abs,z,alpha,gva=i%2,math.floor(i/2)%2,math.floor(i/4)%2,i>=8 and 1 or 0
        local a,b=linkObject(),linkObject()
        a.track0,a.track1,a.track2,a.track3,a.check0=1,135,-17,90,abs==1
        local env={obj=a,zom=z,alp=alpha,gva=gva,name="legacy",idx=i>=16 and {} or {i==15 and 0 or 2}}
        _G.GVA={legacynest={{0,1,2},{3,4,5}}}
        setfenv(assert(loadstring(directLink)),setmetatable(env,{__index=_G}))()
        apply(116,{kd_mode=6,dl_src=1,dl_pos=135,dl_rot=-17,dl_layer=90,dl_abs=abs,dl_zoom=z,
            dl_alpha=alpha,dl_gva=gva,dl_name="legacy",dl_indices=env.idx},b)
        for _,k in ipairs({"ox","oy","oz","rx","ry","rz","zoom","alpha"}) do
            assert(a[k]==b[k],"direct link "..k.." "..i)
        end
    end
    _G.GVA=nil
end
if revolveSource and spinSource then
    local rev,spin=assert(loadstring(revolveSource)),assert(loadstring(spinSource))
    local hits=0
    for _,frame in ipairs({16,3,10,16}) do
        local o=make()
        o.frame,o.framerate,o.time=frame,30,frame/30
        local function value(k)
            return {p2_btype=5,p2_world_id=14,p2_rev_history=1,p2_rev_angle=k>=8 and 40 or -75,
                    p2_rev_dx=10+k,p2_rev_dy=-2*k,p2_rev_scale=1.2,p2_rot_angle=3*k,
                    p2_rot_dx=15,p2_rot_dy=1,p2_rot_scale=.65,p2_rev_rate=0,p2_rot_rate=0}
        end
        o.getvalue=function(key,t)
            local f=key:match("^track%.(.+)$")
            if f then return value(math.floor(t*30+.5))[f] end
            return 0
        end
        apply(1041,value(frame),o)
        local state=_AUL2_BUS.phys2d[14]
        local _,spec=next(state.specs)
        local poses=spec.eccentric.poses
        for k=0,frame do
            local f=value(k)
            local a={staticPosX=0,staticPosY=0}
            local env={math=math,tostring=tostring,ap21Objects={["3"]=a},obj={layer=3,track0=f.p2_rev_angle,
                track1=f.p2_rev_dx,track2=f.p2_rev_dy,track3=f.p2_rev_scale}}
            setfenv(rev,env)()
            env.obj={layer=3,track0=f.p2_rot_angle,track1=f.p2_rot_dx,track2=f.p2_rot_dy,track3=f.p2_rot_scale}
            setfenv(spin,env)()
            assert(math.abs(poses[k][1]-a.ox*100)+math.abs(poses[k][2]-a.oy*100)+math.abs(poses[k][3]-math.deg(a.rz))<1e-8)
            hits=hits+1
        end
        assert(math.abs(o.ox-poses[frame][1])+math.abs(o.oy-poses[frame][2])<1e-8)
    end
    print("AP21 eccentric keyframes: "..hits.." poses")
end
if trackSource then
    local orig=assert(loadstring(trackSource))
    local loaded,sizeW,sizeH,reads=0,0,0,0
    local img={}
    local env=setmetatable({
        require=function() end,HSV=function() return 0,0,100 end,
        extbuffer={size=function() return sizeW,sizeH end,clear=function() sizeW,sizeH=0,0 end,
                   write=function() end,read=function() reads=reads+1 end},
        c=0xffffff,na="cachetest",f_c=1,f_="Arial",iv=0,ci=1,wh={220,20},TR={}
    },{__index=_G})
    local function render(v,held,scene)
        local a,b=make(),make()
        a.track0,a.track1,a.track2,a.track3=v,50,55,25
        a.setoption=function(k,_,w,h) if k=="dst" then sizeW,sizeH=w,h end end
        a.drawpoly=function() end
        a.setfont=function() end
        env.obj,env.ci,env.ra,env.rb,env.rc,env.rd=a,held,{25,125},{10,20},{0,100},{-100,100}
        setfenv(orig,env)()
        b.scene_id=scene or 0
        b.setfont=function() end
        b.copybuffer=function(dst,src)
            if src=="tempbuffer" then return true end
            if dst=="object" then
                if not img[src] then return false end
                loaded=loaded+1
            else img[dst]=true end
            return true
        end
        apply(116,{kd_mode=0,kd_custom=1,kd_hud=1,kd_hud_hold=held,kd_range=1,kd_palette=1,
            kd_color_a=0xffffff,kd_a=v,kd_b=50,kd_c=55,kd_d=25,kd_suffix="cachetest",
            kd_limits_a={25,125},kd_limits_b={10,20},kd_limits_c={0,100},kd_limits_d={-100,100}},b)
        for _,k in ipairs({"A","B","C","D"}) do
            local token=k.."cachetest"
            assert(math.abs(env.TR[token]-TR[token])<1e-8)
        end
        for k=1,4 do assert(env.TR.colcachetest[k]==TR.colcachetest[k]) end
        return #b.draws
    end
    assert(render(25,1)>0 and render(73,1)==0 and loaded==1 and reads==1)
    assert(render(12,0)>0 and render(90,1)>0 and render(45,1)==0)
    assert(render(11,1,99)>0)
    img={}
    assert(render(38,1)>0)
    print("Track image hold: 28 live values, 28 colours, scene isolation and cache miss")
end
local function ycPixel(x,y,fmt)
    if x==nil then return 192,108 end
    x,y=math.floor(x),math.floor(y)
    if fmt=="yc" then return (31*x+251*y+501)%4097,0,0,(25*x+y+790)%4097 end
    return 0x743284,1
end
if wireMap then
    local o,a=make(),make()
    o.track0,o.track1,o.track2=9,6,753
    o.pixeloption=function() end
    o.getpixel,a.getpixel=ycPixel,ycPixel
    local env={obj=o,math=math}
    setfenv(assert(loadstring(wireMap)),env)()
    apply(820,{gv_wire=2,gv_wnx=9,gv_wny=6,gv_wline=753},a)
    local map=B.bus.read_render("wire_height",a,1,0)
    assert(map.line==env.WireT_line)
    for i=0,9 do for j=0,6 do assert(env.WireT_data[i][j]==map[j*10+i+1]) end end
    print("Wire Y: 70 exact samples and 753px stroke")
end
if sampleMesh then
    local hits=0
    for _,clock in ipairs({.4,1,2.375,75.61}) do
        for _,jitter in ipairs({0,-65,133}) do
            for _,ball in ipairs({0,1}) do
                local o,a=make(),make()
                o.track0,o.track1,o.track2,o.track3,o.check0=90,jitter,3,11,ball==1
                o.effect=function() end
                o.time,a.time=clock,clock
                local index=0
                local function response(t,a1,b1,c1,d1,a2,b2,c2,d2,a3,b3,c3,d3)
                    return (1-t)*a1+t*a2+t*(1-t)*a3*a3*.001
                end
                local control={}
                o.interpolation=function(...)
                    control[#control+1]={...}
                    return response(...)
                end
                a.interpolation=function(...)
                    index=index+1
                    local row=control[index]
                    assert(row and #row==13)
                    for j=1,13 do assert(row[j]==select(j,...),"interpolation input") end
                    return response(...)
                end
                o.getpixel,a.getpixel=ycPixel,ycPixel
                local env={obj=o,math=math,rand=o.rand,unpack=unpack,tostring=tostring,pairs=pairs,
                    col=0xf9c145,li={},l_=100,ib=50,sd=0,w_s={100,100},w_t={100,100},div={5,9}}
                setfenv(assert(loadstring(sampleMesh)),env)()
                apply(83,{gc_role=0,gc_reflect=1,gc_sphere=ball,gc_z=3,gc_rand=jitter,gc_wave=11,
                    gc_divx=9,gc_divy=5,gc_width=90,gc_scene=0},a)
                if jitter~=0 then assert(index==108 and #control==108,"missing interpolation calls") end
                local mesh=B.bus.read_render("reflect_mesh",a,1,0)
                for i=0,8 do for j=0,5 do
                    for k=1,3 do assert(math.abs(mesh[1+i*6+j][k]-env.REFLECTION.T[i][j][k])<1e-8,"Y displacement") end
                    hits=hits+1
                end end
            end
        end
    end
    assert(hits==1296)
    -- #83: Verify exact AviUtl1 BT.601 fixed-point rgb2yc fallback and 4-point Catmull-Rom fallback.
    do
        local ffi=require("ffi")
        local rgba=ffi.new("uint8_t[?]",16*16*4)
        for y=0,15 do for x=0,15 do
            local k=(y*16+x)*4
            rgba[k],rgba[k+1],rgba[k+2],rgba[k+3]=(x*17)%256,(y*13+40)%256,((x+y)*9)%256,255
        end end
        local a=make()
        a.w,a.h=16,16
        a.time=1.375
        a.getpixel=function(x) if not x then return 16,16 end return 0xffffff,1 end
        a.interpolation=nil
        a.getpixeldata=function() return rgba,16,16 end
        apply(83,{gc_role=0,gc_reflect=1,gc_sphere=0,gc_z=3,gc_rand=50,gc_wave=0,
            gc_divx=4,gc_divy=3,gc_width=90,gc_scene=0},a)
        local mesh=B.bus.read_render("reflect_mesh",a,1,0)
        assert(mesh and #mesh==16)
        -- Check exact BT.601 fixed-point Y + Catmull-Rom (a,a,b,c) on node (0,0).
        local r0,g0,b0=rgba[0],rgba[1],rgba[2]
        local y12=math.floor((4918*r0+354)/1024)+math.floor((9655*g0+585)/1024)+math.floor((1875*b0+523)/1024)
        local function cr_drift(interval,seed,k)
            local t=a.time*100/interval
            local left=math.floor(t)
            local f=t-left
            local va=a.rand(-100000,100000,seed,left+k)*.001
            local vb=a.rand(-100000,100000,seed,left+1+k)*.001
            local vc=a.rand(-100000,100000,seed,left+2+k)*.001
            local f2=f*f
            return .5*(2*va+(vb-va)*f+(-3*va+4*vb-vc)*f2+(2*va-3*vb+vc)*f2*f)
        end
        local exp_z=(y12/4096)*30 + .5*(cr_drift(100,0,0)+cr_drift(300,0,0))
        assert(math.abs(mesh[1][3]-exp_z)<1e-8,"#83 fallback BT.601+Catmull-Rom: "..mesh[1][3].." vs "..exp_z)
    end
    print("Reflection Y and alpha: "..hits.." displaced points")
end
local scount,wcount,wireCorners=0,0,0
apply(277,{kd_mode=4,pg_role=0})
for prop,vertices in ipairs({48,4,24,24}) do
    local q=apply(277,{kd_mode=4,pg_role=1,pg_child_layout=2,pg_dynamic=1,pg_prop=prop,pg_hue=1,pg_cl_cnt=23})
    assert(#q.polys==1 and #q.polys[1]==23*vertices)
end
for shape=0,2 do
    for spatial=0,1 do
        for _,seed in ipairs({0,-5,7}) do
            local q=apply(277,{kd_mode=4,pg_role=1,pg_child_layout=2,pg_dynamic=1,pg_shape=shape,pg_speed=90,
                pg_space=spatial,pg_spin=180,pg_angle=1,pg_cl_cnt=50,pg_cl_rad=400,pg_cl_seed=seed,pg_bill=1})
            assert(#q.draws==50 and q.opts.billboard==3)
            if scatter then
                local v=make()
                v.track0,v.track1,v.track2,v.track3,v.check0=1,50,800,90,spatial==1
                v.getvalue=function() return 0 end
                v.effect=function() end
                v.copybuffer=function() end
                local env={obj=v,math=math,require=function() end,rikky_addcheckbox=function() end,
                    rikky_tpye=type,r_P_C_ROTATION=function(x,y,z) return x,y,z end,
                    r_parent_info={{x=0,y=0,z=0,rx=0,ry=0,rz=0,alpha=1,zoom=1}},
                    rot=180,pla=shape,seed=seed,ang=1,bb=1,ace=0}
                setfenv(assert(loadstring(scatter)),env)()
                assert(#v.draws==#q.draws)
                for i,d in ipairs(v.draws) do
                    for j=1,8 do
                        assert(math.abs(q.draws[i][j]-d[j])<1e-8, "scatter "..i.."/"..j)
                    end
                    scount=scount+1
                end
            end
        end
    end
end
for _,flip in ipairs({0,1}) do
    local wire=apply(820,{gv_wire=1,gv_wnx=4,gv_wny=3,gv_wflip=flip,gv_wbase=50,gv_wz=80})
    assert(#wire.polys[1]==48)
    assert(math.abs(wire.polys[1][1][3-flip]+40)<1e-8)
    local sender=apply(820,{gv_wire=2,gv_wnx=3,gv_wny=7})
    assert(#sender.polys==0 and #apply(820,{gv_wire=3}).polys[1]==84)
    local dots=apply(820,{gv_wire=1,gv_wstamp=1,gv_wgap=2,gv_wnx=4,gv_wny=3,gv_wflip=flip,gv_ww=80,gv_wh=30})
    assert(#dots.draws==224 and dots.opts.billboard==3)
    if wireSource then
        local v=make()
        v.track0,v.track1,v.track2,v.track3,v.check0=80,30,150,0,flip==1
        v.pixeloption=function() end
        v.getpixel=function(x,y) if not x then return 192,108 end return 4096 end
        setfenv(assert(loadstring(wireSource)),{obj=v,math=math,PC=1,Pst=2,adi=1,fig="円",
            cc={4,3,2},ant=1,color=0xffffff})()
        local function match(old,new)
            assert(#old==#new)
            for i,p in ipairs(old) do
                for j=1,3 do assert(math.abs(p[j]-new[i][j])<1e-8,"wire point order") end
            end
        end
        match(v.draws,dots.draws)
        wcount=wcount+#dots.draws
        if wireMap then
            -- Execute both original sections in one environment. Black and
            -- white are exact in YC48, so isolate geometry from YC rounding.
            for _,height in ipairs({-180,120}) do
                for stamp=0,1 do
                    local sender,receiver=make(),make()
                    local a,b=make(),make()
                    local function sample(x,y,fmt)
                        if not x then return 192,108 end
                        local white=(math.floor(x)+math.floor(y))%3==1
                        if fmt=="yc" then return white and 4096 or 0 end
                        return white and 0xffffff or 0,1
                    end
                    sender.getpixel,a.getpixel=sample,sample
                    a.pixeloption=function() end
                    a.track0,a.track1,a.track2=7,5,3
                    b.ox,b.oy,b.oz=-17.5,30,50.25
                    receiver.ox,receiver.oy,receiver.oz=b.ox,b.oy,b.oz
                    b.track0,b.track1,b.track2,b.track3,b.check0=145,63,height,37,flip==1
                    local env={obj=a,math=math,PC=stamp,Pst=4,adi=1,fig="円",BR=0,ant=1,color=0xffffff}
                    local corners={}
                    b.drawpoly=function(...)
                        local q={...}
                        assert(#q==12)
                        for i=1,12,3 do corners[#corners+1]={q[i],q[i+1],q[i+2]} end
                    end
                    setfenv(assert(loadstring(wireMap)),env)()
                    env.obj=b
                    setfenv(assert(loadstring(wireSource)),env)()
                    apply(820,{gv_wire=2,gv_wnx=7,gv_wny=5,gv_lw=3},sender)
                    apply(820,{gv_wire=3,gv_wstamp=stamp,gv_wgap=4,gv_wflip=flip,
                        gv_ww=145,gv_wh=63,gv_wz=height,gv_wbase=37},receiver)
                    if stamp==1 then
                        match(b.draws,receiver.draws)
                        wcount=wcount+#b.draws
                    else
                        match(corners,receiver.polys[1])
                        wireCorners=wireCorners+#corners
                    end
                end
            end
        end
    end
end
local p=apply(11,{gv_style=2,gv_fog=0,gv_depth=1,gv_focus=4000,gv_dalpha=1})
assert(p.polys[1][1][7]==0)
local fcount,rcount=0,0
for outer=0,1 do
    for _,strength in ipairs({-140,70,100,190}) do
        for _,offset in ipairs({50,160}) do
            for _,scale in ipairs({-50,90}) do
                local q=make()
                q.ox,q.oy,q.oz=offset,22,-14
                apply(114,{gv_field_count=1,gv_object=1,gv_push_rad=110,gv_push_str=strength,gv_outer=outer,
                    gv_field_zoom=scale,gv_field_alpha=65,gv_field_tint=35},q)
                if field then
                    local v=make()
                    v.ox,v.oy,v.oz=offset,22,-14
                    v.track0,v.track1,v.track2,v.track3,v.check0=110,strength,35,65,outer==1
                    v.getvalue=function() return 100 end
                    v.effect=function() end
                    v.setanchor=function() end
                    local env={obj=v,math=math,unpack=unpack,string=string,tostring=tostring,col=0xff0000,
                        layer={},anknum=1,pos={0,0,0},lk=0,ret=0,zm=scale}
                    setfenv(assert(loadstring(field)),env)()
                    for _,key in ipairs({"ox","oy","oz","alpha","zoom"}) do
                        assert(math.abs(v[key]-q[key])<1e-8,"field "..key)
                    end
                    fcount=fcount+1
                end
            end
        end
    end
end
for ball=0,1 do
    for _,wave in ipairs({0,11}) do
        local sender=apply(83,{gc_role=0,gc_reflect=1,gc_sphere=ball,gc_z=3,gc_rand=0,gc_wave=wave,
            gc_divx=9,gc_divy=5,gc_width=90,gc_scene=0})
        local mesh=B.bus.read_render("reflect_mesh",sender,1,0)
        assert(mesh and #mesh==54 and #sender.polys==0)
        local receiver=apply(83,{gc_role=2,gc_reflect=1})
        assert(#receiver.polys==1)
        if sampleMesh and drawMesh then
            local v=make()
            v.track0,v.track1,v.track2,v.track3,v.check0=90,0,3,wave,ball==1
            v.effect=function() end
            v.interpolation=function() return 0 end
            v.getpixel=function(x,y,mode)
                if not x then return 192,108 end
                if mode=="yc" then return 4096,0,0,4096 end
                return 0xffffff
            end
            local env={obj=v,math=math,rand=v.rand,unpack=unpack,tostring=tostring,pairs=pairs,
                col=0xf9c145,li={},l_=100,ib=50,sd=0,w_s={100,100},w_t={100,100},div={5,9}}
            setfenv(assert(loadstring(sampleMesh)),env)()
            for i=0,8 do
                for j=0,5 do
                    for k=1,3 do
                        assert(math.abs(mesh[1+i*6+j][k]-env.REFLECTION.T[i][j][k])<1e-8)
                    end
                    rcount=rcount+1
                end
            end
            local index=0
            env.REFLECTION.Dpoly=function(a,b,c)
                local x,y,z=b[1]-a[1],b[2]-a[2],b[3]-a[3]
                local u,v,w=c[1]-a[1],c[2]-a[2],c[3]-a[3]
                if (x*v-y*u)^2+(z*u-x*w)^2+(y*w-z*v)^2<1e-20 then return end
                for _,p in ipairs({a,b,c}) do
                    index=index+1
                    for k=1,3 do assert(math.abs(receiver.polys[1][index][k]-p[k])<1e-8) end
                end
            end
            v.getoption=function() return "" end
            v.track0,v.track1,v.track2,v.track3,v.check0=0,1,0,0,false
            setfenv(assert(loadstring(drawMesh)),env)()
            assert(index==#receiver.polys[1])
        end
    end
end
_AUL2_BUS.lights3d={slots={{kind=1,dx=0,dy=0,dz=1,r=1,g=0,b=0}}}
for mode=0,3 do
    local m=make()
    m.getpixel=function(x,y,fmt)
        if not x then return 192,108 end
        return 0,0,0,.55
    end
    apply(83,{gc_role=1,gc_reflect=1,gc_multi=1,gc_rand=0,gc_blend=mode,gc_use_alpha=1},m)
    local p=m.polys[1][1]
    assert(p[4]>.4 and p[5]==0 and p[6]==0 and p[7]==.55)
end
for i=1,6 do
    local arc=apply(78,{ll_src=3,ll_topo=4,ll_ring=i,ll_point=10,ll_keep=0})
    assert(#arc.polys>=1 and #arc.draws==4)
    local dots=apply(78,{ll_src=3,ll_topo=4,ll_ring=i,ll_point=10,ll_keep=0,ll_stamp=1})
    assert(#dots.polys==0 and #dots.draws>4)
end
-- Consume V1 draws lazily, matching every generated point without two
-- frame-sized tables in the test process.
do
    local function paired(original,current,execute,fields)
        local count=0
        original.draw=coroutine.yield
        local nextdraw=coroutine.wrap(execute)
        current.draw=function(...)
            local a,b={nextdraw()},{...}
            count=count+1
            for i=1,fields do
                assert(a[i] and b[i] and math.abs(a[i]-b[i])<1e-8,
                  string.format("sample %d[%d] %s vs %s",count,i,tostring(a[i]),tostring(b[i])))
            end
        end
        return function() assert(nextdraw()==nil,"lost source draw"); return count end
    end
    if ringSource then
        local script=assert(loadstring(ringSource))
        local total=0
        for mode=1,6 do
            for _,prog in ipairs({0,66.5,200}) do
                local old,new=make(),make()
                new.getoption=function(k) if k=="billboard" then return 2 end end
                local coords={{23,32,3},{48,-27,1},{80,11,20},{-29,-23,4}}
                local large=mode==1 and prog==200
                if large then coords={{-7998,0,0},{7998,0,0}} end
                local den=large and 500 or 150
                local pts={}
                for _,xyz in ipairs(coords) do for _,v in ipairs(xyz) do pts[#pts+1]=v end end
                old.track0,old.track1,old.track2,old.track3,old.check0=prog,mode,10,32,false
                local env=setmetatable({obj=old,GVA={pointsnest=coords},I_POS={},POS="points",
                    line_col=0xffffff,line_thinness=200,point_col=0xffffff,point_thinness=200,den=den,Draw=0},{__index=_G})
                local count=paired(old,new,function() setfenv(script,env)() end,4)
                apply(78,{ll_src=3,ll_pts=pts,ll_topo=4,ll_ring=mode,ll_prog=prog,ll_stamp=1,ll_fixed=1,
                          ll_density=den,ll_wid=3,ll_point=32,ll_keep=0},new)
                local n=count()
                assert(new.opts.billboard==2)
                if large then assert(n>65536) end
                total=total+n
            end
        end
        print("Ring positions, scales and endpoint order: "..total)
    end
    if wireSource then
        local old,new=make(),make()
        old.track0,old.track1,old.track2,old.track3,old.check0=1200,1000,150,0,false
        old.getpixel=function(x) if not x then return 192,108 end return 4096 end
        old.pixeloption=function() end
        local env={obj=old,math=math,PC=1,Pst=1,adi=1,fig="円",cc={32,32,2},ant=1,color=0xffffff}
        local count=paired(old,new,function() setfenv(assert(loadstring(wireSource)),env)() end,3)
        apply(820,{gv_wire=1,gv_wstamp=1,gv_wfixed=1,gv_wgap=1,gv_wnx=32,gv_wny=32,gv_ww=1200,gv_wh=1000},new)
        local n=count()
        assert(n>65536)
        print("Wire exact spacing: "..n)
    end
    if tileSource then
        local old,new=make(),make()
        old.track0,old.track1,old.track2,old.track3=5,100,25,1
        old.effect=function() end
        local size=1850
        local function pixel(x,y,fmt)
            if not x then return size,size end
            local a=x>=0 and x<size and y>=0 and y<size and math.floor(x/5)%2 or 0
            if fmt=="yc" then return 0,0,0,a end
            return math.floor(x)*256+math.floor(y),a
        end
        local original,restores=true,0
        old.getpixel=pixel
        new.getpixel=function(...) assert(original);return pixel(...) end
        new.load=function(kind) if kind=="figure" then original=false end end
        new.copybuffer=function(dst,src)
            if dst=="object" and src~="tempbuffer" then
                restores=restores+1
                original=true
            end
        end
        local env=setmetatable({obj=old,fig="円",col=-1,han=0,kogo=0,ttsm=1,yksm=1,ss=100,yoko6=0},{__index=_G})
        local count=paired(old,new,function() setfenv(assert(loadstring(tileSource)),env)() end,8)
        apply(621,{p3_preset=0,p3_mode=4,p3_tiling=1,p3_stagger=0,p3_src=1,p3_fixed=1,p3_tile=5,p3_turn=25},new)
        local n=count()
        assert(n==68450 and restores==8)
        print("Tiling exact spacing: "..n.." in "..(restores+1).." chunks")
    end
end
if multiParent then
    local step=assert(loadstring(multiParent))
    local hits=0
    for _,hide in ipairs({0,1}) do
        local slots,indices,pairs1={2,99,11,100},{3,501,7,3},{{3,2},{501,99},{7,11},{3,100}}
        for _,index in ipairs({1,3,4,7,501}) do
            local old,o=make(),make()
            local state=setmetatable({},{__index=function(t,k) t[k]={}; return t[k] end})
            old.track0,old.track1,old.track2=1,1,hide
            for _,v in ipairs({old,o}) do
                v.num,v.index=505,index-1
                v.x,v.y,v.z=120,-240,index
                v.ox,v.oy,v.oz=7,-5,1.5
                v.rx,v.ry,v.rz=15,20,-60
                v.zoom,v.alpha=.64,.75
            end
            old.getvalue=function(k) if k=="zoom" then return 100 end if k=="alpha" then return 1 end return old[k] end
            local env={obj=old,math=math,require=function() end,rikky_tpye=type,
                       r_parent_info=state,chk=0,num=slots,index=indices}
            setfenv(step,env)()
            _AUL2_BUS.groups={}
            apply(277,{kd_mode=4,pg_role=0,pg_obj_idx=0,pg_slot=1,pg_hide_parent=hide,pg_parents=pairs1},o)
            assert(old.alpha==o.alpha)
            for id,a in pairs(state) do
                local b=assert(_AUL2_BUS.groups[B.bus.render_key(o,id)]).latest
                for _,k in ipairs({"x","y","z","rx","ry","rz","zoom","alpha"}) do
                    assert(math.abs(a[k]-b[k]-(b["o"..k] or 0))<1e-10,k)
                    hits=hits+1
                end
            end
            if index==4 then assert(next(_AUL2_BUS.groups)==nil) end
        end
    end
    assert(hits==64)
    print("Multi-parent / hidden selection: "..hits.." fields")
end
if ruledGrid then
    local source=assert(loadstring(ruledGrid))
    local m=make()
    local hits=0
    local coords={X={-90,-44,-10,90},Y={-60,-21,60},CX=5,CY=-7}
    for rev=0,1 do for ord=0,3 do
        local t={rows=2,cols=3}
        for j=1,2 do
            t[j]={}
            for i=1,3 do
                local x,y=coords.X,coords.Y
                t[j][i]={cx=(x[i]+x[i+1])*.5+5,cy=(y[j]+y[j+1])*.5-7,w=x[i+1]-x[i],h=y[j+1]-y[j]}
            end
        end
        _AUL2_BUS.table_cells={[B.bus.render_key(m,1)]=B.bus.stamp_render(t,m)}
        local env={math=math,RuledlineTcrd=coords,AutoSet=1,Rev=rev,ord=ord}
        for layer,n in ipairs({2,1,1,3,2,3}) do
            for ix=0,n-1 do
                local old,o=make(),make()
                env.obj,env.Lastobj=old,(layer==3 and 1 or 0)
                old.track0,old.track1,old.track2,old.check0=1,0,layer==2 and 0 or 127,true
                setfenv(source,env)()
                local p=old.draws[1]
                o.index,o.num,o.layer=ix,n,layer+1
                apply(851,{layout=8,bf_seq=rev+1,bf_chain=env.Lastobj+1,bf_pad=0,bf_fit=3,
                           bf_scale=old.track2,bf_mirrorx=ord%2,bf_mirrory=math.floor(ord/2)},o)
                assert(math.abs(o.ox-p[1])+math.abs(o.oy-p[2])+math.abs(o.zoom-p[4])<1e-8)
                hits=hits+1
            end
        end
    end end
    print("Ruled grid auto order, reset, scale: "..hits.." objects")
end
local m=make()
_AUL2_BUS.table_cells={[B.bus.render_key(m,1)]=B.bus.stamp_render({
    rows=2,cols=2,{{cx=0,cy=0,w=40,h=50}},{{},{cx=40,cy=50,w=40,h=50}}},m)}
apply(851,{layout=8,bf_lastrow=2,bf_lastcol=2,bf_fit=3,bf_pad=0},m)
assert(m.ox==20 and m.oy==25 and math.abs(m.zoom-80/192)<1e-8)
local grid=B.bus.read_render("table_cells",m,1,0)
grid[1][2]={cx=40,cy=0,w=40,h=50}
for _,layer in ipairs({3,4,3}) do
    local cell=make()
    cell.layer=layer
    apply(851,{layout=8,bf_seq=1},cell)
    assert(cell.ox==(layer-3)*40)
end
for _,hex in ipairs({0,1}) do
    assert(#apply(621,{p3_preset=0,p3_mode=4,p3_tiling=1,p3_hex=hex,p3_tile=16}).draws>0)
end
local base=apply(1014,{pl_mode=3,pl_layers=1,pl_glow=0})
local stack=apply(1014,{pl_mode=3,pl_layers=3,pl_az=20,pl_dz=10,pl_glow=0})
assert(#stack.polys[1]==3*#base.polys[1])
for _,pat in ipairs({0,1}) do
    for _,inside in ipairs({0,1}) do
        local q=apply(1024,{px_mode=0,px_classic=1,px_pat=pat,px_inside=inside,px_div=20,px_align=4,px_power=.5})
        assert(#q.draws>1)
    end
end
local rain=apply(1030,{fx_kind=4,wx_ground=1,wx_count=50,wx_size=30,wx_dropblur=5})
assert(#rain.draws>=1 and #rain.polys==1)
local bursts={0,0}
local sequences=0
if sequenceInit and sequenceDraw then
    local setup,source=assert(loadstring(sequenceInit)),assert(loadstring(sequenceDraw))
    local hits=0
    for _,pair in ipairs({{1,2000},{1,100},{4,50},{500,400},{500,1},{10000,1}}) do
        local env={obj={track0=10,track1=pair[1],track2=pair[2],track3=0}}
        setfenv(setup,env)()
        local before=hits
        B.register_particle("source",39,function(t,t0,life)
            if life==env.v then hits=hits+1 end
        end)
        local o=make()
        o.time,o.frame,o.totaltime=env.v*.5,math.floor(15*env.v),env.v*2
        apply(580,{p_defer=2,p_pattern=1,p_stagger=0,p_count=1,p_speed=pair[2],p_life=3,p_distance=pair[1],
              p_prewarm=0,join_at=0,po_stack="source 39; positional 1"},o)
        B.register_particle("source",39,nil)
        assert(hits>before,"distance lifetime "..env.v)
    end
    print("Distance-based particle lifetimes: "..hits)
    for _,width in ipairs({1,4,8}) do
        for _,time in ipairs({.375,1.875,.875,1.875}) do
            local v,o=make(),make()
            local path="images/shot_"..string.rep("0",width)..".png"
            local env={obj=v,math=math,string=string,dir_ran=30,av=100,sv=0,v_ran=0,s_ran=0,
                rz_ran=0,x_ran=0,y_ran=0,z_ran=0,rv_ran=0,rxy_ran=0,zi_ran=0,file=path}
            local want,got,cache,ids={},{},{},{}
            v.time,o.time=time,time
            v.frame,o.frame=math.floor(time*30),math.floor(time*30)
            v.track0,v.track1,v.track2,v.track3=10,500,400,0
            setfenv(setup,env)()
            v.track0,v.track1=37,width
            local current,seq,nwant=nil,0,0
            v.effect=function() end
            v.load=function(_,name) current=name end
            v.draw=function(_,_,_,_,alpha)
                if alpha>0 then want[seq]=current nwant=nwant+1 end
                seq=seq+1
            end
            setfenv(source,env)()
            local rand=o.rand
            o.rand=function(lo,hi,seed,id)
                if lo==1 and hi==37 and seed==0 then ids[#ids+1]=id end
                return rand(lo,hi,seed,id)
            end
            o.load=function(kind,name)
                if kind=="image" then cache.object=name end
                return true
            end
            o.copybuffer=function(dst,src) cache[dst]=cache[src] end
            o.drawpoly=function(t,k)
                for i=1,#t,k do got[#got+1]=assert(cache.object,"particle sprite") end
            end
            apply(580,{p_defer=2,p_pattern=0,p_count=10,p_speed=400,p_life=3,p_distance=500,
                p_prewarm=0,join_at=0,join_pm=1,pm_type=6,pm_text="37 "..width,pm_vid=path,
                p_seed=0},o)
            assert(#got==nwant and #got==#ids and #got>0,"sequence count "..#got.." / "..nwant)
            -- V2 sorts by depth. Match each emitted quad to its original
            -- birth index, rejecting duplicate or missing live particles.
            for i,id in ipairs(ids) do
                assert(want[id]==got[i],"sprite "..id.." "..tostring(want[id]).." / "..got[i])
                want[id]=nil
                sequences=sequences+1
            end
        end
    end
end
if directionalSource and radialSource then
    local original={assert(loadstring(directionalSource)),assert(loadstring(radialSource))}
    local function source(anchor)
        local o=make()
        -- Text metrics can differ from the current cropped object buffer.
        o.w,o.h=77,41
        local props={zoom=65+4*anchor,aspect=anchor%2==0 and -.15 or .28,rx=13,ry=-31,rz=82}
        o.getvalue=function(k) return props[k] end
        o.getpixel=function(x,y)
            if not x then return 100,65 end
            return math.floor(x)*256+math.floor(y),.2+((math.floor(x)+math.floor(y))%5)*.2
        end
        o.load=function(kind,fig,color,size)
            if kind=="figure" then o.tint,o.size=color,size end
        end
        o.effect,o.setanchor=function() end,function() end
        o.draw=function(...)
            local p={...}
            p[9],p[10]=o.tint,o.size
            o.draws[#o.draws+1]=p
        end
        return o
    end
    for anchor=0,17 do
        for mode=1,7 do
            local radial=mode>5
            local kind=radial and 2 or 1
            local reverse=mode%2==0 and not radial or mode==7
            local power=anchor%3
            local a,b=source(anchor),source(anchor)
            local setup={obj=a,N_dia=10,fig="円",size_dia=115,bokasi_Z_dia=0,dzoom_dia=4,
                bokasi_dia=18,JISU_dia=power,KX_dia=1.3,KY_dia=-.2,KZ_dia=.8,
                checkI=mode==5 and 1 or 0,K5_dia=1.3,pos={7,-11}}
            a.track0,a.track1=anchor,33
            a.track2,a.track3=radial and mode-6 or math.min(4,mode),radial and 58 or 53
            setfenv(original[kind],setmetatable(setup,{__index=_G}))()
            apply(1024,{px_mode=0,px_classic=1,px_pat=kind-1,px_inside=reverse and 1 or 0,
                px_align=anchor,px_div=10,px_spread=33,px_power=power,px_grow=4,px_size=115,
                px_vx=1.3,px_vy=-.2,px_vz=.8,px_cx=7,px_cy=-11,px_softpix=18,px_soft=18,
                px_diam=58,px_edge=53,px_vertical=mode>=3 and 1 or 0,px_flat=setup.checkI,px_rate=1.3},b)
            assert(#a.draws==#b.draws and #a.draws>1,"burst count")
            for i=2,#a.draws do
                for k=1,10 do
                    local x,y=a.draws[i][k],b.draws[i][k]
                    if not y or not (math.abs(x-y)<1e-8) then
                        error(string.format("burst anchor %d mode %d draw %d field %d: %s != %s",anchor,mode,i,k,x,tostring(y)))
                    end
                end
                bursts[kind]=bursts[kind]+1
            end
        end
    end
    -- Exceed both the candidate and active limits. Compare each particle to
    -- the suspended original before accepting the next source-buffer swap.
    local a,b=source(4),source(4)
    local hits,swaps,readable=0,0,true
    for _,o in ipairs({a,b}) do
        local get=o.getpixel
        o.w,o.h=256,520
        o.getpixel=function(x,y)
            if not x then return o.w,o.h end
            assert(o==a or readable,"sampled the previous particle instead of the source")
            return get(x,y)
        end
    end
    a.track0,a.track1,a.track2,a.track3=4,33,1,700
    local setup={obj=a,N_dia=256,fig="円",size_dia=115,bokasi_Z_dia=0,dzoom_dia=4,
        bokasi_dia=18,JISU_dia=2,KX_dia=1.3,KY_dia=-.2,KZ_dia=.8,pos={7,-11}}
    local ref=coroutine.create(setfenv(original[2],setmetatable(setup,{__index=_G})))
    a.draw=function(...) coroutine.yield({...}) end
    local load=b.load
    b.load=function(...) readable=false return load(...) end
    b.copybuffer=function(dst,src)
        if dst=="object" and src:match("^cache:aul2_px_burst_") then
            swaps=swaps+1
            readable=true
        end
        return true
    end
    b.draw=function(...)
        local ok,v=coroutine.resume(ref)
        assert(ok and v,"missing original radial particle")
        if #v>3 then
            for i=1,8 do assert(math.abs(v[i]-select(i,...))<1e-8,"dense radial position") end
            assert(a.tint==b.tint and math.abs(a.size-b.size)<1e-8,"radial colour or size")
            hits=hits+1
        end
    end
    apply(1024,{px_mode=0,px_classic=1,px_pat=1,px_inside=1,px_fixed=1,
                px_align=4,px_div=256,px_spread=33,px_power=2,px_grow=4,px_size=115,
                px_vx=1.3,px_vy=-.2,px_vz=.8,px_cx=7,px_cy=-11,px_softpix=18,px_diam=700},b)
    assert(hits==256*520 and swaps==16 and coroutine.resume(ref) and coroutine.status(ref)=="dead")
    -- #1025: With getpixeldata snapshot, px_fixed=1 keeps full 133,120 particles even if copybuffer fails.
    do
        local ffi=require("ffi")
        local snap_buf=ffi.new("uint8_t[?]",256*520*4)
        for y=0,519 do for x=0,255 do
            local k=(y*256+x)*4
            snap_buf[k],snap_buf[k+1],snap_buf[k+2],snap_buf[k+3]=0x33,0x66,0x99,255
        end end
        local o=source(4)
        o.w,o.h=256,520
        o.getpixel=function() return 256,520 end
        o.getpixeldata=function() return snap_buf,256,520 end
        o.copybuffer=function() return false end
        local snap_draws=0
        o.draw=function(...) if select("#",...)==8 then snap_draws=snap_draws+1 end end
        apply(1024,{px_mode=0,px_classic=1,px_pat=1,px_inside=1,px_fixed=1,
            px_align=4,px_div=256,px_spread=33,px_power=2,px_grow=4,px_size=115,
            px_vx=1.3,px_vy=-.2,px_vz=.8,px_cx=7,px_cy=-11,px_softpix=18,px_diam=700},o)
        assert(snap_draws==256*520,"#1025 snapshot exact spacing without cache: "..snap_draws)
    end
    print("Radial exact spacing: "..hits.." particles, "..swaps.." source restores")

end
-- At full HD, 256 columns exceed the full-grid budget but the active
-- half-plane and inner circle still fit at their original resolution.
-- #1025: Also test 512 columns (>131,072 total cells!) with a small inner circle.
for pat=0,1 do
    local o=make()
    o.w,o.h=1920,1080
    local draws=0
    o.draw=function(...) if select("#",...)==8 then draws=draws+1 end end
    apply(1024,{px_mode=0,px_classic=1,px_pat=pat,px_inside=pat,px_div=256,px_diam=480},o)
    local expected=0
    for x=1,256 do
        for y=1,144 do
            if pat==0 and x>128 or pat==1 and (x-128.5)^2+(y-72.5)^2<32^2 then expected=expected+1 end
        end
    end
    assert(draws==expected,"dense active region")
end
do
    local o=make()
    o.w,o.h=256,600
    local draws=0
    o.draw=function(...) if select("#",...)==8 then draws=draws+1 end end
    apply(1024,{px_mode=0,px_classic=1,px_pat=1,px_inside=1,px_fixed=0,px_div=256,px_diam=100},o)
    local expected=0
    for x=1,256 do
        for y=1,600 do
            if (x-128.5)^2+(y-300.5)^2<50^2 then expected=expected+1 end
        end
    end
    assert(draws==expected,"#1025 portrait >131072 small active circle: "..draws.." vs "..expected)
end
local tileCount=0
if tileSource then
    local source=assert(loadstring(tileSource))
    local function tileObject()
        local o=make()
        local invert=false
        o.effect=function(_,_,neg) invert=neg==1 end
        o.getpixel=function(x,y,fmt)
            if x==nil then return 141,93 end
            if x<0 or x>=141 or y<0 or y>=93 then return 0,0,0,0 end
            x,y=math.floor(x),math.floor(y)
            local a=((x+y*3)%5)*.25
            if invert then a=1-a end
            if fmt=="yc" then return 0,0,0,a end
            return x*256+y,a
        end
        o.load=function(kind,fig,color,size,width)
            if kind=="figure" then o.tint,o.size,o.width=color,size,width end
        end
        o.draw=function(...)
            local p={...}
            p[9],p[10],p[11]=o.tint,o.size,o.width
            o.draws[#o.draws+1]=p
        end
        return o
    end
    for i=0,31 do
        local hex,stagger,neg,src= i%2,math.floor(i/2)%2,math.floor(i/4)%2,math.floor(i/8)%2
        local scale=i<16 and 47 or 165
        local a,b=tileObject(),tileObject()
        a.track0,a.track1,a.track2,a.track3=13,120,-62,3
        local env={obj=a,yoko6=hex,kogo=stagger,han=neg,fig="円",col=src==1 and -1 or 0xf89021,
            ss=scale,ttsm=1.1,yksm=1.25}
        setfenv(source,setmetatable(env,{__index=_G}))()
        apply(621,{p3_preset=0,p3_mode=4,p3_tiling=1,p3_hex=hex,p3_stagger=stagger,
            p3_neg=neg,p3_src=src,p3_tcolor=0xf89021,p3_drawscale=scale,p3_pitchx=1.25,
            p3_pitchy=1.1,p3_tile=13,p3_mag=120,p3_turn=-62,p3_outline=3},b)
        assert(#a.draws==#b.draws and #b.draws>0,"tile count "..i)
        for j,p in ipairs(a.draws) do
            for k=1,11 do
                assert(math.abs(p[k]-b.draws[j][k])<1e-8,"tile "..i.."/"..j.."/"..k)
            end
        end
        tileCount=tileCount+#a.draws
    end
end
for mask=0,1 do
    local o=make()
    local drawn=0
    o.getpixel=function(x,y)
        if x==nil then return 1000,1000 end
        return 0xffffff,mask==0 and 1 or math.floor(x/5)%2
    end
    o.draw=function() drawn=drawn+1 end
    apply(621,{p3_preset=0,p3_mode=4,p3_tiling=1,p3_stagger=0,p3_tile=5},o)
    if mask==1 then assert(drawn==20000)
    else assert(drawn>0 and drawn<=32768) end
end
return string.format("%d sphere vertices, %d scattered copies, %d wire stamps, %d wire corners, %d fields, %d reflective vertices, %d GetColor points, %d Pushapart vertices, %d depth comparisons, %d batched vertices in %d calls, %d directional and %d radial particles, %d tile figures, %d sequence sprites. Scene assertions passed.",n,scount,wcount,wireCorners,fcount,rcount,gcSamples,pushSamples,depthSamples,batchVertices,batchCalls,bursts[1],bursts[2],tileCount,sequences)
"""


if __name__ == "__main__":
    vm = LuaJITVM(find_luajit_dll(None))
    try:
        run(vm, _build_mock_host_lua(SCRIPT) + "\nreturn 'ok'", "mock")
        module = literal((SCRIPT / "aul2box.lua").read_text(encoding="utf8"))
        run(vm, f"package.preload.aul2box=assert(loadstring({module}))\nreturn 'ok'", "module")
        review(vm)
    finally:
        vm.close()

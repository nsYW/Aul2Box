"""Check the actual Script2 long-shadow dispatch, projection, pivot and allocation limits."""
from pathlib import Path
import verify_all as v

scripts = Path(__file__).resolve().parents[1] / "Script"
path = scripts / "[Aul2Box_Pack]/@Aul2Box_Mask.anm2"
body = dict(v.split_bundle(path.read_text("utf8"), path.stem))["影とリム光"]
bindings, _ = v._parse_header_bindings(body, 0)
code = "\n".join([
    v._build_mock_host_lua(scripts),
    'package.preload["aul2box"]=assert(loadstring([====[' + (scripts/"aul2box.lua").read_text("utf8") + ']====]))',
    'local draw=assert(loadstring([====[' + body + ']====]))',
    bindings,
    r"""
assert(sh_mode==0 and ls_len==80 and ls_angle==45 and ls_grad==1 and ls_mask==0)
local filter, fail, limit = false, false, 16384
local function render(w,h,angle,len,rot)
    ls_len,ls_angle=len,angle
    local o=__aul2_make_obj(0,60,0,0,false)
    obj=o
    o.w,o.h,o.rz,o.cx,o.cy=w,h,rot or 0,19,-12
    local cw,ch,dst,tile,params=w,h,nil,false,nil
    o.getinfo=function(k)
        if k=="image_max" then return limit,limit end
        if k=="filter" then return filter end
        return false
    end
    o.clearbuffer=function(name,x,y)
        assert(name~="object" and x<=limit and y<=limit)
        if fail then return false end
        if name=="cache:aul2_ls_tiles" then
            assert(x==math.ceil(w/16) and y==math.ceil(h/16))
        else
            assert(name=="cache:aul2_ls_output" and not filter)
            cw,ch=x,y
        end
    end
    o.pixelshader=function(name,target,src,p)
        if name=="ps_shadow_tiles_v2" then
            assert(target=="cache:aul2_ls_tiles" and src=="object" and p[1]==w and p[2]==h)
            tile=true
        else
            assert(name=="ps_shadow_sweep_v2" and #p==24 and src[1]=="object")
            assert(src[2]==(tile and "cache:aul2_ls_tiles" or "object") and p[12]==(tile and 1 or 0))
            dst,params=target,p
        end
        return true
    end
    o.copybuffer=function(target,source) assert(target=="object" and source==dst) end
    draw()
    if params then
        local l,t=params[3],params[4]
        assert(cw*ch-w*h<=16777216 and cw>=w+l and ch>=h+t)
        assert(o.cx==19+l-(cw-w)/2 and o.cy==-12+t-(ch-h)/2, "pivot drift")
        assert(params[7]==math.max(0,math.min(len,16384)))
        assert((cw==w and ch==h)==(dst=="object"))
    end
    return params,cw,ch
end
assert(render(200,100,0,0)==nil)
ls_shadow_only=1
assert(render(200,100,0,0)[10]==1)
ls_shadow_only=0
local p,x,y=render(256,90,90,16384,90)
assert(p[3]==0 and p[4]==0 and x==16384 and y==90 and p[5]==1)
ls_rot_link=0
p,x,y=render(256,90,180,1024,90)
assert(p[3]>=1024 and y==90 and p[5]==-1)
ls_grad,ls_mask,ls_soft,ls_bidir=0,2,100,1
p,x,y=render(3840,2160,45,32000)
assert(p[11]==2 and p[14]==1 and p[15]*p[7]<=96 and p[17]==p[21] and p[18]==p[22])
assert(p[3]*2==x-3840 and p[4]*2==y-2160)
ls_bidir,ls_proj,ls_soft=0,1,0
for angle=-180,180,15 do
    p,x,y=render(80,400,angle,620)
    assert(p[13]==1)
    for i=-10,10 do
        for j=-10,10 do
            local u,v=i*4,j*20
            local dx,dy=u+p[5]*p[20],v+p[6]*p[20]
            local k=620/math.sqrt(dx*dx+dy*dy)
            local xx,yy=p[3]+40+u+dx*k,p[4]+200+v+dy*k
            assert(xx>=0 and yy>=0 and xx<=x and yy<=y,"clipped radial projection")
        end
    end
end
filter=true
p,x,y=render(1280,720,45,512)
assert(x==1280 and y==720 and p[12]==1)
filter,fail=false,true
p,x,y=render(1280,720,45,512)
assert(x==1280 and y==720 and p[12]==0)
fail,limit=false,4096
p,x,y=render(3840,2160,45,16384)
assert(x<=4096 and y<=4096 and p[7]==16384)
return "Long shadow passed. 25 radial directions, length 0-16384, pivot, tile and allocation checks"
"""])
vm = v.LuaJITVM(v.find_luajit_dll(None))
try:
    ok, msg = vm.run(code, "long_shadow")
    if not ok:
        raise RuntimeError(msg)
    print(msg)
finally:
    vm.close()

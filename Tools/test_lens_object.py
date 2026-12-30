"""Check the custom object's imported lens batches, 2D mask transform and safe fallbacks."""
from pathlib import Path
import re

import verify_all as v

def program():
    src = (Path(__file__).resolve().parents[1] / 'Script/[Aul2Box_Pack]/@Aul2Box_GFX.obj2').read_text('utf-8-sig')
    src = src.split('\n@レンズフレア光源\n')[1].split('\n@', 1)[0]
    for kind, name, info in re.findall(r'^--(track|select|color|check)@(\w+):(.+)$', src, re.M):
        value = info.split('=')[1].split(',')[0] if kind == 'select' else info.split(',')[3 if kind == 'track' else 1]
        yield name+'='+value
    yield r"""
local function run(n,mode,layer,signal,camera,edit_cam,light_pos)
    local passes={}
    local G={lens_preset=function(path)
        assert(path=="stack.ofp")
        local payload={n<0 and 0 or 1}
        for i=1,32*n do payload[i+1]=i end
        return payload
    end}
    local M={get_depth_camera=function(sid,of,rid,ref)
        assert(sid==0 and of==3 and rid==77 and ref==0)
        return edit_cam
    end}
    require=function() return {gpu_native=function() return G end,frame_audio_level=function(o,band)
        assert(band==({1,2,5})[signal])
        return .5
    end} end
    global=light_pos and {Aul2Box_flare_1=string.format("0:3:77:0|0,%g,%g,%g,0,1,0,1,1,1,1,60,0,0,0",light_pos[1],light_pos[2],light_pos[3])} or nil
    obj={screen_w=640,screen_h=360,layer=2,time=1,frame=3,frame_s=0,scene_id=0,x=0,y=0,z=0,
        setoption=function() end,
        getinfo=function(k)
            if k=="rendering_id" then return 77 end
            return false
        end,
        module=function(name)
            if name=="Mesh3D" then return M end
            if name=="GfxCore_GPU" then return G end
        end,
        getoption=function(name)
            if name=="camera_param" then return {x=0,y=0,z=-1000,tx=0,ty=0,tz=0,d=1000} end
            if type(camera)=="number" then return camera end
            return camera and 1 or 0
        end,
        getvalue=function(key) return ({['layer1.zoom']=50,['layer1.rz']=90,['layer1.x']=-160,['layer1.y']=-100})[key] end,
        load=function(type,no,fx)
            assert(type=="layer" and fx==true)
            obj.w,obj.h=100,50
            return no==1
        end,
        clearbuffer=function(name,w,h)
            if name=="object" then obj.w=w obj.h=h else assert(w==1 and h==1) end
        end,
        pixelshader=function(name,dst,src,args)
            passes[#passes+1]={name=name,dst=dst,src=src,p=args}
        end}
    lf_file="stack.ofp"
    lf_src=light_pos and 1 or 0
    lf_slot=1
    lf_mask=layer or 1
    lf_occ=mode
    lf_react=signal or 0
    local function render()
"""
    yield src
    yield r"""
    end
    render()
    assert(obj.w==640 and obj.h==360)
    return passes, obj
end
for _,n in ipairs({1,23,24,25,51,256}) do
    local rows=run(n,0)
    assert(#rows==math.ceil(n/24))
    for i,pass in ipairs(rows) do
        local p=pass.p
        local len=math.min(n-24*(i-1),24)
        assert(pass.name=="aul2_lens_stack" and p[12]==len and #p==16+len*32)
        assert(p[13]==(i==1 and 0 or 1) and p[14]==(i==#rows and 1 or 0))
        assert(p[17]==1+(i-1)*768 and p[#p]==math.min(i*768,n*32))
    end
end
assert(#run(0,0)==0)
assert(run(-1,0)[1].name:match('ps_optical_lens_flare'))
assert(#run(1,1,2)==1 and #run(1,2,3)==1)
for m=1,3 do
    local rows=run(1,m)
    assert(#rows==3 and rows[1].name=="aul2_lens_visibility" and rows[3].name=="aul2_lens_dim")
    assert(rows[3].src[2]=="tempbuffer")
    local p=rows[1].p
    assert(p[5]==m)
    if m==3 then assert(rows[1].src=="framebuffer")
    else assert(math.abs(p[1]-.7)<1e-6 and math.abs(p[2]-.5)<1e-6) end
end
assert(#run(1,4)==1)
local depth=run(1,4,nil,nil,true)
assert(#depth==3 and depth[1].p[9]==1000/256 and depth[1].p[10]==2/256 and depth[1].p[11]==0)
local edit_passes, edit_obj=run(1,4,nil,nil,2,{x=1000,y=0,z=0,tx=0,ty=0,tz=0,ux=0,uy=-1,uz=0,rz=0,d=1000,editing=1},{0,0,200})
assert(#edit_passes==3 and math.abs(edit_passes[1].p[1]-(.5+200/640))<1e-6 and math.abs(edit_passes[1].p[9]-1000/256)<1e-6)
assert(math.abs(edit_obj.ox)<1e-6 and math.abs(edit_obj.oy)<1e-6 and math.abs(edit_obj.oz)<1e-6)
for i=1,3 do assert(run(1,0,nil,i)[1].p[7]==lf_gain*1.5) end
local light=run(1,3,nil,4)
assert(#light==5 and light[4].src=='framebuffer' and light[4].p[5]==5 and light[4].p[8]==-1)
return "Lens batches, masks, camera depth, edit-view camera sync, missing inputs, audio, beat and background luma passed"
"""

if __name__ == '__main__':
    vm = v.LuaJITVM(v.find_luajit_dll(None))
    try:
        ok, message = vm.run('\n'.join(program()), 'lens_object')
        if not ok:
            raise RuntimeError(message)
        print(message)
    finally:
        vm.close()

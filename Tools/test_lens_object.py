"""Check the custom object's imported lens batches, 2D mask transform and safe fallbacks."""
from pathlib import Path
import re

import verify_all as v

def program():
    src = (Path(__file__).resolve().parents[1] / 'Script/[Aul2Box_Pack]/@Aul2Box_GFX.obj2').read_text('utf-8-sig')
    src = dict(v.split_bundle(src, '@Aul2Box_GFX'))['レンズフレア光源']
    for kind, name, info in re.findall(r'^--(track|select|color|check)@(\w+):(.+)$', src, re.M):
        value = info.split('=')[1].split(',')[0] if kind == 'select' else info.split(',')[3 if kind == 'track' else 1]
        yield name+'='+value
    yield r"""
local function run(n,mode,layer,signal,camera,edit_cam,light_pos,mesh_light_meta,mesh_src_layer)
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
    end,
    get_scene_light=function(lay,sid,of,rid,ref)
        if not mesh_light_meta then return nil end
        if lay==0 or lay==mesh_light_meta.layer then return mesh_light_meta end
        return nil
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
        getvalue=function(a,b,c)
            if b=="Mesh3D Scene Light" and a==3 then
                return ({["Light Type"]="聚光灯",["Light X"]=120,["Light Y"]=-60,["Light Z"]=0,
                    ["Aim X"]=0,["Aim Y"]=0,["Aim Z"]=-1000,["Light Color"]="#ffd8a0",
                    ["Light Power"]=5,["Half Cone"]=65,["Cone Feather"]=10})[c]
            end
            return ({['layer1.zoom']=50,['layer1.rz']=90,['layer1.x']=-160,['layer1.y']=-100})[a]
        end,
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
    lf_src=mesh_src_layer and 2 or (light_pos and 1 or 0)
    lf_slot=1
    lf_layer=mesh_src_layer or 2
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
assert(run(-1,0)[1].name:match('aul2_optical_flare_pro'))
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
-- Mesh3D Scene Light live query (including auto layer=0) and localized obj.getvalue fallback
local ml_live=run(1,0,nil,nil,true,nil,nil,{kind=2,x=120,y=-60,z=0,tx=0,ty=0,tz=0,r=1,g=.9,b=.8,power=3,outer=35,feather=10,area=0,layer=3},0)
assert(#ml_live==1 and math.abs(ml_live[1].p[3]-120)<1e-4 and math.abs(ml_live[1].p[4]-(-60))<1e-4, "Auto layer=0 must resolve live Mesh3D Scene Light")
local ml_loc=run(1,0,nil,nil,true,nil,nil,nil,3)
assert(#ml_loc==1 and math.abs(ml_loc[1].p[3]-120)<1e-4 and math.abs(ml_loc[1].p[4]-(-60))<1e-4, "Localized Chinese Light Type & #hex Light Color must resolve Mesh3D Scene Light")
return "Lens batches, masks, camera depth, edit-view camera sync, Mesh3D scene light discovery, missing inputs, audio, beat and background luma passed"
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

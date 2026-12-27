from pathlib import Path
import verify_all as v
def check(result):
    assert result[0], result[1]
    print(result[1])

s=Path("Script/[Aul2Box_Pack]/@Aul2Box_LayerBus.anm2")
body=next(body for k,body in v.split_bundle(s.read_text(encoding='utf8'),s.stem) if '--select@bf_op' in body)
vm=v.LuaJITVM(v.find_luajit_dll(None))
check(vm.run(v._build_mock_host_lua(Path("Script").resolve())+"""
local o=__aul2_make_obj(15,60,.5,2,false)
local w,h=o.getpixel()
assert(w == 64 and h == 64 and o.getinfo("reference_frame") == false)
return ("mock dimensions=%d,%d ref=%s"):format(w,h,type(o.getinfo("reference_frame")))
"""))
lib=Path("Script/aul2box.lua").read_text("utf8")
check(vm.run("package.preload.aul2box=assert(loadstring([====["+lib+"]====]))"+"""
local run=assert(loadstring([====[
"""+body+"""
]====]))
local nc=0
local function exec(frame,start,mode)
 obj=__aul2_make_obj(frame,120,frame/30,4,false)
 obj.frame_s=start
 obj.originframe=start+frame
 obj.getinfo=function(k) return false end
 obj.getpixel=function() return 64,64 end
 obj.copybuffer=function(dest,src) if dest=="object" then nc=nc+1 end return true end
 bf_slot=1
 bf_op=mode
 bf_hist=3
 run()
end
exec(40,0,0)
exec(10,30,1)
local meta = _G._AUL2_BUS.buffers[1]
assert(meta.matches(meta, obj))
obj.scene_id=5
assert(not meta.matches(meta, obj))
obj.scene_id=0
obj.getinfo=function(k) return k=="reference_frame" end
assert(not meta.matches(meta, obj))
obj.getinfo=function(k) if k=="rendering_id" then return 123 end end
assert(not meta.matches(meta, obj))
local off=nc
exec(40,0,1)
for k=0,9 do exec(k,0,4) end
local r=_G._AUL2_BUS.ring_buffers[1]
local f={}
for i,j in pairs(r.fmap) do f[#f+1]=j end
table.sort(f)
assert(off == 1 and nc-off == 1)
assert(r.min_f == 7 and r.max_f == 9 and r.retained == 3)
r.snaps[1].nbytes = 100663296
r.bytes = 100663296 + 2*64*64*4
exec(9,0,4)
assert(r.bytes <= 100663296 and r.min_f == 8 and r.retained == 2)
return ("offset copies=%d aligned copies=%d min=%d max=%d rows_before_eviction=%s"):format(off,nc-off,r.min_f,r.max_f,table.concat(f,","))
"""))
vm.close()

"""Check built-in effect routing, early rejection and offscreen batching in LuaJIT."""
from pathlib import Path

import verify_all as v

LIB = Path(__file__).resolve().parents[1] / "Script" / "aul2box.lua"
CHECKS = r"""
local B=require("aul2box")
local R=B.render
local status, calls, sends, host, args, packed = 1,0,0,0
local expected,group_depth=9,2
local gfx={
  dispatch_status=function(token) assert(token==44) return status end,
  prepare_builtin=function(...) calls=calls+1 args={...} return 44 end,
  prepare_quads=function(mode,values,w,h,nx,owner,offset,depth,x,y)
    if mode==54 then assert(depth==group_depth and x==34 and y==-8) end
    if mode==35 then assert(offset==5*32) end
    if mode==39 then assert(offset==5*32+256) end
    if mode==29 then assert(nx==2 and owner==872 and offset==-4) end
    assert(mode==expected and w==48 and h==16)
    packed=values
    return 44
  end
}
local o={w=48,h=16,alpha=.45,module=function(name) if name=='GfxCore_GPU' then return gfx end end}
local options={blend="none",drawtarget="tempbuffer",culling=0,billboard=false}
o.getoption=function(k) return options[k] end
o.effect=function(name,...)
  if name=="GfxCore::Dispatch" then
    local k,t,ks,ts=...
    assert(k=="token" and ks=="token_str" and t==44 and ts=="44")
    sends=sends+1
    return
  end
  host=host+1
  return name,...
end
local function accept(kind,a,b,...)
  local before=sends
  assert(R.effect(o,...)==true)
  assert(sends==before+1 and host==0 and calls==sends)
  assert(args[1]==kind and args[2]==a and args[3]==b)
end
o.cx,o.cy=0,3
accept(5,16,0,"ぼかし","範囲",16)
accept(6,21.5,83,"ぼかし","サイズ固定",1,"縦横比",83,"範囲",21.5)
accept(9,22,0,"境界ぼかし","範囲",22)
accept(17,25,45,"方向ブラー","角度",45,"範囲",25)
accept(21,28,0,"放射ブラー","Y",0,"範囲",28,"X",0)
do
  local w,h,cx,cy,dispatch=o.w,o.h,o.cx,o.cy,o.effect
  o.w,o.h,o.cx,o.cy=960,540,3,-2
  o.effect=function(...)
    if (...)=="GfxCore::Dispatch" then o.w,o.h=1600,900 end
    return dispatch(...)
  end
  accept(21,40,31,"放射ブラー","Y",9,"範囲",40,"X",31)
  assert(#args==4 and args[4]==9 and o.cx==24 and o.cy==4)
  o.w,o.h,o.cx,o.cy,o.effect=w,h,cx,cy,dispatch
end
accept(22,100.5,0,"レンズブラー","範囲",100.5)
accept(22,2000,0,"レンズブラー","範囲",2000)
accept(33,200,15.5,"発光","拡散",15.5,"強さ",200)
assert(#args==5 and args[4]==80 and args[5]==0)
accept(33,20,800,"発光","強さ",20,"しきい値",0,"拡散",800,"サイズ固定",1)
assert(#args==5 and args[4]==0 and args[5]==1)
local function fallback(...)
  local before=host
  local actual={R.effect(o,...)}
  assert(host==before+1 and #actual==select("#",...))
  for k=1,#actual do assert(actual[k]==select(k,...)) end
end
local no_dispatch=sends
fallback("領域拡張","上",3,"右",1,"左",1,"下",3)
fallback("領域拡張","右",1,"左",1)
fallback("クリッピング","上",4,"下",4)
fallback("クリッピング","上",4,"下",4,"左",-7.5,"右",-225)
fallback("単色化","色",0x8134ef)
fallback("単色化","色",0x8134ef,"輝度を保持する",0)
fallback("単色化","強さ",35.5,"色",0x8134ef,"輝度を保持する",0)
fallback("単色化","色",0,"強さ",0)
fallback("単色化","色",0xff2200,"強さ",42)
fallback("色調補正","明るさ",75.5)
fallback("色調補正","輝度",35.2,"彩度",35.2)
fallback("斜めクリッピング","角度",90)
fallback("モザイク","サイズ",14)
fallback("色ずれ","ずれ幅",23,"角度",90)
fallback("色ずれ","type",5,"角度",0,"ずれ幅",2)
fallback("ミラー","境目調整",-2)
fallback("極座標変換")
fallback("極座標変換","中心幅",15)
fallback("波紋","幅",40,"速度",10,"高さ",20)
fallback("ラスター","横幅",30,"高さ",12,"周期",.8)
fallback("グラデーション","幅",0,"color2",0,"no_color",1)
fallback("凸エッジ","幅",15,"高さ",.8)
fallback("マスク","サイズ",19,"type",1)
fallback("領域拡張","左",1,"右",3)
fallback("領域拡張","左",1.5,"右",1.5)
fallback("領域拡張","左",1,"右",1,"塗りつぶし",1)
fallback("クリッピング","上",14.6)
fallback("クリッピング","左",3,"右",12,"上",4,"下",3)
fallback("クリッピング","左",-7.5,"上",-3,"右",21,"下",13)
fallback("ラスター","横幅",30,"高さ",12,"周期",.8,"縦ラスター",1)
fallback("ラスター","周期",.8,"横幅",30,"縦ラスター",0,"高さ",12,"ランダム振幅",0)
fallback("ラスター","横幅",768,"高さ",4,"周期",1.37,"ランダム振幅",1)
fallback("ラスター","横幅",1000,"高さ",4,"周期",1,"ランダム振幅",1,"縦ラスター",1)
fallback("ぼかし","範囲",15.99)
fallback("方向ブラー","範囲",15,"角度",25)
fallback("レンズブラー","範囲",10)
fallback("放射ブラー","範囲",10)
fallback("発光","強さ",0,"拡散",30)
do
  local w,h=o.w,o.h
  o.w,o.h=3839,2160
  fallback("ラスター","横幅",768,"高さ",4,"周期",1,"ランダム振幅",1)
  o.w=3840
  fallback("ラスター","横幅",768,"高さ",80,"周期",1,"ランダム振幅",1)
  fallback("ラスター","横幅",768,"高さ",2,"周期",1,"ランダム振幅",1)
  fallback("ラスター","横幅",768,"高さ",4,"周期",1,"ランダム振幅",1,"縦ラスター",1)
  fallback("ラスター","横幅",767.9,"高さ",4,"周期",1,"ランダム振幅",1)
  fallback("ラスター","横幅",768,"高さ",4,"周期",1,"ランダム振幅",2)
  o.w,o.h=w,h
end
fallback("発光","強さ",60,"拡散",30,"しきい値",101)
fallback("単色化","色",0,"強さ",101)
fallback("単色化","色",0,"強さ",1,"強さ",2)
fallback("単色化","色",0,"color",0xff4422)
fallback("単色化","color",0x123456,"unknown",2)
fallback("custom","color",0x123456,"強さ",2)
fallback("発光","強さ",100,"拡散",30,"サイズ固定",2)
fallback("発光","強さ",50,"拡散",30,"強さ",40)
fallback("ラスター","横幅",30,"高さ",12,"周期",.8)
fallback("ラスター","横幅",30,"高さ",12,"周期",.8,"ランダム振幅",1)
fallback("レンズブラー","範囲",-1)
fallback("レンズブラー","範囲",2000.1)
fallback("波紋","高さ",20,"幅",40,"速度",10)
o.time=1
fallback("波紋","高さ",20,"幅",40,"速度",10,"中心X",2,"中心X",5)
fallback("波紋","高さ",20,"幅",0,"速度",10)
fallback("ラスター","横幅",30,"高さ",12,"周期",.8,"縦ラスター",2)
fallback("ラスター","横幅",30,"高さ",12,"周期",.8,"ランダム振幅",1)
fallback("ラスター","横幅",30,"高さ",12,"周期",.8,"縦ラスター",1,"縦ラスター",0)
o.time=nil
fallback("レンズブラー","範囲",1,"光の強さ",20)
fallback("グラデーション","color",1,"no_color",1,"幅",10)
fallback("グラデーション","color",1,"color2",2,"幅",10,"角度",90)
fallback("凸エッジ","幅",1,"幅",3,"高さ",.5)
fallback("凸エッジ","高さ",1.5,"幅",3)
fallback("ミラー","境目調整",-16)
fallback("マスク","type",2,"サイズ",14)
fallback("極座標変換","中心幅",-1)
do
  local w,h=o.w,o.h
  o.w,o.h=959,540
  fallback("放射ブラー","範囲",40,"X",1,"Y",0)
  o.w=960
  fallback("放射ブラー","範囲",39.99,"X",1,"Y",0)
  fallback("放射ブラー","範囲",40,"X",.1,"Y",0)
  fallback("放射ブラー","範囲",40,"X",0,"Y",-2001)
  fallback("放射ブラー","範囲",40,"X",4,"X",2)
  o.w,o.h=w,h
end
fallback("放射ブラー","範囲",12,"範囲",13,"Y",0)
o.load=function() o.w,o.h,o.cy=13,13,0 error("load error") end
fallback("マスク","type",1,"サイズ",13)
assert(o.w==48 and o.h==16 and o.cy==3)
o.load,o.copybuffer=nil,nil
fallback("領域拡張","左",4001)
fallback("領域拡張","左",-1)
fallback("領域拡張","左",1,"右",1,"塗りつぶし",2)
fallback("領域拡張","左",1,"左",1)
fallback("クリッピング","上",15,"塗りつぶし",1)
fallback("単色化","色",0xff2200,"強さ","42")
fallback("色調補正","明るさ",201)
fallback("色調補正","輝度",14,"彩度",23)
fallback("ぼかし","範囲",10,"光の強さ",1)
fallback("ぼかし","範囲",10,"範囲",15)
fallback("ぼかし","縦横比",10)
fallback("ぼかし","範囲",10,"縦横比",-101)
fallback("斜めクリッピング","中心Y",13,"角度",25)
local provider=o.module
o.module=function() return nil end
fallback("ぼかし","範囲",20)
o.module=provider
local prepare=gfx.prepare_builtin
gfx.prepare_builtin=function() return 0 end
fallback("ぼかし","範囲",20)
gfx.prepare_builtin=prepare
status=2
local before=host
fallback("ぼかし","範囲",20)
assert(sends==no_dispatch+1 and host==before+1)
local _,label=R.effect(o,"単色化","color",123)
assert(label=="色" and sends==no_dispatch+1)
status=3
before=host
assert(not pcall(R.effect,o,"ぼかし","範囲",20) and host==before)
local v={{-1,-1,0,0,0},{1,-1,0,1,0},{1,1,0,1,1},{-1,1,0,0,1}}
for i=1,4 do v[i+4]=v[i] end
status=1
assert(R.sprites(o,v,{.25,.625}) and o.alpha==.45)
assert(#packed==48 and packed[6]==.25 and packed[48]==.625)
assert(packed[4]==0 and packed[10]==1 and packed[17]==1)
local c={{-1,-1,0,.25,.5,.75,1},{1,-1,0,.1,.2,.3,.6},{1,1,0,.1,.2,.3,.6},{-1,1,0,.1,.2,.3,.6}}
assert(not R.sprites(o,c,.5))
local function twice(q,n)
  local t={}
  for i=1,n*2 do t[i]=q[(i-1)%n+1] end
  return t
end
expected=10
assert(R.sprites(o,twice(c,4),.5) and #packed==56 and packed[6]==.75 and packed[7]==.5)
expected=11
c[4]=nil
assert(R.sprites(o,twice(c,3),1,3) and #packed==42 and packed[5]==.5)
expected=12
assert(R.sprites(o,twice(v,3),1,3) and #packed==36)
assert(not R.sprites(o,c,1,4) and not R.sprites(o,c,1,2))
assert(not R.sprites(o,{c[1],c[2],v[3]},1,3))
c[2][7]=2
assert(not R.sprites(o,c,1,3) and o.alpha==.45)
o.drawpoly=function(d,n,k) assert(d==c and n==3 and k==.7) return 73 end
assert(R.drawpoly(o,c,3,.7)==73)
expected=9
options.blend,expected='add',19
assert(R.sprites(o,v,.6))
options.blend,expected='none',9
for k,value in pairs({blend='unknown',drawtarget='framebuffer',culling=2,billboard=true}) do
  local old=options[k]
  options[k]=value
  local before=sends
  assert(not R.sprites(o,v,.6) and before==sends)
  options[k]=old
end
assert(not R.sprites(o,v,{.1}) and not R.sprites(o,v,0/0))
status=2
assert(not R.sprites(o,v,1) and o.alpha==.45)
status=3
assert(not pcall(R.sprites,o,v,1))

-- Original Script2 syntax, dynamic host properties and all fallback returns.
local effect,original_draws=o.effect,0
local function pass(...)
  original_draws=original_draws+1
  return select("#",...),nil,...
end
o.draw,o.drawpoly=pass,pass
local p=B.bind(o)
assert(p~=o and p==B.bind(o) and p==B.bind(p) and o.effect==effect)
assert(B.unbind(p)==o and B.unbind(o)==o and B.bind(nil)==nil)
assert(B.bind({}).draw==nil and p.pixelshader==nil)
p.alpha=.83
assert(o.alpha==.83)
o.frame=82
assert(p.frame==82)
o.frame=83
assert(p.frame==83)
options.blend="none"
options.drawtarget="tempbuffer"
options.culling,options.billboard=0,0
assert(p.draw==o.draw and p.effect==o.effect)
local start=sends
local pix={-1,-1,0,1,-1,0,1,1,0,-1,1,0,0,0,48,0,48,16,0,16}
local emit=table.unpack or unpack
for _,target in ipairs({"tempbuffer","framebuffer"}) do
  options.drawtarget=target
  o.effect_id=872
  local save=o.module
  o.module=function() error("lookup on direct path") end
  assert(p.draw()==0 and p.draw(20,10,64,1,.7,0,0,30)==8)
  local n,hole,x,y=p.draw(1,2,-1024,1,1,40)
  assert(n==6 and hole==nil and x==1 and y==2)
  assert(p.effect("単色化","色",0xff)=="単色化")
  assert(p.drawpoly({v[1],v[2],v[3]},3,.75)==3)
  assert(p.drawpoly({pix},.5)==2)
  assert(p.drawpoly(emit(pix,1,12))==12 and p.drawpoly(emit(pix))==20)
  assert(not R.present(o) and sends==start)
  o.module=save
end
options.drawtarget="tempbuffer"
expected,status=9,1
p.drawpoly(v,4,.8)
p.drawpoly({pix,pix},.65)
assert(sends==start+2 and packed[24]==.65)
options.drawtarget="framebuffer"
assert(p.draw()==0 and original_draws==15)
do
  local marks=0
  o.effect_id=872
  o.setoption=function(k,v)
    if k=="sampler" then return k,v end
    assert(k=="draw_state" and v==true) marks=marks+1
  end
  local q={{-1,-1,0,0,0},{1,-1,0,1,0},{1,1,0,1,1},{-1,1,0,0,1}}
  local old=original_draws
  expected=15
  p.drawpoly(twice(q,4),4,.45)
  assert(#packed==48 and packed[6]==.45 and marks==1 and original_draws==old)
  expected=18
  p.drawpoly(twice(q,3),3,.75)
  assert(#packed==36 and packed[6]==.75 and marks==2)
  status=2
  assert(p.drawpoly(twice(q,3),3,.75)==3 and marks==2)
  expected,status=29,1
  local grid={0,0,0,1,0,0,0,1,0,1,1,0}
  assert(not R.grid_xyz(p,grid,3,2,-4))
  options.blend='add'
  assert(not R.grid_xyz(p,grid,2,2,-4))
  options.blend='none'
  assert(R.grid_xyz(p,grid,2,2,-4) and packed==grid and marks==3)
  status=2
  assert(not R.grid_xyz(p,grid,2,2,-4) and marks==3)
  status=1
  p.setoption("sampler","dot")
  options.culling=1
  expected=39
  assert(R.sprites(p,twice(q,3),1,3) and marks==4)
  p.setoption("sampler")
  options.culling=0
  local original_get=o.getoption
  o.getoption=function(key,depth)
    if key=="group_info" then return depth<=group_depth and 6+group_depth-depth or 0 end
    return original_get(key)
  end
  expected=54
  local rollback=original_draws
  assert(p.draw()==0 and original_draws==rollback+1 and marks==4)
  group_depth=18
  o.getvalue=function(layer,name,key)
    assert(layer==6 and name=="グループ制御")
    return key=="X" and 34 or -8
  end
  assert(p.draw()==0 and marks==4 and original_draws==rollback+2)
  o.getoption,o.getvalue=original_get,nil
  expected=95
  assert(not R.instances(p,q,{0,0}) and not R.instances(p,q,{1,0,0},2))
  assert(not R.instances(p,q,{0,0,0/0}) and not R.instances(p,{q[1]}, {0,0,0}))
  assert(R.instances(p,q,{3,4,5,6,7,8},.5) and marks==5)
  assert(#packed==30 and packed[1]==-1 and packed[6]==.5 and packed[25]==3 and packed[30]==8)
  status=2
  assert(not R.instances(p,q,{0,0,0}) and marks==5)
  status=1
  local faces={}
  for i=1,384 do faces[i]=q[(i-1)%4+1] end
  assert(R.sprites(p,faces,1,4) and #packed==24+96*3 and marks==6)
  expected=15
  faces[384]={-1,1,0,0,.5}
  assert(R.sprites(p,faces,1,4) and #packed==384*6 and packed[#packed-1]==.5 and marks==7)
  options.camera_mode=1
  expected=36
  assert(R.sprites(p,q,1,4,'camera') and marks==8)
  assert(not R.sprites(p,q,1,4,'invalid') and marks==8)
  options.camera_mode=nil
  local tiles={}
  for count=63,65 do
    for i=#tiles/4,count-1 do
      for j=1,4 do
        local v=q[j]
        tiles[i*4+j]={v[1]-i,v[2]+i,v[3]-2*i,v[4],v[5]}
      end
    end
    expected=count==63 and 15 or 95
    assert(R.sprites(p,tiles,.5,4) and #packed==(count==63 and count*24 or 24+3*count))
    if count>=64 then
      assert(packed[24]==.5 and packed[#packed]==-2*(count-1))
      expected=15
      for row=count*4-3,count*4 do
        for col=1,5 do
          local saved=tiles[row][col]
          tiles[row][col]=saved+.0625
          assert(R.sprites(p,tiles,.5,4) and #packed==count*24)
          tiles[row][col]=saved
        end
      end
    end
  end
  -- Only translation may vary. Exercise the exact compact threshold and
  -- every attribute of the last face, including alpha at global opacity 0.
  local tris={}
  for i=0,127 do
    tris[3*i+1]={i,-i,i,.25,.5,.75,.125}
    tris[3*i+2]={i+3,-i,i,.5,.75,.25,.375}
    tris[3*i+3]={i+1,4-i,i+1,.75,.25,.5,.625}
  end
  expected=97
  assert(R.sprites(p,tris,.5,3) and #packed==21+128*3)
  assert(packed[14]==.1875 and packed[21]==.3125 and packed[#packed]==127)
  expected=17
  for row=382,384 do
    for col=1,7 do
      local saved=tris[row][col]
      tris[row][col]=saved+.0625
      assert(R.sprites(p,tris,col==7 and 0 or 1,3) and #packed==384*7)
      tris[row][col]=saved
    end
  end
  tris[384][7]=nil
  assert(not R.sprites(p,tris,1,3))
  tris[384][7]=0/0
  assert(not R.sprites(p,tris,1,3))
  o.effect_id,o.setoption,o.num=nil,nil,nil
end
options.drawtarget="tempbuffer"
o.effect=function(...)
  if (...)=="GfxCore::Dispatch" then return effect(...) end
  return pass(...)
end
assert(p.effect()==0 and p.effect(nil)==1 and p.effect("unknown",nil,1,nil)==4)
o.pixelshader,o.computeshader=pass,pass
assert(p.pixelshader==pass and p.computeshader==pass)
assert(p.pixelshader("unknown","object",nil,nil,"over")==5)
assert(p.computeshader("unknown")==1)
status,expected=2,13
assert(p.draw(2,3)==2)
local sent=sends
assert(R.effect(p,"単色化","色",0xff)==3 and sends==sent)
status=3
local count=original_draws
assert(p.draw()==0 and p.effect("ぼかし","範囲",15)==3 and original_draws==count+2)
assert(not pcall(R.effect,p,"ぼかし","範囲",16) and original_draws==count+2)
local weak=setmetatable({},{__mode="v"})
do
  local t={draw=pass}
  weak[1],weak[2]=t,B.bind(t)
  assert(type(weak[2].draw)=="function")
end
collectgarbage("collect") collectgarbage("collect")
assert(weak[1]==nil and weak[2]==nil)
do
  local before,draws,prev=sends,original_draws,obj
  expected,status=11,2
  local b=R.color_batch()
  b.triangle(1,1,2,1,1,2,.4,.5,.6,.7)
  b.draw(p,false)
  assert(sends==before and original_draws==draws+1)
  obj=p
  expected=12
  local q=B.opt.poly_batch(1):begin(48,16)
  assert(q:sprite(0,0,0,4,2))
  assert(q:flush(.65)==1 and sends==before and original_draws==draws+2)
  obj=prev
end
"""


def main():
    dll = v.find_luajit_dll(None)
    if not dll:
        raise FileNotFoundError("AviUtl2 LuaJIT DLL required")
    vm = v.LuaJITVM(dll)
    try:
        init = v._build_mock_host_lua(LIB.parent)
        init += f"\npackage.preload.aul2box=assert(loadstring([====[{LIB.read_text(encoding='utf8')}]====]))\n"
        ok, msg = vm.run(init + CHECKS, "effect routing")
        assert ok, msg
        print("Built-in effect routing, single fallback, upload order and partial writes passed")
    finally:
        vm.close()


if __name__ == "__main__":
    main()

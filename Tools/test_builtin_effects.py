"""Check built-in effect routing, early rejection and offscreen batching in LuaJIT."""
from pathlib import Path

import verify_all as v

LIB = Path(__file__).resolve().parents[1] / "Script" / "aul2box.lua"
CHECKS = r"""
local B=require("aul2box")
local R=B.render
local status, calls, sends, host, args, packed = 1,0,0,0
local expected=9
local gfx={
  dispatch_status=function(token) assert(token==44) return status end,
  prepare_builtin=function(...) calls=calls+1 args={...} return 44 end,
  prepare_quads=function(mode,values,w,h,nx,owner,offset,depth,x,y)
    if mode==54 then assert(depth==2 and x==34 and y==-8) end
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
accept(0,1,3,"領域拡張","上",3,"右",1,"左",1,"下",3)
accept(0,1,0,"領域拡張","右",1,"左",1)
accept(1,0,4,"クリッピング","上",4,"下",4)
accept(2,0x8134ef,1,"単色化","色",0x8134ef)
accept(2,0x8134ef,0,"単色化","色",0x8134ef,"輝度を保持する",0)
accept(3,75.5,0,"色調補正","明るさ",75.5)
accept(4,35.2,35.2,"色調補正","輝度",35.2,"彩度",35.2)
accept(5,12,0,"ぼかし","範囲",12)
accept(6,1.5,83,"ぼかし","サイズ固定",1,"縦横比",83,"範囲",1.5)
accept(7,-5,40,"斜めクリッピング","中心Y",-5,"ぼかし",40)
accept(8,90,1,"斜めクリッピング","角度",90)
accept(9,22,0,"境界ぼかし","範囲",22)
accept(10,14,0,"モザイク","サイズ",14)
accept(11,23,90,"色ずれ","ずれ幅",23,"角度",90)
accept(16,2,0,"色ずれ","type",5,"角度",0,"ずれ幅",2)
accept(17,25,45,"方向ブラー","角度",45,"範囲",25)
o.cy=3
accept(18,-2,0,"ミラー","境目調整",-2)
accept(20,0,0,"極座標変換")
accept(20,15,0,"極座標変換","中心幅",15)
accept(21,13.25,0,"放射ブラー","Y",0,"範囲",13.25,"X",0)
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
o.time = 1.5
accept(26,40,20,"波紋","幅",40,"速度",10,"高さ",20)
assert(#args==7 and args[4]==10 and args[5]==0 and args[6]==0 and args[7]==1.5)
accept(25,30,12,"ラスター","横幅",30,"高さ",12,"周期",.8)
assert(#args==5 and args[4]==.8 and args[5]==1.5)
o.time = nil
accept(22,10,0,"レンズブラー","範囲",10)
accept(22,100.5,0,"レンズブラー","範囲",100.5)
accept(22,2000,0,"レンズブラー","範囲",2000)
accept(23,0xff8888,-1,"グラデーション","幅",140,"中心Y",-20,"color",0xff8888,"no_color2",1)
assert(#args==5 and args[4]==-20 and args[5]==140)
accept(23,-1,0,"グラデーション","幅",0,"color2",0,"no_color",1)
assert(#args==5 and args[4]==0 and args[5]==0)
accept(24,15,45,"凸エッジ","幅",15,"高さ",.8)
assert(#args==4 and args[4]==.8)
o.copybuffer=function(dst,src)
  if dst=="object" then o.w,o.h=48,16 end
end
o.load=function(_,_,_,size) o.w,o.h,o.cy=size,size,0 end
accept(19,19,0,"マスク","サイズ",19,"type",1)
assert(o.w==48 and o.h==16 and o.cy==3)
accept(30,1,0,"領域拡張","左",1,"右",3)
accept(0,2,0,"領域拡張","左",1.5,"右",1.5)
accept(32,1,0,"領域拡張","左",1,"右",1,"塗りつぶし",1)
o.cx,o.cy=11,-7
accept(31,0,15,"クリッピング","上",14.6)
assert(o.cx==11 and o.cy==-14.5)
accept(31,3,4,"クリッピング","左",3,"右",12,"上",4,"下",3)
assert(o.cx==15.5 and o.cy==-15)
o.cx,o.cy=0,3
o.time=1
accept(27,30,12,"ラスター","横幅",30,"高さ",12,"周期",.8,"縦ラスター",1)
assert(#args==5 and args[4]==.8 and args[5]==1)
accept(25,30,12,"ラスター","周期",.8,"横幅",30,"縦ラスター",0,"高さ",12,"ランダム振幅",0)
o.time=nil
accept(33,200,15.5,"発光","拡散",15.5,"強さ",200)
assert(#args==5 and args[4]==80 and args[5]==0)
accept(33,20,800,"発光","強さ",20,"しきい値",0,"拡散",800,"サイズ固定",1)
assert(#args==5 and args[4]==0 and args[5]==1)
do
  local w,h=o.w,o.h
  o.w,o.h=3840,2160
  accept(34,768,4,"ラスター","横幅",768,"高さ",4,"周期",1.37,"ランダム振幅",1)
  assert(#args==4 and args[4]==1.37)
  o.w,o.h=2160,3840
  accept(35,1000,4,"ラスター","横幅",1000,"高さ",4,"周期",1,"ランダム振幅",1,"縦ラスター",1)
  assert(#args==4 and args[4]==1)
  o.w,o.h=w,h
end
local function fallback(...)
  local before=host
  local actual={R.effect(o,...)}
  assert(host==before+1 and #actual==select("#",...))
  for k=1,#actual do assert(actual[k]==select(k,...)) end
end
local no_dispatch=sends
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
fallback("単色化","色",0xff2200,"強さ",42)
fallback("色調補正","明るさ",201)
fallback("色調補正","輝度",14,"彩度",23)
fallback("ぼかし","範囲",10,"光の強さ",1)
fallback("ぼかし","範囲",10,"範囲",15)
fallback("ぼかし","縦横比",10)
fallback("ぼかし","範囲",10,"縦横比",-101)
fallback("斜めクリッピング","中心Y",13,"角度",25)
local provider=o.module
o.module=function() return nil end
fallback("単色化","色",0x844500)
o.module=provider
local prepare=gfx.prepare_builtin
gfx.prepare_builtin=function() return 0 end
fallback("単色化","色",0x844500)
gfx.prepare_builtin=prepare
assert(sends==no_dispatch)
status=2
fallback("クリッピング","上",17)
assert(o.cx==0 and o.cy==3)
fallback("単色化","色",0x844500)
local before=host
status=3
assert(not pcall(R.effect,o,"単色化","色",0x844500) and host==before)
local v={{-1,-1,0,0,0},{1,-1,0,1,0},{1,1,0,1,1},{-1,1,0,0,1}}
for i=1,4 do v[i+4]=v[i] end
status=1
assert(R.sprites(o,v,{.25,.625}) and o.alpha==.45)
assert(#packed==48 and packed[6]==.25 and packed[48]==.625)
assert(packed[4]==0 and packed[10]==1 and packed[17]==1)
local c={{-1,-1,0,.25,.5,.75,1},{1,-1,0,.1,.2,.3,.6},{1,1,0,.1,.2,.3,.6},{-1,1,0,.1,.2,.3,.6}}
expected=10
assert(R.sprites(o,c,.5) and #packed==28 and packed[6]==.75 and packed[7]==.5)
expected=11
c[4]=nil
assert(R.sprites(o,c,1,3) and #packed==21 and packed[5]==.5)
expected=12
assert(R.sprites(o,{v[1],v[2],v[3]},1,3) and #packed==18)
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
expected,status=13,1
local start=sends
p.draw()
p.draw(20,10,64,1,.7,0,0,30)
assert(packed[1]==20 and packed[3]==1024/1088 and packed[7]==30)
expected=9
p.drawpoly(v,4,.8)
p.effect("単色化","色",0xff)
assert(sends==start+4 and original_draws==0 and p.alpha==.83)
local n,hole,x,y=p.draw(1,2,-1024,1,1,40)
assert(n==6 and hole==nil and x==1 and y==2)
assert(p.drawpoly(1,2,3,4,5)==5)
assert(p.drawpoly(v,.5)==2)
local pix={-1,-1,0,1,-1,0,1,1,0,-1,1,0,0,0,48,0,48,16,0,16}
local emit=table.unpack or unpack
local start=sends
p.drawpoly(v)
p.drawpoly(v,4)
p.drawpoly({pix,pix},.65)
assert(#packed==48 and packed[10]==1 and packed[17]==1 and packed[48]==.65)
p.drawpoly(emit(pix,1,12))
p.drawpoly(emit(pix))
pix[21]=.4
p.drawpoly(emit(pix))
assert(sends==start+6 and packed[24]==.4)
pix[21],pix[15]=nil,50
assert(p.drawpoly({pix},.5)==2 and sends==start+6)
options.drawtarget="framebuffer"
assert(p.draw()==0 and original_draws==5)
do
  local marks=0
  o.effect_id=872
  o.setoption=function(k,v)
    if k=="sampler" then return k,v end
    assert(k=="draw_state" and v==true) marks=marks+1
  end
  expected=14
  local before=sends
  p.draw(15,-16,30,1.5,.32,17,35,23)
  assert(sends==before+1 and marks==1 and original_draws==5)
  assert(#packed==9 and packed[1]==872 and packed[3]==-16 and packed[6]==.32 and packed[9]==23)
  p.draw()
  assert(sends==before+2 and marks==2 and original_draws==5)
  o.num=2
  assert(p.draw()==0)
  o.num=1
  options.culling=true
  assert(p.draw()==0)
  options.culling=false
  options.multi_object=true
  assert(p.draw()==0)
  options.multi_object=false
  local k,v=p.setoption("sampler","unknown")
  assert(k=="sampler" and v=="unknown" and p.draw()==0)
  assert(not R.sprites(p,{{0,0,0,0,0},{1,0,0,1,0},{1,1,0,1,1}},1,3))
  p.setoption("sampler")
  o.effect_id=-1
  assert(p.draw()==0)
  o.effect_id=872
  assert(p.draw(1,2,3,4,0)==5 and p.draw(0/0)==1 and p.draw(1,2,-1024)==3)
  assert(sends==before+2 and marks==2)
  status=2
  assert(p.draw(4,5)==2 and sends==before+3 and marks==2)
  status=3
  local old=original_draws
  assert(not pcall(p.draw) and marks==2 and old==original_draws)
  expected,status=15,1
  local q={{-1,-1,0,0,0},{1,-1,0,1,0},{1,1,0,1,1},{-1,1,0,0,1}}
  p.drawpoly(q,4,.45)
  assert(#packed==24 and packed[6]==.45 and marks==3 and original_draws==old)
  expected=18
  p.drawpoly({q[1],q[2],q[3]},3,.75)
  assert(#packed==18 and packed[6]==.75 and marks==4)
  status=2
  assert(p.drawpoly({q[1],q[2],q[3]},3,.75)==3 and marks==4)
  expected,status=29,1
  local grid={0,0,0,1,0,0,0,1,0,1,1,0}
  assert(not R.grid_xyz(p,grid,3,2,-4))
  options.blend='add'
  assert(not R.grid_xyz(p,grid,2,2,-4))
  options.blend='none'
  assert(R.grid_xyz(p,grid,2,2,-4) and packed==grid and marks==5)
  status=2
  assert(not R.grid_xyz(p,grid,2,2,-4) and marks==5)
  status,expected=1,35
  p.setoption("sampler","dot")
  p.draw()
  assert(marks==6)
  expected=39
  options.culling=1
  assert(R.sprites(p,{{0,0,0,0,0},{1,0,0,1,0},{1,1,0,1,1}},1,3) and marks==7)
  p.setoption("sampler")
  options.culling=0
  local original_get=o.getoption
  o.getoption=function(key,depth)
    if key=="group_info" then return depth<=2 and 8-depth or 0 end
    return original_get(key)
  end
  expected=54
  local rollback=original_draws
  assert(p.draw()==0 and original_draws==rollback+1 and marks==7)
  o.getvalue=function(layer,name,key)
    assert(layer==6 and name=="グループ制御")
    return key=="X" and 34 or -8
  end
  p.draw()
  assert(marks==8 and original_draws==rollback+1)
  o.getoption,o.getvalue=original_get,nil
  o.effect_id,o.setoption,o.num=nil,nil,nil
end
options.drawtarget="tempbuffer"
o.effect=function(...)
  if (...)=="GfxCore::Dispatch" then return effect(...) end
  return pass(...)
end
assert(p.effect()==0 and p.effect(nil)==1 and p.effect("unknown",nil,1,nil)==4)
o.pixelshader,o.computeshader=pass,pass
assert(p.pixelshader("unknown","object",nil,nil,"over")==5)
assert(p.computeshader("unknown")==1)
status,expected=2,13
assert(p.draw(2,3)==2)
local sent=sends
assert(R.effect(p,"単色化","色",0xff)==3 and sends==sent+1)
status=3
local count=original_draws
assert(not pcall(p.draw) and original_draws==count)
assert(not pcall(p.effect,"ぼかし","範囲",15) and original_draws==count)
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
  assert(sends==before+1 and original_draws==draws+1)
  obj=p
  expected=12
  local q=B.opt.poly_batch(1):begin(48,16)
  assert(q:sprite(0,0,0,4,2))
  assert(q:flush(.65)==1 and sends==before+2 and original_draws==draws+2)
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

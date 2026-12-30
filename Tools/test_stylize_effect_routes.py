"""Exercise dynamic filters and both focus kernels in real LuaJIT script sections."""
from pathlib import Path

import verify_all as v


SCRIPT = Path(__file__).resolve().parents[1] / "Script"


def program():
    yield v._build_mock_host_lua(SCRIPT)
    lib = (SCRIPT / "aul2box.lua").read_text(encoding="utf8")
    yield f'package.preload.aul2box=assert(loadstring([====[{lib}]====]))'
    yield "local sections={}"
    for key, stem, section in (
        ("style", "Stylize", "ランダムフィルタ"),
        ("text", "Text", "TA空間場"),
        ("cloud", "PixelCloud", "点群変形"),
        ("distance", "Layout3D", "追従目標点"),
        ("slots", "Utility", "スロット切替"),
        ("audio", "Audio", "音リアクト"),
        ("panel", "Audio", "音声パネル"),
        ("layer", "LayerBus", "レイヤ連動駆動"),
    ):
        file = SCRIPT / "[Aul2Box_Pack]" / f"@Aul2Box_{stem}.anm2"
        code = dict(v.split_bundle(file.read_text(encoding="utf8"), file.stem))[section]
        init = v._parse_header_bindings(code, 0)[0]
        yield f"""sections.{key}={{
            init=assert(loadstring([====[{init}]====])),
            run=assert(loadstring([====[{v._bind_host_controls(code)}]====]))}}
        """
    yield r"""
local B=require("aul2box")
B.core=function() return nil end
local calls,host,pixels,submitted,status
local gfx={
    prepare_builtin=function(...) calls[#calls+1]={...} return 99 end,
    dispatch_status=function(token) assert(token==99) return status end
}
local function run(key,opts,frame,filter,reject)
    frame=frame or 15
    local o=__aul2_make_obj(frame,300,frame/30,10,false)
    local s=sections[key]
    local env=setmetatable({obj=o},{__index=_G})
    setfenv(s.init,env)()
    for k,v in pairs(opts) do env[k]=v end
    calls,host,pixels,submitted,status={},{},{},0,reject and 0 or 1
    o.getinfo=function(k) if k=="filter" then return filter end end
    o.z=1000
    if key=="distance" then
        o.x,o.y=0,0
        o.getoption=function(k) assert(k=="camera_param") return {x=0,y=0,z=750} end
    elseif key=="slots" then
        o.getpixel=function() return 80,60 end
        o.load=function(kind,file) assert(kind=="movie" and file:match("%.mp4$")) return 4 end
        o.writes={}
        o.copybuffer=function(dst,source)
            if source=="object" then o.writes[dst]=(o.writes[dst] or 0)+1 end
        end
    elseif key=="layer" then
        o.getvalue=function(name) if name=="layer1.x" then return 12 end end
    end
    o.module=function(k) if k=="GfxCore_GPU" then return gfx end end
    o.rand=function(_,hi) return hi end
    o.pixelshader=function(name,_,_,args) pixels[#pixels+1]={name,args} end
    o.effect=function(name,...)
        if name=="GfxCore::Dispatch" then
            submitted=submitted+1
        elseif name then
            host[#host+1]={name,...}
            if name=="bad filter" then error("unavailable") end
        end
    end
    setfenv(s.run,env)()
    return o
end
local function shake(frame,seed)
    return run("style",{rf_preset=2,rf_tw_str=0,rf_seed=seed},frame)
end
local a=shake(12,9)
assert(#host==0 and #calls==0 and #pixels==0)
assert(a.ox~=0 and a.oy~=0 and a.oz~=0)
local b,c=shake(11,9),shake(12,10)
assert(a.ox~=b.ox and a.ox~=c.ox)
for i=0,11 do shake(i,9) end
local d=shake(12,9)
assert(a.ox==d.ox and a.oy==d.oy and a.oz==d.oz)
local quiet=run("style",{rf_preset=2,rf_tw_str=0,rf_tw_vib=0})
assert(quiet.ox==0 and quiet.oy==0 and quiet.oz==0)
local legacy=run("style",{rf_preset=2,rf_tw_str=0,rf_tw_host=1,rf_tw_cyc=12,rf_tw_vib=40,rf_tw_mul=3})
assert(#host==2 and host[1][1]=="振動" and host[2][1]=="振動")
assert(host[1][3]==40 and host[1][9]==12 and host[2][3]==-120 and host[2][9]==36)
assert(legacy.ox==0 and legacy.oy==0)
for _,filter in ipairs({true,1}) do
    local f=run("style",{rf_preset=2,rf_tw_str=0},6,filter)
    assert(#host==0 and #pixels==1 and pixels[1][1]=="ps_sty_rf_flt")
    local vals=pixels[1][2]
    assert(vals[2]>0 and vals[3]~=0 and vals[4]~=0 and f.ox==0)
end
for _,x in ipairs({{0,5,"ぼかし"},{1,22,"レンズブラー"}}) do
    local kernel,kind,name=x[1],x[2],x[3]
    for _,rejected in ipairs({false,true}) do
        for _,test in ipairs({
            {"style",{rf_preset=5,rf_filter=0,rf_scale_v=0,rf_fname=name,rf_p1="範囲",rf_v1=12}},
            {"text",{tas_cat=3,tf_kernel=kernel,tf_radius=40,tf_tint=0}},
            {"cloud",{md_cam=1,md_kernel=kernel,md_count=16,md_radius=40}},
            {"cloud",{md_cam=1,md_kernel=kernel,md_count=16,md_radius=40,md_chars="X"}},
            {"distance",{pub_on=0,cd_mode=1,cd_blur=18,cd_lens=kernel,cd_near=200,cd_span=100}},
            {"distance",{pub_on=0,cd_mode=1,cd_blur=-18,cd_lens=kernel==1,cd_near=200,cd_span=100}}
        }) do
            run(test[1],test[2],3,false,rejected)
            assert(#calls==submitted and #calls+#host>0,test[1])
            if test[1]=="style" then assert(#calls==0 and #host==1)
            elseif test[1]=="text" then assert(#calls>0,"large focus blur must dispatch") end
            for _,args in ipairs(calls) do assert(args[1]==kind and args[2]>=16,test[1]) end
            local large=0
            for _,args in ipairs(host) do if args[3]>=16 then large=large+1 end end
            assert(large==(rejected and #calls or 0),test[1].." wrong fallback count")
            for _,args in ipairs(host) do assert(args[1]==name and args[2]=="範囲") end
        end
    end
end
for mask=0,7 do
    local opts={rf_preset=5,rf_filter=0,rf_fname=" custom ",rf_scale_v=0}
    local expected={"custom"}
    for i=1,3 do
        local k=math.floor(mask/2^(i-1))%2==1 and "P"..i or ""
        opts["rf_p"..i],opts["rf_v"..i]=k,i*2
        if k~="" then expected[#expected+1]=k expected[#expected+1]=i*2 end
    end
    run("style",opts)
    assert(#calls==0 and #host==1 and table.concat(host[1],"/")==table.concat(expected,"/"))
end
local distance=run("distance",{cd_mode=1,cd_near=200,cd_span=100,cd_opacity=false,cd_tint=80,cd_luma=true})
assert(distance.alpha==1 and #pixels==1 and pixels[1][2][5]==1)
local core=B.core
B.core=function() return {dir_list=function() return {"A.mp4","B.mp4"} end} end
local slots={sl_dir="media",sl_mode=1,sl_item=1,sl_ext=2,sl_dur=2,
    sl_chain="1,blur,8;1,mosaic,15;2,tint,255;2,custom,K,4,P,12,Y,3,Z,-5"}
for _,reject in ipairs({false,true}) do
    local o=run("slots",slots,3,false,reject)
    assert(#calls==0 and #host==5 and host[1][1]=="単色化" and host[1][3]==255)
    assert(host[2][1]=="ぼかし" and host[2][3]==8 and host[3][1]=="モザイク" and host[3][3]==15)
    assert(host[4][1]=="単色化")
    assert(table.concat(host[#host],"/")=="custom/K/4/P/12/Y/3/Z/-5")
    assert(o.writes["cache:aul2_slot_a"]==2 and o.writes["cache:aul2_slot_b"]==2)
    if reject then assert(host[1][1]=="単色化" and host[1][2]=="色") end
end
slots.sl_item=0
slots.sl_chain="3,blur,2;1,blur,NaN;1,bad filter;1,mosaic,4;2,blur,3;2,custom,X,os.exit()"
local o=run("slots",slots,3,false,false)
assert(#calls==0 and #host==2 and host[2][1]=="ぼかし" and host[2][3]==3)
assert(o.writes["cache:aul2_slot_a"]==1 and o.writes["cache:aul2_slot_b"]==2)
B.core=core
B.read_audio_block=function() return true,1,44100,{12} end
for _,key in ipairs({"audio","panel","layer"}) do
    local opts={band_mode=4,at_mode=1,at_mul=1,at_add=0,at_min=0,at_max=100,
                family_mode=0,kd_mode=1,kd_layer=1,kd_src=0,kd_dst=11,kd_scale=100,kd_off=0}
    run(key,opts)
    assert(#calls==0 and #host==1 and host[1][3]==12,key)
    opts.kd_fx,opts.at_fx="custom","custom"
    run(key,opts)
    assert(#calls==0 and #host==1 and host[1][1]=="custom" and host[1][3]==12,key)
end
return "Dual vibration, 8 custom signatures, 2 focus kernels, slot filters, audio and layer routes passed"
"""


if __name__ == "__main__":
    vm = v.LuaJITVM(v.find_luajit_dll(None))
    try:
        ok, message = vm.run("\n".join(program()), "stylize_effect_routes")
        if not ok:
            raise RuntimeError(message)
        print(message)
    finally:
        vm.close()

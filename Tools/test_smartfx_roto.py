"""Exercise SmartFX frame loading, stroke controls and pass order in the host LuaJIT DLL."""

from pathlib import Path
import re

import verify_all as v


ROOT = Path(__file__).resolve().parents[1]
SCRIPT = ROOT / "Script/[SmartFX]/SmartFX_NeuralFX.anm2"


def check_text(code):
    errors = []
    v._audit_script2_static_contracts(SCRIPT.name, SCRIPT.stem, code, errors)
    assert not errors, errors
    block = code[code.index("--group@grp_rb"):code.index("--group@grp_easing")]
    labels = {"ロトブラシ", "参照フレーム修復"}
    for label in re.findall(r"^--(?!hide)\w+@\w+:([^,=\n]+)", block, re.M):
        labels.add(label.strip())
    for language in ("Default", "简体中文", "English", "한국어"):
        data = (ROOT / "Language" / (language + ".Aul2Box_Plugins.aul2")).read_text(encoding="utf8")
        for section, keys in (
            ("SmartFX_NeuralFX", labels),
            ("Tips.SmartFX_NeuralFX", {"マットを固定", "修復マスク", "照明補正", "基準から追跡"}),
        ):
            part = data.split("[" + section + "]\n", 1)[1].split("\n[", 1)[0]
            for key in keys:
                assert len(re.findall("^" + re.escape(key) + r"=.+$", part, re.M)) == 1, (language, key)


def program(code):
    yield "local defaults = assert(loadstring([====[" + v._parse_header_bindings(code, 0)[0] + "]====]))"
    yield "local render = assert(loadstring([====[" + v._bind_host_controls(code) + "]====]))"
    yield """
local raw_calls, passes, points, bufs
local function pixel(name, dst, src, values, blend, sampler)
    assert(blend=="copy" and sampler=="clamp")
    for i,v in ipairs(values) do assert(math.abs(v)<1e8) end
    for i,v in ipairs(src) do assert(bufs[v], "invalid texture "..v) end
    passes[#passes+1]={name, dst, src, values}
    bufs[dst]=name
    return true
end
package.loaded.aul2box={render={
    pixel=function(host,...) return pixel(...) end,
    final_pixel=function(host,name,dst,...)
        assert(dst=="object")
        return pixel(name,dst,...)
    end,
}}
local function run(mode, options, failure, saving)
    defaults()
    ai_mode=mode
    for k,v in pairs(options) do _G[k]=v end
    raw_calls,passes,points,bufs={},{},{},{object="input"}
    obj={
        w=640,h=360,layer=2,framerate=25,totalframe=101,effect_id=123,
        getinfo=function() return saving end,
        getvalue=function(effect,item,t,idx)
            assert(effect=="動画ファイル")
            if item=="ファイル" then return "source.mp4" end
            assert(item=="再生位置" and idx==0 and t>=0 and t<=4)
            return 5-t*0.5
        end,
        setanchor=function(name,n,style,color_flag,color,initial)
            assert(not saving and (n==0 or #initial==n*2))
            points[name]=n
        end,
        clearbuffer=function(b,w,h)
            assert(w==12 and (h==4 or h==8))
            bufs[b]="transparent"
            return true
        end,
        copybuffer=function(dst,src)
            assert(bufs[src])
            bufs[dst]=bufs[src]
            if dst=="object" then obj.w,obj.h=640,360 end
            return true
        end,
        load=function(kind,source,arg)
            raw_calls[#raw_calls+1]={kind,source,arg}
            obj.w,obj.h=1280,720
            bufs.object="decoded"
            if failure=="exception" then error("decode failed") end
            if failure=="zero" then return 0 end
            if failure=="false" then return false end
            if kind=="movie" then return 20 end
            return true
        end
    }
    render()
    assert(obj.w==640 and obj.h==360)
end
run(6,{rb_key=26,rb_fg={21,-6},rb_neg=2,rb_bg={-20,10}})
assert(#passes==2 and #raw_calls==1 and raw_calls[1][3]==4.5)
assert(points.rb_fg==3 and points.rb_bg==2)
assert(passes[1][1]=="smartfx_brush_track" and #passes[1][4]==56)
local nodes=passes[1][4]
assert(nodes[9]==341 and nodes[10]==174 and nodes[11]==300 and nodes[12]==190)
assert(passes[2][1]=="smartfx_brush_mask" and passes[2][3][2]=="object")
run(6,{rb_key=26,rb_freeze=true,rb_hold=999},nil,true)
assert(not next(points) and #raw_calls==2 and raw_calls[2][3]==3)
assert(passes[2][3][1]=="object" and passes[2][3][2]==passes[1][3][2] and passes[2][3][2]~="object")
run(6,{rb_freeze=true,rb_hold=1,rb_key=1})
assert(#raw_calls==1 and passes[1][4][3]==0)
run(6,{rb_track=false,rb_show=false,rb_neg=12,rb_pos=12})
assert(#raw_calls==0 and not next(points) and passes[1][4][3]==0)
run(6,{rb_key=14},"exception")
assert(#passes==2 and passes[1][3][1]=="object" and passes[1][4][3]==0)
run(7,{rf_frame=51,rf_mask=1,rf_dx=-12})
assert(points["rf_x,rf_y"]==0 and #raw_calls==1 and raw_calls[1][3]==4)
assert(passes[1][1]=="smartfx_plate_fit" and passes[2][1]=="smartfx_plate_fill")
assert(passes[2][4][3]==-12 and passes[2][4][9]==1)
run(7,{rf_src=1,rf_file="image.png",rf_light=0})
assert(raw_calls[1][1]=="image" and #passes==1 and passes[1][1]=="smartfx_plate_fill")
run(7,{rf_src=2,rf_layer=3})
assert(raw_calls[1][1]=="layer" and raw_calls[1][2]==3 and raw_calls[1][3]==false)
run(7,{rf_src=2,rf_layer=2})
assert(#raw_calls==0 and bufs.object=="input")
run(7,{rf_src=1,rf_file=""})
assert(#raw_calls==0 and bufs.object=="input")
for _,failure in ipairs({"zero","false","exception"}) do
    run(7,{rf_frame=2},failure)
    assert(#raw_calls==1 and #passes==0 and bufs.object=="input")
end
return "SmartFX Roto Brush and Reference Fill checks passed"
"""


if __name__ == "__main__":
    code = SCRIPT.read_text(encoding="utf8")
    check_text(code)
    vm = v.LuaJITVM(v.find_luajit_dll(None))
    try:
        ok, result = vm.run("\n".join(program(code)), "smartfx_roto")
        if not ok:
            raise RuntimeError(result)
        print(result)
    finally:
        vm.close()

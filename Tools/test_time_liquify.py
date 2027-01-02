"""Exercise Time Displacement and Liquify Brush with the real LuaJIT scripts and FXC."""

from pathlib import Path
import re

import perfopt_cli
import verify_all as v
from test_entrance import check_visibility

ROOT = Path(__file__).resolve().parents[1]
SCRIPT = ROOT / "Script"


def check_language(effect, body):
    controls, labels = set(), {effect}
    for kind, spec in re.findall(r"^--(track|check|select|value|file|group)@\w+:(.+)$", body, re.M):
        fields = spec.split(",") if kind == "select" else [spec.partition(",")[0]]
        labels.update(f.partition("=")[0] for f in fields)
        if kind != "group":
            controls.add(fields[0].partition("=")[0])
    for lang in ("Default", "简体中文", "English", "한국어"):
        text = (ROOT / "Language" / f"{lang}.Aul2Box_Pack.aul2").read_text(encoding="utf-8")
        for section, expected in (("Effect", {effect}), (effect, labels), (f"Tips.{effect}", controls | {"effect.name"})):
            block = text.split(f"[{section}]\n", 1)[1].split("\n[", 1)[0]
            actual = set(re.findall(r"^([^=\n]+)=.+$", block, re.M))
            assert expected <= actual, (lang, section, expected - actual)


def program():
    yield v._build_mock_host_lua(SCRIPT)
    lib = (SCRIPT / "aul2box.lua").read_text(encoding="utf-8")
    yield f'package.preload.aul2box = assert(loadstring([====[{lib}]====]))'
    fxc = perfopt_cli.find_fxc()
    for bundle, section, short, shader in (
        ("Motion", "時間置換", "td", "aul2_time_displace"),
        ("Lens", "液化ブラシ", "lq", "aul2_liquify_brush"),
    ):
        path = SCRIPT / "[Aul2Box_Pack]" / f"@Aul2Box_{bundle}.anm2"
        body = dict(v.split_bundle(path.read_text(encoding="utf-8"), path.stem))[section]
        init = v._parse_header_bindings(body, 0)[0]
        yield f'local {short}Init = assert(loadstring([====[{init}]====]))'
        yield f'local {short} = assert(loadstring([====[{body}]====]))'
        check_language(f"{section}@Aul2Box_{bundle}", body)
        errors = []
        v._audit_script2_static_contracts(str(path), section, body, errors)
        assert not errors, errors
        visible = check_visibility(body)
        for i in range(8):
            shown = visible(**{("td_source" if short == "td" else "lq_mask"): i})
            for k, field in enumerate(("slot", "file", "layer"), 2):
                assert (f"{short}_{field}" in shown) == (i == k)
            if short == "lq":
                assert ("lq_cx" in shown) == (i == 1)
                assert "lq_pts" not in shown
        if fxc:
            src = re.search(r"--\[\[pixelshader@" + shader + r":(.*?)\]\]", body, re.S)[1]
            result = perfopt_cli.compile_hlsl_fxc(fxc, (str(path), 1, "pixelshader", shader, src))
            if not result.compiled:
                raise RuntimeError(result.error_msg)
            print(shader, "compiled with FXC")
        else:
            print("Skipped FXC for", shader)
    yield r"""
local function setup(init,overrides)
    local o = __aul2_make_obj(30,91,1,3,false)
    o.w,o.h,o.time,o.totalframe,o.framerate,o.layer=640,360,1,91,30,1
    o.module=function() return nil end
    local e=setmetatable({obj=o},{__index=_G})
    setfenv(init,e)()
    for k,v in pairs(overrides) do e[k]=v end
    local buffers={object="input"}
    o.copybuffer=function(dst,src) buffers[dst]=assert(buffers[src]); return true end
    o.clearbuffer=function(dst,w,h,color)
        assert(w==640 and h==360 and color==nil)
        buffers[dst]={}
        return true
    end
    return e,o,buffers
end
local function time(opts,t,fail)
    local e,o,b=setup(tdInit,opts)
    o.time=t or 1
    local loads,calls=0,0
    o.getvalue=function(effect,item,when,section)
        assert(effect=="動画ファイル")
        if item=="ファイル" then return "input.mp4" end
        assert(item=="再生位置" and when>=0 and when<=3 and section==0)
        return 10-2*when
    end
    o.load=function(kind,path,sec)
        if kind=="image" or kind=="layer" then b.object="map"; return true end
        assert(kind=="movie" and path=="input.mp4")
        loads=loads+1
        b.object=sec
        if loads==fail then return 0 end
        return 40
    end
    o.pixelshader=function(name,dst,src,p,blend,sampler)
        assert(name=="aul2_time_displace" and #src==4 and blend=="copy" and sampler=="clamp")
        assert(b[src[1]]==((p[1]==3 or p[1]==4) and "map" or "input"))
        if p[4]==1 then b[dst]="preview"; return end
        calls=calls+1
        if fail=="shader" then return false end
        assert(dst~=src[2],"ping-pong accumulator must not read-write hazard same texture")
        local out={}
        if type(b[src[2]])=="table" then
            for k,v in pairs(b[src[2]]) do out[k]=v end
        end
        for j=0,1 do
            local index=p[7]+j
            if index<=p[6] then
                assert(out[index]==nil)
                out[index]=assert(b[src[3+j]])
            end
        end
        b[dst]=out
    end
    setfenv(td,e)()
    return b.object,loads,calls
end
local result,loads,calls=time({td_span=4})
assert(loads==8 and calls==5 and result[0]=="input")
for i=-4,4 do
    if i~=0 then assert(math.abs(result[i]-(8-2*i/30))<1e-6) end
end
local defRes,defLoads,defCalls=time({})
assert(defLoads==48 and defCalls==25 and defRes[0]=="input")
assert(time({td_span=4,td_blend=1,td_decay=70})[0]=="input")
assert(time({td_span=4,td_blend=2,td_rgb_off=2})[0]=="input")
for _,dir in ipairs({0,1,2}) do
    local frames=time({td_dir=dir,td_span=7,td_step=3,td_filter=0})
    assert(frames[0]=="input")
    assert((frames[-3]~=nil)==(dir~=2) and (frames[3]~=nil)==(dir~=1))
    if dir~=2 then assert(math.abs(frames[-3]-(8+14/30))<1e-6) end
end
assert(time({td_span=4},0)[-4]=="input" and time({td_span=4},3)[4]=="input")
assert(time({td_span=4},1,3)=="input" and time({td_span=4},1,"shader")=="input")
assert(time({td_span=0})=="input" and time({td_source=4,td_layer=1})=="input")
local preview,reads=time({td_source=3,td_file="map.png",td_view=1})
assert(preview=="preview" and reads==0)
assert(time({td_source=4,td_layer=2})[0]=="input")
local function brush(opts,drag)
    local e,o,b=setup(lqInit,opts)
    local p,anchors,guides=nil,0,{}
    o.setanchor=function(key,n,style)
        if type(key)=="table" then
            assert(style=="loop" and n==48 and #key==96)
            guides[#guides+1]=key
            return
        end
        anchors=anchors+1
        if key=="lq_pts" then
            assert(style=="line" and n==e.lq_n)
            if drag then e.lq_pts=drag end
        else assert(key=="lq_cx,lq_cy") end
    end
    o.pixelshader=function(name,dst,src,params,blend,edge)
        assert(name=="aul2_liquify_brush" and dst=="object" and src[1]=="object" and blend=="copy")
        assert(edge==({"clamp","mirror","clip"})[e.lq_edge+1])
        assert(params[4]<=96 and #params==404)
        for i=17+params[4]*4,400 do assert(params[i]==0) end
        for i=401,404 do assert(type(params[i])=="number" and params[i]==params[i] and params[i]>=0) end
        p=params
    end
    setfenv(lq,e)()
    if anchors>0 then
        assert(#guides==anchors)
        if drag then assert(guides[1][1]==drag[3]+e.lq_radius and guides[1][2]==drag[4]) end
    end
    return p,anchors
end
local p,n=brush({lq_mask=1},{0,0,100,50})
assert(n==2 and p[9]==1 and p[4]==3 and p[25]==100 and p[26]==50)
assert(brush({lq_power=0})==nil and brush({lq_restore=100})==nil)
assert(brush({lq_mask=3,lq_file=""})==nil)
assert(brush({lq_pts={2,3,2,3}})==nil)
for i=1,4 do
    p,n=brush({lq_pts={2,3,2,3},lq_tool=i,lq_show=0,lq_edge=i%3})
    assert(p[3]==i and p[4]==1 and p[17]==2 and p[18]==3 and n==0)
end
local points={}
for i=1,32 do points[2*i-1],points[2*i]=(-1)^i*8192,0 end
p=brush({lq_pts=points,lq_n=32,lq_radius=1})
assert(p[4]>=31 and p[13+4*p[4]]==8192)
return "Time, Liquify, control visibility and four languages passed"
"""


if __name__ == "__main__":
    vm = v.LuaJITVM(v.find_luajit_dll(None))
    try:
        ok, msg = vm.run("\n".join(program()), "time_liquify")
        if not ok:
            raise RuntimeError(msg)
        print(msg)
    finally:
        vm.close()

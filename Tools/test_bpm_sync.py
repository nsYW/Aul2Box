"""BPM Sync section, localized labels, media clocks and Script2 shader bindings."""

from pathlib import Path
import re

import verify_all as v


ROOT = Path(__file__).resolve().parents[1]
SCRIPT = ROOT / "Script"
EFFECT = "BPM同期MAD"
ID = EFFECT + "@Aul2Box_Audio"


def section():
    path = SCRIPT / "[Aul2Box_Pack]" / "@Aul2Box_Audio.anm2"
    body = dict(v.split_bundle(path.read_text(encoding="utf8"), path.stem))[EFFECT]
    assert r"--label:Aul2Box\便利機能" in body
    required = set()
    for control in re.findall(r"^--(?:select|track|check|group)@\w+:(.+)$", body, re.M):
        parts = control.split(",")
        required.add(parts[0].split("=")[0])
        required.update(p.split("=")[0] for p in parts[1:] if "=" in p)
    for locale, title in (("Default", "BPM同期"), ("简体中文", "BPM 同步"),
                          ("English", "BPM Sync"), ("한국어", "BPM 동기화")):
        text = (ROOT / "Language" / f"{locale}.Aul2Box_Pack.aul2").read_text(encoding="utf8")
        assert text.splitlines().count(f"{ID}={title}") == 2, locale
        block = text.split(f"[{ID}]\n")[1].split("\n[", 1)[0]
        labels = dict(line.split("=", 1) for line in block.splitlines() if "=" in line)
        missing = {name for name in required if not labels.get(name)}
        assert not missing, (locale, missing)
    return body


def program(body):
    yield v._build_mock_host_lua(SCRIPT)
    lib = (SCRIPT / "aul2box.lua").read_text(encoding="utf8")
    init, _ = v._parse_header_bindings(body, 0)
    yield f'package.preload.aul2box=assert(loadstring([====[{lib}]====]))'
    yield f'local defaults=assert(loadstring([====[{init}]====]))'
    yield f'local run=assert(loadstring([====[{v._bind_host_controls(body)}]====],"BPM Sync"))'
    yield r"""
local B=require("aul2box")
local rid, scans, pcm = 0, 0, 0
local layer, rate, offset, position, speed, looping = 2, 120, 0, 0, 100, 0
local grid = {{start=0,tempo=120}}
local audio = {
    analyze_wav_beats=function(path,fps,track,mode)
        scans=scans+1
        assert(path=="beat.wav" and mode==1)
        return {bpm=rate,phase_sec=offset,duration_sec=8,support=.95}
    end
}
B.render.module=function(o,k) if k=="audio" then return audio end end
local function render(frame, opts, filter)
    rid=rid+1
    local o=__aul2_make_obj(frame,900,frame/60,15,false)
    o.framerate,o.frame_s,o.zoom,o.sx,o.sy,o.w,o.h = 60,6,1,1,1,128,128
    o.ox,o.oy,o.rz=0,0,0
    local getinfo=o.getinfo
    o.getinfo=function(k)
        if k=="rendering_id" then return rid end
        if k=="filter" then return filter end
        if k=="bpm_list" then return grid end
        if k=="layer_max" then return 3 end
        return getinfo(k)
    end
    o.getvalue=function(i,e,k)
        if i~=layer or e~="音声ファイル" then return end
        return ({["ファイル"]="beat.wav",["再生位置"]=position,
            ["再生速度"]=speed,["ループ再生"]=looping})[k]
    end
    o.getaudio=function(_,src,kind)
        if kind=="pcm" then return 2,48000,{pcm,-pcm} end
        return 0
    end
    local constants
    o.pixelshader=function(name,dst,src,c,blend,edge)
        assert(not constants and name=="ps_bpm_sync" and src=="object" and dst=="object")
        assert(blend=="copy" and edge=="clamp" and #c==20)
        for _,x in ipairs(c) do assert(x==x and math.abs(x)<math.huge) end
        constants=c
    end
    local env=setmetatable({obj=o},{__index=_G})
    setfenv(defaults,env)()
    for k,x in pairs(opts) do env[k]=x end
    setfenv(run,env)()
    return constants,o
end
for i=1,19 do
    local c=render(24,{bm_src=1,bm_bpm=120,bm_preset=i},1)
    assert(c and c[19]==1,"inactive preset "..i)
    if i>=12 then assert(c[17]==i-11 and c[18]==1) end
    assert(not render(24,{bm_src=1,bm_preset=i,bm_pstr=0},true),"zero strength "..i)
end
for i=1,8 do
    local c,o=render(24,{bm_src=1,bm_bpm=120,bm_preset=0,bm_pattern=i+1,bm_zoom=25})
    assert(c[17]==i and c[18]==1 and o.zoom==1.25 and c[5]==1)
end
assert(not render(24,{bm_src=1,bm_preset=14,bm_pattern=1}))
assert(not render(24,{bm_src=1,bm_preset=14,bm_mix=0}))
for div,beats in ipairs({1,2,4,8,16,12}) do
    local c=render(120,{bm_src=1,bm_bpm=120,bm_div=div-1,bm_off_ms=100,bm_preset=13})
    assert(c[19]==beats and c[18]==1,"division "..div)
end
grid={{start=0,tempo=120},{start=1,tempo=60}}
assert(render(114,{bm_src=3,bm_preset=13})[19]==3 and scans==0)
local auto={bm_preset=13}
position,rate,offset=1.125,240,.125
assert(render(3,auto)[19]==4 and scans==1)
assert(render(100,auto)[19]==4,"frozen media phase was extrapolated")
position,rate,offset=2.75,40,1.25
assert(render(214,auto)[19]==1,"slow tempo phase dropped")
position,rate,offset,speed,looping=7.75,120,0,-200,1
local selected={bm_preset=13,bm_src=4,bm_layer=layer,bm_off_ms=125}
assert(render(12,selected)[19]==0,"reverse offset and loop")
selected.bm_layer,selected.bm_off_ms=3,0
assert(render(114,selected)[19]==3,"missing layer fallback")
rate=0
assert(render(114,auto)[19]==3,"unmetered grid fallback")
grid={}
assert(render(114,auto)[19]==4,"single grid fallback")
local flux={bm_preset=13,bm_src=2}
assert(not render(0,flux),"first frame in silence")
pcm=.2
assert(render(1,flux)[19]==1,"first transient after silence")
assert(render(1,flux)[19]==1,"same frame double count")
return "BPM Sync passed: 4 languages, 19 presets, 8 patterns, 5 clocks, 6 divisions"
"""


def main():
    vm = v.LuaJITVM(v.find_luajit_dll(None))
    try:
        ok, message = vm.run("\n".join(program(section())), "bpm_sync")
        if not ok:
            raise RuntimeError(message)
        print(message)
    finally:
        vm.close()


if __name__ == "__main__":
    main()

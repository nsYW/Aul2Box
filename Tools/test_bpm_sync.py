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
    for control, start in (("preset", 20), ("pattern", 10)):
        options = re.search(rf"^--select@bm_{control}:(.*)$", body, re.M)[1].split(",")[1:]
        assert [int(x.rsplit("=", 1)[1]) for x in options] == list(range(start + 4))
        assert [x.split("=")[0] for x in options[-4:]] == [
            "4窓リレー", "主窓と裏拍コーナー", "列ごとにクローズアップ", "2色刷りローテーション"
        ]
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
        if path=="clock.mp4" then
            assert(track==0 and mode==1)
            return {bpm=164.950,phase_sec=.0979,duration_sec=20.367,support=.5439}
        end
        assert(path=="beat.wav" and mode==1)
        return {bpm=rate,phase_sec=offset,duration_sec=8,support=.95}
    end
}
B.render.module=function(o,k) if k=="audio" then return audio end end
local function render(frame, opts, filter, read_start)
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
    if read_start then o.frame_s=nil end
    o.getvalue=function(i,e,k)
        if i=="frame_s" then return 6 end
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
for i=1,23 do
    local c=render(24,{bm_src=1,bm_bpm=120,bm_preset=i},1)
    assert(c and c[19]==1,"inactive preset "..i)
    if i>=12 then assert(c[17]==i-11 and c[18]==1) end
    assert(not render(24,{bm_src=1,bm_preset=i,bm_pstr=0},true),"zero strength "..i)
end
for i=1,12 do
    local c,o=render(24,{bm_src=1,bm_bpm=120,bm_preset=0,bm_pattern=i+1,bm_zoom=25})
    assert(c[17]==i and c[18]==1 and o.zoom==1.25 and c[5]==1)
end
-- Some GfxCore builds return success for ps_bpm_sync but omit layouts 9-12.
-- Check both paths even when frame_s is only available via getvalue.
local fast=B.render.final_pixel
B.render.final_pixel=function() error("legacy native pattern renderer") end
for i=20,23 do
    local c=render(24,{bm_src=1,bm_bpm=120,bm_preset=i},true,true)
    assert(c and c[17]==i-11 and c[19]==1,"direct pattern "..i)
end
B.render.final_pixel=fast
-- At 120 BPM the test object starts 6 frames after beat zero.
-- Check both eight-step layouts and legacy two/nine-step timing across a wrap.
for _,beat in ipairs({0,1,4,8,17,18,19,24,71,72,73,18}) do
    for _,id in ipairs({12,13,20,21,22,23}) do
        local c=render(beat*30,{bm_src=1,bm_bpm=120,bm_preset=id,bm_off_ms=100})
        assert(c[19]==beat%72 and c[19]%9==beat%9 and c[19]%8==beat%8,"phase "..beat)
    end
end
for id=20,23 do
    local opt={bm_src=1,bm_bpm=120,bm_preset=id,bm_pstr=50,bm_mix=80}
    local a=render(24,opt)
    local b=render(39,opt)
    assert(a[17]==id-11 and a[18]==.4 and b[18]==.4,"held layout "..id)
    assert(a[16]==0 and b[16]==0 and a[15]==0 and b[15]==0,"no strobes")
    if id==21 then
        assert(a[20]==0 and b[20]==1,"offbeat corner")
    else
        assert(a[20]==1 and b[20]>0 and b[20]<.2,"on-beat accent")
    end
    opt.bm_mix=0
    assert(not render(24,opt),"zero pattern mix "..id)
    opt.bm_mix,opt.bm_pattern=100,1
    assert(not render(24,opt),"disabled pattern "..id)
    opt.bm_pattern=2
    assert(render(24,opt)[17]==1,"manual override "..id)
end
-- The offbeat follows the selected subdivision; outer motion stays on the beat.
local corner={bm_src=1,bm_bpm=120,bm_div=1,bm_off_ms=100,bm_preset=21,bm_zoom=25}
local on,camera=render(0,corner)
assert(on[20]==0 and camera.zoom==1.25)
assert(render(30,corner)[20]==1 and render(60,corner)[20]==0)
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
-- AviUtl2 再生範囲 / 移動無し regression: obj.getvalue(layer, effect, "再生位置")
-- returns static start offset while layerN.time advances with playback.
local function render_static_clock(frame, opts, mode_kind, spd, clip_start_f)
    rid=rid+1
    local o=__aul2_make_obj(frame,900,frame/60,15,false)
    o.framerate,o.frame_s,o.zoom,o.sx,o.sy,o.w,o.h = 60,0,1,1,1,128,128
    o.ox,o.oy,o.rz=0,0,0
    local getinfo=o.getinfo
    o.getinfo=function(k)
        if k=="rendering_id" then return rid end
        if k=="bpm_list" then return grid end
        if k=="layer_max" then return 3 end
        return getinfo(k)
    end
    local clip_t = (frame - (clip_start_f or 0)) / 60.0
    o.getvalue=function(a,b,c,t,sec)
        if a=="layer1.time" and mode_kind~="frame_origin" then return clip_t end
        if a=="layer1.frame_s" then return clip_start_f or 0 end
        local effect=mode_kind=="audio" and "音声ファイル" or "動画ファイル"
        if a~=1 or b~=effect then return end
        if c=="ファイル" then return mode_kind=="video" and "clock.mp4" or "beat.wav" end
        if c=="再生速度" then return spd or 100 end
        if c=="ループ再生" then return mode_kind=="subrange" and 1 or 0 end
        if c=="再生位置" then
            if mode_kind=="video" then
                return sec==-1 and 20.367 or 0
            elseif mode_kind=="subrange" then
                return "1.000,3.000,再生範囲,0"
            elseif mode_kind=="range_static" or mode_kind=="frame_origin" then
                if sec==-1 then return 8.0 end
                return 0.0
            elseif mode_kind=="fixed_static" or mode_kind=="audio" then
                return 1.0
            elseif mode_kind=="held_key" then
                -- A keyed hold looks static at the current and preceding frame.
                return math.max(0,(t or clip_t)-2)
            elseif mode_kind=="interpolated" then
                if sec==-1 then return 8.0 end
                return t ~= nil and t or clip_t
            end
        end
    end
    local constants
    o.pixelshader=function(name,dst,src,c) constants=c end
    local env=setmetatable({obj=o},{__index=_G})
    setfenv(defaults,env)()
    for k,x in pairs(opts) do env[k]=x end
    setfenv(run,env)()
    return constants,o
end
rate,offset=120,0
-- 120 BPM: 0.5s/beat -> at frame 0 (0.0s)=beat 0, frame 30 (0.5s)=beat 1, frame 60 (1.0s)=beat 2
assert(render_static_clock(0,{bm_preset=13},"range_static",100)[19]==0,"range_static f0")
assert(render_static_clock(30,{bm_preset=13},"range_static",100)[19]==1,"range_static f30")
assert(render_static_clock(60,{bm_preset=13},"range_static",100)[19]==2,"range_static f60")
-- 50% playback speed -> at frame 60 (1.0s), media is at 0.5s = beat 1
assert(render_static_clock(60,{bm_preset=13},"range_static",50)[19]==1,"range_static 50% speed")
-- 移動無し with start offset 1.0s -> at frame 30 (0.5s), media is at 1.5s = beat 3
assert(render_static_clock(30,{bm_preset=13},"fixed_static",100)[19]==3,"fixed_static offset+time")
-- Already-interpolated trackbar must NOT double-count clip_t
assert(render_static_clock(60,{bm_preset=13},"interpolated",100)[19]==2,"interpolated no double count")
-- Explicit speed=0 stays frozen at start offset
assert(render_static_clock(60,{bm_preset=13},"fixed_static",0)[19]==2,"speed=0 stays frozen")
-- Keep a split pattern active so the actual flip flag is readable even on
-- unflipped frames where the default preset could skip its shader entirely.
local flip={bm_preset=1,bm_pattern=2}
for _,hit in ipairs({{0,-1},{5,-1},{6,0},{27,0},{28,1},{50,2},{72,3},{6,0},{28,1}}) do
    local c=render_static_clock(120+hit[1],flip,"video",100,120)
    assert(c and c[3]==hit[2]%2 and c[19]==hit[2]%72,"video flip frame "..hit[1])
end
local clock={bm_preset=13,bm_src=4,bm_layer=1}
assert(render_static_clock(180,clock,"frame_origin",50,120)[19]==1,"source frame origin")
assert(render_static_clock(150,clock,"audio",100,120)[19]==3,"selected audio offset")
assert(render_static_clock(60,clock,"held_key",100)[19]==0,"hold before moving key")
-- At t=2.0 the subrange [1,3) wraps to 1.0. A 125ms delay must sample
-- 2.875 in the previous cycle, not 0.875 in the surrounding source file.
local _,clip=render_static_clock(120,clock,"subrange",100)
assert(B.media_tempo(clip,2,1,2)==2 and B.media_tempo(clip,2,1,1.875)==5.75,"range delay")
audio.media_audio_at=function(path,pos,track,ratio)
    assert(path=="beat.wav" and track==0)
    return {ok=1,rms=.2,sample_at=pos}
end
local sample=B.media_audio(clip,2,1,1.875)
assert(sample.sample_at==2.875 and sample.beat_position==5.75,"audio and beat must wrap together")
local _,rev=render_static_clock(30,clock,"subrange",-100)
assert(B.media_tempo(rev,2,1,.5)==5,"reverse playback from trimmed end")
return "BPM Sync passed: 4 languages, 23 presets, 12 patterns, 5 clocks, 6 divisions + static-range clock"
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

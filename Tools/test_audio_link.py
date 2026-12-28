"""Offline LuaJIT coverage for bus-free, render-local AudioKit signals."""

from pathlib import Path

import verify_all as v


SCRIPT = Path(__file__).resolve().parents[1] / "Script"


def program():
    yield v._build_mock_host_lua(SCRIPT)
    lib = (SCRIPT / "aul2box.lua").read_text(encoding="utf8")
    yield f'package.preload.aul2box=assert(loadstring([====[{lib}]====]))'
    yield "local panels={}"
    for filename, effects in {
        "Audio.anm2": ("音リアクト", "音声バス"),
        "Light.anm2": ("光刃",),
        "Particle.anm2": ("粒子本体", "変色と音"),
        "Model3D.obj2": ("3Dモデル", "基本3D立体", "立体モデル"),
    }.items():
        path = SCRIPT / "[Aul2Box_Pack]" / ("@Aul2Box_" + filename)
        bodies = dict(v.split_bundle(path.read_text(encoding="utf8"), path.stem))
        for effect in effects:
            body = bodies[effect]
            init, _ = v._parse_header_bindings(body, 0)
            yield f'panels["{effect}"]={{assert(loadstring([====[{init}]====])),'
            yield f'assert(loadstring([====[{v._bind_host_controls(body)}]====],"{effect}"))}}'
    yield r"""
local B=require("aul2box")
local o=__aul2_make_obj(15,90,.5,3,false)
o.scene_id,o.frame_s,o.framerate=440,15,30
local rid,calls,samples,pcm,filters,pitches=101,0,0,0,0,0
local pos,speed,loop=2.25,100,0
local getinfo=o.getinfo
o.getinfo=function(key)
    if key=="rendering_id" then return rid end
    if key=="layer_max" then return 4 end
    if key=="bpm" then return 120,4,0 end
    return getinfo(key)
end
o.getvalue=function(layer,effect,k)
    if layer~=2 or effect~="音声ファイル" then return end
    return ({["ファイル"]="music.wav", ["トラック"]=2, ["再生位置"]=pos,
              ["再生速度"]=speed, ["ループ再生"]=loop})[k]
end
o.getaudio=function(_,src,kind,n)
    assert(src=="audiobuffer")
    if kind~="pcm" then return 0 end
    pcm=pcm+1
    return 2,48000,{1000,-1000}
end
local am={
    analyze_wav_beats=function(path,fps,track,mode)
        assert(path=="music.wav" and track==1 and mode==1)
        calls=calls+1
        return {bpm=120,phase_sec=.25,support=.8,duration_sec=10}
    end,
    media_audio_at=function(path,t,track,ratio)
        assert(path=="music.wav" and track==1 and t>=0 and t<10 and ratio==speed/100)
        samples=samples+1
        return {ok=1,kick=.9,snare=.1,hat=.2,beat=1,onset=.8,downbeat=.7,beat_in_bar=1,
                rms=.1,bass=.8,mid=.2,treble=.1,key_root=9,key_minor=1,beat_index=4}
    end,
    frame_band_rms=function(raw,sr,band,n,mode)
        assert(n==2 and raw[1]==1000)
        if mode==2 then
            pitches=pitches+1
            return .1,.2,{.1,-.1},440
        end
        filters=filters+1
        return .05*band
    end
}
local original=B.render.module
B.render.module=function(host,key)
    if key=="audio" then return am end
    return original(host,key)
end
local function run(name,options)
    local env=setmetatable({obj=o},{__index=_G})
    setfenv(panels[name][1],env)()
    for key,value in pairs(options) do env[key]=value end
    setfenv(panels[name][2],env)()
end
assert(B.frame_audio_level(o,0)==0 and calls==0 and pcm==0)
assert(B.frame_audio_level(o,5,1)==1 and calls==0)
for i,v in ipairs({1,.9,.1,.2,.8,.7,0}) do
    assert(B.frame_audio_level(o,i+4)==v,"signal "..i)
end
assert(B.frame_audio_level(o,2,2,2)==.8)
assert(calls==1 and samples==1 and pcm==0)
assert(math.abs(B.frame_audio_level(o,4)-.6)<1e-6)
assert(math.abs(B.frame_audio_level(o,4)-.6)<1e-6 and filters==1)
assert(math.abs(B.frame_audio_level(o,12)*127-69)<1e-6)
assert(B.audio("level",o,6)==.9 and B.audio("tempo",o,0)==4)
local m=B.audio("media",o,0,nil,nil,true)
assert(m.note=="A4" and m.scale=="A minor" and m.beat_position==4 and m.bar_index==1)
assert(math.abs(m.loudness_dbfs+20)<1e-6 and pitches==1 and pcm==1)
o.sx=1
run("音リアクト",{band_mode=4,audio_signal=6})
assert(o.sx>1)
run("音声バス",{bus_ch=5,pub_on=1})
local bus=_G._AUL2_BUS.audio[5]
assert(bus.note=="A4" and bus.kick==.9 and bus.downbeat==.7)
assert(pitches==1 and calls==1 and samples==1 and pcm==1)
local gain
o.pixelshader=function(_,_,_,constants) gain=constants end
run("光刃",{audio_signal=8,audio_gain=100,en_expand=0})
assert(gain)
local loud=gain
run("光刃",{audio_signal=0,en_expand=0})
local boosted=false
for i=1,#gain do
    if gain[i]>0 and math.abs(loud[i]-1.2*gain[i])<1e-6 then boosted=true end
end
assert(boosted and samples==1)
speed,loop,pos,rid=-200,1,.1,102
local back=B.media_audio(o,0,nil,1.25)
assert(math.abs(back.position_sec-9.6)<1e-6 and calls==2 and samples==2)
assert(not B.media_audio(o,2,3))
rid=103
o.getvalue=function() end
assert(B.frame_audio_level(o,6)==0 and B.frame_audio_level(o,10)==0)
return "Audio link passed: render cache, mix, tempo, drums, pitch, bus, light, reverse loop and cuts"
"""


def main():
    vm = v.LuaJITVM(v.find_luajit_dll(None))
    try:
        ok, message = vm.run("\n".join(program()), "audio_link")
        if not ok:
            raise RuntimeError(message)
        print(message)
    finally:
        vm.close()


if __name__ == "__main__":
    main()

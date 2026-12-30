"""Check Script2 visibility rules and trace reads in each reachable menu/check state.

An unobserved read is a review hint, not proof of a broken control. External assets,
native modules, time and numeric thresholds can all gate a read. A read does not
prove that its value contributes to a rendered frame either.
"""

import argparse
import csv
import operator
import re
from collections import Counter, defaultdict
from pathlib import Path

from verify_all import (
    SCRIPT2_EXTS,
    LuaJITVM,
    _build_mock_host_lua,
    _parse_header_bindings,
    find_luajit_dll,
    split_bundle,
)

ROOT = Path(__file__).resolve().parents[1] / "Script"
COMPARE = {"==": operator.eq, "~=": operator.ne, ">": operator.gt, "<": operator.lt}
DIRECTIVE = re.compile(r"^--(\w+)@(\w+)(?::(.*))?$")
NUMBERED = re.compile(r"^--((track|check)\d+):")
RULE = re.compile(r"(\w+)(==|~=|>|<)(-?\d+)")


class Header:
    def __init__(self, body):
        self.kinds = {}
        self.parents = {}
        self.rules = defaultdict(list)
        self.invalid = []
        self.domains = {"filter": [0, 1], "input": [0, 1, 2, 3], "output": [0, 1, 2, 3]}
        self.booleans = set()
        group = None
        for line in body.splitlines():
            if line.startswith("--group"):
                group = None
            # Numbered ExEdit fields are valid hide targets. Runtime reads
            # go through obj.trackN/obj.checkN, outside the named-value tracer.
            numbered = NUMBERED.match(line)
            if numbered:
                self.kinds[numbered[1]] = numbered[2]
                continue
            match = DIRECTIVE.fullmatch(line)
            if not match:
                continue
            kind, name, arg = match.groups()
            if kind == "hide":
                if not arg:
                    self.rules[name].append(None)
                elif rule := RULE.fullmatch(arg):
                    if rule[1] not in self.domains:
                        self.invalid.append((name, "unknown or forward source " + rule[1]))
                    self.rules[name].append((rule[1], rule[2], int(rule[3])))
                else:
                    self.invalid.append((name, arg))
                continue
            self.kinds[name] = kind
            if kind == "group":
                group = name
            elif kind != "separator":
                self.parents[name] = group
            if kind == "select":
                choices = [int(part.rsplit("=", 1)[1]) for part in arg.split(",")]
                self.domains[name] = list(dict.fromkeys(choices))
            elif kind in ("check", "checksection"):
                default = arg.split(",")[-1]
                if default in ("true", "false"):
                    self.booleans.add(name)
                on = int(default in ("1", "true"))
                self.domains[name] = [on, 1 - on] + ([2] if kind == "checksection" else [])
            elif kind in ("file", "folder"):
                self.domains[name] = [0, 1]
        for name in self.rules:
            if name not in self.kinds:
                self.invalid.append((name, "undeclared target"))

    def constraints(self, name):
        """Allowed values per selector after applying all hide rules for one item."""
        allowed = {}
        for rule in self.rules.get(name, ()):
            if not rule:
                return None
            key, op, val = rule
            candidates = allowed.get(key, self.domains.get(key, []))
            allowed[key] = [x for x in candidates if not COMPARE[op](x, val)]
        return allowed

    def visible(self, name, state):
        return all(rule and not COMPARE[rule[1]](state.get(rule[0], 0), rule[2])
                   for rule in self.rules.get(name, ()))

    def findings(self):
        for name, detail in self.invalid:
            yield "invalid", name, detail
        for name, parent in self.parents.items():
            own = self.constraints(name)
            if own is None:
                continue
            if not all(own.values()):
                yield "unreachable", name, repr(own)
            for key in own:
                source = self.constraints(key)
                if source is None or any(
                    set(own.get(k, self.domains.get(k, ()))) - set(values) for k, values in (source or {}).items()
                ):
                    yield "hidden-source", name, key
            # In AviUtl2 hiding a group ends the group. Its children remain visible.
            if not parent:
                continue
            for rule in self.rules.get(parent, ()):
                if rule:
                    key, op, val = rule
                    if not any(COMPARE[op](x, val) for x in own.get(key, self.domains.get(key, []))):
                        continue
                yield "outside-group", name, parent + " " + ("".join(map(str, rule)) if rule else "hidden")

    def cases(self):
        """Vary one menu or checkbox at a time, also reaching nested selectors."""
        roots = {()}
        for name, parent in self.parents.items():
            pending = [name]
            seen = set()
            state = {}
            while pending:
                child = pending.pop()
                if not child or child in seen:
                    continue
                seen.add(child)
                pending.append(self.parents.get(child))
                for key, vals in (self.constraints(child) or {}).items():
                    if vals and self.kinds.get(key) in ("select", "check", "checksection"):
                        if state.get(key, self.domains[key][0]) not in vals:
                            state[key] = vals[0]
                        pending.append(key)
            roots.add(tuple(sorted(state.items())))
        defaults = {k: vals[0] for k, vals in self.domains.items()}
        cases = set(roots)
        for root in roots:
            state = dict(defaults, **dict(root))
            for key in self.parents:
                if self.kinds[key] not in ("check", "checksection", "select") or not self.visible(key, state):
                    continue
                for val in self.domains[key]:
                    overrides = dict(root)
                    overrides[key] = val
                    cases.add(tuple(sorted((k, v) for k, v in overrides.items() if v != defaults[k])))
        for case in sorted(cases):
            lua = ",".join(f"{k}={str(bool(v)).lower() if k in self.booleans else v}" for k, v in case)
            yield dict(defaults, **dict(case)), lua


# Supplemental probes use real script branches and simulated inputs. Keep these
# separate from ordinary menu states so native/file-dependent reads are identifiable.
EXTRA = {
    "レンズボケ": [f"lb_preset=1,df_focal={z},df_fog=40" for z in (2500, -2500, 300)],
    "文字グリッチ": ["progress=15,auto_dur=2"],
    "巻物と渦3D": ["sv_prog=12,sv_ang=165", "sv_prog=45,sv_rad=5"],
    "カード折紙": ["cf_prog=12", "cf_ang=180"],
    "シネマ調色": ["cc_preset=1,fx_grain=50"],
    "UI基本図形": ['ui_txt="A"'],
    "テーブル罫線": ["tb_pins=2"],
    "造形図形": ["sg_mode=4,card_custom=1,sg_rot=180", "sg_mode=4,card_custom=1,sg_rot=180,card_bimg_use=1"],
    "レンズ歪み": ["ca_str=4"],
    "光学波紋": ["ow_mode=3,ow_sc_cnt=3"],
    "3Dリボン": ["twist_deg=60"],
    "Trackingライン": ["tl_extra=1"],
    "パスと曲線": ["family_mode=2,tl_extra=1"],
    "ランダムフィルタ": ["rf_th1=0,rf_th2=0", "rf_preset=1,rf_th1=0,rf_th2=0"],
}
FIXTURES = {
    "3DLUT": ["lut_submode=4,lut_ref_img_use=1,lut_ref_img_layer=3"],
    "シネマ調色": ["cc_preset=1,fx_lut_mode=6,fx_lut_layer=3"],
    "多帯域融合": ['mb_file="bg.png",mb_layer=3'],
    "寿命と表裏": ["", "ls_two=1,ls_bimg_use=1,ls_bimg_layer=3"],
    "立体モデル": ["family_mode=0,fmt_mode=2,sync_cam=0,render_style=0,res_w=64,res_h=64"],
    "動感ブラー": ["mb_preset=3,ab_chroma=110"],
    "螺旋カメラ": ['cam_mode=2,vmd_file="fixture.vmd"'],
    "旧画像処理": [f"cv_kind={i},cv_legacy=1" for i in range(10)],
    "カメラ材質情報": ["ci_mode=1"],
    "減色と形態": ["quant_algo=2,km_classic=1,km_replay=1", "quant_algo=3"],
    "燃焼と溶解": ["bm_mode=2", 'bn_file="mask.png",film_file="mask.png",bn_layer=4,film_layer=4'],
    "高度合成": [""],
    "レンズボケ": ['lb_preset=3,dm_source=3,dm_file="depth.png",dm_file_layer=4,dm_slot=1'],
    "光学波紋": [""],
    "色彩スコープ": [""],
    "流体反応": ["fl_solver=0,fl_paired=1"],
    "流体と波紋": ["fl_use_gpu=1,fl_paired=1", "fl_use_gpu=0"],
    "3Dモデル": ["fmt_mode=2,sync_cam=0,render_style=0,res_w=64,res_h=64"],
    "基本3D立体": ["prim_kind=0,wireframe=0,res_w=64,res_h=64"],
    "影とリム光": ["sh_mode=8,ko_role=1"],
    "背景差分抜": ["bd_ref=0,bd_recap=1"],
    "質感トゥーン": ['tt_pat=4,tt_band_slots="1,2"', 'tt_pat=6,tt_img1="tone.png",tt_layer1=3'],
    "アートスタイル": ['family_mode=4,tt_pat=4,tt_band_slots="1,2"', 'family_mode=4,tt_pat=6,tt_img1="tone.png"'],
    "発生パス": ["ep_wpn=2"],
    "集結と引力": ["at_wpn=2,at_tour=1"],
    "粒子出力": ["", "po_effect_id=8"],
    "粒子分裂": [f"ps_mode={i}" for i in range(3)],
    "粒子本体": [f'p_defer=0,g_collide=1,g_steps=2,g_history={mode}' for mode in range(4)],
    "粒子素材": [f'pm_type={i},pm_vid="fixture.avi"' for i in range(6)],
    "粒子衛星": ["sat_teth=1"],
    "粒子時間場": [f"pt_mode={i}" for i in range(3)],
    "立体文字": ["render_mode=2"],
    "共有バッファ": ['bf_layer1=4,bf_layer2=5,bf_layer3=6,bf_file2="second.png",bf_file3="third.png"'] + [f'bf_op=8,bf_direct={mode},bf_src1=1,bf_file1="input.png",bf_layer2=1,bf_layer3=2'
                   for mode in (1,8,10)] + ['bf_op=8,bf_direct=10,bf_src1=1,bf_file1="a.png",bf_src2=1,bf_file2="b.png",bf_src3=1,bf_file3="c.png"'],
    "TA空間場": ["tas_cat=3,tf_offset=1000", "tas_cat=3,tf_offset=-1000"],
    "音声パネル": ["filter=0,band_mode=4", "filter=1,filter_pub_on=1,filter_beat_bpm_sync=1", "filter=1,filter_pub_on=1,filter_bpm_source=1"],
    "音リアクト": ["", "thresh=0,sens=10"],
    "レイヤ連結線": [""],
    "画像入出力": ['io_op=1,io_dir="frames",io_ext=1', 'io_en=1,io_op=3,io_out="fixture.bmp",io_tgtf=15',
                 'io_en=1,io_op=4,io_out="fixture.jpg",io_smod=1,io_tgtf=15',
                 'io_en=1,io_op=2,io_out="fixture.png",io_tgtf=15'],
    "スロット切替": ['sl_dir="frames",sl_mode=1'],
    "可変動画": ['vm_file="fixture.avi"', 'vm_file="fixture001.png",vm_src=1,vm_intg=0,vm_load=1'],
    "ColorIO_ACES": ['send_scopes=true,lut_file="fixture.cube"'],
    "Mesh3D_HardwarePBR": ['model_type=5,model_file="fixture.obj",sync_camera=false,override_mat=true', "sync_camera=true,host_mesh=true"],
    "ParticleFX_GPU": [f"vol_mode={i}" for i in range(4)],
    "CompKit_ProFX": [f"comp_mode={i}" for i in range(8)],
    "TextVec_Motion": [f"vec_mode={i}" for i in range(3)],
    "SmartFX_NeuralFX": [f"ai_mode={i}" for i in range(3)],
    "PerfOpt_ProfilerHUD": [""],
}

TRACE = """
io.open=function() return nil end
local native = {}
for _,name in ipairs({"pbr_scene_create","pbr_add_light","pbr_set_camera","pbr_set_ibl_sh","pbr_add_mesh",
    "color_transfer_wasserstein","lut3d_export_strip","pbr_set_material","pbr_add_primitive","pbr_render","destroy","kmeans_oklab","classic_filter","canny_edges_2d",
    "vmd_load","palette_quantize","fluid_create","fluid_inject","fluid_export_rgba"}) do
    native[name]=function() return 1 end
end
native.vmd_get_camera=function() return {x=0,y=1,z=0,dist=3,rx=0,ry=0,rz=0,fov=40} end
native.dir_list=function() return {"a.png","b.png","c.png"} end
native.load_image_wic=function() return true,32,48 end
native.save_png=function() return true end
native.fluid_step_frame=function(_,frame) return frame end
native.ccl_label=function()
    return {num_labels=2,bboxes={0,0,0,0,1,0,1,0},labels={1,2}}
end
native.glyph_extract=function()
    local points={0,0,10,18,20,0}
    return {num_contours=1,contours={points},vertices=points,indices={0,1,2},width=24}
end
function setup(obj, B, profile)
    local bridge=__aul2_make_obj(19,60,.5,2,false).module
    obj.module=function(name)
        if name=="aul2box_core" then return native end
        if name=="ParticleFX" and profile=="particle" then
            return {get_capabilities=function() return {has_particle_field=1,has_getcolor_grid=1} end,
                prepare_particles=function() return 0 end}
        end
        return bridge(name)
    end
    local gv,info=obj.getvalue,obj.getinfo
    obj.getvalue=function(k,t,...)
        if k=="x" then return (t or .5)*350 end
        return gv(k,t,...)
    end
    obj.getinfo=function(k)
        if k=="saving" and profile=="export" then return true end
        return info(k)
    end
    if profile=="entry" or profile=="staggered-entry" then
        -- The default probe at 0.5 s is already past short entry effects.
        obj.frame,obj.originframe,obj.time=3,3,0.1
        if profile=="staggered-entry" then obj.track1=0 end
    elseif profile=="camera" then
        local prev=obj.getoption
        obj.getoption=function(key,...)
            if key=="camera_mode" then return 2 end
            if key=="camera_param" then return {x=300,y=250,z=-900,tx=0,ty=0,tz=0} end
            if prev then return prev(key,...) end
        end
    elseif profile=="audio" then
        -- Supply one audible beat after silence. The actual MIR source is
        -- tested independently in test_audio_link and test_audio_mir.
        B.frame_audio_level=function(o) return o.frame==14 and 0 or .8 end
        -- Tests can switch audio inputs without moving the playhead.
        _G._AU2_AUDIO_REACT=nil
        obj.getaudio=function(_,_,kind,count)
            local samples={}
            for i=1,math.min(count or 256,8192) do
                local v=kind=="pcm" and math.floor(math.sin(i*.17)*18000) or (95+45*math.cos(i*.17))
                samples[i]=obj.frame==14 and 0 or v
            end
            return #samples,48000,samples
        end
    elseif profile=="nodes" then
        obj.setfont=function() end
        local key=tostring(obj.layer or 0)..":"..tostring(obj.effect_id or 1)
        local previous=B.bus.stamp_render({pts={{-32,18,0}}},obj)
        _G._AUL2_BUS.nodes3d={previous}
        _G._AUL2_BUS.indv_nodes={[key]=previous}
        obj.index,obj.num=1,2
    elseif profile=="layers" then
        -- A fully opaque test image leaves no glyphs after inverting alpha.
        local ffi=require("ffi")
        local src,w,h=obj.getpixeldata()
        local pixels=ffi.new("uint8_t[?]",w*h*4)
        ffi.copy(pixels,src,w*h*4)
        for i=0,w*h-1 do pixels[4*i+3]=128 end
        obj.getpixeldata=function() return pixels,w,h end
    end
    B.core=function() return native end
    B.native=B.core
    B.has_gpu_native=function() return true end
    if profile=="particle" then
        assert(B.register_particle("effect",8,function() end))
        setfenv(emit,setmetatable({obj=obj,p_defer=1},{__index=_G}))()
        assert(_G._AUL2_BUS.particle_pipe[obj.id],"no emitter data")
    elseif profile=="material" then
        _G._AUL2_BUS.material_info={[1]={matches=function() return true end,
            diff=1,ambient=1,spec=1,shin=1,metal=1,rough=1,colors={0xffffff}}}
    elseif profile=="layers" then
        _G._AUL2_BUS.buffers={}
        for i=1,2 do
            _G._AUL2_BUS.buffers[B.bus.render_key(obj,i)]=B.bus.stamp_render({
                name="cache:pattern"..i,valid=true,w=obj.w,h=obj.h},obj)
        end
        _G._AUL2_BUS.knockout={{x=2,y=3,w=obj.w,h=obj.h,valid=true}}
        local id=tostring(obj.scene_id or 0).."_"..tostring(obj.effect_id or obj.layer or 0)
        _G._AUL2_BUS.bgdiff={[id]={w=obj.w,h=obj.h,valid=true,cap_frame=0,tick=1}}
    end
end
function prepare(body, init)
    script=assert(loadstring(body))
    defaults=assert(loadstring(init))
end
function trace(options, profile, phase)
    local obj=__aul2_make_obj(15,60,.5,2,false)
    if phase then
        obj.frame,obj.time=math.floor(60*phase),phase*2
        local prior=obj.getvalue
        obj.getvalue=function(key,...)
            if key=="scenechange" then return phase end
            return prior(key,...)
        end
    end
    _G._AUL2_BUS={}
    _G.obj=obj
    local values=setmetatable({obj=obj},{__index=_G})
    setfenv(defaults,values)()
    for k,v in pairs(options) do values[k]=v end
    local reads={}
    local env=setmetatable({obj=obj},{__index=function(_,key)
        if rawget(values,key)~=nil then reads[key]=true end
        return values[key]
    end})
    local B=require("aul2box")
    local core,gpu,alias,level=B.core,B.has_gpu_native,B.native,B.frame_audio_level
    local ok,err=pcall(function()
        if profile then setup(obj,B,profile) end
        if options.filter ~= nil then
            local getinfo=obj.getinfo
            obj.getinfo=function(key,...)
                if key=="filter" then return options.filter==1 end
                return getinfo(key,...)
            end
        end
        if profile=="audio" then
            -- Onset detection requires a preceding spectrum, independent of BPM.
            obj.frame,obj.time=14,14/30
            setfenv(script,env)()
            obj.frame,obj.time=15,.5
            reads={}
        end
        setfenv(script,env)()
    end)
    B.core,B.has_gpu_native,B.native,B.frame_audio_level=core,gpu,alias,level
    if profile=="particle" then B.register_particle("effect",8,nil) end
    if B.opt then B.opt.trace_audit_stop() end
    if not ok then error(err) end
    local keys={}
    for key in pairs(reads) do keys[#keys+1]=key end
    return table.concat(keys,",")
end
return "ok"
"""


def quote(text):
    eq = "===="
    while "]" + eq + "]" in text:
        eq += "="
    return "[" + eq + "[\n" + text + "\n]" + eq + "]"


class Tracer:
    def __init__(self, dll):
        path = find_luajit_dll(dll)
        if not path:
            raise SystemExit("LuaJIT was not found. Supply --dll or run --static.")
        self.vm = LuaJITVM(path)
        core = (ROOT / "aul2box.lua").read_text(encoding="utf-8-sig")
        self.run(_build_mock_host_lua(ROOT) + '\npackage.preload["aul2box"]=assert(loadstring(' + quote(core) + "))\n" + TRACE)
        emitter = next(body for _, title, body in sections() if title == "粒子本体")
        init, _ = _parse_header_bindings(emitter, 0)
        self.run("emit=assert(loadstring(" + quote(init + "\np_defer=1\n" + emitter) + "))\nreturn 'ok'")

    def run(self, code):
        ok, msg = self.vm.run(code)
        if not ok:
            raise RuntimeError(msg)
        return msg

    def prepare(self, body):
        body = "\n".join(line for line in body.splitlines() if not line.startswith("@"))
        init, _ = _parse_header_bindings(body, 0)
        self.run("prepare(" + quote(body) + "," + quote(init) + ")\nreturn 'ok'")

    def trace(self, options, profile=None, phase=None):
        arg = f'"{profile}"' if profile else "nil"
        ok, msg = self.vm.run("return trace({" + options + "}," + arg + "," + (str(phase) if phase else "nil") + ")")
        return (set(msg.split(",")), "") if ok else (set(), msg[:250])


def sections():
    for path in sorted(ROOT.rglob("*")):
        if path.suffix.lower() in SCRIPT2_EXTS:
            for title, body in split_bundle(path.read_text(encoding="utf-8-sig"), path.stem):
                yield path.relative_to(ROOT), title, body


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--report", type=Path, help="Create a CSV with findings and per-state read hints")
    parser.add_argument("--static", action="store_true", help="Skip the LuaJIT runtime")
    parser.add_argument("--dll", type=Path, help="Path to luaJIT.dll")
    parser.add_argument("--require-reads", action="store_true", help="Fail if a declared control was never observed")
    args = parser.parse_args()
    if args.static and args.require_reads:
        parser.error("--require-reads needs LuaJIT")
    tracer = None if args.static else Tracer(args.dll)
    try:
        stats, rows = audit(tracer)
    finally:
        if tracer:
            tracer.vm.close()
    if args.report:
        with args.report.open("x", encoding="utf-8-sig", newline="") as stream:
            writer = csv.writer(stream)
            writer.writerow(("script", "entry", "kind", "controls", "detail"))
            writer.writerows(rows)
    print(" ".join(f"{key}={val}" for key, val in stats.items()))
    errors = {"invalid", "unreachable", "outside-group", "hidden-source", "errors"}
    if args.require_reads:
        errors.add("never-observed")
    return int(any(stats[key] for key in errors))


def audit(tracer):
    stats = Counter()
    rows = []
    for path, title, body in sections():
        header = Header(body)
        stats["entries"] += 1
        stats["controls"] += len(header.parents)
        for kind, key, detail in header.findings():
            stats[kind] += 1
            rows.append((path, title, kind, key, detail))
        if tracer:
            profile = "native"
            if path.name == "@Aul2Box_Particle.anm2":
                profile = "particle"
            elif path.name == "@ExEdit_Plus.anm2" and title.endswith("登場"):
                profile = "staggered-entry" if title == "ランダム間隔で落ちながら登場" else "entry"
            elif title in ("音リアクト","音声パネル"):
                profile = "audio"
            elif title in ("立体モデル","基本3D立体"):
                profile = "camera"
            elif title == "レイヤ連結線":
                profile = "nodes"
            elif title == "PerfOpt_ProfilerHUD":
                profile = "export"
            elif title == "カメラ材質情報":
                profile = "material"
            elif title in ("高度合成", "光学波紋", "色彩スコープ", "レンズボケ", "影とリム光", "背景差分抜", "質感トゥーン", "アートスタイル"):
                profile = "layers"
            fixture_cases = FIXTURES.get(title, [""] if profile == "particle" else [])
            if profile in ("entry", "staggered-entry"):
                fixture_cases = [f"ease_mode={mode}" for mode in header.domains["ease_mode"]]
            tracer.prepare(body)
            observed = set()
            for state, options in header.cases():
                stats["states"] += 1
                reads, error = tracer.trace(options)
                if error:
                    stats["errors"] += 1
                    rows.append((path, title, "error", options, error))
                    continue
                observed.update(reads)
                missing = [k for k in header.parents if k not in reads and header.visible(k, state)]
                if not missing:
                    continue
                # Retry this exact selection with dependencies and non-default
                # numeric inputs. Changing the mode here would mask UI errors.
                probes = EXTRA.get(title, []) + fixture_cases
                params = set()
                for probe in probes:
                    parts = re.split(r",(?=\w+=)", probe)
                    values = {k: v for k, _, v in (part.partition("=") for part in parts)
                              if header.kinds.get(k) in ("track", "file", "folder", "string", "text")}
                    params.add(tuple(sorted(values.items())))
                # Back and elastic presets can land outside the visible interval
                # at the default probe. Keep the selected curve and move time only.
                if "ease_pick=" in options:
                    for phase in (.18,.47,.77,.91):
                        if not missing:
                            break
                        overrides = [k+"="+str(100*phase) for k in header.parents
                                     if k.endswith("_prog") and header.kinds[k]=="track" and header.visible(k,state)]
                        setup = ",".join(overrides+[options])
                        retry,error=tracer.trace(setup,phase=phase)
                        stats["phase-retries"] += 1
                        if error:
                            stats["errors"] += 1
                            rows.append((path,title,"error",setup,error))
                        else:
                            missing = [k for k in missing if k not in retry]
                for pairs in sorted(params):
                    if not missing:
                        break
                    values = dict(pairs)
                    setup = ",".join([f"{k}={v}" for k, v in values.items()] + ([options] if options else []))
                    retry, error = tracer.trace(setup, profile if fixture_cases else None)
                    stats["same-mode-retries"] += 1
                    if error:
                        stats["errors"] += 1
                        rows.append((path, title, "error", setup, error))
                    else:
                        missing = [k for k in missing if k not in retry]
                if missing:
                    stats["review-states"] += 1
                    rows.append((path, title, "visible-unread", ",".join(missing), options))
            absent = header.parents.keys() - observed
            stats["ordinary-reads"] += len(header.parents) - len(absent)
            for mode, cases in [(None, EXTRA.get(title, [])), (profile, fixture_cases)]:
                kind = "fixture" if mode else "extra"
                for options in cases:
                    if not absent:
                        break
                    stats[kind + "-states"] += 1
                    reads, error = tracer.trace(options, mode)
                    if error:
                        stats["errors"] += 1
                        rows.append((path, title, "error", options, error))
                        continue
                    new = reads & absent
                    if new:
                        stats[kind + "-reads"] += len(new)
                        rows.append((path, title, kind + "-read", ",".join(sorted(new)), options))
                        absent.difference_update(new)
            stats["never-observed"] += len(absent)
            if absent:
                rows.append((path, title, "never-observed", ",".join(sorted(absent)), ""))
    return stats, rows


if __name__ == "__main__":
    raise SystemExit(main())

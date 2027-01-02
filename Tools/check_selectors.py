"""Exercise declared Script2 menu choices and record whether each variable was actually read."""

import argparse
import csv
import re
from collections import Counter, defaultdict
from pathlib import Path

from audit_controls import Header
from verify_all import (
    SCRIPT2_EXTS,
    LuaJITVM,
    _build_mock_host_lua,
    _parse_header_bindings,
    find_luajit_dll,
    split_bundle,
)

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("report", type=Path)
parser.add_argument("--checks", action="store_true", help="Also exercise both states of default-on checkboxes")
args = parser.parse_args()
root = Path(__file__).resolve().parents[1] / "Script"


def read(p):
    return p.read_text(encoding="utf-8-sig")


N = {}
for p in sorted(root.rglob("*")):
    if p.suffix.lower() in SCRIPT2_EXTS:
        for title, source in split_bundle(read(p), p.stem):
            N[len(N) + 1] = (p.relative_to(root), title, 0, source)
vm = LuaJITVM(find_luajit_dll(None))


def quote(s):
    k = "===="
    while "]" + k + "]" in s:
        k += "="
    return "[" + k + "[\n" + s + "\n]" + k + "]"


def must(s):
    ok, msg = vm.run(s)
    if not ok:
        raise RuntimeError(msg)
    return msg


preload_entries = [(m.stem, m) for m in sorted(root.glob("*.lua"))]
pack_dir = root / "[Aul2Box_Pack]"
if pack_dir.is_dir():
    preload_entries.extend((m.stem, m) for m in sorted(pack_dir.glob("*.lua")))
lib_dir = root / "aul2_lib"
if lib_dir.is_dir():
    preload_entries.extend((f"aul2_lib.{m.stem}", m) for m in sorted(lib_dir.glob("*.lua")))
preload_mods = "\n".join(
    f'package.preload["{mod_key}"]=assert(loadstring(' + quote(read(m)) + f', "@{m.relative_to(root).as_posix()}"))'
    for mod_key, m in preload_entries
)
must(_build_mock_host_lua(root) + "\n" + preload_mods + '\nreturn "ok"')
must(r"""
io.open=function() return nil end
function prepare(src,pre,id)
  testfn=assert(loadstring(src,"@selector-"..id))
  initialize=assert(loadstring(pre,"@defaults-"..id))
end
function testcase(key,val,extra,profile)
  local obj=__aul2_make_obj(15,60,.5,2,false)
  local hits=0
  local env={obj=obj}
  local mt={__index=_G}
  setmetatable(env,mt)
  _G.obj=obj
  setfenv(initialize,env)()
  if extra then for k,v in pairs(extra) do env[k]=v end end
  if key~='-' then
    rawset(env,key,nil)
    mt.__index=function(_,k)
      if k==key then hits=hits+1;return val end
      return _G[k]
    end
  end
  local trace={}
  local function note(key) trace[key]=(trace[key] or 0)+1 end
  local B=require("aul2box")
  local original=B.core
  local open=io.open
  local original_state={}
  for k,v in pairs(obj) do if type(v)=="number" then original_state[k]=v end end
  local bus=_G._AUL2_BUS
  if profile then
    io.open=function() note("blocked_io");return nil end
    for _,name in ipairs({"effect","draw","drawpoly","load","pixelshader","putpixeldata","copybuffer"}) do
      local k,fn=name,obj[name]
      obj[k]=function(...) note(k);return fn(...) end
    end
    local gv=obj.getvalue
    obj.getvalue=function(k,t,...)
      if k=="x" then return (t or .5)*350 end
      if type(k)=="string" and k:sub(-5)==".zoom" then return 100 end
      return gv(k,t,...)
    end
    local fixture={}
    for _,k in ipairs({"pbr_scene_create","pbr_add_light","pbr_set_camera","pbr_set_ibl_sh","pbr_add_mesh",
        "pbr_set_material","pbr_add_primitive","pbr_render","destroy","classic_filter","canny_edges_2d"}) do
      local name=k
      fixture[k]=function(...) note(name);return 1 end
    end
    fixture.dir_list=function() note("dir_list");return {"a.png","b.png","c.png"} end
    fixture.load_image_wic=function() note("load_image_wic");return true,32,48 end
    fixture.ccl_label=function() note("ccl_label");return {num_labels=1,bboxes={0,0,16,16},labels={1},areas={256}} end
    fixture.palette_quantize=function() note("palette_quantize");return {} end
    fixture.edge_trace=function() note("edge_trace");return {{0,0,16,0,16,16,0,16}} end
    B.core=function() return fixture end
    if profile=="fixture" or profile=="multi_fixture" then
      if profile=="multi_fixture" then obj.num=2 end
      local ok_f,ffi=pcall(require,"ffi")
      if ok_f and ffi then
        local orig_gpd=obj.getpixeldata
        obj.getpixeldata=function(buf,fmt)
          local d,pw,ph=orig_gpd(buf,fmt)
          if d and pw and ph and pw>=8 and ph>=8 then
            local p=ffi.cast("uint8_t*",d)
            for y=0,ph-1 do for x=0,pw-1 do
              local o=(y*pw+x)*4
              local inside=(x>=2 and x<pw-2 and y>=2 and y<ph-2)
              p[o]=inside and 255 or 0; p[o+1]=inside and 255 or 0; p[o+2]=inside and 255 or 0; p[o+3]=inside and 255 or 0
            end end
          end
          return d,pw,ph
        end
      end
      _G._AUL2_BUS=_G._AUL2_BUS or {}
      _G._AUL2_BUS.lights3d={[1]={x=0,y=0,z=0,r=1,g=1,b=1,intensity=1,radius=300,kind=0,valid=true}}
      _G._AUL2_BUS.kinematics={[1]={history={[14]={x=0,y=0,z=0,vx=10,vy=5,vz=2,rx=0,ry=0,rz=0,zoom=1,alpha=1},[15]={x=10,y=5,z=2,vx=10,vy=5,vz=2,rx=0,ry=0,rz=0,zoom=1,alpha=1},[16]={x=20,y=10,z=4,vx=10,vy=5,vz=2,rx=0,ry=0,rz=0,zoom=1,alpha=1}}}}
      _G.global=_G.global or {}
      local info=obj.getinfo
      local pass=table.concat({obj.scene_id or 0,obj.originframe or (obj.frame_s or 0)+obj.frame,info and info("rendering_id") or 0,info and info("reference_frame")==true and 1 or 0},":").."|"
      _G.global["Aul2Box_flare_1"]=pass.."0,0,0,0,0,0,-1,1,1,1,1,100,100,100,1"
      if B.bus and B.bus.stamp_render and B.bus.render_key then
        local cells={}
        for r=1,4 do cells[r]={}; for c=1,4 do cells[r][c]={x=(c-2.5)*50,y=(r-2.5)*50,w=50,h=50} end end
        local trec=B.bus.stamp_render({rows=4,cols=4,x=0,y=0,w=200,h=200,widths={50,50,50,50},heights={50,50,50,50},cells=cells,xs={-100,-50,0,50,100},ys={-100,-50,0,50,100}},obj)
        _G._AUL2_BUS.table_cells={[B.bus.render_key(obj,1)]=trec}
      end
      local ok_pc,pc=pcall(require,"aul2_path_cloner")
      if ok_pc and type(pc)=="table" and pc.PathBus then
        local sq1={{-40,-40,0},{40,-40,0},{40,40,0},{-40,40,0}}
        local sq2={{-25,-25,0},{55,-25,0},{55,55,0},{-25,55,0}}
        pc.PathBus.publish(obj,1,sq1,{closed=true,curve_type="polyline",samples=16,global=_G.global})
        pc.PathBus.publish(obj,2,sq2,{closed=true,curve_type="polyline",samples=16,global=_G.global})
      end
      local ok_sl,sl=pcall(require,"aul2_lib.shot_link")
      if ok_sl and type(sl)=="table" and sl.publish_point then
        sl.publish_point(obj,_G.global,1,{x=-60,y=-20,z=0,rz=0})
        sl.publish_point(obj,_G.global,2,{x=60,y=20,z=0,rz=15})
      end
    end
    if profile=="audio_filter" then
      local info=obj.getinfo
      obj.getinfo=function(k) if k=="filter" then return true end;return info(k) end
    end
    local bridge=__aul2_make_obj(19,60,.5,2,false).module
    obj.module=function(name)
      if name=="aul2box_core" then return fixture end
      local mod=bridge(name)
      return setmetatable({},{__index=function(_,k)
        local fn=mod[k]
        if fn then return function(...) note(k);return fn(...) end end
      end})
    end
    _G._AU2_DIR_CACHE=nil
    _G._AU2_PNG_SAVED=nil
    if profile=="entry" or profile=="staggered-entry" then
      obj.time=.1
      obj.frame=math.floor(obj.framerate*.1)
      if profile=="staggered-entry" then obj.track1=0 end
    end
    if profile=="export" then
      local info=obj.getinfo
      obj.getinfo=function(k) if k=="saving" then return true end;return info(k) end
    end
    if profile=="particle_clock" then
      assert(B.register_particle("effect",8,function() note("particle_effect") end))
    end
    if profile=="particle" or profile=="particle_clock" then
      _G._AUL2_BUS={}
      local penv=setmetatable({obj=obj},{__index=_G})
      setfenv(emit,penv)()
      assert(_G._AUL2_BUS.particle_pipe[obj.id],"emitter did not populate particle bus")
      trace={}
    end
  end
  local ok,err=pcall(setfenv(testfn,env))
  if B.opt then B.opt.trace_audit_stop() end
  if profile=="particle_clock" then B.register_particle("effect",8,nil) end
  if profile=="particle" then
    local pipe=_G._AUL2_BUS.particle_pipe[obj.id]
    if pipe then
      for k,v in pairs(pipe) do if type(v)=="table" then note("pipe."..k) end end
    end
  end
  for k,v in pairs(original_state) do if obj[k]~=v then note("state."..k) end end
  io.open=open
  B.core=original
  _G._AUL2_BUS=bus
  if not ok then error(err) end
  for _,k in ipairs({"x","y","z","zoom","alpha","w","h"}) do
    local n=tonumber(obj[k]) or 0
    assert(n==n and math.abs(n)<math.huge,"nonfinite transform")
  end
  local names={}
  for k in pairs(trace) do names[#names+1]=k end
  table.sort(names)
  return hits.."|"..table.concat(names,";")
end
return "ok"
""")
# Valid host prerequisites for selectors behind an early return. These
# settings never supply the control under test. The script must read it.
PROFILES = {
    "音声パネル": {"filter_bpm_source": "filter_pub_on=1,filter_beat_bpm_sync=1"},
    "レンズボケ": {"adc_shape": "lb_preset=0,bk_kernel=1,adc_time=1"},
    "基本3D立体": {"sdf_tonemap": "prim_kind=8,sdf_override=1"},
    "ハーフトーン抜": {"pm_coverage": "hm_preset=1,pm_shape=3"},
    "動感ブラー": {"*": "mb_preset=3,ab_chroma=110", "adc_shape": "mb_preset=1,adc_time=1"},
    "旧画像処理": {"*": "cv_legacy=1"},
    "シネマ調色": {"cp_rgb_op": "cc_preset=2,cp_preset=13", "cp_spl_ch": "cc_preset=2,cp_preset=12"},
    "減色と形態": {"quant_pal_preset": "qm_mode=0,quant_algo=4"},
    "燃焼と溶解": {"*": "bm_mode=2"},
    "共有バッファ": {"bf_src2": "bf_op=8,bf_direct=10,bf_layer1=2,bf_layer2=2,bf_layer3=2", "bf_src3": "bf_op=8,bf_direct=10,bf_layer1=2,bf_layer2=2,bf_layer3=2"},
    "3D配列": {"bf_chain": "layout=8,bf_seq=1,bf_tslot=1"},
    "Trackingライン適用": {"tla_axis": "tla_mode=2,tla_orient=1,tla_plane=1,tla_slot=1", "tla_plane": "tla_mode=2,tla_orient=1,tla_slot=1"},
    "入場と分割": {"sp_pair": "km_type=3,sp_oblique=1,sp_rgb=8"},
    "塗りと分割": {"cb_map_calc": "cb_preset=0,cb_map_on=1,cb_map_layer=2"},
    "TA空間場": {"tf_kernel": "tas_cat=3,tf_offset=200,tf_near=10,tf_nfade=10,tf_far=10,tf_ffade=10,tf_radius=12"},
    "スロット切替": {"sl_order": 'sl_mode=3,sl_dir="frames"'},
    "SmartFX_NeuralFX": {"rf_mask": "ai_mode=7,rf_src=2,rf_layer=2,rf_mix=100"},
    "3Dモデル": {"*": "fmt_mode=2,sync_cam=0,render_style=0,res_w=64,res_h=64"},
    "TA定番演出": {
        "tx_py_pol": "ta_cat=1,tx_mode=3",
        "tx_ln_sub": "ta_cat=1,tx_mode=8",
        "tx_ln_sdir": "ta_cat=1,tx_mode=8,tx_ln_sub=2",
        "fl_piv": "ta_cat=2,fl_mode=2",
    },
    "可変動画": {"vm_src": 'vm_file="fixture.avi"', "vm_loop": 'vm_file="fixture001.png",vm_src=1'},
    "画像入出力": {
        "io_ext": 'io_op=1,io_dir="frames"',
        "io_loop": 'io_op=1,io_dir="frames",io_ext=1',
        "io_bpp": 'io_en=1,io_op=3,io_out="test.bmp",io_smod=1',
        "io_smod": 'io_en=1,io_op=3,io_out="test.bmp",io_tgtf=15',
    },
    "ColorIO_ACES": {"*": 'send_scopes=true,lut_file="test.cube"'},
    "Mesh3D_HardwarePBR": {"*": 'model_file="model.obj",sync_camera=false'},
    "ParticleFX_GPU": {"*": "vol_mode=0", "fs_submode": "vol_mode=2"},
    "TextVec_Motion": {"*": "vec_mode=2"},
    "粒子素材": {"pm_cut_shape": "pm_type=2", "pm_solid": "pm_type=3", "pm_vkey": "pm_type=5"},
    "独立遅延": {"id_field_mode": "id_field=1"},
    "複合輪郭": {"paint": ""},
}
PARTICLE = {n for p, n, _, _ in N.values() if p.name == "@Aul2Box_Particle.anm2" and n not in {"粒子本体", "万象粒子の寿命"}}
controls_with_fixture = {
    "filter_bpm_source",
    "adc_shape",
    "quant_pal_preset",
    "ccl_order",
    "bf_src2",
    "bf_src3",
    "bf_chain",
    "tla_axis",
    "tla_plane",
    "sp_pair",
    "cb_map_calc",
    "tf_kernel",
    "sl_order",
    "rf_mask",
    "pm_coverage",
    "ab_ctype",
    "cv_kind",
    "cp_rgb_op",
    "cp_spl_ch",
    "ccl_conn",
    "tonemap",
    "sdf_tonemap",
    "po_blend",
    "po_sub",
    "po_tgt",
    "ps_mode",
    "pt_edir",
    "pt_mode",
    "pt_target",
    "pm_cut_shape",
    "pm_pick",
    "pm_solid",
    "pm_type",
    "pm_vkey",
    "sat_mode",
    "fl_piv",
    "tx_ln_sdir",
    "tx_ln_sub",
    "tx_py_pol",
    "vm_loop",
    "vm_src",
    "io_bpp",
    "io_ext",
    "io_loop",
    "io_smod",
    "lut_space",
    "scope_vec",
    "ground_mode",
    "model_type",
    "shading_mode",
    "fs_submode",
    "pt_attractor",
    "pt_blend",
    "pt_emitter",
    "pt_shape",
    "shp_cap",
    "shp_join",
    "id_field_mode",
    "paint",
}
CHECK_PROFILES = {
    "音声パネル": ("filter_pub_on=1,filter_beat_bpm_sync=1", "audio_filter"),
    "空間曲線カメラ": ("sc_body_path=1", "fixture"),
    "螺旋カメラ": ("cam_mode=4,tr_link=1,tr_layer=2", "fixture"),
    "輪郭モーフ": ("mode=0", "fixture"),
    "複合輪郭": ("", "fixture"),
    "レンズフレア光源": ("lf_src=1,lf_slot=1,lf_occ=1,lf_mask=2", "fixture"),
    "複合トランジション": ("family_mode=9,mt_kind=5,mt_from=1,mt_next=2", "fixture"),
    "光学波紋": ("ow_mode=9,uv_sub=3,uv_mesh_dots=12", "fixture"),
    "枠と輪郭": ("ol_type=2,ol_pixel=1,ol_w=8", "fixture"),
    "画素3D展開": ("p3_preset=4,gc_faces=1", "fixture"),
    "旧画像処理": ("cv_kind=1", "fixture"),
    "伸縮と変形": ("sd_mode=3,ap_manual=1", "fixture"),
    "3Dモデル": ("fmt_mode=2,sync_cam=0,render_style=0,res_w=64,res_h=64", "fixture"),
    "基本3D立体": ("prim_kind=0,wireframe=0", "fixture"),
    "粒子出力": ("po_effect_id=8", "particle_clock"),
    "スロット切替": ('sl_dir="frames",sl_mode=1', "fixture"),
    "CompKit_ProFX": ("comp_mode=6", "fixture"),
    "Mesh3D_HardwarePBR": ('model_file="model.obj"', "fixture"),
    "ParticleFX_GPU": ("vol_mode=3", "fixture"),
    "PerfOpt_ProfilerHUD": ("", "export"),
    "高度合成": ("comp_kind=1,alpha_op=7", None),
    "可変動画": ('vm_file="fixture.avi"', "fixture"),
}
CHECK_BRANCHES = {
    "sdf_bg_trans": "prim_kind=8,sdf_override=1",
    "p3_nodes": "p3_preset=0,p3_mode=2",
    "p3_edges": "p3_preset=0,p3_mode=2",
    "p3_surface": "p3_preset=0,p3_mode=2",
    "tx_tr_tm": "ta_cat=1,tx_mode=6",
    "tx_tr_hid": "ta_cat=1,tx_mode=6",
    "tx_cu_fade": "ta_cat=1,tx_mode=7,tx_dur=2",
    "tx_ax_fade": "ta_cat=1,tx_mode=9,tx_dur=2",
    "fl_tan": "ta_cat=2,fl_mode=5",
}
emitter = next(s for _, n, _, s in N.values() if n == "粒子本体")
emitter_init, _ = _parse_header_bindings(emitter, 0)
must("emit=assert(loadstring(" + quote(emitter_init + "\n" + emitter) + "))\nreturn 'ok'")

results = []
check_count = 0
with args.report.open("x", encoding="utf-8-sig", newline="") as f:
    w = csv.writer(f)
    w.writerow(
        [
            "新编号",
            "新版相对路径",
            "入口",
            "控件",
            "选项",
            "传入值",
            "联动设置",
            "前置条件",
            "下游调用",
            "脚本读变量次数",
            "执行结果",
        ]
    )
    for i, (p, n, l, s) in N.items():
        body = "\n".join(x for x in s.splitlines() if not x.startswith("@"))
        init, _ = _parse_header_bindings(body, 0)
        must("prepare(" + quote(body) + "," + quote(init) + f',{i})\nreturn "ok"')
        trials = [("-", "默认选项", "0")]
        for k, t in re.findall(r"(?m)^--select@(\w+):(.+)", body):
            for pair in t.split(",")[1:]:
                txt, num = pair.rsplit("=", 1)
                assert re.fullmatch(r"[-+.\d]+", num.strip()), (i, k, pair)
                trials.append((k, txt, num.strip()))

        def execute(k, t, num, opts="", profile=None, *, i=i, p=p, n=n):
            flag = f'"{profile}"' if profile else "nil"
            ok, msg = vm.run('return testcase("' + k + '",' + num + ",{" + opts + "}," + flag + ")")
            msg, _, output = msg.partition("|")
            record = [
                i,
                str(p),
                n,
                k,
                t,
                num,
                opts,
                profile or "",
                output,
                msg if ok else "",
                "OK" if ok else msg[:168],
            ]
            w.writerow(record)
            results.append(record)
            return ok and int(msg) > 0

        header = Header(body)

        def contexts(key):
            # Set all required ancestors together, including the main panel selector.
            allowed = {k: values for k, values in (header.constraints(key) or {}).items()
                       if values and header.kinds.get(k) in ("select", "check", "checksection")}
            if not allowed:
                return
            defaults = {k: values[0] for k, values in allowed.items()}
            states = [defaults] + [dict(defaults, **{k: v}) for k, values in allowed.items() for v in values[1:]]
            for state in states:
                opts = ",".join(f"{k}={v}" for k, v in state.items())
                if key in ("tt_fit", "tt_blend"):
                    opts += ',tt_img1="tone.png"'
                if key in CHECK_BRANCHES:
                    opts += "," + CHECK_BRANCHES[key]
                if key == "bg_trans":
                    yield opts + "," + CHECK_PROFILES["3Dモデル"][0], "fixture"
                else:
                    yield opts, "particle" if n in PARTICLE else None

        missing = defaultdict(list)
        for k, t, num in trials:
            if not execute(k, t, num) and k != "-":
                if k == "ease_mode" and n.endswith("登場"):
                    profile = "staggered-entry" if n == "ランダム間隔で落ちながら登場" else "entry"
                    if execute(k, t, num, "", profile):
                        continue
                if n in PARTICLE or (n in PROFILES and k in controls_with_fixture):
                    setup = PROFILES.get(n, {})
                    opts = setup.get(k, setup.get("*", ""))
                    profile = "particle" if n in PARTICLE else ("audio_filter" if n == "音声パネル" else ("multi_fixture" if n == "3D配列" else "fixture"))
                    if execute(k, t, num, opts, profile):
                        continue
                if any(execute(k, t, num, opts, profile) for opts, profile in contexts(k)):
                    continue
                missing[k].append((t, num))
        # Probe each controlling mode only once, then apply successful settings to its children.
        core = sorted(set(missing))
        modes = defaultdict(list)
        for k, t, num in trials[1:]:
            modes[k].append(num)
        checks = re.findall(r"(?m)^--check@([a-zA-Z_]\w*):.+?,([01])\s*$", body)
        todo = list(modes)
        for key in core:
            t, num = missing[key][0]
            prior = todo[: todo.index(key)]
            options = [k + "=" + v for k in prior for v in modes[k]]
            options.extend(k + "=" + str(1 - int(v)) for k, v in checks)
            options += (
                [
                    k + "=" + str(1 - int(v)) + "," + prior[0] + "=" + m
                    for k, v in checks[:4]
                    for m in modes[prior[0]][:10]
                ]
                if prior
                else []
            )
            for ch in options:
                if execute(key, t, num, ch):
                    for txt, val in missing[key][1:]:
                        execute(key, txt, val, ch)
                    break
        if args.checks:
            options = [("", None)]
            if n in CHECK_PROFILES:
                options.append(CHECK_PROFILES[n])
            options.extend((k + "=" + val, None) for k, _, val in trials[1:])
            options.append(("", "particle" if n in PARTICLE else "fixture"))
            for key, default in re.findall(r"(?m)^--check@(\w+):[^,\n]+,(1|true)\s*$", body):
                check_count += 1
                candidates = [(CHECK_BRANCHES[key], None)] if key in CHECK_BRANCHES else options
                for opts, profile in [*contexts(key), *candidates]:
                    if execute(key, "on", default, opts, profile):
                        off = "0" if default == "1" else "false"
                        execute(key, "off", off, opts, profile)
                        break
                else:
                    print("unreached checkbox", n, key)
        f.flush()
if args.checks:
    print("default-on checkboxes", check_count)
print(
    "read options",
    len({(r[0], r[3], r[4], r[5]) for r in results if r[-1] == "OK" and r[-2] != "0" and r[3] != "-"}),
)
print(
    "runs",
    len(results),
    "OK",
    sum(r[-1] == "OK" for r in results),
    "not read",
    sum(r[-2] == "0" and r[3] != "-" for r in results),
)
print(Counter((r[0], r[-1][:100]) for r in results if r[-1] != "OK").most_common(12))
expected = {(r[0], r[3], r[4], r[5]) for r in results if r[3] != "-"}
seen = {(r[0], r[3], r[4], r[5]) for r in results if r[-1] == "OK" and int(r[-2]) > 0}
print("distinct unread", len(expected - seen))
vm.close()
raise SystemExit(int(any(r[-1] != "OK" for r in results) or bool(expected - seen)))

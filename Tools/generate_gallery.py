"""Generate native objects, editable projects and the multilingual index.
python -B Tools/generate_gallery.py [--check]
"""
from __future__ import annotations
import argparse
import sys
import gallery_studios
from collections import Counter
from html import escape
from pathlib import Path
import re
import math

from verify_all import split_bundle, LuaJITVM, find_luajit_dll
from audit_controls import Header

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "Examples"
PRESETS = ROOT / "Preset" / "Aul2Box"
LANGS = ("简体中文", "English", "Default", "한국어")
SCRIPTS, PUBLIC = {}, set()
# Two editable preset objects still need the saved-project text sections.
SAVED_TEXT = {"文字筆画分解@Aul2Box_Text3D", "パス文字@Aul2Box_Text3D"}
HEADER = re.compile(r"^--(track|select|check|value|color|text|string)@(\w+):([^,=\n]+)(.*)$", re.M)
for path in sorted((ROOT / "Script").rglob("*.???2")):
    if path.suffix == ".mod2":
        continue
    for label, body in split_bundle(path.read_text("utf-8-sig"), path.stem):
        ident = label + path.stem if path.stem.startswith("@") else label
        if path.stem.startswith("@") and ident not in SAVED_TEXT and re.search(r"^--hidemenu\b", body, re.M):
            continue
        if label in SCRIPTS:
            raise ValueError(f"Ambiguous script id {label}")
        SCRIPTS[label] = (ident, path.suffix, body)
        if not re.search(r"^--hidemenu\b", body, re.M):
            PUBLIC.add(label)


def translate(lang):
    result = {}
    for p in sorted((ROOT / "Language").glob(lang+".*.aul2")):
        result.update(re.findall(r"^([^=\n]+)=(.+)$", p.read_text("utf-8-sig"), re.M))
    return result


NAMES = [translate(k) for k in LANGS]


def line(a, b):
    return f"{a},{b},直線移動,0"


def fx(label, **kwargs):
    ident, ext, body = SCRIPTS[label]
    assert ext != ".tra2"
    header = {var:(kind, key, suffix) for kind,var,key,suffix in HEADER.findall(body)}
    h = Header(body)
    state = {var: values[0] for var,values in h.domains.items()}
    for var, val in kwargs.items():
        if var in state:
            state[var] = int(val)
    for var in kwargs:
        # Anchor arrays are hidden by design. Their handles live on the canvas.
        if header[var][0] != "value" and not all(h.visible(k, state) for k in (var,h.parents.get(var))):
            raise ValueError(f"Inactive control in recipe: {label}.{var}")
    params = {"effect.name": ident}
    for var, val in kwargs.items():
        kind, key, spec = header[var]
        val = str(val)
        if key in params:
            raise ValueError(f"Duplicate property {label} / {key}")
        if kind == "select":
            opts = {v:k for k,v in re.findall(r",([^,=]+)=(-?\d+)", spec)}
            val = opts[val]
        elif kind == "track":
            lo, hi = map(float, spec.split(",")[1:3])
            parts = val.split(">")
            if not all(lo <= float(v) <= hi for v in parts):
                raise ValueError(f"{label}.{var}={val}, expected {lo}..{hi}")
            if len(parts) > 1:
                val = keyed(parts)
        elif kind == "color":
            assert re.fullmatch("[a-fA-F0-9]{6}", val)
        elif kind == "check":
            assert val in ("0","1")
        elif kind == "value":
            assert re.fullmatch(r"\{[-0-9.,]+\}", val)
        assert "\n" not in val
        params[key] = val
    return params


def tracks(key, raw):
    ident, _, body = SCRIPTS[key]
    args = raw.split(",")
    schema = re.findall(r"^--param:(.+)$", body, re.M)
    # Old recipes predate the six optional midpoint exclusions.
    if key == "かんたん緩急" and len(args) == 2 and len(schema) == 8:
        args.extend(row.rsplit(",", 1)[1] for row in schema[2:])
        raw = ",".join(args)
    assert len(schema) == len(args)
    for row,arg in zip(schema,args):
        options = re.findall(r"=(-?\d+)(?=[/,])",row)
        if options and arg not in options:
            raise ValueError((key,row,arg))
    return f"-390,390,{ident},0|{raw}"


def recipes():
    chapters = {}
    for raw in Path(__file__).with_name("gallery_recipes.txt").read_text("utf-8").splitlines():
        if not raw.strip() or raw.startswith("#"):
            continue
        if raw.startswith("["):
            chapter = raw.strip("[]")
            chapters[chapter] = []
            continue
        key, title, *args = raw.split()
        try:
            data = tracks(key, args[0]) if SCRIPTS[key][1] == ".tra2" else fx(key, **dict(a.split("=",1) for a in args))
        except (ValueError, KeyError, AssertionError) as e:
            raise ValueError(f"{raw}: {e}") from e
        chapters[chapter].append((key, title, data))
    # Keep the featured examples first and give the entire curve family its
    # own stable IDs even if the selector is later rearranged.
    easing = chapters["12_Easing"]
    key = "かんたん緩急"
    used = {int(values.split("|")[1].split(",")[0]) for name,_,values in easing if name == key}
    mapping = {0:"Step",42:"Smoothstep",48:"Critical",49:"Slow-start",50:"Slow-stop"}
    for start, group in zip(range(2,48,4), ("Soft","Medium","Strong","Steep","Sine","Expo","Circle","Elastic","Back","Bounce","Spring")):
        for i,suffix in enumerate(("In","Out","In-out","Out-in")):
            if start+i<42:
                mapping[start+i]=f"{group}-{suffix}"
    mapping.update({44:"Spring-In",46:"Spring-In-out",47:"Spring-Out-in"})
    for curve in sorted(set(range(51))-used):
        easing.append((key,f"E{curve:02}-{mapping[curve]}", tracks(key,f"{curve},0")))
    return chapters


NAVY, SKY, PEARL, CITRUS, PEACH = "10182b", "58ddcd", "f7f4df", "fdd676", "fe796f"
FPS, SPAN = 30, 90


def effect(name, **fields):
    return {"effect.name": name, **fields}


def draw(x=0, y=0, z=0, scale=100, angle=0):
    return effect("標準描画", X=x, Y=y, Z=z, Group=1, 拡大率=scale, Z軸回転=angle)


def text(title, size=108, color=PEARL, individual=False):
    return effect("テキスト", サイズ=size, フォント="Yu Gothic UI", 文字色=color,
                  文字揃え="中央揃え[中]", B=1, テキスト=title,
                  文字毎に個別オブジェクト=int(individual), オブジェクトの長さを自動調節=0)


def shape(name="円", size=128, color=SKY, width=4000):
    return effect("図形", 図形の種類=name, サイズ=size, ライン幅=width, 色=color)


def camera(**kwargs):
    return effect("カメラ制御", X=0, Y=0, Z=-960, 目標X=0, 目標Y=0, 目標Z=0,
                  視野角=45, 対象レイヤー数=4) | kwargs


# Use the same six-channel, non-collinear rail for every camera comparison.
RAIL = {
    "X": (-380,-215,15,230,365), "Y": (82,-165,102,-66,55), "Z": (-1100,-810,-1050,-835,-1080),
    "目標X": (-70,25,-50,55,65), "目標Y": (15,-44,48,-22,8), "目標Z": (0,40,-25,16,0),
}


def keyed(values, movement="直線移動,0"):
    return ",".join(map(str,values)) + "," + movement


# The opening shot uses one continuous camera. Its target moves independently
# from the camera body and serves as the pivot for the animated cam2 rig.
ORBIT_FRAMES = (0,32,62,92,124,158,198,234,269)
ORBIT = {
    "X": (-560,-400,-80,310,490,235,-220,-320,0),
    "Y": (138,-55,-220,-115,90,168,45,-94,0),
    "Z": (-1210,-865,-710,-895,-1060,-756,-875,-1060,-964),
    "目標X": (-104,-44,38,100,75,-26,-98,-36,0),
    "目標Y": (32,0,-42,-18,22,36,5,-20,0),
    "目標Z": (54,24,-20,10,76,12,-24,28,0),
}


def build_object(key, data, *, orbit=False):
    ext = SCRIPTS[key][1]
    if ext == ".cam2":
        move = {}
        if key == "空間曲線カメラ":
            rail = ORBIT if orbit else RAIL
            move = {k:keyed(v) for k,v in rail.items()}
            if orbit:
                move["対象レイヤー数"] = 10
        return [camera(**move), data]
    if ext == ".tra2":
        return [shape("円", 94, CITRUS), draw(data, -60)]
    if ext == ".scn2":
        return [data]
    if ext == ".obj2":
        return [data, draw()]
    source, transform = text("MOTION"), draw()
    before, after = [], []
    if key in ("残像遅延", "独立遅延", "時間置換", "間引と素数", "背景差分抜", "前フレーム差",
               "空間パス曲線", "軸分離イージング", "動感ブラー", "CompKit_ProFX", "追従目標点"):
        source = text("DRIFT", 88, CITRUS, key == "独立遅延")
        transform = draw(line(-280,280), line(-102,102), angle=line(-12,12))
    elif key in ("周回と軌道", "3D螺旋軌道", "統一クローン配列", "粒子本体", "ドット拡大"):
        source = text("X", 54, SKY)
    elif key in ("風揺れ布", "流体力場バス", "ワープ統合出力", "マスクバス発行", "四点透視", "パペット"):
        source = text("WAVE", 165, SKY)
    elif key in ("文字標準アニメ", "文字グリッチ", "文字ビート", "TA空間場"):
        source = text("K I N E T I C", 104)
    elif key == "2D剛体":
        source, transform = shape(size=96, color=CITRUS), draw(28,-150)
    elif key == "アンカー位置調整":
        transform = draw(angle=line(-15,15))
    elif key == "2D間接光":
        source = text("MOTION", 122, SKY)
    elif key == "3D材質光":
        source = text("MOTION", 132, "ccdeff")
    elif key == "3D光源":
        # A lamp in the plane of the text gives zero incident light on its face.
        source, transform = shape(size=36, color=CITRUS), draw(line(-205,205),-64,-180)
    elif key == "BPM同期MAD":
        source = text("BEAT  /  120", 102, CITRUS)
        if data.get("音MADプリセット") in RHYTHM_CYCLES:
            source = text("BEAT", 184, PEACH)
            before = [fx("影とリム光", ls_len=65, ls_angle="25>65", ls_grad=1,
                         ls_col1="ffc041", ls_col2="375afa", ls_alpha=100)]
    elif key == "信号グリッチ":
        source = text("RGB / 03", 128, PEACH)
        transform = draw(line(-172,172), line(-64,64), angle=line(-10,10))
        before = [fx("滑らか縁取", so_w1=4, so_w2=15, so_col1="392383", so_col2="80fff0")]
    elif key in ("シネマ調色", "3DLUT", "低ポリ幾何", "色域ミキサ", "減色と形態", "モザイク画", "アートスタイル", "ディザ二値", "等高線"):
        source = text("PRISM", 170, PEACH)
        before = [fx("影とリム光", ls_len=138, ls_angle="15>65", ls_grad=1, ls_col1="ffc041", ls_col2="375afa", ls_alpha=100)]
    elif key == "影とリム光":
        source, transform = text("LIGHT", 158), draw(-118,-74)
    if key == "マスクバス発行":
        after = [fx("レンズボケ", lb_preset=0, bokeh_radius=24, em_slot=1, em_opacity=100)]
    if key == "流体力場バス":
        after = [fx("風揺れ布", wc_mode=4, fw_fslot=1)]
    if key == "ワープ統合出力":
        before = [fx("流体力場バス", ff_slot=2, ff_kind=2, ff_amp=100, ff_preview=0)]
    if key == "TA空間場":
        after = [fx("文字標準アニメ", ta_ef_mode=1, ta_ef_slot=1, ta_unit=1, ta_style=6)]
    return [source, transform, *before, data, *after]


def section(title, values):
    return f"[{title}]\n" + "".join(f"{k}={v}\n" for k,v in values.items())


def serialize(name, effects, duration, start=0, layer=None, points=None):
    meta = {} if layer is None else {"layer": layer}
    points = points or (0,duration-1)
    if sorted(set(points)) != list(points) or points[0] or points[-1]!=duration-1:
        raise ValueError((name,points))
    meta["frame"] = ",".join(str(start+f) for f in points)
    return section(name,meta) + "".join(section(f"{name}.{j}",e) for j,e in enumerate(effects))


def project(name):
    return section("project", {"version":2012300, "file":"", "display.scene":0, "preview.scene":0}) + section(
        "scene.0", {"scene":0, "name":name, "video.width":1280, "video.height":720, "video.rate":FPS,
                    "video.scale":1, "audio.rate":48000, "cursor.frame":18, "cursor.layer":5,
                    "display.zoom":10000, "display.tempo.bpm":120, "display.tempo.beat":4})


def supports(key):
    """Upstream dependencies. Use the same slot and overlapping time span."""
    send = {
        "共有バッファ": dict(bf_op=0, bf_slot=3),
        "2D投影追従": dict(pj_mode=0, pj_slot=3),
        "範囲変化": dict(rf_role=0, rf_slot=3, rf_rad=200),
        "レイヤ連動駆動": dict(kd_mode=0, kd_slot=3),
        "色取得": dict(gc_role=0, gc_ch=4),
    }
    if key in send:
        return [shape(size=98,color=PEACH), draw(line(-300,300),-88), fx(key,**send[key])]
    if key == "2D剛体":
        return [fx("2D物理場",world_id=2,floor_y=190,floor_on=1), draw()]
    if key == "自動追従":
        return [shape(size=80,color=CITRUS), draw(line(-230,230)), fx("追従目標点",cam_target_slot=2)]
    if key == "追従目標点":
        return [camera(), fx("自動追従",atg_slot=2)]
    if key == "3D材質光":
        return [fx("3D空間光源",l3o_slot=1,l3o_vis=1,l3o_size=32,l3o_col="aaddff",
                   l3o_int=195,l3o_rad=900), draw(line(-295,295),-61,-232)]
    return []


def cut(items, i, key, title, effects, start, length=SPAN, *, points=None, extra=False):
    ext = SCRIPTS[key][1]

    def put(layer, *parts, duration=length, frames=None):
        items.append((layer, start, duration, parts, frames))

    if ext == ".cam2" and points == ORBIT_FRAMES:
        # Depth planes reveal parallax. Keep the captions beyond the camera's range.
        put(0, shape("背景",color=NAVY), draw())
        put(1, *effects, frames=points)
        put(2, shape(size=870,width=6,color="354a78"), draw(-70,-15,470))
        put(3, shape("四角形",498,"344671",width=9), draw(54,-16,325,angle=34))
        put(4, shape(size=610,width=36,color="273d6c"), draw(18,0,200))
        put(5, shape(size=44,color=CITRUS), draw(235,-154,126))
        put(6, shape(size=402,width=4,color=SKY), draw(0,0,88))
        put(7, text("ORBIT",128,PEARL), draw())
        put(8, shape(size=28,color=SKY), draw(-153,124,-46))
        put(9, shape(size=88,color=PEACH), draw(-324,-79,-130))
        put(10, shape(size=256,width=15,color="4864bf"), draw(398,92,-205))
        put(11, shape(size=106,width=8,color=CITRUS), draw(-404,136,-262))
        put(12, text("ORBIT    /    09 KEYS",26), draw(0,266))
        put(13, text("CAM2     +     SPLIT XYZ     +     NULL RIG",17,SKY), draw(0,307))
        return
    if ext == ".scn2":
        # Use the chronological cut for contrast, even between two preset IDs.
        shot = start // SPAN
        put(0, shape("背景", color=(NAVY,"683efa","114c61")[shot%3]), draw())
        motif = shape("四角形",314,SKY,width=45) if extra else shape(size=420,color=(PEACH,CITRUS,SKY)[shot%3])
        put(1, motif, draw(280 if shot%2 else -280,20,angle=45 if extra else 0))
        put(2, text("+" if extra else f"{i:02}",245), draw())
        if i:
            put(5, *effects, duration=27)
    else:
        put(0, shape("背景",color=NAVY), draw())
        upstream = supports(key)
        if upstream:
            put(3,*upstream)
        if ext == ".cam2":
            put(1,*effects,frames=points)
            put(2, shape(size=540,color="314878",width=28), draw(15,0,245))
            put(4, text("DEPTH",118),draw(0,0,30))
            put(5, shape(size=100,color=PEACH),draw(175,78,-178))
        else:
            if ext == ".tra2":
                # Reference dot always travels linearly over the same interval.
                put(1,shape(size=44,color=SKY),draw(line(-390,390),70))
                put(2,text("YELLOW   /   CURVE                 MINT   /   LINEAR",22),draw(0,182))
            elif key == "2D物理場":
                put(6,shape(size=105,color=CITRUS),draw(-95,-185),fx("2D剛体",p2_world_id=2,p2_shape=1))
            elif key == "3D光源":
                put(6,text("GLOW",130,"ffe7cb"),draw(),fx("3D材質光",m3_mode=1,m3_metal=54,
                    m3_rough=44,m3_spec=195,m3_amb=25,m3_bump=2.6,m3_source=2))
            elif key == "3D空間光源":
                put(6,text("GLOW"),draw(),fx("3D材質光",m3_mode=1,m3_metal=68))
            elif key == "音声ビジュアライザー" or key == "音声パネル":
                put(2,text("ADD AUDIO   /   INPUT",34,PEACH),draw(0,195))
            elif key in ("高度合成","環境馴染み"):
                put(1, shape(size=396,color="6735c8"),draw(130,0))
            put(5,*effects)
    put(8,text(title.replace("-"," ").upper(),27,PEARL),draw(0,266))
    caption = "SHAPE     /     SCN2" if extra else f"AUL2BOX     /     {i + (ext != '.scn2'):02}     +     {ext[1:].upper()}"
    put(9,text(caption,17,SKY),draw(0,307))


def assemble(chapter, items):
    ends = {}
    content = project(chapter)
    for j,(layer,t,n,parts,points) in enumerate(sorted(items,key=lambda a:(a[0],a[1]))):
        if not (parts and n>0 and t>=ends.get(layer,0)):
            raise ValueError((chapter,layer,t,n))
        ends[layer] = t+n
        content += serialize(j,parts,n,t,layer,points)
    return content


def studio():
    """An 18-second, six-cut ident with editable layers and no linked media."""
    layers = []
    def put(z,*parts, length=SPAN):
        layers.append((z,i*SPAN,length,parts,None))

    chapters = [
        ("WEIGHT","Shadow","171336","fc8153"),
        ("DRIFT","Camera","13374b","5edbcc"),
        ("ORBIT","Particles","171336","af9cff"),
        ("TRACE","Spline","1a2445","ffe073"),
        ("PULSE","Beat","4131b3","f8a38b"),
        ("MOTION","Title","122242","60dcd3"),
    ]
    for i,(word,subtitle,bg,ink) in enumerate(chapters):
        put(0,shape("背景",color=bg),draw())
        if i==0:
            put(1,shape(size=390,color=ink),draw(line(-285,-155),-35))
            put(3,text(word,183),draw(-10,-22),
                fx("影とリム光",ls_len="70>1350",ls_angle="16>49",ls_grad=1,ls_alpha=100,
                   ls_ao=35,ls_col1="ee385e",ls_col2="411548"))
        elif i==1:
            put(1,camera(X=line(-245,205),Y=line(-50,90)),fx("カメラ揺れ",shk_mode=1,cph_drift=7,cph_jitter=1.2))
            for z,r,x,y,depth in [(2,590,-115,0,200),(3,290,225,-65,98),(5,105,-155,82,-115)]:
                put(z,shape(size=r,color=ink,width=12),draw(x,y,depth))
            put(4,text(word,158),draw(0,-20))
        elif i==2:
            put(1,shape(size=546,color="574b8f",width=2),draw())
            put(2,shape(size=32,color=ink),draw(),fx("粒子本体",g_source=4,g_rate=88,g_size=8,g_sprite=1,
                g_line_on=1,g_line=45,g_face_on=1,g_face=14))
            put(3,text(word,155),draw(0,-10),fx("文字標準アニメ",ta_style=3,ta_unit=1,ta_delay=0.055,ta_in_dur=0.8))
        elif i==3:
            put(1,text(word,178),draw(0,-55))
            put(2,fx("スマート矢印",ar_sub=5,ar_curve=1,ar_trim="1>100",
                pts="{-440,90,-145,10,110,176,428,68}"),draw())
            put(3,shape(size=38,color=ink),draw(tracks("かんたん緩急","39,0"),172))
        elif i==4:
            for z,x in [(1,-335),(2,335)]:
                put(z,shape(size=185,color=ink,width=19),draw(x,-15),
                    fx("BPM同期MAD",bm_src=1,bm_bpm=120,bm_div=3,bm_preset=3,bm_pstr=80))
            put(3,text(word,152),draw(),fx("BPM同期MAD",bm_src=1,bm_bpm=120,bm_div=2,bm_preset=5,bm_pstr=78))
        else:
            put(1,shape(size=456,color="354879"),draw(line(125,0),-20))
            put(2,text(word,172),draw(0,-24),fx("滑らか縁取",so_w1=4,so_w2=9,so_col1="142442",so_col2=ink),
                fx("影とリム光",ls_len=760,ls_angle="58>26",ls_col1="25479b",ls_grad=0,ls_alpha=90))
            put(3,text("A U L  2  B O X",34),draw(0,123))
        put(6,text(f"0{i+1}   /   {subtitle.upper()}",26,ink),draw(-398,-277))
        put(7,text("AUL2BOX     +     MOTION STUDIO",19),draw(315,276))
        for n in range(6):
            put(8+n,shape(size=14 if n==i else 8,color=ink if n==i else PEARL),draw(-500+24*n,276))
        if i:
            tr = ({},dict(family_mode=0,lp_shape=0,lp_angle=28,lp_feather=15),
                  dict(family_mode=5,p5_sub_mode=3),dict(family_mode=6,ls_style=4,ls_response=1,ls_kick=9),
                  dict(family_mode=4,p4_sub_mode=1,rct_style=1),dict(family_mode=6,ls_style=7,ls_response=2,ls_kick=10))[i]
            put(14,fx("複合トランジション",**tr),length=16)
    return assemble("15_Motion_Studio",layers)


def midpoint_study():
    """Compare independent movement rules on the same nonuniform timeline."""
    content = project("16_Midpoints")
    points = (0,21,57,75,134,153,179)
    values = (-225,115,-90,-90,-90,320,470)
    scales = (70,140,84,138,82,144,70)
    rows = [
        ("ALL KEYS","かんたん緩急","42,0"),
        ("ENDS ONLY","かんたん緩急","42,1"),
        ("SKIP ODD","かんたん緩急","42,2"),
        ("SKIP EVEN","かんたん緩急","42,3"),
        ("PCHIP AUTO","スマート補間","1,0,0,0,0.001"),
        ("SKIP 1, 3, 4","間引と音連動","0,12,1,0,1,0,0.05,0.25,1,2,1,3,2,4,0,0"),
    ]
    content += serialize(0,[shape("背景",color=NAVY),draw()],180,layer=0)
    content += serialize(1,[text("X    /    SELECTIVE KEYS            +            SCALE    /    ALL KEYS",25),draw(0,-293)],180,layer=1)
    for i,(name,script,raw) in enumerate(rows):
        y = -200 + i*82
        z = i*2+2
        motion = tracks(script,raw).split(",",2)[2]
        content += serialize(z,[text(name,25),draw(-423,y)],180,layer=z)
        content += serialize(z+1,[shape(size=46,color=(SKY,CITRUS,PEACH)[i%3]),
            draw(keyed(values,motion),y,scale=keyed(scales))],180,layer=z+1,points=points)
    content += serialize(14,[text("00       21       57       75       134       153       179     F",20,SKY),draw(0,297)],180,layer=14)

    # A single editable curve drives three different X key selections. The
    # scale still uses every original point, including those skipped on X.
    content += serialize(15,[shape("背景",color=NAVY),draw()],180,start=180,layer=0)
    graph = fx("ベジェ曲線エディタ", cg_slot=1, cg_view=2, cg_input=0,
               cg_pts="{-48,100,48,-100}", cg_line=SKY)
    content += serialize(16,[graph,draw(-327,0,scale=110)],180,start=180,layer=1)
    content += serialize(17,[text("01    /    BEZIER     +     SELECTIVE KEYS",30),draw(0,-293)],180,start=180,layer=2)
    content += serialize(18,[text("DRAG THE HANDLES",20,SKY),draw(-327,203)],180,start=180,layer=3)
    # At the irregular frame positions above, keys 1, 3 and 4 are exactly
    # collinear in time/value space. Keys 2 and 5 are changes of direction.
    path = (4,172,460,388,152,76,480)
    for i,(label,skip,color) in enumerate((
        ("ALL KEYS",2,PEARL), ("AUTO   /   SKIP 1, 3, 4",0,CITRUS), ("ENDS ONLY",3,PEACH)
    )):
        layer = 4 + 2*i
        y = -134 + 156*i
        motion = tracks("スマート補間",f"4,101,{skip},0,0.001").split(",",2)[2]
        content += serialize(19+i*2,[text(label,22,color),draw(242,y-55)],180,start=180,layer=layer)
        content += serialize(20+i*2,[shape(size=44,color=color),draw(keyed(path,motion),y,scale=keyed(scales))],
                             180,start=180,layer=layer+1,points=points)
    content += serialize(25,[text("X    /    SLOT 01           +           SCALE    /    ALL KEYS",20,SKY),draw(0,296)],
                         180,start=180,layer=10)
    return content


def sample_curves():
    """Run the track function with a normalized two-point segment."""
    vm = LuaJITVM(find_luajit_dll(None))
    try:
        source = SCRIPTS["かんたん緩急"][2]
        code = """
package.preload.aul2box=function()
""" + (ROOT/"Script"/"aul2box.lua").read_text("utf-8-sig") + """
end
local B = require("aul2box")
local idx,t
local obj = {getpoint=function(key)
    if key=="num" then return 2 end
    if key=="param" then return idx,0 end
    if key=="timecontrol" or key=="index" then return t end
    return key
end}
local function evaluate()
""" + source + """
end
local output={}
for id=0,50 do
    idx=id
    for j=0,120 do
        t=j/120
        local value=evaluate()
        assert(value==B.motion_ease(obj,t,1,id))
        output[#output+1]=string.format("%.5f",value)
    end
end
return table.concat(output,",")
"""
        ok, result = vm.run(code,"gallery-curves")
        if not ok:
            raise ValueError(result)
        samples = list(map(float,result.split(",")))
        if len(samples)!=51*121 or not all(map(math.isfinite,samples)):
            raise ValueError("Invalid easing samples")
        curves = [samples[j:j+121] for j in range(0,len(samples),121)]
        if any(row[0]!=0 or row[-1]!=1 for row in curves):
            raise ValueError("Invalid curve endpoint")
        return curves
    finally:
        vm.close()


# Extra cuts are part of the timeline, not new QuickFX IDs. Each key is the
# existing transition preset after which the shape is shown.
SHAPE_INSERTS = {
    7: ("Diamond", dict(family_mode=1, sub_mode=0, htw_type=3, htw_size=76, htw_angle=-28, htw_grad=34, htw_luma=0),
        "斜向铺开的菱形网点|A diagonal wave of diamonds|斜めに広がる菱網点|대각선으로 퍼지는 마름모 망점"),
    8: ("Fan", dict(family_mode=8, ml_shape=2, ml_layers=5, ml_ang=-90, ml_stag=62, ml_ease=1,
                    ml_border=2, ml_bcol="fff2d2", ml_shadow=28),
        "扇形扫过，帷幕从中间展开|A rotating fan and a split curtain|扇と中央から開く幕|부채꼴 회전과 중앙에서 열리는 커튼"),
    9: ("Wedge", dict(family_mode=8, ml_shape=3, ml_layers=6, ml_ang=36, ml_ang2=-36, ml_stag=52,
                      ml_ease=2, ml_border=3, ml_bcol="bafff5"),
        "两条斜边交汇成楔形|Two angled edges form a wedge|二つの斜辺が作るくさび形|두 사선이 만나는 쐐기 모양"),
    10: ("Iris-blades", dict(family_mode=2, p2_sub_mode=1, sht_blades=7, sht_twist=98, sht_feather=2, p2_tr_ease=1),
         "七叶光圈旋转打开|Seven iris blades twist open|回転して開く7枚羽根の絞り|회전하며 열리는 7날 조리개"),
    12: ("Circle-hex", dict(family_mode=8, ml_shape=1, ml_layers=6, ml_ang=24, ml_stag=62, ml_ease=1,
                            ml_border=3, ml_bcol="fff2d2"),
         "圆形和六边形交替扩张|Alternating circles and hexagons|円と六角形が交互に拡大|원과 육각형이 번갈아 확장"),
}


RHYTHM_CYCLES = {"4窓リレー", "主窓と裏拍コーナー", "列ごとにクローズアップ", "2色刷りローテーション"}


def build_chapter(chapter, shots, files, index):
    items = []
    cursor = 0
    for seq,(key, title, data) in enumerate(shots,1):
        ident, ext, _ = SCRIPTS[key]
        orbit = key == "空間曲線カメラ" and title == "Dolly"
        points = None
        if key == "空間曲線カメラ":
            points = ORBIT_FRAMES if orbit else (0,18,45,71,89)
        length = points[-1]+1 if points else SPAN
        if key == "BPM同期MAD" and data.get("音MADプリセット") in RHYTHM_CYCLES:
            # At 120 BPM the previous 23 cuts leave us on beat 69.
            # Cue the next complete eight-beat phrase with a count-in.
            length = FPS * 4
            beat_frames = FPS // 2
            count = (-cursor % length) // beat_frames
            for remaining in range(count, 0, -1):
                items.append((0,cursor,beat_frames,[shape("背景",128,"101425"),draw()],None))
                items.append((5,cursor,beat_frames,[text(str(remaining),155,CITRUS),draw()],None))
                cursor += beat_frames
        effects = build_object(key, data, orbit=orbit)
        number = f"ABX-{chapter[:2]}-{seq:02}"
        names = [lang.get(ident, key) for lang in NAMES]
        zh = re.sub(r'[<>:"/\\|?*]', "-", names[0]).strip()[:24]
        preset = f"{number} {zh} {title}.object"
        if ext == ".scn2" and seq == 1:
            cut(items,0,key,"Before",[],cursor)
            cursor += SPAN
        i = seq if ext == ".scn2" else seq-1
        cut(items,i,key,title,effects,cursor,length,points=points)
        files[PRESETS/preset] = serialize("Object",effects,27 if ext==".scn2" else length,points=points)
        index.append((number,chapter,cursor,ident,ext,names,preset,data))
        cursor += length
        if chapter == "11_Transitions" and seq in SHAPE_INSERTS:
            label, params, _ = SHAPE_INSERTS[seq]
            cut(items,i,key,label,[fx(key,**params)],cursor,extra=True)
            cursor += SPAN
    files[OUT/(chapter+".aup2")] = assemble(chapter,items)


def build():
    files, index, covered = {}, [], set()
    for chapter, shots in recipes().items():
        covered.update(key for key, _, _ in shots)
        build_chapter(chapter, shots, files, index)
    files[OUT/"15_Motion_Studio.aup2"] = studio()
    files[OUT/"16_Midpoints.aup2"] = midpoint_study()
    if PUBLIC-covered:
        raise ValueError(f"Missing menu entries {PUBLIC-covered}")
    cues = gallery_studios.extend(sys.modules[__name__], files)
    files[OUT/"Gallery.html"] = gallery(index).replace("<!--studios-->", cues)
    print("Shots",len(index),"unique",len(covered),"public",len(PUBLIC),
          "projects updated",len(files)-len(index)-1, Counter(x[4] for x in index))
    return files


def gallery(rows):
    page = Path(__file__).with_name("gallery.html").read_text("utf-8")
    curves = sample_curves()
    links = []
    markup = []
    for number, chapter, frame, ident, ext, names, preset, data in rows:
        if chapter not in links:
            links.append(chapter)
        t = frame//FPS
        details = (" · ".join(f"{k} = {v}" for k,v in data.items() if k!="effect.name")
                   if isinstance(data,dict) else data)
        title = preset.removesuffix(".object").split(" ")[-1].replace("-"," ")
        lang = "".join(f"<span lang='{code}'>{escape(n)}</span>"
                       for code,n in zip(("zh","en","ja","ko"), names))
        chart = ""
        if ident == SCRIPTS["かんたん緩急"][0]:
            idx = int(data.split("|")[1].split(",")[0])
            points = " ".join(f"{x},{67-v*49:.2f}" for x,v in enumerate(curves[idx]))
            chart = (f'<svg viewBox="-3 -8 126 101" width="116" role="img" aria-label="Curve {idx}">'
                     '<path d="M0 18H120V67H0Z M0 67L120 18" fill="none" stroke="#4a5979"/>'
                     f'<polyline points="{points}" stroke="#fdd676" stroke-width="2.1" fill="none"/></svg>')
        markup.append(f'<tr data-cat="{ext}" data-project="{chapter}"><td><a href="{chapter}.aup2">'
                      f'{number}</a><small>{t//60:02}:{t%60:02} · F{frame}</small></td>'
                      f'<td><b>{escape(title)}</b><small>{ext[1:].upper()}</small>{chart}</td>'
                      f'<td>{lang}<small>{escape(ident)}</small></td>'
                      f'<td><details><summary>{escape(preset)}</summary>{escape(details)}</details></td></tr>')
    options = "".join(f'<option value="{c}">{c.replace("_"," ")}</option>' for c in links)
    return page.replace("<!--projects-->",options).replace("<!--rows-->","\n".join(markup))


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--check",action="store_true")
    args = ap.parse_args()
    files = build()
    stale = set(PRESETS.glob("ABX-*.object")) - set(files)
    if stale:
        raise SystemExit(f"Review obsolete generated preset names manually: {stale}")
    for path,content in files.items():
        if args.check:
            if not path.exists() or path.read_text("utf-8") != content:
                raise SystemExit(f"Out of date: {path}")
        elif not path.exists() or path.read_bytes() != content.encode("utf-8"):
            path.write_bytes(content.encode("utf-8"))


if __name__ == "__main__":
    main()

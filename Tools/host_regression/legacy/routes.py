"""Isolated AviUtl 1.x calls for the outstanding legacy IDs. Never change the originals."""

import csv
import math
import os
import re
import shutil
import sys
from pathlib import Path

from host1 import init, legacy, original, project, render, target

GROUPS = [
    [
        31,
        119,
        128,
        129,
        131,
        139,
        140,
        141,
        142,
        143,
        152,
        153,
        166,
        167,
        168,
        170,
        179,
        180,
        181,
        182,
        183,
        193,
    ],
    [176, 177, 178, 208, 209, 213, 214, 215],
    [200, 201, 202, 204, 205, 263, 264, 265, 305, 308],
    [733],
    [1134],
    [268, 269, 270, 271, 272],
    [364, 368, 370, 376, 382],
    [57],
    [98, 111, 116, 117, 147, 862, 883, 940],
    [188, 236, 249, 250, 286, 287, 288, 864],
    [342, 278, 279, 280, 281, 282],
    [1113, 1114, 1115, 1116, 1117, 1118, 1119],
    [85, 125, 156, 157, 160, 283, 284, 887],
    [296, 297, 298, 331, 334, 335, 340, 341, 414, 817, 853],
    [210],
    [211],
    [212],
    [203],
]
# Preserve historical group numbers and old full-suite fixtures. Groups
# 10 and 11 depend on model conversion and the gradient editor.
INCLUDE_OPTIONAL = os.environ.get("AUL2_QA_INCLUDE_OPTIONAL") == "1"
SELECTED = {j: ids for j, ids in enumerate(GROUPS) if INCLUDE_OPTIONAL or j not in (10, 11)}
CASE_IDS = {i for group in SELECTED.values() for i in group} | {56}
COUNT_NATIVE = {
    190, 207, 268, 269, 270, 271, 272, 364, 368, 370, 376, 382, 677,
    697, 708, 722, 729, 730, 733, 1105, 1134,
}
# These filters benefit from real color variance. The legacy DLLs can also
# fail at shutdown when allowed to start multiple OpenMP workers in ExEdit.
COLOR_FIXTURE = {207, 677}
# Use the library beside the owner. PixelSorter_s has two distinct copies.
PIXEL_DLLS = {
    151: "gradationmapping", 171: "UVmapping", 172: "UVmapping", 173: "UVmapping",
    185: "imageLoader", 190: "Modulator", 191: "PixelSorter_s",
    206: "kakeami", 207: "kakeami", 316: "irozure_ri", 317: "irozure_ri",
    328: "dithering", 343: "mosaic", 346: "LensDistortion", 351: "hagikora",
    358: "dimensionize",
    **dict.fromkeys(range(739, 742), "T_RandomBlur_Module"),
    **dict.fromkeys(range(742, 749), "T_RotBlur_Module"),
    772: "T_Familiar_Module", 773: "T_Familiar_Module",
    787: "T_LineFill_Module", 788: "T_LineFill_Module", 870: "T_CrackedGlass_Module",
    897: "T_LineExtra_Module", 899: "T_RoughLine_Module", 911: "T_PolarConversion_Module",
    916: "T_Sketch_Module", 917: "T_burning_Module", 926: "T_Framing_Module",
    931: "T_R_gradation", 933: "T_Alpha_Module", 934: "T_Alpha_Module",
    **dict.fromkeys(range(1038, 1045), "AviPhysics2D_v1"),
    1045: "OpticsCompensation_s", 1046: "PixelSorter_s",
    1047: "RadialWipe_s", 1048: "RadialWipe_s",
}
sys.path.insert(0, str(project / "Tools"))
from check_legacy_workflows import ROUTES, controls, load_sources

old, _, modules = load_sources(original)
keys = {
    int(r["id"]): (r["legacy_file"], r["legacy_section"])
    for r in csv.DictReader(ROUTES.open(encoding="utf8"))
}


def code(i):
    return old[keys[i]].replace("\r", "")


def model(d):
    import struct

    pack = struct.pack
    model = bytearray(pack("<3sf20s256sI", b"Pmd", 1.0, b"triangle", b"qa", 3))
    for x, y, u, v in [(-4, -3, 0, 0), (0, 4, 0.5, 1), (4, -3, 1, 0)]:
        model.extend(pack("<8fHHBB", x, y, 0, 0, 0, -1, u, v, 0, 1, 100, 0))
    model.extend(
        pack("<I3HI11fBBI20sH", 3, 0, 1, 2, 1, 0.8, 0.4, 0.2, 1, 1, 0, 0, 0, 0.1, 0.1, 0.1, 255, 0, 3, b"", 3)
    )
    for i in range(3):
        model.extend(
            pack("<20sHHBH3f", f"joint{i}".encode(), (i - 1) & 65535, (i + 1) % 3, 0, 0, 0, i + 1, i)
        )
    model.extend(bytes(2 + 2 + 1 + 1 + 4 + 1 + 1000 + 4 + 4))
    (d / "fixture.pmd").write_bytes(model)


def parse_model(d):
    # Only handle the small, known fixture produced by model(). No external files.
    import struct

    data = (d / "fixture.pmd").read_bytes()
    off = 283

    def read(fmt):
        nonlocal off
        vals = struct.unpack_from("<" + fmt, data, off)
        off += struct.calcsize("<" + fmt)
        return vals

    def lua(arr):
        return "{" + ",".join(map(str, arr)) + "}"

    def index(x):
        return 0 if x == 65535 else x + 1

    (n,) = read("I")
    vs = [read("8fHHBB") for _ in range(n)]
    face = [index(read("H")[0]) for _ in range(read("I")[0])]
    mats = []
    for _ in range(read("I")[0]):
        mat = read("11fBBI20s")
        col = sum(round(v * 255) << (16 - 8 * j) for j, v in enumerate(mat[:3]))
        mats.append(lua([mat[3], mat[13], '""', 0, 0, col]))
    bones = []
    for _ in range(read("H")[0]):
        bone = read("20sHHBH3f")
        bones.append(lua([index(bone[1]), index(bone[2]), *bone[-3:]]))
    pos = ",".join(
        k + "=" + lua(index(v[i]) if i == 8 else v[i] for v in vs)
        for k, i in zip(["x", "y", "z", "u", "v", "bone"], [0, 1, 2, 6, 7, 8])
    )
    (d / "qa_model.lua").write_text(
        "return function() return {" + pos + "}," + lua(face) + "," + lua(mats) + "," + lua(bones) + " end",
        encoding="ascii",
    )


def prepare(d, ids):
    import struct

    from PIL import Image

    other = Path(os.environ["AUL2_QA_EXTRAS"])
    for file in ["extbuffer.lua", "extbuffer_core.dll", "script/[93]/fan_clipping.lua"]:
        shutil.copyfile(other / file, d / Path(file).name)
    (d / "images").mkdir()
    for k in range(3):
        Image.new("RGB", (64, 64), (25 + k * 100, 190, 60)).save(d / "images" / f"im{k}.jpg")
    if 185 in ids:
        Image.new("RGBA", (64, 64), (25, 190, 60, 255)).save(d / "texture.png")
    if 681 in ids:
        Image.new("RGB", (17, 17), (64, 128, 238)).save(d / "mask.bmp")
    if COLOR_FIXTURE.intersection(ids):
        import numpy as np

        pixels = np.random.default_rng(2731).integers(0, 256, (64, 64, 3), dtype="uint8")
        Image.fromarray(pixels).save(d / "read.bmp")
    (d / "video").mkdir()
    os.link(d / "base.avi", d / "video" / "clip.avi")
    (d / "camera.vmd").write_bytes(
        b"Vocaloid Motion Data 0002".ljust(30, b"\0")
        + "カメラ・照明".encode("cp932").ljust(20, b"\0")
        + struct.pack("<III", 0, 0, 2)
        + b"".join(
            struct.pack("<I7f24sIB", k, -20.0, k / 5, 0, 0, 0, 0, 0, bytes([20, 107, 20, 107] * 6), 45, 0)
            for k in [0, 30]
        )
        + bytes(12)
    )
    if set(ids).intersection(GROUPS[10]):
        model(d)
        parse_model(d)
    if set(ids).intersection(GROUPS[11]):
        shutil.copyfile(Path(__file__).with_name("GradationEditor.lua"), d / "GradationEditor.lua")

    (d / "script").mkdir()
    for name in ["rikky_memory.auf", "rikky_module.dll"]:
        shutil.copyfile(legacy / name, d / name)
    if any(665 <= i <= 691 for i in ids):
        for f in ("ocv_module", "opencv_core300", "opencv_imgcodecs300", "opencv_imgproc300", "opencv_photo300"):
            shutil.copyfile(legacy / (f + ".dll"), d / (f + ".dll"))
    for i in ids:
        if i in PIXEL_DLLS:
            name = PIXEL_DLLS[i] + ".dll"
            src = (original / keys[i][0]).with_name(name)
            if not src.exists():
                (src,) = original.rglob(name)
            if (d / name).exists() and (d / name).read_bytes() != src.read_bytes():
                raise ValueError(f"Incompatible legacy libraries in one group: {name}")
            shutil.copyfile(src, d / name)
    for name in [
        "rikky_tekisuto.dll",
        "aviutl_puppet.dll",
        "T_Filter_Module.dll",
        "T_Color_Module.dll",
        "hkmod.dll",
        "particle_set3.dll",
        "blend_core_r.dll",
        "pmd_aviutl.dll",
        "MMD2AviUtl.dll",
    ]:
        if name == "pmd_aviutl.dll" and not set(ids).intersection(GROUPS[10]):
            continue
        src = next(original.rglob(name))
        shutil.copyfile(src, d / name)
    for p in modules:
        if p.name.isascii() and p.name not in ("mathlib.lua",) and not (d / p.name).exists():
            shutil.copyfile(original / p, d / p.name)
    if {1129, 1133}.intersection(ids):
        shutil.copyfile(d / "hkBlend.lua", d / "script/hkBlend.lua")


def fx(i, alt):
    return f"""_name=アニメーション効果
track0=0.00
track1=0.00
track2=0.00
track3=0.00
check0=0
type=0
filter=2
name=q{i}{alt}
param=
"""


def repair(i, s):
    def swap(a, b):
        nonlocal s
        assert s.count(a) == 1, (i, a)
        s = s.replace(a, b)

    if i == 342:
        swap(
            "=pmd_aviutl.load(f)",
            """=pmd_aviutl.load(f)
if not POLYGON_POS_R then
    POLYGON_POS_R,POLYGON_FACE_R,POLYGON_TEXTURE_R,POLYGON_BONE_R=require("qa_model")()
end""",
        )
        swap('require("pmd_aviutl")', 'require("rikky_module");require("pmd_aviutl")')
    if i == 57:
        swap(
            "if (tonumber(version) < 1.1) then",
            "if not rikky_module.audiobuffer or (tonumber(version) and tonumber(version)<1.1) then",
        )
        swap(
            "local channel, samplerate = func.audiobuffer()",
            "local channel, samplerate = rikky_module.audiobuffer()",
        )
        swap(
            "local version = rikky_module.getinfo",
            "func=rikky_module\n\tlocal version = rikky_module.getinfo",
        )
    # Keep curve output local. Do not run the historical installer which rewrites other scripts.
    if i == 334:
        swap("string.find(f:read(),num)", 'string.find(f:read() or "",num)')
        swap('local E=require("easing_rewrite")', 'local E={".",{"."}}')
    if 1113 <= i <= 1119:
        s = s.replace("obj.putpixeldata(data)", "-- Lua adapter writes directly to obj")
    if i == 85:
        swap("obj.darw()", "obj.draw()")
    if i == 111:
        swap("if obj.time==0 then BUFFER", "BUFFER=BUFFER or {}\nif obj.time==0 then BUFFER")
    if i == 125:
        s = re.sub(
            r"\n\s*size,\s*-- 1以上で図形.*?\n\s*spfield\s+--",
            "\n        {size,d_col,1,fig},\n        spfield --",
            s,
            flags=re.DOTALL,
        )
    if i == 156:
        swap("local vX, vY, vZ=0", "local vX, vY, vZ=0,0,0")
    if i == 185:
        # The input is a 64 px fixture. Avoid allocating the entire editor
        # maximum in the old image loader's temporary buffer.
        swap('local sw, sh = obj.getinfo("image_max")', 'local sw, sh = 128, 128')
        swap('local DEBUG = true', 'local DEBUG = false')
    if i == 160:
        start = s.index("local depth = n")
        end = s.index("local z = 0", start)
        s = (
            s[:start]
            + """n=math.min(8,math.max(0,math.floor(n)))
local areas, grided_areas = {}, {}
local function split(level,x0,y0,x1,y1,gx0,gy0,gx1,gy1)
    if level>n then
        areas[#areas+1]=Area.new(x0,y0,x1,y1)
        grided_areas[#grided_areas+1]=Area.new(gx0,gy0,gx1,gy1)
        return
    end
    local shift=math.floor(seedAF)
    local t=seedAF-shift
    if E and E.easing then t=E.easing(easing,t,0,1,1) end
    local cuts={0}
    for k=0,1 do
        local j=#areas+1+k
        local function nextcut(off)
            return obj.rand(k*resolution/2,(k+1)*resolution/2,j,seed+level*maxSeedAF+shift+off)/resolution
        end
        cuts[k+2]=math.max(0,math.min(1,(1-t)*nextcut(0)+t*nextcut(1)))
    end
    cuts[4]=1
    for k=1,3 do
        if level%2==1 then
            split(level+1,x0,y0+(y1-y0)*cuts[k],x1,y0+(y1-y0)*cuts[k+1],
                  gx0,gy0+(gy1-gy0)*(k-1)/3,gx1,gy0+(gy1-gy0)*k/3)
        else
            split(level+1,x0+(x1-x0)*cuts[k],y0,x0+(x1-x0)*cuts[k+1],y1,
                  gx0+(gx1-gx0)*(k-1)/3,gy0,gx0+(gx1-gx0)*k/3,gy1)
        end
    end
end
split(1,0,0,sizeX,sizeY,0,0,sizeX,sizeY)
"""
            + s[end:]
        )
    if i in (263, 264):
        swap(
            'local exobj = rikky_module.getinfo("text",0)',
            """local exobj = rikky_module.getinfo("text",0)
if type(exobj)~="table" then exobj={} end
exobj.spacing_x=exobj.spacing_x or 0
exobj.spacing_y=exobj.spacing_y or 0
exobj.align=exobj.align or 0""",
        )
    if i == 283:
        swap("local _au2_rod =", "_au2_rod =")
        s = 'local _au2_rod=require("mathlib").rodrigues_rotate\n' + s
    if i == 284:
        swap("if flag==1 then\nLINE_R_A_S_POS=nil\nend", "-- keep anchors until the reader has consumed them")
    if i == 887:
        s, count = re.subn(r"function\(([^\n]*)\.\.\.\)", r"function(\1...)\nlocal arg={...}", s)
        assert count == 3
    if i == 940:
        swap("for i=i_s,h_num", "for i=1,h_num")
    return s


def audio_reference(name, n):
    # Both groups start at their own local frame zero in this version
    # of the DLL. Cover its entire source timeline, including offset +1.
    d = target(name + "-ref")
    src = init(d, 320, 240, 2 * n)
    prepare(d, [57])
    (d / "check-pcm.marker").touch()
    for alt in (0, 1):
        (d / f"script/q57{alt}.anm").write_text(script(57, alt, d), encoding="cp932", newline="\r\n")
        src += fixture(alt, 1, 2 * n, 57, alt).replace("layer=1", f"layer={1 + alt}")
    render(d, src, 25)
    return d


def check_audio(raw, smoothed, reference, n):
    def spectra(folder, neighbors=False):
        rows = {}
        path = folder / ("neighbors.tsv" if neighbors else "spectrum.tsv")
        for line in path.read_text("ascii").splitlines():
            fields = line.split("\t")
            count = 3 if neighbors else 2
            key = tuple(map(int, fields[:count]))
            values = tuple(map(float, fields[count:]))
            if len(values) != 16 << key[0] or not all(map(math.isfinite, values)):
                raise ValueError("invalid spectrum")
            if key in rows and values != rows[key]:
                raise ValueError("repeated frame drift")
            rows[key] = values
        return rows

    ref = spectra(raw)
    extended = spectra(reference)
    if set(extended) != {(alt, f) for alt in (0, 1) for f in range(2 * n)}:
        raise ValueError("reference spectrum missing")
    with (reference / "calls.tsv").open(encoding="cp932") as stream:
        calls = list(csv.reader(stream, delimiter="\t", quoting=csv.QUOTE_NONE))
    if not calls or any(row[3] != "true" for row in calls):
        raise ValueError("reference entry failed")
    smooth = spectra(smoothed)
    inputs = spectra(smoothed, True)
    if len(inputs) != 6 * n or len(ref) != 2 * n or len(smooth) != 2 * n:
        raise ValueError("unexpected frame count")
    checked = 0
    for alt in (0, 1):
        for fr in range(n):
            values = []
            for off in (-1, 0, 1):
                data = inputs[alt, fr, off]
                key = alt, max(0, fr + off)
                if data != extended[key] or (key[1] < n and data != ref[key]):
                    raise ValueError(("neighbor", alt, fr, off, data[:2], extended[key][:2]))
                checked += 1
                values.append(data)
            if not all(
                math.isclose(sum(trio) / 3, x, abs_tol=1e-9) for trio, x in zip(zip(*values), smooth[alt, fr])
            ):
                raise ValueError("smoothing mismatch")
    print("Native neighbor reads", len(inputs), "cross-checked", checked)


def script(i, alt, d, smooth=False):
    def label(p):
        return "[[" + str(d / p) + "]]"

    extra = {
        51: 'require("easing")',
        151: 'imagepath=[[.\\images\\im0.jpg]]; obj.copybuffer("cache:GM"..obj.track0,"obj")',
        681: 'file="mask.bmp"',
        735: 'require("T_Filter_Module")',
        1121: 'require("hkmod")',
        1126: 'require("hkmod")',
        1128: 'require("hkmod")',
        1142: 'str="A"' if alt else "",
        185: r'file=[[.\texture.png]]',
        186: "Aodaruma_kerning_pos={-.8,0,-.4,.1,.4,.1,.8,0}",
        188: "path=" + label("images"),
        236: "file=" + label("video/clip.avi"),
        249: "path=" + label("images/im0.jpg"),
        250: "path=" + label("video/clip.avi"),
        286: "p=" + label("images") + ";tie=" + label("images/im0.jpg"),
        288: "p=" + label("images/im0.jpg"),
        342: "file=[[.\\fixture.pmd]]",
        864: "file=" + label("camera.vmd"),
        334: "getg=0;pos={35,42}",
        141: "obj.track2=obj.track3",
        203: 'img1="1"',
        200: "obj.track0=70" if alt else "",
        180: 'require("rikky_module");rikky_module.image("w",obj.track0)',
        178: 'require("rikky_module");rikky_module.image("w",obj.track0)',
        181: 'require("rikky_module");rikky_module.image("w",obj.track0)',
        179: 'require("rikky_module")',
        153: "bp={-150,0,-50,0,50,0,150,0,210,0,250,0}",
        125: 'require("rikky_module")',
        284: "LINE_R_A_S_POS={}",
        287: "ex={2,1}" if alt else "ex={1}",
        883: 'require("extbuffer");extbuffer.write(1)',
        862: 'require("extbuffer");extbuffer.write(1)',
    }.get(i, "")
    parents = {
        85: [83],
        157: [154],
        164: [163],
        249: [246],
        250: [246],
        265: [336],
        335: [336],
        414: [418],
        817: [816],
        141: [139],
        140: [139],
        142: [139],
        153: [152],
        296: [298],
        297: [298],
        278: [342],
        279: [342],
        280: [342],
        281: [342],
        282: [342],
        287: [286],
        172: [171],
        173: [171, 172],
        207: [206],
        726: [724, 725],
        788: [787],
        1038: [1044],
        1039: [1044, 1038, 1044],
        1040: [1044],
        1041: [1044, 1040],
        1042: [1044, 1040, 1041],
        1043: [1044, 1040, 1041, 1042, 1044],
    }
    front = ""
    for j in parents.get(i, []):
        if j == 1044 and front:
            # Reuse the controller body. Inlining it twice exceeds the
            # 32 KiB size limit in the legacy script reader.
            front += "_qa_world()\n"
            continue
        setup = controls(
            code(j),
            bool(alt),
            {
                342: "file=[[.\\fixture.pmd]]",
                286: "p=" + label("images") + ";tie=" + label("images/im0.jpg"),
            }.get(j, ""),
        )
        parent = repair(j, code(j))
        if j == 152:
            # A successful cache write returns from 152, not its consumer.
            parent = "local function save_toon()\n" + parent + "\nend\nsave_toon()"
        if j == 342:
            parent = parent[: parent.rindex("if rikky_module==nil")] + 'require("rikky_module")'
        if j == 154:
            setup += "\ninfo=1"
        if j == 246:
            setup += "\npos={-110,-60,-50,30,100,50}"
        if j == 816:
            setup += "\ninum=1"
            parent = parent[: parent.rindex('if obj.getoption("script_name"')]
        if j == 1044:
            # The controller ends by replacing the texture with a debug
            # guide. Keep the measured object's pixels for the next stage.
            setup += '\nobj.copybuffer("cache:qa_body","obj"); obj.check0=false'
            front += ('local function _qa_world()\n' + setup + '\n' + parent
                      + '\nobj.copybuffer("obj","cache:qa_body")\nend\n_qa_world()\n')
            continue
        front += "do\n" + setup + "\n" + parent + "\nend\n"

    body = repair(i, code(i))
    # Invoke the actual native entry point and record a successful return.
    if i in COUNT_NATIVE:
        body, n = re.subn(
            r"(?m)^(\s*(?:[\w,]+\s*=\s*|obj\.putpixeldata\(\s*)?)"
            r"((?:aviutl_puppet|particle_set3|T_Filter_Module|T_Color_Module|hkmod|Modulator|kakeami|ocv_module)\.\w+)\(",
            r"\1_qa_invoke(\2,",
            body,
        )
        if not n:
            raise ValueError(i)
        body = re.sub(r"(_qa_invoke\([\w.]+),\)", r"\1)", body)
    if i == 85:
        body += "\nassert((REFLECTION.light[obj.layer]==nil)==obj.check0)"
    if i in (141, 142):
        extra += """
obj.alpha=1
if obj.track3==2 then
    isLumi=0
    obj.track0=0
    obj.track1=1
    local slot=DB[obj.track3]
    local f=math.floor(obj.frame/slot.speed)
    for k=0,1 do
        obj.load("figure","四角形",0x86c14b,80-48*k)
        rikky_module.image("w","BS:"..obj.track3..":"..((f+k)%slot.n+1))
    end
end"""
    if i == 157:
        extra = "obj.track2=obj.layer"
    if 1113 <= i <= 1119:
        front += 'require("GradationEditor")\n'
        if alt:
            front += "for k=1,3 do GradationEditor.SetGradationData(k,{{point=0,value=0xff3366},{point=100,value=0x33ccff}},{{point=0,value=100},{point=100,value=42}}) end\n"
        if i in (1116, 1119) and alt:
            front += "local previousWrites=GradationEditor.writes\n"
            body += "\nassert(GradationEditor.writes==previousWrites+1)"
    if i == 57:
        extra = "obj.track2=0;smooth=" + str(int(smooth))
        if smooth:
            # Preserve the three real relative reads. Capture their inputs to
            # check the average without substituting the cached spectra.
            token = "if (logarithmic) then"
            trace = f"""
local out=assert(io.open("neighbors.tsv","a"))
for k=1,3 do
  out:write("{alt}\\t",obj.frame,"\\t",k-2,"\\t",table.concat(buf[k][1],"\\t"),"\\n")
end
out:close()
"""
            start = body.index(token, body.index("local buf = {"))
            body = body[:start] + trace + body[start:]
        body += f"""
assert(#AUDIOBUF>0 and #AUDIOBUF.pcm>0 and AUDIOBUF.mean>=0)
local out=assert(io.open("spectrum.tsv","a"))
out:write("{alt}\\t",obj.frame,"\\t",table.concat(AUDIOBUF.org,"\\t"),"\\n")
out:close()
return AUDIOBUF.mean
"""
    prefix = front + controls(body, bool(alt), extra)
    if i in COLOR_FIXTURE:
        prefix = ('obj.load("image","read.bmp")\nlocal rw,rh=obj.getpixel()\n'
                  'assert(rw==64 and rh==64)\n' + prefix)
    if i == 170:
        body += '\nassert(ST[l].data.light_num==1 and ST[l].size==obj.track1)'
    if i in (45, 51, 52, 161, 162, 164, 165, 186, 259, 260, 273, 274, 275):
        # Several scripts use pcall(require,...). Fail closed on the
        # optional library too instead of counting the no-module branch.
        prefix = 'require("rikky_module")\nassert(rikky_module)\n' + prefix
    if i == 172:
        body += '\nif obj.check0 then assert(UVMR[obj.track0].d and UVMR[obj.track0].w>0) end'
    if i == 185:
        # The old cache restores the image buffer before updating obj.w/h.
        body += """
local rw,rh=obj.getpixel()
local red,green,blue,alpha=obj.getpixel(32,32,"rgb")
assert(status1 and status2 and rw==128 and rh==128)
assert(red==25 and green==190 and blue==60 and alpha==255)
"""
    if i in (592, 604):
        body += '\nassert(ok and tcm and tcm.binarization)'
    if i == 284:
        body += '\nlocal x,y,z=LINE_R_A_S_POS.get(obj.totaltime*0.5)\nassert(x and y and z)'
    if i in (286, 287):
        body += '\nassert(LINE_R_P.n>0 and LINE_R_P.path[1][2]~="")'
    if i == 1130:
        body += '\nassert(data and dw>0 and dh>0)'
    if i == 788:
        body += '\nassert(tonumber(_T_LineFill_last_x) and tonumber(_T_LineFill_last_y))'
    if 1038 <= i <= 1043:
        expected = "ap21_OBJECT_DYNAMIC" if i <= 1039 else "ap21_OBJECT_STATIC"
        body += f"""
local shapeData=assert(ap21Objects[tostring(obj.layer)])
assert(shapeData.shape==ap21_SHAPE_BOX and shapeData.type=={expected})
assert(shapeData.sizeX>0 and shapeData.sizeY>0 and shapeData.rz==shapeData.rz)
"""
    if i == 1135:
        body += '\nassert(Mojibake("ABC")=="ABC")'
    if i == 190:
        # The Modulator dialog variable is named type. It must not shadow
        # the Lua builtin in the following effect on the same timeline.
        prefix = "local type=type\n" + prefix
    return f"""local _qa_native=0
local function _qa_invoke(fn,...)
    _qa_native=_qa_native+1
    return fn(...)
end
local function _test()
{prefix}
{body}
end
local _ok, _err=pcall(_test)
if _ok and {int(i in COUNT_NATIVE)}==1 and _qa_native==0 then _ok=false; _err="native entry not called" end
local _f=io.open("calls.tsv","a")
if _f then
  _f:write("{i}\\t{alt}\\t",obj.frame,"\\t",tostring(_ok),"\\t",tostring(_err):gsub("[%c]"," "),"\\t",obj.w,"\\t",obj.h,"\\t",obj.alpha,"\\t",obj.ox,"\\t",obj.oy,"\\t",tostring(rikky_module~=nil),"\\n")
  _f:close()
end
"""


def fixture(idx, fr, length, i, alt):
    out = f"""[{idx}]
start={fr}
end={fr + length - 1}
layer=1
overlay=1
camera=0
[{idx}.0]
_name=図形
サイズ=64
縦横比=0.0
ライン幅=4000
type=1
color=85d932
name=
[{idx}.1]
{fx(i, alt)}[{idx}.2]
_name=標準描画
X=0.0
Y=0.0
Z=0.0
拡大率=100.00
透明度=0.0
回転=0.00
blend=0
"""
    if i in (186, 200, 201, 202, 203, 204, 205, 263, 264, 265, 305, 308):
        out = (
            out[: out.index("_name=図形")]
            + "_name=テキスト\nサイズ=32\n表示速度=0.0\n文字毎に個別オブジェクト=1\nfont=MS UI Gothic\ncolor=ffffff\ntext="
            + ("ABCDEF" if i == 200 else "ABCD").encode("utf-16-le").hex().ljust(4096, "0")
            + "\n"
            + out[out.index(f"[{idx}.1]") :]
        )
    if i in (111, 179, 203, 817):
        layer = (1 + alt) if i == 111 else 1
        under = out[: out.index(f"[{idx}.1]")] + out[out.index(f"[{idx}.2]") :].replace(
            f"[{idx}.2]", f"[{idx}.1]"
        )
        under = under.replace("layer=1", f"layer={layer}").replace("X=0.0", "X=28.0")
        if i in (203, 817):
            under = (
                under.replace("X=28.0", "X=600.0")
                .replace("type=1", "type=0")
                .replace("サイズ=64", "サイズ=84")
            )
        out = under + out.replace("layer=1", "layer=3").replace(f"[{idx}", f"[{idx + 1}")
    return out


def track():
    return (
        """--param:0
local function eval()
"""
        + code(56)
        + """
end
local param=obj.getpoint("param")
local ok,v=pcall(eval)
local f=io.open("calls.tsv","a")
f:write("56\\t",param,"\\t",obj.frame,"\\t",tostring(ok),"\\t",tostring(v),"\\t",obj.w,"\\t",obj.h,"\\t",obj.alpha,"\\t",obj.ox,"\\t",obj.oy,"\\t",tostring(rikky_module~=nil),"\\n")
f:close()
if ok then return v else return 0 end
"""
    )


def evidence(d, ids, length):
    expected = set(ids)
    if 57 in ids:
        expected.add(56)
    records = {i: [] for i in expected}
    with (d / "calls.tsv").open(encoding="cp932", errors="replace", newline="") as stream:
        for row in csv.reader(stream, delimiter="\t", quoting=csv.QUOTE_NONE):
            i = int(row[0])
            records[i].append(row)
    for i, rs in records.items():
        observed = {(int(x[1]), int(x[2])) for x in rs if x[3] == "true"}
        bad = [x[:5] for x in rs if x[3] != "true"]
        if bad or observed != {(a, f) for a in (0, 1) for f in range(length)}:
            raise ValueError(f"{d.name}, id={i}, {bad[:2]}, {len(observed)}/{length * 2} frame calls")
    if 56 in records:
        for _, alt, frame, _, value, *_ in records[56]:
            if alt == "0" and frame == "0":
                mean = float(next(x[4] for x in records[57] if x[1:3] == [alt, frame]))
                if not math.isclose(float(value), -100 + mean * 200, abs_tol=1e-8):
                    raise ValueError("audio link")
    return records


def length_for(ids):
    if len(ids) == 1 and ids[0] in (210, 211, 212):
        return 172
    if ids == [203]:
        return 100
    if ids == [1134]:
        return 16
    if ids == [268, 269, 270, 271, 272]:
        return 6
    if ids == [364, 368, 370, 376, 382]:
        return 8
    return 2


def trial(name, ids, length=2, smooth=False):
    d = target(name)
    src = init(d, 320, 240, len(ids) * 2 * length)
    prepare(d, ids)
    if 57 in ids:
        (d / "check-pcm.marker").touch()
    count = 0
    for j, i in enumerate(ids):
        for alt in (0, 1):
            idx = j * 2 + alt
            (d / "script" / f"q{i}{alt}.anm").write_text(
                script(i, alt, d, smooth), encoding="cp932", newline="\r\n"
            )
            src += fixture(count, 1 + idx * length, length, i, alt)
            count += 2 if i in (111, 179, 203, 817) else 1
            if i == 57:
                sub = fixture(count, 1 + idx * length, length, 56, alt)
                sub = sub[: sub.index(f"[{count}.1]")] + sub[sub.index(f"[{count}.2]") :].replace(
                    f"[{count}.2]", f"[{count}.1]"
                )
                src += sub.replace("layer=1", "layer=2").replace("X=0.0", f"X=-100.0,100.0,15@qa56,{alt}")
                count += 1
                (d / "script" / "qa56.tra").write_text(track(), encoding="cp932", newline="\r\n")
    render(d, src, 25, single_thread_omp=bool(COLOR_FIXTURE.intersection(ids)))
    calls = evidence(d, ids, length)
    print("Verified", sorted(calls))
    if ids == [57] and not smooth:
        trial(name + "-smooth", ids, length, True)
        check_audio(d, d.with_name(d.name + "-smooth"), audio_reference(name, length), length)


if __name__ == "__main__":
    if len(sys.argv) < 2:
        raise SystemExit("Usage: routes.py prefix [group-number ...]")
    for j in list(map(int, sys.argv[2:])) or SELECTED:
        trial(f"{sys.argv[1]}-{j:02}", GROUPS[j], length_for(GROUPS[j]))

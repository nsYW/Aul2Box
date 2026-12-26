"""Secondary observations for entries whose first two BGR outputs were identical."""

import csv
import json
import os
import sys
from pathlib import Path

import numpy as np
from host1 import init, render, target
from routes import code, controls, fixture, fx, keys, prepare, repair, script

BATCHES = [
    [
        85,
        128,
        129,
        131,
        143,
        152,
        153,
        156,
        177,
        178,
        179,
        180,
        181,
        182,
        204,
        205,
        236,
        284,
        286,
        287,
        288,
        298,
        341,
        864,
        940,
    ],
    [269, 270, 272],
    [368, 370],
]


def state(i, a, d):
    # Observe real writes and reads. Do not use the selected input as an observation.
    pre, post = "", ""
    if i == 85:
        pre = "REFLECTION.light[obj.layer]=nil"
        post = 'local t=REFLECTION.light[obj.layer]; return t and table.concat(t,",") or "removed"'
    if i == 128:
        post = "return TDO.lights[obj.layer].damping"
    if i == 129:
        pre = (
            "do\n"
            + controls(code(128), False, "")
            + "\n"
            + code(128)
            + "\nend\nobj.track0=80;obj.track1="
            + str(100 + 300 * a)
        )
        post = "return TDO.materials[obj.layer].light[1].specular.shininess"
    if i == 131:
        post = "local g=TDO.glasses[obj.layer];return g.lens..g.blur..':'..g.zoom"
    if i == 143:
        pre = "CD={};obj.check0=true;obj.track0=" + str(40 * a)
        post = "return CD[obj.track3].x"
    if i == 152:
        pre = 'require("rikky_module");rikky_module.image("c","OT1");rikky_module.image("c","OT32");obj.check0=true;obj.load("figure","四角形",0x6688cc,48)'
        post = 'obj.load("figure","円",0x234567,16);rikky_module.image("r","OT1");return obj.w'
    if i == 153:
        pre = """require("rikky_module");obj.track0=1;obj.track1=3;obj.track3=0;obj.check0=false
for k=1,3 do obj.load("figure","四角形",k*0x483628,64);rikky_module.image("w","OT"..k) end
obj.load("figure","四角形",0x55bb66,64)
bp=""" + ("{-110,0,-60,0}" if a else "{50,0,100,0}")
    if i == 156:
        pre = "obj.check0=true;obj.ox=48;obj.track0=" + str(a * 100)
    if i in (177, 178, 180, 181):
        pre = """require("rikky_module")
obj.load("figure","四角形",0xf04b37,48);rikky_module.image("w",1)
obj.load("figure","四角形",0x52bf99,82);rikky_module.image("w",2)
obj.load("figure","四角形",0xffffff,12)"""
        if i in (178, 181):
            post = 'rikky_module.image("r",1);local w1=obj.w;obj.load("figure","四角形",0xffffff,12);rikky_module.image("r",2);return w1..":"..obj.w'
    if i in (179, 182, 298):
        pre = 'require("rikky_module");rikky_module.image("c",1);rikky_module.image("c",2)'
        if i == 182:
            pre += (
                ';obj.check0=true;NKDS={};rikky_module.image("c","NKDS:1");rikky_module.image("c","NKDS:2")'
            )
        key = '"NKDS:"..k' if i == 182 else "k"
        post = (
            'local info={}; for k=1,2 do obj.load("figure","四角形",0xffffff,12);rikky_module.image("r",'
            + key
            + ');info[k]=obj.w end;return info[1]..":"..info[2]'
        )
    if i in (204, 205):
        pre = "obj.track0=" + str(24 * a) + ";obj.track1=" + str(10 * a)
        post = 'return obj.w.."x"..obj.h'
    if i == 236:
        pre = "filetable={}"
        other = d / "video" / "clipB.avi"
        if not other.exists():
            os.link(d / "base.avi", other)
        post = "return #filetable"
    if i == 284:
        pre = "obj.track0=3;obj.check0=false;pos={-84,0,0,0," + str(36 * a) + ",0,84,0,0}"
        post = "local x,y,z=LINE_R_A_S_POS.get(obj.totaltime*0.5);return y"
    if i in (286, 287):
        if i == 287:
            pre = "ex=" + ("{2,1}" if a else "{1,2}")
        post = 'return LINE_R_P.n..":"..(LINE_R_P.path[1][2]:match("[^\\\\]+$"))'
    if i == 288:
        pre = "LINE_F_G=nil"
        post = 'return LINE_F_G and LINE_F_G.p..":"..LINE_F_G.w or "flat"'
    if i == 341:
        pre = """obj.setoption("drawtarget","tempbuffer",120,64)
obj.load("figure","四角形",0xee8844,24);obj.draw(-38,0)
obj.load("figure","円",0x55ccee,42);obj.draw(30,0)
obj.load("tempbuffer");obj.setoption("drawtarget","framebuffer")
obj.check0=false;obj.track1=60"""
    if i == 864:
        pre = "obj.track0=100;obj.track2=1;obj.track1=" + str(12 * a)
        post = 'assert(sent,"empty VMD");return sent'
    if i == 940:
        pre = "obj.track0=80;obj.track3=64;obj.track2=" + str(1200 + 2200 * a)
    if i in (368, 370):
        if i == 368:
            pre = "obj.track0=2;obj.track1=3;line={-40,30,0,40," + str(50 * a) + ",0}"
        else:
            pre = "obj.track0=" + str(55 * a) + ";obj.track3=1;pos={" + str(20 + 50 * a) + ",0,0}"
        post = "return snapshot(" + ("plineset" if i == 368 else "{pconset,pconset2}") + ",3)"
    return pre, post


SNAPSHOT = """
local function snapshot(v,depth)
 if type(v)~="table" then return type(v)=="userdata" and "userdata" or tostring(v) end
 if depth==0 then return "..." end
 local r={}
 for k,x in pairs(v) do r[#r+1]=tostring(k).."="..snapshot(x,depth-1) end
 table.sort(r);return table.concat(r,",")
end
"""


def probe(i, a, d):
    pre, post = state(i, a, d)
    s = script(i, a, d)
    if i == 287:
        s = s.replace("local num=math.floor(obj.track0)", "local num=2")
    head = s.index("local function _test()") + len("local function _test()")
    end = s.index("\nend\nlocal _ok, _err=pcall(_test)")
    start = s.index(repair(i, code(i)), head) if i not in (368, 370) else s.index("--track0:", head)
    body = s[start:end]
    if i == 864:
        pre += ";local sent"
        call = 'obj.setoption("camera_param",cam)'
        body = body.replace(
            call, 'sent=table.concat({cam.x,cam.y,cam.z,cam.tx,cam.ty,cam.tz,cam.d},",");' + call
        )
    if i == 940:
        pre += ";local drawn=0"
        body = body.replace("local x_b,y_b,z_b", "drawn=drawn+1;local x_b,y_b,z_b")
        post = "return drawn"
    return (
        SNAPSHOT
        + s[:start]
        + "\n"
        + pre
        + "\nlocal function run_legacy()\n"
        + body
        + "\nend\nrun_legacy()\n"
        + post
        + s[end:]
    )


def puppet_files(d, ids):
    # The DLL identifies a chain by its full CP932 script name. Win32
    # ANSI filename lookup on non-Japanese Windows uses the system ACP.
    parts = []
    for i in [268, *ids]:
        s = code(i).strip()
        act = next(line for line in s.splitlines() if line.startswith("aviutl_puppet."))
        group = {268: "0", 272: "obj.track1"}.get(i, "(obj.track1>4 and 1 or 0)")
        log = f"""local ok,err=pcall(function() {act} end)
local f=assert(io.open("calls.tsv","a"))
f:write("{i}\\t",{group},"\\t",obj.frame,"\\t",tostring(ok),"\\t",tostring(err),
        "\\t",obj.track0,"\\t",obj.track1,"\\t",obj.track2,"\\t",obj.w,"\\t",obj.h,"\\n")
f:close()"""
        parts.append("@" + keys[i][1] + "\n" + s.replace(act, log))
    name = Path(keys[268][0]).name.encode("cp932").decode("mbcs")
    (d / "script" / name).write_text("\n".join(parts), encoding="cp932", newline="\r\n")


def puppet_scene(count, fr, n, i, a):
    # Pin positions stay fixed across the two variants. A third pin
    # makes the influence falloff observable for option 1.
    pins = [(-54, -25), (42, 31)]
    if i == 269:
        pins.append((-5, 12))
    src = ""
    for layer, (x, y) in enumerate(pins, start=1):
        obj = fixture(count, fr, n, i, a)
        obj = obj[: obj.index(f"[{count}.1]")] + obj[obj.index(f"[{count}.2]") :].replace(
            f"[{count}.2]", f"[{count}.1]"
        )
        src += (
            obj.replace("layer=1", f"layer={layer}")
            .replace("X=0.0", f"X={x}.0")
            .replace("Y=0.0", f"Y={y}.0")
            .replace("サイズ=64", "サイズ=2")
        )
        count += 1

    def effect(num, values, params):
        p = fx(num, a).replace(f"name=q{num}{a}", "name=" + keys[num][1] + "@パペットツール(R)")
        for k, v in enumerate(values):
            p = p.replace(f"track{k}=0.00", f"track{k}={v}.00")
        return p.replace("param=", "param=" + params)

    positions = "-18,-10,22,15" + (",-18,21" if i == 269 else "")
    layers = "1,2,3" if i == 269 else "1,2"
    main = effect(268, (len(pins), 1, 10, 10), "p_pos={" + positions + '};p_pin="{' + layers + '}";')
    if i == 269:
        option = effect(i, (1, 4 + 51 * a, 85 * a, 0), "p_cpos={0,0};")
    elif i == 270:
        option = effect(i, (1, 4 + 51 * a, 1 + 8 * a, 0), "p_bpos={-10,0};")
    else:
        option = effect(i, [a] * 4, "")
    obj = fixture(count, fr, n, i, a).replace("layer=1", f"layer={len(pins) + 1}")
    src += obj.replace(f"[{count}.2]", f"[{count}.3]").replace(fx(i, a), main + f"[{count}.2]\n" + option)
    return src, count + 1


def batch(name, j):
    ids = BATCHES[j]
    d = target(name + "-" + str(j))
    n = 4
    src = init(d, 320, 240, 2 * n * len(ids))
    prepare(d, ids)
    if j == 1:
        puppet_files(d, ids)
    count = 0
    for k, i in enumerate(ids):
        for a in (0, 1):
            fr = 1 + (k * 2 + a) * n
            if j == 1:
                scene, count = puppet_scene(count, fr, n, i, a)
                src += scene
            else:
                (d / f"script/q{i}{a}.anm").write_text(probe(i, a, d), encoding="cp932", newline="\r\n")
                src += fixture(count, fr, n, i, a)
                count += 2 if i == 179 else 1
    render(d, src, 25)
    return check(d, ids)


def check(d, ids):
    frames = np.fromfile(d / "output.bgr", np.uint8).reshape(len(ids), 2, 4, -1)
    out = []
    rows = list(
        csv.reader(
            (d / "calls.tsv").read_text("cp932", errors="replace").splitlines(),
            delimiter="\t",
            quoting=csv.QUOTE_NONE,
        )
    )
    expected = {(a, f) for a in (0, 1) for f in range(4)}
    if 269 in ids:
        parents = [r for r in rows if r[0] == "268"]
        if len(parents) < len(ids) * 8 or any(r[3] != "true" for r in parents):
            raise ValueError("Incomplete native puppet chain")
    for k, i in enumerate(ids):
        rs = [r for r in rows if r[0] == str(i)]
        err = next((r[4] for r in rs if r[3] != "true"), None)
        if {(int(r[1]), int(r[2])) for r in rs} != expected:
            err = "incomplete"
        # Re-evaluation is common, particularly for per-character effects.
        vals = [
            [sorted({r[4] for r in rs if int(r[1]) == a and int(r[2]) == f}) for f in range(4)]
            for a in (0, 1)
        ]
        diff = (frames[k, 0] != frames[k, 1]).reshape(4, -1, 3).any(axis=2)
        pix = int(diff.sum())
        state_changed = vals[0] != vals[1]
        kind = "错误" if err else "画面" if pix else "状态" if state_changed else "未观察到变化"
        print(i, kind, pix, err or "")
        out.append(
            [
                i,
                keys[i][1],
                kind,
                pix,
                int(diff.any(axis=1).sum()),
                OBSERVATION[i],
                err or "",
                *map(json.dumps, vals),
            ]
        )
    return out


OBSERVATION = {
    85: "光源登记与清除",
    128: "光源衰减",
    129: "高光指数",
    131: "透镜、模糊和缩放",
    143: "对象位置表",
    152: "写入后固定读取 OT1",
    153: "不同分界点读取三张缓存图",
    156: "带位置偏移的绘制",
    177: "读取已填充槽",
    178: "清除后回读两个槽",
    179: "前景图层写入后回读",
    180: "读取已填充槽",
    181: "清除后回读两个槽",
    182: "命名缓存回读",
    204: "文字输出宽高",
    205: "文字输出宽高",
    236: "文件表长度",
    269: "三针变形的控制范围与非影响度",
    270: "两针变形的范围与层级",
    272: "两针变形的位置、边界与算法选项",
    284: "路径中点采样",
    286: "图片列表长度",
    287: "重排后首张图片",
    288: "渐变登记",
    298: "图像写入后回读",
    341: "分离的两个图形",
    368: "粒子线条参数表",
    370: "粒子控制表",
    864: "传给宿主的相机参数",
    940: "线框绘制次数与输出",
}


def main(name):
    out = target(name + "-report")
    out.mkdir()
    rows = [row for j in range(len(BATCHES)) for row in batch(name, j)]
    with (out / "observed.csv").open("w", encoding="utf-8-sig", newline="") as f:
        writer = csv.writer(f)
        writer.writerow(
            [
                "编号",
                "原入口",
                "变化",
                "变化像素合计",
                "变化帧数",
                "观察内容",
                "错误",
                "A组逐帧状态",
                "B组逐帧状态",
            ]
        )
        writer.writerows(sorted(rows))
    if (
        len(rows) != len(OBSERVATION)
        or {r[0] for r in rows} != OBSERVATION.keys()
        or any(r[2] not in ("画面", "状态") for r in rows)
    ):
        raise ValueError("Incomplete observation, see observed.csv")


if __name__ == "__main__":
    main(sys.argv[1])

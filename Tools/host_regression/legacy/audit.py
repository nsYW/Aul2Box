"""Validate the frame sets. Distinguish invocation from pixel or feature parity."""

import csv
import hashlib
import json
import re
import sys
from collections import defaultdict
from pathlib import Path

import numpy as np
from host1 import here, target
from routes import (
    CASE_IDS,
    ROUTES,
    SELECTED,
    check_audio,
    code,
    evidence,
    keys,
    length_for,
    repair,
)


def signature(arr):
    return hashlib.sha256(arr.tobytes()).hexdigest()


def save(path, rows):
    with path.open("w", encoding="utf-8-sig", newline="") as f:
        csv.DictWriter(f, fieldnames=rows[0]).writeheader()
        csv.DictWriter(f, fieldnames=rows[0]).writerows(rows)


def note(i):
    if i in (56, 57):
        return "原 DLL 直接读取邻帧，与独立单帧频谱逐频段核对。轨道读取均值和第 1 频段"
    if i in (278, 279, 280, 281, 282, 342):
        return "旧 DLL 读入为空。测试程序解析合成 PMD 的三角面、骨骼和材质后交给旧绘制脚本"
    if 1113 <= i <= 1119:
        return "第三方 GradationEditor 不纳入移植，仅历史对照使用测试夹具"
    if i in (268, 269, 270, 271, 272, 733, 1134):
        return "原生 DLL 调用计数，并校验每帧返回与进程收尾"
    if i in (364, 368, 370, 376, 382):
        return "原 particle_set3 DLL 调用计数"
    return {
        85: "前置 83，修复 darw 拼写，检查光源注册和清除，单独输出全黑",
        111: "先初始化 BUFFER，再读源图层",
        125: "适配轮廓绘制函数入参",
        141: "修复重复声明的读取槽，前置 139",
        156: "补全 vY 和 vZ 的初值",
        157: "前置 154 开启信息输出",
        160: "重写损坏的递归分区，深度限制 8",
        249: "前置 246，使用测试图像",
        250: "前置 246，使用测试视频",
        263: "文本信息为字符串时使用测试排版参数",
        264: "文本信息为字符串时使用测试排版参数",
        265: "前置 336",
        283: "修正旋转函数作用域",
        284: "延迟清除锚点",
        334: "不运行安装器，工作目录内读写，处理空曲线文件",
        335: "前置 336",
        414: "前置 418",
        817: "先执行 816 的轮廓配置阶段",
        887: "显式获取可变参数",
        940: "循环从首个网格行开始",
    }.get(i, "隔离宿主，使用测试素材与显式参数")


def modern(d, out, expected_count):
    events = (d / "events.txt").read_text("ascii").splitlines()
    if not {"closed_output 1", "complete 600", "video_frames 600", "width 1920", "height 1080"} <= set(
        events
    ):
        raise ValueError("incomplete v2 export")
    if (d / "frames.bgr").stat().st_size != 600 * 1920 * 1080 * 3:
        raise ValueError("wrong v2 size")
    a = np.memmap(d / "frames.bgr", mode="r", dtype="u1", shape=(600, 1080, 1920, 3))
    obj = re.split(r"^\[\d+\]\n", (d / "normalized.aup2").read_text("utf-8-sig"), flags=re.MULTILINE)[1:]
    rows = []
    result = defaultdict(list)
    with (d / "cases.csv").open(encoding="utf-8-sig") as f:
        for j, (key, start, variant, title, options) in enumerate(csv.reader(f)):
            i, k = int(key), int(start)
            # Saving groups objects by layer, so use the actual time span
            # and mapped name rather than the pre-save object number.
            matches = [part for part in obj if f"frame={k},{k + 1}\n" in part and title in part]
            if len(matches) != 1 or k != 2 * j:
                raise ValueError((i, j, title, len(matches)))
            if title.startswith("間引と音連動@"):
                expected = f",{title},0|{2 * int(variant)},8,0,0,1,0,0,0,1,0"
                if expected not in matches[0]:
                    raise ValueError(("wrong audio easing parameters", i, variant))
            b = a[k : k + 2]
            visible = int(np.any(b, axis=(1, 2, 3)).sum())
            if i == 131:
                # A visible background alone cannot prove the glass rendered.
                # Sample the same flat patch inside and outside the object.
                center = b[:, 540, 960].astype(np.int16)
                backdrop = b[:, 540, 1050].astype(np.int16)
                if not np.all(np.any(backdrop, axis=1)) or np.any(
                    np.max(np.abs(center - backdrop), axis=1) < 3
                ):
                    raise ValueError(f"glass effect missing at {k}")
            result[i].append((title, visible))
            rows.append(
                {
                    "编号": i,
                    "起始帧": k,
                    "组别": variant,
                    "新版入口": title,
                    "附加参数": re.sub(r"[A-Z]:\\[^;]+\\", "", options),
                    "非黑帧": visible,
                    "首帧SHA256": signature(b[0]),
                    "次帧SHA256": signature(b[1]),
                }
            )
    if len(rows) != expected_count or not all(r["非黑帧"] for r in rows):
        raise ValueError("Missing or invisible modern case")
    for start, end in ((2 * expected_count, 520), (520, 560), (560, 600)):
        if not np.any(a[start:end]):
            raise ValueError(f"no rendered text in frames {start}..{end - 1}")
    save(out / "modern.csv", rows)
    return result


def main(prefix, current, output):
    out = target(output)
    out.mkdir()
    with ROUTES.open(encoding="utf8") as f:
        expected = defaultdict(list)
        for r in csv.DictReader(f):
            expected[int(r["id"])].extend([r["current_section"] + Path(r["current_file"]).stem] * 2)
    new = modern(here / current, out, sum(len(expected[i]) for i in CASE_IDS))
    rows = []
    manifest = {}
    for j, ids in SELECTED.items():
        d = here / f"{prefix}-{j:02}"
        n = length_for(ids)
        calls = evidence(d, ids, n)
        if 57 in ids:
            evidence(d.with_name(d.name + "-smooth"), ids, n)
        if "finished" not in (d / "probe.log").read_text("cp932", errors="replace"):
            raise ValueError(d)
        for f in [*d.glob("*.dll"), *d.glob("*.auf"), d / "aviutl.exe"]:
            if f.name not in manifest:
                manifest[f.name] = hashlib.sha256(f.read_bytes()).hexdigest()
        frames = np.fromfile(d / "output.bgr", dtype=np.uint8).reshape(-1, 320 * 240 * 3)
        if 57 in ids:
            check_audio(d, d.with_name(d.name + "-smooth"), d.with_name(d.name + "-ref"), n)
        frames = frames.reshape(len(ids), 2, n, -1)
        if frames.shape[-1] != 320 * 240 * 3:
            raise ValueError(d)
        for i, rs in calls.items():
            if [x[0] for x in new[i]] != expected[i]:
                raise ValueError((i, expected[i], new[i]))
            k = ids.index(57 if i == 56 else i)
            block = frames[k]
            cat = (
                "测试替代依赖"
                if 1113 <= i <= 1119 or i in {278, 279, 280, 281, 282, 342}
                else "修补或适配"
                if repair(i, code(i)) != code(i) or i in (56, 141)
                else "沿用原入口逻辑"
            )
            rows.append(
                {
                    "编号": i,
                    "旧文件": keys[i][0],
                    "旧入口": keys[i][1],
                    "旧侧执行": cat,
                    "原文SHA256": hashlib.sha256(code(i).encode("cp932")).hexdigest(),
                    "观察到rikky_module的参数组": ",".join(sorted({x[1] for x in rs if x[-1] == "true"})),
                    "备注": note(i),
                    "旧侧分组": d.name,
                    "组内起始帧": 2 * k * n,
                    "每组帧数": n,
                    "两组调用记录": len(rs),
                    "旧侧非黑帧": int(np.any(block, axis=2).sum()),
                    "旧侧两组图像变化": int(not np.array_equal(*block)),
                    "旧侧BGR_SHA256": signature(block),
                    "新版映射": " + ".join(x[0] for x in new[i][::2]),
                    "新版导出帧数": 2 * len(new[i]),
                    "新版非黑帧": sum(x[1] for x in new[i]),
                }
            )
    if len(rows) != len(CASE_IDS) or {r["编号"] for r in rows} != CASE_IDS or set(new) != CASE_IDS:
        raise ValueError("ID set mismatch")
    rows.sort(key=lambda r: r["编号"])
    save(out / "entries.csv", rows)
    invisible = [r["编号"] for r in rows if not r["新版非黑帧"] or (not r["旧侧非黑帧"] and r["编号"] != 85)]
    if invisible:
        raise ValueError(f"No visible frame in either variant: {invisible}")
    (out / "modules.json").write_text(json.dumps(manifest, indent=2), encoding="utf8")
    from collections import Counter

    print(Counter(r["旧侧执行"] for r in rows))
    for col in ("旧侧非黑帧", "新版非黑帧", "旧侧两组图像变化"):
        print(col, [r["编号"] for r in rows if not r[col]])
    print("records", sum(r["两组调用记录"] for r in rows))


if __name__ == "__main__":
    main(*sys.argv[1:])

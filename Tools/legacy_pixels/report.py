"""Join the per-entry traces and pixel checks. Never infer visual parity from mock success."""

import argparse
import csv
from collections import defaultdict
from pathlib import Path


def rows(path):
    with path.open(encoding="utf-8-sig") as f:
        yield from csv.DictReader(f)


def group(path, key="id"):
    groups = defaultdict(list)
    for row in rows(path):
        groups[row[key]].append(row)
    return groups


def describe(row):
    if row["legacy_status"] != "ok":
        return row["legacy_status"]
    if "external." in row["legacy_calls"]:
        return "执行结束，有外部依赖未加载"
    return "模拟执行结束" if row["legacy_calls"] else "执行结束，无可观察调用"


def generate(args):
    routes = group(args.routes)
    exedit = group(args.exedit, "effect")
    pixels = group(args.pixels)
    stateful = group(args.sequential)
    native = group(args.bodies)
    if set(routes) != set(map(str, range(1, 1239))):
        raise ValueError("Expected exactly the 1,238 legacy entries")
    with args.output.open("x", encoding="utf-8-sig", newline="") as f:
        writer = csv.writer(f)
        writer.writerow(
            [
                "编号",
                "旧文件",
                "旧入口",
                "映射",
                "新版候选",
                "设置",
                "旧版前置编号",
                "旧默认",
                "旧变参",
                "新版模拟执行",
                "新版调用可见",
                "旧DLL默认",
                "旧DLL变参",
                "独立像素一致/总数",
                "连续调用一致/总数",
                "ExEdit几何一致/总数",
                "绘制时状态一致/总数",
                "证据边界",
            ]
        )
        for idx in sorted(routes, key=int):
            entries = routes[idx]
            first = entries[0]
            a, b = [next(v for v in entries if v["variant"] == k) for k in ("default", "changed")]
            matches = exedit[first["target"]] if int(idx) >= 1184 else []
            p = pixels[idx]
            shared = stateful[idx]
            if any(x["new_status"] != "ok" for x in entries):
                raise ValueError(f"new execution failed at {idx}")
            kind = {"partial": "近似", "candidate": "候选", "sequence": "组合"}[first["relation"]]

            def ratio(items, key, expected):
                return f"{sum(x[key] == expected for x in items)}/{len(items)}" if items else ""

            def dll(k, idx=idx):
                row = next((x for x in native[idx] if x["variant"] == k), None)
                if not row:
                    return ""
                if row["status"] == "written":
                    return "旧DLL写回，变化像素 " + row["changed"]
                if row["status"] == "host":
                    return "需宿主 " + row["host_calls"]
                return row["status"]

            if p:
                reason = "只对照该滤镜给定参数下的 BGRA 输出"
                if shared:
                    reason += "，旧 DLL 连续聚类受随机状态影响"
            elif matches:
                reason = "仅比较模拟绘制记录"
                if any(x["draw_state_equal"] != "1" for x in matches):
                    reason += "，混合模式或纹理坐标仍有差异"
            elif native[idx]:
                reason = "单测旧 DLL，未证实新旧等价"
            elif a["legacy_status"] != "ok" or b["legacy_status"] != "ok":
                reason = "旧侧存在未完成的调用"
            else:
                reason = "仅完成脚本运行检查，未证明功能等价"
            writer.writerow(
                [
                    idx,
                    first["file"],
                    first["title"],
                    kind,
                    " + ".join(v["target"] for v in entries if v["variant"] == "default"),
                    first["controls"],
                    first["setup_id"],
                    describe(a),
                    describe(b),
                    str(len(entries)) + " 次未报错",
                    "有" if any(x["new_calls"] for x in entries) else "无",
                    dll("default"),
                    dll("changed"),
                    ratio(p, "different", "0"),
                    ratio(shared, "different", "0"),
                    ratio(matches, "geometry_equal", "1"),
                    ratio(matches, "draw_state_equal", "1"),
                    reason,
                ]
            )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("routes", "exedit", "pixels", "sequential", "bodies", "output"):
        parser.add_argument(name, type=Path)
    generate(parser.parse_args())

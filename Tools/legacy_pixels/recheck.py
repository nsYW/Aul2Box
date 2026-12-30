"""Revisit the previous audit's exact entry and selector keys, retaining failures."""

import argparse
import csv
from collections import Counter, defaultdict
from pathlib import Path

# These notes distinguish a missing scene or module from an exception in
# the old script. The original errors, including line numbers, are retained.
NOTES = {
    56: "需要前置 57 提供的真实音频总线",
    57: "需要 rikky_module.audiobuffer 和宿主音频",
    85: "原脚本调用 obj.darw，未替它更名",
    156: "原脚本只初始化 vX，默认路径读取空的 vY",
    157: "前置 156 未初始化 vY",
    160: "原脚本把二维数组的一行作为带 range 的区域读取",
    265: "需要 GRADATION_ABC 渐变数据",
    283: "变参路径调用未定义的 _au2_rod",
    287: "需要上游 LINE_R_P 素材排列数据",
    305: "变参路径缺少文本布局 SL_x",
    308: "变参路径缺少文本布局 SL_x",
    331: "需要依赖 rikky_memory.auf 的 blend_core_r",
    335: "缺少前置 gradation_effect_R",
    342: "需带 PMD 模型和材质的宿主工程",
    414: "缺少 g_uf_easing 插值段数据",
    733: "原 DLL 在独立进程默认路径异常退出，需完整前置滤镜",
    817: "需要 extbuffer 与轮廓前置对象",
    853: "模拟轮廓追踪中相邻像素索引为空，需对照真实轮廓",
    862: "变参路径需要 extbuffer",
    864: "需要可读取的 VMD 相机工程",
    887: "LuaJIT 与本机 x86 Lua 5.1 均没有函数所需的隐式 arg 表",
    940: "原脚本循环起点 i_s 没有在当前入口初始化",
    1134: "原 DLL 在独立进程两组参数下均异常退出",
    **dict.fromkeys(range(268, 273), "木偶变形 DLL 在独立进程不稳定，需原宿主"),
    **dict.fromkeys((278, 279, 280, 282), "需要 MMD 模型及上游骨骼和纹理数据"),
    **dict.fromkeys((364, 368, 370, 376, 382), "需要 particle_set3 实际粒子场景与交互状态"),
}
VARIANTS = ("default", "changed")
RETURNED = {"written", "no write", "exported", "host"}


def read(path):
    with path.open(encoding="utf-8-sig", newline="") as f:
        return list(csv.DictReader(f))


def save(path, rows):
    with path.open("x", encoding="utf-8-sig", newline="") as f:
        writer = csv.DictWriter(f, fieldnames=list(rows[0]))
        writer.writeheader()
        writer.writerows(rows)


def classify(index, legacy, states):
    if 1113 <= index <= 1119:
        return "移植范围外", "第三方 GradationEditor，仅列出自有功能的替代用法"
    if legacy == ["ok", "ok"]:
        return "旧脚本模拟返回", "仅说明无未捕获错误"
    if all(s in RETURNED for s in states):
        if states == ["written", "written"]:
            return "旧 DLL 双写回", "另查像素表确认有无新旧对照"
        if "host" in states:
            return "旧 DLL 需宿主", "脚本执行完成，部分操作仍是模拟"
        if "exported" in states:
            return "旧 DLL 文件导出", "默认关闭保存，变参已重新解码"
        return "旧 DLL 含无写回分支", "有调用不写像素，不能据此判等"
    if index in NOTES:
        return "未完成", NOTES[index]
    for name in ("rikky_module", "rikky_tekisuto", "extbuffer", "fan_clipping"):
        if any(name in r for r in legacy):
            return "未完成", "需原宿主提供 " + name
    return "未完成", "详见两组原始结果"


def revisit(args):
    choices = read(args.unread)
    old = read(args.pending)
    if len(old) != 388 or len(choices) != 181:
        raise ValueError("Wrong baseline")
    keys = ("新版相对路径", "入口", "控件", "选项", "传入值")

    def key(row):
        return tuple(row[k] for k in keys)

    results = read(args.selectors)
    hits = {key(r): r for r in results if int(r["脚本读变量次数"]) > 0 and r["执行结果"] == "OK"}
    if len(set(map(key, choices))) != 181 or len({r["编号"] for r in old}) != 388:
        raise ValueError("Duplicate baseline rows")
    selectors = [hits[key(r)] for r in choices]
    if any(not r["下游调用"] for r in selectors):
        raise ValueError("Missing branch trace")
    native = {(int(r["id"]), r["variant"]): r for r in read(args.bodies)}
    routes = defaultdict(list)
    for r in read(args.routes):
        routes[int(r["id"]), r["variant"]].append(r)
    combined = []
    for first in old:
        i = int(first["编号"])
        rows = [routes[i, m] for m in VARIANTS]
        if any(not group for group in rows):
            raise ValueError(f"Missing test {i}")
        all_rows = rows[0] + rows[1]
        if any(
            (r["file"], r["title"]) != (first["旧文件"], first["旧入口"]) or r["new_status"] != "ok"
            for r in all_rows
        ):
            raise ValueError(f"Changed key or failed new script {i}")
        a, b = [g[0] for g in rows]
        legacy = [a["legacy_status"], b["legacy_status"]]
        states = [native.get((i, m), {}).get("status", "") for m in VARIANTS]
        status, note = classify(i, legacy, states)
        if "external." in a["legacy_calls"] + b["legacy_calls"] and status == "旧脚本模拟返回":
            note = "有外部依赖未加载，原脚本捕获后继续"
        combined.append(
            {
                "编号": i,
                "旧文件": a["file"],
                "旧入口": a["title"],
                "旧侧结果": status,
                "说明": note,
                "旧默认": legacy[0],
                "旧变参": legacy[1],
                "x86默认": states[0],
                "x86变参": states[1],
                "旧侧前置": a["setup_id"],
                "附加输入": a.get("fixture", ""),
                "映射": first["映射"],
                "新版候选": " + ".join(r["target"] for r in rows[0]),
                "新版执行次数": len(all_rows),
                "新版默认调用": " | ".join(r["new_calls"] for r in rows[0]),
                "新版变参调用": " | ".join(r["new_calls"] for r in rows[1]),
            }
        )
    pending = [r for r in combined if r["旧侧结果"] == "未完成"]
    save(args.output / "rechecked-181.csv", selectors)
    save(args.output / "rechecked-388.csv", combined)
    if pending:
        save(args.output / "open-items.csv", pending)
    print(len(selectors), "choices", Counter(r["旧侧结果"] for r in combined))
    print("Remaining", Counter(r["说明"] for r in pending))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for field in ("pending", "unread", "routes", "bodies", "selectors", "output"):
        parser.add_argument(field, type=Path)
    revisit(parser.parse_args())

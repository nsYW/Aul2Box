"""Count Script2 call sites, not GPU commits. Run with --json for file and line evidence."""
import argparse
from collections import Counter
import json
from pathlib import Path
import re

from lua_sources import SECTION, PARTS
from perfopt_cli import SCRIPT_EXTS, mask_lua_non_code
from verify_all import split_bundle


ROOT = Path(__file__).resolve().parents[1]
REPORT = ROOT / "Docs/zh-CN/RENDER_COVERAGE.md"
BRIDGE, MAYBE, HOST = "已接", "动态或兜底", "直接宿主"
NAMES = r"""(?:obj|host|o)\.(?:drawpoly|draw|effect)|drawpoly_fn|_ab(?:poly|fx|px|cs|last)|(?:\w+\.)?render\.(?:effect|drawpoly|quads|sprites|spectrum|color_batch|present|submit|pixel|compute|iterate|jump|final_pixel|final_compute|look|feedback|datamosh|flat_particles)|(?:safe_)?require"""
CALL = re.compile(rf"(?<![\w.:])(?:(?:pcall|xpcall)\s*\(\s*(?P<guarded>{NAMES})\s*(?=[,)])|(?P<plain>{NAMES})\s*\()")
GEOMETRY = re.compile(r"\b(?:render\.(?:quads|sprites|spectrum|submit)|draw_mesh_pbr|draw_split_tiles|prepare_\w+)\s*[(,]")
OWN_FILTERS = {"GfxCore HDR Radiance GI", "GfxCore HDR Cinematic Post"}
SUPPORTED = {"領域拡張", "クリッピング", "単色化", "色調補正", "ぼかし", "斜めクリッピング",
             "境界ぼかし", "モザイク", "色ずれ", "方向ブラー", "ミラー", "マスク", "極座標変換", "放射ブラー",
             "レンズブラー", "グラデーション", "凸エッジ", "ラスター", "波紋", "発光", "ノイズ"}
BIND = re.compile(r"\b(obj|o)\s*=\s*[^\n]*\b\w+\.bind\(\1\)")
LITERAL = re.compile(r"""(["'])(.*?)\1\s*(?=[,)])""")


def blocks(path):
    text = path.read_text(encoding="utf-8-sig")
    if path.name == "aul2box.lua":
        parts = SECTION.split(text)
        start = 1
        for title, body in zip(PARTS, parts, strict=True):
            yield title, "共享库", start, body
            start += body.count("\n")
        return
    pos = 0
    for title, body in split_bundle(text, path.stem):
        pos = text.index(body, pos)
        visibility = "隐藏" if re.search(r"(?m)^--hidemenu\b", body) else "菜单"
        yield title, visibility, 1 + text.count("\n", 0, pos), body
        pos += len(body)


def scan(body, start=1):
    masked = mask_lua_non_code(body)
    # Do not attribute a batch alternative from a different library function
    # to every draw in the shared Lua file.
    boundaries = [0, *(m.start() for m in re.finditer(r"(?m)^[ \t]*(?:function B\.|(?:local )?function [\w.]+\((?:obj|o)\b)", masked)), len(masked)]
    for left, right in zip(boundaries, boundaries[1:]):
        region = masked[left:right]
        bindings = {m[1]: left + m.end() for m in BIND.finditer(region)}
        alternative = bool(GEOMETRY.search(re.sub(r"\bfunction\s+[\w.:]+", "", region)))
        for m in CALL.finditer(masked, left, right):
            if re.search(r"\bfunction\s*$", masked[max(0, m.start()-40):m.start()]):
                continue
            name = m["plain"] or m["guarded"]
            bound = bindings.get(name.partition(".")[0], len(masked)) <= m.start()
            line = start + masked.count("\n", 0, m.start())
            pos = m.end()
            if m["guarded"] and masked[pos] == ",":
                pos += 1
            args = masked[pos:].lstrip()
            if name in ("require", "safe_require"):
                if re.match(r"""\s*["']aul2box["']""", body[pos:]):
                    yield line, "Lua", BRIDGE, name
                continue
            if name in ("obj.effect", "host.effect", "o.effect"):
                if args.startswith("...") or args.startswith("name,..."):
                    # Inline alias fallback definition and shared render.effect.
                    continue
                if args.startswith(")"):
                    yield line, "继续效果链", MAYBE, name
                elif name == "host.effect" and args.startswith(("target,", "targets.gfx,")):
                    yield line, "桥接传输", BRIDGE, name
                else:
                    literal = LITERAL.match(body, len(masked) - len(args))
                    if literal and literal[2] in OWN_FILTERS:
                        yield line, "自有滤镜", BRIDGE, literal[2]
                    elif bound and literal and literal[2] in SUPPORTED:
                        # Randomized raster needs host state. Only a large
                        # source with a wide amplitude may use the hybrid path.
                        # Match keys in this call only, even when it spans lines.
                        noisy = literal[2] == "ノイズ"
                        status = HOST if noisy else BRIDGE
                        if noisy or literal[2] == "ラスター":
                            depth = 1
                            for delim in re.finditer(r"[()]", masked[pos:]):
                                depth += 1 if delim[0] == "(" else -1
                                if depth == 0:
                                    call = body[pos:pos + delim.start()]
                                    if noisy:
                                        # Only the two Type3 column calls are eligible.
                                        keys = re.findall(r"""["']([^"']+)["']\s*,""", call)
                                        if (sorted(keys) == sorted(["ノイズ", "type", "周期X", "周期Y", "しきい値", "速度Y"])
                                                and all(re.search(rf"""["']{k}["']\s*,\s*{v}(?:\.0+)?\s*(?:,|$)""", call)
                                                        for k, v in (("type", 2), ("周期X", 50), ("周期Y", 0)))):
                                            status = MAYBE
                                    elif "ランダム振幅" in call:
                                        width = re.search(r"""["']横幅["']\s*,\s*([0-9.]+)\s*(?:,|$)""", call)
                                        status = MAYBE
                                        if width and re.fullmatch(r"\d+(?:\.\d*)?", width[1]):
                                            if not 768 <= float(width[1]) <= 1000:
                                                status = HOST
                                    break
                        yield line, "效果", status, literal[2]
                    else:
                        yield line, "效果", HOST if literal else MAYBE, literal[2] if literal else "动态名称"
            elif name == "_abfx" or name.endswith("render.effect"):
                arg = re.match(r"\s*\w+\s*,\s*", masked[pos:])
                lit = LITERAL.match(body, pos + arg.end()) if arg else None
                yield line, "效果", BRIDGE if lit else MAYBE, lit[2] if lit else "动态名称"
            elif name == "_abpoly" or name.endswith("render.drawpoly"):
                yield line, "多边形", BRIDGE, name
            elif name in ("o.drawpoly", "host.drawpoly", "host.draw") and args.startswith("..."):
                continue
            elif name.endswith((".draw", ".drawpoly")) or name == "drawpoly_fn":
                status = BRIDGE if bound else MAYBE if alternative else HOST
                yield line, "多边形" if "poly" in name else "绘制", status, name
            elif name.endswith((".color_batch", ".flat_particles")):
                yield line, "Lua 批绘辅助", MAYBE, name
            elif name.endswith((".quads", ".sprites", ".spectrum")):
                yield line, "批量绘制", BRIDGE, name
            elif name.endswith((".present", ".submit")):
                yield line, "提交", BRIDGE, name
            else:
                yield line, "着色与处理", BRIDGE, name


def audit():
    for file in sorted((ROOT / "Script").rglob("*")):
        if file.suffix not in SCRIPT_EXTS:
            continue
        for title, visibility, start, body in blocks(file):
            sites = [dict(line=line, group=kind, status=status, target=target)
                     for line, kind, status, target in scan(body, start)]
            yield dict(file=file.relative_to(ROOT).as_posix(), section=title, visibility=visibility,
                       start=start, code=bool(mask_lua_non_code(body).strip()), sites=sites)


def report(rows):
    scripts = [r for r in rows if r["visibility"] != "共享库"]
    counts = Counter((s["group"], s["status"]) for r in rows for s in r["sites"])
    labels = (BRIDGE, MAYBE, HOST)
    lines = [
        "# 绘制与 Lua 源码覆盖清单", "",
        "运行 `python -B Tools/render_coverage.py --json` 可按文件、分节、源码行和目标复查每处调用。"
        "用 `--write` 更新此表，用 `--check` 检查是否过期。", "",
        "## Lua 接入范围", "",
        "| 入口 | 分节 | 显式加载 aul2box | 有代码但未显式加载 | 仅声明或无代码 |",
        "| --- | ---: | ---: | ---: | ---: |",
    ]
    for scope in ("菜单", "隐藏", "合计"):
        subset = [r for r in scripts if r["visibility"] == scope or scope == "合计"]
        loaded = sum(any(s["group"] == "Lua" for s in r["sites"]) for r in subset)
        blank = sum(not r["code"] for r in subset)
        lines.append(f"| {scope} | {len(subset)} | {loaded} | {len(subset)-loaded-blank} | {blank} |")
    lines.extend(["", "含五种 Script2 文件，按 @ 分节，隐藏入口单列。加载共享库仅表示源码存在加载路径，"
                  "宿主仍运行 Lua 虚拟机。纯着色器声明、注释和字符串内容不算可执行 Lua。", "",
                  "## 调用点", "",
                  "以下包含共享库，计数单位是源码调用位置。已接表示调用套件入口，参数、资源和插件状态仍会影响实际执行。"
                  "直接宿主表示调用位置本身仍使用宿主接口，不表示整段效果完全由宿主处理。", "",
                  "| 分类 | 已接 | 动态或兜底 | 直接宿主 |", "| --- | ---: | ---: | ---: |"])
    for group in ("效果", "绘制", "多边形", "批量绘制", "提交", "着色与处理", "继续效果链", "桥接传输", "自有滤镜", "Lua 批绘辅助"):
        lines.append("| " + " | ".join([group] + [str(counts[group, tag]) for tag in labels]) + " |")
    lines.extend(["", "已接表示代码进入绑定或显式桥接函数。实际绘制仍须满足目标、几何、混合和回执检查。绑定后的内置效果按支持名称计入，具体参数可能回退。空参数 obj.effect() 单列。随机光栅的动态振幅和满足列噪声参数的 Type3 调用列为候选。自动使用宿主标尺和 GPU 还要求面积、扫描长度、振幅和波长都满足条件。"
                  "同一入口的回退函数定义不重复计数。绘制包含 obj、o、host 和 drawpoly_fn，_abpoly 和 render.drawpoly 计入已接。"
                  "同节有批绘、几何或提交候选的宿主绘制保守列入动态或兜底，共享库再按顶层 B 函数分段。"
                  "静态检查不能判定分支互斥、动态拼接的函数名或间接跨函数调用，不能据此推算实际帧覆盖率。"
                  "Lua 批绘辅助可提交普通离屏绘制，其他目标仍调用宿主 drawpoly。封装和底层调用分列，各行不宜相加。", "",
                  "## 按名称核对效果", "", "| 效果 | 已接 | 动态或兜底 | 直接宿主 |", "| --- | ---: | ---: | ---: |"])
    effects = Counter((s["target"], s["status"]) for r in rows for s in r["sites"] if s["group"] == "效果")
    for name in sorted({x for x, _ in effects}):
        lines.append("| " + " | ".join([name] + [str(effects[name, t]) for t in labels]) + " |")
    lines.extend(["", "## 未显式加载共享库的 Lua 分节", "",
                  "| 文件 | 分节 | 入口 |", "| --- | --- | --- |"])
    for row in scripts:
        if row["code"] and not any(s["group"] == "Lua" for s in row["sites"]):
            lines.append(f'| {Path(row["file"]).name} | {row["section"]} | {row["visibility"]} |')
    lines.extend(["", "## 仍调用宿主的分节", "",
                  "数字为直接宿主调用点。候选列包含效果、绘制和多边形的动态或兜底位置。", "",
                  "| 文件 | 分节 | 效果 | 绘制 | 多边形 | 候选 |",
                  "| --- | --- | ---: | ---: | ---: | ---: |"])
    for row in rows:
        pending = [s for s in row["sites"] if s["group"] in ("效果", "绘制", "多边形") and s["status"] != BRIDGE]
        if pending:
            c = Counter(s["group"] if s["status"] == HOST else "候选" for s in pending)
            lines.append(f'| {Path(row["file"]).name} | {row["section"]} | {c["效果"]} | {c["绘制"]} | {c["多边形"]} | {c["候选"]} |')
    return "\n".join(lines) + "\n"


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    group = parser.add_mutually_exclusive_group()
    for flag in ("write", "check", "json"):
        group.add_argument("--" + flag, action="store_true")
    options = parser.parse_args()
    rows = list(audit())
    if options.json:
        print(json.dumps(rows, ensure_ascii=False, indent=2))
    elif options.write:
        REPORT.write_bytes(report(rows).encode())
    elif options.check:
        if report(rows) != REPORT.read_text(encoding="utf-8"):
            raise SystemExit("Stale coverage report")
    else:
        print(report(rows), end="")

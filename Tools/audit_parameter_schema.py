"""Check saved defaults, option IDs and ranges beyond audit_controls.py's read tracer."""
from collections import Counter
import math
import re

from audit_controls import ROOT, sections

counts = Counter()
errors = []


def check(where, ok, note):
    if not ok:
        errors.append(f"{where}: {note}")


def track(where, fields):
    value, low, high, *extra = [float(x.strip().rstrip("f")) for x in fields if x.strip()]
    check(where, low <= value <= high and all(math.isfinite(f) for f in (value, low, high)), "range/default")
    if extra:
        check(where, math.isfinite(extra[0]) and extra[0] > 0, "step")


def select(where, default, options):
    ids = [int(n) for n in options]
    check(where, int(default) in ids, f"default {default} missing from {ids}")
    check(where, len(ids) == len(set(ids)), "ambiguous option ID")


def script():
    for path, title, body in sections():
        args = set()
        for row in body.splitlines():
            if not row.startswith("--"):
                continue
            head, _, rest = row.partition(":")
            kind = head[2:].split("@")[0]
            where = f"{title}/{head}"
            if kind == "param":
                counts["param"] += 1
                spec, sep, default = rest.rpartition(",")
                key, *choices = spec.split("/")
                if sep:
                    check(where, key not in args, f"duplicate parameter {key}")
                    args.add(key)
                check(where, math.isfinite(float(default)), "nonfinite")
                if choices and choices[0] == "select":
                    select(where, default, [kv.rsplit("=", 1)[1] for kv in choices[1:]])
                elif choices and choices[0] == "check":
                    check(where, default in ("0", "1"), "check default")
            elif kind == "dialog":
                for cell in rest.split(";"):
                    if cell:
                        counts["dialog-fields"] += 1
                        check(where, "," in cell and "=" in cell, cell)
            elif kind == "select":
                counts["select"] += 1
                first, *choices = rest.split(",")
                select(where, first.rsplit("=", 1)[1], [kv.rsplit("=", 1)[1] for kv in choices])
            elif re.fullmatch("track[0-9]*", kind):
                counts["track" if kind == "track" else "numbered-track"] += 1
                key, lo, hi, val, *extra = rest.split(",")
                track(where, [val, lo, hi] + extra[:1])
            elif re.fullmatch("check[0-9]*", kind):
                counts["check" if kind == "check" else "numbered-check"] += 1
                check(where, rest.rsplit(",", 1)[-1] in ("0","1","true","false"), rest)


def native():
    for folder in (ROOT.parent / "NativeSrc").glob("*/src"):
        text = "\n".join(p.read_text(encoding="utf8") for p in folder.iterdir()
                         if p.suffix in (".cpp", ".hpp"))
        opts = dict(re.findall(r"FILTER_ITEM_SELECT::ITEM\s+(\w+)\s*\[\]\s*=\s*\{(.*?)\};", text, re.S))
        rows = []
        for kind, declaration in re.findall(r'FILTER_ITEM_(\w+)\s+(\w+\s*(?:=\s*)?\{.*?\})\s*;', text, re.S):
            rows.extend((kind,name,desc) for name,desc in re.findall(
                r'(\w+)\s*(?:=\s*)?\{([^{}]*)\}',declaration))
        rows.extend((kind, name, desc) for name,kind,desc in re.findall(
            r'auto\s+(\w+)\s*=\s*FILTER_ITEM_(\w+)\((.*?)\)\s*;', text, re.S))
        for kind, name, desc in rows:
            counts["native-" + kind] += 1
            where = f"{folder.parent.name}/{name}"
            label = re.match(r'\s*L"([^"]+)"\s*,?\s*(.*)', desc, re.S)
            if kind == "GROUP" and desc.strip().startswith('L""'):
                continue
            check(where, label is not None, "missing label")
            if not label:
                continue
            fields = [x.strip() for x in label[2].split(",")]
            if kind == "TRACK":
                track(where, fields)
            elif kind == "SELECT":
                options = opts.get(fields[1], "")
                ids = re.findall(r'\{\s*L"[^"]*"\s*,\s*(-?\d+)\s*\}', options)
                select(where, fields[0], ids)
            elif kind == "CHECK":
                check(where, fields[0] in ("true","false","0","1"), fields)
            if kind != "GROUP":
                check(where, len(re.findall(r"\b" + name + r"\b", text)) >= 2, "unreferenced declaration")


if __name__ == "__main__":
    script()
    native()
    print(dict(counts))
    if errors:
        print("\n".join(errors[:30]))
        raise SystemExit(f"{len(errors)} items to review")

"""Check missing V1 dependencies against trusted local DLLs and AviUtl 1.x.

Consumes check_legacy_workflows.py CSV. Preserve offline statuses, require an
independent native result for every blocked or optional external call, and
record script fixes / fallback adapters separately from unmodified sections.
No editor installation or project is changed.
"""

import argparse
import csv
import hashlib
import math
import os
import shutil
import subprocess
import sys
import tempfile
from collections import Counter, defaultdict
from pathlib import Path

import host1
import routes

from check_legacy_workflows import REFERENCE_ONLY, ROUTES
from verify_all import split_bundle
from legacy_compat import decode

# Keep old-suite numbering stable. Extra controllers and pixel filters now
# run in ExEdit as well as in the standalone DLL tests.
GROUPS = [
    *routes.GROUPS,
    [172, 190, 697, 708, 722, 729, 730, 788, 1105, 1130, 1135],
    [1040, 1041, 1042, 1043],
    [45, 51, 52, 161, 162, 164, 165, 186, 259, 260, 273, 274, 275],
    [592, 604],
    [185],
    [151, 171, 173, 191],
    [206],
    [207],
    [316, 317, 328, 343, 346, 351, 358],
    [*range(665, 677)],
    [677],
    [*range(678, 692)],
    [693, 694, 695, 696, 698, 699, 700, 701, 702, 703, 704, 705, 706, 709, 710],
    [711, 712, 713, 714, 715, 716, 717, 718, 719, 720, 721, 723, 726, 727, 728],
    [731, 732, 734, 735, 736, 737, 738, 739, 740, 741, 742, 743, 745, 746, 747, 748],
    [772, 773, 787],
    [870, 880, 897, 899, 911, 916, 917, 923, 924, 926, 931, 933, 934],
    [1038, 1039, 1044],
    [1045, 1046, 1047, 1048, 1049, 1050, 1102, 1103, 1104, 1106, 1107],
    [*range(1120, 1129)],
    [1129, 1133, 1137, 1139, 1142, 1143, 1146],
]
# Only image exporters run standalone so that each output path can be
# checked before the DLL writes. A failed host run always fails verification.
DLL_ONLY = dict.fromkeys((1108, 1109, 1110), ("no write", "exported"))
VARIANTS = ("default", "changed")
ROOT = host1.project
EXPECTED_REVIEW = 288


def digest(data):
    return hashlib.sha256(data).hexdigest()


def read_csv(path):
    with path.open(encoding="utf-8-sig", newline="") as stream:
        return list(csv.DictReader(stream))


def read_checks(path, review_only):
    review = {int(row["id"]) for row in read_csv(ROOT / "Docs/zh-CN/CLASSIC_REVIEW.csv")}
    if len(review) != EXPECTED_REVIEW:
        raise ValueError("Unexpected review list")
    selected = review if review_only else set(routes.keys)
    old, targets, raw, required = {}, {}, defaultdict(list), set()
    scripts, expected_targets = {}, defaultdict(list)
    for r in read_csv(ROUTES):
        i = int(r["id"])
        if i not in selected:
            continue
        p = ROOT / "Script" / r["current_file"]
        if p not in scripts:
            scripts[p] = dict(split_bundle(decode(p), p.stem))
        body = scripts[p][r["current_section"]]
        targets[i, r["current_section"], r["controls"]] = digest(body.encode())
        expected_targets[i].append((r["current_section"], r["controls"]))
    for r in read_csv(path):
        i, variant = int(r["id"]), r["variant"]
        if i not in selected:
            continue
        key = i, variant
        old_sig = digest(routes.old[routes.keys[i]].encode())
        new_sig = targets[i, r["target"], r["controls"]]
        if r["source_sha256"] != old_sig or r["target_sha256"] != new_sig:
            raise ValueError(f"Outdated script reference {key}")
        if r["new_status"] != "ok":
            raise ValueError(f"V2 failed {key}: {r['new_status']}")
        status = r["legacy_status"]
        optional = sorted(x.split("=")[0] for x in r["legacy_calls"].split(";") if x.startswith("external."))
        trace = status, ",".join(optional)
        if old.setdefault(key, trace) != trace:
            raise ValueError(f"Conflicting V1 results {key}")
        if routes.keys[i][0] in REFERENCE_ONLY:
            if status != "out-of-scope" or optional:
                raise ValueError(f"Regenerate the offline report for excluded module {i}")
        elif status != "ok" or optional:
            required.add(i)
        raw[key].append((r["target"], r["controls"]))
    expected = {(i, v) for i in selected for v in VARIANTS}
    if set(raw) != expected:
        raise ValueError(f"Missing or unexpected cases {expected ^ set(raw)}")
    for (i, variant), steps in raw.items():
        if steps != expected_targets[i]:
            raise ValueError(f"Outdated V2 route list for {i} {variant}")
    return old, raw, required, review


def classify(i):
    if i in routes.COLOR_FIXTURE:
        return "64x64 RGB / OMP_NUM_THREADS=1"
    if i in (278, 279, 280, 281, 282, 342):
        return "PMD fixture with Lua fallback"
    if i == 56:
        return "audio from repaired #57"
    if routes.code(i) != routes.repair(i, routes.code(i)):
        return "test-copy repair"
    if i == 817:
        return "upstream #816 setup"
    return "fixture"


def check_color_fixture(i, variant, frame):
    """Inspect the centered source area, excluding the black background."""
    import numpy as np

    image = np.frombuffer(frame, dtype=np.uint8).reshape(240, 320, 3)
    patch = image[88:152, 128:192]
    colors = np.unique(patch.reshape(-1, 3), axis=0)
    if i == 677:
        expected = 5 if variant == "default" else 6
        if len(colors) != expected:
            raise ValueError(f"Expected {expected} colors in {i} {variant}, got {len(colors)}")
    elif i == 207:
        # Default ink and paper are black and white. The altered parent
        # adds a small amount of source color through its opacity controls.
        chromatic = np.count_nonzero(np.ptp(patch, axis=2))
        if len(colors) < 2 or chromatic > (0 if variant == "default" else 64 * 64 // 2):
            raise ValueError(f"Missing hatching in {i} {variant}")


def host_group(group, probe, folder):
    """Create an ephemeral old-editor copy and validate both parameter sets."""
    original_here = host1.here
    host1.here = folder
    try:
        shutil.copyfile(probe, folder / "legacyqa.auf")
        n = routes.length_for(group)
        routes.trial("case", group, n)
        case = folder / "case"
        records = routes.evidence(case, group, n)
        hashes = {}
        with (case / "output.bgr").open("rb") as stream:
            for i in group:
                for v in VARIANTS:
                    hasher = hashlib.sha256()
                    for _ in range(n):
                        frame = stream.read(320 * 240 * 3)
                        if len(frame) != 320 * 240 * 3:
                            raise ValueError(f"Incomplete frames for {i}")
                        if i in routes.COLOR_FIXTURE:
                            check_color_fixture(i, v, frame)
                        hasher.update(frame)
                    hashes[i, v] = hasher.hexdigest()
                if i in routes.COLOR_FIXTURE and hashes[i, "default"] == hashes[i, "changed"]:
                    raise ValueError(f"Parameter change had no impact for {i}")
            if stream.read(1):
                raise ValueError("Unexpected trailing frame data")
        for i, events in records.items():
            for a, variant in enumerate(VARIANTS):
                calls = [row for row in events if int(row[1]) == a]
                for event in calls:
                    if not all(math.isfinite(float(x)) for x in event[5:10]):
                        raise ValueError(f"Non-finite object state {event}")
                # The linked track shares the producer's rendered frame.
                yield (i, variant), (
                    "AviUtl1", classify(i), n, len(calls), hashes[57 if i == 56 else i, variant]
                )
    finally:
        host1.here = original_here


def standalone(ids, reference, folder):
    """DLL-only filters use an isolated x86 process per parameter variant."""
    if not ids:
        return
    out = folder / "bodies.csv"
    subprocess.run(
        [
            sys.executable, "-B", ROOT / "Tools/legacy_pixels/run_sections.py",
            host1.original, host1.legacy, reference, out, "--only", *map(str, sorted(ids))
        ],
        check=True, cwd=folder, env=dict(os.environ, TEMP=str(folder), TMP=str(folder), TMPDIR=str(folder)),
    )
    for row in read_csv(out):
        i, status = int(row["id"]), row["status"]
        if i not in ids or status != DLL_ONLY[i][VARIANTS.index(row["variant"])]:
            raise ValueError(f"Standalone reference {i} failed: {status}")
        yield (i, row["variant"]), (
            "x86 DLL", row["module"] + " / " + status, 0, 1, row["output_sha256"]
        )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("workflows", type=Path)
    parser.add_argument("report", type=Path)
    parser.add_argument("--review-only", action="store_true", help="Restrict to CLASSIC_REVIEW.csv")
    args = parser.parse_args()
    if args.report.exists():
        raise FileExistsError(args.report)
    old, raw, required, review = read_checks(args.workflows, args.review_only)
    probe = (host1.here / "legacyqa.auf").resolve(strict=True)
    native = {}
    if 56 in required:
        required.add(57)  # audio_link.tra runs via the parent in the same scene
    for j, batch in enumerate(GROUPS):
        ids = [i for i in batch if i in required]
        if not ids:
            continue
        print("Host group", j, ids, flush=True)
        with tempfile.TemporaryDirectory(prefix="v1-", dir=host1.here) as tmp:
            for key, evidence in host_group(ids, probe, Path(tmp)):
                if key in native:
                    raise ValueError(f"Duplicate host result {key}")
                native[key] = evidence
    dll_ids = required - {i for i, _ in native}
    if dll_ids:
        if dll_ids - DLL_ONLY.keys():
            raise ValueError(f"Unclassified dependencies {dll_ids - DLL_ONLY.keys()}")
        reference = (host1.here / "reference.exe").resolve(strict=True)
        with tempfile.TemporaryDirectory(prefix="dll-", dir=host1.here) as tmp:
            for key, evidence in standalone(dll_ids, reference, Path(tmp)):
                if key in native:
                    raise ValueError(f"Duplicate x86 result {key}")
                native[key] = evidence
    expected = {(i, v) for i in required for v in VARIANTS}
    if set(native) != expected:
        raise ValueError(f"Missing or unexpected evidence {set(native) ^ expected}")
    counts = Counter()
    with args.report.open("x", encoding="utf-8-sig", newline="") as f:
        writer = csv.writer(f)
        writer.writerow(["id", "review", "variant", "offline", "optional", "reference", "setup",
                         "frames", "calls", "ref_sha256", "v2_steps"])
        for key in sorted(old):
            i, v = key
            if routes.keys[i][0] in REFERENCE_ONLY:
                continue
            evidence = native.get(key, ("LuaJIT", "mock", 0, 1, ""))
            counts[evidence[0], i in review] += 1
            writer.writerow([i, int(i in review), v, *old[key], *evidence, len(raw[key])])
    print("Reference cases by runner and review membership", counts)
    print("V2 steps", sum(map(len, raw.values())))


if __name__ == "__main__":
    main()

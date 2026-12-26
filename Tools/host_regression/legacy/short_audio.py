"""Exercise 56/57 with valid PCM, truncated tails and real one-frame AVIs."""

import csv
import json
import subprocess
import sys

from host1 import base, init, legacy, project, render, target
from routes import fixture, prepare, script, trial

sys.path.insert(0, str(project / "Tools"))
from repair_legacy_audio import repair


def isolated(name, n, source, *, reject=False):
    d = target(name)
    src = init(d, 320, 240, n, media=source, reject_fixture=reject)
    prepare(d, [57])
    for alt in (0, 1):
        (d / f"script/q57{alt}.anm").write_text(script(57, alt, d, True), encoding="cp932", newline="\r\n")
        src += fixture(alt, 1, n, 57, alt).replace("layer=1", f"layer={alt + 1}")
    try:
        render(d, src, 25)
    except RuntimeError as err:
        log = (d / "probe.log").read_text("cp932", errors="replace")
        if (
            reject
            and str(err).endswith("exit=0x0")
            and ("incomplete PCM" in log or (n == 1 and "invalid PCM fixture" in log))
            and "dropped" not in log
            and not (d / "calls.tsv").exists()
        ):
            return None
        raise
    if reject:
        raise ValueError("short audio reached the DLL")
    calls = list(csv.reader((d / "calls.tsv").read_text("cp932").splitlines(), delimiter="\t"))
    if any(r[3] != "true" for r in calls) or {(int(r[1]), int(r[2])) for r in calls} != {
        (a, i) for a in (0, 1) for i in range(n)
    }:
        raise ValueError("missing effect or native error")
    # Compare both endpoints with in-range reads of the same source.
    values = {}
    for line in (d / "neighbors.tsv").read_text("ascii").splitlines():
        a, i, off, *bins = map(int, line.split("\t"))
        key = (a, i, off)
        if values.setdefault(key, bins) != bins or len(bins) != 16 << a:
            raise ValueError("unstable spectrum")
    if len(values) != 6 * n:
        raise ValueError("incomplete spectrum")
    for (a, i, off), bins in values.items():
        if values[a, max(0, min(n - 1, i + off)), 0] != bins:
            raise ValueError((name, a, i, off))
    return len(values)


def main(prefix):
    out = target(prefix + "-sources")
    out.mkdir()
    binary = legacy / "exe_files/ffmpeg.exe"
    report = []
    for n, cut in [(1, 0), (2, 1024), (4, 2048)]:
        bad = out / f"short-{n}.avi"
        subprocess.run(
            [
                binary,
                "-nostdin",
                "-v",
                "error",
                "-i",
                base(320, 240, n),
                "-c:v",
                "copy",
                "-af",
                f"atrim=end_sample={cut}",
                "-c:a",
                "pcm_s16le",
                bad,
            ],
            check=True,
        )
        isolated(f"{prefix}-reject-{n}", n, bad, reject=True)
        name = f"{prefix}-fixed-{n}"
        original = bad.read_bytes()
        reads = isolated(name, n, bad)
        if bad.read_bytes() != original:
            raise ValueError("input was modified")
        added = int((out.parent / name / "padded-samples.txt").read_text("ascii"))
        if added != 800 * n - cut:
            raise ValueError("unexpected repair length")
        report.append({"frames": n, "original_samples": cut, "added": added, "reads": reads})
    single = base(320, 240, 1)
    copy = out / "already-complete.avi"
    if repair(single, copy, binary) != 0 or single.read_bytes() != copy.read_bytes():
        raise ValueError("complete input was altered")
    try:
        repair(single, copy, binary)
    except FileExistsError:
        pass
    else:
        raise ValueError("unexpected overwrite")
    single_reads = isolated(prefix + "-single", 1, single)
    sizes = [1, 2, 3, 4, 8, 24]
    for n in sizes:
        trial(f"{prefix}-pair-{n}", [57], n)
    data = {
        "repaired": report,
        "single_reads": single_reads,
        "paired_effect_lengths": sizes,
        "paired_reads": sum(sizes) * 6,
    }
    (out / "audio.json").write_text(json.dumps(data, indent=2), encoding="utf8")
    print(data)


if __name__ == "__main__":
    main(sys.argv[1])

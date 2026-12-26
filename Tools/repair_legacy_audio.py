"""Make a new AviUtl 1.x AVI with a complete PCM tail. Never edit the source."""

import argparse
import os
import shutil
import subprocess
import tempfile
from fractions import Fraction
from pathlib import Path


def _run(binary, *args):
    return subprocess.check_output([str(binary), "-nostdin", "-v", "error", "-xerror", *map(str, args)])


def _packets(binary, path):
    report = _run(binary, "-i", path, "-map", "0", "-c", "copy", "-f", "framecrc", "-")
    fields = {}
    video = []
    for row in report.decode("utf8", errors="replace").splitlines():
        if row.startswith("#"):
            key, _, value = row[1:].partition(":")
            fields[key] = value.strip()
        elif row.strip():
            index, _, pts, duration, size, crc, *_ = map(str.strip, row.split(","))
            if index == "0":
                video.append((int(pts), int(duration), int(size), crc))
    if (
        fields.get("media_type 0") != "video"
        or fields.get("codec_id 1") != "pcm_s16le"
        or "media_type 2" in fields
    ):
        raise ValueError("Expected an AVI with a video stream followed by a 16-bit PCM stream")
    if not video:
        raise ValueError("Empty video")
    end = 0
    for pts, ticks, _, _ in video:
        if ticks <= 0 or pts != end:
            raise ValueError("Expected a contiguous presentation timeline")
        end += ticks
    rate = int(fields["sample_rate 1"])
    duration = Fraction(fields["tb 0"]) * end
    channels = {"mono": 1, "stereo": 2}.get(fields.get("channel_layout_name 1"))
    if not channels or duration > 60 or not (8000 <= rate <= 192000):
        raise ValueError("Expected short mono or stereo PCM")
    return video, rate, channels, duration


def repair(source, destination, ffmpeg="ffmpeg"):
    source = Path(source).resolve(strict=True)
    destination = Path(destination).absolute()
    if destination.exists():
        raise FileExistsError(destination)
    if source.suffix.lower() != ".avi" or destination.suffix.lower() != ".avi":
        raise ValueError("AVI input and output required")
    metadata = _packets(ffmpeg, source)
    _, rate, channels, duration = metadata
    total = -(-duration.numerator * rate // duration.denominator)

    def pcm(p):
        return _run(ffmpeg, "-i", p, "-map", "0:a:0", "-c:a", "copy", "-f", "s16le", "-")

    before = pcm(source)
    if len(before) % (channels * 2):
        raise ValueError("Partial PCM sample")
    missing = max(0, total - len(before) // (channels * 2))
    with tempfile.TemporaryDirectory(dir=destination.parent) as tmp:
        stage = Path(tmp) / "complete.avi"
        if missing:
            _run(
                ffmpeg,
                "-i",
                source,
                "-map",
                "0",
                "-c:v",
                "copy",
                "-c:a",
                "pcm_s16le",
                "-af",
                f"apad=pad_len={missing}",
                stage,
            )
        else:
            shutil.copyfile(source, stage)
        if _packets(ffmpeg, stage) != metadata or pcm(stage) != before + bytes(missing * channels * 2):
            raise ValueError("Output changed video packets, timing or existing PCM")
        # Publish only after validation. Hard linking cannot replace an existing file.
        os.link(stage, destination)
    return missing


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("paths", nargs="+", type=Path, metavar="AVI")
    parser.add_argument("--ffmpeg", default="ffmpeg")
    parser.add_argument("--batch", action="store_true", help="Save each input as <stem>.pcm.avi")
    args = parser.parse_args()
    if not args.batch:
        if len(args.paths) != 2:
            parser.error("Specify source and destination, or use --batch")
        print("Silent sample frames appended", repair(*args.paths, ffmpeg=args.ffmpeg))
        return 0

    failed = False
    for source in args.paths:
        out = source.with_suffix(".pcm.avi")
        try:
            count = repair(source, out, args.ffmpeg)
        except (OSError, ValueError, subprocess.CalledProcessError) as error:
            print(f"Skipped {source} ({error})")
            failed = True
        else:
            print(f"Saved {out} (+{count} silent samples per channel)")
    return int(failed)


if __name__ == "__main__":
    raise SystemExit(main())

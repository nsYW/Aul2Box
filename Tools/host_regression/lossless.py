"""Wrap AviUtl2's bottom-up RGB24 DIB and PCM in Matroska and check both decoded streams."""
import argparse
import hashlib
from pathlib import Path
import subprocess


def encode(ffmpeg, folder, output):
    video = folder / "frames.bgr"
    audio = folder / "audio.pcm"
    if video.stat().st_size != 600*1920*1080*3 or audio.stat().st_size != 480000*2*2:
        raise ValueError("Incomplete SDK export")
    exe = [str(ffmpeg), "-hide_banner", "-loglevel", "error", "-xerror", "-nostdin", "-n"]
    output.parent.mkdir(exist_ok=True, parents=True)
    subprocess.run(exe + [
        "-f", "rawvideo", "-pixel_format", "bgr24", "-video_size", "1920x1080", "-framerate", "60",
        "-i", str(video), "-f", "s16le", "-ar", "48000", "-ac", "2", "-i", str(audio),
        "-vf", "vflip", "-c:v", "ffv1", "-level", "3", "-pix_fmt", "bgr0", "-threads", "8",
        "-slices", "16", "-c:a", "pcm_s16le", str(output)], check=True)
    for original, params in (
            (video, ["-map", "0:v:0", "-vf", "vflip", "-pix_fmt", "bgr24", "-fps_mode", "passthrough",
                     "-f", "rawvideo"]),
            (audio, ["-map", "0:a:0", "-f", "s16le"])):
        with subprocess.Popen(exe + ["-threads", "8", "-i", str(output)] + params + ["pipe:1"],
                              stdout=subprocess.PIPE) as process, original.open("rb") as raw:
            size = 1920*1080*3 if original == video else 48000*2*2
            chunks = 0
            while block := raw.read(size):
                if process.stdout.read(size) != block:
                    raise ValueError(f"Mismatch in {original.name} at block {chunks}")
                chunks += 1
            if process.stdout.read(1) or process.wait() != 0:
                raise ValueError(f"Unexpected output decoding {original.name}")
        print(output.name, original.name, chunks, "blocks identical", flush=True)
    with output.open("rb") as movie:
        print(hashlib.file_digest(movie, "sha256").hexdigest(), output.name, flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--ffmpeg", default="ffmpeg")
    args = parser.parse_args()
    encode(args.ffmpeg, args.folder, args.output)

"""Export real short WAV objects with an audio-driven track in AviUtl2."""

import hashlib
import json
import sys
import wave

import numpy as np
from host1 import here, project
from host2 import head, run, v2


def main(name):
    samples = (
        1,
        2,
        63,
        255,
        256,
        511,
        512,
        513,
        799,
        800,
        801,
        1024,
        1599,
        1600,
        1601,
        2048,
        3200,
        6421,
        800,
    )
    expected = np.zeros((600 * 800, 2), dtype="<i2")
    # Audio-only files in the first 120 frames exposed an invalid video
    # probe in PerfOpt. This test must exercise the full startup lookahead.
    timeline = head
    zero = ("cursor.frame=0", "preview.frame=0", "display.frame=0")
    if not set(zero).issubset(timeline.splitlines()):
        raise ValueError("Test requires the initial cursor, preview and display at frame zero")
    records = []
    for i, n in enumerate(samples):
        start = 30 * i if i < len(samples) - 1 else 599
        # Leave the object on the timeline past the last valid sample.
        end = min(599, start + (n + 799) // 800 + 1)
        path = here / f"{name}-{i}.wav"
        data = np.zeros((n, 2), dtype="<i2")
        data[::4] = (-1 if i % 2 else 1) * 14000
        data[-1] = data[0]
        expected[800 * start : 800 * start + n] = data
        records.append({"start": start, "end": end, "samples": n})
        with wave.open(str(path), "wb") as stream:
            stream.setparams((2, 2, 48000, 0, "NONE", ""))
            stream.writeframes(data.tobytes())
        timeline += f"""[{i}]
layer=0
frame={start},{end}
[{i}.0]
effect.name=音声ファイル
ファイル={path}
再生位置=0.00
再生速度=100.00
[{i}.1]
effect.name=音声再生
音量=100.00
左右=0.00
"""
    track = "間引と音連動@Aul2Box_Ease,0|1,8,0,0,1,0,0,0,1,0"
    k = len(samples)
    timeline += f"""[{k}]
layer=1
frame=0,599
[{k}.0]
effect.name=図形
図形の種類=四角形
サイズ=64
色=ffffff
[{k}.1]
effect.name=標準描画
X=-180.00,180.00,{track}
Y=0.00
拡大率=100.000
透明度=0.00
"""
    d = run(
        name,
        timeline,
        sync_perfopt=True,
        files=["[Aul2Box_Pack]/@Aul2Box_Audio.anm2", "[Aul2Box_Pack]/@Aul2Box_Ease.tra2"],
    )
    perf = "Plugin/PerfOpt/PerfOpt.aux2"
    binary = (v2 / "data" / perf).read_bytes()
    if binary != (project / perf).read_bytes():
        raise ValueError("The portable host must contain the current PerfOpt build")
    actual = np.fromfile(d / "audio.pcm", dtype="<i2").reshape(expected.shape)
    norm = (d / "normalized.aup2").read_text("utf-8-sig")
    if not set(zero).issubset(norm.splitlines()):
        raise ValueError("Preview, cursor or display moved away from frame zero")
    if track not in norm or norm.count("effect.name=音声ファイル\n") != len(samples):
        raise ValueError("Missing audio objects or easing parameters")
    video = np.memmap(d / "frames.bgr", mode="r", dtype=np.uint8, shape=(600, 1080, 1920, 3))
    line = video[:, 540, :, 0]
    positions = (line >= 128).argmax(axis=1)
    active = expected.reshape(600, 800, 2).any(axis=(1, 2))
    for rec in records:
        first = rec["start"]
        rec["positions"] = positions[first : rec["end"] + 1].tolist()
    results = {
        "fixtures": records,
        "perfopt_sha256": hashlib.sha256(binary).hexdigest(),
        "preview_frame": 0,
        "different_samples": int(np.count_nonzero(actual != expected)),
        "silent_frames": int((~active).sum()),
        "silent_positions": np.unique(positions[~active]).tolist(),
        "active_frames": int(active.sum()),
        "responses": int((positions[active] > 748).sum()),
    }
    (d / "short.json").write_text(json.dumps(results, indent=2), encoding="utf8")
    print({key: value for key, value in results.items() if key != "fixtures"})
    np.testing.assert_array_equal(actual, expected)
    if not np.all((line >= 128).sum(axis=1) == 64):
        raise ValueError("Missing or malformed visual marker")
    if results["silent_positions"] != [748] or results["responses"] != results["active_frames"]:
        raise ValueError("stale or missing visual response")


if __name__ == "__main__":
    main(sys.argv[1])

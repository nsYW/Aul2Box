"""Compare tagged GPU primitive order to a serialized draw of the same faces."""
import argparse
from pathlib import Path
import tempfile

import numpy as np

from camera_blend_cases import draw, fixture
from standard_output import capture, check_profile


def coincident(mode, quad, count, reverse):
    # Two groups share a plane, but the last face has a different Z to
    # require the sorted blend path. Extra faces carry no opacity. Exercise
    # the low/high ordinal boundary, the last legal face and both colour orders.
    first = "0,0,1" if reverse else "1,0,0"
    last = "1,0,0" if reverse else "0,0,1"
    corners = [(-120, -70), (100, -70), (100, 70)]
    if quad:
        corners.append((-120, 70))
    def face(color, z, opacity):
        return " ".join(f"t[#t+1]={{{x},{y},{z},{color},{opacity}}}" for x, y in corners)
    body = ("local t={} " + face(first, 0, ".78") +
            f" for k=1,{count-3} do " + face("0,0,0", 0, 0) + " end " +
            face("0,1,0", 7, ".34") + " " + face(last, 0, ".86") +
            f" obj.drawpoly(t,{len(corners)},.88)")
    return draw(mode, body=body)


def verify(profile):
    check_profile(profile)
    for moving in (False, True):
        def cases(large):
            return [coincident(mode, quad, count if large else 3, reverse)
                    for mode in ("mul", "overlay") for reverse in (False, True)
                    for quad in (False, True)
                    for count in ((65, 129, 4096) if quad else (129, 257, 21845))]
        small, large = cases(False), cases(True)
        n = len(small)
        with tempfile.TemporaryFile(dir=profile) as ref:
            def run(items, inspect):
                return capture(profile, fixture(True, items, moving, True, "通常"), n, 0,
                               expected_scripts=n, inspect_frame=inspect)
            hashes, _ = run(small, lambda _, block: ref.write(block))
            if len(set(hashes)) < 4 or any(hashes[j] == hashes[j+6] for j in (0, 12)):
                raise RuntimeError("Inactive order controls")
            ref.seek(0)
            def compare(i, block):
                a = np.frombuffer(ref.read(len(block)), "u1")
                b = np.frombuffer(block, "u1")
                if not np.array_equal(a, b):
                    raise RuntimeError((moving, i, int((a != b).sum()), "channels differ"))
            _, report = run(large, compare)
            print(dict(moving=moving, exact=n, **report), flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--profile", required=True, type=Path)
    verify(parser.parse_args().profile)

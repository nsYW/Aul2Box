"""Check #235 over two processed layers with actual shader dispatch receipts."""
import argparse
import csv
from pathlib import Path

import numpy as np

from effect_cases import bridge
from random_raster_cases import project
from standard_output import capture


COUNT = 12
PACK = Path(__file__).resolve().parents[2] / "Script/[Aul2Box_Pack]"


def pair(active):
    # Keep transparent margins on the top two layers. The middle layer
    # moves behind the foreground and both opacities change over time.
    setup = """
    local w,h=640,360
    local f=obj.frame
    local function layer(slot,width,height,color,x,y,opacity)
        obj.setoption("drawtarget","tempbuffer",w,h)
        obj.clearbuffer("tempbuffer",w,h)
        obj.clearbuffer("object",width,height,color)
        obj.draw(x,y,0,1,opacity)
        obj.copybuffer("cache:probe"..slot,"tempbuffer")
        obj.setoption("drawtarget","framebuffer")
    end
    layer(2,w,h,0x155ca8,0,0,1)
    layer(1,260,220,0xf18214,f*14-80,0,(f+1)/12)
    layer(3,200,160,0x74f08a,40,28,(12-f)/12)
    """
    if not active:
        return project(setup + """
            for _,slot in ipairs({2,1,3}) do
                obj.copybuffer("object","cache:probe"..slot)
                obj.draw()
            end
        """, COUNT)
    raw = (PACK / "@Aul2Box_Transition.scn2").read_text("utf-8-sig")
    branch = raw[raw.index("if lp_mat==5 and B"):].split("\nlocal background=", 1)[0]
    assert branch.count("_abpx(") == 2 and "render_buffer" in branch
    # Inline controls have no package loader. Run the same bus and shader
    # functions in place. A rejected dispatch must fail the pixel comparison.
    core = (PACK.parent / "aul2box.lua").read_text("utf-8-sig")
    def block(header):
        start = core.index("    " + header)
        end = core.index("\n    end", start)
        return core[start:end] + " end"
    methods = [block(name) for name in (
        "local function ensure_bus(", "local function peek_sub(",
        "local function render_frame(", "local function matches_render(",
        "function bus.stamp_render(", "function bus.render_key(",
        "function bus.read_render(", "function bus.render_buffer(", "function bus.raw(",
        "local function shader(host,", "function render.pixel(")]
    body = " ".join(line.partition("--")[0].strip() for line in "\n".join(methods).splitlines())
    functions = bridge() + """
    local bus,math_floor,samplers={},math.floor,{clamp=2}
    B.bus=bus
    local function safe_num(x,d) return type(x)=="number" and x or d end
    """ + body + """
    """
    layer_script = (PACK / "@Aul2Box_LayerBus.anm2").read_text("utf-8-sig")
    marker = layer_script.index("    local record=Bus.stamp_render({name=cname")
    end = layer_script.index("    if not frame and not keep", marker)
    publish = " ".join(line.partition("--")[0].strip() for line in layer_script[marker:end].splitlines())
    producer = setup + functions + """
    local Bus=bus
    local bank=Bus.raw()
    bank.buffers={}
    local function key(n) return bus.render_key(obj,n) end
    for slot=1,3 do
        local cname="cache:aul2_bus_"..key(slot)
        assert(obj.copybuffer(cname,"cache:probe"..slot))
    """ + publish + " end obj.alpha=0 "
    consumer = functions + """
    local native=setmetatable({pixelshader=function() return false end},{__index=obj})
    local function _abpx(_,...) return render.pixel(native,...) end
    local w,h,f=640,360,obj.frame
    local lp_mat,lp_base,lp_post,lp_front,buf_a=5,2,1,f%2==0 and 0 or 3,"object"
    obj.copybuffer("object","cache:aul2_bus_"..bus.render_key(obj,3))
    """
    branch = " ".join(line.partition("--")[0].strip() for line in branch.splitlines())
    branch = branch.replace("obj.draw()", 'if commits~=2 then obj.clearbuffer("object",w,h,0xff00ff) end obj.draw()')
    first = project(producer, COUNT)
    second = project(consumer + branch + '\nobj.clearbuffer("object",w,h,0xff00ff) obj.draw()', COUNT)
    card = second.split('[0]\n', 1)[1].replace('layer=0', 'layer=1').replace('[0.', '[1.')
    return first + '[1]\n' + card


def run(profile, output):
    refs, report = [], []

    def reference(i, data):
        pixels = np.frombuffer(data, "u1").reshape(-1, 3)
        if not pixels[0].any() or (pixels == pixels[0]).all():
            raise ValueError(f"Invalid control frame {i}")
        refs.append(pixels.copy())

    def compare(i, data):
        pixels = np.frombuffer(data, "u1").reshape(-1, 3)
        delta = np.abs(refs[i].astype("i2") - pixels)
        report.append((i, 3 if i % 2 else 0, int(delta.any(axis=1).sum()), int(delta.max())))

    capture(profile, pair(False), COUNT, 0, inspect_frame=reference)
    _, stats = capture(profile, pair(True), COUNT, 0, inspect_frame=compare)
    with output.open("x", encoding="utf8", newline="") as f:
        writer = csv.writer(f, lineterminator="\n")
        writer.writerow(("frame", "foreground_slot", "changed_pixels", "peak_bgr"))
        writer.writerows(report)
    if len(report) != COUNT or any(row[-1] > 1 for row in report):
        raise ValueError(f"Unexpected output {report}")
    print(stats, "peak", max(r[-1] for r in report))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--profile", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    run(args.profile, args.output)

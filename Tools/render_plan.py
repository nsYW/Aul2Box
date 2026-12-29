"""Lower eligible terminal effects in a disposable AviUtl2 render copy.

The caller supplies a trusted build of GfxCore. Never load a library named
by a project. Only the temporary copy gets replacement descriptors.
"""
import ctypes
from pathlib import Path
import re


# All omitted parameters must have their stock defaults. Save files may
# contain those defaults explicitly, including differently formatted zeros.
FILTERS = {
    "モザイク": ("mosaic", "サイズ", {"タイル風": "0"}),
    "ぼかし": ("blur", "範囲", {"縦横比": "0", "光の強さ": "0", "サイズ固定": "0"}),
    "レンズブラー": ("lens", "範囲", {"光の強さ": "32", "形状": "円", "サイズ固定": "0"}),
    "放射ブラー": ("radial", "範囲", {"X": "0", "Y": "0", "サイズ固定": "0"}),
    "色ずれ": ("shift", "ずれ幅", {}),
    "ミラー": ("mirror", "境目調整", {}),
    "極座標変換": ("polar", "中心幅", {}),
    "方向ブラー": ("direction", "範囲", {"サイズ固定": "0"}),
}
INTEGER = re.compile(r"(-?[0-9]{1,6})(?:\.0+)?")


def validator(library: Path):
    dll = ctypes.CDLL(str(library.resolve(strict=True)))
    check = dll.GfxCore_CheckPlanV1
    check.argtypes = [ctypes.c_char_p]
    check.restype = ctypes.c_int32
    compile_image = getattr(dll, "GfxCore_CompileImageCallV1", None)
    if compile_image:
        compile_image.argtypes = [ctypes.c_char_p, ctypes.POINTER(ctypes.c_char), ctypes.c_uint32]
        compile_image.restype = ctypes.c_int32
        check.compile_image = compile_image
    return check


def animation(source, settings):
    """Read a single pure motion section. No Lua or configuration is executed."""
    body, tracks = [], {}
    for line in source.splitlines():
        line = line.strip()
        if not line or line.startswith("--label:"):
            continue
        track = re.fullmatch(r"--track([0-9]):([^,]+),(-?[0-9]+),(-?[0-9]+),(-?[0-9]+)", line)
        if track:
            n, key, lo, hi, default = track.groups()
            raw = INTEGER.fullmatch(settings.pop(key, default))
            if n in tracks or not raw or not int(lo) <= int(raw[1]) <= int(hi):
                return None
            tracks[n] = "(" + raw[1] + ")"
        elif line.startswith("obj."):
            body.append(line)
        else:
            return None
    if settings or not body:
        return None
    return re.sub(r"\bobj\.track([0-9])\b", lambda m: tracks.get(m[1], m[0]), ";".join(body))


def descriptor(items, animations, check=None):
    name = items.pop("effect.name", None)
    if name == "スクリプト制御" and items.keys() == {"スクリプト"}:
        script = items["スクリプト"]
        compile_image = getattr(check, "compile_image", None)
        if compile_image and script.lstrip().startswith("obj.effect"):
            result = ctypes.create_string_buffer(48)
            if compile_image(script.encode("utf8"), result, len(result)):
                return result.value.decode("ascii")
            return None
        return "motion:" + script
    if name in FILTERS:
        op, main, defaults = FILTERS[name]
        value = INTEGER.fullmatch(items.pop(main, ""))
        if not value:
            return None
        suffix = ""
        if op in ("direction", "shift"):
            angle = INTEGER.fullmatch(items.pop("角度", ""))
            if not angle:
                return None
            suffix = ":" + angle[1]
        for key, field in items.items():
            num = INTEGER.fullmatch(field)
            if defaults.get(key) != (num[1] if num else field):
                return None
        return op + ":" + value[1] + suffix
    if name in animations:
        code = animation(animations[name], items)
        if code:
            return "motion:" + code
    return None


def render_copy(project, check, animations=None):
    """Preserve object numbers, layers, time ranges and all unhandled text.

    Only one filter between a stock input and standard output is eligible.
    No inserting filters, rewriting source files or editing a live project.
    """
    if "\x00" in project or project.count("[project]") != 1:
        return project, {}
    sections = re.split(r"(?m)(?=^\[[^\]\r\n]+\]\r?$)", project)
    objects, changed = {}, {}
    for index, section in enumerate(sections):
        head, _, body = section.partition("\n")
        match = re.fullmatch(r"\[([0-9]+)\.([0-9]+)\]\r?", head)
        if match:
            entries = objects.setdefault(match[1], {})
            if match[2] in entries:
                return project, {}
            entries[match[2]] = (index, body.splitlines())
    for object_id, entries in objects.items():
        if entries.keys() != {"0", "1", "2"}:
            continue
        source = entries["0"][1]
        if not source or source[0] not in ("effect.name=図形", "effect.name=動画ファイル", "effect.name=画像ファイル"):
            continue
        first, last = entries["1"], entries["2"]
        if first[1][:1] == ["effect.name=標準描画"]:
            first, last = last, first
        if last[1][:1] != ["effect.name=標準描画"]:
            continue
        index, lines = first
        fields = [line.split("=", 1) for line in lines if line]
        if any(len(item) != 2 for item in fields) or len(fields) != len(dict(fields)):
            continue
        code = descriptor(dict(fields), animations or {}, check)
        if not code or not code.isascii() or not check(code.encode("ascii")):
            continue
        header = sections[index].partition("\n")[0]
        nl = "\r\n" if header.endswith("\r") else "\n"
        sections[index] = header + "\neffect.name=GfxCore::Dispatch" + nl + "token_str=plan1:" + code + nl
        changed[object_id] = code.partition(":")[0]
    return "".join(sections), changed

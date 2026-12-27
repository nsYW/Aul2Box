"""Build the installed family panels from the hidden, project-compatible sections.

Run with --write after changing a member or its translation. Shader programs
remain registered at their original names. All routing is compiled at build
time so AviUtl never needs to read, evaluate or import other script files.
"""
import argparse
import re
from collections import Counter
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
PACK = ROOT / "Script" / "[Aul2Box_Pack]"
LANGS = ("Default", "简体中文", "English", "한국어")
FAMILIES = {
    "Transition.scn2": [
        (("複合トランジション", "高级转场", "Advanced Transitions", "고급 전환"),
         "多帯域切替 網点ディザ切 シャッター切 3D回転切替 モザイク切替 波紋と閃光切 レンズスライド", 6),
    ],
    "Spectrum.obj2": [
        (("音声ビジュアライザー", "音频可视化", "Audio Visualizer", "오디오 시각화"),
         "棒スペクトル 波形オシロ 3D立体波形", 0),
    ],
    "Fracture.anm2": [
        (("破片と崩壊", "碎片与破坏", "Shatter and Collapse", "파편과 붕괴"),
         "ガラス破砕 斬撃カット ジグソー ドミノ倒壊", 0),
    ],
    "Spline.obj2": [
        (("パスと曲線", "路径与曲线", "Paths and Curves", "경로와 곡선"),
         "滑らか曲線 移動軌跡線 Trackingライン", 0),
    ],
    "Model3D.obj2": [
        (("立体モデル", "三维模型", "3D Models and Primitives", "3D 모델과 기본 도형"),
         "3Dモデル 基本3D立体", 0),
    ],
    "Mask.anm2": [
        (("マスクと切り抜き", "遮罩与裁剪", "Masks and Cropping", "마스크와 자르기"),
         "ハーフトーン抜 図形マスク 解析ワイプ 特殊クリップ", 0),
    ],
    "Stylize.anm2": [
        (("信号グリッチ", "数字故障", "Digital Glitches", "디지털 글리치"),
         "デジタル崩壊 VHSテープ ピクセル整列", 0),
        (("アートスタイル", "艺术风格化", "Art Styles", "아트 스타일"),
         "油絵筆致 線画スケッチ クラフト加工 ペン版画調 質感トゥーン", 4),
    ],
}
KIND = ("効果の種類", "效果类别", "Effect type", "효과 유형")
TIP = (
    "種類を切り替えると、その種類の設定だけが表示されます。各種類の設定は保持されます。",
    "切换类别时只显示当前效果的设置，其他类别的参数会保留。",
    "Switch types to show their controls. Settings for other types are retained.",
    "유형을 전환하면 해당 설정만 표시됩니다. 다른 유형의 값은 유지됩니다.",
)
SELECTOR = "family_mode"
SHADER = re.compile(r"^--\[\[(?:pixel|compute)shader@([^:\n]+):.*?^\]\][ \t]*\n?", re.M | re.S)
DECL = re.compile(r"^--(\w+)(?:@([^:]+))?:(.*)$")
SECTION = re.compile(r"^@([^\n]+)\n(.*?)(?=^@|\Z)", re.M | re.S)
HEADER = re.compile(r"^--(?:label|information|require):|^--(?:filter|hidemenu)$")


def fields(source):
    return {name: body for name, body in SECTION.findall(source)}


def split_source(body, title):
    shaders = SHADER.findall(body)
    lines = SHADER.sub("", body).strip().splitlines()
    header = []
    for i, line in enumerate(lines):
        if HEADER.match(line) or not line.strip():
            continue
        if not line.startswith("--"):
            break
        if line == "--group":
            line = "--group@_end:__end"
        if re.fullmatch(r"--hide@\w+", line):
            line += ":"
        if DECL.match(line):
            header.append(line)
    code = "\n".join(lines[i:]).rstrip()
    if "--[[" in code and "shader@" in code:
        raise ValueError(f"Unparsed shader in {title}")
    for shader in shaders:
        code = code.replace('"' + shader + '"', '"' + shader + '@' + title + '"')
    return header, code


def panel(stem, title, members, default, bodies):
    sources = [split_source(bodies[m], m + stem) for m in members]
    common = []
    if all(any(x.startswith("--select@ease_mode:") for x in h) and
           not any(x.startswith("--hide@ease_mode:") for x in h) for h, _ in sources):
        def easing(h):
            return [x for x in h if x.startswith("--group@grp_easing:") or
                    re.match(r"--(?:select|track|hide)@ease_", x)]
        common = easing(sources[0][0])
        if any(easing(h) != common for h, _ in sources):
            common = []
    label = re.search(r"(?m)^--label:.*", bodies[members[0]])[0]
    out = ["--information:Aul2Box " + title, label, "--require:2003500"]
    filters = ["--filter" in bodies[m].splitlines() for m in members]
    if any(filters):
        if not all(filters):
            raise ValueError(f"Incompatible filter policies in {title}")
        out.append("--filter")
    choices = ",".join(f"{m}={i}" for i, m in enumerate(members))
    out.append(f"--select@{SELECTOR}:{KIND[0]}={default},{choices}")
    labels, options, calls = [], [], []
    seen_keys, seen_vars = {KIND[0]}, {SELECTOR}
    common_vars = {DECL.match(l)[2] for l in common}
    names = Counter()
    for head, _ in sources:
        for line in head:
            kind, var, text = DECL.match(line).groups()
            if kind != "hide" and line not in common:
                names[re.split("[=,]", text)[0]] += 1
    for index, (member, (head, code)) in enumerate(zip(members, sources)):
        rename = {}
        conditions = f"{SELECTOR}~={index}"
        head = [line for line in head if line not in common]
        if head and not head[0].startswith("--group"):
            head.insert(0, f"--group@grp_page{index}:{member},true")
        if index == 0 and common:
            out.extend(common)
        # Use separate saved values even when two branches once used the same variable name.
        serial = 0
        for line in head:
            kind, var, text = DECL.match(line).groups()
            if kind in ("hide", "trackgroup") or not var or var == "_end":
                continue
            if var in rename:
                raise ValueError(f"Duplicate parameter {var} in {member}")
            target = var if var not in seen_vars else f"p{index}_{var}"
            if target in seen_vars:
                raise ValueError(f"Duplicate generated parameter {target} in {title}")
            rename[var] = target
            seen_vars.add(target)
        for line in head:
            kind, var, text = DECL.match(line).groups()
            if var == "_end":
                out.append("--group")
                continue
            if kind == "hide":
                cond = re.sub(r"^\w+", lambda m: rename.get(m[0], m[0]), text)
                out.append(f"--hide@{rename.get(var,var)}" + (":" + cond if cond else ""))
                continue
            if kind == "group" and not var:
                serial += 1
                target = f"grp_page{index}_{serial}"
            elif kind == "trackgroup":
                target = ",".join(rename[v] for v in var.split(","))
            else:
                target = rename[var]
            key = re.split("[=,]", text)[0]
            tail = text[len(key):]
            # AviUtl2 saves the Japanese field label. Duplicates collide on reopen.
            qualified = names[key] > 1 or key in seen_keys
            old_keys = key.split("|")
            new_keys = []
            for old in old_keys:
                name = member + "・" + old if qualified or old in seen_keys else old
                if name in seen_keys:
                    name += f"・{target}"
                seen_keys.add(name)
                new_keys.append(name)
                labels.append((index, name, old, kind))
            if kind == "select":
                for opt in tail.split(",")[1:]:
                    options.append((index, opt.rsplit("=", 1)[0]))
            elif kind == "track":
                parts = tail.split(",")
                if len(parts) > 5 and parts[5]:
                    options.append((index, parts[5]))
                if len(parts) >= 5 and re.fullmatch(r"\d+(?:\.\d+)?", parts[4]):
                    step = parts[4]
                    parts[4] = "1" if "." not in step else "0." + "0"*(len(step.split(".")[1])-1) + "1"
                    tail = ",".join(parts)
            out.append(f"--{kind}@{target}:{'|'.join(new_keys)}{tail}")
            if kind != "trackgroup" and f"--hide@{var}:" not in head:
                out.append(f"--hide@{target}:{conditions}")
        # Isolate locals and returns. Pass alias names and the largest panels' excess
        # parameters explicitly to stay below the LuaJIT upvalue and register limits.
        controls = [k for k in rename if not k.startswith("grp_")]
        params = [k for k in controls if rename[k] != k]
        extra = max(0, len(controls) + len(common_vars) - 48 - len(params))
        params += [k for k in controls if k not in params][:extra]
        args = ",".join(rename[k] for k in params)
        calls += [f"if {SELECTOR} == {index} then", f"    return (function({','.join(params)})",
                  code, f"    end)({args})", "end"]
    return "\n".join(out + [""] + calls) + "\n\n", labels, options, common


def translations(data, name):
    match = re.search(r"(?ms)^\[" + re.escape(name) + r"\]\n(.*?)(?=^\[|\Z)", data)
    if not match:
        raise KeyError(name)
    return dict(row.split("=", 1) for row in match[1].splitlines() if "=" in row)


def put(data, name, values):
    block = "[" + name + "]\n" + "".join(f"{k}={v}\n" for k, v in values.items()) + "\n"
    match = re.search(r"(?ms)^\[" + re.escape(name) + r"\]\n.*?(?=^\[|\Z)", data)
    if not match:
        return data.replace("[Effect]\n", block + "[Effect]\n", 1)
    return data[:match.start()] + block + data[match.end():]


def localize(data, lang, stem, titles, members, labels, options, common):
    title = titles[0] + stem
    names = [name + stem for name in members]
    old = [translations(data, name) for name in names]
    help_text = [translations(data, "Tips." + name) for name in names]
    effects = translations(data, "Effect")
    names_local = [old[i][key] for i, key in enumerate(names)]
    if lang == 1:
        short = {"デジタル崩壊": "数字破损与压缩", "質感トゥーン": "网点卡通", "レンズスライド": "镜头运动转场"}
        names_local = [short.get(k, v) for k, v in zip(members, names_local)]
    ui = {title: titles[lang], KIND[0]: KIND[lang], **dict(zip(members, names_local))}
    tips = {"effect.name": TIP[lang], KIND[0]: TIP[lang]}
    for i, key, old_key, kind in labels:
        if old_key == members[i]:
            continue
        ui[key] = old[i].get(old_key, old_key)
        tips[key] = help_text[i].get(old_key) or ui[key]
    for line in common:
        kind, _, text = DECL.match(line).groups()
        if kind == "hide":
            continue
        fields = [re.split("[,=]", text)[0]]
        if kind == "select":
            fields += [x.split("=")[0] for x in text.split(",")[1:]]
        for key in fields:
            ui[key] = old[0][key]
            tips[key] = help_text[0].get(key) or ui[key]
    for i, key in options:
        ui.setdefault(key, old[i].get(key, key))
    effects[title] = titles[lang]
    return put(put(put(data, title, ui), "Tips." + title, tips), "Effect", effects)


# The original section owns saved projects and shaders. The visible command lives
# in its destination pack so that every menu in that pack has the same label.
MOVED = {
    "Motion.anm2": "残像遅延",
    "Lens.anm2": "ボーンIK",
    "Stylize.anm2": "前フレーム差",
}


def move_layer_entry(path, source, original, locales):
    name = MOVED[path.name.removeprefix("@Aul2Box_")]
    old, new = name + "@Aul2Box_LayerBus", name + path.stem
    block = original[name]
    if "--hidemenu" not in block.splitlines():
        raise ValueError(f"Duplicate visible layer effect {name}")
    label = re.search(r"(?m)^--label:.*", source)[0]
    body = re.sub(r"(?m)^--label:.*", lambda _: label, SHADER.sub("", block))
    body = body.replace("--hidemenu\n", "", 1)
    for shader in SHADER.findall(block):
        body = body.replace('"' + shader + '"', '"' + shader + '@' + old + '"')
    source = re.sub(r"(?ms)^@" + re.escape(name) + r"\n.*?(?=^@|\Z)", "", source)
    for i, data in enumerate(locales):
        for prefix in ("", "Tips."):
            section = translations(data, prefix + old)
            renamed = {new if k == old else k: v for k, v in section.items()}
            data = put(data, prefix + new, renamed)
        effects = translations(data, "Effect")
        effects[new] = effects[old]
        locales[i] = put(data, "Effect", effects)
    return source.rstrip() + "\n\n@" + name + "\n" + body.strip() + "\n"


def generate():
    paths = [ROOT / "Language" / (lang + ".Aul2Box_Pack.aul2") for lang in LANGS]
    locales = [p.read_text(encoding="utf-8") for p in paths]
    layer_entries = fields((PACK / "@Aul2Box_LayerBus.anm2").read_text(encoding="utf-8"))
    for filename in dict.fromkeys([*FAMILIES, *MOVED]):
        groups = FAMILIES.get(filename, ())
        path = PACK / ("@Aul2Box_" + filename)
        source = path.read_text(encoding="utf-8")
        original = fields(source)
        for titles, names, default in groups:
            members = names.split()
            generated, labels, options, common = panel(path.stem, titles[0], members, default, original)
            for name in members:
                if "--hidemenu" not in original[name].splitlines():
                    source = source.replace("@" + name + "\n", "@" + name + "\n--hidemenu\n", 1)
            section = "@" + titles[0] + "\n" + generated
            match = re.search(r"(?ms)^@" + re.escape(titles[0]) + r"\n.*?(?=^@|\Z)", source)
            if match:
                source = source[:match.start()] + section + source[match.end():]
            else:
                source = source.rstrip() + "\n\n" + section
            for lang, data in enumerate(locales):
                locales[lang] = localize(data, lang, path.stem, titles, members, labels, options, common)
        if filename in MOVED:
            source = move_layer_entry(path, source, layer_entries, locales)
        yield path, source.rstrip() + "\n"
    for path, data in zip(paths, locales):
        yield path, data.rstrip() + "\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--write", action="store_true", help="Regenerate menu and language sections")
    args = parser.parse_args()
    pending = [(p, s) for p, s in generate() if p.read_text(encoding="utf8") != s]
    if pending and not args.write:
        raise SystemExit("Stale script panels, run Tools/group_families.py --write\n" +
                         "\n".join(str(p) for p, _ in pending))
    for p, content in pending:
        p.write_bytes(content.encode("utf-8"))
    print(f"8 families and {len(MOVED)} relocated effects, {len(pending)} files updated")


if __name__ == "__main__":
    main()

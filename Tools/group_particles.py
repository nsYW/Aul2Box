"""Build the stack inside Particle Body from its saved-project modifier sections."""
from pathlib import Path
import re

from verify_all import _parse_header_bindings
from group_families import DECL, fields, put, split_source, translations

ROOT = Path(__file__).resolve().parents[1]
PACK = ROOT / "Script/[Aul2Box_Pack]/@Aul2Box_Particle.anm2"
STEM = "@Aul2Box_Particle"
BODY = "粒子本体"
OUT = "粒子出力"
MODS = {
    "集結と引力": "at", "風と乱流": "wf", "衝突バウンド": "co", "発生パス": "ep",
    "寿命と表裏": "ls", "回転と向": "ro", "変色と音": "ca", "軌跡と線": "tl",
    "粒子分裂": "ps", "粒子素材": "pm", "粒子衛星": "sat", "粒子時間場": "pt",
}
TEXT = {
    "待機合成": ("粒子の修飾", "粒子修饰", "Modifiers", "입자 효과"),
    "通常放出": ("通常放出", "常规发射", "Standard emission", "일반 방출"),
    "本体で合成": ("本体で合成（自動出力）", "本体组合（自动输出）", "Combine here (auto output)", "내부 조합 (자동 출력)"),
    "旧式外部連携": ("旧プロジェクト用の外部連携", "外接修饰器（旧工程）", "External chain (legacy)", "외부 연결 (기존 프로젝트)"),
    "修飾の組合せ": ("修飾の組合せ", "修饰器组合", "Combine modifiers", "효과 조합"),
    "画像幅px": ("画像幅 (px)", "贴图宽度 (像素)", "Sprite width (px)", "텍스처 너비 (px)"),
}
HELP = (
    "本体で合成を選び、修飾を複数選択します。粒子出力を追加する必要はありません。外部連携は既存の修飾と粒子出力を使います。",
    "选本体组合后，勾选需要的修饰器即可叠加，默认开启汇聚与引力。旧工程的外接模式需在修饰器后保留粒子输出。",
    "Choose Combine here and enable any modifiers. Attraction starts enabled. Only legacy chains need a separate Particle Output.",
    "내부 조합에서 원하는 효과를 선택하세요. 기본으로 인력이 적용됩니다. 기존 외부 연결에서만 별도의 파티클 출력이 필요합니다.",
)
# AviUtl2 declares every control as a local, including hidden ones. Keep
# the target controls and the most-used controls per modifier.
# The original saved-project sections keep the full, unabridged controls.
EXPOSE = set("""at_str at_x at_y at_z at_rad at_funnel at_tour at_wpn at_wps at_kill at_stop
wf_gy wf_wx wf_wy wf_wz wf_curl
co_fy co_rest
ep_shape ep_rad ep_from_alpha
ls_sc1 ls_curve ls_two ls_bcol
ro_mode ro_sx ro_sy ro_sz
ca_mode ca_c0 ca_c1 ca_cols ca_aud ca_band
tl_tr tl_tn tl_lk tl_ld tl_mesh
ps_mode ps_cnt ps_orad
pm_type pm_text pm_dir pm_cols pm_rows pm_solid pm_vid
sat_mode sat_cnt sat_spd
pt_target pt_mode pt_scale pt_freq pt_dur
po_sub po_extra po_anim po_stack po_blend po_pad po_tgt""".split())
WRAP = "-- BEGIN particle parameter frame"
CLOSE = "-- END particle parameter frame"
# Duplicate item names collide when a project is saved. Qualify only these labels.
DUP = {"pm_cols", "pm_rows", "po_pad"}
START = "--group@grp_stack:修飾の組合せ,true"
MARK = "    -- BEGIN generated modifier stack (Tools/group_particles.py)"
END = "    -- END generated modifier stack"


def controls(body):
    return re.findall(r"^--(?!hide@|group@|trackgroup@)\w+@(\w+):", body, re.M)


def settings_label(name):
    # Script2 resolves visibility by item name. A group with the same name
    # as its switch can hide that switch and leave an empty section behind.
    return name + "設定" if name in MODS else name


def panel(sections):
    body = sections[BODY]
    if WRAP in body:
        body = body[:body.index(WRAP)] + body[body.index("local _abok, _ablib"):body.index(CLOSE)] + "\n"
    # Replace only generated ranges. A new modifier must also be listed in MODS.
    if START in body:
        body = body[:body.index(START)] + body[body.index("--group@grp_easing:"):]
    if MARK in body:
        body = body[:body.index("if p_defer == 2 then\n" + MARK)] + body[body.index(END) + len(END) + 1:].removeprefix("else")
    base = controls(body)
    header = [START, "--hide@grp_stack:p_defer~=2"]
    for key, short in MODS.items():
        header += [f"--check@join_{short}:{key},{int(short == 'at')}", f"--hide@join_{short}:p_defer~=2"]
    chunks = [MARK]
    labels = []
    for name, short in [*MODS.items(), (OUT, "po")]:
        rows, code = split_source(sections[name], name + STEM)
        # Bind omitted controls to their declared defaults so previous effects
        # or unrelated globals cannot supply their values.
        defaults = _parse_header_bindings(sections[name], 0)[0].splitlines()
        bindings = []
        for line in defaults:
            key = line.partition(" = ")[0]
            bindings.append("local " + (f"{key} = frame_params.{key}" if key in EXPOSE else line))
        code = "\n".join([*bindings, code])
        # A group is a flat range in Script2. Flatten the old sub-headings
        # and keep every per-item condition, including the mode-specific ones.
        conditions = ["p_defer~=2"]
        if name != OUT:
            conditions.append(f"join_{short}==0")
        group = f"grp_join_{short}"
        header.append(f"--group@{group}:{settings_label(name)},{'false' if name == OUT else 'true'}")
        header.extend(f"--hide@{group}:{c}" for c in conditions)
        for row in rows:
            kind, key, text = DECL.match(row).groups()
            if kind == "group" or (kind == "hide" and key.startswith("grp_")):
                continue
            if kind == "hide":
                if key in EXPOSE and re.match(r"\w+", text)[0] in EXPOSE:
                    header.append(row)
                continue
            if not set(key.split(",")) <= EXPOSE:
                continue
            label = re.split("[,=]", text)[0]
            new = name + " " + label if key in DUP else label
            labels.append((name, new, label))
            if kind == "select":
                for option in text.split(",")[1:]:
                    option = option.split("=")[0]
                    labels.append((name, option, option))
            row = row.replace(":" + label, ":" + new, 1)
            if key == "at_x":
                row = row.replace(",2000,0,1", ",2000,200,1")
            if key == "at_funnel":
                row = row.replace(",100,0,0.5", ",100,80,0.1")
            # Script2 accepts decimal precision, not arbitrary step sizes.
            if kind == "track":
                spec, step = row.rsplit(",", 1)
                if step in {"0.02", "0.05"}:
                    row = spec + ",0.01"
                elif step in {"2", "5", "8"}:
                    row = spec + ",1"
            header.append(row)
            if kind != "trackgroup":
                header.extend(f"--hide@{key}:{c}" for c in conditions)
        # An old section may return early. It must not skip the other
        # modifiers or final output. Isolate its Lua locals and return scope.
        if name != OUT:
            chunks.extend([f"    if frame_params.join_{short} == 1 or frame_params.join_{short} == true then",
                           "        (function()", code, "        end)()", "    end"])
        else:
            chunks.extend(["    return (function()", code, "    end)()"])
    chunks.append(END)
    header.append("--group@grp_easing:")
    body = body.replace("--group@grp_easing:", "\n".join(header), 1)
    original = "if defer_on then\n    return\nend"
    assert body.count(original) == 1
    body = body.replace(original, "if p_defer == 2 then\n" + "\n".join(chunks) + "\nelseif defer_on then\n    return\nend")
    # A separate frame keeps the existing emitter's temporaries out of the
    # Script2 control scope. Never exceed LuaJIT's 200-local limit in either.
    names = controls(body)
    # One local remains for the wrapper. test_particle_animation compiles
    # the complete panel with host-local bindings and verifies idempotence.
    assert len(names) <= 199 and len(names) == len(set(names)) and EXPOSE <= set(names)
    arguments = [f"    {k} = {k}," for k in names]
    wrapper = [WRAP, "return (function(frame_params)", *[f"local {k} = frame_params.{k}" for k in base]]
    body = body.replace("local _abok, _ablib", "\n".join(wrapper) + "\nlocal _abok, _ablib", 1)
    body = body.rstrip() + "\n" + "\n".join([CLOSE, "end)({", *arguments, "})", "", ""])
    return body, labels


def localize(text, lang, labels):
    key = BODY + STEM
    ui, tips = translations(text, key), translations(text, "Tips." + key)
    for k, values in TEXT.items():
        ui[k] = tips[k] = values[lang]
    tips["待機合成"] = HELP[lang]
    for name in [*MODS, OUT]:
        old = translations(text, name + STEM)
        hints = translations(text, "Tips." + name + STEM)
        ui[name] = old[name + STEM]
        tips[name] = hints.get("effect.name", ui[name])
        if name in MODS:
            title = settings_label(name)
            ui[title] = ui[name] + ("設定", "设置", " settings", " 설정")[lang]
            tips[title] = tips[name]
        for section, new, label in labels:
            if section != name:
                continue
            prefix = ui[name] + " " if new != label else ""
            ui.setdefault(new, prefix + old.get(label, label))
            tips.setdefault(new, hints.get(label, ui[new]))
    if lang == 1:
        ui.update({"発生形状": "发射范围与形状", "発生半径": "形状半径",
                   "音声連動": "启用音频联动", "反応帯域": "变色响应频段"})
    elif lang == 2:
        ui["発生形状"] = "Emitter settings"
    return put(put(text, key, ui), "Tips." + key, tips)


def main():
    source = PACK.read_text(encoding="utf8")
    sections = fields(source)
    merged, labels = panel(sections)
    output = source.replace(sections[BODY], merged, 1)
    if output != source:
        PACK.write_bytes(output.encode("utf8"))
    for i, locale in enumerate(("Default", "简体中文", "English", "한국어")):
        path = ROOT / f"Language/{locale}.Aul2Box_Pack.aul2"
        old = path.read_text(encoding="utf8")
        new = localize(old, i, labels)
        if old != new:
            path.write_bytes(new.encode("utf8"))


if __name__ == "__main__":
    main()

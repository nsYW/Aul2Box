"""Build the stack inside Wanxiang Particles from its saved-project modifier sections."""
from pathlib import Path
import re

from verify_all import _parse_header_bindings
from group_families import DECL, fields, put, split_source, translations

ROOT = Path(__file__).resolve().parents[1]
PACK = ROOT / "Script/[Aul2Box_Pack]/@Aul2Box_Particle.anm2"
ENGINE = ROOT / "Script/aul2_lib/particle_engine.lua"
STEM = "@Aul2Box_Particle"
BODY = "粒子本体"
OUT = "粒子出力"
MODS = {
    "集結と引力": "at", "風と乱流": "wf", "衝突バウンド": "co", "発生パス": "ep",
    "寿命と表裏": "ls", "回転と向": "ro", "変色と音": "ca", "軌跡と線": "tl",
    "粒子分裂": "ps", "粒子素材": "pm", "粒子衛星": "sat", "粒子時間場": "pt",
}
TEXT = {
    "待機合成": ("旧プロジェクトの出力", "旧工程输出", "Legacy output", "이전 프로젝트 출력"),
    "通常放出": ("自動", "自动", "Automatic", "자동"),
    "本体で合成": ("旧式の本体合成", "旧版本体组合", "Legacy internal stack", "기존 내부 조합"),
    "旧式外部連携": ("旧プロジェクト用の外部連携", "外接修饰器（旧工程）", "External chain (legacy)", "외부 연결 (기존 프로젝트)"),
    "修飾の組合せ": ("修飾の組合せ", "修饰器组合", "Combine modifiers", "효과 조합"),
    "画像幅px": ("画像幅 (px)", "贴图宽度 (像素)", "Sprite width (px)", "텍스처 너비 (px)"),
    "影響場": ("空間影響場", "效应场模式", "Field Mode", "공간 영향장 모드"),
    "オフ": ("オフ", "关闭", "Off", "끄기"),
    "影響場バス": ("影響場バス連携", "连接空间效应场", "Effect Field Bus", "영향장 버스 연결"),
    "中心球状場": ("中心球状場", "内置中心球场", "Center Sphere Field", "중심 구형장"),
    "影響場槽": ("影響場スロット", "效应场槽位", "Field Slot", "영향장 슬롯"),
    "影響場強度": ("影響場強度", "效应场强度", "Field Strength", "영향장 강도"),
    "影響場半径": ("影響場半径", "效应场半径", "Field Radius", "영향장 반경"),
}
HELP = (
    "放出・線と面・子アニメを同じ本体で設定。式や素材分解などは同時に最大3000粒。旧式外部連携のみ粒子出力が必要です。",
    "在同一个万象粒子里设置发射、连线、三角面和子动画。逐粒表达式、素材拆分等复杂组合同时最多处理 3000 粒。仅旧版外接链需要粒子输出。",
    "Combine emission, links, facets and child animation here. Expressions and advanced sprite stacks handle up to 3,000 live particles. Only legacy external chains need Particle Output.",
    "방출, 선, 면, 자식 애니메이션을 한 곳에서 설정합니다. 수식과 소재 분해 등은 동시 최대 3,000개입니다. 기존 외부 연결만 별도 출력이 필요합니다.",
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
tl_tr tl_tn
ps_mode ps_cnt ps_orad
pm_type pm_text pm_dir pm_cols pm_rows pm_solid pm_vid
sat_mode sat_cnt sat_spd
pt_target pt_mode pt_scale pt_freq pt_dur
po_sub po_samp po_sfreq po_extra po_anim po_stack po_pad""".split())
WRAP = "-- BEGIN particle parameter frame"
CLOSE = "-- END particle parameter frame"
# Duplicate item names collide when a project is saved. Qualify only these labels.
DUP = {"pm_cols", "pm_rows", "po_pad"}
START = "--group@grp_stack:修飾の組合せ,true"
MARK = "    -- BEGIN generated modifier stack (Tools/group_particles.py)"
END = "    -- END generated modifier stack"
DELEGATE = (
    "if p_defer == 2 then\n"
    "    if PE then return PE.run_deferred_stack(obj, B, frame_params) end\n"
    "    return\n"
    "elseif defer_on then\n"
    "    return\n"
    "end"
)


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
        # Preserve the effect field between the generated stack and easing controls.
        body = body[:body.index(START)] + body[body.index("--group@grp_p_ef:"):]
    if MARK in body:
        body = body[:body.index("if p_defer == 2 then\n" + MARK)] + body[body.index(END) + len(END) + 1:].removeprefix("else")
    base = controls(body)
    header = [START, "--hide@grp_stack:p_defer==1"]
    for key, short in MODS.items():
        header += [f"--check@join_{short}:{key},0", f"--hide@join_{short}:p_defer==1"]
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
        conditions = ["p_defer==1"]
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
                if key in {"po_tgt", "po_blend", "tl_lk", "tl_mesh", "tl_ld"}:
                    header.append(f"--hide@{key}:p_defer==0")
        # An old section may return early. It must not skip the other
        # modifiers or final output. Isolate its Lua locals and return scope.
        if name != OUT:
            chunks.extend([f"    if frame_params.join_{short} == 1 or frame_params.join_{short} == true then",
                           "        (function()", code, "        end)()", "    end"])
        else:
            chunks.extend(["    return (function()", code, "    end)()"])
    chunks.append(END)
    header.append("--group@grp_p_ef:")
    body = body.replace("--group@grp_p_ef:", "\n".join(header), 1)
    delegated = DELEGATE in body
    if delegated:
        # Verify the shared engine forwards every modifier switch and exposed control.
        engine_src = ENGINE.read_text(encoding="utf-8-sig")
        stack_src = engine_src.split("function M.run_deferred_stack(", 1)[1]
        for short in MODS.values():
            assert f"fp.join_{short}" in stack_src, f"Missing join_{short} in particle_engine.run_deferred_stack"
        for key in EXPOSE:
            assert f"fp.{key}" in stack_src, f"Missing exposed control {key} in particle_engine.run_deferred_stack"
        assert "M.run_output(" in stack_src
    else:
        original = "if defer_on then\n    return\nend"
        assert body.count(original) == 1
        body = body.replace(original, "if p_defer == 2 then\n" + "\n".join(chunks) + "\nelseif defer_on then\n    return\nend")
    # A separate frame keeps the existing emitter's temporaries out of the
    # Script2 control scope. Never exceed LuaJIT's 200-local limit in either.
    names = controls(body)
    # The outer scope returns the parameter-frame closure directly, with no
    # additional local. All 200 host locals are in use including p_ef_cfg.
    assert len(names) <= 200 and len(names) == len(set(names)) and EXPOSE <= set(names)
    arguments = [f"    {k} = {k}," for k in names]
    # Don't duplicate readonly controls as locals in the emitter's frame.
    # Some field parameters are only used once, in the native request.
    emitter_src = body.split(DELEGATE if delegated else MARK, 1)[0]
    emitter = emitter_src.split("local _abok, _ablib", 1)[1]
    used = set(re.findall(r"(?<![.\w])\w+", emitter))
    wrapper = [WRAP, "return (function(frame_params)", *[f"local {k} = frame_params.{k}" for k in base if k in used]]
    body = body.replace("local _abok, _ablib", "\n".join(wrapper) + "\nlocal _abok, _ablib", 1)
    body = body.rstrip() + "\n" + "\n".join([CLOSE, "end)({", *arguments, "})", "", ""])
    return body, labels


def localize(text, lang, labels):
    key = BODY + STEM
    ui, tips = translations(text, key), translations(text, "Tips." + key)
    for k, values in TEXT.items():
        ui[k] = tips[k] = values[lang]
    for name in ("待機合成", "修飾の組合せ", "粒子出力"):
        tips[name] = HELP[lang]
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

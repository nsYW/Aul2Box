"""Reproduce the physical line and clone audit for Script2 and its Lua dependencies."""
import argparse
from collections import Counter, defaultdict
from dataclasses import dataclass
from itertools import combinations
from pathlib import Path
import re

from verify_all import SCRIPT2_EXTS, SHADER_BLOCK_RE

ROOT = Path(__file__).resolve().parents[1]
DOC = ROOT / "Docs/zh-CN/SCRIPT_COMPACTNESS.md"
UI = re.compile(r"^--(?:track\d*|check\d*|select|color(?:list)?|value|string|file|font|figure|text|folder|param|dialog|group|trackgroup|hide|speed|twopoint)(?:@|:|$)")
IMPORT = re.compile(r"""(?:\brequire\s*\(\s*|\bpcall\s*\(\s*require\s*,\s*)['"]aul2box['"]""")
LOADER = "local _abgpu = package and package.loaded and package.loaded.aul2box"
N = 12


@dataclass
class Section:
    file: str
    name: str
    role: str
    first: int
    lines: list[str]
    kinds: list[str]

    def ref(self, start=0):
        return f"`{self.file}:{self.first + start}` {self.name}"


def scan():
    scripts = ROOT / "Script"
    for path in sorted(scripts.rglob("*"), key=lambda p: p.as_posix()):
        if path.suffix not in SCRIPT2_EXTS | {".lua"}:
            continue
        rel = path.relative_to(scripts).as_posix()
        lines = path.read_text("utf-8-sig").splitlines()
        starts = [i for i, line in enumerate(lines) if re.match(r"^@(?!@)", line)] if path.suffix != ".lua" else []
        if not starts or starts[0] != 0:
            starts.insert(0, 0)
        for a, b in zip(starts, starts[1:] + [len(lines)]):
            block = lines[a:b]
            name = block[0][1:] if block[0].startswith("@") else path.stem
            if path.suffix == ".lua":
                role = "Lua 共享模块"
            elif rel == "@Aul2Box_Shader.anm2":
                role = "公共着色器"
            elif "--hidemenu" not in block:
                role = "菜单入口"
            elif rel.startswith("[ExEdit_Plus]/"):
                role = "ExEdit 旧入口"
            elif rel.startswith("[Aul2Box_Pack]/"):
                role = "包内隐藏段"
            else:
                role = "引擎隐藏段"
            kinds = []
            shader = None
            for row in block:
                line = row.strip()
                if shader:
                    if line == shader:
                        shader = None
                        kinds.append("meta")
                    else:
                        kinds.append("meta" if not line or line.startswith("//") else "HLSL")
                elif match := re.match(r"^--\[(=*)\[(?:pixel|compute)shader@", line):
                    shader = "]" + match[1] + "]"
                    kinds.append("meta")
                elif UI.match(row):
                    kinds.append("UI")
                elif not line or line.startswith(("@", "--")):
                    kinds.append("meta")
                else:
                    kinds.append("Lua")
            if shader:
                raise ValueError(f"Unclosed shader in {rel} at {a+1}")
            yield Section(rel, name, role, a + 1, block, kinds)


def clones(sections, lang):
    """Index exact 12-line windows and extend matching pairs to their maximal spans."""
    locations = defaultdict(list)
    duplicate = set()
    for sid, sec in enumerate(sections):
        # Do not count comments or blank lines towards the 12-line minimum.
        run = 0
        for i, kind in enumerate(sec.kinds):
            run = run + 1 if kind == lang else 0
            if run < N:
                continue
            start = i + 1 - N
            sig = tuple(sec.lines[start:i+1])
            if sig in locations:
                duplicate.update((sid, j) for j in range(start, i+1))
            locations[sig].append((sid, start))
    pairs = []
    for hits in locations.values():
        for (s, i), (t, j) in combinations(hits, 2):
            a, b = sections[s], sections[t]
            if i and j and a.kinds[i-1] == b.kinds[j-1] == lang and a.lines[i-1] == b.lines[j-1]:
                continue
            length = N
            while i+length < len(a.lines) and j+length < len(b.lines):
                if a.kinds[i+length] != lang or b.kinds[j+length] != lang or a.lines[i+length] != b.lines[j+length]:
                    break
                length += 1
            if s != t or i + length <= j:
                pairs.append((length, s, i, t, j))
    return duplicate, sorted(pairs, reverse=True)


def shader_bodies(sections):
    shaders = defaultdict(list)
    for sec in sections:
        body = "\n".join(sec.lines)
        for m in SHADER_BLOCK_RE.finditer(body):
            shaders[m[4]].append((m[3], sec.ref(body.count("\n", 0, m.start()))))
    return shaders


def probe_lazy():
    """Inject a failed initializer and retry it in an isolated VM, never in an editor."""
    from verify_all import LuaJITVM, find_luajit_dll
    core = (ROOT / "Script/aul2box.lua").read_text("utf8")
    vm = LuaJITVM(find_luajit_dll(None))
    try:
        ok, msg = vm.run("local B=assert(loadstring([====[" + core + "]====]))()\n" + """
local calls = 0
package.loaded["aul2_lib.particle_rt"] = function()
    calls = calls+1
    error("test initializer failed")
end
local function lookup() return B.text_beat end
local first = pcall(lookup)
package.loaded["aul2_lib.particle_rt"] = function(b)
    calls = calls+1
    b.text_beat = function() end
end
local retry, value = pcall(lookup)
return string.format("first=%s retry=%s result=%s calls=%d", tostring(first), tostring(retry), type(value), calls)
""", "lazy_retry")
        if not ok:
            raise RuntimeError(msg)
        return msg
    finally:
        vm.close()


def report():
    sections = list(scan())
    roles = defaultdict(Counter)
    counts = Counter()
    total = Counter()
    lua = []
    copies = defaultdict(list)
    for sec in sections:
        counts[sec.role] += 1
        roles[sec.role].update(sec.kinds)
        total.update(sec.kinds)
        code = []
        for i, (line, kind) in enumerate(zip(sec.lines, sec.kinds)):
            if kind == "Lua":
                lua.append((sec, i, line))
                code.append(line)
        if len(code) >= N:
            copies[tuple(code)].append(sec)
    clones_by_kind = {kind: clones(sections, kind) for kind in ("Lua", "UI", "HLSL")}
    # Count menu lines even when a hidden counterpart sorts after the menu item.
    shared = set()
    menu = "菜单入口"
    for n,u,i,v,j in clones_by_kind["Lua"][1]:
        for a, b, pos in ((u, v, i), (v, u, j)):
            if sections[a].role == menu and sections[b].role in ("包内隐藏段", "ExEdit 旧入口", "引擎隐藏段"):
                shared.update((a, pos + idx) for idx in range(n))
    identical = sorted(((len(body), hits) for body, hits in copies.items() if len(hits)>1),
                       key=lambda x: -x[0])
    lines = []
    add = lines.append
    add("# Script2 脚本紧致度审查\n")
    add(f"菜单入口中有 {len(shared):,} 行 Lua 在隐藏段也能逐字找到，"
        f"占菜单 Lua 的 {len(shared)/roles[menu]['Lua']:.1%}。"
        "优先共享重复算法，保留旧入口的名称、参数编号和默认值。"
        "同一组参数声明可以从一份规格生成后放回各入口。\n")
    add("## 范围与工作量\n")
    add(f"扫描 `Script/` 中 {len(set(s.file for s in sections))} 个源码文件，"
        f"包括 {len(sections)-counts['Lua 共享模块']} 个 Script2 分节和 {counts['Lua 共享模块']} 个 Lua 文件。"
        "文件位置从 `Script/` 开始，行号从 1 开始。此表不计原生二进制、语言包和测试。\n")
    add("|用途|分节或模块|参数与可见性|Lua 算法与调用|HLSL|元数据、空行与注释|")
    add("|---|---:|---:|---:|---:|---:|")
    for role in ["菜单入口","包内隐藏段","ExEdit 旧入口","引擎隐藏段","公共着色器","Lua 共享模块","合计"]:
        c = total if role == "合计" else roles[role]
        n = len(sections) if role == "合计" else counts[role]
        add(f"|{role}|{n}|{c['UI']:,}|{c['Lua']:,}|{c['HLSL']:,}|{c['meta']:,}|")
    hide = sum(line.startswith("--hide@") for s in sections for line in s.lines)
    add(f"\n{sum(total.values()):,} 行中，`--hide@` 占 UI 的 {hide:,} 行（{hide/total['UI']:.1%}）。"
        "隐藏段依据 `--hidemenu` 和目录归类，包含旧工程兼容入口和被其他效果引用的实现。"
        "隐藏状态不能证明代码可以删除。Lua 包含函数定义、常量表、参数转换、算法及宿主调用，行数不能代表帧耗时。\n")
    add("## 精确重复\n")
    add(f"按路径、分节和行号建立连续 {N} 行窗口，保留缩进和行内注释，仅统一换行。"
        "空行、整行注释和类型边界会中断窗口。只统计已有相同窗口的后续出现，重叠行合并。"
        "文首的菜单行另按两边入口角色统计，不区分出现先后。"
        "下列是重复覆盖量，不能直接换算成可删除行数。\n")
    add("|类型|重复覆盖行|类型内占比|最长连续片段|第一处|第二处|")
    add("|---|---:|---:|---:|---|---|")
    for kind,(dup,pairs) in clones_by_kind.items():
        if pairs:
            n,u,i,v,j = pairs[0]
            add(f"|{kind}|{len(dup):,}|{len(dup)/total[kind]:.1%}|{n}|{sections[u].ref(i)}|{sections[v].ref(j)}|")
    dupe_lines = sum(n*(len(hits)-1) for n,hits in identical)
    add(f"\n以完整分节的有效 Lua 行序列再比一次，{len(identical)} 组完全相同，"
        f"后续副本共 {dupe_lines:,} 行。此口径忽略 UI、元数据、空行和着色器，与上表重叠。\n")
    add("|有效 Lua 行|各入口位置|")
    add("|---:|---|")
    for n,hits in identical:
        add(f"|{n:,}|" + "、".join(s.ref() for s in hits) + "|")
    shaders = shader_bodies(sections)
    copies = [(body,hits) for body,hits in shaders.items() if len(hits)>1]
    add(f"\n按完整着色器正文逐字比对，{sum(map(len,shaders.values()))} 处声明有 {len(shaders)} 份不同正文。"
        "以下总行数包含正文内的注释和空行。GfxCore 编译目录已按名称检查冲突，主要风险是多处维护时改漏。\n")
    add("|着色器|每份正文行数|位置|")
    add("|---|---:|---|")
    for body,hits in copies:
        names = "、".join(sorted(set(n for n,r in hits)))
        add(f"|`{names}`|{len(body.splitlines())}|" + "、".join(r for n,r in hits) + "|")
    add("\n## 入口与分库风险\n")
    imports = [(s,i) for s,i,line in lua if IMPORT.search(line)]
    helpers = Counter(m[1] for s,i,l in lua if (m := re.match(r"\s*local function (\w+)\(",l)))
    loaders = sum(line.strip()==LOADER for s,i,line in lua)
    paths = sum(bool(re.match(r"^\s*package\.path\s*=",l)) for s,i,l in lua)
    add(f"- {len(set((s.file,s.first) for s,i in imports))} 个分节或模块共 {len(imports)} 行直接加载 `aul2box`，"
        f"其中包含保护调用。另有 {loaders} 行相同的 `_abgpu` 包缓存查询，"
        f"以及 {paths} 行以 `package.path` 赋值开头的代码，含路径恢复。"
        "这些是静态出现次数，不能推断每帧加载次数。")
    add("- 局部函数声明数量为 " + "、".join(f"`{k}` {helpers[k]}" for k in (
        "safe_require","safe_clamp","safe_num","safe_int","hex_rgb01","quat_rot")) +
        "。同名函数的越界、非有限数和缺省值策略需要单独核对。")
    def where(suffix, text):
        return next((s.ref(i) for s,i,l in lua if s.file.endswith(suffix) and text in l), "待复核")
    add(f"- 已调整 {where('Spline.obj2','local _abok, _ablib')} 等 9 个独立入口，先尝试加载，必要时临时补上脚本目录和上级目录，"
        "恢复搜索路径后再使用缓动，移除永久追加路径和重复加载。")
    add(f"- 检查 {where('aul2box.lua','local function _load_submod(')} 的初始化顺序。"
        "初次审查时，在调用初始化函数前就设置了加载完成标志。"
        "隔离 LuaJIT 中让 `particle_rt` 首次初始化抛错，第二次换成成功实现，"
        "读取 `B.text_beat` 得到 `first=false retry=true result=nil calls=1`。"
        "已修复。失败时恢复入口及加载状态，复测得到 first=false retry=true result=function calls=2。")
    add(f"- 文字动画 {where('particle_rt.lua','function B.text_anim(')}、网格绘制 {where('particle_rt.lua','function B.draw_mesh_pbr(')}"
        f" 和环形频谱 {where('particle_rt.lua','function B.ring_spectrum(')} 都在同一粒子模块。"
        "首次调用其中一项就会加载整个模块。先按文本动画、网格、音频测冷启动，再决定分库边界。")
    add(f"- {where('aul2box.lua','local function quat_rot(')} 与 {where('particle_rt.lua','local function quat_rot(')}"
        " 保留相同的短四元数旋转实现。可复用 `B.quat_rotate`，先核对参数顺序、坐标系和是否归一化。\n")
    add("## 建议的精简顺序\n")
    add("|顺序|精简点|回归要求|")
    add("|---|---|---|")
    add("|1|保留已修复的重试逻辑，进一步统一新旧入口的加载函数。|模拟缺模块、加载抛错和下次成功，核对路径与已有定制函数。|")
    add("|2|将完整 Lua 相同的入口改为共享实现，保留各自的参数表。先做像素展开和取色。|同一素材和种子，比对可见入口与旧工程的画面、Alpha 及引用层。|")
    targets = [
        ("Particle.anm2","粒子本体","粒子出力","粒子积分及分裂","同种子顺播、跳帧、停止、粒子修饰器与碰撞。"),
        ("Spectrum.obj2","棒スペクトル","音声ビジュアライザー","频谱条和灯格批量绘制","核对镜像、峰值、灯格和临时缓冲恢复。"),
        ("Mask.anm2","マスクと切り抜き","解析ワイプ","遮罩擦除顺序","校验首尾帧、随机种子与反向次序。"),
        ("Spline.obj2","滑らか曲線","パスと曲線","NURBS 与弧长查找表","校验闭环接缝、重复控制点和速度。"),
    ]
    for ix,(suffix,name1,name2,note,test) in enumerate(targets,3):
        pair = next(((n,u,i,v,j) for n,u,i,v,j in clones_by_kind["Lua"][1]
                     if sections[u].file.endswith(suffix) and sections[u].name == name1
                     and sections[v].name == name2 and sections[u].file == sections[v].file),None)
        if pair:
            n,u,i,v,j = pair
            add(f"|{ix}|{note}有 {n} 行连续重复。{sections[u].ref(i)} 与 {sections[v].ref(j)}。|{test}|")
    add("|7|同名同正文着色器从单一源码生成，保留 Script2 入口作用域。|同时测试 GfxCore 静态库和宿主直接编译。|")
    add("|8|给重复 UI 建一份参数定义，生成时展开分组、可见性和四语文案。|比较参数名、顺序、默认值、枚举 ID 及每种模式的显示条件。|\n")
    add("## 复查\n")
    add("在工程根目录执行 `python -B Tools/audit_compactness.py` 可查看当前统计，"
        "`--check` 检查文档是否过期，`--write` 更新本报告。"
        "`--probe-lazy` 使用 `LUAJIT_DLL` 指定的运行库，在新建的独立虚拟机内复现初始化失败，"
        "修复后的期望结果为 `first=false retry=true result=function calls=2`。")
    return "\n".join(lines) + "\n"


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    action = parser.add_mutually_exclusive_group()
    for flag in ("--check", "--write", "--probe-lazy"):
        action.add_argument(flag, action="store_true")
    args = parser.parse_args()
    if args.probe_lazy:
        result = probe_lazy()
        print(result)
        if "first=false retry=true result=function calls=2" not in result:
            raise SystemExit("lazy loader failed to retry")
    elif args.write:
        DOC.write_bytes(report().encode("utf-8"))
    elif args.check:
        if not DOC.exists() or report() != DOC.read_text("utf8"):
            raise SystemExit("Refresh Docs/zh-CN/SCRIPT_COMPACTNESS.md with --write")
    else:
        print(report(), end="")

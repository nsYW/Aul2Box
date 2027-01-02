"""Read-only Aul2Box timeline link inspector. Does not load any project scripts."""

import argparse
from collections import defaultdict
from dataclasses import dataclass, replace
from html import escape
import json
from math import isfinite
from pathlib import Path
import re

from simplify_keyframes import LINEAR


@dataclass(frozen=True)
class Item:
    scene: int
    layer: int
    obj: int
    effect: int
    start: int
    end: int
    name: str
    frames: tuple[int, ...]

    def label(self):
        return f"L{self.layer}  {self.name.split('@')[0]}  [{self.obj}.{self.effect}]"

    def before(self, other):
        return self.layer < other.layer or (self.obj == other.obj and self.effect < other.effect)


def effects(text):
    # Values may themselves include '='. Never interpret a script or execute a track.
    sections = []
    for line in text.lstrip("\ufeff").splitlines():
        if re.fullmatch(r"\[[^\]]+]", line):
            sections.append((line[1:-1], {}))
        elif sections and "=" in line:
            k, v = line.split("=", 1)
            sections[-1][1][k] = v
    objects = {}
    for section, data in sections:
        if section.isdecimal() and "layer" in data and "frame" in data:
            frames = tuple(map(int, data["frame"].split(",")))
            objects[int(section)] = (int(data.get("scene", 0)), int(data["layer"])+1,
                                     frames)
    for section, data in sections:
        if not re.fullmatch(r"\d+\.\d+", section) or data.get("effect.disabled") == "1":
            continue
        obj, fx = map(int, section.split("."))
        if obj in objects and "effect.name" in data:
            scene, layer, frames = objects[obj]
            yield Item(scene, layer, obj, fx, frames[0], frames[-1], data["effect.name"], frames), data


def linear_values(item, value):
    if value.endswith(LINEAR):
        raw = value[:-len(LINEAR)].split(",")
    else:
        raw = [value] * len(item.frames)
    if len(raw) != len(item.frames):
        return
    try:
        values = list(map(float,raw))
    except ValueError:
        return
    if all(isfinite(n) and abs(n) <= 1e12 for n in values):
        return values


def active_spans(item, values, present):
    """Clip a request to a nonzero value range (e.g. shutter angle)."""
    start = None
    for i, (frame, value) in enumerate(zip(item.frames, values)):
        if present(value):
            if start is None:
                start = item.frames[i-1]+1 if i else frame
        elif start is not None:
            yield replace(item, start=start, end=frame-1)
            start = None
    if start is not None:
        yield replace(item, start=start)


def curves(text):
    """Only include transform samples and numeric tracks. Never export source files or code."""
    by_obj = {}
    for item, data in effects(text):
        node = by_obj.setdefault(item.obj, {"frames":item.frames,"tracks":{}})
        axes = {}
        for key, value in data.items():
            if key not in ("X","Y") and not value.endswith(LINEAR):
                continue
            samples = linear_values(item, value)
            if not samples:
                continue
            if key in ("X","Y"):
                axes[key] = samples
            if min(samples) != max(samples):
                node["tracks"][f"{item.effect} · {item.name.split('@')[0]} · {key}"] = samples
        if len(axes) == 2 and any(min(s) != max(s) for s in axes.values()):
            node["tracks"][f"{item.effect} · {item.name.split('@')[0]} · XY"] = [axes["X"],axes["Y"]]
    return {k:v for k,v in by_obj.items() if v["tracks"]}


def inspect(text):
    providers = defaultdict(list)
    requests = []
    rows = []

    def add(item, kind, key, state, start, end, sources=()):
        rows.append(dict(scene=item.scene, start=start, end=end, state=state, slot=kind,
                         source=" · ".join(s.label() for s in sources), target=item.label(), key=key))

    for item, data in effects(text):
        def number(key, default=0):
            value = data.get(key, str(default))
            if not re.fullmatch(r"-?\d{1,8}(?:\.0+)?", value):
                add(item, "动态", key, "需核对", item.start, item.end)
                return 0
            return int(value.split(".")[0])

        def emit(kind, key, default=0):
            slot = number(key, default)
            if slot:
                providers[item.scene, kind, slot].append(item)

        def take(kind, key, default=0):
            slot = number(key, default)
            if slot:
                requests.append((item, kind, slot, key, None))

        name = item.name.split("@")[0]
        providers[item.scene, "图层", item.layer].append(item)
        if item.name == "Mesh3D_HardwarePBR":
            take("视点", "View Slot")
        if "@Aul2Box_" not in item.name:
            continue
        if name == "追従目標点" and data.get("公開有効") != "0":
            emit("目标", "目標枠", 1)
        if name == "運動リンク":
            mode = data.get("運動ソース", "")
            if mode in ("パス上の点", "1"):
                take("路径", "パス入力槽", 1)
            elif mode in ("運動スロット", "接触点", "衝撃応答", "2", "3", "4"):
                take("运动", "運動入力槽", 1)
            elif mode in ("画面目標の子", "5"):
                take("目标", "親目標槽", 1)
            emit("目标", "追従目標槽")
        if name == "双極子場":
            take("目标", "正極目標槽")
            take("目标", "負極目標槽")
        if name == "集光線束":
            take("目标", "焦点目標槽")
        if name == "楕円弧":
            take("运动", "中心運動槽")
            take("轨道", "軌道入力槽")
            take("视点", "視点入力スロット")
            take("遮挡", "遮蔽入力槽")
            emit("轨道", "運動出力槽")
        if name in ("運動リンク", "楕円弧", "2D剛体"):
            emit("运动", "運動出力槽")
        if name == "奥行きリンク":
            emit("遮挡", "遮蔽出力槽")
            take("遮挡", "遮蔽入力槽")
            take("运动", "焦点運動槽")
            take("运动", "投影深度槽")
        if name in ("法線反射", "奥行きリンク"):
            take("光源", "照明入力槽")
            take("画面", "環境入力槽")
        if name == "二画面レンズ合成":
            take("画面", "画面A槽")
            take("画面", "画面B槽")
        if name == "共有バッファ":
            # The history ring is separate from the current render buffer.
            op = data.get("操作", "保存")
            if op in ("保存", "背景を保存", "0", "11"):
                emit("画面", "スロット", 1)
            elif op in ("読込", "合成", "1", "2"):
                take("画面", "スロット", 1)
        if name == "3D空間光源":
            emit("光源", "光源スロット", 1)
        if name == "3D光源":
            emit("光源", "光源番号", 1)
        if name == "空間曲線カメラ":
            emit("视点", "視点出力スロット")
            shutter = linear_values(item,data.get("共通シャッタ角","0"))
            if shutter is None:
                add(item,"快门","共通シャッタ角","需核对",item.start,item.end)
            elif max(shutter)>0:
                slot = number("視点出力スロット")
                if slot:
                    providers[item.scene,"快门",slot].extend(active_spans(item,shutter,lambda x:x>0))
        if name == "動感ブラー" and data.get("方式") in ("自動速度追従","3") and \
                data.get("軌跡の参照") in ("カメラと描画軌跡","2"):
            take("快门","露光視点槽",1)
        if name == "万象粒子の寿命":
            take("运动", "運動入力槽")
        if name == "面粒子モーフ":
            take("路径", "目標パススロット")
            layer = number("面の先頭レイヤー", 1)
            count = min(128, number("面数", 1))
            # Triangle data is no longer needed after 200% detachment.
            free = linear_values(item,data.get("剥離進行%","0"))
            for span in active_spans(item,free,lambda x:x<200) if free is not None else [item]:
                for i in range(count):
                    key = "投影面" if data.get("投影面を参照")=="1" else "面片"
                    requests.append((span, "图层", layer+i, key, "頂点パッチ@Aul2Box_Contour"))
        for key in ("PathBus発行槽(0:なし)", "PathBus発行槽(0:無効)"):
            if key in data:
                emit("路径", key)
        if name in ("ベジェ輪郭", "頂点パッチ"):
            emit("路径", "出力スロット", int(name == "ベジェ輪郭"))
        if name == "輪郭モーフ":
            if data.get("処理") in ("パスを追従", "1"):
                take("路径", "出力スロット", 3)
            else:
                take("路径", "開始スロット", 1)
                take("路径", "終了スロット", 2)
                emit("路径", "出力スロット", 3)
        if name == "複合輪郭":
            take("路径", "輪郭A", 1)
            take("路径", "輪郭B", 2)
            take("路径", "輪郭C", 0)
            take("路径", "輪郭D", 0)
            emit("遮罩", "マスク発行槽", 0)
        if name == "マスクバス発行":
            raw_mb = data.get("発行スロット", "1").strip()
            m_mb = re.fullmatch(r"(?:Mask\s*)?(\d{1,2})", raw_mb)
            if m_mb:
                slot = int(m_mb.group(1))
                if slot:
                    providers[item.scene, "遮罩", slot].append(item)
            else:
                add(item, "动态", "発行スロット", "需核对", item.start, item.end)
        if name == "発生パス" and data.get("パス形状") in ("PathBus経路", "6"):
            take("路径", "PathBus槽", 1)
        if name == "粒子本体" and data.get("発生パス") == "1" and data.get("パス形状") in ("PathBus経路", "6"):
            requests.append((item, "路径", 1, "パス形状(槽1)", None))
        if name == "統一クローン配列":
            if data.get("配置種別") in ("PathBus経路", "5"):
                raw_ps = data.get("経路ソース", "0").strip()
                m_ps = re.fullmatch(r"(?:外部パス槽\s*)?(\d{1,2})", raw_ps)
                if m_ps:
                    pslot = int(m_ps.group(1))
                    if pslot == 9 and "外部パス槽ID" in data:
                        take("路径", "外部パス槽ID", 1)
                    elif pslot > 0:
                        requests.append((item, "路径", pslot, "経路ソース", None))
                elif raw_ps not in ("", "内蔵ベジェ経路(画面アンカー)", "内蔵CR経路(画面アンカー)", "0"):
                    if "外部パス槽" in raw_ps and "外部パス槽ID" in data:
                        take("路径", "外部パス槽ID", 1)
                    else:
                        add(item, "动态", "経路ソース", "需核对", item.start, item.end)
            take("遮罩", "マスク槽(0:無効)", 0)
        if name == "複合トランジション" and data.get("効果の種類") in ("注目点マッチ", "9") and \
                data.get("前の注目点") in ("追従目標を結ぶ", "5"):
            take("目标", "前の目標枠", 1)
            take("目标", "次の目標枠", 2)
        if name == "レイヤ連動駆動" and data.get("駆動方式") in ("目標駆動", "1"):
            mode = data.get("参照運動量", "")
            if mode.startswith("目標槽の") or mode in ("21", "22", "23", "24"):
                take("目标", "スロット", 1)
            elif mode in ("指定層の数値項目", "20"):
                layer = number("直接参照層（0は槽）")
                if data.get("相対レイヤー番号") == "1":
                    layer += item.layer
                effect = data.get("参照エフェクト名", "標準描画").strip()
                requests.append((item, "图层", layer, data.get("参照項目名", "X"), effect))
    for item, kind, slot, key, fx in requests:
        candidates = [s for s in providers[item.scene, kind, slot]
                      if s.start <= item.end and s.end >= item.start]
        index = 0
        if fx is not None:
            match = re.fullmatch(r"(.*):(\d+)", fx)
            if match:
                fx, index = match[1], int(match[2])
            candidates = [s for s in candidates if s.name == fx]
        # A consumer can outlive a provider or span multiple successive providers.
        # Cut at interval endpoints instead of sampling one representative frame.
        cuts = {item.start, item.end+1}
        for s in candidates:
            cuts.update((max(s.start,item.start), min(s.end,item.end)+1))
        ordered = sorted(cuts)
        for a, b in zip(ordered, ordered[1:]):
            active = [s for s in candidates if s.start <= a <= s.end]
            if fx is not None:
                active = sorted(active, key=lambda s:s.effect)[index:index+1]
            if not active:
                state = "缺少来源"
            elif len(active) > 1:
                state = "重复写入"
            elif (fx is None or key == "投影面") and not active[0].before(item):
                state = "检查顺序"
            else:
                state = "已匹配"
            add(item, f"{kind} {slot}", key, state, a, b-1, active)
    return sorted(rows, key=lambda r: (r["scene"],r["start"],r["target"],r["key"]))


def html(rows, name, samples=None):
    last = max(0, max((r["end"] for r in rows), default=0))+1
    warnings = sum(r["state"] != "已匹配" for r in rows)

    def jump(label):
        def link(m):
            return f'<a href="#obj-{m[1]}" data-id="{m[1]}">{m[0]}</a>'
        return re.sub(r"L\d+\s+[^\[]+\[(\d+)\.\d+]", link, escape(label))

    out = ['''<!doctype html><html lang="zh-CN"><meta charset="utf-8"><title>Aul2Box · 联动检查</title>
<style>body{margin:4%;background:#0d1324;color:#edf1ff;font:15px/1.6 "Microsoft YaHei",sans-serif}
h1{font-size:24px}p,small{color:#b2c0dc}input,button,select{padding:.6em}label{margin-left:1.5em}
a{color:#c7eaff;text-decoration-color:#5088a5;text-underline-offset:4px}input[type=number]{width:8em}
button,select{background:#202f51;color:white;border:1px solid #4b6895;cursor:pointer;border-radius:6px}
dialog{width:min(740px,88%);border:1px solid #536285;border-radius:12px;color:white;background:#101b31}
dialog::backdrop{background:#04091bbd}dialog select{max-width:100%}circle{cursor:pointer}circle:hover{fill:#ffc666}
svg{width:100%;display:block;margin-block:1em;background:#0b1328}svg text{fill:#b8d1ee;font-size:12px}
table{margin-top:1em;width:100%;border-collapse:collapse;text-align:left}th{position:sticky;top:0;background:#1c2948}
td,th{padding:.65em;border-bottom:1px solid #35405a}i{display:block;height:4px;background:#5bdac1}
td:first-child{min-width:160px}td:nth-child(2){color:#70e6cb}tr.warn td:nth-child(2){color:#ffb384}
</style><body>''', f'<h1>{escape(name)} · 联动检查</h1>',
           f'<p>{len(rows)} 段引用，{warnings} 段需核对。图层从 1 开始，帧从 0 开始。'
           '此表按工程中的名称、槽号和图层顺序静态匹配。动态槽、组控制和脚本实际求值需到宿主确认。</p>',
           '''<input id="q" placeholder="搜索图层、效果或槽"><label>帧 <input id="frame" type="number" min="0" placeholder="全部"></label>
           <label><input id="bad" type="checkbox">只看需核对</label>　<button id="clear">重置</button>　<span id="count"></span>
           <dialog><button style="float:right" id="close">关闭</button><h2></h2>
           <button id="trace">只看这个物件的上下游</button>　<select aria-label="关键帧参数"></select>
           <svg viewBox="0 0 700 265" role="img" aria-label="关键帧轨迹"></svg><output></output>
           <p>仅显示时间线上原始的直线移动轨道。XY 为等比例轨迹，其余参数按帧排列。悬停读数，点选关键帧可筛选当帧的全部联动。实际缓动和投影请在宿主中确认。</p></dialog>''',
           '<table><thead><tr><th>场景与帧</th><th>状态</th><th>来源</th><th>引用</th><th>接收端</th></tr></thead><tbody>']
    for r in rows:
        start,end = r["start"],r["end"]
        css = "" if r["state"] == "已匹配" else "warn"
        out.append(f'<tr class="{css}" data-start="{start}" data-end="{end}"><td>S{r["scene"]}　{start}–{end}'
                   f'<i style="margin-left:{start*100/last:.3f}%;width:{(end+1-start)*100/last:.3f}%"></i></td>'
                   f'<td>{r["state"]}</td><td>{jump(r["source"] or "—")}</td>'
                   f'<td>{escape(r["slot"])} →</td><td>{jump(r["target"])}<br><small>{escape(r["key"])}</small></td></tr>')
    out.append('</tbody></table><script>const curves='+json.dumps(samples or {}).replace("<","\\u003c")+";\n")
    out.append(r'''const $=s=>document.querySelector(s),q=$('#q'),bad=$('#bad'),fr=$('#frame');
const modal=$('dialog'),menu=$('select'),svg=$('svg'),value=$('output');
let id='';
function show(){
  let n=0;
  for(const row of document.querySelectorAll('tbody tr')){
    row.hidden=(bad.checked&&!row.classList.contains('warn'))||!row.textContent.toLowerCase().includes(q.value.toLowerCase())
      ||(fr.value!==''&&(+fr.value<+row.dataset.start||+fr.value>+row.dataset.end));
    if(!row.hidden)n++;
  }
  $('#count').textContent='当前 '+n+' 段';
}
function reset(text='',frame=''){q.value=text;bad.checked=false;fr.value=frame;show()}
function node(tag,attrs,title){
  const el=document.createElementNS('http://www.w3.org/2000/svg',tag);
  for(const [key,val] of Object.entries(attrs)) el.setAttribute(key,val);
  if(title!==undefined) el.textContent=title;
  svg.append(el);
  return el;
}
function draw(){
  svg.replaceChildren();
  svg.style.display=menu.value?'block':'none';
  if(!menu.value){value.textContent='　此物件没有可预览的直线移动轨道。';return}
  const {frames,tracks}=curves[id],v=tracks[menu.value],xy=Array.isArray(v[0]);
  const x=xy?v[0]:frames,y=xy?v[1]:v;
  const min=a=>a.reduce((r,k)=>Math.min(r,k)),max=a=>a.reduce((r,k)=>Math.max(r,k));
  const x0=min(x),x1=max(x),y0=min(y),y1=max(y);
  let sx=552/Math.max(1e-9,x1-x0),sy=190/Math.max(1e-9,y1-y0);
  if(xy)sx=sy=Math.min(sx,sy);
  const points=x.map((u,i)=>[350+(u-(x0+x1)/2)*sx,121+(y[i]-(y0+y1)/2)*sy*(xy?1:-1)]);
  for(let i=0;i<5;i++)node('line',{x1:74,x2:626,y1:26+i*47.5,y2:26+i*47.5,stroke:'#223459'});
  node('text',{x:74,y:243},(xy?'X ':'F ')+x0);
  node('text',{x:626,y:243,'text-anchor':'end'},(xy?'X ':'F ')+x1);
  if(!xy){node('text',{x:6,y:30},y1);node('text',{x:6,y:220},y0)}
  node('polyline',{points:points.join(' '),fill:'none',stroke:'#6af5dd','stroke-width':2});
  points.forEach(([cx,cy],i)=>{
    const dot=node('circle',{cx,cy,r:3.3,fill:i?'#dceeff':'#f5c85a'});
    dot.onmouseenter=()=>value.textContent='F '+frames[i]+'　'+(xy?'X '+x[i]+'　Y ':'')+y[i];
    dot.onclick=()=>{reset('',frames[i]);modal.close()};
  });
  value.textContent=frames.length+' 个时间点　F '+frames[0]+'–'+frames[frames.length-1];
}
function openNode(link){
  id=link.dataset.id;
  $('dialog h2').textContent=link.textContent;
  menu.replaceChildren();
  for(const name of Object.keys(curves[id]?.tracks||{})){
    menu.add(new Option(name,name));if(name.endsWith(' · XY'))menu.value=name;
  }
  menu.hidden=!menu.length;draw();modal.showModal();
}
function address(hash){try{history.replaceState(null,'',location.href.split('#')[0]+hash)}catch{}}
document.querySelectorAll('a[data-id]').forEach(a=>a.onclick=e=>{
  e.preventDefault();address(a.hash);openNode(a)
});
modal.onclose=()=>address('');
$('#close').onclick=()=>modal.close();
$('#trace').onclick=()=>{reset('['+id+'.');modal.close()};
$('#clear').onclick=()=>reset();
q.oninput=bad.onchange=fr.oninput=show;menu.onchange=draw;show();
const first=/^#obj-(\d+)$/.exec(location.hash);
if(first){const link=$('a[data-id="'+first[1]+'"]');if(link)openNode(link)}
</script></body></html>''')
    return "\n".join(out)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("project", type=Path)
    ap.add_argument("--html", type=Path)
    ap.add_argument("--json", type=Path)
    ap.add_argument("--frame", type=int)
    ap.add_argument("--strict", action="store_true")
    args = ap.parse_args()
    outputs = [p.resolve() for p in (args.html, args.json) if p]
    if args.project.resolve() in outputs or len(set(outputs)) != len(outputs):
        ap.error("Use distinct files for input and outputs")
    text = args.project.read_text("utf-8-sig")
    rows = inspect(text)
    if args.frame is not None:
        rows = [r for r in rows if r["start"] <= args.frame <= r["end"]]
    if args.html:
        used = {int(n) for r in rows for n in re.findall(r"\[(\d+)\.",r["source"]+r["target"])}
        samples = {k:v for k,v in curves(text).items() if k in used}
        args.html.write_text(html(rows, args.project.name, samples), "utf-8")
    if args.json:
        args.json.write_text(json.dumps(rows, ensure_ascii=False, indent=2)+"\n", "utf-8")
    warnings = [r for r in rows if r["state"] != "已匹配"]
    for r in warnings if outputs else rows:
        print("{state}  S{scene} F{start}–{end}  {source} → {slot} → {target} {key}".format(**r))
    print(f"{len(rows)} 段引用，{len(warnings)} 段需核对")
    return int(args.strict and bool(warnings))


if __name__ == "__main__":
    raise SystemExit(main())

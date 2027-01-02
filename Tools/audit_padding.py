"""Generate the Script2 canvas review from the same inventory as audit_effect_fields."""
import csv
import re
from collections import Counter

from audit_effect_fields import ROOT, audit, split_bundle

OUT = ROOT / "Docs/zh-CN/AUTO_PADDING.csv"

# Only one decision per section, even for a bundle with several processing modes.
# Manual review identifies the footprint. Markers identify where to inspect it.
EXTENTS = {
    "BPM同期MAD": "按拍点包络和模式计算回声、抖动、变形与色散的外移范围",
    "音リアクト": "按音频能量和模糊、辉光参数保留光晕",
    "音声パネル": "音频响应的模糊和辉光可越界，纯采样和发布不扩",
    "レンズボケ": "散焦半径与采样核，深度或遮罩按原图映射",
    "抗閃光発光": "多级辉光累加各级采样足迹，保留原图中心",
    "動感ブラー": "按方向、单向或双向、旋转中心与缩放估计扫过范围",
    "光条星芒": "光条长度、旋转方向及模糊半径",
    "エッジ保持": "仅对需要透明邻域的平滑处理预留空间",
    "畳み込み核": "卷积核有效范围，避免无效外圈导致空白",
    "シネマ調色": "调色保持原图，外溢的辉光单独处理",
    "ハレーション": "按有效的光晕扩散范围保留透明边缘",
    "減色と形態": "膨胀可向外生长，减色和侵蚀无需同样的外边距",
    "燃焼と溶解": "按火焰或滴落方向和动态位移估计范围",
    "残像遅延": "按有效残影的平移、旋转、缩放合并包围盒，尊重手动余量",
    "レンズ歪み": "输出坐标反映射到原图，透明边界与平铺分开",
    "四点透視": "透明模式用控制点包围盒，平铺、镜像、延伸保留原画幅",
    "タイル配置": "只补齐目标平铺画幅，按奇偶像素分配左右上下",
    "液化ブラシ": "按笔刷和控制点位移扩输出，保留原图控制坐标",
    "パペット": "启用自动时按图钉位移计算，并保留手动边距",
    "風揺れ布": "按风力或网格位移扩输出，纹理坐标沿用原尺寸",
    "伸縮と変形": "方位镜像在启用地板反射时按指定高度向下延伸，其余按几何或画幅处理",
    "光学波紋": "根据扭曲模式选择透明输出余量或原画幅采样",
    "輝度伸縮光": "按亮度驱动的位移范围扩输出",
    "画像モーフ": "按两组控制点的位移保留透明采样域",
    "ワープ統合出力": "在扭曲链最终解析时合并各阶段范围，避免每阶段放大",
    "2D間接光": "间接照明可向外传播，环境遮蔽使用原域",
    "体積光線": "体积光沿光源方向延伸，限定在原透明度内的模式保留画幅",
    "光刃": "根据发光路径包围盒和外晕计算超出部分",
    "プラズマ弧": "弧线扰动与发光半径",
    "光学フレア": "按光源和镜片扩散范围保留光斑，映射光心时保留原尺寸",
    "3D光源": "仅绘制可见光锥等光效时考虑输出，纯登记光源不扩",
    "3D材質光": "对向轮廓外发散的材质分支保留余量",
    "影とリム光": "按投影长度、方向、柔化及外轮廓范围计算",
    "滑らか縁取": "按轮廓外沿和柔化核的有效宽度计算",
    "枠と輪郭": "外框和外描边会越界，内侧分支保持原域",
    "塗りと分割": "按分离和位移输出的有效范围计算",
    "時間置換": "合并各采样时刻的变换包围盒，时间采样仍使用原图坐标",
    "硝子と斜影": "斜影需要余量，磨砂或窗口内处理保持原域",
    "塗りと焦げ": "外发散与分割按活动模式估计宽度",
    "ランダムフィルタ": "按触发模式和偏移幅度计算，未知外部效果由其自行处理",
    "文字標準アニメ": "单元运动交给绘制，像素光晕和模糊在单元内处理",
    "文字組版": "布局与可越界的文字修饰分别处理",
    "文字グリッチ": "按原图宽度估计撕裂幅度，避免扩边反过来放大撕裂",
    "TA空間場": "发布场无需扩边，放射投影按各轴偏移与模糊采样半径计算",
    "切抜枠文字": "框线超出字形外沿时保留余量",
    "CompKit_ProFX": "光斑使用原画幅光心和镜片尺寸，有限范围内渐隐长尾",
    "GfxCore_Render": "串联间接光和胶片辉光时合并采样范围，单纯调色不扩",
    "PerfOpt_ProfilerHUD": "按选中的图像处理核留边，性能监测自身保持视口",
}


ROLES = {
    "内部着色器": ("调用方决定", "着色器阶段由调用方传入目标和坐标"),
    "控制总线": ("保留原域", "共享数据或读取源缓冲，不改变被引用对象的尺寸"),
    "采样读写": ("保留原域", "保留素材、采样点或文件自身的坐标域"),
    "摄像机": ("保留原域", "相机变换作用于场景，无局部纹理需要扩张"),
    "属性插值": ("保留原域", "返回属性或时间值"),
    "时间采样": ("保留原域", "时间、帧或顺序选择不改变物件外形"),
    "局部像素": ("保留原域", "对输入采样、调色或重排，保持目标画幅"),
    "像素遮罩": ("保留原域", "遮罩、擦除或画幅内合成需对齐原图"),
    "音频时钟": ("保留原域", "控制声音、时间或属性，保留源坐标"),
    "跟踪": ("保留原域", "跟踪与定位依赖原始图像坐标"),
    "监测": ("保留原域", "读取状态或输出视口叠层"),
    "转场": ("固定画幅", "两个场景共用同一画幅，越出视口的部分由场景裁剪"),
    "变形": ("按绘制目标", "按目标图元或画幅采样，避免重设纹理坐标"),
    "三维渲染": ("按绘制目标", "三维图元投影到目标视口"),
    "物理": ("按绘制目标", "模拟坐标、物件或绘制视口管理范围"),
    "布局": ("按绘制目标", "位置、缩放和排版交给物件变换或画幅"),
    "粒子修改器": ("调用方决定", "修改模拟数据或粒子属性，最终合成由粒子渲染器负责"),
    "实例": ("按绘制目标", "按实例坐标投放到目标，无需扩大每份源纹理"),
    "图形": ("按绘制目标", "按几何数据或输出设置生成目标"),
    "程序动画": ("按绘制目标", "按时间生成绘制参数或直接绘制图元"),
    "进度": ("按绘制目标", "按进度调整位置或绘制几何体"),
}
MARKERS = re.compile(r'expand_object|canvas_pixel|render\.margins|領域拡張|WarpCore\.resolve|drawpoly|obj\.draw\b|obj\.load\b|obj\.setoption|tempbuffer|\.clearbuffer|\bobj\.effect\b|\.motion_time|\.motion_ease|\.render\.effect|\bobj\.getvalue\b')


def decide(path, name, role, code):
    if path.suffix == ".scn2":
        return ROLES["转场"]
    if name == "周辺ボケ光量":
        return "自建画布", "画面周边的虚化与补边由对象自己生成"
    if name in EXTENTS:
        if not re.search(r'expand_object|canvas_pixel|render\.margins|領域拡張|WarpCore\.resolve', code):
            raise ValueError(f"Missing margin route for {name}")
        return "按需留边", EXTENTS[name]
    if name in {"粒子本体", "粒子出力"}:
        return "按绘制目标", "粒子与轨迹在输出画布合成，避免扩大发射用的采样贴图"
    if name == "万象粒子の寿命":
        return "调用方决定", "仅发布寿命曲线和粒子间作用力设置，不绘制或更改源图"
    if name == "パズル組替":
        return "调用方决定", "瓦片分开绘制，模糊范围交给模糊调用处理"
    if name == "リール回転":
        return "固定画幅", "滚轴循环窗口保持尺寸，避免相邻循环拼缝"
    if path.suffix == ".obj2":
        return "自建画布", "自定义物件生成独立图元或缓冲，没有上游素材矩形要保留"
    return ROLES[role]


def main():
    rows, sources = [], {}
    for filename, key, title, menu, role, *_ in audit():
        path = ROOT / filename
        if path not in sources:
            sources[path] = dict(split_bundle(path.read_text("utf-8-sig"), path.stem))
        name = key.removesuffix(path.stem) if path.stem.startswith("@") else key
        code = sources[path][name]
        policy, reason = decide(path, name, role, code)
        markers = list(dict.fromkeys(MARKERS.findall(code)))
        markers.sort(key=lambda x: x not in {"expand_object", "canvas_pixel", "render.margins", "領域拡張", "WarpCore.resolve"})
        rows.append([filename, key, title, menu, role, policy, reason, "、".join(markers[:5])])
    with OUT.open("w", encoding="utf-8-sig", newline="") as out:
        writer = csv.writer(out, lineterminator="\n")
        writer.writerow(["脚本", "分节ID", "名称", "入口", "处理对象", "边界策略", "判断依据", "源码定位词"])
        writer.writerows(rows)
    print(len(rows), Counter(row[5] for row in rows))


if __name__ == "__main__":
    main()

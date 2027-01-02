"""Rebuild/check the per-section MaskBus, internal easing and field review.

Policy is keyed by exact Script2 entry names. A new section requires an explicit
decision even if it exposes no controls. Lua evidence is collected independently.
"""
import argparse
import csv
import io
import re
from collections import Counter
from pathlib import Path

from perfopt_cli import mask_lua_non_code
from verify_all import SCRIPT2_EXTS, split_bundle as _split_bundle

ROOT = Path(__file__).resolve().parents[1]
LIB_DIR = ROOT / "Script" / "aul2_lib"
OUT = ROOT / "Docs" / "zh-CN" / "EFFECT_FIELD_DECISIONS.csv"
_LIB_FUNCS = {}
_BLOCK_TOK = re.compile(r"\b(function|then|do|repeat|elseif|end|until)\b")
_LIB_BIND_RE = re.compile(
    r"\b([A-Za-z_]\w*)\s*=\s*[^\n]*?(?:B\.lib\s*\(\s*[\"'](\w+)[\"']\s*\)|require\s*\(\s*[\"']aul2_lib\.(\w+)[\"']\s*\))"
)
_LIB_INLINE_RE = re.compile(
    r"(?:B\.lib\s*\(\s*[\"'](\w+)[\"']\s*\)|require\s*\(\s*[\"']aul2_lib\.(\w+)[\"']\s*\))\.(\w+)\s*\("
)
# A role denotes the unit being operated on, not a translated effect name.
# Never use a title substring to infer that a mask, curve or field is needed.
ROLES = {
    "内部着色器": "内部 GPU 阶段由调用它的脚本传参",
    "音频时钟": "采样以音频或节拍为准，响应包络可调",
    "局部像素": "同一画布可在效果前后按 Alpha 混合",
    "采样读写": "采样或传递数据，保留原始坐标和时钟",
    "摄像机": "镜头整体动作可重映射，逐像素遮罩无目标",
    "属性插值": "本身负责原生参数插值，避免重复套曲线",
    "进度": "以阶段进度或局部延时驱动，保留端点",
    "图形": "生成新图形，没有同尺寸处理前图层",
    "程序动画": "局部时间驱动图案或运动，相位可独立调整",
    "布局": "按原属性、坐标或网格布局，优先宿主轨道",
    "变形": "变形先改采样位置，终色混合可能带来双边",
    "跟踪": "逐帧依赖源时刻，时间扭曲会错开跟踪对象",
    "实例": "多个元素可各自计算时间或空间权重",
    "粒子修改器": "修改粒子数据，时钟跟随发射器或粒龄",
    "物理": "积分步长由模拟器管理，时钟变化需核对历史",
    "像素遮罩": "自身已生成或使用遮罩，避免重复叠加",
    "三维渲染": "由材质、实例或深度处理，可见性在合成前决定",
    "控制总线": "发布或接收控制数据，选择明确的槽和时间基准",
    "转场": "两幅画面共用转场进度，首尾帧保持完整",
    "时间采样": "采样帧或速度已是核心参数，避免二次变速",
    "监测": "监测需反映真实输入和执行时序",
}
# Use basenames to keep the same title in multiple packages independent.
POLICY = {
    "Aul2Box_Shader": {
        "内部着色器": "SDF_JFA RadianceCascades LightingPBR NoiseTurbulence DeformWarp CinematicPost FluidReaction SDF_Raymarch3D FrontierGeom FrontierVFX SDF_IQ2D Mesh3DView",
    },
    "Aul2Box_Audio": {"音频时钟": "BPM同期MAD 音リアクト 音声バス 画像波形 音声パネル"},
    "Aul2Box_Blur": {"局部像素": "レンズボケ 抗閃光発光 動感ブラー CAS鮮鋭化 光条星芒 エッジ保持 畳み込み核",
                     "像素遮罩": "領域内処理"},
    "Aul2Box_Camera": {"摄像机": "空間曲線カメラ 螺旋カメラ カメラ揺れ 平行カメラ 基準点カメラ逆算 自動追従 かんたんカメラ"},
    "Aul2Box_Contour": {"像素遮罩": "液体マット 複合輪郭", "图形": "輪郭モーフ 頂点パッチ ベジェ輪郭"},
    "Aul2Box_Classic": {"局部像素": "旧画像処理 減色パレット 色変換RGB", "控制总线": "相対座標共有 カメラ材質情報",
                        "图形": "旧図形", "像素遮罩": "剥ぎコラ"},
    "Aul2Box_Color": {"局部像素": "シネマ調色 グラデ地図 3DLUT ディザ二値 ハレーション 自動補正 色域ミキサ 減色と形態 環境馴染み 階調カーブ",
                      "采样读写": "色取得"},
    "Aul2Box_Ease": {"属性插值": "かんたん緩急 スマート補間 解析補間 物理バネ ベジェ速度 間引と音連動 カクカク定格 ぷよ弾性バウンス 中点無視 連続ベジェ"},
    "Aul2Box_Fracture": {"实例": "ガラス破砕 斬撃カット ジグソー ドミノ倒壊 破片と崩壊", "进度": "燃焼と溶解"},
    "Aul2Box_GFX": {"程序动画": "分岐稲妻 魔法陣HUD 時計と図表 動的図形 インク飛沫 紙飛行機 和柄模様 装飾枠線 光学と質感 運動図形 順次出現形 造形図形 編集画面UI",
                    "图形": "レンズフレア光源 集中線 スマート矢印 UI基本図形 テーブル罫線 スプライト字",
                    "控制总线": "3D空間光源", "监测": "色彩スコープ 計測補助"},
    "Aul2Box_LayerBus": {"时间采样": "残像遅延 前フレーム差 個別遅延", "控制总线": "共有バッファ 範囲変化 レイヤ連動駆動 座標レイアウト槽",
                         "跟踪": "ボーンIK 2D投影追従 トラッキングバス", "布局": "疑似グループ 視差配置 バス追従配置", "进度": "レイヤ連結線"},
    "Aul2Box_Layout3D": {"实例": "統一クローン配列 3D螺旋軌道 3D配列 連番配列 3D円軌道",
                         "三维渲染": "3D貼付立体", "跟踪": "追従目標点", "进度": "ベジェ移動"},
    "Aul2Box_Lens": {"变形": "レンズ歪み 四点透視 液化ブラシ パペット 風揺れ布 伸縮と変形 光学波紋 等角変形 輝度伸縮光 画像モーフ ワープ統合出力",
                     "布局": "タイル配置", "物理": "流体反応", "跟踪": "ボーンIK", "控制总线": "流体力場バス"},
    "Aul2Box_Light": {"局部像素": "2D間接光 体積光線", "程序动画": "光刃 プラズマ弧 光学フレア", "三维渲染": "3D光源 3D材質光"},
    "Aul2Box_Mask": {"像素遮罩": "マスクと切り抜き ハーフトーン抜 図形マスク 高度合成 多帯域融合 影とリム光 解析ワイプ 特殊クリップ 筆跡マスク 背景差分抜 滑らか縁取",
                     "控制总线": "マスクバス発行 輝度マップ保存", "图形": "ベクター図形"},
    "Aul2Box_Model3D": {"三维渲染": "3Dモデル 基本3D立体 3Dトンネル 立体モデル"},
    "Aul2Box_Motion": {"时间采样": "独立遅延 残像遅延 時間置換", "属性插值": "空間パス曲線 軸分離イージング 分離軸と空間曲線 ぷよ弾性アニメ",
                       "实例": "入場と分割 形状分割 カード折紙 塗りと分割 動的グリッド パズル組替 弾幕と追向 複製配列 分割登場",
                       "进度": "枠と輪郭 巻物と渦3D 定番登場 展開と立方 塗りと焦げ スライド切替",
                       "程序动画": "周回と軌道", "变形": "硝子と斜影", "跟踪": "Trackingライン適用", "控制总线": "モジュレータバス"},
    "Aul2Box_Particle": {"实例": "粒子本体 粒子化崩解 画素3D展開 格子粒子 面粒子モーフ",
                         "粒子修改器": "万象粒子の寿命 発生パス 寿命と表裏 回転と向 風と乱流 集結と引力 衝突バウンド 変色と音 軌跡と線 粒子出力 粒子分裂 粒子素材 粒子衛星 粒子時間場"},
    "Aul2Box_Physics2D": {"物理": "2D剛体 支点連鎖"},
    "Aul2Box_PhysicsWorld": {"物理": "2D物理場"},
    "Aul2Box_Projection": {
        "控制总线": "運動リンク 奥行きリンク",
        "变形": "曲面投影 水中散乱 脈動変形",
        "局部像素": "濃度順描画 斜版印刷 法線反射 二画面レンズ合成",
        "三维渲染": "光点分布 波面グリッド 三角網面 放射図案 階調平面 街区投影 球面材質 帯図形 回転粒子殻 双極子場 集光線束 焦点光粒 楕円弧 超楕円 陰関数曲面",
    },
    "Aul2Box_PixelCloud": {"采样读写": "色取得", "实例": "点群変形 3D点群 Draw(Mein) DrawLine DrawPolygon 画素3D展開", "局部像素": "モザイク画"},
    "Aul2Box_Sim": {"物理": "10万粒子 連結と群衆 流体と波紋 連続体MPM"},
    "Aul2Box_Spectrum": {"音频时钟": "棒スペクトル 円スペクトル 波形オシロ 3D立体波形 音声ビジュアライザー"},
    "Aul2Box_Spline": {"进度": "滑らか曲線 3Dリボン 移動軌跡線 ベジェ軌道 Trackingライン パスと曲線", "控制总线": "ベジェ曲線エディタ"},
    "Aul2Box_Stylize": {"局部像素": "ランダムフィルタ 油絵筆致 線画スケッチ ピクセル整列 デジタル崩壊 VHSテープ クラフト加工 ペン版画調 等高線 質感トゥーン 低ポリ幾何 信号グリッチ アートスタイル 前フレーム差 モザイク画",
                        "变形": "引き延ばし"},
    "Aul2Box_Text": {"实例": "文字標準アニメ 文字アニメーション 文字組版 文字グリッチ 文字統合 TA定番演出",
                     "音频时钟": "文字ビート", "控制总线": "TA空間場", "图形": "切抜枠文字"},
    "Aul2Box_Text3D": {"实例": "文字筆画分解 パス文字 打鍵変換 自在文字配置", "三维渲染": "立体文字 ネオン面取字"},
    "Aul2Box_Transition": {"转场": "多帯域切替 網点ディザ切 シャッター切 3D回転切替 モザイク切替 波紋と閃光切 レンズスライド 複合トランジション"},
    "Aul2Box_Utility": {"布局": "アンカー位置調整 ドット拡大 画面フィット XY微調整 4対3端埋め", "采样读写": "画像入出力",
                        "时间采样": "間引と素数 スロット切替 可変動画", "属性插值": "中点無視設定"},
    "ExEdit_Plus": {"程序动画": "震える 振り子 弾む 反復移動 砕け散る 点滅 リール回転 集中線 カウンター レンズフレア 雲 星 雪 雨 ランダム小物配置(カメラ制御) ライン(移動軌跡) フレア 水面",
                    "布局": "座標の拡大縮小(個別オブジェクト) 座標の回転(個別オブジェクト) 円形配置 ランダム配置",
                    "进度": "画面外から登場 ランダム方向から登場 拡大縮小して登場 ランダム間隔で落ちながら登場 弾んで登場 広がって登場 起き上がって登場 何処からともなく登場 点滅して登場",
                    "三维渲染": "立方体(カメラ制御) 球体(カメラ制御)", "变形": "簡易変形 簡易変形(カメラ制御) 万華鏡",
                    "摄像机": "手ぶれ 目標中心回転 目標サイズ固定視野角", "图形": "扇型 多角形",
                    "局部像素": "走査線 周辺ボケ光量 発光 レンズブラー", "属性插值": "補間移動 回転",
                    "转场": "ドア 起き上がる リール回転(シーン) 図形ワイプ 図形で隠す 図形で隠す(放射) 砕け散る(シーン) ページめくり"},
    "ColorIO_ACES": {"局部像素": "ColorIO_ACES"},
    "CompKit_ProFX": {"局部像素": "CompKit_ProFX"},
    "GfxCore_Render": {"局部像素": "GfxCore_Render"},
    "Mesh3D_HardwarePBR": {"三维渲染": "Mesh3D_HardwarePBR"},
    "ParticleFX_GPU": {"物理": "ParticleFX_GPU"},
    "PerfOpt_ProfilerHUD": {"监测": "PerfOpt_ProfilerHUD"},
    "SmartFX_NeuralFX": {"局部像素": "SmartFX_NeuralFX"},
    "TextVec_Motion": {"实例": "TextVec_Motion"},
}

# Extra per-entry recommendations reflect the installation menu, not hidden aliases.
LOCAL_MASK = {
    "CAS鮮鋭化": "只锐化主体，避开暗部噪点",
    "光条星芒": "只在选区内保留星芒，光源选择另算",
    "畳み込み核": "只在选区内显示卷积输出",
    "3DLUT": "对主体与背景分开调色",
    "ハレーション": "限制光晕输出，注明扩光跨边界",
    "自動補正": "局部应用校正，直方图仍按原图统计",
    "色域ミキサ": "空间选区与颜色范围相乘",
    "減色と形態": "仅混合处理后像素，避免二次阈值",
    "環境馴染み": "只修正前景，背景继续作为参考",
    "等高線": "局部轮廓强调",
    "低ポリ幾何": "背景局部低多边形化",
    "モザイク画": "局部马赛克，保持区域外像素",
}
FIELD_NEXT = {
    "入場と分割": "实例进度可按空间延迟，保留原有时间排序",
    "動的グリッド": "格点可按距离逐格响应",
    "パズル組替": "按片中心偏移展开时刻，避免打乱配对",
    "3D螺旋軌道": "按实例世界位置调制旋转和尺寸",
    "粒子化崩解": "按粒子出生位置调制分解时间",
    "文字筆画分解": "按笔画质心延迟书写",
    "パス文字": "按路径上的字心调制缩放与透明度",
}
DETAIL = {
    "シネマ調色": "选区在调色和面板调整后合成，限制最终写入",
    "動感ブラー": "只裁剪输出，运动向量仍需读取相邻区",
    "ディザ二値": "保留阈值专属曲线，清理失去入口的二次缓动",
    "スロット切替": "切换进度走原轨道，自动切换保留平滑插值",
    "伸縮と変形": "扩展画布按中心对齐，两端图像尺寸可不同",
    "信号グリッチ": "遮罩只管最终输出，时间重映射只给数字故障和 VHS 子页",
    "アートスタイル": "风格页共用后混合，不重复添加五套遮罩",
    "マスクバス発行": "同次渲染先发布后读取，预览设为关闭可保留原图",
    "風揺れ布": "仅分形风分支读取流体速度，不同步其他变形",
    "ワープ統合出力": "遮罩调制本阶段 UV 位移，流场选择第 4 种阶段",
    "統一クローン配列": "遮罩作场与直接裁剪分开选择，重复选择可能平方权重",
    "TA空間場": "发布空间权重，按世界坐标求值，不接相机目标槽",
    "粒子本体": "支持按粒子位置采样发布场或内置球，流体槽保留在修饰器链",
    "万象粒子の寿命": "同一物件的下一次发射读取寿命曲线和粒子间作用力设置，空间场由发射器采样",
    "独立遅延": "场权重可以决定延迟或乘以原有延迟，槽 0 保持原顺序",
    "粒子出力": "消费附加路径和风力修饰器的槽，不再独立加时间曲线",
    "文字標準アニメ": "进出场按字计时，效应场只调制字形实例",
    "形状分割": "按片中心采样，独立延迟的起动曲线与物件轨道分开",
    "破片と崩壊": "无有效场维持原进度，某些模式零进度仍允许有效场主动触发",
    "音声ビジュアライザー": "频谱采样按音频时刻，动画相位可单独缓动",
    "BPM同期MAD": "保持拍点和音频同步，只让单拍响应包络改变形状",
    "可変動画": "单独使用脚本时间映射，避免再叠宿主变速",
    "2D剛体": "不对数值积分逐帧套曲线",
    "2D物理場": "碰撞与约束由物理世界管理，区别于空间权重",
    "複合トランジション": "场景切换以转场进度为准，避免对整段媒体再缓动",
}
# Require both the UI input and the corresponding execution site.
# A publisher, instance weight and final pixel mask are different operations.
MASK_ENDPOINTS = {
    "マスクバス発行": ("发布", "mb_slot", "MaskBus.publish"),
    "複合輪郭": ("发布", "mask", "MaskBus.publish"),
    "ベクター図形": ("发布", "vs_mask_slot", "mask_slot"),
    "統一クローン配列": ("实例权重", "cl_mask_slot", "mask_slot"),
    "ワープ統合出力": ("位移权重", "wp_mslot", "mask_slot"),
    "発生パス": ("配置发射区", "ep_mask_slot", "mask_slot"),
    "粒子出力": ("修饰器链消费", None, "maskbus_record"),
}
FIELD_ENDPOINTS = {
    "TA空間場": ("空间场发布", "ef_slot", "stamp_render"),
    "範囲変化": ("空间场读写", "rf_slot", "stamp_render"),
    "破片と崩壊": ("空间场与内置球", "fr_ef_slot", "bus.effect_field"),
    "文字標準アニメ": ("空间场与内置球", "ta_ef_slot", "bus.effect_field"),
    "形状分割": ("空间场与内置球", "sh_ef_slot", "bus.effect_field"),
    "粒子本体": ("空间场与内置球", "ef_mode", "bus.effect_field"),
    "統一クローン配列": ("本地场与空间场槽位", "cl_f_ta_slot", "cl_f_shape"),
    "文字アニメーション": ("文字单元空间场", "tf_ta_slot", "tf_shape"),
    "独立遅延": ("逐单元延迟权重", "id_field", "stamp_render"),
    "3D点群": ("本地多点场", "gv_field_count", "gv_field_radius"),
    "流体力場バス": ("流体场发布", "ff_slot", "FieldFluidBus.publish"),
    "ワープ統合出力": ("流体场位移", "wp_fslot", "fslot"),
    "風揺れ布": ("流体场风力", "fw_fslot", "fluid_fields"),
    "風と乱流": ("配置流体槽", "wf_fluid_slot", "fluid_slot"),
    "粒子出力": ("修饰器链消费", None, "sample_fluid_field"),
}
EASE_SPECIAL = {
    "文字標準アニメ": "逐字进出与弹簧", "文字筆画分解": "笔画进度", "形状分割": "局部起动曲线",
    "空間曲線カメラ": "分轴轨迹", "BPM同期MAD": "单拍包络", "統一クローン配列": "实例延迟与弹簧",
    "ベジェ曲線エディタ": "曲线发布", "文字ビート": "音频响应包络",
}
PANEL = re.compile(r"(?m)^--(?:track|select|check|value|color|text|string|file)@(\w+):")
EASE = re.compile(r"\.(motion_time|motion_ease|motion_remaining|motion_samples|whip_motion|ga_motion)\s*\(")
TITLES = ("脚本", "分节ID", "简体中文名称", "入口", "处理对象", "MaskBus现状", "MaskBus决策",
          "内部缓动现状", "内部缓动决策", "空间或流体场现状", "效应场决策", "依据与建议", "调用证据")


def decisions():
    result = {}
    for bundle, entries in POLICY.items():
        for role, names in entries.items():
            for name in names.split():
                key = (bundle, name)
                if key in result or role not in ROLES:
                    raise ValueError(key)
                result[key] = role
    return result


def localized_names():
    names = {}
    for file in sorted((ROOT / "Language").glob("简体中文.*.aul2")):
        for line in file.read_text("utf-8-sig").splitlines():
            key, _, value = line.partition("=")
            if ("@" in key or key in POLICY) and value:
                names[key] = value
            elif key.endswith(tuple(SCRIPT2_EXTS)) and value:
                names[Path(key).stem] = value
    return names


def endpoint(entry, controls, code, evidence):
    if not entry:
        return "无"
    title, control, site = entry
    if control and (control not in controls or not re.search(rf"\b{control}\b", code)):
        raise ValueError(f"Unwired {title} control {control}")
    if not re.search(rf"\b{re.escape(site)}\b", code):
        raise ValueError(f"Missing {title} route {site}")
    evidence.append((control + "→" if control else "") + site)
    return title


def _parse_lib_funcs(mod):
    if mod in _LIB_FUNCS:
        return _LIB_FUNCS[mod]
    path = LIB_DIR / f"{mod}.lua"
    if not path.is_file():
        _LIB_FUNCS[mod] = {}
        return {}
    src = path.read_text("utf-8-sig")
    raw_lines = src.splitlines()
    mask_lines = mask_lua_non_code(src).splitlines()
    funcs = {}
    i = 0
    while i < len(raw_lines):
        m = re.match(
            r"^(?:local\s+function\s+(\w+)|function\s+M\.(\w+)|M\.(\w+)\s*=\s*function)\s*\(",
            raw_lines[i],
        )
        if m:
            fname = m.group(1) or m.group(2) or m.group(3)
            depth = 0
            j = i
            while j < len(mask_lines):
                for tok in _BLOCK_TOK.findall(mask_lines[j]):
                    if tok in ("function", "then", "do", "repeat"):
                        depth += 1
                    elif tok in ("elseif", "end", "until"):
                        depth -= 1
                if depth <= 0:
                    break
                j += 1
            funcs[fname] = "\n".join(raw_lines[i : j + 1])
            i = j + 1
        else:
            i += 1
    _LIB_FUNCS[mod] = funcs
    return funcs


def _delegated_lib_code(body):
    chunks = []
    targets = []
    for m in _LIB_BIND_RE.finditer(body):
        var = m.group(1)
        mod = m.group(2) or m.group(3)
        called = re.findall(rf"\b{re.escape(var)}\.(\w+)\s*\(", body)
        if called:
            targets.append((mod, called))
    for m in _LIB_INLINE_RE.finditer(body):
        mod = m.group(1) or m.group(2)
        targets.append((mod, [m.group(3)]))
    for mod, called in targets:
        funcs = _parse_lib_funcs(mod)
        if not funcs:
            continue
        visited = set()
        queue = list(dict.fromkeys(called))
        while queue:
            fn = queue.pop(0)
            if fn in visited or fn not in funcs:
                continue
            visited.add(fn)
            fbody = funcs[fn]
            chunks.append(fbody)
            for callee in re.findall(r"\b([A-Za-z_]\w*)\s*\(", fbody):
                if callee in funcs and callee not in visited:
                    queue.append(callee)
    return "\n".join(chunks)


def split_bundle(text, stem):
    result = []
    for name, body in _split_bundle(text, stem):
        ext = _delegated_lib_code(body)
        result.append((name, body + ("\n" + ext if ext else "")))
    return result


def easing(name, role, controls, code, evidence, hidden, delegated_code=""):
    modes = sorted(c for c in controls if c.endswith("ease_mode"))
    full_code = code + ("\n" + delegated_code if delegated_code else "")
    calls = set(EASE.findall(full_code))
    if ".run_pixel_3d(" in code and "ease_mode" in controls:
        # Both legacy point-cloud entries delegate their original timing controls.
        shared = (ROOT / "Script/aul2_lib/shared_fx.lua").read_text("utf-8-sig")
        if "P.ease_mode" in shared and "ease_mode=ease_mode" in code.replace(" ", ""):
            evidence.append("shared_fx.run_pixel_3d")
            calls.update(EASE.findall(shared.split("function M.run_pixel_3d(", 1)[-1].split("\nfunction M.", 1)[0]))
    if "ga_motion" in calls and "easing=" not in full_code.replace(" ", ""):
        calls.remove("ga_motion")
    if modes:
        for c in modes:
            if not re.search(rf"\b{c}\b", code) or not calls:
                raise ValueError(f"Unwired timing control {name} {c}")
        evidence.extend(sorted(calls))
        if "ga_motion" in calls:
            route = "共享动作函数"
        elif "motion_time" in calls and "motion_ease" in calls:
            route = "时间和进度"
        elif "motion_time" in calls:
            route = "内部时钟"
        elif "motion_remaining" in calls:
            route = "入场剩余量"
        else:
            route = "内部进度"
        if len(modes) > 1:
            route += f"（{len(modes)}个子页）"
        if hidden:
            return route, "保留兼容"
        if role in {"音频时钟", "物理", "时间采样"} or name in {"信号グリッチ", "ランダムフィルタ"}:
            return route, "按模式限用"
        return route, "需要"
    if re.search(r"\bease_mode\b(?!\s*=(?!=))", code):
        raise ValueError(f"Timing path with no mode control in {name}")
    if role == "属性插值":
        return "原属性插值", "不需要重复"
    if name in EASE_SPECIAL:
        return EASE_SPECIAL[name], "保留专用"
    if role == "音频时钟":
        return "音频驱动", "不需要"
    if not hidden and name == "文字グリッチ":
        return "无统一入口", "可选局部"
    return "无统一入口", "不需要"


def review(path, name, body, role, translated):
    code = mask_lua_non_code(body)
    delegated = _delegated_lib_code(body)
    delegated_code = mask_lua_non_code(delegated) if delegated else ""
    full_code = code + ("\n" + delegated_code if delegated_code else "")
    controls = set(PANEL.findall(body))
    hidden = bool(re.search(r"(?m)^--hidemenu\b", body))
    evidence = []
    mask_route = MASK_ENDPOINTS.get(name)
    if "em_slot" in controls or "MaskBus.apply_effect_mask" in full_code:
        if not all(tag in full_code for tag in ("MaskBus.get", "copybuffer", "MaskBus.apply_effect_mask")):
            raise ValueError(f"Incomplete before/after mask in {name}")
        mask_route = ("前后合成", "em_slot", "MaskBus.apply_effect_mask")
    mask = endpoint(mask_route, controls, full_code, evidence)
    field = endpoint(FIELD_ENDPOINTS.get(name), controls, full_code, evidence)
    ease, ed = easing(name, role, controls, code, evidence, hidden, delegated_code)
    md = "需要" if mask_route else "不需要"
    fd = "需要" if field != "无" else "不需要"
    detail = [DETAIL.get(name, ROLES[role])]
    if hidden:
        if md == "需要":
            md = "保留兼容"
        if fd == "需要":
            fd = "保留兼容"
        detail.append("内部调用" if role == "内部着色器" else "隐藏入口不再扩展")
    else:
        if name in LOCAL_MASK and not mask_route:
            md = "建议补齐"
            detail.append(LOCAL_MASK[name])
        elif name in {"2D間接光", "体積光線", "ランダムフィルタ", "前フレーム差"} and not mask_route:
            md = "按模式评估"
            detail.append("只在同画布输出支路做后混合")
        if name in FIELD_NEXT and field == "无":
            fd = "建议补齐"
            detail.append(FIELD_NEXT[name])
    key = name + path.stem if path.stem.startswith("@") else name
    return [path.relative_to(ROOT).as_posix(), key, translated.get(key, name),
            "隐藏" if hidden else "菜单", role, mask, md, ease, ed, field, fd,
            "。".join(detail), "、".join(evidence)]


def audit():
    roles = decisions()
    names = localized_names()
    rows = []
    for path in sorted((ROOT / "Script").rglob("*")):
        if path.suffix.lower() not in SCRIPT2_EXTS:
            continue
        for name, body in _split_bundle(path.read_text("utf-8-sig"), path.stem):
            key = (path.stem.lstrip("@"), name)
            if key not in roles:
                raise ValueError(f"New or repeated section needs review: {key}")
            rows.append(review(path, name, body, roles.pop(key), names))
    if roles:
        raise ValueError(f"Removed or renamed entries need review: {list(roles)}")
    for column, outputs in ((5, {"前后合成", "实例权重", "位移权重"}), (9, {"流体场风力", "流体场位移"})):
        visible = {r[column] for r in rows if r[3] == "菜单"}
        if visible.intersection(outputs) and not visible.intersection({"发布", "流体场发布"}):
            raise ValueError(f"Visible {TITLES[column]} consumers have no menu publisher")
    return rows


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--write", action="store_true", help="Regenerate the reviewed CSV")
    args = parser.parse_args()
    rows = audit()
    buf = io.StringIO(newline="")
    writer = csv.writer(buf, lineterminator="\n")
    writer.writerow(TITLES)
    writer.writerows(rows)
    visible = [r for r in rows if r[3] == "菜单"]
    print(f"{len(rows)} sections | {len(visible)} menu | {len(rows) - len(visible)} hidden")
    for col in (5, 6, 7, 8, 9, 10):
        print(TITLES[col], dict(Counter(row[col] for row in visible)))
    expected = buf.getvalue().encode("utf-8")
    if args.write:
        OUT.write_bytes(expected)
    elif not OUT.exists() or OUT.read_bytes() != expected:
        raise SystemExit("Report changed. Review first, then regenerate with --write.")


if __name__ == "__main__":
    main()

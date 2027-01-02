[English](README.md) | [简体中文](README.zh-CN.md) | [日本語](README.ja.md) | [한국어](README.ko.md) | [GitHub リポジトリ](https://github.com/nsYW/Aul2Box) | [Releases](https://github.com/nsYW/Aul2Box/releases) | [Issues](https://github.com/nsYW/Aul2Box/issues)

# Aul2Box｜AviUtl2 用 映像表現ツール集 — 3D・パーティクル・モーション・GPU エフェクト・開発用 SDK

[![Platform](https://img.shields.io/badge/Platform-Windows%20x64-0078D6?style=flat-square)](https://github.com/nsYW/Aul2Box)
[![AviUtl2](https://img.shields.io/badge/AviUtl2-v2.00%20beta35%2B-6C5CE7?style=flat-square)](https://github.com/nsYW/Aul2Box/releases)
[![Native](https://img.shields.io/badge/C%2B%2B20%20%7C%20AVX2%20%7C%20D3D11%20FP16-340%20Exports%20%2F%20616%20GPU%20Shaders-00B894?style=flat-square)](Docs/ja/API_REFERENCE.md)
[![License: MIT](https://img.shields.io/badge/License-MIT-FDCB6E?style=flat-square)](LICENSE)

Aul2Box は AviUtl ExEdit2（AviUtl2）向けの **11 種のネイティブバイナリ**（`QuickFX.aux2` を含む 10 個の `.aux2` プラグイン ＋ `aul2box_core.mod2`）と **157 項目のスクリプト**を収録し、合成・カラーグレーディング・文字アニメーション・3D 描画・粒子シミュレーション・音声解析に対応します。

[プリセットと作例](Examples/Gallery.html) · 編集可能な作例 18 本と QuickFX プリセット 255 点。ABX 番号で検索できます。08 と 13 には点滅があります。

**Aul2Box** には移植・リメイクした効果を収録しています。9 個のプラグインのパネルとネイティブフィルタは、対応するメニューの **GfxCore** から選択します。内蔵シェーダーのビルドには Python 3.9 以上と Windows SDK の fxc が必要です。

**GfxCore の自動出力**

AviUtl2 2.1.18 以降では、対応する映像効果や Script2 のピクセルシェーダーが標準描画直前の最終処理であれば、FP16 画像を直接合成できます。メニュー操作や出力フィルタの追加は不要です。レイヤー1が全区間で空き、表示中かつロックなしの場合、Mesh3D はグループ制御と標準描画が有効な下位メディア用にグループ制御を1つ追加します。プロジェクトは変更済みになり、保存すると残ります。取り消しまたは削除後は、開き直すまで同じシーンに再追加しません。複雑なクリッピングと未対応の合成は AviUtl2 が処理します。

共有グループは、47 種類の内蔵画像効果と 16 種類の内蔵アニメーションの処理後に図形、画像、動画、テキスト、シーン、音声波形を合成できます。単純な 2D クリッピングでは上のオブジェクトから 8 ビットのアルファマスクも生成できます。内蔵効果の処理と Lua の実行は引き続き AviUtl2 が担当します。

レイヤー 1 が使用中でも、さらに 9 種類の Aul2Box の効果とオブジェクトが、映像処理の最後に単一の画像を GfxCore に直接渡せます。後続の映像効果がある場合は AviUtl2 が処理を続けます。

動作環境 · AviUtl2 x64 beta35+ (`RequiredVersion() == 2003500`) · LuaJIT 2.1 · Direct3D 11 FP16 HDR

[実機でのフレーム比較（中国語）](Docs/zh-CN/HOST_VALIDATION.md) · [検証と性能データ（中国語）](Docs/zh-CN/DEEP_VALIDATION.md)

---

## エフェクトの動作例

| [03 · 万象パーティクル](Examples/03_3D_Particles_Voxel_Audio.aup2) | [17 · 動力学実験室](Examples/17_Dynamics_Lab.aup2) | [18 · 3Dスタジオ](Examples/18_3D_Studio.aup2) |
| --- | --- | --- |
| ![万象パーティクル](Examples/Previews/facets.gif) | ![動力学実験室](Examples/Previews/orbit.gif) | ![3Dスタジオ](Examples/Previews/film.gif) |

作例をもとに個別に描画した映像です。タイトルから各プロジェクトを開けます。

## ビジュアルショーケース（実機 GPU レンダリング）

Aul2Box ネイティブ D3D11 FP16 ＆ HLSL 5.0 パイプラインで直接生成した実レンダリング出力です：

| 2D 解析 SDF・CSG・Mixbox 分光顔料混色 | HDR 2D Radiance Cascades GI ＆ ACES 2.0 シネマ調色 |
| :---: | :---: |
| ![2D SDF・CSG・Mixbox ショーケース](Docs/assets/showcase_2d_sdf_jigsaw.png) | ![HDR GI ＆ ACES 2.0 ショーケース](Docs/assets/showcase_hdr_cinema_gi.png) |
| **ハードウェア 4×MSAA 3D PBR ＋ 100 万基数ソート GPU 粒子** | **4 系統 LDS GPU ビデオスコープ ＆ ライブ音声 MIR / LUFS** |
| ![3D PBR ＆ GPU 粒子ショーケース](Docs/assets/showcase_3d_pbr_particles.png) | ![GPU スコープ ＆ 音声 MIR ショーケース](Docs/assets/showcase_scopes_audio.png) |

---

## アーキテクチャ

1. **`Script/aul2box.lua`** (`local B = require("aul2box")`) — LuaJIT 2.1 の数学・幾何・色彩・物理ライブラリ。`B.common` (24) / `B.api` (48)。 `B.pga`, `B.bishop_frame`, `B.nurbs`, `B.clothoid`, `B.spring`, `B.mpm`, `B.opt`, `B.bus`, `B.mixbox`, `B.layout2d`, `B.phys2d` · Oklab/Oklch, JzAzBz, CIEDE2000, AgX, Philox, PCG32, OpenSimplex2S.
2. **`Script/aul2box_core.mod2`** — C++20/AVX2 コアは `B.core()` から **221** 関数を提供します。Lua の静的リンクは不要です。曲線の一括計算、モーション、Boids、粒子の飛行と発生時の軌道計算は読み込み済みの LuaJIT.dll で独立した状態を使います。Lua での計算も可能です。
3. **`Script/@Aul2Box_Shader.anm2`** — 12 個の `--hidemenu` セクション、76 シェーダー。全 44 Script2 ファイル合計 **432** インライン HLSL 5.0 シェーダー（**417** `ps_5_0` ＋ **15** `cs_5_0`、総計 **616** GPU シェーダー）、`fxc.exe /WX /Ges /O3` 全件 0 エラー・0 警告

```mermaid
flowchart LR
    subgraph ScriptCore["統一 Script2 コア (Script/)"]
        Lua["aul2box.lua<br/>B.common · 24 / B.api · 48"]
        Mod["aul2box_core.mod2<br/>C++20 / AVX2 221 関数"]
        Shd["@Aul2Box_Shader.anm2<br/>12 節 / 76 HLSL 5.0"]
    end

    subgraph UserScripts["43 ユーザー Script2 (157 選択項目)"]
        Pack["[Aul2Box_Pack]<br/>30 @Aul2Box_* (157 統合節)"]
        ExP["[ExEdit_Plus]<br/>5 @ExEdit_Plus (55 節)"]
        CompS["伴生スクリプト 8 本"]
    end

    subgraph NativeAux["10 ネイティブ .aux2 プラグイン (119 Lua 橋渡し / 184 DXBC)"]
        Gfx["GfxCore.aux2<br/>STBN 藍噪波 / GI / Bloom"]
        Perf["PerfOpt.aux2<br/>高速フィルタ / 監視 / VRAM 制御"]
        Audio["AudioKit.aux2<br/>AVX2 DSP / LUFS / BPM"]
        Mesh["Mesh3D.aux2<br/>4xMSAA PBR / 3D Depth"]
        Smart["SmartFX.aux2<br/>AI Depth / Normal / Matte"]
        Part["ParticleFX.aux2<br/>1M 粒子 / MLS-MPM / 雲火"]
        Comp["CompKit.aux2<br/>光流 RSMB / Z-Defocus / IBK"]
        Color["ColorIO.aux2<br/>ACES 2.0 / 示波器 / EXR"]
        TextV["TextVec.aux2<br/>SVG / Lottie / MTSDF"]
        Quick["QuickFX.aux2<br/>ランチャー / 255 プリセット / 統合制御"]
    end

    UserScripts --> Lua
    Lua --> Mod
    Lua --> Shd
    CompS --> NativeAux
    Gfx -->|STBN SRV| Comp
    Gfx -->|STBN SRV| Part
    Mesh -->|3D Depth SRV| Comp
    Mesh -->|3D Depth SRV| Part
    Smart -->|AI Depth & Matte SRV| Comp
    Smart -->|AI Depth SRV| Part
    Perf -.->|協調 VRAM 回収 & 計測バス| NativeAux
```

---

## ネイティブモジュールとゼロコピー GPU バス (v2.0)

x64 ネイティブバイナリ **11** 個（`.aux2` プラグイン 10 個 ＋ `aul2box_core.mod2`）が計 **340** 関数を公開します（コア 221、プラグイン 119）。 **616** GPU シェーダー = **432** HLSL + **184** DXBC.

Mesh3D は共有グループ内で条件を満たすオブジェクトを描画します。GfxCore はスクリプトから呼ぶ一部の標準効果とオフスクリーンの粒子描画を処理します。プロジェクトの実行、その他の標準効果、Lua 仮想マシンは AviUtl2 が管理します。

`NativeSrc/PublicSDK/aul2box_bus.hpp` · Depth / Normal / Matte / Flow / STBN / 3D LUT

| ファイル | スクリプトモジュール | 関数 | DXBC | 機能 |
|---|---|---:|---:|---|
| `Script/aul2box_core.mod2` | `aul2box_core` | 221 | 0 (AVX2/SSE2) | 3D PBR, BVH, AVX2, XPBD, 2D MLS-MPM, Shewchuk, DCT-II Poisson, Helmholtz, CDT, SVG, FFT, Canny, RANSAC, IK, A*, ORCA, WFC |
| `Plugin/GfxCore/GfxCore.aux2` | `GfxCore_GPU` | 24 | 18 | 2D Radiance Cascades GI・Jimenez 13-Tap Bloom・MacCormack 流体・JFA SDF・Kuwahara・7 波長色収差・AgX・3D LUT。**STBN 藍噪波 & `Aul2AovMeta` 供給** |
| `Plugin/PerfOpt/PerfOpt.aux2` | `PerfOpt` | 17 | 16 | **実 D3D11 GPU タイムスタンプ (`Aul2GpuTimerRing`) + DXGI `Trim()`**・Bus v2・高速フィルタ 6 種・1.2 KB GPU リダクション・監視ドック・タイムライン監査 |
| `Plugin/AudioKit/AudioKit.aux2` | `AudioKit_Bridge` | 7 | 1 | **8 バンド EQ**・**O(1) 4× True Peak リミッター**・**FFT 畳み込みリバーブ**・**スペクトル降噪**・**ライブ LUFS ドック & MIR バス (`AudioKit_GetLiveBus`)**・WSOLA・Undo 対応 BPM 自動化 |
| `Plugin/Mesh3D/Mesh3D.aux2` | `Mesh3D` | 12 | 44 | 4×MSAA PBR・**HDRI IBL**・**PCSS 軟影**・**Shadow Catcher**・**XeGTAO**・**512 ボーン / VMD / モーフ**（`.glb`/`.gltf`/`.obj`/`.pmd`/`.pmx`）。**3D Depth & Normal 供給** |
| `Plugin/SmartFX/SmartFX.aux2` | `SmartFX` | 10 | 21 | **ゼロコピー D3D11↔D3D12 DirectML**・**RVM** 動画マット・**RIFE** 補間・**SAM2** 分割・**LaMa** 消去修復・**4K タイル超解像**・Anime4K-v4・深度 3D 再照明。**Depth / Normal / Matte 供給** |
| `Plugin/ParticleFX/ParticleFX.aux2` | `ParticleFX` | 7 | 38 | **100 万基数ソート GPU 粒子 + 深度衝突**・**256² RGB ピクセル融解 2D MLS-MPM**・Nubis 3D 体積雲・体積炎煙・ゴッドレイ霧。**Depth & STBN 消費** |
| `Plugin/CompKit/CompKit.aux2` | `CompKit` | 14 | 34 | **McGuire タイル最大速度 RSMB**・**双方向光流補間**・**4 点平面トラッカー**・**マルチスプライン Roto**・**Depth-Peel Z-Defocus**・SVGF・IBK・光学フレア・SmartVector・ラプラシアン融合。**Flow 供給** |
| `Plugin/ColorIO/ColorIO.aux2` | `ColorIO` | 19 | 4 | **ACES 2.0**・**`.cube` 3D LUT**（`ColorIO_GetLut3DSRV`）・**OpenEXR ZIP 圧縮 & 多層 AOV**・10 Log IDT × 7 ODT・4 系統 LDS GPU ビデオスコープドック・無劣化 `.exr`/`.hdr`/`.pfm` |
| `Plugin/TextVec/TextVec.aux2` | `TextVec` | 9 | 8 | **SVG2 / Lottie v2**（4×MSAA HDR＋ドロップ対応）・**縦書き CJK**・**COLRv1**・**LRU アトラス**・DirectWrite 可変フォント・4ch 解析 MTSDF 文字・MG シェイプレイヤー |
| `Plugin/QuickFX/QuickFX.aux2` | — | 0 | 0 | **統合 QuickFX ランチャー＆コントロールセンタードック**（`Ctrl+Space` 4 言語・ピンイン曖昧検索、**255** プリセット即適用、プラグイン切替・表示ショートカット） |

---

## ハードウェア実測ベンチマーク（RTX 50 シリーズ） · 1920×1080 FP16

NVIDIA GeForce RTX 50 シリーズ · 32.0.16.2147 · MSVC 19.52 x64 Release · D3D11 FL 11_1 · Debug Layer ON

測定対象は単一の処理です。タイムライン再生や他のエフェクトとの合成、エンコードは含みません。ColorIO は 4 回の予熱と 32 回の測定で、単位は ms（P50 / P95）です。同期測定には読み戻しのための次の投入が含まれます。

| モジュールと負荷 | 解像度 / 規模 | 実測時間 | 測定範囲 |
|---|---|---:|---|
| `PerfOpt.aux2` FidelityFX CAS（18×18 LDS HDR） | 1920×1080 FP16 | 0.089 ms | 同期バッチ平均 (n=10) |
| `GfxCore.aux2` Jimenez 13-Tap 6-Mip Bloom | 1920×1080 FP16 | 0.206 ms | 同期バッチ平均 (n=10) |
| `Mesh3D.aux2` 4×MSAA PBR + 2048² 軟影 | 1920×1080 FP16 | 0.476 ms | 同期バッチ平均 (n=20) |
| `ColorIO.aux2` Scopes | 1920×1080 stride=1 | 0.0349 / 0.1607 ms | CPU 投入 |
| `ColorIO.aux2` Scopes | 1920×1080 stride=1 | 0.0695 / 0.1871 ms | GPU タイムスタンプ |
| `ColorIO.aux2` Scopes | 1920×1080 stride=1 | 0.2323 / 0.5885 ms | 同期読み戻し |
| `CompKit.aux2` Burt-Adelson 5 階層ラプラシアン融合 | 1920×1080 FP16 | 0.266 ms | 同期バッチ平均 (n=10) |
| `ParticleFX.aux2` GPU 粒子（262,144 粒子） | 1920×1080 FP16 | 0.388 ms | GPU タイムスタンプ平均 |
| `CompKit.aux2` 4 階層 GPU 光流 + RSMB | 1920×1080 FP16 | 0.501 ms | 同期バッチ平均 (n=8) |
| `ParticleFX.aux2` GPU 粒子（1,048,576 / 1M 粒子） | 1920×1080 FP16 | 0.865 ms | GPU タイムスタンプ平均 |
| `ParticleFX.aux2` GPU 2D MLS-MPM（65,536 Snow SVD 粒子） | 256×256 格子 / 1080p | 1.679 ms | GPU タイムスタンプ平均 |
| `ParticleFX.aux2` 3D 体積雲（48 ステップ） | 1920×1080 FP16 | 0.937 ms | GPU タイムスタンプ平均 |

---

## Script2 と言語パック

**43** ユーザースクリプト · **157** 選択項目 · **363** エフェクトキー · UTF-8

- `Script/[Aul2Box_Pack]/` — **30** / **157** (`.anm2` 19/126 · `.obj2` 8/19 · `.scn2` 1/1 · `.cam2` 1/7 · `.tra2` 1/4) · `--select` + `--group@` + `--hide@`
- `Script/[ExEdit_Plus]/` — **5** / **55** (`.anm2` 25 · `.obj2` 15 · `.cam2` 3 · `.scn2` 10 · `.tra2` 2) · 既存プロジェクト用
- プラグイン連携スクリプト 8 本 · `ColorIO_ACES`, `CompKit_ProFX`, `GfxCore_Render`, `Mesh3D_HardwarePBR`, `ParticleFX_GPU`, `PerfOpt_ProfilerHUD`, `SmartFX_NeuralFX`, `TextVec_Motion`
- 20 `.aul2` · 4 × 5 (`Default` 日本語 / 简体中文 / English / 한국어) · メニュー、設定、ドック、ツールチップは表示言語に従い、プロジェクトのキーは日本語のままです。

### 注目ワークフロー

- **[投影・材質レイヤー](Docs/zh-CN/PROJECTION_LAYERS.md)** は標準図形から波面・点群・球面材質・水中散乱を生成し、文字の重ね刷りや Mesh3D 法線の再ライティングも行えます。
- **万象パーティクル**は現在の画像を連続で放出します。元画像・線・面は初期状態で非表示です。「修飾の組合せ」で12種類の修飾を選べます。既存の外部修飾と粒子出力も引き続き読み込めます。
- **[寿命曲線モード](Docs/ja/PARTICLE_ANIMATION.md)**に火花の減速、煙の拡散、瞬間バースト、回転の反転を追加しました。「万象パーティクルの寿命と力」を直前に置くと、誕生・中間・消滅のサイズ、不透明度、速度、自転を調整できます。
- **[連携サンプル](Examples/Rigs/README.md)** · Compound Paths / Contact Cascade / Spatial Relay
- **空間効果場**は8種類の場を配信できます。同じスロットを選ぶと、直方体の移動に合わせて文字の各画や複製のタイミングをずらしたり、粒子の軌道を変えたりできます。
- **ゼロコピー GPU 輝度受け渡し＆統合ハーフトーン／多角マスクエンジン（`@Aul2Box_Mask.anm2`）**：任意レイヤーに `@輝度マップ保存` を適用して `cache:aul2_luma_1..16` へゼロコピー退避し、別レイヤーの統合 **`@ハーフトーン抜`**（8 形状 `fwidth` 解析ハーフトーン / 輝度マップ連動 5 形状多角モザイク抜 / 3〜16 頂点多角部分効果）や `@図形マスク` から直接 `t1` テクスチャとして参照可能。さらに `@高度合成`（48 種 HDR ブレンド＋透過バケツ塗り BFS＋市松透過＋色抽出）・`@特殊クリップ`（境界ノイズ暈含む）・`@筆跡マスク`・`@背景差分抜`・`@滑らか縁取` を完備。
- **統合 HDR GI・光学フレア/再照明・シネマ調色・レンズボケ/動感ブラー＆クロスレイヤバス**：`@2D間接光`（GfxCore Radiance Cascades GI＋JFA SDF＋2.5D GTAO）、`@光学フレア`（光学レンズフレア/アナモフィック/2.5D PBR 再照明＋虹彩/グロー再照明/プリズム光環）、`@シネマ調色`（AgX/GfxCore 映画ポスト/定番 RGB/単色デュオトーン/異方 Kuwahara・粒子）、`@レンズボケ`（薄レンズ/3D カメラ深度ボケ/チルトシフト/深度マップ/カスタム画像核）、`@動感ブラー`（方向/放射/回転/自動速度追従/片側）、`@画素3D展開`（6 面ボクセル/3D 破片散乱/レトロ 2.5D/多層押出）、共有 3D 多灯光源バス（`@3D光源` → `@3D材質光`）、クロスレイヤ連動群（`@レイヤ連動駆動`・`@座標レイアウト槽`・`@バス追従配置`・`@共有バッファ` 連番環緩/複製リンク・`@中点無視設定` → `@中点無視`）、視覚マルチベジェ軌道エディタ（`@ベジェ軌道` → `@ベジェ速度`）を搭載。
- **統合ランダムフィルタ・網点トゥーン・流体/XPBD/10 万粒子/SDF/MIR ＆パペット**：`@ランダムフィルタ`（2 閾値＋間隔統合エンジン、7 プリセットでランダムラスター・色ずれ・Twitch・自動鏡ランダム帯・ランダム明滅拡大・カスタム閾値・ランダム単色化を 1 本化）、`@質感トゥーン`（漫画トゥーン/CMYK 4 版印刷網点/単色網点/文字網点/透過図形置換）、`@パペット`（2〜12 ピン個別剛性/深度/バス槽紐付/境界固定 MLS）、`@光学波紋`（乱流ワープ・幾何渦統合）・`@流体反応`（2D 流体＆Gray-Scott）、`@2D剛体`（剛体＋XPBD 破砕/布/軟体）、`@10万粒子`（10 万 AVX2＋渦流/Boids/SPH＋SDF 衝突＋RMF 光帯）、`@3Dモデル`/`@基本3D立体`（DQ 捩じり環＋PBR＋SDF レイマーチ CSG＋二十六面体/立方体格子）、`@棒スペクトル`/`@3D立体波形`（84 帯 CQT/12 音クロマグラム/3D 波格子/球上音粒子）、`@色取得`（クロスレイヤー Oklab パレットバス）、7 節統合テキスト演出（`@Aul2Box_Text.anm2`：`@TA定番演出`・`@TA空間場`）＋日本語 IME・当て字打鍵変換（`@打鍵変換`）・文字別自在配置（`@自在文字配置`）・19 節図形/UI 生成群（`@Aul2Box_GFX.obj2`）を搭載。
- **2D MLS-MPM** · 液体・ゼリー・雪・流砂 · `@連続体MPM` / `@粒子化崩解` / `B.mpm` / `ParticleFX.aux2`

---

## インストール方法

[GitHub Releases](https://github.com/nsYW/Aul2Box/releases) からパッケージをダウンロードし、**解凍せずに `Aul2Box_v1.0.1.au2pkg.zip` を AviUtl2 のメインウィンドウへドラッグ＆ドロップ**してください。案内に従って確認し、AviUtl2 を再起動します。

| パッケージ | 収録内容 | 使い方 |
|---|---|---|
| **`Aul2Box_v1.0.1.au2pkg.zip`**（**本体インストーラー**） | 全 11 ネイティブバイナリ（10 `.aux2` プラグイン ＋ `aul2box_core.mod2`）＋ 全スクリプト＆19 `aul2_lib` モジュール（`aul2box.lua` / `aul2_sdk.lua` / `@Aul2Box_Shader.anm2` / 30 `[Aul2Box_Pack]` / 5 `[ExEdit_Plus]` / 8 連携スクリプト）＋ 全 20 四言語 `.aul2` パック ＋ 全 255 QuickFX プリセット ＋ `perfopt_cli.py` ＋ ユーザーマニュアル | AviUtl2 のウィンドウへドラッグ＆ドロップするだけで全機能を一括導入 |
| **`Aul2Box_Examples_v1.0.1.zip`**（**任意・作例集**） | 編集可能な 25 本の `.aup2` サンプルプロジェクト（`Examples/` ＋ `Examples/Rigs/`）、`Gallery.html`、プレビュー動画、SDK サンプル、`README*.md` | 任意のフォルダーに展開して `.aup2` を自由に閲覧（`C:\ProgramData\aviutl2\` を汚しません） |

> ソースから個別ビルドする場合は、`python Tools/package_au2pkg.py --tier perfopt` で PerfOpt 単体パッケージ（`Aul2Box_PerfOpt_v1.0.1.au2pkg.zip`）も生成できます。

### AviUtl2 データフォルダー

`aviutl2.exe` と同じ場所に `data\` があればそのフォルダーを使用し、なければ `C:\ProgramData\aviutl2\` を使用します。`Plugin` と `Script` のサブフォルダーは 1 階層までです。

---

## 実行時の分離と安全対策

- 公式 `aviutl2_sdk` の C ABI 経由で動作し、バイナリフック、メモリ書き換え、固定オフセットに依存しません。
- GPU プラグイン 8 種が `D3D11StateGuard` で描画状態を復元します。書き出し中は PerfOpt が監視を抑制します。
- `/MT /GS /sdl /guard:cf /CETCOMPAT` · ASLR / DEP · CPUID / AVX2 · 不正入力テスト 252/252 合格

---

## サンプル、LuaLS、ビルドと検証

```text
Aul2Box/
├── Examples/      *.aup2
├── Plugin/        *.aux2
├── Script/        aul2box.lua · aul2box_core.mod2 · @Aul2Box_Shader.anm2
├── Language/      *.aul2
├── Tools/         LuaLS/ · build_all.ps1 · verify_all.py · package_au2pkg.py
├── NativeSrc/     PublicSDK/ · Samples/
└── Docs/          zh-CN/ · en/ · ja/ · ko/
```

- **デモプロジェクト（`Examples/`）**：[`01_2D_MotionGraphics_Showcase.aup2`](Examples/01_2D_MotionGraphics_Showcase.aup2)・[`02_HDR_Cinema_Color_Lighting.aup2`](Examples/02_HDR_Cinema_Color_Lighting.aup2)・[`03_3D_Particles_Voxel_Audio.aup2`](Examples/03_3D_Particles_Voxel_Audio.aup2) を AviUtl2 でそのまま開いて動作を確認できます。 [使用例](Examples/README.md)
- **ゼロロックイン開発 SDK（`Script/aul2_sdk.lua`）**：`local ok, aul2 = pcall(require, "aul2_sdk"); local obj = ok and aul2.wrap(obj) or obj`（任意で `{ accelerate = true }`）だけで、標準 `obj.*` に高速フィルタ・一括描画・3D カメラ/光源・音声・フレーム共有と `aul2.math`/`aul2.engine` を非侵襲追加し、未導入環境では自動フォールバックします（[API リファレンス](Docs/ja/API_REFERENCE.md)）。
- **VS Code LuaLS 補完（`Tools/LuaLS/`）**：ルート `.luarc.json` が設定済みのため、VS Code で開くだけで `obj.*`・`B.*`・`aul2box_core`・全 9 `.aux2` の補完と型検査が動作します。

```powershell
.\Tools\build_all.ps1 -RunTests
python Tools/verify_all.py --warp --require-luajit
python Tools/test_compat.py
python Tools/au2_sync_check.py
python Tools/perfopt_cli.py audit-scripts "Script"
python Tools/perfopt_cli.py audit-binaries "Plugin"
```

---

## ドキュメント

- [ユーザーマニュアル](Docs/ja/USER_MANUAL.md)
- [API リファレンス](Docs/ja/API_REFERENCE.md)
- [スクリプト開発・最適化ガイド](Docs/ja/SCRIPT_AUTHORING_GUIDE.md)
- [MIT License](LICENSE)

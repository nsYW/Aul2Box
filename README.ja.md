[English](README.md) | [简体中文](README.zh-CN.md) | [日本語](README.ja.md) | [한국어](README.ko.md) | [GitHub リポジトリ](https://github.com/nsYW/Aul2Box) | [Releases](https://github.com/nsYW/Aul2Box/releases) | [Issues](https://github.com/nsYW/Aul2Box/issues)

# Aul2Box v2.0.0 — AviUtl2 統合ネイティブプラグイン・Script2・GPU シェーダーツールボックス

**Aul2Box** は、**AviUtl ExEdit2（AviUtl2 / 拡張編集2・x64 / LuaJIT 2.1 / Direct3D 11 FP16 プレマルチプライド リニア HDR）** のためにゼロから統合設計・完全再実装された、ネイティブ `.aux2` プラグイン群・C++20/AVX2 コアモジュール・統一 LuaJIT ライブラリ・HLSL 5.0 シェーダーライブラリ・全 48 本の Script2 スクリプト群からなるオールインワン映像制作スイートです。

すべてのネイティブバイナリ（計 10 モジュール）は公式 `aviutl2_sdk` の C ABI のみに厳格準拠してビルドされており、**バイナリフック完全ゼロ・メモリパッチゼロ・静的 `/MT` ランタイム・Windows システム DLL のみ依存・`RequiredVersion() == 2003500`** を達成。AviUtl2 の高頻度アップデートおよびサードパーティ製入出力・フィルタプラグインと安全に共存できます。

> **日本語がネイティブ基準言語です**：`Script\[Aul2Box_Pack]\` 配下の **全 26 ファイル・200 個の `@Aul2Box_*` サブスクリプト** は、AviUtl2 の標準インスペクタ幅で見切れず一目で把握できる **2〜7 文字の簡潔な日本語ラベル** をネイティブ既定言語（`Default`）として設計しています。追加翻訳の適用なしでもそのまま最も快適に操作でき、さらに全 20 ファイルの 4 言語 `.aul2` パック（`Default` / `English` / `简体中文` / `한국어` × 5 種）によりツールチップ・プラグイン UI・ドッキングパネルまで自動ローカライズされます。

---

## 主要ハイライト

| 項目 | 検証済み実測値・仕様 |
|---|---|
| **ネイティブ x64 バイナリ** | **10 モジュール**（`aul2box_core.mod2` + 9 `.aux2` プラグイン）、計 **253** スクリプトエクスポート・**97** 事前コンパイル済み DXBC シェーダー |
| **セキュリティ・ABI 堅牢性** | `/MT` 静的リンク・CFG・CETCOMPAT・ASLR・DEP 10/10 適用、フック 0 件、悪意入力ファズ **252/252 PASS**（クラッシュ 0・D3D11 Debug 警告 0・COM リーク 0） |
| **統一 Script2 コア** | `Script\aul2box.lua`（18 セクション・232 トップレベルシンボル、新搭載 `B.bus` / `B.caps` / `B.harmony` / `B.utf8` / `B.time` / `B.poly`）＋ `@Aul2Box_Shader.anm2`（10 節・53 HLSL 5.0 シェーダー） |
| **ユーザー Script2 スイート** | **48 ファイル / 272 選択可能項目**（`[Aul2Box_Pack]` 26 ファイル・200 節 ＋ `[Aul2Box_FX]` 10 本 ＋ `[ExEdit_Plus]` 5 ファイル・55 節 ＋ プラグイン伴生 7 本） |
| **厳格 HLSL 5.0 準拠** | 全 49 Script2 ファイル合計 **268** インライン HLSL 5.0 シェーダー、`fxc.exe /WX /Ges /O3`（`0x00048800`）全件 0 エラー・0 警告、FP16 プレマルチプライドアルファ＆IEEE-754 有限値ガード完備 |
| **クロスプラグイン共有 VRAM バス** | `NativeSrc\PublicSDK\aul2box_bus.hpp`（Header-Only、`GetModuleHandleW` 動的発見・`ScopedSrvRef` 所有権管理）により、同一 `ID3D11Device` 上で Depth / Normal / Matte / Flow / STBN を **0 バイト PCIe コピー** で直接連携 |

### 注目ワークフロー

- **16 セクション積載式パーティクルパイプライン（`@Aul2Box_Particle.anm2`）**：`@粒子本体` で `待機合成` を有効化し、12 種の修飾器（`@発生パス`・`@寿命と表裏`・`@回転と向`・`@風と乱流`・`@集結と引力`・`@衝突バウンド`・`@変色と音`・`@軌跡と線`・`@粒子分裂`・`@粒子素材`・`@粒子衛星`・`@粒子時間場`）を自在に積み重ね、末尾の `@粒子出力` で深度ソート一括描画（`B.bus.particle_pipe` 連携）。さらに `@粒子化崩解` ではピクセル爆散・Voronoi 硝子砕散・2D MLS-MPM 4 材質連続体崩解まで 1 本で完結。
- **ゼロコピー GPU 輝度受け渡し＆8 形状解析ハーフトーン（`@Aul2Box_Mask.anm2`）**：任意レイヤーに `@輝度マップ保存` を適用して `cache:aul2_luma_1..16` へゼロコピー退避し、別レイヤーの `@ハーフトーン抜`（`円` / `四角` / `菱形` / `六角` / `三角` / `線網` / `十字` / `星` の解析 `fwidth` 8 形状）・`@図形マスク`・`@多角モザ抜` から直接 `t1` テクスチャとして参照可能。さらに `@特殊クリップ`・`@多角部分効果`・`@筆跡マスク`・`@背景差分抜`・`@滑らか縁取` を完備。
- **画素 3D 展開・光学フレア・共有 3D 光源バス＆視覚ベジェ軌道**：`@画素3D展開`（HSLAUVWR 駆動 6 形状モーフィング・照明・プレクサス）、`@光学フレア`（100% プロシージャル多要素 HDR レンズフレア）、共有 3D 多灯光源バス（`@3D光源` → `@3D材質光`）、軌道速度自動ブラー＆3D カメラ DOF（`@自動ブラー`・`@深度ボケ`）、視覚マルチベジェ軌道エディタ（`@ベジェ軌道` → `@ベジェ速度`）で旧 AviUtl1 の主要 1,277 監査スクリプト表現を全面カバー。
- **超シンプル 6 コントロール・パペットピン変形＆クリーン帯変形**：`@Aul2Box_Lens.anm2 :: @パペット`（2〜12 ピン剛性・深度ソート対応 MLS）と `@Aul2Box_Stylize.anm2 :: @ランダム帯`（自動ミラー黒縁ゼロ）、`@Aul2Box_PixelCloud.anm2 :: @色取得`（クロスレイヤー Oklab パレットバス）、および 10 節テキスト演出（`@Aul2Box_Text.anm2`）＋日本語 IME 打鍵変換（`@打鍵変換`）・19 節図形/UI 生成群（`@Aul2Box_GFX.obj2`）を搭載。
- **CPU AVX2 ＆ GPU Compute 両対応の 2D MLS-MPM 4 材質連続体**：液体・ゼリー・雪粘土・流砂の 4 材質を、`@Aul2Box_Sim.obj2 :: @連続体MPM`・`@Aul2Box_Particle.anm2 :: @粒子化崩解`・`aul2box.lua` (`B.mpm`) および `ParticleFX.aux2`（RTX 5090 で 65,536 粒子 **676 FPS**）でシームレスに扱えます。

---

## 統合アーキテクチャ

```mermaid
flowchart LR
    subgraph ScriptCore["統一 Script2 コア (Script/)"]
        Lua["aul2box.lua<br/>LuaJIT 2.1 数学・色彩・B.opt・B.bus"]
        Mod["aul2box_core.mod2<br/>C++20 / AVX2 183 関数"]
        Shd["@Aul2Box_Shader.anm2<br/>10 節 / 53 HLSL 5.0"]
    end

    subgraph UserScripts["48 ユーザー Script2 (272 選択項目)"]
        Pack["[Aul2Box_Pack]<br/>26 @Aul2Box_* (200 節)"]
        FX["[Aul2Box_FX]<br/>10 HDR / GPU / 物理"]
        ExP["[ExEdit_Plus]<br/>5 @ExEdit_Plus (55 節)"]
        CompS["伴生スクリプト 7 本"]
    end

    subgraph NativeAux["9 ネイティブ .aux2 プラグイン (70 Lua 橋渡し / 97 DXBC)"]
        Gfx["GfxCore.aux2<br/>STBN 藍噪波 / GI / Bloom"]
        Perf["PerfOpt.aux2<br/>高速フィルタ / 監視 / VRAM 制御"]
        Audio["AudioKit.aux2<br/>AVX2 DSP / LUFS / BPM"]
        Mesh["Mesh3D.aux2<br/>4xMSAA PBR / 3D Depth"]
        Smart["SmartFX.aux2<br/>AI Depth / Normal / Matte"]
        Part["ParticleFX.aux2<br/>1M 粒子 / MLS-MPM / 雲火"]
        Comp["CompKit.aux2<br/>光流 RSMB / Z-Defocus / IBK"]
        Color["ColorIO.aux2<br/>ACES 2.0 / 示波器 / EXR"]
        TextV["TextVec.aux2<br/>SVG / Lottie / MTSDF"]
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

## クイックインストール

### 1. AviUtl2 データディレクトリ（`%AppData%`）

| 運用モード | 判定条件 | プラグイン・スクリプト配置先 |
|---|---|---|
| **通常インストール版（既定）** | `aviutl2.exe` と同じフォルダに `data\` が**存在しない** | `C:\ProgramData\aviutl2\`（配下に `Plugin\`・`Script\`・`Language\` 等） |
| **ポータブル版** | `aviutl2.exe` と同じフォルダに `data\` が**存在する** | `<aviutl2.exe のフォルダ>\data\` |

> AviUtl2 は `Plugin\`・`Script\` の **ルート直下および第 1 階層サブフォルダまで** を自動スキャンします。手動コピー時にフォルダを二重にネストしないようご注意ください。

### 2. 4 種類の `.au2pkg.zip` パッケージ（ドラッグ＆ドロップ導入）

[GitHub Releases](https://github.com/nsYW/Aul2Box/releases) から用途に応じた `.au2pkg.zip` をダウンロードし、**AviUtl2 のメインウィンドウへ直接ドラッグ＆ドロップ**し、確認ダイアログで承認して AviUtl2 を再起動するだけで導入・上書き更新が完了します（全パッケージ `uninstallSubFolderFile=1` 準拠）。

| パッケージ | 主な収録内容 | おすすめの用途 |
|---|---|---|
| **`Aul2Box_Complete_v2.0.0.au2pkg.zip`**（**推奨**） | 全 9 `.aux2` ＋ `aul2box_core.mod2` ＋ `aul2box.lua` ＋ `@Aul2Box_Shader.anm2` ＋ 全 48 ユーザー Script2（272 項目）＋ 全 20 言語 `.aul2` ＋ `perfopt_cli.py` ＋ ドキュメント | 迷ったらこれ一択。全プラグインと全 272 スクリプト、クロスプラグイン VRAM バスが即座に動作 |
| **`Aul2Box_Core_v2.0.0.au2pkg.zip`** | `GfxCore.aux2` ＋ コア 3 点 ＋ `[Aul2Box_Pack]`（26 ファイル・200 節）＋ `[Aul2Box_FX]`（10 本）＋ `[ExEdit_Plus]`（5 ファイル・55 節）＋ 言語パック | スクリプト中心で編集し、コア GPU エンジンだけ軽量導入したいユーザー向け |
| **`Aul2Box_Studio_v2.0.0.au2pkg.zip`** | 全 9 `.aux2` ＋ コア 3 点 ＋ プラグイン伴生スクリプト 7 本 ＋ 言語パック | 3D PBR / AI / 光流 / ACES 2.0 / SVG・Lottie / 音声 DSP 等のネイティブ機能を中心に使い、スクリプト一覧を最小限に保ちたい上級者向け |
| **`Aul2Box_PerfOpt_v2.0.0.au2pkg.zip`** | `PerfOpt.aux2` ＋ `aul2box.lua` ＋ `PerfOpt_ProfilerHUD.anm2` ＋ `perfopt_cli.py` ＋ 言語パック | ゼロフック高速代替フィルタ、リアルタイム監視ドック、スクリプト静的監査のみ導入したい場合 |

### 3. 安定稼働・クリーン共存アーキテクチャ

1. **バイナリフック完全ゼロ**：Detours やメモリ改変、ハードコードオフセットを一切使用せず、AviUtl2 の頻繁なアップデートにも影響を受けません。
2. **静的 `/MT` CRT**：外部 `vcruntime140.dll` 等への依存がなく、他プラグインとのランタイム競合を根絶。
3. **完全な `D3D11StateGuard`**：全 8 GPU プラグインが `proc_video` 前後で IA/VS/PS/CS/RS/OM ステートを完全保存・復元し、`ClearState()` を呼ばないため、宿主の ROV OIT や他の GPU フィルタパイプラインを破損しません。
4. **出力時の協調譲歩**：書き出し中（`is_saving == true`）は `PerfOpt` がバックグラウンド事前キャッシュを自動一時停止し、出力エンコード処理と VRAM/CPU 帯域を取り合いません。

---

## コンポーネント一覧

### 9 つのネイティブ `.aux2` プラグイン

| # | プラグイン | Lua モジュール名 | DXBC | 主な機能とバス連携 |
|---|---|---|---:|---|
| 1 | `Plugin\GfxCore\GfxCore.aux2` | `GfxCore_GPU` | 11 | 2D Radiance Cascades GI・Jimenez 13-Tap Bloom・MacCormack 流体・JFA SDF・Kuwahara・7 波長色収差・AgX・3D LUT。**STBN 64×64×16 藍噪波をバス供給** |
| 2 | `Plugin\PerfOpt\PerfOpt.aux2` | `PerfOpt` | 16 | 高速代替フィルタ 6 種（Blur/Glow/Outline/Anime4K-CAS/Oklab Key/Noise）・1.2 KB 極小 GPU リダクション・リアルタイム監視ドック・タイムライン監査。**協調 VRAM 回収・計測バス中枢** |
| 3 | `Plugin\AudioKit\AudioKit.aux2` | `AudioKit_Bridge` | 0 (AVX2) | 6 バンド EQ・3 バンド LR4 コンプ＆BS.1770-4 LUFS・8ch Hadamard FDN リバーブ・WSOLA 変調/ボーカル抽出・WAV BPM/ビート検出＆Undo 対応自動マーカー/中間点配置 |
| 4 | `Plugin\Mesh3D\Mesh3D.aux2` | `Mesh3D` | 6 | ハードウェア D3D11 4×MSAA PBR（`.glb`/`.gltf`/`.obj`/`.pmd`/`.pmx` + 5 形状）・2048² PCF 軟影・薄膜干渉・双四元数スキニング・カメラ制御同期。**3D Depth をバス供給** |
| 5 | `Plugin\SmartFX\SmartFX.aux2` | `SmartFX` | 15 | 完全ローカル GPU AI（Anime4K-v4・単眼深度＆3D 再照明・ガイドフィルタ前景マット・Joint NLM 降噪、任意 `.onnx`/DirectML 対応）。**Depth / Normal / Matte をバス供給** |
| 6 | `Plugin\ParticleFX\ParticleFX.aux2` | `ParticleFX` | 14 | GPU 100 万粒子・GPU 2D MLS-MPM 4 材質連続体（65K+）・Nubis 3D 体積雲・黒体放射体積炎煙・深度対応ゴッドレイ霧。**Depth & STBN 消費** |
| 7 | `Plugin\CompKit\CompKit.aux2` | `CompKit` | 24 | 4 階層 GPU 双方向光流（RSMB / 補間 / Datamosh / SVGF / 平面手ぶれ補正 / SmartVector）・IBK キーヤー・対話ベジェ Roto・HDR 光学フレア・Z-Defocus・ラプラシアン融合。**Flow 供給、Depth/Matte/STBN 消費** |
| 8 | `Plugin\ColorIO\ColorIO.aux2` | `ColorIO` | 3 | ACES 2.0 ＆ 10 種シネマ Log IDT × 7 種 ODT・Bradford WB・6 扇区カーブ・4 系統 LDS GPU ビデオスコープドック・ネイティブ `.exr`/`.hdr`/`.pfm` 無劣化 FP16 入出力 |
| 9 | `Plugin\TextVec\TextVec.aux2` | `TextVec` | 8 | 依存ゼロ SVG/Lottie `.json`（タイムラインへ直接ドロップ対応）・DirectWrite 可変フォント＆COLR 絵文字・4ch 解析 MTSDF 文字・MG シェイプレイヤー（4×MSAA HDR） |

### 48 本のユーザー Script2 スクリプト群（計 272 選択項目）

- **`Script\[Aul2Box_Pack]\`（26 ファイル・200 `@Section` サブスクリプト）**：アニメーション効果 16 ファイル（147 節）・カスタムオブジェクト 7 ファイル（39 節）・シーンチェンジ 1 ファイル（6 節）・カメラ制御 1 ファイル（4 節）・トラックバー移動方法 1 ファイル（4 節）。すべて日本語ベースで 2〜7 文字の端的なラベル設計。
- **`Script\[Aul2Box_FX]\`（10 ファイル）**：HDR 2D GI・2.5D PBR 再照明・MacCormack 流体＆Gray-Scott・XPBD 物理・湍流ワープ・シネマ後期・84 音階 CQT MIR・3D PBR・10 万 AVX2 粒子・3D SDF レイマーチング。
- **`Script\[ExEdit_Plus]\`（5 ファイル・55 サブスクリプト）**：旧拡張編集の定番アニメーション 25 種・カスタムオブジェクト 15 種・カメラ制御 3 種・シーンチェンジ 10 種・トラックバー移動 2 種を AviUtl2 原生精度で再構成。
- **ネイティブ伴生スクリプト（7 ファイル）**：`[ColorIO]`・`[CompKit]`・`[Mesh3D]`・`[ParticleFX]`・`[PerfOpt]`・`[SmartFX]`・`[TextVec]` からゼロコピー `::Dispatch` 経由で GPU プラグインを直接駆動（未導入時は自動で HLSL フォールバック）。

---

## ハードウェア実測ベンチマーク（RTX 5090）

測定環境：**NVIDIA GeForce RTX 5090 / 24 スレッド x64**（Hardware D3D11 Feature Level `11_1`、`D3D11_CREATE_DEVICE_DEBUG` 有効）。

| モジュールと負荷 | 解像度 / 規模 | 実測時間 | 等価フレームレート / 精度指標 |
|---|---|---:|---|
| `PerfOpt.aux2` FidelityFX CAS（18×18 LDS HDR） | 1920×1080 FP16 | **0.070 ms/frame** | >14,000 FPS、0 NaN/Inf |
| `GfxCore.aux2` Jimenez 13-Tap 6-Mip Bloom | 1920×1080 FP16 | **0.150 ms/frame** | ~6,667 FPS、0 NaN/Inf |
| `Mesh3D.aux2` 4×MSAA PBR + 2048² 軟影 | 1920×1080 FP16 | **0.154 ms/frame** | **6,499 FPS**（CPU 134 ms 比 ~871× 高速化） |
| `ColorIO.aux2` 4 系統 LDS GPU スコープ（116 KB 読戻し込） | 1920×1080 stride=1 | **0.220 ms/frame** | 4,545 FPS（全 2,073,600 px 統計） |
| `CompKit.aux2` Burt-Adelson 5 階層ラプラシアン融合 | 1920×1080 FP16 | **0.309 ms/frame** | **3,240 FPS** |
| `SmartFX.aux2` 単眼深度 + MS-GGX + WRS 再照明 | 1920×1080 FP16 | **0.341 ms/frame** | **2,936 FPS** |
| `ParticleFX.aux2` GPU 粒子（262,144 粒子） | 1920×1080 FP16 | **0.481 ms/frame** | **2,079 FPS** |
| `CompKit.aux2` 4 階層 GPU 光流 + RSMB | 1920×1080 FP16 | **0.572 ms/frame** | **1,750 FPS** |
| `ParticleFX.aux2` GPU 粒子（1,048,576 / 1M 粒子） | 1920×1080 FP16 | **1.016 ms/frame** | **984 FPS**、0 NaN/Inf |
| `ParticleFX.aux2` GPU 2D MLS-MPM（65,536 Snow SVD 粒子） | 128×128 格子 / 1080p | **1.479 ms/frame** | **676 FPS**、0 NaN/Inf |
| `ParticleFX.aux2` 3D 体積雲（48 ステップ） | 1920×1080 FP16 | **3.449 ms/frame** | 290 FPS |
| `aul2box_core.mod2` Screened Poisson 厳密 2D DCT-II | 64×64 / 97×63 | **0.339 ms / 0.832 ms** | シームレス誤差 `0` |
| `aul2box_core.mod2` 3D PGA モーター AVX2 一括変換 | 10,000 点 | **0.600 ms** | 等長誤差 `2.9e-6` |
| `aul2box_core.mod2` CPU 2D MLS-MPM（AVX2） | 16,380 粒子 × 8 亜歩 | **13.08 ms/frame** | コア単体テスト 63/63 合格 |
| `AudioKit.aux2` DSP + ビート MIR（AVX2） | 48 kHz ステレオ | リアルタイム 0 ドロップ | BS.1770-4 `-19.993 LUFS`（目標 `-20.0`）、LR4 リップル `< 0.028 dB`、120 BPM 誤差 `0` フレーム |

---

## ドキュメント案内

| ドキュメント | 内容 |
|---|---|
| **[ユーザーマニュアル (`Docs/ja/USER_MANUAL.md`)](Docs/ja/USER_MANUAL.md)** | 導入手順（通常版/ポータブル版・4 種パッケージ）・安定共存設計・9 `.aux2` プラグインと `aul2box_bus` 連携・**全 26 `@Aul2Box_*`（200 節）＋ 10 `[Aul2Box_FX]` ＋ 5 `[ExEdit_Plus]`（55 節）＋ 7 伴生スクリプト（計 272 項目）完全カタログ**・チューニングとトラブルシューティング |
| **[旧 AviUtl1 移行・逆引きガイド (`Docs/ja/CLASSIC_MIGRATION_GUIDE.md`)](Docs/ja/CLASSIC_MIGRATION_GUIDE.md)** | 監査済み **1,277 件のクラシック AviUtl1 スクリプト**を 13 の視覚カテゴリと作者別パックから瞬時に該当 Aul2Box サブスクリプトへ逆引きできる移行リファレンス |
| **[API リファレンス (`Docs/ja/API_REFERENCE.md`)](Docs/ja/API_REFERENCE.md)** | `require("aul2box")` 全関数（`B.opt` / `B.pga` / `B.mpm` / `B.bus` / `B.caps` / `B.harmony` / `B.utf8` / `B.time` / `B.poly` 含む）・`aul2box_core.mod2` 全 183 関数・`@Aul2Box_Shader.anm2` 全 53 HLSL シェーダー＆`cbuffer` 配置・全 70 `.aux2` エクスポート＆`aul2box_bus.hpp` C++ SDK |
| **[Script2 開発・最適化ガイド (`Docs/ja/SCRIPT_AUTHORING_GUIDE.md`)](Docs/ja/SCRIPT_AUTHORING_GUIDE.md)** | 5 大スクリプト形式とヘッダー指令一覧・実機検証済みの 7 大落とし穴対策・`perfopt_cli.py`＆`au2kit.py` 検証パイプライン・`luaJIT.dll` 検証済み実践テンプレート 6 本 |
| **[GitHub リポジトリ (`nsYW/Aul2Box`)](https://github.com/nsYW/Aul2Box)** | ソースコード・[Releases 配布ページ](https://github.com/nsYW/Aul2Box/releases)・[Issues バグ報告／要望](https://github.com/nsYW/Aul2Box/issues)・[MIT ライセンス](LICENSE) |

---

## リポジトリ構成と開発ツール

```text
_Aul2Box_AviUtl2/
├── Aul2Box_{Complete,Core,Studio,PerfOpt}_v2.0.0.au2pkg.zip  # 4 段階ドラッグ＆ドロップ導入パッケージ
├── Plugin/          # 9 ネイティブ x64 .aux2 プラグイン（事前コンパイル DXBC 97 本）
├── Script/          # aul2box.lua / aul2box_core.mod2 / @Aul2Box_Shader.anm2 / 48 ユーザー Script2
├── Language/        # Default / English / 简体中文 / 한국어 差分言語パック (.aul2)
├── Tools/           # perfopt_cli.py（Script2 / HLSL / PE 静的監査・安全自動修正 CLI）
├── NativeSrc/       # 全 10 モジュール C++20 ソース・build_all.bat・PublicSDK/aul2box_bus.hpp
└── Docs/            # 多言語マニュアル・API リファレンス・開発ガイド
```

- **ネイティブビルド**：Visual Studio x64 開発者コマンドプロンプトで `NativeSrc\build_all.bat` を実行すると、全 10 バイナリを `/std:c++20 /O2 /MT /GS /sdl /guard:cf /CETCOMPAT` で再構築できます。
- **オフライン監査**：`python Tools\perfopt_cli.py audit-scripts Script` / `audit-binaries Plugin` / `report . -o report.md` により、LuaJIT GC・NYI・NaN 防護・HLSL `/WX /Ges /O3`・PE セキュリティ属性を一括点検できます。
- **AviUtl1 保持版（`_Aul2Box_AviUtl1\`）**：同階層に配置されている AviUtl 1.10 / ExEdit 0.92（32-bit / Lua 5.1 / CP932）向けの最適化・修正版とは完全に分離されています。AviUtl2 のデータフォルダには混在させないでください。

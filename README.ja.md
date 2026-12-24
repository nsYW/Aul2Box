[English](README.md) | [简体中文](README.zh-CN.md) | [日本語](README.ja.md) | [한국어](README.ko.md) | [GitHub リポジトリ](https://github.com/nsYW/Aul2Box) | [Releases](https://github.com/nsYW/Aul2Box/releases) | [Issues](https://github.com/nsYW/Aul2Box/issues)

# Aul2Box — AviUtl2 統合ネイティブプラグイン・Script2・GPU シェーダーツールボックス

[![Platform](https://img.shields.io/badge/Platform-Windows%20x64-0078D6?style=flat-square)](https://github.com/nsYW/Aul2Box)
[![AviUtl2](https://img.shields.io/badge/AviUtl2-v2.00%20beta35%2B-6C5CE7?style=flat-square)](https://github.com/nsYW/Aul2Box/releases)
[![Native](https://img.shields.io/badge/C%2B%2B20%20%7C%20AVX2%20%7C%20D3D11%20FP16-289%20Exports%20%2F%20462%20GPU%20Shaders-00B894?style=flat-square)](Docs/ja/API_REFERENCE.md)
[![License: MIT](https://img.shields.io/badge/License-MIT-FDCB6E?style=flat-square)](LICENSE)

**Aul2Box** は、**AviUtl ExEdit2（AviUtl2 / 拡張編集2・x64 / LuaJIT 2.1 / Direct3D 11 FP16 プレマルチプライド リニア HDR）** のためにゼロから統合設計・完全再実装された、ネイティブ `.aux2` プラグイン群・C++20/AVX2 コアモジュール・統一 LuaJIT ライブラリ・HLSL 5.0 シェーダーライブラリ・全 38 本のユーザー Script2 スクリプト群（計 **257** 選択項目）からなるオールインワン映像制作スイートです。

すべてのネイティブバイナリ（計 10 モジュール）は公式 `aviutl2_sdk` の C ABI のみに厳格準拠してビルドされており、**バイナリフック完全ゼロ・メモリパッチゼロ・静的 `/MT` ランタイム・Windows システム DLL のみ依存・`RequiredVersion() == 2003500`** を達成。AviUtl2 の高頻度アップデートおよびサードパーティ製入出力・フィルタプラグインと安全に共存できます。

> **日本語がネイティブ基準言語です**：`Script\[Aul2Box_Pack]\` 配下の **全 26 ファイル・195 個の「コアエンジン＋プリセット」統合 `@Aul2Box_*` サブスクリプト** は、`--select`＋`--group@`＋`--hide@` 動的 UI により不要項目を自動収納しつつ、AviUtl2 の標準インスペクタ幅で見切れず一目で把握できる **2〜7 文字の簡潔な日本語ラベル** をネイティブ既定言語（`Default`）として設計しています。追加翻訳の適用なしでもそのまま最も快適に操作でき、さらに全 20 ファイルの 4 言語 `.aul2` パック（`Default` / `English` / `简体中文` / `한국어` × 5 種）によりツールチップ・プラグイン UI・ドッキングパネルまで自動ローカライズされます。

---

## ビジュアルショーケース（実機 GPU レンダリング）

Aul2Box ネイティブ D3D11 FP16 ＆ HLSL 5.0 パイプラインで直接生成した実レンダリング出力です：

| 2D 解析 SDF・CSG・Mixbox 分光顔料混色 | HDR 2D Radiance Cascades GI ＆ ACES 2.0 シネマ調色 |
| :---: | :---: |
| ![2D SDF・CSG・Mixbox ショーケース](Docs/assets/showcase_2d_sdf_jigsaw.png) | ![HDR GI ＆ ACES 2.0 ショーケース](Docs/assets/showcase_hdr_cinema_gi.png) |
| **ハードウェア 4×MSAA 3D PBR ＋ 100 万基数ソート GPU 粒子** | **4 系統 LDS GPU ビデオスコープ ＆ ライブ音声 MIR / LUFS** |
| ![3D PBR ＆ GPU 粒子ショーケース](Docs/assets/showcase_3d_pbr_particles.png) | ![GPU スコープ ＆ 音声 MIR ショーケース](Docs/assets/showcase_scopes_audio.png) |

---

## 主要ハイライト

| 項目 | 検証済み実測値・仕様 |
|---|---|
| **ネイティブ x64 バイナリ** | **10 モジュール**（`aul2box_core.mod2` + 9 `.aux2` プラグイン）、計 **289** スクリプトエクスポート（`211` + `78`）・**131** 事前コンパイル済み DXBC シェーダー |
| **セキュリティ・ABI 堅牢性** | `/MT` 静的リンク・CFG・CETCOMPAT・ASLR・DEP 10/10 適用、フック 0 件、悪意入力ファズ **252/252 PASS**（クラッシュ 0・D3D11 Debug 警告 0・COM リーク 0） |
| **統一 Script2 コア** | `Script/aul2box.lua`（**25 セクション・269 トップレベルシンボル**：`B.vec2` / `B.mat2d` / `B.mat3` / `B.aabb2`・`B.obb2`・`B.rect` / `B.bezier2` / `B.hobby_curve` / 36 `B.sdf` / `B.mixbox` / `B.oklch_gamut_clip` / `B.blend2d` / `B.layout2d` / `B.geom2d_extra` / `B.phys2d` 新搭載）＋ `@Aul2Box_Shader.anm2`（**11 節・58 HLSL 5.0**、`@SDF_IQ2D` 含む） |
| **ユーザー Script2 スイート** | **38 ファイル / 257 選択可能項目**（全 39 Script2・**268** 効果キー：`[Aul2Box_Pack]` 26 ファイル・195 統合プリセット節 ＋ `[ExEdit_Plus]` 5 ファイル・55 節 ＋ プラグイン伴生 7 本） |
| **厳格 HLSL 5.0 準拠** | 全 39 Script2 ファイル合計 **331** インライン HLSL 5.0 シェーダー（**326** `ps_5_0` ＋ **5** `cs_5_0`、総計 **462** GPU シェーダー）、`fxc.exe /WX /Ges /O3` 全件 0 エラー・0 警告 |
| **クロスプラグイン共有バス v2.0** | `NativeSrc/PublicSDK/aul2box_bus.hpp` v2.0 ＆ `d3d11_state_guard.hpp` により Depth / Normal / Matte / Flow / STBN / 3D LUT・`Aul2AovMeta`・`Aul2AudioLiveBus`・非ブロッキング `Aul2GpuTimerRing` を **0 バイト PCIe コピー** で連携 |

### 注目ワークフロー

- **16 セクション積載式パーティクルパイプライン（`@Aul2Box_Particle.anm2`）**：`@粒子本体`（個別ばらつき対応）で `待機合成` を有効化し、12 種の修飾器（`@発生パス`・`@寿命と表裏`・`@回転と向`・`@風と乱流`・`@集結と引力`・`@衝突バウンド`・`@変色と音`・`@軌跡と線`・`@粒子分裂`・`@粒子素材`［動画素材含む］・`@粒子衛星`・`@粒子時間場`）を自在に積み重ね、末尾の `@粒子出力`（全 18 種サブアニメ＋`_G._AUL2_BUS.particle_hooks` カスタム Hook `po_hook_id`）で深度ソート一括描画（`B.bus.particle_pipe` 連携）。さらに `@粒子化崩解` ではピクセル爆散・Voronoi 硝子砕散・2D MLS-MPM 4 材質連続体崩解まで 1 本で完結。
- **ゼロコピー GPU 輝度受け渡し＆統合ハーフトーン／多角マスクエンジン（`@Aul2Box_Mask.anm2`）**：任意レイヤーに `@輝度マップ保存` を適用して `cache:aul2_luma_1..16` へゼロコピー退避し、別レイヤーの統合 **`@ハーフトーン抜`**（8 形状 `fwidth` 解析ハーフトーン / 輝度マップ連動 5 形状多角モザイク抜 / 3〜16 頂点多角部分効果）や `@図形マスク` から直接 `t1` テクスチャとして参照可能。さらに `@高度合成`（48 種 HDR ブレンド＋透過バケツ塗り BFS＋市松透過＋色抽出）・`@特殊クリップ`（境界ノイズ暈含む）・`@筆跡マスク`・`@背景差分抜`・`@滑らか縁取` を完備。
- **統合 HDR GI・光学フレア/再照明・シネマ調色・レンズボケ/動感ブラー＆クロスレイヤバス**：`@2D間接光`（GfxCore Radiance Cascades GI＋JFA SDF＋2.5D GTAO）、`@光学フレア`（光学レンズフレア/アナモフィック/2.5D PBR 再照明＋虹彩/グロー再照明/プリズム光環）、`@シネマ調色`（AgX/GfxCore 映画ポスト/定番 RGB/単色デュオトーン/異方 Kuwahara・粒子）、`@レンズボケ`（薄レンズ/3D カメラ深度ボケ/チルトシフト/深度マップ/カスタム画像核）、`@動感ブラー`（方向/放射/回転/自動速度追従/片側）、`@画素3D展開`（6 面ボクセル/3D 破片散乱/レトロ 2.5D/多層押出）、共有 3D 多灯光源バス（`@3D光源` → `@3D材質光`）、クロスレイヤ連動群（`@レイヤ連動駆動`・`@座標レイアウト槽`・`@バス追従配置`・`@共有バッファ` 連番環緩/複製リンク・`@中点無視設定` → `@中点無視`）、視覚マルチベジェ軌道エディタ（`@ベジェ軌道` → `@ベジェ速度`）で旧 AviUtl1 の主要 1,277 監査スクリプト表現を全面カバー。
- **統合ランダムフィルタ・網点トゥーン・流体/XPBD/10 万粒子/SDF/MIR ＆パペット**：`@ランダムフィルタ`（2 閾値＋間隔統合エンジン、7 プリセットでランダムラスター・色ずれ・Twitch・自動鏡ランダム帯・ランダム明滅拡大・カスタム閾値・ランダム単色化を 1 本化）、`@質感トゥーン`（漫画トゥーン/CMYK 4 版印刷網点/単色網点/文字網点/透過図形置換）、`@パペット`（2〜12 ピン個別剛性/深度/バス槽紐付/境界固定 MLS）、`@光学波紋`（乱流ワープ・幾何渦統合）・`@流体反応`（2D 流体＆Gray-Scott）、`@2D剛体`（剛体＋XPBD 破砕/布/軟体）、`@10万粒子`（10 万 AVX2＋渦流/Boids/SPH＋SDF 衝突＋RMF 光帯）、`@3Dモデル`/`@基本3D立体`（DQ 捩じり環＋PBR＋SDF レイマーチ CSG＋二十六面体/立方体格子）、`@棒スペクトル`/`@3D立体波形`（84 帯 CQT/12 音クロマグラム/3D 波格子/球上音粒子）、`@色取得`（クロスレイヤー Oklab パレットバス）、7 節統合テキスト演出（`@Aul2Box_Text.anm2`：`@TA定番演出`・`@TA空間場`）＋日本語 IME・当て字打鍵変換（`@打鍵変換`）・文字別自在配置（`@自在文字配置`）・19 節図形/UI 生成群（`@Aul2Box_GFX.obj2`）を搭載。
- **CPU AVX2 ＆ GPU Compute 両対応の 2D MLS-MPM 4 材質連続体**：液体・ゼリー・雪粘土・流砂の 4 材質を、`@Aul2Box_Sim.obj2 :: @連続体MPM`・`@Aul2Box_Particle.anm2 :: @粒子化崩解`・`aul2box.lua` (`B.mpm`) および `ParticleFX.aux2`（RTX 5090 で 65,536 粒子 **676 FPS**）でシームレスに扱えます。

---

## 統合アーキテクチャ

```mermaid
flowchart LR
    subgraph ScriptCore["統一 Script2 コア (Script/)"]
        Lua["aul2box.lua<br/>LuaJIT 2.1 全 25 節 / 269 シンボル"]
        Mod["aul2box_core.mod2<br/>C++20 / AVX2 211 関数"]
        Shd["@Aul2Box_Shader.anm2<br/>11 節 / 58 HLSL 5.0"]
    end

    subgraph UserScripts["38 ユーザー Script2 (257 選択項目)"]
        Pack["[Aul2Box_Pack]<br/>26 @Aul2Box_* (195 統合節)"]
        ExP["[ExEdit_Plus]<br/>5 @ExEdit_Plus (55 節)"]
        CompS["伴生スクリプト 7 本"]
    end

    subgraph NativeAux["9 ネイティブ .aux2 プラグイン (78 Lua 橋渡し / 131 DXBC)"]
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

### 2. ワンクリック導入（`install_aul2box.ps1`）＆ 4 種の `.au2pkg.zip`

```powershell
.\install_aul2box.ps1                  # ワンクリック導入（自動バックアップ・他プラグイン無干渉）
.\install_aul2box.ps1 -DevLink         # 開発者向け NTFS ジャンクション直結モード
.\install_aul2box.ps1 -Uninstall       # マニフェスト管理によるクリーンアンインストール
```

または [GitHub Releases](https://github.com/nsYW/Aul2Box/releases) から用途に応じた `.au2pkg.zip` をダウンロードし、**AviUtl2 のメインウィンドウへ直接ドラッグ＆ドロップ**して再起動するだけでも導入・上書き更新が完了します（全パッケージ `uninstallSubFolderFile=1` 準拠）。

| パッケージ | 主な収録内容 | おすすめの用途 |
|---|---|---|
| **`Aul2Box_Complete_v1.0.0.au2pkg.zip`**（**推奨**） | 全 9 `.aux2` ＋ `aul2box_core.mod2` ＋ `aul2box.lua` ＋ `@Aul2Box_Shader.anm2` ＋ 全 38 ユーザー Script2（257 項目）＋ 全 20 言語 `.aul2` ＋ `perfopt_cli.py` ＋ ドキュメント | 迷ったらこれ一択。全プラグインと全 257 スクリプト、クロスプラグイン VRAM バスが即座に動作 |
| **`Aul2Box_Core_v1.0.0.au2pkg.zip`** | `GfxCore.aux2` ＋ コア 3 点 ＋ `[Aul2Box_Pack]`（26 ファイル・195 統合節）＋ `[ExEdit_Plus]`（5 ファイル・55 節）＋ 言語パック | スクリプト中心で編集し、コア GPU エンジンだけ軽量導入したいユーザー向け |
| **`Aul2Box_Studio_v1.0.0.au2pkg.zip`** | 全 9 `.aux2` ＋ コア 3 点 ＋ プラグイン伴生スクリプト 7 本 ＋ 言語パック | 3D PBR / AI / 光流 / ACES 2.0 / SVG・Lottie / 音声 DSP 等のネイティブ機能を中心に使い、スクリプト一覧を最小限に保ちたい上級者向け |
| **`Aul2Box_PerfOpt_v1.0.0.au2pkg.zip`** | `PerfOpt.aux2` ＋ `aul2box.lua` ＋ `PerfOpt_ProfilerHUD.anm2` ＋ `perfopt_cli.py` ＋ 言語パック | ゼロフック高速代替フィルタ、リアルタイム監視ドック、スクリプト静的監査のみ導入したい場合 |

### 3. 安定稼働・クリーン共存アーキテクチャ

1. **バイナリフック完全ゼロ**：Detours やメモリ改変、ハードコードオフセットを一切使用せず、AviUtl2 の頻繁なアップデートにも影響を受けません。
2. **静的 `/MT` CRT**：外部 `vcruntime140.dll` 等への依存がなく、他プラグインとのランタイム競合を根絶。
3. **完全な `D3D11StateGuard`**：全 8 GPU プラグインが `proc_video` 前後で IA/VS/PS/CS/RS/OM ステートを完全保存・復元し、`ClearState()` を呼ばないため、宿主の ROV OIT や他の GPU フィルタパイプラインを破損しません。
4. **出力時の協調譲歩**：書き出し中（`is_saving == true`）は `PerfOpt` がバックグラウンド事前キャッシュを自動一時停止し、出力エンコード処理と VRAM/CPU 帯域を取り合いません。

---

## コンポーネント一覧

### 9 つのネイティブ `.aux2` プラグイン

| # | プラグイン | Lua モジュール名 | DXBC | 主な機能・最新アップグレードとバス連携 |
|---|---|---|---:|---|
| 1 | `Plugin\GfxCore\GfxCore.aux2` | `GfxCore_GPU` | 13 | 2D Radiance Cascades GI・Jimenez 13-Tap Bloom・MacCormack 流体・JFA SDF・Kuwahara・7 波長色収差・AgX・3D LUT。**STBN 藍噪波 & `Aul2AovMeta` 供給** |
| 2 | `Plugin\PerfOpt\PerfOpt.aux2` | `PerfOpt` | 16 | **実 D3D11 GPU タイムスタンプ (`Aul2GpuTimerRing`) + DXGI `Trim()`**・Bus v2・高速フィルタ 6 種・1.2 KB GPU リダクション・監視ドック・タイムライン監査 |
| 3 | `Plugin\AudioKit\AudioKit.aux2` | `AudioKit_Bridge` | 0 (AVX2) | **8 バンド EQ**・**O(1) 4× True Peak リミッター**・**FFT 畳み込みリバーブ**・**スペクトル降噪**・**ライブ LUFS ドック & MIR バス (`AudioKit_GetLiveBus`)**・WSOLA・Undo 対応 BPM 自動化 |
| 4 | `Plugin\Mesh3D\Mesh3D.aux2` | `Mesh3D` | 14 | 4×MSAA PBR・**HDRI IBL**・**PCSS 軟影**・**Shadow Catcher**・**XeGTAO**・**512 ボーン / VMD / モーフ**（`.glb`/`.gltf`/`.obj`/`.pmd`/`.pmx`）。**3D Depth & Normal 供給** |
| 5 | `Plugin\SmartFX\SmartFX.aux2` | `SmartFX` | 21 | **ゼロコピー D3D11↔D3D12 DirectML**・**RVM** 動画マット・**RIFE** 補間・**SAM2** 分割・**LaMa** 消去修復・**4K タイル超解像**・Anime4K-v4・深度 3D 再照明。**Depth / Normal / Matte 供給** |
| 6 | `Plugin\ParticleFX\ParticleFX.aux2` | `ParticleFX` | 22 | **100 万基数ソート GPU 粒子 + 深度衝突**・**256² RGB ピクセル融解 2D MLS-MPM**・Nubis 3D 体積雲・体積炎煙・ゴッドレイ霧。**Depth & STBN 消費** |
| 7 | `Plugin\CompKit\CompKit.aux2` | `CompKit` | 34 | **McGuire タイル最大速度 RSMB**・**双方向光流補間**・**4 点平面トラッカー**・**マルチスプライン Roto**・**Depth-Peel Z-Defocus**・SVGF・IBK・光学フレア・SmartVector・ラプラシアン融合。**Flow 供給** |
| 8 | `Plugin\ColorIO\ColorIO.aux2` | `ColorIO` | 3 | **ACES 2.0**・**`.cube` 3D LUT**（`ColorIO_GetLut3DSRV`）・**OpenEXR ZIP 圧縮 & 多層 AOV**・10 Log IDT × 7 ODT・4 系統 LDS GPU ビデオスコープドック・無劣化 `.exr`/`.hdr`/`.pfm` |
| 9 | `Plugin\TextVec\TextVec.aux2` | `TextVec` | 8 | **SVG2 / Lottie v2**（4×MSAA HDR＋ドロップ対応）・**縦書き CJK**・**COLRv1**・**LRU アトラス**・DirectWrite 可変フォント・4ch 解析 MTSDF 文字・MG シェイプレイヤー |

### 38 本のユーザー Script2 スクリプト群（計 257 選択項目）

- **`Script\[Aul2Box_Pack]\`（26 ファイル・195 統合プリセット `@Section` サブスクリプト）**：アニメーション効果 16 ファイル（139 節）・カスタムオブジェクト 7 ファイル（41 節）・シーンチェンジ 1 ファイル（6 節）・カメラ制御 1 ファイル（4 節）・トラックバー移動方法 1 ファイル（5 節）。全フラッグシップ HDR / GPU / 物理 / 音声 MIR 機能を `--select`＋`--group@`＋`--hide@` 動的 UI で単一メニューへ統合し、日本語ベースで 2〜7 文字の端的なラベルを設計。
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
| **[ユーザーマニュアル (`Docs/ja/USER_MANUAL.md`)](Docs/ja/USER_MANUAL.md)** | 導入手順（通常版/ポータブル版・4 種パッケージ）・安定共存設計・9 `.aux2` プラグインと `aul2box_bus` 連携・**全 26 `@Aul2Box_*`（195 統合節）＋ 5 `[ExEdit_Plus]`（55 節）＋ 7 伴生スクリプト（計 257 項目）完全カタログ**・チューニングとトラブルシューティング |
| **[API リファレンス (`Docs/ja/API_REFERENCE.md`)](Docs/ja/API_REFERENCE.md)** | `require("aul2box")` 全 25 セクション / 269 シンボル・`aul2box_core.mod2` 全 211 関数・`@Aul2Box_Shader.anm2` 全 58 HLSL シェーダー（`@SDF_IQ2D` 含む）・全 78 `.aux2` エクスポート・`aul2box_bus.hpp` v2.0 ＆ `D3D11StateGuard` |
| **[Script2 開発・最適化ガイド (`Docs/ja/SCRIPT_AUTHORING_GUIDE.md`)](Docs/ja/SCRIPT_AUTHORING_GUIDE.md)** | 5 大スクリプト形式・モダン Script2 API（`computeshader` / `--filter` / `bpm_list` / `saving` / `scene_id`）・7 大落とし穴・VS Code LuaLS 設定・検証済み実践テンプレート 6 本 |
| **[GitHub リポジトリ (`nsYW/Aul2Box`)](https://github.com/nsYW/Aul2Box)** | ソースコード・[Releases 配布ページ](https://github.com/nsYW/Aul2Box/releases)・[Issues バグ報告／要望](https://github.com/nsYW/Aul2Box/issues)・[MIT ライセンス](LICENSE) |

---

## デモプロジェクト・VS Code LuaLS・統合ビルド・自動検証

```text
_Aul2Box_AviUtl2/
├── install_aul2box.ps1 / build_all.ps1       # ワンクリック導入 & CMake + Ninja 統合ビルド
├── Examples/                                 # 即開けるデモ .aup2 3 本（01_2D / 02_HDR / 03_3D）
├── Plugin/                                   # 9 ネイティブ x64 .aux2（DXBC 131 本）
├── Script/                                   # aul2box.lua / aul2box_core.mod2 (211) / @Aul2Box_Shader.anm2 (58) / 38 Script2
├── Language/                                 # Default / English / 简体中文 / 한국어 差分言語パック (.aul2)
├── Tools/                                    # verify_all.py / au2_sync_check.py / perfopt_cli.py / LuaLS/
├── NativeSrc/                                # 全 10 モジュール C++20 ソース・PublicSDK/{aul2box_bus,d3d11_state_guard}.hpp
└── Docs/                                     # 4 言語マニュアル・API リファレンス・開発ガイド・assets/
```

- **デモプロジェクト（`Examples/`）**：[`01_2D_MotionGraphics_Showcase.aup2`](Examples/01_2D_MotionGraphics_Showcase.aup2)・[`02_HDR_Cinema_Color_Lighting.aup2`](Examples/02_HDR_Cinema_Color_Lighting.aup2)・[`03_3D_Particles_Voxel_Audio.aup2`](Examples/03_3D_Particles_Voxel_Audio.aup2) を AviUtl2 でそのまま開いて動作を確認できます。
- **VS Code LuaLS 補完（`Tools/LuaLS/`）**：ルート `.luarc.json` が設定済みのため、VS Code で開くだけで `obj.*`・`B.*`・`aul2box_core`・全 9 `.aux2` の補完と型検査が動作します。
- **ワンコマンド統合 CMake + Ninja ビルド**：`.\build_all.ps1`（テスト実行は `.\build_all.ps1 -RunTests`）で VS 2022/2026・`fxc.exe`・Ninja を自動検出し全 10 バイナリをビルド。
- **自動検証＆オフライン監査**：`python Tools/verify_all.py`・`python Tools/au2_sync_check.py`・`python Tools/perfopt_cli.py audit-scripts Script` / `audit-binaries Plugin` で一括検証できます。
- **AviUtl1 保持版（`_Aul2Box_AviUtl1\`）**：同階層に配置されている AviUtl 1.10 / ExEdit 0.92（32-bit / Lua 5.1 / CP932）向けの最適化・修正版とは完全に分離されています。AviUtl2 のデータフォルダには混在させないでください。

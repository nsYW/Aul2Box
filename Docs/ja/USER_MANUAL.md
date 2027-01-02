# Aul2Box ユーザーマニュアル（AviUtl2 / 拡張編集2 完全ガイド）

> 9 個のプラグインのパネルとネイティブフィルタは **GfxCore**、移植・リメイクした効果は **Aul2Box** にあります。ExEdit Plus の 55 項目は追加メニューから削除しました。既存のプロジェクトでは引き続き読み込めます。

> 以下の索引は v1.0.0 の番号を使用しています。RC4 で追加したスクリプト 2 ファイル、メニュー 7 項目、ネイティブ関数 2 つについては[移行ガイド（中国語）](../zh-CN/CLASSIC_COMPATIBILITY.md)をご覧ください。

> [English](../en/USER_MANUAL.md) | [简体中文](../zh-CN/USER_MANUAL.md) | **日本語** | [한국어](../ko/USER_MANUAL.md) | [README に戻る](../../README.ja.md) | [API リファレンス](API_REFERENCE.md) | [Script2 開発ガイド](SCRIPT_AUTHORING_GUIDE.md) | [GitHub](https://github.com/nsYW/Aul2Box)
>
> **AviUtl ExEdit2（AviUtl2 / x64 / LuaJIT 2.1 / D3D11 FP16 プレマルチプライド リニア HDR）** のために完全再構築された統合 Script2 スイート・HLSL 5.0 シェーダーライブラリ・9 大ネイティブ `.aux2` プラグインの総合取扱説明書です。
> 全 10 個のネイティブバイナリは公式 `aviutl2_sdk` のみでビルドされており、**バイナリフック 0・メモリパッチ 0・静的 `/MT` ランタイム・Windows システム DLL のみ依存・`RequiredVersion() == 2003500`** を保証します。

## QuickFX のコマンドと初期値への復元

**Alt+Q** または **Ctrl+Shift+Space** で開きます。AviUtl2 2.1.25 以降では、ポップアップとドッキングウィンドウの両方で次の検索が使えます。

- `>次のフレーム` などで操作を検索し、Enter で実行します。主な操作とデータフォルダの `keyboard.ini` に記録された操作が対象です。実行できる操作は編集状態によって異なります。
- オブジェクトを選択して `?` を入力すると、現在の初期値と異なる項目を検索できます。Enter で確認してから選んだ項目だけを戻します。**その項目の中間点も置き換わります。** 選択や初期値を変えた後は F5 で更新してください。
- ロックされたレイヤーやエフェクト、初期値を取得できない項目は除外します。汎用データは ColorIO のカーブとカラーホイールに対応し、インスタンス ID を保ったまま一括で戻します。

Mesh3D のカメラ同期では AviUtl2 2.1.22 以降、cam2 の上方向と傾きを含む適用中のカメラを優先します。編集用視点、スクリプトで指定したカメラ、旧版向けの処理も引き続き使えます。

---

## ビジュアルショーケース（実機 GPU レンダリング）

| 2D 解析 SDF・CSG・Mixbox 分光顔料混色 | HDR 2D Radiance Cascades GI ＆ ACES 2.0 シネマ調色 |
| :---: | :---: |
| ![2D SDF・CSG・Mixbox ショーケース](../assets/showcase_2d_sdf_jigsaw.png) | ![HDR GI ＆ ACES 2.0 ショーケース](../assets/showcase_hdr_cinema_gi.png) |
| **ハードウェア 4×MSAA 3D PBR ＋ 100 万基数ソート GPU 粒子** | **4 系統 LDS GPU ビデオスコープ ＆ ライブ音声 MIR / LUFS** |
| ![3D PBR ＆ GPU 粒子ショーケース](../assets/showcase_3d_pbr_particles.png) | ![GPU スコープ ＆ 音声 MIR ショーケース](../assets/showcase_scopes_audio.png) |

---

## 目次

1. [動作環境とディレクトリ構成](#1-動作環境とディレクトリ構成)
2. [インストール・アップグレード・互換性・クリーンアンインストール](#2-インストールアップグレード互換性クリーンアンインストール)
3. [9 つのネイティブ `.aux2` プラグイン詳細と共有 VRAM バス連携](#3-9-つのネイティブ-aux2-プラグイン詳細と共有-vram-バス連携)
4. [全 38 ユーザー Script2（257 選択項目）完全カタログ](#4-全-38-ユーザー-script2257-選択項目完全カタログ)
5. [パフォーマンス最適化・オフライン監査・トラブルシューティング](#5-パフォーマンス最適化オフライン監査トラブルシューティング)

---

## 1. 動作環境とディレクトリ構成

### 1.1 動作環境

| 項目 | 最低要件 | 補足 |
|---|---|---|
| OS・アーキテクチャ | Windows 10 / 11 **64-bit (`x86_64`)** | AviUtl2 は 32-bit DLL を完全に廃止しています |
| 宿主バージョン | **AviUtl ExEdit2 v2.00 beta35 (`2003500`)** 以上 | `FLAG_HIDEMENU`・SVG/Lottie ドロップ導入・最新 API 活用のため v2.1.10+ / v2.1.23+ を推奨 |
| CPU | **AVX2** 対応 x64 CPU | `aviutl2.exe` 本体要件と同一。Aul2Box 全ネイティブモジュールは実行時に CPUID/XGETBV で AVX2/SSE2 を安全に動的ディスパッチします |
| GPU | **Direct3D 11.3+** および **ROV** 対応 GPU | 内部ピクセルパイプラインは 64-bit `R16G16B16A16_FLOAT` プレマルチプライド リニア HDR |
| ランタイム依存 | **VC++ 再頒布可能パッケージ不要** | 全 10 バイナリを静的 `/MT`＋CFG・CETCOMPAT・ASLR・DEP 有効でビルド済み |

### 1.2 配布ディレクトリ構成

ワークスペース内の旧版 AviUtl1 向けディレクトリとは完全に独立しており、`_Aul2Box_AviUtl2/` 配下に AviUtl2 専用の全成果物が整理されています。

```text
_Aul2Box_AviUtl2/
├── Aul2Box_Complete_v1.0.0.au2pkg.zip       # 全機能オールインワン導入パッケージ（推奨）
├── Aul2Box_Core_v1.0.0.au2pkg.zip           # 全スクリプト群 + GfxCore 軽量パッケージ
├── Aul2Box_Studio_v1.0.0.au2pkg.zip         # 全 9 原生プラグイン + コアエンジン + 伴生 7 本
├── Aul2Box_PerfOpt_v1.0.0.au2pkg.zip        # ゼロフック高速化 + 監視ドック + CLI 単体
├── Examples/                                 # 即開けるデモ .aup2 3 本（01_2D / 02_HDR / 03_3D）
├── Plugin/                                 # 9 ネイティブ x64 .aux2（87 関数 / 内蔵 DXBC 136 本）
│   ├── AudioKit/AudioKit.aux2
│   ├── ColorIO/ColorIO.aux2
│   ├── CompKit/CompKit.aux2
│   ├── GfxCore/GfxCore.aux2
│   ├── Mesh3D/Mesh3D.aux2
│   ├── ParticleFX/ParticleFX.aux2
│   ├── PerfOpt/PerfOpt.aux2
│   ├── SmartFX/SmartFX.aux2
│   └── TextVec/TextVec.aux2
├── Script/                                 # 統一コア 3 点 + 38 ユーザー Script2（39 Script2 / 331 HLSL: 326 PS + 5 CS）
│   ├── aul2box.lua                          # 統一 LuaJIT 2.1 ライブラリ (25 セクション / 271 シンボル)
│   ├── aul2box_core.mod2                    # 統一 C++20/AVX2 スクリプトモジュール (211 関数)
│   ├── @Aul2Box_Shader.anm2                 # 統一非表示 HLSL 5.0 ライブラリ (11 節 / 58 シェーダー)
│   ├── [Aul2Box_Pack]/                      # 全 26 @Aul2Box_* パック（日本語ベース 195 統合プリセット節）
│   ├── [ExEdit_Plus]/                      # 旧拡張編集補完 5 パック（55 定番サブスクリプト）
│   ├── [ColorIO]/                          # ColorIO_ACES.anm2
│   ├── [CompKit]/                          # CompKit_ProFX.anm2
│   ├── [Mesh3D]/                           # Mesh3D_HardwarePBR.obj2
│   ├── [ParticleFX]/                       # ParticleFX_GPU.obj2
│   ├── [PerfOpt]/                          # PerfOpt_ProfilerHUD.anm2
│   ├── [SmartFX]/                          # SmartFX_NeuralFX.anm2
│   └── [TextVec]/                          # TextVec_Motion.obj2
├── Language/                               # UTF-8 BOM なし差分多言語パック (.aul2)
│   ├── Default.{Aul2Box_Pack,Aul2Box_Plugins,ExEdit_Plus,GfxCore,PerfOpt}.aul2
│   ├── English.{Aul2Box_Pack,Aul2Box_Plugins,ExEdit_Plus,GfxCore,PerfOpt}.aul2
│   ├── 简体中文.{Aul2Box_Pack,Aul2Box_Plugins,ExEdit_Plus,GfxCore,PerfOpt}.aul2
│   └── 한국어.{Aul2Box_Pack,Aul2Box_Plugins,ExEdit_Plus,GfxCore,PerfOpt}.aul2
├── Tools/                                  # build_all.ps1 / verify_all.py / au2_sync_check.py / perfopt_cli.py / LuaLS/
├── NativeSrc/                              # 全 10 モジュール C++20 ソース & PublicSDK v2.0
└── Docs/                                   # 多言語マニュアル・API リファレンス・開発ガイド・assets/
```

---

## 2. インストール・アップグレード・互換性・クリーンアンインストール

### 2.1 通常インストール版 vs ポータブル版のデータフォルダ（`%AppData%`）

AviUtl2 は起動時に以下の条件でユーザーデータフォルダを決定します。

| 運用形態 | 判定条件 | プラグイン・スクリプトの実配置先 |
|---|---|---|
| **通常インストール版（既定）** | `aviutl2.exe` 同階層に `data\` フォルダが**無い** | `C:\ProgramData\aviutl2\`（配下に `Plugin\`・`Script\`・`Language\`・`Log\` 等） |
| **ポータブル版（Portable）** | `aviutl2.exe` 同階層に `data\` フォルダが**有る** | `<aviutl2.exe のあるフォルダ>\data\`（同構成） |

> **最重要ディレクトリ階層ルール**：AviUtl2 が自動スキャンするのは `Plugin\`・`Script\`・`Font\`・`Alias\` の **ルート直下と第 1 階層サブフォルダのみ** です（例：`Script\[Aul2Box_Pack]\@Aul2Box_Blur.anm2` は認識されますが、`Script\MyFolder\[Aul2Box_Pack]\@Aul2Box_Blur.anm2` は無視されます）。手動配置の際は階層を深くしすぎないようご注意ください。

### 2.2 `.au2pkg.zip` パッケージの選び方

**ドラッグ＆ドロップ `.au2pkg.zip`**：全 4 種は公式 8 トップディレクトリ規則と `uninstallSubFolderFile=1` に準拠しています。[GitHub Releases (`https://github.com/nsYW/Aul2Box/releases`)](https://github.com/nsYW/Aul2Box/releases) からダウンロードし、**AviUtl2 ウィンドウへ直接ドラッグ＆ドロップ**して再起動してください：

| パッケージ名 | 収録コア構成 | 推奨ユーザー |
|---|---|---|
| **`Aul2Box_Complete_v1.0.0.au2pkg.zip`**（**推奨**） | 全 9 `.aux2` ＋ `aul2box_core.mod2` ＋ `aul2box.lua` ＋ `@Aul2Box_Shader.anm2` ＋ 全 38 ユーザー Script2（257 項目）＋ 全 20 言語 `.aul2` ＋ `perfopt_cli.py` ＋ ドキュメント | ほとんどのユーザーに最適。全スクリプト（257 項目）と全プラグインのゼロコピー VRAM 連携が即利用可能 |
| **`Aul2Box_Core_v1.0.0.au2pkg.zip`** | `GfxCore.aux2` ＋ コア 3 点 ＋ `[Aul2Box_Pack]`（26 ファイル・195 統合節）＋ `[ExEdit_Plus]`（5 ファイル・55 節）＋ 対応 `.aul2` | まずは全スクリプト群とコア GPU エンジンだけを軽量導入したい編集者向け |
| **`Aul2Box_Studio_v1.0.0.au2pkg.zip`** | 全 9 `.aux2` ＋ コア 3 点 ＋ 伴生スクリプト 7 本 ＋ 対応 `.aul2` | 3D PBR / AI / 光流 / ACES / SVG・Lottie / 音声 DSP といった原生プラグイン主体で組み、エフェクトメニューをすっきり保ちたい中上級者向け |
| **`Aul2Box_PerfOpt_v1.0.0.au2pkg.zip`** | `PerfOpt.aux2` ＋ `aul2box.lua` ＋ `PerfOpt_ProfilerHUD.anm2` ＋ `Plugin/PerfOpt/Tools/perfopt_cli.py` ＋ 対応 `.aul2` | 高速代替フィルタ・リアルタイム性能監視パネル・スクリプト監査ツールのみを導入したい環境向け |

### 2.3 ネイティブ日本語ラベルと自動多言語切替

- **日本語が既定（`Default`）ネイティブ言語**：全 26 ファイル・195 個の「コアエンジン＋プリセット」統合 `@Aul2Box_*` サブスクリプトは、`--select`＋`--group@`＋`--hide@` 動的 UI と組み合わせつつ、AviUtl2 の標準設定パネル幅で文字切れしない **2〜7 文字の簡潔な日本語ラベル**（例：`ピン数`・`変形方式`・`抜込進行`・`端保護`・`待機合成`）をスクリプト本文にそのまま採用しています。日本語 UI の AviUtl2 では追加設定なしで最初から最も視認性の高い表示になります。
- **差分 `.aul2` による自動ローカライズ**：`Language\` 内の `Default.*.aul2`（日本語ツールチップ＆プラグイン UI）・`English.*.aul2`・`简体中文.*.aul2`・`한국어.*.aul2` により、AviUtl2 の表示言語を切り替えるだけで全スクリプト名・パラメータ・ホバーヒント・ドッキングウィンドウが自動同期されます。

### 2.4 クリーン共存・ABI 隔離設計

Aul2Box はサードパーティ製エンコード・デコード・フィルタプラグインおよび AviUtl2 の継続的な更新と長期安全に共存できるよう、ABI とランタイムを隔離設計しています。

1. **バイナリフック完全ゼロ**：Detours、インラインパッチ、ハードコードオフセットを一切含まないため、宿主更新や他プラグインのメッセージループに干渉しません。
2. **静的 `/MT` ランタイム隔離**：`vcruntime140.dll` / `msvcp140.dll` を共有しないため、CRT バージョン差異による不安定化が起きません。
3. **システム DLL 安全ロード**：DirectML・DirectWrite・DXGI 等の任意システムライブラリはすべて `LOAD_LIBRARY_SEARCH_SYSTEM32` 指定でロードし、プラグインフォルダ内の同名 DLL を誤読しません。
4. **完全な D3D11 ステート保護（`D3D11StateGuard`）**：全 8 GPU プラグインは `proc_video` の入出口で IA/VS/PS/CS/RS/OM ステートを完全退避・復帰し、破壊的な `ClearState()` を一切呼ばないため、他のハードウェアパイプラインや AviUtl2 標準 ROV OIT 合成と競合しません。
5. **エンコード出力時の協調譲歩**：AviUtl2 が書き出しモード（`is_saving == true`）に入ると、`PerfOpt` は非同期プリウォームスレッドを自動一時停止して CPU コアと VRAM 帯域を出力処理へ譲り、宿主の「キャッシュクリア」通知（`on_clear_cache`）で一時 VRAM プールを即時解放します。

### 2.5 AviUtl1 保持版（`_Aul2Box_AviUtl1`）についての注意

ワークスペース同階層にある `_Aul2Box_AviUtl1\` は、旧 **AviUtl 1.10 + 拡張編集 0.92（32-bit / Lua 5.1 / Shift-JIS CP932）** 向けのアルゴリズム最適化・バグ修正保持版です。AviUtl2 の `%AppData%` には**絶対に混在させないでください**。

### 2.6 クリーンアンインストール手順

#### 方法 A：AviUtl2 パッケージマネージャからアンインストール（推奨）
1. AviUtl2 メニューからパッケージ管理一覧を開き、導入済みの `Aul2Box_*` を選択してアンインストールします。
2. `package.ini` に `uninstallSubFolderFile=1` が明記されており、かつ全バイナリの `DllMain` は `DisableThreadLibraryCalls` のみを実行して参照カウントをロックしないため、AviUtl2 再起動後に該当フォルダごと綺麗に削除されます。

#### 方法 B：手動完全削除
1. AviUtl2 を終了します。
2. `%AppData%`（`C:\ProgramData\aviutl2\` またはポータブル版 `<exe_dir>\data\`）から以下を削除します。
   - `Plugin\` 配下：`AudioKit\`・`ColorIO\`・`CompKit\`・`GfxCore\`・`Mesh3D\`・`ParticleFX\`・`PerfOpt\`・`SmartFX\`・`TextVec\`
   - `Script\` 配下：`aul2box.lua`・`aul2box_core.mod2`・`@Aul2Box_Shader.anm2`、および `[Aul2Box_Pack]\`・`[ExEdit_Plus]\`・`[ColorIO]\`・`[CompKit]\`・`[Mesh3D]\`・`[ParticleFX]\`・`[PerfOpt]\`・`[SmartFX]\`・`[TextVec]\`
   - `Language\` 配下：`{Default,English,简体中文,한국어}.{Aul2Box_Pack,Aul2Box_Plugins,ExEdit_Plus,GfxCore,PerfOpt}.aul2`
3. AviUtl2 を起動してクリーン状態を確認します。

---

## 3. 9 つのネイティブ `.aux2` プラグイン詳細と共有 VRAM バス連携

### 3.1 プラグイン総覧

| # | プラグイン | 日本語名・役割 | 内蔵 DXBC | Lua モジュール名 | 伴生スクリプト | 主な UI / フィルタ / I/O 入口 |
|---|---|---|---:|---|---|---|
| 1 | `Plugin\GfxCore\GfxCore.aux2` | グラフィックス GPU コア | 13 | `GfxCore_GPU` (10) | `[Aul2Box_Pack]`（`@2D間接光`・`@シネマ調色`・`@流体反応` 自動連携） | HDR フィルタ 2 種 ＋ `STBN` 藍噪波 & `Aul2AovMeta` 供給 |
| 2 | `Plugin\PerfOpt\PerfOpt.aux2` | パフォーマンス最適化コア | 16 | `PerfOpt` (16) | `[PerfOpt]\PerfOpt_ProfilerHUD.anm2` | ドック「パフォーマンスモニター」（実 D3D11 GPU タイムスタンプ + DXGI `Trim()`）＋ タイムライン監査 ＋ 高速フィルタ 6 種 |
| 3 | `Plugin\AudioKit\AudioKit.aux2` | ネイティブ音声 DSP・ビート自動化 | 0 (AVX2) | `AudioKit_Bridge` (5) | `B.soundregister()` / `live_bus()` | ライブ LUFS ドック & MIR バス ＋ 8 バンド EQ / O(1) True Peak / FFT 畳み込みリバーブ / スペクトル降噪 ＋ BPM 自動化 4 種 |
| 4 | `Plugin\Mesh3D\Mesh3D.aux2` | ハードウェア D3D11 4×MSAA PBR 3D | 14 | `Mesh3D` (5) | `[Mesh3D]\Mesh3D_HardwarePBR.obj2` | 3D PBR オブジェクト（HDRI IBL / PCSS / Shadow Catcher / XeGTAO / 512 ボーン + VMD + モーフ）＋ `Depth` & `Normal` 供給 |
| 5 | `Plugin\SmartFX\SmartFX.aux2` | ローカル GPU AI ビジュアルハブ | 21 | `SmartFX` (9) | `[SmartFX]\SmartFX_NeuralFX.anm2` | ゼロコピー D3D11↔D3D12 DirectML ＋ RVM / RIFE / SAM2 / LaMa / 4K タイル超解像 ＋ `Depth` / `Normal` / `Matte` 供給 |
| 6 | `Plugin\ParticleFX\ParticleFX.aux2` | GPU 100 万粒子・MLS-MPM・体積雲火 | 22 | `ParticleFX` (6) | `[ParticleFX]\ParticleFX_GPU.obj2` | 100 万基数ソート粒子 + 深度衝突・256² RGB 融解 MLS-MPM・体積雲・体積炎霧；`Depth` & `STBN` 消費 |
| 7 | `Plugin\CompKit\CompKit.aux2` | GPU 光流・シネマコンポジットスイート | 34 | `CompKit` (13) | `[CompKit]\CompKit_ProFX.anm2` | McGuire RSMB・双方向光流補間・4 点平面トラッカー・マルチスプライン Roto・Depth-Peel Z-Defocus・IBK・フレア；`Flow` 供給 |
| 8 | `Plugin\ColorIO\ColorIO.aux2` | ACES 2.0 調色・GPU スコープ・HDR I/O | 3 | `ColorIO` (8) | `[ColorIO]\ColorIO_ACES.anm2` | ドック「ビデオスコープ」＋ ACES 2.0 / `.cube` 3D LUT ＋ OpenEXR ZIP & 多層 AOV / `.hdr` / `.pfm` HF64 入出力 |
| 9 | `Plugin\TextVec\TextVec.aux2` | ネイティブ SVG/Lottie・MTSDF フォント | 8 | `TextVec` (6) | `[TextVec]\TextVec_Motion.obj2` | SVG2 / Lottie v2 ドロップ・縦書き CJK・COLRv1・LRU アトラス・可変フォント & 4ch MTSDF |

> 補足：純音声プラグインの `AudioKit.aux2` を除く 8 つの GPU プラグインは、伴生スクリプトやユーザー自作 Script2 からゼロコピー起動するための非表示ブリッジフィルタ（`<Name>::Dispatch`、v2.1.10+ では `FLAG_HIDEMENU` により自動非表示）をそれぞれ 1 つ登録しています。

### 3.2 各プラグインの機能とメニュー入口

#### 1. `GfxCore.aux2`（グラフィックス GPU コア）
- **コア機能**：Sannikov 2D Radiance Cascades グローバルイルミネーション、Jimenez 13-Tap 6-Mip 抗フリッカーブルーム、MacCormack 2D ナビエ・ストークス永続 VRAM 流体、JFA+1 厳密ユークリッド SDF、異方性 Kuwahara 油絵、7 波長コーシー色収差、AgX / Khronos PBR Neutral トーンマッピング、16 スロット四面体 3D LUT。
- **フィルタ入口**：`GfxCore HDR Radiance GI`、`GfxCore HDR Cinematic Post`。
- **バス供給**：64×64×16 `R8_UNORM` 3D 時空間ブルーノイズ（`GfxCore_GetStbnSRV`）。

#### 2. `PerfOpt.aux2`（パフォーマンス最適化コア）
- **コア機能**：ゼロフック事前コンパイル DXBC 高速代替フィルタ、**実 3 スロット D3D11 ハードウェア GPU タイムスタンプ（`Aul2GpuTimerRing`）**、**DXGI `Trim()` VRAM 回収**、わずか 1.2 KB 読戻しの GPU 輝度・バウンディングボックス・256 ビンヒストグラム計算、DXGI VRAM＆ホスト RAM 圧力ガバナンス、非同期プリウォーム、タイムライン性能ボトルネック一括監査。
- **ドッキングパネル＆メニュー**：表示メニュー → **`PerfOpt Performance Monitor`**、設定メニュー → **`PerfOpt Audit Timeline`**。
- **高速ゼロコピーフィルタ 6 種**：
  - `PerfOpt Fast Blur`（16×16 LDS 分離ガウシアン＋Dual-Kawase）
  - `PerfOpt Fast Glow`（Karis 抗点滅ソフトニー HDR ブルーム、アナモルフィック対応）
  - `PerfOpt Fast Outline & Shadow`（JFA+1 $O(\log N)$ 厳密アンチエイリアス縁取り＆影）
  - `PerfOpt Fast Resize & Anime4K`（Lanczos-3 / Catmull-Rom / Anime4K-v4 / FidelityFX CAS）
  - `PerfOpt Fast Oklab Chroma Key`（Oklab 知覚均等クロマキー＋輝度保持デスピル）
  - `PerfOpt Fast Noise & Grain`（OpenSimplex2S fBm ＋ PCG/IGN HDR フィルムグレイン）
- **バス中枢（v2.0）**：`Aul2Box_BusRegisterPluginV2`・`PerfOpt_ReportGpuMetrics`・`PerfOpt_RegisterMemoryConsumer`・`PerfOpt_UnregisterMemoryConsumer`・`PerfOpt_ReportMetrics` を提供。

#### 3. `AudioKit.aux2`（ネイティブ音声 DSP・ビート自動化）

**BPM同期**の自動検出とレイヤー指定は、音声や動画のクリップ内の位置を使います。再生範囲や移動無しでは、開始位置にクリップの経過時間と再生速度を反映します。再生位置をキーフレームで動かす場合はその値を使います。Flux は実際の音の立ち上がりに反応します。

- **コア機能**：AVX2 最適化 32-bit float ステレオ DSP。**8 バンド Parametric EQ & Tilt**・**O(1) 4× オーバーサンプリング True Peak 先読みリミッター**＆ITU-R BS.1770-4 ラウドネス・**FFT 分割畳み込みリバーブ**＆8ch Hadamard FDN・**スペクトル降噪**・WSOLA ピッチ/ボーカル処理・**ライブ LUFS ドック＆リアルタイム MIR バス（`AudioKit_GetLiveBus` / `live_bus()`）**・外部依存ゼロ WAV BPM/ビート自動化。
- **音声フィルタ＆ドック**：`AudioKit Parametric EQ & Tilt`（8 バンド）、`AudioKit Dynamics & LUFS`（LR4 3 バンド＋O(1) True Peak）、`AudioKit Hadamard FDN & Convolution Reverb`、`AudioKit Pitch, Vocal & Spectral De-Noise`、およびライブ LUFS/MIR ドック。
- **編集／右クリックメニュー（Undo 対応）**：BPM 自動検出＆グリッド設定、ビートマーカー自動配置、キック／スネア鼓点トランジェント自動マーク、選択オブジェクトへのビート同期中間点・分割追加。
- **Lua 連携**：`B.soundregister(...)`・`obj.module("AudioKit_Bridge")`（`live_bus()` 含む）。

#### 4. `Mesh3D.aux2`（ハードウェア D3D11 4×MSAA PBR 3D エンジン）
- **コア機能**：実機 D3D11 4×MSAA PBR ラスタライザ（**14** 本内蔵 DXBC）。外部 **`.glb` / `.gltf` / `.obj` / `.pmd` / `.pmx`** 読込および 5 種プリミティブ、**HDRI IBL**・**PCSS 可変半影ソフトシャドウ**・**Shadow Catcher**・**XeGTAO**・**512 ボーン / VMD モーション / モーフターゲット**、異方性 GGX・クリアコート・薄膜干渉、AviUtl2 カメラ同期＆3D ギズモ。
- **メディアオブジェクト**：`Mesh3D PBR Model`。
- **バス供給**：線形深度 `R32_FLOAT`（`Mesh3D_GetLastDepthSRV`）・法線（`Mesh3D_GetLastNormalSRV`）・`Aul2AovMeta`。

#### 5. `SmartFX.aux2`（ローカル GPU AI ビジュアルハブ）
- **コア機能**：**21** 本の内蔵 DXBC シェーダー＋**ゼロコピー D3D11↔D3D12 DirectML GPU 相互運用**でローカル `.onnx` をクラウド送信ゼロ推論。**RVM** 動画マット・**RIFE** 補間・**SAM2** 分割・**LaMa** 消去修復・**4K タイル超解像**・Anime4K-v4・単眼深度 3D 再照明・`inspect_model()` モデル自動判定に対応。
- **GPU AI フィルタ＆スクリプト機能**：`SmartFX Anime4K-v4 SuperRes`、`SmartFX Depth & 3D Relight`、`SmartFX Smart Matting`（ガイドフィルタ＋RVM/SAM2）、`SmartFX Joint Denoise`、`prepare_frame_interp`（RIFE）、`prepare_inpaint`（LaMa）。
- **バス供給**：単眼深度・法線・前景ソフトマット・`Aul2AovMeta`。

#### 6. `ParticleFX.aux2`（GPU 100 万粒子・GPU 2D MLS-MPM・3D 体積雲火エンジン）
- **コア機能**：D3D11 Compute Shader（**22** 本内蔵 DXBC）永続 **100 万基数ソート粒子＋深度バッファ衝突**、**256² RGB ピクセル融解 GPU 2D MLS-MPM** 4 材質連続体、Nubis 3D 体積雲海、黒体放射体積炎煙＆深度連動ゴッドレイ霧。
- **入口**：メディアオブジェクト `ParticleFX GPU 1M Particles` / `ParticleFX 3D Volumetric Clouds`、フィルタ `ParticleFX 3D Volumetric Fire & Smoke`。
- **バス消費**：`Mesh3D` / `SmartFX` 共有深度で粒子衝突・立体遮蔽、`GfxCore` STBN でバンディング除去。

#### 7. `CompKit.aux2`（GPU 光流・シネマコンポジットスイート）
- **コア機能**：4 階層 GPU 双方向オプティカルフロー（**34** 本内蔵 DXBC）を核に、**McGuire タイル最大速度 RSMB**・**双方向遮蔽対応光流補間**＆Datamosh・**4 点平面ホモグラフィトラッカー**・**マルチスプライン対話ベジェ Roto**・**Depth-Peel Z-Defocus**・SVGF・One-Euro 手ぶれ補正・IBK キーヤー・HDR 光学フレア・SmartVector UV・Burt-Adelson 5 階層ラプラシアン融合を提供。
- **フィルタ群**：`CompKit RSMB Motion Blur`、`CompKit Flow Retime & Datamosh`、`CompKit Temporal Denoise & Deflicker`、`CompKit Planar Stabilizer`（＋`prepare_planar_track`）、`CompKit IBK Pro Chroma Keyer`、`CompKit Bezier Roto Mask`、`CompKit Optical Flares`、`CompKit Z-Defocus`。
- **バス入出力**：`CompKit_GetLastFlowSRV` ＆ `Aul2AovMeta` を供給し、Z-Defocus で深度＆STBN、ラプラシアン融合で `SmartFX` Matte を消費。

##### Datamosh モーション変形

「信号グリッチ」で「デジタル崩壊」→「Datamosh モーション変形」を選び、「アルゴリズム分類」を切り替えます。ブロック状の崩れには一つ上のメニューで「Datamosh ブロック崩壊」を選びます。どちらもデコード済みの画像を処理し、元ファイルを変更しません。

- 動画で「位置による重み付け」「平均と加算」「動きの反転コピー」を試せます。過去3、5、10、15フレームの平均は動きベクトルを対象にします。シーク後は動画の再生位置から1フレーム前の画像を取得します。サイズが異なる場合や取得できない場合は現在の画像から履歴を作ります。リセットを解除すると効果が再開します。
- 静止画にも平行移動、回転、ズーム、ランダムブロック、スイープ、波形が使えます。「原画復元%」を下げると残像が長く続きます。「効果の混合率」を0にしても履歴は更新されます。
- 「別の映像から動きを転写」では、スクリプトの「動きのレイヤー」に別のレイヤー番号を指定します。0なら合成済みの背景を使います。単体のネイティブフィルタは背景を使います。

#### 8. `ColorIO.aux2`（ACES 2.0 調色・GPU スコープ・ネイティブ HDR I/O）
- **コア機能**：64-bit FP16 リニアカラーパイプライン。**ACES 2.0**・**`.cube` 3D LUT**（`ColorIO_GetLut3DSRV` 共有）・10 種シネマ Log/HDR IDT・Bradford WB・LGG・6 扇区カーブ・7 種 ODT・4 系統 LDS GPU スコープ、および **OpenEXR ZIP 圧縮＋多層 AOV**（`set_exr_aov_layer` / `list_exr_layers`）無劣化 HDR 入出力。
- **入口**：ドッキングパネル **`ColorIO Video Scopes`**、フィルタ `ColorIO ACES & Log Grading` / `ColorIO GPU Scopes`、ネイティブ入出力 **`.exr`（Half/Float・ZIP/RLE・多層 AOV）・`.hdr`/`.pic`・`.pfm`**（`HF64` 精度保持）。

#### 9. `TextVec.aux2`（ネイティブ SVG/Lottie・MTSDF 可変フォントエンジン）
- **コア機能**：外部依存ゼロ **SVG2 / Lottie v2 `.json`**（4×MSAA・HDR 発光・Trim Paths・流動破線・Wiggle・パスオフセット）、**縦書き CJK レイアウト**、**COLRv1** カラーベクタ絵文字、**LRU グリフアトラス**、DirectWrite 可変フォント、4ch 解析 MTSDF 文字、MG シェイプレイヤー。
- **入口**：メディアオブジェクト `TextVec SVG & Lottie` / `TextVec Rich MTSDF Text` / `TextVec Shape Layer`、および `.svg`/Lottie `.json` のタイムライン直接ドラッグ＆ドロップ（AviUtl2 v2.1.10+）。

### 3.3 クロスプラグイン共有 VRAM バス（`aul2box_bus`）連携ワークフロー

全 `.aux2` プラグイン間はハードリンクを一切行わず、`NativeSrc\PublicSDK\aul2box_bus.hpp` の参照カウント付き `ScopedSrvRef` 経由で同一 `ID3D11Device` 上の GPU テクスチャを直接共有します（**PCIe 転送 0 バイト・重複 VRAM 確保 0 バイト**）。

```mermaid
flowchart LR
    Gfx["GfxCore.aux2<br/>STBN 64x64x16 藍噪波"] -->|STBN SRV| Comp["CompKit.aux2<br/>Z-Defocus / ラプラシアン融合"]
    Gfx -->|STBN SRV| Part["ParticleFX.aux2<br/>体積雲 / 体積炎 / 体積霧"]
    Mesh["Mesh3D.aux2<br/>4xMSAA PBR 3D"] -->|3D Depth SRV| Comp
    Mesh -->|3D Depth SRV| Part
    Smart["SmartFX.aux2<br/>単眼深度 / 法線 / マット"] -->|AI Depth SRV| Comp
    Smart -->|AI Depth SRV| Part
    Smart -->|AI Matte SRV| Comp
    Comp -->|Flow SRV| Third["下流 / サードパーティ C++ プラグイン"]
    Perf["PerfOpt.aux2<br/>協調 VRAM 回収 & 計測バス"] -.->|圧力レベル回収通知| Color["ColorIO 等 全登録コンシューマー"]
```

**おすすめの 4 大連携ワークフロー**：
1. **3D モデル／実写素材 → 物理ボケ被写界深度（`Mesh3D` / `SmartFX` → `CompKit Z-Defocus`）**：上流で `Mesh3D PBR Model` または `SmartFX Depth & 3D Relight` を処理し、直後に `CompKit Z-Defocus`（`Depth Source` = 自動 / Mesh3D / SmartFX）を重ねるだけで、深度グレースケール書き出しなしに前後ボケと絞り羽根ボケを得られます。
2. **深度遮蔽付き体積霧・ゴッドレイ（`Mesh3D` / `SmartFX` → `ParticleFX 3D Volumetric Fire & Smoke`）**：体積霧／スポット光芒モードで `Use SmartFX/Mesh3D Depth` を有効化すると、前景の立体遮蔽を正確に保ったまま `GfxCore` STBN 藍噪波でバンディングゼロの光条を描画します。
3. **AI 自動マット → ラプラシアン多帯域シームレス合成（`SmartFX Smart Matting` → `CompKit`）**：前景で `SmartFX Smart Matting` を走らせて共有 `Matte SRV` を生成し、`CompKit.prepare_laplacian_blend`（`mask_mode=0`）で背景と Burt-Adelson 5 階層融合することで、合成境界の色浮きを解消します。
4. **全段リニア HDR → ACES 2.0 統一仕上げ＆リアルタイムスコープ（`Mesh3D`/`ParticleFX`/`GfxCore` → `ColorIO`）**：上流を `Linear HDR` 出力に設定して `>1.0` の高輝度エネルギーを保持し、最上位の調整フィルタオブジェクトで `ColorIO ACES & Log Grading`＋`ColorIO GPU Scopes` を通して統一トーンマップ＆波形監視を行います。

### 3.4 RTX 5090 実測ベンチマーク

測定条件：**NVIDIA GeForce RTX 5090 / 24 スレッド x64**（Hardware D3D11 Feature Level `11_1`、Debug Layer ON）。

| プラグイン／モジュールとテスト負荷 | 解像度 / 規模 | 実測時間 | 換算 FPS / 精度 |
|---|---|---:|---|
| `PerfOpt.aux2` FidelityFX CAS（18×18 LDS HDR） | 1920×1080 FP16 | **0.070 ms/frame** | >14,000 FPS、0 NaN/Inf |
| `GfxCore.aux2` Jimenez 13-Tap 6-Mip Bloom | 1920×1080 FP16 | **0.150 ms/frame** | ~6,667 FPS、0 NaN/Inf |
| `Mesh3D.aux2` 4×MSAA PBR + 2048² 軟影 | 1920×1080 FP16 | **0.154 ms/frame** | **6,499 FPS**（CPU 134 ms 比 ~871×） |
| `ColorIO.aux2` 4 系統 LDS GPU スコープ（116 KB 読戻し込） | 1920×1080 stride=1 | **0.220 ms/frame** | 4,545 FPS（全 2,073,600 px） |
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
| `AudioKit.aux2` DSP + ビート MIR（AVX2） | 48 kHz ステレオ | リアルタイム 0 ドロップ | BS.1770-4 `-19.993 LUFS`（目標 `-20.0`）、LR4 リップル `< 0.028 dB`、120 BPM 誤差 `0` |

---

## 4. 全 38 ユーザー Script2（257 選択項目）完全カタログ

`Script/` 配下には非表示の `@Aul2Box_Shader.anm2`（11 節・58 シェーダー）に加え、**全 38 ファイル・257 個の選択可能 Script2 項目**（全 39 Script2・**268** 効果キー・合計 **331** HLSL 5.0 シェーダー = **326** `ps_5_0` ＋ **5** `cs_5_0`、ネイティブ内蔵 DXBC **136** 本と合わせ **467** 本の GPU シェーダー）を収録しています。すべてのフラッグシップ HDR / GPU / 物理 / 音声 MIR 機能は `--select`＋`--group@`＋`--hide@` 動的 UI で `[Aul2Box_Pack]` に完全統合され、二重メニューなし・機能劣化なしで扱えます。

- **`[Aul2Box_Pack]`**：**26 ファイル・195 統合プリセット `@Section` サブスクリプト**（`.anm2` 16 本/**139** 節、`.obj2` 7 本/**41** 節、`.scn2` 1 本/**6** 節、`.cam2` 1 本/**4** 節、`.tra2` 1 本/**5** 節）
- **`[ExEdit_Plus]`**：**5 ファイル・55 サブスクリプト**（`.anm2` 25 節、`.obj2` 15 節、`.cam2` 3 節、`.scn2` 10 節、`.tra2` 2 節）
- **ネイティブ伴生スクリプト**：**7 ファイル**（`.anm2` 4 本、`.obj2` 3 本）

### 4.1 注目ワークフロー実践ガイド

1. **万象パーティクル**（ばんしょうパーティクル） (`@Aul2Box_Particle.anm2`)
   - 現在の画像を連続放出します。「修飾の組合せ」で使う効果を選択します。
   - 「寿命曲線モード」からプリセットを選べます。「万象パーティクルの寿命と力」を直前に置くと、誕生・中間・消滅のサイズ、不透明度、速度、自転を調節できます。空間効果場と同じスロットを指定すると位置にも反応します。
   - 「粒子間の力と衝突」→「粒子間の作用」で、引力・斥力・近くで反発し遠くで吸引する動きから選べます。接触時に跳ね返らせるには「＋衝突」を選びます。力だけを調整する場合は、直前の「万象パーティクルの寿命と力」で寿命プリセットを「変化なし」にし、「作用範囲と強さを指定」をオンにします。
   - 旧プロジェクトでは外部修飾を引き続き読み込めます。12種類の修飾（`@発生パス`・`@寿命と表裏`・`@回転と向`・`@風と乱流`・`@集結と引力`・`@衝突バウンド`・`@変色と音`・`@軌跡と線`・`@粒子分裂`・`@粒子素材`・`@粒子衛星`・`@粒子時間場`）を必要な数だけ縦積みし、最後に **`@粒子出力`** を置くと、子アニメ・深度ソート・合成法（通常/加算/スクリーン/乗算）を適用して一括描画します。
   - 崩解系：`@粒子化崩解` は 3 方式（`粒子爆散`［個別オブジェクト TA 対応］・`硝子砕散`［Voronoi 凸破片］・`連続崩解`［2D MLS-MPM 4 材質：液体/ゼリー/雪粘土/流砂］）を 1 本に統合。`@格子粒子` は格子マスクによる粒子溶解・出現を実現します。
2. **ゼロコピー GPU 輝度マップ受け渡し → 統合ハーフトーン＆多角マスクエンジン（`@Aul2Box_Mask.anm2`）**
   - 駆動元となる動画・グラデ・テキスト等のレイヤーに **`@輝度マップ保存`**（`スロット = 1..16`、`抽出元 = 輝度/透明/赤/緑/青`、`元を隠す`）を追加すると、CPU 読戻しゼロのまま GPU テクスチャが `cache:aul2_luma_1..16` へ保存されます。
   - 型抜きしたい別レイヤーに統合 **`@ハーフトーン抜`** を追加し、方式から **8 形状解析 `fwidth` ハーフトーン**（`保存輝度` `t1` 直読）、**5 形状多角モザイク抜**（輝度マップ連動）、**3〜16 頂点多角部分効果**（モザイク/ぼかし/着色/発光/輪郭/切出/3D 抜出）を自在に切替できます（`@図形マスク`・`@輝度伸縮光` とも直結）。
3. **統合画素 3D 展開・HDR GI/光学フレア/シネマ調色・レンズボケ/動感ブラー＆視覚ベジェ軌道**
   - **`@画素3D展開`**（`@Aul2Box_PixelCloud.anm2`）は 6 面ボクセル展開（HSLAUVWR・6 形状・プレクサス）・3D 破片散乱・レトロ 2.5D 立体・多層立体押出（`extrude_3d`）を 1 節に統合。
   - **`@2D間接光`**（GfxCore Radiance Cascades GI＋JFA SDF＋2.5D GTAO）、**`@光学フレア`**（光学レンズフレア/アナモフィック/2.5D PBR 再照明＋虹彩/グロー再照明/プリズム光環）、**`@3D光源` → `@3D材質光`** に加え、**`@シネマ調色`**（AgX/GfxCore 映画ポスト/定番 RGB/単色デュオトーン/Kuwahara）、**`@レンズボケ`**（薄レンズ/3D カメラ深度ボケ/チルトシフト/深度マップ）、**`@動感ブラー`**（方向/放射/回転/自動速度追従/片側）で主要光学・ボケ表現を一元化。
   - **`@ベジェ軌道` → `@ベジェ速度`**（`@Aul2Box_Spline.obj2` → `@Aul2Box_Ease.tra2`）でプレビュー上のマルチベジェ曲線編集を直接イージング軌道槽へ送出できます。
4. **統合ランダムフィルタ（`@ランダムフィルタ`）・パペット変形（`@パペット`）＆クロスレイヤー色バス（`@色取得`）**
   - **`@ランダムフィルタ`**（2 閾値＋切替間隔エンジン、6 プリセット：ランダムラスター / ランダム色ずれ / Twitch 抽動 / 自動鏡ランダム帯変形 / ランダム明滅拡大 / カスタム閾値）、**`@パペット`**（2〜12 ピン剛性・深度ソート・Native/GPU MLS）、**`@色取得`**（8 点取色・Oklab K-Means++ パレットバスを `@シネマ調色`・`@TA空間場`・`@変色と音` へリアルタイム配信）で定番演出を最短手数で仕上げられます。
5. **2D MLS-MPM 4 材質連続体物理（液体・ゼリー・雪粘土・流砂）**
   - `@Aul2Box_Sim.obj2 :: @連続体MPM` および `@Aul2Box_Particle.anm2 :: @粒子化崩解`（モード 2）は `aul2box_core.mod2` AVX2 コアの周期スナップショット付き 2D MLS-MPM を呼び出し、タイムラインの前後スクラブでも 100% 決定論的に再現されます。大規模 65,536 粒子を 1080p リアルタイムで回したい場合は `ParticleFX.aux2`（`prepare_mpm_2d`）の GPU Compute パイプラインを利用できます。

---

### 4.2 `[Aul2Box_Pack]` 全 26 ファイル・195 統合プリセット `@Section` 完全一覧

#### A. アニメーション効果（`.anm2`：16 ファイル・139 サブスクリプト）

| ファイル名 | メニュー階層 | `@Section` サブスクリプト一覧と機能概要 |
|---|---|---|
| **`@Aul2Box_Audio.anm2`**（3 節） | `Aul2Box\音連動` | **`@音リアクト`**（84 帯域 CQT / 12 音高 / ビート / 3 帯域 ＋ 2 階バネ ＋ XY 伸縮・方向ブラー・HDR 発光＆7 帯域色収差）、**`@音声バス`**（MIR 6 指標を `B.bus.audio` へ公開）、**`@画像波形`**（自レイヤー UV 切出 2D ブロック VU / 3D 立体棒 / 3D 円筒巻スペクトラム） |
| **`@Aul2Box_Blur.anm2`**（8 節） | `Aul2Box\ぼかし` | **`@抗閃光発光`**（Jimenez 13-Tap 抗点滅ブルーム & Dual-Kawase Karis HDR）、**`@CAS鮮鋭化`**（AMD FidelityFX CAS）、**`@光条星芒`**（多光条回折スターグリント分光色収差）、**`@レンズボケ`**（薄レンズ多角絞り＆ガウシアン / 3D カメラ深度ボケ DOF・距離自動透過・深度霧 / チルトシフト / 深度マップボケ）、**`@動感ブラー`**（方向・放射・回転・渦巻・硬ブラー・自動速度追従［XY/Z/RZ＋色収差］・片側コメット）、**`@エッジ保持`**（双辺・導引・中値・ランダム散乱・Kuwahara 油絵・保辺鮮鋭化）、**`@畳み込み核`**（3×3 / 5×5 畳み込みカーネル 8 種）、**`@領域内処理`**（α 輪郭厳密維持 領域内ぼかし/モザイク & 4 頂点アンカー透視モザイク/局所ぼかし） |
| **`@Aul2Box_Color.anm2`**（10 節） | `Aul2Box\色調補正` | **`@シネマ調色`**（シネマ AgX/Oklab 調色・GfxCore 映画ポスト［Bloom/7 波長収差/LUT］・定番 RGB/16 プリセット＋色バス・単色/デュオトーン・異方性 Kuwahara ＆粒子）、**`@グラデ地図`**（多点 Oklab グラデマップ・段数ポスタライズ・三/四色調・色彩循環 & 2D 空間グラデ）、**`@3DLUT`**（`.cube` 四面体 3D LUT & Wasserstein 色彩転写）、**`@減色と形態`**（Oklab 減色・K-Means++・モルフォロジー・適応二値化）、**`@ディザ二値`**（Otsu/Kittler 自動閾値・4 核誤差拡散・RGB 独立・ノイズ二値・ワイプ進行ディザ 11 種）、**`@ハレーション`**（デュアル層物理フィルムハレーション）、**`@階調カーブ`**（5 点単調スプライン・画像曲線・拡張対比・数値ガンマ・メタル反転・放物ネオン）、**`@色域ミキサ`**（3×4 RGB 行列・6 軸白黒・特定色域変換・CH 入替・帯域閾値・基準色変換）、**`@自動補正`**（FFI 256 階調 CDF 均等化・空間マスク明暗復元・照明均一化・3 種粒状化）、**`@環境馴染み`**（背景フレーム自動色馴染み・Oklab 環境同化＆自動逆光ライトラップ） |
| **`@Aul2Box_Fracture.anm2`**（5 節） | `Aul2Box\破壊分割` | **`@ガラス破砕`**（Voronoi 径向物理破砕 ＋ ひび割れガラス屈折）、**`@斬撃カット`**（一刀両断・平行・放射・乱角・同心円輪・多軸乱格子・3D 厚み＆縁リム光）、**`@ジグソー`**（4 段 C1 三次ベジェタブ・GPU 面取溝・3D 紙厚・方向時差飛散＆組立て）、**`@ドミノ倒壊`**（横・縦ドミノ・格子崩落・斜め崩落停止・6 面 3D ブロック厚み押出）、**`@燃焼と溶解`**（黒体放射 HDR 燃焼 ＋ 流体ドリップ溶解 ＋ 連通領域自動分割） |
| **`@Aul2Box_LayerBus.anm2`**（13 節） | `Aul2Box\レイヤ連携` | **`@残像遅延`**（最大 64 段・8DOF 軌道・Oklab 二色グラデ残像）、**`@共有バッファ`**（レイヤー間バッファ保存・読込・合成・マルチ画面 PiP）、**`@ボーンIK`**（2D/3D ボーンチェーン・FABRIK 逆運動学追従）、**`@疑似グループ`**（親送信・子遅延追従・クォータニオン公転）、**`@視差配置`**（深度連動マルチプレーン視差・見かけサイズ自動補正）、**`@前フレーム差`**（前後フレーム動き差分抽出・動きグロー）、**`@個別遅延`**（個別オブジェクト 10DOF 遅延・時間補正・時間ブレ・因果物理バネ追従）、**`@レイヤ連結線`**（クロスレイヤー＆個別オブジェクト 2D/3D 連結線・ベジェ曲線・円弧・星座網）、**`@2D投影追従`**（3D→2D カメラ透視投影 HUD 追従バス＆カメラ視線目標同期）、**`@範囲変化`**（クロスレイヤー＆個別オブジェクト放射近接フィールド変化：反発/吸引/手動）、**`@バス追従配置`**（テーブルセル自動入格＆ジグザグ筆跡先端追従）、**`@レイヤ連動駆動`**（運動量記録・目標プロパティ/効果駆動・音帯域駆動・鏡像親子）、**`@座標レイアウト槽`**（個別座標格納/再配置モーフ＆クロスレイヤーパラメータ送受信） |
| **`@Aul2Box_Layout3D.anm2`**（7 節） | `Aul2Box\3D配置` | **`@3D配列`**（黄金角球面 / 緯経球面 / 多角軌道 / 多角柱 UV / 3D 格子 / 段付円環 / 二重球面）、**`@3D螺旋軌道`**（PGA モーター ScLERP ＋ Bishop RMF スプライン ＋ 等弧長螺旋）、**`@3D貼付立体`**（レイヤー貼付 立方体 / 球体 / 円柱 / 円錐 / トーラス / 360° 全天球）、**`@追従目標点`**（現在レイヤー 3D 座標をカメラ自動追従バスへ公開）、**`@ベジェ移動`**（2 次/3 次/多段 3D ベジェ移動・等弧長匀速・接線向き・TA 文字整列）、**`@連番配列`**（位相差動画＆連番画像 格子・円形・乱数散乱・球状 3D 配列）、**`@3D円軌道`**（単層 X/Y/Z 軸 3D 円軌道・多角柱/円筒/球面マルチ UV マッピング） |
| **`@Aul2Box_Lens.anm2`**（11 節） | `Aul2Box\レンズ変形` | **`@パペット`**（超シンプル 2〜12 ピン剛性・深度ソート・Native/GPU MLS 変形）、**`@レンズ歪み`**（Brown-Conrady / 魚眼 / 光学補償 / 極座標 / 7 波長色収差 / ビネット）、**`@四点透視`**（DLT ホモグラフィ四点ピン補正）、**`@等角変形`**（解析 SampleGrad メビウス変換 / Droste 渦巻 / ポアンカレ双曲円板）、**`@タイル配置`**（AE モーションタイル & 4 方向シームレスミラー）、**`@光学波紋`**（ピンチ / ぷよ / 波紋 495 / 曲面巻 / 巻物 / 迷彩 / 背景屈折硝子球 / 猫目ボケ / 慣性揺れ / 3 方式 UV 変位 / **乱流ワープ**［Bridson SDF Curl・OpenSimplex2S・Voronoi・Gabor/Phasor・液化・POM・頁めくり］）、**`@伸縮と変形`**（各辺伸縮 / GPU 回転万華鏡 / 3D 蝶羽ばたき / 音多角形変形 / GPU 360° 方位ミラー）、**`@風揺れ布`**（振り子風揺れ＋横反復 / 4 辺固定 3D Simplex-fBm 旗なびき / GPU 格子揺らぎ）、**`@画像モーフ`**（双方向 MLS 2D 画像モーフ / 多角網 3D 変形 / GPU 多角境界弾性ぷるん）、**`@輝度伸縮光`**（GPU 輝度駆動放射伸縮押出 ＋ 体積光の壁投影）、**`@流体反応`**（2D MacCormack Navier-Stokes 流体インク煙霧＆Gray-Scott 反応拡散、自動 GPU→CPU→HLSL） |
| **`@Aul2Box_Light.anm2`**（6 節） | `Aul2Box\光とGI` | **`@2D間接光`**（GfxCore GPU Radiance Cascades GI ＋ JFA SDF 遮蔽 ＋ 2.5D ホライズン GTAO）、**`@体積光線`**（体積ゴッドレイ光芒 ＋ 水面波動コースティクス）、**`@プラズマ弧`**（SDF 輪郭プラズマ・電撃アーク）、**`@光学フレア`**（統合光学レンズフレア・アナモフィック光条・2.5D 法線 PBR 再照明＋虹彩・グロー再照明・プリズム光環・鏡面 SSR）、**`@3D光源`**（共有バス `_G._AUL2_BUS.lights3d` 3D 多灯光源配信：点・平行・体積スポット円錐可視化）、**`@3D材質光`**（共有 3D 光源バス連動 Blinn-Phong/GGX 鏡面照明・3D 硝子屈折・シャドウ着色） |
| **`@Aul2Box_Mask.anm2`**（11 節） | `Aul2Box\マスク合成` | **`@輝度マップ保存`**（ゼロコピー GPU 輝度・マスク退避 `cache:aul2_luma_1..16`）、**`@ハーフトーン抜`**（統合 8 形状解析 `fwidth` ハーフトーン抜［保存輝度 `t1` 直読］・5 形状多角モザイク抜［輝度マップ連動］・3〜16 頂点多角部分効果［モザイク/ぼかし/着色/発光/輪郭/切出/3D 抜出］）、**`@図形マスク`**（角丸 / 格子 / モザイク / 斜め帯 / 多角星 / 波形 / ノイズ / 保存輝度マスク）、**`@高度合成`**（HDR Oklab / Linear 42 種ブレンド・直接重畳・5 種 α クリップ＆α 加工）、**`@多帯域融合`**（Burt-Adelson ラプラシアンピラミッド & Screened Poisson シームレス融合）、**`@影とリム光`**（長投影 / 面光源影 / 真内側影 / 2D リム光 / JFA 精密 SDF 縁 / ニューモフ / 異層抜出縁 / 拡大縁）、**`@解析ワイプ`**（時計 / 放射ブラインド / 扇形 / 斜め / 輝度ワイプ）、**`@特殊クリップ`**（片側ぼかし / ギザ円 / 三角端切 / 斜め三角 / 切れ込み / 反転斜め / 斜め EX / 四角変形）、**`@筆跡マスク`**（最大 16 点スプライン筆跡ブラシマスク：表示抜/消去抜/軌跡塗）、**`@背景差分抜`**（GPU 背景差分クロマ/輝度キーイング・初 F 自動取得・スピル抑制）、**`@滑らか縁取`**（GPU 解析 SDF 滑らかメタボール多層縁取り・2 色グラデ枠・内外発光） |
| **`@Aul2Box_Motion.anm2`**（15 節） | `Aul2Box\動き演出` | **`@定番登場`**（TV オンオフ・弾性登場・伸縮・分割・カクカク）、**`@カード折紙`**（カード表裏・折り畳み・スライド切・Twitch・3D ページめくり・虹彩シャッター）、**`@展開と立方`**（直方体展開・ルービックキューブ・消失点空間・螺旋ツイスター）、**`@複製配列`**（直線/放射/格子/3D 螺旋/伸縮分割/波形複製/3D リピート）、**`@枠と輪郭`**（領域枠・GPU SDF アウトライン・輪郭追跡トレーサー）、**`@塗りと焦げ`**（ジグザグ塗り・スプリット・注ぎ T・オーラ放出・フィルム焦げ）、**`@硝子と斜影`**（背景透過 Aero すり硝子・自画すり硝子・斜線ハッチ影）、**`@分割登場`**（スライス・3D 回転・四角格子・明滅 入退場 4 種）、**`@スライド切替`**（多層時差カラー＆画像ワイプ 5 方式）、**`@動的グリッド`**（再帰 2D BSP モンドリアン/弁当グリッド・1D 伸縮フレックス・画像 BSP）、**`@巻物と渦3D`**（3D アルキメデス螺旋巻物・両開き 3D 扉・3D 渦漏斗メッシュ）、**`@周回と軌道`**（円移動・複数回転・CR ランダム軌道・層間同期振動・9 スライスパス変形・3D 軌跡帯貼付）、**`@パズル組替`**（15 パズル＆10 種格子組替・フラット図形バースト・多層幾何ダイヤ切替）、**`@弾幕と追向`**（放射壁反射弾幕・多波リング弾幕・BPM 格子明滅・移動ベクトル自動進行方向向き）、**`@Trackingライン適用`**（Easy 軌跡線アンカー・`@Trackingライン` バス上追従複製・異層レイヤ軌跡配置） |
| **`@Aul2Box_Particle.anm2`**（18 節） | `Aul2Box\粒子` | 万象パーティクルの寿命と力 · **`@粒子本体`**（現レイヤースプライト化エミッタ・単体描画 or 待機合成パイプ）、**`@発生パス`**（グリッド/球面/リング/ライン/螺旋/ハート）、**`@寿命と表裏`**（寿命スケール・フェード・表裏反転）、**`@回転と向`**（3D 回転・ビルボード・進行方向整列）、**`@風と乱流`**（重力・風・3D Curl・渦巻・空気抵抗）、**`@集結と引力`**（アンカー吸引反発・ファンネル集結）、**`@衝突バウンド`**（床面・側壁・球体バウンド）、**`@変色と音`**（Oklab 変色・色取得バス・音声連動）、**`@軌跡と線`**（リボン軌跡・近傍プレクサス連結線）、**`@粒子化崩解`**（ピクセル爆散 TA 対応・Voronoi 硝子砕散・MLS-MPM 4 材質連続体崩解）、**`@格子粒子`**（格子マスク粒子溶解・出現）、**`@粒子出力`**（子アニメ・深度ソート・合成・一括描画パイプライン統合レンダラ）、**`@粒子分裂`**（空中分裂・衝突分裂・円周球面公転・揺らぎ跳躍・急停止）、**`@粒子素材`**（マルチ素材供給：文字列分解・フォルダ連番・格子切抜・正多面体・硝子水滴）、**`@粒子衛星`**（衛星ファンネル・同心惑星環・螺旋周回）、**`@粒子時間場`**（LFO 時間伸縮・加減速曲線・凍結窓・逆行パルス） |
| **`@Aul2Box_Physics2D.anm2`**（1 節） | `Aul2Box\粒子` | **`@2D剛体`**（統合 2D 物理エンジン：決定論 2D 剛体 5 形状レイヤー接続 ＋ XPBD ボロノイ破砕 / XPBD クロス布 flag / XPBD 軟体スクイッシュ） |
| **`@Aul2Box_PixelCloud.anm2`**（5 節） | `Aul2Box\取色点群` | **`@色取得`**（画面取色・Oklab パレット抽出・クロスレイヤー色バス連携）、**`@点群変形`**（Sinkhorn 最適輸送・3D Hilbert 点群モーフィング）、**`@3D点群`**（3D 頂点点群・ワイヤーフレーム・星座リンク）、**`@モザイク画`**（プロシージャル・写真フォルダ照合・Perlin 多重モザイクアート）、**`@画素3D展開`**（統合 6 面ボクセル展開［HSLAUVWR・6 形状・プレクサス］・3D 破片散乱・レトロ 2.5D 立体・多層立体押出 `extrude_3d`） |
| **`@Aul2Box_Stylize.anm2`**（12 節） | `Aul2Box\スタイル` | **`@ランダムフィルタ`**（統合 2 閾値＋間隔エンジン 6 プリセット：ランダムラスター / ランダム色ずれ / Twitch 抽動 / 自動鏡ランダム帯変形 / ランダム明滅拡大 / カスタム閾値）、**`@油絵筆致`**（異方性 Kuwahara 油絵・解析カケアミ・3D GGX 点描）、**`@線画スケッチ`**（DoG / Scharr 線画・DomainTransform 鉛筆・ドライブラシ 12 種）、**`@ピクセル整列`**（Oklab 高速ピクセル整列・結晶モザイク・蜂の巣ベベル）、**`@デジタル崩壊`**（PCG グリッチ・走査線 Modulator・CrushJPG DCT 劣化）、**`@VHSテープ`**（物理 NTSC YIQ VHS アナログ劣化 & LED/CRT 低解像度）、**`@クラフト加工`**（エンボス・水彩滲み・切り絵・擦り硝子・セル調）、**`@ペン版画調`**（GPU 5 種版画スケッチ：ペン画・ノート紙・木炭画・石膏塗・8 方向ラフ画線）、**`@引き延ばし`**（3 帯中央伸縮・手動/自動方向ピクセル引伸し・端クランプ引伸し）、**`@等高線`**（勾配正規化アンチエイリアス等高線・段彩地形図・3D Z 積層テラス）、**`@質感トゥーン`**（統合網点＆漫画トゥーン：漫画スクリーントーン・CMYK 4 版/RGB/特色/新聞印刷網点・単色ハーフトーン）、**`@低ポリ幾何`**（ドロネー低ポリ三角分割・段差タイルモザイク・多軸色ずれ詳細・多段再標本モザイク） |
| **`@Aul2Box_Text.anm2`**（7 節） | `Aul2Box\文字演出` | **`@TA定番演出`**（統合テキストアニメーター：定番登場 27 種＋拡張演出 10 種＋自由配置・円形 6 種）、**`@文字グリッチ`**（暗号復号・文字化け・変換風）、**`@文字ビート`**（CQT 音高解析 ＋ 2 階バネ弾性 ＋ 発光フラッシュ）、**`@文字組版`**（カラオケ掃引 / エンドロール / 自動背景枠 / 波・円・螺旋 / 字間整列）、**`@TA空間場`**（統合 3D 空間場 5 種＋文字別 Oklab 着色・グラデ 4 種＋空間＆着色 1 パス複合）、**`@切抜枠文字`**（脅迫切抜風・5 種図形枠・吊り糸・折れ帯枠・帯ループ）、**`@文字統合`**（統合描画・中点連動・文字立方体・音ボクセル） |
| **`@Aul2Box_Utility.anm2`**（9 節） | `Aul2Box\便利機能` | **`@ドット拡大`**（整数ピクセル最近傍拡大・ピクセルグリッド表示）、**`@画面フィット`**（自動画面フィット・9 方向整列・整数倍率スナップ）、**`@XY微調整`**（独立 XY スケール・ピボット・クロップ・反転・精密座標回転）、**`@画像入出力`**（WIC 単一/連番読込・安全 PNG/BMP 書き出し）、**`@間引と素数`**（ストロボ間引きホールド・素数篩バッジ `prime_sieve`）、**`@スロット切替`**（フォルダ画像動画スロット回転・10 種シームレス遷移・乱数クリップ切替）、**`@4対3端埋め`**（4:3・縦動画の 16:9 ピラーボックス GPU ぼかし鏡像グラデ端埋め）、**`@可変動画`**（速度積分による可変速度・逆再生・往復ループ動画＆連番画像再生）、**`@中点無視設定`**（無視中点 CSV マスク・全体化・補間種を `_G._AUL2_BUS.ignore_mid` へ配信し `@中点無視` と連動） |

#### B. カスタムオブジェクト（`.obj2`：7 ファイル・41 サブスクリプト）

| ファイル名 | メニュー階層 | `@Section` サブスクリプト一覧と機能概要 |
|---|---|---|
| **`@Aul2Box_GFX.obj2`**（20 節） | `Aul2Box\図形生成` | **`@インク飛沫`**（粘性 smin スプラッタ）、**`@紙飛行機`**（3D 折紙飛行機・マルチカラー紙吹雪）、**`@スマート矢印`**（ベクタ SDF 矢印・曲線ベジェ矢印・円弧矢印・コールアウト）、**`@魔法陣HUD`**（幾何学魔法陣［輪文字・逆転星型 `{n/m}`］・SF ターゲットロック HUD）、**`@和柄模様`**（和柄＆グラフィック 8 種：市松・千鳥・交互矢がすり・麻の葉・4 色タータン・水玉・縞・ギンガム）、**`@装飾枠線`**（破線枠・CODE128 バーコード・ぐにゃ枠・もじゃ線・罫線・CAD 格子）、**`@分岐稲妻`**（再帰分岐稲妻プラズマ・HDR コロナ発光）、**`@時計と図表`**（時計［9 書式文字盤・ステップ秒針］・円/棒グラフ・任意 N シード対戦表・活動切替偽窓・5×7 ドット文字）、**`@レンズフレア光源`**（手動配置、先に描画される 3D 光源の番号、Mesh3D 光源レイヤーに対応。4 種の構成と 9 種の単体要素を選択でき、平行光は初期状態で無効）、**`@光学と質感`**（HLSL 6 種：きらり・二重虹輪・木漏れ日・ホログラム箔・老画ノイズ・日の出）、**`@動的図形`**（7 種：乱数ライン・波状の粒・乱数歩行・乱数輪・メーター・星と括弧・震え多角形）、**`@UI基本図形`**（HLSL 5 種：角丸四角・菱形・艶アクア枠・ピルラベル・3D 押ボタン）、**`@運動図形`**（4 種：転がる 2D 正多角形・転がる 3D 多面体・潰れ弾む物理球・うねるなめくじ）、**`@順次出現形`**（4 種：順次図形列・順次棒列・回転タービンブレード・六角ハチの巣格子）、**`@色彩スコープ`**（下層画面/共有槽 RGB 輝度ヒストグラム・波形モニタ・ベクトルスコープ）、**`@テーブル罫線`**（不均等分割・斜線・セル結合・見出塗・セル中心バス公開）、**`@造形図形`**（6 種：任意多角形 3D・22 型パズル片・ひょうたん・色相環・トランプ札・星軌と芒星）、**`@スプライト字`**（外部 PNG グリッド文字表・0 埋め数値 HUD カウンタ・カーニング/揃え）、**`@編集画面UI`**（タイムラインルーラー・多層クリップ・再生ヘッド・音声波形トラック・窓枠）、**`@計測補助`**（3D カメラ XYZ 軸・透視床格子・透過分度器・出力時自動非表示） |
| **`@Aul2Box_Model3D.obj2`**（3 節） | `Aul2Box\3D図形` | **`@3Dモデル`**（OBJ/PMD 読込・DQ 捩じり環スキン変形・PBR 立体［球/環/立方］・PCF 軟影・凹凸法線・布光沢・AgX）、**`@基本3D立体`**（8 種 PBR 基本立体 ＋ **`SDFレイマーチCSG`** プリセット［純 GPU HLSL 3D SDF 4 場面］）、**`@3Dトンネル`**（ファセット電脳トンネル＆トーラス飛行メッシュ・波歪み・線画/立体・距離霧） |
| **`@Aul2Box_PhysicsWorld.obj2`**（1 節） | `Aul2Box\粒子` | **`@2D物理場`**（2D 剛体物理ワールド管理：重力・境界壁・斜面地形・デバッグ枠、`@2D剛体` と連携） |
| **`@Aul2Box_Sim.obj2`**（4 節） | `Aul2Box\物理生成` | **`@10万粒子`**（AVX2 10 万 SoA 粒子・4 吸引子/渦流/Boids/SPH/3D 雨・JFA SDF 層衝突・Bishop RMF 3D 光帯）、**`@連結と群衆`**（空間ハッシュ Plexus 接続ネットワーク ＋ 3D Boids 群衆 ＋ 正多面体格子線）、**`@流体と波紋`**（2D MacCormack 流体煙霧 / 干渉波紋 / 虹彩シャボン玉 / 3D 雪・雨 / 集中線）、**`@連続体MPM`**（2D MLS-MPM 液体・ゼリー・雪・砂 ＋ 統一 XPBD 剛体・布・軟体・破砕） |
| **`@Aul2Box_Spectrum.obj2`**（4 節） | `Aul2Box\音図形` | **`@棒スペクトル`**（2D 棒・3D 立体・履歴波・3D 波帯 ＋ **84 帯 CQT 音階スペクトル**［棒+輪/曼荼羅/7 音域螺旋］・**12 音クロマグラム**・**スペクトログラム時系列**）、**`@円スペクトル`**（円形リングスペクトラム ＋ 12 音高クロマグラム輪 ＋ 3D 音声球）、**`@波形オシロ`**（ローリング時間波形オシロスコープ ＋ HDR 発光波形リボン）、**`@3D立体波形`**（3D 棒 / カラー板 / 線立方体 / リング道 / 同心円 / 球面波形 6 様式オーディオ立体描画） |
| **`@Aul2Box_Spline.obj2`**（5 節） | `Aul2Box\曲線パス` | **`@滑らか曲線`**（Catmull-Rom / ベジェ / TCB / NURBS ＋ 装飾ライン）、**`@3Dリボン`**（Bishop 双反射 RMF 3D リボン・円筒チューブ・螺旋/リサジュー ＋ PGA 捻り）、**`@移動軌跡線`**（リアルタイム移動履歴・目標バス追従・動的モーション軌跡リボン）、**`@ベジェ軌道`**（視覚マルチベジェ軌道エディタ・`@ベジェ速度` の軌道槽へ送信）、**`@Trackingライン`**（2D/3D 多頂点アンカー 7 軌道リボン/スタンプ＆`_G._AUL2_BUS.trackline` バス配信） |
| **`@Aul2Box_Text3D.obj2`**（5 節） | `Aul2Box\文字図形` | **`@立体文字`**（3D PBR 押出 ＋ 3ch MSDF ベクトル ＋ ネオン線画）、**`@ネオン面取字`**（解析 $C^2$ SDF ベベル ＋ 鏡面光沢 ＋ ネオン輪郭）、**`@パス文字`**（円弧・円周・正弦波・ベジェ曲線テキスト配置）、**`@打鍵変換`**（日本語 IME 打鍵・携帯マルチタップ・Unicode 符号ずらし・文字入替・乱数書体）、**`@自在文字配置`**（文字別書体・寸法・色・Z・RZ・縦横比 CSV 上書き＋最大 32 ドラッグアンカー＆3D 漂流） |

#### C. トラックバー移動方法・カメラ制御・シーンチェンジ（`.tra2` / `.cam2` / `.scn2`：3 ファイル・15 サブスクリプト）

| ファイル名 | カテゴリ / メニュー | `@Section` サブスクリプト一覧と機能概要 |
|---|---|---|
| **`@Aul2Box_Ease.tra2`**（5 節） | トラックバー移動方法 / `Aul2Box\イージング` | **`@解析補間`**（41 種 Penner / 向心 Catmull-Rom / TCB / Euler 螺旋クロソイド / 離散・滑・閾値乱数）、**`@物理バネ`**（AE 2×2 行列指数 2 次バネ物理・$C^1$ 終端閉包・ぽよよん超過弾み）、**`@ベジェ速度`**（AE 速度影響度・3 次ベジェ Newton-Raphson $10^{-15}$・視覚軌道槽連動）、**`@間引と音連動`**（ステップ間引き Posterize・音声バス連動 Audio-Link）、**`@中点無視`**（`@中点無視設定` と連動し指定中点を滑らかに貫通補間） |
| **`@Aul2Box_Camera.cam2`**（4 節） | カメラ制御 / `Aul2Box\カメラ` | **`@螺旋カメラ`**（3D PGA モーター螺旋補間 ScLERP・周回軌道・VMD 読込・首振り操作・レイヤ追従）、**`@カメラ揺れ`**（多周波減衰慣性 3D シェイク・手持ち呼吸ドリフト・スマホ揺れ）、**`@平行カメラ`**（超狭角 FOV 平行投影 Orthographic・等角アイソメトリック）、**`@自動追従`**（クロスレイヤー目標点自動追従・カメラ状態バス保存/読込相対補正） |
| **`@Aul2Box_Transition.scn2`**（6 節） | シーンチェンジ / `Aul2Box\切替演出` | **`@多帯域切替`**（Burt-Adelson 4 階層ラプラシアン多帯域融合）、**`@網点ディザ切`**（ハーフトーン網点・8×8 Bayer・Floyd-Steinberg 誤差拡散ワイプ・輝度非均一ディゾルブ）、**`@シャッター切`**（機械式多羽根シャッター・アイリス開閉・斜めブラインド）、**`@3D回転切替`**（立方体・深度入替・円筒・N 角柱回転・格子立方体反転・分割スライド）、**`@モザイク切替`**（モザイク T・グリッド矩形タイル・分割スライド）、**`@波紋と閃光切`**（有機リップル・ウィップパン・HDR 閃光・水玉虹彩・多中心同心水波紋） |

---

### 4.3 `[ExEdit_Plus]` 拡張編集補完スイート（5 ファイル・55 サブスクリプト） · 既存プロジェクト用

| ファイル | 種別 | 収録サブスクリプト（計 55 種） |
|---|---|---|
| **`@ExEdit_Plus.anm2`** | `.anm2`（25 節） | `震える` / `振り子` / `弾む` / `座標の拡大縮小(個別オブジェクト)` / `画面外から登場` / `ランダム方向から登場` / `拡大縮小して登場` / `ランダム間隔で落ちながら登場` / `弾んで登場` / `広がって登場` / `起き上がって登場` / `何処からともなく登場` / `反復移動` / `座標の回転(個別オブジェクト)` / `立方体(カメラ制御)` / `球体(カメラ制御)` / `砕け散る` / `点滅` / `点滅して登場` / `簡易変形` / `簡易変形(カメラ制御)` / `リール回転` / `万華鏡` / `円形配置` / `ランダム配置` |
| **`@ExEdit_Plus.obj2`** | `.obj2`（15 節） | `集中線` / `走査線` / `カウンター` / `レンズフレア` / `雲` / `星` / `雪` / `雨` / `ランダム小物配置(カメラ制御)` / `ライン(移動軌跡)` / `扇型` / `多角形` / `周辺ボケ光量` / `フレア` / `水面` |
| **`@ExEdit_Plus.cam2`** | `.cam2`（3 節） | `手ぶれ` / `目標中心回転` / `目標サイズ固定視野角` |
| **`@ExEdit_Plus.scn2`** | `.scn2`（10 節） | `発光` / `レンズブラー` / `ドア` / `起き上がる` / `リール回転(シーン)` / `図形ワイプ` / `図形で隠す` / `図形で隠す(放射)` / `砕け散る(シーン)` / `ページめくり` |
| **`@ExEdit_Plus.tra2`** | `.tra2`（2 節） | `補間移動` / `回転` |

### 4.4 ネイティブ `.aux2` プラグイン伴生スクリプト（7 本）

| # | ファイル | 種別 | 連携プラグイン | 概要 |
|---:|---|---|---|---|
| 1 | `[ColorIO]\ColorIO_ACES.anm2` | `.anm2` | `ColorIO.aux2` | 10 Log IDT × 7 ODT・Bradford WB・LGG・6 扇区カーブ・スコープ連携（未導入時は内嵌 HLSL 自動フォールバック） |
| 2 | `[CompKit]\CompKit_ProFX.anm2` | `.anm2` | `CompKit.aux2` | RSMB / 補間・Datamosh / SVGF / IBK キーヤー / 光学フレア / Z-Defocus / 平面スタビライザーの統合ブリッジ |
| 3 | `[PerfOpt]\PerfOpt_ProfilerHUD.anm2` | `.anm2` | `PerfOpt.aux2` | プレビュー画面上リアルタイム計測 HUD・LuaJIT Trace/NYI 診断・高速 GPU ベンチマーク比較 |
| 4 | `[SmartFX]\SmartFX_NeuralFX.anm2` | `.anm2` | `SmartFX.aux2` | Anime4K-v4・単眼深度 3D 再照明・ガイドマット・Joint NLM 降噪の統合ブリッジ（HLSL フォールバック付） |
| 5 | `[Mesh3D]\Mesh3D_HardwarePBR.obj2` | `.obj2` | `Mesh3D.aux2` | 4×MSAA PBR / ワイヤーフレーム / 法線 / 深度 / UV / 影ビュー切替対応の 3D エンジンブリッジ |
| 6 | `[ParticleFX]\ParticleFX_GPU.obj2` | `.obj2` | `ParticleFX.aux2` | GPU 100 万粒子・3D 体積雲・体積炎煙・深度対応ゴッドレイ霧の統合ブリッジ（HLSL フォールバック付） |
| 7 | `[TextVec]\TextVec_Motion.obj2` | `.obj2` | `TextVec.aux2` | SVG/Lottie・DirectWrite 可変フォント MTSDF 文字・MG シェイプレイヤーの統合ブリッジ（HLSL フォールバック付） |

---

## 5. パフォーマンス最適化・オフライン監査・トラブルシューティング

### 5.1 `PerfOpt` リアルタイム性能監視ドッキングパネルの活用

表示メニューから **`PerfOpt Performance Monitor`** を開くと、編集画面のリアルタイムボトルネックを可視化できます。
- **Frame Time (ms)**：1 フレーム処理時間の `EMA`・`P95`・`Max` を表示し、60 FPS 予算（`16.67 ms`）内に収まっているか即座に判断できます。
- **DXGI VRAM & Host RAM**：使用中 VRAM / OS 割当予算と宿主ワーキングセットを監視し、緑（`OK`）・琥珀（`WARN`）・赤（`CRIT`）で圧力レベルを警告します。
- **Top Hotspots**：重いフィルタ／スクリプト上位と **`RB`（GPU→CPU ピクセル読戻し回数）** を一覧表示。`RB > 0` で重い旧式スクリプトは `PerfOpt` 高速フィルタや HLSL スクリプトへ置換すると劇的に改善します。
- **ワンクリック操作**：`Audit Timeline`（タイムライン全体の重いぼかし・縁取り・読戻し箇所をスキャン）、`Purge VRAM Pool`（一時 VRAM プール即時解放＆全登録プラグインへ協調回収通知）、`Reset Stats`（統計リセット）。

### 5.2 自動検証・統合ビルド・`Tools/perfopt_cli.py` オフライン監査コマンド集

Python 3.9+ で実行できます（VS Code LuaLS 補完はルート `.luarc.json` + `Tools/LuaLS/` で自動有効化）：

```powershell
# 0. リポジトリ統合検証 & 同期監査 & ワンコマンド CMake + Ninja ビルド
python Tools/verify_all.py
python Tools/au2_sync_check.py
.\Tools\build_all.ps1 -RunTests

# 1. Script2 全体の静的監査＋実機 fxc.exe (/WX /Ges /O3) シェーダー検証
python Tools/perfopt_cli.py audit-scripts "C:\ProgramData\aviutl2\Script"

# 2. fxc を省略して LuaJIT / NaN / BOM を高速チェック（HIGH 以上のみ表示）
python Tools/perfopt_cli.py audit-scripts "C:\ProgramData\aviutl2\Script" --no-fxc --severity HIGH

# 3. ネイティブ .aux2 / .mod2 バイナリの PE セキュリティ強化＆AVX2 隔離チェック
python Tools/perfopt_cli.py audit-binaries "C:\ProgramData\aviutl2\Plugin"

# 4. 安全な自動修正のプレビュー＆適用（厳格 UTF-8 BOM なしで書き戻し）
python Tools/perfopt_cli.py fix --dry-run "C:\ProgramData\aviutl2\Script\MyPack"
python Tools/perfopt_cli.py fix --apply "C:\ProgramData\aviutl2\Script\MyPack"

# 5. 健全性スコアとホットスポット一覧を含む Markdown レポート出力
python Tools/perfopt_cli.py report "C:\ProgramData\aviutl2" -o au2_health_report.md
```

### 5.3 ログ確認とトラブルシューティング

AviUtl2 の起動・実行ログは **`C:\ProgramData\aviutl2\Log\`**（ポータブル版は `<exe_dir>\data\Log\`）に出力されます。

| 症状 | 主な原因 | 対処方法 |
|---|---|---|
| ドラッグ＆ドロップ後にメニューへ表示されない | AviUtl2 未再起動、または手動解凍時にフォルダ階層が 2 階層以上になっている | AviUtl2 を再起動する。`Script\` と `Plugin\` 配下は **1 階層サブフォルダまで** に収める |
| パラメータヘッダー修正後に「キャッシュクリア」が効かない | AviUtl2 の「キャッシュクリア」は Lua 本文と HLSL のみ再読込し、`--track@` 等の UI 宣言は再解析しない | ヘッダー指令を追加・変更した場合は必ず AviUtl2 を再起動する |
| ログに `RequiredVersion` 不足と出る | AviUtl2 本体が v2.00 beta35 (`2003500`) 未満 | AviUtl2 を最新安定版（v2.1.23+ 推奨）へ更新する |
| 内嵌 HLSL のコンパイルエラーが出る | 改変したシェーダーが AviUtl2 強制の `/WX`（警告をエラー扱い）に抵触 | `python Tools\perfopt_cli.py audit-scripts <対象>` で該当行と `X3556`/`X3577` を特定し修正する |
| `@連続体MPM` や `@3Dモデル` でネイティブモジュール不足と表示される | `Script\aul2box_core.mod2` または `Script\aul2box.lua` が `Script\` ルートに配置されていない | `aul2box.lua`・`aul2box_core.mod2`・`@Aul2Box_Shader.anm2` の 3 点を必ず `Script\` 直下に置く |
| `SmartFX` に指定した `.onnx` が読み込まれない | UNC ネットワークパス（NTLM 漏洩防止のためブロック）または DirectML 非対応環境 | `.onnx` ファイルをローカルディスクへ配置する。未指定でも内蔵 21 本の DXBC シェーダーが既定で稼働する |
| 4K 多層書き出し時に VRAM 使用量が高い | 複数プラグインの履歴フレームプールが同時に占有 | 「パフォーマンスモニター」で `Purge VRAM Pool` を押すか `編集 → キャッシュクリア` を実行。`ColorIO GPU Scopes` は `Sample Stride` を `2` または `4` に上げる |

不具合報告や機能要望は [GitHub Issues (`https://github.com/nsYW/Aul2Box/issues`)](https://github.com/nsYW/Aul2Box/issues) までお寄せください。最新情報は [Aul2Box GitHub リポジトリ](https://github.com/nsYW/Aul2Box) を参照してください。

## フレア、カードダンス、手ぶれ補正

- カスタムオブジェクトの **レンズフレア光源** を追加します。Mesh3D カメラ深度は同じカメラで先に描画したモデルに対応します。音量、低音、拍、光源付近の背景輝度で明るさを変えられます。テクスチャはローカルのライブラリを参照し、古い名前には近い画像を使う場合があります。
- メディアに **形状分割 → カードダンス** を追加し、まず「進行波」を選びます。現在の画像、レイヤー、外部画像、フラクタルノイズ、音域、拍でも駆動できます。画像の輝度を使うほか、RGB を各軸の移動と回転に割り当てられます。時差が負なら逆順に始まります。立上り時間を設定すると曲線が適用されます。
- CompKit の平面手ぶれ補正で **自動手ぶれ補正** を有効にし、先頭から順再生します。パンを保ちながら局所的な揺れを補正し、自動でクロップします。ズーム上限に達したら鏡像で端を補います。シークすると軌跡を再計算します。

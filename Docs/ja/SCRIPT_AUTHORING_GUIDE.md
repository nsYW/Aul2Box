# AviUtl2 + Aul2Box Script2 開発・最適化実践ガイド

> 以下の索引は v1.0.0 の番号を使用しています。RC4 で追加したスクリプト 2 ファイル、メニュー 7 項目、ネイティブ関数 2 つについては[移行ガイド（中国語）](../zh-CN/CLASSIC_COMPATIBILITY.md)をご覧ください。

> [English](../en/SCRIPT_AUTHORING_GUIDE.md) | [简体中文](../zh-CN/SCRIPT_AUTHORING_GUIDE.md) | **日本語** | [한국어](../ko/SCRIPT_AUTHORING_GUIDE.md) | [README に戻る](../../README.ja.md) | [ユーザーマニュアル](USER_MANUAL.md) | [API リファレンス](API_REFERENCE.md) | [GitHub](https://github.com/nsYW/Aul2Box)
>
> **AviUtl ExEdit2（AviUtl2 / LuaJIT 2.1 / D3D11 FP16 プレマルチプライド リニア HDR）** と **Aul2Box** を土台に、クラッシュゼロ・GC 引っかかりゼロ・厳格 HLSL 準拠の Script2 スクリプトを開発するための実践マニュアルです。
> 末尾の **6 本の実戦テンプレート** はすべて実機 `luaJIT.dll`（`$env:AVIUTL2_DIR` 経由）および Windows SDK `fxc.exe /WX /Ges /O3` で検証済みで、そのまま `%AppData%\Script\` へ配置して動かせます。

> **サードパーティ向けゼロロックイン推奨入口**：`local ok, aul2 = pcall(require, "aul2_sdk"); local obj = ok and aul2.wrap(obj) or obj`（任意で `{ accelerate = true }`）の 2 行で、標準 `obj.*` との互換性を保ったまま `obj:blur/glow/outline/quads/camera/light/audio_level/publish` や `aul2.math` / `aul2.engine` を利用できます（未導入環境では自動フォールバック）。詳細は [API リファレンス](API_REFERENCE.md) を参照してください。

---

## 目次

1. [AviUtl2 5 大スクリプト形式とヘッダー指令リファレンス](#1-aviutl2-5-大スクリプト形式とヘッダー指令リファレンス)
2. [実機検証で判明した 7 大落とし穴と鉄則](#2-実機検証で判明した-7-大落とし穴と鉄則)
3. [すぐ動かせる 6 本の実戦 Script2 テンプレート](#3-すぐ動かせる-6-本の実戦-script2-テンプレート)
4. [オフライン検証・統合ビルド・VS Code LuaLS 開発ワークフロー](#4-オフライン検証統合ビルドvs-code-luals-開発ワークフロー)

---

## 1. AviUtl2 5 大スクリプト形式とヘッダー指令リファレンス

### 1.1 5 大拡張子と役割

| 拡張子 | カテゴリ | 文字コード | 既定 VM | 主な入出力方法 |
|---|---|---|---|---|
| **`.anm2`** | アニメーション効果 / フィルタ（`--filter` でフィルタオブジェクト対応） | **UTF-8 BOM なし** | `luaJIT.dll` (2.1) | `obj.ox/oy/oz/rx/ry/rz/sx/sy/sz/alpha` の変更、または `obj.pixelshader` / `obj.computeshader` / `obj.drawpoly` |
| **`.obj2`** | カスタムオブジェクト（メディア源としてタイムライン配置） | **UTF-8 BOM なし** | `luaJIT.dll` (2.1) | `obj.load(...)` / `obj.setoption("drawtarget", ...)` / `obj.drawpoly(...)` |
| **`.tra2`** | トラックバー移動方法（任意トラックバーの補間曲線） | **UTF-8 BOM なし** | `luaJIT.dll` (2.1) | `obj.getpoint(...)` を読み、現在フレームの補間値を **`return`** |
| **`.cam2`** | カメラ制御効果 | **UTF-8 BOM なし** | `luaJIT.dll` (2.1) | `obj.getoption("camera_param")` / `obj.setoption("camera_param", cam)` |
| **`.scn2`** | シーンチェンジ | **UTF-8 BOM なし** | `luaJIT.dll` (2.1) | `obj.getvalue("scenechange")` (`0..1`) を読み、`object`（新画面）と `framebuffer`（旧画面）を合成 |

- **単一ファイル形式**：先頭に `@` を付けないファイル名（例：`MyEffect.anm2`）→ 内部正規キーは `MyEffect`。
- **マルチセクション形式**：ファイル名先頭に **`@`** を付け（例：`@MyPack.anm2`）、行頭 `@SubName` で区切ります → 内部正規キーは **`SubName@MyPack`**。このキーは `.aup2` プロジェクト保存・`.aul2` 翻訳セクション `[SubName@MyPack]`・クロススクリプトシェーダー指定 `entry@SubName@MyPack` で共通利用されます。

### 1.2 全ヘッダー指令一覧

すべての `--` ヘッダー指令は、各スクリプト（または各 `@SubName` セクション）の**最上部・実行可能 Lua コードより前**に記述します。

| 指令構文 | Lua での型・挙動 |
|---|---|
| `--track@var:ラベル,min,max,def[,step[,zeroName[,opScale]]]` | トラックバー数値。`step` は `1` / `0.1` / `0.01` / `0.001` 等、`zeroName` は 0 時の代替表示、`opScale <= 1.0` は操作幅縮小 |
| `--trackgroup@v1,v2[,v3]:保存キー` | 既宣言の 2〜3 本の `--track@` を連動グループ化（保存キーは UI 非表示） |
| `--check@var:ラベル,def` | **型の罠**：`def` が `0`/`1` なら Lua には **`number`**、 `true`/`false` なら **`boolean`** が渡る！ 判定は `(var == true or var == 1)` のように統一するか表記を厳格に揃えること |
| `--checksection@var:ラベル,defBool[,perSecBool]` | 中間点区間対応チェックボックス（`--hide@` 条件では区間モード有効時に値 `2`） |
| `--select@var:ラベル[=defVal],項目A=0,項目B=1,...` | コンボボックス。Lua には整数 `valN` が渡る |
| `--color@var:ラベル,def[,options]` | 色選択。`0xRRGGBB` / `0xAARRGGBB`（`alpha` 付）/ `nil`（`undefined` 付） |
| `--colorlist@var:L1[\|L2],d1[\|d2],maxNum[,options]` | 動的カラーリスト。1 始まり配列 `var[i].col`, `var[i].pos`（`undefined`/`position`/`fixed`/`alpha`） |
| `--file@var:ラベル` / `--folder@var:ラベル` | ファイル・フォルダ選択（パネルへの直接ドロップ対応、UTF-8 文字列） |
| `--font@var:ラベル,既定フォント` / `--figure@var:ラベル,既定図形` | フォント名・図形名選択（内蔵図形および SVG 対応） |
| `--text@var:ラベル,既定値` / `--string@var:ラベル,既定値` | 複数行 / 単一行テキスト（`"..."` で `\n`/`\t`/`\"`/`\\` エスケープ可） |
| `--value@var:ラベル,既定値` | 汎用値（数値・文字列・テーブル `{}` 等を自動判定、`obj.setanchor` の保存先によく使用） |
| `--data@name:byteSize` | 永続バイナリ領域（最大 16 KB、`local ptr, size = obj.data("name")` で `.mod2` 連携） |
| `--group[@var]:グループ名[,defaultOpenBool]` / `--group` | 折りたたみグループ開始・終了（命名グループは `--hide@` 制御可能） |
| `--separator[@var]:見出し` | 視覚区切り線 |
| `--hide@targetVar[:condVar(==\|~=\|>\|<)int]` | 条件付き非表示（`:cond` 省略で常時非表示。`condVar` には組み込みの **`filter`** (`0`/`1`), **`input`** (`0..3`), **`output`** (`0..3`) も利用可） |
| `--label:大分類[\小分類]` | 追加メニュー階層（バックスラッシュ `\` で区切る） |
| `--filter` | `.anm2` を **フィルタオブジェクト対応** として宣言（`obj.getinfo("filter") == true`） |
| `--information:説明文` / `--require:2003500` / `--hidemenu` / `--script:luaJIT` | スクリプト情報・最低宿主バージョン・メニュー非表示・VM 指定 |
| `--[[pixelshader@entry: ... ]]` / `--[[computeshader@entry: ... ]]` | 内嵌 HLSL 5.0 シェーダー（本文に `]]` を含む場合は `--[=[pixelshader@entry: ... ]=]` を使用） |
| `.tra2` 専用：`--twopoint` / `--speed:a,d` / `--timecontrol` / `--param:[ラベル[/check\|/select/A=0/B=1],]def` | 中間点無視・加減速初期値・時間制御・パラメータ（`obj.getpoint("param")` で順取得） |

> **`--filter` フィルタオブジェクト 5 ヶ条**：`obj.getinfo("filter") == true` の場合、(1) `object` バッファが現在のフレームバッファであり `framebuffer` は未定義、(2) **最終キャンバスサイズを変更禁止**（一時変更は必ず元に戻す）、(3) `obj.ox/oy/oz/rx/ry/rz/zoom/alpha` への副作用残留禁止、(4) `obj.draw()` 後も後続フィルタが走る、(5) 引数なし `obj.effect()` は無操作。

### 1.3 Aul2Box で実戦投入している AviUtl2 モダン Script2 API

Aul2Box の全 39 Script2 ファイルでは、AviUtl2 の最新ランタイム機能を積極的に活用しています。

| 機能 / API | Aul2Box での用途 | 推奨実装パターン |
|---|---|---|
| **`obj.computeshader`** (`cs_5_0`) | GPU ヒストグラム・波形・ベクトルスコープ・適応ディザ集計（`@Aul2Box_Color.anm2` と `@Aul2Box_GFX.obj2` に **5** 本内嵌） | `RWTexture2D` / `RWStructuredBuffer` UAV を結び `(ceil(w/16), ceil(h/16), 1)` で並列集計し、`obj.getpixeldata` 読戻しをゼロ化 |
| **`--filter`** | フィルタオブジェクト対応（9 ファイル / **55** 箇所） | `if not obj.getinfo("filter") then ... end` でサイズ変更や変形をガードし、`--hide@var:filter==1` で不要項目を自動非表示 |
| **`obj.getinfo("bpm_list")`** | タイムラインの BPM グリッドを直接取得（`@Aul2Box_Spectrum`・`@Aul2Box_Audio`・`@Aul2Box_Motion`・`@Aul2Box_Text`） | テンポ変化点 `{ {time=..., bpm=..., beat=...}, ... }` を参照し、外部音声解析なしで正確なビート同期モーションを構築 |
| **`obj.getinfo("saving")`** | 最終動画書き出し（`true`）と編集プレビュー（`false`）の判別（10 ファイル） | 書き出し時はデバッグ HUD を自動非表示にし、レイマーチ歩数や品質設定を自動で引き上げ |
| **`obj.scene_id`** | 複数シーン（Root / Scene 1..N）間のキャッシュ・物理プール衝突防止（10 ファイル） | 状態キーに `obj.scene_id` を必ず含める（例：`(obj.scene_id or 0) * 65536 + (obj.id or obj.layer or 0)`） |
| **`--group@` ＆ `--hide@`** | 折りたたみグループとモード連動 UI（29 ファイルで **343** 箇所の `--group@`・**670** 箇所の `--hide@`） | `--group@g_adv:詳細設定,false` のように命名し、`--hide@g_adv:mode~=2` 1 行でグループごと開閉制御 |

```lua
-- AviUtl2 モダン Script2 ランタイムガード雛形（マルチシーン隔離・出力品質切替・BPM 連携）
local is_filter = obj.getinfo("filter")
local is_saving = obj.getinfo("saving")
local scene_id  = obj.scene_id or 0
local state_key = (scene_id * 65536) + (obj.id or obj.layer or 0)
local steps     = is_saving and 64 or 24
local bpm_list  = obj.getinfo("bpm_list") -- タイムラインの BPM グリッド配列（未設定時は nil/空）
```

---

## 2. 実機検証で判明した 7 大落とし穴と鉄則

### 鉄則 1：グローバル一意キー衝突（異なる拡張子の同名 `@File` で同名 `@Section` 禁止）
AviUtl2 は `.aup2` 保存・`.aul2` 翻訳・クロススクリプトシェーダー解決に `<SubName>@<先頭@除去済みFileStem>` を使い、**拡張子（`.anm2`/`.scn2` 等）を含みません**。
- **NG**：`@MyPack.anm2` と `@MyPack.scn2` の両方に `@砕け散る` を置く → 正規キーが両方 `砕け散る@MyPack` となり設定・翻訳・シェーダーが衝突します。
- **OK**：`@ExEdit_Plus.anm2` は `@砕け散る`、`@ExEdit_Plus.scn2` は `@砕け散る(シーン)` のように必ず区別します。

### 鉄則 2：UTF-8 BOM なし・1 階層制限・`=` 禁止・簡潔な 2〜7 文字ラベル・キャッシュクリア境界
1. **UTF-8（BOM なし）厳守**：先頭に UTF-8 BOM (`EF BB BF`) が入ると、1 行目の `--track@` や `.aul2` の `[Language]` が解釈されず無言で失敗します。
2. **サブフォルダは 1 階層まで**：`Script\[MyPack]\Foo.anm2` は有効ですが、`Script\A\B\Foo.anm2` は無視されます。
3. **ラベル・選択肢内の `=` 文字禁止**：`.aul2` は INI 形式（`Key=Value`）のため、ラベルや `--select@` の項目名に余計な `=` を含めないでください。
4. **ラベルは 2〜7 文字で簡潔に設計**：AviUtl2 標準設定ダイアログのラベル列幅はコンパクトです。`@Aul2Box_*` のように `ピン数`・`変形方式`・`抜込進行`・`端保護` といった **2〜7 文字の簡潔な日本語** にしておくと、見切れゼロでプロ品質の操作性になります。
5. **「キャッシュクリア」でヘッダーは再読込されない**：`編集 → キャッシュクリア` は Lua コードと HLSL を再コンパイルしますが、`--track@` / `--select@` / `--hide@` などの UI 定義は再解析しません。ヘッダー編集後は必ず AviUtl2 を再起動してください。
6. **`obj.getpixeldata` / `obj.putpixeldata` 署名変更**：AviUtl2 の既定ピクセル形式は **`"rgba"`**（旧版の BGRA ではない）であり、引数省略は不可です。常に `local data, w, h = obj.getpixeldata("object", "rgba")` と `obj.putpixeldata("object", data, w, h, "rgba")` を明記してください。

### 鉄則 3：AviUtl2 軽量 `luaJIT.dll` サンドボックスの可否一覧
| API / モジュール | 状態 | 注意点 |
|---|---|---|
| `os` / `debug` / **`ffi.C`** | **削除・無効** | 任意システムコール防止のため宿主側で剥離済み |
| `require("ffi")`（配列・構造体・ポインタ） | **利用可能** | `ffi.new("float[?]", n)` や `ffi.cast("uint8_t*", data)` でゼロ GC 実装可能 |
| `bit` / `jit` / `jit.opt` / `jit.util` / `table.new` / `table.clear` / `string.buffer` | **利用可能** | `aul2box.lua` が `B._HAS_*` で安全検出・フォールバック済み |
| スクリプト制御（インライン） | **厳格サンドボックス** | `table`・`string`・`math` のみ許可（`require`/`ffi`/`io` 不可） |
| `require("mod")` パス解決 | **UTF-8 → CP932** | サブフォルダから `Script\aul2box.lua` を読む際は `obj.getinfo("script_path")` フォールバックを必ず使用 |

### 鉄則 4：LuaJIT ゼロ GC ＆ Trace Abort（NYI）回避・読戻し撲滅
1. **ホットループ内でクロージャ生成（`BC_FNEW`）や一時テーブル生成を禁止**：`pts[i] = {x, y, z}` や `table.sort(t, function(...) ... end)` を毎フレーム回さず、比較関数はトップレベルへ抽出し、`B.opt.SoAVec3` / `B.opt.Pool` / `B.opt.FrameArena` を活用します。
2. **ループ外へのローカルキャッシュ**：`local sin, cos, floor = math.sin, math.cos, math.floor` をループ前に束縛します。
3. **`pairs()`・`table.insert()`・ループ内 `string.format()` を避ける**：数値 `for i = 1, n`、`t[i] = v`、`B.opt.table_new`/`table_clear`、`B.opt.memo_hash(...)` を使います。
4. **不要な `getpixeldata` / `putpixeldata` を撲滅**：1080p–4K の同期 PCIe 読戻しは 1 回で **4.5〜9 ms** 消費します。ピクセル処理は `--[[pixelshader@...]]` または `@Aul2Box_Shader` / `.aux2`＋`B.opt.PingPong`＋`B.opt.shader_pack` で GPU 完結させてください。
5. **実測プロファイル**：開発中は `B.opt.trace_audit.start()` / `readback_audit_start()` で NYI や読戻しを必ず潰します。

### 鉄則 5：`NaN` / `±Inf` 防護とトラックバー手動入力 DoS 対策
AviUtl2 ではユーザーがトラックバー数値欄へ `99999999` や数式エラーの `0/0` を手入力できます。
- **通常の `math.min` / `math.max` や `<`/`>` は `NaN` を通過させてしまう**ため、必ず否定比較（または `B.clamp` / `B.safe_num`）を使用します。
- キャンバスサイズ（`<= 16384`、エフェクト用は `<= 4096`）、粒子数、反復回数、多角形分割数、ぼかし半径には **必ずハード上限クランプ** を掛けてください。

### 鉄則 6：厳格 HLSL 5.0（`0x00048800` = `/WX /Ges /O3`）と FP16 プレマルチプライドアルファ鉄則
AviUtl2 宿主は `D3DCompile(..., Flags1 = 0x00048800)`（**`/WX` 警告即エラー ＋ `/Ges` 厳格モード ＋ `/O3`**、`ps_5_0` / `cs_5_0`）でシェーダーをコンパイルします。**警告が 1 件でもあるとシェーダー全体が読み込み失敗します。**

| 致命的な罠 | NG 例 | OK 例 |
|---|---|---|
| `isnan` / `isinf` の `X3577` 警告 | `isnan(v) \|\| isinf(v)` | IEEE-754 ビットマスク：`(asuint(v) & 0x7F800000u) == 0x7F800000u` |
| 符号付き整数除算 `X3556` / 負底 `pow` `X3571` | `int q = idx / 4;` / `pow(x, p)` | 除算・剰余は **`uint`**、底は `pow(max(x, 1e-6), p)` |
| `normalize(0)` / `atan2(0,0)` の NaN | `normalize(v)` / `atan2(p.y, p.x)` | `(dot(v,v) > 1e-12) ? v * rsqrt(dot(v,v)) : float2(1,0)` / 距離判定後に `atan2` |
| ピクセルシェーダー引数署名違反 | 独自 `struct VS_OUT` | 宿主 `D3DReflect` 許可は `(float4 pos : SV_Position) : SV_Target` または `(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target` の 2 種のみ |
| `cbuffer` の 16 バイト境界ズレ | `float a; float3 col;` | すべて `float` スカラー宣言、または 4 float 単位で `pad0` 詰め |
| FP16 プレマルチプライドアルファ忘れ | `.rgb` に直接コントラスト・ガンマ適用 | **アンプリマルチプライ** `rgb = p.rgb / max(a, 1e-5)` → 色演算 → **リプリマルチプライ** `float4(rgb * a, a)` |

### 鉄則 7：`.aul2` `yyy::xxx` 名前空間規則 ＆ `B.bus` 積載・`cache:aul2_luma` GPU 受け渡し設計
1. **`.aul2` 差分言語パックの決定的な違い**：
   - パラメータに内部識別プレフィックス（例：`--track@r_rad:blur::半径,0,100,10,1`）を使った場合、UI ラベル翻訳節 **`[<CanonicalName>]`** には末尾のみ（`半径=ぼかし半径`）を書き、ツールチップ節 **`[Tips.<CanonicalName>]`** にはプレフィックス込み完全名（`blur::半径=ガウスぼかし半径を指定`）を書きます。
   - `--label:` メニュー階層は **`[Effect]`** 節で翻訳します（`[Script]` 節は存在しません）。コメント記号は `;` のみ（`#` 不可）、UTF-8 BOM なし、`[Language]` 節は 1 ファイル 1 個。
2. **`B.bus` 積載パイプライン＆ゼロコピー GPU 受け渡しパターン**：
   - **積載修飾（`@Aul2Box_Particle.anm2` 方式）**：上流で `local st = B.bus.particle_pipe(obj.layer, obj.frame, true)` により状態を生成し（`待機合成 = 1` の間は描画せず退避）、中間スクリプトは `B.bus.particle_pipe(obj.layer, obj.frame, false)` を取得して修飾子を追記、末尾レンダラが一括描画します（上限 256 エントリ・旧フレーム自動回収）。
   - **ゼロコピー GPU テクスチャ受け渡し（`cache:aul2_luma_1..16` 方式）**：送信側で `local cname = B.bus.luma_cache_name(slot)` を得て `obj.copybuffer(cname, "object")`（または `obj.pixelshader(..., cname, ...)`）で VRAM 上へ退避し `B.bus.set_luma(slot, { w=w, h=h, frame=obj.frame, cache=cname })` を記録。受信側は `B.bus.get_luma(slot)` で `cname` を参照し `obj.pixelshader("...", "object", { "object", cname }, ...)` の `t1` へ直結します（CPU 読戻し 0 バイト！）。

---

## 3. すぐ動かせる 6 本の実戦 Script2 テンプレート

> 以下 6 本はすべて実機 `luaJIT.dll`（`$env:AVIUTL2_DIR` 経由）および `fxc.exe /WX /Ges /O3` で検証済みです。拡張子通りに保存して `%AppData%\Script\` へ置けば即座に動作します。

### テンプレート 1：最小適応 UI フィルタ（`Demo_AdaptiveGrade.anm2`）

```lua
--information:Demo_AdaptiveGrade v1.0 — 適応 UI・NaN 安全・FP16 プレマルチプライド フィルタ雛形
--label:Aul2Box_Demo\基本
--filter
--select@mode:処理方式=0,露光と対比=0,周辺減光=1
--track@gain:露光倍率,0,400,100,0.5
--track@contrast:コントラスト,20,300,100,1
--track@vig_str:減光強度,0,100,40,1
--track@vig_rad:減光半径,10,150,75,1
--check@clamp_hdr:SDR制限,false
--hide@gain:mode~=0
--hide@contrast:mode~=0
--hide@vig_str:mode~=1
--hide@vig_rad:mode~=1

--[[pixelshader@ps_grade:
Texture2D src : register(t0);

cbuffer constant0 : register(b0) {
    float mode;
    float gain;
    float contrast;
    float clampHdr;
    float vigStr;
    float vigRad;
    float width;
    float height;
};

bool is_nonfinite(float v) {
    return (asuint(v) & 0x7F800000u) == 0x7F800000u;
}

float3 sanitize3(float3 v) {
    return float3(
        is_nonfinite(v.x) ? 0.0 : v.x,
        is_nonfinite(v.y) ? 0.0 : v.y,
        is_nonfinite(v.z) ? 0.0 : v.z
    );
}

float4 ps_grade(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target {
    int3 coord = int3(int(pos.x), int(pos.y), 0);
    float4 p = src.Load(coord);
    float a = is_nonfinite(p.a) ? 0.0 : saturate(p.a);
    float invA = (a > 1e-5) ? (1.0 / a) : 0.0;
    float3 rgb = sanitize3(p.rgb) * invA;

    if (mode < 0.5) {
        rgb = (rgb - 0.5) * contrast + 0.5;
        rgb *= gain;
    } else {
        float2 d = (uv - 0.5) * 2.0;
        float aspect = (height > 0.5) ? (width / height) : 1.0;
        d.x *= aspect;
        float r = length(d);
        float mask = 1.0 - smoothstep(vigRad * 0.5, max(vigRad, 0.05), r) * vigStr;
        rgb *= saturate(mask);
    }

    rgb = max(rgb, 0.0);
    if (clampHdr > 0.5) {
        rgb = min(rgb, 1.0);
    }
    return float4(rgb * a, a);
}
]]

local function safe_clamp(x, lo, hi, def)
    if type(x) ~= "number" or not (x >= lo and x <= hi) then
        if type(x) ~= "number" or x ~= x then
            return def
        end
        if x < lo then return lo end
        if x > hi then return hi end
        return def
    end
    return x
end

local m_val = math.floor(safe_clamp(mode, 0, 1, 0) + 0.5)
local g_val = safe_clamp(gain, 0, 400, 100) * 0.01
local c_val = safe_clamp(contrast, 20, 300, 100) * 0.01
local v_str = safe_clamp(vig_str, 0, 100, 40) * 0.01
local v_rad = safe_clamp(vig_rad, 10, 150, 75) * 0.01
local hdr_c = (clamp_hdr == true or clamp_hdr == 1) and 1.0 or 0.0
local w     = math.max(1, math.floor(safe_clamp(obj.w, 1, 16384, 1)))
local h     = math.max(1, math.floor(safe_clamp(obj.h, 1, 16384, 1)))

obj.pixelshader("ps_grade", "object", "object", {
    m_val, g_val, c_val, hdr_c,
    v_str, v_rad, w, h
}, "copy")
```

### テンプレート 2：`aul2box` + `@Aul2Box_Shader` + `B.bus` ゼロ分配多パス GPU フィルタ（`Demo_MultiPassGlow.anm2`）

```lua
--information:Demo_MultiPassGlow v1.0 — PingPong ゼロ分配多パス GPU & cache:aul2_luma 連携雛形
--label:Aul2Box_Demo\GPU管線
--filter
--track@bloom_int:発光強度,0,300,85,1
--track@bloom_th:発光閾値,0,400,80,1
--track@cas_str:CAS鮮鋭,0,100,35,1
--track@ev:露光EV,-4,4,0,0.05
--select@tm_mode:トーンマップ=0,AgX標準=0,PBR中立=1,ACES=2,無効=4
--track@save_slot:輝度保存槽,0,16,0,1

local function load_aul2box()
    local ok, mod = pcall(require, "aul2box")
    if ok and mod then return mod end
    if obj and type(obj.getinfo) == "function" then
        local sp = (obj.getinfo("script_path") or ""):gsub("[/\\]+$", "")
        if sp ~= "" then
            local old = package.path
            package.path = sp .. "\\?.lua;" .. sp .. "\\..\\?.lua;" .. old
            ok, mod = pcall(require, "aul2box")
            package.path = old
            if ok and mod then return mod end
        end
    end
    return nil
end

local B = load_aul2box()
if not B or not B.has_shader() then return end

local w     = B.clamp(math.floor(B.safe_num(obj.w, 1)), 1, 16384)
local h     = B.clamp(math.floor(B.safe_num(obj.h, 1)), 1, 16384)
local b_int = B.clamp(bloom_int, 0, 300) * 0.01
local b_th  = B.clamp(bloom_th, 0, 400) * 0.01
local c_str = B.clamp(cas_str, 0, 100) * 0.01
local ev_v  = B.clamp(ev, -4.0, 4.0)
local tm_v  = math.floor(B.clamp(tm_mode, 0, 4) + 0.5)
local s_id  = math.floor(B.clamp(save_slot, 0, 16) + 0.5)

local pp = B.opt.PingPong("cache:demo_pp0", "cache:demo_pp1")
local sp = B.opt.shader_pack

if b_int > 1e-4 then
    B.jimenez_bloom("object", "object", {
        w = w, h = h,
        threshold = b_th,
        soft_knee = 0.5,
        intensity = b_int,
        levels = 4,
    })
end

pp:begin("object")

if c_str > 1e-4 then
    pp:pixelshader(
        "cas_sharpen@FrontierVFX@Aul2Box_Shader",
        sp.pack4(w, h, c_str, 1.0),
        "copy", "clamp"
    )
end

pp:finish_into(
    "tonemap_color@CinematicPost@Aul2Box_Shader",
    "object",
    sp.pack12(
        tm_v, ev_v, 0.0, 0.0,
        1.0,  0.0,  1.0, 0.0,
        0.0,  0.0,  1.0, 0.0
    ),
    "copy", "clamp"
)

-- 任意：仕上げ後の VRAM テクスチャをゼロコピーで cache:aul2_luma_<slot> へ公開
if s_id >= 1 and B.bus then
    local cname = B.bus.luma_cache_name(s_id)
    obj.copybuffer(cname, "object")
    B.bus.set_luma(s_id, { cache = cname, w = w, h = h, frame = obj.frame or 0, chan = 0 })
end
```

### テンプレート 3：厳格 HLSL 5.0（`/WX /Ges /O3`）内嵌シェーダー（`Demo_StrictHLSL_ChromaVignette.anm2`）

```lua
--information:Demo_StrictHLSL_ChromaVignette v1.0 — 厳格 HLSL 5.0 & FP16 プレマルチプライド雛形
--label:Aul2Box_Demo\HLSL
--filter
--track@ca_px:径向色収差,0,40,6,0.1
--track@swirl_deg:周辺微旋,-45,45,0,0.5
--track@rings:階調段数,0,32,0,1
--color@tint:周辺色味,0x38bdf8

--[[pixelshader@ps_strict_fx:
Texture2D src : register(t0);
SamplerState smp : register(s0);

cbuffer constant0 : register(b0) {
    float width;
    float height;
    float caPx;
    float swirlRad;
    float rings;
    float tintR;
    float tintG;
    float tintB;
};

bool is_bad_f32(float v) {
    return (asuint(v) & 0x7F800000u) == 0x7F800000u;
}

float4 sanitize_premul(float4 c) {
    float a = is_bad_f32(c.a) ? 0.0 : saturate(c.a);
    float r = is_bad_f32(c.r) ? 0.0 : max(c.r, 0.0);
    float g = is_bad_f32(c.g) ? 0.0 : max(c.g, 0.0);
    float b = is_bad_f32(c.b) ? 0.0 : max(c.b, 0.0);
    return float4(r, g, b, a);
}

float2 safe_dir(float2 v) {
    float len2 = dot(v, v);
    return (len2 > 1e-12) ? (v * rsqrt(len2)) : float2(1.0, 0.0);
}

float safe_atan2(float y, float x) {
    return ((x * x + y * y) > 1e-12) ? atan2(y, x) : 0.0;
}

float4 ps_strict_fx(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target {
    float2 invRes = float2(1.0 / max(width, 1.0), 1.0 / max(height, 1.0));
    float2 p = uv - 0.5;
    float r = length(p);
    float ang = safe_atan2(p.y, p.x) + swirlRad * r * r;
    float2 uvRot = float2(cos(ang), sin(ang)) * r + 0.5;

    float2 dir = safe_dir(p) * (caPx * r) * invRes;
    float4 cR = sanitize_premul(src.Sample(smp, uvRot + dir));
    float4 cG = sanitize_premul(src.Sample(smp, uvRot));
    float4 cB = sanitize_premul(src.Sample(smp, uvRot - dir));

    float a = saturate((cR.a + cG.a + cB.a) * (1.0 / 3.0));
    if (a <= 1e-5) {
        return float4(0.0, 0.0, 0.0, 0.0);
    }

    float3 rgb = float3(
        (cR.a > 1e-5) ? (cR.r / cR.a) : 0.0,
        (cG.a > 1e-5) ? (cG.g / cG.a) : 0.0,
        (cB.a > 1e-5) ? (cB.b / cB.a) : 0.0
    );

    uint steps = uint(max(rings, 0.0));
    if (steps >= 2u) {
        uint denom = steps - 1u;
        float fDenom = float(denom);
        rgb = floor(saturate(rgb) * fDenom + 0.5) / fDenom;
    }

    float edgeW = saturate(r * 1.41421356);
    float3 tintCol = float3(tintR, tintG, tintB);
    rgb = lerp(rgb, rgb * (0.65 + 0.70 * tintCol), edgeW * edgeW * 0.5);

    return float4(max(rgb, 0.0) * a, a);
}
]]

local function safe_num(v, lo, hi, def)
    if type(v) ~= "number" or v ~= v then return def end
    if v < lo then return lo end
    if v > hi then return hi end
    return v
end

local w   = math.max(1, math.floor(safe_num(obj.w, 1, 16384, 1)))
local h   = math.max(1, math.floor(safe_num(obj.h, 1, 16384, 1)))
local ca  = safe_num(ca_px, 0, 40, 6)
local sw  = safe_num(swirl_deg, -45, 45, 0) * (math.pi / 180.0)
local rg  = math.floor(safe_num(rings, 0, 32, 0) + 0.5)
local col = math.floor(safe_num(tint, 0, 0xFFFFFF, 0x38bdf8))
local tr  = (math.floor(col / 65536) % 256) / 255.0
local tg  = (math.floor(col / 256) % 256) / 255.0
local tb  = (col % 256) / 255.0

obj.pixelshader("ps_strict_fx", "object", "object", {
    w, h, ca, sw,
    rg, tr, tg, tb
}, "copy", "clamp")
```

### テンプレート 4：`B.pga` + `B.bishop_frame` 3D 無捻りリボン（`Demo_PGABishopRibbon.obj2`）

```lua
--information:Demo_PGABishopRibbon v1.0 — B.pga + B.bishop_frame 3D 無捻りリボン雛形
--label:Aul2Box_Demo\3D幾何
--track@radius:環半径,40,600,220,1
--track@ribbon_w:リボン幅,4,120,28,0.5
--track@segs:分割数,16,256,96,1
--track@twist_turns:螺旋捻り,-4,4,1,0.1
--track@rot_speed:回転速度,-360,360,45,1
--color@col_a:開始色,0x38bdf8
--color@col_b:終了色,0xf472b6

local function load_aul2box()
    local ok, mod = pcall(require, "aul2box")
    if ok and mod then return mod end
    if obj and type(obj.getinfo) == "function" then
        local sp = (obj.getinfo("script_path") or ""):gsub("[/\\]+$", "")
        if sp ~= "" then
            local old = package.path
            package.path = sp .. "\\?.lua;" .. sp .. "\\..\\?.lua;" .. old
            ok, mod = pcall(require, "aul2box")
            package.path = old
            if ok and mod then return mod end
        end
    end
    return nil
end

local B = load_aul2box()
if not B then return end

local sin, cos = math.sin, math.cos
local two_pi   = math.pi * 2.0

local R     = B.clamp(radius, 40, 600)
local halfW = B.clamp(ribbon_w, 4, 120) * 0.5
local N     = math.floor(B.clamp(segs, 16, 256) + 0.5)
local turns = B.clamp(twist_turns, -4, 4)
local spd   = B.clamp(rot_speed, -360, 360)
local t_sec = B.safe_num(obj.time, 0.0)

local pts = B.opt.table_new(N, 0)
for i = 1, N do
    local u = ((i - 1) / N) * two_pi
    pts[i] = {
        (sin(u) + 2.0 * sin(2.0 * u)) * (R * 0.38),
        (cos(u) - 2.0 * cos(2.0 * u)) * (R * 0.38),
        -sin(3.0 * u) * (R * 0.35),
    }
end

local frames = B.bishop_frame(pts, true, { 0.0, 1.0, 0.0 })
local m_start = B.pga.from_trs(0, 0, 0, 15, t_sec * spd, 0)
local m_end   = B.pga.from_trs(0, 0, 0, 35, t_sec * spd + 120, 20)
local m_pose  = B.pga.sclerp(m_start, m_end, 0.5 + 0.5 * sin(t_sec * 0.8))

local r1, g1, b1 = B.hex_to_rgb(col_a)
local r2, g2, b2 = B.hex_to_rgb(col_b)
local lr, lg, lb = B.oklab_lerp(r1, g1, b1, r2, g2, b2, 0.5 + 0.5 * sin(t_sec * 1.2))
obj.load("figure", "四角形", B.rgb_to_hex(lr, lg, lb), 64)

local batch = B.opt.poly_batch(N)
batch:begin(obj.w, obj.h)

local transform_point = B.pga.transform_point
for i = 1, N do
    local j = (i < N) and (i + 1) or 1
    local p0, p1 = pts[i], pts[j]
    local f0, f1 = frames[i], frames[j]

    local a0 = ((i - 1) / N) * two_pi * turns
    local a1 = (i / N) * two_pi * turns
    local c0, s0 = cos(a0), sin(a0)
    local c1, s1 = cos(a1), sin(a1)

    local n0x = (f0.r[1] * c0 + f0.s[1] * s0) * halfW
    local n0y = (f0.r[2] * c0 + f0.s[2] * s0) * halfW
    local n0z = (f0.r[3] * c0 + f0.s[3] * s0) * halfW

    local n1x = (f1.r[1] * c1 + f1.s[1] * s1) * halfW
    local n1y = (f1.r[2] * c1 + f1.s[2] * s1) * halfW
    local n1z = (f1.r[3] * c1 + f1.s[3] * s1) * halfW

    local x0, y0, z0 = transform_point(m_pose, p0[1] - n0x, p0[2] - n0y, p0[3] - n0z)
    local x1, y1, z1 = transform_point(m_pose, p0[1] + n0x, p0[2] + n0y, p0[3] + n0z)
    local x2, y2, z2 = transform_point(m_pose, p1[1] + n1x, p1[2] + n1y, p1[3] + n1z)
    local x3, y3, z3 = transform_point(m_pose, p1[1] - n1x, p1[2] - n1y, p1[3] - n1z)

    local u0 = (i - 1) / N
    local u1 = i / N
    batch:quad(x0, y0, z0, x1, y1, z1, x2, y2, z2, x3, y3, z3, u0, 0, u0, 1, u1, 1, u1, 0)
end

batch:flush(1.0)
```

### テンプレート 5：`B.spring` AE 物理バネ移動方法（`Demo_AESpring.tra2`）

```lua
--information:Demo_AESpring v1.0 — B.spring 2x2 行列指数バネ＆AE 速度ベジェ軌道雛形
--label:Aul2Box_Demo\移動方法
--speed:0,0
--param:曲線方式/select/2次バネ物理=0/AE速度ベジェ=1,0
--param:周波数Hz／Out影響%,2.5
--param:減衰比／In影響%,0.45
--param:応答r／終端平滑,0.0
--param:全区間通算/check,0

local function load_aul2box()
    local ok, mod = pcall(require, "aul2box")
    if ok and mod then return mod end
    if obj and type(obj.getinfo) == "function" then
        local sp = (obj.getinfo("script_path") or ""):gsub("[/\\]+$", "")
        if sp ~= "" then
            local old = package.path
            package.path = sp .. "\\?.lua;" .. sp .. "\\..\\?.lua;" .. old
            ok, mod = pcall(require, "aul2box")
            package.path = old
            if ok and mod then return mod end
        end
    end
    return nil
end

local B = load_aul2box()
local mode, p1, p2, p3, span_all = obj.getpoint("param")

local function snum(v, lo, hi, def)
    local n = tonumber(v)
    if type(n) ~= "number" or n ~= n then return def end
    if n < lo then return lo end
    if n > hi then return hi end
    return n
end

local num = obj.getpoint("num") or 2
if num < 2 then return obj.getpoint(0) or 0.0 end

local is_span = (snum(span_all, 0, 1, 0) >= 0.5)
local idx, frac
if is_span then
    local t_now = obj.getpoint("time") or 0.0
    local t0    = obj.getpoint("time", 0) or 0.0
    local t1    = obj.getpoint("time", num - 1) or 1.0
    local dur   = math.max(t1 - t0, 1e-6)
    idx  = 0
    frac = snum((t_now - t0) / dur, 0.0, 1.0, 0.0)
else
    local raw_i = obj.getpoint("index") or 0.0
    idx  = math.floor(raw_i)
    if idx < 0 then idx = 0 end
    if idx > num - 2 then idx = num - 2 end
    frac = snum(raw_i - idx, 0.0, 1.0, 0.0)
end

local v0 = obj.getpoint(idx) or 0.0
local v1 = obj.getpoint(is_span and (num - 1) or (idx + 1)) or v0
local m  = math.floor(snum(mode, 0, 1, 0) + 0.5)

local u = frac
if B and B.spring then
    if m == 0 then
        local freq = snum(p1, 0.1, 20.0, 2.5)
        local zeta = snum(p2, 0.05, 4.0, 0.45)
        local resp = snum(p3, -2.0, 4.0, 0.0)
        u = B.spring.unit_step(frac, freq, zeta, resp, true)
    else
        local out_inf = snum(p1, 1.0, 100.0, 65.0)
        local in_inf  = snum(p2, 1.0, 100.0, 65.0)
        local x1, y1, x2, y2 = B.spring.ae_influence_to_bezier(in_inf, 0.0, out_inf, 0.0, 1.0, 1.0)
        u = B.spring.bezier_eval_vel(frac, x1, y1, x2, y2)
    end
end

return v0 + (v1 - v0) * u
```

### テンプレート 6：`B.mpm` 2D MLS-MPM 4 材質連続体オブジェクト（`Demo_MLS_MPM.obj2`）

```lua
--information:Demo_MLS_MPM v1.0 — B.mpm 2D MLS-MPM 4 材質連続体物理オブジェクト雛形
--label:Aul2Box_Demo\物理
--track@canvas_w:キャンバス幅,128,1920,640,16
--track@canvas_h:キャンバス高,128,1080,360,16
--select@mat_id:連続体材質=1,液体=0,ゼリー=1,雪粘土=2,流砂=3
--track@grid_res:格子解像度,32,192,96,8
--track@max_p:最大粒子数,500,32000,4000,500
--track@grav_y:重力Y,-30,30,9.8,0.2
--track@young:ヤング率,100,200000,14000,200
--track@draw_rad:描画半径,1,10,3.0,0.2
--color@col_left:左色,0x38bdf8
--color@col_right:右色,0xf472b6

local function load_aul2box()
    local ok, mod = pcall(require, "aul2box")
    if ok and mod then return mod end
    if obj and type(obj.getinfo) == "function" then
        local sp = (obj.getinfo("script_path") or ""):gsub("[/\\]+$", "")
        if sp ~= "" then
            local old = package.path
            package.path = sp .. "\\?.lua;" .. sp .. "\\..\\?.lua;" .. old
            ok, mod = pcall(require, "aul2box")
            package.path = old
            if ok and mod then return mod end
        end
    end
    return nil
end

local B = load_aul2box()
if not B or not B.mpm or not B.mpm.available() then
    obj.setfont("MS UI Gothic", 28, 0, 0xffffff)
    obj.load("text", "Script\\aul2box_core.mod2 が必要です")
    return
end

local cw   = math.floor(B.clamp(canvas_w, 128, 1920) + 0.5)
local ch   = math.floor(B.clamp(canvas_h, 128, 1080) + 0.5)
local mat  = math.floor(B.clamp(mat_id, 0, 3) + 0.5)
local gres = math.floor(B.clamp(grid_res, 32, 192) + 0.5)
local mp   = math.floor(B.clamp(max_p, 500, 32000) + 0.5)
local gy   = B.clamp(grav_y, -30.0, 30.0)
local E_y  = B.clamp(young, 100.0, 200000.0)
local rad  = B.clamp(draw_rad, 1.0, 10.0)
local frm  = math.max(0, math.floor(B.safe_num(obj.frame, 0)))

_G._DEMO_MPM_POOL = _G._DEMO_MPM_POOL or {}
local key = tostring(obj.effect_id or obj.id or obj.layer or 0)
local sig = string.format("%d|%d|%d|%d|%d", mat, gres, mp, col_left or 0, col_right or 0)
local ent = _G._DEMO_MPM_POOL[key]

if not ent or ent.sig ~= sig then
    if ent and ent.h then
        B.mpm.destroy(ent.h)
    end
    local h = B.mpm.create(gres, mp)
    if not h then return end

    local core = B.core()
    local r1, g1, b1 = B.rgb_from_int(col_left or 0x38bdf8)
    local r2, g2, b2 = B.rgb_from_int(col_right or 0xf472b6)
    local spacing = 0.012
    core.mpm_add_rect(h, 0.16, 0.22, 0.42, 0.52, mat, r1, g1, b1,  1.6, -0.3, spacing)
    core.mpm_add_rect(h, 0.58, 0.22, 0.84, 0.52, mat, r2, g2, b2, -1.6, -0.3, spacing)

    ent = { h = h, sig = sig }
    _G._DEMO_MPM_POOL[key] = ent
end

B.mpm.step(ent.h, frm, 8, 0.0, gy, E_y, 0.22, 0.025, 0.0075, 35.0)

obj.setoption("drawtarget", "tempbuffer", cw, ch)
obj.clearbuffer("tempbuffer", cw, ch)
obj.copybuffer("object", "tempbuffer")
local pdata, pw, ph = obj.getpixeldata("object", "rgba")
if pdata and pw and ph then
    B.mpm.render(ent.h, pdata, pw, ph, rad)
    obj.putpixeldata("object", pdata, pw, ph, "rgba")
end
```

---

## 4. オフライン検証・統合ビルド・VS Code LuaLS 開発ワークフロー

Script2 やネイティブプラグインの作成・編集後は、AviUtl2 を起動する前にリポジトリルートで以下のポータブル検証パイプラインを実行することを推奨します（Windows PowerShell・ハードコードパス完全ゼロ）。

```powershell
# Step 1: 統合検証（Script2 指令・UTF-8/LF・全 288 Script2 HLSL の fxc.exe /WX /Ges /O3・luaJIT.dll・.aul2）
python Tools/verify_all.py
python Tools/au2_sync_check.py

# Step 2: Tools/perfopt_cli.py で LuaJIT GC / NYI / NaN / BOM / 読戻しと PE 加固を一括監査
python Tools/perfopt_cli.py audit-scripts "Script" --jobs 8
python Tools/perfopt_cli.py audit-binaries "Plugin"
python Tools/perfopt_cli.py fix --dry-run "MyPack"
python Tools/perfopt_cli.py fix --apply "MyPack"
python Tools/perfopt_cli.py report "MyPack" -o mypack_audit.md

# Step 3: $env:AVIUTL2_DIR 経由で実機 luaJIT.dll バイトコード構文チェック
$env:AVIUTL2_DIR = "C:\Program Files\AviUtl2"  # ご自身の AviUtl2 フォルダ（luaJIT.dll 所在）に合わせる
python -c "import ctypes, os, sys; dll=os.path.join(os.environ['AVIUTL2_DIR'],'luaJIT.dll'); lj=ctypes.CDLL(dll); lj.luaL_newstate.restype=ctypes.c_void_p; lj.luaL_loadbuffer.argtypes=[ctypes.c_void_p,ctypes.c_char_p,ctypes.c_size_t,ctypes.c_char_p]; lj.luaL_loadbuffer.restype=ctypes.c_int; L=lj.luaL_newstate(); raw=open(sys.argv[1],'rb').read(); rc=lj.luaL_loadbuffer(L,raw,len(raw),b'@check'); print('PASS' if rc==0 else f'FAIL rc={rc}'); sys.exit(rc)" "MyPack/Demo_PGABishopRibbon.obj2"

# Step 4: ワンコマンド統合 CMake + Ninja ビルド（VS 2022/2026・fxc.exe・Ninja を自動検出）
.\Tools\build_all.ps1
.\Tools\build_all.ps1 -RunTests
.\Tools\build_all.ps1 -Target CompKit
```

### VS Code LuaLS 補完セットアップ（`Tools/LuaLS/`）

`Tools/LuaLS/` には AviUtl2 の `obj.*`、`aul2box.lua` 全 **25** セクション（`B.*`）、`aul2box_core.mod2` 全 **211** 関数、および全 **9** `.aux2` モジュールの LuaLS 型定義が同梱されています。プロジェクトルートに `.luarc.json` を配置すると VS Code で即座に補完と型検査が有効になります：

```json
{
  "$schema": "https://raw.githubusercontent.com/LuaLS/vscode-lua/master/setting/schema.json",
  "runtime.version": "LuaJIT",
  "workspace.library": [
    "Tools/LuaLS"
  ],
  "diagnostics.globals": [
    "obj"
  ]
}
```

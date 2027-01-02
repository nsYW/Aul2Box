# Aul2Box API リファレンス（LuaJIT / C++20 / HLSL 5.0 / C++ Bus SDK）

## Tier 1：推奨クイックスタート（`aul2.wrap(obj)` 非侵襲エンパワーメント・ゼロロックイン）

サードパーティ製スクリプトでは `Script/aul2_sdk.lua` を第一の入口として推奨します。わずか 2 行で AviUtl2 標準の `obj.*` に Aul2Box 機能を融合でき、Aul2Box 未導入環境でも標準 `obj` と決定論的 Lua 演算へ自動フォールバックします（**ゼロロックイン**）：

```lua
local ok, aul2 = pcall(require, "aul2_sdk")
local obj = ok and aul2.wrap(obj) or obj
-- 任意で透過高速化を有効化：local obj = ok and aul2.wrap(obj, { accelerate = true }) or obj

if obj.blur then
    obj:blur(24)
    obj:glow({ intensity = 1.2, radius = 20 })
else
    obj.effect("ぼかし", "範囲", 24)
end
```

- **`obj:` に追加されるメソッド一覧**（従来の `obj.draw` / `obj.effect` / `obj.ox` などの読み書きはそのまま維持され、`aul2.unwrap(obj)` で元のホスト `obj` を取得できます）：
  - **高速 GPU フィルタ・統計**：`obj:blur(radius[, opts])` · `obj:glow([opts])` · `obj:outline([opts])` · `obj:chromakey([opts])` · `obj:noise([opts])` · `obj:resize([opts])` · `obj:stats([alpha_threshold])`
  - **ゼロ GC クワッド一括描画**：`obj:quads([capacity])`（`:add` / `:add_rect` / `:flush`）
  - **統合 3D カメラ（編集視点同期含む）・光源・投影**：`obj:camera()` · `obj:light([slot])` · `obj:project(wx, wy, wz[, cam])`
  - **共有音声レベル・BPM**：`obj:audio_level([band, source, layer])` · `obj:bpm([source, layer])`
  - **同一フレーム零コピー共有・ピンポン描画**：`obj:publish(slot[, src])` · `obj:read(slot[, dst])` · `obj:pingpong([buf_a, buf_b])`
- **任意の `{ accelerate = true }`**：標準の `obj.effect("ぼかし" / "発光" / "縁取り" / "クロマキー" / "ノイズ", ...)` を条件一致時にネイティブ高速パスへ透過切替し（非対応時はホストへ安全フォールバック）、編集カメラ時の `obj.getoption("camera_param")` も同期します。
- **決定論的数学・共有エンジンファサード**：
  - `aul2.math`：`clamp` · `lerp` · `smoothstep` · `rand01` · `ease` · `bezier_lut` · `fbm3` · `quat`
  - `aul2.engine`：`path` · `field93` · `cloner` · `mask` · `vector` · `warp_core` · `fluid_field` · `track` · `time_delay` · `mod` · `scene3d`

---

## Tier 2：汎用ユーティリティ（`B.common` 24 関数＋短縮名 12 グループ）

より詳細な演算・シェーダー制御には `local B = require("aul2box")` を使用します。`B.common` からよく使う 24 個の関数を、`B.api` から 48 グループの操作を選べます。12 グループには `B` 直下の短縮名もあります。従来の Lua 関数とネイティブの登録項目 **340** 件も利用できます。

単発の描画には `obj.draw(...)`、軽い効果には `obj.effect(...)` を使います。一括描画には `local B = require("aul2box")` の後に `local obj = B.bind(obj)` を指定します。この二つのホスト関数はそのままで、複数面の `drawpoly` とサンプリング設定を処理します。`B.unbind(obj)` で元のオブジェクトに戻ります。部分書き込み時は二重描画を防ぐためエラーになります。

六つの `vm_*` 関数は C++20 で実装し、実行時に AVX2 または SSE2 を選択します。Lua はホストが実行し、ライブラリの読み込み時に JIT 設定を変更しません。イージングの一括計算には `B.motion("batch", ...)` を使います。`B.render.effect(obj, name, ...)` は発光と広範囲のぼかし用です。ぼかしは範囲 16 以上、中心をずらした放射ブラーは範囲 40 以上で画像サイズなどの条件を満たすとネイティブ処理を試みます。

カメラ制御下では単一オブジェクトの `obj.draw` とテクスチャまたは頂点色を使う `obj.drawpoly` を Mesh3D に送信できます。ビルボードの 1 はヨー、2 はヨーとピッチ、3 は全回転を打ち消します。画像 1 枚または三角形・四角形 1 個で 13 種の画面合成を扱えます。複数図形の特殊合成は、正面を向いた平面、重なりのないタイル、奥行きの異なる独立した描画に対応します。奥行きが異なる場合は、三角形 128 個または四角形 64 個までを一括処理できます。投影範囲が重ならない三角形は一度に描画し、それ以外は GPU がピクセルごとに並べ替えます。カメラが回転しても、同一平面の通常の画像ではレイヤー番号が大きい方を手前に描画します。同じレイヤーでは後の描画を優先します。奥行きが異なる場合は近い方が手前になります。入れ子のグループ内で分割された画像の前後関係を確定できない場合はホストに任せます。同一平面の重なり部分ではホストと色が異なる場合があります。

各行は画像効果で個別に使えます。ガウスの半径はピクセル単位の標準偏差です。方向ブラーは角度とピクセル数、渦は回転角と画像の高さの半分に対する半径の割合を指定します。強さが 0 なら元の画像を保ちます。

```lua
local B = require("aul2box")
B.blur("gaussian", {radius=20})
B.blur("motion", {angle=45, length=50})
B.warp("vortex", {strength=80})
```

画像とレイヤーはキャッシュ名、幅、高さを返し、失敗時は `nil` を返します。レイヤー番号は 1 から始まり、追加効果の適用前の現在フレームを読みます。複数の素材を同時に使う場合は別々のキャッシュ名を指定してください。

```lua
local B = require("aul2box")
local texture, w, h = B.source("layer", 3, "tone")
local image = B.source("image", "D:/texture.png", "paper")
if texture then
    B.composite("laplacian", "object", "object", texture, {})
end
```

下記のモジュール名で `capabilities` は機能、`status` は送信トークンの状態を調べます。`clear` は指定したモジュールの `clear_cache` のみを呼びます。モジュールやメソッドがなければ `nil` と理由を返します。未定義の操作名はエラーになります。ネイティブ操作は引数の順番と複数の戻り値を保持します。`prepare_*` はリクエストの準備だけを行います。

`core` · `gfx` · `audio` · `mesh3d` · `particlefx` · `smartfx` · `perfopt` · `colorio` · `compkit` · `textvec`

```lua
local B = require("aul2box")
local caps, err = B.api.module("capabilities", "gfx")
local r, g, b = B.color("from_hex", 0xff8040)
local t = B.common.saturate(0.5)
local u = B.motion("preset", 3, t, 0, 1, 1)
```

<details>
<summary>Tier 3：上級向け全量カタログ（<code>B.common</code> 24 ＋ <code>B.api</code> 48 グループ / ネイティブ 340 関数）</summary>

<!-- lua-api -->

- `B.common.clamp` · `B.common.saturate` · `B.common.lerp` · `B.common.rand01`
- `B.common.motion_time` · `B.common.motion_ease` · `B.common.ease` · `B.common.centripetal_catmull_rom`
- `B.common.hex_to_rgb` · `B.common.rgb_to_hex` · `B.common.oklab_lerp` · `B.common.rgb_to_oklab`
- `B.common.earcut` · `B.common.clip_polygon_halfplane` · `B.common.quat_from_euler_zyx_deg` · `B.common.quat_rotate`
- `B.common.external_map` · `B.common.dual_kawase_bloom` · `B.common.gpu_dispatch` · `B.common.capture_framebuffer`
- `B.common.read_audio_block` · `B.common.ring_spectrum` · `B.common.dynamics2_new` · `B.common.dynamics2_step`

| Lua | action |
|---|---|
| `B.api.module` | `has`, `list`, `capabilities`, `status`, `clear`, `check` |
| `B.api.source` / `B.source` | `image`, `layer`, `cache`, `framebuffer`, `open`, `save`, `directory` |
| `B.api.blur` / `B.blur` | `gaussian`, `motion`, `bokeh`, `shake`, `prepare` |
| `B.api.warp` / `B.warp` | `vortex`, `lens`, `mobius`, `poincare`, `turbulence`, `ewa`, `mls`, `page_curl`, `displace` |
| `B.api.composite` / `B.composite` | `laplacian`, `pigment`, `poisson`, `poisson_pixels`, `prepare_laplacian`, `prepare_roto`, `prepare_key`, `prepare_denoise`, `prepare_depth`, `prepare_flares` |
| `B.api.color` / `B.color` | `from_hex`, `to_hex`, `mix`, `delta`, `kelvin`, `lab`, `lch`, `srgb_to_linear`, `linear_to_srgb`, `rgb_to_oklab`, `oklab_to_rgb`, `rgb_to_oklch`, `oklch_to_rgb`, `rgb_to_jzazbz`, `jzazbz_to_rgb`, `ciede2000`, `transfer` |
| `B.api.noise` / `B.noise` | `texture`, `simplex2`, `simplex3`, `curl2`, `curl3`, `fbm`, `ridged2`, `ridged3`, `worley`, `blue_noise_2d`, `curl_noise_2d`, `curl_noise_3d`, `curl_noise_3d_batch`, `gabor_noise`, `perlin_worley`, `phasor_noise`, `simplex2s_2d`, `simplex2s_2d_batch`, `simplex2s_3d`, `simplex2s_3d_batch`, `simplex2s_4d`, `turb_jordan`, `turb_swiss`, `worley_smin` |
| `B.api.motion` / `B.motion` | `ease`, `preset`, `bezier`, `time`, `remaining`, `publish`, `slot`, `delay`, `cubic_bezier`, `bezier_lut`, `batch` |
| `B.api.particle` / `B.particle` | `register`, `plexus`, `animation`, `links`, `flight`, `boids_batch`, `integrate`, `create`, `emit`, `field`, `clear_fields`, `collider`, `step`, `boids`, `sph`, `ribbons`, `sort`, `stats`, `hash`, `render`, `prepare`, `prepare_clouds`, `prepare_fire_smoke` |
| `B.api.physics` / `B.physics` | `create`, `body`, `plane`, `joint`, `step`, `bodies`, `raycast`, `destroy` |
| `B.api.scene` / `B.scene` | `create`, `light`, `mesh`, `primitive`, `camera`, `render`, `camera_view`, `draw`, `host_view` |
| `B.api.material` / `B.material` | `set`, `bake`, `ibl`, `brdf` |
| `B.api.audio` / `B.audio` | `read`, `normalize`, `ring`, `level`, `media`, `tempo`, `block`, `analyze`, `fft`, `cqt`, `create`, `beats`, `sample`, `band`, `bus`, `lufs`, `register` |
| `B.api.light` | `bloom`, `jimenez`, `halation`, `bevel`, `plasma`, `shadow`, `glint`, `normal`, `relight`, `rays`, `caustics`, `dispersion`, `radiance`, `ssr`, `ao` |
| `B.api.filter` | `sharpen`, `vhs`, `kuwahara`, `classic`, `guided`, `inpaint`, `sort`, `resize`, `resize_into`, `seam` |
| `B.api.tone` | `aces`, `agx`, `neutral`, `batch`, `texture`, `prepare`, `open_grade`, `close_grade`, `toggle_grade`, `grade_visible`, `grade_slot`, `grade_version`, `grade_lut`, `grade_wheels`, `reset_grade`, `export_grade` |
| `B.api.palette` | `cluster`, `quantize`, `dither`, `blue`, `stbn` |
| `B.api.lut` | `create`, `load`, `eval`, `export`, `fill`, `apply`, `parse`, `make`, `upload`, `render`, `prepare`, `set` |
| `B.api.scope` | `stats`, `preferences`, `exr_layers`, `prepare`, `exr_select` |
| `B.api.analysis` | `edges`, `components`, `distance`, `features`, `skeleton`, `persistence` |
| `B.api.flow` | `compute`, `sample`, `stats`, `warp`, `prepare_retime`, `prepare_blur`, `prepare_uv` |
| `B.api.tracking` | `homography`, `ransac`, `align`, `phase`, `prepare`, `prepare_stabilizer`, `project` |
| `B.api.transform` | `dual_quat`, `pga`, `batch`, `slerp`, `squad`, `quat`, `euler`, `rotate` |
| `B.api.curve` | `catmull`, `bezier`, `derivative`, `length`, `table`, `sample`, `hobby`, `create`, `distance`, `nurbs_arclen` |
| `B.api.polygon` | `triangulate`, `clip`, `moments`, `geom_earcut`, `earcut_triangulate`, `cdt`, `boolean`, `voronoi`, `hull`, `offset`, `simplify`, `inset`, `orient2d`, `incircle`, `winding_2d`, `winding_3d` |
| `B.api.shape` | `morph`, `hilbert`, `match`, `contour`, `svg`, `stroke`, `split`, `tiles`, `objects`, `prepare`, `prepare_svg`, `info` |
| `B.api.text` | `msdf`, `outline`, `glyph`, `prepare`, `render_strokes`, `split_strokes`, `animate`, `glitch`, `beat` |
| `B.api.mesh` | `load`, `skin`, `extrude`, `bevel`, `subdivide`, `geodesic`, `frames`, `view`, `info`, `preload`, `prepare_geometry`, `prepare_render`, `depth_camera`, `scene_light`, `publish_light`, `render_light_3d` |
| `B.api.spatial` | `build`, `raycast`, `morton`, `hilbert`, `sample`, `distance`, `combine` |
| `B.api.deform` | `create`, `solve`, `points`, `puppet` |
| `B.api.ik` | `solve`, `limited`, `two_bone` |
| `B.api.animation` | `load`, `camera`, `free`, `entrance`, `grid`, `split` |
| `B.api.layout` | `pack`, `graph`, `relax`, `wfc` |
| `B.api.path` | `find`, `crowd`, `match` |
| `B.api.sample` | `sphere`, `disk`, `ign`, `r2` |
| `B.api.random` | `pcg`, `philox`, `uniform`, `create`, `next`, `float` |
| `B.api.signal` | `fft`, `inverse`, `create`, `update`, `smooth`, `one_euro_create`, `one_euro_step` |
| `B.api.dynamics` | `create`, `step`, `spring`, `new`, `advance` |
| `B.api.math` | `dual`, `eigen`, `svd2`, `svd3`, `primes`, `clamp`, `saturate`, `lerp` |
| `B.api.fluid` | `create`, `inject`, `obstacle`, `step`, `export`, `stats`, `helmholtz`, `vortex`, `frame`, `prepare`, `gpu`, `reaction` |
| `B.api.mpm` | `create`, `image`, `rect`, `clear`, `info`, `render`, `step`, `prepare` |
| `B.api.xpbd` | `create`, `cloth`, `rigid`, `soft`, `fracture`, `vertices`, `body`, `poly`, `hash`, `step` |
| `B.api.gpu` | `dispatch`, `params`, `prepare_agx_spectral`, `prepare_jfa_sdf`, `prepare_kawase_bloom`, `prepare_kuwahara`, `prepare_radiance_cascades`, `prepare_spectrum`, `prepare_chain`, `prepare_quads`, `prepare_shader`, `prepare_builtin`, `history_has`, `prepare_history_fetch`, `prepare_history_push`, `prepare_param_cache_fetch`, `prepare_param_cache_store`, `lens_preset`, `clear_vram` |
| `B.api.smart` | `inspect`, `prepare_anime4k`, `prepare_denoise`, `prepare_depth_relight`, `prepare_frame_interp`, `prepare_inpaint`, `prepare_matting` |
| `B.api.fast` | `prepare_anime4k`, `prepare_cas`, `prepare_glow`, `prepare_outline`, `prepare_noise_grain`, `prepare_oklab_key` |
| `B.api.metrics` | `histogram`, `stats`, `read`, `prepare`, `purge`, `time`, `alert`, `record` |
| `B.api.resource` | `destroy`, `is_valid`, `wrap`, `count`, `info`, `stats`, `purge`, `sse2`, `budget` |
| `B.api.clipboard` | `get`, `set` |

<!-- /lua-api -->

</details>

## 従来の参照番号

> 以下の索引は v1.0.0 の番号を使用しています。RC4 で追加したスクリプト 2 ファイル、メニュー 7 項目、ネイティブ関数 2 つについては[移行ガイド（中国語）](../zh-CN/CLASSIC_COMPATIBILITY.md)をご覧ください。

> [English](../en/API_REFERENCE.md) | [简体中文](../zh-CN/API_REFERENCE.md) | **日本語** | [한국어](../ko/API_REFERENCE.md) | [README に戻る](../../README.ja.md) | [ユーザーマニュアル](USER_MANUAL.md) | [Script2 開発ガイド](SCRIPT_AUTHORING_GUIDE.md) | [GitHub](https://github.com/nsYW/Aul2Box)
>
> **Aul2Box（`_Aul2Box_AviUtl2`）** が提供する 4 大開発者インターフェースの完全リファレンスです。すべての関数名・引数・戻り値・シェーダーレイアウト・C ABI シンボルは実ソースおよびバイナリから直接検証済みです。
> 1. **`Script/aul2box.lua`**（`local B = require("aul2box")`）：**25 セクション・271 トップレベルシンボル**（`B.opt` / `B.pga` / `B.mpm` / `B.bus` / `B.caps` / `B.harmony` / `B.utf8` / `B.time` / `B.poly` に加え、新搭載の 2D 数学・ベジェ・SDF・分光混色・レイアウト・ネイティブ群 `B.vec2` / `B.mat2d` / `B.mat3` / `B.aabb2`・`B.obb2`・`B.rect` / `B.bezier2` / `B.hobby_curve` / `B.sdf` / `B.mixbox` / `B.oklch_gamut_clip` / `B.blend2d` / `B.layout2d` / `B.geom2d_extra` / `B.phys2d`）
> 2. **`Script/aul2box_core.mod2`**（`obj.module("aul2box_core")`）：C++20 / AVX2 ネイティブエクスポート全 **221** 関数
> 3. **`Script/@Aul2Box_Shader.anm2`**：`--hidemenu` 全 **12 節 / 73 本の HLSL 5.0 シェーダー**（新規 `@SDF_IQ2D` 6 本含む）および `cbuffer constant0` 逐 float レイアウト
> 4. **9 ネイティブ `.aux2` プラグイン**：`obj.module(...)` 全 **97** Lua ブリッジ・`::Dispatch` ゼロコピー起動・**`NativeSrc/PublicSDK/aul2box_bus.hpp` v2.0**＆**`d3d11_state_guard.hpp`**

---

## 目次

- [Section 1 — `local B = require("aul2box")` LuaJIT 2.1 統一コアライブラリ](#section-1--local-b--requireaul2box-luajit-21-統一コアライブラリ)
  - [1.1 安全なロード定型・バージョン定数・遅延ネイティブ接続](#11-安全なロード定型バージョン定数遅延ネイティブ接続)
  - [1.2 NaN 安全スカラー数学・補間・32-bit ビット演算](#12-nan-安全スカラー数学補間32-bit-ビット演算)
  - [1.3 3D ベクトル・四元数・双四元数・自動微分デュアル数](#13-3d-ベクトル四元数双四元数自動微分デュアル数)
  - [1.4 色彩科学・物理シェーディング・トーンマップ・3D LUT](#14-色彩科学物理シェーディングトーンマップ3d-lut)
  - [1.5 ハッシュ・カウンタ型 PRNG・低食い違い列・プロシージャルノイズ](#15-ハッシュカウンタ型-prng低食い違い列プロシージャルノイズ)
  - [1.6 解析イージング・スプライン・IK・フィルタ](#16-解析イージングスプラインikフィルタ)
  - [1.7 先進幾何・モーション制御・連続体物理（`B.pga` / `B.bishop_frame` / `B.nurbs` / `B.clothoid` / `B.spring` / `B.mpm`）](#17-先進幾何モーション制御連続体物理bpga--bbishop_frame--bnurbs--bclothoid--bspring--bmpm)
  - [1.8 高水準 GPU シェーダーパイプライン（`@Aul2Box_Shader` ラッパー）](#18-高水準-gpu-シェーダーパイプラインaul2box_shader-ラッパー)
  - [1.9 ゼロ GC 最適化・メモリプール・プロファイラ（`B.opt`）](#19-ゼロ-gc-最適化メモリプールプロファイラbopt)
  - [1.10 クロスレイヤー通信バス（`B.bus`）とネイティブ能力検出（`B.caps` / `B.has_plugin`）](#110-クロスレイヤー通信バスbbusとネイティブ能力検出bcaps--bhas_plugin)
  - [1.11 配色調和（`B.harmony`）・UTF-8 CJK（`B.utf8`）・時間制御（`B.time`）・厳密 2D 多角形（`B.poly`）](#111-配色調和bharmonyutf-8-cjkbutf8時間制御btime厳密-2d-多角形bpoly)
  - [1.12 2D 数学・ベジェ・IQ SDF・分光混色・自動レイアウト・拡張 2D 幾何＆ネイティブ連携](#112-2d-数学ベジェiq-sdf分光混色自動レイアウト拡張-2d-幾何ネイティブ連携)
- [Section 2 — `obj.module("aul2box_core")` 全 221 C++20/AVX2 ネイティブ関数](#section-2--objmoduleaul2box_core-全-221-c20avx2-ネイティブ関数)
- [Section 3 — `@Aul2Box_Shader.anm2` 全 73 HLSL 5.0 シェーダー仕様](#section-3--aul2box_shaderanm2-全-73-hlsl-50-シェーダー仕様)
- [Section 4 — 9 `.aux2` Lua ブリッジ（全 97 関数）、`aul2box_bus.hpp` v2.0 ＆ `D3D11StateGuard`](#section-4--9-aux2-lua-ブリッジ全-97-関数aul2box_bushpp-v20--d3d11stateguard)

---

## Section 1 — `local B = require("aul2box")` LuaJIT 2.1 統一コアライブラリ

### 1.1 安全なロード定型・バージョン定数・遅延ネイティブ接続

AviUtl2 では第 1 階層サブフォルダ（例：`Script\[MyPack]\`）のスクリプト実行時に `package.path` が現在フォルダ基準になるため、以下のフォールバック付きローダーを推奨します。

```lua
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
```

#### 環境定数と能力フラグ

| シンボル | 型 | 内容 |
|---|---|---|
| `B._VERSION` / `B._NAME` / `B._TARGET` | `string` | `"1.0.0-au2"` / `"aul2box"` / `"AviUtl2"` |
| `B._HAS_JIT` / `_HAS_FFI` / `_HAS_BIT` | `boolean` | LuaJIT 2.1、`ffi`、`bit` の利用可否 |
| `B._HAS_TABLE_NEW` / `_HAS_TABLE_CLEAR` / `_HAS_STRING_BUFFER` | `boolean` | `table.new`、`table.clear`、`string.buffer` の利用可否 |
| `B._HAS_JIT_UTIL` / `_HAS_JIT_PROFILE` | `boolean` | `jit.util`、`jit.profile` の利用可否 |
| `B.raw_type(v)` | `function` | 元の `type` へのキャッシュ参照（JIT インライン最適化向き） |

#### 遅延ネイティブモジュール橋渡し

| シグネチャ | 戻り値 | 説明 |
|---|---|---|
| `B.core()` / `B.native()` | `table \| nil` | `obj.module("aul2box_core")` を初回のみ遅延バインドしキャッシュ（`B.native` は別名） |
| `B.gpu_native()` | `table \| nil` | `obj.module("GfxCore_GPU")` を遅延バインド |
| `B.audio_native()` | `table \| nil` | `obj.module("AudioKit_Bridge")` を遅延バインド |
| `B.reset_core_probe()` | `nil` | `aul2box_core` / `GfxCore_GPU` / `AudioKit_Bridge` / `B.caps` の検出キャッシュをリセット |
| `B.soundregister(path, layer, frame, length)` | `boolean \| nil` | `AudioKit_Bridge.soundregister` 経由でタイムラインへ Undo 対応の音声オブジェクトを安全追加 |
| `B.has_core()` / `B.has_native()` | `boolean` | `aul2box_core.mod2` の有無 |
| `B.has_gpu_native()` / `B.has_audio_native()` | `boolean` | `GfxCore.aux2` / `AudioKit.aux2` の有無 |
| `B.has_shader()` | `boolean` | 宿主の `obj.pixelshader` 対応可否 |

---

### 1.2 NaN 安全スカラー数学・補間・32-bit ビット演算

> **NaN 安全設計**：LuaJIT の `math.min` / `math.max` や通常の `<`/`>` 比較は `NaN` を素通しします。`aul2box.lua` は全面的に IEEE-754 **否定比較**（`not (x >= lo)` 等）を採用し、すべての `NaN` / `±Inf` / `nil` を安全な有限値へ収束させます。

| シグネチャ | 戻り値 | 説明 |
|---|---|---|
| `B.min(a, b, ...)` / `B.min_safe(a, b, ...)` | `number` | NaN を無視する最小値（2 引数高速パス＋可変長） |
| `B.max(a, b, ...)` / `B.max_safe(a, b, ...)` | `number` | NaN を無視する最大値 |
| `B.clamp(x, lo, hi)` / `B.clamp_safe(x, lo, hi)` | `number` | NaN 安全クランプ `[lo, hi]`（`x` が NaN のとき `lo`、逆転時は自動入替） |
| `B.saturate(x)` / `B.saturate_safe(x)` | `number` | NaN 安全 `[0.0, 1.0]` クランプ |
| `B.is_finite(x)` | `boolean` | 数値かつ非 `NaN` / 非 `±Inf` なら `true` |
| `B.safe_num(x, default)` | `number` | 有限なら `x`、それ以外は `default or 0.0` |
| `B.fast_div(a, b, default)` | `number` | ゼロ除算および非有限結果を保護した除算 |
| `B.in_bounds(x, y, w, h)` / `B.in_bounds1(x, y, w, h)` | `boolean` | 0 始まり `0 <= x < w` / 1 始まり `1 <= x <= w` の範囲判定（NaN は `false`） |
| `B.lerp(a, b, t)` | `number` | 線形補間（`t` が NaN なら `a`） |
| `B.smoothstep(edge0, edge1, x)` | `number` | 3 次エルミート $3t^2 - 2t^3$（1 引数呼び出し対応） |
| `B.smootherstep(edge0, edge1, x)` | `number` | Perlin 5 次 $C^2$ 滑らかステップ $6t^5 - 15t^4 + 10t^3$ |
| `B.cbrt(x)` | `number` | 負数対応の立方根（Oklab 変換に使用） |
| `B.fma_horner(x, c0, c1, ...)` | `number` | Horner 多項式評価（可変長または係数テーブル） |
| `B.band` / `B.bor` / `B.bxor` / `B.bnot` | `integer` | 32-bit ビット演算（`bit.*` 優先、非 LuaJIT 時は純 Lua フォールバック） |
| `B.lshift` / `B.rshift` / `B.arshift` / `B.tobit` / `B.shift(a, n)` | `integer` | 論理左/右シフト、算術右シフト、32-bit 符号付き変換、符号付き双方向シフト |

---

### 1.3 3D ベクトル・四元数・双四元数・自動微分デュアル数

#### アロケーションゼロの多値スカラー演算（ホットループ向け）

| シグネチャ | 戻り値 | 説明 |
|---|---|---|
| `B.vec3_add` / `vec3_sub(ax,ay,az, bx,by,bz)` | `x, y, z` | 3D ベクトル加減算 |
| `B.vec3_scale(ax,ay,az, s)` / `vec3_dot(a..., b...)` | `x, y, z` / `number` | スカラー倍 / 内積 |
| `B.vec3_cross(ax,ay,az, bx,by,bz)` | `x, y, z` | 外積 |
| `B.vec3_len_sq` / `vec3_len` / `vec3_normalize(ax,ay,az)` | `number` / `nx,ny,nz` | ノルム二乗 / 長さ / ゼロ安全正規化 |
| `B.vec3_lerp(a..., b..., t)` / `vec3_reflect(i..., n...)` | `x, y, z` | 線形補間 / 鏡面反射 $I - 2(I\cdot N)N$ |
| `B.quat_identity()` / `quat_normalize` / `quat_conj` / `quat_mul` | `w, x, y, z` | 単位・正規化・共役・Hamilton 積 |
| `B.quat_from_euler_zyx(rx, ry, rz)` / `_rad` / `_deg` | `w, x, y, z` | ZYX オイラー角 → 四元数（`_deg` は AviUtl2 `rx/ry/rz` 準拠） |
| `B.quat_to_euler_zyx(w, x, y, z)` / `_rad` / `_deg` | `rx, ry, rz` | 四元数 → ZYX オイラー角（ジンバルロック保護） |
| `B.quat_from_axis_angle(ax, ay, az, rad)` / `quat_rotate(w,qx,qy,qz, vx,vy,vz)` | `w,x,y,z` / `rx,ry,rz` | 軸角構築 / ベクトル回転 |
| `B.quat_slerp(q1..., q2..., t)` / `quat_shortest_arc(a..., b...)` | `w, x, y, z` | 最短経路 SLERP / 2 ベクトル間最短回転弧 |
| `B.rodrigues_rotate(vx,vy,vz, nx,ny,nz, rad)` | `rx, ry, rz` | Rodrigues 軸角回転 |

#### オブジェクト指向ラッパー：`B.Quat`・`B.DualQuat`・`B.Dual`

- **`B.quat(w, x, y, z)` / `B.Quat`**：`Quat.from_axis_angle`、`Quat.from_euler`、`Quat.slerp`、演算子 `*`、`:norm()`、`:normalize()`、`:conj()`、`:rotate_vec(vx,vy,vz)`、`:log()`、`:exp()`。
- **`B.dual_quat(qr, qd)` / `B.DualQuat`**：`DualQuat.from_rt(qr, tx, ty, tz)`、`DualQuat.blend(dqs, weights)`、`DualQuat.sclerp(a, b, t)`、`:normalize()`、`:translation()`、`:transform_point(px, py, pz)`。
- **`B.dual(v, d)` / `B.Dual`**（前進モード自動微分 $v + d\varepsilon$）：`+`, `-`, 単項 `-`, `*`, `/`, `^` 演算子と `Dual.sin` / `cos` / `tan` / `exp` / `log` / `sqrt` / `abs` / `smoothstep`。

---

### 1.4 色彩科学・物理シェーディング・トーンマップ・3D LUT

| シグネチャ | 戻り値 | 説明 |
|---|---|---|
| `B.srgb_to_linear(r[, g, b])` / `B.linear_to_srgb(r[, g, b])` | `1 or 3 numbers` | IEC 61966-2-1 sRGB ↔ リニア変換（スカラー・RGB 両対応） |
| `B.linear_rgb_to_oklab` / `B.oklab_to_linear_rgb` | `L,a,b` / `lr,lg,lb` | リニア Rec.709 ↔ Oklab |
| `B.rgb_to_oklab` / `B.oklab_to_rgb` | `L,a,b` / `r,g,b` | sRGB `[0,1]` ↔ Oklab |
| `B.rgb_to_oklch` / `B.oklch_to_rgb` | `L,C,h_rad` / `r,g,b` | sRGB `[0,1]` ↔ Oklch（`h` はラジアン） |
| `B.oklab_lerp` / `B.lerp_oklab(r1,g1,b1, r2,g2,b2, t)` | `r, g, b` | Oklab 知覚均等色補間 |
| `B.oklab_delta_e(r1,g1,b1, r2,g2,b2)` | `number` | Oklab 色差 $\Delta E$ |
| `B.rgb_to_jzazbz(r,g,b[, ref_nits=203])` / `B.jzazbz_to_rgb(...)` | `Jz,az,bz` / `r,g,b` | HDR 知覚均等色空間 JzAzBz |
| `B.ciede2000(L1,a1,b1, L2,a2,b2)` | `number` | 厳密 CIE $\Delta E_{00}$ 色差 |
| `B.blackbody_rgb(kelvin)` | `r, g, b` | 黒体放射色温度（1000 K – 40000 K） |
| `B.ggx_brdf(nx,ny,nz, vx,vy,vz, lx,ly,lz, rough, metallic, f0r,f0g,f0b)` | `r, g, b` | 等方性 GGX Cook-Torrance PBR 評価 |
| `B.aces_filmic(r, g, b)` | `r, g, b` | Narkowicz ACES Filmic トーンマップ |
| `B.tonemap_agx(r, g, b[, punchy])` | `r, g, b` | AgX シネマトーンマップ（`punchy=true` で高コントラスト） |
| `B.tonemap_pbr_neutral(r, g, b)` | `r, g, b` | 公式 **Khronos PBR Neutral (2024-05)** トーンマップ |
| `B.hex_to_rgb(col)` / `B.rgb_to_hex(r, g, b)` | `r,g,b [0,1]` / `0xRRGGBB` | 24-bit 整数色 ↔ 正規化 `[0,1]` RGB |
| `B.rgb_from_int(col)` / `B.rgb_to_int(r, g, b)` | `r,g,b [0,255]` / `0xRRGGBB` | 24-bit 整数色 ↔ 8-bit 整数分量 |
| `B.parse_cube_lut(filepath)` | `lut_tbl \| nil` | Adobe `.cube` 3D LUT パーサ（`{ size = N, data = {...} }`） |
| `B.make_procedural_lut(size, preset)` | `lut_tbl` | 3D LUT プロシージャル生成（`"teal_orange"`, `"kodak2383"`, `"cyberpunk"` 等） |
| `B.upload_lut3d_cache(lut, cache_name)` | `ok, N` | `(N*N) × N` 2D ストリップとして `cache:...` へ GPU アップロード |
| `B.apply_lut3d(target, src, lut_cache, opts)` | `boolean` | `lut3d_tetra@CinematicPost@Aul2Box_Shader` 四面体補間実行 |

---

### 1.5 ハッシュ・カウンタ型 PRNG・低食い違い列・プロシージャルノイズ

| シグネチャ | 戻り値 | 説明 |
|---|---|---|
| `B.hash_u32(x)` / `B.hash2(x, y[, seed])` / `B.hash3(x, y, z[, seed])` | `uint32` | ステートレス 32-bit アバランシェハッシュ |
| `B.rand01(seed, id, frame)` | `[0, 1)` | タイムライン往復で完全に決定論的なステートレス乱数 |
| `B.philox4x32(c0, c1, c2, c3, k0, k1)` | `r0,r1,r2,r3` | カウンタ型 Philox4×32-10 乱数 |
| `B.pcg32_new(seed, seq)` / `pcg32_next(st)` / `pcg32_float(st)` | `state` / `u32` / `[0,1)` | PCG32 ストリーム乱数 |
| `B.ign(x, y[, frame])` / `B.r2_seq(n)` | `[0,1)` / `u, v` | Interleaved Gradient Noise / Roberts 2D 黄金プラスチック低食い違い $R_2$ 列 |
| `B.simplex2` / `simplex2_grad` / `simplex3` / `simplex3_grad` | `val[, dx,dy[,dz]]` | 2D / 3D Simplex ノイズ＆解析勾配 |
| `B.simplex2s_2d(x,y[,seed])` / `simplex2s_3d(x,y,z[,seed])` | `val, dx, dy[, dz]` | OpenSimplex2S（`aul2box_core` 検出時は AVX2 委譲） |
| `B.curl2` / `B.curl3` / `B.curl_2d` / `B.curl_3d` | `vx, vy[, vz]` | 無発散 2D / 3D Curl 乱流場 |
| `B.fbm2` / `B.fbm3` / `B.ridged2` / `B.ridged3` / `B.domain_warp2` | `number` | fBm・Ridged 多重フラクタル・2 階ドメインワープ |
| `B.worley2(x, y[, jitter])` | `f1, f2` | 2D Worley セル距離ノイズ |

---

### 1.6 解析イージング・スプライン・IK・フィルタ

| シグネチャ / テーブル | 戻り値 | 説明 |
|---|---|---|
| `B.ease(id, t, b, c, d[, s, a, p, table_mode])` | `number` | 統一イージング入口（`id`: 名前または `1..41`、`table_mode`: `"detarame"` 既定 / `"original"`） |
| `B.motion_ease(obj, t, mode, id, slot, x1, y1, x2, y2)` | `number` | モード `1` は 51 項目です。`00` は最後まで保持、`01` は線形、`02–50` は 49 種類の非線形曲線です。`2` は共有スロット、`3` はベジェ制御点を使用します。 |
| `B.easing` | `table` | 番号付き 41 項目に加え、名前で指定できる項目が 7 つあります。`spring` は `outSpring`、`poleZero` は `secondOrder` の別名です。 |
| `B.ft_detarame` / `B.ft_original` | `table[1..41]` | コミュニティ標準番号順テーブル 2 種 |
| `B.centripetal_catmull_rom(t, p0x..p3z[, alpha=0.5])` / `B.catmull_rom_eval(p0..p3, u[, alpha])` | `x, y, z` | 向心 Catmull-Rom 3D スプライン（尖点・自己交差なし） |
| `B.bezier3_eval` / `B.bezier3_deriv` / `B.bezier3_arc_length` / `B.bezier3_invert_arc_length` | `number` | 3 次ベジェ評価・導関数・5 点 Gauss-Legendre 弧長積分＆等弧長逆算 |
| `B.arc_length_integrate(speed_fn, u0, u1)` / `B.arc_length_table(curve_fn, segs)` / `B.arc_length_eval(tbl, s_norm)` | `number` / `tbl` / `x,y,z` | 任意曲線の 5 点 GL 弧長テーブル構築＆等弧長サンプリング |
| `B.one_euro_new(f_min, beta, d_cutoff, x0)` / `B.one_euro_step(st, x, dt)` | `state` / `number` | Casiez 2012 適応ローパス One-Euro フィルタ |
| `B.fabrik_solve(joints, target[, iters, tol, pole])` | `joints_out` | 3D FABRIK 逆運動学（`aul2box_core.fabrik_solve` 自動委譲） |

---

### 1.7 先進幾何・モーション制御・連続体物理（`B.pga` / `B.bishop_frame` / `B.nurbs` / `B.clothoid` / `B.spring` / `B.mpm`）

#### A. 3D 射影幾何代数 $R_{3,0,1}$ モーター（`B.pga`）

| シグネチャ | 戻り値 | 説明 |
|---|---|---|
| `B.pga.new(s, e23, e31, e12, e01, e02, e03, e0123)` / `B.pga.identity()` | `Motor` | 8 成分剛体モーター構築（`m1 * m2` 演算子対応） |
| `B.pga.from_trs(tx,ty,tz, a,b,c[, d])` / `B.pga.from_axis_angle_trans(ax,ay,az, rad, tx,ty,tz)` | `Motor` | 平行移動＋回転（7 引数クォータニオン / 6 引数オイラー角度 / 3 引数並進のみ） |
| `B.pga.mul(m1, m2)` / `rev(m)` / `dual(m)` / `norm(m)` / `normalize(m)` | `Motor` | 幾何積・逆転・双対・Study 厳密正規化 |
| `B.pga.to_quat_trans(m)` / `to_mat4(m)` / `to_array(m)` / `from_array(a)` | 各種 | 四元数＆並進・16 要素行優先行列・8 要素配列への相互変換 |
| `B.pga.transform_point(m, px,py,pz)` / `transform_dir(m, vx,vy,vz)` | `x, y, z` | 18-FLOP サンドイッチ積点変換 / 方向ベクトル回転 |
| `B.pga.exp(w1,w2,w3, v1,v2,v3)` / `log(m)` / `sclerp(m0, m1, t)` / `karcher_mean(motors, weights)` | `Motor` / `bivec` | 特異点ゼロ解析 exp/log・双不変螺旋補間 ScLERP・$SE(3)$ リーマン平均 |

#### B. Bishop RMF・有理 NURBS・Clothoid・AE 物理バネ・汎用幾何

| シグネチャ | 戻り値 | 説明 |
|---|---|---|
| `B.rmf_double_reflection(...)` / `B.bishop_frame(pts[, closed, init_up])` / `B.rmf_frames(pts[, init_up])` | `frames[1..N]` | Wang (2008) 双反射 $O(h^4)$ 無捻りフレーム（閉曲線ホロノミー補償付、各要素 `{t, r, s}`） |
| `B.nurbs.new(pts, weights, knots, degree)` / `:eval(u)` / `:deriv1(u)` / `:deriv2(u)` / `:build_arclen(segs)` / `lut:arc_to_u(s)` | `NurbsCurve` 等 | 有理 B スプラインと 5 点 GL 等弧長反演（精度 $10^{-8} L$） |
| `B.clothoid.fresnel_cs(x)` / `fit_g1(x0,y0,th0, x1,y1,th1)` / `eval(seg, s)` | `C,S` / `seg` / `x,y,th,k` | Bertolazzi-Frego $G^1$ オイラー螺旋 |
| `B.spring.step(y,v,target,dt,freq,zeta,r[,tv])` / `B.spring.unit_step(u,freq,zeta,r[,smooth_end])` | `y,v` / `number` | 任意 $dt>0$ で無条件安定な 2×2 行列指数 2 次バネ |
| `B.dynamics2_new` / `B.dynamics2_step`（別名 `B.spring.pole_zero_step`） / `B.spring_eval` | `state` / `y,v` | ストリーム 2 次力学フィルタ / 角周波数バネ |
| `B.cubic_bezier_solve_x` / `B.spring.bezier_eval_vel`（別名 `B.cubic_bezier`） / `B.cubic_bezier_ease` / `B.spring.ae_influence_to_bezier(in_inf,in_spd,out_inf,out_spd,dur,dv)` | `u` / `y,dy` / `x1..y2` | Newton-Raphson ベジェ速度評価＆AE キーフレーム影響度変換 |
| `B.taubin_smooth` / `B.conformal.mobius_from_3pts` / `B.sdf.smin_cubic` / `B.sdf.bezier` / `B.fibonacci_sphere` | 各種 | 無収縮平滑・メビウス 3 点決定・滑らか SDF・黄金角球面 |
| `B.solve_homography_dlt` / `B.homography_apply` / `B.SpatialHashGrid.new` / `B.morton3d` / `B.clip_polygon_halfplane` / `B.polygon_moments` / `B.earcut` | 各種 | DLT 透視変換・空間ハッシュ・30-bit Morton・多角形慣性モーメント・Earcut 三角分割 |
| `B.is_prime` / `B.prime_nth` / `B.prime_count` / `B.primes_upto` | 各種 | 決定論 Miller-Rabin 素数判定＆Wheel-30 篩 |

#### C. 2D MLS-MPM 4 材質連続体（`B.mpm`）と PDE・トポロジーラッパー

| シグネチャ / 定数 | 戻り値 | 説明 |
|---|---|---|
| `B.mpm.MAT_LIQUID` / `MAT_JELLY` / `MAT_SNOW` / `MAT_SAND` | `0 / 1 / 2 / 3` | 液体 / ゼリー / 雪 / 砂 の 4 材質定数 |
| `B.mpm.available()` / `create(grid_res, max_p)` / `clear(h)` / `destroy(h)` / `info(h)` | 各種 | ライフサイクル管理（`grid_res ∈ [16,256]`、`max_p ∈ [64,200000]`） |
| `B.mpm.add_rect(h, x0,y0,x1,y1, mat, r,g,b, vx,vy, spacing)` / `add_image(h, data, w,h, mat, stride, vx,vy)` | `int` | 矩形または RGBA 画像から粒子生成（0..255 色を直接渡す場合は `B.core().mpm_add_rect` を使用） |
| `B.mpm.step(h, target_frame, substeps, gx,gy, young, nu, theta_c, theta_s, fric_deg)` / `render(h, dst, w,h, radius)` | `boolean` | 決定論スナップショット付きステップ＆RGBA ソフトラスタライズ |
| `B.geodesic_heat` / `B.helmholtz_decompose` / `B.poisson_blend` / `B.winding_2d` / `B.orient2d` / `B.incircle` / `B.persistence_filter` | 各種 | Crane 熱測地距離・Helmholtz 分解・DCT-II Screened Poisson・Jacobson 巻数・Shewchuk 厳密述語・0 次持続ホモロジー |

---

### 1.8 高水準 GPU シェーダーパイプライン（`@Aul2Box_Shader` ラッパー）

- **`B.gpu_dispatch(op, params)`** → `ok, backend`（`"native_gpu"` / `"hlsl"` / `"unsupported_op"`）：`GfxCore.aux2` 導入済みかつ `target == "object" and src == "object"` なら `GfxCore::Dispatch` でゼロコピー実行し、未導入時は `@Aul2Box_Shader.anm2` へ自動フォールバック（対応 `op`：`"jfa_sdf"`, `"radiance_cascades"`, `"kawase_bloom"`, `"kuwahara"`, `"fluid_step"`, `"agx_tonemap"`, `"lut3d"`）。
- **35 個の高水準ワンコール GPU パイプライン**：
  - **SDF・GI**：`B.jfa_sdf`, `B.radiance_cascades_2d`, `B.sdf_bevel_neon`, `B.saber_plasma_sdf`, `B.shadow_area_cone`
  - **後期・光学**：`B.dual_kawase_bloom`, `B.jimenez_bloom`, `B.cas_sharpen`, `B.film_halation`, `B.bokeh_catseye`, `B.sapphire_glint`, `B.inertial_shake_blur`, `B.ntsc_vhs_yiq`, `B.anisotropic_kuwahara`, `B.spectral_dispersion`, `B.agx_tonemap`, `B.dither_stbn`, `B.dither_bluenoise`, `B.laplacian_blend`
  - **2.5D 照明・3D SDF**：`B.auto_normal`, `B.relight_25d`, `B.god_rays`, `B.caustics`, `B.ssr_2d`, `B.gtao_25d`, `B.raymarch_3d`
  - **ノイズ・変形・流体**：`B.noise_gen`, `B.curl_turbulence_warp`, `B.mls_deform`, `B.conformal_lens`, `B.conformal_mobius_droste`, `B.conformal_poincare_tile`, `B.pom_displace`, `B.page_curl`, `B.flow_advect`, `B.fluid_gpu_step`, `B.gray_scott_step`

---

### 1.9 ゼロ GC 最適化・メモリプール・プロファイラ（`B.opt`）

| 機能グループ | 主な関数・クラス | 説明 |
|---|---|---|
| **ランタイム・JIT・VRAM** | `B.opt.native()` / `has_native()` / `reset_native_probe()` / `is_saving()` / `cache_gen()` / `vram_info()` / `jit_tune(profile)` / `info()` | `PerfOpt.aux2` 連携、書き出し判定、キャッシュ世代番号、DXGI VRAM 状態、JIT が有効な VM ごとに初回ロード時に `"render"` を適用。同じ VM の他のスクリプトと設定を共有。ほかのプロファイル（`"balanced"` / `"throughput"` / `"loop_heavy"` / `"default"`） |
| **ゼロ GC コンテナ＆プール** | `B.opt.table_new` / `table_clear` / `strbuf_new` / `math_fast`（`lut1d` 付） / `FrameArena.new` / `Pool.{f32,f64,i32,u32,table,clear_all}` / `SoAVec3.new` / `poly_batch(max_quads)` | 毎フレーム GC 割り当てゼロの FFI 配列プール・構造体配列・バッチ `drawpoly` 提出器（`:begin` / `:quad` / `:sprite` / `:sort_back_to_front` / `:flush`） |
| **キャッシュ・PingPong・高速路** | `B.opt.memo_hash(...)` / `memo`（別名 `lru`） / `memo_stats` / `memo_invalidate` / `frame_cache.{get,set,get_or_compute,clear}` / `shader_pack.{cb,pack4,pack8,pack12,pack16}` / `PingPong(a,b)` / `gpu_fast(op, params)` | FNV-1a ゼロ文字列ハッシュ、LRU、単一フレームキャッシュ、定数バッファ再利用、多パス PingPong、`PerfOpt::Dispatch` 経由高速フィルタ（`"blur"`, `"glow"`, `"outline"`, `"resize"`, `"anime4k"`, `"chromakey"`, `"noise"`, `"stats"`） |
| **計測・Trace/読戻し監査** | `B.opt.now_us()` / `set_clock` / `profile_begin` / `profile_end` / `profile` / `profile_report` / `profile_reset` / `trace_audit.{start,stop,report}` / `readback_audit_{start,stop,report,reset}` | QPC マイクロ秒計測（`PerfOpt` ドックへ自動送信）、LuaJIT Trace Abort/NYI 捕捉、`getpixeldata`/`putpixeldata` 読戻しストール統計 |

---

### 1.10 クロスレイヤー通信バス（`B.bus`）とネイティブ能力検出（`B.caps` / `B.has_plugin`）

#### A. クロスレイヤー通信バス（`B.bus` — 内部ストレージ `_G._AUL2_BUS`）

スロット上限を厳格管理し、別レイヤーや縦積みエフェクト間での状態漏れ・メモリ膨張を防止します（通常バス上限 **64** スロット、輝度マスク上限 **16** スロット、パーティクルパイプ上限 **256** エントリ＋旧フレーム自動回収）。

| シグネチャ | 戻り値 | 説明 |
|---|---|---|
| `B.bus.raw()` | `table` | 基盤 `_G._AUL2_BUS` テーブルを取得（未初期化なら自動生成） |
| `B.bus.set_color(ch, data)` / `B.bus.get_color(ch)` | `data \| nil` | 色取得・パレット共有バス（`ch`: 文字列または `1..64`、`data == nil` で削除） |
| `B.bus.set_target(slot, x, y, z, frame)` / `B.bus.get_target(slot)` | `entry \| nil` | カメラ自動追従・移動軌跡ターゲット座標バス（`x` にテーブル直接渡し、または全 `nil` で削除。通常は `{x, y, z, frame}` をインプレース更新しゼロ GC） |
| `B.bus.set_audio(ch, data)` / `B.bus.get_audio(ch)` | `data \| nil` | `@音声バス` が公開する MIR 6 指標等を共有 |
| `B.bus.set_buffer(slot, meta)` / `B.bus.get_buffer(slot)` | `meta \| nil` | `@共有バッファ` 用のレイヤー間バッファメタデータ共有 |
| `B.bus.luma_cache_name(slot)` | `string` | `slot` を `1..16` にクランプし、ゼロコピー GPU キャッシュ名 **`"cache:aul2_luma_<slot>"`** を返す |
| `B.bus.set_luma(slot, meta)` / `B.bus.get_luma(slot)` | `meta \| nil` | `cache:aul2_luma_1..16` に対応する幅・高さ・フレーム・抽出元メタデータを記録・参照 |
| `B.bus.set_bone(slot, data)` / `B.bus.get_bone(slot)` | `data \| nil` | `@ボーンIK` 用の 2D/3D ボーンチェーン共有バス |
| `B.bus.set_group(slot, data)` / `B.bus.get_group(slot)` | `data \| nil` | `@疑似グループ` 用の親変換バス |
| `B.bus.particle_pipe(obj_id, frame, reset)` | `pipe_state` | `@Aul2Box_Particle.anm2` の積載パイプライン状態 `{ id, frame, particles, count }` を取得・再利用（`reset=true` または非ゼロ数値で `table.clear` 初期化、256 エントリ超過時は旧フレームを自動パージ） |

**アクティブな `_G._AUL2_BUS` チャネル一覧**

| チャネル名 | 送信元 → 参照先 | 格納データの概要 |
|---|---|---|
| `audio` | `@音声バス` → `@間引と音連動`・`@変色と音`（`B.bus.set_audio`/`get_audio`） | 6 指標オーディオ MIR ペイロード（帯域・ビート・オンセット・フレーム） |
| `lights3d` | `@3D光源` → `@3D材質光`・`@3D点群`・`@画素3D展開` | 3D 多灯光源スロット表（`slots`：点/平行/スポット位置・方向・色・強度） |
| `buffers` | `@共有バッファ` → `@高度合成`・`@レンズボケ`・`@光学波紋`・`@画像モーフ`・`@背景差分抜`・`@色彩スコープ`（`B.bus.set_buffer`/`get_buffer`） | レイヤー間共有画像バッファのメタデータ（幅・高さ・フレーム・キャッシュ参照） |
| `luma`（内部キー `luma_masks` / `lumamap`） | `@輝度マップ保存` → `@ハーフトーン抜`・`@図形マスク`・`@輝度伸縮光`（`B.bus.set_luma`/`get_luma` ＋ `cache:aul2_luma_1..16`） | ゼロコピー GPU 輝度/マスク槽 `1..16` のメタデータ（抽出元・寸法・フレーム・有効フラグ） |
| `groups` | `@疑似グループ` ↔ `@疑似グループ`・`@個別遅延`（`B.bus.set_group`/`get_group`） | 疑似グループ親変換およびクォータニオン公転スロット |
| `bones` | `@ボーンIK` → `@ボーンIK`・`@パペット`（`B.bus.set_bone`/`get_bone`） | 2D/3D ボーンチェーンおよび FABRIK 関節座標スロット |
| `cam_targets` | `@追従目標点` → `@自動追従`・`@移動軌跡線`・`@3D光源`・`@色取得`・`@3D点群`（`B.bus.set_target`/`get_target`） | 3D カメラ＆移動軌跡の追従目標点 `{ x, y, z, frame }` |
| `bezier`（別名 `bezier_slots`） | `@ベジェ軌道` → `@ベジェ速度` | 257 点単調 `x → y` LUT ＆制御曲線スロット（Newton-Raphson 軌道補間用） |
| `trackline` | `@Trackingライン` → `@Trackingライン適用` | 2D/3D 軌跡点列 `pts`・基準オフセット `ox/oy/oz`・`is3d`・`frame`（スロット `1..16`） |
| `kinematics` | `@レイヤ連動駆動` → `@レイヤ連動駆動`・`@Trackingライン適用`・`@個別遅延`・`@自動追従` | レイヤー位置・速度・加速度・回転・拡大・不透明度のフレーム履歴 |
| `layout_slots` | `@座標レイアウト槽`（格納親 → 再配置子） | 個別オブジェクト座標レイアウトのスナップショット（`ox..oz`, `rx..rz`, `zoom`, `alpha`） |
| `param_slots` | `@座標レイアウト槽`（送信 → 受信） | クロスレイヤー全変換パラメータ（`x..z`, `ox..oz`, `cx..cz`, `rx..rz`, `sx..sz`, `zoom`, `aspect`, `alpha`） |
| `gradients` | `@グラデ地図` ↔ `@TA空間場` | 共有多点 Oklab グラデーション（`stops[1..8]`：`{ r, g, b, p }`）および層間モーフ |
| `table_cells` | `@テーブル罫線` → `@バス追従配置` | テーブル各セル中心座標とサイズ（`[slot]` および `.latest`） |
| `stroke_tip` | `@塗りと焦げ` → `@バス追従配置` | 描画中筆跡の先端座標と進行角 `{ x, y, deg, frame }`（レイヤー別・最新） |
| `custom_tr` | `@編集画面UI` → 任意スクリプト | 4 系統カスタムトラックバー HUD の値（`a..d`, `[1..4]`, 正規化 `raw_a..raw_d`, `min`/`max`） |
| `ignore_mid`（＋`ignore_mid_layer`） | `@中点無視設定` → `@中点無視` | 無視中点マスク集合 `mask`・全体化 `all`・補間種 `ease`・`penner` 番号・`frame` |
| `particle_hooks` | ユーザー自作スクリプト → `@粒子出力` | 粒子単位 Lua コールバック登録表 `_G._AUL2_BUS.particle_hooks[hook_id]`（`function(particle, ctx)`） |

#### B. ネイティブプラグイン能力プローブ（`B.caps` / `B.has_plugin`）

| シグネチャ | 戻り値 | 説明 |
|---|---|---|
| `B.caps([refresh=false])` | `table` | 全 10 ネイティブモジュールの導入状況をキャッシュ付きテーブル `{ core, gfx, perfopt, audio, mesh3d, smartfx, particlefx, compkit, colorio, textvec }`（各 `boolean`）で返す。`refresh=true` で再スキャン |
| `B.has_plugin(name)` | `boolean` | 短縮キー（例：`"compkit"`, `"audio"`, `"core"`）または実 `obj.module` 名（例：`"CompKit"`, `"AudioKit_Bridge"`, `"GfxCore_GPU"`, `"aul2box_core"`、さらに任意サードパーティモジュール名）の存在を即座に判定 |

---

### 1.11 配色調和（`B.harmony`）・UTF-8 CJK（`B.utf8`）・時間制御（`B.time`）・厳密 2D 多角形（`B.poly`）

#### A. Oklch 知覚配色調和 ＆ WCAG 2.1 コントラスト（`B.harmony`）

入力色 `hex` は `0xRRGGBB` 数値・`"#RRGGBB"` 文字列・`{r,g,b}` のいずれも受付可能。色相回転後は sRGB ガモット境界を 12 回二分探索して彩度を安全にクランプした `0xRRGGBB` を返します。

| シグネチャ | 戻り値 | 説明 |
|---|---|---|
| `B.harmony.complement(hex)` | `hex` | Oklch 補色（`+180°`） |
| `B.harmony.triad(hex)` | `c0, c1, c2` | トライアド 3 色配色（`0°`, `+120°`, `+240°`） |
| `B.harmony.analogous(hex[, deg=30])` | `c_neg, c0, c_pos` | 類似色 3 色配色（`-deg`, `0°`, `+deg`） |
| `B.harmony.split_complement(hex[, deg=30])` | `c0, c1, c2` | スプリット補色（`0°`, `180-deg`, `180+deg`） |
| `B.harmony.tetrad(hex)` | `c0, c1, c2, c3` | テトラード 4 色配色（`0°`, `90°`, `180°`, `270°`） |
| `B.harmony.relative_luminance(hex)` | `number [0,1]` | WCAG 2.1 リニア相対輝度 $0.2126R + 0.7152G + 0.0722B$ |
| `B.harmony.contrast_ratio(c1, c2)` | `number [1,21]` | WCAG 2.1 コントラスト比 $(L_1+0.05)/(L_2+0.05)$ |
| `B.harmony.best_text_color(bg_hex[, light=0xffffff, dark=0x000000])` | `best_hex, ratio` | 背景色に対して高い視認性を持つ文字色とコントラスト比を自動選択 |

#### B. LuaJIT 2.1 UTF-8 安全 CJK 文字列ツールキット（`B.utf8`）

| シグネチャ | 戻り値 | 説明 |
|---|---|---|
| `B.utf8.codepoint(s[, byte_pos=1])` | `cp \| nil, next_pos` | バイト位置（負数可）から 1 文字分の Unicode コードポイントと次バイト位置をデコード（過長符号化・サロゲートを拒否し不正バイトは `0xFFFD`） |
| `B.utf8.len(s)` | `integer` | UTF-8 文字数（バイト数ではなくコードポイント数） |
| `B.utf8.char(...)` | `string` | 1 個以上の Unicode コードポイントから UTF-8 文字列を生成（不正値は空文字で安全無視） |
| `B.utf8.chars(s)` | `string[]` | 1 文字ずつの UTF-8 文字列配列に分割（`table.new` で事前確保） |
| `B.utf8.sub(s, i[, j=-1])` | `string` | 文字単位のスライス（負インデックス対応、マルチバイト文字を絶対に切断しない） |
| `B.utf8.is_cjk(cp_or_str)` | `boolean` | 漢字（CJK 統合漢字・拡張 A・SIP/TIP）・ひらがな・カタカナ・CJK 記号・全角記号の判定 |

#### C. タイムライン＆スタッガー補助（`B.time`）

| シグネチャ | 戻り値 | 説明 |
|---|---|---|
| `B.time.progress(frame, total[, in_f=0, out_f=total])` | `number [0,1]` | イン／アウト点付き正規化進行度（`out_f < 0` は末尾からの相対フレーム `total + out_f`） |
| `B.time.stagger(t, idx, num[, overlap=0.5])` | `number [0,1]` | 0 始まりインデックス `idx`（`0..num-1`）用の重ね率 `overlap` 付きスタッガー進行度 |
| `B.time.loop(t[, period=1.0])` | `number [0, period)` | 周期ループ折り返し |
| `B.time.pingpong(t[, period=1.0])` | `number [0, period]` | 往復ピンポン折り返し |
| `B.time.posterize(t[, steps=1.0])` | `number` | 時間ステップ量子化 `floor(t * steps) / steps` |

#### D. 厳密 2D 多角形幾何（`B.poly`）

頂点列は `{{x,y}, ...}`・`{{x=..., y=...}, ...}`・フラット `{x1,y1, ...}` の 3 形式すべてに対応し、Shewchuk 厳密述語 `B.orient2d` を基盤として数値誤差による退化を防止します。

| シグネチャ | 戻り値 | 説明 |
|---|---|---|
| `B.poly.area(pts)` | `number` | 符号付き面積（反時計回り `> 0`、マルチポリゴン配列の合算にも対応） |
| `B.poly.is_ccw(pts)` | `boolean` | 反時計回りなら `true` |
| `B.poly.clip_convex(subject, clip)` | `ring` | 凸多角形 `clip` による厳密 Sutherland-Hodgman クリッピング |
| `B.poly.boolean_op(polyA, polyB, op)` | `ring[]` | 任意単純凹多角形同士の厳密ブール演算（`op`: `"union"`, `"intersect"`/`"intersection"`, `"diff"`/`"difference"`/`"subtract"`）。辺分割＋巻数分類＋最小時計回り選択により複数リングを面積降順で返却 |
| `B.poly.offset(pts, dist[, miter_limit=2.0])` | `ring` | 外側拡大（`dist > 0`）／内側収縮（`dist < 0`）多角形オフセット（`miter_limit` 超過角は厳密ベベル処理、反転潰れ時は空表 `{}`） |

---

### 1.12 2D 数学・ベジェ・IQ SDF・分光混色・自動レイアウト・拡張 2D 幾何＆ネイティブ連携

`Script/aul2box.lua` 第 19〜25 セクションとして追加された包括的 2D モーショングラフィックス API 群です。

| モジュール / 名前空間 | 主な関数と機能 |
|---|---|
| **`B.vec2`** | `B.vec2(x,y)`（`+ - * / - == tostring` 演算子対応）およびゼロ GC スカラー版：`add`, `sub`, `mul`, `scale`, `div`, `dot`, `cross`, `len2`, `len`, `norm`, `perp`, `rot`, `angle`, `angle_between`, `lerp`, `slerp`, `clamp_len`, `reflect`, `project`, `dist2`, `dist`, `min`, `max`, `abs`, `floor` |
| **`B.mat2d`**（＋階層スタック） | `identity`, `translate`, `rotate`, `scale`, `skew`, `mul`, `det`, `invert`, `transform_pt`, `transform_vec`, `transform_poly`, `decompose`, `compose`（再利用 `out` テーブル対応）；`B.mat2d.stack()`（`:depth`, `:current`, `:reset`, `:push`, `:pop`, `:concat`, `:translate`, `:rotate`, `:scale`, `:skew`, `:transform_pt`, `:transform_vec`） |
| **`B.mat3`** | 3×3 ホモグラフィ行列：`identity`, `mul`, `det`, `invert`, `from_mat2d`, `from_quad`, `apply_pt` |
| **`B.aabb2` / `B.obb2` / `B.rect`** | `aabb2`（`from_pts`, `union`, `overlaps`, `intersect`, `contains_pt`, `pad`, `expand`, `center`, `size`）、`obb2`（`new`, `corners`, `aabb`, `contains_pt`, `sat_overlap` 分離軸判定）、`rect`（`from_pts`, `from_aabb`, `to_aabb`, `union`, `overlaps`, `intersect`, `contains_pt`, `pad`, `inset`, `expand`, `center`, `size`, `anchor`, `fit_aspect`） |
| **`B.bezier2` & `B.hobby_curve`** | `q_to_cubic`, `eval`, `deriv`, `deriv2`, `tangent`, `normal`, `curvature`, `split`, `extrema`, `tight_bbox`, `length`, `arc_lut`（`t_at_s`/`eval_s`）, `closest_pt`, `intersect`, `flatten`, `offset_approx`；**`B.hobby_curve(pts, closed, tension)`**（John Hobby 1986 美的 $G^2$ 3 次スプライン） |
| **`B.sdf`（全 36 関数）** | **解析 2D 図形 22 種**：`circle`, `box`, `rounded_box`, `oriented_box`, `chamfer_box`, `segment`, `capsule`, `triangle`, `polygon`, `ngon`, `star`, `pie`, `arc`, `ring`, `ellipse`, `parabola`, `horseshoe`, `cross`, `heart`, `egg`, `moon`, `bezier`；**CSG・領域演算 14 種**：`op_union`, `op_sub`, `op_isect`, `op_smin`, `op_smax`, `op_smin_exp`, `smin_cubic`, `op_chamfer_union`, `op_stairs_union`, `op_onion`, `op_round`, `op_repeat`, `op_repeat_polar`, `grad2d` |
| **`B.mixbox` / `B.oklch_gamut_clip` / `B.blend2d`** | 7 帯域 Kubelka-Munk 顔料分光混色 `mixbox.{rgb_to_latent, latent_to_rgb, mix, mix_hex, mix_n}`（青＋黄→鮮緑）；Bjorn Ottosson 厳密 Oklch カスプ色域クリップ `B.oklch_gamut_clip(L,C,h,mode)`；プレマルチプライド Porter-Duff 12 種＋W3C/Oklab/Spectral 合成 `blend2d.{porter_duff, blend_rgb, composite, ...}` |
| **`B.layout2d`** | 自動レイアウトエンジン：`layout2d.flex(container, items, opts)`（Flexbox）、`layout2d.grid(container, items, opts)`（CSS Grid / `fr`）、`layout2d.anchor(container, items)`（レスポンシブアンカー） |
| **`B.geom2d_extra`** | 厳密可視多角形 `visibility_poly`、多階層 `truchet_multiscale`、非周期 `penrose_tiling`（P2/P3）、面積保存 `squash_stretch`、`follow_through`、`overshoot_ease`、`wiggle`、`path_follow_2d` |
| **2D ネイティブ連携＆`@SDF_IQ2D` ラッパー** | `B.svg_path_parse`, `B.stroke_expand_2d`, `B.fft2d_forward/inverse`, `B.phase_corr_2d`, `B.guided_filter_2d`, `B.canny_edges_2d`, `B.detect_features_2d`, `B.ransac_homography_2d`, `B.inpaint_2d`, `B.skeleton_2d`, `B.seam_carve_2d`, `B.ik2d_two_bone`, `B.ik2d_fabrik_limited`, `B.path2d_astar`, `B.crowd2d_orca_step`, `B.blue_noise_2d`, `B.wfc_2d`, `B.phys2d.{available,create,add_body,add_polygon,add_plane,add_joint,raycast,step,get_bodies,destroy}`, `B.sdf_iq2d_prim`, `B.sdf_iq2d_csg`, `B.mixbox_blend_gpu`, `B.guided_filter_gpu`, `B.page_curl_lit` |

---

## Section 2 — `obj.module("aul2box_core")` 全 221 C++20/AVX2 ネイティブ関数

`Script\aul2box_core.mod2` は Lua DLL シンボルへのリンクが一切ない公式 `module2.h` x64 モジュール（`RequiredVersion() == 2003500`、LuaJIT 2.1 / Lua 5.1 両対応）です。`local core = obj.module("aul2box_core")` または `B.core()` で取得します。

### ハンドル管理とピクセル規約
- すべての生成系 API は **53-bit ソルト付き世代管理 `double` ハンドル** を返します（偽造・解放済みハンドル渡しでは安全に `set_error` となりクラッシュしません）。
- 明示解放：`core.destroy(h)`（または `phys2d_destroy` / `vmd_free`）。GC 自動解放：`local guard = core.wrap_handle(h)`。
- ピクセルデータ：`obj.getpixeldata("object", "rgba")` が返す `PIXEL_RGBA` ユーザデータ（`w * h * 4` バイト）を受け取ります。

### 2.1 診断・SIMD 制御・ハンドル管理（9 関数）

| # | 関数名 | 引数 | 戻り値・説明 |
|---:|---|---|---|
| 1 | `info` | `()` | `table { version, host_ver, avx2_hw, fma3_hw, avx512_hw, avx2_active, threads, ram_used, ram_budget, live_handles }` |
| 2 | `stats` | `()` | `info()` と同等のリアルタイムメモリ・ハンドル統計 |
| 3 | `set_force_sse2` | `(force=false)` | `bool avx2_active`；SSE2 強制フォールバック切替 |
| 4 | `set_ram_budget` | `(mb=512)` | `bool`；RAM 予算上限設定（`64..2048 MB`） |
| 5 | `purge_cache` | `(kind=0)` | `double freed_bytes`；指定種別（`0`=全種別）キャッシュ解放 |
| 6 | `destroy` | `(h)` | `bool`；任意型の世代ハンドルを安全解放 |
| 7 | `is_valid` | `(h)` | `bool`；ハンドル有効性確認 |
| 8 | `handle_count` | `()` | `int`；現在の生存ハンドル総数 |
| 9 | `wrap_handle` | `(h)` | `__gc` 付きプロキシ（GC 時に自動 `destroy`） |

### 2.2 3D PBR タイルラスタライザ・幾何・BVH（19 関数）

| # | 関数名 | 引数 | 戻り値・説明 |
|---:|---|---|---|
| 10 | `pbr_scene_create` | `(w=512, h=512, bg_r=0.02, bg_g=0.025, bg_b=0.035, bg_a=0.0)` | `handle`；8×8 タイル Z バッファ PBR シーン（`1..4096`） |
| 11 | `pbr_set_camera` | `(h, px,py,pz, tx,ty,tz, fov_deg=45, z_near=0.1, z_far=100)` | `bool`；透視カメラ設定 |
| 12 | `pbr_add_light` | `(h, kind=0, x,y,z, r,g,b, radius=10, cast_shadow=true, dx,dy,dz, inner_deg=25, outer_deg=45)` | `int light_idx`；光源追加（最大 16：`0`=平行 / `1`=点 / `2`=スポット） |
| 13 | `pbr_set_ibl_sh` | `(h, coeffs27)` | `bool`；L2 球面調和 IBL 設定（27 要素） |
| 14 | `pbr_bake_sh_from_env` | `(env_rgba, w, h)` | `double[27]`；正距円筒環境マップから L2 SH ベイク |
| 15 | `pbr_add_primitive` | `(h, kind="sphere", p0=1.0, p1=0.35, segs=24, rings=16, tx=0, ty=0, tz=0)` | `int mesh_idx`；基本立体追加（`"sphere"`, `"cube"`, `"torus"`, `"plane"` 等） |
| 16 | `pbr_add_mesh` | `(h, verts_xyz, indices)` | `int mesh_idx`；頂点＆三角インデックス配列追加 |
| 17 | `pbr_load_obj` | `(h, path_or_text, is_text=false)` | `int mesh_idx`；Wavefront `.obj` 読込 |
| 18 | `pbr_set_material` | `(h, mesh_idx, r,g,b, metallic=0, rough=0.4, aniso=0, clearcoat=0, sheen=0, irid=0, film_nm=400, bump=0)` | `bool`；異方性 GGX / クリアコート / ベルベット / 薄膜干渉材質 |
| 19 | `pbr_skin_dq` | `(verts_xyz, bone_idx, bone_wts, bone_dqs)` | `double[]`；双四元数スキニング（DQS） |
| 20 | `pbr_render` | `(h, dst_rgba, w, h_px, tonemap=0, exposure=0, punchy=0[, bg_alpha_ovr])` | `bool`；RGBA 描画（`tonemap`: `0`=AgX / `1`=PBR Neutral / `2`=ACES / `3`=sRGB） |
| 21 | `geom_earcut` | `(pts_xy)` | `int[]`；Mapbox Earcut 2D 三角分割 |
| 22 | `geom_extrude_bevel` | `(poly_xy, depth=0.5, bevel=0.05)` | `double[] verts, int[] indices`；2D 輪郭面取り 3D 押出 |
| 23 | `geom_subdivide_loop` | `(verts_xyz, indices, levels=1)` | `double[] verts, int[] indices`；Loop 細分割（`1..4`） |
| 24 | `geom_marching_squares` | `(field, w, h, iso=0.5)` | `double[] segs`；2D 等値線線分抽出 |
| 25 | `geom_poisson_disk` | `(w=100, h=100, r=10, seed=42, max_pts=20000)` | `double[] pts_xy`；Bridson 泊松ディスク分布 |
| 26 | `geom_fibonacci_sphere` | `(n=128)` | `double[] pts_xyz`；単位球面 Fibonacci 点群（最大 200,000） |
| 27 | `bvh_build` | `(verts_xyz, indices)` | `handle`；SAH BVH 構築 |
| 28 | `bvh_raycast` | `(h, ox,oy,oz, dx,dy,dz, tmax=1e6)` | `hit, t, tri_idx, u, v, nx, ny, nz`；BVH レイ交差 |

### 2.3 AVX2 粒子・2D MacCormack 流体・統一 XPBD 物理（28 関数）

| # | 関数名 | 引数 | 戻り値・説明 |
|---:|---|---|---|
| 29 | `particle_create` | `(capacity=100000, seed=1337)` | `handle`；決定論 AVX2 SoA 粒子システム |
| 30 | `particle_emit` | `(h, count=1000, shape="sphere", cx,cy,cz, radius=50, speed=20, life=5)` | `int emitted`；粒子発生 |
| 31 | `particle_add_field` | `(h, kind="curl", p0=0.02, p1=50, p2=1, p3=100, p4=5)` | `int field_count`；力場追加（`"curl"`, `"gravity"`, `"vortex"`, `"lorenz"`, `"aizawa"`, `"thomas"`, `"halvorsen"` 等） |
| 32 | `particle_clear_fields` | `(h)` | `bool`；力場全消去 |
| 33 | `particle_set_sdf_collider` | `(h, edt_handle, restitution=0.5, friction=0.2)` | `bool`；`edt_exact` 距離場を衝突体設定 |
| 34 | `particle_step_frame` | `(h, target_frame, fps=60, substeps=1)` | `int cur_frame`；決定論ステップ（周期スナップショット対応） |
| 35 | `particle_boids_step` | `(h, r_sep=15, r_nbr=35, dt=1/60)` | `bool`；空間ハッシュ Boids 群衆 1 ステップ |
| 36 | `particle_sph_step` | `(h, h_rad=16, rho0=1, stiff=50, dt=1/60)` | `bool`；SPH 流体 1 ステップ |
| 37 | `particle_sort_depth` | `(h, cam_x,cam_y,cam_z, fwd_x,fwd_y,fwd_z, back_to_front=true)` | `int alive`；カメラ深度ソート |
| 38 | `particle_build_ribbons` | `(h, max_ribbons=32, width=4.0)` | `double[] verts`；軌跡履歴から Bishop 3D リボン生成 |
| 39 | `particle_get_stats` | `(h)` | `table`；生存数・容量・現在フレーム等の 7 項目 |
| 40 | `particle_state_hash` | `(h)` | `string`；64-bit 決定論状態ハッシュ |
| 41 | `particle_render_rgba` | `(h, dst_rgba, w, h_px, cam_xyz, tgt_xyz, fov=45, size_scale=1, blend=0, col_a=-1, col_b=-1)` | `bool`；RGBA ソフト描画（`blend`: `0`=加算 / `1`=通常） |
| 42 | `fluid_create` | `(gw=128, gh=128, visc=0.0002, vort=12, dissip=0.998)` | `handle`；2D MacCormack ナビエ・ストークス流体（`16..1024`） |
| 43 | `fluid_inject` | `(h, x, y, vx, vy, dr, dg, db, radius=8)` | `bool`；速度＆HDR 染料注入 |
| 44 | `fluid_set_obstacle` | `(h, cx, cy, r=10)` | `bool`；円形障害物設定 |
| 45 | `fluid_step_frame` | `(h, target_frame, fps=60)` | `int cur_frame`；決定論ステップ |
| 46 | `fluid_export_rgba` | `(h, dst_rgba, w, h_px, mode=0)` | `bool`；画像出力（`0`=染料 / `1`=速度 / `2`=渦度） |
| 47 | `fluid_get_stats` | `(h)` | `table stats, string hash` |
| 48 | `xpbd_create` | `(gx=0, gy=980, gz=0, floor_y=500, has_floor=true)` | `handle`；統一 XPBD 物理ワールド |
| 49 | `xpbd_add_rigid` | `(h, px,py,pz, vx,vy,vz, mass=1, radius=10, restitution=0.4)` | `int rigid_id`；球形剛体追加 |
| 50 | `xpbd_add_cloth` | `(h, nx=10, ny=10, width=200, height=200, compliance=1e-6, bend_comp=1e-3)` | `int base_idx, int vert_count`；矩形布メッシュ追加 |
| 51 | `xpbd_add_softbody` | `(h, verts_xy, tris_idx, compliance=1e-4)` | `int base_idx`；2D 三角形メッシュのソフトボディを追加 |
| 52 | `xpbd_fracture_voronoi` | `(h, width=400, height=400, num_sites=24, imp_x=0, imp_y=0, force=300, seed=101)` | `int spawned`；Voronoi 破砕片生成 |
| 53 | `xpbd_step_frame` | `(h, target_frame, fps=60, substeps=6)` | `int cur_frame`；決定論ステップ（`substeps ∈ [1,16]`） |
| 54 | `xpbd_get_rigid` | `(h, rigid_id)` | `double[10]`；剛体位置・四元数・速度 |
| 55 | `xpbd_get_cloth_verts` | `(h)` | `double[]`；全布/軟体 3D 頂点 |
| 56 | `xpbd_state_hash` | `(h)` | `string`；状態ハッシュ |

### 2.4 色彩科学・トーンマップ・3D LUT・Wasserstein 色彩転写（20 関数）

| # | 関数名 | 引数 | 戻り値・説明 |
|---:|---|---|---|
| 57 | `srgb_to_linear` | `(r, g, b)` | `lr, lg, lb` |
| 58 | `linear_to_srgb` | `(lr, lg, lb)` | `r, g, b` |
| 59 | `rgb_to_oklab` | `(r, g, b)` | `L, a, b` |
| 60 | `oklab_to_rgb` | `(L, a, b)` | `r, g, b` |
| 61 | `rgb_to_oklch` | `(r, g, b)` | `L, C, h` |
| 62 | `oklch_to_rgb` | `(L, C, h)` | `r, g, b` |
| 63 | `rgb_to_jzazbz` | `(lr, lg, lb, ref_nits=203)` | `Jz, az, bz` |
| 64 | `jzazbz_to_rgb` | `(Jz, az, bz, ref_nits=203)` | `lr, lg, lb` |
| 65 | `ciede2000` | `(L1,a1,b1, L2,a2,b2)` | `double deltaE` |
| 66 | `tonemap_agx` | `(r, g, b, exposure=0, punchy=false)` | `r, g, b` |
| 67 | `tonemap_pbr_neutral` | `(r, g, b)` | `r, g, b` |
| 68 | `tonemap_aces` | `(r, g, b)` | `r, g, b` |
| 69 | `tonemap_rgba_batch` | `(rgba, w, h, exposure=0, punchy=0)` | `bool`；AVX2 インプレース AgX トーンマップ |
| 70 | `lut3d_load_cube` | `(path_or_text, is_text=false)` | `handle`；`.cube` 3D LUT（`size ∈ [2,65]`） |
| 71 | `lut3d_create_identity` | `(size=33)` | `handle`；恒等 3D LUT |
| 72 | `lut3d_eval` | `(h, r, g, b)` | `or, og, ob`；単点四面体補間 |
| 73 | `lut3d_apply_rgba` | `(h, rgba, w, h_px, strength=1.0)` | `bool`；AVX2 四面体 3D LUT 適用 |
| 74 | `lut3d_export_strip` | `(h, dst_rgba, w, h_px)` | `bool`；`(N*N) × N` 2D ストリップ書き出し |
| 75 | `lut3d_fill_strip` | `(dst_rgba, pw, ph, N, table_rgb)` | `bool`；`N^3*3` 配列からストリップ生成 |
| 76 | `color_transfer_wasserstein` | `(src_rgba, sw, sh, ref_rgba, rw, rh, iters=20)` | `handle`；Sliced Wasserstein 最適輸送 3D LUT 生成 |

### 2.5 DIS 光流・変形・EWA リサンプル・厳密 EDT・ディザ（13 関数）

| # | 関数名 | 引数 | 戻り値・説明 |
|---:|---|---|---|
| 77 | `flow_dis_compute` | `(prev_rgba, curr_rgba, w, h, levels=4)` | `handle`；多階層 DIS 2D 光流 |
| 78 | `flow_sample` | `(h, x, y)` | `vx, vy`；双線形光流サンプル |
| 79 | `flow_stats` | `(h)` | `mean_u, mean_v` |
| 80 | `flow_warp_rgba` | `(h, src_rgba, dst_rgba, w, h_px, scale=1.0)` | `bool`；光流ワープ |
| 81 | `mls_deform_points` | `(pts_xy, p_src_xy, q_dst_xy, mode=0, alpha=1.0)` | `double[]`；Schaefer MLS（`0`=剛体 / `1`=相似 / `2`=アフィン） |
| 82 | `mls_warp_rgba` | `(src_rgba, dst_rgba, w, h, p_xy, q_xy, mode=0, alpha=1.0)` | `bool`；MLS 画像ワープ |
| 83 | `arap_create` | `(verts_xy, tris_idx, pin_indices)` | `handle`；2D ARAP Cholesky 事前分解 |
| 84 | `arap_solve` | `(h, target_xy, iters=6)` | `double[] verts_xy`（`iters ∈ [1,20]`） |
| 85 | `ewa_warp_rgba` | `(src_rgba, dst_rgba, sw, sh, dw, dh, H9)` | `bool`；ホモグラフィ EWA 抗エリアシング変換 |
| 86 | `lanczos3_resize_rgba` | `(src_rgba, dst_rgba, sw, sh, dw, dh, antialias=false)` | `bool`；分離 Lanczos-3 拡大縮小 |
| 87 | `edt_exact` | `(src_rgba, w, h, alpha_thresh=128)` | `handle`；Felzenszwalb-Huttenlocher $O(N)$ 厳密 EDT |
| 88 | `sdf_sample` | `(h, x, y)` | `dist, nx, ny`；符号付き距離＆外向き単位法線 |
| 89 | `dither_ostromoukhov` | `(rgba, w, h, levels=2)` | `bool`；Ostromoukhov 誤差拡散（`levels ∈ [2,64]`） |

### 2.6 ノイズ・乱流・Biot-Savart 渦糸・PRNG（19 関数）

| # | 関数名 | 引数 | 戻り値・説明 |
|---:|---|---|---|
| 90–92 | `simplex2s_2d` / `simplex2s_3d` / `simplex2s_4d` | `(x,y[,z[,w]], seed=0)` | 値＋解析勾配 |
| 93–94 | `simplex2s_2d_batch` / `simplex2s_3d_batch` | `(xs, ys[, zs], seed=0)` | AVX2 一括評価（最大 200,000 点） |
| 95–97 | `curl_noise_2d` / `curl_noise_3d` / `curl_noise_3d_batch` | 2D: `(x,y,seed=0[,edt_h,d0=20])`; 3D: `(x,y,z,seed=0,freq=1)` | 無発散 Curl 乱流（2D は Bridson SDF 境界迂回対応、3D バッチは AVX2） |
| 98–99 | `perlin_worley` / `worley_smin` | `(x, y[, k=0.1], seed=0)` | Nubis 雲ノイズ / 滑らか Worley（`smin_f1, edge_d, cell_id`） |
| 100–101 | `gabor_noise` / `phasor_noise` | `(x, y, freq=2, ang=0, bw=1, seed=0)` | 異方性帯域 Gabor / Phasor 縞ノイズ |
| 102–103 | `turb_swiss` / `turb_jordan` | `(x, y, oct=5, lac=2, gain=0.5, p, seed=0)` | Swiss 侵食 / Jordan 折畳乱流（`val, dx, dy`） |
| 104 | `vortex_biot_savart` | `(x, y, z, filaments_arr)` | `vx, vy, vz`；3D 渦糸誘導速度 |
| 105–108 | `prng_philox` / `prng_pcg32` / `ign` / `r2_seq` | 各種 | Philox4×32-10 / PCG32 / IGN / Roberts $R_2$ |

### 2.7 曲線・フレーム・フィルタ・IK・最適輸送・空間曲線・線形代数（24 関数）

| # | 関数名 | 引数 | 戻り値・説明 |
|---:|---|---|---|
| 109 | `cubic_bezier` | `(t, x1=0.25, y1=0.1, x2=0.25, y2=1.0)` | `y, dy_dt` |
| 110–111 | `spline_create` / `spline_eval_arclen` | `(pts_xyz, kind=0, T=0, C=0, B=0)` / `(h, s_norm)` | 等弧長 3D スプライン（Catmull-Rom / TCB） |
| 112 | `rmf_bishop_frames` | `(pts_xyz, up_x=0, up_y=1, up_z=0)` | `double[]`（各点 9 要素 `{T,R,S}`） |
| 113–116 | `dynamics2_create` / `dynamics2_step` / `one_euro_create` / `one_euro_step` | 各生成・ステップ引数 | 2 次力学フィルタ / One-Euro 適応フィルタ |
| 117 | `fabrik_solve` | `(joints_xyz, tx,ty,tz, iters=12, tol=1e-5)` | `double[]`；3D FABRIK IK |
| 118–119 | `ot_sinkhorn` / `morph_hilbert_match` | `(pts_a, pts_b[, eps, iters])` | 2D Sinkhorn 最適輸送（最大 256 点）/ 3D Hilbert 大規模点群対応 |
| 120–121 | `morton3d_encode` / `hilbert3d_encode` | `(x, y, z)` | 30-bit 空間充填曲線コード（各軸 `0..1023`） |
| 122–125 | `quat_slerp` / `quat_squad` / `dual_quat_sclerp` / `dual_num_eval` | 四元数は `(x,y,z,w)` 順 | SLERP・SQUAD・双四元数 ScLERP・デュアル数微分 |
| 126–129 | `svd3x3` / `eigen_sym3x3` / `homography_dlt` / `kabsch_align` | 行列/点群配列 | 3×3 SVD・対称固有値・DLT ホモグラフィ・Kabsch/Umeyama 位置合わせ |
| 130–132 | `kalman_create` / `kalman_update` / `savgol_filter` | `(q, r)` / `(h, meas, dt)` / `(arr, win=7, deg=2, deriv=0)` | 1D カルマンフィルタ / Savitzky-Golay 平滑・微分 |

### 2.8 音声 FFT・MIR（4 関数）

| # | 関数名 | 引数 | 戻り値・説明 |
|---:|---|---|---|
| 133 | `audio_fft` | `(pcm_arr, win_kind=0, amplitude=false)` | `double[] mag, double[] phase`（`0`=Hann / `1`=Blackman–Harris / `2`=Rectangular） |
| 134 | `audio_mir_create` | `(sample_rate=48000)` | `handle`；MIR 解析コンテキスト |
| 135 | `audio_cqt` | `(h, pcm_arr[, sr])` | `double[84] cqt_bins, double[12] chroma` |
| 136 | `audio_analyze` | `(h, pcm_arr[, sr, dt=1/60])` | `table`（3 帯域・スペクトルフラックス・オンセット・RMS・重心等 9 キー） |

### 2.9 フォント輪郭・MSDF・グラフ配置（5 関数）

| # | 関数名 | 引数 | 戻り値・説明 |
|---:|---|---|---|
| 137 | `font_outline` | `(font="Arial", codepoint=65, em=100, tol=0.35)` | `double[] pts, int[] tris, int contours` |
| 138 | `font_msdf_generate` | `(font="Arial", codepoint=65, dst_rgba, w=64, h=64, px_range=4)` | `bool`（最大 512×512） |
| 139–141 | `layout_circle_pack` / `layout_lloyd_voronoi` / `layout_graph_fr` | 幅・高さ・点列・反復数 | 円充填 / Lloyd Voronoi 緩和 / Fruchterman-Reingold 力指向配置 |

### 2.10 字形・2D 剛体・モルフォロジー・VMD・システム WIC/IO（24 関数）

| # | 関数名 | 引数 | 戻り値・説明 |
|---:|---|---|---|
| 142–143 | `glyph_extract` / `earcut_triangulate` | `(text_or_cp, font, em, bold, italic, flatness)` / `(pts_xy[, holes])` | 字形輪郭＋三角化 / 穴開き Earcut |
| 144–149 | `phys2d_create` / `phys2d_add_body` / `phys2d_add_plane` / `phys2d_step` / `phys2d_get_bodies` / `phys2d_destroy` | 2D 剛体生成・境界・ステップ・取得・解放 | 最大 1024 剛体・64 半空間境界の決定論 2D 剛体エンジン |
| 150–154 | `pixel_sort` / `resize_into` / `morph_2d` / `puppet_deform` / `extrude_3d` | RGBA 画像処理群 | 8 鍵高速ピクセル整列・5 補間リサイズ・7 種モルフォロジー・MLS パペット・3D 立体押出 |
| 155–157 | `vmd_load` / `vmd_get_camera` / `vmd_free` | `(path_utf8)` / `(h, frame=0, scale=30)` / `(h)` | MMD `.vmd` カメラ読込＆補間（UNC 拒否・境界検査済） |
| 158–163 | `dir_list` / `save_png` / `load_image_wic` / `prime_sieve` / `clipboard_get` / `clipboard_set` | ローカル I/O・素数・クリップボード | UNC 拒否付きディレクトリ列挙・WIC PNG 保存/画像読込・最大 500 万素数篩・UTF-8 クリップボード |
| 164–165 | `ccl_label` / `kmeans_oklab` | `(rgba, w, h, ...)` | 4/8 近傍連結成分ラベリング / Oklab K-Means++ パレット抽出 |

### 2.11 2D MLS-MPM・3D PGA・Shewchuk 述語・巻数・PDE（18 関数）

| # | 関数名 | 引数 | 戻り値・説明 |
|---:|---|---|---|
| 166–172 | `mpm_create` / `mpm_clear` / `mpm_add_rect` / `mpm_add_image` / `mpm_step` / `mpm_render` / `mpm_info` | 2D MLS-MPM 全操作 | 8×8 Morton 疎ブロック AVX2 4 材質連続体（周期スナップショット付） |
| 173–175 | `svd2x2` / `pga_sclerp` / `pga_batch_transform` | 2×2 無分岐符号付き SVD / PGA ScLERP / AVX2 一括点群変換（最大 100 万点） | 高精度線形代数＆剛体変換 |
| 176–179 | `orient2d` / `incircle` / `winding_2d` / `winding_3d` | 幾何座標＆メッシュ | Shewchuk 適応 FMA 厳密述語 / Jacobson 2D 巻数 / Van Oosterom-Strackee 3D 立体角巻数 |
| 180–183 | `persistence_filter_2d` / `geodesic_heat_2d` / `helmholtz_decompose_2d` / `poisson_blend_2d` | 2D 画像/場処理 | 0 次持続ホモロジー・Crane 熱測地距離・Helmholtz 分解・厳密 2D DCT-II Screened Poisson |

### 2.12 2D ベクター幾何・オフセット・SVG・CDT 三角分割（10 関数 — 新規）

| # | 関数名 | 引数 | 戻り値・説明 |
|---:|---|---|---|
| 184 | `poly2d_boolean` | `(subj, clip, op=0, fill_rule=1[, subj_sizes, clip_sizes])` | 輪郭列（`op`: `0`=和/`1`=積/`2`=差/`3`=XOR；`fill_rule`: EvenOdd/NonZero/Pos/Neg） |
| 185 | `poly2d_offset` | `(contours, delta, join="miter"\|0..2, miter_limit=2, arc_tol=0.25)` | 輪郭列；厳密 2D オフセット（`"miter"`/`"round"`/`"bevel"`） |
| 186 | `poly2d_simplify_rdp` | `(pts_xy, eps=1.0, closed=false)` | `double[]`；Ramer-Douglas-Peucker 簡略化 |
| 187 | `poly2d_convex_hull` | `(pts_xy)` | `double[]`；Andrew 単調鎖厳密 CCW 凸包 |
| 188 | `poly2d_clipped_voronoi` | `(sites_xy, bounds_xy4, lloyd_iters=0)` | 輪郭列；半平面クリッピング Voronoi 胞体（Lloyd 緩和 `0..64` 回） |
| 189 | `poly2d_straight_skeleton_inset` | `(contours, dist=1.0)` | 輪郭列；Straight Skeleton 内側インセット |
| 190 | `svg_path_parse` | `(d_str, flat_tol=0.5)` | サブパス一覧；SVG `M/L/H/V/C/S/Q/T/A/Z` 完全パーサー |
| 191 | `stroke_expand_2d` | `(pts_xy, width_or_arr, closed=false, cap=0, join=1, miter_limit=4)` | 輪郭列；均一／可変幅 2D ストローク展開 |
| 192 | `shape_morph_match_2d` | `(poly_a_xy, poly_b_xy, sample_n=64)` | `{a, b, shift, cost}`；等弧長リサンプル＋最適巡回整列 |
| 193 | `cdt_triangulate_2d` | `(outer_xy, holes, steiner_xy)` | `int[] indices, double[] verts`；穴・Steiner 点対応制約付き Delaunay 三角分割 |

### 2.13 2D ビジョン・周波数変換・画像処理（10 関数 — 新規）

| # | 関数名 | 引数 | 戻り値・説明 |
|---:|---|---|---|
| 194–195 | `fft2d_forward` / `fft2d_inverse` | `(re_arr, im_arr, w, h)` | `out_re, out_im`；基数 2 / Bluestein 任意サイズ 2D FFT / IFFT |
| 196 | `phase_corr_2d` | `(imgA, imgB, w, h)` | `{ dx, dy, response }`；FFT サブピクセル位相限定相関レジストレーション |
| 197 | `guided_filter_2d` | `(src_rgba, guide_rgba, w, h, radius=4, eps=0.01[, dst])` | `bool`；$O(N)$ He-Sun-Tang エッジ保存ガイドフィルタ |
| 198 | `canny_edges_2d` | `(src_rgba, w, h, lo_th=0.08, hi_th=0.20[, dst])` | `int edge_count`；Gaussian + Scharr + サブピクセル NMS Canny エッジ抽出 |
| 199 | `detect_features_2d` | `(src_rgba, w, h, max_pts=200, thresh=0.01, min_dist=3)` | 特徴点一覧；Shi-Tomasi 最小固有値コーナー検出 |
| 200 | `ransac_homography_2d` | `(src_xy, dst_xy, reproj_th=3, max_iters=1000, affine_only=false)` | `{H, inliers, inlier_mask, ok}`；適応 RANSAC DLT ホモグラフィ／アフィン推定 |
| 201 | `inpaint_2d` | `(pix_rgba, mask_rgba, w, h, radius=5)` | `bool ok, int inpainted`；Telea 高速行進法（FMM）インペインティング |
| 202 | `skeleton_2d` | `(pix_rgba, w, h, thresh=128)` | `{mask, branches, ...}`；Zhang-Suen 位相細線化＆骨格枝抽出 |
| 203 | `seam_carve_2d` | `(pix_rgba, w, h, new_w, new_h[, dst])` | `bool ok, int out_w, int out_h`；前向きエネルギー動的計画法シームカービング |

### 2.14 2D 物理ジョイント・IK・経路探索・群衆・手続き生成（8 関数 — 新規）

| # | 関数名 | 引数 | 戻り値・説明 |
|---:|---|---|---|
| 204 | `phys2d_add_joint` | `(h, body_a, body_b, jtype="distance"\|0..4, ax,ay, bx,by, ...)` | `int joint_id`；距離/バネ/回転/溶接/ロープ拘束ジョイント追加（最大 1024） |
| 205 | `phys2d_raycast` | `(h, ox,oy, dx,dy, max_dist=1e6)` | `{hit, t, hx, hy, nx, ny, body_id}`；円・カプセル・凸多角形厳密レイキャスト |
| 206 | `ik2d_two_bone` | `(ax,ay, tx,ty, l1,l2, bend=+1)` | `{ jx, jy, ex, ey, ang1, ang2 }`；余弦定理解析 2 ボーン IK |
| 207 | `ik2d_fabrik_limited` | `(joints_xy, tx,ty, min_a, max_a, iters=16)` | `double[] joints_xy`；ヒンジ角度制限付き 2D FABRIK |
| 208 | `path2d_astar` | `(grid_ints, gw,gh, sx,sy, gx,gy, allow_diag=true)` | `double[] path_xy`；二分ヒープ 2D グリッド A* 経路探索（最大 2048²） |
| 209 | `crowd2d_orca_step` | `(agents_arr, dt=1/60, radius=10, max_speed=100, tau=2)` | `double[] new_vels_xy`；マルチスレッド ORCA 相互速度障害物回避ステップ |
| 210 | `blue_noise_2d` | `(size=32, seed=0)` | `double[size*size]`；Void-and-Cluster トーラス 2D ブルーノイズ閾値マップ |
| 211 | `wfc_2d` | `(gw=16, gh=16, preset="pipes"\|0..4, seed=0)` | `int[gw*gh]`；シャノンエントロピー Wave Function Collapse（`"pipes"`/`"circuit"`/`"maze"`/`"dungeon"`/`"island"`） |
| 212 | `palette_quantize` | `(rgba,w,h,count,median,apply,fixed,refine)` | `rgb24[]` |
| 213 | `classic_filter` | `(rgba,w,h,op,...,compat)` | `bool`, `op=0..10` |
| 214 | `vm_bezier_lut` | `(x1,y1,x2,y2,n)` | `y[1..n]` · `B.motion("bezier_lut",...)` |
| 215 | `vm_nurbs_arclen` | `(xyzw,degree,n)` | `s[1..n]` · `B.api.curve("nurbs_arclen",...)` |
| 216 | `proximity_links` | `(xyz,radius,limit)` | `{i,j,weight,...}` · `B.particle("links",...)` |
| 217 | `vm_particle_flight` | `(count,seed,w,h,depth,travel,path,columns,sx,sy)` | `B.particle("flight",...)` |
| 218 | `vm_motion_batch` | `(cols,rows,order,seed,progress,delay,mode,id,x1,y1,x2,y2)` | `B.motion("batch",...)` → `number[]` / `false` |
| 219 | `vm_boids_step` | `(px,py,pz,vx,vy,vz,steps,dt,radius,separation,alignment,cohesion,speed,hw,hh,hd)` | `B.particle("boids_batch",...)` 同じ長さの配列 6 本（各 1～2000 要素）を 1～90 ステップ進めます。X/Y/Z/VX/VY/VZ 順に連結した配列を返します。`false` のときは Lua で再計算します。 |
| 220 | `vm_particle_integrate` | `(emitter[16],forces[7/9],jitter[4],collider?[14],attractor?,path?)` | `B.particle("integrate",...)` 候補 1～3000 個を一括処理します。各候補は 18 値、衝突配列付きでは 22 値を返し、非アクティブ時の年齢は −1 です。力配列の末尾にカール強度（0～1200、0.1 超で有効）と周波数（0.0005～0.1）を対で追加できます。遅延出力、シード ≤ 2147483647、ネイティブのカール関数が必要です。`false` の場合は Lua で再計算します。 |

粒子の候補が 32 個以上のとき、独立 VM で一括計算します。ParticleFX の GPU 描画はそのまま使用します。状態を持つ修飾処理、軌跡、カール場には従来の計算を使います。角度はラジアン、時間は秒です。`rate=0` は単発、`standaloneCount=0` は待機合成です。

```lua
emitter = {firstId, count, seed, burst, time, rate, life, stagger, shape, radius,
           direction, spread, speed, width, height, standaloneCount}
forces  = {accel, gravity, windX, windY, windZ, drag, swirl}
jitter  = {speedJitter, lifeJitter, gravityJitter, windJitter}  -- [0, 1]
packed  = B.particle("integrate", emitter, forces, jitter)
-- [age, life, u1..u6, j0..j3, x, y, z, vx, vy, vz] x count
```

待機合成では第 4 引数に衝突配列を追加できます。無効な寸法や半径はゼロにします。球の種類 0～3 は外側、内側、上半球、下半球の順です。各結果は 22 値に増え、末尾 4 値は初回衝突位置と衝突時の粒子の経過時間です。未衝突なら時間は −1 です。

```lua
collider = {floorOn, floorY, wallWidth, boxHeight, boxDepth, sphereRadius, sphereType,
            restitution, friction, scatter, centerX, centerY, centerZ, dynamicRadius}
packed = B.particle("integrate", emitter, forces, jitter, collider)
-- [age, life, u1..u6, j0..j3, x, y, z, vx, vy, vz, hitX, hitY, hitZ, hitAge] x count
```

引力や発生パスを追加するとき、手前の省略する配列には `{}` を渡します。XYZ の 3 値を引力には最大 6 点、発生パスには最大 16 点追加できます。巡回方式 0～3 は固定、最寄り、粒子番号順、粒子の経過時間順です。形状 0～5 はグリッド、球、リング、ライン、螺旋、ハートです。経由点が 2 点以上あれば形状より折れ線を優先します。衝突設定がなければ出力は各 18 値です。

```lua
attractor = {strength, radius, targetX, targetY, targetZ, captureRadius, tour,
             killOnArrival, stopOnArrival, ax1, ay1, az1, ax2, ay2, az2}
path = {shape, radius, columns, rows, layers, offsetX, offsetY, hollow, polar,
        dualCone, elevation, verticalSpread, x1, y1, z1, x2, y2, z2}
packed = B.particle("integrate", emitter, forces, jitter, {}, attractor, path)
```

飛行計算の戻り値は一次元配列です。列数が 0 なら各点に X、Y、Z、U、V、色相が入ります。列数を正にすると格子上の各点に対して X、Y、Z のみを返します。経路 0、1、2 は反射、ループ、通過を選択します。

---

## Section 3 — `@Aul2Box_Shader.anm2` 全 73 HLSL 5.0 シェーダー仕様

`Script/@Aul2Box_Shader.anm2` は **12 個の `--hidemenu` セクション・74 本の厳格 HLSL 5.0（`fxc.exe /WX /Ges /O3` 0 警告）シェーダー** を収録しています（全 42 Script2 ファイル合計 **356** 本：**342** `ps_5_0` ＋ **14** `cs_5_0`）。すべて FP16 プレマルチプライドアルファと IEEE-754 有限値防護を備えます。

**クロススクリプト呼び出し構文**：
```lua
obj.pixelshader("entry@Section@Aul2Box_Shader", dst, resources, constants, blend, sampler)
-- constants[k + 1] (Lua 1-based) -> cbuffer constant0 内の [k] (0-based float)
```

### 3.1 `@SDF_JFA`（3 本）
| # | 呼び出し名 | `t*` / `s*` | `cbuffer constant0` 逐 float 配置 (`[0..N-1]`) |
|---:|---|---|---|
| 1 | `jfa_seed@SDF_JFA@Aul2Box_Shader` | `t0`: `src` / なし | `[0] width`, `[1] height`, `[2] alphaThresh`, `[3] pad0` |
| 2 | `jfa_step@SDF_JFA@Aul2Box_Shader` | `t0`: `prevJfa` / なし | `[0] width`, `[1] height`, `[2] stepPx`, `[3] pad0` |
| 3 | `jfa_sdf@SDF_JFA@Aul2Box_Shader` | `t0`: `jfaTex`, `t1`: `origTex` / なし | `[0] width`, `[1] height`, `[2] mode`, `[3] outlineW`, `[4] glowRadius`, `[5] glowIntensity`, `[6] bevelRadius`, `[7] contourFreq`, `[8] outR`, `[9] outG`, `[10] outB`, `[11] glowR`, `[12] glowG`, `[13] glowB`, `[14] outerOnly`, `[15] pad0` |

### 3.2 `@RadianceCascades`（3 本）
| # | 呼び出し名 | `t*` / `s*` | `cbuffer constant0` 逐 float 配置 |
|---:|---|---|---|
| 4 | `rc_prepare@RadianceCascades@Aul2Box_Shader` | `t0`: `src` / なし | `[0] emissiveThresh`, `[1] emissiveBoost`, `[2] occluderThresh`, `[3] saturation`, `[4] tintR`, `[5] tintG`, `[6] tintB`, `[7] srgbInput` |
| 5 | `rc_cascade@RadianceCascades@Aul2Box_Shader` | `t0`: `sceneRad`, `t1`: `sceneSDF`, `t2`: `upperCasc` / `s0`: `smp` | `[0] width`, `[1] height`, `[2] cascadeIdx`, `[3] numCascades`, `[4] baseSpacing`, `[5] baseInterval`, `[6] maxSteps`, `[7] useSDF`, `[8] skyR`, `[9] skyG`, `[10] skyB`, `[11] rayBias` |
| 6 | `rc_resolve@RadianceCascades@Aul2Box_Shader` | `t0`: `cascade0`, `t1`: `origSrc` / なし | `[0] width`, `[1] height`, `[2] baseSpacing`, `[3] giStrength`, `[4] exposure`, `[5] compositeMode`, `[6] useAgX`, `[7] srgbOutput`, `[8] ambientR`, `[9] ambientG`, `[10] ambientB`, `[11] pad0` |

### 3.3 `@LightingPBR`（6 本）
| # | 呼び出し名 | `t*` / `s*` | `cbuffer constant0` 逐 float 配置 |
|---:|---|---|---|
| 7 | `relight_pbr@LightingPBR@Aul2Box_Shader` | `t0`: `albedoTex`, `t1`: `normalTex` / なし | `[0] width`, `[1] height`, `[2] lightX`, `[3] lightY`, `[4] lightZ`, `[5] lightR`, `[6] lightG`, `[7] lightB`, `[8] lightIntensity`, `[9] lightType`, `[10] metallic`, `[11] roughness`, `[12] anisotropy`, `[13] anisoAngle`, `[14] clearcoat`, `[15] clearcoatRough`, `[16] sheen`, `[17] sheenRough`, `[18] iridWeight`, `[19] iridThicknessNm`, `[20] iridIOR`, `[21] envStrength`, `[22] skyR`, `[23] skyG`, `[24] skyB`, `[25] groundR`, `[26] groundG`, `[27] groundB`, `[28] rimStrength`, `[29] exposure`, `[30] useAgX`, `[31] srgbIO` |
| 8 | `auto_normal@LightingPBR@Aul2Box_Shader` | `t0`: `src`, `t1`: `sdfTex` / なし | `[0] width`, `[1] height`, `[2] strength`, `[3] bevelWidth`, `[4] bevelHeight`, `[5] useSDF`, `[6] heightMode`, `[7] radiusPx` |
| 9 | `god_rays@LightingPBR@Aul2Box_Shader` | `t0`: `src` / `s0`: `smp` | `[0] width`, `[1] height`, `[2] lightU`, `[3] lightV`, `[4] density`, `[5] weight`, `[6] decay`, `[7] exposure`, `[8] numSamples`, `[9] hgG`, `[10] tintR`, `[11] tintG`, `[12] tintB`, `[13] thresh`, `[14] blendMode`, `[15] frameSeed` |
| 10 | `caustics@LightingPBR@Aul2Box_Shader` | `t0`: `src` / なし | `[0] width`, `[1] height`, `[2] time`, `[3] scale`, `[4] depth`, `[5] intensity`, `[6] dispersion`, `[7] speed`, `[8] octaves`, `[9] blendMode`, `[10] colR`, `[11] colG`, `[12] colB`, `[13] pad0` |
| 11 | `ssr_2d@LightingPBR@Aul2Box_Shader` | `t0`: `colorTex`, `t1`: `normalTex` / `s0`: `smp` | `[0] width`, `[1] height`, `[2] maxDistPx`, `[3] steps`, `[4] thickness`, `[5] roughness`, `[6] fresnelF0`, `[7] strength`, `[8] heightScale`, `[9] planeMode`, `[10] planeY`, `[11] pad0` |
| 12 | `gtao_25d@LightingPBR@Aul2Box_Shader` | `t0`: `colorTex`, `t1`: `normalTex` / `s0`: `smp` | `[0] width`, `[1] height`, `[2] radiusPx`, `[3] slices`, `[4] stepsPerSlice`, `[5] heightScale`, `[6] power`, `[7] multiBounce`, `[8] outputMode`, `[9] frameSeed`, `[10] pad0`, `[11] pad1` |

### 3.4 `@NoiseTurbulence`（5 本）
| # | 呼び出し名 | `t*` / `s*` | `cbuffer constant0` 逐 float 配置 |
|---:|---|---|---|
| 13 | `curl_warp@NoiseTurbulence@Aul2Box_Shader` | `t0`: `src`, `t1`: `sdfTex` / `s0`: `smp` | `[0] width`, `[1] height`, `[2] scale`, `[3] time`, `[4] seed`, `[5] strengthPx`, `[6] octaves`, `[7] warpLevels`, `[8] useSDF`, `[9] sdfRampPx`, `[10] advectSteps`, `[11] outputMode` |
| 14 | `perlin_worley@NoiseTurbulence@Aul2Box_Shader` | `t0`: `src` / なし | `[0] width`, `[1] height`, `[2] scale`, `[3] time`, `[4] seed`, `[5] mode`, `[6] octaves`, `[7] jitter`, `[8] smoothK`, `[9] edgeWidth`, `[10] blendAmt`, `[11] pad0`, `[12..14] col1RGB`, `[15..17] col2RGB` |
| 15 | `gabor_phasor@NoiseTurbulence@Aul2Box_Shader` | `t0`: `src` / なし | `[0] width`, `[1] height`, `[2] scale`, `[3] freq`, `[4] angleRad`, `[5] bandwidth`, `[6] time`, `[7] seed`, `[8] mode`, `[9] profile`, `[10] contrast`, `[11] blendAmt`, `[12..14] col1RGB`, `[15..17] col2RGB`, `[18] pad0`, `[19] pad1` |
| 16 | `simplex2s_fbm@NoiseTurbulence@Aul2Box_Shader` | `t0`: `src` / なし | `[0] width`, `[1] height`, `[2] scale`, `[3] time`, `[4] seed`, `[5] octaves`, `[6] lacunarity`, `[7] gain`, `[8] warpStrength`, `[9] mode`, `[10] blendAmt`, `[11] contrast`, `[12..14] col1RGB`, `[15..17] col2RGB`, `[18] pad0`, `[19] pad1` |
| 17 | `dither_bluenoise@NoiseTurbulence@Aul2Box_Shader` | `t0`: `src` / なし | `[0] width`, `[1] height`, `[2] bits`, `[3] mode`, `[4] strength`, `[5] frameIdx`, `[6] monochrome`, `[7] pad0` |

### 3.5 `@DeformWarp`（5 本）
| # | 呼び出し名 | `t*` / `s*` | `cbuffer constant0` 逐 float 配置 |
|---:|---|---|---|
| 18 | `mls_rigid@DeformWarp@Aul2Box_Shader` | `t0`: `src` / `s0`: `smp` | `[0] width`, `[1] height`, `[2] numPins`, `[3] mode`, `[4] alphaPow`, `[5] filterMode`, `[6] pad0`, `[7] pad1`, `[8..23] p0x,p0y..p7x,p7y`, `[24..39] q0x,q0y..q7x,q7y` |
| 19 | `conformal_lens@DeformWarp@Aul2Box_Shader` | `t0`: `src` / `s0`: `smp` | `[0] width`, `[1] height`, `[2] mode`, `[3..8] p0..p5`, `[9] centerU`, `[10] centerV`, `[11] zoom`, `[12] filterMode`, `[13..15] pad0..pad2` |
| 20 | `pom_displace@DeformWarp@Aul2Box_Shader` | `t0`: `albedoTex`, `t1`: `heightTex` / `s0`: `smp` | `[0] width`, `[1] height`, `[2] viewX`, `[3] viewY`, `[4] heightScale`, `[5] steps`, `[6] shadowEnable`, `[7..9] lightXYZ`, `[10] shadowStrength`, `[11] useLumaHeight` |
| 21 | `page_curl@DeformWarp@Aul2Box_Shader` | `t0`: `frontTex`, `t1`: `backTex` / `s0`: `smp` | `[0] width`, `[1] height`, `[2] progress`, `[3] angleRad`, `[4] radiusPx`, `[5] backTint`, `[6] shadowStr`, `[7] specStr`, `[8] useBackTex`, `[9..11] pad0..pad2` |
| 22 | `flow_advect@DeformWarp@Aul2Box_Shader` | `t0`: `src`, `t1`: `flowTex` / `s0`: `smp` | `[0] width`, `[1] height`, `[2] mode`, `[3] strength`, `[4] steps`, `[5] centerU`, `[6] centerV`, `[7] brushRadius`, `[8] brushAngle`, `[9] shutterBlur`, `[10] useFlowTex`, `[11] frameSeed` |

### 3.6 `@CinematicPost`（7 本）
| # | 呼び出し名 | `t*` / `s*` | `cbuffer constant0` 逐 float 配置 |
|---:|---|---|---|
| 23 | `kawase_down@CinematicPost@Aul2Box_Shader` | `t0`: `src` / `s0`: `smp` | `[0] invW`, `[1] invH`, `[2] offset`, `[3] isPrefilter`, `[4] threshold`, `[5] softKnee`, `[6] clampMax`, `[7] pad0` |
| 24 | `kuwahara_aniso@CinematicPost@Aul2Box_Shader` | `t0`: `src`, `t1`: `tensorTex` / `s0`: `smp` | `[0] width`, `[1] height`, `[2] radius`, `[3] sharpness`, `[4] alphaEcc`, `[5] qPower`, `[6] pad0`, `[7] pad1` |
| 25 | `tonemap_color@CinematicPost@Aul2Box_Shader` | `t0`: `src` / なし | `[0] mode`, `[1] exposureEV`, `[2] punchySat`, `[3] outLinear`, `[4] srgbInput`, `[5] okLightness`, `[6] okChroma`, `[7] okHueRad`, `[8] tempShift`, `[9] tintShift`, `[10] contrast`, `[11] vignette` |
| 26 | `kawase_up@CinematicPost@Aul2Box_Shader` | `t0`: `lowMip`, `t1`: `highTex` / `s0`: `smp` | `[0] invW`, `[1] invH`, `[2] offset`, `[3] weight`, `[4] isFinalComposite`, `[5] origGain`, `[6..8] tintRGB`, `[9..11] pad0..pad2` |
| 27 | `kuwahara_tensor@CinematicPost@Aul2Box_Shader` | `t0`: `src` / なし | `[0] width`, `[1] height`, `[2] sigmaRho`, `[3] pad0` |
| 28 | `spectral_ca@CinematicPost@Aul2Box_Shader` | `t0`: `src` / `s0`: `smp` | `[0] width`, `[1] height`, `[2] strength`, `[3] centerU`, `[4] centerV`, `[5] radialPow`, `[6] tangential`, `[7] falloff` |
| 29 | `lut3d_tetra@CinematicPost@Aul2Box_Shader` | `t0`: `src`, `t1`: `lutTex` / なし | `[0] lutSize`, `[1] strength`, `[2] layoutMode`, `[3] pad0` |

### 3.7 `@FluidReaction`（6 本）
| # | 呼び出し名 | `t*` / `s*` | `cbuffer constant0` 逐 float 配置 |
|---:|---|---|---|
| 30 | `fluid_advect@FluidReaction@Aul2Box_Shader` | `t0`: `velTex`, `t1`: `qtyTex`, `t2`: `obsTex` / `s0`: `smp` | `[0] width`, `[1] height`, `[2] dt`, `[3] dissipation`, `[4] useMacCormack`, `[5] useObstacle`, `[6] splatU`, `[7] splatV`, `[8] splatRadius`, `[9..12] splatVal0..3`, `[13] splatActive`, `[14] isVelocity`, `[15] pad0` |
| 31 | `gray_scott@FluidReaction@Aul2Box_Shader` | `t0`: `stateTex`, `t1`: `maskTex` / なし | `[0] width`, `[1] height`, `[2] dt`, `[3] feed`, `[4] kill`, `[5] diffU`, `[6] diffV`, `[7] seedU`, `[8] seedV`, `[9] seedRadius`, `[10] seedActive`, `[11] useMask`, `[12] vizMode`, `[13..15] col1RGB`, `[16..18] col2RGB`, `[19] pad0` |
| 32 | `fluid_vorticity@FluidReaction@Aul2Box_Shader` | `t0`: `velTex` / なし | `[0] width`, `[1] height`, `[2] dt`, `[3] curlStrength` |
| 33 | `fluid_divergence@FluidReaction@Aul2Box_Shader` | `t0`: `velTex`, `t1`: `obsTex` / なし | `[0] width`, `[1] height`, `[2] useObstacle`, `[3] pad0` |
| 34 | `fluid_jacobi@FluidReaction@Aul2Box_Shader` | `t0`: `presTex`, `t1`: `divTex`, `t2`: `obsTex` / なし | `[0] width`, `[1] height`, `[2] omega`, `[3] useObstacle` |
| 35 | `fluid_project@FluidReaction@Aul2Box_Shader` | `t0`: `velTex`, `t1`: `presTex`, `t2`: `obsTex` / なし | `[0] width`, `[1] height`, `[2] useObstacle`, `[3] pad0` |

### 3.8 `@SDF_Raymarch3D`（1 本）
| # | 呼び出し名 | `t*` / `s*` | `cbuffer constant0` 逐 float 配置 |
|---:|---|---|---|
| 36 | `raymarch_csg@SDF_Raymarch3D@Aul2Box_Shader` | なし / なし | `[0] width`, `[1] height`, `[2] time`, `[3] scenePreset`, `[4..6] camPosXYZ`, `[7..9] camTgtXYZ`, `[10] fovDeg`, `[11] blendK`, `[12] twistAmt`, `[13] repeatSpan`, `[14] metallic`, `[15] roughness`, `[16] iridWeight`, `[17] iridThickNm`, `[18] glassIOR`, `[19] glowStrength`, `[20] lightAzim`, `[21] lightElev`, `[22] exposure`, `[23] useAgX`, `[24] bgTransparent`, `[25..27] baseRGB`, `[28..30] accentRGB`, `[31] pad0` |

### 3.9 `@FrontierGeom`（4 本）
| # | 呼び出し名 | `t*` / `s*` | `cbuffer constant0` 逐 float 配置 |
|---:|---|---|---|
| 37 | `sdf_analytic_shapes@FrontierGeom@Aul2Box_Shader` | なし / なし | `[0] w`, `[1] h`, `[2] time`, `[3] shapeType`, `[4..7] p0..p3`, `[8] smoothK`, `[9] bevelW`, `[10] neonW`, `[11] mode`, `[12..14] col1RGB`, `[15..17] col2RGB`, `[18] pad0`, `[19] pad1` |
| 38 | `sdf_bevel_neon@FrontierGeom@Aul2Box_Shader` | `t0`: `srcTex`, `t1`: `sdfTex` / `s0`: `smp` | `[0] w`, `[1] h`, `[2] bevelW`, `[3] bevelSlope`, `[4] profile`, `[5] neonW`, `[6] neonOff`, `[7] neonInt`, `[8] lAzim`, `[9] lElev`, `[10..12] cRGB`, `[13..15] lRGB`, `[16] specPow`, `[17..19] pad0..pad2` |
| 39 | `conformal_mobius_droste@FrontierGeom@Aul2Box_Shader` | `t0`: `srcTex` / `s0`: `smp` | `[0] w`, `[1] h`, `[2] mode`, `[3] r1`, `[4] r2`, `[5] branches`, `[6] twists`, `[7] zoom`, `[8] rotRad`, `[9] shiftX`, `[10] shiftY`, `[11] time` |
| 40 | `conformal_poincare_tile@FrontierGeom@Aul2Box_Shader` | `t0`: `srcTex` / `s0`: `smp` | `[0] w`, `[1] h`, `[2] pN`, `[3] qN`, `[4] zoom`, `[5] rotRad`, `[6] panX`, `[7] panY`, `[8] edgeW`, `[9] parityTint`, `[10] pad0`, `[11] pad1` |

### 3.10 `@FrontierVFX`（13 本）
| # | 呼び出し名 | `t*` / `s*` | `cbuffer constant0` 逐 float 配置 |
|---:|---|---|---|
| 41 | `bloom_karis_down@FrontierVFX@Aul2Box_Shader` | `t0`: `srcTex` / `s0`: `smp` | `[0] texelX`, `[1] texelY`, `[2] useKaris`, `[3] thresh`, `[4] softKnee`, `[5] clampMax`, `[6] pad0`, `[7] pad1` |
| 42 | `bloom_tent_up@FrontierVFX@Aul2Box_Shader` | `t0`: `lowMip`, `t1`: `highTex` / `s0`: `smp` | `[0] texelX`, `[1] texelY`, `[2] weight`, `[3] isFinal`, `[4] origGain`, `[5..7] tintRGB` |
| 43 | `cas_sharpen@FrontierVFX@Aul2Box_Shader` | `t0`: `srcTex` / なし | `[0] w`, `[1] h`, `[2] sharpness`, `[3] hdrMode` |
| 44 | `film_halation@FrontierVFX@Aul2Box_Shader` | `t0`: `origTex`, `t1`: `mip1Tex`, `t2`: `mip2Tex` / `s0`: `smp` | `[0] w`, `[1] h`, `[2] intensity`, `[3] tailMix`, `[4..6] wRGB`, `[7] srgbIO` |
| 45 | `bokeh_catseye@FrontierVFX@Aul2Box_Shader` | `t0`: `srcTex` / `s0`: `smp` | `[0] w`, `[1] h`, `[2] radius`, `[3] catseye`, `[4] barrelRatio`, `[5] hiBoost`, `[6] locaShift`, `[7] frameIdx` |
| 46 | `dither_stbn@FrontierVFX@Aul2Box_Shader` | `t0`: `srcTex` / なし | `[0] w`, `[1] h`, `[2] bits`, `[3] strength`, `[4] frameIdx`, `[5] mode`, `[6] pad0`, `[7] pad1` |
| 47 | `laplacian_reduce@FrontierVFX@Aul2Box_Shader` | `t0`: `srcTex` / `s0`: `smp` | `[0] stepX`, `[1] stepY`, `[2] pad0`, `[3] pad1` |
| 48 | `laplacian_expand_blend@FrontierVFX@Aul2Box_Shader` | `t0`: `gaCur`, `t1`: `gbCur`, `t2`: `gaLow`, `t3`: `gbLow`, `t4`: `accLow` / `s0`: `smp` | `[0] w`, `[1] h`, `[2] split`, `[3] feather`, `[4] dirX`, `[5] dirY`, `[6] maskMode`, `[7] isBase` |
| 49 | `saber_plasma_sdf@FrontierVFX@Aul2Box_Shader` | `t0`: `srcTex`, `t1`: `sdfTex` / `s0`: `smp` | `[0] w`, `[1] h`, `[2] time`, `[3] coreW`, `[4] glowSpread`, `[5] intensity`, `[6] flickerAmp`, `[7] noiseScale`, `[8] noiseAmp`, `[9] compMode`, `[10..12] cRGB`, `[13..15] gRGB` |
| 50 | `shadow_area_cone@FrontierVFX@Aul2Box_Shader` | `t0`: `srcTex` / `s0`: `smp` | `[0] w`, `[1] h`, `[2] angleRad`, `[3] lengthPx`, `[4] softness`, `[5] opacity`, `[6] falloff`, `[7] shadowOnly`, `[8..10] sRGB`, `[11] frameIdx` |
| 51 | `sapphire_glint@FrontierVFX@Aul2Box_Shader` | `t0`: `srcTex` / `s0`: `smp` | `[0] w`, `[1] h`, `[2] thresh`, `[3] intensity`, `[4] rayLen`, `[5] rays`, `[6] angleRad`, `[7] chroma`, `[8..10] tRGB`, `[11] pad0` |
| 52 | `inertial_shake_blur@FrontierVFX@Aul2Box_Shader` | `t0`: `srcTex` / `s0`: `smp` | `[0] w`, `[1] h`, `[2] dx`, `[3] dy`, `[4] rotRad`, `[5] zoom`, `[6] velX`, `[7] velY`, `[8] velRot`, `[9] shutter`, `[10] wrapMode`, `[11] frameIdx` |
| 53 | `ntsc_vhs_yiq@FrontierVFX@Aul2Box_Shader` | `t0`: `srcTex` / `s0`: `smp` | `[0] w`, `[1] h`, `[2] time`, `[3] chromaBlur`, `[4] crosstalk`, `[5] headSwitch`, `[6] trackNoise`, `[7] scanlines` |

### 3.11 `@SDF_IQ2D`（6 本 — 解析 IQ 2D SDF・CSG・Mixbox 分光混色・ガイドフィルタ・照明ページカール）
| # | 呼び出し名 | `t*` / `s*` | `cbuffer constant0` 逐 float 配置 |
|---:|---|---|---|
| 54 | `sdf_iq2d_prim@SDF_IQ2D@Aul2Box_Shader` | なし / なし | `[0] w`, `[1] h`, `[2] shapeId` (`0..14`), `[3] cx`, `[4] cy`, `[5] rotRad`, `[6] scale`, `[7..10] p0..p3`, `[11] extra0`, `[12] extra1`, `[13] roundRad`, `[14] onionThick`, `[15] repeatMode`, `[16] repeatP0`, `[17] repeatP1`, `[18] outlineW`, `[19] glowRad`, `[20] glowInt`, `[21..24] fillRGBA`, `[25..27] outRGB`, `[28..30] glowRGB`, `[31] pad0` |
| 55 | `sdf_iq2d_csg@SDF_IQ2D@Aul2Box_Shader` | なし / なし | `[0] w`, `[1] h`, `[2] csgOp` (`0..6`), `[3] smoothK`, `[4] steps`, `[5] shapeA`, `[6] ax`, `[7] ay`, `[8] aSizeX`, `[9] aSizeY`, `[10] aRot`, `[11] shapeB`, `[12] bx`, `[13] by`, `[14] bSizeX`, `[15] bSizeY`, `[16] bRot`, `[17] bevelW`, `[18] lightAzim`, `[19] specStr`, `[20..22] col1RGB`, `[23..25] col2RGB`, `[26] pad0`, `[27] pad1` |
| 56 | `mixbox_spectral_blend@SDF_IQ2D@Aul2Box_Shader` | `t0`: `texA`, `t1`: `texB` / `s0`: `smp` | `[0] mixFactor`, `[1] useTexB`, `[2] gradMode`, `[3] gradAngle`, `[4..6] tintRGB`, `[7..9] tint2RGB`, `[10] strength`, `[11] pad0` |
| 57 | `guided_filter_2d_ps@SDF_IQ2D@Aul2Box_Shader` | `t0`: `srcTex`, `t1`: `guideTex` / `s0`: `smp` | `[0] w`, `[1] h`, `[2] radius` (`1..32`), `[3] eps`, `[4] useGuide`, `[5] strength`, `[6] lumaOnly`, `[7] pad0` |
| 58 | `page_curl_lit@SDF_IQ2D@Aul2Box_Shader` | `t0`: `frontTex`, `t1`: `backTex` / `s0`: `smp` | `[0] width`, `[1] height`, `[2] progress`, `[3] angleRad`, `[4] radiusPx`, `[5] backTint`, `[6] shadowStr`, `[7] specStr`, `[8] useBackTex`, `[9] lightAzim`, `[10] lightElev`, `[11] roughness`, `[12] ambientStr`, `[13..15] backRGB` |
| 59 | `aul2_builtin_color@SDF_IQ2D@Aul2Box_Shader` | `t0` → `src` | `[0..2] value`, `[3] mode` (0 RGB, 1 RGB + Y, 2 ΔY, 3 gain) |
| 60 | `aul2_builtin_mosaic@SDF_IQ2D@Aul2Box_Shader` | `cs_5_0` | `tileSize` |
| 61 | `aul2_builtin_shift@SDF_IQ2D@Aul2Box_Shader` | `ps_5_0` | `delta.xy, padding.xy, pairIndex` |
| 62 | `aul2_builtin_radial@SDF_IQ2D@Aul2Box_Shader` | `cs_5_0` | `strength, samples, padding.xy, reserved.xy, firstGroupY` |
| 63 | `aul2_builtin_direction@SDF_IQ2D@Aul2Box_Shader` | `cs_5_0` | `sampleStep.xy, padding.xy, radius, signedRun, firstGroupY` |
| 64 | `aul2_builtin_mask@SDF_IQ2D@Aul2Box_Shader` | `ps_5_0` | `t0 × t1.a` |
| 65 | `aul2_builtin_geometry@SDF_IQ2D@Aul2Box_Shader` | `ps_5_0` | `outputHeight` |
| 66 | `aul2_builtin_polar@SDF_IQ2D@Aul2Box_Shader` | `ps_5_0` | `outerRadius, centerWidth` |
| 67 | `aul2_builtin_gradient@SDF_IQ2D@Aul2Box_Shader` | `ps_5_0` | `firstStop, lastStop, centerY, span` |
| 68 | `aul2_builtin_bevel@SDF_IQ2D@Aul2Box_Shader` | `ps_5_0` | `direction, width, gain` |
| 69 | `aul2_builtin_raster@SDF_IQ2D@Aul2Box_Shader` | `cs_5_0` | `wavelength, phase, amplitude` |
| 70 | `aul2_builtin_ripple@SDF_IQ2D@Aul2Box_Shader` | `ps_5_0` | `center, wavelength, height, travel` |
| 71 | `aul2_builtin_lens_prefix@SDF_IQ2D@Aul2Box_Shader` | `cs_5_0` | `dimensions, samplePitch, diameter` |
| 72 | `aul2_builtin_lens@SDF_IQ2D@Aul2Box_Shader` | `cs_5_0` | `radius, batches, firstGroupY, norm, samplePitch, diameter, reserved, spans[254]` |
| 73 | `aul2_builtin_lens_reduce@SDF_IQ2D@Aul2Box_Shader` | `cs_5_0` | `dimensions, samplePitch` |

---

## Section 4 — 9 `.aux2` Lua ブリッジ（全 97 関数）、`aul2box_bus.hpp` v2.0 ＆ `D3D11StateGuard`

### 4.1 ゼロコピー 2 段ディスパッチ定型（`::Dispatch`）

`AudioKit.aux2` を除く 8 つの GPU `.aux2` プラグインは、`obj.getpixeldata` による GPU→CPU 読戻しを発生させずに D3D11 FP16 テクスチャを直接処理します。

```lua
local mod = obj.module("CompKit")
if mod then
    local tok = mod.prepare_rsmb({ shutter_angle = 180, samples = 12, sensitivity = 1.0, max_blur_px = 64 })
    if tok and tok > 0 then
        obj.effect("CompKit::Dispatch", "token", tok)
    end
end
```

### 4.2 全 9 `.aux2` プラグイン Lua エクスポート一覧（計 97 関数）

GPU 8 モジュールには `dispatch_status(token)` が追加されました。`obj.effect` 直後に確認します。0 は不明、1 は投入済み、2 は未実行、3 は部分的な書き込みの可能性があるため再適用を避けます。GfxCore_GPU の `fluid_frame(id, width, height, paired, multigrid=false)` は最終計算フレームを返し、初期状態では −1 です。

#### 1. `obj.module("PerfOpt")`（17 関数・`PerfOpt::Dispatch`）
| 関数 | 概要 |
|---|---|
| `qpc_us()` | 単調高精度 QPC マイクロ秒時刻 |
| `record_metric(name, us, gc_kb, draws, readbacks)` / `record_alert(severity, text)` | パフォーマンスドックへ計測値・警告を送信 |
| `get_metrics()` | `fps_est, last_us, ema_us, p95_us, max_us, vram_used_mb, vram_budget_mb, ram_mb, pool_kb, evictions, cache_gen, total_draws, total_readbacks, alert_count, pressure_level, shader_count` |
| `prepare_fast_blur(radius, aspect, quality, keep_alpha, legacy_radius)` | LDS 分離ガウシアン / Dual-Kawase |
| `prepare_fast_glow(threshold, soft_knee, intensity, radius, blend_mode, tint_r,g,b, anamorphic)` | Karis 抗点滅 HDR グロー |
| `prepare_fast_outline(ol_w, ol_r,g,b,a, sh_x,sh_y,sh_blur, sh_r,g,b,a, alpha_thresh)` | JFA+1 $O(\log N)$ 縁取り＆影 |
| `prepare_anime4k(scale, filter_mode, strength, line_thin, anti_ring, cas_hdr)` / `prepare_cas(strength, hdr_mode, scale)` | Anime4K-v4 / Lanczos-3 / FidelityFX CAS |
| `prepare_oklab_key(r,g,b, tol, soft, despill, feather, choke, view_matte)` | Oklab クロマキー |
| `prepare_noise_grain(mode, strength, scale, octaves, speed, chroma, seed)` | OpenSimplex2S fBm / HDR フィルムグレイン |
| `prepare_stats(alpha_thresh)` / `get_last_stats()` / `get_last_histogram()` | 1.2 KB GPU 輝度・BBox・256 ビンヒストグラム計算 |
| `purge_caches()` / `get_capabilities()` | VRAM プール解放＆協調通知 / 能力テーブル |

#### 2. `obj.module("CompKit")`（14 関数・`CompKit::Dispatch`、テーブル/位置引数両対応）
`prepare_rsmb`, `prepare_retime_mosh`, `prepare_svgf`, `prepare_ibk_key`, `prepare_bezier_roto`, `prepare_planar_track`, `prepare_optical_flares`, `prepare_z_defocus`, `prepare_stabilizer`, `prepare_smartvector_uv`, `prepare_laplacian_blend`, `clear_cache`, `get_capabilities`。

#### 3. `obj.module("GfxCore_GPU")`（19 関数・`GfxCore::Dispatch`）

`B.particle("animation", path)` は `GfxCore_GPU.particle_animation(path)` を呼び出します。ローカルにある 32 KiB 以下の通常ファイル（`.anm`、`.anm2`、`.txt`）を絶対パスで指定します。戻り値には数値変換式、セクションの区切り、パラメーターの初期値が含まれます。拒否された場合は空文字列が返ります。粒子スクリプトは利用者のコードを実行せずに式を解析します。

`B.api.gpu("lens_preset", path)` / `GfxCore_GPU.lens_preset(path)` ローカルの OFP v3 または AULENS 1 を読みます。先頭は成功フラグ（1 または 0）で、その後に表示要素ごとに32個の数値が続きます。

`prepare_builtin(kind, a, b, ...) → token`

以下は低レベル API のモード番号です。モード 0 は透明領域の対称拡張、1 は対称クリッピングです。a と b に左右、上下それぞれ片側の整数ピクセル数を指定します。2 は RGB24 と輝度保持（0 または 1）、3 は明るさ（0–200）と 0、4 は同じ値の輝度と彩度（0–200）を取ります。

5/6 は拡張またはサイズ固定ぼかし、7/8 は中心 Y または角度による斜めクリッピング、9 は境界ぼかし、10 はモザイク、11–16 は色ずれ、17 は方向ブラー、18 はミラー、19 は中央の円形マスク、20 は極座標変換、21 は中央の放射ブラーです。円形マスクはホストが描いた円を使います。`prepare_quads` の 13 は画像を変形して一時バッファに描画します。旧形式の 20 要素の行ではピクセル単位の UV、5 要素の頂点では正規化 UV を使います。

バインド後は元のエフェクト名で呼び出せます。以下はレンズブラー、グラデーション、凸エッジ、ラスター、波紋の順です。グラデーションの色に −1 を指定すると元の色を保持します。時間はオブジェクト内の秒数です。ランダム振幅と縦ラスターはホストが処理します。

呼び出しごとに一つの形式を選びます。低レベル関数が返すトークンを `B.render.submit(obj, "gfx", gfx, token)` で送信します。通常は結果確認とフォールバックを行うバインド済みの `obj.effect` を使います。レンズブラーの対応半径は 0～100 です。

```text
gfx.prepare_builtin(22, radius, 0)
gfx.prepare_builtin(23, color1, color2, centerY, width)
gfx.prepare_builtin(24, width, angle, height)
gfx.prepare_builtin(25, amplitude, wavelength, cycle, obj.time)
gfx.prepare_builtin(26, wavelength, height, speed, centerX, centerY, obj.time)
```

`prepare_quads(9, data, w, h, 0, 0, 0) → token`

`B.render.sprites(obj, vertices, alpha)` は同じテクスチャの四角形 1–4096 個を順に描画します。不透明度は一括または個別に指定できます。`tempbuffer` への通常合成でカリングとビルボードをオフにします。モード 9 の頂点は `x,y,z,u,v,alpha` 順です。`get_capabilities()` の `sprite_draws` と `sprite_fallbacks` で GPU 描画とホスト描画の回数を確認できます。

通常のオフスクリーン描画には `B.render.drawpoly(obj, vertices, arity, alpha)` を使います。1 回につき最大 16384 頂点です。モード 10 は色付き四角形、11 は色付き三角形で、頂点は `x,y,z,r,g,b,a` 順のストレート RGB です。12 はモード 9 と同じ頂点形式のテクスチャ三角形です。SDK 描画を試す場合は `prepare_quads` の第 5 引数を 1 にします。

フレームバッファに同じ形状を繰り返し描くには `B.render.instances(obj, face, xyz, alpha)` を使います。`face` に `{x,y,z,u,v}` または `{x,y,z,r,g,b,a}` 形式で 3 個か 4 個のローカル頂点を指定し、移動量を `{x1,y1,z1,x2,y2,z2,...}` の順に並べます。1 回につき三角形 21,845 個または四角形 4,096 個までです。不透明度の初期値は 1 です。`false` が返った場合は通常の描画を行ってください。

`B.render.drawpoly(obj, vertices, arity, alpha, order)` は既定で同一平面上の描画順を維持します。`"camera"` を指定すると、特殊合成で同じ Z 値を持つ複数の面の最初のバッチを SDK のカメラキューに渡せます。既定のサンプリングでカリングとビルボードが無効の場合に限ります。重なる面の順序は視点により変わることがあります。

`prepare_shader(name, target, sources, constants, sampler, x, y, z) → token`

`prepare_shader(name, "object", sources, constants, sampler, x, y, z, effect_id) → token`

B.render.final_pixel は現在のオブジェクトへ書き込む最後のピクセル処理でのみ使用します。現在の効果 ID が自動で渡されます。描画や変形などの処理が続く場合は B.render.pixel を使用してください。

[GfxCore 描画 API v1](../../NativeSrc/PublicSDK/gfxcore_render_api.h) には他のプラグインから D3D11 テクスチャを直接渡せます。get_capabilities() で render_api、native_draws、script_draws、standard_draws、render_fallbacks を取得できます。回数はプラグインの読み込みから累積します。最上段のグループは対象の図形、画像、動画、テキストに対して draw_standard を呼び出し、グループ、対象 ID、標準描画を確認します。ホストの色調補正、ぼかし、単色化、縁取り、モザイク、色ずれの処理後に標準描画を送信できます。単一の平面クリッピングではホストのマスク処理を維持します。その他の映像効果、グループの入れ子、複雑なクリッピングはホストに任せます。standard_draws は成功回数です。

オブジェクトに書き込む最終計算には B.render.final_compute を使います。スイートのディスパッチャーでは最後の処理だけ B.render.submit(obj, key, mod, token, start, true) とします。中間テクスチャや後続の描画がある場合は末尾の引数を省略してください。

`prepare_shader(name, target, sources, constants, sampler, 0, 0, 0, slot, steps) → token`

ピクセルシェーダーを 2～32 回実行します。各回で 1 始まりの slot の定数を steps の対応値に置き換え、出力を次回の先頭入力テクスチャに使います。

内蔵シェーダーには `B.render.pixel(obj, ...)` または `B.render.compute(obj, ...)` を使用します。処理結果を確認し、処理を開始できなかった場合は Script2 を使用します。
`prepare_radiance_cascades`, `prepare_fluid_step`, `prepare_kawase_bloom`, `prepare_kuwahara`, `prepare_jfa_sdf`, `prepare_lut3d`, `prepare_agx_spectral`, `set_lut3d(slot, size, float_array)`, `clear_vram_cache`, `get_capabilities`。

#### 4. `obj.module("ParticleFX")`（7 関数・`ParticleFX::Dispatch`）
`prepare_particles`（最大 1,048,576 Radix ソート＋深度衝突粒子）, `prepare_clouds`, `prepare_fire_smoke`（炎/爆発/煙/深度霧）, `prepare_mpm_2d`（256² RGB ピクセル融解対応 GPU 2D MLS-MPM）, `clear_cache`, `get_capabilities`。

#### 5. `obj.module("AudioKit_Bridge")`（6 関数・`::Dispatch` なし）
`soundregister(path_utf8[, layer, frame, length])`, `analyze_wav_beats(path_utf8[, fps=60])`（`.bpm`, `.phase_sec`, `.beat_frames`, `.onset_frames` 等）, `measure_lufs(left_pcm[, sr=48000, right_pcm])`, `live_bus()`（リアルタイム MIR・EBU R128 LUFS・True Peak スナップショット）, `get_capabilities`。

#### 6. `obj.module("Mesh3D")`（6 関数・`Mesh3D::Dispatch`）
`prepare_render(opts_tbl)`（`.glb`/`.gltf`/`.obj`/`.pmd`/`.pmx`＋5 形状・HDRI IBL・`weighted_oit` / `exact_oit`・PCSS・Shadow Catcher・XeGTAO・512 ボーン/VMD/モーフ）, `preload_mesh(path_utf8)`, `get_mesh_info(path_utf8)`, `clear_cache`, `get_capabilities`。

#### 7. `obj.module("TextVec")`（7 関数・`TextVec::Dispatch`）
`prepare_svg_lottie(opts_tbl)`（SVG2 / Lottie v2）, `prepare_mtsdf_text(opts_tbl)`（縦書き CJK・COLRv1・LRU アトラス）, `prepare_shape(opts_tbl)`, `get_file_info(path_utf8)`, `clear_cache`, `get_capabilities`。

#### 8. `obj.module("SmartFX")`（10 関数・`SmartFX::Dispatch`）
`prepare_anime4k(..., [onnx_path])`（4K タイル SR 対応）, `prepare_depth_relight(..., [onnx_path])`, `prepare_matting(..., [onnx_path])`（RVM / SAM2 対応）, `prepare_denoise(..., [onnx_path])`, `prepare_frame_interp(tbl \| timestep, reset_history[, onnx_path])`（RIFE 補間）, `prepare_inpaint(tbl \| ...[, onnx_path])`（LaMa 消去修復）, `inspect_model(onnx_path)`, `clear_cache`, `get_capabilities`。

#### 9. `obj.module("ColorIO")`（9 関数・`ColorIO::Dispatch`）
`prepare_aces_grade(...)`（ACES 2.0 / 10 Log IDT × 7 ODT / `.cube` 3D LUT / 6 扇区カーブ）, `prepare_scopes(use_oklab_vec, is_linear, hdr_ceil, stride, display_mode)`, `get_last_scope_stats()`, `get_project_prefs()`, `set_exr_aov_layer(layer_name)`, `list_exr_layers(path_utf8)`, `clear_cache`, `get_capabilities`。

---

### 4.3 `NativeSrc/PublicSDK/aul2box_bus.hpp`（v2.0）＆ `d3d11_state_guard.hpp` C++ SDK

`aul2box_bus.hpp`（`kBusSdkVersion = 20000u`、v1 `10200u` と 100% 後方互換）は **Header-Only・C++17/20・外部依存ゼロ・ハードリンクゼロ** の公開 SDK です。`GetModuleHandleW` + `GetProcAddress` のみを用い **`LoadLibraryW` を一切呼ばない** ため、AviUtl2 の `.au2pkg` ホットアンインストールを阻害しません。

| 供給モジュール | C-ABI シンボル | RAII / 型付き取得関数（`aul2box_bus::`） | DXGI 形式・構造体・用途 |
|---|---|---|---|
| `GfxCore.aux2` | `GfxCore_GetStbnSRV` | `acquire_stbn_srv(dev)` | `Texture3D` 64×64×16 `R8_UNORM` 時空間ブルーノイズ |
| `Mesh3D.aux2` | `Mesh3D_GetLastDepthSRV` / `NormalSRV` / `MotionSRV` / `ObjectIdSRV` | `acquire_3d_depth_srv` / `3d_normal` / `3d_motion` / `3d_object_id` | `R32_FLOAT` 深度・法線・3D 動きベクトル・Object ID / Cryptomatte |
| `SmartFX.aux2` | `SmartFX_GetLastDepthSRV` / `NormalSRV` / `MatteSRV` | `acquire_ai_depth_srv` / `acquire_best_depth_srv` / `normal` / `matte` | 単眼深度・表面法線・前景ソフトマット |
| `CompKit.aux2` | `CompKit_GetLastFlowSRV` | `acquire_flow_srv(dev)` | `R16G16_FLOAT` / `R32G32_FLOAT` 双方向光流ベクトル |
| `ColorIO.aux2` | `ColorIO_GetLut3DSRV` | `acquire_color_lut3d_srv(dev)` | `Texture3D` アクティブ `.cube` 3D LUT SRV |
| 各 AOV 供給元 | `Aul2Box_GetAovMeta` | `get_aov_meta` / `get_3d_aov_meta` / `get_ai_aov_meta` / `get_comp_aov_meta` | **`Aul2AovMeta`**（`struct_size`, `frame_id`, `width`, `height`, `flags` [`kAovFlag*`], `depth_near`, `depth_far`, `view_proj[16]`, `gpu_time_ms`） |
| `AudioKit.aux2` | `AudioKit_GetLiveBus` | `get_audio_live_bus(&bus)` | **`Aul2AudioLiveBus`**（`struct_size`, `frame_id`, `rms`, `peak`, `lufs_momentary`, `lufs_short`, `bass`, `mid`, `treble`, `beat`, `onset`, `bpm`, `pitch_hz`） |
| `PerfOpt.aux2` | `Aul2Box_BusRegisterPluginV2` / `PerfOpt_ReportGpuMetrics` / v1 3 関数 | `register_plugin_v2` / `ScopedMemoryConsumer` / `report_gpu_metrics` / `report_metrics` | v2 プラグイン登録（v1 自動フォールバック）・協調 VRAM 回収・実測ハードウェア GPU ミリ秒報告 |

- **`Aul2GpuTimerRing` / `ScopedGpuTimer`**（`aul2box_bus.hpp`）：3 スロット非ブロッキング D3D11 ハードウェア GPU タイムスタンプ計測リング（`D3D11_ASYNC_GETDATA_DONOTFLUSH` 厳守・パイプラインストール完全ゼロ、`last_ms()` / `ema_ms()` / デバイス変更自動リセット）。
- **`D3D11StateGuard`**（`NativeSrc/PublicSDK/d3d11_state_guard.hpp`）：IA / VS / GS / HS / DS / PS / CS（UAV カウンタ保持）/ RS（16 Viewport・Scissor）/ OM の全ステージを RAII 保存・復元し、`ClearState()` を一切呼ばず `unbind_hazards()`・`unbind_compute_io()`・`flush_vram_reclaim()` を提供。

> **所有権と状態復元契約（Bus SDK v1.1+ / v2.0）**：各 `*_GetLast*SRV` は供給側ミューテックス内で `AddRef()` した所有ポインタを返し、`acquire_*_srv(dev)` が `ScopedSrvRef::attach` で受領・同一 `ID3D11Device` 検証・スコープ終了時 `Release()` を自動化します。`func_proc_video` には必ず `D3D11StateGuard` を適用してください。

```cpp
#include "aul2box_bus.hpp"
#include "d3d11_state_guard.hpp"

static aul2box_bus::ScopedMemoryConsumer* g_consumer = nullptr;
static aul2box_bus::Aul2GpuTimerRing      g_gpu_timer;

static uint64_t on_pressure(int level, void* ud) {
    auto* eng = static_cast<MyGpuEngine*>(ud);
    if (!eng) return 0ULL;
    return (level >= aul2box_bus::kPressureCrit) ? eng->purge_all() : eng->evict_lru();
}

void init_bus(MyGpuEngine* eng) {
    if (!g_consumer) g_consumer = new aul2box_bus::ScopedMemoryConsumer();
    g_consumer->register_now("MyPlugin", &on_pressure, eng); // register_plugin_v2 自動利用
}

void uninit_bus() { // 必ず UninitializePlugin 内で明示解除する
    g_gpu_timer.reset();
    if (g_consumer) { g_consumer->unregister(); delete g_consumer; g_consumer = nullptr; }
}

void render_pass(ID3D11Device* dev, ID3D11DeviceContext* ctx) {
    aul2box_bus::D3D11StateGuard guard(ctx);
    aul2box_bus::ScopedGpuTimer  timer(g_gpu_timer, dev, ctx);

    Aul2AovMeta meta{};
    aul2box_bus::get_3d_aov_meta(&meta, aul2box_bus::kAovChannelDepth);
    Aul2AudioLiveBus audio{};
    aul2box_bus::get_audio_live_bus(&audio);

    auto depth = aul2box_bus::acquire_best_depth_srv(dev, /*prefer_3d=*/true);
    auto stbn  = aul2box_bus::acquire_stbn_srv(dev);
    ID3D11ShaderResourceView* srvs[2] = { depth.get(), stbn.get() };
    ctx->CSSetShaderResources(1, 2, srvs);
    // ... Compute Shader 実行 ...
    guard.unbind_compute_io();
    aul2box_bus::report_gpu_metrics("MyPlugin.Render", 45.0, g_gpu_timer.last_ms(), 0.0, 1, 0);
}
```

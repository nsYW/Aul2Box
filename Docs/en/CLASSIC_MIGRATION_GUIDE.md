# Classic AviUtl1 Effect → Aul2Box (AviUtl2) Quick-Find Migration Guide

> **English** | [简体中文](../zh-CN/CLASSIC_MIGRATION_GUIDE.md) | [日本語](../ja/CLASSIC_MIGRATION_GUIDE.md) | [한국어](../ko/CLASSIC_MIGRATION_GUIDE.md) | [Repository Home](../../README.md) | [User Manual](USER_MANUAL.md) | [API Reference](API_REFERENCE.md) | [Script Authoring Guide](SCRIPT_AUTHORING_GUIDE.md) | [GitHub](https://github.com/nsYW/Aul2Box)
>
> Built for creators transitioning from **AviUtl 1.10 / ExEdit 0.92** to **AviUtl ExEdit2 (AviUtl2)**, this quick-find index maps all **1,277 audited classic AviUtl1 script workflows** (across `[ティム]` Tim, `[さつき]` Satsuki, `[rikky]`, `[rikky粒子]`, `[93]`/`[93_old]`, `[Aodaruma]`, `[白水]` Hakusui, `[テツ]` Tetsu, `[金の髭]`, `[てつ(XIAO)]`, `[微热]`, `[Undofish]`, `[星野]`, and standard `exedit.*`) directly to **Aul2Box v1.0.0**'s **249 selectable Script2 items** (**260** total effect keys across `[Aul2Box_Pack]` 26 files / **187** unified preset-driven `@Sections`, `[ExEdit_Plus]` 5 files / **55** sub-scripts, and **7** native `.aux2` companions — all flagship HDR/GPU/physics engines are consolidated cleanly inside `[Aul2Box_Pack]` under `--select` + `--group@` + `--hide@` dynamic UI).

---

## Architectural Upgrade Summary (AviUtl1 → Aul2Box AviUtl2)

| Classic AviUtl1 Bottleneck | Modern Aul2Box AviUtl2 Architecture |
|---|---|
| 32-bit helper DLLs (`T_Color_Module.dll`, `T_Filter_Module.dll`, `T_RotBlur_Module.dll`, `rikky_module.dll`, OpenCV wrappers) | **100% 64-bit GPU HLSL 5.0 shaders** (**288** embedded across **39** Script2 files = **283** `ps_5_0` + **5** `cs_5_0`, 0 errors/warnings under `fxc.exe /WX /Ges /O3`) + **x64 C++20/AVX2 `aul2box_core.mod2`** (**211** APIs) + **9 `.aux2` native plugins** (**78** Lua exports / **131** precompiled DXBC shaders = **419** total GPU shaders) |
| Fragile unscoped Lua globals (`rikky_module.image`, `getcol`, manual light/curve reset scripts) | **Frame-stamped shared bus `_G._AUL2_BUS`** (`B.bus`: luma `cache:aul2_luma_1..16`, `colors`, `audio`, `particle_pipe`, `lights3d`, `bezier_tracks`, `proj2d`) with zero manual reset |
| Per-frame CPU pixel readbacks (`obj.getpixeldata()` / `putpixeldata()`) stalling 1080p/4K playback | Zero-copy VRAM pipelines (`tempbuffer`, `cache:`, `t0`/`t1` direct shader bindings) running in sub-millisecond GPU passes |
| Shift-JIS (CP932) mojibake, 2 GB 32-bit ceiling, name collisions | Strict UTF-8 (no BOM), x64 linear FP16 HDR, canonical Japanese `@Section` keys (100% `.aup2` cross-locale compatibility) + **20 4-language `.aul2` packs** |

> **How to use**: Press `Ctrl+F` to search any classic Japanese/English AviUtl1 script name, or browse the **13 visual categories** and **Appendix A (by classic author pack)** below. Target columns show canonical `@Section` keys; with `English.*.aul2` enabled, AviUtl2 displays full English labels and tooltips automatically.

---

## Table of Contents

1. [Motion, Split Entries, Repeaters, Dynamic Grids & Strobe](#1-motion-split-entries-repeaters-dynamic-grids--strobe)
2. [Glitch, Random Raster, Pixel Stretch, Sketch & Stylize](#2-glitch-random-raster-pixel-stretch-sketch--stylize)
3. [Color Grading, Tone Curve, Channel Mixer, Auto Equalize, Halftone & Dither](#3-color-grading-tone-curve-channel-mixer-auto-equalize-halftone--dither)
4. [Blur, Auto-Motion-Blur, 3D Camera DOF, Region Blur & Sharpen](#4-blur-auto-motion-blur-3d-camera-dof-region-blur--sharpen)
5. [Lighting, Procedural Optical Flare, 2D GI & Multi-Light 3D Bus](#5-lighting-procedural-optical-flare-2d-gi--multi-light-3d-bus)
6. [Masks, Special Clipping, Polygon Mosaic/Region FX, Brush Mask, 42-Mode Blend & Neumorphism](#6-masks-special-clipping-polygon-mosaicregion-fx-brush-mask-42-mode-blend--neumorphism)
7. [Lens Distortion, Warp, Cloth/Flag, 2D Image Morph & Puppet Pins](#7-lens-distortion-warp-clothflag-2d-image-morph--puppet-pins)
8. [Fracture, Glass Shatter, Jigsaw, Multi-Slicer, Domino & Burn/Melt](#8-fracture-glass-shatter-jigsaw-multi-slicer-domino--burnmelt)
9. [Text Animation (TA), Space Fields, Free Placement, Framing, Merging & Japanese IME Typing](#9-text-animation-ta-space-fields-free-placement-framing-merging--japanese-ime-typing)
10. [Particles (16-Section Stackable Pipeline), 2D Rigid Physics, 3D Pixel-Voxel Cloud & Photomosaic](#10-particles-16-section-stackable-pipeline-2d-rigid-physics-3d-pixel-voxel-cloud--photomosaic)
11. [Bezier Path & Visual Curve Graph, Easing, Delay/LayerBus, Camera & 3D Layouts/Models](#11-bezier-path--visual-curve-graph-easing-delaylayerbus-camera--3d-layoutsmodels)
12. [Procedural Shapes, UI Kits, Clock/Charts/Tournament, Timeline UI, Sprite Font & 3D Audio Spectrum](#12-procedural-shapes-ui-kits-clockchartstournament-timeline-ui-sprite-font--3d-audio-spectrum)
13. [Scene Transitions, Media Slot/Variable-Speed Video, Pillarboxing & Utilities](#13-scene-transitions-media-slotvariable-speed-video-pillarboxing--utilities)
14. [Appendix A: Quick Index by Classic Author / Pack (All 1,277 Audited Entries)](#14-appendix-a-quick-index-by-classic-author--pack-all-1277-audited-entries)
15. [Appendix B: Legacy Scripts Replaced by Built-In AviUtl2 Features or Omitted (27 Entries)](#15-appendix-b-legacy-scripts-replaced-by-built-in-aviutl2-features-or-omitted-27-entries)

---

## 1. Motion, Split Entries, Repeaters, Dynamic Grids & Strobe

Primary home: `Script\[Aul2Box_Pack]\@Aul2Box_Motion.anm2` (14 sections) and `Script\[ExEdit_Plus]\@ExEdit_Plus.anm2` (25 sections).

| Classic AviUtl1 Scripts & Authors | Aul2Box Target & `@Section` | Modes & Modern Upgrades |
|---|---|---|
| `[さつき]` `TVオンオフ`, `伸縮登場`, `ぽよよーんと登場`, `ADC_標準登場`; `[ティム]` `リール回転T` | `@Aul2Box_Motion.anm2 :: @定番登場` | 5 kinetic entrances/exits (TV On-Off / Elastic / Stretch / Split / Stepped) with In/Out/Both modes |
| `[さつき]` `分割登場-スライス`, `分割登場-回転`, `分割登場-四角`, `明滅登場` | `@Aul2Box_Motion.anm2 :: @分割登場` | All 4 split entrances/exits × 5 stagger orders (Forward/Reverse/Center/Edges/Random) |
| `[さつき]` `カード表裏`, `裏面塗りつぶし`, `twitchっぽいもの`; `[ティム]` `twitchっぽいものT`; `[てつ(XIAO)]` `折り畳み` | `@Aul2Box_Motion.anm2 :: @カード折紙` / `@Aul2Box_Stylize.anm2 :: @ランダムフィルタ` | Card Front/Back Flip / Origami Fold / Slide Cut / 3D Page Curl / Iris Shutter (and dedicated `Twitch抽動` preset in `@ランダムフィルタ`) |
| `[rikky]` `@スライドカット` (Normal/Circle/Fan/Diagonal/Slide Stick) | `@Aul2Box_Motion.anm2 :: @スライド切替` | Multi-layer staggered color & image wipe transitions (5 shapes × 5 easing curves) |
| `[rikky]` `立体化(R)` | `@Aul2Box_PixelCloud.anm2 :: @画素3D展開` | `多層立体押出` preset (AVX2-accelerated pixel 3D extrusion via `aul2box_core.extrude_3d`) |
| `[ティム]` `直方体展開`, `ルービックキューブ配置V2`, `バニシングポイント2`, `ツイスター` | `@Aul2Box_Motion.anm2 :: @展開と立方` | Box Unfold / Rubik's Cube / Vanishing-Point Room / Spiral Twister |
| `[Aodaruma]` `@Repeater`; `[さつき]` `円形並べ`, `一方向に並べる`, `ハチの巣`, `画像ループ2`; `[ティム]` `@簡易リピーター`; `[テツ]` `Z軸ループ`, `円形に並んだｵﾌﾞｼﾞｪｸﾄ`; `[金の髭]` `@GH3Dリピート` | `@Aul2Box_Motion.anm2 :: @複製配列` | 7 repeater engines (Linear / Radial / Grid / 3D Helix / Flex Split / Waveform Repeater / 3D Repeat) |
| `[Aodaruma]` `@Partition&Flex` (2D layout / 1D flex / uninterpolated split) | `@Aul2Box_Motion.anm2 :: @動的グリッド` | Recursive 2D BSP Mondrian/Bento grid, 1D Flexbox auto-layout & Image BSP slicer |
| `[テツ]` `巻く`, `巻く（裏面）`, `ブラインド`, `渦` | `@Aul2Box_Motion.anm2 :: @巻物と渦3D` | 3D Archimedean scroll roll (with backside texture), double-wing 3D doors & 3D vortex funnel |
| `[さつき]` `ランダム点滅`, `しきい値フィルタ`, `TAランダム拡大`, `透明度ランダム変化`, `ランダム明滅 1–2`, `ループANM`; `[テツ]` `@フェード+α` | `@Aul2Box_Stylize.anm2 :: @ランダムフィルタ` | Unified 2-threshold + interval engine (`ランダム明滅拡大` & `カスタム閾値` presets) |
| `[さつき]` `円移動`, `ランダム複数回転`, `ランダム軌道`, `ランダム軌道_方向`; `[ティム]` `@TrackingラインEasy`, `@ストロークT`; `[rikky]` `@ライン＊(R)` | `@Aul2Box_Motion.anm2 :: @周回と軌道` | Circular orbit, multi-rotate, CR random path, synced multi-layer shake, 9-slice path deform & 3D trail ribbon map |
| `[rikky]` `スライドパズル2`, `パズル風ランダム`, `乙女ゲーム...ED`; `[Aodaruma]` `@ClipFigures`, `RepeatingClip` | `@Aul2Box_Motion.anm2 :: @パズル組替` | 15-Puzzle + 10 grid rearrange patterns / Flat graphic burst / Multi-layer geometric diamond reveal |
| `[白水]` `通常弾`, `QED「495年の波紋」`, `画像ループ 透明度ランダム`, `それらしき角度に傾ける` | `@Aul2Box_Motion.anm2 :: @弾幕と追向` | Radial wall-bounce bullet barrage / Multi-wave ring barrage / BPM grid flicker / Velocity auto-heading |
| `[ティム]` `@領域枠` (all 6 styles), `@輪郭追跡`; `[rikky]` `アウトライン`; `[93_old]` `輪郭トレス` | `@Aul2Box_Motion.anm2 :: @枠と輪郭` | 4 decorative region frames / GPU SDF outline / `marching_squares` contour tracer |
| `[ティム]` `@ジグザグ塗りT`, `@スプリット`, `注ぎT`, `オーラ放出`, `フィルム焦げ` | `@Aul2Box_Motion.anm2 :: @塗りと焦げ` | Zigzag paint / Split / Pour fill / Aura emit / Film burn |
| `[白水]` `AeroGrass風`, `Text 擦りガラス風`, `斜線シャドー` | `@Aul2Box_Motion.anm2 :: @硝子と斜影` | Background-transparent Aero glass / Self frosted glass / Diagonal hatched drop shadow |
| Standard `exedit.anm` (all 25 presets); `[rikky]` `@グループアニメーションGA`; `[さつき]` `震える_連動`, `明滅` | `@ExEdit_Plus.anm2` (25 sections) | Complete classic ExEdit animation set upgraded natively for AviUtl2 |

---

## 2. Glitch, Random Raster, Pixel Stretch, Sketch & Stylize

Primary home: `Script\[Aul2Box_Pack]\@Aul2Box_Stylize.anm2` (12 sections).

| Classic AviUtl1 Scripts & Authors | Aul2Box Target & `@Section` | Modes & Modern Upgrades |
|---|---|---|
| `[さつき]` `ランダムラスター`, `ランダム色ずれ`, `twitchっぽいもの`, `ランダム点滅`, `TAランダム拡大`, `しきい値フィルタ`; `[ティム]` `ブロックラスターT`; `[白水]` `斜めラスター`; `[Aodaruma]` `簡易Glitch++(派生)` | `@Aul2Box_Stylize.anm2 :: @ランダムフィルタ` | **Unified 2-Threshold + Interval Random Trigger Filter** (6 presets: `ランダムラスター` / `ランダム色ずれ` / `Twitch抽動` / `ランダム帯変形` w/ default `自動鏡` anti-black-edge / `ランダム明滅拡大` / `カスタム閾値`) |
| `[Aodaruma]` `Modulator`; `[白水]` `JPG劣化`, `CrushJPG`; `[ティム]` `サイクルビットシフト` | `@Aul2Box_Stylize.anm2 :: @デジタル崩壊` | PCG glitch / Scanline modulator / Authentic JPEG compression / DCT block corruption |
| `[ティム]` `低解像度T`; `[白水]` `ノイズ` (anm/obj) | `@Aul2Box_Stylize.anm2 :: @VHSテープ` | Physical NTSC YIQ analog VHS degradation & LED/CRT low-res dot matrix |
| `[93_old]` `@Stretch` (`引き延ばし` / `引き延ばし(自動)`) | `@Aul2Box_Stylize.anm2 :: @引き延ばし` | 3-zone center stretch / Manual & Auto directional pixel stretch / Edge-clamp stretch |
| `[93_old]` `Contour` | `@Aul2Box_Stylize.anm2 :: @等高線` | Gradient-normalized antialiased topographic contours / Hypsometric color bands / 3D Z-stacked terraces |
| `[Aodaruma]` `@OriginalToon` (`SaveToon` / `Main`); `[ティム]` `@網点分解T`, `ハーフトーンT`, `ライントーンT`; `[テツ]` `ニュースプリント` | `@Aul2Box_Stylize.anm2 :: @質感トゥーン` | Unified `網点＆漫画トゥーン` (3 modes: `漫画トゥーン` screentone & ink contour / `CMYK印刷網点` 4-plate, RGB, 3-spot & newsprint / `単色ハーフトーン`) |
| `[ティム]` `グラフィックペンT`, `ノート用紙T`, `チョーク・木炭T`, `ブラスターT`, `ラフ画線T` | `@Aul2Box_Stylize.anm2 :: @ペン版画調` | GPU 5-style engraving & sketch suite (Graphic Pen / Note Paper / Chalk-Charcoal / Plaster / 8-dir Rough Line) |
| `[てつ(XIAO)]` `Canny`, `PencilSketch`, `Stylization`, `エッジ保存フィルタ`, `鮮明化`; `[ティム]` `ライン抽出T`, `ラフエッジ`, `色付きエッジ抽出` | `@Aul2Box_Stylize.anm2 :: @線画スケッチ` | 12 GPU line-art & sketch styles (DoG / Scharr / Canny / Rough Line & Edge / B&W & Color Pencil / Manga / Detail Boost / RF & NC / Dry Brush) |
| `[rikky]` `@カケアミ`; `[ティム]` `点描T` | `@Aul2Box_Stylize.anm2 :: @油絵筆致` | Anisotropic Kuwahara oil paint / Analytic cross-hatching / 3D GGX Voronoi pointillism |
| `[Aodaruma]` / `[星野]` `PixelSorter_s`; `[ティム]` `蜂の巣モザイク`; `[白水]` `Voronoi`; `[てつ(XIAO)]` `ボロノイモザイク` | `@Aul2Box_Stylize.anm2 :: @ピクセル整列` | Fast 4-direction Oklab pixel sorting / Fractal crystal / Tile net / Voronoi / Honeycomb bevel |
| `[てつ(XIAO)]` `ドロネーモザイク`, `リサンプル`; `[白水]` `PerlinMosaic`; `[rikky]` `モザイク(R)`, `@色ずれ(R)`, `ランダム単色化` | `@Aul2Box_Stylize.anm2 :: @低ポリ幾何` | Delaunay low-poly triangulation / Staggered tile mosaic / Multi-axis detailed color shift / Multi-pass resample mosaic |
| `[ティム]` `エンボスT`, `エンボスタイル`, `ガラスT`, `モザイクタイルT`; `[白水]` `エンボス` | `@Aul2Box_Stylize.anm2 :: @クラフト加工` | Emboss / Watercolor bleed / Layered paper cutout / Frosted glass / Cel shading |

---

## 3. Color Grading, Tone Curve, Channel Mixer, Auto Equalize, Halftone & Dither

Primary home: `Script\[Aul2Box_Pack]\@Aul2Box_Color.anm2` (10 sections); cinema ACES 2.0 & scopes via `ColorIO.aux2` (and print halftone in `@Aul2Box_Stylize :: @質感トゥーン`).

| Classic AviUtl1 Scripts & Authors | Aul2Box Target & `@Section` | Modes & Modern Upgrades |
|---|---|---|
| `[ティム]` `簡易トーンカーブ` (anm/obj), `画像トーンカーブ`, `拡張コントラスト`, `ガンマ補正`, `メタル化`, `ネオン` | `@Aul2Box_Color.anm2 :: @階調カーブ` | 5-point monotone spline curve / Image-driven curve / Extended contrast / Numeric gamma / Metallic invert / Parabolic neon |
| `[ティム]` `チャンネルミキサー(SetR/G/B)`, `白黒`, `特定色域変換T`, `チャンネルシフト`, `しきい値`, `基準色変更` | `@Aul2Box_Color.anm2 :: @色域ミキサ` | 3×4 RGB matrix / 6-axis B&W / Selective hue remap / 13-source channel swap / Band threshold / Reference color shift |
| `[ティム]` `イコライズ`, `シャドウ・ハイライト`, `バイアス消去`, `粒状化` | `@Aul2Box_Color.anm2 :: @自動補正` | FFI 256-bin CDF histogram equalization / Spatial-mask shadow-highlight recovery / Bias illumination flattening / 3-mode film grain |
| `[ティム]` `@カメレオン効果` (`背景` / `適応`) | `@Aul2Box_Color.anm2 :: @環境馴染み` | Automatic background-frame Oklab color assimilation, shared slot sync & automatic backlight light-wrap |
| `[ティム]` `@多色グラデーション`, `テトラトーン`, `トライトーン`, `簡易コロラマ`, `虹色グラデーション`, `４色グラデーション`; `[Aodaruma]` `@MG_GradationMap_remake`; `[rikky]` `グラデーション(R)`; `[白水]` `@グラデーションエディタ`, `部分グラデーション`; `[さつき]` `段階グラデーション`; `[93_old]` `4色グラデーション(円)`; `[てつ(XIAO)]` `カラーマップ` | `@Aul2Box_Color.anm2 :: @グラデ地図` | 9 modes (Luma Map / Linear / Radial / Conical / 4-Corner / Rainbow / Tritone / Tetratone / Colorama Cycle) in Oklab / Oklch / Linear |
| `[ティム]` `ブリーチバイパス`, `パステル調`, `金属質`, `黄金質`, `単色化(T/T2)`, `色抜き`; `[さつき]` `塗りつぶし`, `RGB色調補正`, `色ずれ分解`; `[白水]` `DecompRGB`; Cinema HDR Post | `@Aul2Box_Color.anm2 :: @シネマ調色` | Unified 5-preset engine: `シネマAgX調色` / `GfxCore映画ポスト` (HDR Bloom + 7-Band Dispersion + LUT) / `定番RGB・色調` (16 classic presets + 3×4 matrix + Color Bus) / `単色・デュオトーン` / `油彩クワハラ・粒子` |
| `[ティム]` `２値化`, `２値化RGB`; `[rikky]` `dithering`; `[白水]` `@二値化`; `[さつき]` `2値化ノイズ`; `[てつ(XIAO)]` `二値化` | `@Aul2Box_Color.anm2 :: @ディザ二値` | 11 algorithms (IGN / R2 / Bayer / 4-kernel error diffusion / Otsu / Kittler / Mean / Ratio / STBN / Noise) + per-channel RGB/RGBA & wipe progress |
| `[ティム]` `@網点分解T`, `ハーフトーンT`, `ライントーンT`; `[テツ]` `ニュースプリント` | `@Aul2Box_Stylize.anm2 :: @質感トゥーン` | Unified `CMYK印刷網点` (CMYK 4-plate / RGB / 3-Spot / Newsprint) & `単色ハーフトーン` modes with alpha transparency |
| `[ティム]` `簡易減色`, `減色パレット`, `メディアンカット減色`, `ポスタリゼーション`, `最大/最小`; `[てつ(XIAO)]` `膨張収縮`, `モルフォロジー`, `減色クラスタリング`, `適応的二値化` | `@Aul2Box_Color.anm2 :: @減色と形態` | GPU/Wu/K-Means++ quantization + 7 morphological ops + adaptive threshold |
| Cinema HDR grading, `.cube` 3D LUTs & physical film halation | `@Aul2Box_Color.anm2 :: @シネマ調色` / `@3DLUT` / `@ハレーション` | Pair with `ColorIO.aux2` for ACES 2.0, 10 Log IDTs, 4-way GPU scopes & native `.exr` I/O |

---

## 4. Blur, Auto-Motion-Blur, 3D Camera DOF, Region Blur & Sharpen

Primary home: `Script\[Aul2Box_Pack]\@Aul2Box_Blur.anm2` (8 sections); hardware fast blur/glow & optical-flow RSMB via `PerfOpt.aux2` & `CompKit.aux2`.

| Classic AviUtl1 Scripts & Authors | Aul2Box Target & `@Section` | Modes & Modern Upgrades |
|---|---|---|
| `[さつき]` `自動方向ブラー`; `[93_old]` `オートブラー+` | `@Aul2Box_Blur.anm2 :: @動感ブラー` | `自動速度追従` preset: trajectory velocity vector auto motion blur (XY translation, Z zoom, RZ rotation + velocity-linked CA); use `CompKit RSMB` for live-action optical flow |
| `[93]` `@OBJ Reader` (Depth Blur), `@TA-DepthEffector`; `[93_old]` `偽被写界深度2/2c`, `カメラ自動透過B`; `[さつき]` `カメラ深度ぼけPlus` | `@Aul2Box_Blur.anm2 :: @レンズボケ` | `カメラ深度ボケ` & `深度マップボケ` presets: true 3D camera focal-plane / sphere DOF blur, distance auto-fade & near/far fog tinting (use `CompKit Z-Defocus` for hardware 3D depth maps) |
| `[白水]` `領域内ぼかし`, `領域内モザイク`, `頂点指定モザイク` | `@Aul2Box_Blur.anm2 :: @領域内処理` | Alpha-contour-locked in-region blur/mosaic + 4-corner anchor perspective mosaic / local blur |
| `[ティム]` `@T_RotBlur_Module` (all 6 spin/radial/hard smear modes); `[テツ]` `回転ブラー` | `@Aul2Box_Blur.anm2 :: @動感ブラー` | Unified 5-preset GPU motion blur (`方向ブラー` / `放射ブラー` / `回転ブラー` incl. Swirl & Hard Smear / `自動速度追従` / `片側ブラー`) |
| `[ティム]` `@T_RandomBlur_Module` (3 scatter modes); `[てつ(XIAO)]` `メディアン`, `バイラテラル`, `Meanshift`; `[白水]` `拡散`, `拡散_hkmod` | `@Aul2Box_Blur.anm2 :: @エッジ保持` | Bilateral / Guided / Median / 4 random scatter modes / Kuwahara oil / Edge-aware sharpen |
| `[rikky]` `少々ぼかし`; `[てつ(XIAO)]` `ガウシアンブラー`, `フィギュアブラー` | `@Aul2Box_Blur.anm2 :: @レンズボケ` | `薄レンズボケ` (Circular & 5–9 blade polygonal bokeh / Linear Gaussian) & `チルトシフト` presets |
| `[93_old]` `発光(軽量)`; `[てつ(XIAO)]` `ディフュージョン` | `@Aul2Box_Blur.anm2 :: @抗閃光発光` | Jimenez 13-Tap anti-flicker bloom & Dual-Kawase Karis HDR glow (also `PerfOpt Fast Glow`) |
| `[ティム]` `スターバースト` | `@Aul2Box_Blur.anm2 :: @光条星芒` | Multi-ray diffraction star glint with spectral dispersion |
| `[ティム]` `シャープT`; `[白水]` `@Kernel` (6 filters); `[てつ(XIAO)]` `ボックスブラー`, `ソーベル`, `ラプラシアン` | `@Aul2Box_Blur.anm2 :: @CAS鮮鋭化` / `@畳み込み核` | AMD FidelityFX CAS sharpening + 8 preset 3×3 / 5×5 convolution kernels |

---

## 5. Lighting, Procedural Optical Flare, 2D GI & Multi-Light 3D Bus

Primary home: `Script\[Aul2Box_Pack]\@Aul2Box_Light.anm2` (6 sections).

| Classic AviUtl1 Scripts & Authors | Aul2Box Target & `@Section` | Modes & Modern Upgrades |
|---|---|---|
| `[ティム]` `@カスタムフレア` (all 17 flare sections) & `Lensflare.obj`; `[ティム]` `ミラーT`, `ぼかしミラー`; 2.5D PBR Relighting | `@Aul2Box_Light.anm2 :: @光学フレア` | Unified 5-preset optical & relighting engine: `光学レンズフレア` (multi-element/solo) / `アナモフィック光条` / `2.5D法線PBR再照明` (JFA bevel, iridescence & SSR) / `グロー再照明` / `プリズム光環` (also `CompKit Optical Flares`) |
| `[93]` `@GEN-VERTEX :: @Light`, `@GetColor-V2R :: @GCv2[Light]`; `[93_old]` `Lightオブジェクト化`, `SpotLight(3D)`; `[Aodaruma]` `@3Dobject :: @光源設置/@光源初期化`; `[テツ]` `スポットライト` | `@Aul2Box_Light.anm2 :: @3D光源` | Frame-stamped shared bus `_G._AUL2_BUS.lights3d` publishing multi-light Point / Directional / Volumetric Spotlight Cones (zero manual reset) |
| `[93]` `@GetColor-V2R :: @マテリアル[Lighting]`; `[93_old]` `反射適用`; `[Aodaruma]` `RikkyReflection`, `@3Dobject :: @反射設定/@屈折設定` | `@Aul2Box_Light.anm2 :: @3D材質光` | Consumes shared 3D light bus for Blinn-Phong / GGX specular lighting, 3D glass refraction, shadow tint & normal inspection |
| `[ティム]` `@ライトバースト` (basic & extended) | `@Aul2Box_Light.anm2 :: @体積光線` | Volumetric god rays + animated water caustics |
| Real-time 2D GI, GTAO & SDF plasma arcs | `@Aul2Box_Light.anm2 :: @2D間接光` / `@プラズマ弧` | Full GfxCore GPU 2D Radiance Cascades GI + JFA SDF occlusion + 2.5D GTAO + SDF contour plasma arcs |

---

## 6. Masks, Special Clipping, Polygon Mosaic/Region FX, Brush Mask, 42-Mode Blend & Neumorphism

Primary home: `Script\[Aul2Box_Pack]\@Aul2Box_Mask.anm2` (11 sections).

| Classic AviUtl1 Scripts & Authors | Aul2Box Target & `@Section` | Modes & Modern Upgrades |
|---|---|---|
| `[rikky]` `@中二病エンディング風ver2 :: @イメージ保存`; `[ティム]` `輝度ワイプ`, `透明度指定` | `@Aul2Box_Mask.anm2 :: @輝度マップ保存` | Zero-copy VRAM storage (`cache:aul2_luma_1..16`) for Luma/Alpha/R/G/B feeding downstream `t1` shaders directly |
| 8-shape halftone alpha cutout; `[rikky]` `多角形モザイクマスク`, `格子マスク`, `モザイクマスク(R)`, `部分簡易フィルタ`, `簡易変形フィルタ`; `[ティム]` `@任意多角形カット` (A / B) | `@Aul2Box_Mask.anm2 :: @ハーフトーン抜` | Unified 3-preset mask engine: `ハーフトーン抜` (8-shape `fwidth` halftone w/ zero-copy saved luma `t1`) / `多角モザイク抜` (5-shape mosaic mask w/ luma map driver) / `多角部分効果` (3–16 vertex polygon partial Mosaic/Blur/Tint/Glow/Outline/Cut-Out/3D Extrude) |
| `[さつき]` `片側ぼかし`, `ギザ円クリッピング`, `三角クリッピング`, `斜め三角クリッピング`, `切れ込み`, `もっと!?斜めクリッピング`, `斜めクリッピングEX`, `簡易変形マスク`; `[白水]` `反転斜めクリッピング`, `境界ノイズぼかし` | `@Aul2Box_Mask.anm2 :: @特殊クリップ` | All 8 specialized clipping shapes in one GPU antialiased section |
| `[テツ]` `お絵かきマスクver3` | `@Aul2Box_Mask.anm2 :: @筆跡マスク` | Up to 16-point spline brush-stroke mask (progressive draw, variable width, reveal / erase / paint trail) |
| `[白水]` `BackDifference`, `フレームバッファ上書き` | `@Aul2Box_Mask.anm2 :: @背景差分抜` | GPU background-difference keyer (auto 1st-frame / shared slot / lower layer, RGB/Oklab/Chroma/Luma metrics + despill) |
| `[白水]` `滑らか縁取り` | `@Aul2Box_Mask.anm2 :: @滑らか縁取` | Analytic SDF smooth metaball multi-layer outline, 2-color gradient border & inner/outer glow |
| `[rikky]` `rikky_Blend`, `画像合成プラス`; `[白水]` `hkBlend`, `mutualalpha`, `RGBストレート`; `[ティム]` `フリンジ修正`, `色抽出T`, `透明塗り` | `@Aul2Box_Mask.anm2 :: @高度合成` | 42 HDR blend modes (sRGB/Linear/Oklab) + direct overlay + 5 alpha clips & despill cleanup |
| `[Aodaruma]` `FlatShadow`, `light&shadow`, `@抜き出し縁取り`; `[rikky]` `@内側シャドウ`, `透明縁取り`; `[さつき]` `内側シャドー`, `縁取りPlus`; `[ティム]` `縁取りT`; `[白水]` `擬似3D` | `@Aul2Box_Mask.anm2 :: @影とリム光` | Long shadow / Area-light cone shadow / True inner shadow / 2D rim light / JFA SDF outline / **Neumorphism (Raised/Inset)** / Cross-layer knockout outline / Scale border |
| `[さつき]` `マスクPlus`, `モザイクマスク`, `格子状マスク`, `斜めブラインド`; `[ティム]` `斜めブラインド(改)`, `グリッドワイプ`; `[テツ]` `ノイズマスク`; `[rikky]` `丸み`; `[93_old]` `クリッピングS`, `レイヤー指定マスク` | `@Aul2Box_Mask.anm2 :: @図形マスク` | 8 analytic shape masks (Rounded Rect / Grid / Mosaic / Diagonal Bands / Star / Wave / Noise / Saved Luma Slot) |
| `[Aodaruma]` `@WipeClipping`, `対角線クリッピング`; `[星野]` `RadialWipe_s`, `RadialBlind_s`; `[さつき]` `ADC_扇状` | `@Aul2Box_Mask.anm2 :: @解析ワイプ` | Clock / Radial Blinds / Fan / Diagonal / Luma wipes |
| Multi-band seamless compositing / Poisson cloning | `@Aul2Box_Mask.anm2 :: @多帯域融合` | Burt-Adelson Laplacian pyramid blend & DCT-II Screened Poisson seamless cloning |

---

## 7. Lens Distortion, Warp, Cloth/Flag, 2D Image Morph & Puppet Pins

Primary home: `Script\[Aul2Box_Pack]\@Aul2Box_Lens.anm2` (11 sections).

| Classic AviUtl1 Scripts & Authors | Aul2Box Target & `@Section` | Modes & Modern Upgrades |
|---|---|---|
| `[rikky]` `@パペットツール(R)` (all 5 sections); `[ティム]` `@簡易ワープ`, `簡易ワープV2` | `@Aul2Box_Lens.anm2 :: @パペット` | 1-script 2–12 interactive pins with stiffness weights, depth sorting & Rigid/Similarity/Elastic MLS (Native AVX2 + GPU) |
| `[ティム]` `@モーフィング` (3 sections); `[rikky]` `@簡易変形(R)` (5 sections), `胸揺らし`; `[93_old]` `簡易変形(oct)` | `@Aul2Box_Lens.anm2 :: @画像モーフ` | Bidirectional MLS 2D image morph / Polygon-mesh 3D warp / GPU elastic jiggle inside polygon boundary |
| `[93]` `旗`; `[ティム]` `はためき`, `風揺れT`, `ゆらめき` | `@Aul2Box_Lens.anm2 :: @風揺れ布` | Pendulum wind sway + horizontal repeat / 4-edge pinned 3D Simplex-fBm flag wave (normal shaded) / GPU lattice shimmer |
| `[さつき]` `各辺を伸縮させる`, `引き伸ばし`, `回転万華鏡`, `蝶`; `[rikky]` `@全方位ミラー` (1/2) | `@Aul2Box_Lens.anm2 :: @伸縮と変形` | Edge stretch / GPU rotating kaleidoscope / 3D flapping butterfly / Audio-reactive polygon warp / GPU 360° azimuthal mirror |
| `[rikky]` `@中二病エンディング風ver2` (`単体用` / `中二病戀風ライト`) | `@Aul2Box_Lens.anm2 :: @輝度伸縮光` | GPU luma-driven radial stretch extrusion + volumetric wall-of-light projection (Luma Map linked) |
| `[93]` `DisplacementMap-B`; `[93_old]` `@ディスプレイスメントマップB`, `震えるB`; `[Aodaruma]` `@UVmapping_tester`; `[rikky]` `newガラス球`, `ロール巻取`; `[ティム]` `つまむ`, `ぷよぷよT`, `渦`; `[さつき]` `振動Plus`, `歪曲-カメラ`; Turbulence/POM/Page Curl | `@Aul2Box_Lens.anm2 :: @光学波紋` | 11 optical & turbulence warps incl. `乱流ワープ` (Bridson SDF Curl / OpenSimplex2S / Gabor / Phasor / Liquify / POM / Page Curl), 3-source UV displace, glass sphere, cat's-eye bokeh & inertial shake |
| 2D Fluid Ink Smoke & Gray-Scott Reaction-Diffusion | `@Aul2Box_Lens.anm2 :: @流体反応` | 2D MacCormack Navier-Stokes fluid & Gray-Scott reaction-diffusion (Auto GPU→CPU→HLSL) |
| `[rikky]` `レンズディストーション`; `[ティム]` `極座標変換T`, `色収差`; `[テツ]` `魚眼レンズ`; `[星野]` `OpticsCompensation_s` | `@Aul2Box_Lens.anm2 :: @レンズ歪み` | Brown-Conrady / Fisheye / Optics Compensation / Polar + 5 samplers (incl. EWA) + 7-band CA |
| `[白水]` `角度補正`; `[Aodaruma]` `平行四辺形` | `@Aul2Box_Lens.anm2 :: @四点透視` | DLT 4-point perspective homography with EWA antialiasing |
| `[てつ(XIAO)]` `メビウス変換`, `ドロステ効果` | `@Aul2Box_Lens.anm2 :: @等角変形` | Analytic `SampleGrad` Mobius / Droste spiral / Poincare hyperbolic disk |
| `[ティム]` `モーションタイルＴ`; `[さつき]` `画像ループ3` | `@Aul2Box_Lens.anm2 :: @タイル配置` | AE Motion Tile & 4-way seamless mirror |

---

## 8. Fracture, Glass Shatter, Jigsaw, Multi-Slicer, Domino & Burn/Melt

Primary home: `Script\[Aul2Box_Pack]\@Aul2Box_Fracture.anm2` (5 sections) and `@Aul2Box_Physics2D.anm2 :: @2D剛体` (XPBD Voronoi Shatter / Cloth Flag / Squishy Softbody modes).

| Classic AviUtl1 Scripts & Authors | Aul2Box Target & `@Section` | Modes & Modern Upgrades |
|---|---|---|
| `[ティム]` `@砕けたガラス` (3 modes), `ひび割れガラスT`, `砕け散るT`, `砕け散る球`; `[さつき]` `砕け散る2`, `砕け散る3` | `@Aul2Box_Fracture.anm2 :: @ガラス破砕` | Voronoi radial physics shatter + cracked glass refraction |
| `[rikky]` `砕け散る(一刀両断アレンジ)`; `[93]` `CircleSlicer`, `MultiSlicer_P`; `[93_old]` `@MultiSlicer`; `[Aodaruma]` `MaskingSlider` | `@Aul2Box_Fracture.anm2 :: @斬撃カット` | Katana slash / Parallel / Radial / Random-Angle / Concentric Ring (Circle/Square/Hex/Star) / Multi-axis random grid + 3D thickness & rim light |
| `[ティム]` `砕け散るパズル` | `@Aul2Box_Fracture.anm2 :: @ジグソー` | 4-span C1 cubic-Bezier jigsaw tabs, GPU beveled grooves, 3D cardboard edge & directional staggered reassembly |
| `[rikky]` `domino`, `崩れ落ちる` | `@Aul2Box_Fracture.anm2 :: @ドミノ倒壊` | H/V domino chains, bottom/top/center/diagonal-stop tile collapse + 6-face 3D block extrusion |
| `[ティム]` `燃焼T`; `[白水]` `Melt`; `[rikky]` `パーツ分割` | `@Aul2Box_Fracture.anm2 :: @燃焼と溶解` | Blackbody HDR burn / Viscous fluid melt drip / 4- or 8-connected component (CCL) auto-split |

---

## 9. Text Animation (TA), Space Fields, Free Placement, Framing, Merging & Japanese IME Typing

Primary home: `Script\[Aul2Box_Pack]\@Aul2Box_Text.anm2` (7 sections) and `@Aul2Box_Text3D.obj2` (4 sections); native variable fonts & MTSDF via `TextVec.aux2`.

| Classic AviUtl1 Scripts & Authors | Aul2Box Target & `@Section` | Modes & Modern Upgrades |
|---|---|---|
| `[さつき]` `TA標準登場/2`, `TA標準移動`, `TAぼかし登場 1–3`, `TA拡大縮小で登場 1–2`, `TA字間移動`, `TA回転停止`, `TAタイピングA`, `TA分裂して登場`, `TA陰陽玉登場`, `TAランダム文字で登場`, `TAぽよよーんと登場`, `TA起き上がって登場`, `TA数珠つなぎ`, `TA移動軌跡`, `TA指定順で登場`, `TA標準登場(行)`, `TA横スクロール(行)`, `TA登場(pos2)`, `TA個別用の拡大回転`, `TA位置調整`, `TAテキスト配置`, `TA操作SP`; `[93]` `TA-Normal`, `TA-Anchour`; `[93_old]` `TA-Easeing`, `DelayTrack`, `ランダムアンカー`, `個別座標再配置 1–2`; `[Aodaruma]` `VariableTrack`, `kerning`; `[金の髭]` `TA座標/回転/ズーム/透明度ずらし`; `[ティム]` `な～さりい☆らいむ風TA` | `@Aul2Box_Text.anm2 :: @TA定番演出` | **Unified 3-Category Text Animator**: `定番登場` (27 classic presets + spring + typewriter) / `拡張演出` (10 extended TA modes) / `自由配置・円形` (6 free placement & per-char anchor/offset/track modes) |
| `[93]` `TA-Field`, `TA-Effector`, `TA-Noise`, `TA-Gradation`; `[93_old]` `SphericalField`, `Effector(Line)`, `個別シャドーB`, `単色化B/C`, `個別カラー`, `個別カラー(背景色同化)`; `[Aodaruma]` `@CycleAffect` | `@Aul2Box_Text.anm2 :: @TA空間場` | **Unified 3-Category Field & Coloring**: `3D空間場` (5 3D field effectors) / `文字別着色・グラデ` (4 Oklab gradient, palette & assimilation modes) / `空間＋着色複合` (1-pass combined) |
| `[rikky]` `脅迫文っぽいテキスト`, `枠付きテキスト*`, `TAつるし紐`, `テキスト2色グラデーション`; `[テツ]` `@ﾃｷｽﾄに枠`; `[白水]` `Text グラデーション`, `グラデーションテキスト` | `@Aul2Box_Text.anm2 :: @切抜枠文字` | Ransom-note cutout (with halftone fills) / 5 shape frames / Hanging string / Folded ribbon frame / Ribbon loop |
| `[rikky]` `テキスト一枚化*`, `テキスト行化*`, `個別中点移動*`, `立方体テキスト*`, `立体音声テキスト` | `@Aul2Box_Text.anm2 :: @文字統合` | Merge individual chars to single canvas / Midpoint sync / Text cube / Audio voxel text |
| `[rikky]` `カラオケ字幕`, `映画エンドロール`, `自動改行`, `@説明下線`; `[さつき]` `TA円形`, `TA字間XY`, `TAテキスト枠`; `[93]` `TA-Arrange`; `[白水]` `Text 字間調整`, `Text 背景`; `[金の髭]` `TA個別螺旋` | `@Aul2Box_Text.anm2 :: @文字組版` | 9 layouts (Karaoke / Vertical Roll / Auto BG Box / Highlighter / Wave / Circle / 3D Helix / Fan / Tracking Align) |
| `[白水]` `Mojibake`; cipher decode & beat-reactive bounce | `@Aul2Box_Text.anm2 :: @文字グリッチ` / `@文字ビート` | 5-charset cipher decode/mojibake/IME glitch + CQT pitch beat-sync bounce |
| `[rikky]` `@タイピング` (PC IME / Mobile / Cursor), `@文字コードずらし`, `@文字スワップ`, `@ランダムフォント`, `夜露死苦` | `@Aul2Box_Text3D.obj2 :: @打鍵変換` | Japanese IME PC typing / Mobile multi-tap / Unicode shift / Char swap / Random font |
| `[白水]` `Text3D`; beveled neon & path typography | `@Aul2Box_Text3D.obj2 :: @立体文字` / `@ネオン面取字` / `@パス文字` | 3D PBR extrusion + 3ch MSDF + analytic $C^2$ SDF bevel + path text |

---

## 10. Particles (16-Section Stackable Pipeline), 2D Rigid Physics, 3D Pixel-Voxel Cloud & Photomosaic

Primary home: `@Aul2Box_Particle.anm2` (16 sections), `@Aul2Box_Physics2D.anm2` + `@Aul2Box_PhysicsWorld.obj2`, `@Aul2Box_PixelCloud.anm2` (5 sections), `@Aul2Box_Sim.obj2` (4 sections); 1M GPU compute particles via `ParticleFX.aux2`.

| Classic AviUtl1 Scripts & Authors | Aul2Box Target & `@Section` | Modes & Modern Upgrades |
|---|---|---|
| `[rikky粒子]` `@particle_ri_ver3 :: @パーティクル本体`, `@個別微調整`, `@挙動4`; `[さつき]` `パーティクル再現`, `キラキラ`, `パーティクル表裏(A)`; `[テツ]` `テツ特製パーティクル` | `@Aul2Box_Particle.anm2 :: @粒子本体` | 6 emitter shapes; direct render or check `待機合成` to start the 16-section stackable pipeline |
| `[rikky粒子]` `方向と格子`, `出力` | `@Aul2Box_Particle.anm2 :: @発生パス` | Grid / Sphere / Ring / Line / Helix / Heart emission paths |
| `[rikky粒子]` `前後表裏その他切替`, `拡大率と透過率`; `[さつき]` `パーティクル表裏(B)`, `ランダム配置表裏` | `@Aul2Box_Particle.anm2 :: @寿命と表裏` | 4 life-scale curves, fade & front/back flip |
| `[rikky粒子]` `回転`, `風`, `空間場`, `集結点`, `跳ね返り 1–2`, `フィルター`, `音`, `軌跡`, `メッシュ`; `[ティム]` `変色パーティクル` | `@Aul2Box_Particle.anm2 :: @回転と向` / `@風と乱流` / `@集結と引力` / `@衝突バウンド` / `@変色と音` / `@軌跡と線` | Full modular modifier stack: 3D curl turbulence, multi-target funnel attraction, inner/outer sphere bounce, Color Bus & audio tint, ribbon trails & plexus |
| `[rikky粒子]` `挙動`, `挙動2`, `挙動3` | `@Aul2Box_Particle.anm2 :: @粒子分裂` | Mid-air split / Collision split / Circular & spherical orbit / Wobble leap / Brake stop |
| `[rikky粒子]` `パス`, `テキスト`, `画像`, `動画`, `立体物`, `ガラス化(二次元)` | `@Aul2Box_Particle.anm2 :: @粒子素材` | Multi-source sprite feeder (Text Split / Folder Sequence / Grid Slice / Polyhedra / Glass Water Drops) |
| `[rikky粒子]` `ファンネル` | `@Aul2Box_Particle.anm2 :: @粒子衛星` | 2D/3D satellite funnels, concentric planetary rings & helical orbit |
| `[rikky粒子]` `時間`, `時間2` | `@Aul2Box_Particle.anm2 :: @粒子時間場` | LFO time warp, accel/decel curve, freeze window & reverse pulse |
| `[rikky粒子]` `@標準_particle_anime` (17 sub-anims), `ﾕｰｻﾞｰｶｽﾀﾑｵﾌﾞｼﾞｪｸﾄ`, `他作ｱﾆﾒｰｼｮﾝ効果` | `@Aul2Box_Particle.anm2 :: @粒子出力` | Pipeline final renderer (sub-animations, depth sort & 4 blend modes) |
| `[テツ]` `@粒子化`, `@粒子化TA用`; `[rikky粒子]` `格子マスク_particle_anime` | `@Aul2Box_Particle.anm2 :: @粒子化崩解` / `@格子粒子` | Pixel shatter (TA-ready) / Voronoi glass / 2D MLS-MPM 4-material disintegration + grid particle dissolve |
| `[微热]` `@AviPhysics2D_v1` (7 anm + 1 obj); XPBD Shatter/Cloth/Softbody | `@Aul2Box_Physics2D.anm2 :: @2D剛体` + `@Aul2Box_PhysicsWorld.obj2 :: @2D物理場` | Deterministic 2D rigid-body physics world + XPBD Voronoi Shatter / Cloth Flag / Squishy Softbody modes |
| `[93]` `@GEN-VERTEX` (Geometry/Model/Effect/Render), `@GetColor-V2R` (Position/Scale/Twist/Delay/Noise/ColorShift/Field); `[93_old]` `Reflection_poly`, `Sphere(DrawPixel)`, `DisplacementPoly`; `[rikky]` `立体化(R)`; `[さつき]` `ドット絵立体化`, `ハーフトーン風`, `透過判定図形並べ`; `[テツ]` `ドット化`, `立方体ドット化` | `@Aul2Box_PixelCloud.anm2 :: @画素3D展開` / `@3D点群` | Unified 4-preset 3D voxel & extrude engine: `ボクセル展開` (6-Face Lit Voxels, HSLAUVWR, 6 shapes, Plexus) / `3D破片散乱` / `レトロ2.5D立体` / `多層立体押出` (`extrude_3d`) |
| `[93]` `@MorphDots` (4 sections); `[ティム]` `モーフィング(輪郭)` | `@Aul2Box_PixelCloud.anm2 :: @点群変形` | Sinkhorn Optimal Transport & 3D Hilbert curve point-cloud morphing |
| `[93_old]` `背景色スポイト`; `[白水]` `画像登録`, `ランダム色設定` | `@Aul2Box_PixelCloud.anm2 :: @色取得` | 1–8 anchor screen color picker + Oklab K-Means++ cross-layer Color Bus |
| `[白水]` `MosaicArt` | `@Aul2Box_PixelCloud.anm2 :: @モザイク画` | Procedural tiles / Local photo-folder mosaic matching / Multi-scale Perlin mosaic |
| `[さつき]` `カラフルパーティクル`, `集中線plus`; `[ティム]` `集中線T`, `泡`; `[テツ]` `雨3D`, `@格子線`; `[白水]` `Fire` | `@Aul2Box_Sim.obj2 :: @10万粒子` / `@連結と群衆` / `@流体と波紋` / `@連続体MPM` | 100K AVX2 SoA particles (+ Vortex/Boids/SPH, JFA SDF collision & RMF ribbons), Plexus/Boids/Platonic lattice, fluid/ripples/bubbles/snow/rain/speed lines, MLS-MPM & XPBD |

---

## 11. Bezier Path & Visual Curve Graph, Easing, Delay/LayerBus, Camera & 3D Layouts/Models

Primary home: `@Aul2Box_Ease.tra2` (4), `@Aul2Box_Spline.obj2` (4), `@Aul2Box_LayerBus.anm2` (10), `@Aul2Box_Layout3D.anm2` (7), `@Aul2Box_Camera.cam2` (4), `@Aul2Box_Model3D.obj2` (3).

| Classic AviUtl1 Scripts & Authors | Aul2Box Target & `@Section` | Modes & Modern Upgrades |
|---|---|---|
| `[93]` `マルチベジェ軌道` (obj + tra); `[93_old]` `ベジエ軌道Ｔ+`; `[ティム]` `ベジエ軌道Ｔ` (obj + tra); `[Undofish]` `uf_easing.obj`; `[さつき]` `加減速エディタ`; `[rikky]` `イージング追加` | `@Aul2Box_Spline.obj2 :: @ベジェ軌道` + `@Aul2Box_Ease.tra2 :: @ベジェ速度` | Live on-canvas multi-Bezier curve editor publishing directly to shared curve slots consumed by `@ベジェ速度` ($10^{-15}$ Newton-Raphson) |
| `[Undofish]` `@uf_easing` (tra/anm); `[さつき]` `@加減速`, `@加減速TRA`, `しきい値ランダム移動`, `ふらふら`, `カクカク`; `[Aodaruma]` `@AodTrackers`; `[93]` `音声データlink` | `@Aul2Box_Ease.tra2 :: @解析補間` / `@物理バネ` / `@間引と音連動` | 41 Penner + Catmull-Rom/TCB/Clothoid/Threshold Random + 2×2 matrix-exponential spring + Posterize/Audio-Link |
| `[93]` `DelayDraw2`; `[93_old]` `DelayDraw`; `[さつき]` `移動トレース`; `[ティム]` `リピーター(+時間)`; `[テツ]` `軌跡上に配置ver4`; `[Aodaruma]` `EffectBuffer - Compo` | `@Aul2Box_LayerBus.anm2 :: @残像遅延` | Up to 64-tap multi-frame trails & 8-DOF 3D orbit echo with Oklab 2-color gradients |
| `[93_old]` `Delay個別`, `Delay個別(Lite)` | `@Aul2Box_LayerBus.anm2 :: @個別遅延` | Individual-object 10-DOF keyframe delay + auto duration fit + causal spring overshoot |
| `[93]` `@線を描画`, `レイヤーに線を描画`; `[93_old]` `レイヤーにライン(2D)`, `リングライン(2D)`, `3Dベジェライン` | `@Aul2Box_LayerBus.anm2 :: @レイヤ連結線` | Cross-layer / bus / per-char / anchor 2D & 3D connector lines, Bezier curves, arcs & constellation links |
| `[Aodaruma]` `@CameraDisplays` (3 sections), `カメラ視線に同期` | `@Aul2Box_LayerBus.anm2 :: @2D投影追従` | 3D-to-2D camera perspective projection HUD follow bus & camera gaze-target sync |
| `[さつき]` `@範囲指定で変化` (Parent/Child), `TA範囲指定で変化` | `@Aul2Box_LayerBus.anm2 :: @範囲変化` | Cross-layer & individual-object radial proximity field effector (Repel / Attract / 4 curves) |
| `[Aodaruma]` `@BufferScripts`, `@キャッシュRM`; `[ティム]` `@一時保存読込`; `[rikky]` `@録画`, `@シーチェン`; `[93_old]` `ObjectCopyEXT`, `@座標格納`, `@座標plus`; `[rikky]` `@ボーン制御`, `パララックス`; `[さつき]` `グループ制御もどき`; `[白水]` `PrevFrameDiff` | `@Aul2Box_LayerBus.anm2 :: @共有バッファ` / `@疑似グループ` / `@ボーンIK` / `@視差配置` / `@前フレーム差` | Zero-copy shared buffer & PiP, pseudo-group bus, FABRIK bone IK, depth parallax & frame difference |
| `[93]` `Bezier移動`, `TA-Align to Bezier`; `[ティム]` `@モーションパス A/B/C/D`; `[さつき]` `2次/3次ベジェ曲線` | `@Aul2Box_Layout3D.anm2 :: @ベジェ移動` | Quadratic / Cubic / Multi-segment 3D Bezier constant-arc-length motion, tangent align & TA curve layout |
| `[さつき]` `@連番` (all 14 sections), `画像ループMOV`, `ランダム配置MOV` | `@Aul2Box_Layout3D.anm2 :: @連番配列` | Staggered-phase video & image-sequence 3D instancer (Grid / Circle / Random / Sphere) |
| `[金の髭]` `@GH円軌道配置`, `@GH多角形配置`, `@GH多角柱マッピング`, `@GH球状配置`, `@GH螺旋配置`; `[Aodaruma]` `@3Dobject`, `段付き円形`; `[ティム]` `スカイドーム`, `正多面体`, `二十六面体`, `曲面変形`, `錐変形`; `[テツ]` `球上パーティクル` | `@Aul2Box_Layout3D.anm2 :: @3D配列` / `@3D螺旋軌道` / `@3D貼付立体` / `@3D円軌道` / `@追従目標点` | 7 3D layouts + PGA/RMF helix + 6 layer-mapped primitives / 360° dome + single-layer XYZ orbit & multi-UV prism/cylinder/sphere |
| `[テツ]` `@Trackingライン` (all 17 sections), `Tracking3Dライン`; `[白水]` `Ribbon`, `ライン（アンカー指定）` | `@Aul2Box_Spline.obj2 :: @滑らか曲線` / `@3Dリボン` / `@移動軌跡線` | Catmull-Rom/Bezier/TCB/NURBS splines, twist-free Bishop RMF 3D ribbons/tubes & motion trails |
| `[Aodaruma]` `@ParallelCamera`; `[rikky]` `@スマホカメラ`, `ハンディキャム`, `手ぶれ(R)`; `[ティム]` `MMDカメラデータ読込VMD`, `オートターゲット`, `カメラデータコピー`, `位置補正`; `[93_old]` `カメラ目標指定`; `[テツ]` `ターゲット（カメラ効果）` | `@Aul2Box_Camera.cam2 :: @螺旋カメラ` / `@カメラ揺れ` / `@平行カメラ` / `@自動追従` | 3D PGA helix/orbit/VMD/pan-tilt + damped/handheld/phone shake + orthographic/isometric camera + target auto-follow & camera bus |
| `[93]` `@OBJ Reader` + `OBJ Primitives` (27 primitives); `[rikky]` `ポリゴン表示(R)`; `[93_old]` `SimpleTube 1–2`; `[テツ]` `@多面体`; `[さつき]` `立体図形-カメラ` | `@Aul2Box_Model3D.obj2 :: @3Dモデル` / `@基本3D立体` / `@3Dトンネル` | OBJ/PMD + DQ Twist Torus PBR rasterizer + 8 primitives + `SDFレイマーチCSG` preset + faceted 3D cyber tunnel (use `Mesh3D.aux2` for hardware 4×MSAA `.glb`/`.pmx` models) |

---

## 12. Procedural Shapes, UI Kits, Clock/Charts/Tournament, Timeline UI, Sprite Font & 3D Audio Spectrum

Primary home: `@Aul2Box_GFX.obj2` (19 sections), `@Aul2Box_Audio.anm2` (3 sections), `@Aul2Box_Spectrum.obj2` (4 sections), plus `AudioKit.aux2`.

| Classic AviUtl1 Scripts & Authors | Aul2Box Target & `@Section` | Modes & Modern Upgrades |
|---|---|---|
| `[さつき]` `きらり`, `虹輪 1–2`, `木漏れ日`, `ホログラム`, `セピアノイズ`, `日の出` | `@Aul2Box_GFX.obj2 :: @光学と質感` | Pure GPU HLSL 6 optical/atmospheric generators (Sparkle / Double Rainbow / Sunbeams / Foil Hologram / Old Film / Sunrise) |
| `[さつき]` `ランダムライン/EX`, `波状の粒`, `ランダム歩行`, `ランダムに輪が出現`, `メーター`, `星型図形Plus`, `三角括弧`, `多角形_震える` | `@Aul2Box_GFX.obj2 :: @動的図形` | All 7 classic dynamic procedural geometry objects in one section |
| `[白水]` `角丸四角形`, `菱形`, `アクアボタン`, `ラベル`, `プッシュボタン` | `@Aul2Box_GFX.obj2 :: @UI基本図形` | 5 HLSL UI primitives with Normal / Hover / Pressed / Disabled states |
| `[テツ]` `転がる多角形2D`, `転がる多角形3D`, `跳ね返るボール`, `なめくじ` | `@Aul2Box_GFX.obj2 :: @運動図形` | Rolling 2D polygon / Rolling 3D polyhedron / Squash-and-stretch ball / Undulating slug |
| `[テツ]` `順番に出現（図形列/棒）`, `ハチの巣`; `[白水]` `ブレード` | `@Aul2Box_GFX.obj2 :: @順次出現形` | 4 sequential reveal objects (Shape Row / Bar Row / Turbine Blades / Hex Honeycomb) × 4 orders |
| `[テツ]` `@時計` (3 sections), `トーナメント`; `[93_old]` `パイシートグラフ`, `カスタムトラックバー`; `[白水]` `ウィンドウ`; `[rikky]` `タイマー 1–2` | `@Aul2Box_GFX.obj2 :: @時計と図表` | 9-dial clock (with step second hand), Pie/Bar charts, N-seed tournament bracket, active-switch fake window & 5×7 dot text |
| `[ティム]` `簡易ヒストグラム` | `@Aul2Box_GFX.obj2 :: @色彩スコープ` | On-canvas RGB histogram / Waveform monitor / Vectorscope (dockable GPU scopes via `ColorIO Video Scopes`) |
| `[ティム]` `@罫線T` (all 5 sections) | `@Aul2Box_GFX.obj2 :: @テーブル罫線` | Non-uniform table grid, diagonals, merged cells, header fills & cell-center bus export |
| `[ティム]` `@任意多角形`, `パズルピース`, `ひょうたんTM`, `色相環`; `[rikky]` `@トランプ`, `日周運動`, `芒星スクリプト` | `@Aul2Box_GFX.obj2 :: @造形図形` | Arbitrary 3D polygon / 22-type jigsaw piece / Gourd / Hue wheel / Playing cards / Star trails & starburst |
| `[白水]` `カスタムフォント` | `@Aul2Box_GFX.obj2 :: @スプライト字` | External PNG grid bitmap sprite font + zero-padded numeric HUD counter + kerning/alignment |
| `[白水]` `@ExeditWindow`, `@ExeditUI`, `ExeditWindow Audio` | `@Aul2Box_GFX.obj2 :: @編集画面UI` | Fake video editor timeline UI (ruler, multi-track clips, playhead, audio waveform track, 3 themes) |
| `[さつき]` `カメラ補助線`, `分度器` | `@Aul2Box_GFX.obj2 :: @計測補助` | 3D camera XYZ axes, perspective floor grid & transparent protractor (auto-hidden during export) |
| `[さつき]` `矢印`, `曲線矢印`, `円矢印`, `紙飛行機`, `市松模様N`, `千鳥格子`, `矢がすり`, `麻の葉模様`, `タータンチェック`, `シンプル魔法陣`; `[ティム]` `インクTM`, `稲妻`, `バーコードT`, `ぐにゃ枠T`, `もじゃもじゃT`; `[白水]` `破線枠`, `チェッカー`, `グリッド`, `雷` | `@Aul2Box_GFX.obj2 :: @スマート矢印` / `@紙飛行機` / `@和柄模様` / `@魔法陣HUD` / `@インク飛沫` / `@分岐稲妻` / `@装飾枠線` | Vector SDF/HLSL rewrites: 8 seamless Japanese/graphic patterns, CODE128 barcode, HDR lightning & magic circles |
| `[さつき]` `音声波形Plus(改)`, `立体音声波形Plus`, `音声波形Plus2-ロール`, `拡大伸縮(音声同期)`, `方向ブラー(音声同期)`; `[93]` `音声データ取得` | `@Aul2Box_Audio.anm2 :: @画像波形` / `@音リアクト` / `@音声バス` | Self-layer UV-sliced audio spectrum + 84-bin CQT reactive FX + shared MIR audio bus |
| `[テツ]` `@tetsu` (all 7 3D spectrum modes); `[93_old]` `音声玉`; `[白水]` `音声波形表示（過去参照）`; `[ティム]` `ヘブバン風音声波形T`; `[さつき]` `音声波形Plus 3–4` | `@Aul2Box_Spectrum.obj2 :: @3D立体波形` / `@棒スペクトル` / `@円スペクトル` / `@波形オシロ` | 6-style 3D audio waveforms + 84-Bin CQT / 12-Bin Chromagram / Rolling Spectrogram / history wave + radial ring / 3D audio sphere + oscilloscope |

---

## 13. Scene Transitions, Media Slot/Variable-Speed Video, Pillarboxing & Utilities

Primary home: `@Aul2Box_Transition.scn2` (6 sections), `@ExEdit_Plus.scn2` (10 sections), and `@Aul2Box_Utility.anm2` (8 sections).

| Classic AviUtl1 Scripts & Authors | Aul2Box Target & `@Section` | Modes & Modern Upgrades |
|---|---|---|
| `[rikky]` `@シーチェン` (Cube/Swap/Roll 1–2); `[テツ]` `ページめくり` | `@Aul2Box_Transition.scn2 :: @3D回転切替` | H/V 3D cube, depth swap, cylinder, N-prism, grid cube flip & split slide |
| `[白水]` `@ディザ二値化.scn`, `@二値化.scn`, `輝度ワイプ`; `[ティム]` `ルミナンスT` | `@Aul2Box_Transition.scn2 :: @網点ディザ切` | Halftone dots / 8×8 Bayer / Floyd-Steinberg error-diffusion wipe / Non-uniform luma dissolve |
| `[テツ]` `シャッター`; `[ティム]` `ホールT`; `[白水]` `ブラインド` | `@Aul2Box_Transition.scn2 :: @シャッター切` | Mechanical multi-blade shutter / Iris open & close / Diagonal blinds |
| `[ティム]` `モザイクT`, `矩形T`, `分割スライドT`; `[rikky]` `ランダムライン`; `[テツ]` `フェード+α(モザイク)` | `@Aul2Box_Transition.scn2 :: @モザイク切替` | Mosaic T / Grid tile reveal / Split slide |
| `[rikky]` `@点滅`, `軽音!!風`, `氷菓っぽい`; `[ティム]` `ブラースライドT`; `[テツ]` `フェード+α(方向/放射/単色)` | `@Aul2Box_Transition.scn2 :: @波紋と閃光切` | Organic ripple / High-speed Whip Pan / HDR Flash / Polka Iris / Multi-center concentric water ripples |
| `[白水]` `ワイプ（方向）`; cinema multi-band dissolves | `@Aul2Box_Transition.scn2 :: @多帯域切替` | Burt-Adelson 4-level Laplacian pyramid multi-band transition |
| Standard `exedit.scn` (all 10 classic transitions) | `@ExEdit_Plus.scn2` (10 sections) | Complete classic ExEdit transition suite upgraded natively for AviUtl2 |
| `[rikky]` `@スロット` (6 sections), `@シームレス2`, `@ランダム動画再生` | `@Aul2Box_Utility.anm2 :: @スロット切替` | Folder image/video slot reel, 10 seamless transitions & random clip switcher |
| `[白水]` `4:3端埋め（16:9専用）` | `@Aul2Box_Utility.anm2 :: @4対3端埋め` | 4:3 / 9:16 vertical / 1:1 / free-aspect → 16:9 GPU blur / mirror / edge-clamp / gradient fill |
| `[さつき]` `可変速度動画読込`, `動画再生オプション` | `@Aul2Box_Utility.anm2 :: @可変動画` | Velocity-integrated variable-speed, reverse & ping-pong loop video / image-sequence player |
| `[白水]` `@SaveImage` (PNG/JPG/BMP), `連番画像読み込み`; `[Aodaruma]` `ImageLoader`, `LoopTextures`; `[さつき]` `連番画像読込_改変` | `@Aul2Box_Utility.anm2 :: @画像入出力` | Windows WIC single/sequence loader & safe PNG/BMP exporter |
| `[白水]` `ピクセル拡大`; `[てつ(XIAO)]` `リサイズ` | `@Aul2Box_Utility.anm2 :: @ドット拡大` | Crisp integer nearest-neighbor pixel-art upscaler + optional pixel grid |
| `[白水]` `画面フィット`, `％位置指定2`; `[ティム]` `@サイズ修正T`; `[さつき]` `左寄せとか` | `@Aul2Box_Utility.anm2 :: @画面フィット` | 6 fit modes × 9 alignments + integer scale snapping |
| `[さつき]` `XYスケール`, `n分の1拡大`; `[金の髭]` `@GHスケール`, `座標・回転シフト/上書き`; `[93_old]` `座標plus`, `回転plus`, `領域拡張S` | `@Aul2Box_Utility.anm2 :: @XY微調整` | Independent XY scale, pivot offset, crop, flip & precision coordinate/rotation (Add/Overwrite) |
| `[さつき]` `カクカクさん`; `[rikky]` `素数` | `@Aul2Box_Utility.anm2 :: @間引と素数` | Strobe frame-hold posterizer & `prime_sieve` badge generator |

---

## 14. Appendix A: Quick Index by Classic Author / Pack (All 1,277 Audited Entries)

| Classic Author / Folder | Audited Entries | Primary Aul2Box Target Bundles |
|---|---:|---|
| **`[ティム]` (Tim)** | 245 | `@Aul2Box_Color` (Cinema/Curve/Mixer/Auto/Ambient), `@Aul2Box_Stylize` (Random Trigger/Halftone Toon/Sketch), `@Aul2Box_Blur` (Motion/Scatter/Star), `@Aul2Box_Light` (Optical Flare & Relight/God Rays), `@Aul2Box_Lens` (Wind/Morph/Puppet/Tile), `@Aul2Box_Fracture` (Glass/Jigsaw/Burn), `@Aul2Box_GFX` (Table/Scopes/Crafted/Lightning/Ink), `@Aul2Box_Motion` (Unfold/Frames/Paint) |
| **`[さつき]` (Satsuki)** | 244 | `@Aul2Box_Text` (Unified TA/Layout), `@Aul2Box_Stylize` (Random Trigger Filter), `@Aul2Box_Motion` (Kinetic/Split/Orbit), `@Aul2Box_Mask` (Special Clip/Shape/Shadow), `@Aul2Box_Blur` (Motion Auto-Velocity/Lens DOF), `@Aul2Box_Lens` (Stretch/Optical), `@Aul2Box_Layout3D` (Seq Array/Bezier Move), `@Aul2Box_GFX` (Optical/Dynamic/Japanese Patterns/Guides), `@Aul2Box_Audio` (Image Spectrum/React), `@Aul2Box_Utility` (Variable Video) |
| **`[rikky]` + `[rikky粒子]`** | 224 | `@Aul2Box_Particle` (Full 16-section stackable pipeline + Grid Dissolve), `@Aul2Box_Lens` (Puppet/Luma Extrude/Morph), `@Aul2Box_Mask` (Luma Saver/Unified Halftone & Polygon Mask/42 Blends), `@Aul2Box_PixelCloud` (Unified 3D Voxel & Extrude), `@Aul2Box_Motion` (Slide/Puzzle/Trail Map), `@Aul2Box_Text` & `@Aul2Box_Text3D` (Cutout Frame/Merge/IME Typing), `@Aul2Box_Utility` (Slot Switcher), `@Aul2Box_Fracture` (Slash/Domino/CCL Split) |
| **`[93]` + `[93_old]`** | 153 | `@Aul2Box_PixelCloud` (3D Pixel-Voxel/MorphDots/3D Cloud/Color Picker), `@Aul2Box_Spline` + `@Aul2Box_Ease` (Visual Multi-Bezier → Bezier Speed), `@Aul2Box_LayerBus` (Trails/Indiv Delay/Layer Lines/Pseudo-Group), `@Aul2Box_Text` (TA Space Field/Color/Free), `@Aul2Box_Light` (3D Light Bus/Material), `@Aul2Box_Blur` (3D DOF/Auto Blur), `@Aul2Box_Stylize` (Stretch/Contours), `@Aul2Box_Model3D` (OBJ/3D Tunnel) |
| **`[白水]` (Hakusui)** | 101 | `@Aul2Box_Blur` (Region Blur-Mosaic/Kernel), `@Aul2Box_Mask` (BG Diff Key/Smooth Outline/Special Clip/Blend), `@Aul2Box_GFX` (UI Primitives/Editor Timeline UI/Sprite Font/Dashed), `@Aul2Box_Motion` (Barrage/Aero Glass), `@Aul2Box_PixelCloud` (Photomosaic), `@Aul2Box_Utility` (4:3 Fill/Pixel Upscale/Fit/Image I/O), `@Aul2Box_Transition` (Dither Trans) |
| **`[テツ]` (Tetsu)** | 99 | `@Aul2Box_Spectrum` (6-Style 3D Waveforms), `@Aul2Box_GFX` (Clock/Tournament/Kinetic Shapes/Sequential), `@Aul2Box_Motion` (3D Scroll/Doors/Vortex/Fade+FX), `@Aul2Box_Mask` (Brush Mask), `@Aul2Box_Spline` (Smooth Curves/3D Ribbon/Trails), `@Aul2Box_Particle` (Particle Shatter), `@Aul2Box_Sim` (Platonic Lattice/3D Rain) |
| **`[Aodaruma]`** | 72 | `@Aul2Box_Motion` (Dynamic BSP Grid/Repeater/Burst), `@Aul2Box_LayerBus` (2D Projection Follow/Buffer/Frame Diff), `@Aul2Box_Camera` (Ortho Camera), `@Aul2Box_Stylize` (Textured Toon/Pixel Sort/Modulator), `@Aul2Box_Mask` (Flat Shadow/Knockout Outline/Wipe), `@Aul2Box_Light` (3D Lights & Material) |
| **Standard `exedit.*` (Root)** | 55 | `Script\[ExEdit_Plus]\@ExEdit_Plus.{anm2,obj2,cam2,scn2,tra2}` (all 55 classic sub-scripts upgraded) |
| **`[金の髭]`** | 38 | `@Aul2Box_Layout3D` (3D Orbit/Array/Helix), `@Aul2Box_Motion` (3D Repeat), `@Aul2Box_Text` (TA Free/Helix), `@Aul2Box_Utility` (XY Transform), `PerfOpt_ProfilerHUD` (Diagnostics) |
| **`[てつ(XIAO)]`** | 28 | `@Aul2Box_Stylize` (Low-Poly Delaunay/Sketch/Voronoi), `@Aul2Box_Blur` (Bilateral/Median/Gaussian/Kernel), `@Aul2Box_Color` (Morphology/Clustering/Adaptive Threshold), `@Aul2Box_Lens` (Conformal Mobius/Droste), `@Aul2Box_Motion` (Origami) |
| **`[微热]` (`AviPhysics2D`)** | 8 | `@Aul2Box_Physics2D.anm2 :: @2D剛体` + `@Aul2Box_PhysicsWorld.obj2 :: @2D物理場` |
| **`[Undofish]`** | 6 | `@Aul2Box_Ease.tra2 :: @解析補間` + `@Aul2Box_Spline.obj2 :: @ベジェ軌道` (variable-speed video via native AviUtl2 or `@Aul2Box_Utility.anm2 :: @可変動画`) |
| **`[星野]`** | 4 | `@Aul2Box_Lens :: @レンズ歪み`, `@Aul2Box_Mask :: @解析ワイプ`, `@Aul2Box_Stylize :: @ピクセル整列` |

---

## 15. Appendix B: Legacy Scripts Replaced by Built-In AviUtl2 Features or Omitted (27 Entries)

The remaining 27 audited items are natively built into AviUtl2, superseded by x64 APIs, or standalone legacy utilities/mini-games intentionally not ported:

| Classic Entries | Modern Status & Recommended Path |
|---|---|
| `[Undofish]\イージング対応動画オブジェクト.obj`; `[さつき]` `単色フェード`, `色変換(RGB-16進数)`, `FI軽い図形`, `FI図形-色調整`; `[白水]\GetFontList.obj` | **Replaced by Built-In AviUtl2 UI**: AviUtl2's native video object, color picker, shape object, and font selector handle these natively (for variable-speed/reverse playback, use `@Aul2Box_Utility.anm2 :: @可変動画`). |
| `[白水]\GetFileList.obj` | **Upgraded to Native Core API**: Script developers call `nat.dir_list()` from `aul2box_core.mod2`; editors use `@Aul2Box_Utility.anm2 :: @スロット切替` directly. |
| `[金の髭]\@GHデバッグ用.anm` (`@dbg1`, `@dbg2`) | **Upgraded to Live Telemetry**: Use the `PerfOpt Performance Monitor` dock and `[PerfOpt]\PerfOpt_ProfilerHUD.anm2`. |
| `[rikky]` `@音声読み上げ` (`softalk`/`AquesTalk10`), `@すごろく`, `@ラインバブル風ゲーム`, `剥ぎコラ`, `中点無視(R)`, `設定内パラメーター変化`, `@録画 :: @録画クリア`, legacy text-position helpers; `[さつき]` `AviUtlアイコン`, `マウスポインタ`, deprecated alphabet test objects | **Intentionally Omitted 32-Bit / External-App / Mini-Game Scripts**: 32-bit TTS hooks and host memory/midpoint hacks conflict with AviUtl2's x64 ABI isolation; buffer resets are now handled automatically by frame-stamped `_G._AUL2_BUS` caches. |

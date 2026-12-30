# 绘制与 Lua 源码覆盖清单

运行 `python -B Tools/render_coverage.py --json` 可按文件、分节、源码行和目标复查每处调用。用 `--write` 更新此表，用 `--check` 检查是否过期。

## Lua 接入范围

| 入口 | 分节 | 显式加载 aul2box | 有代码但未显式加载 | 仅声明或无代码 |
| --- | ---: | ---: | ---: | ---: |
| 菜单 | 160 | 159 | 1 | 0 |
| 隐藏 | 144 | 113 | 20 | 11 |
| 合计 | 304 | 272 | 21 | 11 |

含五种 Script2 文件，按 @ 分节，隐藏入口单列。加载共享库仅表示源码存在加载路径，宿主仍运行 Lua 虚拟机。纯着色器声明、注释和字符串内容不算可执行 Lua。

## 调用点

以下包含共享库，计数单位是源码调用位置。已接表示调用套件入口，参数、资源和插件状态仍会影响实际执行。直接宿主表示调用位置本身仍使用宿主接口，不表示整段效果完全由宿主处理。

| 分类 | 已接 | 动态或兜底 | 直接宿主 |
| --- | ---: | ---: | ---: |
| 效果 | 14 | 55 | 134 |
| 共享效果回退 | 0 | 4 | 0 |
| 绘制 | 0 | 27 | 273 |
| 多边形 | 14 | 408 | 0 |
| 批量绘制 | 27 | 0 | 0 |
| 提交 | 33 | 0 | 0 |
| 着色与处理 | 550 | 0 | 0 |
| 继续效果链 | 0 | 42 | 0 |
| 桥接传输 | 2 | 0 | 0 |
| 自有滤镜 | 2 | 0 | 0 |
| Lua 批绘辅助 | 0 | 11 | 0 |

单次 draw 和普通内置效果直接调用 Script2。绑定只为多面批绘、着色器和采样状态提供入口。显式调用的模糊和辉光列为条件路径，模糊范围至少 16 才会尝试原生处理，偏心放射模糊至少为 40。单个面直接交给宿主，显式指定相机排序时可走深度联动。空参数 obj.effect() 单列。显式使用 _abfield 的噪波和随机光栅采用可复现的 GPU 算法。同一入口的回退函数定义不重复计数。绘制包含 obj、o、host 和 drawpoly_fn，_abpoly 和 render.drawpoly 计入已接。同节有批绘、几何或提交候选的宿主绘制保守列入动态或兜底，共享库再按顶层 B 函数分段。静态检查不能判定分支互斥、动态拼接的函数名或间接跨函数调用，不能据此推算实际帧覆盖率。Lua 批绘辅助可提交普通离屏绘制，其他目标仍调用宿主 drawpoly。封装和底层调用分列，各行不宜相加。

## 按名称核对效果

| 效果 | 已接 | 动态或兜底 | 直接宿主 |
| --- | ---: | ---: | ---: |
| ぼかし | 0 | 29 | 2 |
| クリッピング | 0 | 0 | 9 |
| グラデーション | 0 | 0 | 3 |
| ノイズ | 10 | 0 | 0 |
| マスク | 0 | 0 | 3 |
| ミラー | 0 | 0 | 2 |
| モザイク | 0 | 0 | 4 |
| ラスター | 4 | 0 | 1 |
| レンズブラー | 0 | 5 | 0 |
| 凸エッジ | 0 | 0 | 4 |
| 动态名称 | 0 | 5 | 0 |
| 単色化 | 0 | 0 | 10 |
| 境界ぼかし | 0 | 6 | 0 |
| 振動 | 0 | 0 | 1 |
| 放射ブラー | 0 | 3 | 1 |
| 斜めクリッピング | 0 | 0 | 12 |
| 方向ブラー | 0 | 5 | 1 |
| 極座標変換 | 0 | 0 | 5 |
| 波紋 | 0 | 0 | 2 |
| 発光 | 0 | 2 | 2 |
| 色ずれ | 0 | 0 | 8 |
| 色調補正 | 0 | 0 | 6 |
| 領域拡張 | 0 | 0 | 58 |

## 未显式加载共享库的 Lua 分节

| 文件 | 分节 | 入口 |
| --- | --- | --- |
| @Aul2Box_Shader.anm2 | Mesh3DView | 隐藏 |
| @Aul2Box_Camera.cam2 | 基準点カメラ逆算 | 菜单 |
| @Aul2Box_Classic.anm2 | 相対座標共有 | 隐藏 |
| @Aul2Box_Classic.anm2 | 剥ぎコラ | 隐藏 |
| @Aul2Box_Particle.anm2 | 発生パス | 隐藏 |
| @Aul2Box_Particle.anm2 | 寿命と表裏 | 隐藏 |
| @Aul2Box_Particle.anm2 | 回転と向 | 隐藏 |
| @Aul2Box_Particle.anm2 | 風と乱流 | 隐藏 |
| @Aul2Box_Particle.anm2 | 集結と引力 | 隐藏 |
| @Aul2Box_Particle.anm2 | 衝突バウンド | 隐藏 |
| @Aul2Box_Particle.anm2 | 軌跡と線 | 隐藏 |
| @Aul2Box_Particle.anm2 | 粒子分裂 | 隐藏 |
| @Aul2Box_Particle.anm2 | 粒子衛星 | 隐藏 |
| @Aul2Box_Particle.anm2 | 粒子時間場 | 隐藏 |
| @ExEdit_Plus.anm2 | 座標の拡大縮小(個別オブジェクト) | 隐藏 |
| @ExEdit_Plus.anm2 | 座標の回転(個別オブジェクト) | 隐藏 |
| @ExEdit_Plus.cam2 | 目標サイズ固定視野角 | 隐藏 |
| @ExEdit_Plus.obj2 | 扇型 | 隐藏 |
| @ExEdit_Plus.scn2 | 起き上がる | 隐藏 |
| @ExEdit_Plus.tra2 | 補間移動 | 隐藏 |
| @ExEdit_Plus.tra2 | 回転 | 隐藏 |

## 仍调用宿主的分节

数字为直接宿主调用点。候选列包含效果、绘制和多边形的动态或兜底位置。

| 文件 | 分节 | 效果 | 绘制 | 多边形 | 候选 |
| --- | --- | ---: | ---: | ---: | ---: |
| @Aul2Box_Audio.anm2 | 音リアクト | 1 | 0 | 0 | 1 |
| @Aul2Box_Audio.anm2 | 画像波形 | 0 | 0 | 0 | 4 |
| @Aul2Box_Audio.anm2 | 音声パネル | 1 | 0 | 0 | 5 |
| @Aul2Box_Blur.anm2 | 抗閃光発光 | 1 | 0 | 0 | 0 |
| @Aul2Box_Blur.anm2 | 光条星芒 | 1 | 0 | 0 | 0 |
| @Aul2Box_Blur.anm2 | レンズボケ | 6 | 0 | 0 | 0 |
| @Aul2Box_Blur.anm2 | 動感ブラー | 4 | 2 | 0 | 1 |
| @Aul2Box_Blur.anm2 | エッジ保持 | 1 | 0 | 0 | 0 |
| @Aul2Box_Classic.anm2 | 減色パレット | 0 | 1 | 0 | 0 |
| @Aul2Box_Classic.anm2 | 剥ぎコラ | 0 | 1 | 0 | 0 |
| @Aul2Box_Classic.obj2 | 旧図形 | 0 | 0 | 0 | 2 |
| @Aul2Box_Classic.obj2 | カメラ材質情報 | 0 | 2 | 0 | 0 |
| @Aul2Box_Color.anm2 | シネマ調色 | 1 | 0 | 0 | 0 |
| @Aul2Box_Color.anm2 | ハレーション | 1 | 0 | 0 | 0 |
| @Aul2Box_Fracture.anm2 | ガラス破砕 | 0 | 1 | 0 | 6 |
| @Aul2Box_Fracture.anm2 | 斬撃カット | 0 | 0 | 0 | 7 |
| @Aul2Box_Fracture.anm2 | ジグソー | 0 | 0 | 0 | 3 |
| @Aul2Box_Fracture.anm2 | ドミノ倒壊 | 0 | 0 | 0 | 3 |
| @Aul2Box_Fracture.anm2 | 燃焼と溶解 | 1 | 1 | 0 | 0 |
| @Aul2Box_Fracture.anm2 | 破片と崩壊 | 0 | 2 | 0 | 21 |
| @Aul2Box_GFX.obj2 | 紙飛行機 | 0 | 0 | 0 | 2 |
| @Aul2Box_GFX.obj2 | スマート矢印 | 0 | 0 | 0 | 1 |
| @Aul2Box_GFX.obj2 | 魔法陣HUD | 0 | 10 | 0 | 2 |
| @Aul2Box_GFX.obj2 | 装飾枠線 | 0 | 0 | 0 | 3 |
| @Aul2Box_GFX.obj2 | 分岐稲妻 | 0 | 0 | 0 | 1 |
| @Aul2Box_GFX.obj2 | 時計と図表 | 0 | 6 | 0 | 6 |
| @Aul2Box_GFX.obj2 | 動的図形 | 7 | 10 | 0 | 5 |
| @Aul2Box_GFX.obj2 | UI基本図形 | 0 | 2 | 0 | 0 |
| @Aul2Box_GFX.obj2 | 色彩スコープ | 0 | 0 | 0 | 2 |
| @Aul2Box_GFX.obj2 | テーブル罫線 | 0 | 0 | 0 | 2 |
| @Aul2Box_GFX.obj2 | 造形図形 | 0 | 3 | 0 | 7 |
| @Aul2Box_GFX.obj2 | スプライト字 | 0 | 0 | 0 | 2 |
| @Aul2Box_GFX.obj2 | 編集画面UI | 0 | 3 | 0 | 4 |
| @Aul2Box_GFX.obj2 | 計測補助 | 0 | 0 | 0 | 1 |
| @Aul2Box_LayerBus.anm2 | 残像遅延 | 0 | 2 | 0 | 1 |
| @Aul2Box_LayerBus.anm2 | 共有バッファ | 0 | 5 | 0 | 3 |
| @Aul2Box_LayerBus.anm2 | ボーンIK | 0 | 1 | 0 | 1 |
| @Aul2Box_LayerBus.anm2 | 前フレーム差 | 0 | 0 | 0 | 1 |
| @Aul2Box_LayerBus.anm2 | レイヤ連結線 | 0 | 6 | 0 | 2 |
| @Aul2Box_LayerBus.anm2 | 範囲変化 | 0 | 2 | 0 | 1 |
| @Aul2Box_LayerBus.anm2 | レイヤ連動駆動 | 3 | 3 | 0 | 2 |
| @Aul2Box_Layout3D.anm2 | 3D配列 | 0 | 0 | 0 | 5 |
| @Aul2Box_Layout3D.anm2 | 3D螺旋軌道 | 0 | 0 | 0 | 1 |
| @Aul2Box_Layout3D.anm2 | 3D貼付立体 | 0 | 0 | 0 | 1 |
| @Aul2Box_Layout3D.anm2 | 追従目標点 | 0 | 0 | 0 | 2 |
| @Aul2Box_Layout3D.anm2 | ベジェ移動 | 0 | 3 | 0 | 6 |
| @Aul2Box_Layout3D.anm2 | 連番配列 | 0 | 0 | 0 | 2 |
| @Aul2Box_Lens.anm2 | パペット | 1 | 0 | 0 | 2 |
| @Aul2Box_Lens.anm2 | 四点透視 | 0 | 1 | 0 | 1 |
| @Aul2Box_Lens.anm2 | タイル配置 | 1 | 0 | 0 | 0 |
| @Aul2Box_Lens.anm2 | 光学波紋 | 1 | 1 | 0 | 10 |
| @Aul2Box_Lens.anm2 | 伸縮と変形 | 1 | 0 | 0 | 4 |
| @Aul2Box_Lens.anm2 | 風揺れ布 | 0 | 0 | 0 | 3 |
| @Aul2Box_Lens.anm2 | 画像モーフ | 0 | 3 | 0 | 6 |
| @Aul2Box_Lens.anm2 | 流体反応 | 0 | 1 | 0 | 0 |
| @Aul2Box_Lens.anm2 | ボーンIK | 0 | 1 | 0 | 1 |
| @Aul2Box_Light.anm2 | 2D間接光 | 1 | 0 | 0 | 0 |
| @Aul2Box_Light.anm2 | 体積光線 | 1 | 0 | 0 | 0 |
| @Aul2Box_Light.anm2 | プラズマ弧 | 2 | 0 | 0 | 0 |
| @Aul2Box_Light.anm2 | 光学フレア | 4 | 1 | 0 | 3 |
| @Aul2Box_Light.anm2 | 3D光源 | 0 | 1 | 0 | 1 |
| @Aul2Box_Light.anm2 | 3D材質光 | 2 | 8 | 0 | 1 |
| @Aul2Box_Mask.anm2 | ハーフトーン抜 | 0 | 2 | 0 | 12 |
| @Aul2Box_Mask.anm2 | 影とリム光 | 3 | 0 | 0 | 0 |
| @Aul2Box_Mask.anm2 | 滑らか縁取 | 1 | 0 | 0 | 0 |
| @Aul2Box_Mask.anm2 | マスクと切り抜き | 0 | 2 | 0 | 12 |
| @Aul2Box_Model3D.obj2 | 3Dモデル | 0 | 0 | 0 | 6 |
| @Aul2Box_Model3D.obj2 | 基本3D立体 | 0 | 0 | 0 | 2 |
| @Aul2Box_Model3D.obj2 | 3Dトンネル | 0 | 0 | 0 | 2 |
| @Aul2Box_Model3D.obj2 | 立体モデル | 0 | 0 | 0 | 8 |
| @Aul2Box_Motion.anm2 | 入場と分割 | 6 | 0 | 0 | 9 |
| @Aul2Box_Motion.anm2 | カード折紙 | 0 | 3 | 0 | 15 |
| @Aul2Box_Motion.anm2 | 展開と立方 | 0 | 1 | 0 | 7 |
| @Aul2Box_Motion.anm2 | 複製配列 | 0 | 0 | 0 | 2 |
| @Aul2Box_Motion.anm2 | 枠と輪郭 | 1 | 5 | 0 | 6 |
| @Aul2Box_Motion.anm2 | 塗りと分割 | 0 | 3 | 0 | 3 |
| @Aul2Box_Motion.anm2 | 硝子と斜影 | 1 | 4 | 0 | 0 |
| @Aul2Box_Motion.anm2 | 動的グリッド | 0 | 0 | 0 | 2 |
| @Aul2Box_Motion.anm2 | 巻物と渦3D | 0 | 0 | 0 | 8 |
| @Aul2Box_Motion.anm2 | 周回と軌道 | 1 | 6 | 0 | 4 |
| @Aul2Box_Motion.anm2 | パズル組替 | 0 | 2 | 0 | 12 |
| @Aul2Box_Motion.anm2 | 弾幕と追向 | 0 | 3 | 0 | 0 |
| @Aul2Box_Motion.anm2 | Trackingライン適用 | 0 | 3 | 0 | 0 |
| @Aul2Box_Motion.anm2 | 残像遅延 | 0 | 2 | 0 | 1 |
| @Aul2Box_Particle.anm2 | 粒子本体 | 0 | 0 | 0 | 16 |
| @Aul2Box_Particle.anm2 | 粒子化崩解 | 0 | 2 | 0 | 4 |
| @Aul2Box_Particle.anm2 | 格子粒子 | 0 | 1 | 0 | 1 |
| @Aul2Box_Particle.anm2 | 粒子出力 | 0 | 4 | 0 | 10 |
| @Aul2Box_Physics2D.anm2 | 2D剛体 | 0 | 1 | 0 | 3 |
| @Aul2Box_PhysicsWorld.obj2 | 2D物理場 | 0 | 0 | 0 | 1 |
| @Aul2Box_PixelCloud.anm2 | 色取得 | 0 | 1 | 0 | 2 |
| @Aul2Box_PixelCloud.anm2 | 点群変形 | 0 | 3 | 0 | 5 |
| @Aul2Box_PixelCloud.anm2 | 3D点群 | 2 | 2 | 0 | 1 |
| @Aul2Box_PixelCloud.anm2 | モザイク画 | 0 | 1 | 0 | 2 |
| @Aul2Box_PixelCloud.anm2 | 画素3D展開 | 2 | 1 | 0 | 15 |
| @Aul2Box_Sim.obj2 | 10万粒子 | 0 | 0 | 0 | 3 |
| @Aul2Box_Sim.obj2 | 連結と群衆 | 0 | 0 | 0 | 5 |
| @Aul2Box_Sim.obj2 | 流体と波紋 | 0 | 1 | 0 | 4 |
| @Aul2Box_Sim.obj2 | 連続体MPM | 0 | 0 | 0 | 2 |
| @Aul2Box_Spectrum.obj2 | 棒スペクトル | 0 | 0 | 0 | 3 |
| @Aul2Box_Spectrum.obj2 | 音声ビジュアライザー | 0 | 0 | 0 | 14 |
| @Aul2Box_Spline.obj2 | 滑らか曲線 | 0 | 0 | 0 | 2 |
| @Aul2Box_Spline.obj2 | 3Dリボン | 0 | 1 | 0 | 4 |
| @Aul2Box_Spline.obj2 | 移動軌跡線 | 0 | 0 | 0 | 2 |
| @Aul2Box_Spline.obj2 | ベジェ軌道 | 0 | 0 | 0 | 1 |
| @Aul2Box_Spline.obj2 | Trackingライン | 0 | 3 | 0 | 5 |
| @Aul2Box_Spline.obj2 | ベジェ曲線エディタ | 0 | 1 | 0 | 1 |
| @Aul2Box_Spline.obj2 | パスと曲線 | 0 | 3 | 0 | 9 |
| @Aul2Box_Stylize.anm2 | ランダムフィルタ | 15 | 1 | 0 | 7 |
| @Aul2Box_Stylize.anm2 | 等高線 | 0 | 1 | 0 | 0 |
| @Aul2Box_Stylize.anm2 | 質感トゥーン | 0 | 2 | 0 | 0 |
| @Aul2Box_Stylize.anm2 | 低ポリ幾何 | 0 | 0 | 0 | 3 |
| @Aul2Box_Stylize.anm2 | アートスタイル | 0 | 2 | 0 | 0 |
| @Aul2Box_Stylize.anm2 | 前フレーム差 | 0 | 0 | 0 | 1 |
| @Aul2Box_Text.anm2 | 文字アニメーション | 0 | 1 | 0 | 0 |
| @Aul2Box_Text.anm2 | 文字組版 | 3 | 0 | 0 | 0 |
| @Aul2Box_Text.anm2 | TA空間場 | 4 | 7 | 0 | 3 |
| @Aul2Box_Text.anm2 | 切抜枠文字 | 4 | 3 | 0 | 1 |
| @Aul2Box_Text.anm2 | 文字統合 | 0 | 3 | 0 | 2 |
| @Aul2Box_Text3D.obj2 | 立体文字 | 0 | 0 | 0 | 4 |
| @Aul2Box_Text3D.obj2 | ネオン面取字 | 0 | 1 | 0 | 0 |
| @Aul2Box_Text3D.obj2 | パス文字 | 0 | 1 | 0 | 0 |
| @Aul2Box_Text3D.obj2 | 打鍵変換 | 0 | 4 | 0 | 1 |
| @Aul2Box_Text3D.obj2 | 自在文字配置 | 0 | 1 | 0 | 1 |
| @Aul2Box_Transition.scn2 | 多帯域切替 | 0 | 3 | 0 | 0 |
| @Aul2Box_Transition.scn2 | 網点ディザ切 | 0 | 3 | 0 | 0 |
| @Aul2Box_Transition.scn2 | シャッター切 | 0 | 3 | 0 | 0 |
| @Aul2Box_Transition.scn2 | 3D回転切替 | 0 | 3 | 0 | 0 |
| @Aul2Box_Transition.scn2 | モザイク切替 | 0 | 3 | 0 | 0 |
| @Aul2Box_Transition.scn2 | 波紋と閃光切 | 0 | 3 | 0 | 0 |
| @Aul2Box_Transition.scn2 | レンズスライド | 0 | 5 | 0 | 0 |
| @Aul2Box_Transition.scn2 | 複合トランジション | 2 | 31 | 0 | 3 |
| @Aul2Box_Utility.anm2 | 画面フィット | 0 | 1 | 0 | 2 |
| @Aul2Box_Utility.anm2 | XY微調整 | 0 | 0 | 0 | 1 |
| @Aul2Box_Utility.anm2 | 間引と素数 | 0 | 2 | 0 | 1 |
| @Aul2Box_Utility.anm2 | スロット切替 | 0 | 0 | 0 | 1 |
| @ExEdit_Plus.anm2 | 立方体(カメラ制御) | 0 | 0 | 0 | 1 |
| @ExEdit_Plus.anm2 | 球体(カメラ制御) | 0 | 0 | 0 | 1 |
| @ExEdit_Plus.anm2 | 砕け散る | 0 | 0 | 0 | 1 |
| @ExEdit_Plus.anm2 | 簡易変形 | 0 | 0 | 0 | 1 |
| @ExEdit_Plus.anm2 | 簡易変形(カメラ制御) | 0 | 0 | 0 | 1 |
| @ExEdit_Plus.anm2 | リール回転 | 0 | 2 | 0 | 2 |
| @ExEdit_Plus.anm2 | 万華鏡 | 1 | 0 | 0 | 1 |
| @ExEdit_Plus.anm2 | 円形配置 | 0 | 1 | 0 | 0 |
| @ExEdit_Plus.obj2 | 集中線 | 2 | 0 | 0 | 1 |
| @ExEdit_Plus.obj2 | 走査線 | 0 | 0 | 0 | 1 |
| @ExEdit_Plus.obj2 | レンズフレア | 5 | 1 | 0 | 7 |
| @ExEdit_Plus.obj2 | 雲 | 3 | 0 | 0 | 4 |
| @ExEdit_Plus.obj2 | 星 | 0 | 0 | 0 | 2 |
| @ExEdit_Plus.obj2 | 雪 | 0 | 1 | 0 | 1 |
| @ExEdit_Plus.obj2 | 雨 | 2 | 1 | 0 | 1 |
| @ExEdit_Plus.obj2 | ランダム小物配置(カメラ制御) | 2 | 3 | 0 | 3 |
| @ExEdit_Plus.obj2 | ライン(移動軌跡) | 0 | 0 | 0 | 2 |
| @ExEdit_Plus.obj2 | 扇型 | 2 | 0 | 0 | 0 |
| @ExEdit_Plus.obj2 | 多角形 | 0 | 1 | 0 | 2 |
| @ExEdit_Plus.obj2 | 周辺ボケ光量 | 5 | 0 | 0 | 1 |
| @ExEdit_Plus.obj2 | フレア | 2 | 0 | 0 | 6 |
| @ExEdit_Plus.obj2 | 水面 | 3 | 0 | 0 | 2 |
| @ExEdit_Plus.scn2 | 発光 | 1 | 1 | 0 | 1 |
| @ExEdit_Plus.scn2 | レンズブラー | 0 | 1 | 0 | 1 |
| @ExEdit_Plus.scn2 | ドア | 0 | 0 | 0 | 2 |
| @ExEdit_Plus.scn2 | 起き上がる | 0 | 2 | 0 | 0 |
| @ExEdit_Plus.scn2 | リール回転(シーン) | 0 | 7 | 0 | 2 |
| @ExEdit_Plus.scn2 | 図形ワイプ | 0 | 2 | 0 | 0 |
| @ExEdit_Plus.scn2 | 図形で隠す | 2 | 2 | 0 | 0 |
| @ExEdit_Plus.scn2 | 図形で隠す(放射) | 2 | 2 | 0 | 0 |
| @ExEdit_Plus.scn2 | 砕け散る(シーン) | 0 | 0 | 0 | 1 |
| @ExEdit_Plus.scn2 | ページめくり | 2 | 0 | 0 | 3 |
| PerfOpt_ProfilerHUD.anm2 | PerfOpt_ProfilerHUD | 1 | 3 | 0 | 0 |
| TextVec_Motion.obj2 | TextVec_Motion | 0 | 0 | 0 | 1 |
| aul2box.lua | native | 0 | 0 | 0 | 1 |
| aul2box.lua | bus | 0 | 1 | 0 | 1 |
| aul2box.lua | native2d | 12 | 14 | 0 | 28 |

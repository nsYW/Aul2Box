# Aul2Box API 레퍼런스 (LuaJIT / C++20 / HLSL 5.0 / C++ Bus SDK)

## Tier 1: 권장 기본 진입점 (`aul2.wrap(obj)` 비침습적 확장 · 제로 락인)

서드파티 스크립트는 `Script/aul2_sdk.lua`를 우선 권장합니다. 단 두 줄로 Aul2Box 기능을 AviUtl2 기본 `obj.*`에 자연스럽게 통합하며, Aul2Box가 없는 환경에서도 기본 `obj`와 결정론적 Lua 연산으로 자동 폴백합니다(**Zero Lock-In**):

```lua
local ok, aul2 = pcall(require, "aul2_sdk")
local obj = ok and aul2.wrap(obj) or obj
-- 선택적 투명 가속: local obj = ok and aul2.wrap(obj, { accelerate = true }) or obj

if obj.blur then
    obj:blur(24)
    obj:glow({ intensity = 1.2, radius = 20 })
else
    obj.effect("ぼかし", "範囲", 24)
end
```

- **`obj:`에 바인딩되는 메서드**(기존 `obj.draw` / `obj.effect` / `obj.ox` 읽기·쓰기는 그대로 유지되며 `aul2.unwrap(obj)`로 원본 호스트 객체를 되찾을 수 있습니다):
  - **고속 GPU 필터·통계**: `obj:blur(radius[, opts])` · `obj:glow([opts])` · `obj:outline([opts])` · `obj:chromakey([opts])` · `obj:noise([opts])` · `obj:resize([opts])` · `obj:stats([alpha_threshold])`
  - **제로 GC 쿼드 일괄 그리기**: `obj:quads([capacity])` (`:add` / `:add_rect` / `:flush`)
  - **통합 3D 씬(편집 시점 동기화 포함)·조명·투영**: `obj:camera()` · `obj:light([slot])` · `obj:project(wx, wy, wz[, cam])`
  - **공유 오디오 레벨·BPM**: `obj:audio_level([band, source, layer])` · `obj:bpm([source, layer])`
  - **동일 프레임 제로 카피 공유·핑퐁 버퍼**: `obj:publish(slot[, src])` · `obj:read(slot[, dst])` · `obj:pingpong([buf_a, buf_b])`
- **선택적 `{ accelerate = true }`**: 표준 `obj.effect("ぼかし" / "発光" / "縁取り" / "クロマキー" / "ノイズ", ...)` 호출을 조건 일치 시 네이티브 고속 GPU 경로로 투명 전환하고(미지원 옵션은 호스트로 안전 폴백), 편집 카메라 모드의 `obj.getoption("camera_param")`도 동기화합니다.
- **결정론적 수학 및 공유 엔진 퍼사드**:
  - `aul2.math`: `clamp` · `lerp` · `smoothstep` · `rand01` · `ease` · `bezier_lut` · `fbm3` · `quat`
  - `aul2.engine`: `path` · `field93` · `cloner` · `mask` · `vector` · `warp_core` · `fluid_field` · `track` · `time_delay` · `mod` · `scene3d`

---

## Tier 2: 공용 유틸리티 (`B.common` 24개 함수 + 단축 12개 그룹)

세밀한 알고리즘·셰이더 제어가 필요할 때는 `local B = require("aul2box")`를 사용합니다. `B.common`에서 자주 쓰는 함수 24개를, `B.api`에서 48개 그룹의 작업을 선택할 수 있습니다. 12개 그룹은 `B`에서 바로 호출할 수 있습니다. 기존 Lua 함수와 네이티브 등록 항목 **340**개도 그대로 사용할 수 있습니다.

한 번 그릴 때는 `obj.draw(...)`, 가벼운 효과에는 `obj.effect(...)`를 사용합니다. 일괄 처리에는 `local B = require("aul2box")` 다음에 `local obj = B.bind(obj)`를 씁니다. 두 호스트 함수는 그대로 유지되며 여러 면의 `drawpoly`와 샘플링 설정을 처리합니다. `B.unbind(obj)`로 원래 개체를 가져옵니다. 일부만 기록된 경우 중복 그리기를 막기 위해 오류가 발생합니다.

여섯 개의 `vm_*` 함수는 C++20으로 구현되었으며 실행 시 AVX2 또는 SSE2를 선택합니다. 호스트가 Lua를 실행하고 라이브러리를 불러올 때 JIT 설정은 유지됩니다. 이징 일괄 계산에는 `B.motion("batch", ...)`를 사용합니다. `B.render.effect(obj, name, ...)`는 발광과 넓은 흐림에 사용합니다. 흐림 범위가 16 이상이면 네이티브 처리를 시도합니다. 중심을 옮긴 방사형 흐림은 범위가 40 이상이고 이미지 크기 조건을 만족해야 합니다.

카메라가 켜지면 Mesh3D가 단일 개체의 `obj.draw`와 텍스처 또는 정점 색을 쓰는 `obj.drawpoly`를 처리합니다. 빌보드 모드 1은 수평 회전, 2는 수평과 수직 회전, 3은 모든 카메라 회전을 상쇄합니다. 이미지 한 장, 삼각형 또는 사각형 한 개에 화면 합성 모드 13개를 지원합니다. 여러 도형의 특수 합성은 정면을 향한 평면, 겹치지 않는 타일, 깊이가 서로 다른 독립 묶음을 지원합니다. 깊이가 다른 묶음은 삼각형 128개 또는 사각형 64개까지 처리합니다. 투영 범위가 겹치지 않는 삼각형은 한 번에 그리고 나머지는 GPU가 픽셀마다 정렬합니다. 카메라를 회전해도 같은 평면에 놓인 일반 미디어는 레이어 번호가 클수록 앞에 그립니다. 같은 레이어에서는 나중에 그린 이미지가 앞에 옵니다. 깊이가 다르면 더 가까운 이미지가 앞에 옵니다. 중첩 그룹에서 분할된 이미지의 순서를 확정할 수 없으면 호스트가 처리합니다. 같은 평면에서 겹치는 부분의 색상은 호스트와 다를 수 있습니다.

각 예제는 이미지 효과에서 개별적으로 사용할 수 있습니다. 가우스 반경은 픽셀 단위의 표준 편차입니다. 방향 흐림에는 각도와 픽셀 길이를, 소용돌이에는 회전 각도와 이미지 높이의 절반을 기준으로 한 반경 비율을 지정합니다. 강도가 0이면 원본을 유지합니다.

```lua
local B = require("aul2box")
B.blur("gaussian", {radius=20})
B.blur("motion", {angle=45, length=50})
B.warp("vortex", {strength=80})
```

이미지와 레이어는 캐시 이름, 너비, 높이를 반환하며 실패하면 `nil`을 반환합니다. 레이어 번호는 1부터 시작합니다. 추가 효과를 적용하기 전의 현재 프레임을 읽습니다. 여러 이미지를 동시에 사용할 때는 서로 다른 캐시 이름을 지정하세요.

```lua
local B = require("aul2box")
local texture, w, h = B.source("layer", 3, "tone")
local image = B.source("image", "D:/texture.png", "paper")
if texture then
    B.composite("laplacian", "object", "object", texture, {})
end
```

아래 모듈 이름으로 `capabilities`는 기능을, `status`는 제출 토큰의 상태를 조회합니다. `clear`는 선택한 모듈의 `clear_cache`만 호출합니다. 모듈이나 메서드가 없으면 `nil`과 이유를 반환합니다. 잘못된 작업 이름은 오류를 발생시킵니다. 네이티브 작업은 인수 순서와 여러 반환값을 유지합니다. `prepare_*`는 요청만 준비합니다.

`core` · `gfx` · `audio` · `mesh3d` · `particlefx` · `smartfx` · `perfopt` · `colorio` · `compkit` · `textvec`

```lua
local B = require("aul2box")
local caps, err = B.api.module("capabilities", "gfx")
local r, g, b = B.color("from_hex", 0xff8040)
local t = B.common.saturate(0.5)
local u = B.motion("preset", 3, t, 0, 1, 1)
```

<details>
<summary>Tier 3: 고급 전체 카탈로그 (<code>B.common</code> 24 + <code>B.api</code> 48개 그룹 / 네이티브 340개 익스포트)</summary>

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

## 기존 참조 번호

> 아래 색인은 v1.0.0의 번호를 유지합니다. RC4의 스크립트 파일 2개, 메뉴 7개 및 네이티브 함수 2개 추가 사항은 [이전 안내서(중국어)](../zh-CN/CLASSIC_COMPATIBILITY.md)를 참고하세요.

> [English](../en/API_REFERENCE.md) | [简体中文](../zh-CN/API_REFERENCE.md) | [日本語](../ja/API_REFERENCE.md) | **한국어** | [README로 돌아가기](../../README.ko.md) | [사용자 매뉴얼](USER_MANUAL.md) | [Script2 제작 가이드](SCRIPT_AUTHORING_GUIDE.md) | [GitHub](https://github.com/nsYW/Aul2Box)
>
> **Aul2Box(`_Aul2Box_AviUtl2`)**가 제공하는 4대 개발자 인터페이스의 완전 레퍼런스입니다. 모든 함수명 · 인자 · 반환값 · 셰이더 레이아웃 · C ABI 심볼은 실제 소스 코드와 라이브 바이너리에서 직접 검증되었습니다.
> 1. **`Script/aul2box.lua`**(`local B = require("aul2box")`): **25개 섹션 · 271개 최상위 심볼**(`B.opt` / `B.pga` / `B.mpm` / `B.bus` / `B.caps` / `B.harmony` / `B.utf8` / `B.time` / `B.poly` 및 신규 2D 수학 · 베지에 · SDF · 분광 혼색 · 레이아웃 · 네이티브 연동 `B.vec2` / `B.mat2d` / `B.mat3` / `B.aabb2`·`B.obb2`·`B.rect` / `B.bezier2` / `B.hobby_curve` / `B.sdf` / `B.mixbox` / `B.oklch_gamut_clip` / `B.blend2d` / `B.layout2d` / `B.geom2d_extra` / `B.phys2d`)
> 2. **`Script/aul2box_core.mod2`**(`obj.module("aul2box_core")`): C++20 / AVX2 네이티브 익스포트 전체 **221**개 함수
> 3. **`Script/@Aul2Box_Shader.anm2`**: `--hidemenu` 전체 **12섹션 / 73개 HLSL 5.0 셰이더**(신규 `@SDF_IQ2D` 6개 포함) 및 `cbuffer constant0` float별 레이아웃
> 4. **9종 네이티브 `.aux2` 플러그인**: `obj.module(...)` 전체 **97**개 Lua 브리지 · `::Dispatch` 제로 카피 호출 · **`NativeSrc/PublicSDK/aul2box_bus.hpp` v2.0** 및 **`d3d11_state_guard.hpp`**

---

## 목차

- [Section 1 — `local B = require("aul2box")` LuaJIT 2.1 통합 코어 라이브러리](#section-1--local-b--requireaul2box-luajit-21-통합-코어-라이브러리)
  - [1.1 안전 로더 패턴 · 버전 상수 · 지연 네이티브 브리지](#11-안전-로더-패턴--버전-상수--지연-네이티브-브리지)
  - [1.2 NaN 안전 스칼라 수학 · 보간 · 32비트 비트 연산](#12-nan-안전-스칼라-수학--보간--32비트-비트-연산)
  - [1.3 3D 벡터 · 쿼터니언 · 듀얼 쿼터니언 · 자동 미분 듀얼 수](#13-3d-벡터--쿼터니언--듀얼-쿼터니언--자동-미분-듀얼-수)
  - [1.4 색채 과학 · 물리 셰이딩 · 톤매핑 · 3D LUT](#14-색채-과학--물리-셰이딩--톤매핑--3d-lut)
  - [1.5 해시 · 카운터형 PRNG · 저불일치 수열 · 프로시저럴 노이즈](#15-해시--카운터형-prng--저불일치-수열--프로시저럴-노이즈)
  - [1.6 해석적 이징 · 스플라인 · IK · 필터](#16-해석적-이징--스플라인--ik--필터)
  - [1.7 고급 기하 · 모션 제어 · 연속체 물리(`B.pga` / `B.bishop_frame` / `B.nurbs` / `B.clothoid` / `B.spring` / `B.mpm`)](#17-고급-기하--모션-제어--연속체-물리bpga--bbishop_frame--bnurbs--bclothoid--bspring--bmpm)
  - [1.8 고수준 GPU 셰이더 파이프라인(`@Aul2Box_Shader` 래퍼)](#18-고수준-gpu-셰이더-파이프라인aul2box_shader-래퍼)
  - [1.9 제로 GC 최적화 · 메모리 풀 · 프로파일러(`B.opt`)](#19-제로-gc-최적화--메모리-풀--프로파일러bopt)
  - [1.10 레이어 간 통신 버스(`B.bus`) 및 네이티브 기능 탐지(`B.caps` / `B.has_plugin`)](#110-레이어-간-통신-버스bbus-및-네이티브-기능-탐지bcaps--bhas_plugin)
  - [1.11 배색 조화(`B.harmony`) · UTF-8 CJK(`B.utf8`) · 시간 제어(`B.time`) · 강건 2D 다각형(`B.poly`)](#111-배색-조화bharmony--utf-8-cjkbutf8--시간-제어btime--강건-2d-다각형bpoly)
  - [1.12 2D 수학 · 베지에 · IQ SDF · 분광 혼색 · 자동 레이아웃 · 확장 2D 기하 및 네이티브 연동](#112-2d-수학--베지에--iq-sdf--분광-혼색--자동-레이아웃--확장-2d-기하-및-네이티브-연동)
- [Section 2 — `obj.module("aul2box_core")` 전체 221개 C++20/AVX2 네이티브 함수](#section-2--objmoduleaul2box_core-전체-221개-c20avx2-네이티브-함수)
- [Section 3 — `@Aul2Box_Shader.anm2` 전체 73개 HLSL 5.0 셰이더 명세](#section-3--aul2box_shaderanm2-전체-73개-hlsl-50-셰이더-명세)
- [Section 4 — 9종 `.aux2` Lua 브리지(97개 익스포트), `aul2box_bus.hpp` v2.0 및 `D3D11StateGuard`](#section-4--9종-aux2-lua-브리지97개-익스포트-aul2box_bushpp-v20-및-d3d11stateguard)

---

## Section 1 — `local B = require("aul2box")` LuaJIT 2.1 통합 코어 라이브러리

### 1.1 안전 로더 패턴 · 버전 상수 · 지연 네이티브 브리지

AviUtl2는 1단계 하위 폴더(예: `Script\[MyPack]\`)의 스크립트를 실행할 때 `package.path`를 해당 폴더 기준으로 설정하므로, `Script\` 루트의 `aul2box.lua`를 안정적으로 불러오려면 아래 폴백 로더를 권장합니다.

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

#### 환경 상수 및 기능 플래그

| 심볼 | 타입 | 설명 |
|---|---|---|
| `B._VERSION` / `B._NAME` / `B._TARGET` | `string` | `"1.0.0-au2"` / `"aul2box"` / `"AviUtl2"` |
| `B._HAS_JIT` / `_HAS_FFI` / `_HAS_BIT` | `boolean` | LuaJIT 2.1, `ffi`, `bit` 사용 가능 여부 |
| `B._HAS_TABLE_NEW` / `_HAS_TABLE_CLEAR` / `_HAS_STRING_BUFFER` | `boolean` | `table.new`, `table.clear`, `string.buffer` 지원 여부 |
| `B._HAS_JIT_UTIL` / `_HAS_JIT_PROFILE` | `boolean` | `jit.util`, `jit.profile` 지원 여부 |
| `B.raw_type(v)` | `function` | 캐시된 원본 `type` 함수 참조(JIT 인라인 최적화에 유리) |

#### 지연 네이티브 모듈 브리지

| 시그니처 | 반환값 | 설명 |
|---|---|---|
| `B.core()` / `B.native()` | `table \| nil` | `obj.module("aul2box_core")`를 최초 호출 시 지연 바인딩 및 캐시(`B.native`는 별칭) |
| `B.gpu_native()` | `table \| nil` | `obj.module("GfxCore_GPU")` 지연 바인딩 |
| `B.audio_native()` | `table \| nil` | `obj.module("AudioKit_Bridge")` 지연 바인딩 |
| `B.reset_core_probe()` | `nil` | `aul2box_core` / `GfxCore_GPU` / `AudioKit_Bridge` / `B.caps` 탐지 캐시 초기화 |
| `B.soundregister(path, layer, frame, length)` | `boolean \| nil` | `AudioKit_Bridge.soundregister`를 통해 타임라인에 Undo 지원 오디오 오브젝트 안전 삽입 |
| `B.has_core()` / `B.has_native()` | `boolean` | `aul2box_core.mod2` 준비 여부 |
| `B.has_gpu_native()` / `B.has_audio_native()` | `boolean` | `GfxCore.aux2` / `AudioKit.aux2` 준비 여부 |
| `B.has_shader()` | `boolean` | 호스트의 `obj.pixelshader` 제공 여부 |

---

### 1.2 NaN 안전 스칼라 수학 · 보간 · 32비트 비트 연산

> **NaN 안전 보장**: LuaJIT의 `math.min` / `math.max` 및 일반 `<`/`>` 비교는 `NaN`을 통과시킵니다. `aul2box.lua`는 전 구간에서 IEEE-754 **부정 비교**(`not (x >= lo)` 등)를 적용해 모든 `NaN` / `±Inf` / `nil`을 안전한 유한 기본값으로 접어 넣습니다.

| 시그니처 | 반환값 | 설명 |
|---|---|---|
| `B.min(a, b, ...)` / `B.min_safe(a, b, ...)` | `number` | NaN 무시 최솟값(2인자 빠른 경로 + 가변 인자) |
| `B.max(a, b, ...)` / `B.max_safe(a, b, ...)` | `number` | NaN 무시 최댓값 |
| `B.clamp(x, lo, hi)` / `B.clamp_safe(x, lo, hi)` | `number` | NaN 안전 클램프 `[lo, hi]`(`x`가 NaN이면 `lo`, 역전 구간 자동 교환) |
| `B.saturate(x)` / `B.saturate_safe(x)` | `number` | NaN 안전 `[0.0, 1.0]` 클램프 |
| `B.is_finite(x)` | `boolean` | 유한 실수일 때만 `true` |
| `B.safe_num(x, default)` | `number` | 유한하면 `x`, 아니면 `default or 0.0` |
| `B.fast_div(a, b, default)` | `number` | 0 나눗셈 및 비유한 결과 보호 나눗셈 |
| `B.in_bounds(x, y, w, h)` / `B.in_bounds1(x, y, w, h)` | `boolean` | 0-based `0 <= x < w` / 1-based `1 <= x <= w` 범위 검사(NaN은 `false`) |
| `B.lerp(a, b, t)` | `number` | 선형 보간(`t`가 NaN이면 `a`) |
| `B.smoothstep(edge0, edge1, x)` | `number` | 3차 에르미트 $3t^2 - 2t^3$(1인자 호출 지원) |
| `B.smootherstep(edge0, edge1, x)` | `number` | Perlin 5차 $C^2$ 계단 함수 $6t^5 - 15t^4 + 10t^3$ |
| `B.cbrt(x)` | `number` | 음수 지원 세제곱근(Oklab 변환 필수) |
| `B.fma_horner(x, c0, c1, ...)` | `number` | Horner 다항식 평가(가변 인자 또는 계수 테이블) |
| `B.band` / `B.bor` / `B.bxor` / `B.bnot` | `integer` | 32비트 비트 연산(`bit.*` 우선, 미지원 시 순수 Lua 폴백) |
| `B.lshift` / `B.rshift` / `B.arshift` / `B.tobit` / `B.shift(a, n)` | `integer` | 논리 좌/우 시프트, 산술 우 시프트, 32비트 부호 절단, 양방향 시프트 |

---

### 1.3 3D 벡터 · 쿼터니언 · 듀얼 쿼터니언 · 자동 미분 듀얼 수

#### 무할당 다중 반환 스칼라 연산(핫 루프 제로 GC)

| 시그니처 | 반환값 | 설명 |
|---|---|---|
| `B.vec3_add` / `vec3_sub(ax,ay,az, bx,by,bz)` | `x, y, z` | 3D 벡터 덧셈 / 뺄셈 |
| `B.vec3_scale(ax,ay,az, s)` / `vec3_dot(a..., b...)` | `x, y, z` / `number` | 스칼라 곱 / 내적 |
| `B.vec3_cross(ax,ay,az, bx,by,bz)` | `x, y, z` | 외적 |
| `B.vec3_len_sq` / `vec3_len` / `vec3_normalize(ax,ay,az)` | `number` / `nx,ny,nz` | 길이 제곱 / 길이 / 영벡터 안전 정규화 |
| `B.vec3_lerp(a..., b..., t)` / `vec3_reflect(i..., n...)` | `x, y, z` | 선형 보간 / 반사 벡터 $I - 2(I\cdot N)N$ |
| `B.quat_identity()` / `quat_normalize` / `quat_conj` / `quat_mul` | `w, x, y, z` | 항등 · 정규화 · 켤레 · Hamilton 곱 |
| `B.quat_from_euler_zyx(rx, ry, rz)` / `_rad` / `_deg` | `w, x, y, z` | ZYX 오일러각 → 쿼터니언(`_deg`는 AviUtl2 `rx/ry/rz` 일치) |
| `B.quat_to_euler_zyx(w, x, y, z)` / `_rad` / `_deg` | `rx, ry, rz` | 쿼터니언 → ZYX 오일러각(짐벌락 보호) |
| `B.quat_from_axis_angle(ax, ay, az, rad)` / `quat_rotate(w,qx,qy,qz, vx,vy,vz)` | `w,x,y,z` / `rx,ry,rz` | 축-각 변환 / 3D 벡터 회전 |
| `B.quat_slerp(q1..., q2..., t)` / `quat_shortest_arc(a..., b...)` | `w, x, y, z` | 최단 경로 SLERP / 두 벡터 최단 회전호 |
| `B.rodrigues_rotate(vx,vy,vz, nx,ny,nz, rad)` | `rx, ry, rz` | Rodrigues 축-각 회전 |

#### 객체 지향 래퍼: `B.Quat` · `B.DualQuat` · `B.Dual`

- **`B.quat(w, x, y, z)` / `B.Quat`**: `Quat.from_axis_angle`, `Quat.from_euler`, `Quat.slerp`, `*` 연산자, `:norm()`, `:normalize()`, `:conj()`, `:rotate_vec(vx,vy,vz)`, `:log()`, `:exp()`.
- **`B.dual_quat(qr, qd)` / `B.DualQuat`**: `DualQuat.from_rt(qr, tx, ty, tz)`, `DualQuat.blend(dqs, weights)`, `DualQuat.sclerp(a, b, t)`, `:normalize()`, `:translation()`, `:transform_point(px, py, pz)`.
- **`B.dual(v, d)` / `B.Dual`**(전진 모드 자동 미분 $v + d\varepsilon$): `+`, `-`, 단항 `-`, `*`, `/`, `^` 및 `Dual.sin` / `cos` / `tan` / `exp` / `log` / `sqrt` / `abs` / `smoothstep`.

---

### 1.4 색채 과학 · 물리 셰이딩 · 톤매핑 · 3D LUT

| 시그니처 | 반환값 | 설명 |
|---|---|---|
| `B.srgb_to_linear(r[, g, b])` / `B.linear_to_srgb(r[, g, b])` | `1 or 3 numbers` | IEC 61966-2-1 sRGB ↔ 선형 변환(스칼라/RGB 겸용) |
| `B.linear_rgb_to_oklab` / `B.oklab_to_linear_rgb` | `L,a,b` / `lr,lg,lb` | 선형 Rec.709 ↔ Oklab |
| `B.rgb_to_oklab` / `B.oklab_to_rgb` | `L,a,b` / `r,g,b` | sRGB `[0,1]` ↔ Oklab |
| `B.rgb_to_oklch` / `B.oklch_to_rgb` | `L,C,h_rad` / `r,g,b` | sRGB `[0,1]` ↔ Oklch(`h`는 라디안) |
| `B.oklab_lerp` / `B.lerp_oklab(r1,g1,b1, r2,g2,b2, t)` | `r, g, b` | Oklab 지각 균등 색상 보간 |
| `B.oklab_delta_e(r1,g1,b1, r2,g2,b2)` | `number` | Oklab 유클리드 색차 $\Delta E$ |
| `B.rgb_to_jzazbz(r,g,b[, ref_nits=203])` / `B.jzazbz_to_rgb(...)` | `Jz,az,bz` / `r,g,b` | HDR 지각 균등 색공간 JzAzBz |
| `B.ciede2000(L1,a1,b1, L2,a2,b2)` | `number` | 정밀 CIE $\Delta E_{00}$ 색차 |
| `B.blackbody_rgb(kelvin)` | `r, g, b` | 물리 흑체 복사 색온도(1000 K – 40000 K) |
| `B.ggx_brdf(nx,ny,nz, vx,vy,vz, lx,ly,lz, rough, metallic, f0r,f0g,f0b)` | `r, g, b` | 등방성 GGX Cook-Torrance PBR 셰이딩 |
| `B.aces_filmic(r, g, b)` | `r, g, b` | Narkowicz ACES Filmic 톤맵 |
| `B.tonemap_agx(r, g, b[, punchy])` | `r, g, b` | AgX 시네마 톤맵(`punchy=true` 시 강한 대비) |
| `B.tonemap_pbr_neutral(r, g, b)` | `r, g, b` | 공식 **Khronos PBR Neutral (2024-05)** 톤맵 |
| `B.hex_to_rgb(col)` / `B.rgb_to_hex(r, g, b)` | `r,g,b [0,1]` / `0xRRGGBB` | 24비트 16진 색상 ↔ `[0,1]` RGB |
| `B.rgb_from_int(col)` / `B.rgb_to_int(r, g, b)` | `r,g,b [0,255]` / `0xRRGGBB` | 24비트 정수색 ↔ 8비트 채널 |
| `B.parse_cube_lut(filepath)` | `lut_tbl \| nil` | Adobe `.cube` 3D LUT 파서(`{ size = N, data = {...} }`) |
| `B.make_procedural_lut(size, preset)` | `lut_tbl` | 프로시저럴 3D LUT 생성(`"teal_orange"`, `"kodak2383"`, `"cyberpunk"` 등) |
| `B.upload_lut3d_cache(lut, cache_name)` | `ok, N` | `(N*N) × N` 2D 스트립으로 `cache:...` 업로드 |
| `B.apply_lut3d(target, src, lut_cache, opts)` | `boolean` | `lut3d_tetra@CinematicPost@Aul2Box_Shader` 사면체 보간 적용 |

---

### 1.5 해시 · 카운터형 PRNG · 저불일치 수열 · 프로시저럴 노이즈

| 시그니처 | 반환값 | 설명 |
|---|---|---|
| `B.hash_u32(x)` / `B.hash2(x, y[, seed])` / `B.hash3(x, y, z[, seed])` | `uint32` | 무상태 32비트 애벌랜치 해시 |
| `B.rand01(seed, id, frame)` | `[0, 1)` | 타임라인 임의 점프에도 결정론적인 무상태 난수 |
| `B.philox4x32(c0, c1, c2, c3, k0, k1)` | `r0,r1,r2,r3` | 카운터 기반 Philox4×32-10 난수 |
| `B.pcg32_new(seed, seq)` / `pcg32_next(st)` / `pcg32_float(st)` | `state` / `u32` / `[0,1)` | PCG32 스트림 난수 |
| `B.ign(x, y[, frame])` / `B.r2_seq(n)` | `[0,1)` / `u, v` | Interleaved Gradient Noise / Roberts 2D 저불일치 $R_2$ 수열 |
| `B.simplex2` / `simplex2_grad` / `simplex3` / `simplex3_grad` | `val[, dx,dy[,dz]]` | 2D / 3D Simplex 노이즈 및 해석적 기울기 |
| `B.simplex2s_2d(x,y[,seed])` / `simplex2s_3d(x,y,z[,seed])` | `val, dx, dy[, dz]` | OpenSimplex2S(`aul2box_core` 존재 시 AVX2 자동 위임) |
| `B.curl2` / `B.curl3` / `B.curl_2d` / `B.curl_3d` | `vx, vy[, vz]` | 무발산 2D / 3D Curl 난류장 |
| `B.fbm2` / `B.fbm3` / `B.ridged2` / `B.ridged3` / `B.domain_warp2` | `number` | fBm · Ridged 다중 프랙털 · 2차 도메인 워프 |
| `B.worley2(x, y[, jitter])` | `f1, f2` | 2D Worley 셀 거리 노이즈 |

---

### 1.6 해석적 이징 · 스플라인 · IK · 필터

| 시그니처 / 테이블 | 반환값 | 설명 |
|---|---|---|
| `B.ease(id, t, b, c, d[, s, a, p, table_mode])` | `number` | 통합 이징 진입점(`id`: 이름 또는 `1..41`, `table_mode`: `"detarame"` 기본 / `"original"`) |
| `B.motion_ease(obj, t, mode, id, slot, x1, y1, x2, y2)` | `number` | 모드 `1`에는 번호가 있는 항목이 51개 있습니다. `00`은 끝까지 유지, `01`은 선형, `02–50`은 비선형 곡선 49개입니다. 모드 `2`는 공유 슬롯, `3`은 사용자 지정 베지어 제어점을 사용합니다. |
| `B.easing` | `table` | 번호가 있는 이징 41개와 이름으로 지정하는 항목 7개입니다. `spring`은 `outSpring`, `poleZero`는 `secondOrder`의 별칭입니다. |
| `B.ft_detarame` / `B.ft_original` | `table[1..41]` | 커뮤니티 표준 번호 테이블 2종 |
| `B.centripetal_catmull_rom(t, p0x..p3z[, alpha=0.5])` / `B.catmull_rom_eval(p0..p3, u[, alpha])` | `x, y, z` | 구심 Catmull-Rom 3D 스플라인(첨점·자기교차 방지) |
| `B.bezier3_eval` / `B.bezier3_deriv` / `B.bezier3_arc_length` / `B.bezier3_invert_arc_length` | `number` | 3차 베지에 평가 · 도함수 · 5점 Gauss-Legendre 호장 적분 및 역산 |
| `B.arc_length_integrate` / `B.arc_length_table` / `B.arc_length_eval` | `number` / `tbl` / `x,y,z` | 임의 매개변수 곡선의 등호장 테이블 구축 및 샘플링 |
| `B.one_euro_new(f_min, beta, d_cutoff, x0)` / `B.one_euro_step(st, x, dt)` | `state` / `number` | Casiez 2012 적응형 로우패스 One-Euro 필터 |
| `B.fabrik_solve(joints, target[, iters, tol, pole])` | `joints_out` | 3D FABRIK 역운동학(`aul2box_core.fabrik_solve` 자동 위임) |

---

### 1.7 고급 기하 · 모션 제어 · 연속체 물리(`B.pga` / `B.bishop_frame` / `B.nurbs` / `B.clothoid` / `B.spring` / `B.mpm`)

#### A. 3D 사영 기하 대수 $R_{3,0,1}$ 모터(`B.pga`)

| 시그니처 | 반환값 | 설명 |
|---|---|---|
| `B.pga.new(s, e23, e31, e12, e01, e02, e03, e0123)` / `B.pga.identity()` | `Motor` | 8성분 강체 모터 생성(`m1 * m2` 연산자 지원) |
| `B.pga.from_trs(tx,ty,tz, a,b,c[, d])` / `B.pga.from_axis_angle_trans(...)` | `Motor` | 이동+회전(7인자 쿼터니언 / 6인자 오일러 도 / 3인자 평행이동) |
| `B.pga.mul` / `rev` / `dual` / `norm` / `normalize` | `Motor` | 기하 곱 · 역전 · 쌍대 · Study 엄밀 정규화 |
| `B.pga.to_quat_trans` / `to_mat4` / `to_array` / `from_array` | 각종 | 쿼터니언+이동 · 16요소 행우선 행렬 · 8요소 배열 상호 변환 |
| `B.pga.transform_point(m, px,py,pz)` / `transform_dir(m, vx,vy,vz)` | `x, y, z` | 18-FLOP 샌드위치 곱 점 변환 / 방향 회전 |
| `B.pga.exp` / `log` / `sclerp(m0, m1, t)` / `karcher_mean(motors, weights)` | `Motor` / `bivec` | 특이점 없는 해석적 exp/log · 이중불변 나선 보간 ScLERP · $SE(3)$ 리만 평균 |

#### B. Bishop RMF · 유리 NURBS · Clothoid · AE 물리 스프링 · 범용 기하

| 시그니처 | 반환값 | 설명 |
|---|---|---|
| `B.rmf_double_reflection(...)` / `B.bishop_frame(pts[, closed, init_up])` / `B.rmf_frames(pts[, init_up])` | `frames[1..N]` | Wang (2008) 이중 반사 $O(h^4)$ 무비틀림 프레임(폐곡선 홀로노미 보정, 원소 `{t, r, s}`) |
| `B.nurbs.new` / `:eval(u)` / `:deriv1(u)` / `:deriv2(u)` / `:build_arclen(segs)` / `lut:arc_to_u(s)` | `NurbsCurve` 등 | 유리 B-스플라인 및 5점 GL 등호장 역산(정밀도 $10^{-8} L$) |
| `B.clothoid.fresnel_cs(x)` / `fit_g1(...)` / `eval(seg, s)` | `C,S` / `seg` / `x,y,th,k` | Bertolazzi-Frego $G^1$ 오일러 나선 |
| `B.spring.step(y,v,target,dt,freq,zeta,r[,tv])` / `B.spring.unit_step(u,freq,zeta,r[,smooth_end])` | `y,v` / `number` | 임의 $dt>0$에서 무조건 안정인 2×2 행렬 지수 2차 스프링 |
| `B.dynamics2_new` / `B.dynamics2_step`(별칭 `B.spring.pole_zero_step`) / `B.spring_eval` | `state` / `y,v` | 스트림 2차 동역학 필터 / 각주파수 스프링 |
| `B.cubic_bezier_solve_x` / `B.spring.bezier_eval_vel`(별칭 `B.cubic_bezier`) / `B.cubic_bezier_ease` / `B.spring.ae_influence_to_bezier(...)` | `u` / `y,dy` / `x1..y2` | Newton-Raphson 베지에 속도 평가 및 AE 키프레임 Influence 변환 |
| `B.taubin_smooth` / `B.conformal.mobius_from_3pts` / `B.sdf.smin_cubic` / `B.sdf.bezier` / `B.fibonacci_sphere` | 각종 | 무수축 평활 · 뫼비우스 3점 결정 · 부드러운 SDF · 황금각 구면 |
| `B.solve_homography_dlt` / `B.homography_apply` / `B.SpatialHashGrid.new` / `B.morton3d` / `B.clip_polygon_halfplane` / `B.polygon_moments` / `B.earcut` | 각종 | DLT 호모그래피 · 공간 해시 · 30비트 Morton · 다각형 관성 모멘트 · Earcut 삼각분할 |
| `B.is_prime` / `B.prime_nth` / `B.prime_count` / `B.primes_upto` | 각종 | 결정론 Miller-Rabin 소수 판정 및 Wheel-30 체 |

#### C. 2D MLS-MPM 4재질 연속체(`B.mpm`) 및 PDE · 위상 래퍼

| 시그니처 / 상수 | 반환값 | 설명 |
|---|---|---|
| `B.mpm.MAT_LIQUID` / `MAT_JELLY` / `MAT_SNOW` / `MAT_SAND` | `0 / 1 / 2 / 3` | 액체 / 젤리 / 눈 / 모래 4종 물성 상수 |
| `B.mpm.available()` / `create(grid_res, max_p)` / `clear(h)` / `destroy(h)` / `info(h)` | 각종 | 수명 주기 관리(`grid_res ∈ [16,256]`, `max_p ∈ [64,200000]`) |
| `B.mpm.add_rect(h, x0,y0,x1,y1, mat, r,g,b, vx,vy, spacing)` / `add_image(h, data, w,h, mat, stride, vx,vy)` | `int` | 직사각형 또는 RGBA 이미지에서 입자 생성(0..255 바이트 색을 직접 넘기려면 `B.core().mpm_add_rect` 사용) |
| `B.mpm.step(...)` / `render(h, dst, w,h, radius)` | `boolean` | 주기 스냅샷 기반 결정론 스텝 및 RGBA 소프트 래스터라이징 |
| `B.geodesic_heat` / `B.helmholtz_decompose` / `B.poisson_blend` / `B.winding_2d` / `B.orient2d` / `B.incircle` / `B.persistence_filter` | 각종 | Crane 열 측지 거리 · Helmholtz 분해 · DCT-II Screened Poisson · Jacobson 감김 수 · Shewchuk 엄밀 술어 · 0차 지속 호몰로지 |

---

### 1.8 고수준 GPU 셰이더 파이프라인(`@Aul2Box_Shader` 래퍼)

- **`B.gpu_dispatch(op, params)`** → `ok, backend`(`"native_gpu"` / `"hlsl"` / `"unsupported_op"`): `GfxCore.aux2`가 설치되어 있고 `target == "object" and src == "object"`일 때 `GfxCore::Dispatch` 제로 카피 경로를 우선 실행하며, 미설치 시 `@Aul2Box_Shader.anm2`로 자동 폴백합니다(지원 `op`: `"jfa_sdf"`, `"radiance_cascades"`, `"kawase_bloom"`, `"kuwahara"`, `"fluid_step"`, `"agx_tonemap"`, `"lut3d"`).
- **35개 원콜 GPU 파이프라인 래퍼**:
  - **SDF · GI**: `B.jfa_sdf`, `B.radiance_cascades_2d`, `B.sdf_bevel_neon`, `B.saber_plasma_sdf`, `B.shadow_area_cone`
  - **후처리 · 광학**: `B.dual_kawase_bloom`, `B.jimenez_bloom`, `B.cas_sharpen`, `B.film_halation`, `B.bokeh_catseye`, `B.sapphire_glint`, `B.inertial_shake_blur`, `B.ntsc_vhs_yiq`, `B.anisotropic_kuwahara`, `B.spectral_dispersion`, `B.agx_tonemap`, `B.dither_stbn`, `B.dither_bluenoise`, `B.laplacian_blend`
  - **2.5D 조명 · 3D SDF**: `B.auto_normal`, `B.relight_25d`, `B.god_rays`, `B.caustics`, `B.ssr_2d`, `B.gtao_25d`, `B.raymarch_3d`
  - **노이즈 · 변형 · 유체**: `B.noise_gen`, `B.curl_turbulence_warp`, `B.mls_deform`, `B.conformal_lens`, `B.conformal_mobius_droste`, `B.conformal_poincare_tile`, `B.pom_displace`, `B.page_curl`, `B.flow_advect`, `B.fluid_gpu_step`, `B.gray_scott_step`

---

### 1.9 제로 GC 최적화 · 메모리 풀 · 프로파일러(`B.opt`)

| 기능 그룹 | 주요 함수 · 클래스 | 설명 |
|---|---|---|
| **런타임 · JIT · VRAM** | `B.opt.native()` / `has_native()` / `reset_native_probe()` / `is_saving()` / `cache_gen()` / `vram_info()` / `jit_tune(profile)` / `info()` | `PerfOpt.aux2` 연동, 내보내기 감지, 캐시 세대 번호, DXGI VRAM 상태, JIT가 활성화된 VM마다 처음 로드할 때 `"render"` 설정을 적용합니다. 같은 VM의 다른 스크립트도 이 설정을 공유합니다. 다른 프리셋(`"balanced"` / `"throughput"` / `"loop_heavy"` / `"default"`) |
| **제로 GC 컨테이너 & 풀** | `B.opt.table_new` / `table_clear` / `strbuf_new` / `math_fast`(`lut1d` 포함) / `FrameArena.new` / `Pool.{f32,f64,i32,u32,table,clear_all}` / `SoAVec3.new` / `poly_batch(max_quads)` | 프레임당 GC 할당 0바이트 FFI 배열 풀 · SoA 컨테이너 · 배치 `drawpoly` 제출기(`:begin` / `:quad` / `:sprite` / `:sort_back_to_front` / `:flush`) |
| **캐시 · PingPong · 고속 경로** | `B.opt.memo_hash(...)` / `memo`(별칭 `lru`) / `memo_stats` / `memo_invalidate` / `frame_cache.{get,set,get_or_compute,clear}` / `shader_pack.{cb,pack4,pack8,pack12,pack16}` / `PingPong(a,b)` / `gpu_fast(op, params)` | FNV-1a 무문자열 해시, LRU, 단일 프레임 캐시, 상수 버퍼 재사용, 다중 패스 PingPong, `PerfOpt::Dispatch` 고속 필터(`"blur"`, `"glow"`, `"outline"`, `"resize"`, `"anime4k"`, `"chromakey"`, `"noise"`, `"stats"`) |
| **계측 · Trace/리드백 감사** | `B.opt.now_us()` / `set_clock` / `profile_begin` / `profile_end` / `profile` / `profile_report` / `profile_reset` / `trace_audit.{start,stop,report}` / `readback_audit_{start,stop,report,reset}` | QPC 마이크로초 측정(`PerfOpt` 도킹 창 자동 전송), LuaJIT Trace Abort/NYI 추적, `getpixeldata`/`putpixeldata` 스톨 통계 |

---

### 1.10 레이어 간 통신 버스(`B.bus`) 및 네이티브 기능 탐지(`B.caps` / `B.has_plugin`)

#### A. 레이어 간 통신 버스(`B.bus` — 내부 저장소 `_G._AUL2_BUS`)

슬롯 상한을 엄격히 제한하여 레이어 간 및 적층 이펙트 간 메모리 누수를 방지합니다(일반 버스 상한 **64**슬롯, 휘도 마스크 상한 **16**슬롯, 파티클 파이프 상한 **256**항목 + 이전 프레임 자동 회수).

| 시그니처 | 반환값 | 설명 |
|---|---|---|
| `B.bus.raw()` | `table` | 기반 `_G._AUL2_BUS` 테이블 반환(없으면 자동 생성) |
| `B.bus.set_color(ch, data)` / `B.bus.get_color(ch)` | `data \| nil` | 색 추출 · 팔레트 공유 버스(`ch`: 문자열 또는 `1..64`, `data == nil` 시 삭제) |
| `B.bus.set_target(slot, x, y, z, frame)` / `B.bus.get_target(slot)` | `entry \| nil` | 카메라 자동 추적 · 이동 궤적 타깃 좌표 버스(`{x, y, z, frame}` 인플레이스 갱신으로 제로 GC) |
| `B.bus.set_audio(ch, data)` / `B.bus.get_audio(ch)` | `data \| nil` | `@音声バス`가 공개하는 MIR 6지표 공유 |
| `B.bus.set_buffer(slot, meta)` / `B.bus.get_buffer(slot)` | `meta \| nil` | `@共有バッファ`용 레이어 간 버퍼 메타데이터 공유 |
| `B.bus.luma_cache_name(slot)` | `string` | `slot`을 `1..16`으로 클램프하고 제로 카피 GPU 캐시명 **`"cache:aul2_luma_<slot>"`** 반환 |
| `B.bus.set_luma(slot, meta)` / `B.bus.get_luma(slot)` | `meta \| nil` | `cache:aul2_luma_1..16`에 대응하는 해상도 · 프레임 · 채널 메타데이터 저장/조회 |
| `B.bus.set_bone(slot, data)` / `B.bus.get_bone(slot)` | `data \| nil` | `@ボーンIK`용 2D/3D 본 체인 버스 |
| `B.bus.set_group(slot, data)` / `B.bus.get_group(slot)` | `data \| nil` | `@疑似グループ`용 부모 변환 버스 |
| `B.bus.particle_pipe(obj_id, frame, reset)` | `pipe_state` | `@Aul2Box_Particle.anm2` 적층 파이프라인 상태 `{ id, frame, particles, count }` 획득/재사용(`reset=true` 또는 0이 아닌 숫자로 `table.clear` 초기화, 256건 초과 시 구 프레임 자동 정리) |

**활성 `_G._AUL2_BUS` 채널 일람**

| 채널 키 | 발행 측 → 소비 측 | 페이로드 요약 |
|---|---|---|
| `audio` | `@音声バス` → `@間引と音連動` · `@変色と音` (`B.bus.set_audio`/`get_audio`) | 6지표 오디오 MIR 페이로드(대역 에너지 · 비트 · 온셋 · 프레임) |
| `lights3d` | `@3D光源` → `@3D材質光` · `@3D点群` · `@画素3D展開` | 공유 3D 다중 광원 슬롯 테이블(`slots`: 점/평행/스포트 위치 · 방향 · 색 · 세기) |
| `buffers` | `@共有バッファ` → `@高度合成` · `@レンズボケ` · `@光学波紋` · `@画像モーフ` · `@背景差分抜` · `@色彩スコープ` (`B.bus.set_buffer`/`get_buffer`) | 레이어 간 저장 이미지 버퍼 메타데이터(해상도 · 프레임 · 캐시 참조) |
| `luma` (내부 키 `luma_masks` / `lumamap`) | `@輝度マップ保存` → `@ハーフトーン抜` · `@図形マスク` · `@輝度伸縮光` (`B.bus.set_luma`/`get_luma` + `cache:aul2_luma_1..16`) | 제로 카피 GPU 휘도/마스크 슬롯 `1..16` 메타데이터(채널 · 크기 · 프레임 · 유효 플래그) |
| `groups` | `@疑似グループ` ↔ `@疑似グループ` · `@個別遅延` (`B.bus.set_group`/`get_group`) | 유사 그룹 부모 변환 및 쿼터니언 공전 슬롯 |
| `bones` | `@ボーンIK` → `@ボーンIK` · `@パペット` (`B.bus.set_bone`/`get_bone`) | 2D/3D 본 체인 및 FABRIK 관절 좌표 슬롯 |
| `cam_targets` | `@追従目標点` → `@自動追従` · `@移動軌跡線` · `@3D光源` · `@色取得` · `@3D点群` (`B.bus.set_target`/`get_target`) | 3D 카메라 및 이동 궤적 추적 타깃 좌표 `{ x, y, z, frame }` |
| `bezier` (별칭 `bezier_slots`) | `@ベジェ軌道` → `@ベジェ速度` | 257항목 단조 `x → y` LUT 및 제어 곡선 슬롯(Newton-Raphson 트랙 이징용) |
| `trackline` | `@Trackingライン` → `@Trackingライン適用` | 2D/3D 경로 샘플 점열 `pts`, 기준 오프셋 `ox/oy/oz`, `is3d`, `frame` (슬롯 `1..16`) |
| `kinematics` | `@レイヤ連動駆動` → `@レイヤ連動駆動` · `@Trackingライン適用` · `@個別遅延` · `@自動追従` | 슬롯별 레이어 위치 · 속도 · 가속도 · 회전 · 확대 · 불투명도 프레임 이력 |
| `layout_slots` | `@座標レイアウト槽` (저장 부모 → 재배치 자식) | 개별 오브젝트 좌표 레이아웃 스냅샷(`ox..oz`, `rx..rz`, `zoom`, `alpha`) |
| `param_slots` | `@座標レイアウト槽` (송신 → 수신) | 레이어 간 전체 변환 파라미터(`x..z`, `ox..oz`, `cx..cz`, `rx..rz`, `sx..sz`, `zoom`, `aspect`, `alpha`) |
| `gradients` | `@グラデ地図` ↔ `@TA空間場` | 공유 다중 정지점 Oklab 그라데이션(`stops[1..8]`: `{ r, g, b, p }`) 및 레이어 간 모핑 |
| `table_cells` | `@テーブル罫線` → `@バス追従配置` | 테이블 셀 중심 좌표 및 크기 레지스트리(`[slot]` 및 `.latest`) |
| `stroke_tip` | `@塗りと焦げ` → `@バス追従配置` | 실시간 필적 선단 위치 및 접선 각도 `{ x, y, deg, frame }` (레이어별/최신) |
| `custom_tr` | `@編集画面UI` → 사용자 스크립트 | 4채널 커스텀 트랙바 HUD 위젯 값(`a..d`, `[1..4]`, 정규화 `raw_a..raw_d`, `min`/`max`) |
| `ignore_mid` (및 `ignore_mid_layer`) | `@中点無視設定` → `@中点無視` | 무시 중간점 마스크 집합 `mask`, 전체화 `all`, 보간 방식 `ease`, `penner` 번호 및 `frame` |
| `particle_hooks` | 사용자 스크립트 → `@粒子出力` | 파티클 단위 커스텀 Lua 콜백 테이블 `_G._AUL2_BUS.particle_hooks[hook_id]` (`function(particle, ctx)`) |

#### B. 네이티브 플러그인 기능 탐지(`B.caps` / `B.has_plugin`)

| 시그니처 | 반환값 | 설명 |
|---|---|---|
| `B.caps([refresh=false])` | `table` | 10개 네이티브 모듈 전체의 설치 상태를 캐시 테이블 `{ core, gfx, perfopt, audio, mesh3d, smartfx, particlefx, compkit, colorio, textvec }`(각 `boolean`)로 반환. `refresh=true`로 강제 재탐지 |
| `B.has_plugin(name)` | `boolean` | 단축 키(`"compkit"`, `"audio"`, `"core"` 등) 또는 실제 `obj.module` 이름(`"CompKit"`, `"AudioKit_Bridge"`, `"GfxCore_GPU"`, `"aul2box_core"`, 임의 서드파티 모듈명)의 로드 여부 판정 |

---

### 1.11 배색 조화(`B.harmony`) · UTF-8 CJK(`B.utf8`) · 시간 제어(`B.time`) · 강건 2D 다각형(`B.poly`)

#### A. Oklch 지각 배색 조화 & WCAG 2.1 명암비(`B.harmony`)

입력 색 `hex`는 `0xRRGGBB` 정수 · `"#RRGGBB"` 문자열 · `{r,g,b}`를 모두 허용하며, 색상환 회전 후 sRGB 색역 경계를 12회 이분 탐색하여 안전하게 채도를 클램프한 `0xRRGGBB`를 반환합니다.

| 시그니처 | 반환값 | 설명 |
|---|---|---|
| `B.harmony.complement(hex)` | `hex` | Oklch 보색(`+180°`) |
| `B.harmony.triad(hex)` | `c0, c1, c2` | 3색 조화(`0°`, `+120°`, `+240°`) |
| `B.harmony.analogous(hex[, deg=30])` | `c_neg, c0, c_pos` | 유사색 3색(`-deg`, `0°`, `+deg`) |
| `B.harmony.split_complement(hex[, deg=30])` | `c0, c1, c2` | 분할 보색(`0°`, `180-deg`, `180+deg`) |
| `B.harmony.tetrad(hex)` | `c0, c1, c2, c3` | 4색 조화(`0°`, `90°`, `180°`, `270°`) |
| `B.harmony.relative_luminance(hex)` | `number [0,1]` | WCAG 2.1 선형 상대 휘도 $0.2126R + 0.7152G + 0.0722B$ |
| `B.harmony.contrast_ratio(c1, c2)` | `number [1,21]` | WCAG 2.1 명암비 $(L_1+0.05)/(L_2+0.05)$ |
| `B.harmony.best_text_color(bg_hex[, light=0xffffff, dark=0x000000])` | `best_hex, ratio` | 배경색 대비 가독성이 더 높은 텍스트 색상과 명암비 반환 |

#### B. LuaJIT 2.1 UTF-8 안전 CJK 문자열 도구(`B.utf8`)

| 시그니처 | 반환값 | 설명 |
|---|---|---|
| `B.utf8.codepoint(s[, byte_pos=1])` | `cp \| nil, next_pos` | 바이트 위치(음수 가능)에서 1문자 코드포인트와 다음 바이트 위치 디코딩(과장 인코딩·서로게이트 거부, 손상 바이트는 `0xFFFD`) |
| `B.utf8.len(s)` | `integer` | UTF-8 문자(코드포인트) 개수 |
| `B.utf8.char(...)` | `string` | 하나 이상의 Unicode 코드포인트를 UTF-8 문자열로 인코딩 |
| `B.utf8.chars(s)` | `string[]` | 1글자 단위 UTF-8 문자열 배열(`table.new` 사전 할당) |
| `B.utf8.sub(s, i[, j=-1])` | `string` | 문자 인덱스 슬라이스(음수 인덱스 지원, 멀티바이트 깨짐 방지) |
| `B.utf8.is_cjk(cp_or_str)` | `boolean` | CJK 통합 한자 · 확장 A · SIP/TIP · 히라가나 · 가타카나 · CJK 기호 · 전각 기호 판별 |

#### C. 타임라인 & 스태거 도우미(`B.time`)

| 시그니처 | 반환값 | 설명 |
|---|---|---|
| `B.time.progress(frame, total[, in_f=0, out_f=total])` | `number [0,1]` | 인/아웃 구간 정규화 진행도(`out_f < 0`이면 `total + out_f`) |
| `B.time.stagger(t, idx, num[, overlap=0.5])` | `number [0,1]` | 0-based 인덱스 `idx`(`0..num-1`)용 겹침 비율 `overlap` 스태거 진행도 |
| `B.time.loop(t[, period=1.0])` | `number [0, period)` | 주기 반복 |
| `B.time.pingpong(t[, period=1.0])` | `number [0, period]` | 왕복 핑퐁 반복 |
| `B.time.posterize(t[, steps=1.0])` | `number` | 시간 양자화 `floor(t * steps) / steps` |

#### D. 강건 2D 다각형 기하(`B.poly`)

정점 입력은 `{{x,y}, ...}`, `{{x=..., y=...}, ...}`, 평탄 `{x1,y1, ...}` 3종을 모두 자동 인식하며 Shewchuk 엄밀 술어 `B.orient2d`를 사용해 수치 퇴화를 방지합니다.

| 시그니처 | 반환값 | 설명 |
|---|---|---|
| `B.poly.area(pts)` | `number` | 부호 있는 면적(반시계 `> 0`, 다중 폴리곤 리스트 합산 지원) |
| `B.poly.is_ccw(pts)` | `boolean` | 반시계 방향 여부 |
| `B.poly.clip_convex(subject, clip)` | `ring` | 볼록 다각형 `clip` 기준 엄밀 Sutherland-Hodgman 클리핑 |
| `B.poly.boolean_op(polyA, polyB, op)` | `ring[]` | 임의 단순 오목 다각형 간 엄밀 불리언 연산(`op`: `"union"`, `"intersect"`/`"intersection"`, `"diff"`/`"difference"`/`"subtract"`). 면적 내림차순 링 배열 반환 |
| `B.poly.offset(pts, dist[, miter_limit=2.0])` | `ring` | 외측 확장(`dist > 0`) / 내측 축소(`dist < 0`) 오프셋(`miter_limit` 초과 모서리 엄밀 베벨 처리, 소멸 시 `{}`) |

---

### 1.12 2D 수학 · 베지에 · IQ SDF · 분광 혼색 · 자동 레이아웃 · 확장 2D 기하 및 네이티브 연동

`Script/aul2box.lua` 19~25번 섹션에 추가된 포괄적 2D 모션그래픽 API 세트입니다.

| 모듈 / 네임스페이스 | 주요 함수 및 기능 |
|---|---|
| **`B.vec2`** | `B.vec2(x,y)`(연산자 오버로딩 `+ - * / - == tostring`) 및 제로 GC 스칼라 호출: `add`, `sub`, `mul`, `scale`, `div`, `dot`, `cross`, `len2`, `len`, `norm`, `perp`, `rot`, `angle`, `angle_between`, `lerp`, `slerp`, `clamp_len`, `reflect`, `project`, `dist2`, `dist`, `min`, `max`, `abs`, `floor` |
| **`B.mat2d`**(+ 변환 스택) | `identity`, `translate`, `rotate`, `scale`, `skew`, `mul`, `det`, `invert`, `transform_pt`, `transform_vec`, `transform_poly`, `decompose`, `compose`(재사용 `out` 지원); `B.mat2d.stack()`(`:depth`, `:current`, `:reset`, `:push`, `:pop`, `:concat`, `:translate`, `:rotate`, `:scale`, `:skew`, `:transform_pt`, `:transform_vec`) |
| **`B.mat3`** | 3×3 호모그래피 행렬: `identity`, `mul`, `det`, `invert`, `from_mat2d`, `from_quad`, `apply_pt` |
| **`B.aabb2` / `B.obb2` / `B.rect`** | `aabb2`(`from_pts`, `union`, `overlaps`, `intersect`, `contains_pt`, `pad`, `expand`, `center`, `size`), `obb2`(`new`, `corners`, `aabb`, `contains_pt`, `sat_overlap` 분리축 충돌 검사), `rect`(`from_pts`, `from_aabb`, `to_aabb`, `union`, `overlaps`, `intersect`, `contains_pt`, `pad`, `inset`, `expand`, `center`, `size`, `anchor`, `fit_aspect`) |
| **`B.bezier2` & `B.hobby_curve`** | `q_to_cubic`, `eval`, `deriv`, `deriv2`, `tangent`, `normal`, `curvature`, `split`, `extrema`, `tight_bbox`, `length`, `arc_lut`(`t_at_s`/`eval_s`), `closest_pt`, `intersect`, `flatten`, `offset_approx`; **`B.hobby_curve(pts, closed, tension)`**(John Hobby 1986 심미적 $G^2$ 3차 스플라인) |
| **`B.sdf`(총 36개 함수)** | **해석적 2D 프리미티브 22종**: `circle`, `box`, `rounded_box`, `oriented_box`, `chamfer_box`, `segment`, `capsule`, `triangle`, `polygon`, `ngon`, `star`, `pie`, `arc`, `ring`, `ellipse`, `parabola`, `horseshoe`, `cross`, `heart`, `egg`, `moon`, `bezier`; **CSG · 영역 연산 14종**: `op_union`, `op_sub`, `op_isect`, `op_smin`, `op_smax`, `op_smin_exp`, `smin_cubic`, `op_chamfer_union`, `op_stairs_union`, `op_onion`, `op_round`, `op_repeat`, `op_repeat_polar`, `grad2d` |
| **`B.mixbox` / `B.oklch_gamut_clip` / `B.blend2d`** | 7밴드 Kubelka-Munk 분광 안료 혼색 `mixbox.{rgb_to_latent, latent_to_rgb, mix, mix_hex, mix_n}`(파랑+노랑 → 선명한 녹색); Bjorn Ottosson 엄밀 Oklch 커스프 색역 클리핑 `B.oklch_gamut_clip(L,C,h,mode)`; 프리멀티플라이드 Porter-Duff 12종 + W3C/Oklab/Spectral 합성 `blend2d.{porter_duff, blend_rgb, composite, ...}` |
| **`B.layout2d`** | 자동 레이아웃 엔진: `layout2d.flex(container, items, opts)`(Flexbox), `layout2d.grid(container, items, opts)`(CSS Grid / `fr`), `layout2d.anchor(container, items)`(반응형 앵커) |
| **`B.geom2d_extra`** | 엄밀 가시 다각형 `visibility_poly`, 다중 스케일 `truchet_multiscale`, 비주기 `penrose_tiling`(P2/P3), 면적 보존 `squash_stretch`, `follow_through`, `overshoot_ease`, `wiggle`, `path_follow_2d` |
| **2D 네이티브 연동 & `@SDF_IQ2D` 래퍼** | `B.svg_path_parse`, `B.stroke_expand_2d`, `B.fft2d_forward/inverse`, `B.phase_corr_2d`, `B.guided_filter_2d`, `B.canny_edges_2d`, `B.detect_features_2d`, `B.ransac_homography_2d`, `B.inpaint_2d`, `B.skeleton_2d`, `B.seam_carve_2d`, `B.ik2d_two_bone`, `B.ik2d_fabrik_limited`, `B.path2d_astar`, `B.crowd2d_orca_step`, `B.blue_noise_2d`, `B.wfc_2d`, `B.phys2d.{available,create,add_body,add_polygon,add_plane,add_joint,raycast,step,get_bodies,destroy}`, `B.sdf_iq2d_prim`, `B.sdf_iq2d_csg`, `B.mixbox_blend_gpu`, `B.guided_filter_gpu`, `B.page_curl_lit` |

---

## Section 2 — `obj.module("aul2box_core")` 전체 221개 C++20/AVX2 네이티브 함수

`Script\aul2box_core.mod2`는 Lua DLL 심볼 링크가 전혀 없는 공식 `module2.h` x64 모듈(`RequiredVersion() == 2003500`, LuaJIT 2.1 / Lua 5.1 양쪽 지원)입니다. `local core = obj.module("aul2box_core")` 또는 `B.core()`로 접근합니다.

### 핸들 수명 관리 및 픽셀 규약
- 모든 생성 함수는 **53비트 솔트 세대 관리 `double` 핸들**을 반환합니다(위조·해제 핸들은 크래시 없이 안전하게 `set_error` 처리).
- 명시적 해제: `core.destroy(h)`(또는 `phys2d_destroy` / `vmd_free`). GC 자동 해제: `local guard = core.wrap_handle(h)`.
- 픽셀 버퍼: `obj.getpixeldata("object", "rgba")`의 `PIXEL_RGBA` 유저데이터(`w * h * 4` 바이트)를 사용합니다.

### 2.1 진단 · SIMD 제어 · 핸들 관리(9개)
| # | 함수명 | 인자 | 반환값 · 설명 |
|---:|---|---|---|
| 1–2 | `info` / `stats` | `()` | `table { version, host_ver, avx2_hw, fma3_hw, avx512_hw, avx2_active, threads, ram_used, ram_budget, live_handles }` |
| 3–5 | `set_force_sse2` / `set_ram_budget` / `purge_cache` | `(force=false)` / `(mb=512)` / `(kind=0)` | SSE2 강제 전환 / RAM 예산(`64..2048 MB`) / 캐시 정리 |
| 6–9 | `destroy` / `is_valid` / `handle_count` / `wrap_handle` | `(h)` / `(h)` / `()` / `(h)` | 안전 해제 / 유효성 검사 / 생존 핸들 수 / `__gc` 자동 해제 프록시 |

### 2.2 3D PBR 타일 래스터라이저 · 기하 · BVH(19개)
| # | 함수명 | 인자 | 반환값 · 설명 |
|---:|---|---|---|
| 10–14 | `pbr_scene_create` / `pbr_set_camera` / `pbr_add_light` / `pbr_set_ibl_sh` / `pbr_bake_sh_from_env` | 씬·카메라·광원(최대 16)·L2 SH IBL(27) | 8×8 타일 Z-버퍼 PBR 씬 구축 및 환경맵 SH 베이크 |
| 15–20 | `pbr_add_primitive` / `pbr_add_mesh` / `pbr_load_obj` / `pbr_set_material` / `pbr_skin_dq` / `pbr_render` | 프리미티브 · 메시 · OBJ · 이방성 GGX/홍채 재질 · DQS · 렌더링(`0`=AgX/`1`=PBR Neutral/`2`=ACES/`3`=sRGB) | PBR 지오메트리 및 RGBA 출력 |
| 21–26 | `geom_earcut` / `geom_extrude_bevel` / `geom_subdivide_loop` / `geom_marching_squares` / `geom_poisson_disk` / `geom_fibonacci_sphere` | 다각형 · 등치선 · 점군 파라미터 | Earcut · 3D 베벨 돌출 · Loop 세분화 · Marching Squares · Poisson Disk · Fibonacci 구면 |
| 27–28 | `bvh_build` / `bvh_raycast` | `(verts_xyz, indices)` / `(h, ox,oy,oz, dx,dy,dz, tmax=1e6)` | SAH BVH 구축 및 레이 교차(`hit, t, tri_idx, u, v, nx, ny, nz`) |

### 2.3 AVX2 파티클 · 2D MacCormack 유체 · 통합 XPBD 물리(28개)
| # | 함수명 | 인자 | 반환값 · 설명 |
|---:|---|---|---|
| 29–41 | `particle_create` / `particle_emit` / `particle_add_field` / `particle_clear_fields` / `particle_set_sdf_collider` / `particle_step_frame` / `particle_boids_step` / `particle_sph_step` / `particle_sort_depth` / `particle_build_ribbons` / `particle_get_stats` / `particle_state_hash` / `particle_render_rgba` | SoA 파티클 생성 · 발사 · 7종 역장 · EDT 충돌 · 결정론 스텝 · Boids/SPH · 깊이 정렬 · Bishop 리본 · 통계/해시 · RGBA 렌더 | 10만급 결정론 AVX2 파티클 엔진 |
| 42–47 | `fluid_create` / `fluid_inject` / `fluid_set_obstacle` / `fluid_step_frame` / `fluid_export_rgba` / `fluid_get_stats` | 16..1024 격자 유체 생성 · 속도/염료 주입 · 장애물 · 스텝 · 염료/속도/와도 출력 | 2D MacCormack 나비에-스토크스 유체 |
| 48–56 | `xpbd_create` / `xpbd_add_rigid` / `xpbd_add_cloth` / `xpbd_add_softbody` / `xpbd_fracture_voronoi` / `xpbd_step_frame` / `xpbd_get_rigid` / `xpbd_get_cloth_verts` / `xpbd_state_hash` | 강체 · 천 · 2D 삼각형 연체 · Voronoi 파쇄 · 결정론 스텝 · 상태 추출 | 통합 XPBD 물리 월드 |

### 2.4 색채 과학 · 톤매핑 · 3D LUT · Wasserstein 색 전이(20개)
| # | 함수명 | 인자 | 반환값 · 설명 |
|---:|---|---|---|
| 57–65 | `srgb_to_linear` / `linear_to_srgb` / `rgb_to_oklab` / `oklab_to_rgb` / `rgb_to_oklch` / `oklch_to_rgb` / `rgb_to_jzazbz` / `jzazbz_to_rgb` / `ciede2000` | RGB / Oklab / Oklch / JzAzBz / Lab | 색공간 상호 변환 및 CIE $\Delta E_{00}$ |
| 66–69 | `tonemap_agx` / `tonemap_pbr_neutral` / `tonemap_aces` / `tonemap_rgba_batch` | RGB 또는 RGBA 버퍼 | 단점 및 AVX2 일괄 톤매핑 |
| 70–76 | `lut3d_load_cube` / `lut3d_create_identity` / `lut3d_eval` / `lut3d_apply_rgba` / `lut3d_export_strip` / `lut3d_fill_strip` / `color_transfer_wasserstein` | `.cube` 로드(`2..65`) · 사면체 보간 · 2D 스트립 출력 · Wasserstein 3D LUT 생성 | AVX2 3D LUT 및 최적 수송 색 전이 |

### 2.5 DIS 광류 · 변형 · EWA 리샘플 · 엄밀 EDT · 디더링(13개)
| # | 함수명 | 인자 | 반환값 · 설명 |
|---:|---|---|---|
| 77–80 | `flow_dis_compute` / `flow_sample` / `flow_stats` / `flow_warp_rgba` | 다중 스케일 DIS 2D 광류 | 광류 계산 · 샘플링 · 평균 드리프트 · 워핑 |
| 81–84 | `mls_deform_points` / `mls_warp_rgba` / `arap_create` / `arap_solve` | MLS(강체/유사/아핀) · ARAP Cholesky | 점군 및 이미지 강체 보존 변형 |
| 85–89 | `ewa_warp_rgba` / `lanczos3_resize_rgba` / `edt_exact` / `sdf_sample` / `dither_ostromoukhov` | 호모그래피 EWA · Lanczos-3 (antialias=false) · $O(N)$ EDT · SDF 샘플 · Ostromoukhov | 고품질 리샘플링 · 엄밀 거리장 · 무아티팩트 오차 확산 |

### 2.6 노이즈 · 난류 · Biot-Savart 와사 · PRNG(19개)
| # | 함수명 | 인자 | 반환값 · 설명 |
|---:|---|---|---|
| 90–94 | `simplex2s_2d` / `simplex2s_3d` / `simplex2s_4d` / `simplex2s_2d_batch` / `simplex2s_3d_batch` | 2D/3D/4D 및 AVX2 배치(최대 200,000점) | OpenSimplex2S 값 + 해석적 기울기 |
| 95–97 | `curl_noise_2d` / `curl_noise_3d` / `curl_noise_3d_batch` | 2D(선택적 Bridson `edt_h`) / 3D / AVX2 배치 | 무발산 Curl 난류장 |
| 98–104 | `perlin_worley` / `worley_smin` / `gabor_noise` / `phasor_noise` / `turb_swiss` / `turb_jordan` / `vortex_biot_savart` | 구름 · 세포 · 이방성 · 침식/접힘 난류 · 3D 와사 유도 속도 | 프로시저럴 텍스처 및 유체 역장 |
| 105–108 | `prng_philox` / `prng_pcg32` / `ign` / `r2_seq` | 카운터/시드/좌표 | Philox4×32-10 · PCG32 · IGN · Roberts $R_2$ |

### 2.7 곡선 · 프레임 · 필터 · IK · 최적 수송 · 공간 곡선 · 선형대수(24개)
| # | 함수명 | 인자 | 반환값 · 설명 |
|---:|---|---|---|
| 109–112 | `cubic_bezier` / `spline_create` / `spline_eval_arclen` / `rmf_bishop_frames` | 베지에 · 등호장 3D 스플라인 · Bishop RMF | 고정밀 곡선 및 무비틀림 프레임 |
| 113–117 | `dynamics2_create` / `dynamics2_step` / `one_euro_create` / `one_euro_step` / `fabrik_solve` | 2차 동역학 · One-Euro · 3D FABRIK | 스무딩 필터 및 역운동학 |
| 118–121 | `ot_sinkhorn` / `morph_hilbert_match` / `morton3d_encode` / `hilbert3d_encode` | Sinkhorn(최대 256점) · 3D Hilbert 매칭 · 30비트 코드 | 최적 수송 및 공간 채움 곡선 |
| 122–125 | `quat_slerp` / `quat_squad` / `dual_quat_sclerp` / `dual_num_eval` | 쿼터니언(`x,y,z,w` 순) · 듀얼 쿼터니언 · 듀얼 수 | 회전 보간 및 자동 미분 |
| 126–132 | `svd3x3` / `eigen_sym3x3` / `homography_dlt` / `kabsch_align` / `kalman_create` / `kalman_update` / `savgol_filter` | 행렬 · 점군 · 신호 | 3×3 SVD/고유값 · DLT · Kabsch · 1D 칼만 · Savitzky-Golay |

### 2.8 오디오 FFT · MIR(4개)
| # | 함수명 | 인자 | 반환값 · 설명 |
|---:|---|---|---|
| 133–136 | `audio_fft` / `audio_mir_create` / `audio_cqt` / `audio_analyze` | PCM 배열 · 샘플레이트 | 실수 FFT(Hann/Blackman–Harris/Rectangular, amplitude=false) · 84음계 CQT + 12크로마 · 9지표 MIR |

### 2.9 폰트 윤곽 · MSDF · 그래프 레이아웃(5개)
| # | 함수명 | 인자 | 반환값 · 설명 |
|---:|---|---|---|
| 137–141 | `font_outline` / `font_msdf_generate` / `layout_circle_pack` / `layout_lloyd_voronoi` / `layout_graph_fr` | 폰트/코드포인트 · 캔버스 크기 | 글리프 삼각화 · 3ch MSDF(최대 512²) · 원 패킹 · Lloyd 완화 · Fruchterman-Reingold |

### 2.10 글리프 · 2D 강체 · 모폴로지 · VMD · 시스템 WIC/IO(24개)
| # | 함수명 | 인자 | 반환값 · 설명 |
|---:|---|---|---|
| 142–143 | `glyph_extract` / `earcut_triangulate` | 문자열/폰트 · 구멍 포함 다각형 | 글리프 메시 추출 및 구멍 지원 Earcut |
| 144–149 | `phys2d_create` / `phys2d_add_body` / `phys2d_add_plane` / `phys2d_step` / `phys2d_get_bodies` / `phys2d_destroy` | 최대 1024 강체 · 64 반평면 경계 | 결정론 2D 강체 물리 엔진 |
| 150–154 | `pixel_sort` / `resize_into` / `morph_2d` / `puppet_deform` / `extrude_3d` | RGBA 버퍼 | 8키 픽셀 소팅 · 5종 리사이즈 · 7종 모폴로지 · 격자 MLS 퍼펫 · 3D 윤곽 돌출 |
| 155–157 | `vmd_load` / `vmd_get_camera` / `vmd_free` | `.vmd` 로컬 경로(UNC 차단) | MMD 카메라 모션 로드 및 보간 |
| 158–165 | `dir_list` / `save_png` / `load_image_wic` / `prime_sieve` / `clipboard_get` / `clipboard_set` / `ccl_label` / `kmeans_oklab` | 로컬 경로 · WIC · 소수(최대 500만) · UTF-8 클립보드 · 4/8연결 · Oklab K-Means++ | 시스템 유틸리티 및 영상 분할/팔레트 |

### 2.11 2D MLS-MPM · 3D PGA · Shewchuk 술어 · 감김 수 · PDE(18개)
| # | 함수명 | 인자 | 반환값 · 설명 |
|---:|---|---|---|
| 166–172 | `mpm_create` / `mpm_clear` / `mpm_add_rect` / `mpm_add_image` / `mpm_step` / `mpm_render` / `mpm_info` | 8×8 Morton 희소 블록 AVX2 2D MLS-MPM | 4재질 연속체 시뮬레이션(주기 스냅샷 포함) |
| 173–175 | `svd2x2` / `pga_sclerp` / `pga_batch_transform` | 2×2 무분기 부호 SVD · PGA ScLERP · AVX2 일괄 변환(최대 100만점) | 고정밀 선형대수 및 강체 변환 |
| 176–179 | `orient2d` / `incircle` / `winding_2d` / `winding_3d` | 2D/3D 좌표 및 메시 | Shewchuk 적응 FMA 엄밀 술어 · Jacobson 2D/3D 일반화 감김 수 |
| 180–183 | `persistence_filter_2d` / `geodesic_heat_2d` / `helmholtz_decompose_2d` / `poisson_blend_2d` | 2D 영상/벡터장 | 0차 지속 호몰로지 · Crane 열 측지 거리 · Helmholtz 분해 · 엄밀 2D DCT-II Screened Poisson |

### 2.12 2D 벡터 기하 · 오프셋 · SVG · CDT 삼각화(10개 — 신규)
| # | 함수명 | 인자 | 반환값 · 설명 |
|---:|---|---|---|
| 184 | `poly2d_boolean` | `(subj, clip, op=0, fill_rule=1[, subj_sizes, clip_sizes])` | 윤곽 목록(`op`: `0`=합/`1`=교/`2`=차/`3`=XOR; `fill_rule`: EvenOdd/NonZero/Pos/Neg) |
| 185 | `poly2d_offset` | `(contours, delta, join="miter"\|0..2, miter_limit=2, arc_tol=0.25)` | 윤곽 목록; 엄밀 2D 오프셋(`"miter"`/`"round"`/`"bevel"`) |
| 186 | `poly2d_simplify_rdp` | `(pts_xy, eps=1.0, closed=false)` | `double[]`; Ramer-Douglas-Peucker 폴리라인 단순화 |
| 187 | `poly2d_convex_hull` | `(pts_xy)` | `double[]`; Andrew 단조 체인 CCW 엄밀 볼록 껍질 |
| 188 | `poly2d_clipped_voronoi` | `(sites_xy, bounds_xy4, lloyd_iters=0)` | 윤곽 목록; 반평면 클리핑 Voronoi 셀(Lloyd 완화 `0..64`회) |
| 189 | `poly2d_straight_skeleton_inset` | `(contours, dist=1.0)` | 윤곽 목록; 직선 골격(Straight Skeleton) 내측 인셋 |
| 190 | `svg_path_parse` | `(d_str, flat_tol=0.5)` | 서브패스 목록; SVG `M/L/H/V/C/S/Q/T/A/Z` 완전 파서 |
| 191 | `stroke_expand_2d` | `(pts_xy, width_or_arr, closed=false, cap=0, join=1, miter_limit=4)` | 윤곽 목록; 균일/가변 폭 2D 스트로크 윤곽 확장 |
| 192 | `shape_morph_match_2d` | `(poly_a_xy, poly_b_xy, sample_n=64)` | `{a, b, shift, cost}`; 등호장 리샘플링 + 최적 순환 정렬 |
| 193 | `cdt_triangulate_2d` | `(outer_xy, holes, steiner_xy)` | `int[] indices, double[] verts`; 구멍/Steiner 점 지원 제약 Delaunay 삼각화 |

### 2.13 2D 컴퓨터 비전 · 주파수 변환 · 영상 처리(10개 — 신규)
| # | 함수명 | 인자 | 반환값 · 설명 |
|---:|---|---|---|
| 194–195 | `fft2d_forward` / `fft2d_inverse` | `(re_arr, im_arr, w, h)` | `out_re, out_im`; 기수-2 / Bluestein 임의 크기 2D FFT / IFFT |
| 196 | `phase_corr_2d` | `(imgA, imgB, w, h)` | `{ dx, dy, response }`; FFT 서브픽셀 위상 상관 이동 정합 |
| 197 | `guided_filter_2d` | `(src_rgba, guide_rgba, w, h, radius=4, eps=0.01[, dst])` | `bool`; $O(N)$ He-Sun-Tang 에지 보존 가이드 필터 |
| 198 | `canny_edges_2d` | `(src_rgba, w, h, lo_th=0.08, hi_th=0.20[, dst])` | `int edge_count`; Gaussian + Scharr + 서브픽셀 NMS Canny 에지 검출 |
| 199 | `detect_features_2d` | `(src_rgba, w, h, max_pts=200, thresh=0.01, min_dist=3)` | 특징점 목록; Shi-Tomasi 최소 고유값 코너 검출 |
| 200 | `ransac_homography_2d` | `(src_xy, dst_xy, reproj_th=3, max_iters=1000, affine_only=false)` | `{H, inliers, inlier_mask, ok}`; 적응 RANSAC DLT 호모그래피/아핀 추정 |
| 201 | `inpaint_2d` | `(pix_rgba, mask_rgba, w, h, radius=5)` | `bool ok, int inpainted`; Telea 고속 행진법(FMM) 인페인팅 |
| 202 | `skeleton_2d` | `(pix_rgba, w, h, thresh=128)` | `{mask, branches, ...}`; Zhang-Suen 위상 세선화 및 골격 분기 추출 |
| 203 | `seam_carve_2d` | `(pix_rgba, w, h, new_w, new_h[, dst])` | `bool ok, int out_w, int out_h`; 전방 에너지 동적 프로그래밍 심 카빙 |

### 2.14 2D 물리 조인트 · IK · 경로 탐색 · 군중 · 절차적 생성(8개 — 신규)
| # | 함수명 | 인자 | 반환값 · 설명 |
|---:|---|---|---|
| 204 | `phys2d_add_joint` | `(h, body_a, body_b, jtype="distance"\|0..4, ax,ay, bx,by, ...)` | `int joint_id`; 거리/스프링/회전/용접/로프 구속 조인트(최대 1024) |
| 205 | `phys2d_raycast` | `(h, ox,oy, dx,dy, max_dist=1e6)` | `{hit, t, hx, hy, nx, ny, body_id}`; 원/캡슐/볼록 다각형 엄밀 레이캐스트 |
| 206 | `ik2d_two_bone` | `(ax,ay, tx,ty, l1,l2, bend=+1)` | `{ jx, jy, ex, ey, ang1, ang2 }`; 코사인 법칙 해석적 2-본 IK |
| 207 | `ik2d_fabrik_limited` | `(joints_xy, tx,ty, min_a, max_a, iters=16)` | `double[] joints_xy`; 힌지 각도 제한 2D FABRIK |
| 208 | `path2d_astar` | `(grid_ints, gw,gh, sx,sy, gx,gy, allow_diag=true)` | `double[] path_xy`; 이진 힙 2D 격자 A* 경로 탐색(최대 2048²) |
| 209 | `crowd2d_orca_step` | `(agents_arr, dt=1/60, radius=10, max_speed=100, tau=2)` | `double[] new_vels_xy`; 멀티스레드 ORCA 상호 속도 장애물 회피 스텝 |
| 210 | `blue_noise_2d` | `(size=32, seed=0)` | `double[size*size]`; Void-and-Cluster 토러스 2D 블루노이즈 임계값 맵 |
| 211 | `wfc_2d` | `(gw=16, gh=16, preset="pipes"\|0..4, seed=0)` | `int[gw*gh]`; 섀넌 엔트로피 Wave Function Collapse(`"pipes"`/`"circuit"`/`"maze"`/`"dungeon"`/`"island"`) |
| 212 | `palette_quantize` | `(rgba,w,h,count,median,apply,fixed,refine)` | `rgb24[]` |
| 213 | `classic_filter` | `(rgba,w,h,op,...,compat)` | `bool`, `op=0..10` |
| 214 | `vm_bezier_lut` | `(x1,y1,x2,y2,n)` | `y[1..n]` · `B.motion("bezier_lut",...)` |
| 215 | `vm_nurbs_arclen` | `(xyzw,degree,n)` | `s[1..n]` · `B.api.curve("nurbs_arclen",...)` |
| 216 | `proximity_links` | `(xyz,radius,limit)` | `{i,j,weight,...}` · `B.particle("links",...)` |
| 217 | `vm_particle_flight` | `(count,seed,w,h,depth,travel,path,columns,sx,sy)` | `B.particle("flight",...)` |
| 218 | `vm_motion_batch` | `(cols,rows,order,seed,progress,delay,mode,id,x1,y1,x2,y2)` | `B.motion("batch",...)` → `number[]` / `false` |
| 219 | `vm_boids_step` | `(px,py,pz,vx,vy,vz,steps,dt,radius,separation,alignment,cohesion,speed,hw,hh,hd)` | `B.particle("boids_batch",...)` 길이가 같은 배열 6개(각 1~2000개 값)를 1~90단계 계산합니다. X/Y/Z/VX/VY/VZ 순서로 연결한 배열을 반환하며 `false`이면 Lua에서 다시 계산합니다. |
| 220 | `vm_particle_integrate` | `(emitter[16],forces[7/9],jitter[4],collider?[14],attractor?,path?)` | `B.particle("integrate",...)` 후보 1~3000개를 일괄 처리합니다. 후보당 값 18개, 충돌 배열을 사용하면 22개가 반환됩니다. 비활성 상태의 나이는 −1입니다. 힘 배열 끝에 컬 강도(0~1200, 0.1 초과 시 활성화)와 주파수(0.0005~0.1)를 함께 추가할 수 있습니다. 지연 출력, 시드 ≤ 2147483647, 네이티브 컬 함수가 필요합니다. `false`이면 Lua에서 다시 계산합니다. |

입자 후보가 32개 이상이면 독립 VM에서 일괄 계산합니다. ParticleFX GPU 렌더링을 그대로 유지합니다. 상태를 보존하는 수정자, 궤적, 컬 필드는 기존 계산 경로를 사용합니다. 각도는 라디안, 시간은 초 단위입니다. `rate=0`은 단발 방출이며 `standaloneCount=0`은 후속 출력입니다.

```lua
emitter = {firstId, count, seed, burst, time, rate, life, stagger, shape, radius,
           direction, spread, speed, width, height, standaloneCount}
forces  = {accel, gravity, windX, windY, windZ, drag, swirl}
jitter  = {speedJitter, lifeJitter, gravityJitter, windJitter}  -- [0, 1]
packed  = B.particle("integrate", emitter, forces, jitter)
-- [age, life, u1..u6, j0..j3, x, y, z, vx, vy, vz] x count
```

후속 출력에서는 네 번째 인수로 충돌 배열을 추가할 수 있습니다. 사용하지 않는 길이와 반지름은 0으로 둡니다. 구 유형 0~3은 바깥쪽, 안쪽, 위 반구, 아래 반구입니다. 결과는 입자당 22개 값이며 마지막 4개는 첫 충돌 위치와 그때까지의 생존 시간입니다. 충돌이 없으면 시간은 −1입니다.

```lua
collider = {floorOn, floorY, wallWidth, boxHeight, boxDepth, sphereRadius, sphereType,
            restitution, friction, scatter, centerX, centerY, centerZ, dynamicRadius}
packed = B.particle("integrate", emitter, forces, jitter, collider)
-- [age, life, u1..u6, j0..j3, x, y, z, vx, vy, vz, hitX, hitY, hitZ, hitAge] x count
```

인력이나 방출 경로를 추가할 때 앞에서 생략하는 배열에는 `{}`를 전달합니다. XYZ 세 값씩 인력 목표는 최대 6개, 경로점은 최대 16개까지 추가할 수 있습니다. 순회 모드 0~3은 고정, 가장 가까운 목표, 입자 번호순, 입자 나이순입니다. 모양 0~5는 격자, 구, 고리, 직선, 나선, 하트입니다. 경로점이 두 개 이상이면 지정한 모양보다 꺾은선을 우선합니다. 충돌 설정이 없으면 각 결과에는 18개 값이 있습니다.

```lua
attractor = {strength, radius, targetX, targetY, targetZ, captureRadius, tour,
             killOnArrival, stopOnArrival, ax1, ay1, az1, ax2, ay2, az2}
path = {shape, radius, columns, rows, layers, offsetX, offsetY, hollow, polar,
        dualCone, elevation, verticalSpread, x1, y1, z1, x2, y2, z2}
packed = B.particle("integrate", emitter, forces, jitter, {}, attractor, path)
```

비행 계산은 일차원 배열을 반환합니다. 열 수가 0이면 각 점에 X, Y, Z, U, V, 색조가 들어갑니다. 열 수가 양수이면 격자 위 각 점의 X, Y, Z만 반환합니다. 경로 0, 1, 2는 각각 반사, 순환, 통과입니다.

---

## Section 3 — `@Aul2Box_Shader.anm2` 전체 73개 HLSL 5.0 셰이더 명세

`Script/@Aul2Box_Shader.anm2`는 **12개 `--hidemenu` 섹션 · 74개 엄격 HLSL 5.0(`fxc.exe /WX /Ges /O3` 0경고) 셰이더**를 담고 있으며(전체 42개 Script2 파일 합계 **356**개: **342** `ps_5_0` + **14** `cs_5_0`), 모든 셰이더가 FP16 프리멀티플라이드 알파와 IEEE-754 유한값 가드를 내장합니다.

```lua
obj.pixelshader("entry@Section@Aul2Box_Shader", dst, resources, constants, blend, sampler)
-- constants[k + 1] (Lua 1-based) -> cbuffer constant0 오프셋 [k] (0-based float)
```

### 3.1 `@SDF_JFA`(3개)
| # | 호출명 | `t*` / `s*` | `cbuffer constant0` float별 레이아웃 (`[0..N-1]`) |
|---:|---|---|---|
| 1 | `jfa_seed@SDF_JFA@Aul2Box_Shader` | `t0`: `src` / 없음 | `[0] width`, `[1] height`, `[2] alphaThresh`, `[3] pad0` |
| 2 | `jfa_step@SDF_JFA@Aul2Box_Shader` | `t0`: `prevJfa` / 없음 | `[0] width`, `[1] height`, `[2] stepPx`, `[3] pad0` |
| 3 | `jfa_sdf@SDF_JFA@Aul2Box_Shader` | `t0`: `jfaTex`, `t1`: `origTex` / 없음 | `[0] width`, `[1] height`, `[2] mode`, `[3] outlineW`, `[4] glowRadius`, `[5] glowIntensity`, `[6] bevelRadius`, `[7] contourFreq`, `[8..10] outRGB`, `[11..13] glowRGB`, `[14] outerOnly`, `[15] pad0` |

### 3.2 `@RadianceCascades`(3개)
| # | 호출명 | `t*` / `s*` | `cbuffer constant0` float별 레이아웃 |
|---:|---|---|---|
| 4 | `rc_prepare@RadianceCascades@Aul2Box_Shader` | `t0`: `src` / 없음 | `[0] emissiveThresh`, `[1] emissiveBoost`, `[2] occluderThresh`, `[3] saturation`, `[4..6] tintRGB`, `[7] srgbInput` |
| 5 | `rc_cascade@RadianceCascades@Aul2Box_Shader` | `t0`: `sceneRad`, `t1`: `sceneSDF`, `t2`: `upperCasc` / `s0`: `smp` | `[0] width`, `[1] height`, `[2] cascadeIdx`, `[3] numCascades`, `[4] baseSpacing`, `[5] baseInterval`, `[6] maxSteps`, `[7] useSDF`, `[8..10] skyRGB`, `[11] rayBias` |
| 6 | `rc_resolve@RadianceCascades@Aul2Box_Shader` | `t0`: `cascade0`, `t1`: `origSrc` / 없음 | `[0] width`, `[1] height`, `[2] baseSpacing`, `[3] giStrength`, `[4] exposure`, `[5] compositeMode`, `[6] useAgX`, `[7] srgbOutput`, `[8..10] ambientRGB`, `[11] pad0` |

### 3.3 `@LightingPBR`(6개)
| # | 호출명 | `t*` / `s*` | `cbuffer constant0` float별 레이아웃 |
|---:|---|---|---|
| 7 | `relight_pbr@LightingPBR@Aul2Box_Shader` | `t0`: `albedoTex`, `t1`: `normalTex` / 없음 | `[0] width`, `[1] height`, `[2..4] lightXYZ`, `[5..7] lightRGB`, `[8] lightIntensity`, `[9] lightType`, `[10] metallic`, `[11] roughness`, `[12] anisotropy`, `[13] anisoAngle`, `[14] clearcoat`, `[15] clearcoatRough`, `[16] sheen`, `[17] sheenRough`, `[18] iridWeight`, `[19] iridThicknessNm`, `[20] iridIOR`, `[21] envStrength`, `[22..24] skyRGB`, `[25..27] groundRGB`, `[28] rimStrength`, `[29] exposure`, `[30] useAgX`, `[31] srgbIO` |
| 8 | `auto_normal@LightingPBR@Aul2Box_Shader` | `t0`: `src`, `t1`: `sdfTex` / 없음 | `[0] width`, `[1] height`, `[2] strength`, `[3] bevelWidth`, `[4] bevelHeight`, `[5] useSDF`, `[6] heightMode`, `[7] radiusPx` |
| 9 | `god_rays@LightingPBR@Aul2Box_Shader` | `t0`: `src` / `s0`: `smp` | `[0] width`, `[1] height`, `[2] lightU`, `[3] lightV`, `[4] density`, `[5] weight`, `[6] decay`, `[7] exposure`, `[8] numSamples`, `[9] hgG`, `[10..12] tintRGB`, `[13] thresh`, `[14] blendMode`, `[15] frameSeed` |
| 10 | `caustics@LightingPBR@Aul2Box_Shader` | `t0`: `src` / 없음 | `[0] width`, `[1] height`, `[2] time`, `[3] scale`, `[4] depth`, `[5] intensity`, `[6] dispersion`, `[7] speed`, `[8] octaves`, `[9] blendMode`, `[10..12] colRGB`, `[13] pad0` |
| 11 | `ssr_2d@LightingPBR@Aul2Box_Shader` | `t0`: `colorTex`, `t1`: `normalTex` / `s0`: `smp` | `[0] width`, `[1] height`, `[2] maxDistPx`, `[3] steps`, `[4] thickness`, `[5] roughness`, `[6] fresnelF0`, `[7] strength`, `[8] heightScale`, `[9] planeMode`, `[10] planeY`, `[11] pad0` |
| 12 | `gtao_25d@LightingPBR@Aul2Box_Shader` | `t0`: `colorTex`, `t1`: `normalTex` / `s0`: `smp` | `[0] width`, `[1] height`, `[2] radiusPx`, `[3] slices`, `[4] stepsPerSlice`, `[5] heightScale`, `[6] power`, `[7] multiBounce`, `[8] outputMode`, `[9] frameSeed`, `[10] pad0`, `[11] pad1` |

### 3.4 `@NoiseTurbulence`(5개)
| # | 호출명 | `t*` / `s*` | `cbuffer constant0` float별 레이아웃 |
|---:|---|---|---|
| 13 | `curl_warp@NoiseTurbulence@Aul2Box_Shader` | `t0`: `src`, `t1`: `sdfTex` / `s0`: `smp` | `[0] width`, `[1] height`, `[2] scale`, `[3] time`, `[4] seed`, `[5] strengthPx`, `[6] octaves`, `[7] warpLevels`, `[8] useSDF`, `[9] sdfRampPx`, `[10] advectSteps`, `[11] outputMode` |
| 14 | `perlin_worley@NoiseTurbulence@Aul2Box_Shader` | `t0`: `src` / 없음 | `[0] width`, `[1] height`, `[2] scale`, `[3] time`, `[4] seed`, `[5] mode`, `[6] octaves`, `[7] jitter`, `[8] smoothK`, `[9] edgeWidth`, `[10] blendAmt`, `[11] pad0`, `[12..14] col1RGB`, `[15..17] col2RGB` |
| 15 | `gabor_phasor@NoiseTurbulence@Aul2Box_Shader` | `t0`: `src` / 없음 | `[0] width`, `[1] height`, `[2] scale`, `[3] freq`, `[4] angleRad`, `[5] bandwidth`, `[6] time`, `[7] seed`, `[8] mode`, `[9] profile`, `[10] contrast`, `[11] blendAmt`, `[12..14] col1RGB`, `[15..17] col2RGB`, `[18] pad0`, `[19] pad1` |
| 16 | `simplex2s_fbm@NoiseTurbulence@Aul2Box_Shader` | `t0`: `src` / 없음 | `[0] width`, `[1] height`, `[2] scale`, `[3] time`, `[4] seed`, `[5] octaves`, `[6] lacunarity`, `[7] gain`, `[8] warpStrength`, `[9] mode`, `[10] blendAmt`, `[11] contrast`, `[12..14] col1RGB`, `[15..17] col2RGB`, `[18] pad0`, `[19] pad1` |
| 17 | `dither_bluenoise@NoiseTurbulence@Aul2Box_Shader` | `t0`: `src` / 없음 | `[0] width`, `[1] height`, `[2] bits`, `[3] mode`, `[4] strength`, `[5] frameIdx`, `[6] monochrome`, `[7] pad0` |

### 3.5 `@DeformWarp`(5개)
| # | 호출명 | `t*` / `s*` | `cbuffer constant0` float별 레이아웃 |
|---:|---|---|---|
| 18 | `mls_rigid@DeformWarp@Aul2Box_Shader` | `t0`: `src` / `s0`: `smp` | `[0] width`, `[1] height`, `[2] numPins`, `[3] mode`, `[4] alphaPow`, `[5] filterMode`, `[6] pad0`, `[7] pad1`, `[8..23] p0..p7`, `[24..39] q0..q7` |
| 19 | `conformal_lens@DeformWarp@Aul2Box_Shader` | `t0`: `src` / `s0`: `smp` | `[0] width`, `[1] height`, `[2] mode`, `[3..8] p0..p5`, `[9] centerU`, `[10] centerV`, `[11] zoom`, `[12] filterMode`, `[13..15] pad0..pad2` |
| 20 | `pom_displace@DeformWarp@Aul2Box_Shader` | `t0`: `albedoTex`, `t1`: `heightTex` / `s0`: `smp` | `[0] width`, `[1] height`, `[2] viewX`, `[3] viewY`, `[4] heightScale`, `[5] steps`, `[6] shadowEnable`, `[7..9] lightXYZ`, `[10] shadowStrength`, `[11] useLumaHeight` |
| 21 | `page_curl@DeformWarp@Aul2Box_Shader` | `t0`: `frontTex`, `t1`: `backTex` / `s0`: `smp` | `[0] width`, `[1] height`, `[2] progress`, `[3] angleRad`, `[4] radiusPx`, `[5] backTint`, `[6] shadowStr`, `[7] specStr`, `[8] useBackTex`, `[9..11] pad0..pad2` |
| 22 | `flow_advect@DeformWarp@Aul2Box_Shader` | `t0`: `src`, `t1`: `flowTex` / `s0`: `smp` | `[0] width`, `[1] height`, `[2] mode`, `[3] strength`, `[4] steps`, `[5] centerU`, `[6] centerV`, `[7] brushRadius`, `[8] brushAngle`, `[9] shutterBlur`, `[10] useFlowTex`, `[11] frameSeed` |

### 3.6 `@CinematicPost`(7개)
| # | 호출명 | `t*` / `s*` | `cbuffer constant0` float별 레이아웃 |
|---:|---|---|---|
| 23 | `kawase_down@CinematicPost@Aul2Box_Shader` | `t0`: `src` / `s0`: `smp` | `[0] invW`, `[1] invH`, `[2] offset`, `[3] isPrefilter`, `[4] threshold`, `[5] softKnee`, `[6] clampMax`, `[7] pad0` |
| 24 | `kuwahara_aniso@CinematicPost@Aul2Box_Shader` | `t0`: `src`, `t1`: `tensorTex` / `s0`: `smp` | `[0] width`, `[1] height`, `[2] radius`, `[3] sharpness`, `[4] alphaEcc`, `[5] qPower`, `[6] pad0`, `[7] pad1` |
| 25 | `tonemap_color@CinematicPost@Aul2Box_Shader` | `t0`: `src` / 없음 | `[0] mode`, `[1] exposureEV`, `[2] punchySat`, `[3] outLinear`, `[4] srgbInput`, `[5] okLightness`, `[6] okChroma`, `[7] okHueRad`, `[8] tempShift`, `[9] tintShift`, `[10] contrast`, `[11] vignette` |
| 26 | `kawase_up@CinematicPost@Aul2Box_Shader` | `t0`: `lowMip`, `t1`: `highTex` / `s0`: `smp` | `[0] invW`, `[1] invH`, `[2] offset`, `[3] weight`, `[4] isFinalComposite`, `[5] origGain`, `[6..8] tintRGB`, `[9..11] pad0..pad2` |
| 27 | `kuwahara_tensor@CinematicPost@Aul2Box_Shader` | `t0`: `src` / 없음 | `[0] width`, `[1] height`, `[2] sigmaRho`, `[3] pad0` |
| 28 | `spectral_ca@CinematicPost@Aul2Box_Shader` | `t0`: `src` / `s0`: `smp` | `[0] width`, `[1] height`, `[2] strength`, `[3] centerU`, `[4] centerV`, `[5] radialPow`, `[6] tangential`, `[7] falloff` |
| 29 | `lut3d_tetra@CinematicPost@Aul2Box_Shader` | `t0`: `src`, `t1`: `lutTex` / 없음 | `[0] lutSize`, `[1] strength`, `[2] layoutMode`, `[3] pad0` |

### 3.7 `@FluidReaction`(6개)
| # | 호출명 | `t*` / `s*` | `cbuffer constant0` float별 레이아웃 |
|---:|---|---|---|
| 30 | `fluid_advect@FluidReaction@Aul2Box_Shader` | `t0`: `velTex`, `t1`: `qtyTex`, `t2`: `obsTex` / `s0`: `smp` | `[0] width`, `[1] height`, `[2] dt`, `[3] dissipation`, `[4] useMacCormack`, `[5] useObstacle`, `[6] splatU`, `[7] splatV`, `[8] splatRadius`, `[9..12] splatVal0..3`, `[13] splatActive`, `[14] isVelocity`, `[15] pad0` |
| 31 | `gray_scott@FluidReaction@Aul2Box_Shader` | `t0`: `stateTex`, `t1`: `maskTex` / 없음 | `[0] width`, `[1] height`, `[2] dt`, `[3] feed`, `[4] kill`, `[5] diffU`, `[6] diffV`, `[7] seedU`, `[8] seedV`, `[9] seedRadius`, `[10] seedActive`, `[11] useMask`, `[12] vizMode`, `[13..15] col1RGB`, `[16..18] col2RGB`, `[19] pad0` |
| 32 | `fluid_vorticity@FluidReaction@Aul2Box_Shader` | `t0`: `velTex` / 없음 | `[0] width`, `[1] height`, `[2] dt`, `[3] curlStrength` |
| 33 | `fluid_divergence@FluidReaction@Aul2Box_Shader` | `t0`: `velTex`, `t1`: `obsTex` / 없음 | `[0] width`, `[1] height`, `[2] useObstacle`, `[3] pad0` |
| 34 | `fluid_jacobi@FluidReaction@Aul2Box_Shader` | `t0`: `presTex`, `t1`: `divTex`, `t2`: `obsTex` / 없음 | `[0] width`, `[1] height`, `[2] omega`, `[3] useObstacle` |
| 35 | `fluid_project@FluidReaction@Aul2Box_Shader` | `t0`: `velTex`, `t1`: `presTex`, `t2`: `obsTex` / 없음 | `[0] width`, `[1] height`, `[2] useObstacle`, `[3] pad0` |

### 3.8 `@SDF_Raymarch3D`(1개)
| # | 호출명 | `t*` / `s*` | `cbuffer constant0` float별 레이아웃 |
|---:|---|---|---|
| 36 | `raymarch_csg@SDF_Raymarch3D@Aul2Box_Shader` | 없음 / 없음 | `[0] width`, `[1] height`, `[2] time`, `[3] scenePreset`, `[4..6] camPosXYZ`, `[7..9] camTgtXYZ`, `[10] fovDeg`, `[11] blendK`, `[12] twistAmt`, `[13] repeatSpan`, `[14] metallic`, `[15] roughness`, `[16] iridWeight`, `[17] iridThickNm`, `[18] glassIOR`, `[19] glowStrength`, `[20] lightAzim`, `[21] lightElev`, `[22] exposure`, `[23] useAgX`, `[24] bgTransparent`, `[25..27] baseRGB`, `[28..30] accentRGB`, `[31] pad0` |

### 3.9 `@FrontierGeom`(4개)
| # | 호출명 | `t*` / `s*` | `cbuffer constant0` float별 레이아웃 |
|---:|---|---|---|
| 37 | `sdf_analytic_shapes@FrontierGeom@Aul2Box_Shader` | 없음 / 없음 | `[0] w`, `[1] h`, `[2] time`, `[3] shapeType`, `[4..7] p0..p3`, `[8] smoothK`, `[9] bevelW`, `[10] neonW`, `[11] mode`, `[12..14] col1RGB`, `[15..17] col2RGB`, `[18] pad0`, `[19] pad1` |
| 38 | `sdf_bevel_neon@FrontierGeom@Aul2Box_Shader` | `t0`: `srcTex`, `t1`: `sdfTex` / `s0`: `smp` | `[0] w`, `[1] h`, `[2] bevelW`, `[3] bevelSlope`, `[4] profile`, `[5] neonW`, `[6] neonOff`, `[7] neonInt`, `[8] lAzim`, `[9] lElev`, `[10..12] cRGB`, `[13..15] lRGB`, `[16] specPow`, `[17..19] pad0..pad2` |
| 39 | `conformal_mobius_droste@FrontierGeom@Aul2Box_Shader` | `t0`: `srcTex` / `s0`: `smp` | `[0] w`, `[1] h`, `[2] mode`, `[3] r1`, `[4] r2`, `[5] branches`, `[6] twists`, `[7] zoom`, `[8] rotRad`, `[9] shiftX`, `[10] shiftY`, `[11] time` |
| 40 | `conformal_poincare_tile@FrontierGeom@Aul2Box_Shader` | `t0`: `srcTex` / `s0`: `smp` | `[0] w`, `[1] h`, `[2] pN`, `[3] qN`, `[4] zoom`, `[5] rotRad`, `[6] panX`, `[7] panY`, `[8] edgeW`, `[9] parityTint`, `[10] pad0`, `[11] pad1` |

### 3.10 `@FrontierVFX`(13개)
| # | 호출명 | `t*` / `s*` | `cbuffer constant0` float별 레이아웃 |
|---:|---|---|---|
| 41 | `bloom_karis_down@FrontierVFX@Aul2Box_Shader` | `t0`: `srcTex` / `s0`: `smp` | `[0] texelX`, `[1] texelY`, `[2] useKaris`, `[3] thresh`, `[4] softKnee`, `[5] clampMax`, `[6] pad0`, `[7] pad1` |
| 42 | `bloom_tent_up@FrontierVFX@Aul2Box_Shader` | `t0`: `lowMip`, `t1`: `highTex` / `s0`: `smp` | `[0] texelX`, `[1] texelY`, `[2] weight`, `[3] isFinal`, `[4] origGain`, `[5..7] tintRGB` |
| 43 | `cas_sharpen@FrontierVFX@Aul2Box_Shader` | `t0`: `srcTex` / 없음 | `[0] w`, `[1] h`, `[2] sharpness`, `[3] hdrMode` |
| 44 | `film_halation@FrontierVFX@Aul2Box_Shader` | `t0`: `origTex`, `t1`: `mip1Tex`, `t2`: `mip2Tex` / `s0`: `smp` | `[0] w`, `[1] h`, `[2] intensity`, `[3] tailMix`, `[4..6] wRGB`, `[7] srgbIO` |
| 45 | `bokeh_catseye@FrontierVFX@Aul2Box_Shader` | `t0`: `srcTex` / `s0`: `smp` | `[0] w`, `[1] h`, `[2] radius`, `[3] catseye`, `[4] barrelRatio`, `[5] hiBoost`, `[6] locaShift`, `[7] frameIdx` |
| 46 | `dither_stbn@FrontierVFX@Aul2Box_Shader` | `t0`: `srcTex` / 없음 | `[0] w`, `[1] h`, `[2] bits`, `[3] strength`, `[4] frameIdx`, `[5] mode`, `[6] pad0`, `[7] pad1` |
| 47 | `laplacian_reduce@FrontierVFX@Aul2Box_Shader` | `t0`: `srcTex` / `s0`: `smp` | `[0] stepX`, `[1] stepY`, `[2] pad0`, `[3] pad1` |
| 48 | `laplacian_expand_blend@FrontierVFX@Aul2Box_Shader` | `t0`: `gaCur`, `t1`: `gbCur`, `t2`: `gaLow`, `t3`: `gbLow`, `t4`: `accLow` / `s0`: `smp` | `[0] w`, `[1] h`, `[2] split`, `[3] feather`, `[4] dirX`, `[5] dirY`, `[6] maskMode`, `[7] isBase` |
| 49 | `saber_plasma_sdf@FrontierVFX@Aul2Box_Shader` | `t0`: `srcTex`, `t1`: `sdfTex` / `s0`: `smp` | `[0] w`, `[1] h`, `[2] time`, `[3] coreW`, `[4] glowSpread`, `[5] intensity`, `[6] flickerAmp`, `[7] noiseScale`, `[8] noiseAmp`, `[9] compMode`, `[10..12] cRGB`, `[13..15] gRGB` |
| 50 | `shadow_area_cone@FrontierVFX@Aul2Box_Shader` | `t0`: `srcTex` / `s0`: `smp` | `[0] w`, `[1] h`, `[2] angleRad`, `[3] lengthPx`, `[4] softness`, `[5] opacity`, `[6] falloff`, `[7] shadowOnly`, `[8..10] sRGB`, `[11] frameIdx` |
| 51 | `sapphire_glint@FrontierVFX@Aul2Box_Shader` | `t0`: `srcTex` / `s0`: `smp` | `[0] w`, `[1] h`, `[2] thresh`, `[3] intensity`, `[4] rayLen`, `[5] rays`, `[6] angleRad`, `[7] chroma`, `[8..10] tRGB`, `[11] pad0` |
| 52 | `inertial_shake_blur@FrontierVFX@Aul2Box_Shader` | `t0`: `srcTex` / `s0`: `smp` | `[0] w`, `[1] h`, `[2] dx`, `[3] dy`, `[4] rotRad`, `[5] zoom`, `[6] velX`, `[7] velY`, `[8] velRot`, `[9] shutter`, `[10] wrapMode`, `[11] frameIdx` |
| 53 | `ntsc_vhs_yiq@FrontierVFX@Aul2Box_Shader` | `t0`: `srcTex` / `s0`: `smp` | `[0] w`, `[1] h`, `[2] time`, `[3] chromaBlur`, `[4] crosstalk`, `[5] headSwitch`, `[6] trackNoise`, `[7] scanlines` |

### 3.11 `@SDF_IQ2D`(6개 — 해석적 IQ 2D SDF · CSG · Mixbox 분광 혼색 · 가이드 필터 · 조명 페이지 컬)
| # | 호출명 | `t*` / `s*` | `cbuffer constant0` float별 레이아웃 |
|---:|---|---|---|
| 54 | `sdf_iq2d_prim@SDF_IQ2D@Aul2Box_Shader` | 없음 / 없음 | `[0] w`, `[1] h`, `[2] shapeId` (`0..14`), `[3] cx`, `[4] cy`, `[5] rotRad`, `[6] scale`, `[7..10] p0..p3`, `[11] extra0`, `[12] extra1`, `[13] roundRad`, `[14] onionThick`, `[15] repeatMode`, `[16] repeatP0`, `[17] repeatP1`, `[18] outlineW`, `[19] glowRad`, `[20] glowInt`, `[21..24] fillRGBA`, `[25..27] outRGB`, `[28..30] glowRGB`, `[31] pad0` |
| 55 | `sdf_iq2d_csg@SDF_IQ2D@Aul2Box_Shader` | 없음 / 없음 | `[0] w`, `[1] h`, `[2] csgOp` (`0..6`), `[3] smoothK`, `[4] steps`, `[5] shapeA`, `[6] ax`, `[7] ay`, `[8] aSizeX`, `[9] aSizeY`, `[10] aRot`, `[11] shapeB`, `[12] bx`, `[13] by`, `[14] bSizeX`, `[15] bSizeY`, `[16] bRot`, `[17] bevelW`, `[18] lightAzim`, `[19] specStr`, `[20..22] col1RGB`, `[23..25] col2RGB`, `[26] pad0`, `[27] pad1` |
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

## Section 4 — 9종 `.aux2` Lua 브리지(97개 익스포트), `aul2box_bus.hpp` v2.0 및 `D3D11StateGuard`

### 4.1 2단계 제로 카피 디스패치 패턴(`::Dispatch`)

순수 오디오 플러그인 `AudioKit.aux2`를 제외한 8개 GPU `.aux2` 플러그인은 `obj.getpixeldata` 리드백 없이 D3D11 FP16 텍스처를 제자리에서 직접 처리합니다.

```lua
local mod = obj.module("CompKit")
if mod then
    local tok = mod.prepare_rsmb({ shutter_angle = 180, samples = 12, sensitivity = 1.0, max_blur_px = 64 })
    if tok and tok > 0 then
        obj.effect("CompKit::Dispatch", "token", tok)
    end
end
```

### 4.2 9종 `.aux2` 플러그인 Lua 익스포트 전체 목록(총 97개)

GPU 모듈 8개에 `dispatch_status(token)`이 추가되었습니다. `obj.effect` 직후 조회합니다. 0은 알 수 없음, 1은 제출됨, 2는 실행 안 됨, 3은 일부 쓰기 가능성이 있으므로 재적용하지 마세요. GfxCore_GPU의 `fluid_frame(id, width, height, paired, multigrid=false)`는 마지막 계산 프레임을 반환하며 초기값은 −1입니다.

`B.particle("animation", path)`는 `GfxCore_GPU.particle_animation(path)`를 호출합니다. 크기가 32 KiB 이하인 로컬 일반 파일(`.anm`, `.anm2`, `.txt`)의 절대 경로를 지정하세요. 반환값에는 수치 변환식, 섹션 구분 기호와 매개변수 기본값이 포함됩니다. 입력이 거부되면 빈 문자열을 반환합니다. 입자 스크립트는 사용자 코드를 실행하지 않고 수식을 해석합니다.

`B.api.gpu("lens_preset", path)` / `GfxCore_GPU.lens_preset(path)` 로컬 OFP v3 또는 AULENS 1 파일을 읽습니다. 첫 값은 성공 여부(1 또는 0)이며 표시되는 요소마다 숫자 32개가 이어집니다.

1. **`obj.module("PerfOpt")`(17개 · `PerfOpt::Dispatch`)**: `qpc_us`, `record_metric`, `record_alert`, `get_metrics`, `prepare_fast_blur`, `prepare_fast_glow`, `prepare_fast_outline`, `prepare_anime4k`, `prepare_cas`, `prepare_oklab_key`, `prepare_noise_grain`, `prepare_stats`, `get_last_stats`, `get_last_histogram`, `purge_caches`, `get_capabilities`.
2. **`obj.module("CompKit")`(14개 · `CompKit::Dispatch`, 테이블/위치 인자 겸용)**: `prepare_rsmb`(McGuire 타일 최대 속도 RSMB), `prepare_retime_mosh`(양방향 광류 보간/Datamosh), `prepare_svgf`, `prepare_ibk_key`, `prepare_bezier_roto`(다중 스플라인 베지에 Roto), `prepare_planar_track`(4점 평면 호모그래피 추적), `prepare_optical_flares`, `prepare_z_defocus`(Depth-Peel Z-Defocus), `prepare_stabilizer`, `prepare_smartvector_uv`, `prepare_laplacian_blend`, `clear_cache`, `get_capabilities`.
3. **`obj.module("GfxCore_GPU")`(19개 · `GfxCore::Dispatch`)**: `prepare_radiance_cascades`, `prepare_fluid_step`, `prepare_kawase_bloom`, `prepare_kuwahara`, `prepare_jfa_sdf`, `prepare_lut3d`, `prepare_agx_spectral`, `set_lut3d(slot, size, float_array)`, `clear_vram_cache`, `get_capabilities`.

`prepare_builtin(kind, a, b, ...) → token`

다음은 저수준 API의 모드 번호입니다. 모드 0은 투명 여백을 대칭으로 추가하고 모드 1은 대칭으로 자릅니다. a와 b는 가로와 세로 한쪽 여백의 정수 픽셀 수입니다. 모드 2는 RGB24와 휘도 유지 여부(0 또는 1), 모드 3은 밝기(0–200)와 0, 모드 4는 같은 값의 휘도와 채도(0–200)를 받습니다.

5/6은 확장 또는 크기 고정 흐림, 7/8은 중심 Y 또는 각도에 따른 사선 자르기, 9는 경계 흐림, 10은 모자이크, 11–16은 색상 이동, 17은 방향 흐림, 18은 상하 반사, 19는 중앙 원형 마스크, 20은 극좌표 변환, 21은 중앙 방사형 흐림입니다. 원형 마스크는 호스트에서 그린 원을 사용합니다. `prepare_quads`의 13은 변환한 이미지 한 장을 임시 버퍼에 그립니다. 20개 값의 기존 행에는 픽셀 UV를, 5개 값의 정점에는 정규화 UV를 사용합니다.

바인딩 후 기존 효과 이름을 사용합니다. 아래는 렌즈 흐림, 그라데이션, 볼록한 가장자리, 래스터, 물결 순서입니다. 그라데이션 색상이 −1이면 원본 색상을 유지합니다. 시간은 객체 안에서 경과한 초 단위입니다. 임의 진폭과 세로 래스터는 호스트가 처리합니다.

호출마다 한 형식을 선택합니다. 저수준 함수가 반환하는 토큰은 `B.render.submit(obj, "gfx", gfx, token)`으로 제출합니다. 일반적으로 결과를 확인하고 필요할 때 원래 경로를 사용하는 바인딩된 `obj.effect`를 권장합니다. 렌즈 흐림 반경은 0~100을 지원합니다.

```text
gfx.prepare_builtin(22, radius, 0)
gfx.prepare_builtin(23, color1, color2, centerY, width)
gfx.prepare_builtin(24, width, angle, height)
gfx.prepare_builtin(25, amplitude, wavelength, cycle, obj.time)
gfx.prepare_builtin(26, wavelength, height, speed, centerX, centerY, obj.time)
```

`prepare_quads(9, data, w, h, 0, 0, 0) → token`

`B.render.sprites(obj, vertices, alpha)`는 같은 텍스처를 쓰는 사각형 1–4096개와 전체 또는 개별 불투명도를 순서대로 처리합니다. 일반 혼합의 `tempbuffer`에서 컬링과 빌보드를 끄고 사용합니다. 모드 9의 정점 형식은 `x,y,z,u,v,alpha`입니다. `get_capabilities()`의 `sprite_draws`와 `sprite_fallbacks`로 GPU 제출과 호스트 그리기를 구분합니다.

일반 오프스크린 다각형은 `B.render.drawpoly(obj, vertices, arity, alpha)`로 한 번에 최대 16384개 정점을 처리합니다. 모드 10과 11은 색상이 있는 사각형과 삼각형을 각각 처리하며 정점은 `x,y,z,r,g,b,a` 순서의 비선곱 RGB 값입니다. 모드 12는 모드 9와 같은 형식의 텍스처 삼각형입니다. SDK 그리기를 시험하려면 `prepare_quads`의 다섯 번째 인수를 1로 설정합니다.

프레임 버퍼에 같은 도형을 반복해서 그릴 때는 `B.render.instances(obj, face, xyz, alpha)`를 사용합니다. `face`에 `{x,y,z,u,v}` 또는 `{x,y,z,r,g,b,a}` 형식의 로컬 정점 3개 또는 4개를 넣고 이동량을 `{x1,y1,z1,x2,y2,z2,...}` 순으로 나열합니다. 한 번에 삼각형 21,845개 또는 사각형 4,096개까지 처리합니다. 불투명도 기본값은 1입니다. `false`를 반환하면 일반 그리기를 사용하세요.

`B.render.drawpoly(obj, vertices, arity, alpha, order)`는 같은 평면의 도형을 기본적으로 제출 순서대로 그립니다. `"camera"`를 지정하면 Z 값이 같고 특수 혼합을 사용하는 여러 면의 첫 배치를 SDK 카메라 대기열로 보냅니다. 기본 샘플링을 사용하고 컬링과 빌보드를 꺼야 합니다. 겹친 면의 순서는 시점에 따라 바뀔 수 있습니다.

`prepare_shader(name, target, sources, constants, sampler, x, y, z) → token`

`prepare_shader(name, "object", sources, constants, sampler, x, y, z, effect_id) → token`

현재 개체에 기록하는 마지막 픽셀 처리에만 B.render.final_pixel을 사용하세요. 현재 효과 ID가 자동으로 전달됩니다. 이후 그리기나 변형 등 추가 처리가 있다면 B.render.pixel을 사용하세요.

[GfxCore 렌더링 API v1](../../NativeSrc/PublicSDK/gfxcore_render_api.h)은 다른 플러그인에서 D3D11 텍스처를 직접 받습니다. get_capabilities()에서 render_api, native_draws, script_draws, standard_draws, render_fallbacks를 확인할 수 있습니다. 플러그인을 불러온 시점부터 누적됩니다. 최상단 그룹은 지원하는 기본 도형, 이미지, 비디오 및 텍스트에 대해 draw_standard를 호출합니다. 그룹과 대상 ID, 표준 그리기를 확인합니다. 호스트의 색조 보정, 흐림, 단색화, 테두리, 모자이크, 색상 이동 처리 후 표준 그리기를 제출할 수 있습니다. 단일 평면 클리핑은 호스트의 마스크 처리를 유지합니다. 다른 영상 효과, 중첩 그룹, 복잡한 클리핑은 호스트가 처리합니다. standard_draws는 성공한 제출만 집계합니다.

개체에 기록하는 마지막 컴퓨트 셰이더에는 B.render.final_compute를 사용합니다. 플러그인 명령은 마지막 단계에서만 B.render.submit(obj, key, mod, token, start, true)로 호출합니다. 중간 텍스처나 후속 그리기가 있는 경우 마지막 인수를 생략하세요.

`prepare_shader(name, target, sources, constants, sampler, 0, 0, 0, slot, steps) → token`

픽셀 셰이더를 2~32회 실행합니다. 각 단계에서 1부터 시작하는 slot의 상수를 steps의 해당 값으로 바꾸고 출력을 다음 단계의 첫 입력 텍스처로 사용합니다.

내장 셰이더에는 `B.render.pixel(obj, ...)` 또는 `B.render.compute(obj, ...)`를 사용하세요. 실행 상태를 확인하고 네이티브 작업을 시작하지 못하면 Script2로 처리합니다.
4. **`obj.module("ParticleFX")`(7개 · `ParticleFX::Dispatch`)**: `prepare_particles`(100만 Radix 정렬 + 깊이 충돌), `prepare_clouds`, `prepare_fire_smoke`(화염/폭발/연기/깊이 안개), `prepare_mpm_2d`(256² RGB 픽셀 멜팅 MLS-MPM), `clear_cache`, `get_capabilities`.
5. **`obj.module("AudioKit_Bridge")`(6개 · `::Dispatch` 없음)**: `soundregister(path[, layer, frame, length])`, `analyze_wav_beats(path[, fps=60])`, `measure_lufs(left_pcm[, sr=48000, right_pcm])`, `live_bus()`(실시간 MIR · EBU R128 LUFS · True Peak 스냅샷), `get_capabilities`.
6. **`obj.module("Mesh3D")`(6개 · `Mesh3D::Dispatch`)**: `prepare_render(opts_tbl)`(`.glb`/`.gltf`/`.obj`/`.pmd`/`.pmx` · HDRI IBL · `weighted_oit` / `exact_oit` · PCSS · Shadow Catcher · XeGTAO · 512본/VMD/모프), `preload_mesh`, `get_mesh_info`, `clear_cache`, `get_capabilities`.
7. **`obj.module("TextVec")`(7개 · `TextVec::Dispatch`)**: `prepare_svg_lottie(opts_tbl)`(SVG2/Lottie v2), `prepare_mtsdf_text(opts_tbl)`(세로 CJK · COLRv1 · LRU 아틀라스), `prepare_shape(opts_tbl)`, `get_file_info`, `clear_cache`, `get_capabilities`.
8. **`obj.module("SmartFX")`(10개 · `SmartFX::Dispatch`)**: `prepare_anime4k(..., [onnx_path])`(4K 타일 SR), `prepare_depth_relight(..., [onnx_path])`, `prepare_matting(..., [onnx_path])`(RVM/SAM2), `prepare_denoise(..., [onnx_path])`, `prepare_frame_interp(tbl \| timestep, reset_history[, onnx_path])`(RIFE), `prepare_inpaint(tbl \| ...[, onnx_path])`(LaMa), `inspect_model(onnx_path)`, `clear_cache`, `get_capabilities`.
9. **`obj.module("ColorIO")`(9개 · `ColorIO::Dispatch`)**: `prepare_aces_grade(...)`(ACES 2.0 / 10 Log IDT × 7 ODT / `.cube` 3D LUT), `prepare_scopes`, `get_last_scope_stats`, `get_project_prefs`, `set_exr_aov_layer(layer_name)`, `list_exr_layers(path_utf8)`, `clear_cache`, `get_capabilities`.

---

### 4.3 `NativeSrc/PublicSDK/aul2box_bus.hpp` (v2.0) 및 `d3d11_state_guard.hpp` C++ SDK

`aul2box_bus.hpp`(`kBusSdkVersion = 20000u`, v1 `10200u`와 100% 하위 호환)는 **Header-Only · C++17/20 · 외부 의존성 제로 · 하드 링크 제로** 공개 SDK입니다. `GetModuleHandleW` + `GetProcAddress`만 사용하며 **`LoadLibraryW`를 절대 호출하지 않으므로** `.au2pkg` 핫 언인스톨을 방해하지 않습니다.

| 제공 모듈 | C-ABI 심볼 | RAII / 타입 헬퍼(`aul2box_bus::`) | DXGI 포맷 · 구조체 · 용도 |
|---|---|---|---|
| `GfxCore.aux2` | `GfxCore_GetStbnSRV` | `acquire_stbn_srv(dev)` | `Texture3D` 64×64×16 `R8_UNORM` 시공간 블루노이즈 |
| `Mesh3D.aux2` | `Mesh3D_GetLastDepthSRV` / `NormalSRV` / `MotionSRV` / `ObjectIdSRV` | `acquire_3d_depth_srv` / `3d_normal` / `3d_motion` / `3d_object_id` | `R32_FLOAT` 3D 깊이 · 법선 · 모션 벡터 · Object ID / Cryptomatte |
| `SmartFX.aux2` | `SmartFX_GetLastDepthSRV` / `NormalSRV` / `MatteSRV` | `acquire_ai_depth_srv` / `acquire_best_depth_srv` / `normal` / `matte` | 단안 깊이 · 표면 법선 · 전경 소프트 매트 |
| `CompKit.aux2` | `CompKit_GetLastFlowSRV` | `acquire_flow_srv(dev)` | `R16G16_FLOAT` / `R32G32_FLOAT` 양방향 광류 벡터 |
| `ColorIO.aux2` | `ColorIO_GetLut3DSRV` | `acquire_color_lut3d_srv(dev)` | `Texture3D` 활성 `.cube` 3D LUT SRV |
| 각 AOV 제공자 | `Aul2Box_GetAovMeta` | `get_aov_meta` / `get_3d_aov_meta` / `get_ai_aov_meta` / `get_comp_aov_meta` | **`Aul2AovMeta`**(`struct_size`, `frame_id`, `width`, `height`, `flags` [`kAovFlag*`], `depth_near`, `depth_far`, `view_proj[16]`, `gpu_time_ms`) |
| `AudioKit.aux2` | `AudioKit_GetLiveBus` | `get_audio_live_bus(&bus)` | **`Aul2AudioLiveBus`**(`struct_size`, `frame_id`, `rms`, `peak`, `lufs_momentary`, `lufs_short`, `bass`, `mid`, `treble`, `beat`, `onset`, `bpm`, `pitch_hz`) |
| `PerfOpt.aux2` | `Aul2Box_BusRegisterPluginV2` / `PerfOpt_ReportGpuMetrics` / v1 3함수 | `register_plugin_v2` / `ScopedMemoryConsumer` / `report_gpu_metrics` / `report_metrics` | v2 플러그인 등록(v1 자동 폴백) · 협력 VRAM 회수 · 실제 하드웨어 GPU 밀리초 계측 보고 |

- **`Aul2GpuTimerRing` / `ScopedGpuTimer`**(`aul2box_bus.hpp`): 3슬롯 논블로킹 D3D11 하드웨어 GPU 타임스탬프 쿼리 링(`D3D11_ASYNC_GETDATA_DONOTFLUSH` 엄수 · 파이프라인 스톨 제로, `last_ms()` / `ema_ms()` / 디바이스 변경 자동 재초기화).
- **`D3D11StateGuard`**(`NativeSrc/PublicSDK/d3d11_state_guard.hpp`): IA / VS / GS / HS / DS / PS / CS(UAV 카운터 보존) / RS(16 뷰포트·시저) / OM 전 스테이지를 RAII로 저장·복원하며 파괴적인 `ClearState()` 없이 `unbind_hazards()` · `unbind_compute_io()` · `flush_vram_reclaim()`을 제공합니다.

> **소유권 및 상태 복원 계약(Bus SDK v1.1+ / v2.0)**: 모든 `*_GetLast*SRV`는 제공자 내부 뮤텍스 보호 하에 `AddRef()`된 소유 포인터를 반환하며, `acquire_*_srv(dev)`가 `ScopedSrvRef::attach`로 소유권 인수 · 동일 `ID3D11Device` 검증 · 스코프 종료 시 `Release()`를 자동 처리합니다. `func_proc_video`에는 반드시 `D3D11StateGuard`를 적용하세요.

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
    g_consumer->register_now("MyPlugin", &on_pressure, eng); // register_plugin_v2 자동 호출
}

void uninit_bus() { // 반드시 UninitializePlugin에서 명시 해제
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
    // ... Compute Shader 실행 ...
    guard.unbind_compute_io();
    aul2box_bus::report_gpu_metrics("MyPlugin.Render", 45.0, g_gpu_timer.last_ms(), 0.0, 1, 0);
}
```

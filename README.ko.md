[English](README.md) | [简体中文](README.zh-CN.md) | [日本語](README.ja.md) | [한국어](README.ko.md) | [GitHub 저장소](https://github.com/nsYW/Aul2Box) | [Releases](https://github.com/nsYW/Aul2Box/releases) | [Issues](https://github.com/nsYW/Aul2Box/issues)

# Aul2Box｜AviUtl2 영상 제작 도구 모음 — 3D, 입자, 모션 그래픽, GPU 효과 및 개발자 SDK

[![Platform](https://img.shields.io/badge/Platform-Windows%20x64-0078D6?style=flat-square)](https://github.com/nsYW/Aul2Box)
[![AviUtl2](https://img.shields.io/badge/AviUtl2-v2.00%20beta35%2B-6C5CE7?style=flat-square)](https://github.com/nsYW/Aul2Box/releases)
[![Native](https://img.shields.io/badge/C%2B%2B20%20%7C%20AVX2%20%7C%20D3D11%20FP16-340%20Exports%20%2F%20616%20GPU%20Shaders-00B894?style=flat-square)](Docs/ko/API_REFERENCE.md)
[![License: MIT](https://img.shields.io/badge/License-MIT-FDCB6E?style=flat-square)](LICENSE)

Aul2Box는 AviUtl ExEdit2(AviUtl2)용 **네이티브 바이너리 11개**(`QuickFX.aux2` 포함 `.aux2` 플러그인 10개 + `aul2box_core.mod2`)와 **스크립트 항목 157개**를 제공합니다. 합성, 색보정, 텍스트 애니메이션, 3D 렌더링, 입자 시뮬레이션과 오디오 분석에 사용할 수 있습니다.

[프리셋과 예제](Examples/Gallery.html) · 편집 가능한 프로젝트 18개와 QuickFX 프리셋 255개를 ABX 번호로 검색하세요. 08과 13에는 깜빡임이 있습니다.

**Aul2Box**에는 이식 및 재제작한 효과가 있습니다. 플러그인 9개의 패널과 네이티브 필터는 해당 메뉴의 **GfxCore**에서 선택합니다. 내장 셰이더를 빌드하려면 Python 3.9 이상과 Windows SDK의 fxc가 필요합니다.

**GfxCore 자동 출력**

AviUtl2 2.1.18 이상에서 지원되는 영상 효과나 Script2 픽셀 셰이더가 표준 그리기 직전에 실행되면 FP16 이미지를 직접 합성할 수 있습니다. 메뉴 조작이나 출력 필터 추가가 필요 없습니다. 레이어 1 전체가 비어 있고 표시 및 잠금 해제 상태이면 Mesh3D가 그룹 제어와 표준 그리기를 사용하는 하위 미디어용 그룹 제어를 하나 추가합니다. 프로젝트가 수정된 상태가 되며 저장하면 그룹 제어도 남습니다. 실행 취소하거나 삭제하면 프로젝트를 다시 열 때까지 해당 장면에 추가하지 않습니다. 복잡한 클리핑과 지원하지 않는 합성은 AviUtl2가 처리합니다.

공유 그룹은 내장 영상 효과 47종과 내장 애니메이션 16종을 처리한 뒤 도형, 이미지, 동영상, 텍스트, 장면 및 오디오 파형을 합성할 수 있습니다. 단순한 2D 클리핑에서는 위쪽 개체의 8비트 알파 마스크도 생성합니다. 내장 효과와 Lua 실행은 계속 AviUtl2가 담당합니다.

레이어 1이 사용 중일 때도 Aul2Box 효과와 개체 9종이 추가로 영상 처리 마지막 단계에서 완성된 단일 이미지를 GfxCore에 직접 전달할 수 있습니다. 뒤에 영상 효과가 더 있으면 AviUtl2가 처리를 이어갑니다.

실행 환경 · AviUtl2 x64 beta35+ (`RequiredVersion() == 2003500`) · LuaJIT 2.1 · Direct3D 11 FP16 HDR

[실제 호스트 프레임 비교(중국어)](Docs/zh-CN/HOST_VALIDATION.md) · [검증 및 성능 데이터(중국어)](Docs/zh-CN/DEEP_VALIDATION.md)

---

## 효과 미리보기

| [03 · 만상 입자](Examples/03_3D_Particles_Voxel_Audio.aup2) | [17 · 동역학 실험실](Examples/17_Dynamics_Lab.aup2) | [18 · 3D 스튜디오](Examples/18_3D_Studio.aup2) |
| --- | --- | --- |
| ![만상 입자](Examples/Previews/facets.gif) | ![동역학 실험실](Examples/Previews/orbit.gif) | ![3D 스튜디오](Examples/Previews/film.gif) |

예제 설정으로 따로 렌더링한 미리보기입니다. 제목을 클릭해 프로젝트를 여세요.

## 비주얼 쇼케이스 갤러리(실제 GPU 렌더링)

Aul2Box의 네이티브 D3D11 FP16 및 HLSL 5.0 파이프라인이 GPU에서 직접 렌더링한 결과물입니다:

| 2D 해석적 SDF · CSG · Mixbox 분광 안료 혼색 | HDR 2D Radiance Cascades GI · ACES 2.0 시네마 보정 |
| :---: | :---: |
| ![2D SDF · CSG · Mixbox 쇼케이스](Docs/assets/showcase_2d_sdf_jigsaw.png) | ![HDR GI · ACES 2.0 쇼케이스](Docs/assets/showcase_hdr_cinema_gi.png) |
| **하드웨어 4×MSAA 3D PBR + 100만 기수 정렬 GPU 파티클** | **4경로 LDS GPU 비디오 스코프 & 실시간 오디오 MIR / LUFS** |
| ![3D PBR & GPU 파티클 쇼케이스](Docs/assets/showcase_3d_pbr_particles.png) | ![GPU 스코프 & 오디오 MIR 쇼케이스](Docs/assets/showcase_scopes_audio.png) |

---

## 아키텍처

1. **`Script/aul2box.lua`** (`local B = require("aul2box")`) — LuaJIT 2.1 수학, 기하, 색채 및 물리 라이브러리입니다. `B.common` (24) / `B.api` (48). `B.pga`, `B.bishop_frame`, `B.nurbs`, `B.clothoid`, `B.spring`, `B.mpm`, `B.opt`, `B.bus`, `B.mixbox`, `B.layout2d`, `B.phys2d` · Oklab/Oklch, JzAzBz, CIEDE2000, AgX, Philox, PCG32, OpenSimplex2S.
2. **`Script/aul2box_core.mod2`** — C++20/AVX2 코어는 `B.core()`를 통해 함수 **221**개를 제공합니다. Lua를 정적으로 연결하지 않습니다. 곡선 일괄 계산, 모션, Boids, 입자 비행 및 방출 궤적 계산은 이미 로드된 LuaJIT.dll의 독립된 상태를 사용합니다. Lua로도 계산할 수 있습니다.
3. **`Script/@Aul2Box_Shader.anm2`** — `--hidemenu` 섹션 12개, 셰이더 76개. 전체 44개 Script2 파일 합계 **432**개 인라인 HLSL 5.0 셰이더(**417** `ps_5_0` + **15** `cs_5_0`, 전체 합계 **616**개 GPU 셰이더), `fxc.exe /WX /Ges /O3` 전건 0 오류 · 0 경고

```mermaid
flowchart LR
    subgraph ScriptCore["통합 Script2 코어 (Script/)"]
        Lua["aul2box.lua<br/>B.common · 24 / B.api · 48"]
        Mod["aul2box_core.mod2<br/>C++20 / AVX2 221개 함수"]
        Shd["@Aul2Box_Shader.anm2<br/>12섹션 / 76개 HLSL 5.0"]
    end

    subgraph UserScripts["43개 사용자 Script2 (157개 선택 항목)"]
        Pack["[Aul2Box_Pack]<br/>30개 @Aul2Box_* (157 통합 섹션)"]
        ExP["[ExEdit_Plus]<br/>5개 @ExEdit_Plus (55섹션)"]
        CompS["플러그인 연동 스크립트 8개"]
    end

    subgraph NativeAux["10종 네이티브 .aux2 플러그인 (119개 Lua 브리지 / 184개 DXBC)"]
        Gfx["GfxCore.aux2<br/>STBN 블루노이즈 / GI / Bloom"]
        Perf["PerfOpt.aux2<br/>고속 필터 / 모니터 / VRAM 제어"]
        Audio["AudioKit.aux2<br/>AVX2 DSP / LUFS / BPM"]
        Mesh["Mesh3D.aux2<br/>4xMSAA PBR / 3D Depth"]
        Smart["SmartFX.aux2<br/>AI Depth / Normal / Matte"]
        Part["ParticleFX.aux2<br/>1M 파티클 / MLS-MPM / 구름·화염"]
        Comp["CompKit.aux2<br/>광류 RSMB / Z-Defocus / IBK"]
        Color["ColorIO.aux2<br/>ACES 2.0 / 비디오 스코프 / EXR"]
        TextV["TextVec.aux2<br/>SVG / Lottie / MTSDF"]
        Quick["QuickFX.aux2<br/>런처 / 255 프리셋 / 제어 센터"]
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
    Perf -.->|협력 VRAM 회수 & 계측 버스| NativeAux
```

---

## 네이티브 모듈과 제로 카피 GPU 버스 (v2.0)

x64 네이티브 바이너리 **11**개(`.aux2` 플러그인 10개 + `aul2box_core.mod2`)가 함수 **340**개를 제공합니다(코어 221개, 플러그인 119개). **616** GPU 셰이더 = **432** HLSL + **184** DXBC.

Mesh3D는 공유 그룹에서 조건을 충족하는 객체를 그립니다. GfxCore는 스크립트의 일부 내장 효과 호출과 오프스크린 입자 묶음을 처리합니다. 프로젝트 실행, 나머지 내장 효과와 Lua 가상 머신은 AviUtl2가 관리합니다.

`NativeSrc/PublicSDK/aul2box_bus.hpp` · Depth / Normal / Matte / Flow / STBN / 3D LUT

| 파일 | 스크립트 모듈 | 함수 | DXBC | 기능 |
|---|---|---:|---:|---|
| `Script/aul2box_core.mod2` | `aul2box_core` | 221 | 0 (AVX2/SSE2) | 3D PBR, BVH, AVX2, XPBD, 2D MLS-MPM, Shewchuk, DCT-II Poisson, Helmholtz, CDT, SVG, FFT, Canny, RANSAC, IK, A*, ORCA, WFC |
| `Plugin/GfxCore/GfxCore.aux2` | `GfxCore_GPU` | 24 | 18 | 2D Radiance Cascades GI · Jimenez 13-Tap Bloom · MacCormack 유체 · JFA SDF · Kuwahara · 7파장 색수차 · AgX · 3D LUT. **STBN 블루노이즈 & `Aul2AovMeta` 공급** |
| `Plugin/PerfOpt/PerfOpt.aux2` | `PerfOpt` | 17 | 16 | **실측 D3D11 GPU 타임스탬프(`Aul2GpuTimerRing`) + DXGI `Trim()`** · Bus v2 · 고속 필터 6종 · 1.2 KB GPU 리덕션 · 성능 모니터 도킹 창 · 타임라인 감사 |
| `Plugin/AudioKit/AudioKit.aux2` | `AudioKit_Bridge` | 7 | 1 | **8밴드 EQ** · **O(1) 4× True-Peak 리미터** · **FFT 컨볼루션 리버브** · **스펙트럼 디노이즈** · **실시간 LUFS 도킹 & MIR 버스(`AudioKit_GetLiveBus`)** · WSOLA · Undo 지원 BPM 자동화 |
| `Plugin/Mesh3D/Mesh3D.aux2` | `Mesh3D` | 12 | 44 | 4×MSAA PBR · **HDRI IBL** · **PCSS 소프트 그림자** · **Shadow Catcher** · **XeGTAO** · **512본 / VMD / 모프**(`.glb`/`.gltf`/`.obj`/`.pmd`/`.pmx`). **3D Depth & Normal 공급** |
| `Plugin/SmartFX/SmartFX.aux2` | `SmartFX` | 10 | 21 | **제로 카피 D3D11↔D3D12 DirectML** · **RVM** 비디오 매팅 · **RIFE** 프레임 보간 · **SAM2** 분할 · **LaMa** 인페인팅 · **4K 타일 초해상도** · Anime4K-v4 · 단안 깊이 3D 리라이팅. **Depth / Normal / Matte 공급** |
| `Plugin/ParticleFX/ParticleFX.aux2` | `ParticleFX` | 7 | 38 | **100만 기수 정렬 GPU 파티클 + 깊이 충돌** · **256² RGB 픽셀 멜팅 2D MLS-MPM** · Nubis 3D 구름 · 화염/연기 · 갓레이 안개. **Depth & STBN 소비** |
| `Plugin/CompKit/CompKit.aux2` | `CompKit` | 14 | 34 | **McGuire 타일 최대 속도 RSMB** · **양방향 광류 보간** · **4점 평면 트래커** · **다중 스플라인 Roto** · **Depth-Peel Z-Defocus** · SVGF · IBK · 광학 플레어 · SmartVector · 라플라시안 블렌드. **Flow 공급** |
| `Plugin/ColorIO/ColorIO.aux2` | `ColorIO` | 19 | 4 | **ACES 2.0** · **`.cube` 3D LUT**(`ColorIO_GetLut3DSRV`) · **OpenEXR ZIP 압축 & 다층 AOV** · 10 Log IDT × 7 ODT · 4경로 LDS GPU 비디오 스코프 도킹 · 무손실 `.exr`/`.hdr`/`.pfm` |
| `Plugin/TextVec/TextVec.aux2` | `TextVec` | 9 | 8 | **SVG2 / Lottie v2**(4×MSAA HDR + 드롭 지원) · **세로쓰기 CJK** · **COLRv1** · **LRU 아틀라스** · DirectWrite 가변 폰트 · 4ch 해석적 MTSDF 텍스트 · MG 셰이프 레이어 |
| `Plugin/QuickFX/QuickFX.aux2` | — | 0 | 0 | **통합 QuickFX 런처 및 제어 센터 도킹 창**(`Ctrl+Space` 4개 언어·병음 퍼지 검색, **255**개 원클릭 프리셋, 플러그인 토글 및 뷰 바로 가기) |

---

## 하드웨어 실측 벤치마크(RTX 50 시리즈) · 1920×1080 FP16

NVIDIA GeForce RTX 50 시리즈 · 32.0.16.2147 · MSVC 19.52 x64 Release · D3D11 FL 11_1 · Debug Layer ON

단일 효과만 측정하며 타임라인 재생, 다른 효과와의 합성 및 인코딩은 제외합니다. ColorIO는 4회 예열 후 32회 측정한 P50 / P95 값입니다. 동기화 측정에는 읽기 완료를 위한 다음 제출도 포함됩니다.

| 모듈 및 테스트 부하 | 해상도 / 규모 | 실측 시간 | 측정 범위 |
|---|---|---:|---|
| `PerfOpt.aux2` FidelityFX CAS(18×18 LDS HDR) | 1920×1080 FP16 | 0.089 ms | 동기화 배치 평균 (n=10) |
| `GfxCore.aux2` Jimenez 13-Tap 6-Mip Bloom | 1920×1080 FP16 | 0.206 ms | 동기화 배치 평균 (n=10) |
| `Mesh3D.aux2` 4×MSAA PBR + 2048² 소프트 그림자 | 1920×1080 FP16 | 0.476 ms | 동기화 배치 평균 (n=20) |
| `ColorIO.aux2` Scopes | 1920×1080 stride=1 | 0.0349 / 0.1607 ms | CPU 제출 |
| `ColorIO.aux2` Scopes | 1920×1080 stride=1 | 0.0695 / 0.1871 ms | GPU 타임스탬프 |
| `ColorIO.aux2` Scopes | 1920×1080 stride=1 | 0.2323 / 0.5885 ms | 동기화 읽기 |
| `CompKit.aux2` Burt-Adelson 5단계 라플라시안 블렌드 | 1920×1080 FP16 | 0.266 ms | 동기화 배치 평균 (n=10) |
| `ParticleFX.aux2` GPU 파티클(262,144개) | 1920×1080 FP16 | 0.388 ms | GPU 타임스탬프 평균 |
| `CompKit.aux2` 4단계 GPU 광류 + RSMB | 1920×1080 FP16 | 0.501 ms | 동기화 배치 평균 (n=8) |
| `ParticleFX.aux2` GPU 파티클(1,048,576 / 1M개) | 1920×1080 FP16 | 0.865 ms | GPU 타임스탬프 평균 |
| `ParticleFX.aux2` GPU 2D MLS-MPM(65,536 Snow SVD 입자) | 256×256 격자 / 1080p | 1.679 ms | GPU 타임스탬프 평균 |
| `ParticleFX.aux2` 3D 볼류메트릭 구름(48스텝) | 1920×1080 FP16 | 0.937 ms | GPU 타임스탬프 평균 |

---

## Script2 스크립트 및 언어 팩

**43** 사용자 스크립트 · **157** 선택 항목 · **363** 효과 키 · UTF-8

- `Script/[Aul2Box_Pack]/` — **30** / **157** (`.anm2` 19/126 · `.obj2` 8/19 · `.scn2` 1/1 · `.cam2` 1/7 · `.tra2` 1/4) · `--select` + `--group@` + `--hide@`
- `Script/[ExEdit_Plus]/` — **5** / **55** (`.anm2` 25 · `.obj2` 15 · `.cam2` 3 · `.scn2` 10 · `.tra2` 2) · 기존 프로젝트 전용
- 플러그인 연동 스크립트 8개 · `ColorIO_ACES`, `CompKit_ProFX`, `GfxCore_Render`, `Mesh3D_HardwarePBR`, `ParticleFX_GPU`, `PerfOpt_ProfilerHUD`, `SmartFX_NeuralFX`, `TextVec_Motion`
- 20 `.aul2` · 4 × 5 (`Default` 日本語 / 简体中文 / English / 한국어) · 메뉴, 설정, 패널과 툴팁은 표시 언어를 따르며 프로젝트 키는 일본어로 유지됩니다.

### 대표 워크플로

- **[투영 및 재질 레이어](Docs/zh-CN/PROJECTION_LAYERS.md)** 는 기본 도형에서 파면·점군·구면 재질·수중 산란을 생성하고 텍스트 겹쳐 찍기 및 Mesh3D 법선 재조명을 수행합니다.
- **만상 입자**는 현재 이미지를 연속으로 방출합니다. 원본 배경과 선, 면은 기본으로 숨깁니다. ‘효과 조합’에서 12가지 효과를 선택할 수 있습니다. 기존 프로젝트의 외부 효과와 입자 출력도 유지됩니다.
- **[수명 곡선 모드](Docs/ko/PARTICLE_ANIMATION.md)**에서 불꽃 감속, 연기 확산, 순간 폭발, 회전 반전을 선택할 수 있습니다. ‘만상 입자 수명과 힘’을 본체 바로 앞에 추가하면 생성, 중간, 소멸 시점별로 크기, 불투명도, 속도와 회전을 조정할 수 있습니다.
- **[연동 예제](Examples/Rigs/README.md)** · Compound Paths / Contact Cascade / Spatial Relay
- **공간 이펙트 필드**는 8가지 필드를 공유 슬롯에 전송합니다. 직육면체를 움직여 획과 복제본의 등장 순서를 조절하거나 각 입자의 경로를 바꿀 수 있습니다.
- **제로 카피 GPU 휘도 맵 전달 & 통합 하프톤 · 다각 마스크 엔진(`@Aul2Box_Mask.anm2`)**：임의 레이어에 `@輝度マップ保存`을 적용해 `cache:aul2_luma_1..16`에 제로 카피로 저장하고, 다른 레이어의 통합 **`@ハーフトーン抜`**(8종 `fwidth` 해석적 하프톤 / 휘도 맵 연동 5종 다각 모자이크 마스크 / 3~16꼭짓점 다각형 부분 효과) 및 `@図形マスク`에서 `t1` 텍스처로 직접 구동할 수 있습니다. `@高度合成`(48종 HDR 블렌드 + BFS 투명 버킷 채우기 + 체크무늬 투명 + 색 추출) · `@特殊クリップ`(경계 노이즈 블러 포함) · `@筆跡マスク` · `@背景差分抜` · `@滑らか縁取`도 완비했습니다.
- **통합 HDR GI · 광학 플레어/리라이팅 · 시네마 보정 · 보케/모션블러 & 크로스 레이어 버스**：`@2D間接光`(GfxCore Radiance Cascades GI + JFA SDF + 2.5D GTAO), `@光学フレア`(광학 렌즈 플레어/아나모픽/2.5D PBR 리라이팅+홍채/글로우 리라이팅/프리즘 헤일로), `@シネマ調色`(AgX/GfxCore 시네마 포스트/클래식 RGB/단색·듀오톤/이방성 Kuwahara·그레인), `@レンズボケ`(박막 렌즈/카메라 DOF/틸트시프트/깊이 맵/커스텀 이미지 커널 보케), `@動感ブラー`(방향/방사/회전/자동 속도 추종/단측), `@画素3D展開`(6면 복셀/3D 파편 산란/레트로 2.5D/다층 돌출), 공유 3D 광원 버스(`@3D光源` → `@3D材質光`), 확장 크로스 레이어 버스(`@レイヤ連動駆動` · `@座標レイアウト槽` · `@バス追従配置` · `@共有バッファ` 링 버퍼/복제 링크 · `@中点無視設定` → `@中点無視`), 시각 멀티 베지에 궤도 에디터(`@ベジェ軌道` → `@ベジェ速度`)를 제공합니다.
- **통합 랜덤 트리거 · 만화/CMYK 툰 · 유체/XPBD/10만 파티클/SDF/MIR · 퍼펫 & UI/도형 생성**：`@ランダムフィルタ`(2임계치+간격 통합 엔진, 7종 프리셋: 랜덤 래스터/랜덤 색수차/Twitch/자동 미러 랜덤 밴드/랜덤 점멸·확대/커스텀 임계/랜덤 단색화), `@質感トゥーン`(만화 툰/CMYK 4판 인쇄 망점/단색 망점/문자 망점/투명 판정 도형 배치), `@パペット`(2~12핀 개별 강성/깊이/버스 연동/경계 고정 MLS), `@光学波紋`(난류 워프·기하 소용돌이 통합) & `@流体反応`(2D 유체·Gray-Scott), `@2D剛体`(강체+XPBD 파쇄/천/연체), `@10万粒子`(10만 AVX2+와류/Boids/SPH+SDF 충돌+RMF 리본), `@3Dモデル`/`@基本3D立体`(DQ 비틀림 링+PBR+SDF 레이마칭 CSG+26면체/큐브 격자), `@棒スペクトル`/`@3D立体波形`(84대역 CQT/12음 크로마그램/3D 파도 격자/구면 오디오 입자), `@色取得`(레이어 간 Oklab 팔레트 버스), 7섹션 통합 TA 텍스트 스위트(`@Aul2Box_Text.anm2`: `@TA定番演出` · `@TA空間場`) + 일본어 IME/아테지 타이핑(`@打鍵変換`) · 글자별 자유 배치(`@自在文字配置`), 19섹션 절차적 도형/UI/타임라인/스프라이트 폰트(`@Aul2Box_GFX.obj2`)를 제공합니다.
- **2D MLS-MPM** · 액체, 젤리, 눈, 모래 · `@連続体MPM` / `@粒子化崩解` / `B.mpm` / `ParticleFX.aux2`

---

## 설치 방법

[GitHub Releases](https://github.com/nsYW/Aul2Box/releases)에서 릴리스 패키지를 다운로드한 뒤 **압축을 풀지 않고 `Aul2Box_v1.0.1.au2pkg.zip`을 AviUtl2 메인 창에 끌어다 놓으세요**. 안내에 따라 설치를 확인한 후 AviUtl2를 다시 시작합니다.

| 패키지 파일 | 포함 내용 | 사용 방법 |
|---|---|---|
| **`Aul2Box_v1.0.1.au2pkg.zip`**(**통합 설치 패키지**) | 네이티브 바이너리 11개(`.aux2` 플러그인 10개 + `aul2box_core.mod2`) + 전체 스크립트 및 `aul2_lib` 모듈 19개(`aul2box.lua` / `aul2_sdk.lua` / `@Aul2Box_Shader.anm2` / 30 `[Aul2Box_Pack]` / 5 `[ExEdit_Plus]` / 연동 스크립트 8개) + 4개 언어 `.aul2` 팩 20개 + QuickFX 프리셋 255개 + `perfopt_cli.py` + 사용자 매뉴얼 | AviUtl2 창에 그대로 끌어다 놓아 모든 구성 요소를 한 번에 설치 |
| **`Aul2Box_Examples_v1.0.1.zip`**(**선택 예제 모음**) | 편집 가능한 `.aup2` 예제 프로젝트 25개(`Examples/` + `Examples/Rigs/`), `Gallery.html`, 미리보기 애니메이션, SDK 샘플, `README*.md` | 원하는 폴더에 압축을 풀어 `C:\ProgramData\aviutl2\`를 어지럽히지 않고 `.aup2` 프로젝트를 자유롭게 열람 |

> 소스에서 직접 빌드할 때는 `python Tools/package_au2pkg.py --tier perfopt`로 PerfOpt 단독 패키지(`Aul2Box_PerfOpt_v1.0.1.au2pkg.zip`)도 생성할 수 있습니다.

### AviUtl2 데이터 폴더

`aviutl2.exe` 옆에 `data\` 폴더가 있으면 해당 폴더를 사용하고, 없으면 `C:\ProgramData\aviutl2\`를 사용합니다. `Plugin`과 `Script` 아래에는 하위 폴더를 한 단계만 둡니다.

---

## 런타임 격리 및 보안 강화

- 공식 `aviutl2_sdk` C ABI를 사용하며 바이너리 후킹, 메모리 패치, 고정 오프셋에 의존하지 않습니다.
- GPU 플러그인 8개가 `D3D11StateGuard`로 렌더링 상태를 복원합니다. 내보내기 중에는 PerfOpt가 백그라운드 모니터링을 줄입니다.
- `/MT /GS /sdl /guard:cf /CETCOMPAT` · ASLR / DEP · CPUID / AVX2 · 비정상 입력 테스트 252/252 통과

---

## 예제, LuaLS, 빌드 및 검증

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

- **데모 프로젝트(`Examples/`)**: [`01_2D_MotionGraphics_Showcase.aup2`](Examples/01_2D_MotionGraphics_Showcase.aup2), [`02_HDR_Cinema_Color_Lighting.aup2`](Examples/02_HDR_Cinema_Color_Lighting.aup2), [`03_3D_Particles_Voxel_Audio.aup2`](Examples/03_3D_Particles_Voxel_Audio.aup2)를 AviUtl2에서 바로 열어 효과를 체험할 수 있습니다. [예제 안내](Examples/README.md)
- **제로 락인 서드파티 SDK(`Script/aul2_sdk.lua`)**: `local ok, aul2 = pcall(require, "aul2_sdk"); local obj = ok and aul2.wrap(obj) or obj`(선택 `{ accelerate = true }`)로 기본 `obj.*`에 고속 필터 · 쿼드 일괄 그리기 · 3D 카메라/조명 · 오디오 · 프레임 공유와 `aul2.math`/`aul2.engine`을 비침습 통합하며 미설치 환경에서는 자동 폴백됩니다([API 레퍼런스](Docs/ko/API_REFERENCE.md)).
- **VS Code LuaLS 자동 완성(`Tools/LuaLS/`)**: 루트 `.luarc.json`이 기본 구성되어 있어 VS Code로 열면 `obj.*`, `B.*`, `aul2box_core`, 9종 `.aux2` 모듈의 자동 완성과 타입 검사가 즉시 활성화됩니다.

```powershell
.\Tools\build_all.ps1 -RunTests
python Tools/verify_all.py --warp --require-luajit
python Tools/test_compat.py
python Tools/au2_sync_check.py
python Tools/perfopt_cli.py audit-scripts "Script"
python Tools/perfopt_cli.py audit-binaries "Plugin"
```

---

## 문서 안내

- [사용자 매뉴얼](Docs/ko/USER_MANUAL.md)
- [API 레퍼런스](Docs/ko/API_REFERENCE.md)
- [스크립트 작성 및 최적화 가이드](Docs/ko/SCRIPT_AUTHORING_GUIDE.md)
- [MIT License](LICENSE)

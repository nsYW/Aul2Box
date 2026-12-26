[English](README.md) | [简体中文](README.zh-CN.md) | [日本語](README.ja.md) | [한국어](README.ko.md) | [GitHub 저장소](https://github.com/nsYW/Aul2Box) | [Releases](https://github.com/nsYW/Aul2Box/releases) | [Issues](https://github.com/nsYW/Aul2Box/issues)

# Aul2Box — AviUtl2 통합 네이티브 플러그인 · Script2 · GPU 셰이더 툴박스

[![Platform](https://img.shields.io/badge/Platform-Windows%20x64-0078D6?style=flat-square)](https://github.com/nsYW/Aul2Box)
[![AviUtl2](https://img.shields.io/badge/AviUtl2-v2.00%20beta35%2B-6C5CE7?style=flat-square)](https://github.com/nsYW/Aul2Box/releases)
[![Native](https://img.shields.io/badge/C%2B%2B20%20%7C%20AVX2%20%7C%20D3D11%20FP16-300%20Exports%20%2F%20467%20GPU%20Shaders-00B894?style=flat-square)](Docs/ko/API_REFERENCE.md)
[![License: MIT](https://img.shields.io/badge/License-MIT-FDCB6E?style=flat-square)](LICENSE)

**Aul2Box**는 **AviUtl ExEdit2(AviUtl2 / x64 / LuaJIT 2.1 / Direct3D 11 FP16 프리멀티플라이드 선형 HDR)** 환경을 위해 처음부터 통합 설계하고 완전히 재작성한 올인원 영상·VFX·모션그래픽 제작 스위트입니다. 9종의 네이티브 `.aux2` 플러그인, C++20/AVX2 핵심 스크립트 모듈, 통합 LuaJIT 라이브러리, HLSL 5.0 셰이더 라이브러리, 그리고 40개의 Script2 사용자 스크립트(**264개 선택 항목 / 275개 전체 효과 키**)를 단일 아키텍처로 결합했습니다.

모든 네이티브 바이너리(총 10개 모듈)는 공식 `aviutl2_sdk`의 C ABI에만 엄격히 준거하여 빌드되었으며, **바이너리 후킹 0건 · 메모리 패치 0건 · 정적 `/MT` 런타임 · Windows 시스템 DLL 단독 의존 · `RequiredVersion() == 2003500`**을 달성했습니다.

> **자동 한국어 로컬라이징(`Language\한국어.*.aul2`)**：`Script\[Aul2Box_Pack]\` 내 **28개 `@Aul2Box_*` 파일(202개 「코어 엔진 + 프리셋」 통합 `@Section` 서브 스크립트, `--select` + `--group@` + `--hide@` 동적 UI)**은 프로젝트 파일(`.aup2`)의 다국어 호환성을 위해 내부적으로 정식 일본어 섹션 키를 사용하며, AviUtl2 표시 언어를 **한국어**로 설정하면 동봉된 20개 4개 국어 차분 `.aul2` 팩(`Default`/`English`/`简体中文`/`한국어` × 5팩)이 모든 스크립트 이름·파라미터·툴팁·플러그인 메뉴·도킹 패널을 자동으로 한국어화합니다.

---

## 비주얼 쇼케이스 갤러리(실제 GPU 렌더링)

Aul2Box의 네이티브 D3D11 FP16 및 HLSL 5.0 파이프라인이 GPU에서 직접 렌더링한 결과물입니다:

| 2D 해석적 SDF · CSG · Mixbox 분광 안료 혼색 | HDR 2D Radiance Cascades GI · ACES 2.0 시네마 보정 |
| :---: | :---: |
| ![2D SDF · CSG · Mixbox 쇼케이스](Docs/assets/showcase_2d_sdf_jigsaw.png) | ![HDR GI · ACES 2.0 쇼케이스](Docs/assets/showcase_hdr_cinema_gi.png) |
| **하드웨어 4×MSAA 3D PBR + 100만 기수 정렬 GPU 파티클** | **4경로 LDS GPU 비디오 스코프 & 실시간 오디오 MIR / LUFS** |
| ![3D PBR & GPU 파티클 쇼케이스](Docs/assets/showcase_3d_pbr_particles.png) | ![GPU 스코프 & 오디오 MIR 쇼케이스](Docs/assets/showcase_scopes_audio.png) |

---

## 핵심 하이라이트

| 항목 | 검증된 실측 사양 |
|---|---|
| **네이티브 x64 바이너리** | **10개 모듈**(`aul2box_core.mod2` + 9종 `.aux2` 플러그인), 총 **300**개 스크립트 익스포트(`213` + `87`) · **136**개 사전 컴파일 DXBC 셰이더 |
| **보안 · ABI 견고성** | `/MT` 정적 링크 · CFG · CETCOMPAT · ASLR · DEP 10/10 적용, 후킹 0건, 악성 입력 퍼징 **252/252 PASS**(크래시 0 · D3D11 Debug 경고 0 · COM 누수 0) |
| **통합 Script2 코어** | `Script/aul2box.lua`(**25개 섹션 · 274개 최상위 심볼**: `B.vec2` / `B.mat2d` / `B.mat3` / `B.aabb2`·`B.obb2`·`B.rect` / `B.bezier2` / `B.hobby_curve` / 36 `B.sdf` / `B.mixbox` / `B.oklch_gamut_clip` / `B.blend2d` / `B.layout2d` / `B.geom2d_extra` / `B.phys2d` 신규 탑재) + `@Aul2Box_Shader.anm2`(**11섹션 · 58개 HLSL 5.0**, `@SDF_IQ2D` 포함) |
| **사용자 Script2 스위트** | **40개 파일 / 264개 선택 항목**(전체 41 Script2 · **275** 효과 키: `[Aul2Box_Pack]` 28파일·202 통합 프리셋 섹션 + `[ExEdit_Plus]` 5파일·55섹션 + 플러그인 연동 스크립트 7개) |
| **엄격 HLSL 5.0 준수** | 전체 41개 Script2 파일 합계 **331**개 인라인 HLSL 5.0 셰이더(**326** `ps_5_0` + **5** `cs_5_0`, 전체 합계 **467**개 GPU 셰이더), `fxc.exe /WX /Ges /O3` 전건 0 오류 · 0 경고 |
| **플러그인 간 공유 버스 v2.0** | `NativeSrc/PublicSDK/aul2box_bus.hpp` v2.0 & `d3d11_state_guard.hpp`로 Depth / Normal / Matte / Flow / STBN / 3D LUT · `Aul2AovMeta` · `Aul2AudioLiveBus` · 논블로킹 `Aul2GpuTimerRing`을 **0바이트 PCIe 복사**로 공유 |

### 대표 워크플로

- **16섹션 적층형 파티클 파이프라인(`@Aul2Box_Particle.anm2`)**：`@粒子本体`(개별 편차 `個別ばらつき` 지원)에서 대기 합성을 켜고 12종 모디파이어(`@発生パス` · `@寿命と表裏` · `@回転と向` · `@風と乱流` · `@集結と引力` · `@衝突バウンド` · `@変色と音` · `@軌跡と線` · `@粒子分裂` · `@粒子素材`[동영상 소재 포함] · `@粒子衛星` · `@粒子時間場`)를 원하는 만큼 쌓은 뒤 `@粒子出力`(18종 서브 애니메이션 + `_G._AUL2_BUS.particle_hooks` 커스텀 Hook `po_hook_id`)으로 깊이 정렬 일괄 렌더링(`B.bus.particle_pipe` 연동). 또한 `@粒子化崩解` 하나로 픽셀 폭산 · Voronoi 유리 파쇄 · 2D MLS-MPM 4재질 연속체 붕괴까지 처리합니다.
- **제로 카피 GPU 휘도 맵 전달 & 통합 하프톤 · 다각 마스크 엔진(`@Aul2Box_Mask.anm2`)**：임의 레이어에 `@輝度マップ保存`을 적용해 `cache:aul2_luma_1..16`에 제로 카피로 저장하고, 다른 레이어의 통합 **`@ハーフトーン抜`**(8종 `fwidth` 해석적 하프톤 / 휘도 맵 연동 5종 다각 모자이크 마스크 / 3~16꼭짓점 다각형 부분 효과) 및 `@図形マスク`에서 `t1` 텍스처로 직접 구동할 수 있습니다. `@高度合成`(48종 HDR 블렌드 + BFS 투명 버킷 채우기 + 체크무늬 투명 + 색 추출) · `@特殊クリップ`(경계 노이즈 블러 포함) · `@筆跡マスク` · `@背景差分抜` · `@滑らか縁取`도 완비했습니다.
- **통합 HDR GI · 광학 플레어/리라이팅 · 시네마 보정 · 보케/모션블러 & 크로스 레이어 버스**：`@2D間接光`(GfxCore Radiance Cascades GI + JFA SDF + 2.5D GTAO), `@光学フレア`(광학 렌즈 플레어/아나모픽/2.5D PBR 리라이팅+홍채/글로우 리라이팅/프리즘 헤일로), `@シネマ調色`(AgX/GfxCore 시네마 포스트/클래식 RGB/단색·듀오톤/이방성 Kuwahara·그레인), `@レンズボケ`(박막 렌즈/카메라 DOF/틸트시프트/깊이 맵/커스텀 이미지 커널 보케), `@動感ブラー`(방향/방사/회전/자동 속도 추종/단측), `@画素3D展開`(6면 복셀/3D 파편 산란/레트로 2.5D/다층 돌출), 공유 3D 광원 버스(`@3D光源` → `@3D材質光`), 확장 크로스 레이어 버스(`@レイヤ連動駆動` · `@座標レイアウト槽` · `@バス追従配置` · `@共有バッファ` 링 버퍼/복제 링크 · `@中点無視設定` → `@中点無視`), 시각 멀티 베지에 궤도 에디터(`@ベジェ軌道` → `@ベジェ速度`)를 제공합니다. AviUtl1 호환 범위는 [이전 안내서(중국어)](Docs/zh-CN/CLASSIC_COMPATIBILITY.md)를 참조하세요.
- **통합 랜덤 트리거 · 만화/CMYK 툰 · 유체/XPBD/10만 파티클/SDF/MIR · 퍼펫 & UI/도형 생성**：`@ランダムフィルタ`(2임계치+간격 통합 엔진, 7종 프리셋: 랜덤 래스터/랜덤 색수차/Twitch/자동 미러 랜덤 밴드/랜덤 점멸·확대/커스텀 임계/랜덤 단색화), `@質感トゥーン`(만화 툰/CMYK 4판 인쇄 망점/단색 망점/문자 망점/투명 판정 도형 배치), `@パペット`(2~12핀 개별 강성/깊이/버스 연동/경계 고정 MLS), `@光学波紋`(난류 워프·기하 소용돌이 통합) & `@流体反応`(2D 유체·Gray-Scott), `@2D剛体`(강체+XPBD 파쇄/천/연체), `@10万粒子`(10만 AVX2+와류/Boids/SPH+SDF 충돌+RMF 리본), `@3Dモデル`/`@基本3D立体`(DQ 비틀림 링+PBR+SDF 레이마칭 CSG+26면체/큐브 격자), `@棒スペクトル`/`@3D立体波形`(84대역 CQT/12음 크로마그램/3D 파도 격자/구면 오디오 입자), `@色取得`(레이어 간 Oklab 팔레트 버스), 7섹션 통합 TA 텍스트 스위트(`@Aul2Box_Text.anm2`: `@TA定番演出` · `@TA空間場`) + 일본어 IME/아테지 타이핑(`@打鍵変換`) · 글자별 자유 배치(`@自在文字配置`), 19섹션 절차적 도형/UI/타임라인/스프라이트 폰트(`@Aul2Box_GFX.obj2`)를 제공합니다.
- **CPU AVX2 & GPU Compute 양방향 2D MLS-MPM 4재질 연속체**：액체 · 젤리 · 눈 · 모래 4가지 물성을 `@Aul2Box_Sim.obj2 :: @連続体MPM`, `@Aul2Box_Particle.anm2 :: @粒子化崩解`, `aul2box.lua`(`B.mpm`), 그리고 `ParticleFX.aux2`(RTX 5090 기준 65,536 입자 **676 FPS**)로 유연하게 구현합니다.

---

## 통합 아키텍처

```mermaid
flowchart LR
    subgraph ScriptCore["통합 Script2 코어 (Script/)"]
        Lua["aul2box.lua<br/>LuaJIT 2.1 전 25섹션 / 274심볼"]
        Mod["aul2box_core.mod2<br/>C++20 / AVX2 213개 함수"]
        Shd["@Aul2Box_Shader.anm2<br/>11섹션 / 58개 HLSL 5.0"]
    end

    subgraph UserScripts["40개 사용자 Script2 (264개 선택 항목)"]
        Pack["[Aul2Box_Pack]<br/>28개 @Aul2Box_* (202 통합 섹션)"]
        ExP["[ExEdit_Plus]<br/>5개 @ExEdit_Plus (55섹션)"]
        CompS["플러그인 연동 스크립트 7개"]
    end

    subgraph NativeAux["9종 네이티브 .aux2 플러그인 (87개 Lua 브리지 / 136개 DXBC)"]
        Gfx["GfxCore.aux2<br/>STBN 블루노이즈 / GI / Bloom"]
        Perf["PerfOpt.aux2<br/>고속 필터 / 모니터 / VRAM 제어"]
        Audio["AudioKit.aux2<br/>AVX2 DSP / LUFS / BPM"]
        Mesh["Mesh3D.aux2<br/>4xMSAA PBR / 3D Depth"]
        Smart["SmartFX.aux2<br/>AI Depth / Normal / Matte"]
        Part["ParticleFX.aux2<br/>1M 파티클 / MLS-MPM / 구름·화염"]
        Comp["CompKit.aux2<br/>광류 RSMB / Z-Defocus / IBK"]
        Color["ColorIO.aux2<br/>ACES 2.0 / 비디오 스코프 / EXR"]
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
    Smart -->|AI Depth & Matte SRV| Part
    Perf -.->|협력 VRAM 회수 & 계측 버스| NativeAux
```

---

## 빠른 설치

### 1. AviUtl2 데이터 폴더(`%AppData%`)

| 실행 모드 | 판별 기준 | 플러그인 · 스크립트 설치 경로 |
|---|---|---|
| **설치판(기본)** | `aviutl2.exe`와 같은 폴더에 `data\` 폴더가 **없음** | `C:\ProgramData\aviutl2\`(하위에 `Plugin\`, `Script\`, `Language\` 등) |
| **포터블판(Portable)** | `aviutl2.exe`와 같은 폴더에 `data\` 폴더가 **있음** | `<aviutl2.exe 폴더>\data\` |

> AviUtl2는 `Plugin\`과 `Script\`의 **루트 및 1단계 하위 폴더까지만** 자동 스캔합니다. 수동 복사 시 폴더를 두 겹 이상 중첩하지 않도록 주의하세요.

### 2. 원클릭 설치(`install_aul2box.ps1`) 및 4단계 `.au2pkg.zip`

```powershell
.\install_aul2box.ps1                  # 원클릭 설치(자동 백업 · 타 플러그인 무간섭)
.\install_aul2box.ps1 -DevLink         # 개발자 모드: Git 클론과 NTFS 정션 실시간 연동
.\install_aul2box.ps1 -Uninstall       # 매니페스트 기반 깔끔한 제거
```

또는 [GitHub Releases](https://github.com/nsYW/Aul2Box/releases)에서 원하는 `.au2pkg.zip` 파일을 내려받아 **AviUtl2 메인 창에 그대로 드래그 앤 드롭**하고 재시작하는 것만으로 설치·업그레이드가 완료됩니다(전 패키지 `uninstallSubFolderFile=1` 준수).

| 패키지 파일 | 핵심 구성 | 추천 용도 |
|---|---|---|
| **`Aul2Box_Complete_v1.0.0.au2pkg.zip`**(**추천**) | 9종 `.aux2` 전체 + `aul2box_core.mod2` + `aul2box.lua` + `@Aul2Box_Shader.anm2` + 40개 사용자 Script2(264개 항목) + 20개 다국어 `.aul2` + `perfopt_cli.py` + 문서 | 대부분의 사용자에게 권장. 모든 스크립트(264개)·플러그인 및 VRAM 버스 연동 즉시 사용 |
| **`Aul2Box_Core_v1.0.0.au2pkg.zip`** | `GfxCore.aux2` + 코어 3종 + `[Aul2Box_Pack]`(28파일·202 통합 섹션) + `[ExEdit_Plus]`(5파일·55섹션) + 언어 팩 | 스크립트 모음과 코어 GPU 엔진만 가볍게 설치하려는 편집자 |
| **`Aul2Box_Studio_v1.0.0.au2pkg.zip`** | 9종 `.aux2` 전체 + 코어 3종 + 연동 스크립트 7개 + 언어 팩 | 3D PBR · AI · 광류 · ACES 2.0 · SVG/Lottie · 오디오 DSP 등 네이티브 플러그인 위주로 쓰고 스크립트 메뉴를 간결하게 유지하려는 고급 사용자 |
| **`Aul2Box_PerfOpt_v1.0.0.au2pkg.zip`** | `PerfOpt.aux2` + `aul2box.lua` + `PerfOpt_ProfilerHUD.anm2` + `perfopt_cli.py` + 언어 팩 | 제로 훅 고속 필터, 실시간 성능 모니터 도킹 창, 스크립트 정적 감사 도구만 단독 도입하려는 경우 |

### 3. 안정적인 공존 설계

1. **바이너리 후킹 0건**：Detours, 인라인 패치, 하드코딩 오프셋을 전혀 쓰지 않아 AviUtl2의 빈번한 업데이트에도 안정적으로 동작합니다.
2. **정적 `/MT` CRT**：외부 `vcruntime140.dll` 의존성을 제거하여 다른 플러그인과의 런타임 충돌을 원천 차단합니다.
3. **완전한 `D3D11StateGuard`**：8개 GPU 플러그인 모두가 `proc_video` 진입·종료 시 IA/VS/PS/CS/RS/OM 파이프라인 상태를 완벽히 보존·복원하며 파괴적인 `ClearState()`를 호출하지 않습니다.
4. **내보내기 시 협력 양보**：인코딩 출력 중(`is_saving == true`)에는 `PerfOpt`가 백그라운드 사전 캐싱을 자동 일시 중지하여 출력 작업과 CPU/VRAM 대역폭을 경쟁하지 않습니다.

---

## 주요 구성 요소

### 9종 네이티브 `.aux2` 플러그인

| # | 플러그인 | Lua 모듈명 | DXBC | 핵심 기능 · 최신 업그레이드 및 버스 연동 |
|---|---|---|---:|---|
| 1 | `Plugin\GfxCore\GfxCore.aux2` | `GfxCore_GPU` | 13 | 2D Radiance Cascades GI · Jimenez 13-Tap Bloom · MacCormack 유체 · JFA SDF · Kuwahara · 7파장 색수차 · AgX · 3D LUT. **STBN 블루노이즈 & `Aul2AovMeta` 공급** |
| 2 | `Plugin\PerfOpt\PerfOpt.aux2` | `PerfOpt` | 16 | **실측 D3D11 GPU 타임스탬프(`Aul2GpuTimerRing`) + DXGI `Trim()`** · Bus v2 · 고속 필터 6종 · 1.2 KB GPU 리덕션 · 성능 모니터 도킹 창 · 타임라인 감사 |
| 3 | `Plugin\AudioKit\AudioKit.aux2` | `AudioKit_Bridge` | 0 (AVX2) | **8밴드 EQ** · **O(1) 4× True-Peak 리미터** · **FFT 컨볼루션 리버브** · **스펙트럼 디노이즈** · **실시간 LUFS 도킹 & MIR 버스(`AudioKit_GetLiveBus`)** · WSOLA · Undo 지원 BPM 자동화 |
| 4 | `Plugin\Mesh3D\Mesh3D.aux2` | `Mesh3D` | 14 | 4×MSAA PBR · **HDRI IBL** · **PCSS 소프트 그림자** · **Shadow Catcher** · **XeGTAO** · **512본 / VMD / 모프**(`.glb`/`.gltf`/`.obj`/`.pmd`/`.pmx`). **3D Depth & Normal 공급** |
| 5 | `Plugin\SmartFX\SmartFX.aux2` | `SmartFX` | 21 | **제로 카피 D3D11↔D3D12 DirectML** · **RVM** 비디오 매팅 · **RIFE** 프레임 보간 · **SAM2** 분할 · **LaMa** 인페인팅 · **4K 타일 초해상도** · Anime4K-v4 · 단안 깊이 3D 리라이팅. **Depth / Normal / Matte 공급** |
| 6 | `Plugin\ParticleFX\ParticleFX.aux2` | `ParticleFX` | 22 | **100만 기수 정렬 GPU 파티클 + 깊이 충돌** · **256² RGB 픽셀 멜팅 2D MLS-MPM** · Nubis 3D 구름 · 화염/연기 · 갓레이 안개. **Depth & STBN 소비** |
| 7 | `Plugin\CompKit\CompKit.aux2` | `CompKit` | 34 | **McGuire 타일 최대 속도 RSMB** · **양방향 광류 보간** · **4점 평면 트래커** · **다중 스플라인 Roto** · **Depth-Peel Z-Defocus** · SVGF · IBK · 광학 플레어 · SmartVector · 라플라시안 블렌드. **Flow 공급** |
| 8 | `Plugin\ColorIO\ColorIO.aux2` | `ColorIO` | 3 | **ACES 2.0** · **`.cube` 3D LUT**(`ColorIO_GetLut3DSRV`) · **OpenEXR ZIP 압축 & 다층 AOV** · 10 Log IDT × 7 ODT · 4경로 LDS GPU 비디오 스코프 도킹 · 무손실 `.exr`/`.hdr`/`.pfm` |
| 9 | `Plugin\TextVec\TextVec.aux2` | `TextVec` | 8 | **SVG2 / Lottie v2**(4×MSAA HDR + 드롭 지원) · **세로쓰기 CJK** · **COLRv1** · **LRU 아틀라스** · DirectWrite 가변 폰트 · 4ch 해석적 MTSDF 텍스트 · MG 셰이프 레이어 |

### 40개 사용자 Script2 파일(총 264개 선택 항목)

- **`Script\[Aul2Box_Pack]\`(28파일 · 202개 통합 프리셋 `@Section`)**：애니메이션 효과 17파일(143섹션) · 커스텀 오브젝트 8파일(44섹션) · 장면 전환 1파일(6섹션) · 카메라 제어 1파일(4섹션) · 트랙바 이징 1파일(5섹션). 모든 플래그십 HDR / GPU / 물리 / 오디오 MIR 기능을 `--select` + `--group@` + `--hide@` 동적 UI로 단일 메뉴에 통합했습니다.
- **`Script\[ExEdit_Plus]\`(5파일 · 55개 서브 스크립트)**：클래식 확장편집 대표 애니메이션 효과 25종 · 커스텀 오브젝트 15종 · 카메라 제어 3종 · 장면 전환 10종 · 트랙바 이징 2종을 AviUtl2 네이티브 정밀도로 재구현.
- **네이티브 플러그인 연동 스크립트(7파일)**：`[ColorIO]`, `[CompKit]`, `[Mesh3D]`, `[ParticleFX]`, `[PerfOpt]`, `[SmartFX]`, `[TextVec]` — 제로 카피 `::Dispatch` 호출 및 플러그인 미설치 시 HLSL 자동 폴백 지원.

---

## 하드웨어 실측 벤치마크(RTX 50 시리즈)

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

## 문서 안내

| 문서 | 포함 내용 |
|---|---|
| **[사용자 매뉴얼 (`Docs/ko/USER_MANUAL.md`)](Docs/ko/USER_MANUAL.md)** | 설치(설치판/포터블판 · 4단계 패키지) · 안정 공존 설계 · 9종 `.aux2` 플러그인과 `aul2box_bus` 연동 · **전체 28개 `@Aul2Box_*`(202 통합 섹션) + 5개 `[ExEdit_Plus]`(55섹션) + 7개 연동 스크립트(총 264개 항목) 완전 카탈로그** · 튜닝 및 문제 해결 |
| **[API 레퍼런스 (`Docs/ko/API_REFERENCE.md`)](Docs/ko/API_REFERENCE.md)** | `require("aul2box")` 전 25섹션 / 274심볼 · `aul2box_core.mod2` 213개 함수 · `@Aul2Box_Shader.anm2` 58개 HLSL 셰이더(`@SDF_IQ2D` 포함) · 87개 `.aux2` 익스포트 · `aul2box_bus.hpp` v2.0 & `D3D11StateGuard` |
| **[Script2 제작·최적화 가이드 (`Docs/ko/SCRIPT_AUTHORING_GUIDE.md`)](Docs/ko/SCRIPT_AUTHORING_GUIDE.md)** | 5대 스크립트 형식 · 최신 Script2 API(`computeshader`/`--filter`/`bpm_list`/`saving`/`scene_id`) · 7대 함정 · VS Code LuaLS 설정 · 검증 완료 실전 템플릿 6종 |
| **[GitHub 저장소 (`nsYW/Aul2Box`)](https://github.com/nsYW/Aul2Box)** | 소스 코드 · [Releases 배포 페이지](https://github.com/nsYW/Aul2Box/releases) · [Issues 버그 제보 및 문의](https://github.com/nsYW/Aul2Box/issues) · [MIT 라이선스](LICENSE) |

---

## 데모 프로젝트 · VS Code LuaLS · 통합 빌드 · 자동 검증

```text
_Aul2Box_AviUtl2/
├── install_aul2box.ps1 / build_all.ps1       # 원클릭 설치 & CMake + Ninja 통합 빌드
├── Examples/                                 # 바로 열 수 있는 데모 .aup2 3종(01_2D / 02_HDR / 03_3D)
├── Plugin/                                   # 9종 네이티브 x64 .aux2(DXBC 136개)
├── Script/                                   # aul2box.lua / aul2box_core.mod2 (213) / @Aul2Box_Shader.anm2 (58) / 40 Script2
├── Language/                                 # Default / English / 简体中文 / 한국어 차분 언어 팩 (.aul2)
├── Tools/                                    # verify_all.py / au2_sync_check.py / perfopt_cli.py / LuaLS/
├── NativeSrc/                                # 10개 모듈 C++20 소스 · PublicSDK/{aul2box_bus,d3d11_state_guard}.hpp
└── Docs/                                     # 4개국어 매뉴얼 · API 레퍼런스 · 제작 가이드 · assets/
```

- **데모 프로젝트(`Examples/`)**: [`01_2D_MotionGraphics_Showcase.aup2`](Examples/01_2D_MotionGraphics_Showcase.aup2), [`02_HDR_Cinema_Color_Lighting.aup2`](Examples/02_HDR_Cinema_Color_Lighting.aup2), [`03_3D_Particles_Voxel_Audio.aup2`](Examples/03_3D_Particles_Voxel_Audio.aup2)를 AviUtl2에서 바로 열어 효과를 체험할 수 있습니다.
- **VS Code LuaLS 자동 완성(`Tools/LuaLS/`)**: 루트 `.luarc.json`이 기본 구성되어 있어 VS Code로 열면 `obj.*`, `B.*`, `aul2box_core`, 9종 `.aux2` 모듈의 자동 완성과 타입 검사가 즉시 활성화됩니다.
- **원커맨드 통합 CMake + Ninja 빌드**: `.\build_all.ps1`(테스트 포함 시 `.\build_all.ps1 -RunTests`)로 VS 2022/2026 · `fxc.exe` · Ninja를 자동 탐색해 10개 바이너리를 일괄 빌드합니다.
- **자동 검증 및 오프라인 감사**: `python Tools/verify_all.py`, `python Tools/au2_sync_check.py`, `python Tools/perfopt_cli.py audit-scripts Script` / `audit-binaries Plugin`으로 전체 품질을 점검할 수 있습니다.
- **AviUtl1 보존판(`_Aul2Box_AviUtl1\`)**: 동일 상위 폴더에 별도로 분리된 AviUtl 1.10 / ExEdit 0.92(32-bit / Lua 5.1 / CP932) 전용 최적화·버그 수정판입니다. AviUtl2 데이터 폴더에 혼용 설치하지 마세요.

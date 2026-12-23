[English](README.md) | [简体中文](README.zh-CN.md) | [日本語](README.ja.md) | [한국어](README.ko.md) | [GitHub 저장소](https://github.com/nsYW/Aul2Box) | [Releases](https://github.com/nsYW/Aul2Box/releases) | [Issues](https://github.com/nsYW/Aul2Box/issues)

# Aul2Box v2.0.0 — AviUtl2 통합 네이티브 플러그인 · Script2 · GPU 셰이더 툴박스

**Aul2Box**는 **AviUtl ExEdit2(AviUtl2 / x64 / LuaJIT 2.1 / Direct3D 11 FP16 프리멀티플라이드 선형 HDR)** 환경을 위해 처음부터 통합 설계하고 완전히 재작성한 올인원 영상·VFX·모션그래픽 제작 스위트입니다. 9종의 네이티브 `.aux2` 플러그인, C++20/AVX2 핵심 스크립트 모듈, 통합 LuaJIT 라이브러리, HLSL 5.0 셰이더 라이브러리, 그리고 48개의 Script2 사용자 스크립트(**272개 선택 항목**)를 단일 아키텍처로 결합했습니다.

모든 네이티브 바이너리(총 10개 모듈)는 공식 `aviutl2_sdk`의 C ABI에만 엄격히 준거하여 빌드되었으며, **바이너리 후킹 0건 · 메모리 패치 0건 · 정적 `/MT` 런타임 · Windows 시스템 DLL 단독 의존 · `RequiredVersion() == 2003500`**을 달성했습니다.

> **자동 한국어 로컬라이징(`Language\한국어.*.aul2`)**：`Script\[Aul2Box_Pack]\` 내 **26개 `@Aul2Box_*` 파일(200개 `@Section` 서브 스크립트)**은 프로젝트 파일(`.aup2`)의 다국어 호환성을 위해 내부적으로 정식 일본어 섹션 키를 사용하며, AviUtl2 표시 언어를 **한국어**로 설정하면 동봉된 20개 4개 국어 차분 `.aul2` 팩(`Default`/`English`/`简体中文`/`한국어` × 5팩)이 모든 스크립트 이름·파라미터·툴팁·플러그인 메뉴·도킹 패널을 자동으로 한국어화합니다.

---

## 핵심 하이라이트

| 항목 | 검증된 실측 사양 |
|---|---|
| **네이티브 x64 바이너리** | **10개 모듈**(`aul2box_core.mod2` + 9종 `.aux2` 플러그인), 총 **253**개 스크립트 익스포트 · **97**개 사전 컴파일 DXBC 셰이더 |
| **보안 · ABI 견고성** | `/MT` 정적 링크 · CFG · CETCOMPAT · ASLR · DEP 10/10 적용, 후킹 0건, 악성 입력 퍼징 **252/252 PASS**(크래시 0 · D3D11 Debug 경고 0 · COM 누수 0) |
| **통합 Script2 코어** | `Script\aul2box.lua`(18개 섹션 · 232개 최상위 심볼, 신규 `B.bus` / `B.caps` / `B.harmony` / `B.utf8` / `B.time` / `B.poly` 포함) + `@Aul2Box_Shader.anm2`(10개 섹션 · 53개 HLSL 5.0 셰이더) |
| **사용자 Script2 스위트** | **48개 파일 / 272개 선택 항목**(`[Aul2Box_Pack]` 26파일·200섹션 + `[Aul2Box_FX]` 10개 + `[ExEdit_Plus]` 5파일·55섹션 + 플러그인 연동 스크립트 7개) |
| **엄격 HLSL 5.0 준수** | 전체 49개 Script2 파일 합계 **268**개 인라인 HLSL 5.0 셰이더, `fxc.exe /WX /Ges /O3`(`0x00048800`) 0 오류 · 0 경고, FP16 프리멀티플라이드 알파 및 IEEE-754 유한값 가드 완비 |
| **플러그인 간 공유 VRAM 버스** | `NativeSrc\PublicSDK\aul2box_bus.hpp`(Header-Only, `GetModuleHandleW` 동적 탐색 · `ScopedSrvRef` 소유권 관리)로 동일 `ID3D11Device` 위에서 Depth / Normal / Matte / Flow / STBN을 **0바이트 PCIe 복사**로 공유 |

### 대표 워크플로

- **16섹션 적층형 파티클 파이프라인(`@Aul2Box_Particle.anm2`)**：`@粒子本体`에서 대기 합성을 켜고 12종 모디파이어(`@発生パス` · `@寿命と表裏` · `@回転と向` · `@風と乱流` · `@集結と引力` · `@衝突バウンド` · `@変色と音` · `@軌跡と線` · `@粒子分裂` · `@粒子素材` · `@粒子衛星` · `@粒子時間場`)를 원하는 만큼 쌓은 뒤 `@粒子出力`으로 깊이 정렬 일괄 렌더링(`B.bus.particle_pipe` 연동). 또한 `@粒子化崩解` 하나로 픽셀 폭산 · Voronoi 유리 파쇄 · 2D MLS-MPM 4재질 연속체 붕괴까지 처리합니다.
- **제로 카피 GPU 휘도 맵 전달 & 8종 해석적 하프톤 · 다각 마스크(`@Aul2Box_Mask.anm2`)**：임의 레이어에 `@輝度マップ保存`을 적용해 `cache:aul2_luma_1..16`에 제로 카피로 저장하고, 다른 레이어의 `@ハーフトーン抜`(원 · 사각형 · 마름모 · 육각형 · 삼각형 · 선망 · 십자 · 별 8종 `fwidth` 안티앨리어싱) · `@図形マスク` · `@多角モザ抜`에서 `t1` 텍스처로 직접 구동할 수 있습니다. `@特殊クリップ` · `@多角部分効果` · `@筆跡マスク` · `@背景差分抜` · `@滑らか縁取`도 완비했습니다.
- **3D 픽셀 복셀 전개 · 광학 플레어 · 공유 3D 광원 버스 & 시각 베지에 궤도**：`@画素3D展開`(HSLAUVWR 구동 6종 형상 모핑 · 조명 · 플렉서스), `@光学フレア`(100% 프로시저럴 다중 요소 HDR 렌즈 플레어), 공유 3D 광원 버스(`@3D光源` → `@3D材質光`), 속도 자동 모션 블러 & 3D 카메라 DOF(`@自動ブラー` · `@深度ボケ`), 시각 멀티 베지에 궤도 에디터(`@ベジェ軌道` → `@ベジェ速度`)로 감사 완료된 클래식 AviUtl1 1,277개 스크립트 워크플로를 완벽히 포괄합니다.
- **초간편 퍼펫 변형 · 밴드 변형 · 색 버스 · 10섹션 TA & 19섹션 UI/도형 생성**：`@パペット`(2~12핀 강성·깊이 정렬 MLS), `@ランダム帯`(자동 미러 검은 테두리 방지), `@色取得`(레이어 간 Oklab 팔레트 버스), 10섹션 TA 텍스트 스위트(`@Aul2Box_Text.anm2`) + 일본어 IME 타이핑(`@打鍵変換`), 19섹션 절차적 도형/UI/타임라인/스프라이트 폰트(`@Aul2Box_GFX.obj2`)를 제공합니다.
- **CPU AVX2 & GPU Compute 양방향 2D MLS-MPM 4재질 연속체**：액체 · 젤리 · 눈 · 모래 4가지 물성을 `@Aul2Box_Sim.obj2 :: @連続体MPM`, `@Aul2Box_Particle.anm2 :: @粒子化崩解`, `aul2box.lua`(`B.mpm`), 그리고 `ParticleFX.aux2`(RTX 5090 기준 65,536 입자 **676 FPS**)로 유연하게 구현합니다.

---

## 통합 아키텍처

```mermaid
flowchart LR
    subgraph ScriptCore["통합 Script2 코어 (Script/)"]
        Lua["aul2box.lua<br/>LuaJIT 2.1 수학 · 색채 · B.opt · B.bus"]
        Mod["aul2box_core.mod2<br/>C++20 / AVX2 183개 함수"]
        Shd["@Aul2Box_Shader.anm2<br/>10섹션 / 53개 HLSL 5.0"]
    end

    subgraph UserScripts["48개 사용자 Script2 (272개 선택 항목)"]
        Pack["[Aul2Box_Pack]<br/>26개 @Aul2Box_* (200섹션)"]
        FX["[Aul2Box_FX]<br/>10개 HDR / GPU / 물리"]
        ExP["[ExEdit_Plus]<br/>5개 @ExEdit_Plus (55섹션)"]
        CompS["플러그인 연동 스크립트 7개"]
    end

    subgraph NativeAux["9종 네이티브 .aux2 플러그인 (70개 Lua 브리지 / 97개 DXBC)"]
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

### 2. 4단계 `.au2pkg.zip` 패키지(드래그 앤 드롭 설치)

[GitHub Releases](https://github.com/nsYW/Aul2Box/releases)에서 원하는 `.au2pkg.zip` 파일을 내려받아 **AviUtl2 메인 창에 그대로 드래그 앤 드롭**하고 확인을 누른 뒤 AviUtl2를 재시작하면 설치 또는 덮어쓰기 업그레이드가 완료됩니다(전 패키지 `uninstallSubFolderFile=1` 준수).

| 패키지 파일 | 핵심 구성 | 추천 용도 |
|---|---|---|
| **`Aul2Box_Complete_v2.0.0.au2pkg.zip`**(**추천**) | 9종 `.aux2` 전체 + `aul2box_core.mod2` + `aul2box.lua` + `@Aul2Box_Shader.anm2` + 48개 사용자 Script2(272개 항목) + 20개 다국어 `.aul2` + `perfopt_cli.py` + 문서 | 대부분의 사용자에게 권장. 모든 스크립트(272개)·플러그인 및 VRAM 버스 연동 즉시 사용 |
| **`Aul2Box_Core_v2.0.0.au2pkg.zip`** | `GfxCore.aux2` + 코어 3종 + `[Aul2Box_Pack]`(26파일·200섹션) + `[Aul2Box_FX]`(10개) + `[ExEdit_Plus]`(5파일·55섹션) + 언어 팩 | 스크립트 모음과 코어 GPU 엔진만 가볍게 설치하려는 편집자 |
| **`Aul2Box_Studio_v2.0.0.au2pkg.zip`** | 9종 `.aux2` 전체 + 코어 3종 + 연동 스크립트 7개 + 언어 팩 | 3D PBR · AI · 광류 · ACES 2.0 · SVG/Lottie · 오디오 DSP 등 네이티브 플러그인 위주로 쓰고 스크립트 메뉴를 간결하게 유지하려는 고급 사용자 |
| **`Aul2Box_PerfOpt_v2.0.0.au2pkg.zip`** | `PerfOpt.aux2` + `aul2box.lua` + `PerfOpt_ProfilerHUD.anm2` + `perfopt_cli.py` + 언어 팩 | 제로 훅 고속 필터, 실시간 성능 모니터 도킹 창, 스크립트 정적 감사 도구만 단독 도입하려는 경우 |

### 3. 안정적인 공존 설계

1. **바이너리 후킹 0건**：Detours, 인라인 패치, 하드코딩 오프셋을 전혀 쓰지 않아 AviUtl2의 빈번한 업데이트에도 안정적으로 동작합니다.
2. **정적 `/MT` CRT**：외부 `vcruntime140.dll` 의존성을 제거하여 다른 플러그인과의 런타임 충돌을 원천 차단합니다.
3. **완전한 `D3D11StateGuard`**：8개 GPU 플러그인 모두가 `proc_video` 진입·종료 시 IA/VS/PS/CS/RS/OM 파이프라인 상태를 완벽히 보존·복원하며 파괴적인 `ClearState()`를 호출하지 않습니다.
4. **내보내기 시 협력 양보**：인코딩 출력 중(`is_saving == true`)에는 `PerfOpt`가 백그라운드 사전 캐싱을 자동 일시 중지하여 출력 작업과 CPU/VRAM 대역폭을 경쟁하지 않습니다.

---

## 주요 구성 요소

### 9종 네이티브 `.aux2` 플러그인

| # | 플러그인 | Lua 모듈명 | DXBC | 핵심 기능 및 버스 연동 |
|---|---|---|---:|---|
| 1 | `Plugin\GfxCore\GfxCore.aux2` | `GfxCore_GPU` | 11 | 2D Radiance Cascades GI · Jimenez 13-Tap Bloom · MacCormack 유체 · JFA SDF · Kuwahara · 7파장 색수차 · AgX · 3D LUT. **STBN 64×64×16 블루노이즈 공급** |
| 2 | `Plugin\PerfOpt\PerfOpt.aux2` | `PerfOpt` | 16 | 고속 필터 6종(Blur/Glow/Outline/Anime4K-CAS/Oklab Key/Noise) · 1.2 KB GPU 리덕션 · 실시간 성능 모니터 도킹 창 · 타임라인 감사. **협력 VRAM 회수·계측 허브** |
| 3 | `Plugin\AudioKit\AudioKit.aux2` | `AudioKit_Bridge` | 0 (AVX2) | 6밴드 EQ · 3밴드 LR4 컴프레서 & BS.1770-4 LUFS · 8ch Hadamard FDN 리버브 · WSOLA 피치/보컬 분리 · WAV BPM/비트 감지 및 Undo 지원 자동 마커·중간점 배치 |
| 4 | `Plugin\Mesh3D\Mesh3D.aux2` | `Mesh3D` | 6 | 하드웨어 D3D11 4×MSAA PBR(`.glb`/`.gltf`/`.obj`/`.pmd`/`.pmx` + 5종 기본 도형) · 2048² PCF 그림자 · 박막 간섭 · 듀얼 쿼터니언 스키닝 · 카메라 제어 동기화. **3D Depth 공급** |
| 5 | `Plugin\SmartFX\SmartFX.aux2` | `SmartFX` | 15 | 완전 로컬 GPU AI(Anime4K-v4 · 단안 깊이 & 3D 리라이팅 · 가이드 필터 매팅 · Joint NLM 디노이즈, 선택적 `.onnx`/DirectML 지원). **Depth / Normal / Matte 공급** |
| 6 | `Plugin\ParticleFX\ParticleFX.aux2` | `ParticleFX` | 14 | GPU 100만 파티클 · GPU 2D MLS-MPM 4재질 연속체(65K+) · Nubis 3D 볼류메트릭 구름 · 흑체 복사 볼류메트릭 화염/연기 · 깊이 연동 갓레이 안개. **Depth & STBN 소비** |
| 7 | `Plugin\CompKit\CompKit.aux2` | `CompKit` | 24 | 4단계 GPU 양방향 광류(RSMB · 프레임 보간 · Datamosh · SVGF · 평면 안정화 · SmartVector) · IBK 키어 · 인터랙티브 베지에 Roto · HDR 광학 플레어 · Z-Defocus · 라플라시안 블렌드. **Flow 공급, Depth/Matte/STBN 소비** |
| 8 | `Plugin\ColorIO\ColorIO.aux2` | `ColorIO` | 3 | ACES 2.0 & 10종 시네마 Log IDT × 7종 ODT · Bradford 화이트밸런스 · 6섹터 커브 · 4경로 LDS GPU 비디오 스코프 도킹 창 · 네이티브 `.exr`/`.hdr`/`.pfm` 무손실 FP16 입출력 |
| 9 | `Plugin\TextVec\TextVec.aux2` | `TextVec` | 8 | 외부 의존성 없는 SVG/Lottie `.json`(타임라인 직접 드롭 지원) · DirectWrite 가변 폰트 & COLR 이모지 · 4ch 해석적 MTSDF 텍스트 · MG 셰이프 레이어(4×MSAA HDR) |

### 48개 사용자 Script2 파일(총 272개 선택 항목)

- **`Script\[Aul2Box_Pack]\`(26파일 · 200개 `@Section`)**：애니메이션 효과 16파일(147섹션) · 커스텀 오브젝트 7파일(39섹션) · 장면 전환 1파일(6섹션) · 카메라 제어 1파일(4섹션) · 트랙바 이징 1파일(4섹션).
- **`Script\[Aul2Box_FX]\`(10파일)**：HDR 2D GI · 2.5D PBR 리라이팅 · MacCormack 유체 & Gray-Scott · XPBD 물리 · 난류 워프 · 시네마 포스트 · 84음계 CQT MIR · 3D PBR · 10만 AVX2 파티클 · 3D SDF 레이마칭.
- **`Script\[ExEdit_Plus]\`(5파일 · 55개 서브 스크립트)**：클래식 확장편집 대표 애니메이션 효과 25종 · 커스텀 오브젝트 15종 · 카메라 제어 3종 · 장면 전환 10종 · 트랙바 이징 2종을 AviUtl2 네이티브 정밀도로 재구현.
- **네이티브 플러그인 연동 스크립트(7파일)**：`[ColorIO]`, `[CompKit]`, `[Mesh3D]`, `[ParticleFX]`, `[PerfOpt]`, `[SmartFX]`, `[TextVec]` — 제로 카피 `::Dispatch` 호출 및 플러그인 미설치 시 HLSL 자동 폴백 지원.

---

## 하드웨어 실측 벤치마크(RTX 5090)

측정 환경：**NVIDIA GeForce RTX 5090 / 24스레드 x64**(Hardware D3D11 Feature Level `11_1`, `D3D11_CREATE_DEVICE_DEBUG` 활성화).

| 모듈 및 테스트 부하 | 해상도 / 규모 | 실측 시간 | 환산 FPS / 정밀도 |
|---|---|---:|---|
| `PerfOpt.aux2` FidelityFX CAS(18×18 LDS HDR) | 1920×1080 FP16 | **0.070 ms/frame** | >14,000 FPS, 0 NaN/Inf |
| `GfxCore.aux2` Jimenez 13-Tap 6-Mip Bloom | 1920×1080 FP16 | **0.150 ms/frame** | ~6,667 FPS, 0 NaN/Inf |
| `Mesh3D.aux2` 4×MSAA PBR + 2048² 소프트 그림자 | 1920×1080 FP16 | **0.154 ms/frame** | **6,499 FPS**(CPU 134 ms 대비 ~871×) |
| `ColorIO.aux2` 4경로 LDS GPU 스코프(116 KB 리드백 포함) | 1920×1080 stride=1 | **0.220 ms/frame** | 4,545 FPS(전체 2,073,600 px 통계) |
| `CompKit.aux2` Burt-Adelson 5단계 라플라시안 블렌드 | 1920×1080 FP16 | **0.309 ms/frame** | **3,240 FPS** |
| `SmartFX.aux2` 단안 깊이 + MS-GGX + WRS 리라이팅 | 1920×1080 FP16 | **0.341 ms/frame** | **2,936 FPS** |
| `ParticleFX.aux2` GPU 파티클(262,144개) | 1920×1080 FP16 | **0.481 ms/frame** | **2,079 FPS** |
| `CompKit.aux2` 4단계 GPU 광류 + RSMB | 1920×1080 FP16 | **0.572 ms/frame** | **1,750 FPS** |
| `ParticleFX.aux2` GPU 파티클(1,048,576 / 1M개) | 1920×1080 FP16 | **1.016 ms/frame** | **984 FPS**, 0 NaN/Inf |
| `ParticleFX.aux2` GPU 2D MLS-MPM(65,536 Snow SVD 입자) | 128×128 격자 / 1080p | **1.479 ms/frame** | **676 FPS**, 0 NaN/Inf |
| `ParticleFX.aux2` 3D 볼류메트릭 구름(48스텝) | 1920×1080 FP16 | **3.449 ms/frame** | 290 FPS |
| `aul2box_core.mod2` Screened Poisson 엄밀 2D DCT-II | 64×64 / 97×63 | **0.339 ms / 0.832 ms** | 심리스 오차 `0` |
| `aul2box_core.mod2` 3D PGA 모터 AVX2 일괄 변환 | 10,000점 | **0.600 ms** | 등거리 오차 `2.9e-6` |
| `aul2box_core.mod2` CPU 2D MLS-MPM(AVX2) | 16,380 입자 × 8 서브스텝 | **13.08 ms/frame** | 핵심 단위 테스트 63/63 통과 |
| `AudioKit.aux2` DSP + 비트 MIR(AVX2) | 48 kHz 스테레오 | 실시간 0드롭 | BS.1770-4 `-19.993 LUFS`(목표 `-20.0`), LR4 리플 `< 0.028 dB`, 120 BPM 오차 `0`프레임 |

---

## 문서 안내

| 문서 | 포함 내용 |
|---|---|
| **[사용자 매뉴얼 (`Docs/ko/USER_MANUAL.md`)](Docs/ko/USER_MANUAL.md)** | 설치(설치판/포터블판 · 4단계 패키지) · 안정 공존 설계 · 9종 `.aux2` 플러그인과 `aul2box_bus` 연동 · **전체 26개 `@Aul2Box_*`(200섹션) + 10개 `[Aul2Box_FX]` + 5개 `[ExEdit_Plus]`(55섹션) + 7개 연동 스크립트(총 272개 항목) 완전 카탈로그** · 튜닝 및 문제 해결 |
| **[클래식 AviUtl1 마이그레이션·역검색 가이드 (`Docs/ko/CLASSIC_MIGRATION_GUIDE.md`)](Docs/ko/CLASSIC_MIGRATION_GUIDE.md)** | 감사 완료된 **1,277개 클래식 AviUtl1 스크립트 워크플로**를 13개 시각 카테고리와 제작자별 팩 기준으로 정리해 대응하는 Aul2Box 서브 스크립트를 즉시 찾을 수 있는 퀵 파인드 인덱스 |
| **[API 레퍼런스 (`Docs/ko/API_REFERENCE.md`)](Docs/ko/API_REFERENCE.md)** | `require("aul2box")` 전체 함수(`B.opt` / `B.pga` / `B.mpm` / `B.bus` / `B.caps` / `B.harmony` / `B.utf8` / `B.time` / `B.poly` 포함) · `aul2box_core.mod2` 183개 함수 · `@Aul2Box_Shader.anm2` 53개 HLSL 셰이더 및 `cbuffer` 레이아웃 · 70개 `.aux2` 익스포트 및 `aul2box_bus.hpp` C++ SDK |
| **[Script2 제작·최적화 가이드 (`Docs/ko/SCRIPT_AUTHORING_GUIDE.md`)](Docs/ko/SCRIPT_AUTHORING_GUIDE.md)** | 5대 스크립트 형식 및 헤더 지시어 · 실기 검증 7대 함정 가이드 · `perfopt_cli.py` + `au2kit.py` 워크플로 · `luaJIT.dll` 검증 완료 실전 템플릿 6종 |
| **[GitHub 저장소 (`nsYW/Aul2Box`)](https://github.com/nsYW/Aul2Box)** | 소스 코드 · [Releases 배포 페이지](https://github.com/nsYW/Aul2Box/releases) · [Issues 버그 제보 및 문의](https://github.com/nsYW/Aul2Box/issues) · [MIT 라이선스](LICENSE) |

---

## 저장소 구조 및 개발 도구

```text
_Aul2Box_AviUtl2/
├── Aul2Box_{Complete,Core,Studio,PerfOpt}_v2.0.0.au2pkg.zip  # 4단계 드래그 앤 드롭 패키지
├── Plugin/          # 9종 네이티브 x64 .aux2 플러그인(사전 컴파일 DXBC 97개)
├── Script/          # aul2box.lua / aul2box_core.mod2 / @Aul2Box_Shader.anm2 / 48개 사용자 Script2
├── Language/        # Default / English / 简体中文 / 한국어 차분 언어 팩 (.aul2)
├── Tools/           # perfopt_cli.py (Script2 / HLSL / PE 정적 감사 · 안전 자동 수정 CLI)
├── NativeSrc/       # 10개 모듈 C++20 전체 소스 · build_all.bat · PublicSDK/aul2box_bus.hpp
└── Docs/            # 다국어 매뉴얼 · API 레퍼런스 · 제작 가이드
```

- **네이티브 빌드**：Visual Studio x64 개발자 명령 프롬프트에서 `NativeSrc\build_all.bat`를 실행하면 10개 바이너리를 `/std:c++20 /O2 /MT /GS /sdl /guard:cf /CETCOMPAT` 옵션으로 일괄 빌드합니다.
- **오프라인 감사**：`python Tools\perfopt_cli.py audit-scripts Script` / `audit-binaries Plugin` / `report . -o report.md`로 LuaJIT GC · NYI · NaN 가드 · HLSL `/WX /Ges /O3` · PE 보안 속성을 한 번에 점검합니다.
- **AviUtl1 보존판(`_Aul2Box_AviUtl1\`)**：동일 상위 폴더에 별도로 분리된 AviUtl 1.10 / ExEdit 0.92(32-bit / Lua 5.1 / CP932) 전용 최적화·버그 수정판입니다. AviUtl2 데이터 폴더에 혼용 설치하지 마세요.

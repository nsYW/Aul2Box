# Aul2Box 사용자 매뉴얼 (AviUtl2 완벽 가이드)

> 플러그인 9개의 패널과 네이티브 필터는 **GfxCore**에, 이식 및 재제작한 효과는 **Aul2Box**에 있습니다. 추가 메뉴에서 ExEdit Plus 항목 55개를 제거했습니다. 기존 프로젝트에서는 계속 불러올 수 있습니다.

> 아래 색인은 v1.0.0의 번호를 유지합니다. RC4의 스크립트 파일 2개, 메뉴 7개 및 네이티브 함수 2개 추가 사항은 [이전 안내서(중국어)](../zh-CN/CLASSIC_COMPATIBILITY.md)를 참고하세요.

> [English](../en/USER_MANUAL.md) | [简体中文](../zh-CN/USER_MANUAL.md) | [日本語](../ja/USER_MANUAL.md) | **한국어** | [README로 돌아가기](../../README.ko.md) | [API 레퍼런스](API_REFERENCE.md) | [Script2 제작 가이드](SCRIPT_AUTHORING_GUIDE.md) | [GitHub](https://github.com/nsYW/Aul2Box)
>
> **AviUtl ExEdit2(AviUtl2 / x64 / LuaJIT 2.1 / D3D11 FP16 프리멀티플라이드 선형 HDR)** 환경을 위해 완전히 새롭게 재구축한 통합 Script2 스위트 · HLSL 5.0 셰이더 라이브러리 · 9종 네이티브 `.aux2` 플러그인의 종합 사용 설명서입니다.
> 10개 네이티브 바이너리 전량은 공식 `aviutl2_sdk`로만 빌드되었으며, **바이너리 후킹 0 · 메모리 패치 0 · 정적 `/MT` 런타임 · Windows 시스템 DLL 단독 의존 · `RequiredVersion() == 2003500`**을 보장합니다.

## QuickFX 명령과 매개변수 초기화

**Alt+Q** 또는 **Ctrl+Shift+Space** 로 QuickFX를 엽니다. AviUtl2 2.1.25 이상에서는 팝업과 고정 패널 모두 아래 검색을 지원합니다.

- `>Next frame` 등으로 명령을 검색하고 Enter로 실행합니다. 기본 명령과 데이터 폴더의 `keyboard.ini` 에 기록된 명령이 표시됩니다. 실행 여부는 편집 상태에 따라 달라집니다.
- 개체를 선택하고 `?` 를 입력하면 현재 기본값과 다른 항목을 찾을 수 있습니다. Enter를 눌러 확인하면 해당 항목만 초기화됩니다. **해당 항목의 키프레임도 바뀝니다.** 선택이나 기본값을 변경한 후 F5를 누르세요.
- 잠긴 레이어와 효과, 기본값을 읽을 수 없는 항목은 제외됩니다. 바이너리 데이터는 ColorIO 커브와 컬러 휠만 지원하며 인스턴스 ID를 유지합니다.

Mesh3D 카메라 동기화는 AviUtl2 2.1.22부터 cam2의 위쪽 방향과 기울기를 포함한 실제 카메라를 우선 사용합니다. 편집용 시점, 스크립트 지정 카메라, 이전 버전의 처리도 유지됩니다.

---

## 비주얼 쇼케이스 갤러리(실제 GPU 렌더링)

| 2D 해석적 SDF · CSG · Mixbox 분광 안료 혼색 | HDR 2D Radiance Cascades GI · ACES 2.0 시네마 보정 |
| :---: | :---: |
| ![2D SDF · CSG · Mixbox 쇼케이스](../assets/showcase_2d_sdf_jigsaw.png) | ![HDR GI · ACES 2.0 쇼케이스](../assets/showcase_hdr_cinema_gi.png) |
| **하드웨어 4×MSAA 3D PBR + 100만 기수 정렬 GPU 파티클** | **4경로 LDS GPU 비디오 스코프 & 실시간 오디오 MIR / LUFS** |
| ![3D PBR & GPU 파티클 쇼케이스](../assets/showcase_3d_pbr_particles.png) | ![GPU 스코프 & 오디오 MIR 쇼케이스](../assets/showcase_scopes_audio.png) |

---

## 목차

1. [시스템 요구 사항 및 디렉터리 구조](#1-시스템-요구-사항-및-디렉터리-구조)
2. [설치 · 업그레이드 · 호환성 · 깔끔한 제거](#2-설치--업그레이드--호환성--깔끔한-제거)
3. [9종 네이티브 `.aux2` 플러그인 상세 및 공유 VRAM 버스 연동](#3-9종-네이티브-aux2-플러그인-상세-및-공유-vram-버스-연동)
4. [전체 38개 사용자 Script2(257개 선택 항목) 완전 카탈로그](#4-전체-38개-사용자-script2257개-선택-항목-완전-카탈로그)
5. [성능 최적화 · 오프라인 감사 · 문제 해결](#5-성능-최적화--오프라인-감사--문제-해결)

---

## 1. 시스템 요구 사항 및 디렉터리 구조

### 1.1 실행 환경

| 항목 | 최소 요구 사항 | 비고 |
|---|---|---|
| OS 및 아키텍처 | Windows 10 / 11 **64비트(`x86_64`)** | AviUtl2는 32비트 DLL 지원을 완전히 제거했습니다 |
| 호스트 버전 | **AviUtl ExEdit2 v2.00 beta35 (`2003500`)** 이상 | `FLAG_HIDEMENU` · SVG/Lottie 드롭 가져오기 · 최신 인터페이스를 위해 v2.1.10+ / v2.1.23+ 권장 |
| CPU | **AVX2** 지원 x64 프로세서 | `aviutl2.exe` 본체 요구 사항과 동일. 모든 Aul2Box 네이티브 모듈은 런타임 CPUID/XGETBV로 AVX2/SSE2를 안전하게 분기합니다 |
| GPU | **Direct3D 11.3+** 및 **ROV** 지원 그래픽카드 | 내부 픽셀 파이프라인은 64비트 `R16G16B16A16_FLOAT` 프리멀티플라이드 선형 HDR |
| 외부 런타임 | **VC++ 재배포 패키지 설치 불필요** | 10개 바이너리 모두 정적 `/MT` 링크 및 CFG · CETCOMPAT · ASLR · DEP 적용 |

### 1.2 배포 디렉터리 구조

```text
_Aul2Box_AviUtl2/
├── Aul2Box_Complete_v1.0.0.au2pkg.zip       # 전체 올인원 패키지(추천)
├── Aul2Box_Core_v1.0.0.au2pkg.zip           # 전체 스크립트 + GfxCore 경량 패키지
├── Aul2Box_Studio_v1.0.0.au2pkg.zip         # 9종 네이티브 플러그인 + 코어 엔진 + 연동 7종
├── Aul2Box_PerfOpt_v1.0.0.au2pkg.zip        # 제로 훅 성능 가속 + 모니터 도킹 창 + CLI 단독
├── Examples/                                 # 바로 열 수 있는 데모 .aup2 3종(01_2D / 02_HDR / 03_3D)
├── Plugin/                                 # 9종 네이티브 x64 .aux2 (87 익스포트 / 내장 DXBC 136개)
│   ├── AudioKit/AudioKit.aux2
│   ├── ColorIO/ColorIO.aux2
│   ├── CompKit/CompKit.aux2
│   ├── GfxCore/GfxCore.aux2
│   ├── Mesh3D/Mesh3D.aux2
│   ├── ParticleFX/ParticleFX.aux2
│   ├── PerfOpt/PerfOpt.aux2
│   ├── SmartFX/SmartFX.aux2
│   └── TextVec/TextVec.aux2
├── Script/                                 # 통합 코어 3종 + 38개 사용자 Script2 (39 Script2 / 331 HLSL: 326 PS + 5 CS)
│   ├── aul2box.lua                          # 통합 LuaJIT 2.1 라이브러리 (25개 섹션 / 271 심볼)
│   ├── aul2box_core.mod2                    # 통합 C++20/AVX2 스크립트 모듈 (211개 익스포트)
│   ├── @Aul2Box_Shader.anm2                 # 통합 비공개 HLSL 5.0 라이브러리 (11섹션 / 58개 셰이더)
│   ├── [Aul2Box_Pack]/                      # 26개 @Aul2Box_* 통합 팩 (195개 통합 프리셋 @Section)
│   ├── [ExEdit_Plus]/                      # 확장편집 보완 5종 (55개 클래식 서브 스크립트)
│   ├── [ColorIO]/                          # ColorIO_ACES.anm2
│   ├── [CompKit]/                          # CompKit_ProFX.anm2
│   ├── [Mesh3D]/                           # Mesh3D_HardwarePBR.obj2
│   ├── [ParticleFX]/                       # ParticleFX_GPU.obj2
│   ├── [PerfOpt]/                          # PerfOpt_ProfilerHUD.anm2
│   ├── [SmartFX]/                          # SmartFX_NeuralFX.anm2
│   └── [TextVec]/                          # TextVec_Motion.obj2
├── Language/                               # UTF-8(BOM 없음) 차분 다국어 팩 (.aul2)
│   ├── Default.{Aul2Box_Pack,Aul2Box_Plugins,ExEdit_Plus,GfxCore,PerfOpt}.aul2
│   ├── English.{Aul2Box_Pack,Aul2Box_Plugins,ExEdit_Plus,GfxCore,PerfOpt}.aul2
│   ├── 简体中文.{Aul2Box_Pack,Aul2Box_Plugins,ExEdit_Plus,GfxCore,PerfOpt}.aul2
│   └── 한국어.{Aul2Box_Pack,Aul2Box_Plugins,ExEdit_Plus,GfxCore,PerfOpt}.aul2
├── Tools/                                  # build_all.ps1 / verify_all.py / au2_sync_check.py / perfopt_cli.py / LuaLS/
├── NativeSrc/                              # 10개 모듈 C++20 전체 소스 및 PublicSDK v2.0
└── Docs/                                   # 다국어 매뉴얼 · API 레퍼런스 · 제작 가이드 · assets/
```

---

## 2. 설치 · 업그레이드 · 호환성 · 깔끔한 제거

### 2.1 설치판 vs 포터블판 데이터 경로(`%AppData%`)

| 실행 방식 | 판별 기준 | 플러그인 · 스크립트 실제 설치 경로 |
|---|---|---|
| **설치판(기본)** | `aviutl2.exe`와 같은 폴더에 `data\` 폴더가 **없을 때** | `C:\ProgramData\aviutl2\`(하위에 `Plugin\`, `Script\`, `Language\`, `Log\` 등) |
| **포터블판(Portable)** | `aviutl2.exe`와 같은 폴더에 `data\` 폴더가 **있을 때** | `<aviutl2.exe 위치>\data\` |

> **핵심 폴더 깊이 규칙**：AviUtl2는 `Plugin\`, `Script\`, `Font\`, `Alias\`의 **루트 및 1단계 하위 폴더까지만** 자동 인식합니다(예: `Script\[Aul2Box_Pack]\@Aul2Box_Blur.anm2`는 인식되지만 `Script\A\B\Foo.anm2`는 무시됨). 수동 복사 시 폴더가 이중 중첩되지 않도록 주의하세요.

### 2.2 `.au2pkg.zip` 설치 패키지 선택

**드래그 앤 드롭 `.au2pkg.zip`**: 4종 패키지 모두 AviUtl2 공식 8대 최상위 디렉터리 규칙과 `uninstallSubFolderFile=1` 규격을 준수합니다. [GitHub Releases (`https://github.com/nsYW/Aul2Box/releases`)](https://github.com/nsYW/Aul2Box/releases)에서 내려받아 **AviUtl2 메인 창으로 드래그 앤 드롭**한 뒤 재시작하세요:

| 패키지 파일명 | 핵심 포함 구성 | 적합한 사용자 |
|---|---|---|
| **`Aul2Box_Complete_v1.0.0.au2pkg.zip`**(**추천**) | 9종 `.aux2` + `aul2box_core.mod2` + `aul2box.lua` + `@Aul2Box_Shader.anm2` + 38개 사용자 Script2(257개 항목) + 20개 다국어 `.aul2` + `perfopt_cli.py` + 문서 | 대부분의 사용자에게 최적. 전 플러그인과 257개 스크립트, VRAM 버스 연동이 즉시 활성화됨 |
| **`Aul2Box_Core_v1.0.0.au2pkg.zip`** | `GfxCore.aux2` + 코어 3종 + `[Aul2Box_Pack]`(26파일·195 통합 섹션) + `[ExEdit_Plus]`(5파일·55섹션) + 언어 팩 | 스크립트 전체와 코어 GPU 엔진만 경량으로 설치하려는 편집자 |
| **`Aul2Box_Studio_v1.0.0.au2pkg.zip`** | 9종 `.aux2` + 코어 3종 + 연동 스크립트 7개 + 언어 팩 | 3D PBR · AI · 광류 · ACES · SVG/Lottie · 오디오 DSP 중심의 작업자(스크립트 메뉴 최소화) |
| **`Aul2Box_PerfOpt_v1.0.0.au2pkg.zip`** | `PerfOpt.aux2` + `aul2box.lua` + `PerfOpt_ProfilerHUD.anm2` + `Plugin/PerfOpt/Tools/perfopt_cli.py` + 언어 팩 | 제로 훅 고속 대체 필터 · 실시간 성능 모니터 도킹 창 · 스크립트 감사 CLI만 필요한 경우 |

### 2.3 다국어 자동 전환(`한국어.*.aul2`)

- `Language\` 폴더에 **`한국어.*.aul2`**, `English.*.aul2`, `简体中文.*.aul2`, `Default.*.aul2`(일본어 기준) 4개 언어 차분 팩이 포함됩니다.
- AviUtl2 인터페이스 언어를 **한국어**로 전환하면 모든 애니메이션 효과 · 커스텀 오브젝트 · 트랙바 이징 · 카메라 제어 · 장면 전환의 메뉴명, 파라미터 라벨, 툴팁, 도킹 패널이 수동 병합 없이 자동으로 한국어로 표시됩니다.
- 동시에 내부 스크립트 섹션 ID(`@Section@FileStem`)는 모든 언어에서 동일하게 유지되므로, 일본어/영어/중국어/한국어 환경 간 `.aup2` 프로젝트 파일을 주고받아도 호환성이 100% 보존됩니다.

### 2.4 안정적인 공존 및 ABI 격리 설계

1. **바이너리 후킹 0건**：Detours, 인라인 패치, 하드코딩 오프셋이 전혀 없어 AviUtl2 업데이트 및 타 플러그인의 메시지 루프에 간섭하지 않습니다.
2. **정적 `/MT` 런타임 격리**：외부 `vcruntime140.dll` / `msvcp140.dll`을 공유하지 않아 CRT 버전 충돌 위험이 없습니다.
3. **시스템 DLL 안전 로드**：DirectML · DirectWrite · DXGI 등 선택적 시스템 라이브러리는 모두 `LOAD_LIBRARY_SEARCH_SYSTEM32` 플래그로 로드합니다.
4. **완전한 D3D11 상태 보호(`D3D11StateGuard`)**：8개 GPU 플러그인은 `proc_video` 전후에 IA/VS/PS/CS/RS/OM 상태를 완전히 저장·복원하며 파괴적인 `ClearState()`를 호출하지 않으므로, 호스트의 ROV OIT 합성 및 타 GPU 필터 파이프라인과 충돌하지 않습니다.
5. **렌더링 내보내기 시 협력 양보**：AviUtl2가 동영상 출력 단계(`is_saving == true`)에 진입하면 `PerfOpt`가 백그라운드 사전 캐싱 스레드를 자동 일시 중지해 CPU 코어와 VRAM 대역폭을 인코딩 작업에 양보하며, 호스트의 「캐시 지우기」(`on_clear_cache`) 신호 수신 시 임시 VRAM 풀을 즉시 해제합니다.

### 2.5 AviUtl1 보존판(`_Aul2Box_AviUtl1`) 안내

상위 작업 공간에 함께 배치된 `_Aul2Box_AviUtl1\` 폴더는 기존 **AviUtl 1.10 + ExEdit 0.92(32비트 / Lua 5.1 / Shift-JIS CP932)** 전용 최적화·버그 수정판입니다. AviUtl2 데이터 폴더(`%AppData%`)에는 **절대 함께 설치하지 마세요**.

### 2.6 깔끔한 제거(언인스톨) 방법

#### 방법 A: AviUtl2 패키지 관리자로 제거(권장)
1. AviUtl2 메뉴에서 패키지 관리 목록을 열어 설치된 `Aul2Box_*` 패키지를 제거합니다.
2. `package.ini`에 `uninstallSubFolderFile=1`이 선언되어 있고 모든 바이너리의 `DllMain`이 `DisableThreadLibraryCalls`만 수행(DLL 참조 카운트 잠금 없음)하므로, AviUtl2 재시작 후 하위 폴더까지 깨끗이 삭제됩니다.

#### 방법 B: 수동 완전 정리
1. AviUtl2를 종료합니다.
2. `%AppData%`(`C:\ProgramData\aviutl2\` 또는 포터블 `<exe_dir>\data\`)에서 아래 항목을 삭제합니다.
   - `Plugin\` 하위: `AudioKit\`, `ColorIO\`, `CompKit\`, `GfxCore\`, `Mesh3D\`, `ParticleFX\`, `PerfOpt\`, `SmartFX\`, `TextVec\`
   - `Script\` 하위: `aul2box.lua`, `aul2box_core.mod2`, `@Aul2Box_Shader.anm2`, 그리고 `[Aul2Box_Pack]\`, `[ExEdit_Plus]\`, `[ColorIO]\`, `[CompKit]\`, `[Mesh3D]\`, `[ParticleFX]\`, `[PerfOpt]\`, `[SmartFX]\`, `[TextVec]\`
   - `Language\` 하위: `{Default,English,简体中文,한국어}.{Aul2Box_Pack,Aul2Box_Plugins,ExEdit_Plus,GfxCore,PerfOpt}.aul2`
3. AviUtl2를 다시 실행하여 깨끗한 환경을 확인합니다.

---

## 3. 9종 네이티브 `.aux2` 플러그인 상세 및 공유 VRAM 버스 연동

### 3.1 플러그인 요약표

| # | 플러그인 | 역할 요약 | 내장 DXBC | Lua 모듈명 | 연동 스크립트 | 주요 창 / 메뉴 / I/O 진입점 |
|---|---|---|---:|---|---|---|
| 1 | `Plugin\GfxCore\GfxCore.aux2` | 그래픽스 GPU 코어 | 13 | `GfxCore_GPU` (10) | `[Aul2Box_Pack]`(`@2D間接光`·`@シネマ調色`·`@流体反応` 자동 가속) | HDR 필터 2종 + `STBN` 블루노이즈 & `Aul2AovMeta` 공급 |
| 2 | `Plugin\PerfOpt\PerfOpt.aux2` | 성능 최적화 코어 | 16 | `PerfOpt` (16) | `[PerfOpt]\PerfOpt_ProfilerHUD.anm2` | 도킹 창「성능 모니터」(실측 D3D11 GPU 타임스탬프 + DXGI `Trim()`) + 타임라인 감사 + 고속 필터 6종 |
| 3 | `Plugin\AudioKit\AudioKit.aux2` | 네이티브 오디오 DSP · 비트 자동화 | 0 (AVX2) | `AudioKit_Bridge` (5) | `B.soundregister()` / `live_bus()` | 실시간 LUFS 도킹 & MIR 버스 + 8밴드 EQ / O(1) True-Peak 리미터 / FFT 컨볼루션 리버브 / 스펙트럼 디노이즈 + BPM 자동화 4종 |
| 4 | `Plugin\Mesh3D\Mesh3D.aux2` | 하드웨어 D3D11 4×MSAA PBR 3D | 14 | `Mesh3D` (5) | `[Mesh3D]\Mesh3D_HardwarePBR.obj2` | 3D PBR 오브젝트(HDRI IBL / PCSS / Shadow Catcher / XeGTAO / 512본 + VMD + 모프) + `Depth` & `Normal` 공급 |
| 5 | `Plugin\SmartFX\SmartFX.aux2` | 로컬 GPU AI 비주얼 허브 | 21 | `SmartFX` (9) | `[SmartFX]\SmartFX_NeuralFX.anm2` | 제로 카피 D3D11↔D3D12 DirectML + RVM / RIFE / SAM2 / LaMa / 4K 타일 SR + `Depth` / `Normal` / `Matte` 공급 |
| 6 | `Plugin\ParticleFX\ParticleFX.aux2` | GPU 100만 파티클 · MLS-MPM · 볼류메트릭 | 22 | `ParticleFX` (6) | `[ParticleFX]\ParticleFX_GPU.obj2` | 100만 기수 정렬 파티클 + 깊이 충돌 · 256² RGB 멜팅 MLS-MPM · 구름 · 화염/안개; `Depth` & `STBN` 소비 |
| 7 | `Plugin\CompKit\CompKit.aux2` | GPU 광류 · 시네마 합성 스위트 | 34 | `CompKit` (13) | `[CompKit]\CompKit_ProFX.anm2` | McGuire RSMB · 양방향 광류 보간 · 4점 평면 트래커 · 다중 스플라인 Roto · Depth-Peel Z-Defocus · IBK · 플레어; `Flow` 공급 |
| 8 | `Plugin\ColorIO\ColorIO.aux2` | ACES 2.0 색보정 · GPU 스코프 · HDR I/O | 3 | `ColorIO` (8) | `[ColorIO]\ColorIO_ACES.anm2` | 도킹 창「비디오 스코프」+ ACES 2.0 / `.cube` 3D LUT + OpenEXR ZIP & 다층 AOV / `.hdr` / `.pfm` HF64 입출력 |
| 9 | `Plugin\TextVec\TextVec.aux2` | 네이티브 SVG/Lottie · MTSDF 폰트 | 8 | `TextVec` (6) | `[TextVec]\TextVec_Motion.obj2` | SVG2 / Lottie v2 드롭 · 세로 CJK · COLRv1 · LRU 아틀라스 · 가변 폰트 & 4ch MTSDF |

> 참고: 순수 오디오 플러그인인 `AudioKit.aux2`를 제외한 8개 GPU 플러그인은 스크립트에서 제로 카피로 호출하기 위한 숨김 디스패치 필터(`<Name>::Dispatch`, v2.1.10+에서 `FLAG_HIDEMENU`로 메뉴 자동 숨김)를 각각 1개씩 등록합니다.

### 3.2 플러그인별 세부 기능

#### 1. `GfxCore.aux2` (그래픽스 GPU 코어)
- **핵심 기능**: Sannikov 2D Radiance Cascades 전역 조명, Jimenez 13-Tap 6-Mip 플리커 방지 블룸, MacCormack 2D 나비에-스토크스 영속 VRAM 유체, JFA+1 엄밀 유클리드 SDF, 이방성 Kuwahara 유화, 7파장 코시 색수차, AgX / Khronos PBR Neutral 톤매핑, 16슬롯 사면체 3D LUT.
- **필터**: `GfxCore HDR Radiance GI`, `GfxCore HDR Cinematic Post`.
- **버스 공급**: 64×64×16 `R8_UNORM` 3D 시공간 블루노이즈(`GfxCore_GetStbnSRV`).

#### 2. `PerfOpt.aux2` (성능 최적화 코어)
- **핵심 기능**: 사전 컴파일 DXBC 고속 대체 필터 6종, **실측 3슬롯 D3D11 하드웨어 GPU 타임스탬프(`Aul2GpuTimerRing`)**, **DXGI `Trim()` VRAM 회수**, 단 1.2 KB 리드백 GPU 휘도·바운딩박스·256빈 히스토그램 리덕션, DXGI VRAM 및 호스트 RAM 압력 거버넌스, 비동기 프리워밍, 타임라인 병목 감사.
- **창 및 메뉴**: 보기 메뉴 → **`PerfOpt Performance Monitor`**, 설정 메뉴 → **`PerfOpt Audit Timeline`**.
- **6종 제로 카피 고속 필터**: `PerfOpt Fast Blur`, `PerfOpt Fast Glow`, `PerfOpt Fast Outline & Shadow`, `PerfOpt Fast Resize & Anime4K`, `PerfOpt Fast Oklab Chroma Key`, `PerfOpt Fast Noise & Grain`.
- **버스 허브(v2.0)**: `Aul2Box_BusRegisterPluginV2`, `PerfOpt_ReportGpuMetrics`, `PerfOpt_RegisterMemoryConsumer`, `PerfOpt_UnregisterMemoryConsumer`, `PerfOpt_ReportMetrics`.

#### 3. `AudioKit.aux2` (네이티브 오디오 DSP · 비트 자동화)

**BPM 동기화**의 자동 감지와 레이어 지정 모드는 원본 오디오 또는 영상 클립을 따릅니다. 재생 범위나 고정 시작점에서는 클립의 경과 시간과 속도로 위치를 계산합니다. 재생 위치에 키프레임이 있으면 해당 곡선을 따릅니다. Flux는 실제 소리의 어택에 반응합니다.

- **핵심 기능**: AVX2 최적화 32비트 스테레오 DSP. **8밴드 Parametric EQ & Tilt**, **O(1) 4× True-Peak 룩어헤드 리미터** & ITU-R BS.1770-4 라우드니스, **FFT 분할 컨볼루션 리버브** & 8ch Hadamard FDN, **스펙트럼 디노이즈**, WSOLA 피치/보컬 분리, **실시간 LUFS 도킹 & 오디오 MIR 버스(`AudioKit_GetLiveBus` / `live_bus()`)**, 외부 의존성 없는 WAV BPM/비트 자동화.
- **오디오 필터 & 도킹**: `AudioKit Parametric EQ & Tilt`(8밴드), `AudioKit Dynamics & LUFS`(LR4 3밴드 + O(1) True Peak), `AudioKit Hadamard FDN & Convolution Reverb`, `AudioKit Pitch, Vocal & Spectral De-Noise`, 실시간 LUFS/MIR 도킹 창.
- **편집 / 우클릭 메뉴(Undo 지원)**: BPM 자동 감지 및 그리드 설정, 비트 마커 자동 배치, 킥/스네어 드럼 트랜지언트 마킹, 선택 오브젝트 비트 기준 중간점/분할 자동 삽입.
- **Lua 브리지**: `B.soundregister(...)` 및 `obj.module("AudioKit_Bridge")` (`live_bus()` 포함).

#### 4. `Mesh3D.aux2` (하드웨어 D3D11 4×MSAA PBR 3D 엔진)
- **핵심 기능**: 하드웨어 D3D11 4×MSAA PBR 래스터라이저(**14**개 내장 DXBC). 외부 **`.glb`/`.gltf`/`.obj`/`.pmd`/`.pmx`** 및 5종 프리미티브, **HDRI IBL**, **PCSS 가변 반음영 그림자**, **Shadow Catcher**, **XeGTAO**, **512본 스키닝 / VMD 모션 / 모프 타깃**, 이방성 GGX · 클리어코트 · 박막 간섭, AviUtl2 카메라 동기화 및 3D 기즈모.
- **미디어 오브젝트**: `Mesh3D PBR Model`.
- **버스 공급**: 선형 깊이 `R32_FLOAT`(`Mesh3D_GetLastDepthSRV`), 법선(`Mesh3D_GetLastNormalSRV`), `Aul2AovMeta`.

#### 5. `SmartFX.aux2` (로컬 GPU AI 비주얼 허브)
- **핵심 기능**: **21**개 내장 DXBC 셰이더 + **제로 카피 D3D11↔D3D12 DirectML GPU 인터롭**으로 클라우드 전송 없이 로컬 `.onnx` 추론. **RVM** 비디오 매팅, **RIFE** 프레임 보간, **SAM2** 프롬프트 분할, **LaMa** 인페인팅, **4K 타일 초해상도**, Anime4K-v4, 단안 깊이 3D 리라이팅, `inspect_model()` 아키텍처 탐지 지원.
- **GPU AI 필터 & 스크립트 기능**: `SmartFX Anime4K-v4 SuperRes`, `SmartFX Depth & 3D Relight`, `SmartFX Smart Matting`(가이드 필터 + RVM/SAM2), `SmartFX Joint Denoise`, `prepare_frame_interp`(RIFE), `prepare_inpaint`(LaMa).
- **버스 공급**: 단안 깊이, 접선 법선, 전경 소프트 매트, `Aul2AovMeta`.

#### 6. `ParticleFX.aux2` (GPU 100만 파티클 · GPU 2D MLS-MPM · 3D 볼류메트릭)
- **핵심 기능**: D3D11 Compute Shader(**22**개 내장 DXBC) 영속 **100만 기수 정렬 GPU 파티클 + 깊이 버퍼 충돌**, **256² RGB 픽셀 멜팅 GPU 2D MLS-MPM** 4재질 연속체, Nubis 3D 볼류메트릭 구름, 흑체 복사 화염/연기 및 깊이 인식 갓레이 안개.
- **진입점**: 미디어 오브젝트 `ParticleFX GPU 1M Particles` / `ParticleFX 3D Volumetric Clouds`, 필터 `ParticleFX 3D Volumetric Fire & Smoke`.
- **버스 소비**: `Mesh3D` / `SmartFX` 공유 깊이로 파티클 충돌·입체 차폐, `GfxCore` STBN 블루노이즈로 밴딩 제거.

#### 7. `CompKit.aux2` (GPU 광류 · 시네마 합성 스위트)
- **핵심 기능**: 4단계 GPU 양방향 광류(**34**개 내장 DXBC) 기반 **McGuire 타일 최대 속도 RSMB**, **양방향 차폐 인식 광류 보간** & Datamosh, **4점 평면 호모그래피 트래커**, **다중 스플라인 인터랙티브 베지에 Roto**, **Depth-Peel Z-Defocus**, SVGF, One-Euro 안정화, IBK 키어, HDR 광학 플레어, SmartVector UV, Burt-Adelson 5단계 라플라시안 블렌드.
- **필터 목록**: `CompKit RSMB Motion Blur`, `CompKit Flow Retime & Datamosh`, `CompKit Temporal Denoise & Deflicker`, `CompKit Planar Stabilizer`(+ `prepare_planar_track`), `CompKit IBK Pro Chroma Keyer`, `CompKit Bezier Roto Mask`, `CompKit Optical Flares`, `CompKit Z-Defocus`.
- **버스 입출력**: `CompKit_GetLastFlowSRV` & `Aul2AovMeta` 공급, Z-Defocus에서 깊이 & STBN 소비, 라플라시안 블렌드에서 `SmartFX` Matte 소비.

##### Datamosh 모션 효과

디지털 글리치에서 디지털 글리치 → Datamosh 모션 효과를 선택한 다음 알고리즘 분류를 고릅니다. 블록 단위로 찢으려면 이전 메뉴에서 Datamosh 매크로블록 찢기를 선택합니다. 두 모드 모두 디코딩한 프레임을 처리하며 원본 파일을 변경하지 않습니다.

- 움직이는 영상에 공간 가중치, 평균과 누적 또는 벡터 대칭을 적용해 보세요. 이전 3, 5, 10, 15프레임의 움직임 벡터를 평균합니다. 탐색 후에는 동영상 재생 위치를 기준으로 이전 프레임을 가져옵니다. 크기가 다르거나 프레임을 가져올 수 없으면 현재 영상부터 누적합니다. 초기화를 해제하면 효과가 다시 적용됩니다.
- 정지 이미지에도 이동, 회전, 줌, 무작위 블록, 방향 스윕 및 파동을 적용할 수 있습니다. 원본 복원 비율을 낮추면 잔상이 길어집니다. 효과 혼합 비율이 0일 때도 기록은 갱신됩니다.
- 다른 영상의 움직임을 적용하려면 스크립트에서 다른 레이어 번호를 지정합니다. 0은 합성된 배경을 뜻합니다. 독립 네이티브 필터는 배경을 사용합니다.

#### 8. `ColorIO.aux2` (ACES 2.0 색보정 · GPU 스코프 · 네이티브 HDR I/O)
- **핵심 기능**: 64비트 FP16 선형 컬러 파이프라인. **ACES 2.0**, **`.cube` 3D LUT**(`ColorIO_GetLut3DSRV` 공유), 10종 Log IDT, Bradford WB, LGG, 6섹터 커브, 7종 ODT, 4경로 LDS GPU 스코프, 그리고 **OpenEXR ZIP 압축 + 다층 AOV**(`set_exr_aov_layer` / `list_exr_layers`) 무손실 HDR 입출력.
- **진입점**: 도킹 창 **`ColorIO Video Scopes`**, 필터 `ColorIO ACES & Log Grading` / `ColorIO GPU Scopes`, 네이티브 입출력 **`.exr`(Half/Float · ZIP/RLE · 다층 AOV) · `.hdr`/`.pic` · `.pfm`**(`HF64` 정밀도 유지).

#### 9. `TextVec.aux2` (네이티브 SVG/Lottie · MTSDF 가변 폰트 엔진)
- **핵심 기능**: 외부 의존성 없는 **SVG2 / Lottie v2 `.json`**(4×MSAA · HDR 발광 · Trim Paths · 이동 점선 · Wiggle · 패스 오프셋), **세로쓰기 CJK 레이아웃**, **COLRv1** 컬러 벡터 이모지, **LRU 글리프 아틀라스**, DirectWrite 가변 폰트, 4ch 해석적 MTSDF 텍스트, MG 셰이프 레이어.
- **진입점**: 미디어 오브젝트 `TextVec SVG & Lottie` / `TextVec Rich MTSDF Text` / `TextVec Shape Layer`, 및 `.svg`/Lottie `.json` 타임라인 직접 드래그 앤 드롭(AviUtl2 v2.1.10+).

### 3.3 플러그인 간 제로 카피 공유 VRAM 버스(`aul2box_bus`) 연동

모든 `.aux2` 플러그인은 하드 링크 없이 `NativeSrc\PublicSDK\aul2box_bus.hpp`의 참조 카운트 기반 `ScopedSrvRef`로 동일 `ID3D11Device` 상의 GPU 텍스처를 직접 공유합니다(**PCIe 복사 0바이트 · 중복 VRAM 할당 0바이트**).

```mermaid
flowchart LR
    Gfx["GfxCore.aux2<br/>STBN 64x64x16 블루노이즈"] -->|STBN SRV| Comp["CompKit.aux2<br/>Z-Defocus / 라플라시안 블렌드"]
    Gfx -->|STBN SRV| Part["ParticleFX.aux2<br/>볼류메트릭 구름 / 화염 / 안개"]
    Mesh["Mesh3D.aux2<br/>4xMSAA PBR 3D"] -->|3D Depth SRV| Comp
    Mesh -->|3D Depth SRV| Part
    Smart["SmartFX.aux2<br/>단안 깊이 / 법선 / 매트"] -->|AI Depth SRV| Comp
    Smart -->|AI Depth SRV| Part
    Smart -->|AI Matte SRV| Comp
    Comp -->|Flow SRV| Third["하위 / 서드파티 C++ 플러그인"]
    Perf["PerfOpt.aux2<br/>협력 VRAM 회수 & 계측 허브"] -.->|압력 단계별 회수 콜백| Color["ColorIO 등 등록 소비자"]
```

**추천 실전 연동 워크플로 4선**:
1. **3D 모델 / 실사 영상 → 물리 피사계 심도 보케(`Mesh3D` / `SmartFX` → `CompKit Z-Defocus`)**: 상단에 `Mesh3D PBR Model` 또는 `SmartFX Depth & 3D Relight`를 두고 바로 아래에 `CompKit Z-Defocus`(`Depth Source` = 자동 / Mesh3D / SmartFX)를 얹으면, 별도 깊이 맵 내보내기 없이 전·후경 보케와 조리개 날 보케를 실시간 조절할 수 있습니다.
2. **깊이 차폐 볼류메트릭 안개 & 갓레이(`Mesh3D` / `SmartFX` → `ParticleFX 3D Volumetric Fire & Smoke`)**: 안개/스포트 광선 모드에서 `Use SmartFX/Mesh3D Depth`를 켜면 전경 피사체에 의해 정확히 가려지는 입체 안개와 `GfxCore` STBN 블루노이즈 기반 밴딩 제로 광선을 구현합니다.
3. **AI 자동 매팅 → 라플라시안 다중 대역 심리스 합성(`SmartFX Smart Matting` → `CompKit`)**: 전경 레이어에서 `SmartFX Smart Matting`이 공유 `Matte SRV`를 생성하고, `CompKit.prepare_laplacian_blend`(`mask_mode=0`)로 배경과 Burt-Adelson 5단계 융합하여 경계 색오염을 없앱니다.
4. **전 구간 선형 HDR → ACES 2.0 통합 마감 & 실시간 스코프(`Mesh3D`/`ParticleFX`/`GfxCore` → `ColorIO`)**: 상위 이펙트를 `Linear HDR` 패스스루로 출력해 `>1.0` 하이라이트 에너지를 보존한 뒤, 최상단 필터 오브젝트의 `ColorIO ACES & Log Grading` + `ColorIO GPU Scopes`로 통합 톤매핑과 파형 모니터링을 수행합니다.

### 3.4 RTX 5090 실측 벤치마크

측정 환경: **NVIDIA GeForce RTX 5090 / 24스레드 x64**(Hardware D3D11 Feature Level `11_1`, Debug Layer ON).

| 플러그인 / 모듈 및 테스트 부하 | 해상도 / 규모 | 실측 시간 | 환산 FPS / 정밀도 |
|---|---|---:|---|
| `PerfOpt.aux2` FidelityFX CAS(18×18 LDS HDR) | 1920×1080 FP16 | **0.070 ms/frame** | >14,000 FPS, 0 NaN/Inf |
| `GfxCore.aux2` Jimenez 13-Tap 6-Mip Bloom | 1920×1080 FP16 | **0.150 ms/frame** | ~6,667 FPS, 0 NaN/Inf |
| `Mesh3D.aux2` 4×MSAA PBR + 2048² 소프트 그림자 | 1920×1080 FP16 | **0.154 ms/frame** | **6,499 FPS**(CPU 134 ms 대비 ~871×) |
| `ColorIO.aux2` 4경로 LDS GPU 스코프(116 KB 리드백 포함) | 1920×1080 stride=1 | **0.220 ms/frame** | 4,545 FPS(전체 2,073,600 px) |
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
| `AudioKit.aux2` DSP + 비트 MIR(AVX2) | 48 kHz 스테레오 | 실시간 0드롭 | BS.1770-4 `-19.993 LUFS`(목표 `-20.0`), LR4 리플 `< 0.028 dB`, 120 BPM 오차 `0` |

---

## 4. 전체 38개 사용자 Script2(257개 선택 항목) 완전 카탈로그

`Script/` 폴더에는 숨김 셰이더 라이브러리 `@Aul2Box_Shader.anm2`(11섹션·58개 셰이더) 외에도 **38개 파일 · 총 257개의 선택 가능한 Script2 항목**(전체 39개 Script2 · **268** 효과 키 · 합계 **331**개 인라인 HLSL 5.0 셰이더 = **326** `ps_5_0` + **5** `cs_5_0`, 네이티브 내장 DXBC **136**개 포함 총 **467**개 GPU 셰이더)이 수록되어 있습니다. 모든 플래그십 HDR / GPU / 물리 / 오디오 MIR 엔진은 `--select` + `--group@` + `--hide@` 동적 UI로 `[Aul2Box_Pack]`에 단일 통합되어 이중 메뉴와 기능 손실이 전혀 없습니다.

- **`[Aul2Box_Pack]`**: **26파일 · 195개 통합 프리셋 `@Section` 서브 스크립트**(애니메이션 효과 `.anm2` 16파일/**139**섹션, 커스텀 오브젝트 `.obj2` 7파일/**41**섹션, 장면 전환 `.scn2` 1파일/**6**섹션, 카메라 제어 `.cam2` 1파일/**4**섹션, 트랙바 이징 `.tra2` 1파일/**5**섹션)
- **`[ExEdit_Plus]`**: **5파일 · 55개 서브 스크립트**(`.anm2` 25, `.obj2` 15, `.cam2` 3, `.scn2` 10, `.tra2` 2)
- **네이티브 플러그인 연동 스크립트**: **7파일**(`.anm2` 4개, `.obj2` 3개)

> 아래 표의 `@Section` 명칭은 모든 언어 환경에서 공통으로 쓰이는 정식 내부 섹션 키입니다. 한국어 UI(`한국어.*.aul2`) 활성화 시 메뉴와 파라미터가 자연스러운 한국어로 자동 표시됩니다.

### 4.1 핵심 실전 워크플로 하이라이트

1. **만상 입자** (`@Aul2Box_Particle.anm2`)
   - 현재 이미지를 연속 방출합니다. 효과 조합에서 사용할 효과를 선택하세요.
   - 수명 곡선 모드에서 프리셋을 선택합니다. 만상 입자 수명과 힘을 바로 앞에 추가하면 생성, 중간, 소멸 시점별로 크기, 불투명도, 속도와 회전을 조정할 수 있습니다. 공간 이펙트 필드와 같은 슬롯을 지정하면 위치에도 반응합니다.
   - 「입자 간 힘과 충돌 → 상호 작용」에서 인력, 척력 또는 근거리 척력·원거리 인력을 선택합니다. 접촉 시 튕기게 하려면 「+ 충돌」 모드를 선택하세요. 힘만 바꾸려면 본체 바로 앞의 「만상 입자 수명과 힘」에서 수명 프리셋을 「추가 변화 없음」으로 설정하고 「범위 및 세기 지정」을 켜세요.
   - 기존 프로젝트의 외부 효과도 계속 사용할 수 있습니다. 12가지 효과(`@発生パス` · `@寿命と表裏` · `@回転と向` · `@風と乱流` · `@集結と引力` · `@衝突バウンド` · `@変色と音` · `@軌跡と線` · `@粒子分裂` · `@粒子素材` · `@粒子衛星` · `@粒子時間場`)를 필요한 만큼 자유롭게 쌓고 마지막에 **`@粒子出力`**을 두면 서브 애니메이션 · 깊이 정렬 · 블렌드(일반/가산/스크린/곱하기)를 적용해 한 번에 그립니다.
   - 붕괴 계열: `@粒子化崩解`는 3가지 모드(픽셀 폭산[개별 오브젝트 TA 호환] · Voronoi 유리 파쇄 · 2D MLS-MPM 4재질 연속체[액체/젤리/눈/모래])를 하나로 통합했고, `@格子粒子`는 격자 마스크 기반 입자 용해/출현을 제공합니다.
2. **제로 카피 GPU 휘도 맵 전달 → 통합 하프톤 · 다각 마스크 엔진(`@Aul2Box_Mask.anm2`)**
   - 소스 레이어(영상/그라데이션/텍스트 등)에 **`@輝度マップ保存`**(슬롯 `1..16`, 추출 채널 휘도/알파/R/G/B, 원본 숨김)을 붙이면 CPU 리드백 없이 VRAM 캐시 `cache:aul2_luma_1..16`에 저장됩니다.
   - 대상 레이어에 통합 **`@ハーフトーン抜`**을 붙이면 **8종 `fwidth` 해석적 하프톤**(저장 휘도 `t1` 직독), **5종 다각 모자이크 마스크**(휘도 맵 연동), **3~16꼭짓점 다각형 부분 효과**(모자이크/블러/착색/발광/윤곽/절단/3D 추출)를 한 곳에서 전환할 수 있습니다(`@図形マスク` · `@輝度伸縮光`과도 공유).
3. **통합 3D 픽셀 복셀 · HDR GI/플레어/시네마 보정 · 보케/모션블러 & 시각 베지에 궤도**
   - **`@画素3D展開`**(`@Aul2Box_PixelCloud.anm2`)은 6면 복셀 전개(HSLAUVWR · 6형상 · 플렉서스) · 3D 파편 산란 · 레트로 2.5D · 다층 입체 돌출(`extrude_3d`)을 통합합니다.
   - **`@2D間接光`**(GfxCore Radiance Cascades GI + JFA SDF + 2.5D GTAO), **`@光学フレア`**(광학 렌즈 플레어/아나모픽/2.5D PBR 리라이팅+홍채/글로우 리라이팅/프리즘 헤일로), **`@3D光源` → `@3D材質光`**, **`@シネマ調色`**(AgX/GfxCore 시네마 포스트/클래식 RGB/단색·듀오톤/Kuwahara), **`@レンズボケ`**(박막 렌즈/카메라 DOF/틸트시프트/깊이 맵), **`@動感ブラー`**(방향/방사/회전/자동 속도 추종/단측)로 핵심 광학·블러 파이프라인을 일원화했습니다.
   - **`@ベジェ軌道` → `@ベジェ速度`**(`@Aul2Box_Spline.obj2` → `@Aul2Box_Ease.tra2`)는 프리뷰 화면에서 편집한 멀티 베지에 곡선을 $10^{-15}$ Newton-Raphson 트랙 이징 슬롯으로 즉시 전송합니다.
4. **통합 랜덤 트리거 필터(`@ランダムフィルタ`) · 퍼펫 변형(`@パペット`) & 색 버스(`@色取得`)**
   - **`@ランダムフィルタ`**(2임계치+간격 통합 엔진, 6프리셋: 랜덤 래스터 / 랜덤 색수차 / Twitch / 자동 미러 랜덤 밴드 / 랜덤 점멸·확대 / 커스텀 임계), **`@パペット`**(2~12핀 강성·깊이 정렬 · Native/GPU MLS), **`@色取得`**(1~8점 앵커 추출 및 Oklab K-Means++ 팔레트 버스를 `@シネマ調色` · `@TA空間場` · `@変色と音`으로 브로드캐스트)로 핵심 편집을 최단 경로로 처리합니다.
5. **CPU & GPU 2D MLS-MPM 4재질 연속체 물리(액체 · 젤리 · 눈 · 모래)**
   - `@Aul2Box_Sim.obj2 :: @連続体MPM`과 `@Aul2Box_Particle.anm2 :: @粒子化崩解`(모드 2)는 `aul2box_core.mod2`의 주기 스냅샷 지원 AVX2 MLS-MPM을 호출해 타임라인 앞뒤 스크러빙에서도 100% 결정론적으로 동작하며, 1080p 65,536 입자 실시간 연산에는 `ParticleFX.aux2`(`prepare_mpm_2d`) GPU Compute 경로를 사용할 수 있습니다.

---

### 4.2 `[Aul2Box_Pack]` 전체 26파일 · 195개 통합 프리셋 `@Section` 카탈로그

#### A. 애니메이션 효과(`.anm2`: 16파일 · 139개 섹션)

| 파일명 | 카테고리 경로 | 수록 `@Section` 및 한국어 기능 요약 |
|---|---|---|
| **`@Aul2Box_Audio.anm2`**(3) | `Aul2Box\音連動` | **`@音リアクト`**(84대역 CQT / 12음고 / 비트 / 3밴드 + 2차 스프링 + XY 신축 · 방향 블러 · HDR 글로우 & 7파장 색수차), **`@音声バス`**(MIR 6지표를 `B.bus.audio`로 공유), **`@画像波形`**(현재 레이어 UV 절단 2D 블록 VU / 3D 입체 막대 / 3D 원통 롤 오디오 스펙트럼) |
| **`@Aul2Box_Blur.anm2`**(8) | `Aul2Box\ぼかし` | **`@抗閃光発光`**(Jimenez 13-Tap 플리커 방지 블룸 & Dual-Kawase Karis HDR), **`@CAS鮮鋭化`**(AMD FidelityFX CAS), **`@光条星芒`**(다광선 회절 스타 글린트 분광 색수차), **`@レンズボケ`**(박막 렌즈 다각 조리개 & 가우시안 / 3D 카메라 심도 보케 DOF · 거리 자동 투명 · 깊이 안개 / 틸트시프트 / 깊이 맵 보케), **`@動感ブラー`**(방향 · 방사 · 회전 · 소용돌이 · 하드 스미어 · 자동 속도 추종[XY/Z/RZ + 색수차] · 단측 코멧), **`@エッジ保持`**(바이래터럴 · 가이드 · 미디언 · 랜덤 산란 · Kuwahara 유화 · 경계보존 선명화), **`@畳み込み核`**(3×3 · 5×5 컨볼루션 커널 8종), **`@領域内処理`**(알파 윤곽 엄격 보존 영역 내 블러/모자이크 & 4점 앵커 투시 모자이크/국소 블러) |
| **`@Aul2Box_Color.anm2`**(10) | `Aul2Box\色調補正` | **`@シネマ調色`**(시네마 AgX/Oklab · GfxCore 시네마 포스트[Bloom/7파장 색수차/LUT] · 클래식 RGB/16프리셋+색 버스 · 단색/듀오톤 · 이방성 Kuwahara & 그레인), **`@グラデ地図`**(다점 Oklab 그라데이션 맵 · 단계 포스터라이즈 · 3/4색조 · 색채 순환 & 2D 공간 그라데이션), **`@3DLUT`**(`.cube` 사면체 3D LUT & Wasserstein 색 전이), **`@減色と形態`**(Oklab 감색 · K-Means++ · 모폴로지 · 적응 이진화), **`@ディザ二値`**(Otsu/Kittler 자동 임계 · 4커널 오차 확산 · RGB 독립 · 노이즈 이진화 · 와이프 진행 디더 11종), **`@ハレーション`**(듀얼 레이어 물리 필름 할레이션), **`@階調カーブ`**(5점 단조 스플라인 곡선 · 이미지 곡선 · 확장 대비 · 수치 감마 · 메탈 반전 · 포물선 네온), **`@色域ミキサ`**(3×4 RGB 행렬 · 6축 흑백 · 특정 색역 변환 · 채널 교환 · 대역 임계 · 기준색 변환), **`@自動補正`**(FFI 256계조 CDF 균등화 · 공간 마스크 명암 복원 · 조명 균일화 · 3종 그레인 입자화), **`@環境馴染み`**(배경 프레임 자동 색 동화 · Oklab 환경 동화 & 자동 역광 라이트 랩) |
| **`@Aul2Box_Fracture.anm2`**(5) | `Aul2Box\破壊分割` | **`@ガラス破砕`**(Voronoi 방사 물리 파쇄 + 균열 유리 굴절), **`@斬撃カット`**(일도양단 · 평행 · 방사 · 난각 · 동심원 링 · 다축 난격자 슬라이서 + 3D 두께 & 림라이트), **`@ジグソー`**(4단 C1 3차 베지어 탭 · GPU 홈/베벨 · 3D 판지 두께 · 방향 시차 비산/조립), **`@ドミノ倒壊`**(가로 · 세로 도미노 연쇄 전도 · 격자/사선 붕괴 정지 · 6면 3D 블록 돌출), **`@燃焼と溶解`**(흑체 복사 HDR 연소 + 유체 드립 용해 + 연결 요소 자동 분할) |
| **`@Aul2Box_LayerBus.anm2`**(13) | `Aul2Box\レイヤ連携` | **`@残像遅延`**(최대 64단 · 8DOF 3D 궤도 · Oklab 2색 그라데이션 잔상), **`@共有バッファ`**(레이어 간 버퍼 저장 · 불러오기 · 합성 · 멀티 PiP), **`@ボーンIK`**(2D/3D 본 체인 · FABRIK 역운동학 추적), **`@疑似グループ`**(부모 송신 · 자식 지연 추적 · 쿼터니언 공전), **`@視差配置`**(깊이 연동 멀티플레인 패럴랙스 · 겉보기 크기 자동 보정), **`@前フレーム差`**(전후 프레임 움직임 차분 추출 · 모션 글로우), **`@個別遅延`**(개별 오브젝트 10DOF 지연 · 시간보정 · 시간 흔들림 · 인과 물리 스프링 추종), **`@レイヤ連結線`**(크로스 레이어 & 개별 오브젝트 2D/3D 연결선 · 베지에 곡선 · 원호 · 별자리망), **`@2D投影追従`**(3D→2D 카메라 투시 투영 HUD 추적 버스 & 카메라 시선 목표 동기화), **`@範囲変化`**(크로스 레이어 & 개별 오브젝트 방사 근접 필드 변화: 반발/흡인/수동), **`@バス追従配置`**(테이블 셀 자동 배치 & 지그재그 필적 선단 추종), **`@レイヤ連動駆動`**(운동량 기록 · 타깃 속성/이펙트 구동 · 오디오 대역 구동 · 거울 대칭 부모-자식), **`@座標レイアウト槽`**(개별 좌표 레이아웃 스냅샷/모프 & 레이어 간 전체 변환 파라미터 송수신) |
| **`@Aul2Box_Layout3D.anm2`**(7) | `Aul2Box\3D配置` | **`@3D配列`**(황금각 구면 / 위경도 구면 / 다각 궤도 / 다각기둥 UV / 3D 격자 / 계단 원환 / 이중 구면), **`@3D螺旋軌道`**(PGA 모터 ScLERP + Bishop RMF 스플라인 + 등호장 나선), **`@3D貼付立体`**(레이어 매핑 큐브 / 구 / 원기둥 / 원뿔 / 토러스 / 360° 천구), **`@追従目標点`**(현재 레이어 3D 좌표를 카메라 자동 추적 버스에 공개), **`@ベジェ移動`**(2차/3차/다단 3D 베지에 앵커 이동 · 등호장 등속 · 접선 정렬 · TA 문자 정렬), **`@連番配列`**(위상차 영상 & 시퀀스 이미지 격자 · 원형 · 난수 산란 · 구상 3D 배열), **`@3D円軌道`**(단일 레이어 X/Y/Z축 3D 원궤도 배치 & 다각기둥/원통/구면 멀티 UV 매핑) |
| **`@Aul2Box_Lens.anm2`**(11) | `Aul2Box\レンズ変形` | **`@パペット`**(초간편 2~12핀 강성·깊이 정렬 · Native/GPU MLS 변형), **`@レンズ歪み`**(Brown-Conrady / 어안 / 광학 보정 / 극좌표 / 7파장 색수차 / 비네트), **`@四点透視`**(DLT 호모그래피 4점 투시 핀 보정), **`@等角変形`**(해석적 SampleGrad 뫼비우스 · Droste 나선 · 푸앵카레 쌍곡 원판), **`@タイル配置`**(AE 모션 타일 & 4방향 심리스 미러), **`@光学波紋`**(핀치 / 출렁 / 파문 495 / 곡면 / 두루마리 / 위장 / 배경 굴절 유리구 / 캣아이 보케 / 관성 셰이크 / 3방식 UV 변위 / **난류 워프**[`乱流ワープ`: Bridson SDF Curl · OpenSimplex2S · Voronoi · Gabor/Phasor · 액화 · POM · 페이지 컬]), **`@伸縮と変形`**(각 변 신축 / GPU 회전 만화경 / 3D 나비 날갯짓 / 오디오 다각형 변형 / GPU 360° 방위 미러), **`@風揺れ布`**(진자 바람 흔들림+가로 반복 / 4변 고정 3D Simplex-fBm 깃발 펄럭임 / GPU 격자 일렁임), **`@画像モーフ`**(양방향 MLS 2D 이미지 모프 / 다각망 3D 변형 / GPU 다각 경계 탄성 출렁임), **`@輝度伸縮光`**(GPU 휘도 구동 방사 신축 돌출 + 볼류메트릭 빛의 벽 투영), **`@流体反応`**(2D MacCormack Navier-Stokes 유체 연기 & Gray-Scott 반응확산, 자동 GPU→CPU→HLSL) |
| **`@Aul2Box_Light.anm2`**(6) | `Aul2Box\光とGI` | **`@2D間接光`**(GfxCore GPU Radiance Cascades GI + JFA SDF 차폐 + 2.5D 지평선 GTAO), **`@体積光線`**(볼류메트릭 갓레이 광선 + 수면 파동 코스틱스), **`@プラズマ弧`**(SDF 윤곽 플라즈마 · 전격 아크), **`@光学フレア`**(통합 광학 렌즈 플레어 · 아나모픽 줄무늬 · 2.5D 법선 PBR 리라이팅+홍채 · 글로우 리라이팅 · 프리즘 헤일로 · 경면 SSR), **`@3D光源`**(공유 버스 `_G._AUL2_BUS.lights3d` 3D 다중 광원 송신: 점광 · 평행광 · 볼류메트릭 스포트 원뿔 시각화), **`@3D材質光`**(공유 3D 광원 버스 연동 Blinn-Phong/GGX 경면 조명 · 3D 유리 굴절 · 섀도 착색) |
| **`@Aul2Box_Mask.anm2`**(11) | `Aul2Box\マスク合成` | **`@輝度マップ保存`**(제로 카피 GPU 휘도/마스크 저장 `cache:aul2_luma_1..16`), **`@ハーフトーン抜`**(통합 8종 해석적 `fwidth` 하프톤[저장 휘도 `t1` 직독] · 5종 다각 모자이크 마스크[휘도 맵 연동] · 3~16꼭짓점 다각형 부분 효과[모자이크/블러/착색/발광/윤곽/절단/3D 추출]), **`@図形マスク`**(둥근 사각형 / 격자 / 모자이크 / 사선 / 다각별 / 파형 / 노이즈 / 저장 휘도 마스크), **`@高度合成`**(HDR Oklab / Linear 42종 블렌드 · 직접 중첩 · 5종 알파 클립 & 알파 가공), **`@多帯域融合`**(Burt-Adelson 라플라시안 피라미드 & Screened Poisson 심리스 융합), **`@影とリム光`**(긴 그림자 / 면광원 그림자 / 진내부 그림자 / 2D 림라이트 / JFA SDF 외곽선 / 뉴모피즘 / 타 레이어 컷아웃 테두리 / 확대 테두리), **`@解析ワイプ`**(시계 / 방사 블라인드 / 부채꼴 / 사선 / 휘도 와이프), **`@特殊クリップ`**(단측 페더 / 톱니 원 / 삼각 모서리 / 사선 삼각 / 노치 컷 / 반전 사선 / 사선 EX / 사각 변형 클립), **`@筆跡マスク`**(최대 16점 스플라인 붓터치 브러시 마스크: 표시/소거/궤적 칠하기), **`@背景差分抜`**(GPU 배경 차분 크로마/휘도 키잉 · 첫 프레임 자동 취득 · 스필 억제), **`@滑らか縁取`**(GPU 해석적 SDF 매끄러운 메타볼 다층 외곽선 · 2색 그라데이션 · 내외 발광) |
| **`@Aul2Box_Motion.anm2`**(15) | `Aul2Box\動き演出` | **`@定番登場`**(TV 온오프 · 탄성 등장 · 신축 · 분할 · 스텝 모션), **`@カード折紙`**(카드 앞뒤 반전 · 종이접기 · 슬라이드 컷 · Twitch · 3D 페이지 컬 · 아이리스 셔터), **`@展開と立方`**(직육면체 전개 · 루빅스 큐브 · 소실점 공간 · 나선 트위스터), **`@複製配列`**(직선/방사/격자/3D 나선/신축 분할/파형 복제/3D 리피트), **`@枠と輪郭`**(영역 프레임 · GPU SDF 아웃라인 · 윤곽 추적 트레이서), **`@塗りと焦げ`**(지그재그 채우기 · 스플릿 · 붓기 · 오라 방출 · 필름 그을음), **`@硝子と斜影`**(배경 투과 Aero 프로스트 글래스 · 자체 간유리 · 사선 해치 드롭섀도), **`@分割登場`**(슬라이스 · 3D 회전 · 사각 격자 · 점멸 입퇴장 4종), **`@スライド切替`**(다층 시차 컬러 & 이미지 와이프 전환 5방식), **`@動的グリッド`**(재귀 2D BSP 몬드리안/벤토 그리드 · 1D 신축 플렉스 · 이미지 BSP), **`@巻物と渦3D`**(3D 아르키메데스 나선 두루마리 · 양개형 3D 문 · 3D 소용돌이 깔때기 메시), **`@周回と軌道`**(원 이동 · 다중 회전 · CR 랜덤 궤도 · 레이어 동기 다층 진동 · 9슬라이스 패스 변형 · 3D 궤적 리본 매핑), **`@パズル組替`**(15퍼즐 & 10종 격자 재배열 · 플랫 도형 버스트 · 다층 기하 다이아 전환), **`@弾幕と追向`**(방사 벽반사 탄막 · 다파 링 탄막 · BPM 격자 점멸 · 이동 벡터 자동 진행 방향 정렬), **`@Trackingライン適用`**(Easy 궤적선 앵커 · `@Trackingライン` 공유 버스 선상 추종 복제 · 타 레이어 운동 궤적 배치) |
| **`@Aul2Box_Particle.anm2`**(18) | `Aul2Box\粒子` | 만상 입자 수명과 힘 · **`@粒子本体`**(현재 레이어 스프라이트 이미터 · 단독/대기 합성), **`@発生パス`**(그리드/구면/링/라인/나선/하트), **`@寿命と表裏`**(수명 스케일 · 페이드 · 앞뒤 반전), **`@回転と向`**(3D 회전 · 빌보드 · 진행 방향 정렬), **`@風と乱流`**(중력 · 바람 · 3D Curl · 소용돌이 · 공기 저항), **`@集結と引力`**(앵커 흡인/반발 · 퍼넬 집결), **`@衝突バウンド`**(바닥 · 측벽 · 구체 바운스), **`@変色と音`**(Oklab 변색 · 색 버스 · 오디오 연동), **`@軌跡と線`**(리본 궤적 · 근접 플렉서스 연결선), **`@粒子化崩解`**(픽셀 폭산 TA 호환 · Voronoi 유리 파쇄 · MLS-MPM 4재질 연속체 붕괴), **`@格子粒子`**(격자 마스크 입자 용해/출현), **`@粒子出力`**(서브 애니메이션 · 깊이 정렬 · 블렌드 · 일괄 렌더링), **`@粒子分裂`**(공중 분열 · 충돌 분열 · 원주/구면 공전 · 흔들림 도약 · 급정지), **`@粒子素材`**(멀티 스프라이트 공급: 문자열 분해 · 폴더 시퀀스 · 격자 절단 · 정다면체 · 유리 물방울), **`@粒子衛星`**(위성 퍼넬 · 동심 행성 고리 · 나선 공전), **`@粒子時間場`**(LFO 시간 신축 · 가감속 곡선 · 프리즈 창 · 역행 펄스) |
| **`@Aul2Box_Physics2D.anm2`**(1) | `Aul2Box\粒子` | **`@2D剛体`**(통합 2D 물리 엔진: 결정론 2D 강체 5형상 레이어 연결 + XPBD Voronoi 파쇄 / XPBD 천 깃발 / XPBD 소프트바디) |
| **`@Aul2Box_PixelCloud.anm2`**(5) | `Aul2Box\取色点群` | **`@色取得`**(화면 색 추출 · Oklab 팔레트 추출 · 레이어 간 색 버스 연동), **`@点群変形`**(Sinkhorn 최적 수송 · 3D Hilbert 점군 모핑), **`@3D点群`**(3D 버텍스 점군 · 와이어프레임 · 별자리 링크), **`@モザイク画`**(프로시저럴 · 로컬 사진 폴더 매칭 · Perlin 다중 모자이크 아트), **`@画素3D展開`**(통합 6면 복셀 전개[HSLAUVWR · 6형상 · 플렉서스] · 3D 파편 산란 · 레트로 2.5D · 다층 입체 돌출 `extrude_3d`) |
| **`@Aul2Box_Stylize.anm2`**(12) | `Aul2Box\スタイル` | **`@ランダムフィルタ`**(통합 2임계치+간격 엔진 6프리셋: 랜덤 래스터 / 랜덤 색수차 / Twitch / 자동 미러 랜덤 밴드 / 랜덤 점멸·확대 / 커스텀 임계), **`@油絵筆致`**(이방성 Kuwahara 유화 · 해석적 해칭 · 3D GGX 점묘), **`@線画スケッチ`**(DoG / Scharr 선화 · DomainTransform 연필 · 드라이브러시 12종), **`@ピクセル整列`**(Oklab 고속 픽셀 소팅 · 결정 모자이크 · 벌집 베벨), **`@デジタル崩壊`**(PCG 글리치 · 주사선 Modulator · CrushJPG DCT 열화), **`@VHSテープ`**(물리 NTSC YIQ VHS 아날로그 열화 & LED/CRT 저해상도), **`@クラフト加工`**(엠보스 · 수채 번짐 · 페이퍼컷 · 간유리 · 셀 셰이딩), **`@ペン版画調`**(GPU 5종 판화·스케치: 펜화 · 노트지 · 목탄화 · 석고 · 8방향 러프 선화), **`@引き延ばし`**(3대역 중앙 신축 · 수동/자동 방향 픽셀 스트레치 · 끝단 클램프 신축), **`@等高線`**(기울기 정규화 안티앨리어싱 등고선 · 단채 지형도 · 3D Z적층 테라스), **`@質感トゥーン`**(통합 망점 & 만화 툰: 만화 스크린톤 · CMYK 4판/RGB/별색/신문 인쇄 망점 · 단색 하프톤), **`@低ポリ幾何`**(Delaunay 로우폴리 삼각 분할 · 단차 타일 모자이크 · 다축 정밀 색수차 · 다단 리샘플 모자이크) |
| **`@Aul2Box_Text.anm2`**(7) | `Aul2Box\文字演出` | **`@TA定番演出`**(통합 텍스트 애니메이터: 기본 등장 27종 + 확장 연출 10종 + 자유 배치·원형 6종), **`@文字グリッチ`**(암호 해독 · 깨진 문자 · 입력기 변환풍), **`@文字ビート`**(CQT 음고 분석 + 2차 스프링 탄성 + 발광 플래시), **`@文字組版`**(가라오케 스윕 / 엔딩 크레딧 / 자동 배경 박스 / 파도·원·나선 / 자간 정렬), **`@TA空間場`**(통합 3D 공간장 5종 + 문자별 Oklab 착색·그라데이션 4종 + 공간·착색 1패스 복합), **`@切抜枠文字`**(오려붙이기 풍 · 5종 도형 프레임 · 매달린 실 · 접힌 리본 틀 · 리본 루프), **`@文字統合`**(통합 렌더링 · 중간점 연동 · 문자 큐브 · 오디오 복셀) |
| **`@Aul2Box_Utility.anm2`**(9) | `Aul2Box\便利機能` | **`@ドット拡大`**(정수 배율 최근접 픽셀 확대 · 픽셀 그리드), **`@画面フィット`**(자동 화면 맞춤 · 9방향 정렬 · 정수 배율 스냅), **`@XY微調整`**(독립 XY 스케일 · 피벗 · 크롭 · 반전 · 정밀 좌표 회전), **`@画像入出力`**(WIC 단일/시퀀스 이미지 로드 · 안전 PNG/BMP 내보내기), **`@間引と素数`**(스트로브 프레임 홀드 · 소수 체 배지 `prime_sieve`), **`@スロット切替`**(폴더 이미지/영상 슬롯 회전 · 10종 심리스 전환 · 랜덤 클립 전환), **`@4対3端埋め`**(4:3 · 세로 영상 16:9 필러박스 GPU 블러/미러/그라데이션 여백 채움), **`@可変動画`**(속도 적분 기반 가변 속도 · 역재생 · 왕복 루프 영상 및 시퀀스 재생), **`@中点無視設定`**(무시 중간점 CSV 마스크 · 전체화 · 보간 방식을 `_G._AUL2_BUS.ignore_mid`로 발행해 `@中点無視`와 연동) |

#### B. 커스텀 오브젝트(`.obj2`: 7파일 · 41개 섹션)

| 파일명 | 카테고리 경로 | 수록 `@Section` 및 한국어 기능 요약 |
|---|---|---|
| **`@Aul2Box_GFX.obj2`**(20) | `Aul2Box\図形生成` | **`@インク飛沫`**(점성 smin 잉크 스플래터), **`@紙飛行機`**(3D 종이비행기 · 멀티컬러 컨페티), **`@スマート矢印`**(벡터 SDF 화살표 · 곡선 베지에 · 원호 화살표 · 콜아웃), **`@魔法陣HUD`**(기하학 마법진[링 텍스트·`{n/m}` 별 다각형] · SF 타깃 락 HUD), **`@和柄模様`**(전통/그래픽 패턴 8종: 체커·물떼새·교차 화살깃·삼베잎·4색 타탄·도트·스트라이프·깅엄), **`@装飾枠線`**(점선 프레임 · CODE128 바코드 · 출렁 테두리 · 스크리블 · 괘선 · CAD 격자), **`@分岐稲妻`**(재귀 분기 번개 플라즈마 · HDR 코로나 발광), **`@時計と図表`**(시계[9서식 문자판·스텝 초침] · 원/막대 그래프 · 임의 N시드 토너먼트 대진표 · 활성 전환 모의 창 · 5×7 도트 텍스트), **`@レンズフレア光源`**(직접 배치하거나 먼저 그려지는 3D 광원 번호 또는 Mesh3D 장면 광원 레이어에 연결합니다. 조합 4종과 단일 요소 9종을 제공하며 평행광은 기본적으로 꺼져 있습니다.), **`@光学と質感`**(HLSL 6종: 반짝임 · 이중 무지개 링 · 나뭇잎 햇살 · 홀로그램 포일 · 올드필름 노이즈 · 해돋이), **`@動的図形`**(7종: 랜덤 라인 · 파동 입자 · 랜덤 워크 · 랜덤 링 · 미터 · 별과 괄호 · 흔들리는 다각형), **`@UI基本図形`**(HLSL 5종: 둥근 사각형 · 마름모 · 광택 아쿠아 프레임 · 필 라벨 · 3D 푸시 버튼), **`@運動図形`**(4종: 구르는 2D 정다각형 · 구르는 3D 다면체 · 찌그러지며 튀는 물리 공 · 꿈틀거리는 파동체), **`@順次出現形`**(4종: 순차 도형 열 · 순차 막대 열 · 회전 터빈 블레이드 · 육각 벌집 격자), **`@色彩スコープ`**(하위 레이어/공유 슬롯 RGB 휘도 히스토그램 · 파형 모니터 · 벡터스코프), **`@テーブル罫線`**(불균등 분할 · 사선 · 셀 병합 · 헤더 채움 · 셀 중심 버스 공개), **`@造形図形`**(6종: 임의 3D 다각형 · 22형 퍼즐 조각 · 조롱박 · 색상환 · 트럼프 카드 · 별 궤적 & 망성), **`@スプライト字`**(외부 PNG 그리드 비트맵 폰트 · 0패딩 수치 HUD 카운터 · 커닝/정렬), **`@編集画面UI`**(타임라인 눈금자 · 다층 클립 · 재생 헤드 · 오디오 파형 트랙 · 창 테두리), **`@計測補助`**(3D 카메라 XYZ 축 · 투시 바닥 격자 · 투명 각도기 · 내보내기 시 자동 숨김) |
| **`@Aul2Box_Model3D.obj2`**(3) | `Aul2Box\3D図形` | **`@3Dモデル`**(OBJ/PMD 로드 · DQ 비틀림 링 스키닝 · PBR 프리미티브[구/링/큐브] · PCF 소프트 그림자 · 요철 법선 · 천 광택 · AgX), **`@基本3D立体`**(8종 PBR 기본 입체 + **`SDFレイマーチCSG`** 프리셋[순수 GPU HLSL 3D SDF 4장면]), **`@3Dトンネル`**(패싯 사이버 터널 & 비행 토러스 메시 · 파동 왜곡 · 선화/입체 · 거리 안개) |
| **`@Aul2Box_PhysicsWorld.obj2`**(1) | `Aul2Box\粒子` | **`@2D物理場`**(2D 강체 물리 월드 관리: 중력 · 경계 벽 · 경사 지형 · 디버그 프레임, `@2D剛体`와 연동) |
| **`@Aul2Box_Sim.obj2`**(4) | `Aul2Box\物理生成` | **`@10万粒子`**(AVX2 10만 SoA 파티클 · 4어트랙터/와류/Boids/SPH/3D 비 · JFA SDF 레이어 충돌 · Bishop RMF 3D 리본), **`@連結と群衆`**(공간 해시 플렉서스 네트워크 + 3D Boids 군집 + 정다면체 격자선), **`@流体と波紋`**(2D MacCormack 유체 연기 / 간섭 파문 / 홍채 비눗방울 / 3D 눈·비 / 집중선), **`@連続体MPM`**(2D MLS-MPM 액체·젤리·눈·모래 + 통합 XPBD 강체·천·연체·파쇄) |
| **`@Aul2Box_Spectrum.obj2`**(4) | `Aul2Box\音図形` | **`@棒スペクトル`**(2D 막대 · 3D 입체 · 이력 파형 · 3D 파동 띠 + **84대역 CQT 음계 스펙트럼**[막대+링/만다라/7옥타브 나선] · **12음 크로마그램** · **롤링 스펙트로그램**), **`@円スペクトル`**(원형 링 스펙트럼 + 12음고 크로마그램 휠 + 3D 오디오 구체), **`@波形オシロ`**(롤링 오실로스코프 + HDR 발광 파형 리본), **`@3D立体波形`**(3D 막대 / 컬러 판 / 선 큐브 / 링 트랙 / 동심원 / 구면 파형 6양식 오디오 입체 렌더) |
| **`@Aul2Box_Spline.obj2`**(5) | `Aul2Box\曲線パス` | **`@滑らか曲線`**(Catmull-Rom / 베지에 / TCB / NURBS + 장식 라인), **`@3Dリボン`**(Bishop 이중 반사 RMF 3D 리본 · 원통 튜브 · 나선/리사주 + PGA 비틀림), **`@移動軌跡線`**(실시간 이동 이력 · 타깃 버스 추적 · 동적 모션 궤적 리본), **`@ベジェ軌道`**(시각 멀티 베지에 궤도 에디터 · `@ベジェ速度` 궤도 슬롯으로 송신), **`@Trackingライン`**(2D/3D 다중 앵커 7종 궤도 리본/스탬프 & `_G._AUL2_BUS.trackline` 버스 발행) |
| **`@Aul2Box_Text3D.obj2`**(5) | `Aul2Box\文字図形` | **`@立体文字`**(3D PBR 돌출 + 3ch MSDF 벡터 + 네온 선화), **`@ネオン面取字`**(해석적 $C^2$ SDF 베벨 + 경면 광택 + 네온 윤곽), **`@パス文字`**(원호 · 원주 · 사인파 · 베지에 곡선 텍스트 배치), **`@打鍵変換`**(일본어 IME 타이핑 · 모바일 멀티탭 · Unicode 코드 시프트 · 문자 스왑 · 랜덤 폰트), **`@自在文字配置`**(문자별 폰트 · 크기 · 색 · Z · RZ · 종횡비 CSV 덮어쓰기 + 최대 32 드래그 앵커 & 3D 드리프트) |

#### C. 트랙바 이징 · 카메라 제어 · 장면 전환(`.tra2` / `.cam2` / `.scn2`: 3파일 · 15개 섹션)

| 파일명 | 카테고리 / 메뉴 | 수록 `@Section` 및 한국어 기능 요약 |
|---|---|---|
| **`@Aul2Box_Ease.tra2`**(5) | 트랙바 이징 / `Aul2Box\イージング` | **`@解析補間`**(41종 Penner / 구심 Catmull-Rom / TCB / 오일러 나선 클로소이드 / 이산·연속·임계 난수), **`@物理バネ`**(AE 2×2 행렬 지수 2차 스프링 · $C^1$ 종단 닫힘 · 탄성 오버슈트), **`@ベジェ速度`**(AE 속도 영향도 · 3차 베지에 Newton-Raphson $10^{-15}$ · 시각 궤도 슬롯 연동), **`@間引と音連動`**(스텝 간격 Posterize · 오디오 버스 연동 Audio-Link), **`@中点無視`**(`@中点無視設定`과 연동하여 지정 중간점을 매끄럽게 관통 보간) |
| **`@Aul2Box_Camera.cam2`**(4) | 카메라 제어 / `Aul2Box\カメラ` | **`@螺旋カメラ`**(3D PGA 모터 나선 보간 ScLERP · 공전 궤도 · VMD 불러오기 · 팬/틸트 · 레이어 추적), **`@カメラ揺れ`**(다주파 감쇠 관성 3D 셰이크 · 핸드헬드 호흡 드리프트 · 스마트폰 흔들림), **`@平行カメラ`**(초협각 FOV 평행 투영 Orthographic · 등각 아이소메트릭), **`@自動追従`**(레이어 간 타깃 자동 추적 · 카메라 상태 버스 저장/불러오기 상대 보정) |
| **`@Aul2Box_Transition.scn2`**(6) | 장면 전환 / `Aul2Box\切替演出` | **`@多帯域切替`**(Burt-Adelson 4단계 라플라시안 다중 대역 융합), **`@網点ディザ切`**(하프톤 망점 · 8×8 Bayer · Floyd-Steinberg 오차 확산 와이프 · 휘도 비균일 디졸브), **`@シャッター切`**(기계식 다날 셔터 · 아이리스 개폐 · 사선 블라인드), **`@3D回転切替`**(큐브 · 깊이 스왑 · 원통 · N각기둥 회전 · 격자 큐브 반전 · 분할 슬라이드), **`@モザイク切替`**(모자이크 T · 그리드 직사각형 타일 · 분할 슬라이드), **`@波紋と閃光切`**(유기 리플 · 휩 팬 · HDR 플래시 · 물방울 아이리스 · 다중심 동심 수파문) |

---

### 4.3 `[ExEdit_Plus]` 확장편집 보완 스위트(5파일 · 55개 서브 스크립트) · 기존 프로젝트 전용

| 파일명 | 분류 | 수록 서브 스크립트(총 55종) |
|---|---|---|
| **`@ExEdit_Plus.anm2`** | `.anm2`(25) | `震える`(흔들림) / `振り子`(진자) / `弾む`(튀기) / `座標の拡大縮小(個別オブジェクト)` / `画面外から登場` / `ランダム方向から登場` / `拡大縮小して登場` / `ランダム間隔で落ちながら登場` / `弾んで登場` / `広がって登場` / `起き上がって登場` / `何処からともなく登場` / `反復移動` / `座標の回転(個別オブジェクト)` / `立方体(カメラ制御)` / `球体(カメラ制御)` / `砕け散る` / `点滅` / `点滅して登場` / `簡易変形` / `簡易変形(カメラ制御)` / `リール回転` / `万華鏡` / `円形配置` / `ランダム配置` |
| **`@ExEdit_Plus.obj2`** | `.obj2`(15) | `集中線` / `走査線` / `カウンター` / `レンズフレア` / `雲` / `星` / `雪` / `雨` / `ランダム小物配置(カメラ制御)` / `ライン(移動軌跡)` / `扇型` / `多角形` / `周辺ボケ光量` / `フレア` / `水面` |
| **`@ExEdit_Plus.cam2`** | `.cam2`(3) | `手ぶれ`(핸드헬드) / `目標中心回転`(목표 중심 공전) / `目標サイズ固定視野角`(돌리 줌) |
| **`@ExEdit_Plus.scn2`** | `.scn2`(10) | `発光` / `レンズブラー` / `ドア` / `起き上がる` / `リール回転(シーン)` / `図形ワイプ` / `図形で隠す` / `図形で隠す(放射)` / `砕け散る(シーン)` / `ページめくり` |
| **`@ExEdit_Plus.tra2`** | `.tra2`(2) | `補間移動`(보간 이동) / `回転`(회전) |

### 4.4 네이티브 `.aux2` 플러그인 연동 스크립트(7종)

| # | 파일명 | 분류 | 연동 플러그인 | 요약 |
|---:|---|---|---|---|
| 1 | `[ColorIO]\ColorIO_ACES.anm2` | `.anm2` | `ColorIO.aux2` | 10 Log IDT × 7 ODT · Bradford WB · LGG · 6섹터 커브 · 스코프 연동(미설치 시 인라인 HLSL 자동 폴백) |
| 2 | `[CompKit]\CompKit_ProFX.anm2` | `.anm2` | `CompKit.aux2` | RSMB / 보간·Datamosh / SVGF / IBK 키어 / 광학 플레어 / Z-Defocus / 평면 안정화 통합 브리지 |
| 3 | `[PerfOpt]\PerfOpt_ProfilerHUD.anm2` | `.anm2` | `PerfOpt.aux2` | 프리뷰 오버레이 실시간 계측 HUD · LuaJIT Trace/NYI 진단 · 고속 GPU 벤치마크 비교 |
| 4 | `[SmartFX]\SmartFX_NeuralFX.anm2` | `.anm2` | `SmartFX.aux2` | Anime4K-v4 · 단안 깊이 3D 리라이팅 · 가이드 매팅 · Joint NLM 디노이즈 통합 브리지(HLSL 폴백 포함) |
| 5 | `[Mesh3D]\Mesh3D_HardwarePBR.obj2` | `.obj2` | `Mesh3D.aux2` | 4×MSAA PBR / 와이어프레임 / 법선 / 깊이 / UV / 그림자 뷰 전환 지원 3D 엔진 브리지 |
| 6 | `[ParticleFX]\ParticleFX_GPU.obj2` | `.obj2` | `ParticleFX.aux2` | GPU 100만 파티클 · 3D 볼류메트릭 구름 · 화염/연기 · 깊이 인식 갓레이 안개 통합 브리지(HLSL 폴백 포함) |
| 7 | `[TextVec]\TextVec_Motion.obj2` | `.obj2` | `TextVec.aux2` | SVG/Lottie · DirectWrite 가변 폰트 MTSDF 텍스트 · MG 셰이프 레이어 통합 브리지(HLSL 폴백 포함) |

---

## 5. 성능 최적화 · 오프라인 감사 · 문제 해결

### 5.1 `PerfOpt` 실시간 성능 모니터 도킹 창 활용

보기 메뉴에서 **`PerfOpt Performance Monitor`**를 열면 편집 중 프레임 드롭 원인을 실시간으로 파악할 수 있습니다.
- **Frame Time (ms)**: 단일 프레임 소요 시간의 `EMA`, `P95`, `Max`를 표시하여 60 FPS 예산(`16.67 ms`) 충족 여부를 즉시 확인합니다.
- **DXGI VRAM & Host RAM**: GPU 사용 VRAM / OS 할당 예산 및 호스트 메모리 워킹셋을 녹색(`OK`) · 주황(`WARN`) · 적색(`CRIT`) 압력 단계로 경고합니다.
- **Top Hotspots**: 가장 무거운 필터/스크립트 순위와 **`RB`(GPU→CPU 픽셀 리드백 횟수)**를 표시합니다. `RB > 0`인 구형 스크립트를 `PerfOpt` 고속 필터나 순수 HLSL 스크립트로 교체하면 체감 속도가 극적으로 올라갑니다.
- **원클릭 버튼**: `Audit Timeline`(타임라인 전체 무거운 블러/외곽선/리드백 병목 일괄 스캔), `Purge VRAM Pool`(임시 VRAM 풀 즉시 해제 및 전 등록 플러그인 협력 회수 브로드캐스트), `Reset Stats`(누적 통계 초기화).

### 5.2 자동 검증 · 통합 빌드 · `Tools/perfopt_cli.py` 오프라인 감사 명령어

Python 3.9+ 환경에서 실행할 수 있습니다(VS Code LuaLS 자동 완성은 루트 `.luarc.json` + `Tools/LuaLS/`로 즉시 활성화):

```powershell
# 0. 저장소 일괄 검증 · 동기화 감사 · 원커맨드 CMake + Ninja 통합 빌드
python Tools/verify_all.py
python Tools/au2_sync_check.py
.\Tools\build_all.ps1 -RunTests

# 1. Script2 정적 감사 + 실제 fxc.exe (/WX /Ges /O3) 셰이더 컴파일 검증
python Tools/perfopt_cli.py audit-scripts "C:\ProgramData\aviutl2\Script"

# 2. fxc 생략 후 LuaJIT / NaN / BOM 고속 감사(HIGH 이상만 표시)
python Tools/perfopt_cli.py audit-scripts "C:\ProgramData\aviutl2\Script" --no-fxc --severity HIGH

# 3. 네이티브 .aux2 / .mod2 바이너리 PE 보안 강화 및 AVX2 격리 감사
python Tools/perfopt_cli.py audit-binaries "C:\ProgramData\aviutl2\Plugin"

# 4. 안전한 자동 수정 미리보기 및 적용(엄격 UTF-8 BOM 없음으로 저장)
python Tools/perfopt_cli.py fix --dry-run "C:\ProgramData\aviutl2\Script\MyPack"
python Tools/perfopt_cli.py fix --apply "C:\ProgramData\aviutl2\Script\MyPack"

# 5. 종합 건강 점수와 핫스팟 목록 Markdown 리포트 생성
python Tools/perfopt_cli.py report "C:\ProgramData\aviutl2" -o au2_health_report.md
```

### 5.3 로그 진단 및 자주 묻는 문제 해결

AviUtl2 실행 로그는 **`C:\ProgramData\aviutl2\Log\`**(포터블판은 `<exe_dir>\data\Log\`)에 저장됩니다.

| 증상 | 주요 원인 | 해결 방법 |
|---|---|---|
| 드래그 앤 드롭 설치 후 메뉴에 표시되지 않음 | AviUtl2를 재시작하지 않았거나, 수동 압축 해제 시 폴더가 2단계 이상 중첩됨 | AviUtl2를 재시작하고 `Script\` 및 `Plugin\` 하위 깊이가 **1단계 이하**인지 확인 |
| 스크립트 헤더 수정 후 「캐시 지우기」가 반영되지 않음 | AviUtl2 「캐시 지우기」는 Lua 본문과 HLSL만 다시 로드하며 `--track@` 등 UI 헤더 선언은 재파싱하지 않음 | 헤더 지시어를 추가·수정한 뒤에는 반드시 AviUtl2를 재시작 |
| 로그에 `RequiredVersion` 미달 경고 출력 | 호스트 AviUtl2 버전이 v2.00 beta35(`2003500`) 미만 | AviUtl2를 최신 안정판(v2.1.23+ 권장)으로 업데이트 |
| 인라인 HLSL 컴파일 실패 | 수정한 셰이더가 AviUtl2 강제 `/WX`(경고를 오류로 처리)에 걸림 | `python Tools\perfopt_cli.py audit-scripts <파일>`로 행 번호와 `X3556`/`X3577` 경고 위치를 확인하여 수정 |
| `@連続体MPM` 또는 `@3Dモデル`에서 네이티브 모듈 누락 안내 | `Script\aul2box_core.mod2` 또는 `Script\aul2box.lua`가 `Script\` 루트에 없음 | `aul2box.lua` · `aul2box_core.mod2` · `@Aul2Box_Shader.anm2` 3개 파일을 반드시 `Script\` 최상위에 배치 |
| `SmartFX`에 지정한 `.onnx` 모델이 로드되지 않음 | UNC 네트워크 경로(NTLM 유출 방지 차단) 또는 DirectML 미지원 환경 | `.onnx` 파일을 로컬 드라이브에 배치. 미지정 시에도 내장 21개 DXBC 셰이더가 기본 작동함 |
| 4K 다중 레이어 출력 시 VRAM 점유율이 높음 | 여러 플러그인의 히스토리 프레임 풀이 동시 상주 | 「성능 모니터」에서 `Purge VRAM Pool`을 누르거나 `편집 → 캐시 지우기` 실행. `ColorIO GPU Scopes`는 `Sample Stride`를 `2` 또는 `4`로 상향 |

버그 제보나 기능 요청은 [GitHub Issues (`https://github.com/nsYW/Aul2Box/issues`)](https://github.com/nsYW/Aul2Box/issues)에 등록해 주세요. 전체 소스와 최신 배포판은 [Aul2Box GitHub 저장소](https://github.com/nsYW/Aul2Box)에서 확인할 수 있습니다.

## 플레어, 카드 댄스 및 자동 안정화

- 사용자 정의 오브젝트에서 **광학 플레어 (독립 광원)** 를 추가합니다. Mesh3D 카메라 깊이는 같은 카메라에서 먼저 그린 모델에 적용됩니다. 음량, 저음, 박자 또는 광원 주변의 배경 밝기에 연동할 수 있습니다. 텍스처는 로컬 라이브러리에서 읽으며 예전 이름은 비슷한 이미지로 대체할 수 있습니다.
- 미디어에 **오브젝트 분할＋ → 카드 댄스** 를 적용하고 진행파를 선택합니다. 현재 이미지, 다른 레이어, 외부 이미지, 프랙탈 노이즈, 주파수 대역 또는 박자를 사용해도 됩니다. 기본값은 이미지 밝기입니다. RGB를 켜면 각 색이 X, Y, Z 이동과 회전을 제어합니다. 음수 지연은 순서를 반대로 바꾸며 시작 시간을 설정하면 완화 곡선이 적용됩니다.
- CompKit의 6DOF 평면안정에서 **자동 안정화** 를 켜고 처음부터 순서대로 재생합니다. 일정한 이동을 유지하면서 국소 흔들림을 줄이고 자동으로 자릅니다. 확대 한계에서는 가장자리를 반사해 채웁니다. 탐색하면 궤적을 다시 분석합니다.

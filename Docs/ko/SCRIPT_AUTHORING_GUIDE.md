# AviUtl2 + Aul2Box Script2 제작 · 최적화 실전 가이드

> 아래 색인은 v1.0.0의 번호를 유지합니다. RC4의 스크립트 파일 2개, 메뉴 7개 및 네이티브 함수 2개 추가 사항은 [이전 안내서(중국어)](../zh-CN/CLASSIC_COMPATIBILITY.md)를 참고하세요.

> [English](../en/SCRIPT_AUTHORING_GUIDE.md) | [简体中文](../zh-CN/SCRIPT_AUTHORING_GUIDE.md) | [日本語](../ja/SCRIPT_AUTHORING_GUIDE.md) | **한국어** | [README로 돌아가기](../../README.ko.md) | [사용자 매뉴얼](USER_MANUAL.md) | [API 레퍼런스](API_REFERENCE.md) | [GitHub](https://github.com/nsYW/Aul2Box)
>
> **AviUtl ExEdit2(AviUtl2 / LuaJIT 2.1 / D3D11 FP16 프리멀티플라이드 선형 HDR)** 및 **Aul2Box** 위에서 크래시 제로 · GC 스터터 제로 · 엄격 HLSL 5.0 준수 Script2 스크립트를 작성하기 위한 실전 가이드입니다.
> 하단의 **6종 실전 템플릿**은 모두 실제 `luaJIT.dll`(`$env:AVIUTL2_DIR` 기반) 및 Windows SDK `fxc.exe /WX /Ges /O3` 검증을 통과했으며, `%AppData%\Script\`에 바로 저장해 실행할 수 있습니다.

> **서드파티 스크립트 제로 락인 권장 진입점**: `local ok, aul2 = pcall(require, "aul2_sdk"); local obj = ok and aul2.wrap(obj) or obj`(선택 `{ accelerate = true }`) 두 줄만으로 기본 `obj.*` 호환성을 유지하면서 `obj:blur/glow/outline/quads/camera/light/audio_level/publish`와 `aul2.math` / `aul2.engine`을 사용할 수 있으며, Aul2Box 미설치 환경에서도 자동 폴백됩니다. 자세한 내용은 [API 레퍼런스](API_REFERENCE.md)를 참고하세요.

---

## 목차

1. [AviUtl2 5대 스크립트 형식 및 헤더 지시어 레퍼런스](#1-aviutl2-5대-스크립트-형식-및-헤더-지시어-레퍼런스)
2. [실기 검증으로 정리한 7대 핵심 함정 가이드](#2-실기-검증으로-정리한-7대-핵심-함정-가이드)
3. [즉시 실행 가능한 6종 Script2 실전 템플릿](#3-즉시-실행-가능한-6종-script2-실전-템플릿)
4. [오프라인 검증 · 통합 빌드 · VS Code LuaLS 개발 워크플로](#4-오프라인-검증--통합-빌드--vs-code-luals-개발-워크플로)

---

## 1. AviUtl2 5대 스크립트 형식 및 헤더 지시어 레퍼런스

### 1.1 5대 확장자와 역할

| 확장자 | 분류 | 기본 인코딩 | 기본 VM | 주요 입출력 방식 |
|---|---|---|---|---|
| **`.anm2`** | 애니메이션 효과 / 필터(`--filter`로 필터 오브젝트 지원) | **UTF-8(BOM 없음)** | `luaJIT.dll` (2.1) | `obj.ox/oy/oz/rx/ry/rz/sx/sy/sz/alpha` 수정 또는 `obj.pixelshader` / `obj.computeshader` / `obj.drawpoly` |
| **`.obj2`** | 커스텀 오브젝트(미디어 소스로 타임라인 배치) | **UTF-8(BOM 없음)** | `luaJIT.dll` (2.1) | `obj.load(...)` / `obj.setoption("drawtarget", ...)` / `obj.drawpoly(...)` |
| **`.tra2`** | 트랙바 이징(임의 트랙바 키프레임 보간 곡선) | **UTF-8(BOM 없음)** | `luaJIT.dll` (2.1) | `obj.getpoint(...)`를 읽고 현재 프레임 보간값을 **`return`** |
| **`.cam2`** | 카메라 제어 효과 | **UTF-8(BOM 없음)** | `luaJIT.dll` (2.1) | `obj.getoption("camera_param")` / `obj.setoption("camera_param", cam)` |
| **`.scn2`** | 장면 전환 | **UTF-8(BOM 없음)** | `luaJIT.dll` (2.1) | `obj.getvalue("scenechange")` (`0..1`)를 읽어 `object`(새 장면)와 `framebuffer`(이전 장면) 합성 |

- **단일 파일 스크립트**: 파일명이 `@`로 시작하지 않음(예: `MyEffect.anm2`) → 정식 내부 키 `MyEffect`.
- **다중 섹션 팩**: 파일명이 **`@`**로 시작(예: `@MyPack.anm2`), 줄 맨 앞 `@SubName`으로 섹션 구분 → 정식 내부 키 **`SubName@MyPack`**. 이 키는 `.aup2` 프로젝트 저장, `.aul2` 번역 섹션 `[SubName@MyPack]`, 크로스 스크립트 셰이더 호출 `entry@SubName@MyPack`에 공통 사용됩니다.

### 1.2 전체 헤더 지시어 요약표

모든 `--` 헤더 지시어는 각 스크립트(또는 `@SubName` 섹션)의 **최상단, 실행 가능한 Lua 코드 이전**에 작성해야 합니다.

| 지시어 문법 | Lua 바인딩 타입 및 동작 |
|---|---|
| `--track@var:라벨,min,max,def[,step[,zeroName[,opScale]]]` | 트랙바 수치(`step`: `1` / `0.1` / `0.01` / `0.001` 등, `zeroName`: 0일 때 표시 텍스트, `opScale <= 1.0`: 조작 범위 축소) |
| `--trackgroup@v1,v2[,v3]:저장키` | 이미 선언된 2~3개 `--track@`를 연동 벡터 그룹으로 묶음(저장키는 UI 숨김) |
| `--check@var:라벨,def` | **타입 함정**: `def`가 `0`/`1`이면 Lua에 **`number`**, `true`/`false`이면 **`boolean`** 전달! `(var == true or var == 1)` 형태로 안전하게 판별하거나 표기를 통일할 것 |
| `--checksection@var:라벨,defBool[,perSecBool]` | 중간점 구간 분할 체크박스(`--hide@` 조건에서 구간 모드 활성 시 값 `2`) |
| `--select@var:라벨[=defVal],항목A=0,항목B=1,...` | 드롭다운 목록(Lua에 정수 `valN` 전달) |
| `--color@var:라벨,def[,options]` | 색상 선택기(`0xRRGGBB`, `0xAARRGGBB`+`alpha`, `nil`+`undefined`) |
| `--colorlist@var:L1[\|L2],d1[\|d2],maxNum[,options]` | 동적 다색 리스트(`var[i].col`, `var[i].pos`; `undefined`/`position`/`fixed`/`alpha`) |
| `--file@var:라벨` / `--folder@var:라벨` | 파일/폴더 선택기(패널 직접 드롭 지원, UTF-8 경로 반환) |
| `--font@var:라벨,기본폰트` / `--figure@var:라벨,기본도형` | 폰트명 / 도형명 선택(내장 도형 및 SVG 지원) |
| `--text@var:라벨,기본값` / `--string@var:라벨,기본값` | 여러 줄 / 한 줄 텍스트(`"..."` 안에서 `\n`/`\t`/`\"`/`\\` 이스케이프 가능) |
| `--value@var:라벨,기본값` | 범용 값 입력(숫자·문자열·테이블 `{}` 자동 추론, `obj.setanchor` 저장에 자주 사용) |
| `--data@name:byteSize` | 영속 바이너리 블록(최대 16 KB, `local ptr, size = obj.data("name")`으로 `.mod2` 연동) |
| `--group[@var]:그룹명[,defaultOpenBool]` / `--group` | 접기 그룹 시작/종료(이름 지정 그룹은 `--hide@`로 제어 가능) |
| `--separator[@var]:제목` | 구분선 |
| `--hide@targetVar[:condVar(==\|~=\|>\|<)int]` | 조건부 숨김(`:cond` 생략 시 상시 숨김. 내장 변수 **`filter`** (`0`/`1`), **`input`** (`0..3`), **`output`** (`0..3`) 지원) |
| `--label:상위분류[\하위분류]` | 메뉴 경로 지정(백슬래시 `\` 계층 구분) |
| `--filter` | `.anm2`가 **필터 오브젝트**로 동작함을 선언(`obj.getinfo("filter") == true`) |
| `--information:설명` / `--require:2003500` / `--hidemenu` / `--script:luaJIT` | 스크립트 정보 · 최소 호스트 버전 · 메뉴 숨김 · VM 지정 |
| `--[[pixelshader@entry: ... ]]` / `--[[computeshader@entry: ... ]]` | 인라인 HLSL 5.0 셰이더(본문에 `]]` 포함 시 `--[=[pixelshader@entry: ... ]=]` 사용) |
| `.tra2` 전용: `--twopoint` / `--speed:a,d` / `--timecontrol` / `--param:[라벨[/check\|/select/A=0/B=1],]def` | 중간점 무시 · 가감속 초기값 · 시간 제어 · 트랙바 파라미터(`obj.getpoint("param")` 순차 반환) |

> **`--filter` 필터 오브젝트 5대 철칙**: `obj.getinfo("filter") == true`일 때 (1) `object` 버퍼가 현재 프레임 버퍼이며 `framebuffer`는 미정의, (2) **최종 캔버스 크기 변경 금지**(임시 변경은 종료 전 복원), (3) `obj.ox/oy/oz/rx/ry/rz/zoom/alpha` 잔류 수정 금지, (4) `obj.draw()` 이후에도 후속 필터 계속 실행, (5) 무인자 `obj.effect()`는 무동작.

### 1.3 Aul2Box가 적극 활용하는 AviUtl2 최신 Script2 런타임 API

Aul2Box는 전체 39개 Script2 파일 전반에서 AviUtl2의 최신 런타임 기능을 적극 활용합니다.

| 기능 / API | Aul2Box 활용처 | 권장 작성 패턴 |
|---|---|---|
| **`obj.computeshader`** (`cs_5_0`) | GPU 히스토그램 · 파형 · 벡터스코프 · 적응형 디더 집계(`@Aul2Box_Color.anm2`, `@Aul2Box_GFX.obj2`에 **5**개 내장) | `RWTexture2D` / `RWStructuredBuffer` UAV를 바인딩하고 `(ceil(w/16), ceil(h/16), 1)` 스레드그룹으로 디스패치해 CPU 리드백 제거 |
| **`--filter`** | 필터 오브젝트 지원(9개 파일 / **55**곳) | `if not obj.getinfo("filter") then ... end`로 캔버스 크기/변환을 보호하고 `--hide@var:filter==1`로 해당 없는 항목 숨김 |
| **`obj.getinfo("bpm_list")`** | 타임라인 네이티브 BPM 그리드 직접 조회(`@Aul2Box_Spectrum`, `@Aul2Box_Audio`, `@Aul2Box_Motion`, `@Aul2Box_Text`) | 변박 마커 목록 `{ {time=..., bpm=..., beat=...}, ... }`을 읽어 외부 오디오 분석 없이 정밀 비트 동기화 |
| **`obj.getinfo("saving")`** | 최종 인코딩 출력(`true`)과 편집 미리보기(`false`) 구분(10개 파일) | 출력 시 디버그 HUD 자동 비활성화 또는 레이마칭/오버샘플링 품질 자동 상향 |
| **`obj.scene_id`** | 다중 씬(Root / Scene 1..N) 전역 캐시·시뮬레이션 풀 충돌 방지(10개 파일) | 상태 키에 반드시 `obj.scene_id` 포함(예: `(obj.scene_id or 0) * 65536 + (obj.id or obj.layer or 0)`) |
| **`--group@` & `--hide@`** | 접기 그룹 및 모드 연동 동적 UI(29개 파일에 **343**개 `--group@`, **670**개 `--hide@`) | `--group@g_adv:고급설정,false`로 그룹을 명명하고 `--hide@g_adv:mode~=2` 한 줄로 그룹 전체 표시/숨김 제어 |

```lua
-- AviUtl2 최신 Script2 런타임 가드 스니펫(다중 씬 격리 + 출력 품질 전환 + BPM 그리드)
local is_filter = obj.getinfo("filter")
local is_saving = obj.getinfo("saving")
local scene_id  = obj.scene_id or 0
local state_key = (scene_id * 65536) + (obj.id or obj.layer or 0)
local steps     = is_saving and 64 or 24
local bpm_list  = obj.getinfo("bpm_list") -- 타임라인 BPM 마커 배열(미설정 시 nil 또는 빈 테이블)
```

---

## 2. 실기 검증으로 정리한 7대 핵심 함정 가이드

### 함정 1: 전역 고유 키 충돌(확장자가 달라도 동일 `@File` 내 동명 `@Section` 금지)
AviUtl2는 `.aup2` 직렬화, `.aul2` 번역 조회, 크로스 스크립트 셰이더 인덱스에서 `<SubName>@<선두@제거FileStem>`을 전역 키로 사용하며 **확장자를 포함하지 않습니다**.
- **잘못된 예**: `@MyPack.anm2`와 `@MyPack.scn2` 양쪽에 `@砕け散る` 선언 → 정규 키가 모두 `砕け散る@MyPack`으로 충돌.
- **올바른 예**: `@ExEdit_Plus.anm2`는 `@砕け散る`, `@ExEdit_Plus.scn2`는 `@砕け散る(シーン)`처럼 반드시 구분.

### 함정 2: UTF-8(BOM 없음) · 1단계 깊이 · `=` 금지 · 짧은 라벨 · 캐시 지우기 경계
1. **엄격 UTF-8(BOM 없음)**: 파일 앞에 BOM(`EF BB BF`)이 들어가면 첫 줄 `--track@`나 `.aul2`의 `[Language]`가 무시됩니다.
2. **하위 폴더는 최대 1단계**: `Script\[MyPack]\Foo.anm2`만 인식되며 2단계 중첩 폴더는 무시됩니다.
3. **라벨/선택지 내 `=` 문자 금지**: `.aul2`가 `Key=Value` INI 형식이므로 라벨과 `--select@` 항목명에 불필요한 `=`를 넣지 마세요.
4. **짧고 명확한 UI 라벨(2~7자)**: AviUtl2 인스펙터 라벨 폭이 좁으므로 파라미터 이름을 2~7자 이내로 간결하게 설계하면 잘림 없이 깔끔하게 보입니다.
5. **「캐시 지우기」는 헤더 지시어를 재로딩하지 않음**: Lua 코드와 HLSL만 재컴파일되므로 `--track@`/`--select@`/`--hide@` 변경 후에는 반드시 AviUtl2를 재시작해야 합니다.
6. **`obj.getpixeldata` / `obj.putpixeldata` 시그니처 변경**: 기본 포맷이 **`"rgba"`**(v1의 BGRA가 아님)이며 인자 생략 불가. 반드시 `obj.getpixeldata("object", "rgba")` / `obj.putpixeldata("object", data, w, h, "rgba")`를 명시하세요.

### 함정 3: AviUtl2 경량 `luaJIT.dll` 샌드박스 허용/차단 목록
| 항목 | 상태 | 설명 |
|---|---|---|
| `os`, `debug`, **`ffi.C`** | **전역 제거 / 차단** | 임의 시스템 호출 방지를 위해 호스트에서 제거됨 |
| `require("ffi")`(배열 · 구조체 · 포인터) | **사용 가능** | `ffi.new("float[?]", n)`, `ffi.cast("uint8_t*", data)`로 제로 GC 구현 가능 |
| `bit`, `jit`, `jit.opt`, `jit.util`, `table.new`, `table.clear`, `string.buffer` | **사용 가능** | `aul2box.lua`가 `B._HAS_*`로 안전 탐지 및 폴백 처리 |
| 인라인 스크립트 제어 | **강력 샌드박스** | `table`, `string`, `math`만 허용(`require`/`ffi`/`io` 불가) |
| `require("mod")` 경로 | **UTF-8 → CP932** | 하위 폴더 스크립트에서 루트의 `aul2box.lua`를 읽을 때 `obj.getinfo("script_path")` 폴백 필수 |

### 함정 4: LuaJIT 제로 GC · Trace Abort(NYI) 방지 · 리드백 제거
1. **핫 루프 내 클로저(`BC_FNEW`) 및 임시 테이블 생성 금지**: 비교 함수는 모듈 최상위로 끌어올리고 `B.opt.SoAVec3`, `B.opt.Pool`, `B.opt.FrameArena`를 재사용하세요.
2. **루프 외부 로컬 캐싱**: `local sin, cos, floor = math.sin, math.cos, math.floor`를 미리 바인딩하세요.
3. **`pairs()`, `table.insert()`, 루프 내 `string.format()` 지양**: 숫자 `for i = 1, n`, `t[i] = v`, `B.opt.table_new`/`table_clear`, `B.opt.memo_hash(...)`를 사용하세요.
4. **불필요한 `getpixeldata` / `putpixeldata` 제거**: 1080p–4K 동기 PCIe 리드백 1회는 **4.5–9 ms**를 소모합니다. 픽셀 연산은 `--[[pixelshader@...]]` 또는 `@Aul2Box_Shader` / `.aux2` + `B.opt.PingPong` + `B.opt.shader_pack`으로 GPU 안에서 끝내세요.
5. **실측 진단**: `B.opt.trace_audit.start()`와 `readback_audit_start()`로 숨은 NYI 중단점과 리드백을 추적하세요.

### 함정 5: `NaN` / `±Inf` 방어 및 트랙바 수동 입력 DoS 상한
사용자가 트랙바 입력란에 `99999999`나 수식 오류 `0/0`을 직접 입력할 수 있습니다.
- 일반 `math.min`/`math.max`와 `<`/`>`는 `NaN`을 걸러내지 못하므로 반드시 **부정 비교**(또는 `B.clamp` / `B.safe_num`)를 사용하세요.
- 캔버스 크기(`<= 16384`, 이펙트 버퍼 `<= 4096`), 파티클 수, 반복 횟수, 분할 수, 블러 반경은 루프 진입 전에 명시적 하드 상한으로 클램프해야 합니다.

### 함정 6: 엄격 HLSL 5.0(`0x00048800` = `/WX /Ges /O3`) 및 FP16 프리멀티플라이드 알파 철칙
AviUtl2는 `D3DCompile(..., Flags1 = 0x00048800)`(**`/WX` 경고 즉시 오류 + `/Ges` 엄격 모드 + `/O3`**, `ps_5_0`/`cs_5_0`)으로 컴파일합니다. **경고 1건만 나도 셰이더 전체가 로드 실패합니다.**

| 치명적 함정 | 잘못된 작성 | 올바른 작성 |
|---|---|---|
| `isnan`/`isinf`의 `X3577` 경고 | `isnan(v) \|\| isinf(v)` | IEEE-754 비트 마스크: `(asuint(v) & 0x7F800000u) == 0x7F800000u` |
| 부호 있는 정수 나눗셈 `X3556` / 음수 `pow` `X3571` | `int q = idx / 4;` / `pow(x, p)` | 정수 나눗셈·나머지는 **`uint`**, 밑은 `pow(max(x, 1e-6), p)` |
| `normalize(0)` / `atan2(0,0)` NaN | `normalize(v)` / `atan2(p.y, p.x)` | `(dot(v,v) > 1e-12) ? v * rsqrt(dot(v,v)) : float2(1,0)` / 길이 검사 후 `atan2` |
| 픽셀 셰이더 진입점 시그니처 위반 | 임의 `struct VS_OUT` | 호스트 `D3DReflect`는 `(float4 pos : SV_Position) : SV_Target` 또는 `(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target` 2종만 허용 |
| `cbuffer` 16바이트 경계 어긋남 | `float a; float3 col;` | 모두 `float` 스칼라로 선언하거나 4 float 단위로 `pad0` 패딩 |
| FP16 프리멀티플라이드 알파 누락 | `.rgb`에 바로 대비/감마 적용 | **언프리멀티플라이** `rgb = p.rgb / max(a, 1e-5)` → 색 연산 → **리프리멀티플라이** `float4(rgb * a, a)` |

### 함정 7: `.aul2` `yyy::xxx` 규칙 및 `B.bus` 적층 파이프라인 · `cache:aul2_luma` GPU 전달
1. **`한국어.*.aul2` 차분 언어 팩 규칙**:
   - 내부 구분 접두사(`--track@r_rad:blur::半径,0,100,10,1`)를 사용할 때, UI 라벨 번역 섹션 **`[<CanonicalName>]`**에는 마지막 `::` 뒤의 표시 이름만(`半径=블러 반경`), 툴팁 섹션 **`[Tips.<CanonicalName>]`**에는 접두사 포함 전체 이름(`blur::半径=가우시안 블러 반경(px)`)을 적어야 합니다.
   - `--label:` 메뉴 경로는 **`[Effect]`** 섹션에서 번역하며(`[Script]` 섹션은 없음), 주석은 `;`만 허용(`#` 금지), UTF-8 BOM 없음, 파일당 `[Language]` 섹션 1개.
2. **`B.bus` 적층 파이프라인 & 제로 카피 GPU 텍스처 전달**:
   - **적층 모디파이어(`@Aul2Box_Particle.anm2` 패턴)**: 송신부에서 `local st = B.bus.particle_pipe(obj.layer, obj.frame, true)`로 상태를 생성하고(대기 합성 활성 시 보류), 중간 모디파이어는 `reset=false`로 이어받아 수정한 뒤, 마지막 렌더러가 일괄 출력합니다(최대 256건 · 이전 프레임 자동 회수).
   - **제로 카피 `cache:aul2_luma_1..16` 전달**: 송신 레이어에서 `local cname = B.bus.luma_cache_name(slot)`으로 이름을 받아 `obj.copybuffer(cname, "object")` 후 `B.bus.set_luma(slot, { cache=cname, w=w, h=h, frame=obj.frame })`를 기록합니다. 수신 레이어는 `B.bus.get_luma(slot)`로 캐시명을 얻어 `obj.pixelshader("...", "object", { "object", cname }, ...)`의 `t1`에 곧바로 바인딩합니다(CPU 리드백 0바이트).

---

## 3. 즉시 실행 가능한 6종 Script2 실전 템플릿

> 아래 6개 템플릿 모두 실제 `luaJIT.dll`(`$env:AVIUTL2_DIR` 기반) 및 `fxc.exe /WX /Ges /O3` 검증을 통과했습니다. 파일명 그대로 `%AppData%\Script\`에 저장하면 즉시 사용할 수 있습니다.

### 템플릿 1: 최소 적응형 UI 애니메이션 필터(`Demo_AdaptiveGrade.anm2`)

```lua
--information:Demo_AdaptiveGrade v1.0 — 적응형 UI · NaN 안전 · FP16 프리멀티플라이드 필터 템플릿
--label:Aul2Box_Demo\기본
--filter
--select@mode:처리모드=0,노출과대비=0,비네팅=1
--track@gain:노출배율,0,400,100,0.5
--track@contrast:대비,20,300,100,1
--track@vig_str:비네트강도,0,100,40,1
--track@vig_rad:비네트반경,10,150,75,1
--check@clamp_hdr:SDR제한,false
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

### 템플릿 2: `aul2box` + `@Aul2Box_Shader` + `B.bus` 제로 할당 멀티패스 GPU 필터(`Demo_MultiPassGlow.anm2`)

```lua
--information:Demo_MultiPassGlow v1.0 — PingPong 제로 할당 멀티패스 GPU & cache:aul2_luma 연동 템플릿
--label:Aul2Box_Demo\GPU파이프
--filter
--track@bloom_int:블룸강도,0,300,85,1
--track@bloom_th:블룸임계,0,400,80,1
--track@cas_str:CAS선명,0,100,35,1
--track@ev:노출EV,-4,4,0,0.05
--select@tm_mode:톤매핑=0,AgX표준=0,PBR중립=1,ACES=2,끄기=4
--track@save_slot:휘도저장슬롯,0,16,0,1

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

-- 선택: 처리된 VRAM 텍스처를 제로 카피로 cache:aul2_luma_<slot>에 공개
if s_id >= 1 and B.bus then
    local cname = B.bus.luma_cache_name(s_id)
    obj.copybuffer(cname, "object")
    B.bus.set_luma(s_id, { cache = cname, w = w, h = h, frame = obj.frame or 0, chan = 0 })
end
```

### 템플릿 3: 엄격 HLSL 5.0(`/WX /Ges /O3`) 인라인 셰이더(`Demo_StrictHLSL_ChromaVignette.anm2`)

```lua
--information:Demo_StrictHLSL_ChromaVignette v1.0 — 엄격 HLSL 5.0 & FP16 프리멀티플라이드 템플릿
--label:Aul2Box_Demo\HLSL
--filter
--track@ca_px:방사색수차,0,40,6,0.1
--track@swirl_deg:외곽회전,-45,45,0,0.5
--track@rings:계조단계,0,32,0,1
--color@tint:외곽색조,0x38bdf8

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

### 템플릿 4: `B.pga` + `B.bishop_frame` 3D 무비틀림 리본 오브젝트(`Demo_PGABishopRibbon.obj2`)

```lua
--information:Demo_PGABishopRibbon v1.0 — B.pga + B.bishop_frame 3D 무비틀림 리본 템플릿
--label:Aul2Box_Demo\3D기하
--track@radius:고리반경,40,600,220,1
--track@ribbon_w:리본너비,4,120,28,0.5
--track@segs:분할수,16,256,96,1
--track@twist_turns:나선비틀림,-4,4,1,0.1
--track@rot_speed:회전속도,-360,360,45,1
--color@col_a:시작색,0x38bdf8
--color@col_b:끝색,0xf472b6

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

local frames  = B.bishop_frame(pts, true, { 0.0, 1.0, 0.0 })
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

### 템플릿 5: `B.spring` AE 물리 스프링 트랙바 이징(`Demo_AESpring.tra2`)

```lua
--information:Demo_AESpring v1.0 — B.spring 2x2 행렬 지수 스프링 & AE 속도 베지에 이징 템플릿
--label:Aul2Box_Demo\트랙바이징
--speed:0,0
--param:곡선모드/select/2차스프링물리=0/AE속도베지에=1,0
--param:주파수Hz·Out영향%,2.5
--param:감쇠비·In영향%,0.45
--param:응답r·종단스무딩,0.0
--param:전체구간통합/check,0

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

### 템플릿 6: `B.mpm` 2D MLS-MPM 4재질 연속체 오브젝트(`Demo_MLS_MPM.obj2`)

```lua
--information:Demo_MLS_MPM v1.0 — B.mpm 2D MLS-MPM 4재질 연속체 물리 오브젝트 템플릿
--label:Aul2Box_Demo\물리
--track@canvas_w:캔버스폭,128,1920,640,16
--track@canvas_h:캔버스높이,128,1080,360,16
--select@mat_id:연속체재질=1,액체=0,젤리=1,눈=2,모래=3
--track@grid_res:격자해상도,32,192,96,8
--track@max_p:최대입자수,500,32000,4000,500
--track@grav_y:중력Y,-30,30,9.8,0.2
--track@young:영률,100,200000,14000,200
--track@draw_rad:렌더반경,1,10,3.0,0.2
--color@col_left:좌측색,0x38bdf8
--color@col_right:우측색,0xf472b6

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
    obj.setfont("Malgun Gothic", 28, 0, 0xffffff)
    obj.load("text", "Script\\aul2box_core.mod2 모듈이 필요합니다")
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

## 4. 오프라인 검증 · 통합 빌드 · VS Code LuaLS 개발 워크플로

Script2 또는 네이티브 플러그인을 작성·수정한 뒤 AviUtl2를 실행하기 전에, 저장소 루트의 Windows PowerShell에서 아래 이식 가능한 검증 파이프라인을 실행하세요(로컬 하드코딩 경로 0건).

```powershell
# Step 1: 원스톱 검증(Script2 지시어 · UTF-8/LF · 전체 288개 Script2 HLSL fxc.exe /WX /Ges /O3 · luaJIT.dll · .aul2)
python Tools/verify_all.py
python Tools/au2_sync_check.py

# Step 2: Tools/perfopt_cli.py로 LuaJIT GC / NYI / NaN / BOM / 리드백 및 PE 보안 강화 일괄 감사
python Tools/perfopt_cli.py audit-scripts "Script" --jobs 8
python Tools/perfopt_cli.py audit-binaries "Plugin"
python Tools/perfopt_cli.py fix --dry-run "MyPack"
python Tools/perfopt_cli.py fix --apply "MyPack"
python Tools/perfopt_cli.py report "MyPack" -o mypack_audit.md

# Step 3: $env:AVIUTL2_DIR 기반 실제 luaJIT.dll 바이트코드 구문 검증
$env:AVIUTL2_DIR = "C:\Program Files\AviUtl2"  # 본인 PC의 AviUtl2 폴더(luaJIT.dll 위치)로 지정
python -c "import ctypes, os, sys; dll=os.path.join(os.environ['AVIUTL2_DIR'],'luaJIT.dll'); lj=ctypes.CDLL(dll); lj.luaL_newstate.restype=ctypes.c_void_p; lj.luaL_loadbuffer.argtypes=[ctypes.c_void_p,ctypes.c_char_p,ctypes.c_size_t,ctypes.c_char_p]; lj.luaL_loadbuffer.restype=ctypes.c_int; L=lj.luaL_newstate(); raw=open(sys.argv[1],'rb').read(); rc=lj.luaL_loadbuffer(L,raw,len(raw),b'@check'); print('PASS' if rc==0 else f'FAIL rc={rc}'); sys.exit(rc)" "MyPack/Demo_PGABishopRibbon.obj2"

# Step 4: 원커맨드 통합 CMake + Ninja 네이티브 빌드(VS 2022/2026 · fxc.exe · Ninja 자동 탐색)
.\Tools\build_all.ps1
.\Tools\build_all.ps1 -RunTests
.\Tools\build_all.ps1 -Target CompKit
```

### VS Code LuaLS 자동 완성 설정(`Tools/LuaLS/`)

`Tools/LuaLS/`에는 AviUtl2 `obj.*`, `aul2box.lua` 전체 **25**개 섹션(`B.*`), `aul2box_core.mod2` 전체 **211**개 함수, 그리고 9종 `.aux2` 스크립트 모듈의 LuaLS 타입 주석이 포함되어 있습니다. 작업 폴더 루트에 `.luarc.json`을 추가하면 VS Code에서 자동 완성과 타입 검사를 바로 사용할 수 있습니다:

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

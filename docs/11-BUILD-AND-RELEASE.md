# 11. 빌드와 배포

> **참조 문서.** 빌드가 깨졌을 때와 출시를 준비할 때 봅니다.

---

## 1. 의존성

| 의존성 | 방식 | 위치 |
|---|---|---|
| Axiontela 0.3.0 · Sonoryta 0.1.0 | FetchContent (커밋 고정, 소스 빌드) | `cmake/RtsSdks.cmake` |
| Graphoryta 0.3.1 · Interforyta 1.3.0 · Imagoryta 0.1.0 | FetchContent (커밋 고정, 소스 빌드) | `cmake/RtsSdks.cmake` |
| tmxlite | vendoring | `external/tmxlite/` |
| nlohmann/json | vendoring (단일 헤더) | `external/json/` |
| miniz `[목표]` | vendoring | `external/miniz/` |
| Lua 5.4 `[목표]` | vendoring | `external/lua/` |
| Steamworks SDK `[목표]` | 로컬 경로 (재배포 금지) | 빌드 시 지정 |

**vendoring한 코드는 수정하지 않습니다.** 수정이 필요하면 래퍼를 만들고 `DEVELOPMENT_LOG.md`에 이유를 남깁니다.

### blackvrice SDK

버전은 `cmake/RtsSdks.cmake` 의 커밋 해시로 고정합니다. 교체 범위와 이유는 [ADR-0011](adr/0011-blackvrice-sdks.md) · [ADR-0012](adr/0012-interforyta-renderer.md).
Graphoryta 는 GCC 에서 한 줄이 컴파일되지 않아 받은 뒤 `cmake/patches/graphoryta-gcc.cmake` 로 고칩니다.
로컬 체크아웃을 쓰면 이 패치가 적용되지 않으므로 그 저장소가 이미 고쳐져 있어야 합니다.
첫 구성에는 네트워크가 필요하고, 로컬 체크아웃을 쓰려면 다음을 줍니다.

```text
-D FETCHCONTENT_SOURCE_DIR_AXIONTELA=E:/source/Axiontela
-D FETCHCONTENT_SOURCE_DIR_SONORYTA=E:/source/Sonoryta
-D FETCHCONTENT_SOURCE_DIR_INTERFORYTA=E:/source/GraphicsUI
```

---

## 2. 빌드

### 중요: CMake 실행 파일

**반드시 CLion 번들 CMake를 씁니다.** 시스템 CMake와 툴체인이 달라 링크 에러가 납니다.
컴파일러(MinGW GCC)와 Ninja도 같은 번들에 들어 있습니다.

CLion은 **JetBrains Toolbox 설치**라 `Program Files`가 아니라 사용자 폴더에 있습니다.

```text
%LOCALAPPDATA%\Programs\CLion\bin\cmake\win\x64\bin\cmake.exe     CMake 4.3
%LOCALAPPDATA%\Programs\CLion\bin\ninja\win\x64\ninja.exe          Ninja
%LOCALAPPDATA%\Programs\CLion\bin\mingw\bin\g++.exe                 MinGW GCC
```

경로가 의심스러우면 **추측하지 말고** `cmake-build-debug/CMakeCache.txt`를 보십시오.
마지막으로 성공한 구성의 실제 경로가 `CMAKE_COMMAND` / `CMAKE_CXX_COMPILER` /
`CMAKE_MAKE_PROGRAM`에 기록되어 있습니다.

### 명령

```powershell
$clion = "$env:LOCALAPPDATA\Programs\CLion"
$cmake = "$clion\bin\cmake\win\x64\bin\cmake.exe"
$ctest = "$clion\bin\cmake\win\x64\bin\ctest.exe"

# 구성
& $cmake -S . -B cmake-build-debug -G Ninja

# 빌드
& $cmake --build cmake-build-debug --target RTS -- -j 4
& $cmake --build cmake-build-debug --target RTS rts_headless_smoke rts_sim_scenarios rts_data_units rts_data_buildings rts_races rts_abilities rts_air rts_chase rts_seats rts_mana rts_humans rts_monsters rts_fairies rts_ai rts_buildings rts_drawing rts_command_card rts_match_record rts_game_speed rts_lobby rts_four_players rts_sim_check -- -j 4

# 테스트
& $ctest --test-dir cmake-build-debug --output-on-failure

# 실행
.\cmake-build-debug\RTS.exe
```

> 2026-09-21 기록: 문서에 `C:\Program Files\JetBrains\CLion 2026.1.2\...`가 박혀 있었으나
> 그 경로는 이 기기에 존재하지 않습니다(`Program Files\JetBrains`에는 Rider만 있음).
> 하드코딩된 버전 번호가 아니라 `%LOCALAPPDATA%\Programs\CLion`을 쓰십시오.

### 빌드 타깃

| 타깃 | 산출물 | 용도 |
|---|---|---|
| `RTS` | `RTS.exe` | 게임 |
| `rts_sim` | 정적 라이브러리 | 플랫폼과 무관한 시뮬레이션 코드. 아래 테스트가 함께 쓴다 |
| `rts_headless_smoke` | 테스트 실행 파일 | CTest. 그래픽 없이 런타임 계약 검사 |
| `rts_sim_scenarios` | 테스트 실행 파일 | CTest. 게임플레이 시나리오 |
| `rts_data_units` | 테스트 실행 파일 | CTest. 데이터에만 있는 유닛 |
| `rts_data_buildings` | 테스트 실행 파일 | CTest. 데이터에만 있는 건물 |
| `rts_races` | 테스트 실행 파일 | CTest. 종족마다의 건물과 유닛, 로비의 종족 고르기 |
| `rts_abilities` · `rts_air` · `rts_chase` | 테스트 실행 파일 | CTest. 치유와 오라, 비행 유닛, 쫓기 |
| `rts_mana` · `rts_humans` · `rts_monsters` · `rts_fairies` | 테스트 실행 파일 | CTest. 마정석, 진영마다의 능력 |
| `rts_seats` · `rts_ai` | 테스트 실행 파일 | CTest. 시작 자리, AI 의 병력과 생산 |
| `rts_buildings` | 테스트 실행 파일 | CTest. 건물 수리와 이어 짓기, 건물이 보여 주는 색 |
| `rts_drawing` | 테스트 실행 파일 | CTest. 그리는 순서, 화살과 불꽃의 높이, 공사장과 폐허, 쓰러지는 유닛 |
| `rts_command_card` | 테스트 실행 파일 | CTest. 명령 버튼의 설명 창에 나오는 말, 여럿을 골랐을 때 명령을 받는 것 |
| `rts_match_record` | 테스트 실행 파일 | CTest. 결과 화면의 숫자, 표, 병력 그래프 |
| `rts_game_speed` | 테스트 실행 파일 | CTest. 게임 속도 |
| `rts_lobby` | 테스트 실행 파일 | CTest. 로비의 첫 화면과 맵 고르기 |
| `rts_four_players` | 테스트 실행 파일 | CTest. 네 명 맵과 경기 방식 |
| `rts_sim_check` | 테스트 실행 파일 | CTest. 결정론 회귀 · 골든 해시 |
| `[목표]` `rts_unit_tests` | 테스트 실행 파일 | L1 단위 테스트 ([10](10-TESTING.md)) |

`-DRTS_HEADLESS_ONLY=ON` 으로 구성하면 `RTS` 와 창 · 렌더 · 오디오 SDK 를 빼고 테스트만 빌드합니다.
규칙만 고칠 때 훨씬 빠릅니다. `external/tmxlite` 서브모듈은 받아 두어야 합니다.

개발용 환경 변수: `RTS_PASSIVE_AI=1`(적이 공격하지 않음), `RTS_MAP=<경로>`(시작 맵. 로비가 맵을 묻지 않음).

---

## 3. 런타임 파일 배치

실행 파일이 찾아야 하는 것들입니다.

```text
RTS.exe
data/                       DataRegistry가 읽는 JSON + 맵
Tiny Swords (Free Pack)/    아트 에셋
art/                        직접 만든 그림. Tiny Swords 폴더에서 ../../art로 찾으므로 두 폴더의 위치를 함께 지킨다
assets/audio/               사운드 (SonorytaAudioManager의 AudioRoot, WAV)
*.dll                       tmxlite, MinGW 런타임
```

경로는 빌드 시 `include/core/data/DataPaths.hpp.in`과
`include/platform/AssetPaths.hpp.in`을 통해 주입됩니다.

### 사용자 데이터

```text
%LOCALAPPDATA%\RTS\replays\     리플레이
%LOCALAPPDATA%\RTS\saves\       세이브        [목표]
%LOCALAPPDATA%\RTS\maps\        사용자 제작 맵 [목표]
%LOCALAPPDATA%\RTS\settings.json 설정 (소리 크기). 없거나 읽지 못하면 기본값
```

`SessionContext::userDir()`가 `LOCALAPPDATA` → `APPDATA` → `.` 순으로 폴백합니다.

---

## 4. 빌드 구성

| 구성 | 용도 | 특징 |
|---|---|---|
| Debug | 개발 | 어서션, 디버그 오버레이, 상세 로그 |
| Release | 배포 | 최적화 |

### 결정론 주의 `[03](03-DETERMINISM.md)`

```text
Debug와 Release의 worldHash가 다르면 float 연산이 최적화에 영향받고 있다는 신호다.
- /fp:fast (MSVC) 또는 -ffast-math (GCC/Clang)를 쓰지 않는다.
- Fixed 마이그레이션이 끝나기 전까지 골든 해시는 Debug 기준으로 기록한다.
- 두 구성의 해시를 비교하는 CI 케이스를 추가하면 float 유입을 조기에 잡을 수 있다.
```

마지막 줄이 유용합니다 — **Debug/Release 해시 비교는 사실상 "부동소수 감지기"** 입니다.

---

## 5. 버전 규칙

```text
MAJOR.MINOR.PATCH

MAJOR  맵 포맷 호환성이 깨짐. 기존 .rtsmap이 로드되지 않음.
MINOR  기능 추가. 기존 맵은 그대로 로드됨.
PATCH  버그 수정. 게임플레이 변경 없음.
```

### 맵 포맷과의 관계

```text
map.json 의 engineMin  이 맵이 요구하는 최소 엔진 버전
map.json 의 formatVersion  맵 포맷 버전 (엔진 버전과 별개)

엔진은 자기가 아는 formatVersion 이하만 로드한다.
더 높으면 "더 최신 버전의 게임이 필요합니다"로 거부한다.
```

### 게임플레이 변경과 리플레이

```text
게임 규칙이나 밸런스가 바뀌면 옛 리플레이가 divergence를 낸다.
-> 리플레이에 엔진 버전을 기록하고, 다를 때 경고한다.
-> MINOR 이상이 다르면 "이 리플레이는 이전 버전에서 기록되었습니다"를 표시한다.
```

---

## 6. 패키징 `[목표]`

```text
RTS/
├─ RTS.exe
├─ *.dll
├─ data/
│   ├─ rulesets/core/
│   ├─ ai/
│   └─ maps/            내장 .rtsmap
├─ assets/
│   ├─ audio/
│   └─ art/             Tiny Swords (라이선스 고지 포함)
└─ LICENSES.txt         서드파티 라이선스 전부
```

### 체크리스트

```text
[ ] Release 빌드
[ ] 모든 DLL 동봉 (의존성 검사 도구로 확인)
[ ] 깨끗한 VM에서 실행 — 개발 도구 없는 환경에서 뜨는가
[ ] data/ 와 assets/ 경로가 상대 경로로 해석되는가
[ ] LICENSES.txt: blackvrice SDK, tmxlite(zlib), nlohmann/json(MIT),
                  miniz(MIT), Lua(MIT), Tiny Swords(에셋 라이선스)
[ ] Steamworks SDK를 재배포 패키지에 넣지 않았는가 (라이선스 위반)
```

---

## 7. Steam `[목표]`

### 연동 항목

```text
초기화       SteamAPI_Init. 실패해도 오프라인으로 게임은 실행되어야 한다.
빌드 업로드  steamcmd + app build script
클라우드     세이브/설정 동기화 (선택)
업적         선택. 1차 범위 밖으로 두어도 무방.
```

### 워크샵 (UGC)

```text
업로드:
  - .rtsmap 단일 파일 + preview.png + 제목/설명/태그
  - 에디터에서 직접 업로드 (별도 도구 없이)
  - 업로드 성공 시 map.json 의 identity.workshopId 를 채워 저장

구독:
  - 구독 맵 폴더를 맵 목록에 병합
  - contentHash로 중복 제거
  - 로드 전 검증 (04-MAP-FORMAT 6장) — 실패 시 목록에서 사유 표시

업데이트:
  - identity.uuid 가 같으면 기존 워크샵 항목을 갱신
  - revision 증가
```

### 안전

```text
워크샵 맵은 신뢰할 수 없는 입력이다.
- Lua 샌드박스 (05-SCRIPTING 3.1)
- 인스트럭션·메모리 예산 (05-SCRIPTING 3.5)
- zip bomb / 경로 탈출 방어 (04-MAP-FORMAT 6장)
- 악성 맵이 크래시를 내면 게임이 아니라 그 맵만 거부한다
```

---

## 8. 출시 전 체크리스트 `[목표]`

```text
기능
[ ] 신규 플레이어가 튜토리얼 없이 한 판을 끝낼 수 있는가
[ ] 설정 화면 (해상도, 볼륨, 키 바인딩)
[x] 맵 선택 화면
[ ] 에디터에서 만든 맵이 워크샵에 올라가고 다시 받아 플레이되는가

품질
[ ] L1~L4 자동 테스트 전부 통과
[ ] L5 수동 QA 전체 패스 (10-TESTING 7장)
[ ] 깨끗한 VM에서 실행
[ ] 크래시 리포팅 동작 확인

콘텐츠
[ ] 내장 맵 최소 3개 (2인, 4인, 시나리오 1개)
[ ] 밸런스 QA — 한 판 8~15분 (01-GAME-DESIGN 1장)
[ ] 사운드가 전부 실제 에셋인가 (합성 톤 잔재 없는가)

스토어
[ ] 트레일러, 스크린샷, 설명
[ ] 시스템 요구사항
[ ] LICENSES.txt
```

---

## 9. 알려진 빌드 이슈

이 머신에서 **코드와 무관한 빌드 실패**가 반복됩니다. 같은 파일이 다시 돌리면
통과하고, 죽는 위치가 매번 다릅니다. 두 종류로 나뉘며 원인이 서로 다릅니다.

### 9.1 임시 어셈블리 파일 (`%TEMP%\cc*.s`) — **해결됨**

```text
증상:  fatal error: error writing to C:\Users\...\Temp\cc7Nq0ge.s:
           No such file or directory
       Internal error (Segmentation fault) — as.exe 가 %TEMP%\cc*.s 를 읽는 중

원인:  MinGW/GCC 는 cc1plus 의 어셈블리 출력을 %TEMP% 에 파일로 쓴 뒤 as 가 그
       파일을 읽는다. 그 임시 파일이 쓰기/읽기 도중 사라지거나 깨진다.
       "No such file or directory" 는 디스크 부족(ENOSPC)이 아니라 파일이
       없어진 것이다 — 컴파일러가 아니라 %TEMP% 를 건드리는 무언가가 원인이다
       (정리 도구, 보안 소프트웨어, 동시 접근).

대응:  CMakeLists.txt 에서 GCC 에 -pipe 를 준다 (2026-09-21 적용).
       cc1plus 와 as 를 파이프로 이어 중간 파일을 아예 만들지 않는다.
       원인이 무엇이든 이 실패 경로가 사라지고, 디스크 I/O 도 줄어든다.
```

### 9.2 인-프로세스 ICE — **원인 미확인**

```text
증상:  internal compiler error: Segmentation fault   (during RTL pass: final)
       internal compiler error: in execute_todo, at passes.cc:2168
                                                   (during GIMPLE pass: isel)
       엉뚱한 파일의 마지막 줄에서 죽는다. SelectBox.cpp(1.6 KB)처럼 작은 파일도 죽는다.
       재현 위치가 매번 다르고, -j 1 에서는 같은 파일이 통과한다.

배제됨: 메모리 — RAM 63.8 GB / 논리 프로세서 28개. 동시 4개로도 발생한다.
       디스크 — C: 580 GB, D: 197 GB 여유.
       Defender 실시간 검사 — 제외 경로에 D:\Game\RTS, %LOCALAPPDATA%\Temp,
                              CLion 이 이미 들어 있다.

남은 가설: 하드웨어 불안정. 논리 프로세서 28개는 Intel i7-14700(20C/28T)과 맞고,
       13/14세대 Intel 의 알려진 불안정 문제와 증상(부하 시 비결정적 연산 오류,
       컴파일러 ICE)이 일치한다. CPU/BIOS 정보 미확인.

판정 방법:
       -j 1 에서 같은 파일이 같은 위치에서 죽으면 진짜 컴파일러 버그다.
       위치가 매번 바뀌고 재시도로 통과하면 환경/하드웨어다.
```

**왜 이 프로젝트에서 특히 중요한가:** 이 프로젝트의 핵심은 결정론입니다.
하드웨어가 계산을 가끔 틀리게 한다면, `rts_sim_check --repeat` 가 언젠가 실패했을 때
**코드 문제인지 하드웨어 문제인지 구분할 방법이 없습니다.** 컴파일 실패는 눈에
보이지만, 조용한 오계산은 보이지 않습니다.

확인 명령:

```powershell
Get-CimInstance Win32_Processor | Select-Object Name, MaxClockSpeed, NumberOfCores
Get-CimInstance Win32_BIOS      | Select-Object SMBIOSBIOSVersion, ReleaseDate
```

CPU 가 13/14세대 Intel 이면 BIOS 를 최신 마이크로코드(0x12B 이상) 버전으로
올리는 것이 알려진 대응입니다.

### 9.3 병렬도

`CMakeLists.txt` 가 Ninja 에서 컴파일 잡 풀을 4로 제한합니다. CLion 의 `-j` 값과
무관하게 동시 컴파일은 4개입니다. 9.1 이 해결된 뒤 안정적이면 8로 올려 보고,
9.2 가 재발하면 다시 내립니다. **한 번에 한 변수만 바꿉니다.**

### 9.4 그 외

```text
- tmxlite 런타임 DLL을 수동 복사해야 하는 경우가 있다 (CMake 후처리로 해결됨)
- CLion 번들이 아닌 CMake를 쓰면 링크 에러.
  CLion 경로는 버전을 하드코딩하지 말고 cmake-build-debug/CMakeCache.txt 에서 읽을 것.
- cmake-build-debug/ 는 소스가 아니다. 커밋하지 않는다.
- 저장소 루트에 빌드 로그 파일들이 있다 (build_log.txt, cmake_log.txt,
  compile_out.txt, Building.o, scratch_test.cpp) — .gitignore 에 넣고 git rm 할 것
- CLion 이 편집기 버퍼를 디스크에 덮어쓰는 일이 있다. 외부에서 파일을 고친 뒤에는
  빌드 전에 File -> Reload All from Disk (Ctrl+Alt+Y).
```

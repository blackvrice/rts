# RTS

**맵 파일이 게임을 정의하고, 프로그램은 그 맵을 해석해 돌리는 엔진이 되는 실시간 전략 게임.**

C++23 · Interforyta · Graphoryta (Direct3D 12) · CMake

[![Gameplay Video](https://img.youtube.com/vi/g9drIxSF76o/maxresdefault.jpg)](https://youtu.be/g9drIxSF76o)

[게임플레이 영상 (YouTube)](https://youtu.be/g9drIxSF76o)

---

## 무엇을 만들고 있나

Steam 출시를 목표로 하는 RTS입니다. 단순히 게임 하나가 아니라,
**맵 에디터가 이 프로그램을 게임 엔진처럼 쓸 수 있는 구조**를 목표로 합니다.

```text
요구사항 1.  맵 파일이 게임의 기본 설정을 소유한다.
             지형 · 자원 · 유닛 배치와 속성 · 플레이어 슬롯 · 승패 조건 · 트리거

요구사항 2.  프로그램은 HUD / Command / 게임 로직만 소유한다.
             어떤 맵이 들어와도 동일하게 동작한다.
```

1차 출시 범위는 **싱글 스커미시 + 내장 맵 에디터 + Steam 워크샵**입니다.

---

## 현재 상태

한 판이 끝까지 플레이됩니다. 선택·이동·채집·건설·생산·전투·적 AI·승패, 전장의 안개,
미니맵, 명령 카드 HUD, JSON/TMX 맵 로딩, Save/Load, 리플레이 기록/재생,
WorldHash divergence 검출이 동작합니다.

다만 **맵이 게임을 정의하는 단계까지는 가지 못했습니다.**

| 요구사항 | 현재 | 격차 |
|---|---|---|
| 맵이 지형을 정의 | `blockedTiles` 목록만 | 타일 레이어 없음 |
| 맵이 유닛을 정의 | 기존 타입의 배치만 | 타입이 C++ enum이라 추가 불가 |
| 맵이 트리거를 정의 | — | 미구현 |
| 맵이 플레이어를 정의 | 2인 고정 | 슬롯 개념 없음 |
| 맵이 승패를 정의 | 하드코딩 | 미구현 |

격차를 메우는 순서는 [로드맵](docs/12-ROADMAP.md)에 있습니다.

---

## 핵심 설계

```text
입력은 자유 프레임, 시뮬레이션은 고정 틱, 렌더는 큐 소비.
세 영역이 커맨드 버스와 렌더 큐로만 연결된다.
```

| 설계 | 내용 |
|---|---|
| **고정 틱 시뮬레이션** | 30Hz. 렌더 프레임과 게임 규칙의 시간 기준을 분리 |
| **Command 추상화** | 플레이어 의도를 직렬화 가능한 `LogicCommand`로. 기록·재생·검증·네트워크가 한 지점에서 |
| **로직 / 렌더 분리** | 모델은 그리지 않는다. `RenderQueue`를 채울 뿐 |
| **결정론 + WorldHash** | 같은 입력 = 같은 결과. 30틱마다 해시 비교로 divergence 검출 |
| **EntityId (index+generation)** | 슬롯 재사용 시 stale handle 무효화 |
| **데이터 주도** | 스탯·맵·애니메이션을 재컴파일 없이 교체 |

```
   입력 ──▶ UICommand ──▶ GameUIManager ──▶ LogicCommand
                                                  │
   ═══════════════════════════════════════════════╪══ 스레드 경계
                                                  ▼
                        LogicThread (고정 30Hz)
                          Movement · Collision · Combat
                          Economy · Fog · AI
                          GameWorld · EntityId · worldHash
                                                  │
                                                  ▼
                        ViewModel ──▶ RenderQueue ──▶ 메인 스레드 렌더러
```

상세: [시스템 아키텍처](docs/02-ARCHITECTURE.md)

---

## 빌드

CMake는 **CLion 번들 경로**를 써야 합니다. 시스템 CMake와 툴체인이 달라 링크 에러가 납니다.

```powershell
$cmake = "C:\Program Files\JetBrains\CLion 2026.1.2\bin\cmake\win\x64\bin\cmake.exe"

& $cmake -S . -B cmake-build-debug -G Ninja
& $cmake --build cmake-build-debug --target RTS -- -j 4
.\cmake-build-debug\RTS.exe
```

테스트:

```powershell
& "C:\Program Files\JetBrains\CLion 2026.1.2\bin\cmake\win\x64\bin\ctest.exe" `
    --test-dir cmake-build-debug --output-on-failure
```

상세: [빌드와 배포](docs/11-BUILD-AND-RELEASE.md)

---

## 조작

| 입력 | 동작 |
|---|---|
| 좌클릭 / 드래그 / Shift | 선택 / 다중 선택 / 명령 큐잉 |
| 우클릭 | 상황 명령 (이동 · 공격 · 채집 · 수리). 건물을 골랐으면 집결지(본진에서 자원을 찍으면 새 일꾼이 바로 채집) |
| `A` | Attack-Move |
| `M` `S` `H` `P` `G` `B` `R` | Move / Stop / Hold / Patrol / Gather / Build / Repair |
| `Ctrl` + 1~9 / 1~9 | 컨트롤 그룹 지정 / 선택 |
| `F1` / `F2` | 노는 일꾼 차례로 선택 / 군대 전체 선택 |
| `F3` | Tick · WorldHash 오버레이 |
| `Esc` | 명령 취소, 메뉴 (계속 · 저장 · 불러오기 · 설정 · 항복) |
| `Pause` | 일시정지 |
| `+` / `-` | 게임 속도 (0.5 · 1 · 1.5 · 2배) |
| `Space` | 마지막으로 공격 경보가 울린 곳 보기 |
| `F5` / `F9` | 퀵세이브 / 퀵로드 |
| `F6` / `F7` | 리플레이 기록 / 재생 |

전체 목록과 게임 규칙: [게임 디자인](docs/01-GAME-DESIGN.md)

---

## 문서

`docs/`가 이 프로젝트의 단일 진실원입니다. 코드와 어긋나면 둘 중 하나가 버그입니다.

| 문서 | 내용 |
|---|---|
| [00. 개요](docs/00-OVERVIEW.md) | 목표, 범위, 기술 스택, 용어집 |
| [01. 게임 디자인](docs/01-GAME-DESIGN.md) | 규칙, 수치, 밸런스 |
| [02. 아키텍처](docs/02-ARCHITECTURE.md) | 스레드, 커맨드, 월드, 렌더, 알려진 문제 |
| [03. 결정론 규약](docs/03-DETERMINISM.md) | 시뮬레이션 코드의 최우선 계약 |
| [04. 맵 포맷](docs/04-MAP-FORMAT.md) | `.rtsmap` 패키지 스펙 |
| [05. 트리거 스크립팅](docs/05-SCRIPTING.md) | Lua API + 결정론 계약 |
| [06. 데이터 스키마](docs/06-DATA-SCHEMA.md) | 룰셋 JSON |
| [07. 맵 에디터](docs/07-EDITOR.md) | 에디터 설계 |
| [08. 소스 구조 지도](docs/08-SOURCE-MAP.md) | "이 코드 어디 있지?" |
| [09. 코딩 규칙](docs/09-CODING-STANDARDS.md) | 스타일, 결정론 규칙, 리뷰 체크리스트 |
| [10. 테스트 전략](docs/10-TESTING.md) | 자동 검증 + 수동 QA 체크리스트 |
| [11. 빌드와 배포](docs/11-BUILD-AND-RELEASE.md) | 의존성, 패키징, Steam |
| [12. 로드맵](docs/12-ROADMAP.md) | 다음에 뭘 할지 |
| [결정 기록 (ADR)](docs/adr/README.md) | "왜 이렇게 했지?" |

이력은 [`DEVELOPMENT_LOG.md`](DEVELOPMENT_LOG.md), AI 에이전트 규칙은 [`AGENTS.md`](AGENTS.md)입니다.

처음 읽는다면 **00 → 02 → 08** 순서를 권합니다.

---

## 알려진 한계

- **cross-platform bit-level determinism을 주장하지 않습니다.** 고정 틱·안정적 순서·
  WorldHash 검출은 구현했지만 float 기반 충돌·사거리·투사체가 남아 있습니다.
  같은 기기에서의 리플레이·세이브는 정상 동작합니다. ([ADR-0006](docs/adr/0006-determinism-scope.md))
- 멀티플레이어와 업그레이드 콘텐츠는 현재 범위 밖입니다.
- `GameLogicManager.cpp`가 105 KB입니다. 분해 예정입니다. ([12. 로드맵](docs/12-ROADMAP.md) Phase 3)

---

## AI 활용

생성형 AI를 코드 탐색, 구현 초안, 반복 코드와 테스트 작성 보조에 활용했습니다.
요구사항, 시스템 경계, 게임 규칙과 검증 기준은 개발자가 정의하고 생성 코드를 직접 검토·수정했습니다.
최종 판단은 빌드, headless test, 실제 플레이 결과를 기준으로 했습니다.

## 에셋

그림은 이 게임을 위해 만든 도트입니다. PixelLab으로 뽑고 `scripts/`의 도구로 다듬었습니다. 출처는 [assets/LICENSES.md](assets/LICENSES.md)에 있습니다.

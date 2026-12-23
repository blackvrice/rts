# 08. 소스 구조 지도

> **참조 문서.** "이 기능 코드가 어디 있나"에 답합니다.
> 구조를 바꾸면(모듈·폴더·진입점·소유권 추가/이동/삭제) **같은 커밋에서** 이 문서를 고칩니다.

기준: 2026-09-21 (Phase 1.5c 시점)

---

## 1. 최상위

```text
include/          헤더. src/와 폴더 구조가 대칭.
src/              구현.
data/             런타임 JSON. 재컴파일 없이 바꾸는 콘텐츠. -> 06-DATA-SCHEMA
docs/             이 문서들.
tests/            headless 테스트 실행 파일.
scripts/          오프라인 도구 (맵 생성 등).
external/         vendoring된 서드파티. 작업 대상이 아님.
cmake/            CMake 모듈. RtsSdks.cmake = blackvrice SDK 버전 고정.
Tiny Swords (Free Pack)/   아트 에셋.
cmake-build-*/    빌드 산출물. 소스가 아님.
```

### 저장소 루트 문서

```text
README.md            프로젝트 소개
AGENTS.md            AI 에이전트가 지켜야 할 규칙
DEVELOPMENT_LOG.md   개발 이력 (무엇을 왜 바꿨고 어떻게 검증했나)
CMakeLists.txt       빌드 정의
```

---

## 2. 진입점

| 파일 | 역할 |
|---|---|
| `src/main.cpp` | 애플리케이션 진입점 |
| `src/core/di/GameApp.cpp` | 부트스트랩, DI 등록, 스레드 기동 |
| `tests/rts_headless_smoke.cpp` | 그래픽 없는 런타임 계약 검사 |

빌드 명령은 [11. 빌드와 배포](11-BUILD-AND-RELEASE.md).

---

## 3. `core/` — 엔진과 도메인 (플랫폼 비의존)

| 폴더 | 내용 | 비고 |
|---|---|---|
| `app/` | `GameApp`, `SessionContext` | 씬 간 전역 핸드오프 |
| `command/` | `Command`, `LogicCommand`, `UICommand`, `AudioCommand`, 각 `*Bus` / `*Router`, `CommandRouterBase` | [02](02-ARCHITECTURE.md) 4장 |
| `data/` | `DataRegistry`, `UnitStaticData`, `BuildingStaticData`, `ResourceStaticData`, `CombatTypes`, `TechTree`, `SpriteData`, `DataPaths` | [06](06-DATA-SCHEMA.md) |
| `di/` | `DIContainer` | 스코프/싱글톤 등록·resolve |
| `ecs/` | `EntityId`(index+generation), `EntityManager` | 죽은 스텁은 Phase 1.1에서 제거됨 |
| `factory/` | `UnitFactory`, `BuildingFactory` | |
| `font/` | `FontManager`, `FontMetrics` | |
| `manager/` | `CameraManager`, `SceneManager`, `PathManager`(A*), `ILogicManager`, `IUIManager`, `IAudioManager` | |
| `map/` | `MapData`, `MapLoader`, `TileMapSoA`, `FogOfWar` | ⚠️ `TileMapSoA`는 선언만, 로더가 안 채움 |
| `model/` | `IElement` → `IGameElement` → `Unit` / `Building` / `ResourceNode` / `Projectile`, `Vector2D`, `Rect`, `State`, `PlayerResourceState`, `UnitType` | [02](02-ARCHITECTURE.md) 5.3 |
| `model/components/` | `GatherComponent`, `BuildComponent` | **컴포넌트를 들고 있다 = 능력이 있다.** Phase 1.5 |
| `path/` | `IGridQuery`, `GridTypes`, `Path` | |
| `render/` | `RenderCommand`(variant), `RenderQueue`, `RenderContext`, `IRenderManager` | |
| `replay/` | `ReplayLog` | 명령 직렬화 + 해시 체크포인트 |
| `scene/` | `IScene` | |
| `sim/` | `SimClock`(고정 dt), `Fixed`(16.16), `SimVersion`(규칙 버전) | [03](03-DETERMINISM.md) |
| `tech/` | `TechTreeValidator` | |
| `thread/` | `LogicThread`, `AudioThread`, `ThreadBase` | A* 병렬 계산은 `axiontela::JobSystem` |
| `type/` | `SceneType`, `TypeId` | `TypeId` = 문자열 id 로 식별되는 타입 핸들. worldHash 에는 `stableHash()` 만 넣는다 ([03](03-DETERMINISM.md) H2) |
| `ui/` | `SelectBox`, `TextBox`, `Signal` | |
| `viewmodel/` | `Unit`/`Building`/`ResourceNode`/`Projectile` ViewModel, `ViewSyncContext`, `TickInterpolator` | 모델 → RenderQueue. 틱 간 보간이 여기 있다 ([02](02-ARCHITECTURE.md) 7.1) |
| `world/` | `GameWorld`, `GameWorldGridQuery`, `GridTransform`, `WorldRuntimeServices` | |

### 주요 파일 몇 개

```text
core/world/GameWorld.cpp          27 KB   시뮬레이션 상태의 단일 소유자
core/model/Unit.cpp               45 KB   ⚠️ 분해 진행 중. Gather/Build 는 컴포넌트로 나감
core/data/DataRegistry.cpp        28 KB   기본값 시드 + JSON 오버레이
core/map/MapLoader.cpp            11 KB   JSON / .tmx 분기
core/replay/ReplayLog.cpp          9 KB
```

---

## 4. `game/` — 게임 규칙과 씬

| 폴더 | 내용 |
|---|---|
| `login/` | `LoginScene`, `LoginUIManager`, `LoginLogicManager` |
| `lobby/` | `LobbyScene`, `LobbyUIManager`, `LobbyLogicManager` — 리플레이 브라우저 포함 |
| `game/` | `GameScene`, `GameLogicManager`, `GameUIManager` |
| `game/systems/` | `MovementSystem`, `CollisionSystem`, `SelectionSystem`, `ControlGroupSystem` |

Phase 1.3 에서 `GameLogicManager.cpp`(105 KB)를 기능별 번역 단위로 쪼갰습니다.
**클래스는 하나입니다** — 멤버 함수 정의만 나눠 담았습니다.

```text
game/game/GameLogicManager.cpp         14 KB  생성자 · update · tick · 피드백
game/game/GameLogicManager_Ai.cpp      16 KB
game/game/GameLogicManager_Match.cpp   17 KB  수명주기 · save/load · 도구 진입점
game/game/GameLogicManager_Combat.cpp  15 KB
game/game/GameLogicManager_Economy.cpp 10 KB
game/game/GameLogicManager_Production.cpp 8 KB
game/game/GameLogicManager_Orders.cpp   7 KB
game/game/GameLogicManager_Replay.cpp   5 KB
game/game/GameLogicManager_Construction.cpp 4 KB
game/game/GameLogicManagerInternal.hpp 12 KB  ⚠️ 공유 인클루드 + 헬퍼.
                                              GameLogicManager*.cpp 에서만 포함한다.
                                              공개 API 가 아니라서 include/ 가 아닌 src/ 에 있다.

game/game/GameUIManager.cpp            53 KB  ⚠️ 입력 해석 + 카메라 + 선택 + HUD 번역
game/game/systems/MovementSystem.cpp   38 KB
game/game/systems/CollisionSystem.cpp  12 KB
```

**어느 파일을 볼지** — 찾는 기능이 명령 처리라면 `_Orders`, 자원이면 `_Economy`,
교전·자동획득이면 `_Combat`, 생산 큐면 `_Production`, 건설이면 `_Construction`,
AI면 `_Ai`, 저장/불러오기/맵 교체면 `_Match`, 리플레이면 `_Replay` 입니다.

`[목표]` 여기에 `game/scenario/`(승패·트리거), `game/ai/`(프로필 기반 AI),
`game/editor/`(맵 에디터)가 추가되고, `core/rules/`로 규칙 시스템이 빠져나갑니다
([02](02-ARCHITECTURE.md) 10장).

---

## 5. `platform/` — Win32 / Interforyta / Sonoryta

| 파일 | 역할 |
|---|---|
| `IWindow.hpp` | 창 추상화. 화면 표시(present)는 렌더 매니저가 맡는다 |
| `AssetPaths.hpp.in` | 빌드 시 에셋 경로 주입 |
| `win32/Win32Window` | 창, OS 메시지 → UICommand. HUD 영역의 마우스는 `takeMouseFrame()` 으로 따로 전달 |
| `win32/Win32FontMetrics` | `FontMetrics` 구현 (GDI 측정) |
| `interforyta/InterforytaRenderManager` | `IRenderManager` 구현. RenderQueue 소비, World/UI 분리, 커서 |
| `interforyta/GpuContext` | D3D12 장치 · 스왑체인 · Interforyta 렌더러 소유 (Graphoryta) |
| `interforyta/SceneRenderer` | 월드 레이어: 타일, 스프라이트, 원, 안개를 오프스크린 텍스처에 그린다 |
| `interforyta/TextureStore` | PNG 로드(Imagoryta) · 업로드 · 투명 여백 자르기 |
| `interforyta/UiCanvas` | 화면 좌표 그리기 명령 → Interforyta DisplayList |
| `interforyta/HudWidgets` | HUD 그리기 도우미 (패널, 막대, 미니맵). 상태와 입력 없음 |
| `interforyta/HudOverlay` | HUD 패널 구성, 버튼 입력 → UICommand |
| `sonoryta/SonorytaAudioManager` | `IAudioManager` 구현 (Sonoryta SDK). AudioThread에서만 구동 |

---

## 6. `data/`

[06. 데이터 스키마](06-DATA-SCHEMA.md) 참조.

```text
data/units.json  buildings.json  resources.json  animations.json
data/maps/skirmish.json          레거시 JSON 시나리오
data/maps/tiled_skirmish.tmx     레거시 Tiled 맵
data/maps/portfolio.json/.tmx    256x256 쇼케이스 맵 (scripts/gen_portfolio_map.py 생성)
```

---

## 7. `tests/` 와 `scripts/`

```text
tests/rts_headless_smoke.cpp
    CTest로 연결된 그래픽 없는 검사:
    데이터 로딩 · 맵 로딩 · 테크트리 선행조건 · 리플레이 라운드트립 ·
    Fixed 수학 · portfolio 맵 틱 예산
    "계약이 지켜지는가"를 본다.

tests/rts_sim_check.cpp
    결정론 회귀 하네스. "같은 입력이 같은 결과를 내는가"만 본다.
    --golden(기준 해시 비교) · --repeat(실행 간) · --save-at(세이브 라운드트립)
    · --replay-roundtrip(명령 스트림) · --print-hash(골든 갱신용 출력)
    CTest 4종: det_golden_portfolio · det_repeat_run · det_save_load
               · det_replay_divergence
    나중에 워크샵 맵 검증 도구로 재사용된다. -> 10-TESTING 4장

tests/golden/portfolio.json
    커밋된 기준 해시 + simVersion. 리팩터링이 동작을 바꾸지 않았다는 증거다.

scripts/gen_portfolio_map.py
    타일 공간에서 벽을 저작해 portfolio.json + portfolio.tmx를 생성.
    엔티티/footprint 배치를 blocked 타일과 대조해 검증한 뒤 쓴다.
    -> 이 검증 로직은 C++ 검증기로 옮길 예정 (04-MAP-FORMAT 6장)
```

---

## 8. `external/` — vendoring

```text
external/tmxlite/    .tmx 파서 (레거시 경로 전용)
external/json/       nlohmann/json 단일 헤더
[목표] external/miniz/   ZIP — .rtsmap 컨테이너
[목표] external/lua/     Lua 5.4 — 트리거
```

**서드파티 코드는 수정하지 않습니다.** 수정이 필요하면 래퍼를 만들고
`DEVELOPMENT_LOG.md`에 이유를 남깁니다.

---

## 9. "이 기능 어디 있지?" 빠른 조회

| 찾는 것 | 위치 |
|---|---|
| 우클릭이 이동 명령이 되는 곳 | `game/game/GameUIManager.cpp` → `LogicCommand` 발행 |
| 그 명령이 처리되는 곳 | `game/game/GameLogicManager.cpp` → `handle*Command` |
| 유닛이 실제로 움직이는 곳 | `core/model/Unit.cpp::updateMove` + `systems/MovementSystem.cpp` |
| A* 경로 탐색 | `core/manager/PathManager.cpp` |
| 데미지 계산 | `core/data/CombatTypes.hpp::damageMultiplier` + `Unit::updateAttack` |
| 채집 루프 | `core/model/Unit.cpp::updateGather` + `GameLogicManager` 배달 처리 |
| 건설 진행 | `core/model/Building.cpp` + `Unit::updateBuild` |
| 생산 큐 | `core/model/Building.cpp` |
| 인구/자원 집계 | `GameLogicManager` (팀별 재집계) |
| 승패 판정 | `GameLogicManager::checkVictoryDefeat` ⚠️ 하드코딩 |
| AI | `GameLogicManager` 내 `AiBuildOrderState` ⚠️ 하드코딩 |
| 전장의 안개 | `core/map/FogOfWar.cpp` + `GameWorld::updateFog` |
| 미니맵 | `platform/interforyta/HudWidgets.cpp` + `UpdateMinimap` |
| 세이브/로드 | `GameWorld::saveGame` / `loadGame` |
| 리플레이 | `core/replay/ReplayLog.cpp` + `GameLogicManager::acceptPlayerCommand` |
| WorldHash | `GameWorld::worldHash` |
| 스프라이트 키 → 텍스처 | `DataRegistry::sprite` → `UnitViewModel` → `SceneRenderer` |
| 사운드 재생 경로 | 로직 → `RenderQueue(PlaySound)` → 렌더러 → `AudioCommandBus` → `AudioThread` |
| 맵 로딩 | `core/map/MapLoader.cpp` → `GameLogicManager::setupInitialWorld` |

---

## 10. 유지 규칙

```text
1. 새 .cpp / 헤더를 추가하면 CMakeLists.txt를 같은 커밋에서 갱신한다.
2. 헤더와 구현 폴더를 대칭으로 유지한다.
3. 새 서브시스템 / 씬 / 플랫폼 백엔드 / 에셋 루트 / 빌드 타깃을 도입하면
   이 문서를 같은 커밋에서 갱신한다.
4. 파일이 40 KB를 넘으면 분할을 검토한다. 80 KB를 넘으면 분할한다.
   -> 09-CODING-STANDARDS 참조
```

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
scripts/          오프라인 도구 (맵 생성, 스프라이트 시트 변환 등).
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
GAME_COMPLETION_ROADMAP.md   2026-11 갈래의 티켓 목록과 완료 기록
assets/LICENSES.md   외부 에셋의 출처와 라이선스. 에셋을 추가하면 한 줄 추가
CMakeLists.txt       빌드 정의
```

---

## 2. 진입점

| 파일 | 역할 |
|---|---|
| `src/main.cpp` | 애플리케이션 진입점 |
| `src/core/di/GameApp.cpp` | 부트스트랩, DI 등록, 스레드 기동 |
| `tests/rts_headless_smoke.cpp` | 그래픽 없는 런타임 계약 검사 |
| `tests/rts_sim_scenarios.cpp` | 게임플레이 시나리오 검사 |
| `tests/rts_buildings.cpp` | 건물 수리와 이어 짓기, 건물 막대 · 배치 자리의 색과 불, 불러온 뒤 남는 그림이 없는지 검사 |
| `tests/rts_drawing.cpp` | 무엇이 무엇 위에 그려지는지, 화살과 불꽃의 높이, 맞은 것이 하얘지는지, 건물이 어떻게 무너지는지 검사 |
| `tests/rts_command_card.cpp` | 명령 버튼의 설명 창이 하는 말과, 여럿을 골랐을 때 화면에 나온 것이 명령을 받고 같은 건물끼리 훈련을 나누는지, 화면의 이름과 문구가 한국어로 나오는지 검사 |
| `tests/rts_match_record.cpp` | 결과 화면의 숫자: 무엇을 세는지, 저장해도 남는지, 화면에 어떻게 나오는지 검사 |
| `tests/rts_game_speed.cpp` | 게임 속도: 틱 스레드의 실제 간격, 키와 메뉴, 화면 표시 검사 |
| `tests/rts_lobby.cpp` | 로비: 첫 화면의 버튼(불러오기, 설정, 종료), 맵 목록, 고르고 기억하는 것, 화면의 자리와 맵 그림 검사 |
| `tests/rts_sim_check.cpp` | 결정론 회귀 검사 |

빌드 명령은 [11. 빌드와 배포](11-BUILD-AND-RELEASE.md).

---

## 3. `core/` — 엔진과 도메인 (플랫폼 비의존)

| 폴더 | 내용 | 비고 |
|---|---|---|
| `app/` | `GameApp`, `SessionContext`, `MatchConfig`, `UserSettings`(플레이어의 설정. 지금은 소리 크기) | 씬 간 전역 핸드오프. `MatchConfig` = 한 판의 설정(맵, 슬롯, 적 AI 수동 여부, 저장 폴더) |
| `command/` | `Command`, `LogicCommand`, `UICommand`, `AudioCommand`, 각 `*Bus` / `*Router`, `CommandRouterBase` | [02](02-ARCHITECTURE.md) 4장 |
| `data/` | `DataRegistry`, `UnitStaticData`, `BuildingStaticData`, `ResourceStaticData`, `CombatTypes`, `TechTree`, `SpriteData`, `DataPaths` | [06](06-DATA-SCHEMA.md) |
| `di/` | `DIContainer` | 스코프/싱글톤 등록·resolve |
| `ecs/` | `EntityId`(index+generation), `EntityManager` | 죽은 스텁은 Phase 1.1에서 제거됨 |
| `factory/` | `UnitFactory`, `BuildingFactory` | |
| `font/` | `FontManager`, `FontMetrics` | |
| `manager/` | `CameraManager`, `SceneManager`, `PathManager`(A*), `ILogicManager`, `IUIManager`, `IAudioManager` | |
| `map/` | `MapData`, `MapLoader`, `MapList`(로비에 나오는 맵, `data/maps.json`), `TileMapSoA`, `FogOfWar` | ⚠️ `TileMapSoA`는 선언만, 로더가 안 채움 |
| `model/` | `IElement` → `IGameElement` → `Unit` / `Building` / `ResourceNode` / `Projectile`, `Vector2D`, `Rect`, `State`, `PlayerResourceState`, `PlayerSlot`(참가자 · 동맹), `UnitType`, `WorkArea`(일꾼이 일할 수 있는 거리) | [02](02-ARCHITECTURE.md) 5.3 |
| `model/components/` | `GatherComponent`, `BuildComponent` | **컴포넌트를 들고 있다 = 능력이 있다.** Phase 1.5 |
| `path/` | `IGridQuery`, `GridTypes`, `Path`, `GridLine`(직선이 지나는 칸, 직선과 사각형의 교차), `GridSearch`(정수 비용 A*. 두 RoutePlanner 와 `MovementSystem` 이 함께 쓴다) | |
| `render/` | `RenderCommand`(variant), `RenderQueue`, `RenderContext`, `IRenderManager` | |
| `replay/` | `ReplayLog` | 명령 직렬화 + 해시 체크포인트 |
| `scene/` | `IScene` | |
| `sim/` | `SimClock`(고정 dt), `GameSpeed`(게임 속도와 틱 간격), `Fixed`(16.16), `SimVersion`(규칙 버전) | [03](03-DETERMINISM.md) |
| `tech/` | `TechTreeValidator` | |
| `thread/` | `LogicThread`, `AudioThread`, `ThreadBase` | A* 병렬 계산은 `axiontela::JobSystem` |
| `type/` | `SceneType`, `TypeId` | `TypeId` = 문자열 id 로 식별되는 타입 핸들. worldHash 에는 `stableHash()` 만 넣는다 ([03](03-DETERMINISM.md) H2) |
| `ui/` | `SelectBox`, `TextBox`, `Signal` | |
| `viewmodel/` | `Unit`/`Building`/`ResourceNode`/`Projectile` ViewModel, `ViewSyncContext`, `TickInterpolator`, `HitFlash`(맞으면 하얗게) | 모델 → RenderQueue. 틱 간 보간이 여기 있다 ([02](02-ARCHITECTURE.md) 7.1) |
| `world/` | `GameWorld`, `GameWorldGridQuery`, `GridTransform`, `MatchRecord`(결과 화면의 숫자. 해시에 없다), `WorldRuntimeServices` | |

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
| `lobby/` | `LobbyScene`, `LobbyUIManager`, `LobbyLogicManager` — 첫 화면(시작 · 불러오기 · 리플레이 · 설정 · 종료)과 리플레이 브라우저. `MapChooser`(맵 고르기 화면) |
| `PlayerColors.hpp` | 어두운 바탕 위에 쓰는 플레이어 색 (결과 화면, 맵 그림) |
| `game/` | `GameScene`, `GameLogicManager`, `GameUIManager`, `OrderNotice`(거절 이유, 저장 결과 → 화면 문구), `CommandTooltip`(훈련 · 건설 버튼의 설명 창에 들어갈 내용, 유닛과 건물의 이름 · 설명 · 상성), `GameMenu`(ESC 메뉴의 페이지와 버튼. 고른 것은 `GameUIManager`가 실행), `AttackAlerts`(어떤 타격에 경보를 울릴지), `ResultScreen`(승패, 경기 기록, 병력 그래프) |
| `game/systems/` | 게임 규칙. 아래 표 |

`GameLogicManager`는 조정자입니다. 명령을 시스템에 넘기고(`registerCommandHandlers`. 유닛과 건물에 내리는 명령은
`onOrder`를 지나며 로컬 플레이어의 것만 남습니다), 고정된 순서로
시스템을 돌리고(`tick`), 매치 수명주기 · 저장/불러오기 · 리플레이를 맡습니다. **`tick`의 순서를 바꾸면
게임 규칙이 바뀝니다** — worldHash 도 달라집니다.

| `game/game/systems/` | 역할 |
|---|---|
| `GameplayQueries` | 공용 읽기 전용 조회: 커서 아래 대상, 가까운 반납소 · 자원, 역할별 건물, 고른 것 중 명령을 받는 건물과 일꾼, 훈련 · 건설이 거절될 이유 |
| `UnitOrderSystem` | 선택한 유닛의 명령(이동 · 우클릭 · 공격 이동 · 순찰 · 채집 · 수리 · 정지 · 홀드), Shift 예약, 선택한 건물의 집결지 |
| `CombatSystem` | 자동 교전: 처치 후 재타겟, 공격 이동, 순찰, 홀드, 유휴 |
| `EconomySystem` | 채집 지시 · 재지정(자리가 찬 자원은 `gatherAt`), 반납, 매 틱 인구 집계 |
| `ProductionSystem` | 훈련 · 취소, 스폰 버퍼와 나올 자리 찾기. 집결지 자리 배정은 `MovementSystem::issueRally`, 자원에 찍은 집결지는 `EconomySystem::gatherNear` |
| `ConstructionSystem` | 배치 검사, AI 의 건설 위치 탐색, 건설 명령, 이어 짓기와 수리(`orderWorkerTo`), 매 틱 수리와 그 값(`repairBuildings`) |
| `AiController` | AI 플레이어 한 명의 빌드오더 · 생산 · 방어 · 공격 |
| `MatchRules` | 탈락과 승패 (로컬 플레이어의 동맹 기준) |
| `FeedbackSystem` | 피격 · 사망 · 완공 연출 이벤트 |
| `MatchSnapshot` | 세이브 JSON 형식 (v10). **새 시뮬레이션 상태는 반드시 여기에 추가한다** |
| `AttackRoutePlanner` | 공격자가 돌아갈 길 찾기: 건물 앞의 빈자리, 물 · 벽 · 건물과 서 있는 유닛 뒤의 대상. `MovementSystem::update` 가 부르고, `CombatSystem` 은 지형이나 건물 뒤의 적이 걸어갈 만한 거리인지 물을 때 쓴다 |
| `WorkRoutePlanner` | 일꾼이 자원 · 반납소 · 건설 현장까지 돌아갈 길 찾기. 물 · 벽과 다른 건물을 피한다. `canReach` 는 걸어서 갈 수 있는지만 빠르게 답하고(`GameWorld::terrainRegion`), 자원 선택과 건설 위치 검사가 쓴다 |
| `StandingCrowd` | 서 있는 유닛의 몸과 겹치는 칸 표시(`crowdedCells`). `MovementSystem` 과 `AttackRoutePlanner` 가 함께 쓴다 |
| `GiveWay` | 아군끼리 길 비켜 주기. 쉬는 유닛은 비켰다가 돌아오고 마주 오는 둘은 오른쪽으로 비킨다. `MovementSystem` 이 틱마다 부르고 `CollisionSystem` 이 `letsPass` 로 막지 않을 상대를 묻는다 |
| `WayOut` | 건물이나 자원에 붙어 선 유닛이 먼저 걸어 나갈 칸(`findWayOut`). `MovementSystem` 과 `AttackRoutePlanner` 의 경로가 거기서 시작하고, `CollisionSystem` 이 나가는 걸음을 막지 않는다(`needsWayOut`) |
| `WalkGeometry` | 두 RoutePlanner, `WayOut`, `MovementSystem`, `CollisionSystem` 이 함께 쓰는 여유 거리, 직선 검사, 거리 비교 (헤더) |
| `MovementSystem` · `CollisionSystem` · `SelectionSystem` · `ControlGroupSystem` | 이동 · 충돌 · 선택 · 부대 |

큰 파일: `GameUIManager.cpp` 55 KB(⚠️ 입력 해석 + 카메라 + 선택 + HUD 번역), `MovementSystem.cpp` 61 KB,
`GameLogicManager.cpp` 29 KB.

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
| `interforyta/SceneRenderer` | 월드 레이어: 타일, 막힌 지형(물), 스프라이트, 원, 점선, 깃발, 안개를 오프스크린 텍스처에 그린다 |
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
data/strings/ko.json             화면 문구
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

tests/rts_sim_scenarios.cpp
    게임 규칙 시나리오: 채집 · 생산 · 건설 · 공격 이동으로 승리 · 전투 중 세이브/로드 ·
    리플레이 재생 · 4인 개인전 · 2대2 동맹. 근접 유닛의 건물 공격 버그는 보고만 한다.

tests/rts_buildings.cpp
    건물 수리(값 · 속도 · 자원 부족 · 거절 · 예약 · 동맹 · 저장과 리플레이), 짓다 만 건물 이어 짓기,
    건물 막대와 배치 자리의 색. 필요한 도우미를 스스로 갖는다.

tests/rts_drawing.cpp
    게임이 자리를 화면에 옮기는 방법: 그리는 순서, 화살의 높이와 모양, 불꽃과 먼지의 높이.

tests/rts_command_card.cpp
    훈련 · 건설 버튼의 설명 창: 이름, 비용, 시간, 필요 건물, 단축키, 빨간 항목과 버튼 잠금이 맞는지.
    그리기(HudWidgets::drawTooltip)는 보지 않는다.

tests/rts_match_record.cpp
    결과 화면: 모은 자원과 훈련하고 잃은 유닛과 병력을 세는 법, 저장과 불러오기, 승패 뒤에 멈추는지,
    표와 그래프의 자리.

tests/rts_game_speed.cpp
    게임 속도: 실제 LogicThread 가 틱을 돌리는 간격, 키와 설정 메뉴, 왼쪽 위의 표시, 같은 틱이면 같은 해시.
    시간을 재므로 CTest 가 다른 테스트와 함께 돌리지 않는다.

tests/rts_lobby.cpp
    로비: 첫 화면의 버튼, 저장한 판 이어 하기, 소리 크기, maps.json 읽기, 맵 고르기와 뒤로,
    settings.json 에 남기기, RTS_MAP, 맵 그림.

tests/sim/SimHarness.hpp
    맵 하나로 GameWorld + GameLogicManager 를 만들고 명령을 보내며 틱을 돌린다.
    월드 잠금을 쥔 채 send / tick 을 부르면 안 된다 (핸들러가 쓰기 잠금을 잡는다).

tests/data/maps/*.json
    시나리오 전용 작은 맵. 게임에는 나오지 않는다.

tests/golden/portfolio.json
    커밋된 기준 해시 + simVersion. 리팩터링이 동작을 바꾸지 않았다는 증거다.

scripts/gen_portfolio_map.py
    타일 공간에서 벽을 저작해 portfolio.json + portfolio.tmx를 생성.
    엔티티/footprint 배치를 blocked 타일과 대조해 검증한 뒤 쓴다.
    -> 이 검증 로직은 C++ 검증기로 옮길 예정 (04-MAP-FORMAT 6장)

scripts/sprite_sheet.py
    받은 도트 그림을 게임이 읽는 가로 한 줄 시트로 바꾸고 합격 기준을 잰다 (place · make · check).
    파이썬 표준 라이브러리만 쓴다. 빌드와 게임은 이 파일을 쓰지 않는다. -> 16-ART-TEST-ORC-WARRIOR 6장

scripts/sprite_palettes/*.hex
    유닛별 팔레트. 한 줄에 RRGGBB 하나, 16색 이하. 팀 색 세 개를 꼭 넣는다.

scripts/test_sprite_sheet.py
    위 도구의 테스트. py scripts/test_sprite_sheet.py. CTest에는 연결하지 않았다.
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
| 그 명령이 처리되는 곳 | `GameLogicManager::registerCommandHandlers` → 해당 시스템 |
| 유닛이 실제로 움직이는 곳 | `core/model/Unit.cpp::updateMove` + `systems/MovementSystem.cpp` |
| A* 경로 탐색 | `core/manager/PathManager.hpp`. 이동 명령의 목적지를 고르는 곳은 `systems/MovementSystem.cpp::resolvePathPlan` |
| 사거리 판정 | `core/model/Unit.cpp::isInWeaponRange` (대상 몸의 모양은 `attackHitRadius` / `bodyHalfExtents`) |
| 데미지 계산 | `core/data/CombatTypes.hpp::damageMultiplier` + `Unit::updateAttack` |
| 채집 루프 | `core/model/Unit.cpp::updateGather` + `systems/EconomySystem.cpp` 배달 처리 |
| 일꾼이 돌아가는 곳 | `systems/MovementSystem.cpp::steerWorker` → `systems/WorkRoutePlanner.cpp`, 걷기는 `Unit::walkToWork` |
| 건설 진행 | `core/model/Building.cpp` + `Unit::updateBuild` |
| 생산 큐 | `core/model/Building.cpp` + `systems/ProductionSystem.cpp`(스폰 · 집결지) |
| 인구/자원 집계 | `systems/EconomySystem.cpp` (플레이어별 재집계) |
| 승패 판정 | `systems/MatchRules.cpp` ⚠️ 규칙이 하나로 고정 |
| AI | `systems/AiController.cpp` (AI 플레이어마다 하나) ⚠️ 빌드오더 하드코딩 |
| 전장의 안개 | `core/map/FogOfWar.cpp` + `GameWorld::updateFog` |
| 미니맵 | `platform/interforyta/HudWidgets.cpp` + `UpdateMinimap` |
| 명령이 거절된 이유가 화면에 나오는 곳 | `world::emitRefusal` → `GameUIManager::renderNotice` → `UpdateHudNotice` → `HudOverlay::draw` |
| 화면의 문구 | `data/strings/ko.json`. 코드에서는 `DataRegistry::text(키)`, 유닛과 건물의 이름은 `CommandTooltip` 의 `unitName` / `buildingName` |
| 명령 버튼의 설명 창 | 훈련 · 건설: `CommandTooltip.cpp` → `HudTrainOption` / `HudBuildOption` 의 `tooltip`. 나머지: `strings/ko.json` 의 `command.*` → `HudOverlay::tooltipOf`. 그리기는 `HudWidgets::drawTooltip` |
| 막힌 칸이 화면에 그려지는 곳 | `GameUIManager::syncTerrain` → `DrawTerrain` → `SceneRenderer` |
| 결과 화면의 숫자 | `GameWorld::recordGathered` / `recordTrained` / `recordArmies` / `pruneDeadEntities` → `MatchRecord` → `ResultScreen.cpp` |
| 게임 속도 | `GameUIManager::changeSpeed` → `SetGameSpeedCommand` → `GameLogicManager::speedPercent` → `LogicThread::run`. 그림은 `SetAnimationSpeed` → `SceneRenderer::advanceAnimation` |
| 세이브/로드 | `systems/MatchSnapshot.cpp`(형식) + `GameLogicManager`(파일) |
| 리플레이 | `core/replay/ReplayLog.cpp` + `GameLogicManager::acceptPlayerCommand` |
| WorldHash | `GameWorld::worldHash` |
| 무엇이 무엇 위에 그려지는지 | 명령의 `zOrder` → `RenderQueue::sort`. 번호는 [02](02-ARCHITECTURE.md) 7장 |
| 화살과 불꽃의 높이 | `ProjectileViewModel::kFlightHeight`. 화면에서만 올린다. 규칙에서는 발에서 발로 난다 |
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

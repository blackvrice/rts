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
art/              직접 만드는 그림. 게임은 animations.json이 가리키는 시트만 읽는다. *_raw는 원본. pegasus/의 pegasus_spear.png는 손으로 찍은 창이고 두 팀이 함께 쓴다. dwarf_*/, fae_*/, monster_*/, human_*/, undead_*/, demon_*/는 scripts/unit_sheets.py가 *_raw에서 만든다. human_buildings/, dwarf_buildings/, fae_buildings/, monster_buildings/, undead_buildings/, demon_buildings/는 scripts/building_sheets.py가 만든다. terrain/(금광, 땅, 물, 물가)은 scripts/terrain_sheets.py가, ui/(HUD)는 scripts/ui_sheets.py가, effects/(효과와 유해)는 scripts/effect_sheets.py가, themes/(땅의 종류)와 props/(부속품)는 scripts/theme_sheets.py가, *cliff.png(절벽과 비탈길)는 scripts/cliff_sheets.py가 만든다. -> 16-ART-TEST-ORC-WARRIOR, 22-ART-ROSTER, 18-ART-TEST-PEGASUS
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
| `tests/rts_data_units.cpp` | 데이터에만 있는 유닛의 검사 |
| `tests/rts_data_buildings.cpp` | 데이터에만 있는 건물의 검사 |
| `tests/rts_races.cpp` | 인간과 몬스터의 검사(기획의 싸움 값, AI가 상위 유닛까지 가는지 포함) |
| `tests/rts_abilities.cpp` | 치유와 오라의 검사 |
| `tests/rts_air.cpp` | 비행 유닛의 검사 |
| `tests/rts_chase.cpp` | 달아나는 적을 쫓는 유닛의 검사 |
| `tests/rts_seats.cpp` | 어느 자리에서 시작해도 같게 노는지, AI 가 가까운 적부터 치는지의 검사 |
| `tests/rts_mana.cpp` | 지맥과 채취소의 검사 |
| `tests/rts_humans.cpp` | 인간의 검사(전직, 돌진, 방패벽, 전개, "또는" 조건) |
| `tests/rts_monsters.cpp` | 몬스터의 검사(협공, 한 번에 2기, 독, 감속, 기절, 스스로 낫기) |
| `tests/rts_fairies.cpp` | 요정족의 검사(융합 열두 순서, 거절과 환불, 분리, 빛과 치유, 정령의 능력, 순환 제단) |
| `tests/rts_dwarves.cpp` | 드워프의 검사(장비 교체, 수리의 값과 두 명까지, 부두, 골렘의 수복, 자동 수리, 이동포, 화상, 폭탄) |
| `tests/rts_undead.cpp` | 언데드의 검사(유해를 남기는 유닛, 수습차, 소환의 상한과 만료, 비축과 앞당긴 훈련, 흡혈, 세이브) |
| `tests/rts_demons.cpp` | 마족의 검사(계약의 값과 인구, 왕좌의 부름, 강림과 취소, 좁은 자리, 강림 효과, 수인, 세이브) |
| `tests/rts_ai.cpp` | AI 의 병력이 받은 명령을 끝까지 따르는지, AI 가 쉬지 않고 뽑는지의 검사 |
| `tests/rts_buildings.cpp` | 건물 수리와 이어 짓기, 건물 막대 · 배치 자리의 색과 불, 불러온 뒤 남는 그림이 없는지 검사 |
| `tests/rts_drawing.cpp` | 무엇이 무엇 위에 그려지는지, 화살과 불꽃의 높이, 맞은 것이 하얘지는지, 건물이 어떻게 무너지는지, 유닛이 어떻게 쓰러지는지 검사 |
| `tests/rts_command_card.cpp` | 명령 버튼의 설명 창이 하는 말과, 여럿을 골랐을 때 화면에 나온 것이 명령을 받고 같은 건물끼리 훈련을 나누는지, 화면의 이름과 문구가 한국어로 나오는지 검사 |
| `tests/rts_match_record.cpp` | 결과 화면의 숫자: 무엇을 세는지, 저장해도 남는지, 화면에 어떻게 나오는지 검사 |
| `tests/rts_game_speed.cpp` | 게임 속도: 틱 스레드의 실제 간격, 키와 메뉴, 화면 표시 검사 |
| `tests/rts_lobby.cpp` | 로비: 첫 화면의 버튼(불러오기, 설정, 종료), 맵 목록, 고르고 기억하는 것, 화면의 자리와 맵 그림 검사 |
| `tests/rts_four_players.cpp` | 네 명 맵: `pinwheel.tmx`가 네 귀퉁이에서 같은지, 군대가 입구를 지나는지, 경기 방식이 세이브 · 다시 하기 · 리플레이에 남는지 검사 |
| `tests/rts_hills.cpp` | 언덕: 절벽과 비탈길, 아래에서 보이지 않는 위, 위에서 맞았을 때, 비탈길에 짓지 못하는 것 |
| `tests/rts_sim_check.cpp` | 결정론 회귀 검사 |

빌드 명령은 [11. 빌드와 배포](11-BUILD-AND-RELEASE.md).

---

## 3. `core/` — 엔진과 도메인 (플랫폼 비의존)

| 폴더 | 내용 | 비고 |
|---|---|---|
| `app/` | `GameApp`, `SessionContext`, `MatchConfig`, `MatchMode`(모두가 적 · 2 대 2 · 1 대 1), `UserSettings`(플레이어의 설정. 지금은 소리 크기) | 씬 간 전역 핸드오프. `MatchConfig` = 한 판의 설정(맵, 슬롯, 로비에서 고른 종족과 동맹, 적 AI 수동 여부, 저장 폴더) |
| `command/` | `Command`, `LogicCommand`, `UICommand`, `AudioCommand`, 각 `*Bus` / `*Router`, `CommandRouterBase` | [02](02-ARCHITECTURE.md) 4장 |
| `data/` | `DataRegistry`, `UnitStaticData`, `BuildingStaticData`, `RaceStaticData`(종족이 짓는 건물, 맵의 id를 바꾸는 표), `ResourceStaticData`, `CombatTypes`, `TechTree`, `SpriteData`, `TerrainData`(땅의 종류와 부속품), `DataPaths` | [06](06-DATA-SCHEMA.md) |
| `di/` | `DIContainer` | 스코프/싱글톤 등록·resolve |
| `ecs/` | `EntityId`(index+generation), `EntityManager` | 죽은 스텁은 Phase 1.1에서 제거됨 |
| `factory/` | `UnitFactory`, `BuildingFactory` | |
| `font/` | `FontManager`, `FontMetrics` | |
| `manager/` | `CameraManager`, `SceneManager`, `PathManager`(A*), `ILogicManager`, `IUIManager`, `IAudioManager` | |
| `map/` | `MapData`, `MapLoader`, `MapList`(로비에 나오는 맵, `data/maps.json`), `Scenery`(칸마다의 땅과 부속품. 그림에만 쓴다), `Level`(칸마다의 층과 비탈길), `TileMapSoA`, `FogOfWar` | ⚠️ `TileMapSoA`는 선언만, 로더가 안 채움 |
| `model/` | `IElement` → `IGameElement` → `Unit` / `Building` / `ResourceNode` / `Projectile`, `Vector2D`, `Rect`, `State`, `PlayerResourceState`, `PlayerSlot`(참가자 · 동맹), `UnitType`(내장 유닛 넷의 옛 이름. 시드와 테스트만 쓴다. 유닛의 종류는 `Unit::typeId()`. 건물의 `BuildingType`도 같다), `WorkArea`(일꾼이 일할 수 있는 거리), `Flight`(비행 유닛의 높이와 화면에 보이는 자리. 클릭과 드래그도 이것을 쓴다), `AttackSwing`(지금 휘두르는 공격이 어디까지 왔는지. 화면만 읽는다) | [02](02-ARCHITECTURE.md) 5.3 |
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
core/model/Unit.cpp               71 KB   ⚠️ 분해 진행 중. 걸린 효과와 기술은 Unit_Effects.cpp, 채집과 건설은 Unit_Work.cpp
core/data/DataRegistry.cpp        75 KB   기본값 시드 + JSON 오버레이. 연구(tech.json)는 DataRegistry_Research.cpp, 땅과 부속품(terrain.json)은 DataRegistry_Terrain.cpp
core/map/MapLoader.cpp            11 KB   JSON / .tmx 분기
core/replay/ReplayLog.cpp          9 KB
```

---

## 4. `game/` — 게임 규칙과 씬

| 폴더 | 내용 |
|---|---|
| `lobby/` | `LobbyScene`, `LobbyUIManager`, `LobbyLogicManager` — 첫 화면(시작 · 불러오기 · 리플레이 · 설정 · 종료)과 리플레이 브라우저. `MapChooser`(맵 고르기 화면) |
| `PlayerColors.hpp` | 어두운 바탕 위에 쓰는 플레이어 색 (결과 화면, 맵 그림) |
| `game/` | `GameScene`, `GameLogicManager`, `GameUIManager`, `OrderNotice`(거절 이유, 저장 결과 → 화면 문구), `CommandTooltip`(훈련 · 건설 버튼의 설명 창에 들어갈 내용, 유닛과 건물의 이름 · 설명 · 상성), `GameMenu`(ESC 메뉴의 페이지와 버튼. 고른 것은 `GameUIManager`가 실행), `AttackAlerts`(어떤 타격에 경보를 울릴지), `ResultScreen`(승패, 경기 기록, 병력 그래프), `HiddenUnits`(건물과 자원 뒤에 가려진 유닛을 옅게 다시 그림), `WorldEffects`(타격과 폭발, 유해, 폐허, 기술이 퍼지는 고리를 그림). `GameUIManager`의 구현은 다섯으로 나뉨: 켠 명령과 좌클릭, 건설 메뉴와 그 키, 지을 자리의 그림은 `GameUIManager_Orders.cpp`, 기술의 단추·조준·바닥의 예고는 `GameUIManager_Abilities.cpp`, 연구의 단추와 건물의 대기열은 `GameUIManager_Research.cpp`, 일시 정지·메뉴·소리·속도는 `GameUIManager_Menu.cpp` |
| `game/systems/` | 게임 규칙. 아래 표 |

`GameLogicManager`는 조정자입니다. 명령을 시스템에 넘기고(`registerCommandHandlers`. 유닛과 건물에 내리는 명령은
`onOrder`를 지나며 로컬 플레이어의 것만 남습니다), 고정된 순서로
시스템을 돌리고(`tick`), 매치 수명주기 · 저장/불러오기 · 리플레이를 맡습니다. **`tick`의 순서를 바꾸면
게임 규칙이 바뀝니다** — worldHash 도 달라집니다.

| `game/game/systems/` | 역할 |
|---|---|
| `GameplayQueries` | 공용 읽기 전용 조회: 커서 아래 대상, 가까운 반납소 · 자원, 역할별 건물, 고른 것 중 명령을 받는 건물과 일꾼, 훈련 · 건설이 거절될 이유 |
| `UnitOrderSystem` | 선택한 유닛의 명령(이동 · 우클릭 · 공격 이동 · 순찰 · 채집 · 수리 · 정지 · 홀드), Shift 예약, 선택한 건물의 집결지 |
| `AuraSystem` | 오라가 닿는 유닛의 공격 보너스, 방패벽, 쉬는 곳(`rest`)에서 낫는 유닛. 틱이 시작할 때 모두 새로 정하므로 저장하지 않는다 |
| `CombatSystem` | 치유(싸움보다 먼저)와 자동 교전: 처치 후 재타겟, 공격 이동, 순찰, 홀드, 유휴 |
| `EconomySystem` | 채집 지시 · 재지정(자리가 찬 자원은 `gatherAt`), 반납, 매 틱 인구 집계, 지맥이 누구의 채취소 아래인지(`refreshExtractors`) |
| `ProductionSystem` | 훈련 · 취소, 스폰 버퍼, 나올 쪽(`exitPoint`)과 빈자리 찾기. 집결지 자리 배정은 `MovementSystem::issueRally`, 자원에 찍은 집결지는 `EconomySystem::gatherNear` |
| `ConversionSystem` | 전직과 장비 교체: 자리 배정, 훈련, 취소와 환불, 가까운 훈련 시설로 보내기(`sendOn`), 주조소에서 골렘을 고치기(`restore`). 상태는 `Unit::conversion()`에 있고, 건물마다의 수는 매 틱 다시 센다 |
| `FusionSystem` | 융합과 분리: 거절하는 이유, 값과 환불, 짝짓기, 설 자리, 한 틱. 상태는 `Unit::reshaping()`에 있다([ADR-0026](adr/0026-spirits-fuse-and-part.md)) |
| `RepairSystem` | 기계 수리: 휘두를 때마다 체력을 주고 값을 받는다. 한 기계에 두 명까지. 광부 숙소가 일꾼을 보낸다([ADR-0027](adr/0027-machines-refit-and-repair.md)) |
| `BuildingMendSystem` | 건물의 복구: 종족의 방법 하나(`BuildingRepairData.hpp`), 거절하는 이유, 단추(`order`), 매 틱의 수리와 재생(`update`)([ADR-0033](adr/0033-one-way-for-each-race.md)) |
| `RemainsSystem` | 유해: 수습차가 모으고 내리기, 비축, 접골소의 단축, 장송사의 소환, 잔해병의 수명([ADR-0028](adr/0028-remains-belong-to-the-ground.md)). 유해 자체는 `GameWorld::remains()` |
| `AbilitySystem` | MP로 쓰는 기술: 거절하는 이유, 준비와 발동, 장판과 예고, 스스로 쓰기(AI와 자동)([ADR-0030](adr/0030-abilities-are-data-and-units-carry-effects.md)). 기술의 수치는 `AbilityData`, 상태는 `Unit::cast()`, `Unit::effects()`, `GameWorld::zones()` |
| `ResearchSystem` | 연구: 거절하는 이유, 시작, 끝난 단계, 무너진 건물의 환불, 매 틱 유닛에 놓는 개선([ADR-0031](adr/0031-research-shares-the-queue.md)). 줄과 단계는 `ResearchData.hpp`, 진행은 `Building`의 대기열, 끝난 것은 `GameWorld::research()`(`core/world/Research.hpp`). AI 의 선택은 `AiController_Research.cpp` |
| `RiftSystem` | 계약과 강림: 왕좌의 부름, 거절하는 이유(`descendRefusal`), 문 열기와 취소, 설 자리, 속박관과 검은 태양의 예고([ADR-0029](adr/0029-pacts-wait-with-the-player.md)). 상태는 `GameWorld::pacts()`와 `Unit::arrival()` |
| `SkillSystem` | 저절로 쓰는 기술: 등불의 빛, 증기령과 갯벌령의 구름 |
| `ConstructionSystem` | 배치 검사(`placementAt`: 채취소를 지맥에 맞추는 것까지, 미리보기도 쓴다), AI 의 건설 위치 탐색(적 쪽부터), 건설 명령, 이어 짓기와 수리를 시키기(`orderWorkerTo`) |
| `AiController` | AI 플레이어 한 명의 건설(`nextBuilding`: 병력 건물, 집, 채취소, 다음 단계) · 생산(`trainUnits`: 건물이 비기 전에 예약, 가장 적은 유닛, 상대가 날면 대공 먼저, 마정석이 남으면 마정석을 쓰는 유닛 먼저) · 방어 · 공격. 종족의 목록만 보고, 종족마다의 코드는 없다 |
| `MatchRules` | 탈락과 승패 (로컬 플레이어의 동맹 기준) |
| `FeedbackSystem` | 피격 · 치유 · 사망(쓰러짐, 폐허) · 완공 연출 이벤트 |
| `MatchSnapshot` | 세이브 JSON 형식 (v13). **새 시뮬레이션 상태는 반드시 여기에 추가한다** |
| `AttackRoutePlanner` | 공격자가 돌아갈 길 찾기: 건물 앞의 빈자리, 물 · 벽 · 건물과 서 있는 유닛 뒤의 대상. `MovementSystem::update` 가 부르고, `CombatSystem` 은 지형이나 건물 뒤의 적이 걸어갈 만한 거리인지 물을 때 쓴다 |
| `WorkRoutePlanner` | 일꾼이 자원 · 반납소 · 건설 현장까지 돌아갈 길 찾기. 물 · 벽과 다른 건물을 피한다. `canReach` 는 걸어서 갈 수 있는지만 빠르게 답하고(`GameWorld::terrainRegion`), 자원 선택과 건설 위치 검사가 쓴다 |
| `StandingCrowd` | 서 있는 유닛의 몸과 겹치는 칸 표시(`crowdedCells`). `MovementSystem` 과 `AttackRoutePlanner` 가 함께 쓴다 |
| `GiveWay` | 아군끼리 길 비켜 주기. 쉬는 유닛은 비켰다가 돌아오고 마주 오는 둘은 오른쪽으로 비킨다. `MovementSystem` 이 틱마다 부르고 `CollisionSystem` 이 `letsPass` 로 막지 않을 상대를 묻는다 |
| `WayOut` | 건물이나 자원에 붙어 선 유닛이 먼저 걸어 나갈 칸(`findWayOut`). `MovementSystem` 과 `AttackRoutePlanner` 의 경로가 거기서 시작하고, `CollisionSystem` 이 나가는 걸음을 막지 않는다(`needsWayOut`) |
| `WalkGeometry` | 두 RoutePlanner, `WayOut`, `MovementSystem`, `CollisionSystem` 이 함께 쓰는 여유 거리, 직선 검사, 거리 비교. 같은 거리를 정하는 `nearnessRank` 는 생산과 건설도 쓴다 (헤더) |
| `MovementSystem` · `CollisionSystem` · `SelectionSystem` · `ControlGroupSystem` | 이동 · 충돌 · 선택 · 부대 |

큰 파일: `GameUIManager.cpp` 76 KB(⚠️ 입력 해석 + 카메라 + 선택 + HUD 번역), `MovementSystem.cpp` 61 KB,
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
| `interforyta/GpuContext` | D3D12 장치 · 스왑체인(버퍼 3장, 프레임마다 화면을 기다림) · Interforyta 렌더러 소유 (Graphoryta) |
| `interforyta/SceneRenderer` | 월드 레이어: 타일, 막힌 지형(물), 스프라이트, 그림자, 원, 점선, 깃발, 안개를 오프스크린 텍스처에 그린다. 32px까지의 칸에서 물가와 절벽(대각선)은 `SceneRenderer_Terrain.cpp` |
| `interforyta/TextureStore` | PNG 로드(Imagoryta) · 업로드 · 투명 여백 자르기 |
| `interforyta/UiCanvas` | 화면 좌표 그리기 명령 → Interforyta DisplayList |
| `interforyta/HudWidgets` | HUD 그리기 도우미 (패널, 막대, 미니맵). 게임이 자리를 정한 `DrawRect`(`BoxLook`)와 `DrawIcon`도 그림. 상태와 입력 없음 |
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
data/maps/portfolio.json/.tmx    32px 칸 128x128 쇼케이스 맵 (scripts/gen_portfolio_map.py 생성)
data/terrain.json                땅의 종류와 부속품
data/maps/realms.tmx             여덟 땅이 모두 나오는 96x96 맵 (scripts/gen_realms_map.py 생성)
data/maps/pinwheel.tmx           네 명이 하는 256x256 맵 (scripts/gen_pinwheel_map.py 생성)
data/maps/template.tmx           새 맵을 시작할 빈 맵 (같은 스크립트)
data/maps/tilesets/              Tiled 팔레트 (scripts/theme_sheets.py 생성, height 는 cliff_sheets.py)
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
    리플레이 재생 · 4인 개인전 · 2대2 동맹 · 표의 속도로 걷는지. 근접 유닛의 건물 공격 버그는 보고만 한다.

tests/rts_data_units.cpp
    units.json 에만 있는 유닛: 맵 배치 · 생산과 취소 · 세이브/로드 · 리플레이 · 더블클릭 선택 ·
    AI · 생산 버튼 · 그림 없는 유닛의 표시. 레지스트리는 한 번 읽은 유닛을 잊지 않으므로 실행 파일이 따로다.

tests/rts_data_buildings.cpp
    buildings.json 에만 있는 건물: 맵 배치와 차지하는 땅 · 건설 · 선행 조건 · 자원 반납 · 세이브/로드 ·
    리플레이 · 다른 본진을 쓰는 AI · 건설 메뉴 · 그림 없는 건물의 표시. 같은 까닭으로 실행 파일이 따로다.

tests/rts_races.cpp
    실제 데이터의 인간과 몬스터: 겹치지 않는 목록 · 맵의 유닛과 건물이 종족의 것으로 바뀌는지 · 남의 건물 명령 ·
    종족마다의 AI · 세이브/로드, 다시 하기, 리플레이 · 건설 메뉴와 건물마다의 키 · 로비의 종족 버튼 ·
    전사가 몇 대에 죽는지 · 후반 군대의 비김 · 공성 무기와 건물 · AI가 일꾼을 옮기는지.

tests/rts_abilities.cpp
    성직자와 깃발지기: 누구를 먼저, 얼마나 치유하는지 · 치유하지 못하는 것 · 명령을 이어 가는지 · 홀드 ·
    오라의 거리와 겹침, 공격에 더해지는 값 · 싸우는 도중의 세이브/로드와 리플레이 · 잘못된 데이터.

tests/rts_air.cpp
    천마 기사와 독수리 기수: 물 · 건물 · 유닛 위로 곧게 나는지 · 서로 떨어져 뜨는지 · 누가 칠 수 있는지 ·
    우클릭한 근접 유닛 · 층마다의 폭발 · 그림을 따르는 클릭 · 땅을 차지하지 않는지 · 세이브/로드와 리플레이 ·
    컴퓨터의 대공 생산과 방어 · 그림의 순서와 화살의 각도 · 천마 기사가 떨어져서 창을 던지는지, 창의 그림과 높이 ·
    날갯짓이 유닛마다 어긋나는지.

tests/rts_chase.cpp
    달아나는 적을 쫓는 유닛: 빠른 유닛이 따라잡아 때리는지 · 서 있는 적보다 자주 때리지 않는지 · 더 빠른 유닛은 달아나는지 ·
    빠르지 않은 유닛은 따라잡지 못하는지 ·
    시작한 공격이 64px까지 맞는지(홀드 포함) · 맞는 순간이 화면에 보이는지 · 쫓는 도중의 세이브/로드.

tests/rts_seats.cpp
    시작 자리: 대칭 맵의 두 AI 가 48초 동안 똑같이 하는지 · 유닛이 집결지 쪽(없으면 맵 가운데 쪽)으로 나오는지 ·
    강 건너로 나오지 않는지 · AI 의 건물과 집결 자리가 방향을 돌리면 그대로 돌아가는지 ·
    네 명 경기에서 누가 어디에 앉아도 저마다 가까운 적을 치는지(동맹, 섬, 탈락한 적은 빼고).

tests/rts_mana.cpp
    지맥과 채취소: 맨 지맥은 캘 수 없는지 · 채취소가 지맥 위에만, 하나만 서는지 · 지은 일꾼이 이어서 캐는지 ·
    무너지면 매장량이 남고 일꾼이 풀려나는지 · 바닥난 지맥의 2씩 · 세이브/로드 · AI 가 짓고, 다시 짓고, 옮겨 가는지.

tests/rts_humans.cpp
    인간: 주문 하나로 신병에서 장창병까지 · 가는 길과 훈련 중의 죽음 · 시설이 무너질 때의 환불 · 연속 예약과 취소 ·
    직접 뽑는 유닛과 자리 나누기 · 선행 조건과 "또는" · 태그 · 전개와 최소 사거리 · 돌진과 장창의 차단 · 방패벽 ·
    나누어 맞는 피해 · 전령의 노출 · 맵의 start_role · 세이브/로드.

tests/rts_monsters.cpp
tests/rts_fairies.cpp
    몬스터: 다른 종끼리만 협공하는지, 5초 면역, 플레이어마다의 표식 · 둘레 피해는 표식을 남기지 않는지 · 늑대 한 쌍의 값과 인구 ·
    독 · 그물과 거미줄 · 멧돼지의 기절과 다시 걸리지 않는 2초 · 늑대의 추격 · 지룡의 방어 · 트롤과 저장굴의 회복 ·
    오우거의 빨라지는 공격 · 하피의 노출 · 싸움 도중 열한 시점의 세이브/로드.

tests/rts_dwarves.cpp
    드워프: 장비 교체의 값과 시간, 교환대가 무너질 때 · 개조 중에는 수리하지 않는지 · 촘촘한 기지에서 다시 나오는지 ·
    수리의 값과 두 명까지 · 부두 옆의 비행선 · 주조소의 골렘 · 광부 숙소의 자동 수리 · 이동포의 전개와 접기 · 밀리지 않는 방벽병 ·
    측량사의 시야 · 화상 · 별쫓이 포차 · 폭탄 · 도중의 세이브/로드.

tests/rts_undead.cpp
    언데드: 누가 유해를 남기는지 · 수습차가 모으고 내리는 것과 명령의 우선 · 두 수습차가 하나를 나누지 않는지 · 적 곁의 유해 ·
    소환의 쉬는 시간과 상한(3기, 12기), 25초 · 예배당의 비축 · 접골소의 단축과 환불 · 흡혈이 듣지 않는 표적 ·
    구울과 거수 · 싸움 도중 열다섯 시점의 세이브/로드.
tests/rts_demons.cpp
    마족: 계약이 한 번만 나오는지와 인구 · 왕좌 둘 · 강림의 순서와 인구 10 · 문이 함께 쉬는 것 · 부서진 문과 취소 · 좁은 자리 ·
    보이지 않는 땅 · 수인과 계약의 인구 다툼 · 계약만 남은 패배 · 강림 효과 일곱 · 늑대와 곰 · 열일곱 시점의 세이브/로드.

tests/old_races/
    2단계 전의 휴먼과 4단계 전의 오크, 그때의 금광. 규칙 테스트가 `rts::test::loadOldRaces()`로 읽어, 진영의 수치를 바꿔도
    흔들리지 않게 한다. 옛 휴먼의 유닛과 건물은 맵이 이름을 쓰므로 `data/`에 남아 있다.

tests/rts_ai.cpp
    AI 의 병력: 공격할 때 한 기도 빠지지 않고 떠나는지 · 도중에 건물을 부순 뒤에도 이어서 가는지 ·
    공격하기에 모자란 병력은 집결지에 모이는지 · 병영이 비지 않고 하나만 미리 예약하는지 ·
    마정석이 남으면 궁수를 조금 더 뽑는지.

tests/rts_buildings.cpp
    건물 수리(값 · 속도 · 자원 부족 · 거절 · 예약 · 동맹 · 저장과 리플레이), 짓다 만 건물 이어 짓기,
    건물 막대와 배치 자리의 색. 필요한 도우미를 스스로 갖는다.

tests/rts_drawing.cpp
    게임이 자리를 화면에 옮기는 방법: 그리는 순서, 화살의 높이와 모양, 불꽃과 먼지의 높이, 짓는 중의 건물과 폐허.

tests/rts_command_card.cpp
    훈련 · 건설 버튼의 설명 창: 이름, 비용, 시간, 필요 건물, 단축키, 빨간 항목과 버튼 잠금이 맞는지.
    켠 명령과 건설을 좌클릭이 내리고 우클릭이 끄는지, 미니맵에서도 그런지.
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

tests/rts_four_players.cpp
    네 명 맵과 경기 방식. 맵의 90도 대칭, 본진 사이의 거리, 병사 20명의 통과, 빈 자리, 편, 두 번 돌린 해시.

tests/rts_hills.cpp
    2층 언덕: 절벽, 비탈길로만 오르기, 시야, 위아래의 사격, 건설, 세이브.

tests/rts_terrain.cpp
    땅과 부속품: terrain.json 과 그림이 다 있는지, JSON 과 Tiled 에서 읽기, 막는 칸, 팔레트의 차례,
    realms.tmx 가 두 편에 같은지, 나무 뒤의 유닛이 비치고 안개 속의 적은 비치지 않는지.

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

scripts/draw_mana_art.py
    지맥과 채취소의 도트 그림을 코드로 그려 art/mana/ 에 쓴다. 표준 라이브러리만 쓴다.

scripts/theme_sheets.py
    땅 일곱 가지의 땅, 액체, 물가, 가장자리와 부속품의 그림을 만들고, terrain.json 에 크기를 적고,
    data/maps/tilesets/ 의 Tiled 팔레트를 쓴다. 물가는 terrain_sheets.py 가 만든 초원의 것을 색만 바꾼다.

scripts/cliff_sheets.py
    땅마다의 절벽과 비탈길 그림(art/terrain/cliff.png, art/themes/*_cliff.png)과 Tiled 의 height 팔레트를 만든다.

scripts/gen_realms_map.py
    realms.tmx 와 template.tmx 를 쓴다. 막힌 칸이 점대칭인지, 모든 자원에 길이 있는지 보고 나서 쓴다.

scripts/gen_pinwheel_map.py
    pinwheel.tmx 를 쓴다. 왼쪽 위 귀퉁이만 적고 세 번 돌린다. 대칭, 본진의 하나뿐인 입구, 11칸 너비의 길을
    확인한 뒤에만 쓴다. 인자로 경로를 주면 맵 전체의 그림도 남긴다. 파일 쓰기는 gen_realms_map.py 의 것이다.

scripts/terrain_sheets.py
    받은 땅, 물, 물가, 금광 그림을 게임이 읽는 그림으로 바꾼다 (art/terrain/). -> 22-ART-ROSTER 11장

scripts/ui_sheets.py
    art/ui/*_raw.png에서 HUD의 패널, 단추, 커서, 아이콘을 만든다. py scripts/ui_sheets.py. -> 22-ART-ROSTER 16장

scripts/lobby_motion.py
    첫 화면의 풍경에서 움직이는 부분 art/ui/lobby_{fire,flags,tree,river}.png를 만든다. -> 22-ART-ROSTER 16장

scripts/game_icon.py
    창과 RTS.exe의 아이콘 art/ui/game.ico를 HUD의 그림으로 만든다. src/platform/win32/game.rc가 실행 파일에 넣는다. -> 22-ART-ROSTER 16장

scripts/title_logo.py
    첫 화면의 제목 그림 art/ui/title.png를 찍는다. 획은 스크립트 안에 있다. -> 22-ART-ROSTER 16장

scripts/effect_sheets.py
    art/effects/*_raw.png에서 효과의 프레임 줄을 만든다. py scripts/effect_sheets.py. -> 22-ART-ROSTER 17장

scripts/sprite_sheet.py
    받은 도트 그림을 게임이 읽는 가로 한 줄 시트로 바꾸고 합격 기준을 잰다 (place · make · check · team).
    파이썬 표준 라이브러리만 쓴다. 빌드와 게임은 이 파일을 쓰지 않는다. -> 16-ART-TEST-ORC-WARRIOR 6장

scripts/sprite_palettes/*.hex
    유닛별 팔레트. 한 줄에 RRGGBB 하나, 16색 이하. 뒤에 더 적은 색은 받은 그림에서 그 색으로 바꿀 색이다. 팀 색 세 개를 꼭 넣는다.

scripts/unit_sheets.py
    종족의 유닛 그림을 art/<유닛>/*_raw.png 에서 한 번에 만든다. 시트, 빨강 팀, 아이콘, 투사체. 손질도 모두 여기 있다.
    py scripts/unit_sheets.py [유닛 ...]. sprite_sheet.py 를 불러 쓴다. -> 22-ART-ROSTER

scripts/building_sheets.py
    건물 그림을 art/<종족>_buildings/*_raw.png 에서 만든다. 풀밭과 받침을 지우고 두 팀의 그림을 쓴다.
    py scripts/building_sheets.py [건물 ...]. 공사장과 폐허(<종족>_site_<칸>, <종족>_ruin_<칸>)도 만든다. unit_sheets.py 와 sprite_sheet.py 를 불러 쓴다. -> 22-ART-ROSTER 7, 18장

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
| 공격 동작이 피해와 맞는 곳 | `Unit::swing` → `UnitViewModel::followSwing` + `animations.json`의 `hitFrame`. 표적 쪽을 보는 것도 여기서 정한다 |
| 화살과 창의 그림 | `animations.json`의 `unit.<그림 셋>.<팀 색>.projectile` → `Unit::projectileSpriteKey` → `ProjectileViewModel`. 없으면 노란 점 |
| 날갯짓을 유닛마다 어긋나게 | `UnitViewModel.cpp`의 `turnsAhead` → `DrawSprite::clockOffset`. 비행 유닛만 |
| 화살과 불꽃의 높이 | `ProjectileViewModel::kFlightHeight`. 화면에서만 올린다. 규칙에서는 발에서 발로 난다. 비행 유닛이 끼면 `heightAt`이 가는 동안 올리거나 내린다 |
| 비행 유닛이 땅과 갈라지는 곳 | `Unit::isFlying`을 부르는 곳: `CollisionSystem`(막지 않음), `GiveWay::letsPass`(하늘끼리), `MovementSystem::resolvePathPlan`(직선), `GameWorld::applySplashDamage`(폭발의 층) |
| 무엇이 무엇 위에 그려지는지 | 명령의 `zOrder` → `RenderQueue::sort`. 번호는 [02](02-ARCHITECTURE.md) 7장 |
| 채집 루프 | `core/model/Unit_Work.cpp::updateGather` + `systems/EconomySystem.cpp` 배달 처리 |
| 일꾼이 돌아가는 곳 | `systems/MovementSystem.cpp::steerWorker` → `systems/WorkRoutePlanner.cpp`, 걷기는 `Unit::walkToWork` |
| 건설 진행 | `core/model/Building.cpp` + `Unit::updateBuild` |
| 생산 큐 | `core/model/Building.cpp` + `systems/ProductionSystem.cpp`(스폰 · 집결지) |
| 인구/자원 집계 | `systems/EconomySystem.cpp` (플레이어별 재집계) |
| 승패 판정 | `systems/MatchRules.cpp` ⚠️ 규칙이 하나로 고정 |
| AI | `systems/AiController.cpp` (AI 플레이어마다 하나) ⚠️ 빌드오더 하드코딩 |
| 전장의 안개 | `core/map/FogOfWar.cpp` + `GameWorld::updateFog` |
| 언덕의 시야와 싸움 | `GameWorld::isOutOfSightAbove` → `CombatSystem`. 절벽은 `MapLoader.cpp` 의 `raiseCliffs` |
| 미니맵 | `platform/interforyta/HudWidgets.cpp` + `UpdateMinimap` |
| 명령이 거절된 이유가 화면에 나오는 곳 | `world::emitRefusal` → `GameUIManager::renderNotice` → `UpdateHudNotice` → `HudOverlay::draw` |
| 화면의 문구 | `data/strings/ko.json`. 코드에서는 `DataRegistry::text(키)`, 유닛과 건물의 이름은 `CommandTooltip` 의 `unitName` / `buildingName` |
| HUD의 글자 크기, 배율, 패널의 자리 | `core/ui/HudMetrics.hpp`. 사용자의 설정은 `UserSettings`, 바꾸는 단추는 `GameMenu.cpp`와 `LobbyUIManager.cpp` |
| 건물과 자원의 그림 크기 | `data/visual_scale.json` → `DataRegistry::loadVisualScale` → `SpriteClip::scaledTo`. 클릭 범위는 `clickBox`(`core/data/ClickBox.hpp`) → `GameplayQueries.cpp` |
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
